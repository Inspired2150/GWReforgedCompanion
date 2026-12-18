#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Maps.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "TravelWheel.h"

namespace {
    using GW::Constants::MapID;

    TravelWheel::Options options;

    constexpr float kTau = 6.2831853f;
    constexpr ULONGLONG kHoldBeforeShowing = 70; // ms, so that a stray tap does not flash the wheel
    // measured at 1080p
    constexpr float kRadius = 215.f;
    constexpr float kHub = 74.f;
    constexpr float kDeadZone = 52.f;

    bool held = false;
    ULONGLONG held_since = 0;
    ULONGLONG shown_until = 0; // while set, the wheel stays open by itself and goes nowhere, for a screenshot
    ImVec2 centre{};
    bool placed = false;
    int chosen = -1;
    float glow[TravelWheel::MOST] = {};
    bool waiting_for_key = false;
    char filter[48] = {};

    const std::array default_places = {
        MapID::Embark_Beach,          MapID::Eye_of_the_North_outpost, MapID::Kamadan_Jewel_of_Istan_outpost, MapID::Kaineng_Center_outpost,
        MapID::Lions_Arch_outpost,    MapID::Great_Temple_of_Balthazar_outpost, MapID::Droknars_Forge_outpost, MapID::Ascalon_City_outpost,
    };

    bool Unlocked(const uint32_t map)
    {
        return GW::Map::GetIsMapUnlocked(static_cast<MapID>(map));
    }

    // the places that are on the wheel right now
    std::vector<uint32_t> OnWheel()
    {
        std::vector<uint32_t> out;
        for (const auto map : options.places) {
            if (out.size() < TravelWheel::MOST && Unlocked(map)) {
                out.push_back(map);
            }
        }
        return out;
    }

    bool IsOutpost(const GW::AreaInfo* area)
    {
        if (!area) {
            return false;
        }
        switch (area->type) {
            case GW::RegionType::Outpost:
            case GW::RegionType::MissionOutpost:
            case GW::RegionType::City:
            case GW::RegionType::Marketplace:
            case GW::RegionType::HeroBattleOutpost:
            case GW::RegionType::Challenge:
                return true;
            default:
                return false;
        }
    }

    void Close()
    {
        held = false;
        placed = false;
        shown_until = 0;
        chosen = -1;
        std::ranges::fill(glow, 0.f);
    }

    void Travel()
    {
        const auto places = OnWheel();
        if (chosen >= 0 && chosen < static_cast<int>(places.size())) {
            const auto map = static_cast<MapID>(places[chosen]);
            if (map != GW::Map::GetMapID() || GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost) {
                GW::GameThread::Enqueue([map] { GW::Map::Travel(map); });
            }
        }
        Close();
    }

    std::string KeyName(const uint32_t key)
    {
        wchar_t name[48] = {};
        const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
        if (!scan || !GetKeyNameTextW(static_cast<LONG>(scan << 16), name, std::size(name))) {
            return std::format("key {}", key);
        }
        char utf8[96] = {};
        WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
        return utf8;
    }

    IDirect3DTexture9* Art(const char* name)
    {
        const auto texture = Textures::FromAsset(std::format("gw2/travel/{}.png", name));
        return texture ? *texture : nullptr;
    }

    // a texture about a point, turned
    void Turned(ImDrawList* draw_list, IDirect3DTexture9* texture, const ImVec2& at, const float half, const float angle, const ImU32 tint)
    {
        if (!texture) {
            return;
        }
        const auto c = std::cos(angle) * half;
        const auto s = std::sin(angle) * half;
        const ImVec2 a{at.x - c + s, at.y - s - c}, b{at.x + c + s, at.y + s - c}, d{at.x - c - s, at.y - s + c}, e{at.x + c - s, at.y + s + c};
        draw_list->AddImageQuad(texture, a, b, e, d, {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}, tint);
    }

