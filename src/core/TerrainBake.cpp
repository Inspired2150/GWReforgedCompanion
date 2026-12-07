#include "TerrainBake.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// The terrain chunks of a map file follow GuildWarsMapBrowser's description of them (see gamedat/README.md).

namespace {
    constexpr uint32_t kMapInfoChunk = 0x2000000C;
    constexpr uint32_t kTerrainChunk = 0x20000002;
    constexpr uint32_t kGroundNamesChunk = 0x21000002;

    constexpr int kBlock = 32;       // the height map is stored as blocks of 32 x 32 samples
    constexpr int kPerSample = 3;    // pixels between two samples of the height map
    constexpr int kRepeat = 8;       // samples one ground texture covers before it repeats
    constexpr int kTile = kPerSample * kRepeat;
    constexpr float kGain = 1.7f;    // the ground textures are dark; whoever draws the picture can only darken it

    struct Chunk {
        const uint8_t* data = nullptr;
        size_t size = 0;
    };

    Chunk Find(const uint8_t* file, const size_t size, const uint32_t wanted)
    {
        size_t at = 5;
        while (at + 8 <= size) {
            uint32_t id, length;
            memcpy(&id, file + at, 4);
            memcpy(&length, file + at + 4, 4);
            if (length > size - at - 8) {
                break;
            }
            if (id == wanted) {
                return {file + at + 8, length};
            }
            at += 8 + static_cast<size_t>(length);
        }
        return {};
    }

    template <class T>
    bool Get(const Chunk& chunk, const size_t at, T& value)
    {
        if (at > chunk.size || sizeof(T) > chunk.size - at) {
            return false;
        }
        memcpy(&value, chunk.data + at, sizeof(T));
        return true;
    }

    // Puts block-ordered samples into rows, the northernmost row first
    template <class T>
    std::vector<T> Unblock(const uint8_t* data, const int width, const int height)
    {
        std::vector<T> out(static_cast<size_t>(width) * height);
        size_t index = 0;
        for (int block_row = 0; block_row < height; block_row += kBlock) {
            for (int block_column = 0; block_column < width; block_column += kBlock) {
                for (int row = block_row; row < block_row + kBlock; row++) {
                    memcpy(&out[static_cast<size_t>(row) * width + block_column], data + index * sizeof(T), kBlock * sizeof(T));
                    index += kBlock;
                }
            }
        }
        return out;
    }

    struct Tile {
        float rgb[kTile * kTile][3];
    };

    void Shrink(const std::vector<uint32_t>& argb, const int width, const int height, Tile& tile)
    {
        for (int y = 0; y < kTile; y++) {
            const auto y0 = y * height / kTile;
            const auto y1 = std::max(y0 + 1, (y + 1) * height / kTile);
            for (int x = 0; x < kTile; x++) {
                const auto x0 = x * width / kTile;
                const auto x1 = std::max(x0 + 1, (x + 1) * width / kTile);
                float sum[3] = {};
                for (int sy = y0; sy < y1; sy++) {
                    for (int sx = x0; sx < x1; sx++) {
                        const auto pixel = argb[static_cast<size_t>(sy) * width + sx];
                        sum[0] += static_cast<float>((pixel >> 16) & 0xFF);
                        sum[1] += static_cast<float>((pixel >> 8) & 0xFF);
                        sum[2] += static_cast<float>(pixel & 0xFF);
                    }
                }
                const auto count = static_cast<float>((y1 - y0) * (x1 - x0));
                for (int channel = 0; channel < 3; channel++) {
                    tile.rgb[y * kTile + x][channel] = sum[channel] / count;
                }
            }
        }
    }

    // How brightly each sample is lit by a sun in the north west
    std::vector<float> Shade(const std::vector<float>& heights, const int width, const int height, const float spacing_x, const float spacing_y)
    {
        const float light[3] = {-0.503f, 0.503f, 0.704f}; // east, north, up
        std::vector<float> shade(heights.size());
        // heights in the file grow downwards
        const auto elevation = [&](const int x, const int y) { return -heights[static_cast<size_t>(std::clamp(y, 0, height - 1)) * width + std::clamp(x, 0, width - 1)]; };
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                const auto east = (elevation(x + 1, y) - elevation(x - 1, y)) / (2.f * spacing_x);
                const auto north = (elevation(x, y - 1) - elevation(x, y + 1)) / (2.f * spacing_y);
                const auto lit = (-east * light[0] - north * light[1] + light[2]) / std::sqrt(east * east + north * north + 1.f);
                shade[static_cast<size_t>(y) * width + x] = std::clamp(1.f + (lit - light[2]) * 0.9f, 0.45f, 1.45f);
            }
        }
        return shade;
    }
} // namespace

