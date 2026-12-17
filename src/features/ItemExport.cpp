#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include <fstream>

#include "../core/EncString.h"
#include "../core/Log.h"
#include "../core/PartyMembers.h"
#include "../core/Paths.h"
#include "../core/Prices.h"
#include "../core/SkillTooltip.h"
#include "../core/Text.h"
#include "ItemExport.h"
#include "ItemTools.h"

namespace {
    using GW::Constants::Bag;

    GW::HookEntry chat_entry;

    // a name the game is putting into words
    using Words = std::unique_ptr<EncString>;

    struct Line {
        Words name;
        Words attribute; // the one the item requires a rank of
        // told only in the long form
        Words description;
        Words salvage;
        std::string kind;
        std::string dye;
        uint32_t value = 0; // what a merchant pays for one
        uint32_t trader = 0;
        std::string trader_of; // which of its upgrades the trader's price is for
        bool by_ten = false;

        uint32_t quantity = 1;
        uint32_t requires_rank = 0;
        std::string marks; // rarity and the like
    };

    struct Section {
        std::string title;
        std::vector<Line> lines;
    };

    struct Export {
        std::string who;
        std::vector<Section> sections;
        uint32_t carried_gold = 0;
        uint32_t vault_gold = 0;
        bool vault_seen = false;
        bool full = true;
        ULONGLONG asked = 0;
    };
    std::optional<Export> pending; // game thread

    Words Ask(const wchar_t* encoded)
    {
        if (!encoded || !*encoded) {
            return nullptr;
        }
        auto words = std::make_unique<EncString>(encoded);
        words->wstring(); // starts the decoding
        return words;
    }

    void Say(const std::wstring& words)
    {
        GW::Chat::WriteChat(GW::Chat::Channel::CHANNEL_MODERATOR, words.c_str(), L"GW Companion");
    }

    std::string Dyes(const GW::DyeInfo& dye)
    {
        constexpr const char* names[] = {"", "", "Blue", "Green", "Purple", "Red", "Yellow", "Brown", "Orange", "Silver", "Black", "Gray", "White", "Pink"};
        std::string out;
        for (const auto colour : {dye.dye1, dye.dye2, dye.dye3, dye.dye4}) {
            const auto number = static_cast<size_t>(colour);
            if (number < std::size(names) && *names[number]) {
                out += (out.empty() ? "" : ", ") + std::string(names[number]);
            }
        }
        return out;
    }

    Line LineOf(const GW::Item& item, const bool full)
    {
        Line line;
        line.quantity = std::max<uint32_t>(1, item.quantity);
        // one of a kind is told by its whole name, a stack by the thing's own, with the count before it
        line.name = Ask(line.quantity == 1 && item.complete_name_enc ? item.complete_name_enc : item.name_enc);
        std::vector<std::string> marks;
        if (const std::string rarity = ItemTools::RarityWord(&item); !rarity.empty()) {
            marks.push_back(rarity);
            if (ItemTools::CanBeIdentified(&item) && rarity != "Unique" && rarity != "Common") {
                marks.emplace_back("unidentified");
            }
        }
        if (item.customized && *item.customized) {
            marks.push_back("customized for " + Text::Utf8(item.customized));
        }
        for (size_t i = 0; i < marks.size(); i++) {
            line.marks += (i ? ", " : "") + marks[i];
        }
        for (uint32_t i = 0; item.mod_struct && i < item.mod_struct_size; i++) {
            if (item.mod_struct[i].identifier() == 0x2798) {
                const auto info = GW::SkillbarMgr::GetAttributeConstantData(static_cast<GW::Constants::Attribute>(item.mod_struct[i].arg1()));
                if (info && info->name_id) {
                    auto name = std::make_unique<EncString>(static_cast<uint32_t>(info->name_id));
                    name->wstring();
                    line.attribute = std::move(name);
                    line.requires_rank = item.mod_struct[i].arg2();
                }
                break;
            }
        }
        if (full) {
            line.description = Ask(item.info_string);
            const auto salvage = ItemTools::SalvageText(&item);
            line.salvage = Ask(salvage.c_str());
            line.kind = ItemTools::TypeName(item.type);
            line.value = item.value;
            line.dye = Dyes(item.dye);
            std::string priced;
            line.trader = Prices::ForItem(&item, &priced);
            if (item.type != GW::Constants::ItemType::Materials_Zcoins) {
                line.trader_of = priced;
            }
            for (uint32_t i = 0; item.type == GW::Constants::ItemType::Materials_Zcoins && item.mod_struct && i < item.mod_struct_size; i++) {
                if (item.mod_struct[i].identifier() == 0x2508) {
                    line.by_ten = item.mod_struct[i].arg1() <= 11; // the common materials are traded ten at a time
                }
            }
        }
        return line;
    }

