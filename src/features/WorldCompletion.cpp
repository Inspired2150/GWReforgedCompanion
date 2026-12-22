#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../core/GwTooltip.h"
#include "../core/GameTooltip.h"

#include <cstring>
#include <ctime>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/QuestIDs.h>
#include <GWCA/Context/MapContext.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GwCheckBox.h"
#include "../core/HallOfMonuments.h"
#include "../core/Log.h"
#include "../core/MapIcons.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "WorldCompletion.h"
#include "WorldMapConstants.h"

namespace {
    WorldCompletion::Options options;
    GW::HookEntry hall_session;
    bool returning_to_game = false;

    void OnHallSession(GW::HookStatus* status, GW::UI::UIMessage message, void*, void*)
    {
        if (status->blocked)
            return;
        if (message == GW::UI::UIMessage::kLogout)
            returning_to_game = true;
        else if (returning_to_game) {
            // The calculator publishes dedications at logout, even if the name stays the same.
            returning_to_game = false;
            HallOfMonuments::Refresh();
        }
    }

    enum Category { Missions, Cities, Vanquishes, Skills, EliteSkills, Bonuses, CategoryCount };

    struct Description {
        const char* label;
        const char* tooltip;
        const char* asset;
    };

    // The slots of Guild Wars 2's panel, with what fills them here
    constexpr Description descriptions[CategoryCount] = {
        {"Missions", "Missions completed", "gw2/completion/heart.png"},
        {"Cities", "Cities and outposts you have unlocked", "gw2/completion/waypoint.png"},
        {"Vanquished", "Areas vanquished", "gw2/completion/poi.png"},
        {"Skills", "Skills learned", "gw2/completion/hero_point.png"},
        {"Elite skills", "Elite skills captured", "gw2/completion/elite_skills.png"},
        {"Bonuses", "Mission bonus objectives completed", "gw2/completion/challenge.png"},
    };

    struct Entry {
        uint32_t map_id = 0;
        GW::Continent continent{};
    };

    struct Counts {
        std::array<uint32_t, CategoryCount> done{};
        std::array<uint32_t, CategoryCount> total{};

        void Add(const Counts& other)
        {
            for (size_t i = 0; i < CategoryCount; i++) {
                done[i] += other.done[i];
                total[i] += other.total[i];
            }
        }

        [[nodiscard]] float Fraction() const
        {
            uint32_t sum_done = 0;
            uint32_t sum_total = 0;
            for (size_t i = 0; i < CategoryCount; i++) {
                if (i == Skills) {
                    continue; // the skill list is informational, not part of world completion
                }
                sum_done += done[i];
                sum_total += total[i];
            }
            return sum_total ? static_cast<float>(sum_done) / static_cast<float>(sum_total) : 0.f;
        }
    };

    // What there is to complete, listed once from the game's own area and skill tables
    std::array<std::vector<Entry>, CategoryCount> catalogue;
    bool catalogue_built = false;

    // How far along you are, refreshed once a second
    std::map<uint32_t, Counts> by_continent;
    Counts world;
    ULONGLONG refreshed = 0;

    bool Bit(const GW::Array<uint32_t>& array, const uint32_t index)
    {
        const auto word = index >> 5;
        return word < array.size() && (array[word] & (1u << (index & 31u))) != 0;
    }

    bool CountsForWorldMap(const GW::Continent continent)
    {
        return continent == GW::Continent::Kryta || continent == GW::Continent::Cantha || continent == GW::Continent::Elona || continent == GW::Continent::BattleIsles;
    }

