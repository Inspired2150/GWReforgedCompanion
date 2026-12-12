#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ItemMgr.h>

#include "GameTooltip.h"

// Putting out of sight the game's tooltips that the Companion shows in its own way.
namespace {
    std::atomic<bool> over_map = false;

    // The thing on the ground whose text the game's tooltip is made of
    const GW::Item* ItemSpokenOf(const std::wstring& words)
    {
        const auto agents = GW::Agents::GetAgentArray();
        if (!agents) {
            return nullptr;
        }
        for (const auto agent : *agents) {
            const auto lying = agent ? agent->GetAsAgentItem() : nullptr;
            if (!lying) {
                continue;
            }
            const auto item = GW::Items::GetItemById(lying->item_id);
            if (item && item->info_string && *item->info_string && words.find(item->info_string) != std::wstring::npos) {
                return item;
            }
        }
        return nullptr;
    }
} // namespace

const GW::Item* GameTooltip::GroundItem()
{
    const auto info = GW::UI::GetCurrentTooltip();
    if (!info) {
        return nullptr;
    }
    // what lies on the ground belongs to no bag and has a body of its own in the world
    if (const auto item = GW::Items::GetHoveredItem(); item && !item->bag && item->agent_id) {
        return item;
    }
    std::wstring words;
    if (!Text(words)) {
        return nullptr;
    }
    return ItemSpokenOf(words);
}

void GameTooltip::BlockOverMap(const bool over)
{
    over_map = over;
}

void GameTooltip::Tick()
{
    const auto info = GW::UI::GetCurrentTooltip();
    if (!info) {
        return;
    }
    std::wstring words;
    const bool worded = Text(words);
    if ((over_map && worded) || GroundItem()) {
        Hide();
        return;
    }
    // diagnostic: what kinds of tooltip the game raises that are not being replaced
    static std::set<std::pair<uint32_t, uint32_t>> told;
    if (told.size() < 12 && told.insert({info->bit_field, info->payload_len}).second) {
        Log::Log("tooltip left to the game: bits %08X length %u first %08X worded %d over map %d hovered item %d", info->bit_field, info->payload_len,
                 info->payload && info->payload_len >= 4 ? info->payload[0] : 0u, worded ? 1 : 0, over_map ? 1 : 0, GW::Items::GetHoveredItem() ? 1 : 0);
    }
}
