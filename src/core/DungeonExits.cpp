#include "Common.h"

#include <fstream>

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "DungeonExits.h"
#include "Log.h"
#include "Paths.h"
#include "WorldMap.h"

namespace {
    struct Exit {
        GW::Vec2f position{};
        GW::Constants::MapID leads_to = GW::Constants::MapID::None;
    };

    std::mutex mutex;
    std::map<uint32_t, Exit> exits;
    bool loaded = false;

    std::filesystem::path Path()
    {
        return Paths::Data() / L"dungeon_exits.txt";
    }

    void Load()
    {
        loaded = true;
        std::ifstream file(Path());
        uint32_t map = 0, to = 0;
        float x = 0.f, y = 0.f;
        while (file >> map >> x >> y >> to) {
            exits[map] = {{x, y}, static_cast<GW::Constants::MapID>(to)};
        }
    }

    void Save()
    {
        std::ofstream file(Path(), std::ios::trunc);
        for (const auto& [map, exit] : exits) {
            file << map << ' ' << exit.position.x << ' ' << exit.position.y << ' ' << static_cast<uint32_t>(exit.leads_to) << '\n';
        }
    }

    bool IsDungeon(const GW::Constants::MapID map)
    {
        const auto info = map != GW::Constants::MapID::None ? GW::Map::GetMapInfo(map) : nullptr;
        return info && info->type == GW::RegionType::Dungeon;
    }

    // The zone a dungeon is entered from, as the connections have it
    GW::Constants::MapID Outside(const GW::Constants::MapID dungeon)
    {
        for (const auto& connection : WorldMap::Connections()) {
            if (connection.no_position) {
                continue;
            }
            if (connection.to == dungeon && !IsDungeon(connection.from)) {
                return connection.from;
            }
            if (connection.from == dungeon && !IsDungeon(connection.to) && !connection.one_way) {
                return connection.to;
            }
        }
        return GW::Constants::MapID::None;
    }
} // namespace

void DungeonExits::Update()
{
    static GW::Constants::MapID last_map = GW::Constants::MapID::None;
    static GW::Constants::MapID before = GW::Constants::MapID::None;
    static bool loading = false;
    static bool wanted = false;
    if (!loaded) {
        std::scoped_lock lock(mutex);
        Load();
    }
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        if (!loading) {
            loading = true;
            before = last_map;
        }
        return;
    }
    const auto map = GW::Map::GetMapID();
    if (loading) {
        loading = false;
        const auto outside = IsDungeon(map) && !IsDungeon(before) ? Outside(map) : GW::Constants::MapID::None;
        wanted = outside != GW::Constants::MapID::None && outside == before;
    }
    last_map = map;
    if (!wanted) {
        return;
    }
    const auto player = GW::Agents::GetControlledCharacter();
    if (!player || !std::isfinite(player->pos.x) || !std::isfinite(player->pos.y)) {
        return;
    }
    wanted = false;
    std::scoped_lock lock(mutex);
    exits[static_cast<uint32_t>(map)] = {{player->pos.x, player->pos.y}, before};
    Save();
    Log::Log("dungeon exit: map %u is left at %.0f,%.0f, to map %u", static_cast<unsigned>(map), player->pos.x, player->pos.y, static_cast<unsigned>(before));
}

bool DungeonExits::Find(const GW::Constants::MapID map, GW::Vec2f& position, GW::Constants::MapID& leads_to)
{
    std::scoped_lock lock(mutex);
    const auto found = exits.find(static_cast<uint32_t>(map));
    if (found == exits.end()) {
        return false;
    }
    position = found->second.position;
    leads_to = found->second.leads_to;
    return true;
}
