#include "../core/Common.h"

#include "../core/Fonts.h"
#include "../core/GwTooltip.h"
#include "../core/Host.h"
#include "../core/ItemSearch.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "CompanionWindow.h"
#include "../core/TooltipFade.h"
#include "GwUi.h"

#include <shellapi.h>

namespace {
    std::atomic<bool> reveal_wanted = false; // asked for from outside the game's threads

    struct Page {
        std::string name;
        const char* icon = nullptr;
        std::string subtitle;
        std::function<void()> draw;
        float weighting = 100.f;
    };

    std::vector<Page>& Pages()
    {
        static std::vector<Page> pages;
        return pages;
    }

    CompanionWindow::Options settings;
    int selected_page = 0;
    constexpr float SIDEBAR_WIDTH = 214.f;
    constexpr float NAV_ITEM_HEIGHT = 30.f; // the list of pages grows with the features, so its rows are kept close
    constexpr float NAV_TOP = 130.f;        // under the brand and the search box

    // ---- the search over every page's settings ----
    char search[64] = "";
    std::vector<GwUi::Setting> found; // every setting there is, noted when the words change
    std::string found_for;

    // Draws every page where it cannot be seen or touched, for its rows to say what they are
    void ReadSettings()
    {
        found.clear();
        ImGui::SetNextWindowPos({-20000.f, -20000.f});
        ImGui::SetNextWindowSize({760.f, 4000.f});
        if (ImGui::Begin("##settings_index", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                                      ImGuiWindowFlags_NoNav)) {
            GwUi::Index = &found;
            for (const auto& page : Pages()) {
                // the page itself is found by its name
                found.push_back({page.name, "", "", page.subtitle});
                GwUi::IndexPage = page.name;
                GwUi::CardTitle.clear();
                ImGui::PushID(page.name.c_str());
                page.draw();
                ImGui::PopID();
            }
            GwUi::Index = nullptr;
        }
        ImGui::End();
    }

    // Those the words are in: by name first, then those only their help speaks of
    std::vector<const GwUi::Setting*> Matching()
    {
        const auto wanted = ItemSearch::Parse(search);
        std::vector<const GwUi::Setting*> named;
        std::vector<const GwUi::Setting*> described;
        for (const auto& setting : found) {
            ItemSearch::Text text;
            text.words = ItemSearch::Lower(setting.page + '\n' + setting.card + '\n' + setting.label);
            if (ItemSearch::Matches(wanted, text)) {
                named.push_back(&setting);
                continue;
            }
            text.words += '\n' + ItemSearch::Lower(setting.help);
            if (ItemSearch::Matches(wanted, text)) {
                described.push_back(&setting);
            }
        }
        named.insert(named.end(), described.begin(), described.end());
        if (named.size() > 60) {
            named.resize(60);
        }
        return named;
    }

    // Goes to a setting's page and shows where it is on it
    void GoTo(const GwUi::Setting& setting)
    {
        const auto& pages = Pages();
        for (size_t i = 0; i < pages.size(); i++) {
            if (pages[i].name == setting.page) {
                selected_page = static_cast<int>(i);
            }
        }
        GwUi::Sought = setting;
        GwUi::SoughtUntil = ImGui::GetTime() + 4.0;
        GwUi::SoughtScroll = !setting.label.empty();
        search[0] = '\0';
    }

    // a button's words without the picture before them
    const char* Words(const std::string& label)
    {
        const char* at = label.c_str();
        while (*at && (static_cast<unsigned char>(*at) >= 0x80 || *at == ' ')) {
            at++;
        }
        return at;
    }

