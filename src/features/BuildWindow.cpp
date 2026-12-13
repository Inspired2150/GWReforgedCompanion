#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/BuildRules.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GwTooltip.h"
#include "../core/ItemSearch.h"
#include "../core/Log.h"
#include "../core/PartyMembers.h"
#include "../core/Settings.h"
#include "../core/SkillTooltip.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "BuildWindow.h"
#include "HeroFrame.h"
#include "WorldMapConstants.h"

#include <fstream>

namespace {
    using BuildRules::Build;

    BuildWindow::Options options;
    std::atomic<bool> open = false;
    std::atomic<bool> fresh = false; // the page was opened anew: the drawing thread forgets what it held

    constexpr ImU32 WHITE = IM_COL32(240, 238, 232, 255);
    constexpr ImU32 CREAM = IM_COL32(236, 226, 204, 255);
    constexpr ImU32 MUTED = IM_COL32(158, 152, 140, 255);
    constexpr ImU32 GOLD = IM_COL32(238, 214, 130, 255);
    constexpr ImU32 GREEN = IM_COL32(120, 225, 90, 255);
    constexpr ImU32 WELL = IM_COL32(5, 8, 9, 170);

    constexpr const char* PROFESSIONS[11] = {"None", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
    constexpr const char* SHORT_PROFESSIONS[11] = {"-", "W", "R", "Mo", "N", "Me", "E", "A", "Rt", "P", "D"};

    const char* ProfessionName(const uint32_t profession) { return profession < 11 ? PROFESSIONS[profession] : "?"; }

    const char* AttributeName(const uint32_t attribute)
    {
        static constexpr const char* names[BuildRules::ATTRIBUTES] = {
            "Fast Casting", "Illusion Magic", "Domination Magic", "Inspiration Magic", "Blood Magic", "Death Magic", "Soul Reaping", "Curses", "Air Magic", "Earth Magic", "Fire Magic", "Water Magic",
            "Energy Storage", "Healing Prayers", "Smiting Prayers", "Protection Prayers", "Divine Favor", "Strength", "Axe Mastery", "Hammer Mastery", "Swordsmanship", "Tactics", "Beast Mastery",
            "Expertise", "Wilderness Survival", "Marksmanship", "", "", "", "Dagger Mastery", "Deadly Arts", "Shadow Arts", "Communing", "Restoration Magic", "Channeling Magic", "Critical Strikes",
            "Spawning Power", "Spear Mastery", "Command", "Motivation", "Leadership", "Scythe Mastery", "Wind Prayers", "Earth Prayers", "Mysticism"};
        return attribute < BuildRules::ATTRIBUTES ? names[attribute] : "";
    }

    // ---- what the game holds ----

    struct Reading {
        Build build;
        std::array<uint8_t, BuildRules::ATTRIBUTES> levels{}; // with runes and the like
        uint32_t unlocked = 0;                                // secondary professions, a bit each
        int budget = 200;
    };

    bool Read(const uint32_t agent_id, Reading& reading)
    {
        const auto world = GW::GetWorldContext();
        const auto skillbar = GW::SkillbarMgr::GetSkillbar(agent_id);
        const auto attributes = GW::PartyMgr::GetAgentAttributes(agent_id);
        if (!world || !skillbar || !attributes) {
            return false;
        }
        auto& build = reading.build;
        for (const auto& state : world->party_profession_states) {
            if (state.agent_id == agent_id) {
                build.primary = static_cast<uint32_t>(state.primary);
                build.secondary = static_cast<uint32_t>(state.secondary);
                reading.unlocked = state.unlocked_professions;
            }
        }
        if (!build.primary) {
            const auto agent = GW::Agents::GetAgentByID(agent_id);
            const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
            if (!living) {
                return false;
            }
            build.primary = static_cast<uint32_t>(living->primary);
            build.secondary = static_cast<uint32_t>(living->secondary);
        }
        // an entry can be left over from before points were moved, so only this pair's attributes are read; a number
        // beyond any rank is a mark for "none"
        for (const auto profession : {build.primary, build.secondary}) {
            for (const auto id : BuildRules::AttributesOf(profession)) {
                const auto& held = attributes[id];
                const auto base = held.level_base > 24 ? 0u : std::min<uint32_t>(held.level_base, BuildRules::HIGHEST);
                build.ranks[id] = static_cast<uint8_t>(base);
                reading.levels[id] = static_cast<uint8_t>(held.level > 24 ? base : held.level);
            }
        }
        for (const auto id : BuildRules::AttributesOf(build.secondary)) {
            if (BuildRules::IsPrimaryAttribute(id)) {
                build.ranks[id] = 0;
                reading.levels[id] = 0;
            }
        }
        for (size_t i = 0; i < BuildRules::SLOTS; i++) {
            build.skills[i] = static_cast<uint32_t>(skillbar->skills[i].skill_id);
        }
        // past the attributes the game keeps the points in hand and the points there are
        const auto& points = attributes[53];
        const auto spent = BuildRules::Spent(build);
        const bool sane = points.increment_points && points.increment_points <= 200 && points.decrement_points <= points.increment_points;
        reading.budget = sane ? static_cast<int>(points.increment_points) : std::max(200, spent);
        static std::map<uint32_t, std::string> told;
        const auto line = std::format("build: agent {} {}/{}: {} points spent, the game says {} of {} in hand", agent_id, build.primary, build.secondary, spent, points.decrement_points, points.increment_points);
        if (told.size() < 64 && told[agent_id] != line) {
            told[agent_id] = line;
            Log::Log("%s", line.c_str());
        }
        return true;
    }

    GW::SkillbarMgr::SkillTemplate TemplateOf(const Build& build)
    {
        GW::SkillbarMgr::SkillTemplate made{};
        made.primary = static_cast<GW::Constants::Profession>(build.primary);
        made.secondary = static_cast<GW::Constants::Profession>(build.secondary);
        for (const auto id : BuildRules::Trainable(build.primary, build.secondary)) {
            if (build.ranks[id] && made.attributes_count < std::size(made.attribute_ids)) {
                made.attribute_ids[made.attributes_count] = static_cast<GW::Constants::Attribute>(id);
                made.attribute_values[made.attributes_count] = build.ranks[id];
                made.attributes_count++;
            }
        }
        for (size_t i = 0; i < BuildRules::SLOTS; i++) {
            made.skills[i] = static_cast<GW::Constants::SkillID>(build.skills[i]);
        }
        return made;
    }

    Build BuildOf(const GW::SkillbarMgr::SkillTemplate& held)
    {
        Build build;
        build.primary = static_cast<uint32_t>(held.primary);
        build.secondary = static_cast<uint32_t>(held.secondary);
        for (uint32_t i = 0; i < held.attributes_count && i < std::size(held.attribute_ids); i++) {
            const auto id = static_cast<uint32_t>(held.attribute_ids[i]);
            if (id < BuildRules::ATTRIBUTES) {
                build.ranks[id] = static_cast<uint8_t>(std::min<uint32_t>(held.attribute_values[i], BuildRules::HIGHEST));
            }
        }
        for (size_t i = 0; i < BuildRules::SLOTS; i++) {
            build.skills[i] = static_cast<uint32_t>(held.skills[i]);
        }
        return build;
    }

    // ---- the skills there are ----

    BuildRules::Skill SkillOf(const uint32_t id)
    {
        BuildRules::Skill skill;
        skill.id = id;
        if (const auto data = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(id))) {
            skill.profession = static_cast<uint32_t>(data->profession);
            skill.attribute = static_cast<uint32_t>(data->attribute);
            skill.elite = data->IsElite();
            skill.pve_only = data->IsPvE();
        }
        skill.repeatable = id == static_cast<uint32_t>(GW::Constants::SkillID::Signet_of_Capture);
        return skill;
    }

