#pragma once

#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Skill.h>

#include "../core/Fonts.h"
#include "../core/GameData.h"

// One boon, hex or condition in Guild Wars 2's shapes, used on the target frame, the action bar and the unit frames:
// what helps points upwards like a pennant, what harms downwards like a shield. The outline is the clock: it runs out
// as the effect does.
namespace EffectIcon {
    enum class Kind { Boon, Weapon, Hex, Condition };

    struct Icon {
        GW::Constants::SkillID skill = GW::Constants::SkillID::No_Skill;
        Kind kind = Kind::Boon;
        float remaining = 0.f; // seconds left
        float total = 0.f;     // seconds it lasts in all; 0 when that is not known or it does not run out
        int count = 0;         // only for what truly stacks, such as the minions you control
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

    // The picture for the minions someone controls: the game's own, which is not a skill, is not known, so this NPC skill
    // stands in. It is a minion's portrait.
    inline constexpr auto MinionSkill = GW::Constants::SkillID::Summon_Minions;

    inline bool Helps(const Kind kind) { return kind == Kind::Boon || kind == Kind::Weapon; }

    inline ImU32 EdgeColor(const Kind kind)
    {
        switch (kind) {
            case Kind::Boon:
                return IM_COL32(255, 218, 120, 255);
            case Kind::Weapon:
                return IM_COL32(110, 220, 220, 255);
            case Kind::Hex:
                return IM_COL32(205, 130, 250, 255);
            default:
                return IM_COL32(240, 236, 232, 255);
        }
    }

    inline void CountText(ImDrawList* draw_list, const ImVec2& max, const float scale, const int count)
    {
        char text[12];
        snprintf(text, sizeof(text), "%d", count);
        const auto font = Fonts::QuestBold();
        const auto size = 13.f * scale;
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
        const ImVec2 at{std::floor(max.x - extent.x - 1.f * scale), std::floor(max.y - size - 1.f * scale)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f)}) {
            draw_list->AddText(font, size, {at.x + offset.x, at.y + offset.y}, IM_COL32(0, 0, 0, 200), text);
        }
        draw_list->AddText(font, size, at, IM_COL32_WHITE, text);
    }

    // `show_time` lets the outline run out; without it the outline stays whole, and `outline` off leaves only the shape.
    // `tint` fades the picture, for effects about to end.
    inline void Draw(ImDrawList* draw_list, const Icon& effect, const ImVec2& min, const ImVec2& max, const float scale, const bool show_time, const ImU32 tint = IM_COL32_WHITE, const bool outline = true)
    {
        const auto w = max.x - min.x;
        const auto h = max.y - min.y;
        const bool helps = Helps(effect.kind);
        const auto top_middle = ImVec2{min.x + w / 2.f, min.y};
        // the picture is cut to five corners; the outline starts at the top middle and goes round clockwise
        const ImVec2 up[5] = {top_middle, {max.x, min.y + h * 0.2f}, {max.x, max.y}, {min.x, max.y}, {min.x, min.y + h * 0.2f}};
        const ImVec2 down[5] = {{min.x, min.y}, {max.x, min.y}, {max.x, min.y + h * 0.8f}, {min.x + w / 2.f, max.y}, {min.x, min.y + h * 0.8f}};
        const ImVec2 path_up[5] = {top_middle, {max.x, min.y + h * 0.2f}, {max.x, max.y}, {min.x, max.y}, {min.x, min.y + h * 0.2f}};
        const ImVec2 path_down[6] = {top_middle, {max.x, min.y}, {max.x, min.y + h * 0.8f}, {min.x + w / 2.f, max.y}, {min.x, min.y + h * 0.8f}, {min.x, min.y}};
        const auto shape = helps ? up : down;
        const auto path = helps ? path_up : path_down;
        const int corners = helps ? 5 : 6;
        const auto edge = EdgeColor(effect.kind);
        const auto line = std::max(1.f, 1.4f * scale);

        draw_list->AddPolyline(shape, 5, IM_COL32(0, 0, 0, 230), ImDrawFlags_Closed, 3.5f * scale);
        const auto icon = GameData::SkillIcon(effect.skill);
        if (icon && *icon) {
            draw_list->PushTexture(ImTextureRef(reinterpret_cast<ImTextureID>(*icon)));
            draw_list->PrimReserve(9, 5);
            const auto base = draw_list->_VtxCurrentIdx;
            for (int i = 0; i < 5; i++) {
                draw_list->PrimWriteVtx(shape[i], {(shape[i].x - min.x) / w, (shape[i].y - min.y) / h}, tint);
            }
            for (int i = 1; i < 4; i++) {
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i + 1));
            }
            draw_list->PopTexture();
        }
        else {
            // for the moment the picture takes to load
            const auto fill = effect.kind == Kind::Hex ? IM_COL32(86, 40, 110, 245) : effect.kind == Kind::Condition ? IM_COL32(120, 36, 30, 245) : effect.kind == Kind::Weapon ? IM_COL32(24, 100, 110, 245) : IM_COL32(120, 90, 30, 245);
            draw_list->AddConvexPolyFilled(shape, 5, fill);
        }

        const auto left = show_time && effect.total > 0.f ? std::clamp(effect.remaining / effect.total, 0.f, 1.f) : 1.f;
        if (!outline) {
            // just the shape
        }
        else if (left >= 0.995f) {
            draw_list->AddPolyline(path, corners, edge, ImDrawFlags_Closed, line);
        }
        else {
            // what is used up stays as a faint trace, what is left is bright
            draw_list->AddPolyline(path, corners, (edge & 0x00FFFFFFu) | (70u << IM_COL32_A_SHIFT), ImDrawFlags_Closed, line);
            if (left > 0.f) {
                float perimeter = 0.f;
                for (int i = 0; i < corners; i++) {
                    const auto next = path[(i + 1) % corners];
                    perimeter += std::hypot(next.x - path[i].x, next.y - path[i].y);
                }
                auto remaining_length = perimeter * left;
                ImVec2 points[7];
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
                draw_list->AddPolyline(points, count, edge, ImDrawFlags_None, line);
            }
        }
        if (effect.count > 0) {
            CountText(draw_list, max, scale, effect.count);
        }
    }
}
