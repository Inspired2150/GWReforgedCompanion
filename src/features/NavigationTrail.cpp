#include "../core/Common.h"

#include <DirectXMath.h>

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Context/MapContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/GameEntities/Pathing.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>

#include "../core/GameWorldCompositor.h"
#include "../core/Settings.h"
#include "../core/Shaders/game_world_renderer_dotted_alpha_ps.h"
#include "../ui/GwUi.h"
#include "Navigation.h"
#include "NavigationTrail.h"

namespace {
    NavigationTrail::Options options;

    constexpr float kStep = 30.f;
    constexpr float kLift = 6.f; // Guild Wars' up is -z

    int compositor_token = 0;
    IDirect3DPixelShader9* alpha_shader = nullptr;

    struct Sample {
        float x, y, z, s;
    };

    std::mutex mutex;
    std::vector<Sample> samples; // the route resampled along the ground, from you to the goal
    bool reaches_goal = false;
    clock_t last_build = 0;


    // ---- the height of the surface the route walks on ----
    // Bridges, ramps and stairs are separate pathing planes over the ground, so the height is taken from whichever plane
    // is closest to where the line already is, which keeps it on the bridge instead of under it.

    // The game's terrain heightfield (MapContext::terrain)
    struct GwTerrain {
        uint32_t type;
        uint32_t dim_x;
        uint32_t dim_y;
        uint32_t chunks_x;
        uint32_t chunks_y;
        uint32_t flags;
        float min_x;
        float min_y;
        float max_x;
        float max_y;
        uint32_t pad0[2];
        uint32_t grid_dim_x;
        uint32_t grid_dim_y;
        uint32_t chunks_per_row;
        uint32_t chunk_rows;
        float** chunk_ptrs;
        uint32_t chunk_count;
        uint32_t chunk_capacity;
    };
    constexpr float kTile = 96.f;
    constexpr float kNoData = FLT_MAX;

    float GroundHeight(const float x, const float y)
    {
        const auto context = GW::GetMapContext();
        if (!context || !context->terrain) {
            return 0.f;
        }
        const auto* t = static_cast<const GwTerrain*>(context->terrain);
        if (t->dim_x == 0 || t->dim_x > 0x8000 || t->dim_y == 0 || t->dim_y > 0x8000 || t->chunks_per_row == 0 || !t->chunk_ptrs) {
            return 0.f;
        }
        const auto gxf = (x - t->min_x) / kTile;
        const auto gyf = (t->max_y - y) / kTile;
        if (gxf < 0.f || gyf < 0.f) {
            return 0.f;
        }
        const auto gxi = static_cast<uint32_t>(gxf);
        const auto gyi = static_cast<uint32_t>(gyf);
        if (gxi >= t->dim_x || gyi >= t->dim_y) {
            return 0.f;
        }
        const auto sample = [&](const uint32_t gx, const uint32_t gy) {
            const auto chunk_index = (gy >> 5) * t->chunks_per_row + (gx >> 5);
            if (chunk_index >= t->chunk_capacity) {
                return kNoData;
            }
            const auto* chunk = t->chunk_ptrs[chunk_index];
            return chunk ? chunk[(gy & 31) * 32 + (gx & 31)] : kNoData;
        };
        const auto za = sample(gxi, gyi), zb = sample(gxi + 1, gyi), zc = sample(gxi, gyi + 1), zd = sample(gxi + 1, gyi + 1);
        if (za == kNoData || zb == kNoData || zc == kNoData || zd == kNoData) {
            return 0.f;
        }
        const auto fx = gxf - static_cast<float>(gxi);
        const auto fy = gyf - static_cast<float>(gyi);
        auto z = fx + fy <= 1.f ? za + fx * (zb - za) + fy * (zc - za) : zb + (fx + fy - 1.f) * (zd - zb) + (1.f - fx) * (zc - zb);
        if ((t->flags & 1u) && z > 0.f) {
            z = 0.f;
        }
        return z;
    }

    float Side(const float px, const float py, const float ax, const float ay, const float bx, const float by)
    {
        return (py - ay) * (bx - ax) - (px - ax) * (by - ay);
    }

