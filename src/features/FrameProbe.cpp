#include "../core/Common.h"

#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Log.h"
#include "FrameProbe.h"

namespace {
    GW::HookEntry command_entry;
    std::set<uint32_t> marked;
    bool has_mark = false;

    bool Shown(const GW::UI::Frame* frame)
    {
        return frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible();
    }

    int Depth(const GW::UI::Frame* frame)
    {
        int depth = 0;
        for (auto parent = frame->relation.GetParent(); parent && depth < 40; parent = parent->relation.GetParent()) {
            depth++;
        }
        return depth;
    }

    void Mark()
    {
        marked.clear();
        for (uint32_t id = 1; id < 4096; id++) {
            if (Shown(GW::UI::GetFrameById(id))) {
                marked.insert(id);
            }
        }
        has_mark = true;
        Log::Log("probe: marked %zu frames on screen", marked.size());
    }

    void Diff()
    {
        if (!has_mark) {
            Log::Log("probe: nothing marked yet, use /probe mark first");
            return;
        }
        size_t shown = 0;
        Log::Log("probe: frames on screen now that were not at the mark (id parent depth hash child type template state flags rect)");
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!Shown(frame) || marked.contains(id)) {
                continue;
            }
            const auto parent = frame->relation.GetParent();
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            Log::Log("probe: %4u parent %4u depth %2d hash %10u child %3u type %u/%u state 0x%X flags 0x%X callbacks %u tooltip %d rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", id, parent ? parent->frame_id : 0u, Depth(frame),
                     frame->relation.frame_hash_id, frame->child_offset_id, frame->type, frame->template_type, frame->frame_state, frame->visibility_flags, static_cast<unsigned>(frame->frame_callbacks.size()),
                     frame->tooltip_info != nullptr, top_left.x, top_left.y, bottom_right.x, bottom_right.y, bottom_right.x - top_left.x, bottom_right.y - top_left.y);
            shown++;
        }
        Log::Log("probe: %zu new frames", shown);
    }

    bool Within(const GW::UI::Frame* frame, const GW::UI::Frame* root)
    {
        int steps = 0;
        for (auto at = frame; at && steps < 60; at = at->relation.GetParent(), steps++) {
            if (at == root) {
                return true;
            }
        }
        return false;
    }

    // Everything below a frame, hidden or not, after the frames above it. `up` goes that many levels up first.
    void Tree(const uint32_t id_or_hash, const int up)
    {
        // a number past the frame table is a hash: the frames of a window are made again each time it opens, with new ids
        GW::UI::Frame* root = nullptr;
        if (id_or_hash < 4096) {
            root = GW::UI::GetFrameById(id_or_hash);
        }
        else {
            for (uint32_t other = 1; other < 4096 && !root; other++) {
                const auto frame = GW::UI::GetFrameById(other);
                if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->relation.frame_hash_id == id_or_hash && frame->IsVisible()) {
                    root = frame;
                }
            }
        }
        if (!root) {
            Log::Log("probe: no visible frame %u", id_or_hash);
            return;
        }
        const auto id = root->frame_id;
        Log::Log("probe: the frames above %u:", id);
        for (auto at = root; at; at = at->relation.GetParent()) {
            const auto top_left = at->position.GetTopLeftOnScreen(at);
            const auto bottom_right = at->position.GetBottomRightOnScreen(at);
            Log::Log("probe:   %4u depth %2d hash %10u state 0x%X rect %.0f,%.0f-%.0f,%.0f", at->frame_id, Depth(at), at->relation.frame_hash_id, at->frame_state, top_left.x, top_left.y, bottom_right.x, bottom_right.y);
        }
        for (int i = 0; i < up && root->relation.GetParent(); i++) {
            root = root->relation.GetParent();
        }
        Log::Log("probe: the whole tree below %u (id parent depth hash child type template state rect):", root->frame_id);
        size_t count = 0;
        for (uint32_t other = 1; other < 4096 && count < 600; other++) {
            const auto frame = GW::UI::GetFrameById(other);
            if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed() || !Within(frame, root)) {
                continue;
            }
            const auto parent = frame->relation.GetParent();
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            Log::Log("probe: %4u parent %4u depth %2d hash %10u child %3u type %u/%u state 0x%X rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", other, parent ? parent->frame_id : 0u, Depth(frame) - Depth(root), frame->relation.frame_hash_id,
                     frame->child_offset_id, frame->type, frame->template_type, frame->frame_state, top_left.x, top_left.y, bottom_right.x, bottom_right.y, bottom_right.x - top_left.x, bottom_right.y - top_left.y);
            count++;
        }
        Log::Log("probe: %zu frames in the tree", count);
    }

    // ---- an experiment for the inventory window ----
    // The window's frame and the frame of the character model in it have hashes that stay the same; their ids do not.
    constexpr uint32_t INVENTORY_HASH = 2874675009u;
    constexpr uint32_t MODEL_HASH = 1747576232u;
    bool cover = false;
    bool central = false; // a hole for the figure only, between the two columns of slots

    GW::UI::Frame* FindVisible(const uint32_t hash, const GW::UI::Frame* inside = nullptr)
    {
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible() && frame->relation.frame_hash_id == hash && (!inside || Within(frame, inside))) {
                return frame;
            }
        }
        return nullptr;
    }

    // Moves or resizes the model's frame to see whether the game follows
    void Nudge(const float dx, const float dy, const float dw, const float dh)
    {
        const auto window = FindVisible(INVENTORY_HASH);
        const auto model = window ? FindVisible(MODEL_HASH, window) : nullptr;
        if (!model) {
            Log::Log("probe: the inventory is not open");
            return;
        }
        auto& position = model->position;
        Log::Log("probe: model frame before: left %.1f bottom %.1f right %.1f top %.1f flags 0x%X scale %.2f", position.left, position.bottom, position.right, position.top, position.flags, position.scale_factor);
        position.left += dx;
        position.right += dx + dw;
        position.top += dy;
        position.bottom += dy - dh;
        Log::Log("probe: model frame after:  left %.1f bottom %.1f right %.1f top %.1f", position.left, position.bottom, position.right, position.top);
        GW::UI::TriggerFrameRedraw(model);
    }

    void __cdecl OnProbeCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
    {
        const std::wstring what = argc > 1 ? argv[1] : L"";
        if (what == L"mark") {
            Mark();
        }
        else if (what == L"diff") {
            Diff();
        }
        else if (what == L"cover") {
            cover = !cover;
            Log::Log("probe: cover %s", cover ? "on" : "off");
        }
        else if (what == L"central") {
            central = !central;
            Log::Log("probe: central hole %s", central ? "on" : "off");
        }
        else if (what == L"nudge" && argc > 2) {
            const auto number = [argc, argv](const int index) { return index < argc ? std::wcstof(argv[index], nullptr) : 0.f; };
            Nudge(number(2), number(3), number(4), number(5));
        }
        else if (what == L"tree" && argc > 2) {
            Tree(static_cast<uint32_t>(std::wcstoul(argv[2], nullptr, 10)), argc > 3 ? static_cast<int>(std::wcstol(argv[3], nullptr, 10)) : 0);
        }
        else {
            Log::Log("probe: use /probe mark (with the window closed), open the window, then /probe diff; or /probe tree <frame id or hash> [levels up]");
        }
    }
} // namespace

