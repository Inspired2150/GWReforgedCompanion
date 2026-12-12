#include "Common.h"

#include <GWCA/Utilities/Hooker.h>

#include <fstream>

#include "FigureCapture.h"
#include "Paths.h"

namespace {
    constexpr UINT SHARPNESS = 3;  // the picture is this many times the size the game would draw the figure
    constexpr ULONGLONG LAPSE = 150;

    using SetRenderTargetFn = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
    using ClearFn = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
    using SetViewportFn = HRESULT(__stdcall*)(IDirect3DDevice9*, const D3DVIEWPORT9*);

    SetRenderTargetFn set_render_target = nullptr, set_render_target_original = nullptr;
    ClearFn clear = nullptr, clear_original = nullptr;
    SetViewportFn set_viewport = nullptr, set_viewport_original = nullptr;
    bool hooks_failed = false;

    RECT wanted{};
    ULONGLONG wanted_until = 0;

    IDirect3DTexture9* picture = nullptr;
    IDirect3DSurface9* picture_surface = nullptr;
    IDirect3DSurface9* depth = nullptr;
    UINT width = 0;
    UINT height = 0;

    bool capturing = false;
    bool drawn = false;          // since it was last taken
    ULONGLONG drawn_at = 0;
    float depth_cleared_to = 1.f; // what the game empties the depth to before drawing the figure
    IDirect3DSurface9* screen_target = nullptr;
    IDirect3DSurface9* screen_depth = nullptr;
    DWORD screen_scissor = FALSE;
    RECT screen_scissor_rect{}; // changing the target resets it, so it is put back

    template <class T>
    void Drop(T*& resource)
    {
        if (resource) {
            resource->Release();
            resource = nullptr;
        }
    }

    // Known by its size: a window dragged fast has moved on between the asking and the drawing, and nothing else the game
    // draws has a viewport of exactly the figure frame's size
    bool Matches(const D3DVIEWPORT9& viewport)
    {
        const auto close = [](const long a, const long b) { return std::labs(a - b) <= 3; };
        return GetTickCount64() < wanted_until && close(static_cast<long>(viewport.Width), wanted.right - wanted.left) && close(static_cast<long>(viewport.Height), wanted.bottom - wanted.top);
    }

