#pragma once

#include <imgui.h>

#ifdef RGB
#undef RGB
#endif

using Color = ImU32;

namespace Colors {
    // A color stored in settings as a plain number; reflected so it is saved as that number.
    struct SettingColor {
        Color value;

        constexpr SettingColor(const Color c = 0)
            : value(c) {}

        constexpr operator Color&() { return value; }
        constexpr operator const Color&() const { return value; }
    };

    static constexpr Color ARGB(const int a, const int r, const int g, const int b)
    {
        return static_cast<Color>(a) << IM_COL32_A_SHIFT | static_cast<Color>(r) << IM_COL32_R_SHIFT | static_cast<Color>(g) << IM_COL32_G_SHIFT | static_cast<Color>(b) << IM_COL32_B_SHIFT;
    }

    static constexpr Color RGB(const int r, const int g, const int b)
    {
        return ARGB(0xFF, r, g, b);
    }

    static constexpr Color Black() { return RGB(0, 0, 0); }
    static constexpr Color White() { return RGB(0xFF, 0xFF, 0xFF); }
    static constexpr Color Red() { return RGB(0xFF, 0x0, 0x0); }
    static constexpr Color Green() { return RGB(0x0, 0xFF, 0x0); }
} // namespace Colors
