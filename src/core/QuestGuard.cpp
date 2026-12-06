#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "QuestGuard.h"

namespace {
    GW::HookEntry hook_entry;
    GW::Constants::QuestID remembered = GW::Constants::QuestID::None;
    clock_t guard_until = 0;
    clock_t last_restore = 0;

    // The quest you choose yourself is the one to keep
    void OnSetActiveQuest(GW::HookStatus*, GW::UI::UIMessage, void* wparam, void*)
    {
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
    if (clock() >= guard_until || remembered == GW::Constants::QuestID::None) {
        return;
    }
    const auto active = GW::QuestMgr::GetActiveQuestId();
    if (active == remembered || !GW::QuestMgr::GetQuest(remembered) || clock() - last_restore < CLOCKS_PER_SEC / 2) {
        return;
    }
    last_restore = clock();
    Log::Log("quest guard: putting quest %u back as the active quest (it had become %u)", static_cast<unsigned>(remembered), static_cast<unsigned>(active));
    GW::QuestMgr::SetActiveQuestId(remembered);
}
