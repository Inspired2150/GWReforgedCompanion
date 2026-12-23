#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <fstream>
#include <windowsx.h>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/GameplayContext.h>
#include <GWCA/Context/MapContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/NPC.h>
#include <GWCA/GameEntities/Pathing.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>
#include <GWCA/Managers/StoCMgr.h>

#include <glaze/glaze.hpp>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/Input.h"
#include "../core/MarkerLibrary.h"
#include "../core/Paths.h"
#include "../core/QuestGuard.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/GameMapIcons.h"
#include "../core/GameTooltip.h"
#include "../core/GwTooltip.h"
#include "../core/GroundPicture.h"
#include "../core/MapGrid.h"
#include "../core/MapIcons.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "LootBeams.h"
#include "Minimap.h"
#include "../core/DungeonExits.h"
#include "../core/QuestHints.h"
#include "FogOfWar.h"
#include "TargetFrame.h"
#include "MissionMap.h"
#include "Navigation.h"
#include "WorldMapConstants.h"

// These are serialised with glaze, which cannot reflect types with internal linkage.
struct MissionMapPortalEntry {
    uint32_t from_map = 0;
    uint32_t to_map = 0;
    float from_x = 0.f, from_y = 0.f, from_wm_x = 0.f, from_wm_y = 0.f;
    float to_x = 0.f, to_y = 0.f, to_wm_x = 0.f, to_wm_y = 0.f;
    int from_type = 0, to_type = 0;
    bool one_way = false;
    bool no_draw = false;
};

struct MissionMapPortalDocument {
    std::vector<MissionMapPortalEntry> connections;
};

struct MissionMapPointRecord {
    uint32_t map = 0;
    float x = 0.f;
    float y = 0.f;
    int kind = 0;
    std::string name;
};

struct MissionMapRememberedDocument {
    std::vector<MissionMapPointRecord> places;
};

struct ToolboxMissionMapSettings {
    std::optional<bool> show_walkable_terrain;
    std::optional<bool> info_exits;
    std::optional<bool> info_dungeon_entrances;
    std::optional<bool> info_levels;
    std::optional<bool> info_elite_bosses;
    std::optional<bool> info_chests_and_shrines;
    std::optional<bool> info_npcs;
    std::optional<bool> info_mobs;
    std::optional<std::string> terrain_outside_color;
    std::optional<std::string> terrain_edge_color;
    std::optional<std::string> terrain_glow_color;
    std::optional<std::string> terrain_shade_color;
    std::optional<std::string> terrain_border_color;
};

namespace {
    MissionMap::Options options;

    // The world map is 96 gwinches per unit, and its Y axis points down while the game's points up.
    constexpr float GWINCHES_PER_WORLD_MAP_UNIT = 96.f;

    constexpr float SAME_PLACE = 2500.f;

    // The chest your storage is in: the same thing to you as the Xunlai agent beside it
    bool IsStorageChest(const std::string& name)
    {
        return name == "Xunlai Chest";
    }

    constexpr clock_t SCAN_INTERVAL_MS = 500;
    constexpr clock_t SAVE_INTERVAL_MS = 10000;
    constexpr float ICON_SCALE = 1.15f;

    constexpr ImU32 PIN_COLOR = IM_COL32(95, 235, 95, 255);
    constexpr ImU32 MOB_COLOR = IM_COL32(225, 75, 68, 240);
    constexpr ImU32 EXIT_COLOR = IM_COL32(110, 200, 190, 255);
    constexpr ImU32 DUNGEON_COLOR = IM_COL32(180, 140, 230, 255);
    constexpr ImU32 BOSS_COLOR = IM_COL32(230, 190, 90, 255);
    constexpr ImU32 CHEST_COLOR = IM_COL32(220, 180, 100, 255);
    constexpr ImU32 OPENED_CHEST_COLOR = IM_COL32(110, 110, 110, 230);
    constexpr ImU32 UNCONFIRMED_COLOR = IM_COL32(165, 170, 175, 170);
    constexpr ImU32 SHRINE_COLOR = IM_COL32(170, 210, 240, 255);
    constexpr ImU32 NPC_COLOR = IM_COL32(150, 210, 140, 230);
    constexpr ImU32 TAMEABLE_COLOR = IM_COL32(255, 220, 130, 255);
    constexpr ImU32 UPPER_LEVEL_FILL = IM_COL32(235, 200, 140, 28);
    constexpr ImU32 STAIR_COLOR = IM_COL32(240, 225, 195, 200);

    enum class PointKind : uint8_t { Chest, Shrine, Npc, Lock, Statue };

    struct Point {
        GW::Vec2f game{};
        std::wstring encoded;
        std::string name;
        PointKind kind = PointKind::Npc;
        bool seen = false;
        bool opened = false; // a chest that has been used, for as long as you are here
    };

    struct Marker {
        GW::Vec2f world{};
        GW::Constants::MapID destination = GW::Constants::MapID::None;
        bool dungeon = false;
        bool via_npc = false;
        bool approximate = false; // placed from where the world map puts the dungeon's icon, not from a known entrance
        GW::Vec2f game{};         // the same spot in game units, for leading you there
        bool one_way = false;     // a portal you cannot come back through
        std::string label;        // the name of where it leads when that is part of this same map
    };

    // What a marker is called: the zone it leads to, or for a portal inside one zone the part it leads to
    std::string MarkerName(const Marker& marker)
    {
        if (!marker.label.empty()) {
            return marker.label;
        }
        return GameData::MapName(marker.destination)->string();
    }

    std::string MarkerTip(const Marker& marker)
    {
        auto text = MarkerName(marker);
        if (marker.via_npc) {
            text += "\nTravel by talking to an NPC";
        }
        if (marker.dungeon) {
            text += "\nDungeon entrance";
        }
        if (marker.destination == GW::Map::GetMapID()) {
            text += "\nPortal to another part of this area";
        }
        if (marker.one_way) {
            text += "\nOne-way: there is no coming back through it";
        }
        if (marker.approximate) {
            text += " (about here)";
        }
        text += "\nRight-click the map to be led there";
        return text;
    }

    struct LevelQuad {
        std::array<GW::Vec2f, 4> corners{};
    };

    struct Stair {
        GW::Vec2f game{};
    };

    struct View {
        ImVec2 top_left{};
        ImVec2 bottom_right{};
        ImVec2 centre{};
        float scale_x = 1.f;
        float scale_y = 1.f;
        float zoom = 1.f;
        GW::Vec2f pan{};
        GW::Vec2f anchor_world{};
        GW::Vec2f anchor_game{};
        GW::Vec2f map_world_anchor{};
        bool map_world_anchor_valid = false;
        bool valid = false;

        [[nodiscard]] GW::Vec2f GameToWorld(const GW::Vec2f& game) const
        {
            if (map_world_anchor_valid) {
                return {
                    game.x / GWINCHES_PER_WORLD_MAP_UNIT + map_world_anchor.x,
                    -game.y / GWINCHES_PER_WORLD_MAP_UNIT + map_world_anchor.y,
                };
            }
            return {
                anchor_world.x + (game.x - anchor_game.x) / GWINCHES_PER_WORLD_MAP_UNIT,
                anchor_world.y - (game.y - anchor_game.y) / GWINCHES_PER_WORLD_MAP_UNIT,
            };
        }

        [[nodiscard]] GW::Vec2f WorldToGame(const GW::Vec2f& world) const
        {
            if (map_world_anchor_valid) {
                return {
                    (world.x - map_world_anchor.x) * GWINCHES_PER_WORLD_MAP_UNIT,
                    -(world.y - map_world_anchor.y) * GWINCHES_PER_WORLD_MAP_UNIT,
                };
            }
            return {
                anchor_game.x + (world.x - anchor_world.x) * GWINCHES_PER_WORLD_MAP_UNIT,
                anchor_game.y - (world.y - anchor_world.y) * GWINCHES_PER_WORLD_MAP_UNIT,
            };
        }

        [[nodiscard]] ImVec2 WorldToScreen(const GW::Vec2f& world) const
        {
            return {
                centre.x + (world.x - pan.x) * scale_x * zoom,
                centre.y + (world.y - pan.y) * scale_y * zoom,
            };
        }

        [[nodiscard]] ImVec2 GameToScreen(const GW::Vec2f& game) const
        {
            return WorldToScreen(GameToWorld(game));
        }

        [[nodiscard]] bool Contains(const ImVec2& point) const
        {
            return point.x >= top_left.x && point.x <= bottom_right.x && point.y >= top_left.y && point.y <= bottom_right.y;
        }
    };

    std::vector<MissionMapPortalEntry> portals;
    std::vector<Marker> markers;
    std::vector<LevelQuad> upper_level;
    std::vector<Stair> stairs;
    // the portals that stand in a dungeon's floor, for the floors no connection data is known of
    std::vector<GW::Vec2f> floor_portals;
    std::vector<Point> points;
    std::map<uint32_t, std::vector<MissionMapPointRecord>> remembered;

    std::map<std::wstring, std::unique_ptr<EncString>> names;
    std::vector<std::wstring> decoded_order;

    View last_view{};
    ImVec2 mission_menu_game{};
    bool left_pressing = false;
    bool left_dragged = false;
    ImVec2 left_start{};

    GW::Constants::MapID cached_map = GW::Constants::MapID::None;
    clock_t map_cached_at = 0;
    clock_t last_scan = 0;
    clock_t last_save = 0;
    bool remembered_loaded = false;
    bool points_changed = false;
    std::string tooltip;
    ImVec2 tooltip_at{}; // where the thing it names is drawn

    struct TerrainGeometry {
        IDirect3DTexture9** texture = nullptr;
        GW::Vec2f min{};
        GW::Vec2f max{};
        bool valid = false;
    };

    TerrainGeometry terrain;
    IDirect3DTexture9** terrain_texture = nullptr; // the shading outside the walkable ground
    IDirect3DTexture9** edge_texture = nullptr;    // the line and glow along its edge
    GW::Constants::MapID terrain_map = GW::Constants::MapID::None;
    uint32_t terrain_grid_version = 0;

    void LoadPortals()
    {
        portals.clear();
        std::ifstream file(Paths::Assets() / L"mission_map" / L"portal_connections.json", std::ios::binary);
        if (!file) {
            Log::Log("mission map: portal connections not found");
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        MissionMapPortalDocument document;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
            Log::Log("mission map: could not read the portal connections");
            return;
        }
        portals = std::move(document.connections);
        Log::Log("mission map: %zu portal connections", portals.size());
    }

    // A portal connection carries both the game position and the world-map position of the same spot, which is exactly
    // the anchor that turns game coordinates into world-map coordinates for this map.
    bool MapWorldAnchor(const GW::Constants::MapID map_id, GW::Vec2f& anchor)
    {
        const auto id = static_cast<uint32_t>(map_id);
        for (const auto& connection : portals) {
            if (connection.from_map == id && (connection.from_wm_x != 0.f || connection.from_wm_y != 0.f)) {
                anchor = {connection.from_wm_x - connection.from_x / GWINCHES_PER_WORLD_MAP_UNIT, connection.from_wm_y + connection.from_y / GWINCHES_PER_WORLD_MAP_UNIT};
                return true;
            }
            if (connection.to_map == id && (connection.to_wm_x != 0.f || connection.to_wm_y != 0.f)) {
                anchor = {connection.to_wm_x - connection.to_x / GWINCHES_PER_WORLD_MAP_UNIT, connection.to_wm_y + connection.to_y / GWINCHES_PER_WORLD_MAP_UNIT};
                return true;
            }
        }
        return false;
    }

    // The fixed point comes from the map's exits. An instance can carry its map's number and still be other ground, as a
    // mission does beside the outpost it starts from; the game's own place for you on its map then disagrees with it, and
    // that place is what to go by.
    bool AnchorHolds(const GW::Vec2f& anchor, const GW::Vec2f& shown, const GW::Vec2f& at)
    {
        constexpr float SLACK = 40.f; // world map units
        static uint32_t doubted = 0;
        const auto instance = (static_cast<uint32_t>(GW::Map::GetMapID()) << 2) | static_cast<uint32_t>(GW::Map::GetInstanceType());
        if (instance == doubted) {
            return false;
        }
        if (!std::isfinite(shown.x) || !std::isfinite(shown.y) || (shown.x == 0.f && shown.y == 0.f)) {
            return true; // nothing to hold it against
        }
        const auto dx = anchor.x + at.x / GWINCHES_PER_WORLD_MAP_UNIT - shown.x;
        const auto dy = anchor.y - at.y / GWINCHES_PER_WORLD_MAP_UNIT - shown.y;
        if (dx * dx + dy * dy < SLACK * SLACK) {
            return true;
        }
        doubted = instance;
        Log::Log("mission map: map %u's exits put you %.0f, %.0f from where the game shows you; going by the game", static_cast<unsigned>(GW::Map::GetMapID()), dx, dy);
        return false;
    }

    ImU32 ParseToolboxColor(const std::string& text)
    {
        const auto value = static_cast<uint32_t>(strtoul(text.c_str(), nullptr, 0));
        const auto alpha = (value >> 24) & 0xFF;
        const auto red = (value >> 16) & 0xFF;
        const auto green = (value >> 8) & 0xFF;
        const auto blue = value & 0xFF;
        return (alpha << IM_COL32_A_SHIFT) | (blue << IM_COL32_B_SHIFT) | (green << IM_COL32_G_SHIFT) | red;
    }

