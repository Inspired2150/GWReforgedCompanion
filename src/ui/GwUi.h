#pragma once

#include <vector>

#include <string>

#include "../core/Common.h"

// Small widget kit for the GW Companion window: a dark, gold-trimmed look in the spirit of the Guild Wars 2 interface.
// Everything is drawn with ImGui draw lists on top of normal ImGui items, so hover, focus and input all behave as usual.

#include "../core/Fonts.h"
#include "../core/GwCheckBox.h"

namespace GwUi {
    // The interface scale the player has chosen, for metrics that are not in text units
    inline float Scale() { return ImGui::GetStyle().FontScaleMain; }

    // The UV corner that crops a texture to fill a box of the given size without squashing it
    inline ImVec2 UvCrop(IDirect3DTexture9* texture, const ImVec2& box)
    {
        D3DSURFACE_DESC desc{};
        if (!texture || FAILED(texture->GetLevelDesc(0, &desc)) || !desc.Width || !desc.Height || box.x <= 0.f || box.y <= 0.f) {
            return {1.f, 1.f};
        }
        const auto texture_aspect = static_cast<float>(desc.Width) / static_cast<float>(desc.Height);
        const auto box_aspect = box.x / box.y;
        return texture_aspect > box_aspect ? ImVec2{box_aspect / texture_aspect, 1.f} : ImVec2{1.f, texture_aspect / box_aspect};
    }

    constexpr ImU32 kBackground = IM_COL32(15, 14, 13, 248);
    constexpr ImU32 kSidebar = IM_COL32(20, 18, 16, 255);
    constexpr ImU32 kCard = IM_COL32(33, 30, 26, 236);
    constexpr ImU32 kCardTop = IM_COL32(42, 38, 32, 236);
    constexpr ImU32 kEdge = IM_COL32(104, 82, 46, 255);
    constexpr ImU32 kEdgeSoft = IM_COL32(64, 54, 38, 255);
    constexpr ImU32 kGold = IM_COL32(228, 192, 110, 255);
    constexpr ImU32 kGoldDim = IM_COL32(150, 118, 58, 255);
    constexpr ImU32 kCream = IM_COL32(236, 227, 208, 255);
    constexpr ImU32 kMuted = IM_COL32(152, 142, 124, 255);
    constexpr ImU32 kTrackOff = IM_COL32(56, 51, 44, 255);
    constexpr ImU32 kRed = IM_COL32(178, 52, 42, 255);

    inline ImU32 Lerp(const ImU32 a, const ImU32 b, const float t)
    {
        const auto av = ImGui::ColorConvertU32ToFloat4(a);
        const auto bv = ImGui::ColorConvertU32ToFloat4(b);
        return ImGui::ColorConvertFloat4ToU32({av.x + (bv.x - av.x) * t, av.y + (bv.y - av.y) * t, av.z + (bv.z - av.z) * t, av.w + (bv.w - av.w) * t});
    }

    inline ImU32 WithAlpha(const ImU32 color, const float alpha)
    {
        return (color & 0x00FFFFFFu) | (static_cast<ImU32>(std::clamp(alpha, 0.f, 1.f) * 255.f) << IM_COL32_A_SHIFT);
    }

    struct CardState {
        ImVec2 min{};
        float width = 0.f;
        float inner_left = 0.f;
        float inner_right = 0.f;
        bool open = false;
    };

    inline CardState& Card()
    {
        static CardState state;
        return state;
    }

    // ---- finding a setting: the rows say who they are as they are drawn ----
    struct Setting {
        std::string page;
        std::string card;
        std::string label;
        std::string help;
    };
    inline std::vector<Setting>* Index = nullptr; // while there is one, rows are noted down in it
    inline std::string IndexPage;                 // the page being drawn for it
    inline std::string CardTitle;                 // the card being drawn
    inline Setting Sought;                        // the row a search led to: brought into view and lit for a while
    inline double SoughtUntil = 0.0;
    inline bool SoughtScroll = false;

    // The left share of a row taken by its label
    constexpr float kLabelShare = 0.42f;

