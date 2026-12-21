#include "../core/Common.h"
#include "VendorWindow.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include "../core/BuildRules.h"
#include "../core/EncString.h"
#include "../core/ItemSearch.h"
#include "../core/ItemTracking.h"
#include "../core/Log.h"
#include "../core/SkillTooltip.h"
#include <GWCA/GameEntities/Frame.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MerchantMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Fonts.h"
#include "../core/GameTooltip.h"
#include "../core/GwTooltip.h"
#include "../core/GameDat.h"
#include "../core/GameData.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/GwUi.h"
#include "../ui/HudLayout.h"
#include "../ui/TextSizes.h"
#include "InventoryWindow.h"
#include "ItemTools.h"

namespace VendorWindow {
namespace {
    using Frame = GW::UI::Frame;
    using Trade = GW::Merchant::TransactionType;
    using Msg = GW::UI::UIMessage;
    using GW::UI::GetChildFrame;
    enum class Mode { Buy, Craft, Customize, Sell, Learn, Exchange };
    enum class Action { Select, Submit, Quick, Switch, Close, Native, Junk, Confirm, Cancel, Quote, Filter };
    constexpr unsigned rune_filters = 11;
    using Material = GW::Constants::MaterialSlot;
    struct Ingredient {
        Material slot;
        uint32_t amount;
        uint32_t file;
        bool missing;
    };
    struct Row {
        uint32_t id, model, frame, quantity, bag;
        std::optional<unsigned> price;
        bool estimated = false;
        std::vector<Ingredient> ingredients{};
        unsigned attribute = 0;
        bool known = false;
    };
    struct Shop {
        uint32_t vendor = 0, page = 0, selected = 0, funds = 0;
        std::vector<Mode> tabs;
        size_t active = 0;
        std::vector<Row> rows;
        bool can_submit = false, busy = false, selection_failed = false;
        uint32_t question = 0;
        Row sale{};
        bool trader = false, can_quote = false, quoting = false;
        unsigned lot = 1;
        bool runes = false;
        bool profession_ready = false;
        unsigned filter = 0;
        std::string selection, cost, description;
        std::optional<unsigned> skill_points;
    };
    struct Command {
        Action action;
        uint32_t vendor, page;
        size_t tab;
        Row row;
        std::string selection{}, cost{};
    };
    // Only the game thread touches native controls. A draw never retains a frame pointer.
    std::mutex guard;
    Shop snapshot;
    std::optional<Command> command;
    std::optional<Command> double_click;
    ULONGLONG double_click_until = 0;
    // Let the game own input while a native confirmation or quantity picker is up.
    uint32_t confirming = 0;
    std::optional<Command> rare_sale;
    std::vector<uint32_t> before_submit;
    uint32_t prompt = 0;
    bool was_disabled = false;
    ULONGLONG submitted_at = 0;
    GW::HookEntry entry, opened_entry;
    uint32_t hidden = 0, bypass = 0;
    uint32_t collector_vendor = 0;
    uint32_t pending_item = 0;
    std::string pending_skill;
    ULONGLONG selection_time = 0;
    ULONGLONG refresh = 0, cooldown = 0;
    std::atomic<uint32_t> native_hover = 0;
    // A trader's server price applies to just one selection and one lot.
    struct Quote {
        uint32_t vendor = 0, page = 0, item = 0;
        ULONGLONG until = 0;
        std::optional<unsigned> price{};
    } quote;
    uint32_t trader_selection = 0;
    // Keep only the material identity across a sale. The native list can rebuild
    // its controls and the server requires a new quote for every lot.
    struct MaterialSale {
        uint32_t vendor = 0, page = 0, id = 0, model = 0, quantity = 0, lot = 0;
        ULONGLONG until = 0;
        bool complete = false;
    } material_sale;

    const Row* NextMaterialStack(const Shop& shop, const MaterialSale& sale)
    {
        const Row* other = nullptr;
        for (const auto& row : shop.rows) {
            if (!row.bag || row.model != sale.model || row.quantity < sale.lot)
                continue;
            if (row.id == sale.id)
                return row.quantity < sale.quantity ? &row : nullptr; // still waiting for the bag update
            if (!other)
                other = &row;
        }
        return other;
    }
    unsigned rune_filter = 0;
    bool sync_profession = false;

    bool Valid(Frame* frame)
    {
        return frame && frame->IsCreated() && !frame->IsBeingDestroyed();
    }

    uint32_t Hash(Frame* frame)
    {
        return Valid(frame) ? frame->relation.frame_hash_id : 0;
    }

    uint32_t IconId(Frame* row)
    {
        if (!Valid(row))
            return 0;
        const auto icon = GetChildFrame(row, 0);
        if (Hash(icon) != 1820256588u)
            return 0;
        const auto tip = icon->tooltip_info;
        return tip && tip->payload && tip->payload_len == 8 ? tip->payload[0] : 0;
    }

    void Publish(Shop shop)
    {
        std::lock_guard lock(guard);
        if (!shop.vendor) {
            material_sale = {};
            sync_profession = false;
            quote = {};
            trader_selection = 0;
            pending_skill.clear();
            command.reset();
            double_click.reset();
            rare_sale.reset();
        }
        snapshot = std::move(shop);
    }

    void Restore(Frame* vendor)
    {
        if (Valid(vendor) && vendor->frame_id == hidden && vendor->IsHidden())
            GW::UI::SetFrameVisible(vendor, true);
        hidden = 0;
        confirming = prompt = 0;
        pending_item = 0;
        refresh = 0;
        Publish({});
    }

    void OnVendor(GW::HookStatus* status, Msg message, void* param, void*)
    {
        if (status->blocked)
            return;
        refresh = 0;
        if (message == Msg::kVendorQuote) {
            const auto response = static_cast<GW::UI::UIPacket::kVendorQuote*>(param);
            if (response && quote.item)
                Log::Log("vendor: quote for %u, expected %u, price %u", response->item_id, quote.item, response->price);
            if (response && quote.item && response->item_id == quote.item && !quote.price && GetTickCount64() < quote.until) {
                if (response->price && response->price <= 100000) {
                    quote.price = response->price;
                    quote.until = GetTickCount64() + 10000;
                }
                else
                    quote = {};
            }
            return;
        }
        pending_item = 0;
        if (message == Msg::kVendorTransComplete || message == Msg::kVendorError || message == Msg::kMapChange || message == Msg::kVendorWindow) {
            if (message == Msg::kVendorTransComplete && material_sale.id && GetTickCount64() < material_sale.until) {
                material_sale.complete = true;
                material_sale.until = GetTickCount64() + 2000;
            }
            else
                material_sale = {};
            quote = {};
            trader_selection = 0;
            confirming = prompt = 0;
        }
        if (message == Msg::kMapChange) {
            hidden = bypass = 0;
            native_hover = 0;
            Publish({});
        }
        if (message == Msg::kVendorWindow)
            bypass = 0;
    }

    bool enabled_last_tick = false;
    uint32_t opening = 0;
    ULONGLONG opening_until = 0;

    // Vendor data arrives after the window can already be painted. Hide
    // supported windows after native creation, before the next game tick.
    void OnOpened(GW::HookStatus* status, Msg, void* param, void*)
    {
        if (!enabled_last_tick || status->blocked || !param || GW::UI::GetIsWorldMapShowing())
            return;
        const auto type = static_cast<GW::UI::UIPacket::kVendorWindow*>(param)->transaction_type;
        if (type != Trade::TraderBuy && type != Trade::MerchantBuy && type != Trade::CrafterBuy &&
            type != Trade::CollectorBuy && type != Trade::SkillTrainer)
            return;
        const auto vendor = GW::UI::GetFrameByLabel(L"Vendor");
        if (!Valid(vendor) || hidden || bypass || !vendor->IsVisible())
            return;
        collector_vendor = type == Trade::CollectorBuy ? vendor->frame_id : 0;
        if (GW::UI::SetFrameVisible(vendor, false)) {
            opening = hidden = vendor->frame_id;
            Log::Log("vendor: hid panel %u on opening", opening);
            opening_until = GetTickCount64() + 450;
            refresh = 0;
        }
    }

    void Incomplete(Frame* vendor, ULONGLONG now)
    {
        refresh = 0;
        if (opening == vendor->frame_id && now < opening_until)
            return;
        if (opening)
            Log::Log("vendor: panel %u did not initialize before first paint", opening);
        opening = 0;
        if (hidden)
            Restore(vendor);
    }

