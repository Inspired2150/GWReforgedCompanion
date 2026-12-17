#include "Common.h"

#include <fstream>
#include <queue>
#include <set>
#include <unordered_map>

#include <glaze/glaze.hpp>

#include <GWCA/Context/MapContext.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>

#include "GameDat.h"
#include "Log.h"
#include "MapGrid.h"
#include "Paths.h"
#include "Worker.h"
#include "WorldMap.h"

// These are serialised with glaze, which cannot reflect types with internal linkage.
struct PortalJsonEntry {
    uint32_t from_map = 0;
    uint32_t to_map = 0;
    float from_x = 0.f;
    float from_y = 0.f;
    float from_wm_x = 0.f;
    float from_wm_y = 0.f;
    float to_x = 0.f;
    float to_y = 0.f;
    float to_wm_x = 0.f;
    float to_wm_y = 0.f;
    int from_type = 0;
    int to_type = 0;
    bool one_way = false;
    bool no_draw = false;
};

struct PortalJson {
    std::vector<PortalJsonEntry> connections;
};

namespace {
    std::unordered_map<uint32_t, uint32_t> file_ids;

    void LoadFileIds()
    {
        std::ifstream file(Paths::Assets() / L"mission_map" / L"map_file_ids.json", std::ios::binary);
        if (!file) {
            Log::Log("world map: map file ids not found");
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        std::map<std::string, uint32_t> table;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(table, buffer)) {
            Log::Log("world map: could not read the map file ids");
            return;
        }
        for (const auto& [key, value] : table) {
            file_ids[static_cast<uint32_t>(std::strtoul(key.c_str(), nullptr, 10))] = value;
        }
        Log::Log("world map: %zu map file ids", file_ids.size());
    }
} // namespace

namespace {
    constexpr float GWINCHES_PER_WORLD_MAP_UNIT = 96.f;

    PortalJson pending_document;
    bool has_pending = false;
    bool built = false;

    // A portal filed under a town whose coordinates may be the town's or those of the area round it
    struct SideCheck {
        size_t entry = 0;
        bool from_side = true;
        uint32_t town = 0;
        uint32_t area = 0;
        float x = 0.f;
        float y = 0.f;
        float world_x = 0.f; // where that is on the world map
        float world_y = 0.f;
        bool keep_in_town = false;
    };
    std::unordered_map<uint32_t, uint32_t> twins;
    std::vector<SideCheck> checks;
    std::mutex check_mutex;
    std::atomic<int> check_stage = 0; // 0 not begun, 1 waiting for the archive, 2 being worked out, 3 done
    ULONGLONG check_started = 0;