    const std::vector<BuildRules::Skill>& Catalogue()
    {
        static std::vector<BuildRules::Skill> list;
        if (list.empty()) {
            const auto count = GW::SkillbarMgr::GetSkillCount();
            for (uint32_t id = 1; id < count; id++) {
                const auto data = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(id));
                if (data && data->IsPlayable() && !data->IsPvP() && data->name && data->icon_file_id) {
                    list.push_back(SkillOf(id));
                }
            }
        }
        return list;
    }

    // Whether this one may use it: your own character has learnt it; a hero has what the account has unlocked
    bool Has(const bool hero, const BuildRules::Skill& skill)
    {
        const auto id = static_cast<GW::Constants::SkillID>(skill.id);
        return hero ? !skill.pve_only && GW::SkillbarMgr::GetIsSkillUnlocked(id) : GW::SkillbarMgr::GetIsSkillLearnt(id);
    }

    const std::string& NameOf(const uint32_t id) { return GameData::SkillName(static_cast<GW::Constants::SkillID>(id))->string(); }

    // ---- saved builds: the game's own template files ----

    struct Saved {
        std::string name;
        Build build;
    };

    std::mutex shared_mutex; // what the game's thread hands over to the window
    std::vector<Saved> saved;
    std::optional<Build> pasted;
    std::string copied;
    std::string said;

    std::filesystem::path TemplatesFolder()
    {
        wchar_t documents[MAX_PATH] = {};
        if (!GW::MemoryMgr::GetPersonalDir(std::size(documents), documents) || !*documents) {
            return {};
        }
        return std::filesystem::path(documents) / L"GUILD WARS" / L"Templates" / L"Skills";
    }

    // game thread
    void ReadSaved()
    {
        std::vector<Saved> found;
        std::error_code failed;
        const auto folder = TemplatesFolder();
        if (!folder.empty()) {
            for (auto at = std::filesystem::recursive_directory_iterator(folder, failed); !failed && at != std::filesystem::recursive_directory_iterator() && found.size() < 1000; at.increment(failed)) {
                if (!at->is_regular_file(failed) || at->path().extension() != L".txt") {
                    continue;
                }
                std::ifstream file(at->path(), std::ios::binary);
                std::string code;
                file >> code;
                GW::SkillbarMgr::SkillTemplate held{};
                if (code.empty() || code.size() > 128 || !GW::SkillbarMgr::DecodeSkillTemplate(held, code.c_str())) {
                    continue;
                }
                found.push_back({Text::Utf8(at->path().stem().wstring().c_str()), BuildOf(held)});
            }
        }
        std::ranges::sort(found, {}, [](const Saved& entry) { return ItemSearch::Lower(entry.name); });
        Log::Log("build window: %zu saved builds read", found.size());
        std::scoped_lock lock(shared_mutex);
        saved = std::move(found);
    }

    // game thread. Never writes over a file that is there: a number is added to the name instead.
    void WriteSaved(std::wstring name, const Build& build)
    {
        std::erase_if(name, [](const wchar_t c) { return c < 32 || wcschr(L"\\/:*?\"<>|", c); });
        while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) {
            name.pop_back();
        }
        if (name.empty()) {
            name = L"Build";
        }
        char code[128] = {};
        const auto held = TemplateOf(build);
        const auto folder = TemplatesFolder();
        std::string outcome = "The build could not be saved.";
        if (!folder.empty() && GW::SkillbarMgr::EncodeSkillTemplate(held, code, sizeof(code))) {
            std::error_code failed;
            std::filesystem::create_directories(folder, failed);
            auto path = folder / (name + L".txt");
            for (int number = 2; std::filesystem::exists(path, failed) && number < 100; number++) {
                path = folder / (name + L" " + std::to_wstring(number) + L".txt");
            }
            if (!std::filesystem::exists(path, failed)) {
                std::ofstream file(path, std::ios::binary);
                file << code;
                if (file) {
                    outcome = "Saved as " + Text::Utf8(path.stem().wstring().c_str()) + ".";
                }
            }
        }
        {
            std::scoped_lock lock(shared_mutex);
            said = outcome;
        }
        ReadSaved();
    }

    // ---- what the window holds ----

    uint32_t member_agent = 0; // whose build is shown; 0 for your own
    int chosen_slot = -1;
    char skill_query[64] = "";
    char build_query[64] = "";
    bool all_professions = false;
    enum class Filter { All, Attribute, Elite, Missing };
    Filter filter = Filter::All;
    uint32_t filter_attribute = 0;
    std::map<uint32_t, Build> first_seen; // each one's build as the page found it, for Revert

    struct Wanted {
        uint32_t agent = 0;
        Build build;
        ULONGLONG since = 0;
    };
    std::optional<Wanted> wanted; // asked of the game and not yet seen there

    std::string message;
    ULONGLONG message_until = 0;

    void Say(const std::string& words)
    {
        message = words;
        message_until = GetTickCount64() + 5000;
    }

    void Apply(const uint32_t agent_id, const Build& build)
    {
        wanted = Wanted{agent_id, build, GetTickCount64()};
        GW::GameThread::Enqueue([agent_id, build] {
            auto made = TemplateOf(build);
            const bool taken = GW::SkillbarMgr::LoadSkillTemplate(agent_id, made);
            Log::Log("build window: agent %u given a build: %s", agent_id, taken ? "asked" : "refused");
        });
    }

    void Close()
    {
        open.store(false);
    }

    // ---- drawing ----

    using HeroFrame::Place;

    void Write(const Place& place, const float x, const float y, const float size, const ImU32 colour, const std::string& words)
    {
        const auto font = Fonts::Quest();
        const auto pixels = size / 1.15f * place.k * Fonts::HudScale();
        const auto at = place.At(x, y);
        place.draw_list->AddText(font, pixels, {at.x + 1.f, at.y + 2.f}, IM_COL32(0, 0, 0, 220), words.c_str());
        place.draw_list->AddText(font, pixels, at, colour, words.c_str());
    }

    float WidthOf(const Place& place, const float size, const std::string& words)
    {
        return Fonts::Quest()->CalcTextSizeA(size / 1.15f * place.k * Fonts::HudScale(), FLT_MAX, 0.f, words.c_str()).x / place.k;
    }

    void Fill(const Place& place, const float x0, const float y0, const float x1, const float y1, const ImU32 colour) { place.draw_list->AddRectFilled(place.At(x0, y0), place.At(x1, y1), colour); }

    void Rim(const Place& place, const float x0, const float y0, const float x1, const float y1, const ImU32 colour, const float thick = 1.f)
    {
        place.draw_list->AddRect(place.At(x0, y0), place.At(x1, y1), colour, 0.f, 0, std::max(1.f, std::round(thick * place.k)));
    }

    // A place for the mouse: ImGui's own button, unseen
    bool Hit(const Place& place, const char* id, const float x0, const float y0, const float x1, const float y1)
    {
        const auto min = place.At(x0, y0);
        const auto max = place.At(x1, y1);
        ImGui::SetCursorScreenPos(min);
        return ImGui::InvisibleButton(id, {std::max(1.f, max.x - min.x), std::max(1.f, max.y - min.y)});
    }

    bool Button(const Place& place, const char* id, const float x, const float y, const float width, const float height, const char* label, const bool lit = false, const bool enabled = true)
    {
        const bool clicked = Hit(place, id, x, y, x + width, y + height) && enabled;
        const bool hovered = enabled && ImGui::IsItemHovered();
        Fill(place, x, y, x + width, y + height, lit ? IM_COL32(62, 52, 34, 255) : hovered ? IM_COL32(44, 37, 26, 250) : IM_COL32(10, 9, 8, 232));
        Rim(place, x, y, x + width, y + height, lit || hovered ? IM_COL32(150, 128, 82, 255) : IM_COL32(96, 86, 66, 255));
        const auto wide = WidthOf(place, 14.f, label);
        Write(place, x + (width - wide) / 2.f, y + (height - 14.f) / 2.f - 1.f, 14.f, !enabled ? IM_COL32(110, 106, 98, 255) : lit ? GOLD : WHITE, label);
        return clicked;
    }

    void TextBox(const Place& place, const char* id, const char* hint, char* buffer, const size_t size, const float x, const float y, const float width)
    {
        const auto min = place.At(x, y);
        ImGui::SetCursorScreenPos(min);
        ImGui::SetNextItemWidth(width * place.k);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7.f * place.k, std::max(0.f, (26.f * place.k - ImGui::GetFontSize()) / 2.f)});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::InputTextWithHint(id, hint, buffer, size);
        ImGui::PopStyleVar(2);
    }

    void Picture(const Place& place, const uint32_t skill_id, const float x, const float y, const float size, const ImU32 tint = IM_COL32_WHITE)
    {
        Fill(place, x, y, x + size, y + size, IM_COL32(8, 7, 8, 255));
        if (const auto icon = skill_id ? GameData::SkillIcon(static_cast<GW::Constants::SkillID>(skill_id)) : nullptr; icon && *icon) {
            place.draw_list->AddImage(*icon, place.At(x, y), place.At(x + size, y + size), {0.f, 0.f}, {1.f, 1.f}, tint);
        }
    }

    // The skill's own tooltip, with the rank it would be used at
    void Describe(const Reading& reading, const BuildRules::Skill& skill, const bool hero, const bool had)
    {
        const bool ranked = !skill.pve_only && skill.attribute < BuildRules::ATTRIBUTES;
        const int rank = ranked ? reading.levels[skill.attribute] : -1;
        std::string note;
        if (!had) {
            note = hero ? "Not unlocked on your account." : "Not learnt.";
            if (skill.elite) {
                for (const auto& boss : WorldMapConstants::elite_boss_locations) {
                    if (static_cast<uint32_t>(boss.skill_id) == skill.id) {
                        note += std::format(" Capture it from {} ({}).", boss.boss_name, GameData::MapName(boss.map_id)->string());
                        break;
                    }
                }
            }
        }
        SkillTooltip::Show(static_cast<GW::Constants::SkillID>(skill.id), rank, 0.f, note.empty() ? nullptr : note.c_str());
    }

    bool Matches(const ItemSearch::Query& query, const BuildRules::Skill& skill)
    {
        if (query.empty()) {
            return true;
        }
        ItemSearch::Text text;
        text.words = ItemSearch::Lower(NameOf(skill.id) + '\n' + SkillTooltip::DescriptionOf(static_cast<GW::Constants::SkillID>(skill.id)));
        text.tags = ItemSearch::Lower(std::format("{} {} {}", AttributeName(skill.attribute), skill.profession ? ProfessionName(skill.profession) : "", skill.elite ? "elite" : ""));
        return ItemSearch::Matches(query, text);
    }

    // ---- the parts of the page ----

    struct Page {
        Place place;
        uint32_t agent = 0;
        bool hero = false;
        bool editable = false;
        Reading reading;
    };

    void PlaceSkill(const Page& page, const size_t slot, const BuildRules::Skill& skill)
    {
        if (!page.editable) {
            Say("Skills can only be changed in a town or outpost.");
            return;
        }
        auto build = page.reading.build;
        if (!BuildRules::Place(build, slot, skill, SkillOf)) {
            Say("A bar can hold three PvE-only skills.");
            return;
        }
        Apply(page.agent, build);
    }

    void DrawSavedBuilds(Page& page)
    {
        const auto& place = page.place;
        Fill(place, 152.f, 100.f, 376.f, 772.f, IM_COL32(8, 7, 7, 90));
        Write(place, 162.f, 106.f, 18.f, WHITE, "Your builds");

        const auto primary = page.reading.build.primary;
        const auto label = all_professions ? std::string("All professions") : std::string(ProfessionName(primary)) + " builds";
        if (Button(place, "##whose", 160.f, 132.f, 208.f, 26.f, label.c_str())) {
            all_professions = !all_professions;
        }
        TextBox(place, "##build_search", "Search...", build_query, sizeof(build_query), 160.f, 164.f, 208.f);

        std::vector<Saved> list;
        {
            std::scoped_lock lock(shared_mutex);
            list = saved;
        }
        const auto needle = ItemSearch::Lower(build_query);
        const auto from = place.At(156.f, 196.f);
        const auto to = place.At(372.f, 692.f);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##builds", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            // places inside the list are counted from its top, which moves as it is scrolled
            inner.origin = {start.x - (156.f - HeroFrame::LEFT) * place.k, start.y - (196.f - HeroFrame::TOP) * place.k};
            float y = 196.f;
            int number = 0;
            for (const auto& entry : list) {
                if ((!all_professions && entry.build.primary != primary) || (!needle.empty() && ItemSearch::Lower(entry.name).find(needle) == std::string::npos)) {
                    continue;
                }
                const bool same = entry.build == page.reading.build;
                ImGui::PushID(number++);
                const bool clicked = Hit(inner, "##saved", 160.f, y, 358.f, y + 42.f);
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                Fill(inner, 160.f, y, 358.f, y + 42.f, same ? IM_COL32(88, 72, 40, 180) : hovered ? IM_COL32(52, 42, 28, 210) : IM_COL32(16, 12, 10, 195));
                // its picture: the elite, or else the first skill
                uint32_t shown = 0;
                for (const auto id : entry.build.skills) {
                    if (id && (!shown || SkillOf(id).elite)) {
                        shown = id;
                    }
                }
                Picture(inner, shown, 165.f, y + 5.f, 32.f);
                const auto dim = entry.build.primary != primary;
                inner.draw_list->PushClipRect(inner.At(204.f, y), inner.At(356.f, y + 42.f), true);
                Write(inner, 204.f, y + 4.f, 15.f, same ? GOLD : dim ? MUTED : CREAM, entry.name);
                Write(inner, 204.f, y + 23.f, 12.f, MUTED, std::format("{} / {}", SHORT_PROFESSIONS[std::min(entry.build.primary, 10u)], SHORT_PROFESSIONS[std::min(entry.build.secondary, 10u)]));
                inner.draw_list->PopClipRect();
                if (hovered) {
                    std::string names;
                    for (const auto id : entry.build.skills) {
                        names += (names.empty() ? "" : "\n") + (id ? NameOf(id) : std::string("-"));
                    }
                    GwTooltip::Begin();
                    ImGui::TextUnformatted(entry.name.c_str());
                    ImGui::TextDisabled("%s", names.c_str());
                    GwTooltip::End();
                }
                if (clicked) {
                    if (entry.build.primary != primary) {
                        Say(std::format("That build is a {}'s.", ProfessionName(entry.build.primary)));
                    }
                    else if (!page.editable) {
                        Say("Builds can only be loaded in a town or outpost.");
                    }
                    else {
                        Apply(page.agent, entry.build);
                    }
                }
                y += 46.f;
            }
            if (!number) {
                Write(inner, 166.f, y + 6.f, 13.f, MUTED, list.empty() ? "No saved builds yet." : "None match.");
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (y - 196.f) * place.k});
        }
        ImGui::EndChild();

        static char name[64] = "";
        if (Button(place, "##save", 160.f, 700.f, 208.f, 30.f, "Save this bar as a build", true)) {
            name[0] = 0;
            ImGui::OpenPopup("##save_build");
        }
        if (Button(place, "##paste", 160.f, 736.f, 100.f, 28.f, "Paste code", false, page.editable)) {
            std::string code = ImGui::GetClipboardText() ? ImGui::GetClipboardText() : "";
            // as pasted from chat: [name;code]
            if (const auto cut = code.find(';'); cut != std::string::npos) {
                code.erase(0, cut + 1);
            }
            std::erase_if(code, [](const char c) { return !std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '/'; });
            if (code.empty() || code.size() > 100) {
                Say("There is no build code on the clipboard.");
            }
            else {
                GW::GameThread::Enqueue([code] {
                    GW::SkillbarMgr::SkillTemplate held{};
                    const bool good = GW::SkillbarMgr::DecodeSkillTemplate(held, code.c_str());
                    std::scoped_lock lock(shared_mutex);
                    if (good) {
                        pasted = BuildOf(held);
                    }
                    else {
                        said = "There is no build code on the clipboard.";
                    }
                });
            }
        }
        if (Button(place, "##copy", 268.f, 736.f, 100.f, 28.f, "Copy code")) {
            GW::GameThread::Enqueue([build = page.reading.build] {
                char code[128] = {};
                const bool good = GW::SkillbarMgr::EncodeSkillTemplate(TemplateOf(build), code, sizeof(code));
                std::scoped_lock lock(shared_mutex);
                if (good) {
                    copied = code;
                }
                else {
                    said = "The code could not be made.";
                }
            });
        }
        if (ImGui::BeginPopup("##save_build")) {
            ImGui::TextUnformatted("Name of the build");
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            const bool entered = ImGui::InputText("##name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (ImGui::Button("Save") || entered) {
                const auto length = MultiByteToWideChar(CP_UTF8, 0, name, -1, nullptr, 0);
                std::wstring wide(length > 0 ? length - 1 : 0, L'\0');
                if (!wide.empty()) {
                    MultiByteToWideChar(CP_UTF8, 0, name, -1, wide.data(), length);
                }
                GW::GameThread::Enqueue([wide, build = page.reading.build] { WriteSaved(wide, build); });
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void DrawMembers(const Page& page, const std::vector<Party::Member>& members)
    {
        const auto& place = page.place;
        for (size_t i = 0; i < members.size(); i++) {
            const float x = 386.f + 54.f * static_cast<float>(i);
            ImGui::PushID(static_cast<int>(i));
            const bool clicked = Hit(place, "##member", x, 102.f, x + 50.f, 160.f);
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool chosen = members[i].agent_id == page.agent;
            Fill(place, x, 102.f, x + 50.f, 160.f, IM_COL32(16, 13, 11, 235));
            if (const auto portrait = Party::PortraitOf(members[i]); portrait && *portrait) {
                const auto min = place.At(x + 1.f, 103.f);
                const auto max = place.At(x + 49.f, 159.f);
                place.draw_list->AddImage(*portrait, min, max, {0.f, 0.f}, GwUi::UvCrop(*portrait, {max.x - min.x, max.y - min.y}), chosen || hovered ? IM_COL32_WHITE : IM_COL32(150, 150, 150, 255));
            }
            Rim(place, x, 102.f, x + 50.f, 160.f, chosen ? GOLD : IM_COL32(58, 50, 36, 255), chosen ? 2.f : 1.f);
            if (hovered) {
                GwTooltip::Begin();
                const auto hero = members[i].hero_id != GW::Constants::HeroID::NoHero;
                const auto words = hero ? Party::HeroName(members[i].hero_id, GW::PartyMgr::GetHeroInfo(members[i].hero_id)) : std::string("You");
                ImGui::TextUnformatted(words.c_str());
                GwTooltip::End();
            }
            if (clicked) {
                member_agent = members[i].agent_id;
                chosen_slot = -1;
                filter = Filter::All;
            }
        }
    }

    void DrawHeadAndBar(Page& page, const std::string& who)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        Fill(place, 384.f, 168.f, 1085.f, 204.f, IM_COL32(6, 7, 8, 195));
        Write(place, 396.f, 176.f, 18.f, WHITE, who);
        const auto professions = std::string(ProfessionName(build.primary)) + "  /";
        Write(place, 850.f - WidthOf(place, 15.f, professions), 178.f, 15.f, CREAM, professions);
        if (Button(place, "##secondary", 858.f, 173.f, 142.f, 26.f, ProfessionName(build.secondary), false, page.editable)) {
            ImGui::OpenPopup("##secondaries");
        }
        if (ImGui::BeginPopup("##secondaries")) {
            for (uint32_t profession = 1; profession <= 10; profession++) {
                if (profession != build.primary && (page.reading.unlocked & (1u << profession)) && ImGui::Selectable(ProfessionName(profession), profession == build.secondary)) {
                    auto changed = build;
                    BuildRules::SetSecondary(changed, profession, SkillOf);
                    Apply(page.agent, changed);
                    filter = Filter::All;
                }
            }
            ImGui::EndPopup();
        }
        const auto before = first_seen.find(page.agent);
        const bool changed = before != first_seen.end() && !(before->second == build);
        if (Button(place, "##revert", 1008.f, 173.f, 70.f, 26.f, "Revert", false, page.editable && changed)) {
            Apply(page.agent, before->second);
        }

        for (size_t i = 0; i < BuildRules::SLOTS; i++) {
            const float x = 396.f + 70.f * static_cast<float>(i) + (i >= 4 ? 12.f : 0.f);
            const auto id = build.skills[i];
            ImGui::PushID(static_cast<int>(i));
            const bool clicked = Hit(place, "##slot", x, 214.f, x + 62.f, 276.f);
            const bool hovered = ImGui::IsItemHovered();
            const bool cleared = ImGui::IsItemClicked(ImGuiMouseButton_Right);
            if (id && page.editable && ImGui::BeginDragDropSource()) {
                const int from = static_cast<int>(i);
                ImGui::SetDragDropPayload("GWC_SLOT", &from, sizeof(from));
                ImGui::TextUnformatted(NameOf(id).c_str());
                ImGui::EndDragDropSource();
            }
            if (page.editable && ImGui::BeginDragDropTarget()) {
                if (const auto held = ImGui::AcceptDragDropPayload("GWC_SLOT")) {
                    auto swapped = build;
                    BuildRules::Swap(swapped, i, static_cast<size_t>(*static_cast<const int*>(held->Data)));
                    Apply(page.agent, swapped);
                }
                else if (const auto dragged = ImGui::AcceptDragDropPayload("GWC_SKILL")) {
                    PlaceSkill(page, i, SkillOf(*static_cast<const uint32_t*>(dragged->Data)));
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::PopID();
            const auto skill = id ? SkillOf(id) : BuildRules::Skill{};
            Picture(place, id, x, 214.f, 62.f);
            Rim(place, x, 214.f, x + 62.f, 276.f, skill.elite ? IM_COL32(190, 156, 82, 255) : IM_COL32(20, 17, 12, 255), skill.elite ? 2.f : 1.f);
            if (chosen_slot == static_cast<int>(i)) {
                Rim(place, x - 3.f, 211.f, x + 65.f, 279.f, IM_COL32(255, 222, 120, 255), 2.f);
            }
            else if (hovered) {
                Rim(place, x - 1.f, 213.f, x + 63.f, 277.f, IM_COL32(236, 208, 140, 170));
            }
            const auto number = std::to_string(i + 1);
            Write(place, x + 31.f - WidthOf(place, 12.f, number) / 2.f, 280.f, 12.f, MUTED, number);
            if (hovered && id && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                Describe(page.reading, skill, page.hero, true);
            }
            if (clicked) {
                chosen_slot = chosen_slot == static_cast<int>(i) ? -1 : static_cast<int>(i);
            }
            if (cleared && id) {
                if (!page.editable) {
                    Say("Skills can only be changed in a town or outpost.");
                }
                else {
                    auto removed = build;
                    BuildRules::Remove(removed, i);
                    Apply(page.agent, removed);
                }
            }
        }
    }

    void DrawAttributes(Page& page)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        Fill(place, 384.f, 298.f, 612.f, 750.f, WELL);
        Write(place, 396.f, 304.f, 17.f, WHITE, "Attributes");
        const auto unused = std::format("{} unused", std::max(0, page.reading.budget - BuildRules::Spent(build)));
        Write(place, 600.f - WidthOf(place, 13.f, unused), 308.f, 13.f, MUTED, unused);

        const auto list = BuildRules::Trainable(build.primary, build.secondary);
        const float step = std::min(48.f, 406.f / static_cast<float>(std::max<size_t>(1, list.size())));
        float y = 334.f;
        for (const auto id : list) {
            const auto rank = build.ranks[id];
            const auto level = std::max(rank, page.reading.levels[id]);
            Write(place, 396.f, y + 4.f, 14.f, CREAM, AttributeName(id));
            Fill(place, 396.f, y + 26.f, 516.f, y + 32.f, IM_COL32(0, 0, 0, 205));
            if (rank) {
                Fill(place, 396.f, y + 26.f, 396.f + 120.f * static_cast<float>(rank) / static_cast<float>(BuildRules::HIGHEST), y + 32.f, IM_COL32(47, 115, 151, 255));
            }
            ImGui::PushID(static_cast<int>(id));
            auto lowered = build;
            auto raised = build;
            const bool can_lower = page.editable && BuildRules::Lower(lowered, id);
            const bool can_raise = page.editable && BuildRules::Raise(raised, id, page.reading.budget);
            if (Button(place, "##less", 526.f, y + 9.f, 20.f, 22.f, "-", false, can_lower)) {
                Apply(page.agent, lowered);
            }
            // the rank it works at, green where runes and the like add to what was bought
            const auto figure = std::to_string(level);
            Write(place, 565.f - WidthOf(place, 16.f, figure) / 2.f, y + 11.f, 16.f, level > rank ? GREEN : WHITE, figure);
            if (Button(place, "##more", 584.f, y + 9.f, 20.f, 22.f, "+", false, can_raise)) {
                Apply(page.agent, raised);
            }
            ImGui::PopID();
            y += step;
        }
    }

    void DrawLibrary(Page& page)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        Fill(place, 622.f, 298.f, 1085.f, 750.f, WELL);
        TextBox(place, "##skill_search", "Search skills: name, \"knock down\", interrupt...", skill_query, sizeof(skill_query), 632.f, 306.f, 443.f);

        float x = 632.f;
        float y = 338.f;
        const auto chip = [&](const char* id, const std::string& label, const bool lit) {
            const float width = WidthOf(place, 14.f, label) + 18.f;
            if (x + width > 1078.f) {
                x = 632.f;
                y += 30.f;
            }
            const bool clicked = Button(place, id, x, y, width, 26.f, label.c_str(), lit);
            x += width + 5.f;
            return clicked;
        };
        if (chip("##all", "All", filter == Filter::All)) {
            filter = Filter::All;
        }
        for (const auto id : BuildRules::Trainable(build.primary, build.secondary)) {
            // the first word is enough on a chip
            const std::string name = AttributeName(id);
            ImGui::PushID(static_cast<int>(id));
            if (chip("##attribute", name.substr(0, name.find(' ')), filter == Filter::Attribute && filter_attribute == id)) {
                filter = Filter::Attribute;
                filter_attribute = id;
            }
            ImGui::PopID();
        }
        if (chip("##elite", "Elite", filter == Filter::Elite)) {
            filter = Filter::Elite;
        }
        if (chip("##missing", "Missing", filter == Filter::Missing)) {
            filter = Filter::Missing;
        }

        // the groups: each attribute of the two professions, what of theirs has none, and what belongs to no profession
        struct Group {
            std::string title;
            uint32_t profession;
            uint32_t attribute;
            std::vector<const BuildRules::Skill*> skills;
        };
        std::vector<Group> groups;
        for (const auto profession : {build.primary, build.secondary}) {
            if (!profession) {
                continue;
            }
            for (const auto id : BuildRules::AttributesOf(profession)) {
                groups.push_back({AttributeName(id), profession, id, {}});
            }
            groups.push_back({std::format("{}: no attribute", ProfessionName(profession)), profession, BuildRules::NO_ATTRIBUTE, {}});
        }
        groups.push_back({"Any profession", 0, BuildRules::NO_ATTRIBUTE, {}});

        const auto query = ItemSearch::Parse(skill_query);
        const bool missing = filter == Filter::Missing;
        for (const auto& skill : Catalogue()) {
            if (skill.profession && skill.profession != build.primary && skill.profession != build.secondary) {
                continue;
            }
            if (Has(page.hero, skill) == missing || (missing && page.hero && skill.pve_only)) {
                continue;
            }
            if ((filter == Filter::Attribute && skill.attribute != filter_attribute) || (filter == Filter::Elite && !skill.elite) || !Matches(query, skill)) {
                continue;
            }
            // its attribute's group, or else its profession's group for what has none, or else the last
            auto into = std::ranges::find_if(groups, [&skill](const Group& group) { return group.profession == skill.profession && group.attribute == skill.attribute; });
            if (into == groups.end()) {
                into = std::ranges::find_if(groups, [&skill](const Group& group) { return group.profession == skill.profession && group.attribute == BuildRules::NO_ATTRIBUTE; });
            }
            (into == groups.end() ? groups.back() : *into).skills.push_back(&skill);
        }

        const float top = y + 36.f;
        const auto from = place.At(630.f, top);
        const auto to = place.At(1082.f, 746.f);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##library", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            // another look or another search starts at the top
            static std::string last;
            if (const auto now = std::format("{} {} {} {}", page.agent, static_cast<int>(filter), filter_attribute, skill_query); now != last) {
                last = now;
                ImGui::SetScrollY(0.f);
            }
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            inner.origin = {start.x - (630.f - HeroFrame::LEFT) * place.k, start.y - (top - HeroFrame::TOP) * place.k};
            const float view_top = from.y - 60.f * place.k;
            const float view_bottom = to.y + 60.f * place.k;
            float row = top;
            size_t total = 0;
            for (const auto& group : groups) {
                if (group.skills.empty()) {
                    continue;
                }
                Write(inner, 633.f, row + 2.f, 14.f, GOLD, std::format("{} ({})", group.title, group.skills.size()));
                inner.draw_list->AddLine(inner.At(633.f, row + 22.f), inner.At(1064.f, row + 22.f), IM_COL32(110, 96, 62, 255));
                row += 28.f;
                for (size_t i = 0; i < group.skills.size(); i++) {
                    const auto& skill = *group.skills[i];
                    const float sx = 634.f + 48.f * static_cast<float>(i % 9);
                    const float sy = row + 48.f * static_cast<float>(i / 9);
                    // only what can be seen is drawn and takes the mouse
                    const auto screen = inner.At(sx, sy).y;
                    if (screen < view_top || screen > view_bottom) {
                        continue;
                    }
                    ImGui::PushID(static_cast<int>(skill.id));
                    const bool clicked = Hit(inner, "##skill", sx, sy, sx + 43.f, sy + 43.f);
                    const bool hovered = ImGui::IsItemHovered();
                    if (!missing && page.editable && ImGui::BeginDragDropSource()) {
                        ImGui::SetDragDropPayload("GWC_SKILL", &skill.id, sizeof(skill.id));
                        ImGui::TextUnformatted(NameOf(skill.id).c_str());
                        ImGui::EndDragDropSource();
                    }
                    ImGui::PopID();
                    const bool on_bar = std::ranges::find(build.skills, skill.id) != build.skills.end();
                    Picture(inner, skill.id, sx, sy, 43.f, missing ? IM_COL32(110, 110, 110, 255) : IM_COL32_WHITE);
                    Rim(inner, sx, sy, sx + 43.f, sy + 43.f, skill.elite ? IM_COL32(190, 156, 82, 255) : IM_COL32(20, 17, 12, 255), skill.elite ? 2.f : 1.f);
                    if (on_bar) {
                        Rim(inner, sx - 2.f, sy - 2.f, sx + 45.f, sy + 45.f, IM_COL32(255, 222, 120, 255), 2.f);
                    }
                    else if (hovered) {
                        Rim(inner, sx - 1.f, sy - 1.f, sx + 44.f, sy + 44.f, IM_COL32(236, 208, 140, 190));
                    }
                    if (hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                        Describe(page.reading, skill, page.hero, !missing);
                    }
                    if (clicked && !missing) {
                        // into the chosen place, or else the one it is in, or else the first empty one
                        int slot = chosen_slot;
                        for (size_t at = 0; slot < 0 && at < BuildRules::SLOTS; at++) {
                            if (!build.skills[at] && !on_bar) {
                                slot = static_cast<int>(at);
                            }
                        }
                        if (slot < 0) {
                            Say(on_bar ? "It is on the bar already." : "Pick a place on the bar first.");
                        }
                        else {
                            PlaceSkill(page, static_cast<size_t>(slot), skill);
                        }
                    }
                }
                row += 48.f * static_cast<float>((group.skills.size() + 8) / 9) + 8.f;
                total += group.skills.size();
            }
            if (!total) {
                Write(inner, 634.f, row + 8.f, 14.f, MUTED, missing ? "Nothing is missing here." : "No skill matches.");
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (row - top) * place.k});
        }
        ImGui::EndChild();
    }

    void DrawWindow()
    {
        const auto members = Party::Members();
        if (members.empty()) {
            return;
        }
        if (fresh.exchange(false)) {
            chosen_slot = -1;
            wanted.reset();
            first_seen.clear();
        }
        const auto display = ImGui::GetIO().DisplaySize;
        const float k = std::clamp(display.y / 1440.f * options.size, 0.5f, 2.2f);
        const ImVec2 size{HeroFrame::WIDE * k, HeroFrame::TALL * k};
        ImVec2 origin{std::round((display.x - size.x) / 2.f), std::round((display.y - size.y) / 2.f)};
        if (options.x >= 0.f && options.y >= 0.f) {
            origin = {std::round(std::clamp(options.x * display.x, 0.f, std::max(0.f, display.x - size.x * 0.5f))), std::round(std::clamp(options.y * display.y, 0.f, std::max(0.f, display.y - 80.f)))};
        }

        Page page;
        page.place = {nullptr, origin, k};
        const auto from = page.place.At(56.f, 4.f);
        const auto to = page.place.At(HeroFrame::LEFT + HeroFrame::WIDE + 40.f, HeroFrame::TOP + HeroFrame::TALL + 20.f);
        ImGui::SetNextWindowPos(from);
        ImGui::SetNextWindowSize({to.x - from.x, to.y - from.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, std::max(6.f, 10.f * k));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(12, 11, 10, 235));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(80, 70, 52, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 120));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(112, 102, 70, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, WHITE);
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::Begin("##build_window", nullptr, flags)) {
            page.place.draw_list = ImGui::GetWindowDrawList();
            const auto& place = page.place;
            const auto self = GW::Agents::GetControlledCharacterId();
            const auto chosen = std::ranges::find(members, member_agent, &Party::Member::agent_id);
            const auto& member = chosen == members.end() ? members.front() : *chosen;
            page.agent = member.agent_id;
            page.hero = page.agent != self;
            page.editable = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;

            const auto mouse = ImGui::GetMousePos();
            const auto over = [&mouse](const ImVec2& a, const ImVec2& b) { return mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y; };
            ImVec2 close_min, close_max;
            HeroFrame::CloseBox(place, close_min, close_max);
            const bool close_hover = over(close_min, close_max) && ImGui::IsWindowHovered();
            HeroFrame::Paint(place, "Build", "[K]", close_hover);
            if (close_hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                Close();
            }

            // the title bar is dragged to move the window
            Hit(place, "##grip", 260.f, 56.f, HeroFrame::LEFT + HeroFrame::WIDE - 50.f, 94.f);
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.f)) {
                const auto moved = ImGui::GetIO().MouseDelta;
                options.x = (origin.x + moved.x) / display.x;
                options.y = (origin.y + moved.y) / display.y;
            }

            // the rail
            int hovered = -1;
            for (int i = 0; i < HeroFrame::RailCount; i++) {
                ImVec2 a, b;
                HeroFrame::RailBox(place, i, a, b);
                if (over(a, b) && ImGui::IsWindowHovered()) {
                    hovered = i;
                }
            }
            HeroFrame::DrawRail(place, HeroFrame::Build, hovered);
            if (hovered >= 0) {
                GwTooltip::Begin();
                ImGui::TextUnformatted(HeroFrame::RailName(hovered));
                GwTooltip::End();
                if (hovered != HeroFrame::Build && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    constexpr GW::UI::ControlAction actions[HeroFrame::RailCount] = {GW::UI::ControlAction_ToggleInventoryWindow, GW::UI::ControlAction_ToggleAllBags, GW::UI::ControlAction_None,
                                                                                     GW::UI::ControlAction_OpenHero,              GW::UI::ControlAction_OpenQuestLog,  GW::UI::ControlAction_OpenOptions,
                                                                                     GW::UI::ControlAction_OpenGuild,             GW::UI::ControlAction_OpenWorldMap};
                    if (hovered == HeroFrame::Equipment) {
                        Close();
                    }
                    GW::GameThread::Enqueue([action = actions[hovered]] { GW::UI::Keypress(action); });
                }
            }

            {
                std::scoped_lock lock(shared_mutex);
                if (!said.empty()) {
                    Say(said);
                    said.clear();
                }
                if (!copied.empty()) {
                    ImGui::SetClipboardText(copied.c_str());
                    copied.clear();
                    Say("Build code copied.");
                }
            }

            DrawMembers(page, members);
            if (Read(page.agent, page.reading)) {
                if (first_seen.find(page.agent) == first_seen.end()) {
                    first_seen[page.agent] = page.reading.build;
                }
                // what was asked for is shown until the game has it, so that one click after another builds on the last
                if (wanted && wanted->agent == page.agent) {
                    if (page.reading.build == wanted->build) {
                        wanted.reset();
                    }
                    else if (GetTickCount64() - wanted->since > 2000) {
                        wanted.reset();
                        Say("The game did not take all of that.");
                    }
                    else {
                        page.reading.build = wanted->build;
                    }
                }
                {
                    std::optional<Build> incoming;
                    {
                        std::scoped_lock lock(shared_mutex);
                        incoming.swap(pasted);
                    }
                    if (incoming) {
                        if (incoming->primary != page.reading.build.primary) {
                            Say(std::format("That build is a {}'s.", ProfessionName(incoming->primary)));
                        }
                        else if (page.editable) {
                            Apply(page.agent, *incoming);
                        }
                    }
                }
                const auto who = page.hero ? Party::HeroName(member.hero_id, GW::PartyMgr::GetHeroInfo(member.hero_id)) : std::string("Your build");
                DrawSavedBuilds(page);
                DrawHeadAndBar(page, who);
                DrawAttributes(page);
                DrawLibrary(page);
                if (GetTickCount64() < message_until) {
                    Write(place, 388.f, 757.f, 14.f, GOLD, message);
                }
                else if (!page.editable) {
                    Write(place, 388.f, 757.f, 13.f, MUTED, "Changes apply in towns and outposts. Here the page only shows what you have.");
                }
                else {
                    Write(place, 388.f, 757.f, 13.f, MUTED, "Click a skill to put it in the chosen place, or drag it. Right-click a place to empty it.");
                }
            }
            else {
                Write(place, 400.f, 200.f, 15.f, MUTED, "Waiting for the game...");
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(3);
    }
} // namespace

