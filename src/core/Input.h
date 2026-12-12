#pragma once

// Guild Wars uses the right mouse button to turn the camera and hides the cursor while it is held, so "a right click" has
// to be told apart from the start of a camera turn. The host does that and features ask for the result here.
namespace Input {
    // Called by the host when the right button was pressed and released without the mouse moving.
    void PostRightClick(const ImVec2& position);

    // True once if a right click happened inside the rectangle since the last frame.
    bool ConsumeRightClickIn(const ImVec2& min, const ImVec2& max, ImVec2* position = nullptr);

    // A drag that begins in this area of the screen is told to the game as if it began at `as_if`: for turning a figure
    // that is shown somewhere else than where the game has it. To be asked every frame; lapses otherwise.
    void RemapDrag(const ImVec2& min, const ImVec2& max, const ImVec2& as_if);
    // For the host: whether this mouse message belongs to such a drag, and if so where the game is to think it was.
    bool RemappedDrag(UINT message, WPARAM wparam, LPARAM lparam, LPARAM& told);
} // namespace Input
