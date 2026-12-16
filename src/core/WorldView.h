#pragma once

#include <DirectXMath.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/RenderMgr.h>

namespace WorldView {
    // ---- projecting onto the screen (render thread) ----

    struct Projection {
        DirectX::XMMATRIX view_projection;
        ImVec2 display;
        bool ok = false;

        bool Project(const float x, const float y, const float z, ImVec2& out) const
        {
            const auto clip = DirectX::XMVector4Transform(DirectX::XMVectorSet(x, y, z, 1.f), view_projection);
            const auto w = DirectX::XMVectorGetW(clip);
            if (w <= 1.f) {
                return false;
            }
            out = {(DirectX::XMVectorGetX(clip) / w * 0.5f + 0.5f) * display.x, (1.f - (DirectX::XMVectorGetY(clip) / w * 0.5f + 0.5f)) * display.y};
            return true;
        }
    };

    inline Projection MakeProjection()
    {
        Projection projection{};
        const auto camera = GW::CameraMgr::GetCamera();
        const auto width = GW::Render::GetViewportWidth();
        const auto height = GW::Render::GetViewportHeight();
        if (!camera || !width || !height) {
            return projection;
        }
        const auto eye = DirectX::XMVectorSet(camera->position.x, camera->position.y, camera->position.z, 1.f);
        const auto target = DirectX::XMVectorSet(camera->look_at_target.x, camera->look_at_target.y, camera->look_at_target.z, 1.f);
        const auto up = DirectX::XMVectorSet(0.f, 0.f, -1.f, 0.f);
        const auto view = DirectX::XMMatrixLookAtLH(eye, target, up);
        const auto lens = DirectX::XMMatrixPerspectiveFovLH(GW::Render::GetFieldOfView(), static_cast<float>(width) / static_cast<float>(height), 46.875f, 48000.f);
        projection.view_projection = DirectX::XMMatrixMultiply(view, lens);
        projection.display = ImGui::GetIO().DisplaySize;
        projection.ok = true;
        return projection;
    }
} // namespace WorldView
