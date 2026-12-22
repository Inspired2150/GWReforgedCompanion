#pragma once

#include "../core/Feature.h"

#include <array>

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
        bool show_hall_of_monuments = true; // fetched from hom.guildwars2.com by character name
        bool show_dungeons = true;           // every dungeon marked on the world map, plain to see from afar
        bool show_elite_skills = true;       // elite skill boss locations on the world map
        bool elite_show_missing = true;
        bool elite_show_collected = false;
        std::array<bool, 10> elite_professions = {true, true, true, true, true, true, true, true, true, true};
    };

    void Init() override;
    void Shutdown() override;
    static bool HallEnabled();
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;

private:
    void DrawPage();
};
