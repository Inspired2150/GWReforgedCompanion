#include "../core/Common.h"
#include "../ui/HudLayout.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/GameTooltip.h"
#include "../core/GwTooltip.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "MenuBar.h"

namespace {
    MenuBar::Options options;

    struct Entry {
        const char* name;
        const char* art;
        const char* art_hover; // the same picture, lit by its tint, where there is no second one
        GW::UI::ControlAction action;
    };

    // after the gear, in Guild Wars 2's order as far as Guild Wars has the same things
    constexpr Entry entries[] = {
        {"Contacts [N]", "gw2/menu/contacts.png", "gw2/menu/contacts_hover.png", GW::UI::ControlAction_OpenFriends},
        {"Hero [I]", "gw2/menu/hero.png", "gw2/menu/hero_hover.png", GW::UI::ControlAction_ToggleInventoryWindow},
        {"Bags [B]", "gw2/menu/bags.png", "gw2/menu/bags_hover.png", GW::UI::ControlAction_ToggleAllBags},
        {"Build: skills and attributes [K]", "gw2/inventory/rail_hero.png", nullptr, GW::UI::ControlAction_OpenSkillsAndAttributes},
        {"Training: factions and titles [H]", "gw2/inventory/rail_skills.png", nullptr, GW::UI::ControlAction_OpenHero},
        {"Quest Log [J]", "gw2/inventory/rail_quests.png", nullptr, GW::UI::ControlAction_OpenQuestLog},
        {"Party Search [P]", "gw2/menu/party.png", "gw2/menu/party_hover.png", GW::UI::ControlAction_OpenParty},
        {"Guild [G]", "gw2/menu/guild.png", "gw2/menu/guild_hover.png", GW::UI::ControlAction_OpenGuild},
        {"World Map [M]", "gw2/menu/map.png", "gw2/menu/map_hover.png", GW::UI::ControlAction_OpenWorldMap},
    };

    std::mutex mutex;
    ImVec2 menu_min{}, menu_max{};
    enum class ButtonState { Waiting, Missing, Hidden, InvalidSize, InvalidLayout, Moving, Ready };
    ButtonState button_state = ButtonState::Waiting;

    // Report sustained failures once, not the normal few frames of UI reconstruction.
    void ReportButton(ButtonState state)
    {
        static ButtonState last = ButtonState::Waiting;
        static ULONGLONG since = 0;
        static bool reported = false;
        if (state != last) {
            last = state;
            since = GetTickCount64();
        }
        if (state == ButtonState::Waiting || state == ButtonState::Ready) {
            if (reported && state == ButtonState::Ready)
                Log::Log("menu bar: native button recovered");
            reported = false;
        }
        else if (!reported && GetTickCount64() - since >= 1000) {
            constexpr const char* reasons[] = {"waiting", "missing or rebuilding", "hidden", "invalid size", "invalid layout", "not at top left", "ready"};
            Log::Log("menu bar: native button %s on map %u, using shortcut fallback", reasons[static_cast<size_t>(state)], static_cast<unsigned>(GW::Map::GetMapID()));
            reported = true;
        }
    }

    // Move only the live frame. WindowID_Menu belongs to the player's saved layout.
    struct Placement {
        uint32_t id = 0;
        float rect[4]{};
    } original;

    bool ValidButton(const GW::UI::Frame* bar)
    {
        return bar && bar->IsCreated() && !bar->IsBeingDestroyed();
    }

    void Place(GW::UI::Frame* bar, float (&rect)[4])
    {
        GW::UI::SetFramePosition(bar, GW::UI::FrameLayoutMode_AnchorLeft | GW::UI::FrameLayoutMode_AnchorTop, rect);
    }

    void RestoreButton()
    {
        if (!original.id)
            return;
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (ValidButton(bar) && bar->frame_id == original.id) {
            const auto corner = bar->position.GetTopLeftOnScreen(bar);
            if (std::abs(corner.x) <= 1.f && std::abs(corner.y) <= 1.f)
                Place(bar, original.rect);
        }
        original = {};
    }

    bool Within(const GW::UI::Frame* frame, const GW::UI::Frame* root)
    {
        int steps = 0;
        for (auto at = frame; at && steps < 30; at = at->relation.GetParent(), steps++) {
            if (at == root) {
                return true;
            }
        }
        return false;
    }

