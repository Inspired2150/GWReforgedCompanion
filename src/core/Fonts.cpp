#include "Common.h"

#include <fonts/fontawesome5.h>
#include <fonts/source_sans_pro_regular.h>

#include "Fonts.h"

namespace {
    ImFont* main_font = nullptr;
    ImFont* quest_font = nullptr;
    ImFont* quest_italic_font = nullptr;
    ImFont* quest_bold_font = nullptr;

    struct Family {
        const char* name;
        const wchar_t* regular;
        const wchar_t* italic;
        const wchar_t* bold;
    };
    const Family families[] = {
        {"Trebuchet MS", L"trebuc.ttf", L"trebucit.ttf", L"trebucbd.ttf"},
        {"Segoe UI", L"segoeui.ttf", L"segoeuii.ttf", L"segoeuib.ttf"},
        {"Verdana", L"verdana.ttf", L"verdanai.ttf", L"verdanab.ttf"},
        {"Tahoma", L"tahoma.ttf", L"tahoma.ttf", L"tahomabd.ttf"},
        {"Calibri", L"calibri.ttf", L"calibrii.ttf", L"calibrib.ttf"},
        {"Arial", L"arial.ttf", L"ariali.ttf", L"arialbd.ttf"},
        {"Source Sans Pro", nullptr, nullptr, nullptr},
    };
    constexpr int family_count = static_cast<int>(std::size(families));
    int hud_font = 0;
    float hud_scale = 1.f;
    int tooltip_font = 0;
    int panel_font = 0;
    bool wanted[family_count] = {}; // asked for while drawing: loaded before the next frame
    ImFont* tooltip_regular = nullptr;
    ImFont* tooltip_italic = nullptr;

    // each family is loaded once, when it is first chosen
    struct Loaded {
        bool done = false;
        ImFont* regular = nullptr;
        ImFont* italic = nullptr;
        ImFont* bold = nullptr;
    };
    Loaded loaded[family_count];

    // A font that comes with Windows, or nothing
    ImFont* SystemFont(const wchar_t* file, const float size)
    {
        wchar_t windows[MAX_PATH];
        if (!GetWindowsDirectoryW(windows, MAX_PATH)) {
            return nullptr;
        }
        const auto path = std::filesystem::path(windows) / L"Fonts" / file;
        std::error_code ec;
        return std::filesystem::exists(path, ec) ? ImGui::GetIO().Fonts->AddFontFromFileTTF(path.string().c_str(), size) : nullptr;
    }
    const ImWchar icon_ranges[] = {ICON_MIN_FA, ICON_MAX_FA, 0};
} // namespace

void Fonts::Build()
{
    auto& io = ImGui::GetIO();
    io.Fonts->Clear();
    main_font = io.Fonts->AddFontFromMemoryCompressedTTF(source_sans_pro_regular_compressed_data, static_cast<int>(source_sans_pro_regular_compressed_size), Px(Size::text));
    ImFontConfig icons;
    icons.MergeMode = true;
    icons.PixelSnapH = true;
    icons.GlyphMinAdvanceX = Px(Size::text);
    io.Fonts->AddFontFromMemoryCompressedTTF(fontawesome5_compressed_data, static_cast<int>(fontawesome5_compressed_size), Px(Size::text) - 1.f, &icons, icon_ranges);
    io.FontDefault = main_font;
    std::ranges::fill(loaded, Loaded{});
    ApplyHudFont();
}

int Fonts::HudFontCount()
{
    return family_count;
}

const char* Fonts::HudFontName(const int index)
{
    return families[std::clamp(index, 0, family_count - 1)].name;
}

int& Fonts::HudFont()
{
    return hud_font;
}

float& Fonts::HudScale()
{
    return hud_scale;
}

int& Fonts::TooltipFont()
{
    return tooltip_font;
}

void Fonts::ApplyHudFont()
{
    const auto load = [](const int index) -> const Loaded& {
        auto& entry = loaded[index];
        if (!entry.done) {
            const auto& family = families[index];
            entry.done = true;
            entry.regular = family.regular ? SystemFont(family.regular, Px(Size::text)) : nullptr;
            entry.italic = family.italic ? SystemFont(family.italic, Px(Size::text)) : nullptr;
            entry.bold = family.bold ? SystemFont(family.bold, Px(Size::text)) : nullptr;
        }
        return entry;
    };
    const auto panels = std::clamp(hud_font, 0, family_count - 1);
    const auto& hud = load(panels);
    quest_font = hud.regular;
    quest_italic_font = hud.italic;
    quest_bold_font = hud.bold;
    for (int index = 0; index < family_count; index++) {
        if (wanted[index]) {
            load(index);
        }
    }
    const auto& tips = load(tooltip_font > 0 ? std::min(tooltip_font, family_count) - 1 : panels);
    tooltip_regular = tips.regular;
    tooltip_italic = tips.italic;
}

ImFont* Fonts::Tooltip()
{
    return tooltip_regular ? tooltip_regular : main_font;
}

ImFont* Fonts::TooltipItalic()
{
    return tooltip_italic ? tooltip_italic : Tooltip();
}

int& Fonts::PanelFont()
{
    return panel_font;
}

float& Fonts::UiScale()
{
    static float scale = 1.15f;
    return scale;
}

ImFont* Fonts::Main()
{
    return main_font;
}

namespace {
    // the window's own family, once it has been loaded
    const Loaded* Own()
    {
        if (panel_font <= 0 || panel_font > family_count) {
            return nullptr;
        }
        wanted[panel_font - 1] = true;
        return loaded[panel_font - 1].done ? &loaded[panel_font - 1] : nullptr;
    }
}

ImFont* Fonts::Quest()
{
    if (const auto own = Own()) {
        return own->regular ? own->regular : main_font;
    }
    return quest_font ? quest_font : main_font;
}

ImFont* Fonts::QuestBold()
{
    if (const auto own = Own()) {
        return own->bold ? own->bold : Quest();
    }
    return quest_bold_font ? quest_bold_font : Quest();
}

ImFont* Fonts::QuestItalic()
{
    if (const auto own = Own()) {
        return own->italic ? own->italic : Quest();
    }
    return quest_italic_font ? quest_italic_font : Quest();
}
