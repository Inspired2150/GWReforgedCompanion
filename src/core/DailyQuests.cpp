#include "Common.h"

#include "DailyQuests.h"

namespace {
    constexpr time_t DAY = 86400;

    struct Cycle {
        const DailyQuests::Entry* entries;
        time_t count;
        time_t epoch;
    };

    Cycle CycleOf(const DailyQuests::Kind kind)
    {
        switch (kind) {
            case DailyQuests::Kind::Bounty:
                return {DailyQuestData::bounty, 66, 1244736000};
            case DailyQuests::Kind::Combat:
                return {DailyQuestData::combat, 28, 1256227200};
            case DailyQuests::Kind::Vanquish:
                return {DailyQuestData::vanquish, 136, 1299168000};
            case DailyQuests::Kind::Mission:
            default:
                return {DailyQuestData::mission, 69, 1299168000};
        }
    }
} // namespace

DailyQuests::Today DailyQuests::For(const Kind kind, time_t now)
{
    if (now == 0) {
        now = time(nullptr);
    }
    const auto cycle = CycleOf(kind);
    const auto days = (now - cycle.epoch) / DAY;
    return {cycle.entries[days % cycle.count], cycle.epoch + (days + 1) * DAY};
}

const char* DailyQuests::Title(const Kind kind)
{
    switch (kind) {
        case Kind::Bounty:
            return "Zaishen Bounty";
        case Kind::Combat:
            return "Zaishen Combat";
        case Kind::Vanquish:
            return "Zaishen Vanquish";
        case Kind::Mission:
        default:
            return "Zaishen Mission";
    }
}
