#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "../core/DungeonExits.h"
#include "../core/Log.h"
#include "../core/MapGrid.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "FogOfWar.h"

namespace {
    FogOfWar::Options options;

    constexpr float kMinCell = 350.f;
    constexpr int kMaxSide = 256;

    struct Mask {
        float min_x = 0.f;
        float min_y = 0.f;
        float cell = 0.f;
        int width = 0;
        int height = 0;
        std::vector<uint8_t> seen;
        bool dirty = true;     // the picture is out of date
        bool unsaved = false;
        bool dungeon = false;
        ULONGLONG built_at = 0;
        float built_strength = -1.f;
        IDirect3DTexture9** texture = nullptr;
    };

    std::mutex mutex;
    std::map<uint32_t, Mask> masks;
    std::map<uint32_t, Mask> saved; // read from the file, adopted when the map is next entered
    bool loaded_saved = false;
    bool was_loading = false;
    bool arrived = false;
    ULONGLONG last_save = 0;

    std::filesystem::path SavePath()
    {
        return Paths::Data() / L"explored.bin";
    }

    void Load()
    {
        loaded_saved = true;
        std::ifstream file(SavePath(), std::ios::binary);
        if (!file) {
            return;
        }
        uint32_t count = 0;
        file.read(reinterpret_cast<char*>(&count), 4);
        for (uint32_t i = 0; i < count && file; i++) {
            uint32_t id = 0;
            Mask mask;
            file.read(reinterpret_cast<char*>(&id), 4);
            file.read(reinterpret_cast<char*>(&mask.min_x), 4);
            file.read(reinterpret_cast<char*>(&mask.min_y), 4);
            file.read(reinterpret_cast<char*>(&mask.cell), 4);
            file.read(reinterpret_cast<char*>(&mask.width), 4);
            file.read(reinterpret_cast<char*>(&mask.height), 4);
            if (!file || mask.width <= 0 || mask.height <= 0 || mask.width > 1024 || mask.height > 1024) {
                break;
            }
            mask.seen.resize(static_cast<size_t>(mask.width) * mask.height);
            file.read(reinterpret_cast<char*>(mask.seen.data()), static_cast<std::streamsize>(mask.seen.size()));
            if (file) {
                saved[id] = std::move(mask);
            }
        }
        Log::Log("fog of war: %zu maps with explored ground remembered", saved.size());
    }

    void Save()
    {
        std::scoped_lock lock(mutex);
        std::map<uint32_t, const Mask*> all;
        for (const auto& [id, mask] : saved) {
            all[id] = &mask;
        }
        bool any = false;
        for (auto& [id, mask] : masks) {
            if (!mask.dungeon) {
                all[id] = &mask;
                any = any || mask.unsaved;
                mask.unsaved = false;
            }
        }
        if (!any) {
            return;
        }
        std::ofstream file(SavePath(), std::ios::binary | std::ios::trunc);
        if (!file) {
            return;
        }
        const auto count = static_cast<uint32_t>(all.size());
        file.write(reinterpret_cast<const char*>(&count), 4);
        for (const auto& [id, mask] : all) {
            file.write(reinterpret_cast<const char*>(&id), 4);
            file.write(reinterpret_cast<const char*>(&mask->min_x), 4);
            file.write(reinterpret_cast<const char*>(&mask->min_y), 4);
            file.write(reinterpret_cast<const char*>(&mask->cell), 4);
            file.write(reinterpret_cast<const char*>(&mask->width), 4);
            file.write(reinterpret_cast<const char*>(&mask->height), 4);
            file.write(reinterpret_cast<const char*>(mask->seen.data()), static_cast<std::streamsize>(mask->seen.size()));
        }
    }

