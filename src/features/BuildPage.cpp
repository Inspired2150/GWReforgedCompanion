#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include "../core/BuildRules.h"
#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GwTooltip.h"
#include "../core/ItemSearch.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/SkillTooltip.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../core/Worker.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "BuildPage.h"
#include "InventoryWindow.h"
#include "HeroWidgets.h"
#include "WorldMapConstants.h"

#include <fstream>
#include <shellapi.h>

namespace {
    using BuildRules::Build;
    using HeroFrame::Place;
    using namespace HeroWidgets;

    BuildPage::Options options;
    std::atomic<bool> fresh = true; // the page has just come up: what was held for the last look is forgotten

    constexpr ImU32 GREEN = IM_COL32(120, 225, 90, 255);

    constexpr const char* PROFESSIONS[11] = {"None", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};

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

    // ---- the art: Guild Wars 2's Build page and the attribute banners ----

    IDirect3DTexture9* Art(const std::string& name)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[name];
        if (!entry) {
            // a name with a folder is a path of its own (the attribute art), else one of the page's pieces
            entry = Textures::FromAsset(name.find('/') == std::string::npos ? "gw2/buildpage/" + name : name);
        }
        return entry ? *entry : nullptr;
    }

    // ---- what the game holds ----

    constexpr uint32_t ANY_PROFESSION = 0x7FE; // bits 1 to 10, the ten professions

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
        // a hero may take any secondary from the start: what the game lists as unlocked for one is not what it may take
        if (agent_id != GW::Agents::GetControlledCharacterId()) {
            reading.unlocked = ANY_PROFESSION;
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
        const bool sane = points.increment_points && points.increment_points <= 200 && points.decrement_points <= points.increment_points;
        reading.budget = sane ? static_cast<int>(points.increment_points) : std::max(200, BuildRules::Spent(build));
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

    // Where an elite can be captured, if the Companion's list of bosses has it
    std::string CapturedFrom(const uint32_t skill_id)
    {
        for (const auto& boss : WorldMapConstants::elite_boss_locations) {
            if (static_cast<uint32_t>(boss.skill_id) == skill_id) {
                return std::format("{} ({})", boss.boss_name, GameData::MapName(boss.map_id)->string());
            }
        }
        return {};
    }

    // ---- saved builds: the game's own template files ----

    struct Saved {
        std::string name;
        Build build;
        std::filesystem::file_time_type written;
        std::filesystem::path path;
    };

    std::mutex shared_mutex; // what the game's thread hands over to the page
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
                std::error_code unknown;
                found.push_back({Text::Utf8(at->path().stem().wstring().c_str()), BuildOf(held), at->last_write_time(unknown), at->path()});
            }
        }
        std::ranges::sort(found, {}, [](const Saved& entry) { return ItemSearch::Lower(entry.name); });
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

    // A saved build's file goes to the Recycle Bin, not away for good; where there is none for it, Windows asks first
    void DeleteSaved(const std::filesystem::path& path, const std::string& name)
    {
        Worker::Enqueue([path, name] {
            auto from = path.wstring();
            from.push_back(L'\0'); // the list of files ends with a second null
            const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            SHFILEOPSTRUCTW operation{};
            operation.wFunc = FO_DELETE;
            operation.pFrom = from.c_str();
            operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_WANTNUKEWARNING;
            const bool gone = SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
            if (SUCCEEDED(com)) {
                CoUninitialize();
            }
            Log::Log("build page: a saved build put in the Recycle Bin: %s", gone ? "done" : "failed");
            {
                std::scoped_lock lock(shared_mutex);
                said = gone ? "Deleted " + name + ": it is in the Recycle Bin." : "The build could not be deleted.";
            }
            GW::GameThread::Enqueue([] { ReadSaved(); });
        });
    }

    // ---- what the page holds ----

    std::filesystem::path doomed; // the saved build a right-click is about
    std::string doomed_name;

    int chosen_slot = -1;
    char skill_query[64] = "";
    char build_query[64] = "";
    bool all_professions = false;
    bool newest_first = false;
    enum class Filter { All, Attribute, Elite, Missing, Ranks };
    Filter filter = Filter::All;
    uint32_t filter_attribute = 0;
    std::map<uint32_t, Build> first_seen; // each one's build as the page found it, for Revert
    uint32_t shown_agent = 0;

    struct Wanted {
        uint32_t agent = 0;
        Build build;
        ULONGLONG since = 0;
    };
    std::optional<Wanted> wanted; // asked of the game and not yet seen there

    // what a loaded build held that this one cannot use, to be told
    struct Lack {
        uint32_t skill = 0;
        std::string why;
    };
    std::vector<Lack> lacking;
    std::string lacking_note;
    bool tell_lacking = false;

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
            // Loading a template changes the secondary only when the build uses something of it, which a bare change of
            // profession does not: that has to be asked for by itself, first.
            if (Reading now; build.secondary && Read(agent_id, now) && now.build.secondary != build.secondary) {
                // (the library does it by opening the game's skills window for a moment with the skills key, which is otherwise ours)
                bool changed = false;
                InventoryWindow::WithGameKeys([&] { changed = GW::SkillbarMgr::ChangeSecondProfession(agent_id, static_cast<GW::Constants::Profession>(build.secondary)); });
                Log::Log("build page: agent %u secondary %u to %u: %s", agent_id, now.build.secondary, build.secondary, changed ? "asked" : "refused");
            }
            auto made = TemplateOf(build);
            const bool taken = GW::SkillbarMgr::LoadSkillTemplate(agent_id, made);
            Log::Log("build page: agent %u given a build: %s", agent_id, taken ? "asked" : "refused");
        });
    }

    // ---- drawing ----

    void Image(const Place& place, const std::string& name, const float x0, const float y0, const float x1, const float y1, const ImU32 tint = IM_COL32_WHITE, const ImVec2 uv0 = {0.f, 0.f}, const ImVec2 uv1 = {1.f, 1.f})
    {
        if (const auto picture = Art(name)) {
            place.draw_list->AddImage(picture, place.At(x0, y0), place.At(x1, y1), uv0, uv1, tint);
        }
    }

    // An attribute's banner across a box, cropped to its shape, darkened from `dark_from` rightwards so that words read on it
    void Banner(const Place& place, const uint32_t attribute, const float x0, const float y0, const float x1, const float y1, const float dark_from, const int brightness = 255, const float focus_y = 0.5f)
    {
        const float wide = (x1 - x0) / std::max(1.f, y1 - y0);
        constexpr float PICTURE = 448.f / 120.f;
        const float height = std::min(1.f, PICTURE / wide);
        const float top = std::clamp(focus_y - height * 0.5f, 0.f, 1.f - height);
        const ImVec2 uv0{0.f, top};
        const ImVec2 uv1{std::min(1.f, wide / PICTURE), top + height};
        Image(place, BuildRules::ArtOf("banner", attribute), x0, y0, x1, y1, IM_COL32(brightness, brightness, brightness, 255), uv0, uv1);
        constexpr ImU32 clear = IM_COL32(0, 0, 0, 0);
        constexpr ImU32 dark = IM_COL32(0, 0, 0, 170);
        const float mid = std::min(x1, dark_from + (x1 - dark_from) * 0.25f);
        place.draw_list->AddRectFilledMultiColor(place.At(dark_from, y0), place.At(mid, y1), clear, dark, dark, clear);
        place.draw_list->AddRectFilled(place.At(mid, y0), place.At(x1, y1), dark);
    }

    // A drop-down as Guild Wars 2's: black, with a small white triangle
    bool Drop(const Place& place, const char* id, const float x, const float y, const float width, const std::string& label, const bool enabled = true)
    {
        const bool clicked = Hit(place, id, x, y, x + width, y + 24.f) && enabled;
        const bool hovered = enabled && ImGui::IsItemHovered();
        Fill(place, x, y, x + width, y + 24.f, IM_COL32(8, 6, 5, 245));
        Rim(place, x, y, x + width, y + 24.f, hovered ? IM_COL32(170, 152, 118, 255) : IM_COL32(48, 40, 28, 255));
        Write(place, x + 7.f, y + 4.f, TextSizes::buildFilter, enabled ? WHITE : MUTED, label);
        Image(place, "drop.png", x + width - 24.f, y + 2.f, x + width - 4.f, y + 22.f, enabled ? IM_COL32_WHITE : IM_COL32(120, 120, 120, 255));
        return clicked;
    }

    // One of the art's buttons: drawn as it is, brighter under the mouse
    bool ArtButton(const Place& place, const char* id, const float x, const float y, const float size, const std::string& art, const std::string& art_hover, const std::string& tip, const bool enabled = true)
    {
        const bool clicked = Hit(place, id, x, y, x + size, y + size) && enabled;
        const bool hovered = ImGui::IsItemHovered();
        Image(place, hovered && enabled ? art_hover : art, x, y, x + size, y + size);
        if (hovered) {
            Tip(tip);
        }
        return clicked;
    }

    void TextBox(const Place& place, const char* id, const char* hint, char* buffer, const size_t size, const float x, const float y, const float width)
    {
        const auto min = place.At(x, y);
        ImGui::SetCursorScreenPos(min);
        ImGui::SetNextItemWidth(width * place.k);
        ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::buildSearch / ImGui::GetStyle().FontScaleMain);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7.f * place.k, std::max(0.f, (24.f * place.k - ImGui::GetFontSize()) / 2.f)});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::InputTextWithHint(id, hint, buffer, size);
        ImGui::PopFont();
        ImGui::PopStyleVar(2);
    }

    void Picture(const Place& place, const uint32_t skill_id, const float x, const float y, const float size, const ImU32 tint = IM_COL32_WHITE)
    {
        Fill(place, x, y, x + size, y + size, IM_COL32(8, 7, 8, 255));
        if (const auto icon = skill_id ? GameData::SkillIcon(static_cast<GW::Constants::SkillID>(skill_id)) : nullptr; icon && *icon) {
            place.draw_list->AddImage(*icon, place.At(x, y), place.At(x + size, y + size), {0.f, 0.f}, {1.f, 1.f}, tint);
        }
    }

    // The skill being dragged, under the cursor and over everything else; its name only while its picture is not there
    void DragImage(const uint32_t skill_id, const float k)
    {
        const auto mouse = ImGui::GetMousePos();
        const auto draw_list = ImGui::GetForegroundDrawList();
        const float half = std::round(24.f * k);
        const ImVec2 min{mouse.x - half, mouse.y - half};
        const ImVec2 max{mouse.x + half, mouse.y + half};
        if (const auto icon = GameData::SkillIcon(static_cast<GW::Constants::SkillID>(skill_id)); icon && *icon) {
            draw_list->AddImage(*icon, min, max, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 230));
            draw_list->AddRect(min, max, IM_COL32(0, 0, 0, 255));
        }
        else {
            draw_list->AddText(mouse, WHITE, NameOf(skill_id).c_str());
        }
    }

    void ProfessionMark(const Place& place, const uint32_t profession, const float x, const float y, const float size)
    {
        if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(profession)); icon && *icon) {
            place.draw_list->AddImage(*icon, place.At(x, y), place.At(x + size, y + size));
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
            if (const auto from = skill.elite ? CapturedFrom(skill.id) : std::string(); !from.empty()) {
                note += " Capture it from " + from + ".";
            }
        }
        SkillTooltip::Show(static_cast<GW::Constants::SkillID>(skill.id), rank, 0.f, note.empty() ? nullptr : note.c_str());
    }

    // The game's own description of an attribute, decoded once
    std::string AttributeText(const uint32_t attribute)
    {
        static std::map<uint32_t, std::unique_ptr<EncString>> texts;
        const auto info = GW::SkillbarMgr::GetAttributeConstantData(static_cast<GW::Constants::Attribute>(attribute));
        if (!info || !info->desc_id) {
            return {};
        }
        auto& text = texts[attribute];
        if (!text) {
            text = std::make_unique<EncString>(info->desc_id);
        }
        return text->string();
    }

    void DescribeAttribute(const uint32_t attribute, const int rank, const int level)
    {
        GwTooltip::Begin();
        const auto k = ImGui::GetFontSize() / 16.f;
        ImGui::TextColored({0.96f, 0.84f, 0.55f, 1.f}, "%s", AttributeName(attribute));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 340.f * k);
        if (const auto text = AttributeText(attribute); !text.empty()) {
            ImGui::TextUnformatted(text.c_str());
        }
        ImGui::Spacing();
        ImGui::TextColored({0.47f, 0.88f, 0.35f, 1.f}, "Rank %d", level);
        if (level > rank) {
            ImGui::SameLine();
            ImGui::TextDisabled("(%d bought with points, %d from runes and gear)", rank, level - rank);
        }
        if (rank < BuildRules::HIGHEST) {
            ImGui::TextDisabled("Next rank costs %d points.", BuildRules::CostOf(static_cast<uint8_t>(rank + 1)) - BuildRules::CostOf(static_cast<uint8_t>(rank)));
        }
        if (rank) {
            ImGui::TextDisabled("Lowering it gives back %d.", BuildRules::CostOf(static_cast<uint8_t>(rank)) - BuildRules::CostOf(static_cast<uint8_t>(rank - 1)));
        }
        ImGui::Spacing();
        ImGui::TextUnformatted(filter == Filter::Attribute && filter_attribute == attribute ? "Click to show all skills." : "Click to show this attribute's skills.");
        ImGui::PopTextWrapPos();
        GwTooltip::End();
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

    // ---- loading a whole build ----

    // What of a build this one can use. Skills it has not got are left out and listed; a title-track skill held in the
    // other faction's version is taken in the one it has.
    void Load(const uint32_t agent_id, const bool hero, const Reading& reading, Build build)
    {
        lacking.clear();
        lacking_note.clear();
        for (auto& held : build.skills) {
            if (!held) {
                continue;
            }
            const auto skill = SkillOf(held);
            if (Has(hero, skill)) {
                continue;
            }
            if (skill.pve_only && !hero) {
                const auto& name = NameOf(held);
                const auto twin = std::ranges::find_if(Catalogue(), [&](const BuildRules::Skill& other) { return other.pve_only && other.id != skill.id && !name.empty() && NameOf(other.id) == name && Has(hero, other); });
                if (twin != Catalogue().end()) {
                    held = twin->id;
                    continue;
                }
            }
            std::string why = hero ? (skill.pve_only ? "Heroes cannot use it" : "Not unlocked on your account") : "Not learnt";
            if (const auto from = skill.elite ? CapturedFrom(held) : std::string(); !from.empty()) {
                why += ": capture it from " + from;
            }
            lacking.push_back({held, why});
            held = 0;
        }
        if (build.secondary && build.secondary != reading.build.secondary && !(reading.unlocked & (1u << build.secondary))) {
            lacking_note = std::format("{} is not unlocked as a secondary profession.", ProfessionName(build.secondary));
        }
        tell_lacking = !lacking.empty() || !lacking_note.empty();
        Apply(agent_id, build);
    }

    // ---- the parts of the page ----

    struct Page {
        Place place;
        uint32_t agent = 0;
        bool hero = false;
        bool editable = false;
        std::string who;
        Reading reading;
    };

    constexpr float LIST_LEFT = 156.f;
    constexpr float LIST_RIGHT = 414.f;
    constexpr float BODY_LEFT = 425.f;
    constexpr float BODY_RIGHT = 1085.f;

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

    void LoadHere(const Page& page, const Build& build)
    {
        if (build.primary != page.reading.build.primary) {
            Say(std::format("That build is a {}'s.", ProfessionName(build.primary)));
        }
        else if (!page.editable) {
            Say("Builds can only be loaded in a town or outpost.");
        }
        else {
            Load(page.agent, page.hero, page.reading, build);
        }
    }

    char save_name[64] = "";

    void SavePopup(const Page& page)
    {
        if (!ImGui::BeginPopup("##save_build")) {
            return;
        }
        ImGui::TextUnformatted("Name of the build");
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        const bool entered = ImGui::InputText("##name", save_name, sizeof(save_name), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Save") || entered) {
            const auto length = MultiByteToWideChar(CP_UTF8, 0, save_name, -1, nullptr, 0);
            std::wstring wide(length > 0 ? length - 1 : 0, L'\0');
            if (!wide.empty()) {
                MultiByteToWideChar(CP_UTF8, 0, save_name, -1, wide.data(), length);
            }
            GW::GameThread::Enqueue([wide, build = page.reading.build] { WriteSaved(wide, build); });
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // What a right-click on a saved build brings up, and the question before it is done
    void DeleteMenu(const Place& place, const bool open_menu)
    {
        if (open_menu) {
            ImGui::OpenPopup("##saved_menu");
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.f * place.k, 8.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(16, 14, 13, 252));
        bool ask = false;
        if (ImGui::BeginPopup("##saved_menu")) {
            ImGui::PushFont(Fonts::Quest(), ImGui::GetFontSize() * TextSizes::buildSearch / ImGui::GetStyle().FontScaleMain);
            ask = ImGui::Selectable("Delete", false, ImGuiSelectableFlags_None, {110.f * place.k, 0.f});
            ImGui::PopFont();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        if (ask) {
            ImGui::OpenPopup("##delete_build");
        }
        ImGui::SetNextWindowPos(place.At((BODY_LEFT + BODY_RIGHT) / 2.f, 430.f), ImGuiCond_Appearing, {0.5f, 0.5f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18.f * place.k, 14.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10.f * place.k, 8.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(16, 14, 13, 252));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 90));
        if (ImGui::BeginPopupModal("##delete_build", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::PushFont(Fonts::Quest(), ImGui::GetFontSize() * TextSizes::buildSearch / ImGui::GetStyle().FontScaleMain);
            ImGui::TextUnformatted(("Delete \"" + doomed_name + "\"?").c_str());
            ImGui::TextDisabled("Its template file goes to the Recycle Bin.");
            if (ImGui::Button("Delete", {110.f * place.k, 0.f})) {
                DeleteSaved(doomed, doomed_name);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Keep it", {110.f * place.k, 0.f})) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopFont();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
    }

    // While a list is open over the page the mouse passes through it. A child window does not take that from the window
    // it is in, so each is told.
    bool page_covered = false;
    ImGuiWindowFlags ListFlags() { return ImGuiWindowFlags_NoBackground | (page_covered ? ImGuiWindowFlags_NoMouseInputs : 0); }

    void DrawSavedBuilds(Page& page, const std::vector<Saved>& list)
    {
        const auto& place = page.place;
        const auto primary = page.reading.build.primary;

        Write(place, LIST_LEFT + 2.f, 106.f, TextSizes::buildFilter, WHITE, "Show:");
        Write(place, LIST_LEFT + 134.f, 106.f, TextSizes::buildFilter, WHITE, "Sort by:");
        if (Drop(place, "##show", LIST_LEFT, 126.f, 124.f, all_professions ? std::string("All") : std::string(ProfessionName(primary)))) {
            all_professions = !all_professions;
        }
        if (Drop(place, "##sort", LIST_LEFT + 132.f, 126.f, LIST_RIGHT - LIST_LEFT - 132.f, newest_first ? "Newest" : "Name")) {
            newest_first = !newest_first;
        }
        TextBox(place, "##build_search", "Search...", build_query, sizeof(build_query), LIST_LEFT, 156.f, LIST_RIGHT - LIST_LEFT);

        const auto needle = ItemSearch::Lower(build_query);
        std::vector<const Saved*> shown;
        for (const auto& entry : list) {
            if ((all_professions || entry.build.primary == primary) && (needle.empty() || ItemSearch::Lower(entry.name).find(needle) != std::string::npos)) {
                shown.push_back(&entry);
            }
        }
        if (newest_first) {
            std::ranges::stable_sort(shown, [](const Saved* a, const Saved* b) { return a->written > b->written; });
        }

        constexpr float TOP = 188.f;
        constexpr float BOTTOM = 726.f;
        constexpr float STEP = 41.f;
        const auto from = place.At(LIST_LEFT, TOP);
        const auto to = place.At(LIST_RIGHT, BOTTOM);
        bool open_menu = false;
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##builds", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ListFlags())) {
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            // places inside the list are counted from its top, which moves as it is scrolled
            inner.origin = {start.x - (LIST_LEFT - HeroFrame::LEFT) * place.k, start.y - (TOP - HeroFrame::TOP) * place.k};
            const float right = LIST_RIGHT - 12.f;
            float y = TOP;
            int number = 0;
            for (const auto* entry : shown) {
                const bool same = entry->build == page.reading.build;
                ImGui::PushID(number++);
                const bool clicked = Hit(inner, "##saved", LIST_LEFT, y, right, y + STEP - 3.f);
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    doomed = entry->path;
                    doomed_name = entry->name;
                    open_menu = true;
                }
                ImGui::PopID();
                Fill(inner, LIST_LEFT, y, right, y + STEP - 3.f, same ? IM_COL32(108, 88, 46, 190) : hovered ? IM_COL32(58, 46, 30, 215) : IM_COL32(16, 11, 8, 200));
                inner.draw_list->AddLine(inner.At(LIST_LEFT, y), inner.At(right, y), IM_COL32(0, 0, 0, 160));
                ProfessionMark(inner, entry->build.primary, LIST_LEFT + 8.f, y + 8.f, 22.f);
                inner.draw_list->PushClipRect(inner.At(LIST_LEFT + 36.f, y), inner.At(right - 4.f, y + STEP), true);
                Write(inner, LIST_LEFT + 37.f, y + 10.f, TextSizes::buildList, same ? GOLD : entry->build.primary != primary ? MUTED : CREAM, entry->name);
                inner.draw_list->PopClipRect();
                if (hovered) {
                    GwTooltip::Begin();
                    ImGui::TextUnformatted(entry->name.c_str());
                    ImGui::TextDisabled("%s / %s", ProfessionName(entry->build.primary), ProfessionName(entry->build.secondary));
                    // its bar, in small
                    const auto draw_list = ImGui::GetWindowDrawList();
                    const auto corner = ImGui::GetCursorScreenPos();
                    const float side = 30.f * place.k;
                    for (size_t i = 0; i < BuildRules::SLOTS; i++) {
                        const ImVec2 a{corner.x + (side + 1.f) * static_cast<float>(i), corner.y};
                        draw_list->AddRectFilled(a, {a.x + side, a.y + side}, IM_COL32(8, 7, 8, 255));
                        if (const auto id = entry->build.skills[i]) {
                            if (const auto icon = GameData::SkillIcon(static_cast<GW::Constants::SkillID>(id)); icon && *icon) {
                                draw_list->AddImage(*icon, a, {a.x + side, a.y + side});
                            }
                        }
                    }
                    ImGui::Dummy({(side + 1.f) * static_cast<float>(BuildRules::SLOTS), side});
                    ImGui::TextDisabled("Right-click to delete.");
                    GwTooltip::End();
                }
                if (clicked) {
                    LoadHere(page, entry->build);
                }
                y += STEP;
            }
            if (shown.empty()) {
                const std::string words = list.empty() ? "No saved builds yet" : "None match";
                Write(inner, (LIST_LEFT + right - WidthOf(inner, TextSizes::buildFilter, words)) / 2.f, y + 10.f, TextSizes::buildFilter, MUTED, words);
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (STEP * static_cast<float>(shown.size())) * place.k});
        }
        ImGui::EndChild();
        DeleteMenu(place, open_menu);

        if (Button(place, "##paste", LIST_LEFT, 736.f, 126.f, 28.f, "Paste code", false, page.editable)) {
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
        if (Button(place, "##copy", LIST_RIGHT - 126.f, 736.f, 126.f, 28.f, "Copy code")) {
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
    }

    // The name bar: the quill (save), what the build is called, the two professions, and revert
    void DrawHead(Page& page, const std::vector<Saved>& list)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        Plate(place, BODY_LEFT, 144.f, BODY_RIGHT, 180.f, 190);
        if (ArtButton(place, "##quill", BODY_LEFT + 4.f, 146.f, 32.f, "quill.png", "quill_hover.png", "Save this as a build")) {
            save_name[0] = 0;
            ImGui::OpenPopup("##save_build");
        }
        SavePopup(page);
        const auto match = std::ranges::find_if(list, [&build](const Saved& entry) { return entry.build == build; });
        Write(place, BODY_LEFT + 44.f, 153.f, TextSizes::buildTitle, WHITE, match != list.end() ? match->name : page.who);

        const auto before = first_seen.find(page.agent);
        const bool changed = before != first_seen.end() && !(before->second == build);
        const float revert_x = BODY_RIGHT - 34.f;
        Fill(place, revert_x, 147.f, revert_x + 30.f, 177.f, changed ? IM_COL32(112, 28, 20, 255) : IM_COL32(20, 18, 18, 255));
        Rim(place, revert_x, 147.f, revert_x + 30.f, 177.f, IM_COL32(0, 0, 0, 255));
        if (ArtButton(place, "##revert", revert_x, 147.f, 30.f, changed ? "revert.png" : "revert_off.png", "revert_hover.png", changed ? "Back to what it was when you opened the page" : "Nothing to undo", page.editable && changed)) {
            Apply(page.agent, before->second);
        }

        constexpr float SECOND = 140.f;
        const float drop_x = revert_x - 8.f - SECOND;
        const auto professions = std::string(ProfessionName(build.primary)) + "  /";
        ProfessionMark(place, build.primary, drop_x - 18.f - WidthOf(place, TextSizes::buildList, professions) - 26.f, 151.f, 22.f);
        Write(place, drop_x - 10.f - WidthOf(place, TextSizes::buildList, professions), 154.f, TextSizes::buildList, CREAM, professions);
        if (Drop(place, "##secondary", drop_x, 150.f, SECOND, ProfessionName(build.secondary), page.editable)) {
            ImGui::OpenPopup("##secondaries");
        }
        if (ImGui::BeginPopup("##secondaries")) {
            for (uint32_t profession = 1; profession <= 10; profession++) {
                if (profession != build.primary && (page.reading.unlocked & (1u << profession)) && ImGui::Selectable(ProfessionName(profession), profession == build.secondary)) {
                    auto other = build;
                    BuildRules::SetSecondary(other, profession, SkillOf);
                    Apply(page.agent, other);
                    filter = Filter::All;
                }
            }
            ImGui::EndPopup();
        }
    }

    // The bar as Guild Wars 2 shows it: the places butted together on a dark plate, in two fours
    void DrawBar(Page& page)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        constexpr float SIDE = 64.f;
        constexpr float TOP = 204.f;
        const float first = (BODY_LEFT + BODY_RIGHT - (SIDE * 8.f + 6.f * 1.f + 18.f)) / 2.f;
        const auto left_of = [first](const size_t i) { return first + (SIDE + 1.f) * static_cast<float>(i) + (i >= 4 ? 18.f : 0.f); };
        Plate(place, BODY_LEFT, 183.f, BODY_RIGHT, 278.f, 120);
        for (size_t group = 0; group < 2; group++) {
            Fill(place, left_of(group * 4) - 3.f, TOP - 3.f, left_of(group * 4 + 3) + SIDE + 3.f, TOP + SIDE + 3.f, IM_COL32(0, 0, 0, 230));
        }
        for (size_t i = 0; i < BuildRules::SLOTS; i++) {
            const float x = left_of(i);
            const auto id = build.skills[i];
            ImGui::PushID(static_cast<int>(i));
            const bool clicked = Hit(place, "##slot", x, TOP, x + SIDE, TOP + SIDE);
            const bool hovered = ImGui::IsItemHovered();
            const bool cleared = ImGui::IsItemClicked(ImGuiMouseButton_Right);
            if (id && page.editable && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                const int from = static_cast<int>(i);
                ImGui::SetDragDropPayload("GWC_SLOT", &from, sizeof(from));
                DragImage(id, place.k);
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
            Picture(place, id, x, TOP, SIDE);
            if (skill.elite) {
                Rim(place, x, TOP, x + SIDE, TOP + SIDE, IM_COL32(206, 172, 96, 255), 3.f);
            }
            if (chosen_slot == static_cast<int>(i)) {
                Rim(place, x, TOP, x + SIDE, TOP + SIDE, IM_COL32(255, 236, 170, 255), 2.f);
                // Guild Wars 2's small pale triangle over a place
                place.draw_list->AddTriangleFilled(place.At(x + SIDE / 2.f - 8.f, TOP - 5.f), place.At(x + SIDE / 2.f + 8.f, TOP - 5.f), place.At(x + SIDE / 2.f, TOP - 17.f), IM_COL32(232, 204, 152, 255));
            }
            else if (hovered) {
                Rim(place, x, TOP, x + SIDE, TOP + SIDE, IM_COL32(236, 208, 140, 180), 2.f);
            }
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

    // Vertical focal points in 120-unit banner coordinates, indexed by attribute.
    constexpr float focus_y_by_attribute[] = {
        33, 45, 84, 46, // Mesmer
        44, 21, 26, 40, // Necromancer
        36, 52, 45, 36, 57, // Elementalist
        55, 30, 18, 44, // Monk
        43, 43, 57, 53, 34, // Warrior
        37, 49, 83, 58, // Ranger
        60, 60, 60, // unused IDs 26-28
        87, 36, 38, 58, // daggers, venom, shadow, communion
        82, 36, 53, 65, // water, lightning, eye, urn
        34, 42, 47, 39, // Paragon
        94, 32, 74, 42, // Dervish
    };
    static_assert(std::size(focus_y_by_attribute) == BuildRules::ATTRIBUTES);

    // Retain the ordering used for a click until the pointer leaves the rank controls.
    struct RankEdit {
        decltype(Build::ranks) ranks;
        ImVec2 min, max;
    };
    std::optional<RankEdit> rank_edit;

    void DrawAttribute(const Page& page, const Place& place, const uint32_t id, const float X, const float y, const float END, const float tall, const bool trainable)
    {
        Banner(place, id, X, y, END, y + tall, END - 386.f, 255, focus_y_by_attribute[id] / 120.f);
        if (!trainable) {
            // Secondary professions can supply skills from their primary attribute, but cannot buy ranks in it.
            Write(place, END - 268.f, y + tall / 2.f - 10.f, TextSizes::buildAttribute, WHITE, AttributeName(id));
            return;
        }
        const auto& build = page.reading.build;
        const auto rank = build.ranks[id];
        const auto level = std::max(rank, page.reading.levels[id]);
        ImGui::PushID(static_cast<int>(id));
        if (Hit(place, "##about", X, y, END - 80.f, y + tall)) {
            filter = filter == Filter::Attribute && filter_attribute == id ? Filter::All : Filter::Attribute;
            filter_attribute = id;
        }
        const bool hovered = ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left);
        const bool selected = filter == Filter::Attribute && filter_attribute == id;
        Rim(place, X, y, END, y + tall, selected ? GOLD : hovered ? CREAM : IM_COL32(0, 0, 0, 220));
        const float middle = y + tall / 2.f;
        Write(place, END - 268.f, middle - 20.f, TextSizes::buildAttribute, WHITE, AttributeName(id));
        for (int mark = 0; mark < BuildRules::HIGHEST; mark++) {
            const float mx = END - 263.f + 13.f * static_cast<float>(mark);
            const float my = middle + 11.f;
            place.draw_list->AddQuadFilled(place.At(mx, my - 5.f), place.At(mx + 3.6f, my), place.At(mx, my + 5.f), place.At(mx - 3.6f, my), mark < rank ? IM_COL32(232, 240, 196, 255) : IM_COL32(0, 0, 0, 190));
        }
        if (hovered) {
            DescribeAttribute(id, rank, level);
        }
        auto lowered = build;
        auto raised = build;
        const bool can_lower = page.editable && BuildRules::Lower(lowered, id);
        const bool can_raise = page.editable && BuildRules::Raise(raised, id, page.reading.budget);
        const bool less = Button(place, "##less", END - 75.f, middle - 11.f, 20.f, 22.f, "-", false, can_lower);
        // the rank it works at, green where runes and the like add to what was bought
        const auto figure = std::to_string(level);
        Write(place, END - 39.f - WidthOf(place, TextSizes::buildRank, figure) / 2.f, middle - 10.f, TextSizes::buildRank, level > rank ? GREEN : WHITE, figure);
        const bool more = Button(place, "##more", END - 23.f, middle - 11.f, 20.f, 22.f, "+", false, can_raise);
        if (less || more) {
            if (!rank_edit) {
                rank_edit = RankEdit{build.ranks, place.At(END - 80.f, middle - 14.f), place.At(END, middle + 14.f)};
            }
            Apply(page.agent, less ? lowered : raised);
        }
        ImGui::PopID();
    }

    void DrawLibrary(Page& page)
    {
        const auto& place = page.place;
        const auto& build = page.reading.build;
        Plate(place, BODY_LEFT, 281.f, BODY_RIGHT, 748.f);
        const auto trainable = BuildRules::Trainable(build.primary, build.secondary);
        if (filter == Filter::Attribute && std::ranges::find(trainable, filter_attribute) == trainable.end()) {
            filter = Filter::All;
        }
        TextBox(place, "##skill_search", "Search skills: name, interrupt, elite...", skill_query, sizeof(skill_query), BODY_LEFT + 6.f, 287.f, 250.f);
        if (ImGui::IsItemEdited() && filter == Filter::Ranks) {
            filter = Filter::All;
        }
        float x = BODY_LEFT + 262.f;
        const auto chip = [&](const char* label, const Filter mode) {
            const float width = WidthOf(place, TextSizes::heroButton, label) + 16.f;
            if (Button(place, label, x, 287.f, width, 24.f, label, filter == mode)) {
                filter = mode;
            }
            x += width + 4.f;
        };
        chip("All", Filter::All);
        chip("Elite", Filter::Elite);
        chip("Missing", Filter::Missing);
        chip("Ranks only", Filter::Ranks);
        const auto unused = std::format("{} unused points", std::max(0, page.reading.budget - BuildRules::Spent(build)));
        Write(place, BODY_RIGHT - 10.f - WidthOf(place, TextSizes::buildFilter, unused), 292.f, TextSizes::buildFilter, CREAM, unused);
        const bool ranks_only = filter == Filter::Ranks;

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
            if (ranks_only) {
                break;
            }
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

        constexpr float BOTTOM = 745.f;
        constexpr float CELL = 43.f;
        constexpr float STRIDE = 48.f;
        const float left = BODY_LEFT + 4.f;
        const float right = BODY_RIGHT - 3.f;
        const int across = static_cast<int>((right - left - 16.f) / STRIDE);
        constexpr float top = 316.f;
        const auto from = place.At(left, top);
        const auto to = place.At(right, BOTTOM);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##library", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ListFlags())) {
            // another look or another search starts at the top
            static std::string last;
            if (const auto now = std::format("{} {} {} {} {} {}", page.agent, build.primary, build.secondary, static_cast<int>(filter), filter_attribute, skill_query); now != last) {
                last = now;
                rank_edit.reset();
                ImGui::SetScrollY(0.f);
            }
            if (rank_edit && (!ImGui::IsMouseHoveringRect(rank_edit->min, rank_edit->max) || ImGui::GetIO().MouseWheel != 0.f)) {
                rank_edit.reset();
            }
            const auto& ranks = rank_edit ? rank_edit->ranks : build.ranks;
            // Rank costs increase monotonically. Equal allocations retain profession order.
            const auto allocation = [&ranks](const Group& group) -> int {
                return group.attribute < ranks.size() ? ranks[group.attribute] : -1;
            };
            std::ranges::stable_sort(groups, std::greater{}, allocation);
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            inner.origin = {start.x - (left - HeroFrame::LEFT) * place.k, start.y - (top - HeroFrame::TOP) * place.k};
            const float view_top = from.y - 60.f * place.k;
            const float view_bottom = to.y + 60.f * place.k;
            float row = top;
            for (const auto& group : groups) {
                const bool can_train = std::ranges::find(trainable, group.attribute) != trainable.end();
                // A character can spend points even before learning a skill from this line.
                if (group.skills.empty() && !(can_train && (ranks_only || (filter == Filter::All && query.empty())))) {
                    continue;
                }
                const float head = right - 12.f;
                if (group.attribute < BuildRules::ATTRIBUTES) {
                    const float height = ranks_only ? 42.f : 104.f;
                    DrawAttribute(page, inner, group.attribute, left + 2.f, row, head, height, can_train);
                    row += height + 5.f;
                }
                else {
                    Fill(inner, left + 2.f, row, head, row + 30.f, IM_COL32(44, 40, 34, 235));
                    Write(inner, left + 12.f, row + 7.f, TextSizes::buildList, WHITE, group.title);
                    row += 34.f;
                }
                if (group.skills.empty()) {
                    continue;
                }
                for (size_t i = 0; i < group.skills.size(); i++) {
                    const auto& skill = *group.skills[i];
                    const float sx = left + 4.f + STRIDE * static_cast<float>(static_cast<int>(i) % across);
                    const float sy = row + STRIDE * static_cast<float>(static_cast<int>(i) / across);
                    // only what can be seen is drawn and takes the mouse
                    const auto screen = inner.At(sx, sy).y;
                    if (screen < view_top || screen > view_bottom) {
                        continue;
                    }
                    ImGui::PushID(static_cast<int>(skill.id));
                    const bool clicked = Hit(inner, "##skill", sx, sy, sx + CELL, sy + CELL);
                    const bool hovered = ImGui::IsItemHovered();
                    if (!missing && page.editable && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                        ImGui::SetDragDropPayload("GWC_SKILL", &skill.id, sizeof(skill.id));
                        DragImage(skill.id, inner.k);
                        ImGui::EndDragDropSource();
                    }
                    ImGui::PopID();
                    const bool on_bar = std::ranges::find(build.skills, skill.id) != build.skills.end();
                    Picture(inner, skill.id, sx, sy, CELL, missing ? IM_COL32(110, 110, 110, 255) : IM_COL32_WHITE);
                    Rim(inner, sx, sy, sx + CELL, sy + CELL, skill.elite ? IM_COL32(206, 172, 96, 255) : IM_COL32(0, 0, 0, 255), skill.elite ? 2.f : 1.f);
                    if (on_bar) {
                        Rim(inner, sx - 2.f, sy - 2.f, sx + CELL + 2.f, sy + CELL + 2.f, IM_COL32(255, 236, 170, 255), 2.f);
                    }
                    else if (hovered) {
                        Rim(inner, sx - 1.f, sy - 1.f, sx + CELL + 1.f, sy + CELL + 1.f, IM_COL32(236, 208, 140, 200));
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
                row += STRIDE * static_cast<float>((static_cast<int>(group.skills.size()) + across - 1) / across) + 6.f;
            }
            if (row == top) {
                Write(inner, left + 6.f, row + 8.f, TextSizes::buildFilter, MUTED, missing ? "Nothing is missing here." : "No skill matches.");
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (row - top) * place.k});
        }
        ImGui::EndChild();
    }

    // What a loaded build held that could not be set
    void DrawLacking(const Page& page)
    {
        if (tell_lacking) {
            tell_lacking = false;
            ImGui::OpenPopup("##lacking");
        }
        const auto& place = page.place;
        ImGui::SetNextWindowPos(place.At((BODY_LEFT + BODY_RIGHT) / 2.f, 430.f), ImGuiCond_Appearing, {0.5f, 0.5f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18.f * place.k, 14.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10.f * place.k, 8.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(16, 14, 13, 252));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 90));
        if (ImGui::BeginPopupModal("##lacking", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::PushFont(Fonts::Quest(), ImGui::GetFontSize() * TextSizes::buildSearch / ImGui::GetStyle().FontScaleMain);
            ImGui::TextColored({0.96f, 0.84f, 0.55f, 1.f}, "Not all of this build could be set");
            if (!lacking_note.empty()) {
                ImGui::TextUnformatted(lacking_note.c_str());
            }
            if (!lacking.empty()) {
                ImGui::TextUnformatted(lacking.size() == 1 ? "This skill was left out:" : "These skills were left out:");
                const float side = 36.f * place.k;
                for (const auto& lack : lacking) {
                    const auto corner = ImGui::GetCursorScreenPos();
                    ImGui::Dummy({side, side});
                    if (ImGui::IsItemHovered()) {
                        SkillTooltip::Show(static_cast<GW::Constants::SkillID>(lack.skill), -1);
                    }
                    if (const auto icon = GameData::SkillIcon(static_cast<GW::Constants::SkillID>(lack.skill)); icon && *icon) {
                        ImGui::GetWindowDrawList()->AddImage(*icon, corner, {corner.x + side, corner.y + side});
                    }
                    ImGui::SameLine();
                    ImGui::BeginGroup();
                    ImGui::TextUnformatted(NameOf(lack.skill).c_str());
                    ImGui::TextDisabled("%s", lack.why.c_str());
                    ImGui::EndGroup();
                }
            }
            if (ImGui::Button("OK", {110.f * place.k, 0.f})) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopFont();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
    }

} // namespace

void BuildPage::Init()
{
    Settings::Register("Build Page", &options);
    CompanionWindow::RegisterPage("Build Page", ICON_FA_BOOK, "Skills, attributes and builds, in the Hero window", [this] { DrawSettings(); }, 17.5f);
}

const WindowLook& BuildPage::Look() const { return options.look; }

bool BuildPage::Enabled() const { return options.replace; }

void BuildPage::Opened()
{
    fresh.store(true);
    GW::GameThread::Enqueue([] { ReadSaved(); });
}

void BuildPage::DrawContent(const HeroFrame::Place& place, const uint32_t agent_id, const bool hero, const std::string& who, const bool covered)
{
    if (fresh.exchange(false) || agent_id != shown_agent) {
        // another look, or another one of the party: what was chosen or asked for belongs to the last
        if (agent_id == shown_agent) {
            first_seen.clear();
        }
        shown_agent = agent_id;
        chosen_slot = -1;
        filter = Filter::All;
        wanted.reset();
    }

    Page page;
    page.place = place;
    page.agent = agent_id;
    page.hero = hero;
    page.who = who;
    page.editable = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;

    std::vector<Saved> list;
    std::optional<Build> incoming;
    {
        std::scoped_lock lock(shared_mutex);
        list = saved;
        incoming.swap(pasted);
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

    const bool read = Read(page.agent, page.reading);
    if (read) {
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
    }

    PushStyle(place.k);
    page_covered = covered;
    // the list on the left, from under the title bar; the rest from under the tabs
    if (Region("##build_list", place, LIST_LEFT - 4.f, 100.f, LIST_RIGHT + 4.f, 772.f, covered) && read) {
        auto here = page;
        here.place.draw_list = ImGui::GetWindowDrawList();
        DrawSavedBuilds(here, list);
    }
    ImGui::End();
    if (Region("##build_main", place, BODY_LEFT - 3.f, 141.f, BODY_RIGHT + 4.f, 786.f, covered)) {
        page.place.draw_list = ImGui::GetWindowDrawList();
        if (read) {
            if (incoming) {
                LoadHere(page, *incoming);
            }
            DrawHead(page, list);
            DrawBar(page);
            DrawLibrary(page);
            DrawLacking(page);
            const auto& at = page.place;
            if (GetTickCount64() < message_until) {
                Write(at, BODY_LEFT + 4.f, 757.f, TextSizes::buildFilter, GOLD, message);
            }
            else if (!page.editable) {
                Write(at, BODY_LEFT + 4.f, 757.f, TextSizes::buildHelp, MUTED, "Changes apply in towns and outposts. Here the page only shows what you have.");
            }
            else {
                Write(at, BODY_LEFT + 4.f, 757.f, TextSizes::buildHelp, MUTED, "Click a skill to put it in the chosen place, or drag it. Right-click a place to empty it.");
            }
        }
        else {
            Write(page.place, BODY_LEFT + 10.f, 160.f, TextSizes::buildList, MUTED, "Waiting for the game...");
        }
    }
    ImGui::End();
    PopStyle();
}

void BuildPage::DrawSettings()
{
    using namespace GwUi;
    BeginCard("Build page", ICON_FA_BOOK);
    Toggle("Open the Build page with the Skills and Attributes key (K)", &options.replace,
           "The Hero window's Build page: your saved builds, the bar, attributes and every skill of your two professions, for you and your heroes. Changes apply in towns and outposts. Turn off to get the game's window back.");
    EndCard();
    WindowLooks::Card("Build page: look", options.look, &InventoryWindow::WindowSize(), 0.7f, 1.6f, "The Hero window's size, shared by all its pages so that it stays put when you turn them.");
}
