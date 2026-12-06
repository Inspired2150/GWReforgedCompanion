#include "../core/Common.h"

#include <cwctype>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include "../core/EncString.h"
#include "../core/Input.h"
#include "../core/Settings.h"
#include "../core/Timer.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ItemTools.h"

namespace {
    ItemTools::Options options;

    // ---- the game's encoded text ----
    // An item's description is an encoded string. Extra lines are added by appending encoded pieces to it.

    constexpr wchar_t kSeparator = 0x2;

    std::wstring Literal(const std::wstring_view text)
    {
        std::wstring out;
        out += static_cast<wchar_t>(0x108);
        out += static_cast<wchar_t>(0x107);
        out += text;
        out += static_cast<wchar_t>(0x1);
        return out;
    }

    std::wstring NewLine()
    {
        std::wstring out;
        out += kSeparator;
        out += static_cast<wchar_t>(0x102);
        out += kSeparator;
        return out;
    }

    std::wstring Coloured(const std::wstring& body, const ImU32 color)
    {
        wchar_t tag[32];
        swprintf(tag, std::size(tag), L"<c=#%02X%02X%02X>", color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
        return Literal(tag) + kSeparator + body + kSeparator + Literal(L"</c>");
    }

    void AppendSection(std::wstring& description, const std::wstring& section)
    {
        if (!description.empty()) {
            description += kSeparator;
        }
        description += Literal(L"<brx>");
        description += kSeparator;
        description += section;
    }

    // The encoded names of the salvage materials (from GWToolbox++'s EncStrings)
    namespace Mat {
        const wchar_t* const Bone = L"\x22D0\xBEB5\xC462\x64B5";
        const wchar_t* const IronIngot = L"\x22EB\xC6B0\xBD46\x2DAD";
        const wchar_t* const TannedHideSquare = L"\x22E3\xD3A9\xC22C\x285A";
        const wchar_t* const Scale = L"\x22F0\x832C\xD6A3\x1382";
        const wchar_t* const ChitinFragment = L"\x22F1\x9156\x8692\x497D";
        const wchar_t* const BoltofCloth = L"\x22D4\x888E\x9089\x6EC8";
        const wchar_t* const WoodPlank = L"\x22E8\xE46D\x8FE4\x5F8B";
        const wchar_t* const GraniteSlab = L"\x22F2\xA623\xFAE8\xE5A";
        const wchar_t* const PileofGlitteringDust = L"\x22D8\xA4A4\xED0D\x4304";
        const wchar_t* const PlantFiber = L"\x22DD\xAC69\xDEA5\x73C5";
        const wchar_t* const Feather = L"\x22DC\x8209\xAD29\xBBD";
        const wchar_t* const FurSquare = L"\x22E4\xE5F4\xBBEF\x5A25";
        const wchar_t* const BoltofLinen = L"\x22D5\x8371\x8ED5\x56B4";
        const wchar_t* const BoltofDamask = L"\x22D6\xF04C\xF1E5\x5699";
        const wchar_t* const BoltofSilk = L"\x22D7\xFD2A\xC85B\x58B3";
        const wchar_t* const GlobofEctoplasm = L"\x22D9\xE7B8\xE9DD\x2322";
        const wchar_t* const SteelIngot = L"\x22EC\xF12D\x87A7\x6460";
        const wchar_t* const DeldrimorSteelIngot = L"\x22ED\xB873\x85A4\x74B";
        const wchar_t* const MonstrousClaw = L"\x22D2\xCDC6\xEFC8\x3C99";
        const wchar_t* const MonstrousEye = L"\x22DA\x9059\xD163\x2187";
        const wchar_t* const MonstrousFang = L"\x22DB\x8DCE\xC3FA\x4A26";
        const wchar_t* const Ruby = L"\x22E0\x93CC\x939C\x5286";
        const wchar_t* const Sapphire = L"\x22E1\xB785\x866C\x34F6";
        const wchar_t* const Diamond = L"\x22DE\xBB93\xABD4\x5439";
        const wchar_t* const OnyxGemstone = L"\x22DF\xD425\xC093\x1CF4";
        const wchar_t* const LumpofCharcoal = L"\x22D1\xDE2A\xED03\x2625";
        const wchar_t* const ObsidianShard = L"\x22EA\xFDA9\xDE53\x2D16";
        const wchar_t* const TemperedGlassVial = L"\x22E2\xCE9B\x8771\x7DC7";
        const wchar_t* const LeatherSquare = L"\x22E5\x9758\xC5DD\x727";
        const wchar_t* const ElonianLeatherSquare = L"\x22E6\xE8F4\xA898\x75CB";
        const wchar_t* const VialofInk = L"\x22E7\xC1DA\xF2C1\x452A";
        const wchar_t* const RollofParchment = L"\x22EE\xF65A\x86E6\x1C6C";
        const wchar_t* const RollofVellum = L"\x22EF\xC588\x861D\x5BD3";
        const wchar_t* const SpiritwoodPlank = L"\x22F3\xA11C\xC924\x5E15";
        const wchar_t* const AmberChunk = L"\x55D0\xF8B7\xB108\x6018";
        const wchar_t* const JadeiteShard = L"\x55D1\xD189\x845A\x7164";
    } // namespace Mat

    const wchar_t* MaterialName(const GW::Constants::MaterialSlot slot)
    {
        using namespace GW::Constants;
        switch (slot) {
            case MaterialSlot::Bone: return Mat::Bone;
            case MaterialSlot::IronIngot: return Mat::IronIngot;
            case MaterialSlot::TannedHideSquare: return Mat::TannedHideSquare;
            case MaterialSlot::Scale: return Mat::Scale;
            case MaterialSlot::ChitinFragment: return Mat::ChitinFragment;
            case MaterialSlot::BoltofCloth: return Mat::BoltofCloth;
            case MaterialSlot::WoodPlank: return Mat::WoodPlank;
            case MaterialSlot::GraniteSlab: return Mat::GraniteSlab;
            case MaterialSlot::PileofGlitteringDust: return Mat::PileofGlitteringDust;
            case MaterialSlot::PlantFiber: return Mat::PlantFiber;
            case MaterialSlot::Feather: return Mat::Feather;
            case MaterialSlot::FurSquare: return Mat::FurSquare;
            case MaterialSlot::BoltofLinen: return Mat::BoltofLinen;
            case MaterialSlot::BoltofDamask: return Mat::BoltofDamask;
            case MaterialSlot::BoltofSilk: return Mat::BoltofSilk;
            case MaterialSlot::GlobofEctoplasm: return Mat::GlobofEctoplasm;
            case MaterialSlot::SteelIngot: return Mat::SteelIngot;
            case MaterialSlot::DeldrimorSteelIngot: return Mat::DeldrimorSteelIngot;
            case MaterialSlot::MonstrousClaw: return Mat::MonstrousClaw;
            case MaterialSlot::MonstrousEye: return Mat::MonstrousEye;
            case MaterialSlot::MonstrousFang: return Mat::MonstrousFang;
            case MaterialSlot::Ruby: return Mat::Ruby;
            case MaterialSlot::Sapphire: return Mat::Sapphire;
            case MaterialSlot::Diamond: return Mat::Diamond;
            case MaterialSlot::OnyxGemstone: return Mat::OnyxGemstone;
            case MaterialSlot::LumpofCharcoal: return Mat::LumpofCharcoal;
            case MaterialSlot::ObsidianShard: return Mat::ObsidianShard;
            case MaterialSlot::TemperedGlassVial: return Mat::TemperedGlassVial;
            case MaterialSlot::LeatherSquare: return Mat::LeatherSquare;
            case MaterialSlot::ElonianLeatherSquare: return Mat::ElonianLeatherSquare;
            case MaterialSlot::VialofInk: return Mat::VialofInk;
            case MaterialSlot::RollofParchment: return Mat::RollofParchment;
            case MaterialSlot::RollofVellum: return Mat::RollofVellum;
            case MaterialSlot::SpiritwoodPlank: return Mat::SpiritwoodPlank;
            case MaterialSlot::AmberChunk: return Mat::AmberChunk;
            case MaterialSlot::JadeiteShard: return Mat::JadeiteShard;
            default: return nullptr;
        }
    }

    // ---- what an item is ----

    bool IsUsable(const GW::Item* item) { return (item->interaction & 0x1000000) != 0; }
    bool IsGreen(const GW::Item* item) { return (item->interaction & 0x10) != 0; }
    bool IsGold(const GW::Item* item) { return (item->interaction & 0x20000) != 0; }
    bool IsPurple(const GW::Item* item) { return (item->interaction & 0x400000) != 0; }
    bool IsBlue(const GW::Item* item) { return item->single_item_name && item->single_item_name[0] == 0xA3F; }
    bool IsIdentified(const GW::Item* item) { return (item->interaction & 1) != 0; }

    bool IsWeapon(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        switch (item->type) {
            case ItemType::Axe:
            case ItemType::Sword:
            case ItemType::Shield:
            case ItemType::Scythe:
            case ItemType::Bow:
            case ItemType::Wand:
            case ItemType::Staff:
            case ItemType::Offhand:
            case ItemType::Daggers:
            case ItemType::Hammer:
            case ItemType::Spear:
                return true;
            default:
                return false;
        }
    }

    bool IsArmor(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        switch (item->type) {
            case ItemType::Headpiece:
            case ItemType::Chestpiece:
            case ItemType::Leggings:
            case ItemType::Boots:
            case ItemType::Gloves:
                return true;
            default:
                return false;
        }
    }

    bool IsTome(const GW::Item* item)
    {
        uint32_t use = 0;
        for (uint32_t i = 0; item->mod_struct && i < item->mod_struct_size; i++) {
            if (item->mod_struct[i].identifier() == 0x2788) {
                use = item->mod_struct[i].arg();
                break;
            }
        }
        return use > 15 && use < 36;
    }

    bool IsSalvagable(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        if (!GW::Items::GetItemFormula(item) || IsUsable(item) || IsGreen(item)) {
            return false;
        }
        switch (item->type) {
            case ItemType::Trophy:
                return !IsBlue(item) && !IsPurple(item) && !IsGold(item) && item->info_string && item->is_material_salvageable;
            case ItemType::Salvage:
            case ItemType::CC_Shards:
                return true;
            case ItemType::Materials_Zcoins:
                return item->is_material_salvageable != 0;
            default:
                break;
        }
        return IsWeapon(item) || IsArmor(item);
    }

    bool IsUnidentifiedGold(const GW::Item* item)
    {
        return item && IsGold(item) && !IsIdentified(item) && (IsWeapon(item) || IsArmor(item));
    }

    bool IsInventoryItem(const GW::Item* item) { return item->bag && (item->bag->IsInventoryBag() || item->bag->bag_type == GW::Constants::BagType::Equipped); }
    bool IsStorageItem(const GW::Item* item) { return item->bag && (item->bag->IsStorageBag() || item->bag->IsMaterialStorage()); }

    bool IsSameItem(const GW::Item* a, const GW::Item* b)
    {
        return a && b && (!a->model_file_id || a->model_file_id == b->model_file_id) && (a->type != GW::Constants::ItemType::Dye || memcmp(&a->dye, &b->dye, sizeof(a->dye)) == 0) && a->name_enc && b->name_enc && wcscmp(a->name_enc, b->name_enc) == 0;
    }

    // ---- salvage materials ----

    void AppendSalvageInfo(const GW::Item* item, std::wstring& description)
    {
        if (!(item && item->name_enc && *item->name_enc && IsSalvagable(item))) {
            return;
        }
        const auto formula = GW::Items::GetItemFormula(item);
        if (!(formula && formula->material_cost_count)) {
            return;
        }
        std::vector<std::wstring> common;
        std::vector<std::wstring> rare;
        for (size_t i = 0; i < formula->material_cost_count; i++) {
            const auto slot = formula->material_cost_buffer[i].material;
            const auto name = MaterialName(slot);
            if (!name) {
                continue;
            }
            (slot > GW::Constants::MaterialSlot::Feather ? rare : common).push_back(name);
        }
        if (common.empty() && rare.empty()) {
            return;
        }
        const auto join = [](const std::vector<std::wstring>& names) {
            std::wstring out;
            const auto separator = std::wstring(1, kSeparator) + Literal(L", ") + kSeparator;
            for (size_t i = 0; i < names.size(); i++) {
                if (i) {
                    out += separator;
                }
                out += names[i];
            }
            return out;
        };
        std::wstring lines;
        if (!common.empty()) {
            lines += Literal(L"Common Materials: ") + kSeparator + join(common);
        }
        if (!rare.empty()) {
            if (!lines.empty()) {
                lines += NewLine();
            }
            lines += Literal(L"Rare Materials: ") + kSeparator + join(rare);
        }
        AppendSection(description, Coloured(lines, options.salvage_color.value));
    }

    // ---- which quest an item belongs to ----
    // A quest item's own tooltip does not say. The quest it belongs to is the one whose objectives mention it, either by
    // the same encoded name or, failing that, by the name as written out.

    struct QuestWords {
        std::wstring objectives_source;
        std::vector<std::unique_ptr<EncString>> parts;
    };
    std::map<uint32_t, std::unique_ptr<QuestWords>> quest_words;
    std::map<std::wstring, std::unique_ptr<EncString>> item_words;
    uint32_t wanted_refresh_item = 0;
    clock_t last_quest_request = 0;

    QuestWords& WordsFor(const GW::Quest& quest)
    {
        auto& slot = quest_words[static_cast<uint32_t>(quest.quest_id)];
        if (!slot) {
            slot = std::make_unique<QuestWords>();
        }
        if (quest.objectives && slot->objectives_source != quest.objectives) {
            slot->objectives_source = quest.objectives;
            slot->parts.clear();
            const wchar_t* current = quest.objectives;
            while (current) {
                const wchar_t* next = wcschr(current, 0x2);
                const auto length = next ? static_cast<size_t>(next - current) : wcslen(current);
                auto encoded = std::wstring(current, length);
                const auto content_start = encoded.find(0x10a);
                if (content_start == std::wstring::npos) {
                    break;
                }
                encoded = encoded.substr(content_start + 1, encoded.size() - content_start - 2);
                slot->parts.push_back(std::make_unique<EncString>(encoded.c_str()));
                current = next ? next + 1 : nullptr;
            }
        }
        return *slot;
    }

    std::wstring Lower(std::wstring text)
    {
        std::ranges::transform(text, text.begin(), [](const wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return text;
    }

    // The quests this item is for, as their encoded names. `ready` is false while text is still being decoded.
    std::vector<const wchar_t*> QuestsFor(const GW::Item* item, bool& ready)
    {
        ready = true;
        std::vector<const wchar_t*> found;
        const auto log = GW::QuestMgr::GetQuestLog();
        if (!log || !item->name_enc || wcslen(item->name_enc) < 3) {
            return found;
        }
        auto& words = item_words[item->name_enc];
        if (!words) {
            words = std::make_unique<EncString>(item->name_enc);
        }
        const auto item_name = Lower(words->wstring());
        if (item_name.empty()) {
            ready = false;
        }
        for (auto& quest : *log) {
            if (quest.IsCompleted() || !quest.name) {
                continue;
            }
            bool matches = false;
            if ((quest.objectives && wcsstr(quest.objectives, item->name_enc)) || (quest.description && wcsstr(quest.description, item->name_enc))) {
                matches = true;
            }
            else if (quest.objectives && !item_name.empty()) {
                auto& quest_text = WordsFor(quest);
                for (auto& part : quest_text.parts) {
                    const auto text = Lower(part->wstring());
                    if (text.empty()) {
                        ready = false;
                    }
                    else if (text.find(item_name) != std::wstring::npos) {
                        matches = true;
                        break;
                    }
                }
            }
            if (matches) {
                found.push_back(quest.name);
            }
        }
        return found;
    }

    void AppendQuestInfo(const GW::Item* item, std::wstring& description)
    {
        if (!item || item->type != GW::Constants::ItemType::Quest_Item) {
            return;
        }
        bool ready = true;
        const auto quests = QuestsFor(item, ready);
        if (!ready) {
            wanted_refresh_item = item->item_id; // asked again once the text has been decoded
        }
        if (quests.empty()) {
            return;
        }
        std::wstring lines;
        for (const auto* name : quests) {
            if (!lines.empty()) {
                lines += NewLine();
            }
            lines += Literal(L"Quest: ") + kSeparator + name;
        }
        AppendSection(description, Coloured(lines, options.quest_color.value));
    }

    // ---- the item description hook ----

    using GetItemDescriptionFn = void(__cdecl*)(uint32_t item_id, uint32_t flags, uint32_t quantity, uint32_t unknown, wchar_t** out_name, wchar_t** out_description);
    GetItemDescriptionFn description_function = nullptr;
    GetItemDescriptionFn description_original = nullptr;
    std::wstring built_description;

    void __cdecl OnGetItemDescription(const uint32_t item_id, const uint32_t flags, const uint32_t quantity, const uint32_t unknown, wchar_t** out_name, wchar_t** out_description)
    {
        GW::Hook::EnterHook();
        description_original(item_id, flags, quantity, unknown, out_name, out_description);
        if (out_description && (options.show_salvage_info || options.show_quest_info)) {
            if (*out_description != built_description.data()) {
                built_description.assign(*out_description ? *out_description : L"");
            }
            const auto item = GW::Items::GetItemById(item_id);
            if (item) {
                if (options.show_salvage_info) {
                    AppendSalvageInfo(item, built_description);
                }
                if (options.show_quest_info) {
                    AppendQuestInfo(item, built_description);
                }
            }
            if (!built_description.empty() && GW::UI::IsValidEncStr(built_description.data())) {
                *out_description = built_description.data();
            }
        }
        GW::Hook::LeaveHook();
    }

    // ---- moving items between your bags and storage ----

    struct PendingMove {
        uint32_t item_id;
        uint16_t quantity;
        clock_t started_at;
    };
    std::unordered_map<uint32_t, PendingMove> pending_moves;

    uint32_t SlotKey(const GW::Constants::Bag bag_id, const uint32_t slot) { return static_cast<uint32_t>(bag_id) << 16 | slot; }

    uint16_t PendingAmount(const GW::Constants::Bag bag_id, const uint32_t slot)
    {
        const auto found = pending_moves.find(SlotKey(bag_id, slot));
        if (found == pending_moves.end() || TIMER_DIFF(found->second.started_at) > 3000) {
            return 0;
        }
        return found->second.quantity;
    }

    GW::Item* PendingItem(const GW::Constants::Bag bag_id, const uint32_t slot)
    {
        const auto found = pending_moves.find(SlotKey(bag_id, slot));
        if (found == pending_moves.end() || TIMER_DIFF(found->second.started_at) > 3000) {
            return nullptr;
        }
        return GW::Items::GetItemById(found->second.item_id);
    }

    void SetPending(const GW::Constants::Bag bag_id, const uint32_t slot, const uint16_t quantity, const uint32_t item_id)
    {
        pending_moves[SlotKey(bag_id, slot)] = {item_id, static_cast<uint16_t>(PendingAmount(bag_id, slot) + quantity), TIMER_INIT()};
    }

    uint16_t MaxSlotSize(const GW::Bag* bag)
    {
        return bag && bag->bag_type == GW::Constants::BagType::MaterialStorage ? static_cast<uint16_t>(GW::Items::GetMaterialStorageStackSize()) : 250;
    }

    uint16_t MoveMaterialsToStorage(const GW::Item* item)
    {
        const auto material_slot = GW::Items::GetMaterialSlot(item);
        if (material_slot == GW::Constants::MaterialSlot::Count) {
            return 0;
        }
        const auto slot = static_cast<uint32_t>(material_slot);
        const auto pane = GW::Items::GetBag(GW::Constants::Bag::Material_Storage);
        uint16_t space = MaxSlotSize(pane);
        if (const auto* existing = GW::Items::GetItemBySlot(pane, slot + 1)) {
            space -= std::min<uint16_t>(space, existing->quantity);
        }
        space -= std::min<uint16_t>(space, PendingAmount(GW::Constants::Bag::Material_Storage, slot));
        const auto will_move = std::min<uint16_t>(item->quantity, space);
        if (will_move) {
            SetPending(GW::Constants::Bag::Material_Storage, slot, will_move, item->item_id);
            GW::Items::MoveItem(item, GW::Constants::Bag::Material_Storage, slot, will_move);
        }
        return will_move;
    }

    size_t FindSameItemInBag(const GW::Bag* bag, const GW::Item* item, const size_t start_slot = 0)
    {
        if (!bag) {
            return GW::Bag::npos;
        }
        const auto& items = bag->items;
        for (size_t i = start_slot; i < items.size(); i++) {
            if (!item) {
                if (items[i]) {
                    continue;
                }
                return i;
            }
            if (item != items[i] && IsSameItem(item, items[i])) {
                return i;
            }
        }
        return GW::Bag::npos;
    }

    uint16_t CompleteExistingStack(const GW::Item* item, const GW::Constants::Bag first, const GW::Constants::Bag last, const uint16_t quantity = 1000)
    {
        if (!item->GetIsStackable()) {
            return 0;
        }
        const auto to_move = std::min<uint16_t>(item->quantity, quantity);
        auto remaining = to_move;
        for (auto bag_id = first; bag_id <= last; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag) {
                continue;
            }
            const auto max_size = MaxSlotSize(bag);
            auto slot = FindSameItemInBag(bag, item);
            while (slot != GW::Bag::npos) {
                const GW::Item* there = bag->items[slot];
                if (there && there->quantity < max_size) {
                    const auto available = static_cast<uint16_t>(max_size - PendingAmount(bag_id, slot) - there->quantity);
                    const auto will_move = std::min<uint16_t>(available, remaining);
                    if (will_move > 0) {
                        GW::Items::MoveItem(item, there, will_move);
                        SetPending(bag_id, slot, will_move, item->item_id);
                        remaining -= will_move;
                    }
                    if (remaining == 0) {
                        return to_move;
                    }
                }
                slot = FindSameItemInBag(bag, item, slot + 1);
            }
        }
        return to_move - remaining;
    }

    uint16_t MoveToFirstEmptySlot(const GW::Item* item, const GW::Constants::Bag first, const GW::Constants::Bag last, uint16_t quantity = 1000)
    {
        quantity = std::min<uint16_t>(item->quantity, quantity);
        const auto stackable = item->GetIsStackable();
        for (auto bag_id = first; bag_id <= last; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag) {
                continue;
            }
            const auto max_size = MaxSlotSize(bag);
            auto slot = static_cast<size_t>(-1);
            while (true) {
                slot = FindSameItemInBag(bag, nullptr, slot + 1);
                if (slot == GW::Bag::npos || bag->items[slot] != nullptr) {
                    break;
                }
                const auto pending = PendingAmount(bag_id, slot);
                if (pending) {
                    if (!stackable || !IsSameItem(item, PendingItem(bag_id, slot))) {
                        continue;
                    }
                }
                const auto will_move = std::min<uint16_t>(quantity, static_cast<uint16_t>(max_size - pending));
                if (will_move > 0) {
                    SetPending(bag_id, slot, will_move, item->item_id);
                    GW::Items::MoveItem(item, bag, slot, will_move);
                    return will_move;
                }
            }
        }
        return 0;
    }

    uint16_t MoveItemToStorage(const GW::Item* item, const uint16_t quantity = 1000)
    {
        const auto to_move = std::min<uint16_t>(item->quantity, quantity);
        auto remaining = to_move;
        if (remaining && item->GetIsMaterial()) {
            remaining -= MoveMaterialsToStorage(item);
        }
        if (remaining) {
            remaining -= CompleteExistingStack(item, GW::Constants::Bag::Storage_1, GW::Constants::Bag::Storage_14, remaining);
        }
        while (remaining) {
            const auto moved = MoveToFirstEmptySlot(item, GW::Constants::Bag::Storage_1, GW::Constants::Bag::Storage_14, remaining);
            if (!moved) {
                break;
            }
            remaining -= moved;
        }
        return to_move - remaining;
    }

    uint16_t MoveItemToInventory(const GW::Item* item, const uint16_t quantity = 1000)
    {
        const auto to_move = std::min<uint16_t>(item->quantity, quantity);
        auto remaining = to_move;
        remaining -= CompleteExistingStack(item, GW::Constants::Bag::Backpack, GW::Constants::Bag::Bag_2, remaining);
        while (remaining) {
            const auto moved = MoveToFirstEmptySlot(item, GW::Constants::Bag::Backpack, GW::Constants::Bag::Bag_2, remaining);
            if (!moved) {
                break;
            }
            remaining -= moved;
        }
        return to_move - remaining;
    }

    std::vector<GW::Item*> FindItems(const GW::Constants::Bag first, const GW::Constants::Bag last, const std::function<bool(const GW::Item*)>& matches)
    {
        std::vector<GW::Item*> found;
        for (auto bag_id = first; bag_id <= last; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag) {
                continue;
            }
            for (auto* item : bag->items) {
                if (item && matches(item)) {
                    found.push_back(item);
                }
            }
        }
        return found;
    }

