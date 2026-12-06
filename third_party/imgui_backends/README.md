# Dear ImGui Win32 backend

`imgui_impl_win32.cpp` and `.h` are Dear ImGui's Win32 backend (v1.92.7-docking, MIT, (c) Omar Cornut and contributors,
https://github.com/ocornut/imgui) with one change: the mouse is captured on a button press only when Dear ImGui wants it
(`io.WantCaptureMouse`). Without that, every click anywhere in the game takes the mouse capture away from Guild Wars and
turning the camera with the right mouse button stops working.
