#include "Common.h"

#include "GameWorldCompositor.h"
#include "WorldSnapshot.h"

namespace {
    int token = 0;
    IDirect3DTexture9* picture = nullptr;
    IDirect3DSurface9* picture_surface = nullptr;
    UINT width = 0;
    UINT height = 0;
    bool taken = false;
    std::set<const void*> owners;

    // Runs between the game's drawing of the world and of its interface
    void Snap(IDirect3DDevice9* device)
    {
        IDirect3DSurface9* screen = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &screen)) || !screen) {
            return;
        }
        D3DSURFACE_DESC desc{};
        screen->GetDesc(&desc);
        if (!picture || desc.Width != width || desc.Height != height) {
            WorldSnapshot::Release();
            if (SUCCEEDED(device->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &picture, nullptr)) && SUCCEEDED(picture->GetSurfaceLevel(0, &picture_surface))) {
                width = desc.Width;
                height = desc.Height;
            }
            else {
                WorldSnapshot::Release();
            }
        }
        if (picture_surface && SUCCEEDED(device->StretchRect(screen, nullptr, picture_surface, nullptr, D3DTEXF_NONE))) {
            taken = true;
        }
        screen->Release();
    }
} // namespace

void WorldSnapshot::Init()
{
    if (!token) {
        token = GameWorldCompositor::RegisterDraw(Snap);
    }
}

void WorldSnapshot::SetWanted(const void* owner, const bool wanted)
{
    const bool before = !owners.empty();
    if (wanted) {
        owners.insert(owner);
    }
    else {
        owners.erase(owner);
    }
    const bool after = !owners.empty();
    if (before != after) {
        GameWorldCompositor::SetActive(token, after);
    }
}

IDirect3DTexture9* WorldSnapshot::Take()
{
    return taken ? picture : nullptr;
}

void WorldSnapshot::FrameEnd()
{
    taken = false;
}

void WorldSnapshot::Release()
{
    if (picture_surface) {
        picture_surface->Release();
        picture_surface = nullptr;
    }
    if (picture) {
        picture->Release();
        picture = nullptr;
    }
    width = height = 0;
    taken = false;
}

void WorldSnapshot::Shutdown()
{
    owners.clear();
    GameWorldCompositor::UnregisterDraw(token);
    token = 0;
    Release();
}
