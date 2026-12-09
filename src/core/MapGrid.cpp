#include "Common.h"

#include <queue>

#include <GWCA/Context/MapContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Pathing.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "GameDat.h"
#include "MapGrid.h"
#include "Worker.h"

namespace {
    std::mutex mutex;
    ULONGLONG next_check = 0;
    std::shared_ptr<const MapGrid::Grid> current;
    std::atomic<uint32_t> version{0};
    GW::Constants::MapID built_for{};
    bool built = false;

    std::vector<MapGrid::Trapezoid> Collect(const GW::PathingMapArray& planes)
    {
        std::vector<MapGrid::Trapezoid> all;
        for (const auto& plane : planes) {
            for (uint32_t i = 0; i < plane.trapezoid_count; i++) {
                const auto& t = plane.trapezoids[i];
                all.push_back({t.XTL, t.XTR, t.YT, t.XBL, t.XBR, t.YB});
            }
        }
        return all;
    }

    // all of the ground; where `reached` is given, what is not in it is marked as cut off
    std::shared_ptr<MapGrid::Grid> Build(const std::vector<MapGrid::Trapezoid>& all, const std::vector<MapGrid::Trapezoid>* reached = nullptr)
    {
        float min_x = FLT_MAX, min_y = FLT_MAX, max_x = -FLT_MAX, max_y = -FLT_MAX;
        const size_t trapezoids = all.size();
        for (const auto& t : all) {
            min_x = std::min({min_x, t.XBL, t.XTL});
            max_x = std::max({max_x, t.XBR, t.XTR});
            min_y = std::min(min_y, t.YB);
            max_y = std::max(max_y, t.YT);
        }
        if (!trapezoids || max_x <= min_x || max_y <= min_y) {
            return nullptr;
        }
        auto grid = std::make_shared<MapGrid::Grid>();
        // about 900 cells along the longer side, never finer than 24 game units
        grid->cell = std::max(24.f, std::ceil(std::max(max_x - min_x, max_y - min_y) / 900.f));
        grid->min_x = min_x;
        grid->min_y = min_y;
        grid->width = static_cast<int>(std::ceil((max_x - min_x) / grid->cell)) + 1;
        grid->height = static_cast<int>(std::ceil((max_y - min_y) / grid->cell)) + 1;
        grid->walkable.assign(static_cast<size_t>(grid->width) * grid->height, 0);

        const auto cell = grid->cell;
        for (int pass = 0; pass < (reached ? 2 : 1); pass++) {
            const auto value = static_cast<uint8_t>(reached && pass == 0 ? 2 : 1);
            for (const auto& t : pass == 0 ? all : *reached) {
                const auto height = t.YT - t.YB;
                const auto first_row = std::clamp(static_cast<int>(std::floor((t.YB - min_y) / cell)), 0, grid->height - 1);
                const auto last_row = std::clamp(static_cast<int>(std::floor((t.YT - min_y) / cell)), 0, grid->height - 1);
                for (int row = first_row; row <= last_row; row++) {
                    // the trapezoid's slice that falls inside this row, widest extent of its two ends
                    const auto y0 = std::max(t.YB, min_y + static_cast<float>(row) * cell);
                    const auto y1 = std::min(t.YT, min_y + static_cast<float>(row + 1) * cell);
                    const auto at = [&](const float y, float& left, float& right) {
                        const auto f = height > 0.f ? std::clamp((y - t.YB) / height, 0.f, 1.f) : 0.f;
                        left = t.XBL + (t.XTL - t.XBL) * f;
                        right = t.XBR + (t.XTR - t.XBR) * f;
                    };
                    float l0, r0, l1, r1;
                    at(y0, l0, r0);
                    at(y1, l1, r1);
                    const auto first_column = std::clamp(static_cast<int>(std::floor((std::min(l0, l1) - min_x) / cell)), 0, grid->width - 1);
                    const auto last_column = std::clamp(static_cast<int>(std::floor((std::max(r0, r1) - min_x) / cell)), 0, grid->width - 1);
                    auto* line = grid->walkable.data() + static_cast<size_t>(row) * grid->width;
                    for (int column = first_column; column <= last_column; column++) {
                        line[column] = value;
                    }
                }
            }
        }
        return grid;
    }


