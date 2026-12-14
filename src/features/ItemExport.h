#pragma once

#include "../core/Feature.h"

// Writes what is in your bags, on you, on your heroes and in the vault to a text file, for keeping or for showing to
// others. Typed in the game's chat as /export (each item with all that is known of it) or /export short (a list), or
// asked for from the Items page.
class ItemExport : public Feature {
public:
    static ItemExport& Instance()
    {
        static ItemExport instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Item Export"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_FILE_ALT; }

    void Init() override;
    void Update(float delta) override;
    void Shutdown() override;

    // Any thread. The file is written once the game has put the names into words, a moment later.
    static void Request(bool full);
};
