#pragma once

#include "../core/Feature.h"

// The Guild Wars 2 experience bar: a slim gold bar along the whole bottom edge of the screen in ten parts, your skill
// points in a tab on the left, and what the bar earns you (the next level, or a skill point once you are level 20) in a
// tab on the right.
class ExperienceBar : public Panel {
public:
    static ExperienceBar& Instance()
    {
        static ExperienceBar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Experience Bar"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_STAR; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        bool visible = true;
        float size = 1.f;    // 1 is the size it has on a 1080p screen, scaled with the height of the screen
        int badge_value = 0; // 0 skill points earned in total, 1 skill points available, 2 skills unlocked
        bool show_label = true;
        bool show_ticks = false; // no longer used: the bar is one bar
        bool hide_game_bar = true; // the game's own experience bar is put out of sight while this one shows
        Colors::SettingColor fill_color = IM_COL32(255, 255, 255, 255); // tints the bar's gold texture (white: as it is)
        Colors::SettingColor track_color = IM_COL32(52, 50, 38, 235);
    };

    void Init() override;
    void Update(float delta) override;
    void Shutdown() override;
    void Draw(IDirect3DDevice9*) override;

private:
    void DrawPage();
};
