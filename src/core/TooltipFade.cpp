#include "Common.h"

#include "TooltipFade.h"

namespace {
    // how briefly the mouse may be between two things for the next tooltip to follow on without waiting again
    constexpr float BETWEEN = 0.1f;

    float delay = 0.3f;
    float fade = 0.15f;
    float held = 0.f;  // how long a tooltip has been asked for
    float gone = 1.f;  // how long there has been none
    float alpha = 0.f;

    std::vector<ImDrawList*> ghosts; // the last picture of the tooltip, to fade out with
    std::vector<ImDrawList*> drawn;  // copies handed to the last frame

    void Free(std::vector<ImDrawList*>& lists)
    {
        for (const auto list : lists) {
            IM_DELETE(list);
        }
        lists.clear();
    }

    bool IsTooltip(const ImDrawList* list)
    {
        return list && list->_OwnerName && std::strncmp(list->_OwnerName, "##Tooltip", 9) == 0;
    }

    void Dim(ImDrawList* list, const float by)
    {
        if (by >= 1.f) {
            return;
        }
        for (auto& vertex : list->VtxBuffer) {
            const auto a = static_cast<ImU32>(static_cast<float>(vertex.col >> IM_COL32_A_SHIFT & 0xFF) * by);
            vertex.col = (vertex.col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }
    }

    ImDrawList* Copy(const ImDrawList* list)
    {
        const auto copy = list->CloneOutput();
        // a clone carries no write positions, which adding it to the draw data checks
        copy->_VtxWritePtr = copy->VtxBuffer.Data + copy->VtxBuffer.Size;
        copy->_IdxWritePtr = copy->IdxBuffer.Data + copy->IdxBuffer.Size;
        copy->_VtxCurrentIdx = list->_VtxCurrentIdx;
        return copy;
    }
} // namespace

void TooltipFade::Apply(ImDrawData* data, const float delta_seconds)
{
    Free(drawn);
    if (!data) {
        return;
    }
    std::vector<ImDrawList*> tooltips;
    for (const auto list : data->CmdLists) {
        if (IsTooltip(list)) {
            tooltips.push_back(list);
        }
    }
    const auto step = std::min(delta_seconds, 0.1f);
    if (!tooltips.empty()) {
        if (gone > BETWEEN) {
            held = 0.f;
            alpha = 0.f;
        }
        gone = 0.f;
        held += step;
        if (held >= delay || alpha > 0.f) {
            alpha = fade > 0.f ? std::min(1.f, alpha + step / fade) : 1.f;
        }
        Free(ghosts);
        for (const auto list : tooltips) {
            if (alpha > 0.f) {
                ghosts.push_back(Copy(list));
            }
            Dim(list, alpha);
        }
        return;
    }
    gone += step;
    if (alpha <= 0.f || ghosts.empty()) {
        alpha = 0.f;
        Free(ghosts);
        return;
    }
    alpha = fade > 0.f ? std::max(0.f, alpha - step / fade) : 0.f;
    for (const auto ghost : ghosts) {
        const auto copy = Copy(ghost);
        Dim(copy, alpha);
        drawn.push_back(copy);
        data->AddDrawList(copy);
    }
}

void TooltipFade::Shutdown()
{
    Free(drawn);
    Free(ghosts);
}

float& TooltipFade::Delay()
{
    return delay;
}

float& TooltipFade::Fade()
{
    return fade;
}
