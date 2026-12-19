#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/GameEntities/Frame.h>
#include <deque>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/Settings.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "../ui/HudLayout.h"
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
        ImU32 body = white;
    };
    constexpr ChannelInfo channels[] = {{"Say", 1u << CHANNEL_ALL, IM_COL32(136, 255, 136, 255), '!'},
                                        {"Guild", 1u << CHANNEL_GUILD, IM_COL32(255, 187, 68, 255), '@', IM_COL32(255, 238, 170, 255)},
                                        {"Alliance", 1u << CHANNEL_ALLIANCE, IM_COL32(255, 153, 68, 255), '%', IM_COL32(255, 221, 170, 255)},
                                        {"Party", 1u << CHANNEL_GROUP, IM_COL32(51, 170, 221, 255), '#', IM_COL32(187, 238, 255, 255)},
                                        {"Trade", 1u << CHANNEL_TRADE, IM_COL32(238, 102, 85, 255), '$', IM_COL32(255, 221, 204, 255)},
                                        {"Whisper", 1u << CHANNEL_WHISPER, IM_COL32(255, 102, 221, 255), '"', IM_COL32(255, 204, 238, 255)},
                                        {"Allies", 1u << CHANNEL_ALLIES, IM_COL32(162, 216, 238, 255)},
                                        {"Emotes", 1u << CHANNEL_EMOTE, IM_COL32(192, 194, 198, 255)},
                                        {"Warnings", (1u << CHANNEL_WARNING) | (1u << CHANNEL_MODERATOR), IM_COL32(255, 34, 0, 255)},
                                        {"Game Messages", 0xffffu, IM_COL32(221, 255, 119, 255)}};
    // Local chat covers the whole district in an outpost. It shares the
    // Say filter and send prefix, but uses the Map palette there.
    constexpr ChannelInfo district{"Map", 1u << CHANNEL_ALL, IM_COL32(238, 102, 85, 255), '!', IM_COL32(255, 221, 204, 255)};
    std::atomic<bool> in_outpost = false;
    constexpr int max_tabs = 6;
    ChatPane::Options options;
    bool hidden = false;
    std::atomic<bool> ready = false, focus = false, toggle = false;

    struct Message
    {
        int type;
        std::string time, text;
        ULONGLONG arrived;
        bool map_chat = false;
        bool unheard = false;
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

    // Let the game queue, time and dismiss messages. Only skin a line once its
    // actual label is visible inside a native dialogue or notification panel.
    struct Dialogue
    {
        EncString speaker, body;
        ULONGLONG received;
        uint32_t label_id = 0;
        ULONGLONG next_lookup = 0;
        bool finished = false;
        bool notice = false;
    };
    struct DialogueView
    {
        ImVec2 min, max;
        std::string speaker, body;
        float body_inset = 0;
        float right_inset = 0;
    };
    GW::HookEntry dialogue_hook;
    std::deque<Dialogue> pending_dialogues;
    // Two dialogue queues and the separate on-screen notification queue.
    using DialogueViews = std::array<DialogueView, 3>;
    DialogueViews dialogue_views;

    void OnDialogue(GW::HookStatus *status, GW::UI::UIMessage message, void *data, void *)
    {
        if (status->blocked || !data)
            return;
        const auto packet = message == GW::UI::UIMessage::kDialogueMessage ? static_cast<GW::UI::UIPacket::kDialogueMessage *>(data) : nullptr;
        const auto body = packet ? packet->message : *static_cast<wchar_t **>(data);
        const bool notice = !packet || !packet->sender || !*packet->sender;
        if (!body || !*body || !(notice ? options.style_notifications : options.style_dialogue))
            return;
        if (pending_dialogues.size() >= 16)
            pending_dialogues.pop_front();
        auto &line = pending_dialogues.emplace_back();
        line.received = GetTickCount64();
        line.notice = notice;
        if (notice) {
            line.body.SetSanitiseCallback([](std::wstring text) {
                for (const auto tag : {L"<brx>", L"<br>", L"<br/>", L"<li>", L"<bullet>"})
                    text = Text::Replace(std::move(text), tag, L"\n");
                return Text::StripTags(std::move(text));
            });
        }
        else
            line.speaker.reset(packet->sender);
        line.body.reset(body);
    }

    bool Shown(GW::UI::Frame *frame)
    {
        return frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible();
    }

    // The bounty queue raises kDialogueMessageUpdated without sending a
    // kOnScreenMessage. Its panel contains one text control per reward.
    GW::UI::Frame *NoticePanel(ULONGLONG now)
    {
        constexpr uint32_t queue_hash = 2464483101u;
        static uint32_t queue_id = 0;
        static ULONGLONG next_search = 0;
        auto queue = queue_id ? GW::UI::GetFrameById(queue_id) : nullptr;
        if (!queue || queue->relation.frame_hash_id != queue_hash) {
            if (now < next_search)
                return nullptr;
            next_search = now + 1000;
            queue_id = 0;
            for (uint32_t id = 1; id < 4096; ++id) {
                queue = GW::UI::GetFrameById(id);
                if (queue && queue->relation.frame_hash_id == queue_hash) {
                    queue_id = id;
                    break;
                }
            }
        }
        if (!queue_id || !Shown(queue))
            return nullptr;
        const auto panel = GW::UI::GetChildFrame(queue, 0);
        return Shown(panel) && panel->template_type == 4 ? panel : nullptr;
    }

    // Copy the label while the native control is still valid. Never keep
    // game-owned strings or control pointers for the render thread.
    bool CopyNoticeText(GW::UI::Frame *label, wchar_t (&buffer)[1024])
    {
        __try {
            const auto text = static_cast<GW::MultiLineTextLabelFrame *>(label)->GetDecodedLabel();
            if (!text || !*text)
                return false;
            const auto length = wcsnlen(text, 1024);
            if (length == 1024)
                return false;
            wmemcpy(buffer, text, length + 1);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void ReadNotice(ULONGLONG now, DialogueViews &views)
    {
        static uint32_t current_id = 0;
        static ULONGLONG next_read = 0;
        static std::string body;
        const auto panel = NoticePanel(now);
        if (!panel) {
            current_id = 0;
            return;
        }
        const auto a = panel->position.GetTopLeftOnScreen(panel);
        const auto b = panel->position.GetBottomRightOnScreen(panel);
        if (!(b.x > a.x && b.y > a.y))
            return;
        for (const auto &existing : views) {
            if (!existing.body.empty() && existing.min.x == a.x && existing.min.y == a.y)
                return;
        }
        if (panel->frame_id != current_id || now >= next_read) {
            next_read = now + 100;
            struct Row {
                float y;
                std::string text;
            };
            std::vector<Row> rows;
            const bool was_empty = body.empty();
            body.clear();
            // Row offsets do not indicate display order. Match labels under
            // this panel only, then sort by their actual screen positions.
            for (uint32_t id = 1; id < 4096; ++id) {
                const auto label = GW::UI::GetFrameById(id);
                if (!Shown(label) || label->template_type != 7)
                    continue;
                auto parent = GW::UI::GetParentFrame(label);
                for (int level = 0; level < 2 && Shown(parent) && parent != panel; ++level)
                    parent = GW::UI::GetParentFrame(parent);
                if (parent != panel)
                    continue;
                const auto top = label->position.GetTopLeftOnScreen(label);
                wchar_t buffer[1024];
                if (!(top.y >= a.y && top.y < b.y) || !CopyNoticeText(label, buffer)) {
                    rows.clear();
                    break;
                }
                auto text = Text::Utf8(Text::StripTags(buffer));
                if (!text.empty())
                    rows.push_back({top.y, std::move(text)});
            }
            std::ranges::sort(rows, {}, &Row::y);
            for (const auto &row : rows) {
                if (!body.empty())
                    body += '\n';
                body += row.text;
            }
            if (current_id != panel->frame_id || was_empty != body.empty())
                Log::Log("notice: panel %u, %zu rows, %.0f x %.0f", panel->frame_id, rows.size(), b.x - a.x, b.y - a.y);
            current_id = panel->frame_id;
        }
        if (!body.empty())
            views[2] = {{a.x, a.y}, {b.x, b.y}, {}, body};
    }

    // The global text lookup can return another copy of a queued line.
    // Prefer the visible body in either NPC queue when it matches.
    GW::UI::Frame *VisibleBody(GW::UI::Frame *queue, const wchar_t *body)
    {
        if (!Shown(queue))
            return nullptr;
        const auto panel = GW::UI::GetChildFrame(queue, 0);
        if (!Shown(panel))
            return nullptr;
        const auto label = GW::UI::GetChildFrame(panel, 1);
        if (!Shown(label) || label->template_type != 7)
            return nullptr;
        const auto encoded = static_cast<GW::MultiLineTextLabelFrame *>(label)->GetEncodedLabel();
        return encoded && wcsstr(encoded, body) ? label : nullptr;
    }

    void UpdateDialogue()
    {
        const auto now = GetTickCount64();
        const bool loading = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading;
        if (loading)
            pending_dialogues.clear();
        std::erase_if(pending_dialogues, [now](const Dialogue &line) {
            return line.finished || !(line.notice ? options.style_notifications : options.style_dialogue) ||
                   (!line.label_id && now - line.received > (line.notice ? 15000 : 60000));
        });
        DialogueViews views{};
        const bool hud = !loading && GW::UI::GetIsUIDrawn() && !GW::Map::GetIsInCinematic() && !GW::UI::GetIsWorldMapShowing();
        if (hud && !pending_dialogues.empty()) {
            const std::array queues{GW::UI::GetFrameByLabel(L"NpcDialogue1"), GW::UI::GetFrameByLabel(L"NpcDialogue2"),
                                    GW::UI::GetFrameByLabel(L"NotifyText")};
            for (auto &line : pending_dialogues) {
                const auto &speaker = line.speaker.string();
                const auto &body = line.body.string();
                if (body.empty() || (!line.notice && speaker.empty()))
                    continue;
                auto label = line.label_id ? GW::UI::GetFrameById(line.label_id) : nullptr;
                if (!Shown(label)) {
                    if (now < line.next_lookup)
                        continue;
                    line.next_lookup = now + 100;
                    const auto message = line.body.encoded().c_str();
                    label = line.notice ? nullptr : VisibleBody(queues[0], message);
                    if (!line.notice && !label)
                        label = VisibleBody(queues[1], message);
                    if (!label)
                        label = GW::UI::GetMultilineTextFrameByEncodedString(message, true);
                }
                if (!Shown(label)) {
                    line.finished = line.label_id != 0;
                    continue;
                }
                const auto panel = GW::UI::GetParentFrame(label);
                if (!Shown(panel) || (!line.notice && GW::UI::GetChildFrame(panel, 1) != label))
                    continue;
                auto queue = panel;
                for (int i = 0; i < 3 && Shown(queue) && std::ranges::find(queues, queue) == queues.end(); ++i)
                    queue = GW::UI::GetParentFrame(queue);
                const auto match = std::ranges::find(queues, queue);
                if (!Shown(queue) || match == queues.end())
                    continue;
                const auto encoded = static_cast<GW::MultiLineTextLabelFrame *>(label)->GetEncodedLabel();
                if (!encoded || !wcsstr(encoded, line.body.encoded().c_str())) {
                    line.finished = line.label_id != 0;
                    continue;
                }
                const auto a = panel->position.GetTopLeftOnScreen(panel);
                const auto b = panel->position.GetBottomRightOnScreen(panel);
                const float inset = label->position.GetTopLeftOnScreen(label).x - a.x;
                const float right = b.x - label->position.GetBottomRightOnScreen(label).x;
                if (!std::isfinite(inset) || !std::isfinite(right) || !(b.x > a.x && b.y > a.y))
                    continue;
                if (!line.label_id)
                    Log::Log("dialogue: matched %s panel %u (%.0f x %.0f), body insets %.0f / %.0f", line.notice ? "notice" : "NPC", panel->frame_id, b.x - a.x, b.y - a.y, inset, right);
                line.label_id = label->frame_id;
                views[match - queues.begin()] = {{a.x, a.y}, {b.x, b.y}, speaker, body, inset, right};
            }
        }
        if (hud && options.style_notifications)
            ReadNotice(now, views);
        std::lock_guard lock(guard);
        dialogue_views = std::move(views);
    }

    void PaintPanel(ImDrawList *draw, ImVec2 a, ImVec2 b)
    {
        draw->AddRectFilled(a, b, IM_COL32(11, 16, 19, 255));
        if (auto t = Textures::FromAsset("gw2/tooltip/background.png"); t && *t)
            draw->AddImage(*t, a, b, {0, .35f}, {1, .95f}, IM_COL32(194, 214, 218, 227));
        if (auto t = Textures::FromAsset("gw2/inventory/cloud_wash.png"); t && *t)
            draw->AddImage(*t, a, b, {0, 1}, {1, 0}, IM_COL32(128, 154, 164, 105));
    }

    void PanelEdges(ImDrawList *draw, ImVec2 a, ImVec2 b, float u)
    {
        draw->AddRect(a, b, IM_COL32(0, 0, 0, 245), 0, 0, 2);
        const ImVec2 close{b.x - 25 * u, a.y + 2 * u}, corner{b.x - 4 * u, a.y + 23 * u};
        const bool over = ImGui::IsMouseHoveringRect(close, corner, false);
        if (auto t = Textures::FromAsset(over ? "gw2/inventory/close_hover.png" : "gw2/inventory/close.png"); t && *t)
            draw->AddImage(*t, close, corner);
    }

    void DrawNotice(ImDrawList *draw, const DialogueView &view)
    {
        const auto a = view.min, b = view.max;
        const float width = b.x - a.x, height = b.y - a.y;
        if (width < 90 || height < 36 || width > 1000 || height > 400)
            return;
        std::vector<std::string_view> lines;
        for (auto part : std::views::split(std::string_view(view.body), '\n')) {
            std::string_view line(part.begin(), part.end());
            const auto first = line.find_first_not_of(" \t\r");
            if (first == line.npos)
                continue;
            line.remove_prefix(first);
            if (line.starts_with("•"))
                line.remove_prefix(sizeof("•") - 1);
            if (!line.empty())
                lines.push_back(line);
        }
        if (lines.empty())
            return;
        const bool list = lines.size() > 1;
        const float left = list ? 24.f : 12.f;
        const float wrap = width - left - 10;
        const float room = height - 27;
        auto *font = Fonts::Quest();
        float size = TextSizes::notification;
        if (!(size >= 12 && size <= 23))
            return;
        const auto measure = [&](std::string_view line) {
            return font->CalcTextSizeA(size, FLT_MAX, wrap, line.data(), line.data() + line.size()).y;
        };
        float total;
        for (;;) {
            total = -3;
            for (const auto line : lines)
                total += measure(line) + 3;
            if (total <= room)
                break;
            if (size <= 12)
                return;
            size = std::max(12.f, size - .5f);
        }
        draw->PushClipRect(a, b, true);
        PaintPanel(draw, a, b);
        float y = a.y + 21 + std::floor((room - total) * .5f);
        for (const auto line : lines) {
            if (list) {
                const ImVec2 centre{a.x + 13, y + size * .5f};
                GwUi::Diamond(draw, centre, 5, IM_COL32(230, 183, 85, 255));
                GwUi::Diamond(draw, centre, 2, IM_COL32(255, 246, 202, 255));
            }
            const auto end = line.data() + line.size();
            draw->AddText(font, size, {a.x + left + 1, y + 1}, IM_COL32_BLACK, line.data(), end, wrap);
            draw->AddText(font, size, {a.x + left, y}, IM_COL32(246, 244, 233, 255), line.data(), end, wrap);
            y += measure(line) + 3;
        }
        PanelEdges(draw, a, b, 1.f);
        draw->PopClipRect();
    }

    void DrawDialogue()
    {
        DialogueViews views;
        {
            std::lock_guard lock(guard);
            views = dialogue_views;
        }
        auto *draw = ImGui::GetBackgroundDrawList();
        for (const auto &view : views) {
            if (view.body.empty())
                continue;
            const auto a = view.min, b = view.max;
            const float width = b.x - a.x, height = b.y - a.y;
            // A newly created game frame can have NaN coordinates. A lower
            // bound alone lets NaN reach ImGui's glyph rasterizer.
            if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y) ||
                !(width > 0 && width <= ImGui::GetIO().DisplaySize.x &&
                  height > 0 && height <= ImGui::GetIO().DisplaySize.y))
                continue;
            if (view.speaker.empty()) {
                DrawNotice(draw, view);
                continue;
            }
            if (width < 240 || height < 55)
                continue;
            // GW sizes the window to the line. Only the native portrait
            // column indicates its scale (95px at normal interface size).
            const bool on_right = view.body_inset < 60 && view.right_inset >= 60 && view.right_inset <= height;
            const float column = on_right ? view.right_inset : view.body_inset;
            const bool has_portrait = column >= 60 && column < width;
            const float u = has_portrait ? std::min({column / 95.f, height / 105.f, 2.f}) : 1.f;
            const auto p = [&](float x, float y) { return ImVec2{a.x + x * u, a.y + y * u}; };
            const float left = has_portrait && !on_right ? 99.f * u : 14.f;
            const float wrap = width - left - (on_right ? 99.f * u : 14.f);
            if (wrap < 60.f)
                continue;
            const float header = std::min(43.f, height * .4f);
            const float body_room = height - header - 9.f;
            auto *title = Fonts::QuestBold();
            auto *text = Fonts::Quest();
            float name_size = TextSizes::dialogueSpeaker;
            float size = TextSizes::dialogueBody;
            if (!(name_size > 0 && name_size <= 50 && size > 0 && size <= 46))
                continue;
            const auto *name = view.speaker.c_str(), *body = view.body.c_str();
            const auto measure = [&] { return text->CalcTextSizeA(size, FLT_MAX, wrap, body).y; };
            while (size > 13 && measure() > body_room)
                size = std::max(13.f, size - .5f);
            while (name_size > 13 && title->CalcTextSizeA(name_size, FLT_MAX, 0, name).x > wrap - 20 * u)
                name_size = std::max(13.f, name_size - .5f);
            if (measure() > body_room || title->CalcTextSizeA(name_size, FLT_MAX, 0, name).x > wrap - 20 * u)
                continue; // Leave unusually long translations to the game.

            draw->PushClipRect(a, b, true);
            const auto paint = [&](ImVec2 from, ImVec2 to) {
                draw->PushClipRect(from, to, true);
                PaintPanel(draw, a, b);
                if (auto t = Textures::FromAsset("gw2/inventory/header_brush.png"); t && *t)
                    draw->AddImage(*t, p(0, 2), {b.x, a.y + header}, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, 188));
                draw->PopClipRect();
            };
            if (has_portrait) {
                const float x = on_right ? b.x - 85 * u : a.x + 13 * u;
                const ImVec2 portrait{x, a.y + 28 * u}, end{x + 72 * u, a.y + 100 * u};
                paint(a, {portrait.x, b.y});
                paint({portrait.x, a.y}, {end.x, portrait.y});
                paint({portrait.x, end.y}, {end.x, b.y});
                paint({end.x, a.y}, b);
                draw->AddRect(portrait, end, IM_COL32(191, 170, 127, 185));
            }
            else {
                paint(a, b);
            }
            PanelEdges(draw, a, b, u);
            const auto gold = IM_COL32(255, 220, 148, 255);
            GwUi::ShadowText(draw, title, name_size, {a.x + left, a.y + std::floor((header - name_size) * .5f)}, gold, name);
            const ImVec2 at{a.x + left, a.y + header + 2};
            draw->AddText(text, size, {at.x + 1, at.y + 1}, IM_COL32_BLACK, body, nullptr, wrap);
            draw->AddText(text, size, at, IM_COL32(246, 244, 233, 255), body, nullptr, wrap);
            draw->PopClipRect();
        }
    }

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
                slot.line.map_chat = slot.channel == CHANNEL_ALL && in_outpost;
                // Both localized "No one hears you" variants are logged as
                // game messages. Keep the filter, but paint them as errors.
                slot.line.unheard = m->message[0] == 0x87b || m->message[0] == 0x87c;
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
        Toggle("Style NPC dialogue", &options.style_dialogue, "Restyle timed story messages in their original windows.");
        Toggle("Style on-screen notifications", &options.style_notifications, "Use painted panels for objective and bounty messages.");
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
        void label(float x, float y, const char *s, ImU32 color = white, float size = TextSizes::chatMenu) const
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
            label(24, y + 2, text, over ? cream : white, TextSizes::chatMenu - (width < 200 ? 1.f : 0.f));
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
        const auto size = sizes[options.size] * TextSizes::chatHistory;
        const float spacing = size - 1;
        const auto duration = times[options.fade];
        const bool closed = options.collapsed;
        if (closed && !options.recent)
            return;
        auto &tab = options.tabs[options.selected];
        auto *dl = c.dl;
        const float width = w - 28, height = h - 51;
        // Scroll by visual lines. Cache line breaks so a long, wrapped entry
        // can be read all the way to its first line without reflow every frame.
        struct Layout
        {
            size_t index;
            std::string text;
            size_t prefix;
            float offset;
            ImU32 sender, body;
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
                const auto &ch = line.map_chat ? district : channels[line.type];
                std::string text;
                if (options.timestamps)
                    text += line.time;
                if (options.tags)
                    text += std::format("[{}] ", ch.name);
                size_t prefix = text.size();
                if (ch.prefix) {
                    const auto colon = line.text.find(':');
                    if (colon < 96 && colon < line.text.find('\n'))
                        prefix += colon;
                }
                text += line.text;
                const auto body = line.unheard ? IM_COL32(255, 34, 0, 255) : (ch.prefix ? ch.body : ch.color);
                // Wrap the entire line before coloring its two parts. A name
                // can itself wrap, and the next line must start at the margin.
                const char *begin = text.data(), *end = begin + text.size();
                const char *split = begin + prefix;
                while (begin < end) {
                    const char *stop = std::find(begin, end, '\n');
                    const char *next = stop == begin ? stop : c.font->CalcWordWrapPosition(size, begin, stop, width);
                    const auto count = static_cast<size_t>(std::clamp(split, begin, next) - begin);
                    rows.push_back({i, std::string(begin, next), count, total, ch.color, body});
                    total += spacing;
                    begin = next;
                    while (begin < stop && (*begin == ' ' || *begin == '\t'))
                        ++begin;
                    if (begin == stop && begin < end)
                        ++begin;
                }
            }
            previous = key;
        }
        const float limit = std::max(0.f, total - height);
        if (!closed && c.hover(0, 24, w, h - 49))
            scroll += ImGui::GetIO().MouseWheel * 3 * spacing;
        scroll = std::clamp(scroll, 0.f, limit);
        if (!closed) {
            c.box(8, 26, 2, height, IM_COL32(0, 0, 0, 187));
            if (limit > 0) {
                const float track = height - 38;
                for (int direction : {1, -1}) {
                    const float y = direction > 0 ? 34.f : h - 42;
                    const bool hot = c.hover(1, y - 2, 17, 14);
                    c.box(4, y, 12, 10, IM_COL32(0, 0, 0, 220));
                    dl->AddTriangleFilled(c.p(6, y + 5 + direction * 2), c.p(14, y + 5 + direction * 2),
                                          c.p(10, y + 5 - direction * 3), hot ? cream : IM_COL32(137, 130, 99, 255));
                    if (hot && ImGui::IsMouseClicked(0, true))
                        scroll = std::clamp(scroll + direction * spacing, 0.f, limit);
                }
                const float length = std::clamp(std::round(track * height / total), 22.f, track - 1);
                ImGui::SetCursorScreenPos(c.p(0, 44));
                ImGui::InvisibleButton("##scroll", {17, track});
                const float travel = track - length;
                float top = 44 + std::round(travel * (1 - scroll / limit));
                if (ImGui::IsItemActive()) {
                    static float grab = 0;
                    const float mouse = ImGui::GetMousePos().y - c.origin.y;
                    if (ImGui::IsItemActivated())
                        grab = mouse >= top && mouse < top + length ? mouse - top : length / 2;
                    top = std::clamp(mouse - grab, 44.f, 44.f + travel);
                    scroll = std::round(limit * (1 - (top - 44) / travel));
                }
                c.box(4, top - 1, 12, length + 2, IM_COL32(0, 0, 0, 195));
                c.box(5, top, 10, length, ImGui::IsItemHovered() ? cream : IM_COL32(126, 118, 90, 245));
                for (float dy : {-3.f, 0.f, 3.f})
                    c.box(7, std::floor(top + length / 2) + dy, 6, 1, IM_COL32_BLACK);
            }
        }
        dl->PushClipRect(c.p(19, 25), c.p(w - 3, h - 25), true);
        const float start = h - 27 - total + (closed ? 0 : scroll);
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            const float y = start + it->offset;
            if (y + spacing <= 25)
                break;
            if (y >= h - 27)
                continue;
            const auto &line = messages[it->index];
            const auto age = now - std::min(now, line.arrived);
            if (closed && duration && (!line.arrived || age >= duration))
                continue;
            const int a = closed && duration && duration - age < 1500 ? static_cast<int>((duration - age) * 255 / 1500) : 255;
            const char *first = it->text.data(), *split = first + it->prefix, *last = first + it->text.size();
            float x = 21;
            const auto draw = [&](const char *from, const char *to, ImU32 color) {
                if (from == to)
                    return;
                if (options.shadows) {
                    dl->AddText(c.font, size, c.p(x, y + 1), IM_COL32(0, 0, 0, a / 2), from, to);
                    dl->AddText(c.font, size, c.p(x + 1, y + 1), IM_COL32(0, 0, 0, a), from, to);
                }
                dl->AddText(c.font, size, c.p(x, y), (color & 0xffffff) | IM_COL32(0, 0, 0, a), from, to);
                dl->AddText(c.font, size, c.p(x, y), (color & 0xffffff) | IM_COL32(0, 0, 0, a / 3), from, to);
            };
            draw(first, split, it->sender);
            if (split != first)
                x += c.font->CalcTextSizeA(size, FLT_MAX, 0, first, split).x;
            draw(split, last, it->body);
        }
        dl->PopClipRect();
    }

    void Panel(const Canvas &c, float w, float h)
    {
        // Keep the brush grain visible over bright snow and let the scene
        // through on the right, where there is less ink in the reference.
        if (auto t = Textures::FromAsset("gw2/tooltip/background.png"); t && *t)
            c.dl->AddImage(*t, c.p(0, 24), c.p(w, h), {0, .39f}, {1, .98f}, IM_COL32(157, 189, 199, 186));
        c.dl->AddRectFilledMultiColor(c.p(0, 24), c.p(w, h), IM_COL32(8, 15, 20, 169), IM_COL32(12, 24, 31, 159),
                                      IM_COL32(6, 12, 16, 26), IM_COL32(1, 2, 4, 200));
        if (auto t = Textures::FromAsset("gw2/inventory/cloud_wash.png"); t && *t)
            c.dl->AddImage(*t, c.p(0, 24), c.p(w, h), {0, 1}, {1, 0}, IM_COL32(82, 102, 117, 106));
        c.box(w - 1, 0, 1, h, IM_COL32(0, 0, 0, 145));
        c.box(0, 0, 19, 24, IM_COL32(0, 0, 0, 220));
        const auto gear = c.hover(0, 0, 20, 24) ? "gw2/menu/menu_hover.png" : "gw2/menu/menu.png";
        if (auto t = Textures::FromAsset(gear); t && *t)
            c.dl->AddImage(*t, c.p(0, 1), c.p(20, 21));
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
        if (auto t = Textures::FromAsset("gw2/inventory/resize.png"); t && *t)
            c.dl->AddImage(*t, c.p(w - 124, 0), c.p(w, 124), {0, .96875f}, {.96875f, 0});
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
            const auto len = c.font->CalcTextSizeA(TextSizes::chatTab, FLT_MAX, 0, tab.name.c_str()).x;
            const float width = std::min(cap, std::max(70.f, len + 44));
            const bool hover = c.hover(x, 0, width, 24);
            if (active) {
                c.dl->PushClipRect(c.p(x, -22), c.p(x + width, 25), false);
                const auto blue = IM_COL32(36, 46, 49, 188);
                c.dl->AddRectFilledMultiColor(c.p(x, -22), c.p(x + width, 0), IM_COL32(36,46,49,0), IM_COL32(36,46,49,0), blue, blue);
                c.box(x, 0, width, 24, blue);
                if (auto t = Textures::FromAsset("gw2/inventory/cloud_wash.png"); t && *t)
                    c.dl->AddImage(*t, c.p(x, -19), c.p(x + width, 24), {.15f, 0}, {.4f, 1}, IM_COL32(112, 122, 128, 83));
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
                c.box(x, 0, width, 24, hover ? IM_COL32(44, 46, 47, 218) : IM_COL32(0, 0, 0, 213));
                if (unread)
                    c.box(x, 0, width, 24, IM_COL32(220, 162, 57, static_cast<int>(82 + 55 * std::sin(now * .005))));
                c.box(x, 0, 1, 24, IM_COL32(89, 86, 81, 80));
                c.box(x, 24, width, 1, IM_COL32(232, 232, 232, 194));
            }
            const float pad = active ? std::min(21.f, width * .35f) : 4;
            c.dl->PushClipRect(c.p(x + pad, 0), c.p(x + width - pad, 24), true);
            c.label(x + std::max(pad, (width - len) * .5f), (20.f - TextSizes::chatTab) / 2.f, tab.name.c_str(), white, TextSizes::chatTab);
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
            c.box(x + 5, 9, 14, 5, IM_COL32(0, 0, 0, 115));
            c.box(x + 10, 5, 5, 14, IM_COL32(0, 0, 0, 115));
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
        const auto &ch = channel == 0 && in_outpost ? district : channels[channel];
        const auto name = std::format("[{}]", ch.name);
        const float left = std::max(70.f, 36 + c.font->CalcTextSizeA(TextSizes::chatChannel, FLT_MAX, 0, name.c_str()).x);
        c.label(32, h - 12 - TextSizes::chatChannel / 2, name.c_str(), ch.color, TextSizes::chatChannel);
        ImGui::SetCursorScreenPos(c.p(29, h - 25));
        if (ImGui::InvisibleButton("##channel", {left - 29, 25}))
            ImGui::OpenPopup("Channel");
        ImGui::SetNextWindowPos(c.p(27, h - 164));
        ImGui::SetNextWindowSize({117, 139});
        if (ImGui::BeginPopup("Channel", flags & ~ImGuiWindowFlags_NoFocusOnAppearing)) {
            const Canvas menu;
            menu.menu(117, 139);
            for (int i = 0; channels[i].prefix; ++i) {
                const auto &entry = i == 0 && in_outpost ? district : channels[i];
                const float y = 4.f + i * 22;
                if (menu.hover(3, y, 111, 22))
                    menu.box(3, y, 111, 22, IM_COL32(128, 115, 74, 175));
                menu.label(10, y + 3, entry.name, entry.color);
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
        const auto field = ImGui::GetID("##chat");
        const auto tint = ImGui::GetActiveID() == field ? (ch.color & 0xffffff) | IM_COL32(0,0,0,92) : 0u;
        ImGui::PushStyleColor(ImGuiCol_FrameBg, tint);
        if (focus.exchange(false))
            ImGui::SetKeyboardFocusHere();
        ImGui::PushFont(Fonts::Quest(), TextSizes::chatInput / ImGui::GetStyle().FontScaleMain);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {5, (22.f - TextSizes::chatInput) / 2});
        const bool send = ImGui::InputTextWithHint("##chat", channel == 5 ? "Name,message" : "", draft, sizeof(draft),
                                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll);
        ImGui::PopStyleVar();
        ImGui::PopFont();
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
        const float bottom = display.y - std::round(39 * HudLayout::Scale(display.y));
        const bool closed = options.collapsed;
        const auto now = GetTickCount64();
        ImGui::PushFont(Fonts::Quest(), TextSizes::chatMenu / ImGui::GetStyle().FontScaleMain);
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
    GW::UI::RegisterUIMessageCallback(&dialogue_hook, GW::UI::UIMessage::kDialogueMessage, OnDialogue);
    GW::UI::RegisterUIMessageCallback(&dialogue_hook, GW::UI::UIMessage::kOnScreenMessage, OnDialogue);
    Settings::Register(Name(), &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Channels, tabs and message history", DrawPage, 13.6f);
}

void ChatPane::Update(float)
{
    UpdateDialogue();
    std::wstring send;
    {
        std::lock_guard lock(guard);
        send.swap(outgoing);
    }
    if (!send.empty() && !GW::Chat::SendChat(static_cast<char>(send.front()), send.c_str() + 1)) {
        std::lock_guard lock(guard);
        error = "The game could not send your message.";
    }
    in_outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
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
    DrawDialogue();
    if (ready)
        DrawChat();
    else {
        focus = false;
        toggle = false;
    }
}

void ChatPane::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&dialogue_hook);
    pending_dialogues.clear();
    ready = false;
    SetHidden(false);
}
