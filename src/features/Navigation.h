#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

#include "../core/Feature.h"

// A destination (a marker you place, or your active quest) and the route that leads there on the current map.
// The minimap and the in-world trail draw it; the Navigation page controls it.
class Navigation : public Feature {
public:
    static Navigation& Instance()
    {
        static Navigation instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Navigation"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_ROUTE; }

    struct Options {
        bool follow_quest = true;        // head for the active quest's marker when there is no marker of your own
        bool show_on_minimap = true;
        bool show_in_world = true;
        bool show_on_mission_map = true;
        bool show_world_map_quests = true;
        float recalculate_distance = 5.f;
        bool marker_saved = false;
        float marker_world_x = 0.f;
        float marker_world_y = 0.f;
        int marker_map = 0;
    };

    struct State {
        bool has_destination = false;
        bool is_quest = false;       // heading for the quest marker rather than your own marker
        bool on_other_map = false;   // the marker is on a map you are not standing on
        bool other_continent = false; // the destination is on another continent, so there is no way to walk there
        bool sail = false;           // the destination is on another continent; the line leads to the boat that sails there
        const char* sail_name = "";  // the continent to sail to
        bool leaves_map = false;     // the route continues through another zone
        int zones_away = 0;          // how many zone changes the full route has
        GW::Constants::MapID destination_map = GW::Constants::MapID::None;
        bool calculating = false;
        bool pending = false;        // waiting for the map's pathing data before a route can be worked out
        bool unreachable = false;
        GW::Constants::MapID locked_map = GW::Constants::MapID::None; // a mission outpost on the way that you have not unlocked: its door will not open
        float remaining = 0.f;       // game units left along the route on this map
        ImVec2 destination{};
        std::vector<ImVec2> route;   // from where you stand to the destination
    };

    // True while a marker you placed yourself still exists, even after changing map.
    static bool HasCustomMarker();

    // A destination anywhere on the world map, possibly on another map.
    static void SetWorldDestination(const GW::Vec2f& world, GW::Constants::MapID map_id);

    // What the minimap and the trail draw. Cheap to call every frame.
    static State Snapshot();

    static void SetDestination(const ImVec2& position);
    static bool SetDestinationToTarget();
    static void Clear();

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

    static Options& GetOptions();

private:
    void DrawPage();
};
