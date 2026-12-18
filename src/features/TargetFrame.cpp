#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Skills.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/EffectMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameFrame.h"
#include "../core/GameData.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/SkillTooltip.h"
#include "../core/Textures.h"
#include "../core/WorldSnapshot.h"
#include "../ui/CompanionWindow.h"
#include "../ui/EffectIcon.h"
#include "../ui/GwUi.h"
#include "ActionBar.h"
#include "TargetFrame.h"
#include "WorldMapConstants.h"

namespace ValueID = GW::Packet::StoC::GenericValueID;

namespace {
    TargetFrame::Options options;

    // measured from Guild Wars 2 at 1080p
    constexpr float WIDTH = 252.f;
    constexpr float BAR_TOP = 16.f;
    constexpr float BAR_HEIGHT = 14.f;
    const float& NAME_SIZE = TextSizes::targetName;
    const float& LEVEL_SIZE = TextSizes::targetLevel;
    constexpr float OVERHANG = 1.1f; // the painted track runs a little past the bar before it has faded out
    constexpr float RING = 84.f;     // the boss mark, which sits over the right end of the bar
    constexpr float HEADROOM = 24.f; // how far it reaches above the name

    using Kind = EffectIcon::Kind;

    struct Shown {
        GW::Constants::SkillID skill = GW::Constants::SkillID::No_Skill;
        Kind kind = Kind::Boon;
        float remaining = 0.f; // 0 when there is no timer to show
        int rank = -1;         // the caster's, which decides the numbers; below 0 when unknown
        float total = 0.f;     // how long it lasts in all, 0 when that is not known
    };

    // ---- watching skills land, for the effects the game does not list on other people ----

    struct Cast {
        GW::Constants::SkillID skill;
        uint32_t victim;
    };

    struct Tracked {
        GW::Constants::SkillID skill;
        Kind kind;
        uint64_t start;
        float duration; // seconds; 0 lasts until the game says it is gone
        bool exact;     // the caster's attribute rank was known, so the countdown can be shown
        int rank;       // that rank, or -1
    };

    std::mutex mutex;
    std::map<uint32_t, Cast> casting;                // by caster
    std::map<uint32_t, std::vector<Tracked>> landed; // by the one it is on
    std::map<uint32_t, GW::Constants::SkillID> seen_elites; // by the one who used it
    GW::HookEntry hook_entry;
    GW::HookEntry cast_entry;

    struct Warmup {
        GW::Constants::SkillID skill{};
        ULONGLONG start = 0;
        float seconds = 0.f;
        ULONGLONG interrupted_at = 0;
    };
    std::map<uint32_t, Warmup> warmups;
    constexpr ULONGLONG interrupt_hold = 900;

    bool CastExpired(const Warmup& cast, const ULONGLONG now)
    {
        return cast.interrupted_at ? now - cast.interrupted_at >= interrupt_hold
                                   : static_cast<float>(now - cast.start) >= cast.seconds * 1000.f;
    }

    struct Hit {
        GW::Constants::SkillID skill;
        ULONGLONG time;
    };
    std::vector<Hit> incoming;
    ULONGLONG preview_until = 0; // sample rows are shown while the monitor's settings page is open

    // The UI event already accounts for changes to activation speed. Keep casts across
    // target switches, independently of the optional effect inference below.
    void OnWarmup(GW::HookStatus*, GW::UI::UIMessage message, void* data, void*)
    {
        if (!data) {
            return;
        }
        std::scoped_lock lock(mutex);
        if (message == GW::UI::UIMessage::kAgentSkillStartedCast) {
            const auto& cast = *static_cast<const GW::UI::UIPacket::kAgentSkillStartedCast*>(data);
            warmups.erase(cast.agent_id);
            if (cast.duration > 0.f && cast.duration < 120.f && cast.skill_id != GW::Constants::SkillID::No_Skill) {
                warmups[cast.agent_id] = {cast.skill_id, GetTickCount64(), cast.duration};
            }
            return;
        }
        const auto& done = *static_cast<const GW::UI::UIPacket::kAgentSkillPacket*>(data);
        const auto it = warmups.find(done.agent_id);
        if (message == GW::UI::UIMessage::kAgentSkillInterrupted && done.skill_id != GW::Constants::SkillID::No_Skill) {
            const auto now = GetTickCount64();
            if (it == warmups.end()) {
                warmups.emplace(done.agent_id, Warmup{done.skill_id, now, 0.f, now});
            }
            else if (it->second.skill == done.skill_id && !it->second.interrupted_at) {
                it->second.interrupted_at = now;
            }
        }
        else if (it != warmups.end() && it->second.skill == done.skill_id && !it->second.interrupted_at) {
            warmups.erase(it);
        }
    }

    bool Watching()
    {
        const auto area = GW::Map::GetCurrentMapInfo();
        return options.visible && options.show_effects && options.watch_casts && area && !area->GetIsPvP();
    }

