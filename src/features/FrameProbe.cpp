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

    void __cdecl OnProbeCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
    {
        const std::wstring what = argc > 1 ? argv[1] : L"";
        if (what == L"mark") {
            Mark();
        }
        else if (what == L"diff") {
            Diff();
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

void FrameProbe::Shutdown()
{
    GW::Chat::DeleteCommand(&command_entry);
}