    // The mask of the map you are on, made when it is first needed (from the ground it has, or from what was remembered of it)
    Mask* MaskFor(const MapGrid::Grid& grid, const bool dungeon)
    {
        const auto id = static_cast<uint32_t>(grid.map_id);
        auto found = masks.find(id);
        if (found != masks.end()) {
            return &found->second;
        }
        Mask mask;
        const auto span = std::max(grid.MaxX() - grid.min_x, grid.MaxY() - grid.min_y);
        mask.cell = std::max(kMinCell, span / static_cast<float>(kMaxSide));
        mask.min_x = grid.min_x;
        mask.min_y = grid.min_y;
        mask.width = std::max(1, static_cast<int>(std::ceil((grid.MaxX() - grid.min_x) / mask.cell)));
        mask.height = std::max(1, static_cast<int>(std::ceil((grid.MaxY() - grid.min_y) / mask.cell)));
        mask.seen.assign(static_cast<size_t>(mask.width) * mask.height, 0);
        mask.dungeon = dungeon;
        if (!dungeon && options.remember) {
            if (const auto old = saved.find(id); old != saved.end() && old->second.width == mask.width && old->second.height == mask.height && std::abs(old->second.min_x - mask.min_x) < 1.f &&
                std::abs(old->second.min_y - mask.min_y) < 1.f && std::abs(old->second.cell - mask.cell) < 0.5f) {
                mask.seen = old->second.seen;
            }
        }
        mask.texture = Textures::NewSlot();
        return &masks.emplace(id, std::move(mask)).first->second;
    }
} // namespace

void FogOfWar::Init()
{
    Settings::Register("Fog of War", &options);
    CompanionWindow::RegisterPage("Fog of War", ICON_FA_CLOUD, "A soft shade over ground you have not been near", [this] { DrawPage(); }, 21.f);
}

void FogOfWar::Shutdown()
{
    Save();
}

void FogOfWar::Update(float)
{
    DungeonExits::Update();
    if (!loaded_saved) {
        std::scoped_lock lock(mutex);
        Load();
    }
    const auto instance = GW::Map::GetInstanceType();
    if (instance == GW::Constants::InstanceType::Loading) {
        was_loading = true;
        return;
    }
    if (was_loading) {
        was_loading = false;
        arrived = true;
    }
    if (instance != GW::Constants::InstanceType::Explorable) {
        return; // towns and outposts are not explored
    }
    const auto player = GW::Agents::GetControlledCharacter();
    const auto grid = MapGrid::Current();
    if (!player || !grid || grid->map_id != GW::Map::GetMapID()) {
        return;
    }
    const auto info = GW::Map::GetMapInfo(grid->map_id);
    const bool dungeon = info && info->type == GW::RegionType::Dungeon;
    {
        std::scoped_lock lock(mutex);
        auto* mask = MaskFor(*grid, dungeon);
        if (arrived) {
            arrived = false;
            if (dungeon) {
                // the level is laid out again each time you go in
                std::ranges::fill(mask->seen, 0);
                mask->dirty = true;
            }
        }
        const auto radius = std::max(options.vision, 600.f);
        const auto cells = static_cast<int>(std::ceil(radius / mask->cell));
        const auto centre_x = static_cast<int>(std::floor((player->pos.x - mask->min_x) / mask->cell));
        const auto centre_y = static_cast<int>(std::floor((player->pos.y - mask->min_y) / mask->cell));
        bool changed = false;
        for (int dy = -cells; dy <= cells; dy++) {
            for (int dx = -cells; dx <= cells; dx++) {
                const auto x = centre_x + dx;
                const auto y = centre_y + dy;
                if (x < 0 || y < 0 || x >= mask->width || y >= mask->height) {
                    continue;
                }
                const auto distance = std::hypot((static_cast<float>(x) + 0.5f) * mask->cell + mask->min_x - player->pos.x, (static_cast<float>(y) + 0.5f) * mask->cell + mask->min_y - player->pos.y);
                auto& cell = mask->seen[static_cast<size_t>(y) * mask->width + x];
                if (distance <= radius && !cell) {
                    cell = 1;
                    changed = true;
                }
            }
        }
        if (changed) {
            mask->dirty = true;
            mask->unsaved = true;
        }
    }
    if (options.remember && GetTickCount64() - last_save > 60000) {
        last_save = GetTickCount64();
        Save();
    }
}

