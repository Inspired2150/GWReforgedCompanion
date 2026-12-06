#pragma once

// Guild Wars uses the right mouse button to turn the camera and hides the cursor while it is held, so "a right click" has
// to be told apart from the start of a camera turn. The host does that and features ask for the result here.
namespace Input {
    // Called by the host when the right button was pressed and released without the mouse moving.
    void PostRightClick(const ImVec2& position);

    // True once if a right click happened inside the rectangle since the last frame.
    bool ConsumeRightClickIn(const ImVec2& min, const ImVec2& max, ImVec2* position = nullptr);
} // namespace Input
