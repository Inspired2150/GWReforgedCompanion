#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Friendslist.h>
#include <GWCA/Managers/FriendListMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GwTooltip.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "FriendsWindow.h"

namespace {
    FriendsWindow::Options options;

    // All measures are pixels of the Guild Wars 2 Contacts screenshot the window copies, from the corner its emblem
    // stands over; a pixel is `u` of the screen's.
    constexpr float NARROWEST = 560.f, WIDEST = 900.f, SHORTEST = 360.f;
    constexpr float ROW = 25.f;
    constexpr float LIST_TOP = 174.f;
    constexpr float ROWS_IN = 13.f; // how far the rows stop short of the right edge

    constexpr ImU32 CREAM = IM_COL32(253, 236, 190, 255);
    constexpr ImU32 WHITE = IM_COL32(236, 232, 222, 255);
    constexpr ImU32 MUTED = IM_COL32(150, 144, 132, 255);

    struct View {
        ImVec2 origin;
        float u = 1.f;
        [[nodiscard]] ImVec2 At(const float x, const float y) const { return {std::round(origin.x + x * u), std::round(origin.y + y * u)}; }
    };

    // ---- what the game holds, as its thread last saw it ----

    using Uuid = std::array<uint8_t, 16>;

    struct Contact {
        Uuid uuid{};
        std::wstring alias;     // the name the list knows them by
        std::wstring character; // who they are on now
        GW::FriendStatus status = GW::FriendStatus::Offline;
        uint32_t map = 0;
    };

    struct Snapshot {
        std::vector<Contact> friends;
        std::vector<Contact> ignored;
        std::wstring me;
        GW::FriendStatus status = GW::FriendStatus::Online;
        bool outpost = false;
    };

    std::mutex mutex;
    Snapshot held;
    std::atomic<bool> open = false; // the game's Friends window exists
    bool hid_game_window = false;   // game thread

    template <size_t N>
    std::wstring Bounded(const wchar_t (&text)[N])
    {
        return std::wstring(text, wcsnlen(text, N));
    }

    // game thread
    void Read()
    {
        Snapshot read;
        if (const auto name = GW::PlayerMgr::GetPlayerName()) {
            read.me = name;
        }
        read.status = GW::FriendListMgr::GetMyStatus();
        read.outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
        if (const auto list = GW::FriendListMgr::GetFriendList(); list && list->friends.valid()) {
            for (const auto entry : list->friends) {
                if (!entry || (entry->type != GW::FriendType::Friend && entry->type != GW::FriendType::Ignore)) {
                    continue;
                }
                Contact contact;
                std::copy_n(entry->uuid, contact.uuid.size(), contact.uuid.begin());
                contact.alias = Bounded(entry->alias);
                contact.character = Bounded(entry->charname);
                contact.status = entry->status;
                contact.map = entry->zone_id;
                (entry->type == GW::FriendType::Friend ? read.friends : read.ignored).push_back(std::move(contact));
            }
        }
        std::scoped_lock lock(mutex);
        held = std::move(read);
    }

    // ---- what can be done about someone, as the game's own window does it ----

    void WithContact(const Uuid& uuid, std::function<void(GW::Friend*)> act)
    {
        GW::GameThread::Enqueue([uuid, act = std::move(act)] {
            if (const auto entry = GW::FriendListMgr::GetFriend(uuid.data())) {
                act(entry);
            }
        });
    }

    void Whisper(const std::wstring& character)
    {
        GW::GameThread::Enqueue([character] { GW::UI::SendUIMessage(GW::UI::UIMessage::kOpenWhisper, const_cast<wchar_t*>(character.c_str())); });
    }

    bool Online(const Contact& contact) { return contact.status != GW::FriendStatus::Offline && contact.status != GW::FriendStatus::Unknown; }

    ImU32 StatusColour(const GW::FriendStatus status)
    {
        switch (status) {
            case GW::FriendStatus::Online: return IM_COL32(0, 222, 24, 255);
            case GW::FriendStatus::Away: return IM_COL32(232, 190, 36, 255);
            case GW::FriendStatus::DND: return IM_COL32(214, 58, 44, 255);
            default: return IM_COL32(112, 112, 108, 255);
        }
    }

