#pragma once

#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <array>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Skill.h>

#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/Textures.h"

// One boon, hex or condition in Guild Wars 2's shapes, used on the target frame, the action bar and the unit frames.
// As there, effects stand in three rows of square cells: brief help as pennants pointing up, lasting help as squares,
// and what harms as shields pointing down. The white outline of the pointed ones is the clock: it runs out as the
// effect does. Sizes are in Guild Wars 2's own pixels, of which a cell is 27 across: a pennant or shield is 24 by 26,
// its peak or point 5.5 deep. Its edges are not scaled: 2 pixels of white and 1 of dark, as measured there (1.5 of white
// on small icons), then the picture.
namespace EffectIcon {
    enum class Kind { Boon, Weapon, Hex, Condition };
    enum class Row { Brief, Lasting, Harm };
    inline constexpr float BRIEF_SECONDS = 30.f; // help lasting less than this in all is brief; this long or longer is lasting
    inline constexpr float CELL = 27.f;

    struct Icon {
        GW::Constants::SkillID skill = GW::Constants::SkillID::No_Skill;
        Kind kind = Kind::Boon;
        float remaining = 0.f; // seconds left
        float total = 0.f;     // seconds it lasts in all; 0 when that is not known or it does not run out
        int count = 0;         // only for what truly stacks, such as the minions you control
        const char* picture = nullptr; // an asset, for what is no skill (morale)
        int change = 0;                // morale: percent over or under, written with its sign
        bool square = false;           // lasting help: a square that fills its cell, with no clock
    };

    inline Kind KindOf(const GW::Skill* skill)
    {
        if (!skill) {
            return Kind::Boon;
        }
        switch (skill->type) {
            case GW::Constants::SkillType::Condition:
                return Kind::Condition;
            case GW::Constants::SkillType::Hex:
                return Kind::Hex;
            case GW::Constants::SkillType::WeaponSpell:
                return Kind::Weapon;
            default:
                return Kind::Boon;
        }
    }

    inline const char* MoralePicture(const int change) { return change < 0 ? "ui/death_penalty.png" : "ui/morale_boost.png"; }

    // what a morale icon says under the pointer
    inline const char* MoraleWords(const int change)
    {
        return change < 0 ? "Death penalty: %+d%%\nMaximum health and energy are lowered. Earning experience works it off."
                          : "Morale boost: %+d%%\nMaximum health and energy are raised.";
    }

    // The picture for the minions someone controls: the game's own, which is not a skill, is not known, so this NPC skill
    // stands in. It is a minion's portrait.
    inline constexpr auto MinionSkill = GW::Constants::SkillID::Summon_Minions;

    inline bool Helps(const Kind kind) { return kind == Kind::Boon || kind == Kind::Weapon; }

    // Which of the three rows an effect stands in; `total` is how long it lasts in all, 0 when it does not run out
    inline Row RowOf(const Kind kind, const float total) { return !Helps(kind) ? Row::Harm : total > 0.f && total < BRIEF_SECONDS ? Row::Brief : Row::Lasting; }

    // White for all of them, as in Guild Wars 2; the shape says whether it helps or harms
    inline ImU32 EdgeColor(const Kind)
    {
        return IM_COL32(240, 236, 228, 255);
    }

