#pragma once

namespace GW { struct AreaInfo; }

// Guild Wars 2's map icons, for the minimap and mission map: PNGs in assets/gw2/map/ (the number after each name below
// is the texture it comes from). The art is ArenaNet's, not this project's (see NOTICE.md). Without a file, the caller
// draws its own plain marker.
namespace MapIcons {
    enum class Icon {
        Exit,           // exit.png 157092
        Dungeon,        // dungeon.png 222267
        Stairs,         // stairs.png 222205
        Chest,          // chest.png 1534919, shut
        ChestOpened,    // chest_opened.png 155066
        Shrine,         // shrine.png 965718, the green cross, same as priest.png
        WeaponCrafter,  // weapon_crafter.png 1318654
        Weapons,        // weapons.png 1318657
        Armor,          // armor.png 1318660
        Fashion,        // fashion.png 1424221
        RareMaterial,   // rare_material.png 1313344
        Material,       // material.png 1318659
        Scroll,         // scroll.png 222595
        Rune,           // rune.png 1302771
        Dye,            // dye.png 223133
        Merchant,       // merchant.png 733322
        Trader,         // trader.png 1228921, collectors
        SkillTrainer,   // skill_trainer.png 154695
        Guild,          // guild.png 1318664
        Priest,         // priest.png 965718, resurrection
        Npc,            // npc.png 154689
        Quest,          // quest.png 102449, the green swirl
        Marker,         // marker.png 154701
        Flag,           // flag.png 1635145
        Door,           // door.png 1424216
        StairsUp,       // stairs_up.png 222195
        StairsDown,     // stairs_down.png 222193
        Key,            // ui/map_key.png, drawn for this project
        Lock,           // ui/map_lock.png, the same
        Boss,           // boss.png 102450, the horned skull
        DeadHero,       // dead_hero.png 222254, a hero who has fallen
        Champion,       // orange horned skull for explorable zones
        Skull,          // skull.png 102453, ordinary enemies
        Corpse,         // muted version of the ordinary skull
        Bank,           // bank.png 733323, storage
        Note,           // note.png 563464, a lost note or a dungeon map
        DungeonChest,   // dungeon_chest.png 156623, the chest at the end of a dungeon
        Tameable,       // tameable.png 993677, the paw print for a charmable animal
        FriendlyNpc,    // friendly_npc.png 157336, a friendly NPC with no service of its own
        CustomMarker,   // custom_marker.png 102427, a navigation marker placed by hand
        Count
    };

    Icon BossFor(const GW::AreaInfo* area);

    // Whether a name is that of the chest at the end of a dungeon (Chest of Kathandrax, Fendi's Chest...)
    bool IsDungeonChest(const std::string& name);

    // Draws the icon centred on a point, size pixels across. False (and nothing drawn) if the art is not there.
    bool Draw(ImDrawList* draw_list, Icon icon, const ImVec2& centre, float size, ImU32 tint = IM_COL32_WHITE);
} // namespace MapIcons
