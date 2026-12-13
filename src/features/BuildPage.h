#pragma once

#include "../core/Feature.h"
#include "../core/WindowLook.h"
#include "HeroFrame.h"

// The Hero window's Build page, in place of the game's Skills and Attributes window (K): your saved builds, the bar,
// the attributes and every skill there is to put on it, for whoever the window's tabs show. Builds are changed as the
// game changes them from a saved template, so only in towns and outposts.
// The Hero window (InventoryWindow) frames it, keeps its place and shows the tabs; this draws what is inside.
class BuildPage : public Feature {
public:
    static BuildPage& Instance()
    {
        static BuildPage instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Build Page"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_BOOK; }

    struct Options {
        bool replace = true; // the game's Skills and Attributes key (K) opens this page instead
        WindowLook look;
    };

    void Init() override;

    [[nodiscard]] bool Enabled() const;
    [[nodiscard]] const WindowLook& Look() const;
    // The page has just come up: the saved builds are read again, and what was held for a look before is forgotten
    void Opened();
    // Render thread. `who` is the chosen one's name; `covered` while the Hero window has a list open over the page
    void DrawContent(const HeroFrame::Place& place, uint32_t agent_id, bool hero, const std::string& who, bool covered);

private:
    void DrawSettings();
};
