#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/MapContext.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Fonts.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "WorldCompletion.h"

namespace {
    WorldCompletion::Options options;

    enum Category { Missions, Cities, Vanquishes, EliteSkills, Bonuses, CategoryCount };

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
        {"Elite skills", "Elite skills captured", "gw2/completion/hero_point.png"},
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
            if (!skill || !skill->IsElite() || !skill->IsPlayable() || skill->IsPvP() || skill->IsPvE() || skill->profession == static_cast<GW::Constants::ProfessionByte>(0)) {
                continue;
            }
            auto continent = GW::Continent::Kryta;
            if (skill->campaign == GW::Constants::Campaign::Factions) {
                continent = GW::Continent::Cantha;
            }
            else if (skill->campaign == GW::Constants::Campaign::Nightfall) {
                continent = GW::Continent::Elona;
            }
            catalogue[EliteSkills].push_back({id, continent});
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
                Log::Log("world completion: continent %u missions %u/%u cities %u/%u vanquishes %u/%u elite skills %u/%u bonuses %u/%u", continent, counts.done[Missions], counts.total[Missions],
                         counts.done[Cities], counts.total[Cities], counts.done[Vanquishes], counts.total[Vanquishes], counts.done[EliteSkills], counts.total[EliteSkills], counts.done[Bonuses], counts.total[Bonuses]);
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

    // One panel, laid out as in Guild Wars 2's: a heading, a flat progress bar with the medal over its end, and five rows
    // of an icon and a number. Measured on the original, in units `u` of its pixels. Returns the panel's height.
    float DrawPanel(ImDrawList* draw_list, const ImVec2& min, const float u, const char* title, const char* medal_asset, const Counts& counts, const char* where)
    {
        static IDirect3DTexture9** backdrop = nullptr;
        if (!backdrop) {
            backdrop = Textures::FromAsset("gw2/completion/backdrop.png");
        }
        const auto width = std::round(158.f * u);
        const auto height = std::round(158.f * u);
        const ImVec2 max{min.x + width, min.y + height};
        const auto font = Fonts::Quest();

        // dark painted slate with a ragged edge; the map still shows through a little
        if (backdrop && *backdrop) {
            const auto bleed = std::round(5.f * u);
            draw_list->AddImage(*backdrop, {min.x - bleed, min.y - bleed}, {max.x + bleed, max.y + bleed}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 222));
        }
        else {
            draw_list->AddRectFilled(min, max, IM_COL32(24, 32, 38, 220));
        }

        const auto left = min.x + std::round(19.f * u);
        const auto title_size = 9.2f * u;
        Text(draw_list, font, title_size, {left, min.y + std::round(18.f * u)}, IM_COL32(232, 218, 178, 255), title);

        // the bar: dark, with an orange fill that ends in a pale tip, and a pale tick at the start when it is empty
        const auto bar_width = std::round(102.f * u);
        const auto bar_height = std::round(18.f * u);
        const ImVec2 bar_min{left, min.y + std::round(31.f * u)};
        const ImVec2 bar_max{bar_min.x + bar_width, bar_min.y + bar_height};
        draw_list->AddRectFilled(bar_min, bar_max, IM_COL32(24, 30, 36, 238));
        const auto fraction = std::clamp(counts.Fraction(), 0.f, 1.f);
        const auto fill = std::max(std::round(2.f * u), bar_width * fraction);
        const ImU32 start = IM_COL32(230, 144, 24, 255);
        const ImU32 tip = IM_COL32(252, 218, 156, 255);
        if (fraction > 0.f) {
            draw_list->AddRectFilledMultiColor(bar_min, {bar_min.x + fill, bar_max.y}, start, tip, tip, start);
        }
        else {
            draw_list->AddRectFilled(bar_min, {bar_min.x + fill, bar_max.y}, IM_COL32(236, 226, 200, 255));
        }
        draw_list->AddRect(bar_min, bar_max, IM_COL32(8, 10, 12, 255));
        char percent[16];
        snprintf(percent, sizeof(percent), "%.0f%%", std::floor(fraction * 100.f));
        const auto percent_size = 7.2f * u;
        const auto percent_width = font->CalcTextSizeA(percent_size, FLT_MAX, 0.f, percent).x;
        Text(draw_list, font, percent_size, {bar_min.x + (bar_width - percent_width) / 2.f, bar_min.y + (bar_height - percent_size) / 2.f - 0.5f * u}, IM_COL32(240, 236, 226, 255), percent);

