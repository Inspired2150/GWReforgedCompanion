#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// What a build may be: which attributes a pair of professions has, what their ranks cost, and what may go on a bar of
// eight. Numbers are the game's own (profession, attribute and skill ids); nothing here asks the game, so that it can
// be tried on its own.
namespace BuildRules {
    constexpr size_t SLOTS = 8;
    constexpr size_t ATTRIBUTES = 45;   // the attribute ids run from 0 to 44
    constexpr uint8_t HIGHEST = 12;     // the highest rank that points can buy
    constexpr int PVE_ONLY_MOST = 3;    // skills of the title tracks and the like that one bar may hold
    constexpr uint32_t NO_ATTRIBUTE = 0xFF;

    struct Build {
        uint32_t primary = 0;
        uint32_t secondary = 0;
        std::array<uint8_t, ATTRIBUTES> ranks{}; // bought with points, without runes and the like
        std::array<uint32_t, SLOTS> skills{};    // 0 for an empty place

        bool operator==(const Build&) const = default;
    };

    struct Skill {
        uint32_t id = 0;
        uint32_t profession = 0;
        uint32_t attribute = NO_ATTRIBUTE;
        bool elite = false;
        bool pve_only = false;
        bool repeatable = false; // may be on the bar more than once (the Signet of Capture)
    };

    using SkillOf = std::function<Skill(uint32_t id)>;

    // A profession's attributes, in the order the game lists them
    std::vector<uint32_t> AttributesOf(uint32_t profession);
    bool IsPrimaryAttribute(uint32_t attribute);
    // Those that points can be put into: all of the primary profession's, and the secondary's but for its primary attribute
    std::vector<uint32_t> Trainable(uint32_t primary, uint32_t secondary);

    // The attribute of a profession that someone has the most ranks in; its primary attribute while they have none, and
    // NO_ATTRIBUTE for no profession
    uint32_t Strongest(uint32_t profession, const std::function<uint32_t(uint32_t attribute)>& rank_of);
    // Where an attribute's painting ("banner") or hexagon ("emblem") is under assets: Guild Wars 2's specialization art,
    // or this project's own for Assassin, Ritualist, Paragon and Dervish, which Guild Wars 2 has nothing for
    std::string ArtOf(const char* piece, uint32_t attribute);

    // Points a rank costs from nothing
    int CostOf(uint8_t rank);
    int Spent(const Build& build);
    // One rank up or down; false if it cannot be (not this build's attribute, at its end, or too few of `budget` points)
    bool Raise(Build& build, uint32_t attribute, int budget);
    bool Lower(Build& build, uint32_t attribute);

    // Puts a skill in a place of the bar as the game would: one that is on the bar already changes places with what was
    // there, a second elite puts out the first, and a fourth PvE-only skill is refused (false, nothing changed)
    bool Place(Build& build, size_t slot, const Skill& skill, const SkillOf& skill_of);
    void Remove(Build& build, size_t slot);
    void Swap(Build& build, size_t a, size_t b);

    // Takes another secondary profession, losing the old one's ranks and skills
    void SetSecondary(Build& build, uint32_t profession, const SkillOf& skill_of);
}
