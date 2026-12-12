#pragma once

#include <array>
#include <cstdint>
#include <string>

// The account's Hall of Monuments progress, fetched from hom.guildwars2.com by character name. The client does not
// expose it, so this is the only source; the request carries nothing but the character name.
namespace HallOfMonuments {
    struct Stats {
        bool ready = false;
        bool loading = false;
        bool failed = false;
        uint32_t total = 0;
        std::array<uint32_t, 5> points{}; // Honor, Devotion, Fellowship, Valor, Resilience
        std::array<uint32_t, 5> maximum{18, 8, 8, 8, 8};
        std::string error;
    };

    // Called from the game thread. Fetches once per character, in the background.
    void Update(bool enabled);
    Stats Get();
} // namespace HallOfMonuments
