#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <deque>

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/GameEntities/Title.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>
#include <GWCA/Utilities/Hooker.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameDat.h"
#include "../core/GameData.h"
#include "../core/GameMapIcons.h"
#include "../core/GroundPicture.h"
#include "../core/Input.h"
#include "../core/Log.h"
#include "../core/MapIcons.h"
#include "../core/MapGrid.h"
#include "../core/MarkerLibrary.h"
#include "../core/QuestGuard.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "LootBeams.h"
#include "FogOfWar.h"
#include "TargetFrame.h"
#include "Minimap.h"
#include "../ui/HudLayout.h"
#include "MissionMap.h"
#include "Navigation.h"
#include "../core/GwTooltip.h"

namespace {
    Minimap::Options options;
    ImVec2 menu_world{};

    using GW::Constants::TitleID;
    struct ReputationTrack {
        TitleID title;
        const char* name;
        ImU32 color;
    };
    constexpr ReputationTrack tracks[] = {
        {TitleID::Asuran, "Asura", IM_COL32(147, 87, 190, 255)},
        {TitleID::Deldrimor, "Deldrimor", IM_COL32(196, 132, 47, 255)},
        {TitleID::Vanguard, "Ebon Vanguard", IM_COL32(176, 66, 45, 255)},
        {TitleID::Norn, "Norn", IM_COL32(68, 148, 193, 255)},
        {TitleID::Sunspear, "Sunspear", IM_COL32(210, 165, 49, 255)},
        {TitleID::Lightbringer, "Lightbringer", IM_COL32(192, 155, 94, 255)},
        {TitleID::Kurzick, "Kurzick allegiance", IM_COL32(132, 156, 35, 255)},
        {TitleID::Luxon, "Luxon allegiance", IM_COL32(185, 74, 52, 255)},
        {TitleID::None, "Kurzick faction", IM_COL32(132, 156, 35, 255)},
        {TitleID::None, "Luxon faction", IM_COL32(185, 74, 52, 255)},
    };
    constexpr size_t no_track = std::size(tracks);
    constexpr size_t kurzick = no_track - 2, luxon = no_track - 1;
    struct Progress {
        uint32_t points = 0, start = 0, goal = 0;
        bool capped = false;

        float Fraction() const
        {
            if (capped)
                return 1.f;
            if (points <= start || goal <= start)
                return 0.f;
            return std::min(1.f, static_cast<float>(points - start) / static_cast<float>(goal - start));
        }
    };
    struct Reputation {
        size_t index = no_track;
        Progress progress;
    };
    std::mutex reputation_mutex;
    Reputation reputation;
    GW::HookEntry title_entry, faction_entry;
    // Break ties in packet order when several rewards arrive in the same game tick.
    std::atomic<size_t> last_update{no_track};
    void OnTitle(GW::HookStatus*, const GW::Packet::StoC::UpdateTitle* packet)
    {
        for (size_t i = 0; i < kurzick; ++i) {
            if (static_cast<uint32_t>(tracks[i].title) == packet->title_id)
                last_update = i;
        }
    }

    void OnFaction(GW::HookStatus*, const GW::Packet::StoC::PlayerAttrUpdate* packet)
    {
        using Attr = GW::Packet::StoC::PlayerAttrId;
        if (packet->modifier <= 0)
            return;
        if (packet->attr_id == static_cast<uint32_t>(Attr::Kurzick_Faction))
            last_update = kurzick;
        else if (packet->attr_id == static_cast<uint32_t>(Attr::Luxon_Faction))
            last_update = luxon;
    }

