#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include "../core/Fonts.h"
#include "../core/Textures.h"
#include "../core/WindowLook.h"
#include "HeroFrame.h"

namespace {
    IDirect3DTexture9* Art(const char* name)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[name];
        if (!entry) {
            entry = Textures::FromAsset((std::string("gw2/inventory/") + name).c_str());
        }
        return entry ? *entry : nullptr;
    }

    void Stroke(ImDrawList* draw_list, const char* art, const ImVec2& min, const ImVec2& max, const float u0, const float v0, const float u1, const float v1)
    {
        if (const auto picture = Art(art)) {
            draw_list->AddImage(picture, min, max, {u0, v0}, {u1, v1});
        }
    }

    // The window's lettering: outlined, with a shadow. Returns its width, in the screenshot's pixels.
    float Write(const HeroFrame::Place& place, const float x, const float y, const float size, const ImU32 colour, const char* words)
    {
        const auto font = Fonts::Quest();
        const auto pixels = size / 1.15f * place.k * Fonts::HudScale();
        const auto at = place.At(x, y);
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f)}) {
            place.draw_list->AddText(font, pixels, {at.x + offset.x, at.y + offset.y}, IM_COL32(16, 4, 2, 120), words);
        }
        place.draw_list->AddText(font, pixels, {at.x + 1.f, at.y + 2.f}, IM_COL32(0, 0, 0, 130), words);
        place.draw_list->AddText(font, pixels, at, colour, words);
        return font->CalcTextSizeA(pixels, FLT_MAX, 0.f, words).x / place.k;
    }

    struct Entry {
        const char* picture;
        const char* glyph;
        const char* name;
    };
    constexpr Entry entries[HeroFrame::RailCount] = {
        {"rail_equipment.png", ICON_FA_HARD_HAT, "Equipment"},
        {"rail_bags.png", ICON_FA_BOX_OPEN, "Bags"},
        {"rail_hero.png", ICON_FA_BOOK, "Build: skills and attributes"},
        {"rail_skills.png", ICON_FA_USER, "Hero: factions and titles"},
        {"rail_quests.png", ICON_FA_STAR, "Quest Log"},
        {"rail_options.png", ICON_FA_COG, "Options"},
        {"rail_guild.png", ICON_FA_TROPHY, "Achievements"}, // Guild Wars 2's achievement icon, which this place had before
        {"rail_map.png", ICON_FA_GLOBE, "World Map"},
    };

    constexpr float RAIL_FIRST = 145.f;
    constexpr float RAIL_STEP = 44.f;
}

void HeroFrame::Paint(const Place& place, const char* page, const char* key, const bool close_hovered)
{
    const auto draw_list = place.draw_list;
    const auto right = LEFT + WIDE;
    const auto bottom = TOP + TALL;

    // Guild Wars 2's Hero window paint: warm at the top left, slate to the right, its edges ragged and thinning out to the
    // right and below. Its left edge is straight, where the rail stands beside it.
    if (const auto paint = Art("hero_window.png")) {
        draw_list->PushClipRect(place.At(147.f, 86.f), place.At(right + 40.f, bottom + 20.f), true);
        draw_list->AddImage(paint, place.At(121.f, 84.f), place.At(right + 37.f, bottom + 11.f), {0.f, 0.f}, {1.f, 1.f}, WindowLooks::Tint());
        draw_list->PopClipRect();
    }
    // the rail: black, a little see-through, sharp at its left and fading away toward the bottom
    constexpr ImU32 ink = IM_COL32(5, 4, 4, 246);
    constexpr ImU32 gone = IM_COL32(5, 4, 4, 0);
    draw_list->AddRectFilled(place.At(105.f, 95.f), place.At(147.f, 560.f), ink);
    draw_list->AddRectFilledMultiColor(place.At(105.f, 560.f), place.At(147.f, bottom), ink, ink, gone, gone);
    Stroke(draw_list, "title_bar.png", place.At(140.f, 52.f), place.At(right, 98.f), 0.f, 0.f, 886.f / 1024.f, 54.f / 64.f);
    Stroke(draw_list, "title_end.png", place.At(right - 88.f, 52.f), place.At(right + 2.f, 98.f), 13.f / 128.f, 2.f / 64.f, 112.f / 128.f, 55.f / 64.f);
    // the emblem over the corner: its main picture, at (64, 64) of its 128, put at (122, 70) and drawn 124 across
    if (const auto emblem = Art("header_inventory.png")) {
        draw_list->AddImage(emblem, place.At(122.f - 62.f, 70.f - 62.f), place.At(122.f + 62.f, 70.f + 62.f));
    }

    Write(place, 179.f, 57.f, TextSizes::heroTitle, IM_COL32(253, 236, 190, 255), "Hero");
    const auto font = Fonts::Quest();
    const auto hero_width = font->CalcTextSizeA(TextSizes::heroTitle / 1.15f * place.k * Fonts::HudScale(), FLT_MAX, 0.f, "Hero").x / place.k;
    const float after = 179.f + hero_width + 17.f;
    const float width = Write(place, after, 66.f, TextSizes::heroLabel, IM_COL32(235, 228, 210, 255), page);
    Write(place, after + width + 16.f, 66.f, TextSizes::heroLabel, IM_COL32(235, 228, 210, 255), key);

    if (const auto picture = Art(close_hovered ? "close_hover.png" : "close.png")) {
        draw_list->AddImage(picture, place.At(right - 41.f, 60.f), place.At(right - 9.f, 92.f));
    }
}

void HeroFrame::CloseBox(const Place& place, ImVec2& min, ImVec2& max)
{
    const auto right = LEFT + WIDE;
    min = place.At(right - 35.f, 66.f);
    max = place.At(right - 15.f, 86.f);
}

void HeroFrame::RailBox(const Place& place, const int entry, ImVec2& min, ImVec2& max)
{
    const float y = RAIL_FIRST + RAIL_STEP * static_cast<float>(entry);
    min = place.At(108.f, y - 20.f);
    max = place.At(146.f, y + 20.f);
}

const char* HeroFrame::RailName(const int entry) { return entry >= 0 && entry < RailCount ? entries[entry].name : ""; }

void HeroFrame::DrawRail(const Place& place, const int chosen, const int hovered)
{
    const auto draw_list = place.draw_list;
    for (int i = 0; i < RailCount; i++) {
        const float y = RAIL_FIRST + RAIL_STEP * static_cast<float>(i);
        if (i == chosen) {
            draw_list->AddRectFilledMultiColor(place.At(88.f, y - 23.f), place.At(148.f, y + 22.f), IM_COL32(120, 92, 56, 0), IM_COL32(120, 92, 56, 235), IM_COL32(96, 72, 44, 235), IM_COL32(96, 72, 44, 0));
        }
        const auto colour = i == chosen || i == hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(232, 226, 210, 255);
        if (const auto picture = entries[i].picture ? Art(entries[i].picture) : nullptr) {
            draw_list->AddImage(picture, place.At(110.f, y - 16.f), place.At(142.f, y + 16.f), {0.f, 0.f}, {1.f, 1.f}, colour);
        }
        else {
            const auto glyph_font = Fonts::Main();
            const auto size = 19.f * place.k;
            const auto extent = glyph_font->CalcTextSizeA(size, FLT_MAX, 0.f, entries[i].glyph);
            const auto centre = place.At(126.f, y);
            draw_list->AddText(glyph_font, size, {std::round(centre.x - extent.x / 2.f), std::round(centre.y - extent.y / 2.f)}, colour, entries[i].glyph);
        }
    }
}
