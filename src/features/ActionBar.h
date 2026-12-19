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
        float size = 1.f;
        float raise = 22.f;
        bool pixel_layout = false;
        bool show_energy = true;
        bool show_effects = true;
        bool show_numbers = true;
        bool clickable = true;
        float hp_text_size = 29.f;    // px at the 1080p size
        float regen_text_size = 27.f;
        bool hide_game_bars = true;  // the game's skill bar and effect icons
        bool hide_health_bar = true;
        bool hide_energy_bar = true;
        bool weapon_sets = true;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    // Where the pet bar goes: the bottom left corner of the free space above the left half of the bar (above the energy
    // diamonds), how wide that half is, and the scale the bar is drawn at
    static bool LeftHalfAnchor(ImVec2& bottom_left, float& width, float& scale);

private:
    void DrawPage();
};