        // the medal sits over the end of the bar and reaches above it
        if (medal_asset) {
            if (const auto medal = Textures::FromAsset(medal_asset); medal && *medal) {
                const auto size = std::round(42.f * u);
                const ImVec2 at{min.x + std::round(100.f * u), min.y + std::round(15.f * u)};
                draw_list->AddImage(*medal, at, {at.x + size, at.y + size});
            }
        }

        // the rows
        const auto row = std::round(19.f * u);
        const auto first = min.y + std::round(50.f * u);
        for (size_t i = 0; i < CategoryCount; i++) {
            const ImVec2 row_min{left - std::round(4.f * u), first + row * static_cast<float>(i)};
            const ImVec2 row_max{max.x - std::round(10.f * u), row_min.y + row};
            const auto icon_size = std::round(16.f * u);
            if (const auto icon = Textures::FromAsset(descriptions[i].asset); icon && *icon) {
                const ImVec2 at{left, row_min.y + (row - icon_size) / 2.f};
                draw_list->AddImage(*icon, at, {at.x + icon_size, at.y + icon_size});
            }
            const bool finished = counts.total[i] > 0 && counts.done[i] >= counts.total[i];
            char numbers[32];
            snprintf(numbers, sizeof(numbers), "%u/%u", counts.done[i], counts.total[i]);
            const auto text_size = 8.7f * u;
            Text(draw_list, font, text_size, {min.x + std::round(48.f * u), row_min.y + (row - text_size) / 2.f - 0.5f * u}, finished ? IM_COL32(246, 212, 110, 255) : IM_COL32(240, 236, 226, 255), numbers);
            if (ImGui::IsMouseHoveringRect(row_min, row_max, false)) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 224));
                ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(157, 157, 157, 255));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
                ImGui::BeginTooltip();
                ImGui::TextColored({0.96f, 0.84f, 0.45f, 1.f}, "%s", descriptions[i].tooltip);
                ImGui::Text("%u of %u in %s", counts.done[i], counts.total[i], where);
                ImGui::EndTooltip();
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }
        }
        return height;
    }
} // namespace

bool Features::HidesForWorldMap()
{
    return options.hide_interface;
}

void WorldCompletion::Init()
{
    Settings::Register("World Completion", &options);
    CompanionWindow::RegisterPage("World Completion", ICON_FA_GLOBE, "Your progress, on the world map", [this] { DrawPage(); }, 16.f);
}

void WorldCompletion::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    if (!options.visible || !GW::UI::GetIsWorldMapShowing()) {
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
    Refresh();
    if (!catalogue_built) {
        return;
    }
    const auto top_left = frame->position.GetContentTopLeft(root);
    // the reference is measured in its own pixels; this is how many of ours one of them is
    const auto u = ImGui::GetIO().DisplaySize.y / 1080.f * options.size * 1.25f;
    const auto scale = u / 1.25f;
    const auto draw_list = ImGui::GetBackgroundDrawList();
    ImVec2 at{top_left.x + options.offset_x * scale, top_left.y + options.offset_y * scale};
    const auto height = DrawPanel(draw_list, at, u, "World Completion", "gw2/completion/medal.png", world, "the world");
    if (options.show_continent) {
        const auto found = by_continent.find(static_cast<uint32_t>(context->continent));
        if (found != by_continent.end()) {
            at.y += height + std::round(30.f * u);
            const auto name = std::format("{} Completion", ContinentName(context->continent));
            DrawPanel(draw_list, at, u, name.c_str(), nullptr, found->second, ContinentName(context->continent));
        }
    }
}

void WorldCompletion::DrawPage()
{
    using namespace GwUi;
    BeginCard("World completion", ICON_FA_GLOBE);
    Toggle("Show it on the world map", &options.visible, "A panel in the top left corner of the world map, as Guild Wars 2 has: how far along you are.");
    Toggle("Panel for the continent on show", &options.show_continent, "Under the first, for Tyria, Cantha, Elona or the Battle Isles, whichever the map is showing.");
    Toggle("Clear the screen for the map", &options.hide_interface, "While the world map is open, the unit frames, pet bar, action bar, minimap, damage meter, target frame and experience bar step aside. The quest tracker stays.");
    SliderFloat("Size", &options.size, 0.6f, 2.f, "%.2f");
    SliderFloat("Distance from the left", &options.offset_x, 0.f, 600.f, "%.0f px");
    SliderFloat("Distance from the top", &options.offset_y, 0.f, 400.f, "%.0f px");
    Note("Missions, cities and outposts unlocked, areas vanquished, elite skills captured and mission bonus objectives, as the game reports them for your character. It refreshes once a second.");
    EndCard();
}
