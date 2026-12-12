#include "Common.h"
#include "Pvp.h"

#include <delayimp.h>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/PreGameContext.h>
#include <GWCA/GWCA.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>

#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>

#include "Feature.h"
#include "GameDat.h"
#include "FigureCapture.h"
#include "WorldSnapshot.h"
#include "GameTooltip.h"
#include "MapFiles.h"
#include "GameData.h"
#include "QuestGuard.h"
#include "Fonts.h"
#include "GameWorldCompositor.h"
#include "Host.h"
#include "Input.h"
#include "MarkerLibrary.h"
#include "Paths.h"
#include "Settings.h"
#include "Textures.h"
#include "TooltipFade.h"
#include "WindowKeeper.h"
#include "Worker.h"
#include "WorldMap.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {
    enum class State { Starting, Running, Terminating, Terminated };

    HMODULE host_module = nullptr;
    HMODULE gwca_module = nullptr;
    std::atomic<State> state = State::Starting;

    GW::HookEntry game_loop_entry;
    bool features_initialised = false;
    bool imgui_ready = false;
    bool wndproc_attached = false;
    bool wndproc_stuck = false; // another overlay subclassed after us, so we cannot step out of the chain
    HWND game_window = nullptr;
    WNDPROC previous_wndproc = nullptr;
    std::string imgui_ini;
    clock_t last_save = 0;

    // ---- GWCA ships as its own DLL. We load our own copy, from beside this DLL, so that it never mixes with the copy
    // any other tool in the game process has loaded.
    FARPROC WINAPI DelayLoadHook(const unsigned notify, PDelayLoadInfo info)
    {
        if (notify == dliNotePreLoadLibrary && info && _stricmp(info->szDll, "gwca.dll") == 0) {
            return reinterpret_cast<FARPROC>(gwca_module);
        }
        return nullptr;
    }

    bool CanRender()
    {
        const auto device = GW::Render::GetDevice();
        if (!device || device->TestCooperativeLevel() != D3D_OK) {
            return false;
        }
        return !GW::GetPreGameContext() && !GW::Map::GetIsInCinematic() && !IsIconic(GW::MemoryMgr::GetGWWindowHandle()) && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading;
    }

    LRESULT CALLBACK WndProc(const HWND window, const UINT message, const WPARAM wparam, const LPARAM lparam)
    {
        if (Pvp::Active()) {
            return CallWindowProcW(previous_wndproc, window, message, wparam, lparam);
        }
        static bool right_mouse_down = false;
        static bool moved_while_right_down = false;
        static LPARAM right_press_lparam = 0;
        static ULONGLONG right_press_time = 0;
        if (wndproc_stuck || !imgui_ready || state != State::Running) {
            return CallWindowProcW(previous_wndproc, window, message, wparam, lparam);
        }
        auto& io = ImGui::GetIO();

        if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) {
            right_mouse_down = true;
            moved_while_right_down = false;
            right_press_lparam = lparam;
            right_press_time = GetTickCount64();
        }
        else if (message == WM_INPUT && right_mouse_down && !moved_while_right_down && GET_RAWINPUT_CODE_WPARAM(wparam) == RIM_INPUT && lparam) {
            // the game turns the camera with raw mouse movement: any movement while the button is down means it is not a click
            RAWINPUT raw;
            UINT size = sizeof(raw);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1) && raw.header.dwType == RIM_TYPEMOUSE &&
                (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0 && (raw.data.mouse.lLastX || raw.data.mouse.lLastY)) {
                moved_while_right_down = true;
            }
        }
        else if (message == WM_RBUTTONUP) {
            const auto held = GetTickCount64() - right_press_time;
            const auto dx = static_cast<short>(LOWORD(lparam)) - static_cast<short>(LOWORD(right_press_lparam));
            const auto dy = static_cast<short>(HIWORD(lparam)) - static_cast<short>(HIWORD(right_press_lparam));
            if (right_mouse_down && !moved_while_right_down && held < 450 && dx * dx + dy * dy < 36) {
                Input::PostRightClick({static_cast<float>(static_cast<short>(LOWORD(right_press_lparam))), static_cast<float>(static_cast<short>(HIWORD(right_press_lparam)))});
            }
            right_mouse_down = false;
        }
        // While the camera is being turned with the right mouse button, or in a cinematic, the game keeps the mouse
        const bool game_keeps_mouse = right_mouse_down || GW::Map::GetIsInCinematic();
        if (ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam) && !game_keeps_mouse) {
            return TRUE;
        }

        switch (message) {
            case WM_MOUSELEAVE:
            case WM_NCMOUSELEAVE:
                if (GetCapture() == nullptr && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    SetCapture(window);
                }
                break;
            case WM_RBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDBLCLK:
            case WM_MOUSEMOVE:
            case WM_MOUSEWHEEL:
                if (io.WantCaptureMouse && !game_keeps_mouse) {
                    return TRUE;
                }
                break;
            case WM_KEYUP:
            case WM_SYSKEYUP:
                break; // key releases always reach the game, imgui has seen them already
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
            case WM_CHAR:
            case WM_SYSCHAR:
            case WM_IME_CHAR:
                if (io.WantCaptureKeyboard || io.WantTextInput) {
                    return TRUE;
                }
                break;
            default:
                break;
        }
        for (const auto feature : Features::All()) {
            if (feature->WndProc(message, wparam, lparam)) {
                return TRUE;
            }
        }
        return CallWindowProcW(previous_wndproc, window, message, wparam, lparam);
    }

    LRESULT CALLBACK SafeWndProc(const HWND window, const UINT message, const WPARAM wparam, const LPARAM lparam) noexcept
    {
        __try {
            return WndProc(window, message, wparam, lparam);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return CallWindowProcW(previous_wndproc, window, message, wparam, lparam);
        }
    }

    void AttachWndProc()
    {
        if (wndproc_attached) {
            return;
        }
        game_window = GW::MemoryMgr::GetGWWindowHandle();
        previous_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(game_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SafeWndProc)));
        wndproc_attached = true;
    }

    void DetachWndProc()
    {
        if (!wndproc_attached) {
            return;
        }
        // Only step out if nobody has put themselves in front of us; otherwise stay in the chain as a pass-through
        if (GetWindowLongPtrW(game_window, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(SafeWndProc)) {
            SetWindowLongPtrW(game_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous_wndproc));
            wndproc_attached = false;
        }
        else {
            wndproc_stuck = true;
            Log::Log("another overlay hooked the window after us; staying loaded as a pass-through");
        }
    }

    void InitImgui(IDirect3DDevice9* device)
    {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.MouseDrawCursor = false;
        imgui_ini = (Paths::Data() / L"imgui.ini").string();
        io.IniFilename = imgui_ini.c_str();
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        io.ConfigNavCaptureKeyboard = false;

        Fonts::Build();
        ImGui_ImplDX9_Init(device);
        ImGui_ImplWin32_Init(GW::MemoryMgr::GetGWWindowHandle());
        GW::Render::SetResetCallback([](IDirect3DDevice9*) {
            ImGui_ImplDX9_InvalidateDeviceObjects();
            FigureCapture::Release();
            WorldSnapshot::Release();
        });
        AttachWndProc();
        imgui_ready = true;
        Log::Log("interface ready");
    }

    void ShutdownImgui()
    {
        if (!imgui_ready) {
            return;
        }
        GW::Render::SetResetCallback(nullptr);
        ImGui::SaveIniSettingsToDisk(imgui_ini.c_str());
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        TooltipFade::Shutdown();
        ImGui::DestroyContext();
        imgui_ready = false;
    }

    void OnUpdate(GW::HookStatus*)
    {
        static DWORD last_tick = 0;
        const auto now = GetTickCount();
        const auto delta = last_tick ? static_cast<float>(now - last_tick) / 1000.f : 0.f;
        last_tick = now;

        if (!features_initialised) {
            features_initialised = true;
            for (const auto feature : Features::All()) {
                feature->Init();
                Log::Log("started %s", feature->Name());
            }
            GameData::Init();
            QuestGuard::Init();
            Pvp::Init();
            WindowKeeper::Init();
            MapFiles::Init();
            GameTooltip::Start();
            Settings::Load();
            last_save = clock();
        }
        if (state != State::Running) {
            return;
        }
        Pvp::Update();
        if (Pvp::Active()) {
            // off: only putting back, again and again since the game makes its frames anew
            for (const auto feature : Features::All()) {
                feature->Suspend();
            }
            GameTooltip::BlockOverMap(false);
            GameTooltip::BlockOverMarker(false);
            return;
        }
        GameDat::Update();
        GameData::Update();
        QuestGuard::Update();
        for (const auto feature : Features::All()) {
            feature->Update(delta);
        }
        GameTooltip::Tick();
    }

    void RenderTeardown()
    {
        Settings::Save();
        GameTooltip::Stop();
        for (const auto feature : Features::All()) {
            feature->Shutdown();
        }
        ShutdownImgui();
        DetachWndProc();
        GameWorldCompositor::Terminate();
        Worker::Shutdown();
        GameDat::Shutdown();
        GameData::Shutdown();
        QuestGuard::Shutdown();
        Pvp::Shutdown();
        MapFiles::Shutdown();
        Textures::Shutdown();
        state = State::Terminated;
    }

    void OnRender(IDirect3DDevice9* device)
    {
        // Guild Wars frees d3d9.dll while tearing its renderer down on exit; pin it so late driver callbacks land somewhere valid
        static bool d3d9_pinned = false;
        if (!d3d9_pinned) {
            HMODULE d3d9 = nullptr;
            d3d9_pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, L"d3d9.dll", &d3d9);
        }
        if (state == State::Terminating) {
            RenderTeardown();
            return;
        }
        if (state != State::Running || !features_initialised) {
            return;
        }
        if (!imgui_ready) {
            InitImgui(device);
        }
        Textures::Update(device);
        GameWorldCompositor::BeginFrame();
        if (!CanRender()) {
            return;
        }
        static ULONGLONG off_since = 0;
        if (Pvp::Active()) {
            off_since = off_since ? off_since : GetTickCount64();
            if (GetTickCount64() - off_since < 6000) {
                ImGui_ImplDX9_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGui::NewFrame();
                const char* word = "GW Companion is switched off during PvP matches";
                const auto size = ImGui::CalcTextSize(word);
                const ImVec2 at{(ImGui::GetIO().DisplaySize.x - size.x) / 2.f, 90.f};
                const auto draw_list = ImGui::GetForegroundDrawList();
                draw_list->AddRectFilled({at.x - 12.f, at.y - 6.f}, {at.x + size.x + 12.f, at.y + size.y + 6.f}, IM_COL32(16, 14, 12, 220), 4.f);
                draw_list->AddText(at, IM_COL32(240, 236, 226, 255), word);
                ImGui::EndFrame();
                ImGui::Render();
                ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            }
            return;
        }
        off_since = 0;

        ImGui::GetStyle().FontScaleMain = Fonts::UiScale();
        Fonts::ApplyHudFont();
        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // Key events do not reach us while the game is out of focus, so the modifier state is read directly
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, (GetKeyState(VK_CONTROL) & 0x8000) != 0);
        io.AddKeyEvent(ImGuiMod_Shift, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        io.AddKeyEvent(ImGuiMod_Alt, (GetKeyState(VK_MENU) & 0x8000) != 0);

        if (GW::UI::GetIsUIDrawn()) {
            const bool world_map = GW::UI::GetIsWorldMapShowing() && Features::HidesForWorldMap();
            for (const auto feature : Features::All()) {
                if (world_map && feature->HideOnWorldMap()) {
                    continue;
                }
                feature->Draw(device);
            }
        }
        WindowKeeper::Update();
        ImGui::EndFrame();
        ImGui::Render();
        TooltipFade::Apply(ImGui::GetDrawData(), io.DeltaTime);
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

        if (clock() - last_save > 120 * CLOCKS_PER_SEC) {
            last_save = clock();
            Settings::Save();
        }
    }
} // namespace

