#pragma once

#include <GWCA/Constants/Constants.h>

// The tooltip for a skill, laid out and painted like Guild Wars 2's: the name, what it costs in the top right, the game's
// own description and a note in italics saying what kind of skill it is. Render thread, inside an ImGui frame.
namespace SkillTooltip {
    // For a skill that is on someone. rank is the caster's attribute rank, which decides the numbers in the description;
    // below 0 when unknown, and then the description gives them as ranges. remaining is in seconds, 0 for no timer.
    // extra is one more line.
    void Show(GW::Constants::SkillID skill_id, int rank, float remaining = 0.f, const char* extra = nullptr);

    // For a skill on your own bar: with your rank and what it costs.
    void ShowOnBar(GW::Constants::SkillID skill_id);

    // The description alone, numbers as ranges, for searching; empty until the game has put it into words
    std::string DescriptionOf(GW::Constants::SkillID skill_id);

    // Writes every skill's rows of facts beside its short text to skill_facts.txt, to check them (/skillfacts). Game
    // thread; StepReport is called every frame and does nothing until a report is asked for.
    void StartReport();
    void StepReport();

    void Shutdown();
} // namespace SkillTooltip
