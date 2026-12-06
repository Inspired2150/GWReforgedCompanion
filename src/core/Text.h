#pragma once

namespace Text {
    std::string Utf8(std::wstring_view text);
    std::wstring Wide(std::string_view text);

    // Removes <tags> that Guild Wars puts inside decoded strings (guild tags, colors, ...)
    std::wstring StripTags(std::wstring text);
    std::wstring Replace(std::wstring text, std::wstring_view from, std::wstring_view to);
} // namespace Text