    void UpdateReputation()
    {
        // Keep the selected track across travel, but never count the initial totals as gains.
        static std::wstring character;
        static size_t selected = no_track;
        static std::array<std::optional<uint32_t>, no_track> previous{};
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading || !GW::Map::GetIsMapLoaded()) {
            previous = {};
            last_update = no_track;
            return;
        }
        const auto world = GW::GetWorldContext();
        const auto name = GW::PlayerMgr::GetPlayerName();
        if (!world || !name || !*name || !GW::Agents::GetControlledCharacter())
            return;
        if (character != name) {
            character = name;
            previous = {};
            selected = no_track;
        }
        std::array<Progress, no_track> values{};
        for (size_t i = 0; i < kurzick; ++i) {
            const auto title = GW::PlayerMgr::GetTitleTrack(tracks[i].title);
            if (!title)
                continue;
            const bool capped = title->max_title_rank && title->current_title_tier_index < world->title_tiers.size() &&
                world->title_tiers[title->current_title_tier_index].tier_number == title->max_title_rank;
            values[i] = {title->current_points, title->points_needed_current_rank, title->points_needed_next_rank, capped};
        }
        values[kurzick] = {world->current_kurzick, 0, world->max_kurzick};
        values[luxon] = {world->current_luxon, 0, world->max_luxon};
        const auto latest = last_update.exchange(no_track);
        size_t gained = no_track;
        for (size_t i = 0; i < values.size(); ++i) {
            const auto& value = values[i];
            if (!value.capped && value.goal <= value.start)
                continue;
            if (previous[i] && value.points > *previous[i] && (gained == no_track || i == latest))
                gained = i;
            previous[i] = value.points;
        }
        if (gained != no_track)
            selected = gained;
        std::scoped_lock lock(reputation_mutex);
        reputation = selected == no_track || !previous[selected] ? Reputation{} : Reputation{selected, values[selected]};
    }

    Reputation CurrentReputation()
    {
        // The meter and minimap must reserve the same space on the frame a reward arrives.
        static int frame = -1;
        static Reputation current;
        if (frame != ImGui::GetFrameCount()) {
            std::scoped_lock lock(reputation_mutex);
            current = options.show_reputation ? reputation : Reputation{};
            frame = ImGui::GetFrameCount();
        }
        return current;
    }

    // Party pings and drawings, received from the compass UI messages and drawn on the minimap for a few seconds.
    struct PingMarker {
        ImVec2 game{};
        uint32_t agent_id = 0;
        uint64_t start = 0;
        uint64_t duration = 3000;
        ImU32 color = 0;
    };

    struct DrawingLine {
        ImVec2 from{};
        ImVec2 to{};
        uint64_t start = 0;
    };

    std::deque<PingMarker> ping_markers;
    std::map<uint32_t, std::deque<DrawingLine>> compass_drawings;
    GW::HookEntry agent_ping_entry;
    GW::HookEntry compass_entry;
    int compass_session = 8;
    bool sending_compass = false;
    bool ctrl_ping_pressed = false;
    ImVec2 ctrl_ping_start{};

    void AddTerrainPing(const ImVec2& game, const ImU32 color)
    {
        ping_markers.push_front({game, 0, GetTickCount64(), 3000, color});
        while (ping_markers.size() > 8) {
            ping_markers.pop_back();
        }
    }

    void OnAgentPinged(GW::HookStatus*, const GW::Packet::StoC::AgentPinged* packet)
    {
        if (!packet) {
            return;
        }
        ping_markers.push_front({{}, packet->agent_id, GetTickCount64(), 3000, IM_COL32(255, 70, 60, 190)});
        while (ping_markers.size() > 8) {
            ping_markers.pop_back();
        }
    }

    void OnCompassMessage(GW::HookStatus*, const GW::UI::UIMessage message, void* wparam, void*)
    {
        if (sending_compass) {
            return;
        }
        const auto now = GetTickCount64();
        if (message == GW::UI::UIMessage::kCompassDraw) {
            const auto packet = static_cast<GW::UI::UIPacket::kCompassDraw*>(wparam);
            if (!packet || !packet->points || packet->number_of_points == 0) {
                return;
            }
            if (packet->number_of_points == 1) {
                AddTerrainPing({static_cast<float>(packet->points[0].x) * 96.f, static_cast<float>(packet->points[0].y) * 96.f}, IM_COL32(255, 255, 255, 220));
                return;
            }
            auto& lines = compass_drawings[packet->player_number];
            for (uint32_t i = 0; i + 1 < packet->number_of_points; i++) {
                lines.push_back({{static_cast<float>(packet->points[i].x) * 96.f, static_cast<float>(packet->points[i].y) * 96.f}, {static_cast<float>(packet->points[i + 1].x) * 96.f, static_cast<float>(packet->points[i + 1].y) * 96.f}, now});
            }
            while (lines.size() > 512) {
                lines.pop_front();
            }
        }
        else if (message == GW::UI::UIMessage::kCompassPing) {
            const auto packet = static_cast<GW::UI::UIPacket::kCompassPing*>(wparam);
            if (!packet) {
                return;
            }
            const auto argb = packet->color;
            const auto color = IM_COL32((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF, 200);
            AddTerrainPing({static_cast<float>(packet->point.x) * 96.f, static_cast<float>(packet->point.y) * 96.f}, color);
        }
    }

    void SendPing(const GW::Vec2f& game)
    {
        compass_session = compass_session <= 0 ? 7 : compass_session - 1;
        GW::UI::CompassPoint point(static_cast<int>(std::lround(game.x / 96.f)), static_cast<int>(std::lround(game.y / 96.f)));
        sending_compass = true;
        GW::UI::DrawOnCompass(static_cast<unsigned>(compass_session), 1, &point);
        sending_compass = false;
        AddTerrainPing({game.x, game.y}, IM_COL32(255, 235, 120, 230));
    }


    std::shared_ptr<const MapGrid::Grid> terrain_grid;
    IDirect3DTexture9** terrain_texture = nullptr;
    uint32_t terrain_version = 0;

    struct View {
        ImVec2 centre;      // where the player is, on the screen
        ImVec2 player;      // the player's position in the world
        ImVec2 forward;     // the world direction that points up the screen
        ImVec2 right;       // and the one that points right
        float pixels_per_unit = 1.f;

        [[nodiscard]] ImVec2 ToScreen(const float x, const float y) const
        {
            const auto dx = x - player.x;
            const auto dy = y - player.y;
            const auto across = dx * right.x + dy * right.y;
            const auto up = dx * forward.x + dy * forward.y;
            return {centre.x + across * pixels_per_unit, centre.y - up * pixels_per_unit};
        }

        [[nodiscard]] ImVec2 ToWorld(const ImVec2& screen) const
        {
            const auto across = (screen.x - centre.x) / pixels_per_unit;
            const auto up = (centre.y - screen.y) / pixels_per_unit;
            return {player.x + right.x * across + forward.x * up, player.y + right.y * across + forward.y * up};
        }
    };

    // A hero of your party
    bool IsPartyHero(const GW::AgentLiving* living)
    {
        const auto party = GW::PartyMgr::GetPartyInfo();
        return party && std::ranges::any_of(party->heroes, [living](const auto& member) { return member.agent_id == living->agent_id; });
    }

    // An agent's name, decoded in the background the first time it is asked for (empty until then)
    std::string AgentNameOf(const GW::AgentLiving* living)
    {
        static std::map<std::wstring, std::unique_ptr<EncString>> names;
        const auto encoded = GW::Agents::GetAgentEncName(living->agent_id);
        if (!encoded || !*encoded) {
            return {};
        }
        auto& entry = names[encoded];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded);
        }
        return entry->string();
    }

    ImU32 AgentColor(const GW::AgentLiving* agent, const bool is_target)
    {
        if (is_target) {
            return IM_COL32(255, 235, 120, 255);
        }
        if (agent->GetIsDead()) {
            return IM_COL32(110, 110, 110, 200);
        }
        if (agent->login_number != 0) {
            return IM_COL32(90, 170, 255, 255);
        }
        switch (agent->allegiance) {
            case GW::Constants::Allegiance::Ally_NonAttackable:
                return IM_COL32(90, 215, 110, 255);
            case GW::Constants::Allegiance::Neutral:
                return IM_COL32(235, 205, 90, 255);
            case GW::Constants::Allegiance::Enemy:
                return IM_COL32(230, 70, 60, 255);
            case GW::Constants::Allegiance::Spirit_Pet:
                return IM_COL32(120, 215, 195, 255);
            case GW::Constants::Allegiance::Minion:
                return IM_COL32(60, 150, 80, 255);
            default:
                return IM_COL32(170, 190, 255, 255);
        }
    }

    // Guild Wars 2's frame: square corners, a hard dark edge and the map fading into shadow just inside it
    void DrawFrame(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max, const float screen)
    {
        GwUi::HudFrame(draw_list, min, max, screen);
    }

    void DrawPlayer(ImDrawList* draw_list, const ImVec2& at, const float heading_x, const float heading_y, const float size)
    {
        // an arrow pointing the way the player faces; (heading_x, heading_y) is that direction on the screen
        const ImVec2 tip{at.x + heading_x * size * 1.6f, at.y + heading_y * size * 1.6f};
        const ImVec2 back_left{at.x - heading_x * size + heading_y * size, at.y - heading_y * size - heading_x * size};
        const ImVec2 back_right{at.x - heading_x * size - heading_y * size, at.y - heading_y * size + heading_x * size};
        const ImVec2 notch{at.x - heading_x * size * 0.35f, at.y - heading_y * size * 0.35f};
        draw_list->AddQuadFilled(tip, back_left, notch, back_right, IM_COL32(255, 245, 210, 255));
        draw_list->AddQuad(tip, back_left, notch, back_right, IM_COL32(0, 0, 0, 220), 1.2f);
    }

    void DrawStar(ImDrawList* draw_list, const ImVec2& centre, const float radius, const float rotation, const ImU32 fill, const ImU32 outline)
    {
        ImVec2 points[10];
        for (int i = 0; i < 10; i++) {
            const auto angle = rotation + static_cast<float>(i) * 0.62831853f;
            const auto length = i % 2 == 0 ? radius : radius * 0.45f;
            points[i] = {centre.x + std::cos(angle) * length, centre.y + std::sin(angle) * length};
        }
        draw_list->AddConvexPolyFilled(points, 10, fill);
        draw_list->AddPolyline(points, 10, outline, ImDrawFlags_Closed, 1.2f);
    }

    void DrawCustomMarkers(ImDrawList* draw_list, const View& view, const ImVec2& min, const ImVec2& max)
    {
        if (!options.show_toolbox_markers) {
            return;
        }
        const auto map = static_cast<int>(GW::Map::GetMapID());
        const auto scale = GwUi::Scale();
        const auto inside = [&min, &max](const ImVec2& point) {
            return point.x >= min.x - 2.f && point.x <= max.x + 2.f && point.y >= min.y - 2.f && point.y <= max.y + 2.f;
        };
        for (const auto& polygon : MarkerLibrary::Polygons()) {
            if (!polygon.visible || polygon.map != map) {
                continue;
            }
            for (size_t i = 0; i + 2 < polygon.points.size(); i += 3) {
                const auto a = view.ToScreen(polygon.points[i].x, polygon.points[i].y);
                const auto b = view.ToScreen(polygon.points[i + 1].x, polygon.points[i + 1].y);
                const auto c = view.ToScreen(polygon.points[i + 2].x, polygon.points[i + 2].y);
                if (!inside(a) && !inside(b) && !inside(c)) {
                    continue;
                }
                if (polygon.filled) {
                    draw_list->AddTriangleFilled(a, b, c, polygon.color);
                }
                else {
                    draw_list->AddTriangle(a, b, c, polygon.color, 1.f);
                }
            }
        }
        for (const auto& line : MarkerLibrary::Lines()) {
            if (!line.visible || line.map != map) {
                continue;
            }
            const auto a = view.ToScreen(line.x1, line.y1);
            const auto b = view.ToScreen(line.x2, line.y2);
            if (inside(a) || inside(b)) {
                draw_list->AddLine(a, b, line.color, std::max(1.f, 2.f * scale));
            }
        }
        for (const auto& marker : MarkerLibrary::Markers()) {
            if (!marker.visible || marker.map != map) {
                continue;
            }
            const auto at = view.ToScreen(marker.x, marker.y);
            if (!inside(at)) {
                continue;
            }
            const auto radius = std::max(3.f * scale, marker.size * view.pixels_per_unit);
            switch (marker.shape) {
                case 1: {
                    const auto half = radius;
                    draw_list->AddRectFilled({at.x - half, at.y - half}, {at.x + half, at.y + half}, marker.color);
                    draw_list->AddRect({at.x - half, at.y - half}, {at.x + half, at.y + half}, marker.color_sub);
                } break;
                case 2: {
                    const auto half = radius;
                    draw_list->AddQuadFilled({at.x, at.y - half}, {at.x + half, at.y}, {at.x, at.y + half}, {at.x - half, at.y}, marker.color);
                    draw_list->AddQuad({at.x, at.y - half}, {at.x + half, at.y}, {at.x, at.y + half}, {at.x - half, at.y}, marker.color_sub, 1.f);
                } break;
                case 3: {
                    draw_list->AddTriangleFilled({at.x, at.y - radius}, {at.x + radius, at.y + radius}, {at.x - radius, at.y + radius}, marker.color);
                    draw_list->AddTriangle({at.x, at.y - radius}, {at.x + radius, at.y + radius}, {at.x - radius, at.y + radius}, marker.color_sub, 1.f);
                } break;
                case 4: {
                    DrawStar(draw_list, at, radius, 0.f, marker.color, marker.color_sub);
                } break;
                default: {
                    draw_list->AddCircleFilled(at, radius, marker.color, 20);
                    draw_list->AddCircle(at, radius, marker.color_sub, 20, 1.f);
                } break;
            }
            const auto mouse = ImGui::GetMousePos();
            const auto dx = mouse.x - at.x;
            const auto dy = mouse.y - at.y;
            if (dx * dx + dy * dy <= radius * radius && !marker.name.empty()) {
                GwTooltip::Map(marker.name, at, [&view](const float x, const float y) { return view.ToScreen(x, y); });
            }
        }
    }

    void DrawPartyMarks(ImDrawList* draw_list, const GroundPicture::ToScreen& to_screen, const ImVec2& min, const ImVec2& max)
    {
        const auto now = GetTickCount64();
        std::erase_if(ping_markers, [now](const PingMarker& ping) { return now - ping.start > ping.duration; });
        const auto scale = GwUi::Scale();
        for (const auto& ping : ping_markers) {
            GW::Vec2f game = {ping.game.x, ping.game.y};
            if (ping.agent_id != 0) {
                const auto agent = GW::Agents::GetAgentByID(ping.agent_id);
                if (!agent) {
                    continue;
                }
                game = {agent->pos.x, agent->pos.y};
            }
            const auto at = to_screen(game.x, game.y);
            if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
                continue;
            }
            const auto age = static_cast<float>(now - ping.start) / static_cast<float>(ping.duration);
            const auto alpha = static_cast<ImU32>((1.f - age) * 255.f);
            const auto color = (ping.color & 0x00FFFFFFu) | (alpha << IM_COL32_A_SHIFT);
            const auto radius = (10.f + 14.f * age) * scale;
            draw_list->AddCircle(at, radius, color, 0, 2.f);
            draw_list->AddCircleFilled(at, 2.5f * scale, color);
        }
        for (auto& [player, lines] : compass_drawings) {
            std::erase_if(lines, [now](const DrawingLine& line) { return now - line.start > 5000; });
            for (const auto& line : lines) {
                const auto from = to_screen(line.from.x, line.from.y);
                const auto to = to_screen(line.to.x, line.to.y);
                draw_list->AddLine(from, to, IM_COL32(245, 245, 245, 190), 1.5f);
            }
        }
        std::erase_if(compass_drawings, [](const auto& entry) { return entry.second.empty(); });
    }

    // small pennants where the heroes were sent
    void DrawHeroFlags(ImDrawList* draw_list, const GroundPicture::ToScreen& to_screen, const ImVec2& min, const ImVec2& max)
    {
        const auto world = GW::GetWorldContext();
        if (!world) {
            return;
        }
        const auto scale = GwUi::Scale();
        for (const auto& flag : world->hero_flags) {
            if (!std::isfinite(flag.flag.x) || !std::isfinite(flag.flag.y)) {
                continue;
            }
            const auto at = to_screen(flag.flag.x, flag.flag.y);
            if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
                continue;
            }
            // the flag's foot is where the hero was sent
            if (MapIcons::Draw(draw_list, MapIcons::Icon::Flag, {at.x + 5.f * scale, at.y - 8.f * scale}, 18.f * scale, IM_COL32(170, 255, 180, 255))) {
                continue;
            }
            const auto height = 9.f * scale;
            draw_list->AddLine({at.x, at.y}, {at.x, at.y - height}, IM_COL32(225, 238, 210, 230), 1.4f);
            draw_list->AddTriangleFilled({at.x, at.y - height}, {at.x + 7.f * scale, at.y - height + 3.f * scale}, {at.x, at.y - height + 6.f * scale}, IM_COL32(120, 220, 140, 235));
        }
    }

    void DrawQuestMarker(ImDrawList* draw_list, const View& view, const ImVec2& min, const ImVec2& max)
    {
        const auto scale = GwUi::Scale();
        const auto seconds = static_cast<float>(GetTickCount64() % 100000) / 1000.f;
        const auto pulse = 1.f + 0.08f * std::sin(seconds * 3.f);
        std::vector<ImVec2> drawn;

        const auto draw_one = [&](const GW::Quest& quest, const bool is_active) {
            if (!std::isfinite(quest.marker.x) || !std::isfinite(quest.marker.y)) {
                return;
            }
            if (quest.map_to != GW::Map::GetMapID() && quest.map_to != GW::Constants::MapID::None) {
                return;
            }
            const auto at = view.ToScreen(quest.marker.x, quest.marker.y);
            const auto inside = at.x >= min.x + 10.f * scale && at.x <= max.x - 10.f * scale && at.y >= min.y + 10.f * scale && at.y <= max.y - 10.f * scale;
            if (!inside) {
                if (!is_active) {
                    return;
                }
                // Outside the compass range: a gold arrow on the rim pointing at the active quest.
                const ImVec2 offset{at.x - view.centre.x, at.y - view.centre.y};
                const auto length = std::sqrt(offset.x * offset.x + offset.y * offset.y);
                if (length < 1.f) {
                    return;
                }
                const ImVec2 direction{offset.x / length, offset.y / length};
                const auto half_width = (max.x - min.x) / 2.f - 13.f * scale;
                const auto half_height = (max.y - min.y) / 2.f - 13.f * scale;
                const auto t = std::min(half_width / std::max(std::abs(direction.x), 0.0001f), half_height / std::max(std::abs(direction.y), 0.0001f));
                const ImVec2 at_rim{view.centre.x + direction.x * t, view.centre.y + direction.y * t};
                const ImVec2 perpendicular{-direction.y, direction.x};
                const ImVec2 tip{at_rim.x + direction.x * 8.f * scale, at_rim.y + direction.y * 8.f * scale};
                const ImVec2 left{at_rim.x - direction.x * 5.f * scale + perpendicular.x * 6.f * scale, at_rim.y - direction.y * 5.f * scale + perpendicular.y * 6.f * scale};
                const ImVec2 right{at_rim.x - direction.x * 5.f * scale - perpendicular.x * 6.f * scale, at_rim.y - direction.y * 5.f * scale - perpendicular.y * 6.f * scale};
                draw_list->AddTriangleFilled(tip, left, right, IM_COL32(255, 235, 130, 240));
                draw_list->AddTriangle(tip, left, right, IM_COL32(0, 0, 0, 220), 1.2f);
                return;
            }
            for (const auto& other : drawn) {
                if (std::abs(other.x - at.x) < 10.f * scale && std::abs(other.y - at.y) < 10.f * scale) {
                    return;
                }
            }
            drawn.push_back(at);
            const auto color = is_active ? IM_COL32(255, 215, 90, 255) : IM_COL32(90, 230, 120, 235);
            const auto radius = (is_active ? 9.f * pulse : 6.5f) * scale;
            if (MapIcons::Draw(draw_list, MapIcons::Icon::Quest, at, radius * (is_active ? 2.8f : 2.5f), IM_COL32(255, 255, 255, is_active ? 255 : 205))) {
                return;
            }
            draw_list->AddCircleFilled(at, radius, IM_COL32(12, 18, 12, 210));
            draw_list->AddCircle(at, radius, color, 0, 1.2f);
            const auto bar = std::max(1.4f, radius * 0.22f);
            draw_list->AddRectFilled({at.x - bar / 2.f, at.y - radius * 0.55f}, {at.x + bar / 2.f, at.y + radius * 0.12f}, color);
            draw_list->AddCircleFilled({at.x, at.y + radius * 0.45f}, bar * 0.62f, color);
        };

        const auto active = QuestGuard::ActiveQuest();
        if (active) {
            draw_one(*active, true);
        }
        if (!options.show_all_quests) {
            return;
        }
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            for (const auto& quest : *log) {
                if (active && quest.quest_id == active->quest_id) {
                    continue;
                }
                draw_one(quest, false);
            }
        }
    }
} // namespace

