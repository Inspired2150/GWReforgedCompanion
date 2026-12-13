#include "ItemSearch.h"

#include <algorithm>
#include <cctype>

namespace {
    bool IsDigit(const char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
    bool IsLetter(const char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

    // Only ASCII is told apart: the letters of other languages count as part of their word
    bool InWord(const char c) { return IsLetter(c) || IsDigit(c) || static_cast<unsigned char>(c) >= 0x80; }

    bool AtWordStart(const std::string& text, const std::string& part)
    {
        for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) {
            if (!at || !InWord(text[at - 1])) {
                return true;
            }
        }
        return false;
    }

    // "requires 9" but not "requires 90"
    bool HasRequirement(const std::string& words, const std::string& rank)
    {
        const auto part = "requires " + rank;
        for (auto at = words.find(part); at != std::string::npos; at = words.find(part, at + 1)) {
            const auto after = at + part.size();
            if (after >= words.size() || !IsDigit(words[after])) {
                return true;
            }
        }
        return false;
    }

    // The word as it might stand in the singular
    std::vector<std::string> FormsOf(const std::string& word)
    {
        std::vector<std::string> forms{word};
        const auto size = word.size();
        if (size < 4) {
            return forms;
        }
        if (word == "staves") {
            forms.emplace_back("staff");
        }
        else if (word.ends_with("ies")) {
            forms.push_back(word.substr(0, size - 3) + "y");
        }
        else if (word.ends_with("ches") || word.ends_with("shes") || word.ends_with("sses") || word.ends_with("uses") || word.ends_with("xes")) {
            forms.push_back(word.substr(0, size - 2));
        }
        if (word.ends_with("s") && !word.ends_with("ss")) {
            forms.push_back(word.substr(0, size - 1));
        }
        return forms;
    }

    bool Found(const std::string& term, const ItemSearch::Text& item)
    {
        if (term.size() > 1 && term.front() == 'q' && std::ranges::all_of(term.substr(1), IsDigit)) {
            if (HasRequirement(item.words, term.substr(1))) {
                return true;
            }
        }
        return std::ranges::any_of(FormsOf(term), [&item](const std::string& form) { return item.words.find(form) != std::string::npos || AtWordStart(item.tags, form); });
    }
}

std::string ItemSearch::Lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

ItemSearch::Query ItemSearch::Parse(const std::string& typed)
{
    Query query;
    const auto text = Lower(typed);
    size_t at = 0;
    while (at < text.size()) {
        if (text[at] == ' ') {
            at++;
            continue;
        }
        Term term;
        // a minus leaves out, but only before a word: "-2" is a number to look for
        if (text[at] == '-' && at + 1 < text.size() && (IsLetter(text[at + 1]) || text[at + 1] == '"')) {
            term.excluded = true;
            at++;
        }
        const bool quoted = text[at] == '"';
        if (quoted) {
            at++;
        }
        // a quote not yet closed, as while it is being typed, runs to the end
        const auto end = std::min(text.size(), text.find(quoted ? '"' : ' ', at));
        term.text = text.substr(at, end - at);
        at = end + (quoted ? 1 : 0);
        if (!term.text.empty()) {
            query.push_back(std::move(term));
        }
    }
    return query;
}

bool ItemSearch::Matches(const Query& query, const Text& item)
{
    return std::ranges::all_of(query, [&item](const Term& term) { return Found(term.text, item) != term.excluded; });
}
