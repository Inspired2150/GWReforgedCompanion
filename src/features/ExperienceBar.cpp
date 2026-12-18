#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../core/GwTooltip.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Experience.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "../ui/HudLayout.h"
#include "ExperienceBar.h"

namespace {
    ExperienceBar::Options options;

    constexpr const char* badge_names[] = {"Skill points earned in total", "Skill points available", "Skills unlocked"};

    uint32_t CountUnlockedSkills(const GW::WorldContext* world)
    {
        uint32_t count = 0;
        for (const auto bits : world->unlocked_character_skills) {
            count += static_cast<uint32_t>(std::popcount(bits));
        }
        return count;
    }

    // The game's own experience bar (the game calls it "LevelProgress"). Hidden on screen only, as the game's other bars
    // are: your interface settings are not touched, and it comes back when ours is switched off or unloaded.
    bool game_bar_hidden = false;

    void SetGameBarHidden(const bool hidden)
    {
        const auto frame = GW::UI::GetFrameByLabel(L"LevelProgress");
        if (!frame || !frame->IsCreated()) {
            return;
        }
        if (hidden && frame->IsVisible()) {
            GW::UI::SetFrameVisible(frame, false);
            game_bar_hidden = true;
        }
        else if (!hidden && game_bar_hidden) {
            GW::UI::SetFrameVisible(frame, true);
            game_bar_hidden = false;
        }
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


    // The corner, arrow strip and dragon share an 80px shoulder. Anchor them
    // at the track seam so the jaw can overhang the fill on either side.
    void DrawTab(ImDrawList* draw_list, float seam, float bottom, bool right, float scale)
    {
        const auto layer = [&](const char* path, float x, float y, float width, float height, float u, float v) {
            const auto art = Textures::FromAsset(path);
            if (!art || !*art) return;
            const float left = seam + std::round((right ? 90.f - x - width : x - 90.f) * scale);
            // Inset the solid edges by half a texel to avoid sampling the transparent atlas padding.
            const float inset = width < 128.f ? .5f : 0.f;
            const float u0 = (u + inset) / 128.f, u1 = (u + width - inset) / 128.f;
            draw_list->AddImage(*art, {left, bottom - std::round(y * scale)},
                                {left + std::round(width * scale), bottom - std::round((y - height) * scale)},
                                {right ? u1 : u0, (v + inset) / 32.f}, {right ? u0 : u1, (v + height - .5f) / 32.f});
        };
        // Extend the solid back to the screen edge for unusually long counters.
        const float edge = right ? ImGui::GetIO().DisplaySize.x : 0.f;
        const float shoulder = seam + std::round((right ? 10.f : -10.f) * scale);
        if (right ? edge > shoulder : edge < shoulder) {
            draw_list->AddRectFilled({std::min(edge, shoulder), bottom - std::round(31.f * scale)}, {std::max(edge, shoulder), bottom}, IM_COL32_BLACK);
        }
        layer("gw2/xp_corner.png", 0, 24, 90, 24, 0, 8);
        layer("gw2/xp_arrow.png", 0, 31, 80, 8, 24, 12);
        layer("gw2/xp_dragon.png", 0, 36, 128, 31, 0, 0);
    }

    // The bar itself, as in Guild Wars 2: a dark edge, a yellow-gold fill with a brighter top and bottom line, as one bar, and a
    // thin bright cap where the fill ends.
    void DrawBar(ImDrawList* draw_list, const float left, const float right, const float top, const float bottom, const float scale, const float fraction)
    {
        const auto edge_top = std::max(1.f, std::round(1.f * scale));
        const auto edge_bottom = std::max(1.f, std::round(2.f * scale));
        const ImVec2 inner_min{left, top + edge_top};
        const ImVec2 inner_max{right, bottom - edge_bottom};
        draw_list->AddRectFilled({left, top}, {right, inner_min.y}, IM_COL32_BLACK);
        draw_list->AddRectFilled({left, inner_max.y}, {right, bottom}, IM_COL32_BLACK);
        draw_list->AddRectFilled(inner_min, inner_max, options.track_color.value);
        if (const auto facets = Textures::FromAsset("gw2/xp_facets.png"); facets && *facets) {
            const float tile = std::round(256.f * scale);
            for (float x = left; x < right; x += tile) {
                const auto end = std::min(x + tile, right);
                draw_list->AddImage(*facets, {x, inner_min.y}, {end, inner_max.y}, {0, .125f}, {(end - x) / tile, .8125f},
                                    IM_COL32(255, 255, 255, 32));
            }
        }

        const auto fill_right = inner_min.x + (inner_max.x - inner_min.x) * fraction;
        if (fill_right > inner_min.x) {
            const ImU32 gold = options.fill_color.value | IM_COL32_A_MASK;
            const auto lighter = [](const ImU32 color, const float amount) {
                const auto mix = [amount](const uint32_t channel) { return static_cast<uint32_t>(std::min(255.f, static_cast<float>(channel) + (255.f - static_cast<float>(channel)) * amount)); };
                return IM_COL32(mix(color & 0xFF), mix((color >> 8) & 0xFF), mix((color >> 16) & 0xFF), 255);
            };
            const auto line = std::max(1.f, std::round(scale));
            if (const auto art = Textures::FromAsset("gw2/xp_fill.png"); art && *art) {
                // the bar's own gold texture, repeated along the bar at the height of the bar
                // (one tile at a time: the texture is not set to repeat)
                const auto tile = (inner_max.y - inner_min.y) * 276.f / 11.f;
                for (auto x = inner_min.x; x < fill_right; x += tile) {
                    const auto end = std::min(x + tile, fill_right);
                    draw_list->AddImage(*art, {x, inner_min.y}, {end, inner_max.y}, {0.f, 0.f}, {(end - x) / tile, 1.f}, gold);
                }
            }
            else {
                const ImU32 plain = IM_COL32(208, 150, 0, 255);
                draw_list->AddRectFilled(inner_min, {fill_right, inner_max.y}, plain);
                draw_list->AddRectFilled(inner_min, {fill_right, inner_min.y + line}, lighter(plain, 0.28f));
                draw_list->AddRectFilled({inner_min.x, inner_max.y - line}, {fill_right, inner_max.y}, lighter(plain, 0.12f));
            }
            // the cap: the gold brightens to white right at the end of what you have earned
            const auto cap = std::min(std::max(3.f, std::round(5.f * scale)), inner_max.x - fill_right);
            if (cap > 1.f) {
                const ImU32 white = IM_COL32(253, 252, 222, 255);
                const ImU32 cap_start = IM_COL32(250, 212, 30, 255);
                draw_list->AddRectFilledMultiColor({fill_right, inner_min.y}, {fill_right + cap, inner_max.y}, cap_start, white, white, cap_start);
            }
        }
    }
} // namespace

void ExperienceBar::Init()
{
    Settings::Register("Experience Bar", &options);
    // the tints the bar was saved with (the old default, and an orange) turn the gold orange: the texture is the yellow of Guild Wars 2's bar as it is
    {
        const auto rgb = options.fill_color.value | IM_COL32_A_MASK;
        if (rgb == IM_COL32(232, 207, 40, 255) || rgb == IM_COL32(208, 150, 0, 255)) {
            options.fill_color.value = IM_COL32(255, 255, 255, 255);
        }
    }
    CompanionWindow::RegisterPage("Experience Bar", ICON_FA_STAR, "A Guild Wars 2 style experience bar along the bottom of the screen", [this] { DrawPage(); }, 15.f);
}

// every frame: the game shows its bar again on its own
void ExperienceBar::Update(float)
{
    if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading) {
        SetGameBarHidden(options.visible && options.hide_game_bar);
    }
}

