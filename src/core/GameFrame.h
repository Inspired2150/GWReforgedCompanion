#pragma once

#include <algorithm>
#include <vector>

#include <GWCA/Managers/UIMgr.h>

// A piece of the game's own interface that has no name to ask for, found by the hash on its frame, so that it can be
// put out of sight while the companion shows its own. Game thread only.
struct GameFrame {
    uint32_t hash;
    uint32_t frame_id = 0;
    bool hidden_by_us = false;
    bool hide_descendants = false;
    clock_t last_search = 0;
    std::vector<uint32_t> hidden_children;

    explicit GameFrame(const uint32_t frame_hash, const bool descendants = false)
        : hash(frame_hash)
        , hide_descendants(descendants)
    {
    }

    static void CollectDescendants(GW::UI::Frame* frame, std::vector<GW::UI::Frame*>& out, const int depth = 0)
    {
        if (depth >= 16) {
            return;
        }
        for (auto& relation : frame->relation.children) {
            auto* child = relation.GetFrame();
            if (!child || !child->IsCreated() || child->IsBeingDestroyed()) {
                continue;
            }
            out.push_back(child);
            CollectDescendants(child, out, depth + 1);
        }
    }

    static bool IsUnder(GW::UI::Frame* root, GW::UI::Frame* frame)
    {
        int steps = 0;
        for (auto* at = frame; at && steps < 60; at = at->relation.GetParent(), steps++) {
            if (at == root) {
                return true;
            }
        }
        return false;
    }

    // The frame, if the game has it at the moment.
    GW::UI::Frame* Find()
    {
        const auto matches = [this](const GW::UI::Frame* frame) { return frame && frame->IsCreated() && frame->relation.frame_hash_id == hash; };
        if (const auto known = frame_id ? GW::UI::GetFrameById(frame_id) : nullptr; matches(known)) {
            return known;
        }
        if (clock() - last_search < CLOCKS_PER_SEC / 2) {
            return nullptr;
        }
        last_search = clock();
        for (uint32_t id = 1; id < 4096; id++) {
            if (const auto frame = GW::UI::GetFrameById(id); matches(frame)) {
                if (frame_id != id) {
                    frame_id = id;
                    hidden_children.clear();
                }
                return frame;
            }
        }
        return nullptr;
    }

    // Call every game frame: the game shows its frames again on its own.
    void SetHidden(const bool hidden)
    {
        const auto frame = Find();
        if (!frame) {
            return;
        }
        if (hidden) {
            if (frame->IsVisible()) {
                GW::UI::SetFrameVisible(frame, false);
                hidden_by_us = true;
            }
            if (hide_descendants) {
                std::vector<GW::UI::Frame*> descendants;
                CollectDescendants(frame, descendants);
                for (auto* child : descendants) {
                    if (!child->IsVisible()) {
                        continue;
                    }
                    GW::UI::SetFrameVisible(child, false);
                    if (std::find(hidden_children.begin(), hidden_children.end(), child->frame_id) == hidden_children.end()) {
                        hidden_children.push_back(child->frame_id);
                    }
                }
            }
        }
        else if (hidden_by_us || !hidden_children.empty()) {
            if (hidden_by_us) {
                GW::UI::SetFrameVisible(frame, true);
                hidden_by_us = false;
            }
            for (const auto id : hidden_children) {
                if (auto* child = GW::UI::GetFrameById(id); child && child->IsCreated() && !child->IsBeingDestroyed() && IsUnder(frame, child)) {
                    GW::UI::SetFrameVisible(child, true);
                }
            }
            hidden_children.clear();
        }
    }
};