    // Toolbox's Mission Map settings carry the same toggles and colours, so import them once instead of starting from
    // companion defaults (walkable terrain off, for example).
    void ImportToolboxSettings()
    {
        const auto documents = Paths::Data().parent_path();
        const auto toolbox = documents / L"GWToolboxpp";
        std::error_code error;
        if (!std::filesystem::exists(toolbox, error)) {
            return;
        }
        std::filesystem::path source;
        for (std::filesystem::recursive_directory_iterator it(toolbox, std::filesystem::directory_options::skip_permission_denied, error), end; it != end; it.increment(error)) {
            if (error) {
                break;
            }
            if (it->is_regular_file(error) && it->path().filename() == L"Mission Map.json") {
                source = it->path();
                break;
            }
        }
        if (source.empty()) {
            return;
        }
        std::ifstream file(source, std::ios::binary);
        if (!file) {
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        ToolboxMissionMapSettings document;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
            Log::Log("mission map: could not read the toolbox settings");
            return;
        }
        const auto apply = [](const auto& from, auto& to) {
            if (from) {
                to = *from;
            }
        };
        apply(document.show_walkable_terrain, options.show_walkable_terrain);
        apply(document.info_exits, options.show_exits);
        apply(document.info_dungeon_entrances, options.show_entrances);
        apply(document.info_levels, options.show_levels);
        apply(document.info_elite_bosses, options.show_bosses);
        apply(document.info_chests_and_shrines, options.show_chests_and_shrines);
        apply(document.info_npcs, options.show_npcs);
        apply(document.info_mobs, options.show_mobs);
        const auto apply_color = [](const std::optional<std::string>& from, Colors::SettingColor& to) {
            if (from) {
                to.value = ParseToolboxColor(*from);
            }
        };
        apply_color(document.terrain_outside_color, options.terrain_outside_color);
        apply_color(document.terrain_edge_color, options.terrain_edge_color);
        apply_color(document.terrain_glow_color, options.terrain_glow_color);
        Log::Log("mission map: imported the toolbox settings (walkable terrain %s)", options.show_walkable_terrain ? "on" : "off");
    }

    void LoadRemembered()
    {
        remembered.clear();
        std::ifstream file(Paths::Data() / L"mission_map_places.json", std::ios::binary);
        if (!file) {
            remembered_loaded = true;
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        MissionMapRememberedDocument document;
        const auto error = glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer);
        remembered_loaded = !error;
        if (error) {
            Log::Log("mission map: could not read the remembered places");
            return;
        }
        for (const auto& place : document.places) {
            remembered[place.map].push_back(place);
        }
    }

    void SaveRemembered()
    {
        if (!remembered_loaded) {
            return;
        }
        MissionMapRememberedDocument document;
        for (const auto& [map, places] : remembered) {
            document.places.insert(document.places.end(), places.begin(), places.end());
        }
        std::string buffer;
        if (glz::write<glz::opts{.prettify = true}>(document, buffer)) {
            return;
        }
        std::ofstream file(Paths::Data() / L"mission_map_places.json", std::ios::binary | std::ios::trunc);
        if (file) {
            file.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        }
        last_save = clock();
    }

    float DistanceSquared(const GW::Vec2f& a, const GW::Vec2f& b)
    {
        return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
    }

    bool IsDungeon(const GW::Constants::MapID map_id)
    {
        const auto info = GW::Map::GetMapInfo(map_id);
        return info && info->type == GW::RegionType::Dungeon;
    }

    const View CurrentView()
    {
        View view;
        const auto context = GW::Map::GetMissionMapContext();
        const auto gameplay = GW::GetGameplayContext();
        if (!context || !gameplay) {
            return view;
        }
        const auto frame = GW::UI::GetFrameById(context->frame_id);
        if (!frame || !frame->IsCreated() || !frame->IsVisible()) {
            return view;
        }
        const auto root = GW::UI::GetRootFrame();
        if (!root) {
            return view;
        }
        const auto top_left = frame->position.GetContentTopLeft(root);
        const auto bottom_right = frame->position.GetContentBottomRight(root);
        const auto scale = frame->position.GetViewportScale(root);
        if (!std::isfinite(top_left.x) || !std::isfinite(top_left.y) || !std::isfinite(bottom_right.x) || !std::isfinite(bottom_right.y) || !std::isfinite(scale.x) || !std::isfinite(scale.y)) {
            return view;
        }
        if (bottom_right.x <= top_left.x || bottom_right.y <= top_left.y) {
            return view;
        }
        if (!(gameplay->mission_map_zoom > 0.f) || !std::isfinite(gameplay->mission_map_zoom) || !context->h003c) {
            return view;
        }
        const auto player = GW::Agents::GetControlledCharacter();
        if (!player) {
            return view;
        }
        view.map_world_anchor_valid = MapWorldAnchor(GW::Map::GetMapID(), view.map_world_anchor) && AnchorHolds(view.map_world_anchor, context->player_mission_map_pos, {player->pos.x, player->pos.y});
        if (!view.map_world_anchor_valid && (!std::isfinite(context->player_mission_map_pos.x) || !std::isfinite(context->player_mission_map_pos.y))) {
            return view;
        }
        view.top_left = {top_left.x, top_left.y};
        view.bottom_right = {bottom_right.x, bottom_right.y};
        view.centre = {(top_left.x + bottom_right.x) / 2.f, (top_left.y + bottom_right.y) / 2.f};
        view.scale_x = scale.x;
        view.scale_y = scale.y;
        view.zoom = gameplay->mission_map_zoom;
        view.pan = context->h003c->mission_map_pan_offset;
        view.anchor_world = context->player_mission_map_pos;
        view.anchor_game = {player->pos.x, player->pos.y};
        view.valid = true;
        return view;
    }

    GW::Vec2f Center(const GW::PathingTrapezoid& trapezoid)
    {
        return {(trapezoid.XTL + trapezoid.XTR + trapezoid.XBL + trapezoid.XBR) / 4.f, (trapezoid.YT + trapezoid.YB) / 2.f};
    }

    // A dungeon level is entered from a place that is not one, or from the level above: down is further in
    bool IsDungeonEntrance(const GW::Constants::MapID map_id, const GW::Constants::MapID destination)
    {
        return IsDungeon(destination) && (!IsDungeon(map_id) || static_cast<uint32_t>(destination) > static_cast<uint32_t>(map_id));
    }

    size_t markers_from_connections = 0; // how many connections the markers were made from: more may arrive after the map loads

    void BuildMarkers(const GW::Constants::MapID map_id)
    {
        markers.clear();
        markers_from_connections = WorldMap::Connections().size();
        const auto add = [map_id](const GW::Vec2f& world, const GW::Vec2f& game, const GW::Constants::MapID destination, const bool dungeon, const bool via_npc, const bool guessed, const bool one_way = false) {
            if (destination == GW::Constants::MapID::None) {
                return;
            }
            const bool known = std::ranges::any_of(markers, [&world](const Marker& marker) {
                return DistanceSquared(marker.world, world) < 25.f * 25.f;
            });
            if (known) {
                return;
            }
            Marker marker{world, destination, dungeon, via_npc, guessed, game, one_way, {}};
            if (destination == map_id) {
                // a portal inside a zone that has parts shut off from each other (the Domain of Anguish)
                marker.label = QuestHints::PortalName(map_id, game);
                if (marker.label.empty()) {
                    marker.label = "Another part of this area";
                }
            }
            markers.push_back(std::move(marker));
        };
        // the connections as the world map has them: with the entrances that are filed under a town moved to the area (Arbor Bay's way into the
        // Shards of Orr is filed under Vlox's Falls). Those to a dungeon are kept even where the data says not to draw them: that flag is
        // how the data keeps them off the world map's route lines.
        for (const auto& connection : WorldMap::Connections()) {
            const bool to_dungeon = IsDungeon(connection.to);
            const bool from_dungeon = IsDungeon(connection.from);
            // every portal there is, also those the data keeps off the world map's route lines
            if (connection.no_position) {
                continue;
            }
            (void)to_dungeon;
            (void)from_dungeon;
            if (connection.from == map_id && connection.to != GW::Constants::MapID::None) {
                add(connection.from_world, connection.from_game, connection.to, IsDungeonEntrance(map_id, connection.to), connection.from_type == 2, connection.approximate, connection.one_way);
            }
            if (!connection.one_way && connection.to == map_id && connection.from != map_id && connection.from != GW::Constants::MapID::None && !connection.approximate) {
                add(connection.to_world, connection.to_game, connection.from, IsDungeonEntrance(map_id, connection.from), connection.to_type == 2, false);
            }
        }
        // The data knows few dungeons. Every dungeon has an icon on the world map, which stands where its entrance is, so a dungeon whose icon
        // is inside this map and has no entrance known near it gets one there, marked as a guess.
        const auto here = GW::Map::GetMapInfo(map_id);
        ImVec2 bounds_min{};
        ImVec2 bounds_max{};
        if (here && !IsDungeon(map_id) && WorldMap::Bounds(map_id, bounds_min, bounds_max)) {
            for (uint32_t id = 1; id < 900; id++) {
                const auto dungeon = static_cast<GW::Constants::MapID>(id);
                const auto info = GW::Map::GetMapInfo(dungeon);
                GW::Vec2f world{};
                if (!info || info->type != GW::RegionType::Dungeon || info->continent != here->continent || !WorldMap::MarkerPosition(dungeon, world)) {
                    continue;
                }
                if (world.x < bounds_min.x || world.x > bounds_max.x || world.y < bounds_min.y || world.y > bounds_max.y) {
                    continue;
                }
                const bool near_known = std::ranges::any_of(markers, [&world](const Marker& marker) { return marker.dungeon && DistanceSquared(marker.world, world) < 110.f * 110.f; });
                if (near_known) {
                    continue;
                }
                GW::Vec2f game{};
                WorldMap::WorldToGame(map_id, world, game);
                markers.push_back({world, dungeon, true, false, true, game, false, {}});
                Log::Log("mission map: a dungeon icon of the world map falls in this map: %u at %.0f,%.0f", id, world.x, world.y);
            }
        }
    }

    // The models of the travel portals, as GWToolbox++ knows them
    bool IsPortalModel(const GW::MapProp* prop)
    {
        const auto name = prop && prop->model_info ? prop->model_info->model_file_name : nullptr;
        if (!name || name[0] <= 0xff || name[1] <= 0xff || !(name[2] == 0 || (name[2] > 0xff && name[3] == 0))) {
            return false;
        }
        switch ((name[0] - 0xff00ff) + static_cast<uint32_t>(name[1]) * 0xff00) {
            case 0x4e6b2:
            case 0x3c5ac:
            case 0xa825:
            case 0xe723:
            case 0x858b:
            case 0x28da0:
            case 0x1c533:
            case 0x5e77a: return true;
            default: return false;
        }
    }

    void BuildFloorPortals(const GW::MapContext* context)
    {
        floor_portals.clear();
        if (!IsDungeon(cached_map) || !context || !context->props) {
            return;
        }
        for (const auto prop : context->props->propArray) {
            if (!IsPortalModel(prop)) {
                continue;
            }
            const GW::Vec2f where{prop->position.x, prop->position.y};
            // one portal is made of several pieces of scenery
            if (std::ranges::none_of(floor_portals, [&where](const GW::Vec2f& kept) { return std::hypot(kept.x - where.x, kept.y - where.y) < 600.f; })) {
                floor_portals.push_back(where);
                Log::Log("mission map: a portal on dungeon floor %u at %.0f,%.0f", static_cast<unsigned>(cached_map), where.x, where.y);
            }
        }
        if (floor_portals.empty()) {
            Log::Log("mission map: no portal of a known model on dungeon floor %u (%u pieces of scenery)", static_cast<unsigned>(cached_map), static_cast<unsigned>(context->props->propArray.size()));
        }
    }

    // Those to mark: none where the connections already say where the floor leads, and not the way out that was learned
    std::vector<GW::Vec2f> FloorPortalsToMark()
    {
        std::vector<GW::Vec2f> marked;
        if (!markers.empty()) {
            return marked;
        }
        GW::Vec2f way_out{};
        GW::Constants::MapID leads_to{};
        const bool known = DungeonExits::Find(cached_map, way_out, leads_to);
        for (const auto& portal : floor_portals) {
            if (!known || std::hypot(portal.x - way_out.x, portal.y - way_out.y) > 1500.f) {
                marked.push_back(portal);
            }
        }
        return marked;
    }