    // ---- drawing ----

    IDirect3DTexture9* Art(const char* path)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[path];
        if (!entry) {
            entry = Textures::FromAsset(path);
        }
        return entry ? *entry : nullptr;
    }

    void Picture(ImDrawList* draw_list, const View& view, const char* art, const float x0, const float y0, const float x1, const float y1, const ImU32 tint = IM_COL32_WHITE, const ImVec2& uv0 = {0.f, 0.f}, const ImVec2& uv1 = {1.f, 1.f})
    {
        if (const auto texture = Art(art)) {
            draw_list->AddImage(texture, view.At(x0, y0), view.At(x1, y1), uv0, uv1, tint);
        }
    }

    float WidthOf(const View& view, const float size, const std::string& words)
    {
        return Fonts::Quest()->CalcTextSizeA(size * view.u * Fonts::HudScale(), FLT_MAX, 0.f, words.c_str()).x / view.u;
    }

    // outlined, with a shadow, as the other windows' lettering is
    void Write(ImDrawList* draw_list, const View& view, const float x, const float y, const float size, const ImU32 colour, const std::string& words)
    {
        const auto font = Fonts::Quest();
        const auto pixels = size * view.u * Fonts::HudScale();
        const auto at = view.At(x, y);
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f)}) {
            draw_list->AddText(font, pixels, {at.x + offset.x, at.y + offset.y}, IM_COL32(16, 4, 2, 110), words.c_str());
        }
        draw_list->AddText(font, pixels, {at.x + 1.f, at.y + 2.f}, IM_COL32(0, 0, 0, 130), words.c_str());
        draw_list->AddText(font, pixels, at, colour, words.c_str());
    }

    bool Over(const View& view, const float x0, const float y0, const float x1, const float y1)
    {
        const auto mouse = ImGui::GetMousePos();
        const auto a = view.At(x0, y0);
        const auto b = view.At(x1, y1);
        return mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y;
    }

    void Tip(const char* words) { GwTooltip::Tip("%s", words); }

    // ---- the window's state ----

    enum class Tab { Friends, Ignored };
    Tab tab = Tab::Friends;
    char query[32] = ""; // searches the list, and names whom the plus adds
    int sort_column = 0; // 0 name, 1 location
    bool sort_down = false;
    std::optional<Uuid> menu_for; // whom a right click was on, until the menu is up

    void Add()
    {
        std::string name = query;
        const auto first = name.find_first_not_of(' ');
        if (first == std::string::npos) {
            return;
        }
        name = name.substr(first, name.find_last_not_of(' ') - first + 1);
        const auto wide = Text::Wide(name);
        const bool ignore = tab == Tab::Ignored;
        GW::GameThread::Enqueue([wide, ignore] {
            const bool asked = ignore ? GW::FriendListMgr::AddIgnore(wide.c_str()) : GW::FriendListMgr::AddFriend(wide.c_str());
            Log::Log("friends window: adding to the %s list %s", ignore ? "ignore" : "friends", asked ? "asked for" : "refused");
        });
        query[0] = 0;
    }

    std::string Location(const Contact& contact)
    {
        if (!Online(contact) || !contact.map) {
            return {};
        }
        const auto name = GameData::MapName(static_cast<GW::Constants::MapID>(contact.map));
        return name ? name->string() : std::string{};
    }

    std::string Lower(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    struct Row {
        const Contact* contact = nullptr;
        std::string alias, character, location;
    };

    std::vector<Row> Rows(const Snapshot& now)
    {
        std::vector<Row> rows;
        const auto needle = Lower(query);
        for (const auto& contact : tab == Tab::Friends ? now.friends : now.ignored) {
            Row row{&contact, Text::Utf8(contact.alias), Text::Utf8(contact.character), tab == Tab::Friends ? Location(contact) : std::string{}};
            if (!needle.empty() && Lower(row.alias).find(needle) == std::string::npos && Lower(row.character).find(needle) == std::string::npos) {
                continue;
            }
            rows.push_back(std::move(row));
        }
        std::ranges::sort(rows, [](const Row& a, const Row& b) {
            // whoever is on stays on top, whichever way the columns are turned
            if (tab == Tab::Friends && Online(*a.contact) != Online(*b.contact)) {
                return Online(*a.contact);
            }
            const auto one = Lower(sort_column == 1 ? a.location : a.alias);
            const auto other = Lower(sort_column == 1 ? b.location : b.alias);
            if (one != other) {
                return sort_down ? other < one : one < other;
            }
            return Lower(a.alias) < Lower(b.alias);
        });
        return rows;
    }

    void DrawRows(const View& view, const float width, const float bottom, const std::vector<Row>& rows)
    {
        const auto from = view.At(90.f, LIST_TOP);
        const auto to = view.At(width - ROWS_IN, bottom);
        ImGui::SetNextWindowPos(from);
        ImGui::SetNextWindowSize({to.x - from.x, to.y - from.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, std::round(8.f * view.u));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 80));
        if (ImGui::Begin("##friends_rows", nullptr, (ImGuiWindowFlags_NoDecoration & ~ImGuiWindowFlags_NoScrollbar) | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
            const auto draw_list = ImGui::GetWindowDrawList();
            const float location_x = 122.f + (width - 150.f) * 0.49f;
            View inner = view;
            inner.origin.y -= ImGui::GetScrollY();
            const auto mouse = ImGui::GetMousePos();
            const bool hovered_list = ImGui::IsWindowHovered();
            for (size_t i = 0; i < rows.size(); i++) {
                const auto& row = rows[i];
                const float y = LIST_TOP + ROW * static_cast<float>(i);
                const auto a = inner.At(90.f, y);
                const auto b = inner.At(width - ROWS_IN, y + ROW);
                if (b.y < from.y || a.y > to.y) {
                    continue;
                }
                const bool over = hovered_list && mouse.y >= a.y && mouse.y < b.y && mouse.x >= a.x && mouse.x < b.x;
                draw_list->AddRectFilled(a, b, IM_COL32(10, 5, 3, i % 2 ? 60 : 128));
                if (over) {
                    draw_list->AddRectFilled(a, b, IM_COL32(255, 232, 190, 26));
                }
                const bool online = tab == Tab::Friends && Online(*row.contact);
                if (tab == Tab::Friends) {
                    draw_list->AddRectFilled(inner.At(96.f, y + 9.f), inner.At(105.f, y + 18.f), StatusColour(row.contact->status));
                }
                const auto name_colour = tab == Tab::Ignored || online ? WHITE : MUTED;
                Write(draw_list, inner, 122.f, y + 4.f, TextSizes::friendsName, name_colour, row.alias);
                if (online && !row.character.empty() && row.character != row.alias) {
                    Write(draw_list, inner, 122.f + WidthOf(view, TextSizes::friendsName, row.alias) + 5.f, y + 4.f, TextSizes::friendsName, MUTED, row.character);
                }
                if (!row.location.empty()) {
                    Write(draw_list, inner, location_x, y + 4.f, TextSizes::friendsLocation, WHITE, row.location);
                }
                if (over) {
                    if (online && !row.character.empty() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        Whisper(row.contact->character);
                    }
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        menu_for = row.contact->uuid;
                    }
                }
            }
            if (rows.empty()) {
                Write(draw_list, inner, 122.f, LIST_TOP + 6.f, TextSizes::friendsLabel, MUTED,
                      query[0] ? "No one by that name. The plus adds them." : tab == Tab::Friends ? "You have no friends listed yet." : "You are not ignoring anyone.");
            }
            ImGui::Dummy({1.f, ROW * static_cast<float>(rows.size()) * view.u});
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
    }

    void DrawMenu(const Snapshot& now)
    {
        static Uuid whom{};
        if (menu_for) {
            whom = *menu_for;
            menu_for.reset();
            ImGui::OpenPopup("##contact");
        }
        GwUi::PushTheme();
        if (ImGui::BeginPopup("##contact")) {
            const auto& list = tab == Tab::Friends ? now.friends : now.ignored;
            const auto found = std::ranges::find(list, whom, &Contact::uuid);
            if (found == list.end()) {
                ImGui::CloseCurrentPopup();
            }
            else if (tab == Tab::Friends) {
                const auto name = Text::Utf8(found->alias);
                ImGui::TextDisabled("%s", name.c_str());
                ImGui::Separator();
                const bool reachable = Online(*found) && !found->character.empty();
                if (ImGui::MenuItem("Whisper", nullptr, false, reachable)) {
                    Whisper(found->character);
                }
                if (ImGui::MenuItem("Invite to party", nullptr, false, reachable && now.outpost)) {
                    GW::GameThread::Enqueue([who = found->character] { GW::PartyMgr::InvitePlayer(who.c_str()); });
                }
                if (ImGui::MenuItem("Move to ignore list")) {
                    WithContact(whom, [](GW::Friend* entry) { GW::FriendListMgr::ChangeFriendType(entry, GW::FriendType::Ignore); });
                }
                if (ImGui::BeginMenu("Remove friend")) {
                    if (ImGui::MenuItem(std::format("Yes, remove {}", name).c_str())) {
                        WithContact(whom, [](GW::Friend* entry) { GW::FriendListMgr::RemoveFriend(entry); });
                    }
                    ImGui::EndMenu();
                }
            }
            else {
                ImGui::TextDisabled("%s", Text::Utf8(found->alias).c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Move to friends")) {
                    WithContact(whom, [](GW::Friend* entry) { GW::FriendListMgr::ChangeFriendType(entry, GW::FriendType::Friend); });
                }
                if (ImGui::MenuItem("Stop ignoring")) {
                    WithContact(whom, [](GW::Friend* entry) { GW::FriendListMgr::RemoveFriend(entry); });
                }
            }
            ImGui::EndPopup();
        }
        GwUi::PopTheme();
    }

    void DrawStatusMenu(const View& view, const bool clicked, const GW::FriendStatus current)
    {
        if (clicked) {
            ImGui::OpenPopup("##status");
        }
        GwUi::PushTheme();
        ImGui::SetNextWindowPos(view.At(90.f, 102.f), ImGuiCond_Appearing);
        if (ImGui::BeginPopup("##status")) {
            constexpr std::pair<GW::FriendStatus, const char*> choices[] = {
                {GW::FriendStatus::Online, "Online"}, {GW::FriendStatus::Away, "Away"}, {GW::FriendStatus::DND, "Do not disturb"}, {GW::FriendStatus::Offline, "Offline"}};
            for (const auto& [status, words] : choices) {
                const auto at = ImGui::GetCursorScreenPos();
                if (ImGui::MenuItem(std::format("     {}", words).c_str(), nullptr, status == current)) {
                    GW::GameThread::Enqueue([chosen = status] { GW::FriendListMgr::SetFriendListStatus(chosen); });
                }
                const float side = std::round(ImGui::GetFontSize() * 0.55f);
                const float middle = at.y + ImGui::GetFontSize() * 0.5f;
                ImGui::GetWindowDrawList()->AddRectFilled({at.x + 3.f, std::round(middle - side / 2.f)}, {at.x + 3.f + side, std::round(middle + side / 2.f)}, StatusColour(status));
            }
            ImGui::EndPopup();
        }
        GwUi::PopTheme();
    }
}

