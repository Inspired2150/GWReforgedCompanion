#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/EffectMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ActionBar.h"

namespace {
    ActionBar::Options options;

    // ---- the game's own bars, hidden while ours show ----
    // Frames, not the game's window settings: nothing about your saved interface changes, and unloading brings them back.

    const wchar_t* const game_frames[] = {L"Skillbar", L"Effects", L"SkillUpkeep"};
    std::set<std::wstring> hidden_frames;

    void SetGameBarsHidden(const bool hidden)
    {
        for (const auto* label : game_frames) {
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
    // These are switched with the game's own setting, the same one as in Options > Interface. The companion remembers
    // which ones it switched off, and only switches those back on.

    void SetGameWindow(const GW::UI::WindowID id, const bool hide, bool& hid_it)
    {
        const auto position = GW::UI::GetWindowPosition(id);
        if (!position) {
            return;
        }
        if (hide) {
            if (position->visible()) {
                GW::UI::SetWindowVisible(id, false);
                hid_it = true;
            }
        }
        else if (hid_it) {
            if (!position->visible()) {
                GW::UI::SetWindowVisible(id, true);
            }
            hid_it = false;
        }
    }

    // ---- finding the health and energy bars ----
    // Written to the log so the right switch can be found: how the interface windows are set, the bar-shaped frames on
    // screen, and what the game sends when a setting is changed in its options.

    GW::HookEntry diagnostic_entry;
    int diagnostic_lines = 0;

    void OnSettingMessage(GW::HookStatus*, const GW::UI::UIMessage message, void* wparam, void*)
    {
        if (!wparam || diagnostic_lines > 120) {
            return;
        }
        diagnostic_lines++;
        const auto words = static_cast<const uint32_t*>(wparam);
        if (message == GW::UI::UIMessage::kUIPositionChanged) {
            const auto position = reinterpret_cast<const GW::UI::WindowPosition*>(words[1]);
            Log::Log("bars probe: window %u changed, state 0x%X", words[0], position ? position->state : 0u);
        }
        else {
            Log::Log("bars probe: setting message 0x%X (%u, %u)", static_cast<unsigned>(message), words[0], words[1]);
        }
    }

    void DumpBars()
    {
        for (const auto id : {GW::UI::WindowID_HealthBar, GW::UI::WindowID_EnergyBar, GW::UI::WindowID_Skillbar, GW::UI::WindowID_ExperienceBar, GW::UI::WindowID_TargetDisplay}) {
            const auto position = GW::UI::GetWindowPosition(id);
            if (position) {
                Log::Log("bars probe: window %u state 0x%X p1=%.1f,%.1f p2=%.1f,%.1f", static_cast<unsigned>(id), position->state, position->p1.x, position->p1.y, position->p2.x, position->p2.y);
            }
        }
        const auto root = GW::UI::GetRootFrame();
        int shown = 0;
        for (uint32_t id = 1; id < 4096 && shown < 90; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!frame || !frame->IsCreated() || !frame->IsVisible()) {
                continue;
            }
            const auto top_left = frame->position.GetTopLeftOnScreen(root);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(root);
            const auto width = bottom_right.x - top_left.x;
            const auto height = bottom_right.y - top_left.y;
            if (width < 150.f || width > 900.f || height < 12.f || height > 120.f) {
                continue;
            }
            shown++;
            const auto* parent = frame->relation.parent ? frame->relation.GetParent() : nullptr;
            Log::Log("bars probe: frame %u parent=%u offset=0x%X hash=%u template=%u rect=%.0f,%.0f-%.0f,%.0f", id, parent ? parent->frame_id : 0u, frame->child_offset_id, frame->relation.frame_hash_id, frame->template_type, top_left.x, top_left.y, bottom_right.x, bottom_right.y);
        }
    }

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

    void PushTooltipStyle()
    {
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 224));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(157, 157, 157, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    }

    void PopTooltipStyle()
    {
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }

    // ---- the health globe ----