    // The pathing chunk of a map file in the archive: planes of trapezoids, stored as a stream of tagged blocks.
    bool ReadTrapezoids(const uint32_t file_id, std::vector<MapGrid::Trapezoid>& out)
    {
        std::vector<uint8_t> bytes;
        if (!GameDat::ReadFile(file_id, bytes, 1) || bytes.size() < 13 || memcmp(bytes.data(), "ffna", 4) != 0) {
            return false;
        }
        constexpr uint32_t kPathfindingChunk = 0x20000008;
        size_t offset = 5;
        const uint8_t* chunk = nullptr;
        size_t size = 0;
        while (offset + 8 <= bytes.size()) {
            uint32_t id, length;
            memcpy(&id, &bytes[offset], 4);
            memcpy(&length, &bytes[offset + 4], 4);
            if (offset + 8 + static_cast<size_t>(length) > bytes.size()) {
                break;
            }
            if (id == kPathfindingChunk) {
                chunk = &bytes[offset + 8];
                size = length;
                break;
            }
            offset += 8 + static_cast<size_t>(length);
        }
        if (!chunk || size < 12) {
            return false;
        }
        const auto u32 = [&](const size_t at, uint32_t& value) {
            if (at + 4 > size) {
                return false;
            }
            memcpy(&value, chunk + at, 4);
            return true;
        };
        const auto f32 = [&](const size_t at, float& value) {
            if (at + 4 > size) {
                return false;
            }
            memcpy(&value, chunk + at, 4);
            return true;
        };
        uint32_t signature;
        if (!u32(0, signature) || signature != 0xEEFE704C) {
            return false;
        }
        size_t at = 12;
        // each block is a tag byte and a size; returns where its data starts
        const auto block = [&](const uint8_t expected, uint32_t& block_size) {
            if (at + 5 > size || chunk[at] != expected) {
                return false;
            }
            memcpy(&block_size, chunk + at + 1, 4);
            at += 5;
            return true;
        };
        uint32_t block_size;
        if (!block(7, block_size)) {
            return false;
        }
        at += block_size;
        if (!block(8, block_size)) {
            return false;
        }
        uint32_t planes;
        if (!u32(at, planes) || planes > 256) {
            return false;
        }
        at += 4;
        for (uint32_t plane = 0; plane < planes; plane++) {
            if (!block(0, block_size) || block_size < 32) {
                return false;
            }
            uint32_t poly_count, trapezoid_count;
            if (!u32(at, poly_count) || !u32(at + 8, trapezoid_count)) {
                return false;
            }
            at += block_size;
            if (!block(11, block_size)) {
                return false;
            }
            at += static_cast<size_t>(poly_count) * 8;
            if (!block(1, block_size)) {
                return false;
            }
            at += block_size;
            if (!block(2, block_size)) {
                return false;
            }
            const auto base = at;
            for (uint32_t i = 0; i < trapezoid_count; i++) {
                const auto t = base + static_cast<size_t>(i) * 44;
                MapGrid::Trapezoid trapezoid;
                // file order: YT, YB, XTL, XTR, XBL, XBR after the neighbours and portals
                if (!f32(t + 20, trapezoid.YT) || !f32(t + 24, trapezoid.YB) || !f32(t + 28, trapezoid.XTL) || !f32(t + 32, trapezoid.XTR) || !f32(t + 36, trapezoid.XBL) || !f32(t + 40, trapezoid.XBR)) {
                    return false;
                }
                out.push_back(trapezoid);
            }
            at += block_size;
            // the search tree, the portals and the rest of this plane are not needed
            for (const uint8_t tag : std::array<uint8_t, 6>{3, 4, 5, 6, 10, 9}) {
                if (!block(tag, block_size)) {
                    return false;
                }
                at += block_size;
            }
        }
        return !out.empty();
    }