    void BuildLevels(const GW::MapContext* context)
    {
        upper_level.clear();
        stairs.clear();
        std::vector<std::pair<float, GW::Vec2f>> candidates;
        const auto path = context ? context->path : nullptr;
        if (!path || !path->staticData) {
            return;
        }
        for (const auto& plane : path->staticData->map) {
            if (plane.zplane != UINT32_MAX) {
                for (uint32_t i = 0; i < plane.trapezoid_count; i++) {
                    const auto& trapezoid = plane.trapezoids[i];
                    LevelQuad quad;
                    quad.corners = {GW::Vec2f{trapezoid.XTL, trapezoid.YT}, GW::Vec2f{trapezoid.XTR, trapezoid.YT}, GW::Vec2f{trapezoid.XBR, trapezoid.YB}, GW::Vec2f{trapezoid.XBL, trapezoid.YB}};
                    upper_level.push_back(quad);
                }
            }
            for (uint32_t i = 0; i < plane.portal_count; i++) {
                const auto& portal = plane.portals[i];
                if (portal.portal_plane == portal.neighbor_plane || (portal.flags & 0x4) || !portal.trapezoids || portal.count == 0) {
                    continue;
                }
                GW::Vec2f middle{0.f, 0.f};
                for (uint32_t j = 0; j < portal.count; j++) {
                    const auto center = Center(*portal.trapezoids[j]);
                    middle.x += center.x / static_cast<float>(portal.count);
                    middle.y += center.y / static_cast<float>(portal.count);
                }
                candidates.push_back({static_cast<float>(portal.count), middle});
            }
        }
        // Every join between two levels is a candidate, and a staircase is made of many. Only the widest are kept, and not
        // two within a good walk of each other, so a map shows its main stairs and ramps and not a scatter of them.
        std::ranges::sort(candidates, [](const auto& a, const auto& b) { return a.first > b.first; });
        constexpr float kApart = 1500.f;
        for (const auto& [weight, where] : candidates) {
            const bool crowded = std::ranges::any_of(stairs, [&](const Stair& kept) { return std::hypot(kept.game.x - where.x, kept.game.y - where.y) < kApart; });
            if (!crowded) {
                stairs.push_back({where});
            }
        }
    }

    void RestorePoints(const GW::Constants::MapID map_id)
    {
        points.clear();
        const auto entry = remembered.find(static_cast<uint32_t>(map_id));
        if (entry == remembered.end()) {
            return;
        }
        for (const auto& record : entry->second) {
            points.push_back({{record.x, record.y}, {}, record.name, IsStorageChest(record.name) ? PointKind::Npc : static_cast<PointKind>(std::clamp(record.kind, 0, 4)), false});
        }
    }

    void StorePoints()
    {
        if (cached_map == GW::Constants::MapID::None) {
            return;
        }
        auto& list = remembered[static_cast<uint32_t>(cached_map)];
        list.clear();
        for (const auto& point : points) {
            list.push_back({static_cast<uint32_t>(cached_map), point.game.x, point.game.y, static_cast<int>(point.kind), point.name});
        }
    }

    void CacheMap()
    {
        if (points_changed) {
            StorePoints();
            SaveRemembered();
            points_changed = false;
        }
        cached_map = GW::Map::GetMapID();
        BuildMarkers(cached_map);
        BuildLevels(GW::GetMapContext());
        BuildFloorPortals(GW::GetMapContext());
        RestorePoints(cached_map);
        map_cached_at = clock();
    }

    bool ContainsWord(std::string text, const std::string_view word)
    {
        std::ranges::transform(text, text.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
        return text.find(word) != std::string::npos;
    }

    const std::string& DecodedName(const std::wstring& encoded)
    {
        auto& name = names[encoded];
        if (!name) {
            name = std::make_unique<EncString>(encoded.c_str());
        }
        return name->string();
    }

    // ---- looking at braziers, to learn how a lit one differs from an unlit one ----
    // Notes in the log the scenery at each brazier and every message that moves scenery, as they change.

    std::map<std::string, std::string> object_seen;
    int object_lines = 0;
    GW::HookEntry probe_entry;

    GW::Array<GW::MapProp*>* Props()
    {
        const auto context = GW::GetMapContext();
        return context && context->props ? &context->props->propArray : nullptr;
    }

    void ProbeObjects()
    {
        const auto agents = GW::Agents::GetAgentArray();
        const auto props = Props();
        if (!agents || !props) {
            return;
        }
        for (const auto agent : *agents) {
            if (!agent || !agent->GetIsGadgetType() || object_lines > 700) {
                continue;
            }
            const auto encoded = GW::Agents::GetAgentEncName(agent->agent_id);
            if (!encoded || !ContainsWord(DecodedName(encoded), "brazier")) {
                continue;
            }
            for (const auto prop : *props) {
                if (!prop || std::hypot(prop->position.x - agent->pos.x, prop->position.y - agent->pos.y) > 120.f) {
                    continue;
                }
                const auto key = std::format("{} {}", agent->agent_id, prop->prop_index);
                const auto state = std::format("model={} appearance=0x{:X} animation=0x{:X} interactive={} opened={} object={}", prop->model_file_id, prop->appearance_bitmap, prop->animation_bits, prop->interactive_model ? 1 : 0,
                                               prop->interactive_model ? prop->interactive_model->opened : 0u, prop->prop_object_info ? prop->prop_object_info->object_id : 0u);
                auto& last = object_seen[key];
                if (last != state) {
                    last = state;
                    object_lines++;
                    Log::Log("brazier %u at %.0f,%.0f prop %u: %s", agent->agent_id, agent->pos.x, agent->pos.y, prop->prop_index, state.c_str());
                }
            }
        }
    }

    // where on the map a numbered scenery object is
    std::string PlaceOfObject(const uint32_t object_id)
    {
        if (const auto props = Props()) {
            for (const auto prop : *props) {
                if (prop && prop->prop_object_info && prop->prop_object_info->object_id == object_id) {
                    return std::format("at {:.0f},{:.0f} model {}", prop->position.x, prop->position.y, prop->model_file_id);
                }
            }
        }
        return "(place unknown)";
    }

    void OnMoveObject(GW::HookStatus*, const GW::Packet::StoC::ManipulateMapObject* packet)
    {
        if (object_lines++ < 700) {
            Log::Log("object message: %u animation %u stage %u %s", packet->object_id, packet->animation_type, packet->animation_stage, PlaceOfObject(packet->object_id).c_str());
        }
    }

    void OnObjectState(GW::HookStatus*, const GW::Packet::StoC::ManipulateMapObject2* packet)
    {
        if (object_lines++ < 700) {
            Log::Log("object message: %u state %u (%u) %s", packet->object_id, packet->state, packet->unk1, PlaceOfObject(packet->object_id).c_str());
        }
    }

    void ScanAgents()
    {
        ProbeObjects();
        const auto agents = GW::Agents::GetAgentArray();
        if (!agents) {
            return;
        }
        for (const auto agent : *agents) {
            if (!agent) {
                continue;
            }
            const bool gadget = agent->GetIsGadgetType();
            const auto living = agent->GetAsAgentLiving();
            const bool friendly = living && living->login_number == 0 && (living->allegiance == GW::Constants::Allegiance::Npc_Minipet || living->allegiance == GW::Constants::Allegiance::Ally_NonAttackable);
            const bool neutral = living && living->login_number == 0 && living->allegiance == GW::Constants::Allegiance::Neutral;
            if (!gadget && !friendly && !neutral) {
                continue;
            }
            const auto npc = friendly || neutral ? GW::Agents::GetNPCByID(living->player_number) : nullptr;
            if (npc && (npc->IsHenchman() || npc->IsHero() || npc->IsSpirit() || npc->IsMinion())) {
                continue;
            }
            const auto encoded = GW::Agents::GetAgentEncName(agent->agent_id);
            if (!encoded) {
                continue;
            }
            const std::wstring encoded_name = encoded;
            const auto& decoded = DecodedName(encoded_name);
            if (decoded.empty()) {
                continue;
            }
            // everything of this sort in the zone is marked, with its name, so that the right one can be found: the Goddess of
            // Truth's statue, the stone figures of a hall...
            const bool statue = ContainsWord(decoded, "statue") || ContainsWord(decoded, "monument") || ContainsWord(decoded, "goddess") || ContainsWord(decoded, "kormir")
                                || ContainsWord(decoded, "guardian of whispers") || ContainsWord(decoded, "seer of truth");
            if (gadget) {
                static std::set<std::pair<uint32_t, std::string>> told;
                if (told.size() < 120 && told.emplace(static_cast<uint32_t>(GW::Map::GetMapID()), decoded).second) {
                    Log::Log("mission map: gadget \"%s\" at %.0f,%.0f%s", decoded.c_str(), agent->pos.x, agent->pos.y, statue ? " (marked as a statue)" : "");
                }
            }
            if (!gadget && !friendly && !statue) {
                continue;
            }
            const bool storage = IsStorageChest(decoded);
            const bool chest = !statue && !storage && ContainsWord(decoded, "chest");
            const bool shrine = ContainsWord(decoded, "shrine");
            // "Dungeon Lock", "Boss Lock": where a dungeon's key goes
            const bool lock = gadget && !chest && !statue && ContainsWord(decoded, "lock");
            if ((gadget && !chest && !shrine && !lock && !storage && !statue) || ContainsWord(decoded, "invisible")) {
                continue;
            }
            const auto kind = statue ? PointKind::Statue : chest ? PointKind::Chest : lock ? PointKind::Lock : shrine ? PointKind::Shrine : PointKind::Npc;
            // a chest that has been used is no longer something you can interact with
            const bool opened = chest && gadget && !GW::Agents::GetAgentMatchesFlags(agent, GW::TargetFilter::Gadgets);
            const GW::Vec2f position{agent->pos.x, agent->pos.y};
            bool known = false;
            for (auto& point : points) {
                const bool same_name = point.encoded == encoded_name || (point.encoded.empty() && point.name == decoded);
                if (point.kind == kind && same_name && DistanceSquared(point.game, position) < SAME_PLACE * SAME_PLACE) {
                    point.game = position;
                    point.encoded = encoded_name;
                    point.name = decoded;
                    point.seen = true;
                    point.opened = opened;
                    known = true;
                    break;
                }
            }
            if (!known) {
                points.push_back({position, encoded_name, decoded, kind, true, opened});
                points_changed = true;
            }
        }
    }

    void BuildTerrain(const GW::Constants::MapID map_id)
    {
        terrain = {};
        terrain_map = map_id;
        terrain_grid_version = MapGrid::Version();
        const auto pathing = GW::Map::GetPathingMap();
        if (!pathing || pathing->size() == 0) {
            return;
        }
        struct Trapezoid {
            float XTL, XTR, XBL, XBR, YB, YT;
        };
        std::vector<Trapezoid> trapezoids;
        for (const auto& plane : *pathing) {
            for (uint32_t i = 0; i < plane.trapezoid_count; i++) {
                const auto& t = plane.trapezoids[i];
                trapezoids.push_back({t.XTL, t.XTR, t.XBL, t.XBR, t.YB, t.YT});
            }
        }
        if (trapezoids.empty()) {
            return;
        }

        constexpr float CELL = 40.f;
        constexpr int PADDING = 4;
        constexpr int BLUR_PASSES = 2;

        float min_x = FLT_MAX, min_y = FLT_MAX, max_x = -FLT_MAX, max_y = -FLT_MAX;
        for (const auto& t : trapezoids) {
            min_x = std::min({min_x, t.XTL, t.XBL});
            max_x = std::max({max_x, t.XTR, t.XBR});
            min_y = std::min(min_y, t.YB);
            max_y = std::max(max_y, t.YT);
        }
        if (!(max_x > min_x) || !(max_y > min_y)) {
            return;
        }

        const GW::Vec2f origin{min_x - PADDING * CELL, min_y - PADDING * CELL};
        const int width = static_cast<int>(std::ceil((max_x - min_x) / CELL)) + 2 * PADDING + 1;
        const int height = static_cast<int>(std::ceil((max_y - min_y) / CELL)) + 2 * PADDING + 1;
        std::vector<float> field(static_cast<size_t>(width) * height, 0.f);
        const auto at = [&field, width, height](const int x, const int y) {
            return x < 0 || y < 0 || x >= width || y >= height ? 0.f : field[static_cast<size_t>(y) * width + x];
        };

        // Rasterise the walkable trapezoids into cells at half a cell, then average them down and soften.
        const int sub_width = width * 2;
        const int sub_height = height * 2;
        constexpr float sub_cell = CELL / 2.f;
        const GW::Vec2f sub_origin{origin.x - sub_cell / 2.f, origin.y - sub_cell / 2.f};
        std::vector<uint8_t> covered(static_cast<size_t>(sub_width) * sub_height, 0);
        for (const auto& t : trapezoids) {
            const float rows = t.YT - t.YB;
            if (rows <= 0.f) {
                continue;
            }
            const int first_row = std::max(0, static_cast<int>(std::ceil((t.YB - sub_origin.y) / sub_cell)));
            const int last_row = std::min(sub_height - 1, static_cast<int>(std::floor((t.YT - sub_origin.y) / sub_cell)));
            for (int row = first_row; row <= last_row; row++) {
                const float blend = std::clamp((sub_origin.y + static_cast<float>(row) * sub_cell - t.YB) / rows, 0.f, 1.f);
                const float left = t.XBL + blend * (t.XTL - t.XBL);
                const float right = t.XBR + blend * (t.XTR - t.XBR);
                const int first = std::max(0, static_cast<int>(std::ceil((left - sub_origin.x) / sub_cell)));
                const int last = std::min(sub_width - 1, static_cast<int>(std::floor((right - sub_origin.x) / sub_cell)));
                for (int column = first; column <= last; column++) {
                    covered[static_cast<size_t>(row) * sub_width + column] = 1;
                }
            }
        }
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                const size_t base = static_cast<size_t>(y) * 2 * sub_width + static_cast<size_t>(x) * 2;
                const int sum = covered[base] + covered[base + 1] + covered[base + sub_width] + covered[base + sub_width + 1];
                field[static_cast<size_t>(y) * width + x] = static_cast<float>(sum) / 4.f;
            }
        }
        std::vector<float> blurred(field.size());
        for (int pass = 0; pass < BLUR_PASSES; pass++) {
            for (int y = 0; y < height; y++) {
                for (int x = 0; x < width; x++) {
                    blurred[static_cast<size_t>(y) * width + x] = (at(x - 1, y) + 2.f * at(x, y) + at(x + 1, y)) / 4.f;
                }
            }
            field.swap(blurred);
            for (int y = 0; y < height; y++) {
                for (int x = 0; x < width; x++) {
                    blurred[static_cast<size_t>(y) * width + x] = (at(x, y - 1) + 2.f * at(x, y) + at(x, y + 1)) / 4.f;
                }
            }
            field.swap(blurred);
        }

