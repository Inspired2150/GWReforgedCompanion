#include "core/Common.h"

#include "core/Host.h"
#include "ui/CompanionWindow.h"

namespace {
    DWORD WINAPI HostThread(LPVOID module)
    {
        __try {
            Host::Run(static_cast<HMODULE>(module));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log::Log("the host stopped on an unexpected error");
        }
        return 0;
    }
} // namespace

extern "C" __declspec(dllexport) const char* GWCompanionVersion = GW_COMPANION_VERSION;

// The launcher calls this to unload the companion from a running game.
extern "C" __declspec(dllexport) void __cdecl Unload()
{
    Host::RequestUnload();
}

// The launcher calls this to open the companion window, bringing back its button if that was hidden.
extern "C" __declspec(dllexport) void __cdecl ShowSettings()
{
    CompanionWindow::Reveal();
}

BOOL WINAPI DllMain(const HMODULE module, const DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (const auto thread = CreateThread(nullptr, 0, HostThread, module, 0, nullptr)) {
            CloseHandle(thread);
        }
    }
    return TRUE;
}
