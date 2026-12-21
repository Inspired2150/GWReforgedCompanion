#pragma once

#include "../core/Feature.h"

// Party frames in the style of Guild Wars 2 (or a classic bar style): click to target, drag each group on its own.
class UnitFrames : public Panel {
public:
    static UnitFrames& Instance()
    {
        static UnitFrames instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Unit Frames"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_USERS; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        int style = 1;
        float portrait_size = 70.f;
        float frame_width = 241.f;
        float frame_height = 40.f;
        float spacing = 3.f;
        // Frames are shown in groups of four, each in its own movable window: you plus your first three heroes, then the next four, and so on
        bool show_group_1 = true;
        bool show_group_2 = true;
        bool show_group_3 = true;
        bool show_pets = true;
        bool show_allies = true;
        bool hide_in_outpost = false;
        bool show_native_party_window = false; // allow the game's own Party window (P)
        bool highlight_target = true;
        bool smooth_health = true;
        bool dynamic_health_color = true;
        bool class_colors = false;
        bool show_profession_icons = true;
        bool show_names = false;
        bool show_energy = true;
        float energy_height = 6.f;
        int health_text = 2; // 0 none, 1 percent, 2 current value, 3 both
        float text_scale = 1.33f;
        bool show_debuffs = true;
        bool show_boons = true;
        float aura_size = 19.f;
        int icons_per_row = 6;
        bool debuff_timers = true;
        Colors::SettingColor background_color = IM_COL32(16, 18, 22, 225);
        Colors::SettingColor border_color = IM_COL32(0, 0, 0, 255);
        Colors::SettingColor target_color = IM_COL32(255, 214, 120, 245);
        Colors::SettingColor energy_color = IM_COL32(70, 125, 235, 255);
        Colors::SettingColor health_color = IM_COL32(76, 152, 62, 255);
        // Guild Wars 2 style portrait tile
        bool tint_by_profession = true;
        Colors::SettingColor tile_color = IM_COL32(70, 100, 120, 255);
        float tile_brightness = 0.53f;
        float tile_opacity = 0.84f;
        int cloud_pattern = 1;
        float cloud_opacity = 0.055f;
        float cloud_brightness = 1.1f;
        float cloud_zoom = 2.f;
        float cloud_offset_x = 0.f;
        float cloud_offset_y = 0.f;
        bool cloud_alternate = true;
        std::array<Colors::SettingColor, 10> profession_colors = {
            IM_COL32(0xEE, 0xAA, 0x33, 0xFF), // Warrior
            IM_COL32(0x55, 0xAA, 0x00, 0xFF), // Ranger
            IM_COL32(0x44, 0x44, 0xBB, 0xFF), // Monk
            IM_COL32(0x00, 0xAA, 0x55, 0xFF), // Necromancer
            IM_COL32(0x88, 0x00, 0xAA, 0xFF), // Mesmer
            IM_COL32(0xBB, 0x33, 0x33, 0xFF), // Elementalist
            IM_COL32(0xAA, 0x00, 0x88, 0xFF), // Assassin
            IM_COL32(0x00, 0xAA, 0xAA, 0xFF), // Ritualist
            IM_COL32(0x99, 0x66, 0x00, 0xFF), // Paragon
            IM_COL32(0x77, 0x77, 0xCC, 0xFF), // Dervish
        };
        bool imported_toolbox_settings = false;
        bool portrait_background_updated = false;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    // The portrait for a pet by the name the game gives it, or null when there is none for that kind
    static IDirect3DTexture9** PetPortrait(const std::string& agent_name);

private:
    void DrawPage();
};
