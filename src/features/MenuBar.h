#pragma once

#include "../core/Feature.h"

// The icon row stays at the top left. The live Menu button sits under the
// gear to handle clicks and anchor the game's own drop-down; where it does not
// reach, a click on the gear presses it.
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
    void Shutdown() override;
    void Draw(IDirect3DDevice9* device) override;
    bool WndProc(UINT message, WPARAM wparam, LPARAM lparam) override;

    // The native drop-down also opens when the Companion menu bar is disabled.
    static bool PopupRect(ImVec2& min, ImVec2& max);
    static bool PopupContains(const ImVec2& point);

private:
    void DrawSettings();
};
