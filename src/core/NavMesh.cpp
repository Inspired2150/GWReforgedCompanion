#include "NavMesh.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <queue>

namespace {
    using NavMesh::Link;
    using NavMesh::Mesh;
    using NavMesh::Point;
    using NavMesh::Trapezoid;

    constexpr float kKeepOff = 40.f; // how far a route stays from the end of an edge it passes through

    float LeftAt(const Trapezoid& t, const float y)
    {
        const auto height = t.yt - t.yb;
        return height > 0.f ? t.xbl + (t.xtl - t.xbl) * std::clamp((y - t.yb) / height, 0.f, 1.f) : std::min(t.xbl, t.xtl);
    }

    float RightAt(const Trapezoid& t, const float y)
    {
        const auto height = t.yt - t.yb;
        return height > 0.f ? t.xbr + (t.xtr - t.xbr) * std::clamp((y - t.yb) / height, 0.f, 1.f) : std::max(t.xbr, t.xtr);
    }

    // The nearest point of a trapezoid to a point
    Point Nearest(const Trapezoid& t, const Point p)
    {
        const auto y = std::clamp(p.y, t.yb, t.yt);
        return {std::clamp(p.x, LeftAt(t, y), std::max(LeftAt(t, y), RightAt(t, y))), y};
    }

    float Distance(const Point a, const Point b)
    {
        return std::hypot(a.x - b.x, a.y - b.y);
    }

