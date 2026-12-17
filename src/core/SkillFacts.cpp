#include "SkillFacts.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <regex>

// The rules were worked out on all 1,516 player skills' short descriptions. They look for known phrases inside each
// sentence, after setting aside whatever the sentence says it depends on, so that "if target foe is Bleeding" is never
// read as a foe being made to bleed.
namespace {
    using SkillFacts::Fact;
    using SkillFacts::Kind;

#define NUMBER "\\d+(?:\\.\\.\\.?\\d+)*"
#define CONDITION "Bleeding|Blind(?:ness|ed)?|Burning|Cracked Armor|Crippled?|Dazed|Deep Wound|Disease[d]?|Poison(?:ed)?|Weakness|Weakened"

    std::regex Any(const char* pattern) { return std::regex(pattern, std::regex::ECMAScript | std::regex::icase); }
    std::regex Cased(const char* pattern) { return std::regex(pattern, std::regex::ECMAScript); }

    bool Has(const std::string& text, const std::regex& pattern) { return std::regex_search(text, pattern); }

    void Join(std::string& note, const std::string& more)
    {
        if (!more.empty()) {
            note += note.empty() ? more : "; " + more;
        }
    }

    std::string Lower(std::string text)
    {
        if (!text.empty()) {
            text[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[0])));
        }
        return text;
    }

    std::string Trim(const std::string& text)
    {
        const auto first = text.find_first_not_of(" \t\r\n");
        return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    }

    std::string Condition(std::string word)
    {
        std::ranges::transform(word, word.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (word.starts_with("blind")) return "Blind";
        if (word.starts_with("disease")) return "Disease";
        if (word.starts_with("poison")) return "Poison";
        if (word.starts_with("cripple")) return "Crippled";
        if (word.starts_with("weak")) return "Weakness";
        if (word == "dazes") return "Dazed";
        if (word == "cracked armor") return "Cracked Armor";
        if (word == "deep wound") return "Deep Wound";
        word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
        return word;
    }

    // a full stop ends a sentence where what follows can start one
    std::vector<std::string> Sentences(const std::string& body)
    {
        std::vector<std::string> sentences;
        size_t from = 0;
        for (size_t i = 0; i + 1 < body.size(); i++) {
            if (body[i] != '.' || body[i + 1] != ' ') {
                continue;
            }
            size_t next = i + 1;
            while (next < body.size() && body[next] == ' ') {
                next++;
            }
            if (next < body.size() && (std::isupper(static_cast<unsigned char>(body[next])) || std::isdigit(static_cast<unsigned char>(body[next])) || body[next] == '(' || body[next] == '+' || body[next] == '-')) {
                sentences.push_back(body.substr(from, i + 1 - from));
                from = next;
                i = next - 1;
            }
        }
        sentences.push_back(body.substr(from));
        return sentences;
    }

    // "38% chance to cause knock-down": what follows the odds only may happen
    std::string WithOdds(std::string note, const std::string& before)
    {
        static const auto odds = Any("(" NUMBER "% chance)[^,.]*$");
        std::smatch m;
        if (std::regex_search(before, m, odds)) {
            Join(note, m.str(1));
        }
        return note;
    }

    // What one sentence says happens, once what it depends on is out of it
    // `tail` is the part of the note that stood after what the sentence says, if any
    void Read(const std::string& s, const std::string& note, const std::string& tail, const std::string& trailing, const bool have_header, std::vector<Fact>& facts)
    {
        const auto add = [&facts, &note](const Kind kind, const std::string& value) { facts.push_back({kind, value, {}, note}); };
        std::smatch m;

        // "Burning causes -7 Health degeneration" only explains the condition
        static const auto explains = Any("^(?:" CONDITION ") causes\\b");
        if (Has(s, explains)) {
            return;
        }
        {
            static const auto conditions = Any("\\b(?:inflicts?|inflicting|applies|apply|causes?|causing|(?:you |foes? |target foe )?(?:begins?|starts?|suffers?(?: from)?|becomes?)|you are(?: also)?|(?:are|is|have|has)(?: also)?)\\s+(?:the |an? )?((?:(?:an? )?(?:" CONDITION
                                               ")(?: conditions?)?(?:\\s*\\(" NUMBER " seconds?\\))?(?:,\\s*(?:and )?|\\s+and\\s+|\\s*))+)(?:conditions?)?\\s*(?:\\((" NUMBER ") seconds?\\)|for (" NUMBER ") seconds?|(" NUMBER ") seconds?\\b)?");
            static const auto one = Any("(" CONDITION ")(?: conditions?)?(?:\\s*\\((" NUMBER ") seconds?\\))?");
            // "are" and "have" only say that someone is made to: without a length they say how someone already is
            static const auto says_how = Any("^(?:are|is|have|has)\\b");
            static const auto yourself = Any("^you (?:begin|start|suffer|become|are)");
            static const auto after = Any("^[^.()]*\\((" NUMBER ") seconds?\\)");
            static const auto kept_off = Any("\\b(immune|unaffected|cannot|prevents?|not)\\b[^,.]*$");
            static const auto on_whom = Any("\\b(on (?:anyone who|foes? (?:using|who|that))\\b[^.]*)$");
            for (std::sregex_iterator found(s.begin(), s.end(), conditions), end; found != end; ++found) {
                const auto& match = *found;
                const auto before = s.substr(0, static_cast<size_t>(match.position(0)));
                if (Has(before, kept_off)) {
                    continue;
                }
                const auto whole = match.str(0);
                const auto names = match.str(1);
                const auto rest = s.substr(static_cast<size_t>(match.position(0) + match.length(0)));
                auto seconds = match[2].matched ? match.str(2) : match[3].matched ? match.str(3) : match[4].matched ? match.str(4) : std::string();
                if (seconds.empty()) {
                    for (std::sregex_iterator name(names.begin(), names.end(), one); name != end; ++name) {
                        if ((*name)[2].matched) {
                            seconds = name->str(2);
                        }
                    }
                }
                if (seconds.empty()) {
                    std::smatch later;
                    seconds = std::regex_search(rest, later, after) ? later.str(1) : trailing;
                }
                if (Has(whole, says_how) && seconds.empty()) {
                    continue;
                }
                auto own = WithOdds(note, before);
                std::smatch whom;
                if (std::regex_search(rest, whom, on_whom)) {
                    Join(own, whom.str(1));
                }
                for (std::sregex_iterator name(names.begin(), names.end(), one); name != end; ++name) {
                    facts.push_back({Kind::Condition, (*name)[2].matched ? name->str(2) : seconds, Condition(name->str(1)), own, Has(whole, yourself)});
                }
            }
            // the condition as a verb: "Blinds all adjacent foes (4 seconds)"
            static const auto does = Any("\\b(Blinds|Dazes|Poisons|Cripples|Weakens)\\b[^.()]{0,40}?(?:\\((" NUMBER ") seconds?\\)|for (" NUMBER ") seconds?)");
            if (std::regex_search(s, m, does) && !Has(m.prefix().str(), kept_off)) {
                facts.push_back({Kind::Condition, m[2].matched ? m.str(2) : m.str(3), Condition(m.str(1)), WithOdds(note, m.prefix().str()), false});
            }
            static const auto bleed = Any("^you bleed for (" NUMBER ") seconds");
            if (std::regex_search(s, m, bleed)) {
                facts.push_back({Kind::Condition, m.str(1), "Bleeding", note, true});
            }
        }

        static const auto holds = Any("^(?:Also )?(?:hexes|enchants) [^.]*?\\((" NUMBER ") seconds?\\)");
        if (!have_header && std::regex_search(s, m, holds)) {
            add(Kind::Duration, m.str(1));
        }
        static const auto spirit = Any("Creates a level (" NUMBER ") spirit");
        if (std::regex_search(s, m, spirit)) {
            add(Kind::SpiritLevel, m.str(1));
        }
        static const auto lifespan = Any("\\((" NUMBER ") second lifespan\\)");
        if (std::regex_search(s, m, lifespan)) {
            add(Kind::Lifespan, m.str(1));
        }

        static const auto life_steal = Any("\\bsteals? (?:up to )?(" NUMBER ") Health");
        static const auto heals = Any("\\b(?:heals?|healed)\\b[^.]*?\\bfor (" NUMBER ")(?![\\d.%])(?! seconds)(?! Energy)");
        static const auto gains_health = Any("\\bgain(?:s|ing)?\\b[^.]*?\\b(" NUMBER ") Health(?! regen| degen| loss)");
        if (std::regex_search(s, m, life_steal)) {
            add(Kind::LifeSteal, m.str(1));
        }
        else if (std::regex_search(s, m, heals) || std::regex_search(s, m, gains_health)) {
            add(Kind::Healing, m.str(1));
        }

        static const auto health_over_time = Any("(" NUMBER ") Health (regeneration|degeneration)");
        if (std::regex_search(s, m, health_over_time)) {
            add(std::tolower(static_cast<unsigned char>(m.str(2)[0])) == 'r' ? Kind::Regeneration : Kind::Degeneration, m.str(1));
        }
        static const auto energy_over_time = Any("(" NUMBER ") Energy (regeneration|degeneration)");
        if (std::regex_search(s, m, energy_over_time)) {
            add(std::tolower(static_cast<unsigned char>(m.str(2)[0])) == 'r' ? Kind::EnergyRegeneration : Kind::EnergyDegeneration, m.str(1));
        }
        static const auto energy_gained = Any("\\bgains? (" NUMBER ") Energy(?! regen| degen)");
        static const auto energy_stolen = Any("\\bsteals? (?:up to )?(" NUMBER ") Energy");
        static const auto energy_loss = Any("(" NUMBER ") Energy loss");
        static const auto energy_drained = Any("\\b(?:loses?|drains?) (" NUMBER ") Energy");
        if (std::regex_search(s, m, energy_gained)) {
            add(Kind::EnergyGain, m.str(1));
        }
        else if (std::regex_search(s, m, energy_stolen)) {
            add(Kind::EnergySteal, m.str(1));
        }
        else if (std::regex_search(s, m, energy_loss) || std::regex_search(s, m, energy_drained)) {
            add(Kind::EnergyLoss, m.str(1));
        }

        static const auto damage = Any("(\\+)?(" NUMBER ")(%)?( (?:more|less|additional))?(?: (fire|cold|lightning|earth|holy|shadow|chaos|slashing|piercing|blunt|dark|physical))?(?: weapon| attack)? damage( each second)?");
        // damage you or yours take, or that something is measured by or kept off, is not damage the skill deals
        static const auto taken = Any("\\b(?:you|ally|allies|party|members|spirit)(?: also| all| only)? takes?\\b[^,.]*$");
        static const auto spared = Any("\\b(reduce[sd]?|reducing|prevents?|absorbs?|blocks?|ignores?)(?: (?:the|next|up to|all|an?))*\\s*$|\\b(by|maximum|than|below|above)\\s+(?:up to )?$");
        static const auto against = Any("^ (?:to|against|vs\\.?) (?!\\d|target\\b|all\\b|each\\b|adjacent\\b|nearby\\b|foes\\b|one\\b|up to\\b|that\\b|the target\\b)([^.,()]*?(?:foes?|targets?|creatures?|enemies|spirits|summons))");
        static const auto lasting = Any("^[^()]*\\((" NUMBER ") seconds\\)");
        for (std::sregex_iterator found(s.begin(), s.end(), damage), end; found != end; ++found) {
            const auto& match = *found;
            const auto before = s.substr(0, static_cast<size_t>(match.position(0)));
            const auto after = s.substr(static_cast<size_t>(match.position(0) + match.length(0)));
            const auto compared = match[4].matched ? match.str(4) : std::string();
            // "-41 attack damage" is damage taken away
            const bool lowered = before.ends_with("-") || before.ends_with("\xE2\x88\x92");
            if (lowered || Has(before, taken) || Has(before, spared) || compared.find("less") != std::string::npos || match[3].matched) {
                continue;
            }
            auto own = WithOdds(note, before);
            std::smatch whom;
            static const auto against_such = Any("^ (?:to|against) ((?:foes|targets|creatures) (?:that (?:are|have)|who |with |suffering )[^.,()]*)");
            if (std::regex_search(after, whom, against) || std::regex_search(after, whom, against_such)) {
                Join(own, "to " + whom.str(1));
            }
            auto type = match[5].matched ? match.str(5) : std::string();
            std::ranges::transform(type, type.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool bonus = match[1].matched || !compared.empty();
            const bool each = match[6].matched;
            facts.push_back({bonus ? Kind::BonusDamage : Kind::Damage, match.str(2), type, own, false, each});
            std::smatch held;
            if (each && std::regex_search(after, held, lasting)) {
                add(Kind::Duration, held.str(1));
            }
        }

        static const auto penetration = Any("(" NUMBER ")% armor penetration");
        if (std::regex_search(s, m, penetration)) {
            add(Kind::ArmorPenetration, m.str(1) + "%");
        }
        static const auto knocks = Any("\\b(?:caus(?:es?|ing)(?: an?)? knock[ -]?down|knocks?(?: [^.]{0,30}?)? down\\b)");
        static const auto only_said = Any("knock(?:ed)?[ -]?down (?:foes?|targets?)|cannot be knocked|knocked[ -]down");
        if (std::regex_search(s, m, knocks) && !Has(s, only_said)) {
            static const auto down_for = Any("^[^.()]{0,30}?(?:\\((" NUMBER ") seconds?\\)|for (" NUMBER ") seconds?)");
            const auto rest = m.suffix().str();
            std::smatch held;
            const bool timed = std::regex_search(rest, held, down_for) && rest.find(" every ") == std::string::npos;
            facts.push_back({Kind::Knockdown, timed ? (held[1].matched ? held.str(1) : held.str(2)) : std::string(), {}, WithOdds(note, m.prefix().str())});
        }
        // moving faster or slower; "what" holds how long, where the sentence says
        static const auto moving = Any("\\bmoves?\\b[^.%;]{0,40}?(" NUMBER ")% (faster|slower)");
        static const auto movement = Any("(" NUMBER ")% (faster|slower) movement");
        static const auto slows = Any("\\bslows? movement by (" NUMBER ")%");
        static const auto speeds = Any("(?:movement speed is increased by |\\+)(" NUMBER ")%(?: movement speed)");
        static const auto increased = Any("movement speed is increased by (" NUMBER ")%");
        static const auto timed_speed = Any("\\((" NUMBER ") seconds?\\)|\\bfor (" NUMBER ") seconds?");
        std::string percent, direction;
        if (std::regex_search(s, m, moving) || std::regex_search(s, m, movement)) {
            percent = m.str(1);
            direction = m.str(2);
        }
        else if (std::regex_search(s, m, slows)) {
            percent = m.str(1);
            direction = "slower";
        }
        else if (std::regex_search(s, m, increased) || std::regex_search(s, m, speeds)) {
            percent = m.str(1);
            direction = "faster";
        }
        static const auto not_you = Any("\\b(arrows|snowballs?|projectiles)(?: also)?\\s*$");
        if (!percent.empty() && !Has(m.prefix().str(), not_you)) {
            // "you move faster and gain Energy whenever ...": the whenever is the Energy's, the speed holds regardless
            static const auto event = Any("^(?:whenever|each time|when|while|for each)\\b");
            auto own = note;
            if (!tail.empty() && Has(tail, event) && m.suffix().str().find(" and ") != std::string::npos) {
                const auto at = own.rfind(tail);
                if (at != std::string::npos) {
                    own = own.substr(0, at >= 2 ? at - 2 : 0);
                }
            }
            std::smatch held;
            const auto length = std::regex_search(s, held, timed_speed) ? (held[1].matched ? held.str(1) : held.str(2)) : std::string();
            const bool slower = std::tolower(static_cast<unsigned char>(direction[0])) == 's';
            // "slower and takes damage while moving": the while is the damage's
            facts.push_back({slower ? Kind::Slow : Kind::Speed, percent, length, own == "while moving" ? std::string() : own});
        }
        static const auto interrupts = Any("\\binterrupts\\b|^(?:Also )?Interrupt\\b");
        if (Has(s, interrupts)) {
            add(Kind::Interrupt, {});
        }
    }
}

std::vector<SkillFacts::Fact> SkillFacts::From(const std::string& concise, const bool condition_lasts)
{
    static const auto kind_prefix = Cased("^[A-Z][A-Za-z\\- ]*?(?:Spell|Skill|Attack|Signet|Stance|Shout|Glyph|Trap|Ritual|Preparation|Form|Chant|Echo|Refrain)\\.\\s*");
    static const auto closing_inside = Any("\\(([^()]*(?:seconds?|minutes?)[^()]*)\\.\\)");
    static const auto for_each_inside = Any("\\((\\d[\\d.]*) seconds (for [^()]*)\\)");
    auto body = std::regex_replace(concise, kind_prefix, "", std::regex_constants::format_first_only);
    static const auto spaced = Any("\\(\\s+");
    static const auto unstopped = Any("^(\\((?:" NUMBER ") (?:seconds?|minutes?)\\))\\s+(?=[A-Z+])");
    body = std::regex_replace(body, spaced, "(");
    body = std::regex_replace(body, closing_inside, "($1).");
    body = std::regex_replace(body, unstopped, "$1. ");
    body = std::regex_replace(body, for_each_inside, "($1 seconds) $2");

    static const auto alone = Any("^\\((" NUMBER ") (seconds?|minutes?)\\)$");
    static const auto growing = Any("^\\((" NUMBER ") seconds? plus (.+)\\)$");
    static const auto nothing_unless = Any("^No effect ((?:if|unless) .*)$");
    static const auto labelled = Any("^([A-Z][A-Za-z\\- ]{0,24}?(?:effect|cost)|Renewal):\\s*(.*)$");
    static const auto bare_if = Any("^(if [^,]*?)\\s+((?:deals|causes|inflicts|steals|heals)\\b.*)$");
    static const auto leading = Cased("^(?:Also )?((?:If|When|Whenever|While|Each time|Every time)\\b[^,]*),\\s*(.*)$");
    static const auto trailing_clause = Any("^(.*?)[\\s,]*\\b((?:if|unless|when|whenever|while|each time|for each|for every|to the target of your next|with (?:your|their|its)|on your next)\\b.*)$");
    static const auto next_ones = Any("^(Your next [^,.]*?(?:attacks?|skills?|spells?))\\b");
    static const auto seconds_in_note = Any("\\s*\\((" NUMBER ") seconds?\\)");

    std::vector<Fact> facts;
    std::string header, header_note, unless;
    for (auto s : Sentences(body)) {
        s = Trim(s);
        if (!s.empty() && s.back() == '.') {
            s.pop_back();
        }
        if (s.empty()) {
            continue;
        }
        std::smatch m;
        if (std::regex_search(s, m, alone)) {
            header = m.str(1) + (std::tolower(static_cast<unsigned char>(m.str(2)[0])) == 'm' ? " min" : "");
            continue;
        }
        if (std::regex_search(s, m, nothing_unless)) {
            unless = m.str(1);
            if (std::tolower(static_cast<unsigned char>(unless[0])) == 'i') {
                unless = "no effect " + unless;
            }
            continue;
        }
        if (std::regex_search(s, m, growing)) {
            header = m.str(1);
            header_note = "plus " + m.str(2);
            continue;
        }
        std::string note, tail;
        if (std::regex_search(s, m, labelled)) {
            auto label = m.str(1);
            std::ranges::transform(label, label.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            note = label;
            s = m.str(2);
        }
        if (std::regex_search(s, m, leading) || std::regex_search(s, m, bare_if)) {
            const auto when = Lower(m.str(1));
            const auto rest = m.str(2);
            Join(note, when);
            s = rest;
        }
        else if (std::regex_search(s, m, trailing_clause)) {
            const auto rest = m.str(1);
            tail = m.str(2);
            Join(note, tail);
            s = rest;
        }
        if (std::regex_search(s, m, next_ones)) {
            Join(note, Lower(m.str(1)));
        }
        // a condition's length can stand behind what it depends on
        std::string later;
        std::smatch in_note;
        if (std::regex_search(note, in_note, seconds_in_note)) {
            later = in_note.str(1);
            note = Trim(in_note.prefix().str() + in_note.suffix().str());
        }
        Read(s, note, tail, later, !header.empty(), facts);
    }

    if (!header.empty()) {
        bool given = false;
        if (condition_lasts) {
            for (auto& fact : facts) {
                if (fact.kind == Kind::Condition && fact.value.empty()) {
                    fact.value = header;
                    given = true;
                }
            }
        }
        if (!given) {
            facts.insert(facts.begin(), {Kind::Duration, header, {}, header_note});
        }
    }
    static const auto reach = Any("\\b(adjacent|nearby|near|in the area|in earshot)\\b");
    static const auto provisos = Any("\\bno effect\\b[^.]*|\\b(?:if|unless)\\b[^,.]*");
    const auto plain = std::regex_replace(concise, provisos, "");
    std::smatch range;
    if (!facts.empty() && std::regex_search(plain, range, reach)) {
        auto word = range.str(1);
        std::ranges::transform(word, word.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        facts.push_back({Kind::Radius, word == "in the area" ? "the area" : word == "in earshot" ? "earshot" : word == "near" ? "nearby" : word, {}, {}});
    }
    if (!unless.empty()) {
        for (auto& fact : facts) {
            Join(fact.note, unless);
        }
    }
    std::vector<Fact> once;
    for (auto& fact : facts) {
        const bool said = std::ranges::any_of(once, [&fact](const Fact& other) {
            return other.kind == fact.kind && other.value == fact.value && other.what == fact.what && other.note == fact.note && other.self == fact.self;
        });
        if (!said) {
            once.push_back(std::move(fact));
        }
    }
    return once;
}

const char* SkillFacts::ConditionEffect(const std::string& name)
{
    if (name == "Bleeding") return "-3 Health degeneration";
    if (name == "Blind") return "attacks miss 90% of the time";
    if (name == "Burning") return "-7 Health degeneration";
    if (name == "Cracked Armor") return "-20 armor";
    if (name == "Crippled") return "moves 50% slower";
    if (name == "Dazed") return "spells cast at half speed and break easily";
    if (name == "Deep Wound") return "-20% maximum Health and healing";
    if (name == "Disease") return "-4 Health degeneration, spreads";
    if (name == "Poison") return "-4 Health degeneration";
    if (name == "Weakness") return "-66% attack damage, -1 attributes";
    return "";
}

std::string SkillFacts::Line(const Fact& fact)
{
    const auto& v = fact.value;
    const auto type = fact.what.empty() ? std::string() : " " + fact.what; // damage only
    switch (fact.kind) {
        case Kind::Duration: return "Duration: " + v + (v.ends_with("min") ? "" : "s");
        case Kind::Condition:
            return std::format("{}{}{}: {}", fact.self ? "Self-" : "", fact.what, v.empty() ? std::string() : " (" + v + "s)", ConditionEffect(fact.what));
        case Kind::Damage: return std::format("Damage{}: {}{}", fact.each_second ? " each second" : "", v, type);
        case Kind::BonusDamage: return std::format("Bonus damage{}: +{}{}", fact.each_second ? " each second" : "", v, type);
        case Kind::Healing: return "Healing: " + v;
        case Kind::LifeSteal: return "Life steal: " + v;
        case Kind::Regeneration: return "Health regeneration: +" + v;
        case Kind::Degeneration: return "Health degeneration: -" + v;
        case Kind::EnergyGain: return "Energy gained: " + v;
        case Kind::EnergySteal: return "Energy stolen: " + v;
        case Kind::EnergyLoss: return "Energy lost: " + v;
        case Kind::EnergyRegeneration: return "Energy regeneration: +" + v;
        case Kind::EnergyDegeneration: return "Energy degeneration: -" + v;
        case Kind::ArmorPenetration: return "Armor penetration: " + v;
        case Kind::Knockdown: return v.empty() ? std::string("Knocks down") : std::format("Knocks down ({}s)", v);
        case Kind::Speed: return std::format("Movement speed: +{}%{}", v, fact.what.empty() ? std::string() : " (" + fact.what + "s)");
        case Kind::Slow: return std::format("Movement speed: -{}%{}", v, fact.what.empty() ? std::string() : " (" + fact.what + "s)");
        case Kind::Interrupt: return "Interrupts";
        case Kind::SpiritLevel: return "Spirit level: " + v;
        case Kind::Lifespan: return std::format("Lifespan: {}s", v); // spirits and summoned creatures
        case Kind::Radius: return "Radius: " + v;
    }
    return {};
}