    template<size_t N>
    bool ReadLabel(Frame* label, wchar_t (&buffer)[N], bool multiline, bool encoded = false)
    {
        __try {
            const auto multi = static_cast<GW::MultiLineTextLabelFrame*>(label);
            const auto single = static_cast<GW::TextLabelFrame*>(label);
            const auto value = multiline ? (encoded ? multi->GetEncodedLabel() : multi->GetDecodedLabel())
                                         : (encoded ? single->GetEncodedLabel() : single->GetDecodedLabel());
            if (!value || !*value || wcsnlen(value, N) >= N)
                return false;
            return wcscpy_s(buffer, value) == 0;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Read the displayed denominations instead of guessing a merchant markup.
    std::optional<unsigned> Number(Frame* label)
    {
        if (!Valid(label) || label->template_type != 7)
            return {};
        wchar_t value[128]{};
        if (!ReadLabel(label, value, true) && !ReadLabel(label, value, false))
            return {};
        const auto digits = Text::StripTags(value);
        unsigned result = 0;
        bool found = false;
        for (const auto c : digits) {
            if (c >= L'0' && c <= L'9') {
                found = true;
                result = result * 10 + (c - L'0');
                if (result > 100000)
                    return {};
            }
        }
        return found ? std::optional(result) : std::nullopt;
    }

    std::optional<unsigned> DisplayedPrice(Frame* row)
    {
        auto money = GetChildFrame(row, 5);
        if (Hash(money) != 1852904459u)
            money = GetChildFrame(row, 4);
        if (Hash(money) != 1852904459u)
            return {};
        const auto denomination = [&](unsigned offset) -> std::optional<unsigned> {
            const auto label = GetChildFrame(money, offset);
            if (!Valid(label))
                return offset == 3 ? std::optional(0u) : std::nullopt;
            return label->IsHidden() ? std::optional(0u) : Number(label);
        };
        const auto gold = denomination(2);
        const auto platinum = denomination(3);
        if (!gold || !platinum || *gold >= 1000 || *platinum > 100)
            return {};
        return *gold + *platinum * 1000;
    }

    std::optional<unsigned> Price(Frame* row, Mode mode, const GW::Item* item)
    {
        if (mode == Mode::Sell)
            return item->value * std::max<unsigned>(1, item->quantity);
        if (mode == Mode::Craft) {
            if (const auto formula = GW::Items::GetItemFormula(item))
                return formula->gold_cost;
        }
        return DisplayedPrice(row);
    }

    bool Trainer(Frame* page)
    {
        return Valid(page) && Hash(GetChildFrame(page, 0)) == 4162812990u &&
               Hash(GetChildFrame(page, 1)) == 784833442u && Hash(GetChildFrame(page, 3)) == 1746895597u;
    }

    bool Collector(Frame* page)
    {
        // Collector controls are anonymous. Require the complete layout before
        // using offsets 6 and 7 for Exchange and Goodbye.
        if (!Valid(page) || Hash(GetChildFrame(page, 6)) || Hash(GetChildFrame(page, 7)))
            return false;
        // Before the first paint some controls have no template yet. Accept
        // those only on the exact vendor that announced a collector exchange.
        const auto tabs = page->relation.GetParent();
        const auto vendor = Valid(tabs) ? tabs->relation.GetParent() : nullptr;
        const bool announced = Valid(vendor) && vendor->frame_id == collector_vendor;
        constexpr unsigned types[]{7, 7, 7, 5, 1, 0, 7, 7};
        for (unsigned i = 0; i < std::size(types); ++i) {
            const auto part = GetChildFrame(page, i);
            if (!Valid(part) || (part->template_type != types[i] && !(announced && !part->template_type)))
                return false;
        }
        return Hash(GetChildFrame(page, 5, 0)) == 1820256588u;
    }

    std::string LabelText(Frame* label, EncString& decoder, bool multiline = false)
    {
        if (!Valid(label) || (label->template_type && label->template_type != 7))
            return {};
        wchar_t value[512]{};
        // A hidden label may never be painted, so decode its source independently.
        if (ReadLabel(label, value, multiline, true)) {
            decoder.reset(value);
            return decoder.string();
        }
        if (ReadLabel(label, value, multiline))
            return Text::Utf8(Text::StripTags(value));
        return {};
    }

    Frame* Descendant(Frame* parent, std::initializer_list<unsigned> path)
    {
        for (const auto offset : path) {
            if (!Valid(parent))
                return nullptr;
            parent = GetChildFrame(parent, offset);
        }
        return Valid(parent) ? parent : nullptr;
    }

    // The trainer owns the offer list. Only take direct entries of its
    // attribute groups, never the character's entire skill catalogue.
    bool SkillRow(Frame* row, Frame* list)
    {
        if (!Valid(row) || !list || !row->child_offset_id || row->child_offset_id >= GW::SkillbarMgr::GetSkillCount())
            return false;
        const auto group = row->relation.GetParent();
        if (!Valid(group) || group->child_offset_id != 1)
            return false;
        const auto section = group->relation.GetParent();
        return Valid(section) && section->relation.GetParent() == list;
    }

    void CollectSkills(Frame* page, Shop& shop)
    {
        const auto list = Descendant(page, {3, 0, 0, 0});
        if (!list)
            return;
        for (uint32_t i = 1; i < 8192; ++i) {
            const auto frame = GW::UI::GetFrameById(i);
            if (!SkillRow(frame, list))
                continue;
            const auto id = static_cast<GW::Constants::SkillID>(frame->child_offset_id);
            const auto data = GW::SkillbarMgr::GetSkillConstantData(id);
            if (!data || !data->name)
                continue;
            Row offer{frame->child_offset_id, 0, i, 1, 0, std::nullopt};
            offer.attribute = static_cast<unsigned>(data->attribute);
            offer.known = GW::SkillbarMgr::GetIsSkillLearnt(id) && id != GW::Constants::SkillID::Signet_of_Capture;
            shop.rows.push_back(offer);
        }
    }

    Frame* QuoteButton(Frame* page)
    {
        const auto button = GetChildFrame(page, 14);
        if (Hash(button) == 1926171428u)
            return button;
        const auto sell = GetChildFrame(page, 2);
        return Hash(sell) == 1926171428u ? sell : nullptr;
    }

    Frame* Button(Frame* page, bool close)
    {
        if (!Valid(page))
            return nullptr;
        if (Trainer(page))
            return GetChildFrame(page, close ? 1 : 0);
        if (Collector(page))
            return GetChildFrame(page, close ? 7 : 6);
        if (QuoteButton(page)) {
            const bool buy = Hash(GetChildFrame(page, 1)) == 1532320307u;
            const auto button = GetChildFrame(page, buy ? (close ? 2 : 1) : (close ? 1 : 3));
            return Hash(button) == (close ? 3738633661u : buy ? 1532320307u : 3461553848u) ? button : nullptr;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto button = GetChildFrame(page, i);
            // Inactive tabs can have template type zero until first displayed.
            if (Valid(button) && (Hash(button) == 3738633661u) == close)
                return button;
        }
        return nullptr;
    }

    bool Pages(Frame* tabs, Shop& shop)
    {
        if (!Valid(tabs))
            return false;
        bool found = false;
        for (unsigned i = 0; i < 3; ++i) {
            const auto page = GetChildFrame(tabs, i);
            if (!Valid(page))
                break;
            const bool trader = QuoteButton(page) != nullptr;
            if (i && shop.trader != trader)
                return false;
            shop.trader = trader;
            const auto action = Hash(Button(page, false));
            Mode mode;
            if (!i && Trainer(page))
                mode = Mode::Learn;
            else if (!i && Collector(page))
                mode = Mode::Exchange;
            else if (action == 1517397806u)
                mode = Mode::Craft;
            else if (action == 731118013u)
                mode = Mode::Customize;
            else if (action == 3461553848u)
                mode = Mode::Sell;
            else if (i == 0 && action == 1532320307u && Button(page, true))
                mode = Mode::Buy;
            else
                return false;
            shop.tabs.push_back(mode);
            if (page->IsVisible()) {
                shop.active = i;
                shop.page = page->frame_id;
                found = true;
            }
        }
        return found && !shop.tabs.empty();
    }

    Frame* Detail(Frame* page)
    {
        if (QuoteButton(page))
            return GetChildFrame(page, Hash(GetChildFrame(page, 1)) == 1532320307u ? 17 : 5);
        const auto detail = GetChildFrame(page, 2);
        return Hash(detail) == 2704211171u ? detail : GetChildFrame(page, 4);
    }

    // Model files from the material traders. Stream one is the same icon
    // the inventory uses, including materials the character doesn't own.
    constexpr std::array<uint32_t, static_cast<size_t>(Material::Count)> material_files = {
        19658, 19672, 123468, 23701, 23704, 19661, 19669, 0, 19675, 86521,
        86526, 86525, 144552, 144545, 152691, 144548, 86522, 144558, 152698, 86519,
        86523, 86524, 86529, 86530, 86527, 86528, 86518, 152697, 0, 196999,
        144555, 152695, 152696, 86533, 152702, 152705, 175553, 175554
    };

    // Rune models are shared by attributes of one grade and profession. The
    // model IDs below are the item portion of the upgrade keys in Prices.cpp.
    unsigned RuneFilter(const GW::Item* item)
    {
        struct Family {
            unsigned minor, major, superior, first_insignia, last_insignia;
        };
        constexpr Family families[rune_filters]{
            {0x0387,0x15b6,0x15b7,0x4ad0,0x4ad4}, // Warrior
            {0x0388,0x15b8,0x15b9,0x4ad5,0x4ada}, // Ranger
            {0x0386,0x15b4,0x15b5,0x4acd,0x4acf}, // Monk
            {0x0384,0x15b0,0x15b1,0x4ac2,0x4ac7}, // Necromancer
            {0x0383,0x0e1c,0x15ad,0x4ab8,0x4aba}, // Mesmer
            {0x0385,0x15b2,0x15b3,0x4ac8,0x4acc}, // Elementalist
            {0x18b4,0x18b5,0x18b6,0x4ab4,0x4ab7}, // Assassin
            {0x18b7,0x18b8,0x18b9,0x4add,0x4adf}, // Ritualist
            {0x3cbc,0x3cbd,0x3cbe,0x4ae0,0x4ae0}, // Paragon
            {0x3cb9,0x3cba,0x3cbb,0x4adb,0x4adc}, // Dervish
            {0x0382,0x15ae,0x15af,0x4abb,0x4ac1}, // Universal
        };
        const auto id = item->model_id;
        for (unsigned i = 0; i < rune_filters; ++i) {
            const auto& f = families[i];
            if (id == f.minor || id == f.major || id == f.superior ||
                (id >= f.first_insignia && id <= f.last_insignia))
                return i;
        }
        return item->profession >= 1 && item->profession <= 10 ? item->profession - 1u : 10u;
    }

    bool RuneBuy(const Shop& shop)
    {
        return shop.runes && !shop.active;
    }

    void CollectRows(Frame* page, Shop& shop)
    {
        const auto mode = shop.tabs[shop.active];
        auto files = material_files;
        std::array<uint32_t, material_files.size()> carried{};
        if (mode == Mode::Craft) {
            for (unsigned index = 1; index <= 4; ++index) {
                const auto bag = GW::Items::GetBag(static_cast<GW::Constants::Bag>(index));
                if (!bag || !bag->items.valid())
                    continue;
                for (const auto item : bag->items) {
                    if (!item || item->type != GW::Constants::ItemType::Materials_Zcoins)
                        continue;
                    const auto slot = static_cast<size_t>(GW::Items::GetMaterialSlot(item));
                    if (slot < carried.size()) {
                        carried[slot] += item->quantity;
                        if (item->model_file_id)
                            files[slot] = item->model_file_id;
                    }
                }
            }
        }
        const bool bags = mode == Mode::Sell || mode == Mode::Customize;
        const auto panel = bags ? GetChildFrame(page, shop.trader ? 6 : 3) : page;
        if (!Valid(panel))
            return;
        const auto scroll = GetChildFrame(panel, mode == Mode::Exchange ? 4 : shop.trader && !bags ? 18 : 2);
        if (!Valid(scroll))
            return;
        const auto inner = GetChildFrame(scroll, 0);
        const auto list = Valid(inner) ? GetChildFrame(inner, 0) : nullptr;
        if (!Valid(list))
            return;
        const auto add = [&](Frame* group, const GW::Item* item, unsigned bag) {
            if (!item || !item->item_id || !Valid(group))
                return;
            const auto row = GetChildFrame(group, item->item_id);
            if (!Valid(row) || Hash(GetChildFrame(row, 0)) != 1820256588u)
                return;
            // Catalog rows can be hidden by the native profession filter.
            // Selection and quote dispatch recheck visibility independently.
            if (RuneBuy(shop) ? (item->bag || RuneFilter(item) != shop.filter) : row->IsHidden())
                return;
            if (RuneBuy(shop) && row->IsVisible())
                shop.profession_ready = true;
            Row offer{item->item_id, item->model_id, row->frame_id, item->quantity, bag,
                      shop.trader || mode == Mode::Exchange ? std::nullopt : Price(row, mode, item)};
            if (shop.trader) {
                offer.price = item->item_id == shop.selected ? quote.price : std::nullopt;
                if (item->item_id == shop.selected && item->type == GW::Constants::ItemType::Materials_Zcoins &&
                    static_cast<unsigned>(GW::Items::GetMaterialSlot(item)) <= 11)
                    shop.lot = 10;
            }
            else if (mode == Mode::Buy && !offer.price && item->value) {
                // Ordinary merchants normally charge twice resale. Discounts can vary.
                offer.price = 2u * item->value;
                offer.estimated = true;
            }
            if (mode == Mode::Craft) {
                const auto recipe = GW::Items::GetItemFormula(item);
                if (recipe && recipe->material_cost_buffer && recipe->material_cost_count <= 32) {
                    for (uint32_t i = 0; i < recipe->material_cost_count; ++i) {
                        const auto& cost = recipe->material_cost_buffer[i];
                        const auto slot = static_cast<size_t>(cost.material);
                        if (cost.amount && slot < files.size())
                            offer.ingredients.push_back({cost.material, cost.amount, files[slot], carried[slot] < cost.amount});
                    }
                }
            }
            shop.rows.push_back(std::move(offer));
        };
        if (bags) {
            for (unsigned index = 1; index <= 5; ++index) {
                const auto bag = GW::Items::GetBag(static_cast<GW::Constants::Bag>(index));
                if (!bag || !bag->items.valid())
                    continue;
                const auto group = GetChildFrame(list, 7 + index);
                for (const auto item : bag->items)
                    add(group, item, index);
            }
        }
        else {
            const auto type = mode == Mode::Exchange ? Trade::CollectorBuy : shop.trader ? Trade::TraderBuy : mode == Mode::Craft ? Trade::CrafterBuy : Trade::MerchantBuy;
            const auto count = GW::Merchant::GetMerchantItems(type);
            if (count > 2048)
                return;
            if (count) {
                std::vector<uint32_t> ids(count);
                ids.resize(std::min(count, GW::Merchant::GetMerchantItems(type, count, ids.data())));
                for (const auto id : ids)
                    add(list, GW::Items::GetItemById(id), 0);
            }
            if (shop.rows.empty()) {
                if (const auto items = GW::Items::GetItemArray(); items && items->valid()) {
                    for (const auto item : *items) {
                        if (item && !item->bag)
                            add(list, item, 0);
                    }
                }
            }
        }
    }

    bool InPage(Frame* row, Frame* page)
    {
        for (int i = 0; i < 8 && Valid(row); ++i) {
            if (row == page)
                return true;
            row = GW::UI::GetParentFrame(row);
        }
        return false;
    }

    bool DialogFrame(Frame* frame, Frame* vendor)
    {
        if (!Valid(frame) || !frame->IsVisible() || frame == vendor)
            return false;
        const auto parent = frame->relation.GetParent();
        return frame->template_type == 4 || parent == vendor || parent == vendor->relation.GetParent();
    }

    void Submit(Frame* vendor, Frame* button, const Command* rare)
    {
        const auto id = vendor->frame_id;
        if (rare) {
            rare_sale = *rare;
            submitted_at = GetTickCount64();
            cooldown = submitted_at + 500;
            GW::UI::ButtonClick(button);
            return;
        }
        before_submit.clear();
        for (uint32_t i = 1; i < 8192; ++i) {
            const auto frame = GW::UI::GetFrameById(i);
            if (Valid(frame) && frame->IsVisible())
                before_submit.push_back(i);
        }
        confirming = id;
        prompt = 0;
        was_disabled = false;
        submitted_at = GetTickCount64();
        cooldown = submitted_at + 500;
        // Never answer a confirmation on the player's behalf.
        GW::UI::ButtonClick(button);
    }

    // The rare-item question is a child of Sell, so hiding the shop also hides
    // its buttons. Mirror the question and forward only an explicit answer.
    bool SaleQuestion(Frame* vendor, Frame* page, const Shop& shop, const std::optional<Command>& answer)
    {
        if (!rare_sale)
            return false;
        const auto sale = *rare_sale;
        if (sale.vendor != shop.vendor || sale.page != shop.page || shop.tabs[shop.active] != Mode::Sell) {
            rare_sale.reset();
            return false;
        }
        const auto dialog = GetChildFrame(page, 6);
        if (!Valid(dialog) || !dialog->IsVisible()) {
            if (GetTickCount64() - submitted_at < 400)
                return true;
            rare_sale.reset();
            return false;
        }
        const auto yes = GetChildFrame(dialog, 6);
        const auto no = GetChildFrame(dialog, 4);
        const auto& row = sale.row;
        const auto item = GW::Items::GetItemById(row.id);
        const auto source = GW::UI::GetFrameById(row.frame);
        if (!Valid(yes) || !Valid(no) || !yes->IsVisible() || !no->IsVisible() ||
            !Valid(GetChildFrame(dialog, 0)) || !Valid(GetChildFrame(dialog, 1)) ||
            !item || !item->bag || static_cast<unsigned>(item->bag->bag_id()) != row.bag ||
            item->model_id != row.model || item->quantity != row.quantity || shop.selected != row.id ||
            !InPage(source, page) || IconId(source) != row.id || Price(source, Mode::Sell, item) != row.price) {
            rare_sale.reset();
            bypass = shop.vendor;
            Restore(vendor);
            return true;
        }
        if (answer && answer->vendor == shop.vendor && answer->page == shop.page &&
            answer->tab == dialog->frame_id && answer->row.id == row.id &&
            (answer->action == Action::Confirm || answer->action == Action::Cancel)) {
            const auto button = answer->action == Action::Confirm ? yes : no;
            if (!button->IsDisabled()) {
                rare_sale.reset();
                cooldown = GetTickCount64() + 500;
                GW::UI::ButtonClick(button);
                std::lock_guard lock(guard);
                snapshot.question = 0;
                snapshot.busy = true;
                snapshot.can_submit = false;
            }
        }
        else {
            std::lock_guard lock(guard);
            snapshot.question = dialog->frame_id;
            snapshot.sale = row;
        }
        return true;
    }

    bool WaitingForDialog(Frame* vendor, ULONGLONG now)
    {
        if (!confirming)
            return false;
        if (vendor->frame_id != confirming) {
            confirming = 0;
            return false;
        }
        if (!prompt && !was_disabled) {
            if (now - submitted_at < 50)
                return false;
            for (uint32_t i = 1; i < 8192; ++i) {
                const auto frame = GW::UI::GetFrameById(i);
                if (!Valid(frame) || !frame->IsVisible() || std::binary_search(before_submit.begin(), before_submit.end(), i))
                    continue;
                const auto parent = frame->relation.GetParent();
                Log::Log("vendor: new frame %u hash %u parent %u offset %u template %u nested %d", i,
                         Hash(frame), parent ? parent->frame_id : 0u, frame->child_offset_id, frame->template_type, InPage(frame, vendor));
                if (!prompt && (frame->template_type == 4 || parent == vendor))
                    prompt = i;
            }
            was_disabled = vendor->IsDisabled();
            if (!prompt && !was_disabled) {
                confirming = 0;
                return false;
            }
            Log::Log("vendor: prompt %u disabled %d", prompt, was_disabled);
            if (prompt && InPage(GW::UI::GetFrameById(prompt), vendor)) {
                // A child prompt cannot be shown independently of its parent.
                GW::UI::SetFrameVisible(vendor, true);
            }
            Publish({});
        }
        if (vendor->IsDisabled() || (prompt && DialogFrame(GW::UI::GetFrameById(prompt), vendor)))
            return true;
        confirming = 0;
        return false;
    }

    // Only the visible native list can receive row presses.
    bool PressControl(Frame* control, float offset)
    {
        if (!Valid(control) || !control->IsVisible() || control->IsDisabled())
            return false;
        struct Press {
            uint32_t button = 0, double_click = 0;
            float x, y;
            uint32_t flags[4] = {1, 1, 0, 0};
        } press{0, 0, offset, offset};
        return GW::UI::SendFrameUIMessage(control, Msg::kMouseClick, &press);
    }

    void Execute(const Command& cmd, Frame* vendor, Frame* tabs, Frame* page, const Shop& shop)
    {
        if (cmd.vendor != vendor->frame_id || hidden != cmd.vendor || cmd.page != page->frame_id)
            return;
        material_sale = {};
        if (cmd.action == Action::Native) {
            bypass = cmd.vendor;
            Restore(vendor);
            return;
        }
        if (cmd.action == Action::Close) {
            if (const auto close = Button(page, true))
                GW::UI::ButtonClick(close);
            return;
        }
        if (cmd.action == Action::Switch && cmd.tab < shop.tabs.size()) {
            // A background junk sale can be waiting for Sell to become visible.
            pending_item = 0;
            quote = {};
            trader_selection = 0;
            static_cast<GW::TabsFrame*>(tabs)->ChooseTab(static_cast<uint32_t>(cmd.tab));
            return;
        }
        if (shop.busy)
            return;
        if (cmd.action == Action::Filter && shop.runes && cmd.tab < rune_filters) {
            quote = {};
            trader_selection = 0;
            rune_filter = static_cast<unsigned>(cmd.tab);
            sync_profession = true;
            if (shop.active)
                static_cast<GW::TabsFrame*>(tabs)->ChooseTab(0u);
            return;
        }
        const auto mode = shop.tabs[shop.active];
        if (cmd.action == Action::Junk && !shop.trader && mode == Mode::Sell && shop.tabs.front() == Mode::Buy) {
            ItemTools::SellMarked(cmd.vendor);
            return;
        }
        const auto& wanted = cmd.row;
        const auto row = GW::UI::GetFrameById(wanted.frame);
        if (mode == Mode::Learn) {
            if (!SkillRow(row, Descendant(page, {3, 0, 0, 0})) || row->child_offset_id != wanted.id ||
                row->IsHidden() || row->IsDisabled())
                return;
            if (cmd.action == Action::Select) {
                pending_skill = cmd.selection;
                selection_time = GetTickCount64();
                PressControl(row, 4.f);
            }
            else if (cmd.action == Action::Submit && shop.can_submit && !cmd.selection.empty() && pending_skill.empty() &&
                     cmd.selection == shop.selection && cmd.cost == shop.cost && !shop.cost.empty())
                Submit(vendor, Button(page, false), nullptr);
            return;
        }
        const auto item = GW::Items::GetItemById(wanted.id);
        if (!item || item->model_id != wanted.model || item->quantity != wanted.quantity ||
            (wanted.bag && (!item->bag || static_cast<unsigned>(item->bag->bag_id()) != wanted.bag)) ||
            !InPage(row, page) ||
            row->child_offset_id != wanted.id || IconId(row) != wanted.id)
            return;
        if (RuneBuy(shop) && (wanted.bag || item->bag || RuneFilter(item) != shop.filter || vendor->IsDisabled()))
            return;
        if (row->IsDisabled() || row->IsHidden())
            return;
        if (cmd.action == Action::Select) {
            quote = {};
            if (!shop.trader) {
                pending_item = wanted.id;
                selection_time = GetTickCount64();
            }
            if (PressControl(row, 4.f) && shop.trader)
                trader_selection = wanted.id;
        }
        else if (shop.trader) {
            if (wanted.id != shop.selected || (mode == Mode::Sell) != (wanted.bag != 0))
                return;
            if (cmd.action == Action::Quote && shop.can_quote) {
                quote = {shop.vendor, shop.page, wanted.id, GetTickCount64() + 4000};
                const bool sent = GW::UI::ButtonClick(QuoteButton(page));
                if (!sent)
                    quote = {};
                Log::Log("vendor: native quote for %u, sent %d", wanted.id, sent);
            }
            else if (cmd.action == Action::Submit && shop.can_submit && wanted.price && quote.price == wanted.price) {
                quote = {};
                if (mode == Mode::Sell && item->GetIsMaterial() && GW::Items::GetMaterialSlot(item) != Material::Count)
                    material_sale = {shop.vendor, shop.page, wanted.id, wanted.model, wanted.quantity, shop.lot, GetTickCount64() + 10000};
                Submit(vendor, Button(page, false), nullptr);
            }
        }
        else if (mode == Mode::Exchange && cmd.action == Action::Submit && shop.can_submit &&
                 wanted.id == shop.selected && cmd.cost == shop.cost)
            Submit(vendor, Button(page, false), nullptr);
        else if (cmd.action == Action::Submit && shop.can_submit && wanted.id == shop.selected && wanted.price) {
            const auto price = Price(row, mode, item);
            if (price == wanted.price || (!price && mode == Mode::Buy && wanted.estimated && wanted.price == 2u * item->value))
                Submit(vendor, Button(page, false), mode == Mode::Sell && (item->interaction & 0x20010u) ? &cmd : nullptr);
        }
    }
} // namespace

bool Owns(uint32_t frame_id) { return hidden && hidden == frame_id; }

void Init()
{
    GW::UI::RegisterUIMessageCallback(&opened_entry, Msg::kVendorWindow, OnOpened, 0x8000);
    for (const auto message : {Msg::kVendorWindow, Msg::kMapChange, Msg::kVendorItems, Msg::kVendorQuote, Msg::kVendorTransComplete,
                               Msg::kVendorError})
        GW::UI::RegisterUIMessageCallback(&entry, message, OnVendor);
}

void Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&opened_entry);
    GW::UI::RemoveUIMessageCallback(&entry);
    Restore(GW::UI::GetFrameByLabel(L"Vendor"));
}

void Update(bool enabled)
{
    enabled_last_tick = enabled;
    const auto vendor = GW::UI::GetFrameByLabel(L"Vendor");
    if (!Valid(vendor) || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        native_hover = 0;
        if (hidden)
            Publish({});
        hidden = bypass = opening = collector_vendor = 0;
        confirming = 0;
        pending_item = 0;
        return;
    }
    if (!enabled || vendor->frame_id == bypass || GW::UI::GetIsWorldMapShowing()) {
        native_hover = 0;
        if (hidden)
            Restore(vendor);
        return;
    }
    const auto now = GetTickCount64();
    if (WaitingForDialog(vendor, now))
        return;
    if (Owns(vendor->frame_id) && vendor->IsVisible())
        GW::UI::SetFrameVisible(vendor, false);
    std::optional<Command> request;
    {
        std::lock_guard lock(guard);
        request.swap(command);
        if (request || now >= double_click_until)
            double_click.reset();
        else if (double_click)
            request = double_click;
        if (request && request->action == Action::Quick) {
            request->action = snapshot.trader ? Action::Quote : Action::Submit;
            double_click = request;
            double_click_until = now + 450;
        }
    }
    if (!Owns(vendor->frame_id)) {
        const auto tip = GW::UI::GetCurrentTooltip();
        const auto item = tip && tip->payload_len == 8 && tip->payload && tip->bit_field == 0x1000
            ? GW::Items::GetItemById(tip->payload[0]) : nullptr;
        const auto hovered = item && vendor->IsVisible() && !item->bag ? item->item_id : 0u;
        if (native_hover.exchange(hovered) != hovered && hovered)
            GameTooltip::Hide();
    }
    if (!request && now < refresh)
        return;
    refresh = now + 120;
    Shop shop;
    shop.vendor = vendor->frame_id;
    const auto tabs = GetChildFrame(vendor, 0);
    if (!Pages(tabs, shop) || (!Owns(shop.vendor) && !vendor->IsVisible())) {
        Incomplete(vendor, now);
        return;
    }
    const auto page = GetChildFrame(tabs, static_cast<unsigned>(shop.active));
    const auto action = Button(page, false);
    const auto mode = shop.tabs[shop.active];
    const auto detail = mode == Mode::Exchange ? GetChildFrame(page, 5) : mode == Mode::Learn ? nullptr : Detail(page);
    static EncString offer_name, offer_cost, collector_text, collector_need, collector_count;
    shop.selected = IconId(detail);
    if (mode == Mode::Learn) {
        const auto title = Descendant(page, {3, 4, 7});
        shop.selection = LabelText(title, offer_name);
        const auto cost = GetChildFrame(page, 4);
        shop.cost = LabelText(cost, offer_cost, true);
        if (const auto world = GW::GetWorldContext())
            shop.skill_points = world->current_skill_points;
    }
    if (mode == Mode::Exchange) {
        shop.description = LabelText(GetChildFrame(page, 2), collector_text, true);
        shop.cost = LabelText(GetChildFrame(page, 1), collector_need);
        if (shop.cost.empty()) {
            const auto count = LabelText(GetChildFrame(page, 0), collector_count);
            if (!count.empty())
                shop.cost = count + " required";
        }
    }
    if (shop.trader) {
        // Before a quote the game hides the detail icon behind instructions.
        // A click can request a quote, but only a matching server reply can enable a trade.
        if (!shop.selected || !detail->IsVisible())
            shop.selected = trader_selection;
        const auto buy = GetChildFrame(tabs, 0);
        shop.runes = Hash(GetChildFrame(buy, 3)) == 3536429428u && Hash(GetChildFrame(buy, 4)) == 2917988747u;
        if (shop.runes && (!Owns(shop.vendor) || opening == shop.vendor)) {
            const auto player = GW::Agents::GetControlledCharacter();
            const unsigned profession = player ? static_cast<unsigned>(player->primary) : 0;
            rune_filter = profession && profession <= 10 ? profession - 1 : 10;
        }
        shop.filter = rune_filter;
    }
    if (RuneBuy(shop) && sync_profession) {
        sync_profession = false;
        // ButtonClick sends down/up. The profession selector needs the
        // distinct click notification addressed to its parent Buy page.
        const auto selector = GetChildFrame(page, 3 + shop.filter);
        const bool sent = Valid(selector) && selector->IsVisible() && !selector->IsDisabled() &&
            static_cast<GW::ButtonFrame*>(selector)->MouseAction(GW::UI::UIPacket::ActionState::MouseClick);
        Log::Log("vendor: profession %u click sent %d", shop.filter, sent);
        refresh = 0;
        return; // the list can be rebuilt during dispatch
    }
    if (RuneBuy(shop))
        shop.selected = trader_selection;
    if (SaleQuestion(vendor, page, shop, request))
        return;
    if (mode != Mode::Learn || pending_skill == shop.selection)
        pending_skill.clear();
    if (!pending_skill.empty()) {
        shop.selection.clear();
        shop.selection_failed = now - selection_time > 500;
    }
    if (mode == Mode::Learn || pending_item == shop.selected)
        pending_item = 0;
    if (pending_item) {
        shop.selected = 0;
        shop.selection_failed = now - selection_time > 500;
    }
    shop.funds = GW::Items::GetGoldAmountOnCharacter();
    shop.busy = ItemTools::SellingJunk() || now < cooldown;
    shop.can_submit = Valid(action) && action->IsVisible() && !action->IsDisabled() && !shop.busy;
    if (!shop.trader || quote.vendor != shop.vendor || quote.page != shop.page ||
        quote.item != shop.selected || now >= quote.until)
        quote = {};
    if (shop.trader) {
        const auto button = QuoteButton(page);
        shop.quoting = quote.item && !quote.price;
        shop.can_quote = shop.selected && !shop.busy && !shop.quoting && button && button->IsVisible() && !button->IsDisabled();
        shop.can_submit = shop.can_submit && quote.price.has_value();
    }
    if (request) {
        if (double_click && pending_item == request->row.id && request->page == shop.page && request->vendor == shop.vendor)
            return;
        double_click.reset();
        Execute(*request, vendor, tabs, page, shop);
        refresh = 0;
        return;
    }
    if (mode == Mode::Learn)
        CollectSkills(page, shop);
    else
        CollectRows(page, shop);
    if (material_sale.id) {
        if (!shop.trader || mode != Mode::Sell || material_sale.vendor != shop.vendor ||
            material_sale.page != shop.page || now >= material_sale.until)
            material_sale = {};
        else if (material_sale.complete && !shop.busy) {
            if (const auto row = NextMaterialStack(shop, material_sale)) {
                // Use the ordinary selection path so the native Get quote button
                // targets the highlighted stack. Never request or accept a price here.
                Execute({Action::Select, shop.vendor, shop.page, shop.active, *row}, vendor, tabs, page, shop);
                refresh = 0;
                return;
            }
        }
    }
    if (shop.runes && !shop.active) {
        static unsigned logged_filter = rune_filters;
        static bool ready = false;
        if (!Owns(shop.vendor) || logged_filter != shop.filter || ready != shop.profession_ready) {
            logged_filter = shop.filter;
            ready = shop.profession_ready;
            Log::Log("vendor: rune filter %u, %zu offers, native stock visible %d", shop.filter, shop.rows.size(), ready);
        }
    }

    if (shop.rows.empty() && (!hidden || (!shop.active && !RuneBuy(shop)))) {
        Incomplete(vendor, now);
        return;
    }
    if (opening || !Owns(shop.vendor)) {
        Log::Log("vendor: panel %u, %zu tabs, %zu rows, %zu estimated prices", shop.vendor, shop.tabs.size(), shop.rows.size(),
                 static_cast<size_t>(std::count_if(shop.rows.begin(), shop.rows.end(), [](const Row& row) { return row.estimated; })));
        if (!Owns(shop.vendor) && !GW::UI::SetFrameVisible(vendor, false))
            return;
        opening = 0;
        hidden = shop.vendor;
        native_hover = 0;
    }
    Publish(std::move(shop));
}

namespace {
    const char* Label(Mode mode)
    {
        switch (mode) {
            case Mode::Learn: return "Buy";
            case Mode::Exchange: return "Exchange";
            case Mode::Buy: return "Buy";
            case Mode::Craft: return "Craft";
            case Mode::Customize: return "Customize";
            case Mode::Sell: return "Sell";
        }
        return "";
    }

