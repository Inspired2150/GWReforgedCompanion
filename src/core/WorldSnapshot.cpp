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

void WorldSnapshot::Want(const bool wanted)
{
    GameWorldCompositor::SetActive(token, wanted);
}

IDirect3DTexture9* WorldSnapshot::Take()
{
    const bool fresh = taken;
    taken = false;
    return fresh ? picture : nullptr;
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
    GameWorldCompositor::UnregisterDraw(token);
    token = 0;
    Release();
}
