#include "../core/Common.h"
#include "../core/Settings.h"
#include "GwUi.h"
#include "TextSizes.h"

#include <map>

namespace TextSizes {
    struct Entry {
        const char* page;
        const char* label;
        const char* key;
        float& value;
        float low, high;
        float initial = value;
    };

    static const Entry entries[] = {
        {"Nameplates", "Enemy name and level", "plateName", plateName, 10.f, 22.f},
        {"Nameplates", "Health percentage", "plateHealth", plateHealth, 9.f, 19.f},
        {"Nameplates", "Cast text", "plateCast", plateCast, 9.f, 21.f},
        {"Quest Tracker", "Quest titles", "questTitle", questTitle, 11.f, 26.f},
        {"Quest Tracker", "Active objectives", "questObjective", questObjective, 11.f, 26.f},
        {"Quest Tracker", "Story and nearby quests", "questLine", questLine, 10.f, 25.f},
        {"Quest Tracker", "Completed steps and hints", "questSmall", questSmall, 9.f, 23.f},
        {"Chat", "Messages (relative to gear preset)", "chatHistory", chatHistory, 0.7f, 1.65f},
        {"Chat", "Tab names", "chatTab", chatTab, 11.f, 21.f},
        {"Chat", "Channel name", "chatChannel", chatChannel, 11.f, 21.f},
        {"Chat", "Message input", "chatInput", chatInput, 11.f, 21.f},
        {"Chat", "Menus and notices", "chatMenu", chatMenu, 11.f, 18.f},
        {"Chat", "Dialogue speaker", "dialogueSpeaker", dialogueSpeaker, 13.f, 25.f},
        {"Chat", "Dialogue text", "dialogueBody", dialogueBody, 12.f, 23.f},
        {"Chat", "Objective and bounty notices", "notification", notification, 12.f, 23.f},
        {"Quest Page", "Search and dialogs", "journalSearch", journalSearch, 0.7f, 1.4f},
        {"Quest Page", "Status and completion", "journalStatus", journalStatus, 0.7f, 1.4f},
        {"Quest Page", "Quest list", "journalList", journalList, 10.f, 21.f},
        {"Quest Page", "Group headings", "journalGroup", journalGroup, 10.f, 21.f},
        {"Quest Page", "Quest title", "journalTitle", journalTitle, 12.f, 36.f},
        {"Quest Page", "Location", "journalPlace", journalPlace, 12.f, 25.f},
        {"Quest Page", "Objectives", "journalGoal", journalGoal, 10.f, 25.f},
        {"Quest Page", "Story and dialogue", "journalBody", journalBody, 10.f, 25.f},
        {"Quest Page", "Rewards", "journalReward", journalReward, 10.f, 22.f},
        {"Inventory Window", "Hero selection", "inventoryHero", inventoryHero, 0.7f, 1.35f},
        {"Inventory Window", "Equipment headings", "inventoryHead", inventoryHead, 10.f, 20.f},
        {"Inventory Window", "Tab labels", "inventoryTabs", inventoryTabs, 8.f, 17.f},
        {"Inventory Window", "Search fields", "inventorySearch", inventorySearch, 0.7f, 1.4f},
        {"Inventory Window", "Hero title (all pages)", "heroTitle", heroTitle, 12.f, 36.f},
        {"Inventory Window", "Hero page and shortcut", "heroLabel", heroLabel, 10.f, 21.f},
        {"Inventory Window", "Hero buttons (all pages)", "heroButton", heroButton, 10.f, 19.f},
        {"Inventory Window", "Achievements", "achievementText", achievementText, 14.f, 21.f},
        {"Inventory Window", "Bags title", "inventoryTitle", inventoryTitle, 12.f, 33.f},
        {"Inventory Window", "Bags shortcut", "inventoryKey", inventoryKey, 8.f, 19.f},
        {"Inventory Window", "Bag names and capacity", "bagLabel", bagLabel, 10.f, 20.f},
        {"Inventory Window", "Vendor items", "vendorItem", vendorItem, 11.f, 20.f},
        {"Inventory Window", "Currencies and junk", "bagFooter", bagFooter, 10.f, 20.f},
        {"Inventory Window", "Item quantities", "stack", stack, 10.f, 24.f},
        {"Inventory Window", "Remaining uses", "uses", uses, 8.f, 20.f},
        {"Inventory Window", "Notices and dialogs", "inventoryDialog", inventoryDialog, 10.f, 20.f},
        {"Inventory Window", "Vault title", "vaultTitle", vaultTitle, 12.f, 30.f},
        {"Inventory Window", "Vault labels", "vaultLabel", vaultLabel, 9.f, 19.f},
        {"Inventory Window", "Name and profession", "equipmentHeading", equipmentHeading, 12.f, 22.f},
        {"Inventory Window", "Stat values", "equipmentStat", equipmentStat, 12.f, 24.f},
        {"Inventory Window", "Attribute names", "equipmentLabel", equipmentLabel, 11.f, 23.f},
        {"Inventory Window", "Item filters", "equipmentFilter", equipmentFilter, 10.f, 19.f},
        {"Inventory Window", "Weapon set numbers", "equipmentSet", equipmentSet, 8.f, 16.f},
        {"Build Page", "Search and dialogs", "buildSearch", buildSearch, 0.7f, 1.4f},
        {"Build Page", "Builds and professions", "buildList", buildList, 10.f, 21.f},
        {"Build Page", "Build name", "buildTitle", buildTitle, 12.f, 24.f},
        {"Build Page", "Attribute names", "buildAttribute", buildAttribute, 12.f, 24.f},
        {"Build Page", "Attribute ranks", "buildRank", buildRank, 12.f, 23.f},
        {"Build Page", "Filters and points", "buildFilter", buildFilter, 10.f, 18.f},
        {"Build Page", "Instructions", "buildHelp", buildHelp, 9.f, 18.f},
        {"Training Page", "Title", "trainingTitle", trainingTitle, 12.f, 28.f},
        {"Training Page", "Labels", "trainingLabel", trainingLabel, 10.f, 20.f},
        {"Training Page", "Progress figures", "trainingNumber", trainingNumber, 8.f, 19.f},
        {"Training Page", "Other text", "trainingDetail", trainingDetail, 0.7f, 1.35f},
        {"Friends Window", "Contacts title", "friendsTitle", friendsTitle, 12.f, 36.f},
        {"Friends Window", "Page and hints", "friendsLabel", friendsLabel, 10.f, 20.f},
        {"Friends Window", "Names", "friendsName", friendsName, 10.f, 21.f},
        {"Friends Window", "Locations", "friendsLocation", friendsLocation, 10.f, 21.f},
        {"Action Bar", "Energy", "energy", energy, 12.f, 28.f},
        {"Action Bar", "Cooldowns", "cooldown", cooldown, 12.f, 34.f},
        {"Action Bar", "Skill keys", "skillKey", skillKey, 9.f, 21.f},
        {"Action Bar", "Weapon sets", "weaponKey", weaponKey, 9.f, 20.f},
        {"Action Bar", "Effect counters (all panels)", "effectCount", effectCount, 0.7f, 1.6f},
        {"Experience Bar", "Level and points", "xp", xp, 11.f, 22.f},
        {"Pet Bar", "Health", "petHealth", petHealth, 9.f, 20.f},
        {"Target Frame", "Target name", "targetName", targetName, 10.f, 23.f},
        {"Target Frame", "Level", "targetLevel", targetLevel, 10.f, 21.f},
        {"Target Frame", "Health", "targetHealth", targetHealth, 10.f, 21.f},
        {"Target Frame", "Elite skill", "targetElite", targetElite, 10.f, 21.f},
        {"Target Frame", "Cast bars", "cast", cast, 10.f, 22.f},
        {"Damage Monitor", "Skill names", "incoming", incoming, 10.f, 23.f},
        {"Unit Frames", "Names", "unitName", unitName, 0.7f, 1.8f},
        {"Unit Frames", "Health", "unitHealth", unitHealth, 0.7f, 1.8f},
        {"Unit Frames", "Level", "unitLevel", unitLevel, 0.7f, 1.8f},
        {"Combat Text", "Critical hits", "critical", critical, 12.f, 55.f},
        {"Combat Text", "Zero damage", "zero", zero, 11.f, 32.f},
        {"Combat Text", "Healing", "heal", heal, 12.f, 44.f},
        {"Combat Text", "Incoming damage", "hurt", hurt, 12.f, 48.f},
        {"Combat Text", "Outgoing damage", "hit", hit, 12.f, 50.f},
        {"Tooltips", "General titles", "tipName", tipName, 12.f, 26.f},
        {"Tooltips", "General text", "tipBody", tipBody, 11.f, 25.f},
        {"Tooltips", "Skill names", "skillName", skillName, 12.f, 26.f},
        {"Tooltips", "Skill descriptions", "skillBody", skillBody, 11.f, 25.f},
        {"Tooltips", "Skill costs", "skillCost", skillCost, 10.f, 23.f},
        {"Tooltips", "Skill notes", "skillNote", skillNote, 10.f, 22.f},
        {"Minimap", "Area name", "zone", zone, 10.f, 25.f},
        {"Minimap", "North indicator", "north", north, 0.7f, 1.8f},
        {"World Completion", "Heading", "worldTitle", worldTitle, 8.f, 16.f},
        {"World Completion", "Percentage", "worldPercent", worldPercent, 8.f, 15.f},
        {"World Completion", "Progress numbers", "worldNumber", worldNumber, 8.f, 16.f},
        {"World Completion", "Map notes", "worldNote", worldNote, 10.f, 23.f},
        {"Map Extras", "Map labels", "mapLabel", mapLabel, 9.f, 23.f},
        {"Map Extras", "Details", "mapDetail", mapDetail, 0.7f, 1.7f},
        {"Navigation", "Route labels", "route", route, 0.7f, 1.8f},
        {"Fast Travel", "Destinations", "travelPlace", travelPlace, 11.f, 23.f},
        {"Fast Travel", "Centre heading", "travelTitle", travelTitle, 12.f, 24.f},
        {"Fast Travel", "Hints", "travelHint", travelHint, 8.f, 19.f},
        {"Damage Meter", "Toolbar and timer", "meterHeader", meterHeader, 0.7f, 1.6f},
        {"Damage Meter", "Bar text", "meterRows", meterRows, 0.7f, 1.8f},
        {"Items", "Batch actions", "itemBatch", itemBatch, 0.7f, 1.6f},
        {"Items", "Item menu", "itemMenu", itemMenu, 0.7f, 1.6f},
    };

