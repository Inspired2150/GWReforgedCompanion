#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "../core/DeviceStateGuard.h"
#include "../core/EncString.h"
#include "../core/GameWorldCompositor.h"
#include "../core/Prices.h"
#include "../core/Settings.h"
#include "../core/Shaders/game_world_renderer_dotted_alpha_ps.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "LootBeams.h"

namespace {
    LootBeams::Options options;

    constexpr float kTau = 6.2831853f;
    constexpr int kRound = 28;           // points around the ground circle
    constexpr float kCircle = 70.f;      // its radius, in game units
    constexpr float kStrike = 0.35f;     // seconds a new beam takes to come down

    struct Beam {
        float x = 0.f, y = 0.f, z = 0.f; // z grows downwards
        float ground[kRound] = {};       // the height of the ground around the circle
        ImU32 color = 0;
        bool dimmed = false;
        ULONGLONG born = 0;
        uint32_t seen = 0;
        std::wstring name; // as the game encodes it
    };

    struct Vertex {
        float x, y, z;
        DWORD color;
    };

    std::mutex mutex;
    std::unordered_map<uint32_t, Beam> beams; // by the item's agent
    uint32_t scan = 0;
    clock_t last_scan = 0;
    int token = 0;
    IDirect3DPixelShader9* shader = nullptr;

    // ---- which drops get one ----

    // The same marks the game keeps for an item's name colour
    ImU32 ColorFor(const GW::Item* item)
    {
        if (options.valuable && Prices::ForItem(item) >= static_cast<uint32_t>(std::max(options.valuable_price, 1))) {
            return options.valuable_color.value;
        }
        if (item->interaction & 0x10) {
            return options.green ? options.green_color.value : 0;
        }
        if (item->interaction & 0x20000) {
            return options.gold ? options.gold_color.value : 0;
        }
        if (item->interaction & 0x400000) {
            return options.purple ? options.purple_color.value : 0;
        }
        if (item->single_item_name && item->single_item_name[0] == 0xA3F) {
            return options.blue ? options.blue_color.value : 0;
        }
        return options.white ? options.white_color.value : 0;
    }

    void Scan()
    {
        const auto agents = GW::Agents::GetAgentArray();
        const auto me = GW::Agents::GetControlledCharacterId();
        std::scoped_lock lock(mutex);
        scan++;
        if (agents) {
            for (const auto agent : *agents) {
                const auto drop = agent ? agent->GetAsAgentItem() : nullptr;
                if (!drop) {
                    continue;
                }
                const bool mine = !drop->owner || drop->owner == me;
                const auto item = GW::Items::GetItemById(drop->item_id);
                if (!item || (!mine && !options.others)) {
                    continue;
                }
                const auto color = ColorFor(item);
                if (!color) {
                    continue;
                }
                auto& beam = beams[drop->agent_id];
                if (!beam.born || beam.x != drop->pos.x || beam.y != drop->pos.y) {
                    beam.born = GetTickCount64();
                    beam.x = drop->pos.x;
                    beam.y = drop->pos.y;
                    beam.z = drop->z;
                    // lay the circle on the ground, so that it does not sink into a slope
                    for (int i = 0; i < kRound; i++) {
                        const auto angle = kTau * static_cast<float>(i) / kRound;
                        GW::GamePos at{beam.x + std::cos(angle) * kCircle, beam.y + std::sin(angle) * kCircle, drop->pos.zplane};
                        const auto height = GW::Map::QueryAltitude(&at);
                        beam.ground[i] = std::isfinite(height) && height != 0.f && std::abs(height - beam.z) < 80.f ? height : beam.z;
                    }
                }
                if (const auto name = item->single_item_name && *item->single_item_name ? item->single_item_name : item->name_enc) {
                    beam.name = name;
                }
                beam.color = color;
                beam.dimmed = !mine;
                beam.seen = scan;
            }
        }
        std::erase_if(beams, [](const auto& entry) { return entry.second.seen != scan; });
    }

    // ---- drawing ----