void FriendsWindow::Init()
{
    Settings::Register("Friends Window", &options);
    CompanionWindow::RegisterPage("Friends Window", ICON_FA_USER_FRIENDS, "Your friends list, in the manner of Guild Wars 2's Contacts window", [this] { DrawSettings(); });
}

void FriendsWindow::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        open.store(false);
        return;
    }
    const auto frame = GW::UI::GetFrameByLabel(L"Friends");
    const bool there = frame && frame->IsCreated() && !frame->IsBeingDestroyed();
    if (!options.replace) {
        if (there && hid_game_window) {
            GW::UI::SetFrameVisible(frame, true);
        }
        hid_game_window = false;
        open.store(false);
        return;
    }
    if (there && !open.load()) {
        Log::Log("friends window: the game's window is up (hash %u, child %u)", frame->relation.frame_hash_id, frame->child_offset_id);
    }
    open.store(there);
    if (!there) {
        return;
    }
    if (frame->IsVisible()) {
        GW::UI::SetFrameVisible(frame, false);
        hid_game_window = true;
    }
    static ULONGLONG read_at = 0;
    if (const auto now = GetTickCount64(); now >= read_at) {
        read_at = now + 250;
        Read();
    }
}

void FriendsWindow::Shutdown()
{
    const auto frame = GW::UI::GetFrameByLabel(L"Friends");
    if (hid_game_window && frame && frame->IsCreated()) {
        GW::UI::SetFrameVisible(frame, true);
    }
    hid_game_window = false;
}

