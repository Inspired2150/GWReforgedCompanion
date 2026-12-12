#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "GameTooltip.h"

// Stopping the game's tooltips that the Companion shows in its own way. Hiding them after the fact leaves a flash of the
// game's box, so the frames of such a tooltip are refused the message that paints them.
namespace {
    GW::HookEntry paint_entry;
    std::atomic<bool> over_map = false;

    bool InTooltip(const GW::UI::Frame* frame)
    {
        for (int up = 0; frame && up < 12; up++) {
            if (GameTooltip::IsTooltipFrame(frame)) {
                return true;
            }
            frame = frame->relation.parent ? frame->relation.GetParent() : nullptr;
        }
        return false;
    }

    void OnPaint(GW::HookStatus* status, const GW::UI::Frame* frame, GW::UI::UIMessage, void*, void*)
    {
        if (!GW::UI::GetCurrentTooltip() || !InTooltip(frame)) {
            return;
        }
        std::wstring words;
        if ((over_map && GameTooltip::Text(words)) || GameTooltip::GroundItem()) {
            status->blocked = true;
            static bool said = false;
            if (!said) {
                said = true;
                Log::Log("tooltip: kept the game from painting one of its own");
            }
        }
    }
} // namespace

const GW::Item* GameTooltip::GroundItem()
{
    if (!GW::UI::GetCurrentTooltip()) {
        return nullptr;
    }
    const auto item = GW::Items::GetHoveredItem();
    // what lies on the ground belongs to no bag and has a body of its own in the world
    return item && !item->bag && item->agent_id ? item : nullptr;
}

void GameTooltip::BlockOverMap(const bool over)
{
    over_map = over;
}

void GameTooltip::StartBlocking()
{
    for (const auto message : {GW::UI::UIMessage::kRenderFrame_0x30, GW::UI::UIMessage::kRenderFrame_0x31}) {
        GW::UI::RegisterFrameUIMessageCallback(&paint_entry, message, OnPaint);
    }
}

void GameTooltip::StopBlocking()
{
    GW::UI::RemoveFrameUIMessageCallback(&paint_entry);
}
