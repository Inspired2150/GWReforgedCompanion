#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../core/GwTooltip.h"

#include <cwctype>

#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/GameEntities/Player.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Packets/StoC.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/Timer.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "DamageMeter.h"
#include "Minimap.h"
#include "../ui/HudLayout.h"

namespace {
    DamageMeter::Options options;

    namespace ValueID = GW::Packet::StoC::GenericValueID;

    enum Mode { Damage, Healing, Taken, HealingTaken, EnemyTaken, Deaths, ModeCount };
    constexpr int STORED_MODES = 3;

    constexpr const char* mode_names[ModeCount] = {"Damage done", "Healing done", "Damage taken", "Healing taken", "Enemy damage taken", "Deaths"};
    constexpr uint32_t NO_SKILL = 0;
    constexpr uint32_t PET_ATTACK = 0xFFFFFFFF;
    constexpr uint32_t UNMATCHED = 0xFFFFFFFE;
    constexpr uint32_t MINION_ATTACK = 0xFFFFFFFD;
    constexpr uint32_t NO_ANIMATION = 2077;
    constexpr uint32_t AVATAR_OF_DWAYNA = static_cast<uint32_t>(GW::Constants::SkillID::Avatar_of_Dwayna);
    constexpr clock_t PET_SKILL_MS = 5000;
    constexpr clock_t SUMMON_ATTACK_MS = 5000;
    constexpr clock_t COMBAT_GAP_MS = 5000;
    constexpr clock_t CUE_WINDOW_MS = 80;
    constexpr clock_t CUE_KEEP_MS = 1000;
    constexpr clock_t HIT_SETTLE_MS = 100;
    constexpr clock_t HIT_MAX_WAIT_MS = 400;
    constexpr clock_t ATTACK_SKILL_MS = 3000;
    constexpr clock_t CHAT_INTERVAL_MS = 600;
    constexpr size_t RECAP_ENTRIES = 15;
    constexpr size_t FIGHT_HISTORY = 15;
    constexpr size_t TOOLTIP_ROWS = 5;
    constexpr size_t REPORT_ROWS = 5;
    constexpr ImU32 ENEMY_COLOR = IM_COL32(150, 50, 50, 255);

    struct HitStats {
        uint64_t total = 0;
        uint32_t hits = 0;
        uint32_t min = 0;
        uint32_t max = 0;
        uint32_t weapon_hits = 0;
        uint32_t crits = 0;
        uint64_t crit_total = 0;
        uint32_t crit_max = 0;
        uint64_t armor_ignoring_total = 0;
        uint32_t inferred = 0;

        void Add(const uint32_t amount, const uint32_t type, const bool is_inferred)
        {
            inferred += is_inferred;
            total += amount;
            min = hits == 0 ? amount : std::min(min, amount);
            max = std::max(max, amount);
            hits++;
            if (type == ValueID::armorignoring) {
                armor_ignoring_total += amount;
                return;
            }
            weapon_hits++;
            if (type == ValueID::critical) {
                crits++;
                crit_total += amount;
                crit_max = std::max(crit_max, amount);
            }
        }

        [[nodiscard]] float Average() const { return hits == 0 ? 0.f : static_cast<float>(total) / static_cast<float>(hits); }
        [[nodiscard]] float CritChance() const { return weapon_hits == 0 ? 0.f : 100.f * static_cast<float>(crits) / static_cast<float>(weapon_hits); }
    };

    struct Category {
        HitStats overall;
        std::map<uint32_t, HitStats> by_skill;
        std::map<std::wstring, HitStats> by_other;
    };

    struct RecapEntry {
        clock_t time = 0;
        uint32_t amount = 0;
        uint32_t skill_id = NO_SKILL;
        std::wstring source;
        bool is_heal = false;
        bool inferred = false;
    };

    struct Death {
        clock_t combat_time = 0;
        clock_t time = 0;
        std::vector<RecapEntry> recap;
    };

    struct CastStats {
        uint32_t casts = 0;
        uint32_t interrupted = 0;
    };

    struct Player {
        std::array<Category, STORED_MODES> categories;
        std::map<uint32_t, CastStats> casts;
        std::vector<Death> deaths;
        uint32_t interrupted = 0;
        uint32_t knockdowns = 0;
        clock_t active_ms = 0;
        clock_t last_active = 0;
    };

    struct Segment {
        uint32_t id = 0;
        std::map<std::wstring, Player> players;
        clock_t finished_ms = 0;
        clock_t start = 0;
        clock_t last = 0;

        [[nodiscard]] clock_t Duration() const { return finished_ms + (start == 0 ? 0 : last - start); }

        void Extend(const clock_t time)
        {
            if (start == 0) {
                start = time;
            }
            else if (time - last > COMBAT_GAP_MS) {
                finished_ms += last - start;
                start = time;
            }
            last = std::max(last, time);
        }
    };

    struct Hit {
        Mode mode = Damage;
        uint32_t cause_id = 0;
        uint32_t target_id = 0;
        uint32_t amount = 0;
        uint32_t type = 0;
        uint32_t skill_id = NO_SKILL;
        clock_t time = 0;
        std::wstring player;
        std::wstring other;
        uint32_t source_id = 0;
        uint32_t cue_mark = 0;
        bool is_heal = false;
        const char* via = "none";
    };

    enum class CueType : uint8_t { SkillDamage, Effect, Finished, AttackFinished };

    struct Cue {
        uint32_t sequence = 0;
        clock_t time = 0;
        CueType type = CueType::Effect;
        uint32_t source = 0;
        uint32_t other = 0;
        uint32_t value = 0;
    };

    struct Caster {
        std::set<uint32_t> skills;
        uint32_t last_cast = NO_SKILL;
        uint32_t attack_skill = NO_SKILL;
        clock_t attack_armed = 0;
        clock_t attack_consumed = 0;
        uint32_t attack_target = 0;
        clock_t attack_started = 0;
        uint32_t pet_skill = NO_SKILL;
        clock_t pet_skill_armed = 0;
    };

    Segment overall;
    std::deque<Segment> fights;
    uint32_t next_fight_id = 1;
    std::map<std::wstring, std::pair<GW::Constants::Profession, GW::Constants::Profession>> professions;
    std::map<std::wstring, std::deque<RecapEntry>> recaps;
    std::deque<std::wstring> chat_queue;
    clock_t last_chat = 0;
    std::set<uint32_t> dead_agents;
    std::map<std::wstring, std::unique_ptr<EncString>> agent_names;
    std::map<uint32_t, std::unique_ptr<EncString>> skill_names;
    std::deque<Cue> cues;
    std::vector<Hit> pending_hits;
    uint32_t cue_sequence = 0;
    std::unordered_map<uint32_t, Caster> casters;

    bool in_explorable = false;

    GW::HookEntry hook_entry;
    GW::HookEntry chat_entry;

    template <typename Action>
    void ForActiveSegments(const clock_t time, Action&& action)
    {
        action(overall);
        if (!fights.empty() && time - fights.back().last <= COMBAT_GAP_MS) {
            action(fights.back());
        }
    }

    EncString* AgentNameString(const std::wstring& encoded)
    {
        auto& name = agent_names[encoded];
        if (!name) {
            name = std::make_unique<EncString>(encoded.c_str());
        }
        return name.get();
    }

    const char* AgentName(const std::wstring& encoded)
    {
        return encoded.empty() ? "Unknown" : AgentNameString(encoded)->string().c_str();
    }

