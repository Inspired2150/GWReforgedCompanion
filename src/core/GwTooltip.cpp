#include "Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>

#include "Fonts.h"
#include "GwTooltip.h"
#include "Textures.h"

namespace {
    // measured from Guild Wars 2 on a screen 1440 high
    constexpr float PAD = 8.f;
    constexpr float ICON = 30.f;
    const float& NAME = TextSizes::tipName;
    const float& BODY = TextSizes::tipBody;
    constexpr float WIDEST = 330.f;
    constexpr float NARROWEST = 170.f;

    ImVec2 last_size{220.f, 60.f}; // how big the last tooltip made of widgets came out

    ImVec2 Measure(ImFont* font, const float size, const std::string& text, const float wrap = 0.f)
    {
        return font->CalcTextSizeA(size, FLT_MAX, wrap, text.c_str());
    }

    // Lays the words of a line out, wrapping at the width given; draws them when there is a list to draw into.
    // Returns how wide and how high the line came out.
    ImVec2 Flow(ImDrawList* draw_list, const GwTooltip::Line& line, const ImVec2& origin, const float width)
    {
        const auto k = GwTooltip::Scale();
        const auto font = line.italic ? Fonts::TooltipItalic() : Fonts::Tooltip();
        const auto size = BODY * k;
        const auto picture = 15.f * k;
        float x = 0.f, y = 0.f, widest = 0.f;
        const auto room = [&](const float wanted) {
            if (x > 0.f && x + wanted > width + 0.5f) {
                x = 0.f;
                y += size;
            }
        };
        if (line.lead) {
            const auto picture_size = 16.f * k;
            if (draw_list) {
                draw_list->AddImage(line.lead, {origin.x, origin.y + k}, {origin.x + picture_size, origin.y + k + picture_size});
            }
            x = picture_size + 5.f * k;
        }
        for (const auto& span : line.spans) {
            size_t from = 0;
            while (from < span.text.size()) {
                // a word, with the spaces that follow it
                auto to = span.text.find(' ', from);
                to = to == std::string::npos ? span.text.size() : span.text.find_first_not_of(' ', to);
                to = to == std::string::npos ? span.text.size() : to;
                auto word = span.text.substr(from, to - from);
                from = to;
                const auto end = word.find_last_not_of(' ');
                const auto bare = end == std::string::npos ? 0.f : Measure(font, size, word.substr(0, end + 1)).x;
                room(bare);
                if (x == 0.f && end == std::string::npos) {
                    continue; // no line starts with a space
                }
                if (draw_list) {
                    GwTooltip::Text(draw_list, font, size, {origin.x + x, origin.y + y}, span.color, word);
                }
                widest = std::max(widest, x + bare);
                x += Measure(font, size, word).x;
            }
            if (span.icon) {
                room(picture + 2.f * k);
                if (draw_list) {
                    draw_list->AddImage(span.icon, {origin.x + x + 2.f * k, origin.y + y + 1.f * k}, {origin.x + x + 2.f * k + picture, origin.y + y + 1.f * k + picture});
                }
                x += picture + 2.f * k;
                widest = std::max(widest, x);
                x += 6.f * k;
            }
        }
        return {widest, y + size};
    }

    struct Laid {
        ImVec2 size{};
        float inner = 0.f;
    };

    Laid Lay(const GwTooltip::Panel& panel)
    {
        const auto k = GwTooltip::Scale();
        const auto font = Fonts::Tooltip();
        const auto name_left = panel.icon ? (ICON + 8.f) * k : 0.f;
        auto width = std::min(WIDEST * k, name_left + Measure(font, NAME * k, panel.name).x);
        if (!panel.header.empty()) {
            width = std::max(width, Measure(Fonts::TooltipItalic(), BODY * k, panel.header).x);
        }
        for (const auto& line : panel.lines) {
            width = std::max(width, Flow(nullptr, line, {}, WIDEST * k).x);
        }
        width = std::ceil(std::max(width, NARROWEST * k));
        auto height = panel.header.empty() ? 0.f : (BODY + 4.f) * k;
        height += std::max(panel.icon ? ICON * k : 0.f, Measure(font, NAME * k, panel.name, width - name_left).y);
        for (const auto& line : panel.lines) {
            height += line.gap * k + Flow(nullptr, line, {}, width).y;
        }
        return {{width + PAD * 2.f * k, std::ceil(height) + PAD * 2.f * k}, width};
    }

