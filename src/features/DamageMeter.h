#pragma once

#include "../core/Feature.h"

// Damage, healing and damage taken for your party, per fight and overall.
class DamageMeter : public Panel {
public:
    static DamageMeter& Instance()
    {
        static DamageMeter instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Damage Meter"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CHART_BAR; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        bool lock_size = false;
        bool use_own_background = false;
        bool painted_background = true;
        Colors::SettingColor background_color = IM_COL32(14, 13, 12, 235);
        float background_opacity = 0.86f;
        // bars
        float bar_height = 22.f;       // px
        float bar_spacing = 2.f;       // px between bars
        float bar_opacity = 0.9f;
        bool bar_gradient = true;
        bool show_rank = true;
        bool show_icons = true;
        // text
        float text_scale = 1.f;
        bool text_outline = true;
        bool show_per_second = true;
        bool show_percent = true;
        bool compact_numbers = true;   // 12.3 k instead of 12345
        int mode = 0;
        int segment_mode = 0;
        bool clear_on_new_mission = false; // off: what is recorded stays for the whole session, until it is cleared by hand
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    static void Reset();
    // Prints the current view to chat, the same summary the report button posts (/dmg, /damage).
    static void PrintSummary(int rank = 0, bool own = false);

private:
    void DrawPage();
    void DrawToolbar();
    void DrawBars();
    void DrawBreakdown();
    void Report() const;
    void Print(int rank, bool own) const;

    uint32_t history_id = 0;
    std::wstring selected_row;
};
