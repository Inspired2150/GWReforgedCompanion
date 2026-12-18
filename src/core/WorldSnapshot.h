#pragma once

#include <d3d9.h>

// A picture of the screen as the game has drawn the world and not yet its interface. Painted back over one of the game's
// windows, it puts that window out of sight while the game goes on drawing it (which the figure in the inventory window
// needs). Render thread only.
namespace WorldSnapshot {
    void Init();
    // Ask for pictures (each feature has its own owner address); pictures stay on while any owner wants one.
    void SetWanted(const void* owner, bool wanted);
    // This frame's picture, or null if none was taken. Any number of features may ask for it in the same frame.
    IDirect3DTexture9* Take();
    // Called once after all features have drawn, so the next frame knows its picture has not been taken yet.
    void FrameEnd();
    // Lets go of what is kept on the graphics card: before the device is reset.
    void Release();
    void Shutdown();
} // namespace WorldSnapshot
