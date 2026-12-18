#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include "../core/Fonts.h"
#include "../core/GwTooltip.h"
#include "HeroWidgets.h"

namespace HeroWidgets {
    void Write(const Place& place, const float x, const float y, const float size, const ImU32 colour, const std::string& words)
    {
        const auto font = Fonts::Quest();
        const auto pixels = size / 1.15f * place.k * Fonts::HudScale();
        const auto at = place.At(x, y);
        place.draw_list->AddText(font, pixels, {at.x + 1.f, at.y + 2.f}, IM_COL32(0, 0, 0, 220), words.c_str());
        place.draw_list->AddText(font, pixels, at, colour, words.c_str());
    }

    float WidthOf(const Place& place, const float size, const std::string& words)
    {
        return Fonts::Quest()->CalcTextSizeA(size / 1.15f * place.k * Fonts::HudScale(), FLT_MAX, 0.f, words.c_str()).x / place.k;
    }

    void Fill(const Place& place, const float x0, const float y0, const float x1, const float y1, const ImU32 colour) { place.draw_list->AddRectFilled(place.At(x0, y0), place.At(x1, y1), colour); }

    void Rim(const Place& place, const float x0, const float y0, const float x1, const float y1, const ImU32 colour, const float thick)
    {
        place.draw_list->AddRect(place.At(x0, y0), place.At(x1, y1), colour, 0.f, 0, std::max(1.f, std::round(thick * place.k)));
    }

    // A dark plate as Guild Wars 2 lays under a part of a page: nearly black, a black edge and a faint light line along its top
    void Plate(const Place& place, const float x0, const float y0, const float x1, const float y1, const int alpha)
    {
        Fill(place, x0, y0, x1, y1, IM_COL32(7, 8, 9, alpha));
        Rim(place, x0, y0, x1, y1, IM_COL32(0, 0, 0, 200));
        place.draw_list->AddLine(place.At(x0 + 1.f, y0 + 1.f), place.At(x1 - 1.f, y0 + 1.f), IM_COL32(210, 200, 180, 34));
    }

    // A place for the mouse: ImGui's own button, unseen
    bool Hit(const Place& place, const char* id, const float x0, const float y0, const float x1, const float y1)
    {
        const auto min = place.At(x0, y0);
        const auto max = place.At(x1, y1);
        ImGui::SetCursorScreenPos(min);
        return ImGui::InvisibleButton(id, {std::max(1.f, max.x - min.x), std::max(1.f, max.y - min.y)});
    }

    void Tip(const std::string& words)
    {
        GwTooltip::Begin();
        ImGui::TextUnformatted(words.c_str());
        GwTooltip::End();
    }

    bool Button(const Place& place, const char* id, const float x, const float y, const float width, const float height, const std::string& label, const bool lit, const bool enabled)
    {
        const bool clicked = Hit(place, id, x, y, x + width, y + height) && enabled;
        const bool hovered = enabled && ImGui::IsItemHovered();
        Fill(place, x, y, x + width, y + height, lit ? IM_COL32(66, 56, 36, 255) : hovered ? IM_COL32(44, 38, 28, 250) : IM_COL32(9, 8, 8, 238));
        Rim(place, x, y, x + width, y + height, lit || hovered ? IM_COL32(168, 148, 100, 255) : IM_COL32(70, 62, 46, 255));
        const auto wide = WidthOf(place, TextSizes::heroButton, label);
        Write(place, x + (width - wide) / 2.f, y + (height - TextSizes::heroButton) / 2.f - 1.f, TextSizes::heroButton, !enabled ? IM_COL32(110, 106, 98, 255) : lit ? GOLD : WHITE, label);
        return clicked;
    }

    // An ImGui window over part of the page, so that its pieces take the mouse and the keys
    bool Region(const char* id, const Place& place, const float x0, const float y0, const float x1, const float y1, const bool covered)
    {
        const auto from = place.At(x0, y0);
        const auto to = place.At(x1, y1);
        ImGui::SetNextWindowPos(from);
        ImGui::SetNextWindowSize({to.x - from.x, to.y - from.y});
        auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
        if (covered) {
            flags |= ImGuiWindowFlags_NoMouseInputs;
        }
        return ImGui::Begin(id, nullptr, flags);
    }

    void PushStyle(const float k)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, std::max(6.f, 10.f * k));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(8, 6, 5, 190));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(52, 44, 30, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 170));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(122, 116, 88, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, IM_COL32(156, 148, 112, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, IM_COL32(186, 176, 132, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, WHITE);
    }

    void PopStyle()
    {
        ImGui::PopStyleColor(7);
        ImGui::PopStyleVar(4);
    }
}
