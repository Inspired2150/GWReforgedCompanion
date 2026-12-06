#pragma once

// The part of GW Companion that is not a feature: it starts GWCA, hooks the game's renderer and window, runs ImGui,
// and drives every feature. It lives on its own thread inside Guild Wars.
namespace Host {
    // Runs until the host is told to stop; called on the DLL's own thread.
    void Run(HMODULE module);

    // Ask the host to wind down. The DLL then unloads itself.
    void RequestUnload();

    HMODULE Module();
    bool IsRunning();
} // namespace Host