    // centred lettering with a dark edge; long names go on two lines. Returns the height used
    float Lettering(ImDrawList* draw_list, const ImVec2& top, const float size, const ImU32 color, const std::string& text, const float widest, const float alpha)
    {
        const auto font = Fonts::Quest();
        std::vector<std::string> lines{text};
        if (font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str()).x > widest) {
            // break at the space nearest the middle
            size_t best = std::string::npos;
            for (auto at = text.find(' '); at != std::string::npos; at = text.find(' ', at + 1)) {
                if (best == std::string::npos || std::abs(static_cast<int>(at) - static_cast<int>(text.size() / 2)) < std::abs(static_cast<int>(best) - static_cast<int>(text.size() / 2))) {
                    best = at;
                }
            }
            if (best != std::string::npos) {
                lines = {text.substr(0, best), text.substr(best + 1)};
            }
        }
        float y = top.y;
        const auto shadow = IM_COL32(0, 0, 0, static_cast<int>(170.f * alpha));
        const auto fill = (color & 0x00FFFFFFu) | (static_cast<ImU32>(static_cast<float>(color >> IM_COL32_A_SHIFT) * alpha) << IM_COL32_A_SHIFT);
        for (const auto& line : lines) {
            const auto width = font->CalcTextSizeA(size, FLT_MAX, 0.f, line.c_str()).x;
            const ImVec2 at{std::floor(top.x - width / 2.f), std::floor(y)};
            for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 2.f)}) {
                draw_list->AddText(font, size, {at.x + offset.x, at.y + offset.y}, shadow, line.c_str());
            }
            draw_list->AddText(font, size, at, fill, line.c_str());
            y += size * 0.98f;
        }
        return y - top.y;
    }

    // a slice of the wheel, shaded from the hub outwards
    void Wedge(ImDrawList* draw_list, const ImVec2& at, const float inner, const float outer, const float from, const float to, const ImU32 near_hub, const ImU32 rim)
    {
        constexpr int steps = 14;
        const auto uv = draw_list->_Data->TexUvWhitePixel;
        draw_list->PrimReserve(steps * 6, (steps + 1) * 2);
        const auto base = draw_list->_VtxCurrentIdx;
        for (int i = 0; i <= steps; i++) {
            const auto angle = from + (to - from) * static_cast<float>(i) / steps - kTau / 4.f;
            const ImVec2 way{std::cos(angle), std::sin(angle)};
            draw_list->PrimWriteVtx({at.x + way.x * inner, at.y + way.y * inner}, uv, near_hub);
            draw_list->PrimWriteVtx({at.x + way.x * outer, at.y + way.y * outer}, uv, rim);
        }
        for (int i = 0; i < steps; i++) {
            const auto first = base + static_cast<unsigned>(i) * 2;
            for (const auto index : {first, first + 1, first + 3, first, first + 3, first + 2}) {
                draw_list->PrimWriteIdx(static_cast<ImDrawIdx>(index));
            }
        }
    }
} // namespace

void TravelWheel::Init()
{
    for (const auto map : default_places) {
        options.places.push_back(static_cast<uint32_t>(map));
    }
    Settings::Register("Fast Travel", &options);
    CompanionWindow::RegisterPage("Fast Travel", ICON_FA_MAP_MARKER_ALT, "A wheel of places to travel to", [this] { DrawPage(); }, 21.f);
}

void TravelWheel::Shutdown()
{
    Close();
}

bool TravelWheel::WndProc(const UINT message, const WPARAM wparam, const LPARAM lparam)
{
    const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
    if (waiting_for_key && down) {
        waiting_for_key = false;
        if (wparam != VK_ESCAPE) {
            options.key = static_cast<uint32_t>(wparam);
        }
        return true;
    }
    if (shown_until) {
        // held open for a screenshot: only escape ends it early, and a screenshot tool taking the focus does not
        if (down && wparam == VK_ESCAPE) {
            Close();
            return true;
        }
        return false;
    }
    if (message == WM_KILLFOCUS) {
        Close();
        return false;
    }
    if (held) {
        if (up && wparam == options.key) {
            Travel();
            return true;
        }
        if (down && wparam == options.key) {
            return true; // the key repeating
        }
        // escape or the right button call it off
        if ((down && wparam == VK_ESCAPE) || message == WM_RBUTTONDOWN) {
            Close();
            return true;
        }
        return false;
    }
    if (!options.enabled || !down || wparam != options.key || (lparam & 0x40000000)) {
        return false;
    }
    if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0 || GetKeyState(VK_SHIFT) < 0) {
        return false;
    }
    if (GW::Chat::GetIsTyping() || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading || GW::Map::GetIsInCinematic()) {
        return false;
    }
    held = true;
    placed = false;
    held_since = GetTickCount64();
    chosen = -1;
    return true;
}

