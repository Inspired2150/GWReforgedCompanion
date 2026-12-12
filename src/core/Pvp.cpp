#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "Pvp.h"

namespace {
    std::atomic<bool> in_match = false;
    constexpr ULONGLONG TEST_LENGTH = 30000;
    ULONGLONG pretend_until = 0; // game thread
    GW::HookEntry command_entry;

    void __cdecl OnTestCommand(GW::HookStatus*, const wchar_t*, int, const LPWSTR*)
    {
        const auto now = GetTickCount64();
        pretend_until = now < pretend_until ? 0 : now + TEST_LENGTH;
    }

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

void Pvp::Init()
{
    GW::Chat::CreateCommand(&command_entry, L"pvptest", OnTestCommand);
}

void Pvp::Shutdown()
{
    GW::Chat::DeleteCommand(&command_entry);
}

void Pvp::Update()
{
    const bool pretending = GetTickCount64() < pretend_until;
    const auto instance = GW::Map::GetInstanceType();
    // while loading, what was so stays so: the next area says for itself once it is there
    if (!pretending && instance == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto area = GW::Map::GetCurrentMapInfo();
    const bool match = pretending || (instance == GW::Constants::InstanceType::Explorable && area && IsMatchArea(*area));
    if (match != in_match) {
        in_match = match;
        Log::Log(match ? "a PvP match: GW Companion is switched off until it is over" : "out of PvP: GW Companion is on again");
    }
}

bool Pvp::Active()
{
    return in_match;
}
