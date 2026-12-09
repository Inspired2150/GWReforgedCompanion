#include "Common.h"

#include "GameDat.h"
#include "GroundPicture.h"
#include "MapFiles.h"
#include "TerrainBake.h"
#include "Textures.h"
#include "Worker.h"

namespace {
    struct Built {
        GW::Constants::MapID map{};
        float min_x = 0.f;
        float min_y = 0.f;
        float max_x = 0.f;
        float max_y = 0.f;
    };

    std::mutex mutex;
    Built built;                           // what the two textures show
    std::shared_ptr<const MapGrid::Grid> wanted; // the grid last asked for
    ULONGLONG retry_at = 0; // the picture could not be made (the game has not downloaded the map yet): asked again then
    IDirect3DTexture9** whole = nullptr;
    IDirect3DTexture9** walkable = nullptr;

    // The same picture, see-through wherever you cannot walk
    std::vector<uint32_t> CutToWalkable(const TerrainBake::Image& image, const MapGrid::Grid& grid)
    {
        std::vector<uint32_t> out(image.pixels.size());
        const auto step_x = (image.max_x - image.min_x) / static_cast<float>(image.width);
        const auto step_y = (image.max_y - image.min_y) / static_cast<float>(image.height);
        for (int y = 0; y < image.height; y++) {
            const auto row = (image.max_y - (static_cast<float>(y) + 0.5f) * step_y - grid.min_y) / grid.cell - 0.5f;
            const auto row0 = static_cast<int>(std::floor(row));
            const auto ty = row - static_cast<float>(row0);
            for (int x = 0; x < image.width; x++) {
                const auto column = (image.min_x + (static_cast<float>(x) + 0.5f) * step_x - grid.min_x) / grid.cell - 0.5f;
                const auto column0 = static_cast<int>(std::floor(column));
                const auto tx = column - static_cast<float>(column0);
                const auto share = [&grid](const int x, const int y) {
                    // ground you cannot get to from here comes out fainter
                    return !grid.Walkable(x, y) ? 0.f : grid.walkable[static_cast<size_t>(y) * grid.width + x] == 2 ? 0.4f : 1.f;
                };
                const auto cover = share(column0, row0) * (1.f - tx) * (1.f - ty) + share(column0 + 1, row0) * tx * (1.f - ty) + share(column0, row0 + 1) * (1.f - tx) * ty + share(column0 + 1, row0 + 1) * tx * ty;
                const auto index = static_cast<size_t>(y) * image.width + x;
                out[index] = (image.pixels[index] & 0x00FFFFFFu) | (static_cast<uint32_t>(std::clamp(cover, 0.f, 1.f) * 255.f) << 24);
            }
        }
        return out;
    }

    // Lets the zone's picture melt into whatever is behind it instead of ending in a straight line
    void FadeEdges(TerrainBake::Image& image)
    {
        const auto fade = 0.1f * static_cast<float>(std::min(image.width, image.height));
        for (int y = 0; y < image.height; y++) {
            const auto from_row = static_cast<float>(std::min(y, image.height - 1 - y));
            for (int x = 0; x < image.width; x++) {
                const auto nearest = std::min(from_row, static_cast<float>(std::min(x, image.width - 1 - x)));
                if (nearest >= fade) {
                    continue;
                }
                const auto t = nearest / fade;
                const auto alpha = static_cast<uint32_t>(t * t * (3.f - 2.f * t) * 255.f);
                auto& pixel = image.pixels[static_cast<size_t>(y) * image.width + x];
                pixel = (pixel & 0x00FFFFFFu) | (alpha << 24);
            }
        }
    }

    void Request(const std::shared_ptr<const MapGrid::Grid>& grid)
    {
        wanted = grid;
        const auto candidates = MapFiles::Candidates(grid->map_id);
        if (!whole) {
            whole = Textures::NewSlot();
            walkable = Textures::NewSlot();
        }
        Worker::Enqueue([grid, candidates, all = whole, cut_slot = walkable] {
            const auto file_id = grid->mesh ? MapFiles::Resolve(grid->map_id, candidates, grid->mesh->trapezoids.size()) : (candidates.empty() ? 0 : candidates.front());
            std::vector<uint8_t> file;
            TerrainBake::Image image;
            if (!file_id || !GameDat::ReadFile(file_id, file, 1) || !TerrainBake::Bake(file.data(), file.size(), GameDat::ReadImage, image)) {
                Log::Log("no ground picture for map %u (file %u)", static_cast<unsigned>(grid->map_id), file_id);
                std::scoped_lock lock(mutex);
                retry_at = GetTickCount64() + 6000;
                return;
            }
            auto cut = CutToWalkable(image, *grid);
            FadeEdges(image);
            std::scoped_lock lock(mutex);
            built = {grid->map_id, image.min_x, image.min_y, image.max_x, image.max_y};
            Textures::QueueArgb(cut_slot, std::move(cut), image.width, image.height);
            Textures::QueueArgb(all, std::move(image.pixels), image.width, image.height);
            Log::Log("ground picture for map %u: %d x %d", static_cast<unsigned>(grid->map_id), image.width, image.height);
        });
    }
} // namespace

bool GroundPicture::Get(const std::shared_ptr<const MapGrid::Grid>& grid, Picture& out)
{
    if (!grid) {
        return false;
    }
    bool again = false;
    {
        std::scoped_lock lock(mutex);
        again = retry_at && GetTickCount64() > retry_at && built.map != grid->map_id;
        if (again) {
            retry_at = 0;
        }
    }
    if (grid != wanted || again) {
        Request(grid);
    }
    std::scoped_lock lock(mutex);
    if (built.map != grid->map_id || !whole || !*whole || !*walkable) {
        return false;
    }
    out = {built.min_x, built.min_y, built.max_x, built.max_y, *whole, *walkable};
    return true;
}

void GroundPicture::Draw(ImDrawList* draw_list, const Picture& picture, IDirect3DTexture9* layer, const ToScreen& to_screen, const float strength, const float brightness)
{
    const auto light = static_cast<int>(std::clamp(brightness, 0.f, 1.f) * 255.f);
    const auto color = IM_COL32(light, light, light, static_cast<int>(std::clamp(strength, 0.f, 1.f) * 255.f));
    // the picture's top row is its northern edge
    draw_list->AddImageQuad(layer, to_screen(picture.min_x, picture.max_y), to_screen(picture.max_x, picture.max_y), to_screen(picture.max_x, picture.min_y), to_screen(picture.min_x, picture.min_y), {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}, color);
}