    const char* SkillName(const uint32_t skill_id)
    {
        if (skill_id == NO_SKILL) {
            return "Auto attack";
        }
        if (skill_id == UNMATCHED) {
            return "Unmatched (hex, spirit, effect)";
        }
        if (skill_id == PET_ATTACK) {
            return "Pet attack";
        }
        if (skill_id == MINION_ATTACK) {
            return "Spirit / minion attack";
        }
        auto& name = skill_names[skill_id];
        if (!name) {
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(skill_id));
            if (!skill) {
                return "Unknown skill";
            }
            name = std::make_unique<EncString>(static_cast<uint32_t>(skill->name));
        }
        return name->string().c_str();
    }

    std::wstring EncodedAgentName(const uint32_t agent_id)
    {
        const auto name = GW::Agents::GetAgentEncName(agent_id);
        return name ? name : L"";
    }

    std::wstring PartyMemberKey(const uint32_t agent_id)
    {
        const auto party = GW::PartyMgr::GetPartyInfo();
        if (!party || agent_id == 0) {
            return L"";
        }
        for (const auto& member : party->players) {
            const auto player = GW::PlayerMgr::GetPlayerByID(member.login_number);
            if (player && player->agent_id == agent_id) {
                return player->name_enc ? player->name_enc : L"";
            }
        }
        for (const auto& hero : party->heroes) {
            if (hero.agent_id == agent_id) {
                return EncodedAgentName(agent_id);
            }
        }
        for (const auto& henchman : party->henchmen) {
            if (henchman.agent_id == agent_id) {
                return EncodedAgentName(agent_id);
            }
        }
        return L"";
    }

    uint32_t PetOwner(const uint32_t agent_id)
    {
        const auto world = GW::GetWorldContext();
        if (!world) {
            return 0;
        }
        for (const auto& pet : world->pets) {
            if (pet.agent_id == agent_id) {
                return pet.owner_agent_id;
            }
        }
        return 0;
    }

    void RememberProfessions(const std::wstring& key, const uint32_t agent_id)
    {
        const auto agent = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(agent_id));
        if (agent && agent->GetIsLivingType()) {
            professions[key] = {static_cast<GW::Constants::Profession>(agent->primary), static_cast<GW::Constants::Profession>(agent->secondary)};
        }
    }

    void AddCue(const CueType type, const uint32_t source, const uint32_t other, const uint32_t value)
    {
        const auto now = TIMER_INIT();
        while (!cues.empty() && now - cues.front().time > CUE_KEEP_MS) {
            cues.pop_front();
        }
        cues.push_back({cue_sequence++, now, type, source, other, value});
    }

    bool HasAnimation(const uint32_t skill_id, const uint32_t animation_id, const bool include_caster_animations)
    {
        const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(skill_id));
        if (skill_id == NO_SKILL || !skill || animation_id == 0 || animation_id == NO_ANIMATION) {
            return false;
        }
        if (include_caster_animations && (animation_id == skill->caster_overhead_animation_id || animation_id == skill->caster_body_animation_id)) {
            return true;
        }
        return animation_id == skill->target_body_animation_id || animation_id == skill->target_overhead_animation_id
               || animation_id == skill->projectile_animation_1_id || animation_id == skill->projectile_animation_2_id;
    }

    std::vector<const Cue*> CuesAround(const Hit& hit)
    {
        std::vector<const Cue*> before;
        std::vector<const Cue*> after;
        for (const auto& cue : cues) {
            if (std::abs(cue.time - hit.time) <= CUE_WINDOW_MS) {
                (cue.sequence < hit.cue_mark ? before : after).push_back(&cue);
            }
        }
        std::ranges::reverse(before);
        before.insert(before.end(), after.begin(), after.end());
        return before;
    }

    std::pair<uint32_t, const char*> ResolveSkill(const Hit& hit)
    {
        const auto nearby = CuesAround(hit);
        for (const auto cue : nearby) {
            if (cue->type == CueType::SkillDamage && cue->other == hit.target_id) {
                return {cue->value, "skill_damage"};
            }
        }
        const bool weapon = hit.type != ValueID::armorignoring;
        const std::pair<uint32_t, const char*> fallback = {weapon ? NO_SKILL : UNMATCHED, "none"};
        auto& caster = casters[hit.source_id];
        const auto take_pet_skill = [&caster, &hit](const uint32_t otherwise) {
            const bool armed = caster.pet_skill != NO_SKILL && hit.time >= caster.pet_skill_armed && hit.time - caster.pet_skill_armed <= PET_SKILL_MS;
            const auto skill_id = armed ? caster.pet_skill : otherwise;
            caster.pet_skill = NO_SKILL;
            return skill_id;
        };
        if (hit.is_heal && caster.skills.contains(AVATAR_OF_DWAYNA)) {
            for (const auto cue : nearby) {
                if (cue->type != CueType::Effect || cue->other != hit.target_id) {
                    continue;
                }
                for (const auto skill_id : caster.skills) {
                    if (HasAnimation(skill_id, cue->value, false)) {
                        return {skill_id, "effect"};
                    }
                }
            }
            return {AVATAR_OF_DWAYNA, "dwayna"};
        }
        for (const bool from_cause : {true, false}) {
            for (const auto cue : nearby) {
                if (cue->type != CueType::Effect) {
                    continue;
                }
                const bool from_pet = PetOwner(cue->source) == hit.source_id;
                const bool related = from_cause ? cue->source == hit.source_id || from_pet : cue->source == hit.target_id || cue->other == hit.target_id;
                if (!related || (weapon && !from_pet && cue->other != hit.target_id)) {
                    continue;
                }
                const auto via = [from_cause, cue](const uint32_t skill_id) {
                    return from_cause && HasAnimation(skill_id, cue->value, false) ? "effect" : "effect_weak";
                };
                if (HasAnimation(caster.last_cast, cue->value, !weapon)) {
                    return {caster.last_cast, via(caster.last_cast)};
                }
                for (const auto skill_id : caster.skills) {
                    if (HasAnimation(skill_id, cue->value, !weapon)) {
                        if (skill_id == caster.pet_skill) {
                            caster.pet_skill = NO_SKILL;
                        }
                        return {skill_id, via(skill_id)};
                    }
                }
            }
        }
        const bool own_attack_finished = std::ranges::any_of(nearby, [&hit](const Cue* cue) {
            return cue->type == CueType::AttackFinished && cue->source == hit.source_id;
        });
        if (weapon && !own_attack_finished) {
            for (const auto cue : nearby) {
                if (cue->type != CueType::AttackFinished) {
                    continue;
                }
                const auto attacked = casters.find(cue->source);
                const auto attack_target = attacked == casters.end() ? 0 : attacked->second.attack_target;
                if (PetOwner(cue->source) == hit.source_id && (attack_target == 0 || attack_target == hit.target_id)) {
                    return {take_pet_skill(PET_ATTACK), "pet_swing"};
                }
            }
        }
        if (weapon && !own_attack_finished && caster.attack_target != hit.target_id) {
            for (const auto& [agent_id, summon] : casters) {
                if (agent_id == hit.source_id || summon.attack_target != hit.target_id || hit.time - summon.attack_started > SUMMON_ATTACK_MS || PetOwner(agent_id) != 0) {
                    continue;
                }
                const auto agent = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(agent_id));
                const bool summoned = agent && agent->GetIsLivingType()
                                      && (agent->allegiance == GW::Constants::Allegiance::Spirit_Pet || agent->allegiance == GW::Constants::Allegiance::Minion);
                if (summoned) {
                    return {MINION_ATTACK, "summon"};
                }
            }
        }
        if (weapon && caster.attack_skill != NO_SKILL && hit.time >= caster.attack_armed && hit.time - caster.attack_armed <= ATTACK_SKILL_MS
            && (caster.attack_consumed == 0 || hit.time - caster.attack_consumed <= CUE_WINDOW_MS)) {
            caster.attack_consumed = hit.time;
            return {caster.attack_skill, "attack"};
        }
        for (const auto cue : nearby) {
            if (cue->type == CueType::Finished && cue->source == hit.source_id && caster.last_cast != NO_SKILL) {
                return {caster.last_cast, "finished"};
            }
        }
        return fallback;
    }

    void Record(const Hit& hit)
    {
        if (hit.mode != Healing) {
            if (fights.empty() || hit.time - fights.back().last > COMBAT_GAP_MS) {
                fights.emplace_back().id = next_fight_id++;
                if (fights.size() > FIGHT_HISTORY) {
                    fights.pop_front();
                }
            }
            overall.Extend(hit.time);
            fights.back().Extend(hit.time);
        }

        const std::string_view via = hit.via;
        const bool inferred = via != "skill_damage" && via != "effect" && via != "pet" && via != "none";

        ForActiveSegments(hit.time, [&hit, inferred](Segment& segment) {
            auto& player = segment.players[hit.player];
            auto& category = player.categories[hit.mode];
            category.overall.Add(hit.amount, hit.type, inferred);
            category.by_skill[hit.skill_id].Add(hit.amount, hit.type, inferred);
            category.by_other[hit.other].Add(hit.amount, hit.type, inferred);
            if (hit.mode == Taken) {
                return;
            }
            if (player.last_active != 0 && hit.time - player.last_active < COMBAT_GAP_MS) {
                player.active_ms += hit.time - player.last_active;
            }
            player.last_active = hit.time;
        });

        const bool is_heal = hit.mode == Healing;
        if (hit.mode == Taken || (is_heal && recaps.contains(hit.other))) {
            auto& recap = recaps[is_heal ? hit.other : hit.player];
            recap.push_back({hit.time, hit.amount, hit.skill_id, is_heal ? hit.player : hit.other, is_heal, inferred});
            if (recap.size() > RECAP_ENTRIES) {
                recap.pop_front();
            }
        }
    }

    void FlushHits()
    {
        for (auto& hit : pending_hits) {
            if (hit.skill_id != PET_ATTACK) {
                std::tie(hit.skill_id, hit.via) = ResolveSkill(hit);
            }
        }
        for (auto& hit : pending_hits) {
            if (hit.skill_id != UNMATCHED) {
                continue;
            }
            const auto sibling = std::ranges::find_if(pending_hits, [&hit](const Hit& other) {
                return other.source_id == hit.source_id && other.type == hit.type && other.is_heal == hit.is_heal
                       && other.skill_id != UNMATCHED && other.skill_id != PET_ATTACK && std::abs(other.time - hit.time) <= CUE_WINDOW_MS;
            });
            if (sibling != pending_hits.end()) {
                hit.skill_id = sibling->skill_id;
                hit.via = "sibling";
            }
        }
        for (const auto& hit : pending_hits) {
            Record(hit);
        }
        pending_hits.clear();
    }

    void OnGenericModifier(GW::HookStatus*, const GW::Packet::StoC::GenericModifier* packet)
    {
        if (packet->type != ValueID::damage && packet->type != ValueID::critical && packet->type != ValueID::armorignoring) {
            return;
        }
        if (packet->value == 0.f) {
            return;
        }
        const bool is_heal = packet->value > 0;
        const auto target = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(packet->target_id));
        if (!(target && target->GetIsLivingType())) {
            return;
        }

        const auto cause_key = PartyMemberKey(packet->cause_id);
        const auto target_key = PartyMemberKey(packet->target_id);
        const bool target_is_friendly = target->allegiance == GW::Constants::Allegiance::Ally_NonAttackable
                                        || target->allegiance == GW::Constants::Allegiance::Spirit_Pet
                                        || target->allegiance == GW::Constants::Allegiance::Minion;

        Hit hit;
        hit.cause_id = packet->cause_id;
        hit.target_id = packet->target_id;
        hit.type = packet->type;
        hit.time = TIMER_INIT();
        hit.source_id = packet->cause_id;
        hit.cue_mark = cue_sequence;
        hit.is_heal = is_heal;

        if (is_heal) {
            if (cause_key.empty() || !target_is_friendly) {
                return;
            }
            hit.mode = Healing;
            hit.player = cause_key;
            hit.other = target_key.empty() ? EncodedAgentName(packet->target_id) : target_key;
        }
        else if (!target_key.empty()) {
            hit.mode = Taken;
            hit.player = target_key;
            hit.other = cause_key.empty() ? EncodedAgentName(packet->cause_id) : cause_key;
        }
        else {
            if (target_is_friendly || target->login_number != 0) {
                return;
            }
            hit.mode = Damage;
            hit.player = cause_key;
            hit.other = EncodedAgentName(packet->target_id);
            if (hit.player.empty()) {
                const auto owner_id = PetOwner(packet->cause_id);
                hit.player = PartyMemberKey(owner_id);
                if (hit.player.empty()) {
                    return;
                }
                hit.cause_id = owner_id;
                hit.skill_id = PET_ATTACK;
                hit.via = "pet";
            }
        }

        const auto available = is_heal ? 1.0f - target->hp : target->hp;
        const auto max_hp = GameData::MaxHp(target);
        const auto estimated_max_hp = max_hp ? max_hp : target->level * 20u + 100u;
        hit.amount = static_cast<uint32_t>(std::lround(std::min(available, std::fabs(packet->value)) * static_cast<float>(estimated_max_hp)));
        if (hit.amount == 0) {
            return;
        }

        RememberProfessions(hit.player, hit.mode == Taken ? hit.target_id : hit.cause_id);
        if (hit.mode == Taken) {
            recaps.try_emplace(hit.player);
        }

        pending_hits.push_back(std::move(hit));
    }

    void OnSkillActivated(const uint32_t value_id, const uint32_t caster_id, const uint32_t skill_id)
    {
        if (value_id != ValueID::skill_activated && value_id != ValueID::attack_skill_activated && value_id != ValueID::instant_skill_activated) {
            return;
        }
        if (skill_id == NO_SKILL) {
            return;
        }
        auto& caster = casters[caster_id];
        caster.skills.insert(skill_id);
        if (value_id != ValueID::instant_skill_activated) {
            caster.last_cast = skill_id;
        }
        const auto skill_data = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(skill_id));
        if (skill_data && skill_data->type == GW::Constants::SkillType::PetAttack) {
            caster.pet_skill = skill_id;
            caster.pet_skill_armed = TIMER_INIT();
        }
        if (value_id == ValueID::attack_skill_activated) {
            caster.attack_skill = skill_id;
            caster.attack_armed = TIMER_INIT();
            caster.attack_consumed = 0;
        }

        const auto key = PartyMemberKey(caster_id);
        if (key.empty()) {
            return;
        }
        RememberProfessions(key, caster_id);
        ForActiveSegments(TIMER_INIT(), [&key, skill_id](Segment& segment) {
            segment.players[key].casts[skill_id].casts++;
        });
    }

    void OnGenericValueTarget(GW::HookStatus*, const GW::Packet::StoC::GenericValueTarget* packet)
    {
        if (packet->Value_id == ValueID::effect_on_target) {
            AddCue(CueType::Effect, packet->caster, packet->target, packet->value);
            return;
        }
        if (packet->Value_id == ValueID::attack_started) {
            auto& attacker = casters[packet->target];
            attacker.attack_target = packet->caster;
            attacker.attack_started = TIMER_INIT();
            return;
        }
        const auto caster_id = packet->Value_id == ValueID::instant_skill_activated ? packet->caster : packet->target;
        OnSkillActivated(packet->Value_id, caster_id, packet->value);
    }

    void OnGenericValue(GW::HookStatus*, const GW::Packet::StoC::GenericValue* packet)
    {
        switch (packet->value_id) {
            case ValueID::skill_damage:
                AddCue(CueType::SkillDamage, 0, packet->agent_id, packet->value);
                break;
            case ValueID::effect_on_agent:
                AddCue(CueType::Effect, packet->agent_id, packet->agent_id, packet->value);
                break;
            case ValueID::melee_attack_finished:
                AddCue(CueType::AttackFinished, packet->agent_id, 0, 0);
                break;
            case ValueID::skill_finished:
                AddCue(CueType::Finished, packet->agent_id, 0, 0);
                break;
            case ValueID::attack_skill_finished:
                AddCue(CueType::AttackFinished, packet->agent_id, 0, 0);
                AddCue(CueType::Finished, packet->agent_id, 0, 0);
                break;
            case ValueID::attack_skill_stopped:
                casters[packet->agent_id].attack_skill = NO_SKILL;
                break;
            case ValueID::interrupted: {
                const auto key = PartyMemberKey(packet->agent_id);
                if (key.empty()) {
                    break;
                }
                const auto last_cast = casters[packet->agent_id].last_cast;
                ForActiveSegments(TIMER_INIT(), [&key, last_cast](Segment& segment) {
                    auto& player = segment.players[key];
                    player.interrupted++;
                    if (last_cast != NO_SKILL) {
                        player.casts[last_cast].interrupted++;
                    }
                });
                break;
            }
            default:
                OnSkillActivated(packet->value_id, packet->agent_id, packet->value);
                break;
        }
    }

    void OnGenericFloat(GW::HookStatus*, const GW::Packet::StoC::GenericFloat* packet)
    {
        if (packet->type != ValueID::knocked_down) {
            return;
        }
        const auto key = PartyMemberKey(packet->agent_id);
        if (!key.empty()) {
            ForActiveSegments(TIMER_INIT(), [&key](Segment& segment) {
                segment.players[key].knockdowns++;
            });
        }
    }

    void OnAgentState(GW::HookStatus*, const GW::Packet::StoC::AgentState* packet)
    {
        if ((packet->state & 16) == 0) {
            dead_agents.erase(packet->agent_id);
            return;
        }
        if (!dead_agents.insert(packet->agent_id).second) {
            return;
        }
        const auto key = PartyMemberKey(packet->agent_id);
        if (key.empty()) {
            return;
        }
        FlushHits();
        RememberProfessions(key, packet->agent_id);
        auto& recap = recaps[key];
        const auto now = TIMER_INIT();
        ForActiveSegments(now, [&key, &recap, now](Segment& segment) {
            segment.players[key].deaths.push_back({segment.Duration(), now, {recap.begin(), recap.end()}});
        });
        recap.clear();
    }

    void OnMapLoaded(GW::HookStatus*, const GW::Packet::StoC::MapLoaded*)
    {
        FlushHits();
        cues.clear();
        casters.clear();
        dead_agents.clear();
        switch (GW::Map::GetInstanceType()) {
            case GW::Constants::InstanceType::Outpost:
                in_explorable = false;
                break;
            case GW::Constants::InstanceType::Explorable:
                if (!in_explorable) {
                    in_explorable = true;
                    // the record is kept through the zones of a session, unless asked for otherwise
                    if (options.clear_on_new_mission) {
                        DamageMeter::Reset();
                    }
                }
                break;
            default:
                break;
        }
    }

    std::string Short(const float value)
    {
        char buffer[16];
        GameData::FormatValue(buffer, sizeof(buffer), value);
        return buffer;
    }

    std::string Clock(const clock_t ms)
    {
        return std::format("{}:{:02}", ms / 60000, ms / 1000 % 60);
    }

    float PerSecond(const uint64_t amount, const clock_t duration_ms)
    {
        return duration_ms <= 0 ? 0.f : static_cast<float>(amount) * 1000.f / static_cast<float>(duration_ms);
    }

    float Percent(const uint64_t part, const uint64_t whole)
    {
        return whole == 0 ? 0.f : 100.f * static_cast<float>(part) / static_cast<float>(whole);
    }

    std::string SkillLabel(const uint32_t skill_id, const HitStats& stats)
    {
        if (stats.inferred == 0) {
            return SkillName(skill_id);
        }
        if (stats.inferred == stats.hits) {
            return std::format("~ {}", SkillName(skill_id));
        }
        return std::format("{}  ~{}/{}", SkillName(skill_id), stats.inferred, stats.hits);
    }

    struct RowIcon {
        IDirect3DTexture9** texture = nullptr;
        const char* glyph = nullptr;
        bool sword = false;

        RowIcon(IDirect3DTexture9** _texture = nullptr)
            : texture(_texture) {}
    };

    RowIcon SkillIcon(const uint32_t skill_id)
    {
        RowIcon icon;
        switch (skill_id) {
            case NO_SKILL:
                icon.sword = true;
                break;
            case PET_ATTACK:
                icon.glyph = ICON_FA_PAW;
                break;
            case MINION_ATTACK:
                icon.glyph = ICON_FA_GHOST;
                break;
            case UNMATCHED:
                icon.glyph = ICON_FA_QUESTION;
                break;
            default:
                icon.texture = GameData::SkillIcon(static_cast<GW::Constants::SkillID>(skill_id));
                break;
        }
        return icon;
    }

    IDirect3DTexture9** ProfessionTexture(const GW::Constants::Profession profession)
    {
        return profession == GW::Constants::Profession::None ? nullptr : GameData::ProfessionIcon(profession);
    }

    ImU32 RowColor(const std::wstring& key)
    {
        const auto found = professions.find(key);
        if (found == professions.end()) {
            return ENEMY_COLOR;
        }
        return GameData::ProfessionColor(found->second.first);
    }

    void DrawIcon(ImDrawList* draw_list, const RowIcon& icon, const ImVec2& pos, const float size)
    {
        const auto at = [&pos, size](const float x, const float y) {
            return ImVec2(pos.x + size * x, pos.y + size * y);
        };
        if (icon.sword) {
            draw_list->AddLine(at(0.32f, 0.68f), at(0.9f, 0.1f), IM_COL32(220, 225, 235, 255), size * 0.16f);
            draw_list->AddLine(at(0.17f, 0.53f), at(0.47f, 0.83f), IM_COL32(220, 180, 80, 255), size * 0.12f);
            draw_list->AddLine(at(0.3f, 0.7f), at(0.1f, 0.9f), IM_COL32(150, 100, 60, 255), size * 0.14f);
        }
        else if (icon.glyph) {
            const auto text_size = ImGui::CalcTextSize(icon.glyph);
            draw_list->AddText({pos.x + (size - text_size.x) / 2.f, pos.y + (size - text_size.y) / 2.f}, IM_COL32_WHITE, icon.glyph);
        }
        else if (icon.texture && *icon.texture) {
            const auto uv1 = GwUi::UvCrop(*icon.texture, {size, size});
            draw_list->AddImage(*icon.texture, pos, at(1.f, 1.f), {0.f, 0.f}, uv1);
            draw_list->AddRect(pos, at(1.f, 1.f), IM_COL32(0, 0, 0, 210));
        }
    }

    struct Bar {
        std::string rank;
        std::string label;
        std::string value;
        std::string extra;
        float fraction = 0.f;
        ImU32 color = 0;
        std::vector<RowIcon> icons;
    };

    constexpr ImU32 TEXT_CREAM = IM_COL32(236, 227, 208, 255);
    constexpr ImU32 TEXT_MUTED = IM_COL32(176, 166, 146, 255);

    // Guild Wars 2's lettering: Trebuchet with a soft dark shadow, so the numbers read over any bar
    void ShadowText(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& at, const ImU32 color, const char* text)
    {
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        if (options.text_outline) {
            for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f), ImVec2(1.f, -1.f), ImVec2(-1.f, 1.f)}) {
                draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120), text);
            }
        }
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 130), text);
        draw_list->AddText(font, size, pos, color, text);
    }

    float TextWidth(ImFont* font, const float size, const char* text)
    {
        return font->CalcTextSizeA(size, FLT_MAX, 0.f, text).x;
    }

    // Guild Wars 2's bars are rich, not neon: the class colours are pulled a little towards grey
    ImU32 BarTint(const ImU32 color)
    {
        const auto c = ImGui::ColorConvertU32ToFloat4(color);
        const auto grey = (c.x + c.y + c.z) / 3.f;
        const auto soften = [grey](const float v) { return std::clamp((v + (grey - v) * 0.18f) * 0.92f, 0.f, 1.f); };
        return ImGui::ColorConvertFloat4ToU32({soften(c.x), soften(c.y), soften(c.z), std::clamp(options.bar_opacity, 0.f, 1.f)});
    }

    float RowHeight()
    {
        return std::round(std::max(options.bar_height, ImGui::GetTextLineHeight() * TextSizes::meterRows + 4.f));
    }

    // One bar, painted like the target frame's health bar: a dark bed, the faded track, then a grainy class-coloured
    // fill that ends like a brush stroke. Rank, class icons and name on the left, the numbers on the right.
    void DrawBar(const Bar& bar, const ImVec2& min, const float width, const bool highlighted)
    {
        static IDirect3DTexture9** fill = nullptr;
        static IDirect3DTexture9** fill_end = nullptr;
        static IDirect3DTexture9** track = nullptr;
        if (!fill) {
            fill = Textures::FromAsset("gw2/target/fill.png");
            fill_end = Textures::FromAsset("gw2/target/fill_end.png");
            track = Textures::FromAsset("gw2/target/track.png");
        }
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto height = RowHeight();
        const ImVec2 max{min.x + width, min.y + height};
        const auto size = ImGui::GetFontSize() * TextSizes::meterRows;
        const auto gap = std::floor(size * 0.6f);
        const auto tint = BarTint(bar.color);

        draw_list->AddRectFilled(min, max, IM_COL32(8, 6, 5, 165));
        const bool painted = options.bar_gradient && track && *track && fill && *fill && fill_end && *fill_end;
        if (painted) {
            draw_list->AddImage(*track, min, max);
        }
        const auto fraction = std::clamp(bar.fraction, 0.f, 1.f);
        if (painted) {
            const auto end_width = std::min(width, height * 24.f / 30.f);
            const auto reach = min.x + std::max(end_width, width * fraction);
            const auto solid_end = std::max(min.x, reach - end_width * 0.6f);
            if (solid_end > min.x) {
                draw_list->AddImage(*fill, min, {solid_end, max.y}, {0.f, 0.f}, {(solid_end - min.x) / width, 1.f}, tint);
            }
            draw_list->AddImage(*fill_end, {solid_end, min.y}, {solid_end + end_width, max.y}, {0.f, 0.f}, {1.f, 1.f}, tint);
        }
        else {
            draw_list->AddRectFilled(min, {min.x + std::max(2.f, width * fraction), max.y}, tint);
        }
        if (highlighted) {
            draw_list->AddRectFilled(min, max, IM_COL32(255, 245, 220, 26));
            draw_list->AddRect(min, max, IM_COL32(236, 227, 208, 90));
        }

        const auto text_y = min.y + std::floor((height - size) / 2.f) - 1.f;
        const auto font = Fonts::Quest();
        const auto bold = Fonts::QuestBold();

        // right side: the amount, then what goes with it. The extras give way when the name needs the room.
        const auto value_width = TextWidth(bold, size, bar.value.c_str());
        const auto extra_width = bar.extra.empty() ? 0.f : TextWidth(font, size, bar.extra.c_str());
        auto right = max.x - gap;

        // left side: rank, class icons, name
        auto left = min.x + gap;
        if (!bar.rank.empty()) {
            const auto gutter = TextWidth(font, size, "00");
            ShadowText(draw_list, font, size, {left + gutter - TextWidth(font, size, bar.rank.c_str()), text_y}, TEXT_MUTED, bar.rank.c_str());
            left += gutter + gap * 0.5f;
        }
        const auto icon_size = height - 4.f;
        for (const auto& icon : bar.icons) {
            DrawIcon(draw_list, icon, {left, min.y + 2.f}, icon_size);
            left += icon_size + 2.f;
        }
        left += gap * 0.4f;

        const auto name_width = TextWidth(font, size, bar.label.c_str());
        const bool show_extra = !bar.extra.empty() && left + name_width + gap + value_width + gap + extra_width <= right;
        const auto value_x = right - (show_extra ? extra_width + gap : 0.f) - value_width;
        if (show_extra) {
            ShadowText(draw_list, font, size, {right - extra_width, text_y}, TEXT_MUTED, bar.extra.c_str());
        }
        draw_list->PushClipRect({min.x, min.y}, {max.x, max.y}, true);
        ShadowText(draw_list, bold, size, {value_x, text_y}, TEXT_CREAM, bar.value.c_str());
        draw_list->PopClipRect();
        draw_list->PushClipRect({left, min.y}, {std::max(left, value_x - gap * 0.5f), max.y}, true);
        ShadowText(draw_list, font, size, {left, text_y}, TEXT_CREAM, bar.label.c_str());
        draw_list->PopClipRect();
    }

    struct Entry {
        std::string name;
        uint64_t amount = 0;
        ImU32 color = 0;
        RowIcon icon;
    };

    void DrawTooltipSection(const char* title, std::vector<Entry>& entries, const uint64_t total, const size_t limit)
    {
        if (entries.empty()) {
            return;
        }
        std::ranges::stable_sort(entries, std::ranges::greater{}, &Entry::amount);
        ImGui::TextDisabled("%s", title);
        const auto width = ImGui::GetFontSize() * 21.f;
        for (size_t i = 0; i < entries.size() && i < limit; i++) {
            const auto& entry = entries[i];
            Bar bar;
            bar.label = entry.name;
            bar.value = Short(static_cast<float>(entry.amount));
            bar.extra = std::format("{:.1f}%", Percent(entry.amount, total));
            bar.fraction = static_cast<float>(entry.amount) / static_cast<float>(std::max<uint64_t>(entries.front().amount, 1));
            bar.color = entry.color;
            bar.icons = {entry.icon};
            DrawBar(bar, ImGui::GetCursorScreenPos(), width, false);
            ImGui::Dummy({width, RowHeight()});
        }
    }

    std::vector<Entry> SkillEntries(const Category& category, const ImU32 color)
    {
        std::vector<Entry> entries;
        for (const auto& [skill_id, stats] : category.by_skill) {
            entries.push_back({SkillLabel(skill_id, stats), stats.total, color, SkillIcon(skill_id)});
        }
        return entries;
    }

    std::vector<Entry> OtherEntries(const Category& category)
    {
        std::vector<Entry> entries;
        for (const auto& [key, stats] : category.by_other) {
            entries.push_back({AgentName(key), stats.total, RowColor(key), nullptr});
        }
        return entries;
    }

    std::map<std::wstring, uint64_t> RowTotals(const Segment& segment, const int mode)
    {
        std::map<std::wstring, uint64_t> totals;
        for (const auto& [key, player] : segment.players) {
            if (mode < STORED_MODES) {
                totals[key] += player.categories[mode].overall.total;
            }
            else if (mode == Deaths) {
                totals[key] += player.deaths.size();
            }
            else {
                const auto& source = player.categories[mode == HealingTaken ? Healing : Damage];
                for (const auto& [other, stats] : source.by_other) {
                    totals[other] += stats.total;
                }
            }
        }
        std::erase_if(totals, [](const auto& row) { return row.second == 0; });
        return totals;
    }

    using Row = std::pair<std::wstring, uint64_t>;

    std::vector<Row> SortedRows(const Segment& segment, const int mode)
    {
        const auto totals = RowTotals(segment, mode);
        std::vector<Row> rows(totals.begin(), totals.end());
        std::ranges::stable_sort(rows, std::ranges::greater{}, &Row::second);
        return rows;
    }

    std::vector<std::pair<std::wstring, const HitStats*>> Contributors(const Segment& segment, const int mode, const std::wstring& key)
    {
        std::vector<std::pair<std::wstring, const HitStats*>> contributors;
        for (const auto& [player_key, player] : segment.players) {
            const auto& category = player.categories[mode == HealingTaken ? Healing : Damage];
            const auto found = category.by_other.find(key);
            if (found != category.by_other.end()) {
                contributors.emplace_back(player_key, &found->second);
            }
        }
        return contributors;
    }

    std::string FightName(const Segment& fight)
    {
        const auto enemies = SortedRows(fight, EnemyTaken);
        const auto enemy = enemies.empty() ? "Fight" : AgentName(enemies.front().first);
        return std::format("#{} {} ({})", fight.id, enemy, Clock(fight.Duration()));
    }

    const Segment& ViewedSegment(const int segment_mode, const uint32_t history_id)
    {
        static const Segment empty;
        if (history_id != 0) {
            const auto found = std::ranges::find(fights, history_id, &Segment::id);
            if (found != fights.end()) {
                return *found;
            }
        }
        if (segment_mode == 0) {
            return overall;
        }
        return fights.empty() ? empty : fights.back();
    }

    void DrawNameCell(const char* name, const RowIcon& icon, const float fraction, const ImU32 color)
    {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto pos = ImGui::GetCursorScreenPos();
        const auto height = ImGui::GetTextLineHeight();
        const auto width = ImGui::GetContentRegionAvail().x;
        draw_list->AddRectFilled(pos, {pos.x + width * fraction, pos.y + height}, (color & ~IM_COL32_A_MASK) | (110u << IM_COL32_A_SHIFT));
        DrawIcon(draw_list, icon, pos, height);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + height + 4.f);
        ImGui::TextUnformatted(name);
    }

    struct TableRow {
        std::string name;
        const HitStats* stats;
        RowIcon icon;
    };

    void DrawHitTable(const char* id, const char* first_column, std::vector<TableRow>& rows, const uint64_t total, const ImU32 color)
    {
        std::ranges::stable_sort(rows, std::ranges::greater{}, [](const TableRow& row) { return row.stats->total; });
        constexpr auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit;
        if (!ImGui::BeginTable(id, 8, flags)) {
            return;
        }
        ImGui::TableSetupColumn(first_column, ImGuiTableColumnFlags_WidthStretch);
        for (const auto header : {"Total", "%", "Hits", "Avg", "Min", "Max", "Crit"}) {
            ImGui::TableSetupColumn(header);
        }
        ImGui::TableHeadersRow();
        for (const auto& row : rows) {
            const auto stats = row.stats;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            DrawNameCell(row.name.c_str(), row.icon, static_cast<float>(stats->total) / static_cast<float>(std::max<uint64_t>(rows.front().stats->total, 1)), color);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(Short(static_cast<float>(stats->total)).c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", Percent(stats->total, total));
            ImGui::TableNextColumn();
            ImGui::Text("%u", stats->hits);
            ImGui::TableNextColumn();
            ImGui::Text("%.0f", stats->Average());
            ImGui::TableNextColumn();
            ImGui::Text("%u", stats->min);
            ImGui::TableNextColumn();
            ImGui::Text("%u", stats->max);
            ImGui::TableNextColumn();
            if (stats->crits) {
                ImGui::Text("%.0f%%", stats->CritChance());
            }
            else {
                ImGui::TextUnformatted("-");
            }
        }
        ImGui::EndTable();
    }

    void DrawDeaths(const Player& player)
    {
        if (player.deaths.empty()) {
            ImGui::TextUnformatted("No deaths recorded");
        }
        for (size_t i = 0; i < player.deaths.size(); i++) {
            const auto& death = player.deaths[i];
            const auto flags = i + 1 == player.deaths.size() ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
            if (!ImGui::TreeNodeEx(std::format("Death {} at {}###death{}", i + 1, Clock(death.combat_time), i).c_str(), flags)) {
                continue;
            }
            for (const auto& entry : death.recap) {
                const auto color = entry.is_heal ? ImVec4(0.4f, 0.9f, 0.4f, 1.f) : ImVec4(1.f, 0.45f, 0.45f, 1.f);
                ImGui::TextColored(color, "-%.1fs  %c%u", static_cast<float>(death.time - entry.time) / 1000.f, entry.is_heal ? '+' : '-', entry.amount);
                ImGui::SameLine();
                ImGui::Text("%s%s  (%s)", entry.inferred ? "~ " : "", SkillName(entry.skill_id), AgentName(entry.source));
            }
            ImGui::TreePop();
        }
    }

    void DrawRowTooltip(const Segment& segment, const int mode, const std::wstring& key, const uint64_t amount)
    {
        GwTooltip::Begin();
        ImGui::TextUnformatted(AgentName(key));
        const auto found = segment.players.find(key);
        if (mode == HealingTaken || mode == EnemyTaken) {
            std::vector<Entry> entries;
            for (const auto& [player_key, stats] : Contributors(segment, mode, key)) {
                entries.push_back({AgentName(player_key), stats->total, RowColor(player_key), nullptr});
            }
            DrawTooltipSection(mode == HealingTaken ? "Healed by" : "Damaged by", entries, amount, TOOLTIP_ROWS);
        }
        else if (found != segment.players.end() && mode == Deaths && !found->second.deaths.empty()) {
            const auto& recap = found->second.deaths.back().recap;
            ImGui::TextDisabled("Last hits before the latest death");
            for (size_t i = recap.size() > TOOLTIP_ROWS ? recap.size() - TOOLTIP_ROWS : 0; i < recap.size(); i++) {
                ImGui::Text("%c%u  %s%s  (%s)", recap[i].is_heal ? '+' : '-', recap[i].amount, recap[i].inferred ? "~ " : "", SkillName(recap[i].skill_id), AgentName(recap[i].source));
            }
        }
        else if (found != segment.players.end() && mode < STORED_MODES) {
            const auto& category = found->second.categories[mode];
            const auto& stats = category.overall;
            ImGui::TextDisabled("Hits %u   Avg %.0f   Max %u   Crit %.1f%%", stats.hits, stats.Average(), stats.max, stats.CritChance());
            auto skills = SkillEntries(category, RowColor(key));
            auto others = OtherEntries(category);
            if (mode == Taken) {
                DrawTooltipSection("Top sources", others, stats.total, TOOLTIP_ROWS);
                DrawTooltipSection("Top abilities", skills, stats.total, TOOLTIP_ROWS);
            }
            else {
                DrawTooltipSection(mode == Healing ? "Top heals" : "Top abilities", skills, stats.total, TOOLTIP_ROWS);
                DrawTooltipSection(mode == Healing ? "Top healed" : "Top targets", others, stats.total, 3);
            }
        }
        ImGui::TextDisabled("Click for the full breakdown");
        GwTooltip::End();
    }
}

