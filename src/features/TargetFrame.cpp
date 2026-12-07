#include "../core/Common.h"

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
#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "TargetFrame.h"

namespace ValueID = GW::Packet::StoC::GenericValueID;

namespace {
    TargetFrame::Options options;

    // measured from Guild Wars 2 at 1080p
    constexpr float WIDTH = 252.f;
    constexpr float BAR_TOP = 16.f;
    constexpr float BAR_HEIGHT = 14.f;
    constexpr float NAME_SIZE = 14.5f;
    constexpr float LEVEL_SIZE = 14.f;
    constexpr float OVERHANG = 1.1f; // the painted track runs a little past the bar before it has faded out

    enum class Kind { Boon, Weapon, Hex, Condition };

    struct Shown {
        GW::Constants::SkillID skill = GW::Constants::SkillID::No_Skill; // none: only the kind is known
        Kind kind = Kind::Boon;
        float remaining = 0.f; // 0 when there is no timer to show
        const char* unnamed = nullptr;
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
    };

    std::mutex mutex;
    std::map<uint32_t, Cast> casting;                // by caster
    std::map<uint32_t, std::vector<Tracked>> landed; // by the one it is on
    GW::HookEntry hook_entry;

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
        const auto attribute = static_cast<uint32_t>(skill->attribute);
        if (attribute < 45) {
            if (const auto attributes = GW::PartyMgr::GetAgentAttributes(caster)) {
                rank = static_cast<float>(attributes[attribute].level);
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
        list.push_back({skill_id, kind, GetTickCount64(), std::round(duration), exact});
    }

    // a: who is casting, b: on whom
    void OnCastStarted(const uint32_t value_id, const uint32_t caster, const uint32_t victim, const uint32_t skill_id)
    {
        if (!skill_id || !Watching()) {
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
            case ValueID::skill_activated:
            case ValueID::instant_skill_activated:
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

    // What the game's flags say, filled in with the names learned from casts
    std::vector<Shown> FromWatching(const GW::AgentLiving* agent)
    {
        std::vector<Shown> shown;
        const auto condition = [&shown](const GW::Constants::SkillID skill) { shown.push_back({skill, Kind::Condition}); };
        const auto before = shown.size();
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
        if (agent->GetIsConditioned() && shown.size() == before) {
            shown.push_back({GW::Constants::SkillID::No_Skill, Kind::Condition, 0.f, "A condition: blind, burning, dazed, disease or weakness"});
        }

        const auto now = GetTickCount64();
        std::scoped_lock lock(mutex);
        const auto found = landed.find(agent->agent_id);
        bool hex = false, boon = false, weapon = false;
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
                shown.push_back({entry.skill, entry.kind, remaining});
                hex |= entry.kind == Kind::Hex;
                boon |= entry.kind == Kind::Boon;
                weapon |= entry.kind == Kind::Weapon;
            }
        }
        // flagged, but nothing seen landing: say what kind, at least
        if (!hex && (agent->GetIsHexed() || agent->GetIsDegenHexed())) {
            shown.push_back({GW::Constants::SkillID::No_Skill, Kind::Hex, 0.f, "Hexed"});
        }
        if (!boon && agent->GetIsEnchanted()) {
            shown.push_back({GW::Constants::SkillID::No_Skill, Kind::Boon, 0.f, "Enchanted"});
        }
        if (!weapon && agent->GetIsWeaponSpelled()) {
            shown.push_back({GW::Constants::SkillID::No_Skill, Kind::Weapon, 0.f, "Under a weapon spell"});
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
                shown.push_back({effect.skill_id, kind, remaining});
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

    // One effect in Guild Wars 2's shapes: what helps points upwards like a pennant, what harms downwards like a shield
    void DrawEffect(ImDrawList* draw_list, const Shown& effect, const ImVec2& min, const ImVec2& max, const float scale)
    {
        const auto w = max.x - min.x;
        const auto h = max.y - min.y;
        const bool helps = effect.kind == Kind::Boon || effect.kind == Kind::Weapon;
        const ImVec2 up[5] = {{min.x + w / 2.f, min.y}, {max.x, min.y + h * 0.2f}, {max.x, max.y}, {min.x, max.y}, {min.x, min.y + h * 0.2f}};
        const ImVec2 down[5] = {{min.x, min.y}, {max.x, min.y}, {max.x, min.y + h * 0.8f}, {min.x + w / 2.f, max.y}, {min.x, min.y + h * 0.8f}};
        const auto shape = helps ? up : down;
        const auto edge = effect.kind == Kind::Boon     ? IM_COL32(255, 218, 120, 255)
                          : effect.kind == Kind::Weapon ? IM_COL32(110, 220, 220, 255)
                          : effect.kind == Kind::Hex    ? IM_COL32(205, 130, 250, 255)
                                                        : IM_COL32(240, 236, 232, 255);
        const auto icon = effect.skill != GW::Constants::SkillID::No_Skill ? GameData::SkillIcon(effect.skill) : nullptr;
        draw_list->AddPolyline(shape, 5, IM_COL32(0, 0, 0, 230), ImDrawFlags_Closed, 3.5f * scale);
        if (icon && *icon) {
            // the skill's picture, cut to the shape
            draw_list->PushTexture(ImTextureRef(reinterpret_cast<ImTextureID>(*icon)));
            draw_list->PrimReserve(9, 5);
            const auto base = draw_list->_VtxCurrentIdx;
            for (int i = 0; i < 5; i++) {
                draw_list->PrimWriteVtx(shape[i], {(shape[i].x - min.x) / w, (shape[i].y - min.y) / h}, IM_COL32_WHITE);
            }
            for (int i = 1; i < 4; i++) {
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + i + 1));
            }
            draw_list->PopTexture();
        }
        else {
            const auto fill = effect.kind == Kind::Hex ? IM_COL32(86, 40, 110, 245) : effect.kind == Kind::Condition ? IM_COL32(120, 36, 30, 245) : effect.kind == Kind::Weapon ? IM_COL32(24, 100, 110, 245) : IM_COL32(120, 90, 30, 245);
            draw_list->AddConvexPolyFilled(shape, 5, fill);
            Text(draw_list, 15.f * scale, {min.x + (w - TextWidth(15.f * scale, "?")) / 2.f, min.y + h / 2.f - 8.f * scale}, IM_COL32_WHITE, "?");
        }
        draw_list->AddPolyline(shape, 5, edge, ImDrawFlags_Closed, std::max(1.f, 1.4f * scale));
        if (effect.remaining > 0.f && effect.remaining < 100000.f) {
            char text[12];
            if (effect.remaining >= 60.f) {
                snprintf(text, sizeof(text), "%.0fm", std::floor(effect.remaining / 60.f));
            }
            else {
                snprintf(text, sizeof(text), "%.0f", std::ceil(effect.remaining));
            }
            const auto size = 13.f * scale;
            Text(draw_list, size, {min.x + (w - TextWidth(size, text)) / 2.f, max.y - size - (helps ? 0.f : h * 0.1f)}, IM_COL32_WHITE, text);
        }
    }

    std::unique_ptr<EncString> target_name;
    std::wstring target_encoded;

    // ---- finding the game's own target display, so that it can be put away ----
    // Writes to the log which frames appear when something is first targeted.

    std::set<uint32_t> frames_without_target;
    clock_t next_look = 0;
    clock_t target_since = 0;
    int probes_left = 2;

    void ProbeGameTargetDisplay()
    {
        if (probes_left <= 0 || clock() < next_look) {
            return;
        }
        next_look = clock() + CLOCKS_PER_SEC / 2;
        const bool targeting = GW::Agents::GetTargetId() != 0;
        if (targeting && !target_since) {
            target_since = clock();
            return;
        }
        std::set<uint32_t> visible_now;
        const auto root = GW::UI::GetRootFrame();
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && frame->IsVisible()) {
                visible_now.insert(id);
            }
        }
        if (!targeting) {
            target_since = 0;
            frames_without_target = std::move(visible_now);
            return;
        }
        if (frames_without_target.empty()) {
            return; // wait until we have seen the screen without a target
        }
        probes_left--;
        if (const auto window = GW::UI::GetWindowPosition(GW::UI::WindowID_TargetDisplay)) {
            Log::Log("target probe: target display window state 0x%X p1=%.0f,%.0f p2=%.0f,%.0f", window->state, window->p1.x, window->p1.y, window->p2.x, window->p2.y);
        }
        int lines = 0;
        for (const auto id : visible_now) {
            if (frames_without_target.contains(id) || lines >= 40) {
                continue;
            }
            const auto frame = GW::UI::GetFrameById(id);
            const auto top_left = frame->position.GetTopLeftOnScreen(root);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(root);
            lines++;
            // with the frames it sits inside, since the named one is usually further up
            std::string above;
            auto parent = frame->relation.parent ? frame->relation.GetParent() : nullptr;
            for (int depth = 0; parent && depth < 4; depth++) {
                above += std::format(" <{} hash={}", parent->frame_id, parent->relation.frame_hash_id);
                parent = parent->relation.parent ? parent->relation.GetParent() : nullptr;
            }
            Log::Log("target probe: frame %u offset=0x%X hash=%u template=%u rect=%.0f,%.0f-%.0f,%.0f%s", id, frame->child_offset_id, frame->relation.frame_hash_id, frame->template_type, top_left.x, top_left.y, bottom_right.x, bottom_right.y, above.c_str());
        }
        frames_without_target.clear();
    }
} // namespace

