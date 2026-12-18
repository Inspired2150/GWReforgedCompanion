#pragma once

#include <map>
#include <vector>

#include <GWCA/Managers/UIMgr.h>

// Stops a game frame from painting by replacing its interaction callbacks, keeping the originals to put back.
// Frame paint runs through these callbacks directly rather than through the UI message dispatcher.
class FrameCallbackBlock {
public:
    static void __cdecl Ignore(GW::UI::InteractionMessage*, void*, void*) {}

    bool Block(GW::UI::Frame* frame)
    {
        if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed()) {
            return false;
        }
        const auto id = frame->frame_id;
        const auto found = entries.find(id);
        if (found != entries.end()) {
            if (IsBlocked(frame, found->second)) {
                return true;
            }
            entries.erase(found);
        }
        Entry entry;
        entry.original.reserve(frame->frame_callbacks.size());
        for (auto& callback : frame->frame_callbacks) {
            entry.original.push_back(callback.callback);
            callback.callback = &Ignore;
        }
        entries.emplace(id, std::move(entry));
        return true;
    }

    void BlockTree(GW::UI::Frame* frame)
    {
        Block(frame);
        if (!frame) {
            return;
        }
        for (auto& relation : frame->relation.children) {
            if (auto* child = relation.GetFrame(); child && child->IsCreated() && !child->IsBeingDestroyed()) {
                BlockTree(child);
            }
        }
    }

    void Restore(const uint32_t id)
    {
        const auto found = entries.find(id);
        if (found == entries.end()) {
            return;
        }
        auto* frame = GW::UI::GetFrameById(id);
        if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && IsBlocked(frame, found->second)) {
            for (size_t i = 0; i < frame->frame_callbacks.size() && i < found->second.original.size(); i++) {
                frame->frame_callbacks[i].callback = found->second.original[i];
            }
        }
        entries.erase(found);
    }

    void RestoreAll()
    {
        for (const auto& [id, entry] : entries) {
            (void)entry;
            Restore(id);
        }
        entries.clear();
    }

    void Prune()
    {
        for (auto it = entries.begin(); it != entries.end();) {
            const auto* frame = GW::UI::GetFrameById(it->first);
            if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed() || !IsBlocked(frame, it->second)) {
                it = entries.erase(it);
            }
            else {
                ++it;
            }
        }
    }

    bool Contains(const uint32_t id) const
    {
        return entries.contains(id);
    }

private:
    struct Entry {
        std::vector<GW::UI::UIInteractionCallback> original;
    };

    static bool IsBlocked(const GW::UI::Frame* frame, const Entry& entry)
    {
        if (frame->frame_callbacks.size() != entry.original.size()) {
            return false;
        }
        for (const auto& callback : frame->frame_callbacks) {
            if (callback.callback != &Ignore) {
                return false;
            }
        }
        return true;
    }

    std::map<uint32_t, Entry> entries;
};
