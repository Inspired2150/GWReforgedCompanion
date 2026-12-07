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

    // How big the whole interface is drawn, relative to the base text size. Saved with the Companion window settings.
    float& UiScale();

    inline float Px(const Size size) { return static_cast<float>(size); }
} // namespace Fonts
