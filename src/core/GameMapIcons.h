#pragma once

// The icons the game itself puts on its maps: resurrection shrines, keys, locked doors, level changes, collectors and so
// on. The game says where each one is, which picture it uses and what colour it takes, so the companion's maps, which
// cover the game's own, can draw them again. Render thread.
namespace GameMapIcons {
    using ToScreen = std::function<ImVec2(float x, float y)>;

    // size is how many pixels across an icon is drawn.
    void Draw(ImDrawList* draw_list, const ToScreen& to_screen, const ImVec2& min, const ImVec2& max, float size);

    // Things lying about that are worth a mark of their own (a lost note, a dungeon map), found by name among the items on
    // the ground and the objects of the map. Returns the name of the one the mouse is over, or nothing.
    std::string DrawObjects(ImDrawList* draw_list, const ToScreen& to_screen, const ImVec2& min, const ImVec2& max, float size, ImVec2* found = nullptr);

    // Whether the game has an icon of its own within this many game units of a spot.
    bool Near(float x, float y, float distance);
} // namespace GameMapIcons
