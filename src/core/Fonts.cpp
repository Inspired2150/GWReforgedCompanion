#include "Common.h"

#include <fonts/fontawesome5.h>
#include <fonts/source_sans_pro_regular.h>

#include "Fonts.h"

namespace {
    ImFont* main_font = nullptr;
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
