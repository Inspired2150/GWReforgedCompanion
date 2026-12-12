#pragma once

// GW Companion is off in PvP matches: nothing of it is drawn, it takes no input, does no work, and leaves the game's own
// interface as the game has it. PvP towns and outposts are not matches.
namespace Pvp {
    // Game thread, once a frame
    void Update();
    // Whether a match is under way. Any thread.
    bool Active();
} // namespace Pvp