    void Land(const uint32_t caster, const uint32_t victim, const GW::Constants::SkillID skill_id)
    {
        const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
        if (!skill) {
            return;
        }
        Kind kind;
        auto on = victim;
        switch (skill->type) {
            case GW::Constants::SkillType::Hex:
                kind = Kind::Hex;
                break;
            case GW::Constants::SkillType::Enchantment:
                kind = Kind::Boon;
                break;
            case GW::Constants::SkillType::WeaponSpell:
                kind = Kind::Weapon;
                break;
            case GW::Constants::SkillType::Stance:
            case GW::Constants::SkillType::Form:
                kind = Kind::Boon;
                on = caster;
                break;
            default:
                return;
        }
        // how long it lasts follows the caster's rank, which is only known for you and your heroes
        float rank = 12.f;
        bool exact = false;
        int known_rank = -1;
        const auto attribute = static_cast<uint32_t>(skill->attribute);
        if (attribute < 45) {
            if (const auto attributes = GW::PartyMgr::GetAgentAttributes(caster)) {
                rank = static_cast<float>(attributes[attribute].level);
                known_rank = static_cast<int>(attributes[attribute].level);
                exact = true;
            }
        }
        else {
            exact = skill->duration0 == skill->duration15;
        }
        auto duration = static_cast<float>(skill->duration0) + (static_cast<float>(skill->duration15) - static_cast<float>(skill->duration0)) * rank / 15.f;
        if (duration <= 0.f || duration > 3600.f) {
            duration = 0.f; // maintained, or without a set length
            exact = false;
        }
        auto& list = landed[on];
        std::erase_if(list, [skill_id](const Tracked& entry) { return entry.skill == skill_id; });
        list.push_back({skill_id, kind, GetTickCount64(), std::round(duration), exact, known_rank});
    }

    // a: who is casting, b: on whom
    void OnCastStarted(const uint32_t value_id, const uint32_t caster, const uint32_t victim, const uint32_t skill_id)
    {
        if (!skill_id) {
            return;
        }
        // an elite is worth remembering whoever it lands on
        const auto area = GW::Map::GetCurrentMapInfo();
        if (options.visible && options.show_elite_skill && area && !area->GetIsPvP()) {
            if (const auto skill = GW::SkillbarMgr::GetSkillConstantData(static_cast<GW::Constants::SkillID>(skill_id)); skill && skill->IsElite()) {
                std::scoped_lock lock(mutex);
                seen_elites[caster] = static_cast<GW::Constants::SkillID>(skill_id);
            }
        }
        if (!Watching()) {
            return;
        }
        std::scoped_lock lock(mutex);
        if (value_id == ValueID::instant_skill_activated) {
            Land(caster, victim, static_cast<GW::Constants::SkillID>(skill_id));
        }
        else if (value_id == ValueID::skill_activated) {
            casting[caster] = {static_cast<GW::Constants::SkillID>(skill_id), victim};
        }
    }

    void OnGenericValueTarget(GW::HookStatus*, const GW::Packet::StoC::GenericValueTarget* packet)
    {
        if (packet->Value_id != ValueID::skill_activated && packet->Value_id != ValueID::instant_skill_activated && packet->Value_id != ValueID::attack_skill_activated) {
            return;
        }
        // for casts with a target, the packet names them the other way round
        if (packet->Value_id == ValueID::instant_skill_activated) {
            OnCastStarted(packet->Value_id, packet->caster, packet->target, packet->value);
        }
        else {
            OnCastStarted(packet->Value_id, packet->target, packet->caster, packet->value);
        }
    }

    void OnGenericValue(GW::HookStatus*, const GW::Packet::StoC::GenericValue* packet)
    {
        switch (packet->value_id) {
            case ValueID::skill_damage:
                if (options.incoming_skills && packet->value && packet->agent_id == GW::Agents::GetControlledCharacterId()) {
                    const auto skill = static_cast<GW::Constants::SkillID>(packet->value);
                    if (GW::SkillbarMgr::GetSkillConstantData(skill)) {
                        std::scoped_lock lock(mutex);
                        std::erase_if(incoming, [skill](const Hit& hit) { return hit.skill == skill; });
                        incoming.insert(incoming.begin(), {skill, GetTickCount64()});
                        if (incoming.size() > static_cast<size_t>(std::clamp(options.incoming_rows, 1, 10))) {
                            incoming.pop_back();
                        }
                    }
                }
                break;
            case ValueID::skill_activated:
            case ValueID::instant_skill_activated:
            case ValueID::attack_skill_activated:
                OnCastStarted(packet->value_id, packet->agent_id, packet->agent_id, packet->value);
                break;
            case ValueID::skill_finished: {
                std::scoped_lock lock(mutex);
                if (const auto found = casting.find(packet->agent_id); found != casting.end()) {
                    Land(found->first, found->second.victim, found->second.skill);
                    casting.erase(found);
                }
            } break;
            case ValueID::skill_stopped:
            case ValueID::interrupted: {
                std::scoped_lock lock(mutex);
                casting.erase(packet->agent_id);
            } break;
            default:
                break;
        }
    }

