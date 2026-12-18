#include "../core/Common.h"
#include "../core/GwTooltip.h"
#include "../core/PartyMembers.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/EffectMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/GameData.h"
#include "../core/GameFrame.h"
#include "../core/Settings.h"
#include "../core/SkillTooltip.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/EffectIcon.h"
#include "../ui/GwUi.h"
#include "ActionBar.h"
#include "InventoryWindow.h"

namespace {
    ActionBar::Options options;

    // ---- the game's own bars, hidden while ours show ----
    // Frames, not the game's window settings: nothing about your saved interface changes, and unloading brings them back.

    constexpr wchar_t weapon_bar[] = L"WeaponBar";
    const wchar_t* const game_frames[] = {L"Skillbar", L"Effects", L"SkillUpkeep", weapon_bar};
    std::atomic<bool> weapons_drawn = false;
    std::set<std::wstring> hidden_frames;

    void SetGameBarsHidden(const bool showing)
    {
        for (const auto* label : game_frames) {
            const bool hidden = showing && (label == weapon_bar ? weapons_drawn.load() : options.hide_game_bars);
            const auto frame = GW::UI::GetFrameByLabel(label);
            if (!frame || !frame->IsCreated()) {
                continue;
            }
            if (hidden && frame->IsVisible()) {
                GW::UI::SetFrameVisible(frame, false);
                hidden_frames.insert(label);
            }
            else if (!hidden && hidden_frames.contains(label)) {
                GW::UI::SetFrameVisible(frame, true);
                hidden_frames.erase(label);
            }
        }
    }

    // ---- the game's health and energy bars ----
    // Their frames have no name that can be looked up, but each carries the hash of one, which stays the same from game to
    // game. They are hidden the way the skill bar is: only on screen, your interface settings are not touched.

    GameFrame health_frame{3110391581u};
    GameFrame energy_frame{514055242u};

    // ---- drawing helpers ----

    void ShadowedText(ImDrawList* draw_list, const float size, const ImVec2& position, const ImU32 color, const char* text)
    {
        const auto font = ImGui::GetFont();
        for (const auto offset : {ImVec2{1.f, 1.f}, ImVec2{-1.f, 0.f}, ImVec2{0.f, -1.f}}) {
            draw_list->AddText(font, size, {position.x + offset.x, position.y + offset.y}, IM_COL32(0, 0, 0, 220), text);
        }
        draw_list->AddText(font, size, position, color, text);
    }

