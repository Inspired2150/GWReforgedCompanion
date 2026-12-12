#include "../core/Common.h"

#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Item.h>

#include "../core/Log.h"
#include "../core/RenderProbe.h"
#include "FrameProbe.h"

#include <map>
#include <unordered_map>

namespace {
    GW::HookEntry command_entry;
    std::set<uint32_t> marked;
    bool has_mark = false;

    bool Shown(const GW::UI::Frame* frame)
    {
        return frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible();
    }

    int Depth(const GW::UI::Frame* frame)
    {
        int depth = 0;
        for (auto parent = frame->relation.GetParent(); parent && depth < 40; parent = parent->relation.GetParent()) {
            depth++;
        }
        return depth;
    }

    void Mark()
    {
        marked.clear();
        for (uint32_t id = 1; id < 4096; id++) {
            if (Shown(GW::UI::GetFrameById(id))) {
                marked.insert(id);
            }
        }
        has_mark = true;
        Log::Log("probe: marked %zu frames on screen", marked.size());
    }

    void Diff()
    {
        if (!has_mark) {
            Log::Log("probe: nothing marked yet, use /probe mark first");
            return;
        }
        size_t shown = 0;
        Log::Log("probe: frames on screen now that were not at the mark (id parent depth hash child type template state flags rect)");
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!Shown(frame) || marked.contains(id)) {
                continue;
            }
            const auto parent = frame->relation.GetParent();
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            Log::Log("probe: %4u parent %4u depth %2d hash %10u child %3u type %u/%u state 0x%X flags 0x%X callbacks %u tooltip %d rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", id, parent ? parent->frame_id : 0u, Depth(frame),
                     frame->relation.frame_hash_id, frame->child_offset_id, frame->type, frame->template_type, frame->frame_state, frame->visibility_flags, static_cast<unsigned>(frame->frame_callbacks.size()),
                     frame->tooltip_info != nullptr, top_left.x, top_left.y, bottom_right.x, bottom_right.y, bottom_right.x - top_left.x, bottom_right.y - top_left.y);
            shown++;
        }
        Log::Log("probe: %zu new frames", shown);
    }

    bool Within(const GW::UI::Frame* frame, const GW::UI::Frame* root)
    {
        int steps = 0;
        for (auto at = frame; at && steps < 60; at = at->relation.GetParent(), steps++) {
            if (at == root) {
                return true;
            }
        }
        return false;
    }

    // Everything below a frame, hidden or not, after the frames above it. `up` goes that many levels up first.
    void Tree(const uint32_t id_or_hash, const int up)
    {
        // a number past the frame table is a hash: the frames of a window are made again each time it opens, with new ids
        GW::UI::Frame* root = nullptr;
        if (id_or_hash < 4096) {
            root = GW::UI::GetFrameById(id_or_hash);
        }
        else {
            for (uint32_t other = 1; other < 4096 && !root; other++) {
                const auto frame = GW::UI::GetFrameById(other);
                if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->relation.frame_hash_id == id_or_hash && frame->IsVisible()) {
                    root = frame;
                }
            }
        }
        if (!root) {
            Log::Log("probe: no visible frame %u", id_or_hash);
            return;
        }
        const auto id = root->frame_id;
        Log::Log("probe: the frames above %u:", id);
        for (auto at = root; at; at = at->relation.GetParent()) {
            const auto top_left = at->position.GetTopLeftOnScreen(at);
            const auto bottom_right = at->position.GetBottomRightOnScreen(at);
            Log::Log("probe:   %4u depth %2d hash %10u state 0x%X rect %.0f,%.0f-%.0f,%.0f", at->frame_id, Depth(at), at->relation.frame_hash_id, at->frame_state, top_left.x, top_left.y, bottom_right.x, bottom_right.y);
        }
        for (int i = 0; i < up && root->relation.GetParent(); i++) {
            root = root->relation.GetParent();
        }
        Log::Log("probe: the whole tree below %u (id parent depth hash child type template state rect):", root->frame_id);
        size_t count = 0;
        for (uint32_t other = 1; other < 4096 && count < 600; other++) {
            const auto frame = GW::UI::GetFrameById(other);
            if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed() || !Within(frame, root)) {
                continue;
            }
            const auto parent = frame->relation.GetParent();
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            Log::Log("probe: %4u parent %4u depth %2d hash %10u child %3u type %u/%u state 0x%X rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", other, parent ? parent->frame_id : 0u, Depth(frame) - Depth(root), frame->relation.frame_hash_id,
                     frame->child_offset_id, frame->type, frame->template_type, frame->frame_state, top_left.x, top_left.y, bottom_right.x, bottom_right.y, bottom_right.x - top_left.x, bottom_right.y - top_left.y);
            count++;
        }
        Log::Log("probe: %zu frames in the tree", count);
    }

    // ---- /probe watch: frames and messages are written to the log as they happen ----
    GW::HookEntry watch_entry;
    bool watching = false;
    bool watch_registered = false; // the callbacks stay in place once made: taking them out while the game is dispatching to them crashed it
    ULONGLONG last_scan = 0;
    std::map<uint32_t, uint32_t> watched; // frame id -> hash, of the frames that were on screen at the last scan
    std::unordered_map<uint32_t, int> message_counts;

    bool Readable(const void* pointer)
    {
        MEMORY_BASIC_INFORMATION info{};
        if (reinterpret_cast<uintptr_t>(pointer) < 0x10000 || !VirtualQuery(pointer, &info, sizeof(info))) {
            return false;
        }
        return info.State == MEM_COMMIT && (info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)) && !(info.Protect & PAGE_GUARD)
            && reinterpret_cast<uintptr_t>(pointer) + 32 <= reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    }

    // Messages that come over and over (every frame, every mouse move) are written only the first few times, so that what you do stands out
    void OnWatchedMessage(GW::HookStatus*, const GW::UI::UIMessage message, void* wparam, void* lparam)
    {
        if (!watching) {
            return;
        }
        const auto id = static_cast<uint32_t>(message);
        if (++message_counts[id] > 6) {
            return;
        }
        if (message == GW::UI::UIMessage::kMouseClick2 && Readable(wparam)) {
            const auto packet = static_cast<const GW::UI::UIPacket::kMouseAction*>(wparam);
            Log::Log("probe: message 0x%X mouse action on frame %u child 0x%X state %u", id, packet->frame_id, packet->child_offset_id, static_cast<uint32_t>(packet->current_state));
            return;
        }
        if (Readable(wparam)) {
            const auto words = static_cast<const uint32_t*>(wparam);
            Log::Log("probe: message 0x%X wparam %p [%08X %08X %08X %08X] lparam %p", id, wparam, words[0], words[1], words[2], words[3], lparam);
        }
        else {
            Log::Log("probe: message 0x%X wparam %p lparam %p", id, wparam, lparam);
        }
    }

    int frame_message_lines = 0;

    // The messages the game's frames get from the mouse: which frame, and what it is told
    void OnWatchedFrameMessage(GW::HookStatus*, const GW::UI::Frame* frame, const GW::UI::UIMessage message, void* wparam, void* lparam)
    {
        if (!watching || !frame || frame_message_lines > 300) {
            return;
        }
        const auto id = static_cast<uint32_t>(message);
        const auto parent = frame->relation.GetParent();
        if ((message == GW::UI::UIMessage::kMouseClick2 || message == GW::UI::UIMessage::kMouseAction) && Readable(wparam)) {
            const auto packet = static_cast<const GW::UI::UIPacket::kMouseAction*>(wparam);
            if (packet->current_state == 0) {
                return;
            }
            frame_message_lines++;
            Log::Log("probe: frame %u (hash %u child %u, parent %u hash %u) got 0x%X: frame %u child 0x%X state %u wparam %p lparam %p", frame->frame_id, frame->relation.frame_hash_id, frame->child_offset_id, parent ? parent->frame_id : 0u,
                     parent ? parent->relation.frame_hash_id : 0u, id, packet->frame_id, packet->child_offset_id, static_cast<uint32_t>(packet->current_state), packet->wparam, packet->lparam);
            return;
        }
        frame_message_lines++;
        if (Readable(wparam)) {
            const auto words = static_cast<const uint32_t*>(wparam);
            Log::Log("probe: frame %u (hash %u child %u, parent hash %u) got 0x%X wparam %p [%08X %08X %08X %08X %08X %08X %08X %08X] lparam %p", frame->frame_id, frame->relation.frame_hash_id, frame->child_offset_id, parent ? parent->relation.frame_hash_id : 0u, id, wparam,
                     words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7], lparam);
        }
        else {
            Log::Log("probe: frame %u (hash %u child %u, parent hash %u) got 0x%X wparam %p lparam %p", frame->frame_id, frame->relation.frame_hash_id, frame->child_offset_id, parent ? parent->relation.frame_hash_id : 0u, id, wparam, lparam);
        }
    }

    void StartWatch()
    {
        frame_message_lines = 0;
        watched.clear();
        message_counts.clear();
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (Shown(frame)) {
                watched[id] = frame->relation.frame_hash_id;
            }
        }
        if (!watch_registered) {
            for (const auto message : {GW::UI::UIMessage::kMouseClick, GW::UI::UIMessage::kMouseCoordsClick, GW::UI::UIMessage::kMouseUp, GW::UI::UIMessage::kMouseClick2, GW::UI::UIMessage::kMouseAction}) {
                GW::UI::RegisterFrameUIMessageCallback(&watch_entry, message, OnWatchedFrameMessage, 0x8000);
            }
            for (uint32_t id = 0x10000000; id < 0x100001C0; id++) {
                GW::UI::RegisterUIMessageCallback(&watch_entry, static_cast<GW::UI::UIMessage>(id), OnWatchedMessage, 0x8000);
            }
            for (uint32_t id = 0x30000000; id < 0x30000030; id++) {
                GW::UI::RegisterUIMessageCallback(&watch_entry, static_cast<GW::UI::UIMessage>(id), OnWatchedMessage, 0x8000);
            }
            GW::UI::RegisterUIMessageCallback(&watch_entry, GW::UI::UIMessage::kMouseClick2, OnWatchedMessage, 0x8000);
            watch_registered = true;
        }
        watching = true;
        Log::Log("probe: watching %zu frames on screen; every new frame and every rare message is written from now on (/probe watch again to stop)", watched.size());
    }

    void StopWatch()
    {
        watching = false;
        Log::Log("probe: stopped watching");
    }

    void Scan()
    {
        std::map<uint32_t, uint32_t> now;
        int lines = 0;
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!Shown(frame)) {
                continue;
            }
            const auto hash = frame->relation.frame_hash_id;
            now[id] = hash;
            const auto before = watched.find(id);
            if (before != watched.end() && before->second == hash) {
                continue;
            }
            if (lines++ > 150) {
                continue;
            }
            const auto parent = frame->relation.GetParent();
            const auto top_left = frame->position.GetTopLeftOnScreen(frame);
            const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
            Log::Log("probe: + %4u parent %4u (hash %10u) depth %2d hash %10u child %3u type %u/%u rect %.0f,%.0f-%.0f,%.0f (%.0f x %.0f)", id, parent ? parent->frame_id : 0u, parent ? parent->relation.frame_hash_id : 0u, Depth(frame),
                     hash, frame->child_offset_id, frame->type, frame->template_type, top_left.x, top_left.y, bottom_right.x, bottom_right.y, bottom_right.x - top_left.x, bottom_right.y - top_left.y);
        }
        for (const auto& [id, hash] : watched) {
            if (!now.contains(id) || now[id] != hash) {
                if (lines++ <= 150) {
                    Log::Log("probe: - %4u hash %10u gone", id, hash);
                }
            }
        }
        watched = std::move(now);
    }

    void ListUpgrades()
    {
        const auto inventory = GW::Items::GetInventory();
        if (!inventory) {
            Log::Log("probe: no inventory");
            return;
        }
        size_t found = 0;
        const GW::Bag* const all[5] = {inventory->backpack, inventory->belt_pouch, inventory->bag1, inventory->bag2, inventory->equipment_pack};
        for (const auto bag : all) {
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (uint32_t slot = 0; slot < bag->items.size(); slot++) {
                const auto item = bag->items[slot];
                if (item && item->type == GW::Constants::ItemType::Rune_Mod) {
                    Log::Log("probe: upgrade item %u model %u in bag %u slot %u (interaction 0x%X)", item->item_id, item->model_id, static_cast<uint32_t>(bag->bag_type), slot, item->interaction);
                    found++;
                }
            }
        }
        Log::Log("probe: %zu upgrades in the bags", found);
    }

    // /probe apply <upgrade item id> <slot hash> [mode]: the game's own double-click, then a click on one of the slots of its inventory window
    uint32_t pending_item_id = 0;
    uint32_t pending_slot_hash = 0;
    uint32_t pending_mode = 0;
    ULONGLONG pending_due = 0;

    GW::UI::Frame* FindVisible(uint32_t hash, const GW::UI::Frame* inside);

    void FinishApply()
    {
        const auto window = FindVisible(2874675009u, nullptr);
        const auto slot = window ? FindVisible(pending_slot_hash, window) : nullptr;
        if (!slot) {
            Log::Log("probe: no slot with hash %u in the inventory window", pending_slot_hash);
            return;
        }
        Log::Log("probe: clicking slot frame %u (child %u) in mode %u", slot->frame_id, slot->child_offset_id, pending_mode);
        if (pending_mode == 0) {
            GW::UI::ButtonClick(slot);
        }
        else {
            GW::UI::UIPacket::kMouseAction packet{slot->frame_id, slot->child_offset_id, GW::UI::UIPacket::ActionState::MouseDown, nullptr, nullptr};
            GW::UI::SendFrameUIMessage(slot, GW::UI::UIMessage::kMouseClick2, &packet);
            packet.current_state = GW::UI::UIPacket::ActionState::MouseUp;
            GW::UI::SendFrameUIMessage(slot, GW::UI::UIMessage::kMouseClick2, &packet);
            packet.current_state = GW::UI::UIPacket::ActionState::MouseClick;
            GW::UI::SendFrameUIMessage(slot, GW::UI::UIMessage::kMouseClick2, &packet);
        }
        Log::Log("probe: clicked");
    }

    // /probe at <x> <y>: the smallest frame on screen holding the point, and the frames above it
    void At(const float x, const float y)
    {
        GW::UI::Frame* best = nullptr;
        float best_area = 1e30f;
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!Shown(frame)) {
                continue;
            }
            const auto a = frame->position.GetTopLeftOnScreen(frame);
            const auto b = frame->position.GetBottomRightOnScreen(frame);
            if (x >= a.x && x < b.x && y >= a.y && y < b.y && (b.x - a.x) * (b.y - a.y) < best_area && (b.x - a.x) * (b.y - a.y) > 4.f) {
                best = frame;
                best_area = (b.x - a.x) * (b.y - a.y);
            }
        }
        if (!best) {
            Log::Log("probe: nothing at %.0f,%.0f", x, y);
            return;
        }
        Log::Log("probe: the frames at %.0f,%.0f, smallest first:", x, y);
        for (auto at = best; at; at = at->relation.GetParent()) {
            const auto a = at->position.GetTopLeftOnScreen(at);
            const auto b = at->position.GetBottomRightOnScreen(at);
            Log::Log("probe:   %4u depth %2d hash %10u child %u type %u/%u rect %.0f,%.0f-%.0f,%.0f", at->frame_id, Depth(at), at->relation.frame_hash_id, at->child_offset_id, at->type, at->template_type, a.x, a.y, b.x, b.y);
        }
    }

    ULONGLONG hover_due = 0;

    // /probe peek <hex address>: what is there, and which module it belongs to
    void Peek(const uintptr_t address)
    {
        HMODULE module = nullptr;
        char name[MAX_PATH] = "";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const char*>(address), &module)) {
            GetModuleFileNameA(module, name, MAX_PATH);
        }
        MEMORY_BASIC_INFORMATION info{};
        VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info));
        const auto exe = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        Log::Log("probe: peek %p: module %p %s, exe base %p, region base %p alloc base %p protect 0x%X type 0x%X", reinterpret_cast<void*>(address), static_cast<void*>(module), name, reinterpret_cast<void*>(exe), info.BaseAddress, info.AllocationBase, info.Protect, info.Type);
        if (Readable(reinterpret_cast<const void*>(address))) {
            const auto words = reinterpret_cast<const uint32_t*>(address);
            Log::Log("probe: peek words %08X %08X %08X %08X %08X %08X %08X %08X", words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7]);
        }
    }

    // ---- an experiment for the inventory window ----
    // The window's frame and the frame of the character model in it have hashes that stay the same; their ids do not.
    constexpr uint32_t INVENTORY_HASH = 2874675009u;
    constexpr uint32_t MODEL_HASH = 1747576232u;
    bool cover = false;
    bool central = false; // a hole for the figure only, between the two columns of slots

    GW::UI::Frame* FindVisible(const uint32_t hash, const GW::UI::Frame* inside)
    {
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible() && frame->relation.frame_hash_id == hash && (!inside || Within(frame, inside))) {
                return frame;
            }
        }
        return nullptr;
    }

    // Moves or resizes the model's frame to see whether the game follows
    void Nudge(const float dx, const float dy, const float dw, const float dh)
    {
        const auto window = FindVisible(INVENTORY_HASH, nullptr);
        const auto model = window ? FindVisible(MODEL_HASH, window) : nullptr;
        if (!model) {
            Log::Log("probe: the inventory is not open");
            return;
        }
        auto& position = model->position;
        Log::Log("probe: model frame before: left %.1f bottom %.1f right %.1f top %.1f flags 0x%X scale %.2f", position.left, position.bottom, position.right, position.top, position.flags, position.scale_factor);
        position.left += dx;
        position.right += dx + dw;
        position.top += dy;
        position.bottom += dy - dh;
        Log::Log("probe: model frame after:  left %.1f bottom %.1f right %.1f top %.1f", position.left, position.bottom, position.right, position.top);
        GW::UI::TriggerFrameRedraw(model);
    }

    void __cdecl OnProbeCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
    {
        const std::wstring what = argc > 1 ? argv[1] : L"";
        if (what == L"mark") {
            Mark();
        }
        else if (what == L"diff") {
            Diff();
        }
        else if (what == L"watch") {
            if (watching) {
                StopWatch();
            }
            else {
                StartWatch();
            }
        }
        else if (what == L"upgrades") {
            ListUpgrades();
        }
        else if (what == L"use" && argc > 2) {
            const auto id = static_cast<uint32_t>(std::wcstoul(argv[2], nullptr, 10));
            Log::Log("probe: sending kSendUseItem for %u", id);
            GW::UI::SendUIMessage(GW::UI::UIMessage::kSendUseItem, reinterpret_cast<void*>(static_cast<uintptr_t>(id)));
            Log::Log("probe: sent");
        }
        else if (what == L"apply" && argc > 3) {
            const auto id = static_cast<uint32_t>(std::wcstoul(argv[2], nullptr, 10));
            pending_item_id = id;
            pending_slot_hash = static_cast<uint32_t>(std::wcstoul(argv[3], nullptr, 10));
            pending_mode = argc > 4 ? static_cast<uint32_t>(std::wcstoul(argv[4], nullptr, 10)) : 0;
            Log::Log("probe: apply %u: use message, then the slot %u", id, pending_slot_hash);
            GW::UI::SendUIMessage(GW::UI::UIMessage::kSendUseItem, reinterpret_cast<void*>(static_cast<uintptr_t>(id)));
            pending_due = GetTickCount64() + 250;
        }
        else if (what == L"render") {
            // how the figure in the inventory window is drawn: one frame's drawing calls, with where the figure is
            const auto window = FindVisible(INVENTORY_HASH, nullptr);
            const auto model = window ? FindVisible(MODEL_HASH, window) : nullptr;
            if (!model) {
                Log::Log("probe: open the inventory first (I), then /probe render");
            }
            else {
                const auto min = model->position.GetTopLeftOnScreen(model);
                const auto max = model->position.GetBottomRightOnScreen(model);
                RenderProbe::Arm(std::format("figure frame {} at {:.0f},{:.0f} - {:.0f},{:.0f}", model->frame_id, min.x, min.y, max.x, max.y));
            }
        }
        else if (what == L"hover") {
            hover_due = GetTickCount64() + 5000;
            Log::Log("probe: in five seconds the frames under the mouse are written: put it on the window's title");
        }
        else if (what == L"at" && argc > 3) {
            At(std::wcstof(argv[2], nullptr), std::wcstof(argv[3], nullptr));
        }
        else if (what == L"peek" && argc > 2) {
            Peek(static_cast<uintptr_t>(std::wcstoull(argv[2], nullptr, 16)));
        }
        else if (what == L"cover") {
            cover = !cover;
            Log::Log("probe: cover %s", cover ? "on" : "off");
        }
        else if (what == L"central") {
            central = !central;
            Log::Log("probe: central hole %s", central ? "on" : "off");
        }
        else if (what == L"nudge" && argc > 2) {
            const auto number = [argc, argv](const int index) { return index < argc ? std::wcstof(argv[index], nullptr) : 0.f; };
            Nudge(number(2), number(3), number(4), number(5));
        }
        else if (what == L"tree" && argc > 2) {
            Tree(static_cast<uint32_t>(std::wcstoul(argv[2], nullptr, 10)), argc > 3 ? static_cast<int>(std::wcstol(argv[3], nullptr, 10)) : 0);
        }
        else {
            Log::Log("probe: use /probe mark (with the window closed), open the window, then /probe diff; or /probe tree <frame id or hash> [levels up]");
        }
    }
} // namespace

