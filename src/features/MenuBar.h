#pragma once

#include "../core/Feature.h"

// Guild Wars 2's row of small icons at the top left, where the game has its "Menu" button. Each icon presses the game's
// own key for its window. The first one, the gear, lies over the game's button and lets the mouse through to it, so the
// game's menu opens exactly as it did; the word is covered with ink.
class MenuBar : public Feature {
public:
    static MenuBar& Instance()
    {
        static MenuBar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Menu Bar"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BARS; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        bool enabled = true;
        float size = 1.f;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9* device) override;

    // The native drop-down also opens when the Companion menu bar is disabled.
    static bool PopupRect(ImVec2& min, ImVec2& max);
    static bool PopupContains(const ImVec2& point);

private:
    void DrawSettings();
};
