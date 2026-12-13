#pragma once

#include <algorithm>
#include <cstdint>

// How far experience has got towards what it next pays out
namespace Experience {
    constexpr uint32_t MAX_LEVEL = 20;
    constexpr uint32_t SKILL_POINT_CAP = 15000;

    struct Progress {
        float fraction = 0.f;
        uint32_t into = 0;   // experience gained on the way to the next reward
        uint32_t needed = 0; // experience that reward takes
        bool at_max_level = false;
        uint32_t next_level = 0;
    };

    inline uint32_t Threshold(const uint32_t level)
    {
        return std::min(SKILL_POINT_CAP, 1400u + 600u * level);
    }

    // Levelling costs 1400 + 600 * level experience, and from level 20 on the same steps keep paying out
    // a skill point each, until the step is capped at 15,000 experience.
    inline Progress Of(const uint32_t experience)
    {
        Progress progress;
        uint32_t start = 0;
        uint32_t step_level = 1;
        while (step_level < MAX_LEVEL) {
            const auto threshold = Threshold(step_level);
            if (experience < start + threshold) {
                break;
            }
            start += threshold;
            step_level++;
        }
        if (step_level < MAX_LEVEL) {
            progress.next_level = step_level + 1;
        }
        else {
            progress.at_max_level = true;
            while (experience >= start + Threshold(step_level)) {
                start += Threshold(step_level);
                step_level++;
            }
        }
        progress.needed = Threshold(step_level);
        progress.into = experience - start;
        progress.fraction = std::clamp(static_cast<float>(progress.into) / static_cast<float>(progress.needed), 0.f, 1.f);
        return progress;
    }
}
