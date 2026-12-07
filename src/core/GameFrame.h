#pragma once

#include <GWCA/Managers/UIMgr.h>

// A piece of the game's own interface that has no name to ask for, found by the hash on its frame, so that it can be
// put out of sight while the companion shows its own. Game thread only.
struct GameFrame {
    uint32_t hash;
    uint32_t frame_id = 0;
    bool hidden_by_us = false;
    clock_t last_search = 0;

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
                frame_id = id;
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
        if (hidden && frame->IsVisible()) {
            GW::UI::SetFrameVisible(frame, false);
            hidden_by_us = true;
        }
        else if (!hidden && hidden_by_us) {
            GW::UI::SetFrameVisible(frame, true);
            hidden_by_us = false;
        }
    }
};
