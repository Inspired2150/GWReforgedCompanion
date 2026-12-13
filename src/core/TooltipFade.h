#pragma once

// Tooltips as Guild Wars 2 brings them up: after a moment, fading in, and fading out once the mouse has moved off.
// Works on whatever tooltip windows were drawn in the frame, so nothing that shows one has to know. Render thread.
namespace TooltipFade {
    // Between ImGui::Render and drawing what it made
    void Apply(ImDrawData* data, float delta_seconds);
    // Before the ImGui context goes
    void Shutdown();
    // Seconds a tooltip waits before it starts to show
    float& Delay();
    // Seconds it takes to fade in, and out again; 0 for none
    float& Fade();
} // namespace TooltipFade