        const auto sample = [&field, width, height](const float x, const float y) {
            const auto clamped_x = std::clamp(x, 0.f, static_cast<float>(width - 1));
            const auto clamped_y = std::clamp(y, 0.f, static_cast<float>(height - 1));
            const auto x0 = static_cast<int>(clamped_x);
            const auto y0 = static_cast<int>(clamped_y);
            const auto x1 = std::min(x0 + 1, width - 1);
            const auto y1 = std::min(y0 + 1, height - 1);
            const auto fx = clamped_x - static_cast<float>(x0);
            const auto fy = clamped_y - static_cast<float>(y0);
            const auto at = [&field, width](const int px, const int py) {
                return field[static_cast<size_t>(py) * width + px];
            };
            const auto top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
            const auto bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
            return top + (bottom - top) * fy;
        };

        // Bake the field into one texture instead of drawing tens of thousands of triangles every frame. The texture
        // spans the same game-space rectangle the trapezoids were rasterised into.
        int texture_width = width;
        int texture_height = height;
        const auto longest = std::max(width, height);
        if (longest > 1600) {
            const auto factor = 1600.f / static_cast<float>(longest);
            texture_width = std::max(2, static_cast<int>(static_cast<float>(width) * factor));
            texture_height = std::max(2, static_cast<int>(static_cast<float>(height) * factor));
        }

        struct Rgba {
            float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
        };
        const auto unpack = [](const ImU32 color) {
            return Rgba{static_cast<float>(color & 0xFF) / 255.f, static_cast<float>((color >> 8) & 0xFF) / 255.f, static_cast<float>((color >> 16) & 0xFF) / 255.f, static_cast<float>((color >> 24) & 0xFF) / 255.f};
        };
        const auto blend = [](Rgba& dst, const Rgba& src) {
            const auto alpha = src.a + dst.a * (1.f - src.a);
            if (alpha <= 0.0001f) {
                dst = {};
                return;
            }
            dst.r = (src.r * src.a + dst.r * dst.a * (1.f - src.a)) / alpha;
            dst.g = (src.g * src.a + dst.g * dst.a * (1.f - src.a)) / alpha;
            dst.b = (src.b * src.a + dst.b * dst.a * (1.f - src.a)) / alpha;
            dst.a = alpha;
        };
        const auto outside = unpack(options.terrain_outside_color.value);
        const auto edge = unpack(options.terrain_edge_color.value);
        const auto glow = unpack(options.terrain_glow_color.value);

