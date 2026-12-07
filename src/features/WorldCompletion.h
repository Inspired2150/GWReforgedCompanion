#pragma once

#include "../core/Feature.h"

// What Guild Wars 2 shows in the top left corner of its world map, with what the Guild Wars client can report: how far
// along you are overall, and on the continent the map is showing. Missions, unlocked cities and outposts, vanquished
// areas, elite skills captured and mission bonus objectives.
class WorldCompletion : public Panel {
public:
    static WorldCompletion& Instance()
    {
        static WorldCompletion instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "World Completion"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_GLOBE; }

    struct Options {
        bool visible = true;
        bool show_continent = true; // the second panel, for the continent on show
        bool hide_interface = true; // the unit frames, action bar, minimap and the rest step aside while the world map is open
        float size = 1.f;           // 1 is the size it has on a 1080p screen
        float offset_x = 12.f;      // from the top left corner of the map, at that size
        float offset_y = 12.f;
    };

    void Init() override;
    void Draw(IDirect3DDevice9*) override;

private:
    void DrawPage();
};
