#include "../core/Common.h"
#include "Nameplates.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>
#include <deque>
#include <set>

#include "../core/GameData.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/WorldView.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "../ui/TextSizes.h"
#include "MenuBar.h"
#include "MissionMap.h"
#include "TargetFrame.h"

struct EnemyNameLess {
    bool operator()(const std::string& a, const std::string& b) const
    {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    }
};

struct NameplateOptions {
    bool enabled = true;
    bool replace_native = true;
    bool show_casts = true;
    bool show_percent = true;
    bool show_level = true;
    bool stack = true;
    bool damage_cutaway = true;
    bool click_to_target = true;
    float width = 134.f;
    float health_height = 11.f;
    float scale = 1.f;
    float range = 1600.f;
    Colors::SettingColor enemy = IM_COL32(178, 52, 48, 255);
    Colors::SettingColor caster = IM_COL32(146, 83, 190, 255);
    Colors::SettingColor boss = IM_COL32(197, 116, 49, 255);
    bool show_allies = true;
    bool replace_allies = true;
    bool injured_only = true;
    float ally_scale = .76f;
    Colors::SettingColor ally = IM_COL32(77, 158, 95, 255);
    Colors::SettingColor hero = IM_COL32(66, 144, 212, 255);
    int caster_mode = 0;
    std::map<std::string, Colors::SettingColor, EnemyNameLess> enemy_colors;
};

namespace {
    NameplateOptions options;

    std::mutex tags_mutex;
    std::set<uint32_t> suppressed;
    std::set<uint32_t> intercepted;
    std::map<uint32_t, const GW::Agent*> owned_name_flags;
    std::atomic<uint32_t> map_generation = 0;
    GW::HookEntry native_entry;
    GW::Constants::MapID native_map{};
    std::map<std::wstring, EncString, std::less<>> names;
    std::map<std::wstring, EncString, std::less<>> english_names;

    // Match whole NPC names. A caster profession alone doesn't tell us its skill bar.
    constexpr std::string_view priority_casters[] = {
        "Burning Spirit", "Charr Flameshielder", "Chill of Darkness", "Duncan the Black",
        "Fendi Nin", "Jade Brotherhood Mage", "Khabuus", "Margonite Anur Su",
        "Mindblade Spectre", "Mursaat Elementalist", "Roaring Ether", "Shiro'ken Elementalist",
        "Stone Summit Dominator", "Stone Summit Warder", "Terrorweb Dryder", "The Fury",
        "Tortureweb Dryder"
    };

    const std::string& EnemyKey(const wchar_t* encoded)
    {
        if (GW::UI::GetTextLanguage() == GW::Constants::Language::English) {
            return names.try_emplace(encoded, encoded).first->second.string();
        }
        auto [it, added] = english_names.try_emplace(encoded, encoded);
        if (added) {
            it->second.language(GW::Constants::Language::English);
        }
        return it->second.string();
    }

    bool CanShow()
    {
        const auto area = GW::Map::GetCurrentMapInfo();
        return (options.enabled || options.show_allies) && area && !area->GetIsPvP() &&
               GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable &&
               GW::Map::GetIsMapLoaded() && !GW::Map::GetIsInCinematic() &&
               !GW::UI::GetIsWorldMapShowing() && GW::UI::GetIsUIDrawn();
    }

    enum class Side { Other, Enemy, Ally };

    Side SideOf(const GW::AgentLiving& agent, uint32_t self)
    {
        using GW::Constants::Allegiance;
        switch (agent.allegiance) {
            case Allegiance::Enemy:
                return Side::Enemy;
            case Allegiance::Ally_NonAttackable:
            case Allegiance::Spirit_Pet:
            case Allegiance::Minion:
                return self && agent.agent_id != self ? Side::Ally : Side::Other;
            default:
                return Side::Other;
        }
    }

    // Hide the native ally mesh even at full health, when our plate deliberately disappears.
    struct NativeFilter {
        uint32_t self = 0;
        bool enemies = false;
        bool allies = false;

        bool operator==(const NativeFilter&) const = default;

        bool Covers(const GW::Agent* agent) const
        {
            const auto* living = agent ? agent->GetAsAgentLiving() : nullptr;
            if (!living) {
                return false;
            }
            const auto side = SideOf(*living, self);
            return (enemies && side == Side::Enemy) || (allies && side == Side::Ally);
        }
    };

    NativeFilter CurrentFilter()
    {
        if (!CanShow()) {
            return {};
        }
        return {GW::Agents::GetControlledCharacterId(), options.enabled && options.replace_native,
                options.show_allies && options.replace_allies};
    }

    // AvChar submits a world-space health mesh and, for the evaluated target, an arrow.
    // The member function receives the embedded mesh in ECX and three stack arguments.
    // Reserve EDX so the x86 fastcall adapter preserves that thiscall stack layout.
    using DrawOverhead = void(__fastcall*)(void*, void*, const void*, uint32_t, void*);
    DrawOverhead draw_overhead = nullptr;
    DrawOverhead original_overhead = nullptr;
    std::atomic<NativeFilter> replace_overheads{NativeFilter{}};

    void __fastcall OnDrawOverhead(void* mesh, void* unused, const void* position, uint32_t flags, void* queue)
    {
        GW::Hook::EnterHook();
        const auto* agent = reinterpret_cast<const GW::Agent*>(reinterpret_cast<uintptr_t>(mesh) - offsetof(GW::AgentLiving, h0160));
        if (!replace_overheads.load(std::memory_order_relaxed).Covers(agent)) {
            original_overhead(mesh, unused, position, flags, queue);
        }
        GW::Hook::LeaveHook();
    }