void FogOfWar::Overlay(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const bool minimap)
{
    if (!(minimap ? options.show_on_minimap : options.show_on_mission_map) || GW::Map::GetInstanceType() != GW::Constants::InstanceType::Explorable) {
        return;
    }
    const auto grid = MapGrid::Current();
    if (!grid || grid->map_id != GW::Map::GetMapID()) {
        return;
    }
    std::scoped_lock lock(mutex);
    const auto found = masks.find(static_cast<uint32_t>(grid->map_id));
    if (found == masks.end()) {
        return;
    }
    auto& mask = found->second;
    const auto now = GetTickCount64();
    if ((mask.dirty || mask.built_strength != options.strength) && now - mask.built_at > 250) {
        mask.dirty = false;
        mask.built_at = now;
        mask.built_strength = options.strength;
        std::vector<uint32_t> pixels(static_cast<size_t>(mask.width) * mask.height, 0u);
        // beyond the edge of the map counts as unexplored, so that the shade does not fade away there
        const auto unseen = [&mask](const int x, const int y) { return x < 0 || y < 0 || x >= mask.width || y >= mask.height || !mask.seen[static_cast<size_t>(y) * mask.width + x] ? 1.f : 0.f; };
        for (int y = 0; y < mask.height; y++) {
            for (int x = 0; x < mask.width; x++) {
                // everything that is not explored is shaded, walls and rock too, and the edge of what is explored is softened
                float sum = 0.f;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        sum += unseen(x + dx, y + dy) * (dx == 0 && dy == 0 ? 4.f : (dx == 0 || dy == 0 ? 2.f : 1.f));
                    }
                }
                const auto shade = std::clamp(sum / 16.f * options.strength, 0.f, 1.f);
                pixels[static_cast<size_t>(y) * mask.width + x] = (static_cast<uint32_t>(shade * 255.f) << 24) | 0x00060A10u;
            }
        }
        Textures::QueueArgb(mask.texture, std::move(pixels), mask.width, mask.height);
    }
    if (!mask.texture || !*mask.texture) {
        return;
    }
    const auto low_x = mask.min_x;
    const auto low_y = mask.min_y;
    const auto high_x = mask.min_x + static_cast<float>(mask.width) * mask.cell;
    const auto high_y = mask.min_y + static_cast<float>(mask.height) * mask.cell;
    draw_list->AddImageQuad(*mask.texture, to_screen(low_x, low_y), to_screen(high_x, low_y), to_screen(high_x, high_y), to_screen(low_x, high_y), {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f});
    // and all round the map, where nothing has been explored, the same shade, drawn in the map's own directions so that it follows the turning of the minimap
    constexpr float kFar = 90000.f;
    const auto shade = IM_COL32(6, 10, 16, static_cast<int>(std::clamp(options.strength, 0.f, 1.f) * 255.f));
    const auto strip = [&](const float x0, const float y0, const float x1, const float y1) {
        const ImVec2 corners[4] = {to_screen(x0, y0), to_screen(x1, y0), to_screen(x1, y1), to_screen(x0, y1)};
        draw_list->AddConvexPolyFilled(corners, 4, shade);
    };
    strip(low_x - kFar, low_y - kFar, high_x + kFar, low_y);
    strip(low_x - kFar, high_y, high_x + kFar, high_y + kFar);
    strip(low_x - kFar, low_y, low_x, high_y);
    strip(high_x, low_y, high_x + kFar, high_y);
}

void FogOfWar::DrawPage()
{
    using namespace GwUi;
    BeginCard("Fog of war", ICON_FA_CLOUD);
    Toggle("On the minimap", &options.show_on_minimap);
    Toggle("On the mission map", &options.show_on_mission_map);
    SliderFloat("How dark", &options.strength, 0.05f, 0.9f, "%.2f", "How much the ground you have not been near is shaded.");
    SliderFloat("How far you see", &options.vision, 800.f, 5000.f, "%.0f", "The ground within this many game units of you counts as explored.");
    Toggle("Remember between visits", &options.remember, "Outside dungeons, whose levels change each time.");
    if (Button("Forget what is explored here")) {
        std::scoped_lock lock(mutex);
        if (const auto found = masks.find(static_cast<uint32_t>(GW::Map::GetMapID())); found != masks.end()) {
            std::ranges::fill(found->second.seen, 0);
            found->second.dirty = true;
            found->second.unsaved = true;
        }
    }
    Note("Dungeon levels start unexplored each time you go in, since they are laid out again. Towns and outposts have no fog.");
    EndCard();
}