void FriendsWindow::Draw(IDirect3DDevice9*)
{
    if (!options.replace || !open.load() || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    Snapshot now;
    {
        std::scoped_lock lock(mutex);
        now = held;
    }
    const WindowLooks::Use use(options.look);
    View view;
    view.u = std::clamp(options.size, 0.6f, 1.6f);
    const auto display = ImGui::GetIO().DisplaySize;
    const auto mouse = ImGui::GetMousePos();

    // dragged by its corner and by its title bar
    static bool resizing = false, moving = false;
    static ImVec2 grab{};
    if (resizing) {
        options.width = std::clamp((mouse.x - grab.x - options.x * display.x) / view.u, NARROWEST, WIDEST);
        options.height = std::clamp((mouse.y - grab.y - options.y * display.y) / view.u, SHORTEST, std::max(SHORTEST, display.y / view.u));
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
        resizing = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    }
    const float W = std::clamp(options.width, NARROWEST, WIDEST);
    const float H = std::clamp(options.height, SHORTEST, std::max(SHORTEST, display.y / view.u));
    view.origin = {options.x * display.x, options.y * display.y};
    if (moving) {
        view.origin = {mouse.x - grab.x, mouse.y - grab.y};
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        moving = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    }
    view.origin.x = std::clamp(view.origin.x, 0.f, std::max(0.f, display.x - W * view.u));
    view.origin.y = std::clamp(view.origin.y, 0.f, std::max(0.f, display.y - H * view.u));
    if (moving) {
        options.x = view.origin.x / display.x;
        options.y = view.origin.y / display.y;
    }
    if (moving || resizing || Over(view, 0.f, 0.f, W, H)) {
        ImGui::SetNextFrameWantCaptureMouse(true);
    }

    const auto draw_list = ImGui::GetBackgroundDrawList();

    // the body, the black rail down its left, the title bar and the emblem over the corner
    if (Art("gw2/contacts/window.png")) {
        // drawn past the window and cut at it, for the straight edges Guild Wars 2's window has
        draw_list->PushClipRect(view.At(65.f, 60.f), view.At(W, H), true);
        Picture(draw_list, view, "gw2/contacts/window.png", 52.f, 48.f, W + 18.f, H + 22.f, WindowLooks::Tint());
        draw_list->PopClipRect();
    }
    else {
        draw_list->AddRectFilled(view.At(65.f, 60.f), view.At(W, H), IM_COL32(48, 28, 22, 235));
    }
    constexpr ImU32 ink = IM_COL32(5, 4, 4, 246);
    constexpr ImU32 gone = IM_COL32(5, 4, 4, 0);
    const float fade = std::min(470.f, H - 110.f);
    draw_list->AddRectFilled(view.At(23.f, 66.f), view.At(65.f, fade), ink);
    draw_list->AddRectFilledMultiColor(view.At(23.f, fade), view.At(65.f, std::min(H, fade + 110.f)), ink, ink, gone, gone);
    Picture(draw_list, view, "gw2/inventory/title_bar.png", 56.f, 25.f, W, 68.f, IM_COL32_WHITE, {0.f, 0.f}, {886.f / 1024.f, 54.f / 64.f});
    Picture(draw_list, view, "gw2/inventory/title_end.png", W - 88.f, 25.f, W + 2.f, 68.f, IM_COL32_WHITE, {13.f / 128.f, 2.f / 64.f}, {112.f / 128.f, 55.f / 64.f});
    Picture(draw_list, view, "gw2/contacts/header.png", -17.f, -18.f, 101.f, 100.f);

    Write(draw_list, view, 98.f, 29.f, TextSizes::friendsTitle, CREAM, "Contacts");
    const float after = 98.f + WidthOf(view, TextSizes::friendsTitle, "Contacts") + 17.f;
    const std::string page = tab == Tab::Friends ? "Friends" : "Ignored";
    Write(draw_list, view, after, 39.f, TextSizes::friendsLabel, WHITE, page);
    Write(draw_list, view, after + WidthOf(view, TextSizes::friendsLabel, page) + 16.f, 39.f, TextSizes::friendsLabel, WHITE, "[N]");

    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const bool over_close = Over(view, W - 34.f, 36.f, W - 12.f, 58.f);
    Picture(draw_list, view, over_close ? "gw2/inventory/close_hover.png" : "gw2/inventory/close.png", W - 37.f, 33.f, W - 9.f, 61.f);
    if (over_close && clicked) {
        GW::GameThread::Enqueue([] { GW::UI::Keypress(GW::UI::ControlAction_OpenFriends); });
    }
    else if (!over_close && !moving && clicked && Over(view, 0.f, 0.f, W, 68.f)) {
        moving = true;
        grab = {mouse.x - view.origin.x, mouse.y - view.origin.y};
    }

    // the rail: your friends, and those you ignore
    constexpr std::pair<Tab, const char*> tabs[] = {{Tab::Friends, "gw2/contacts/tab_friends.png"}, {Tab::Ignored, "gw2/contacts/tab_ignored.png"}};
    for (size_t i = 0; i < std::size(tabs); i++) {
        const float y = 115.f + 44.f * static_cast<float>(i);
        const bool over = Over(view, 23.f, y - 22.f, 65.f, y + 22.f);
        const bool chosen = tab == tabs[i].first;
        if (chosen) {
            draw_list->AddRectFilledMultiColor(view.At(0.f, y - 23.f), view.At(65.f, y + 22.f), IM_COL32(200, 192, 176, 0), IM_COL32(200, 192, 176, 90), IM_COL32(160, 150, 134, 90), IM_COL32(160, 150, 134, 0));
        }
        Picture(draw_list, view, tabs[i].second, 28.f, y - 16.f, 60.f, y + 16.f, chosen || over ? IM_COL32_WHITE : IM_COL32(200, 194, 180, 255));
        if (over) {
            Tip(i ? "Ignore list" : "Friends");
            if (clicked && !chosen) {
                tab = tabs[i].first;
                query[0] = 0;
            }
        }
    }

    // your status and who you are
    const bool over_status = Over(view, 90.f, 81.f, 131.f, 101.f);
    draw_list->AddRectFilled(view.At(90.f, 81.f), view.At(131.f, 101.f), IM_COL32(6, 4, 3, over_status ? 255 : 215));
    draw_list->AddRectFilled(view.At(96.f, 86.f), view.At(106.f, 96.f), StatusColour(now.status));
    draw_list->AddTriangleFilled(view.At(115.f, 88.f), view.At(125.f, 88.f), view.At(120.f, 95.f), over_status ? IM_COL32_WHITE : WHITE);
    Write(draw_list, view, 133.f, 82.f, TextSizes::friendsName, IM_COL32_WHITE, Text::Utf8(now.me));
    if (over_status) {
        Tip("Your status");
    }

    // add or search: what is typed narrows the list, and the plus adds it
    draw_list->AddRectFilled(view.At(90.f, 105.f), view.At(W - 41.f, 133.f), IM_COL32(12, 5, 3, 165));
    draw_list->AddRect(view.At(90.f, 105.f), view.At(W - 41.f, 133.f), IM_COL32(8, 5, 4, 240));
    {
        const auto a = view.At(91.f, 106.f);
        const auto b = view.At(W - 42.f, 132.f);
        const float pixels = 15.f * view.u * Fonts::HudScale();
        ImGui::SetNextWindowPos(a);
        ImGui::SetNextWindowSize({b.x - a.x, b.y - a.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
        if (ImGui::Begin("##friends_search", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::PushFont(Fonts::Quest(), pixels);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7.f * view.u, std::max(0.f, (b.y - a.y - pixels) / 2.f)});
            ImGui::SetNextItemWidth(b.x - a.x);
            // Enter adds only a name the list does not have, so that ending a search with it does nothing
            if (ImGui::InputTextWithHint("##query", "Add / Search", query, 20, ImGuiInputTextFlags_EnterReturnsTrue) && Rows(now).empty()) {
                Add();
            }
            ImGui::PopStyleVar();
            ImGui::PopFont();
        }
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(3);
    }
    const bool over_plus = Over(view, W - 39.f, 108.f, W - 14.f, 131.f);
    draw_list->AddRectFilled(view.At(W - 39.f, 108.f), view.At(W - 14.f, 131.f), IM_COL32(48, 42, 38, over_plus ? 255 : 200));
    draw_list->AddRect(view.At(W - 39.f, 108.f), view.At(W - 14.f, 131.f), IM_COL32(8, 6, 5, 255));
    const auto plus = over_plus ? IM_COL32_WHITE : IM_COL32(182, 174, 160, 255);
    draw_list->AddRectFilled(view.At(W - 33.f, 118.5f), view.At(W - 20.f, 120.5f), plus);
    draw_list->AddRectFilled(view.At(W - 27.5f, 113.f), view.At(W - 25.5f, 126.f), plus);
    if (over_plus) {
        Tip(tab == Tab::Friends ? "Add the character you named as a friend" : "Ignore the character you named");
        if (clicked) {
            Add();
        }
    }

    // the columns; a click on one sorts by it, and again turns it round
    const float location_x = 122.f + (W - 150.f) * 0.49f;
    draw_list->AddRectFilled(view.At(90.f, 142.f), view.At(W - ROWS_IN, 173.f), IM_COL32(16, 9, 6, 150));
    const auto column = [&](const int which, const float x, const float right, const char* words) {
        const bool over = Over(view, x - 24.f, 142.f, right, 173.f);
        Write(draw_list, view, x, 149.f, TextSizes::friendsName, over ? WHITE : MUTED, words);
        const bool sorted = sort_column == which;
        const auto lit = IM_COL32(236, 232, 222, 255), dim = IM_COL32(236, 232, 222, 70);
        const float cx = x - 14.f;
        draw_list->AddTriangleFilled(view.At(cx - 4.f, 155.f), view.At(cx + 4.f, 155.f), view.At(cx, 150.f), sorted && !sort_down ? lit : dim);
        draw_list->AddTriangleFilled(view.At(cx - 4.f, 159.f), view.At(cx + 4.f, 159.f), view.At(cx, 164.f), sorted && sort_down ? lit : dim);
        if (over && clicked) {
            sort_down = sorted && !sort_down;
            sort_column = which;
        }
    };
    column(0, 122.f, tab == Tab::Friends ? location_x - 30.f : W, "Name");
    if (tab == Tab::Friends) {
        column(1, location_x, W, "Location");
    }
    else {
        sort_column = 0;
    }

    DrawRows(view, W, H - 30.f, Rows(now));

    // the foot: a stroke of ink and the corner to drag
    Picture(draw_list, view, "gw2/inventory/brush_blob.png", W - 165.f, H - 27.f, W - 4.f, H - 17.f);
    Picture(draw_list, view, "gw2/inventory/resize.png", W - 34.f, H - 36.f, W - 2.f, H - 4.f);
    if (!resizing && clicked && Over(view, W - 24.f, H - 26.f, W, H)) {
        resizing = true;
        grab = {mouse.x - (options.x * display.x + W * view.u), mouse.y - (options.y * display.y + H * view.u)};
    }

    DrawStatusMenu(view, over_status && clicked, now.status);
    DrawMenu(now);
}

void FriendsWindow::DrawSettings()
{
    using namespace GwUi;
    BeginCard("Friends window", ICON_FA_USER_FRIENDS);
    Toggle("Show the friends list (N) as Guild Wars 2's Contacts window", &options.replace,
           "Your status, your friends with where they are, and your ignore list. Double-click a friend to whisper; right-click for the rest. Turn off to get the game's window back.");
    EndCard();
    WindowLooks::Card("Friends window: look", options.look, &options.size, 0.6f, 1.6f, "The window's size. Drag its bottom right corner to make it wider or taller.");
}
