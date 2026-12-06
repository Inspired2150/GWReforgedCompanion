#pragma once

// The custom markers, lines and polygons from GWToolbox's Markers.json, loaded once and drawn on the maps.
namespace MarkerLibrary {
    struct Marker {
        std::string name;
        float x = 0.f;
        float y = 0.f;
        float size = 0.f;
        int shape = 0;
        int map = 0;
        bool visible = true;
        bool draw_on_terrain = false;
        ImU32 color = 0;
        ImU32 color_sub = 0;
    };

    struct Line {
        std::string name;
        float x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
        int map = 0;
        bool visible = true;
        bool draw_on_terrain = false;
        ImU32 color = 0;
    };

    struct Polygon {
        std::string name;
        std::vector<ImVec2> points; // a triangle list, as toolbox stores it
        int map = 0;
        bool visible = true;
        bool filled = true;
        bool draw_on_terrain = false;
        ImU32 color = 0;
        ImU32 color_sub = 0;
    };

    void Init();

    const std::vector<Marker>& Markers();
    const std::vector<Line>& Lines();
    const std::vector<Polygon>& Polygons();
} // namespace MarkerLibrary