    void InstallOverheadHook()
    {
        // Require both the caller's AgentLiving + 0x160 and the callee's 0x190
        // highlight mask. Leave the native renderer alone on unknown client builds.
        static_assert(offsetof(GW::AgentLiving, h0160) == 0x160);
        const auto site = GW::Scanner::Find(
            "\x8d\x8f\x60\x01\x00\x00\xff\x75\x10\x89\x45\xec\x8b\x43\x04\x89\x45\xf0"
            "\x8b\x43\x08\x89\x45\xf4\x8d\x45\xec\xd9\x45\xf4\xd8\x67\x40\x56\x50\xd9\x5d\xf4\xe8",
            "xxxxxxxxxxxxxxxxxx" "xxxxxxxxxxxxxxxxxxxxx");
        const auto address = site ? GW::Scanner::FunctionFromNearCall(site + 38) : 0;
        constexpr char prologue[] = "\x55\x8b\xec\x83\xec\x64\x53\x56\x57\x8b\xf9\xe8";
        constexpr char mask[] = "\x8b\x75\x0c\xba\x00\x00\x00\x00\x81\xe6\x90\x01\x00\x00";
        if (!address || !GW::Scanner::IsValidPtr(address + 30, GW::Section_TEXT) ||
            memcmp(reinterpret_cast<const void*>(address), prologue, sizeof(prologue) - 1) ||
            memcmp(reinterpret_cast<const void*>(address + 16), mask, sizeof(mask) - 1)) {
            Log::Log("nameplates: unknown overhead renderer, keeping native bars");
            return;
        }
        draw_overhead = reinterpret_cast<DrawOverhead>(address);
        if (GW::Hook::CreateHook(&draw_overhead, OnDrawOverhead, &original_overhead) != 0) {
            draw_overhead = nullptr;
            Log::Log("nameplates: could not install overhead renderer hook");
            return;
        }
        GW::Hook::EnableHooks(draw_overhead);
        Log::Log("nameplates: native overhead renderer hook installed");
    }

    // True when this call first took ownership of the agent's disabled flag.
    bool DisableNativeTag(GW::Agent& agent)
    {
        auto it = owned_name_flags.find(agent.agent_id);
        if (it != owned_name_flags.end() && it->second != &agent) {
            owned_name_flags.erase(it);
            it = owned_name_flags.end();
        }
        if (agent.name_properties & GW::NameTagFlags_Disabled) {
            return false;
        }
        const bool owned = it != owned_name_flags.end();
        if (!owned) {
            owned_name_flags[agent.agent_id] = &agent;
        }
        agent.name_properties = static_cast<GW::NameTagFlags>(agent.name_properties | GW::NameTagFlags_Disabled);
        return !owned;
    }

    void RestoreNativeTagFlag(const uint32_t id)
    {
        const auto it = owned_name_flags.find(id);
        if (it == owned_name_flags.end()) {
            return;
        }
        if (const auto agent = GW::Agents::GetAgentByID(id); agent && agent == it->second) {
            agent->name_properties = static_cast<GW::NameTagFlags>(agent->name_properties & ~GW::NameTagFlags_Disabled);
        }
        owned_name_flags.erase(it);
    }

    void OnNativeTag(GW::HookStatus* status, GW::UI::UIMessage message, void* data, void*)
    {
        if (message == GW::UI::UIMessage::kMapLoaded) {
            std::scoped_lock lock(tags_mutex);
            suppressed.clear();
            intercepted.clear();
            owned_name_flags.clear();
            ++map_generation;
            return;
        }
        if (message == GW::UI::UIMessage::kAgentDestroy) {
            const auto id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
            std::scoped_lock lock(tags_mutex);
            owned_name_flags.erase(id);
            suppressed.erase(id);
            intercepted.erase(id);
            return;
        }
        if (!data) {
            return;
        }
        const auto id = static_cast<const GW::UI::AgentNameTagInfo*>(data)->agent_id;
        if (const auto agent = GW::Agents::GetAgentByID(id); CurrentFilter().Covers(agent)) {
            std::scoped_lock lock(tags_mutex);
            DisableNativeTag(*agent);
            intercepted.insert(id);
            status->blocked = true;
        }
    }

    bool WantsPlate(const GW::AgentLiving& agent, Side side, const float distance_sq, const float range_sq)
    {
        if (!agent.GetIsAlive() || agent.GetIsDeadByTypeMap() || distance_sq > range_sq) {
            return false;
        }
        return (side == Side::Enemy && options.enabled) ||
               (side == Side::Ally && options.show_allies && (!options.injured_only || agent.hp < 1.f));
    }

    ImU32 HealthColor(const GW::AgentLiving& agent, Side side, const GW::PartyInfo* party, const std::string& key)
    {
        if (side == Side::Ally) {
            if (party && party->heroes.valid()) {
                for (const auto& hero : party->heroes) {
                    if (hero.agent_id == agent.agent_id) {
                        return options.hero.value;
                    }
                }
            }
            return options.ally.value;
        }
        if (const auto it = options.enemy_colors.find(key); it != options.enemy_colors.end()) {
            return it->second.value;
        }
        const auto normal = agent.GetHasBossGlow() ? options.boss.value : options.enemy.value;
        if (options.caster_mode != 1) {
            return options.caster_mode == 0 && std::ranges::binary_search(priority_casters, std::string_view(key))
                       ? options.caster.value : normal;
        }
        using GW::Constants::Profession;
        switch (static_cast<Profession>(agent.primary)) {
            case Profession::Mesmer:
            case Profession::Elementalist:
            case Profession::Necromancer:
            case Profession::Ritualist:
                return options.caster.value;
            default:
                return normal;
        }
    }

