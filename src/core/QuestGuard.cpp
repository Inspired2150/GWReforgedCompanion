#include "Common.h"
#include "Pvp.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "QuestGuard.h"

namespace {
    GW::HookEntry hook_entry;
    GW::Constants::QuestID remembered = GW::Constants::QuestID::None;
    clock_t guard_until = 0;      // after a request for quest details
    clock_t load_guard_until = 0; // after arriving in a new area
    clock_t last_restore = 0;
    bool was_loading = false;
    GW::Constants::QuestID seen = GW::Constants::QuestID::None; // the active quest at the last look
    clock_t seen_since = 0;

    // Whether what is active now can be taken as your own choice: not while arriving somewhere, when the game picks one
    bool Settled()
    {
        return !was_loading && clock() >= load_guard_until && clock() >= guard_until;
    }

    // The quest you choose yourself is the one to keep
    void OnSetActiveQuest(GW::HookStatus*, GW::UI::UIMessage, void* wparam, void*)
    {
        if (Pvp::Active()) {
            return;
        }
        if (clock() < load_guard_until) {
            return; // the game picks a quest by itself when you arrive somewhere; that is not a choice of yours
        }
        remembered = static_cast<GW::Constants::QuestID>(reinterpret_cast<uintptr_t>(wparam));
    }
} // namespace

void QuestGuard::Init()
{
    GW::UI::RegisterUIMessageCallback(&hook_entry, GW::UI::UIMessage::kSendSetActiveQuest, OnSetActiveQuest);
}

void QuestGuard::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&hook_entry);
}

GW::Constants::QuestID QuestGuard::ActiveQuestId()
{
    if (!Settled() && remembered != GW::Constants::QuestID::None && GW::QuestMgr::GetQuest(remembered)) {
        return remembered;
    }
    return GW::QuestMgr::GetActiveQuestId();
}

GW::Quest* QuestGuard::ActiveQuest()
{
    return GW::QuestMgr::GetQuest(ActiveQuestId());
}

bool QuestGuard::RequestInfo(const GW::Quest* quest)
{
    if (!quest) {
        return false;
    }
    // A quest the game will not describe would be asked for again and again, and every time the active quest blinks
    struct Asked {
        int count = 0;
        clock_t last = 0;
    };
    static std::map<uint32_t, Asked> asked;
    auto& record = asked[static_cast<uint32_t>(quest->quest_id)];
    const auto now = clock();
    if (record.count >= 3 && now - record.last > 180 * CLOCKS_PER_SEC) {
        record.count = 0; // a long while later: worth another try
    }
    if (record.count >= 3 || (record.count > 0 && now - record.last < 6 * CLOCKS_PER_SEC)) {
        return false;
    }
    record.count++;
    record.last = now;
    if (Settled()) {
        remembered = GW::QuestMgr::GetActiveQuestId();
    }
    guard_until = clock() + 3 * CLOCKS_PER_SEC;
    GW::QuestMgr::RequestQuestInfo(quest);
    return true;
}

void QuestGuard::Update()
{
    // The game likes to change the active quest when you travel. Your quest is the one that had been active for a while
    // beforehand (not whatever it is as the loading screen comes up, which may be swapped already), and it is put back if
    // it has been swapped in the seconds after arriving.
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        was_loading = true;
        return;
    }
    if (was_loading) {
        was_loading = false;
        load_guard_until = clock() + 10 * CLOCKS_PER_SEC;
    }
    const auto active = GW::QuestMgr::GetActiveQuestId();
    if (Settled()) {
        if (active != seen) {
            Log::Log("quest guard: the active quest went from %u to %u", static_cast<unsigned>(seen), static_cast<unsigned>(active));
            seen = active;
            seen_since = clock();
        }
        else if (clock() - seen_since > 2 * CLOCKS_PER_SEC && GW::QuestMgr::GetQuest(active)) {
            remembered = active;
        }
        return;
    }
    if (remembered == GW::Constants::QuestID::None) {
        return;
    }
    // a mission's objectives, or no quest at all, are not a different quest of yours
    if (active == remembered || !GW::QuestMgr::GetQuest(active) || !GW::QuestMgr::GetQuest(remembered) || clock() - last_restore < CLOCKS_PER_SEC / 2) {
        return;
    }
    last_restore = clock();
    Log::Log("quest guard: putting quest %u back as the active quest (it had become %u)", static_cast<unsigned>(remembered), static_cast<unsigned>(active));
    GW::QuestMgr::SetActiveQuestId(remembered);
    seen = remembered;
}
