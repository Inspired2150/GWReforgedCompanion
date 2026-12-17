#pragma once

#include <GWCA/Constants/Constants.h>

// Today's Zaishen quests. The game does not say which ones are on offer until you ask the Herald, but they follow fixed
// cycles by the day, so they can be worked out. The cycles are those of GWToolbox++ (MIT), see NOTICE.md.
namespace DailyQuests {
    struct Entry {
        GW::Constants::MapID map;
        const char* boss; // the bounty's target; empty for the others
    };

    enum class Kind { Mission, Bounty, Combat, Vanquish };

    struct Today {
        Entry entry;
        time_t next = 0; // when the next one starts (unix time)
    };

    [[nodiscard]] Today For(Kind kind, time_t now = 0);
    [[nodiscard]] const char* Title(Kind kind);
} // namespace DailyQuests

namespace DailyQuestData {
    extern const DailyQuests::Entry bounty[];
    extern const DailyQuests::Entry mission[];
    extern const DailyQuests::Entry combat[];
    extern const DailyQuests::Entry vanquish[];
} // namespace DailyQuestData
