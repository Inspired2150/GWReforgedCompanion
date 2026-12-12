#pragma once

#include "../core/Feature.h"

// The line that leads you to your destination, drawn on the ground in front of you: a soft glowing ribbon with chevrons
// flowing towards the goal and a beacon where it ends.
class NavigationTrail : public Feature {
public:
    static NavigationTrail& Instance()
    {
        static NavigationTrail instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Navigation Trail"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_ROUTE; }

    struct Options {
        bool use_quest_color = false;
        Colors::SettingColor color = IM_COL32(110, 215, 255, 255);
        float width = 16.f;
        float opacity = 0.85f;
        float glow = 0.55f;
        bool chevrons = true;
        float chevron_spacing = 190.f;
        float flow_speed = 240.f;
        float fade_near = 260.f;
        float trail_length = 4000.f;
        bool beacon = true;
        float beacon_height = 900.f;
        bool occlude = true;
        float max_distance = 6000.f;
        float fog = 0.75f;
    };

    void Init() override;
    void Suspend() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

    // The cards for the Navigation page
    static void DrawCards();
};
