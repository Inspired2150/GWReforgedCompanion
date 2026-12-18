#include "../core/Common.h"
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/Settings.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ChatPane.h"

namespace
{
    using namespace GW::Chat;
    constexpr ImU32 white = IM_COL32_WHITE, cream = IM_COL32(224, 216, 171, 255);
    struct ChannelInfo
    {
        const char *name;
        unsigned mask;
        ImU32 color;
        char prefix = 0;
    };
    constexpr ChannelInfo channels[] = {{"Say", 1u << CHANNEL_ALL, IM_COL32(127, 244, 101, 255), '!'},
                                        {"Guild", 1u << CHANNEL_GUILD, IM_COL32(232, 183, 83, 255), '@'},
                                        {"Alliance", 1u << CHANNEL_ALLIANCE, IM_COL32(248, 142, 84, 255), '%'},
                                        {"Party", 1u << CHANNEL_GROUP, IM_COL32(112, 203, 255, 255), '#'},
                                        {"Trade", 1u << CHANNEL_TRADE, IM_COL32(255, 193, 139, 255), '$'},
                                        {"Whisper", 1u << CHANNEL_WHISPER, IM_COL32(252, 143, 251, 255), '"'},
                                        {"Allies", 1u << CHANNEL_ALLIES, IM_COL32(162, 216, 238, 255)},
                                        {"Emotes", 1u << CHANNEL_EMOTE, IM_COL32(192, 194, 198, 255)},
                                        {"Warnings", (1u << CHANNEL_WARNING) | (1u << CHANNEL_MODERATOR), IM_COL32(255, 112, 92, 255)},
                                        {"Game Messages", 0xffffu, IM_COL32(236, 255, 72, 255)}};
    constexpr int max_tabs = 6;
    ChatPane::Options options;
    bool hidden = false;
    std::atomic<bool> ready = false, focus = false, toggle = false;

    struct Message
    {
        int type;
        std::string time, text;
        ULONGLONG arrived;
    };
    unsigned revision = 0;
    struct Slot
    {
        EncString encoded;
        FILETIME timestamp{};
        unsigned channel = 0;
        Message line{};
    };
    std::array<Slot, CHAT_LOG_LENGTH> slots;
    std::mutex guard;
    std::vector<Message> messages;
    std::wstring outgoing;
    std::string error;
    ULONGLONG last_poll = 0;
    bool initial = true;