    void DrawResults()
    {
        const auto matches = Matching();
        GwUi::PageHeader(ICON_FA_SEARCH, "Search", matches.empty() ? "No setting matches. Try fewer or other words." : "Click a setting to go to it.");
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto line = ImGui::GetTextLineHeight();
        const GwUi::Setting* chosen = nullptr;
        int number = 0;
        for (const auto* setting : matches) {
            const auto start = ImGui::GetCursorScreenPos();
            const ImVec2 size{ImGui::GetContentRegionAvail().x, line * 2.f + 10.f};
            ImGui::PushID(number++);
            if (ImGui::InvisibleButton("##result", size)) {
                chosen = setting;
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hovered) {
                draw_list->AddRectFilled(start, {start.x + size.x, start.y + size.y}, IM_COL32(255, 235, 190, 18), 4.f);
            }
            const bool page_itself = setting->label.empty();
            draw_list->AddText({start.x + 8.f, start.y + 4.f}, hovered ? GwUi::kGold : GwUi::kCream, page_itself ? setting->page.c_str() : Words(setting->label));
            const auto where = page_itself ? setting->help : setting->card.empty() ? setting->page : setting->page + "  >  " + setting->card;
            draw_list->AddText({start.x + 8.f, start.y + 6.f + line}, GwUi::kMuted, where.c_str());
        }
        if (chosen) {
            GoTo(*chosen);
        }
    }

    void DrawBrand(ImDrawList* draw_list, const ImVec2& origin)
    {
        const ImVec2 title_pos{origin.x + 22.f, origin.y + 20.f};
        GwUi::Diamond(draw_list, {title_pos.x + 4.f, title_pos.y + 11.f}, 5.f, GwUi::kGold);
        ImGui::PushFont(Fonts::Main(), Fonts::Px(Fonts::Size::header1));
        draw_list->AddText({title_pos.x + 18.f, title_pos.y}, GwUi::kGold, "GW Companion");
        const auto line = ImGui::GetTextLineHeight();
        ImGui::PopFont();
        draw_list->AddText({title_pos.x + 18.f, title_pos.y + line + 2.f}, GwUi::kMuted, "Extras for Guild Wars");
        GwUi::Ornament(draw_list, {origin.x + 16.f, origin.y + 78.f}, SIDEBAR_WIDTH - 32.f);
    }

    void DrawNavigation(ImDrawList* draw_list, const ImVec2& origin)
    {
        auto& pages = Pages();
        auto y = origin.y + NAV_TOP;
        // closer together when the window is too short for them all
        const auto step = std::min(NAV_ITEM_HEIGHT + 2.f, (ImGui::GetWindowSize().y - NAV_TOP - 8.f) / static_cast<float>(std::max<size_t>(1, pages.size())));
        const auto height = step - 2.f;
        for (int i = 0; i < static_cast<int>(pages.size()); i++) {
            const auto& page = pages[static_cast<size_t>(i)];
            const ImVec2 min{origin.x + 10.f, y};
            const ImVec2 max{origin.x + SIDEBAR_WIDTH - 10.f, y + height};
            ImGui::SetCursorScreenPos(min);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##nav", {max.x - min.x, height})) {
                selected_page = i;
                search[0] = '\0';
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool selected = selected_page == i;
            if (selected) {
                draw_list->AddRectFilledMultiColor(min, max, IM_COL32(88, 59, 40, 230), IM_COL32(58, 42, 33, 130), IM_COL32(38, 29, 24, 95), IM_COL32(63, 43, 32, 235));
                draw_list->AddLine({min.x, max.y}, {max.x, max.y}, IM_COL32(159, 122, 87, 100));
            }
            else if (hovered) {
                draw_list->AddRectFilled(min, max, IM_COL32(255, 235, 190, 14));
            }
            const auto text_height = ImGui::GetTextLineHeight();
            const auto text_y = min.y + (height - text_height) / 2.f;
            if (page.icon) {
                draw_list->AddText({min.x + 14.f, text_y}, selected ? GwUi::kGold : GwUi::kMuted, page.icon);
            }
            draw_list->AddText({min.x + 42.f, text_y}, selected ? GwUi::kCream : (hovered ? GwUi::kGold : GwUi::kMuted), page.name.c_str());
            y += step;
        }
    }

