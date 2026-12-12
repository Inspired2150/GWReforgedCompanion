#pragma once

// Guild Wars uses the right mouse button to turn the camera and hides the cursor while it is held, so "a right click" has
// to be told apart from the start of a camera turn. The host does that and features ask for the result here.
namespace Input {
    // Called by the host when the right button was pressed and released without the mouse moving.
    void PostRightClick(const ImVec2& position);

    // True once if a right click happened inside the rectangle since the last frame.
    bool ConsumeRightClickIn(const ImVec2& min, const ImVec2& max, ImVec2* position = nullptr);

    // Areas of one of our windows where a drag is the game's to handle, though merely pointing there is not: the press,
    // the movement while held and the release go to the game, nothing else does, so it raises no tooltips of its own.
    // `rest` is a harmless place to tell it the mouse has gone afterwards. To be asked every frame; lapses otherwise.
    void PassDrags(const ImVec2& min1, const ImVec2& max1, const ImVec2& min2, const ImVec2& max2, const ImVec2& rest);
    // For the host: whether this mouse message is part of such a drag. `after` is where to say the mouse went, or -1.
    bool PassedDrag(UINT message, WPARAM wparam, LPARAM lparam, LPARAM& after);
} // namespace Input
