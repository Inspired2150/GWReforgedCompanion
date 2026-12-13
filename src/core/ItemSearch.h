#pragma once

#include <string>
#include <vector>

// How the searches of the vault, the bags and the hero's item list read what is typed. Nothing here asks the game, so
// that it can be tried on its own.
//
// Every word typed has to be found, in any order. "Words in quotes" are found as one piece, -word leaves out what has
// it, a plural finds the singular too, and q9 is "Requires 9", as players write it.
namespace ItemSearch {
    // What can be found of an item, all in lower case
    struct Text {
        std::string words; // its name and everything its tooltip says: found anywhere
        std::string tags;  // its kind, rarity and the like: found only at the start of a word ("common" is not in "uncommon")
    };

    struct Term {
        std::string text;
        bool excluded = false;
    };

    using Query = std::vector<Term>;

    std::string Lower(std::string text);
    Query Parse(const std::string& typed);
    bool Matches(const Query& query, const Text& item);
}