    // Keep the native hit target and its drop-down under the fixed gear.
    // The layout coordinates are bottom-up and can differ from screen pixels.
    ButtonState AnchorButton()
    {
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (!ValidButton(bar))
            return ButtonState::Missing;
        if (!bar->IsVisible())
            return ButtonState::Hidden;
        const auto& p = bar->position;
        const auto a = p.GetTopLeftOnScreen(bar);
        const auto b = p.GetBottomRightOnScreen(bar);
        const float wide = b.x - a.x, tall = b.y - a.y;
        if (!(wide >= 8 && wide <= 300 && tall >= 8 && tall <= 60))
            return ButtonState::InvalidSize;
        if (std::abs(a.x) <= 1.f && std::abs(a.y) <= 1.f)
            return ButtonState::Ready;
        const float w = p.right - p.left, h = p.top - p.bottom;
        if (!(w > 0 && h > 0 && std::isfinite(w) && std::isfinite(h)))
            return ButtonState::InvalidLayout;
        const float left = p.left - a.x * w / wide;
        const float top = p.top + a.y * h / tall;
        if (!std::isfinite(left) || !std::isfinite(top))
            return ButtonState::InvalidLayout;
        original = {bar->frame_id, {p.left, p.bottom, p.right, p.top}};
        float rect[]{left, top - h, left + w, top};
        Place(bar, rect);
        const auto corner = bar->position.GetTopLeftOnScreen(bar);
        static bool logged = false;
        if (!logged) {
            Log::Log("menu bar: anchored native button from %.0f,%.0f to %.0f,%.0f", a.x, a.y, corner.x, corner.y);
            logged = true;
        }
        // SetFramePosition can take a tick to move the actual hit target.
        return std::abs(corner.x) <= 1.f && std::abs(corner.y) <= 1.f ? ButtonState::Ready : ButtonState::Moving;
    }

    // game thread, every frame: the box round the game's menu while it is open. It drops from the button and is made of
    // the bar's children; the Companion draws after the game, so it has to leave that box out of its own drawing.
    void FindMenu(const ButtonState state)
    {
        ImVec2 min{}, max{};
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if ((state == ButtonState::Waiting || state == ButtonState::Ready || state == ButtonState::Moving) && ValidButton(bar) && bar->IsVisible()) {
            const auto bar_foot = bar->position.GetBottomRightOnScreen(bar).y;
            bool any = false;
            for (uint32_t id = 1; id < 4096; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!frame || frame == bar || !frame->IsCreated() || frame->IsBeingDestroyed() || !frame->IsVisible() || !Within(frame, bar)) {
                    continue;
                }
                const auto a = frame->position.GetTopLeftOnScreen(frame);
                const auto b = frame->position.GetBottomRightOnScreen(frame);
                if (b.y <= bar_foot + 8.f || b.x - a.x > 700.f || b.y - a.y > 1000.f || b.x - a.x < 4.f) {
                    continue;
                }
                const ImVec2 top{a.x, std::max(a.y, bar_foot)};
                min = any ? ImVec2{std::min(min.x, top.x), std::min(min.y, top.y)} : top;
                max = any ? ImVec2{std::max(max.x, b.x), std::max(max.y, b.y)} : ImVec2{b.x, b.y};
                any = true;
            }
            if (any) {
                min = {min.x - 4.f, min.y}; // the panel's edge stands a little out of its entries
                max = {max.x + 4.f, max.y + 4.f};
            }
        }
        std::scoped_lock lock(mutex);
        button_state = state;
        menu_min = min;
        menu_max = max;
    }

    IDirect3DTexture9* Art(const char* path)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[path];
        if (!entry) {
            entry = Textures::FromAsset(path);
        }
        return entry ? *entry : nullptr;
    }

}

void MenuBar::Init()
{
    Settings::Register("Menu Bar", &options);
    CompanionWindow::RegisterPage("Menu Bar", ICON_FA_BARS, "Guild Wars 2's icons at the top left, in place of the Menu button", [this] { DrawSettings(); });
}

void MenuBar::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        ReportButton(ButtonState::Waiting);
        std::scoped_lock lock(mutex);
        menu_min = menu_max = {};
        button_state = ButtonState::Waiting;
        return;
    }
    ButtonState state = ButtonState::Waiting;
    if (!options.enabled) {
        RestoreButton();
    }
    else {
        state = AnchorButton();
    }
    ReportButton(state);
    FindMenu(state);
}

void MenuBar::Shutdown()
{
    RestoreButton();
}

bool MenuBar::PopupRect(ImVec2& min, ImVec2& max)
{
    std::scoped_lock lock(mutex);
    min = menu_min;
    max = menu_max;
    return max.x > min.x && max.y > min.y;
}

