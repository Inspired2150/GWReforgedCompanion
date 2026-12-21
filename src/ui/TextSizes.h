#pragma once

#include <string_view>

// Base sizes before the panel's own scale. Multipliers preserve dynamic sizes.
namespace TextSizes {
    inline float plateName = 14.f;
    inline float plateHealth = 14.f;
    inline float plateCast = 14.3f;
    void Init();
    void Draw(std::string_view page);

    // Quest Tracker
    inline float questTitle = 21.4f;
    inline float questObjective = 19.3f;
    inline float questLine = 19.3f;
    inline float questSmall = 18.f;

    // Chat
    inline float chatHistory = 1.08f;
    inline float chatTab = 18.1f;
    inline float chatChannel = 16.7f;
    inline float chatInput = 17.3f;
    inline float chatMenu = 16.f;
    inline float dialogueSpeaker = 19.f;
    inline float dialogueBody = 17.f;
    inline float notification = 17.f;

    // Quest Page
    inline float journalSearch = 1.f;
    inline float journalStatus = 1.f;
    inline float journalList = 14.f;
    inline float journalGroup = 15.f;
    inline float journalTitle = 30.f;
    inline float journalPlace = 20.f;
    inline float journalGoal = 15.f;
    inline float journalBody = 14.f;
    inline float journalReward = 14.f;

    // Inventory Window
    inline float inventoryHero = 1.f;
    inline float inventoryHead = 15.f;
    inline float inventoryTabs = 11.5f;
    inline float inventorySearch = 1.f;
    inline float heroTitle = 29.4f;
    inline float heroLabel = 14.8f;
    inline float heroButton = 14.2f;
    inline float inventoryTitle = 27.f;
    inline float inventoryKey = 12.f;
    inline float bagLabel = 14.f;
    inline float vendorItem = 14.f;
    inline float bagFooter = 14.f;
    inline float stack = 14.f;
    inline float uses = 11.f;
    inline float inventoryDialog = 14.f;
    inline float vaultTitle = 24.f;
    inline float vaultLabel = 13.f;
    inline float equipmentHeading = 17.5f;
    inline float equipmentStat = 17.5f;
    inline float equipmentLabel = 16.f;
    inline float equipmentFilter = 14.f;
    inline float equipmentSet = 11.f;

    // Build Page
    inline float buildSearch = 1.f;
    inline float buildList = 15.f;
    inline float buildTitle = 18.f;
    inline float buildAttribute = 18.f;
    inline float buildRank = 17.f;
    inline float buildFilter = 14.f;
    inline float buildHelp = 13.f;

    // Training Page
    inline float trainingTitle = 22.f;
    inline float trainingLabel = 14.f;
    inline float trainingNumber = 12.f;
    inline float trainingDetail = 1.f;
    inline float achievementText = 17.f;

    // Friends Window
    inline float friendsTitle = 30.f;
    inline float friendsLabel = 14.f;
    inline float friendsName = 15.f;
    inline float friendsLocation = 15.f;

    // Action Bar
    inline float energy = 25.6f;
    inline float cooldown = 30.6f;
    inline float skillKey = 19.5f;
    inline float weaponKey = 13.f;
    inline float effectCount = 1.f;

    // Experience Bar
    inline float xp = 22.f;

    // Pet Bar
    inline float petHealth = 18.8f;

    // Target Frame
    inline float targetName = 14.5f;
    inline float targetLevel = 14.f;
    inline float targetHealth = 14.5f;
    inline float targetElite = 14.f;
    inline float cast = 14.f;

    // Damage Monitor
    inline float incoming = 14.f;

    // Unit Frames
    inline float unitName = 1.f;
    inline float unitHealth = 1.f;
    inline float unitLevel = 1.f;

    // Combat Text
    inline float critical = 34.f;
    inline float zero = 16.f;
    inline float heal = 22.f;
    inline float hurt = 25.f;
    inline float hit = 28.f;

    // Tooltips
    inline float tipName = 17.f;
    inline float tipBody = 16.f;
    inline float skillName = 17.f;
    inline float skillBody = 16.f;
    inline float skillCost = 15.f;
    inline float skillNote = 14.f;

    // Minimap
    inline float zone = 20.5f;
    inline float north = 1.f;

    // World Completion
    inline float worldTitle = 10.f;
    inline float worldPercent = 9.5f;
    inline float worldNumber = 10.f;
    inline float worldNote = 14.f;

    // Map Extras
    inline float mapLabel = 13.f;
    inline float mapDetail = 1.f;

    // Navigation
    inline float route = 1.f;

    // Fast Travel
    inline float travelPlace = 15.5f;
    inline float travelTitle = 18.f;
    inline float travelHint = 12.f;

    // Damage Meter
    inline float meterHeader = 1.f;
    inline float meterRows = 1.f;

    // Items
    inline float itemBatch = 1.f;
    inline float itemMenu = 1.f;
} // namespace TextSizes
