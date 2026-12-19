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

    struct ExtraWindow {
        int mode = 1;
        int segment_mode = 0;
        bool enabled = false;
    };
    static constexpr size_t window_count = 4;

    struct Options {
        bool visible = true;
        bool lock_move = false;
        bool lock_size = false;
        bool use_own_background = false;
        bool painted_background = true;
        Colors::SettingColor background_color = IM_COL32(14, 13, 12, 235);
        float background_opacity = 0.02f;
        // bars
        float bar_height = 24.f;       // px
        float bar_spacing = 2.f;       // px between bars
        float bar_opacity = 0.9f;
        bool bar_gradient = true;
        bool show_rank = true;
        bool show_icons = true;
        // text
        float text_scale = 1.06f;
        bool text_outline = true;
        bool show_per_second = true;
        bool show_percent = true;
        bool compact_numbers = true;   // 12.3 k instead of 12345
        int mode = 0;
        int segment_mode = 0;
        std::array<ExtraWindow, window_count - 1> extra{};
        std::array<bool, window_count> docked{true, true, true, true};
        bool match_height = true;
        float dock_height = 222.f;
        bool link_fights = false;
        bool show_total = false;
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
    struct Selection {
        uint32_t history_id = 0;
        std::wstring selected_row;
    };
    std::array<Selection, window_count> selections;
    struct View {
        int& mode;
        int& segment_mode;
        Selection& selection;
    };
    View GetView(size_t slot);
    void AddWindow(int mode, size_t source);
    void SelectFight(size_t slot, int segment, uint32_t fight);
    void DrawPage();
    void DrawWindow(size_t slot, ImVec2 origin, ImVec2 size, bool docked);
    void DrawToolbar(size_t slot);
    void DrawBars(size_t slot);
    void DrawBreakdown(size_t slot);
    void Print(size_t slot, int rank, bool own);
};
