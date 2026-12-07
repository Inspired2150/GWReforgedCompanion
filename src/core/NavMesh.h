#pragma once

#include <cstdint>
#include <vector>

// The walkable ground as the game itself sees it: trapezoids, and which of them you can step between. Unlike a flat
// grid, it knows that two pieces lying side by side or over one another need not connect, so a route over it never goes
// through a wall. Uses nothing but what it is given.
namespace NavMesh {
    struct Point {
        float x = 0.f;
        float y = 0.f;
    };

    struct Trapezoid {
        float xtl, xtr, yt, xbl, xbr, yb;
        int plane;
    };

    // A step from one trapezoid to another, through the stretch of edge they share.
    struct Link {
        int to;
        Point left;
        Point right;
    };

    struct Mesh {
        std::vector<Trapezoid> trapezoids;
        std::vector<std::vector<Link>> links; // one list per trapezoid
    };

    // Which side of the first trapezoid the game says the second one is on: above or below (neighbours on the same
    // plane), or through a passage to the left or right.
    enum class Side { Above, Below, Left, Right };

    struct Connection {
        int from;
        int to;
        Side side;
    };

    // Connections in both directions, as the game lists them.
    Mesh Build(std::vector<Trapezoid> trapezoids, const std::vector<Connection>& connections);

    // The trapezoid a point is in, preferring the given plane, or else the nearest one. -1 if there is none. Only those
    // marked in `among`, when given.
    int Locate(const Mesh& mesh, Point point, int plane = -1, const std::vector<uint8_t>* among = nullptr);

    // Which trapezoids can be walked to from one. Planes marked in `closed` (doors and gates) cannot be entered.
    std::vector<uint8_t> Reachable(const Mesh& mesh, int start, const std::vector<uint8_t>& closed);

    // The way from one point to another, as points from start to goal that stay on the ground. When closed planes bar
    // the way, it leads through them, which takes you to the door. False if there is no way at all.
    bool FindRoute(const Mesh& mesh, Point from, int from_plane, Point to, const std::vector<uint8_t>& closed, std::vector<Point>& route);
} // namespace NavMesh