    std::vector<GW::Item*> InStorage(const std::function<bool(const GW::Item*)>& matches) { return FindItems(GW::Constants::Bag::Material_Storage, GW::Constants::Bag::Storage_14, matches); }
    std::vector<GW::Item*> InInventory(const std::function<bool(const GW::Item*)>& matches) { return FindItems(GW::Constants::Bag::Backpack, GW::Constants::Bag::Bag_2, matches); }

    void Store(const std::vector<GW::Item*>& items)
    {
        for (const auto* item : items) {
            MoveItemToStorage(item);
        }
        pending_moves.clear();
    }

    void Withdraw(const std::vector<GW::Item*>& items)
    {
        for (const auto* item : items) {
            MoveItemToInventory(item);
        }
        pending_moves.clear();
    }

    // ---- the right-click menu ----

    struct MenuItem {
        uint32_t item_id = 0;
        uint32_t slot = 0;
        GW::Constants::Bag bag = GW::Constants::Bag::None;
        EncString name;
        EncString single_name;
        EncString wiki_name;
        bool confirm_destroy = false;

        GW::Item* Get() const
        {
            if (!item_id || bag == GW::Constants::Bag::None) {
                return nullptr;
            }
            const auto item = GW::Items::GetItemBySlot(GW::Items::GetBag(bag), slot + 1);
            return item && item->item_id == item_id ? item : nullptr;
        }
    };
    MenuItem menu;
    bool open_menu = false;

