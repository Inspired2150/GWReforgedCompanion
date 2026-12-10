#pragma once

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

// One place that knows where each map sits on the world map, how game coordinates convert to world-map coordinates,
// and how the zones connect. Navigation uses it to plan a route through several maps; the world map overlay uses it to
// find the map under the cursor.
namespace WorldMap {
    struct Connection {
        GW::Constants::MapID from = GW::Constants::MapID::None;
        GW::Constants::MapID to = GW::Constants::MapID::None;
        GW::Vec2f from_game{};
        GW::Vec2f to_game{};
        GW::Vec2f from_world{};
        GW::Vec2f to_world{};
        int from_type = 0;
        int to_type = 0;
        bool one_way = false;
        bool no_draw = false;
        bool approximate = false;  // made up from where the dungeon's icon is on the world map, not from the data
        bool no_position = false;  // joins two maps, but where it is on them is not known (the stairs between dungeon levels)
    };

    // Loads the portal connections. Call once after Paths are ready.
    void Init();
    // Builds the connections as soon as the game's map information can be read; the accessors below call it themselves.
    void Build();

    const std::vector<Connection>& Connections();

    // The world-map point that corresponds to game position (0, 0) on this map.
    bool Anchor(GW::Constants::MapID map_id, GW::Vec2f& anchor);
    bool GameToWorld(GW::Constants::MapID map_id, const GW::Vec2f& game, GW::Vec2f& world);
    bool WorldToGame(GW::Constants::MapID map_id, const GW::Vec2f& world, GW::Vec2f& game);

    // The map's rectangle on the world map (from the game's area info).
    bool Bounds(GW::Constants::MapID map_id, ImVec2& min, ImVec2& max);
    // The map whose world-map rectangle contains the point, on the given continent.
    bool MapAt(const GW::Vec2f& world, GW::Continent continent, GW::Constants::MapID& map_id);
    // The walkable map (one with connections to other maps) closest to a world-map point; 0 distance when the point is inside it.
    bool NearestMap(const GW::Vec2f& world, GW::Continent continent, GW::Constants::MapID& map_id);
    // The icon position the game itself uses for a marker on this map.
    bool MarkerPosition(GW::Constants::MapID map_id, GW::Vec2f& world);

    // Towns and outposts are a single point on the world map: their own coordinates do not line up with the surrounding
    // land, so nothing inside them can be placed on it, only the town's icon.
    bool IsPoint(GW::Constants::MapID map_id);

    // Where a position in a map's own coordinates (a quest marker, say) sits on the world map. `exact` is false when the
    // position could not be trusted and the map's icon is used instead.
    bool PositionOnWorldMap(GW::Constants::MapID map_id, const GW::Vec2f& game, GW::Vec2f& world, bool& exact);

    // The id of the map's data in the game archive. The game only fills it in for maps you have visited, so this falls
    // back to a table that ships with the companion. 0 when unknown.
    uint32_t FileId(GW::Constants::MapID map_id);
    // True when both maps are on the same continent (so a walkable route between them can exist).
    bool SameContinent(GW::Constants::MapID a, GW::Constants::MapID b);

    // The town that stands inside an area (they share one set of coordinates), or None.
    GW::Constants::MapID TownOf(GW::Constants::MapID area);

    // A mission outpost on the way from one map to another that you have not unlocked (the mission before it is not done), so that
    // its door will not open; None when the way is open, or not known.
    GW::Constants::MapID LockedOnTheWay(GW::Constants::MapID from, GW::Constants::MapID to);

    // When there is no way on foot from `from` to `to`: the unlocked town or outpost, which can be travelled to by the map, from which the
    // way on foot to `to` is shortest. None if there is no such town.
    GW::Constants::MapID TravelHub(GW::Constants::MapID from, GW::Constants::MapID to);

    // Which level of its dungeon a map is (1 for the first, the one entered from outside), or 0 if it is not a dungeon level of the list.
    int DungeonLevel(GW::Constants::MapID map_id);

    // The maps to travel through, starting with `from` and ending with `to`.
    std::vector<GW::Constants::MapID> FindMapPath(GW::Constants::MapID from, GW::Constants::MapID to);
    // Game positions of the entrances on `from` that lead to `to`.
    bool PortalPositions(GW::Constants::MapID from, GW::Constants::MapID to, std::vector<GW::Vec2f>& positions);
} // namespace WorldMap
