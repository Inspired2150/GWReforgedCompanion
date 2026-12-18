#pragma once

#include <algorithm>
#include <cmath>

namespace HudLayout {
    // At normal interface size the artwork keeps its native pixel dimensions
    // on taller displays. Retain the compact layout below 1080p.
    constexpr float Scale(float height)
    {
        return std::clamp(height / 1080.f, 0.25f, 1.f);
    }

    // The four weapon tiles and eight skill slots share a baseline. Pet and
    // cast bars use these same coordinates for their anchors.
    struct Bar {
        float scale;
        float slot;
        float pitch;
        float half_width;
        float centre;
        float bottom;
        float top;
        float left;
        float right;
        float globe_radius;
        float globe_y;

        Bar(float width, float height, float size, float raise)
            : scale(Scale(height) * size), slot(52.f * scale), pitch(55.f * scale), half_width(slot + 3.f * pitch),
              centre(std::round(width / 2.f)), bottom(std::round(height - raise * scale)), top(bottom - slot),
              left(std::round(centre - 51.f * scale - half_width)), right(std::round(centre + 51.f * scale)),
              globe_radius(50.f * scale), globe_y(bottom - 42.f * scale) {}
    };
}
