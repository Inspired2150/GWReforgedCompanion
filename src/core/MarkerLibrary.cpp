#include "Common.h"

#include <fstream>

#include <glaze/glaze.hpp>

#include "Log.h"
#include "MarkerLibrary.h"
#include "Paths.h"

// These are serialised with glaze, which cannot reflect types with internal linkage.
struct MarkerPointJson {
    float x = 0.f;
    float y = 0.f;
};

struct MarkerJson {
    std::string name;
    float x = 0.f;
    float y = 0.f;
    float size = 0.f;
    int shape = 0;
    int map = 0;
    bool visible = true;
    bool draw_on_terrain = false;
    std::string color;
    std::string color_sub;
};

struct MarkerLineJson {
    std::string name;
    float x1 = 0.f;
    float y1 = 0.f;
    float x2 = 0.f;
    float y2 = 0.f;
    int map = 0;
    bool visible = true;
    bool draw_on_terrain = false;
    std::string color;
};

struct MarkerPolygonJson {
    std::string name;
    std::vector<MarkerPointJson> points;
    std::string color;
    std::string color_sub;
    int map = 0;
    bool visible = true;
    bool draw_on_terrain = false;
    bool filled = true;
};

struct MarkersJson {
    std::vector<MarkerLineJson> lines;
    std::vector<MarkerJson> markers;
    std::vector<MarkerPolygonJson> polygons;
};

namespace {
    std::vector<MarkerLibrary::Marker> markers;
    std::vector<MarkerLibrary::Line> lines;
    std::vector<MarkerLibrary::Polygon> polygons;

    ImU32 ParseColor(const std::string& text)
    {
        auto value = static_cast<uint32_t>(strtoul(text.c_str(), nullptr, 0));
        if (value <= 0x00FFFFFFu) {
            value |= 0xFF000000u;
        }
        const auto alpha = (value >> 24) & 0xFF;
        const auto red = (value >> 16) & 0xFF;
        const auto green = (value >> 8) & 0xFF;
        const auto blue = value & 0xFF;
        return (alpha << IM_COL32_A_SHIFT) | (blue << IM_COL32_B_SHIFT) | (green << IM_COL32_G_SHIFT) | red;
    }
} // namespace

void MarkerLibrary::Init()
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
        if (it->is_regular_file(error) && it->path().filename() == L"Markers.json") {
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
    MarkersJson document;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
        Log::Log("markers: could not read %s", source.string().c_str());
        return;
    }
    markers.reserve(document.markers.size());
    for (const auto& entry : document.markers) {
        MarkerLibrary::Marker marker;
        marker.name = entry.name;
        marker.x = entry.x;
        marker.y = entry.y;
        marker.size = entry.size;
        marker.shape = entry.shape;
        marker.map = entry.map;
        marker.visible = entry.visible;
        marker.draw_on_terrain = entry.draw_on_terrain;
        marker.color = ParseColor(entry.color);
        marker.color_sub = ParseColor(entry.color_sub);
        markers.push_back(marker);
    }
    lines.reserve(document.lines.size());
    for (const auto& entry : document.lines) {
        MarkerLibrary::Line line;
        line.name = entry.name;
        line.x1 = entry.x1;
        line.y1 = entry.y1;
        line.x2 = entry.x2;
        line.y2 = entry.y2;
        line.map = entry.map;
        line.visible = entry.visible;
        line.draw_on_terrain = entry.draw_on_terrain;
        line.color = ParseColor(entry.color);
        lines.push_back(line);
    }
    polygons.reserve(document.polygons.size());
    for (const auto& entry : document.polygons) {
        MarkerLibrary::Polygon polygon;
        polygon.name = entry.name;
        polygon.points.reserve(entry.points.size());
        for (const auto& point : entry.points) {
            polygon.points.emplace_back(point.x, point.y);
        }
        polygon.map = entry.map;
        polygon.visible = entry.visible;
        polygon.filled = entry.filled;
        polygon.draw_on_terrain = entry.draw_on_terrain;
        polygon.color = ParseColor(entry.color);
        polygon.color_sub = ParseColor(entry.color_sub);
        polygons.push_back(polygon);
    }
    Log::Log("markers: loaded %zu markers, %zu lines and %zu polygons from toolbox", markers.size(), lines.size(), polygons.size());
}

const std::vector<MarkerLibrary::Marker>& MarkerLibrary::Markers()
{
    return markers;
}

const std::vector<MarkerLibrary::Line>& MarkerLibrary::Lines()
{
    return lines;
}

const std::vector<MarkerLibrary::Polygon>& MarkerLibrary::Polygons()
{
    return polygons;
}