    void CentredText(ImDrawList* draw_list, const float size, const ImVec2& centre, const ImU32 color, const char* text)
    {
        const auto extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, text);
        ShadowedText(draw_list, size, {centre.x - extent.x / 2.f, centre.y - extent.y / 2.f}, color, text);
    }

    // Whether the mouse is over a part of the bar; while it is, clicks are ours and do not reach the game
    bool Hovering(const ImVec2& min, const ImVec2& max)
    {
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            return false;
        }
        const auto mouse = ImGui::GetMousePos();
        const bool hovered = mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
        if (hovered) {
            ImGui::SetNextFrameWantCaptureMouse(true);
        }
        return hovered;
    }

    // ---- the health globe ----

    void DrawGlobe(ImDrawList* draw_list, const ImVec2& centre, const float radius, const GW::AgentLiving* player, const float scale)
    {
        const auto hp = std::clamp(player->hp, 0.f, 1.f);
        // the colour says what is wrong with you, as the game's own bar does
        ImU32 base = IM_COL32(140, 20, 14, 255);
        ImU32 light = IM_COL32(214, 48, 30, 255);
        if (player->GetIsPoisoned()) {
            base = IM_COL32(52, 104, 22, 255);
            light = IM_COL32(100, 168, 40, 255);
        }
        else if (player->GetIsBleeding()) {
            base = IM_COL32(150, 20, 70, 255);
            light = IM_COL32(214, 62, 110, 255);
        }
        else if (player->GetIsHexed()) {
            base = IM_COL32(86, 30, 118, 255);
            light = IM_COL32(146, 62, 190, 255);
        }

        // a thin dark edge around the globe
        draw_list->AddCircleFilled(centre, radius + 1.5f * scale, IM_COL32(0, 0, 0, 225), 64);
        const auto art = Textures::FromAsset("gw2/globe.png");
        const bool textured = art && *art;
        const ImVec2 min{centre.x - radius, centre.y - radius};
        const ImVec2 max{centre.x + radius, centre.y + radius};
        if (textured) {
            draw_list->AddImage(*art, min, max, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(70, 24, 20, 255)); // the empty part
        }
        else {
            draw_list->AddCircleFilled(centre, radius, IM_COL32(34, 8, 6, 245), 64);
        }

        const auto level = centre.y + radius - 2.f * radius * hp;
        if (hp > 0.f) {
            draw_list->PushClipRect({min.x, level}, max, true);
            if (textured) {
                // the painted, shaded globe in the colour of your health
                draw_list->AddImage(*art, min, max, {0.f, 0.f}, {1.f, 1.f}, light);
            }
            else {
                draw_list->AddCircleFilled(centre, radius, base, 64);
                // a soft light from the upper left, built from circles that grow brighter towards it
                constexpr int rings = 9;
                for (int i = 1; i <= rings; i++) {
                    const auto t = static_cast<float>(i) / rings;
                    const ImVec2 where{centre.x - radius * 0.18f * t, centre.y - radius * 0.22f * t};
                    draw_list->AddCircleFilled(where, radius * (1.f - 0.62f * t), GwUi::Lerp(base, light, t), 48);
                }
            }
            draw_list->PopClipRect();
            if (hp < 1.f) {
                const auto half = std::sqrt(std::max(0.f, radius * radius - (level - centre.y) * (level - centre.y)));
                draw_list->AddLine({centre.x - half, level}, {centre.x + half, level}, IM_COL32(255, 190, 170, 120), std::max(1.f, scale));
            }
        }
        if (player->GetIsDeepWounded()) {
            // the fifth a deep wound takes away
            draw_list->PushClipRect({centre.x - radius, centre.y - radius}, {centre.x + radius, centre.y - radius * 0.6f}, true);
            draw_list->AddCircleFilled(centre, radius, IM_COL32(40, 40, 44, 230), 64);
            draw_list->PopClipRect();
        }
        draw_list->AddCircle(centre, radius + 0.5f, IM_COL32(24, 6, 4, 255), 64, std::max(1.f, scale));

        const auto max_hp = player->max_hp ? player->max_hp : GameData::MaxHp(player);
        char text[24];
        if (max_hp) {
            snprintf(text, sizeof(text), "%.0f", std::round(hp * static_cast<float>(max_hp)));
        }
        else {
            snprintf(text, sizeof(text), "%.0f%%", hp * 100.f);
        }
        CentredText(draw_list, options.hp_text_size * scale, centre, IM_COL32(255, 244, 236, 255), text);

        const auto pips = max_hp ? static_cast<int>(std::lround(player->hp_pips * static_cast<float>(max_hp) / 2.f)) : 0;
        if (pips != 0) {
            char regen[8];
            snprintf(regen, sizeof(regen), "%+d", pips);
            CentredText(draw_list, options.regen_text_size * scale, {centre.x, centre.y + radius * 0.45f}, pips > 0 ? IM_COL32(170, 240, 150, 255) : IM_COL32(255, 160, 140, 255), regen);
        }
    }

    // ---- energy ----

    // Guild Wars 2's row of eight gems, which light one by one as the energy rises: nine pictures, from none lit to all lit. It is drawn
    // 0.62 as wide as the half of the bar it stands over, and `bottom` is the lower edge of its picture, so everything it takes lies above that.
    constexpr float ENERGY_ART_SHARE = 0.62f;
    constexpr float ENERGY_ART_ASPECT = 44.f / 140.f;
    // How far above the skills the pet bar's lower edge is kept when the gems are shown: the picture is 217 * 0.62 * 44 / 140, about 42, tall; its
    // top 6 of 44 are empty, and a few more are left clear
    constexpr float ENERGY_ROOM = 43.f;

    bool DrawEnergyArt(ImDrawList* draw_list, const ImVec2& bottom_left, const float width, const GW::AgentLiving* player, const float scale)
    {
        static IDirect3DTexture9** pictures[9] = {};
        static bool asked = false;
        if (!asked) {
            asked = true;
            for (int i = 0; i < 9; i++) {
                pictures[i] = Textures::FromAsset(std::format("gw2/energy/energy_{}.png", i));
            }
        }
        const auto fraction = std::clamp(player->energy, 0.f, 1.f);
        const auto lit = std::clamp(static_cast<int>(std::lround(fraction * 8.f)), 0, 8);
        const auto picture = pictures[lit];
        if (!picture || !*picture) {
            return false;
        }
        const auto art_width = width * ENERGY_ART_SHARE;
        const auto art_height = art_width * ENERGY_ART_ASPECT;
        const ImVec2 min{bottom_left.x, bottom_left.y - art_height};
        draw_list->AddImage(*picture, min, {min.x + art_width, bottom_left.y});
        if (player->max_energy) {
            char text[32];
            snprintf(text, sizeof(text), "%.0f", std::floor(fraction * static_cast<float>(player->max_energy)));
            const auto size = 17.f * scale;
            const auto extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, text);
            ShadowedText(draw_list, size, {min.x - extent.x - 8.f * scale, min.y + art_height / 2.f - extent.y / 2.f}, IM_COL32(178, 214, 255, 255), text);
        }
        return true;
    }

    // A row of diamonds, as the Guild Wars 2 resource pips: each stands for a twelfth of your energy (kept for when the pictures are not there)
    void DrawEnergy(ImDrawList* draw_list, const ImVec2& min, const float width, const GW::AgentLiving* player, const float scale)
    {
        constexpr int count = 12;
        const auto fraction = std::clamp(player->energy, 0.f, 1.f);
        const auto step = width / count;
        const auto half = std::min(step * 0.46f, 8.5f * scale);
        for (int i = 0; i < count; i++) {
            const ImVec2 c{min.x + step * (static_cast<float>(i) + 0.5f), min.y + half};
            const auto diamond = [&](const float r, const ImU32 color) {
                draw_list->AddQuadFilled({c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}, color);
            };
            diamond(half + 1.5f * scale, IM_COL32(0, 0, 0, 220));
            diamond(half, IM_COL32(26, 34, 52, 235));
            const auto filled = std::clamp(fraction * count - static_cast<float>(i), 0.f, 1.f);
            if (filled > 0.f) {
                draw_list->PushClipRect({c.x - half, c.y - half}, {c.x - half + 2.f * half * filled, c.y + half}, true);
                diamond(half, IM_COL32(60, 140, 230, 255));
                diamond(half * 0.55f, IM_COL32(200, 232, 255, 255));
                draw_list->PopClipRect();
            }
        }
        if (player->max_energy) {
            char text[32];
            snprintf(text, sizeof(text), "%.0f", std::floor(fraction * static_cast<float>(player->max_energy)));
            const auto size = 17.f * scale;
            const auto extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, text);
            ShadowedText(draw_list, size, {min.x - extent.x - 8.f * scale, min.y + half - extent.y / 2.f}, IM_COL32(178, 214, 255, 255), text);
        }
    }

    // ---- skills ----

    void DrawSlot(ImDrawList* draw_list, const ImVec2& min, const float size, const int slot, const GW::SkillbarSkill& skill, const GW::AgentLiving* player, const float scale)
    {
        const ImVec2 max{min.x + size, min.y + size};
        draw_list->AddRectFilled({min.x - 2.f * scale, min.y - 2.f * scale}, {max.x + 2.f * scale, max.y + 2.f * scale}, IM_COL32(0, 0, 0, 220));
        const auto data = skill.skill_id != GW::Constants::SkillID::No_Skill ? GW::SkillbarMgr::GetSkillConstantData(skill.skill_id) : nullptr;
        bool short_of_energy = false;
        if (!data) {
            draw_list->AddRectFilled(min, max, IM_COL32(30, 28, 26, 200));
        }
        else {
            const auto energy = player->energy * static_cast<float>(player->max_energy);
            short_of_energy = player->max_energy && static_cast<float>(data->GetEnergyCost()) > energy + 0.01f;
            const auto icon = GameData::SkillIcon(skill.skill_id);
            if (icon && *icon) {
                draw_list->AddImage(*icon, min, max, {0.f, 0.f}, {1.f, 1.f}, short_of_energy ? IM_COL32(110, 124, 176, 255) : IM_COL32_WHITE);
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(40, 38, 34, 230));
            }
            if (data->adrenaline) {
                const auto charged = std::clamp(static_cast<float>(skill.adrenaline_a) / static_cast<float>(data->adrenaline), 0.f, 1.f);
                if (charged < 1.f) {
                    draw_list->AddRectFilled(min, {max.x, max.y - size * charged}, IM_COL32(0, 0, 0, 165));
                }
            }
            const auto recharge = skill.GetRecharge();
            if (recharge > 0) {
                const auto total = std::max(1.f, static_cast<float>(data->recharge) * 1000.f);
                const auto left = std::clamp(static_cast<float>(recharge) / total, 0.f, 1.f);
                draw_list->AddRectFilled(min, max, IM_COL32(0, 0, 0, 120));
                draw_list->AddRectFilled(min, {max.x, min.y + size * left}, IM_COL32(0, 0, 0, 110));
                char text[12];
                const auto seconds = static_cast<float>(recharge) / 1000.f;
                // a skill locked by an effect counts down from something absurd; no number for that
                if (seconds < 1000.f) {
                    snprintf(text, sizeof(text), seconds < 3.f ? "%.1f" : "%.0f", seconds < 3.f ? seconds : std::ceil(seconds));
                    CentredText(draw_list, 20.f * scale, {min.x + size / 2.f, min.y + size / 2.f - 3.f * scale}, IM_COL32_WHITE, text);
                }
            }
            if (data->IsElite()) {
                draw_list->AddTriangleFilled({max.x - size * 0.22f, min.y}, {max.x, min.y}, {max.x, min.y + size * 0.22f}, IM_COL32(255, 206, 66, 235));
            }
            if (player->skill == static_cast<uint16_t>(skill.skill_id)) {
                draw_list->AddRect({min.x - 1.f, min.y - 1.f}, {max.x + 1.f, max.y + 1.f}, IM_COL32(255, 226, 130, 255), 0.f, 0, 2.5f * scale);
                const ImVec2 tip{min.x + size / 2.f, min.y - 9.f * scale};
                draw_list->AddTriangleFilled(tip, {tip.x + 5.f * scale, tip.y + 6.f * scale}, {tip.x - 5.f * scale, tip.y + 6.f * scale}, IM_COL32(226, 196, 120, 255));
            }
        }
        draw_list->AddRect(min, max, IM_COL32(110, 100, 84, 200), 0.f, 0, std::max(1.f, scale));
        if (short_of_energy) {
            draw_list->AddRectFilled({min.x, max.y + 2.f * scale}, {max.x, max.y + 5.f * scale}, IM_COL32(170, 28, 20, 255));
        }

        if (data && Hovering(min, max)) {
            draw_list->AddRectFilled(min, max, IM_COL32(255, 255, 255, 34));
            SkillTooltip::ShowOnBar(skill.skill_id);
            if (options.clickable && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                GW::GameThread::Enqueue([slot] {
                    const auto target = GW::Agents::GetTarget();
                    GW::SkillbarMgr::UseSkill(static_cast<uint32_t>(slot), target ? target->agent_id : 0);
                });
            }
        }

        if (options.show_numbers) {
            const ImVec2 badge{min.x + size / 2.f, max.y - 3.f * scale};
            draw_list->AddCircleFilled(badge, 8.5f * scale, IM_COL32(12, 12, 12, 235), 24);
            char number[4];
            snprintf(number, sizeof(number), "%d", slot + 1);
            CentredText(draw_list, 13.f * scale, badge, IM_COL32(236, 232, 222, 255), number);
        }
    }

    // Four direct choices occupy the space of the original weapon circles.
    // Only the game's confirmed selection gets the gold frame.
    bool DrawWeapons(ImDrawList* dl, float left, float bottom, float scale)
    {
        const auto inventory = GW::Items::GetInventory();
        if (!inventory || inventory->active_weapon_set >= 4 || left < 166.f * scale)
            return false;

        constexpr const char* labels[] = {"I", "II", "III", "IV"};
        constexpr auto gold = IM_COL32(241, 210, 135, 255);
        const auto ink = Textures::FromAsset("gw2/tooltip/background.png");
        const auto arrows = Textures::FromAsset("gw2/inventory/swap.png");
        for (int i = 0; i < 4; ++i) {
            const auto& set = inventory->weapon_sets[i];
            const bool active = inventory->active_weapon_set == static_cast<uint32_t>(i);
            const bool empty = !set.weapon && !set.offhand;
            const float x = left - (8.f + (4 - i) * 39.f) * scale;
            const auto p = [&](float u, float v) { return ImVec2{std::round(x + u * scale), std::round(bottom + (v - 52.f) * scale)}; };
            const bool over = Hovering(p(0, 0), p(38, 52));
            const auto edge = active ? gold : over ? IM_COL32(238, 230, 199, 255) : IM_COL32(107, 98, 79, 205);
            dl->AddRectFilled(p(-1, -1), p(39, 53), IM_COL32(0, 0, 0, 226));
            if (ink && *ink)
                dl->AddImage(*ink, p(0, 0), p(38, 52), {.25f * i, 0}, {.25f * (i + 1), .5f});
            const auto light = active ? IM_COL32(224, 185, 106, 170) : IM_COL32(115, 116, 105, empty ? 18 : 74);
            dl->AddRectFilledMultiColor(p(0, 0), p(38, 38), light, light, IM_COL32(0, 0, 0, 75), IM_COL32(0, 0, 0, 145));
            const auto icons = InventoryWindow::WeaponPictures(set);
            const auto tint = active || over ? IM_COL32_WHITE : IM_COL32(213, 213, 213, 255);
            if (icons.main && icons.offhand) {
                dl->AddImage(icons.main, p(1, 1), p(32, 32), {0, 0}, {1, 1}, tint);
                dl->AddImage(icons.offhand, p(16, 16), p(37, 37), {0, 0}, {1, 1}, tint);
            }
            else if (const auto icon = icons.main ? icons.main : icons.offhand) {
                dl->AddImage(icon, p(1, 1), p(37, 37), {0, 0}, {1, 1}, tint);
            }
            dl->AddRectFilled(p(0, 38), p(38, 52), active ? IM_COL32(94, 66, 27, 194) : IM_COL32(0, 0, 0, 171));
            dl->AddRect(p(0, 0), p(38, 52), edge, 0, 0, std::max(1.f, scale));
            if (active) {
                dl->AddTriangleFilled(p(14, -2), p(19, -8), p(24, -2), gold);
                dl->AddRectFilled(p(1, 37), p(37, 39), gold);
            }
            const bool swap = over && !active && arrows && *arrows;
            if (swap)
                dl->AddImage(*arrows, p(3, 39), p(15, 51), {0, 0}, {1, 1}, gold);
            CentredText(dl, 13.f * scale, p(swap ? 25.f : 19.f, 45), active || over ? gold : IM_COL32(205, 200, 187, empty ? 134 : 255), labels[i]);
            if (over) {
                InventoryWindow::WeaponSetTip(set, i, active);
                if (!active && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    InventoryWindow::ActivateWeaponSet(i);
            }
        }
        return true;
    }

    // ---- effects ----

    struct Shown {
        GW::Constants::SkillID skill_id{};
        float remaining = 0.f;  // seconds, 0 when it does not run out
        uint32_t upkeep_id = 0; // set for an enchantment you are maintaining
        EffectIcon::Kind kind = EffectIcon::Kind::Boon;
        int rank = -1;
        float total = 0.f; // how long it lasts in all, 0 when it does not run out
        int count = 0;     // minions you control, the one thing here that stacks
        int change = 0;    // morale, percent over or under: an entry of its own, of no skill
    };

    std::vector<Shown> CollectEffects()
    {
        std::vector<Shown> shown;
        const auto add = [&shown](const Shown& entry) {
            for (auto& existing : shown) {
                if (existing.skill_id == entry.skill_id && !existing.upkeep_id && !entry.upkeep_id) {
                    if (entry.remaining > existing.remaining) {
                        existing.remaining = entry.remaining;
                        existing.total = entry.total;
                    }
                    return;
                }
            }
            shown.push_back(entry);
        };
        if (const auto effects = GW::Effects::GetPlayerEffects()) {
            for (const auto& effect : *effects) {
                const auto data = GW::SkillbarMgr::GetSkillConstantData(effect.skill_id);
                if (!data) {
                    continue;
                }
                Shown entry;
                entry.skill_id = effect.skill_id;
                entry.rank = static_cast<int>(effect.attribute_level);
                entry.remaining = effect.duration > 0.f ? static_cast<float>(effect.GetTimeRemaining()) / 1000.f : 0.f;
                entry.total = effect.duration;
                entry.kind = EffectIcon::KindOf(data);
                add(entry);
            }
        }
        if (const auto buffs = GW::Effects::GetPlayerBuffs()) {
            for (const auto& buff : *buffs) {
                if (buff.skill_id == GW::Constants::SkillID::No_Skill) {
                    continue;
                }
                Shown entry;
                entry.skill_id = buff.skill_id;
                entry.upkeep_id = buff.buff_id;
                add(entry);
            }
        }
        if (const auto world = GW::GetWorldContext()) {
            const auto self = GW::Agents::GetControlledCharacterId();
            // the first entry is the one that counts; the list can hold the same owner more than once
            for (const auto& minions : world->controlled_minion_count) {
                if (minions.agent_id == self) {
                    if (minions.minion_count > 0) {
                        Shown entry;
                        entry.skill_id = EffectIcon::MinionSkill;
                        entry.count = static_cast<int>(minions.minion_count);
                        shown.push_back(entry);
                    }
                    break;
                }
            }
        }
        if (const int change = Party::MoraleOf(GW::Agents::GetControlledCharacterId()) - 100) {
            Shown entry;
            entry.kind = change > 0 ? EffectIcon::Kind::Boon : EffectIcon::Kind::Condition;
            entry.change = change;
            shown.push_back(entry);
        }
        std::ranges::stable_sort(shown, {}, &Shown::kind); // boons first, then hexes and conditions
        return shown;
    }

    // Three rows of cells above the right half, as Guild Wars 2 has them: what harms nearest the bar, lasting help over
    // it and brief help on top. Each row has its own place and is one line that grows to the right, so that nothing in
    // one row ever moves another up or down.
    void DrawEffects(ImDrawList* draw_list, const ImVec2& bottom_left, const float scale)
    {
        const auto effects = CollectEffects();
        const auto cell = std::round(33.f * scale);
        int placed[3] = {};
        for (const auto& effect : effects) {
            const auto group = EffectIcon::RowOf(effect.kind, effect.total);
            const auto column = static_cast<float>(placed[static_cast<int>(group)]++);
            const auto row = group == EffectIcon::Row::Harm ? 0.f : group == EffectIcon::Row::Lasting ? 1.f : 2.f; // counted up from the bar
            const ImVec2 min{std::round(bottom_left.x + column * cell), std::round(bottom_left.y - (row + 1.f) * cell)};
            const ImVec2 max{min.x + cell, min.y + cell};
            auto tint = IM_COL32_WHITE;
            if (effect.remaining > 0.f && effect.remaining < 3.f) {
                const auto wave = 0.5f + 0.5f * std::cos(static_cast<float>(ImGui::GetTime()) * 5.5f);
                tint = IM_COL32(255, 255, 255, static_cast<int>(80.f + 175.f * wave));
            }
            EffectIcon::Draw(draw_list,
                             {effect.skill_id, effect.kind, effect.remaining, effect.total, effect.count, effect.change ? EffectIcon::MoralePicture(effect.change) : nullptr, effect.change,
                              group == EffectIcon::Row::Lasting},
                             min, max, true, tint);
            if (effect.upkeep_id) {
                draw_list->AddCircleFilled({min.x + 6.f * scale, min.y + 9.f * scale}, 3.f * scale, IM_COL32(255, 226, 120, 255));
            }
            if (Hovering(min, max)) {
                if (effect.change) {
                    GwTooltip::Tip(EffectIcon::MoraleWords(effect.change), effect.change);
                    continue;
                }
                if (effect.count > 0) {
                    GwTooltip::Tip("Controlling %d minion%s", effect.count, effect.count == 1 ? "" : "s");
                    continue;
                }
                SkillTooltip::Show(effect.skill_id, effect.rank, effect.remaining, effect.upkeep_id ? "Maintained. Double-click to stop." : nullptr);
                if (effect.upkeep_id && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    const auto id = effect.upkeep_id;
                    GW::GameThread::Enqueue([id] { GW::Effects::DropBuff(id); });
                }
            }
        }
    }

    bool Showing()
    {
        return options.visible && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading && GW::Agents::GetControlledCharacter() && GW::SkillbarMgr::GetPlayerSkillbar();
    }
} // namespace

