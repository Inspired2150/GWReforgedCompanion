#pragma once

#include <GWCA/GameEntities/Item.h>

// Items whose requirements you want to keep an eye on: what a crafter asks in materials and gold, what a collector asks
// in collectables, what a merchant asks in gold. They are added from the vendor window and shown in the quest tracker,
// and kept in settings.json, so they last from one visit to the next.
namespace ItemTracking {
    struct Material {
        uint32_t slot = 0;   // GW::Constants::MaterialSlot
        uint32_t amount = 0;
        uint32_t file = 0;   // its picture
    };

    struct Entry {
        uint32_t model = 0;        // the offered item's model
        uint32_t icon = 0;         // the file of its picture
        std::string name;
        std::string vendor;        // "Crafter", "Collector", "Merchant"
        uint32_t map = 0;          // where it was offered
        uint32_t gold = 0;
        std::vector<Material> materials;
        std::string collect;       // what a collector asks for, as it names it ("Stone Claws")
        uint32_t collect_amount = 0;
    };

    // Registers the list with the settings. Call once, before the settings are loaded.
    void Init();

    void Add(Entry entry);
    void Remove(size_t index);
    [[nodiscard]] bool IsTracked(uint32_t model, const std::string& name);
    void Untrack(uint32_t model, const std::string& name);
    [[nodiscard]] std::vector<Entry> All();

    // The file of an item's picture, as the bags draw it.
    [[nodiscard]] uint32_t IconFile(const GW::Item* item);
    // That picture, once it has been read from the game's archive.
    [[nodiscard]] IDirect3DTexture9* Picture(uint32_t file);

    // A collector's "5 Stone Claws" (or "Stone Claws: 5") as the name and how many; false when there is no number in it.
    bool ParseCollect(const std::string& text, std::string& name, uint32_t& amount);

    // How many you have: on you (bags) and in the vault. Render thread; read again at most twice a second.
    struct Have {
        uint32_t carried = 0;
        uint32_t stored = 0;
    };
    [[nodiscard]] Have OfMaterial(uint32_t slot);
    [[nodiscard]] Have OfCollectable(const std::string& name);
    [[nodiscard]] Have OfGold();
    // One of that material or collectable that you have (in the bags if you carry any), for its tooltip; 0 when you have none.
    [[nodiscard]] uint32_t SampleOfMaterial(uint32_t slot);
    [[nodiscard]] uint32_t SampleOfCollectable(const std::string& name);
    // A material's tooltip: the item's own when you have one, else one put together like it (picture, name, kind, what a
    // trader pays), with `note` at the bottom. Render thread, while the mouse is on it.
    void MaterialTooltip(uint32_t slot, uint32_t file, const std::string& note);
    // The colour of an amount needed: green when your bags hold it, yellow when the vault makes it up, red otherwise.
    [[nodiscard]] ImU32 AmountColor(uint32_t amount, Have have);

    // Whether everything is in your bags and purse.
    [[nodiscard]] bool Ready(const Entry& entry);
} // namespace ItemTracking
