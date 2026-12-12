#pragma once

#include <d3d9.h>
#include <imgui.h>

// The game draws the figure in its inventory window straight onto the screen, in a viewport of its own the size of that
// window's model frame. While asked for, those drawing calls are sent into a picture of ours instead, at twice the size,
// with what is not the figure left transparent, so that the figure can be shown anywhere. Render thread only.
namespace FigureCapture {
    // Asks for what the game draws in this rectangle of the screen. To be asked every frame; lapses otherwise.
    void Want(const ImVec2& min, const ImVec2& max);
    // The picture, if the figure has lately been drawn into it; null otherwise. Once a frame, before showing it.
    IDirect3DTexture9* Take(IDirect3DDevice9* device);
    // Lets go of what is kept on the graphics card: before the device is reset.
    void Release();
    void Shutdown();
} // namespace FigureCapture
