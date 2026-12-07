#pragma once

#include "../core/Feature.h"

// The Guild Wars 2 bottom bar: a round health globe in the middle with your skills split to either side of it, your
// energy above the left half and your effects (boons and conditions) above the right half.
class ActionBar : public Panel {
public:
    static ActionBar& Instance()
    {
        static ActionBar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Action Bar"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_FIST_RAISED; }

    struct Options {
        bool visible = true;
        float size = 1.f;    // 1 is the size it has on a 1080p screen
        float raise = 24.f;  // how far above the bottom edge, at that size
        bool show_energy = true;
        bool show_effects = true;
        bool show_numbers = true;
        bool clickable = true;
        bool hide_game_bars = true;  // the game's skill bar and effect icons
        bool hide_health_bar = true;
        bool hide_energy_bar = true;
        bool hid_health_bar = false; // switched off by the companion, so it is the companion that switches it back on
        bool hid_energy_bar = false;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

private:
    void DrawPage();
};
