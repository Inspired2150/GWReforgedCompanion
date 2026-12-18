#include "../core/Common.h"
#include "Nameplates.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <set>

#include "../core/GameData.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/WorldSnapshot.h"
#include "../core/WorldView.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "../ui/TextSizes.h"
#include "TargetFrame.h"

struct NameplateOptions {
    bool enabled = true;
    bool replace_native = true;
    bool show_casts = true;
    bool show_percent = true;
    bool show_level = true;
    bool stack = true;
    bool damage_cutaway = true;
    float width = 134.f;
    float health_height = 11.f;
    float scale = 1.f;
    float range = 1600.f;
    Colors::SettingColor enemy = IM_COL32(178, 52, 48, 255);
    Colors::SettingColor caster = IM_COL32(146, 83, 190, 255);
    Colors::SettingColor boss = IM_COL32(197, 116, 49, 255);
};

namespace {
    NameplateOptions options;

    struct PlateAnchor {
        uint32_t id;
        float x, y;
        bool target;
    };
    std::mutex anchors_mutex;
    std::vector<PlateAnchor> plate_anchors;

    std::mutex tags_mutex;
    std::set<uint32_t> suppressed;
    std::set<uint32_t> intercepted;
    std::map<uint32_t, const GW::Agent*> owned_name_flags;
    std::atomic<uint32_t> map_generation = 0;
    GW::HookEntry native_entry;
    GW::Constants::MapID native_map{};
    std::map<std::wstring, EncString, std::less<>> names;

    bool CanShow()
    {
        const auto area = GW::Map::GetCurrentMapInfo();
        return options.enabled && area && !area->GetIsPvP() &&
               GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable &&
               GW::Map::GetIsMapLoaded() && !GW::Map::GetIsInCinematic() &&
               !GW::UI::GetIsWorldMapShowing() && GW::UI::GetIsUIDrawn();
    }

    bool IsEnemy(const GW::Agent* agent)
    {
        const auto* living = agent ? agent->GetAsAgentLiving() : nullptr;
        return living && living->allegiance == GW::Constants::Allegiance::Enemy;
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
        if (!data || !options.replace_native || !CanShow()) {
            return;
        }
        const auto id = static_cast<const GW::UI::AgentNameTagInfo*>(data)->agent_id;
        if (const auto agent = GW::Agents::GetAgentByID(id); IsEnemy(agent)) {
            std::scoped_lock lock(tags_mutex);
            DisableNativeTag(*agent);
            intercepted.insert(id);
            status->blocked = true;
        }
    }

    bool WantsPlate(const GW::AgentLiving& agent, const float distance_sq, const float range_sq)
    {
        using namespace GW;
        return agent.allegiance == Constants::Allegiance::Enemy && agent.GetIsAlive() &&
               !agent.GetIsDeadByTypeMap() && distance_sq <= range_sq;
    }

    ImU32 HealthColor(const GW::AgentLiving& agent)
    {
        using GW::Constants::Profession;
        switch (static_cast<Profession>(agent.primary)) {
            case Profession::Mesmer:
            case Profession::Elementalist:
            case Profession::Necromancer:
            case Profession::Ritualist:
                return options.caster.value;
            default:
                return agent.GetHasBossGlow() ? options.boss.value : options.enemy.value;
        }
    }

    // Sample the remaining cutaway before restarting it so quick hits do not snap the trail back.
    struct HealthTrail {
        float health = 0.f;
        float leading = 0.f;
        ULONGLONG hit = 0;
        ULONGLONG seen = 0;

        float At(ULONGLONG now) const
        {
            const float elapsed = static_cast<float>(now - hit);
            const float t = std::clamp((elapsed - 130.f) / 410.f, 0.f, 1.f);
            return std::lerp(health, leading, (1.f - t) * (1.f - t));
        }

        float Update(float current, ULONGLONG now)
        {
            if (!seen || now - seen > 900 || current > health) {
                health = leading = current;
                hit = now;
            }
            else if (current < health) {
                leading = std::max(health, At(now));
                health = current;
                hit = now;
            }
            seen = now;
            return At(now);
        }
    };

    std::map<uint32_t, HealthTrail> health_trails;

    struct Plate {
        uint32_t id;
        ImVec2 anchor;
        float distance_sq;
        float health;
        float recent_health;
        ImU32 color;
        unsigned level;
        bool target;
        bool boss;
        std::optional<TargetFrame::ActiveCast> cast;
        const std::string* name;
    };

    struct Bounds {
        ImVec2 min, max;

        bool Overlaps(const Bounds& other) const
        {
            return min.x < other.max.x && max.x > other.min.x && min.y < other.max.y && max.y > other.min.y;
        }
    };

