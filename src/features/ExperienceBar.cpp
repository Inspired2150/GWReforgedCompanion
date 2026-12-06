#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/MapMgr.h>

#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ExperienceBar.h"

namespace {
    ExperienceBar::Options options;
    bool reset_position = false;

    constexpr uint32_t MAX_LEVEL = 20;
    constexpr uint32_t SKILL_POINT_CAP = 15000;
    constexpr const char* badge_names[] = {"Skill points earned in total", "Skill points available", "Skills unlocked"};

    struct Progress {
        float fraction = 0.f;
        uint32_t into = 0;   // experience gained on the way to the next reward
        uint32_t needed = 0; // experience that reward takes
        bool at_max_level = false;
        uint32_t next_level = 0;
    };

    uint32_t Threshold(const uint32_t level)
    {
        return std::min(SKILL_POINT_CAP, 1400u + 600u * level);
    }

    // Levelling costs 1400 + 600 * level experience, and from level 20 on the same steps keep paying out
    // a skill point each, until the step is capped at 15,000 experience.
    Progress CalculateProgress(const uint32_t experience)
    {
        Progress progress;
        uint32_t start = 0;
        uint32_t step_level = 1;
        while (step_level < MAX_LEVEL) {
            const auto threshold = Threshold(step_level);
            if (experience < start + threshold) {
                break;
            }
            start += threshold;
            step_level++;
        }
        if (step_level < MAX_LEVEL) {
            progress.next_level = step_level + 1;
        }
        else {
            progress.at_max_level = true;
            while (experience >= start + Threshold(step_level)) {
                start += Threshold(step_level);
                step_level++;
            }
        }
        progress.needed = Threshold(step_level);
        progress.into = experience - start;
        progress.fraction = std::clamp(static_cast<float>(progress.into) / static_cast<float>(progress.needed), 0.f, 1.f);
        return progress;
    }

    uint32_t CountUnlockedSkills(const GW::WorldContext* world)
    {
        uint32_t count = 0;
        for (const auto bits : world->unlocked_character_skills) {
            count += static_cast<uint32_t>(std::popcount(bits));
        }
        return count;
    }

    // A gold diamond holding a number. With the Guild Wars 2 art installed (assets/gw2/experience.png) that is the diamond.
    void DrawBadge(ImDrawList* draw_list, const ImVec2& centre, const float radius, const uint32_t value)
    {
        if (const auto art = Textures::FromAsset("gw2/experience.png"); art && *art) {
            char label[16];
            snprintf(label, sizeof(label), "%u", value);
            const auto extent = ImGui::CalcTextSize(label);
            const auto height = radius * 2.f * 1.35f;
            const auto width = height * 47.f / 55.f;
            draw_list->AddImage(*art, {centre.x - width / 2.f, centre.y - height / 2.f}, {centre.x + width / 2.f, centre.y + height / 2.f});
            const ImVec2 position{centre.x - extent.x / 2.f, centre.y - extent.y / 2.f};
            for (const auto offset : {ImVec2{-1.f, 0.f}, ImVec2{1.f, 0.f}, ImVec2{0.f, -1.f}, ImVec2{0.f, 1.f}}) {
                draw_list->AddText({position.x + offset.x, position.y + offset.y}, IM_COL32(70, 40, 0, 255), label);
            }
            draw_list->AddText(position, IM_COL32(255, 244, 200, 255), label);
            return;
        }
        const auto half = radius * 1.28f;
        const auto diamond = [&](const float scale, const ImU32 color) {
            const auto r = half * scale;
            draw_list->AddQuadFilled({centre.x, centre.y - r}, {centre.x + r * 0.86f, centre.y}, {centre.x, centre.y + r}, {centre.x - r * 0.86f, centre.y}, color);
        };
        diamond(1.08f, IM_COL32(0, 0, 0, 120));
        diamond(1.f, GwUi::kGoldDim);
        diamond(0.86f, IM_COL32(236, 190, 70, 255));
        diamond(0.66f, IM_COL32(255, 222, 120, 255));
        char text[16];
        snprintf(text, sizeof(text), "%u", value);
        const auto extent = ImGui::CalcTextSize(text);
        const ImVec2 pos{centre.x - extent.x / 2.f, centre.y - extent.y / 2.f};
        for (const auto offset : {ImVec2{-1.f, 0.f}, ImVec2{1.f, 0.f}, ImVec2{0.f, -1.f}, ImVec2{0.f, 1.f}}) {
            draw_list->AddText({pos.x + offset.x, pos.y + offset.y}, IM_COL32(70, 40, 0, 255), text);
        }
        draw_list->AddText(pos, IM_COL32(255, 248, 215, 255), text);
    }

