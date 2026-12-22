#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../core/BuildRules.h"
#include "../core/FigureCapture.h"
#include "../core/WorldSnapshot.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/GameEntities/Player.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GameDat.h"
#include "../core/GameText.h"
#include "../core/GameTooltip.h"
#include "../core/GwTooltip.h"
#include "../core/ItemSearch.h"
#include "../core/Log.h"
#include "../core/PartyMembers.h"
#include "../core/Settings.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "BuildPage.h"
#include "QuestPage.h"
#include "TrainingPage.h"
#include "HeroFrame.h"
#include "AchievementsPage.h"
#include "InventoryWindow.h"
#include "VendorWindow.h"
#include "UnitFrames.h"
#include "ItemTools.h"

namespace {
    InventoryWindow::Options options;

    // The game's inventory window and the frame of its character model have hashes that stay the same; their ids do not,
    // for the frames are made again each time the window opens.
    // Large merchant lists can push the next inventory and bag frames above 4095.
    constexpr uint32_t InventoryFrameLimit = 8192;
    constexpr uint32_t WINDOW_HASH = 2874675009u;
    constexpr uint32_t MODEL_HASH = 1747576232u;

    std::atomic<bool> window_open = false;
    std::atomic<uint32_t> inventory_agent = 0;

    // the Hero window's page. Each is drawn in the place of the game's inventory window, which stays open under them.
    enum class HeroPage { Equipment, Build, Quests, Training, Achievements };
    std::atomic<HeroPage> hero_page = HeroPage::Equipment;
    GW::HookEntry key_entry;
    bool pressing = false; // game thread: a key being pressed is one of ours, not the player's

    // game thread
    void PressKey(const GW::UI::ControlAction action)
    {
        pressing = true;
        GW::UI::Keypress(action);
        pressing = false;
    }

    // The skills key brings the Build page up in the game's window's stead, the quest log's key the Quest page and the Hero
    // window's key the Training page; the same key puts the window away again. The inventory key, while another page shows, turns to Equipment.
    void OnGameKey(GW::HookStatus* status, const uint32_t key)
    {
        if (pressing || !InventoryWindow::Instance().visible) {
            return;
        }
        auto page = HeroPage::Equipment;
        if (key == static_cast<uint32_t>(GW::UI::ControlAction_OpenSkillsAndAttributes) && BuildPage::Instance().Enabled()) {
            page = HeroPage::Build;
        }
        else if (key == static_cast<uint32_t>(GW::UI::ControlAction_OpenQuestLog) && QuestPage::Instance().Enabled()) {
            page = HeroPage::Quests;
        }
        else if (key == static_cast<uint32_t>(GW::UI::ControlAction_OpenHero) && TrainingPage::Instance().Enabled()) {
            page = HeroPage::Training;
        }
        const bool up = window_open.load();
        if (page != HeroPage::Equipment) {
            status->blocked = true;
            const bool close = up && hero_page.load() == page;
            Log::Log("hero window: the key for page %d: %s", static_cast<int>(page), close ? "closing" : up ? "turning to it" : "opening at it");
            if (!close) {
                hero_page.store(page);
            }
            if (close || !up) {
                GW::GameThread::Enqueue([] { PressKey(GW::UI::ControlAction_ToggleInventoryWindow); });
            }
        }
        else if (key == static_cast<uint32_t>(GW::UI::ControlAction_ToggleInventoryWindow) && up && hero_page.load() != HeroPage::Equipment) {
            status->blocked = true;
            hero_page.store(HeroPage::Equipment);
        }
    }
    std::atomic<ULONGLONG> suspended_until = 0; // while it is later than now, the window leaves the screen to the game's own
    std::atomic<ULONGLONG> suspended_since = 0;
    std::atomic<bool> bags_open = false;  // our Bags window is up (the game's own key B toggles it)
    std::atomic<bool> manage_native_bags = false;
    std::atomic<bool> bags_shown = false; // and was drawn this frame
    std::atomic<int> bags_rect[4] = {0, 0, 0, 0};
    std::atomic<bool> bank_open = false;
    std::atomic<int> bank_rect[4] = {0, 0, 0, 0}; // where the vault window is on the screen, for the game thread
    std::atomic<ULONGLONG> upgrade_busy_until = 0; // the game is asking about an upgrade: leave its windows alone
    std::atomic<uint32_t> upgrade_pending = 0; // an upgrade the player has picked up, waiting to be given to a piece
    std::atomic<int> holding_rune = 0; // 1 for a belt pouch, 2 for a regular bag
    std::atomic<uint32_t> upgrade_mode = 0xB;  // what the held thing is to the game's mouse messages: 0xB an upgrade, 0xC a dye
    std::atomic<uint32_t> destroy_pending = 0; // an item let go of over the world where it cannot be dropped: asked about before it is destroyed
    std::atomic<uint32_t> kit_pending = 0;     // a kit the player has picked up, waiting for the item to use it on
    std::atomic<int> window_rect[4] = {0, 0, 0, 0}; // where the window is on the screen, for the game thread
    int selected_bag = 0;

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

    bool Shown(const GW::UI::Frame* frame)
    {
        return frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->IsVisible();
    }

    GW::UI::Frame* FindByHash(const uint32_t hash, const GW::UI::Frame* inside = nullptr)
    {
        for (uint32_t id = 1; id < InventoryFrameLimit; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (Shown(frame) && frame->relation.frame_hash_id == hash && (!inside || Within(frame, inside))) {
                return frame;
            }
        }
        return nullptr;
    }

    // ---- where things are: everything is placed from the corner of the model's frame, in units of its size ----

    struct View {
        ImVec2 origin;
        float u = 1.f;
        [[nodiscard]] ImVec2 At(const float dx, const float dy) const { return {std::round(origin.x + dx * u), std::round(origin.y + dy * u)}; }
    };

    constexpr float WINDOW_LEFT = -322.f;
    constexpr float WINDOW_RIGHT = 555.f;
    constexpr float WINDOW_TOP_MARGIN = 22.f;  // above the game's title bar
    constexpr float WINDOW_BOTTOM = 900.f;     // below the top of the model's frame: the game's window is 702 units down when its bag grid is in it, and that grid has to be covered
    // the hole where the game's model shows through, between the two columns of the game's own slots
    constexpr float HOLE_LEFT = 82.f;
    constexpr float HOLE_RIGHT = 173.f;
    constexpr float HOLE_TOP = 8.f;
    constexpr float HOLE_BOTTOM = 326.f;

    constexpr ImU32 GOLD = IM_COL32(236, 208, 140, 255);
    constexpr ImU32 CREAM = IM_COL32(240, 236, 226, 255);
    constexpr ImU32 MUTED = IM_COL32(196, 186, 164, 255);

