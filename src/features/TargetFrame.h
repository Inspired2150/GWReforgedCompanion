#pragma once

#include "../core/Feature.h"
#include <GWCA/Constants/Constants.h>
#include <optional>

// Your target, the way Guild Wars 2 shows it: name and level, a health bar, and what is on them underneath.
class TargetFrame : public Panel {
public:
    static TargetFrame& Instance()
    {
        static TargetFrame instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Target Frame"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CROSSHAIRS; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        bool docked = true;  // held in the middle of the top edge
        float size = 1.f;    // 1 is the size it has on a 1080p screen
        float top = 70.f;    // px below the top edge when docked, at that size
        bool show_health_points = false;
        bool show_boss_art = true;
        bool show_elite_skill = true;
        bool hide_game_display = true; // the game's own target bar
        bool show_effects = true;
        bool watch_casts = true; // name hexes and enchantments on others by watching skills land
        bool target_cast = true;
        bool player_cast = true;
        bool incoming_skills = true;
        float cast_raise = 100.f; // clear the pet portrait above the energy diamonds
        float incoming_offset = 210.f; // right of the middle; below 0 is left of it
        // the damage monitor (the skills that have just damaged you)
        float incoming_height = 0.37f; // where its first row is, as a share of the screen's height
        float incoming_size = 1.f;
        int incoming_rows = 7;
        float incoming_seconds = 4.2f; // how long a row stays
        bool incoming_upward = false;  // newer rows push the older ones up instead of down
        bool incoming_names = true;
        bool incoming_backdrop = true;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

    // Whether this foe has been seen using an elite skill. Only bosses carry one, so a foe that does is a boss even when the game has not marked it
    // as one (the target of a bounty, say).
    static bool UsedAnElite(uint32_t agent_id);

    struct ActiveCast {
        GW::Constants::SkillID skill;
        float progress;
        float remaining;
        bool interrupted;
    };
    static std::optional<ActiveCast> CastFor(uint32_t agent_id);

private:
    void DrawPage();
    void DrawMonitorPage();
};