    void BuildCatalogue()
    {
        if (!GW::Map::GetMapInfo(static_cast<GW::Constants::MapID>(1))) {
            return; // the game has not filled its tables in yet
        }
        std::unordered_set<uint32_t> names;
        for (uint32_t id = 1; id < static_cast<uint32_t>(GW::Constants::MapID::Count); id++) {
            const auto info = GW::Map::GetMapInfo(static_cast<GW::Constants::MapID>(id));
            if (!info || !info->GetIsOnWorldMap() || !CountsForWorldMap(info->continent) || info->region == GW::Region::Region_Presearing) {
                continue;
            }
            if (id == static_cast<uint32_t>(GW::Constants::MapID::Titans_Tears) || names.contains(info->name_id)) {
                continue;
            }
            const Entry entry{id, info->continent};
            switch (info->type) {
                case GW::RegionType::CooperativeMission:
                case GW::RegionType::MissionOutpost:
                    if (info->thumbnail_id) {
                        catalogue[Missions].push_back(entry);
                        catalogue[Bonuses].push_back(entry);
                    }
                    [[fallthrough]];
                case GW::RegionType::City:
                case GW::RegionType::Outpost:
                    if (!info->GetIsPvP() && !info->GetIsGuildHall()) {
                        catalogue[Cities].push_back(entry);
                        names.insert(info->name_id);
                    }
                    break;
                case GW::RegionType::ExplorableZone:
                    if (info->GetIsVanquishableArea() && id != static_cast<uint32_t>(GW::Constants::MapID::War_in_Kryta_Talmark_Wilderness)) {
                        catalogue[Vanquishes].push_back(entry);
                        names.insert(info->name_id);
                    }
                    break;
                default:
                    break;
            }
        }
        // elite skills a player can capture, on the continent of the campaign they belong to
        for (uint32_t id = 1; id < 3500; id++) {
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(id));
            if (!skill || !skill->IsPlayable() || skill->IsPvP()) {
                continue;
            }
            auto continent = GW::Continent::Kryta;
            if (skill->campaign == GW::Constants::Campaign::Factions) {
                continent = GW::Continent::Cantha;
            }
            else if (skill->campaign == GW::Constants::Campaign::Nightfall) {
                continent = GW::Continent::Elona;
            }
            catalogue[Skills].push_back({id, continent});
            if (skill->IsElite() && !skill->IsPvE() && skill->profession != static_cast<GW::Constants::ProfessionByte>(0)) {
                catalogue[EliteSkills].push_back({id, continent});
            }
        }
        catalogue_built = true;
    }

    void Refresh()
    {
        const auto now = GetTickCount64();
        if (!catalogue_built) {
            BuildCatalogue();
        }
        const auto context = GW::GetWorldContext();
        if (!catalogue_built || !context || now - refreshed < 1000) {
            return;
        }
        refreshed = now;
        by_continent.clear();
        world = {};
        for (size_t category = 0; category < CategoryCount; category++) {
            for (const auto& entry : catalogue[category]) {
                auto& counts = by_continent[static_cast<uint32_t>(entry.continent)];
                bool done = false;
                switch (category) {
                    case Missions:
                        done = Bit(context->missions_completed, entry.map_id);
                        break;
                    case Cities:
                        done = GW::Map::GetIsMapUnlocked(static_cast<GW::Constants::MapID>(entry.map_id));
                        break;
                    case Vanquishes:
                        done = Bit(context->vanquished_areas, entry.map_id);
                        break;
                    case Skills:
                    case EliteSkills: {
                        const auto skill = static_cast<GW::Constants::SkillID>(entry.map_id);
                        done = GW::SkillbarMgr::GetIsSkillLearnt(skill) || GW::SkillbarMgr::GetIsSkillUnlocked(skill);
                        break;
                    }
                    default:
                        done = Bit(context->missions_bonus, entry.map_id);
                        break;
                }
                counts.total[category]++;
                counts.done[category] += done;
            }
        }
        for (const auto& [continent, counts] : by_continent) {
            world.Add(counts);
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            for (const auto& [continent, counts] : by_continent) {
                Log::Log("world completion: continent %u missions %u/%u cities %u/%u vanquishes %u/%u skills %u/%u elite skills %u/%u bonuses %u/%u", continent, counts.done[Missions], counts.total[Missions],
                         counts.done[Cities], counts.total[Cities], counts.done[Vanquishes], counts.total[Vanquishes], counts.done[Skills], counts.total[Skills], counts.done[EliteSkills], counts.total[EliteSkills], counts.done[Bonuses], counts.total[Bonuses]);
            }
        }
    }

    const char* ContinentName(const GW::Continent continent)
    {
        switch (continent) {
            case GW::Continent::Kryta:
                return "Tyria";
            case GW::Continent::Cantha:
                return "Cantha";
            case GW::Continent::Elona:
                return "Elona";
            case GW::Continent::BattleIsles:
                return "Battle Isles";
            default:
                return "This land";
        }
    }

    void Text(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& at, const ImU32 color, const char* text)
    {
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f)}) {
            draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120), text);
        }
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 130), text);
        draw_list->AddText(font, size, pos, color, text);
    }

    // One panel, laid out as in Guild Wars 2's: a heading, a flat blue progress bar with a pale end, and an icon and a
    // number for each kind, three to a column. The world's has a tall bar with the medal over its end; a continent's,
    // with no medal, a slimmer and longer one. Measured on the original, in units `u` of its pixels. Returns the panel's height.
    float DrawPanel(ImDrawList* draw_list, const ImVec2& min, const float u, const char* title, const char* medal_asset, const Counts& counts, const char* where, const HallOfMonuments::Stats* hom = nullptr)
    {
        static IDirect3DTexture9** backdrop = nullptr;
        if (!backdrop) {
            backdrop = Textures::FromAsset("gw2/completion/backdrop.png");
        }
        constexpr size_t PER_COLUMN = (CategoryCount + 1) / 2;
        constexpr ImU32 WHITE = IM_COL32(222, 220, 214, 255);
        constexpr ImU32 FINISHED = IM_COL32(246, 212, 110, 255);

        // down the panel: the heading, the bar, the first row's middle
        const bool whole_world = medal_asset != nullptr;
        const auto width = std::round(162.f * u);
        const auto title_top = std::round((whole_world ? 13.f : 10.f) * u);
        const auto bar_top = std::round((whole_world ? 24.f : 22.f) * u);
        const auto bar_height = std::round((whole_world ? 21.f : 11.f) * u);
        const auto bar_width = std::round((whole_world ? 102.f : 123.f) * u);
        const auto first_row = std::round((whole_world ? 65.f : 43.f) * u);
        const auto row_height = std::round(21.6f * u);
        const auto last_row = first_row + row_height * static_cast<float>(PER_COLUMN - 1);
        const auto hom_row = last_row + std::round(24.f * u);
        const auto height = hom ? hom_row + std::round(19.f * u) : last_row + std::round(24.f * u);
        const ImVec2 max{min.x + width, min.y + height};
        const auto font = Fonts::Quest();

        // dark painted slate, a little towards green, with a ragged edge; thin enough that the map shows through it
        constexpr ImU32 SLATE = IM_COL32(232, 255, 222, 176);
        if (backdrop && *backdrop) {
            const auto bleed = std::round(5.f * u);
            draw_list->AddImage(*backdrop, {min.x - bleed, min.y - bleed}, {max.x + bleed, max.y + bleed}, {0.f, 0.f}, {1.f, 1.f}, SLATE);
        }
        else {
            draw_list->AddRectFilled(min, max, IM_COL32(40, 44, 40, 176));
        }

        const auto left = min.x + std::round(16.f * u);
        Text(draw_list, font, TextSizes::worldTitle * u, {left, min.y + title_top}, IM_COL32(214, 196, 166, 255), title);

        // the bar: an outlined trough, filled blue, the last of the fill turning pale; a pale tick when it is empty
        const ImVec2 bar_min{left, min.y + bar_top};
        const ImVec2 bar_max{bar_min.x + bar_width, bar_min.y + bar_height};
        draw_list->AddRectFilled(bar_min, bar_max, IM_COL32(0, 0, 0, 70));
        const auto fraction = std::clamp(counts.Fraction(), 0.f, 1.f);
        const auto tick = std::max(2.f, std::round(2.f * u));
        constexpr ImU32 BLUE = IM_COL32(47, 115, 151, 255);
        constexpr ImU32 PALE = IM_COL32(226, 222, 212, 255);
        if (fraction > 0.f) {
            const auto end = bar_min.x + std::max(tick, std::round(bar_width * fraction));
            const auto blend = std::max(bar_min.x, end - std::round(5.f * u));
            draw_list->AddRectFilled(bar_min, {blend, bar_max.y}, BLUE);
            draw_list->AddRectFilledMultiColor({blend, bar_min.y}, {end, bar_max.y}, BLUE, PALE, PALE, BLUE);
        }
        else {
            draw_list->AddRectFilled(bar_min, {bar_min.x + tick, bar_max.y}, PALE);
        }
        draw_list->AddRect(bar_min, bar_max, IM_COL32(8, 10, 10, 235), 0.f, 0, std::max(1.f, std::round(u)));
        char percent[16];
        snprintf(percent, sizeof(percent), "%.0f%%", std::floor(fraction * 100.f));
        const auto percent_size = TextSizes::worldPercent * u;
        const auto percent_width = font->CalcTextSizeA(percent_size, FLT_MAX, 0.f, percent).x;
        Text(draw_list, font, percent_size, {bar_min.x + (bar_width - percent_width) / 2.f, bar_min.y + (bar_height - percent_size) / 2.f}, WHITE, percent);

        // the medal sits over the end of the bar and reaches above it
        if (medal_asset) {
            if (const auto medal = Textures::FromAsset(medal_asset); medal && *medal) {
                const auto size = std::round(45.f * u);
                const ImVec2 at{left + std::round(90.f * u), min.y + std::round(11.f * u)};
                draw_list->AddImage(*medal, at, {at.x + size, at.y + size});
            }
        }

        // the icons and numbers
        const auto text_size = TextSizes::worldNumber * u;
        const auto icon_size = std::round(16.f * u);
        const auto column_width = std::round(68.f * u);
        for (size_t i = 0; i < CategoryCount; i++) {
            const auto x = left + std::round(2.f * u) + column_width * static_cast<float>(i / PER_COLUMN);
            const auto middle = min.y + first_row + row_height * static_cast<float>(i % PER_COLUMN);
            if (const auto icon = Textures::FromAsset(descriptions[i].asset); icon && *icon) {
                const ImVec2 at{x, std::floor(middle - icon_size / 2.f)};
                draw_list->AddImage(*icon, at, {at.x + icon_size, at.y + icon_size});
            }
            const bool finished = counts.total[i] > 0 && counts.done[i] >= counts.total[i];
            char numbers[32];
            snprintf(numbers, sizeof(numbers), "%u/%u", counts.done[i], counts.total[i]);
            Text(draw_list, font, text_size, {x + std::round(26.f * u), middle - text_size / 2.f}, finished ? FINISHED : WHITE, numbers);
            const ImVec2 cell_min{x - std::round(3.f * u), middle - row_height / 2.f};
            const ImVec2 cell_max{i < PER_COLUMN ? x + column_width - std::round(3.f * u) : max.x, middle + row_height / 2.f};
            if (ImGui::IsMouseHoveringRect(cell_min, cell_max, false)) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                GwTooltip::Begin();
                ImGui::TextColored({0.96f, 0.84f, 0.45f, 1.f}, "%s", descriptions[i].tooltip);
                ImGui::Text("%u of %u in %s", counts.done[i], counts.total[i], where);
                GwTooltip::End();
            }
        }
        if (hom) {
            const auto middle = min.y + hom_row;
            const auto medal_size = std::round(18.f * u);
            const ImVec2 row_min{left - std::round(2.f * u), middle - std::round(13.f * u)};
            const ImVec2 row_max{max.x - std::round(14.f * u), middle + std::round(13.f * u)};
            if (const auto icon = Textures::FromAsset("gw2/completion/medal.png"); icon && *icon) {
                const ImVec2 at{left + std::round(u), std::floor(middle - medal_size / 2.f)};
                draw_list->AddImage(*icon, at, {at.x + medal_size, at.y + medal_size});
            }
            Text(draw_list, font, text_size, {left + std::round(28.f * u), middle - text_size / 2.f}, WHITE, "Hall of Monuments");
            std::string value = "...";
            if (hom->ready) {
                value = std::format("{} / 50", hom->total);
            }
            else if (hom->failed) {
                value = "unavailable";
            }
            const auto value_width = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, value.c_str()).x;
            Text(draw_list, font, text_size, {row_max.x - value_width, middle - text_size / 2.f}, hom->ready ? FINISHED : IM_COL32(190, 186, 176, 255), value.c_str());
            if (ImGui::IsMouseHoveringRect(row_min, row_max, false) && hom->ready) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                GwTooltip::Begin();
                ImGui::TextColored({0.96f, 0.84f, 0.45f, 1.f}, "Hall of Monuments");
                ImGui::Text("Honor %u/%u   Devotion %u/%u", hom->points[0], hom->maximum[0], hom->points[1], hom->maximum[1]);
                ImGui::Text("Fellowship %u/%u   Valor %u/%u", hom->points[2], hom->maximum[2], hom->points[3], hom->maximum[3]);
                ImGui::Text("Resilience %u/%u", hom->points[4], hom->maximum[4]);
                GwTooltip::End();
            }
        }
        return height;
    }

    struct EliteView {
        ImVec2 min{};
        ImVec2 max{};
        GW::Vec2f world_min{};
        GW::Vec2f span{};
        float scale_x = 1.f;
        float scale_y = 1.f;

        [[nodiscard]] ImVec2 ToScreen(const GW::Vec2f& point) const
        {
            return {min.x + (point.x - world_min.x) * scale_x, min.y + (point.y - world_min.y) * scale_y};
        }
    };

    bool GetEliteView(EliteView& view)
    {
        const auto context = GW::Map::GetWorldMapContext();
        if (!context) {
            return false;
        }
        const auto frame = GW::UI::GetFrameById(context->frame_id);
        const auto root = GW::UI::GetRootFrame();
        if (!(frame && root && frame->IsCreated() && frame->IsVisible())) {
            return false;
        }
        view.span = {context->bottom_right.x - context->top_left.x, context->bottom_right.y - context->top_left.y};
        if (!(view.span.x > 0.f) || !(view.span.y > 0.f)) {
            return false;
        }
        view.min = {frame->position.GetContentTopLeft(root).x, frame->position.GetContentTopLeft(root).y};
        view.max = {frame->position.GetContentBottomRight(root).x, frame->position.GetContentBottomRight(root).y};
        if (!(view.max.x > view.min.x) || !(view.max.y > view.min.y)) {
            return false;
        }
        view.world_min = context->top_left;
        view.scale_x = (view.max.x - view.min.x) / view.span.x;
        view.scale_y = (view.max.y - view.min.y) / view.span.y;
        return true;
    }

    struct EventGate {
        bool gated = false;
        bool open = false;
    };

    EventGate GateFor(const char* note)
    {
        EventGate gate;
        if (!note || !std::strstr(note, "Proof of Triumph")) {
            return gate;
        }
        gate.gated = true;
        std::time_t now = std::time(nullptr);
        std::tm local{};
        localtime_s(&local, &now);
        const auto month = local.tm_mon + 1;
        const auto day = local.tm_mday;
        gate.open = (month == 4 && day >= 22) || (month == 5 && day <= 6);
        return gate;
    }

    // Why a boss may not be standing where its mark is: many are only there inside a quest, a mission or a dungeon
    std::string BossCondition(const WorldMapConstants::EliteBossLocation& boss)
    {
        using Map = GW::Constants::MapID;
        struct QuestPlace {
            Map map;
            const char* quest;
            const char* how; // where the quest is had, where that has been checked
        };
        static constexpr QuestPlace quests[] = {
            {Map::Blood_Washes_Blood_mission, "Blood Washes Blood",
             "From the Bear Spirit in Jaga Moraine, after Flames of the Bear Spirit. Done it before? Take it again at the Scrying Pool in your Hall of Monuments."},
            {Map::Against_the_Charr_mission, "Against the Charr", nullptr},
            {Map::Assault_on_the_Stronghold_mission, "Assault on the Stronghold", nullptr},
            {Map::Warband_of_brothers_mission, "Warband of Brothers", nullptr},
            {Map::Finding_the_Bloodstone_mission, "Finding the Bloodstone", nullptr},
            {Map::The_Elusive_Golemancer_mission, "The Elusive Golemancer", nullptr},
            {Map::Destructions_Depths_mission, "Destruction's Depths", nullptr},
            {Map::Genius_Operated_Living_Enchanted_Manifestation_mission, "G.O.L.E.M.", nullptr},
            {Map::Cold_as_Ice, "Cold as Ice", nullptr},
            {Map::Service_In_Defense_of_the_Eye, "Service: In Defense of the Eye", nullptr},
            {Map::Tsumei_Village_Winds_of_Change__A_Treatys_a_Treaty, "A Treaty's a Treaty", nullptr},
            {Map::Kaineng_Center_Winds_of_Change__Raid_on_Kaineng_Center, "Raid on Kaineng Center", nullptr},
            {Map::Dragons_Throat_area__What_Waits_in_Shadow, "What Waits in Shadow", nullptr},
            {Map::The_Marketplace_area__Tracking_the_Corruption, "Tracking the Corruption", nullptr},
        };
        if (boss.note && std::strncmp(boss.note, "Only during", 11) == 0) {
            return {}; // its own note says so
        }
        std::string text;
        const auto quest = std::ranges::find(quests, boss.map_id, &QuestPlace::map);
        if (quest != std::end(quests)) {
            text = std::format("Only there during the quest {}.", quest->quest);
            if (quest->how) {
                text += std::format("\n{}", quest->how);
            }
        }
        else if (const auto info = GW::Map::GetMapInfo(boss.map_id)) {
            const auto& name = GameData::MapName(boss.map_id)->string();
            switch (info->type) {
                case GW::RegionType::Dungeon:
                    text = std::format("Inside a dungeon: {}.", name);
                    break;
                case GW::RegionType::EliteMission:
                    text = std::format("Only inside the elite area {}.", name);
                    break;
                case GW::RegionType::MissionOutpost:
                case GW::RegionType::CooperativeMission:
                case GW::RegionType::CompetitiveMission:
                case GW::RegionType::Challenge:
                    text = std::format("Only inside the mission {}.", name);
                    break;
                case GW::RegionType::EotnMission:
                case GW::RegionType::MissionArea:
                    text = std::format("Only inside {}, entered through its quest.", name);
                    break;
                default:
                    return {};
            }
        }
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            if (std::ranges::any_of(*log, [&boss](const GW::Quest& taken) { return taken.map_to == boss.map_id; })) {
                text += "\nYou have its quest in your log.";
            }
        }
        return text;
    }

    struct Dungeon {
        GW::Constants::MapID map{};
        GW::Continent continent{};
        GW::Vec2f at{}; // on the world map, where the game puts its own marker
    };

    const std::vector<Dungeon>& Dungeons()
    {
        static std::vector<Dungeon> dungeons;
        if (!dungeons.empty()) {
            return dungeons;
        }
        for (uint32_t id = 1; id < static_cast<uint32_t>(GW::Constants::MapID::Count); id++) {
            const auto map = static_cast<GW::Constants::MapID>(id);
            const auto info = GW::Map::GetMapInfo(map);
            GW::Vec2f at{};
            // one marker for a dungeon: its first level, the one walked into from outside
            if (!info || info->type != GW::RegionType::Dungeon || WorldMap::DungeonLevel(map) > 1 || !WorldMap::MarkerPosition(map, at)) {
                continue;
            }
            const bool marked = std::ranges::any_of(dungeons, [&](const Dungeon& other) {
                return other.continent == info->continent && std::abs(other.at.x - at.x) < 25.f && std::abs(other.at.y - at.y) < 25.f;
            });
            if (!marked) {
                dungeons.push_back({map, info->continent, at});
                Log::Log("world map: dungeon marker for map %u at %.0f,%.0f", id, at.x, at.y);
            }
        }
        return dungeons;
    }

    // The name of a dungeon, without saying which level of it
    std::string DungeonName(const GW::Constants::MapID map)
    {
        auto name = GameData::MapName(map)->string();
        for (const char* level : {" (level", " (Level", " - Level", " Level "}) {
            if (const auto at = name.find(level); at != std::string::npos) {
                name.erase(at);
            }
        }
        return name;
    }

    // Only the quest for a full clear, not bounties or side quests on the first floor.
    // https://wiki.guildwars.com/wiki/Dungeon and each dungeon's "Required quest" entry.
    enum class Requirement { Clear, Either, Story, Optional };
    struct DungeonQuest {
        GW::Constants::MapID map;
        const char* name;
        const char* giver = nullptr;
        Requirement rule = Requirement::Clear;
    };

    constexpr DungeonQuest dungeon_quests[] = {
        {GW::Constants::MapID::Catacombs_of_Kathandrax_Level_1, "Kathandrax's Crusher", "Swithin Nye in Sacnoth Valley"},
        {GW::Constants::MapID::Rragars_Menagerie_Level_1, "Veiled Threat", "Gron Fierceclaw in Doomlore Shrine"},
        {GW::Constants::MapID::Cathedral_of_Flames_Level_1, "Temple of the Damned", "Gron Fierceclaw in Doomlore Shrine"},
        {GW::Constants::MapID::Ooze_Pit_mission, "Watch it Jiggle", "Seer Fiercereign in Dalada Uplands"},
        {GW::Constants::MapID::Ooze_Pit, "Watch it Jiggle", "Seer Fiercereign in Dalada Uplands"},
        {GW::Constants::MapID::Darkrime_Delves_Level_1, "The Misanthropic Jotun Principle", "Einarr Frostcleft in Bjora Marches"},
        {GW::Constants::MapID::Frostmaws_Burrows_Level_1, "Cold Vengeance", "Latham in Jaga Moraine"},
        {GW::Constants::MapID::Sepulchre_of_Dragrimmar_Level_1, "The Anvil of Dragrimmar", "Outrunner Remlok in Drakkar Lake"},
        {GW::Constants::MapID::Ravens_Point_Level_1, "Defending the Breach", "Olrun Olafdottir in Varajar Fells"},
        {GW::Constants::MapID::Vloxen_Excavations_Level_1, "Dredging the Depths", "Molenin in Umbral Grotto"},
        {GW::Constants::MapID::Bogroot_Growths_Level_1, "Giriff's War", "Giriff in Sparkfly Swamp", Requirement::Either},
        {GW::Constants::MapID::Bogroot_Growths_Level_1, "Tekks's War", "Tekks in Sparkfly Swamp", Requirement::Either},
        {GW::Constants::MapID::Bloodstone_Caves_Level_1, "Crystal Method", "Saerin in Gadd's Encampment"},
        {GW::Constants::MapID::Shards_of_Orr_Level_1, "Lost Souls", "Crewmember Shandra in Arbor Bay"},
        {GW::Constants::MapID::Oolas_Lab_Level_1, "Little Workshop of Horrors", "Blimm in Rata Sum"},
        {GW::Constants::MapID::Arachnis_Haunt_Level_1, "Scrambled Reinforcements", "Commander Hixx in Magus Stones"},
        {GW::Constants::MapID::Slavers_Exile_Level_1, "The Last Hierophant", "Veth the Storyteller in Slavers' Exile"},
        {GW::Constants::MapID::Fronis_Irontoes_Lair_mission, "Kilroy Stonekin's Punch-Out Extravaganza!", "Kilroy Stonekin in Gunnar's Hold"},
        {GW::Constants::MapID::Secret_Lair_of_the_Snowmen, "Lost Treasure of King Hundar", "Koris Deeprunner in Umbral Grotto"},
        {GW::Constants::MapID::Heart_of_the_Shiverpeaks_Level_1, "Heart of the Shiverpeaks", "Jalis Ironhammer in Battledepths", Requirement::Optional},
        {GW::Constants::MapID::Forsaken_Tunnels_Presearing_Level1, "The Scourge Beneath", "Devona in Piken Square"},
        // The post-Searing entrance marker uses 879, separate from the first floor.
        {GW::Constants::MapID::Unknown_879, "The Dreamer and the Zealot", "Ghost of Althea in Tunnels of the Forsaken"},
        {GW::Constants::MapID::Forsaken_Tunnels_Level1, "The Dreamer and the Zealot", "Ghost of Althea in Tunnels of the Forsaken"},
        {GW::Constants::MapID::A_Gate_Too_Far_Level_1, "A Gate Too Far", nullptr, Requirement::Story},
        {GW::Constants::MapID::The_Elusive_Golemancer_Level_1, "The Elusive Golemancer", nullptr, Requirement::Story},
        {GW::Constants::MapID::Finding_the_Bloodstone_Level_1, "Finding the Bloodstone", nullptr, Requirement::Story},
        {GW::Constants::MapID::Warband_of_Brothers_Level_1, "Warband of Brothers", nullptr, Requirement::Story},
        {GW::Constants::MapID::Destructions_Depths_Level_1, "Destruction's Depths", nullptr, Requirement::Story},
    };

    enum class LogStatus { Checking, Missing, Active, Completed, Unavailable };

    LogStatus DungeonQuestStatus(const char* name)
    {
        const auto log = GW::QuestMgr::GetQuestLog();
        if (!log || !log->valid() || (log->size() && !log->begin()))
            return LogStatus::Unavailable;

        // Decode in English even on other clients. Cache titles only, never a character's
        // quest state. A quest's destination changes with its objectives and isn't unique.
        static std::map<std::wstring, EncString, std::less<>> titles;
        auto result = LogStatus::Missing;
        for (const auto& quest : *log) {
            // Zaishen mission rewards can have the same title as the story quest.
            using GW::Constants::QuestID;
            if (quest.quest_id >= QuestID::ZaishenMission_The_Great_Northern_Wall && quest.quest_id <= QuestID::ZaishenMission_A_Time_for_Heroes)
                continue;
            if (!quest.name || !*quest.name) {
                result = LogStatus::Unavailable;
                continue;
            }
            auto it = titles.find(quest.name);
            if (it == titles.end()) {
                it = titles.try_emplace(quest.name, quest.name).first;
                it->second.language(GW::Constants::Language::English);
            }
            const auto& title = it->second.string();
            if (title.empty()) {
                result = it->second.IsDecoding() ? LogStatus::Checking : LogStatus::Unavailable;
            }
            else if (_stricmp(title.c_str(), name) == 0) {
                return (quest.log_state & 0x2) ? LogStatus::Completed : LogStatus::Active;
            }
        }
        return result;
    }

    void DungeonTooltip(const Dungeon& dungeon, const ImVec2& at)
    {
        GwTooltip::Panel panel;
        panel.name = "Dungeon - " + DungeonName(dungeon.map);
        constexpr auto gold = IM_COL32(255, 213, 135, 255);
        constexpr auto muted = IM_COL32(200, 197, 187, 255);
        for (const auto& quest : dungeon_quests) {
            if (quest.map != dungeon.map)
                continue;
            if (panel.lines.empty()) {
                const char* heading = "Required for completion";
                switch (quest.rule) {
                    case Requirement::Either: heading = "One of these quests is required"; break;
                    case Requirement::Story: heading = "Story mission"; break;
                    case Requirement::Optional: heading = "No quest required for repeat runs"; break;
                    case Requirement::Clear: break;
                }
                panel.lines.push_back({{{heading, muted}}});
            }
            panel.lines.push_back({{{quest.name, gold}}, 4.f});
            const auto status = DungeonQuestStatus(quest.name);
            switch (status) {
                case LogStatus::Active:
                    panel.lines.push_back({{{"In your quest log", IM_COL32(145, 226, 116, 255)}}});
                    break;
                case LogStatus::Completed:
                    panel.lines.push_back({{{"Completed in your quest log", IM_COL32(148, 214, 240, 255)}}});
                    break;
                case LogStatus::Missing:
                    panel.lines.push_back({{{"Not in your quest log", quest.rule == Requirement::Clear ? IM_COL32(255, 150, 126, 255) : muted}}});
                    if (quest.giver)
                        panel.lines.push_back({{{quest.giver, muted}}, 0.f, true});
                    break;
                case LogStatus::Checking:
                    panel.lines.push_back({{{"Checking your quest log...", muted}}});
                    break;
                case LogStatus::Unavailable:
                    panel.lines.push_back({{{"Quest status unavailable", muted}}});
                    break;
            }
        }
        if (panel.lines.empty())
            GwTooltip::Map(panel.name, at, {});
        else
            GwTooltip::Show({panel});
    }


    // Draws the dungeons' markers. Returns the one under the mouse, and where it is drawn.
    const Dungeon* DrawDungeons(ImDrawList* draw_list, const GW::Continent continent, ImVec2& found)
    {
        EliteView view;
        if (!options.show_dungeons || !GetEliteView(view)) {
            return nullptr;
        }
        const auto scale = GwUi::Scale();
        // Guild Wars 2's arched door on its own, a little larger than the game's marker so that it covers it; a quarter
        // smaller with the map zoomed out (the game's zoom runs from 0, out, to 1, in)
        const auto context = GW::Map::GetWorldMapContext();
        const auto size = 38.f * scale * std::lerp(0.75f, 1.f, std::clamp(context ? context->zoom : 1.f, 0.f, 1.f));
        const auto mouse = ImGui::GetMousePos();
        const Dungeon* under_mouse = nullptr;
        draw_list->PushClipRect(view.min, view.max, true);
        for (const auto& dungeon : Dungeons()) {
            const auto at = view.ToScreen(dungeon.at);
            if (dungeon.continent != continent || at.x < view.min.x || at.x > view.max.x || at.y < view.min.y || at.y > view.max.y) {
                continue;
            }
            const bool hover = std::abs(mouse.x - at.x) <= size / 2.f && std::abs(mouse.y - at.y) <= size / 2.f && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
            // the door sits high in its picture: moved down so that it is centred on the place; it swells a little under the mouse
            const auto shown = hover ? size * 1.15f : size;
            const ImVec2 centre{at.x, at.y + shown * 0.05f};
            if (!MapIcons::Draw(draw_list, MapIcons::Icon::Dungeon, centre, shown)) {
                draw_list->AddText({at.x - 7.f * scale, at.y - 8.f * scale}, IM_COL32(246, 226, 170, 255), ICON_FA_DUNGEON);
            }
            if (hover) {
                under_mouse = &dungeon;
                found = at;
            }
        }
        draw_list->PopClipRect();
        return under_mouse;
    }

    // Returns whether it showed a tooltip
    bool DrawEliteSkills(ImDrawList* draw_list, const GW::Continent continent)
    {
        if (!options.show_elite_skills) {
            return false;
        }
        EliteView view;
        if (!GetEliteView(view)) {
            return false;
        }
        const auto scale = GwUi::Scale();
        draw_list->PushClipRect(view.min, view.max, true);
        std::string tooltip_text;
        for (const auto& boss : WorldMapConstants::elite_boss_locations) {            const auto info = GW::Map::GetMapInfo(boss.map_id);
            if (!info || info->continent != continent) {
                continue;
            }
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(boss.skill_id);
            if (!skill) {
                continue;
            }
            const auto profession = static_cast<uint32_t>(skill->profession);
            if (profession < 1 || profession > options.elite_professions.size() || !options.elite_professions[profession - 1]) {
                continue;
            }
            const auto collected = GW::SkillbarMgr::GetIsSkillLearnt(boss.skill_id) || GW::SkillbarMgr::GetIsSkillUnlocked(boss.skill_id);
            if ((collected && !options.elite_show_collected) || (!collected && !options.elite_show_missing)) {
                continue;
            }
            const auto color = GameData::ProfessionColor(static_cast<GW::Constants::Profession>(profession));
            const auto texture = GameData::SkillIcon(boss.skill_id);
            const auto gate = GateFor(boss.note);
            const auto unavailable = gate.gated && !gate.open && !collected;
            for (const auto& coords : boss.coords) {
                const auto at = view.ToScreen(coords);
                if (at.x < view.min.x || at.x > view.max.x || at.y < view.min.y || at.y > view.max.y) {
                    continue;
                }
                const auto size = 22.f * scale;
                const auto radius = size * 0.5f;
                draw_list->AddCircleFilled(at, radius, IM_COL32(10, 12, 14, collected ? 150 : 210));
                if (texture && *texture) {
                    draw_list->AddImageRounded(*texture, {at.x - radius, at.y - radius}, {at.x + radius, at.y + radius}, {0.f, 0.f}, {1.f, 1.f},
                                               IM_COL32(255, 255, 255, collected ? 140 : 255), radius);
                }
                else {
                    const auto icon = collected ? MapIcons::Icon::Npc : MapIcons::BossFor(info);
                    if (!MapIcons::Draw(draw_list, icon, at, size, IM_COL32(255, 255, 255, collected ? 140 : 255))) {
                        draw_list->AddCircleFilled(at, size * 0.35f, color);
                    }
                }
                draw_list->AddCircle(at, radius, unavailable ? IM_COL32(230, 80, 70, 255) : (color & 0x00FFFFFFu) | (collected ? 120u << IM_COL32_A_SHIFT : 255u << IM_COL32_A_SHIFT), 0,
                                     1.4f * scale);
                if (gate.gated && !collected) {
                    const auto font = ImGui::GetFont();
                    const auto note_size = TextSizes::worldNote * scale;
                    const char* first = unavailable ? "Unavailable now" : "Proof of Triumph";
                    const auto first_extent = font->CalcTextSizeA(note_size, FLT_MAX, 0.f, first);
                    const auto second_extent = font->CalcTextSizeA(note_size, FLT_MAX, 0.f, "Apr 22 - May 6");
                    const auto width = std::max(first_extent.x, second_extent.x);
                    const ImVec2 note_min{at.x - width / 2.f - 4.f * scale, at.y + size * 0.68f};
                    draw_list->AddRectFilled(note_min, {note_min.x + width + 8.f * scale, note_min.y + note_size * 2.f + 4.f * scale}, IM_COL32(0, 0, 0, 215));
                    draw_list->AddText(font, note_size, {at.x - first_extent.x / 2.f, note_min.y + 2.f * scale}, unavailable ? IM_COL32(245, 135, 120, 255) : IM_COL32(230, 220, 180, 255), first);
                    draw_list->AddText(font, note_size, {at.x - second_extent.x / 2.f, note_min.y + note_size + 2.f * scale}, IM_COL32(210, 205, 190, 255), "Apr 22 - May 6");
                }
                if (ImGui::GetMousePos().x >= at.x - size / 2.f && ImGui::GetMousePos().x <= at.x + size / 2.f && ImGui::GetMousePos().y >= at.y - size / 2.f &&
                    ImGui::GetMousePos().y <= at.y + size / 2.f) {
                    const auto& skill_name = GameData::SkillName(boss.skill_id)->string();
                    const auto gate_note = gate.gated ? (gate.open ? "\nProof of Triumph: available Apr 22 - May 6" : "\nCurrently unobtainable: Proof of Triumph is available Apr 22 - May 6") : "";
                    const auto condition = BossCondition(boss);
                    tooltip_text = std::format("{}\n{}{}{}{}{}", boss.boss_name, skill_name.empty() ? "Unknown skill" : skill_name, collected ? "  (collected)" : "",
                                               condition.empty() ? std::string() : std::format("\n{}", condition), boss.note ? std::format("\n{}", boss.note) : std::string(), gate_note);
                }
            }
        }
        draw_list->PopClipRect();
        if (!tooltip_text.empty()) {
            // the boss's name in gold, what it carries and when below
            const auto cut = tooltip_text.find('\n');
            GwTooltip::Begin();
            ImGui::TextColored({1.f, 0.8f, 0.47f, 1.f}, "%s", tooltip_text.substr(0, cut).c_str());
            if (cut != std::string::npos) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 330.f * GwTooltip::Scale());
                ImGui::TextUnformatted(tooltip_text.c_str() + cut + 1);
                ImGui::PopTextWrapPos();
            }
            GwTooltip::End();
        }
        return !tooltip_text.empty();
    }

    // A heading as Guild Wars 2's options window has them: larger, white, at the margin, with its settings set in under it
    void OptionsHeading(const char* text)
    {
        const auto size = ImGui::GetFontSize() * 1.2f;
        const auto at = ImGui::GetCursorScreenPos();
        const auto font = Fonts::Quest();
        Text(ImGui::GetWindowDrawList(), font, size, at, IM_COL32(255, 255, 255, 255), text);
        ImGui::Dummy({font->CalcTextSizeA(size, FLT_MAX, 0.f, text).x, size + 3.f * GwUi::Scale()});
    }

    // The elite skill filters, in the bottom left of the world map, dressed as Guild Wars 2's options are
    void DrawEliteSettings()
    {
        static constexpr const char* profession_names[] = {"Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
        static IDirect3DTexture9** backdrop = nullptr;
        if (!backdrop) {
            backdrop = Textures::FromAsset("gw2/options/backdrop.png");
        }
        const auto scale = GwUi::Scale();
        ImGui::SetNextWindowPos({20.f * scale, ImGui::GetIO().DisplaySize.y - 20.f * scale}, ImGuiCond_Always, {0.f, 1.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14.f * scale, 12.f * scale});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10.f * scale, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12.f * scale, 2.f * scale});
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(9, 8, 8, 235));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(40, 34, 26, 245));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(62, 52, 36, 255));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(96, 86, 66, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(232, 228, 218, 255));
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground;
        if (ImGui::Begin("##elite_skills", nullptr, flags)) {
            const auto draw_list = ImGui::GetWindowDrawList();
            const auto min = ImGui::GetWindowPos();
            const auto size = ImGui::GetWindowSize();
            const ImVec2 max{min.x + size.x, min.y + size.y};
            if (backdrop && *backdrop) {
                draw_list->AddImage(*backdrop, min, max);
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(34, 28, 22, 240));
            }
            const auto indent = 14.f * scale;
            const auto block = 6.f * scale;

            OptionsHeading("Elite skill locations");
            ImGui::Indent(indent);
            GwCheckBox::Draw("Show elite skill locations", &options.show_elite_skills);
            GwCheckBox::Draw("Missing", &options.elite_show_missing);
            GwCheckBox::Draw("Collected", &options.elite_show_collected);
            ImGui::Unindent(indent);

            ImGui::Dummy({1.f, block});
            OptionsHeading("Professions");
            ImGui::Indent(indent);
            const auto column = ImGui::GetCursorPosX() + GwCheckBox::Width("Elementalist") + 18.f * scale;
            for (size_t i = 0; i < std::size(profession_names); i++) {
                if (i % 2) {
                    ImGui::SameLine(column);
                }
                GwCheckBox::Draw(profession_names[i], &options.elite_professions[i]);
            }
            ImGui::Dummy({1.f, block});
            ImGui::PushFont(Fonts::Quest(), 0.f);
            if (ImGui::Button("All")) {
                options.elite_professions.fill(true);
            }
            ImGui::SameLine();
            if (ImGui::Button("None")) {
                options.elite_professions.fill(false);
            }
            ImGui::Unindent(indent);
            ImGui::Dummy({1.f, block});
            ImGui::TextColored({0.67f, 0.66f, 0.62f, 1.f}, "Only bosses on the continent on show.");
            ImGui::PopFont();
        }
        ImGui::End();
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(6);
    }
} // namespace