void Minimap::DrawParty(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max)
{
    const auto player = GW::Agents::GetControlledCharacter();
    if (!player) {
        return;
    }
    DrawPartyMarks(draw_list, to_screen, min, max);
    const auto radius = 4.f * GwUi::Scale();
    const auto party = GW::PartyMgr::GetPartyInfo();
    const bool explorable = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable;
    const auto in_party = [party](const GW::AgentLiving* living) {
        if (!party) {
            return false;
        }
        if (living->login_number != 0) {
            return std::ranges::any_of(party->players, [living](const auto& member) { return member.login_number == living->login_number; });
        }
        return std::ranges::any_of(party->heroes, [living](const auto& member) { return member.agent_id == living->agent_id; }) ||
               std::ranges::any_of(party->henchmen, [living](const auto& member) { return member.agent_id == living->agent_id; });
    };
    if (const auto agents = GW::Agents::GetAgentArray()) {
        const auto target_id = GW::Agents::GetTargetId();
        for (const auto agent : *agents) {
            const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
            if (!living || living->agent_id == player->agent_id || living->allegiance == GW::Constants::Allegiance::Enemy) {
                continue;
            }
            if (GameData::IsMinionOrSpirit(living))
                continue;
            // Your party everywhere, other allies only out in the field.
            if (!in_party(living) && !(explorable && living->allegiance != GW::Constants::Allegiance::Neutral)) {
                continue;
            }
            const auto at = to_screen(living->pos.x, living->pos.y);
            if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
                continue;
            }
            // someone the game marks with an icon (a shrine's beacon), or who has a service icon of ours (a merchant, a collector), gets no dot on top of it
            if (!in_party(living) && ((options.show_game_icons && GameMapIcons::Near(living->pos.x, living->pos.y, 150.f)) || MissionMap::HasServiceAt(living->pos.x, living->pos.y))) {
                continue;
            }
            if (living->GetIsDead() && IsPartyHero(living)) {
                const auto size = radius * 4.8f;
                if (MapIcons::Draw(draw_list, MapIcons::Icon::DeadHero, at, size)) {
                    // a fallen hero is shown with their own icon, and named when the mouse is over it
                    const auto mouse = ImGui::GetMousePos();
                    if (std::abs(mouse.x - at.x) < size / 2.f && std::abs(mouse.y - at.y) < size / 2.f && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
                        const auto name = AgentNameOf(living);
                        GwTooltip::Map(name.empty() ? "A fallen hero" : name + " (fallen)", at, to_screen);
                    }
                    continue;
                }
            }
            if (!MissionMap::IsDefaultNpc(living) || !MapIcons::Draw(draw_list, MapIcons::Icon::FriendlyNpc, at, 18.f * GwUi::Scale())) {
                draw_list->AddCircleFilled(at, radius + 1.2f, IM_COL32(0, 0, 0, 200));
                draw_list->AddCircleFilled(at, radius, AgentColor(living, living->agent_id == target_id));
            }
        }
    }
    DrawHeroFlags(draw_list, to_screen, min, max);

    // you, pointing the way you face
    const auto at = to_screen(player->pos.x, player->pos.y);
    const auto ahead = to_screen(player->pos.x + std::cos(player->rotation_angle) * 1000.f, player->pos.y + std::sin(player->rotation_angle) * 1000.f);
    const auto length = std::hypot(ahead.x - at.x, ahead.y - at.y);
    if (length > 0.f) {
        DrawPlayer(draw_list, at, (ahead.x - at.x) / length, (ahead.y - at.y) / length, radius * 1.6f);
    }
}