    // Whether a walkable plane covers the point, found the way the game finds it: down the plane's search tree
    bool PlaneCovers(const GW::PathingMap& plane, const float x, const float y)
    {
        const GW::Node* node = plane.root_node;
        for (int guard = 0; node && guard < 100000; guard++) {
            switch (node->type) {
                case 0: {
                    const auto* split = static_cast<const GW::XNode*>(node);
                    const auto d = (y - split->pos.y) * split->dir.x - (x - split->pos.x) * split->dir.y;
                    node = d >= 0.f ? split->right : split->left;
                    break;
                }
                case 1: {
                    const auto* split = static_cast<const GW::YNode*>(node);
                    node = (y > split->pos.y) ? split->above : (y < split->pos.y) ? split->below : (x >= split->pos.x) ? split->above : split->below;
                    break;
                }
                case 2: {
                    const auto* sink = static_cast<const GW::SinkNode*>(node);
                    const auto* t = sink->trapezoid;
                    return t && t->YB < y && y < t->YT && Side(x, y, t->XTL, t->YT, t->XBL, t->YB) >= 0.f && Side(x, y, t->XTR, t->YT, t->XBR, t->YB) <= 0.f;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    // The height of the surface at (x, y) closest to `reference`; false when no surface is there
    bool SurfaceHeight(const float x, const float y, const float reference, float& out)
    {
        const auto planes = GW::Map::GetPathingMap();
        float best = 0.f;
        float best_distance = FLT_MAX;
        bool found = false;
        const auto consider = [&](const float z) {
            if (z == 0.f || !std::isfinite(z) || std::abs(z) > 100000.f) {
                return;
            }
            const auto distance = std::abs(z - reference);
            if (distance < best_distance) {
                best_distance = distance;
                best = z;
                found = true;
            }
        };
        consider(GroundHeight(x, y));
        if (planes) {
            for (uint32_t i = 1; i < planes->size(); i++) {
                if (!PlaneCovers((*planes)[i], x, y)) {
                    continue;
                }
                GW::GamePos position{x, y, i};
                consider(GW::Map::QueryAltitude(&position));
            }
        }
        out = best;
        return found;
    }

    // ---- working the trail out (game thread) ----

    void BuildSamples()
    {
        const auto state = Navigation::Snapshot();
        std::vector<Sample> built;
        bool complete = true;
        if (state.has_destination && state.route.size() >= 2 && Navigation::GetOptions().show_in_world && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading) {
            const auto player = GW::Agents::GetControlledCharacter();
            float previous_z = player ? player->z : 0.f;
            float travelled = 0.f;
            const auto altitude = [&](const float x, const float y) {
                float z;
                if (SurfaceHeight(x, y, previous_z, z)) {
                    previous_z = z;
                }
                return previous_z;
            };
            built.push_back({state.route.front().x, state.route.front().y, previous_z, 0.f});
            for (size_t i = 1; i < state.route.size() && complete; i++) {
                const auto a = state.route[i - 1];
                const auto b = state.route[i];
                const auto length = std::hypot(b.x - a.x, b.y - a.y);
                const auto steps = std::max(1, static_cast<int>(std::ceil(length / kStep)));
                for (int j = 1; j <= steps; j++) {
                    const auto t = static_cast<float>(j) / static_cast<float>(steps);
                    const auto x = a.x + (b.x - a.x) * t;
                    const auto y = a.y + (b.y - a.y) * t;
                    travelled += length / static_cast<float>(steps);
                    built.push_back({x, y, altitude(x, y), travelled});
                    if (travelled >= options.trail_length) {
                        complete = false;
                        break;
                    }
                }
            }
        }
        std::scoped_lock lock(mutex);
        samples = std::move(built);
        reaches_goal = complete;
    }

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

    Projection MakeProjection()
    {
        Projection projection;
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

    ImU32 Pack(const ImU32 rgb, const float alpha)
    {
        return (rgb & 0x00FFFFFFu) | (static_cast<ImU32>(std::clamp(alpha, 0.f, 1.f) * 255.f) << IM_COL32_A_SHIFT);
    }

    void Quad(ImDrawList* draw_list, const ImVec2& a, const ImVec2& b, const ImVec2& c, const ImVec2& d, const ImU32 ca, const ImU32 cb, const ImU32 cc, const ImU32 cd)
    {
        const auto uv = draw_list->_Data->TexUvWhitePixel;
        draw_list->PrimReserve(6, 4);
        const auto base = static_cast<ImDrawIdx>(draw_list->_VtxCurrentIdx);
        draw_list->PrimWriteVtx(a, uv, ca);
        draw_list->PrimWriteVtx(b, uv, cb);
        draw_list->PrimWriteVtx(c, uv, cc);
        draw_list->PrimWriteVtx(d, uv, cd);
        draw_list->PrimWriteIdx(base);
        draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1));
        draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 2));
        draw_list->PrimWriteIdx(base);
        draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 2));
        draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 3));
    }

    // A flat strip on the ground between two world points
    void GroundLine(ImDrawList* draw_list, const Projection& projection, const float ax, const float ay, const float bx, const float by, const float z, const float thickness, const ImU32 color)
    {
        const auto length = std::max(std::hypot(bx - ax, by - ay), 0.001f);
        const auto nx = -(by - ay) / length * thickness / 2.f;
        const auto ny = (bx - ax) / length * thickness / 2.f;
        ImVec2 p[4];
        if (!projection.Project(ax + nx, ay + ny, z, p[0]) || !projection.Project(bx + nx, by + ny, z, p[1]) || !projection.Project(bx - nx, by - ny, z, p[2]) || !projection.Project(ax - nx, ay - ny, z, p[3])) {
            return;
        }
        Quad(draw_list, p[0], p[1], p[2], p[3], color, color, color, color);
    }

    bool PointAt(const float s, float& x, float& y, float& z, float& dx, float& dy)
    {
        if (samples.size() < 2 || s < samples.front().s || s > samples.back().s) {
            return false;
        }
        const auto upper = std::ranges::upper_bound(samples, s, {}, &Sample::s);
        const auto i = std::clamp(static_cast<size_t>(upper - samples.begin()), static_cast<size_t>(1), samples.size() - 1);
        const auto& a = samples[i - 1];
        const auto& b = samples[i];
        const auto span = std::max(b.s - a.s, 0.001f);
        const auto t = std::clamp((s - a.s) / span, 0.f, 1.f);
        x = a.x + (b.x - a.x) * t;
        y = a.y + (b.y - a.y) * t;
        z = a.z + (b.z - a.z) * t;
        dx = (b.x - a.x) / span;
        dy = (b.y - a.y) / span;
        return true;
    }

    float Fade(const float s, const float total, const bool truncated)
    {
        const auto fade_in = options.fade_near > 1.f ? std::clamp(s / options.fade_near, 0.f, 1.f) : 1.f;
        const auto fade_out = truncated ? std::clamp((total - s) / 700.f, 0.f, 1.f) : 1.f;
        return fade_in * fade_in * (3.f - 2.f * fade_in) * fade_out;
    }

    void DrawRibbon(ImDrawList* draw_list, const Projection& projection, const float width, const float edge_alpha, const float centre_alpha, const ImU32 rgb, const float opacity, const bool truncated)
    {
        struct Row {
            ImVec2 left, centre, right;
            ImU32 edge, middle;
            bool ok;
        };
        std::vector<Row> rows;
        rows.reserve(samples.size());
        const auto total = samples.back().s;
        for (size_t i = 0; i < samples.size(); i++) {
            const auto& previous = samples[i == 0 ? 0 : i - 1];
            const auto& next = samples[std::min(i + 1, samples.size() - 1)];
            auto dx = next.x - previous.x;
            auto dy = next.y - previous.y;
            const auto length = std::max(std::hypot(dx, dy), 0.001f);
            dx /= length;
            dy /= length;
            const auto& sample = samples[i];
            const auto fade = Fade(sample.s, total, truncated) * opacity;
            const auto half = width / 2.f;
            const auto z = sample.z - kLift;
            Row row{};
            row.ok = projection.Project(sample.x - dy * half, sample.y + dx * half, z, row.left) && projection.Project(sample.x, sample.y, z, row.centre) && projection.Project(sample.x + dy * half, sample.y - dx * half, z, row.right);
            row.edge = Pack(rgb, edge_alpha * fade);
            row.middle = Pack(rgb, centre_alpha * fade);
            rows.push_back(row);
        }
        for (size_t i = 0; i + 1 < rows.size(); i++) {
            const auto& a = rows[i];
            const auto& b = rows[i + 1];
            if (!a.ok || !b.ok) {
                continue;
            }
            Quad(draw_list, a.left, a.centre, b.centre, b.left, a.edge, a.middle, b.middle, b.edge);
            Quad(draw_list, a.centre, a.right, b.right, b.centre, a.middle, a.edge, b.edge, b.middle);
        }
    }

    void DrawChevrons(ImDrawList* draw_list, const Projection& projection, const ImU32 rgb, const float opacity, const bool truncated, const float seconds)
    {
        if (!options.chevrons || options.chevron_spacing < 40.f || samples.size() < 2) {
            return;
        }
        const auto spacing = options.chevron_spacing;
        const auto total = samples.back().s;
        const auto phase = std::fmod(seconds * options.flow_speed, spacing);
        const auto half = options.width * 1.15f;
        const auto length = options.width * 1.4f;
        const auto arm = std::max(options.width * 0.42f, 3.f);
        const auto color = GwUi::Lerp(rgb | IM_COL32_A_MASK, IM_COL32(255, 255, 255, 255), 0.55f);
        // anchored to the far end so the chevrons keep their place as you walk, and flow towards the goal
        for (float from_end = spacing - phase; total - from_end > 0.f; from_end += spacing) {
            const auto c = total - from_end;
            float x, y, z, dx, dy;
            if (!PointAt(c, x, y, z, dx, dy)) {
                continue;
            }
            const auto alpha = 0.95f * opacity * Fade(c, total, truncated);
            if (alpha < 0.02f) {
                continue;
            }
            const auto norm = std::max(std::hypot(dx, dy), 0.001f);
            dx /= norm;
            dy /= norm;
            const auto nx = -dy, ny = dx;
            const auto zz = z - kLift - 1.f;
            const auto tip_x = x + dx * length, tip_y = y + dy * length;
            const auto back_x = x - dx * length * 0.35f, back_y = y - dy * length * 0.35f;
            const auto col = Pack(color, alpha);
            GroundLine(draw_list, projection, back_x + nx * half, back_y + ny * half, tip_x, tip_y, zz, arm, col);
            GroundLine(draw_list, projection, back_x - nx * half, back_y - ny * half, tip_x, tip_y, zz, arm, col);
        }
    }

    void DrawBeacon(ImDrawList* draw_list, const Projection& projection, const ImU32 rgb, const float opacity, const float seconds)
    {
        if (!options.beacon || samples.size() < 2) {
            return;
        }
        const auto player = GW::Agents::GetControlledCharacter();
        const auto& end = samples.back();
        const auto distance = player ? std::hypot(end.x - player->pos.x, end.y - player->pos.y) : 1000.f;
        const auto fade = std::clamp((distance - 160.f) / 360.f, 0.f, 1.f) * opacity;
        if (fade < 0.02f) {
            return;
        }
        const auto base_z = end.z - kLift;
        const auto top_z = base_z - options.beacon_height;
        const auto light = [&](const float half, const float bottom_alpha, const ImU32 color) {
            const auto bottom = Pack(color, bottom_alpha * fade);
            const auto top = Pack(color, 0.f);
            ImVec2 p[4];
            if (projection.Project(end.x - half, end.y, base_z, p[0]) && projection.Project(end.x + half, end.y, base_z, p[1]) && projection.Project(end.x + half, end.y, top_z, p[2]) && projection.Project(end.x - half, end.y, top_z, p[3])) {
                Quad(draw_list, p[0], p[1], p[2], p[3], bottom, bottom, top, top);
            }
            if (projection.Project(end.x, end.y - half, base_z, p[0]) && projection.Project(end.x, end.y + half, base_z, p[1]) && projection.Project(end.x, end.y + half, top_z, p[2]) && projection.Project(end.x, end.y - half, top_z, p[3])) {
                Quad(draw_list, p[0], p[1], p[2], p[3], bottom, bottom, top, top);
            }
        };
        light(options.width * 1.9f, 0.45f, rgb);
        light(options.width * 0.55f, 0.85f, GwUi::Lerp(rgb | IM_COL32_A_MASK, IM_COL32(255, 255, 255, 255), 0.6f));

        // a ring on the ground that breathes
        constexpr int segments = 40;
        const auto pulse = 0.5f + 0.5f * std::sin(seconds * 2.4f);
        const auto radius = 105.f + 22.f * pulse;
        const auto ring = options.width * 0.8f;
        const auto glow = options.width * 3.2f;
        const auto ring_color = Pack(GwUi::Lerp(rgb | IM_COL32_A_MASK, IM_COL32(255, 255, 255, 255), 0.35f), 0.9f * fade);
        const auto clear = Pack(rgb, 0.f);
        const auto glow_color = Pack(rgb, 0.4f * fade);
        for (int i = 0; i < segments; i++) {
            const auto a0 = static_cast<float>(i) / segments * DirectX::XM_2PI;
            const auto a1 = static_cast<float>(i + 1) / segments * DirectX::XM_2PI;
            const auto at = [&](const float angle, const float r, ImVec2& out) { return projection.Project(end.x + std::cos(angle) * r, end.y + std::sin(angle) * r, base_z - 1.f, out); };
            ImVec2 p[4];
            if (at(a0, radius - ring, p[0]) && at(a0, radius, p[1]) && at(a1, radius, p[2]) && at(a1, radius - ring, p[3])) {
                Quad(draw_list, p[0], p[1], p[2], p[3], ring_color, ring_color, ring_color, ring_color);
            }
            if (at(a0, radius, p[0]) && at(a0, radius + glow, p[1]) && at(a1, radius + glow, p[2]) && at(a1, radius, p[3])) {
                Quad(draw_list, p[0], p[1], p[2], p[3], glow_color, clear, clear, glow_color);
            }
        }
    }
    struct WorldVertex {
        float x, y, z;
        DWORD color;
    };

    DWORD PackD3D(const ImU32 rgb, const float alpha)
    {
        const auto a = static_cast<DWORD>(std::clamp(alpha, 0.f, 1.f) * 255.f);
        const auto r = static_cast<DWORD>(rgb & 0xFF);
        const auto g = static_cast<DWORD>((rgb >> 8) & 0xFF);
        const auto b = static_cast<DWORD>((rgb >> 16) & 0xFF);
        return D3DCOLOR_ARGB(a, r, g, b);
    }

    void AddWorldQuad(std::vector<WorldVertex>& mesh, const WorldVertex& a, const WorldVertex& b, const WorldVertex& c, const WorldVertex& d)
    {
        mesh.insert(mesh.end(), {a, b, c, a, c, d});
    }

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

    void DrawInWorld3D(IDirect3DDevice9* device)
    {
        if (!device || !Navigation::GetOptions().show_in_world || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            return;
        }
        std::scoped_lock lock(mutex);
        if (samples.size() < 2) {
            return;
        }
        const bool truncated = !reaches_goal;
        const auto state = Navigation::Snapshot();
        ImU32 rgb = options.color.value & 0x00FFFFFFu;
        if (options.use_quest_color && state.is_quest) {
            rgb = GwUi::kGold & 0x00FFFFFFu;
        }
        const auto seconds = static_cast<float>(GetTickCount64() % 3600000) / 1000.f;
        const auto opacity = options.opacity * (0.93f + 0.07f * std::sin(seconds * 2.f));
        const auto total = samples.back().s;

        struct Row {
            float left_x, left_y, centre_x, centre_y, right_x, right_y, z;
            DWORD edge, middle;
        };
        std::vector<Row> rows;
        rows.reserve(samples.size());
        for (size_t i = 0; i < samples.size(); i++) {
            const auto& previous = samples[i == 0 ? 0 : i - 1];
            const auto& next = samples[std::min(i + 1, samples.size() - 1)];
            auto dx = next.x - previous.x;
            auto dy = next.y - previous.y;
            const auto length = std::max(std::hypot(dx, dy), 0.001f);
            dx /= length;
            dy /= length;
            const auto& sample = samples[i];
            const auto fade = Fade(sample.s, total, truncated) * opacity;
            const auto half = options.width / 2.f;
            Row row{};
            row.left_x = sample.x - dy * half;
            row.left_y = sample.y + dx * half;
            row.centre_x = sample.x;
            row.centre_y = sample.y;
            row.right_x = sample.x + dy * half;
            row.right_y = sample.y - dx * half;
            row.z = sample.z - kLift;
            row.edge = PackD3D(rgb, 0.55f * fade);
            row.middle = PackD3D(rgb, fade);
            rows.push_back(row);
        }

        std::vector<WorldVertex> mesh;
        mesh.reserve(rows.size() * 12 + 48);
        const auto add_row_pair = [&mesh](const Row& a, const Row& b) {
            AddWorldQuad(mesh, {a.left_x, a.left_y, a.z, a.edge}, {a.centre_x, a.centre_y, a.z, a.middle}, {b.centre_x, b.centre_y, b.z, b.middle}, {b.left_x, b.left_y, b.z, b.edge});
            AddWorldQuad(mesh, {a.centre_x, a.centre_y, a.z, a.middle}, {a.right_x, a.right_y, a.z, a.edge}, {b.right_x, b.right_y, b.z, b.edge}, {b.centre_x, b.centre_y, b.z, b.middle});
        };
        const auto add_glow = [&mesh, opacity, rgb](const Row& a, const Row& b) {
            const auto glow = PackD3D(rgb, options.glow * 0.35f * opacity);
            const auto widen = [](const Row& row, const bool left) {
                const auto dx = row.centre_x - (left ? row.left_x : row.right_x);
                const auto dy = row.centre_y - (left ? row.left_y : row.right_y);
                return WorldVertex{row.centre_x + dx * 2.4f, row.centre_y + dy * 2.4f, row.z, 0};
            };
            auto a_left = widen(a, true);
            auto a_right = widen(a, false);
            auto b_left = widen(b, true);
            auto b_right = widen(b, false);
            a_left.color = glow;
            b_left.color = glow;
            a_right.color = glow;
            b_right.color = glow;
            AddWorldQuad(mesh, a_left, a_right, b_right, b_left);
        };
        for (size_t i = 0; i + 1 < rows.size(); i++) {
            add_row_pair(rows[i], rows[i + 1]);
            if (options.glow > 0.01f) {
                add_glow(rows[i], rows[i + 1]);
            }
        }

        if (!truncated && options.beacon && !samples.empty()) {
            const auto& end = samples.back();
            const auto player = GW::Agents::GetControlledCharacter();
            const auto distance = player ? std::hypot(end.x - player->pos.x, end.y - player->pos.y) : 1000.f;
            const auto fade = std::clamp((distance - 160.f) / 360.f, 0.f, 1.f) * opacity;
            if (fade > 0.02f) {
                const auto base_z = end.z - kLift;
                const auto top_z = base_z - options.beacon_height;
                const auto bottom = PackD3D(rgb, 0.45f * fade);
                const auto top = PackD3D(rgb, 0.f);
                const auto light = [&](const float half) {
                    AddWorldQuad(mesh, {end.x - half, end.y, base_z, bottom}, {end.x + half, end.y, base_z, bottom}, {end.x + half, end.y, top_z, top}, {end.x - half, end.y, top_z, top});
                    AddWorldQuad(mesh, {end.x, end.y - half, base_z, bottom}, {end.x, end.y + half, base_z, bottom}, {end.x, end.y + half, top_z, top}, {end.x, end.y - half, top_z, top});
                };
                light(options.width * 1.9f);
                light(options.width * 0.55f);

                constexpr int ring_segments = 48;
                const auto pulse = 0.5f + 0.5f * std::sin(seconds * 2.4f);
                const auto radius = 105.f + 22.f * pulse;
                const auto ring = options.width * 0.8f;
                const auto glow_width = options.width * 3.2f;
                const auto ring_color = PackD3D(GwUi::Lerp(rgb | IM_COL32_A_MASK, IM_COL32(255, 255, 255, 255), 0.35f), 0.9f * fade);
                const auto glow_color = PackD3D(rgb, 0.4f * fade);
                const auto clear = PackD3D(rgb, 0.f);
                for (int i = 0; i < ring_segments; i++) {
                    const auto a0 = static_cast<float>(i) / ring_segments * DirectX::XM_2PI;
                    const auto a1 = static_cast<float>(i + 1) / ring_segments * DirectX::XM_2PI;
                    const auto point = [&](const float angle, const float r) {
                        return ImVec2{end.x + std::cos(angle) * r, end.y + std::sin(angle) * r};
                    };
                    const auto inner0 = point(a0, radius - ring);
                    const auto inner1 = point(a1, radius - ring);
                    const auto outer0 = point(a0, radius);
                    const auto outer1 = point(a1, radius);
                    AddWorldQuad(mesh, {inner0.x, inner0.y, base_z - 1.f, ring_color}, {outer0.x, outer0.y, base_z - 1.f, ring_color}, {outer1.x, outer1.y, base_z - 1.f, ring_color}, {inner1.x, inner1.y, base_z - 1.f, ring_color});
                    const auto glow_out0 = point(a0, radius + glow_width);
                    const auto glow_out1 = point(a1, radius + glow_width);
                    AddWorldQuad(mesh, {outer0.x, outer0.y, base_z - 1.f, glow_color}, {glow_out0.x, glow_out0.y, base_z - 1.f, clear}, {glow_out1.x, glow_out1.y, base_z - 1.f, clear}, {outer1.x, outer1.y, base_z - 1.f, glow_color});
                }

            }
        }
        const auto add_ground_line = [&mesh](const float ax, const float ay, const float bx, const float by, const float z, const float thickness, const DWORD color) {
            const auto length = std::max(std::hypot(bx - ax, by - ay), 0.001f);
            const auto nx = -(by - ay) / length * thickness / 2.f;
            const auto ny = (bx - ax) / length * thickness / 2.f;
            AddWorldQuad(mesh, {ax + nx, ay + ny, z, color}, {bx + nx, by + ny, z, color}, {bx - nx, by - ny, z, color}, {ax - nx, ay - ny, z, color});
        };


        if (options.chevrons && options.chevron_spacing >= 40.f) {
            const auto spacing = options.chevron_spacing;
            const auto phase = std::fmod(seconds * options.flow_speed, spacing);
            const auto half = options.width * 1.15f;
            const auto chevron_length = options.width * 1.4f;
            const auto thickness = std::max(options.width * 0.42f, 3.f);
            const auto chevron_rgb = GwUi::Lerp(rgb | IM_COL32_A_MASK, IM_COL32(255, 255, 255, 255), 0.55f);
            for (float from_end = spacing - phase; total - from_end > 0.f; from_end += spacing) {
                const auto at = total - from_end;
                float x, y, z, dx, dy;
                if (!PointAt(at, x, y, z, dx, dy)) {
                    continue;
                }
                const auto chevron_color = PackD3D(chevron_rgb, 0.95f * opacity * Fade(at, total, truncated));
                const auto norm = std::max(std::hypot(dx, dy), 0.001f);
                dx /= norm;
                dy /= norm;
                const auto nx = -dy;
                const auto ny = dx;
                const auto zz = z - kLift - 1.f;
                const auto tip_x = x + dx * chevron_length;
                const auto tip_y = y + dy * chevron_length;
                const auto back_x = x - dx * chevron_length * 0.35f;
                const auto back_y = y - dy * chevron_length * 0.35f;
                add_ground_line(back_x + nx * half, back_y + ny * half, tip_x, tip_y, zz, thickness, chevron_color);
                add_ground_line(back_x - nx * half, back_y - ny * half, tip_x, tip_y, zz, thickness, chevron_color);
            }
        }

        if (mesh.empty()) {
            return;
        }

        if (!alpha_shader && FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(game_world_renderer_dotted_alpha_ps), &alpha_shader))) {
            return;
        }
        static bool logged_draw = false;
        if (!logged_draw) {
            logged_draw = true;
            Log::Log("navigation trail: drawing %zu 3D vertices", mesh.size());
        }
        const DeviceStateGuard guard(device);
        if (GameWorldCompositor::SetupPipeline(device, options.occlude, options.max_distance, options.fog)) {
            device->SetPixelShader(alpha_shader);
            constexpr BOOL dotted_off[1] = {FALSE};
            device->SetPixelShaderConstantB(0, dotted_off, 1);
            constexpr float tint[4] = {0.f, 0.f, 0.f, 1.f};
            device->SetPixelShaderConstantF(3, tint, 1);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(mesh.size() / 3), mesh.data(), sizeof(WorldVertex));
        }
        else {
            static bool logged = false;
            if (!logged) {
                logged = true;
                Log::Log("navigation trail: compositor pipeline unavailable, using the 2D trail");
            }
        }
    }
} // namespace