void FrameProbe::Init()
{
    GW::Chat::CreateCommand(&command_entry, L"probe", OnProbeCommand);
}

void FrameProbe::Draw(IDirect3DDevice9*)
{
    if (!cover) {
        return;
    }
    const auto window = FindVisible(INVENTORY_HASH);
    const auto model = window ? FindVisible(MODEL_HASH, window) : nullptr;
    if (!window || !model) {
        return;
    }
    // everything of the game's window is painted over except the model: if it still moves and lights, the idea holds
    const auto outer_min = window->position.GetTopLeftOnScreen(window);
    const auto outer_max = window->position.GetBottomRightOnScreen(window);
    auto hole_min = model->position.GetTopLeftOnScreen(model);
    auto hole_max = model->position.GetBottomRightOnScreen(model);
    if (central) {
        // the columns of slots take a fifth of the width on each side
        const auto side = (hole_max.x - hole_min.x) * 0.2f;
        hole_min.x += side;
        hole_max.x -= side;
        hole_min.y += (hole_max.y - hole_min.y) * 0.03f;
        hole_max.y -= (hole_max.y - hole_min.y) * 0.1f;
    }
    const auto draw_list = ImGui::GetBackgroundDrawList();
    constexpr ImU32 color = IM_COL32(26, 30, 36, 255);
    draw_list->AddRectFilled({outer_min.x, outer_min.y}, {outer_max.x, hole_min.y}, color);
    draw_list->AddRectFilled({outer_min.x, hole_max.y}, {outer_max.x, outer_max.y}, color);
    draw_list->AddRectFilled({outer_min.x, hole_min.y}, {hole_min.x, hole_max.y}, color);
    draw_list->AddRectFilled({hole_max.x, hole_min.y}, {outer_max.x, hole_max.y}, color);
    draw_list->AddRect({hole_min.x, hole_min.y}, {hole_max.x, hole_max.y}, IM_COL32(255, 200, 80, 255));
}

void FrameProbe::Shutdown()
{
    GW::Chat::DeleteCommand(&command_entry);
}