void Minimap::Init()
{
    Settings::Register("Minimap", &options);
    CompanionWindow::RegisterPage("Minimap", ICON_FA_MAP, "The map around you, with the line to your destination", [this] { DrawPage(); }, 18.f);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::AgentPinged>(&agent_ping_entry, OnAgentPinged, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::UpdateTitle>(&title_entry, OnTitle, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::PlayerAttrUpdate>(&faction_entry, OnFaction, 0x8000);
    GW::UI::RegisterUIMessageCallback(&compass_entry, GW::UI::UIMessage::kCompassDraw, OnCompassMessage);
    GW::UI::RegisterUIMessageCallback(&compass_entry, GW::UI::UIMessage::kCompassPing, OnCompassMessage);
}

namespace {
    bool game_minimap_hidden = false;
    struct DistrictChoice;
    const DistrictChoice* CurrentDistrict();

    void SetGameDistrictHidden(bool hidden)
    {
        // The game can recreate this control when zoning. Only restore a frame we hid.
        static uint32_t hidden_id = 0;
        if (!hidden && !hidden_id)
            return;
        const auto frame = GW::UI::GetFrameByLabel(L"District");
        if (!frame || !frame->IsCreated()) {
            hidden_id = 0;
            return;
        }
        if (hidden_id != frame->frame_id)
            hidden_id = 0;
        if (hidden) {
            if (frame->IsVisible() && GW::UI::SetFrameVisible(frame, false))
                hidden_id = frame->frame_id;
        }
        else if (hidden_id && CurrentDistrict()) {
            if (frame->IsVisible() || GW::UI::SetFrameVisible(frame, true))
                hidden_id = 0;
        }
    }

    // The start of what the game keeps for its compass. It makes the parts when it first lays the compass out, and the
    // hero orders only if the party is known by then. Its keys for sending heroes somewhere do nothing without them.
    struct CompassParts {
        uint32_t flagging;
        uint32_t h0004[6];
        uint32_t frame_id;
        uint32_t h0020[8];
        void* hero_orders;
        void* canvas;
    };
    static_assert(offsetof(CompassParts, frame_id) == 0x1C && offsetof(CompassParts, hero_orders) == 0x40 && offsetof(CompassParts, canvas) == 0x44);

    // Whether there is anyone for the player to send about: the game's own conditions for making the hero orders.
    bool HasHeroOrders()
    {
        if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Explorable) {
            return false;
        }
        if (const auto world = GW::GetWorldContext(); world && world->hero_flags.valid() && world->hero_flags.size()) {
            return true;
        }
        const auto party = GW::PartyMgr::GetPartyInfo();
        return party && party->henchmen.valid() && party->henchmen.size() && GW::PartyMgr::GetIsLeader();
    }

    // Whether the compass has all it needs to go on taking orders while it is out of sight.
    bool CompassIsBuilt(GW::UI::Frame* frame, const bool orders)
    {
        const auto parts = static_cast<const CompassParts*>(GW::UI::GetFrameContext(frame));
        if (!parts) {
            return false;
        }
        if (parts->frame_id != frame->frame_id) {
            return true; // not laid out as we know it: there is nothing to wait for that we could tell
        }
        return parts->canvas && (parts->hero_orders || !orders);
    }

    // Has the game lay its compass out again, as it does when its window is moved, and failing that when it is resized.
    void LayOutCompass(GW::UI::Frame* frame, const bool resize)
    {
        if (!resize) {
            GW::UI::UIPacket::kUIPositionChanged moved{GW::UI::WindowID_Compass, GW::UI::GetWindowPosition(GW::UI::WindowID_Compass)};
            if (moved.position && moved.position->visible()) {
                GW::UI::SendUIMessage(GW::UI::UIMessage::kUIPositionChanged, &moved);
            }
            return;
        }
        const auto& position = frame->position;
        const float width = position.content_right - position.content_left, height = position.content_top - position.content_bottom;
        if (!(std::isfinite(width) && std::isfinite(height) && width >= 16.f && height >= 16.f)) {
            return;
        }
        struct {
            GW::UI::UIPacket::kResize size{};
            uint32_t rest[16]{}; // the packet is longer than what is known of it
        } packet;
        packet.size.content_width = packet.size.content_width2 = width;
        packet.size.content_height = packet.size.content_height2 = height;
        GW::UI::SendFrameUIMessage(frame, GW::UI::UIMessage::kResize, &packet);
    }

    // True once the compass can be hidden without losing the hero orders. Until then it is left (or put back) on the
    // screen, where the game lays it out; a frame or two, as a rule.
    bool CompassCanHide(GW::UI::Frame* frame)
    {
        struct Wait {
            uint32_t frame_id = 0;
            GW::Constants::MapID map{};
            bool orders = false;
            ULONGLONG since = 0;
            int tries = 0;
            bool given_up = false;
        };
        static Wait wait;
        const auto map = GW::Map::GetMapID();
        const bool orders = HasHeroOrders();
        if (wait.frame_id != frame->frame_id || wait.map != map || wait.orders != orders) {
            wait = {frame->frame_id, map, orders};
        }
        const auto now = GetTickCount64();
        if (CompassIsBuilt(frame, orders)) {
            if (wait.since) {
                Log::Log("minimap: the game's compass was ready for hero orders after %llu ms on map %u", now - wait.since, static_cast<unsigned>(map));
                wait.since = 0;
            }
            wait.tries = 0;
            wait.given_up = false;
            return true;
        }
        if (wait.given_up) {
            return true;
        }
        if (!wait.since) {
            wait.since = now;
        }
        if (!frame->IsVisible()) {
            GW::UI::SetFrameVisible(frame, true);
        }
        const auto waited = now - wait.since;
        if (wait.tries < 2 && waited > 400ull * (wait.tries + 1)) {
            LayOutCompass(frame, wait.tries == 1);
            wait.tries++;
        }
        else if (waited > 2500) {
            Log::Log("minimap: the game's compass never made its %s on map %u; hiding it regardless", orders ? "hero orders" : "canvas", static_cast<unsigned>(map));
            wait.given_up = true;
            return true;
        }
        return false;
    }

    void SetGameMinimapHidden(const bool hidden)
    {
        const auto frame = GW::UI::GetFrameByLabel(L"Compass");
        if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed()) {
            return;
        }
        if (hidden) {
            // Zoning makes the compass anew. Hidden before its first layout, it never gets its hero orders.
            if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading || !GW::Map::GetIsMapLoaded() || GW::Map::GetIsInCinematic()) {
                return;
            }
            // one the player has switched off in the game's own options is not ours to bring back
            const auto saved = GW::UI::GetWindowPosition(GW::UI::WindowID_Compass);
            if (!frame->IsVisible() && !game_minimap_hidden && saved && !saved->visible()) {
                return;
            }
            if (CompassCanHide(frame) && frame->IsVisible()) {
                GW::UI::SetFrameVisible(frame, false);
                game_minimap_hidden = true;
            }
        }
        else if (game_minimap_hidden) {
            GW::UI::SetFrameVisible(frame, true);
            game_minimap_hidden = false;
        }
    }
} // namespace

void Minimap::Update(float)
{
    UpdateReputation();
    if (!options.wide_layout) {
        // Migrate only the old defaults. A later manual resize to a square must stick.
        if (options.width == 362.f && (options.height == 363.f || options.height == 171.f)) {
            options.width = Options::default_width;
            options.height = Options::default_height;
        }
        options.wide_layout = true;
    }
    // The game shows its compass again on its own now and then, so keep it hidden while ours is up
    SetGameMinimapHidden(options.visible && options.hide_game_minimap);
    SetGameDistrictHidden(options.visible && options.show_district && CurrentDistrict());
}

void Minimap::Shutdown()
{
    SetGameDistrictHidden(false);
    SetGameMinimapHidden(false);
    GW::StoC::RemoveCallbacks(&agent_ping_entry);
    GW::StoC::RemoveCallbacks(&title_entry);
    GW::StoC::RemoveCallbacks(&faction_entry);
    GW::UI::RemoveUIMessageCallback(&compass_entry);
    ping_markers.clear();
    compass_drawings.clear();
    terrain_grid.reset();
}

void Minimap::UpdateTerrain()
{
    const auto version = MapGrid::Version();
    if (version == terrain_version && terrain_texture) {
        return;
    }
    const auto grid = MapGrid::Current();
    if (!grid) {
        return;
    }
    terrain_version = version;
    terrain_grid = grid;
    std::vector<uint32_t> pixels(grid->walkable.size());
    for (size_t i = 0; i < pixels.size(); i++) {
        pixels[i] = grid->walkable[i] == 2 ? 0x66FFFFFFu : grid->walkable[i] ? 0xFFFFFFFFu : 0x00000000u;
    }
    if (!terrain_texture) {
        terrain_texture = Textures::NewSlot();
    }
    Textures::QueueArgb(terrain_texture, std::move(pixels), grid->width, grid->height);
}

namespace {
    // How full the bags are, as Guild Wars 2 shows it: two blocks of four dots across, a dot to a slot, lit from the first
    // for as many as are filled. `corner` is the bottom right of the panel; near the left edge it goes to `otherwise`.
    void DrawBagSlots(const ImVec2& corner, const float otherwise, const float screen)
    {
        int slots = 0, filled = 0;
        for (const auto id : {GW::Constants::Bag::Backpack, GW::Constants::Bag::Belt_Pouch, GW::Constants::Bag::Bag_1, GW::Constants::Bag::Bag_2}) {
            const auto bag = GW::Items::GetBag(id);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (const auto item : bag->items) {
                slots++;
                filled += item != nullptr;
            }
        }
        if (slots == 0) {
            return;
        }
        constexpr int ACROSS = 4;
        const int block = (slots + 1) / 2;
        const int rows = (block + ACROSS - 1) / ACROSS;
        const float pitch = 6.f * screen, apart = 4.f * screen, pad = 6.f * screen;
        const ImVec2 size{pad * 2.f + pitch * ACROSS * 2.f + apart, pad * 2.f + pitch * static_cast<float>(rows)};
        ImVec2 min{std::floor(corner.x - size.x), std::floor(corner.y - size.y)};
        if (min.x < 0.f) {
            min.x = std::floor(otherwise);
        }
        const ImVec2 max{min.x + size.x, min.y + size.y};
        const auto draw_list = ImGui::GetBackgroundDrawList();
        const auto lit = Textures::FromAsset("gw2/inventory/dot_used.png");
        const auto unlit = Textures::FromAsset("gw2/inventory/dot_free.png");
        // the dot fills about a third of its picture; the rest is the shade around it
        const float reach = 6.f * screen;
        for (int i = 0; i < slots; i++) {
            const int side = i / block;
            const int at = i % block;
            const ImVec2 centre{min.x + pad + pitch * (static_cast<float>(side * ACROSS + at % ACROSS) + 0.5f) + apart * static_cast<float>(side), min.y + pad + pitch * (static_cast<float>(at / ACROSS) + 0.5f)};
            if (const auto dot = i < filled ? lit : unlit; dot && *dot) {
                draw_list->AddImage(*dot, {centre.x - reach, centre.y - reach}, {centre.x + reach, centre.y + reach}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 102)); // 40%: there to glance at, not to catch the eye
            }
        }
        if (ImGui::IsMouseHoveringRect(min, max, false) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
            GwTooltip::Tip("Bags: %d of %d slots filled, %d free", filled, slots, slots - filled);
        }
    }
} // namespace

namespace {
    using GW::Constants::District;
    struct DistrictChoice {
        District id;
        const char* code;
        const char* name;
    };
    constexpr DistrictChoice districts[] = {
        {District::American, "AE", "America - English"},
        {District::EuropeEnglish, "EE", "Europe - English"},
        {District::EuropeFrench, "FR", "Europe - French"},
        {District::EuropeGerman, "DE", "Europe - German"},
        {District::EuropeItalian, "IT", "Europe - Italian"},
        {District::EuropeSpanish, "ES", "Europe - Spanish"},
        {District::EuropePolish, "PL", "Europe - Polish"},
        {District::EuropeRussian, "RU", "Europe - Russian"},
        {District::AsiaKorean, "KR", "Asia - Korean"},
        {District::AsiaChinese, "TW", "Asia - Traditional Chinese"},
        {District::AsiaJapanese, "JP", "Asia - Japanese"},
        {District::International, "INT", "International"},
    };

