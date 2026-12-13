#pragma once

#include "Common.h"
#include "GwTooltip.h"

// The game's text as it decodes with its mark-up still in it (<c=...>, <brx>), taken apart into lines of coloured runs
namespace GameText {
    struct Line {
        std::vector<GwTooltip::Span> spans;
        std::string plain; // the words alone
        std::string tag;   // the colour tag it starts with
    };

    // `other` is the colour of a tag not known here
    std::vector<Line> Lines(const std::string& raw, ImU32 other = IM_COL32_WHITE);

    // A quest's objectives arrive as one encoded string, one entry per objective: each one's own encoded text, and
    // whether it is done
    struct Objective {
        std::wstring encoded;
        bool done = false;
        bool plain = false; // a mission's line without a bullet of its own
    };
    std::vector<Objective> Objectives(const wchar_t* text);
}
