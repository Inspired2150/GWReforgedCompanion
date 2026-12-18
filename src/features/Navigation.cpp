#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../core/GwTooltip.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Context/MapContext.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/QuestGuard.h"
#include "../core/QuestHints.h"
#include "../core/QuestMarkers.h"
#include "../core/GameData.h"
#include "../core/Input.h"
#include "../core/MapGrid.h"
#include "../core/MapIcons.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "../core/Worker.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "Navigation.h"
#include "NavigationTrail.h"
#include "QuestTracker.h"

namespace {
    Navigation::Options options;

    std::mutex mutex;
    bool has_custom = false;
    GW::Vec2f custom_world{};
    GW::Constants::MapID custom_map = GW::Constants::MapID::None;
    bool custom_overrides_quest = false;
    GW::Constants::QuestID custom_quest_snapshot = GW::Constants::QuestID::None;

    // the route in use, and what it was worked out for
    std::vector<ImVec2> route;
    bool route_failed = false;
    bool calculating = false;
    bool route_leaves_map = false;
    int route_zones = 0;
    GW::Constants::MapID route_goal_map = GW::Constants::MapID::None;
    GW::Constants::QuestID route_quest_id = GW::Constants::QuestID::None;
    bool restored_marker = false;
    ImVec2 route_origin{};
    ImVec2 route_goal{};
    uint32_t route_grid_version = 0;
    uint64_t job_id = 0;
    clock_t last_request = 0;

    struct DetailedWorldRoute {
        bool building = false;
        bool ready = false;
        uint64_t key = 0;
        std::vector<GW::Constants::MapID> path;
        size_t index = 0;
        GW::Vec2f entry{};
        std::vector<GW::Vec2f> points;
        std::vector<size_t> breaks;
        std::vector<GW::Constants::MapID> break_maps; // the zone each leg of points is in
        std::vector<char> break_guessed;              // a leg with no data on the ground to follow: a straight line, drawn dotted
    };

    DetailedWorldRoute detailed_world;

