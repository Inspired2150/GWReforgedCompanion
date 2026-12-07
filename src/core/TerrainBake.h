#pragma once

#include <cstdint>
#include <functional>
#include <vector>

// A picture of a zone's ground seen from above, built from its map file: the game's own ground textures blended the way
// they are laid over the height map, and lit so that hills and cliffs stand out. Uses nothing but the bytes it is given.
namespace TerrainBake {
    // Reads one ground texture from the game archive, as 0xAARRGGBB pixels.
    using LoadGround = std::function<bool(uint32_t file_id, std::vector<uint32_t>& argb, int& width, int& height)>;

    struct Image {
        float min_x = 0.f; // the ground the picture covers, in game units
        float min_y = 0.f;
        float max_x = 0.f;
        float max_y = 0.f;
        int width = 0;
        int height = 0;
        std::vector<uint32_t> pixels; // 0xAARRGGBB, opaque, row 0 is the northern edge (max_y)
    };

    // False if the map file holds no terrain that can be read.
    bool Bake(const uint8_t* map_file, size_t size, const LoadGround& load, Image& out);
} // namespace TerrainBake
