#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/MapMgr.h>

#include "NavMesh.h"

// The walkable area of the current map as a grid of cells, read from the game's own pathing data, and a route finder
// over it. It is what the minimap draws the ground from and what navigation finds its way across.
namespace MapGrid {
    struct Grid {
        GW::Constants::MapID map_id{};
        float min_x = 0.f;
        float min_y = 0.f;
        float cell = 0.f;
        int width = 0;
        int height = 0;
        std::vector<uint8_t> walkable; // width * height, row 0 is the lowest y; 2 is ground you cannot get to from here

        // For the map you are on: how its pieces connect, which planes are shut, and which pieces you can get to. Cells
        // with only cut-off ground are marked 2, so that the maps can show it fainter.
        std::shared_ptr<const NavMesh::Mesh> mesh;
        std::vector<uint8_t> closed;
        std::vector<uint8_t> reachable;

        [[nodiscard]] float MaxX() const { return min_x + static_cast<float>(width) * cell; }
        [[nodiscard]] float MaxY() const { return min_y + static_cast<float>(height) * cell; }
        [[nodiscard]] bool Walkable(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height && walkable[static_cast<size_t>(y) * width + x] != 0; }
    };

    // Call every game frame: notices a new map and builds its grid.
    void Update();

    // The current map's grid once it is ready. Immutable, so it can be handed to a worker thread.
    std::shared_ptr<const Grid> Current();

    // Builds a grid from pathing planes that are not the current map's (e.g. a map context loaded from the DAT).
    std::shared_ptr<Grid> BuildForMap(GW::Constants::MapID map_id, const GW::PathingMapArray& planes);

    struct Trapezoid {
        float XTL, XTR, YT, XBL, XBR, YB;
    };

    enum class LoadState { Pending, Ready, Failed };

    // The grid of any map, read from the game archive by its file id (see WorldMap::FileId). The first call starts the
    // read on a background thread and returns Pending; ask again until it is Ready or Failed.
    LoadState ForMap(GW::Constants::MapID map_id, uint32_t file_id, std::shared_ptr<const Grid>& grid);

    // How many walkable pieces the map in an archive file has; 0 if it is not a map. Reads the archive.
    size_t FileTrapezoidCount(uint32_t file_id);

    // The walkable pieces of a map in the archive, without making a grid of them; false if the file is not a map.
    bool ReadFilePieces(uint32_t file_id, std::vector<Trapezoid>& out);
    // Whether a point is on ground in such a list, or within `tolerance` game units of it.
    bool OnGround(const std::vector<Trapezoid>& pieces, float x, float y, float tolerance);

    // Increases whenever a new grid is built, so callers can tell their cached results are stale.
    uint32_t Version();

    // The shortest walk from one point to another, as a list of points from start to goal. False if there is none.
    // With allow_partial, a goal that cannot be reached is walked as near to as the ground allows, and the rest is a straight line.
    bool FindRoute(const Grid& grid, const ImVec2& from, const ImVec2& to, std::vector<ImVec2>& route, int from_plane = -1, bool allow_partial = false);
} // namespace MapGrid