    struct HealthTrail {
        struct Loss {
            ULONGLONG time;
            float amount;
        };
        std::deque<Loss> losses;
        float health = 0.f;
        ULONGLONG seen = 0;
        float flash = 0.f;

        float Update(float current, ULONGLONG now)
        {
            if (!seen || now - seen > 900 || current > health) {
                losses.clear();
            }
            else if (current < health) {
                // Coalesce tiny drain updates without ever restarting an older hit's hold.
                if (losses.empty() || now - losses.back().time >= 32) {
                    losses.push_back({now, 0.f});
                }
                losses.back().amount += health - current;
            }
            seen = now;
            health = current;
            while (!losses.empty() && now - losses.front().time >= 540) {
                losses.pop_front();
            }
            float end = current;
            flash = 0.f;
            for (const auto& loss : losses) {
                const float age = static_cast<float>(now - loss.time);
                const float remaining = std::min(1.f, (540.f - age) / 410.f);
                end += loss.amount * remaining * remaining;
                const float pulse = std::max(0.f, 1.f - age / 145.f);
                flash = std::max(flash, std::min(1.f, loss.amount * 32.f) * pulse * pulse);
            }
            return std::min(end, 1.f);
        }
    };

    std::map<uint32_t, HealthTrail> health_trails;

    struct Plate {
        uint32_t id;
        ImVec2 anchor;
        float distance_sq;
        float health;
        float recent_health;
        float flash;
        ImU32 color;
        unsigned level;
        bool target;
        bool ally;
        bool boss;
        std::optional<TargetFrame::ActiveCast> cast;
        const std::string* name;
    };

    struct Bounds {
        ImVec2 min, max;

        bool Contains(const ImVec2& p) const
        {
            return p.x >= min.x && p.x < max.x && p.y >= min.y && p.y < max.y;
        }

        bool Overlaps(const Bounds& other) const
        {
            return min.x < other.max.x && max.x > other.min.x && min.y < other.max.y && max.y > other.min.y;
        }
    };

    struct HitArea {
        Bounds box;
        uint32_t id;
    };

    // The WndProc needs the last painted positions, including any stacking offsets.
    std::mutex hit_mutex;
    std::vector<HitArea> hit_areas;
    ULONGLONG painted_at = 0;
    uint32_t painted_generation = 0;

    bool OverMapOrMenu(const ImVec2& point)
    {
        return MissionMap::Contains(point) || MenuBar::PopupContains(point);
    }

    void Lettering(ImDrawList* list, ImFont* font, float size, ImVec2 at, float width, ImU32 color, const std::string& words)
    {
        list->PushClipRect({at.x - 1.f, at.y - 1.f}, {at.x + width, at.y + size + 2.f}, true);
        list->AddText(font, size, {at.x + 1.f, at.y + 1.f}, IM_COL32(0, 0, 0, 245), words.c_str());
        list->AddText(font, size, at, color, words.c_str());
        list->PopClipRect();
    }

    void Meter(ImDrawList* list, ImVec2 min, ImVec2 max, float fraction, ImU32 fill,
               float recent_health = 0.f, bool textured = false, float flash = 0.f)
    {
        static IDirect3DTexture9** fill_texture = nullptr;
        static IDirect3DTexture9** track_texture = nullptr;
        if (!fill_texture) {
            fill_texture = Textures::FromAsset("gw2/target/fill.png");
            track_texture = Textures::FromAsset("gw2/target/track.png");
        }
        const auto width = max.x - min.x;
        const ImU32 shadow = IM_COL32(11, 9, 9, 235);
        const ImU32 edge = IM_COL32(11, 9, 9, 0);
        const ImVec2 seam{min.x + width * 0.84f, max.y};
        list->AddRectFilled(min, seam, shadow);
        list->AddRectFilledMultiColor({seam.x, min.y}, max, shadow, edge, edge, shadow);
        if (textured && track_texture && *track_texture) {
            list->AddImage(*track_texture, min, max);
        }
        if (recent_health > fraction) {
            // A straight, white edge meets the health fill cleanly; Guild Wars 2 shows recent loss this way.
            const auto start = min.x + fraction * width;
            const auto end = min.x + recent_health * width;
            list->AddRectFilled({start, min.y}, {end, max.y}, IM_COL32(255, 255, 255, 226 + static_cast<int>(29.f * flash)));
        }
        if (fraction > 0.f) {
            const auto tip = min.x + fraction * width;
            if (textured && fill_texture && *fill_texture) {
                list->AddImage(*fill_texture, min, {tip, max.y}, {0.f, 0.f}, {fraction, 1.f}, fill);
            }
            else {
                list->AddRectFilled(min, {tip, max.y}, fill);
            }
            if (flash > 0.f) {
                const auto light = IM_COL32(255, 245, 220, static_cast<int>(160.f * flash));
                const auto clear = IM_COL32(255, 245, 220, 0);
                list->AddRectFilledMultiColor({std::max(min.x, tip - width * .13f), min.y},
                                              {tip, max.y}, clear, light, light, clear);
            }
        }
    }