    // Only what can be named: the conditions the game flags one by one, and what was seen landing
    std::vector<Shown> FromWatching(const GW::AgentLiving* agent)
    {
        std::vector<Shown> shown;
        const auto condition = [&shown](const GW::Constants::SkillID skill) { shown.push_back({skill, Kind::Condition}); };
        if (agent->GetIsBleeding()) {
            condition(GW::Constants::SkillID::Bleeding);
        }
        if (agent->GetIsPoisoned()) {
            condition(GW::Constants::SkillID::Poison);
        }
        if (agent->GetIsDeepWounded()) {
            condition(GW::Constants::SkillID::Deep_Wound);
        }
        if (agent->GetIsCrippled()) {
            condition(GW::Constants::SkillID::Crippled);
        }

        const auto now = GetTickCount64();
        std::scoped_lock lock(mutex);
        const auto found = landed.find(agent->agent_id);
        if (found != landed.end()) {
            std::erase_if(found->second, [&](const Tracked& entry) {
                const auto age = static_cast<float>(now - entry.start) / 1000.f;
                if (entry.duration > 0.f && age > entry.duration + (entry.exact ? 0.3f : 3.f)) {
                    return true;
                }
                // gone, whatever the clock says, once the game no longer flags that kind (given a moment to catch up)
                const bool flagged = entry.kind == Kind::Hex ? agent->GetIsHexed() || agent->GetIsDegenHexed() : entry.kind == Kind::Weapon ? agent->GetIsWeaponSpelled() : agent->GetIsEnchanted();
                const auto skill = GW::SkillbarMgr::GetSkillConstantData(entry.skill);
                const bool flagless = skill && (skill->type == GW::Constants::SkillType::Stance || skill->type == GW::Constants::SkillType::Form);
                return !flagless && age > 1.f && !flagged;
            });
            for (const auto& entry : found->second) {
                const auto remaining = entry.exact && entry.duration > 0.f ? std::max(0.f, entry.duration - static_cast<float>(now - entry.start) / 1000.f) : 0.f;
                shown.push_back({entry.skill, entry.kind, remaining, entry.rank, entry.exact ? entry.duration : 0.f});
            }
        }
        return shown;
    }

    // The game's own list, which it keeps for you and your heroes
    bool FromGame(const uint32_t agent_id, std::vector<Shown>& shown)
    {
        const auto all = GW::Effects::GetAgentEffectsArray(agent_id);
        if (!all) {
            return false;
        }
        for (const auto& effect : all->effects) {
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(effect.skill_id);
            if (!skill) {
                continue;
            }
            const auto kind = skill->type == GW::Constants::SkillType::Condition ? Kind::Condition
                              : skill->type == GW::Constants::SkillType::Hex     ? Kind::Hex
                              : skill->type == GW::Constants::SkillType::WeaponSpell ? Kind::Weapon
                                                                                     : Kind::Boon;
            const auto remaining = effect.duration > 0.f ? static_cast<float>(effect.GetTimeRemaining()) / 1000.f : 0.f;
            if (std::ranges::none_of(shown, [&effect](const Shown& other) { return other.skill == effect.skill_id; })) {
                shown.push_back({effect.skill_id, kind, remaining, static_cast<int>(effect.attribute_level), effect.duration});
            }
        }
        return true;
    }

    // ---- drawing ----

