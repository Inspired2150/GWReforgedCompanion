#pragma once

#include "../core/Feature.h"

// Extra information drawn on the game's own mission map: zone exits and dungeon entrances, chests, shrines, NPCs,
// elites, enemies, level changes and the walkable terrain, plus the navigation line to your destination.
class MissionMap : public Feature {
public:
    static MissionMap& Instance()
    {
        static MissionMap instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Mission Map"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_GLOBE; }

    struct Options {
        bool show_markers = true;      // master switch for the overlays
        bool show_exits = true;
        bool show_entrances = true;    // dungeon entrances
        bool show_levels = true;       // upper floors and the stairs/ramps between them
        bool show_bosses = true;       // elite skill bosses with their skill icon
        bool show_chests_and_shrines = true;
        bool show_npcs = true;
        bool show_mobs = true;
        bool show_toggles = true;      // the little on-map strip that switches the marker families
        bool show_all_quests = true;
        bool show_toolbox_markers = true;
        bool click_to_target = true;
        bool show_walkable_terrain = false;
        bool show_navigation = true;
        Colors::SettingColor terrain_outside_color = IM_COL32(6, 10, 18, 125);
        Colors::SettingColor terrain_edge_color = IM_COL32(185, 222, 230, 215);
        Colors::SettingColor terrain_glow_color = IM_COL32(110, 205, 215, 55);
        bool imported_toolbox_settings = false;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    bool WndProc(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    void DrawPage();
};
