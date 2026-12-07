#pragma once

// Switching the screen off and on makes the game drop to a small resolution for a while. ImGui then squeezes every window
// into the smaller screen, and they stay there when the resolution comes back. This remembers where each window belongs
// at each screen size and puts it back.
namespace WindowKeeper {
    // Registers the remembered layouts with the settings. Call before Settings::Load.
    void Init();
    // Call once a frame, after everything has been drawn and before ImGui::EndFrame.
    void Update();
} // namespace WindowKeeper
