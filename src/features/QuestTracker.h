#pragma once

#include "../core/Feature.h"

namespace GW::Constants {
    enum class MapID : uint32_t;
}

// The quest tracker in the top right corner, laid out like Guild Wars 2's: your active quest, your story quest, and the
// other quests you can do where you are.
class QuestTracker : public Panel {
public:
    static QuestTracker& Instance()
    {
        static QuestTracker instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Quest Tracker"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_SCROLL; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        bool docked = true;  // held in the top right corner
        float size = 1.f;    // 1 is the size it has on a 1080p screen
        float top = 0.f;     // how far below the top edge when docked, at that size
        float shade = 0.f;   // a dark fade behind it
        bool collapsed = false;
        bool show_location = true;
        bool show_distance = true;
        bool show_story = true;       // your primary quest, when it is not the active one
        bool story_objectives = true; // and what is left to do on it
        bool show_area_quests = true; // the other quests on this map
        bool show_tracked = true;     // the items you track the requirements of (added from a vendor)
        int completed_objectives = 1; // 0 show, 1 dimmed, 2 hide
        bool double_click_to_travel = true;
        bool arrow_points = true;     // the pin's arrow turns towards the active quest
    };

    // The navigation line tells the tracker how far the quest marker is, when it knows.
    using DistanceProvider = std::function<bool(float& distance)>;
    static void SetDistanceProvider(DistanceProvider provider);
    // ...and where on this map the way to it leads.
    using HeadingProvider = std::function<bool(float& x, float& y)>;
    static void SetHeadingProvider(HeadingProvider provider);

    // To the map, or else to the closest outpost to it (the game's thread or the drawing one)
    static void TravelTo(GW::Constants::MapID destination);
    // The words of the active quest's objectives that are not done yet, one after another.
    static std::string ActiveObjectiveText();
    // Whether double-clicking a quest in a list travels to it
    static bool DoubleClickTravels();

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

private:
    void DrawPage();
};