    // The material under the mouse in a row's price, while the row is drawn: its own tooltip takes the row's place
    std::optional<Ingredient> hovered_material;

    // A material's own item tooltip, as the bags show it (with what is in the vault), and how many the offer takes
    void MaterialTip(const Ingredient& cost)
    {
        const auto slot = static_cast<uint32_t>(cost.slot);
        const auto have = ItemTracking::OfMaterial(slot);
        ItemTracking::MaterialTooltip(slot, cost.file, std::format("{} needed. You carry {}, and {} are in the vault.", cost.amount, have.carried, have.stored));
    }

    struct Canvas {
        ImDrawList* dl;
        ImVec2 origin;
        float u;
        ImVec2 At(float x, float y) const { return {std::round(origin.x + x * u), std::round(origin.y + y * u)}; }
        void Image(const char* file, float x, float y, float w, float h, ImU32 color = IM_COL32_WHITE,
                   ImVec2 uv0 = {0, 0}, ImVec2 uv1 = {1, 1}) const
        {
            if (const auto art = Textures::FromAsset(file); art && *art)
                dl->AddImage(*art, At(x,y), At(x+w,y+h), uv0, uv1, color);
        }
        void Text(float x, float y, float size, const char* text, ImU32 color = IM_COL32_WHITE) const
        {
            GwUi::ShadowText(dl, Fonts::Quest(), size*u, At(x,y), color, text);
        }
        float Width(const char* text, float size) const
        {
            return Fonts::Quest()->CalcTextSizeA(size*u, FLT_MAX, 0, text).x/u;
        }
        float Money(float right, float y, unsigned value) const
        {
            const auto part = [&](unsigned amount, const char* coin, ImU32 tint) {
                const auto digits = std::to_string(amount);
                right -= 15;
                Image(coin, right, y+1, 15, 14);
                right -= Width(digits.c_str(), TextSizes::bagFooter) + 2;
                Text(right, y, TextSizes::bagFooter, digits.c_str(), tint);
                right -= 7;
            };
            part(value % 1000, "gw2/inventory/coin_gold.png", IM_COL32(239, 191, 99, 255));
            if (value >= 1000)
                part(value / 1000, "gw2/inventory/coin_platinum.png", IM_COL32(213, 221, 225, 255));
            return right;
        }
        // Pack the price from the right so longer names yield to the cost.
        float PriceLine(const Row& row, float right) const
        {
            const float size = TextSizes::bagFooter;
            const float y = (38-size)/2;
            if (row.price && (*row.price || row.ingredients.empty())) {
                right = Money(right,y,*row.price);
                if (row.estimated) {
                    right -= Width("~",size);
                    Text(right,y,size,"~");
                }
            }
            else if (!row.price) {
                right -= Width("See original",13);
                Text(right,12,13,"See original");
            }
            bool plus = !row.price || *row.price != 0;
            for (auto it = row.ingredients.rbegin(); it != row.ingredients.rend(); ++it) {
                const auto digits = std::to_string(it->amount);
                const float width = Width(digits.c_str(),size);
                if (right - width - 18 - (plus ? 15 : 0) < 112) {
                    Text(right-20,10,15,"...");
                    return right-24;
                }
                if (plus) {
                    right -= 15;
                    Text(right+3,12,13,"+");
                }
                plus = true;
                right -= 16;
                // the amount and the picture together are what the mouse points at
                if (ImGui::IsMouseHoveringRect(At(right-width-3,6),At(right+17,32)))
                    hovered_material = *it;
                auto icon = GameDat::Texture(it->file,1);
                if (!icon || !*icon)
                    icon = GameDat::Texture(it->file,0);
                if (icon && *icon)
                    dl->AddImage(*icon,At(right,11),At(right+16,27));
                else {
                    const auto& label = InventoryWindow::ShopText(ItemTools::MaterialLabel(it->slot));
                    if (!label.empty()) {
                        const char* end = nullptr;
                        Fonts::Quest()->CalcTextSizeA(13*u,16*u,0,label.c_str(),nullptr,&end);
                        Text(right,12,13,std::string(label.c_str(),end).c_str());
                    }
                }
                right -= width+2;
                Text(right,y,size,digits.c_str(),ItemTracking::AmountColor(it->amount, ItemTracking::OfMaterial(static_cast<uint32_t>(it->slot))));
            }
            return right;
        }
        void ItemName(const std::string& name, float right, ImU32 color) const
        {
            const float size = TextSizes::vendorItem;
            const float y = (38-size)/2;
            const float room = right-54;
            if (Width(name.c_str(),size) <= room) {
                Text(46,y,size,name.c_str(),color);
                return;
            }
            const char* end = nullptr;
            Fonts::Quest()->CalcTextSizeA(size*u,(room-Width("...",size))*u,0,name.c_str(),nullptr,&end);
            const auto short_name = std::string(name.c_str(),end) + "...";
            Text(46,y,size,short_name.c_str(),color);
        }
        bool Hit(const char* id, float x, float y, float w, float h) const
        {
            ImGui::SetCursorScreenPos(At(x,y));
            return ImGui::InvisibleButton(id, {w*u, h*u});
        }
        bool Button(const char* text, float x, float y, float w, bool enabled) const
        {
            const bool clicked = Hit(text, x, y, w, 22);
            const auto color = !enabled ? IM_COL32(124, 122, 115, 210) : ImGui::IsItemHovered() ? IM_COL32(255, 246, 204, 255) : IM_COL32(222, 213, 190, 255);
            dl->AddRectFilled(At(x,y), At(x+w,y+22), color);
            dl->AddRect(At(x,y), At(x+w,y+22), IM_COL32_BLACK);
            dl->AddText(Fonts::Quest(), 14*u, At(x+(w-Width(text,14))/2, y+4), enabled ? IM_COL32_BLACK : IM_COL32(54,52,48,255), text);
            return enabled && clicked;
        }
    };