    DWORD Pack(const ImU32 color, const float alpha, const float whiten = 0.f)
    {
        const auto channel = [&](const int shift) {
            const auto value = static_cast<float>((color >> shift) & 0xFF);
            return static_cast<DWORD>(value + (255.f - value) * whiten);
        };
        return D3DCOLOR_ARGB(static_cast<DWORD>(std::clamp(alpha, 0.f, 1.f) * 255.f), channel(IM_COL32_R_SHIFT), channel(IM_COL32_G_SHIFT), channel(IM_COL32_B_SHIFT));
    }

    void Quad(std::vector<Vertex>& mesh, const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d)
    {
        mesh.insert(mesh.end(), {a, b, c, a, c, d});
    }

    // An upright sheet of light facing the camera: brightest down the middle, soft at the sides, thinning out at the top,
    // with pulses of brightness running up it
    void Pillar(std::vector<Vertex>& mesh, const Beam& beam, const float right_x, const float right_y, const float half, const float bottom, const float top, const float strength, const float whiten, const float seconds,
                const float shimmer)
    {
        constexpr int rows = 24;
        constexpr float across[] = {-1.f, -0.55f, -0.22f, 0.f, 0.22f, 0.55f, 1.f};
        constexpr float profile[] = {0.f, 0.16f, 0.62f, 1.f, 0.62f, 0.16f, 0.f};
        constexpr int columns = static_cast<int>(std::size(across));
        const auto height = top - bottom;
        Vertex previous[columns];
        for (int row = 0; row <= rows; row++) {
            const auto t = static_cast<float>(row) / rows;
            const auto up = bottom + height * t;
            const auto wave = 1.f + shimmer * (0.6f * std::sin(t * 19.f - seconds * 7.f + beam.x) + 0.4f * std::sin(t * 43.f - seconds * 12.f + beam.y));
            const auto fade = std::pow(1.f - t, 1.4f) * std::min(1.f, 0.45f + t * 14.f) * wave;
            const auto spread = half * (1.f + 0.9f * std::pow(1.f - t, 6.f)); // flares where it meets the ground
            Vertex current[columns];
            for (int column = 0; column < columns; column++) {
                current[column] = {beam.x + right_x * spread * across[column], beam.y + right_y * spread * across[column], beam.z - up, Pack(beam.color, strength * profile[column] * fade, whiten * profile[column])};
                if (row && column) {
                    Quad(mesh, previous[column - 1], previous[column], current[column], current[column - 1]);
                }
            }
            std::ranges::copy(current, previous);
        }
    }

    // A point on the ground circle, at a share of its radius
    Vertex OnGround(const Beam& beam, const float angle, const float share, const DWORD color)
    {
        const auto index = angle / kTau * kRound;
        const auto low = static_cast<int>(std::floor(index));
        const auto t = index - static_cast<float>(low);
        const auto a = beam.ground[((low % kRound) + kRound) % kRound];
        const auto b = beam.ground[(((low + 1) % kRound) + kRound) % kRound];
        const auto height = beam.z + ((a + (b - a) * t) - beam.z) * share;
        return {beam.x + std::cos(angle) * kCircle * share, beam.y + std::sin(angle) * kCircle * share, height - 5.f, color};
    }

    // A ring on the ground between two shares of the radius, with its own colour at each edge
    void Band(std::vector<Vertex>& mesh, const Beam& beam, const float inner, const float outer, const DWORD inner_color, const DWORD outer_color)
    {
        for (int i = 0; i < kRound; i++) {
            const auto a = kTau * static_cast<float>(i) / kRound;
            const auto b = kTau * static_cast<float>(i + 1) / kRound;
            Quad(mesh, OnGround(beam, a, inner, inner_color), OnGround(beam, a, outer, outer_color), OnGround(beam, b, outer, outer_color), OnGround(beam, b, inner, inner_color));
        }
    }

