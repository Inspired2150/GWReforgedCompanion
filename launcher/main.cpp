// GW Companion launcher: finds your running Guild Wars clients and loads GW Companion into them.

#include <Windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "../src/core/Fonts.h"
#include "../src/ui/GwUi.h"
#include "update.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {
    constexpr int kWidth = 780;
    constexpr int kHeight = 540;
    constexpr float kTitleBar = 46.f;
    constexpr wchar_t kGameWindowClass[] = L"ArenaNet_Dx_Window_Class";
    constexpr wchar_t kDllName[] = L"GWCompanion.dll";
    constexpr int kIcon = 101; // app.rc

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11RenderTargetView* target_view = nullptr;
    ID3D11ShaderResourceView* emblem = nullptr; // the icon, for the window itself

    struct Client {
        DWORD pid = 0;
        HWND window = nullptr;
        std::string title;
        bool loaded = false;
        uintptr_t module_base = 0;
        std::wstring module_path; // where the loaded copy came from
    };

    std::vector<Client> clients;
    std::string status = "Looking for Guild Wars...";
    ImU32 status_color = GwUi::kMuted;
    bool auto_load = false;
    bool close_after_load = false;
    std::vector<DWORD> auto_attempted;
    std::filesystem::path dll_path;
    DWORD last_scan = 0;

    // updating
    bool update_later = false;           // the banner was put away
    bool update_unasked = false;         // --update: take a newer version without being asked
    std::vector<DWORD> to_reload;        // clients to load into again, once the new version is in place
    DWORD unload_since = 0;              // when the clients were asked to let go, before installing
    bool restart_wanted = false;
    DWORD started = 0;
    bool close_wanted = false;           // loaded automatically, and set to close after that

    std::string Narrow(const std::wstring& text)
    {
        if (text.empty()) {
            return {};
        }
        const auto size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
        return out;
    }

    std::filesystem::path SettingsFile()
    {
        wchar_t path[MAX_PATH] = {};
        if (const auto size = GetEnvironmentVariableW(L"USERPROFILE", path, MAX_PATH); size > 0 && size < MAX_PATH) {
            auto folder = std::filesystem::path(path) / L"Documents" / L"GWReforgedCompanion";
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            return folder / L"launcher.ini";
        }
        return L"launcher.ini";
    }

    void LoadSettings()
    {
        auto_load = GetPrivateProfileIntW(L"launcher", L"auto_load", 0, SettingsFile().c_str()) != 0;
        close_after_load = GetPrivateProfileIntW(L"launcher", L"close_after_load", 0, SettingsFile().c_str()) != 0;
    }

    void SaveSettings()
    {
        WritePrivateProfileStringW(L"launcher", L"auto_load", auto_load ? L"1" : L"0", SettingsFile().c_str());
        WritePrivateProfileStringW(L"launcher", L"close_after_load", close_after_load ? L"1" : L"0", SettingsFile().c_str());
    }

    void SetStatus(const std::string& text, const ImU32 color)
    {
        status = text;
        status_color = color;
    }

    // ---- finding Guild Wars and what we have loaded into it ----

    bool FindModule(const DWORD pid, uintptr_t& base, std::wstring& from)
    {
        base = 0;
        from.clear();
        const auto process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (!process) {
            return false;
        }
        HMODULE modules[1024];
        DWORD needed = 0;
        bool found = false;
        if (EnumProcessModulesEx(process, modules, sizeof(modules), &needed, LIST_MODULES_32BIT)) {
            const auto count = std::min<size_t>(needed / sizeof(HMODULE), std::size(modules));
            for (size_t i = 0; i < count && !found; i++) {
                wchar_t name[MAX_PATH] = {};
                if (GetModuleFileNameExW(process, modules[i], name, MAX_PATH) && _wcsicmp(std::filesystem::path(name).filename().c_str(), kDllName) == 0) {
                    base = reinterpret_cast<uintptr_t>(modules[i]);
                    from = name;
                    found = true;
                }
            }
        }
        CloseHandle(process);
        return found;
    }

    BOOL CALLBACK CollectWindows(const HWND window, const LPARAM lparam)
    {
        wchar_t class_name[64] = {};
        GetClassNameW(window, class_name, static_cast<int>(std::size(class_name)));
        if (wcscmp(class_name, kGameWindowClass) != 0) {
            return TRUE;
        }
        Client client;
        client.window = window;
        GetWindowThreadProcessId(window, &client.pid);
        wchar_t title[256] = {};
        GetWindowTextW(window, title, static_cast<int>(std::size(title)));
        client.title = Narrow(title);
        client.loaded = FindModule(client.pid, client.module_base, client.module_path);
        reinterpret_cast<std::vector<Client>*>(lparam)->push_back(std::move(client));
        return TRUE;
    }

    void Scan()
    {
        std::vector<Client> found;
        EnumWindows(CollectWindows, reinterpret_cast<LPARAM>(&found));
        std::ranges::sort(found, [](const Client& a, const Client& b) { return a.pid < b.pid; });
        clients = std::move(found);
        std::erase_if(auto_attempted, [](const DWORD pid) { return std::ranges::none_of(clients, [pid](const Client& client) { return client.pid == pid; }); });
    }

    // ---- loading and unloading ----

    template <class T>
    bool Read(const HANDLE process, const uintptr_t at, T& value)
    {
        return ReadProcessMemory(process, reinterpret_cast<LPCVOID>(at), &value, sizeof(value), nullptr) != 0;
    }

    // Where a function GW Companion offers is, going by the copy in the game's memory: right whichever build was loaded,
    // even when the file on disk has been replaced since.
    uintptr_t RemoteFunction(const HANDLE process, const uintptr_t base, const char* name)
    {
        IMAGE_DOS_HEADER dos = {};
        IMAGE_NT_HEADERS32 headers = {};
        IMAGE_EXPORT_DIRECTORY exports = {};
        if (!Read(process, base, dos) || !Read(process, base + dos.e_lfanew, headers)) {
            return 0;
        }
        const auto directory = headers.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!directory.VirtualAddress || !Read(process, base + directory.VirtualAddress, exports)) {
            return 0;
        }
        const std::string wanted = name;
        for (DWORD i = 0; i < exports.NumberOfNames; i++) {
            DWORD name_at = 0;
            std::string found(wanted.size() + 1, 1);
            if (!Read(process, base + exports.AddressOfNames + i * sizeof(DWORD), name_at) || !ReadProcessMemory(process, reinterpret_cast<LPCVOID>(base + name_at), found.data(), found.size(), nullptr)) {
                continue;
            }
            WORD ordinal = 0;
            DWORD function = 0;
            if (found.back() == 0 && found.compare(0, wanted.size(), wanted) == 0 && Read(process, base + exports.AddressOfNameOrdinals + i * sizeof(WORD), ordinal) &&
                Read(process, base + exports.AddressOfFunctions + ordinal * sizeof(DWORD), function)) {
                return base + function;
            }
        }
        return 0;
    }

    bool RunRemote(const HANDLE process, LPTHREAD_START_ROUTINE routine, LPVOID argument, DWORD& exit_code)
    {
        const auto thread = CreateRemoteThread(process, nullptr, 0, routine, argument, 0, nullptr);
        if (!thread) {
            return false;
        }
        WaitForSingleObject(thread, 8000);
        GetExitCodeThread(thread, &exit_code);
        CloseHandle(thread);
        return true;
    }

    bool Load(const Client& client, std::string& error)
    {
        if (!std::filesystem::exists(dll_path)) {
            error = "GWCompanion.dll is missing from the launcher's folder.";
            return false;
        }
        const auto process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, client.pid);
        if (!process) {
            error = GetLastError() == ERROR_ACCESS_DENIED ? "Windows would not let the launcher into Guild Wars. Run the launcher as administrator." : "Could not open the Guild Wars process.";
            return false;
        }
        const auto path = dll_path.wstring();
        const auto bytes = (path.size() + 1) * sizeof(wchar_t);
        const auto remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        bool ok = false;
        if (remote && WriteProcessMemory(process, remote, path.c_str(), bytes, nullptr)) {
            const auto load_library = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
            DWORD result = 0;
            ok = RunRemote(process, load_library, remote, result) && result != 0;
            if (!ok) {
                error = "Guild Wars refused to load GWCompanion.dll.";
            }
        }
        else {
            error = "Could not write into the Guild Wars process.";
        }
        if (remote) {
            VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        }
        CloseHandle(process);
        return ok;
    }

    // Runs one of GW Companion's functions inside the game. `missing` is what to say if that copy does not have it.
    bool Call(const Client& client, const char* name, const char* missing, std::string& error)
    {
        const auto process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, client.pid);
        if (!process) {
            error = GetLastError() == ERROR_ACCESS_DENIED ? "Windows would not let the launcher into Guild Wars. Run the launcher as administrator." : "Could not open the Guild Wars process.";
            return false;
        }
        const auto function = client.module_base ? RemoteFunction(process, client.module_base, name) : 0;
        bool ok = false;
        if (!function) {
            error = missing;
        }
        else {
            DWORD result = 0;
            ok = RunRemote(process, reinterpret_cast<LPTHREAD_START_ROUTINE>(function), nullptr, result);
            if (!ok) {
                error = "Guild Wars did not answer.";
            }
        }
        CloseHandle(process);
        return ok;
    }

    void LoadInto(const Client& client)
    {
        std::string error;
        if (Load(client, error)) {
            SetStatus("Loaded into " + (client.title.empty() ? std::string("Guild Wars") : client.title) + ".", IM_COL32(110, 200, 100, 255));
            Scan();
        }
        else {
            SetStatus(error, GwUi::kRed);
        }
    }

    // ---- Direct3D 11 ----

    void CreateTarget()
    {
        ID3D11Texture2D* back_buffer = nullptr;
        swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer));
        device->CreateRenderTargetView(back_buffer, nullptr, &target_view);
        back_buffer->Release();
    }

    bool CreateDevice(const HWND window)
    {
        DXGI_SWAP_CHAIN_DESC desc = {};
        desc.BufferCount = 2;
        desc.BufferDesc.Width = 0;
        desc.BufferDesc.Height = 0;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BufferDesc.RefreshRate.Numerator = 60;
        desc.BufferDesc.RefreshRate.Denominator = 1;
        desc.Flags = 0;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.OutputWindow = window;
        desc.SampleDesc.Count = 1;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        constexpr D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL level;
        if (D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &desc, &swap_chain, &device, &level, &context) != S_OK) {
            return false;
        }
        CreateTarget();
        return true;
    }

    void ReleaseTarget()
    {
        if (target_view) {
            target_view->Release();
            target_view = nullptr;
        }
    }

    void CreateEmblem(const HINSTANCE instance)
    {
        constexpr int size = 96;
        const auto icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(kIcon), IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
        ICONINFO info = {};
        if (!icon || !GetIconInfo(icon, &info)) {
            return;
        }
        BITMAPINFO format = {};
        format.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB};
        std::vector<uint32_t> pixels(size * size);
        const auto screen = GetDC(nullptr);
        const bool read = GetDIBits(screen, info.hbmColor, 0, size, pixels.data(), &format, DIB_RGB_COLORS) == size;
        ReleaseDC(nullptr, screen);
        DeleteObject(info.hbmColor);
        DeleteObject(info.hbmMask);
        DestroyIcon(icon);
        if (!read) {
            return;
        }
        const D3D11_TEXTURE2D_DESC desc = {size, size, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE};
        const D3D11_SUBRESOURCE_DATA data = {pixels.data(), size * sizeof(uint32_t)};
        ID3D11Texture2D* texture = nullptr;
        if (SUCCEEDED(device->CreateTexture2D(&desc, &data, &texture))) {
            device->CreateShaderResourceView(texture, nullptr, &emblem);
            texture->Release();
        }
    }

    // ---- the window ----

    LRESULT CALLBACK WindowProc(const HWND window, const UINT message, const WPARAM wparam, const LPARAM lparam)
    {
        if (ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
            return TRUE;
        }
        switch (message) {
            case WM_NCHITTEST: {
                POINT point = {static_cast<LONG>(static_cast<short>(LOWORD(lparam))), static_cast<LONG>(static_cast<short>(HIWORD(lparam)))};
                ScreenToClient(window, &point);
                // the strip across the top drags the window, except where the buttons are
                if (point.y >= 0 && point.y < static_cast<LONG>(kTitleBar) && point.x < kWidth - 110) {
                    return HTCAPTION;
                }
                return HTCLIENT;
            }
            case WM_SIZE:
                if (device && wparam != SIZE_MINIMIZED) {
                    ReleaseTarget();
                    swap_chain->ResizeBuffers(0, LOWORD(lparam), HIWORD(lparam), DXGI_FORMAT_UNKNOWN, 0);
                    CreateTarget();
                }
                return 0;
            case WM_SYSCOMMAND:
                if ((wparam & 0xfff0) == SC_KEYMENU) {
                    return 0;
                }
                break;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    void DrawBrand(ImDrawList* draw_list, const ImVec2& origin)
    {
        if (emblem) {
            draw_list->AddImage(reinterpret_cast<ImTextureID>(emblem), {origin.x + 14.f, origin.y + 28.f}, {origin.x + 98.f, origin.y + 112.f});
        }
        ImGui::PushFont(Fonts::Main(), Fonts::Px(Fonts::Size::large));
        draw_list->AddText({origin.x + 112.f, origin.y + 38.f}, GwUi::kGold, "GW Companion");
        ImGui::PopFont();
        draw_list->AddText({origin.x + 114.f, origin.y + 84.f}, GwUi::kMuted, "Load it into a Guild Wars client, or take it back out.");
    }

    void DrawClients(ImDrawList* draw_list, const ImVec2& origin, const float width)
    {
        constexpr auto row_height = 64.f;
        auto y = origin.y;
        if (clients.empty()) {
            const char* message = "No Guild Wars client is running.";
            const char* hint = "Start the game and it will appear here.";
            const auto size = ImGui::CalcTextSize(message);
            draw_list->AddText({origin.x + (width - size.x) / 2.f, y + 70.f}, GwUi::kCream, message);
            const auto hint_size = ImGui::CalcTextSize(hint);
            draw_list->AddText({origin.x + (width - hint_size.x) / 2.f, y + 94.f}, GwUi::kMuted, hint);
            return;
        }
        const Client* to_load = nullptr;
        const Client* to_unload = nullptr;
        const Client* to_show = nullptr;
        for (size_t i = 0; i < clients.size(); i++) {
            const auto& client = clients[i];
            const ImVec2 min{origin.x, y};
            const ImVec2 max{origin.x + width, y + row_height};
            draw_list->AddRectFilledMultiColor(min, max, GwUi::kCardTop, GwUi::kCardTop, GwUi::kCard, GwUi::kCard);
            draw_list->AddRect(min, max, client.loaded ? GwUi::kGoldDim : GwUi::kEdgeSoft, 5.f);
            GwUi::Diamond(draw_list, {min.x + 22.f, min.y + row_height / 2.f}, 6.f, client.loaded ? GwUi::kGold : GwUi::kTrackOff);

            const auto name = client.title.empty() ? std::string("Guild Wars") : client.title;
            draw_list->AddText({min.x + 42.f, min.y + 11.f}, GwUi::kCream, name.c_str());
            char detail[96];
            snprintf(detail, sizeof(detail), "process %lu   %s", client.pid, client.loaded ? "GW Companion is loaded" : "GW Companion is not loaded");
            draw_list->AddText({min.x + 42.f, min.y + 34.f}, client.loaded ? GwUi::kGold : GwUi::kMuted, detail);

            ImGui::PushID(static_cast<int>(client.pid));
            const ImVec2 button_size{108.f, 34.f};
            ImGui::SetCursorScreenPos({max.x - button_size.x - 14.f, min.y + (row_height - button_size.y) / 2.f});
            if (client.loaded) {
                if (ImGui::Button(ICON_FA_POWER_OFF "  Unload", button_size)) {
                    to_unload = &client;
                }
                // opens the companion window in the game, and brings its compass button back if it was hidden
                ImGui::SetCursorScreenPos({max.x - button_size.x * 2.f - 24.f, min.y + (row_height - button_size.y) / 2.f});
                if (ImGui::Button(ICON_FA_COG "  Settings", button_size)) {
                    to_show = &client;
                }
            }
            else {
                ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(96, 78, 42, 255));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(128, 104, 56, 255));
                if (ImGui::Button(ICON_FA_PLAY "  Load", button_size)) {
                    to_load = &client;
                }
                ImGui::PopStyleColor(2);
            }
            ImGui::PopID();
            y += row_height + 10.f;
        }
        if (to_load) {
            LoadInto(*to_load);
        }
        else if (to_show) {
            std::string error;
            if (Call(*to_show, "ShowSettings", "The copy in the game is older than this launcher. Unload it, then load it again.", error)) {
                SetStatus("Opened the settings in the game.", GwUi::kGold);
                if (IsIconic(to_show->window)) {
                    ShowWindow(to_show->window, SW_RESTORE);
                }
                SetForegroundWindow(to_show->window);
            }
            else {
                SetStatus(error, GwUi::kRed);
            }
        }
        else if (to_unload) {
            std::string error;
            if (Call(*to_unload, "Unload", "This copy cannot be unloaded from outside. Use Unload in its own window.", error)) {
                SetStatus("Asked GW Companion to unload.", GwUi::kGold);
            }
            else {
                SetStatus(error, GwUi::kRed);
            }
            last_scan = 0;
        }
    }

    // ---- updating ----

    std::filesystem::path Folder()
    {
        return dll_path.parent_path();
    }

    // Whether a client runs the copy that sits beside this launcher, which the update is about to replace
    bool RunsOurs(const Client& client)
    {
        return client.loaded && _wcsicmp(client.module_path.c_str(), dll_path.c_str()) == 0;
    }

    // Starts the launcher again from this folder, to load into the clients that were unloaded
    bool Restart()
    {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        // this program was renamed out of the way if it is the one that was replaced: the new one has its old name
        auto path = std::filesystem::path(exe);
        if (path.extension().wstring().starts_with(L".old")) {
            path.replace_extension();
        }
        std::wstring command = L"\"" + path.wstring() + L"\" --after " + std::to_wstring(GetCurrentProcessId());
        for (const auto pid : to_reload) {
            command += L" --reload " + std::to_wstring(pid);
        }
        STARTUPINFOW startup = {sizeof(startup)};
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, path.parent_path().c_str(), &startup, &process)) {
            return false;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }

    // Once the new files are fetched: take the old copy out of the game, swap the files, start again
    void CarryOnUpdating()
    {
        const auto update = Update::Get();
        if (update_unasked && update.stage == Update::Stage::Available) {
            update_unasked = false;
            Update::Download();
        }
        if (update.stage != Update::Stage::Ready) {
            return;
        }
        if (!unload_since) {
            to_reload.clear();
            for (const auto& client : clients) {
                if (RunsOurs(client)) {
                    std::string error;
                    if (Call(client, "Unload", "", error)) {
                        to_reload.push_back(client.pid);
                    }
                }
            }
            unload_since = GetTickCount();
            return;
        }
        const bool held = std::ranges::any_of(clients, [](const Client& client) { return RunsOurs(client); });
        if (held && GetTickCount() - unload_since < 10000) {
            last_scan = 0; // look again at once
            return;
        }
        std::string error;
        if (Update::Install(Folder(), error)) {
            restart_wanted = Restart();
            if (!restart_wanted) {
                SetStatus("Updated. Close this window and start the launcher again.", GwUi::kGold);
            }
        }
        else {
            // nothing changed: the old copy goes back where it was
            Scan();
            for (const auto& client : clients) {
                if (!client.loaded && std::ranges::find(to_reload, client.pid) != to_reload.end()) {
                    LoadInto(client);
                }
            }
            SetStatus(error, GwUi::kRed);
        }
        unload_since = 0;
    }

    // The strip that offers a newer version, and tells how fetching it goes. Returns the height it takes.
    float DrawUpdate(ImDrawList* draw_list, const ImVec2& origin, const float width)
    {
        const auto update = Update::Get();
        const bool offering = update.stage == Update::Stage::Available && !update_later;
        const bool busy = update.stage == Update::Stage::Downloading || update.stage == Update::Stage::Ready;
        const bool failed = update.stage == Update::Stage::Failed && !update_later;
        if (!offering && !busy && !failed) {
            return 0.f;
        }
        constexpr float height = 56.f;
        const ImVec2 max{origin.x + width, origin.y + height};
        draw_list->AddRectFilledMultiColor(origin, max, IM_COL32(74, 58, 28, 235), IM_COL32(74, 58, 28, 235), IM_COL32(46, 36, 20, 235), IM_COL32(46, 36, 20, 235));
        draw_list->AddRect(origin, max, GwUi::kGold, 5.f);
        const auto title = failed ? std::string("Could not update") : (busy ? "Updating to version " : "Version ") + update.version + (busy ? "" : " is available");
        draw_list->AddText({origin.x + 16.f, origin.y + 8.f}, GwUi::kCream, title.c_str());
        const auto detail = failed ? update.error : std::string("You have version ") + Update::Version() + ".";
        if (!busy) {
            draw_list->AddText({origin.x + 16.f, origin.y + 31.f}, failed ? GwUi::kRed : GwUi::kMuted, detail.c_str());
        }
        else {
            // how far the download has come, then the swap
            const ImVec2 bar_min{origin.x + 16.f, origin.y + 34.f};
            const ImVec2 bar_max{max.x - 16.f, origin.y + 44.f};
            const float done = update.stage == Update::Stage::Ready ? 1.f : update.progress;
            draw_list->AddRectFilled(bar_min, bar_max, GwUi::kTrackOff, 4.f);
            draw_list->AddRectFilled(bar_min, {bar_min.x + (bar_max.x - bar_min.x) * done, bar_max.y}, GwUi::kGold, 4.f);
        }
        if (offering || failed) {
            ImGui::SetCursorScreenPos({max.x - 248.f, origin.y + 11.f});
            if (ImGui::Button(failed ? ICON_FA_REDO "  Try again" : ICON_FA_DOWNLOAD "  Update", {112.f, 34.f})) {
                Update::Download();
            }
            ImGui::SetCursorScreenPos({max.x - 128.f, origin.y + 11.f});
            if (failed) {
                if (ImGui::Button("By hand", {112.f, 34.f})) {
                    ShellExecuteW(nullptr, L"open", Update::kDownloadPage, nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
            else if (ImGui::Button("Later", {112.f, 34.f})) {
                update_later = true;
            }
        }
        return height + 12.f;
    }

    void DrawInterface(bool& running)
    {
        ImGui::SetNextWindowPos({0.f, 0.f});
        ImGui::SetNextWindowSize({static_cast<float>(kWidth), static_cast<float>(kHeight)});
        GwUi::PushTheme();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto origin = ImGui::GetWindowPos();

        draw_list->AddRectFilledMultiColor(origin, {origin.x + kWidth, origin.y + kHeight}, IM_COL32(24, 21, 18, 255), IM_COL32(24, 21, 18, 255), IM_COL32(13, 12, 11, 255), IM_COL32(13, 12, 11, 255));
        draw_list->AddRect(origin, {origin.x + kWidth, origin.y + kHeight}, GwUi::kEdge);
        draw_list->AddRect({origin.x + 3.f, origin.y + 3.f}, {origin.x + kWidth - 3.f, origin.y + kHeight - 3.f}, IM_COL32(255, 235, 190, 16));

        // window buttons
        ImGui::SetCursorScreenPos({origin.x + kWidth - 92.f, origin.y + 8.f});
        if (ImGui::InvisibleButton("##minimise", {38.f, 30.f})) {
            ShowWindow(GetActiveWindow(), SW_MINIMIZE);
        }
        const auto minimise_hover = ImGui::IsItemHovered();
        ImGui::SetCursorScreenPos({origin.x + kWidth - 50.f, origin.y + 8.f});
        if (ImGui::InvisibleButton("##close", {38.f, 30.f})) {
            running = false;
        }
        const auto close_hover = ImGui::IsItemHovered();
        draw_list->AddText({origin.x + kWidth - 80.f, origin.y + 14.f}, minimise_hover ? GwUi::kGold : GwUi::kMuted, ICON_FA_MINUS);
        draw_list->AddText({origin.x + kWidth - 38.f, origin.y + 14.f}, close_hover ? GwUi::kGold : GwUi::kMuted, ICON_FA_TIMES);

        DrawBrand(draw_list, origin);
        GwUi::Ornament(draw_list, {origin.x + 32.f, origin.y + 136.f}, kWidth - 64.f);

        // which version this is, by the window's buttons
        const auto version = std::string("version ") + Update::Version();
        draw_list->AddText({origin.x + kWidth - 112.f - ImGui::CalcTextSize(version.c_str()).x, origin.y + 14.f}, GwUi::kMuted, version.c_str());

        // a newer version, then the clients
        const float banner = DrawUpdate(draw_list, {origin.x + 32.f, origin.y + 152.f}, kWidth - 64.f);
        const ImVec2 list_origin{origin.x + 32.f, origin.y + 158.f + banner};
        DrawClients(draw_list, list_origin, kWidth - 64.f);

        // footer: options and status
        const auto footer_y = origin.y + kHeight - 112.f;
        draw_list->AddRectFilled({origin.x + 1.f, footer_y}, {origin.x + kWidth - 1.f, origin.y + kHeight - 1.f}, IM_COL32(10, 9, 8, 200));
        draw_list->AddLine({origin.x + 1.f, footer_y}, {origin.x + kWidth - 1.f, footer_y}, GwUi::kEdgeSoft);
        ImGui::SetCursorScreenPos({origin.x + 32.f, footer_y + 16.f});
        ImGui::BeginGroup();
        if (ImGui::Checkbox("Load automatically when a client starts", &auto_load)) {
            SaveSettings();
        }
        if (ImGui::Checkbox("Close this window after loading", &close_after_load)) {
            SaveSettings();
        }
        ImGui::EndGroup();
        draw_list->AddCircleFilled({origin.x + 38.f, footer_y + 90.f}, 4.f, status_color);
        draw_list->AddText({origin.x + 52.f, footer_y + 82.f}, status_color, status.c_str());
        ImGui::SetCursorScreenPos({origin.x + kWidth - 212.f, footer_y + 18.f});
        if (ImGui::Button(ICON_FA_REDO "  Look again", {180.f, 34.f})) {
            Scan();
        }
        ImGui::SetCursorScreenPos({origin.x + kWidth - 212.f, footer_y + 62.f});
        if (ImGui::Button(ICON_FA_SHIELD_ALT "  Restart as administrator", {180.f, 34.f})) {
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", exe, nullptr, nullptr, SW_SHOWNORMAL)) > 32) {
                running = false;
            }
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
        GwUi::PopTheme();
    }
} // namespace

int WINAPI wWinMain(const HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    // --update takes a newer version without asking; --after and --reload come from the launcher this one replaces
    std::vector<DWORD> reload;
    int count = 0;
    if (const auto arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; i++) {
            const std::wstring argument = arguments[i];
            if (argument == L"--update") {
                update_unasked = true;
            }
            else if (argument == L"--reload" && i + 1 < count) {
                reload.push_back(wcstoul(arguments[++i], nullptr, 10));
            }
            else if (argument == L"--after" && i + 1 < count) {
                if (const auto before = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(arguments[++i], nullptr, 10))) {
                    WaitForSingleObject(before, 5000);
                    CloseHandle(before);
                }
            }
        }
        LocalFree(arguments);
    }
    ImGui_ImplWin32_EnableDpiAwareness();
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    dll_path = std::filesystem::path(exe).parent_path() / kDllName;
    LoadSettings();
    Update::CleanUp(Folder());
    Update::Check();
    started = GetTickCount();

    WNDCLASSEXW window_class = {sizeof(window_class), CS_CLASSDC | CS_DROPSHADOW, WindowProc, 0, 0, instance, LoadIconW(instance, MAKEINTRESOURCEW(kIcon)), LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"GWCompanionLauncher", nullptr};
    RegisterClassExW(&window_class);
    const auto window = CreateWindowExW(0, window_class.lpszClassName, L"GW Companion", WS_POPUP | WS_MINIMIZEBOX | WS_VISIBLE, 0, 0, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    // centre on the screen
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    SetWindowPos(window, nullptr, work.left + ((work.right - work.left) - kWidth) / 2, work.top + ((work.bottom - work.top) - kHeight) / 2, kWidth, kHeight, SWP_NOZORDER);
    const DWORD corners = 2; // DWMWCP_ROUND, where the system supports it
    DwmSetWindowAttribute(window, 33, &corners, sizeof(corners));

    if (!CreateDevice(window)) {
        MessageBoxW(nullptr, L"Could not start Direct3D 11.", L"GW Companion", MB_OK | MB_ICONERROR);
        return 1;
    }

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    Fonts::Build();
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(device, context);
    CreateEmblem(instance);

    Scan();
    SetStatus(clients.empty() ? "Waiting for Guild Wars to start." : "Ready.", GwUi::kMuted);
    // started from inside the zip, the launcher is alone in a temporary folder
    if (!std::filesystem::exists(dll_path)) {
        SetStatus("Extract the whole zip first: GWCompanion.dll is not beside the launcher.", GwUi::kRed);
    }

    // back into the games the old version was taken out of
    for (const auto pid : reload) {
        const auto client = std::ranges::find_if(clients, [pid](const Client& entry) { return entry.pid == pid; });
        if (client != clients.end() && !client->loaded) {
            auto_attempted.push_back(pid);
            LoadInto(*client);
        }
    }

    bool running = true;
    DWORD checked = started;
    MSG message = {};
    while (running) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            if (message.message == WM_QUIT) {
                running = false;
            }
        }
        if (!running) {
            break;
        }

        const auto now = GetTickCount();
        if (now - last_scan > 800) {
            last_scan = now;
            Scan();
            // (not while files are being swapped: that would put the old copy straight back)
            if (auto_load && Update::Get().stage != Update::Stage::Ready) {
                for (const auto& client : clients) {
                    if (!client.loaded && std::ranges::find(auto_attempted, client.pid) == auto_attempted.end()) {
                        auto_attempted.push_back(client.pid);
                        LoadInto(client);
                        close_wanted = close_after_load;
                    }
                }
            }
        }

        // look for a newer version now and then while left open
        if (now - checked > 6 * 60 * 60 * 1000) {
            checked = now;
            Update::Check();
        }
        CarryOnUpdating();
        if (restart_wanted) {
            break;
        }
        // closing after an automatic load waits until it is known whether there is something newer to offer
        if (close_wanted) {
            const auto stage = Update::Get().stage;
            if (stage == Update::Stage::Current || (stage == Update::Stage::Checking && now - started > 8000)) {
                running = false;
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        DrawInterface(running);
        ImGui::Render();
        constexpr float clear[4] = {0.05f, 0.05f, 0.05f, 1.f};
        context->OMSetRenderTargets(1, &target_view, nullptr);
        context->ClearRenderTargetView(target_view, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swap_chain->Present(1, 0);
    }

    Update::Shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    ReleaseTarget();
    if (emblem) emblem->Release();
    if (swap_chain) swap_chain->Release();
    if (context) context->Release();
    if (device) device->Release();
    DestroyWindow(window);
    UnregisterClassW(window_class.lpszClassName, instance);
    return 0;
}