    // How every tooltip of GW Companion looks and behaves; the game's own are the game's
    void DrawTooltipsPage()
    {
        using namespace GwUi;
        BeginCard("Lettering", ICON_FA_FONT);
        {
            const char* names[17] = {"Same as the game panels"};
            const auto count = std::min(Fonts::HudFontCount(), 16);
            for (int i = 0; i < count; i++) {
                names[i + 1] = Fonts::HudFontName(i);
            }
            Choice("Font", &settings.tooltip_font, names, count + 1, "The lettering of tooltips. The fonts come with Windows.");
        }
        SliderFloat("Size", &settings.tooltip_size, 0.7f, 2.f, "%.2f", "How big a tooltip is drawn, text and panel together.");
        SliderFloat("Darker background", &settings.tooltip_shade, 0.f, 1.f, "%.2f", "0 is the painted panel as it is, a little see-through. Turn it up if the words are hard to read.");
        EndCard();

        BeginCard("Behaviour", ICON_FA_MOUSE_POINTER);
        SliderFloat("Delay", &settings.tooltip_delay, 0.f, 2.f, "%.2f s", "How long the mouse rests on something before its tooltip appears.");
        SliderFloat("Fading", &settings.tooltip_fade, 0.f, 0.6f, "%.2f s", "How long it takes to fade in and out. 0 shows and hides it at once.");
        {
            const char* places[] = {"Above the cursor", "Below the cursor"};
            int place = settings.tooltip_below ? 1 : 0;
            if (Choice("Where", &place, places, 2, "Which side of the cursor, where there is room for it.")) {
                settings.tooltip_below = place == 1;
            }
        }
        SliderFloat("Distance", &settings.tooltip_distance, 8.f, 80.f, "%.0f", "How far it stays clear of the cursor.");
        EndCard();

        BeginCard("Preview", ICON_FA_EYE);
        Button("Rest the mouse here");
        if (ImGui::IsItemHovered()) {
            GwTooltip::Panel sample;
            sample.name = "Fiery Long Sword of Fortitude";
            sample.name_color = IM_COL32(255, 204, 85, 255);
            sample.lines = {
                {{{"Fire Damage: 15-22 (Requires 9 Swordsmanship)", IM_COL32(255, 255, 255, 255)}}, 6.f},
                {{{"Health +30", IM_COL32(143, 187, 255, 255)}}},
                {{{"A sample to judge the look by.", IM_COL32(170, 170, 170, 255)}}, 8.f, true},
            };
            GwTooltip::Show({sample});
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_UNDO "  Back to the defaults")) {
            const CompanionWindow::Options fresh;
            settings.tooltip_delay = fresh.tooltip_delay;
            settings.tooltip_fade = fresh.tooltip_fade;
            settings.tooltip_font = fresh.tooltip_font;
            settings.tooltip_size = fresh.tooltip_size;
            settings.tooltip_shade = fresh.tooltip_shade;
            settings.tooltip_below = fresh.tooltip_below;
            settings.tooltip_distance = fresh.tooltip_distance;
        }
        EndCard();
    }

    void DrawAboutPage()
    {
        using namespace GwUi;
        BeginCard("GW Companion", ICON_FA_COMPASS);
        Stat("Version", GW_COMPANION_VERSION);
        Stat("Settings folder", "Documents\\GWReforgedCompanion");
        SliderFloat("Interface size", &settings.ui_scale, 0.8f, 1.8f, "%.2f", "How big text and panels are drawn, for the whole of GW Companion.");
        {
            const char* names[16];
            const auto count = std::min(Fonts::HudFontCount(), 16);
            for (int i = 0; i < count; i++) {
                names[i] = Fonts::HudFontName(i);
            }
            Choice("Game panel font", &settings.hud_font, names, count, "The lettering of the panels drawn over the game, such as the inventory window. The fonts come with Windows.");
        }
        SliderFloat("Game panel text size", &settings.hud_scale, 0.8f, 1.8f, "%.2f", "How big the text of those panels is drawn, if it is hard to read.");
        Toggle("Show the floating button", &settings.show_button, "The compass on the screen that opens this window. If you hide it, the Settings button in the launcher brings it back.");
        if (settings.show_button) {
            SliderFloat("Button size", &settings.button_size, 28.f, 96.f, "%.0f px");
            Toggle("Lock the button", &settings.lock_button, "Otherwise drag it wherever you like.");
        }
        if (Button(ICON_FA_FOLDER_OPEN "  Open the settings folder")) {
            ShellExecuteW(nullptr, L"open", Paths::Data().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_SAVE "  Save now")) {
            Settings::Save();
        }
        EndCard();

        BeginCard("Unload", ICON_FA_POWER_OFF);
        Note("Takes GW Companion out of this game. Your settings are saved first. You can load it again from the launcher.");
        ImGui::Dummy({1.f, 4.f});
        if (Button(ICON_FA_POWER_OFF "  Unload GW Companion")) {
            Host::RequestUnload();
        }
        EndCard();

        BeginCard("Credits", ICON_FA_HEART);
        Note("Built on GWCA, the open-source library that reads Guild Wars, and inspired by GWToolbox++, from the Guild Wars Dev Hub. Not made by or affiliated with ArenaNet or NCSoft.");
        EndCard();
    }
} // namespace