void ActionBar::Init()
{
    Settings::Register("Action Bar", &options);
    CompanionWindow::RegisterPage("Action Bar", ICON_FA_FIST_RAISED, "The Guild Wars 2 bottom bar: health globe, skills, energy and effects", [this] { DrawPage(); }, 14.f);
}

void ActionBar::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const bool showing = Showing();
    if (!showing || !options.weapon_sets)
        weapons_drawn = false;
    SetGameBarsHidden(showing);
    health_frame.SetHidden(options.hide_health_bar && showing);
    energy_frame.SetHidden(options.hide_energy_bar && showing);
}

void ActionBar::Shutdown()
{
    SetGameBarsHidden(false);
    health_frame.SetHidden(false);
    energy_frame.SetHidden(false);
}

void ActionBar::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    if (!Showing()) {
        return;
    }
    const auto player = GW::Agents::GetControlledCharacter();
    const auto skillbar = GW::SkillbarMgr::GetPlayerSkillbar();
    const auto display = ImGui::GetIO().DisplaySize;
    const auto scale = display.y / 1080.f * options.size;
    const auto draw_list = ImGui::GetBackgroundDrawList();

    const auto slot = 52.f * scale;
    const auto gap = 3.f * scale;
    const auto globe = 106.f * scale;
    const auto side = 9.f * scale;
    const auto half_width = 4.f * slot + 3.f * gap;
    const auto centre_x = std::round(display.x / 2.f);
    const auto slot_bottom = std::round(display.y - options.raise * scale);
    const auto slot_top = slot_bottom - slot;
    const auto left_x = std::round(centre_x - globe / 2.f - side - half_width);
    const auto right_x = std::round(centre_x + globe / 2.f + side);
    weapons_drawn = options.weapon_sets && DrawWeapons(draw_list, left_x, slot_bottom, scale);

    for (int i = 0; i < 8; i++) {
        const auto x = i < 4 ? left_x + static_cast<float>(i) * (slot + gap) : right_x + static_cast<float>(i - 4) * (slot + gap);
        DrawSlot(draw_list, {x, slot_top}, slot, i, skillbar->skills[i], player, scale);
    }
    DrawGlobe(draw_list, {centre_x, slot_bottom - globe / 2.f + 7.f * scale}, globe / 2.f, player, scale);
    if (options.show_energy) {
        if (!DrawEnergyArt(draw_list, {left_x, slot_top - 2.f * scale}, half_width, player, scale)) {
            DrawEnergy(draw_list, {left_x, slot_top - 30.f * scale}, half_width, player, scale);
        }
    }
    if (options.show_effects) {
        DrawEffects(draw_list, {right_x, slot_top - 14.f * scale}, scale);
    }
}

