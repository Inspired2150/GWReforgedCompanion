#pragma once

// A tick box as Guild Wars 2's options window has them: its own art, the label after it in the game's lettering. Used
// like ImGui::Checkbox, inside any ImGui window.
namespace GwCheckBox {
    // True when it was clicked. `colour` is the label's; the default is the options window's off-white.
    bool Draw(const char* label, bool* value, ImU32 colour = IM_COL32(232, 228, 218, 255), float row_width = 0.f);

    // The room one takes, box and label
    float Width(const char* label);
}
