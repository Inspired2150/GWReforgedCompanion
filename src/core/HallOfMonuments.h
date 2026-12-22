#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// The account's Hall of Monuments progress, fetched from hom.guildwars2.com by character name. The client does not
// expose it, so this is the only source; the request carries nothing but the character name.
namespace HallOfMonuments {
    enum Monument { Honor, Devotion, Fellowship, Valor, Resilience, Count };
    struct Goal {
        std::string name;
        const char* how;
        unsigned progress, target, points;
        bool Complete() const { return progress >= target; }
    };

    struct Stats {
        bool ready = false;
        bool loading = false;
        bool failed = false;
        std::string checked_at;
        bool unchanged = false;
        uint32_t total = 0;
        std::array<uint32_t, 5> points{}; // Honor, Devotion, Fellowship, Valor, Resilience
        std::array<uint32_t, 5> maximum{18, 8, 8, 8, 8};
        std::string error;
        std::array<bool, 54> titles{};
        std::array<bool, 30> companions{};
        std::array<bool, 33> weapons{};
        std::array<bool, 20> armor{};
        std::array<unsigned, 4> minis{};
    };

    std::vector<Goal> Goals(const Stats& stats, Monument monument);
    std::vector<Goal> Collection(const Stats& stats, Monument monument);
    void Refresh();
    // Called from the game thread. Fetches once per character, in the background.
    void Update(bool enabled);
    Stats Get();
} // namespace HallOfMonuments