    Point Between(const Point a, const Point b, const float f)
    {
        return {a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
    }

    // Whether two trapezoids joined by a passage lie edge to edge. Otherwise they lie one on top of the other, as the
    // flat slivers at the ends of a bridge do.
    bool EdgeToEdge(const Trapezoid& from, const Trapezoid& to, const bool rightwards, const float low, const float high)
    {
        if (high - low < 8.f) {
            return false;
        }
        for (const auto y : {low, (low + high) / 2.f, high}) {
            const auto ours = rightwards ? RightAt(from, y) : LeftAt(from, y);
            const auto theirs = rightwards ? LeftAt(to, y) : RightAt(to, y);
            if (std::abs(ours - theirs) < 60.f) {
                return true;
            }
        }
        return false;
    }

    // The stretch two connected trapezoids share, with its ends named as seen walking from the first into the second
    Link SharedEdge(const Trapezoid& from, const Trapezoid& to, const int index, const NavMesh::Side side_given)
    {
        Point a, b; // the two ends
        Point way;  // the direction of travel
        if (side_given == NavMesh::Side::Above || side_given == NavMesh::Side::Below) {
            const bool above = side_given == NavMesh::Side::Above;
            const auto y = above ? from.yt : from.yb;
            const auto low = std::max(above ? from.xtl : from.xbl, above ? to.xbl : to.xtl);
            const auto high = std::min(above ? from.xtr : from.xbr, above ? to.xbr : to.xtr);
            a = {std::min(low, (low + high) / 2.f), y};
            b = {std::max(high, (low + high) / 2.f), y};
            way = {0.f, above ? 1.f : -1.f};
        }
        else {
            // side by side: a passage between two planes
            const bool rightwards = side_given == NavMesh::Side::Right;
            const auto low = std::max(from.yb, to.yb);
            const auto high = std::min(from.yt, to.yt);
            if (EdgeToEdge(from, to, rightwards, low, high)) {
                a = {rightwards ? RightAt(from, low) : LeftAt(from, low), low};
                b = {rightwards ? RightAt(from, high) : LeftAt(from, high), high};
            }
            else {
                // on top of one another: pass through the middle of what they have in common
                const auto y = (low + high) / 2.f;
                const auto x = (std::max(LeftAt(from, y), LeftAt(to, y)) + std::min(RightAt(from, y), RightAt(to, y))) / 2.f;
                a = b = Nearest(from, {x, y});
            }
            way = {rightwards ? 1.f : -1.f, 0.f};
        }
        // keep off the ends, where the walls are
        const auto length = Distance(a, b);
        if (length > 0.f) {
            const auto inset = std::min(kKeepOff, length * 0.35f) / length;
            const auto inner_a = Between(a, b, inset);
            b = Between(b, a, inset);
            a = inner_a;
        }
        // "left" is the end that lies counter-clockwise of the way we are going
        const auto side = way.x * (a.y - b.y) - way.y * (a.x - b.x);
        return side > 0.f ? Link{index, a, b} : Link{index, b, a};
    }

    // A passage lists every trapezoid on its far side; only those that touch or overlap ours can be stepped into
    bool Meet(const Trapezoid& from, const Trapezoid& to, const NavMesh::Side side)
    {
        if (side == NavMesh::Side::Above || side == NavMesh::Side::Below) {
            return true;
        }
        const auto low = std::max(from.yb, to.yb);
        const auto high = std::min(from.yt, to.yt);
        if (high < low - 2.f) {
            return false;
        }
        for (const auto y : {low, (low + high) / 2.f, high}) {
            if (LeftAt(to, y) - RightAt(from, y) < 60.f && LeftAt(from, y) - RightAt(to, y) < 60.f) {
                return true;
            }
        }
        return false;
    }

    float Turn(const Point apex, const Point a, const Point b)
    {
        return (a.x - apex.x) * (b.y - apex.y) - (a.y - apex.y) * (b.x - apex.x); // > 0: b is counter-clockwise of a
    }

    bool Same(const Point a, const Point b)
    {
        return std::abs(a.x - b.x) < 0.5f && std::abs(a.y - b.y) < 0.5f;
    }

    // Pulls a path tight through the edges it has to cross (the "funnel" method)
    void PullTight(const std::vector<std::pair<Point, Point>>& edges, std::vector<Point>& route)
    {
        Point apex = edges.front().first;
        Point left = apex, right = apex;
        size_t apex_at = 0, left_at = 0, right_at = 0;
        route.push_back(apex);
        for (size_t i = 1; i < edges.size(); i++) {
            const auto [next_left, next_right] = edges[i];

            if (Turn(apex, right, next_right) >= 0.f) { // the right side closes in
                if (Same(apex, right) || Turn(apex, left, next_right) < 0.f) {
                    right = next_right;
                    right_at = i;
                }
                else { // it has crossed the left side: the left corner is on the path
                    apex = left;
                    apex_at = left_at;
                    route.push_back(apex);
                    left = right = apex;
                    left_at = right_at = apex_at;
                    i = apex_at;
                    continue;
                }
            }
            if (Turn(apex, left, next_left) <= 0.f) { // the left side closes in
                if (Same(apex, left) || Turn(apex, right, next_left) > 0.f) {
                    left = next_left;
                    left_at = i;
                }
                else {
                    apex = right;
                    apex_at = right_at;
                    route.push_back(apex);
                    left = right = apex;
                    left_at = right_at = apex_at;
                    i = apex_at;
                    continue;
                }
            }
        }
        const auto goal = edges.back().first;
        if (!Same(route.back(), goal)) {
            route.push_back(goal);
        }
    }

    // Score a passage where the shortest two legs from entry to goal would cross it.
    // Charging for a trip to each midpoint makes wide, staggered rooms look like detours.
    Point Crossing(const Link& link, const Point entry, const Point goal)
    {
        const auto a = link.left;
        const auto b = link.right;
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float length_squared = dx * dx + dy * dy;
        if (length_squared == 0.f) {
            return a;
        }
        // Absolute distances also cover a goal on the entry side: reflect it across
        // the edge before intersecting. The common edge length cancels in the ratio.
        const float from_edge = std::abs(Turn(a, b, entry));
        const float to_edge = std::abs(Turn(a, b, goal));
        const float sum = from_edge + to_edge;
        const auto point = sum > 0.f ? Between(entry, goal, from_edge / sum) : entry;
        const float along = ((point.x - a.x) * dx + (point.y - a.y) * dy) / length_squared;
        return Between(a, b, std::clamp(along, 0.f, 1.f));
    }

    bool Search(const Mesh& mesh, const int start, const Point from, const int target, const Point to, const std::vector<uint8_t>& closed, std::vector<std::pair<Point, Point>>& edges, std::vector<int>& went)
    {
        const auto count = mesh.trapezoids.size();
        std::vector<float> cost(count, FLT_MAX);
        std::vector<int> parent(count, -1);
        std::vector<const Link*> through(count, nullptr);
        std::vector<Point> entry(count);
        std::vector<uint8_t> done(count, 0);
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
        cost[start] = 0.f;
        entry[start] = from;
        open.push({Distance(from, to), start});
        while (!open.empty()) {
            const auto at = open.top().second;
            open.pop();
            if (done[at]) {
                continue;
            }
            done[at] = 1;
            if (at == target) {
                break;
            }
            for (const auto& link : mesh.links[at]) {
                const auto next = link.to;
                const auto plane = static_cast<size_t>(mesh.trapezoids[next].plane);
                if (done[next] || (mesh.trapezoids[next].plane != mesh.trapezoids[at].plane && plane < closed.size() && closed[plane])) {
                    continue;
                }
                const auto crossing = Crossing(link, entry[at], to);
                const auto so_far = cost[at] + Distance(entry[at], crossing);
                if (so_far < cost[next]) {
                    cost[next] = so_far;
                    parent[next] = at;
                    through[next] = &link;
                    entry[next] = crossing;
                    open.push({so_far + Distance(crossing, to), next});
                }
            }
        }
        if (start != target && parent[target] < 0) {
            return false;
        }
        edges.clear();
        edges.push_back({to, to});
        went.clear();
        for (int at = target; at != start; at = parent[at]) {
            edges.push_back({through[at]->left, through[at]->right});
            went.push_back(at);
        }
        edges.push_back({from, from});
        went.push_back(start);
        std::ranges::reverse(edges);
        std::ranges::reverse(went);
        return true;
    }
} // namespace

NavMesh::Mesh NavMesh::Build(std::vector<Trapezoid> trapezoids, const std::vector<Connection>& connections)
{
    Mesh mesh;
    mesh.trapezoids = std::move(trapezoids);
    mesh.links.resize(mesh.trapezoids.size());
    const auto count = static_cast<int>(mesh.trapezoids.size());
    for (const auto& [from, to, side] : connections) {
        if (from < 0 || to < 0 || from >= count || to >= count || from == to || !Meet(mesh.trapezoids[from], mesh.trapezoids[to], side)) {
            continue;
        }
        if (std::ranges::any_of(mesh.links[from], [to](const Link& link) { return link.to == to; })) {
            continue;
        }
        mesh.links[from].push_back(SharedEdge(mesh.trapezoids[from], mesh.trapezoids[to], to, side));
    }
    return mesh;
}

int NavMesh::Locate(const Mesh& mesh, const Point point, const int plane, const std::vector<uint8_t>* among)
{
    int best = -1;
    float best_score = FLT_MAX;
    for (size_t i = 0; i < mesh.trapezoids.size(); i++) {
        if (among && !(*among)[i]) {
            continue;
        }
        const auto& t = mesh.trapezoids[i];
        const auto distance = Distance(point, Nearest(t, point));
        // being on the right plane counts for more than a few steps of distance
        const auto score = distance + (plane >= 0 && t.plane != plane ? 24.f : 0.f);
        if (score < best_score) {
            best_score = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

std::vector<uint8_t> NavMesh::Reachable(const Mesh& mesh, const int start, const std::vector<uint8_t>& closed)
{
    std::vector<uint8_t> reached(mesh.trapezoids.size(), 0);
    if (start < 0 || start >= static_cast<int>(mesh.trapezoids.size())) {
        return reached;
    }
    std::vector<int> queue{start};
    reached[start] = 1;
    for (size_t head = 0; head < queue.size(); head++) {
        const auto at = queue[head];
        for (const auto& link : mesh.links[at]) {
            const auto plane = static_cast<size_t>(mesh.trapezoids[link.to].plane);
            if (reached[link.to] || (mesh.trapezoids[link.to].plane != mesh.trapezoids[at].plane && plane < closed.size() && closed[plane])) {
                continue;
            }
            reached[link.to] = 1;
            queue.push_back(link.to);
        }
    }
    return reached;
}

bool NavMesh::FindRoute(const Mesh& mesh, const Point from, const int from_plane, const Point to, const std::vector<uint8_t>& closed, std::vector<Point>& route)
{
    route.clear();
    const auto start = Locate(mesh, from, from_plane);
    if (start < 0) {
        return false;
    }
    const std::vector<uint8_t> none;
    // first with the doors as they are; if the goal is cut off by one, as if they were all open
    for (const auto* doors : {&closed, &none}) {
        const auto reached = Reachable(mesh, start, *doors);
        const auto target = Locate(mesh, to, -1, &reached);
        if (target < 0) {
            return false;
        }
        const auto short_of_it = Distance(to, Nearest(mesh.trapezoids[target], to));
        if (doors == &closed && short_of_it > 400.f && !closed.empty()) {
            continue;
        }
        std::vector<std::pair<Point, Point>> edges;
        std::vector<int> went;
        if (!Search(mesh, start, from, target, Nearest(mesh.trapezoids[target], to), *doors, edges, went)) {
            return false;
        }
        if (doors == &none) {
            // this way goes through something shut: stop there, at the door, rather than draw the line through it
            for (size_t i = 0; i + 1 < went.size(); i++) {
                const auto& here = mesh.trapezoids[went[i]];
                const auto& next = mesh.trapezoids[went[i + 1]];
                const auto plane = static_cast<size_t>(next.plane);
                if (next.plane != here.plane && plane < closed.size() && closed[plane]) {
                    const auto door = Between(edges[i + 1].first, edges[i + 1].second, 0.5f);
                    edges.resize(i + 1);
                    edges.push_back({door, door});
                    break;
                }
            }
        }
        PullTight(edges, route);
        return route.size() >= 1;
    }
    return false;
}
