#pragma once

#include "../core/Feature.h"

// A soft darkening over the ground of the minimap and the mission map that you have not been near yet, so that what is explored
// shows at a glance. It is kept per map, between visits too, except in dungeons: their levels are laid out again each time you
// go in, so what was explored last time says nothing.
class FogOfWar : public Feature {
public:
    static FogOfWar& Instance()
    {
        static FogOfWar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Fog of War"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CLOUD; }

    struct Options {
        bool show_on_minimap = true;
        bool show_on_mission_map = true;
        float strength = 0.38f;     // how dark the unexplored ground is, 0 to 1
        float vision = 2400.f;      // how far from you the ground counts as seen, in game units
        bool remember = true;       // keep what is explored for next time, outside dungeons
    };

    void Init() override;
    void Update(float delta_seconds) override;
    void Shutdown() override;

    // Draws the fog over the current map. `to_screen` turns a game position into a point on the screen.
    static void Overlay(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, bool minimap);

private:
    void DrawPage();
};