    void Ground(std::vector<Vertex>& mesh, const Beam& beam, const float strength, const float seconds)
    {
        const auto breathe = 0.9f + 0.1f * std::sin(seconds * 3.f + beam.x);
        // the pool of light
        Band(mesh, beam, 0.f, 0.3f, Pack(beam.color, 0.75f * strength * breathe, 0.5f), Pack(beam.color, 0.42f * strength * breathe, 0.1f));
        Band(mesh, beam, 0.3f, 0.85f, Pack(beam.color, 0.42f * strength * breathe, 0.1f), Pack(beam.color, 0.f));
        // a thin ring that keeps spreading outwards
        const auto out = std::fmod(seconds * 0.55f + beam.y * 0.001f, 1.f);
        const auto radius = 0.25f + 0.75f * out;
        const auto glow = Pack(beam.color, 0.8f * strength * (1.f - out), 0.25f);
        Band(mesh, beam, radius - 0.09f, radius, Pack(beam.color, 0.f), glow);
        Band(mesh, beam, radius, radius + 0.03f, glow, Pack(beam.color, 0.f));
        if (!options.ground_rays) {
            return;
        }
        // rays turning slowly, long and short by turns
        for (int i = 0; i < 8; i++) {
            const auto angle = seconds * 0.45f + kTau * static_cast<float>(i) / 8.f;
            const auto length = i % 2 ? 0.7f : 1.15f;
            const auto width = 0.13f;
            const auto middle = Pack(beam.color, 0.55f * strength, 0.35f);
            const auto clear = Pack(beam.color, 0.f);
            const auto root = OnGround(beam, angle, 0.12f, middle);
            const auto tip = OnGround(beam, angle, length, clear);
            mesh.insert(mesh.end(), {OnGround(beam, angle - width, 0.28f, clear), root, tip, root, OnGround(beam, angle + width, 0.28f, clear), tip});
        }
    }

    // Motes drifting up around the beam. Where each one is follows from the clock, so none has to be remembered
    void Sparks(std::vector<Vertex>& mesh, const Beam& beam, const float right_x, const float right_y, const float strength, const float seconds)
    {
        for (int i = 0; i < 14; i++) {
            const auto seed = std::fmod(static_cast<float>(i) * 0.618034f + beam.x * 0.0137f, 1.f);
            const auto life = std::fmod(seconds * (0.28f + 0.22f * std::abs(seed)) + std::abs(seed) * 7.f, 1.f);
            const auto angle = std::abs(seed) * kTau * 3.f + seconds * 0.9f;
            const auto away = (14.f + 46.f * std::fmod(std::abs(seed) * 13.f, 1.f)) * options.width;
            const auto size = (3.f + 4.f * std::fmod(std::abs(seed) * 29.f, 1.f)) * (1.f - life * 0.6f);
            const auto x = beam.x + std::cos(angle) * away;
            const auto y = beam.y + std::sin(angle) * away;
            const auto z = beam.z - 8.f - life * options.height * 0.45f;
            const auto bright = Pack(beam.color, strength * std::sin(life * 3.14159f), 0.65f);
            const auto clear = Pack(beam.color, 0.f);
            const Vertex centre{x, y, z, bright};
            const Vertex up{x, y, z - size * 2.2f, clear};
            const Vertex down{x, y, z + size * 2.2f, clear};
            const Vertex left{x - right_x * size, y - right_y * size, z, clear};
            const Vertex right{x + right_x * size, y + right_y * size, z, clear};
            mesh.insert(mesh.end(), {centre, up, right, centre, right, down, centre, down, left, centre, left, up});
        }
    }

