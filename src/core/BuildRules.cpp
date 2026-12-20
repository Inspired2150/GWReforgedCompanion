#include "BuildRules.h"

#include <algorithm>
#include <format>
#include <string_view>

namespace {
    // by profession: Warrior 1, Ranger, Monk, Necromancer, Mesmer, Elementalist, Assassin, Ritualist, Paragon, Dervish 10
    const std::array<std::vector<uint32_t>, 11> attributes_by_profession = {{
        {},
        {17, 18, 19, 20, 21}, // Strength, Axe, Hammer, Swordsmanship, Tactics
        {22, 23, 24, 25},     // Beast Mastery, Expertise, Wilderness Survival, Marksmanship
        {13, 14, 15, 16},     // Healing, Smiting, Protection, Divine Favor
        {4, 5, 6, 7},         // Blood, Death, Soul Reaping, Curses
        {0, 1, 2, 3},         // Fast Casting, Illusion, Domination, Inspiration
        {8, 9, 10, 11, 12},   // Air, Earth, Fire, Water, Energy Storage
        {29, 30, 31, 35},     // Daggers, Deadly Arts, Shadow Arts, Critical Strikes
        {32, 33, 34, 36},     // Communing, Restoration, Channeling, Spawning Power
        {37, 38, 39, 40},     // Spear, Command, Motivation, Leadership
        {41, 42, 43, 44},     // Scythe, Wind Prayers, Earth Prayers, Mysticism
    }};

    bool Has(const std::vector<uint32_t>& list, const uint32_t value) { return std::ranges::find(list, value) != list.end(); }
}

const char* BuildRules::AttributeName(const uint32_t attribute)
{
    static constexpr const char* names[BuildRules::ATTRIBUTES] = {
        "Fast Casting", "Illusion Magic", "Domination Magic", "Inspiration Magic", "Blood Magic", "Death Magic", "Soul Reaping", "Curses", "Air Magic", "Earth Magic", "Fire Magic", "Water Magic",
        "Energy Storage", "Healing Prayers", "Smiting Prayers", "Protection Prayers", "Divine Favor", "Strength", "Axe Mastery", "Hammer Mastery", "Swordsmanship", "Tactics", "Beast Mastery",
        "Expertise", "Wilderness Survival", "Marksmanship", "", "", "", "Dagger Mastery", "Deadly Arts", "Shadow Arts", "Communing", "Restoration Magic", "Channeling Magic", "Critical Strikes",
        "Spawning Power", "Spear Mastery", "Command", "Motivation", "Leadership", "Scythe Mastery", "Wind Prayers", "Earth Prayers", "Mysticism"};
    return attribute < BuildRules::ATTRIBUTES ? names[attribute] : "";
}

std::vector<uint32_t> BuildRules::AttributesOf(const uint32_t profession)
{
    return profession < attributes_by_profession.size() ? attributes_by_profession[profession] : std::vector<uint32_t>{};
}

bool BuildRules::IsPrimaryAttribute(const uint32_t attribute)
{
    constexpr uint32_t primaries[] = {0, 6, 12, 16, 17, 23, 35, 36, 40, 44};
    return std::ranges::find(primaries, attribute) != std::end(primaries);
}

std::vector<uint32_t> BuildRules::Trainable(const uint32_t primary, const uint32_t secondary)
{
    auto list = AttributesOf(primary);
    if (secondary != primary) {
        for (const auto attribute : AttributesOf(secondary)) {
            if (!IsPrimaryAttribute(attribute)) {
                list.push_back(attribute);
            }
        }
    }
    return list;
}

uint32_t BuildRules::Strongest(const uint32_t profession, const std::function<uint32_t(uint32_t attribute)>& rank_of)
{
    uint32_t best = NO_ATTRIBUTE, best_score = 0, primary = NO_ATTRIBUTE;
    for (const auto attribute : AttributesOf(profession)) {
        const bool is_primary = IsPrimaryAttribute(attribute);
        if (is_primary) {
            primary = attribute;
        }
        // on equal ranks the other attribute says more about the build than the primary one
        const auto rank = rank_of(attribute);
        const auto score = rank ? rank * 2 + (is_primary ? 0 : 1) : 0;
        if (score > best_score) {
            best = attribute;
            best_score = score;
        }
    }
    return best != NO_ATTRIBUTE ? best : primary;
}

std::string BuildRules::ArtOf(const char* piece, const uint32_t attribute)
{
    const bool ours = attribute >= 29 || std::string_view(piece) == "banner";
    return std::format("{}/{}_{:02}.png", ours ? "gw1/attributes" : "gw2/buildpage", piece, attribute);
}

int BuildRules::CostOf(const uint8_t rank)
{
    constexpr int total[HIGHEST + 1] = {0, 1, 3, 6, 10, 15, 21, 28, 37, 48, 61, 77, 97};
    return total[std::min(rank, HIGHEST)];
}

int BuildRules::Spent(const Build& build)
{
    int spent = 0;
    for (const auto attribute : Trainable(build.primary, build.secondary)) {
        spent += CostOf(build.ranks[attribute]);
    }
    return spent;
}

bool BuildRules::Raise(Build& build, const uint32_t attribute, const int budget)
{
    if (!Has(Trainable(build.primary, build.secondary), attribute) || build.ranks[attribute] >= HIGHEST) {
        return false;
    }
    const auto rank = build.ranks[attribute];
    if (Spent(build) + CostOf(static_cast<uint8_t>(rank + 1)) - CostOf(rank) > budget) {
        return false;
    }
    build.ranks[attribute]++;
    return true;
}

bool BuildRules::Lower(Build& build, const uint32_t attribute)
{
    if (attribute >= ATTRIBUTES || !build.ranks[attribute]) {
        return false;
    }
    build.ranks[attribute]--;
    return true;
}

bool BuildRules::Place(Build& build, const size_t slot, const Skill& skill, const SkillOf& skill_of)
{
    if (slot >= SLOTS || !skill.id) {
        return false;
    }
    if (!skill.repeatable) {
        for (size_t other = 0; other < SLOTS; other++) {
            if (build.skills[other] == skill.id) {
                Swap(build, slot, other);
                return true;
            }
        }
    }
    auto skills = build.skills;
    skills[slot] = 0;
    int pve_only = skill.pve_only ? 1 : 0;
    for (auto& held : skills) {
        if (!held) {
            continue;
        }
        const auto other = skill_of(held);
        if (skill.elite && other.elite) {
            held = 0;
        }
        else if (other.pve_only) {
            pve_only++;
        }
    }
    if (skill.pve_only && pve_only > PVE_ONLY_MOST) {
        return false;
    }
    skills[slot] = skill.id;
    build.skills = skills;
    return true;
}

void BuildRules::Remove(Build& build, const size_t slot)
{
    if (slot < SLOTS) {
        build.skills[slot] = 0;
    }
}

void BuildRules::Swap(Build& build, const size_t a, const size_t b)
{
    if (a < SLOTS && b < SLOTS) {
        std::swap(build.skills[a], build.skills[b]);
    }
}

void BuildRules::SetSecondary(Build& build, const uint32_t profession, const SkillOf& skill_of)
{
    if (profession == build.secondary || profession == build.primary) {
        return;
    }
    const auto old = build.secondary;
    for (const auto attribute : AttributesOf(old)) {
        build.ranks[attribute] = 0;
    }
    for (auto& held : build.skills) {
        if (held && old && skill_of(held).profession == old) {
            held = 0;
        }
    }
    build.secondary = profession;
}
