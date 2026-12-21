#include "Common.h"
#include "HallOfMonuments.h"

std::vector<HallOfMonuments::Goal> HallOfMonuments::Goals(const Stats& s, Monument monument)
{
    std::vector<Goal> goals;
    const auto count = [](const auto& items, size_t first, size_t end) {
        return static_cast<unsigned>(std::count(items.begin() + first, items.begin() + end, true));
    };
    const auto tiers = [&](const char* noun, unsigned have, const char* how, std::initializer_list<std::pair<unsigned, unsigned>> levels) {
        for (auto [target, points] : levels)
            goals.push_back({std::format("{} {}{}", target, noun, target == 1 ? "" : "s"), how, have, target, points});
    };
    switch (monument) {
    case Honor: {
        const auto& t = s.titles;
        // Slot 39 is reserved. Commander and Codex share a single reward.
        const unsigned total = count(t, 0, t.size()) - t[39] - (t[1] && t[53]);
        goals.push_back({"Account link credit", "The calculator includes these points automatically. Link both accounts to claim rewards in GW2.", 1, 1, 3});
        goals.push_back({"PvP statue", "Display a qualifying PvP title. One route is Zaishen rank 3 from opening the Zaishen Chest.",
                         unsigned(t[0] || t[1] || t[3] || t[4] || t[52] || t[53]), 1, 3});
        tiers("Honor statue", total, "Display distinct titles or feats. Finishing each campaign earns a Hero statue.",
              {{1,2}, {5,3}, {10,1}, {15,1}, {20,1}, {25,1}, {30,1}, {35,1}, {40,1}});
        break;
    }
    case Devotion: {
        const auto& m = s.minis;
        goals.push_back({"Rare miniature", "Dedicate one gold miniature, such as a Miniature Shiro.", m[2], 1, 1});
        goals.push_back({"Unique miniature", "Dedicate a green miniature, such as a Miniature Bone Dragon.", m[3], 1, 1});
        tiers("miniature", m[0] + m[1] + m[2] + m[3], "Open birthday presents or trade for undedicated miniatures. Dedicate each distinct miniature once.",
              {{1,1}, {20,2}, {30,1}, {40,1}, {50,1}});
        break;
    }
    case Fellowship: {
        const auto& c = s.companions;
        const auto pets = count(c, 24, 28);
        const auto total = count(c, 0, c.size());
        goals.push_back({"Hero statue", "Bring a hero with upgraded armor. M.O.X. is ready as soon as you recruit him.", total - pets, 1, 1});
        goals.push_back({"Animal companion", "Bring an evolved level 20 pet with Charm Animal or Comfort Animal equipped.", pets, 1, 1});
        goals.push_back({"Rare animal companion", "Display a Black Moa, Black Widow Spider or Imperial Phoenix. This also earns the pet point.", pets - c[24], 1, 1});
        tiers("companion", total, "Add different heroes and pets. Each rare pet has its own statue in addition to the generic pet statue.",
              {{5,2}, {10,1}, {20,1}, {30,1}});
        break;
    }
    case Valor:
        goals.push_back({"Destroyer weapon", "Craft one with Balthor Coalforge in Slavers' Exile or buy one from a player.", count(s.weapons,0,11), 1, 1});
        goals.push_back({"Tormented weapon", "Trade an Armbrace of Truth at the Gate of Anguish or use a Reverie Gift.", count(s.weapons,11,22), 1, 1});
        goals.push_back({"Oppressor's weapon", "Trade 10 Medals of Honor at Lion's Arch Keep after the War in Kryta.", count(s.weapons,22,33), 1, 1});
        tiers("weapon", count(s.weapons,0,33), "Dedicate different weapon types from the three sets. Different attributes of the same type count once.",
              {{1,1}, {5,1}, {11,2}, {15,1}});
        break;
    case Resilience:
        goals.push_back({"Elite Kurzick or Elite Luxon", "Craft a set in Vasburg Armory or the Leviathan Pits. Wear it at Resilience.", unsigned(s.armor[2] || s.armor[3]), 1, 1});
        goals.push_back({"Vabbian armor", "Bring rubies and sapphires to the armor crafters in the Kodash Bazaar.", unsigned(s.armor[7]), 1, 1});
        goals.push_back({"Obsidian armor", "Unlock the Eternal Forgemaster in the Fissure of Woe and craft the set.", unsigned(s.armor[13]), 1, 1});
        tiers("armor set", count(s.armor,0,20), "Wear matching prestige chest, hand, leg and foot armor. The headpiece is optional.", {{1,1}, {3,1}, {5,2}, {7,1}});
        break;
    default: break;
    }
    return goals;
}

