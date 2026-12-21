#pragma once

#include "../core/Feature.h"

// A minimap of your own: the ground from the game's pathing data, everyone around you, and the line to your destination.
// It sits in the bottom right corner the way Guild Wars 2 has it. Right-click it to navigate somewhere, left-click to target.
class Minimap : public Panel {
public:
    static Minimap& Instance()
    {
        static Minimap instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Minimap"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_MAP; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        struct RangeRing {
            bool enabled = true;
            float radius = 1000.f;
            Colors::SettingColor color = IM_COL32(228, 192, 110, 70);
        };

        bool visible = true;
        bool lock_move = false;
        bool docked = true;      // held in the bottom right corner instead of floating where you drag it
        static constexpr float default_width = 468.f;
        static constexpr float default_height = 222.f;
        float width = default_width;
        float height = default_height;
        bool wide_layout = false;
        float bottom = 32.f;     // how far above the bottom edge it sits when docked
        bool show_zone_name = true;
        bool show_district = true;
        bool show_mode = true;
        bool show_reputation = true;
        bool show_bag_slots = true; // a dot for every slot of your bags, lit where one is filled, to the left of the map
        float zoom = 7000.f;     // game units from the middle to the edge, of a square the same area as the map
        bool lock_rotation = true;      // north stays at the top instead of turning with the camera
        bool hide_game_minimap = true;  // the game's own compass is hidden while this one is showing
        bool show_terrain = true;
        bool terrain_texture = true;       // the zone's own ground painted over the flat colours
        float inside_texture = 1.f;        // where you can walk: how much of it, and how bright
        float inside_brightness = 0.95f;
        float outside_texture = 1.f;       // and the same for everywhere else
        float outside_brightness = 0.45f;
        bool show_agents = true;
        bool show_tameable = true;
        bool show_exits = true;
        bool show_chests_and_shrines = true;
        bool show_townspeople = true;
        bool show_game_icons = true;
        bool show_ranges = true;
        bool show_route = true;
        bool click_to_target = true;
        bool enable_pings = true;
        bool show_all_quests = true;
        bool show_toolbox_markers = true;
        float opacity = 0.88f;
        float agent_size = 5.1f;
        Colors::SettingColor ground_color = IM_COL32(86, 74, 56, 255);
        Colors::SettingColor background_color = IM_COL32(12, 11, 10, 255);
        std::array<RangeRing, 5> range_rings = {{
            {true, 1000.f, IM_COL32(153, 68, 68, 120)},
            {true, 1200.f, IM_COL32(17, 119, 119, 120)},
            {true, 2500.f, IM_COL32(51, 119, 51, 110)},
            {true, 3500.f, IM_COL32(51, 119, 51, 80)},
            {true, 5000.f, IM_COL32(102, 102, 17, 70)},
        }};
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    static std::optional<ImVec2> DockedOrigin();
    static ImVec2 DisplaySize();

    // You, your party, hero flags and pings, for another map laid over the same ground (the mission map).
    static void DrawParty(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max);

private:
    void DrawPage();
    void UpdateTerrain();
};