    void Text(ImDrawList* draw_list, const float size, const ImVec2& at, const ImU32 color, const char* text, ImFont* font = nullptr)
    {
        font = font ? font : Fonts::Quest();
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f), ImVec2(1.f, -1.f), ImVec2(-1.f, 1.f)}) {
            draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120), text);
        }
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 130), text);
        draw_list->AddText(font, size, pos, color, text);
    }

    float TextWidth(const float size, const char* text, ImFont* font = nullptr)
    {
        return (font ? font : Fonts::Quest())->CalcTextSizeA(size, FLT_MAX, 0.f, text).x;
    }

    // The health bar as Guild Wars 2 paints it: a grainy fill that stops like a brush stroke, over a track that fades out
    void DrawBar(ImDrawList* draw_list, const ImVec2& min, const float width, const float height, const float health, const ImU32 color)
    {
        static IDirect3DTexture9** fill = nullptr;
        static IDirect3DTexture9** fill_end = nullptr;
        static IDirect3DTexture9** track = nullptr;
        if (!fill) {
            fill = Textures::FromAsset("gw2/target/fill.png");
            fill_end = Textures::FromAsset("gw2/target/fill_end.png");
            track = Textures::FromAsset("gw2/target/track.png");
        }
        const auto bottom = min.y + height;
        constexpr ImU32 bed = IM_COL32(8, 6, 5, 165);
        constexpr ImU32 clear = IM_COL32(8, 6, 5, 0);
        draw_list->AddRectFilled(min, {min.x + width * 0.88f, bottom}, bed);
        draw_list->AddRectFilledMultiColor({min.x + width * 0.88f, min.y}, {min.x + width * 1.04f, bottom}, bed, clear, clear, bed);
        if (track && *track) {
            draw_list->AddImage(*track, min, {min.x + width * OVERHANG, bottom});
        }
        if (health <= 0.f) {
            return;
        }
        if (!(fill && *fill && fill_end && *fill_end)) {
            draw_list->AddRectFilled(min, {min.x + width * health, bottom}, color);
            return;
        }
        const auto end_width = height * 24.f / 30.f;
        const auto solid_end = std::max(min.x, min.x + width * health - end_width * 0.6f);
        if (solid_end > min.x) {
            draw_list->AddImage(*fill, min, {solid_end, bottom}, {0.f, 0.f}, {(solid_end - min.x) / width, 1.f}, color);
        }
        draw_list->AddImage(*fill_end, {solid_end, min.y}, {solid_end + end_width, bottom}, {0.f, 0.f}, {1.f, 1.f}, color);
    }

    void DrawEffect(ImDrawList* draw_list, const Shown& effect, const ImVec2& min, const ImVec2& max)
    {
        const bool square = EffectIcon::RowOf(effect.kind, effect.total) == EffectIcon::Row::Lasting;
        EffectIcon::Draw(draw_list, {effect.skill, effect.kind, effect.remaining, effect.total, 0, nullptr, 0, square}, min, max, true);
    }

    // The elite a boss is listed as carrying on this map, or else one it has been seen to use
    GW::Constants::SkillID EliteOf(const GW::AgentLiving* agent, const std::string& name)
    {
        if (agent->GetHasBossGlow() && !name.empty()) {
            const auto map = GW::Map::GetMapID();
            for (const auto& boss : WorldMapConstants::elite_boss_locations) {
                if (boss.map_id == map && _stricmp(boss.boss_name, name.c_str()) == 0) {
                    return boss.skill_id;
                }
            }
        }
        std::scoped_lock lock(mutex);
        const auto found = seen_elites.find(agent->agent_id);
        return found != seen_elites.end() ? found->second : GW::Constants::SkillID::No_Skill;
    }

    // Guild Wars 2's spiked ring over the end of the bar, with the elite skill's picture in it
    void DrawBossMark(ImDrawList* draw_list, const ImVec2& origin, const float width, const float scale, const GW::Constants::SkillID elite)
    {
        static IDirect3DTexture9** art = nullptr;
        if (!art) {
            art = Textures::FromAsset("gw2/target/boss.png");
        }
        if (!art || !*art) {
            return;
        }
        const auto size = RING * scale;
        const ImVec2 centre{origin.x + width + 31.f * scale, origin.y + 10.f * scale}; // of the ring's middle
        const ImVec2 min{centre.x - size / 2.f, centre.y - size * 0.378f};
        draw_list->AddImage(*art, min, {min.x + size, min.y + size});
        if (elite != GW::Constants::SkillID::No_Skill) {
            if (const auto icon = GameData::SkillIcon(elite); icon && *icon) {
                const auto radius = size * 0.2f;
                draw_list->AddImageRounded(*icon, {centre.x - radius, centre.y - radius}, {centre.x + radius, centre.y + radius}, {0.04f, 0.04f}, {0.96f, 0.96f}, IM_COL32_WHITE, radius);
                draw_list->AddCircle(centre, radius, IM_COL32(20, 6, 26, 230), 0, 1.6f * scale);
            }
        }
    }

    std::unique_ptr<EncString> target_name;
    std::wstring target_encoded;

    void SkillTile(ImDrawList* list, GW::Constants::SkillID skill, ImVec2 at, float side, ImU32 accent)
    {
        const ImVec2 end{at.x + side, at.y + side};
        list->AddRectFilled(at, end, IM_COL32(6, 4, 3, 245));
        if (const auto icon = GameData::SkillIcon(skill); icon && *icon) {
            list->AddImage(*icon, {at.x + 2, at.y + 2}, {end.x - 2, end.y - 2}, {.035f, .035f}, {.965f, .965f});
        }
        list->AddRect({at.x + 1, at.y + 1}, {end.x - 1, end.y - 1}, accent);
    }

    void DrawWarmup(ImDrawList* list, uint32_t agent, ImVec2 at, float width, float scale, bool hostile)
    {
        const auto cast = TargetFrame::CastFor(agent);
        if (!cast) {
            return;
        }
        const auto color = cast->interrupted ? IM_COL32(193, 65, 66, 255) :
                           hostile ? IM_COL32(243, 111, 54, 255) : IM_COL32(244, 191, 61, 255);
        const float side = std::round(25.f * scale);
        SkillTile(list, cast->skill, at, side, color);
        const float left = at.x + side + 3.f * scale;
        const float length = width - (left - at.x);
        const auto name = cast->interrupted ? "Interrupted" : GameData::SkillName(cast->skill)->string();
        const float size = TextSizes::cast * scale;
        Text(list, size * std::min(1.f, length / std::max(1.f, TextWidth(size, name.c_str()))), {left, at.y}, IM_COL32(255, 242, 207, 255), name.c_str());
        const float y = at.y + side - 7.f * scale;
        DrawBar(list, {left, y}, length, 7.f * scale, cast->progress, color);
        if (!cast->interrupted) {
            const float edge = left + cast->progress * length;
            list->AddLine({edge, y - scale}, {edge, at.y + side + scale}, IM_COL32(255, 251, 201, 245), 1.5f * scale);
        }
    }

    void DrawPlayerSkills()
    {
        const auto display = ImGui::GetIO().DisplaySize;
        auto* list = ImGui::GetBackgroundDrawList();
        if (options.player_cast) {
            ImVec2 anchor;
            float width, scale;
            ActionBar::LeftHalfAnchor(anchor, width, scale);
            DrawWarmup(list, GW::Agents::GetControlledCharacterId(), {std::round((display.x - width) / 2.f), anchor.y - options.cast_raise * scale}, width, scale, false);
        }
        if (!options.incoming_skills) {
            return;
        }
        std::vector<Hit> hits;
        {
            std::scoped_lock lock(mutex);
            hits = incoming;
        }
        const auto now = GetTickCount64();
        const auto life = static_cast<ULONGLONG>(std::clamp(options.incoming_seconds, 1.f, 20.f) * 1000.f);
        const auto fade = std::min<ULONGLONG>(700, life / 2);
        const auto rows = static_cast<size_t>(std::clamp(options.incoming_rows, 1, 10));
        if (now < preview_until) {
            using GW::Constants::SkillID;
            static constexpr SkillID samples[] = {SkillID::Maelstrom, SkillID::Fireball, SkillID::Backfire, SkillID::Eviscerate, SkillID::Barrage,
                                                  SkillID::Lightning_Strike, SkillID::Flare, SkillID::Shatter_Hex, SkillID::Ignite_Arrows, SkillID::Power_Attack};
            hits.clear();
            for (size_t i = 0; i < rows; i++) {
                hits.push_back({samples[i % std::size(samples)], now});
            }
        }
        const float screen = display.y / 1080.f;
        const float scale = screen * std::clamp(options.incoming_size, 0.5f, 3.f);
        const float side = std::round(24.f * scale);
        ImVec2 at{std::round(display.x / 2.f + options.incoming_offset * screen), std::round(display.y * std::clamp(options.incoming_height, 0.f, 1.f))};
        size_t shown = 0;
        for (const auto& hit : hits) {
            const auto age = now - hit.time;
            if (age >= life || shown++ >= rows) {
                continue;
            }
            const int first = list->VtxBuffer.Size;
            const auto name = GameData::SkillName(hit.skill)->string();
            const float size = TextSizes::incoming * scale;
            const ImVec2 end{at.x + side + (options.incoming_names ? TextWidth(size, name.c_str()) + 36.f * scale : 0.f), at.y + side};
            // as the game's monitor does: the skill's description under the mouse, the row staying while it is read
            const bool hovered = ImGui::IsMouseHoveringRect(at, end, false);
            if (hovered) {
                SkillTooltip::Show(hit.skill, -1);
                std::scoped_lock lock(mutex);
                for (auto& kept : incoming) {
                    if (kept.skill == hit.skill) {
                        kept.time = now;
                    }
                }
            }
            if (const auto wash = Textures::FromAsset("gw2/inventory/header_brush.png"); options.incoming_backdrop && options.incoming_names && wash && *wash) {
                list->AddImage(*wash, at, end, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, 185));
            }
            SkillTile(list, hit.skill, at, side, IM_COL32(157, 73, 52, 235));
            if (options.incoming_names) {
                Text(list, size, {at.x + side + 5.f * scale, at.y + (side - size) / 2.f}, IM_COL32(255, 151, 123, 255), name.c_str());
            }
            // Fade the entire row together, including its text outline.
            if (!hovered && age > life - fade) {
                for (int i = first; i < list->VtxBuffer.Size; ++i) {
                    auto& color = list->VtxBuffer[i].col;
                    const auto alpha = static_cast<ImU32>((color >> 24) * (life - age) / fade);
                    color = (color & 0x00ffffffu) | (alpha << 24);
                }
            }
            at.y += (side + 3.f * scale) * (options.incoming_upward ? -1.f : 1.f);
        }
    }

    struct NativeMonitor {
        const wchar_t* label;
        uint32_t hidden_id = 0;
        bool logged = false;

        void Hide(bool hide)
        {
            const auto frame = GW::UI::GetFrameByLabel(label);
            if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed()) {
                hidden_id = 0;
                return;
            }
            if (hide && frame->IsVisible()) {
                if (!logged) {
                    Log::Log("Combat display: replacing %ls (frame hash %u)", label, frame->relation.frame_hash_id);
                    logged = true;
                }
                GW::UI::SetFrameVisible(frame, false);
                hidden_id = frame->frame_id;
            }
            else if (!hide && hidden_id) {
                if (frame->frame_id == hidden_id) {
                    GW::UI::SetFrameVisible(frame, true);
                }
                hidden_id = 0;
            }
        }
    };
    NativeMonitor player_monitor{L"SkillWarmup"}, target_monitor{L"SkillMonitor"}, damage_monitor{L"DamageMonitor"};
    GameFrame game_display{2044388929u};

    bool VisibleTreeRect(GW::UI::Frame* frame, ImVec2& min, ImVec2& max)
    {
        if (!frame) {
            return false;
        }
        bool any = false;
        if (frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible()) {
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            if (bottom_right.x > top_left.x && bottom_right.y > top_left.y) {
                min = {top_left.x, top_left.y};
                max = {bottom_right.x, bottom_right.y};
                any = true;
            }
        }
        for (auto& relation : frame->relation.children) {
            auto* child = relation.GetFrame();
            if (!child) {
                continue;
            }
            ImVec2 child_min{}, child_max{};
            if (VisibleTreeRect(child, child_min, child_max)) {
                if (!any) {
                    min = child_min;
                    max = child_max;
                    any = true;
                }
                else {
                    min.x = std::min(min.x, child_min.x);
                    min.y = std::min(min.y, child_min.y);
                    max.x = std::max(max.x, child_max.x);
                    max.y = std::max(max.y, child_max.y);
                }
            }
        }
        return any;
    }
} // namespace