void __cdecl OnDamageCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
{
    if (argc > 1) {
        std::wstring argument = argv[1];
        std::ranges::transform(argument, argument.begin(), [](const wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (argument == L"reset") {
            DamageMeter::Reset();
            return;
        }
        if (argument == L"me") {
            DamageMeter::PrintSummary(0, true);
            return;
        }
        if (argument == L"print" || argument == L"report") {
            DamageMeter::PrintSummary();
            return;
        }
        try {
            const auto rank = std::stoi(argument);
            if (rank > 0) {
                DamageMeter::PrintSummary(rank, false);
                return;
            }
        }
        catch (...) {
        }
    }
    DamageMeter::PrintSummary();
}

void DamageMeter::Init()
{
    Settings::Register("Damage Meter", &options);
    CompanionWindow::RegisterPage("Damage Meter", ICON_FA_CHART_BAR, "Damage, healing and damage taken for your party", [this] { DrawPage(); }, 20.f);
    GW::Chat::CreateCommand(&chat_entry, L"dmg", OnDamageCommand);
    GW::Chat::CreateCommand(&chat_entry, L"damage", OnDamageCommand);

    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericModifier>(&hook_entry, OnGenericModifier, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValue>(&hook_entry, OnGenericValue, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValueTarget>(&hook_entry, OnGenericValueTarget, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericFloat>(&hook_entry, OnGenericFloat, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::AgentState>(&hook_entry, OnAgentState, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::MapLoaded>(&hook_entry, OnMapLoaded, 0x8000);
    in_explorable = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable;
}

void DamageMeter::Shutdown()
{
    GW::Chat::DeleteCommand(&chat_entry);
    GW::StoC::RemoveCallbacks(&hook_entry);
    Reset();
    chat_queue.clear();
    agent_names.clear();
    skill_names.clear();
}

DamageMeter::View DamageMeter::GetView(size_t slot)
{
    // Keep the original settings keys for the main window.
    if (!slot) {
        return {options.mode, options.segment_mode, selections[0]};
    }
    auto& extra = options.extra[slot - 1];
    return {extra.mode, extra.segment_mode, selections[slot]};
}

void DamageMeter::AddWindow(int mode, size_t source)
{
    for (size_t i = 1; i < window_count; ++i) {
        auto& extra = options.extra[i - 1];
        if (!extra.enabled) {
            const auto view = GetView(source);
            extra = {mode, view.segment_mode, true};
            selections[i] = {view.selection.history_id, {}};
            options.docked[i] = true;
            options.visible = true;
            return;
        }
    }
}

void DamageMeter::SelectFight(size_t slot, int segment, uint32_t fight)
{
    for (size_t i = 0; i < window_count; ++i) {
        if (i == slot || options.link_fights) {
            auto view = GetView(i);
            view.segment_mode = segment;
            view.selection = {fight, {}};
        }
    }
}

void DamageMeter::DrawPage()
{
    using namespace GwUi;
    BeginCard("Meter windows", ICON_FA_CHART_BAR);
    Toggle("Show damage meter", &options.visible);
    Toggle("Show totals", &options.show_total, "Show the combined value and rate above each ranking.");
    if (Toggle("Link fight selection", &options.link_fights, "Choose a fight in one window to view it in all windows.") && options.link_fights) {
        SelectFight(0, options.segment_mode, selections[0].history_id);
    }
    Toggle("Match minimap height", &options.match_height, "Docked meters follow the minimap width and stack above it.");
    if (!options.match_height) {
        SliderFloat("Docked height", &options.dock_height, 110.f, 500.f, "%.0f px");
    }
    Toggle("Lock floating positions", &options.lock_move);
    Toggle("Lock floating sizes", &options.lock_size);
    EndCard();
    for (size_t i = 0; i < window_count; ++i) {
        if (i && !options.extra[i - 1].enabled) {
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        const auto title = std::format("Meter {}", i + 1);
        BeginCard(title.c_str(), ICON_FA_CHART_BAR);
        auto view = GetView(i);
        if (Choice("Show", &view.mode, mode_names, ModeCount)) {
            view.selection.selected_row.clear();
        }
        Toggle("Dock above minimap", &options.docked[i], "Turn off to move and resize this window independently when floating windows are unlocked.");
        if (i && Button("Remove window")) {
            options.extra[i - 1].enabled = false;
        }
        EndCard();
        ImGui::PopID();
    }
    BeginCard("Window controls", ICON_FA_CHART_BAR);
    if (std::ranges::any_of(options.extra, [](const auto& w) { return !w.enabled; })) {
        static int next_mode = Healing;
        Choice("New window", &next_mode, mode_names, ModeCount);
        if (Button("Add window")) {
            AddWindow(next_mode, 0);
        }
    }
    else {
        Note("All four windows are in use.");
    }
    Note("Choose Overall, Current fight or a previous fight in each header. Click a row for its breakdown. Clearing combat history affects all windows.");
    EndCard();
    BeginCard("Appearance", ICON_FA_CHART_BAR);
    Toggle("Painted panel", &options.painted_background, "A faint brushed texture over the dark panel, as on Guild Wars 2 windows.");
    Toggle("Custom background", &options.use_own_background, "Use a background just for this window instead of the shared theme color.");
    if (options.use_own_background) {
        ColorRow("Background color", &options.background_color.value);
    }
    else {
        SliderFloat("Panel opacity", &options.background_opacity, 0.f, 1.f, "%.2f");
    }
    EndCard();

    BeginCard("Bars", ICON_FA_BARS);
    SliderFloat("Bar height", &options.bar_height, 14.f, 60.f, "%.0f px", "How tall each bar is. It never goes below the height of the text.");
    SliderFloat("Space between bars", &options.bar_spacing, 0.f, 12.f, "%.0f px");
    SliderFloat("Bar opacity", &options.bar_opacity, 0.2f, 1.f, "%.2f");
    Toggle("Painted bars", &options.bar_gradient, "The grainy brush-stroke bars of the Guild Wars 2 target frame. Off gives flat colour.");
    Toggle("Rank numbers", &options.show_rank);
    Toggle("Class icons", &options.show_icons);
    EndCard();

    BeginCard("Text", ICON_FA_FONT);
    SliderFloat("Font size", &options.text_scale, 0.7f, 2.2f, "%.2f", "Scales all the text in the meter.");
    Toggle("Shadow on text", &options.text_outline, "A dark halo around the letters, as Guild Wars 2 draws them. Keeps the numbers readable on any bar color.");
    Toggle("Compact numbers", &options.compact_numbers, "12.3 k instead of 12345.");
    Toggle("Per second", &options.show_per_second);
    Toggle("Percent of total", &options.show_percent);
    EndCard();

    BeginCard("Recorded data", ICON_FA_DATABASE);
    Note("Everything is recorded for your whole party while you play: damage, healing and damage taken, per fight and overall. Click a bar in the meter for the full breakdown.");
    Toggle("Clear when a mission or explorable area starts", &options.clear_on_new_mission, "Off (the default): the record stays through every zone for the whole session, until you clear it with the button below or the trash icon on the meter. On: it starts empty each time you leave an outpost for an explorable area.");
    ImGui::Dummy({1.f, 4.f});
    if (Button(ICON_FA_UNDO "  Clear all recorded data")) {
        Reset();
    }
    EndCard();
}

void DamageMeter::PrintSummary(const int rank, const bool own)
{
    Instance().Print(0, rank, own);
}

void DamageMeter::Reset()
{
    Instance().selections = {};
    overall = {};
    fights.clear();
    next_fight_id = 1;
    recaps.clear();
    pending_hits.clear();
}

void DamageMeter::Update(float)
{
    if (!pending_hits.empty() && (TIMER_DIFF(pending_hits.back().time) > HIT_SETTLE_MS || TIMER_DIFF(pending_hits.front().time) > HIT_MAX_WAIT_MS)) {
        FlushHits();
    }
    const bool can_chat = GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading && GW::Agents::GetControlledCharacter();
    if (can_chat && !chat_queue.empty() && TIMER_DIFF(last_chat) > CHAT_INTERVAL_MS) {
        last_chat = TIMER_INIT();
        GW::Chat::SendChat('#', chat_queue.front().c_str());
        chat_queue.pop_front();
    }
}

namespace {
    // The panel behind everything: dark, a little painted, in the same square frame as the minimap
    void DrawPanel(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max, const float screen)
    {
        static IDirect3DTexture9** painted = nullptr;
        if (!painted) {
            painted = Textures::FromAsset("gw2/panel.png");
        }
        const auto opacity = std::clamp(options.background_opacity, 0.f, 1.f);
        const ImU32 base = options.use_own_background ? options.background_color.value : IM_COL32(12, 11, 10, static_cast<int>(opacity * 255.f));
        draw_list->AddRectFilled(min, max, base);
        if (options.painted_background && painted && *painted) {
            const auto alpha = static_cast<float>(base >> IM_COL32_A_SHIFT) / 255.f * 0.5f;
            draw_list->AddImage(*painted, min, max, {0.f, 0.f}, GwUi::UvCrop(*painted, {max.x - min.x, max.y - min.y}), IM_COL32(255, 255, 255, static_cast<int>(alpha * 255.f)));
        }
        GwUi::HudFrame(draw_list, min, max, screen);
    }

    void Chevron(ImDrawList* draw_list, const ImVec2& centre, const float half, const ImU32 color)
    {
        draw_list->AddTriangleFilled({centre.x - half, centre.y - half * 0.55f}, {centre.x + half, centre.y - half * 0.55f}, {centre.x, centre.y + half * 0.65f}, color);
    }
}

void DamageMeter::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const auto screen = HudLayout::Scale(display.y);
    const auto map = Minimap::DockedOrigin();
    const auto box = Minimap::DisplaySize();
    const auto anchor = map.value_or(ImVec2{display.x - box.x, display.y - std::floor(40.f * screen)});
    std::array<bool, window_count> active{};
    int stacked = 0;
    for (size_t i = 0; i < window_count; ++i) {
        active[i] = !i || options.extra[i - 1].enabled;
        if (active[i] && options.docked[i]) {
            ++stacked;
        }
    }
    const float wanted = options.match_height ? box.y : std::floor(options.dock_height * screen);
    const float available = std::floor((anchor.y - 4.f) / std::max(stacked, 1)) - 2.f;
    const float height = std::max(std::floor(68.f * screen), std::min(wanted, available));
    float bottom = anchor.y;
    for (size_t i = 0; i < window_count; ++i) {
        if (!active[i]) {
            continue;
        }
        if (options.docked[i]) {
            bottom -= height + 2.f;
            DrawWindow(i, {anchor.x, bottom}, {box.x, height}, true);
        }
        else {
            const float offset = 30.f * screen * static_cast<float>(i);
            DrawWindow(i, {std::max(0.f, anchor.x - box.x - 12.f - offset),
                           std::max(0.f, anchor.y - box.y - offset)}, box, false);
        }
    }
}

void DamageMeter::DrawWindow(size_t slot, ImVec2 origin, ImVec2 size, bool docked)
{
    const auto screen = HudLayout::Scale(ImGui::GetIO().DisplaySize.y);
    const auto condition = docked ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
    ImGui::SetNextWindowPos(origin, condition);
    ImGui::SetNextWindowSize(size, condition);
    if (!docked) {
        ImGui::SetNextWindowSizeConstraints({std::floor(260.f * screen), std::floor(110.f * screen)}, {FLT_MAX, FLT_MAX});
    }
    GwUi::PushTheme();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(110, 102, 88, 180));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(14, 13, 12, 248));
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, 0);
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, GwUi::WithAlpha(GwUi::kGoldDim, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, GwUi::kGold);
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, IM_COL32(8, 7, 6, 160));
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, IM_COL32(190, 180, 160, 28));
    ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, IM_COL32(190, 180, 160, 50));
    ImGui::PushStyleColor(ImGuiCol_TableRowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, IM_COL32(255, 245, 220, 9));
    ImGui::PushStyleColor(ImGuiCol_Tab, IM_COL32(8, 7, 6, 150));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, IM_COL32(74, 61, 36, 255));
    ImGui::PushStyleColor(ImGuiCol_TabSelected, IM_COL32(52, 44, 30, 255));
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, GwUi::kGold);
    constexpr int pushed_colors = 15;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {std::floor(9.f * screen), std::floor(8.f * screen)});
    constexpr int pushed_vars = 4;
    auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar;
    if (docked) {
        // Saved floating coordinates and WindowKeeper must never override the map anchor.
        flags |= ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
    }
    if (options.lock_move) {
        flags |= ImGuiWindowFlags_NoMove;
    }
    if (options.lock_size) {
        flags |= ImGuiWindowFlags_NoResize;
    }
    const auto title = std::format("Damage Meter##{}{}", docked ? "dock" : "float", slot);
    if (ImGui::Begin(title.c_str(), nullptr, flags)) {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto min = ImGui::GetWindowPos();
        const ImVec2 max{min.x + ImGui::GetWindowWidth(), min.y + ImGui::GetWindowHeight()};
        draw_list->PushClipRect(min, max, false);
        DrawPanel(draw_list, min, max, screen);
        draw_list->PopClipRect();

        auto [mode, segment_mode, selection] = GetView(slot);
        auto& [history_id, selected_row] = selection;
        ImGui::PushFont(Fonts::Quest(), std::floor(12.5f * screen * options.text_scale));
        mode = std::clamp(mode, 0, ModeCount - 1);
        DrawToolbar(slot);

        if (ImGui::BeginChild("##content")) {
            if (!selected_row.empty() && RowTotals(ViewedSegment(segment_mode, history_id), mode).contains(selected_row)) {
                DrawBreakdown(slot);
            }
            else {
                DrawBars(slot);
            }
        }
        ImGui::EndChild();
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar(pushed_vars);
    ImGui::PopStyleColor(pushed_colors);
    GwUi::PopTheme();
}