void BuildWindow::Init()
{
    Settings::Register("Build Window", &options);
    CompanionWindow::RegisterPage("Build Window", ICON_FA_BOOK, "Skills, attributes and builds, in the Hero window", [this] { DrawPage(); }, 17.5f);
}

bool BuildWindow::Enabled() const { return options.replace; }

void BuildWindow::Open(const ImVec2 at)
{
    const auto display = ImGui::GetIO().DisplaySize;
    if (display.x > 0.f && display.y > 0.f && options.x < 0.f) {
        options.x = at.x / display.x;
        options.y = at.y / display.y;
    }
    fresh.store(true);
    open.store(true);
    GW::GameThread::Enqueue([] { ReadSaved(); });
}

void BuildWindow::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        open.store(false);
        return;
    }
    if (!options.replace) {
        return;
    }
    // our Equipment page coming up takes this one's place
    static bool inventory_was_open = false;
    const auto inventory_window = GW::UI::GetWindowPosition(GW::UI::WindowID_Inventory);
    const bool inventory_open = inventory_window && inventory_window->visible();
    if (inventory_open && !inventory_was_open) {
        open.store(false);
    }
    inventory_was_open = inventory_open;
    // The game's own window coming up is its key (or the menu) being used: it is put away again, and ours shown or hidden
    static bool was_open = false;
    static int frames = 0;
    const auto position = GW::UI::GetWindowPosition(GW::UI::WindowID_SkillsAndAttributes);
    const bool game_open = position && position->visible();
    if (game_open && !was_open) {
        const bool closing = open.load();
        Log::Log("build window: the game's skills window came up: %s ours", closing ? "closing" : "showing");
        GW::UI::SetWindowVisible(GW::UI::WindowID_SkillsAndAttributes, false);
        if (closing) {
            open.store(false);
        }
        else {
            fresh.store(true);
            open.store(true);
            ReadSaved();
            if (inventory_open) {
                GW::UI::Keypress(GW::UI::ControlAction_ToggleInventoryWindow);
            }
        }
        frames = 0;
    }
    else if (game_open && ++frames == 30) {
        Log::Log("build window: the game's skills window stayed up: pressing its key");
        GW::UI::Keypress(GW::UI::ControlAction_OpenSkillsAndAttributes);
    }
    was_open = game_open;
}

void BuildWindow::Draw(IDirect3DDevice9*)
{
    if (!open.load() || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    DrawWindow();
}

bool BuildWindow::WndProc(const UINT message_id, const WPARAM wparam, LPARAM)
{
    if (message_id == WM_KEYDOWN && wparam == VK_ESCAPE && open.load() && !ImGui::GetIO().WantTextInput) {
        Close();
        return true;
    }
    return false;
}

void BuildWindow::DrawPage()
{
    using namespace GwUi;
    BeginCard("Build page", ICON_FA_BOOK);
    Toggle("Replace the game's Skills and Attributes window (K)", &options.replace,
           "Your saved builds, the bar, attributes and every skill of your two professions, for you and your heroes. Changes apply in towns and outposts. Turn off to get the game's window back.");
    SliderFloat("Size", &options.size, 0.6f, 1.6f, "%.2f");
    if (Button("Put it back in the middle")) {
        options.x = options.y = -1.f;
    }
    EndCard();
}
