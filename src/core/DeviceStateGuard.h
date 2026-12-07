#pragma once

#include <d3d9.h>
#include <iterator>

// Saves and restores everything the shared world pipeline touches, so the HUD pass after us keeps its own state
// (shader constants in particular; a full state block does not reliably restore those).
class DeviceStateGuard {
public:
    explicit DeviceStateGuard(IDirect3DDevice9* dev)
        : device(dev)
    {
        for (size_t i = 0; i < std::size(render_states); i++) {
            device->GetRenderState(state_ids[i], &render_states[i]);
        }
        device->GetVertexShaderConstantF(0, vertex_constants, 8);
        device->GetPixelShaderConstantF(0, pixel_constants, 4);
        device->GetPixelShaderConstantB(0, &pixel_bool, 1);
        device->GetVertexShader(&vertex_shader);
        device->GetPixelShader(&pixel_shader);
        device->GetVertexDeclaration(&declaration);
        device->GetTransform(D3DTS_WORLD, &world);
        device->GetTransform(D3DTS_VIEW, &view);
        device->GetTransform(D3DTS_PROJECTION, &projection);
        device->GetStreamSource(0, &stream, &stream_offset, &stream_stride);
        device->GetTexture(0, &texture);
    }

    ~DeviceStateGuard()
    {
        for (size_t i = 0; i < std::size(render_states); i++) {
            device->SetRenderState(state_ids[i], render_states[i]);
        }
        device->SetVertexShaderConstantF(0, vertex_constants, 8);
        device->SetPixelShaderConstantF(0, pixel_constants, 4);
        device->SetPixelShaderConstantB(0, &pixel_bool, 1);
        device->SetVertexShader(vertex_shader);
        device->SetPixelShader(pixel_shader);
        device->SetVertexDeclaration(declaration);
        device->SetTransform(D3DTS_WORLD, &world);
        device->SetTransform(D3DTS_VIEW, &view);
        device->SetTransform(D3DTS_PROJECTION, &projection);
        device->SetStreamSource(0, stream, stream_offset, stream_stride);
        device->SetTexture(0, texture);
        if (vertex_shader) {
            vertex_shader->Release();
        }
        if (pixel_shader) {
            pixel_shader->Release();
        }
        if (declaration) {
            declaration->Release();
        }
        if (stream) {
            stream->Release();
        }
        if (texture) {
            texture->Release();
        }
    }

    DeviceStateGuard(const DeviceStateGuard&) = delete;
    DeviceStateGuard& operator=(const DeviceStateGuard&) = delete;

private:
    static constexpr D3DRENDERSTATETYPE state_ids[] = {
        D3DRS_SCISSORTESTENABLE, D3DRS_STENCILENABLE, D3DRS_FILLMODE, D3DRS_SHADEMODE, D3DRS_CULLMODE, D3DRS_LIGHTING,
        D3DRS_FOGENABLE, D3DRS_ALPHATESTENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_BLENDOP,
        D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_MULTISAMPLEANTIALIAS, D3DRS_ANTIALIASEDLINEENABLE, D3DRS_ZENABLE,
        D3DRS_ZWRITEENABLE, D3DRS_ZFUNC,
    };

    IDirect3DDevice9* device;
    DWORD render_states[std::size(state_ids)]{};
    float vertex_constants[8 * 4]{};
    float pixel_constants[4 * 4]{};
    BOOL pixel_bool = FALSE;
    IDirect3DVertexShader9* vertex_shader = nullptr;
    IDirect3DPixelShader9* pixel_shader = nullptr;
    IDirect3DVertexDeclaration9* declaration = nullptr;
    D3DMATRIX world{}, view{}, projection{};
    IDirect3DVertexBuffer9* stream = nullptr;
    UINT stream_offset = 0, stream_stride = 0;
    IDirect3DBaseTexture9* texture = nullptr;
};