    void SetHidden(bool hide)
    {
        const auto frame = GW::UI::GetFrameByLabel(L"Chat");
        if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed()) {
            hidden = false;
            return;
        }
        if (hide && frame->IsVisible()) {
            GW::UI::SetFrameVisible(frame, false);
            hidden = true;
        }
        else if (!hide && hidden) {
            GW::UI::SetFrameVisible(frame, true);
            hidden = false;
        }
    }

    // Only the game thread touches the ring and the asynchronous decoders.
    // Keep repeated messages in separate slots, even when their timestamps match.
    void ReadLog(const ChatBuffer &log, ULONGLONG now)
    {
        bool changed = initial;
        for (size_t i = 0; i < slots.size(); ++i) {
            auto &slot = slots[i];
            const auto m = log.messages[i];
            if (!m) {
                if (!slot.encoded.encoded().empty()) {
                    slot = {};
                    changed = true;
                }
                continue;
            }
            if (CompareFileTime(&slot.timestamp, &m->timestamp) || slot.channel != m->channel || slot.encoded.encoded() != m->message) {
                slot.timestamp = m->timestamp;
                slot.channel = m->channel;
                slot.encoded.reset(m->message);
                slot.line = {};
                slot.line.arrived = initial ? 0 : now;
                while (!(channels[slot.line.type].mask & (1u << std::min(m->channel, 15u))))
                    ++slot.line.type;
                FILETIME local{};
                SYSTEMTIME t{};
                if (FileTimeToLocalFileTime(&m->timestamp, &local) && FileTimeToSystemTime(&local, &t)) {
                    slot.line.time = std::format("[{:02}:{:02}] ", t.wHour, t.wMinute);
                }
                changed = true;
            }
            if (slot.line.text.empty() && !slot.encoded.string().empty()) {
                slot.line.text = slot.encoded.string();
                changed = true;
            }
        }
        initial = false;
        if (!changed)
            return;
        std::vector<Message> snapshot;
        for (size_t i = 0; i < slots.size(); ++i) {
            const auto &line = slots[(log.next + i) % slots.size()].line;
            if (!line.text.empty())
                snapshot.push_back(line);
        }
        std::lock_guard lock(guard);
        messages.swap(snapshot);
        ++revision;
    }

    void DrawPage()
    {
        using namespace GwUi;
        BeginCard("Chat panel", ICON_FA_COMMENTS);
        Toggle("Use Companion chat", &options.enabled, "Switch off to restore the game's chat and interactive links.");
        Note("Enter to type. Click the channel name to change it. For whispers, type Name,message. Use / for commands.");
        Note("Right-click a tab for filters. Drag the gold corner to resize. Backslash hides the panel.");
        if (ImGui::Button("Reset panel size")) {
            options.width = 550;
            options.height = 266;
        }
        EndCard();
    }

    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    float scroll = 0;
    int channel = 0, editing_tab = 0;
    char draft[512]{}, tab_name[64]{};
    bool rename_focus = false;
    std::array<ULONGLONG, max_tabs> read_at{};

    // Local pixel coordinates shared by the panel and its menus.
    struct Canvas
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetWindowPos();
        ImFont *font = Fonts::Quest();
        ImVec2 p(float x, float y) const { return {origin.x + x, origin.y + y}; }
        void box(float x, float y, float w, float h, ImU32 c) const { dl->AddRectFilled(p(x, y), p(x + w, y + h), c); }
        void outline(float x, float y, float w, float h, ImU32 c) const { dl->AddRect(p(x, y), p(x + w, y + h), c); }
        void label(float x, float y, const char *s, ImU32 color = white, float size = 16) const
        {
            dl->AddText(font, size, p(x + 1, y + 1), IM_COL32(0, 0, 0, 235), s);
            dl->AddText(font, size, p(x, y), color, s);
        }
        bool hover(float x, float y, float w, float h) const { return ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p(x, y), p(x + w, y + h)); }
        bool hit(float x, float y, float w, float h) const { return hover(x, y, w, h) && ImGui::IsMouseClicked(0); }
        void check(float y, const char *text, bool &value, float width) const
        {
            const bool over = hover(4, y, width - 8, 21);
            if (over && ImGui::IsMouseClicked(0))
                value = !value;
            const auto asset = value ? "gw2/options/check_on.png" : "gw2/options/check_off.png";
            if (auto t = Textures::FromAsset(asset); t && *t) {
                dl->AddImage(*t, p(-3, y - 6), p(29, y + 26));
            }
            label(24, y + 2, text, over ? cream : white, width < 200 ? 15.f : 16.f);
        }
        void menu(float width, float height) const
        {
            box(0, 0, width, height, IM_COL32(34, 32, 33, 255));
            outline(0, 0, width, height, white);
            outline(1, 1, width - 2, height - 2, IM_COL32(162, 160, 159, 208));
        }
        void choice(float y, const char *title, int &index, std::span<const char *const> items) const
        {
            label(6, y + 3, title);
            ImGui::SetCursorScreenPos(p(155, y));
            ImGui::SetNextItemWidth(189);
            if (ImGui::BeginCombo(title, items[index], ImGuiComboFlags_NoArrowButton)) {
                for (int i = 0; i < static_cast<int>(items.size()); ++i) {
                    if (ImGui::Selectable(items[i], i == index))
                        index = i;
                }
                ImGui::EndCombo();
            }
            outline(155, y, 189, 23, IM_COL32(78, 75, 77, 255));
            dl->AddTriangleFilled(p(328, y + 9), p(339, y + 9), p(333, y + 15), white);
        }
    };

    void Preferences()
    {
        const Canvas c;
        c.menu(350, 135);
        static constexpr const char *sizes[] = {"Small", "Medium", "Large", "Extra Large"};
        static constexpr const char *fades[] = {"10 seconds", "30 seconds", "1 minute", "Never"};
        c.choice(5, "Text Size:", options.size, sizes);
        c.choice(28, "Message Fade:", options.fade, fades);
        c.check(49, "Show Timestamps", options.timestamps, 350);
        c.check(70, "Show Channel Tag", options.tags, 350);
        c.check(91, "Show Text Shadows", options.shadows, 350);
        c.check(112, "Show Messages When Hidden", options.recent, 350);
    }

    void TabMenu()
    {
        const Canvas c;
        auto &tab = options.tabs[editing_tab];
        c.menu(182, 294);
        ImGui::SetCursorScreenPos(c.p(5, 5));
        ImGui::SetNextItemWidth(172);
        if (rename_focus)
            ImGui::SetKeyboardFocusHere();
        rename_focus = false;
        if (ImGui::InputText("##name", tab_name, sizeof(tab_name), ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue))
            ImGui::CloseCurrentPopup();
        if (tab_name[0])
            tab.name = tab_name;
        c.check(30, "Flash on Unread Messages", tab.flash, 182);
        c.box(6, 60, 170, 1, IM_COL32_BLACK);
        c.box(6, 195, 170, 1, IM_COL32_BLACK);
        int i = 0;
        for (const auto &ch : channels) {
            const unsigned bit = 1u << i;
            bool show = (tab.channels & bit) != 0;
            c.check(71.f + 21 * i + (i >= 6 ? 12 : 0), ch.name, show, 182);
            tab.channels = show ? tab.channels | bit : tab.channels & ~bit;
            ++i;
        }
    }

    void History(const Canvas &c, float w, float h, ULONGLONG now)
    {
        constexpr float sizes[] = {13, 15, 17, 20};
        constexpr ULONGLONG times[] = {10000, 30000, 60000, 0};
        const auto size = sizes[options.size];
        const auto duration = times[options.fade];
        const bool closed = options.collapsed;
        if (closed && !options.recent)
            return;
        auto &tab = options.tabs[options.selected];
        auto *dl = c.dl;
        const float width = w - 28, height = h - 53;
        // Scroll by visual lines. Cache line breaks so a long, wrapped entry
        // can be read all the way to its first line without reflow every frame.
        struct Layout
        {
            size_t index;
            std::string text;
            float offset, height;
        };
        static std::vector<Layout> rows;
        static float total = 0;
        auto key = std::tuple(revision, width, size, tab.channels, options.timestamps, options.tags, c.font);
        static decltype(key) previous;
        if (key != previous) {
            rows.clear();
            total = 0;
            for (size_t i = 0; i < messages.size(); ++i) {
                const auto &line = messages[i];
                if (!(tab.channels & (1u << line.type)))
                    continue;
                std::string text;
                if (options.timestamps)
                    text += line.time;
                if (options.tags)
                    text += std::format("[{}] ", channels[line.type].name);
                text += line.text;
                const float pixels = c.font->CalcTextSizeA(size, FLT_MAX, width, text.c_str()).y;
                rows.push_back({i, std::move(text), total, pixels});
                total += pixels;
            }
            previous = key;
        }
        const float limit = std::max(0.f, total - height);
        if (!closed && c.hover(0, 24, w, h - 49))
            scroll += ImGui::GetIO().MouseWheel * 3 * size;
        scroll = std::clamp(scroll, 0.f, limit);
        if (!closed) {
            c.box(8, 26, 2, height, IM_COL32(0, 0, 0, 187));
            if (limit > 0) {
                const float length = std::max(16.f, height * height / total);
                ImGui::SetCursorScreenPos(c.p(0, 26));
                ImGui::InvisibleButton("##scroll", {17, height});
                if (ImGui::IsItemActive()) {
                    const auto t = (ImGui::GetMousePos().y - c.p(0, 26).y - length / 2) / (height - length);
                    scroll = std::round(limit * (1.f - std::clamp(t, 0.f, 1.f)));
                }
                c.box(6, 26 + (height - length) * (1 - scroll / limit), 6, length, IM_COL32(186, 175, 131, 165));
            }
        }
        dl->PushClipRect(c.p(19, 26), c.p(w - 3, h - 27), true);
        const float start = h - 27 - total + (closed ? 0 : scroll);
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            const float y = start + it->offset;
            if (y + it->height <= 26)
                break;
            if (y >= h - 27)
                continue;
            const auto &line = messages[it->index];
            const auto age = now - std::min(now, line.arrived);
            if (closed && duration && (!line.arrived || age >= duration))
                continue;
            const int a = closed && duration && duration - age < 1500 ? static_cast<int>((duration - age) * 255 / 1500) : 255;
            const auto color = (channels[line.type].color & 0xffffff) | IM_COL32(0, 0, 0, a);
            if (options.shadows)
                dl->AddText(c.font, size, c.p(22, y + 1), IM_COL32(0, 0, 0, a), it->text.c_str(), nullptr, width);
            dl->AddText(c.font, size, c.p(21, y), color, it->text.c_str(), nullptr, width);
        }
        dl->PopClipRect();
    }

    void Panel(const Canvas &c, float w, float h)
    {
        c.dl->AddRectFilledMultiColor(c.p(0, 24), c.p(w, h), IM_COL32(14, 20, 23, 207), IM_COL32(32, 40, 44, 174), IM_COL32(15, 21, 24, 176),
                                      IM_COL32(3, 4, 6, 228));
        if (auto t = Textures::FromAsset("gw2/inventory/cloud_wash.png"); t && *t)
            c.dl->AddImage(*t, c.p(0, 24), c.p(w, h), {0, 1}, {1, 0}, IM_COL32(116, 142, 155, 106));
        c.box(w - 1, 0, 1, h, IM_COL32(0, 0, 0, 145));
        c.box(0, 0, 19, 24, IM_COL32(0, 0, 0, 205));
        if (auto t = Textures::FromAsset("gw2/inventory/icon_settings.png"); t && *t)
            c.dl->AddImage(*t, c.p(2, 3), c.p(18, 19), {.13f, .16f}, {.72f, .77f}, c.hover(0, 0, 20, 24) ? white : cream);
        ImGui::SetCursorScreenPos(c.p(0, 0));
        if (ImGui::InvisibleButton("##gear", {20, 24}))
            ImGui::OpenPopup("Options");
        ImGui::SetNextWindowPos(c.p(0, 22));
        ImGui::SetNextWindowSize({350, 135});
        if (ImGui::BeginPopup("Options", flags & ~ImGuiWindowFlags_NoFocusOnAppearing)) {
            Preferences();
            ImGui::EndPopup();
        }
        ImGui::SetCursorScreenPos(c.p(w - 17, 0));
        ImGui::InvisibleButton("##resize", {17, 17});
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
        if (ImGui::IsItemActive()) {
            const auto delta = ImGui::GetIO().MouseDelta;
            options.width = std::clamp(w + delta.x, 360.f, std::max(360.f, ImGui::GetIO().DisplaySize.x));
            options.height = std::clamp(h - delta.y, 160.f, std::max(160.f, ImGui::GetIO().DisplaySize.y - 60));
        }
        for (float i : {6.f, 11.f}) {
            c.dl->AddLine(c.p(w - i - 2, 2), c.p(w - 2, i + 2), IM_COL32_BLACK, 4);
            c.dl->AddLine(c.p(w - i - 1, 1), c.p(w - 1, i + 1), IM_COL32(224, 195, 99, 255), 1.6f);
        }
    }

    void Tabs(const Canvas &c, float w, ULONGLONG now)
    {
        const int n = static_cast<int>(options.tabs.size());
        const float cap = std::floor((w - 65) / n);
        float x = 20;
        int remove = -1;
        read_at[options.selected] = now;
        ImVec2 menu_pos{};
        for (int i = 0; i < n; ++i) {
            const auto &tab = options.tabs[i];
            const bool active = i == options.selected;
            const auto len = c.font->CalcTextSizeA(16, FLT_MAX, 0, tab.name.c_str()).x;
            const float width = std::min(cap, std::max(70.f, len + 44));
            const bool hover = c.hover(x, 0, width, 24);
            if (active) {
                c.dl->PushClipRect(c.p(x, -22), c.p(x + width, 25), false);
                const auto blue = IM_COL32(36, 46, 49, 188);
                c.dl->AddRectFilledMultiColor(c.p(x, -22), c.p(x + width, 0), 0, 0, blue, blue);
                c.box(x, 0, width, 24, blue);
                c.box(x, 0, 1, 25, IM_COL32(210, 210, 210, 142));
                c.box(x + width - 1, 0, 1, 25, IM_COL32(210, 210, 210, 142));
                c.dl->PopClipRect();
                c.dl->AddTriangleFilled(c.p(x + 9, 10), c.p(x + 17, 10), c.p(x + 13, 14), cream);
                if (n > 1) {
                    auto col = c.hover(x + width - 17, 0, 17, 24) ? white : cream;
                    for (float d : {-3.f, 3.f})
                        c.dl->AddLine(c.p(x + width - 15, 11 + d), c.p(x + width - 9, 11 - d), col, 2);
                }
            }
            else {
                const bool unread =
                    tab.flash && std::ranges::any_of(messages, [&](const Message &m) { return m.arrived > read_at[i] && (tab.channels & (1u << m.type)); });
                c.box(x, 0, width, 24, hover ? IM_COL32(44, 46, 47, 218) : IM_COL32(0, 0, 0, 195));
                if (unread)
                    c.box(x, 0, width, 24, IM_COL32(220, 162, 57, static_cast<int>(82 + 55 * std::sin(now * .005))));
                c.box(x, 0, 1, 24, IM_COL32(89, 86, 81, 80));
                c.box(x, 24, width, 1, IM_COL32(232, 232, 232, 194));
            }
            const float pad = active ? std::min(21.f, width * .35f) : 4;
            c.dl->PushClipRect(c.p(x + pad, 0), c.p(x + width - pad, 24), true);
            c.label(x + std::max(pad, (width - len) * .5f), 2, tab.name.c_str());
            c.dl->PopClipRect();
            if (hover && (ImGui::IsMouseClicked(1) || (active && c.hit(x, 0, 20, 24)))) {
                editing_tab = i;
                rename_focus = true;
                strcpy_s(tab_name, tab.name.size() < sizeof(tab_name) ? tab.name.c_str() : "New tab");
                ImGui::OpenPopup("Tab");
            }
            else if (hover && ImGui::IsMouseClicked(0)) {
                if (active && n > 1 && c.hit(x + width - 17, 0, 17, 24))
                    remove = i;
                else
                    options.selected = i;
                scroll = 0;
            }
            if (i == editing_tab)
                menu_pos = c.p(x + 4, -45);
            x += width;
        }
        c.dl->AddRectFilledMultiColor(c.p(x, 0), c.p(w - 16, 24), IM_COL32(0, 0, 0, 164), 0, 0, IM_COL32(0, 0, 0, 164));
        c.dl->AddRectFilledMultiColor(c.p(x, 24), c.p(w, 25), white, 0, 0, white);
        if (remove >= 0) {
            options.tabs.erase(options.tabs.begin() + remove);
            for (int i = remove; i < n - 1; ++i)
                read_at[i] = read_at[i + 1];
            options.selected = std::min(remove, n - 2);
        }
        if (n < max_tabs) {
            const auto col = c.hover(x, 0, 24, 24) ? white : cream;
            c.box(x + 7, 10, 10, 2, col);
            c.box(x + 11, 6, 2, 10, col);
            if (c.hit(x, 0, 24, 24)) {
                options.tabs.emplace_back();
                options.selected = n;
                scroll = 0;
            }
        }
        ImGui::SetNextWindowPos(menu_pos);
        ImGui::SetNextWindowSize({182, 294});
        if (ImGui::BeginPopup("Tab", flags & ~ImGuiWindowFlags_NoFocusOnAppearing)) {
            TabMenu();
            ImGui::EndPopup();
        }
    }

    void Input(const Canvas &c, float w, float h)
    {
        const auto &ch = channels[channel];
        const auto name = std::format("[{}]", ch.name);
        const float left = std::max(70.f, 36 + c.font->CalcTextSizeA(16, FLT_MAX, 0, name.c_str()).x);
        c.label(32, h - 20, name.c_str(), ch.color, 16);
        ImGui::SetCursorScreenPos(c.p(29, h - 25));
        if (ImGui::InvisibleButton("##channel", {left - 29, 25}))
            ImGui::OpenPopup("Channel");
        ImGui::SetNextWindowPos(c.p(27, h - 164));
        ImGui::SetNextWindowSize({117, 139});
        if (ImGui::BeginPopup("Channel", flags & ~ImGuiWindowFlags_NoFocusOnAppearing)) {
            const Canvas menu;
            menu.menu(117, 139);
            for (int i = 0; channels[i].prefix; ++i) {
                const float y = 4.f + i * 22;
                if (menu.hover(3, y, 111, 22))
                    menu.box(3, y, 111, 22, IM_COL32(128, 115, 74, 175));
                menu.label(10, y + 3, channels[i].name, channels[i].color);
                if (menu.hit(3, y, 111, 22)) {
                    channel = i;
                    focus = true;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }
        c.box(left, h - 25, w - left, 25, IM_COL32(0, 0, 0, 96));
        c.outline(left, h - 25, w - left, 25, IM_COL32(0, 0, 0, 215));
        ImGui::SetCursorScreenPos(c.p(left + 1, h - 24));
        ImGui::SetNextItemWidth(w - left - 2);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
        if (focus.exchange(false))
            ImGui::SetKeyboardFocusHere();
        const bool send = ImGui::InputTextWithHint("##chat", channel == 5 ? "Name,message" : "", draft, sizeof(draft),
                                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll);
        ImGui::PopStyleColor();
        if (ImGui::IsItemEdited())
            error.clear();
        if (send && draft[0]) {
            auto line = Text::Wide(draft);
            if (!line.empty() && line.front() != '/')
                line.insert(line.begin(), ch.prefix);
            if (line.size() > 120 || line.empty())
                error = "Chat limit is 119 characters.";
            else if (line.front() == '"' && (line.find(',') == std::wstring::npos || line.find(',') <= 1 || line.back() == ','))
                error = "Whisper format is Name,message";
            else {
                outgoing = std::move(line);
                error.clear();
                draft[0] = 0;
                scroll = 0;
            }
        }
        if (!error.empty())
            c.label(left, h - 43, error.c_str(), IM_COL32(255, 132, 97, 255));
    }

    void Bubble(const Canvas &c, float y)
    {
        const bool over = c.hover(0, y - 6, 29, 25);
        const auto col = over ? white : cream;
        c.dl->AddRectFilled(c.p(8, y), c.p(25, y + 14), col, 2);
        c.dl->AddTriangleFilled(c.p(12, y + 13), c.p(15, y + 17), c.p(18, y + 13), col);
        const float a = options.collapsed ? 19.f : 14.f, b = 33 - a;
        c.dl->AddTriangleFilled(c.p(a, y + 3), c.p(b, y + 7), c.p(a, y + 11), IM_COL32(33, 34, 32, 255));
        if (over) {
            ImGui::SetNextWindowPos({19, c.p(0, y).y - 44});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {5, 5});
            ImGui::SetTooltip("Show/Hide Chat Panel [\\]");
            ImGui::PopStyleVar();
            if (ImGui::IsMouseClicked(0))
                toggle = true;
        }
    }

    void DrawChat()
    {
        if (options.tabs.empty()) {
            constexpr unsigned guild = 1u << 1, alliance = 1u << 2, party = 1u << 3, whisper = 1u << 5;
            constexpr unsigned emotes = 1u << 7, warnings = 1u << 8, game = 1u << 9;
            options.tabs = {{"General"}, {"Party", party | whisper}, {"Guild", guild | alliance | whisper}, {"Game", emotes | warnings | game}};
        }
        if (options.tabs.size() > max_tabs)
            options.tabs.resize(max_tabs);
        options.selected = std::clamp(options.selected, 0, static_cast<int>(options.tabs.size()) - 1);
        options.size = std::clamp(options.size, 0, 3);
        options.fade = std::clamp(options.fade, 0, 3);
        if (toggle.exchange(false))
            options.collapsed = !options.collapsed;
        if (focus.load())
            options.collapsed = false;
        const auto display = ImGui::GetIO().DisplaySize;
        const float w = std::round(std::clamp(options.width, 360.f, std::max(360.f, display.x)));
        const float h = std::round(std::clamp(options.height, 160.f, std::max(160.f, display.y - 60)));
        const float bottom = display.y - std::round(39 * display.y / 1080);
        const bool closed = options.collapsed;
        const auto now = GetTickCount64();
        ImGui::PushFont(Fonts::Quest(), 16.f / ImGui::GetStyle().FontScaleMain);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1, 1});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {5, 3});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(5, 5, 7, 255));
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, IM_COL32(114, 105, 143, 190));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(30, 29, 30, 255));
        ImGui::SetNextWindowPos({0, bottom - (closed ? 25 : h)});
        ImGui::SetNextWindowSize(closed ? ImVec2(29, 25) : ImVec2(w, h));
        if (ImGui::Begin("##ChatPane", nullptr, flags)) {
            Canvas c;
            std::lock_guard lock(guard);
            if (closed) {
                Bubble(c, 7);
                c.dl = ImGui::GetBackgroundDrawList();
                c.origin = {0, bottom - h};
                History(c, w, h, now);
            }
            else {
                Panel(c, w, h);
                Tabs(c, w, now);
                History(c, w, h, now);
                Input(c, w, h);
                Bubble(c, h - 18);
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(5);
        ImGui::PopFont();
    }
} // namespace