    void DrawGlobe(ImDrawList* draw_list, const ImVec2& centre, const float radius, const GW::AgentLiving* player, const float scale)
    {
        const auto hp = std::clamp(player->hp, 0.f, 1.f);
        // the colour says what is wrong with you, as the game's own bar does
        ImU32 base = IM_COL32(140, 20, 14, 255);
        ImU32 light = IM_COL32(205, 50, 30, 255);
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

        draw_list->AddCircleFilled(centre, radius + 3.f * scale, IM_COL32(0, 0, 0, 235), 64);
        draw_list->AddCircleFilled(centre, radius, IM_COL32(34, 8, 6, 245), 64);

        const auto level = centre.y + radius - 2.f * radius * hp;
        if (hp > 0.f) {
            draw_list->PushClipRect({centre.x - radius, level}, {centre.x + radius, centre.y + radius}, true);
            draw_list->AddCircleFilled(centre, radius, base, 64);
            // a soft light from the upper left, built from circles that grow brighter towards it
            constexpr int rings = 9;
            for (int i = 1; i <= rings; i++) {
                const auto t = static_cast<float>(i) / rings;
                const ImVec2 where{centre.x - radius * 0.18f * t, centre.y - radius * 0.22f * t};
                draw_list->AddCircleFilled(where, radius * (1.f - 0.62f * t), GwUi::Lerp(base, light, t), 48);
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
        draw_list->AddCircle(centre, radius, IM_COL32(20, 4, 3, 255), 64, 2.f * scale);
        draw_list->AddCircle(centre, radius + 3.f * scale, IM_COL32(120, 92, 52, 160), 64, std::max(1.f, scale));

        const auto max_hp = player->max_hp ? player->max_hp : GameData::MaxHp(player);
        char text[24];
        if (max_hp) {
            snprintf(text, sizeof(text), "%.0f", std::round(hp * static_cast<float>(max_hp)));
        }
        else {
            snprintf(text, sizeof(text), "%.0f%%", hp * 100.f);
        }
        CentredText(draw_list, 20.f * scale, centre, IM_COL32(255, 244, 236, 255), text);

        const auto pips = max_hp ? static_cast<int>(std::lround(player->hp_pips * static_cast<float>(max_hp) / 2.f)) : 0;
        if (pips != 0) {
            char regen[8];
            snprintf(regen, sizeof(regen), "%+d", pips);
            CentredText(draw_list, 13.f * scale, {centre.x, centre.y + radius * 0.45f}, pips > 0 ? IM_COL32(170, 240, 150, 255) : IM_COL32(255, 160, 140, 255), regen);
        }
    }

    // ---- energy ----

    // A row of diamonds, as the Guild Wars 2 resource pips: each stands for a twelfth of your energy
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

    void SkillTooltip(const GW::Constants::SkillID skill_id, const GW::Skill* data)
    {
        PushTooltipStyle();
        ImGui::BeginTooltip();
        const auto& name = GameData::SkillName(skill_id)->string();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(data->IsElite() ? IM_COL32(255, 214, 74, 255) : IM_COL32(236, 232, 222, 255)), "%s", name.empty() ? "Skill" : name.c_str());
        if (data->GetEnergyCost()) {
            ImGui::Text("Energy %u", data->GetEnergyCost());
        }
        if (data->adrenaline) {
            ImGui::Text("Adrenaline %u", data->adrenaline / 25);
        }
        if (data->activation > 0.f) {
            ImGui::Text("Cast %.2g s", data->activation);
        }
        if (data->recharge) {
            ImGui::Text("Recharge %u s", data->recharge);
        }
        ImGui::EndTooltip();
        PopTooltipStyle();
    }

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
            SkillTooltip(skill.skill_id, data);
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

    // ---- effects ----

    struct Shown {
        GW::Constants::SkillID skill_id{};
        float remaining = 0.f;  // seconds, 0 when it does not run out
        uint32_t upkeep_id = 0; // set for an enchantment you are maintaining
        int kind = 0;           // 0 boon, 1 hex, 2 condition
    };

    std::vector<Shown> CollectEffects()
    {
        std::vector<Shown> shown;
        const auto add = [&shown](const Shown& entry) {
            for (auto& existing : shown) {
                if (existing.skill_id == entry.skill_id && !existing.upkeep_id && !entry.upkeep_id) {
                    existing.remaining = std::max(existing.remaining, entry.remaining);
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
                entry.remaining = effect.duration > 0.f ? static_cast<float>(effect.GetTimeRemaining()) / 1000.f : 0.f;
                entry.kind = data->type == GW::Constants::SkillType::Condition ? 2 : data->type == GW::Constants::SkillType::Hex ? 1 : 0;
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
        std::ranges::stable_sort(shown, {}, &Shown::kind); // boons first, then hexes and conditions
        return shown;
    }

    // Rows of icons above the right half, filling upwards
    void DrawEffects(ImDrawList* draw_list, const ImVec2& bottom_left, const float width, const float scale)
    {
        const auto effects = CollectEffects();
        const auto size = 30.f * scale;
        const auto gap = 4.f * scale;
        const auto per_row = std::max(1, static_cast<int>((width + gap) / (size + gap)));
        for (size_t i = 0; i < effects.size(); i++) {
            const auto& effect = effects[i];
            const auto column = static_cast<float>(i % per_row);
            const auto row = static_cast<float>(i / per_row);
            const ImVec2 min{bottom_left.x + column * (size + gap), bottom_left.y - size - row * (size + gap)};
            const ImVec2 max{min.x + size, min.y + size};
            const auto border = effect.kind == 2 ? IM_COL32(220, 70, 45, 255) : effect.kind == 1 ? IM_COL32(176, 86, 220, 255) : IM_COL32(60, 150, 170, 255);
            draw_list->AddRectFilled({min.x - 1.5f * scale, min.y - 1.5f * scale}, {max.x + 1.5f * scale, max.y + 1.5f * scale}, IM_COL32(0, 0, 0, 225));
            auto tint = IM_COL32_WHITE;
            if (effect.remaining > 0.f && effect.remaining < 3.f) {
                const auto wave = 0.5f + 0.5f * std::cos(static_cast<float>(ImGui::GetTime()) * 5.5f);
                tint = IM_COL32(255, 255, 255, static_cast<int>(80.f + 175.f * wave));
            }
            const auto icon = GameData::SkillIcon(effect.skill_id);
            if (icon && *icon) {
                draw_list->AddImage(*icon, min, max, {0.f, 0.f}, {1.f, 1.f}, tint);
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(40, 38, 34, 230));
            }
            draw_list->AddRect(min, max, border, 0.f, 0, std::max(1.f, 1.5f * scale));
            if (effect.remaining > 0.f && effect.remaining < 100000.f) {
                char text[12];
                if (effect.remaining >= 60.f) {
                    snprintf(text, sizeof(text), "%.0fm", std::floor(effect.remaining / 60.f));
                }
                else {
                    snprintf(text, sizeof(text), "%.0f", std::ceil(effect.remaining));
                }
                const auto text_size = 12.f * scale;
                const auto extent = ImGui::GetFont()->CalcTextSizeA(text_size, FLT_MAX, 0.f, text);
                ShadowedText(draw_list, text_size, {max.x - extent.x - 1.f, max.y - extent.y}, IM_COL32_WHITE, text);
            }
            if (effect.upkeep_id) {
                draw_list->AddCircleFilled({min.x + 6.f * scale, min.y + 6.f * scale}, 3.f * scale, IM_COL32(255, 226, 120, 255));
            }
            if (Hovering(min, max)) {
                PushTooltipStyle();
                const auto& name = GameData::SkillName(effect.skill_id)->string();
                ImGui::BeginTooltip();
                ImGui::TextUnformatted(name.empty() ? "Effect" : name.c_str());
                if (effect.remaining > 0.f) {
                    ImGui::TextDisabled("%.0f seconds left", effect.remaining);
                }
                if (effect.upkeep_id) {
                    ImGui::TextDisabled("Maintained. Double-click to stop.");
                }
                ImGui::EndTooltip();
                PopTooltipStyle();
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
    for (const auto message : {GW::UI::UIMessage::kUIPositionChanged, GW::UI::UIMessage::kPreferenceFlagChanged, GW::UI::UIMessage::kPreferenceEnumChanged, GW::UI::UIMessage::kPreferenceValueChanged, GW::UI::UIMessage::kUIFeatureChanged}) {
        GW::UI::RegisterUIMessageCallback(&diagnostic_entry, message, OnSettingMessage);
    }
}

void ActionBar::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const bool showing = Showing();
    static clock_t dump_at = 0;
    static bool dumped = false;
    if (showing && !dumped) {
        if (!dump_at) {
            dump_at = clock() + 4 * CLOCKS_PER_SEC;
        }
        else if (clock() > dump_at) {
            dumped = true;
            DumpBars();
        }
    }
    SetGameBarsHidden(options.hide_game_bars && showing);
    SetGameWindow(GW::UI::WindowID_HealthBar, options.hide_health_bar && showing, options.hid_health_bar);
    SetGameWindow(GW::UI::WindowID_EnergyBar, options.hide_energy_bar && showing, options.hid_energy_bar);
}

void ActionBar::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&diagnostic_entry);
    SetGameBarsHidden(false);
    SetGameWindow(GW::UI::WindowID_HealthBar, false, options.hid_health_bar);
    SetGameWindow(GW::UI::WindowID_EnergyBar, false, options.hid_energy_bar);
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

    for (int i = 0; i < 8; i++) {
        const auto x = i < 4 ? left_x + static_cast<float>(i) * (slot + gap) : right_x + static_cast<float>(i - 4) * (slot + gap);
        DrawSlot(draw_list, {x, slot_top}, slot, i, skillbar->skills[i], player, scale);
    }
    DrawGlobe(draw_list, {centre_x, slot_bottom - globe / 2.f + 7.f * scale}, globe / 2.f, player, scale);
    if (options.show_energy) {
        DrawEnergy(draw_list, {left_x, slot_top - 30.f * scale}, half_width, player, scale);
    }
    if (options.show_effects) {
        DrawEffects(draw_list, {right_x, slot_top - 14.f * scale}, half_width, scale);
    }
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
    EndCard();

    BeginCard("The game's own bars", ICON_FA_EYE_SLASH);
    Toggle("Hide the game's health bar", &options.hide_health_bar);
    Toggle("Hide the game's energy bar", &options.hide_energy_bar);
    Toggle("Hide the game's skill bar and effects", &options.hide_game_bars, "Switch this off if your number keys stop using skills, or you want both.");
    Note("Health and energy use the same switches as the game's Options > Interface. They are off only while the action bar shows, and unloading the companion switches them back on.");
    EndCard();
}