    // outlined figures whose foot stands at `at.y`; `at.x` is their right end, or their middle when `middle`
    inline void CornerText(ImDrawList* draw_list, const ImVec2& at, const float size, const char* text, const bool middle = false)
    {
        const auto font = Fonts::QuestBold();
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
        const ImVec2 from{std::floor(at.x - (middle ? extent.x / 2.f : extent.x)), std::floor(at.y - size)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f)}) {
            draw_list->AddText(font, size, {from.x + offset.x, from.y + offset.y}, IM_COL32(0, 0, 0, 220), text);
        }
        draw_list->AddText(font, size, from, IM_COL32_WHITE, text);
    }

    // The five corners of a pennant (`up`) or a shield inside `min`..`max`, drawn in by `inset` on every side, and
    // where the middle of its peak or point is. `depth` is how far the peak or point stands out from the shoulders.
    inline std::array<ImVec2, 5> Corners(const ImVec2& min, const ImVec2& max, const float depth, const float inset, const bool up)
    {
        const float middle = (min.x + max.x) / 2.f, half = (max.x - min.x) / 2.f;
        const float slope = depth / half;
        const float peak = inset * std::sqrt(1.f + slope * slope);
        const float shoulder = peak + slope * (half - inset);
        if (up) {
            return {{{middle, min.y + peak}, {max.x - inset, min.y + shoulder}, {max.x - inset, max.y - inset}, {min.x + inset, max.y - inset}, {min.x + inset, min.y + shoulder}}};
        }
        return {{{min.x + inset, min.y + inset}, {max.x - inset, min.y + inset}, {max.x - inset, max.y - shoulder}, {middle, max.y - peak}, {min.x + inset, max.y - shoulder}}};
    }

    // Draws into the cell `min`..`max`. `show_time` lets the white outline run out; without it the outline stays whole.
    // `tint` fades the picture, for effects about to end.
    inline void Draw(ImDrawList* draw_list, const Icon& effect, const ImVec2& min, const ImVec2& max, const bool show_time, const ImU32 tint = IM_COL32_WHITE)
    {
        const float cell = max.x - min.x;
        const float u = cell / CELL;
        const bool up = Helps(effect.kind);
        const auto icon = effect.picture ? Textures::FromAsset(effect.picture) : GameData::SkillIcon(effect.skill);
        const auto texture = icon && *icon ? reinterpret_cast<ImTextureID>(*icon) : ImTextureID{};
        // for the moment the picture takes to load
        const auto fill = effect.kind == Kind::Hex ? IM_COL32(86, 40, 110, 245) : effect.kind == Kind::Condition ? IM_COL32(120, 36, 30, 245) : effect.kind == Kind::Weapon ? IM_COL32(24, 100, 110, 245) : IM_COL32(120, 90, 30, 245);
        constexpr ImU32 dark = IM_COL32(8, 6, 5, 240);
        const float white = cell >= 34.f ? 2.f : 1.5f, gap = 1.f;
        // GW1's skill pictures have a black frame of their own, which would widen ours: it is left outside
        const float crop = effect.picture ? 0.f : 0.07f;
        const float figures = std::max(10.f, cell * 0.44f) * TextSizes::effectCount;
        char text[12] = "";
        if (effect.change) {
            snprintf(text, sizeof(text), "%+d", effect.change); // bare, as Guild Wars 2's counts are; the tooltip says percent
        }
        else if (effect.count > 0) {
            snprintf(text, sizeof(text), "%d", effect.count);
        }

        if (effect.square) {
            draw_list->AddRectFilled(min, max, dark);
            const float rim = 1.f;
            if (texture) {
                draw_list->AddImage(ImTextureRef(texture), {min.x + rim, min.y + rim}, {max.x - rim, max.y - rim}, {crop, crop}, {1.f - crop, 1.f - crop}, tint);
            }
            else {
                draw_list->AddRectFilled({min.x + rim, min.y + rim}, {max.x - rim, max.y - rim}, fill);
            }
            if (text[0]) {
                if (effect.change) {
                    CornerText(draw_list, {(min.x + max.x) / 2.f, max.y - rim}, figures, text, true);
                }
                else {
                    CornerText(draw_list, {max.x - 2.f * u, max.y - rim}, figures, text);
                }
            }
            return;
        }

        // 24 by 26, standing on the foot of its cell, on whole pixels so that the edges stay sharp
        const ImVec2 a{std::round(min.x + 1.5f * u), std::round(max.y - 26.5f * u)}, b{std::round(min.x + 25.5f * u), std::round(max.y - 0.5f * u)};
        const float depth = 5.5f * u;
        const auto edge = EdgeColor(effect.kind);
        const auto left = show_time && effect.total > 0.f ? std::clamp(effect.remaining / effect.total, 0.f, 1.f) : 1.f;
        const bool whole = left >= 0.995f;

        // the white edge (only a faint trace of what is used up), then the dark inside it, then the picture
        const auto outer = Corners(a, b, depth, 0.f, up);
        draw_list->AddConvexPolyFilled(outer.data(), 5, dark);
        draw_list->AddConvexPolyFilled(outer.data(), 5, whole ? edge : (edge & 0x00FFFFFFu) | (70u << IM_COL32_A_SHIFT));
        const auto inner = Corners(a, b, depth, white, up);
        draw_list->AddConvexPolyFilled(inner.data(), 5, dark | IM_COL32_A_MASK);

        const float inset = white + gap;
        const auto picture = Corners(a, b, depth, inset, up);
        if (texture) {
            const ImVec2 from{a.x + inset, a.y + inset}, span{b.x - a.x - 2.f * inset, b.y - a.y - 2.f * inset};
            draw_list->PushTexture(ImTextureRef(texture));
            draw_list->PrimReserve(9, 5);
            const auto base = draw_list->_VtxCurrentIdx;
            for (const auto& corner : picture) {
                draw_list->PrimWriteVtx(corner, {crop + (corner.x - from.x) / span.x * (1.f - 2.f * crop), crop + (corner.y - from.y) / span.y * (1.f - 2.f * crop)}, tint);
            }
            for (int i = 1; i < 4; i++) {
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i + 1));
            }
            draw_list->PopTexture();
        }
        else {
            draw_list->AddConvexPolyFilled(picture.data(), 5, fill);
        }

        // what is left of a running effect is drawn bright over the trace, from the top middle and clockwise
        if (!whole && left > 0.f) {
            const auto band = Corners(a, b, depth, white / 2.f, up);
            ImVec2 path[6];
            int corners = 0;
            if (up) {
                for (const auto& corner : band) {
                    path[corners++] = corner;
                }
            }
            else {
                path[corners++] = {(a.x + b.x) / 2.f, band[0].y};
                path[corners++] = band[1];
                path[corners++] = band[2];
                path[corners++] = band[3];
                path[corners++] = band[4];
                path[corners++] = band[0];
            }
            float perimeter = 0.f;
            for (int i = 0; i < corners; i++) {
                const auto next = path[(i + 1) % corners];
                perimeter += std::hypot(next.x - path[i].x, next.y - path[i].y);
            }
            auto remaining_length = perimeter * left;
            ImVec2 points[8];
            int count = 0;
            points[count++] = path[0];
            for (int i = 0; i < corners && remaining_length > 0.f; i++) {
                const auto from = path[i];
                const auto to = path[(i + 1) % corners];
                const auto length = std::hypot(to.x - from.x, to.y - from.y);
                if (length <= remaining_length) {
                    points[count++] = to;
                    remaining_length -= length;
                }
                else {
                    const auto t = remaining_length / length;
                    points[count++] = {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
                    remaining_length = 0.f;
                }
            }
            draw_list->AddPolyline(points, count, edge, ImDrawFlags_None, white);
        }
        if (text[0]) {
            // inside the shape: above a shield's point, on a pennant's foot
            const float foot = b.y - (up ? 2.f * u : 3.5f * u);
            if (effect.change) {
                CornerText(draw_list, {(a.x + b.x) / 2.f, foot}, figures, text, true);
            }
            else {
                CornerText(draw_list, {b.x - 3.f * u, foot}, figures, text);
            }
        }
    }
}