    // Whether the game's map information can be read yet. Asked without C++ objects so a bad read is caught.
    bool InfoReady()
    {
        __try {
            return GW::Map::GetMapInfo(GW::Constants::MapID::Lions_Arch_outpost) != nullptr;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    struct Bounds {
        ImVec2 min{};
        ImVec2 max{};
        bool valid = false;
    };

    std::vector<WorldMap::Connection> connections;
    std::unordered_map<uint32_t, GW::Vec2f> anchors;
    std::unordered_map<uint32_t, Bounds> bounds;
    std::unordered_map<uint32_t, std::vector<std::pair<uint32_t, float>>> adjacency;
    bool loaded = false;

    Bounds ReadBounds(const GW::AreaInfo* area)
    {
        Bounds result;
        if (!area) {
            return result;
        }
        const auto* start = &area->icon_start_x;
        if (*start == 0) {
            start = &area->icon_start_x_dupe;
        }
        result.min = {static_cast<float>(start[0]), static_cast<float>(start[1])};
        result.max = {static_cast<float>(start[2]), static_cast<float>(start[3])};
        result.valid = result.max.x > result.min.x && result.max.y > result.min.y;
        return result;
    }

    const Bounds& BoundsFor(const GW::Constants::MapID map_id)
    {
        const auto id = static_cast<uint32_t>(map_id);
        const auto found = bounds.find(id);
        if (found != bounds.end()) {
            return found->second;
        }
        return bounds[id] = ReadBounds(GW::Map::GetMapInfo(map_id));
    }
} // namespace

void WorldMap::Init()
{
    if (loaded) {
        return;
    }
    loaded = true;
    LoadFileIds();
    std::ifstream file(Paths::Assets() / L"mission_map" / L"portal_connections.json", std::ios::binary);
    if (!file) {
        Log::Log("world map: portal connections not found");
        return;
    }
    const std::string buffer{std::istreambuf_iterator(file), {}};
    PortalJson document;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
        Log::Log("world map: could not read the portal connections");
        return;
    }
    pending_document = std::move(document);
    has_pending = true;
}


namespace {
    // Finds the towns that have an area round them, and which of their portals are the town's own and not the area's
    void BeginChecks()
    {
        if (check_stage == 0) {
            check_stage = 1;
            check_started = GetTickCount64();
            auto& document = pending_document;
            for (const auto& entry : document.connections) {
                if (entry.from_x != entry.to_x || entry.from_y != entry.to_y) {
                    continue;
                }
                const auto from_town = WorldMap::IsPoint(static_cast<GW::Constants::MapID>(entry.from_map));
                const auto to_town = WorldMap::IsPoint(static_cast<GW::Constants::MapID>(entry.to_map));
                if (from_town != to_town) {
                    twins[from_town ? entry.from_map : entry.to_map] = from_town ? entry.to_map : entry.from_map;
                }
            }
            Log::Log("world map: %zu towns share their coordinates with the area around them", twins.size());
            for (size_t index = 0; index < document.connections.size(); index++) {
                const auto& entry = document.connections[index];
                const auto from = twins.find(entry.from_map);
                const auto to = twins.find(entry.to_map);
                const bool link = (from != twins.end() && from->second == entry.to_map) || (to != twins.end() && to->second == entry.from_map);
                if (link) {
                    continue;
                }
                // Kaineng Center is a city of its own whose exits (to Raisu Pavilion, to the Bukdek Byway) are in the city: Bejunkan Pier
                // only leads into it, and a route that went out to the Pier for them led back in through the same door.
                const auto own_exits = [](const uint32_t map) { return map == static_cast<uint32_t>(GW::Constants::MapID::Kaineng_Center_outpost) || map == static_cast<uint32_t>(GW::Constants::MapID::Kaineng_Center_Canthan_New_Year_outpost); };
                if (from != twins.end()) {
                    checks.push_back({index, true, entry.from_map, from->second, entry.from_x, entry.from_y, entry.from_wm_x, entry.from_wm_y, own_exits(entry.from_map)});
                }
                if (to != twins.end()) {
                    checks.push_back({index, false, entry.to_map, to->second, entry.to_x, entry.to_y, entry.to_wm_x, entry.to_wm_y, own_exits(entry.to_map)});
                }
            }
        }
        check_stage = 3;
    }
} // namespace

namespace {
    // The levels of each dungeon, by map: the data knows the way into few of them, and none of the stairs between levels
    constexpr uint32_t kDungeons[][5] = {
        {655, 656, 657, 0, 0}, // A_Gate_Too_Far
        {584, 585, 0, 0, 0}, // Arachnis_Haunt
        {625, 626, 627, 0, 0}, // Battledepths
        {612, 613, 614, 0, 0}, // Bloodstone_Caves
        {615, 616, 0, 0, 0}, // Bogroot_Growths
        {570, 571, 676, 0, 0}, // Catacombs_of_Kathandrax
        {560, 567, 568, 0, 0}, // Cathedral_of_Flames
        {635, 636, 637, 0, 0}, // Darkrime_Delves
        {670, 671, 672, 0, 0}, // Destructions_Depths
        {661, 662, 663, 0, 0}, // Finding_the_Bloodstone
        {630, 631, 632, 633, 634}, // Frostmaws_Burrows
        {607, 608, 609, 0, 0}, // Heart_of_the_Shiverpeaks
        {578, 579, 580, 0, 0}, // Oolas_Lab
        {617, 618, 619, 0, 0}, // Ravens_Point
        {573, 574, 575, 0, 0}, // Rragars_Menagerie
        {628, 629, 0, 0, 0}, // Sepulchre_of_Dragrimmar
        {581, 582, 583, 0, 0}, // Shards_of_Orr
        {577, 620, 621, 622, 623}, // Slavers_Exile
        {658, 659, 660, 0, 0}, // The_Elusive_Golemancer
        {604, 605, 606, 0, 0}, // Vloxen_Excavations
        {666, 667, 668, 0, 0}, // Warband_of_Brothers
    };

