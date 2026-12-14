#include "Common.h"

#include "Fonts.h"
#include "GwCheckBox.h"
#include "Textures.h"

namespace {
    // The art is 32 across, with a box of 14 in the middle of it and a tick that reaches up and out to the right
    constexpr float ART = 32.f;
    constexpr float BOX_FROM = 9.f;
    constexpr float BOX = 14.f;
    constexpr float GAP = 7.f;

    // Pixels of screen for one of the art's, so that the box stands as tall as the lettering beside it
    float Unit() { return ImGui::GetFontSize() / 16.f; }

    IDirect3DTexture9* Picture(const bool ticked, const bool hovered)
    {
        static IDirect3DTexture9** pictures[4] = {};
        static constexpr const char* names[4] = {"gw2/options/check_off.png", "gw2/options/check_off_hover.png", "gw2/options/check_on.png", "gw2/options/check_on_hover.png"};
        const int index = (ticked ? 2 : 0) + (hovered ? 1 : 0);
        if (!pictures[index]) {
            pictures[index] = Textures::FromAsset(names[index]);
        }
        return pictures[index] ? *pictures[index] : nullptr;
    }
}

float GwCheckBox::Width(const char* label)
{
    const auto k = Unit();
    return (BOX + GAP) * k + Fonts::Quest()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.f, label, ImGui::FindRenderedTextEnd(label)).x;
}

bool GwCheckBox::Draw(const char* label, bool* value, const ImU32 colour, const float row_width)
{
    const auto k = Unit();
    const auto start = ImGui::GetCursorScreenPos();
    const auto size = ImGui::GetFontSize();
    const auto height = size + (row_width > 0.f ? 1.f : 4.f);
    const bool clicked = ImGui::InvisibleButton(label, {row_width > 0.f ? row_width : Width(label), height});
    if (clicked) {
        *value = !*value;
    }
    const bool hovered = ImGui::IsItemHovered();
    const auto draw_list = ImGui::GetWindowDrawList();
    const ImVec2 box{std::floor(start.x), std::floor(start.y + (height - BOX * k) / 2.f)};
    if (const auto picture = Picture(*value, hovered)) {
        const ImVec2 art{box.x - BOX_FROM * k, box.y - BOX_FROM * k};
        draw_list->AddImage(picture, art, {art.x + ART * k, art.y + ART * k});
    }
    else {
        // without the art, a plain box that still says which way it is set
        draw_list->AddRectFilled(box, {box.x + BOX * k, box.y + BOX * k}, *value ? colour : IM_COL32(10, 10, 8, 255));
        draw_list->AddRect(box, {box.x + BOX * k, box.y + BOX * k}, colour);
    }
    const ImVec2 text{std::floor(box.x + (BOX + GAP) * k), std::floor(start.y + (height - size) / 2.f)};
    const auto end = ImGui::FindRenderedTextEnd(label);
    draw_list->AddText(Fonts::Quest(), size, {text.x + 1.f, text.y + 1.f}, IM_COL32(0, 0, 0, 230), label, end);
    draw_list->AddText(Fonts::Quest(), size, text, hovered ? IM_COL32(255, 255, 255, 255) : colour, label, end);
    return clicked;
}
