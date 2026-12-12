#include "Common.h"

#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "EncString.h"
#include "GameDat.h"
#include "GameMapIcons.h"
#include "MapIcons.h"
#include "features/MissionMap.h"
#include "Paths.h"
#include "Textures.h"
#include "Worker.h"
#include "WorldMap.h"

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

    // The pictures the game uses that we have an icon of our own for
    bool Ours(const uint32_t file_id, MapIcons::Icon& icon)
    {
        switch (file_id) {
            case 191464: icon = MapIcons::Icon::Door; return true;       // a locked door
            case 191474: icon = MapIcons::Icon::Shrine; return true;     // resurrection shrine
            case 191482: icon = MapIcons::Icon::Merchant; return true;   // someone who trades
            case 302777: icon = MapIcons::Icon::Key; return true;        // a key
            case 302779: icon = MapIcons::Icon::Boss; return true;       // a boss, as the game marks it: the red skull
            case 302781: icon = MapIcons::Icon::Scroll; return true;     // a scroll
            case 302783: // to the level above
            case 302784: { // to the level below
                // Outside a dungeon these are the zone exits, drawn as the exit icon. Inside one, the way down is the
                // dungeon's icon and the way up the stairs.
                const auto info = GW::Map::GetMapInfo(GW::Map::GetMapID());
                const auto dungeon = info && info->type == GW::RegionType::Dungeon;
                // the way up in a dungeon, from any level, is drawn as the exit door; the way down as the dungeon's icon
                icon = !dungeon || file_id == 302783 ? MapIcons::Icon::Exit : MapIcons::Icon::Dungeon;
                return true;
            }
            default: return false;
        }
    }

    // The game also marks ordinary friendly NPCs on its map with an icon of its own. There is no name on that record,
    // so find the agent standing under it and use our friendly NPC picture instead of the game's coloured dot.
    const GW::AgentLiving* FriendlyNpcNear(const float x, const float y, const float distance)
    {
        const auto agents = GW::Agents::GetAgentArray();
        if (!agents) {
            return nullptr;
        }
        const GW::AgentLiving* best = nullptr;
        auto best_distance = distance * distance;
        for (const auto agent : *agents) {
            const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
            if (!living || !MissionMap::IsDefaultNpc(living)) {
                continue;
            }
            const auto dx = living->pos.x - x;
            const auto dy = living->pos.y - y;
            const auto squared = dx * dx + dy * dy;
            if (squared < best_distance) {
                best_distance = squared;
                best = living;
            }
        }
        return best;
    }

    // A copy of each picture we have no icon for yet, so that it can be matched to one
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
        const auto at = to_screen(icon.X, icon.Y);
        if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
            continue;
        }
        // the game's locked door ("Dungeon Gate") is not drawn: the dungeon's lock, from our own data, is what marks it
        if (icon.model_id == 191464) {
            continue;
        }
        auto ours = MapIcons::Icon::Npc;
        if (Ours(icon.model_id, ours)) {
            static std::set<uint64_t> told;
            if (told.insert(static_cast<uint64_t>(GW::Map::GetMapID()) << 32 | icon.model_id).second) {
                const auto info = GW::Map::GetMapInfo(GW::Map::GetMapID());
                Log::Log("map icon: file %u at %.0f,%.0f drawn as icon %d, region type %d, one of ours within 600: %d", icon.model_id, icon.X, icon.Y, static_cast<int>(ours), info ? static_cast<int>(info->type) : -1, MissionMap::ExitNear(icon.X, icon.Y, 600.f) ? 1 : 0);
            }
            // our own exit marker is already there: one icon, not two
            if ((ours == MapIcons::Icon::Exit || ours == MapIcons::Icon::StairsUp || ours == MapIcons::Icon::Dungeon) && MissionMap::ExitNear(icon.X, icon.Y, 600.f)) {
                continue;
            }
            if (MapIcons::Draw(draw_list, ours, at, size)) {
                continue;
            }
        }
        // The game's purple map dot for a friendly NPC: use the same green picture the minimap gives NPCs.
        if (icon.option == 5) {
            const auto npc = FriendlyNpcNear(icon.X, icon.Y, 220.f);
            const auto npc_at = npc ? to_screen(npc->pos.x, npc->pos.y) : at;
            if (MapIcons::Draw(draw_list, MapIcons::Icon::FriendlyNpc, npc_at, size * 0.6f)) {
                continue;
            }
        }
        // one we have not met: the game's own picture, so that nothing goes missing
        const auto picture = Picture(icon.model_id, icon.option);
        if (picture && *picture) {
            draw_list->AddImage(*picture, {at.x - half, at.y - half}, {at.x + half, at.y + half});
        }
    }
}

std::string GameMapIcons::DrawObjects(ImDrawList* draw_list, const ToScreen& to_screen, const ImVec2& min, const ImVec2& max, const float size, ImVec2* found)
{
    static std::map<std::wstring, std::unique_ptr<EncString>> names; // by the name as the game encodes it
    static std::set<std::wstring> told;
    std::string under_mouse;
    const auto agents = GW::Agents::GetAgentArray();
    if (!agents) {
        return under_mouse;
    }
    const auto mouse = ImGui::GetMousePos();
    const auto half = size / 2.f;
    for (const auto agent : *agents) {
        if (!agent) {
            continue;
        }
        const wchar_t* encoded = nullptr;
        if (const auto drop = agent->GetAsAgentItem()) {
            if (const auto item = GW::Items::GetItemById(drop->item_id)) {
                encoded = item->single_item_name && *item->single_item_name ? item->single_item_name : item->name_enc;
            }
        }
        else if (agent->GetAsAgentGadget()) {
            encoded = GW::Agents::GetAgentEncName(agent->agent_id);
        }
        if (!encoded || !*encoded) {
            continue;
        }
        const auto at = to_screen(agent->pos.x, agent->pos.y);
        if (at.x < min.x - half || at.x > max.x + half || at.y < min.y - half || at.y > max.y + half) {
            continue;
        }
        auto& entry = names[encoded];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded);
        }
        std::string name = entry->string();
        if (name.empty()) {
            continue;
        }
        std::string lower = name;
        std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool chest = MapIcons::IsDungeonChest(name);
        if (!chest && lower.find("lost note") == std::string::npos && lower.find("dungeon map") == std::string::npos && lower.find("area map") == std::string::npos) {
            continue;
        }
        if (told.insert(encoded).second) {
            Log::Log("map object: \"%s\" is %s at %.0f,%.0f", name.c_str(), agent->GetAsAgentItem() ? "an item on the ground" : "an object", agent->pos.x, agent->pos.y);
        }
        if (!MapIcons::Draw(draw_list, chest ? MapIcons::Icon::DungeonChest : MapIcons::Icon::Note, at, size)) {
            continue;
        }
        if (std::abs(mouse.x - at.x) <= half && std::abs(mouse.y - at.y) <= half) {
            under_mouse = name;
            if (found) {
                *found = at;
            }
        }
    }
    return under_mouse;
}

bool GameMapIcons::Near(const float x, const float y, const float distance)
{
    const auto world = GW::GetWorldContext();
    if (!world) {
        return false;
    }
    return std::ranges::any_of(world->mission_map_icons, [=](const GW::MissionMapIcon& icon) { return icon.model_id != 191464 && std::hypot(icon.X - x, icon.Y - y) < distance; });
}