bool TerrainBake::Bake(const uint8_t* map_file, const size_t size, const LoadGround& load, Image& out)
{
    if (!map_file || size < 13 || memcmp(map_file, "ffna", 4) != 0) {
        return false;
    }
    const auto info = Find(map_file, size, kMapInfoChunk);
    const auto terrain = Find(map_file, size, kTerrainChunk);
    const auto names = Find(map_file, size, kGroundNamesChunk);
    float bounds[4];
    uint32_t width = 0, height = 0;
    if (!Get(info, 5, bounds) || !Get(terrain, 13, width) || !Get(terrain, 17, height) || !names.data || names.size < 11) {
        return false;
    }
    if (width < kBlock || height < kBlock || width > 2048 || height > 2048 || width % kBlock || height % kBlock || bounds[2] <= bounds[0] || bounds[3] <= bounds[1]) {
        return false;
    }
    const auto samples = static_cast<size_t>(width) * height;

    // the heights, then which ground texture lies on each sample, each behind a tag byte and a size
    constexpr size_t heights_at = 44;
    const auto textures_at = heights_at + samples * 4 + 5;
    uint32_t texture_count = 0;
    if (!Get(terrain, textures_at - 4, texture_count) || texture_count != samples || textures_at + samples > terrain.size) {
        return false;
    }
    const auto columns = static_cast<int>(width);
    const auto rows = static_cast<int>(height);
    const auto heights = Unblock<float>(terrain.data + heights_at, columns, rows);
    const auto ground = Unblock<uint8_t>(terrain.data + textures_at, columns, rows);

    std::vector<Tile> tiles;
    std::vector<uint32_t> argb;
    for (size_t at = 5; at + 6 <= names.size; at += 6) {
        uint16_t low, high;
        memcpy(&low, names.data + at, 2);
        memcpy(&high, names.data + at + 2, 2);
        const auto file_id = static_cast<uint32_t>(low) - 0xFF00FF + static_cast<uint32_t>(high) * 0xFF00;
        // a few maps list a normal map first, which is not one of the numbered ground textures
        if (file_id == 0x25E09 || file_id == 0x28615 || file_id == 0x46DB6) {
            continue;
        }
        auto& tile = tiles.emplace_back();
        int tile_width = 0, tile_height = 0;
        if (load(file_id, argb, tile_width, tile_height) && tile_width > 0 && tile_height > 0 && argb.size() >= static_cast<size_t>(tile_width) * tile_height) {
            Shrink(argb, tile_width, tile_height, tile);
        }
        else {
            for (auto& pixel : tile.rgb) {
                pixel[0] = pixel[1] = pixel[2] = 70.f;
            }
        }
    }
    if (tiles.empty()) {
        return false;
    }

    out.min_x = bounds[0];
    out.min_y = bounds[1];
    out.max_x = bounds[2];
    out.max_y = bounds[3];
    out.width = columns * kPerSample;
    out.height = rows * kPerSample;
    out.pixels.resize(static_cast<size_t>(out.width) * out.height);
    const auto shade = Shade(heights, columns, rows, (bounds[2] - bounds[0]) / static_cast<float>(width), (bounds[3] - bounds[1]) / static_cast<float>(height));

    for (int y = 0; y < out.height; y++) {
        const auto fy = (static_cast<float>(y) + 0.5f) / kPerSample;
        const auto y0 = std::min(static_cast<int>(fy), rows - 1);
        const auto y1 = std::min(y0 + 1, rows - 1);
        const auto ty = fy - static_cast<float>(y0);
        for (int x = 0; x < out.width; x++) {
            const auto fx = (static_cast<float>(x) + 0.5f) / kPerSample;
            const auto x0 = std::min(static_cast<int>(fx), columns - 1);
            const auto x1 = std::min(x0 + 1, columns - 1);
            const auto tx = fx - static_cast<float>(x0);

            const size_t corners[4] = {static_cast<size_t>(y0) * columns + x0, static_cast<size_t>(y0) * columns + x1, static_cast<size_t>(y1) * columns + x0, static_cast<size_t>(y1) * columns + x1};
            const float weights[4] = {(1.f - tx) * (1.f - ty), tx * (1.f - ty), (1.f - tx) * ty, tx * ty};
            const auto in_tile = (y % kTile) * kTile + x % kTile;
            float colour[3] = {};
            float light = 0.f;
            for (int corner = 0; corner < 4; corner++) {
                const auto& tile = tiles[std::min<size_t>(ground[corners[corner]], tiles.size() - 1)];
                for (int channel = 0; channel < 3; channel++) {
                    colour[channel] += tile.rgb[in_tile][channel] * weights[corner];
                }
                light += shade[corners[corner]] * weights[corner];
            }
            uint32_t pixel = 0xFF000000u;
            for (int channel = 0; channel < 3; channel++) {
                pixel |= static_cast<uint32_t>(std::clamp(colour[channel] * light * kGain, 0.f, 255.f)) << (16 - channel * 8);
            }
            out.pixels[static_cast<size_t>(y) * out.width + x] = pixel;
        }
    }
    return true;
}