void TravelWheel::Draw(IDirect3DDevice9*)
{
    if (!held) {
        return;
    }
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        Close();
        return;
    }
    if (shown_until && GetTickCount64() > shown_until) {
        Close();
        return;
    }
    // (held_since lies a little ahead while the companion window gets out of the way)
    if (GetTickCount64() < held_since + kHoldBeforeShowing) {
        return;
    }
    const auto shown_for = GetTickCount64() - held_since;
    const auto& io = ImGui::GetIO();
    const auto display = io.DisplaySize;
    const auto unit = display.y / 1080.f * options.size;
    const auto mouse = ImGui::GetMousePos();
    if (!placed) {
        placed = true;
        const auto reach = (kRadius + 60.f) * unit;
        const bool known = !shown_until && mouse.x >= 0.f && mouse.y >= 0.f && mouse.x <= display.x && mouse.y <= display.y;
        centre = known ? ImVec2{std::clamp(mouse.x, std::min(reach, display.x / 2.f), std::max(display.x - reach, display.x / 2.f)),
                                std::clamp(mouse.y, std::min(reach, display.y / 2.f), std::max(display.y - reach, display.y / 2.f))}
                       : ImVec2{display.x / 2.f, display.y / 2.f};
    }
    ImGui::SetNextFrameWantCaptureMouse(true);

    // opening: it swells out of nothing quickly
    const auto opened = std::min(1.f, static_cast<float>(shown_for - kHoldBeforeShowing) / 130.f);
    const auto alpha = opened;
    const auto grow = 0.82f + 0.18f * (1.f - (1.f - opened) * (1.f - opened));
    const auto scale = unit * grow;
    const auto radius = kRadius * scale;
    const auto seconds = static_cast<float>(GetTickCount64() % 3600000) / 1000.f;
    const auto draw_list = ImGui::GetForegroundDrawList();
    const auto fade = [alpha](const int r, const int g, const int b, const int a) { return IM_COL32(r, g, b, static_cast<int>(static_cast<float>(a) * alpha)); };

    const auto places = OnWheel();
    const auto count = static_cast<int>(places.size());
    const auto slice = count ? kTau / static_cast<float>(count) : kTau;
    const auto dx = mouse.x - centre.x;
    const auto dy = mouse.y - centre.y;
    const auto away = std::hypot(dx, dy);
    chosen = -1;
    // angles run clockwise from straight up
    const auto pointing = std::fmod(std::atan2(dx, -dy) + kTau, kTau);
    if (count && away > kDeadZone * unit) {
        chosen = static_cast<int>(std::fmod(pointing + slice / 2.f, kTau) / slice) % count;
    }

    if (options.dim) {
        draw_list->AddRectFilled({0.f, 0.f}, display, fade(0, 0, 0, 70));
    }
    // the dark behind it: a soft disc under a slowly turning ink blot
    for (int i = 0; i < 10; i++) {
        draw_list->AddCircleFilled(centre, radius * (1.22f - 0.05f * static_cast<float>(i)), fade(10, 8, 7, 22), 72);
    }
    Turned(draw_list, Art("blot"), centre, radius * 1.55f, seconds * 0.03f, fade(255, 255, 255, 170));
    Turned(draw_list, Art("ring"), centre, radius * 1.13f, -seconds * 0.05f, fade(206, 178, 122, 150));
    draw_list->AddCircle(centre, radius, fade(214, 180, 108, 90), 96, 1.2f * scale);

    for (int i = 0; i < count; i++) {
        const auto middle = slice * static_cast<float>(i);
        glow[i] += ((i == chosen ? 1.f : 0.f) - glow[i]) * std::min(1.f, io.DeltaTime * 16.f);
        const auto lit = glow[i];
        if (lit > 0.01f) {
            const auto outer = radius * (1.f + 0.05f * lit);
            Wedge(draw_list, centre, kHub * scale, outer, middle - slice / 2.f + 0.012f, middle + slice / 2.f - 0.012f, fade(255, 196, 90, static_cast<int>(20.f * lit)), fade(255, 188, 70, static_cast<int>(115.f * lit)));
            draw_list->PathArcTo(centre, outer, middle - slice / 2.f - kTau / 4.f + 0.02f, middle + slice / 2.f - kTau / 4.f - 0.02f, 32);
            draw_list->PathStroke(fade(255, 220, 140, static_cast<int>(255.f * lit)), ImDrawFlags_None, 3.f * scale);
        }
        // the line between two slices
        const auto edge = middle + slice / 2.f - kTau / 4.f;
        const ImVec2 way{std::cos(edge), std::sin(edge)};
        draw_list->AddLine({centre.x + way.x * kHub * 1.15f * scale, centre.y + way.y * kHub * 1.15f * scale}, {centre.x + way.x * radius * 0.97f, centre.y + way.y * radius * 0.97f}, fade(220, 192, 132, 55), 1.f);

        const auto map = static_cast<MapID>(places[i]);
        const bool here = map == GW::Map::GetMapID() && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
        const auto angle = middle - kTau / 4.f;
        const auto reach = radius * (0.67f + 0.03f * lit);
        const ImVec2 at{centre.x + std::cos(angle) * reach, centre.y + std::sin(angle) * reach};
        const auto half = (19.f + 8.f * lit) * scale;
        const ImVec2 icon_at{at.x, at.y - 14.f * scale};
        if (lit > 0.01f) {
            for (int ring = 0; ring < 6; ring++) {
                draw_list->AddCircleFilled(icon_at, half * (0.9f + 0.18f * static_cast<float>(ring)), fade(120, 225, 255, static_cast<int>(14.f * lit)), 32);
            }
        }
        if (const auto waypoint = Art("waypoint")) {
            const auto light = here ? 120 : static_cast<int>(215.f + 40.f * lit);
            draw_list->AddImage(waypoint, {icon_at.x - half, icon_at.y - half}, {icon_at.x + half, icon_at.y + half}, {0.f, 0.f}, {1.f, 1.f}, fade(light, light, light, 255));
        }
        else {
            draw_list->AddCircleFilled(icon_at, half * 0.6f, fade(110, 210, 240, 255));
        }
        const auto& name = GameData::MapName(map)->string();
        const auto text = (TextSizes::travelPlace + 1.5f * lit) * scale;
        const auto widest = std::min(150.f * scale, reach * slice * 0.95f);
        const auto color = here ? IM_COL32(150, 146, 136, 255) : lit > 0.5f ? IM_COL32(255, 220, 130, 255) : IM_COL32(236, 232, 222, 255);
        const auto used = Lettering(draw_list, {at.x, at.y + 9.f * scale + 5.f * scale * lit}, text, color, name, widest, alpha);
        if (here) {
            Lettering(draw_list, {at.x, at.y + 11.f * scale + used}, TextSizes::travelHint * scale, IM_COL32(150, 146, 136, 255), "you are here", widest, alpha);
        }
    }

    // the hub: a dark centre in a gold ring, with an arrow towards where the mouse is
    draw_list->AddCircleFilled(centre, kHub * scale, fade(14, 11, 9, 240), 64);
    Turned(draw_list, Art("hub"), centre, kHub * 1.55f * scale, seconds * 0.12f, fade(255, 226, 160, 255));
    draw_list->AddCircle(centre, kHub * 0.9f * scale, fade(214, 180, 108, 120), 64, 1.f);
    if (chosen >= 0) {
        const auto angle = pointing - kTau / 4.f;
        const ImVec2 way{std::cos(angle), std::sin(angle)};
        const ImVec2 side{-way.y, way.x};
        const ImVec2 tip{centre.x + way.x * (kHub + 20.f) * scale, centre.y + way.y * (kHub + 20.f) * scale};
        const ImVec2 base{centre.x + way.x * (kHub + 3.f) * scale, centre.y + way.y * (kHub + 3.f) * scale};
        draw_list->AddTriangleFilled(tip, {base.x + side.x * 9.f * scale, base.y + side.y * 9.f * scale}, {base.x - side.x * 9.f * scale, base.y - side.y * 9.f * scale}, fade(255, 220, 130, 255));
    }
    if (chosen >= 0) {
        const auto& name = GameData::MapName(static_cast<MapID>(places[chosen]))->string();
        const auto used = Lettering(draw_list, {centre.x, centre.y - 24.f * scale}, TextSizes::travelTitle * scale, IM_COL32(255, 220, 130, 255), name, kHub * 1.55f * scale, alpha);
        Lettering(draw_list, {centre.x, centre.y - 18.f * scale + used}, TextSizes::travelHint * scale, IM_COL32(196, 190, 176, 255), "release to travel", kHub * 1.6f * scale, alpha);
    }
    else {
        Lettering(draw_list, {centre.x, centre.y - 10.f * scale}, TextSizes::travelTitle * scale, IM_COL32(236, 232, 222, 255), count ? "Fast Travel" : "Nowhere yet", kHub * 1.7f * scale, alpha);
    }
}