void ChatPane::Init()
{
    Settings::Register(Name(), &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Channels, tabs and message history", DrawPage, 13.6f);
}

void ChatPane::Update(float)
{
    std::wstring send;
    {
        std::lock_guard lock(guard);
        send.swap(outgoing);
    }
    if (!send.empty() && !GW::Chat::SendChat(static_cast<char>(send.front()), send.c_str() + 1)) {
        std::lock_guard lock(guard);
        error = "The game could not send your message.";
    }
    const auto log = GW::Chat::GetChatLog();
    ready = options.enabled && log && !GW::Chat::GetIsTyping() && !GW::Map::GetIsInCinematic() &&
            GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading && GW::UI::GetIsUIDrawn();
    SetHidden(ready);
    const auto now = GetTickCount64();
    if (ready && now - last_poll >= 80) {
        ReadLog(*log, now);
        last_poll = now;
    }
}

bool ChatPane::WndProc(UINT msg, WPARAM key, LPARAM bits)
{
    if (ready && msg == WM_CHAR && ((key == VK_RETURN && focus) || (key == '\\' && toggle)))
        return true;
    if (!ready || msg != WM_KEYDOWN || (bits & (1L << 30)) || (GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000) ||
        (GetKeyState(VK_SHIFT) & 0x8000))
        return false;
    if (key == VK_OEM_5)
        toggle = true;
    else if (key == VK_RETURN)
        focus = true;
    else
        return false;
    return true;
}

void ChatPane::Draw(IDirect3DDevice9 *)
{
    if (ready)
        DrawChat();
    else {
        focus = false;
        toggle = false;
    }
}

void ChatPane::Shutdown()
{
    ready = false;
    SetHidden(false);
}
