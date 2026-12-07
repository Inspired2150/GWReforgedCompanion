#pragma once

#include "../core/Feature.h"

// A diagnostic for taking over a window of the game's: `/probe mark` remembers which of the game's interface frames are
// on screen, `/probe diff` writes to the log every frame that has appeared since (with its place on the screen, its
// parent and its hash), so that the pieces of a window can be told apart and found again.
class FrameProbe : public Feature {
public:
    static FrameProbe& Instance()
    {
        static FrameProbe instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Frame Probe"; }

    void Init() override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
};
