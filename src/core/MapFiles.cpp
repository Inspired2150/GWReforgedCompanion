#include "Common.h"

#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Packets/StoC.h>

#include "MapFiles.h"
#include "MapGrid.h"
#include "Settings.h"
#include "WorldMap.h"

// not in the anonymous namespace: the settings reader needs the type to have a name it can see
namespace map_files {
    struct Store {
        std::map<std::string, uint32_t> found; // by map number
    };
} // namespace map_files

namespace {
    std::mutex mutex;
    map_files::Store store;
    std::atomic<uint32_t> last_loaded{0}; // the file the server last told the game to load
    GW::HookEntry hook_entry;

    constexpr uint32_t kSearch = 400; // how far either side of a likely file to look

    void Remember(const GW::Constants::MapID map_id, const uint32_t file_id)
    {
        std::scoped_lock lock(mutex);
        store.found[std::to_string(static_cast<uint32_t>(map_id))] = file_id;
    }
} // namespace

void MapFiles::Init()
{
    Settings::Register(
        "Map files",
        [] {
            std::scoped_lock lock(mutex);
            std::string json;
            if (glz::write_json(store, json)) {
                json = "{}";
            }
            return json;
        },
        [](const std::string_view json) {
            std::scoped_lock lock(mutex);
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(store, json);
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::InstanceLoadFile>(&hook_entry, [](GW::HookStatus*, const GW::Packet::StoC::InstanceLoadFile* packet) { last_loaded = packet->map_fileID; }, 0x8000);
}

void MapFiles::Shutdown()
{
    GW::StoC::RemoveCallbacks(&hook_entry);
}

std::vector<uint32_t> MapFiles::Candidates(const GW::Constants::MapID map_id)
{
    std::vector<uint32_t> out;
    const auto add = [&out](const uint32_t file_id) {
        if (file_id && std::ranges::find(out, file_id) == out.end()) {
            out.push_back(file_id);
        }
    };
    {
        std::scoped_lock lock(mutex);
        if (const auto found = store.found.find(std::to_string(static_cast<uint32_t>(map_id))); found != store.found.end()) {
            add(found->second);
        }
    }
    add(last_loaded);
    const auto area = GW::Map::GetMapInfo(map_id);
    add(area ? area->file_id : 0);
    add(WorldMap::FileId(map_id));
    // the numbers just before belong to the earlier levels of the same dungeon, whose files tend to lie close together
    for (uint32_t back = 1; back <= 2 && static_cast<uint32_t>(map_id) > back; back++) {
        add(WorldMap::FileId(static_cast<GW::Constants::MapID>(static_cast<uint32_t>(map_id) - back)));
    }
    return out;
}

uint32_t MapFiles::Resolve(const GW::Constants::MapID map_id, const std::vector<uint32_t>& candidates, const size_t pieces)
{
    for (const auto file_id : candidates) {
        if (MapGrid::FileTrapezoidCount(file_id) == pieces) {
            Remember(map_id, file_id);
            return file_id;
        }
    }
    for (uint32_t step = 1; step <= kSearch; step++) {
        for (const auto near_to : candidates) {
            for (const auto file_id : {near_to + step, near_to - step}) {
                if (MapGrid::FileTrapezoidCount(file_id) == pieces) {
                    Log::Log("map %u: found its file %u, %u from a likely one", static_cast<unsigned>(map_id), file_id, step);
                    Remember(map_id, file_id);
                    return file_id;
                }
            }
        }
    }
    Log::Log("map %u: no file with %zu walkable pieces among %zu candidates or near them", static_cast<unsigned>(map_id), pieces, candidates.size());
    return 0;
}
