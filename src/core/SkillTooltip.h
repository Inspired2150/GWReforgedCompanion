#pragma once

#include <GWCA/Constants/Constants.h>

// The tooltip for a skill that is on someone: its picture and name, what kind of thing it is, what the game says it
// does, and how long it has left. Render thread, inside an ImGui frame.
namespace SkillTooltip {
    // rank is the caster's attribute rank, which decides the numbers in the description; below 0 when unknown, and then
    // the description gives them as ranges. remaining is in seconds, 0 for no timer. extra is one more line.
    void Show(GW::Constants::SkillID skill_id, int rank, float remaining = 0.f, const char* extra = nullptr);

    void Shutdown();
} // namespace SkillTooltip
