#include "Common.h"

#include <fstream>
#include <queue>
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
    // Works out, for each portal filed under a town that has an area round it, whether it is on the town's ground or the area's. It
    // takes a moment (two map files for each pair), so it is done in the background, and the connections are built when it is done.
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
                if (from != twins.end()) {
                    checks.push_back({index, true, entry.from_map, from->second, entry.from_x, entry.from_y, entry.from_wm_x, entry.from_wm_y, false});
                }
                if (to != twins.end()) {
                    checks.push_back({index, false, entry.to_map, to->second, entry.to_x, entry.to_y, entry.to_wm_x, entry.to_wm_y, false});
                }
            }
        }
        if (check_stage == 1) {
            // the archive is read through the game's own file, which is not there yet when the companion starts
            if (GameDat::IsLoaded()) {
                check_stage = 2;
                Worker::Enqueue([] {
                    const auto began = GetTickCount64();
                    std::map<uint32_t, std::vector<MapGrid::Trapezoid>> pieces;
                    const auto ground = [&pieces](const uint32_t map, const float x, const float y) {
                        const auto file = WorldMap::FileId(static_cast<GW::Constants::MapID>(map));
                        if (!file) {
                            return -1;
                        }
                        auto found = pieces.find(map);
                        if (found == pieces.end()) {
                            if (pieces.size() > 8) {
                                pieces.clear();
                            }
                            std::vector<MapGrid::Trapezoid> read;
                            if (!MapGrid::ReadFilePieces(file, read)) {
                                read.clear();
                            }
                            found = pieces.emplace(map, std::move(read)).first;
                        }
                        if (found->second.empty()) {
                            return -1;
                        }
                        return MapGrid::OnGround(found->second, x, y, 250.f) ? 1 : 0;
                    };
                    size_t kept = 0;
                    std::vector<SideCheck> done;
                    {
                        std::scoped_lock lock(check_mutex);
                        done = checks;
                    }
                    // grouped by map, so that each file is read once
                    std::ranges::sort(done, [](const SideCheck& a, const SideCheck& b) { return std::tie(a.town, a.area) < std::tie(b.town, b.area); });
                    for (auto& check : done) {
                        const auto on_town = ground(check.town, check.x, check.y);
                        const auto on_area = ground(check.area, check.x, check.y);
                        check.keep_in_town = on_town == 1 && on_area == 0;
                        {
                            ImVec2 low{}, high{};
                            const bool has = WorldMap::Bounds(static_cast<GW::Constants::MapID>(check.area), low, high);
                            Log::Log("world map: portal at %.0f,%.0f (world map %.0f,%.0f) filed under map %u (ground there: %d) with area map %u (ground there: %d); the area on the world map: %s %.0f,%.0f to %.0f,%.0f", check.x, check.y, check.world_x, check.world_y, check.town, on_town, check.area, on_area,
                                     has ? "yes" : "none", low.x, low.y, high.x, high.y);
                        }
                        if (check.keep_in_town) {
                            kept++;
                            Log::Log("world map: the portal at %.0f,%.0f filed under map %u is on its ground and not on map %u's: it stays there", check.x, check.y, check.town, check.area);
                        }
                    }
                    {
                        std::scoped_lock lock(check_mutex);
                        for (const auto& result : done) {
                            for (auto& check : checks) {
                                if (check.entry == result.entry && check.from_side == result.from_side) {
                                    check.keep_in_town = result.keep_in_town;
                                }
                            }
                        }
                        check_stage = 3;
                    }
                    Log::Log("world map: %zu portals of towns checked against the ground in %llu ms, %zu stay in their town", done.size(), GetTickCount64() - began, kept);
                });
            }
            else if (GetTickCount64() - check_started > 30000) {
                Log::Log("world map: the archive could not be read, the portals of towns are moved to the area round them");
                check_stage = 3;
            }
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
        adjacency[entry.from_map].push_back({entry.to_map, distance});
        if (!connection.one_way) {
            adjacency[entry.to_map].push_back({entry.from_map, distance});
        }
        connections.push_back(connection);
    }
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
    for (const auto& connection : connections) {
        if (connection.from == from && connection.to == to) {
            positions.push_back(connection.from_game);
        }
        else if (!connection.one_way && connection.to == from && connection.from == to) {
            positions.push_back(connection.to_game);
        }
    }
    return !positions.empty();
}
