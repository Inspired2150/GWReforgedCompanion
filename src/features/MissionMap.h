#pragma once

#include <GWCA/GameContainers/GamePos.h>

#include "../core/Feature.h"

namespace GW {
    struct AgentLiving;
}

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
        bool show_tameable = true;     // charmable animals, marked with a paw
        bool show_toggles = true;      // the little on-map strip that switches the marker families
        bool show_all_quests = true;
        bool show_toolbox_markers = true;
        bool click_to_target = true;
        bool show_walkable_terrain = false;
        bool show_navigation = true;
        bool show_game_icons = true;       // the game's own shrines, keys, doors... drawn again over the paint
        bool terrain_texture = true;       // the zone's own ground painted over the game's map
        float inside_texture = 1.f;        // where you can walk: how much of it, and how bright
        float inside_brightness = 0.95f;
        float outside_texture = 1.f;       // and the same for everywhere else
        float outside_brightness = 0.45f;
        bool show_edge_line = false;       // a line and glow along the edge of the walkable ground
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
    static bool Contains(const ImVec2& cursor);

    // Exits, chests, shrines and townspeople for another map of the same ground (the minimap). Returns the text for
    // whichever the mouse is over, or nothing.
    // The exit (portal) of this map nearest to a spot, in game units, if there is one within that distance.
    static bool ExitInfoNear(const GW::Vec2f& game, float within, std::string& name, GW::Vec2f& exit_game);
    static std::string DrawPlaces(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max, bool exits, bool chests_and_shrines, bool townspeople, ImVec2* found = nullptr);
    // Whether one of our own exit or entrance markers is within this many game units of a spot.
    static bool ExitNear(float x, float y, float distance);
    // Whether DrawPlaces marks someone with a service (merchant, trainer...) at this spot, in game units.
    static bool HasServiceAt(float x, float y);
    // Whether this living is a charmable animal (a tameable beast).
    static bool IsTameable(const GW::AgentLiving* living);
    // Whether this living is a default friendly NPC (no service icon of its own), heroes included.
    static bool IsDefaultNpc(const GW::AgentLiving* living);

private:
    void DrawPage();
};
