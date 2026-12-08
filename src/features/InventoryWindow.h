#pragma once

#include "../core/Feature.h"

// The inventory window in the manner of Guild Wars 2's Hero: Equipment window, drawn over the game's own. The game's
// window stays open underneath, because it is what draws the live 3D character; ours covers it and leaves a hole where
// the character is. Everything else comes from the game's item data.
class InventoryWindow : public Panel {
public:
    static InventoryWindow& Instance()
    {
        static InventoryWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Inventory Window"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOX_OPEN; }

    struct Options {
        bool visible = true;
        bool drag_band = true; // the game's title bar stays reachable, so the window can be dragged
        bool try_upgrades = false; // experimental: double-clicking an upgrade starts the game's own upgrade, with this window out of the way
        bool hide_bags = true; // the game's separate Bags window would show around ours, so it is kept closed meanwhile
    };

    void Init() override;
    void Update(float delta) override;
    void Shutdown() override;
    void Draw(IDirect3DDevice9*) override;

private:
    void DrawPage();
};