extern "C" const PfnDliHook __pfnDliNotifyHook2 = DelayLoadHook;

namespace {
    std::vector<Feature*>& FeatureList()
    {
        static std::vector<Feature*> list;
        return list;
    }
} // namespace

void Features::Add(Feature* feature)
{
    FeatureList().push_back(feature);
}

const std::vector<Feature*>& Features::All()
{
    return FeatureList();
}

HMODULE Host::Module()
{
    return host_module;
}

bool Host::IsRunning()
{
    return state == State::Running;
}

void Host::RequestUnload()
{
    State expected = State::Running;
    state.compare_exchange_strong(expected, State::Terminating);
}

void Host::Run(const HMODULE module)
{
    host_module = module;
    Paths::Init(module);
    Log::Start((Paths::Data() / L"log.txt").c_str());
    Log::Log("GW Companion %s starting", GW_COMPANION_VERSION);
    WorldMap::Init();
    MarkerLibrary::Init();

    gwca_module = LoadLibraryW((Paths::Folder() / L"gwca.dll").c_str());
    if (!gwca_module) {
        Log::Log("could not load gwca.dll from %s (error %lu)", Paths::Folder().string().c_str(), GetLastError());
        Log::Stop();
        FreeLibraryAndExitThread(module, 1);
    }

    GW::Initialize();
    GW::EnableHooks();
    GW::GameThread::EnableHooks();
    GW::GameThread::RegisterGameThreadCallback(&game_loop_entry, OnUpdate);
    state = State::Running;
    GW::Render::SetRenderCallback(OnRender);

    while (state != State::Terminated) {
        Sleep(100);
    }

    GW::GameThread::RemoveGameThreadCallback(&game_loop_entry);
    GW::Render::SetRenderCallback(nullptr);
    GW::DisableHooks();
    while (GW::Hook::GetInHookCount()) {
        Sleep(16);
    }
    Sleep(16);
    GW::Terminate();
    Sleep(160);
    Log::Log("GW Companion stopped");
    Log::Stop();

    if (wndproc_stuck) {
        // Something else is still calling through our window procedure, so this DLL has to stay
        return;
    }
    FreeLibrary(gwca_module);
    FreeLibraryAndExitThread(module, 0);
}