    bool Surfaces(IDirect3DDevice9* device, const UINT w, const UINT h)
    {
        if (picture && width == w && height == h) {
            return true;
        }
        FigureCapture::Release();
        if (FAILED(device->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &picture, nullptr)) || FAILED(picture->GetSurfaceLevel(0, &picture_surface)) ||
            FAILED(device->CreateDepthStencilSurface(w, h, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &depth, nullptr))) {
            FigureCapture::Release();
            Log::Log("figure: could not make a %ux%u picture", w, h);
            return false;
        }
        width = w;
        height = h;
        Log::Log("figure: drawn into a %ux%u picture", w, h);
        return true;
    }

    bool Begin(IDirect3DDevice9* device, const D3DVIEWPORT9& asked)
    {
        // only what goes to the screen itself
        IDirect3DSurface9* target = nullptr;
        IDirect3DSurface9* screen = nullptr;
        device->GetRenderTarget(0, &target);
        device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &screen);
        const bool on_screen = target && target == screen;
        Drop(screen);
        if (!on_screen || !Surfaces(device, asked.Width * SHARPNESS, asked.Height * SHARPNESS)) {
            Drop(target);
            return false;
        }
        screen_target = target;
        device->GetDepthStencilSurface(&screen_depth);
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &screen_scissor);
        device->GetScissorRect(&screen_scissor_rect);
        set_render_target_original(device, 0, picture_surface);
        device->SetDepthStencilSurface(depth);
        const D3DVIEWPORT9 ours{0, 0, width, height, asked.MinZ, asked.MaxZ};
        set_viewport_original(device, &ours);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        clear_original(device, 0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.f, 0);
        capturing = true;
        return true;
    }

    // Back to drawing on the screen
    void End(IDirect3DDevice9* device)
    {
        capturing = false;
        set_render_target_original(device, 0, screen_target);
        device->SetDepthStencilSurface(screen_depth);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, screen_scissor);
        device->SetScissorRect(&screen_scissor_rect);
        Drop(screen_target);
        Drop(screen_depth);
        drawn = true;
        drawn_at = GetTickCount64();
    }

    HRESULT __stdcall OnSetViewport(IDirect3DDevice9* device, const D3DVIEWPORT9* viewport)
    {
        GW::Hook::EnterHook();
        if (capturing) {
            End(device); // the game has moved on from the figure
        }
        else if (viewport && Matches(*viewport) && Begin(device, *viewport)) {
            GW::Hook::LeaveHook();
            return D3D_OK;
        }
        const auto result = set_viewport_original(device, viewport);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnSetRenderTarget(IDirect3DDevice9* device, const DWORD index, IDirect3DSurface9* surface)
    {
        GW::Hook::EnterHook();
        if (capturing && index == 0) {
            End(device);
        }
        const auto result = set_render_target_original(device, index, surface);
        GW::Hook::LeaveHook();
        return result;
    }

    HRESULT __stdcall OnClear(IDirect3DDevice9* device, const DWORD count, const D3DRECT* rects, const DWORD flags, const D3DCOLOR color, const float z, const DWORD stencil)
    {
        GW::Hook::EnterHook();
        if (capturing && (flags & D3DCLEAR_ZBUFFER)) {
            depth_cleared_to = z;
        }
        const auto result = clear_original(device, count, rects, flags, color, z, stencil);
        GW::Hook::LeaveHook();
        return result;
    }

    template <class Fn>
    bool Hook(void** table, const int index, Fn& target, Fn detour, Fn& original)
    {
        target = reinterpret_cast<Fn>(table[index]);
        if (GW::Hook::CreateHook(reinterpret_cast<void**>(&target), reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original)) != 0) {
            target = nullptr;
            return false;
        }
        GW::Hook::EnableHooks(reinterpret_cast<void*>(target));
        return true;
    }

    template <class Fn>
    void Unhook(Fn& target)
    {
        if (target) {
            GW::Hook::RemoveHook(reinterpret_cast<void*>(target));
            target = nullptr;
        }
    }

    // The game leaves whatever it likes in the picture's alpha: set it from the depth, which says where the figure is
    void CutOut(IDirect3DDevice9* device)
    {
        IDirect3DStateBlock9* state = nullptr;
        if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &state))) {
            return;
        }
        IDirect3DSurface9* target = nullptr;
        IDirect3DSurface9* old_depth = nullptr;
        D3DVIEWPORT9 viewport{};
        device->GetRenderTarget(0, &target);
        device->GetDepthStencilSurface(&old_depth);
        device->GetViewport(&viewport);
        device->SetRenderTarget(0, picture_surface);
        device->SetDepthStencilSurface(depth);

        device->SetVertexShader(nullptr);
        device->SetPixelShader(nullptr);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
        device->SetTexture(0, nullptr);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
        device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device->SetRenderState(D3DRS_ZENABLE, TRUE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_LIGHTING, FALSE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);

        struct Vertex {
            float x, y, z, rhw;
            DWORD colour;
        };
        const auto cover = [device](const float z, const DWORD colour) {
            const auto w = static_cast<float>(width);
            const auto h = static_cast<float>(height);
            const Vertex corners[4] = {{-0.5f, -0.5f, z, 1.f, colour}, {w - 0.5f, -0.5f, z, 1.f, colour}, {-0.5f, h - 0.5f, z, 1.f, colour}, {w - 0.5f, h - 0.5f, z, 1.f, colour}};
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, corners, sizeof(Vertex));
        };
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
        cover(depth_cleared_to, 0x00000000);
        // nearer than the emptied depth: something was drawn there
        device->SetRenderState(D3DRS_ZFUNC, depth_cleared_to > 0.5f ? D3DCMP_GREATER : D3DCMP_LESS);
        cover(depth_cleared_to, 0xFF000000);

        device->SetRenderTarget(0, target);
        device->SetDepthStencilSurface(old_depth);
        state->Apply();
        device->SetViewport(&viewport);
        Drop(target);
        Drop(old_depth);
        state->Release();
    }

    // diagnostic: the first picture, as it came out, to look at
    void Dump(IDirect3DDevice9* device)
    {
        static bool done = false;
        if (done) {
            return;
        }
        done = true;
        IDirect3DSurface9* copy = nullptr;
        if (FAILED(device->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, nullptr))) {
            return;
        }
        D3DLOCKED_RECT locked{};
        if (SUCCEEDED(device->GetRenderTargetData(picture_surface, copy)) && SUCCEEDED(copy->LockRect(&locked, nullptr, D3DLOCK_READONLY))) {
            std::ofstream file(Paths::Data() / L"figure.bgra", std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(&width), sizeof(width));
            file.write(reinterpret_cast<const char*>(&height), sizeof(height));
            for (UINT row = 0; row < height; row++) {
                file.write(static_cast<const char*>(locked.pBits) + row * locked.Pitch, width * 4);
            }
            copy->UnlockRect();
            Log::Log("figure: first picture written to figure.bgra, depth emptied to %.2f", depth_cleared_to);
        }
        copy->Release();
    }
} // namespace

void FigureCapture::Want(const ImVec2& min, const ImVec2& max)
{
    wanted = {std::lround(min.x), std::lround(min.y), std::lround(max.x), std::lround(max.y)};
    wanted_until = GetTickCount64() + LAPSE;
}

IDirect3DTexture9* FigureCapture::Take(IDirect3DDevice9* device)
{
    if (!device) {
        return nullptr;
    }
    if (!set_viewport && !hooks_failed) {
        const auto table = *reinterpret_cast<void***>(device);
        hooks_failed = !(Hook(table, 37, set_render_target, &OnSetRenderTarget, set_render_target_original) && Hook(table, 43, clear, &OnClear, clear_original) &&
                         Hook(table, 47, set_viewport, &OnSetViewport, set_viewport_original));
        if (hooks_failed) {
            Log::Log("figure: could not watch the drawing calls");
            Unhook(set_viewport);
            Unhook(clear);
            Unhook(set_render_target);
        }
    }
    if (capturing) {
        End(device);
    }
    if (drawn && picture) {
        drawn = false;
        CutOut(device);
        Dump(device);
    }
    return picture && GetTickCount64() - drawn_at < LAPSE ? picture : nullptr;
}

void FigureCapture::Release()
{
    Drop(picture_surface);
    Drop(picture);
    Drop(depth);
    width = height = 0;
    drawn = false;
}

void FigureCapture::Shutdown()
{
    wanted_until = 0;
    Unhook(set_viewport);
    Unhook(clear);
    Unhook(set_render_target);
    Release();
}