    void Init()
    {
        Settings::Register("Font sizes", [] {
            std::map<std::string, float> values;
            for (const auto& entry : entries)
                values[entry.key] = entry.value;
            std::string json;
            return glz::write_json(values, json) ? std::string("{}") : json;
        }, [](std::string_view json) {
            std::map<std::string, float> values;
            if (glz::read_json(values, json))
                return;
            for (const auto& entry : entries) {
                if (const auto it = values.find(entry.key); it != values.end() && std::isfinite(it->second))
                    entry.value = std::clamp(it->second, entry.low, entry.high);
            }
        });
    }

    void Draw(std::string_view page)
    {
        bool open = false;
        for (const auto& entry : entries) {
            if (entry.page != page)
                continue;
            if (!open) {
                ImGui::PushID("font sizes");
                GwUi::BeginCard("Font sizes", ICON_FA_FONT);
                open = true;
            }
            GwUi::SliderFloat(entry.label, &entry.value, entry.low, entry.high,
                              entry.low < 1.f ? "%.2fx" : "%.1f px",
                              "Base size before interface and panel scaling. Multipliers adjust the existing size.");
        }
        if (open) {
            if (GwUi::Button("Reset font sizes")) {
                for (const auto& entry : entries)
                    if (entry.page == page)
                        entry.value = entry.initial;
            }
            GwUi::EndCard();
            ImGui::PopID();
        }
    }
} // namespace TextSizes