void TargetFrame::Init()
{
    WorldSnapshot::Init();
    Settings::Register("Target Frame", &options);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kAgentSkillStartedCast, Message::kAgentSkillActivated, Message::kAgentSkillCancelled, Message::kAgentSkillInterrupted}) {
        GW::UI::RegisterUIMessageCallback(&cast_entry, message, OnWarmup, 0x8000);
    }
    CompanionWindow::RegisterPage("Target Frame", ICON_FA_CROSSHAIRS, "Your target's name, health and effects", [this] { DrawPage(); }, 13.f);
    CompanionWindow::RegisterPage("Damage Monitor", ICON_FA_HEART_BROKEN, "The skills that have just damaged you", [this] { DrawMonitorPage(); }, 13.5f);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValue>(&hook_entry, OnGenericValue, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValueTarget>(&hook_entry, OnGenericValueTarget, 0x8000);
}

void TargetFrame::Shutdown()
{
    WorldSnapshot::SetWanted(&options, false);
    GW::UI::RemoveUIMessageCallback(&cast_entry);
    player_monitor.Hide(false);
    target_monitor.Hide(false);
    damage_monitor.Hide(false);
    if (GW::Agents::GetTargetId()) {
        game_display.SetHidden(false);
    }
    GW::StoC::RemoveCallbacks(&hook_entry);
    std::scoped_lock lock(mutex);
    warmups.clear();
    incoming.clear();
    casting.clear();
    landed.clear();
    seen_elites.clear();
    target_name.reset();
    SkillTooltip::Shutdown();
}