    void VendorPaper(const Canvas& c, float tab)
    {
        // Keep the wash at native scale. Reveal its left edge only through the
        // active tab, and let the ink bleed outside the interactive window.
        constexpr auto paper = "gw2/inventory/vendor_wash.png";
        const auto d = c.dl;
        d->PushClipRectFullScreen();
        c.Image(paper,58,56,740,768,IM_COL32_WHITE,{84.f/1024,0},{824.f/1024,.75f});
        c.Image(paper,-26,tab,84,44,IM_COL32_WHITE,
            {0,(tab-56)/1024},{84.f/1024,(tab-12)/1024});
        d->PopClipRect();

        // Darken the stock area without obscuring the spatter beyond the prices.
        d->AddRectFilledMultiColor(c.At(71,114),c.At(574,657),
            IM_COL32(0,0,0,115),IM_COL32(0,0,0,105),IM_COL32(0,0,0,42),IM_COL32(0,0,0,64));
        if (const auto ink = Textures::FromAsset("gw2/inventory/vendor_ink.png"); ink && *ink) {
            d->AddImageQuad(*ink,c.At(575,114),c.At(575,465),c.At(570,465),c.At(570,114));
            d->AddImageQuad(*ink,c.At(587,707),c.At(587,590),c.At(584,590),c.At(584,707));
        }
    }

