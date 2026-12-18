#include "core/Common.h"

#include "core/Feature.h"
#include "features/BuildPage.h"
#include "features/CombatText.h"
#include "features/QuestPage.h"
#include "features/TrainingPage.h"
#include "features/ItemExport.h"
#include "features/ActionBar.h"
#include "features/ChatPane.h"
#include "features/DamageMeter.h"
#include "features/ExperienceBar.h"
#include "features/FogOfWar.h"
#include "features/FriendsWindow.h"
#include "features/FrameProbe.h"
#include "features/InventoryWindow.h"
#include "features/ItemTools.h"
#include "features/LootBeams.h"
#include "features/MenuBar.h"
#include "features/Minimap.h"
#include "features/Nameplates.h"
#include "features/MissionMap.h"
#include "features/Navigation.h"
#include "features/PetBar.h"
#include "features/NavigationTrail.h"
#include "features/QuestTracker.h"
#include "features/TargetFrame.h"
#include "features/DailyPage.h"
#include "features/TravelWheel.h"
#include "features/UnitFrames.h"
#include "features/WorldCompletion.h"
#include "ui/CompanionWindow.h"

namespace {
    // Every feature is added here, once, before the host starts. The order is the order they draw in.
    struct Registration {
        Registration()
        {
            Features::Add(&FrameProbe::Instance());
            Features::Add(&FogOfWar::Instance());
            Features::Add(&Navigation::Instance());
            Features::Add(&NavigationTrail::Instance());
            Features::Add(&Nameplates::Instance());
            Features::Add(&CombatText::Instance());
            Features::Add(&WorldCompletion::Instance());
            Features::Add(&LootBeams::Instance());
            Features::Add(&MissionMap::Instance()); // covers the trail on the ground, but not the bars below
            Features::Add(&ExperienceBar::Instance());
            Features::Add(&ChatPane::Instance());
            Features::Add(&ActionBar::Instance());
            Features::Add(&PetBar::Instance());
            Features::Add(&TargetFrame::Instance());
            Features::Add(&QuestTracker::Instance());
            Features::Add(&DailyPage::Instance());
            Features::Add(&UnitFrames::Instance());
            Features::Add(&DamageMeter::Instance());
            Features::Add(&Minimap::Instance());
            Features::Add(&InventoryWindow::Instance());
            Features::Add(&FriendsWindow::Instance());
            Features::Add(&MenuBar::Instance());
            Features::Add(&BuildPage::Instance());
            Features::Add(&QuestPage::Instance());
            Features::Add(&TrainingPage::Instance());
            Features::Add(&ItemTools::Instance());
            Features::Add(&ItemExport::Instance());
            Features::Add(&TravelWheel::Instance());
            Features::Add(&CompanionWindow::Instance());
        }
    } registration;
} // namespace