    void StackAbove(Bounds& box, const std::vector<Bounds>& occupied, const float gap)
    {
        const float height = box.max.y - box.min.y;
        // Moving up clears at least one plate per pass, but can encounter a plate
        // that was already checked farther up the screen.
        for (size_t step = 0; step < occupied.size(); ++step) {
            bool moved = false;
            for (const auto& other : occupied) {
                if (box.Overlaps(other)) {
                    box.max.y = other.min.y - gap;
                    box.min.y = box.max.y - height;
                    moved = true;
                }
            }
            if (!moved) {
                break;
            }
        }
    }

    struct Layout {
        float scale, name, health, cast, percent;
    };

    struct PlateLayout {
        ImFont* font;
        float width, height, name_width, name_y, health_y, cast_y;
        std::string level, percent;
    };

    PlateLayout MeasurePlate(const Plate& plate, const Layout& size)
    {
        PlateLayout layout{};
        layout.font = plate.target ? Fonts::QuestBold() : Fonts::Quest();
        layout.width = options.width * size.scale;
        layout.name_y = plate.target ? 12.f * size.scale : 0.f;
        layout.level = !plate.ally && options.show_level && plate.level ? std::to_string(plate.level) : std::string{};
        const auto level_width = layout.level.empty() ? 0.f :
            layout.font->CalcTextSizeA(size.name, FLT_MAX, 0.f, layout.level.c_str()).x + 5.f * size.scale;
        const auto badge = plate.boss ? 10.f * size.scale : 0.f;
        const auto title_width = layout.font->CalcTextSizeA(size.name, FLT_MAX, 0.f, plate.name->c_str()).x;
        layout.name_width = std::min(layout.width - badge - level_width, title_width);
        if (!plate.ally && options.show_percent) {
            layout.percent = std::format("{}%", static_cast<int>(std::lround(plate.health * 100.f)));
        }

        layout.height = layout.name_y + (plate.name->empty() ? 0.f : size.name);
        layout.health_y = layout.height + 2.f * size.scale;
        layout.height = layout.health_y + size.health;
        if (plate.cast) {
            layout.cast_y = layout.height + 3.f * size.scale;
            layout.height = layout.cast_y + size.cast + 3.f * size.scale;
        }
        return layout;
    }

    void PaintPlate(ImDrawList* list, const Plate& plate, const Bounds& box, const Layout& size, const PlateLayout& layout, bool hovered)
    {
        const auto left = box.min.x;
        const auto right = box.max.x;
        const float centre = (left + right) * 0.5f;
        const auto top = box.min.y;
        auto* font = Fonts::Quest();
        constexpr auto gold = IM_COL32(241, 196, 123, 255);
        const auto name_color = hovered ? IM_COL32(255, 235, 190, 255) :
                                plate.ally ? (plate.target ? IM_COL32(190, 255, 175, 255) : IM_COL32(148, 217, 149, 255)) :
                                plate.target ? IM_COL32(255, 149, 122, 255) : IM_COL32(238, 120, 108, 255);
        if (plate.target) {
            // A small pointer gives focus without adding a frame around the label.
            const float s = size.scale;
            const ImVec2 a{centre - 5.f * s, top + 2.f * s}, b{centre, top + 5.f * s},
                         c{centre + 5.f * s, a.y}, d{centre, top + 10.f * s};
            list->AddQuadFilled(a, b, c, d, plate.ally ? IM_COL32(139, 224, 135, 255) : IM_COL32(231, 82, 59, 255));
            list->AddQuad(a, b, c, d, IM_COL32(45, 22, 18, 245));
        }
        const float level_gap = 5.f * size.scale;
        const float level_width = layout.level.empty() ? 0.f :
            layout.font->CalcTextSizeA(size.name, FLT_MAX, 0.f, layout.level.c_str()).x + level_gap;
        const float badge_width = plate.boss ? 10.f * size.scale : 0.f;
        const float title_left = centre - (layout.name_width + level_width + badge_width) * 0.5f;
        const float name_top = top + layout.name_y;
        if (plate.boss) {
            const ImVec2 at{title_left + 4.f * size.scale, name_top + size.name * 0.52f};
            const float corner = 3.f * size.scale;
            list->AddCircleFilled(at, corner, IM_COL32(58, 34, 15, 235), 10);
            list->AddCircle(at, corner, gold, 10);
            list->AddCircleFilled(at, corner * 0.35f, gold, 8);
        }
        Lettering(list, layout.font, size.name, {title_left + badge_width, name_top}, layout.name_width + size.scale, name_color, *plate.name);
        if (!layout.level.empty()) {
            Lettering(list, font, size.name, {title_left + badge_width + layout.name_width + level_gap, name_top}, level_width, gold, layout.level);
        }
        if (layout.health_y > 0.f) {
            const float y = top + layout.health_y;
            Meter(list, {left, y}, {right, y + size.health}, plate.health, plate.color, plate.recent_health, true, plate.flash);
            if (hovered) {
                list->AddRectFilled({left, y}, {right, y + size.health}, IM_COL32(255, 224, 168, 30));
                list->AddRect({left, y}, {right, y + size.health}, IM_COL32(255, 222, 155, 190));
            }
            if (!layout.percent.empty()) {
                const auto wide = font->CalcTextSizeA(size.percent, FLT_MAX, 0.f, layout.percent.c_str()).x;
                Lettering(list, font, size.percent, {centre - wide / 2.f, y + (size.health - size.percent) / 2.f},
                          wide + size.scale, IM_COL32(227, 203, 185, 255), layout.percent);
            }
        }
        if (plate.cast) {
            const bool interrupted = plate.cast->interrupted;
            const auto label = interrupted ? "Interrupted" : GameData::SkillName(plate.cast->skill)->string();
            const auto color = interrupted ? IM_COL32(255, 156, 140, 255) : gold;
            const auto meter = interrupted ? IM_COL32(201, 72, 66, 255) : IM_COL32(222, 157, 71, 255);
            const float row_y = top + layout.cast_y;
            const float side = size.cast;
            const float gap = 3.f * size.scale;
            const auto time = interrupted ? std::string{} : std::format("{:.1f}", plate.cast->remaining);
            const float time_width = time.empty() ? 0.f : font->CalcTextSizeA(size.cast, FLT_MAX, 0.f, time.c_str()).x + gap;
            const float label_width = layout.width - side - gap - time_width;
            const float start = left;
            const auto icon = GameData::SkillIcon(plate.cast->skill);
            list->AddRectFilled({start - 1.f, row_y - 1.f}, {start + side + 1.f, row_y + side + 1.f}, IM_COL32(20, 13, 11, 235));
            if (icon && *icon) {
                list->AddImage(*icon, {start, row_y}, {start + side, row_y + side});
            }
            Lettering(list, font, size.cast, {start + side + gap, row_y}, label_width + size.scale, color, label);
            if (!time.empty()) {
                Lettering(list, font, size.cast, {right - time_width + gap, row_y}, time_width, color, time);
            }
            Meter(list, {start, row_y + side + size.scale}, {right, row_y + side + 3.f * size.scale},
                  plate.cast->progress, meter);
        }
    }

