#include "Common.h"

#include "ItemTracking.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/ItemMgr.h>

#include "GameDat.h"
#include "GwTooltip.h"
#include "Prices.h"
#include "Log.h"
#include "Settings.h"
#include "../features/InventoryWindow.h"
#include "../features/ItemTools.h"

// what is saved in settings.json (outside an unnamed namespace, so that the settings can read it by its fields)
namespace ItemTracking {
    struct Store {
        std::vector<Entry> tracked;
    };
} // namespace ItemTracking

namespace {
    std::mutex mutex;
    ItemTracking::Store store;

    std::string Lower(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // "Stone Claw" counts towards "Stone Claws", "Intricate Grawl Necklace" towards "Intricate Grawl Necklaces"
    bool Names(const std::string& item, const std::string& wanted)
    {
        if (item.empty() || wanted.empty()) {
            return false;
        }
        if (item == wanted || item + "s" == wanted || item + "es" == wanted) {
            return true;
        }
        return item.back() == 'y' && item.substr(0, item.size() - 1) + "ies" == wanted;
    }

    // What is in the bags and the vault, counted once in a while: materials by slot, everything else by name
    struct Counts {
        ULONGLONG when = 0;
        std::map<uint32_t, ItemTracking::Have> materials;
        std::map<std::string, ItemTracking::Have> named;
        ItemTracking::Have gold;
        // an item of each, for its tooltip: one in the bags if there is one (the id, and whether it is carried)
        std::map<uint32_t, std::pair<uint32_t, bool>> material_sample;
        std::map<std::string, std::pair<uint32_t, bool>> named_sample;
    };
    Counts counts;

    const Counts& Count()
    {
        const auto now = GetTickCount64();
        if (now - counts.when < 500) {
            return counts;
        }
        counts = {};
        counts.when = now;
        // by the game's own bag ids: the inventory's first place is not a bag (it held 1, and reading it crashed the game)
        for (auto id = static_cast<uint32_t>(GW::Constants::Bag::Backpack); id <= static_cast<uint32_t>(GW::Constants::Bag::Storage_14); id++) {
            const auto bag = GW::Items::GetBag(static_cast<GW::Constants::Bag>(id));
            if (!bag || !bag->items.valid()) {
                continue;
            }
            const bool carried = bag->IsInventoryBag();
            if (!carried && !bag->IsStorageBag() && !bag->IsMaterialStorage()) {
                continue;
            }
            for (const auto item : bag->items) {
                if (!item || !item->quantity) {
                    continue;
                }
                const auto add = [&](ItemTracking::Have& have) { (carried ? have.carried : have.stored) += item->quantity; };
                const auto sample = [&](std::pair<uint32_t, bool>& kept) {
                    if (!kept.first || (carried && !kept.second)) {
                        kept = {item->item_id, carried};
                    }
                };
                if (item->type == GW::Constants::ItemType::Materials_Zcoins) {
                    const auto slot = static_cast<uint32_t>(GW::Items::GetMaterialSlot(item));
                    if (slot < static_cast<uint32_t>(GW::Constants::MaterialSlot::Count)) {
                        add(counts.materials[slot]);
                        sample(counts.material_sample[slot]);
                    }
                }
                if (const auto& name = InventoryWindow::ShopText(item->name_enc); !name.empty()) {
                    add(counts.named[Lower(name)]);
                    sample(counts.named_sample[Lower(name)]);
                }
            }
        }
        counts.gold = {GW::Items::GetGoldAmountOnCharacter(), GW::Items::GetGoldAmountInStorage()};
        return counts;
    }
} // namespace

void ItemTracking::Init()
{
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    Settings::Register(
        "Tracked Items",
        [] {
            std::scoped_lock lock(mutex);
            std::string json;
            if (glz::write_json(store, json)) {
                json = "{}";
            }
            return json;
        },
        [](const std::string_view json) {
            std::scoped_lock lock(mutex);
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(store, json);
        });
}

void ItemTracking::Add(Entry entry)
{
    {
        std::scoped_lock lock(mutex);
        if (std::ranges::any_of(store.tracked, [&entry](const Entry& kept) { return kept.model == entry.model && kept.name == entry.name; })) {
            return;
        }
        Log::Log("tracking: %s from the %s (%zu materials, %u gold, collect \"%s\" x%u)", entry.name.c_str(), entry.vendor.c_str(), entry.materials.size(), entry.gold,
                 entry.collect.c_str(), entry.collect_amount);
        store.tracked.push_back(std::move(entry));
    }
    Settings::Save(); // takes the lock itself, to write the list
}

void ItemTracking::Remove(const size_t index)
{
    {
        std::scoped_lock lock(mutex);
        if (index >= store.tracked.size()) {
            return;
        }
        store.tracked.erase(store.tracked.begin() + static_cast<ptrdiff_t>(index));
    }
    Settings::Save();
}

bool ItemTracking::IsTracked(const uint32_t model, const std::string& name)
{
    std::scoped_lock lock(mutex);
    return std::ranges::any_of(store.tracked, [&](const Entry& kept) { return kept.model == model && kept.name == name; });
}

void ItemTracking::Untrack(const uint32_t model, const std::string& name)
{
    {
        std::scoped_lock lock(mutex);
        std::erase_if(store.tracked, [&](const Entry& kept) { return kept.model == model && kept.name == name; });
    }
    Settings::Save();
}

std::vector<ItemTracking::Entry> ItemTracking::All()
{
    std::scoped_lock lock(mutex);
    return store.tracked;
}

uint32_t ItemTracking::IconFile(const GW::Item* item)
{
    if (!item || !item->model_file_id) {
        return 0;
    }
    // a weapon or piece of armour is put together from parts; its picture is one of them, as the bags choose it
    if (item->interaction & 4) {
        if (const auto info = GW::Items::GetCompositeModelInfo(item->model_file_id)) {
            const auto player = GW::Agents::GetControlledCharacter();
            for (const size_t slot : {size_t{10}, player && player->GetIsFemale() ? size_t{5} : size_t{0}}) {
                if (info->file_ids[slot]) {
                    return info->file_ids[slot];
                }
            }
        }
    }
    return item->model_file_id;
}

IDirect3DTexture9* ItemTracking::Picture(const uint32_t file)
{
    if (!file) {
        return nullptr;
    }
    for (const uint32_t stream : {1u, 0u}) {
        if (const auto texture = GameDat::Texture(file, stream); texture && *texture) {
            return *texture;
        }
    }
    return nullptr;
}

bool ItemTracking::ParseCollect(const std::string& text, std::string& name, uint32_t& amount)
{
    const auto digit = std::ranges::find_if(text, [](const unsigned char c) { return std::isdigit(c); });
    if (digit == text.end()) {
        return false;
    }
    size_t used = 0;
    const auto at = static_cast<size_t>(digit - text.begin());
    amount = static_cast<uint32_t>(std::stoul(text.substr(at), &used));
    // the name is what stands either side of the number, less the words around it
    auto before = text.substr(0, at);
    auto after = text.substr(at + used);
    const auto trim = [](std::string& part) {
        for (const char* word : {"required", "Required", "needed", ":", "x ", "."}) {
            if (const auto found = part.find(word); found != std::string::npos) {
                part.erase(found, std::strlen(word));
            }
        }
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.front()))) {
            part.erase(part.begin());
        }
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.back()))) {
            part.pop_back();
        }
    };
    trim(before);
    trim(after);
    name = !after.empty() ? after : before;
    return amount > 0;
}

