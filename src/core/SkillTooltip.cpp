#include "Common.h"

#include <GWCA/Constants/Skills.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../ui/GwUi.h"
#include "EncString.h"
#include "GameData.h"
#include "SkillTooltip.h"

namespace {
    // stand-ins the game prints where a number depends on a rank we do not know; swapped for ranges afterwards
    constexpr uint32_t kUnknown[3] = {991, 992, 993};

    std::map<std::pair<uint32_t, int>, std::unique_ptr<EncString>> descriptions;

    const char* KindName(const GW::Constants::SkillType type)
    {
        switch (type) {
            case GW::Constants::SkillType::Stance: return "Stance";
            case GW::Constants::SkillType::Hex: return "Hex Spell";
            case GW::Constants::SkillType::Spell: return "Spell";
            case GW::Constants::SkillType::Enchantment: return "Enchantment Spell";
            case GW::Constants::SkillType::Signet: return "Signet";
            case GW::Constants::SkillType::Condition: return "Condition";
            case GW::Constants::SkillType::Well: return "Well Spell";
            case GW::Constants::SkillType::Ward: return "Ward Spell";
            case GW::Constants::SkillType::Glyph: return "Glyph";
            case GW::Constants::SkillType::Attack: return "Attack";
            case GW::Constants::SkillType::Shout: return "Shout";
            case GW::Constants::SkillType::Preparation: return "Preparation";
            case GW::Constants::SkillType::Trap: return "Trap";
            case GW::Constants::SkillType::Ritual: return "Binding Ritual";
            case GW::Constants::SkillType::ItemSpell: return "Item Spell";
            case GW::Constants::SkillType::WeaponSpell: return "Weapon Spell";
            case GW::Constants::SkillType::Form: return "Form";
            case GW::Constants::SkillType::Chant: return "Chant";
            case GW::Constants::SkillType::EchoRefrain: return "Echo";
            default: return "Skill";
        }
    }

    struct Numbers {
        uint32_t low[3];
        uint32_t high[3];
    };

    Numbers NumbersOf(const GW::Skill& skill)
    {
        return {{skill.scale0, skill.bonusScale0, skill.duration0}, {skill.scale15, skill.bonusScale15, skill.duration15}};
    }

    // The description as the game encodes it, with its three numbers filled in
    std::wstring Encode(const GW::Skill& skill, const int rank)
    {
        wchar_t id[16] = {};
        if (!skill.description || !GW::UI::UInt32ToEncStr(skill.description, id, std::size(id))) {
            return {};
        }
        std::wstring encoded = id;
        const auto numbers = NumbersOf(skill);
        for (int i = 0; i < 3; i++) {
            auto value = numbers.low[i];
            if (numbers.low[i] != numbers.high[i]) {
                value = rank < 0 ? kUnknown[i]
                                 : static_cast<uint32_t>(std::lround(static_cast<float>(numbers.low[i]) + (static_cast<float>(numbers.high[i]) - static_cast<float>(numbers.low[i])) * static_cast<float>(rank) / 15.f));
            }
            for (const auto part : {0x10A + i, 0x104, 0x101, static_cast<int>(0x100 + std::min<uint32_t>(value, 0x7000)), 0x1}) {
                encoded.push_back(static_cast<wchar_t>(part));
            }
        }
        return encoded;
    }

    std::string Description(const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank)
    {
        auto& entry = descriptions[{static_cast<uint32_t>(skill_id), rank}];
        if (!entry) {
            const auto encoded = Encode(skill, rank);
            if (encoded.empty()) {
                return {};
            }
            entry = std::make_unique<EncString>(encoded.c_str());
        }
        auto text = entry->string();
        if (rank < 0) {
            const auto numbers = NumbersOf(skill);
            for (int i = 0; i < 3; i++) {
                if (numbers.low[i] == numbers.high[i]) {
                    continue;
                }
                const auto stand_in = std::to_string(kUnknown[i]);
                const auto range = std::format("{}...{}", numbers.low[i], numbers.high[i]);
                for (auto at = text.find(stand_in); at != std::string::npos; at = text.find(stand_in, at + range.size())) {
                    text.replace(at, stand_in.size(), range);
                }
            }
        }
        return text;
    }
} // namespace

void SkillTooltip::Show(const GW::Constants::SkillID skill_id, const int rank, const float remaining, const char* extra)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    if (!skill) {
        return;
    }
    const auto name = GameData::SkillName(skill_id)->string();
    const auto description = Description(skill_id, *skill, std::min(rank, 21));
    const auto scale = GwUi::Scale();

    GwUi::PushTheme();
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(14, 12, 10, 244));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(150, 128, 88, 200));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.f * scale, 9.f * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
    if (ImGui::BeginTooltip()) {
        const auto width = 300.f * scale;
        const auto icon_size = 36.f * scale;
        const auto icon = GameData::SkillIcon(skill_id);
        const auto top = ImGui::GetCursorPos();
        if (icon && *icon) {
            ImGui::Image(*icon, {icon_size, icon_size});
        }
        else {
            ImGui::Dummy({icon_size, icon_size});
        }
        ImGui::SetCursorPos({top.x + icon_size + 9.f * scale, top.y});
        ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.46f, 1.f), "%s", name.empty() ? "..." : name.c_str());
        ImGui::SetCursorPos({top.x + icon_size + 9.f * scale, top.y + ImGui::GetTextLineHeight() + 1.f});
        ImGui::TextDisabled("%s%s", skill->IsElite() ? "Elite " : "", KindName(skill->type));
        ImGui::SetCursorPos({top.x, top.y + std::max(icon_size, ImGui::GetTextLineHeight() * 2.f) + 7.f * scale});
        if (!description.empty()) {
            ImGui::PushTextWrapPos(top.x + width);
            ImGui::TextUnformatted(description.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::Dummy({width, 1.f});
        if (remaining > 0.f && remaining < 100000.f) {
            ImGui::TextColored(ImVec4(0.62f, 0.86f, 0.55f, 1.f), "%.0f seconds left", std::ceil(remaining));
        }
        if (extra) {
            ImGui::TextDisabled("%s", extra);
        }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    GwUi::PopTheme();
}

void SkillTooltip::Shutdown()
{
    descriptions.clear();
}
