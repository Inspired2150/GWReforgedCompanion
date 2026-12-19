#pragma once

#include "../core/Feature.h"
#include "../core/WindowLook.h"

namespace GW {
    struct WeaponSet;
    struct Item;
}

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
        bool drag_band = true; // the window is moved by dragging its title
        float window_size = 1.f; // the inventory window's size: 1 is Guild Wars 2's, at 1440p
        float hero_x = -1.f;     // where the inventory window stands, as a part of the screen; below 0, by the game's own
        float hero_y = -1.f;
        bool try_upgrades = true; // double-clicking an upgrade hands the screen to the game's own bags, where it is applied
        float bank_width = 564.f;  // the vault window's size, in units of the game's own window (which is 279 wide)
        float bank_height = 720.f;
        bool bags_window = true; // the game's Bags window (B) is replaced by one of ours
        float bags_x = 0.34f;    // where it stands, as a part of the screen
        float bags_y = 0.14f;
        int bags_columns = 14;   // places across, set by dragging its corner
        float bags_height = 0.f; // how tall, in its own units, set the same way; 0 fits what is in the bags
        float ui_scale = 1.f;    // the size of the game's interface, as last seen from its windows
        bool bank_window = true; // the vault box is covered by one window with all its panes and a search
        bool hide_bags = true; // the game's separate Bags window would show around ours, so it is kept closed meanwhile
        WindowLook equipment_look;
        WindowLook bags_look;
        float bags_size = 1.f;
        WindowLook vault_look;
        float vault_size = 1.f;
        bool restore_travel_heroes = true;
        bool vendor_window = true;
    };

    void Init() override;
    void Update(float delta) override;
    void Shutdown() override;
    void Draw(IDirect3DDevice9*) override;

    // The Hero window's size, which all its pages share
    static float& WindowSize();

    // Puts the Hero window away and brings up the game's own (H), for what only it holds
    void ShowGameHeroWindow();

    // Game thread: runs `act`, and any key it has the game press goes to the game, not to the Hero window
    static void WithGameKeys(const std::function<void()>& act);

    // The action bar uses the same item pictures and equip action as Equipment.
    struct SetPictures {
        IDirect3DTexture9* main;
        IDirect3DTexture9* offhand;
    };
    static SetPictures WeaponPictures(const GW::WeaponSet& set);
    static void WeaponSetTip(const GW::WeaponSet& set, int index, bool active);
    static void ActivateWeaponSet(int set);
    static IDirect3DTexture9* ShopIcon(const GW::Item* item);
    static const std::string& ShopText(const wchar_t* encoded);
    static void ShopTooltip(const GW::Item* item, const char* note);

private:
    void DrawInventory(IDirect3DDevice9*);
    void DrawPage();
};
