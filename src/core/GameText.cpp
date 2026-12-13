#include "Common.h"

#include "GameText.h"
#include "Log.h"

namespace {
    constexpr ImU32 WHITE = IM_COL32(255, 255, 255, 255);
    constexpr ImU32 GREY = IM_COL32(170, 170, 170, 255);
    constexpr ImU32 GREEN = IM_COL32(70, 230, 60, 255);

    ImU32 TagColor(const std::string& value, const ImU32 other)
    {
        if (value.size() == 7 && value[0] == '#') {
            const auto rgb = static_cast<uint32_t>(std::strtoul(value.c_str() + 1, nullptr, 16));
            return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255);
        }
        if (value == "@ItemBasic" || value == "@ItemCommon") {
            return WHITE;
        }
        if (value == "@ItemDull") {
            return GREY;
        }
        if (value == "@ItemBonus") {
            return GREEN; // Guild Wars 2 writes what an item adds in green
        }
        if (value == "@ItemEnhance") {
            return IM_COL32(85, 170, 255, 255);
        }
        if (value == "@ItemUncommon") {
            return IM_COL32(190, 120, 255, 255);
        }
        if (value == "@ItemRare") {
            return IM_COL32(255, 204, 92, 255);
        }
        if (value == "@ItemUnique") {
            return IM_COL32(96, 235, 96, 255);
        }
        static std::set<std::string> unknown;
        if (unknown.insert(value).second) {
            Log::Log("game text: unknown colour %s", value.c_str());
        }
        return other;
    }
} // namespace

std::vector<GameText::Line> GameText::Lines(const std::string& raw, const ImU32 other)
{
    std::vector<Line> lines;
    Line line;
    std::vector<std::string> tags;
    std::string run;
    const auto end_run = [&] {
        if (!run.empty()) {
            if (line.spans.empty()) {
                line.tag = tags.empty() ? std::string() : tags.back();
            }
            line.plain += run;
            line.spans.push_back({run, tags.empty() ? WHITE : TagColor(tags.back(), other)});
            run.clear();
        }
    };
    const auto end_line = [&] {
        end_run();
        if (line.plain.find_first_not_of(' ') != std::string::npos) {
            lines.push_back(std::move(line));
        }
        line = {};
    };
    for (size_t i = 0; i < raw.size(); i++) {
        if (raw[i] == '\n' || raw[i] == '\r') {
            end_line();
            continue;
        }
        const auto close = raw[i] == '<' ? raw.find('>', i) : std::string::npos;
        if (close == std::string::npos) {
            run += raw[i];
            continue;
        }
        const auto tag = raw.substr(i + 1, close - i - 1);
        i = close;
        if (tag == "brx" || tag == "br" || tag == "p") {
            end_line();
        }
        else if (tag.starts_with("c=")) {
            end_run();
            tags.push_back(tag.substr(2));
        }
        else if (tag == "/c" && !tags.empty()) {
            end_run();
            tags.pop_back();
        }
    }
    end_line();
    return lines;
}

std::vector<GameText::Objective> GameText::Objectives(const wchar_t* text)
{
    std::vector<Objective> parsed;
    const wchar_t* current = text;
    while (current) {
        const wchar_t* next = wcschr(current, 0x2);
        const auto length = next ? static_cast<size_t>(next - current) : wcslen(current);
        const auto encoded = std::wstring(current, length);
        const auto content_start = encoded.find(0x10a);
        if (content_start == std::wstring::npos || encoded.size() < content_start + 2) {
            break;
        }
        parsed.push_back({encoded.substr(content_start + 1, encoded.size() - content_start - 2), *current == 0x2af5});
        current = next ? next + 1 : nullptr;
    }
    return parsed;
}