    void TabArt(const Canvas& c, Mode mode, float y, bool active)
    {
        const auto tint = active ? IM_COL32(255,252,205,255) : IM_COL32(212,208,169,255);
        if (mode == Mode::Sell) {
            for (int i = 0; i < 3; ++i) {
                const auto centre = c.At(38, y+28-5.f*i);
                c.dl->AddEllipseFilled(centre, {11*c.u, 4.5f*c.u}, tint);
                c.dl->AddEllipse(centre, {11*c.u, 4.5f*c.u}, IM_COL32(24,18,14,230));
            }
        }
        else if (mode == Mode::Learn)
            c.Image("gw2/inventory/rail_skills.png",22,y+6,32,32,tint);
        else if (mode == Mode::Buy || mode == Mode::Exchange)
            c.Image("gw2/inventory/vendor_buy.png",22,y+6,32,32,tint);
        else
            c.Image(mode == Mode::Craft ? "gw2/inventory/vendor_craft.png" : "gw2/inventory/vendor_customize.png", 22,y+6,32,32,tint);
    }
} // namespace

void Draw()
{
    static char search[128]{};
    static bool unknown_only = false;
    // Right-click Track: the row its menu is for, and a collector's offer waiting to be selected so that its cost can be read
    static std::optional<Row> track_menu;
    static bool open_track_menu = false;
    static std::optional<std::pair<Row, ULONGLONG>> track_after_select;
    Shop shop;
    {
        std::lock_guard lock(guard);
        shop = snapshot;
    }
    if (!shop.vendor) {
        search[0] = 0;
        if (const auto id = native_hover.load()) {
            if (const auto item = GW::Items::GetItemById(id))
                InventoryWindow::ShopTooltip(item, nullptr);
        }
        return;
    }
    const auto send = [&](Action action, const Row& row = {}, size_t tab = 0) {
        std::lock_guard lock(guard);
        if (!command)
            command = Command{action, shop.vendor, shop.page, tab, row,
                action == Action::Select && shop.tabs[shop.active] == Mode::Learn
                    ? GameData::SkillName(static_cast<GW::Constants::SkillID>(row.id))->string() : shop.selection, shop.cost};
    };
    const auto mode = shop.tabs[shop.active];
    const bool skills = mode == Mode::Learn;
    const bool exchange = mode == Mode::Exchange;
    // what tracking needs: what is offered, and what it costs in materials, collectables and gold
    const bool can_track = !skills && !shop.trader && (mode == Mode::Craft || mode == Mode::Exchange || mode == Mode::Buy);
    const auto track = [&](const Row& row) {
        const auto item = GW::Items::GetItemById(row.id);
        if (!item || item->model_id != row.model)
            return false;
        ItemTracking::Entry offer;
        offer.model = item->model_id;
        offer.icon = ItemTracking::IconFile(item);
        offer.name = InventoryWindow::ShopText(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
        if (offer.name.empty())
            return false;
        offer.vendor = mode == Mode::Craft ? "Crafter" : exchange ? "Collector" : "Merchant";
        offer.map = static_cast<uint32_t>(GW::Map::GetMapID());
        offer.gold = row.price.value_or(0);
        for (const auto& cost : row.ingredients)
            offer.materials.push_back({static_cast<uint32_t>(cost.slot), cost.amount, cost.file});
        if (exchange && !ItemTracking::ParseCollect(shop.cost, offer.collect, offer.collect_amount))
            return false;
        ItemTracking::Add(std::move(offer));
        return true;
    };
    if (track_after_select) {
        const auto& [row, since] = *track_after_select;
        if (!exchange || GetTickCount64() - since > 4000) {
            Log::Log("tracking: could not read what the collector asks for: \"%s\"", shop.cost.c_str());
            track_after_select.reset();
        }
        else if (shop.selected == row.id && !shop.cost.empty() && track(row))
            track_after_select.reset();
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const auto u = std::min({1.f, display.y/780.f, display.x/625.f});
    if (!(u > 0))
        return;
    ImGui::SetNextWindowSize({602*u,750*u});
    ImGui::SetNextWindowPos({std::min(80.f, display.x*.06f), std::max(0.f,(display.y-750*u)*.42f)}, ImGuiCond_FirstUseEver);
    GwUi::PushTheme();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0,0});
    if (ImGui::Begin("Vendor##companion", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse)) {
        const Canvas c{ImGui::GetWindowDrawList(), ImGui::GetWindowPos(), u};
        const auto d = c.dl;
        ImGui::BeginDisabled(shop.question != 0);
        const float tab = 112 + 44.f*static_cast<float>(shop.active);
        VendorPaper(c,tab);
        c.Image("gw2/inventory/title_bar.png",28,39,560,46,IM_COL32_WHITE,{0,0},{.865f,.844f});
        c.Image("gw2/inventory/title_end.png",501,39,88,46,IM_COL32_WHITE,{.1f,.03f},{.875f,.86f});
        c.Text(91,48,30,skills ? "Skills" : exchange ? "Collector" : "Vendor",IM_COL32(255,235,185,255));
        c.Text(exchange ? 219.f : 190.f,54,15,skills ? "Skill Trainer" : exchange ? "Exchange" : shop.trader ? (mode == Mode::Buy ? "Trader - Buy" : "Trader - Sell") :
               mode == Mode::Buy ? "Merchant" : Label(mode));
        const bool close = c.Hit("##close", 550,50,24,24);
        c.Image(ImGui::IsItemHovered() ? "gw2/inventory/close_hover.png" : "gw2/inventory/close.png",548,48,28,28);
        if (close || (!shop.question && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape,false)))
            send(Action::Close);
        if (c.Hit("##original",520,51,22,22))
            send(Action::Native);
        d->AddRect(c.At(525,57),c.At(537,67),ImGui::IsItemHovered() ? IM_COL32_WHITE : IM_COL32(201,193,166,200));
        d->AddLine(c.At(525,60),c.At(537,60),IM_COL32(201,193,166,220));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Use the original window for this visit");
        d->AddRectFilled(c.At(17,77),c.At(58,tab),IM_COL32(0,0,0,235));
        const float fade = shop.runes ? 607.f : 410.f;
        d->AddRectFilled(c.At(17,tab+44),c.At(58,fade),IM_COL32_BLACK);
        d->AddRectFilledMultiColor(c.At(17,fade),c.At(58,706),IM_COL32_BLACK,IM_COL32_BLACK,0,0);
        d->AddRectFilledMultiColor(c.At(57,tab+44),c.At(58,706),IM_COL32_WHITE,IM_COL32_WHITE,0,0);
        if (shop.active)
            d->AddLine(c.At(57,82),c.At(57,tab),IM_COL32(209,201,187,180));
        for (const auto y : {tab,tab+44})
            d->AddRectFilledMultiColor(c.At(0,y),c.At(58,y+1),0,IM_COL32_WHITE,IM_COL32_WHITE,0);
        for (size_t i = 0; i < shop.tabs.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const float y = 112 + 44.f*static_cast<float>(i);
            if (c.Hit("##tab",16,y,42,44) && i != shop.active)
                send(Action::Switch, {}, i);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", Label(shop.tabs[i]));
            TabArt(c,shop.tabs[i],y,i == shop.active || ImGui::IsItemHovered());
            ImGui::PopID();
        }
        if (shop.runes) {
            // Same order as the game's profession buttons, followed by universal upgrades.
            constexpr const char* names[]{"Warrior","Ranger","Monk","Necromancer","Mesmer","Elementalist",
                                          "Assassin","Ritualist","Paragon","Dervish","Universal"};
            for (unsigned i = 0; i < rune_filters; ++i) {
                ImGui::PushID(names[i]);
                const float y = 206 + 36.f*i;
                if (c.Hit("##profession",17,y,41,36))
                    send(Action::Filter,{},i);
                const bool hover = ImGui::IsItemHovered();
                if (hover)
                    ImGui::SetTooltip("%s",names[i]);
                const bool active = !shop.active && i == shop.filter;
                if (active || hover)
                    d->AddRectFilledMultiColor(c.At(17,y),c.At(58,y+36),0,IM_COL32(213,183,116,112),IM_COL32(213,183,116,112),0);
                if (active)
                    d->AddRectFilled(c.At(55,y+3),c.At(57,y+33),IM_COL32(250,223,155,255));
                const auto tint = hover || active ? IM_COL32_WHITE : IM_COL32(255,255,255,181);
                if (i == 10)
                    c.Image("gw2/inventory/vendor_customize.png",23,y+4,28,28,tint);
                else if (const auto icon = GameData::ProfessionIcon(static_cast<GW::Constants::Profession>(i+1)); icon && *icon)
                    d->AddImage(*icon,c.At(24,y+5),c.At(50,y+31),{0,0},{1,1},tint);
                ImGui::PopID();
            }
        }
        c.Image("gw2/inventory/header_vendor.png",0,0,105,127,IM_COL32_WHITE,{.21f,0},{1,1});

        c.Image("gw2/inventory/vendor_ink.png",71,110,500,6,IM_COL32(255,255,255,215));
        c.Image("gw2/inventory/brush_blob.png",398,651,178,11,IM_COL32_WHITE,{1,0},{0,1});
        c.Image("gw2/inventory/vendor_ink.png",407,698,178,7);
        float list_top = 115;
        bool reset_scroll = false;
        if (skills) {
            // Same translucent wash, ink edge and type size as the Equipment search.
            d->AddRectFilled(c.At(75,120),c.At(424,144),IM_COL32(10,7,5,120));
            d->AddRect(c.At(75,120),c.At(424,144),IM_COL32(12,9,6,235));
            c.Image("gw2/inventory/brush_blob.png",68,142,244,9);
            ImGui::SetCursorScreenPos(c.At(77,121));
            ImGui::SetNextItemWidth(345*u);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6*u,4*u});
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0,0,0,0));
            ImGui::PushFont(nullptr, ImGui::GetFontSize()*TextSizes::inventorySearch*u/ImGui::GetStyle().FontScaleMain);
            reset_scroll = ImGui::InputTextWithHint("##find_skill","Search...",search,sizeof(search));
            ImGui::PopFont();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            if (c.Button(unknown_only ? "Show all skills" : "Hide known skills",432,121,133,true)) {
                unknown_only = !unknown_only;
                reset_scroll = true;
            }
            list_top = 153;
            std::erase_if(shop.rows, [&](const Row& row) { return unknown_only && row.known; });
            std::stable_sort(shop.rows.begin(), shop.rows.end(), [](const Row& a, const Row& b) {
                if (a.attribute != b.attribute)
                    return a.attribute < b.attribute;
                return a.id < b.id;
            });
        }
        else if (exchange && !shop.description.empty()) {
            const float size = TextSizes::vendorItem*u;
            const auto height = Fonts::Quest()->CalcTextSizeA(size,FLT_MAX,475*u,shop.description.c_str()).y/u;
            list_top += std::min(140.f,height + 20);
            d->PushClipRect(c.At(75,115),c.At(564,list_top-4),true);
            d->AddText(Fonts::Quest(),size,c.At(81,123),IM_COL32(239,227,202,255),shop.description.c_str(),nullptr,475*u);
            d->PopClipRect();
            c.Image("gw2/inventory/vendor_ink.png",71,list_top-4,500,5);
        }
        const auto query = skills ? ItemSearch::Parse(search) : ItemSearch::Query{};
        const Row* selected = nullptr;
        bool junk = false;
        for (const auto& row : shop.rows) {
            if (!skills && row.id == shop.selected)
                selected = &row;
            if (mode == Mode::Sell && ItemTools::IsJunk(GW::Items::GetItemById(row.id)))
                junk = true;
        }

        ImGui::SetCursorScreenPos(c.At(71,list_top));
        ImGui::PushID(static_cast<int>(shop.page));
        ImGui::PushID(shop.runes && !shop.active ? static_cast<int>(shop.filter) : -1);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 12*u);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(145,134,99,235));
        if (ImGui::BeginChild("##stock",{500*u,(656-list_top)*u},0,ImGuiWindowFlags_NoBackground)) {
            if (reset_scroll)
                ImGui::SetScrollY(0);
            unsigned last_attribute = UINT_MAX;
            const auto list = ImGui::GetWindowDrawList();
            unsigned bag = 0;
            int stripe = 0;
            for (const auto& row : shop.rows) {
                const auto item = skills ? nullptr : GW::Items::GetItemById(row.id);
                if (!skills && (!item || item->model_id != row.model))
                    continue;
                const auto skill = static_cast<GW::Constants::SkillID>(row.id);
                const auto& name = skills ? GameData::SkillName(skill)->string()
                    : InventoryWindow::ShopText(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                if (skills) {
                    const auto attribute = BuildRules::AttributeName(row.attribute);
                    if (!query.empty() && !ItemSearch::Matches(query, {
                        ItemSearch::Lower(name + " " + attribute + " " + SkillTooltip::DescriptionOf(skill)), {}}))
                        continue;
                    if (!name.empty() && name == shop.selection)
                        selected = &row;
                    if (last_attribute != row.attribute) {
                        last_attribute = row.attribute;
                        const Canvas banner{list,ImGui::GetCursorScreenPos(),u};
                        ImGui::Dummy({484*u,48*u});
                        if (ImGui::IsItemVisible()) {
                            if (*attribute)
                                banner.Image(BuildRules::ArtOf("banner",row.attribute).c_str(),0,2,484,44,IM_COL32_WHITE,{0,.25f},{1,.75f});
                            list->AddRectFilledMultiColor(banner.At(0,2),banner.At(484,46),0,IM_COL32(0,0,0,210),IM_COL32(0,0,0,210),0);
                            const auto title = *attribute ? attribute : "No attribute";
                            banner.Text(470-banner.Width(title,17),15,17,title,IM_COL32(255,235,185,255));
                        }
                    }
                }
                if (mode == Mode::Customize && row.bag && row.bag != bag) {
                    constexpr const char* names[]{"","Backpack","Belt Pouch","Bag 1","Bag 2","Equipment Pack"};
                    bag = row.bag;
                    const auto at = ImGui::GetCursorScreenPos();
                    GwUi::ShadowText(list, Fonts::Quest(), TextSizes::bagLabel*u, at, IM_COL32_WHITE, names[bag]);
                    ImGui::Dummy({1,19*u});
                }
                const float indent = bag ? 16.f : 0.f;
                const auto pos = ImGui::GetCursorScreenPos();
                const Canvas line{list,{pos.x+indent*u,pos.y},u};
                constexpr float h = 38.f;
                ImGui::PushID(static_cast<int>(row.id));
                const bool clicked = ImGui::InvisibleButton("##item",{484*u,h*u});
                const bool over = ImGui::IsItemHovered();
                if (over && can_track && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    track_menu = row;
                    open_track_menu = true;
                }
                const bool quick = over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                    (mode == Mode::Buy || mode == Mode::Sell) && (shop.trader || row.price) && !shop.busy;
                ImGui::PopID();
                ++stripe;
                if (!ImGui::IsItemVisible())
                    continue;
                if (quick)
                    send(Action::Quick, row);
                else if (!shop.busy && (shop.trader ? ImGui::IsItemClicked() && selected != &row : clicked))
                    send(Action::Select, row);
                const auto bg = selected == &row ? IM_COL32(194,181,146,69) : over ? IM_COL32(207,200,171,48)
                    : stripe%2 ? IM_COL32(0,0,0,128) : IM_COL32(0,0,0,12);
                const auto clear = bg & ~IM_COL32_A_MASK;
                list->AddRectFilled(line.At(0,0),line.At(255-indent,h),bg);
                list->AddRectFilledMultiColor(line.At(255-indent,0),line.At(484-indent,h),bg,clear,clear,bg);
                const float iy = (h-32)/2;
                list->AddRectFilled(line.At(4,iy),line.At(36,iy+32),IM_COL32_BLACK);
                if (skills) {
                    if (const auto icon = GameData::SkillIcon(skill); icon && *icon)
                        list->AddImage(*icon,line.At(4,iy),line.At(36,iy+32),{0,0},{1,1},row.known ? IM_COL32(175,175,175,255) : IM_COL32_WHITE);
                    line.ItemName(name,409,row.known ? IM_COL32(188,188,183,255) : IM_COL32_WHITE);
                    if (row.known)
                        line.Text(423,12,14,"Known",IM_COL32(177,196,158,255));
                    if (over)
                        SkillTooltip::ShowOnBar(skill);
                    continue;
                }
                if (const auto icon = InventoryWindow::ShopIcon(item))
                    list->AddImage(icon,line.At(4,iy),line.At(36,iy+32));
                if (row.quantity > 1) {
                    const auto qty = std::to_string(row.quantity);
                    line.Text(35-line.Width(qty.c_str(),13),iy,13,qty.c_str(),IM_COL32(255,235,185,255));
                }

                float price_left = 469-indent;
                hovered_material.reset();
                if (shop.trader && !row.price) {
                    if (selected == &row) {
                        const auto hint = shop.quoting ? "Requesting..." : "Get quote";
                        price_left -= line.Width(hint,13);
                        line.Text(price_left,12,13,hint,IM_COL32(234,216,169,255));
                    }
                }
                else if (!exchange)
                    price_left = line.PriceLine(row,price_left);
                line.ItemName(name,price_left,ItemTools::RarityColor(item));
                if (over && hovered_material && !exchange) {
                    MaterialTip(*hovered_material);
                }
                else if (over) {
                    // only what the row does not already show: a collector's cost, a trader's quote
                    const auto note = exchange ? shop.cost : shop.trader
                        ? (row.price ? std::format("{} {} for {} gold", Label(mode), shop.lot, *row.price) : std::string("Double-click to request a trader quote."))
                        : std::string();
                    InventoryWindow::ShopTooltip(item, note.empty() ? nullptr : note.c_str());
                }
            }
            if (!stripe)
                ImGui::TextDisabled("%s",skills ? "No skills match your search." : "No eligible items.");
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        ImGui::PopID();
        ImGui::PopID();
        if (open_track_menu) {
            ImGui::OpenPopup("##track_menu");
            open_track_menu = false;
        }
        if (ImGui::BeginPopup("##track_menu")) {
            const auto item = track_menu ? GW::Items::GetItemById(track_menu->id) : nullptr;
            if (item && item->model_id == track_menu->model) {
                const auto& name = InventoryWindow::ShopText(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                if (ItemTracking::IsTracked(item->model_id, name)) {
                    if (ImGui::MenuItem("Stop tracking"))
                        ItemTracking::Untrack(item->model_id, name);
                }
                else if (ImGui::MenuItem("Track requirements")) {
                    // a collector says what it asks only for the offer that is selected
                    if (exchange && (shop.selected != track_menu->id || shop.cost.empty())) {
                        if (shop.selected != track_menu->id)
                            send(Action::Select, *track_menu);
                        track_after_select = {*track_menu, GetTickCount64()};
                    }
                    else
                        track(*track_menu);
                }
            }
            else
                ImGui::TextDisabled("That offer is gone.");
            ImGui::EndPopup();
        }
        if (skills || exchange) {
            d->PushClipRect(c.At(74,657),c.At(474,704),true);
            if (skills && selected)
                c.Text(74,661,14,shop.selection.c_str(),IM_COL32(255,235,185,255));
            c.Text(74,skills ? 680.f : 676.f,TextSizes::bagFooter,shop.selection_failed ? "Selection not verified" : shop.cost.c_str(),IM_COL32(245,227,191,255));
            d->PopClipRect();
            if (skills) {
                if (shop.skill_points) {
                    const auto points = std::to_string(*shop.skill_points);
                    c.Image("gw2/skill_point.png",100,86,20,20);
                    c.Text(124,88,17,points.c_str(),*shop.skill_points ? IM_COL32_WHITE : IM_COL32(255,132,104,255));
                    c.Text(130+c.Width(points.c_str(),17),89,15,"Skill points available",IM_COL32(235,225,199,255));
                }
                c.Money(564,89,shop.funds);
            }
        }
        else {
            c.Text(74,676,TextSizes::bagFooter,"Your funds:");
            c.Money(241,676,shop.funds);
        }
        if (shop.runes && !shop.active && !shop.profession_ready)
            c.Text(252,676,13,"Quotes unavailable",IM_COL32(255,182,117,255));
        else if (!skills && !exchange && shop.selection_failed)
            c.Text(252,676,13,"Selection not verified",IM_COL32(255,182,117,255));
        const float w = std::max(56.f,c.Width(Label(mode),14)+20.f);
        if (shop.trader) {
            if (selected && shop.lot > 1)
                c.Text(262,676,14,"Per 10",IM_COL32(255,235,185,255));
            if (selected && selected->price)
                c.Money(450,676,*selected->price);
            else if (c.Button(shop.quoting ? "Requesting..." : "Get quote",403,670,100,selected && shop.can_quote))
                send(Action::Quote,*selected);
        }
        else if (mode == Mode::Sell && shop.tabs.front() == Mode::Buy && c.Button("Sell Junk", 489-w,670,77,junk && !shop.busy))
            send(Action::Junk);
        const bool can_trade = selected && shop.can_submit &&
            (skills ? !selected->known && !shop.cost.empty() : exchange || selected->price.has_value());
        if (c.Button(Label(mode),568-w,670,w,can_trade))
            send(Action::Submit,*selected);
        ImGui::EndDisabled();
        if (shop.question) {
            ImGui::SetCursorScreenPos(c.At(0,0));
            if (ImGui::BeginChild("##sale_question", {601*u,749*u}, 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse)) {
                const Canvas q{ImGui::GetWindowDrawList(), c.origin, u};
                q.dl->AddRectFilled(q.At(17,39),q.At(587,710),IM_COL32(0,0,0,144));
                q.dl->AddRectFilled(q.At(100,284),q.At(550,444),IM_COL32(10,15,17,255));
                q.Image("gw2/inventory/cloud_wash.png",100,284,450,160,IM_COL32(112,139,145,145));
                q.dl->AddRect(q.At(100,284),q.At(550,444),IM_COL32(169,153,119,255));
                q.Text(120,301,19,"Sell this item?",IM_COL32(255,235,185,255));
                const auto item = GW::Items::GetItemById(shop.sale.id);
                bool ready = false;
                if (item && item->model_id == shop.sale.model && item->quantity == shop.sale.quantity) {
                    if (const auto icon = InventoryWindow::ShopIcon(item))
                        q.dl->AddImage(icon,q.At(120,339),q.At(166,385));
                    const auto& name = InventoryWindow::ShopText(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                    ready = !name.empty() && shop.sale.price.has_value();
                    q.dl->AddText(Fonts::Quest(),15*u,q.At(179,338),ItemTools::RarityColor(item),name.c_str(),nullptr,352*u);
                    if (ready)
                        q.Money(250,403,*shop.sale.price);
                }
                if (q.Button("Yes",369,399,75,ready))
                    send(Action::Confirm,shop.sale,shop.question);
                if (q.Button("No",453,399,75,true) || ImGui::IsKeyPressed(ImGuiKey_Escape,false))
                    send(Action::Cancel,shop.sale,shop.question);
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    GwUi::PopTheme();
}
} // namespace VendorWindow
