#include "Common.h"

#include <map>
#include <wincodec.h>
#include <wrl/client.h>

#include "Paths.h"
#include "Textures.h"

namespace {
    using Microsoft::WRL::ComPtr;

    struct Upload {
        IDirect3DTexture9** target;
        std::vector<uint32_t> pixels;
        int width;
        int height;
    };

    std::mutex mutex;
    std::vector<Upload> pending;
    std::map<Textures::Variant, std::unordered_map<std::string, IDirect3DTexture9**>> assets;
    std::vector<IDirect3DTexture9**> slots;

    bool DecodePng(const std::filesystem::path& path, std::vector<uint32_t>& pixels, int& width, int& height, UINT max_height)
    {
        const auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninit = SUCCEEDED(init);
        bool ok = false;
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
            ComPtr<IWICBitmapDecoder> decoder;
            if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
                ComPtr<IWICBitmapFrameDecode> frame;
                ComPtr<IWICFormatConverter> converter;
                UINT w = 0, h = 0;
                if (SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && SUCCEEDED(factory->CreateFormatConverter(&converter))) {
                    // The HUD samples one texture level. Prefilter small portraits once at load time.
                    IWICBitmapSource* source = frame.Get();
                    ComPtr<IWICBitmapScaler> scaler;
                    if (max_height && h > max_height && SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
                        const UINT scaled_width = std::max(1u, (w * max_height + h / 2) / h);
                        if (SUCCEEDED(scaler->Initialize(source, scaled_width, max_height, WICBitmapInterpolationModeFant))) {
                            source = scaler.Get();
                            w = scaled_width;
                            h = max_height;
                        }
                    }
                    pixels.resize(static_cast<size_t>(w) * h);
                    ok = SUCCEEDED(converter->Initialize(source, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) &&
                         SUCCEEDED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size() * 4), reinterpret_cast<BYTE*>(pixels.data())));
                    width = static_cast<int>(w);
                    height = static_cast<int>(h);
                }
            }
        }
        if (uninit) {
            CoUninitialize();
        }
        return ok;
    }
} // namespace

IDirect3DTexture9** Textures::NewSlot()
{
    std::scoped_lock lock(mutex);
    const auto slot = new IDirect3DTexture9*(nullptr);
    slots.push_back(slot);
    return slot;
}

void Textures::QueueArgb(IDirect3DTexture9** target, std::vector<uint32_t> pixels, const int width, const int height)
{
    std::scoped_lock lock(mutex);
    pending.push_back({target, std::move(pixels), width, height});
}

IDirect3DTexture9** Textures::FromAsset(const std::string& relative_path, const Variant variant)
{
    IDirect3DTexture9** slot;
    {
        std::scoped_lock lock(mutex);
        auto& cached = assets[variant][relative_path];
        if (cached) {
            return cached;
        }
        slot = cached = new IDirect3DTexture9*(nullptr);
        slots.push_back(slot);
    }
    const auto path = Paths::Assets() / std::filesystem::path(relative_path);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return slot;
    }
    // Decoding is done off the render thread; the upload happens in Update
    std::thread([slot, path, variant] {
        std::vector<uint32_t> pixels;
        int width = 0, height = 0;
        const UINT max_height = variant == Variant::Portrait96 ? 96u : variant == Variant::Portrait192 ? 192u : 0u;
        if (DecodePng(path, pixels, width, height, max_height)) {
            if (variant == Variant::WhiteMask) {
                for (auto& pixel : pixels) {
                    pixel |= 0x00ffffffu;
                }
            }
            else if (variant == Variant::Corpse) {
                // The skull's red channel carries the shading, including the dark outline.
                for (auto& pixel : pixels) {
                    const auto gray = ((pixel >> 16) & 255u) * 2u / 3u;
                    pixel = (pixel & 0xff000000u) | gray * 0x010101u;
                }
            }
            else if (variant == Variant::Champion) {
                // Shift red to orange while preserving the ink outline, shading and alpha.
                for (auto& pixel : pixels) {
                    const auto red = (pixel >> 16) & 255u;
                    const auto green = (pixel >> 8) & 255u;
                    if (red > green)
                        pixel += ((red - green) * 55u / 100u) << 8;
                }
            }
            QueueArgb(slot, std::move(pixels), width, height);
        }
    }).detach();
    return slot;
}

void Textures::Update(IDirect3DDevice9* device)
{
    std::vector<Upload> uploads;
    {
        std::scoped_lock lock(mutex);
        uploads.swap(pending);
    }
    for (auto& upload : uploads) {
        IDirect3DTexture9* texture = nullptr;
        if (FAILED(device->CreateTexture(upload.width, upload.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)) || !texture) {
            continue;
        }
        D3DLOCKED_RECT rect;
        if (SUCCEEDED(texture->LockRect(0, &rect, nullptr, 0))) {
            for (int y = 0; y < upload.height; y++) {
                memcpy(static_cast<uint8_t*>(rect.pBits) + static_cast<size_t>(y) * rect.Pitch, upload.pixels.data() + static_cast<size_t>(y) * upload.width, static_cast<size_t>(upload.width) * 4);
            }
            texture->UnlockRect(0);
        }
        if (*upload.target) {
            (*upload.target)->Release();
        }
        *upload.target = texture;
    }
}

void Textures::Shutdown()
{
    std::scoped_lock lock(mutex);
    for (const auto slot : slots) {
        if (*slot) {
            (*slot)->Release();
            *slot = nullptr;
        }
    }
    pending.clear();
}
