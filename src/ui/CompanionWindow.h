#pragma once

#include "../core/Feature.h"

// The home of GW Companion: one themed window with a page per feature, and a small floating button to open it.
// Features register their own page with RegisterPage and draw it with the GwUi widgets.
class CompanionWindow : public Panel {
public:
    static CompanionWindow& Instance()
    {
        static CompanionWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "GW Companion"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_COMPASS; }

    struct Options {
        bool open = true;
        bool show_button = true;
        float button_size = 39.f; // px on a 1080p screen
        bool lock_button = false;
        float ui_scale = 1.15f;
        float tooltip_delay = 0.14f; // seconds before a tooltip fades in
        float tooltip_fade = 0.15f; // seconds the fading takes
        int tooltip_font = 0;       // 0 is the panels' font, see Fonts::TooltipFont
        float tooltip_size = 1.2f;
        float tooltip_shade = 0.f;
        bool tooltip_below = false;
        float tooltip_distance = 30.f;
        bool tooltip_facts = true;
        int hud_font = 0;        // which font the in-game panels use, see Fonts::HudFontName
        float hud_scale = 1.15f; // how big their text is drawn
    };

    void Init() override;
    void Draw(IDirect3DDevice9*) override;

    // weighting orders the pages in the sidebar, lowest first
    static void RegisterPage(const char* name, const char* icon, const char* subtitle, std::function<void()> draw, float weighting = 100.f);

    // Show the window, optionally on a given page
    static void Open(const char* page = nullptr);
    static void Close();

    // Show the window and its button again, whatever was hidden. From any thread.
    static void Reveal();

private:
    void DrawButton();
    void DrawWindow();
};
