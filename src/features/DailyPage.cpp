#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "../core/DailyQuests.h"
#include "../core/GameData.h"
#include "../core/QuestHints.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "DailyPage.h"
#include "Navigation.h"
#include "QuestTracker.h"

namespace {
    using namespace GwUi;
    using DailyQuests::Kind;

    std::string Countdown(const time_t seconds)
    {
        const auto hours = seconds / 3600;
        const auto minutes = seconds / 60 % 60;
        return hours > 0 ? std::format("{} h {} min", hours, minutes) : std::format("{} min", minutes);
    }

    void DrawKind(const Kind kind)
    {
        const auto today = DailyQuests::For(kind);
        const auto map = today.entry.map;
        const auto name_text = GameData::MapName(map)->string();
        const auto name = name_text.empty() ? std::string("...") : name_text;
        BeginCard(DailyQuests::Title(kind), ICON_FA_CALENDAR_DAY);
        Stat("Where", name.c_str());
        if (today.entry.boss[0]) {
            Stat("Target", today.entry.boss);
        }
        if (kind == Kind::Combat) {
            // the PvP side of the game is left alone
            Note("A PvP quest. The Companion does not lead you into PvP.");
            Stat("Next one in", Countdown(today.next - time(nullptr)).c_str());
            EndCard();
            return;
        }
        const bool unlocked = GW::Map::GetIsMapUnlocked(map);
        Stat("Status", unlocked ? "open to you" : "not open to you yet", unlocked ? IM_COL32(110, 190, 100, 255) : kRed, true);
        if (!unlocked) {
            const auto how = QuestHints::HowToUnlock(map, name);
            Note(how.empty() ? "Finish the missions that lead to it, or go there on foot once; the map's own tooltip says more." : how.c_str());
        }
        else if (kind == Kind::Vanquish) {
            Note("Kill every foe in the area, in Hard Mode for the bonus.");
        }
        Stat("Next one in", Countdown(today.next - time(nullptr)).c_str());
        if (unlocked && Button(ICON_FA_MAP_MARKER_ALT "  Travel there")) {
            GW::GameThread::Enqueue([map] { QuestTracker::TravelTo(map); });
        }
        GW::Vec2f world{};
        if (WorldMap::MarkerPosition(map, world) && Button(ICON_FA_ROUTE "  Lead me there")) {
            Navigation::SetWorldDestination(world, map);
        }
        EndCard();
    }
} // namespace

void DailyPage::Init()
{
    CompanionWindow::RegisterPage("Daily Quests", ICON_FA_CALENDAR_DAY, "Today's Zaishen quests, and the way there", [this] { DrawPage(); }, 26.f);
}

void DailyPage::DrawPage()
{
    DrawKind(Kind::Mission);
    DrawKind(Kind::Bounty);
    DrawKind(Kind::Vanquish);
    DrawKind(Kind::Combat);
}