void NavigationTrail::Init()
{
    Settings::Register("Navigation Trail", &options);
    compositor_token = GameWorldCompositor::RegisterDraw(DrawInWorld3D);
}

void NavigationTrail::Shutdown()
{
    GameWorldCompositor::UnregisterDraw(compositor_token);
    compositor_token = 0;
    if (alpha_shader) {
        alpha_shader->Release();
        alpha_shader = nullptr;
    }
}

void NavigationTrail::Update(float)
{
    const auto state = Navigation::Snapshot();
    GameWorldCompositor::SetCallbacksActive(Navigation::GetOptions().show_in_world && state.has_destination && !state.route.empty() && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading);
    if (clock() - last_build < CLOCKS_PER_SEC / 12) {
        return;
    }
    last_build = clock();
    BuildSamples();
}

void NavigationTrail::Draw(IDirect3DDevice9*)
{
    if (compositor_token != 0 && GameWorldCompositor::IsActive()) {
        return; // drawn depth-tested by the world compositor
    }
    // the sample list is rebuilt on the game thread, so it stays locked while we draw from it
    std::scoped_lock lock(mutex);
    if (samples.size() < 2) {
        return;
    }
    const bool truncated = !reaches_goal;
    const auto projection = MakeProjection();
    if (!projection.ok) {
        return;
    }
    const auto draw_list = ImGui::GetBackgroundDrawList();
    const auto state = Navigation::Snapshot();
    ImU32 rgb = options.color.value & 0x00FFFFFFu;
    if (options.use_quest_color && state.is_quest) {
        rgb = GwUi::kGold & 0x00FFFFFFu;
    }
    const auto seconds = static_cast<float>(GetTickCount64() % 3600000) / 1000.f;
    const auto opacity = options.opacity * (0.93f + 0.07f * std::sin(seconds * 2.f));
    DrawRibbon(draw_list, projection, options.width * 3.4f, 0.f, options.glow, rgb, opacity, truncated);
    DrawRibbon(draw_list, projection, options.width, 0.55f, 1.f, rgb, opacity, truncated);
    DrawChevrons(draw_list, projection, rgb, opacity, truncated, seconds);
    if (!truncated) {
        DrawBeacon(draw_list, projection, rgb, opacity, seconds);
    }
}

