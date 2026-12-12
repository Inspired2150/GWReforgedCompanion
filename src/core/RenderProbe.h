#pragma once

#include <d3d9.h>
#include <string>

// A diagnostic: writes down what Direct3D is asked to do during one frame (render targets, viewports, clears and draws), to
// learn how the game draws a thing. Used to find out how the figure in its inventory window is drawn.
namespace RenderProbe {
    // Takes down the next whole frame; `about` heads the report.
    void Arm(const std::string& about);
    // Once a frame, on the render thread.
    void Step(IDirect3DDevice9* device);
    void Shutdown();
} // namespace RenderProbe