void DamageMeter::DrawToolbar(size_t slot)
{
    auto [mode, segment_mode, selection] = GetView(slot);
    auto& [history_id, selected_row] = selection;
    const auto screen = HudLayout::Scale(ImGui::GetIO().DisplaySize.y);
    const auto draw_list = ImGui::GetWindowDrawList();
    const auto origin = ImGui::GetCursorScreenPos();
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto size = ImGui::GetFontSize() * TextSizes::meterHeader;
    const auto gap = std::floor(size * 0.6f);
    const auto height = std::round(size + 8.f * screen);
    const auto font = Fonts::Quest();
    const auto bold = Fonts::QuestBold();
    const auto icon_font = Fonts::Main();
    const auto icon_size = std::floor(size * 0.85f);
    const auto chevron_half = std::max(2.5f, size * 0.26f);

    if (history_id != 0 && ViewedSegment(segment_mode, history_id).id != history_id) {
        history_id = 0;
    }
    const auto& viewed = ViewedSegment(segment_mode, history_id);
    const auto segment_name = history_id != 0 ? FightName(viewed) : std::string(segment_mode == 0 ? "Overall" : "Current fight");
    const auto text_y = origin.y + std::floor((height - size) / 2.f) - 1.f;
    const auto middle_y = origin.y + height / 2.f;

    // right side: report and reset, with the fight clock before them
    const auto clock = Clock(viewed.Duration());
    const auto clock_width = TextWidth(font, size, clock.c_str());
    const bool compact = width < size * 23.f;
    auto x = origin.x + width;
    const auto icon_button = [&](const char* id, const char* glyph, const char* tip) {
        x -= height;
        ImGui::SetCursorScreenPos({x, origin.y});
        const bool clicked = ImGui::InvisibleButton(id, {height, height});
        const bool hovered = ImGui::IsItemHovered();
        const auto extent = icon_font->CalcTextSizeA(icon_size, FLT_MAX, 0.f, glyph);
        draw_list->AddText(icon_font, icon_size, {std::floor(x + (height - extent.x) / 2.f), std::floor(origin.y + (height - extent.y) / 2.f)}, hovered ? GwUi::kGold : TEXT_MUTED, glyph);
        if (hovered) {
            GwTooltip::Tip("%s", tip);
        }
        return clicked;
    };
    if (!compact && icon_button("##reset", ICON_FA_TRASH, "Clear combat history in all windows")) {
        Reset();
    }
    const auto report_tip = std::format("Post the top {} of this view to party chat", REPORT_ROWS);
    if (!compact && icon_button("##report", ICON_FA_COMMENT_ALT, report_tip.c_str())) {
        Print(slot, 0, false);
    }
    const bool can_add = std::ranges::any_of(options.extra, [](const auto& w) { return !w.enabled; });
    const auto new_window_menu = [&] {
        for (int i = 0; i < ModeCount; ++i) {
            if (ImGui::MenuItem(mode_names[i])) {
                AddWindow(i, slot);
            }
        }
    };
    if (!compact && can_add && icon_button("##add", ICON_FA_PLUS, "Add meter window")) {
        ImGui::OpenPopup("##new_meter");
    }
    if (ImGui::BeginPopup("##new_meter")) {
        new_window_menu();
        ImGui::EndPopup();
    }
    if (!compact) {
        x -= clock_width + gap * 0.5f;
        ShadowText(draw_list, font, size, {x, text_y}, TEXT_MUTED, clock.c_str());
    }
    const auto left_limit = x - gap;

    // left side: what is measured, then which fight
    const auto mode_text = mode_names[mode];
    const auto mode_width = std::min(TextWidth(bold, size, mode_text),
                                     std::max(1.f, (left_limit - origin.x) * .64f - chevron_half * 2.f - gap * 1.5f));
    const auto mode_button = mode_width + chevron_half * 2.f + gap * 1.5f;
    ImGui::SetCursorScreenPos(origin);
    if (ImGui::InvisibleButton("##mode", {mode_button, height})) {
        ImGui::OpenPopup("##modes");
    }
    const bool mode_hovered = ImGui::IsItemHovered();
    draw_list->PushClipRect(origin, {origin.x + 3.f + mode_width, origin.y + height}, true);
    ShadowText(draw_list, bold, size, {origin.x + 2.f, text_y}, mode_hovered ? GwUi::kGold : TEXT_CREAM, mode_text);
    draw_list->PopClipRect();
    Chevron(draw_list, {origin.x + 2.f + mode_width + gap * 0.7f + chevron_half, middle_y}, chevron_half, mode_hovered ? GwUi::kGold : TEXT_MUTED);

    const auto segment_x = origin.x + mode_button + gap;
    const auto segment_room = left_limit - segment_x - chevron_half * 2.f - gap;
    if (segment_room > size * 2.f) {
        GwUi::Diamond(draw_list, {segment_x - gap, middle_y}, std::max(1.5f, 2.f * screen), GwUi::WithAlpha(GwUi::kMuted, 0.7f));
        const auto segment_width = std::min(TextWidth(font, size, segment_name.c_str()), segment_room);
        ImGui::SetCursorScreenPos({segment_x - gap * 0.5f, origin.y});
        if (ImGui::InvisibleButton("##segment", {segment_width + chevron_half * 2.f + gap * 1.5f, height})) {
            ImGui::OpenPopup("##segments");
        }
        const bool segment_hovered = ImGui::IsItemHovered();
        const auto color = segment_hovered ? GwUi::kGold : TEXT_MUTED;
        draw_list->PushClipRect({segment_x, origin.y}, {segment_x + segment_width, origin.y + height}, true);
        ShadowText(draw_list, font, size, {segment_x, text_y}, color, segment_name.c_str());
        draw_list->PopClipRect();
        Chevron(draw_list, {segment_x + segment_width + gap * 0.6f + chevron_half, middle_y}, chevron_half, color);
    }

    if (ImGui::BeginPopup("##modes")) {
        for (int i = 0; i < ModeCount; i++) {
            if (ImGui::Selectable(mode_names[i], mode == i)) {
                mode = i;
                selected_row.clear();
            }
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("New window", can_add)) {
            new_window_menu();
            ImGui::EndMenu();
        }
        if (compact && ImGui::MenuItem("Report to party chat")) {
            Print(slot, 0, false);
        }
        if (compact && ImGui::MenuItem("Clear all combat history")) {
            Reset();
        }
        ImGui::MenuItem("Dock above minimap", nullptr, &options.docked[slot]);
        if (slot && ImGui::MenuItem("Remove window")) {
            options.extra[slot - 1].enabled = false;
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##segments")) {
        for (int i = 0; i < 2; i++) {
            if (ImGui::Selectable(i == 0 ? "Overall" : "Current fight", history_id == 0 && segment_mode == i)) {
                SelectFight(slot, i, 0);
            }
        }
        ImGui::Separator();
        for (const auto& fight : fights | std::views::reverse) {
            if (ImGui::Selectable(std::format("{}###fight{}", FightName(fight), fight.id).c_str(), history_id == fight.id)) {
                SelectFight(slot, segment_mode, fight.id);
            }
        }
        ImGui::EndPopup();
    }

    // a thin light rule under the header that fades out at both ends
    const auto rule_y = std::floor(origin.y + height);
    const auto middle_x = origin.x + width / 2.f;
    constexpr ImU32 rule = IM_COL32(236, 227, 208, 80);
    constexpr ImU32 none = IM_COL32(236, 227, 208, 0);
    draw_list->AddRectFilledMultiColor({origin.x, rule_y}, {middle_x, rule_y + 1.f}, none, rule, rule, none);
    draw_list->AddRectFilledMultiColor({middle_x, rule_y}, {origin.x + width, rule_y + 1.f}, rule, none, none, rule);
    ImGui::SetCursorScreenPos({origin.x, rule_y + 1.f + std::floor(4.f * screen)});
    ImGui::Dummy({1.f, 1.f});
}

void DamageMeter::DrawBars(size_t slot)
{
    auto [mode, segment_mode, selection] = GetView(slot);
    auto& [history_id, selected_row] = selection;
    const auto& segment = ViewedSegment(segment_mode, history_id);
    const auto rows = SortedRows(segment, mode);
    uint64_t sum = 0;
    for (const auto& [key, amount] : rows) {
        sum += amount;
    }
    if (rows.empty()) {
        ImGui::TextDisabled("Nothing recorded yet");
        return;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0.f, options.bar_spacing});
    if (options.show_total) {
        const auto total = options.compact_numbers ? Short(static_cast<float>(sum)) : std::to_string(sum);
        const auto rate = mode != Deaths && options.show_per_second
                              ? std::format("   {}/s", Short(PerSecond(sum, segment.Duration()))) : std::string{};
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(GwUi::kGold), "Total   %s%s", total.c_str(), rate.c_str());
    }
    size_t rank = 0;
    for (const auto& [key, amount] : rows) {
        const auto min = ImGui::GetCursorScreenPos();
        const auto width = ImGui::GetContentRegionAvail().x;
        ImGui::PushID(static_cast<int>(rank));
        if (ImGui::InvisibleButton("##row", {width, RowHeight()})) {
            selected_row = key;
        }
        ImGui::PopID();
        const bool hovered = ImGui::IsItemHovered();

        Bar bar;
        ++rank;
        if (options.show_rank) {
            bar.rank = std::to_string(rank);
        }
        bar.label = AgentName(key);
        if (mode == Deaths) {
            bar.value = std::to_string(amount);
        }
        else {
            bar.value = options.compact_numbers ? Short(static_cast<float>(amount)) : std::to_string(amount);
            if (options.show_per_second) {
                bar.extra = std::format("{}/s", Short(PerSecond(amount, segment.Duration())));
            }
            if (options.show_percent) {
                bar.extra += std::format("{}{:.0f}%", bar.extra.empty() ? "" : "  ", Percent(amount, sum));
            }
        }
        bar.fraction = static_cast<float>(amount) / static_cast<float>(rows.front().second);
        bar.color = RowColor(key);
        const auto found = professions.find(key);
        if (options.show_icons && found != professions.end()) {
            bar.icons = {ProfessionTexture(found->second.first), ProfessionTexture(found->second.second)};
        }
        DrawBar(bar, min, width, hovered);

        if (hovered) {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {4.f, 2.f});
            DrawRowTooltip(segment, mode, key, amount);
            ImGui::PopStyleVar();
        }
    }
    ImGui::PopStyleVar();
}