    ImU32 RarityColor(const GW::Item* item)
    {
        if (IsGreen(item)) {
            return IM_COL32(96, 235, 96, 255);
        }
        if (IsPurple(item)) {
            return IM_COL32(190, 120, 255, 255);
        }
        if (IsGold(item)) {
            return IM_COL32(255, 204, 92, 255);
        }
        if (IsBlue(item)) {
            return IM_COL32(153, 191, 255, 255);
        }
        return IM_COL32(236, 232, 222, 255);
    }

    std::string WikiAddress(const std::string& name)
    {
        std::string text = name;
        if (const auto bracket = text.find('['); bracket != std::string::npos) {
            text.resize(bracket);
        }
        while (!text.empty() && (text.back() == ' ' || text.back() == '_')) {
            text.pop_back();
        }
        std::string out = "https://wiki.guildwars.com/wiki/";
        for (const unsigned char c : text) {
            if (c == ' ') {
                out += '_';
            }
            else if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '\'' || c == '(' || c == ')') {
                out += static_cast<char>(c);
            }
            else {
                char hex[4];
                snprintf(hex, sizeof(hex), "%%%02X", c);
                out += hex;
            }
        }
        return out;
    }

    void OpenWiki(const std::string& address)
    {
        auto* text = new std::string(address);
        GW::GameThread::Enqueue([text] {
            GW::UI::SendUIMessage(GW::UI::UIMessage::kOpenWikiUrl, const_cast<char*>(text->c_str()));
            delete text;
        });
    }

    // Runs on the game thread, where the game's item calls belong
    void OnGame(std::function<void()> work)
    {
        GW::GameThread::Enqueue(std::move(work));
    }

    void BeginMenu(const GW::Item* item)
    {
        menu.item_id = item->item_id;
        menu.slot = item->slot;
        menu.bag = item->bag ? item->bag->bag_id() : GW::Constants::Bag::None;
        menu.name.reset(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
        menu.single_name.reset(item->single_item_name);
        menu.wiki_name.reset(item->name_enc);
        menu.wiki_name.language(GW::Constants::Language::English);
        menu.confirm_destroy = false;
        open_menu = true;
    }

    bool MenuAllowed()
    {
        const auto type = GW::Map::GetInstanceType();
        if (type == GW::Constants::InstanceType::Outpost) {
            return options.menu_in_outpost;
        }
        if (type == GW::Constants::InstanceType::Explorable) {
            return options.menu_in_explorable;
        }
        return false;
    }

    void DrawMenu()
    {
        const auto* id = "##itemmenu";
        if (open_menu) {
            ImGui::OpenPopup(id);
            open_menu = false;
        }
        GwUi::PushTheme();
        // square corners
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0.f, 0.5f});
        ImGui::PushStyleColor(ImGuiCol_Button, 0);
        if (ImGui::BeginPopup(id)) {
            const auto item = menu.Get();
            if (!item) {
                ImGui::TextDisabled("That item is gone");
            }
            else {
                const auto name = menu.name.string();
                ImGui::PushStyleColor(ImGuiCol_Text, RarityColor(item));
                ImGui::TextUnformatted(name.empty() ? "Item" : name.c_str());
                ImGui::PopStyleColor();
                ImGui::Separator();
                const ImVec2 size{260.f * GwUi::Scale(), 0.f};
                const auto single = menu.single_name.string();
                const auto kind = single.empty() ? std::string("like this") : single;
                const auto in_outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
                const auto can_use_storage = in_outpost && GW::Items::CanAccessXunlaiChest();
                const auto inventory_item = IsInventoryItem(item);
                const auto storage_item = IsStorageItem(item);
                const auto item_id = item->item_id;
                bool done = false;

                if (can_use_storage && (inventory_item || storage_item)) {
                    if (ImGui::Button(inventory_item ? ICON_FA_ARROW_RIGHT "  Store item" : ICON_FA_ARROW_LEFT "  Withdraw item", size)) {
                        OnGame([item_id, inventory_item] {
                            if (const auto* it = GW::Items::GetItemById(item_id)) {
                                inventory_item ? MoveItemToStorage(it) : MoveItemToInventory(it);
                            }
                            pending_moves.clear();
                        });
                        done = true;
                    }
                    const auto all_label = std::string(inventory_item ? ICON_FA_ARROW_RIGHT "  Store all " : ICON_FA_ARROW_LEFT "  Withdraw all ") + kind;
                    if (!done && ImGui::Button(all_label.c_str(), size)) {
                        OnGame([item_id, inventory_item] {
                            const auto* like = GW::Items::GetItemById(item_id);
                            if (!like) {
                                return;
                            }
                            const auto same = [like](const GW::Item* other) { return IsSameItem(like, other); };
                            inventory_item ? Store(InInventory(same)) : Withdraw(InStorage(same));
                        });
                        done = true;
                    }
                    const auto bulk = [&](const char* label, const bool in_inventory, const std::function<bool(const GW::Item*)>& matches) {
                        if (done || !ImGui::Button(label, size)) {
                            return;
                        }
                        OnGame([in_inventory, matches] { in_inventory ? Store(InInventory(matches)) : Withdraw(InStorage(matches)); });
                        done = true;
                    };
                    using GW::Constants::ItemType;
                    if (inventory_item) {
                        if (IsUnidentifiedGold(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Store all unidentified gold items", true, IsUnidentifiedGold);
                        }
                        if (item->GetIsMaterial()) {
                            bulk(ICON_FA_LAYER_GROUP "  Store all materials", true, [](const GW::Item* other) { return other->GetIsMaterial(); });
                        }
                        else if (IsTome(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Store all tomes", true, IsTome);
                        }
                        else if (item->type == ItemType::Rune_Mod) {
                            bulk(ICON_FA_LAYER_GROUP "  Store all upgrades", true, [](const GW::Item* other) { return other->type == ItemType::Rune_Mod; });
                        }
                        else if (item->type == ItemType::Dye) {
                            bulk(ICON_FA_LAYER_GROUP "  Store all dyes", true, [](const GW::Item* other) { return other->type == ItemType::Dye; });
                        }
                    }
                    else if (storage_item) {
                        if (IsUnidentifiedGold(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Withdraw all unidentified gold items", false, IsUnidentifiedGold);
                        }
                        if (IsTome(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Withdraw all tomes", false, IsTome);
                        }
                        else if (item->type == ItemType::Dye) {
                            bulk(ICON_FA_LAYER_GROUP "  Withdraw all dyes", false, [](const GW::Item* other) { return other->type == ItemType::Dye; });
                        }
                    }
                }
                if (!done && options.wiki_link) {
                    if (ImGui::Button(ICON_FA_BOOK "  Guild Wars Wiki", size)) {
                        const auto wiki = menu.wiki_name.string();
                        if (!wiki.empty()) {
                            OpenWiki(WikiAddress(wiki));
                        }
                        done = true;
                    }
                }
                if (!done && item->bag) {
                    if (!menu.confirm_destroy) {
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(235, 110, 100, 255));
                        if (ImGui::Button(ICON_FA_TRASH "  Destroy", size)) {
                            menu.confirm_destroy = true;
                        }
                        ImGui::PopStyleColor();
                    }
                    else {
                        ImGui::TextDisabled("Destroy it for good?");
                        if (ImGui::Button("Yes, destroy", {size.x / 2.f - 4.f, 0.f})) {
                            OnGame([item_id] { GW::Items::DestroyItem(item_id); });
                            done = true;
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Keep it", {size.x / 2.f - 4.f, 0.f})) {
                            menu.confirm_destroy = false;
                        }
                    }
                }
                if (done) {
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
        GwUi::PopTheme();
    }
} // namespace

void ItemTools::Init()
{
    Settings::Register("Items", &options);
    CompanionWindow::RegisterPage("Items", ICON_FA_BOX_OPEN, "Right-click menu and tooltip extras for items", [this] { DrawPage(); }, 30.f);

    description_function = reinterpret_cast<GetItemDescriptionFn>(GW::Scanner::ToFunctionStart(GW::Scanner::Find("\x25\xfd\x00\x00\x00\x3c\xfd", "xxxxxxx")));
    if (description_function) {
        GW::Hook::CreateHook(reinterpret_cast<void**>(&description_function), OnGetItemDescription, reinterpret_cast<void**>(&description_original));
        GW::Hook::EnableHooks(description_function);
    }
    else {
        Log::Log("items: could not find the item description function");
    }
}

void ItemTools::Shutdown()
{
    if (description_function) {
        GW::Hook::RemoveHook(description_function);
        description_function = nullptr;
    }
}

void ItemTools::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    // quests only describe themselves once the game has been asked
    if (options.show_quest_info && clock() - last_quest_request > 2 * CLOCKS_PER_SEC) {
        last_quest_request = clock();
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            for (auto& quest : *log) {
                if (!quest.objectives && !quest.IsCompleted()) {
                    GW::QuestMgr::RequestQuestInfo(&quest);
                    break;
                }
            }
        }
    }
    // a tooltip that was built before the text it needs was decoded is built again
    if (wanted_refresh_item && GW::UI::GetCurrentTooltip()) {
        static clock_t last_refresh = 0;
        if (clock() - last_refresh > CLOCKS_PER_SEC / 2) {
            last_refresh = clock();
            const auto id = wanted_refresh_item;
            wanted_refresh_item = 0;
            if (const auto hovered = GW::Items::GetHoveredItem(); hovered && hovered->item_id == id) {
                GW::GameThread::Enqueue([id] {
                    uint32_t item_id = id;
                    GW::UI::SendFrameUIMessage(GW::UI::GetChildFrame(GW::UI::GetRootFrame(), 0xffffffff), GW::UI::UIMessage::kItemUpdated, &item_id);
                });
            }
        }
    }
    else if (!GW::UI::GetCurrentTooltip()) {
        wanted_refresh_item = 0;
    }
}

void ItemTools::Draw(IDirect3DDevice9*)
{
    if (options.right_click_menu && MenuAllowed() && !ImGui::GetIO().WantCaptureMouse) {
        if (const auto hovered = GW::Items::GetHoveredItem()) {
            const auto display = ImGui::GetIO().DisplaySize;
            if (Input::ConsumeRightClickIn({0.f, 0.f}, display)) {
                BeginMenu(hovered);
            }
        }
    }
    DrawMenu();
}

void ItemTools::DrawPage()
{
    using namespace GwUi;
    BeginCard("Right-click menu", ICON_FA_MOUSE_POINTER);
    Toggle("Right-click an item for a menu", &options.right_click_menu, "Store or withdraw it (and everything like it), open its wiki page, or destroy it.");
    Toggle("In outposts", &options.menu_in_outpost);
    Toggle("In explorable areas", &options.menu_in_explorable);
    Toggle("Guild Wars Wiki entry", &options.wiki_link);
    EndCard();

    BeginCard("Tooltip extras", ICON_FA_TAG);
    Toggle("Salvage materials", &options.show_salvage_info, "Which materials an item gives when salvaged.");
    if (options.show_salvage_info) {
        ColorRow("Salvage text color", &options.salvage_color.value);
    }
    Toggle("Quest for a quest item", &options.show_quest_info, "Names the quest a quest item is for, in yellow.");
    if (options.show_quest_info) {
        ColorRow("Quest text color", &options.quest_color.value);
    }
    Note("Added to the game's own tooltips. Quest items are matched to your quest log by their name, so a quest has to be in your log and its objectives loaded.");
    EndCard();
}
