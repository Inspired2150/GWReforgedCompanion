#pragma once

#include <d3d9.h>

// A picture of the screen as the game has drawn the world and not yet its interface. Painted back over one of the game's
// windows, it puts that window out of sight while the game goes on drawing it (which the figure in the inventory window
// needs). Render thread only.
namespace WorldSnapshot {
    void Init();
    // Whether pictures are to be taken; asked once a frame.
    void Want(bool wanted);
    // This frame's picture, or null if none was taken.
    IDirect3DTexture9* Take();
    // Lets go of what is kept on the graphics card: before the device is reset.
    void Release();
    void Shutdown();
} // namespace WorldSnapshot