    void Shadow(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& at, const ImU32 color, const char* text)
    {
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f)}) {
            draw_list->AddText(font, size * Fonts::HudScale(), {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120), text);
        }
        draw_list->AddText(font, size * Fonts::HudScale(), {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 130), text);
        draw_list->AddText(font, size * Fonts::HudScale(), pos, color, text);
    }

    float TextWidth(ImFont* font, const float size, const char* text)
    {
        return font->CalcTextSizeA(size * Fonts::HudScale(), FLT_MAX, 0.f, text).x;
    }

    // while a scrolling part is drawn, what is scrolled out of it takes no mouse
    float over_top = -FLT_MAX;
    float over_bottom = FLT_MAX;
    ImVec4 over_covered{}; // and neither does what a list opened over the window lies on

    bool Over(const ImVec2& min, const ImVec2& max)
    {
        const auto mouse = ImGui::GetMousePos();
        return mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y && mouse.y >= over_top && mouse.y < over_bottom &&
               !(mouse.x >= over_covered.x && mouse.x < over_covered.z && mouse.y >= over_covered.y && mouse.y < over_covered.w) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
    }

    void Tooltip(const std::function<void()>& contents)
    {
        GwTooltip::Begin();
        contents();
        GwTooltip::End();
    }

    const std::string& Decoded(const wchar_t* encoded)
    {
        static const std::string empty;
        static std::map<std::wstring, std::unique_ptr<EncString>> cache;
        static std::mutex cache_mutex; // the sort asks from the game's thread, the windows from the render thread
        if (!encoded || !*encoded) {
            return empty;
        }
        std::scoped_lock lock(cache_mutex);
        auto& entry = cache[encoded];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded);
        }
        return entry->string();
    }

    // ---- items ----

    // Containers are shown as Guild Wars 2's bags, chosen by how many places they hold: leather bags up to the
    // backpack, and equipment boxes for equipment packs. A worn one says its own kind and size; a carried one is told by name.
    IDirect3DTexture9** ContainerIcon(const GW::Item* item)
    {
        const auto worn = item->bag_equipped;
        bool pack = worn && worn->bag_id() == GW::Constants::Bag::Equipment_Pack;
        size_t places = worn ? worn->items.size() : 0;
        if (!worn) {
            const auto& name = Decoded(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
            pack = name.ends_with("Equipment Pack");
            const bool pouch = name == "Belt Pouch";
            if (!(pack || pouch || name == "Bag" || name == "Charr Bag" || name == "Zehtuka's Pack")) {
                return nullptr; // not a container this knows: the game's own picture
            }
            places = pouch ? 5 : 10;
        }
        const int size = places <= 5 ? 5 : places <= 10 ? 10 : places <= 15 ? 15 : 20;
        char file[32];
        snprintf(file, sizeof(file), "gw2/inventory/%s_%02d.png", pack ? "pack" : "bag", size);
        return Textures::FromAsset(file);
    }

    // The picture of an item sits in the second stream of its model's file; a few keep it in the first. Armour has no
    // model file of its own: its pictures are listed in the composite model it points at, one per slot.
    IDirect3DTexture9** ItemIcon(const GW::Item* item)
    {
        if (item->type == GW::Constants::ItemType::Bag) {
            if (const auto bag = ContainerIcon(item)) {
                return bag;
            }
        }
        static std::map<uint32_t, ULONGLONG> first_asked;
        const auto file = item->model_file_id;
        if (!file) {
            return nullptr;
        }
        std::vector<uint32_t> candidates;
        if (item->interaction & 4) {
            if (const auto info = GW::Items::GetCompositeModelInfo(file)) {
                const auto player = GW::Agents::GetControlledCharacter();
                for (const size_t slot : {size_t{10}, player && player->GetIsFemale() ? size_t{5} : size_t{0}}) {
                    if (info->file_ids[slot]) {
                        candidates.push_back(info->file_ids[slot]);
                    }
                }
            }
        }
        if (candidates.empty()) {
            candidates.push_back(file);
        }
        const auto now = GetTickCount64();
        const auto asked = first_asked.try_emplace(file, now).first->second;
        // a dye bottle is drawn red whatever it holds: its liquid is given the dye's colour
        const uint32_t dye = item->type == GW::Constants::ItemType::Dye ? static_cast<uint32_t>(item->dye.dye1) : 0u;
        const auto picture = [dye](const uint32_t candidate, const uint32_t stream) { return dye ? GameDat::DyedTexture(candidate, stream, dye) : GameDat::Texture(candidate, stream); };
        for (const auto candidate : candidates) {
            if (const auto texture = picture(candidate, 1); texture && *texture) {
                return texture;
            }
        }
        if (now - asked > 4000) {
            for (const auto candidate : candidates) {
                GameDat::Describe(candidate, "an item's picture");
            }
            for (const auto candidate : candidates) {
                if (const auto texture = picture(candidate, 0); texture && *texture) {
                    return texture;
                }
            }
        }
        return nullptr;
    }

    struct SlotResult {
        bool hovered = false;
        bool clicked = false;
        bool double_clicked = false;
        bool right_clicked = false;
    };

    // ---- dragging: pick an item up on a slot, carry it, let go over another ----

    struct Spot {
        enum Kind { None, BagSlot, BagTab, Equipment, WeaponSet, StorageSlot, BagEquipment } kind = None;
        int a = 0; // the bag, or the weapon set
        int b = 0; // the slot in the bag
    };

    struct Drag {
        bool pending = false; // pressed on an item, not yet moved far enough to count
        bool active = false;
        uint32_t item_id = 0;
        ImVec2 press{};
        Spot from;
    };

    Drag drag;
    Spot hovered_drop; // where the mouse is over a place to let go, as seen this frame
    // what ending a drag needs from the inventory window, handed over once both windows have been drawn
    bool finish_pending = false;
    uint32_t finish_agent = 0;
    GW::Inventory* finish_player = nullptr;
    GW::Inventory* finish_worn = nullptr;
    uint32_t finish_set = 0;

    struct Delayed {
        ULONGLONG due;
        std::function<void()> action;
    };

    std::mutex delayed_mutex;
    std::vector<Delayed> delayed;

    // ---- the tooltip of an item, laid out like Guild Wars 2's ----

    IDirect3DTexture9* Art(const char* name);
    bool IsWeaponOrOffhand(const GW::Item* item);
    bool IsOffhand(const GW::Item* item);
    bool IsTwoHanded(const GW::Item* item);
    const GW::Item* FirstOfType(const GW::Bag* equipped, GW::Constants::ItemType type);

    constexpr ImU32 TIP_WHITE = IM_COL32(255, 255, 255, 255);
    constexpr ImU32 TIP_GREY = IM_COL32(170, 170, 170, 255);
    constexpr ImU32 TIP_GREEN = IM_COL32(70, 230, 60, 255);

    using GameLine = GameText::Line;
    std::vector<GameLine> GameLines(const std::string& raw) { return GameText::Lines(raw); }

    // The game's text with its colours still in it, as tags
    const std::string& DecodedRaw(const std::wstring& encoded)
    {
        static const std::string empty;
        static std::map<std::wstring, std::unique_ptr<EncString>> cache;
        if (encoded.empty()) {
            return empty;
        }
        auto& entry = cache[encoded];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded.c_str(), false);
        }
        return entry->string();
    }

    // Adds the game's text as it stands; `gap` goes above the first line of it
    void AddGameText(std::vector<GwTooltip::Line>& lines, const std::string& raw, float gap)
    {
        for (auto& line : GameLines(raw)) {
            lines.push_back({std::move(line.spans), gap});
            gap = 0.f;
        }
    }

    // The item's own text, with what each upgrade put there set apart under the upgrade's name. Defined with the upgrades.
    struct ItemText {
        bool two_handed = false;
        std::vector<GwTooltip::Line> notes; // the grey lines that go under the item's kind
    };
    ItemText AddItemText(std::vector<GwTooltip::Line>& lines, const GW::Item* item, const std::string& raw);


    bool IsArmourPiece(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        return item->type == ItemType::Headpiece || item->type == ItemType::Chestpiece || item->type == ItemType::Gloves || item->type == ItemType::Leggings || item->type == ItemType::Boots;
    }

    // The rarity by its name, as the wiki has it; an upgrade, a material and the like only say it when they are more than common
    const char* RarityName(const ImU32 quality, const bool gear)
    {
        return quality == IM_COL32(255, 204, 92, 255)    ? "Rare"
               : quality == IM_COL32(190, 120, 255, 255) ? "Uncommon"
               : quality == IM_COL32(153, 191, 255, 255) ? "Magical"
               : quality == IM_COL32(96, 235, 96, 255)   ? "Unique"
               : gear                                    ? "Common"
                                                         : nullptr;
    }

    // What the Companion adds (salvage materials, trader price, quest) is worked out on the game's thread, for the item
    // the mouse is on
    std::mutex extras_mutex;
    uint32_t extras_item = 0;
    std::wstring extras_text;
    ULONGLONG extras_asked = 0;

    std::wstring ExtrasOf(const uint32_t item_id)
    {
        std::scoped_lock lock(extras_mutex);
        const auto now = GetTickCount64();
        if (extras_item != item_id || now - extras_asked > 1000) {
            if (extras_item != item_id) {
                extras_text.clear();
            }
            extras_item = item_id;
            extras_asked = now;
            GW::GameThread::Enqueue([item_id] {
                const auto item = GW::Items::GetItemById(item_id);
                auto text = item ? ItemTools::TooltipExtras(item) : std::wstring();
                std::scoped_lock guard(extras_mutex);
                if (extras_item == item_id) {
                    extras_text = std::move(text);
                }
            });
        }
        return extras_text;
    }

    // Money as Guild Wars 2 writes prices: each amount with its coin after it
    GwTooltip::Line PriceLine(const uint32_t gold, const float gap)
    {
        GwTooltip::Line line;
        line.gap = gap;
        if (gold >= 1000) {
            line.spans.push_back({std::to_string(gold / 1000), IM_COL32(215, 224, 240, 255), Art("coin_platinum.png")});
        }
        if (gold % 1000 || !gold) {
            line.spans.push_back({std::to_string(gold % 1000), IM_COL32(232, 180, 70, 255), Art("coin_gold.png")});
        }
        return line;
    }

    GwTooltip::Panel ItemPanel(const GW::Item* item, const char* header, const std::wstring& extras, const char* note)
    {
        GwTooltip::Panel panel;
        panel.header = header ? header : "";
        if (const auto icon = ItemIcon(item); icon && *icon) {
            panel.icon = *icon;
        }
        const auto& name = Decoded(item->complete_name_enc);
        panel.name = name.empty() ? "..." : name;
        const auto quality = ItemTools::RarityColor(item);
        panel.name_color = quality;

        const auto info = item->info_string ? std::wstring(item->info_string) : std::wstring();
        const auto& text = DecodedRaw(info);
        auto read = AddItemText(panel.lines, item, text);

        // what kind of thing it is
        float gap = 10.f;
        const auto say = [&panel, &gap](const std::string& words, const ImU32 colour) {
            if (!words.empty()) {
                panel.lines.push_back({{{words, colour}}, gap});
                gap = 0.f;
            }
        };
        const bool gear = IsWeaponOrOffhand(item) || IsArmourPiece(item);
        if (const auto rarity = RarityName(quality, gear)) {
            say(rarity, quality);
        }
        say(ItemTools::TypeName(item->type), TIP_WHITE);
        if (read.two_handed) {
            say("(Two-Handed)", TIP_GREY);
        }
        for (auto& line : read.notes) {
            line.gap = gap;
            gap = 0.f;
            panel.lines.push_back(std::move(line));
        }
        if (item->customized && *item->customized && text.find("Customized") == std::string::npos) {
            say("Customized for " + Text::Utf8(item->customized), TIP_WHITE);
        }
        AddGameText(panel.lines, DecodedRaw(extras), 10.f);
        if (ItemTools::IsJunk(item)) {
            panel.lines.push_back({{{"Marked as Junk  •  Alt-click to unmark", IM_COL32(224, 193, 128, 255)}}, 8.f});
        }
        // gold is not sold: its name already says how much there is
        if (item->value && item->type != GW::Constants::ItemType::Gold_Coin) {
            panel.lines.push_back(PriceLine(static_cast<uint32_t>(item->value) * std::max<uint32_t>(1, item->quantity), 8.f));
        }
        if (note) {
            panel.lines.push_back({{{note, IM_COL32(255, 176, 128, 255)}}, 8.f});
        }
        return panel;
    }

    // `compare`: the item is one that could be worn, so what is worn in its place is shown beside it
    void ItemTooltip(const GW::Item* item, const char* note = nullptr, const bool worn = false, const bool compare = false)
    {
        std::vector<GwTooltip::Panel> panels;
        panels.push_back(ItemPanel(item, worn ? "Currently Equipped" : nullptr, ExtrasOf(item->item_id), note));
        if (compare) {
            const auto inventory = GW::Items::GetInventory();
            const auto equipped = inventory ? inventory->equipped_items : nullptr;
            const GW::Item* other = nullptr;
            if (equipped && equipped->items.valid()) {
                if (IsArmourPiece(item)) {
                    other = FirstOfType(equipped, item->type);
                }
                else if (IsWeaponOrOffhand(item)) {
                    // the set in hand is kept in the first two places of what is worn
                    const size_t place = IsOffhand(item) ? 1 : 0;
                    other = equipped->items.size() > place ? equipped->items[place] : nullptr;
                }
            }
            if (other && other->item_id != item->item_id) {
                panels.push_back(ItemPanel(other, "Currently Equipped", {}, nullptr));
            }
        }
        GwTooltip::Show(panels);
    }

    // The Guild Wars 2 pieces the window is dressed in
    IDirect3DTexture9* Art(const char* name)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[name];
        if (!entry) {
            entry = Textures::FromAsset((std::string("gw2/inventory/") + name).c_str());
        }
        return entry ? *entry : nullptr;
    }

    // A 128 by 128 emblem of Guild Wars 2's, with ink round it: drawn so that the middle of its main picture (`art_x`, `art_y` in the texture's own
    // pixels) is at the given place and the texture is `size` units across. Its main picture takes 60 to 70 percent of the texture.
    void HeaderIcon(ImDrawList* draw_list, const View& view, const char* art, const float centre_x, const float centre_y, const float art_x, const float art_y, const float size)
    {
        if (const auto texture = Art(art)) {
            const float k = size / 128.f;
            draw_list->AddImage(texture, view.At(centre_x - art_x * k, centre_y - art_y * k), view.At(centre_x + (128.f - art_x) * k, centre_y + (128.f - art_y) * k));
        }
    }

    // A picture drawn so that its edges keep their size: the corners as they are, the sides stretched along themselves, the middle over the rest.
    // `margin_u` and `margin_v` are how much of the picture, as a fraction, is edge; `edge` how big the edge is drawn, in pixels.
    void NineSlice(ImDrawList* draw_list, IDirect3DTexture9* texture, const ImVec2& min, const ImVec2& max, const float margin_u, const float margin_v, const float edge, const ImU32 tint)
    {
        const float x[4] = {min.x, min.x + edge, max.x - edge, max.x};
        const float y[4] = {min.y, min.y + edge, max.y - edge, max.y};
        const float u[4] = {0.f, margin_u, 1.f - margin_u, 1.f};
        const float v[4] = {0.f, margin_v, 1.f - margin_v, 1.f};
        for (int row = 0; row < 3; row++) {
            for (int column = 0; column < 3; column++) {
                draw_list->AddImage(texture, {x[column], y[row]}, {x[column + 1], y[row + 1]}, {u[column], v[row]}, {u[column + 1], v[row + 1]}, tint);
            }
        }
    }

    void UseKitOn(uint32_t kit_id, uint32_t item_id);

    bool bags_style = false; // the places are drawn flat, as in Guild Wars 2's Inventory window: set while the Bags window draws them

    void Toast(const std::string& text);
    bool HoldingRuneFits(int index)
    {
        const auto kind = holding_rune.load();
        return upgrade_pending.load() && ((kind == 1 && index == 1) || (kind == 2 && (index == 2 || index == 3)));
    }

    void MarkBagContents(ImDrawList* draw, const View& view, float x, float y, float side)
    {
        const auto min = view.At(x, y);
        const auto max = view.At(x + side, y + side);
        draw->AddRectFilled({min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f}, IM_COL32(239, 209, 147, 17));
        draw->AddRect({min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f}, IM_COL32(239, 209, 147, 110));
    }
    void OpenBagManagement();
    void ApplyHoldingRune(int index);
    int bag_menu_request = -1;
    void BagEquipmentMenu(int index);
    SlotResult Slot(ImDrawList* draw_list, const View& view, const float dx, const float dy, const float size, const GW::Item* item, bool highlight, const char* empty_label = nullptr, const Spot& spot = {}, const char* note = nullptr, const char* ghost = nullptr, const int count = -1)
    {
        SlotResult result;
        const auto min = view.At(dx, dy);
        const auto max = view.At(dx + size, dy + size);
        // while a kit waits for an item, the items it can be used on are lit
        if (const auto kit_id = kit_pending.load(); kit_id && item && (spot.kind == Spot::BagSlot || spot.kind == Spot::Equipment) && item->item_id != kit_id) {
            if (const auto kit = ItemTools::KitInBags(kit_id)) {
                highlight = highlight || (ItemTools::IsIdentificationKit(kit) ? spot.kind == Spot::BagSlot && ItemTools::CanBeIdentified(item)
                                                                              : ItemTools::CanBeSalvaged(item) || ItemTools::CanTakeUpgrades(item, kit));
            }
        }
        if (bags_style) {
            if (item) {
                draw_list->AddRectFilled(min, max, IM_COL32(8, 7, 8, 255));
                if (const auto icon = ItemIcon(item); icon && *icon) {
                    draw_list->AddImage(*icon, {min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f});
                }
                // a thin grey rim, taking the colour of the item's quality when it has one
                const auto quality = ItemTools::RarityColor(item);
                const bool coloured = quality != IM_COL32(236, 232, 222, 255);
                draw_list->AddRect(min, max, coloured ? quality : IM_COL32(112, 102, 94, 255), 0.f, 0, std::max(1.f, std::round(1.2f * view.u)));
                const auto shown = count >= 0 ? static_cast<unsigned>(count) : static_cast<unsigned>(item->quantity);
                if (shown > 1) {
                    char text[12];
                    snprintf(text, sizeof(text), "%u", shown);
                    const auto font = Fonts::Quest();
                    const auto font_size = TextSizes::stack * view.u;
                    Shadow(draw_list, font, font_size, {max.x - TextWidth(font, font_size, text) - 4.f, min.y + 1.f}, IM_COL32(255, 244, 214, 255), text);
                }
            }
            else if (const auto free_place = Art("slot_free.png")) {
                draw_list->AddImage(free_place, min, max);
            }
            else {
                draw_list->AddRectFilled(min, max, IM_COL32(114, 98, 87, 120));
            }
        }
        else {
            if (const auto back = Art(item ? "slot.png" : "slot_empty.png")) {
                draw_list->AddImage(back, min, max);
            }
            else {
                draw_list->AddRectFilledMultiColor(min, max, IM_COL32(34, 31, 27, 255), IM_COL32(34, 31, 27, 255), IM_COL32(12, 11, 10, 255), IM_COL32(12, 11, 10, 255));
            }
            if (item) {
                if (const auto icon = ItemIcon(item); icon && *icon) {
                    draw_list->AddImage(*icon, {min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f});
                }
                if (item->quantity > 1) {
                    char text[12];
                    snprintf(text, sizeof(text), "%u", static_cast<unsigned>(item->quantity));
                    const auto font = Fonts::QuestBold();
                    const auto font_size = TextSizes::uses * view.u;
                    Shadow(draw_list, font, font_size, {max.x - TextWidth(font, font_size, text) - 3.f, max.y - font_size * Fonts::HudScale() - 2.f}, CREAM, text);
                }
            }
            else if (ghost && std::string_view(ghost) == "bag_20.png" && Art(ghost)) {
                // the backpack is not an item: it is always there, and is shown as one
                draw_list->AddImage(Art(ghost), {min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f});
            }
            else if (ghost && Art(ghost)) {
                // what goes here: Guild Wars 2's own empty-place pictures are cut to the square of the place (their frame and the shape in it), and
                // are laid over the place; the older shapes made from item icons are shown smaller and faint
                const std::string name = ghost;
                const bool own_square = name == "ghost_head.png" || name == "ghost_chest.png" || name == "ghost_hands.png" || name == "ghost_legs.png" || name == "ghost_feet.png" || name == "ghost_weapon.png" || name == "ghost_shield.png" || name == "ghost_cloak.png";
                if (own_square) {
                    draw_list->AddImage(Art(ghost), min, max);
                }
                else {
                    const auto grow = 7.f * view.u;
                    draw_list->AddImage(Art(ghost), {min.x + grow, min.y + grow}, {max.x - grow, max.y - grow}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 120));
                }
            }
            (void)empty_label; // no lettering on the slots
            // a thin frame, as Guild Wars 2's slots have: a dim tan line, and the quality of the item only as a soft tint of it
            const auto quality = item ? ItemTools::RarityColor(item) : 0u;
            const bool coloured = item && quality != IM_COL32(236, 232, 222, 255);
            draw_list->AddRect(min, max, coloured ? ((quality & 0x00FFFFFFu) | (150u << IM_COL32_A_SHIFT)) : (item ? IM_COL32(118, 104, 78, 255) : IM_COL32(84, 74, 54, 255)), 0.f, 0, 1.f);
        }
        if (spot.kind == Spot::BagSlot && ItemTools::ShowJunkMarkers() && ItemTools::IsJunk(item)) {
            // Shade the artwork, leaving the rarity rim and stack count clear.
            const auto shade = IM_COL32(5, 4, 3, 112);
            const auto shadow = IM_COL32(5, 4, 3, 190);
            draw_list->AddRectFilledMultiColor({min.x + 1.f, min.y + 1.f}, {max.x - 1.f, max.y - 1.f},
                                               shade, IM_COL32(5, 4, 3, 48), shade, shadow);
            const float icon_size = 12.f * view.u;
            const ImVec2 at{min.x + 4.f * view.u, max.y - icon_size - 4.f * view.u};
            Shadow(draw_list, Fonts::Main(), icon_size, at, IM_COL32(181, 174, 161, 255), ICON_FA_TRASH);
        }
        if (highlight) {
            if (const auto gold = Art("slot_gold.png")) {
                const auto grow = 2.f * view.u;
                draw_list->AddImage(gold, {min.x - grow, min.y - grow}, {max.x + grow, max.y + grow});
            }
            else {
                draw_list->AddRect(min, max, GOLD, 0.f, 0, 2.f);
            }
        }
        if (drag.active && item && item->item_id == drag.item_id) {
            draw_list->AddRectFilled(min, max, IM_COL32(0, 0, 0, 150)); // the one in hand
        }
        if (Over(min, max)) {
            result.hovered = true;
            draw_list->AddRectFilled(min, max, IM_COL32(255, 245, 220, 24));
            draw_list->AddRect(min, max, IM_COL32(236, 208, 140, 150), 0.f, 0, 1.f);
            if (!item && empty_label && !drag.active) {
                Tooltip([empty_label] { ImGui::TextUnformatted(empty_label); });
            }
            result.clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            result.double_clicked = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            result.right_clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
            if (spot.kind == Spot::BagEquipment && result.clicked && holding_rune.load() && upgrade_pending.load()) {
                ApplyHoldingRune(spot.a);
                result.clicked = result.double_clicked = false;
            }
            if (item && spot.kind == Spot::BagSlot && result.clicked && ImGui::GetIO().KeyAlt && !drag.active) {
                result.clicked = result.double_clicked = false;
                if (!kit_pending.load() && !upgrade_pending.load()) {
                    if (const auto message = ItemTools::ToggleJunk(item)) {
                        Toast(message);
                    }
                }
            }
            if (spot.kind == Spot::BagEquipment && result.right_clicked && !drag.active) {
                if (holding_rune.load() && upgrade_pending.load()) {
                    upgrade_pending.store(0);
                    holding_rune.store(0);
                    result.right_clicked = false;
                }
                else {
                    BagEquipmentMenu(spot.a);
                }
            }
            else if (item && result.right_clicked && !drag.active) {
                ItemTools::OpenMenu(item);
            }
            if (drag.active && spot.kind != Spot::None) {
                hovered_drop = spot;
                draw_list->AddRect(min, max, GOLD, 0.f, 0, 2.f);
            }
            if (const auto kit_id = kit_pending.load(); kit_id && item && result.clicked && item->item_id != kit_id && (spot.kind == Spot::BagSlot || spot.kind == Spot::Equipment)) {
                UseKitOn(kit_id, item->item_id);
                kit_pending.store(0);
                result.clicked = false;
            }
            if (result.clicked && item && spot.kind != Spot::None && !drag.active && !upgrade_pending.load() && !kit_pending.load()) {
                drag = {true, false, item->item_id, ImGui::GetMousePos(), spot};
            }
            if (item && !drag.active) {
                ItemTooltip(item, note, spot.kind == Spot::Equipment, bags_style);
            }
        }
        return result;
    }

    bool Equippable(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        switch (item->type) {
            case ItemType::Axe:
            case ItemType::Bow:
            case ItemType::Hammer:
            case ItemType::Wand:
            case ItemType::Staff:
            case ItemType::Sword:
            case ItemType::Daggers:
            case ItemType::Scythe:
            case ItemType::Spear:
            case ItemType::Offhand:
            case ItemType::Shield:
            case ItemType::Headpiece:
            case ItemType::Chestpiece:
            case ItemType::Gloves:
            case ItemType::Leggings:
            case ItemType::Boots:
            case ItemType::Costume:
            case ItemType::Costume_Headpiece:
                return true;
            default:
                return false;
        }
    }


    // What a double click does: wear it, or use it
    // Puts an item on a character or a hero. The game's own message is used for a hero, whose id GWCA's call may not take.
    void EquipTo(const GW::Item* item, const uint32_t agent_id)
    {
        if (!agent_id || agent_id == GW::Agents::GetControlledCharacterId()) {
            GW::Items::EquipItem(item, agent_id);
            return;
        }
        struct Packet {
            uint32_t item_id;
            uint32_t agent_id;
        } packet{item->item_id, agent_id};
        Log::Log("inventory window: equip item %u on hero agent %u", packet.item_id, packet.agent_id);
        GW::UI::SendUIMessage(GW::UI::UIMessage::kEquipItem, &packet);
    }

    void UseOrEquip(const uint32_t item_id, const uint32_t agent_id, const bool bags_only = false)
    {
        GW::GameThread::Enqueue([item_id, agent_id, bags_only] {
            const auto item = GW::Items::GetItemById(item_id);
            if (!item) {
                return;
            }
            if (item->type == GW::Constants::ItemType::Bag) {
                if (!item->bag_equipped && item->bag && item->bag->IsInventoryBag()
                    && GW::Items::GetItemBySlot(item->bag, item->slot + 1) == item
                    && !GW::Items::UseItem(item)) {
                    Toast("Could not equip the bag. Check that a compatible slot is free.");
                }
                return;
            }
            holding_rune.store(0);
            if (item->type == GW::Constants::ItemType::Rune_Mod || item->type == GW::Constants::ItemType::Usable) {
                const auto& name = Decoded(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                if (const int kind = name == "Rune of Belt Holding" ? 1 : (name == "Rune of Holding" || name == "Superior Rune of Holding") ? 2 : 0) {
                    if (!options.try_upgrades) {
                        Toast("Enable upgrade targeting in Inventory Window settings.");
                        return;
                    }
                    holding_rune.store(kind);
                    upgrade_mode.store(0xB);
                    upgrade_pending.store(item->item_id);
                    Toast("Click the equipped container to upgrade it, or right-click it to cancel.");
                    return;
                }
            }
            if (Equippable(item)) {
                EquipTo(item, agent_id);
                return;
            }
            // only what is used by itself: upgrades, kits and dyes ask the game for a target, and that is for its own windows
            using GW::Constants::ItemType;
            switch (item->type) {
                case ItemType::Usable:
                case ItemType::Scroll:
                case ItemType::Present:
                case ItemType::Minipet:
                    GW::Items::UseItem(item);
                    break;
                case ItemType::Rune_Mod:
                    if (bags_only) {
                        Toast("Open Inventory (I) to choose a piece, or right-click a bag and choose Manage bags in Guild Wars.");
                    }
                    else if (options.try_upgrades) {
                        // the game asks for the piece to upgrade: it is picked here, among the slots of this window
                        upgrade_mode.store(0xB);
                        upgrade_pending.store(item->item_id);
                    }
                    else {
                        Toast("Use upgrades from the game's own bags (B).");
                    }
                    break;
                case ItemType::Kit:
                    if (ItemTools::IsIdentificationKit(item) || ItemTools::IsSalvageKit(item)) {
                        // the game asks for the item to use it on: that is picked here, among the bags
                        kit_pending.store(item->item_id);
                    }
                    else {
                        Toast("Use this kit from the game's own bags (B).");
                    }
                    break;
                case ItemType::Dye:
                    if (options.try_upgrades) {
                        // the same way: the piece of armour to dye is picked here, and the game shows its own preview to apply or cancel
                        upgrade_mode.store(0xC);
                        upgrade_pending.store(item->item_id);
                    }
                    else {
                        Toast("Use dyes from the game's own bags (B).");
                    }
                    break;
                default:
                    break;
            }
        });
    }

    // ---- who is shown ----

    using Party::HeroName;
    using Party::Member;
    using Party::Members;
    using Party::PortraitOf;

    // Center the face in the narrow tab and square picker without moving the party portrait.
    constexpr ImVec2 PortraitOffset(GW::Constants::HeroID hero)
    {
        using enum GW::Constants::HeroID;
        switch (hero) {
            case Koss: return {0.f, 0.06f};
            case Melonni: return {-0.08f, -0.02f};
            case ZhedShadowhoof:
            case MOX: return {0.f, -0.06f};
            case Zenmai: return {0.f, 0.10f};
            case Razah: return {0.f, 0.07f};
            case PyreFierceshot: return {0.03f, 0.18f};
            case Anton: return {0.10f, 0.f};
            case Vekk: return {0.f, 0.19f};
            default: return {0.f, 0.f};
        }
    }

    // The heroes you have that are not with you
    struct HeroChoice {
        GW::Constants::HeroID id;
        GW::Constants::Profession profession;
        uint32_t level;
        std::string name;
    };

    std::vector<HeroChoice> HeroesAtHome(const std::vector<Member>& members)
    {
        std::vector<HeroChoice> heroes;
        const auto world = GW::GetWorldContext();
        if (!world) {
            return heroes;
        }
        for (const auto& hero : world->hero_info) {
            const bool along = std::ranges::any_of(members, [&hero](const Member& member) { return member.hero_id == hero.hero_id; });
            if (hero.hero_id != GW::Constants::HeroID::NoHero && !along) {
                heroes.push_back({hero.hero_id, hero.primary, hero.level, HeroName(hero.hero_id, &hero)});
            }
        }
        std::ranges::sort(heroes, [](const HeroChoice& a, const HeroChoice& b) {
            if (a.profession != b.profession)
                return a.profession < b.profession;
            const int order = _stricmp(a.name.c_str(), b.name.c_str());
            return order ? order < 0 : a.id < b.id;
        });
        return heroes;
    }

    GW::Inventory* InventoryOf(const uint32_t agent_id)
    {
        const auto self = GW::Agents::GetControlledCharacterId();
        if (agent_id && agent_id != self) {
            if (const auto party = GW::PartyMgr::GetPartyInfo()) {
                for (const auto& hero : party->heroes) {
                    if (hero.agent_id == agent_id) {
                        if (const auto inventory = GW::Items::GetHeroInventory(hero.hero_id)) {
                            return inventory;
                        }
                    }
                }
            }
        }
        return GW::Items::GetInventory();
    }

    // ---- the game's own controls, pressed on our behalf ----

    // Slots of the game's inventory window, by the hashes of their frames; the same for the player and for heroes
    constexpr uint32_t ARMOUR_SLOT_HASH[5] = {909677054u, 264345319u, 4218247576u, 1499215508u, 1350418320u}; // head, chest, hands, legs, feet
    constexpr uint32_t WEAPON_SLOT_HASH = 2636735823u;
    constexpr uint32_t OFFHAND_SLOT_HASH = 754574595u;
    constexpr uint32_t CONTAINER_SLOT_HASHES[] = {2152194659u, 3361535250u, 3038158957u, 1965343311u};

    void Later(ULONGLONG milliseconds, std::function<void()> action);

    // The painting of the attribute someone is strongest in, to lie behind them. The game only says the ranks of those in
    // the party; with none to go by (agent 0) it is the profession's primary attribute.
    IDirect3DTexture9* CallingArt(const uint32_t agent_id, const uint32_t profession)
    {
        const auto attributes = agent_id ? GW::PartyMgr::GetAgentAttributes(agent_id) : nullptr;
        const auto attribute = BuildRules::Strongest(profession, [attributes](const uint32_t id) -> uint32_t {
            return attributes && attributes[id].level <= 24 ? attributes[id].level : 0;
        });
        if (attribute == BuildRules::NO_ATTRIBUTE) {
            return nullptr;
        }
        const auto art = Textures::FromAsset(BuildRules::ArtOf("banner", attribute));
        return art ? *art : nullptr;
    }

    GW::UI::Frame* ContainerControl(const uint32_t hash)
    {
        const auto inventory = FindByHash(WINDOW_HASH);
        if (const auto slot = inventory ? FindByHash(hash, inventory) : nullptr) {
            return slot;
        }
        const auto bar = FindByHash(1687064728u);
        return bar ? FindByHash(hash, bar) : nullptr;
    }

    // The game's own way of giving an upgrade to a piece, as it was seen in its log: it is told the upgrade is used, which holds it
    // on the cursor, and the slot of the piece is then told the mouse went up over it with that upgrade held. The game then asks
    // "Your <upgrade> will be applied to <piece>. Would you like to perform this upgrade?" in its own window, where the answer is given.
    void GiveUpgradeTo(const uint32_t upgrade_id, const uint32_t slot_hash, const uint32_t mode = 0xB)
    {
        GW::GameThread::Enqueue([upgrade_id, slot_hash, mode] {
            const auto upgrade = GW::Items::GetItemById(upgrade_id);
            if (!upgrade) {
                return;
            }
            const bool container = std::ranges::find(CONTAINER_SLOT_HASHES, slot_hash) != std::end(CONTAINER_SLOT_HASHES);
            if (container && (!ContainerControl(slot_hash) || !upgrade->bag || !upgrade->bag->IsInventoryBag()
                              || GW::Items::GetItemBySlot(upgrade->bag, upgrade->slot + 1) != upgrade)) {
                Toast("The bag upgrade target is unavailable.");
                return;
            }
            Log::Log("inventory window: giving upgrade %u to the slot %u", upgrade_id, slot_hash);
            upgrade_busy_until.store(GetTickCount64() + 8000);
            GW::UI::SendUIMessage(GW::UI::UIMessage::kSendUseItem, reinterpret_cast<void*>(static_cast<uintptr_t>(upgrade_id)));
            Log::Log("inventory window: the game has been told the upgrade is used");
            Later(250, [upgrade_id, slot_hash, mode, container] {
                GW::GameThread::Enqueue([upgrade_id, slot_hash, mode, container] {
                    Log::Log("inventory window: finding the slot");
                    const auto window = FindByHash(WINDOW_HASH);
                    const auto slot = container ? ContainerControl(slot_hash) : window ? FindByHash(slot_hash, window) : nullptr;
                    if (!slot) {
                        Log::Log("inventory window: no slot of the game's with hash %u", slot_hash);
                        return;
                    }
                    // The game's mouse-up over a slot, as its log shows it when an item is held: where, what is held (0xB: an item), which,
                    // and a pointer to the game's own record of the item on the cursor. That record is in the game's program; the game
                    // fills it when an upgrade is double-clicked in its bags, and reads the item from it when the slot is clicked. The use
                    // message alone does not fill it, so it is filled here: the same fields the game itself keeps ({?, 1, item id}).
                    constexpr uintptr_t HELD_ITEM_RECORD = 0x815E38; // from the start of Gw.exe, build 39167
                    const auto record = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) + HELD_ITEM_RECORD);
                    if (IsBadReadPtr(record, 16) || IsBadWritePtr(record, 16) || record[0] > 3 || record[1] > 1) {
                        Log::Log("inventory window: the game's record of the held item is not as expected (%u %u): not telling the slot", IsBadReadPtr(record, 16) ? 0u : record[0], IsBadReadPtr(record, 16) ? 0u : record[1]);
                        Toast("This version of the game is not known to this window; use the game's own bags.");
                        return;
                    }
                    // idle, the game keeps {3, 0}; holding an item it keeps {0, 1, item id}
                    record[0] = 0;
                    record[1] = 1;
                    record[2] = upgrade_id;
                    const float x = 22.f;
                    const float y = 28.f;
                    uint32_t packet[8] = {};
                    std::memcpy(&packet[0], &x, 4);
                    std::memcpy(&packet[1], &y, 4);
                    packet[2] = mode;
                    packet[3] = upgrade_id;
                    packet[4] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(record));
                    std::memcpy(&packet[7], &x, 4);
                    Log::Log("inventory window: telling slot frame %u the mouse went up with the upgrade held", slot->frame_id);
                    GW::UI::SendFrameUIMessage(slot, GW::UI::UIMessage::kMouseUp, &packet);
                    Log::Log("inventory window: told");
                });
            });
        });
    }

    // The game's own way of dropping an item, as its log shows it when one is dragged out of the bags onto the ground: the item is held (the game's
    // record of it says {5, 0, item id}), and the world's frame is told the mouse went up over it with that item held (type 5: an item). The drop
    // message that GWCA sends is taken and not acted on by this version of the game.
    bool DropIntoWorld(const uint32_t item_id)
    {
        constexpr uint32_t WORLD_PARENT_HASH = 140452905u; // the frame whose sixth child is the world
        const auto parent = FindByHash(WORLD_PARENT_HASH);
        const auto world = parent ? GW::UI::GetChildFrame(parent, 6) : nullptr;
        constexpr uintptr_t HELD_ITEM_RECORD = 0x815E38; // from the start of Gw.exe, build 39167
        const auto record = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) + HELD_ITEM_RECORD);
        if (!world || IsBadReadPtr(record, 16) || IsBadWritePtr(record, 16) || record[0] > 3 || record[1] > 1) {
            Log::Log("inventory window: the world frame is %s, the held-item record %s", world ? "found" : "not found", IsBadReadPtr(record, 16) ? "unreadable" : "not as expected");
            return false;
        }
        record[0] = 5;
        record[1] = 0;
        record[2] = item_id;
        record[3] = 0;
        const float x = -0.36f;
        const float y = -0.35f;
        uint32_t packet[8] = {};
        std::memcpy(&packet[0], &x, 4);
        std::memcpy(&packet[1], &y, 4);
        packet[2] = 5;
        packet[3] = item_id;
        packet[4] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(record));
        std::memcpy(&packet[7], &x, 4);
        GW::UI::SendFrameUIMessage(world, GW::UI::UIMessage::kMouseUp, &packet);
        return true;
    }

    // The game's strip of hero tabs: frames as big as one tab, in a row below the title
    void ClickGameTab(const size_t index, const float u, const uint32_t agent_id)
    {
        GW::GameThread::Enqueue([index, u, agent_id] {
            const auto window = FindByHash(WINDOW_HASH);
            if (!window) {
                return;
            }
            const auto window_top = window->position.GetTopLeftOnScreen(window);
            // Every tab is a container with a button inside it, both as big as a tab; the selected one has a different
            // child. Tabs are told apart by where they stand, and it is the button that takes the click.
            std::vector<std::pair<float, GW::UI::Frame*>> found;
            for (uint32_t id = 1; id < InventoryFrameLimit; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!Shown(frame) || !Within(frame, window) || frame == window) {
                    continue;
                }
                const auto top_left = frame->position.GetTopLeftOnScreen(frame);
                const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
                const auto width = bottom_right.x - top_left.x;
                const auto height = bottom_right.y - top_left.y;
                if (std::abs(width - 31.f * u) < 3.f * u && std::abs(height - 46.f * u) < 3.f * u && top_left.y > window_top.y + 30.f * u && top_left.y < window_top.y + 95.f * u) {
                    found.emplace_back(top_left.x, frame);
                }
            }
            if (found.empty()) {
                Log::Log("inventory window: no tabs found");
                return;
            }
            const auto left = std::ranges::min_element(found, {}, &std::pair<float, GW::UI::Frame*>::first)->first;
            GW::UI::Frame* button = nullptr;
            GW::UI::Frame* any = nullptr;
            for (const auto& [x, frame] : found) {
                if (static_cast<size_t>(std::lround((x - left) / (31.f * u))) != index) {
                    continue;
                }
                any = frame;
                if (frame->template_type == 10) {
                    button = frame;
                }
            }
            const auto target = button ? button : any;
            if (!target) {
                Log::Log("inventory window: tab %zu not found", index);
                return;
            }
            // The strip is the game's list of avatars; it is told which agent to select the way the game's own code does it
            const auto container = button ? button->relation.GetParent() : target;
            const auto strip = container ? container->relation.GetParent() : nullptr;
            Log::Log("inventory window: tab %zu: agent %u, frame %u (template %u), strip %u", index, agent_id, target->frame_id, target->template_type, strip ? strip->frame_id : 0u);
            if (strip) {
                GW::UI::SendFrameUIMessage(strip, GW::UI::UIMessage::kFrameMessage_0x47, reinterpret_cast<void*>(static_cast<uintptr_t>(agent_id)));
            }
        });
    }

    // ---- drawing ----

    bool Button(ImDrawList* draw_list, const View& view, const float dx, const float dy, const float width, const float height, const char* label, const bool selected = false, const Spot& spot = {})
    {
        const auto min = view.At(dx, dy);
        const auto max = view.At(dx + width, dy + height);
        const bool hovered = Over(min, max);
        draw_list->AddRectFilled(min, max, selected ? IM_COL32(70, 56, 30, 245) : (hovered ? IM_COL32(52, 44, 30, 245) : IM_COL32(28, 25, 21, 245)));
        draw_list->AddRect(min, max, selected ? GOLD : IM_COL32(96, 82, 54, 255));
        const auto font = Fonts::Quest();
        const auto size = TextSizes::inventoryTabs * view.u;
        draw_list->AddText(font, size * Fonts::HudScale(), {min.x + ((max.x - min.x) - TextWidth(font, size, label)) / 2.f, min.y + ((max.y - min.y) - size) / 2.f}, hovered || selected ? CREAM : MUTED, label);
        if (hovered && drag.active && spot.kind != Spot::None) {
            hovered_drop = spot;
            draw_list->AddRect(min, max, GOLD, 0.f, 0, 2.f);
        }
        return hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active;
    }

    // What an item's conditions are measured against: the ranks of the one who holds it, and their health
    struct Conditions {
        std::vector<std::pair<std::string, uint32_t>> ranks; // attribute name in lower case, rank with bonuses
        float health = 1.f;                                  // 0 to 1
    };

    std::string Lower(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // Whether the condition on a line of an item's text is met: "(Requires 9 Tactics)", "while Health is above 50%". A line with
    // a condition the game does not tell us about counts as met.
    bool ConditionHolds(const std::string& line, const Conditions& context)
    {
        const auto lower = Lower(line);
        if (const auto at = lower.find("requires "); at != std::string::npos) {
            char* end = nullptr;
            const auto needed = static_cast<uint32_t>(std::strtoul(lower.c_str() + at + 9, &end, 10));
            std::string name = end ? end : "";
            if (const auto close = name.find(')'); close != std::string::npos) {
                name.resize(close);
            }
            while (!name.empty() && name.front() == ' ') {
                name.erase(name.begin());
            }
            while (!name.empty() && name.back() == ' ') {
                name.pop_back();
            }
            if (!name.empty()) {
                bool known = false;
                for (const auto& [rank_name, rank] : context.ranks) {
                    if (!rank_name.empty() && name.find(rank_name) != std::string::npos) {
                        known = true;
                        if (rank < needed) {
                            return false;
                        }
                    }
                }
                if (!known) {
                    return false; // an attribute the one holding it has no ranks in
                }
            }
        }
        if (const auto at = lower.find("health is above "); at != std::string::npos) {
            if (context.health * 100.f <= static_cast<float>(std::atoi(lower.c_str() + at + 16))) {
                return false;
            }
        }
        if (const auto at = lower.find("health is below "); at != std::string::npos) {
            if (context.health * 100.f >= static_cast<float>(std::atoi(lower.c_str() + at + 16))) {
                return false;
            }
        }
        return true;
    }

    // The lines of an item's text
    std::vector<std::string> LinesOf(const GW::Item* item)
    {
        std::vector<std::string> lines;
        const auto& info = Decoded(item->info_string);
        size_t from = 0;
        while (from < info.size()) {
            auto to = info.find('\n', from);
            if (to == std::string::npos) {
                to = info.size();
            }
            lines.push_back(info.substr(from, to - from));
            from = to + 1;
        }
        return lines;
    }

    // The upgrades on an item, read from its name as the player sees it: what stands before the item's own name is its insignia
    // (or a weapon's prefix), what follows is its rune (or a weapon's suffix). Cutting the pieces out of the encoded name breaks
    // on names that carry an attribute, so the decoded names are compared. Whether there is a place for them comes from the item.
    struct Upgrades {
        bool known = false; // the names have been decoded
        bool insignia_slot = false;
        bool rune_slot = false;
        std::string insignia;
        std::string rune;
    };

    Upgrades UpgradesOf(const GW::Item* item)
    {
        Upgrades result;
        result.insignia_slot = ((item->interaction >> 14) & 1) == 0;
        result.rune_slot = ((item->interaction >> 15) & 1) == 0;
        const auto& full = Decoded(item->complete_name_enc);
        const auto& base = Decoded(item->name_enc);
        if (full.empty() || base.empty()) {
            return result;
        }
        const auto at = full.find(base);
        if (at == std::string::npos) {
            return result; // the parts cannot be told: claim nothing
        }
        result.known = true;
        const auto trimmed = [](std::string text) {
            while (!text.empty() && text.front() == ' ') {
                text.erase(text.begin());
            }
            while (!text.empty() && text.back() == ' ') {
                text.pop_back();
            }
            return text;
        };
        result.insignia = trimmed(full.substr(0, at));
        result.rune = trimmed(full.substr(at + base.size()));
        if (result.rune.rfind("of ", 0) == 0) {
            result.rune.erase(0, 3);
        }
        return result;
    }

    // ---- which upgrade places a piece has ----

    // By the game's own marks on the item (the two that say whether its first and second part may be changed, as
    // GWToolbox++ reads them) and the rules of its kind. A false "unused" would mislead, so when in doubt there is no place.
    struct Places {
        bool prefix = false; // an insignia on armour
        bool suffix = false; // a rune on armour
    };

    Places PlacesOf(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        Places places;
        const bool armour = IsArmourPiece(item);
        const bool customized = item->customized && *item->customized;
        {
            // diagnostic: how a piece is held and marked, the first few times, to check the slot rules
            static std::set<uint32_t> told;
            if (told.size() < 40 && told.insert(item->item_id).second) {
                const auto inventory = GW::Items::GetInventory();
                Log::Log("gear places: model %u type %u bag type %d your own %d interaction %08X customized %d inscribable %d unidentified %d | %s", item->model_id, static_cast<unsigned>(item->type),
                         item->bag ? static_cast<int>(item->bag->bag_type) : -1, inventory && item->bag == inventory->equipped_items ? 1 : 0, item->interaction, customized ? 1 : 0, item->GetIsInscribable() ? 1 : 0,
                         ItemTools::CanBeIdentified(item) ? 1 : 0, Decoded(item->complete_name_enc).c_str());
            }
        }
        // every piece of a hero's armour takes an insignia and a rune, though the marks on what heroes come with do not
        // say so. A hero's is what is worn and is not on your own character.
        if (armour && item->bag && item->bag->bag_type == GW::Constants::BagType::Equipped) {
            if (const auto inventory = GW::Items::GetInventory(); inventory && item->bag != inventory->equipped_items) {
                places.prefix = places.suffix = true;
                return places;
            }
        }
        // Unique (green) items take nothing, and nothing is known about an item not yet identified. What heroes come with
        // carries no mark of being identified; a customized weapon is one in use, with nothing hidden.
        if ((!armour && !IsWeaponOrOffhand(item)) || ItemTools::RarityColor(item) == IM_COL32(96, 235, 96, 255) || (ItemTools::CanBeIdentified(item) && !customized)) {
            return places;
        }
        const bool caster_hand = item->type == ItemType::Wand || item->type == ItemType::Offhand || item->type == ItemType::Shield;
        // the older wands, shields and foci, which take no inscription, take no other upgrade either
        if (caster_hand && !item->GetIsInscribable()) {
            return places;
        }
        places.prefix = !caster_hand && ((item->interaction >> 14) & 1) == 0; // a wand, shield or focus has no first part
        places.suffix = ((item->interaction >> 15) & 1) == 0;
        return places;
    }

    // ---- the tooltip's text: what is the item's own and what each upgrade added ----

    // The number that follows `lead` at the start of a line, or -1
    int NumberAfter(const std::string& line, const char* lead)
    {
        return line.starts_with(lead) ? std::atoi(line.c_str() + std::strlen(lead)) : -1;
    }

    // What a weapon's or off-hand's bonus can roll, for a line of its text; empty when that is not known. From the Guild
    // Wars Wiki's inscription lists; where they disagree or say nothing, there is no range here.
    // `where`: a line the item has of itself, one an inscription gives, or one an upgrade (staff head, wrapping, handle...) gives.
    enum class Where { Own, Inscription, Upgrade };

    std::string RollRange(std::string line, const Where where, const bool staff)
    {
        std::ranges::transform(line, line.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto says = [&line](const char* words) { return line.find(words) != std::string::npos; };
        if (line.starts_with("damage +")) {
            if (says("health is above") || says("enchanted") || says("in a stance") || says("vs. hexed")) {
                return "10-15%";
            }
            if (says("health is below") || says("while hexed")) {
                return "10-20%";
            }
        }
        else if (line.starts_with("armor +")) {
            // a shield handle's or staff wrapping's own
            if (where == Where::Upgrade) {
                if (says("vs. physical damage") || says("vs. elemental damage")) {
                    return "4-7";
                }
                if (line.find('(') == std::string::npos) {
                    return "4-5";
                }
            }
            if (says("health is above") || says("while attacking") || says("while casting") || says("while enchanted")) {
                return "4-5";
            }
            if (says("health is below") || says("while hexed")) {
                return "5-10";
            }
            for (const char* kind : {"fire", "cold", "lightning", "earth", "blunt", "slashing", "piercing"}) {
                if (says((std::string("vs. ") + kind + " damage").c_str())) {
                    return "5-10";
                }
            }
        }
        else if (line.starts_with("received physical damage -")) {
            if (says("while enchanted")) {
                return "1-2";
            }
            if (says("chance:")) {
                return "chance 10-20%";
            }
        }
        else if (says("(chance:") && (line.starts_with("halves casting time o") || line.starts_with("halves skill recharge o"))) {
            // the game says "of spells" in one place and "on spells of item's attribute" in another
            const bool any_spell = says(" of spells (") || says(" on spells (");
            if (where == Where::Own) {
                return staff && any_spell && line.starts_with("halves skill recharge") ? "10-20%" : std::string();
            }
            // an inscription's "of spells" is the weaker mod; with an attribute named it is the stronger one for that attribute
            if (where == Where::Inscription) {
                return any_spell ? "5-10%" : "10-20%";
            }
            return any_spell ? std::string() : "10-20%";
        }
        else if (line.starts_with("health +")) {
            // a shield handle's, with its condition
            if (says("while enchanted") || says("while in a stance")) {
                return "30-45";
            }
            if (says("while hexed")) {
                return "45-60";
            }
            // as of Fortitude: a staff wrapping gives more at least than the grips, hafts and handles of the rest
            if (where == Where::Upgrade && line.find('(') == std::string::npos) {
                return staff ? "20-30" : "10-30";
            }
        }
        else if (line.starts_with("enchantments last ") && where == Where::Upgrade) {
            return "10-20%";
        }
        else if (line.starts_with("energy +") && where == Where::Own && staff && line.find('(') == std::string::npos) {
            return "3-10";
        }
        return {};
    }

    // Whether a line of armour's text is one the rune adds; `rune` is its name from the item's ("Superior Beast Mastery")
    bool FromRune(const std::string& line, std::string rune)
    {
        if (rune.empty()) {
            return false;
        }
        bool graded = false;
        for (const char* grade : {"Minor ", "Major ", "Superior "}) {
            if (rune.starts_with(grade)) {
                rune.erase(0, std::strlen(grade));
                graded = true;
            }
        }
        const bool non_stacking = line.find("(Non-stacking)") != std::string::npos;
        if (rune == "Vigor") {
            return line.starts_with("Health +") && non_stacking;
        }
        if (rune == "Vitae") {
            return NumberAfter(line, "Health +") == 10;
        }
        if (rune == "Attunement") {
            return NumberAfter(line, "Energy +") == 2;
        }
        if (rune == "Absorption") {
            return line.starts_with("Received physical damage -");
        }
        if (rune == "Recovery" || rune == "Restoration" || rune == "Clarity" || rune == "Purity") {
            return line.starts_with("Reduces ");
        }
        // an attribute's rune: its points, and the health the greater ones cost
        return (line.starts_with(rune + " +") && non_stacking) || (graded && line.starts_with("Health -"));
    }

    // Whether a line of armour's text is the insignia's: what is neither the rune's nor what the armour gives by itself
    bool FromInsignia(const std::string& line, const std::string& insignia)
    {
        if (insignia.empty()) {
            return false;
        }
        if (line.starts_with("Energy recovery") || line.find("(Stacking)") != std::string::npos) {
            return false;
        }
        if (line.starts_with("Energy +")) {
            return insignia.starts_with("Radiant") && NumberAfter(line, "Energy +") <= 3;
        }
        if (line.starts_with("Health +")) {
            return NumberAfter(line, "Health +") < 20;
        }
        // a profession's own armour: a large bonus against one of the two great kinds of damage
        const bool inherent = line.find("(vs. elemental damage)") != std::string::npos || line.find("(vs. physical damage)") != std::string::npos;
        return !(inherent && NumberAfter(line, "Armor +") >= 15);
    }

    bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

    // Whether a line is what the weapon's suffix ("Fortitude") or prefix ("Vampiric") adds
    bool FromSuffix(const std::string& line, const std::string& suffix)
    {
        if (suffix == "Fortitude" || suffix == "Endurance" || suffix == "Devotion" || suffix == "Vigor") {
            return line.starts_with("Health +");
        }
        if (suffix == "Defense") {
            return line.starts_with("Armor +") && !Has(line, "vs.");
        }
        if (suffix == "Warding") {
            return Has(line, "(vs. elemental");
        }
        if (suffix == "Shelter") {
            return Has(line, "(vs. physical");
        }
        if (suffix == "Enchanting") {
            return line.starts_with("Enchantments last");
        }
        if (suffix == "Aptitude" || suffix == "Swiftness") {
            return Has(line, "casting time");
        }
        if (suffix == "Quickening" || suffix == "Memory") {
            return Has(line, "recharge");
        }
        // mastery of an attribute, or of a profession
        return Has(line, "(") && Has(line, "chance") && Has(line, " +1");
    }

    bool FromPrefix(const std::string& line, const std::string& prefix)
    {
        if (prefix == "Vampiric") {
            return Has(line, "Life Draining") || Has(line, "Health regeneration");
        }
        if (prefix == "Zealous") {
            return Has(line, "Energy gain on hit") || Has(line, "Energy regeneration");
        }
        if (prefix == "Sundering") {
            return Has(line, "Armor penetration");
        }
        if (prefix == "Barbed") {
            return Has(line, "Bleeding");
        }
        if (prefix == "Crippling") {
            return Has(line, "Crippled");
        }
        if (prefix == "Cruel") {
            return Has(line, "Deep Wound");
        }
        if (prefix == "Poisonous") {
            return Has(line, "Poison");
        }
        if (prefix == "Silencing") {
            return Has(line, "Dazed");
        }
        if (prefix == "Heavy") {
            return Has(line, "Weakness");
        }
        if (prefix == "Furious") {
            return Has(line, "adrenaline");
        }
        if (prefix == "Adept" || prefix == "Swift") {
            return Has(line, "casting time");
        }
        if (prefix == "Hale") {
            return line.starts_with("Health +");
        }
        if (prefix == "Insightful") {
            return line.starts_with("Energy +");
        }
        if (prefix == "Defensive") {
            return line.starts_with("Armor +");
        }
        return false;
    }

    // What the game calls the two parts a weapon of each kind takes
    std::string WeaponPart(const GW::Constants::ItemType type, const bool suffix)
    {
        using GW::Constants::ItemType;
        switch (type) {
            case ItemType::Sword: return suffix ? "Sword Pommel" : "Sword Hilt";
            case ItemType::Axe: return suffix ? "Axe Grip" : "Axe Haft";
            case ItemType::Hammer: return suffix ? "Hammer Grip" : "Hammer Haft";
            case ItemType::Bow: return suffix ? "Bow Grip" : "Bowstring";
            case ItemType::Staff: return suffix ? "Staff Wrapping" : "Staff Head";
            case ItemType::Wand: return "Wand Wrapping";
            case ItemType::Daggers: return suffix ? "Dagger Handle" : "Dagger Tang";
            case ItemType::Scythe: return suffix ? "Scythe Grip" : "Snathe";
            case ItemType::Spear: return suffix ? "Spear Grip" : "Spearhead";
            case ItemType::Shield: return "Shield Handle";
            case ItemType::Offhand: return "Focus Core";
            default: return "Upgrade";
        }
    }

    // The picture of an upgrade: that of one like it among your things, or else of an ordinary one of its sort
    IDirect3DTexture9* UpgradeIcon(const std::string& key, const uint32_t ordinary_file)
    {
        if (const auto items = GW::Items::GetItemArray()) {
            for (const auto item : *items) {
                if (item && item->type == GW::Constants::ItemType::Rune_Mod && Has(Decoded(item->complete_name_enc), key.c_str())) {
                    if (const auto icon = ItemIcon(item); icon && *icon) {
                        return *icon;
                    }
                }
            }
        }
        const auto ordinary = GameDat::Texture(ordinary_file, 1);
        return ordinary ? *ordinary : nullptr;
    }

    ItemText AddItemText(std::vector<GwTooltip::Line>& lines, const GW::Item* item, const std::string& raw)
    {
        constexpr ImU32 BLUE = IM_COL32(85, 155, 255, 255);
        constexpr uint32_t INSIGNIA_FILE = 265847, RUNE_FILE = 151852, INSCRIPTION_FILE = 205889, WEAPON_PART_FILE = 91653;

        struct Block {
            std::string name;
            IDirect3DTexture9* icon = nullptr;
            std::vector<GwTooltip::Line> lines;
        };
        ItemText result;
        std::vector<GwTooltip::Line> own;
        Block insignia, rune, prefix, suffix, inscription;

        const bool armour = IsArmourPiece(item);
        const bool weapon = IsWeaponOrOffhand(item);
        // a unique (green) item's lines are its own, whatever its name looks like
        const bool unique = ItemTools::RarityColor(item) == IM_COL32(96, 235, 96, 255);
        Upgrades upgrades;
        if ((armour || weapon) && !unique) {
            upgrades = UpgradesOf(item);
        }
        const auto painted = [](std::vector<GwTooltip::Span> spans, const ImU32 colour) {
            for (auto& span : spans) {
                if (span.color != TIP_GREY) { // conditions and chances stay grey
                    span.color = colour;
                }
            }
            return spans;
        };

        bool in_inscription = false;
        for (auto& line : GameLines(raw)) {
            const auto& plain = line.plain;
            if (plain.starts_with("Inscription: ")) {
                if (plain == "Inscription: None") {
                    inscription.name = "Unused Inscription Slot";
                }
                else {
                    inscription.name = plain;
                    inscription.icon = UpgradeIcon(plain, INSCRIPTION_FILE);
                    in_inscription = true;
                }
                continue;
            }
            if (line.tag == "@ItemDull") {
                in_inscription = false;
                if (plain == "Two-handed" || plain == "Both hands") {
                    result.two_handed = true;
                }
                else if (!(plain.starts_with("Value:") && item->value)) {
                    result.notes.push_back({line.spans});
                }
                continue;
            }
            if (line.tag == "@ItemBasic" || line.tag.empty()) {
                in_inscription = false;
                // "Armor: 70", "Slashing Dmg: 8-35": the figure in green, as Guild Wars 2 gives Defense
                const auto colon = plain.find(": ");
                if (colon != std::string::npos && !line.spans.empty() && line.spans.front().text.size() > colon + 2 && (Has(plain, "Armor:") || Has(plain, "Dmg:"))) {
                    auto spans = line.spans;
                    const auto figure = spans.front().text.substr(colon + 2);
                    spans.front().text.resize(colon + 2);
                    spans.insert(spans.begin() + 1, {figure, TIP_GREEN});
                    own.push_back({std::move(spans)});
                }
                else if (plain == "Upgrade component") {
                    own.push_back({line.spans});
                }
                else {
                    own.push_back({painted(line.spans, TIP_GREEN)});
                }
                continue;
            }
            // a bonus line: an upgrade's, or the item's own
            if (in_inscription) {
                inscription.lines.push_back({painted(line.spans, BLUE)});
            }
            else if (armour && FromRune(plain, upgrades.rune)) {
                rune.lines.push_back({painted(line.spans, BLUE)});
            }
            else if (armour && FromInsignia(plain, upgrades.insignia)) {
                insignia.lines.push_back({painted(line.spans, BLUE)});
            }
            else if (weapon && !upgrades.rune.empty() && FromSuffix(plain, upgrades.rune)) {
                suffix.lines.push_back({painted(line.spans, BLUE)});
            }
            else if (weapon && !upgrades.insignia.empty() && FromPrefix(plain, upgrades.insignia)) {
                prefix.lines.push_back({painted(line.spans, BLUE)});
            }
            else {
                // an upgrade component's own lines are what it gives, in blue like a fitted one's
                own.push_back({painted(line.spans, item->type == GW::Constants::ItemType::Rune_Mod ? BLUE : TIP_GREEN)});
            }
        }

        if (!insignia.lines.empty()) {
            insignia.name = upgrades.insignia + " Insignia";
            insignia.icon = UpgradeIcon(upgrades.insignia + " Insignia", INSIGNIA_FILE);
        }
        if (!rune.lines.empty()) {
            rune.name = "Rune of " + upgrades.rune;
            rune.icon = UpgradeIcon(rune.name, RUNE_FILE);
        }
        if (!prefix.lines.empty()) {
            prefix.name = upgrades.insignia + " " + WeaponPart(item->type, false);
            prefix.icon = UpgradeIcon(prefix.name, WEAPON_PART_FILE);
        }
        if (!suffix.lines.empty()) {
            suffix.name = WeaponPart(item->type, true) + " of " + upgrades.rune;
            suffix.icon = UpgradeIcon(suffix.name, WEAPON_PART_FILE);
        }

        // the places still empty: said only when the name was read and the game marks the place as open
        const auto slot_mark = Textures::FromAsset("ui/slot_unused.png");
        const auto unused = [slot_mark](Block& block, const std::string& what) {
            block.name = "Unused " + what + " Slot";
            block.icon = slot_mark ? *slot_mark : nullptr;
        };
        if (inscription.name == "Unused Inscription Slot") {
            unused(inscription, "Inscription");
        }
        if (upgrades.known) {
            const auto places = PlacesOf(item);
            if (places.prefix && upgrades.insignia.empty() && insignia.lines.empty() && prefix.lines.empty()) {
                unused(armour ? insignia : prefix, armour ? std::string("Insignia") : WeaponPart(item->type, false));
            }
            if (places.suffix && upgrades.rune.empty() && rune.lines.empty() && suffix.lines.empty()) {
                unused(armour ? rune : suffix, armour ? std::string("Rune") : WeaponPart(item->type, true));
            }
        }

        // what a bonus can roll, after it in grey. Armour's lines read alike but come from armour, runes and insignias, which do not roll these
        const bool component = item->type == GW::Constants::ItemType::Rune_Mod;
        const bool staff = item->type == GW::Constants::ItemType::Staff || Decoded(item->complete_name_enc).find("Staff Wrapping") != std::string::npos;
        const auto add_range = [&](GwTooltip::Line& line, const Where where) {
            if (armour) {
                return;
            }
            std::string plain;
            for (const auto& span : line.spans) {
                plain += span.text;
            }
            if (const auto range = RollRange(plain, where, staff); !range.empty()) {
                line.spans.push_back({"  [" + range + "]", TIP_GREY});
            }
        };
        float gap = 5.f;
        for (auto& line : own) {
            line.gap = gap;
            gap = 0.f;
            add_range(line, component ? Where::Upgrade : Where::Own);
            lines.push_back(std::move(line));
        }
        for (auto* block : {&insignia, &rune, &prefix, &suffix, &inscription}) {
            if (block->name.empty()) {
                continue;
            }
            const auto colour = block->name.starts_with("Unused ") ? TIP_WHITE : BLUE;
            GwTooltip::Line title{{{block->name, colour}}, 11.f};
            title.lead = block->icon;
            lines.push_back(std::move(title));
            for (auto& line : block->lines) {
                add_range(line, block == &inscription ? Where::Inscription : Where::Upgrade);
                lines.push_back(std::move(line));
            }
        }
        return result;
    }

    // The armour a worn piece gives, read from the text the game builds for its tooltip: "Armor: 60", or
    // "Armor: 3-60 (depends on level)" for the gear a hero starts with, which grows with their level, plus the "Armor +n" of
    // runes and insignias. What only counts against one kind of damage ("vs. Fire damage") is left out of the sum and noted in
    // `against`; what is not met (a requirement, a health condition) is left out too.
    int ArmourOf(const GW::Item* item, const int level, const Conditions& context, std::map<std::string, int>* against = nullptr)
    {
        int total = 0;
        for (const auto& line : LinesOf(item)) {
            if (const auto at = line.find("Armor:"); at != std::string::npos) {
                if (!ConditionHolds(line, context)) {
                    continue;
                }
                char* end = nullptr;
                const auto low = static_cast<int>(std::strtol(line.c_str() + at + 6, &end, 10));
                total += low;
                if (end && *end == '-' && line.find("depends on level") != std::string::npos) {
                    const auto high = static_cast<int>(std::strtol(end + 1, nullptr, 10));
                    const auto step = static_cast<float>(std::clamp(level, 1, 20) - 1) / 19.f;
                    total += static_cast<int>(std::lround(static_cast<float>(high - low) * step));
                }
                continue;
            }
            if (const auto at = line.find("Armor +"); at != std::string::npos && ConditionHolds(line, context)) {
                const auto amount = std::atoi(line.c_str() + at + 7);
                if (const auto vs = line.find("(vs. "); vs != std::string::npos) {
                    if (against) {
                        auto kind = line.substr(vs + 5);
                        if (const auto close = kind.find(')'); close != std::string::npos) {
                            kind.resize(close);
                        }
                        (*against)[kind] += amount;
                    }
                }
                else {
                    total += amount;
                }
            }
        }
        return total;
    }

    // What the "Energy +n" lines of an item add, those whose conditions are met
    // What worn gear adds to or takes from maximum health; nothing while the game's text for a piece is still being read.
    // "while ..." bonuses are left out, since they do not hold standing about. Only the best of the non-stacking ones (vigor)
    // counts, and an insignia that gives by the piece it is on gives that piece's line.
    std::optional<int> HealthFromGear(const GW::Bag* equipped)
    {
        if (!equipped || !equipped->items.valid()) {
            return std::nullopt;
        }
        int total = 0;
        int best_non_stacking = 0;
        for (const auto item : equipped->items) {
            if (!item || !item->info_string || !*item->info_string) {
                continue;
            }
            if (Decoded(item->info_string).empty()) {
                return std::nullopt;
            }
            const bool chest = item->type == GW::Constants::ItemType::Chestpiece;
            const bool legs = item->type == GW::Constants::ItemType::Leggings;
            for (const auto& line : LinesOf(item)) {
                const auto at = line.find("Health ");
                if (at == std::string::npos || at + 7 >= line.size() || (line[at + 7] != '+' && line[at + 7] != '-')) {
                    continue;
                }
                const auto lower = Lower(line);
                if (lower.find("while") != std::string::npos) {
                    continue;
                }
                if ((lower.find("chest armor") != std::string::npos && !chest) || (lower.find("leg armor") != std::string::npos && !legs) || (lower.find("other armor") != std::string::npos && (chest || legs))) {
                    continue;
                }
                const auto amount = std::atoi(line.c_str() + at + 7);
                if (amount > 0 && lower.find("(non-stacking)") != std::string::npos) {
                    best_non_stacking = std::max(best_non_stacking, amount);
                }
                else {
                    total += amount;
                }
            }
        }
        return total + best_non_stacking;
    }

    // Morale in percent (100 is neither boost nor death penalty); `otherwise` when the game lists none for them
    uint32_t MoraleOf(const uint32_t agent_id, const uint32_t otherwise)
    {
        if (const auto world = GW::GetWorldContext()) {
            for (const auto& link : world->party_morale_related) {
                if (link.party_member_info && link.party_member_info->agent_id == agent_id) {
                    return link.party_member_info->morale;
                }
            }
        }
        return otherwise;
    }

    // Estimate hero maximum health for outposts and missing readings from level, gear and morale or death penalty.
    // The player's estimate is only for comparison in the log. Game thread.
    void WorkOutHeroHealth()
    {
        static ULONGLONG next = 0;
        static std::unordered_map<uint32_t, uint32_t> last;
        static std::map<uint32_t, std::pair<int, uint32_t>> told;
        const auto now = GetTickCount64();
        const auto instance = GW::Map::GetInstanceType();
        if (now < next || instance == GW::Constants::InstanceType::Loading) {
            return;
        }
        next = now + 500;
        const auto base = [](const uint32_t level) { return 100 + 20 * (static_cast<int>(std::clamp(level, 1u, 20u)) - 1); };
        // morale boost and death penalty are a percentage of what the level alone gives, not of what gear adds
        const auto of_morale = [&base](const uint32_t level, const uint32_t morale) { return static_cast<int>(std::lround(base(level) * (static_cast<int>(morale) - 100) / 100.0)); };
        const auto tell = [](const uint32_t agent_id, const char* whose, const int sum, const uint32_t game) {
            if (auto& seen = told[agent_id]; seen != std::pair{sum, game}) {
                seen = {sum, game};
                Log::Log("health from gear: %s (agent %u) %d, the game says %u", whose, agent_id, sum, game);
            }
        };

        const auto world = GW::GetWorldContext();
        const uint32_t own_morale = world && world->morale ? world->morale : 100u;
        if (const auto self = GW::Agents::GetControlledCharacter()) {
            const auto inventory = GW::Items::GetInventory();
            const auto equipped = inventory ? inventory->equipped_items : nullptr;
            if (const auto gear = HealthFromGear(equipped)) {
                const auto morale = MoraleOf(self->agent_id, own_morale);
                const auto sum = base(self->level) + *gear + of_morale(self->level, morale);
                tell(self->agent_id, "you", sum, self->max_hp);
                static std::pair<int, uint32_t> listed;
                if (self->max_hp && std::abs(sum - static_cast<int>(self->max_hp)) > 1 && listed != std::pair{sum, self->max_hp}) {
                    listed = {sum, self->max_hp};
                    Log::Log("health from gear: level %u, morale %u, gear %+d", static_cast<unsigned>(self->level), morale, *gear);
                    for (const auto item : equipped->items) {
                        if (!item || !item->info_string || !*item->info_string) {
                            continue;
                        }
                        std::string lines;
                        for (const auto& line : LinesOf(item)) {
                            if (line.find("Health") != std::string::npos) {
                                lines += " [" + line + "]";
                            }
                        }
                        Log::Log("health from gear:   type %u%s", static_cast<unsigned>(item->type), lines.c_str());
                    }
                }
            }
        }

        std::unordered_map<uint32_t, uint32_t> found;
        const auto party = GW::PartyMgr::GetPartyInfo();
        const auto player_number = GW::PlayerMgr::GetPlayerNumber();
        if (party) {
            for (const auto& hero : party->heroes) {
                if (hero.owner_player_id != player_number || !hero.agent_id) {
                    continue;
                }
                const auto agent = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(hero.agent_id));
                const auto level = agent && agent->GetIsLivingType() && agent->level ? static_cast<uint32_t>(agent->level) : static_cast<uint32_t>(hero.level);
                const auto inventory = GW::Items::GetHeroInventory(hero.hero_id);
                const auto gear = level ? HealthFromGear(inventory ? inventory->equipped_items : nullptr) : std::nullopt;
                if (!gear) {
                    // still being read: what it was stands
                    if (const auto before = last.find(hero.agent_id); before != last.end()) {
                        found.insert(*before);
                    }
                    continue;
                }
                const auto morale = MoraleOf(hero.agent_id, own_morale);
                const auto sum = std::max(1, base(level) + *gear + of_morale(level, morale));
                found[hero.agent_id] = static_cast<uint32_t>(sum);
                tell(hero.agent_id, "hero", sum, agent && agent->GetIsLivingType() ? agent->max_hp : 0u);
            }
        }
        if (found != last) {
            last = found;
            GameData::SetWorkedOutHp(std::move(found));
        }
    }

    int EnergyOf(const GW::Item* item, const Conditions& context)
    {
        int total = 0;
        for (const auto& line : LinesOf(item)) {
            if (const auto at = line.find("Energy +"); at != std::string::npos && ConditionHolds(line, context)) {
                total += std::atoi(line.c_str() + at + 8);
            }
        }
        return total;
    }

    const std::string& AttributeName(const uint32_t name_id)
    {
        static std::map<uint32_t, std::unique_ptr<EncString>> cache;
        auto& entry = cache[name_id];
        if (!entry) {
            entry = std::make_unique<EncString>(name_id);
        }
        return entry->string();
    }

    GW::Bag* StorageByPane(GW::Inventory* inventory, int pane);

    GW::Bag* BagByIndex(GW::Inventory* inventory, const int index)
    {
        if (!inventory) {
            return nullptr;
        }
        GW::Bag* const all[5] = {inventory->backpack, inventory->belt_pouch, inventory->bag1, inventory->bag2, inventory->equipment_pack};
        return all[std::clamp(index, 0, 4)];
    }

    // The item a bag is carried as: the game marks it with the bag it makes
    GW::Item* ItemOfBag(const GW::Bag* bag)
    {
        if (!bag) {
            return nullptr;
        }
        if (bag->container_item) {
            if (const auto item = GW::Items::GetItemById(bag->container_item)) {
                return item;
            }
        }
        if (const auto items = GW::Items::GetItemArray()) {
            for (const auto item : *items) {
                if (item && item->bag_equipped == bag) {
                    return item;
                }
            }
        }
        return nullptr;
    }

    void OpenBagManagement()
    {
        manage_native_bags.store(true);
        upgrade_pending.store(0);
        kit_pending.store(0);
    }

    void ApplyHoldingRune(const int index)
    {
        const int kind = holding_rune.load();
        if (!HoldingRuneFits(index) || !ItemOfBag(BagByIndex(GW::Items::GetInventory(), index))) {
            Toast(kind == 1 ? "Choose an equipped belt pouch." : "Choose an equipped bag.");
            return;
        }
        const auto rune = upgrade_pending.exchange(0);
        if (rune) {
            holding_rune.store(0);
            GiveUpgradeTo(rune, CONTAINER_SLOT_HASHES[index]);
        }
    }

    // The game exposes bag buttons on both Inventory and the main interface.
    // Its native belt-pouch drag sends a mouse-up with mode 6 to that slot.
    bool SendContainerDrop(const uint32_t item_id, const int destination)
    {
        if (destination <= 0 || destination >= static_cast<int>(std::size(CONTAINER_SLOT_HASHES))) {
            return false;
        }
        const auto slot = ContainerControl(CONTAINER_SLOT_HASHES[destination]);
        constexpr uintptr_t held_item_offset = 0x815E38;
        const auto record = reinterpret_cast<std::array<uint32_t, 4>*>(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) + held_item_offset);
        if (!slot || IsBadReadPtr(record, sizeof(*record)) || IsBadWritePtr(record, sizeof(*record))
            || ((*record)[0] != 0 && (*record)[0] != 3) || (*record)[1] != 0) {
            return false;
        }
        const auto saved = *record;
        const std::array<uint32_t, 4> held{6, 0, item_id, 0};
        *record = held;
        const auto x = std::bit_cast<uint32_t>(25.f);
        const auto y = std::bit_cast<uint32_t>(24.f);
        uint32_t packet[] = {x, y, 6, item_id, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(record)), 0, 0, x};
        GW::UI::SendFrameUIMessage(slot, GW::UI::UIMessage::kMouseUp, packet);
        if (*record == held) {
            *record = saved;
        }
        Log::Log("inventory window: sent native container drop for %u to slot %d", item_id, destination);
        return true;
    }

    void EquipDroppedBag(const GW::Item* item, const int destination)
    {
        const auto& name = Decoded(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
        const bool pouch = name == "Belt Pouch";
        const bool pack = name.ends_with("Equipment Pack");
        const bool regular = name == "Bag" || name == "Charr Bag" || name == "Zehtuka's Pack";
        if (!(pouch || pack || regular)) {
            Toast("Double-click the container to equip it.");
            return;
        }
        if (!((pouch && destination == 1) || (regular && (destination == 2 || destination == 3)) || (pack && destination == 4))) {
            Toast("This container does not fit that slot.");
            return;
        }
        const auto item_id = item->item_id;
        GW::GameThread::Enqueue([item_id, destination] {
            const auto inventory = GW::Items::GetInventory();
            const auto bag = BagByIndex(inventory, destination);
            if (!inventory || ItemOfBag(bag)) {
                Toast("Unequip the container in that slot first.");
                return;
            }
            const auto moving = GW::Items::GetItemById(item_id);
            if (!moving || moving->type != GW::Constants::ItemType::Bag || moving->bag_equipped
                || !moving->bag || !moving->bag->IsInventoryBag() || GW::Items::GetItemBySlot(moving->bag, moving->slot + 1) != moving) {
                return;
            }
            const bool targeted = SendContainerDrop(item_id, destination);
            if (!targeted && destination == 3 && !ItemOfBag(BagByIndex(inventory, 2))) {
                Toast("The second slot is unavailable. Try equipping in the first bag slot.");
                return;
            }
            if (!targeted && !GW::Items::UseItem(moving)) {
                Toast("The game did not accept the equip request.");
                return;
            }
            Later(1800, [item_id, destination] {
                const auto equipped = ItemOfBag(BagByIndex(GW::Items::GetInventory(), destination));
                if (!equipped || equipped->item_id != item_id) {
                    Log::Log("inventory window: container %u did not equip in slot %d", item_id, destination);
                    Toast("The container did not equip. Try double-clicking it.");
                }
            });
        });
    }

    void UnequipBag(const uint32_t item_id, const int index, const int destination = -1, const int destination_slot = -1)
    {
        GW::GameThread::Enqueue([=] {
            const auto inventory = GW::Items::GetInventory();
            const auto bag = index > 0 && index < 5 ? BagByIndex(inventory, index) : nullptr;
            const auto item = ItemOfBag(bag);
            if (!item || item->item_id != item_id || !bag->items.valid()) {
                return;
            }
            if (std::ranges::any_of(bag->items, [](const auto entry) { return entry != nullptr; })) {
                Toast("Empty this bag before unequipping it.");
                return;
            }
            for (int i = 0; i < 4; ++i) {
                if (i == index || (destination >= 0 && i != destination)) {
                    continue;
                }
                const auto target = BagByIndex(inventory, i);
                if (!target || !target->items.valid()) {
                    continue;
                }
                for (uint32_t slot = 0; slot < target->items.size(); ++slot) {
                    if (!target->items[slot] && (destination_slot < 0 || slot == static_cast<uint32_t>(destination_slot))) {
                        if (!GW::Items::MoveItem(item, target, slot)) {
                            Toast("Could not remove the bag. Use Manage bags to try in Guild Wars.");
                        }
                        return;
                    }
                }
            }
            Toast("Choose an empty slot in another bag.");
        });
    }

    void BagEquipmentMenu(const int index)
    {
        bag_menu_request = index;
    }

    void DrawBagEquipmentMenu()
    {
        static int index = 0;
        if (bag_menu_request >= 0) {
            index = bag_menu_request;
            bag_menu_request = -1;
            ImGui::OpenPopup("##bag_equipment");
        }
        GwUi::PushTheme();
        if (ImGui::BeginPopup("##bag_equipment")) {
            const auto item = index ? ItemOfBag(BagByIndex(GW::Items::GetInventory(), index)) : nullptr;
            if (item && ImGui::MenuItem("Unequip bag")) {
                UnequipBag(item->item_id, index);
            }
            if (ImGui::MenuItem("Manage bags in Guild Wars")) {
                OpenBagManagement();
            }
            ImGui::EndPopup();
        }
        GwUi::PopTheme();
    }

    void Later(const ULONGLONG milliseconds, std::function<void()> action)
    {
        std::scoped_lock lock(delayed_mutex);
        delayed.push_back({GetTickCount64() + milliseconds, std::move(action)});
    }

    bool IsWeaponOrOffhand(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        switch (item->type) {
            case ItemType::Axe:
            case ItemType::Bow:
            case ItemType::Hammer:
            case ItemType::Wand:
            case ItemType::Staff:
            case ItemType::Sword:
            case ItemType::Daggers:
            case ItemType::Scythe:
            case ItemType::Spear:
            case ItemType::Offhand:
            case ItemType::Shield:
                return true;
            default:
                return false;
        }
    }

    bool IsOffhand(const GW::Item* item)
    {
        return item->type == GW::Constants::ItemType::Offhand || item->type == GW::Constants::ItemType::Shield;
    }

    // Two-handed: a bow, hammer, scythe or staff leaves no hand for a shield or focus
    bool IsTwoHanded(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        return item->type == ItemType::Bow || item->type == ItemType::Hammer || item->type == ItemType::Scythe || item->type == ItemType::Staff;
    }

    std::string toast;
    ULONGLONG toast_until = 0;

    void Toast(const std::string& text)
    {
        toast = text;
        toast_until = GetTickCount64() + 3500;
    }

    // Uses the kit on the item that is clicked: an identification kit identifies it; a salvage kit starts a salvage, and the game's own
    // salvage window then asks what to take, as it does when the kit is used from the game's bags
    void UseKitOn(const uint32_t kit_id, const uint32_t item_id)
    {
        GW::GameThread::Enqueue([kit_id, item_id] {
            const auto kit = ItemTools::KitInBags(kit_id);
            const auto item = GW::Items::GetItemById(item_id);
            if (!kit) {
                Toast("That kit is used up.");
                return;
            }
            if (!item) {
                return;
            }
            if (ItemTools::IsIdentificationKit(kit)) {
                if (ItemTools::CanBeIdentified(item)) {
                    Log::Log("inventory window: identify item %u with kit %u", item_id, kit_id);
                    GW::Items::IdentifyItem(kit_id, item_id);
                }
                else {
                    Toast("That cannot be identified.");
                }
            }
            else if (ItemTools::IsSalvageKit(kit)) {
                const bool worn = item->bag && item->bag->bag_type == GW::Constants::BagType::Equipped;
                if (ItemTools::CanBeSalvaged(item) || ItemTools::CanTakeUpgrades(item, kit)) {
                    const auto started = GW::Items::SalvageStart(kit_id, item_id);
                    Log::Log("inventory window: salvage item %u with kit %u%s, started %d", item_id, kit_id, worn ? " (worn)" : "", started ? 1 : 0);
                }
                else {
                    Toast(worn ? "Worn gear: armour with a rune or insignia only, with an Expert kit or better." : "That cannot be salvaged.");
                }
            }
        });
    }

    // "Destroy it for good?", for an item let go of over the world in a town, where it cannot be dropped
    void DestroyPrompt(ImFont* font, const float u, const ImVec2& min, const ImVec2& max, const float from_bottom)
    {
        const auto item_id = destroy_pending.load();
        if (!item_id) {
            return;
        }
        const auto item = GW::Items::GetItemById(item_id);
        if (!item) {
            destroy_pending.store(0);
            return;
        }
        const auto size = TextSizes::inventoryDialog * u * Fonts::HudScale();
        const auto& name = Decoded(item->complete_name_enc);
        const std::string text = "Destroy " + (name.empty() ? std::string("this item") : name) + (item->quantity > 1 ? std::format(" (all {})", static_cast<unsigned>(item->quantity)) : std::string()) + " for good? It cannot be dropped here.";
        const auto text_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str()).x;
        const auto destroy_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, "Destroy").x + 16.f * u;
        const auto cancel_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, "Cancel").x + 16.f * u;
        const auto pad = 10.f * u;
        const auto total = text_width + pad * 4.f + destroy_width + cancel_width;
        const ImVec2 box_min{std::round((min.x + max.x) / 2.f - total / 2.f), std::round(max.y - from_bottom * u)};
        const ImVec2 box_max{std::round((min.x + max.x) / 2.f + total / 2.f), std::round(max.y - from_bottom * u + size + pad * 1.4f)};
        auto* draw_list = ImGui::GetForegroundDrawList();
        draw_list->AddRectFilled(box_min, box_max, IM_COL32(52, 20, 14, 248));
        draw_list->AddRect(box_min, box_max, IM_COL32(220, 130, 70, 255));
        draw_list->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.7f}, IM_COL32(255, 214, 180, 255), text.c_str());
        const auto button = [&](const float right_edge, const float width, const char* label, const bool danger) {
            const ImVec2 button_min{right_edge - width, box_min.y + pad * 0.35f};
            const ImVec2 button_max{right_edge, box_max.y - pad * 0.35f};
            const bool over = Over(button_min, button_max);
            draw_list->AddRectFilled(button_min, button_max, danger ? (over ? IM_COL32(150, 52, 36, 255) : IM_COL32(110, 38, 28, 255)) : (over ? IM_COL32(86, 72, 46, 255) : IM_COL32(54, 46, 32, 255)));
            draw_list->AddRect(button_min, button_max, IM_COL32(236, 208, 140, 200));
            draw_list->AddText(font, size, {button_min.x + 8.f * u, button_min.y + (button_max.y - button_min.y - size) / 2.f}, CREAM, label);
            return over && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        };
        if (button(box_max.x - pad * 0.5f, cancel_width, "Cancel", false)) {
            destroy_pending.store(0);
        }
        else if (button(box_max.x - pad * 0.5f - cancel_width - pad * 0.5f, destroy_width, "Destroy", true)) {
            destroy_pending.store(0);
            GW::GameThread::Enqueue([item_id] {
                if (const auto found = GW::Items::GetItemById(item_id)) {
                    Log::Log("inventory window: destroying item %u", item_id);
                    GW::Items::DestroyItem(item_id);
                }
            });
        }
    }

    // The line shown while a kit waits for an item, with a way out. True when Cancel was pressed.
    void KitPrompt(ImFont* font, const float u, const ImVec2& min, const ImVec2& max, const float from_bottom)
    {
        const auto kit_id = kit_pending.load();
        if (!kit_id) {
            return;
        }
        const auto kit = ItemTools::KitInBags(kit_id);
        if (!kit) {
            kit_pending.store(0);
            return;
        }
        const auto size = TextSizes::inventoryDialog * u * Fonts::HudScale();
        const std::string text = std::string(ItemTools::IsIdentificationKit(kit) ? "Click the item to identify" : "Click the item to salvage") + " with " + (Decoded(kit->complete_name_enc).empty() ? std::string("the kit") : Decoded(kit->complete_name_enc));
        const auto text_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str()).x;
        const auto cancel_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, "Cancel").x + 16.f * u;
        const auto pad = 10.f * u;
        const auto total = text_width + pad * 3.f + cancel_width;
        const ImVec2 box_min{std::round((min.x + max.x) / 2.f - total / 2.f), std::round(max.y - from_bottom * u)};
        const ImVec2 box_max{std::round((min.x + max.x) / 2.f + total / 2.f), std::round(max.y - from_bottom * u + size + pad * 1.4f)};
        auto* draw_list = ImGui::GetForegroundDrawList();
        draw_list->AddRectFilled(box_min, box_max, IM_COL32(30, 28, 22, 248));
        draw_list->AddRect(box_min, box_max, GOLD);
        draw_list->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.7f}, CREAM, text.c_str());
        const ImVec2 cancel_min{box_max.x - cancel_width - pad * 0.5f, box_min.y + pad * 0.35f};
        const ImVec2 cancel_max{box_max.x - pad * 0.5f, box_max.y - pad * 0.35f};
        const bool over_cancel = Over(cancel_min, cancel_max);
        draw_list->AddRectFilled(cancel_min, cancel_max, over_cancel ? IM_COL32(86, 72, 46, 255) : IM_COL32(54, 46, 32, 255));
        draw_list->AddRect(cancel_min, cancel_max, IM_COL32(236, 208, 140, 200));
        draw_list->AddText(font, size, {cancel_min.x + 8.f * u, cancel_min.y + (cancel_max.y - cancel_min.y - size) / 2.f}, CREAM, "Cancel");
        if (over_cancel && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            kit_pending.store(0);
        }
    }

    // Why an item may not go into a weapon set; empty when it may. The game lets a shield or focus sit beside a two-handed
    // weapon (it only has no use there), so that is left alone and shown on the slot instead. `place` is 0 for
    // the weapon place, 1 for the offhand place and -1 when the item takes whichever fits.
    std::string WeaponSetProblem(const GW::Inventory* inventory, const int set, const GW::Item* item, const int place)
    {
        if (!inventory || set < 0 || set > 3) {
            return {};
        }
        if (place == 1 && !IsOffhand(item)) {
            return "Only a shield or a focus goes in the offhand place.";
        }
        if (place == 0 && IsOffhand(item)) {
            return "A shield or a focus goes in the offhand place.";
        }
        return {};
    }

    void EquipLater(const uint32_t item_id, const uint32_t agent_id, const ULONGLONG milliseconds)
    {
        Later(milliseconds, [item_id, agent_id] {
            if (const auto item = GW::Items::GetItemById(item_id)) {
                EquipTo(item, agent_id);
            }
        });
    }

    // Called once a frame, after the slots have been drawn: starts, carries and ends a drag
    void FinishDrag(const uint32_t agent_id, GW::Inventory* player_inventory, GW::Inventory* worn_inventory, const uint32_t active_set)
    {
        const auto mouse = ImGui::GetMousePos();
        if (drag.pending && !drag.active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const auto dx = mouse.x - drag.press.x;
            const auto dy = mouse.y - drag.press.y;
            if (dx * dx + dy * dy > 36.f) {
                drag.active = true;
            }
        }
        if (drag.active) {
            // the item in hand follows the mouse
            ImGui::SetNextFrameWantCaptureMouse(true);
            if (const auto item = GW::Items::GetItemById(drag.item_id)) {
                const auto draw_list = ImGui::GetForegroundDrawList();
                const auto half = 22.f;
                const ImVec2 min{mouse.x - half, mouse.y - half};
                const ImVec2 max{mouse.x + half, mouse.y + half};
                draw_list->AddRectFilled(min, max, IM_COL32(16, 15, 14, 200));
                if (const auto icon = ItemIcon(item); icon && *icon) {
                    draw_list->AddImage(*icon, {min.x + 2.f, min.y + 2.f}, {max.x - 2.f, max.y - 2.f}, {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 215));
                }
                draw_list->AddRect(min, max, GOLD, 0.f, 0, 2.f);
            }
        }
        if ((!drag.pending && !drag.active) || ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            return;
        }

        // let go
        const auto from = drag.from;
        const auto to = hovered_drop;
        const auto item_id = drag.item_id;
        const bool carried = drag.active;
        drag = {};
        if (!carried) {
            // a plain click on a weapon set takes that set in hand
            if (from.kind == Spot::WeaponSet && static_cast<uint32_t>(from.a) != active_set) {
                InventoryWindow::ActivateWeaponSet(from.a);
            }
            return;
        }
        const auto item = GW::Items::GetItemById(item_id);
        if (from.kind == Spot::BagEquipment) {
            if (to.kind == Spot::BagSlot) {
                UnequipBag(item_id, from.a, to.a, to.b);
            }
            return;
        }
        if (to.kind == Spot::BagEquipment) {
            if (item && item->type == GW::Constants::ItemType::Bag && from.kind == Spot::BagSlot) {
                EquipDroppedBag(item, to.a);
            }
            else if (item && item->type == GW::Constants::ItemType::Rune_Mod) {
                Toast("Double-click the holding rune, then click the bag to upgrade.");
            }
            return;
        }
        // let go over the world, outside all of these windows: dropped where it can be, destroyed (after asking) where it cannot
        if (item && to.kind == Spot::None) {
            const auto inside = [&mouse](const std::atomic<int> (&rect)[4], const bool shown) {
                return shown && mouse.x >= static_cast<float>(rect[0].load()) && mouse.x < static_cast<float>(rect[2].load()) && mouse.y >= static_cast<float>(rect[1].load()) && mouse.y < static_cast<float>(rect[3].load());
            };
            const bool over_window = inside(window_rect, window_open.load()) || inside(bags_rect, bags_shown.load()) || inside(bank_rect, bank_open.load());
            if (!over_window) {
                if (from.kind != Spot::BagSlot) {
                    Toast("Put it in the bags first.");
                }
                else if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable) {
                    GW::GameThread::Enqueue([item_id] {
                        const auto found = GW::Items::GetItemById(item_id);
                        if (!found) {
                            return;
                        }
                        const auto bag = found->bag ? static_cast<int>(found->bag->bag_id()) : -1;
                        // as GWToolbox's drop command has it: only the backpack and the bags, and not what has been customized
                        const bool in_bags = bag >= static_cast<int>(GW::Constants::Bag::Backpack) && bag <= static_cast<int>(GW::Constants::Bag::Bag_2);
                        Log::Log("inventory window: dropping item %u (%u) type %u interaction 0x%X bag %d customized %d", item_id, static_cast<unsigned>(found->quantity), static_cast<unsigned>(found->type), found->interaction, bag, (found->customized && *found->customized) ? 1 : 0);
                        if (!in_bags) {
                            Toast("Only items in the backpack and the bags can be dropped.");
                        }
                        else if (found->customized && *found->customized) {
                            Toast("An item that has been customized cannot be dropped.");
                        }
                        else {
                            // the way the game does it, and the message GWCA sends only if that cannot be done
                            const bool sent = DropIntoWorld(item_id) || GW::Items::DropItem(found, found->quantity);
                            Log::Log("inventory window: the drop was %s", sent ? "sent" : "refused");
                            // a drop the game accepts takes the item out of the bags: look again a moment later, and say what became of it
                            Later(1500, [item_id] {
                                GW::GameThread::Enqueue([item_id] {
                                    const auto after = GW::Items::GetItemById(item_id);
                                    const auto bag = after && after->bag ? static_cast<int>(after->bag->bag_id()) : -1;
                                    Log::Log("inventory window: item %u a moment after the drop: %s (bag %d)", item_id, after ? "still there" : "gone", bag);
                                });
                            });
                        }
                    });
                }
                else {
                    destroy_pending.store(item_id);
                }
            }
            return;
        }
        if (!item || to.kind == Spot::None || (to.kind == from.kind && to.a == from.a && to.b == from.b)) {
            return;
        }
        const bool from_worn = from.kind == Spot::Equipment || from.kind == Spot::WeaponSet;
        // a hero's armour can only be replaced, never taken off: the game does not allow it, and asking it to drops the connection
        if (from.kind == Spot::Equipment && from.a < 5 && agent_id != GW::Agents::GetControlledCharacterId() && (to.kind == Spot::BagSlot || to.kind == Spot::BagTab)) {
            Toast("A hero's armour cannot be taken off, only replaced.");
            return;
        }
        switch (to.kind) {
            case Spot::StorageSlot:
                if (from_worn) {
                    Toast("Put it in the bags first.");
                    break;
                }
                [[fallthrough]];
            case Spot::BagSlot:
            case Spot::BagTab: {
                // into a bag, or a pane of the vault: to the slot let go over, or the first free one when it was a tab
                const auto bag = to.kind == Spot::StorageSlot ? StorageByPane(player_inventory, to.a) : BagByIndex(player_inventory, to.a);
                if (!bag) {
                    return;
                }
                uint32_t slot = static_cast<uint32_t>(to.b);
                if (to.kind == Spot::StorageSlot && to.a == -1) {
                    // the material storage has a place for each material: the one the item belongs to
                    const auto material = GW::Items::GetMaterialSlot(item);
                    if (material == GW::Constants::MaterialSlot::Count) {
                        Toast("That is not a material.");
                        return;
                    }
                    slot = static_cast<uint32_t>(material);
                }
                if (to.kind == Spot::BagTab) {
                    slot = UINT32_MAX;
                    for (uint32_t i = 0; i < bag->items.size(); i++) {
                        if (!bag->items[i]) {
                            slot = i;
                            break;
                        }
                    }
                    if (slot == UINT32_MAX) {
                        return;
                    }
                }
                const auto bag_id = bag->bag_id();
                GW::GameThread::Enqueue([item_id, bag_id, slot] {
                    if (const auto moving = GW::Items::GetItemById(item_id)) {
                        GW::Items::MoveItem(moving, bag_id, slot, 0);
                    }
                });
                break;
            }
            case Spot::Equipment:
                if (!from_worn && Equippable(item)) {
                    EquipLater(item_id, agent_id, 0);
                }
                break;
            case Spot::WeaponSet:
                if (!from_worn && !IsWeaponOrOffhand(item)) {
                    Toast("That is not a weapon, a shield or a focus.");
                }
                else if (!from_worn) {
                    if (const auto problem = WeaponSetProblem(worn_inventory, to.a, item, to.b); !problem.empty()) {
                        Toast(problem);
                        break;
                    }
                    // the game equips into the set in hand, so that set is taken first
                    if (static_cast<uint32_t>(to.a) != active_set) {
                        InventoryWindow::ActivateWeaponSet(to.a);
                        EquipLater(item_id, agent_id, 450);
                    }
                    else {
                        EquipLater(item_id, agent_id, 0);
                    }
                }
                break;
            default:
                break;
        }
    }

    const GW::Item* FirstOfType(const GW::Bag* equipped, const GW::Constants::ItemType type)
    {
        if (!equipped) {
            return nullptr;
        }
        for (const auto item : equipped->items) {
            if (item && item->type == type) {
                return item;
            }
        }
        return nullptr;
    }
    // ---- the vault (Xunlai storage): its panes in one window, with a search ----

    // The Vault Box window's frame hash, to anchor to the game's own window; unknown until the probe has found it (0: ours is put at a fixed place)
    constexpr uint32_t BANK_HASH = 2315448754u;

    GW::Bag* StorageByPane(GW::Inventory* inventory, int pane)
    {
        if (inventory && pane == -1) {
            return inventory->material_storage;
        }
        if (!inventory || pane < 0 || pane > 13) {
            return nullptr;
        }
        GW::Bag* const all[14] = {inventory->storage1, inventory->storage2, inventory->storage3, inventory->storage4, inventory->storage5, inventory->storage6, inventory->storage7,
                                  inventory->storage8, inventory->storage9, inventory->storage10, inventory->storage11, inventory->storage12, inventory->storage13, inventory->storage14};
        return all[pane];
    }

    struct VaultItem {
        const GW::Item* item;
        int pane; // -1: the material storage
        int slot;
    };

    // The words an item's kind is searched by: what the tooltip calls it, and what else players call it
    const char* KindWords(const GW::Constants::ItemType type)
    {
        using GW::Constants::ItemType;
        switch (type) {
            case ItemType::Salvage:
            case ItemType::CC_Shards: return "salvage item";
            case ItemType::Axe: return "axe weapon martial";
            case ItemType::Bag: return "bag";
            case ItemType::Boots: return "foot armor armour boots feet";
            case ItemType::Bow: return "bow weapon martial";
            case ItemType::Bundle: return "bundle";
            case ItemType::Chestpiece: return "chest armor armour";
            case ItemType::Rune_Mod: return "upgrade component mod";
            case ItemType::Usable: return "consumable usable";
            case ItemType::Dye: return "dye";
            case ItemType::Materials_Zcoins: return "crafting material";
            case ItemType::Offhand: return "focus offhand off-hand weapon caster";
            case ItemType::Gloves: return "hand armor armour gloves";
            case ItemType::Hammer: return "hammer weapon martial two-handed";
            case ItemType::Headpiece: return "head armor armour headgear";
            case ItemType::Key: return "key";
            case ItemType::Leggings: return "leg armor armour leggings";
            case ItemType::Gold_Coin: return "gold coins money";
            case ItemType::Quest_Item: return "quest item";
            case ItemType::Wand: return "wand weapon caster";
            case ItemType::Shield: return "shield offhand off-hand weapon";
            case ItemType::Staff: return "staff weapon caster two-handed";
            case ItemType::Sword: return "sword weapon martial";
            case ItemType::Kit: return "kit tool";
            case ItemType::Trophy: return "trophy";
            case ItemType::Scroll: return "scroll";
            case ItemType::Daggers: return "daggers weapon martial";
            case ItemType::Present: return "present gift";
            case ItemType::Minipet: return "miniature minipet";
            case ItemType::Scythe: return "scythe weapon martial two-handed";
            case ItemType::Spear: return "spear weapon martial";
            case ItemType::Storybook: return "book";
            case ItemType::Costume: return "costume";
            case ItemType::Costume_Headpiece: return "costume headpiece";
            default: return "";
        }
    }

    // What an item salvages into, asked for on the game's thread the first time a search looks at the item
    struct SalvageWords {
        std::wstring of;   // the item it was asked for, by name: an item's number is used again
        std::wstring text; // the game's encoded text
    };
    std::mutex salvage_mutex;
    std::map<uint32_t, SalvageWords> salvage_known;

    std::wstring SalvageOf(const GW::Item* item)
    {
        if (!item->name_enc) {
            return {};
        }
        const auto item_id = item->item_id;
        {
            std::scoped_lock lock(salvage_mutex);
            const auto [known, added] = salvage_known.try_emplace(item_id);
            if (!added && known->second.of == item->name_enc) {
                return known->second.text;
            }
            known->second = {item->name_enc, {}};
        }
        GW::GameThread::Enqueue([item_id] {
            const auto wanted = GW::Items::GetItemById(item_id);
            auto text = wanted ? ItemTools::SalvageText(wanted) : std::wstring();
            std::scoped_lock lock(salvage_mutex);
            salvage_known[item_id].text = std::move(text);
        });
        return {};
    }

    // Everything an item can be found by
    ItemSearch::Text SearchText(const GW::Item* item)
    {
        ItemSearch::Text found;
        for (const auto encoded : {item->complete_name_enc, item->name_enc, item->single_item_name, item->info_string}) {
            found.words += Decoded(encoded);
            found.words += '\n';
        }
        found.tags = KindWords(item->type);
        const bool gear = IsWeaponOrOffhand(item) || IsArmourPiece(item);
        // the rarity by its name and by its colour, as players say it
        if (const auto rarity = RarityName(ItemTools::RarityColor(item), gear)) {
            const std::string name = rarity;
            found.tags += " " + name + " " + (name == "Rare" ? "gold" : name == "Uncommon" ? "purple" : name == "Magical" ? "blue" : name == "Unique" ? "green" : "white");
        }
        if (gear && ItemTools::CanBeIdentified(item)) {
            found.tags += " unidentified";
        }
        if (item->customized && *item->customized) {
            found.tags += " customized " + Text::Utf8(item->customized);
        }
        // the materials by name, without the "Common Materials:" before them, which would answer to "common"
        if (const auto salvage = SalvageOf(item); !salvage.empty()) {
            found.tags += " salvage salvageable";
            for (const auto& line : GameLines(DecodedRaw(salvage))) {
                const auto colon = line.plain.find(": ");
                found.words += colon == std::string::npos ? line.plain : line.plain.substr(colon + 2);
                found.words += '\n';
            }
        }
        found.words = ItemSearch::Lower(std::move(found.words));
        found.tags = ItemSearch::Lower(std::move(found.tags));
        return found;
    }

    bool ItemMatches(const GW::Item* item, const ItemSearch::Query& wanted)
    {
        if (!item) {
            return false;
        }
        // Treat junk as a filter, even for items with "junk" in their description.
        if (std::ranges::none_of(wanted, [](const auto& term) { return term.text == "junk"; })) {
            return ItemSearch::Matches(wanted, SearchText(item));
        }
        auto rest = wanted;
        for (const auto& term : wanted) {
            if (term.text == "junk" && term.excluded == ItemTools::IsJunk(item)) {
                return false;
            }
        }
        std::erase_if(rest, [](const auto& term) { return term.text == "junk"; });
        return rest.empty() || ItemSearch::Matches(rest, SearchText(item));
    }

    // A box to type a search in: a real text box in a window of its own, so that typing, pasting and deleting work as usual
    void SearchBox(const char* id, const View& view, const float dx, const float dy, const float width, const float height, char* buffer, const size_t size, const char* hint, const bool bare = false)
    {
        const auto box_min = view.At(dx, dy);
        const auto box_max = view.At(dx + width, dy + height);
        ImGui::SetNextWindowPos(box_min);
        ImGui::SetNextWindowSize({box_max.x - box_min.x, box_max.y - box_min.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f * view.u, 4.f * view.u});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, bare ? IM_COL32(0, 0, 0, 0) : IM_COL32(12, 11, 10, 235));
        ImGui::PushStyleColor(ImGuiCol_Border, bare ? IM_COL32(0, 0, 0, 0) : IM_COL32(96, 82, 54, 255));
        if (ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar)) {
            ImGui::SetNextItemWidth(box_max.x - box_min.x);
            ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::inventorySearch / ImGui::GetStyle().FontScaleMain);
            ImGui::InputTextWithHint("##query", hint, buffer, size);
            ImGui::PopFont();
        }
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(3);
    }

    // What is double-clicked in the bags while the vault is open goes into it, as the right-click menu's Deposit does it: a material to
    // its own place first, the rest of it to stacks with room and then to free places
    void MoveToVault(const uint32_t item_id)
    {
        ItemTools::DepositItem(item_id);
    }

    // ---- sorting: the places of a set of bags or panes are put in order, one move at a time ----

    struct SortPlace {
        GW::Constants::Bag bag;
        uint32_t slot;
    };

    struct SortJob {
        bool active = false;
        bool vault = false;
        bool compact_materials = false;
        struct Deposit {
            size_t source;
            uint32_t slot, model, remaining, total;
        } deposit{};
        std::vector<SortPlace> places;
        std::unordered_map<uint32_t, std::string> keys; // item id -> what it is ordered by
        size_t cursor = 0;
        size_t offset = 0; // places before this stay empty: what is sorted settles at the bottom
        bool prepared = false;
        ULONGLONG next = 0;
        uint32_t waiting_item = 0;
        SortPlace waiting_place{};
        ULONGLONG waiting_since = 0;
        ULONGLONG started = 0;
        int moves = 0;
    };

    std::mutex sort_mutex;
    SortJob sort_job;

    // Weapons first, then shields and the like, armour, upgrades, things to use, materials, the rest; by name within each
    int SortRank(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        switch (item->type) {
            case ItemType::Axe:
            case ItemType::Bow:
            case ItemType::Hammer:
            case ItemType::Wand:
            case ItemType::Staff:
            case ItemType::Sword:
            case ItemType::Daggers:
            case ItemType::Scythe:
            case ItemType::Spear:
                return 1;
            case ItemType::Offhand:
            case ItemType::Shield:
                return 2;
            case ItemType::Headpiece:
            case ItemType::Chestpiece:
            case ItemType::Gloves:
            case ItemType::Leggings:
            case ItemType::Boots:
                return 3;
            case ItemType::Rune_Mod:
                return 4;
            case ItemType::Usable:
                return 5;
            case ItemType::Scroll:
                return 6;
            case ItemType::Kit:
                return 7;
            case ItemType::Dye:
                return 8;
            case ItemType::Present:
                return 9;
            case ItemType::Minipet:
                return 10;
            case ItemType::Materials_Zcoins:
                return 11;
            case ItemType::Trophy:
                return 12;
            case ItemType::Key:
                return 13;
            case ItemType::Quest_Item:
                return 14;
            default:
                return 15;
        }
    }

    // "250 Bones" is "bones": a stack is named with its size, which must not decide where it goes
    std::string StackFreeName(const std::string& name)
    {
        auto at = name.find_first_not_of("0123456789, ");
        return Lower(at == std::string::npos ? name : name.substr(at));
    }

    bool SortActive()
    {
        std::scoped_lock lock(sort_mutex);
        return sort_job.active;
    }

    // Starts putting the given places in order, or stops the sort that is going
    void ToggleSort(std::vector<SortPlace> places, bool vault = false)
    {
        std::scoped_lock lock(sort_mutex);
        if (sort_job.active) {
            sort_job.active = false;
            return;
        }
        SortJob job;
        job.vault = job.compact_materials = vault;
        job.places = std::move(places);
        job.started = GetTickCount64();
        job.active = true;
        sort_job = std::move(job);
    }

    // A merge can destroy the source ID, and a split can create a new one. Wait for both
    // quantities before choosing another stack or counting the places left to sort.
    bool CompactVault(SortJob& job, const std::vector<const GW::Item*>& current, ULONGLONG now)
    {
        using namespace GW::Constants;
        const auto pane = GW::Items::GetBag(Bag::Material_Storage);
        const bool available = pane && pane->items.valid();
        auto& pending = job.deposit;
        if (pending.total) {
            const auto from = current[pending.source];
            const auto to = available && pending.slot < pane->items.size() ? pane->items[pending.slot] : nullptr;
            const bool reduced = pending.remaining ? from && from->model_id == pending.model && from->quantity == pending.remaining : !from;
            if (reduced && to && to->model_id == pending.model && to->quantity == pending.total) {
                pending = {};
                job.next = now + 120;
            }
            else if (now - job.waiting_since > 2500) {
                job.active = false;
                Toast("Sorting stopped. Couldn't confirm the material deposit.");
            }
            return true;
        }
        if (!available)
            return false;
        const auto limit = GW::Items::GetMaterialStorageStackSize();
        // Empty smaller stacks first when several compete for the last space.
        for (size_t i = 0; i < current.size(); ++i) {
            const auto item = current[i];
            if (!item || !item->quantity || (pending.total && item->quantity >= current[pending.source]->quantity) || !item->GetIsMaterial())
                continue;
            const auto material = GW::Items::GetMaterialSlot(item);
            const auto slot = static_cast<uint32_t>(material);
            if (material == MaterialSlot::Count || slot >= pane->items.size())
                continue;
            const auto stored = pane->items[slot];
            const uint32_t count = stored ? stored->quantity : 0;
            if (count >= limit || (stored && stored->model_id != item->model_id))
                continue;
            const auto amount = std::min<uint32_t>(item->quantity, limit - count);
            pending = {i, slot, item->model_id, item->quantity - amount, count + amount};
        }
        if (!pending.total)
            return false;
        const auto item = current[pending.source];
        job.waiting_since = now;
        if (!GW::Items::MoveItem(item, Bag::Material_Storage, pending.slot, item->quantity - pending.remaining)) {
            job.active = false;
            Toast("Sorting stopped. Couldn't deposit materials.");
        }
        return true;
    }

    // One step a tick, on the game's thread: find the item that belongs at the first place that is not right, move it there, and wait until
    // the game shows it there before the next move
    void StepSort()
    {
        std::scoped_lock lock(sort_mutex);
        if (!sort_job.active || GetTickCount64() < sort_job.next) {
            return;
        }
        auto& job = sort_job;
        const auto now = GetTickCount64();
        if (job.vault && !GW::Items::CanAccessXunlaiChest()) {
            job.active = false;
            Toast("Sorting stopped. The vault is out of reach.");
            return;
        }
        if (job.waiting_item) {
            const auto moved = GW::Items::GetItemById(job.waiting_item);
            if (!moved || !moved->bag || moved->bag->bag_id() != job.waiting_place.bag || moved->slot != job.waiting_place.slot) {
                if (now - job.waiting_since > 2500) {
                    job.active = false;
                    Toast("Sorting stopped: the game did not move an item.");
                }
                return;
            }
            job.waiting_item = 0;
            job.next = now + 120;
            job.moves++;
            return;
        }
        // what is where now
        std::vector<const GW::Item*> current(job.places.size(), nullptr);
        for (size_t i = 0; i < job.places.size(); i++) {
            const auto bag = GW::Items::GetBag(job.places[i].bag);
            if (bag && bag->items.valid() && job.places[i].slot < bag->items.size()) {
                current[i] = bag->items[job.places[i].slot];
            }
        }
        if (job.compact_materials) {
            if (CompactVault(job, current, now))
                return;
            job.compact_materials = false;
            job.started = now;
        }
        if (!job.prepared) {
            // the names have to be known first, or the order would change as they arrive; then every kind of item has one name, the
            // least of those its stacks are given, and the stacks of a kind go together, the fullest first
            std::unordered_map<uint32_t, std::string> kind_names;
            size_t count = 0;
            for (const auto item : current) {
                if (!item) {
                    continue;
                }
                count++;
                const auto& name = Decoded(item->complete_name_enc);
                if (name.empty() && item->complete_name_enc && now - job.started < 4000) {
                    job.next = now + 100;
                    return;
                }
                const auto plain = StackFreeName(name);
                auto& known = kind_names[item->model_id];
                if (known.empty() || plain < known) {
                    known = plain;
                }
            }
            for (const auto item : current) {
                if (!item) {
                    continue;
                }
                char tail[40];
                snprintf(tail, sizeof(tail), "|%08u|%06u", item->model_id, 999999u - std::min<uint32_t>(item->quantity, 999999u));
                char rank[8];
                snprintf(rank, sizeof(rank), "%02d", SortRank(item));
                job.keys[item->item_id] = std::string(rank) + kind_names[item->model_id] + tail;
            }
            job.offset = job.places.size() - count;
            job.cursor = job.offset;
            job.prepared = true;
            job.next = now;
            return;
        }
        for (const auto item : current) {
            if (item && !job.keys.contains(item->item_id)) {
                job.keys[item->item_id] = "99"; // arrived while sorting: left to the end
            }
        }
        while (job.cursor < job.places.size()) {
            // the item that comes first among the places from the cursor on
            size_t best = SIZE_MAX;
            for (size_t i = 0; i < current.size(); i++) {
                if (i >= job.offset && i < job.cursor) {
                    continue; // already in its place
                }
                if (current[i] && (best == SIZE_MAX || job.keys[current[i]->item_id] < job.keys[current[best]->item_id])) {
                    best = i;
                }
            }
            if (best == SIZE_MAX) {
                job.active = false;
                Toast("Sorted.");
                return;
            }
            const auto here = current[job.cursor];
            // a stack put on another of the same kind would run together with it, so those are left as they lie, side by side
            const auto kind_of = [&](const GW::Item* item) { return job.keys[item->item_id].substr(0, job.keys[item->item_id].rfind('|')); };
            if (here && kind_of(here) == kind_of(current[best])) {
                job.cursor++;
                continue;
            }
            const auto mover = current[best];
            job.waiting_item = mover->item_id;
            job.waiting_place = job.places[job.cursor];
            job.waiting_since = now;
            GW::Items::MoveItem(mover, job.places[job.cursor].bag, job.places[job.cursor].slot, 0);
            return;
        }
        job.active = false;
        Toast("Sorted.");
    }

    // The first free place in the bags, for what is double-clicked out of the vault
    void MoveToBags(const uint32_t item_id)
    {
        ItemTools::WithdrawItem(item_id);
    }

    // Closing the Vault Box: its window is a frame of its own, and hiding it is what the game's own close button comes to. (Messages
    // sent to that button, and a real click on it, did nothing; the "close all windows" key closes the inventory too.)
    void CloseVault()
    {
        GW::GameThread::Enqueue([] {
            const auto window = FindByHash(BANK_HASH);
            if (!window) {
                return;
            }
            Log::Log("bank window: hiding the vault box (frame %u)", window->frame_id);
            GW::UI::SetFrameVisible(window, false);
            Later(500, [] {
                GW::GameThread::Enqueue([] {
                    if (FindByHash(BANK_HASH)) {
                        Log::Log("bank window: the vault box is still shown after hiding it");
                    }
                });
            });
        });
    }

    // What the game's frames of the Vault Box are sent when they are clicked, written to the log (a few lines only): the way to learn what
    // its own close button is sent
    GW::HookEntry vault_click_entry;
    int vault_click_lines = 0;

    void OnVaultClick(GW::HookStatus*, const GW::UI::Frame* frame, const GW::UI::UIMessage message, void* wparam, void* lparam)
    {
        if (!frame || vault_click_lines > 60) {
            return;
        }
        const auto window = FindByHash(BANK_HASH);
        if (!window || frame == window || !Within(frame, window)) {
            return;
        }
        const auto top_left = frame->position.GetTopLeftOnScreen(frame);
        const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
        const auto parent = frame->relation.GetParent();
        vault_click_lines++;
        if (wparam && !IsBadReadPtr(wparam, 32)) {
            const auto words = static_cast<const uint32_t*>(wparam);
            Log::Log("bank window: click: frame %u (hash %u child %u template %u, parent %u) rect %.0f,%.0f-%.0f,%.0f got 0x%X [%08X %08X %08X %08X %08X %08X %08X %08X] lparam %p", frame->frame_id, frame->relation.frame_hash_id, frame->child_offset_id, frame->template_type,
                     parent ? parent->frame_id : 0u, top_left.x, top_left.y, bottom_right.x, bottom_right.y, static_cast<uint32_t>(message), words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7], lparam);
        }
        else {
            Log::Log("bank window: click: frame %u (hash %u child %u template %u) got 0x%X wparam %p lparam %p", frame->frame_id, frame->relation.frame_hash_id, frame->child_offset_id, frame->template_type, static_cast<uint32_t>(message), wparam, lparam);
        }
    }

    // Whether a pane of the vault is yours. The game's figure for it is a count, material storage among it (6 for five
    // panes), not a flag for each. A pane with something in it is yours whatever the count says.
    bool PaneOwned(const GW::Inventory* inventory, const int pane, const GW::Bag* bag)
    {
        if (!bag || !bag->items.valid() || bag->items.size() == 0) {
            return false;
        }
        for (const auto item : bag->items) {
            if (item) {
                return true;
            }
        }
        const auto count = static_cast<int>(inventory->storage_panes_unlocked);
        return pane == 0 || count == 0 || pane < count - 1;
    }

    // What the game holds about the panes, written when it changes: to check the reading of its count
    void LogPanes(GW::Inventory* inventory)
    {
        std::string line = std::format("bank window: the game counts {} panes;", static_cast<unsigned>(inventory->storage_panes_unlocked));
        for (int pane = 0; pane < 14; pane++) {
            const auto bag = StorageByPane(inventory, pane);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            size_t held = 0;
            for (const auto item : bag->items) {
                held += item != nullptr;
            }
            line += std::format(" {}:{}/{}", pane + 1, held, bag->items.size());
        }
        static std::string told;
        if (told != line) {
            told = line;
            Log::Log("%s", line.c_str());
        }
    }

    void DrawBank()
    {
        bank_open.store(false);
        if (!options.bank_window || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            return;
        }
        // the game's Vault Box is found by its frame, which is made again each time it opens: look now and then, and keep what was found while it stands
        static GW::UI::Frame* bank_frame = nullptr;
        static uint32_t bank_scans = 0;
        if (!(Shown(bank_frame) && bank_frame->relation.frame_hash_id == BANK_HASH) || bank_scans++ % 90 == 0) {
            bank_frame = FindByHash(BANK_HASH);
        }
        static bool logged = false;
        if (!bank_frame) {
            logged = false;
            return;
        }
        const auto inventory = GW::Items::GetInventory();
        if (!inventory) {
            return;
        }
        if (!logged) {
            logged = true;
            Log::Log("bank window: the vault box is shown (storage open %d)", GW::Items::GetIsStorageOpen() ? 1 : 0);
            // every frame of its title bar, hidden or not, to tell the close button from the rest
            const auto window_top = bank_frame->position.GetTopLeftOnScreen(bank_frame);
            for (uint32_t id = 1; id < InventoryFrameLimit; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed() || frame == bank_frame || !Within(frame, bank_frame)) {
                    continue;
                }
                const auto top_left = frame->position.GetTopLeftOnScreen(frame);
                const auto bottom_right = frame->position.GetBottomRightOnScreen(frame);
                if (!(top_left.x == top_left.x) || top_left.y > window_top.y + 45.f || bottom_right.x - top_left.x > 300.f) {
                    continue;
                }
                const auto parent = frame->relation.GetParent();
                Log::Log("bank window: title frame %u parent %u hash %u child %u template %u type %u shown %d rect %.0f,%.0f-%.0f,%.0f", id, parent ? parent->frame_id : 0u, frame->relation.frame_hash_id, frame->child_offset_id, frame->template_type, frame->type,
                         frame->IsVisible() ? 1 : 0, top_left.x, top_left.y, bottom_right.x, bottom_right.y);
            }
        }
        bank_open.store(true);

        const auto display = ImGui::GetIO().DisplaySize;
        View view;
        ImVec2 game_min{};
        ImVec2 game_max{};
        {
            const auto top_left = bank_frame->position.GetTopLeftOnScreen(bank_frame);
            const auto bottom_right = bank_frame->position.GetBottomRightOnScreen(bank_frame);
            game_min = {top_left.x, top_left.y};
            game_max = {bottom_right.x, bottom_right.y};
        }
        // sized as the inventory window is: from the game's own window, which is 279 units wide whatever the scale of its interface
        const WindowLooks::Use use(options.vault_look);
        const float game_scale = std::max(0.5f, (game_max.x - game_min.x) / 279.f);
        options.ui_scale = game_scale;
        view.u = game_scale * std::clamp(options.vault_size, 1.f, 1.5f); // never smaller: it has to hide the game's window
        const auto u = view.u;
        // the size can be changed, a little: never smaller than the game's window under it and a tenth more, and not past the screen
        const float min_width = 24.f + (game_max.x - game_min.x) / u * 1.1f;
        const float min_height = 22.f + (game_max.y - game_min.y) / u * 1.1f;
        const float max_width = std::max(min_width, std::min(1200.f, display.x / u - 40.f));
        const float max_height = std::max(min_height, display.y / u - 40.f);
        const float WIDTH = std::clamp(options.bank_width, min_width, max_width);
        const float HEIGHT = std::clamp(options.bank_height, min_height, max_height);
        // the art has a ragged edge, so it starts a little outside the game's window to hide all of it
        view.origin = {std::clamp(game_min.x - 24.f * u, 0.f, std::max(0.f, display.x - WIDTH * u)), std::clamp(game_min.y - 22.f * u, 0.f, std::max(0.f, display.y - HEIGHT * u))};
        const auto min = view.origin;
        const auto max = view.At(WIDTH, HEIGHT);
        bank_rect[0].store(static_cast<int>(min.x));
        bank_rect[1].store(static_cast<int>(min.y));
        bank_rect[2].store(static_cast<int>(max.x));
        bank_rect[3].store(static_cast<int>(max.y));

        const auto mouse = ImGui::GetMousePos();
        const bool in_window = mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
        // the strip where the game's title bar is stays the game's, so that its window can still be dragged (ours follows it)
        const float band_height = 35.f * game_scale;
        const bool in_band = game_max.x > game_min.x && options.drag_band && mouse.x >= game_min.x && mouse.x < game_max.x && mouse.y >= game_min.y && mouse.y < game_min.y + band_height;
        if (in_window && !in_band) {
            ImGui::SetNextFrameWantCaptureMouse(true);
        }
        const auto draw_list = ImGui::GetBackgroundDrawList();
        // the painted slate, with edges of a fixed size so that its soft edge is where the window ends however big the window is
        {
            static IDirect3DTexture9** paint = nullptr;
            if (!paint) {
                paint = Textures::FromAsset("gw2/completion/backdrop.png");
            }
            const auto ring = std::round(14.f * u);
            const auto dim = static_cast<int>(1.f + 19.f * (1.f - std::clamp(options.vault_look.shade, 0.f, 1.f)));
            draw_list->AddRectFilled({min.x + ring, min.y + ring}, {max.x - ring, max.y - ring}, IM_COL32(dim, dim + 3, dim + 7, 255));
            if (paint && *paint) {
                const auto bleed = std::round(8.f * u);
                NineSlice(draw_list, *paint, {min.x - bleed, min.y - bleed}, {max.x + bleed, max.y + bleed}, 0.09f, 0.12f, std::round(44.f * u), WindowLooks::Tint(250));
            }
        }
        const auto font = Fonts::Quest();
        const auto bold = Fonts::QuestBold();

        // header, as the inventory window's: an emblem, the title over the game's title bar, and a way to close
        {
            HeaderIcon(draw_list, view, "header_vault.png", 30.f, 36.f, 68.f, 63.5f, 78.f);
        }
        Shadow(draw_list, bold, TextSizes::vaultTitle * u, view.At(66.f, 25.f), CREAM, "Vault");
        {
            const auto close_min = view.At(WIDTH - 58.f, 28.f);
            const auto close_max = view.At(WIDTH - 34.f, 52.f);
            const bool close_hover = Over(close_min, close_max);
            draw_list->AddRectFilled(close_min, close_max, close_hover ? IM_COL32(52, 48, 42, 250) : IM_COL32(14, 13, 12, 250));
            draw_list->AddRect(close_min, close_max, IM_COL32(170, 164, 152, 255), 0.f, 0, 1.5f);
            draw_list->AddRect({close_min.x + 2.f, close_min.y + 2.f}, {close_max.x - 2.f, close_max.y - 2.f}, IM_COL32(0, 0, 0, 160));
            const auto pad = 7.f * u;
            draw_list->AddLine({close_min.x + pad, close_min.y + pad}, {close_max.x - pad, close_max.y - pad}, IM_COL32(240, 236, 226, 255), 2.f);
            draw_list->AddLine({close_max.x - pad, close_min.y + pad}, {close_min.x + pad, close_max.y - pad}, IM_COL32(240, 236, 226, 255), 2.f);
            if (close_hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active) {
                CloseVault();
            }
        }
        // the strip the game drags by, marked with a fine line under it and a grip of small dots
        if (options.drag_band) {
            const ImVec2 band_min{game_min.x, game_min.y};
            const ImVec2 band_max{game_max.x, game_min.y + band_height};
            draw_list->AddRectFilled({band_min.x, std::round(band_max.y - 1.f)}, {band_max.x, std::round(band_max.y)}, in_band ? IM_COL32(236, 208, 140, 90) : IM_COL32(236, 232, 222, 28));
            const ImU32 dot = in_band ? IM_COL32(236, 208, 140, 190) : IM_COL32(236, 232, 222, 70);
            if (in_band) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            }
            for (int row = 0; row < 2; row++) {
                for (int column = 0; column < 12; column++) {
                    const ImVec2 at{std::round((band_min.x + band_max.x) / 2.f + (static_cast<float>(column) - 6.f) * 6.f * u), std::round(game_min.y + (10.f + static_cast<float>(row) * 7.f) * u)};
                    draw_list->AddRectFilled(at, {at.x + 2.f, at.y + 2.f}, dot);
                }
            }
        }

        // gold: what is in the vault and what is carried, and the game's own way of moving it
        {
            char gold_text[96];
            snprintf(gold_text, sizeof(gold_text), "In the vault: %u gold     Carried: %u gold", GW::Items::GetGoldAmountInStorage(), GW::Items::GetGoldAmountOnCharacter());
            Shadow(draw_list, font, TextSizes::vaultLabel * u, view.At(22.f, 74.f), MUTED, gold_text);
            if (Button(draw_list, view, WIDTH - 238.f, 70.f, 96.f, 24.f, "Deposit gold")) {
                GW::GameThread::Enqueue([] { GW::Items::DepositGold(0); });
            }
            if (Button(draw_list, view, WIDTH - 136.f, 70.f, 98.f, 24.f, "Withdraw gold")) {
                GW::GameThread::Enqueue([] { GW::Items::WithdrawGold(0); });
            }
        }

        // the search: a real text box, so that typing, pasting and deleting are the game's and ImGui's usual
        static char query[64] = "";
        {
            const auto box_min = view.At(22.f, 102.f);
            const auto box_max = view.At(WIDTH - 118.f, 126.f);
            ImGui::SetNextWindowPos(box_min);
            ImGui::SetNextWindowSize({box_max.x - box_min.x, box_max.y - box_min.y});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f * u, 4.f * u});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(12, 11, 10, 235));
            ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(96, 82, 54, 255));
            if (ImGui::Begin("##bank_search", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar)) {
                ImGui::SetNextItemWidth(box_max.x - box_min.x);
                ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::inventorySearch / ImGui::GetStyle().FontScaleMain);
                ImGui::InputTextWithHint("##query", "Search the vault: trophy, gold sword, q9, iron...", query, sizeof(query));
                ImGui::PopFont();
            }
            ImGui::End();
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(3);
        }

        if (Button(draw_list, view, WIDTH - 108.f, 102.f, 70.f, 24.f, SortActive() ? "Stop" : "Sort")) {
            std::vector<SortPlace> places;
            for (int pane = 0; pane < 14; pane++) {
                const auto bag = StorageByPane(inventory, pane);
                if (!PaneOwned(inventory, pane, bag)) {
                    continue;
                }
                for (uint32_t slot = 0; slot < bag->items.size(); slot++) {
                    places.push_back({bag->bag_id(), slot});
                }
            }
            ToggleSort(std::move(places), true);
        }

        // what is to be shown: every pane as it is, or only what matches
        const auto wanted = ItemSearch::Parse(query);
        const bool searching = !wanted.empty();
        std::vector<VaultItem> matches;
        const auto material_bag = inventory->material_storage;
        if (searching) {
            for (int pane = 0; pane < 14; pane++) {
                const auto bag = StorageByPane(inventory, pane);
                if (!bag || !bag->items.valid()) {
                    continue;
                }
                for (uint32_t slot = 0; slot < bag->items.size(); slot++) {
                    if (const auto item = bag->items[slot]; item && ItemMatches(item, wanted)) {
                        matches.push_back({item, pane, static_cast<int>(slot)});
                    }
                }
            }
            if (material_bag && material_bag->items.valid()) {
                for (uint32_t slot = 0; slot < material_bag->items.size(); slot++) {
                    if (const auto item = material_bag->items[slot]; item && ItemMatches(item, wanted)) {
                        matches.push_back({item, -1, static_cast<int>(slot)});
                    }
                }
            }
        }

        // the scrolling part
        constexpr float TOP = 140.f;
        constexpr float STRIDE = 48.f;
        constexpr float CELL = 46.f;
        const int cols = std::max(5, static_cast<int>((WIDTH - 22.f - 52.f) / STRIDE));
        const float view_height = HEIGHT - TOP - 16.f;
        static float scroll = 0.f;
        static float content_height = 0.f;
        const ImVec2 clip_min = view.At(10.f, TOP);
        const ImVec2 clip_max = view.At(WIDTH - 10.f, HEIGHT - 16.f);
        const bool over_content = mouse.x >= clip_min.x && mouse.x < clip_max.x && mouse.y >= clip_min.y && mouse.y < clip_max.y;
        if (over_content && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
            scroll -= ImGui::GetIO().MouseWheel * 3.f * STRIDE;
        }
        // the scrollbar, as Guild Wars 2's: an arrow button at each end of a dark track, and a pale thumb to drag
        constexpr float BAR_WIDTH = 14.f;
        const float bar_x = WIDTH - 40.f;
        const float track_top = TOP + BAR_WIDTH;
        const float track_bottom = HEIGHT - 16.f - BAR_WIDTH;
        const float max_scroll = std::max(0.f, content_height - view_height);
        const float track_length = track_bottom - track_top;
        const float thumb_length = content_height > view_height ? std::max(26.f, track_length * view_height / content_height) : track_length;
        static bool dragging_thumb = false;
        static float grab = 0.f;
        {
            const auto up_min = view.At(bar_x, TOP);
            const auto up_max = view.At(bar_x + BAR_WIDTH, TOP + BAR_WIDTH);
            const auto down_min = view.At(bar_x, track_bottom);
            const auto down_max = view.At(bar_x + BAR_WIDTH, track_bottom + BAR_WIDTH);
            const float thumb_top = max_scroll > 0.f ? track_top + (track_length - thumb_length) * (scroll / max_scroll) : track_top;
            const auto thumb_min = view.At(bar_x, thumb_top);
            const auto thumb_max = view.At(bar_x + BAR_WIDTH, thumb_top + thumb_length);
            const auto track_min = view.At(bar_x, track_top);
            const auto track_max = view.At(bar_x + BAR_WIDTH, track_bottom);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active) {
                if (Over(up_min, up_max)) {
                    scroll -= STRIDE;
                }
                else if (Over(down_min, down_max)) {
                    scroll += STRIDE;
                }
                else if (Over(thumb_min, thumb_max)) {
                    dragging_thumb = true;
                    grab = mouse.y - thumb_min.y;
                }
                else if (Over(track_min, track_max)) {
                    scroll += (mouse.y < thumb_min.y ? -1.f : 1.f) * view_height;
                }
            }
            if (dragging_thumb) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    dragging_thumb = false;
                }
                else if (track_length > thumb_length) {
                    const float wanted_top = (mouse.y - grab - track_min.y) / u;
                    scroll = max_scroll * std::clamp(wanted_top / (track_length - thumb_length), 0.f, 1.f);
                }
            }
        }
        scroll = std::clamp(scroll, 0.f, max_scroll);
        draw_list->PushClipRect(clip_min, clip_max, true);
        // anything drawn outside the clip must not take the mouse
        const auto row_at = [&](const float y) { return y - scroll; };
        float y = TOP + 4.f;
        const auto cell = [&](const float x, const float row_y, const GW::Item* item, const Spot& spot, const bool is_material) {
            const auto at = row_at(row_y);
            if (at + CELL < TOP - 2.f || at > HEIGHT) {
                return SlotResult{};
            }
            const bool visible_cell = at >= TOP - 2.f && at + CELL <= HEIGHT - 14.f;
            auto result = Slot(draw_list, view, x, at, CELL, item, false, nullptr, visible_cell ? spot : Spot{});
            (void)is_material;
            return result;
        };
        if (searching) {
            char found[64];
            snprintf(found, sizeof(found), "%zu found", matches.size());
            Shadow(draw_list, bold, TextSizes::vaultLabel * u, view.At(22.f, row_at(y)), CREAM, found);
            y += 22.f;
            for (size_t i = 0; i < matches.size(); i++) {
                const auto& entry = matches[i];
                const auto result = cell(22.f + static_cast<float>(i % cols) * STRIDE, y + static_cast<float>(i / cols) * STRIDE, entry.item, Spot{Spot::StorageSlot, entry.pane, entry.slot}, entry.pane < 0);
                if (result.double_clicked) {
                    drag = {};
                    MoveToBags(entry.item->item_id);
                }
            }
            y += static_cast<float>((matches.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols)) * STRIDE + 10.f;
        }
        else {
            // every pane as one grid of places, as if the vault were a single bag; a pane that is not bought has none
            LogPanes(inventory);
            int position = 0;
            for (int pane = 0; pane < 14; pane++) {
                const auto bag = StorageByPane(inventory, pane);
                if (!PaneOwned(inventory, pane, bag)) {
                    continue;
                }
                for (int slot = 0; slot < static_cast<int>(bag->items.size()); slot++, position++) {
                    const auto item = bag->items[static_cast<size_t>(slot)];
                    const auto result = cell(22.f + static_cast<float>(position % cols) * STRIDE, y + static_cast<float>(position / cols) * STRIDE, item, Spot{Spot::StorageSlot, pane, slot}, false);
                    if (item && result.double_clicked) {
                        drag = {};
                        MoveToBags(item->item_id);
                    }
                }
            }
            y += static_cast<float>((position + cols - 1) / cols) * STRIDE + 14.f;
            // the materials, as the stacks they are: they can be dragged out, and materials dropped here are stored
            if (material_bag && material_bag->items.valid()) {
                std::vector<std::pair<const GW::Item*, int>> stacks;
                for (uint32_t slot = 0; slot < material_bag->items.size(); slot++) {
                    if (const auto item = material_bag->items[slot]) {
                        stacks.emplace_back(item, static_cast<int>(slot));
                    }
                }
                Shadow(draw_list, bold, TextSizes::vaultLabel * u, view.At(22.f, row_at(y)), CREAM, "Materials");
                y += 22.f;
                for (size_t i = 0; i < stacks.size(); i++) {
                    const auto result = cell(22.f + static_cast<float>(i % cols) * STRIDE, y + static_cast<float>(i / cols) * STRIDE, stacks[i].first, Spot{Spot::StorageSlot, -1, stacks[i].second}, true);
                    if (result.double_clicked) {
                        drag = {};
                        MoveToBags(stacks[i].first->item_id);
                    }
                }
                y += static_cast<float>((stacks.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols)) * STRIDE + 4.f;
                Button(draw_list, view, 22.f, row_at(y), static_cast<float>(cols) * STRIDE - 4.f, 28.f, "Drop materials here to store them", false, Spot{Spot::StorageSlot, -1, -1});
                y += 40.f;
            }
        }
        content_height = y - TOP;
        draw_list->PopClipRect();
        // the bar itself
        {
            const float thumb_top_now = max_scroll > 0.f ? track_top + (track_length - thumb_length) * (scroll / std::max(1.f, content_height - view_height)) : track_top;
            const auto track_min = view.At(bar_x, track_top);
            const auto track_max = view.At(bar_x + BAR_WIDTH, track_bottom);
            draw_list->AddRectFilled(view.At(bar_x, TOP), view.At(bar_x + BAR_WIDTH, track_bottom + BAR_WIDTH), IM_COL32(13, 12, 10, 255));
            draw_list->AddRect(view.At(bar_x, TOP), view.At(bar_x + BAR_WIDTH, track_bottom + BAR_WIDTH), IM_COL32(74, 64, 46, 255));
            if (content_height > view_height) {
                const auto thumb_min = view.At(bar_x + 2.f, thumb_top_now);
                const auto thumb_max = view.At(bar_x + BAR_WIDTH - 2.f, thumb_top_now + thumb_length);
                const bool thumb_hover = dragging_thumb || Over(thumb_min, thumb_max);
                draw_list->AddRectFilled(thumb_min, thumb_max, thumb_hover ? IM_COL32(150, 136, 108, 255) : IM_COL32(112, 100, 78, 255));
                draw_list->AddRect(thumb_min, thumb_max, IM_COL32(190, 174, 140, 255));
            }
            (void)track_min;
            (void)track_max;
            // the arrows
            const auto arrow = [&](const float y, const bool up) {
                const auto box_min = view.At(bar_x, y);
                const auto box_max = view.At(bar_x + BAR_WIDTH, y + BAR_WIDTH);
                draw_list->AddRectFilled(box_min, box_max, Over(box_min, box_max) ? IM_COL32(64, 54, 38, 255) : IM_COL32(32, 28, 22, 255));
                draw_list->AddRect(box_min, box_max, IM_COL32(96, 82, 54, 255));
                const float cx = (box_min.x + box_max.x) / 2.f;
                const float cy = (box_min.y + box_max.y) / 2.f;
                const float r = 3.f * u;
                if (up) {
                    draw_list->AddTriangleFilled({cx, cy - r}, {cx - r, cy + r * 0.7f}, {cx + r, cy + r * 0.7f}, CREAM);
                }
                else {
                    draw_list->AddTriangleFilled({cx - r, cy - r * 0.7f}, {cx + r, cy - r * 0.7f}, {cx, cy + r}, CREAM);
                }
            };
            arrow(TOP, true);
            arrow(track_bottom, false);
        }
        // a grip in the lower right corner to change the size by
        {
            static bool resizing = false;
            const auto grip_min = view.At(WIDTH - 26.f, HEIGHT - 26.f);
            const auto grip_max = view.At(WIDTH - 8.f, HEIGHT - 8.f);
            const bool over_grip = Over(grip_min, grip_max);
            if (over_grip || resizing) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            }
            if (over_grip && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active) {
                resizing = true;
            }
            if (resizing) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    resizing = false;
                }
                else {
                    options.bank_width = std::clamp((mouse.x - view.origin.x) / u + 12.f, min_width, max_width);
                    options.bank_height = std::clamp((mouse.y - view.origin.y) / u + 12.f, min_height, max_height);
                }
            }
            const ImU32 line = (over_grip || resizing) ? IM_COL32(236, 208, 140, 220) : IM_COL32(236, 232, 222, 90);
            for (int stripe = 0; stripe < 3; stripe++) {
                const float offset = static_cast<float>(stripe) * 5.f * u;
                draw_list->AddLine({grip_max.x - 3.f * u, grip_min.y + 6.f * u + offset}, {grip_min.x + 6.f * u + offset, grip_max.y - 3.f * u}, line, 1.5f);
            }
        }
        // a notice, along the bottom of the window
        if (GetTickCount64() < toast_until) {
            const auto size = TextSizes::inventoryDialog * u * Fonts::HudScale();
            const auto text_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, toast.c_str()).x;
            const auto pad = 10.f * u;
            const ImVec2 box_min{std::round((min.x + max.x) / 2.f - text_width / 2.f - pad), std::round(max.y - 46.f * u)};
            const ImVec2 box_max{std::round((min.x + max.x) / 2.f + text_width / 2.f + pad), std::round(max.y - 46.f * u + size + 2.f * pad * 0.6f)};
            ImGui::GetForegroundDrawList()->AddRectFilled(box_min, box_max, IM_COL32(52, 20, 14, 245));
            ImGui::GetForegroundDrawList()->AddRect(box_min, box_max, IM_COL32(220, 130, 70, 255));
            ImGui::GetForegroundDrawList()->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.6f}, IM_COL32(255, 214, 180, 255), toast.c_str());
        }
    }

    // ---- the Bags window (B): one window of all the bags, in the manner of Guild Wars 2's Inventory ----

    // The game's Bags window's frame hash (it is made again each time the window opens, and gone when it closes)
    constexpr uint32_t BAGS_HASH = 291586130u;

    std::string Grouped(const uint32_t number)
    {
        auto digits = std::to_string(number);
        for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), ",");
        }
        return digits;
    }

    // A tooltip of a few words, painted like the rest
    void Hint(const std::string& title, const std::vector<std::string>& lines = {}, const ImU32 colour = TIP_WHITE, IDirect3DTexture9* icon = nullptr)
    {
        GwTooltip::Panel panel;
        panel.name = title;
        panel.name_color = colour;
        panel.icon = icon;
        for (const auto& line : lines) {
            panel.lines.push_back({{{line, TIP_GREY}}, panel.lines.empty() ? 4.f : 0.f});
        }
        GwTooltip::Show({panel});
    }

    // The corner brackets round Guild Wars 2's shared places
    void Brackets(ImDrawList* draw_list, const View& view, const float x, const float y, const float size)
    {
        const auto min = view.At(x - 2.f, y - 2.f);
        const auto max = view.At(x + size + 2.f, y + size + 2.f);
        const auto length = std::round(8.f * view.u);
        const auto thick = std::max(2.f, std::round(2.f * view.u));
        constexpr ImU32 pale = IM_COL32(186, 176, 170, 225);
        for (const bool right : {false, true}) {
            for (const bool low : {false, true}) {
                const ImVec2 corner{right ? max.x : min.x, low ? max.y : min.y};
                const float dx = right ? -1.f : 1.f;
                const float dy = low ? -1.f : 1.f;
                draw_list->AddRectFilled({std::min(corner.x, corner.x + dx * length), std::min(corner.y, corner.y + dy * thick)}, {std::max(corner.x, corner.x + dx * length), std::max(corner.y, corner.y + dy * thick)}, pale);
                draw_list->AddRectFilled({std::min(corner.x, corner.x + dx * thick), std::min(corner.y, corner.y + dy * length)}, {std::max(corner.x, corner.x + dx * thick), std::max(corner.y, corner.y + dy * length)}, pale);
            }
        }
    }

    // A painted stroke that only fills part of its texture
    void Stroke(ImDrawList* draw_list, const char* art, const ImVec2& min, const ImVec2& max, const float u0, const float v0, const float u1, const float v1, const ImU32 tint = IM_COL32_WHITE)
    {
        if (const auto picture = Art(art)) {
            draw_list->AddImage(picture, min, max, {u0, v0}, {u1, v1}, tint);
        }
    }

    // The kits and keys in the bags, one place for each kind
    struct Tool {
        const GW::Item* item = nullptr;
        unsigned count = 0;
    };

    std::vector<Tool> ToolsIn(GW::Inventory* inventory)
    {
        constexpr uint32_t LOCKPICK = 22751;
        std::map<std::pair<int, uint32_t>, Tool> found; // in the order they are shown: identification, salvage, lockpicks, keys
        for (int index = 0; index < 5; index++) {
            const auto bag = BagByIndex(inventory, index);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (const auto item : bag->items) {
                if (!item) {
                    continue;
                }
                int kind = -1;
                if (ItemTools::IsIdentificationKit(item)) {
                    kind = 0;
                }
                else if (ItemTools::IsSalvageKit(item)) {
                    kind = 1;
                }
                else if (item->model_id == LOCKPICK) {
                    kind = 2;
                }
                else if (item->type == GW::Constants::ItemType::Key) {
                    kind = 3;
                }
                if (kind < 0) {
                    continue;
                }
                auto& tool = found[{kind, item->model_id}];
                if (!tool.item) {
                    tool.item = item;
                }
                tool.count += std::max<unsigned>(1, item->quantity);
            }
        }
        std::vector<Tool> tools;
        for (const auto& [kind, tool] : found) {
            tools.push_back(tool);
        }
        return tools;
    }

    void DrawBags()
    {
        bags_shown.store(false);
        if (!options.bags_window || !bags_open.load() || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            return;
        }
        const auto inventory = GW::Items::GetInventory();
        if (!inventory) {
            return;
        }
        bags_shown.store(true);
        // all measures are in the units of Guild Wars 2's Inventory window at its normal size: 48 wide places 53 apart, a rail 40
        // wide with tiles of 36, a search 24 high, a bar of 44 along the bottom. Dragging the corner sets how many places across
        // and how tall the window is; what does not fit is scrolled to.
        static bool resizing = false;
        static ImVec2 corner_grab{}; // where on the corner it was taken hold of
        constexpr float STRIDE = 53.f;
        constexpr float CELL = 48.f;
        constexpr float GRID_X = 53.f;
        constexpr float KITS_Y = 102.f;
        constexpr float GRID_Y = 160.f;
        constexpr float BAR = 44.f;
        constexpr int KIT_PLACES = 6;
        constexpr float SHORTEST = 53.f + 5.f * 40.f + 6.f + BAR; // the rail of bags always shows

        const auto display = ImGui::GetIO().DisplaySize;
        const WindowLooks::Use use(options.bags_look);
        View view;
        view.u = std::clamp(options.ui_scale, 0.6f, 3.f) * std::clamp(options.bags_size, 0.7f, 1.5f);
        const auto u = view.u;
        const auto mouse = ImGui::GetMousePos();
        if (resizing) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                resizing = false;
            }
            else {
                const auto across = ((mouse.x - corner_grab.x - options.bags_x * display.x) / u - GRID_X - 9.f) / STRIDE;
                options.bags_columns = std::clamp(static_cast<int>(std::lround(across)), 10, 18);
                ImGui::SetNextFrameWantCaptureMouse(true);
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            }
        }
        const int cols = std::clamp(options.bags_columns, 10, 18);
        const float WIDTH = GRID_X + static_cast<float>(cols) * STRIDE + 9.f;

        // which bags there are, and what is in them
        struct BagRef {
            int index;
            GW::Bag* bag;
        };
        std::vector<BagRef> all;
        for (int index = 0; index < 5; index++) {
            if (const auto bag = BagByIndex(inventory, index); bag && bag->items.valid() && bag->items.size() > 0) {
                all.push_back({index, bag});
            }
        }
        static bool pack_folded = false;
        // the bags are one grid, as if a single bag; the equipment pack is a category of its own below it, under a bar with its name
        std::vector<BagRef> main_group;
        std::vector<BagRef> pack_group;
        for (const auto& entry : all) {
            (entry.index == 4 ? pack_group : main_group).push_back(entry);
        }
        size_t places = 0;
        size_t used = 0;
        size_t main_places = 0;
        size_t pack_places = 0;
        for (const auto* group : {&main_group, &pack_group}) {
            for (const auto& entry : *group) {
                places += entry.bag->items.size();
                (group == &main_group ? main_places : pack_places) += entry.bag->items.size();
                for (const auto item : entry.bag->items) {
                    used += item != nullptr;
                }
            }
        }
        // while something is searched for, only what matches is shown, drawn together: no empty places, nothing dimmed
        static char query[64] = "";
        const std::string needle = Lower(query);
        const auto wanted = ItemSearch::Parse(query);
        const bool searching = !wanted.empty();
        struct Place {
            int bag;
            uint32_t slot;
            const GW::Item* item;
        };
        const auto shown_in = [&](const std::vector<BagRef>& group) {
            std::vector<Place> shown;
            for (const auto& entry : group) {
                for (uint32_t slot = 0; slot < entry.bag->items.size(); slot++) {
                    const auto item = entry.bag->items[slot];
                    if (!searching || (item && ItemMatches(item, wanted))) {
                        shown.push_back({entry.index, slot, item});
                    }
                }
            }
            return shown;
        };
        const auto main_shown = shown_in(main_group);
        const auto pack_shown = shown_in(pack_group);
        auto tools = ToolsIn(inventory);
        if (searching) {
            std::erase_if(tools, [&](const Tool& tool) { return !ItemMatches(tool.item, wanted); });
        }
        const auto rows_of = [cols](const size_t count) { return static_cast<int>((count + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols)); };
        constexpr float CATEGORY = 26.f; // the bar with the pack's name
        const bool kits_shown = !searching || !tools.empty();
        const float grid_y = kits_shown ? GRID_Y : KITS_Y;
        const int main_rows = searching ? rows_of(main_shown.size()) : main_group.empty() ? 0 : std::max(4, rows_of(main_places));
        const bool pack_there = searching ? !pack_shown.empty() : !pack_group.empty();
        const bool pack_open = searching || !pack_folded;
        const int pack_rows = !pack_there || !pack_open ? 0 : rows_of(pack_shown.size());
        const float main_bottom = grid_y + static_cast<float>(main_rows) * STRIDE;
        const float pack_bar_y = main_rows == 0 ? grid_y : main_bottom + 6.f;
        const float pack_grid_y = pack_bar_y + CATEGORY + 6.f;
        const float content_bottom = pack_there ? pack_grid_y + static_cast<float>(pack_rows) * STRIDE : main_bottom;

        // the height that would just hold everything, searched or not, so that typing does not change the window
        const int all_rows = main_group.empty() ? 0 : std::max(4, rows_of(main_places));
        float fitted = GRID_Y + static_cast<float>(all_rows) * STRIDE;
        if (!pack_group.empty()) {
            fitted += (all_rows == 0 ? 0.f : 6.f) + CATEGORY + 6.f + static_cast<float>(pack_folded ? 0 : rows_of(pack_places)) * STRIDE;
        }
        fitted += 4.f + BAR;
        const float tallest = std::max(SHORTEST, display.y / u - 4.f);
        if (resizing) {
            const float dragged = (mouse.y - corner_grab.y - options.bags_y * display.y) / u;
            // close to what just fits, it goes back to fitting
            options.bags_height = std::abs(dragged - fitted) < 14.f ? 0.f : std::clamp(dragged, SHORTEST, tallest);
        }
        const float HEIGHT = std::clamp(options.bags_height > 0.f ? options.bags_height : fitted, SHORTEST, tallest);

        // where it is: dragged by its header, and kept on the screen
        static bool moving = false;
        static ImVec2 grab{};
        ImVec2 origin{options.bags_x * display.x, options.bags_y * display.y};
        origin.x = std::clamp(origin.x, 0.f, std::max(0.f, display.x - WIDTH * u));
        origin.y = std::clamp(origin.y, 0.f, std::max(0.f, display.y - HEIGHT * u));
        if (moving) {
            ImGui::SetNextFrameWantCaptureMouse(true);
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                moving = false;
            }
            else {
                origin = {std::clamp(mouse.x - grab.x, 0.f, std::max(0.f, display.x - WIDTH * u)), std::clamp(mouse.y - grab.y, 0.f, std::max(0.f, display.y - HEIGHT * u))};
                options.bags_x = origin.x / display.x;
                options.bags_y = origin.y / display.y;
            }
        }
        view.origin = origin;
        const auto min = origin;
        const auto max = view.At(WIDTH, HEIGHT);
        const auto reach = std::round(12.f * u); // the badge and the soft edge stand out of the window a little
        bags_rect[0].store(static_cast<int>(min.x - reach));
        bags_rect[1].store(static_cast<int>(min.y - reach));
        bags_rect[2].store(static_cast<int>(max.x + reach));
        bags_rect[3].store(static_cast<int>(max.y + reach));
        if (mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y) {
            ImGui::SetNextFrameWantCaptureMouse(true);
        }

        const auto draw_list = ImGui::GetBackgroundDrawList();
        const auto font = Fonts::Quest();

        // the body: Guild Wars 2's inventory paint, red-brown above and thinning out to see-through below, with the black
        // rail down its left
        if (const auto body = Art("window.png")) {
            draw_list->AddImage(body, view.At(37.f, 30.f), view.At(WIDTH + 4.f, HEIGHT + 4.f), {0.f, 0.f}, {1.f, 1.f}, WindowLooks::Tint());
        }
        else {
            draw_list->AddRectFilled(view.At(40.f, 40.f), max, IM_COL32(40, 30, 26, 220));
        }
        draw_list->AddRectFilled(view.At(0.f, 40.f), view.At(40.f, HEIGHT - 2.f), IM_COL32(6, 5, 5, 250));
        // the title bar, painted, with its end piece that holds the close box
        Stroke(draw_list, "title_bar.png", view.At(28.f, -2.f), view.At(WIDTH, 44.f), 0.f, 0.f, 886.f / 1024.f, 54.f / 64.f);
        Stroke(draw_list, "title_end.png", view.At(WIDTH - 86.f, -2.f), view.At(WIDTH + 2.f, 44.f), 13.f / 128.f, 2.f / 64.f, 112.f / 128.f, 55.f / 64.f);

        // the badge with the bag, standing over the corner
        HeaderIcon(draw_list, view, "header_bags.png", 18.f, 11.f, 64.f, 63.f, 124.f);
        Shadow(draw_list, font, TextSizes::inventoryTitle * u, view.At(68.f, 6.f), IM_COL32(253, 236, 190, 255), "Bags");
        Shadow(draw_list, font, TextSizes::inventoryKey * u, {view.At(68.f, 0.f).x + TextWidth(font, TextSizes::inventoryTitle * u, "Bags") + 14.f * u, view.At(0.f, 14.f).y}, IM_COL32(235, 228, 210, 255), "[B]");
        {
            char count_text[32];
            snprintf(count_text, sizeof(count_text), "%zu/%zu", used, places);
            Shadow(draw_list, font, TextSizes::bagLabel * u, view.At(53.f, 49.f), IM_COL32(240, 236, 226, 255), count_text);
        }
        // the close box
        {
            const auto close_min = view.At(WIDTH - 31.f, 11.f);
            const auto close_max = view.At(WIDTH - 12.f, 30.f);
            const bool close_hover = Over(close_min, close_max);
            if (const auto picture = Art(close_hover ? "close_hover.png" : "close.png")) {
                draw_list->AddImage(picture, view.At(WIDTH - 36.f, 6.f), view.At(WIDTH - 8.f, 34.f));
            }
            if (close_hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active) {
                // the same as the game's key: the game's window goes, and ours with it
                GW::GameThread::Enqueue([] { GW::UI::Keypress(GW::UI::ControlAction_ToggleAllBags); });
            }
            // the bar takes the window with it
            const auto header_max = view.At(WIDTH, 44.f);
            const bool over_header = mouse.x >= min.x && mouse.x < header_max.x && mouse.y >= min.y && mouse.y < header_max.y;
            if (over_header && !close_hover && !moving && !drag.active) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    moving = true;
                    grab = {mouse.x - origin.x, mouse.y - origin.y};
                }
            }
        }

        // the search: a dark box the width of the window, with a stroke of ink under its left end
        draw_list->AddRectFilled(view.At(46.f, 71.f), view.At(WIDTH - 6.f, 95.f), IM_COL32(8, 5, 4, 130));
        draw_list->AddRect(view.At(46.f, 71.f), view.At(WIDTH - 6.f, 95.f), IM_COL32(8, 6, 5, 235));
        if (const auto stroke = Art("brush_blob.png")) {
            draw_list->AddImage(stroke, view.At(40.f, 92.f), view.At(300.f, 101.f));
        }
        SearchBox("##bags_search", view, 48.f, 72.f, WIDTH - 48.f - 10.f, 22.f, query, sizeof(query), "Search...", true);
        // two small buttons at the right, as in Guild Wars 2: a box with an arrow (send the materials to the vault) and four squares (sort)
        {
            constexpr float cy = 57.f;
            const auto button = [&](const float cx, const char* art, const std::string& tip, const std::function<void()>& action, const std::string& also_tip = {}, const std::function<void()>& also = {}) {
                const auto centre = view.At(cx, cy);
                const float half = 13.f * u;
                const bool hover = Over({centre.x - half, centre.y - half}, {centre.x + half, centre.y + half});
                if (const auto picture = Art(art)) {
                    const float grow = hover ? 1.f : 0.f;
                    draw_list->AddImage(picture, {centre.x - half - grow, centre.y - half - grow}, {centre.x + half + grow, centre.y + half + grow}, {0.f, 0.f}, {1.f, 1.f}, hover ? IM_COL32(255, 255, 255, 255) : IM_COL32(236, 232, 222, 235));
                }
                if (hover && !drag.active) {
                    Hint(tip, also ? std::vector<std::string>{also_tip} : std::vector<std::string>{});
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        action();
                    }
                    else if (also && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        also();
                    }
                }
            };
            // identify everything: shown as the kit that would be used, faint when you carry none
            {
                const GW::Item* kit = nullptr;
                for (int index = 0; index < 5 && !kit; index++) {
                    if (const auto bag = BagByIndex(inventory, index); bag && bag->items.valid()) {
                        for (const auto item : bag->items) {
                            if (item && ItemTools::IsIdentificationKit(item)) {
                                kit = item;
                                break;
                            }
                        }
                    }
                }
                const auto centre = view.At(WIDTH - 84.f, cy);
                const float half = 13.f * u;
                const bool hover = Over({centre.x - half, centre.y - half}, {centre.x + half, centre.y + half});
                if (const auto icon = kit ? ItemIcon(kit) : nullptr; icon && *icon) {
                    draw_list->AddImage(*icon, {centre.x - half, centre.y - half}, {centre.x + half, centre.y + half}, {0.f, 0.f}, {1.f, 1.f}, hover ? IM_COL32(255, 255, 255, 255) : IM_COL32(228, 224, 214, 235));
                }
                else {
                    const auto size = 15.f * u;
                    const auto extent = Fonts::Main()->CalcTextSizeA(size, FLT_MAX, 0.f, ICON_FA_SEARCH);
                    draw_list->AddText(Fonts::Main(), size, {std::round(centre.x - extent.x / 2.f), std::round(centre.y - extent.y / 2.f)}, IM_COL32(236, 232, 222, hover ? 190 : 110), ICON_FA_SEARCH);
                }
                if (hover && !drag.active) {
                    Hint(kit ? "Identify all" : "Identify all (no identification kit in your bags)");
                    if (kit && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        ItemTools::IdentifyAll(kit->item_id);
                    }
                }
            }
            button(
                WIDTH - 54.f, "btn_deposit.png", "Send every material to the vault",
                [] {
                    if (!ItemTools::DepositMaterials()) {
                        Toast("The vault is not in reach: open it at the chest.");
                    }
                },
                "Right-click: send every trophy",
                [] {
                    if (!ItemTools::DepositTrophies()) {
                        Toast("The vault is not in reach: open it at the chest.");
                    }
                });
            button(WIDTH - 24.f, "btn_sort.png", SortActive() ? "Stop sorting" : "Sort the bags", [&] {
                std::vector<SortPlace> sort_places;
                for (int index = 0; index < 4; index++) {
                    if (const auto bag = BagByIndex(inventory, index); bag && bag->items.valid()) {
                        for (uint32_t slot = 0; slot < bag->items.size(); slot++) {
                            sort_places.push_back({bag->bag_id(), slot});
                        }
                    }
                }
                ToggleSort(std::move(sort_places));
            });
        }

        // Equipped containers on the rail can be managed without filtering the grid.
        int hovered_bag = -1;
        for (int index = 0; index < 5; index++) {
            constexpr const char* names[] = {"Backpack", "Belt pouch", "Bag 1", "Bag 2", "Equipment pack"};
            const auto item = index ? ItemOfBag(BagByIndex(inventory, index)) : nullptr;
            const auto result = Slot(draw_list, view, 2.f, 53.f + static_cast<float>(index) * 40.f, 36.f, item, item && HoldingRuneFits(index),
                                     names[index], Spot{Spot::BagEquipment, index, 0}, "Right-click to manage bags.",
                                     index ? "ghost_bag.png" : "bag_20.png");
            if (result.hovered && !drag.active && BagByIndex(inventory, index)) {
                hovered_bag = index;
            }
        }

        // the places, as Guild Wars 2's are: the picture on black with a thin rim; an empty place is a faint square
        {
            bags_style = true;
            const auto agent_for_equip = inventory_agent.load() ? inventory_agent.load() : GW::Agents::GetControlledCharacterId();

            // what does not fit between the search and the bottom bar is scrolled to
            constexpr float TOP = KITS_Y - 3.f;
            const float bottom = HEIGHT - BAR - 1.f;
            const float max_scroll = std::max(0.f, content_bottom + 2.f - bottom);
            static float scroll = 0.f;
            static bool dragging_thumb = false;
            static float thumb_grab = 0.f;
            static std::string scrolled_for;
            if (scrolled_for != needle) {
                scrolled_for = needle;
                scroll = 0.f;
            }
            const auto content_min = view.At(40.f, TOP);
            const auto content_max = view.At(WIDTH, bottom);
            if (Over(content_min, content_max)) {
                scroll -= ImGui::GetIO().MouseWheel * STRIDE;
            }
            if (max_scroll > 0.f) {
                const float track = bottom - TOP - 4.f;
                const float thumb = std::max(26.f, track * (bottom - TOP) / (bottom - TOP + max_scroll));
                const auto thumb_top = [&] { return TOP + 2.f + (track - thumb) * std::clamp(scroll / max_scroll, 0.f, 1.f); };
                const float left = WIDTH - 11.f;
                const bool hover = Over(view.At(left - 2.f, TOP), view.At(WIDTH, bottom));
                if (hover && !drag.active && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    dragging_thumb = true;
                    const float at = (mouse.y - view.At(0.f, 0.f).y) / u;
                    thumb_grab = at >= thumb_top() && at < thumb_top() + thumb ? at - thumb_top() : thumb / 2.f;
                }
                if (dragging_thumb) {
                    ImGui::SetNextFrameWantCaptureMouse(true);
                    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        dragging_thumb = false;
                    }
                    else if (track > thumb) {
                        const float at = (mouse.y - view.At(0.f, 0.f).y) / u - thumb_grab;
                        scroll = max_scroll * (at - TOP - 2.f) / (track - thumb);
                    }
                }
                scroll = std::clamp(scroll, 0.f, max_scroll);
                draw_list->AddRectFilled(view.At(left, TOP + 2.f), view.At(left + 6.f, bottom - 2.f), IM_COL32(8, 6, 5, 190));
                draw_list->AddRectFilled(view.At(left, thumb_top()), view.At(left + 6.f, thumb_top() + thumb), hover || dragging_thumb ? IM_COL32(226, 212, 186, 240) : IM_COL32(176, 164, 146, 225));
            }
            else {
                scroll = 0.f;
                dragging_thumb = false;
            }

            draw_list->PushClipRect(content_min, content_max, true);
            over_top = content_min.y;
            over_bottom = content_max.y;
            const auto in_view = [&](const float y, const float height) { return y + height > TOP && y < bottom; };

            // the row of framed places, where Guild Wars 2 keeps its shared ones: the kits and keys you carry
            if (kits_shown && in_view(KITS_Y - scroll, CELL)) {
                const int count = searching ? std::min(KIT_PLACES, static_cast<int>(tools.size())) : KIT_PLACES;
                for (int place = 0; place < count; place++) {
                    const float gx = GRID_X + static_cast<float>(place) * STRIDE;
                    const auto tool = static_cast<size_t>(place) < tools.size() ? tools[static_cast<size_t>(place)] : Tool{};
                    const auto result = Slot(draw_list, view, gx, KITS_Y - scroll, CELL, tool.item, false, nullptr, Spot{}, nullptr, nullptr, static_cast<int>(tool.count));
                    Brackets(draw_list, view, gx, KITS_Y - scroll, CELL);
                    if (tool.item && result.double_clicked) {
                        UseOrEquip(tool.item->item_id, agent_for_equip);
                    }
                }
            }
            const auto draw_group = [&](const std::vector<Place>& shown, const float top) {
                for (size_t position = 0; position < shown.size(); position++) {
                    const auto& [bag_index, slot, item] = shown[position];
                    const float gx = GRID_X + static_cast<float>(position % static_cast<size_t>(cols)) * STRIDE;
                    const float gy = top + static_cast<float>(position / static_cast<size_t>(cols)) * STRIDE - scroll;
                    if (!in_view(gy, CELL)) {
                        continue;
                    }
                    const auto result = Slot(draw_list, view, gx, gy, CELL, item, false, nullptr, Spot{Spot::BagSlot, bag_index, static_cast<int>(slot)});
                    if (item && bag_index == hovered_bag) {
                        MarkBagContents(draw_list, view, gx, gy, CELL);
                    }
                    if (item && result.double_clicked) {
                        drag = {};
                        if (bank_open.load() && item->type != GW::Constants::ItemType::Bag) {
                            MoveToVault(item->item_id);
                        }
                        else if (item->type == GW::Constants::ItemType::Dye && !window_open.load()) {
                            Toast("Open the inventory window (I) first, then double-click it.");
                        }
                        else {
                            UseOrEquip(item->item_id, agent_for_equip, !window_open.load());
                        }
                    }
                }
            };
            draw_group(main_shown, grid_y);
            if (pack_there) {
                // the category bar: the bag's name at the left, a triangle at the right that folds the category
                const float right_edge = GRID_X + static_cast<float>(cols) * STRIDE - (STRIDE - CELL);
                const float bar_y = pack_bar_y - scroll;
                const auto bar_min = view.At(GRID_X, bar_y);
                const auto bar_max = view.At(right_edge, bar_y + CATEGORY);
                const bool bar_hover = Over(bar_min, bar_max);
                draw_list->AddRectFilled(bar_min, bar_max, bar_hover ? IM_COL32(26, 21, 19, 235) : IM_COL32(10, 8, 7, 200));
                draw_list->AddRect(bar_min, bar_max, IM_COL32(70, 60, 52, 220));
                const auto pack_item = ItemOfBag(pack_group.front().bag);
                std::string title = "Equipment pack";
                if (pack_item) {
                    if (const auto& named = Decoded(pack_item->complete_name_enc); !named.empty()) {
                        title = named;
                    }
                }
                Shadow(draw_list, font, TextSizes::bagLabel * u, view.At(GRID_X + 10.f, bar_y + 5.f), IM_COL32(240, 236, 226, 255), title.c_str());
                const auto triangle_centre = view.At(right_edge - 20.f, bar_y + CATEGORY / 2.f);
                const float r = 5.f * u;
                if (!pack_open) {
                    draw_list->AddTriangleFilled({triangle_centre.x - r * 0.7f, triangle_centre.y - r}, {triangle_centre.x - r * 0.7f, triangle_centre.y + r}, {triangle_centre.x + r, triangle_centre.y}, IM_COL32(246, 242, 232, 255));
                }
                else {
                    draw_list->AddTriangleFilled({triangle_centre.x - r, triangle_centre.y - r * 0.6f}, {triangle_centre.x + r, triangle_centre.y - r * 0.6f}, {triangle_centre.x, triangle_centre.y + r * 0.8f}, IM_COL32(246, 242, 232, 255));
                }
                if (bar_hover && !searching && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active) {
                    pack_folded = !pack_folded;
                }
                if (pack_open) {
                    draw_group(pack_shown, pack_grid_y);
                }
            }

            over_top = -FLT_MAX;
            over_bottom = FLT_MAX;
            draw_list->PopClipRect();
            bags_style = false;
        }

        // the bar along the bottom, painted, with what you have of each kind at its right
        {
            // a dark band of the window's own paint, from near its top, with a black edge above it
            draw_list->AddRectFilled(view.At(38.f, HEIGHT - BAR), view.At(WIDTH, HEIGHT - 2.f), IM_COL32(32, 21, 16, 245));
            Stroke(draw_list, "window.png", view.At(38.f, HEIGHT - BAR), view.At(WIDTH, HEIGHT - 2.f), 0.02f, 40.f / 926.f, 0.98f, 80.f / 926.f);
            draw_list->AddRectFilled(view.At(38.f, HEIGHT - BAR - 1.f), view.At(WIDTH, HEIGHT - BAR + 1.f), IM_COL32(10, 7, 6, 235));
            float right = WIDTH - 22.f;
            const float text_y = HEIGHT - 31.f;
            const auto put_amount = [&](const uint32_t value, const ImU32 colour, IDirect3DTexture9* picture, const float picture_size) {
                const float half = picture_size / 2.f;
                if (picture) {
                    draw_list->AddImage(picture, view.At(right - picture_size, HEIGHT - 24.f - half), view.At(right, HEIGHT - 24.f + half));
                }
                right -= picture_size + 3.f;
                const auto text = Grouped(value);
                const float width = TextWidth(font, TextSizes::bagFooter * u, text.c_str()) / u;
                right -= width;
                Shadow(draw_list, font, TextSizes::bagFooter * u, view.At(right, text_y), colour, text.c_str());
                right -= 7.f;
            };
            const auto divider = [&] {
                draw_list->AddRectFilled(view.At(right - 1.f, HEIGHT - 32.f), view.At(right, HEIGHT - 16.f), IM_COL32(150, 136, 126, 200));
                right -= 9.f;
            };
            // money as the game shows it: platinum (a thousand gold) and gold, each with its coin
            const auto put_money = [&](const uint32_t gold) {
                put_amount(gold % 1000, IM_COL32(232, 180, 70, 255), Art("coin_gold.png"), 15.f);
                put_amount(gold / 1000, IM_COL32(215, 224, 240, 255), Art("coin_platinum.png"), 15.f);
            };
            const auto hint_between = [&](const float from, const float to, const std::string& title, const std::vector<std::string>& lines) {
                if (Over(view.At(from, HEIGHT - 36.f), view.At(to, HEIGHT - 12.f)) && !drag.active) {
                    Hint(title, lines);
                }
            };
            float end = right;
            put_money(GW::Items::GetGoldAmountOnCharacter());
            hint_between(right, end, "Money you carry", {});
            divider();
            end = right;
            if (const auto chest = Textures::FromAsset("gw2/map/chest.png"); chest && *chest) {
                draw_list->AddImage(*chest, view.At(right - 16.f, HEIGHT - 32.f), view.At(right, HEIGHT - 16.f));
                right -= 19.f;
            }
            put_money(GW::Items::GetGoldAmountInStorage());
            hint_between(right, end, "Money in the vault", {});
            if (const auto world = GW::GetWorldContext()) {
                divider();
                const struct {
                    const char* name;
                    const char* art;
                    uint32_t has;
                    uint32_t most;
                    ImU32 colour;
                } factions[] = {
                    {"Balthazar faction", "faction_balthazar.png", world->current_balth, world->max_balth, IM_COL32(250, 160, 70, 255)},
                    {"Imperial faction", "faction_imperial.png", world->current_imperial, world->max_imperial, IM_COL32(238, 112, 96, 255)},
                    {"Luxon faction", "faction_luxon.png", world->current_luxon, world->max_luxon, IM_COL32(110, 225, 130, 255)},
                    {"Kurzick faction", "faction_kurzick.png", world->current_kurzick, world->max_kurzick, IM_COL32(236, 208, 110, 255)},
                };
                for (const auto& faction : factions) {
                    end = right;
                    put_amount(faction.has, faction.colour, Art(faction.art), 17.f);
                    hint_between(right, end, faction.name, {Grouped(faction.has) + " of " + Grouped(faction.most)});
                }
            }
            if (ItemTools::ShowJunkSummary()) {
                unsigned stacks = 0;
                uint32_t worth = 0;
                for (const auto& entry : all) {
                    for (const auto item : entry.bag->items) {
                        if (ItemTools::IsJunk(item)) {
                            ++stacks;
                            worth += static_cast<uint32_t>(item->value) * std::max<uint32_t>(1, item->quantity);
                        }
                    }
                }
                if (stacks) {
                    const auto label = std::format("Junk ({})   {}", stacks, Grouped(worth));
                    const float width = TextWidth(font, TextSizes::bagFooter * u, label.c_str()) / u;
                    const bool footer = right >= 53.f + width + 44.f;
                    const float x = footer ? 53.f : 135.f;
                    const float y = footer ? text_y : 49.f;
                    const bool hover = !drag.active && Over(view.At(x - 3.f, y - 4.f), view.At(x + width + 40.f, y + 19.f));
                    Shadow(draw_list, Fonts::Main(), 13.f * u, view.At(x, y), hover ? CREAM : IM_COL32(181, 174, 161, 255), ICON_FA_TRASH);
                    Shadow(draw_list, font, TextSizes::bagFooter * u, view.At(x + 19.f, y), hover ? GOLD : CREAM, label.c_str());
                    if (const auto coin = Art("coin_gold.png")) {
                        draw_list->AddImage(coin, view.At(x + width + 22.f, y), view.At(x + width + 37.f, y + 15.f));
                    }
                    if (hover) {
                        Hint("Marked as Junk", {"Merchant value: " + Grouped(worth) + " gold", needle == "junk" ? "Click to show all items" : "Click to review marked stacks", "Right-click to clear all marks"});
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            strcpy_s(query, needle == "junk" ? "" : "junk");
                        }
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                            ItemTools::ClearJunk();
                            if (needle == "junk") {
                                query[0] = 0;
                            }
                        }
                    }
                }
            }
        }

        // the corner: drag it to set how wide and how tall the window is
        {
            if (const auto picture = Art("resize.png")) {
                draw_list->AddImage(picture, view.At(WIDTH - 60.f, HEIGHT - 61.f), view.At(WIDTH + 3.f, HEIGHT + 2.f));
            }
            if (Over(view.At(WIDTH - 16.f, HEIGHT - 16.f), view.At(WIDTH + 4.f, HEIGHT + 4.f)) && !drag.active) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    resizing = true;
                    corner_grab = {mouse.x - max.x, mouse.y - max.y};
                    // the top left corner stays where it is while the other is pulled
                    options.bags_x = origin.x / display.x;
                    options.bags_y = origin.y / display.y;
                }
            }
        }

        KitPrompt(font, u, min, max, 140.f);
        DestroyPrompt(font, u, min, max, 190.f);
        // a notice, above the bottom bar
        if (GetTickCount64() < toast_until) {
            const auto size = TextSizes::inventoryDialog * u * Fonts::HudScale();
            const auto text_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, toast.c_str()).x;
            const auto pad = 10.f * u;
            const ImVec2 box_min{std::round((min.x + max.x) / 2.f - text_width / 2.f - pad), std::round(max.y - 96.f * u)};
            const ImVec2 box_max{std::round((min.x + max.x) / 2.f + text_width / 2.f + pad), std::round(max.y - 96.f * u + size + 2.f * pad * 0.6f)};
            ImGui::GetForegroundDrawList()->AddRectFilled(box_min, box_max, IM_COL32(52, 20, 14, 245));
            ImGui::GetForegroundDrawList()->AddRect(box_min, box_max, IM_COL32(220, 130, 70, 255));
            ImGui::GetForegroundDrawList()->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.6f}, IM_COL32(255, 214, 180, 255), toast.c_str());
        }
    }

    // Whether a slot or a button of the game's inventory window is under the cursor: something small inside it. Those are
    // what raise tooltips.
    bool OverGameControl(const GW::UI::Frame* window, const float game_u)
    {
        static std::vector<uint32_t> controls;
        static const GW::UI::Frame* of = nullptr;
        static uint32_t frames = 0;
        if (of != window || frames++ % 30 == 0) {
            of = window;
            controls.clear();
            for (uint32_t id = 1; id < InventoryFrameLimit; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!frame || frame == window || !Shown(frame)) {
                    continue;
                }
                const auto min = frame->position.GetTopLeftOnScreen(frame);
                const auto max = frame->position.GetBottomRightOnScreen(frame);
                const float wide = (max.x - min.x) / game_u;
                const float tall = (max.y - min.y) / game_u;
                if (wide < 10.f || tall < 10.f || wide > 90.f || tall > 90.f) {
                    continue;
                }
                auto parent = frame->relation.GetParent();
                for (int level = 0; parent && level < 12 && parent != window; level++) {
                    parent = parent->relation.GetParent();
                }
                if (parent == window) {
                    controls.push_back(id);
                }
            }
            static bool told = false;
            if (!told) {
                told = true;
                Log::Log("inventory window: %zu slots and buttons of the game's window kept from the mouse", controls.size());
            }
        }
        const auto mouse = ImGui::GetMousePos();
        return std::ranges::any_of(controls, [&mouse](const uint32_t id) {
            const auto frame = GW::UI::GetFrameById(id);
            if (!frame || !Shown(frame)) {
                return false;
            }
            const auto min = frame->position.GetTopLeftOnScreen(frame);
            const auto max = frame->position.GetBottomRightOnScreen(frame);
            return mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
        });
    }

} // namespace