    void Lettering(ImDrawList* list, ImFont* font, float size, ImVec2 at, float width, ImU32 color, const std::string& words)
    {
        list->PushClipRect({at.x - 1.f, at.y - 1.f}, {at.x + width, at.y + size + 2.f}, true);
        list->AddText(font, size, {at.x + 1.f, at.y + 1.f}, IM_COL32(0, 0, 0, 245), words.c_str());
        list->AddText(font, size, at, color, words.c_str());
        list->PopClipRect();
    }

    void Meter(ImDrawList* list, ImVec2 min, ImVec2 max, float fraction, ImU32 fill,
               float recent_health = 0.f, bool textured = false)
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
            list->AddRectFilled({start, min.y}, {end, max.y}, IM_COL32(255, 255, 255, 235));
        }
        if (fraction > 0.f) {
            const auto tip = min.x + fraction * width;
            if (textured && fill_texture && *fill_texture) {
                list->AddImage(*fill_texture, min, {tip, max.y}, {0.f, 0.f}, {fraction, 1.f}, fill);
            }
            else {
                list->AddRectFilled(min, {tip, max.y}, fill);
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
        layout.level = options.show_level && plate.level ? std::to_string(plate.level) : std::string{};
        const auto level_width = layout.level.empty() ? 0.f :
            layout.font->CalcTextSizeA(size.name, FLT_MAX, 0.f, layout.level.c_str()).x + 5.f * size.scale;
        const auto badge = plate.boss ? 10.f * size.scale : 0.f;
        const auto title_width = layout.font->CalcTextSizeA(size.name, FLT_MAX, 0.f, plate.name->c_str()).x;
        layout.name_width = std::min(layout.width - badge - level_width, title_width);
        if (options.show_percent) {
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

    void PaintPlate(ImDrawList* list, const Plate& plate, const Bounds& box, const Layout& size, const PlateLayout& layout)
    {
        const auto left = box.min.x;
        const auto right = box.max.x;
        const float centre = (left + right) * 0.5f;
        const auto top = box.min.y;
        auto* font = Fonts::Quest();
        constexpr auto gold = IM_COL32(241, 196, 123, 255);
        const auto name_color = plate.target ? IM_COL32(255, 149, 122, 255) : IM_COL32(238, 120, 108, 255);
        if (plate.target) {
            // A small red pointer gives focus without adding a frame around the label.
            const float s = size.scale;
            const ImVec2 a{centre - 5.f * s, top + 2.f * s}, b{centre, top + 5.f * s},
                         c{centre + 5.f * s, a.y}, d{centre, top + 10.f * s};
            list->AddQuadFilled(a, b, c, d, IM_COL32(231, 82, 59, 255));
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
            Meter(list, {left, y}, {right, y + size.health}, plate.health, plate.color, plate.recent_health, true);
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

    bool Within(const GW::UI::Frame* frame, const GW::UI::Frame* root)
    {
        int steps = 0;
        for (auto at = frame; at && steps < 60; at = at->relation.GetParent(), steps++) {
            if (at == root) {
                return true;
            }
        }
        return false;
    }

    void LogAncestors(const GW::UI::Frame* frame)
    {
        int up = 0;
        for (const auto* parent = frame->relation.GetParent(); parent && up < 12; parent = parent->relation.GetParent(), up++) {
            Log::Log("nameplates:     up %2d: %4u hash %10u %s", up, parent->frame_id, parent->relation.frame_hash_id, parent->IsVisible() ? "visible" : "hidden");
        }
    }

    void LogTargetDisplayTree()
    {
        static bool logged = false;
        if (logged) {
            return;
        }
        logged = true;
        bool found = false;
        for (uint32_t id = 1; id < 4096; id++) {
            const auto* frame = GW::UI::GetFrameById(id);
            if (!frame || !frame->IsCreated() || frame->relation.frame_hash_id != 2044388929u) {
                continue;
            }
            found = true;
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            const auto* parent = frame->relation.GetParent();
            Log::Log("nameplates: target display frame %u parent %u hash %u %s rect %.0f,%.0f-%.0f,%.0f", id, parent ? parent->frame_id : 0u, frame->relation.frame_hash_id,
                     frame->IsVisible() ? "visible" : "hidden", top_left.x, top_left.y, bottom_right.x, bottom_right.y);
            int count = 0;
            for (uint32_t other = 1; other < 4096 && count < 120; other++) {
                const auto* child = GW::UI::GetFrameById(other);
                if (!child || !child->IsCreated() || !Within(child, frame)) {
                    continue;
                }
                const auto child_tl = child->position.GetTopLeftOnScreen(child);
                const auto child_br = child->position.GetBottomRightOnScreen(child);
                Log::Log("nameplates:   child %4u hash %10u %s rect %.0f,%.0f-%.0f,%.0f", other, child->relation.frame_hash_id, child->IsVisible() ? "visible" : "hidden", child_tl.x, child_tl.y,
                         child_br.x, child_br.y);
                count++;
            }
            Log::Log("nameplates: %d descendants of target display frame %u", count, id);
        }
        if (!found) {
            Log::Log("nameplates: no target display frame found");
        }
    }

    GW::UI::Frame* FindGameFrame()
    {
        for (uint32_t id = 1; id < 4096; id++) {
            auto* frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && frame->relation.frame_hash_id == 2044388929u) {
                auto* parent = frame->relation.GetParent();
                if (parent && parent->IsCreated() && !parent->IsBeingDestroyed()) {
                    return parent;
                }
            }
        }
        return nullptr;
    }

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

    void PatchOverheadBars(ImDrawList* list, IDirect3DTexture9* world, const std::set<uint32_t>& enemies)
    {
        auto* game = FindGameFrame();
        if (!game || !world) {
            return;
        }
        const auto display = ImGui::GetIO().DisplaySize;
        for (auto& relation : game->relation.children) {
            auto* child = relation.GetFrame();
            if (!child || !child->IsCreated() || child->IsBeingDestroyed() || child->template_type != 7) {
                continue;
            }
            const auto offset = child->child_offset_id;
            if (offset < 0x2000000u || offset >= 0x2001000u || !enemies.contains(offset - 0x2000000u)) {
                continue;
            }
            ImVec2 min{}, max{};
            if (!VisibleTreeRect(child, min, max)) {
                continue;
            }
            min.x -= 2.f;
            min.y -= 2.f;
            max.x += 2.f;
            max.y += 2.f;
            list->AddImage(world, min, max, {min.x / display.x, min.y / display.y}, {max.x / display.x, max.y / display.y});
            static int logged = 0;
            if (logged < 12) {
                logged++;
                Log::Log("nameplates: patched world over frame %u (agent %u) at %.0f,%.0f-%.0f,%.0f", child->frame_id, offset - 0x2000000u, min.x, min.y, max.x, max.y);
            }
        }
    }

    bool UnderHash(const GW::UI::Frame* frame, const uint32_t hash)
    {
        for (const auto* at = frame; at; at = at->relation.GetParent()) {
            if (at->relation.frame_hash_id == hash) {
                return true;
            }
        }
        return false;
    }

    void LogGameChildren()
    {
        GW::UI::Frame* target_display = nullptr;
        for (uint32_t id = 1; id < 4096 && !target_display; id++) {
            auto* frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && frame->relation.frame_hash_id == 2044388929u) {
                target_display = frame;
            }
        }
        if (!target_display) {
            Log::Log("nameplates: no target display for game child probe");
            return;
        }
        auto* game = target_display->relation.GetParent();
        if (!game) {
            Log::Log("nameplates: target display has no game parent");
            return;
        }
        Log::Log("nameplates: small children of game frame %u:", game->frame_id);
        int lines = 0;
        for (auto& relation : game->relation.children) {
            auto* child = relation.GetFrame();
            if (!child || !child->IsCreated() || child->IsBeingDestroyed() || (lines >= 100)) {
                continue;
            }
            const auto top_left = child->position.GetTopLeftOnScreen(child);
            const auto bottom_right = child->position.GetBottomRightOnScreen(child);
            const auto width = bottom_right.x - top_left.x, height = bottom_right.y - top_left.y;
            if (width > 400.f || height > 60.f || (!child->IsVisible() && child->template_type != 7)) {
                continue;
            }
            Log::Log("nameplates:   game child %4u offset %u hash %10u type %u/%u %s rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", child->frame_id, child->child_offset_id, child->relation.frame_hash_id, child->type,
                     child->template_type, child->IsVisible() ? "visible" : "hidden", top_left.x, top_left.y, bottom_right.x, bottom_right.y, width, height);
            lines++;
        }
        Log::Log("nameplates: %d small game children", lines);
    }

    bool UnderKnownMonitor(const GW::UI::Frame* frame)
    {
        for (const auto* at = frame; at; at = at->relation.GetParent()) {
            const auto hash = at->relation.frame_hash_id;
            if (hash == 470205785u || hash == 1914120972u || hash == 2044388929u) {
                return true;
            }
        }
        return false;
    }

    void LogFramesNear(const uint32_t target, const float x, const float y)
    {
        int lines = 0;
        Log::Log("nameplates: small visible frames near %u at %.0f,%.0f:", target, x, y);
        for (uint32_t id = 1; id < 4096 && lines < 80; id++) {
            const auto* frame = GW::UI::GetFrameById(id);
            if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed() || !frame->IsVisible() || UnderKnownMonitor(frame)) {
                continue;
            }
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            const auto width = bottom_right.x - top_left.x, height = bottom_right.y - top_left.y;
            if (width > 400.f || height > 60.f || bottom_right.x < x - 250.f || top_left.x > x + 250.f || bottom_right.y < y - 200.f || top_left.y > y + 200.f) {
                continue;
            }
            int depth = 0;
            for (auto parent = frame->relation.GetParent(); parent && depth < 40; parent = parent->relation.GetParent()) {
                depth++;
            }
            const auto parent = frame->relation.GetParent();
            Log::Log("nameplates:   %4u parent %4u depth %2d hash %10u child %3u type %u/%u state 0x%X flags 0x%X rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", id, parent ? parent->frame_id : 0u, depth,
                     frame->relation.frame_hash_id, frame->child_offset_id, frame->type, frame->template_type, frame->frame_state, frame->visibility_flags, top_left.x, top_left.y, bottom_right.x, bottom_right.y, width, height);
            LogAncestors(frame);
            lines++;
        }
        Log::Log("nameplates: %d small frames near %u", lines, target);
        LogTargetDisplayTree();
    }

    void DrawSettings()
    {
        using namespace GwUi;
        BeginCard("Hostile nameplates", ICON_FA_CROSSHAIRS);
        Toggle("Show hostile nameplates", &options.enabled, "Show nearby enemies in PvE explorable areas.");
        Toggle("Replace native enemy tags", &options.replace_native, "Hide native hostile tags throughout PvE explorable areas, including beyond the Companion's display range.");
        SliderFloat("Display range", &options.range, 500.f, GW::Constants::Range::Compass, "%.0f", "Maximum distance from your character in game units. Spellcasting range is about 1,250.");
        Toggle("Stack overlapping plates", &options.stack, "Give the current target and casting enemies room first.");
        Toggle("Show enemy levels", &options.show_level);
        Toggle("Show health percentage", &options.show_percent);
        Toggle("Damage cutaway", &options.damage_cutaway, "Briefly show recently lost health behind the current health fill.");
        Toggle("Show active casts", &options.show_casts);
        SliderFloat("Size", &options.scale, 0.7f, 1.8f);
        SliderFloat("Bar width", &options.width, 90.f, 240.f, "%.0f px");
        SliderFloat("Bar height", &options.health_height, 7.f, 23.f, "%.0f px");
        ColorRow("Enemy health", &options.enemy.value);
        ColorRow("Caster health", &options.caster.value);
        ColorRow("Boss health", &options.boss.value);
        EndCard();
    }
}

void Nameplates::Init()
{
    WorldSnapshot::Init();
    native_map = GW::Map::GetMapID();
    Settings::Register("Nameplates", &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Enemy health and casts above creatures in the world", DrawSettings, 13.2f);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kShowAgentNameTag, Message::kSetAgentNameTagAttribs, Message::kAgentDestroy, Message::kMapLoaded}) {
        GW::UI::RegisterUIMessageCallback(&native_entry, message, OnNativeTag);
    }
}

void Nameplates::Update(float)
{
    const auto map = GW::Map::GetMapID();
    const bool active = options.replace_native && CanShow();
    static ULONGLONG next_scan = 0;
    static ULONGLONG next_hide = 0;
    static bool was_active = false;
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
            // The client recomputes name tag properties as it runs, so keep covered enemies marked every frame.
            for (auto* agent : *agents) {
                if (IsEnemy(agent) && DisableNativeTag(*agent)) {
                    refresh.push_back(agent->agent_id);
                }
            }
        }
        if (active == was_active && !focus_changed && now < next_scan) {
            return;
        }
        was_active = active;
        next_scan = now + 150;
        std::set<uint32_t> wanted;
        if (active && have_agents) {
            for (auto* agent : *agents) {
                if (IsEnemy(agent)) {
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
            // Some tags return without a message; ask again for every enemy the replacement covers.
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
    static ULONGLONG next_diagnostic = 0;
    if (active && focus && now >= next_diagnostic) {
        next_diagnostic = now + 2000;
        const auto* agent = GW::Agents::GetAgentByID(focus);
        bool display_found = false, display_visible = false;
        for (uint32_t id = 1; id < 4096; id++) {
            const auto* frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && frame->relation.frame_hash_id == 2044388929u) {
                display_found = true;
                display_visible = frame->IsVisible();
                break;
            }
        }
        int visible_descendants = 0;
        if (display_found) {
            for (uint32_t id = 1; id < 4096; id++) {
                const auto* frame = GW::UI::GetFrameById(id);
                if (frame && frame->IsCreated() && frame->IsVisible() && frame->relation.frame_hash_id != 2044388929u && UnderHash(frame, 2044388929u)) {
                    visible_descendants++;
                }
            }
        }
        Log::Log("nameplates: target %u name_properties 0x%X, target display frame %s/%s, visible descendants %d", focus, agent ? static_cast<unsigned>(agent->name_properties) : 0u,
                 display_found ? "found" : "missing", display_visible ? "visible" : "hidden", visible_descendants);
        static int game_child_logs = 0;
        static ULONGLONG next_game_child_log = 0;
        if (game_child_logs < 3 && now >= next_game_child_log) {
            next_game_child_log = now + 5000;
            game_child_logs++;
            LogGameChildren();
        }
        std::vector<PlateAnchor> anchors;
        {
            std::scoped_lock lock(anchors_mutex);
            anchors = plate_anchors;
        }
        static uint32_t logged_frame_target = 0;
        for (const auto& anchor : anchors) {
            if (anchor.target) {
                if (anchor.id == focus && logged_frame_target != focus) {
                    logged_frame_target = focus;
                    LogFramesNear(anchor.id, anchor.x, anchor.y);
                }
            }
        }
        static ULONGLONG next_other = 0;
        if (now >= next_other) {
            next_other = now + 3000;
            int count = 0;
            for (const auto& anchor : anchors) {
                if (!anchor.target && count++ < 2) {
                    LogFramesNear(anchor.id, anchor.x, anchor.y);
                }
            }
        }
    }
}

void Nameplates::Draw(IDirect3DDevice9*)
{
    const bool can_show = CanShow();
    WorldSnapshot::SetWanted(&options, options.replace_native && can_show);
    if (!can_show) {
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
        health_trails.clear();
        last_map = map;
        last_generation = generation;
    }
    const auto target = GW::Agents::GetTargetId();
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
        if (!WantsPlate(*living, distance_sq, range * range)) {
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
        const auto recent_health = options.damage_cutaway ? health_trails[id].Update(health, now) : health;
        plates.push_back({id, anchor, distance_sq, health, recent_health, HealthColor(*living),
                          living->level, id == target, living->GetHasBossGlow(),
                          options.show_casts ? TargetFrame::CastFor(id) : std::nullopt, name});
    }
    {
        std::scoped_lock lock(anchors_mutex);
        plate_anchors.clear();
        int others = 0;
        for (const auto& plate : plates) {
            if (plate.target || others < 4) {
                plate_anchors.push_back({plate.id, plate.anchor.x, plate.anchor.y, plate.target});
                if (!plate.target) {
                    others++;
                }
            }
        }
    }
    std::erase_if(health_trails, [now](const auto& entry) { return now - entry.second.seen > 900; });
    std::ranges::sort(plates, [](const Plate& a, const Plate& b) {
        return std::tuple(!a.target, !a.cast.has_value(), a.distance_sq, a.id) <
               std::tuple(!b.target, !b.cast.has_value(), b.distance_sq, b.id);
    });

    auto* list = ImGui::GetBackgroundDrawList();
    const float scale = GwUi::Scale() * options.scale;
    const float health_height = options.show_percent ? std::max(options.health_height, TextSizes::plateHealth) : options.health_height;
    const Layout size{scale, TextSizes::plateName * scale, health_height * scale, TextSizes::plateCast * scale, TextSizes::plateHealth * scale};
    struct PositionedPlate {
        const Plate& plate;
        Bounds box;
        PlateLayout layout;
    };
    std::vector<Bounds> used;
    std::vector<PositionedPlate> positioned;
    for (const auto& plate : plates) {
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
        positioned.push_back({plate, box, std::move(layout)});
    }
    if (options.replace_native) {
        if (auto* world = WorldSnapshot::Take()) {
            std::set<uint32_t> enemies;
            {
                std::scoped_lock lock(tags_mutex);
                enemies = suppressed;
            }
            PatchOverheadBars(list, world, enemies);
        }
    }
    for (auto it = positioned.rbegin(); it != positioned.rend(); ++it) {
        PaintPlate(list, it->plate, it->box, size, it->layout);
    }
}

void Nameplates::Shutdown()
{
    WorldSnapshot::SetWanted(&options, false);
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
    health_trails.clear();
}