bool ActionBar::LeftHalfAnchor(ImVec2& bottom_left, float& width, float& scale)
{
    const auto display = ImGui::GetIO().DisplaySize;
    scale = display.y / 1080.f * options.size;
    const auto slot = 52.f * scale;
    const auto gap = 3.f * scale;
    const auto globe = 106.f * scale;
    const auto side = 9.f * scale;
    width = 4.f * slot + 3.f * gap;
    const auto slot_top = std::round(display.y - options.raise * scale) - slot;
    bottom_left = {std::round(std::round(display.x / 2.f) - globe / 2.f - side - width), slot_top - (options.show_energy ? ENERGY_ROOM : 8.f) * scale};
    return true;
}

void ActionBar::DrawPage()
{
    using namespace GwUi;
    BeginCard("Action bar", ICON_FA_FIST_RAISED);
    Toggle("Show the action bar", &options.visible);
    SliderFloat("Size", &options.size, 0.5f, 2.f, "%.2f", "1 is the size it has on a 1080p screen; it grows with the height of your screen.");
    SliderFloat("Height above the bottom", &options.raise, 0.f, 200.f, "%.0f px", "Leave room for the experience bar under it.");
    Toggle("Energy diamonds", &options.show_energy);
    Toggle("Boons and conditions", &options.show_effects);
    Toggle("Key numbers on the skills", &options.show_numbers);
    Toggle("Click a skill to use it", &options.clickable);
    Toggle("Weapon sets", &options.weapon_sets, "Click a set to equip it. Switch this off to restore the game's weapon bar.");
    SliderFloat("Health number size", &options.hp_text_size, 10.f, 44.f, "%.0f px");
    SliderFloat("Regeneration number size", &options.regen_text_size, 8.f, 32.f, "%.0f px", "The +3 or -4 under your health.");
    EndCard();

    BeginCard("The game's own bars", ICON_FA_EYE_SLASH);
    Toggle("Hide the game's health bar", &options.hide_health_bar);
    Toggle("Hide the game's energy bar", &options.hide_energy_bar);
    Toggle("Hide the game's skill bar and effects", &options.hide_game_bars, "Switch this off if your number keys stop using skills, or you want both.");
    Note("Hidden on screen only, while the action bar shows. Your interface settings are not changed, and unloading the companion brings the bars back.");
    EndCard();
}
