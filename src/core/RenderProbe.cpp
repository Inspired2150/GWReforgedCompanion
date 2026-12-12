#include "Common.h"

#include <GWCA/Utilities/Hooker.h>

#include <fstream>

#include "Paths.h"
#include "RenderProbe.h"

namespace {
    std::atomic<bool> armed = false;
    bool recording = false;
    std::string heading;
    std::vector<std::string> lines;
    unsigned draws = 0;
    unsigned primitives = 0;
    unsigned largest = 0; // most vertices in one of the draws
    IDirect3DSurface9* back_buffer = nullptr;

    void Flush()
    {
        if (draws) {
            lines.push_back(std::format("    {} draws, {} triangles, up to {} vertices each", draws, primitives, largest));
            draws = primitives = largest = 0;
        }
    }

    void Note(std::string line)
    {
        Flush();
        if (lines.size() < 6000) {
            lines.push_back(std::move(line));
        }
    }

    std::string Describe(IDirect3DSurface9* surface)
    {
        D3DSURFACE_DESC desc{};
        if (!surface || FAILED(surface->GetDesc(&desc))) {
            return "none";
        }
        return std::format("{} {}x{} format {} usage {}{}", static_cast<const void*>(surface), desc.Width, desc.Height, static_cast<int>(desc.Format), desc.Usage, surface == back_buffer ? " (the screen)" : "");
    }

    using SetRenderTargetFn = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
    using ClearFn = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
    using SetViewportFn = HRESULT(__stdcall*)(IDirect3DDevice9*, const D3DVIEWPORT9*);
    using SetScissorRectFn = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*);
    using StretchRectFn = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
    using DrawPrimitiveFn = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
    using DrawIndexedFn = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);

    SetRenderTargetFn set_render_target = nullptr, set_render_target_original = nullptr;
    ClearFn clear = nullptr, clear_original = nullptr;
    SetViewportFn set_viewport = nullptr, set_viewport_original = nullptr;
    SetScissorRectFn set_scissor = nullptr, set_scissor_original = nullptr;
    StretchRectFn stretch = nullptr, stretch_original = nullptr;
    DrawPrimitiveFn draw_primitive = nullptr, draw_primitive_original = nullptr;
    DrawIndexedFn draw_indexed = nullptr, draw_indexed_original = nullptr;

    HRESULT __stdcall OnSetRenderTarget(IDirect3DDevice9* device, const DWORD index, IDirect3DSurface9* surface)
    {
        GW::Hook::EnterHook();
        Note(std::format("target {} = {}", index, Describe(surface)));
        const auto result = set_render_target_original(device, index, surface);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnClear(IDirect3DDevice9* device, const DWORD count, const D3DRECT* rects, const DWORD flags, const D3DCOLOR color, const float z, const DWORD stencil)
    {
        GW::Hook::EnterHook();
        Note(std::format("clear flags {} colour {:08X} rects {}", flags, static_cast<unsigned>(color), count));
        const auto result = clear_original(device, count, rects, flags, color, z, stencil);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnSetViewport(IDirect3DDevice9* device, const D3DVIEWPORT9* viewport)
    {
        GW::Hook::EnterHook();
        if (viewport) {
            Note(std::format("viewport {},{} {}x{} z {:.3f}-{:.3f}", viewport->X, viewport->Y, viewport->Width, viewport->Height, viewport->MinZ, viewport->MaxZ));
        }
        const auto result = set_viewport_original(device, viewport);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnSetScissorRect(IDirect3DDevice9* device, const RECT* rect)
    {
        GW::Hook::EnterHook();
        if (rect) {
            Note(std::format("scissor {},{} - {},{}", rect->left, rect->top, rect->right, rect->bottom));
        }
        const auto result = set_scissor_original(device, rect);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnStretchRect(IDirect3DDevice9* device, IDirect3DSurface9* from, const RECT* from_rect, IDirect3DSurface9* to, const RECT* to_rect, const D3DTEXTUREFILTERTYPE filter)
    {
        GW::Hook::EnterHook();
        Note(std::format("copy {} to {}", Describe(from), Describe(to)));
        const auto result = stretch_original(device, from, from_rect, to, to_rect, filter);
        GW::Hook::LeaveHook();
        return result;
    }

    void Count(const UINT triangles, const UINT vertices)
    {
        draws++;
        primitives += triangles;
        largest = std::max(largest, vertices);
    }

    HRESULT __stdcall OnDrawPrimitive(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const UINT start, const UINT count)
    {
        GW::Hook::EnterHook();
        Count(count, count * 3);
        const auto result = draw_primitive_original(device, type, start, count);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnDrawIndexed(IDirect3DDevice9* device, const D3DPRIMITIVETYPE type, const INT base, const UINT min_index, const UINT vertices, const UINT start, const UINT count)
    {
        GW::Hook::EnterHook();
        Count(count, vertices);
        const auto result = draw_indexed_original(device, type, base, min_index, vertices, start, count);
        GW::Hook::LeaveHook();
        return result;
    }

    template <class Fn>
    void Hook(void** table, const int index, Fn& target, Fn detour, Fn& original)
    {
        target = reinterpret_cast<Fn>(table[index]);
        if (GW::Hook::CreateHook(reinterpret_cast<void**>(&target), reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original)) == 0) {
            GW::Hook::EnableHooks(reinterpret_cast<void*>(target));
        }
        else {
            lines.push_back(std::format("could not watch call {}", index));
            target = nullptr;
        }
    }

    template <class Fn>
    void Unhook(Fn& target)
    {
        if (target) {
            GW::Hook::RemoveHook(reinterpret_cast<void*>(target));
            target = nullptr;
        }
    }

    void Stop()
    {
        Unhook(set_render_target);
        Unhook(clear);
        Unhook(set_viewport);
        Unhook(set_scissor);
        Unhook(stretch);
        Unhook(draw_primitive);
        Unhook(draw_indexed);
        recording = false;
    }
} // namespace

void RenderProbe::Arm(const std::string& about)
{
    heading = about;
    armed = true;
}

void RenderProbe::Step(IDirect3DDevice9* device)
{
    if (recording) {
        Flush();
        Stop();
        std::ofstream file(Paths::Data() / L"render_probe.txt", std::ios::trunc);
        file << heading << "\n";
        for (const auto& line : lines) {
            file << line << "\n";
        }
        Log::Log("render probe: wrote %zu lines to render_probe.txt", lines.size());
        lines.clear();
        return;
    }
    if (!armed.exchange(false) || !device) {
        return;
    }
    lines.clear();
    draws = primitives = largest = 0;
    if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)) && back_buffer) {
        lines.push_back("screen " + Describe(back_buffer));
        back_buffer->Release(); // only its address is kept, to tell it apart
    }
    const auto table = *reinterpret_cast<void***>(device);
    Hook(table, 34, stretch, &OnStretchRect, stretch_original);
    Hook(table, 37, set_render_target, &OnSetRenderTarget, set_render_target_original);
    Hook(table, 43, clear, &OnClear, clear_original);
    Hook(table, 47, set_viewport, &OnSetViewport, set_viewport_original);
    Hook(table, 75, set_scissor, &OnSetScissorRect, set_scissor_original);
    Hook(table, 81, draw_primitive, &OnDrawPrimitive, draw_primitive_original);
    Hook(table, 82, draw_indexed, &OnDrawIndexed, draw_indexed_original);
    // what follows in this frame is our own drawing; the game's next frame comes after it
    lines.push_back("--- recording");
    recording = true;
}

void RenderProbe::Shutdown()
{
    armed = false;
    if (recording) {
        Stop();
    }
}
