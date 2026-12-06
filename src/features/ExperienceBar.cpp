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

    // Text with a one-pixel shadow so it reads over any scenery
    void ShadowedText(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& position, const ImU32 color, const char* text)
    {
        draw_list->AddText(font, size, {position.x + 1.f, position.y + 1.f}, IM_COL32(0, 0, 0, 230), text);
        draw_list->AddText(font, size, position, color, text);
    }

    // The gold diamond (the Guild Wars 2 art when assets/gw2/experience.png is installed)
    void DrawDiamond(ImDrawList* draw_list, const ImVec2& min, const float height)
    {
        if (const auto art = Textures::FromAsset("gw2/experience.png"); art && *art) {
            draw_list->AddImage(*art, min, {min.x + height * 47.f / 55.f, min.y + height});
            return;
        }
        const ImVec2 centre{min.x + height * 0.4f, min.y + height / 2.f};
        const auto half = height * 0.5f;
        const auto diamond = [&](const float scale, const ImU32 color) {
            const auto r = half * scale;
            draw_list->AddQuadFilled({centre.x, centre.y - r}, {centre.x + r * 0.78f, centre.y}, {centre.x, centre.y + r}, {centre.x - r * 0.78f, centre.y}, color);
        };
        diamond(1.f, IM_COL32(120, 84, 10, 255));
        diamond(0.84f, IM_COL32(226, 178, 52, 255));
        diamond(0.58f, IM_COL32(255, 226, 130, 255));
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

    // The bar itself, as in Guild Wars 2: a dark edge, a gold fill with a brighter top and bottom line, ten parts divided
    // by thin black lines, and a bright cap where the fill ends.
    void DrawBar(ImDrawList* draw_list, const float left, const float right, const float top, const float bottom, const float scale, const float fraction)
    {
        const auto edge_top = std::max(1.f, std::round(1.f * scale));
        const auto edge_bottom = std::max(1.f, std::round(2.f * scale));
        const ImVec2 inner_min{left, top + edge_top};
        const ImVec2 inner_max{right, bottom - edge_bottom};
        draw_list->AddRectFilled({left, top}, {right, bottom}, IM_COL32(0, 0, 0, 235));
        draw_list->AddRectFilled(inner_min, inner_max, options.track_color.value);

        const auto fill_right = inner_min.x + (inner_max.x - inner_min.x) * fraction;
        if (fill_right > inner_min.x) {
            const ImU32 gold = options.fill_color.value | IM_COL32_A_MASK;
            const auto lighter = [](const ImU32 color, const float amount) {
                const auto mix = [amount](const uint32_t channel) { return static_cast<uint32_t>(std::min(255.f, static_cast<float>(channel) + (255.f - static_cast<float>(channel)) * amount)); };
                return IM_COL32(mix(color & 0xFF), mix((color >> 8) & 0xFF), mix((color >> 16) & 0xFF), 255);
            };
            const auto line = std::max(1.f, std::round(scale));
            draw_list->AddRectFilled(inner_min, {fill_right, inner_max.y}, gold);
            draw_list->AddRectFilled(inner_min, {fill_right, inner_min.y + line}, lighter(gold, 0.28f));
            draw_list->AddRectFilled({inner_min.x, inner_max.y - line}, {fill_right, inner_max.y}, lighter(gold, 0.12f));
            // the cap: the gold brightens to white right at the end of what you have earned
            const auto cap = std::min(12.f * scale, inner_max.x - fill_right);
            if (cap > 1.f) {
                const ImU32 white = IM_COL32(255, 249, 232, 255);
                draw_list->AddRectFilledMultiColor({fill_right, inner_min.y}, {fill_right + cap, inner_max.y}, gold, white, white, gold);
            }
        }
        if (options.show_ticks) {
            const auto width = std::max(1.f, std::round(2.f * scale));
            for (int i = 1; i < 10; i++) {
                const auto x = std::round(left + (right - left) * static_cast<float>(i) / 10.f - width / 2.f);
                draw_list->AddRectFilled({x, top}, {x + width, bottom}, IM_COL32(0, 0, 0, 240));
            }
        }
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
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto world = GW::GetWorldContext();
    if (!world) {
        return;
    }

    const auto display = ImGui::GetIO().DisplaySize;
    const auto scale = display.y / 1080.f * options.size;
    const auto draw_list = ImGui::GetBackgroundDrawList();
    const auto font = ImGui::GetFont();
    const auto text_size = 16.f * scale;
    const auto progress = CalculateProgress(world->experience);

    // what goes in the tabs
    const auto badge_value = options.badge_value == 1 ? world->current_skill_points : options.badge_value == 2 ? CountUnlockedSkills(world) : world->total_earned_skill_points;
    char left_text[16];
    snprintf(left_text, sizeof(left_text), "%u", badge_value);
    char right_text[48];
    if (progress.at_max_level) {
        snprintf(right_text, sizeof(right_text), "+1 Skill Point");
    }
    else {
        snprintf(right_text, sizeof(right_text), "Level %u", progress.next_level);
    }
    const auto left_extent = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, left_text);
    const auto right_extent = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, right_text);
    const auto icon = 20.f * scale;
    const auto padding = 14.f * scale;

    const auto band = 13.f * scale;
    const auto tab_height = 25.f * scale;
    const auto left_tab = std::max(88.f * scale, left_extent.x + icon + padding * 2.f + 4.f * scale);
    const auto right_tab = options.show_label ? std::max(92.f * scale, right_extent.x + (progress.at_max_level ? icon + 6.f * scale : 0.f) + padding * 2.f) : 0.f;
    const auto bottom = display.y;
    const auto top = bottom - band;

    const auto black = IM_COL32(0, 0, 0, 240);
    const auto corner = 8.f * scale;
    draw_list->AddRectFilled({0.f, bottom - tab_height}, {left_tab, bottom}, black, corner, ImDrawFlags_RoundCornersTopRight);
    if (options.show_label) {
        draw_list->AddRectFilled({display.x - right_tab, bottom - tab_height}, {display.x, bottom}, black, corner, ImDrawFlags_RoundCornersTopLeft);
    }
    DrawBar(draw_list, left_tab, display.x - right_tab, top, bottom, scale, progress.fraction);

    // left: the skill points
    const auto centre_y = bottom - band * 0.5f - 1.f * scale;
    {
        const auto content = left_extent.x + 5.f * scale + icon * 47.f / 55.f;
        const auto x = (left_tab - content) / 2.f;
        ShadowedText(draw_list, font, text_size, {x, centre_y - left_extent.y / 2.f}, IM_COL32(214, 210, 198, 255), left_text);
        DrawDiamond(draw_list, {x + left_extent.x + 5.f * scale, centre_y - icon / 2.f}, icon);
    }
    // right: what the bar earns
    if (options.show_label) {
        const auto content = right_extent.x + (progress.at_max_level ? icon + 6.f * scale : 0.f);
        const auto x = display.x - right_tab + (right_tab - content) / 2.f;
        ShadowedText(draw_list, font, text_size, {x, centre_y - right_extent.y / 2.f}, GwUi::kCream, right_text);
        if (progress.at_max_level) {
            DrawChevron(draw_list, {x + right_extent.x + 6.f * scale, centre_y - icon / 2.f}, icon);
        }
    }

    // hover for the figures
    const auto mouse = ImGui::GetMousePos();
    const bool hovered = !ImGui::GetIO().WantCaptureMouse && mouse.x >= 0.f && mouse.x <= display.x && mouse.y >= top - 2.f && mouse.y <= bottom;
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

void ExperienceBar::DrawPage()
{
    using namespace GwUi;

    BeginCard("Experience bar", ICON_FA_STAR);
    Toggle("Show experience bar", &options.visible);
    SliderFloat("Size", &options.size, 0.5f, 2.f, "%.2f", "1 is the size the bar has in Guild Wars 2 on a 1080p screen; it grows with the height of your screen.");
    Note("The bar runs along the whole bottom edge of the screen, as it does in Guild Wars 2.");
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Choice("Number on the left", &options.badge_value, badge_names, 3, "Skill points earned in total, skill points you still have to spend, or how many skills this character has unlocked.");
    Toggle("Tab on the right", &options.show_label, "What the bar earns you: the next level, and from level 20 a skill point.");
    Toggle("Ten parts", &options.show_ticks, "Thin dividers that cut the bar into ten parts.");
    Note("Hover the bar for exact experience, skill points and unlocked skills.");
    EndCard();

    BeginCard("Colors", ICON_FA_PALETTE);
    ColorRow("Bar", &options.fill_color.value);
    ColorRow("Empty part", &options.track_color.value);
    EndCard();
}