std::optional<TargetFrame::ActiveCast> TargetFrame::CastFor(const uint32_t agent_id)
{
    std::scoped_lock lock(mutex);
    const auto it = warmups.find(agent_id);
    if (it == warmups.end()) {
        return std::nullopt;
    }
    const auto& cast = it->second;
    const auto now = GetTickCount64();
    if (CastExpired(cast, now)) {
        return std::nullopt;
    }
    if (cast.interrupted_at) {
        return ActiveCast{cast.skill, 1.f, 0.f, true};
    }
    const auto elapsed = static_cast<float>(now - cast.start) / 1000.f;
    return ActiveCast{cast.skill, elapsed / cast.seconds, cast.seconds - elapsed, false};
}

bool TargetFrame::UsedAnElite(const uint32_t agent_id)
{
    std::scoped_lock lock(mutex);
    return seen_elites.contains(agent_id);
}

void TargetFrame::Update(float)
{
    static GW::Constants::MapID map{};
    static GW::Constants::InstanceType type{};
    if (GW::Map::GetMapID() != map || GW::Map::GetInstanceType() != type) {
        map = GW::Map::GetMapID();
        type = GW::Map::GetInstanceType();
        std::scoped_lock lock(mutex);
        warmups.clear();
        incoming.clear();
        casting.clear();
        landed.clear();
        seen_elites.clear();
    }
    if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading) {
        player_monitor.Hide(options.player_cast);
        target_monitor.Hide(options.visible && options.target_cast);
        damage_monitor.Hide(options.incoming_skills);
        {
            std::scoped_lock lock(mutex);
            const auto now = GetTickCount64();
            std::erase_if(warmups, [now](const auto& pair) { return CastExpired(pair.second, now); });
            const auto life = static_cast<ULONGLONG>(std::clamp(options.incoming_seconds, 1.f, 20.f) * 1000.f);
            std::erase_if(incoming, [now, life](const Hit& hit) { return !options.incoming_skills || now - hit.time >= life; });
        }
        // without a target the game has nothing to show, so there is nothing to bring back either
        if (GW::Agents::GetTargetId()) {
            game_display.SetHidden(options.visible && options.hide_game_display);
        }
    }
}

