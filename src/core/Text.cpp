#include "Common.h"

#include "Text.h"

std::string Text::Utf8(const std::wstring_view text)
{
    if (text.empty()) {
        return {};
    }
    const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring Text::Wide(const std::string_view text)
{
    if (text.empty()) {
        return {};
    }
    const auto size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::wstring Text::StripTags(std::wstring text)
{
    std::wstring out;
    out.reserve(text.size());
    bool inside = false;
    for (const auto c : text) {
        if (c == L'<') {
            inside = true;
        }
        else if (c == L'>' && inside) {
            inside = false;
        }
        else if (!inside) {
            out.push_back(c);
        }
    }
    return out;
}

std::wstring Text::Replace(std::wstring text, const std::wstring_view from, const std::wstring_view to)
{
    if (from.empty()) {
        return text;
    }
    size_t position = 0;
    while ((position = text.find(from, position)) != std::wstring::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
    return text;
}