    const DistrictChoice* CurrentDistrict()
    {
        using GW::Constants::ServerRegion;
        if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost || !GW::Map::GetIsMapLoaded() || GW::Map::GetIsObserving())
            return nullptr;
        const auto info = GW::Map::GetMapInfo(GW::Map::GetMapID());
        if (!info || info->GetIsGuildHall() || info->type == GW::RegionType::GuildHall || GW::Map::GetDistrict() < 1)
            return nullptr;
        const auto region = GW::Map::GetRegion();
        for (const auto& choice : districts) {
            if (GW::Map::RegionFromDistrict(choice.id) == region &&
                (region != ServerRegion::Europe || GW::Map::LanguageFromDistrict(choice.id) == GW::Map::GetLanguage()))
                return &choice;
        }
        return nullptr;
    }

    void DistrictPicker(const DistrictChoice& current, const ImVec2& anchor, bool clicked)
    {
        static auto selected = &districts[0];
        static int number = 1;
        static auto map = GW::Constants::MapID::None;
        constexpr auto popup = "##districts";
        const auto here = GW::Map::GetMapID();
        const int active = GW::Map::GetDistrict();
        if (clicked) {
            selected = &current;
            number = active;
            map = here;
            ImGui::OpenPopup(popup);
        }
        if (!ImGui::IsPopupOpen(popup))
            return;

        const auto display = ImGui::GetIO().DisplaySize;
        const float u = std::clamp(TextSizes::zone / 16.f, 0.9f, 1.25f) * std::clamp(HudLayout::Scale(display.y), 0.8f, 1.f);
        const float width = 260.f * u, height = 172.f * u;
        const auto font = Fonts::Quest();
        const float x = std::clamp(anchor.x - width, 0.f, std::max(0.f, display.x - width));
        const float y = anchor.y >= height + 4.f ? anchor.y - height - 4.f : std::min(anchor.y + 32.f, display.y - height);
        ImGui::SetNextWindowPos({x, y});
        ImGui::SetNextWindowSize({width, height});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f * u, 4.f * u});
        ImGui::PushFont(font, 15.f * u / ImGui::GetStyle().FontScaleMain);
        constexpr auto flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar;
        if (ImGui::BeginPopup(popup, flags)) {
            if (here != map)
                ImGui::CloseCurrentPopup();
            auto* draw = ImGui::GetWindowDrawList();
            const auto corner = ImGui::GetWindowPos();
            const auto at = [&](float left, float top) {
                return ImVec2{corner.x + std::round(left * u), corner.y + std::round(top * u)};
            };
            const auto label = [&](float left, float top, const char* text, ImU32 color, float size = 15.f) {
                GwUi::ShadowText(draw, font, size * u, at(left, top), color, text);
            };
            const auto button = [&](const char* text, float left, float top, float w, bool enabled) {
                const auto a = at(left, top), b = at(left + w, top + 25.f);
                ImGui::SetCursorScreenPos(a);
                ImGui::BeginDisabled(!enabled);
                const bool pressed = ImGui::InvisibleButton(text, {b.x - a.x, b.y - a.y});
                const bool hot = ImGui::IsItemHovered();
                ImGui::EndDisabled();
                const auto fill = !enabled ? IM_COL32(124, 122, 115, 210) : hot ? IM_COL32(255, 246, 204, 255) : IM_COL32(222, 213, 190, 255);
                draw->AddRectFilled(a, b, fill);
                draw->AddRect(a, b, IM_COL32_BLACK);
                const auto size = font->CalcTextSizeA(15.f * u, FLT_MAX, 0.f, text);
                draw->AddText(font, 15.f * u, {std::round((a.x + b.x - size.x) / 2.f), std::round((a.y + b.y - size.y) / 2.f)},
                              enabled ? IM_COL32_BLACK : IM_COL32(50, 49, 45, 255), text);
                return enabled && pressed;
            };

            draw->AddRectFilled(corner, at(260, 172), IM_COL32(9, 12, 14, 185));
            GwTooltip::Box(draw, corner, at(260, 172));
            if (const auto art = Textures::FromAsset("gw2/inventory/title_bar.png"); art && *art)
                draw->AddImage(*art, at(1, 1), at(259, 35), {0.f, 0.f}, {0.5f, 0.83f});
            label(13, 7, "Change district", GwUi::kCream, 20.f);
            const auto location = std::format("Current    {} {}", current.code, active);
            label(14, 39, location.c_str(), GwUi::kGold, 14.f);

            ImGui::SetCursorScreenPos(at(13, 60));
            if (ImGui::InvisibleButton("##region", {234.f * u, 26.f * u}))
                ImGui::OpenPopup("##regions");
            const bool hot = ImGui::IsItemHovered() || ImGui::IsPopupOpen("##regions");
            draw->AddRectFilled(at(13, 60), at(247, 86), IM_COL32(0, 0, 0, 212));
            draw->AddRect(at(13, 60), at(247, 86), hot ? GwUi::kGold : IM_COL32(120, 110, 93, 150));
            label(20, 65, selected->name, GwUi::kCream);
            draw->AddTriangleFilled(at(228, 70), at(240, 70), at(234, 77), hot ? GwUi::kGold : GwUi::kCream);
            if (ImGui::IsPopupOpen("##regions")) {
                const float list_height = std::round(23.f * u) * static_cast<float>(std::size(districts)) + 8.f;
                const float list_top = corner.y > list_height ? at(0, 60).y - list_height : std::min(at(0, 86).y, display.y - list_height);
                ImGui::SetNextWindowPos({at(13, 0).x, std::max(0.f, list_top)});
                ImGui::SetNextWindowSize({234.f * u, list_height});
                if (ImGui::BeginPopup("##regions", flags)) {
                    const auto start = ImGui::GetWindowPos();
                    const ImVec2 end{start.x + ImGui::GetWindowWidth(), start.y + ImGui::GetWindowHeight()};
                    const auto list = ImGui::GetWindowDrawList();
                    list->AddRectFilled(start, end, IM_COL32_BLACK);
                    GwTooltip::Box(list, start, end);
                    ImGui::SetCursorPos({4.f, 4.f});
                    for (const auto& choice : districts) {
                        const auto row = ImGui::GetCursorScreenPos();
                        const float h = std::round(23.f * u);
                        if (ImGui::InvisibleButton(choice.code, {end.x - row.x - 4.f, h})) {
                            selected = &choice;
                            number = selected == &current ? active : 1;
                            ImGui::CloseCurrentPopup();
                        }
                        if (ImGui::IsItemHovered() || selected == &choice)
                            list->AddRectFilled(row, {end.x - 4.f, row.y + h}, IM_COL32(179, 143, 67, ImGui::IsItemHovered() ? 150 : 78));
                        GwUi::ShadowText(list, font, 15.f * u, {row.x + 5.f, row.y + 4.f * u}, selected == &choice ? GwUi::kGold : GwUi::kCream, choice.name);
                        ImGui::SetCursorPosX(4.f);
                    }
                    ImGui::EndPopup();
                }
            }

            const auto count = selected == &current ? GW::Map::GetDistrictCount() : 0u;
            const auto caption = count > 1 && count >= static_cast<size_t>(active) ? std::format("District (1-{})", count) : std::string("District");
            label(14, 99, caption.c_str(), GwUi::kCream);
            if (button("-", 127, 94, 26, number > 1))
                --number;
            ImGui::SetCursorScreenPos(at(157, 94));
            ImGui::SetNextItemWidth(60.f * u);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 210));
            ImGui::PushStyleColor(ImGuiCol_Text, GwUi::kCream);
            ImGui::InputInt("##number", &number, 0, 0, ImGuiInputTextFlags_AutoSelectAll);
            ImGui::PopStyleColor(2);
            number = std::clamp(number, 1, 9999);
            if (button("+", 221, 94, 26, number < 9999))
                ++number;
            GwUi::Ornament(draw, at(13, 126), 234.f * u);
            const bool leader = GW::PartyMgr::GetIsLeader();
            const bool same = selected == &current && number == active;
            const auto action = !leader ? std::string("Party leader only") : same ? std::string("Already here") : std::format("Travel to {} {}", selected->code, number);
            if (button(action.c_str(), 13, 134, 234, leader && here == map && !same)) {
                GW::GameThread::Enqueue([here, destination = selected->id, target = number] {
                    const auto from = CurrentDistrict();
                    if (from && GW::Map::GetMapID() == here && GW::PartyMgr::GetIsLeader() &&
                        (from->id != destination || GW::Map::GetDistrict() != target))
                        GW::Map::Travel(here, destination, target);
                });
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopFont();
        ImGui::PopStyleVar(3);
    }

    bool CanChangeMode()
    {
        if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost ||
            !GW::Map::GetIsMapLoaded() || GW::Map::GetIsObserving())
            return false;
        const auto area = GW::Map::GetMapInfo(GW::Map::GetMapID());
        const auto player = GW::Agents::GetControlledCharacter();
        return area && !area->GetIsPvP() && !area->GetIsGuildHall() && area->type != GW::RegionType::GuildHall &&
               player && player->level == 20 && GW::PartyMgr::GetIsHardModeUnlocked() &&
               GW::PartyMgr::GetIsPartyLoaded() && GW::PartyMgr::GetIsLeader();
    }

    void ChangeMode(bool hard)
    {
        GW::GameThread::Enqueue([map = GW::Map::GetMapID(), hard] {
            if (CanChangeMode() && GW::Map::GetMapID() == map && GW::PartyMgr::GetIsPartyInHardMode() != hard)
                GW::PartyMgr::SetHardMode(hard);
        });
    }

    float ReputationHeight(float screen)
    {
        return std::max(4.f, std::round(6.f * screen));
    }

    void DrawReputation(ImDrawList* draw, const Reputation& current, float width, float screen)
    {
        const auto& track = tracks[current.index];
        const auto& progress = current.progress;
        const float height = ReputationHeight(screen);
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##reputation", {width, height + 2.f});
        const ImVec2 end{origin.x + width, origin.y + height};
        const ImVec2 a{origin.x + 1.f, origin.y + 1.f}, b{end.x - 1.f, end.y - 1.f};
        draw->AddRectFilled(origin, end, IM_COL32(13, 8, 4, 235));
        draw->AddRectFilled(a, b, IM_COL32(89, 68, 46, 255));
        static const auto grain = Textures::FromAsset("gw2/target/fill.png");
        static const auto trough = Textures::FromAsset("gw2/target/track.png");
        if (*trough)
            draw->AddImage(*trough, a, b, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 228, 198, 155));
        const float fraction = progress.Fraction();
        const float edge = a.x + std::round((b.x - a.x) * fraction);
        if (edge > a.x) {
            draw->AddRectFilled(a, {edge, b.y}, track.color);
            if (*grain)
                draw->AddImage(*grain, a, {edge, b.y}, {0.f, 0.f}, {fraction, 1.f}, track.color);
        }
        // A thin lit ridge above a shaded lower lip, with the glint confined to the last few pixels.
        const float ridge = a.y + 1.f;
        constexpr auto clear = IM_COL32(20, 10, 4, 0);
        constexpr auto shade = IM_COL32(20, 10, 4, 190);
        draw->AddRectFilled({a.x, a.y}, {b.x, ridge}, IM_COL32(255, 224, 172, 44));
        draw->AddRectFilledMultiColor({a.x, ridge}, b, clear, clear, shade, shade);
        if (edge > a.x) {
            const float tip = std::max(a.x, edge - std::round(9.f * screen));
            constexpr auto fade = IM_COL32(255, 240, 212, 0);
            constexpr auto bright = IM_COL32(255, 240, 212, 203);
            draw->AddRectFilledMultiColor({tip, a.y}, {edge, b.y}, fade, bright, IM_COL32(255, 232, 198, 60), fade);
            draw->AddRectFilled({std::max(a.x, edge - 2.f), a.y}, {edge, ridge + 1.f}, IM_COL32(255, 252, 227, 214));
        }
        if (ImGui::IsItemHovered()) {
            if (progress.capped)
                GwTooltip::Tip("%s\n%u points · Maximum rank", track.name, progress.points);
            else if (current.index >= kurzick)
                GwTooltip::Tip("%s\n%u / %u", track.name, progress.points, progress.goal);
            else
                GwTooltip::Tip("%s\n%u / %u points\n%u to next rank", track.name, progress.points, progress.goal, progress.goal - std::min(progress.points, progress.goal));
        }
    }
}