    // The little skill point chevron (the Guild Wars 2 icon when assets/gw2/skill_point.png is installed)
    void DrawChevron(ImDrawList* draw_list, const ImVec2& min, const float size)
    {
        if (const auto art = Textures::FromAsset("gw2/skill_point.png"); art && *art) {
            draw_list->AddImage(*art, min, {min.x + size, min.y + size});
            return;
        }
        const ImVec2 top{min.x + size / 2.f, min.y};
        const ImVec2 left{min.x, min.y + size * 0.55f};
        const ImVec2 right{min.x + size, min.y + size * 0.55f};
        const ImVec2 notch{min.x + size / 2.f, min.y + size * 0.3f};
        draw_list->AddQuadFilled(top, right, {min.x + size, min.y + size}, notch, IM_COL32(38, 190, 205, 255));
        draw_list->AddQuadFilled(top, notch, {min.x, min.y + size}, left, IM_COL32(24, 140, 158, 255));
        draw_list->AddPolyline(std::array{left, top, right, ImVec2{min.x + size, min.y + size}, notch, ImVec2{min.x, min.y + size}}.data(), 6, IM_COL32(8, 30, 36, 220), ImDrawFlags_Closed, 1.2f);
    }

    void DrawBar(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max, const float fraction)
    {
        constexpr auto rounding = 2.f;
        draw_list->AddRectFilled(min, max, options.track_color.value, rounding);
        const auto fill_right = min.x + (max.x - min.x) * fraction;
        if (fill_right > min.x + 1.f) {
            const auto top = static_cast<ImU32>(options.fill_top.value) | IM_COL32_A_MASK;
            const auto bottom = static_cast<ImU32>(options.fill_bottom.value) | IM_COL32_A_MASK;
            draw_list->AddRectFilledMultiColor({min.x + 1.f, min.y + 1.f}, {fill_right, max.y - 1.f}, top, top, bottom, bottom);
            draw_list->AddRectFilled({min.x + 1.f, min.y + 1.f}, {fill_right, min.y + 2.f}, IM_COL32(255, 245, 210, 70));
            const auto glow = std::min(14.f, fill_right - min.x);
            draw_list->AddRectFilledMultiColor({fill_right - glow, min.y + 1.f}, {fill_right, max.y - 1.f}, IM_COL32(255, 230, 150, 0), IM_COL32(255, 230, 150, 70), IM_COL32(255, 230, 150, 70), IM_COL32(255, 230, 150, 0));
        }
        if (options.show_ticks) {
            for (int i = 1; i < 4; i++) {
                const auto x = std::round(min.x + (max.x - min.x) * static_cast<float>(i) / 4.f);
                draw_list->AddLine({x, min.y + 1.f}, {x, max.y - 1.f}, IM_COL32(0, 0, 0, 90));
            }
        }
        draw_list->AddRect(min, max, options.frame_color.value, rounding);
        draw_list->AddRect({min.x - 1.f, min.y - 1.f}, {max.x + 1.f, max.y + 1.f}, IM_COL32(0, 0, 0, 150), rounding);
    }
} // namespace

void ExperienceBar::Init()
{
    Settings::Register("Experience Bar", &options);
    CompanionWindow::RegisterPage("Experience Bar", ICON_FA_STAR, "A Guild Wars 2 style experience bar along the bottom of the screen", [this] { DrawPage(); }, 15.f);
}

