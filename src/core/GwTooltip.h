#pragma once

// Tooltips painted like Guild Wars 2's: its window art, a thin black edge, Trebuchet with a shadow. Sizes are those of a
// screen 1440 high and are scaled to the one in use. Render thread, inside an ImGui frame.
namespace GwTooltip {
    // What the user has chosen on the Tooltips page
    struct Style {
        float size = 1.f;       // text and panel together
        float shade = 0.f;      // 0 the art as it is, 1 a solid dark back
        bool below = false;     // under the cursor, where there is room, and not above it
        float distance = 30.f;  // clear of the cursor, in the units of a screen 1440 high
        bool facts = true;      // rows of facts under a skill's description
    };
    Style& Look();

    float Scale();
    // Puts the next tooltip, of this size, above the cursor: its left edge over the cursor, a little clear of it. Below
    // only when there is no room above.
    void Place(const ImVec2& size);

    // The panel: the art, as see-through as it is, inside its edge
    void Box(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max);
    void Text(ImDrawList* draw_list, ImFont* font, float size, const ImVec2& at, ImU32 color, const std::string& text, float wrap = 0.f);

    // A run of one colour within a line, optionally followed by a small picture (a coin)
    struct Span {
        std::string text;
        ImU32 color = IM_COL32_WHITE;
        IDirect3DTexture9* icon = nullptr;
    };

    struct Line {
        std::vector<Span> spans;
        float gap = 0.f; // space above, to set a block apart
        bool italic = false;
        IDirect3DTexture9* lead = nullptr; // a small picture before the text (an upgrade's)
    };

    // An item's tooltip: its picture and name, then what there is to say about it
    struct Panel {
        std::string header; // a grey line in italics above everything ("Currently Equipped")
        IDirect3DTexture9* icon = nullptr;
        std::string name;
        ImU32 name_color = IM_COL32_WHITE;
        std::vector<Line> lines;
    };

    // An ordinary tooltip in the painted panel: what is drawn between the two goes on it, with ImGui's own widgets
    void Begin();
    void End();
    // One of a few words, as printf writes them
    void Tip(const char* format, ...);

    // A tooltip for something on a map: what it is (further lines of the text in grey) and how far off it is. `at` is
    // where it is drawn and `to_screen` how the map places game positions, which the distance is read from.
    void Map(const std::string& text, const ImVec2& at, const std::function<ImVec2(float, float)>& to_screen);

    // Shows the panels side by side at the mouse
    void Show(const std::vector<Panel>& panels);
} // namespace GwTooltip
