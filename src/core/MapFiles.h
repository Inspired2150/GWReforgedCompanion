#pragma once

#include <GWCA/Constants/Constants.h>

// Which file in Gw.dat holds a map. The companion's table does not know them all (dungeon levels among those missing),
// so what the game itself says is used too, and every candidate is checked against the map you are on: the right file has
// exactly as many walkable pieces. What has been found is remembered.
namespace MapFiles {
    // Before Settings::Load.
    void Init();
    void Shutdown();

    // The files that might hold this map, best first. Any thread.
    std::vector<uint32_t> Candidates(GW::Constants::MapID map_id);

    // The one that has `pieces` walkable pieces, looking at neighbouring files if none of the candidates does. 0 if not
    // found. Reads the archive, so call it from a background thread.
    uint32_t Resolve(GW::Constants::MapID map_id, const std::vector<uint32_t>& candidates, size_t pieces);
} // namespace MapFiles
