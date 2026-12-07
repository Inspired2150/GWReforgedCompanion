#include "Common.h"

#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Map.h>

#include "GameDat.h"
#include "GameMapIcons.h"
#include "Paths.h"
#include "Textures.h"
#include "Worker.h"

namespace {
    // The game's colours for an icon, by the number it gives: none, blue, red, yellow, teal, purple, green, none
    constexpr uint32_t kColours[] = {0, 0x3C6CFF, 0xE8362C, 0xF2D43A, 0x35D6D6, 0x9A4CF0, 0x44D04A, 0};

    std::map<std::pair<uint32_t, uint32_t>, IDirect3DTexture9**> pictures; // by file and colour

    // Takes the colour out and puts the icon's own in, leaving what is near white alone (arrows, highlights)
    void Recolour(std::vector<uint32_t>& pixels, const uint32_t colour)
    {
        const float target[3] = {static_cast<float>((colour >> 16) & 0xFF), static_cast<float>((colour >> 8) & 0xFF), static_cast<float>(colour & 0xFF)};
        for (auto& pixel : pixels) {
            const auto grey = 0.299f * static_cast<float>((pixel >> 16) & 0xFF) + 0.587f * static_cast<float>((pixel >> 8) & 0xFF) + 0.114f * static_cast<float>(pixel & 0xFF);
            const auto white = std::clamp((grey - 200.f) / 45.f, 0.f, 1.f);
            uint32_t out = pixel & 0xFF000000u;
            for (int channel = 0; channel < 3; channel++) {
                const auto tinted = std::min(255.f, target[channel] * grey / 140.f);
                out |= static_cast<uint32_t>(tinted + (grey - tinted) * white) << (16 - channel * 8);
            }
            pixel = out;
        }
    }

    // A copy of each picture the game uses, so that it can be matched to one of ours
    void Keep(const uint32_t file_id, const uint32_t option, const std::vector<uint32_t>& pixels, const int width, const int height)
    {
        const auto folder = Paths::Data() / L"map_icons";
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        FILE* file = nullptr;
        if (_wfopen_s(&file, (folder / std::format(L"{}_{}_{}x{}.bgra", file_id, option, width, height)).c_str(), L"wb") == 0 && file) {
            fwrite(pixels.data(), 4, pixels.size(), file);
            fclose(file);
        }
    }

    IDirect3DTexture9** Picture(const uint32_t file_id, const uint32_t option)
    {
        const auto colour = option < std::size(kColours) ? kColours[option] : 0u;
        auto& slot = pictures[{file_id, colour}];
        if (slot) {
            return slot;
        }
        slot = Textures::NewSlot();
        Log::Log("map icon: file %u, colour %u", file_id, option);
        Worker::Enqueue([file_id, colour, option, target = slot] {
            std::vector<uint32_t> pixels;
            int width = 0, height = 0;
            if (!GameDat::ReadImage(file_id, pixels, width, height)) {
                Log::Log("map icon: file %u could not be read", file_id);
                return;
            }
            Keep(file_id, option, pixels, width, height);
            if (colour) {
                Recolour(pixels, colour);
            }
            Textures::QueueArgb(target, std::move(pixels), width, height);
        });
        return slot;
    }
} // namespace

void GameMapIcons::Draw(ImDrawList* draw_list, const ToScreen& to_screen, const ImVec2& min, const ImVec2& max, const float size)
{
    const auto world = GW::GetWorldContext();
    if (!world) {
        return;
    }
    const auto half = size / 2.f;
    for (const auto& icon : world->mission_map_icons) {
        if (!icon.model_id || !std::isfinite(icon.X) || !std::isfinite(icon.Y)) {
            continue;
        }
        const auto picture = Picture(icon.model_id, icon.option); // asked for even when off the map, so all get kept
        const auto at = to_screen(icon.X, icon.Y);
        if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
            continue;
        }
        if (picture && *picture) {
            draw_list->AddImage(*picture, {at.x - half, at.y - half}, {at.x + half, at.y + half});
        }
    }
}
