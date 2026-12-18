#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "HudLayout.h"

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
                TextSizes::Draw(page.name);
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
        ImGui::TextUnformatted(matches.empty() ? "No setting matches. Try fewer or other words." : "Click a setting to go to it.");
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

    void DrawNavigation()
    {
        const auto& pages = Pages();
        const auto draw = ImGui::GetWindowDrawList();
        const float u = GwUi::Scale();
        const float height = 28.f * u;
        static int previous = -1;
        for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
            const auto& page = pages[static_cast<size_t>(i)];
            ImGui::PushID(i);
            const auto at = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##nav", {ImGui::GetContentRegionAvail().x, height})) {
                selected_page = i;
                search[0] = 0;
            }
            const bool hovered = ImGui::IsItemHovered();
            const bool selected = selected_page == i && !search[0];
            if (selected && previous != i) {
                if (!ImGui::IsItemVisible()) {
                    ImGui::SetScrollHereY();
                }
                previous = i;
            }
            if (selected || hovered) {
                const auto end = ImGui::GetItemRectMax();
                const auto ink = selected ? IM_COL32(147, 66, 39, 195) : IM_COL32(157, 105, 66, 105);
                draw->AddRectFilledMultiColor(at, end, ink, 0, 0, ink);
            }
            if (page.icon) {
                GwUi::ShadowText(draw, Fonts::Main(), 16.f * u, {at.x + 9.f * u, at.y + 6.f * u}, GwUi::kCream, page.icon);
            }
            GwUi::ShadowText(draw, Fonts::Quest(), 15.f * u, {at.x + 34.f * u, at.y + 6.f * u},
                             selected || hovered ? IM_COL32_WHITE : IM_COL32(222, 216, 202, 255), page.name.c_str());
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                GwTooltip::Tip("%s", page.subtitle.c_str());
            }
            ImGui::PopID();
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
        Toggle("Facts under skills", &settings.tooltip_facts, "Rows for conditions, damage, healing and the like under a skill's description, as Guild Wars 2 has. English game text only.");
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
            settings.tooltip_facts = fresh.tooltip_facts;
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
    TextSizes::Init();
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
    GwTooltip::Look() = {settings.tooltip_size, settings.tooltip_shade, settings.tooltip_below, std::clamp(settings.tooltip_distance, 8.f, 80.f), settings.tooltip_facts};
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
    const auto size = std::floor(std::clamp(settings.button_size, 28.f, 96.f) * HudLayout::Scale(display.y));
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
    const auto u = GwUi::Scale();
    const float sidebar = 190.f * u;
    ImGui::SetNextWindowSize({860.f * u, 730.f * u}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({760.f * u, 450.f * u}, {FLT_MAX, FLT_MAX});
    GwUi::PushTheme();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7.f, 3.f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8.f, 2.f});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(13, 12, 11, 250));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(11, 10, 9, 75));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(15, 13, 11, 235));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(141, 130, 110, 155));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(148, 135, 101, 225));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(247, 244, 236, 255));
    const auto flags = WindowFlags(ImGuiWindowFlags_NoScrollWithMouse);
    if (ImGui::Begin(Name(), nullptr, flags)) {
        const auto draw_list = ImGui::GetWindowDrawList();
        const auto origin = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();

        const auto at = [&](float x, float y) { return ImVec2{origin.x + x * u, origin.y + y * u}; };
        const float w = size.x / u;
        const float h = size.y / u;
        const auto end = at(w, h);
        const auto paint = [&](const char* path, ImVec2 a, ImVec2 b, ImVec2 uv0 = {0, 0}, ImVec2 uv1 = {1, 1}) {
            if (const auto art = Textures::FromAsset(path); art && *art) {
                draw_list->AddImage(*art, a, b, uv0, uv1);
                return true;
            }
            return false;
        };
        if (!paint("gw2/options/backdrop.png", at(0, 28), end)) {
            draw_list->AddRectFilled(origin, end, IM_COL32(45, 33, 24, 230));
        }
        draw_list->AddRectFilled(at(0, 43), at(190, h), IM_COL32(6, 6, 7, 207));
        draw_list->AddLine(at(190, 43), at(190, h), IM_COL32(200, 187, 157, 110));
        paint("gw2/inventory/title_bar.png", origin, at(w, 46), {0, 0}, {886.f / 1024.f, 54.f / 64.f});
        paint("gw2/inventory/title_end.png", at(w - 86, 0), at(w, 46), {13.f / 128.f, 2.f / 64.f}, {112.f / 128.f, 55.f / 64.f});
        paint("gw2/companion.png", at(3, 0), at(55, 52));
        GwUi::ShadowText(draw_list, Fonts::Quest(), 25.f * u, at(61, 9), IM_COL32(255, 232, 175, 255), "GW Companion");
        ImGui::SetCursorScreenPos(at(w - 239, 11));
        ImGui::SetNextItemWidth(187.f * u);
        const bool entered = ImGui::InputTextWithHint("##settings_search", ICON_FA_SEARCH "  Search settings", search, sizeof(search), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SetCursorScreenPos(at(0, 57));
        if (ImGui::BeginChild("##categories", {sidebar, size.y - 65.f * u})) {
            DrawNavigation();
        }
        ImGui::EndChild();
        const auto& page = pages[static_cast<size_t>(selected_page)];
        GwUi::ShadowText(draw_list, Fonts::Quest(), 15.f * u, at(265, 15), IM_COL32_WHITE, search[0] ? "Search" : page.name.c_str());
        ImGui::SetCursorScreenPos(origin);
        ImGui::InvisibleButton("##drag", {(w - 245.f) * u, 43.f * u});
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f) && !lock_move) {
            ImGui::SetWindowPos({origin.x + ImGui::GetIO().MouseDelta.x, origin.y + ImGui::GetIO().MouseDelta.y});
        }
        ImGui::SetCursorScreenPos(at(w - 38, 9));
        if (ImGui::InvisibleButton("##close", {27.f * u, 27.f * u})) {
            settings.open = false;
        }
        if (!paint(ImGui::IsItemHovered() ? "gw2/inventory/close_hover.png" : "gw2/inventory/close.png", at(w - 38, 9), at(w - 11, 36))) {
            draw_list->AddText(at(w - 32, 14), GwUi::kCream, ICON_FA_TIMES);
        }
        ImGui::SetCursorScreenPos(at(207, 57));
        ImGui::PushID(search[0] ? -1 : selected_page);
        if (ImGui::BeginChild("##page", {(w - 224.f) * u, (h - 75.f) * u})) {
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
                page.draw();
                TextSizes::Draw(page.name);
            }
            ImGui::Dummy({1.f, 8.f});
        }
        ImGui::EndChild();
        ImGui::PopID();
        draw_list->AddRect(origin, end, IM_COL32(12, 9, 7, 185));
    }
    ImGui::End();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(8);
    GwUi::PopTheme();
}