// The order here is the calculator's legacy code order, including retired slots.
std::vector<HallOfMonuments::Goal> HallOfMonuments::Collection(const Stats& s, Monument monument)
{
    struct Entry { const char* name; const char* how; };
    static constexpr Entry titles[] = {
        {"Champion", "Reach Champion rank 3 through high-rated guild battles."},
        {"Codex Disciple / Commander", "Reach Codex rank 3. Legacy Commander rank 3 counts for the same statue."},
        {"Skillz", "Reach Gamer rank 3 through festival games. This statue does not award the PvP bonus."},
        {"Gladiator", "Reach Gladiator rank 3 in Random Arenas."},
        {"Hero", "Reach Hero rank 6 by earning fame in Heroes' Ascent."},
        {"Lightbringer", "Max the Lightbringer title by defeating Margonites and completing bounties."},
        {"Bookah", "Reach Asura rank 10 through hunts, quests and hero handbooks."},
        {"Delver", "Reach Deldrimor rank 10 through dungeons and dungeon guides."},
        {"Slayer", "Reach Norn rank 10 through hunts, quests and hero handbooks."},
        {"Ebon Vanguard Agent", "Reach Ebon Vanguard rank 10 through Charr hunts and quests."},
        {"Defender of Ascalon", "Reach level 20 before leaving pre-Searing Ascalon."},
        {"Tyria Cartographer", "Explore 100% of Tyria for the Grandmaster Cartographer title."},
        {"Guardian of Tyria", "Complete every Tyria mission with all bonuses or Master's rewards in Hard Mode."},
        {"Protector of Tyria", "Complete every Tyria mission with all bonuses or Master's rewards in Normal Mode."},
        {"Tyria Skill Hunter", "Capture every elite skill required for Tyria with Signets of Capture."},
        {"Tyria Vanquisher", "Clear every vanquishable area in Tyria in Hard Mode."},
        {"Cantha Cartographer", "Explore 100% of Cantha for the Grandmaster Cartographer title."},
        {"Guardian of Cantha", "Complete every Cantha mission with all bonuses or Master's rewards in Hard Mode."},
        {"Protector of Cantha", "Complete every Cantha mission with all bonuses or Master's rewards in Normal Mode."},
        {"Cantha Skill Hunter", "Capture every elite skill required for Cantha with Signets of Capture."},
        {"Cantha Vanquisher", "Clear every vanquishable area in Cantha in Hard Mode."},
        {"Savior of the Kurzicks", "Spend Kurzick faction on alliance donations or rewards to reach rank 4."},
        {"Savior of the Luxons", "Spend Luxon faction on alliance donations or rewards to reach rank 4."},
        {"Elona Cartographer", "Explore 100% of Elona for the Grandmaster Cartographer title."},
        {"Guardian of Elona", "Complete every Elona mission with all bonuses or Master's rewards in Hard Mode."},
        {"Protector of Elona", "Complete every Elona mission with all bonuses or Master's rewards in Normal Mode."},
        {"Elona Skill Hunter", "Capture every elite skill required for Elona with Signets of Capture."},
        {"Elona Vanquisher", "Clear every vanquishable area in Elona in Hard Mode."},
        {"Ale-Hound", "Earn 10,000 Drunkard points by consuming alcoholic drinks."},
        {"Party Animal", "Use fireworks, tonics and other party items for 10,000 party points."},
        {"Master of the North", "Earn 1,000 points from northern exploration, missions, dungeons and vanquishes."},
        {"Legendary Cartographer", "Earn all three Grandmaster Cartographer titles on one character."},
        {"Legendary Guardian", "Earn Protector and Guardian in all three campaigns on one character."},
        {"Legendary Skill Hunter", "Complete all three campaign Skill Hunter titles on one character."},
        {"Legendary Vanquisher", "Complete all three campaign Vanquisher titles on one character."},
        {"Fortune", "Reach Lucky rank 2 by retaining lockpicks or playing festival games."},
        {"Sweet Tooth", "Consume sweets worth 10,000 Sweet Tooth points."},
        {"Spearmarshal", "Max the Sunspear title through bounties, quests and books."},
        {"Survivor", "Earn 1,337,500 experience without dying between gains."},
        {}, // unused
        {"Treasure Hunter", "Max the Treasure Hunter title by opening high-end chests."},
        {"Misfortune", "Reach Unlucky rank 2 by breaking lockpicks or losing festival games."},
        {"Source of Wisdom", "Identify 10,000 gold items to max the Wisdom title."},
        {"Hero of Tyria", "Finish Prophecies by completing Hell's Precipice."},
        {"Hero of Cantha", "Finish Factions by completing Imperial Sanctum."},
        {"Hero of Elona", "Finish Nightfall by completing Abaddon's Gate."},
        {"Sorrow's Furnace", "Complete The Final Assault in Sorrow's Furnace."},
        {"The Deep", "Defeat Kanaxai at the end of The Deep."},
        {"Urgoz's Warren", "Defeat Urgoz at the end of Urgoz's Warren."},
        {"Fissure of Woe", "Complete all eleven Fissure of Woe quests in one visit."},
        {"The Underworld", "Complete the Underworld quests and defeat Dhuum."},
        {"Domain of Anguish", "Defeat Mallyx the Unyielding in the Ebony Citadel."},
        {"Zaishen Supporter", "Use 200 Zaishen Keys on the Zaishen Chest to reach rank 3."},
        {} // Codex shares the Commander statue above
    };
    static constexpr const char* companions[] = {
        "Zenmai", "Norgu", "Goren", "Zhed Shadowhoof", "General Morgahn", "Margrid the Sly", "Tahlkora", "Razah",
        "Master of Whispers", "Koss", "Dunkoro", "Melonni", "Acolyte Jin", "Acolyte Sousuke", "Vekk", "Livia",
        "Hayda", "Ogden Stonehealer", "Pyre Fierceshot", "Jora", "Kahmu", "Xandra", "Anton", "Gwen",
        "Animal Companion", "Black Moa", "Imperial Phoenix", "Black Widow Spider", "Olias", "M.O.X."
    };
    static constexpr const char* pets[] = {
        "Bring your own evolved level 20 pet and dedicate it at Fellowship.",
        "Charm the Black Moa in Ferndale after The Beak of Darkness. Bring it to Fellowship.",
        "Charm a phoenix in the Divine Path after defeating Shiro. Raise it to level 20.",
        "Charm a Black Widow after completing a Reaper's quest in the Underworld."
    };
    static constexpr const char* armor[] = {
        "Elite Canthan", "Elite Exotic", "Elite Kurzick", "Elite Luxon", "Imperial Ascended", "Ancient", "Elite Sunspear",
        "Vabbian", "Primeval", "Asuran", "Norn", "Silver Eagle", "Monument", "Obsidian",
        "Granite Citadel Elite", "Granite Citadel Exclusive", "Granite Citadel Ascended",
        "Marhan's Grotto Elite", "Marhan's Grotto Exclusive", "Marhan's Grotto Ascended"
    };
    static constexpr const char* craft[] = {
        "Craft an elite Canthan set in the Divine Path after Imperial Sanctum.",
        "Craft an elite Exotic set for an eligible profession in the Divine Path.",
        "Bring amber to the armor crafters in Vasburg Armory.",
        "Bring jadeite to the armor crafters in Leviathan Pits.",
        "Craft an elite Imperial set for an eligible profession in the Divine Path.",
        "Visit the armor crafter in the Bone Palace in the Desolation.",
        "Visit the elite armor crafter at the Command Post in Kourna.",
        "Craft this set with rubies and sapphires at the Kodash Bazaar.",
        "Craft this set at the Throne of Secrets after Abaddon's Gate.",
        "Reach Asura rank 5 and visit the armor crafter in Rata Sum.",
        "Reach Norn rank 5 and visit the armor crafter in Gunnar's Hold.",
        "Reach Deldrimor rank 5 and visit the armor crafter in the Central Transfer Chamber.",
        "Reach Ebon Vanguard rank 5 and visit the armor crafter in the Eye of the North.",
        "Complete the Eternal Forgemaster's quests in the Fissure of Woe to craft this set."
    };
    static_assert(std::size(titles) == std::tuple_size_v<decltype(s.titles)>);
    static_assert(std::size(companions) == std::tuple_size_v<decltype(s.companions)>);
    static_assert(std::size(armor) == std::tuple_size_v<decltype(s.armor)>);
    std::vector<Goal> rows;
    if (monument == Honor) {
        for (size_t i = 0; i < std::size(titles); ++i)
            if (titles[i].name)
                rows.push_back({titles[i].name, titles[i].how, unsigned(s.titles[i] || (i == 1 && s.titles[53])), 1, 0});
    }
    else if (monument == Fellowship) {
        for (size_t i = 0; i < std::size(companions); ++i) {
            const char* how = "Upgrade this hero's armor through a Nightfall challenge mission, then bring them to the Hall.";
            if (i == 29)
                how = "Recruit M.O.X. and bring him straight to Fellowship. His armor is already upgraded.";
            else if (i >= 24 && i <= 27)
                how = pets[i - 24];
            else if (i >= 14 && i <= 23)
                how = "Upgrade with Cloth of the Brotherhood or Deldrimor Armor Remnants, then visit Fellowship.";
            rows.push_back({companions[i], how, unsigned(s.companions[i]), 1, 0});
        }
    }
    else if (monument == Valor) {
        constexpr const char* sets[] = {"Destroyer", "Tormented", "Oppressor's"};
        constexpr const char* types[] = {"Axe", "Bow", "Daggers", "Focus", "Maul", "Scepter", "Scythe", "Shield", "Spear", "Staff", "Sword"};
        const auto sources = Goals(s, Valor);
        for (size_t i = 0; i < s.weapons.size(); ++i) {
            const auto group = i / std::size(types);
            rows.push_back({std::format("{} {}", sets[group], types[i % std::size(types)]), sources[group].how, unsigned(s.weapons[i]), 1, 0});
        }
    }
    else if (monument == Resilience) {
        for (size_t i = 0; i < std::size(armor); ++i) {
            const auto how = i < std::size(craft) ? craft[i] : "Craft the matching prestige set in this outpost. Available styles depend on your profession.";
            rows.push_back({armor[i], how, unsigned(s.armor[i]), 1, 0});
        }
    }
    else if (monument == Devotion) {
        constexpr const char* rarities[] = {"Common", "Uncommon", "Rare", "Unique"};
        constexpr const char* sources[] = {"White miniatures from birthday presents or player trades.", "Purple miniatures from birthday presents or player trades.",
                                          "Gold miniatures include Shiro Tagachi and the Lich.", "Green miniatures include the Bone Dragon and Gwen."};
        for (size_t i = 0; i < s.minis.size(); ++i)
            rows.push_back({rarities[i], sources[i], s.minis[i], 0, 0});
    }
    return rows;
}
