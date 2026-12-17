#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

// What the game cannot tell: how a place that is locked is opened, where that is not just "finish the missions before
// it". Each entry was taken from the Guild Wars Wiki and only holds what several sources agree on; a place that is not
// here gets no hint, since a wrong one is worse than none. English names, as the game's text is read in English.
namespace QuestHints {
    struct Entry {
        const char* name;                    // the locked place
        const char* how;                     // what is done to open it
        GW::Constants::MapID via;            // where that is done
        const char* via_where;               // how to find that place when it is not open to travel to either
    };

    // The entry for a locked place, or null when none is known
    const Entry* Find(const std::string& name);

    // How to open this map, in a sentence or two; empty when it is not known.
    std::string HowToUnlock(GW::Constants::MapID map, const std::string& name);

    // What helps with an objective ("Kill 4 Stygian Lords in the Stygian Veil.") where you stand now, when its words and
    // this place are known; empty otherwise.
    std::string ForObjective(const std::string& objective, const std::string& here);
    // The name of a part of a zone that a portal inside the zone leads to, when it is known; empty otherwise.
    std::string PortalName(GW::Constants::MapID map, const GW::Vec2f& portal);
    // And the spot on this map that it leads to (a portal), in game units.
    bool PortalFor(const std::string& objective, const std::string& here, GW::Vec2f& position);
} // namespace QuestHints
