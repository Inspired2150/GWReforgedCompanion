#include "Common.h"

#include "../ui/GwUi.h"
#include "Fonts.h"
#include "WindowLook.h"

namespace {
    float shade = 0.f; // that of the window being drawn
}

WindowLooks::Use::Use(const WindowLook& look) : font_before(Fonts::PanelFont()), scale_before(Fonts::HudScale()), shade_before(shade)
{
    Fonts::PanelFont() = look.font;
    Fonts::HudScale() = scale_before * std::clamp(look.text, 0.7f, 1.6f);
    shade = std::clamp(look.shade, 0.f, 1.f);
}

WindowLooks::Use::~Use()
{
    Fonts::PanelFont() = font_before;
    Fonts::HudScale() = scale_before;
    shade = shade_before;
}

ImU32 WindowLooks::Tint(const int alpha)
{
    const auto light = static_cast<int>(255.f * (1.f - 0.75f * shade));
    return IM_COL32(light, light, light, alpha);
}

void WindowLooks::Card(const char* title, WindowLook& look, float* size, const float smallest, const float largest, const char* size_help)
{
    ImGui::PushID(title);
    GwUi::BeginCard(title, ICON_FA_FONT);
    {
        const char* names[17] = {"Same as the game panels"};
        const auto count = std::min(Fonts::HudFontCount(), 16);
        for (int i = 0; i < count; i++) {
            names[i + 1] = Fonts::HudFontName(i);
        }
        GwUi::Choice("Font", &look.font, names, count + 1, "The lettering of this window. The fonts come with Windows.");
    }
    GwUi::SliderFloat("Text size", &look.text, 0.8f, 1.4f, "%.2f", "How big this window's text is, on top of the game panels' text size.");
    if (size) {
        GwUi::SliderFloat("Window size", size, smallest, largest, "%.2f", size_help);
    }
    GwUi::SliderFloat("Darker background", &look.shade, 0.f, 1.f, "%.2f", "0 is the painted window as it is. Turn it up if the words are hard to read.");
    if (GwUi::Button(ICON_FA_UNDO "  Back to the defaults")) {
        look = {};
        if (size) {
            *size = 1.f;
        }
    }
    GwUi::EndCard();
    ImGui::PopID();
}
