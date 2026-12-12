#pragma once

// GWCA is built to crash the game in a PvP match: while its hooks are in place, it answers the game's messages there with
// one the game asserts on. So nothing of GW Companion may be in the game during a match. It takes itself out on the way
// to one, and does not start in one. PvP towns and outposts are not matches.
namespace Pvp {
    // Whether the game is in a match now. For start-up, after GW::Initialize and before any hook is on.
    bool InMatch();
    // Watches for the game being sent into a match
    void Init();
    void Shutdown();
} // namespace Pvp