bool MenuBar::PopupContains(const ImVec2& point)
{
    ImVec2 min, max;
    return PopupRect(min, max) && point.x >= min.x && point.x < max.x && point.y >= min.y && point.y < max.y;
}

void MenuBar::Draw(IDirect3DDevice9*)
{
    if (!options.enabled || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading)
        return;
    ImVec2 open_min, open_max;
    bool native_gear;
    {
        std::scoped_lock lock(mutex);
        native_gear = button_state == ButtonState::Ready;
        open_min = menu_min;
        open_max = menu_max;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = HudLayout::Scale(display.y) * std::clamp(options.size, 0.6f, 2.f);
    const float side = std::round(30.f * s), step = side;
    const float row = step * static_cast<float>(std::size(entries));
    const float middle_y = std::round(side / 2.f);
    const ImVec2 gear{middle_y, middle_y};
    const float first = step;
    const auto mouse = ImGui::GetMousePos();
    const bool menu_open = open_max.x > open_min.x;
    const bool in_menu = menu_open && mouse.x >= open_min.x && mouse.x < open_max.x && mouse.y >= open_min.y && mouse.y < open_max.y;
    const bool free = !in_menu && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
    const auto draw_list = ImGui::GetBackgroundDrawList();
    draw_list->AddDrawCmd();
    const auto first_command = draw_list->CmdBuffer.Size - 1;

    // Guild Wars 2's ink splatter in the corner, under the icons and over the game's button (solid there). Its top and
    // left edges fade over ten of its pixels, which are drawn outside the button so that the button stays covered.
    if (const auto ink = Art("gw2/menu/corner.png")) {
        const float wide = row + step + 96.f * s, tall = 92.f * s;
        const float out_x = wide * 10.f / 236.f, out_y = tall * 10.f / 93.f;
        draw_list->AddImage(ink, {-out_x, -out_y}, {wide, tall});
    }

    const auto picture = [&](const ImVec2& centre, const float across, const char* art, const bool over, const bool own_hover) {
        if (const auto texture = Art(art)) {
            const float half = std::round(across / 2.f) + (over ? 1.f : 0.f);
            draw_list->AddImage(texture, {centre.x - half, centre.y - half}, {centre.x + half, centre.y + half}, {0.f, 0.f}, {1.f, 1.f},
                                over ? IM_COL32_WHITE : own_hover ? IM_COL32(255, 255, 255, 205) : IM_COL32(222, 214, 196, 225));
        }
    };

    // Only the gear needs the native button. Keep the shortcuts available across UI rebuilds.
    {
        const bool over = free && mouse.x >= 0 && mouse.x < first && mouse.y >= 0 && mouse.y < side;
        picture(gear, side, over ? "gw2/menu/menu_hover.png" : "gw2/menu/menu.png", over, true);
        if (over && !native_gear) {
            ImGui::SetNextFrameWantCaptureMouse(true);
            GwTooltip::Tip("Options [F11]");
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                GW::GameThread::Enqueue([] { GW::UI::Keypress(GW::UI::ControlAction_OpenOptions); });
            }
        }
        else if (over && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            GwTooltip::Tip("Menu");
        }
    }

    for (size_t i = 0; i < std::size(entries); i++) {
        const auto& entry = entries[i];
        const float x = first + step * static_cast<float>(i);
        const ImVec2 centre{x + std::round(step / 2.f), middle_y};
        const bool over = free && mouse.x >= x && mouse.x < x + step && mouse.y >= middle_y - side / 2.f - 2.f && mouse.y < middle_y + side / 2.f + 2.f;
        const bool own_hover = entry.art_hover != nullptr; // those have a normal picture of their own colour
        picture(centre, side, over && entry.art_hover ? entry.art_hover : entry.art, over, own_hover);
        if (over) {
            ImGui::SetNextFrameWantCaptureMouse(true);
            GwTooltip::Tip("%s", entry.name);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                GW::GameThread::Enqueue([action = entry.action] { GW::UI::Keypress(action); });
            }
        }
    }
    // the game's menu lies over all of this: a hole the size of it is left in what was just drawn
    if (menu_open) {
        GameTooltip::CutOut(draw_list, first_command, open_min, open_max);
    }
}

void MenuBar::DrawSettings()
{
    using namespace GwUi;
    BeginCard("Menu bar", ICON_FA_BARS);
    Toggle("Show Guild Wars 2's menu icons in place of the Menu button", &options.enabled,
           "The gear opens the game's own menu; the others open their windows as their keys do. The icons stay at the top left regardless of your saved Menu button position.");
    SliderFloat("Size", &options.size, 0.6f, 2.f);
    EndCard();
}
