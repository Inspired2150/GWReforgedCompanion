#pragma once

// How one of the Companion's own windows is lettered and painted, as chosen on its settings page
struct WindowLook {
    int font = 0;      // 0 is the game panels' font, otherwise one more than its number (Fonts::HudFontName)
    float text = 1.f;  // on top of the game panels' text size
    float shade = 0.f; // 0 the painted background as it is, 1 much darker
};

namespace WindowLooks {
    // While one of these lives, what is drawn is lettered and shaded as the window it is for. Render thread.
    class Use {
    public:
        explicit Use(const WindowLook& look);
        ~Use();
        Use(const Use&) = delete;
        Use& operator=(const Use&) = delete;

    private:
        int font_before;
        float scale_before;
        float shade_before;
    };

    // The colour to draw a window's painted background with: white, or darker as the window in use asks
    ImU32 Tint(int alpha = 255);

    // The card of a window's settings page. `size` is the window's own, where it can be changed.
    void Card(const char* title, WindowLook& look, float* size, float smallest, float largest, const char* size_help);
}
