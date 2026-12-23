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
    ImVec2 button_min{}, button_max{}; // the game's button, while it is where the gear is
    float gear_side = 0.f;             // the gear as it was last drawn, from the corner
    ULONGLONG gear_drawn = 0;
    enum class ButtonState { Waiting, Missing, Hidden, InvalidSize, InvalidLayout, Moving, Ready };
    constexpr uint32_t FrameLimit = 8192; // a long session goes well past 4096

    // Where the game has its button, for the log
    std::string Whereabouts()
    {
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (!bar)
            return "no button";
        const auto& p = bar->position;
        const auto a = p.GetTopLeftOnScreen(bar), b = p.GetBottomRightOnScreen(bar);
        return std::format("on screen {:.0f},{:.0f}-{:.0f},{:.0f}, layout {:#x} {:.1f},{:.1f},{:.1f},{:.1f}, state {:#x}, view {:.0f}x{:.0f}", a.x, a.y, b.x, b.y, p.flags, p.left, p.bottom, p.right, p.top,
                           bar->frame_state, p.viewport_width, p.viewport_height);
    }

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
            Log::Log("menu bar: native button %s on map %u (%s)", reasons[static_cast<size_t>(state)], static_cast<unsigned>(GW::Map::GetMapID()), Whereabouts().c_str());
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
    // The game takes a new position at once but only moves the button when it next lays its frames out, and there can be
    // several updates before it does. Working from the old place on the screen again in that time would move the button
    // twice as far, and back again, for ever: nothing is worked out until both have come to rest.
    ButtonState AnchorButton()
    {
        struct Rest {
            uint32_t id = 0;
            float at[8]{};
            ULONGLONG since = 0;
            int tries = 0;
        };
        static Rest rest;
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (!ValidButton(bar)) {
            rest = {};
            return ButtonState::Missing;
        }
        if (!bar->IsVisible())
            return ButtonState::Hidden;
        const auto& p = bar->position;
        const auto a = p.GetTopLeftOnScreen(bar);
        const auto b = p.GetBottomRightOnScreen(bar);
        const float wide = b.x - a.x, tall = b.y - a.y;
        if (!(wide >= 8 && wide <= 400 && tall >= 8 && tall <= 120))
            return ButtonState::InvalidSize;
        const auto now = GetTickCount64();
        const float at[8]{p.left, p.bottom, p.right, p.top, a.x, a.y, b.x, b.y};
        if (rest.id != bar->frame_id || !std::ranges::equal(at, rest.at)) {
            const int tries = rest.id == bar->frame_id ? rest.tries : 0;
            rest = {bar->frame_id, {}, now, tries};
            std::ranges::copy(at, rest.at);
        }
        if (std::abs(a.x) <= 1.f && std::abs(a.y) <= 1.f) {
            if (now - rest.since > 1000)
                rest.tries = 0;
            return ButtonState::Ready;
        }
        // longer and longer between tries, if something keeps putting it back
        if (now - rest.since < 100ull << std::min(rest.tries, 5))
            return ButtonState::Moving;

        float left, top, w, h, from[4]{p.left, p.bottom, p.right, p.top};
        if (p.flags == 6) {
            // measured from the left and the bottom, as we place it ourselves
            w = p.right - p.left;
            h = p.top - p.bottom;
            left = p.left - a.x * w / wide;
            top = p.top + a.y * h / tall;
        }
        else {
            // kept by the player against another edge: the numbers are distances from that one, so go by the screen
            const auto parent = bar->relation.GetParent();
            const float room = parent ? parent->position.content_top - parent->position.content_bottom : 0.f;
            w = p.screen_right - p.screen_left;
            h = p.screen_top - p.screen_bottom;
            left = 0.f;
            top = room;
            from[0] = a.x * w / wide;
            from[3] = room - a.y * h / tall;
            from[2] = from[0] + w;
            from[1] = from[3] - h;
            if (!(room > h))
                return ButtonState::InvalidLayout;
        }
        if (!(w > 0 && h > 0 && std::isfinite(w) && std::isfinite(h) && std::isfinite(left) && std::isfinite(top)))
            return ButtonState::InvalidLayout;
        if (original.id != bar->frame_id || p.flags != 6) { // not where we had put it before the window changed size
            original.id = bar->frame_id;
            std::ranges::copy(from, original.rect);
        }
        float rect[]{left, top - h, left + w, top};
        Place(bar, rect);
        rest.since = now;
        rest.tries++;
        static int logged = 0;
        if (logged < 5) {
            Log::Log("menu bar: moving the native button to the top left, try %d (was at %.0f,%.0f, %.0fx%.0f)", rest.tries, a.x, a.y, wide, tall);
            logged++;
        }
        return ButtonState::Moving;
    }

    // Game thread. Opens the game's menu, or closes it, by pressing its button wherever that is.
    void PressMenuButton()
    {
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (ValidButton(bar) && bar->IsVisible() && !bar->IsDisabled()) {
            // the drop-down is the button's first child, there only while it is open
            const bool open = ValidButton(GW::UI::GetChildFrame(bar, 0));
            struct {
                uint32_t button = 0, flags = 0;
                float x = 4.f, y = 4.f;
                uint32_t rest[4] = {1, 1, 0, 0};
            } press;
            GW::UI::SendFrameUIMessage(bar, GW::UI::UIMessage::kMouseClick, &press);
            if (open || ValidButton(GW::UI::GetChildFrame(bar, 0)))
                return;
        }
        Log::Log("menu bar: the game's menu did not open, showing its options instead (%s)", Whereabouts().c_str());
        GW::UI::Keypress(GW::UI::ControlAction_OpenOptions);
    }

    // game thread, every frame: the box round the game's menu while it is open. It drops from the button (or stands on it,
    // low on the screen) and is made of the bar's children; the Companion draws after the game, so it has to leave that
    // box out of its own drawing.
    void FindMenu(const ButtonState state)
    {
        ImVec2 min{}, max{}, own_min{}, own_max{};
        const auto bar = GW::UI::GetFrameByLabel(L"StartMenuBar");
        if (ValidButton(bar) && bar->IsVisible()) {
            const auto bar_head = bar->position.GetTopLeftOnScreen(bar);
            const auto bar_foot = bar->position.GetBottomRightOnScreen(bar);
            if (state == ButtonState::Ready) {
                own_min = {bar_head.x, bar_head.y};
                own_max = {bar_foot.x, bar_foot.y};
            }
            bool any = false;
            for (uint32_t id = 1; ValidButton(GW::UI::GetChildFrame(bar, 0)) && id < FrameLimit; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!frame || frame == bar || !frame->IsCreated() || frame->IsBeingDestroyed() || !frame->IsVisible() || !Within(frame, bar)) {
                    continue;
                }
                const auto a = frame->position.GetTopLeftOnScreen(frame);
                const auto b = frame->position.GetBottomRightOnScreen(frame);
                const bool below = b.y > bar_foot.y + 8.f, above = a.y < bar_head.y - 8.f;
                if ((!below && !above) || b.x - a.x > 700.f || b.y - a.y > 1000.f || b.x - a.x < 4.f) {
                    continue;
                }
                const ImVec2 top{a.x, below ? std::max(a.y, bar_foot.y) : a.y};
                const ImVec2 foot{b.x, below ? b.y : std::min(b.y, bar_head.y)};
                min = any ? ImVec2{std::min(min.x, top.x), std::min(min.y, top.y)} : top;
                max = any ? ImVec2{std::max(max.x, foot.x), std::max(max.y, foot.y)} : foot;
                any = true;
            }
            if (any) {
                min = {min.x - 4.f, min.y}; // the panel's edge stands a little out of its entries
                max = {max.x + 4.f, max.y + 4.f};
            }
        }
        std::scoped_lock lock(mutex);
        menu_min = min;
        menu_max = max;
        button_min = own_min;
        button_max = own_max;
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
        menu_min = menu_max = button_min = button_max = {};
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
    {
        std::scoped_lock lock(mutex);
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
    {
        std::scoped_lock lock(mutex);
        gear_side = side;
        gear_drawn = GetTickCount64();
    }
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

    // A click on the gear is seen to in WndProc, which can still leave it to the game's button underneath.
    {
        const bool over = free && mouse.x >= 0 && mouse.x < first && mouse.y >= 0 && mouse.y < side;
        picture(gear, side, over ? "gw2/menu/menu_hover.png" : "gw2/menu/menu.png", over, true);
        if (over && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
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

bool MenuBar::WndProc(const UINT message, const WPARAM wparam, const LPARAM lparam)
{
    if (message != WM_LBUTTONDOWN && message != WM_LBUTTONDBLCLK) {
        return false;
    }
    const float x = static_cast<short>(LOWORD(lparam)), y = static_cast<short>(HIWORD(lparam));
    {
        std::scoped_lock lock(mutex);
        if (!options.enabled || (wparam & MK_RBUTTON) || GetTickCount64() - gear_drawn > 200 || x < 0.f || y < 0.f || x >= gear_side || y >= gear_side) {
            return false;
        }
        // The game's own button is right here: it does the rest. It can be smaller than the gear, or somewhere else.
        if (x >= button_min.x && x < button_max.x && y >= button_min.y && y < button_max.y) {
            return false;
        }
    }
    if (message == WM_LBUTTONDOWN) { // the second half of a double click would only shut it again
        GW::GameThread::Enqueue(PressMenuButton);
    }
    return true;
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