    std::string CleanEnemyName(std::string_view input)
    {
        std::string result;
        bool space = false;
        for (char c : input) {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                space = !result.empty();
                continue;
            }
            if (space) {
                result += ' ';
                space = false;
            }
            result += c;
        }
        return result;
    }

    void DrawEnemyColors()
    {
        using namespace GwUi;
        BeginCard("Enemy colors", ICON_FA_CROSSHAIRS);
        constexpr const char* modes[] = {"Priority casters", "By profession", "Off"};
        Choice("Caster highlighting", &options.caster_mode, modes, IM_ARRAYSIZE(modes),
               "Priority highlights specific threats. By profession highlights every Mesmer, Elementalist, Necromancer and Ritualist. Custom colors always take precedence.");
        ColorRow("Caster health", &options.caster.value);

        static std::string selected = "Chill of Darkness";
        static char draft[160]{};
        Row("Add enemy", "Enter the full English enemy name. New entries start with the caster color.");
        const float button_width = ImGui::CalcTextSize("Add enemy").x + 2.f * ImGui::GetStyle().FramePadding.x;
        ImGui::SetCursorScreenPos({Card().inner_left, ImGui::GetCursorScreenPos().y});
        ImGui::SetNextItemWidth(RowWidth() - button_width - ImGui::GetStyle().ItemSpacing.x);
        const bool entered = ImGui::InputTextWithHint("##new_enemy", "Full English enemy name", draft, sizeof(draft),
                                                      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll);
        const auto typed = CleanEnemyName(draft);
        ImGui::SameLine();
        ImGui::BeginDisabled(typed.empty());
        const bool add = ImGui::Button("Add enemy");
        ImGui::EndDisabled();
        RowTooltip("Add with the caster color, or select an existing entry without changing its color.");
        if ((entered || add) && !typed.empty()) {
            selected = options.enemy_colors.try_emplace(typed, options.caster).first->first;
            draft[0] = '\0';
        }

        const auto* target = GW::Agents::GetTarget();
        const auto* living = target ? target->GetAsAgentLiving() : nullptr;
        const auto* encoded = living && living->allegiance == GW::Constants::Allegiance::Enemy
                                  ? GW::Agents::GetAgentEncName(living) : nullptr;
        const std::string current = encoded && *encoded ? EnemyKey(encoded) : "";
        ImGui::BeginDisabled(current.empty());
        if (Button("Use current enemy")) {
            selected = current;
        }
        ImGui::EndDisabled();
        RowTooltip("Target a foe to edit the health color of all enemies with that name.");

        std::set<std::string, EnemyNameLess> choices;
        for (auto name : priority_casters) {
            choices.emplace(name);
        }
        for (const auto& entry : options.enemy_colors) {
            choices.insert(entry.first);
        }
        selected = *choices.insert(selected).first;
        std::vector<const char*> labels;
        int index = 0;
        for (const auto& name : choices) {
            if (name == selected) {
                index = static_cast<int>(labels.size());
            }
            labels.push_back(name.c_str());
        }
        if (Choice("Enemy name", &index, labels.data(), static_cast<int>(labels.size()),
                   "Includes built-in priority casters and your custom enemies. Names use English in every client language.")) {
            selected = labels[index];
        }
        const auto custom = options.enemy_colors.find(selected);
        const bool priority = std::ranges::binary_search(priority_casters, std::string_view(selected));
        auto color = custom != options.enemy_colors.end() ? custom->second.value :
                     priority && options.caster_mode != 2 ? options.caster.value : options.enemy.value;
        if (ColorRow("Custom health color", &color, "Choose a color to override this enemy's normal, boss or caster color.")) {
            options.enemy_colors[selected] = color;
        }
        ImGui::BeginDisabled(!options.enemy_colors.contains(selected));
        if (Button(priority ? "Reset enemy color" : "Remove enemy")) {
            options.enemy_colors.erase(selected);
            if (!priority) {
                selected = priority_casters[0];
            }
        }
        ImGui::EndDisabled();
        EndCard();
    }

    void DrawSettings()
    {
        using namespace GwUi;
        BeginCard("Nameplates", ICON_FA_CROSSHAIRS);
        Toggle("Click to target", &options.click_to_target, "Highlight a plate on hover. Left-click its name, health or cast bar to select it.");
        SliderFloat("Display range", &options.range, 500.f, GW::Constants::Range::Compass, "%.0f", "Maximum distance from your character in game units. Spellcasting range is about 1,250.");
        Toggle("Stack overlapping plates", &options.stack, "Give the current target and casting enemies room first.");
        Toggle("Damage cutaway", &options.damage_cutaway, "Briefly show recently lost health behind the current health fill.");
        SliderFloat("Size", &options.scale, 0.7f, 1.8f);
        SliderFloat("Bar width", &options.width, 90.f, 240.f, "%.0f px");
        SliderFloat("Bar height", &options.health_height, 7.f, 23.f, "%.0f px");
        EndCard();
        BeginCard("Friendly nameplates", ICON_FA_USERS);
        Toggle("Show friendly nameplates", &options.show_allies, "Show allies, pets, spirits and minions in PvE explorable areas.");
        Toggle("Only show injured allies", &options.injured_only, "Hide friendly plates when allies reach full health.");
        Toggle("Replace native friendly tags", &options.replace_allies, "Hide the game's friendly names and overhead bars, including at full health.");
        SliderFloat("Friendly size", &options.ally_scale, .6f, 1.f, "%.2fx", "Relative to the main nameplate size.");
        ColorRow("Hero health", &options.hero.value);
        ColorRow("Other friendly health", &options.ally.value);
        EndCard();
        BeginCard("Hostile nameplates", ICON_FA_CROSSHAIRS);
        Toggle("Show hostile nameplates", &options.enabled, "Show nearby enemies in PvE explorable areas.");
        Toggle("Replace native enemy tags", &options.replace_native, "Hide native hostile tags throughout PvE explorable areas, including beyond the Companion's display range.");
        Toggle("Show enemy levels", &options.show_level);
        Toggle("Show health percentage", &options.show_percent);
        Toggle("Show active casts", &options.show_casts);
        ColorRow("Enemy health", &options.enemy.value);
        ColorRow("Boss health", &options.boss.value);
        EndCard();
        DrawEnemyColors();
    }
}

