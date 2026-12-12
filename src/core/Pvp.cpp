#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>

#include "Pvp.h"

namespace {
    std::atomic<bool> in_match = false;

    bool IsMatchArea(const GW::AreaInfo& area)
    {
        using GW::RegionType;
        switch (area.type) {
            case RegionType::AllianceBattle:
            case RegionType::Arena:
            case RegionType::GuildBattleArea:
            case RegionType::CompetitiveMission:
            case RegionType::ZaishenBattle:
            case RegionType::HeroesAscent:
            case RegionType::HeroBattleArea:
                return true;
            default:
                return area.GetIsPvP();
        }
    }
} // namespace

void Pvp::Update()
{
    const auto instance = GW::Map::GetInstanceType();
    // while loading, what was so stays so: the next area says for itself once it is there
    if (instance == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto area = GW::Map::GetCurrentMapInfo();
    const bool match = instance == GW::Constants::InstanceType::Explorable && area && IsMatchArea(*area);
    if (match != in_match) {
        in_match = match;
        Log::Log(match ? "a PvP match: GW Companion is switched off until it is over" : "out of PvP: GW Companion is on again");
    }
}

bool Pvp::Active()
{
    return in_match;
}