void InventoryWindow::ActivateWeaponSet(const int set)
{
    if (set < 0 || set >= 4) return;
    GW::GameThread::Enqueue([set] {
        GW::UI::Keypress(static_cast<GW::UI::ControlAction>(static_cast<uint32_t>(GW::UI::ControlAction_ActivateWeaponSet1) + static_cast<uint32_t>(set)));
    });
}

InventoryWindow::SetPictures InventoryWindow::WeaponPictures(const GW::WeaponSet& set)
{
    const auto picture = [](const GW::Item* item) {
        const auto texture = item ? ItemIcon(item) : nullptr;
        return texture ? *texture : nullptr;
    };
    return {picture(set.weapon), set.weapon && IsTwoHanded(set.weapon) ? nullptr : picture(set.offhand)};
}

void InventoryWindow::WeaponSetTip(const GW::WeaponSet& set, int index, bool active)
{
    GwTooltip::Panel panel;
    panel.name = std::format("Weapon Set {}{}", index + 1, active ? " (Equipped)" : "");
    panel.name_color = IM_COL32(255, 209, 113, 255);
    const auto add = [&](const GW::Item* item, bool unused) {
        if (!item) return;
        const auto& name = Decoded(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
        const auto text = name.empty() ? std::string(ItemTools::TypeName(item->type)) : name;
        panel.lines.push_back({{{unused ? text + " (inactive)" : text, unused ? IM_COL32(160, 160, 160, 255) : ItemTools::RarityColor(item)}}});
    };
    add(set.weapon, false);
    add(set.offhand, set.weapon && IsTwoHanded(set.weapon));
    if (!set.weapon && !set.offhand)
        panel.lines.push_back({{{"Empty", IM_COL32(190, 186, 175, 255)}}});
    GwTooltip::Show({panel});
}

void InventoryWindow::WithGameKeys(const std::function<void()>& act)
{
    pressing = true;
    act();
    pressing = false;
}

void InventoryWindow::ShowGameHeroWindow()
{
    GW::GameThread::Enqueue([] {
        PressKey(GW::UI::ControlAction_ToggleInventoryWindow);
        PressKey(GW::UI::ControlAction_OpenHero);
    });
}

IDirect3DTexture9* InventoryWindow::ShopIcon(const GW::Item* item)
{
    const auto texture = ItemIcon(item);
    return texture ? *texture : nullptr;
}

const std::string& InventoryWindow::ShopText(const wchar_t* encoded)
{
    return Decoded(encoded);
}

void InventoryWindow::ShopTooltip(const GW::Item* item, const char* note)
{
    ItemTooltip(item, note, false, true);
}

void InventoryWindow::Init()
{
    VendorWindow::Init();
    WorldSnapshot::Init();
    Settings::Register("Inventory Window", &options);
    CompanionWindow::RegisterPage("Inventory Window", ICON_FA_BOX_OPEN, "Your inventory, in the manner of Guild Wars 2's Hero window", [this] { DrawPage(); }, 17.f);
    for (const auto message : {GW::UI::UIMessage::kMouseClick, GW::UI::UIMessage::kMouseCoordsClick, GW::UI::UIMessage::kMouseUp}) {
        GW::UI::RegisterFrameUIMessageCallback(&vault_click_entry, message, OnVaultClick, 0x8000);
    }
    GW::UI::RegisterKeydownCallback(&key_entry, OnGameKey);
}

namespace {
    using HeroId = GW::Constants::HeroID;

    struct TravelParty {
        GW::Constants::MapID map{};
        size_t cap = 0;
        size_t occupied = 0;
        std::wstring character;
        std::vector<std::wstring> players;
        std::vector<HeroId> heroes;
        bool leader = false;

        bool operator==(const TravelParty&) const = default;
    };

    // Game thread. A fresh roster must settle before it can replace the one from the preceding map.
    void RestoreTravelHeroes()
    {
        struct {
            TravelParty observed, previous;
            std::vector<HeroId> missing;
            size_t original_cap = 0;
            ULONGLONG changed = 0;
            ULONGLONG reply_deadline = 0;
            std::optional<HeroId> requested;
            bool restoring = false;
        } static state;

        const auto instance = GW::Map::GetInstanceType();
        using GW::Constants::InstanceType;
        if (!options.restore_travel_heroes) {
            state = {};
            return;
        }
        if (instance == InstanceType::Loading || !GW::Map::GetIsMapLoaded()) {
            state.observed = {};
            state.requested.reset();
            return;
        }

        const auto area = GW::Map::GetCurrentMapInfo();
        if (area && (area->GetIsPvP() || area->GetIsGuildHall())) {
            state = {};
            return;
        }
        const auto party = GW::PartyMgr::GetPartyInfo();
        const auto player_number = GW::PlayerMgr::GetPlayerNumber();
        const auto character = GW::PlayerMgr::GetPlayerName();
        if (!area || !area->max_party_size || !party || !player_number || !character || !*character ||
            !party->players.valid() || !party->players.size() || !party->players.begin() ||
            !party->henchmen.valid() || !party->heroes.valid() || (party->heroes.size() && !party->heroes.begin()) ||
            !GW::PartyMgr::GetIsPartyLoaded() || party->GetPartySize() > area->max_party_size) {
            state.observed = {};
            return;
        }

        TravelParty current;
        current.map = GW::Map::GetMapID();
        current.cap = area->max_party_size;
        current.occupied = party->GetPartySize();
        current.character = character;
        current.leader = GW::PartyMgr::GetIsLeader();
        bool includes_self = false;
        for (const auto& member : party->players) {
            includes_self |= member.login_number == player_number;
            const auto name = GW::PlayerMgr::GetPlayerName(member.login_number);
            if (!name || !*name) {
                state.observed = {};
                return;
            }
            current.players.emplace_back(name);
        }
        if (!includes_self) {
            state.observed = {};
            return;
        }
        std::ranges::sort(current.players);
        for (const auto& hero : party->heroes) {
            if (hero.owner_player_id == player_number && hero.hero_id != HeroId{}) {
                current.heroes.push_back(hero.hero_id);
            }
        }

        const auto now = GetTickCount64();
        if (current != state.observed) {
            state.observed = current;
            state.changed = now;
            return;
        }
        if (now - state.changed < 850) {
            return;
        }

        const auto has_hero = [&](HeroId id) { return std::ranges::find(current.heroes, id) != current.heroes.end(); };
        const auto& previous = state.previous;
        if (current.character != previous.character || current.players != previous.players || !current.leader) {
            state.missing.clear();
            state.original_cap = 0;
            state.restoring = false;
            state.requested.reset();
        }
        else if (current.map != previous.map) {
            state.requested.reset();
            if (current.cap < previous.cap) {
                state.restoring = false;
                if (previous.occupied > current.cap) {
                    // Prefer heroes lost on the most recent trip, in their original roster order.
                    std::vector<HeroId> dropped;
                    for (const auto id : previous.heroes) {
                        if (!has_hero(id)) {
                            std::erase(state.missing, id);
                            dropped.push_back(id);
                        }
                    }
                    if (!dropped.empty()) {
                        state.original_cap = std::max(state.original_cap, previous.cap);
                        state.missing.insert(state.missing.begin(), dropped.begin(), dropped.end());
                    }
                }
            }
            else if (current.cap > previous.cap) {
                state.restoring = !state.missing.empty();
            }
        }
        state.previous = current;
        std::erase_if(state.missing, has_hero);

        if (!state.restoring || instance != InstanceType::Outpost) {
            return;
        }
        if (state.requested) {
            if (!has_hero(*state.requested)) {
                if (now < state.reply_deadline) {
                    return;
                }
                state.restoring = false;
                return;
            }
            state.requested.reset();
        }
        if (state.missing.empty() || current.occupied >= current.cap) {
            state.restoring = false;
            if (current.cap >= state.original_cap) {
                state.missing.clear();
                state.original_cap = 0;
            }
            return;
        }
        const auto id = state.missing.front();
        state.missing.erase(state.missing.begin());
        if (GW::PartyMgr::AddHero(id)) {
            state.requested = id;
            state.reply_deadline = now + 3000;
        }
        else {
            state.restoring = false;
        }
    }
}

void InventoryWindow::Update(float)
{
    VendorWindow::Update(options.vendor_window && !manage_native_bags.load());
    RestoreTravelHeroes();
    WorkOutHeroHealth();
    {
        // An earlier build tried to move the game's inventory window and left its saved place far off the screen
        static bool checked = false;
        const auto position = GW::UI::GetWindowPosition(GW::UI::WindowID_Inventory);
        if (!checked && position) {
            checked = true;
            if (position->p1.x > 3000.f || position->p1.y > 1300.f) {
                auto restored = *position;
                restored.p1 = restored.p2 = {1541.2f, 560.7f};
                Log::Log("inventory window: the game's window was saved at %.0f,%.0f: put back", position->p1.x, position->p1.y);
                GW::UI::SetWindowPosition(GW::UI::WindowID_Inventory, &restored);
            }
        }
    }
    StepSort();
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        manage_native_bags.store(false);
    }
    static bool native_bags_opened = false;
    if (manage_native_bags.load()) {
        // Set up the original controls once. Leave them to the player after that.
        if (!native_bags_opened) {
            native_bags_opened = true;
            if (!FindByHash(WINDOW_HASH)) {
                PressKey(GW::UI::ControlAction_ToggleInventoryWindow);
            }
            GW::UI::Frame* bags = nullptr;
            for (uint32_t id = 1; id < InventoryFrameLimit && !bags; ++id) {
                const auto frame = GW::UI::GetFrameById(id);
                if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->relation.frame_hash_id == BAGS_HASH) {
                    bags = frame;
                }
            }
            if (bags) {
                GW::UI::SetFrameVisible(bags, true);
            }
            else {
                PressKey(GW::UI::ControlAction_ToggleAllBags);
            }
        }
        return;
    }
    native_bags_opened = false;
    {
        // what the game keeps of the item on the cursor, written to the log whenever it changes: for working out how it takes a dye
        static uint32_t last[4] = {};
        constexpr uintptr_t HELD_ITEM_RECORD = 0x815E38; // from the start of Gw.exe, build 39167
        const auto record = reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) + HELD_ITEM_RECORD);
        if (!IsBadReadPtr(record, 16) && memcmp(last, record, sizeof(last)) != 0) {
            memcpy(last, record, sizeof(last));
            const auto item = last[2] ? GW::Items::GetItemById(last[2]) : nullptr;
            Log::Log("held item record: %u %u %u %u (item %u is type %d)", last[0], last[1], last[2], last[3], last[2], item ? static_cast<int>(item->type) : -1);
        }
    }
    {
        std::vector<std::function<void()>> due;
        {
            std::scoped_lock lock(delayed_mutex);
            const auto now = GetTickCount64();
            for (auto at = delayed.begin(); at != delayed.end();) {
                if (at->due <= now) {
                    due.push_back(std::move(at->action));
                    at = delayed.erase(at);
                }
                else {
                    ++at;
                }
            }
        }
        for (const auto& action : due) {
            action();
        }
    }
    // the game's bags, shown for an upgrade, closing ends the hand-over: this window is back
    if (GetTickCount64() < suspended_until.load() && GetTickCount64() > suspended_since.load() + 4000) {
        const auto shown_bags = GW::UI::GetWindowPosition(GW::UI::WindowID_InventoryBags);
        if (!shown_bags || !shown_bags->visible()) {
            suspended_until.store(0);
        }
    }
    // the game's Bags window (B) opens beside the inventory and would show around ours: keep it closed while ours is up,
    // and give it back afterwards if it was open
    static bool bags_hidden = false;
    static bool bags_were_open = false;
    const auto bags = GW::UI::GetWindowPosition(GW::UI::WindowID_InventoryBags);
    if (options.bags_window) {
        // Our window takes the place of the game's: it is up while the game's window exists (its key, B, makes and unmakes it), and the
        // game's is kept out of sight meanwhile
        GW::UI::Frame* game_bags = nullptr;
        for (uint32_t id = 1; id < InventoryFrameLimit && !game_bags; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && !frame->IsBeingDestroyed() && frame->relation.frame_hash_id == BAGS_HASH) {
                game_bags = frame;
            }
        }
        bags_open.store(game_bags != nullptr);
        if (game_bags && game_bags->IsVisible()) {
            GW::UI::SetFrameVisible(game_bags, false);
        }
    }
    else if (window_open.load() && options.hide_bags) {
        if (bags && bags->visible()) {
            if (!bags_hidden) {
                bags_were_open = true;
            }
            GW::UI::SetWindowVisible(GW::UI::WindowID_InventoryBags, false);
        }
        bags_hidden = true;
    }
    else if (bags_hidden) {
        bags_hidden = false;
        if (bags_were_open) {
            GW::UI::SetWindowVisible(GW::UI::WindowID_InventoryBags, true);
        }
        bags_were_open = false;
    }
    // asking the game which hero's inventory is shown has to happen on the game's thread
    if (!window_open.load() && !bank_open.load() && !bags_shown.load()) {
        return;
    }
    // The game still reads the mouse under our window and raises tooltips for its own slots there; they would show over ours
    {
        POINT cursor{};
        GetCursorPos(&cursor);
        if (const auto handle = GW::MemoryMgr::GetGWWindowHandle()) {
            ScreenToClient(handle, &cursor);
        }
        const bool in_inventory = window_open.load() && cursor.x >= window_rect[0].load() && cursor.x < window_rect[2].load() && cursor.y >= window_rect[1].load() && cursor.y < window_rect[3].load();
        const bool in_bank = bank_open.load() && cursor.x >= bank_rect[0].load() && cursor.x < bank_rect[2].load() && cursor.y >= bank_rect[1].load() && cursor.y < bank_rect[3].load();
        const bool in_bags = bags_shown.load() && cursor.x >= bags_rect[0].load() && cursor.x < bags_rect[2].load() && cursor.y >= bags_rect[1].load() && cursor.y < bags_rect[3].load();
        if (GetTickCount64() >= upgrade_busy_until.load() && (in_inventory || in_bank || in_bags)) {
            for (uint32_t id = 1; id < InventoryFrameLimit; id++) {
                const auto frame = GW::UI::GetFrameById(id);
                if (!frame || !frame->IsVisible() || frame->template_type != 2 || frame->child_offset_id != 0xFFFFFFFFu) {
                    continue;
                }
                const auto parent = frame->relation.parent ? frame->relation.GetParent() : nullptr;
                if (parent && parent->frame_id == 1) {
                    GW::UI::SetFrameVisible(frame, false);
                }
            }
        }
    }
    uint32_t agent = 0;
    if (GW::UI::SendUIMessage(GW::UI::UIMessage::kGetInventoryAgentId, nullptr, &agent) && agent) {
        inventory_agent.store(agent);
    }
}

