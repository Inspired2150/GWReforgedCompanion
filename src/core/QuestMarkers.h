#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

// The game says where a quest leads only for the one you have active. Every time it does, the spot is kept (in a file, so it is there
// next time and can be shared), so that quests you are not following can be shown where they go once you have followed them.
namespace QuestMarkers {
    // Call every game frame, on the game thread.
    void Update();
    void Save();

    // How many quests have a place remembered, and whether this one has.
    size_t Count();
    bool Known(GW::Constants::QuestID quest);

    // Where the quest was last seen to lead: the map, and the position on it. False for a quest that has not been followed.
    bool Latest(GW::Constants::QuestID quest, GW::Constants::MapID& map, GW::Vec2f& position);

    struct Place {
        GW::Constants::MapID map{};
        GW::Vec2f position{};
        uint64_t when = 0; // seconds since 1970
    };
    // Every place the quest has been seen to lead to, the latest first.
    std::vector<Place> Remembered(GW::Constants::QuestID quest);
} // namespace QuestMarkers
