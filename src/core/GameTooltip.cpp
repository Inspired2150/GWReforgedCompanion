#include "Common.h"
#include "Pvp.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "GameTooltip.h"

// The game's own tooltips, and the one thing like a tooltip that is not one: a thing on the ground is described by its
// name tag, which grows its details and underlines its name while the mouse is on it. That tag is kept from the game,
// and remembered so that the Companion can describe the thing itself.
namespace {
    GW::HookEntry tag_entry;
    std::atomic<bool> over_map = false;
    std::atomic<bool> over_marker = false;

    std::atomic<uint32_t> hovered_agent = 0; // the thing on the ground the mouse is on
    POINT hovered_at{};                      // where the mouse was when it got there

    bool IsItemAgent(const uint32_t agent_id)
    {
        const auto agent = GW::Agents::GetAgentByID(agent_id);
        return agent && agent->GetIsItemType();
    }

    void OnNameTag(GW::HookStatus* status, const GW::UI::UIMessage message, void* wparam, void*)
    {
        if (Pvp::Active()) {
            return;
        }
        if (!wparam) {
            return;
        }
        if (message == GW::UI::UIMessage::kHideAgentNameTag) {
            // what comes with this one is not documented: the number of the agent, or something that starts with it
            const auto value = reinterpret_cast<uintptr_t>(wparam);
            const auto agent_id = value < 0x10000 ? static_cast<uint32_t>(value) : (IsBadReadPtr(wparam, 4) ? 0u : *static_cast<const uint32_t*>(wparam));
            if (agent_id && agent_id == hovered_agent) {
                hovered_agent = 0;
            }
            return;
        }
        const auto tag = static_cast<const GW::UI::AgentNameTagInfo*>(wparam);
        if (!IsItemAgent(tag->agent_id)) {
            return;
        }
        // diagnostic: what the game sends for a thing on the ground, the first few times
        static int told = 0;
        if (told < 12) {
            told++;
            Log::Log("item name tag: message 0x%X agent %u underline %u details %d", static_cast<unsigned>(message), tag->agent_id, static_cast<unsigned>(tag->underline), tag->extra_info_enc && *tag->extra_info_enc ? 1 : 0);
        }
        if (tag->underline) {
            if (hovered_agent != tag->agent_id) {
                GetCursorPos(&hovered_at);
                hovered_agent = tag->agent_id;
            }
            status->blocked = true;
        }
        else if (tag->agent_id == hovered_agent) {
            hovered_agent = 0;
        }
    }
} // namespace

const GW::Item* GameTooltip::GroundItem()
{
    const uint32_t agent_id = hovered_agent;
    if (!agent_id) {
        return nullptr;
    }
    const auto agent = GW::Agents::GetAgentByID(agent_id);
    const auto lying = agent ? agent->GetAsAgentItem() : nullptr;
    return lying ? GW::Items::GetItemById(lying->item_id) : nullptr;
}

void GameTooltip::BlockOverMap(const bool over)
{
    over_map = over;
}

void GameTooltip::BlockOverMarker(const bool over)
{
    over_marker = over;
}

void GameTooltip::Start()
{
    for (const auto message : {GW::UI::UIMessage::kShowAgentNameTag, GW::UI::UIMessage::kSetAgentNameTagAttribs, GW::UI::UIMessage::kHideAgentNameTag}) {
        GW::UI::RegisterUIMessageCallback(&tag_entry, message, OnNameTag);
    }
}

void GameTooltip::Stop()
{
    GW::UI::RemoveUIMessageCallback(&tag_entry);
}

void GameTooltip::Tick()
{
    // should the word that the mouse has left never come: a new area, or the mouse far from where it found the thing
    if (hovered_agent) {
        POINT cursor{};
        GetCursorPos(&cursor);
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading || std::abs(cursor.x - hovered_at.x) + std::abs(cursor.y - hovered_at.y) > 110) {
            hovered_agent = 0;
        }
    }
    std::wstring words;
    if ((over_marker && GW::UI::GetCurrentTooltip()) || (over_map && Text(words))) {
        Hide();
    }
}