    void AddFrom(Export& made, const GW::Bag* bag, const std::string& title, const bool full)
    {
        if (!bag || !bag->items.valid()) {
            return;
        }
        Section section{title, {}};
        for (const auto item : bag->items) {
            if (item) {
                section.lines.push_back(LineOf(*item, full));
            }
        }
        if (!section.lines.empty()) {
            made.sections.push_back(std::move(section));
        }
    }

    void AddBag(Export& made, const Bag id, const std::string& title, const bool full) { AddFrom(made, GW::Items::GetBag(id), title, full); }

    // game thread
    void Gather(const bool full)
    {
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            return;
        }
        const auto inventory = GW::Items::GetInventory();
        if (!inventory) {
            Say(L"Nothing to export: your items are not loaded yet.");
            return;
        }
        Export made;
        made.full = full;
        made.asked = GetTickCount64();
        if (const auto name = GW::PlayerMgr::GetPlayerName()) {
            made.who = Text::Utf8(name);
        }
        made.carried_gold = GW::Items::GetGoldAmountOnCharacter();
        made.vault_gold = GW::Items::GetGoldAmountInStorage();
        AddBag(made, Bag::Equipped_Items, "Worn and wielded", full);
        AddBag(made, Bag::Backpack, "Backpack", full);
        AddBag(made, Bag::Belt_Pouch, "Belt pouch", full);
        AddBag(made, Bag::Bag_1, "Bag 1", full);
        AddBag(made, Bag::Bag_2, "Bag 2", full);
        AddBag(made, Bag::Equipment_Pack, "Equipment pack", full);
        for (int pane = 0; pane < 14; pane++) {
            const auto id = static_cast<Bag>(static_cast<int>(Bag::Storage_1) + pane);
            made.vault_seen |= GW::Items::GetBag(id) != nullptr;
            AddBag(made, id, std::format("Vault, pane {}", pane + 1), full);
        }
        AddBag(made, Bag::Material_Storage, "Vault, materials", full);
        // what your heroes wear: the game holds it for those in your party
        const auto party = GW::PartyMgr::GetPartyInfo();
        for (const auto& member : Party::Members()) {
            if (member.hero_id == GW::Constants::HeroID::NoHero || !party) {
                continue;
            }
            if (const auto held = GW::Items::GetHeroInventory(member.hero_id)) {
                AddFrom(made, held->equipped_items, "Worn by " + Party::HeroName(member.hero_id, GW::PartyMgr::GetHeroInfo(member.hero_id)), full);
            }
        }
        pending = std::move(made);
    }

    bool Waiting(const Words& words) { return words && words->IsDecoding(); }

    std::string Said(const Words& words) { return words ? words->string() : std::string(); }

    void Indented(std::ofstream& file, const std::string& text)
    {
        for (size_t from = 0; from <= text.size();) {
            const auto to = std::min(text.find('\n', from), text.size());
            auto line = text.substr(from, to - from);
            std::erase(line, '\r');
            // the description has a value of its own, said here already (with a stack's sum)
            const auto first = line.find_first_not_of(' ');
            if (first != std::string::npos && line.compare(first, 6, "Value:") != 0) {
                file << "    " << line << "\r\n";
            }
            from = to + 1;
        }
    }

    // What the game could not be heard on in time is written as such, not left out
    void Write(Export& made)
    {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        const auto folder = Paths::Data() / L"exports";
        std::error_code failed;
        std::filesystem::create_directories(folder, failed);
        // the character's name leads the file's, without anything a file name cannot hold
        auto named = Text::Wide(made.who);
        std::erase_if(named, [](const wchar_t c) { return c < 32 || wcschr(L"\\/:*?\"<>|", c); });
        const auto path = folder / std::format(L"{} {:04}-{:02}-{:02} {:02}{:02}{:02}.txt", named.empty() ? L"items" : named, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        std::ofstream file(path, std::ios::binary);
        if (!file) {
            Say(L"The items could not be written to a file.");
            return;
        }
        file << "\xEF\xBB\xBF"; // so that Notepad reads the accents
        file << "Guild Wars items\r\n";
        file << "Character: " << (made.who.empty() ? "(name not read)" : made.who) << "\r\n";
        file << std::format("Exported {:04}-{:02}-{:02} {:02}:{:02}\r\n\r\n", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);
        file << std::format("Gold: {} carried, {} in the vault\r\n", made.carried_gold, made.vault_gold);
        if (!made.vault_seen) {
            file << "\r\nThe vault is not here: the game had not loaded it. Open the Xunlai chest once and export again.\r\n";
        }
        if (made.full) {
            file << "Heroes not in your party are not listed. \"Value\" is what a merchant pays.\r\n";
        }
        size_t items = 0;
        uint64_t worth = 0;
        for (auto& section : made.sections) {
            file << "\r\n== " << section.title << " ==\r\n";
            for (auto& line : section.lines) {
                auto name = Said(line.name);
                if (name.empty()) {
                    name = "(name not read)";
                }
                if (line.quantity > 1) {
                    name = std::format("{} x {}", line.quantity, name);
                }
                const auto attribute = Said(line.attribute);
                if (!made.full) {
                    auto marks = line.marks;
                    if (!attribute.empty()) {
                        marks += std::format("{}q{} {}", marks.empty() ? "" : ", ", line.requires_rank, attribute);
                    }
                    file << name << (marks.empty() ? "" : "  [" + marks + "]") << "\r\n";
                }
                else {
                    file << name << "\r\n";
                    std::string about = line.kind;
                    if (!line.marks.empty()) {
                        about += (about.empty() ? "" : " | ") + line.marks;
                    }
                    if (!about.empty()) {
                        file << "    " << about << "\r\n";
                    }
                    if (!attribute.empty()) {
                        file << std::format("    Requires {} {}\r\n", line.requires_rank, attribute);
                    }
                    if (!line.dye.empty()) {
                        file << "    Dye: " << line.dye << "\r\n";
                    }
                    Indented(file, Said(line.description));
                    Indented(file, Said(line.salvage));
                    if (line.trader) {
                        file << "    " << (line.trader_of.empty() ? "Trader pays " : line.trader_of + ": trader pays ") << line.trader << " gold" << (line.by_ten ? " per 10" : "") << "\r\n";
                    }
                    if (line.value) {
                        if (line.quantity > 1) {
                            file << std::format("    Value: {} gold each, {} gold in all\r\n", line.value, static_cast<uint64_t>(line.value) * line.quantity);
                        }
                        else {
                            file << std::format("    Value: {} gold\r\n", line.value);
                        }
                    }
                    else {
                        file << "    Value: none\r\n";
                    }
                    worth += static_cast<uint64_t>(line.value) * line.quantity;
                }
                items++;
            }
        }
        if (made.full) {
            file << std::format("\r\n{} items, worth {} gold to a merchant\r\n", items, worth);
        }
        file.close();
        Log::Log("item export: %zu items written", items);
        Say(std::format(L"{} items written to Documents\\GWReforgedCompanion\\exports\\{}", items, path.filename().wstring()));
    }

    void __cdecl OnCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
    {
        // everything, unless only the list is asked for
        ItemExport::Request(argc < 2 || _wcsicmp(argv[1], L"short") != 0);
    }
} // namespace

namespace {
    GW::HookEntry facts_entry;
    void __cdecl OnSkillFacts(GW::HookStatus*, const wchar_t*, const int, const LPWSTR*) { SkillTooltip::StartReport(); }
}

void ItemExport::Init()
{
    GW::Chat::CreateCommand(&chat_entry, L"export", OnCommand);
    GW::Chat::CreateCommand(&facts_entry, L"skillfacts", OnSkillFacts);
}

void ItemExport::Request(const bool full)
{
    GW::GameThread::Enqueue([full] { Gather(full); });
}

void ItemExport::Update(float)
{
    SkillTooltip::StepReport();
    if (!pending) {
        return;
    }
    const bool waiting = std::ranges::any_of(pending->sections, [](const Section& section) {
        return std::ranges::any_of(section.lines, [](const Line& line) { return Waiting(line.name) || Waiting(line.attribute) || Waiting(line.description) || Waiting(line.salvage); });
    });
    if (waiting && GetTickCount64() - pending->asked < 15000) {
        return;
    }
    Write(*pending);
    pending.reset();
}

void ItemExport::Shutdown()
{
    GW::Chat::DeleteCommand(&chat_entry);
    GW::Chat::DeleteCommand(&facts_entry);
    pending.reset();
}