void CompanionWindow::Init()
{
    Settings::Register("GW Companion", &settings);
    GwUi::HelpTip = [](const char* help) { GwTooltip::Tip("%s", help); };
    RegisterPage("Tooltips", ICON_FA_COMMENT_ALT, "The boxes that come up under the mouse: lettering, size and behaviour", DrawTooltipsPage, 900.f);
    RegisterPage("About", ICON_FA_INFO_CIRCLE, "What is loaded, and how to take it out again", DrawAboutPage, 1000.f);
}

void CompanionWindow::RegisterPage(const char* name, const char* icon, const char* subtitle, std::function<void()> draw, const float weighting)
{
    auto& pages = Pages();
    const auto existing = std::ranges::find_if(pages, [name](const Page& page) { return page.name == name; });
    if (existing != pages.end()) {
        return;
    }
    const auto position = std::ranges::find_if(pages, [weighting](const Page& page) { return page.weighting > weighting; });
    pages.insert(position, Page{name, icon, subtitle, std::move(draw), weighting});
}

void CompanionWindow::Open(const char* page)
{
    settings.open = true;
    if (!page) {
        return;
    }
    const auto& pages = Pages();
    for (size_t i = 0; i < pages.size(); i++) {
        if (pages[i].name == page) {
            selected_page = static_cast<int>(i);
        }
    }
}

void CompanionWindow::Close()
{
    settings.open = false;
}

void CompanionWindow::Reveal()
{
    reveal_wanted = true;
}

void CompanionWindow::Draw(IDirect3DDevice9*)
{
    if (reveal_wanted.exchange(false)) {
        settings.show_button = true;
        settings.open = true;
        Settings::Save();
    }
    Fonts::UiScale() = std::clamp(settings.ui_scale, 0.7f, 2.2f);
    TooltipFade::Delay() = std::clamp(settings.tooltip_delay, 0.f, 2.f);
    TooltipFade::Fade() = std::clamp(settings.tooltip_fade, 0.f, 0.6f);
    Fonts::TooltipFont() = settings.tooltip_font;
    GwTooltip::Look() = {settings.tooltip_size, settings.tooltip_shade, settings.tooltip_below, std::clamp(settings.tooltip_distance, 8.f, 80.f)};
    Fonts::HudScale() = std::clamp(settings.hud_scale, 0.7f, 2.2f);
    Fonts::HudFont() = settings.hud_font;
    if (settings.show_button) {
        DrawButton();
    }
    if (settings.open) {
        DrawWindow();
    }
}