    void DrawInWorld(IDirect3DDevice9* device)
    {
        if (!device || !options.visible || GW::Map::GetInstanceType() != GW::Constants::InstanceType::Explorable) {
            return;
        }
        const auto camera = GW::CameraMgr::GetCamera();
        if (!camera) {
            return;
        }
        float right_x = 1.f, right_y = 0.f;
        const auto forward_x = camera->look_at_target.x - camera->position.x;
        const auto forward_y = camera->look_at_target.y - camera->position.y;
        if (const auto length = std::hypot(forward_x, forward_y); length > 0.001f) {
            right_x = forward_y / length;
            right_y = -forward_x / length;
        }

        std::vector<Vertex> solid, light;
        const auto now = GetTickCount64();
        const auto seconds = static_cast<float>(now % 3600000) / 1000.f;
        {
            std::scoped_lock lock(mutex);
            for (const auto& [id, beam] : beams) {
                if (std::hypot(beam.x - camera->look_at_target.x, beam.y - camera->look_at_target.y) > GW::Constants::Range::Compass) {
                    continue;
                }
                const auto strength = options.brightness * (beam.dimmed ? 0.35f : 1.f);
                // a new beam comes down out of the sky and lands with a flash
                const auto age = static_cast<float>(now - beam.born) / 1000.f;
                const auto landed = std::min(1.f, age / kStrike);
                const auto bottom = options.height * (1.f - landed * landed);
                const auto flash = age > kStrike ? std::max(0.f, 1.f - (age - kStrike) / 0.5f) : 0.f;
                const auto wide = options.width * (1.f + 1.6f * flash);

                // a body of colour that holds up against bright ground, then light added on top of it
                Pillar(solid, beam, right_x, right_y, 15.f * wide, bottom, options.height, 0.7f * strength, 0.05f, seconds, 0.08f);
                Pillar(light, beam, right_x, right_y, 46.f * wide, bottom, options.height * 0.9f, 0.4f * strength * (1.f + flash), 0.f, seconds, 0.22f);
                Pillar(light, beam, right_x, right_y, 7.f * wide, bottom, options.height * 1.12f, 0.95f * strength, 0.7f, seconds, 0.18f);
                if (landed >= 1.f) {
                    Ground(light, beam, strength * (1.f + flash), seconds);
                    if (options.sparks) {
                        Sparks(light, beam, right_x, right_y, strength, seconds);
                    }
                }
            }
        }
        if (light.empty() && solid.empty()) {
            return;
        }
        if (!shader && FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(game_world_renderer_dotted_alpha_ps), &shader))) {
            return;
        }
        const DeviceStateGuard guard(device);
        if (!GameWorldCompositor::SetupPipeline(device, true, 1e9f, 0.f)) {
            return;
        }
        device->SetPixelShader(shader);
        constexpr BOOL dotted_off[1] = {FALSE};
        device->SetPixelShaderConstantB(0, dotted_off, 1);
        constexpr float tint[4] = {0.f, 0.f, 0.f, 1.f};
        device->SetPixelShaderConstantF(3, tint, 1);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        if (!solid.empty()) {
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(solid.size() / 3), solid.data(), sizeof(Vertex));
        }
        if (!light.empty()) {
            device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(light.size() / 3), light.data(), sizeof(Vertex));
        }
    }
} // namespace

std::string LootBeams::DrawOnMap(ImDrawList* draw_list, const std::function<ImVec2(float, float)>& to_screen, const ImVec2& min, const ImVec2& max, const float size, ImVec2* found)
{
    static uint32_t named = 0; // the drop whose name has been asked for
    static std::unique_ptr<EncString> name;
    std::string under_mouse;
    if (!options.on_maps) {
        return under_mouse;
    }
    const auto mouse = ImGui::GetMousePos();
    const auto now = GetTickCount64();
    const auto half = size / 2.f;
    std::scoped_lock lock(mutex);
    for (const auto& [id, beam] : beams) {
        const auto at = to_screen(beam.x, beam.y);
        if (at.x < min.x || at.x > max.x || at.y < min.y || at.y > max.y) {
            continue;
        }
        const auto strength = beam.dimmed ? 0.45f : 1.f;
        const auto tint = [&](const float alpha, const float whiten = 0.f) {
            const auto channel = [&](const int shift) {
                const auto value = static_cast<float>((beam.color >> shift) & 0xFF);
                return static_cast<int>(value + (255.f - value) * whiten);
            };
            return IM_COL32(channel(IM_COL32_R_SHIFT), channel(IM_COL32_G_SHIFT), channel(IM_COL32_B_SHIFT), static_cast<int>(alpha * strength * 255.f));
        };
        const auto pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now % 100000) / 1000.f * 4.f + beam.x);
        draw_list->AddCircleFilled(at, half * (1.1f + 0.2f * pulse), tint(0.2f));
        draw_list->AddCircleFilled(at, half * 0.75f, tint(0.28f));
        // a gem: dark edge, the colour, and a bright facet
        const auto diamond = [&](const float radius, const ImU32 color) { draw_list->AddQuadFilled({at.x, at.y - radius}, {at.x + radius * 0.78f, at.y}, {at.x, at.y + radius}, {at.x - radius * 0.78f, at.y}, color); };
        diamond(half * 0.82f, IM_COL32(8, 6, 4, static_cast<int>(230.f * strength)));
        diamond(half * 0.64f, tint(1.f));
        diamond(half * 0.28f, tint(1.f, 0.7f));
        // a fresh drop calls attention to itself
        if (const auto age = static_cast<float>(now - beam.born) / 1000.f; age < 1.2f) {
            draw_list->AddCircle(at, half * (1.f + age * 1.8f), tint(1.f - age / 1.2f, 0.3f), 0, 2.f);
        }
        if ((mouse.x - at.x) * (mouse.x - at.x) + (mouse.y - at.y) * (mouse.y - at.y) <= half * half && !beam.name.empty()) {
            if (named != id || !name) {
                named = id;
                name = std::make_unique<EncString>(beam.name.c_str());
            }
            under_mouse = name->string();
            if (found) {
                *found = at;
            }
        }
    }
    return under_mouse;
}

