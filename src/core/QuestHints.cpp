#include "Common.h"

#include "QuestHints.h"

namespace {
    using QuestHints::Entry;
    using Map = GW::Constants::MapID;

    // Found with the user, 2026-12-15: the Gate of Anguish stayed shut for a character who had finished Nightfall
    constexpr Entry entries[] = {
        {"Gate of Anguish",
         "Talk to the Guardian of Whispers in the Chantry of Secrets, then /kneel before the statue of the Goddess of Truth and talk to the Seer of Truth. Nightfall must be finished on this character.",
         Map::Chantry_of_Secrets_outpost, "It is in Elona, due west of Wehhan Terraces, and the Nightfall story quest Rally the Princes leads there."},
    };
}

const QuestHints::Entry* QuestHints::Find(const std::string& name)
{
    for (const auto& entry : entries) {
        if (name == entry.name) {
            return &entry;
        }
    }
    return nullptr;
}

namespace {
    struct Way {
        const char* objective; // a phrase in the objective's words
        const char* here;      // the place it is of use in
        const char* hint;
        GW::Vec2f portal; // where on that map; the game's own list of portals has it (a one-way one at the south west corner)
    };
    constexpr Way ways[] = {
        {"Stygian Veil", "Gate of Anguish",
         "Take the southwest portal.", {-1227.f, -20349.f}},
    };
}

std::string QuestHints::ForObjective(const std::string& objective, const std::string& here)
{
    for (const auto& way : ways) {
        if (here == way.here && objective.find(way.objective) != std::string::npos) {
            return way.hint;
        }
    }
    return {};
}

std::string QuestHints::PortalName(const GW::Constants::MapID map, const GW::Vec2f& portal)
{
    // the portals inside one zone (the Domain of Anguish is one map to the game); the south west one was confirmed in game
    struct Named {
        GW::Constants::MapID map;
        GW::Vec2f at;
        const char* name;
    };
    static constexpr Named named[] = {
        {static_cast<GW::Constants::MapID>(474), {-1227.f, -20349.f}, "Stygian Veil"},
    };
    for (const auto& entry : named) {
        if (entry.map == map && std::hypot(entry.at.x - portal.x, entry.at.y - portal.y) < 400.f) {
            return entry.name;
        }
    }
    return {};
}

bool QuestHints::PortalFor(const std::string& objective, const std::string& here, GW::Vec2f& position)
{
    for (const auto& way : ways) {
        if (here == way.here && objective.find(way.objective) != std::string::npos) {
            position = way.portal;
            return true;
        }
    }
    return false;
}

std::string QuestHints::HowToUnlock(const GW::Constants::MapID, const std::string& name)
{
    const auto entry = Find(name);
    return entry ? entry->how : std::string();
}
