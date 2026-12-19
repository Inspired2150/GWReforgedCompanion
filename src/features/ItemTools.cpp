#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <cwctype>
#include <deque>
#include <unordered_map>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Frame.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MerchantMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include "../core/EncString.h"
#include "../core/GwCheckBox.h"
#include "../core/Input.h"
#include "../core/Prices.h"
#include "../core/QuestGuard.h"
#include "../core/Settings.h"
#include "../core/Timer.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ItemTools.h"
#include "VendorWindow.h"
#include "ItemExport.h"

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

    // ---- how many you have put away ----

    // Things that stack are one kind by their name. The others, weapons, armour and upgrades among them, share a base name
    // between very different things (the inscriptions, the runes of a profession): those must be alike in every way.
    bool IsAlike(const GW::Item* a, const GW::Item* b)
    {
        if (!IsSameItem(a, b)) {
            return false;
        }
        if (a->GetIsStackable()) {
            return true;
        }
        return a->complete_name_enc && b->complete_name_enc && wcscmp(a->complete_name_enc, b->complete_name_enc) == 0 && a->mod_struct_size == b->mod_struct_size &&
               (!a->mod_struct_size || (a->mod_struct && b->mod_struct && memcmp(a->mod_struct, b->mod_struct, a->mod_struct_size * sizeof(*a->mod_struct)) == 0));
    }

    std::wstring Grouped(const uint32_t value)
    {
        auto digits = std::to_wstring(value);
        for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), 1, L',');
        }
        return digits;
    }

    // Counted from the game's own bags each time it is asked, so it is as current as they are. Nothing is said when
    // there is none, nor when the game has not loaded the vault.
    void AppendStoredInfo(const GW::Item* item, std::wstring& description)
    {
        if (!item || !item->name_enc || item->type == GW::Constants::ItemType::Gold_Coin) {
            return;
        }
        uint32_t in_vault = 0;
        for (auto bag_id = GW::Constants::Bag::Storage_1; bag_id <= GW::Constants::Bag::Storage_14; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (const auto other : bag->items) {
                if (other && IsAlike(item, other)) {
                    in_vault += other->quantity;
                }
            }
        }
        uint32_t in_materials = 0;
        if (item->GetIsMaterial()) {
            if (const auto bag = GW::Items::GetBag(GW::Constants::Bag::Material_Storage); bag && bag->items.valid()) {
                for (const auto other : bag->items) {
                    if (other && other->model_id == item->model_id) {
                        in_materials += other->quantity;
                    }
                }
            }
        }
        std::wstring lines;
        if (in_vault) {
            lines += Literal(Grouped(in_vault) + L" in the vault");
        }
        if (in_materials) {
            if (!lines.empty()) {
                lines += NewLine();
            }
            lines += Literal(Grouped(in_materials) + L" in Material Storage");
        }
        if (!lines.empty()) {
            AppendSection(description, Coloured(lines, IM_COL32(170, 170, 170, 255)));
        }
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
        EncString name;
        EncString description;
        const wchar_t* name_source = nullptr;
        const wchar_t* description_source = nullptr;
    };
    std::map<uint32_t, std::unique_ptr<QuestWords>> quest_words;
    std::map<std::wstring, std::unique_ptr<EncString>> item_words;
    uint32_t wanted_refresh_item = 0;
    clock_t last_quest_request = 0;
    clock_t quest_details_wanted_until = 0; // a quest item has been looked at: the quests are asked about their objectives until then

    QuestWords& WordsFor(const GW::Quest& quest)
    {
        auto& slot = quest_words[static_cast<uint32_t>(quest.quest_id)];
        if (!slot) {
            slot = std::make_unique<QuestWords>();
        }
        if (slot->name_source != quest.name) {
            slot->name_source = quest.name;
            slot->name.reset(quest.name);
        }
        if (slot->description_source != quest.description) {
            slot->description_source = quest.description;
            slot->description.reset(quest.description);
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

    // The words of a text, lower case, with a plural's s taken off, so "Marks of Aidan" matches "Mark of Aidan"
    std::set<std::wstring> WordsOf(const std::wstring& text)
    {
        std::set<std::wstring> words;
        std::wstring current;
        const auto flush = [&] {
            if (current.size() > 3 && current.back() == L's') {
                current.pop_back();
            }
            if (!current.empty()) {
                words.insert(current);
            }
            current.clear();
        };
        for (const auto c : text) {
            if (std::iswalnum(c)) {
                current += static_cast<wchar_t>(std::towlower(c));
            }
            else {
                flush();
            }
        }
        flush();
        return words;
    }

    bool Mentions(const std::wstring& text, const std::set<std::wstring>& wanted)
    {
        if (wanted.empty() || text.empty()) {
            return false;
        }
        const auto words = WordsOf(text);
        return std::ranges::all_of(wanted, [&](const std::wstring& word) { return words.contains(word); });
    }

    std::string Narrow(const std::wstring& text)
    {
        std::string out;
        for (const auto c : text) {
            out += c < 128 ? static_cast<char>(c) : '?';
        }
        return out;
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
        const auto item_name = words->wstring();
        const auto item_word_set = WordsOf(item_name);
        if (item_name.empty()) {
            ready = false;
        }
        size_t checked = 0, with_objectives = 0;
        for (auto& quest : *log) {
            if (quest.IsCompleted() || !quest.name) {
                continue;
            }
            checked++;
            bool matches = false;
            if ((quest.objectives && wcsstr(quest.objectives, item->name_enc)) || (quest.description && wcsstr(quest.description, item->name_enc))) {
                matches = true;
            }
            if (quest.objectives) {
                with_objectives++;
            }
            if (!matches && !item_word_set.empty()) {
                auto& quest_text = WordsFor(quest);
                matches = Mentions(quest_text.name.wstring(), item_word_set) || Mentions(quest_text.description.wstring(), item_word_set);
                for (auto& part : quest_text.parts) {
                    if (matches) {
                        break;
                    }
                    const auto& text = part->wstring();
                    if (text.empty()) {
                        ready = false;
                    }
                    else if (Mentions(text, item_word_set)) {
                        matches = true;
                        break;
                    }
                }
            }
            if (matches) {
                found.push_back(quest.name);
            }
        }
        static std::set<uint32_t> logged;
        if (ready && logged.insert(item->item_id).second) {
            Log::Log("items: quest item '%s' belongs to %zu of %zu open quests (%zu with objectives loaded)", Narrow(item_name).c_str(), found.size(), checked, with_objectives);
        }
        return found;
    }

    void AppendQuestInfo(const GW::Item* item, std::wstring& description)
    {
        if (!item || item->type != GW::Constants::ItemType::Quest_Item) {
            return;
        }
        quest_details_wanted_until = clock() + 12 * CLOCKS_PER_SEC;
        bool ready = true;
        const auto quests = QuestsFor(item, ready);
        if (!ready) {
            wanted_refresh_item = item->item_id; // asked again once the text has been decoded
        }
        if (quests.empty()) {
            if (ready) {
                AppendSection(description, Coloured(Literal(L"No quest in your log mentions this item"), IM_COL32(150, 150, 150, 255)));
            }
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


    // ---- trader prices ----

    std::wstring Money(const uint32_t gold)
    {
        if (gold >= 1000) {
            const auto platinum = gold / 1000;
            const auto rest = gold % 1000;
            return rest ? std::format(L"{} platinum {} gold", platinum, rest) : std::format(L"{} platinum", platinum);
        }
        return std::format(L"{} gold", gold);
    }

    // The material trader deals in common materials ten at a time: its price is for ten of them
    bool SoldByTen(const GW::Item* item)
    {
        for (uint32_t i = 0; item->type == GW::Constants::ItemType::Materials_Zcoins && item->mod_struct && i < item->mod_struct_size; i++) {
            if (item->mod_struct[i].identifier() == 0x2508) {
                return item->mod_struct[i].arg1() <= 11; // up to feathers; past them the rare ones, sold singly
            }
        }
        return false;
    }

    std::wstring WithCommas(uint32_t number)
    {
        auto text = std::to_wstring(number);
        for (int at = static_cast<int>(text.size()) - 3; at > 0; at -= 3) {
            text.insert(static_cast<size_t>(at), L",");
        }
        return text;
    }

    // One line: what a trader pays for the whole of it (a stack of materials, or the upgrades an item carries)
    void AppendTraderLine(const GW::Item* item, std::wstring& description)
    {
        uint32_t worth = 0;
        if (item->type == GW::Constants::ItemType::Materials_Zcoins) {
            worth = Prices::StackWorth(item);
        }
        else {
            std::string first_name;
            for (unsigned index = 0; index < 2; index++) {
                std::string name;
                const auto price = Prices::ForItem(item, &name, index);
                if (price && !(index == 1 && name == first_name)) {
                    first_name = name;
                    worth += price;
                }
            }
        }
        if (worth) {
            const auto line = Literal(L"Trader pays " + WithCommas(worth) + L" gold");
            AppendSection(description, Coloured(line, worth > options.high_price_threshold ? options.high_price_color.value : options.price_color.value));
        }
    }

    // What a trader pays for it (not what a merchant does: that is the item's own value, under the tooltip)
    void AppendPriceInfo(const GW::Item* item, std::wstring& description)
    {
        std::wstring lines;
        std::string first_name;
        for (unsigned index = 0; index < 2; index++) {
            std::string name;
            const auto price = Prices::ForItem(item, &name, index);
            if (!price || (index == 1 && name == first_name)) {
                continue;
            }
            first_name = name;
            if (!lines.empty()) {
                lines += NewLine();
            }
            const bool by_ten = SoldByTen(item);
            // a material's name is the item's own; an upgrade's says which of them is priced
            std::wstring subject = L"Trader pays ";
            if (!name.empty() && item->type != GW::Constants::ItemType::Materials_Zcoins) {
                subject = std::wstring(name.begin(), name.end()) + L": trader pays ";
            }
            const auto money = Literal(Money(price) + (by_ten ? L" per 10" : L""));
            lines += Literal(subject) + kSeparator + (price > options.high_price_threshold ? Coloured(money, options.high_price_color.value) : money);
        }
        if (!lines.empty()) {
            AppendSection(description, Coloured(lines, options.price_color.value));
        }
        else if (item->mod_struct_size && item->type != GW::Constants::ItemType::Quest_Item) {
            // helps to tell which modifiers the price list should know
            static int logged = 0;
            static std::set<uint32_t> seen;
            if (logged < 12 && seen.insert(item->item_id).second) {
                logged++;
                std::string mods;
                for (uint32_t i = 0; i < item->mod_struct_size && i < 16; i++) {
                    char one[16];
                    snprintf(one, sizeof(one), " %08X", item->mod_struct[i].mod);
                    mods += one;
                }
                Log::Log("prices: nothing priced on item model %u type %u, modifiers:%s", item->model_id, static_cast<unsigned>(item->type), mods.c_str());
            }
        }
    }


    GW::HookEntry kit_hook_entry;
    void OnKitMessage(GW::HookStatus*, const GW::UI::UIMessage message, void* wparam, void*)
    {
        if (!wparam) {
            Log::Log("items: game message 0x%X", static_cast<unsigned>(message));
            return;
        }
        const auto words = static_cast<const uint32_t*>(wparam);
        Log::Log("items: game message 0x%X (%u, %u)", static_cast<unsigned>(message), words[0], words[1]);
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
        if (out_description && (options.show_salvage_info || options.show_quest_info || options.show_trader_prices || options.show_trader_short || options.show_stored)) {
            if (*out_description != built_description.data()) {
                built_description.assign(*out_description ? *out_description : L"");
            }
            const auto item = GW::Items::GetItemById(item_id);
            if (item) {
                if (options.show_stored) {
                    AppendStoredInfo(item, built_description);
                }
                if (options.show_salvage_info) {
                    AppendSalvageInfo(item, built_description);
                }
                if (options.show_trader_prices) {
                    AppendPriceInfo(item, built_description);
                }
                else if (options.show_trader_short) {
                    AppendTraderLine(item, built_description);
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

    // Bulk moves are sent a few at a time, not all in one frame, so the server is never flooded
    struct QueuedMove {
        uint32_t item_id;
        bool to_storage;
    };
    std::deque<QueuedMove> move_queue;
    clock_t last_move = 0;

    // A bulk move is gathered again a moment after the queue empties, until nothing more will move: the game's view of what is
    // where lags behind the moves, so a first pass can leave a stack or two that a second pass then moves.
    std::function<std::vector<GW::Item*>()> regather;
    bool regather_to_storage = false;
    int regather_pass = 0;
    size_t regather_last = 0;
    clock_t regather_due = 0;

    void Store(const std::vector<GW::Item*>& items);
    void Withdraw(const std::vector<GW::Item*>& items);

    void QueueBulk(const std::function<std::vector<GW::Item*>()>& gather, const bool to_storage)
    {
        const auto items = gather();
        regather = gather;
        regather_to_storage = to_storage;
        regather_pass = 1;
        regather_last = items.size();
        regather_due = 0;
        to_storage ? Store(items) : Withdraw(items);
    }

    void Store(const std::vector<GW::Item*>& items)
    {
        for (const auto* item : items) {
            move_queue.push_back({item->item_id, true});
        }
    }

    void Withdraw(const std::vector<GW::Item*>& items)
    {
        for (const auto* item : items) {
            move_queue.push_back({item->item_id, false});
        }
    }

    void StepMoves()
    {
        if (move_queue.empty()) {
            pending_moves.clear();
            if (regather) {
                if (regather_due == 0) {
                    regather_due = clock() + CLOCKS_PER_SEC; // let the game catch up with what was moved
                }
                else if (clock() >= regather_due) {
                    regather_due = 0;
                    const auto items = regather();
                    if (!items.empty() && regather_pass < 4 && items.size() < regather_last) {
                        regather_last = items.size();
                        regather_pass++;
                        regather_to_storage ? Store(items) : Withdraw(items);
                    }
                    else {
                        regather = nullptr;
                    }
                }
            }
            return;
        }
        if (clock() - last_move < CLOCKS_PER_SEC / 6) {
            return;
        }
        last_move = clock();
        const auto move = move_queue.front();
        move_queue.pop_front();
        if (const auto* item = GW::Items::GetItemById(move.item_id)) {
            move.to_storage ? MoveItemToStorage(item) : MoveItemToInventory(item);
        }
    }


    // ---- tooltip capture ----
    // The game draws tooltips itself. To replace them, the frames that make one up have to be found: the ones that exist
    // while a tooltip is showing and did not a moment before.

    std::set<uint32_t> VisibleFrames()
    {
        std::set<uint32_t> ids;
        for (uint32_t id = 1; id < 4096; id++) {
            const auto frame = GW::UI::GetFrameById(id);
            if (frame && frame->IsCreated() && frame->IsVisible()) {
                ids.insert(id);
            }
        }
        return ids;
    }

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

    // ---- identify and salvage in bulk ----
    // Right-click an identification or salvage kit to identify, or salvage, everything of a quality in your bags.

    uint32_t KitKind(const GW::Item* item)
    {
        for (uint32_t i = 0; item->mod_struct && i < item->mod_struct_size; i++) {
            if (item->mod_struct[i].identifier() == 0x25E8) {
                return item->mod_struct[i].arg1();
            }
        }
        return 0;
    }
    bool IsIdentificationKit(const GW::Item* item) { return KitKind(item) == 1; }
    bool IsLesserKit(const GW::Item* item) { return KitKind(item) == 3; }
    bool IsSalvageKit(const GW::Item* item) { return KitKind(item) == 3 || KitKind(item) == 2; }

    uint32_t KitUses(const GW::Item* item)
    {
        for (uint32_t i = 0; item->mod_struct && i < item->mod_struct_size; i++) {
            if (item->mod_struct[i].identifier() == 0x2458) {
                return item->mod_struct[i].arg2() * item->quantity;
            }
        }
        return item->quantity;
    }

    // The kit with this number, if it is still in the bags with a use left. The game keeps the record of one that is
    // used up, and asking it to use that again brings the game down.
    GW::Item* KitInBags(const uint32_t kit_id)
    {
        for (auto bag_id = GW::Constants::Bag::Backpack; kit_id && bag_id <= GW::Constants::Bag::Equipment_Pack; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag || !bag->items.valid()) {
                continue;
            }
            for (const auto item : bag->items) {
                if (item && item->item_id == kit_id) {
                    return KitUses(item) ? item : nullptr;
                }
            }
        }
        return nullptr;
    }

    bool IsRareMaterial(const GW::Item* item)
    {
        for (uint32_t i = 0; item->mod_struct && i < item->mod_struct_size; i++) {
            if (item->mod_struct[i].identifier() == 0x2508) {
                return item->mod_struct[i].arg1() > 11;
            }
        }
        return false;
    }

    bool CanBeIdentified(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        if (IsIdentified(item)) {
            return false;
        }
        if (IsSalvagable(item)) {
            return true;
        }
        switch (item->type) {
            case ItemType::Bundle:
            case ItemType::Usable:
            case ItemType::Quest_Item:
            case ItemType::Storybook:
                return false;
            default:
                break;
        }
        if (IsWeapon(item) || IsArmor(item)) {
            return true;
        }
        return !IsGreen(item) && item->model_file_id != 0x44CAC;
    }

    // 0 white, 1 blue, 2 purple, 3 gold
    int QualityOf(const GW::Item* item)
    {
        if (IsGold(item)) {
            return 3;
        }
        if (IsPurple(item)) {
            return 2;
        }
        if (IsBlue(item)) {
            return 1;
        }
        return 0;
    }


    // The text of a text label frame, read without letting a bad frame take the game down
    const wchar_t* LabelOf(GW::UI::Frame* frame)
    {
        __try {
            return reinterpret_cast<GW::TextLabelFrame*>(frame)->GetDecodedLabel();
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    enum class Job { None, Identify, Salvage };
    enum class Stage { Idle, Prompt, Running };

    // The item with this id in this slot, if it is still there. (Looking it up by id alone can find the record of an
    // item that has since been used up.)
    GW::Item* ItemAt(const GW::Constants::Bag bag, const uint32_t slot, const uint32_t item_id)
    {
        if (!item_id || bag == GW::Constants::Bag::None) {
            return nullptr;
        }
        const auto item = GW::Items::GetItemBySlot(GW::Items::GetBag(bag), slot + 1);
        return item && item->item_id == item_id ? item : nullptr;
    }

    struct Candidate {
        uint32_t item_id = 0;
        GW::Constants::Bag bag = GW::Constants::Bag::None;
        uint32_t slot = 0;
        ImU32 color = 0;
        bool proceed = true;
        EncString name;
    };

    struct Batch {
        Job job = Job::None;
        Stage stage = Stage::Idle;
        int quality = 0;
        uint32_t kit_id = 0;
        uint32_t kit_left = 0; // uses the kit had when the batch began, less those made since
        std::vector<std::unique_ptr<Candidate>> items;
        size_t next = 0;
        size_t finished = 0;
        uint32_t current_id = 0;
        GW::Constants::Bag current_bag = GW::Constants::Bag::None;
        uint32_t current_slot = 0;
        uint16_t current_quantity = 0;
        clock_t started = 0;
        clock_t last_action = 0;    // when the game was last asked to do something
        clock_t last_materials = 0; // when the materials were last chosen in the salvage window
        clock_t last_click = 0;     // when the warning was last clicked through
        bool seen_session = false;  // the salvage window has opened for the current item
        bool probed = false;        // what the game put on screen has been logged
        std::set<uint32_t> baseline; // the frames showing when the salvage was requested
        std::string message;
        clock_t message_until = 0;
    };
    Batch batch;
    std::mutex batch_mutex;
    bool open_batch_prompt = false;
    bool cancel_salvage_session = false; // asked from the render thread, done on the game thread

    void Say(const std::string& text)
    {
        batch.message = text;
        batch.message_until = clock() + 5 * CLOCKS_PER_SEC;
    }

    void StopBatch(const std::string& message = {})
    {
        if (batch.job == Job::Salvage) {
            GW::Items::SalvageSessionCancel();
        }
        batch.job = Job::None;
        batch.stage = Stage::Idle;
        batch.items.clear();
        batch.current_id = 0;
        if (!message.empty()) {
            Say(message);
        }
    }

    const char* QualityName(const int quality)
    {
        static const char* names[] = {"white", "blue", "purple", "gold"};
        return names[std::clamp(quality, 0, 3)];
    }

    // Whether the salvage kit would leave this item alone (a lesser kit cannot take apart unidentified blues)
    bool WouldSalvage(const GW::Item* item, const GW::Item* kit, const int up_to)
    {
        if (!item->value || !IsSalvagable(item) || item->equipped) {
            return false;
        }
        if (IsRareMaterial(item) || IsArmor(item) || item->customized) {
            return false;
        }
        const auto quality = QualityOf(item);
        if (quality > up_to) {
            return false;
        }
        if (quality > 0 && !IsIdentified(item)) {
            return false;
        }
        (void)kit;
        return true;
    }

    void StartBatch(const Job job, const uint32_t kit_id, const int quality)
    {
        std::scoped_lock lock(batch_mutex);
        if (batch.stage != Stage::Idle) {
            return;
        }
        const auto kit = KitInBags(kit_id);
        if (!kit) {
            return;
        }
        batch = {};
        batch.job = job;
        batch.kit_id = kit_id;
        batch.kit_left = KitUses(kit);
        batch.quality = quality;
        for (auto bag_id = GW::Constants::Bag::Backpack; bag_id <= GW::Constants::Bag::Equipment_Pack; bag_id++) {
            const auto bag = GW::Items::GetBag(bag_id);
            if (!bag) {
                continue;
            }
            if (job == Job::Salvage && bag_id > GW::Constants::Bag::Bag_2) {
                continue;
            }
            for (const auto* item : bag->items) {
                if (!item) {
                    continue;
                }
                const bool wanted = job == Job::Identify ? (CanBeIdentified(item) && !IsGreen(item) && (quality == 0 || QualityOf(item) == quality)) : WouldSalvage(item, kit, quality);
                if (!wanted) {
                    continue;
                }
                auto candidate = std::make_unique<Candidate>();
                candidate->item_id = item->item_id;
                candidate->bag = bag_id;
                candidate->slot = item->slot;
                candidate->color = RarityColor(item);
                candidate->name.reset(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                batch.items.push_back(std::move(candidate));
            }
        }
        if (batch.items.empty()) {
            StopBatch(job == Job::Identify ? "Nothing to identify" : "Nothing to salvage");
            return;
        }
        if (job == Job::Salvage) {
            GW::Items::SalvageSessionCancel(); // as Toolbox does: no session left over from before
            batch.stage = Stage::Prompt;       // taking things apart cannot be undone, so it asks first
            open_batch_prompt = true;
        }
        else {
            batch.stage = Stage::Running;
        }
    }

    GW::UI::Frame* ParentOf(GW::UI::Frame* frame, const int levels)
    {
        for (int i = 0; frame && i < levels; i++) {
            frame = frame->relation.parent ? frame->relation.GetParent() : nullptr;
        }
        return frame;
    }

    // Moves a running batch on by one step. Game thread.
    void StepBatch()
    {
        std::scoped_lock lock(batch_mutex);
        if (cancel_salvage_session) {
            cancel_salvage_session = false;
            GW::Items::SalvageSessionCancel();
        }
        if (batch.stage != Stage::Running) {
            return;
        }
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            StopBatch("Stopped: the map changed");
            return;
        }
        if (batch.current_id) {
            const auto current = ItemAt(batch.current_bag, batch.current_slot, batch.current_id);
            if (batch.job == Job::Identify) {
                if (current && !IsIdentified(current)) {
                    if (clock() - batch.started > 5 * CLOCKS_PER_SEC) {
                        StopBatch("Stopped: an item would not identify");
                    }
                    return;
                }
            }
            else {
                // A salvage is one thing from the first request to the last: the game opens a salvage window, the
                // materials are chosen in it, and it closes. Taking one off a stack can lower the stack at once, so
                // the count alone does not say it is over; the window has to have closed too.
                const auto info = GW::Items::GetSalvageSessionInfo();
                const bool changed = !current || current->quantity != batch.current_quantity;
                if (info) {
                    if (info->item_id != batch.current_id) {
                        StopBatch("Stopped: the salvage window did not open as expected");
                        return;
                    }
                    if (!batch.seen_session) {
                        batch.seen_session = true;
                        batch.started = clock();
                    }
                    if (clock() - batch.last_materials > CLOCKS_PER_SEC * 3 / 4) {
                        batch.last_materials = clock();
                        Log::Log("items: salvage materials of item %u", batch.current_id);
                        if (!GW::Items::SalvageMaterials()) {
                            StopBatch("Stopped: the salvage window did not accept the choice");
                            return;
                        }
                    }
                }
                if (clock() - batch.last_click > CLOCKS_PER_SEC * 3 / 4) {
                    if (const auto prompt = GW::UI::GetMultilineTextFrameByEncodedString(L"\x7c82\x10a", true)) {
                        batch.last_click = clock();
                        batch.started = clock();
                        Log::Log("items: accepting the lesser kit warning");
                        if (const auto button = GW::UI::GetChildFrame(ParentOf(reinterpret_cast<GW::UI::Frame*>(prompt), 3), 6)) {
                            GW::UI::ButtonClick(button);
                        }
                    }
                }
                // what appeared on screen once the request had had time to be handled, for working out what the game wants
                if (!batch.probed && !batch.seen_session && clock() - batch.last_action > CLOCKS_PER_SEC * 3) {
                    batch.probed = true;
                    const auto root = GW::UI::GetRootFrame();
                    for (const auto id : VisibleFrames()) {
                        if (batch.baseline.contains(id)) {
                            continue;
                        }
                        const auto frame = GW::UI::GetFrameById(id);
                        if (!frame) {
                            continue;
                        }
                        const auto top_left = frame->position.GetContentTopLeft(root);
                        const auto bottom_right = frame->position.GetContentBottomRight(root);
                        const auto* parent = frame->relation.parent ? frame->relation.GetParent() : nullptr;
                        std::string label;
                        if (frame->template_type == 7) {
                            if (const auto text = LabelOf(frame); text && *text) {
                                for (size_t i = 0; text[i] && i < 200; i++) {
                                    label += text[i] < 128 ? static_cast<char>(text[i]) : '?';
                                }
                            }
                        }
                        Log::Log("items: after the salvage request a frame appeared: %u parent=%u offset=0x%X template=%u rect=%.0f,%.0f-%.0f,%.0f text='%s'", id, parent ? parent->frame_id : 0u, frame->child_offset_id, frame->template_type, top_left.x, top_left.y, bottom_right.x, bottom_right.y, label.c_str());
                    }
                }
                const bool complete = !info && (changed || (batch.seen_session && batch.last_materials && clock() - batch.last_materials > CLOCKS_PER_SEC / 2));
                if (!complete) {
                    if (clock() - batch.started > 6 * CLOCKS_PER_SEC) {
                        Log::Log("items: salvage of item %u timed out (window seen: %d, count changed: %d)", batch.current_id, batch.seen_session ? 1 : 0, changed ? 1 : 0);
                        StopBatch("Stopped: an item would not salvage");
                    }
                    return;
                }
            }
            batch.finished++;
            batch.current_id = 0;
        }
        while (batch.next < batch.items.size() && !batch.items[batch.next]->proceed) {
            batch.next++;
        }
        if (batch.next >= batch.items.size()) {
            const auto count = batch.finished;
            StopBatch(std::format("{} {} item{}", batch.job == Job::Identify ? "Identified" : "Salvaged", count, count == 1 ? "" : "s"));
            return;
        }
        if (clock() - batch.last_action < CLOCKS_PER_SEC / 3) {
            return; // one thing at a time, and not too fast
        }
        if (batch.job == Job::Salvage && GW::Items::GetSalvageSessionInfo()) {
            // a salvage window is still open from before; it has to go before another item can start
            GW::Items::SalvageSessionCancel();
            batch.last_action = clock();
            return;
        }
        // counted as well as looked for: the game may not have taken a spent kit out of the bags yet
        const auto kit = batch.kit_left ? KitInBags(batch.kit_id) : nullptr;
        if (!kit || !(batch.job == Job::Identify ? IsIdentificationKit(kit) : IsSalvageKit(kit))) {
            StopBatch("Stopped: the kit is used up");
            return;
        }
        const auto& candidate = *batch.items[batch.next];
        const auto item = ItemAt(candidate.bag, candidate.slot, candidate.item_id);
        batch.next++;
        if (!item) {
            return;
        }
        if (batch.job == Job::Identify) {
            if (IsIdentified(item)) {
                return;
            }
            Log::Log("items: identify item %u with kit %u", item->item_id, batch.kit_id);
            GW::Items::IdentifyItem(batch.kit_id, item->item_id);
        }
        else {
            if (!item->bag || !item->bag->IsInventoryBag()) {
                return;
            }
            const auto world = GW::GetWorldContext();
            Log::Log("items: salvage item %u (model %u, type %u, interaction 0x%X, value %u) with kit %u (kind %u, uses mods %u), session id %u, session info %p", item->item_id, item->model_id, static_cast<unsigned>(item->type), item->interaction, item->value, batch.kit_id, KitKind(kit), kit->mod_struct_size, world ? world->salvage_session_id : 0u, static_cast<const void*>(GW::Items::GetSalvageSessionInfo()));
            const auto started = GW::Items::SalvageStart(batch.kit_id, item->item_id);
            Log::Log("items: SalvageStart returned %d", started ? 1 : 0);
            batch.current_quantity = item->quantity;
            batch.probed = false;
            batch.baseline = VisibleFrames();
        }
        batch.kit_left--;
        batch.current_id = item->item_id;
        batch.current_bag = candidate.bag;
        batch.current_slot = candidate.slot;
        batch.started = clock();
        batch.last_action = clock();
        batch.last_materials = 0;
        batch.last_click = 0;
        batch.seen_session = false;
    }

    // ---- the look of the menu: the near-black panel and grey border of the game's tooltips ----

    constexpr int kPanelColors = 11;
    constexpr int kPanelVars = 10;

    void PushPanelStyle()
    {
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 224));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 224));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(157, 157, 157, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(236, 232, 222, 255));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, IM_COL32(150, 150, 150, 255));
        ImGui::PushStyleColor(ImGuiCol_Button, 0);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 255, 255, 30));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(255, 255, 255, 52));
        ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(120, 120, 120, 170));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(40, 40, 40, 220));
        ImGui::PushStyleColor(ImGuiCol_CheckMark, IM_COL32(255, 214, 74, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.f, 8.f});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6.f, 2.f});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f, 3.f});
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0.f, 0.5f});
    }

    void PopPanelStyle()
    {
        ImGui::PopStyleVar(kPanelVars);
        ImGui::PopStyleColor(kPanelColors);
    }


    // Text the game shows while a salvage is going on (an error, a chat line, an on-screen message), decoded and logged
    struct CapturedText {
        std::string label;
        std::unique_ptr<EncString> text;
        clock_t at;
    };
    std::vector<CapturedText> captured_texts;

    void CaptureText(const char* label, const wchar_t* encoded)
    {
        if (!encoded || !*encoded || captured_texts.size() > 24) {
            return;
        }
        captured_texts.push_back({label, std::make_unique<EncString>(encoded), clock()});
    }

    void FlushCapturedTexts()
    {
        for (auto it = captured_texts.begin(); it != captured_texts.end();) {
            const auto& text = it->text->wstring();
            if (!text.empty()) {
                std::string narrow;
                for (const auto c : text) {
                    narrow += c < 128 ? static_cast<char>(c) : '?';
                }
                Log::Log("items: the game said (%s): %s", it->label.c_str(), narrow.c_str());
                it = captured_texts.erase(it);
            }
            else if (clock() - it->at > 4 * CLOCKS_PER_SEC) {
                it = captured_texts.erase(it);
            }
            else {
                ++it;
            }
        }
    }

    void OnGameText(GW::HookStatus*, const GW::UI::UIMessage message, void* wparam, void*)
    {
        if (!wparam || batch.job != Job::Salvage || batch.stage != Stage::Running) {
            return;
        }
        switch (message) {
            case GW::UI::UIMessage::kErrorMessage:
                CaptureText("error", reinterpret_cast<wchar_t**>(wparam)[1]);
                break;
            case GW::UI::UIMessage::kWriteToChatLog:
                CaptureText("chat", static_cast<GW::UI::UIPacket::kWriteToChatLog*>(wparam)->message);
                break;
            case GW::UI::UIMessage::kOnScreenMessage:
                CaptureText("on screen", *static_cast<wchar_t**>(wparam));
                break;
            default:
                break;
        }
    }

    // ---- the right-click menu ----

    struct JunkMark {
        uint32_t model, file, interaction;
        uint16_t quantity, value;
        bool operator==(const JunkMark&) const = default;
    };

    JunkMark MarkOf(const GW::Item* item)
    {
        return {item->model_id, item->model_file_id, item->interaction, item->quantity, item->value};
    }

    std::unordered_map<uint32_t, JunkMark> junk;
    std::mutex junk_mutex;
    std::wstring junk_owner;

    bool CanMark(const GW::Item* item)
    {
        using GW::Constants::ItemType;
        if (!options.junk_enabled || !item || !item->item_id || !item->bag || !item->value || item->equipped || item->bag_equipped
            || item->type == ItemType::Quest_Item || item->type == ItemType::Gold_Coin || (item->customized && *item->customized)) {
            return false;
        }
        const auto inv = GW::Items::GetInventory();
        if (!inv || (item->bag != inv->backpack && item->bag != inv->belt_pouch && item->bag != inv->bag1
                     && item->bag != inv->bag2 && item->bag != inv->equipment_pack)) {
            return false;
        }
        for (const auto& set : inv->weapon_sets) {
            if (item == set.weapon || item == set.offhand) {
                return false;
            }
        }
        return true;
    }

    void RefreshJunk()
    {
        if (junk.empty()) {
            return;
        }
        const auto owner = GW::PlayerMgr::GetPlayerName();
        if (!owner || junk_owner != owner || !options.junk_enabled) {
            junk.clear();
            return;
        }
        // Used-up items can still be found by ID. Require the current slot to hold the same item.
        std::erase_if(junk, [](const auto& entry) {
            const auto item = GW::Items::GetItemById(entry.first);
            return !CanMark(item) || entry.second != MarkOf(item)
                || GW::Items::GetItemBySlot(item->bag, item->slot + 1) != item;
        });
    }

    // Merchant callbacks and the sale queue run on the game thread. Snapshot only
    // marks that existed when the merchant opened, then recheck before each sale.
    using Trade = GW::Merchant::TransactionType;
    enum class SaleStep { Idle, Ready, WaitingForSell, Selecting, Selling, Complete, Failed };
    struct JunkSale {
        SaleStep step = SaleStep::Idle;
        std::deque<std::pair<uint32_t, JunkMark>> items;
        uint32_t frame = 0, price = 0, sold = 0, earned = 0;
        uint32_t gold_before = 0;
        ULONGLONG since = 0;
        bool submitting = false;
        bool background = false;
        bool manual = false;
    };
    JunkSale sale;
    bool merchant_open = false;
    GW::HookEntry merchant_click_entry;

    // Keep diagnostics scoped to the merchant list so a normal manual selection
    // can identify which control received it without a separate probe session.
    void OnMerchantClick(GW::HookStatus*, const GW::UI::Frame* frame, GW::UI::UIMessage, void*, void*)
    {
        if (!merchant_open || !frame) {
            return;
        }
        auto current = frame;
        for (unsigned depth = 0; current && depth <= 7; ++depth) {
            if (current->relation.frame_hash_id == 1872651312u) {
                const auto parent = frame->relation.GetParent();
                Log::Log("junk: Sell list click depth %u, frame %u child %u parent child %u", depth,
                         frame->frame_id, frame->child_offset_id, parent ? parent->child_offset_id : 0u);
                break;
            }
            current = current->relation.GetParent();
        }
    }

    void EndSale(const char* reason)
    {
        if (sale.step == SaleStep::Idle) {
            return;
        }
        Log::Log("junk: step %u, sold %u for %u, %s", static_cast<unsigned>(sale.step), sale.sold, sale.earned, reason);
        std::scoped_lock lock(batch_mutex);
        if (sale.sold) {
            Say(std::format("Sold {} junk stack{} for {} gold. {}", sale.sold, sale.sold == 1 ? "" : "s", sale.earned, reason));
        }
        else if (*reason) {
            Say(reason);
        }
        sale = {};
    }

    void OnMerchant(GW::HookStatus* status, const GW::UI::UIMessage message, void* param, void*)
    {
        using Msg = GW::UI::UIMessage;
        namespace Packet = GW::UI::UIPacket;
        if (message == Msg::kMapChange) {
            merchant_open = false;
            sale = {};
            return;
        }
        if (message == Msg::kVendorWindow && param) {
            const auto type = static_cast<Packet::kVendorWindow*>(param)->transaction_type;
            Log::Log("junk: vendor type %u", static_cast<unsigned>(type));
            if (type != Trade::MerchantBuy && type != Trade::MerchantSell) {
                merchant_open = false;
                sale = {};
                return;
            }
            // Crafters also announce MerchantSell, but page 1 there is Customize.
            if (type != Trade::MerchantBuy || merchant_open || status->blocked || !options.sell_junk || !options.junk_enabled) {
                return;
            }
            merchant_open = true;
            std::scoped_lock lock(junk_mutex);
            for (const auto& entry : junk) {
                sale.items.push_back(entry);
            }
            if (!sale.items.empty()) {
                sale.step = SaleStep::Ready;
                sale.since = GetTickCount64();
            }
            return;
        }
        if (message == Msg::kSendMerchantTransactItem && param) {
            const auto tx = static_cast<Packet::kSendMerchantTransactItem*>(param);
            Log::Log("junk: transaction type %u count %u gold %u", static_cast<unsigned>(tx->type), tx->give.item_count, tx->gold_recv);
            if (sale.submitting) {
                // Refuse any outgoing transaction that doesn't match the marked stack.
                if (sale.step != SaleStep::Selling || tx->type != Trade::MerchantSell || tx->give.item_count != 1
                    || !tx->give.item_ids || tx->give.item_ids[0] != sale.items.front().first || tx->gold_recv != sale.price
                    || tx->recv.item_count || status->blocked) {
                    status->blocked = true;
                    sale.step = SaleStep::Failed;
                }
                return;
            }
        }
        if (sale.step == SaleStep::Idle) {
            return;
        }
        if (message == Msg::kVendorTransComplete) {
            sale.step = sale.step == SaleStep::Selling ? SaleStep::Complete : SaleStep::Failed;
        }
        else if (message == Msg::kVendorError || message == Msg::kSendMerchantTransactItem
                 || message == Msg::kVendorQuote || message == Msg::kSendMerchantRequestQuote) {
            sale.step = SaleStep::Failed;
        }
    }

    // The merchant lists each bag separately. Row offsets are live item IDs,
    // independent of sorting, scrolling and empty slots in the player's bags.
    GW::UI::Frame* SellRow(GW::UI::Frame* page, const GW::Item* item)
    {
        const auto panel = GW::UI::GetChildFrame(page, 3);
        if (!panel || panel->relation.frame_hash_id != 1872651312u) {
            return nullptr;
        }
        const auto list = GW::UI::GetChildFrame(panel, 2, 0, 0);
        if (!list) {
            return nullptr;
        }
        const auto group = GW::UI::GetChildFrame(list, 7u + static_cast<uint32_t>(item->bag->bag_id()));
        const auto row = group ? GW::UI::GetChildFrame(group, item->item_id) : nullptr;
        return row && row->IsCreated() && !row->IsBeingDestroyed() && row->IsVisible()
            && row->child_offset_id == item->item_id && !row->IsDisabled() ? row : nullptr;
    }

    // Both merchant item icons have the same frame hash and an eight-byte
    // payload. The tooltip flags are 0x1000 here, not a TooltipType enum.
    uint32_t MerchantItemId(GW::UI::Frame* panel)
    {
        const auto icon = GW::UI::GetChildFrame(panel, 0);
        if (!icon || !icon->IsCreated() || icon->IsBeingDestroyed() || icon->relation.frame_hash_id != 1820256588u) {
            return 0;
        }
        const auto tip = icon->tooltip_info;
        if (!tip || !tip->payload || tip->payload_len != 2 * sizeof(uint32_t)) {
            return 0;
        }
        Log::Log("junk: merchant icon parent %u payload %u/%u", panel->child_offset_id, tip->payload[0], tip->payload[1]);
        return tip->payload[0];
    }

    bool SellSelectionMatches(GW::UI::Frame* page, GW::UI::Frame* row)
    {
        const auto group = static_cast<GW::ItemListFrame*>(row->relation.GetParent());
        const auto detail = GW::UI::GetChildFrame(page, 2);
        if (!group || !detail || detail->relation.frame_hash_id != 2704211171u) {
            return false;
        }
        uint32_t selected = 0;
        bool has_selection = group->GetSelectedValue(&selected);
        // Some list controls expose the selection on the enclosing scrollable
        // frame. Never infer the item from the displayed name alone.
        if (!has_selection) {
            const auto scroll = GW::UI::GetChildFrame(page, 3, 2);
            if (scroll && scroll->relation.frame_hash_id == 835947118u) {
                has_selection = static_cast<GW::ScrollableFrame*>(scroll)->GetSelectedValue(&selected);
            }
        }
        const auto row_id = MerchantItemId(row);
        const auto detail_id = MerchantItemId(detail);
        const auto wanted = row->child_offset_id;
        Log::Log("junk: row %u selection %u (read %d), row tooltip %u detail tooltip %u",
                 wanted, selected, has_selection, row_id, detail_id);
        return wanted && row_id == wanted && detail_id == wanted && (!has_selection || selected == wanted);
    }

    void WaitForSell(const ULONGLONG now)
    {
        Log::Log("junk: background selection unavailable, waiting for player to open Sell");
        sale.step = SaleStep::WaitingForSell;
        sale.since = now;
    }

    void StepSale()
    {
        if (!merchant_open) {
            return;
        }
        const auto now = GetTickCount64();
        const auto vendor = GW::UI::GetFrameByLabel(L"Vendor");
        if (!vendor || !vendor->IsCreated() || vendor->IsBeingDestroyed() || (!vendor->IsVisible() && !VendorWindow::Owns(vendor->frame_id))) {
            if (!sale.frame && now - sale.since < 750) {
                return;
            }
            merchant_open = false;
            EndSale("Merchant closed.");
            return;
        }
        if (sale.step == SaleStep::Idle) {
            return;
        }
        if ((sale.frame && sale.frame != vendor->frame_id) || (!sale.manual && !options.sell_junk) || !options.junk_enabled || regather) {
            EndSale("Junk sale stopped.");
            return;
        }
        sale.frame = vendor->frame_id;
        // The game announces both pages on open. Leave the player's tab alone.
        // If the hidden list isn't ready, resume only when the player opens it.
        const auto tabs = GW::UI::GetChildFrame(vendor, 0);
        const auto page = tabs ? GW::UI::GetChildFrame(tabs, 1) : nullptr;
        const bool loaded = page && page->IsCreated() && !page->IsBeingDestroyed();
        if (sale.step == SaleStep::WaitingForSell) {
            if (!loaded || !page->IsVisible()) {
                return;
            }
            sale.step = SaleStep::Ready;
            sale.since = now;
            return;
        }
        if (sale.step == SaleStep::Failed || now - sale.since > 4000) {
            EndSale("Junk sale stopped. Check the merchant window.");
            return;
        }
        const auto& [id, mark] = sale.items.front();
        const auto item = GW::Items::GetItemById(id);
        const bool present = item && item->bag && GW::Items::GetItemBySlot(item->bag, item->slot + 1) == item;
        // A normal merchant can update the bags and purse separately. Wait for
        // both before moving on, even if a completion message arrived first.
        if ((sale.step == SaleStep::Selling || sale.step == SaleStep::Complete) && !present
            && GW::Items::GetGoldAmountOnCharacter() == sale.gold_before + sale.price) {
            ++sale.sold;
            sale.earned += sale.price;
            sale.items.pop_front();
            if (sale.items.empty()) {
                EndSale("");
                return;
            }
            sale.step = SaleStep::Ready;
            sale.since = now;
            return;
        }
        if (sale.step == SaleStep::Selling || sale.step == SaleStep::Complete) {
            return;
        }
        if (now - sale.since < (sale.step == SaleStep::Ready ? 500u : 250u)) {
            return;
        }
        bool busy;
        {
            std::scoped_lock lock(batch_mutex);
            busy = batch.job != Job::None;
        }
        const auto owner = GW::PlayerMgr::GetPlayerName();
        bool marked;
        {
            std::scoped_lock lock(junk_mutex);
            const auto it = junk.find(id);
            marked = owner && junk_owner == owner && it != junk.end() && it->second == mark;
        }
        if (busy || !marked || !present || !CanMark(item) || mark != MarkOf(item) || !mark.quantity) {
            EndSale("Inventory changed. Junk sale stopped.");
            return;
        }
        sale.price = static_cast<uint32_t>(mark.value) * mark.quantity;
        if (sale.price > 100000u || GW::Items::GetGoldAmountOnCharacter() > 100000u - sale.price) {
            EndSale("Not enough room for the gold.");
            return;
        }
        if (!loaded) {
            WaitForSell(now);
            return;
        }
        if (sale.step == SaleStep::Selecting && sale.background == page->IsVisible()) {
            EndSale("Merchant tab changed. Junk sale stopped.");
            return;
        }
        const auto row = SellRow(page, item);
        const auto button = GW::UI::GetChildFrame(page, 1);
        const bool can_sell = button && button->relation.frame_hash_id == 3461553848u && button->IsCreated()
            && !button->IsBeingDestroyed() && button->IsVisible() && !button->IsDisabled();
        if (!page->IsVisible() && (!row || !can_sell)) {
            WaitForSell(now);
            return;
        }
        if (!row) {
            Log::Log("junk: no sell row for %u in bag %u", id, static_cast<unsigned>(item->bag->bag_id()));
            EndSale("Marked item missing from the Sell list.");
            return;
        }
        if (sale.step != SaleStep::Selecting) {
            sale.step = SaleStep::Selecting;
            sale.background = !page->IsVisible();
            sale.since = now;
            Log::Log("junk: selecting item %u on row frame %u, background %d", id, row->frame_id, sale.background);
            // Try a single press directly on the row. The game supplies two
            // local coordinates followed by button flags on a left press.
            struct RowPress {
                uint32_t button = 0, double_click = 0;
                float x = 4.f, y = 4.f;
                uint32_t flags[4] = {1, 1, 0, 0};
            } click;
            if (!GW::UI::SendFrameUIMessage(row, GW::UI::UIMessage::kMouseClick, &click)) {
                if (sale.background) {
                    WaitForSell(now);
                }
                else {
                    EndSale("Could not select the marked item.");
                }
            }
            return;
        }
        if (!can_sell) {
            EndSale("Merchant Sell button unavailable.");
            return;
        }
        if (!SellSelectionMatches(page, row)) {
            if (sale.background) {
                WaitForSell(now);
            }
            else {
                EndSale("Could not verify the selected item. Junk sale stopped.");
            }
            return;
        }
        sale.gold_before = GW::Items::GetGoldAmountOnCharacter();
        sale.step = SaleStep::Selling;
        sale.since = now;
        sale.submitting = true;
        Log::Log("junk: pressing Sell for item %u, expected %u gold", id, sale.price);
        const bool sent = GW::UI::ButtonClick(button);
        sale.submitting = false;
        if (!sent) {
            EndSale("Merchant sale unavailable.");
        }
    }

    struct MenuItem {
        uint32_t item_id = 0;
        uint32_t slot = 0;
        GW::Constants::Bag bag = GW::Constants::Bag::None;
        EncString name;
        EncString single_name;
        EncString wiki_name;
        bool confirm_destroy = false;
        bool confirm_junk = false;
        JunkMark stack{};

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
        menu.confirm_junk = false;
        menu.stack = MarkOf(item);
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
        PushPanelStyle();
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
                const ImVec2 size{270.f * GwUi::Scale(), 0.f};
                const auto single = menu.single_name.string();
                const auto kind = single.empty() ? std::string("like this") : single;
                const auto in_outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
                const auto can_use_storage = in_outpost && GW::Items::CanAccessXunlaiChest();
                const auto inventory_item = IsInventoryItem(item);
                const auto storage_item = IsStorageItem(item);
                const auto item_id = item->item_id;
                bool done = false;

                if (menu.confirm_junk) {
                    if (menu.stack != MarkOf(item) || !CanMark(item)) {
                        ImGui::TextDisabled("This item has changed.");
                    }
                    else {
                        ImGui::TextUnformatted("Mark this valuable item as junk?");
                        if (ImGui::Button("Mark as Junk", size)) {
                            const auto owner = GW::PlayerMgr::GetPlayerName();
                            if (owner && *owner) {
                                std::scoped_lock lock(junk_mutex);
                                junk_owner = owner;
                                junk[item_id] = menu.stack;
                            }
                            done = true;
                        }
                    }
                    if (ImGui::Button("Cancel", size)) {
                        done = true;
                    }
                    if (done) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                    PopPanelStyle();
                    return;
                }
                if (CanMark(item) && !menu.confirm_destroy) {
                    const auto label = ItemTools::IsJunk(item) ? ICON_FA_TRASH "  Unmark Junk" : ICON_FA_TRASH "  Mark as Junk";
                    if (ImGui::Button(label, size)) {
                        ItemTools::ToggleJunk(item);
                        done = !menu.confirm_junk;
                    }
                }
                if (!done && can_use_storage && (inventory_item || storage_item)) {
                    if (ImGui::Button(inventory_item ? ICON_FA_ARROW_RIGHT "  Deposit item" : ICON_FA_ARROW_LEFT "  Withdraw item", size)) {
                        OnGame([item_id, inventory_item] {
                            if (const auto* it = GW::Items::GetItemById(item_id)) {
                                inventory_item ? MoveItemToStorage(it) : MoveItemToInventory(it);
                            }
                            pending_moves.clear();
                        });
                        done = true;
                    }
                    const auto all_label = std::string(inventory_item ? ICON_FA_ARROW_RIGHT "  Deposit all " : ICON_FA_ARROW_LEFT "  Withdraw all ") + kind;
                    if (!done && ImGui::Button(all_label.c_str(), size)) {
                        OnGame([item_id, inventory_item] {
                            const auto* like = GW::Items::GetItemById(item_id);
                            if (!like) {
                                return;
                            }
                            const auto same = [like](const GW::Item* other) { return IsSameItem(like, other); };
                            QueueBulk([same, inventory_item] { return inventory_item ? InInventory(same) : InStorage(same); }, inventory_item);
                        });
                        done = true;
                    }
                    const auto bulk = [&](const char* label, const bool in_inventory, const std::function<bool(const GW::Item*)>& matches) {
                        if (done || !ImGui::Button(label, size)) {
                            return;
                        }
                        OnGame([in_inventory, matches] { QueueBulk([in_inventory, matches] { return in_inventory ? InInventory(matches) : InStorage(matches); }, in_inventory); });
                        done = true;
                    };
                    using GW::Constants::ItemType;
                    if (inventory_item) {
                        if (IsUnidentifiedGold(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all unidentified gold items", true, IsUnidentifiedGold);
                        }
                        if (item->GetIsMaterial()) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all materials", true, [](const GW::Item* other) { return other->GetIsMaterial(); });
                        }
                        else if (IsTome(item)) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all tomes", true, IsTome);
                        }
                        else if (item->type == ItemType::Rune_Mod) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all upgrades", true, [](const GW::Item* other) { return other->type == ItemType::Rune_Mod; });
                        }
                        else if (item->type == ItemType::Dye) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all dyes", true, [](const GW::Item* other) { return other->type == ItemType::Dye; });
                        }
                        if (item->type == ItemType::Trophy) {
                            bulk(ICON_FA_LAYER_GROUP "  Deposit all trophies", true, [](const GW::Item* other) { return other->type == ItemType::Trophy; });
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

                // kits: identify or salvage everything of a quality
                if (!done && inventory_item && (IsIdentificationKit(item) || IsSalvageKit(item))) {
                    const bool identify = IsIdentificationKit(item);
                    struct Row {
                        const char* text;
                        int quality;
                        ImU32 color;
                    };
                    const Row rows[] = {
                        {identify ? "Identify all items" : "Salvage all white items", 0, IM_COL32(236, 232, 222, 255)},
                        {identify ? "Identify all blue items" : "Salvage all blue and lesser items", 1, IM_COL32(153, 191, 255, 255)},
                        {identify ? "Identify all purple items" : "Salvage all purple and lesser items", 2, IM_COL32(190, 120, 255, 255)},
                        {identify ? "Identify all gold items" : "Salvage all gold and lesser items", 3, IM_COL32(255, 204, 92, 255)},
                    };
                    for (const auto& row : rows) {
                        ImGui::PushStyleColor(ImGuiCol_Text, row.color);
                        const auto label = std::string(identify ? ICON_FA_SEARCH "  " : ICON_FA_CUT "  ") + row.text;
                        const auto pressed = ImGui::Button(label.c_str(), size);
                        ImGui::PopStyleColor();
                        if (pressed) {
                            const auto job = identify ? Job::Identify : Job::Salvage;
                            const auto quality = row.quality;
                            OnGame([job, item_id, quality] { StartBatch(job, item_id, quality); });
                            done = true;
                            break;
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
        PopPanelStyle();
    }

    // The question before salvaging, and a small note while a batch runs
    void DrawBatch()
    {
        std::scoped_lock lock(batch_mutex);
        PushPanelStyle();
        if (open_batch_prompt) {
            ImGui::OpenPopup("##salvageprompt");
            open_batch_prompt = false;
        }
        if (batch.stage == Stage::Prompt && ImGui::BeginPopupModal("##salvageprompt", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
            size_t chosen = 0;
            for (const auto& candidate : batch.items) {
                chosen += candidate->proceed ? 1 : 0;
            }
            ImGui::Text("Salvage %zu of %zu item%s?", chosen, batch.items.size(), batch.items.size() == 1 ? "" : "s");
            ImGui::TextDisabled("Untick an item to keep it. Salvaging cannot be undone.");
            ImGui::Separator();
            ImGui::BeginChild("##salvagelist", {360.f * GwUi::Scale(), std::min(260.f, 24.f * static_cast<float>(batch.items.size()) + 6.f) * GwUi::Scale()});
            int index = 0;
            for (const auto& candidate : batch.items) {
                ImGui::PushID(index++);
                const auto& text = candidate->name.string();
                GwCheckBox::Draw(text.empty() ? "Item" : text.c_str(), &candidate->proceed, candidate->color);
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::Separator();
            const auto width = (360.f * GwUi::Scale() - 6.f) / 2.f;
            ImGui::BeginDisabled(chosen == 0);
            if (ImGui::Button(ICON_FA_CHECK "  Salvage", {width, 0.f})) {
                cancel_salvage_session = true;
                batch.last_action = clock() + CLOCKS_PER_SEC / 2; // gives the cancel time to be handled first
                batch.stage = Stage::Running;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_TIMES "  Cancel", {width, 0.f})) {
                batch.job = Job::None;
                batch.stage = Stage::Idle;
                batch.items.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        const bool running = batch.stage == Stage::Running;
        const bool message = !batch.message.empty() && clock() < batch.message_until;
        if (running || message) {
            const auto display = ImGui::GetIO().DisplaySize;
            ImGui::SetNextWindowPos({display.x * 0.5f, 90.f * GwUi::Scale()}, ImGuiCond_Always, {0.5f, 0.f});
            if (ImGui::Begin("##batchnote", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
                if (running) {
                    size_t total = 0;
                    for (const auto& candidate : batch.items) {
                        total += candidate->proceed ? 1 : 0;
                    }
                    ImGui::Text("%s %zu of %zu", batch.job == Job::Identify ? "Identifying" : "Salvaging", std::min(batch.finished + 1, total), total);
                    ImGui::SameLine();
                    if (ImGui::SmallButton(ICON_FA_TIMES "  Stop")) {
                        cancel_salvage_session = batch.job == Job::Salvage;
                        batch.job = Job::None;
                        batch.stage = Stage::Idle;
                        batch.items.clear();
                        batch.current_id = 0;
                        Say("Stopped");
                    }
                }
                else {
                    ImGui::TextUnformatted(batch.message.c_str());
                }
            }
            ImGui::End();
        }
        PopPanelStyle();
    }
} // namespace

bool ItemTools::IsIdentificationKit(const GW::Item* item) { return item && ::IsIdentificationKit(item); }
bool ItemTools::IsSalvageKit(const GW::Item* item) { return item && ::IsSalvageKit(item); }
bool ItemTools::CanBeIdentified(const GW::Item* item) { return item && ::CanBeIdentified(item); }
GW::Item* ItemTools::KitInBags(const uint32_t kit_id) { return ::KitInBags(kit_id); }
const char* ItemTools::TypeName(const GW::Constants::ItemType type)
{
    using GW::Constants::ItemType;
    switch (type) {
        case ItemType::Salvage: return "Salvage Item";
        case ItemType::Axe: return "Axe";
        case ItemType::Bag: return "Bag";
        case ItemType::Boots: return "Foot Armor";
        case ItemType::Bow: return "Bow";
        case ItemType::Bundle: return "Bundle";
        case ItemType::Chestpiece: return "Chest Armor";
        case ItemType::Rune_Mod: return "Upgrade Component";
        case ItemType::Usable: return "Consumable";
        case ItemType::Dye: return "Dye";
        case ItemType::Materials_Zcoins: return "Material";
        case ItemType::Offhand: return "Focus";
        case ItemType::Gloves: return "Hand Armor";
        case ItemType::Hammer: return "Hammer";
        case ItemType::Headpiece: return "Head Armor";
        case ItemType::Key: return "Key";
        case ItemType::Leggings: return "Leg Armor";
        case ItemType::Quest_Item: return "Quest Item";
        case ItemType::Wand: return "Wand";
        case ItemType::Shield: return "Shield";
        case ItemType::Staff: return "Staff";
        case ItemType::Sword: return "Sword";
        case ItemType::Kit: return "Kit";
        case ItemType::Trophy: return "Trophy";
        case ItemType::Scroll: return "Scroll";
        case ItemType::Daggers: return "Daggers";
        case ItemType::Present: return "Present";
        case ItemType::Minipet: return "Miniature";
        case ItemType::Scythe: return "Scythe";
        case ItemType::Spear: return "Spear";
        case ItemType::Storybook: return "Book";
        case ItemType::Costume: return "Costume";
        case ItemType::Costume_Headpiece: return "Costume Headpiece";
        default: return "";
    }
}

// the names the item tooltips use, as the wiki has them
const char* ItemTools::RarityWord(const GW::Item* item)
{
    if (!item) {
        return "";
    }
    return IsGreen(item)  ? "Unique"
           : IsGold(item)   ? "Rare"
           : IsPurple(item) ? "Uncommon"
           : IsBlue(item)   ? "Magical"
           : (IsWeapon(item) || IsArmor(item)) ? "Common"
                                               : "";
}

void ItemTools::IdentifyAll(const uint32_t kit_id)
{
    OnGame([kit_id] { StartBatch(Job::Identify, kit_id, 0); });
}
bool ItemTools::CanTakeUpgrades(const GW::Item* item, const GW::Item* kit)
{
    if (!item || !kit || !item->bag || item->bag->bag_type != GW::Constants::BagType::Equipped || !::IsArmor(item) || ::IsGreen(item)) {
        return false;
    }
    if (!::IsSalvageKit(kit) || ::IsLesserKit(kit)) {
        return false;
    }
    std::string upgrade;
    Prices::ForItem(item, &upgrade, 0); // the game's runes and insignias, by their marks on the piece
    return !upgrade.empty();
}

bool ItemTools::CanBeSalvaged(const GW::Item* item) { return item && item->bag && item->bag->IsInventoryBag() && ::IsSalvagable(item); }

std::wstring ItemTools::TooltipExtras(const GW::Item* item)
{
    std::wstring description;
    if (!item) {
        return description;
    }
    if (options.show_stored) {
        AppendStoredInfo(item, description);
    }
    if (options.show_salvage_info) {
        AppendSalvageInfo(item, description);
    }
    if (options.show_trader_prices) {
        AppendPriceInfo(item, description);
    }
    else if (options.show_trader_short) {
        AppendTraderLine(item, description);
    }
    if (options.show_quest_info) {
        AppendQuestInfo(item, description);
    }
    return description.empty() || !GW::UI::IsValidEncStr(description.data()) ? std::wstring() : description;
}

std::wstring ItemTools::SalvageText(const GW::Item* item)
{
    std::wstring description;
    AppendSalvageInfo(item, description);
    return description.empty() || !GW::UI::IsValidEncStr(description.data()) ? std::wstring() : description;
}

ImU32 ItemTools::RarityColor(const GW::Item* item)
{
    return ::RarityColor(item);
}

void ItemTools::DepositItem(const uint32_t item_id)
{
    GW::GameThread::Enqueue([item_id] {
        if (const auto* item = GW::Items::GetItemById(item_id)) {
            MoveItemToStorage(item);
        }
        pending_moves.clear();
    });
}

void ItemTools::WithdrawItem(const uint32_t item_id)
{
    GW::GameThread::Enqueue([item_id] {
        if (const auto* item = GW::Items::GetItemById(item_id)) {
            MoveItemToInventory(item);
        }
        pending_moves.clear();
    });
}

bool ItemTools::DepositMaterials()
{
    if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost || !GW::Items::CanAccessXunlaiChest()) {
        return false;
    }
    GW::GameThread::Enqueue([] { QueueBulk([] { return InInventory([](const GW::Item* other) { return other->GetIsMaterial(); }); }, true); });
    return true;
}

bool ItemTools::DepositTrophies()
{
    if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost || !GW::Items::CanAccessXunlaiChest()) {
        return false;
    }
    GW::GameThread::Enqueue([] { QueueBulk([] { return InInventory([](const GW::Item* other) { return other->type == GW::Constants::ItemType::Trophy; }); }, true); });
    return true;
}

void ItemTools::OpenMenu(const GW::Item* item)
{
    if (item && options.right_click_menu && MenuAllowed()) {
        BeginMenu(item);
    }
}

void ItemTools::Init()
{
    Settings::Register("Items", &options);
    using Msg = GW::UI::UIMessage;
    GW::UI::RegisterFrameUIMessageCallback(&merchant_click_entry, Msg::kMouseClick, OnMerchantClick);
    for (const auto message : {Msg::kVendorWindow, Msg::kVendorQuote, Msg::kVendorError, Msg::kVendorTransComplete,
                               Msg::kSendMerchantRequestQuote, Msg::kSendMerchantTransactItem, Msg::kMapChange}) {
        GW::UI::RegisterUIMessageCallback(&kit_hook_entry, message, OnMerchant);
    }
    CompanionWindow::RegisterPage("Items", ICON_FA_BOX_OPEN, "Right-click menu and tooltip extras for items", [this] { DrawPage(); }, 30.f);

    for (const auto message : {GW::UI::UIMessage::kPreStartSalvage, GW::UI::UIMessage::kSalvageItem, GW::UI::UIMessage::kIdentifyItem}) {
        GW::UI::RegisterUIMessageCallback(&kit_hook_entry, message, OnKitMessage);
    }
    for (const auto message : {GW::UI::UIMessage::kErrorMessage, GW::UI::UIMessage::kWriteToChatLog, GW::UI::UIMessage::kOnScreenMessage}) {
        GW::UI::RegisterUIMessageCallback(&kit_hook_entry, message, OnGameText);
    }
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
    GW::UI::RemoveUIMessageCallback(&kit_hook_entry);
    GW::UI::RemoveFrameUIMessageCallback(&merchant_click_entry);
    if (description_function) {
        GW::Hook::RemoveHook(description_function);
        description_function = nullptr;
    }
}

void ItemTools::Update(float)
{
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        merchant_open = false;
        sale = {};
        return;
    }
    StepSale();
    StepBatch();
    StepMoves();
    FlushCapturedTexts();
    if (options.show_trader_prices || options.show_trader_short) {
        Prices::Update();
        if (Prices::TakeChanged()) {
            if (const auto hovered = GW::Items::GetHoveredItem()) {
                wanted_refresh_item = hovered->item_id; // the tooltip is built again with the new prices
            }
        }
    }
    // quests only describe themselves once the game has been asked
    if (options.show_quest_info && clock() < quest_details_wanted_until && clock() - last_quest_request > 2 * CLOCKS_PER_SEC) {
        last_quest_request = clock();
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            for (auto& quest : *log) {
                if (!quest.objectives && !quest.IsCompleted() && quest.quest_id != GW::QuestMgr::GetActiveQuestId() && QuestGuard::RequestInfo(&quest)) {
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

const wchar_t* ItemTools::MaterialLabel(GW::Constants::MaterialSlot slot)
{
    return MaterialName(slot);
}

bool ItemTools::SellingJunk()
{
    return sale.step != SaleStep::Idle;
}

void ItemTools::SellMarked(uint32_t vendor_id)
{
    if (!VendorWindow::Owns(vendor_id) || SellingJunk() || !options.junk_enabled)
        return;
    std::scoped_lock lock(junk_mutex);
    if (junk.empty())
        return;
    merchant_open = true;
    sale = {};
    for (const auto& entry : junk)
        sale.items.push_back(entry);
    sale.manual = true;
    sale.frame = vendor_id;
    sale.since = GetTickCount64();
    sale.step = SaleStep::Ready;
}

bool ItemTools::IsJunk(const GW::Item* item)
{
    std::scoped_lock lock(junk_mutex);
    if (!item || junk.empty()) {
        return false;
    }
    const auto it = junk.find(item->item_id);
    return it != junk.end() && it->second == MarkOf(item) && CanMark(item);
}

bool ItemTools::ShowJunkMarkers() { return options.junk_enabled && options.junk_markers; }
bool ItemTools::ShowJunkSummary() { return options.junk_enabled && options.junk_summary; }
void ItemTools::ClearJunk()
{
    std::scoped_lock lock(junk_mutex);
    junk.clear();
}

const char* ItemTools::ToggleJunk(const GW::Item* item)
{
    if (!options.junk_enabled) {
        return nullptr;
    }
    if (!CanMark(item)) {
        return "Protected item or no merchant value.";
    }
    std::scoped_lock lock(junk_mutex);
    RefreshJunk();
    if (junk.erase(item->item_id)) {
        return nullptr;
    }
    // Only gold and green are asked about. Not "unidentified": the game counts ordinary white weapons and armour so.
    if (options.confirm_junk && (IsGreen(item) || IsGold(item))) {
        BeginMenu(item);
        menu.confirm_junk = true;
        return nullptr;
    }
    const auto owner = GW::PlayerMgr::GetPlayerName();
    if (!owner || !*owner) {
        return "Character unavailable.";
    }
    junk_owner = owner;
    junk[item->item_id] = MarkOf(item);
    return nullptr;
}

void ItemTools::Draw(IDirect3DDevice9*)
{
    {
        std::scoped_lock lock(junk_mutex);
        RefreshJunk();
    }
    if (options.right_click_menu && MenuAllowed() && !ImGui::GetIO().WantCaptureMouse) {
        if (const auto hovered = GW::Items::GetHoveredItem()) {
            const auto display = ImGui::GetIO().DisplaySize;
            if (Input::ConsumeRightClickIn({0.f, 0.f}, display)) {
                BeginMenu(hovered);
            }
        }
    }
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::itemMenu / ImGui::GetStyle().FontScaleMain);
    DrawMenu();
    ImGui::PopFont();
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::itemBatch / ImGui::GetStyle().FontScaleMain);
    DrawBatch();
    ImGui::PopFont();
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

    BeginCard("Junk Management", ICON_FA_TRASH);
    Toggle("Enable junk marking", &options.junk_enabled, "Alt-click a stack or use its menu. Disabling this clears all marks.");
    if (options.junk_enabled) {
        Toggle("Show junk markers", &options.junk_markers);
        Toggle("Show junk value in Bags", &options.junk_summary);
        Toggle("Confirm valuable items", &options.confirm_junk, "Ask before marking gold or green items.");
        Toggle("Automatically sell junk at merchants", &options.sell_junk, "Keeps your current tab. If the merchant needs the Sell tab, open it to continue. Close the window to stop.");
        Note("Search for junk to review marked stacks. Marks last for this session.");
        if (!junk.empty() && GwUi::Button("Clear all junk marks")) {
            ClearJunk();
        }
    }
    EndCard();

    BeginCard("Export to a text file", ICON_FA_FILE_ALT);
    Note("Your bags, what you and your heroes wear and every vault pane, written to Documents\\GWReforgedCompanion\\exports. The same as typing /export in the game's chat, or /export short for just a list.");
    if (GwUi::Button(ICON_FA_FILE_ALT "  Export my items")) {
        ItemExport::Request(true);
    }
    ImGui::SameLine();
    if (ImGui::Button(ICON_FA_FILE_ALT "  Just a list")) {
        ItemExport::Request(false);
    }
    EndCard();

    BeginCard("Tooltip extras", ICON_FA_TAG);
    Toggle("How many are in the vault", &options.show_stored, "How many of the item are in your vault, and in Material Storage, counted as you hover it.");
    Toggle("Salvage materials", &options.show_salvage_info, "Which materials an item gives when salvaged.");
    if (options.show_salvage_info) {
        ColorRow("Salvage text color", &options.salvage_color.value);
    }
    Toggle("Trader price, one line", &options.show_trader_short, "A line such as \"Trader pays 2,520 gold\" for the whole stack of a material, or for the runes and dyes on an item. From the shared price list at kamadan.gwtoolbox.com; only the list is requested, nothing about you or your game.");
    Toggle("Trader prices, in full", &options.show_trader_prices, "What a trader pays for runes, insignias, dyes and materials, from the shared price list at kamadan.gwtoolbox.com. Only the list is requested; nothing about you or your game is sent.");
    if (options.show_trader_prices || options.show_trader_short) {
        ColorRow("Price text color", &options.price_color.value);
        ColorRow("High price color", &options.high_price_color.value);
        SliderInt("High price from", reinterpret_cast<int*>(&options.high_price_threshold), 100, 50000, "%d gold", "Prices above this are shown in the high price color.");
    }
    Toggle("Quest for a quest item", &options.show_quest_info, "Names the quest a quest item is for, in yellow.");
    if (options.show_quest_info) {
        ColorRow("Quest text color", &options.quest_color.value);
    }
    Note("Added to the game's own tooltips. Quest items are matched to your quest log by their name, so a quest has to be in your log and its objectives loaded.");
    EndCard();
}
