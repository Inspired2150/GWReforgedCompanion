#pragma once

namespace Fonts {
    // Pixel sizes the interface uses for headings and labels (body text is the font's own size).
    enum class Size {
        text = 16,
        header2 = 18,
        header1 = 20,
        label = 24,
        large = 40,
    };

    // Builds the font atlas inside the current ImGui context: Source Sans Pro with Font Awesome icons merged in.
    void Build();

    ImFont* Main();

    // Trebuchet, which is close to the lettering of Guild Wars 2, upright and italic. Main() if Windows lacks it.
    ImFont* Quest();
    ImFont* QuestItalic();
    ImFont* QuestBold();

    // The lettering of the in-game panels (inventory window and the like): which Windows font, and how big, relative to
    // what each panel asks for. Saved with the Companion window settings.
    int HudFontCount();
    const char* HudFontName(int index);
    int& HudFont();
    float& HudScale();
    // The font of the window being drawn, while it has one of its own (numbered as TooltipFont); see WindowLook
    int& PanelFont();

    // The lettering of the tooltips: 0 is that of the panels, otherwise one more than the number of a font above
    int& TooltipFont();
    ImFont* Tooltip();
    ImFont* TooltipItalic();
    // Loads the chosen fonts if they are not yet; call before the frame starts.
    void ApplyHudFont();

    // How big the whole interface is drawn, relative to the base text size. Saved with the Companion window settings.
    float& UiScale();

    inline float Px(const Size size) { return static_cast<float>(size); }
} // namespace Fonts
