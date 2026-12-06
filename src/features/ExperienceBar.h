#pragma once

#include "../core/Feature.h"

// A Guild Wars 2 style experience bar: a slim orange bar along the bottom of the screen, your skill points in a badge on
// the left and what the bar earns you (the next level, or a skill point once you are level 20) on the right.
class ExperienceBar : public Panel {
public:
    static ExperienceBar& Instance()
    {
        static ExperienceBar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Experience Bar"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_STAR; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        float width = 760.f;
        float bar_height = 10.f;
        int badge_value = 0; // 0 skill points earned in total, 1 skill points available, 2 skills unlocked
        bool show_label = true;
        bool show_percent = false;
        bool show_ticks = true;
        Colors::SettingColor fill_top = IM_COL32(255, 190, 60, 255);
        Colors::SettingColor fill_bottom = IM_COL32(214, 108, 14, 255);
        Colors::SettingColor track_color = IM_COL32(16, 13, 10, 225);
        Colors::SettingColor frame_color = IM_COL32(150, 118, 58, 255);
    };

    void Init() override;
    void Draw(IDirect3DDevice9*) override;

private:
    void DrawPage();
};