void FrameProbe::Init()
{
    GW::Chat::CreateCommand(&command_entry, L"probe", OnProbeCommand);
}

void FrameProbe::Draw(IDirect3DDevice9* device)
{
    RenderProbe::Step(device);
    if (hover_due && GetTickCount64() >= hover_due) {
        hover_due = 0;
        const auto mouse = ImGui::GetMousePos();
        At(mouse.x, mouse.y);
    }
    if (pending_due && GetTickCount64() >= pending_due) {
        pending_due = 0;
        GW::GameThread::Enqueue([] { FinishApply(); });
    }
    if (watching && GetTickCount64() - last_scan > 100) {
        last_scan = GetTickCount64();
        Scan();
    }
    if (!cover) {
        return;
    }
    const auto window = FindVisible(INVENTORY_HASH, nullptr);
    const auto model = window ? FindVisible(MODEL_HASH, window) : nullptr;
    if (!window || !model) {
        return;
    }
    // everything of the game's window is painted over except the model: if it still moves and lights, the idea holds
    const auto outer_min = window->position.GetTopLeftOnScreen(window);
    const auto outer_max = window->position.GetBottomRightOnScreen(window);
    auto hole_min = model->position.GetTopLeftOnScreen(model);
    auto hole_max = model->position.GetBottomRightOnScreen(model);
    if (central) {
        // the columns of slots take a fifth of the width on each side
        const auto side = (hole_max.x - hole_min.x) * 0.2f;
        hole_min.x += side;
        hole_max.x -= side;
        hole_min.y += (hole_max.y - hole_min.y) * 0.03f;
        hole_max.y -= (hole_max.y - hole_min.y) * 0.1f;
    }
    const auto draw_list = ImGui::GetBackgroundDrawList();
    constexpr ImU32 color = IM_COL32(26, 30, 36, 255);
    draw_list->AddRectFilled({outer_min.x, outer_min.y}, {outer_max.x, hole_min.y}, color);
    draw_list->AddRectFilled({outer_min.x, hole_max.y}, {outer_max.x, outer_max.y}, color);
    draw_list->AddRectFilled({outer_min.x, hole_min.y}, {hole_min.x, hole_max.y}, color);
    draw_list->AddRectFilled({hole_max.x, hole_min.y}, {outer_max.x, hole_max.y}, color);
    draw_list->AddRect({hole_min.x, hole_min.y}, {hole_max.x, hole_max.y}, IM_COL32(255, 200, 80, 255));
}

void FrameProbe::Shutdown()
{
    RenderProbe::Shutdown();
    watching = false;
    if (watch_registered) {
        GW::UI::RemoveUIMessageCallback(&watch_entry);
        GW::UI::RemoveFrameUIMessageCallback(&watch_entry);
        watch_registered = false;
    }
    GW::Chat::DeleteCommand(&command_entry);
}
