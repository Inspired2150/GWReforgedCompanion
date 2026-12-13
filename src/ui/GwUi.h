#pragma once

#include <vector>

#include <string>

#include "../core/Common.h"

// Small widget kit for the GW Companion window: a dark, gold-trimmed look in the spirit of the Guild Wars 2 interface.
// Everything is drawn with ImGui draw lists on top of normal ImGui items, so hover, focus and input all behave as usual.

#include "../core/Fonts.h"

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
        ImDrawListSplitter splitter;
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

    inline void PageHeader(const char* icon, const char* title, const char* subtitle)
    {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        const auto width = ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(Fonts::Main(), Fonts::Px(Fonts::Size::label));
        const auto title_height = ImGui::GetTextLineHeight();
        draw_list->AddText({start.x + 2.f, start.y + 1.f}, IM_COL32(0, 0, 0, 200), title);
        draw_list->AddText({start.x, start.y}, kGold, title);
        ImGui::PopFont();
        if (icon) {
            const auto title_width = [&] {
                ImGui::PushFont(Fonts::Main(), Fonts::Px(Fonts::Size::label));
                const auto size = ImGui::CalcTextSize(title);
                ImGui::PopFont();
                return size.x;
            }();
            draw_list->AddText({start.x + title_width + 12.f, start.y + title_height * 0.28f}, kGoldDim, icon);
        }
        draw_list->AddText({start.x + 1.f, start.y + title_height + 2.f}, kMuted, subtitle);
        const auto rule_y = start.y + title_height + ImGui::GetTextLineHeight() + 12.f;
        Ornament(draw_list, {start.x, rule_y}, width);
        ImGui::Dummy({width, rule_y - start.y + 10.f});
    }

    inline void BeginCard(const char* title, const char* icon = nullptr)
    {
        auto& card = Card();
        const auto draw_list = ImGui::GetWindowDrawList();
        constexpr float padding = 14.f;
        CardTitle = title;
        card.min = ImGui::GetCursorScreenPos();
        card.width = ImGui::GetContentRegionAvail().x;
        card.inner_left = card.min.x + padding;
        card.inner_right = card.min.x + card.width - padding;
        card.open = true;
        card.splitter.Split(draw_list, 2);
        card.splitter.SetCurrentChannel(draw_list, 1);

        ImGui::BeginGroup();
        ImGui::Dummy({card.width, 6.f});
        ImGui::SetCursorScreenPos({card.inner_left, ImGui::GetCursorScreenPos().y});
        const auto title_pos = ImGui::GetCursorScreenPos();
        Diamond(draw_list, {title_pos.x + 4.f, title_pos.y + ImGui::GetTextLineHeight() / 2.f}, 3.5f, kGold);
        float text_x = title_pos.x + 14.f;
        if (icon) {
            draw_list->AddText({text_x, title_pos.y}, kGoldDim, icon);
            text_x += ImGui::CalcTextSize(icon).x + 6.f;
        }
        draw_list->AddText({text_x, title_pos.y}, kGold, title);
        ImGui::Dummy({card.inner_right - card.inner_left, ImGui::GetTextLineHeight() + 4.f});
        draw_list->AddLine({card.inner_left, ImGui::GetCursorScreenPos().y}, {card.inner_right, ImGui::GetCursorScreenPos().y}, kEdgeSoft);
        ImGui::Dummy({1.f, 4.f});
    }

    inline void EndCard()
    {
        auto& card = Card();
        if (!card.open) {
            return;
        }
        card.open = false;
        const auto draw_list = ImGui::GetWindowDrawList();
        ImGui::Dummy({card.width, 6.f});
        ImGui::EndGroup();
        const ImVec2 max{card.min.x + card.width, ImGui::GetItemRectMax().y};
        card.splitter.SetCurrentChannel(draw_list, 0);
        draw_list->AddRectFilledMultiColor(card.min, max, kCardTop, kCardTop, kCard, kCard);
        draw_list->AddRect(card.min, max, kEdgeSoft, 5.f);
        draw_list->AddRect({card.min.x + 1.f, card.min.y + 1.f}, {max.x - 1.f, max.y - 1.f}, IM_COL32(255, 235, 190, 12), 5.f);
        card.splitter.Merge(draw_list);
        card.splitter.ClearFreeMemory();
        ImGui::SetCursorScreenPos({card.min.x, max.y});
        ImGui::Dummy({card.width, 12.f});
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
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SetCursorScreenPos({ControlX(), row_start.y});
        return Card().inner_right - ControlX();
    }

    inline bool Toggle(const char* label, bool* value, const char* help = nullptr)
    {
        Row(label, help);
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        const auto row_height = ImGui::GetFrameHeight();
        ImGui::PushID(label);
        ImGui::SetCursorScreenPos({Card().inner_left, start.y});
        const bool clicked = ImGui::InvisibleButton("##toggle", {RowWidth(), row_height});
        const bool hovered = ImGui::IsItemHovered();
        if (clicked) {
            *value = !*value;
        }
        auto& amount = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##amount"), *value ? 1.f : 0.f);
        const auto target = *value ? 1.f : 0.f;
        amount += (target - amount) * std::min(1.f, ImGui::GetIO().DeltaTime * 16.f);

        const auto text_size = ImGui::CalcTextSize(label);
        draw_list->AddText({Card().inner_left, start.y + (row_height - text_size.y) / 2.f}, hovered ? kGold : kCream, label);
        const auto pill_height = row_height * 0.62f;
        const auto pill_width = pill_height * 1.9f;
        const ImVec2 pill_min{Card().inner_right - pill_width, start.y + (row_height - pill_height) / 2.f};
        const ImVec2 pill_max{pill_min.x + pill_width, pill_min.y + pill_height};
        draw_list->AddRectFilled(pill_min, pill_max, Lerp(kTrackOff, kGoldDim, amount), pill_height / 2.f);
        draw_list->AddRect(pill_min, pill_max, Lerp(kEdgeSoft, kGold, amount), pill_height / 2.f);
        const auto knob_radius = pill_height / 2.f - 2.5f;
        const auto knob_x = pill_min.x + pill_height / 2.f + (pill_width - pill_height) * amount;
        draw_list->AddCircleFilled({knob_x, (pill_min.y + pill_max.y) / 2.f}, knob_radius, Lerp(kMuted, kCream, amount));
        RowTooltip(help);
        ImGui::PopID();
        return clicked;
    }

    inline bool SliderFloat(const char* label, float* value, const float low, const float high, const char* format = "%.2f", const char* help = nullptr)
    {
        Row(label, help);
        ImGui::PushID(label);
        const auto width = BeginRow(label);
        ImGui::SetNextItemWidth(width);
        const bool changed = ImGui::SliderFloat("##slider", value, low, high, format);
        RowTooltip(help);
        ImGui::PopID();
        return changed;
    }

    inline bool SliderInt(const char* label, int* value, const int low, const int high, const char* format = "%d", const char* help = nullptr)
    {
        Row(label, help);
        ImGui::PushID(label);
        const auto width = BeginRow(label);
        ImGui::SetNextItemWidth(width);
        const bool changed = ImGui::SliderInt("##slider", value, low, high, format);
        RowTooltip(help);
        ImGui::PopID();
        return changed;
    }

    // Segmented control for a few options, a drop-down for many
    inline bool Choice(const char* label, int* value, const char* const* names, const int count, const char* help = nullptr)
    {
        Row(label, help);
        ImGui::PushID(label);
        const auto start = ImGui::GetCursorScreenPos();
        const auto width = BeginRow(label);
        bool changed = false;
        float widest = 0.f;
        for (int i = 0; i < count; i++) {
            widest = std::max(widest, ImGui::CalcTextSize(names[i]).x);
        }
        if (count <= 3 && widest + 20.f < width / static_cast<float>(count)) {
            const auto draw_list = ImGui::GetWindowDrawList();
            const auto height = ImGui::GetFrameHeight();
            const auto segment = width / static_cast<float>(count);
            for (int i = 0; i < count; i++) {
                const ImVec2 min{ControlX() + segment * static_cast<float>(i), start.y};
                const ImVec2 max{min.x + segment, start.y + height};
                ImGui::SetCursorScreenPos(min);
                ImGui::PushID(i);
                const bool pressed = ImGui::InvisibleButton("##segment", {segment, height});
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                if (pressed && *value != i) {
                    *value = i;
                    changed = true;
                }
                const bool selected = *value == i;
                const auto rounding = 4.f;
                const auto corners = count == 1 ? ImDrawFlags_RoundCornersAll : i == 0 ? ImDrawFlags_RoundCornersLeft : i == count - 1 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone;
                draw_list->AddRectFilled(min, max, selected ? kGoldDim : (hovered ? IM_COL32(52, 45, 33, 255) : IM_COL32(26, 24, 21, 255)), rounding, corners);
                draw_list->AddRect(min, max, selected ? kGold : kEdgeSoft, rounding, corners);
                const auto size = ImGui::CalcTextSize(names[i]);
                draw_list->AddText({min.x + (segment - size.x) / 2.f, min.y + (height - size.y) / 2.f}, selected ? IM_COL32(20, 16, 10, 255) : kCream, names[i]);
            }
            ImGui::SetCursorScreenPos({Card().inner_left, start.y + height});
            ImGui::Dummy({1.f, ImGui::GetStyle().ItemSpacing.y - 2.f});
        }
        else {
            ImGui::SetNextItemWidth(width);
            if (ImGui::BeginCombo("##choice", names[std::clamp(*value, 0, count - 1)])) {
                for (int i = 0; i < count; i++) {
                    if (ImGui::Selectable(names[i], *value == i)) {
                        *value = i;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
        }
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
        ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
        ImGui::PushTextWrapPos(Card().inner_right - ImGui::GetWindowPos().x + ImGui::GetScrollX());
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
} // namespace GwUi
