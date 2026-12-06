#pragma once

#include <GWCA/GameEntities/Item.h>

// What items sell for to the traders, from the public price list that GWToolbox++ users share
// (https://kamadan.gwtoolbox.com), for runes, insignias, dyes and materials. The list is fetched once in a while on a
// background thread; only the request itself goes out, nothing about you or your game.
namespace Prices {
    // Starts fetching when the list is missing or old. Call every game frame.
    void Update();

    // True once after the list changed (so a tooltip can be built again with the new prices).
    bool TakeChanged();

    // The trader price in gold of the item itself (materials) or of the n-th priced upgrade inserted in it (runes and
    // insignias on armor, dyes), and its name. 0 when there is none.
    uint32_t ForItem(const GW::Item* item, std::string* name = nullptr, unsigned index = 0);
} // namespace Prices