void Nameplates::Init()
{
    native_map = GW::Map::GetMapID();
    InstallOverheadHook();
    Settings::Register("Nameplates", &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Friendly health, enemy health and casts in the world", DrawSettings, 13.2f);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kShowAgentNameTag, Message::kSetAgentNameTagAttribs, Message::kAgentDestroy, Message::kMapLoaded}) {
        GW::UI::RegisterUIMessageCallback(&native_entry, message, OnNativeTag);
    }
}

void Nameplates::Update(float)
{
    const auto map = GW::Map::GetMapID();
    const auto filter = CurrentFilter();
    const bool active = filter.enemies || filter.allies;
    replace_overheads.store(filter, std::memory_order_relaxed);
    static ULONGLONG next_scan = 0;
    static ULONGLONG next_hide = 0;
    static NativeFilter previous_filter;
    static uint32_t previous_focus = 0;
    const auto now = GetTickCount64();
    const auto focus = active ? GW::Agents::GetEvaluatedTargetId() : 0u;
    const bool focus_changed = focus != previous_focus;
    previous_focus = focus;
    std::vector<uint32_t> hide, restore, refresh;
    {
        std::scoped_lock lock(tags_mutex);
        if (map != native_map || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            native_map = map;
            suppressed.clear();
            intercepted.clear();
            owned_name_flags.clear();
            next_scan = 0;
            next_hide = 0;
            return;
        }
        const auto agents = active ? GW::Agents::GetAgentArray() : nullptr;
        const bool have_agents = agents && agents->valid() && agents->begin();
        if (have_agents) {
            // The client recomputes name tag properties as it runs, so keep covered agents marked every frame.
            for (auto* agent : *agents) {
                if (filter.Covers(agent) && DisableNativeTag(*agent)) {
                    refresh.push_back(agent->agent_id);
                }
            }
        }
        if (filter == previous_filter && !focus_changed && now < next_scan) {
            return;
        }
        previous_filter = filter;
        next_scan = now + 150;
        std::set<uint32_t> wanted;
        if (active && have_agents) {
            for (auto* agent : *agents) {
                if (filter.Covers(agent)) {
                    wanted.insert(agent->agent_id);
                    DisableNativeTag(*agent);
                }
            }
        }
        std::ranges::set_difference(wanted, suppressed, std::back_inserter(hide));
        if (focus_changed && wanted.contains(focus)) {
            hide.push_back(focus);
        }
        // A refresh can recreate a tag even if we sent a hide earlier in this encounter.
        std::ranges::set_intersection(intercepted, wanted, std::back_inserter(hide));
        suppressed.merge(intercepted);
        intercepted.clear();
        std::ranges::set_difference(suppressed, wanted, std::back_inserter(restore));
        suppressed.swap(wanted);
        if (active && !suppressed.empty() && now >= next_hide) {
            // Some tags return without a message; ask again for every agent the replacement covers.
            hide.insert(hide.end(), suppressed.begin(), suppressed.end());
            next_hide = now + 500;
        }
        for (const auto id : restore) {
            RestoreNativeTagFlag(id);
        }
    }
    std::ranges::sort(hide);
    hide.erase(std::unique(hide.begin(), hide.end()), hide.end());
    for (const auto id : hide) {
        GW::UI::SendUIMessage(GW::UI::UIMessage::kHideAgentNameTag, reinterpret_cast<void*>(static_cast<uintptr_t>(id)));
    }
    for (const auto id : refresh) {
        if (const auto* agent = GW::Agents::GetAgentByID(id)) {
            GW::Agents::RefreshAgentNameTag(agent);
        }
    }
    for (const auto id : restore) {
        if (const auto* agent = GW::Agents::GetAgentByID(id)) {
            GW::Agents::RefreshAgentNameTag(agent);
        }
    }
}

