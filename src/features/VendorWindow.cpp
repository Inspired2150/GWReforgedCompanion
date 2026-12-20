#include "../core/Common.h"
#include "VendorWindow.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Frame.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/MerchantMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Fonts.h"
#include "../core/GameTooltip.h"
#include "../core/GameDat.h"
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
    enum class Mode { Buy, Craft, Customize, Sell };
    enum class Action { Select, Submit, Quick, Switch, Close, Native, Junk, Confirm, Cancel };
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
    };
    struct Shop {
        uint32_t vendor = 0, page = 0, selected = 0, funds = 0;
        std::vector<Mode> tabs;
        size_t active = 0;
        std::vector<Row> rows;
        bool can_submit = false, busy = false, selection_failed = false;
        uint32_t question = 0;
        Row sale{};
    };
    struct Command {
        Action action;
        uint32_t vendor, page;
        size_t tab;
        Row row;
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
    GW::HookEntry entry;
    uint32_t hidden = 0, bypass = 0;
    uint32_t pending_item = 0;
    ULONGLONG selection_time = 0;
    ULONGLONG refresh = 0, cooldown = 0;
    std::atomic<uint32_t> native_hover = 0;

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

    void OnVendor(GW::HookStatus* status, Msg message, void*, void*)
    {
        if (status->blocked)
            return;
        refresh = 0;
        pending_item = 0;
        if (message == Msg::kVendorTransComplete || message == Msg::kVendorError || message == Msg::kMapChange || message == Msg::kVendorWindow)
            confirming = prompt = 0;
        if (message == Msg::kMapChange) {
            hidden = bypass = 0;
            native_hover = 0;
            Publish({});
        }
        if (message == Msg::kVendorWindow)
            bypass = 0;
    }

    bool ReadLabel(Frame* label, wchar_t (&buffer)[128], bool multiline)
    {
        __try {
            const auto value = multiline ? static_cast<GW::MultiLineTextLabelFrame*>(label)->GetDecodedLabel()
                                         : static_cast<GW::TextLabelFrame*>(label)->GetDecodedLabel();
            if (!value || !*value || wcsnlen(value, 128) >= 128)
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

    Frame* Button(Frame* page, bool close)
    {
        if (!Valid(page))
            return nullptr;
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
            const auto action = Hash(Button(page, false));
            Mode mode;
            if (action == 1517397806u)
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
        const auto panel = bags ? GetChildFrame(page, 3) : page;
        if (!Valid(panel))
            return;
        const auto scroll = GetChildFrame(panel, 2);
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
            Row offer{item->item_id, item->model_id, row->frame_id, item->quantity, bag, Price(row, mode, item)};
            if (mode == Mode::Buy && !offer.price && item->value) {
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
            const auto type = mode == Mode::Craft ? Trade::CrafterBuy : Trade::MerchantBuy;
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

    void Execute(const Command& cmd, Frame* vendor, Frame* tabs, Frame* page, const Shop& shop)
    {
        if (cmd.vendor != vendor->frame_id || hidden != cmd.vendor || cmd.page != page->frame_id)
            return;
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
            static_cast<GW::TabsFrame*>(tabs)->ChooseTab(static_cast<uint32_t>(cmd.tab));
            return;
        }
        if (shop.busy)
            return;
        const auto mode = shop.tabs[shop.active];
        if (cmd.action == Action::Junk && mode == Mode::Sell && shop.tabs.front() == Mode::Buy) {
            ItemTools::SellMarked(cmd.vendor);
            return;
        }
        const auto& wanted = cmd.row;
        if (cmd.action == Action::Select) {
            pending_item = wanted.id;
            selection_time = GetTickCount64();
        }
        const auto item = GW::Items::GetItemById(wanted.id);
        const auto row = GW::UI::GetFrameById(wanted.frame);
        if (!item || item->model_id != wanted.model || item->quantity != wanted.quantity ||
            (wanted.bag && (!item->bag || static_cast<unsigned>(item->bag->bag_id()) != wanted.bag)) ||
            !InPage(row, page) || row->IsDisabled() || row->child_offset_id != wanted.id || IconId(row) != wanted.id)
            return;
        if (cmd.action == Action::Select) {
            struct Press {
                uint32_t button = 0, double_click = 0;
                float x = 4, y = 4;
                uint32_t flags[4] = {1, 1, 0, 0};
            } press;
            GW::UI::SendFrameUIMessage(row, Msg::kMouseClick, &press);
        }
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
    for (const auto message : {Msg::kVendorWindow, Msg::kMapChange, Msg::kVendorItems, Msg::kVendorTransComplete, Msg::kVendorError})
        GW::UI::RegisterUIMessageCallback(&entry, message, OnVendor);
}

void Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&entry);
    Restore(GW::UI::GetFrameByLabel(L"Vendor"));
}

void Update(bool enabled)
{
    const auto vendor = GW::UI::GetFrameByLabel(L"Vendor");
    if (!Valid(vendor) || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        native_hover = 0;
        if (hidden)
            Publish({});
        hidden = bypass = 0;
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
            request->action = Action::Submit;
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
        if (hidden)
            Restore(vendor);
        return;
    }
    const auto page = GetChildFrame(tabs, static_cast<unsigned>(shop.active));
    const auto action = Button(page, false);
    shop.selected = IconId(Detail(page));
    if (SaleQuestion(vendor, page, shop, request))
        return;
    if (pending_item == shop.selected)
        pending_item = 0;
    if (pending_item) {
        shop.selected = 0;
        shop.selection_failed = now - selection_time > 500;
    }
    shop.funds = GW::Items::GetGoldAmountOnCharacter();
    shop.busy = ItemTools::SellingJunk() || now < cooldown;
    shop.can_submit = Valid(action) && action->IsVisible() && !action->IsDisabled() && !shop.busy;
    if (request) {
        if (double_click && pending_item == request->row.id && request->page == shop.page && request->vendor == shop.vendor)
            return;
        double_click.reset();
        Execute(*request, vendor, tabs, page, shop);
        refresh = 0;
        return;
    }
    CollectRows(page, shop);
    if (shop.rows.empty() && (shop.active == 0 || !hidden)) {
        if (hidden)
            Restore(vendor);
        return;
    }
    if (!Owns(shop.vendor)) {
        Log::Log("vendor: panel %u, %zu tabs, %zu rows, %zu estimated prices", shop.vendor, shop.tabs.size(), shop.rows.size(),
                 static_cast<size_t>(std::count_if(shop.rows.begin(), shop.rows.end(), [](const Row& row) { return row.estimated; })));
        if (!GW::UI::SetFrameVisible(vendor, false))
            return;
        hidden = shop.vendor;
        native_hover = 0;
    }
    Publish(std::move(shop));
}

namespace {
    const char* Label(Mode mode)
    {
        switch (mode) {
            case Mode::Buy: return "Buy";
            case Mode::Craft: return "Craft";
            case Mode::Customize: return "Customize";
            case Mode::Sell: return "Sell";
        }
        return "";
    }

    std::string Requirements(const Row& row)
    {
        std::string result;
        for (const auto& cost : row.ingredients) {
            const auto& name = InventoryWindow::ShopText(ItemTools::MaterialLabel(cost.slot));
            if (!result.empty())
                result += " + ";
            result += std::format("{} {}", cost.amount, name.empty() ? "..." : name);
        }
        return result;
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
                Text(right,y,size,digits.c_str(),it->missing ? IM_COL32(255,45,32,255) : IM_COL32_WHITE);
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
        else if (mode == Mode::Buy)
            c.Image("gw2/inventory/vendor_buy.png",22,y+6,32,32,tint);
        else
            c.Image(mode == Mode::Craft ? "gw2/inventory/vendor_craft.png" : "gw2/inventory/vendor_customize.png", 22,y+6,32,32,tint);
    }
} // namespace

void Draw()
{
    Shop shop;
    {
        std::lock_guard lock(guard);
        shop = snapshot;
    }
    if (!shop.vendor) {
        if (const auto id = native_hover.load()) {
            if (const auto item = GW::Items::GetItemById(id))
                InventoryWindow::ShopTooltip(item, nullptr);
        }
        return;
    }
    const auto send = [&](Action action, const Row& row = {}, size_t tab = 0) {
        std::lock_guard lock(guard);
        if (!command)
            command = Command{action, shop.vendor, shop.page, tab, row};
    };
    const auto mode = shop.tabs[shop.active];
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
        c.Text(91,48,30,"Vendor",IM_COL32(255,235,185,255));
        c.Text(190,54,15,mode == Mode::Buy ? "Merchant" : Label(mode));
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
        d->AddRectFilled(c.At(17,tab+44),c.At(58,410),IM_COL32_BLACK);
        d->AddRectFilledMultiColor(c.At(17,410),c.At(58,706),IM_COL32_BLACK,IM_COL32_BLACK,0,0);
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
        c.Image("gw2/inventory/header_vendor.png",0,0,105,127,IM_COL32_WHITE,{.21f,0},{1,1});

        c.Image("gw2/inventory/vendor_ink.png",71,110,500,6,IM_COL32(255,255,255,215));
        c.Image("gw2/inventory/brush_blob.png",398,651,178,11,IM_COL32_WHITE,{1,0},{0,1});
        c.Image("gw2/inventory/vendor_ink.png",407,698,178,7);
        const Row* selected = nullptr;
        bool junk = false;
        for (const auto& row : shop.rows) {
            if (row.id == shop.selected)
                selected = &row;
            if (mode == Mode::Sell && ItemTools::IsJunk(GW::Items::GetItemById(row.id)))
                junk = true;
        }

        ImGui::SetCursorScreenPos(c.At(71,115));
        ImGui::PushID(static_cast<int>(shop.page));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 12*u);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(145,134,99,235));
        if (ImGui::BeginChild("##stock",{500*u,541*u},0,ImGuiWindowFlags_NoBackground)) {
            const auto list = ImGui::GetWindowDrawList();
            unsigned bag = 0;
            int stripe = 0;
            for (const auto& row : shop.rows) {
                const auto item = GW::Items::GetItemById(row.id);
                if (!item || item->model_id != row.model)
                    continue;
                if (row.bag && row.bag != bag) {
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
                const bool quick = over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                    (mode == Mode::Buy || mode == Mode::Sell) && row.price && !shop.busy;
                ImGui::PopID();
                ++stripe;
                if (!ImGui::IsItemVisible())
                    continue;
                if (quick)
                    send(Action::Quick, row);
                else if (clicked && !shop.busy)
                    send(Action::Select, row);
                const auto bg = selected == &row ? IM_COL32(194,181,146,69) : over ? IM_COL32(207,200,171,48)
                    : stripe%2 ? IM_COL32(0,0,0,128) : IM_COL32(0,0,0,12);
                const auto clear = bg & ~IM_COL32_A_MASK;
                list->AddRectFilled(line.At(0,0),line.At(255-indent,h),bg);
                list->AddRectFilledMultiColor(line.At(255-indent,0),line.At(484-indent,h),bg,clear,clear,bg);
                const float iy = (h-32)/2;
                list->AddRectFilled(line.At(4,iy),line.At(36,iy+32),IM_COL32_BLACK);
                if (const auto icon = InventoryWindow::ShopIcon(item))
                    list->AddImage(icon,line.At(4,iy),line.At(36,iy+32));
                if (row.quantity > 1) {
                    const auto qty = std::to_string(row.quantity);
                    line.Text(35-line.Width(qty.c_str(),13),iy,13,qty.c_str(),IM_COL32(255,235,185,255));
                }
                const auto& name = InventoryWindow::ShopText(item->complete_name_enc ? item->complete_name_enc : item->name_enc);
                const float price_left = line.PriceLine(row,469-indent);
                line.ItemName(name,price_left,ItemTools::RarityColor(item));
                if (over) {
                    const auto materials = Requirements(row);
                    const auto cost = row.price ? std::format("{}: {} gold", row.estimated ? "Estimated purchase price" : Label(mode), *row.price) : "Open the original window to check this price.";
                    const auto note = materials.empty() ? cost : cost + "\n" + materials;
                    InventoryWindow::ShopTooltip(item, note.c_str());
                }
            }
            if (shop.rows.empty())
                ImGui::TextDisabled("No eligible items.");
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        ImGui::PopID();
        c.Text(74,676,TextSizes::bagFooter,"Your funds:");
        c.Money(241,676,shop.funds);
        if (shop.selection_failed)
            c.Text(252,676,13,"Selection not verified",IM_COL32(255,182,117,255));
        const float w = std::max(56.f,c.Width(Label(mode),14)+20.f);
        if (mode == Mode::Sell && shop.tabs.front() == Mode::Buy && c.Button("Sell Junk", 489-w,670,77,junk && !shop.busy))
            send(Action::Junk);
        if (c.Button(Label(mode),568-w,670,w,selected && selected->price && shop.can_submit))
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
