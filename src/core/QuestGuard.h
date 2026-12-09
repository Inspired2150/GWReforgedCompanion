#pragma once

#include <GWCA/GameEntities/Quest.h>

// Asking the game for a quest's details can make that quest the active one (the game treats it as a newly assigned
// quest). Every request for details goes through here, and the quest you had selected is put back if that happens.
namespace QuestGuard {
    void Init();
    void Shutdown();
    // The quest you have chosen as your active one: not the one the game swaps in for a moment when it is asked about another quest, or
    // when you arrive somewhere.
    GW::Constants::QuestID ActiveQuestId();
    GW::Quest* ActiveQuest();

    // Call every game frame.
    void Update();

    // Asks the game for a quest's details without disturbing which quest is active. Each request makes the tracker blink as the
    // quest is swapped and put back, so a quest is asked for a few times at most, and not again for a while. False when it was
    // not asked this time.
    bool RequestInfo(const GW::Quest* quest);
} // namespace QuestGuard