ItemTracking::Have ItemTracking::OfMaterial(const uint32_t slot)
{
    const auto& now = Count();
    const auto found = now.materials.find(slot);
    return found != now.materials.end() ? found->second : Have{};
}

ItemTracking::Have ItemTracking::OfCollectable(const std::string& name)
{
    const auto wanted = Lower(name);
    Have have;
    for (const auto& [item, count] : Count().named) {
        if (Names(item, wanted)) {
            have.carried += count.carried;
            have.stored += count.stored;
        }
    }
    return have;
}

uint32_t ItemTracking::SampleOfMaterial(const uint32_t slot)
{
    const auto& now = Count();
    const auto found = now.material_sample.find(slot);
    return found != now.material_sample.end() ? found->second.first : 0;
}

uint32_t ItemTracking::SampleOfCollectable(const std::string& name)
{
    const auto wanted = Lower(name);
    for (const auto& [item, kept] : Count().named_sample) {
        if (Names(item, wanted)) {
            return kept.first;
        }
    }
    return 0;
}

namespace {
    // the materials' models, by their slots (GWCA's item ids); 0 for the slots no material uses
    constexpr uint32_t material_models[] = {921, 948, 940, 953, 954, 925, 946, 0, 955, 929, 934, 933, 941, 926, 927, 928, 930, 949, 950,
                                            923, 931, 932, 937, 938, 935, 936, 922, 945, 0, 939, 942, 943, 944, 951, 952, 956, 6532, 6533};

    std::string WithCommas(const uint32_t value)
    {
        auto digits = std::to_string(value);
        for (auto at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), ",");
        }
        return digits;
    }
} // namespace

void ItemTracking::MaterialTooltip(const uint32_t slot, const uint32_t file, const std::string& note)
{
    if (const auto item = GW::Items::GetItemById(SampleOfMaterial(slot))) {
        InventoryWindow::ShopTooltip(item, note.c_str());
        return;
    }
    // none to show: the same panel, from what is known of the material
    GwTooltip::Panel panel;
    panel.icon = Picture(file);
    const auto& name = InventoryWindow::ShopText(ItemTools::MaterialLabel(static_cast<GW::Constants::MaterialSlot>(slot)));
    panel.name = name.empty() ? std::string("Material") : name;
    const bool common = slot <= static_cast<uint32_t>(GW::Constants::MaterialSlot::Feather);
    panel.lines.push_back({{{common ? "Common crafting material" : "Rare crafting material", IM_COL32(70, 230, 60, 255)}}, 4.f});
    panel.lines.push_back({{{"Material", IM_COL32_WHITE}}, 8.f});
    if (const auto price = slot < std::size(material_models) && material_models[slot] ? Prices::ForMaterialModel(material_models[slot]) : 0u) {
        panel.lines.push_back({{{std::format("Trader pays {} gold{}", WithCommas(price), common ? " for 10" : ""), IM_COL32(242, 190, 80, 255)}}, 8.f});
    }
    if (!note.empty()) {
        panel.lines.push_back({{{note, IM_COL32(255, 176, 128, 255)}}, 8.f});
    }
    GwTooltip::Show({panel});
}

ImU32 ItemTracking::AmountColor(const uint32_t amount, const Have have)
{
    if (have.carried >= amount) {
        return IM_COL32(120, 225, 90, 255);
    }
    if (have.carried + have.stored >= amount) {
        return IM_COL32(255, 214, 92, 255);
    }
    return IM_COL32(255, 72, 56, 255);
}

ItemTracking::Have ItemTracking::OfGold()
{
    return Count().gold;
}

bool ItemTracking::Ready(const Entry& entry)
{
    for (const auto& material : entry.materials) {
        if (OfMaterial(material.slot).carried < material.amount) {
            return false;
        }
    }
    if (entry.collect_amount && OfCollectable(entry.collect).carried < entry.collect_amount) {
        return false;
    }
    return OfGold().carried >= entry.gold;
}