bool Nameplates::WndProc(UINT message, WPARAM wparam, LPARAM lparam)
{
    static bool pressed = false;
    if (message == WM_LBUTTONUP) {
        return std::exchange(pressed, false);
    }
    if (message != WM_LBUTTONDOWN && message != WM_LBUTTONDBLCLK) {
        return false;
    }
    pressed = false;
    const ImVec2 point{static_cast<float>(static_cast<short>(LOWORD(lparam))),
                       static_cast<float>(static_cast<short>(HIWORD(lparam)))};
    if ((wparam & MK_RBUTTON) || !options.click_to_target || !CanShow() || OverMapOrMenu(point)) {
        return false;
    }
    const auto generation = map_generation.load();
    uint32_t id = 0;
    {
        std::scoped_lock lock(hit_mutex);
        if (generation != painted_generation || GetTickCount64() - painted_at > 200) {
            return false;
        }
        for (const auto& area : hit_areas) {
            if (area.box.Contains(point)) {
                id = area.id;
                break;
            }
        }
    }
    if (!id) {
        return false;
    }
    // Select on press so a moving plate cannot switch the recipient on release.
    pressed = true;
    GW::GameThread::Enqueue([id, generation] {
        if (generation != map_generation.load() || !options.click_to_target || !CanShow()) {
            return;
        }
        const auto* agent = GW::Agents::GetAgentByID(id);
        const auto* living = agent ? agent->GetAsAgentLiving() : nullptr;
        const auto* player = GW::Agents::GetControlledCharacter();
        if (living && player) {
            const float dx = living->x - player->x, dy = living->y - player->y;
            const float range = std::clamp(options.range, 500.f, GW::Constants::Range::Compass);
            if (WantsPlate(*living, SideOf(*living, player->agent_id), dx * dx + dy * dy, range * range)) {
                GW::Agents::ChangeTarget(id);
            }
        }
    });
    return true;
}