    void Connect(const GW::Constants::MapID from, const GW::Constants::MapID to, const GW::Vec2f& from_game, const GW::Vec2f& world, const bool approximate, const bool no_position)
    {
        WorldMap::Connection connection;
        connection.from = from;
        connection.to = to;
        connection.from_game = from_game;
        connection.from_world = world;
        connection.to_world = world;
        connection.approximate = approximate;
        connection.no_position = no_position;
        connections.push_back(connection);
        adjacency[static_cast<uint32_t>(from)].push_back({static_cast<uint32_t>(to), 0.1f});
        adjacency[static_cast<uint32_t>(to)].push_back({static_cast<uint32_t>(from), 0.1f});
    }

    // A quest can lead to the third level of a dungeon, and the data has no road to it. Each level is joined to the next, and a dungeon with no
    // known way in is joined to the map its icon stands in on the world map, at the icon: a guess at where the entrance is, which the
    // route leads to all the same.
    void AddDungeons()
    {
        const auto has_link = [](const uint32_t a, const uint32_t b) {
            return std::ranges::any_of(connections, [a, b](const WorldMap::Connection& connection) {
                return (static_cast<uint32_t>(connection.from) == a && static_cast<uint32_t>(connection.to) == b) || (static_cast<uint32_t>(connection.from) == b && static_cast<uint32_t>(connection.to) == a);
            });
        };
        for (const auto& levels : kDungeons) {
            for (size_t i = 0; i + 1 < std::size(levels); i++) {
                if (levels[i] && levels[i + 1] && !has_link(levels[i], levels[i + 1])) {
                    Connect(static_cast<GW::Constants::MapID>(levels[i]), static_cast<GW::Constants::MapID>(levels[i + 1]), {}, {}, true, true);
                }
            }
            const auto first = static_cast<GW::Constants::MapID>(levels[0]);
            const auto info = GW::Map::GetMapInfo(first);
            if (!info || info->type != GW::RegionType::Dungeon) {
                continue;
            }
            const bool known = std::ranges::any_of(connections, [first](const WorldMap::Connection& connection) {
                const auto other = connection.from == first ? connection.to : connection.to == first ? connection.from : GW::Constants::MapID::None;
                const auto other_info = other != GW::Constants::MapID::None ? GW::Map::GetMapInfo(other) : nullptr;
                return other_info && other_info->type != GW::RegionType::Dungeon;
            });
            GW::Vec2f world{};
            if (known || !WorldMap::MarkerPosition(first, world)) {
                continue;
            }
            // the smallest map, with roads of its own, whose rectangle on the world map holds the icon
            GW::Constants::MapID best = GW::Constants::MapID::None;
            float best_area = FLT_MAX;
            for (uint32_t id = 1; id < static_cast<uint32_t>(GW::Constants::MapID::Count); id++) {
                const auto map = static_cast<GW::Constants::MapID>(id);
                const auto other = GW::Map::GetMapInfo(map);
                ImVec2 low{}, high{};
                if (!other || other->type == GW::RegionType::Dungeon || other->continent != info->continent || !adjacency.contains(id) || !WorldMap::Bounds(map, low, high)) {
                    continue;
                }
                if (world.x < low.x || world.x > high.x || world.y < low.y || world.y > high.y) {
                    continue;
                }
                const auto area = (high.x - low.x) * (high.y - low.y);
                if (area < best_area) {
                    best_area = area;
                    best = map;
                }
            }
            GW::Vec2f game{};
            if (best == GW::Constants::MapID::None || !WorldMap::WorldToGame(best, world, game)) {
                continue;
            }
            Log::Log("world map: dungeon %u has no known way in: its entrance is taken to be in map %u at %.0f,%.0f", levels[0], static_cast<unsigned>(best), game.x, game.y);
            Connect(best, first, game, world, true, false);
        }
    }
} // namespace

// Builds the connections once the game's map information can be read (it cannot yet when the companion starts)
void WorldMap::Build()
{
    if (built || !has_pending || !InfoReady()) {
        return;
    }
    if (check_stage < 3) {
        BeginChecks();
        return;
    }
    built = true;
    auto& document = pending_document;
    // A town and the explorable area around it share one set of coordinates (the portal between them has the same position
    // on both sides). Some portals of that area are filed under the town in the data, though their positions are the
    // area's: Arbor Bay's entrance to the Shards of Orr is filed under Vlox's Falls. Those are moved to the area, so a
    // route to the dungeon starts at the entrance where it is, not in the town. Others, though, are the town's own (the
    // exits of Kaineng Center to Raisu Pavilion and the Bukdek Byway): which is which was worked out from the ground each
    // of the two maps has at the portal, and those stay where they are filed.
    std::vector<char> keep_from(document.connections.size(), 0);
    std::vector<char> keep_to(document.connections.size(), 0);
    for (const auto& check : checks) {
        (check.from_side ? keep_from : keep_to)[check.entry] = check.keep_in_town ? 1 : 0;
    }
    const auto& twin = twins;
    for (size_t index = 0; index < document.connections.size(); index++) {
        auto& entry = document.connections[index];
        const auto from = twin.find(entry.from_map);
        const auto to = twin.find(entry.to_map);
        const bool link = (from != twin.end() && from->second == entry.to_map) || (to != twin.end() && to->second == entry.from_map);
        // The way out of the Vloxen Excavations names Vlox's Falls: its entrance is in the town itself, not in Arbor Bay around it
        const bool stays_in_town = entry.from_map == static_cast<uint32_t>(GW::Constants::MapID::Vloxs_Falls) && entry.to_map == static_cast<uint32_t>(GW::Constants::MapID::Vloxen_Excavations_Level_1);
        if (link || stays_in_town) {
            continue;
        }
        if (from != twin.end() && !keep_from[index]) {
            entry.from_map = from->second;
        }
        if (to != twin.end() && !keep_to[index]) {
            entry.to_map = to->second;
        }
    }
    connections.reserve(document.connections.size());
    for (const auto& entry : document.connections) {
        Connection connection;
        connection.from = static_cast<GW::Constants::MapID>(entry.from_map);
        connection.to = static_cast<GW::Constants::MapID>(entry.to_map);
        connection.from_game = {entry.from_x, entry.from_y};
        connection.to_game = {entry.to_x, entry.to_y};
        connection.from_world = {entry.from_wm_x, entry.from_wm_y};
        connection.to_world = {entry.to_wm_x, entry.to_wm_y};
        connection.from_type = entry.from_type;
        connection.to_type = entry.to_type;
        connection.one_way = entry.one_way;
        connection.no_draw = entry.no_draw;
        if (connection.from == GW::Constants::MapID::None || connection.to == GW::Constants::MapID::None) {
            continue;
        }
        if ((connection.from_world.x != 0.f || connection.from_world.y != 0.f) && anchors.find(entry.from_map) == anchors.end()) {
            anchors[entry.from_map] = {connection.from_world.x - connection.from_game.x / GWINCHES_PER_WORLD_MAP_UNIT, connection.from_world.y + connection.from_game.y / GWINCHES_PER_WORLD_MAP_UNIT};
        }
        if ((connection.to_world.x != 0.f || connection.to_world.y != 0.f) && anchors.find(entry.to_map) == anchors.end()) {
            anchors[entry.to_map] = {connection.to_world.x - connection.to_game.x / GWINCHES_PER_WORLD_MAP_UNIT, connection.to_world.y + connection.to_game.y / GWINCHES_PER_WORLD_MAP_UNIT};
        }
        const auto distance = std::hypot(connection.to_world.x - connection.from_world.x, connection.to_world.y - connection.from_world.y);
        // a jump the data keeps off the world map and that goes one way only (Beneath Lion's Arch to the Eye of the North, say) is a part
        // of the story, not a road: no route is planned over it
        if (!(connection.one_way && connection.no_draw)) {
            adjacency[entry.from_map].push_back({entry.to_map, distance});
            if (!connection.one_way) {
                adjacency[entry.to_map].push_back({entry.from_map, distance});
            }
        }
        connections.push_back(connection);
    }
    AddDungeons();
    Log::Log("world map: %zu connections across %zu maps", connections.size(), anchors.size());
}

const std::vector<WorldMap::Connection>& WorldMap::Connections()
{
    Build();
    return connections;
}

bool WorldMap::Anchor(const GW::Constants::MapID map_id, GW::Vec2f& anchor)
{
    Build();
    const auto found = anchors.find(static_cast<uint32_t>(map_id));
    if (found != anchors.end()) {
        anchor = found->second;
        return true;
    }
    if (map_id != GW::Map::GetMapID()) {
        return false;
    }
    // The current map can also be anchored from its loaded game bounds and its world map rectangle.
    const auto context = GW::GetMapContext();
    ImVec2 min, max;
    if (!context || !Bounds(map_id, min, max)) {
        return false;
    }
    anchor = {min.x - context->start_pos.x / GWINCHES_PER_WORLD_MAP_UNIT, min.y + context->end_pos.y / GWINCHES_PER_WORLD_MAP_UNIT + 1.f};
    anchors[static_cast<uint32_t>(map_id)] = anchor;
    return true;
}

bool WorldMap::GameToWorld(const GW::Constants::MapID map_id, const GW::Vec2f& game, GW::Vec2f& world)
{
    GW::Vec2f anchor;
    if (!Anchor(map_id, anchor)) {
        return false;
    }
    world = {game.x / GWINCHES_PER_WORLD_MAP_UNIT + anchor.x, -game.y / GWINCHES_PER_WORLD_MAP_UNIT + anchor.y};
    return true;
}

bool WorldMap::WorldToGame(const GW::Constants::MapID map_id, const GW::Vec2f& world, GW::Vec2f& game)
{
    GW::Vec2f anchor;
    if (!Anchor(map_id, anchor)) {
        return false;
    }
    game = {(world.x - anchor.x) * GWINCHES_PER_WORLD_MAP_UNIT, -(world.y - anchor.y) * GWINCHES_PER_WORLD_MAP_UNIT};
    return true;
}

bool WorldMap::Bounds(const GW::Constants::MapID map_id, ImVec2& min, ImVec2& max)
{
    const auto& map_bounds = BoundsFor(map_id);
    if (!map_bounds.valid) {
        return false;
    }
    min = map_bounds.min;
    max = map_bounds.max;
    return true;
}

bool WorldMap::MapAt(const GW::Vec2f& world, const GW::Continent continent, GW::Constants::MapID& map_id)
{
    for (uint32_t i = 1; i < static_cast<uint32_t>(GW::Constants::MapID::Count); i++) {
        const auto candidate = static_cast<GW::Constants::MapID>(i);
        const auto area = GW::Map::GetMapInfo(candidate);
        if (!(area && area->GetIsOnWorldMap() && area->continent == continent)) {
            continue;
        }
        ImVec2 min, max;
        if (!Bounds(candidate, min, max)) {
            continue;
        }
        if (world.x >= min.x && world.x <= max.x && world.y >= min.y && world.y <= max.y) {
            map_id = candidate;
            return true;
        }
    }
    return false;
}

bool WorldMap::NearestMap(const GW::Vec2f& world, const GW::Continent continent, GW::Constants::MapID& map_id)
{
    Build();
    float best_distance = FLT_MAX;
    float best_area = FLT_MAX;
    bool found = false;
    for (uint32_t i = 1; i < static_cast<uint32_t>(GW::Constants::MapID::Count); i++) {
        if (adjacency.find(i) == adjacency.end()) {
            continue;
        }
        const auto candidate = static_cast<GW::Constants::MapID>(i);
        const auto area = GW::Map::GetMapInfo(candidate);
        if (!(area && area->GetIsOnWorldMap() && area->continent == continent)) {
            continue;
        }
        ImVec2 min, max;
        if (!Bounds(candidate, min, max)) {
            continue;
        }
        const auto dx = std::max({min.x - world.x, 0.f, world.x - max.x});
        const auto dy = std::max({min.y - world.y, 0.f, world.y - max.y});
        const auto distance = std::hypot(dx, dy);
        const auto size = (max.x - min.x) * (max.y - min.y);
        if (distance < best_distance - 0.001f || (std::abs(distance - best_distance) <= 0.001f && size < best_area)) {
            best_distance = distance;
            best_area = size;
            map_id = candidate;
            found = true;
        }
    }
    return found;
}

bool WorldMap::MarkerPosition(const GW::Constants::MapID map_id, GW::Vec2f& world)
{
    const auto area = GW::Map::GetMapInfo(map_id);
    if (!area) {
        return false;
    }
    if (area->x != 0 && area->y != 0) {
        world = {static_cast<float>(area->x), static_cast<float>(area->y)};
        return true;
    }
    ImVec2 min, max;
    if ((area->icon_start_x != 0 || area->icon_start_y != 0) && Bounds(map_id, min, max)) {
        world = {(min.x + max.x) / 2.f, (min.y + max.y) / 2.f};
        return true;
    }
    return false;
}

int WorldMap::DungeonLevel(const GW::Constants::MapID map_id)
{
    for (const auto& levels : kDungeons) {
        for (size_t i = 0; i < std::size(levels); i++) {
            if (levels[i] && levels[i] == static_cast<uint32_t>(map_id)) {
                return static_cast<int>(i) + 1;
            }
        }
    }
    return 0;
}

GW::Constants::MapID WorldMap::TownOf(const GW::Constants::MapID area)
{
    Build();
    for (const auto& [town, around] : twins) {
        if (around == static_cast<uint32_t>(area)) {
            return static_cast<GW::Constants::MapID>(town);
        }
    }
    return GW::Constants::MapID::None;
}

GW::Constants::MapID WorldMap::LockedOnTheWay(const GW::Constants::MapID from, const GW::Constants::MapID to)
{
    // asked for every quest on every frame, and the answer changes only when a mission is done
    struct Answer {
        GW::Constants::MapID locked = GW::Constants::MapID::None;
        ULONGLONG at = 0;
    };
    static std::map<std::pair<uint32_t, uint32_t>, Answer> cache;
    const auto now = GetTickCount64();
    auto& answer = cache[{static_cast<uint32_t>(from), static_cast<uint32_t>(to)}];
    if (answer.at && now - answer.at < 3000) {
        return answer.locked;
    }
    answer.at = now;
    answer.locked = GW::Constants::MapID::None;
    if (from == to || to == GW::Constants::MapID::None) {
        return answer.locked;
    }
    const auto path = FindMapPath(from, to);
    for (size_t i = 1; i < path.size() && answer.locked == GW::Constants::MapID::None; i++) {
        for (const auto candidate : {path[i], TownOf(path[i])}) {
            const auto info = candidate != GW::Constants::MapID::None ? GW::Map::GetMapInfo(candidate) : nullptr;
            if (info && (info->type == GW::RegionType::MissionOutpost || info->type == GW::RegionType::EotnMission || info->type == GW::RegionType::CooperativeMission || info->type == GW::RegionType::EliteMission) && !GW::Map::GetIsMapUnlocked(candidate)) {
                answer.locked = candidate;
                break;
            }
        }
    }
    // once for each lock it names, what the game says of the map, so that a lock that is wrong can be seen to be
    static std::set<std::pair<uint32_t, uint32_t>> told;
    if (answer.locked != GW::Constants::MapID::None && told.emplace(static_cast<uint32_t>(answer.locked), static_cast<uint32_t>(to)).second) {
        const auto info = GW::Map::GetMapInfo(answer.locked);
        std::string route;
        for (const auto step : path) {
            route += std::format(" {}{}", static_cast<uint32_t>(step), GW::Map::GetIsMapUnlocked(step) ? "+" : "-");
        }
        using Map = GW::Constants::MapID;
        const auto state = [](const Map id) { return GW::Map::GetIsMapUnlocked(id) ? "unlocked" : "locked"; };
        Log::Log("world map: lock on the way from %u to %u is map %u (type %d, campaign %d, the game says %s); route (+ unlocked, - locked):%s; Abaddon's Gate %s, Gate of Pain %s, Gate of Anguish %s",
                 static_cast<uint32_t>(from), static_cast<uint32_t>(to), static_cast<uint32_t>(answer.locked), info ? static_cast<int>(info->type) : -1, info ? static_cast<int>(info->campaign) : -1,
                 state(answer.locked), route.c_str(), state(Map::Abaddons_Gate), state(Map::Gate_of_Pain), state(Map::Gate_of_Anguish_elite_mission));
    }
    return answer.locked;
}

GW::Constants::MapID WorldMap::TravelHub(const GW::Constants::MapID from, const GW::Constants::MapID to)
{
    Build();
    auto best = GW::Constants::MapID::None;
    size_t best_length = SIZE_MAX;
    for (uint32_t id = 1; id < static_cast<uint32_t>(GW::Constants::MapID::Count); id++) {
        const auto town = static_cast<GW::Constants::MapID>(id);
        if (town == from || !adjacency.contains(id) || !IsPoint(town) || !GW::Map::GetIsMapUnlocked(town)) {
            continue;
        }
        const auto path = FindMapPath(town, to);
        if (path.size() >= 2 && path.size() < best_length) {
            best_length = path.size();
            best = town;
        }
    }
    return best;
}

bool WorldMap::IsPoint(const GW::Constants::MapID map_id)
{
    const auto area = GW::Map::GetMapInfo(map_id);
    if (!area) {
        return false;
    }
    switch (area->type) {
        case GW::RegionType::Outpost:
        case GW::RegionType::City:
        case GW::RegionType::MissionOutpost:
        case GW::RegionType::Marketplace:
        case GW::RegionType::GuildHall:
        case GW::RegionType::HeroBattleOutpost:
            return true;
        default:
            return false;
    }
}

bool WorldMap::PositionOnWorldMap(const GW::Constants::MapID map_id, const GW::Vec2f& game, GW::Vec2f& world, bool& exact)
{
    exact = false;
    if (IsPoint(map_id) && map_id != GW::Map::GetMapID()) {
        return MarkerPosition(map_id, world);
    }
    if (map_id == GW::Map::GetMapID()) {
        exact = GameToWorld(map_id, game, world);
        if (exact) {
            return true;
        }
    }
    ImVec2 min, max;
    if (Bounds(map_id, min, max) && GameToWorld(map_id, game, world)) {
        // the position has to land on the map's own rectangle; a position from another map's coordinates, or an anchor
        // worked out from a bad portal, lands far outside it
        const auto margin_x = (max.x - min.x) * 0.15f;
        const auto margin_y = (max.y - min.y) * 0.15f;
        if (world.x >= min.x - margin_x && world.x <= max.x + margin_x && world.y >= min.y - margin_y && world.y <= max.y + margin_y) {
            exact = true;
            return true;
        }
    }
    return MarkerPosition(map_id, world);
}

uint32_t WorldMap::FileId(const GW::Constants::MapID map_id)
{
    if (const auto area = GW::Map::GetMapInfo(map_id); area && area->file_id) {
        return area->file_id;
    }
    const auto found = file_ids.find(static_cast<uint32_t>(map_id));
    return found != file_ids.end() ? found->second : 0;
}

bool WorldMap::SameContinent(const GW::Constants::MapID a, const GW::Constants::MapID b)
{
    const auto area_a = GW::Map::GetMapInfo(a);
    const auto area_b = GW::Map::GetMapInfo(b);
    return area_a && area_b && area_a->continent == area_b->continent;
}

std::vector<GW::Constants::MapID> WorldMap::FindMapPath(const GW::Constants::MapID from, const GW::Constants::MapID to)
{
    Build();
    std::vector<GW::Constants::MapID> path;
    if (from == to) {
        path.push_back(from);
        return path;
    }
    const auto start = static_cast<uint32_t>(from);
    const auto goal = static_cast<uint32_t>(to);
    std::unordered_map<uint32_t, float> cost;
    std::unordered_map<uint32_t, uint32_t> previous;
    struct Node {
        float cost;
        uint32_t map;
        bool operator>(const Node& other) const { return cost > other.cost; }
    };
    std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
    cost[start] = 0.f;
    open.push({0.f, start});
    while (!open.empty()) {
        const auto node = open.top();
        open.pop();
        if (node.map == goal) {
            break;
        }
        const auto found = cost.find(node.map);
        if (found != cost.end() && node.cost > found->second) {
            continue;
        }
        const auto edges = adjacency.find(node.map);
        if (edges == adjacency.end()) {
            continue;
        }
        for (const auto& [next, weight] : edges->second) {
            const auto next_cost = node.cost + weight;
            const auto known = cost.find(next);
            if (known == cost.end() || next_cost < known->second) {
                cost[next] = next_cost;
                previous[next] = node.map;
                open.push({next_cost, next});
            }
        }
    }
    if (cost.find(goal) == cost.end()) {
        return path;
    }
    for (auto at = goal; at != start; at = previous[at]) {
        path.push_back(static_cast<GW::Constants::MapID>(at));
    }
    path.push_back(from);
    std::ranges::reverse(path);
    return path;
}

bool WorldMap::PortalPositions(const GW::Constants::MapID from, const GW::Constants::MapID to, std::vector<GW::Vec2f>& positions)
{
    Build();
    positions.clear();
    std::vector<GW::Vec2f> shared; // where the town and the area round it are one place: that is the way from one to the other
    for (const auto& connection : connections) {
        if (connection.no_position) {
            continue;
        }
        const bool forward = connection.from == from && connection.to == to;
        const bool backward = !connection.one_way && connection.to == from && connection.from == to;
        if (!forward && !backward) {
            continue;
        }
        const auto& here = forward ? connection.from_game : connection.to_game;
        positions.push_back(here);
        if (connection.from_game.x == connection.to_game.x && connection.from_game.y == connection.to_game.y) {
            shared.push_back(here);
        }
    }
    if (!shared.empty()) {
        positions = shared;
    }
    return !positions.empty();
}
