#pragma once

#include "MapGrid.h"

// The painted ground of the zone you are in (see TerrainBake), built once per map in the background and shared by the
// minimap and the mission map. Everything here is for the render thread.
namespace GroundPicture {
    struct Picture {
        float min_x = 0.f; // the ground it covers, in game units
        float min_y = 0.f;
        float max_x = 0.f;
        float max_y = 0.f;
        IDirect3DTexture9* whole = nullptr;    // the whole zone, fading out at its edges
        IDirect3DTexture9* walkable = nullptr; // only where you can walk
    };

    // False until the picture of the grid's map is ready. The first call for a map starts building it.
    bool Get(const std::shared_ptr<const MapGrid::Grid>& grid, Picture& out);

    using ToScreen = std::function<ImVec2(float x, float y)>;

    // One of the picture's two layers, laid over a north-up or turned map.
    void Draw(ImDrawList* draw_list, const Picture& picture, IDirect3DTexture9* layer, const ToScreen& to_screen, float strength, float brightness);
} // namespace GroundPicture
