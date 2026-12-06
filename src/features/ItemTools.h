#pragma once

#include "../core/Feature.h"

// What you can do with items, and what their tooltips tell you: a right-click menu on any item (store it, store all like
// it, open its wiki page, destroy it), the materials an item salvages into, and which quest a quest item belongs to.
class ItemTools : public Feature {
public:
    static ItemTools& Instance()
    {
        static ItemTools instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Items"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOX_OPEN; }

    struct Options {
        bool right_click_menu = true;
        bool menu_in_outpost = true;
        bool menu_in_explorable = true;
        bool wiki_link = true;
        bool show_salvage_info = true;
        Colors::SettingColor salvage_color = IM_COL32(190, 190, 190, 255);
        bool show_quest_info = true;
        Colors::SettingColor quest_color = IM_COL32(255, 214, 74, 255);
    };

    void Init() override;
    void Update(float delta_seconds) override;
    void Draw(IDirect3DDevice9* device) override;
    void Shutdown() override;

private:
    void DrawPage();
};