void ExperienceBar::Shutdown()
{
    SetGameBarHidden(false);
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
    const auto scale = HudLayout::Scale(display.y) * options.size;
    const auto draw_list = ImGui::GetBackgroundDrawList();
    const auto font = ImGui::GetFont();
    const auto text_size = TextSizes::xp * scale;
    const auto progress = Experience::Of(world->experience);

    // what goes in the tabs
    const auto badge_value = options.badge_value == 1 ? world->current_skill_points : options.badge_value == 2 ? CountUnlockedSkills(world) : world->total_earned_skill_points;
    char left_text[16];
    snprintf(left_text, sizeof(left_text), "%u", badge_value);
    const auto left_extent = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, left_text);
    const auto diamond_height = 17.f * scale;
    const auto diamond_width = diamond_height * 47.f / 55.f;
    const auto gap = 2.f * scale;
    const auto chevron = 18.f * scale;

    const auto band = std::round(13.f * scale);
    const auto left_tab = std::round(std::max(90.f * scale, diamond_width + gap + left_extent.x + 24.f * scale));
    const auto right_tab = options.show_label ? std::round(87.f * scale) : 0.f;
    const auto bottom = display.y;
    const auto top = bottom - band;

    DrawBar(draw_list, left_tab, display.x - right_tab, top, bottom, scale, progress.fraction);
    DrawTab(draw_list, left_tab, bottom, false, scale);
    if (options.show_label) {
        DrawTab(draw_list, display.x - right_tab, bottom, true, scale);
    }

    // left: the diamond, then the skill points
    const auto centre_y = bottom - 9.5f * scale;
    {
        const auto content = diamond_width + gap + left_extent.x;
        const auto x = (left_tab - content) / 2.f;
        DrawDiamond(draw_list, {x, centre_y - diamond_height / 2.f}, diamond_height);
        ShadowedText(draw_list, font, text_size, {x + diamond_width + gap, centre_y - left_extent.y / 2.f}, IM_COL32(255, 219, 35, 255), left_text);
    }
    // right: the skill point icon, in the middle of the tab
    if (options.show_label) {
        DrawChevron(draw_list, {display.x - right_tab + (right_tab - chevron) / 2.f, centre_y - chevron / 2.f}, chevron);
    }

    // hover for the figures
    const auto mouse = ImGui::GetMousePos();
    const bool corner = mouse.x < left_tab || mouse.x > display.x - right_tab;
    const bool hovered = !ImGui::GetIO().WantCaptureMouse && mouse.x >= 0.f && mouse.x <= display.x &&
                         mouse.y >= (corner ? bottom - 31.f * scale : top - 2.f) && mouse.y <= bottom;
    if (hovered) {
        const auto unlocked = CountUnlockedSkills(world);
        GwTooltip::Begin();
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
        GwTooltip::End();
    }
}

void ExperienceBar::DrawPage()
{
    using namespace GwUi;

    BeginCard("Experience bar", ICON_FA_STAR);
    Toggle("Show experience bar", &options.visible);
    SliderFloat("Size", &options.size, 0.5f, 2.f, "%.2f", "At 1, the track is 13 pixels tall at 1080p and above.");
    Toggle("Hide the game's own experience bar", &options.hide_game_bar, "Takes the original off the screen while this one is switched on.");
    Note("The bar runs along the whole bottom edge of the screen, as it does in Guild Wars 2.");
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Choice("Number on the left", &options.badge_value, badge_names, 3, "Skill points earned in total, skill points you still have to spend, or how many skills this character has unlocked.");
    Toggle("Skill point tab on the right", &options.show_label, "A tab with the skill point icon at the right end of the bar.");
    Note("Hover the bar for exact experience, skill points and unlocked skills.");
    EndCard();

    BeginCard("Colors", ICON_FA_PALETTE);
    ColorRow("Bar tint", &options.fill_color.value);
    ColorRow("Empty part", &options.track_color.value);
    EndCard();
}
