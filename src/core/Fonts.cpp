#include "Common.h"

#include <fonts/fontawesome5.h>
#include <fonts/source_sans_pro_regular.h>

#include "Fonts.h"

namespace {
    ImFont* main_font = nullptr;
    ImFont* quest_font = nullptr;
    ImFont* quest_italic_font = nullptr;
    ImFont* quest_bold_font = nullptr;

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
    quest_font = SystemFont(L"trebuc.ttf", Px(Size::text));
    quest_italic_font = SystemFont(L"trebucit.ttf", Px(Size::text));
    quest_bold_font = SystemFont(L"trebucbd.ttf", Px(Size::text));
    io.FontDefault = main_font;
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
