#pragma once

#include "../core/Feature.h"

// The Hero window's Build page, in place of the game's Skills and Attributes window (K): your saved builds, you and your
// heroes, the bar, the attributes and every skill there is to put on it. Builds are changed as the game changes them
// from a saved template, so only in towns and outposts.
class BuildWindow : public Panel {
public:
    static BuildWindow& Instance()
    {
        static BuildWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Build Window"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOOK; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        bool replace = true; // the game's Skills and Attributes window is replaced by this page
        float x = -1.f;      // where it stands, as a part of the screen; below 0, the middle
        float y = -1.f;
        float size = 1.f;    // 1 is Guild Wars 2's Hero window at 1440p
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    bool WndProc(UINT message, WPARAM wparam, LPARAM lparam) override;

    [[nodiscard]] bool Enabled() const;
    // Shows the page, where another window of ours stood if `at` is its top left corner
    void Open(ImVec2 at);

private:
    void DrawPage();
};
