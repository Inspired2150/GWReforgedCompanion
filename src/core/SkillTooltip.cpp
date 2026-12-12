#include "Common.h"

#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "EncString.h"
#include "Fonts.h"
#include "GameData.h"
#include "SkillTooltip.h"
#include "Textures.h"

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
    std::map<uint32_t, std::unique_ptr<EncString>> attribute_names;

    struct Rank {
        std::string attribute; // empty for a skill that no attribute governs
        int level = -1;        // yours, with runes and the like
    };

    Rank OwnRank(const GW::Skill& skill)
    {
        Rank rank;
        const auto id = static_cast<GW::Constants::Attribute>(static_cast<uint8_t>(skill.attribute));
        const auto info = GW::SkillbarMgr::GetAttributeConstantData(id);
        const auto world = GW::GetWorldContext();
        const auto player = GW::Agents::GetControlledCharacter();
        if (!info || !info->name_id || !world || !player) {
            return rank;
        }
        auto& name = attribute_names[info->name_id];
        if (!name) {
            name = std::make_unique<EncString>(static_cast<uint32_t>(info->name_id));
        }
        rank.attribute = name->string();
        for (const auto& entry : world->attributes) {
            if (entry.agent_id != player->agent_id) {
                continue;
            }
            for (const auto& attribute : entry.attribute) {
                if (attribute.id == id) {
                    // a level beyond what any bonus can reach is not to be believed
                    rank.level = static_cast<int>(attribute.level > 24 ? attribute.level_base : attribute.level);
                    break;
                }
            }
        }
        return rank;
    }

    // Seconds to cast as the game writes them: quarters as fractions
    std::string Seconds(const float seconds)
    {
        const auto quarters = static_cast<int>(std::lround(seconds * 4.f));
        constexpr const char* fraction[] = {"", "\xC2\xBC", "\xC2\xBD", "\xC2\xBE"};
        const auto whole = quarters / 4;
        return (whole ? std::to_string(whole) : std::string()) + fraction[quarters % 4];
    }

    // One thing a skill costs: a number and either Guild Wars 2's icon for it or, where it has none, a word
    struct Cost {
        std::string text;
        const char* icon = nullptr;
        ImU32 color = IM_COL32(222, 222, 222, 255);
    };

    std::vector<Cost> Costs(const GW::Skill& skill)
    {
        constexpr auto red = IM_COL32(226, 108, 92, 255);
        constexpr auto blue = IM_COL32(150, 190, 240, 255);
        std::vector<Cost> costs;
        if (skill.health_cost) {
            costs.push_back({std::format("{}% health", skill.health_cost), nullptr, red});
        }
        if (skill.special & 0x1 && skill.overcast) {
            costs.push_back({std::format("{} overcast", skill.overcast), nullptr, blue});
        }
        if (skill.duration0 == 0x20000) {
            costs.push_back({"\xE2\x88\x92" "1 upkeep", nullptr, blue});
        }
        if (skill.adrenaline) {
            costs.push_back({std::format("{} adrenaline", skill.adrenaline / 25), nullptr, red});
        }
        if (skill.GetEnergyCost()) {
            costs.push_back({std::to_string(skill.GetEnergyCost()), "energy"});
        }
        if (skill.activation > 0.f) {
            costs.push_back({Seconds(skill.activation), "cast"});
        }
        if (skill.recharge) {
            costs.push_back({std::to_string(skill.recharge), "recharge"});
        }
        return costs;
    }

    // Guild Wars opens a description with what kind of skill it is ("Elite Hex Spell."), which belongs in the note.
    // Takes that sentence off and returns it, or nothing if the description does not start that way.
    std::string TakeKind(std::string& description)
    {
        constexpr const char* kinds[] = {"Spell", "Skill", "Attack", "Signet", "Stance", "Shout", "Glyph", "Trap", "Ritual", "Preparation", "Form", "Chant", "Echo", "Refrain", "Condition"};
        const auto end = description.find(". ");
        if (end == std::string::npos || end > 40) {
            return {};
        }
        const auto first = description.substr(0, end);
        if (std::ranges::none_of(kinds, [&first](const char* kind) { return first.ends_with(kind); })) {
            return {};
        }
        description.erase(0, end + 2);
        return first + ".";
    }

    struct Paragraph {
        std::string text;
        ImFont* font;
        float size;
        ImU32 color;
        float gap; // above it
    };

    void Text(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& at, const ImU32 color, const std::string& text, const float wrap = 0.f)
    {
        const auto edge = std::max(1.f, std::floor(size / 15.f));
        draw_list->AddText(font, size, {at.x + edge, at.y + edge}, IM_COL32(0, 0, 0, 215), text.c_str(), nullptr, wrap);
        draw_list->AddText(font, size, at, color, text.c_str(), nullptr, wrap);
    }

    // Measured from Guild Wars 2 on a screen 1440 high
    void Draw(const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank, const std::string& attribute, const float remaining, const char* extra, const std::vector<Cost>& costs, const ImVec2* above)
    {
        const auto display = ImGui::GetIO().DisplaySize;
        const auto k = display.y / 1440.f;
        const auto regular = Fonts::Quest();
        const auto italic = Fonts::QuestItalic();
        const auto title_size = 17.f * k;
        const auto body_size = 16.f * k;
        const auto cost_size = 15.f * k;
        const auto icon_size = 15.f * k;
        const auto pad = std::floor(8.f * k);
        const auto widest = 310.f * k; // where the description wraps

        auto name = GameData::SkillName(skill_id)->string();
        if (name.empty()) {
            name = "...";
        }
        const auto extent = [](ImFont* font, const float size, const std::string& text, const float wrap = 0.f) { return font->CalcTextSizeA(size, FLT_MAX, wrap, text.c_str()); };

        float costs_width = 0.f;
        for (const auto& cost : costs) {
            costs_width += extent(regular, cost_size, cost.text).x + (cost.icon ? icon_size + 2.f * k : 0.f) + 9.f * k;
        }

        std::vector<Paragraph> paragraphs;
        auto description = Description(skill_id, skill, rank);
        auto note = TakeKind(description);
        if (note.empty()) {
            note = std::string(skill.IsElite() ? "Elite " : "") + KindName(skill.type) + ".";
        }
        if (!description.empty()) {
            paragraphs.push_back({description, regular, body_size, IM_COL32(255, 255, 255, 255), 5.f * k});
        }
        if (!attribute.empty()) {
            note += " " + attribute + (rank >= 0 ? " " + std::to_string(rank) : std::string()) + ".";
        }
        paragraphs.push_back({note, italic, body_size, IM_COL32(187, 187, 187, 255), 11.f * k});
        if (remaining > 0.f && remaining < 100000.f) {
            paragraphs.push_back({std::format("{:.0f} seconds left", std::ceil(remaining)), regular, body_size, IM_COL32(158, 220, 140, 255), 8.f * k});
        }
        if (extra) {
            paragraphs.push_back({extra, italic, body_size, IM_COL32(170, 170, 170, 255), 4.f * k});
        }

        // as narrow as what it says allows
        auto width = extent(regular, title_size, name).x + (costs_width > 0.f ? costs_width + 14.f * k : 0.f);
        for (const auto& paragraph : paragraphs) {
            width = std::max(width, std::min(widest, extent(paragraph.font, paragraph.size, paragraph.text, widest).x));
        }
        width = std::ceil(std::max(width, 220.f * k));
        auto height = title_size;
        for (const auto& paragraph : paragraphs) {
            height += paragraph.gap + extent(paragraph.font, paragraph.size, paragraph.text, width).y;
        }
        const ImVec2 size{width + pad * 2.f, std::ceil(height) + pad * 2.f};

        if (above) {
            ImGui::SetNextWindowPos({std::clamp(above->x, 0.f, std::max(0.f, display.x - size.x)), std::max(0.f, above->y - size.y)});
        }
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        if (ImGui::BeginTooltip()) {
            const auto draw_list = ImGui::GetWindowDrawList();
            const auto min = ImGui::GetCursorScreenPos();
            const ImVec2 max{min.x + size.x, min.y + size.y};
            ImGui::Dummy(size);

            const auto background = Textures::FromAsset("gw2/tooltip/background.png");
            if (background && *background) {
                // drawn at its own size, not stretched, and as see-through as it is: the patch of window art that Guild
                // Wars 2's tooltips show
                const ImVec2 uv{std::min(1.f, size.x / (512.f * k)), std::min(1.f, size.y / (512.f * k))};
                draw_list->AddImage(*background, min, max, {0.f, 0.f}, uv);
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(26, 24, 21, 250));
            }
            const auto edge = std::max(1.f, std::floor(2.f * k));
            draw_list->AddRect({min.x + edge / 2.f, min.y + edge / 2.f}, {max.x - edge / 2.f, max.y - edge / 2.f}, IM_COL32(4, 4, 4, 235), 0.f, 0, edge);

            const ImVec2 origin{min.x + pad, min.y + pad};
            Text(draw_list, regular, title_size, origin, IM_COL32(255, 204, 119, 255), name);
            auto x = origin.x + width;
            for (auto cost = costs.rbegin(); cost != costs.rend(); ++cost) {
                if (cost->icon) {
                    x -= icon_size;
                    const auto icon = Textures::FromAsset(std::format("gw2/tooltip/{}.png", cost->icon));
                    if (icon && *icon) {
                        draw_list->AddImage(*icon, {x, origin.y}, {x + icon_size, origin.y + icon_size});
                    }
                    x -= 2.f * k;
                }
                x -= extent(regular, cost_size, cost->text).x;
                Text(draw_list, regular, cost_size, {x, origin.y}, cost->color, cost->text);
                x -= 9.f * k;
            }
            auto y = origin.y + title_size;
            for (const auto& paragraph : paragraphs) {
                y += paragraph.gap;
                Text(draw_list, paragraph.font, paragraph.size, {origin.x, y}, paragraph.color, paragraph.text, width);
                y += extent(paragraph.font, paragraph.size, paragraph.text, width).y;
            }
            ImGui::EndTooltip();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
    }
} // namespace

void SkillTooltip::Show(const GW::Constants::SkillID skill_id, const int rank, const float remaining, const char* extra)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    if (!skill) {
        return;
    }
    Draw(skill_id, *skill, std::min(rank, 21), OwnRank(*skill).attribute, remaining, extra, {}, nullptr);
}

void SkillTooltip::ShowOnBar(const GW::Constants::SkillID skill_id, const ImVec2& above)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    if (!skill) {
        return;
    }
    const auto rank = OwnRank(*skill);
    Draw(skill_id, *skill, std::min(rank.level, 21), rank.attribute, 0.f, nullptr, Costs(*skill), &above);
}

void SkillTooltip::Shutdown()
{
    descriptions.clear();
    attribute_names.clear();
}
