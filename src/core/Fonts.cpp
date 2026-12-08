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
    int loaded_font = -1;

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
    loaded_font = -1;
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

void Fonts::ApplyHudFont()
{
    const auto choice = std::clamp(hud_font, 0, family_count - 1);
    if (choice == loaded_font) {
        return;
    }
    loaded_font = choice;
    const auto& family = families[choice];
    quest_font = family.regular ? SystemFont(family.regular, Px(Size::text)) : nullptr;
    quest_italic_font = family.italic ? SystemFont(family.italic, Px(Size::text)) : nullptr;
    quest_bold_font = family.bold ? SystemFont(family.bold, Px(Size::text)) : nullptr;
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

ImFont* Fonts::Quest()
{
    return quest_font ? quest_font : main_font;
}

ImFont* Fonts::QuestBold()
{
    return quest_bold_font ? quest_bold_font : Quest();
}

ImFont* Fonts::QuestItalic()
{
    return quest_italic_font ? quest_italic_font : Quest();
}
