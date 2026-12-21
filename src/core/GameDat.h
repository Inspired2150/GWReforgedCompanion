#pragma once

// Guild Wars keeps its art in Gw.dat. The game already has that file open, so we find its handle, map it, and read
// textures straight out of it: skill icons, the quest marker, and so on. Nothing is copied out of the game.
namespace GameDat {
    // True once the archive has been found and its index read.
    bool IsLoaded();

    // The decompressed bytes of a file in the archive. stream_id picks one of the file's streams.
    bool ReadFile(uint32_t file_id, std::vector<uint8_t>& out, uint32_t stream_id = 0);

    // The pixels of a texture in the archive, as 0xAARRGGBB. Takes a while, so call it from a background thread.
    bool ReadImage(uint32_t file_id, std::vector<uint32_t>& argb, int& width, int& height);

    // A texture from the archive. Decoded in the background; the slot fills in when it is ready.
    enum class Finish { Original, Silver };
    IDirect3DTexture9** Texture(uint32_t file_id, uint32_t stream_id = 0, Finish finish = Finish::Original);

    // The picture of a dye bottle in a dye's colour (the game's DyeColor value): the bottle is drawn red, and its liquid is recoloured.
    IDirect3DTexture9** DyedTexture(uint32_t file_id, uint32_t stream_id, uint32_t dye);

    // Writes to the log what the archive holds for a file: each stream's size, its first bytes, and whether it decodes as a picture. Once per file.
    void Describe(uint32_t file_id, const char* what);

    // Retries images that were asked for before the archive could be read. Call every game frame.
    void Update();
    void Shutdown();
} // namespace GameDat
