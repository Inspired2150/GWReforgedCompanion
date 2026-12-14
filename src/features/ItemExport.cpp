#include "../core/Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameEntities/Attribute.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include <fstream>

#include "../core/EncString.h"
#include "../core/Log.h"
#include "../core/Paths.h"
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
        Words attribute;   // the one the item requires a rank of
        Words description; // in a full export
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
        }
        return line;
    }

    void AddBag(Export& made, const Bag id, const std::string& title, const bool full)
    {
        const auto bag = GW::Items::GetBag(id);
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
        pending = std::move(made);
    }

    bool Waiting(const Words& words) { return words && words->IsDecoding(); }

    std::string Said(const Words& words) { return words ? words->string() : std::string(); }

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
        size_t items = 0;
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
                auto marks = line.marks;
                if (const auto attribute = Said(line.attribute); !attribute.empty()) {
                    marks += std::format("{}q{} {}", marks.empty() ? "" : ", ", line.requires_rank, attribute);
                }
                file << name << (marks.empty() ? "" : "  [" + marks + "]") << "\r\n";
                if (const auto description = Said(line.description); !description.empty()) {
                    for (size_t from = 0; from <= description.size();) {
                        const auto to = std::min(description.find('\n', from), description.size());
                        if (to > from) {
                            file << "    " << description.substr(from, to - from) << "\r\n";
                        }
                        from = to + 1;
                    }
                }
                items++;
            }
        }
        file.close();
        Log::Log("item export: %zu items written", items);
        Say(std::format(L"{} items written to Documents\\GWReforgedCompanion\\exports\\{}", items, path.filename().wstring()));
    }

    void __cdecl OnCommand(GW::HookStatus*, const wchar_t*, const int argc, const LPWSTR* argv)
    {
        ItemExport::Request(argc > 1 && _wcsicmp(argv[1], L"full") == 0);
    }
} // namespace

void ItemExport::Init()
{
    GW::Chat::CreateCommand(&chat_entry, L"export", OnCommand);
}

void ItemExport::Request(const bool full)
{
    GW::GameThread::Enqueue([full] { Gather(full); });
}

void ItemExport::Update(float)
{
    if (!pending) {
        return;
    }
    const bool waiting = std::ranges::any_of(pending->sections, [](const Section& section) {
        return std::ranges::any_of(section.lines, [](const Line& line) { return Waiting(line.name) || Waiting(line.attribute) || Waiting(line.description); });
    });
    if (waiting && GetTickCount64() - pending->asked < 5000) {
        return;
    }
    Write(*pending);
    pending.reset();
}

void ItemExport::Shutdown()
{
    GW::Chat::DeleteCommand(&chat_entry);
    pending.reset();
}