    void Paint(ImDrawList* draw_list, const GwTooltip::Panel& panel, const Laid& laid, const ImVec2& min)
    {
        const auto k = GwTooltip::Scale();
        const auto font = Fonts::Tooltip();
        GwTooltip::Box(draw_list, min, {min.x + laid.size.x, min.y + laid.size.y});
        ImVec2 at{min.x + PAD * k, min.y + PAD * k};
        if (!panel.header.empty()) {
            GwTooltip::Text(draw_list, Fonts::TooltipItalic(), BODY * k, at, IM_COL32(170, 170, 170, 255), panel.header);
            at.y += (BODY + 4.f) * k;
        }
        const auto name_left = panel.icon ? (ICON + 8.f) * k : 0.f;
        const auto name_height = Measure(font, NAME * k, panel.name, laid.inner - name_left).y;
        const auto row = std::max(panel.icon ? ICON * k : 0.f, name_height);
        if (panel.icon) {
            draw_list->AddRectFilled(at, {at.x + ICON * k, at.y + ICON * k}, IM_COL32(10, 9, 9, 255));
            draw_list->AddImage(panel.icon, {at.x + k, at.y + k}, {at.x + (ICON - 1.f) * k, at.y + (ICON - 1.f) * k});
            draw_list->AddRect(at, {at.x + ICON * k, at.y + ICON * k}, IM_COL32(150, 140, 126, 255), 0.f, 0, std::max(1.f, k));
        }
        GwTooltip::Text(draw_list, font, NAME * k, {at.x + name_left, at.y + (row - name_height) / 2.f}, panel.name_color, panel.name, laid.inner - name_left);
        at.y += row;
        for (const auto& line : panel.lines) {
            at.y += line.gap * k;
            at.y += Flow(draw_list, line, at, laid.inner).y;
        }
    }
} // namespace

void GwTooltip::Place(const ImVec2& size)
{
    const auto display = ImGui::GetIO().DisplaySize;
    const auto mouse = ImGui::GetMousePos();
    // the distance is of the screen, not of the tooltip's size
    const auto gap = Look().distance * display.y / 1440.f;
    const auto x = std::clamp(mouse.x, 0.f, std::max(0.f, display.x - size.x));
    const auto above = mouse.y - gap - size.y;
    const auto below = mouse.y + gap;
    auto y = above;
    if (Look().below) {
        y = below + size.y <= display.y || above < 0.f ? std::min(below, std::max(0.f, display.y - size.y)) : above;
    }
    else if (above < 0.f) {
        y = std::min(below, std::max(0.f, display.y - size.y));
    }
    ImGui::SetNextWindowPos({x, y}, ImGuiCond_Always);
}

GwTooltip::Style& GwTooltip::Look()
{
    static Style style;
    return style;
}

float GwTooltip::Scale()
{
    return ImGui::GetIO().DisplaySize.y / 1440.f * std::clamp(Look().size, 0.7f, 2.2f);
}

void GwTooltip::Box(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max)
{
    const auto k = Scale();
    const auto background = Textures::FromAsset("gw2/tooltip/background.png");
    if (background && *background) {
        // drawn at its own size, not stretched, and as see-through as it is: the patch of window art that Guild Wars 2's
        // tooltips show
        const ImVec2 uv{std::min(1.f, (max.x - min.x) / (512.f * k)), std::min(1.f, (max.y - min.y) / (512.f * k))};
        draw_list->AddImage(*background, min, max, {0.f, 0.f}, uv);
    }
    else {
        draw_list->AddRectFilled(min, max, IM_COL32(26, 24, 21, 250));
    }
    if (const auto shade = std::clamp(Look().shade, 0.f, 1.f); shade > 0.f) {
        draw_list->AddRectFilled(min, max, IM_COL32(9, 8, 7, static_cast<int>(shade * 255.f)));
    }
    const auto edge = std::max(1.f, std::floor(2.f * k));
    draw_list->AddRect({min.x + edge / 2.f, min.y + edge / 2.f}, {max.x - edge / 2.f, max.y - edge / 2.f}, IM_COL32(4, 4, 4, 235), 0.f, 0, edge);
}

void GwTooltip::Text(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& at, const ImU32 color, const std::string& text, const float wrap)
{
    const auto edge = std::max(1.f, std::floor(size / 15.f));
    draw_list->AddText(font, size, {at.x + edge, at.y + edge}, IM_COL32(0, 0, 0, 215), text.c_str(), nullptr, wrap);
    draw_list->AddText(font, size, at, color, text.c_str(), nullptr, wrap);
}

