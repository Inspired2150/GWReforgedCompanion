#pragma once

// The icons the game itself puts on its maps: resurrection shrines, keys, locked doors, level changes, collectors and so
// on. The game says where each one is, which picture it uses and what colour it takes, so the companion's maps, which
// cover the game's own, can draw them again. Render thread.
namespace GameMapIcons {
    using ToScreen = std::function<ImVec2(float x, float y)>;

    // size is how many pixels across an icon is drawn.
    void Draw(ImDrawList* draw_list, const ToScreen& to_screen, const ImVec2& min, const ImVec2& max, float size);

    // Whether the game has an icon of its own within this many game units of a spot.
    bool Near(float x, float y, float distance);
} // namespace GameMapIcons