void NavigationTrail::DrawCards()
{
    using namespace GwUi;
    BeginCard("Trail style", ICON_FA_ROUTE);
    ColorRow("Color", &options.color.value);
    SliderFloat("Width", &options.width, 6.f, 40.f, "%.0f gw");
    SliderFloat("Opacity", &options.opacity, 0.1f, 1.f);
    SliderFloat("Glow", &options.glow, 0.f, 1.f);
    SliderFloat("Fade in near you", &options.fade_near, 0.f, 800.f, "%.0f gw", "The line fades in over this distance so it does not clutter your feet.");
    SliderFloat("Draw up to", &options.trail_length, 500.f, 8000.f, "%.0f gw", "How far ahead the line is drawn.");
    Toggle("Hide behind terrain", &options.occlude, "Uses the game's depth buffer so the line disappears behind hills, walls and buildings.");
    SliderFloat("Maximum distance", &options.max_distance, 500.f, 12000.f, "%.0f gw", "How far away the line is still drawn.");
    SliderFloat("Distance fog", &options.fog, 0.f, 1.f, "%.2f", "How strongly the line fades out towards the maximum distance.");
    EndCard();

    BeginCard("Motion and beacon", ICON_FA_STAR);
    Toggle("Chevrons flowing towards the goal", &options.chevrons);
    if (options.chevrons) {
        SliderFloat("Space between chevrons", &options.chevron_spacing, 80.f, 500.f, "%.0f gw");
        SliderFloat("Flow speed", &options.flow_speed, 0.f, 800.f, "%.0f gw/s", "0 holds the chevrons still.");
    }
    Toggle("Beacon at the destination", &options.beacon, "A column of light and a ring on the ground where the line ends.");
    if (options.beacon) {
        SliderFloat("Beacon height", &options.beacon_height, 200.f, 2500.f, "%.0f gw");
    }
    EndCard();
}
