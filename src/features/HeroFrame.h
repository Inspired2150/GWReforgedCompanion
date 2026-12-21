#pragma once

#include "../core/Common.h"

// What the pages of the Hero window share, so that going from one to another changes only what is in it: the painted
// body, the rail of pages down its left, the title bar with its emblem and the close box. Places are in the pixels of the
// Guild Wars 2 screenshot the window copies, where (80, 30) is its top left corner and a pixel is `k` of the screen's.
namespace HeroFrame {
    constexpr float LEFT = 80.f;
    constexpr float TOP = 30.f;
    constexpr float WIDE = 1017.f;
    constexpr float TALL = 767.f;

    enum Rail { Equipment, Bags, Build, Training, Quests, Options, Achievements, Map, RailCount };

    struct Place {
        ImDrawList* draw_list = nullptr;
        ImVec2 origin;
        float k = 1.f;

        [[nodiscard]] ImVec2 At(const float x, const float y) const { return {std::round(origin.x + (x - LEFT) * k), std::round(origin.y + (y - TOP) * k)}; }
    };

    // The body, rail, title bar and emblem; `page` and `key` are written after "Hero"
    void Paint(const Place& place, const char* page, const char* key, bool close_hovered);
    // The close box, for hit testing
    void CloseBox(const Place& place, ImVec2& min, ImVec2& max);

    // The rail: its icons over what Paint drew, the current page lit
    void DrawRail(const Place& place, int chosen, int hovered);
    void RailBox(const Place& place, int entry, ImVec2& min, ImVec2& max);
    const char* RailName(int entry);
}
