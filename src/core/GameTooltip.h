#pragma once

#include <GWCA/Managers/UIMgr.h>

namespace GW {
    struct Item;
}

// The game's own tooltip: where it is on screen (the companion draws after the game, so anything it paints would
// otherwise cover the text), and what it says, for showing the words in a panel of our own.
namespace GameTooltip {
    // The thing on the ground the mouse is on, or null
    const GW::Item* GroundItem();
    // While the mouse is over a map of ours, the game's worded tooltips are put out of sight. Render thread.
    void BlockOverMap(bool over);
    // The same while the mouse is on a marker of ours on the world map. Render thread.
    void BlockOverMarker(bool over);
    // Every game frame, on the game thread: puts away what is shown in our own way
    void Tick();
    // Watching the name tags of things on the ground; game thread, once the game is up and before the Companion goes
    void Start();
    void Stop();

    // The tooltip is a window directly under the top frame; its outer rectangle is the whole panel.
    inline bool IsTooltipFrame(const GW::UI::Frame* frame)
    {
        if (!frame || !frame->IsCreated() || frame->IsHidden() || frame->child_offset_id != 0xFFFFFFFF || frame->template_type != 2 || !frame->relation.parent) {
            return false;
        }
        const auto* parent = frame->relation.GetParent();
        return parent && parent->frame_id == 1;
    }

    // The words of a tooltip that is only words, as the game encodes them. False for none, and for the tooltips of items
    // and skills, which carry numbers instead.
    inline bool Text(std::wstring& encoded)
    {
        const auto info = GW::UI::GetCurrentTooltip();
        if (!info || !info->payload || info->payload_len < 4 || info->payload_len > 1024 || info->payload_len % 2) {
            return false;
        }
        const auto words = reinterpret_cast<const wchar_t*>(info->payload);
        encoded.assign(words, wcsnlen(words, info->payload_len / 2));
        return !encoded.empty() && GW::UI::IsValidEncStr(encoded.c_str());
    }

    // Puts the game's tooltip out of sight; the game makes a new one for the next thing pointed at. Game thread only.
    inline void Hide()
    {
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (IsTooltipFrame(frame)) {
                GW::UI::SetFrameVisible(frame, false);
            }
        }
    }

    // False when no tooltip is showing. Render thread.
    inline bool Rect(ImVec2& min, ImVec2& max)
    {
        static uint32_t frame_id = 0;
        if (!GW::UI::GetCurrentTooltip()) {
            frame_id = 0;
            return false;
        }
        const GW::UI::Frame* frame = frame_id ? GW::UI::GetFrameById(frame_id) : nullptr;
        if (!IsTooltipFrame(frame)) {
            frame = nullptr;
            frame_id = 0;
            // the tooltip nearest the cursor, if there is more than one window of this kind
            const auto cursor = ImGui::GetMousePos();
            float best = FLT_MAX;
            for (uint32_t id = 1; id < 4096; id++) {
                const auto* candidate = GW::UI::GetFrameById(id);
                if (!IsTooltipFrame(candidate)) {
                    continue;
                }
                const auto top_left = candidate->position.GetTopLeftOnScreen(candidate);
                const auto bottom_right = candidate->position.GetBottomRightOnScreen(candidate);
                const auto dx = std::max({top_left.x - cursor.x, 0.f, cursor.x - bottom_right.x});
                const auto dy = std::max({top_left.y - cursor.y, 0.f, cursor.y - bottom_right.y});
                const auto distance = std::hypot(dx, dy);
                if (distance < best) {
                    best = distance;
                    frame = candidate;
                    frame_id = id;
                }
            }
        }
        if (!frame) {
            return false;
        }
        const auto top_left = frame->position.GetTopLeftOnScreen(frame);
        const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
        if (!(bottom_right.x - top_left.x > 24.f && bottom_right.y - top_left.y > 16.f)) {
            return false;
        }
        min = {top_left.x, top_left.y};
        max = {bottom_right.x, bottom_right.y};
        return true;
    }

    // Leaves a hole in everything drawn since command number `first`, by repeating each command for the four sides
    // around the hole. What is drawn afterwards is not affected.
    inline void CutOut(ImDrawList* draw_list, const int first, const ImVec2& min, const ImVec2& max)
    {
        ImVector<ImDrawCmd> kept;
        for (int i = 0; i < draw_list->CmdBuffer.Size; i++) {
            const auto& command = draw_list->CmdBuffer[i];
            if (i < first || command.UserCallback) {
                kept.push_back(command);
                continue;
            }
            if (!command.ElemCount) {
                continue;
            }
            const ImVec4 sides[4] = {
                {-FLT_MAX, -FLT_MAX, FLT_MAX, min.y}, // above
                {-FLT_MAX, max.y, FLT_MAX, FLT_MAX},  // below
                {-FLT_MAX, min.y, min.x, max.y},      // left
                {max.x, min.y, FLT_MAX, max.y},       // right
            };
            for (const auto& side : sides) {
                auto part = command;
                part.ClipRect = {std::max(command.ClipRect.x, side.x), std::max(command.ClipRect.y, side.y), std::min(command.ClipRect.z, side.z), std::min(command.ClipRect.w, side.w)};
                if (part.ClipRect.z > part.ClipRect.x && part.ClipRect.w > part.ClipRect.y) {
                    kept.push_back(part);
                }
            }
        }
        draw_list->CmdBuffer = kept;
        draw_list->AddDrawCmd(); // so that what follows starts a command of its own
    }
} // namespace GameTooltip