        const auto pack = [](const Rgba& color) {
            const auto byte = [](const float value) { return static_cast<uint32_t>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f); };
            return (byte(color.a) << 24) | (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b);
        };
        std::vector<uint32_t> pixels(static_cast<size_t>(texture_width) * texture_height);
        std::vector<uint32_t> lines(pixels.size());
        for (int y = 0; y < texture_height; y++) {
            const auto field_y = texture_height > 1 ? static_cast<float>(y) * static_cast<float>(height - 1) / static_cast<float>(texture_height - 1) : 0.f;
            for (int x = 0; x < texture_width; x++) {
                const auto field_x = texture_width > 1 ? static_cast<float>(x) * static_cast<float>(width - 1) / static_cast<float>(texture_width - 1) : 0.f;
                const auto value = sample(field_x, field_y);
                const auto index = static_cast<size_t>(y) * texture_width + x;
                Rgba shade;
                auto outside_part = outside;
                outside_part.a *= 1.f - std::clamp((value - 0.42f) / 0.08f, 0.f, 1.f);
                blend(shade, outside_part);
                pixels[index] = pack(shade);
                Rgba color;
                auto glow_part = glow;
                glow_part.a *= 1.f - std::clamp(std::abs(value - 0.5f) / 0.3f, 0.f, 1.f);
                blend(color, glow_part);
                auto edge_part = edge;
                edge_part.a *= 1.f - std::clamp(std::abs(value - 0.5f) / 0.08f, 0.f, 1.f);
                blend(color, edge_part);
                lines[index] = pack(color);
            }
        }
        if (!terrain_texture) {
            terrain_texture = Textures::NewSlot();
            edge_texture = Textures::NewSlot();
        }
        Textures::QueueArgb(terrain_texture, std::move(pixels), texture_width, texture_height);
        Textures::QueueArgb(edge_texture, std::move(lines), texture_width, texture_height);
        terrain.texture = terrain_texture;
        terrain.min = {origin.x, origin.y};
        terrain.max = {origin.x + static_cast<float>(width - 1) * CELL, origin.y + static_cast<float>(height - 1) * CELL};
        terrain.valid = true;
        Log::Log("mission map: walkable terrain for map %u: %dx%d texture", static_cast<unsigned>(map_id), texture_width, texture_height);
    }

    bool ground_painted = false;

    void DrawTerrain(ImDrawList* draw_list, const View& view)
    {
        const GroundPicture::ToScreen to_screen = [&view](const float x, const float y) { return view.GameToScreen({x, y}); };
        const auto lay = [&](IDirect3DTexture9* texture) {
            draw_list->AddImageQuad(
                texture,
                view.GameToScreen(terrain.min),
                view.GameToScreen({terrain.max.x, terrain.min.y}),
                view.GameToScreen(terrain.max),
                view.GameToScreen({terrain.min.x, terrain.max.y}),
                {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}, IM_COL32_WHITE);
        };
        const bool shaded = options.show_walkable_terrain && terrain.valid && terrain.texture && *terrain.texture;
        if (shaded) {
            lay(*terrain.texture);
            // the same shade over everything beyond the zone, so that it does not end in a lighter frame
            const auto a = view.GameToScreen(terrain.min);
            const auto b = view.GameToScreen(terrain.max);
            const ImVec2 low{std::min(a.x, b.x), std::min(a.y, b.y)};
            const ImVec2 high{std::max(a.x, b.x), std::max(a.y, b.y)};
            const auto shade = options.terrain_outside_color.value;
            const auto& from = view.top_left;
            const auto& to = view.bottom_right;
            const auto top = std::clamp(low.y, from.y, to.y);
            const auto bottom = std::clamp(high.y, from.y, to.y);
            if (top > from.y) {
                draw_list->AddRectFilled(from, {to.x, top}, shade);
            }
            if (bottom < to.y) {
                draw_list->AddRectFilled({from.x, bottom}, to, shade);
            }
            if (low.x > from.x) {
                draw_list->AddRectFilled({from.x, top}, {std::min(low.x, to.x), bottom}, shade);
            }
            if (high.x < to.x) {
                draw_list->AddRectFilled({std::max(high.x, from.x), top}, {to.x, bottom}, shade);
            }
        }

        GroundPicture::Picture picture;
        const auto grid = MapGrid::Current();
        const bool painted = options.terrain_texture && grid && grid->map_id == GW::Map::GetMapID() && GroundPicture::Get(grid, picture);
        if (painted) {
            GroundPicture::Draw(draw_list, picture, picture.whole, to_screen, options.outside_texture, options.outside_brightness);
            GroundPicture::Draw(draw_list, picture, picture.walkable, to_screen, options.inside_texture, options.inside_brightness);
        }
        if (shaded && options.show_edge_line && edge_texture && *edge_texture) {
            lay(*edge_texture);
        }
        ground_painted = painted;
    }

    void DrawLevels(ImDrawList* draw_list, const View& view)
    {
        const auto scale = GwUi::Scale() * ICON_SCALE;
        for (const auto& quad : upper_level) {
            const auto a = view.GameToScreen(quad.corners[0]);
            const auto b = view.GameToScreen(quad.corners[1]);
            const auto c = view.GameToScreen(quad.corners[2]);
            const auto d = view.GameToScreen(quad.corners[3]);
            if (std::max({a.x, b.x, c.x, d.x}) < view.top_left.x || std::min({a.x, b.x, c.x, d.x}) > view.bottom_right.x || std::max({a.y, b.y, c.y, d.y}) < view.top_left.y || std::min({a.y, b.y, c.y, d.y}) > view.bottom_right.y) {
                continue;
            }
            draw_list->AddQuadFilled(a, b, c, d, UPPER_LEVEL_FILL);
        }
        const auto step = 3.f * scale;
        std::vector<ImVec2> drawn;
        for (const auto& stair : stairs) {
            const auto pos = view.GameToScreen(stair.game);
            if (!view.Contains(pos)) {
                continue;
            }
            // zoomed out the stairs would crowd each other: skip one that lands on another
            if (std::ranges::any_of(drawn, [&](const ImVec2& other) { return std::hypot(other.x - pos.x, other.y - pos.y) < 60.f * scale; })) {
                continue;
            }
            drawn.push_back(pos);
            if (MapIcons::Draw(draw_list, MapIcons::Icon::Stairs, pos, 15.f * scale)) {
                continue;
            }
            const ImVec2 stair_points[] = {
                {pos.x - 1.5f * step, pos.y + step},
                {pos.x - 0.5f * step, pos.y + step},
                {pos.x - 0.5f * step, pos.y},
                {pos.x + 0.5f * step, pos.y},
                {pos.x + 0.5f * step, pos.y - step},
                {pos.x + 1.5f * step, pos.y - step},
            };
            draw_list->AddPolyline(stair_points, IM_ARRAYSIZE(stair_points), IM_COL32(0, 0, 0, 180), ImDrawFlags_None, 3.f * scale);
            draw_list->AddPolyline(stair_points, IM_ARRAYSIZE(stair_points), STAIR_COLOR, ImDrawFlags_None, 1.3f * scale);
        }
    }

    // a stone figure gets a monument, the two who tend the Goddess of Truth's a person
    const char* LandmarkGlyph(const std::string& name)
    {
        return ContainsWord(name, "statue") || ContainsWord(name, "monument") || ContainsWord(name, "goddess") ? ICON_FA_MONUMENT : ICON_FA_USER;
    }

    void Badge(ImDrawList* draw_list, const ImVec2& pos, const float radius, const char* glyph, const ImU32 color, const float scale)
    {
        draw_list->AddCircleFilled(pos, radius, IM_COL32(15, 18, 22, 190));
        draw_list->AddCircle(pos, radius, color, 0, 1.2f * scale);
        if (!glyph || !*glyph) {
            return;
        }
        const auto font = ImGui::GetFont();
        const auto size = radius * 1.2f;
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, glyph);
        draw_list->AddText(font, size, {pos.x - extent.x / 2.f, pos.y - extent.y / 2.f}, color, glyph);
    }

    void Label(ImDrawList* draw_list, const ImVec2& below, const std::string& text, const ImU32 color)
    {
        if (text.empty()) {
            return;
        }
        const auto font = ImGui::GetFont();
        const auto size = ImGui::GetFontSize() * TextSizes::mapDetail * 0.82f;
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str());
        const ImVec2 pos{below.x - extent.x / 2.f, below.y};
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 220), text.c_str());
        draw_list->AddText(font, size, pos, color, text.c_str());
    }

    void Hover(const ImVec2& pos, const float radius, const std::string& text)
    {
        if (text.empty()) {
            return;
        }
        const auto mouse = ImGui::GetMousePos();
        const auto dx = mouse.x - pos.x;
        const auto dy = mouse.y - pos.y;
        if (dx * dx + dy * dy <= radius * radius * 2.f) {
            tooltip = text;
            tooltip_at = pos;
        }
    }

    void DrawExits(ImDrawList* draw_list, const View& view)
    {
        if (cached_map == GW::Map::GetMapID() && WorldMap::Connections().size() != markers_from_connections) {
            BuildMarkers(cached_map);
        }
        const auto scale = GwUi::Scale() * ICON_SCALE;
        const auto radius = 9.f * scale;
        for (const auto& marker : markers) {
            if (marker.dungeon ? !options.show_entrances : !options.show_exits) {
                continue;
            }
            const auto pos = view.WorldToScreen(marker.world);
            if (!view.Contains(pos)) {
                continue;
            }
            const auto color = marker.dungeon ? DUNGEON_COLOR : EXIT_COLOR;
            const auto name = MarkerName(marker);
            if (!MapIcons::Draw(draw_list, marker.dungeon ? MapIcons::Icon::Dungeon : MapIcons::Icon::Exit, pos, radius * 2.5f)) {
                Badge(draw_list, pos, radius, marker.dungeon ? ICON_FA_DUNGEON : ICON_FA_SIGN_OUT_ALT, color, scale);
            }
            Label(draw_list, {pos.x, pos.y + radius}, name, color);
            Hover(pos, radius, MarkerTip(marker));
        }
        for (const auto& portal : options.show_entrances ? FloorPortalsToMark() : std::vector<GW::Vec2f>{}) {
            const auto pos = view.GameToScreen(portal);
            if (!view.Contains(pos)) {
                continue;
            }
            if (!MapIcons::Draw(draw_list, MapIcons::Icon::Dungeon, pos, radius * 2.5f)) {
                Badge(draw_list, pos, radius, ICON_FA_DUNGEON, DUNGEON_COLOR, scale);
            }
            Hover(pos, radius, "Portal to another floor");
        }
        // the way out of a dungeon, where it was found to be the last time you came in
        GW::Vec2f way_out{};
        GW::Constants::MapID leads_to{};
        if (options.show_exits && DungeonExits::Find(GW::Map::GetMapID(), way_out, leads_to)) {
            const auto pos = view.GameToScreen(way_out);
            if (view.Contains(pos)) {
                const auto name = GameData::MapName(leads_to)->string();
                if (!MapIcons::Draw(draw_list, MapIcons::Icon::Exit, pos, radius * 2.5f)) {
                    Badge(draw_list, pos, radius, ICON_FA_SIGN_OUT_ALT, EXIT_COLOR, scale);
                }
                Label(draw_list, {pos.x, pos.y + radius}, name, EXIT_COLOR);
                Hover(pos, radius, name + "\nThe way out");
            }
        }
    }

    void DrawBosses(ImDrawList* draw_list, const View& view)
    {
        const auto scale = GwUi::Scale() * ICON_SCALE;
        const auto half = 8.f * scale;
        for (const auto& boss : WorldMapConstants::elite_boss_locations) {
            if (boss.map_id != cached_map) {
                continue;
            }
            const auto texture = GameData::SkillIcon(boss.skill_id);
            for (const auto& coords : boss.coords) {
                const auto pos = view.WorldToScreen(coords);
                if (!view.Contains(pos)) {
                    continue;
                }
                const ImVec2 top_left{pos.x - half, pos.y - half};
                const ImVec2 bottom_right{pos.x + half, pos.y + half};
                if (texture && *texture) {
                    const auto uv1 = GwUi::UvCrop(*texture, {half * 2.f, half * 2.f});
                    draw_list->AddImage(*texture, top_left, bottom_right, {0.f, 0.f}, uv1, IM_COL32(255, 255, 255, 220));
                }
                draw_list->AddRect(top_left, bottom_right, BOSS_COLOR, 0.f, 0, 1.2f * scale);
                const auto& skill = GameData::SkillName(boss.skill_id)->string();
                Hover(pos, half * 1.4f, std::format("{}\n{}{}{}", boss.boss_name, skill, boss.note ? "\n" : "", boss.note ? boss.note : ""));
            }
        }
    }

    struct Service {
        const char* keyword;
        const char* glyph;
        MapIcons::Icon icon;
    };

    constexpr Service services[] = {
        {"weapon custom", ICON_FA_HAMMER, MapIcons::Icon::WeaponCrafter},
        {"weapon", nullptr, MapIcons::Icon::Weapons},
        {"armor", ICON_FA_TSHIRT, MapIcons::Icon::Armor},
        {"fashion", ICON_FA_TSHIRT, MapIcons::Icon::Fashion},
        {"rare material", ICON_FA_GEM, MapIcons::Icon::RareMaterial},
        {"material", ICON_FA_CUBES, MapIcons::Icon::Material},
        {"rare scroll", ICON_FA_SCROLL, MapIcons::Icon::Scroll},
        {"scroll", ICON_FA_SCROLL, MapIcons::Icon::Scroll},
        {"rune", ICON_FA_CERTIFICATE, MapIcons::Icon::Rune},
        {"dye", ICON_FA_TINT, MapIcons::Icon::Dye},
        {"merchant", ICON_FA_SHOPPING_BAG, MapIcons::Icon::Merchant},
        {"collector", ICON_FA_EXCHANGE_ALT, MapIcons::Icon::Trader},
        {"requisition", ICON_FA_EXCHANGE_ALT, MapIcons::Icon::Trader},
        {"skill", ICON_FA_BOOK, MapIcons::Icon::SkillTrainer},
        {"guild", ICON_FA_FLAG, MapIcons::Icon::Guild},
        {"storage", ICON_FA_ARCHIVE, MapIcons::Icon::Bank},
        {"priest", ICON_FA_PRAYING_HANDS, MapIcons::Icon::Priest},
    };

    const char* ServiceTag(const std::string& name, const char*& glyph, MapIcons::Icon& icon)
    {
        if (IsStorageChest(name)) {
            glyph = ICON_FA_ARCHIVE;
            icon = MapIcons::Icon::Bank;
            return "storage";
        }
        const auto open = name.find('[');
        if (open == std::string::npos) {
            return nullptr;
        }
        const auto tag = name.substr(open);
        for (const auto& service : services) {
            if (ContainsWord(tag, service.keyword)) {
                glyph = service.glyph;
                icon = service.icon;
                return service.keyword;
            }
        }
        // A tag we do not know a service for is not worth one of the big map icons on every such NPC.
        return nullptr;
    }

    // Every species that can become an animal companion, plus the pre-Searing Strider (the Moa Bird's model).
    constexpr const char* tameable_species[] = {
        "albino rat", "black bear", "black moa", "black widow", "black wolf", "brown bear", "crane", "crocodile", "dune lizard", "flamingo", "hound of balthazar",
        "hyena", "iguana", "jahai rat", "jingle bear", "lion", "lioness", "lurker", "lynx", "melandru's stalker", "moa bird", "moss spider", "mountain eagle",
        "panda", "phoenix", "polar bear", "racing beetle", "rainbow phoenix", "raven", "reef lurker", "strider", "tiger", "warthog", "white crab", "white jingle moa",
        "white moa", "white tiger", "white wolf", "wolf",
    };

    bool HasWord(const std::string& text, const std::string_view word)
    {
        for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
            const bool left = at == 0 || !std::isalnum(static_cast<unsigned char>(text[at - 1]));
            const auto end = at + word.size();
            const bool right = end >= text.size() || !std::isalnum(static_cast<unsigned char>(text[end]));
            if (left && right) {
                return true;
            }
        }
        return false;
    }

    bool IsTameableName(const std::string& agent_name)
    {
        std::string lower = agent_name;
        std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.starts_with("pet - ") || lower.starts_with("pet -") || lower.starts_with("pet:")) {
            return false;
        }
        return std::ranges::any_of(tameable_species, [&](const char* species) { return HasWord(lower, species); });
    }

    // Storage is found in towns and outposts only. A mission's map is also its outpost's, so what was seen there is not
    // to be shown once the mission is under way.
    bool IsStorageLeftInTown(const Point& point)
    {
        const char* glyph = nullptr;
        auto icon = MapIcons::Icon::Npc;
        return !point.seen && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable && ServiceTag(point.name, glyph, icon) && icon == MapIcons::Icon::Bank;
    }

    // Storage chests stand in pairs and rows: the first of them in a spot is marked, and the others near it are not
    bool IsRepeatedBank(const Point& point, std::vector<GW::Vec2f>& drawn)
    {
        const char* glyph = nullptr;
        auto icon = MapIcons::Icon::Npc;
        if (!ServiceTag(point.name, glyph, icon) || icon != MapIcons::Icon::Bank) {
            return false;
        }
        constexpr float kSame = 450.f;
        if (std::ranges::any_of(drawn, [&](const GW::Vec2f& other) { return DistanceSquared(other, point.game) < kSame * kSame; })) {
            return true;
        }
        drawn.push_back(point.game);
        return false;
    }

    void SwordBadge(ImDrawList* draw_list, const ImVec2& pos, const float radius, const ImU32 color, const float scale)
    {
        Badge(draw_list, pos, radius, "", color, scale);
        const auto at = [&pos, radius](const float x, const float y) {
            return ImVec2(pos.x + radius * x, pos.y + radius * y);
        };
        draw_list->AddLine(at(-0.25f, 0.25f), at(0.55f, -0.55f), color, radius * 0.22f);
        draw_list->AddLine(at(-0.5f, 0.0f), at(0.0f, 0.5f), color, radius * 0.18f);
        draw_list->AddLine(at(-0.25f, 0.25f), at(-0.55f, 0.55f), color, radius * 0.2f);
    }

    void DrawPoints(ImDrawList* draw_list, const View& view)
    {
        const auto scale = GwUi::Scale() * ICON_SCALE;
        const auto radius = 9.f * scale;
        std::vector<GW::Vec2f> drawn_banks;
        struct LiveNpc {
            std::wstring encoded;
            GW::Vec2f pos{};
        };
        std::vector<LiveNpc> live_npcs;
        if (const auto agents = GW::Agents::GetAgentArray()) {
            for (const auto agent : *agents) {
                const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
                if (!living || !MissionMap::IsDefaultNpc(living)) {
                    continue;
                }
                if (const auto encoded = GW::Agents::GetAgentEncName(agent->agent_id); encoded && *encoded) {
                    live_npcs.push_back({encoded, {agent->pos.x, agent->pos.y}});
                }
            }
        }
        for (const auto& point : points) {
            if (point.kind == PointKind::Npc ? !options.show_npcs : !options.show_chests_and_shrines) {
                continue;
            }
            if (point.kind == PointKind::Npc && !point.encoded.empty()) {
                const char* glyph = nullptr;
                auto icon = MapIcons::Icon::Npc;
                const bool service = ServiceTag(point.name, glyph, icon) != nullptr;
                if (!service) {
                    const bool live = std::ranges::any_of(live_npcs, [&point](const LiveNpc& npc) {
                        return npc.encoded == point.encoded && DistanceSquared(npc.pos, point.game) < 400.f * 400.f;
                    });
                    if (live) {
                        continue; // in range: the agent pass draws it at the live position
                    }
                }
            }
            if (point.kind != PointKind::Chest && ground_painted && options.show_game_icons && GameMapIcons::Near(point.game.x, point.game.y, 250.f)) {
                continue;
            }
            if (point.kind == PointKind::Npc && (IsStorageLeftInTown(point) || IsRepeatedBank(point, drawn_banks))) {
                continue;
            }
            const auto pos = view.GameToScreen(point.game);
            if (!view.Contains(pos)) {
                continue;
            }
            const auto shade = point.seen ? 255u : 150u;
            const auto tint = [shade](const ImU32 color) {
                return (color & 0x00FFFFFFu) | (shade << IM_COL32_A_SHIFT);
            };
            const auto hover_text = std::format("{}{}{}", point.name, point.opened ? " (opened)" : "", point.seen ? "" : "\nRemembered from an earlier visit");
            if (point.kind == PointKind::Npc) {
                const char* glyph = nullptr;
                auto icon = MapIcons::Icon::Npc;
                const bool usable = ServiceTag(point.name, glyph, icon) != nullptr;
                const auto faded = IM_COL32(255, 255, 255, static_cast<int>(shade));
                if (!usable) {
                    if (!MapIcons::Draw(draw_list, MapIcons::Icon::FriendlyNpc, pos, radius * 2.4f, IM_COL32(255, 255, 255, static_cast<int>(shade)))) {
                        draw_list->AddCircleFilled(pos, 3.f * scale, tint(NPC_COLOR));
                        draw_list->AddCircle(pos, 3.f * scale, IM_COL32(0, 0, 0, 200));
                    }
                }
                else if (MapIcons::Draw(draw_list, icon, pos, radius * 2.4f, faded)) {
                    // drawn
                }
                else if (glyph) {
                    Badge(draw_list, pos, radius, glyph, tint(NPC_COLOR), scale);
                }
                else {
                    SwordBadge(draw_list, pos, radius, tint(NPC_COLOR), scale);
                }
            }
            else if (point.kind == PointKind::Statue) {
                Badge(draw_list, pos, radius, LandmarkGlyph(point.name), tint(IM_COL32(236, 206, 120, 255)), scale);
                const auto size = TextSizes::mapLabel * scale;
                const ImVec2 at{pos.x + radius + 4.f * scale, pos.y - size / 2.f};
                draw_list->AddText(ImGui::GetFont(), size, {at.x + 1.f, at.y + 1.f}, IM_COL32(0, 0, 0, 220), point.name.c_str());
                draw_list->AddText(ImGui::GetFont(), size, at, tint(IM_COL32(246, 232, 190, 255)), point.name.c_str());
            }
            else {
                const bool chest = point.kind == PointKind::Chest;
                const auto icon = point.kind == PointKind::Lock ? MapIcons::Icon::Lock : !chest ? MapIcons::Icon::Shrine : MapIcons::IsDungeonChest(point.name) ? MapIcons::Icon::DungeonChest : point.opened ? MapIcons::Icon::ChestOpened : MapIcons::Icon::Chest;
                if (!MapIcons::Draw(draw_list, icon, pos, radius * 2.4f, IM_COL32(255, 255, 255, static_cast<int>(shade)))) {
                    Badge(draw_list, pos, radius, chest ? ICON_FA_BOX : ICON_FA_PRAYING_HANDS, tint(chest ? CHEST_COLOR : SHRINE_COLOR), scale);
                }
            }
            Hover(pos, radius, hover_text);
        }
    }

    void DrawToolboxMarkers(ImDrawList* draw_list, const View& view)
    {
        if (!options.show_toolbox_markers) {
            return;
        }
        const auto map = static_cast<int>(GW::Map::GetMapID());
        const auto scale = GwUi::Scale();
        const auto pixels_per_unit = view.scale_x * view.zoom / GWINCHES_PER_WORLD_MAP_UNIT;
        for (const auto& polygon : MarkerLibrary::Polygons()) {
            if (!polygon.visible || polygon.map != map) {
                continue;
            }
            for (size_t i = 0; i + 2 < polygon.points.size(); i += 3) {
                const auto a = view.GameToScreen({polygon.points[i].x, polygon.points[i].y});
                const auto b = view.GameToScreen({polygon.points[i + 1].x, polygon.points[i + 1].y});
                const auto c = view.GameToScreen({polygon.points[i + 2].x, polygon.points[i + 2].y});
                if (!view.Contains(a) && !view.Contains(b) && !view.Contains(c)) {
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
            const auto a = view.GameToScreen({line.x1, line.y1});
            const auto b = view.GameToScreen({line.x2, line.y2});
            if (view.Contains(a) || view.Contains(b)) {
                draw_list->AddLine(a, b, line.color, std::max(1.f, 2.f * scale));
            }
        }
        for (const auto& marker : MarkerLibrary::Markers()) {
            if (!marker.visible || marker.map != map) {
                continue;
            }
            const auto at = view.GameToScreen({marker.x, marker.y});
            if (!view.Contains(at)) {
                continue;
            }
            const auto radius = std::max(3.f * scale, marker.size * pixels_per_unit);
            switch (marker.shape) {
                case 1: {
                    draw_list->AddRectFilled({at.x - radius, at.y - radius}, {at.x + radius, at.y + radius}, marker.color);
                    draw_list->AddRect({at.x - radius, at.y - radius}, {at.x + radius, at.y + radius}, marker.color_sub);
                } break;
                case 2: {
                    draw_list->AddQuadFilled({at.x, at.y - radius}, {at.x + radius, at.y}, {at.x, at.y + radius}, {at.x - radius, at.y}, marker.color);
                    draw_list->AddQuad({at.x, at.y - radius}, {at.x + radius, at.y}, {at.x, at.y + radius}, {at.x - radius, at.y}, marker.color_sub, 1.f);
                } break;
                case 3: {
                    draw_list->AddTriangleFilled({at.x, at.y - radius}, {at.x + radius, at.y + radius}, {at.x - radius, at.y + radius}, marker.color);
                    draw_list->AddTriangle({at.x, at.y - radius}, {at.x + radius, at.y + radius}, {at.x - radius, at.y + radius}, marker.color_sub, 1.f);
                } break;
                default: {
                    draw_list->AddCircleFilled(at, radius, marker.color, 20);
                    draw_list->AddCircle(at, radius, marker.color_sub, 20, 1.f);
                } break;
            }
            Hover(at, radius, marker.name);
        }
    }

    void DrawQuestMarkers(ImDrawList* draw_list, const View& view)
    {
        const auto scale = GwUi::Scale() * ICON_SCALE;
        const auto radius = 8.f * scale;
        const auto draw_one = [&](const GW::Quest& quest, const bool is_active) {
            if (quest.map_to != GW::Map::GetMapID() && quest.map_to != GW::Constants::MapID::None) {
                return;
            }
            const auto at = view.GameToScreen({quest.marker.x, quest.marker.y});
            if (!view.Contains(at)) {
                return;
            }
            Hover(at, radius, is_active ? "Your active quest" : "A quest in your log");
            if (MapIcons::Draw(draw_list, MapIcons::Icon::Quest, at, radius * (is_active ? 3.f : 2.3f), IM_COL32(255, 255, 255, is_active ? 255 : 205))) {
                return;
            }
            const auto color = is_active ? IM_COL32(255, 215, 90, 255) : IM_COL32(90, 230, 120, 235);
            draw_list->AddCircleFilled(at, radius, IM_COL32(12, 18, 12, 210));
            draw_list->AddCircle(at, radius, color, 0, 1.2f * scale);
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

    void DrawMobs(ImDrawList* draw_list, const View& view)
    {
        const auto agents = GW::Agents::GetAgentArray();
        if (!agents) {
            return;
        }
        const auto scale = GwUi::Scale() * ICON_SCALE;
        // Draw bosses last so their larger skulls remain visible.
        std::vector<ImVec2> bosses;
        for (const auto agent : *agents) {
            const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
            if (!living || GameData::IsMinionOrSpirit(living) ||
                (!living->GetIsAlive() && !(living->GetIsDead() && living->allegiance == GW::Constants::Allegiance::Enemy))) {
                continue;
            }
            const auto pos = view.GameToScreen({living->pos.x, living->pos.y});
            if (!view.Contains(pos)) {
                continue;
            }
            if (options.show_tameable && MissionMap::IsTameable(living)) {
                if (!MapIcons::Draw(draw_list, MapIcons::Icon::Tameable, pos, 20.f * scale)) {
                    const auto font = ImGui::GetFont();
                    const auto glyph_size = 15.f * scale;
                    const auto extent = font->CalcTextSizeA(glyph_size, FLT_MAX, 0.f, ICON_FA_PAW);
                    draw_list->AddText(font, glyph_size, {pos.x - extent.x / 2.f, pos.y - extent.y / 2.f}, TAMEABLE_COLOR, ICON_FA_PAW);
                }
                continue;
            }
            if (options.show_npcs && MissionMap::IsDefaultNpc(living) && !MissionMap::HasServiceAt(living->pos.x, living->pos.y)) {
                if (MapIcons::Draw(draw_list, MapIcons::Icon::FriendlyNpc, pos, 18.f * scale)) {
                    continue;
                }
            }
            if (!options.show_mobs) {
                continue;
            }
            if (living->allegiance != GW::Constants::Allegiance::Enemy) {
                continue;
            }
            if (living->GetIsAlive() && GameData::IsBoss(living)) {
                bosses.push_back(pos);
                continue;
            }
            const auto radius = 3.5f * scale;
            const bool dead = living->GetIsDead();
            if (MapIcons::Draw(draw_list, dead ? MapIcons::Icon::Corpse : MapIcons::Icon::Skull, pos, (radius * 2.f + 1.2f * scale) * 1.3f))
                continue;
            draw_list->AddCircleFilled(pos, radius, dead ? IM_COL32(110, 110, 110, 200) : MOB_COLOR);
            draw_list->AddCircle(pos, radius, IM_COL32(25, 5, 5, 220), 0, 1.2f * scale);
        }
        for (const auto& pos : bosses) {
            if (MapIcons::Draw(draw_list, MapIcons::BossFor(GW::Map::GetCurrentMapInfo()), pos, 21.f * scale)) {
                continue;
            }
            const auto radius = 5.f * scale;
            draw_list->AddCircleFilled(pos, radius, MOB_COLOR);
            draw_list->AddCircle(pos, radius, IM_COL32(25, 5, 5, 220), 0, 1.2f * scale);
            draw_list->AddCircle(pos, radius + 2.f * scale, BOSS_COLOR, 0, 1.4f * scale);
        }
    }

    void DrawNavigation(ImDrawList* draw_list, const View& view)
    {
        const auto state = Navigation::Snapshot();
        if (!state.has_destination) {
            return;
        }
        const auto scale = GwUi::Scale();
        if (state.route.size() >= 2) {
            std::vector<ImVec2> route;
            route.reserve(state.route.size());
            for (const auto& point : state.route) {
                route.push_back(view.GameToScreen({point.x, point.y}));
            }
            draw_list->AddPolyline(route.data(), static_cast<int>(route.size()), IM_COL32(0, 0, 0, 170), ImDrawFlags_None, 5.f * scale);
            draw_list->AddPolyline(route.data(), static_cast<int>(route.size()), GwUi::kGold, ImDrawFlags_None, 2.4f * scale);
        }
        if (state.on_other_map) {
            return;
        }
        const auto destination = view.GameToScreen({state.destination.x, state.destination.y});
        if (!view.Contains(destination)) {
            return;
        }
        const auto radius = 9.f * scale;
        if (!MapIcons::Draw(draw_list, state.is_quest ? MapIcons::Icon::Quest : MapIcons::Icon::CustomMarker, destination, radius * 2.8f, IM_COL32_WHITE)) {
            Badge(draw_list, destination, radius, ICON_FA_MAP_MARKER_ALT, state.is_quest ? IM_COL32(255, 235, 120, 255) : PIN_COLOR, scale);
        }
        Hover(destination, radius, state.is_quest ? "Your quest marker" : "Your marker");
    }

    // The legend in the corner of the map, which also switches the marker families: painted slate, lettering and tick
    // boxes as in the World Completion panel and the options window, with each family's own marker beside its name.
    struct LegendRow {
        const char* label;
        const char* help;
        bool* enabled;
        MapIcons::Icon icon;
        const char* art;   // a picture of its own, for a family that is not drawn with a map icon
        float icon_size;   // the art fills its square to different extents
    };

    void LegendText(ImDrawList* draw_list, const float size, const ImVec2& at, const ImU32 color, const char* text)
    {
        const auto font = Fonts::Quest();
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        const auto alpha = static_cast<int>(color >> IM_COL32_A_SHIFT);
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f)}) {
            draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120 * alpha / 255), text);
        }
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 150 * alpha / 255), text);
        draw_list->AddText(font, size, pos, color, text);
    }

    // True while the mouse is over it.
    bool DrawLegend(const ImVec2& corner, const std::span<const LegendRow> rows)
    {
        constexpr const char* title = "Legend";
        const auto font = Fonts::Quest();
        const auto text_size = std::round(ImGui::GetFontSize() * TextSizes::mapDetail * 0.95f);
        const auto title_size = std::round(text_size * 1.06f);
        const auto u = text_size / 15.f;
        const auto px = [u](const float units) { return std::round(units * u); };

        // across a row: the marker, its name, the tick box
        const auto side = px(13.f), icon_room = px(22.f), gap = px(7.f), box = px(14.f), row_height = px(23.f);
        float label_width = 0.f;
        for (const auto& row : rows) {
            label_width = std::max(label_width, std::ceil(font->CalcTextSizeA(text_size, FLT_MAX, 0.f, row.label).x));
        }
        const auto rows_top = px(34.f);
        const ImVec2 size{side * 2.f + icon_room + gap + label_width + px(16.f) + box, rows_top + row_height * static_cast<float>(rows.size()) + px(9.f)};

        ImGui::SetNextWindowPos({std::round(corner.x - size.x), std::round(corner.y)}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
        bool hovered = false;
        const char* help = nullptr;
        if (ImGui::Begin("##mission_map_legend", nullptr, flags)) {
            const auto draw_list = ImGui::GetWindowDrawList();
            const auto min = ImGui::GetWindowPos();
            const ImVec2 max{min.x + size.x, min.y + size.y};
            const auto backdrop = Textures::FromAsset("gw2/completion/backdrop.png");
            if (backdrop && *backdrop) {
                // the ragged edge of the paint stands a little outside the panel
                const auto bleed = px(5.f);
                draw_list->PushClipRect({min.x - bleed, min.y - bleed}, {max.x + bleed, max.y + bleed});
                draw_list->AddImage(*backdrop, {min.x - bleed, min.y - bleed}, {max.x + bleed, max.y + bleed}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(232, 255, 222, 214));
                draw_list->PopClipRect();
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(40, 44, 40, 214));
            }

            LegendText(draw_list, title_size, {min.x + side, min.y + px(8.f)}, IM_COL32(214, 196, 166, 255), title);
            // a hairline under the heading, thinning out to the right
            const auto line_y = min.y + px(28.f), line = std::max(1.f, px(1.f));
            draw_list->AddRectFilledMultiColor({min.x + side, line_y}, {max.x - side, line_y + line}, IM_COL32(214, 196, 166, 120), IM_COL32(214, 196, 166, 0), IM_COL32(214, 196, 166, 0), IM_COL32(214, 196, 166, 120));

            for (size_t i = 0; i < rows.size(); i++) {
                const auto& row = rows[i];
                const ImVec2 row_min{min.x + px(4.f), min.y + rows_top + row_height * static_cast<float>(i)};
                const ImVec2 row_max{max.x - px(4.f), row_min.y + row_height};
                ImGui::SetCursorScreenPos(row_min);
                if (ImGui::InvisibleButton(row.label, {row_max.x - row_min.x, row_height})) {
                    *row.enabled = !*row.enabled;
                }
                const bool over = ImGui::IsItemHovered();
                const bool on = *row.enabled;
                if (over) {
                    help = row.help;
                    const auto middle_x = std::round((row_min.x + row_max.x) / 2.f);
                    constexpr ImU32 lit = IM_COL32(255, 244, 214, 34), clear = IM_COL32(255, 244, 214, 0);
                    draw_list->AddRectFilledMultiColor(row_min, {middle_x, row_max.y}, clear, lit, lit, clear);
                    draw_list->AddRectFilledMultiColor({middle_x, row_min.y}, row_max, lit, clear, clear, lit);
                }
                const auto middle = row_min.y + row_height / 2.f;
                const ImVec2 icon_at{std::round(min.x + side + icon_room / 2.f), std::round(middle)};
                const auto icon_size = px(row.icon_size);
                const auto icon_tint = on ? IM_COL32_WHITE : IM_COL32(150, 150, 150, 95);
                if (row.art) {
                    if (const auto art = Textures::FromAsset(row.art); art && *art) {
                        const auto half = icon_size / 2.f;
                        draw_list->AddImage(*art, {icon_at.x - half, icon_at.y - half}, {icon_at.x + half, icon_at.y + half}, {0.f, 0.f}, {1.f, 1.f}, icon_tint);
                    }
                }
                else {
                    MapIcons::Draw(draw_list, row.icon, icon_at, icon_size, icon_tint);
                }
                const auto color = over ? IM_COL32(255, 255, 255, 255) : on ? IM_COL32(222, 220, 214, 255) : IM_COL32(168, 164, 154, 175);
                LegendText(draw_list, text_size, {min.x + side + icon_room + gap, middle - text_size / 2.f}, color, row.label);

                // the tick box's art is 32 across, the box itself 14 of that from the ninth
                const auto tick = Textures::FromAsset(on ? (over ? "gw2/options/check_on_hover.png" : "gw2/options/check_on.png") : (over ? "gw2/options/check_off_hover.png" : "gw2/options/check_off.png"));
                const ImVec2 box_at{max.x - side - box, std::round(middle - box / 2.f)};
                if (tick && *tick) {
                    const auto k = box / 14.f;
                    const ImVec2 art{box_at.x - 9.f * k, box_at.y - 9.f * k};
                    draw_list->AddImage(*tick, art, {art.x + 32.f * k, art.y + 32.f * k}, {0.f, 0.f}, {1.f, 1.f}, on || over ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 170));
                }
                else {
                    draw_list->AddRect(box_at, {box_at.x + box, box_at.y + box}, color);
                    if (on) {
                        draw_list->AddRectFilled({box_at.x + 3.f, box_at.y + 3.f}, {box_at.x + box - 3.f, box_at.y + box - 3.f}, color);
                    }
                }
            }
            hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
        if (help) {
            GwTooltip::Tip("%s", help);
        }
        return hovered;
    }

    bool DrawToggles(const View& view)
    {
        if (!options.show_toggles) {
            return false;
        }
        const LegendRow rows[] = {
            {"Enemies", "Red skulls for enemies in range, horned ones for bosses,\ngray ones for the fallen.", &options.show_mobs, MapIcons::Icon::Skull, nullptr, 17.f},
            {"Elite skills", "The bosses elite skills can be captured from.", &options.show_bosses, MapIcons::Icon::Boss, "gw2/completion/elite_skills.png", 20.f},
            {"Chests and shrines", "Those you have seen. Faint until you see them again.", &options.show_chests_and_shrines, MapIcons::Icon::Chest, nullptr, 21.f},
            {"NPCs", "Merchants, collectors and others you have seen.", &options.show_npcs, MapIcons::Icon::Merchant, nullptr, 21.f},
        };
        const auto inset = 12.f * GwUi::Scale();
        return DrawLegend({view.bottom_right.x - inset, view.top_left.y + inset}, rows);
    }
} // namespace

