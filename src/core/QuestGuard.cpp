#include "Common.h"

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

    // The quest you choose yourself is the one to keep
    void OnSetActiveQuest(GW::HookStatus*, GW::UI::UIMessage, void* wparam, void*)
    {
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

void QuestGuard::RequestInfo(const GW::Quest* quest)
{
    if (!quest) {
        return;
    }
    if (clock() >= guard_until) {
        remembered = GW::QuestMgr::GetActiveQuestId();
    }
    guard_until = clock() + 3 * CLOCKS_PER_SEC;
    GW::QuestMgr::RequestQuestInfo(quest);
}

void QuestGuard::Update()
{
    // The game likes to change the active quest when you arrive in a new area. The quest you had is noted as the loading
    // screen comes up, and put back if it has been swapped in the few seconds after.
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        if (!was_loading) {
            const auto active = GW::QuestMgr::GetActiveQuestId();
            if (GW::QuestMgr::GetQuest(active)) {
                remembered = active;
            }
        }
        was_loading = true;
        return;
    }
    if (was_loading) {
        was_loading = false;
        load_guard_until = clock() + 8 * CLOCKS_PER_SEC;
    }
    if ((clock() >= guard_until && clock() >= load_guard_until) || remembered == GW::Constants::QuestID::None) {
        return;
    }
    const auto active = GW::QuestMgr::GetActiveQuestId();
    // a mission's objectives, or no quest at all, are not a different quest of yours
    if (active == remembered || !GW::QuestMgr::GetQuest(active) || !GW::QuestMgr::GetQuest(remembered) || clock() - last_restore < CLOCKS_PER_SEC / 2) {
        return;
    }
    last_restore = clock();
    Log::Log("quest guard: putting quest %u back as the active quest (it had become %u)", static_cast<unsigned>(remembered), static_cast<unsigned>(active));
    GW::QuestMgr::SetActiveQuestId(remembered);
}
