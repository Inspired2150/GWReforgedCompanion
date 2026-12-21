#pragma once

// Textures live in two places: art files next to the DLL (loaded by name) and pixels decoded from the game's own data.
// Both are handed out as a pointer to a pointer that stays valid forever and is filled in once the texture is ready.
namespace Textures {
    // Called once per frame on the render thread: turns decoded pixels into textures.
    void Update(IDirect3DDevice9* device);
    void Shutdown();

    // A PNG from the assets folder, e.g. "gw1/hero_portraits/04.png". Stays empty if the file is not there.
    enum class Variant { Original, WhiteMask, Portrait96, Portrait192, Champion, Corpse };
    IDirect3DTexture9** FromAsset(const std::string& relative_path, Variant variant = Variant::Original);

    // Pixels in 0xAARRGGBB order, queued for upload on the render thread.
    void QueueArgb(IDirect3DTexture9** target, std::vector<uint32_t> pixels, int width, int height);

    // A new empty slot for QueueArgb.
    IDirect3DTexture9** NewSlot();
} // namespace Textures