void Nameplates::Draw(IDirect3DDevice9*)
{
    if (!CanShow()) {
        return;
    }
    const auto projection = WorldView::MakeProjection();
    const auto agents = GW::Agents::GetAgentArray();
    const auto player = GW::Agents::GetControlledCharacter();
    if (!projection.ok || !agents || !agents->valid() || !agents->begin() || !player) {
        return;
    }
    const auto map = GW::Map::GetMapID();
    static GW::Constants::MapID last_map{};
    static uint32_t last_generation = 0;
    const auto generation = map_generation.load();
    if (map != last_map || generation != last_generation) {
        names.clear();
        english_names.clear();
        health_trails.clear();
        last_map = map;
        last_generation = generation;
    }
    const auto target = GW::Agents::GetTargetId();
    const auto* party = GW::PartyMgr::GetPartyInfo();
    const auto now = GetTickCount64();
    std::vector<Plate> plates;
    const float range = std::clamp(options.range, 500.f, GW::Constants::Range::Compass);
    static const std::string no_name;
    for (const auto* agent : *agents) {
        const auto* living = agent ? agent->GetAsAgentLiving() : nullptr;
        if (!living) {
            continue;
        }
        const float dx = living->x - player->x, dy = living->y - player->y;
        const float distance_sq = dx * dx + dy * dy;
        const auto side = SideOf(*living, player->agent_id);
        const bool ally = side == Side::Ally;
        if (!WantsPlate(*living, side, distance_sq, range * range)) {
            if (ally && living->hp >= 1.f) {
                health_trails.erase(living->agent_id);
            }
            continue;
        }
        const auto height = living->height1 > 10.f && living->height1 < 500.f ? living->height1 : 100.f;
        ImVec2 anchor;
        if (!projection.Project(living->x, living->y, living->z - height, anchor) ||
            !std::isfinite(anchor.x) || !std::isfinite(anchor.y) ||
            anchor.x < 0.f || anchor.x > projection.display.x || anchor.y < 0.f || anchor.y > projection.display.y) {
            continue;
        }
        const auto* encoded = GW::Agents::GetAgentEncName(living);
        const std::string* name = &no_name;
        if (encoded && *encoded) {
            auto name_it = names.find(encoded);
            if (name_it == names.end()) {
                name_it = names.try_emplace(encoded, encoded).first;
            }
            name = &name_it->second.string();
        }
        const auto id = living->agent_id;
        const auto health = std::clamp(living->hp, 0.f, 1.f);
        auto* trail = options.damage_cutaway ? &health_trails[id] : nullptr;
        const auto recent_health = trail ? trail->Update(health, now) : health;
        const auto& key = !ally && encoded && *encoded ? EnemyKey(encoded) : no_name;
        plates.push_back({id, anchor, distance_sq, health, recent_health, trail ? trail->flash : 0.f,
                          HealthColor(*living, side, party, key), living->level, id == target, ally,
                          !ally && living->GetHasBossGlow(), !ally && options.show_casts ? TargetFrame::CastFor(id) : std::nullopt, name});
    }
    std::erase_if(health_trails, [now](const auto& entry) { return now - entry.second.seen > 900; });
    std::ranges::sort(plates, [](const Plate& a, const Plate& b) {
        return std::tuple(!a.target, a.ally, !a.cast.has_value(), a.distance_sq, a.id) <
               std::tuple(!b.target, b.ally, !b.cast.has_value(), b.distance_sq, b.id);
    });

    auto* list = ImGui::GetBackgroundDrawList();
    const float scale = GwUi::Scale() * options.scale;
    const float health_height = options.show_percent ? std::max(options.health_height, TextSizes::plateHealth) : options.health_height;
    const Layout enemy_size{scale, TextSizes::plateName * scale, health_height * scale, TextSizes::plateCast * scale, TextSizes::plateHealth * scale};
    const float ally_scale = scale * options.ally_scale;
    // Keep lettering readable even on the narrowest ally bars.
    const Layout ally_size{ally_scale, TextSizes::plateName * std::max(.88f * scale, ally_scale),
                           options.health_height * .8f * ally_scale, 0.f, 0.f};
    struct PositionedPlate {
        const Plate& plate;
        const Layout& size;
        Bounds box;
        PlateLayout layout;
    };
    std::vector<Bounds> used;
    std::vector<PositionedPlate> positioned;
    for (const auto& plate : plates) {
        const auto& size = plate.ally ? ally_size : enemy_size;
        auto layout = MeasurePlate(plate, size);
        const float width = layout.width;
        const float height = layout.height;
        const float bottom = std::max(height + 2.f, plate.anchor.y - 6.f * scale);
        const float left = std::clamp(plate.anchor.x - width / 2.f, 3.f, std::max(3.f, projection.display.x - width - 3.f));
        const Bounds anchored{{left, bottom - height}, {left + width, bottom}};
        auto box = anchored;
        if (options.stack) {
            // Try the neighbouring columns when the vertical stack would obscure the top of the screen
            // or put the label too far from the enemy. Keep the anchored plate as the last resort.
            constexpr int columns[] = {0, 1, -1, 2, -2};
            for (const int column : columns) {
                const float offset = static_cast<float>(column) * (width + 6.f * scale);
                Bounds candidate{{left + offset, anchored.min.y}, {left + width + offset, anchored.max.y}};
                if (candidate.min.x < 2.f || candidate.max.x > projection.display.x - 2.f) {
                    continue;
                }
                StackAbove(candidate, used, 4.f * scale);
                if (candidate.min.y >= 2.f && bottom - candidate.max.y <= 105.f * scale) {
                    box = candidate;
                    break;
                }
            }
        }
        used.push_back(box);
        positioned.push_back({plate, size, box, std::move(layout)});
    }
    const auto mouse = ImGui::GetMousePos();
    const bool can_hover = options.click_to_target && !ImGui::GetIO().WantCaptureMouse &&
                           !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !OverMapOrMenu(mouse);
    uint32_t hovered = 0;
    {
        std::scoped_lock lock(hit_mutex);
        hit_areas.clear();
        painted_at = now;
        painted_generation = generation;
        if (options.click_to_target) {
            // Front to back, the reverse of painting order. Only the top plate lights up.
            for (const auto& item : positioned) {
                hit_areas.push_back({item.box, item.plate.id});
                if (can_hover && !hovered && item.box.Contains(mouse)) {
                    hovered = item.plate.id;
                }
            }
        }
    }
    for (auto it = positioned.rbegin(); it != positioned.rend(); ++it) {
        PaintPlate(list, it->plate, it->box, it->size, it->layout, it->plate.id == hovered);
    }
}

void Nameplates::Shutdown()
{
    replace_overheads = NativeFilter{};
    if (draw_overhead) {
        GW::Hook::RemoveHook(draw_overhead);
        draw_overhead = nullptr;
    }
    GW::UI::RemoveUIMessageCallback(&native_entry);
    std::set<uint32_t> restore;
    {
        std::scoped_lock lock(tags_mutex);
        suppressed.merge(intercepted);
        intercepted.clear();
        restore.swap(suppressed);
        if (GW::Map::GetMapID() == native_map && GW::Map::GetIsMapLoaded()) {
            for (const auto id : restore) {
                RestoreNativeTagFlag(id);
            }
        }
        owned_name_flags.clear();
    }
    if (GW::Map::GetMapID() == native_map && GW::Map::GetIsMapLoaded()) {
        for (const auto id : restore) {
            if (const auto* agent = GW::Agents::GetAgentByID(id)) {
                GW::Agents::RefreshAgentNameTag(agent);
            }
        }
    }
    names.clear();
    english_names.clear();
    health_trails.clear();
}