void CompanionWindow::DrawButton()
{
    // Guild Wars 2's compass rose, floating on its own: it swells and glows under the mouse, and can be dragged anywhere
    static IDirect3DTexture9** emblem = nullptr;
    static float lift = 0.f; // 0 at rest, 1 with the mouse on it
    if (!emblem) {
        emblem = Textures::FromAsset("gw2/companion.png");
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const auto size = std::floor(std::clamp(settings.button_size, 28.f, 96.f) * display.y / 1080.f);
    const auto room = std::floor(size * 1.5f); // space for the glow around it
    ImGui::SetNextWindowPos({display.x - room - 12.f, display.y * 0.5f}, ImGuiCond_FirstUseEver);
    GwUi::PushTheme();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    constexpr auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                           ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("GW Companion##button", nullptr, flags)) {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        const ImVec2 centre{start.x + room / 2.f, start.y + room / 2.f};
        ImGui::Dummy({room, room});
        ImGui::SetCursorScreenPos({centre.x - size / 2.f, centre.y - size / 2.f});
        ImGui::InvisibleButton("##open", {size, size});
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool dragged = ImGui::GetIO().MouseDragMaxDistanceSqr[0] >= 16.f;
        if (held && dragged && !settings.lock_button) {
            const auto delta = ImGui::GetIO().MouseDelta;
            const auto window = ImGui::GetWindowPos();
            ImGui::SetWindowPos({window.x + delta.x, window.y + delta.y});
        }
        if (hovered && !dragged && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            settings.open = !settings.open;
        }
        lift += ((hovered || held ? 1.f : 0.f) - lift) * std::min(1.f, ImGui::GetIO().DeltaTime * 14.f);

        // a warm glow while pointed at, and a fainter one while the window is open
        const auto glow = std::max(lift, settings.open ? 0.7f : 0.f);
        if (glow > 0.01f) {
            for (int ring = 0; ring < 7; ring++) {
                draw_list->AddCircleFilled(centre, size * (0.34f + 0.055f * static_cast<float>(ring)), IM_COL32(255, 196, 92, static_cast<int>(17.f * glow)), 48);
            }
        }
        const auto half = size / 2.f * (1.f + 0.12f * lift - (held && !dragged ? 0.07f : 0.f));
        const ImVec2 min{centre.x - half, centre.y - half};
        const ImVec2 max{centre.x + half, centre.y + half};
        if (emblem && *emblem) {
            const auto drop = size * 0.05f;
            draw_list->AddImage(*emblem, {min.x + drop, min.y + drop * 1.5f}, {max.x + drop, max.y + drop * 1.5f}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(0, 0, 0, 140));
            const auto light = static_cast<int>(222.f + 33.f * glow);
            draw_list->AddImage(*emblem, min, max, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(light, light, light, 255));
        }
        else {
            draw_list->AddCircleFilled(centre, half * 0.75f, IM_COL32(30, 27, 24, 255));
            draw_list->AddCircle(centre, half * 0.75f, hovered || settings.open ? GwUi::kGold : GwUi::kGoldDim, 0, 1.6f);
            const auto glyph = ImGui::CalcTextSize(ICON_FA_COMPASS);
            draw_list->AddText({centre.x - glyph.x / 2.f, centre.y - glyph.y / 2.f}, hovered || settings.open ? GwUi::kGold : GwUi::kCream, ICON_FA_COMPASS);
        }
        if (hovered && !held) {
            GwTooltip::Tip("%s", settings.lock_button ? "GW Companion" : "GW Companion\nDrag to move");
        }
        if (ImGui::BeginPopupContextItem("##buttonmenu")) {
            ImGui::MenuItem("Lock the button", nullptr, &settings.lock_button);
            if (ImGui::MenuItem("Hide this button")) {
                settings.show_button = false;
            }
            if (ImGui::MenuItem("Unload GW Companion")) {
                Host::RequestUnload();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    GwUi::PopTheme();
}

void CompanionWindow::DrawWindow()
{
    const auto& pages = Pages();
    if (pages.empty()) {
        return;
    }
    // the settings are read again whenever the words change (what a page offers can change with its own switches)
    if (search[0] && found_for != search) {
        ReadSettings();
        found_for = search;
    }
    else if (!search[0]) {
        found_for.clear();
    }
    selected_page = std::clamp(selected_page, 0, static_cast<int>(pages.size()) - 1);

    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x / 2.f, display.y / 2.f}, ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({960.f, 720.f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({780.f, 480.f}, {FLT_MAX, FLT_MAX});
    GwUi::PushTheme();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7.f, 3.f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8.f, 3.f});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(13, 12, 11, 250));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(22, 18, 16, 236));
    const auto flags = WindowFlags(ImGuiWindowFlags_NoScrollWithMouse);
    if (ImGui::Begin(Name(), nullptr, flags)) {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto origin = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();

        const ImVec2 content_min{origin.x + SIDEBAR_WIDTH, origin.y};
        const ImVec2 end{origin.x + size.x, origin.y + size.y};
        if (const auto paint = Textures::FromAsset("gw2/panel.png"); paint && *paint) {
            draw_list->AddImage(*paint, content_min, end, {0, 0}, {1, 1}, IM_COL32(208, 161, 127, 165));
        }
        draw_list->AddRectFilledMultiColor(content_min, end, IM_COL32(99, 60, 35, 75), IM_COL32(68, 56, 49, 39),
                                          IM_COL32(17, 15, 14, 110), IM_COL32(39, 27, 21, 65));
        draw_list->AddRectFilled(origin, {content_min.x, end.y}, IM_COL32(12, 11, 11, 247));
        draw_list->AddLine({origin.x + SIDEBAR_WIDTH, origin.y + 10.f}, {origin.x + SIDEBAR_WIDTH, origin.y + size.y - 10.f}, GwUi::kEdgeSoft);
        DrawBrand(draw_list, origin);
        ImGui::SetCursorScreenPos({origin.x + 10.f, origin.y + 94.f});
        ImGui::SetNextItemWidth(SIDEBAR_WIDTH - 20.f);
        const bool entered = ImGui::InputTextWithHint("##settings_search", ICON_FA_SEARCH "  Search settings", search, sizeof(search), ImGuiInputTextFlags_EnterReturnsTrue);
        DrawNavigation(draw_list, origin);

        // Drag handle across the top, and the close button
        const auto content_x = origin.x + SIDEBAR_WIDTH;
        ImGui::SetCursorScreenPos({origin.x, origin.y});
        ImGui::InvisibleButton("##drag", {size.x - 44.f, 20.f});
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f) && !lock_move) {
            ImGui::SetWindowPos({origin.x + ImGui::GetIO().MouseDelta.x, origin.y + ImGui::GetIO().MouseDelta.y});
        }
        ImGui::SetCursorScreenPos({origin.x + size.x - 36.f, origin.y + 8.f});
        if (ImGui::InvisibleButton("##close", {26.f, 26.f})) {
            settings.open = false;
        }
        const bool close_hovered = ImGui::IsItemHovered();
        const auto close_size = ImGui::CalcTextSize(ICON_FA_TIMES);
        draw_list->AddText({origin.x + size.x - 36.f + (26.f - close_size.x) / 2.f, origin.y + 8.f + (26.f - close_size.y) / 2.f}, close_hovered ? GwUi::kGold : GwUi::kMuted, ICON_FA_TIMES);

        // The page
        const auto& page = pages[static_cast<size_t>(selected_page)];
        ImGui::SetCursorScreenPos({content_x + 16.f, origin.y + 18.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        // the page ends left of the close button, so that its scrollbar is not under it
        if (ImGui::BeginChild("##page", {size.x - SIDEBAR_WIDTH - 16.f - 42.f, size.y - 18.f - 16.f}, ImGuiChildFlags_None, ImGuiWindowFlags_None)) {
            if (search[0]) {
                // Enter goes to the first of them
                if (const auto matches = Matching(); entered && !matches.empty()) {
                    GoTo(*matches.front());
                }
                else {
                    DrawResults();
                }
            }
            else {
                GwUi::PageHeader(page.icon, page.name.c_str(), page.subtitle.c_str());
                page.draw();
            }
            ImGui::Dummy({1.f, 8.f});
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        draw_list->AddRect(origin, end, GwUi::kEdge);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(8);
    GwUi::PopTheme();
}
