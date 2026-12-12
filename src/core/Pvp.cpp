#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Packets/StoC.h>

#include "Host.h"
#include "Pvp.h"

namespace {
    GW::HookEntry hook_entry;

    bool IsMatchArea(const GW::AreaInfo* area)
    {
        if (!area) {
            return false;
        }
        using GW::RegionType;
        switch (area->type) {
            case RegionType::AllianceBattle:
            case RegionType::Arena:
            case RegionType::GuildBattleArea:
            case RegionType::CompetitiveMission:
            case RegionType::ZaishenBattle:
            case RegionType::HeroesAscent:
            case RegionType::HeroBattleArea:
                return true;
            default:
                return area->GetIsPvP();
        }
    }

    // Where the game says it is taking you, before you are there
    void OnHeading(const uint32_t map_id, const uint32_t is_explorable)
    {
        const auto map = static_cast<GW::Constants::MapID>(map_id);
        if (!is_explorable || !Host::IsRunning() || !IsMatchArea(GW::Map::GetMapInfo(map))) {
            return;
        }
        Log::Log("joining a PvP match (map %u): unloading", map_id);
        GW::Chat::WriteChat(GW::Chat::Channel::CHANNEL_WARNING, L"GW Companion has unloaded itself for this PvP match. Load it again afterwards.");
        Host::RequestUnload();
    }
} // namespace

bool Pvp::InMatch()
{
    return GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable && IsMatchArea(GW::Map::GetCurrentMapInfo());
}

void Pvp::Init()
{
    // the first says which server the game is moving to, seconds ahead; the second comes with the area itself
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GameSrvTransfer>(&hook_entry, [](GW::HookStatus*, const GW::Packet::StoC::GameSrvTransfer* packet) {
        OnHeading(packet->map_id, packet->is_explorable);
    });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::InstanceLoadInfo>(&hook_entry, [](GW::HookStatus*, const GW::Packet::StoC::InstanceLoadInfo* packet) {
        OnHeading(packet->map_id, packet->is_explorable);
    });
}

void Pvp::Shutdown()
{
    GW::StoC::RemoveCallbacks(&hook_entry);
}