void InventoryWindow::Shutdown()
{
    VendorWindow::Shutdown();
    GW::UI::RemoveFrameUIMessageCallback(&vault_click_entry);
    GW::UI::RemoveKeydownCallback(&key_entry);
    window_open.store(false);
    FigureCapture::Shutdown();
    WorldSnapshot::Shutdown();
}

void InventoryWindow::Draw(IDirect3DDevice9* device)
{
    hovered_drop = {};
    finish_pending = false;
    if (manage_native_bags.load()) {
        window_open.store(false);
        bags_shown.store(false);
        drag = {};
        ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x * .5f, 20.f}, ImGuiCond_Always, {.5f, 0.f});
        GwUi::PushTheme();
        if (ImGui::Begin("##native_bag_controls", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize
                         | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
            ImGui::TextUnformatted("To upgrade a bag, double-click the rune, then click the bag.");
            if (ImGui::Button("Return to Companion inventory")) {
                manage_native_bags.store(false);
            }
        }
        ImGui::End();
        GwUi::PopTheme();
        return;
    }
    DrawInventory(device);
    DrawBank();
    DrawBags();
    DrawBagEquipmentMenu();
    VendorWindow::Draw();
    // a thing on the ground is described in the same tooltip as the things in the bags, in place of the game's own
    if (const auto item = GameTooltip::GroundItem(); item && !ImGui::GetIO().WantCaptureMouse && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Loading) {
        ItemTooltip(item, nullptr, false, true);
    }
    if (finish_pending) {
        FinishDrag(finish_agent, finish_player, finish_worn, finish_set);
    }
    else if (bank_open.load() || bags_shown.load()) {
        const auto inventory = GW::Items::GetInventory();
        FinishDrag(GW::Agents::GetControlledCharacterId(), inventory, inventory, 0);
    }
    else if (!window_open.load()) {
        drag = {};
    }
}