bool Features::HidesForWorldMap()
{
    return options.hide_interface;
}

void WorldCompletion::Init()
{
    for (const auto message : {GW::UI::UIMessage::kLogout, GW::UI::UIMessage::kMapLoaded})
        GW::UI::RegisterUIMessageCallback(&hall_session, message, OnHallSession);
    Settings::Register("World Completion", &options);
    CompanionWindow::RegisterPage("World Completion", ICON_FA_GLOBE, "Your progress, on the world map", [this] { DrawPage(); }, 16.f);
}

void WorldCompletion::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&hall_session);
}

bool WorldCompletion::HallEnabled()
{
    return options.visible && options.show_hall_of_monuments;
}

void WorldCompletion::Update(float)
{
    HallOfMonuments::Update(HallEnabled());
}

void WorldCompletion::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    GameTooltip::BlockOverMarker(false);
    if (!GW::UI::GetIsWorldMapShowing()) {
        return;
    }
    const auto context = GW::Map::GetWorldMapContext();
    if (!context) {
        return;
    }
    const auto frame = GW::UI::GetFrameById(context->frame_id);
    const auto root = GW::UI::GetRootFrame();
    if (!(frame && root && frame->IsCreated() && frame->IsVisible())) {
        return;
    }
    const auto draw_list = ImGui::GetBackgroundDrawList();
    ImVec2 dungeon_at{};
    const auto dungeon = DrawDungeons(draw_list, context->continent, dungeon_at);
    const bool told = options.show_elite_skills && DrawEliteSkills(draw_list, context->continent);
    if (dungeon) {
        // the game's own tooltip for its marker underneath is kept away
        GameTooltip::BlockOverMarker(true);
        if (!told) {
            DungeonTooltip(*dungeon, dungeon_at);
        }
    }
    if (options.visible) {
        Refresh();
        if (catalogue_built) {
            const auto top_left = frame->position.GetContentTopLeft(root);
            // the reference is measured in its own pixels; this is how many of ours one of them is
            const auto u = ImGui::GetIO().DisplaySize.y / 1080.f * options.size * 1.25f;
            const auto scale = u / 1.25f;
            ImVec2 at{top_left.x + options.offset_x * scale, top_left.y + options.offset_y * scale};
            const auto hom = HallOfMonuments::Get();
            const auto* hom_stats = options.show_hall_of_monuments ? &hom : nullptr;
            const auto height = DrawPanel(draw_list, at, u, "World Completion", "gw2/completion/world_medal.png", world, "the world", hom_stats);
            if (options.show_continent) {
                const auto found = by_continent.find(static_cast<uint32_t>(context->continent));
                if (found != by_continent.end()) {
                    at.y += height + std::round(22.f * u);
                    const auto name = std::format("{} Completion", ContinentName(context->continent));
                    DrawPanel(draw_list, at, u, name.c_str(), nullptr, found->second, ContinentName(context->continent));
                }
            }
        }
    }
    DrawEliteSettings();
}

