#pragma once

#include "../core/Color.h"
#include "../core/Feature.h"

// Pillars of light over drops worth picking up, in the colour of their quality, in the manner of Diablo 3.
class LootBeams : public Feature {
public:
    static LootBeams& Instance()
    {
        static LootBeams instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Loot Beams"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_STAR; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        bool visible = true;
        bool on_maps = true;        // a marker on the minimap and mission map
        bool gold = true;
        bool green = true;
        bool purple = true;
        bool blue = true;
        bool white = false;
        bool valuable = true;       // anything a trader pays this much for, whatever its colour
        int valuable_price = 1000;  // gold
        bool others = false;        // drops reserved for someone else, drawn faint
        float height = 650.f;       // game units
        float width = 1.f;
        float brightness = 1.f;
        bool sparks = true;
        bool ground_rays = true;
        Colors::SettingColor gold_color = IM_COL32(255, 190, 40, 255);
        Colors::SettingColor green_color = IM_COL32(50, 240, 80, 255);
        Colors::SettingColor purple_color = IM_COL32(170, 80, 255, 255);
        Colors::SettingColor blue_color = IM_COL32(60, 150, 255, 255);
        Colors::SettingColor white_color = IM_COL32(225, 230, 240, 255);
        Colors::SettingColor valuable_color = IM_COL32(255, 105, 20, 255);
    };

    void Init() override;
    void Suspend() override;
    void Update(float delta) override;
    void Shutdown() override;

    // The same drops as markers on a map laid over the ground, size pixels across. Returns the name of the one the mouse
    // is over, or nothing. Render thread.
    static std::string DrawOnMap(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max, float size, ImVec2* found = nullptr);

private:
    void DrawPage();
};