void TargetFrame::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    const bool hide_game_display = options.visible && options.hide_game_display && GW::Agents::GetTargetId();
    WorldSnapshot::SetWanted(&options, hide_game_display);
    if (hide_game_display) {
        if (auto* world = WorldSnapshot::Take()) {
            if (auto* frame = game_display.Find()) {
                ImVec2 min{}, max{};
                if (VisibleTreeRect(frame, min, max)) {
                    min.x -= 2.f;
                    min.y -= 2.f;
                    max.x += 2.f;
                    max.y += 2.f;
                    const auto display = ImGui::GetIO().DisplaySize;
                    ImGui::GetBackgroundDrawList()->AddImage(world, min, max, {min.x / display.x, min.y / display.y}, {max.x / display.x, max.y / display.y});
                    static bool logged = false;
                    if (!logged) {
                        logged = true;
                        Log::Log("target display: patched world over %.0f,%.0f-%.0f,%.0f", min.x, min.y, max.x, max.y);
                    }
                }
            }
        }
    }
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    DrawPlayerSkills();
    if (!visible) {
        return;
    }
    const auto agent = GW::Agents::GetTarget();
    const auto target = agent ? agent->GetAsAgentLiving() : nullptr;
    if (!target) {
        return;
    }

    const auto encoded = GW::Agents::GetAgentEncName(target->agent_id);
    if (!encoded) {
        target_name.reset();
        target_encoded.clear();
    }
    else if (!target_name || target_encoded != encoded) {
        target_encoded = encoded;
        target_name = std::make_unique<EncString>(encoded);
    }

    const auto display = ImGui::GetIO().DisplaySize;
    const auto screen = display.y / 1080.f;
    const auto scale = screen * options.size;
    const auto width = std::floor(WIDTH * scale);

    std::vector<Shown> effects;
    if (options.show_effects) {
        if (!FromGame(target->agent_id, effects)) {
            effects = FromWatching(target);
        }
        std::ranges::stable_sort(effects, {}, &Shown::kind); // what helps first, then what harms
    }
    // square cells that touch: brief help on the first row, lasting help under it, what harms under that. A row keeps
    // its place while it is empty and is one line, so that nothing moves up or down as effects come and go.
    const auto cell = std::round(23.f * scale);
    int held[3] = {};
    for (const auto& effect : effects) {
        held[static_cast<int>(EffectIcon::RowOf(effect.kind, effect.total))]++;
    }
    const int rows = options.show_effects ? 3 : 0;
    const auto widest = static_cast<float>(std::max({held[0], held[1], held[2]})) * cell;
    const auto name_text = target_name ? target_name->string() : std::string();
    const auto elite = EliteOf(target, name_text);
    const bool boss = options.show_boss_art && GameData::IsBoss(target);
    const bool elite_line = options.show_elite_skill && elite != GW::Constants::SkillID::No_Skill;
    // the elite line's place is kept even while there is none: it can turn up mid-fight, and the effects must not move
    const auto effects_top = (options.show_elite_skill ? 54.f : 36.f) * scale;
    const auto cast_top = effects_top + static_cast<float>(rows) * cell + 3.f * scale;
    const auto height = options.target_cast ? cast_top + 26.f * scale : cast_top;
    const auto headroom = std::floor(HEADROOM * scale);

    ImGui::SetNextWindowPos({std::floor((display.x - width) / 2.f), std::floor(options.top * screen) - headroom}, options.docked ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    auto flags = WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    if (options.docked || options.lock_move) {
        flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs; // clicks go through to the game
    }
    if (ImGui::Begin("Target Frame", nullptr, flags)) {
        const auto corner = ImGui::GetCursorScreenPos();
        const ImVec2 origin{corner.x, corner.y + headroom};
        ImGui::Dummy({std::max(width + 80.f * scale, widest), height + headroom});
        const auto draw_list = ImGui::GetWindowDrawList();

        const auto enemy = target->allegiance == GW::Constants::Allegiance::Enemy;
        if (options.target_cast && (!options.player_cast || target->agent_id != GW::Agents::GetControlledCharacterId())) {
            DrawWarmup(draw_list, target->agent_id, {origin.x, origin.y + cast_top}, width, scale, enemy);
        }
        const auto neutral = target->allegiance == GW::Constants::Allegiance::Neutral;
        const auto name_color = enemy ? IM_COL32(232, 102, 94, 255) : neutral ? IM_COL32(238, 210, 96, 255) : IM_COL32(136, 214, 118, 255);
        const auto fill = enemy ? IM_COL32(178, 40, 30, 255) : neutral ? IM_COL32(210, 168, 40, 255) : IM_COL32(72, 166, 52, 255);
        const auto name_size = NAME_SIZE * scale;
        const auto level_size = LEVEL_SIZE * scale;
        // both stand on the same line, a few pixels above the bar
        const auto baseline = 11.7f * scale;
        constexpr float ascent = 0.809f; // of Trebuchet's size

        char level[8];
        snprintf(level, sizeof(level), "%u", static_cast<unsigned>(target->level));
        const auto level_width = TextWidth(level_size, level, Fonts::QuestBold());

        const ImVec2 bar_min{origin.x, origin.y + std::floor(BAR_TOP * scale)};
        const auto bar_height = std::floor(BAR_HEIGHT * scale);
        const auto health = std::clamp(target->hp, 0.f, 1.f);
        DrawBar(draw_list, bar_min, width, bar_height, health, fill);
        if (boss) {
            DrawBossMark(draw_list, origin, width, scale, elite);
        }

        // name and level go on top of the ring where they meet
        if (!name_text.empty()) {
            draw_list->PushClipRect({origin.x - 2.f, origin.y - 2.f}, {origin.x + width - level_width - 8.f * scale, origin.y + 20.f * scale}, true);
            Text(draw_list, name_size, {origin.x, origin.y + baseline - ascent * name_size}, name_color, name_text.c_str());
            draw_list->PopClipRect();
        }
        Text(draw_list, level_size, {origin.x + width - level_width - 3.f * scale, origin.y + baseline - ascent * level_size}, IM_COL32_WHITE, level, Fonts::QuestBold());

        // where Guild Wars 2 lists a champion's tricks: the elite skill they carry
        if (elite_line) {
            const auto size = TextSizes::targetElite * scale;
            const ImVec2 at{origin.x + 2.f * scale, origin.y + 34.f * scale};
            const auto skill_name = GameData::SkillName(elite)->string();
            const char* label = "Elite  \xe2\x80\xa2  ";
            Text(draw_list, size, at, IM_COL32(214, 208, 198, 255), label);
            const auto label_width = TextWidth(size, label);
            Text(draw_list, size, {at.x + label_width, at.y}, IM_COL32(250, 212, 122, 255), skill_name.c_str());
            if (ImGui::IsMouseHoveringRect(at, {at.x + label_width + TextWidth(size, skill_name.c_str()), at.y + size}, false)) {
                SkillTooltip::Show(elite, -1);
            }
        }

        // the share left sits in the middle of the bar, the health itself on the left if asked for and known
        const auto lettering = TextSizes::targetHealth * scale;
        const auto text_y = bar_min.y + (bar_height - lettering) / 2.f;
        char percent[8];
        snprintf(percent, sizeof(percent), "%.0f%%", std::ceil(health * 100.f));
        const auto percent_x = bar_min.x + (width - TextWidth(lettering, percent)) / 2.f;
        Text(draw_list, lettering, {percent_x, text_y}, IM_COL32(236, 188, 178, 255), percent);
        if (options.show_health_points) {
            if (const auto max_hp = GameData::MaxHp(target)) {
                char points[16];
                snprintf(points, sizeof(points), "%.0f", std::ceil(health * static_cast<float>(max_hp)));
                Text(draw_list, lettering, {bar_min.x + 5.f * scale, text_y}, IM_COL32(244, 212, 204, 230), points);
            }
        }

        int placed[3] = {};
        for (const auto& effect : effects) {
            const auto group = static_cast<int>(EffectIcon::RowOf(effect.kind, effect.total));
            const int at = placed[group]++;
            const ImVec2 min{std::round(origin.x + static_cast<float>(at) * cell), std::round(origin.y + effects_top + static_cast<float>(group) * cell)};
            const ImVec2 max{min.x + cell, min.y + cell};
            DrawEffect(draw_list, effect, min, max);
            if (ImGui::IsMouseHoveringRect(min, max, false)) {
                SkillTooltip::Show(effect.skill, effect.rank, effect.remaining);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

void TargetFrame::DrawMonitorPage()
{
    using namespace GwUi;
    preview_until = GetTickCount64() + 300;
    BeginCard("Damage monitor", ICON_FA_HEART_BROKEN);
    Toggle("Show it", &options.incoming_skills, "The skills the game reports damaging you, in place of the game's own damage monitor. Off brings the game's back.");
    Note("Sample rows are on screen while this page is open.");
    EndCard();
    if (!options.incoming_skills) {
        preview_until = 0;
        return;
    }
    BeginCard("Place and size", ICON_FA_ARROWS_ALT);
    SliderFloat("Left or right of centre", &options.incoming_offset, -900.f, 900.f, "%.0f px", "Below zero is left of the middle of the screen.");
    float height = options.incoming_height * 100.f;
    if (SliderFloat("Down from the top", &height, 5.f, 95.f, "%.0f%%")) {
        options.incoming_height = height / 100.f;
    }
    SliderFloat("Size", &options.incoming_size, 0.6f, 2.5f, "%.2f");
    Toggle("Stack upwards", &options.incoming_upward, "Older rows move up instead of down.");
    EndCard();
    BeginCard("Rows", ICON_FA_LIST);
    SliderInt("Most at once", &options.incoming_rows, 1, 10);
    SliderFloat("How long each stays", &options.incoming_seconds, 1.f, 15.f, "%.1f s");
    Toggle("Skill names", &options.incoming_names, "Off leaves the icons alone.");
    if (options.incoming_names) {
        Toggle("Backdrop behind the name", &options.incoming_backdrop);
    }
    EndCard();
    if (Button(ICON_FA_UNDO "  Back to where it was")) {
        const TargetFrame::Options standard;
        options.incoming_offset = standard.incoming_offset;
        options.incoming_height = standard.incoming_height;
        options.incoming_size = standard.incoming_size;
        options.incoming_rows = standard.incoming_rows;
        options.incoming_seconds = standard.incoming_seconds;
        options.incoming_upward = standard.incoming_upward;
        options.incoming_names = standard.incoming_names;
        options.incoming_backdrop = standard.incoming_backdrop;
    }
}

void TargetFrame::DrawPage()
{
    using namespace GwUi;
    BeginCard("Target frame", ICON_FA_CROSSHAIRS);
    Toggle("Show the target frame", &options.visible);
    Toggle("Keep it at the top, in the middle", &options.docked, "Where Guild Wars 2 has it. Switch off to drag it anywhere.");
    if (options.docked) {
        SliderFloat("Distance from the top", &options.top, 0.f, 400.f, "%.0f px");
    }
    else {
        Toggle("Lock position", &options.lock_move, "Drag the frame to move it.");
    }
    SliderFloat("Size", &options.size, 0.7f, 2.f, "%.2f");
    Toggle("Boss mark", &options.show_boss_art, "The spiked ring over bosses.");
    Toggle("Elite skill", &options.show_elite_skill, "Under the bar: the elite a boss is known to carry, or one you have seen the target use.");
    Toggle("Hide the game's own target bar", &options.hide_game_display, "Takes the original off the screen while this frame is switched on.");
    Toggle("Health in numbers", &options.show_health_points, "Only where the game lets the companion know a maximum.");
    EndCard();

    BeginCard("Casting", ICON_FA_MAGIC);
    Toggle("Target cast bar", &options.target_cast, "Show the current skill below the target's effects.");
    Toggle("Your cast bar", &options.player_cast);
    if (options.player_cast) {
        SliderFloat("Height above action bar", &options.cast_raise, 32.f, 300.f, "%.0f px");
    }
    EndCard();

    BeginCard("Effects", ICON_FA_MAGIC);
    Toggle("Effects under the bar", &options.show_effects);
    Toggle("Name hexes and enchantments on others", &options.watch_casts,
           "The game does not list them on other people. This learns them by watching skills land, so only what it has seen is shown. Never in PvP.");
    EndCard();
}