void DamageMeter::DrawBreakdown(size_t slot)
{
    auto [mode, segment_mode, selection] = GetView(slot);
    auto& [history_id, selected_row] = selection;
    const auto& segment = ViewedSegment(segment_mode, history_id);
    const bool right_clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    if (ImGui::SmallButton("< Back") || right_clicked) {
        selected_row.clear();
        return;
    }
    ImGui::SameLine();
    ImGui::Text("%s - %s", AgentName(selected_row), mode_names[mode]);

    if (mode == HealingTaken || mode == EnemyTaken) {
        std::vector<TableRow> rows;
        uint64_t total = 0;
        for (const auto& [player_key, stats] : Contributors(segment, mode, selected_row)) {
            const auto found = professions.find(player_key);
            rows.push_back({AgentName(player_key), stats, found == professions.end() ? nullptr : ProfessionTexture(found->second.first)});
            total += stats->total;
        }
        DrawHitTable("##contributors", "Name", rows, total, RowColor(selected_row));
        return;
    }

    const auto found = segment.players.find(selected_row);
    if (found == segment.players.end()) {
        return;
    }
    const auto& player = found->second;
    if (mode == Deaths) {
        DrawDeaths(player);
        return;
    }
    const auto& category = player.categories[mode];
    const auto& stats = category.overall;
    const auto color = RowColor(selected_row);

    if (ImGui::BeginTable("##summary", 4, ImGuiTableFlags_SizingStretchProp)) {
        const auto stat = [](const char* label, const std::string& value) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", label);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(value.c_str());
        };
        stat("Total", Short(static_cast<float>(stats.total)));
        stat("Per second", Short(PerSecond(stats.total, segment.Duration())));
        if (mode != Taken) {
            stat("Active per second", Short(PerSecond(stats.total, player.active_ms)));
            stat("Activity", std::format("{:.0f}%", std::min(100.f, Percent(player.active_ms, segment.Duration()))));
        }
        stat("Hits", std::to_string(stats.hits));
        stat("Average", std::format("{:.0f}", stats.Average()));
        stat("Smallest", std::to_string(stats.min));
        stat("Biggest", std::to_string(stats.max));
        stat("Crit chance", std::format("{:.1f}% ({}/{})", stats.CritChance(), stats.crits, stats.weapon_hits));
        stat("Average crit", std::format("{:.0f}", stats.crits ? static_cast<float>(stats.crit_total) / static_cast<float>(stats.crits) : 0.f));
        stat("Biggest crit", std::to_string(stats.crit_max));
        stat("Armor ignoring", std::format("{:.1f}%", Percent(stats.armor_ignoring_total, stats.total)));
        stat("Deaths", std::to_string(player.deaths.size()));
        stat("Knocked down", std::to_string(player.knockdowns));
        stat("Interrupted", std::to_string(player.interrupted));
        ImGui::EndTable();
    }

    if (!ImGui::BeginTabBar("##breakdown")) {
        return;
    }
    if (ImGui::BeginTabItem("Skills")) {
        std::vector<TableRow> rows;
        for (const auto& [skill_id, skill_stats] : category.by_skill) {
            rows.push_back({SkillLabel(skill_id, skill_stats), &skill_stats, SkillIcon(skill_id)});
        }
        DrawHitTable("##skills", "Skill", rows, stats.total, color);
        ImGui::TextDisabled("~ means the skill was inferred; ~3/12 means 3 of its 12 hits were");
        ImGui::EndTabItem();
    }
    constexpr const char* other_labels[STORED_MODES] = {"Targets", "Healed", "Sources"};
    if (ImGui::BeginTabItem(std::format("{}###others", other_labels[mode]).c_str())) {
        std::vector<TableRow> rows;
        for (const auto& [name, other_stats] : category.by_other) {
            rows.push_back({AgentName(name), &other_stats, nullptr});
        }
        DrawHitTable("##others", "Name", rows, stats.total, color);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Casts")) {
        if (ImGui::BeginTable("##casts", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Casts");
            ImGui::TableSetupColumn("Per minute");
            ImGui::TableSetupColumn("Interrupted");
            ImGui::TableHeadersRow();
            for (const auto& [skill_id, casts] : player.casts) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                DrawNameCell(SkillName(skill_id), SkillIcon(skill_id), 0.f, color);
                ImGui::TableNextColumn();
                ImGui::Text("%u", casts.casts);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", PerSecond(casts.casts, segment.Duration()) * 60.f);
                ImGui::TableNextColumn();
                ImGui::Text("%u", casts.interrupted);
            }
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Deaths")) {
        DrawDeaths(player);
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void DamageMeter::Print(size_t slot, const int rank, const bool own)
{
    const auto view = GetView(slot);
    const auto mode = std::clamp(view.mode, 0, ModeCount - 1);
    const auto& segment = ViewedSegment(view.segment_mode, view.selection.history_id);
    const auto rows = SortedRows(segment, mode);
    if (rows.empty() || !chat_queue.empty()) {
        return;
    }
    const auto widen = [](const std::string& text) {
        return std::wstring(text.begin(), text.end());
    };
    uint64_t sum = 0;
    for (const auto& [key, amount] : rows) {
        sum += amount;
    }
    chat_queue.push_back(std::format(L"{} ({})", widen(mode_names[mode]), widen(Clock(segment.Duration()))));
    const auto queue_row = [&](const size_t index) {
        const auto& [key, amount] = rows[index];
        const auto value = mode == Deaths ? std::to_string(amount) : std::format("{} ({:.1f}%)", Short(static_cast<float>(amount)), Percent(amount, sum));
        chat_queue.push_back(std::format(L"#{:2d} ~ {} ~ {}", index + 1, AgentNameString(key)->wstring(), widen(value)));
    };
    if (rank > 0) {
        if (static_cast<size_t>(rank) <= rows.size()) {
            queue_row(static_cast<size_t>(rank - 1));
        }
        return;
    }
    if (own) {
        const auto key = PartyMemberKey(GW::Agents::GetControlledCharacterId());
        const auto found = std::ranges::find_if(rows, [&key](const auto& row) { return row.first == key; });
        if (found != rows.end()) {
            queue_row(static_cast<size_t>(found - rows.begin()));
        }
        return;
    }
    for (size_t i = 0; i < rows.size() && i < REPORT_ROWS; i++) {
        queue_row(i);
    }
}