void TargetFrame::Init()
{
    Settings::Register("Target Frame", &options);
    CompanionWindow::RegisterPage("Target Frame", ICON_FA_CROSSHAIRS, "Your target's name, health and effects", [this] { DrawPage(); }, 13.f);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValue>(&hook_entry, OnGenericValue, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValueTarget>(&hook_entry, OnGenericValueTarget, 0x8000);
}

void TargetFrame::Shutdown()
{
    GW::StoC::RemoveCallbacks(&hook_entry);
    std::scoped_lock lock(mutex);
    casting.clear();
    landed.clear();
    target_name.reset();
}

void TargetFrame::Update(float)
{
    static GW::Constants::MapID map{};
    static GW::Constants::InstanceType type{};
    if (GW::Map::GetMapID() != map || GW::Map::GetInstanceType() != type) {
        map = GW::Map::GetMapID();
        type = GW::Map::GetInstanceType();
        std::scoped_lock lock(mutex);
        casting.clear();
        landed.clear();
    }
    if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading) {
        ProbeGameTargetDisplay();
    }
}

void TargetFrame::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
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
    const auto icon_width = 20.f * scale;
    const auto icon_height = 21.f * scale;
    const auto gap = 1.5f * scale;
    const auto per_row = std::max(1, static_cast<int>((width + gap) / (icon_width + gap)));
    const auto rows = (static_cast<int>(effects.size()) + per_row - 1) / per_row;
    const auto height = 34.f * scale + (rows ? 4.f * scale + static_cast<float>(rows) * (icon_height + 3.f * scale) : 0.f);

    if (options.docked) {
        ImGui::SetNextWindowPos({std::floor((display.x - width) / 2.f), std::floor(options.top * screen)}, ImGuiCond_Always);
    }
    else {
        ImGui::SetNextWindowPos({std::floor((display.x - width) / 2.f), std::floor(options.top * screen)}, ImGuiCond_FirstUseEver);
    }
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
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy({width * OVERHANG, height});
        const auto draw_list = ImGui::GetWindowDrawList();

        const auto enemy = target->allegiance == GW::Constants::Allegiance::Enemy;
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
        if (target_name) {
            const auto& name = target_name->string();
            draw_list->PushClipRect({origin.x - 2.f, origin.y - 2.f}, {origin.x + width - level_width - 8.f * scale, origin.y + 20.f * scale}, true);
            Text(draw_list, name_size, {origin.x, origin.y + baseline - ascent * name_size}, name_color, name.c_str());
            draw_list->PopClipRect();
        }
        Text(draw_list, level_size, {origin.x + width - level_width - 3.f * scale, origin.y + baseline - ascent * level_size}, IM_COL32_WHITE, level, Fonts::QuestBold());

        const ImVec2 bar_min{origin.x, origin.y + std::floor(BAR_TOP * scale)};
        const auto bar_height = std::floor(BAR_HEIGHT * scale);
        const auto health = std::clamp(target->hp, 0.f, 1.f);
        DrawBar(draw_list, bar_min, width, bar_height, health, fill);

        // the share left sits in the middle of the bar, the health itself on the left if asked for and known
        const auto lettering = NAME_SIZE * scale;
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

        for (size_t i = 0; i < effects.size(); i++) {
            const auto column = static_cast<float>(static_cast<int>(i) % per_row);
            const auto row = static_cast<float>(static_cast<int>(i) / per_row);
            const ImVec2 min{origin.x + column * (icon_width + gap), origin.y + 35.f * scale + row * (icon_height + 3.f * scale)};
            const ImVec2 max{min.x + icon_width, min.y + icon_height};
            DrawEffect(draw_list, effects[i], min, max, scale);
            if (ImGui::IsMouseHoveringRect(min, max, false)) {
                const auto& effect = effects[i];
                const auto name = effect.unnamed ? std::string(effect.unnamed) : GameData::SkillName(effect.skill)->string();
                if (!name.empty()) {
                    GwUi::PushTheme();
                    ImGui::SetTooltip("%s", name.c_str());
                    GwUi::PopTheme();
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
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
    Toggle("Health in numbers", &options.show_health_points, "Only where the game lets the companion know a maximum.");
    EndCard();

    BeginCard("Effects", ICON_FA_MAGIC);
    Toggle("Effects under the bar", &options.show_effects);
    Toggle("Name hexes and enchantments on others", &options.watch_casts,
           "The game only says that someone is hexed or enchanted. This names them by watching skills land, so it knows only what it has seen. Never in PvP.");
    EndCard();
}