void InventoryWindow::DrawInventory(IDirect3DDevice9* device)
{
    visible = options.visible;
    window_open.store(false);
    const auto world_behind = WorldSnapshot::Take(); // the screen before the game's interface, if it was asked for last frame
    WorldSnapshot::Want(false);
    if (!options.visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    if (GetTickCount64() < suspended_until.load()) {
        // out of the way of the game's own upgrade windows; a button brings it back
        const auto display = ImGui::GetIO().DisplaySize;
        const auto scale = std::max(1.f, display.y / 1080.f);
        const ImVec2 button_min{display.x / 2.f - 110.f * scale, 8.f * scale};
        const ImVec2 button_max{display.x / 2.f + 110.f * scale, 38.f * scale};
        const auto mouse_now = ImGui::GetMousePos();
        const bool over_button = mouse_now.x >= button_min.x && mouse_now.x < button_max.x && mouse_now.y >= button_min.y && mouse_now.y < button_max.y;
        const auto top = ImGui::GetForegroundDrawList();
        top->AddRectFilled(button_min, button_max, over_button ? IM_COL32(60, 52, 36, 245) : IM_COL32(24, 22, 19, 240));
        top->AddRect(button_min, button_max, IM_COL32(236, 208, 140, 255));
        const char* label = "Back to the inventory window";
        const auto label_font = Fonts::Quest();
        const auto label_size = TextSizes::inventoryDialog * scale;
        const auto label_width = label_font->CalcTextSizeA(label_size, FLT_MAX, 0.f, label).x;
        top->AddText(label_font, label_size, {(button_min.x + button_max.x) / 2.f - label_width / 2.f, button_min.y + 7.f * scale}, IM_COL32(240, 236, 226, 255), label);
        if (over_button) {
            ImGui::SetNextFrameWantCaptureMouse(true);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                suspended_until.store(0);
            }
        }
        return;
    }
    static GW::UI::Frame* window_cached = nullptr;
    static GW::UI::Frame* model_cached = nullptr;
    static uint32_t scans = 0;
    // the frames come and go with the window: look again now and then, and keep what was found while it still stands
    if (!(Shown(window_cached) && window_cached->relation.frame_hash_id == WINDOW_HASH && Shown(model_cached) && model_cached->relation.frame_hash_id == MODEL_HASH) || scans++ % 90 == 0) {
        window_cached = FindByHash(WINDOW_HASH);
        model_cached = window_cached ? FindByHash(MODEL_HASH, window_cached) : nullptr;
    }
    const auto window = window_cached;
    const auto model = model_cached;
    static bool was_up = false;
    static HeroPage shown_page = HeroPage::Equipment; // the page on screen last frame
    if (!window || !model) {
        suspended_until.store(0); // the game's window is shut: the next time it opens, ours is back
        if (was_up) {
            was_up = false;
            shown_page = HeroPage::Equipment;
            hero_page.store(HeroPage::Equipment);
        }
        return;
    }
    was_up = true;
    const auto page = hero_page.load();
    const bool build_page = page == HeroPage::Build;
    const bool quest_page = page == HeroPage::Quests;
    const bool training_page = page == HeroPage::Training;
    const bool achievements = page == HeroPage::Achievements;
    if (page != shown_page) {
        if (build_page) {
            BuildPage::Instance().Opened();
        }
        if (quest_page) {
            QuestPage::Instance().Opened();
        }
        shown_page = page;
    }
    window_open.store(true);
    WorldSnapshot::Want(true);
    // each page of the window is lettered and shaded as its own settings say
    const WindowLooks::Use use(page == HeroPage::Build      ? BuildPage::Instance().Look()
                               : page == HeroPage::Quests   ? QuestPage::Instance().Look()
                               : page == HeroPage::Training ? TrainingPage::Instance().Look()
                                                            : options.equipment_look);

    const auto game_min = window->position.GetTopLeftOnScreen(window);
    const auto game_max = window->position.GetBottomRightOnScreen(window);
    const auto model_min = model->position.GetTopLeftOnScreen(model);
    const auto model_max = model->position.GetBottomRightOnScreen(model);
    // the game's own measure, for what is found in its window and for the other windows of ours
    const float game_u = std::max(0.2f, (model_max.x - model_min.x) / 233.f);
    options.ui_scale = game_u;

    // ---- where it stands. Everything is laid out in the pixels of the Guild Wars 2 screenshot it copies, where (80, 30)
    // is our top left corner. The window has a place of its own, dragged by its title. The game's window stays open
    // wherever it is, out of sight, and a drag on our figure is handed to the figure there to turn it. ----
    const auto display = ImGui::GetIO().DisplaySize;
    const float k = std::clamp(display.y / 1440.f * options.window_size, 0.5f, 2.2f);
    constexpr float LEFT = 80.f;
    constexpr float TOP = 30.f;
    constexpr float FIGURE_X = 680.f;
    constexpr float FIGURE_Y = 482.f;
    const ImVec2 to_figure{(FIGURE_X - LEFT) * k, (FIGURE_Y - TOP) * k};
    const ImVec2 game_centre{(model_min.x + model_max.x) / 2.f, (model_min.y + model_max.y) / 2.f};
    const float width = 1017.f * k;
    const float height = 767.f * k;
    // It stands by the game's window: that window's title bar inside ours, the middle of its figure under the middle of
    // ours. So dragging that strip of our title bar is dragging the game's window, which the game does itself, and ours
    // goes with it. (The game takes no position from outside while the window is open.)
    const ImVec2 origin{std::round(game_centre.x - to_figure.x), std::round(game_min.y - 34.f * k)};

    View view;
    view.origin = origin;
    view.u = k;
    const float right_x = LEFT + width / k;
    const float bottom_y = TOP + height / k;
    const auto P = [&view](const float x, const float y) { return view.At(x - LEFT, y - TOP); };
    const auto min = origin;
    const auto max = P(right_x, bottom_y);
    window_rect[0].store(static_cast<int>(min.x));
    window_rect[1].store(static_cast<int>(min.y));
    window_rect[2].store(static_cast<int>(max.x));
    window_rect[3].store(static_cast<int>(max.y));

    // The picker shares its bounds with the input mask on both Equipment and Build.
    static bool picking = false;
    static size_t profession_filter = 0, picker_page = 0;

    // The mouse is ours everywhere on the window, but for two places left to the game: its title bar, to drag by, and the
    // part of its figure frame between its columns of slots, where dragging turns the figure. Where one of its hidden slots
    // or buttons lies under the cursor the mouse stays ours all the same, so that it raises no tooltip.
    const auto mouse = ImGui::GetMousePos();
    const auto within = [&mouse](const ImVec2& a, const ImVec2& b) { return mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y; };
    const ImVec2 grip_min{game_min.x, game_min.y};
    const ImVec2 grip_max{game_max.x - 62.f * game_u, game_min.y + 30.f * game_u}; // short of the game's pin and close
    const bool gripping = options.drag_band && within(grip_min, grip_max) && !drag.active;
    const bool turning = page == HeroPage::Equipment && within({model_min.x + HOLE_LEFT * game_u, model_min.y + HOLE_TOP * game_u}, {model_min.x + HOLE_RIGHT * game_u, model_min.y + HOLE_BOTTOM * game_u}) &&
                         !OverGameControl(window, game_u);
    // (once a drag has begun in one of them, the button held keeps it the game's until it is let go)
    static bool handed_over = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        handed_over = !drag.active && within(min, max) && (gripping || turning);
    }
    if (within(min, max) && (!handed_over || picking)) {
        ImGui::SetNextFrameWantCaptureMouse(true);
    }

    std::vector<HeroChoice> at_home;
    static constexpr const char* filter_names[] = {"All heroes", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
    std::array<size_t, std::size(filter_names)> counts{};
    constexpr float PICK_LEFT = 316.f;
    constexpr float PICK_TOP = 140.f;
    constexpr float PICK_WIDE = 250.f;
    constexpr float PICK_TALL = 58.f;
    constexpr float PICK_HEADER = 50.f;
    constexpr size_t columns = 3, per_page = columns * 10;
    constexpr float pick_right = PICK_LEFT + PICK_WIDE * columns + 12.f;
    size_t pages = 0;
    float pick_bottom = PICK_TOP;
    over_covered = {};
    if (picking) {
        at_home = HeroesAtHome(Members());
        picking = !at_home.empty() && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
    }
    if (picking) {
        counts[0] = at_home.size();
        for (const auto& hero : at_home) {
            const auto index = static_cast<size_t>(hero.profession);
            if (index && index < counts.size())
                ++counts[index];
        }
        if (!counts[profession_filter])
            profession_filter = 0;
        if (profession_filter)
            std::erase_if(at_home, [](const HeroChoice& hero) { return static_cast<size_t>(hero.profession) != profession_filter; });
        pages = (at_home.size() + per_page - 1) / per_page;
        picker_page = std::min(picker_page, pages - 1);
        const auto rows = (std::min(per_page, at_home.size()) + columns - 1) / columns;
        pick_bottom = PICK_TOP + PICK_HEADER + PICK_TALL * static_cast<float>(rows) + 5.f;
        const auto a = P(PICK_LEFT, PICK_TOP);
        const auto b = P(pick_right, pick_bottom);
        over_covered = {a.x, a.y, b.x, b.y};
    }

    auto draw_list = ImGui::GetBackgroundDrawList();
    const auto font = Fonts::Quest();
    const auto bold = Fonts::QuestBold();
    const auto agent_id = inventory_agent.load() ? inventory_agent.load() : GW::Agents::GetControlledCharacterId();
    const auto self_id = GW::Agents::GetControlledCharacterId();
    const bool is_hero = agent_id != self_id;
    const auto inventory = InventoryOf(agent_id);

    // text at a place of the screenshot, in its pixels (the user's text size still applies)
    const auto text = [&](const float x, const float y, const float size, const ImU32 colour, const std::string& words, ImFont* face = nullptr) {
        Shadow(draw_list, face ? face : font, size / 1.15f * k, P(x, y), colour, words.c_str());
    };
    const auto text_width = [&](const float size, const std::string& words, ImFont* face = nullptr) { return TextWidth(face ? face : font, size / 1.15f * k, words.c_str()) / k; };
    const auto press = [](const GW::UI::ControlAction action) { GW::GameThread::Enqueue([action] { PressKey(action); }); };
    const auto clicked = [] { return ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !drag.active; };

    // The game's own window is put out of sight: what was there before the game drew its interface is painted back over
    // all of it, wherever it is this frame. It lies wholly under ours, so this hides nothing else that could be seen.
    if (world_behind && !GW::UI::GetIsWorldMapShowing()) {
        const float margin = 16.f * game_u;
        const ImVec2 from{std::max(0.f, game_min.x - margin), std::max(0.f, game_min.y - margin)};
        const ImVec2 to{std::min(display.x, game_max.x + margin), std::min(display.y, game_max.y + margin)};
        draw_list->AddImage(world_behind, from, to, {from.x / display.x, from.y / display.y}, {to.x / display.x, to.y / display.y});
    }

    // ---- the window: the painted body, the black rail down its left, the title bar and the emblem over its corner ----
    const HeroFrame::Place place{draw_list, origin, k};
    {
        ImVec2 close_min, close_max;
        HeroFrame::CloseBox(place, close_min, close_max);
        const bool close_hover = Over(close_min, close_max);
        HeroFrame::Paint(place, achievements ? "Achievements" : training_page ? "Training" : quest_page ? "Quest Log" : build_page ? "Build" : "Equipment",
                         achievements ? "" : training_page ? "[H]" : quest_page ? "[J]" : build_page ? "[K]" : "[I]", close_hover);
        if (close_hover && clicked()) {
            press(GW::UI::ControlAction_ToggleInventoryWindow);
        }
    }

    // the strip to drag by, marked with a grip of small dots
    if (options.drag_band) {
        if (gripping) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        const ImU32 dot = gripping ? IM_COL32(236, 208, 140, 200) : IM_COL32(236, 232, 222, 70);
        const auto middle = std::round((grip_min.x + grip_max.x) / 2.f);
        const auto line = std::round((grip_min.y + grip_max.y) / 2.f);
        for (int row = 0; row < 2; row++) {
            for (int column = 0; column < 12; column++) {
                const ImVec2 at{middle + std::round((static_cast<float>(column) - 6.f) * 6.f * k), line + std::round((static_cast<float>(row) * 6.f - 4.f) * k)};
                draw_list->AddRectFilled(at, {at.x + 2.f, at.y + 2.f}, dot);
            }
        }
    }

    // ---- the rail: this page, and the game's other windows ----
    {
        constexpr GW::UI::ControlAction actions[HeroFrame::RailCount] = {GW::UI::ControlAction_None,       GW::UI::ControlAction_ToggleAllBags, GW::UI::ControlAction_OpenSkillsAndAttributes,
                                                                         GW::UI::ControlAction_OpenHero,   GW::UI::ControlAction_OpenQuestLog,  GW::UI::ControlAction_OpenOptions,
                                                                         GW::UI::ControlAction_None, GW::UI::ControlAction_OpenWorldMap};
        int hovered = -1;
        for (int i = 0; i < HeroFrame::RailCount; i++) {
            ImVec2 entry_min, entry_max;
            HeroFrame::RailBox(place, i, entry_min, entry_max);
            if (Over(entry_min, entry_max)) {
                hovered = i;
            }
        }
        const int here = achievements ? HeroFrame::Achievements : training_page ? HeroFrame::Training : quest_page ? HeroFrame::Quests : build_page ? HeroFrame::Build : HeroFrame::Equipment;
        HeroFrame::DrawRail(place, here, hovered);
        if (hovered >= 0 && !drag.active) {
            Tooltip([hovered] { ImGui::TextUnformatted(HeroFrame::RailName(hovered)); });
            if (hovered != here && clicked()) {
                // Equipment and our pages are this window's own; everything else is the game's
                if (hovered == HeroFrame::Equipment) {
                    hero_page.store(HeroPage::Equipment);
                }
                else if (hovered == HeroFrame::Build && BuildPage::Instance().Enabled()) {
                    hero_page.store(HeroPage::Build);
                }
                else if (hovered == HeroFrame::Quests && QuestPage::Instance().Enabled()) {
                    hero_page.store(HeroPage::Quests);
                }
                else if (hovered == HeroFrame::Training && TrainingPage::Instance().Enabled()) {
                    hero_page.store(HeroPage::Training);
                }
                else if (hovered == HeroFrame::Achievements) {
                    hero_page.store(HeroPage::Achievements);
                }
                else {
                    press(actions[hovered]);
                }
            }
        }
    }

    // ---- the figure, drawn by the game into a picture of ours ----
    const auto figure = FigureCapture::Take(device);
    if (page == HeroPage::Equipment) {
        FigureCapture::Want({model_min.x, model_min.y}, {model_max.x, model_max.y});
    }
    if (figure && page == HeroPage::Equipment) {
        draw_list->PushClipRect(P(150.f, 98.f), P(right_x, bottom_y), true);
        draw_list->AddImage(figure, P(FIGURE_X - 233.f, FIGURE_Y - 344.f), P(FIGURE_X + 234.f, FIGURE_Y + 344.f));
        draw_list->PopClipRect();
    }

    // quests, factions and titles are yours alone: no party tabs over them
    if (quest_page || training_page || achievements) {
        picking = false;
        over_covered = {};
        if (achievements) {
            AchievementsPage::DrawContent(place);
        }
        else if (quest_page) {
            QuestPage::Instance().DrawContent(place);
        }
        else {
            TrainingPage::Instance().DrawContent(place);
        }
        return;
    }

    // the heroes to add, when a plus was pressed: over whichever page is showing
    const auto draw_picker = [&] {
        if (picking && !at_home.empty()) {
            const auto list_min = P(PICK_LEFT, PICK_TOP);
            const auto list_max = P(pick_right, pick_bottom);
            const bool outside = !within(list_min, list_max);
            over_covered = {}; // from here the list is what the mouse is on
            draw_list->AddRectFilled(list_min, list_max, IM_COL32(9, 12, 14, 246));
            if (const auto wash = Art("cloud_wash.png"))
                draw_list->AddImage(wash, list_min, list_max, {0, 0}, {1, 1}, IM_COL32(95, 119, 124, 54));
            draw_list->AddRect(list_min, list_max, IM_COL32(126, 111, 82, 230));
            const auto stroke = Textures::FromAsset("gw2/inventory/brush_blob.png", Textures::Variant::WhiteMask);
            const auto highlight = [&](ImVec2 a, ImVec2 b) {
                if (stroke && *stroke)
                    draw_list->AddImage(*stroke, a, b, {0, 0}, {1, 1}, IM_COL32(232, 184, 89, 84));
                else
                    draw_list->AddRectFilled(a, b, IM_COL32(232, 184, 89, 52));
            };
            size_t preview = profession_filter;
            for (size_t i = 0; i < counts.size(); ++i) {
                const float x = PICK_LEFT + 9.f + (i ? 12.f : 0.f) + 40.f * static_cast<float>(i);
                const float w = i ? 37.f : 49.f;
                const auto a = P(x, PICK_TOP + 6.f), b = P(x + w, PICK_TOP + 43.f);
                const bool hot = Over(a, b);
                if (hot)
                    preview = i;
                if (profession_filter == i || (hot && counts[i]))
                    highlight(a, b);
                if (profession_filter == i)
                    draw_list->AddLine(P(x + 2, PICK_TOP + 43), P(x + w - 2, PICK_TOP + 43), IM_COL32(246, 202, 117, 255), 2.f * k);
                if (!i)
                    text(x + (w - text_width(17, "All", bold)) / 2, PICK_TOP + 15, 17, CREAM, "All", bold);
                else if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(i)); icon && *icon)
                    draw_list->AddImage(*icon, P(x + 6, PICK_TOP + 12), P(x + 31, PICK_TOP + 37), {0, 0}, {1, 1}, IM_COL32(255,255,255,counts[i] ? 255 : 65));
                if (hot && counts[i] && clicked()) {
                    profession_filter = profession_filter == i ? 0 : i;
                    picker_page = 0;
                }
            }
            text(PICK_LEFT + 480, PICK_TOP + 15, 16, CREAM, std::format("{} ({})", filter_names[preview], counts[preview]));
            if (pages > 1) {
                const auto arrow = [&](float x, bool next) {
                    const bool hot = Over(P(x - 16, PICK_TOP + 6), P(x + 16, PICK_TOP + 43));
                    const bool available = next ? picker_page + 1 < pages : picker_page > 0;
                    const float dx = next ? 5.f : -5.f;
                    draw_list->AddTriangleFilled(P(x - dx, PICK_TOP + 17), P(x + dx, PICK_TOP + 25), P(x - dx, PICK_TOP + 33),
                                                 !available ? IM_COL32(98,92,80,255) : hot ? IM_COL32_WHITE : CREAM);
                    return hot && available && clicked();
                };
                if (arrow(pick_right - 99, false))
                    --picker_page;
                if (arrow(pick_right - 24, true))
                    ++picker_page;
                text(pick_right - 77, PICK_TOP + 15, 16, CREAM, std::format("{} / {}", picker_page + 1, pages));
            }
            const auto first = picker_page * per_page;
            for (size_t i = 0; i < per_page && first + i < at_home.size(); ++i) {
                const auto& hero = at_home[first + i];
                const float x = PICK_LEFT + 8.f + PICK_WIDE * static_cast<float>(i % columns);
                const float y = PICK_TOP + PICK_HEADER + PICK_TALL * static_cast<float>(i / columns);
                const auto cell_min = P(x, y);
                const auto cell_max = P(x + PICK_WIDE - 4.f, y + PICK_TALL - 4.f);
                const bool over = Over(cell_min, cell_max);
                draw_list->AddRectFilled(cell_min, cell_max, IM_COL32(36, 40, 41, 151));
                if (over)
                    highlight(cell_min, cell_max);
                draw_list->AddRectFilled(cell_min, P(x + 3, y + 54), GameData::ProfessionColor(hero.profession));
                const Member as_member{0, hero.id, static_cast<uint32_t>(hero.profession)};
                const auto portrait = PortraitOf(as_member);
                const auto icon = GameData::ProfessionIcon(hero.profession);
                if (portrait && *portrait) {
                    const auto uv = PortraitOffset(hero.id);
                    draw_list->AddImage(*portrait, P(x + 5, y + 2), P(x + 55, y + 52), {0.18f + uv.x, 0.08f + uv.y}, {0.82f + uv.x, 0.66f + uv.y});
                }
                if (icon && *icon) {
                    const float ix = portrait && *portrait ? x + 215 : x + 18;
                    draw_list->AddImage(*icon, P(ix, y + 15), P(ix + 24, y + 39));
                }
                const float fit = std::min(17.f * TextSizes::inventoryHero, 17.f * 146.f / std::max(1.f, text_width(17, hero.name, bold)));
                text(x + 63, y + 5, fit, IM_COL32(255, 246, 222, 255), hero.name, bold);
                text(x + 63, y + 29, 14.f * TextSizes::inventoryHero, IM_COL32(209, 181, 125, 255), std::format("Level {}", hero.level));
                if (over && clicked()) {
                    picking = false;
                    GW::GameThread::Enqueue([id = hero.id] { GW::PartyMgr::AddHero(id); });
                }
            }
            // a press anywhere else puts the list away (the plus that opened it sees to itself)
            if (outside && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !within(P(425.f, 106.f), P(969.f, 136.f))) {
                picking = false;
            }
        }
    };

    // ---- the party, as the Hero window's tabs: eight places. A face for each of yours; a plus where a hero could be added;
    // a figure where henchmen or other players sit; a lock where this area allows no more. ----
    {
        const auto members = Members();
        const auto area = GW::Map::GetCurrentMapInfo();
        const auto party = GW::PartyMgr::GetPartyInfo();
        const size_t allowed = area && area->max_party_size ? std::min<size_t>(area->max_party_size, 8) : 8;
        const size_t with = party ? party->players.size() + party->heroes.size() + party->henchmen.size() : members.size();
        const size_t others = with > members.size() ? with - members.size() : 0; // henchmen, other players and theirs
        const size_t open = allowed > members.size() + others ? allowed - members.size() - others : 0;
        const bool outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
        const auto hint = [](const std::string& words) { Tooltip([&words] { ImGui::TextUnformatted(words.c_str()); }); };
        for (size_t i = 0; i < 8; i++) {
            const float x = 425.f + 68.f * static_cast<float>(i);
            const auto tab_min = P(x, 106.f);
            const auto tab_max = P(x + 65.f, 136.f);
            const bool there = i < members.size();
            const bool chosen = there && members[i].agent_id == agent_id;
            if (chosen) {
                draw_list->AddRectFilled(tab_min, tab_max, IM_COL32(52, 48, 46, 255));
                draw_list->AddLine(tab_min, {tab_max.x, tab_min.y}, IM_COL32(230, 220, 200, 230));
                draw_list->AddLine(tab_min, {tab_min.x, tab_max.y}, IM_COL32(150, 142, 128, 200));
                draw_list->AddLine({tab_max.x - 1.f, tab_min.y}, {tab_max.x - 1.f, tab_max.y}, IM_COL32(150, 142, 128, 200));
            }
            else {
                draw_list->AddRectFilledMultiColor(tab_min, tab_max, IM_COL32(74, 72, 72, 255), IM_COL32(74, 72, 72, 255), IM_COL32(32, 31, 31, 255), IM_COL32(32, 31, 31, 255));
                draw_list->AddLine({tab_min.x, tab_max.y}, tab_max, IM_COL32(214, 210, 202, 190));
            }
            const bool over = Over(tab_min, tab_max) && !drag.active;
            if (!there) {
                if (i >= allowed) {
                    if (const auto lock = Art("tile_lock.png")) {
                        draw_list->AddImage(lock, P(x + 19.f, 108.f), P(x + 47.f, 136.f), {0.f, 0.f}, {1.f, 1.f}, IM_COL32(150, 150, 150, 220));
                    }
                    if (over) {
                        hint(std::format("Only {} can be in a party here", allowed));
                    }
                }
                else if (i >= members.size() + open) {
                    const auto glyph_size = 16.f * k;
                    const auto extent = Fonts::Main()->CalcTextSizeA(glyph_size, FLT_MAX, 0.f, ICON_FA_USER);
                    const auto middle = P(x + 32.5f, 121.f);
                    draw_list->AddText(Fonts::Main(), glyph_size, {std::round(middle.x - extent.x / 2.f), std::round(middle.y - extent.y / 2.f)}, IM_COL32(150, 146, 136, 170), ICON_FA_USER);
                    if (over) {
                        hint("Taken by a henchman or another player");
                    }
                }
                else if (outpost) {
                    const auto colour = over || picking ? IM_COL32(255, 244, 206, 255) : IM_COL32(178, 170, 150, 220);
                    draw_list->AddRectFilled(P(x + 25.5f, 119.5f), P(x + 39.5f, 122.5f), colour);
                    draw_list->AddRectFilled(P(x + 31.f, 114.f), P(x + 34.f, 128.f), colour);
                    if (over) {
                        hint("Add a hero");
                        if (clicked()) {
                            picking = !picking;
                            profession_filter = picker_page = 0;
                        }
                    }
                }
                else if (over) {
                    hint("Heroes can be added in a town or outpost");
                }
                continue;
            }
            const auto& member = members[i];
            // behind the face, what they are: the colour and mark of the attribute they are strongest in (the right of its
            // painting, where no second face is)
            if (const auto calling = CallingArt(member.agent_id, member.profession)) {
                draw_list->AddImage(calling, P(x + 1.f, 107.f), P(x + 64.f, 136.f), {0.42f, 0.f}, {1.f, 1.f}, chosen ? IM_COL32_WHITE : IM_COL32(184, 184, 184, 255));
            }
            if (const auto portrait = PortraitOf(member); portrait && *portrait) {
                const auto uv = PortraitOffset(member.hero_id);
                draw_list->AddImage(*portrait, P(x + 2.f, 107.f), P(x + 63.f, 136.f), {0.18f + uv.x, 0.16f + uv.y}, {0.82f + uv.x, 0.43f + uv.y}, chosen ? IM_COL32_WHITE : IM_COL32(168, 168, 168, 255));
            }
            else if (member.profession) {
                if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(member.profession)); icon && *icon) {
                    draw_list->AddImage(*icon, P(x + 20.f, 108.f), P(x + 46.f, 134.f));
                }
            }
            if (over && !chosen && clicked()) {
                ClickGameTab(i, game_u, member.agent_id);
            }
            if (over && member.hero_id != GW::Constants::HeroID::NoHero) {
                hint(HeroName(member.hero_id, GW::PartyMgr::GetHeroInfo(member.hero_id)) + (outpost ? "\nRight-click to remove from the party" : ""));
                if (outpost && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    // not to be left looking at someone who has gone
                    if (chosen) {
                        ClickGameTab(0, game_u, self_id);
                    }
                    GW::GameThread::Enqueue([id = member.hero_id] { GW::PartyMgr::KickHero(id); });
                }
            }
        }
    }

    if (build_page) {
        const auto members = Members();
        std::string who = "Your build";
        for (const auto& member : members) {
            if (member.agent_id == agent_id && member.hero_id != GW::Constants::HeroID::NoHero) {
                who = HeroName(member.hero_id, GW::PartyMgr::GetHeroInfo(member.hero_id));
            }
        }
        const bool covered = picking;
        BuildPage::Instance().DrawContent(place, agent_id, is_hero, who, covered);
        // over the page's own windows
        draw_list = ImGui::GetForegroundDrawList();
        draw_picker();
        over_covered = {};
        return;
    }

    if (!inventory) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            drag = {};
        }
        return;
    }
    // the bags are the player's whichever hero is shown; what is worn is the shown hero's
    const auto player_inventory = GW::Items::GetInventory();
    const auto equipped = inventory->equipped_items;

    // ---- the list on the left: a heading, what to show, a search, and the things in four columns ----
    {
        // back: to your own character from a hero's, or out of the window
        const auto back_min = P(171.f, 125.f);
        const auto back_max = P(201.f, 156.f);
        const bool back_hover = Over(back_min, back_max);
        if (const auto picture = Art("hero_back.png")) {
            draw_list->AddImage(picture, P(170.f, 124.f), P(202.f, 156.f), {0.f, 0.f}, {1.f, 1.f}, back_hover ? IM_COL32(255, 255, 255, 255) : IM_COL32(226, 222, 212, 255));
        }
        if (back_hover && !drag.active) {
            Tooltip([is_hero] { ImGui::TextUnformatted(is_hero ? "Back to your own character" : "Close"); });
            if (clicked()) {
                if (is_hero) {
                    ClickGameTab(0, game_u, self_id);
                }
                else {
                    press(GW::UI::ControlAction_ToggleInventoryWindow);
                }
            }
        }
        text(210.f, 132.f, TextSizes::inventoryHead, CREAM, "Hero:");
        text(210.f + text_width(TextSizes::inventoryHead, "Hero:") + 4.f, 132.f, TextSizes::inventoryHead, IM_COL32(184, 176, 160, 255), "Equipment");

        static constexpr const char* kinds[] = {"All", "Weapons", "Armor", "Upgrades and dyes", "Materials", "Everything else"};
        static int kind = 0;
        static bool choosing = false;
        const auto kind_of = [](const GW::Item* item) {
            using GW::Constants::ItemType;
            if (IsWeaponOrOffhand(item)) {
                return 1;
            }
            switch (item->type) {
                case ItemType::Headpiece:
                case ItemType::Chestpiece:
                case ItemType::Gloves:
                case ItemType::Leggings:
                case ItemType::Boots:
                case ItemType::Costume:
                case ItemType::Costume_Headpiece:
                    return 2;
                case ItemType::Rune_Mod:
                case ItemType::Dye:
                    return 3;
                case ItemType::Materials_Zcoins:
                    return 4;
                default:
                    return 5;
            }
        };
        const auto drop_min = P(162.f, 175.f);
        const auto drop_max = P(380.f, 197.f);
        draw_list->AddRectFilled(drop_min, drop_max, IM_COL32(9, 8, 8, 242));
        draw_list->AddRect(drop_min, drop_max, Over(drop_min, drop_max) ? IM_COL32(170, 152, 118, 255) : IM_COL32(64, 56, 46, 255));
        text(170.f, 178.f, TextSizes::equipmentFilter, CREAM, kinds[kind]);
        draw_list->AddTriangleFilled(P(361.f, 183.f), P(373.f, 183.f), P(367.f, 190.f), IM_COL32(246, 242, 232, 255));
        const bool was_choosing = choosing;
        if (Over(drop_min, drop_max) && clicked()) {
            choosing = !choosing;
        }

        static char query[64] = "";
        draw_list->AddRectFilled(P(162.f, 201.f), P(412.f, 225.f), IM_COL32(10, 7, 5, 120));
        draw_list->AddRect(P(162.f, 201.f), P(412.f, 225.f), IM_COL32(12, 9, 6, 235));
        if (const auto stroke = Art("brush_blob.png")) {
            draw_list->AddImage(stroke, P(155.f, 223.f), P(330.f, 232.f));
        }
        SearchBox("##hero_search", view, 164.f - LEFT, 202.f - TOP, 246.f, 22.f, query, sizeof(query), "Search...", true);
        const std::string needle = Lower(query);
        const auto wanted = ItemSearch::Parse(query);

        struct Listed {
            int bag;
            uint32_t slot;
            const GW::Item* item;
        };
        std::vector<Listed> listed;
        for (int bag_index = 0; bag_index < 5; bag_index++) {
            const auto bag = BagByIndex(player_inventory, bag_index);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (uint32_t slot = 0; slot < bag->items.size(); slot++) {
                const auto item = bag->items[slot];
                if (item && (kind == 0 || kind_of(item) == kind) && (wanted.empty() || ItemMatches(item, wanted))) {
                    listed.push_back({bag_index, slot, item});
                }
            }
        }

        constexpr float GRID_TOP = 231.f;
        const float grid_bottom = bottom_y - 18.f;
        const float view_height = grid_bottom - GRID_TOP;
        const float content = static_cast<float>((listed.size() + 3) / 4) * 59.f + 6.f;
        const float max_scroll = std::max(0.f, content - view_height);
        static float scroll = 0.f;
        static bool dragging_thumb = false;
        static float thumb_grab = 0.f;
        static std::string scrolled_for;
        if (const auto showing = needle + std::to_string(kind); showing != scrolled_for) {
            scrolled_for = showing;
            scroll = 0.f;
        }
        const bool over_list = Over(P(160.f, GRID_TOP), P(420.f, grid_bottom)) && !was_choosing;
        if (over_list) {
            scroll -= ImGui::GetIO().MouseWheel * 59.f;
        }
        // the scrollbar: an arrow at each end of a dark track, and an olive thumb with three lines across it
        {
            const float track_top = 252.f;
            const float track_bottom = grid_bottom - 12.f;
            const float track = track_bottom - track_top;
            const float thumb = max_scroll > 0.f ? std::max(28.f, track * view_height / (view_height + max_scroll)) : track;
            const auto thumb_top = [&] { return track_top + (track - thumb) * (max_scroll > 0.f ? std::clamp(scroll / max_scroll, 0.f, 1.f) : 0.f); };
            const float at = (mouse.y - view.origin.y) / k + TOP;
            if (!was_choosing && clicked() && Over(P(405.f, 238.f), P(421.f, grid_bottom))) {
                if (at < track_top) {
                    scroll -= 59.f;
                }
                else if (at >= track_bottom) {
                    scroll += 59.f;
                }
                else {
                    dragging_thumb = true;
                    thumb_grab = at >= thumb_top() && at < thumb_top() + thumb ? at - thumb_top() : thumb / 2.f;
                }
            }
            if (dragging_thumb) {
                ImGui::SetNextFrameWantCaptureMouse(true);
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    dragging_thumb = false;
                }
                else if (track > thumb) {
                    scroll = max_scroll * (at - thumb_grab - track_top) / (track - thumb);
                }
            }
            scroll = std::clamp(scroll, 0.f, max_scroll);
            draw_list->AddRectFilled(P(407.f, 240.f), P(419.f, grid_bottom), IM_COL32(12, 10, 9, 230));
            draw_list->AddTriangleFilled(P(413.f, 243.f), P(417.f, 249.f), P(409.f, 249.f), IM_COL32(232, 226, 212, 255));
            draw_list->AddTriangleFilled(P(409.f, grid_bottom - 9.f), P(417.f, grid_bottom - 9.f), P(413.f, grid_bottom - 3.f), IM_COL32(232, 226, 212, 255));
            draw_list->AddRectFilled(P(408.f, thumb_top()), P(418.f, thumb_top() + thumb), IM_COL32(116, 108, 86, 255));
            const float middle = thumb_top() + thumb / 2.f;
            for (const float line : {-4.f, 0.f, 4.f}) {
                draw_list->AddLine(P(410.f, middle + line), P(416.f, middle + line), IM_COL32(24, 20, 14, 255));
            }
        }

        int hovered_bag = -1;
        if (!is_hero && !drag.active) {
            for (int index = 1; index < 5; ++index) {
                const float x = 886.f + 49.f * static_cast<float>(index - 1);
                if (Over(P(x, 565.f), P(x + 44.f, 609.f)) && ItemOfBag(BagByIndex(player_inventory, index))) {
                    hovered_bag = index;
                    break;
                }
            }
        }
        draw_list->PushClipRect(P(156.f, GRID_TOP), P(404.f, grid_bottom), true);
        over_top = P(0.f, was_choosing ? 197.f + 22.f * static_cast<float>(std::size(kinds)) + 2.f : GRID_TOP).y;
        over_bottom = P(0.f, grid_bottom).y;
        bags_style = true;
        for (size_t i = 0; i < listed.size(); i++) {
            const auto& entry = listed[i];
            const float x = 167.f + 59.f * static_cast<float>(i % 4);
            const float y = 235.f + 59.f * static_cast<float>(i / 4) - scroll;
            if (y + 54.f < GRID_TOP || y > grid_bottom) {
                continue;
            }
            const auto result = Slot(draw_list, view, x - LEFT, y - TOP, 54.f, entry.item, false, nullptr, Spot{Spot::BagSlot, entry.bag, static_cast<int>(entry.slot)});
            if (entry.bag == hovered_bag) {
                MarkBagContents(draw_list, view, x - LEFT, y - TOP, 54.f);
            }
            if (result.double_clicked) {
                drag = {};
                if (bank_open.load() && entry.item->type != GW::Constants::ItemType::Bag) {
                    MoveToVault(entry.item->item_id);
                    continue;
                }
                if (IsWeaponOrOffhand(entry.item)) {
                    if (const auto problem = WeaponSetProblem(inventory, static_cast<int>(inventory->active_weapon_set), entry.item, -1); !problem.empty()) {
                        Toast(problem);
                        continue;
                    }
                }
                UseOrEquip(entry.item->item_id, agent_id);
            }
        }
        bags_style = false;
        over_top = -FLT_MAX;
        over_bottom = FLT_MAX;
        draw_list->PopClipRect();

        // something worn, let go of over the list, goes to the first free place in the bags
        if (drag.active && drag.from.kind != Spot::BagSlot && over_list && hovered_drop.kind == Spot::None) {
            for (int bag_index = 0; bag_index < 5 && hovered_drop.kind == Spot::None; bag_index++) {
                const auto bag = BagByIndex(player_inventory, bag_index);
                for (uint32_t slot = 0; bag && bag->items.valid() && slot < bag->items.size(); slot++) {
                    if (!bag->items[slot]) {
                        hovered_drop = Spot{Spot::BagSlot, bag_index, static_cast<int>(slot)};
                        break;
                    }
                }
            }
            draw_list->AddRect(P(162.f, GRID_TOP), P(404.f, grid_bottom), GOLD);
        }

        // the choices, over the list
        if (choosing) {
            const float list_bottom = 197.f + 22.f * static_cast<float>(std::size(kinds)) + 2.f;
            draw_list->AddRectFilled(P(162.f, 197.f), P(380.f, list_bottom), IM_COL32(12, 10, 10, 252));
            draw_list->AddRect(P(162.f, 197.f), P(380.f, list_bottom), IM_COL32(96, 84, 64, 255));
            for (int i = 0; i < static_cast<int>(std::size(kinds)); i++) {
                const float y = 198.f + 22.f * static_cast<float>(i);
                const bool over = Over(P(163.f, y), P(379.f, y + 22.f));
                if (over) {
                    draw_list->AddRectFilled(P(163.f, y), P(379.f, y + 22.f), IM_COL32(92, 76, 48, 255));
                }
                text(170.f, y + 3.f, TextSizes::equipmentFilter, i == kind ? GOLD : CREAM, kinds[i]);
                if (over && was_choosing && clicked()) {
                    kind = i;
                    choosing = false;
                }
            }
            if (was_choosing && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !Over(drop_min, P(380.f, list_bottom))) {
                choosing = false;
            }
        }
    }

    // a place for something worn: the item flat in its frame, or the faint shape of what goes there
    const auto worn_slot = [&](const float x, const float y, const float size, const GW::Item* item, const bool highlight, const char* label, const Spot& spot, const char* note, const char* ghost) {
        bags_style = item != nullptr;
        const auto result = Slot(draw_list, view, x - LEFT, y - TOP, size, item, highlight, label, spot, note, ghost);
        bags_style = false;
        return result;
    };
    // the box in the corner of a piece that can be shown or hidden
    const auto show_box = [&](const float x, const float y, const GW::EquipmentType type, const char* what) {
        const auto a = P(x, y);
        const auto b = P(x + 15.f, y + 15.f);
        const bool shown = GW::Items::GetEquipmentVisibility(type) != GW::EquipmentStatus::AlwaysHide;
        const bool over = Over(a, b);
        draw_list->AddRectFilled(a, b, IM_COL32(10, 9, 8, 225));
        draw_list->AddRect(a, b, over ? IM_COL32(255, 246, 214, 255) : IM_COL32(214, 204, 176, 255), 0.f, 0, std::max(1.f, 1.5f * k));
        if (shown) {
            const ImVec2 tick[3] = {P(x + 3.f, y + 8.f), P(x + 6.5f, y + 11.5f), P(x + 12.f, y + 3.5f)};
            draw_list->AddPolyline(tick, 3, IM_COL32(246, 242, 230, 255), 0, std::max(1.5f, 2.f * k));
        }
        if (over && !drag.active) {
            Tooltip([what, shown] { ImGui::Text("%s is %s. Click to %s it.", what, shown ? "shown" : "hidden", shown ? "hide" : "show"); });
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                drag = {};
                const auto wanted = shown ? GW::EquipmentStatus::AlwaysHide : GW::EquipmentStatus::AlwaysShow;
                GW::GameThread::Enqueue([type, wanted] { GW::Items::SetEquipmentVisibility(type, wanted); });
            }
        }
    };

    // ---- what is worn: the armour down the column ----
    struct Piece {
        const char* label;
        GW::Constants::ItemType type;
        const char* ghost; // the faint shape shown while the place is empty
    };
    constexpr Piece armour[5] = {{"Head", GW::Constants::ItemType::Headpiece, "ghost_head.png"}, {"Chest", GW::Constants::ItemType::Chestpiece, "ghost_chest.png"}, {"Hands", GW::Constants::ItemType::Gloves, "ghost_hands.png"}, {"Legs", GW::Constants::ItemType::Leggings, "ghost_legs.png"}, {"Feet", GW::Constants::ItemType::Boots, "ghost_feet.png"}};
    const auto waiting_upgrade = holding_rune.load() ? 0u : upgrade_pending.load();
    for (int i = 0; i < 5; i++) {
        const auto worn = FirstOfType(equipped, armour[i].type);
        const float y = 150.f + 59.f * static_cast<float>(i);
        const auto piece = worn_slot(438.f, y, 54.f, worn, waiting_upgrade && worn, armour[i].label, Spot{Spot::Equipment, i, 0}, nullptr, armour[i].ghost);
        if (waiting_upgrade && worn && piece.clicked) {
            GiveUpgradeTo(waiting_upgrade, ARMOUR_SLOT_HASH[i], upgrade_mode.load());
            upgrade_pending.store(0);
        }
        if (i == 0 && !is_hero) {
            show_box(475.f, y + 3.f, GW::EquipmentType::Helm, "The headpiece");
        }
    }

    // ---- the weapon sets under the armour, two to a column; a hero has one pair ----
    GW::Item* worn_weapon = nullptr;
    GW::Item* worn_offhand = nullptr;
    if (equipped) {
        for (const auto item : equipped->items) {
            if (item && IsWeaponOrOffhand(item)) {
                (IsOffhand(item) ? worn_offhand : worn_weapon) = item;
            }
        }
    }
    const auto set_weapon = [&](const int set) { return is_hero && set == 0 && !inventory->weapon_sets[0].weapon ? worn_weapon : inventory->weapon_sets[set].weapon; };
    const auto set_offhand = [&](const int set) { return is_hero && set == 0 && !inventory->weapon_sets[0].offhand ? worn_offhand : inventory->weapon_sets[set].offhand; };
    constexpr const char* weapon_labels[4] = {"Weapon set 1: weapon", "Weapon set 2: weapon", "Weapon set 3: weapon", "Weapon set 4: weapon"};
    constexpr const char* offhand_labels[4] = {"Weapon set 1: offhand or shield", "Weapon set 2: offhand or shield", "Weapon set 3: offhand or shield", "Weapon set 4: offhand or shield"};
    constexpr const char* numerals[4] = {"I", "II", "III", "IV"};
    for (int set = 0; set < (is_hero ? 1 : 4); set++) {
        const bool active = !is_hero && inventory->active_weapon_set == static_cast<uint32_t>(set);
        const float x = set < 2 ? 438.f : 501.f;
        const float y = set % 2 == 0 ? 500.f : 645.f;
        const auto held = set_weapon(set);
        const auto offhand_item = set_offhand(set);
        const bool offhand_unused = held && offhand_item && IsTwoHanded(held);
        const auto weapon = worn_slot(x, y, 54.f, held, waiting_upgrade && held, weapon_labels[set], Spot{Spot::WeaponSet, set, 0}, nullptr, "ghost_weapon.png");
        const auto offhand = worn_slot(x + 5.f, y + 58.f, 44.f, offhand_item, waiting_upgrade && offhand_item, offhand_labels[set], Spot{Spot::WeaponSet, set, 1}, offhand_unused ? "Not in use: a two-handed weapon takes both hands." : nullptr, "ghost_shield.png");
        if (active) {
            draw_list->AddRect(P(x - 1.f, y - 1.f), P(x + 55.f, y + 55.f), IM_COL32(246, 206, 96, 255), 0.f, 0, std::max(1.5f, 2.f * k));
        }
        if (waiting_upgrade && upgrade_mode.load() == 0xC && ((weapon.clicked && held) || (offhand.clicked && offhand_item))) {
            Toast("Dyes go on armour.");
        }
        else if (waiting_upgrade && ((weapon.clicked && held) || (offhand.clicked && offhand_item))) {
            // the game's own window shows the weapons in hand, so those are the ones an upgrade can be given to from here
            if (is_hero || active) {
                GiveUpgradeTo(waiting_upgrade, weapon.clicked ? WEAPON_SLOT_HASH : OFFHAND_SLOT_HASH);
                upgrade_pending.store(0);
            }
            else {
                Toast("Make that weapon set the one in hand first.");
            }
        }
        if (offhand_unused) {
            draw_list->AddRectFilled(P(x + 5.f, y + 58.f), P(x + 49.f, y + 102.f), IM_COL32(8, 7, 6, 160));
            if (const auto sign = Art("disabled.png")) {
                draw_list->AddImage(sign, P(x + 15.f, y + 68.f), P(x + 39.f, y + 92.f), {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, 225));
            }
        }
        // a click on an empty place takes the set in hand; on an item it waits to see whether the item is being dragged
        if (!is_hero && !active && ((weapon.clicked && !inventory->weapon_sets[set].weapon) || (offhand.clicked && !inventory->weapon_sets[set].offhand))) {
            ActivateWeaponSet(set);
        }
        if (!is_hero) {
            // the set's number on a disc between its two places
            const auto centre = P(x + 27.f, y + 56.f);
            draw_list->AddCircleFilled(centre, 9.f * k, IM_COL32(40, 26, 16, 255));
            draw_list->AddCircleFilled(centre, 7.5f * k, active ? IM_COL32(240, 192, 140, 255) : IM_COL32(176, 140, 108, 255));
            const float wide = text_width(TextSizes::equipmentSet, numerals[set], bold);
            draw_list->AddText(bold, TextSizes::equipmentSet * k, {std::round(centre.x - wide * k / 2.f), std::round(centre.y - TextSizes::equipmentSet * 0.5f * k)}, IM_COL32(36, 20, 10, 255), numerals[set]);
        }
    }
    if (!is_hero) {
        // the arrows chasing each other between a column's two sets: the next set of the four into your hands
        for (const float x : {465.f, 528.f}) {
            const bool over = Over(P(x - 14.f, 605.f), P(x + 14.f, 643.f));
            const auto colour = over ? IM_COL32(255, 246, 214, 255) : IM_COL32(178, 172, 160, 255);
            if (const auto picture = Art("swap.png")) {
                draw_list->AddImage(picture, P(x - 13.f, 610.f), P(x + 13.f, 636.f), {0.f, 0.f}, {1.f, 1.f}, colour);
            }
            else {
                const auto centre = P(x, 624.f);
                const float radius = 9.f * k;
                const float thick = std::max(2.f, 3.f * k);
                for (const float turn : {0.f, 3.14159f}) {
                    draw_list->PathArcTo(centre, radius, turn + 0.35f, turn + 2.6f, 12);
                    draw_list->PathStroke(colour, 0, thick);
                    const ImVec2 tip{centre.x + std::cos(turn + 2.95f) * radius, centre.y + std::sin(turn + 2.95f) * radius};
                    const ImVec2 base{centre.x + std::cos(turn + 2.5f) * radius, centre.y + std::sin(turn + 2.5f) * radius};
                    const ImVec2 across{(base.x - centre.x) / radius * 4.f * k, (base.y - centre.y) / radius * 4.f * k};
                    draw_list->AddTriangleFilled(tip, {base.x + across.x, base.y + across.y}, {base.x - across.x, base.y - across.y}, colour);
                }
            }
            if (over && !drag.active) {
                Tooltip([] { ImGui::TextUnformatted("Next weapon set"); });
                if (clicked()) {
                    ActivateWeaponSet(static_cast<int>((inventory->active_weapon_set + 1) % 4));
                }
            }
        }
    }

    // ---- who it is, and how they fare ----
    const auto agent = GW::Agents::GetAgentByID(agent_id);
    auto living = agent ? agent->GetAsAgentLiving() : nullptr;
    // a hero the game has not got on the map has no agent to read: what the party list says stands in for it
    static GW::AgentLiving stand_in{};
    bool stood_in = false;
    if (!living) {
        if (const auto party = GW::PartyMgr::GetPartyInfo()) {
            for (const auto& hero : party->heroes) {
                if (hero.agent_id != agent_id) {
                    continue;
                }
                stand_in = {};
                stand_in.agent_id = agent_id;
                stand_in.level = static_cast<uint8_t>(hero.level);
                if (const auto info = GW::PartyMgr::GetHeroInfo(hero.hero_id)) {
                    stand_in.primary = static_cast<GW::Constants::ProfessionByte>(info->primary);
                    stand_in.secondary = static_cast<GW::Constants::ProfessionByte>(info->secondary);
                    if (!stand_in.level) {
                        stand_in.level = static_cast<uint8_t>(info->level);
                    }
                }
                living = &stand_in;
                stood_in = true;
                break;
            }
        }
    }
    if (living) {
        std::string name;
        if (living->login_number != 0) {
            if (const auto player = GW::PlayerMgr::GetPlayerByID(living->login_number)) {
                name = Decoded(player->name_enc);
            }
        }
        else {
            name = Decoded(GW::Agents::GetAgentEncName(living->agent_id));
        }
        static const char* const professions[] = {"", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
        const auto profession_name = [](const uint32_t id) { return id < std::size(professions) ? professions[id] : ""; };
        const auto primary = static_cast<uint32_t>(living->primary);
        const auto secondary = static_cast<uint32_t>(living->secondary);
        const float HEADING = TextSizes::equipmentHeading;
        const auto shown_name = name.empty() ? std::string("...") : name;
        text(883.f, 149.f, std::min(HEADING, HEADING * 204.f / std::max(1.f, text_width(HEADING, shown_name))), CREAM, shown_name);
        text(883.f, 169.f, HEADING, IM_COL32(222, 214, 196, 255), std::format("Level {} {}", static_cast<unsigned>(living->level), profession_name(primary)));
        if (secondary) {
            text(883.f, 189.f, HEADING, IM_COL32(214, 160, 150, 255), std::format("Secondary: {}", profession_name(secondary)));
        }
        float icon_x = 884.f;
        for (const auto profession : {primary, secondary}) {
            if (!profession) {
                continue;
            }
            if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(profession)); icon && *icon) {
                draw_list->AddImage(*icon, P(icon_x, 213.f), P(icon_x + 24.f, 237.f));
            }
            icon_x += 28.f;
        }

        // the armour of every piece worn, with what runes and insignias add, and a shield's
        Conditions context;
        context.health = stood_in ? 1.f : std::clamp(living->hp, 0.f, 1.f);
        // The game keeps each one's attributes in a table by the attribute's number. What an entry says of itself is not to
        // be gone by: it can be left over from before points were moved. A level beyond any bonus is a mark for "none".
        struct Ranked {
            const GW::AttributeInfo* info;
            uint32_t own;
            uint32_t level;
        };
        std::vector<Ranked> ranked;
        if (const auto attributes = GW::PartyMgr::GetAgentAttributes(agent_id)) {
            for (uint32_t index = 0; index < std::size(GW::PartyAttribute{}.attribute); index++) {
                const auto& attribute = attributes[index];
                const auto own = attribute.level_base > 24 ? 0u : attribute.level_base;
                const auto level = attribute.level > 24 ? own : attribute.level;
                if (!level) {
                    continue;
                }
                if (const auto info = GW::SkillbarMgr::GetAttributeConstantData(static_cast<GW::Constants::Attribute>(index))) {
                    ranked.push_back({info, own, level});
                    context.ranks.emplace_back(Lower(AttributeName(info->name_id)), level);
                }
            }
            // diagnostic: what the game holds for them, whenever it changes, to check the list against its own
            static std::map<uint32_t, size_t> seen;
            static int told = 0;
            std::string held;
            for (uint32_t index = 0; index < std::size(GW::PartyAttribute{}.attribute); index++) {
                const auto& attribute = attributes[index];
                if ((attribute.level_base && attribute.level_base <= 24) || (attribute.level && attribute.level <= 24)) {
                    held += std::format(" [{} id {} base {} level {} back {} next {}]", index, static_cast<uint32_t>(attribute.id), attribute.level_base, attribute.level, attribute.decrement_points, attribute.increment_points);
                }
            }
            if (const auto hash = std::hash<std::string>{}(held); told < 40 && seen[agent_id] != hash) {
                seen[agent_id] = hash;
                told++;
                size_t entries = 0;
                if (const auto world = GW::GetWorldContext()) {
                    for (const auto& entry : world->attributes) {
                        entries += entry.agent_id == agent_id;
                    }
                }
                Log::Log("attributes: agent %u, %zu entries:%s", agent_id, entries, held.c_str());
            }
        }
        std::map<std::string, int> against;
        int armour_total = 0;
        const int level_now = static_cast<int>(living->level);
        if (equipped) {
            for (const auto item : equipped->items) {
                if (item && (item->type == GW::Constants::ItemType::Headpiece || item->type == GW::Constants::ItemType::Chestpiece || item->type == GW::Constants::ItemType::Gloves || item->type == GW::Constants::ItemType::Leggings || item->type == GW::Constants::ItemType::Boots)) {
                    armour_total += ArmourOf(item, level_now, context, &against);
                }
            }
        }
        {
            const auto set_offhand_item = inventory->weapon_sets[std::min<uint32_t>(inventory->active_weapon_set, 3u)].offhand;
            const auto carried = set_offhand_item ? set_offhand_item : worn_offhand;
            if (carried && carried->type == GW::Constants::ItemType::Shield) {
                armour_total += ArmourOf(carried, level_now, context, &against);
            }
        }
        const auto max_hp = GameData::MaxHp(living);
        // Fall back to base energy and equipment bonuses when the game omits maximum energy.
        uint32_t energy_estimate = 0;
        if (!living->max_energy) {
            int bonus = 20;
            if (equipped) {
                for (const auto item : equipped->items) {
                    if (item) {
                        bonus += EnergyOf(item, context);
                    }
                }
            }
            energy_estimate = static_cast<uint32_t>(std::max(bonus, 0));
        }
        std::string armour_note = "Armour: all pieces, runes and insignias.";
        for (const auto& [kind, amount] : against) {
            armour_note += std::format("\n+{} against {}", amount, kind);
        }

        // "Attributes" on its black brush stroke, the figures on a darker panel under it, and a stroke of ink to end it
        draw_list->AddRectFilled(P(882.f, 260.f), P(1085.f, 552.f), IM_COL32(8, 9, 11, 158));
        if (const auto stroke = Art("brush_blob.png")) {
            draw_list->AddImage(stroke, P(874.f, 546.f), P(1087.f, 558.f));
        }
        if (const auto brush = Art("header_brush.png")) {
            draw_list->AddImage(brush, P(876.f, 224.f), P(1084.f, 263.f));
        }
        text(893.f, 235.f, TextSizes::inventoryHead, CREAM, "Attributes");

        const auto row_tip = [&](const float x, const float y, const float wide, const std::string& words) {
            if (Over(P(x, y - 13.f), P(x + wide, y + 13.f)) && !drag.active) {
                Tooltip([&words] { ImGui::TextUnformatted(words.c_str()); });
            }
        };
        const auto stat = [&](const float x, const float y, const char* picture, const ImU32 tint, const std::string& value, const std::string& tip) {
            if (const auto icon = Textures::FromAsset(picture); icon && *icon) {
                draw_list->AddImage(*icon, P(x - 14.f, y - 14.f), P(x + 14.f, y + 14.f), {0.f, 0.f}, {1.f, 1.f}, tint);
            }
            text(x + 19.f, y - 10.f, TextSizes::equipmentStat, CREAM, value);
            row_tip(x - 14.f, y, 90.f, tip);
        };
        stat(902.f, 282.f, "gw2/inventory/stat_health.png", IM_COL32_WHITE, max_hp ? std::to_string(max_hp) : (stood_in ? std::string("-") : std::format("{:.0f}%", living->hp * 100.f)), max_hp ? "Maximum health" : "Health");
        stat(994.f, 282.f, "gw2/inventory/stat_energy.png", IM_COL32_WHITE, living->max_energy ? std::to_string(living->max_energy) : (energy_estimate ? std::format("{}*", energy_estimate) : std::string("-")),
             living->max_energy ? "Maximum energy" : "Maximum energy (estimated from base energy and equipment)");
        stat(902.f, 316.f, "gw2/inventory/attr_armor.png", IM_COL32_WHITE, std::to_string(armour_total), armour_note);

        // the attributes: the profession's mark, the rank (green where something adds to it) and the name. Every one that
        // has a rank, whosever profession it belongs to: the game's own list does the same.
        const float step = std::min(31.f, ranked.size() > 1 ? 192.f / static_cast<float>(ranked.size() - 1) : 31.f);
        float row_y = 350.f;
        for (const auto& [info, own, level] : ranked) {
            const auto& attribute_name = AttributeName(info->name_id);
            if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(info->profession_id)); icon && *icon) {
                draw_list->AddImage(*icon, P(891.f, row_y - 11.f), P(913.f, row_y + 11.f));
            }
            const auto colour = level > own ? IM_COL32(128, 224, 108, 255) : level < own ? IM_COL32(240, 118, 108, 255) : CREAM;
            text(919.f, row_y - 10.f, TextSizes::equipmentStat, colour, std::to_string(level));
            const std::string shown = attribute_name.empty() ? std::string("...") : attribute_name;
            // a long name is set a little smaller, to stay inside the panel
            const float size = std::min(TextSizes::equipmentLabel, TextSizes::equipmentLabel * 134.f / std::max(1.f, text_width(TextSizes::equipmentLabel, shown)));
            text(947.f, row_y - 9.f, size, IM_COL32(208, 200, 182, 255), shown);
            row_tip(890.f, row_y, 195.f, level == own ? std::format("{}: {}", shown, level) : std::format("{}: {} ({} of your own)", shown, level, own));
            row_y += step;
        }
    }

    // ---- where Guild Wars 2 has its trinkets: the bags you carry, then the costume and the pet ----
    constexpr const char* bag_labels[4] = {"Belt pouch", "Bag 1", "Bag 2", "Equipment pack"};
    for (int i = 0; i < (is_hero ? 0 : 4); i++) {
        const auto item = ItemOfBag(BagByIndex(player_inventory, i + 1));
        worn_slot(886.f + 49.f * static_cast<float>(i), 565.f, 44.f, item, item && HoldingRuneFits(i + 1),
                  bag_labels[i], Spot{Spot::BagEquipment, i + 1, 0}, "Right-click to manage bags.", "ghost_bag.png");
    }
    if (!is_hero) {
        worn_slot(911.f, 614.f, 44.f, FirstOfType(equipped, GW::Constants::ItemType::Costume), false, "Costume", Spot{Spot::Equipment, 10, 0}, nullptr, "ghost_costume_body.png");
        show_box(939.f, 616.f, GW::EquipmentType::CostumeBody, "The costume");
        worn_slot(960.f, 614.f, 44.f, FirstOfType(equipped, GW::Constants::ItemType::Costume_Headpiece), false, "Costume headpiece", Spot{Spot::Equipment, 11, 0}, nullptr, "ghost_costume_head.png");
        show_box(988.f, 616.f, GW::EquipmentType::CostumeHeadpiece, "The costume's headpiece");
    }
    if (const auto pet = GW::PartyMgr::GetPetInfo(agent_id); pet && pet->agent_id) {
        const auto a = P(1009.f, 614.f);
        const auto b = P(1053.f, 658.f);
        draw_list->AddRectFilled(a, b, IM_COL32(9, 8, 8, 235));
        const auto pet_name = Decoded(GW::Agents::GetAgentEncName(pet->agent_id));
        if (const auto portrait = pet_name.empty() ? nullptr : UnitFrames::PetPortrait(pet_name); portrait && *portrait) {
            draw_list->AddImage(*portrait, {a.x + 2.f, a.y + 2.f}, {b.x - 2.f, b.y - 2.f});
        }
        draw_list->AddRect(a, b, IM_COL32(150, 140, 120, 255));
        if (Over(a, b) && !drag.active && !pet_name.empty()) {
            Tooltip([&pet_name] { ImGui::TextUnformatted(pet_name.c_str()); });
        }
    }
    draw_picker();
    over_covered = {};

    KitPrompt(font, k, min, max, 92.f);
    DestroyPrompt(font, k, min, max, 140.f);
    // an upgrade is waiting for a piece: say so, with a way out
    if (waiting_upgrade) {
        const auto upgrade = GW::Items::GetItemById(waiting_upgrade);
        if (!upgrade) {
            upgrade_pending.store(0);
        }
        else {
            const auto size = TextSizes::inventoryDialog * k * Fonts::HudScale();
            const auto& upgrade_name = Decoded(upgrade->complete_name_enc);
            const std::string words = upgrade_mode.load() == 0xC ? "Click the piece of armour to dye with " + (upgrade_name.empty() ? std::string("the dye") : upgrade_name) : "Click the piece to give " + (upgrade_name.empty() ? std::string("the upgrade") : upgrade_name) + " to";
            const auto words_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, words.c_str()).x;
            const auto cancel_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, "Cancel").x + 16.f * k;
            const auto pad = 10.f * k;
            const auto total = words_width + pad * 3.f + cancel_width;
            const ImVec2 box_min{std::round((min.x + max.x) / 2.f - total / 2.f), std::round(max.y - 92.f * k)};
            const ImVec2 box_max{std::round((min.x + max.x) / 2.f + total / 2.f), std::round(max.y - 92.f * k + size + pad * 1.4f)};
            draw_list->AddRectFilled(box_min, box_max, IM_COL32(30, 28, 22, 248));
            draw_list->AddRect(box_min, box_max, GOLD);
            draw_list->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.7f}, CREAM, words.c_str());
            const ImVec2 cancel_min{box_max.x - cancel_width - pad * 0.5f, box_min.y + pad * 0.35f};
            const ImVec2 cancel_max{box_max.x - pad * 0.5f, box_max.y - pad * 0.35f};
            const bool over_cancel = Over(cancel_min, cancel_max);
            draw_list->AddRectFilled(cancel_min, cancel_max, over_cancel ? IM_COL32(86, 72, 46, 255) : IM_COL32(54, 46, 32, 255));
            draw_list->AddRect(cancel_min, cancel_max, IM_COL32(236, 208, 140, 200));
            draw_list->AddText(font, size, {cancel_min.x + 8.f * k, cancel_min.y + (cancel_max.y - cancel_min.y - size) / 2.f}, CREAM, "Cancel");
            if (over_cancel && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                upgrade_pending.store(0);
            }
        }
    }

    // a notice, along the bottom of the window where it can be read in full
    if (GetTickCount64() < toast_until) {
        const auto size = TextSizes::inventoryDialog * k * Fonts::HudScale();
        const auto words_width = font->CalcTextSizeA(size, FLT_MAX, 0.f, toast.c_str()).x;
        const auto pad = 10.f * k;
        const ImVec2 box_min{std::round((min.x + max.x) / 2.f - words_width / 2.f - pad), std::round(max.y - 46.f * k)};
        const ImVec2 box_max{std::round((min.x + max.x) / 2.f + words_width / 2.f + pad), std::round(max.y - 46.f * k + size + 2.f * pad * 0.6f)};
        draw_list->AddRectFilled(box_min, box_max, IM_COL32(52, 20, 14, 245));
        draw_list->AddRect(box_min, box_max, IM_COL32(220, 130, 70, 255));
        draw_list->AddText(font, size, {box_min.x + pad, box_min.y + pad * 0.6f}, IM_COL32(255, 214, 180, 255), toast.c_str());
    }

    finish_agent = agent_id;
    finish_player = player_inventory;
    finish_worn = inventory;
    finish_set = inventory->active_weapon_set;
    finish_pending = true;
}

