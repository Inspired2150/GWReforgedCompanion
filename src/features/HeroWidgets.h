#pragma once

#include "HeroFrame.h"

// What the Hero window's pages are drawn with. Places are those of HeroFrame::Place.
namespace HeroWidgets {
    using HeroFrame::Place;

    constexpr ImU32 WHITE = IM_COL32(240, 238, 232, 255);
    constexpr ImU32 CREAM = IM_COL32(236, 226, 204, 255);
    constexpr ImU32 MUTED = IM_COL32(158, 152, 140, 255);
    constexpr ImU32 GOLD = IM_COL32(230, 208, 140, 255);

    void Write(const Place& place, float x, float y, float size, ImU32 colour, const std::string& words);
    float WidthOf(const Place& place, float size, const std::string& words);
    void Fill(const Place& place, float x0, float y0, float x1, float y1, ImU32 colour);
    void Rim(const Place& place, float x0, float y0, float x1, float y1, ImU32 colour, float thick = 1.f);
    // A dark plate as Guild Wars 2 lays under a part of a page
    void Plate(const Place& place, float x0, float y0, float x1, float y1, int alpha = 150);
    // A place for the mouse: ImGui's own button, unseen
    bool Hit(const Place& place, const char* id, float x0, float y0, float x1, float y1);
    void Tip(const std::string& words);
    bool Button(const Place& place, const char* id, float x, float y, float width, float height, const std::string& label, bool lit = false, bool enabled = true);
    // An ImGui window over part of a page, so that its pieces take the mouse and the keys; `covered` while something lies over it
    bool Region(const char* id, const Place& place, float x0, float y0, float x1, float y1, bool covered);
    void PushStyle(float k);
    void PopStyle();
}