bool MissionMap::ExitInfoNear(const GW::Vec2f& game, const float within, std::string& name, GW::Vec2f& exit_game)
{
    if (cached_map != GW::Map::GetMapID()) {
        return false;
    }
    const Marker* nearest = nullptr;
    auto best = within * within;
    for (const auto& marker : markers) {
        if (!std::isfinite(marker.game.x) || !std::isfinite(marker.game.y)) {
            continue;
        }
        const auto gap = (marker.game.x - game.x) * (marker.game.x - game.x) + (marker.game.y - game.y) * (marker.game.y - game.y);
        if (gap < best) {
            best = gap;
            nearest = &marker;
        }
    }
    if (!nearest) {
        return false;
    }
    name = MarkerName(*nearest);
    exit_game = nearest->game;
    return true;
}

std::string MissionMap::DrawPlaces(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max, const bool exits, const bool chests_and_shrines, const bool townspeople, ImVec2* found)
{
    std::string under_mouse;
    if (cached_map != GW::Map::GetMapID()) {
        return under_mouse;
    }
    if (WorldMap::Connections().size() != markers_from_connections) {
        BuildMarkers(cached_map);
    }
    const auto scale = GwUi::Scale();
    const auto radius = 8.f * scale;
    const auto mouse = ImGui::GetMousePos();
    const auto inside = [&](const ImVec2& at) { return at.x >= min.x && at.x <= max.x && at.y >= min.y && at.y <= max.y; };
    const auto hover = [&](const ImVec2& at, const std::string& text) {
        if ((mouse.x - at.x) * (mouse.x - at.x) + (mouse.y - at.y) * (mouse.y - at.y) <= radius * radius * 1.5f) {
            under_mouse = text;
            if (found) {
                *found = at;
            }
        }
    };

    GW::Vec2f anchor{};
    GW::Constants::MapID way_out_leads_to{};
    if (exits && MapWorldAnchor(cached_map, anchor)) {
        for (const auto& marker : markers) {
            const auto at = to_screen((marker.world.x - anchor.x) * GWINCHES_PER_WORLD_MAP_UNIT, -(marker.world.y - anchor.y) * GWINCHES_PER_WORLD_MAP_UNIT);
            if (!inside(at)) {
                continue;
            }
            if (!MapIcons::Draw(draw_list, marker.dungeon ? MapIcons::Icon::Dungeon : MapIcons::Icon::Exit, at, radius * 2.5f)) {
                Badge(draw_list, at, radius, marker.dungeon ? ICON_FA_DUNGEON : ICON_FA_SIGN_OUT_ALT, marker.dungeon ? DUNGEON_COLOR : EXIT_COLOR, scale);
            }
            hover(at, MarkerTip(marker));
        }
    }
    for (const auto& portal : exits ? FloorPortalsToMark() : std::vector<GW::Vec2f>{}) {
        const auto at = to_screen(portal.x, portal.y);
        if (!inside(at)) {
            continue;
        }
        if (!MapIcons::Draw(draw_list, MapIcons::Icon::Dungeon, at, radius * 2.5f)) {
            Badge(draw_list, at, radius, ICON_FA_DUNGEON, DUNGEON_COLOR, scale);
        }
        hover(at, "Portal to another floor");
    }
    if (GW::Vec2f way_out{}; exits && DungeonExits::Find(GW::Map::GetMapID(), way_out, way_out_leads_to)) {
        const auto at = to_screen(way_out.x, way_out.y);
        if (inside(at)) {
            if (!MapIcons::Draw(draw_list, MapIcons::Icon::Exit, at, radius * 2.5f)) {
                Badge(draw_list, at, radius, ICON_FA_SIGN_OUT_ALT, EXIT_COLOR, scale);
            }
            hover(at, GameData::MapName(way_out_leads_to)->string());
        }
    }
    if (chests_and_shrines) {
        for (const auto& point : points) {
            if (point.kind == PointKind::Npc || (point.kind == PointKind::Shrine && GameMapIcons::Near(point.game.x, point.game.y, 250.f))) {
                continue;
            }
            const auto at = to_screen(point.game.x, point.game.y);
            if (!inside(at)) {
                continue;
            }
            if (point.kind == PointKind::Statue) {
                Badge(draw_list, at, radius, LandmarkGlyph(point.name), IM_COL32(236, 206, 120, point.seen ? 255 : 150), scale);
                const ImVec2 label{at.x + radius + 3.f * scale, at.y - 6.f * scale};
                draw_list->AddText(ImGui::GetFont(), TextSizes::mapLabel * (11.f / 13.f) * scale, {label.x + 1.f, label.y + 1.f}, IM_COL32(0, 0, 0, 220), point.name.c_str());
                draw_list->AddText(ImGui::GetFont(), TextSizes::mapLabel * (11.f / 13.f) * scale, label, IM_COL32(246, 232, 190, 255), point.name.c_str());
                hover(at, point.name);
                continue;
            }
            const bool chest = point.kind == PointKind::Chest;
            const auto icon = point.kind == PointKind::Lock ? MapIcons::Icon::Lock : !chest ? MapIcons::Icon::Shrine : MapIcons::IsDungeonChest(point.name) ? MapIcons::Icon::DungeonChest : point.opened ? MapIcons::Icon::ChestOpened : MapIcons::Icon::Chest;
            if (!MapIcons::Draw(draw_list, icon, at, radius * 2.3f, IM_COL32(255, 255, 255, point.seen ? 255 : 150))) {
                Badge(draw_list, at, radius, chest ? ICON_FA_BOX : ICON_FA_PRAYING_HANDS, chest ? CHEST_COLOR : SHRINE_COLOR, scale);
            }
            hover(at, point.opened ? point.name + " (opened)" : point.name);
        }
    }
    if (townspeople) {
        std::vector<GW::Vec2f> drawn_banks;
        for (const auto& point : points) {
            const char* glyph = nullptr;
            auto icon = MapIcons::Icon::Npc;
            if (point.kind != PointKind::Npc || !ServiceTag(point.name, glyph, icon) || GameMapIcons::Near(point.game.x, point.game.y, 250.f) || IsStorageLeftInTown(point) || IsRepeatedBank(point, drawn_banks)) {
                continue;
            }
            const auto at = to_screen(point.game.x, point.game.y);
            if (!inside(at)) {
                continue;
            }
            if (!MapIcons::Draw(draw_list, icon, at, radius * 2.3f, IM_COL32(255, 255, 255, point.seen ? 255 : 150))) {
                if (glyph) {
                    Badge(draw_list, at, radius, glyph, NPC_COLOR, scale);
                }
                else {
                    SwordBadge(draw_list, at, radius, NPC_COLOR, scale);
                }
            }
            hover(at, point.name);
        }
    }
    return under_mouse;
}