    struct Destination {
        bool valid = false;
        bool is_quest = false;
        bool other_continent = false; // on another continent and no boat to lead you to
        bool sail = false;            // heading for the boat to another continent
        GW::Continent sail_to{};      // the continent the real destination is on
        GW::Constants::MapID map = GW::Constants::MapID::None;
        GW::Vec2f world{};
    };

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
                return "the Battle Isles";
            case GW::Continent::RealmOfTorment:
                return "the Realm of Torment";
            default:
                return "another continent";
        }
    }

    // The boat icons on the world map are pseudo maps of their own, one on each continent.
    struct Boat {
        bool found = false;
        GW::Constants::MapID map = GW::Constants::MapID::None;
        GW::Vec2f world{};
    };

    Boat BoatOn(const GW::Continent continent)
    {
        static std::map<uint32_t, Boat> cache;
        const auto cached = cache.find(static_cast<uint32_t>(continent));
        if (cached != cache.end()) {
            return cached->second;
        }
        Boat boat;
        for (const auto icon : {GW::Constants::MapID::Travel_Tyria, GW::Constants::MapID::Travel_Cantha, GW::Constants::MapID::Travel_Elona, GW::Constants::MapID::Travel_Battle_Isles}) {
            const auto area = GW::Map::GetMapInfo(icon);
            if (!area || area->continent != continent || (area->x == 0 && area->y == 0)) {
                continue;
            }
            boat.world = {static_cast<float>(area->x), static_cast<float>(area->y)};
            if (WorldMap::NearestMap(boat.world, continent, boat.map)) {
                boat.found = true;
            }
            break;
        }
        if (boat.found) {
            cache[static_cast<uint32_t>(continent)] = boat;
        }
        return boat;
    }

    // A destination on another continent cannot be walked to: lead to the boat that sails there instead.
    void Finish(Destination& destination)
    {
        destination.other_continent = false;
        if (!destination.valid || destination.map == GW::Constants::MapID::None || WorldMap::SameContinent(destination.map, GW::Map::GetMapID())) {
            return;
        }
        const auto here = GW::Map::GetMapInfo(GW::Map::GetMapID());
        const auto there = GW::Map::GetMapInfo(destination.map);
        if (here && there) {
            if (const auto boat = BoatOn(here->continent); boat.found) {
                destination.sail = true;
                destination.sail_to = there->continent;
                destination.map = boat.map;
                destination.world = boat.world;
                return;
            }
        }
        destination.other_continent = true;
    }

    Destination ResolveDestination();

    Destination CurrentDestination()
    {
        auto destination = ResolveDestination();
        Finish(destination);
        return destination;
    }

    Destination ResolveDestination()
    {
        Destination destination;
        const auto active = QuestGuard::ActiveQuest();
        const bool marker_finite = active && std::isfinite(active->marker.x) && std::isfinite(active->marker.y);
        const bool quest_available = options.follow_quest && active && (marker_finite || active->map_to != GW::Constants::MapID::None);
        if (has_custom && (!quest_available || (custom_overrides_quest && custom_quest_snapshot == QuestGuard::ActiveQuestId()))) {
            destination.valid = custom_map != GW::Constants::MapID::None;
            destination.map = custom_map;
            destination.world = custom_world;
            return destination;
        }
        if (quest_available) {
            destination.is_quest = true;
            destination.map = active->map_to != GW::Constants::MapID::None ? active->map_to : GW::Map::GetMapID();
            bool found = false;
            if (!marker_finite && destination.map == GW::Map::GetMapID()) {
                // the game gives no marker here, but the objective may name the way: a portal of this area
                const auto here = GameData::MapName(destination.map);
                GW::Vec2f portal{};
                bool exact = false;
                if (here && QuestHints::PortalFor(QuestTracker::ActiveObjectiveText(), here->string(), portal)) {
                    found = WorldMap::PositionOnWorldMap(destination.map, portal, destination.world, exact);
                    destination.valid = found;
                    if (found) {
                        return destination;
                    }
                }
            }
            if (marker_finite) {
                bool exact = false;
                found = WorldMap::PositionOnWorldMap(destination.map, {active->marker.x, active->marker.y}, destination.world, exact);
            }
            if (!found) {
                // the game gives no marker for it now, but it has been seen to lead somewhere
                // Where it has pointed before: of those on this map the newest that you can walk to from here, since a map like the
                // Domain of Anguish is in sections shut off from each other and the newest may be in one you are not in
                const auto places = QuestMarkers::Remembered(active->quest_id);
                const auto grid = MapGrid::Current();
                const auto on_reachable_ground = [&grid](const GW::Vec2f& at) {
                    if (!grid || grid->cell <= 0.f) {
                        return false;
                    }
                    const int x = static_cast<int>((at.x - grid->min_x) / grid->cell), y = static_cast<int>((at.y - grid->min_y) / grid->cell);
                    for (int dy = -1; dy <= 1; dy++) {
                        for (int dx = -1; dx <= 1; dx++) {
                            if (grid->Walkable(x + dx, y + dy) && grid->walkable[static_cast<size_t>(y + dy) * grid->width + x + dx] == 1) {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                const QuestMarkers::Place* chosen = nullptr;
                for (const auto& place : places) {
                    if (place.map == GW::Map::GetMapID() && on_reachable_ground(place.position)) {
                        chosen = &place;
                        break;
                    }
                }
                if (!chosen) {
                    // on another map, any place will do; on this one a place you cannot walk to is no use
                    for (const auto& place : places) {
                        if (place.map != GW::Map::GetMapID()) {
                            chosen = &place;
                            break;
                        }
                    }
                }
                bool exact = false;
                if (chosen && WorldMap::PositionOnWorldMap(chosen->map, chosen->position, destination.world, exact)) {
                    destination.map = chosen->map;
                    found = true;
                }
            }
            if (!found && destination.map != GW::Map::GetMapID()) {
                found = WorldMap::MarkerPosition(destination.map, destination.world);
            }
            destination.valid = found;
            return destination;
        }
        if (has_custom) {
            destination.valid = custom_map != GW::Constants::MapID::None;
            destination.map = custom_map;
            destination.world = custom_world;
        }
        return destination;
    }

    constexpr float OFF_ROUTE = 120.f; // farther from the line than this and it is worked out again

    // The stretch of the route you are on, and how far off it you are: following from the start, the first stretch you
    // are close to and the ones after it for as long as they only get closer
    std::pair<size_t, float> StretchAt(const std::vector<ImVec2>& points, const ImVec2& here)
    {
        const auto away = [&](const size_t i) {
            const auto a = points[i];
            const auto b = points[i + 1];
            const auto dx = b.x - a.x, dy = b.y - a.y;
            const auto length_squared = dx * dx + dy * dy;
            const auto t = length_squared > 0.f ? std::clamp(((here.x - a.x) * dx + (here.y - a.y) * dy) / length_squared, 0.f, 1.f) : 0.f;
            return std::hypot(here.x - (a.x + dx * t), here.y - (a.y + dy * t));
        };
        std::pair<size_t, float> nearest{0, FLT_MAX};
        for (size_t i = 0; i + 1 < points.size(); i++) {
            auto distance = away(i);
            if (distance < nearest.second) {
                nearest = {i, distance};
            }
            if (distance <= OFF_ROUTE) {
                while (i + 2 < points.size() && away(i + 1) <= distance) {
                    distance = away(++i);
                }
                return {i, distance};
            }
        }
        // off the line altogether: keep to its start until it has been worked out again
        return {0, nearest.second};
    }

    // What the last route was worked out from, written out so that a wrong one can be looked at
    void KeepForLooking(const MapGrid::Grid& grid, const ImVec2& from, const int plane, const ImVec2& to, const std::vector<ImVec2>& found)
    {
        static ImVec2 last_to{};
        if (!grid.mesh || std::hypot(to.x - last_to.x, to.y - last_to.y) < 10.f) {
            return;
        }
        last_to = to;
        FILE* file = nullptr;
        if (_wfopen_s(&file, (Paths::Data() / L"nav_debug.txt").c_str(), L"w") != 0 || !file) {
            return;
        }
        fprintf(file, "m %u\n", static_cast<unsigned>(grid.map_id));
        for (size_t i = 0; i < grid.mesh->trapezoids.size(); i++) {
            const auto& t = grid.mesh->trapezoids[i];
            fprintf(file, "t %.1f %.1f %.1f %.1f %.1f %.1f %d %d\n", t.xtl, t.xtr, t.yt, t.xbl, t.xbr, t.yb, t.plane, static_cast<int>(grid.reachable[i]));
            for (const auto& link : grid.mesh->links[i]) {
                fprintf(file, "l %zu %d\n", i, link.to);
            }
        }
        for (size_t i = 0; i < grid.closed.size(); i++) {
            if (grid.closed[i]) {
                fprintf(file, "c %zu\n", i);
            }
        }
        fprintf(file, "p %.1f %.1f %d\ng %.1f %.1f\n", from.x, from.y, plane, to.x, to.y);
        for (const auto& point : found) {
            fprintf(file, "r %.1f %.1f\n", point.x, point.y);
        }
        fclose(file);
    }

    float Length(const std::vector<ImVec2>& points, const ImVec2& from)
    {
        float length = 0.f;
        auto previous = from;
        for (const auto& point : points) {
            length += std::hypot(point.x - previous.x, point.y - previous.y);
            previous = point;
        }
        return length;
    }

    bool NextPortalOnThisMap(const Destination& destination, GW::Vec2f& game, GW::Constants::MapID& next_map, bool& leaves_map, int& zones)
    {
        leaves_map = false;
        zones = 0;
        next_map = GW::Constants::MapID::None;
        if (!destination.valid || destination.map == GW::Map::GetMapID()) {
            return false;
        }
        const auto path = WorldMap::FindMapPath(GW::Map::GetMapID(), destination.map);
        if (path.size() < 2) {
            return false;
        }
        next_map = path[1];
        std::vector<GW::Vec2f> portals;
        if (!WorldMap::PortalPositions(path[0], path[1], portals)) {
            return false;
        }
        const auto player = GW::Agents::GetControlledCharacter();
        if (!player) {
            return false;
        }
        auto nearest = portals.front();
        auto best = FLT_MAX;
        for (const auto& portal : portals) {
            const auto distance = (portal.x - player->pos.x) * (portal.x - player->pos.x) + (portal.y - player->pos.y) * (portal.y - player->pos.y);
            if (distance < best) {
                best = distance;
                nearest = portal;
            }
        }
        game = nearest;
        leaves_map = true;
        zones = static_cast<int>(path.size()) - 1;
        return true;
    }

    // The walkable grid of a map on the route. Maps you stand on come from the game; the others are read from the
    // game archive in the background (Pending until then).
    MapGrid::LoadState GridForMap(const GW::Constants::MapID map_id, std::shared_ptr<const MapGrid::Grid>& grid)
    {
        if (map_id == GW::Map::GetMapID()) {
            grid = MapGrid::Current();
            return grid ? MapGrid::LoadState::Ready : MapGrid::LoadState::Failed;
        }
        return MapGrid::ForMap(map_id, WorldMap::FileId(map_id), grid);
    }

    // `walk_from` is where the walk on `from` starts: of several ways between a town and the area round it, the one closest to it is taken
    bool ConnectionPair(const GW::Constants::MapID from, const GW::Constants::MapID to, GW::Vec2f& exit, GW::Vec2f& entry, const GW::Vec2f* walk_from = nullptr)
    {
        bool found = false;
        float best = FLT_MAX;
        bool shared_chosen = false;
        for (const auto& connection : WorldMap::Connections()) {
            if (connection.no_position) {
                continue;
            }
            const bool forward = connection.from == from && connection.to == to;
            const bool backward = !connection.one_way && connection.from == to && connection.to == from;
            if (!forward && !backward) {
                continue;
            }
            // a town and the area round it are one place: where they share coordinates is the way from one to the other, and any other connection
            // between them (a one-way one at the far side of the area, say) is not
            const bool shared = connection.from_game.x == connection.to_game.x && connection.from_game.y == connection.to_game.y;
            const auto here = forward ? connection.from_game : connection.to_game;
            const auto distance = walk_from ? std::hypot(here.x - walk_from->x, here.y - walk_from->y) : 0.f;
            if (found && (!shared_chosen && !shared)) {
                continue;
            }
            if (found && shared_chosen && (!shared || distance >= best)) {
                continue;
            }
            if (found && !shared_chosen && shared) {
                best = FLT_MAX; // a shared one beats any other
            }
            exit = here;
            entry = forward ? connection.to_game : connection.from_game;
            found = true;
            shared_chosen = shared;
            best = std::min(best, distance);
        }
        return found;
    }

    // The route over the world map ends where a dungeon begins: inside it there is no walk to draw there
    std::vector<GW::Constants::MapID> UntilDungeon(std::vector<GW::Constants::MapID> path)
    {
        for (size_t i = 1; i < path.size(); i++) {
            const auto info = GW::Map::GetMapInfo(path[i]);
            if (info && info->type == GW::RegionType::Dungeon) {
                path.resize(i + 1);
                break;
            }
        }
        return path;
    }

    uint64_t DetailedKey(const std::vector<GW::Constants::MapID>& path, const Destination& destination, const GW::Constants::MapID current_map)
    {
        uint64_t hash = 1469598103934665603ull;
        const auto add = [&hash](const uint64_t value) {
            hash ^= value;
            hash *= 1099511628211ull;
        };
        add(static_cast<uint64_t>(current_map));
        add(static_cast<uint64_t>(destination.map));
        add(static_cast<uint64_t>(std::llround(destination.world.x * 10.f)));
        add(static_cast<uint64_t>(std::llround(destination.world.y * 10.f)));
        for (const auto map : path) {
            add(static_cast<uint64_t>(map));
        }
        return hash;
    }

    void UpdateDetailedWorldRoute()
    {
        if (!GW::UI::GetIsWorldMapShowing()) {
            return;
        }
        const auto destination = CurrentDestination();
        const auto player = GW::Agents::GetControlledCharacter();
        if (!destination.valid || destination.other_continent || !player) {
            return;
        }
        const auto path = UntilDungeon(WorldMap::FindMapPath(GW::Map::GetMapID(), destination.map));
        if (path.size() < 2) {
            detailed_world.ready = false;
            detailed_world.building = false;
            return;
        }
        const auto key = DetailedKey(path, destination, GW::Map::GetMapID());
        if (detailed_world.key != key) {
            detailed_world = {};
            detailed_world.building = true;
            detailed_world.key = key;
            detailed_world.path = path;
            detailed_world.entry = {player->pos.x, player->pos.y};
        }
        if (detailed_world.ready || detailed_world.index >= detailed_world.path.size()) {
            return;
        }

        const auto index = detailed_world.index;
        const auto last_info = GW::Map::GetMapInfo(detailed_world.path[index]);
        if (index + 1 >= detailed_world.path.size() && (WorldMap::IsPoint(detailed_world.path[index]) || (last_info && last_info->type == GW::RegionType::Dungeon)) && detailed_world.path[index] != GW::Map::GetMapID()) {
            // the last zone is a town: the world map shows it as its icon, which the line already reaches
            detailed_world.index++;
            detailed_world.building = false;
            detailed_world.ready = true;
            return;
        }
        GW::Vec2f exit{};
        GW::Vec2f next_entry{};
        if (index + 1 < detailed_world.path.size()) {
            const GW::Vec2f walk_start{detailed_world.entry.x, detailed_world.entry.y};
            if (!ConnectionPair(detailed_world.path[index], detailed_world.path[index + 1], exit, next_entry, &walk_start)) {
                detailed_world.index++;
                if (detailed_world.index >= detailed_world.path.size()) {
                    detailed_world.building = false;
                    detailed_world.ready = detailed_world.points.size() >= 2;
                }
                return;
            }
        }
        if (index + 1 >= detailed_world.path.size()) {
            if (!WorldMap::WorldToGame(destination.map, destination.world, exit)) {
                detailed_world.index++;
                detailed_world.building = false;
                detailed_world.ready = detailed_world.points.size() >= 2;
                return;
            }
        }

        if (index > 0 && WorldMap::IsPoint(detailed_world.path[index])) {
            // a town on the way is a single point on the world map, so the walk through it is not drawn there: the line
            // reaches the town and carries on from its other exit
            detailed_world.entry = next_entry;
            detailed_world.index++;
            if (detailed_world.index >= detailed_world.path.size()) {
                detailed_world.building = false;
                detailed_world.ready = true;
            }
            return;
        }
        std::vector<ImVec2> local_route;
        std::shared_ptr<const MapGrid::Grid> grid;
        const auto state = GridForMap(detailed_world.path[index], grid);
        if (state == MapGrid::LoadState::Pending) {
            return; // asked again next frame
        }
        if (grid) {
            MapGrid::FindRoute(*grid, {detailed_world.entry.x, detailed_world.entry.y}, {exit.x, exit.y}, local_route, -1, !grid->mesh);
        }
        Log::Log("world route: map %u route=%zu entry=%.0f,%.0f exit=%.0f,%.0f", static_cast<unsigned>(detailed_world.path[index]), local_route.size(), detailed_world.entry.x, detailed_world.entry.y, exit.x, exit.y);
        const bool guessed = local_route.size() < 2;
        if (guessed) {
            local_route = {{detailed_world.entry.x, detailed_world.entry.y}, {exit.x, exit.y}};
        }
        for (const auto& point : local_route) {
            GW::Vec2f world;
            if (WorldMap::GameToWorld(detailed_world.path[index], {point.x, point.y}, world)) {
                detailed_world.points.push_back(world);
            }
        }
        detailed_world.breaks.push_back(detailed_world.points.size());
        detailed_world.break_maps.push_back(detailed_world.path[index]);
        detailed_world.break_guessed.push_back(guessed ? 1 : 0);
        detailed_world.entry = next_entry;
        detailed_world.index++;
        if (detailed_world.index >= detailed_world.path.size()) {
            detailed_world.building = false;
            detailed_world.ready = true;
            Log::Log("world route: %zu points for %zu zones", detailed_world.points.size(), detailed_world.path.size());
        }
    }

    struct WorldMapView {
        ImVec2 screen_min{};
        ImVec2 screen_max{};
        GW::Vec2f world_min{};
        GW::Vec2f span{};
        GW::Continent continent{};
        float scale_x = 1.f;
        float scale_y = 1.f;
        bool valid = false;

        [[nodiscard]] ImVec2 ToScreen(const GW::Vec2f& world) const
        {
            return {screen_min.x + (world.x - world_min.x) * scale_x, screen_min.y + (world.y - world_min.y) * scale_y};
        }

        [[nodiscard]] GW::Vec2f ToWorld(const ImVec2& screen) const
        {
            return {world_min.x + (screen.x - screen_min.x) / scale_x, world_min.y + (screen.y - screen_min.y) / scale_y};
        }
    };

    bool CurrentWorldMapView(WorldMapView& view)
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
        const auto top_left = frame->position.GetContentTopLeft(root);
        const auto bottom_right = frame->position.GetContentBottomRight(root);
        view.span = {context->bottom_right.x - context->top_left.x, context->bottom_right.y - context->top_left.y};
        if (!(view.span.x > 0.f) || !(view.span.y > 0.f) || bottom_right.x <= top_left.x || bottom_right.y <= top_left.y) {
            return false;
        }
        view.screen_min = {top_left.x, top_left.y};
        view.screen_max = {bottom_right.x, bottom_right.y};
        view.world_min = context->top_left;
        view.continent = context->continent;
        view.scale_x = (bottom_right.x - top_left.x) / view.span.x;
        view.scale_y = (bottom_right.y - top_left.y) / view.span.y;
        view.valid = true;
        return true;
    }

    bool PortalLine(const GW::Constants::MapID from, const GW::Constants::MapID to, GW::Vec2f& a, GW::Vec2f& b)
    {
        for (const auto& connection : WorldMap::Connections()) {
            if (connection.no_position) {
                continue;
            }
            GW::Vec2f first, second;
            if (connection.from == from && connection.to == to) {
                first = connection.from_world;
                second = connection.to_world;
            }
            else if (!connection.one_way && connection.from == to && connection.to == from) {
                first = connection.to_world;
                second = connection.from_world;
            }
            else {
                continue;
            }
            // connections without a position on the world map sit at 0, 0 and would draw a line to the corner
            if ((first.x == 0.f && first.y == 0.f) || (second.x == 0.f && second.y == 0.f)) {
                continue;
            }
            a = first;
            b = second;
            return true;
        }
        return false;
    }

    // The quest exclamation points drawn on the world map this frame, so they can be hovered and right-clicked.
    struct QuestIcon {
        ImVec2 at;
        float radius;
        GW::Constants::QuestID id;
    };
    std::vector<QuestIcon> quest_icons;
    GW::Constants::QuestID menu_quest = GW::Constants::QuestID::None;

    const QuestIcon* IconAt(const ImVec2& point)
    {
        const QuestIcon* best = nullptr;
        float best_distance = FLT_MAX;
        for (const auto& icon : quest_icons) {
            const auto distance = std::hypot(point.x - icon.at.x, point.y - icon.at.y);
            if (distance <= icon.radius + 3.f * GwUi::Scale() && distance <= best_distance) {
                best = &icon;
                best_distance = distance;
            }
        }
        return best;
    }

    // What a quest says, decoded from the game's strings the first time it is hovered
    struct QuestText {
        EncString name;
        const wchar_t* name_source = nullptr;
        std::wstring objectives_source;
        std::vector<std::unique_ptr<EncString>> objectives;
        std::vector<bool> completed;
        clock_t requested = 0;
    };
    std::map<uint32_t, std::unique_ptr<QuestText>> quest_texts;

    QuestText& TextFor(const GW::Quest& quest)
    {
        auto& slot = quest_texts[static_cast<uint32_t>(quest.quest_id)];
        if (!slot) {
            slot = std::make_unique<QuestText>();
        }
        if (slot->name_source != quest.name) {
            slot->name_source = quest.name;
            slot->name.reset(quest.name);
        }
        if (!quest.objectives) {
            if (clock() - slot->requested > 3 * CLOCKS_PER_SEC) {
                slot->requested = clock();
                QuestGuard::RequestInfo(&quest);
            }
            return *slot;
        }
        if (slot->objectives_source != quest.objectives) {
            slot->objectives_source = quest.objectives;
            slot->objectives.clear();
            slot->completed.clear();
            // one encoded string, one entry per objective
            const wchar_t* current = quest.objectives;
            while (current) {
                const wchar_t* next = wcschr(current, 0x2);
                const auto length = next ? static_cast<size_t>(next - current) : wcslen(current);
                auto encoded = std::wstring(current, length);
                const auto content_start = encoded.find(0x10a);
                if (content_start == std::wstring::npos) {
                    break;
                }
                encoded = encoded.substr(content_start + 1, encoded.size() - content_start - 2);
                slot->objectives.push_back(std::make_unique<EncString>(encoded.c_str()));
                slot->completed.push_back(*current == 0x2af5);
                current = next ? next + 1 : nullptr;
            }
        }
        return *slot;
    }

    void DrawQuestTooltip(const GW::Quest& quest, const bool active)
    {
        auto& text = TextFor(quest);
        GwTooltip::Begin();
        ImGui::PushTextWrapPos(330.f * GwTooltip::Scale());
        const auto& name = text.name.string();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(GwUi::kGold), "%s", name.empty() ? "Quest" : name.c_str());
        if (active) {
            ImGui::TextDisabled("Active quest");
        }
        if (quest.map_to != GW::Constants::MapID::None) {
            const auto& place = GameData::MapName(quest.map_to)->string();
            if (!place.empty()) {
                ImGui::TextDisabled("%s", place.c_str());
            }
        }
        ImGui::Separator();
        if (text.objectives.empty()) {
            ImGui::TextDisabled(quest.objectives ? "No objectives" : "Loading objectives...");
        }
        for (size_t i = 0; i < text.objectives.size(); i++) {
            const auto& line = text.objectives[i]->string();
            if (line.empty()) {
                continue;
            }
            if (text.completed[i]) {
                ImGui::TextDisabled("  %s  (done)", line.c_str());
            }
            else {
                ImGui::Text("-  %s", line.c_str());
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Right-click for options");
        ImGui::PopTextWrapPos();
        GwTooltip::End();
    }
} // namespace

Navigation::Options& Navigation::GetOptions()
{
    return options;
}

Navigation::State Navigation::Snapshot()
{
    State state;
    const auto destination = CurrentDestination();
    if (!destination.valid) {
        return state;
    }
    state.has_destination = true;
    state.is_quest = destination.is_quest;
    state.destination_map = destination.map;
    state.on_other_map = destination.map != GW::Map::GetMapID();
    state.other_continent = destination.other_continent;
    state.sail = destination.sail;
    state.sail_name = ContinentName(destination.sail_to);
    if (destination.other_continent) {
        return state;
    }
    if (state.on_other_map) {
        state.locked_map = WorldMap::LockedOnTheWay(GW::Map::GetMapID(), destination.map);
    }
    if (!state.on_other_map) {
        GW::Vec2f game;
        if (!WorldMap::WorldToGame(destination.map, destination.world, game)) {
            return state;
        }
        state.destination = {game.x, game.y};
    }
    std::scoped_lock lock(mutex);
    state.leaves_map = route_leaves_map;
    state.zones_away = route_zones;
    state.calculating = calculating;
    state.unreachable = route_failed && route.empty();
    state.pending = route.empty() && !route_failed && !calculating;
    const auto player = GW::Agents::GetControlledCharacter();
    if (player && route.size() >= 2) {
        const ImVec2 here{player->pos.x, player->pos.y};
        // drop the part of the route already walked: the stretch you are on is the first one you are still close to,
        // not the closest of all, which may lie across a wall where the way doubles back
        const auto first = StretchAt(route, here).first;
        state.route.push_back(here);
        for (size_t i = first + 1; i < route.size(); i++) {
            state.route.push_back(route[i]);
        }
        state.remaining = Length(std::vector<ImVec2>(state.route.begin() + 1, state.route.end()), here);
    }
    return state;
}

void Navigation::SetDestination(const ImVec2& position)
{
    GW::Vec2f world;
    if (!WorldMap::GameToWorld(GW::Map::GetMapID(), {position.x, position.y}, world)) {
        world = {position.x, position.y};
    }
    SetWorldDestination(world, GW::Map::GetMapID());
}

void Navigation::SetWorldDestination(const GW::Vec2f& world, const GW::Constants::MapID map_id)
{
    std::scoped_lock lock(mutex);
    has_custom = true;
    custom_world = world;
    custom_map = map_id;
    route.clear();
    route_failed = false;
    route_leaves_map = false;
    route_zones = 0;
    route_goal_map = GW::Constants::MapID::None;
    route_quest_id = GW::Constants::QuestID::None;
    route_grid_version = 0; // force a new route
    options.marker_saved = true;
    options.marker_world_x = world.x;
    options.marker_world_y = world.y;
    options.marker_map = static_cast<int>(map_id);
    custom_overrides_quest = true;
    custom_quest_snapshot = QuestGuard::ActiveQuestId();
}

bool Navigation::SetDestinationToTarget()
{
    const auto target = GW::Agents::GetTarget();
    if (!target) {
        return false;
    }
    SetDestination({target->pos.x, target->pos.y});
    return true;
}

void Navigation::Clear()
{
    std::scoped_lock lock(mutex);
    has_custom = false;
    route.clear();
    route_failed = false;
    route_goal_map = GW::Constants::MapID::None;
    route_quest_id = GW::Constants::QuestID::None;
    route_grid_version = 0;
    options.marker_saved = false;
    custom_overrides_quest = false;
    custom_quest_snapshot = GW::Constants::QuestID::None;
}

bool Navigation::HasCustomMarker()
{
    std::scoped_lock lock(mutex);
    return has_custom;
}

void Navigation::Init()
{
    Settings::Register("Navigation", &options);
    CompanionWindow::RegisterPage("Navigation", ICON_FA_ROUTE, "The line that leads you to your marker or quest", [this] { DrawPage(); }, 25.f);
    QuestTracker::SetDistanceProvider([](float& distance) {
        const auto state = Snapshot();
        if (!state.has_destination || !state.is_quest || state.leaves_map || state.remaining <= 0.f) {
            return false;
        }
        distance = state.remaining;
        return true;
    });
    QuestTracker::SetHeadingProvider([](float& x, float& y) {
        const auto state = Snapshot();
        if (!state.has_destination || !state.is_quest || (state.route.size() < 2 && state.on_other_map)) {
            return false;
        }
        // the end of the route: the quest marker, or the way out of this map towards it
        const auto target = state.route.size() < 2 ? state.destination : state.route.back();
        x = target.x;
        y = target.y;
        return true;
    });
}

void Navigation::Shutdown()
{
    QuestTracker::SetDistanceProvider(nullptr);
    QuestTracker::SetHeadingProvider(nullptr);
    std::scoped_lock lock(mutex);
    route.clear();
}

void Navigation::Update(float)
{
    if (!restored_marker) {
        restored_marker = true;
        std::scoped_lock lock(mutex);
        if (options.marker_saved && !has_custom) {
            has_custom = true;
            custom_world = {options.marker_world_x, options.marker_world_y};
            custom_map = static_cast<GW::Constants::MapID>(options.marker_map);
            custom_overrides_quest = false;
        }
    }
    MapGrid::Update();
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    UpdateDetailedWorldRoute();
    const auto destination = CurrentDestination();
    const auto player = GW::Agents::GetControlledCharacter();
    if (!destination.valid || destination.other_continent || !player) {
        if (!destination.valid || destination.other_continent) {
            std::scoped_lock lock(mutex);
            route.clear();
            route_failed = false;
            route_leaves_map = false;
            route_zones = 0;
            route_goal_map = GW::Constants::MapID::None;
        }
        return;
    }

    GW::Vec2f goal_game{};
    bool leaves_map = false;
    int zones = 0;
    auto goal_map = destination.map;
    if (destination.map == GW::Map::GetMapID()) {
        if (!WorldMap::WorldToGame(destination.map, destination.world, goal_game)) {
            return;
        }
    }
    else {
        GW::Constants::MapID next_map = GW::Constants::MapID::None;
        if (!NextPortalOnThisMap(destination, goal_game, next_map, leaves_map, zones)) {
            std::scoped_lock lock(mutex);
            route.clear();
            route_failed = true;
            route_leaves_map = true;
            route_zones = 0;
            return;
        }
        goal_map = next_map;
    }

    const auto grid = MapGrid::Current();
    if (!grid || grid->map_id != GW::Map::GetMapID()) {
        return;
    }
    const ImVec2 here{player->pos.x, player->pos.y};
    const ImVec2 goal{goal_game.x, goal_game.y};
    {
        std::scoped_lock lock(mutex);
        if (calculating) {
            return;
        }
        const bool goal_changed = std::hypot(goal.x - route_goal.x, goal.y - route_goal.y) > 10.f || route_goal_map != goal_map;
        const auto quest_id = destination.is_quest ? QuestGuard::ActiveQuestId() : GW::Constants::QuestID::None;
        const bool quest_changed = route_quest_id != quest_id;
        // after the set distance, or at once if you have left the line
        const bool moved = std::hypot(here.x - route_origin.x, here.y - route_origin.y) > options.recalculate_distance || (route.size() >= 2 && StretchAt(route, here).second > OFF_ROUTE);
        const bool grid_changed = route_grid_version != MapGrid::Version();
        const bool never = route.empty() && !route_failed;
        const bool retry_failed = route_failed && clock() - last_request > 4 * CLOCKS_PER_SEC && moved;
        if (!(goal_changed || quest_changed || grid_changed || never || (moved && !route_failed) || retry_failed)) {
            return;
        }
        if (clock() - last_request < CLOCKS_PER_SEC / 5) {
            return;
        }
        last_request = clock();
        calculating = true;
        route_origin = here;
        route_goal = goal;
        route_goal_map = goal_map;
        route_quest_id = quest_id;
        route_leaves_map = leaves_map;
        route_zones = zones;
        route_grid_version = MapGrid::Version();
        job_id++;
    }
    const auto id = job_id;
    const auto plane = static_cast<int>(player->pos.zplane);
    Worker::Enqueue([grid, here, goal, id, plane] {
        std::vector<ImVec2> found;
        const bool ok = MapGrid::FindRoute(*grid, here, goal, found, plane);
        KeepForLooking(*grid, here, plane, goal, found);
        std::scoped_lock lock(mutex);
        if (id != job_id) {
            return;
        }
        route = ok ? std::move(found) : std::vector<ImVec2>{};
        route_failed = !ok;
        calculating = false;
    });
}

void Navigation::Draw(IDirect3DDevice9*)
{
    if (!GW::UI::GetIsWorldMapShowing()) {
        return;
    }
    WorldMapView view;
    if (!CurrentWorldMapView(view)) {
        return;
    }
    auto* draw_list = ImGui::GetBackgroundDrawList();
    draw_list->PushClipRect(view.screen_min, view.screen_max, true);

    static bool logged_quests = false;
    if (!logged_quests) {
        logged_quests = true;
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            Log::Log("world map quests: %zu entries", static_cast<size_t>(log->size()));
            size_t index = 0;
            for (const auto& quest : *log) {
                if (index++ >= 30) {
                    break;
                }
                Log::Log("world map quests: id=%u from=%u to=%u marker=%.0f,%.0f", static_cast<unsigned>(quest.quest_id), static_cast<unsigned>(quest.map_from), static_cast<unsigned>(quest.map_to), quest.marker.x, quest.marker.y);
                GW::Vec2f icon;
                if (WorldMap::MarkerPosition(quest.map_to, icon)) {
                    const auto name = GameData::MapName(quest.map_to)->string();
                    Log::Log("world map quests:   icon=%.0f,%.0f map=%s", icon.x, icon.y, name.c_str());
                }
            }
        }
        if (const auto active = QuestGuard::ActiveQuest()) {
            Log::Log("world map quests: active id=%u from=%u to=%u marker=%.0f,%.0f", static_cast<unsigned>(active->quest_id), static_cast<unsigned>(active->map_from), static_cast<unsigned>(active->map_to), active->marker.x, active->marker.y);
        }
    }

    const auto current_map = GW::Map::GetMapID();
    quest_icons.clear();
    static bool logged_boats = false;
    if (!logged_boats) {
        logged_boats = true;
        for (const auto icon : {GW::Constants::MapID::Travel_Tyria, GW::Constants::MapID::Travel_Cantha, GW::Constants::MapID::Travel_Elona, GW::Constants::MapID::Travel_Battle_Isles}) {
            if (const auto area = GW::Map::GetMapInfo(icon)) {
                Log::Log("boat icon: map %u continent %u at %u,%u bounds %u,%u-%u,%u flags 0x%X", static_cast<unsigned>(icon), static_cast<unsigned>(area->continent), area->x, area->y, area->icon_start_x, area->icon_start_y, area->icon_end_x, area->icon_end_y, area->flags);
            }
        }
    }
    auto destination = CurrentDestination();
    if (const auto area = GW::Map::GetMapInfo(destination.map); !area || area->continent != view.continent) {
        destination.valid = false; // not on the continent the map is showing
    }
    if (destination.valid) {
        const auto path = UntilDungeon(WorldMap::FindMapPath(GW::Map::GetMapID(), destination.map));
        const auto state = Snapshot();
        const auto player = GW::Agents::GetControlledCharacter();
        GW::Vec2f cursor{};
        bool has_cursor = false;
        if (player) {
            has_cursor = WorldMap::GameToWorld(current_map, {player->pos.x, player->pos.y}, cursor);
        }
        const auto add_line = [&draw_list, &view](const GW::Vec2f& from, const GW::Vec2f& to) {
            draw_list->AddLine(view.ToScreen(from), view.ToScreen(to), IM_COL32(228, 192, 110, 220), 2.f);
        };
        const auto detailed_ready = detailed_world.ready && detailed_world.key == DetailedKey(path, destination, current_map) && detailed_world.points.size() >= 2;
        if (detailed_ready) {
            std::vector<std::vector<ImVec2>> segments;
            std::vector<GW::Constants::MapID> segment_maps;
            std::vector<char> segment_guessed;
            std::vector<GW::Constants::MapID> segment_via; // a zone skipped before this one, because it lies off the map (a way underground, say)
            GW::Constants::MapID skipped = GW::Constants::MapID::None;
            const auto margin_x = 0.3f * (view.screen_max.x - view.screen_min.x);
            const auto margin_y = 0.3f * (view.screen_max.y - view.screen_min.y);
            size_t start = 0;
            for (size_t k = 0; k < detailed_world.breaks.size(); k++) {
                const auto end = detailed_world.breaks[k];
                if (end > start + 1) {
                    std::vector<ImVec2> segment;
                    segment.reserve(end - start);
                    bool off_map = false;
                    for (size_t i = start; i < end; i++) {
                        const auto point = view.ToScreen(detailed_world.points[i]);
                        off_map = off_map || point.x < view.screen_min.x - margin_x || point.x > view.screen_max.x + margin_x || point.y < view.screen_min.y - margin_y || point.y > view.screen_max.y + margin_y;
                        segment.push_back(point);
                    }
                    if (off_map) {
                        if (skipped == GW::Constants::MapID::None) {
                            skipped = detailed_world.break_maps[k];
                        }
                    }
                    else {
                        segments.push_back(std::move(segment));
                        segment_guessed.push_back(k < detailed_world.break_guessed.size() ? detailed_world.break_guessed[k] : 0);
                        segment_maps.push_back(detailed_world.break_maps[k]);
                        segment_via.push_back(skipped);
                        skipped = GW::Constants::MapID::None;
                    }
                }
                start = end;
            }
            // corners cut a little, so that a route round a hill does not look like a ruler line
            for (auto& segment : segments) {
                for (int round = 0; round < 2 && segment.size() >= 3; round++) {
                    std::vector<ImVec2> cut;
                    cut.reserve(segment.size() * 2);
                    cut.push_back(segment.front());
                    for (size_t i = 0; i + 1 < segment.size(); i++) {
                        const auto& a = segment[i];
                        const auto& b = segment[i + 1];
                        cut.push_back({a.x * 0.75f + b.x * 0.25f, a.y * 0.75f + b.y * 0.25f});
                        cut.push_back({a.x * 0.25f + b.x * 0.75f, a.y * 0.25f + b.y * 0.75f});
                    }
                    cut.push_back(segment.back());
                    segment = std::move(cut);
                }
            }
            // a soft dark edge first so the line reads over any terrain, then the line itself
            for (size_t s = 0; s < segments.size(); s++) {
                if (!segment_guessed[s]) {
                    draw_list->AddPolyline(segments[s].data(), static_cast<int>(segments[s].size()), IM_COL32(0, 0, 0, 120), ImDrawFlags_None, 4.5f);
                }
            }
            for (size_t s = 0; s < segments.size(); s++) {
                const auto& segment = segments[s];
                if (!segment_guessed[s]) {
                    draw_list->AddPolyline(segment.data(), static_cast<int>(segment.size()), IM_COL32(228, 192, 110, 235), ImDrawFlags_None, 2.2f);
                    continue;
                }
                // no data on the ground of this zone: only where it is going is known, so it is dotted
                for (size_t i = 0; i + 1 < segment.size(); i++) {
                    const auto length = std::hypot(segment[i + 1].x - segment[i].x, segment[i + 1].y - segment[i].y);
                    const auto dots = static_cast<int>(length / 7.f);
                    for (int d = 0; d <= dots; d++) {
                        const auto t = static_cast<float>(d) / static_cast<float>(std::max(dots, 1));
                        draw_list->AddCircleFilled({segment[i].x + (segment[i + 1].x - segment[i].x) * t, segment[i].y + (segment[i + 1].y - segment[i].y) * t}, 1.7f, IM_COL32(228, 192, 110, 220));
                    }
                }
            }
            // Where the route jumps between zones that do not touch (a gate, a tunnel), the zones may sit far apart on the
            // map, even off it. A dotted link only joins neighbours; otherwise each end shows a ring and a stub that
            // points to where the jump leads.
            const auto inside = [&view](const ImVec2& point) {
                return point.x >= view.screen_min.x && point.x <= view.screen_max.x && point.y >= view.screen_min.y && point.y <= view.screen_max.y;
            };
            const auto near_limit = 0.3f * (view.screen_max.x - view.screen_min.x);
            const auto gold = IM_COL32(228, 192, 110, 235);
            const auto stub = [&](const ImVec2& at, const ImVec2& towards, const GW::Constants::MapID map, const bool leaving) {
                if (!inside(at)) {
                    return;
                }
                draw_list->AddCircleFilled(at, 5.f, IM_COL32(0, 0, 0, 150));
                draw_list->AddCircle(at, 5.f, gold, 0, 1.8f);
                auto dx = towards.x - at.x, dy = towards.y - at.y;
                const auto length = std::max(std::hypot(dx, dy), 1.f);
                dx /= length;
                dy /= length;
                const auto reach = std::min(length, 46.f);
                const auto dots = static_cast<int>(reach / 8.f);
                for (int d = 1; d <= dots; d++) {
                    const auto t = static_cast<float>(d) * 8.f;
                    draw_list->AddCircleFilled({at.x + dx * t, at.y + dy * t}, 1.6f, IM_COL32(228, 192, 110, 200));
                }
                const auto& name = GameData::MapName(map)->string();
                if (leaving && !name.empty()) {
                    const auto label = std::string(ICON_FA_ARROW_RIGHT "  ") + name;
                    const ImVec2 where{at.x + dx * (reach + 6.f), at.y + dy * (reach + 6.f) - 7.f * TextSizes::route};
                    draw_list->AddText(ImGui::GetFont(), ImGui::GetFontSize() * TextSizes::route, {where.x + 1.f, where.y + 1.f}, IM_COL32(0, 0, 0, 200), label.c_str());
                    draw_list->AddText(ImGui::GetFont(), ImGui::GetFontSize() * TextSizes::route, where, gold, label.c_str());
                }
            };
            for (size_t i = 0; i + 1 < segments.size(); i++) {
                const auto from = segments[i].back();
                const auto to = segments[i + 1].front();
                const auto length = std::hypot(to.x - from.x, to.y - from.y);
                if (length < 8.f) {
                    continue;
                }
                if (segment_via[i + 1] == GW::Constants::MapID::None && length <= near_limit && inside(from) && inside(to)) {
                    const auto dots = static_cast<int>(length / 9.f);
                    for (int d = 0; d <= dots; d++) {
                        const auto t = static_cast<float>(d) / static_cast<float>(std::max(dots, 1));
                        draw_list->AddCircleFilled({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}, 1.6f, IM_COL32(228, 192, 110, 200));
                    }
                    continue;
                }
                stub(from, to, segment_via[i + 1] != GW::Constants::MapID::None ? segment_via[i + 1] : segment_maps[i + 1], true);
                stub(to, from, segment_maps[i], false);
            }
        }
        else if (path.size() >= 2) {
            // a rough line while the zones on the way are still loading (on this zone's own route the proper path is
            // drawn below, so there is nothing rough to draw)
            for (size_t i = 0; i + 1 < path.size(); i++) {
                GW::Vec2f from{}, to{};
                if (!PortalLine(path[i], path[i + 1], from, to)) {
                    continue;
                }
                if (has_cursor) {
                    add_line(cursor, from);
                }
                add_line(from, to);
                cursor = to;
                has_cursor = true;
            }
            if (has_cursor) {
                add_line(cursor, destination.world);
            }
        }
        std::vector<ImVec2> world_route;
        for (const auto& point : state.route) {
            GW::Vec2f world;
            if (WorldMap::GameToWorld(current_map, {point.x, point.y}, world)) {
                world_route.push_back(view.ToScreen(world));
            }
        }
        // the route through the other zones already includes the walk on this one: drawing it twice gave two different lines
        if (world_route.size() >= 2 && !detailed_ready) {
            draw_list->AddPolyline(world_route.data(), static_cast<int>(world_route.size()), IM_COL32(255, 235, 140, 235), ImDrawFlags_None, 2.f);
        }

        auto marker = destination.world;
        const auto at = view.ToScreen(marker);
        if (at.x >= view.screen_min.x && at.x <= view.screen_max.x && at.y >= view.screen_min.y && at.y <= view.screen_max.y) {
            if (destination.is_quest || !MapIcons::Draw(draw_list, MapIcons::Icon::CustomMarker, at, 22.f * GwUi::Scale(), IM_COL32_WHITE)) {
                draw_list->AddCircleFilled(at, 7.f, IM_COL32(0, 0, 0, 200));
                draw_list->AddCircleFilled(at, 5.5f, GwUi::kGold);
                draw_list->AddCircleFilled(at, 2.2f, IM_COL32(60, 40, 8, 255));
            }
            std::string name;
            if (destination.sail) {
                name = std::string(ICON_FA_SHIP "  Sail to ") + ContinentName(destination.sail_to);
            }
            else {
                name = GameData::MapName(destination.map)->string();
            }
            if (!name.empty()) {
                draw_list->AddText(ImGui::GetFont(), ImGui::GetFontSize() * TextSizes::route, {at.x + 10.f, at.y - 7.f * TextSizes::route}, GwUi::kGold, name.c_str());
            }
        }
    }

    // All quests in the log: green exclamation points, the active one in gold.
    if (options.show_world_map_quests) {
        std::map<uint32_t, int> icon_slots;
        const auto draw_quest = [&](const GW::Quest& quest, const bool active) {
            auto map = quest.map_to;
            if (map == GW::Constants::MapID::None || static_cast<uint32_t>(map) >= static_cast<uint32_t>(GW::Constants::MapID::Count) || !GW::Map::GetMapInfo(map)) {
                map = quest.map_from;
            }
            if (map == GW::Constants::MapID::None || static_cast<uint32_t>(map) >= static_cast<uint32_t>(GW::Constants::MapID::Count) || !GW::Map::GetMapInfo(map)) {
                map = current_map;
            }
            const auto info = GW::Map::GetMapInfo(map);
            if (!info || info->continent != view.continent) {
                return;
            }
            GW::Vec2f world;
            const bool marker_finite = std::isfinite(quest.marker.x) && std::isfinite(quest.marker.y);
            bool found = false;
            bool exact = false;
            // the quest's own marker where it can be trusted, the same spot the route leads to; else the zone's icon
            if (marker_finite) {
                found = WorldMap::PositionOnWorldMap(map, {quest.marker.x, quest.marker.y}, world, exact);
            }
            if (!found) {
                // where the quest was last seen to lead, when it has been followed before
                GW::Constants::MapID learned_map{};
                GW::Vec2f learned{};
                if (QuestMarkers::Latest(quest.quest_id, learned_map, learned)) {
                    const auto learned_info = GW::Map::GetMapInfo(learned_map);
                    if (learned_info && learned_info->continent == view.continent) {
                        map = learned_map;
                        found = WorldMap::PositionOnWorldMap(learned_map, learned, world, exact);
                    }
                }
            }
            if (!found) {
                found = WorldMap::MarkerPosition(map, world);
                exact = false;
            }
            if (!found) {
                return;
            }
            auto at = view.ToScreen(world);
            if (!exact) {
                const auto slot = icon_slots[static_cast<uint32_t>(map)]++;
                const auto angle = static_cast<float>(slot) * 2.39996f;
                const auto ring = 11.f * GwUi::Scale() + std::sqrt(static_cast<float>(slot)) * 7.f * GwUi::Scale();
                at.x += std::cos(angle) * ring;
                at.y += std::sin(angle) * ring;
            }
            if (at.x < view.screen_min.x || at.x > view.screen_max.x || at.y < view.screen_min.y || at.y > view.screen_max.y) {
                return;
            }
            const auto color = active ? GwUi::kGold : IM_COL32(90, 230, 120, 255);
            const auto radius = (active ? 9.f : 7.f) * GwUi::Scale();
            draw_list->AddCircleFilled(at, radius, IM_COL32(12, 18, 12, 215));
            draw_list->AddCircle(at, radius, color, 0, 1.2f);
            const auto bar = std::max(1.6f, radius * 0.22f);
            draw_list->AddRectFilled({at.x - bar / 2.f, at.y - radius * 0.55f}, {at.x + bar / 2.f, at.y + radius * 0.12f}, color);
            draw_list->AddCircleFilled({at.x, at.y + radius * 0.45f}, bar * 0.62f, color);
            quest_icons.push_back({at, radius, quest.quest_id});
        };
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            const auto active = QuestGuard::ActiveQuest();
            for (const auto& quest : *log) {
                if (active && quest.quest_id == active->quest_id) {
                    continue;
                }
                draw_quest(quest, false);
            }
        }
        if (const auto active = QuestGuard::ActiveQuest()) {
            draw_quest(*active, true);
        }
    }

    draw_list->PopClipRect();

    static GW::Vec2f clicked_world{};
    static GW::Constants::MapID clicked_map = GW::Constants::MapID::None;
    if (ImVec2 click; Input::ConsumeRightClickIn(view.screen_min, view.screen_max, &click)) {
        if (const auto* icon = IconAt(click)) {
            menu_quest = icon->id;
            ImGui::OpenPopup("##worldmapquest");
        }
        else {
            clicked_world = view.ToWorld(click);
            clicked_map = GW::Constants::MapID::None;
            if (const auto area = GW::Map::GetCurrentMapInfo()) {
                WorldMap::MapAt(clicked_world, area->continent, clicked_map);
            }
            ImGui::OpenPopup("##worldmapnav");
        }
    }
    else if (!ImGui::GetIO().WantCaptureMouse) {
        if (const auto* icon = IconAt(ImGui::GetMousePos())) {
            if (const auto quest = GW::QuestMgr::GetQuest(icon->id)) {
                DrawQuestTooltip(*quest, icon->id == QuestGuard::ActiveQuestId());
            }
        }
    }
    GwUi::PushTheme();
    if (ImGui::BeginPopup("##worldmapquest")) {
        if (const auto quest = GW::QuestMgr::GetQuest(menu_quest)) {
            const auto& name = TextFor(*quest).name.string();
            ImGui::TextUnformatted(name.empty() ? "Quest" : name.c_str());
            ImGui::Separator();
            const bool active = menu_quest == QuestGuard::ActiveQuestId();
            ImGui::BeginDisabled(active);
            if (ImGui::MenuItem(ICON_FA_FLAG "  Make active quest")) {
                const auto id = menu_quest;
                GW::GameThread::Enqueue([id] { GW::QuestMgr::SetActiveQuestId(id); });
            }
            ImGui::EndDisabled();
            if (active) {
                ImGui::TextDisabled("This is your active quest");
            }
        }
        else {
            ImGui::TextDisabled("This quest is no longer in your log");
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##worldmapnav")) {
        if (clicked_map != GW::Constants::MapID::None) {
            const auto name = GameData::MapName(clicked_map)->string();
            ImGui::TextUnformatted(name.empty() ? "Unknown area" : name.c_str());
            ImGui::Separator();
            if (ImGui::MenuItem(ICON_FA_ROUTE "  Navigate here")) {
                SetWorldDestination(clicked_world, clicked_map);
            }
        }
        else {
            ImGui::TextDisabled("No map here");
        }
        ImGui::BeginDisabled(!HasCustomMarker());
        if (ImGui::MenuItem(ICON_FA_TIMES "  Clear my marker")) {
            Clear();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    GwUi::PopTheme();
}

void Navigation::DrawPage()
{
    using namespace GwUi;
    const auto state = Snapshot();

    BeginCard("Destination", ICON_FA_MAP_MARKER_ALT);
    if (!state.has_destination) {
        Stat("Status", "no destination", kMuted, true);
        Note("Right-click the world map (M) or the minimap and choose Navigate here, or head for whatever you have targeted with the button below. A line then leads you there, through other zones when it has to.");
    }
    else {
        const char* status = "route ready";
        ImU32 color = IM_COL32(110, 200, 100, 255);
        if (state.other_continent) {
            status = "on another continent";
            color = kMuted;
        }
        else if (state.sail) {
            status = "head for the boat";
            color = kGold;
        }
        else if (state.calculating) {
            status = "working out the route";
            color = kGold;
        }
        else if (state.unreachable) {
            status = "no route found";
            color = kRed;
        }
        else if (state.locked_map != GW::Constants::MapID::None) {
            status = "a door on the way is locked";
            color = kRed;
        }
        else if (state.leaves_map) {
            status = "route through other zones";
            color = kGold;
        }
        else if (state.pending) {
            status = "waiting for this map's pathing data";
            color = kMuted;
        }
        Stat("Status", status, color, true);
        Stat("Heading for", state.is_quest ? "your active quest" : "your marker");
        const auto destination_name = GameData::MapName(state.destination_map)->string();
        if (!state.sail && !destination_name.empty() && state.destination_map != GW::Map::GetMapID()) {
            Stat("Destination", destination_name.c_str());
        }
        if (state.sail) {
            char sail[96];
            snprintf(sail, sizeof(sail), "Sail to %s", state.sail_name);
            Stat("Next step", sail);
            Note("Your destination is on another continent. The line leads to the boat that sails there; once you arrive, it leads on to your destination.");
        }
        else if (state.other_continent) {
            Note("This quest's destination is on another continent. There is no way to walk there; travel to it from a map or outpost, and the line will lead you from there.");
        }
        else if (state.leaves_map) {
            char zones[64];
            snprintf(zones, sizeof(zones), "%d zone%s away", state.zones_away, state.zones_away == 1 ? "" : "s");
            Stat("Route", zones);
            Note("Follow the line to the zone exit. The next leg is worked out when you arrive.");
        }
        else if (state.remaining > 0.f) {
            char distance[64];
            snprintf(distance, sizeof(distance), "%.0f gw  (%.1f compass ranges)", state.remaining, state.remaining / 5000.f);
            Stat("Distance", distance);
        }
    }
    ImGui::BeginDisabled(GW::Agents::GetTarget() == nullptr);
    if (Button(ICON_FA_CROSSHAIRS "  Head for my target")) {
        SetDestinationToTarget();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!HasCustomMarker());
    ImGui::SameLine();
    if (ImGui::Button(ICON_FA_TIMES "  Clear my marker")) {
        Clear();
    }
    ImGui::EndDisabled();
    EndCard();

    BeginCard("What it follows", ICON_FA_BOOK);
    Toggle("Follow my active quest", &options.follow_quest, "With no marker of your own, the line leads to the marker of the quest you have selected, through other zones when it is on another map.");
    SliderFloat("Recalculate after moving", &options.recalculate_distance, 1.f, 1000.f, "%.0f gw", "How far you walk before the route is worked out again.");
    EndCard();

    BeginCard("Where the line shows", ICON_FA_LAYER_GROUP);
    Toggle("On the minimap", &options.show_on_minimap);
    Toggle("In the game world", &options.show_in_world, "A trail on the ground in front of you.");
    Toggle("On the mission map", &options.show_on_mission_map);
    Toggle("Quest exclamations on the world map", &options.show_world_map_quests, "All quests in your log, green; the active quest in gold.");
    EndCard();

    NavigationTrail::DrawCards();
}