void LootBeams::Init()
{
    Settings::Register("Loot Beams", &options);
    CompanionWindow::RegisterPage("Loot Beams", ICON_FA_STAR, "Pillars of light over drops worth picking up", [this] { DrawPage(); }, 19.f);
    token = GameWorldCompositor::RegisterDraw(DrawInWorld);
}

void LootBeams::Suspend()
{
    GameWorldCompositor::SetActive(token, false);
}

void LootBeams::Update(float)
{
    const bool wanted = (options.visible || options.on_maps) && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable;
    if (!wanted) {
        std::scoped_lock lock(mutex);
        beams.clear();
    }
    else if (clock() - last_scan > CLOCKS_PER_SEC / 5) {
        last_scan = clock();
        if (options.valuable) {
            Prices::Update();
        }
        Scan();
    }
    std::scoped_lock lock(mutex);
    GameWorldCompositor::SetActive(token, wanted && options.visible && !beams.empty());
}

void LootBeams::Shutdown()
{
    GameWorldCompositor::UnregisterDraw(token);
    token = 0;
    std::scoped_lock lock(mutex);
    beams.clear();
    if (shader) {
        shader->Release();
        shader = nullptr;
    }
}

void LootBeams::DrawPage()
{
    using namespace GwUi;
    BeginCard("Loot beams", ICON_FA_STAR);
    Toggle("Show loot beams", &options.visible, "Over drops in explorable areas that are yours or anyone's to take.");
    Toggle("On the minimap and mission map", &options.on_maps, "A glowing diamond in the same colour. Point at it for the name.");
    Toggle("Drops reserved for others", &options.others, "Drawn faint.");
    EndCard();

    BeginCard("Which drops", ICON_FA_GEM);
    const auto quality = [](const char* label, bool* on, Colors::SettingColor& color) {
        Toggle(label, on);
        if (*on) {
            ColorRow(std::format("{} colour", label).c_str(), &color.value);
        }
    };
    quality("Gold items", &options.gold, options.gold_color);
    quality("Green items", &options.green, options.green_color);
    quality("Purple items", &options.purple, options.purple_color);
    quality("Blue items", &options.blue, options.blue_color);
    quality("White items", &options.white, options.white_color);
    quality("Valuables by price", &options.valuable, options.valuable_color);
    if (options.valuable) {
        SliderInt("Worth at least", &options.valuable_price, 100, 20000, "%d g", "What the trader pays: materials such as ectoplasm, runes, dyes.");
    }
    EndCard();

    BeginCard("Look", ICON_FA_PALETTE);
    SliderFloat("Height", &options.height, 200.f, 1500.f, "%.0f gw");
    SliderFloat("Width", &options.width, 0.4f, 2.5f, "%.2f");
    SliderFloat("Brightness", &options.brightness, 0.2f, 1.5f, "%.2f");
    Toggle("Rays on the ground", &options.ground_rays);
    Toggle("Rising sparks", &options.sparks);
    EndCard();
}
