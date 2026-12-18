#include "Common.h"
#include "../ui/TextSizes.h"

#include <fstream>

#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "EncString.h"
#include "Fonts.h"
#include "GameData.h"
#include "GwTooltip.h"
#include "Log.h"
#include "Paths.h"
#include "SkillFacts.h"
#include "SkillTooltip.h"
#include "Text.h"
#include "Textures.h"
#include "../ui/EffectIcon.h"

namespace {
    // stand-ins the game prints where a number depends on a rank we do not know; swapped for ranges afterwards
    constexpr uint32_t kUnknown[3] = {991, 992, 993};

    using Descriptions = std::map<std::pair<uint32_t, int>, std::unique_ptr<EncString>>;
    Descriptions descriptions;
    Descriptions concise_texts;
    std::map<std::pair<uint32_t, int>, std::vector<SkillFacts::Fact>> facts;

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

    // One of a skill's texts (its description, or the short one) as the game encodes it, with its three numbers filled in
    std::wstring Encode(const GW::Skill& skill, const int rank, const uint32_t text_id)
    {
        wchar_t id[16] = {};
        if (!text_id || !GW::UI::UInt32ToEncStr(text_id, id, std::size(id))) {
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

    // With ranges where the rank is not known
    std::string Ranged(std::string text, const GW::Skill& skill, const int rank)
    {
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

    std::string Words(Descriptions& kept, const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank, const uint32_t text_id)
    {
        auto& entry = kept[{static_cast<uint32_t>(skill_id), rank}];
        if (!entry) {
            const auto encoded = Encode(skill, rank, text_id);
            if (encoded.empty()) {
                return {};
            }
            entry = std::make_unique<EncString>(encoded.c_str());
        }
        return Ranged(entry->string(), skill, rank);
    }

    std::string Description(const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank) { return Words(descriptions, skill_id, skill, rank, skill.description); }

    // a duration standing alone is a condition's, for what strikes once and leaves nothing of its own on anyone
    bool ConditionLasts(const GW::Skill& skill)
    {
        using GW::Constants::SkillType;
        return skill.type == SkillType::Attack || skill.type == SkillType::PetAttack || skill.type == SkillType::Signet || skill.type == SkillType::Spell || skill.type == SkillType::Skill || skill.type == SkillType::Skill2;
    }

    // The rows of facts under a skill, read from its short description; kept once the game has put that into words
    const std::vector<SkillFacts::Fact>& FactsOf(const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank)
    {
        static const std::vector<SkillFacts::Fact> none;
        const std::pair<uint32_t, int> key{static_cast<uint32_t>(skill_id), rank};
        if (const auto found = facts.find(key); found != facts.end()) {
            return found->second;
        }
        const auto concise = Words(concise_texts, skill_id, skill, rank, skill.concise);
        if (concise.empty()) {
            return none;
        }
        return facts.emplace(key, SkillFacts::From(concise, ConditionLasts(skill))).first->second;
    }

    GW::Constants::SkillID ConditionSkill(const std::string& name)
    {
        using GW::Constants::SkillID;
        const std::pair<const char*, SkillID> conditions[] = {{"Bleeding", SkillID::Bleeding}, {"Blind", SkillID::Blind}, {"Burning", SkillID::Burning}, {"Cracked Armor", SkillID::Cracked_Armor},
                                                              {"Crippled", SkillID::Crippled}, {"Dazed", SkillID::Dazed}, {"Deep Wound", SkillID::Deep_Wound}, {"Disease", SkillID::Disease},
                                                              {"Poison", SkillID::Poison}, {"Weakness", SkillID::Weakness}};
        for (const auto& [known, id] : conditions) {
            if (name == known) {
                return id;
            }
        }
        return SkillID::No_Skill;
    }

    // the picture before a row: the condition's own, as a shield, or one of Guild Wars 2's for its facts
    void FactPicture(ImDrawList* draw_list, const SkillFacts::Fact& fact, const ImVec2& at, const float side)
    {
        using SkillFacts::Kind;
        if (fact.kind == Kind::Condition) {
            EffectIcon::Draw(draw_list, {ConditionSkill(fact.what), EffectIcon::Kind::Condition}, at, {at.x + side, at.y + side}, false);
            return;
        }
        const char* picture = "gw2/facts/duration.png";
        switch (fact.kind) {
            case Kind::Damage:
            case Kind::BonusDamage: picture = "gw2/facts/damage.png"; break;
            case Kind::Healing: picture = "gw2/facts/healing.png"; break;
            case Kind::LifeSteal: picture = "gw2/facts/life_steal.png"; break;
            case Kind::Regeneration: picture = "gw2/facts/regeneration.png"; break;
            case Kind::Degeneration: picture = "gw2/facts/degeneration.png"; break;
            case Kind::EnergyGain:
            case Kind::EnergySteal:
            case Kind::EnergyLoss:
            case Kind::EnergyRegeneration:
            case Kind::EnergyDegeneration: picture = "gw2/tooltip/energy.png"; break;
            case Kind::Radius: picture = "gw2/facts/radius.png"; break;
            case Kind::Knockdown: picture = "gw2/facts/knockdown.png"; break;
            case Kind::Interrupt: picture = "gw2/facts/interrupt.png"; break;
            case Kind::ArmorPenetration: picture = "gw2/facts/penetration.png"; break;
            case Kind::Speed: picture = "gw2/facts/speed.png"; break;
            case Kind::Slow: picture = "gw2/facts/slow.png"; break;
            case Kind::SpiritLevel: picture = "gw2/facts/spirit.png"; break;
            default: break;
        }
        if (const auto texture = Textures::FromAsset(picture); texture && *texture) {
            draw_list->AddImage(*texture, at, {at.x + side, at.y + side});
        }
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

    // Measured from Guild Wars 2 on a screen 1440 high
    void Draw(const GW::Constants::SkillID skill_id, const GW::Skill& skill, const int rank, const std::string& attribute, const float remaining, const char* extra, const std::vector<Cost>& costs)
    {
        const auto k = GwTooltip::Scale();
        const auto regular = Fonts::Tooltip();
        const auto italic = Fonts::TooltipItalic();
        const auto title_size = TextSizes::skillName * k;
        const auto body_size = TextSizes::skillBody * k;
        const auto cost_size = TextSizes::skillCost * k;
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
        const auto facts_after = paragraphs.size(); // the rows of facts come here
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
        // a row of facts: its picture, the line beside it, and under the line what it depends on
        struct FactRow {
            const SkillFacts::Fact* fact;
            std::string line;
        };
        std::vector<FactRow> rows;
        const auto picture_side = std::round(22.f * k);
        const auto fact_indent = picture_side + 7.f * k;
        const auto note_size = TextSizes::skillNote * k;
        if (GwTooltip::Look().facts) {
            for (const auto& fact : FactsOf(skill_id, skill, rank)) {
                rows.push_back({&fact, SkillFacts::Line(fact)});
                width = std::max(width, fact_indent + std::min(widest - fact_indent, extent(regular, body_size, rows.back().line).x));
                if (!fact.note.empty()) {
                    width = std::max(width, fact_indent + std::min(widest - fact_indent, extent(italic, note_size, fact.note).x));
                }
            }
        }
        width = std::ceil(std::max(width, 220.f * k));
        const auto header_height = costs_width > 0.f ? std::max({title_size, cost_size, icon_size}) : title_size;
        auto height = header_height;
        for (const auto& paragraph : paragraphs) {
            height += paragraph.gap + extent(paragraph.font, paragraph.size, paragraph.text, width).y;
        }
        const auto row_height = [&](const FactRow& row) {
            auto text_height = extent(regular, body_size, row.line, width - fact_indent).y;
            if (!row.fact->note.empty()) {
                text_height += extent(italic, note_size, row.fact->note, width - fact_indent).y;
            }
            return std::max(picture_side, text_height) + 4.f * k;
        };
        if (!rows.empty()) {
            height += 8.f * k;
            for (const auto& row : rows) {
                height += row_height(row);
            }
        }
        const ImVec2 size{width + pad * 2.f, std::ceil(height) + pad * 2.f};

        GwTooltip::Place(size);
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

            GwTooltip::Box(draw_list, min, max);

            const ImVec2 origin{min.x + pad, min.y + pad};
            GwTooltip::Text(draw_list, regular, title_size, origin, IM_COL32(255, 204, 119, 255), name);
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
                GwTooltip::Text(draw_list, regular, cost_size, {x, origin.y}, cost->color, cost->text);
                x -= 9.f * k;
            }
            auto y = origin.y + header_height;
            for (size_t i = 0; i <= paragraphs.size(); i++) {
                if (i == facts_after && !rows.empty()) {
                    y += 8.f * k;
                    for (const auto& row : rows) {
                        const float tall = row_height(row);
                        FactPicture(draw_list, *row.fact, {std::round(origin.x), std::round(y)}, picture_side);
                        const auto line_height = extent(regular, body_size, row.line, width - fact_indent).y;
                        // a line with nothing under it sits level with its picture
                        const float line_y = row.fact->note.empty() && line_height < picture_side ? y + (picture_side - line_height) / 2.f : y;
                        GwTooltip::Text(draw_list, regular, body_size, {origin.x + fact_indent, line_y}, IM_COL32(178, 174, 166, 255), row.line, width - fact_indent);
                        if (!row.fact->note.empty()) {
                            GwTooltip::Text(draw_list, italic, note_size, {origin.x + fact_indent, y + line_height}, IM_COL32(146, 140, 128, 255), row.fact->note, width - fact_indent);
                        }
                        y += tall;
                    }
                }
                if (i == paragraphs.size()) {
                    break;
                }
                const auto& paragraph = paragraphs[i];
                y += paragraph.gap;
                GwTooltip::Text(draw_list, paragraph.font, paragraph.size, {origin.x, y}, paragraph.color, paragraph.text, width);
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
    Draw(skill_id, *skill, std::min(rank, 21), OwnRank(*skill).attribute, remaining, extra, {});
}

void SkillTooltip::ShowOnBar(const GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    if (!skill) {
        return;
    }
    const auto rank = OwnRank(*skill);
    Draw(skill_id, *skill, std::min(rank.level, 21), rank.attribute, 0.f, nullptr, Costs(*skill));
}

std::string SkillTooltip::DescriptionOf(const GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    return skill ? Description(skill_id, *skill, -1) : std::string();
}

namespace {
    struct Reported {
        uint32_t id = 0;
        std::unique_ptr<EncString> name, concise;
        bool lasts = false;
    };
    // all on the game's thread
    std::vector<Reported> report;
    size_t report_asked = 0;
    ULONGLONG report_since = 0;
    constexpr int REPORT_RANK = 12;

    void Say(const std::wstring& words) { GW::Chat::WriteChat(GW::Chat::Channel::CHANNEL_MODERATOR, words.c_str(), L"GW Companion"); }
}

void SkillTooltip::StartReport()
{
    report.clear();
    report_asked = 0;
    for (uint32_t id = 1; id < 3600; id++) {
        const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(id));
        if (skill && static_cast<uint32_t>(skill->skill_id) == id && skill->IsPlayable() && skill->concise && skill->name) {
            report.push_back({id, nullptr, nullptr, ConditionLasts(*skill)});
        }
    }
    report_since = GetTickCount64();
    Say(std::format(L"Reading {} skills; this takes a few seconds.", report.size()));
}

void SkillTooltip::StepReport()
{
    if (report.empty()) {
        return;
    }
    // the game is asked for a few texts at a time
    for (int i = 0; i < 40 && report_asked < report.size(); i++, report_asked++) {
        auto& entry = report[report_asked];
        const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(entry.id));
        entry.name = std::make_unique<EncString>(skill->name);
        entry.concise = std::make_unique<EncString>(Encode(*skill, REPORT_RANK, skill->concise).c_str());
        entry.name->string();
        entry.concise->string();
    }
    if (report_asked < report.size()) {
        return;
    }
    const bool waiting = std::ranges::any_of(report, [](const Reported& entry) { return entry.name->IsDecoding() || entry.concise->IsDecoding(); });
    if (waiting && GetTickCount64() - report_since < 60000) {
        return;
    }
    const auto path = Paths::Data() / L"skill_facts.txt";
    std::ofstream file(path, std::ios::binary);
    for (auto& entry : report) {
        const auto concise = entry.concise->string();
        file << entry.id << '\t' << entry.name->string() << '\t' << (entry.lasts ? 1 : 0) << '\t' << concise << '\t';
        bool first = true;
        for (const auto& fact : SkillFacts::From(concise, entry.lasts)) {
            file << (first ? "" : " | ") << SkillFacts::Line(fact);
            if (!fact.note.empty()) {
                file << " [" << fact.note << "]";
            }
            first = false;
        }
        file << "\r\n";
    }
    Log::Log("skill facts: %zu skills written", report.size());
    Say(std::format(L"{} skills written to Documents\\GWReforgedCompanion\\skill_facts.txt", report.size()));
    report.clear();
}

void SkillTooltip::Shutdown()
{
    report.clear();
    facts.clear();
    concise_texts.clear();
    descriptions.clear();
    attribute_names.clear();
}
