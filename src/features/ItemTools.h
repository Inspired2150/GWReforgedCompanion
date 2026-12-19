#pragma once

#include <GWCA/GameEntities/Item.h>

#include "../core/Feature.h"

// What you can do with items, and what their tooltips tell you: a right-click menu on any item (store it, store all like
// it, open its wiki page, destroy it), the materials an item salvages into, and which quest a quest item belongs to.
class ItemTools : public Feature {
public:
    static ItemTools& Instance()
    {
        static ItemTools instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Items"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOX_OPEN; }

    struct Options {
        bool right_click_menu = true;
        bool menu_in_outpost = true;
        bool menu_in_explorable = true;
        bool wiki_link = true;
        bool junk_enabled = true;
        bool junk_markers = true;
        bool junk_summary = true;
        bool confirm_junk = true;
        bool sell_junk = false;
        bool show_salvage_info = true;
        Colors::SettingColor salvage_color = IM_COL32(190, 190, 190, 255);
        bool show_quest_info = true;
        bool show_stored = true;
        Colors::SettingColor quest_color = IM_COL32(255, 214, 74, 255);
        bool show_trader_prices = false; // off: the long explanation, which most do not want
        bool show_trader_short = true;   // one line: what a trader pays for all of it
        Colors::SettingColor price_color = IM_COL32(225, 225, 225, 255);
        Colors::SettingColor high_price_color = IM_COL32(255, 204, 92, 255);
        uint32_t high_price_threshold = 1000;
    };

    void Init() override;
    void Update(float delta_seconds) override;
    void Draw(IDirect3DDevice9* device) override;
    void Shutdown() override;

    // The colour the game names an item in: green, purple, gold, blue or white
    static ImU32 RarityColor(const GW::Item* item);

    // Opens the right-click menu for an item, as it would be on the game's own slots; for places that draw items themselves
    static void OpenMenu(const GW::Item* item);

    // Marks apply to a particular carried stack for this session.
    static bool IsJunk(const GW::Item* item);
    static const wchar_t* MaterialLabel(GW::Constants::MaterialSlot slot);
    static bool SellingJunk();
    static void SellMarked(uint32_t vendor_id);
    static bool ShowJunkMarkers();
    static bool ShowJunkSummary();
    static void ClearJunk();
    static const char* ToggleJunk(const GW::Item* item);

    // Kits and what they take, for places that draw items themselves: double-click a kit, then click the item
    static bool IsIdentificationKit(const GW::Item* item);
    static bool IsSalvageKit(const GW::Item* item);
    // The kit with this number while it is in the bags with a use left, else null. Use nothing else to find a kit: the
    // game keeps the record of a used-up one, and using that crashes it.
    static GW::Item* KitInBags(uint32_t kit_id);
    static bool CanBeIdentified(const GW::Item* item);
    static bool CanBeSalvaged(const GW::Item* item);
    // Whether this kit may take a rune or insignia off a piece of armour that is being worn (yours or a hero's). Only
    // for a piece that has one, and never with a lesser kit, which would break the piece down instead.
    static bool CanTakeUpgrades(const GW::Item* item, const GW::Item* kit);
    // "Unique", "Rare", "Uncommon" or "Magical"; "Common" for an ordinary weapon or armour, nothing for other ordinary things
    static const char* RarityWord(const GW::Item* item);
    // "Sword", "Upgrade Component" and the like; empty for what has no name of its own
    static const char* TypeName(GW::Constants::ItemType type);

    // Moves what an item is, as far as it goes, into the vault (a material to its own place first, then stacks, then free places) or into the bags
    static void DepositItem(uint32_t item_id);
    static void WithdrawItem(uint32_t item_id);

    // What the Companion adds to an item's tooltip (salvage materials, trader price, quest), as the game encodes text.
    // Game thread only.
    static std::wstring TooltipExtras(const GW::Item* item);
    // The "Common Materials: ..." lines alone, whether or not tooltips show them (for the search); game thread
    static std::wstring SalvageText(const GW::Item* item);

    // Sends every material in the bags to the vault, a few at a time; false when the vault is not in reach
    static bool DepositMaterials();
    // The same for every trophy in the bags
    static bool DepositTrophies();

    // Identify everything in the bags with this kit, one item after another. Render thread.
    static void IdentifyAll(uint32_t kit_id);

private:
    void DrawPage();
};
