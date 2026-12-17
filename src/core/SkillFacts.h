#pragma once

#include <string>
#include <vector>

// What a skill does, taken out of the game's short description of it ("Sword Attack. Inflicts Bleeding condition
// (21 seconds).") as rows of facts, as Guild Wars 2 lists them under a skill. Anything that depends on something ("if
// target foe is moving", "when it ends") keeps those words with it, and what is not understood gives no row: better
// none than a wrong one. Only English reads; other languages give nothing. Nothing here asks the game, so that it can
// be tried on its own.
namespace SkillFacts {
    enum class Kind {
        Duration,
        Condition,
        Damage,
        BonusDamage,
        Healing,
        LifeSteal,
        Regeneration,
        Degeneration,
        EnergyGain,
        EnergySteal,
        EnergyLoss,
        EnergyRegeneration,
        EnergyDegeneration,
        ArmorPenetration,
        Knockdown,
        Interrupt,
        SpiritLevel,
        Lifespan,
        Radius,
        Speed, // moving faster
        Slow,
    };

    struct Fact {
        Kind kind;
        std::string value;        // a number or a range ("5...21"); the word for a radius; empty where there is none
        std::string what;         // the condition's name, the kind of damage, or how long a change of speed lasts
        std::string note;         // what it depends on, in the description's words
        bool self = false;        // a condition you take on yourself
        bool each_second = false; // damage dealt every second
    };

    // `concise` is the game's short description with its numbers in. `condition_lasts` says that a duration standing
    // alone ("(5...20 seconds.)") is that of a condition named without one: so for attacks, signets and plain spells,
    // not for what itself stays on someone, such as a hex.
    std::vector<Fact> From(const std::string& concise, bool condition_lasts);

    // The row as it is written, without its note
    std::string Line(const Fact& fact);
    // What a condition does, in few words
    const char* ConditionEffect(const std::string& name);
}