void TravelWheel::DrawPage()
{
    using namespace GwUi;
    BeginCard("Fast travel", ICON_FA_MAP_MARKER_ALT);
    Toggle("Travel wheel", &options.enabled, "Hold the key, move towards a place, let go. Esc or the right button call it off.");
    if (Button(waiting_for_key ? "Press a key..." : std::format("Key: {}  (change)", KeyName(options.key)).c_str())) {
        waiting_for_key = true;
    }
    SliderFloat("Size", &options.size, 0.6f, 1.6f, "%.2f");
    Toggle("Darken the screen while it is open", &options.dim);
    if (Button("Hold it open for 20 seconds")) {
        CompanionWindow::Close();
        Close();
        held = true;
        held_since = GetTickCount64() + 400;
        shown_until = GetTickCount64() + 20000;
    }
    Note("Shows the wheel in the middle of the screen, for a screenshot or to try a size. Point at a place to light it up; nothing travels. Esc ends it.");
    EndCard();

    BeginCard("Places on the wheel", ICON_FA_LIST);
    Note("Clockwise from the top. Places you have not discovered stay off the wheel.");
    int move = -1, by = 0, remove = -1;
    for (int i = 0; i < static_cast<int>(options.places.size()); i++) {
        const auto map = options.places[i];
        ImGui::PushID(i);
        if (ImGui::SmallButton(ICON_FA_ARROW_UP)) {
            move = i;
            by = -1;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(ICON_FA_ARROW_DOWN)) {
            move = i;
            by = 1;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(ICON_FA_TIMES)) {
            remove = i;
        }
        ImGui::SameLine();
        const auto& name = GameData::MapName(static_cast<MapID>(map))->string();
        if (Unlocked(map)) {
            ImGui::TextUnformatted(name.c_str());
        }
        else {
            ImGui::TextDisabled("%s  (not discovered)", name.c_str());
        }
        ImGui::PopID();
    }
    if (move >= 0 && move + by >= 0 && move + by < static_cast<int>(options.places.size())) {
        std::swap(options.places[move], options.places[move + by]);
    }
    if (remove >= 0) {
        options.places.erase(options.places.begin() + remove);
    }

    if (options.places.size() < MOST) {
        ImGui::SetNextItemWidth(320.f * Scale());
        if (ImGui::BeginCombo("##add", "Add a place...")) {
            ImGui::InputTextWithHint("##filter", "type to search", filter, sizeof(filter));
            std::string wanted = filter;
            std::ranges::transform(wanted, wanted.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
            std::map<std::string, uint32_t> found;
            for (uint32_t id = 1; id < static_cast<uint32_t>(MapID::Count); id++) {
                const auto map = static_cast<MapID>(id);
                const auto area = GW::Map::GetMapInfo(map);
                if (!IsOutpost(area) || !area->name_id || !Unlocked(id) || std::ranges::find(options.places, id) != options.places.end()) {
                    continue;
                }
                const auto& name = GameData::MapName(map)->string();
                auto lower = name;
                std::ranges::transform(lower, lower.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
                if (!name.empty() && (wanted.empty() || lower.find(wanted) != std::string::npos)) {
                    found.try_emplace(name, id);
                }
            }
            for (const auto& [name, id] : found) {
                if (ImGui::Selectable(name.c_str())) {
                    options.places.push_back(id);
                    filter[0] = 0;
                }
            }
            ImGui::EndCombo();
        }
    }
    else {
        Note("The wheel is full. Remove one to add another.");
    }
    EndCard();
}