void ExperienceBar::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto world = GW::GetWorldContext();
    if (!world) {
        return;
    }

    const auto scale = GwUi::Scale();
    const auto bar_height = options.bar_height * scale;
    const auto badge_radius = std::max(13.f * scale, bar_height * 0.5f + 6.f);
    const auto label_height = options.show_label ? ImGui::GetTextLineHeight() + 3.f * scale : 0.f;
    const auto total_width = options.width * scale;
    const auto total_height = std::max(label_height + bar_height + 2.f, badge_radius * 2.f + 2.f);
    const auto bar_left_inset = badge_radius * 2.f + 6.f * scale;

    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({(display.x - total_width) / 2.f, display.y - total_height - 6.f}, reset_position ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
    reset_position = false;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    if (ImGui::Begin(Name(), nullptr, WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav))) {
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy({total_width, total_height});
        const bool hovered = ImGui::IsItemHovered();
        const auto draw_list = ImGui::GetWindowDrawList();

        const auto progress = CalculateProgress(world->experience);
        const ImVec2 bar_min{origin.x + bar_left_inset, origin.y + total_height - bar_height - 1.f};
        const ImVec2 bar_max{origin.x + total_width, origin.y + total_height - 1.f};
        DrawBar(draw_list, bar_min, bar_max, progress.fraction);

        if (options.show_percent && bar_max.y - bar_min.y >= ImGui::GetTextLineHeight() - 2.f) {
            char percent[16];
            snprintf(percent, sizeof(percent), "%.0f%%", progress.fraction * 100.f);
            const auto extent = ImGui::CalcTextSize(percent);
            draw_list->AddText({(bar_min.x + bar_max.x - extent.x) / 2.f + 1.f, bar_min.y + (bar_max.y - bar_min.y - extent.y) / 2.f + 1.f}, IM_COL32(0, 0, 0, 220), percent);
            draw_list->AddText({(bar_min.x + bar_max.x - extent.x) / 2.f, bar_min.y + (bar_max.y - bar_min.y - extent.y) / 2.f}, IM_COL32_WHITE, percent);
        }

        const auto badge_value = options.badge_value == 1 ? world->current_skill_points : options.badge_value == 2 ? CountUnlockedSkills(world) : world->total_earned_skill_points;
        DrawBadge(draw_list, {origin.x + badge_radius + 1.f, origin.y + total_height - badge_radius - 1.f}, badge_radius, badge_value);

        if (options.show_label) {
            char label[48];
            if (progress.at_max_level) {
                snprintf(label, sizeof(label), "+1 Skill Point");
            }
            else {
                snprintf(label, sizeof(label), "Level %u", progress.next_level);
            }
            const auto extent = ImGui::CalcTextSize(label);
            const auto icon_size = extent.y + 2.f;
            const auto text_y = bar_min.y - extent.y - 3.f * scale;
            const auto text_x = bar_max.x - extent.x;
            if (progress.at_max_level) {
                DrawChevron(draw_list, {text_x - icon_size - 5.f * scale, text_y - 1.f}, icon_size);
            }
            draw_list->AddText({text_x + 1.f, text_y + 1.f}, IM_COL32(0, 0, 0, 220), label);
            draw_list->AddText({text_x, text_y}, GwUi::kCream, label);
        }

        if (hovered) {
            const auto unlocked = CountUnlockedSkills(world);
            ImGui::BeginTooltip();
            if (progress.at_max_level) {
                ImGui::Text("%u / %u experience towards your next skill point", progress.into, progress.needed);
            }
            else {
                ImGui::Text("Level %u: %u / %u experience to level %u", world->level, progress.into, progress.needed, progress.next_level);
            }
            ImGui::TextDisabled("%.1f%%", progress.fraction * 100.f);
            ImGui::Separator();
            ImGui::Text("Skill points available: %u", world->current_skill_points);
            ImGui::Text("Skill points earned in total: %u", world->total_earned_skill_points);
            ImGui::Text("Skills unlocked on this character: %u", unlocked);
            ImGui::EndTooltip();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

void ExperienceBar::DrawPage()
{
    using namespace GwUi;

    BeginCard("Experience bar", ICON_FA_STAR);
    Toggle("Show experience bar", &options.visible);
    Toggle("Lock position", &options.lock_move, "Drag the bar to move it. It starts centered along the bottom of the screen.");
    SliderFloat("Width", &options.width, 200.f, 2400.f, "%.0f px");
    SliderFloat("Bar height", &options.bar_height, 4.f, 30.f, "%.0f px");
    if (Button(ICON_FA_UNDO "  Move back to the bottom of the screen")) {
        reset_position = true;
    }
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Choice("Number in the badge", &options.badge_value, badge_names, 3, "Skill points earned in total, skill points you still have to spend, or how many skills this character has unlocked.");
    Toggle("Label on the right", &options.show_label, "What the bar earns you: the next level, and from level 20 a skill point.");
    Toggle("Percentage inside the bar", &options.show_percent);
    Toggle("Quarter marks", &options.show_ticks);
    Note("Hover the bar for exact experience, skill points and unlocked skills.");
    EndCard();

    BeginCard("Colors", ICON_FA_PALETTE);
    ColorRow("Bar, top", &options.fill_top.value);
    ColorRow("Bar, bottom", &options.fill_bottom.value);
    ColorRow("Empty part", &options.track_color.value);
    ColorRow("Frame", &options.frame_color.value);
    EndCard();
}