bool MissionMap::ExitNear(const float x, const float y, const float distance)
{
    GW::Vec2f anchor{};
    if (cached_map != GW::Map::GetMapID() || !MapWorldAnchor(cached_map, anchor)) {
        return false;
    }
    return std::ranges::any_of(markers, [&](const Marker& marker) {
        const GW::Vec2f game{(marker.world.x - anchor.x) * GWINCHES_PER_WORLD_MAP_UNIT, -(marker.world.y - anchor.y) * GWINCHES_PER_WORLD_MAP_UNIT};
        return DistanceSquared(game, {x, y}) < distance * distance;
    });
}

bool MissionMap::HasServiceAt(const float x, const float y)
{
    if (cached_map != GW::Map::GetMapID()) {
        return false;
    }
    return std::ranges::any_of(points, [x, y](const Point& point) {
        const char* glyph = nullptr;
        auto icon = MapIcons::Icon::Npc;
        return point.kind == PointKind::Npc && DistanceSquared(point.game, {x, y}) < 60.f * 60.f && ServiceTag(point.name, glyph, icon);
    });
}

bool MissionMap::IsDefaultNpc(const GW::AgentLiving* living)
{
    if (!living || !living->GetIsAlive() || living->login_number != 0 || GameData::IsMinionOrSpirit(living)) {
        return false;
    }
    const auto allegiance = static_cast<uint8_t>(living->allegiance);
    return allegiance == static_cast<uint8_t>(GW::Constants::Allegiance::Ally_NonAttackable) || allegiance == static_cast<uint8_t>(GW::Constants::Allegiance::Npc_Minipet) || allegiance == 0;
}

bool MissionMap::IsTameable(const GW::AgentLiving* living)
{
    if (!living || !living->GetIsAlive() || living->player_number == 0 || living->level == 0) {
        return false;
    }
    if (living->allegiance != GW::Constants::Allegiance::Enemy && living->allegiance != GW::Constants::Allegiance::Neutral) {
        return false;
    }
    static std::map<uint32_t, bool> known;
    static std::map<uint32_t, std::unique_ptr<EncString>> npc_names;
    const auto key = static_cast<uint32_t>(living->player_number);
    if (const auto found = known.find(key); found != known.end()) {
        return found->second;
    }
    const auto npc = GW::Agents::GetNPCByID(key);
    if (!npc || !npc->name_enc || !*npc->name_enc) {
        return false;
    }
    auto& name = npc_names[key];
    if (!name) {
        name = std::make_unique<EncString>(npc->name_enc);
    }
    const auto decoded = name->string();
    if (decoded.empty()) {
        return false; // still decoding; ask again next frame
    }
    known[key] = IsTameableName(decoded);
    if (known[key]) {
        static std::set<uint32_t> told;
        if (told.insert(key).second) {
            Log::Log("tameable: \"%s\" npc %u flags 0x%x allegiance %d level %d", decoded.c_str(), key, npc->npc_flags, static_cast<int>(living->allegiance), living->level);
        }
    }
    return known[key];
}

void MissionMap::Init()
{
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::ManipulateMapObject>(&probe_entry, OnMoveObject, 0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::ManipulateMapObject2>(&probe_entry, OnObjectState, 0x8000);
    Settings::Register("Mission Map", &options);
    CompanionWindow::RegisterPage("Map Extras", ICON_FA_MAP_MARKED_ALT, "Extra information on the mission map", [this] { DrawPage(); }, 30.f);
    LoadPortals();
    LoadRemembered();
}

void MissionMap::Update(float)
{
    if (!options.imported_toolbox_settings) {
        options.imported_toolbox_settings = true;
        ImportToolboxSettings();
        terrain_map = GW::Constants::MapID::None;
    }
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading || !GW::Map::GetIsMapLoaded()) {
        return;
    }
    if (cached_map != GW::Map::GetMapID()) {
        CacheMap();
        if (options.show_walkable_terrain) {
            BuildTerrain(cached_map);
        }
    }
    if (options.show_walkable_terrain && (terrain_map != cached_map || terrain_grid_version != MapGrid::Version())) {
        BuildTerrain(cached_map);
    }
    if (clock() - last_scan > SCAN_INTERVAL_MS) {
        last_scan = clock();
        ScanAgents();
    }
    if (points_changed && clock() - last_save > SAVE_INTERVAL_MS) {
        StorePoints();
        SaveRemembered();
        points_changed = false;
    }
}

