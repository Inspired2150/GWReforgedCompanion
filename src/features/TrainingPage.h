#pragma once

#include "../core/Feature.h"
#include "../core/WindowLook.h"
#include "HeroFrame.h"

// The Hero window's Training page, after Guild Wars 2's Training panel and in place of the game's Hero window (H).
// Level, skill points and experience stand over a list of factions, titles and what the account holds; the chosen one is
// shown in a large ring. The Hero window (InventoryWindow) frames it; this draws what is inside.
class TrainingPage : public Feature {
public:
    static TrainingPage& Instance()
    {
        static TrainingPage instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Training Page"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_GEM; }

    struct Options {
        bool replace = true; // the Hero window's key (H) opens this page instead
        WindowLook look;
    };

    void Init() override;
    void Update(float delta) override;

    [[nodiscard]] bool Enabled() const;
    [[nodiscard]] const WindowLook& Look() const;
    // Render thread
    void DrawContent(const HeroFrame::Place& place);

private:
    void DrawSettings();
};