    struct Loaded {
        MapGrid::LoadState state = MapGrid::LoadState::Pending;
        std::shared_ptr<const MapGrid::Grid> grid;
        ULONGLONG failed_at = 0; // a map the game has not downloaded yet may be there later
    };
    std::unordered_map<uint32_t, Loaded> loaded_maps;

    struct Node {
        float f;
        int index;
        bool operator>(const Node& other) const { return f > other.f; }
    };

    bool NearestWalkable(const MapGrid::Grid& grid, const int x, const int y, int& out_x, int& out_y)
    {
        for (int radius = 0; radius <= 60; radius++) {
            for (int dy = -radius; dy <= radius; dy++) {
                for (int dx = -radius; dx <= radius; dx++) {
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }
                    if (grid.Walkable(x + dx, y + dy)) {
                        out_x = x + dx;
                        out_y = y + dy;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // True if a straight walk between two cells stays on walkable ground
    bool LineClear(const MapGrid::Grid& grid, int x0, int y0, const int x1, const int y1)
    {
        const auto dx = std::abs(x1 - x0);
        const auto dy = std::abs(y1 - y0);
        const auto sx = x0 < x1 ? 1 : -1;
        const auto sy = y0 < y1 ? 1 : -1;
        auto error = dx - dy;
        for (;;) {
            if (!grid.Walkable(x0, y0)) {
                return false;
            }
            if (x0 == x1 && y0 == y1) {
                return true;
            }
            const auto doubled = 2 * error;
            if (doubled > -dy) {
                error -= dy;
                x0 += sx;
            }
            if (doubled < dx) {
                error += dx;
                y0 += sy;
            }
        }
    }
} // namespace

void MapGrid::Update()
{
    const auto instance_type = GW::Map::GetInstanceType();
    if (instance_type == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto map_id = GW::Map::GetMapID();
    const auto context = GW::GetMapContext();
    const auto path = context ? context->path : nullptr;
    const auto player = GW::Agents::GetControlledCharacter();
    if (!path || !player) {
        return;
    }
    std::vector<uint8_t> closed(path->blockedPlanes.size());
    for (size_t i = 0; i < closed.size(); i++) {
        closed[i] = static_cast<uint8_t>(path->blockedPlanes[i] & 1);
    }
    const auto old = Current();
    if (built && built_for == map_id && old && old->closed == closed) {
        // still good, unless you have got somewhere it thinks you cannot (a teleport, say)
        const auto now = GetTickCount64();
        if (now < next_check || !old->mesh) {
            return;
        }
        next_check = now + 1000;
        const auto at = NavMesh::Locate(*old->mesh, {player->pos.x, player->pos.y}, static_cast<int>(player->pos.zplane));
        if (at < 0 || old->reachable[at]) {
            return;
        }
    }
    const auto planes = GW::Map::GetPathingMap();
    if (!planes || planes->size() == 0) {
        return;
    }

    // every trapezoid of every plane, and how the game says they connect
    std::vector<NavMesh::Trapezoid> pieces;
    std::vector<NavMesh::Connection> connections;
    std::unordered_map<const GW::PathingTrapezoid*, int> index;
    int plane_number = 0;
    for (const auto& plane : *planes) {
        for (uint32_t i = 0; i < plane.trapezoid_count; i++) {
            const auto& t = plane.trapezoids[i];
            index[&t] = static_cast<int>(pieces.size());
            pieces.push_back({t.XTL, t.XTR, t.YT, t.XBL, t.XBR, t.YB, plane_number});
        }
        plane_number++;
    }
    const auto connect = [&index, &connections](const int from, const GW::PathingTrapezoid* to, const NavMesh::Side side) {
        if (const auto found = index.find(to); found != index.end()) {
            connections.push_back({from, found->second, side});
        }
    };
    for (const auto& plane : *planes) {
        for (uint32_t i = 0; i < plane.trapezoid_count; i++) {
            const auto& t = plane.trapezoids[i];
            const auto from = index[&t];
            for (int n = 0; n < 4; n++) {
                if (t.adjacent[n]) {
                    connect(from, t.adjacent[n], n < 2 ? NavMesh::Side::Above : NavMesh::Side::Below);
                }
            }
            for (const auto side : {NavMesh::Side::Left, NavMesh::Side::Right}) {
                const auto number = side == NavMesh::Side::Left ? t.portal_left : t.portal_right;
                if (number >= plane.portal_count) {
                    continue;
                }
                const auto& portal = plane.portals[number];
                if ((portal.flags & 0x4) || !portal.pair || !portal.pair->trapezoids) {
                    continue;
                }
                for (uint32_t k = 0; k < portal.pair->count; k++) {
                    connect(from, portal.pair->trapezoids[k], side);
                }
            }
        }
    }
    auto mesh = std::make_shared<NavMesh::Mesh>(NavMesh::Build(std::move(pieces), connections));
    const auto start = NavMesh::Locate(*mesh, {player->pos.x, player->pos.y}, static_cast<int>(player->pos.zplane));
    auto reachable = NavMesh::Reachable(*mesh, start, closed);

    std::vector<Trapezoid> every, shown;
    for (size_t i = 0; i < mesh->trapezoids.size(); i++) {
        const auto& t = mesh->trapezoids[i];
        every.push_back({t.xtl, t.xtr, t.yt, t.xbl, t.xbr, t.yb});
        if (reachable[i]) {
            shown.push_back(every.back());
        }
    }
    auto grid = Build(every, &shown);
    if (!grid) {
        return;
    }
    grid->map_id = map_id;
    const auto total = mesh->trapezoids.size();
    grid->mesh = std::move(mesh);
    grid->closed = std::move(closed);
    grid->reachable = std::move(reachable);
    {
        std::scoped_lock lock(mutex);
        current = std::move(grid);
    }
    built = true;
    built_for = map_id;
    next_check = GetTickCount64() + 5000;
    version++;
    const auto shut = std::ranges::count(Current()->closed, uint8_t{1});
    Log::Log("map grid built for map %u: %zu of %zu pieces reachable, %zu planes shut", static_cast<unsigned>(map_id), shown.size(), total, static_cast<size_t>(shut));
}

std::shared_ptr<const MapGrid::Grid> MapGrid::Current()
{
    std::scoped_lock lock(mutex);
    return current;
}

std::shared_ptr<MapGrid::Grid> MapGrid::BuildForMap(const GW::Constants::MapID map_id, const GW::PathingMapArray& planes)
{
    auto grid = Build(Collect(planes));
    if (grid) {
        grid->map_id = map_id;
    }
    return grid;
}

bool MapGrid::ReadFilePieces(const uint32_t file_id, std::vector<Trapezoid>& out)
{
    return file_id && ReadTrapezoids(file_id, out);
}

bool MapGrid::OnGround(const std::vector<Trapezoid>& pieces, const float x, const float y, const float tolerance)
{
    const auto inside = [&pieces](const float px, const float py) {
        return std::ranges::any_of(pieces, [px, py](const Trapezoid& piece) {
            if (py < piece.YB || py > piece.YT || piece.YT <= piece.YB) {
                return false;
            }
            const auto t = (py - piece.YB) / (piece.YT - piece.YB);
            const auto left = piece.XBL + t * (piece.XTL - piece.XBL);
            const auto right = piece.XBR + t * (piece.XTR - piece.XBR);
            return px >= std::min(left, right) && px <= std::max(left, right);
        });
    };
    if (inside(x, y)) {
        return true;
    }
    if (tolerance <= 0.f) {
        return false;
    }
    for (const auto& [dx, dy] : {std::pair{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}, {0.7f, 0.7f}, {-0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, -0.7f}}) {
        if (inside(x + dx * tolerance, y + dy * tolerance)) {
            return true;
        }
    }
    return false;
}

size_t MapGrid::FileTrapezoidCount(const uint32_t file_id)
{
    std::vector<Trapezoid> all;
    return file_id && ReadTrapezoids(file_id, all) ? all.size() : 0;
}

uint32_t MapGrid::Version()
{
    return version;
}

bool MapGrid::FindRoute(const Grid& grid, const ImVec2& from, const ImVec2& to, std::vector<ImVec2>& route, const int from_plane, const bool allow_partial)
{
    route.clear();
    // on the map you are on, follow the real connections: a flat grid walks through walls
    if (grid.mesh) {
        std::vector<NavMesh::Point> way;
        if (!NavMesh::FindRoute(*grid.mesh, {from.x, from.y}, from_plane, {to.x, to.y}, grid.closed, way)) {
            return false;
        }
        for (const auto& point : way) {
            route.push_back({point.x, point.y});
        }
        if (route.size() < 2) {
            route = {from, to};
        }
        return true;
    }
    const auto cell = [&](const ImVec2& point, int& x, int& y) {
        x = static_cast<int>(std::floor((point.x - grid.min_x) / grid.cell));
        y = static_cast<int>(std::floor((point.y - grid.min_y) / grid.cell));
    };
    int start_x, start_y, goal_x, goal_y;
    cell(from, start_x, start_y);
    cell(to, goal_x, goal_y);
    if (!NearestWalkable(grid, start_x, start_y, start_x, start_y) || !NearestWalkable(grid, goal_x, goal_y, goal_x, goal_y)) {
        return false;
    }
    const auto total = static_cast<size_t>(grid.width) * grid.height;
    std::vector<float> cost(total, FLT_MAX);
    std::vector<int> parent(total, -1);
    std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
    const auto index = [&](const int x, const int y) { return y * grid.width + x; };
    const auto heuristic = [&](const int x, const int y) {
        const auto dx = static_cast<float>(std::abs(x - goal_x));
        const auto dy = static_cast<float>(std::abs(y - goal_y));
        return (dx + dy) + (1.41421356f - 2.f) * std::min(dx, dy);
    };
    const auto start = index(start_x, start_y);
    const auto goal = index(goal_x, goal_y);
    cost[static_cast<size_t>(start)] = 0.f;
    open.push({heuristic(start_x, start_y), start});

    bool found = false;
    while (!open.empty()) {
        const auto node = open.top();
        open.pop();
        if (node.index == goal) {
            found = true;
            break;
        }
        const auto x = node.index % grid.width;
        const auto y = node.index / grid.width;
        const auto base = cost[static_cast<size_t>(node.index)];
        if (node.f > base + heuristic(x, y) + 0.001f) {
            continue; // an older, worse entry
        }
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy) {
                    continue;
                }
                const auto nx = x + dx;
                const auto ny = y + dy;
                if (!grid.Walkable(nx, ny)) {
                    continue;
                }
                if (dx && dy && !(grid.Walkable(x + dx, y) && grid.Walkable(x, y + dy))) {
                    continue; // no cutting corners
                }
                const auto step = base + (dx && dy ? 1.41421356f : 1.f);
                const auto next = index(nx, ny);
                if (step < cost[static_cast<size_t>(next)]) {
                    cost[static_cast<size_t>(next)] = step;
                    parent[static_cast<size_t>(next)] = node.index;
                    open.push({step + heuristic(nx, ny), next});
                }
            }
        }
    }
    int reached = goal;
    if (!found) {
        if (!allow_partial) {
            return false;
        }
        // the goal is on ground cut off from the start: go as near to it as the ground that can be walked to allows
        float nearest = FLT_MAX;
        reached = -1;
        for (int y = 0; y < grid.height; y++) {
            for (int x = 0; x < grid.width; x++) {
                if (cost[static_cast<size_t>(index(x, y))] == FLT_MAX) {
                    continue;
                }
                const auto distance = static_cast<float>((x - goal_x) * (x - goal_x) + (y - goal_y) * (y - goal_y));
                if (distance < nearest) {
                    nearest = distance;
                    reached = index(x, y);
                }
            }
        }
        if (reached < 0) {
            return false;
        }
    }

    std::vector<int> cells;
    for (int at = reached; at != -1; at = parent[static_cast<size_t>(at)]) {
        cells.push_back(at);
    }
    std::ranges::reverse(cells);

    // For the overview on the world map the walk is kept as the ground leads it, every few cells, and not pulled taut into a ruler line
    if (allow_partial) {
        route.push_back(from);
        for (size_t i = 6; i + 1 < cells.size(); i += 6) {
            route.push_back({grid.min_x + (static_cast<float>(cells[i] % grid.width) + 0.5f) * grid.cell, grid.min_y + (static_cast<float>(cells[i] / grid.width) + 0.5f) * grid.cell});
        }
        route.push_back(to);
        return true;
    }

    // Pull the path straight: keep a cell only where the walk from the last kept cell can no longer go direct
    std::vector<int> kept{cells.front()};
    size_t anchor = 0;
    for (size_t i = 2; i < cells.size(); i++) {
        const auto ax = cells[anchor] % grid.width;
        const auto ay = cells[anchor] / grid.width;
        if (!LineClear(grid, ax, ay, cells[i] % grid.width, cells[i] / grid.width)) {
            anchor = i - 1;
            kept.push_back(cells[anchor]);
        }
    }
    if (cells.size() > 1) {
        kept.push_back(cells.back());
    }

    route.push_back(from);
    for (size_t i = 1; i + 1 < kept.size(); i++) {
        route.push_back({grid.min_x + (static_cast<float>(kept[i] % grid.width) + 0.5f) * grid.cell, grid.min_y + (static_cast<float>(kept[i] / grid.width) + 0.5f) * grid.cell});
    }
    route.push_back(to);
    return true;
}

MapGrid::LoadState MapGrid::ForMap(const GW::Constants::MapID map_id, const uint32_t file_id, std::shared_ptr<const Grid>& grid)
{
    const auto key = static_cast<uint32_t>(map_id);
    {
        std::scoped_lock lock(mutex);
        const auto found = loaded_maps.find(key);
        if (found != loaded_maps.end() && found->second.state == LoadState::Failed && GetTickCount64() - found->second.failed_at > 12000) {
            loaded_maps.erase(found); // try again
        }
        else if (found != loaded_maps.end()) {
            grid = found->second.grid;
            return found->second.state;
        }
        loaded_maps[key] = {};
    }
    if (!file_id) {
        std::scoped_lock lock(mutex);
        loaded_maps[key].state = LoadState::Failed;
        loaded_maps[key].failed_at = GetTickCount64();
        return LoadState::Failed;
    }
    Worker::Enqueue([map_id, key, file_id] {
        std::vector<Trapezoid> all;
        std::shared_ptr<Grid> built_grid;
        if (ReadTrapezoids(file_id, all)) {
            built_grid = Build(all);
        }
        if (built_grid) {
            built_grid->map_id = map_id;
        }
        Log::Log("map grid for map %u (file %u): %s, %zu trapezoids", static_cast<unsigned>(map_id), file_id, built_grid ? "ok" : "failed", all.size());
        if (!built_grid) {
            GameDat::Describe(file_id, "a map that could not be read");
        }
        std::scoped_lock lock(mutex);
        auto& entry = loaded_maps[key];
        entry.grid = built_grid;
        entry.state = built_grid ? LoadState::Ready : LoadState::Failed;
        entry.failed_at = GetTickCount64();
    });
    return LoadState::Pending;
}
