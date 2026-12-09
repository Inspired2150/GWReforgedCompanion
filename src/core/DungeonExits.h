#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

// Where you come in when you enter a dungeon from outside is also where its way out is. The data has that for few dungeons, so it is
// learned: the first time you walk into a dungeon, the place you appear at is kept (in a file, for next time).
namespace DungeonExits {
    // Call every game frame.
    void Update();

    // Where the way out of a dungeon level is, and the zone it leads to; false while it is not known.
    bool Find(GW::Constants::MapID map, GW::Vec2f& position, GW::Constants::MapID& leads_to);
} // namespace DungeonExits