    inline void PushTheme()
    {
        ImGui::PushStyleColor(ImGuiCol_Text, kCream);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, kMuted);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, kBackground);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(24, 22, 19, 250));
        ImGui::PushStyleColor(ImGuiCol_Border, kEdge);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(24, 22, 19, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(46, 40, 30, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(60, 50, 32, 255));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, kGoldDim);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, kGold);
        ImGui::PushStyleColor(ImGuiCol_CheckMark, kGold);
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(46, 40, 31, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(74, 61, 36, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(96, 78, 42, 255));
        ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(60, 50, 32, 255));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(80, 66, 38, 255));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(96, 78, 42, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, 0);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(96, 78, 44, 255));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, kGoldDim);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, kGold);
        ImGui::PushStyleColor(ImGuiCol_Separator, kEdgeSoft);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 9.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {8.f, 4.f});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8.f, 6.f});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    }

    constexpr int kThemeColors = 23;
    constexpr int kThemeVars = 8;

    inline void PopTheme()
    {
        ImGui::PopStyleVar(kThemeVars);
        ImGui::PopStyleColor(kThemeColors);
    }

    // Guild Wars 2's frame for a panel on the screen: square corners, a hard dark edge, a faint light line just inside it
    // and the contents fading into shadow towards the edge. `screen` is the display height over 1080.
    inline void HudFrame(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max, const float screen)
    {
        const auto fade = std::floor(12.f * screen);
        constexpr ImU32 dark = IM_COL32(0, 0, 0, 110);
        constexpr ImU32 clear = IM_COL32(0, 0, 0, 0);
        draw_list->AddRectFilledMultiColor(min, {max.x, min.y + fade}, dark, dark, clear, clear);
        draw_list->AddRectFilledMultiColor({min.x, max.y - fade}, max, clear, clear, dark, dark);
        draw_list->AddRectFilledMultiColor(min, {min.x + fade, max.y}, dark, clear, clear, dark);
        draw_list->AddRectFilledMultiColor({max.x - fade, min.y}, max, clear, dark, dark, clear);
        const auto edge = std::max(2.f, std::floor(2.f * screen));
        draw_list->AddRect({min.x + edge / 2.f, min.y + edge / 2.f}, {max.x - edge / 2.f, max.y - edge / 2.f}, IM_COL32(8, 7, 6, 255), 0.f, 0, edge);
        draw_list->AddRect({min.x + edge, min.y + edge}, {max.x - edge, max.y - edge}, IM_COL32(190, 180, 160, 55));
    }

    inline void Diamond(ImDrawList* draw_list, const ImVec2& centre, const float radius, const ImU32 color)
    {
        draw_list->AddQuadFilled({centre.x, centre.y - radius}, {centre.x + radius, centre.y}, {centre.x, centre.y + radius}, {centre.x - radius, centre.y}, color);
    }

    // Thin gold rule with a diamond in the middle, as used under headings
    inline void Ornament(ImDrawList* draw_list, const ImVec2& from, const float width)
    {
        const auto mid = from.x + width / 2.f;
        draw_list->AddRectFilledMultiColor({from.x, from.y}, {mid, from.y + 1.f}, WithAlpha(kGold, 0.f), kGoldDim, kGoldDim, WithAlpha(kGold, 0.f));
        draw_list->AddRectFilledMultiColor({mid, from.y}, {from.x + width, from.y + 1.f}, kGoldDim, WithAlpha(kGold, 0.f), WithAlpha(kGold, 0.f), kGoldDim);
        Diamond(draw_list, {mid, from.y + 0.5f}, 3.f, kGold);
    }

    inline void ShadowText(ImDrawList* draw, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* text)
    {
        draw->AddText(font, size, {pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 235), text);
        draw->AddText(font, size, pos, color, text);
    }

    inline void BeginCard(const char* title, const char* = nullptr)
    {
        auto& card = Card();
        CardTitle = title;
        card.min = ImGui::GetCursorScreenPos();
        card.width = ImGui::GetContentRegionAvail().x;
        card.inner_left = card.min.x + 15.f * Scale();
        card.inner_right = card.min.x + card.width - 8.f * Scale();
        card.open = true;
        ImGui::BeginGroup();
        const float size = ImGui::GetFontSize() + 1.f;
        ShadowText(ImGui::GetWindowDrawList(), Fonts::QuestBold(), size, card.min, IM_COL32(255, 242, 211, 255), title);
        ImGui::Dummy({card.width, size + 2.f});
    }

    inline void EndCard()
    {
        auto& card = Card();
        if (card.open) {
            card.open = false;
            ImGui::EndGroup();
            ImGui::Dummy({1.f, 11.f * Scale()});
        }
    }

    inline float RowWidth() { return Card().inner_right - Card().inner_left; }

    inline float ControlX() { return Card().inner_left + RowWidth() * kLabelShare; }

    // How a row's help is shown: the Companion paints its own tooltip; the launcher, which shares these widgets, does not
    inline void (*HelpTip)(const char*) = nullptr;

    inline void RowTooltip(const char* help)
    {
        if (help && help[0] && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            if (HelpTip) {
                HelpTip(help);
            }
            else {
                ImGui::SetTooltip("%s", help);
            }
        }
    }

    inline void Row(const char* label, const char* help)
    {
        if (Index) {
            Index->push_back({IndexPage, CardTitle, label, help ? help : ""});
        }
        else if (ImGui::GetTime() < SoughtUntil && Sought.label == label && Sought.card == CardTitle) {
            if (SoughtScroll) {
                ImGui::SetScrollHereY(0.3f);
                SoughtScroll = false;
            }
            const auto at = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled({Card().inner_left - 6.f, at.y - 2.f}, {Card().inner_right + 6.f, at.y + ImGui::GetFrameHeight() + 2.f}, IM_COL32(214, 178, 96, 70), 4.f);
        }
    }

    // Draws the label of a row and moves the cursor to the control column of the same row
    inline float BeginRow(const char* label)
    {
        const auto row_start = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({Card().inner_left, row_start.y});
        const float size = ImGui::GetFontSize();
        const float length = Fonts::Quest()->CalcTextSizeA(size, FLT_MAX, 0.f, label).x;
        const bool stacked = length + 8.f > ControlX() - Card().inner_left;
        ShadowText(ImGui::GetWindowDrawList(), Fonts::Quest(), size,
                   {Card().inner_left, row_start.y + ImGui::GetStyle().FramePadding.y}, IM_COL32(248, 245, 237, 255), label);
        if (stacked) {
            ImGui::Dummy({1.f, ImGui::GetFrameHeight()});
            ImGui::SetCursorScreenPos({Card().inner_left, ImGui::GetCursorScreenPos().y});
            return RowWidth();
        }
        ImGui::SetCursorScreenPos({ControlX(), row_start.y});
        return Card().inner_right - ControlX();
    }

    inline bool Toggle(const char* label, bool* value, const char* help = nullptr)
    {
        Row(label, help);
        ImGui::SetCursorScreenPos({Card().inner_left, ImGui::GetCursorScreenPos().y});
        const bool clicked = GwCheckBox::Draw(label, value, IM_COL32(248, 245, 237, 255), RowWidth());
        RowTooltip(help);
        return clicked;
    }

    // Keep ImGui's slider input and keyboard behaviour, including Ctrl-click editing.
    template <typename T>
    inline bool SettingSlider(const char* label, T* value, T low, T high, ImGuiDataType type, const char* format, const char* help)
    {
        Row(label, help);
        ImGui::PushID(label);
        const float width = BeginRow(label);
        const auto start = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetFrameHeight();
        const float number = std::min(width * .36f, 68.f * Scale());
        const float left = start.x + number + 6.f;
        const float right = start.x + width;
        const float y = std::floor(start.y + height * .5f);
        const auto draw = ImGui::GetWindowDrawList();
        const auto id = ImGui::GetID("##slider");
        const bool editing = ImGui::TempInputIsActive(id) || ImGui::GetIO().KeyCtrl;
        if (!editing) {
            draw->AddLine({left, y}, {right, y}, IM_COL32(232, 224, 206, 210), 1.5f);
            for (float x : {left, right}) {
                draw->AddLine({x, y - height * .34f}, {x, y + height * .34f}, kCream, 2.f);
            }
            for (auto color : {ImGuiCol_FrameBg, ImGuiCol_FrameBgActive, ImGuiCol_FrameBgHovered, ImGuiCol_Border, ImGuiCol_Text}) {
                ImGui::PushStyleColor(color, 0);
            }
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, IM_COL32(220, 207, 165, 255));
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, IM_COL32(255, 247, 215, 255));
        }
        ImGui::SetCursorScreenPos({left, start.y});
        ImGui::SetNextItemWidth(right - left);
        const bool changed = ImGui::SliderScalar("##slider", type, value, &low, &high, format);
        if (!editing) {
            ImGui::PopStyleColor(7);
        }
        char text[64]{};
        ImGui::DataTypeFormatString(text, IM_ARRAYSIZE(text), type, value, format);
        const auto extent = ImGui::CalcTextSize(text);
        draw->AddRectFilled(start, {start.x + number, start.y + height}, IM_COL32(8, 7, 6, 212));
        draw->AddRect(start, {start.x + number, start.y + height}, IM_COL32(181, 165, 131, 105));
        draw->AddText({start.x + (number - extent.x) * .5f, start.y + (height - extent.y) * .5f}, kCream, text);
        RowTooltip(help);
        ImGui::PopID();
        return changed;
    }

    inline bool SliderFloat(const char* label, float* value, float low, float high, const char* format = "%.2f", const char* help = nullptr)
    {
        return SettingSlider(label, value, low, high, ImGuiDataType_Float, format, help);
    }

    inline bool SliderInt(const char* label, int* value, int low, int high, const char* format = "%d", const char* help = nullptr)
    {
        return SettingSlider(label, value, low, high, ImGuiDataType_S32, format, help);
    }

    inline bool Choice(const char* label, int* value, const char* const* names, const int count, const char* help = nullptr)
    {
        Row(label, help);
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(BeginRow(label));
        const bool changed = ImGui::Combo("##choice", value, names, count);
        RowTooltip(help);
        ImGui::PopID();
        return changed;
    }

    inline bool ColorRow(const char* label, ImU32* color, const char* help = nullptr)
    {
        Row(label, help);
        ImGui::PushID(label);
        BeginRow(label);
        auto value = ImGui::ColorConvertU32ToFloat4(*color);
        const float swatch = ImGui::GetFrameHeight() * 1.7f;
        ImGui::SetCursorScreenPos({Card().inner_right - swatch, ImGui::GetCursorScreenPos().y});
        ImGui::SetNextItemWidth(swatch);
        bool changed = false;
        if (ImGui::ColorEdit4("##color", &value.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_PickerHueWheel)) {
            *color = ImGui::ColorConvertFloat4ToU32(value);
            changed = true;
        }
        RowTooltip(help);
        ImGui::PopID();
        return changed;
    }

    inline bool Button(const char* label, const float width = 0.f)
    {
        Row(label, nullptr);
        ImGui::SetCursorScreenPos({Card().inner_left, ImGui::GetCursorScreenPos().y});
        return ImGui::Button(label, {width, 0.f});
    }

    // A read-only "label ... value" row with an optional status dot
    inline void Stat(const char* label, const char* value, const ImU32 color = kCream, const bool dot = false)
    {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        const auto row_height = ImGui::GetFrameHeight();
        ImGui::Dummy({RowWidth(), row_height});
        const auto text_size = ImGui::CalcTextSize(label);
        draw_list->AddText({Card().inner_left, start.y + (row_height - text_size.y) / 2.f}, kMuted, label);
        const auto value_size = ImGui::CalcTextSize(value);
        auto x = Card().inner_right - value_size.x;
        if (dot) {
            x -= 16.f;
            const ImVec2 centre{Card().inner_right - value_size.x - 8.f, start.y + row_height / 2.f};
            draw_list->AddCircleFilled(centre, 8.f, WithAlpha(color, 0.18f));
            draw_list->AddCircleFilled(centre, 4.f, color);
        }
        draw_list->AddText({Card().inner_right - value_size.x, start.y + (row_height - value_size.y) / 2.f}, color, value);
        (void)x;
    }

    inline void Note(const char* text)
    {
        ImGui::SetCursorScreenPos({Card().inner_left, ImGui::GetCursorScreenPos().y});
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(213, 207, 191, 255));
        ImGui::PushTextWrapPos(Card().inner_right - ImGui::GetWindowPos().x + ImGui::GetScrollX());
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
} // namespace GwUi