void InventoryWindow::DrawPage()
{
    using namespace GwUi;
    BeginCard("Inventory window", ICON_FA_BOX_OPEN);
    Toggle("Use Companion vendor", &options.vendor_window, "Shop with inventory tooltips. Use the vendor's window icon to return to the game's shop for this visit.");
    Toggle("Replace the game's inventory window", &options.visible, "Draws a window of its own over the game's, in the manner of Guild Wars 2's Hero window. The game's window stays open underneath, which is where the character is drawn.");
    Toggle("Replace the game's Bags window (B) with one window", &options.bags_window, "Shows all bags together. Right-click a bag icon for bag actions. Move the window by its header.");
    Toggle("Replace the game's Vault Box with one window", &options.bank_window, "All the panes of the vault in one scrolling window, with a search box: names, stats, kinds (trophy, sword), rarity (gold, purple) and salvage materials. Double-click an item to send it to the bags; drag items between the vault and the bags. The game's Vault Box stays open underneath.");
    Toggle("Drag it by its title bar", &options.drag_band, "The dotted strip in the title bar moves the window: it is the game's own title bar, lying under ours.");
    Toggle("Double-click an upgrade: choose the piece in this window", &options.try_upgrades, "Double-click a rune, insignia or inscription in the bags, then click the armour piece or weapon to give it to. The game then asks you to confirm in its own window, as it does when you do this in the game's bags.");
    Toggle("Keep the game's Bags window closed", &options.hide_bags, "The game opens its bags in a window of their own (B), which would show around this one. Closing it while this window is up leaves the bags in the grid here; it comes back afterwards if it was open.");
    {
        const auto bags = GW::UI::GetWindowPosition(GW::UI::WindowID_InventoryBags);
        ImGui::TextDisabled("Game's Bags window: %s (state 0x%x)", !bags ? "not found" : bags->visible() ? "open" : "closed", bags ? static_cast<unsigned>(bags->state) : 0u);
    }
    EndCard();
    BeginCard("Hero party", ICON_FA_USERS);
    Toggle("Restore heroes after travel", &options.restore_travel_heroes, "Remembers heroes lost to a smaller party limit in this session. When the party limit increases, fills free slots in an outpost if you lead the same group.");
    EndCard();
    WindowLooks::Card("Hero window: Equipment", options.equipment_look, &options.window_size, 0.7f, 1.6f, "1 is the size of the Guild Wars 2 window it copies, on a 1440p screen. Shared by all pages of the Hero window.");
    WindowLooks::Card("Bags window", options.bags_look, &options.bags_size, 0.7f, 1.5f, "On top of the size of the game's interface. Drag its corner to change how many places it shows.");
    WindowLooks::Card("Vault window", options.vault_look, &options.vault_size, 1.f, 1.5f, "On top of the size of the game's interface. Drag its corner to make it wider or taller.");
}

float& InventoryWindow::WindowSize()
{
    return options.window_size;
}
