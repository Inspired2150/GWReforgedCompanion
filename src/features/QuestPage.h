#pragma once

#include "../core/Feature.h"
#include "../core/WindowLook.h"
#include "HeroFrame.h"

// The Hero window's Quest Log page, in the manner of Guild Wars 2's Story Journal and in place of the game's Quest Log
// (J): your quests in their groups on the left, and the chosen one's objectives, story and rewards on the right.
// The Hero window (InventoryWindow) frames it; this draws what is inside.
class QuestPage : public Feature {
public:
    static QuestPage& Instance()
    {
        static QuestPage instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Quest Page"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_SCROLL; }

    struct Options {
        bool replace = true; // the quest log's key (J) opens this page instead
        WindowLook look;
    };

    void Init() override;
    void Update(float delta) override;

    [[nodiscard]] bool Enabled() const;
    [[nodiscard]] const WindowLook& Look() const;
    // The page has just come up: the active quest is the one shown
    void Opened();
    // Render thread
    void DrawContent(const HeroFrame::Place& place);

private:
    void DrawSettings();
};