void MissionMap::Draw(IDirect3DDevice9*)
{
    if ((!options.show_markers && !options.show_walkable_terrain && !options.terrain_texture && !options.show_navigation) || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto view = CurrentView();
    if (!view.valid) {
        last_view = {};
        GameTooltip::BlockOverMap(false);
        return;
    }
    last_view = view;
    tooltip.clear();
    // the game's tooltips for its icons are not to be painted: they are shown in our panel
    {
        const auto mouse = ImGui::GetMousePos();
        GameTooltip::BlockOverMap(mouse.x >= view.top_left.x && mouse.x < view.bottom_right.x && mouse.y >= view.top_left.y && mouse.y < view.bottom_right.y);
    }
    auto* draw_list = ImGui::GetBackgroundDrawList();
    draw_list->PushClipRect(view.top_left, view.bottom_right, true);
    draw_list->AddDrawCmd();
    const auto first_command = draw_list->CmdBuffer.Size - 1;

    DrawTerrain(draw_list, view);
    FogOfWar::Overlay(draw_list, [&view](const float x, const float y) { return view.GameToScreen({x, y}); }, false);
    if (options.show_navigation) {
        DrawNavigation(draw_list, view);
    }
    if (options.show_markers) {
        if (options.show_levels) {
            DrawLevels(draw_list, view);
        }
        if (options.show_mobs || options.show_tameable || options.show_npcs) {
            DrawMobs(draw_list, view);
        }
        DrawPoints(draw_list, view);
        if (options.show_bosses) {
            DrawBosses(draw_list, view);
        }
        DrawExits(draw_list, view);
        DrawToolboxMarkers(draw_list, view);
        DrawQuestMarkers(draw_list, view);
    }
    if (ground_painted) {
        // the painted ground covers the game's own markers, so draw them again on top
        if (options.show_game_icons) {
            GameMapIcons::Draw(draw_list, [&view](const float x, const float y) { return view.GameToScreen({x, y}); }, view.top_left, view.bottom_right, 30.f * GwUi::Scale());
        }
        Minimap::DrawParty(draw_list, [&view](const float x, const float y) { return view.GameToScreen({x, y}); }, view.top_left, view.bottom_right);
    }
    ImVec2 object_at{};
    if (const auto object = GameMapIcons::DrawObjects(draw_list, [&view](const float x, const float y) { return view.GameToScreen({x, y}); }, view.top_left, view.bottom_right, 26.f * GwUi::Scale(), &object_at); !object.empty()) {
        tooltip = object;
        tooltip_at = object_at;
    }
    ImVec2 drop_at{};
    if (const auto drop = LootBeams::DrawOnMap(draw_list, [&view](const float x, const float y) { return view.GameToScreen({x, y}); }, view.top_left, view.bottom_right, 19.f * GwUi::Scale(), &drop_at); !drop.empty()) {
        tooltip = drop;
        tooltip_at = drop_at;
    }
    // The game's tooltips lie under what we paint, so their place is left open; except for those shown in our own panel,
    // which the paint keeps out of sight from their first frame.
    {
        const auto mouse = ImGui::GetMousePos();
        const bool over = mouse.x >= view.top_left.x && mouse.x < view.bottom_right.x && mouse.y >= view.top_left.y && mouse.y < view.bottom_right.y;
        std::wstring words;
        if (ImVec2 tip_min, tip_max; !(over && GameTooltip::Text(words)) && GameTooltip::Rect(tip_min, tip_max)) {
            GameTooltip::CutOut(draw_list, first_command, tip_min, tip_max);
        }
    }
    draw_list->PopClipRect();

    ImVec2 menu_game{};
    if (ImVec2 click; Input::ConsumeRightClickIn(view.top_left, view.bottom_right, &click)) {
        const auto scale_x = view.scale_x * view.zoom;
        const auto scale_y = view.scale_y * view.zoom;
        if (scale_x != 0.f && scale_y != 0.f) {
            const GW::Vec2f world{view.pan.x + (click.x - view.centre.x) / scale_x, view.pan.y + (click.y - view.centre.y) / scale_y};
            const auto game = view.WorldToGame(world);
            mission_menu_game = {game.x, game.y};
            menu_game = mission_menu_game;
            ImGui::OpenPopup("##missionmapmenu");
        }
    }
    else {
        menu_game = mission_menu_game;
    }

    const bool over_toggles = options.show_markers && DrawToggles(view);
    // The game raises tooltips of its own for its icons under the paint. Their words are shown in our panel instead and
    // the game's is put out of sight.
    bool measured = true; // whether where the thing lies is known, for how far off it is
    if (const auto mouse = ImGui::GetMousePos(); mouse.x >= view.top_left.x && mouse.x < view.bottom_right.x && mouse.y >= view.top_left.y && mouse.y < view.bottom_right.y) {
        if (std::wstring words; GameTooltip::Text(words)) {
            GW::GameThread::Enqueue([] { GameTooltip::Hide(); });
            if (tooltip.empty()) {
                static std::wstring shown;
                static std::unique_ptr<EncString> decoded;
                if (words != shown || !decoded) {
                    shown = words;
                    decoded = std::make_unique<EncString>(shown.c_str());
                }
                tooltip = decoded->string();
                // the icon it speaks of is the one of the game's under the mouse
                tooltip_at = mouse;
                measured = false;
                auto nearest = 24.f * 24.f;
                if (const auto world = GW::GetWorldContext()) {
                    for (const auto& icon : world->mission_map_icons) {
                        const auto at = view.GameToScreen({icon.X, icon.Y});
                        const auto gap = (at.x - mouse.x) * (at.x - mouse.x) + (at.y - mouse.y) * (at.y - mouse.y);
                        if (gap < nearest) {
                            nearest = gap;
                            tooltip_at = at;
                            measured = true;
                        }
                    }
                }
            }
        }
    }
    if (!over_toggles && !tooltip.empty()) {
        std::function<ImVec2(float, float)> to_screen;
        if (measured) {
            to_screen = [&view](const float x, const float y) { return view.GameToScreen({x, y}); };
        }
        GwTooltip::Map(tooltip, tooltip_at, to_screen);
    }
    GwUi::PushTheme();
    if (ImGui::BeginPopup("##missionmapmenu")) {
        std::string exit_name;
        GW::Vec2f exit_game{};
        const bool at_exit = ExitInfoNear({menu_game.x, menu_game.y}, 900.f / std::max(0.2f, view.zoom), exit_name, exit_game);
        if (at_exit && ImGui::MenuItem((std::string(ICON_FA_SIGN_OUT_ALT "  Lead me to ") + exit_name).c_str())) {
            Navigation::SetDestination({exit_game.x, exit_game.y});
        }
        if (ImGui::MenuItem(ICON_FA_ROUTE "  Navigate here")) {
            Navigation::SetDestination(menu_game);
        }
        ImGui::BeginDisabled(!Navigation::HasCustomMarker());
        if (ImGui::MenuItem(ICON_FA_TIMES "  Clear my marker")) {
            Navigation::Clear();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    GwUi::PopTheme();
}

void MissionMap::Shutdown()
{
    GW::StoC::RemoveCallbacks(&probe_entry);
    if (points_changed) {
        StorePoints();
    }
    SaveRemembered();
    names.clear();
    points.clear();
    markers.clear();
    upper_level.clear();
    stairs.clear();
    floor_portals.clear();
    terrain = {};
    terrain_map = GW::Constants::MapID::None;
    cached_map = GW::Constants::MapID::None;
}

bool MissionMap::Contains(const ImVec2& cursor)
{
    return last_view.valid && cursor.x >= last_view.top_left.x && cursor.x <= last_view.bottom_right.x &&
           cursor.y >= last_view.top_left.y && cursor.y <= last_view.bottom_right.y;
}

bool MissionMap::WndProc(const UINT message, WPARAM, const LPARAM lparam)
{
    if (!options.click_to_target || !last_view.valid) {
        return false;
    }
    const ImVec2 cursor{static_cast<float>(GET_X_LPARAM(lparam)), static_cast<float>(GET_Y_LPARAM(lparam))};
    switch (message) {
        case WM_LBUTTONDOWN:
            if (Contains(cursor)) {
                left_pressing = true;
                left_dragged = false;
                left_start = cursor;
            }
            break;
        case WM_MOUSEMOVE:
            if (left_pressing) {
                const auto dx = cursor.x - left_start.x;
                const auto dy = cursor.y - left_start.y;
                if (dx * dx + dy * dy > 25.f) {
                    left_dragged = true;
                }
            }
            break;
        case WM_LBUTTONUP:
            if (left_pressing) {
                left_pressing = false;
                if (!left_dragged && Contains(cursor)) {
                    const auto scale_x = last_view.scale_x * last_view.zoom;
                    const auto scale_y = last_view.scale_y * last_view.zoom;
                    if (scale_x != 0.f && scale_y != 0.f) {
                        const GW::Vec2f world{last_view.pan.x + (cursor.x - last_view.centre.x) / scale_x, last_view.pan.y + (cursor.y - last_view.centre.y) / scale_y};
                        const auto game = last_view.WorldToGame(world);
                        if (const auto agents = GW::Agents::GetAgentArray()) {
                            const GW::Agent* nearest = nullptr;
                            auto best = 600.f * 600.f;
                            for (const auto agent : *agents) {
                                if (!agent || !agent->GetIsLivingType() || GameData::IsMinionOrSpirit(agent->GetAsAgentLiving())) {
                                    continue;
                                }
                                const auto dx = agent->pos.x - game.x;
                                const auto dy = agent->pos.y - game.y;
                                const auto distance = dx * dx + dy * dy;
                                if (distance < best) {
                                    best = distance;
                                    nearest = agent;
                                }
                            }
                            if (nearest) {
                                const auto id = nearest->agent_id;
                                GW::GameThread::Enqueue([id] { GW::Agents::ChangeTarget(id); });
                            }
                        }
                    }
                }
            }
            break;
        default:
            break;
    }
    return false;
}

void MissionMap::DrawPage()
{
    using namespace GwUi;
    BeginCard("Mission map markers", ICON_FA_MAP_MARKED_ALT);
    Toggle("Show mission map extras", &options.show_markers, "Everything below is drawn on the game's own mission map while it is open.");
    Toggle("Zone exits", &options.show_exits);
    Toggle("Dungeon entrances", &options.show_entrances);
    Toggle("Upper levels and level changes", &options.show_levels);
    Toggle("Elite skill bosses", &options.show_bosses);
    Toggle("Chests and shrines you've seen", &options.show_chests_and_shrines, "Remembered between visits within this session, faint until seen again.");
    Toggle("Enemies in range", &options.show_mobs);
    Toggle("Tameable animals", &options.show_tameable, "Mark charmable animals with a paw.");
    Toggle("NPCs you've seen", &options.show_npcs, "Only NPCs that stand still are remembered.");
    Toggle("All quest markers", &options.show_all_quests, "Show a marker for every quest in your log that is on this map, not only the active one.");
    Toggle("Toolbox custom markers", &options.show_toolbox_markers, "Draw the markers, lines and polygons from your toolbox Markers.json.");
    Toggle("Click to target", &options.click_to_target, "Left-click the mission map to target the nearest agent to where you clicked.");
    Toggle("Legend on the map", &options.show_toggles, "In the corner of the mission map: what the markers are, with a tick box to switch each kind on or off.");
    EndCard();

    BeginCard("Terrain", ICON_FA_MOUNTAIN);
    Toggle("Terrain texture", &options.terrain_texture, "The zone's own grass, dirt, rock and roads, shaded so that hills and cliffs show.");
    if (options.terrain_texture) {
        Toggle("The game's own map icons", &options.show_game_icons, "Shrines, keys, locked doors, level changes and the like, which the paint would otherwise cover.");
        SliderFloat("Walkable area: texture", &options.inside_texture, 0.f, 1.f, "%.2f", "Lower it to see more of the game's own map and markers.");
        SliderFloat("Walkable area: brightness", &options.inside_brightness, 0.1f, 1.f, "%.2f");
        SliderFloat("Outside: texture", &options.outside_texture, 0.f, 1.f, "%.2f", "0 leaves the game's own map, shaded.");
        SliderFloat("Outside: brightness", &options.outside_brightness, 0.1f, 1.f, "%.2f");
    }
    Toggle("Shade where you cannot walk", &options.show_walkable_terrain, "Darkens the map everywhere but the walkable ground.");
    if (options.show_walkable_terrain) {
        bool changed = false;
        changed |= ColorRow("Shading", &options.terrain_outside_color.value);
        Toggle("Edge line", &options.show_edge_line, "A line and glow along the edge of the walkable ground.");
        if (options.show_edge_line) {
            changed |= ColorRow("Line colour", &options.terrain_edge_color.value);
            changed |= ColorRow("Glow colour", &options.terrain_glow_color.value);
        }
        if (changed) {
            terrain_map = GW::Constants::MapID::None;
        }
    }
    EndCard();

    BeginCard("Navigation", ICON_FA_ROUTE);
    Toggle("Show my route on the mission map", &options.show_navigation, "Draws the same line the minimap and the in-world trail show.");
    if (Button(ICON_FA_ROUTE "  Open the navigation page")) {
        CompanionWindow::Open("Navigation");
    }
    EndCard();

    BeginCard("Terrain colours", ICON_FA_PALETTE);
    if (Button(ICON_FA_UNDO "  Reset the shading and line colours")) {
        const Options defaults;
        options.terrain_outside_color = defaults.terrain_outside_color;
        options.terrain_edge_color = defaults.terrain_edge_color;
        options.terrain_glow_color = defaults.terrain_glow_color;
        if (options.show_walkable_terrain) {
            terrain_map = GW::Constants::MapID::None;
        }
    }
    EndCard();
}