ImVec2 Minimap::DisplaySize()
{
    const auto screen = HudLayout::Scale(ImGui::GetIO().DisplaySize.y);
    return {std::floor(options.width * screen), std::floor(options.height * screen)};
}

std::optional<ImVec2> Minimap::DockedOrigin()
{
    if (!options.visible || !options.docked)
        return std::nullopt;
    const auto display = ImGui::GetIO().DisplaySize;
    const auto screen = HudLayout::Scale(display.y);
    const auto box = DisplaySize();
    const float extra = CurrentReputation().index == no_track ? 0.f : ReputationHeight(screen) + 2.f;
    return ImVec2{display.x - box.x, display.y - std::floor(options.bottom * screen) - box.y - extra};
}

void Minimap::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto player = GW::Agents::GetControlledCharacter();
    if (!player) {
        return;
    }
    UpdateTerrain();

    const auto scale = GwUi::Scale();
    const auto display = ImGui::GetIO().DisplaySize;
    const auto screen = HudLayout::Scale(display.y);
    const auto box = DisplaySize();
    if (const auto dock = DockedOrigin()) {
        ImGui::SetNextWindowPos(*dock, ImGuiCond_Always);
    }
    else {
        ImGui::SetNextWindowPos({display.x - box.x - 24.f, 36.f}, ImGuiCond_FirstUseEver);
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0.f, 0.f});
    auto flags = WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav);
    if (options.docked) {
        flags |= ImGuiWindowFlags_NoMove;
    }
    if (ImGui::Begin("Minimap", nullptr, flags)) {
        const auto draw_list = ImGui::GetWindowDrawList();
        if (!options.docked) {
            // a strip above the map to drag it by
            const auto grip = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##grip", {box.x, 13.f * scale});
            if (ImGui::IsItemActive() && !options.lock_move) {
                const auto delta = ImGui::GetIO().MouseDelta;
                const auto window = ImGui::GetWindowPos();
                ImGui::SetWindowPos({window.x + delta.x, window.y + delta.y});
            }
            for (int dot = -1; dot <= 1; dot++) {
                draw_list->AddCircleFilled({grip.x + box.x / 2.f + static_cast<float>(dot) * 6.f * scale, grip.y + 6.5f * scale}, 1.5f * scale, GwUi::kGoldDim);
            }
        }
        if (const auto current = CurrentReputation(); current.index != no_track)
            DrawReputation(draw_list, current, box.x, screen);
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##minimap", box, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const ImVec2 max{origin.x + box.x, origin.y + box.y};
        const auto district = options.show_district ? CurrentDistrict() : nullptr;
        const float label_size = std::clamp(TextSizes::zone, 13.f, 19.f) * screen;
        char code[24]{};
        if (district)
            snprintf(code, sizeof(code), "%s %d", district->code, GW::Map::GetDistrict());
        const float label_width = ImGui::GetFont()->CalcTextSizeA(label_size, FLT_MAX, 0.f, code).x;
        const ImVec2 label_min{max.x - label_width - 30.f * screen, max.y - label_size - 13.f * screen};
        const bool over_district = district && ImGui::IsItemHovered() && ImGui::IsMouseHoveringRect(label_min, max);
        const bool open_district = over_district && ImGui::IsItemClicked(ImGuiMouseButton_Left);
        const bool show_mode = options.show_mode && CanChangeMode();
        const bool hard = options.show_mode && GW::Map::GetIsMapLoaded() && !GW::Map::GetIsObserving() && GW::PartyMgr::GetIsPartyInHardMode();
        const float mode_width = show_mode ? ImGui::GetFont()->CalcTextSizeA(label_size, FLT_MAX, 0.f, "Normal").x + 31.f * screen
                                           : hard ? 42.f * screen : 0.f;
        const ImVec2 mode_end{district ? label_min.x : max.x - 3.f, max.y - 3.f};
        const ImVec2 mode_min{mode_end.x - mode_width, label_min.y};
        const bool over_mode = show_mode && ImGui::IsItemHovered() && ImGui::IsMouseHoveringRect(mode_min, mode_end);
        if (over_mode && ImGui::IsItemClicked(ImGuiMouseButton_Left))
            ChangeMode(!hard);
        const bool hovered = ImGui::IsItemHovered() && !over_district && !over_mode;

        // the view: centered on you, turned with the camera if that is wanted
        const auto camera = GW::CameraMgr::GetCamera();
        const auto yaw = !options.lock_rotation && camera ? camera->GetCurrentYaw() : 1.5707963f;
        View view;
        view.centre = {origin.x + box.x / 2.f, origin.y + box.y / 2.f};
        view.player = {player->pos.x, player->pos.y};
        view.forward = {std::cos(yaw), std::sin(yaw)};
        view.right = {view.forward.y, -view.forward.x};
        view.pixels_per_unit = (std::sqrt(box.x * box.y) / 2.f) / std::max(options.zoom, 200.f);

        draw_list->PushClipRect(origin, max, true);
        const auto alpha = static_cast<int>(options.opacity * 255.f);
        draw_list->AddRectFilled(origin, max, (options.background_color.value & 0x00FFFFFFu) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT));

        GroundPicture::Picture picture;
        const bool has_picture = options.terrain_texture && GroundPicture::Get(terrain_grid, picture);
        const GroundPicture::ToScreen to_screen = [&view](const float x, const float y) { return view.ToScreen(x, y); };
        if (has_picture) {
            GroundPicture::Draw(draw_list, picture, picture.whole, to_screen, options.outside_texture * options.opacity, options.outside_brightness);
        }

        if (options.show_terrain && terrain_grid && terrain_texture && *terrain_texture) {
            const auto& grid = *terrain_grid;
            const auto ground = (options.ground_color.value & 0x00FFFFFFu) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT);
            draw_list->AddImageQuad(*terrain_texture, view.ToScreen(grid.min_x, grid.min_y), view.ToScreen(grid.MaxX(), grid.min_y), view.ToScreen(grid.MaxX(), grid.MaxY()), view.ToScreen(grid.min_x, grid.MaxY()), {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}, ground);
            if (has_picture) {
                GroundPicture::Draw(draw_list, picture, picture.walkable, to_screen, options.inside_texture * options.opacity, options.inside_brightness);
            }
        }
        // ground you have not been near is shaded
        FogOfWar::Overlay(draw_list, to_screen, true);

        if (options.show_ranges) {
            for (const auto& ring : options.range_rings) {
                if (!ring.enabled) {
                    continue;
                }
                const auto radius = ring.radius * view.pixels_per_unit;
                if (radius < std::sqrt(box.x * box.x + box.y * box.y) / 2.f) {
                    draw_list->AddCircle(view.centre, radius, ring.color.value, 72, 1.2f);
                }
            }
        }

        // the route to the destination
        const auto navigation = Navigation::Snapshot();
        if (options.show_route && Navigation::GetOptions().show_on_minimap && navigation.has_destination) {
            std::vector<ImVec2> points;
            for (const auto& point : navigation.route) {
                points.push_back(view.ToScreen(point.x, point.y));
            }
            if (points.size() >= 2) {
                draw_list->AddPolyline(points.data(), static_cast<int>(points.size()), IM_COL32(0, 0, 0, 170), ImDrawFlags_None, 5.f);
                draw_list->AddPolyline(points.data(), static_cast<int>(points.size()), GwUi::kGold, ImDrawFlags_None, 2.4f);
            }
            if (!navigation.on_other_map) {
                const auto pin = view.ToScreen(navigation.destination.x, navigation.destination.y);
                if (!MapIcons::Draw(draw_list, navigation.is_quest ? MapIcons::Icon::Quest : MapIcons::Icon::CustomMarker, pin, 22.f * scale, IM_COL32_WHITE)) {
                    draw_list->AddCircleFilled(pin, 7.f, IM_COL32(0, 0, 0, 200));
                    draw_list->AddCircleFilled(pin, 5.5f, GwUi::kGold);
                    draw_list->AddCircleFilled(pin, 2.2f, IM_COL32(60, 40, 8, 255));
                }
            }
        }

        DrawCustomMarkers(draw_list, view, origin, max);
        DrawPartyMarks(draw_list, to_screen, origin, max);

        // everyone around you
        const auto target_id = GW::Agents::GetTargetId();
        const GW::AgentLiving* nearest_to_mouse = nullptr;
        float nearest_distance = 12.f * 12.f;
        const auto mouse = ImGui::GetMousePos();
        // a boss's skull is drawn after everyone else, so that no other enemy's dot is over it
        struct DeferredBoss {
            ImVec2 at;
            bool targeted;
        };
        std::vector<DeferredBoss> deferred_bosses;
        if (options.show_agents || options.show_tameable) {
            if (const auto agents = GW::Agents::GetAgentArray()) {
                for (const auto agent : *agents) {
                    if (!agent || agent->agent_id == player->agent_id) {
                        continue;
                    }
                    const auto living = agent->GetIsLivingType() ? static_cast<const GW::AgentLiving*>(agent) : nullptr;
                    if (living && GameData::IsMinionOrSpirit(living))
                        continue;
                    const bool tameable = living && options.show_tameable && MissionMap::IsTameable(living);
                    if (!options.show_agents && !tameable) {
                        continue;
                    }
                    const auto at = view.ToScreen(agent->pos.x, agent->pos.y);
                    if (at.x < origin.x - 6.f || at.x > max.x + 6.f || at.y < origin.y - 6.f || at.y > max.y + 6.f) {
                        continue;
                    }
                    if (!agent->GetIsLivingType()) {
                        if (agent->GetIsGadgetType()) {
                            const auto radius = options.agent_size * 0.85f;
                            const ImVec2 top{at.x, at.y - radius};
                            const ImVec2 right{at.x + radius, at.y};
                            const ImVec2 bottom{at.x, at.y + radius};
                            const ImVec2 left{at.x - radius, at.y};
                            draw_list->AddQuadFilled(top, right, bottom, left, IM_COL32(205, 180, 120, 235));
                            draw_list->AddQuad(top, right, bottom, left, IM_COL32(20, 18, 14, 220), 1.f);
                        }
                        continue;
                    }
                    const auto color = AgentColor(living, living->agent_id == target_id);
                    const auto radius = options.agent_size * (living->agent_id == target_id ? 1.35f : 1.f);
                    // someone with a service gets their icon instead of a dot
                    const bool has_icon = options.show_townspeople && living->login_number == 0 && living->allegiance != GW::Constants::Allegiance::Enemy && MissionMap::HasServiceAt(living->pos.x, living->pos.y);
                    const bool friendly_npc = !has_icon && MissionMap::IsDefaultNpc(living);
                    const bool boss = living->GetIsAlive() && GameData::IsBoss(living);
                    if (boss) {
                        deferred_bosses.push_back({at, living->agent_id == target_id});
                    }
                    else if (tameable) {
                        const auto paw_size = 20.f * scale;
                        if (!MapIcons::Draw(draw_list, MapIcons::Icon::Tameable, at, paw_size)) {
                            const auto font = ImGui::GetFont();
                            const auto glyph_size = paw_size * 0.75f;
                            const auto extent = font->CalcTextSizeA(glyph_size, FLT_MAX, 0.f, ICON_FA_PAW);
                            draw_list->AddText(font, glyph_size, {at.x - extent.x / 2.f, at.y - extent.y / 2.f}, IM_COL32(255, 220, 130, 255), ICON_FA_PAW);
                        }
                    }
                    else {
                        const bool fallen_hero = living->GetIsDead() && IsPartyHero(living) && MapIcons::Draw(draw_list, MapIcons::Icon::DeadHero, at, 20.f * scale);
                        const bool skull = living->allegiance == GW::Constants::Allegiance::Enemy &&
                            MapIcons::Draw(draw_list, living->GetIsDead() ? MapIcons::Icon::Corpse : MapIcons::Icon::Skull, at, (radius + 1.2f) * 2.6f);
                        if (!has_icon && !fallen_hero && !skull) {
                            if (!friendly_npc || !MapIcons::Draw(draw_list, MapIcons::Icon::FriendlyNpc, at, 18.f * scale)) {
                                draw_list->AddCircleFilled(at, radius + 1.2f, IM_COL32(0, 0, 0, 200));
                                draw_list->AddCircleFilled(at, radius, color);
                            }
                        }
                        if (living->agent_id == target_id) {
                            draw_list->AddCircle(at, has_icon || tameable || friendly_npc ? 11.f * scale : radius + 3.f, IM_COL32(255, 235, 120, 220), 0, 1.6f);
                        }
                    }
                    if (hovered) {
                        const auto distance = (mouse.x - at.x) * (mouse.x - at.x) + (mouse.y - at.y) * (mouse.y - at.y);
                        if (distance < nearest_distance) {
                            nearest_distance = distance;
                            nearest_to_mouse = living;
                        }
                    }
                }
            }
        }

        for (const auto& boss : deferred_bosses) {
            const bool drawn_boss = MapIcons::Draw(draw_list, MapIcons::BossFor(GW::Map::GetCurrentMapInfo()), boss.at, 22.f * scale);
            if (!drawn_boss) {
                const auto radius = options.agent_size * (boss.targeted ? 1.35f : 1.f);
                draw_list->AddCircleFilled(boss.at, radius + 1.2f, IM_COL32(0, 0, 0, 200));
                draw_list->AddCircleFilled(boss.at, radius, IM_COL32(205, 70, 60, 255));
            }
            if (boss.targeted) {
                draw_list->AddCircle(boss.at, drawn_boss ? 11.f * scale : options.agent_size * 1.35f + 3.f, IM_COL32(255, 235, 120, 220), 0, 1.6f);
            }
        }

        ImVec2 found{}; // where the thing under the mouse is drawn
        const auto place = MissionMap::DrawPlaces(draw_list, to_screen, origin, max, options.show_exits, options.show_chests_and_shrines, options.show_townspeople, &found);
        if (hovered && !place.empty()) {
            GwTooltip::Map(place, found, to_screen);
        }
        else if (hovered && nearest_to_mouse && nearest_to_mouse->GetIsDead() && IsPartyHero(nearest_to_mouse)) {
            const auto name = AgentNameOf(nearest_to_mouse);
            GwTooltip::Map(name.empty() ? "A fallen hero" : name + " (fallen)", to_screen(nearest_to_mouse->pos.x, nearest_to_mouse->pos.y), to_screen);
        }
        else if (hovered && nearest_to_mouse && options.show_tameable && MissionMap::IsTameable(nearest_to_mouse)) {
            const auto name = AgentNameOf(nearest_to_mouse);
            GwTooltip::Map(name.empty() ? "A tameable animal" : name + " (tameable)", to_screen(nearest_to_mouse->pos.x, nearest_to_mouse->pos.y), to_screen);
        }
        if (options.show_game_icons) {
            GameMapIcons::Draw(draw_list, to_screen, origin, max, 22.f * scale);
        }
        DrawHeroFlags(draw_list, to_screen, origin, max);
        const auto object = GameMapIcons::DrawObjects(draw_list, to_screen, origin, max, 20.f * scale, &found);
        if (hovered && !object.empty()) {
            GwTooltip::Map(object, found, to_screen);
        }
        if (const auto drop = LootBeams::DrawOnMap(draw_list, to_screen, origin, max, 15.f * scale, &found); hovered && !drop.empty()) {
            GwTooltip::Map(drop, found, to_screen);
        }

        // you, pointing the way you face
        DrawQuestMarker(draw_list, view, origin, max);
        const auto heading_world = ImVec2{std::cos(player->rotation_angle), std::sin(player->rotation_angle)};
        const auto heading_screen_x = heading_world.x * view.right.x + heading_world.y * view.right.y;
        const auto heading_screen_up = heading_world.x * view.forward.x + heading_world.y * view.forward.y;
        DrawPlayer(draw_list, view.centre, heading_screen_x, -heading_screen_up, options.agent_size * 1.5f);
        draw_list->PopClipRect();

        DrawFrame(draw_list, origin, max, screen);
        if (options.show_bag_slots) {
            DrawBagSlots({origin.x - 8.f * screen, max.y}, max.x + 8.f * screen, screen);
        }
        if (!options.lock_rotation) {
            // a small N on the edge that lies towards the true north
            const ImVec2 north{view.right.y, -view.forward.y};
            const auto t = std::min((box.x / 2.f - 11.f * scale) / std::max(std::abs(north.x), 0.0001f), (box.y / 2.f - 11.f * scale) / std::max(std::abs(north.y), 0.0001f));
            const float north_size = ImGui::GetFontSize() * TextSizes::north;
            const auto extent = ImGui::GetFont()->CalcTextSizeA(north_size, FLT_MAX, 0.f, "N");
            draw_list->AddText(ImGui::GetFont(), north_size, {view.centre.x + north.x * t - extent.x / 2.f, view.centre.y + north.y * t - extent.y / 2.f}, GwUi::kGold, "N");
        }
        if (district) {
            const bool lit = over_district || ImGui::IsPopupOpen("##districts");
            const auto ink = lit ? IM_COL32(42, 33, 18, 245) : IM_COL32(8, 10, 11, 198);
            constexpr auto clear = IM_COL32(8, 10, 11, 0);
            const ImVec2 edge{max.x - 3.f, max.y - 3.f};
            if (!show_mode)
                draw_list->AddRectFilledMultiColor({label_min.x - 20.f * screen, label_min.y}, {label_min.x, edge.y}, clear, ink, ink, clear);
            draw_list->AddRectFilled(label_min, edge, ink);
            const auto color = lit ? GwUi::kGold : GwUi::kCream;
            GwUi::ShadowText(draw_list, ImGui::GetFont(), label_size, {label_min.x + 5.f * screen, max.y - label_size - 6.f * screen}, color, code);
            const ImVec2 arrow{max.x - 13.f * screen, label_min.y + (edge.y - label_min.y) * 0.5f};
            draw_list->AddTriangleFilled({arrow.x - 4.f * screen, arrow.y - 2.f * screen}, {arrow.x + 4.f * screen, arrow.y - 2.f * screen},
                                         {arrow.x, arrow.y + 2.f * screen}, lit ? IM_COL32_WHITE : GwUi::kGold);
            if (over_district && !open_district)
                GwTooltip::Tip("%s\nDistrict %d", district->name, GW::Map::GetDistrict());
            DistrictPicker(*district, {max.x - 2.f, label_min.y}, open_district);
        }
        if (show_mode) {
            const auto ink = over_mode ? IM_COL32(42, 33, 18, 245) : IM_COL32(8, 10, 11, 198);
            constexpr auto clear = IM_COL32(8, 10, 11, 0);
            draw_list->AddRectFilledMultiColor({mode_min.x - 20.f * screen, mode_min.y}, {mode_min.x, mode_end.y}, clear, ink, ink, clear);
            draw_list->AddRectFilled(mode_min, mode_end, ink);
            if (district)
                draw_list->AddLine({mode_end.x, mode_min.y + 5.f * screen}, {mode_end.x, mode_end.y - 5.f * screen}, IM_COL32(222, 205, 157, 105));
            const float y = max.y - label_size - 6.f * screen;
            const auto tint = over_mode ? IM_COL32_WHITE : hard ? IM_COL32(255, 119, 90, 255) : GwUi::kCream;
            GwUi::ShadowText(draw_list, ImGui::GetFont(), label_size, {mode_min.x + 27.f * screen, y}, tint, hard ? "Hard" : "Normal");
            if (over_mode)
                GwTooltip::Tip("%s Mode\nClick to switch to %s Mode", hard ? "Hard" : "Normal", hard ? "Normal" : "Hard");
        }
        // Outside town only the red helmet remains, as a passive indicator.
        if (show_mode || hard) {
            constexpr uint32_t hard_mode_helm = 0x45563;
            constexpr uint32_t gold_mission_helm = 284013;
            const auto helm = hard ? GameDat::Texture(hard_mode_helm) : GameDat::Texture(gold_mission_helm, 0, GameDat::Finish::Silver);
            // The first helm is centered at U=0.25. Crop the empty sides too, or it renders at half width.
            if (helm && *helm) {
                const float side = std::round((show_mode ? 25.f : 38.f) * screen);
                const float height = std::round(side * 1.25f);
                const float y = std::round(show_mode ? (mode_min.y + mode_end.y - height) * 0.5f : mode_end.y - height);
                draw_list->AddImage(*helm, {mode_min.x, y}, {mode_min.x + side, y + height}, {0.125f, 0.1875f}, {0.375f, 0.8125f});
            }
        }
        if (options.show_zone_name) {
            // where Guild Wars 2 says whether it is day or night: the name of the place, in the bottom left
            const auto& name = GameData::MapName(GW::Map::GetMapID())->string();
            if (!name.empty()) {
                const auto font = ImGui::GetFont();
                const auto text_size = TextSizes::zone * screen;
                const ImVec2 at{origin.x + 8.f * screen, max.y - text_size - 6.f * screen};
                draw_list->PushClipRect(origin, {district || show_mode || hard ? mode_min.x - 3.f * screen : max.x, max.y}, true);
                for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(1.f, 1.f)}) {
                    draw_list->AddText(font, text_size, {at.x + offset.x, at.y + offset.y}, IM_COL32(0, 0, 0, 220), name.c_str());
                }
                draw_list->AddText(font, text_size, at, IM_COL32(232, 228, 214, 255), name.c_str());
                draw_list->PopClipRect();
            }
        }

        if (hovered) {
            auto& io = ImGui::GetIO();
            if (io.MouseWheel != 0.f) {
                options.zoom = std::clamp(options.zoom * (io.MouseWheel > 0.f ? 0.88f : 1.14f), 600.f, 7000.f);
            }
            if (options.enable_pings && io.KeyCtrl) {
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    ctrl_ping_pressed = true;
                    ctrl_ping_start = io.MousePos;
                }
                if (ctrl_ping_pressed && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    const auto dx = io.MousePos.x - ctrl_ping_start.x;
                    const auto dy = io.MousePos.y - ctrl_ping_start.y;
                    if (dx * dx + dy * dy < 25.f) {
                        const auto world = view.ToWorld(io.MousePos);
                        SendPing({world.x, world.y});
                    }
                    ctrl_ping_pressed = false;
                }
            }
            if (nearest_to_mouse && options.click_to_target && !io.KeyCtrl && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && io.MouseDragMaxDistanceSqr[0] < 16.f) {
                const auto id = nearest_to_mouse->agent_id;
                GW::GameThread::Enqueue([id] { GW::Agents::ChangeTarget(id); });
            }
        }
        if (ImVec2 click; Input::ConsumeRightClickIn(origin, max, &click) &&
            !((district || show_mode) && click.x >= mode_min.x && click.y >= label_min.y) && !ImGui::IsPopupOpen("##districts")) {
            menu_world = view.ToWorld(click);
            ImGui::OpenPopup("##minimapmenu");
        }
        GwUi::PushTheme();
        if (ImGui::BeginPopup("##minimapmenu")) {
            std::string exit_name;
            GW::Vec2f exit_game{};
            if (MissionMap::ExitInfoNear({menu_world.x, menu_world.y}, 700.f, exit_name, exit_game) && ImGui::MenuItem((std::string(ICON_FA_SIGN_OUT_ALT "  Lead me to ") + exit_name).c_str())) {
                Navigation::SetDestination({exit_game.x, exit_game.y});
            }
            if (ImGui::MenuItem(ICON_FA_ROUTE "  Navigate here")) {
                Navigation::SetDestination(menu_world);
            }
            ImGui::BeginDisabled(!Navigation::HasCustomMarker());
            if (ImGui::MenuItem(ICON_FA_TIMES "  Clear my marker")) {
                Navigation::Clear();
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::BeginDisabled(GW::Map::GetInstanceType() != GW::Constants::InstanceType::Explorable);
            if (ImGui::MenuItem(ICON_FA_FLAG "  Flag heroes here")) {
                const GW::GamePos position{menu_world.x, menu_world.y};
                GW::GameThread::Enqueue([position] { GW::PartyMgr::FlagAll(position); });
            }
            if (ImGui::BeginMenu(ICON_FA_FLAG "  Flag one hero here")) {
                const GW::GamePos position{menu_world.x, menu_world.y};
                for (uint32_t hero = 1; hero <= 7; hero++) {
                    if (ImGui::MenuItem(std::format("Hero {}", hero).c_str())) {
                        GW::GameThread::Enqueue([position, hero] { GW::PartyMgr::FlagHero(hero, position); });
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(ICON_FA_FLAG "  Clear hero flags")) {
                GW::GameThread::Enqueue([] { GW::PartyMgr::UnflagAll(); });
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        GwUi::PopTheme();
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

void Minimap::DrawPage()
{
    using namespace GwUi;
    BeginCard("Minimap", ICON_FA_MAP);
    Toggle("Show the minimap", &options.visible);
    Toggle("Keep it in the bottom right corner", &options.docked, "Where Guild Wars 2 has it. Switch off to drag it anywhere.");
    if (options.docked) {
        SliderFloat("Height above the bottom", &options.bottom, 0.f, 300.f, "%.0f px");
    }
    else {
        Toggle("Lock position", &options.lock_move, "Drag the strip above the minimap to move it.");
    }
    SliderFloat("Width", &options.width, 180.f, 700.f, "%.0f px");
    SliderFloat("Height", &options.height, 120.f, 600.f, "%.0f px", "Dimensions are in screen pixels at 1080p and above.");
    SliderFloat("Zoom", &options.zoom, 600.f, 7000.f, "%.0f gw", "How much ground the map covers, in game units. The mouse wheel over the minimap changes it too.");
    Toggle("Zone name", &options.show_zone_name);
    Toggle("District selector", &options.show_district, "Replace the game's district dropdown in towns and outposts. Click the district in the bottom right to travel.");
    Toggle("Difficulty switch", &options.show_mode, "Click Normal or Hard in town to switch modes. A red helmet marks Hard Mode in the field.");
    Toggle("Reputation bar", &options.show_reputation, "Show the last reputation or faction gained above the minimap. Hover the bar for exact progress.");
    Toggle("Bag slots beside it", &options.show_bag_slots, "A dot for every slot of your bags, lit for as many as are filled. Point at it for the numbers.");
    Toggle("Lock rotation", &options.lock_rotation, "North stays at the top. Switch off to turn the minimap with the camera.");
    Toggle("Hide the game's own minimap", &options.hide_game_minimap, "Takes the original compass off the screen while this minimap is showing.");
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Toggle("The ground", &options.show_terrain);
    Toggle("Terrain texture", &options.terrain_texture, "The zone's own grass, dirt, rock and roads, shaded so that hills and cliffs show.");
    if (options.terrain_texture) {
        SliderFloat("Walkable area: texture", &options.inside_texture, 0.f, 1.f, "%.2f", "0 is the flat ground colour.");
        SliderFloat("Walkable area: brightness", &options.inside_brightness, 0.1f, 1.f, "%.2f");
        SliderFloat("Outside: texture", &options.outside_texture, 0.f, 1.f, "%.2f", "0 is the flat background colour.");
        SliderFloat("Outside: brightness", &options.outside_brightness, 0.1f, 1.f, "%.2f");
    }
    Toggle("Everyone around you", &options.show_agents);
    Toggle("Tameable animals", &options.show_tameable, "Mark charmable animals with a paw.");
    Toggle("Exits and dungeon entrances", &options.show_exits, "Point at one to see where it leads.");
    Toggle("Chests and shrines you've seen", &options.show_chests_and_shrines);
    Toggle("Merchants and other services", &options.show_townspeople, "An icon in place of their dot.");
    Toggle("The game's own map icons", &options.show_game_icons, "Shrines, keys, locked doors, level changes and the like.");
    Toggle("Range rings", &options.show_ranges, "Earshot, spirit range and compass range around you.");
    Toggle("The line to your destination", &options.show_route);
    Toggle("Click to target", &options.click_to_target, "Left-click a dot on the minimap to target them. Right-click for the navigate menu.");
    Toggle("Party pings and drawings", &options.enable_pings, "Hold Ctrl and click the minimap to ping a spot, and the party's pings and drawings appear for a few seconds.");
    Toggle("All quest markers", &options.show_all_quests, "Show a marker for every quest in your log that is on this map, not only the active one.");
    Toggle("Toolbox custom markers", &options.show_toolbox_markers, "Draw the markers, lines and polygons from your toolbox Markers.json.");
    SliderFloat("Dot size", &options.agent_size, 2.5f, 9.f, "%.1f px");
    SliderFloat("Opacity", &options.opacity, 0.2f, 1.f, "%.2f");
    EndCard();

    BeginCard("Range rings", ICON_FA_CIRCLE);
    static constexpr const char* ring_names[] = {"Earshot", "Spellcast", "Spirit", "Spirit extended", "Compass"};
    for (size_t i = 0; i < std::size(ring_names); i++) {
        auto& ring = options.range_rings[i];
        Toggle(ring_names[i], &ring.enabled);
        if (ring.enabled) {
            SliderFloat(std::format("{} radius", ring_names[i]).c_str(), &ring.radius, 100.f, 8000.f, "%.0f gw");
            ColorRow(std::format("{} colour", ring_names[i]).c_str(), &ring.color.value);
        }
    }
    EndCard();

    BeginCard("Colors", ICON_FA_PALETTE);
    ColorRow("Ground", &options.ground_color.value);
    ColorRow("Background", &options.background_color.value);
    EndCard();
}