void GwTooltip::Map(const std::string& text, const ImVec2& at, const std::function<ImVec2(float, float)>& to_screen)
{
    static int spoken_in = -1; // the frame that last had a map tooltip
    if (text.empty() || spoken_in == ImGui::GetFrameCount()) {
        return;
    }
    spoken_in = ImGui::GetFrameCount();
    std::vector<Line> lines;
    for (size_t from = 0; from <= text.size();) {
        const auto to = std::min(text.find('\n', from), text.size());
        if (to > from) {
            lines.push_back({{{text.substr(from, to - from), lines.empty() ? IM_COL32(255, 255, 255, 255) : IM_COL32(170, 170, 170, 255)}}});
        }
        from = to + 1;
    }
    // game units from you: the gap on screen over how many pixels this map gives a unit
    if (const auto player = GW::Agents::GetControlledCharacter(); player && to_screen) {
        const auto here = to_screen(player->pos.x, player->pos.y);
        const auto along = to_screen(player->pos.x + 1000.f, player->pos.y);
        const auto unit = std::hypot(along.x - here.x, along.y - here.y) / 1000.f;
        if (unit > 0.f) {
            const auto away = static_cast<int>(std::lround(std::hypot(at.x - here.x, at.y - here.y) / unit / 10.f)) * 10;
            auto figure = std::to_string(away);
            for (int i = static_cast<int>(figure.size()) - 3; i > 0; i -= 3) {
                figure.insert(static_cast<size_t>(i), ",");
            }
            lines.push_back({{{figure + " away", IM_COL32(215, 215, 215, 255)}}});
        }
    }
    const auto k = Scale();
    ImVec2 inner{};
    for (const auto& line : lines) {
        const auto size = Flow(nullptr, line, {}, WIDEST * k);
        inner.x = std::max(inner.x, size.x);
        inner.y += size.y;
    }
    const ImVec2 whole{std::ceil(inner.x) + PAD * 2.f * k, std::ceil(inner.y) + PAD * 2.f * k};
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    Place(whole);
    if (ImGui::BeginTooltip()) {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto min = ImGui::GetCursorScreenPos();
        ImGui::Dummy(whole);
        Box(draw_list, min, {min.x + whole.x, min.y + whole.y});
        ImVec2 cursor{min.x + PAD * k, min.y + PAD * k};
        for (const auto& line : lines) {
            cursor.y += Flow(draw_list, line, cursor, inner.x + 1.f).y;
        }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

void GwTooltip::Show(const std::vector<Panel>& panels)
{
    if (panels.empty()) {
        return;
    }
    std::vector<Laid> laid;
    ImVec2 whole{};
    const auto between = 6.f * Scale();
    for (const auto& panel : panels) {
        laid.push_back(Lay(panel));
        whole.x += laid.back().size.x + (whole.x > 0.f ? between : 0.f);
        whole.y = std::max(whole.y, laid.back().size.y);
    }
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    Place(whole);
    if (ImGui::BeginTooltip()) {
        const auto draw_list = ImGui::GetWindowDrawList();
        auto at = ImGui::GetCursorScreenPos();
        ImGui::Dummy(whole);
        for (size_t i = 0; i < panels.size(); i++) {
            Paint(draw_list, panels[i], laid[i], at);
            at.x += laid[i].size.x + between;
        }
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

void GwTooltip::Begin()
{
    const auto k = Scale();
    Place(last_size);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, IM_COL32(170, 170, 170, 255));
    ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(255, 255, 255, 40));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {PAD * k, PAD * k});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6.f * k, 2.f * k});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    // the size the other tooltips use, whatever the interface's own text size is set to
    ImGui::PushFont(Fonts::Tooltip(), BODY * k / std::max(0.1f, ImGui::GetStyle().FontScaleMain));
    ImGui::BeginTooltip();
    // the panel goes underneath, once it is known how much it has to hold
    const auto draw_list = ImGui::GetWindowDrawList();
    draw_list->ChannelsSplit(2);
    draw_list->ChannelsSetCurrent(1);
    ImGui::BeginGroup();
}

void GwTooltip::End()
{
    ImGui::EndGroup();
    const auto k = Scale();
    const auto draw_list = ImGui::GetWindowDrawList();
    const auto min = ImGui::GetWindowPos();
    const auto held = ImGui::GetItemRectMax();
    draw_list->ChannelsSetCurrent(0);
    draw_list->PushClipRectFullScreen();
    Box(draw_list, min, {held.x + PAD * k, held.y + PAD * k});
    last_size = {held.x + PAD * k - min.x, held.y + PAD * k - min.y};
    draw_list->PopClipRect();
    draw_list->ChannelsMerge();
    ImGui::EndTooltip();
    ImGui::PopFont();
    ImGui::PopStyleVar(5);
    ImGui::PopStyleColor(5);
}

void GwTooltip::Tip(const char* format, ...)
{
    char text[1024];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    Begin();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + WIDEST * Scale());
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    End();
}