void WorldCompletion::DrawPage()
{
    using namespace GwUi;
    BeginCard("World completion", ICON_FA_GLOBE);
    Toggle("Show it on the world map", &options.visible, "A panel in the top left corner of the world map, as Guild Wars 2 has: how far along you are.");
    Toggle("Hall of Monuments", &options.show_hall_of_monuments, "Account progress for the world map and Achievements. Only your character name is sent to hom.guildwars2.com.");
    Toggle("Dungeons", &options.show_dungeons, "Every dungeon marked clearly on the world map, with the minimap's icon.");
    Toggle("Elite skill locations", &options.show_elite_skills, "Elite skill bosses on the world map, with profession and collected filters in the bottom-left panel.");
    Toggle("Panel for the continent on show", &options.show_continent, "Under the first, for Tyria, Cantha, Elona or the Battle Isles, whichever the map is showing.");
    Toggle("Clear the screen for the map", &options.hide_interface, "While the world map is open, the unit frames, pet bar, action bar, minimap, damage meter, target frame and experience bar step aside. The quest tracker stays.");
    SliderFloat("Size", &options.size, 0.6f, 2.f, "%.2f");
    SliderFloat("Distance from the left", &options.offset_x, 0.f, 600.f, "%.0f px");
    SliderFloat("Distance from the top", &options.offset_y, 0.f, 400.f, "%.0f px");
    Note("Missions, cities and outposts unlocked, areas vanquished, skills and elite skills captured, mission bonus objectives, as the game reports them for your character. It refreshes once a second.");
    EndCard();
}
