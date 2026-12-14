# GW Companion

GW Companion is an overlay for Guild Wars 1 that gives the game's interface a Guild Wars 2 look. The health bars,
action bar, minimap, inventory and a few other pieces are replaced with cleaner versions drawn on top of the game, and
a handful of things the game never had are added along the way, like a proper vault window and a damage meter.

It runs on its own, with its own launcher and settings. It started from a copy of GWToolbox++'s code but is a separate
project now (credits are in [NOTICE.md](NOTICE.md)). The two have grown to do many of the same things, so running both
at once is not recommended.

## Disabled in PvP

**GW Companion does not work in PvP matches.** It unloads itself when you join one and will not load during one; load it
again after the match. PvP towns and outposts are fine.

Versions 0.2.0 and older **crash Guild Wars** when you join a PvP match, so update if you have one of those.

## Download

### [⬇ Download GW Companion](https://github.com/Inspired2150/GWReforgedCompanion/releases/latest/download/GWCompanion.zip)

1. Click the link above to download `GWCompanion.zip`.
2. Right-click it and choose **Extract All**.
3. Start Guild Wars, double-click `GWCompanionLauncher.exe` and press **Load**.

Nothing else needs installing. The program is not code-signed, so Windows may say it "protected your PC" the first time:
choose **More info**, then **Run anyway**. Some antivirus programs dislike any program that loads into a game.

- The gold compass on the screen opens the settings. If you hide it, the launcher's **Settings** button brings it back.
- To have it load by itself, leave the launcher open and tick **Load automatically when a client starts**.
- The launcher says when there is a newer version and, when you press **Update**, fetches it, swaps it in and loads it
  again. Your settings stay in `Documents\GWReforgedCompanion`.

**Use at your own risk.** GW Companion reads and draws over a running game client, like other community tools do. It
can sort your bags, identify and salvage in bulk, and automatically sell items you mark as junk if you enable it. It
is not endorsed by ArenaNet, and you are responsible for following the game's rules.

## What you get

**Your party and the fight**
- Party, hero, henchman and pet frames, in groups you can drag around. Health bars come in the classic style or the
  Guild Wars 2 one, and effects are laid out the way Guild Wars 2 does it: short buffs, long buffs, then conditions
  and hexes. Your heroes' health is shown in points, worked out from their level and what they wear.
- The game's own Party window closes when you leave a town and comes back when you return. Press P to open it while
  you are out.
- A bottom action bar with a health globe, your skills split to either side and your energy shown as gems. If you
  have a pet, its bar sits above it with fight, guard and avoid combat buttons.
- A target frame with name, level and health, and the conditions, hexes and enchantments on your target. Each
  effect's outline runs down as the effect runs out.
- An experience bar, with the skill points you have earned.
- A damage meter with a bar per player and a breakdown by skill and target. It keeps counting across zones until you
  reset it yourself.
- Loot beams: a pillar of light over drops worth picking up, coloured by quality. You can also set a price above which
  a drop counts as valuable.

**Maps and getting around**
- A minimap and a mission map overlay that show the ground you can actually walk on. The minimap can paint it with the
  zone's own ground textures, read from your Gw.dat.
- A soft fog of war over the ground you have not been near yet, so what is explored shows at a glance. It starts
  fresh every time you enter a zone.
- Exits and dungeon entrances are marked, and pointing at one tells you where it leads and how far away it is. The way
  out of a dungeon is learned from where you appear the first time you walk in. Shrines, chests, merchants, friendly
  NPCs, collectors, storage, rune vendors, lost notes, dungeon maps and the like get their own icons, animals you can
  charm get a paw, enemies show up as skulls (a horned one for bosses, told by the game's boss mark or by their
  health), the chest at the end of a dungeon has its own icon, and fallen heroes are marked so you can find them.
- Left-click a dot on the minimap to target it, or hold Ctrl and click to ping a spot for your party.
- Navigation: set a marker, or follow your active quest, and a line leads you there on the minimap, the mission map,
  the world map and on the ground in front of you. It goes through other zones when it has to, and to the boat if the
  place is on another continent. It leads to a dungeon's entrance too (a guess from where the dungeon's icon is on the
  world map, when the data does not know it), and when there is no way on foot from where you are, it names the
  unlocked town to travel to by the map first.
- Fast travel: hold a key to open a wheel of your cities and let go to travel there.
- On the world map every dungeon is marked clearly, you can hover and right-click quest markers to make a quest
  active, and see where the elite skill bosses are, filtered by profession and by whether you have the skill. A panel in the top left corner shows how much
  of the world you have completed (missions, cities and outposts, vanquishes, elite skills, bonus objectives) and your
  Hall of Monuments points. The rest of the interface steps aside while the map is open.
- A quest tracker that shows your active quest, the closest story quest with what is left on it, and the other quests
  in the zone. Steps are listed in the order of the quest log, with finished ones struck through and greyed. A goal of
  faction points shows how many you have against how many it asks for, and pointing at a step shows the quest's own
  text and reward. In a mission or dungeon it leads with the area's objectives. It also warns you when the way to a quest leads through a mission you have not unlocked. The place
  the game marks for the quest you are following is remembered, so quests you are not following can later be shown
  where they go.

**Inventory, bags and vault**
- The Inventory (I) is rebuilt after Guild Wars 2's Hero window: your character or hero large in the middle (drag to turn
  them), armour and weapon sets beside them, attributes, and on the left everything you carry, with a filter and a
  search. The faces along the top switch between your party: in a town, add a hero from a plus, and right-click a face
  to remove them. Drag things onto the slots or double-click them to equip,
  and double-click a rune, insignia, inscription or staff wrapping to choose the piece to give it to. Move the window
  by the dotted strip in its title bar.
- The Bags window (B) is laid out like Guild Wars 2's: all your bags as one grid, with a search box that leaves only what matches,
  a sort, a size you can drag both ways, a row for your kits and keys, your equipment pack as a section of its own, and your gold and faction points along the bottom.
  A button identifies everything at once. Double-click an identification or salvage kit, and then click the item to use it on. Drag an item out of the bags onto
  the world to drop it, or, in a town where it cannot be dropped, to destroy it after a prompt.
- Your backpack, belt pouch, bags and equipment pack wear Guild Wars 2's bag icons, by how many places each holds.
  Drag a carried bag onto its slot or double-click it to equip it, right-click a worn one to take it off once it is empty,
  and double-click a rune of holding, then click the bag to upgrade.
- Alt-click a stack in Bags or Inventory, or use its right-click menu, to mark or unmark it as junk. Search for
  `junk` to review your marks, or click the junk total in Bags. Right-click that total to clear all marks.
  Marks last for the current session. **Items → Junk Management** lets you turn on automatic selling when you
  open a merchant. It is off by default and leaves your chosen tab open.
- The friends list (N) is laid out like Guild Wars 2's Contacts window: your status, your friends with where they are,
  and your ignore list. Type a name and press the plus to add someone, double-click a friend to whisper, and right-click
  for invite, ignore and remove.
- The game's "Menu" button becomes Guild Wars 2's row of menu icons: the gear opens the game's menu as before, and the
  others open contacts, hero, bags, build, training, quests, party search, guild and the world map.
- Right-click a trophy for **Deposit all trophies**, or right-click the deposit button on the Bags window.
- Effects stand in Guild Wars 2's three rows: buffs under 30 seconds as pennants, longer ones as squares, and conditions, hexes
  and death penalty as shields underneath. Death penalty and morale boost show their percentage.
- A small grid of dots beside the minimap shows how full your bags are.
- The vault is one resizable window for all your storage panes. You can search it, drag items between it and your bags,
  deposit and withdraw gold, drag materials out, and sort everything by kind.
- Searching your bags, vault or hero's item list finds more than names: kind (`trophy`, `sword`, `armor`), rarity or its colour
  (`gold`, `purple`), anything the item's text says, what it salvages into (`iron`), and `q9` for "Requires 9". Every word has to match;
  `-word` leaves items out and `"quoted words"` are matched as one piece. The kind and rarity words are English.
- **`/export`** in the game's chat writes your bags, vault and worn gear, your heroes' included, to a text file with each
  item's stats and value (`/export short` for just a list).
- A **Build** page in the Hero window takes the place of the game's Skills and Attributes window (K): your saved builds (the
  game's own template files), the bar, attributes and every skill of your two professions, with search and filters, for you or
  any hero picked in the tabs. Loading a build says which of its skills you do not have. Builds change in towns and outposts,
  as in the game. It can be switched off to get the game's window back.
- A **Quest Log** page in the Hero window, with a search, takes the place of the game's Quest Log (J), laid out like Guild Wars 2's Story
  Journal: quests in their groups, and the chosen one's objectives, story and rewards, with abandoning and travel. In a
  mission its objectives lead the list. It can be
  switched off to get the game's window back.
- A **Training** page in the Hero window takes the place of the game's Hero window (H), after Guild Wars 2's Training
  panel: level, skill points and experience over your factions, titles and unlocked skills, the chosen one in a large
  ring. A title's tick box shows it under your name.
- The Hero window's party tabs and add-hero list show each one's profession as a painting behind them, and Assassin,
  Ritualist, Paragon and Dervish attributes have paintings of their own.
- A right-click menu on any item: deposit or withdraw it and everything like it, open its wiki page, destroy it, or
  identify or salvage everything of a quality with a kit.

**Tooltips**
- Skills, items, things lying on the ground and map icons get tooltips in the Guild Wars 2 style, which fade in above
  the cursor.
- Item tooltips name the rarity and show runes, insignias and weapon upgrades the way Guild Wars 2 shows runes and
  sigils, empty places included. They also say how many you have in the vault, list salvage materials and which quest a
  quest item belongs to, and can show what traders pay for runes, insignias, dyes and materials.

Everything is set up from the GW Companion window, which opens from its floating button.

## What goes online

Apart from the game's own connection, GW Companion makes three requests of its own. The first two can be switched off.

- **Trader prices:** the public price list is fetched from `kamadan.gwtoolbox.com`, for the loot beams' price
  threshold and for trader prices in item tooltips, which are off unless you turn them on (switch both off to stop it). Nothing about you or your game is sent.
- **Hall of Monuments:** your points are asked of `hom.guildwars2.com`, which sends your character's name.
- **Updates:** the launcher asks `github.com` whether there is a newer release, and downloads it only when you press
  **Update**. Nothing about you is sent.

## Screenshots

![The interface in game](docs/screenshots/overview.jpg)

**The inventory window, after Guild Wars 2's Hero window**

| | |
|---|---|
| **Your character** | **A hero** |
| ![The inventory window](docs/screenshots/hero-window-character.jpg) | ![A hero's page](docs/screenshots/hero-window.jpg) |

| | |
|---|---|
| **Pet bar, energy and action bar** | **Unit frames** |
| ![Pet bar and action bar](docs/screenshots/pet-bar-and-action-bar.png) | ![Unit frames](docs/screenshots/unit-frames.png) |
| **Target frame** | **Quest tracker** |
| ![Target frame](docs/screenshots/target-frame.png) | ![Quest tracker](docs/screenshots/quest-tracker.png) |
| **Damage meter** | **Damage meter breakdown** |
| ![Damage meter](docs/screenshots/damage-meter.png) | ![Damage meter breakdown](docs/screenshots/damage-meter-tooltip.png) |
| **Minimap** | **Fast travel wheel** (hold a key, release to travel) |
| ![Minimap](docs/screenshots/minimap.png) | ![Fast travel wheel](docs/screenshots/travel-wheel.png) |
| **Item tooltip** | **Map quest tooltip** |
| ![Item tooltip](docs/screenshots/item-tooltip.png) | ![Quest tooltip on the map](docs/screenshots/quest-tooltip.png) |
| **Vault** | |
| ![Vault](docs/screenshots/vault.png) | |

**Mission map with the fog of war**

![Mission map with the fog of war](docs/screenshots/mission-map-fog-of-war.jpg)

The Guild Wars 2 style pieces are drawn from ArenaNet's textures, see [Art](#art) below.

## Art

All the art the interface uses comes with the project, under `assets/`:

```
assets/
  gw1/   Guild Wars portraits (heroes, professions, pets) and profession icons
  gw2/   Guild Wars 2 interface textures and map icons
  ui/    this project's own art
```

`gw1/` and `gw2/` are ArenaNet's art and not covered by this project's license; see [NOTICE.md](NOTICE.md).

## Building

You need Visual Studio with the C++ desktop workload, CMake, Git and [vcpkg](https://github.com/microsoft/vcpkg) (set
`VCPKG_ROOT`; Visual Studio's Developer PowerShell sets it when its vcpkg component is installed). The first configure
downloads the remaining dependencies, so it needs a network connection.

```powershell
cmake --preset vcpkg
cmake --build build --config RelWithDebInfo --parallel
```

The output is in `build/bin/RelWithDebInfo`: `GWCompanion.dll`, the launcher, `gwca.dll` and the `assets` folder.

The project is configured for the Visual Studio 2026 generator; change `generator` in `CMakePresets.json` for another
Visual Studio version.

To pack it into the zip that releases hand out (`dist/GWCompanion.zip`):

```powershell
powershell -ExecutionPolicy Bypass -File tools/package.ps1
```

## Coming from GWToolbox++

If there is a GWToolbox++ settings folder in your Documents, GW Companion takes the matching Unit Frames and Mission Map
options and remembered NPC health from it once, and shows your custom markers from it. Nothing is written back, and
GWToolbox++ is not needed to run GW Companion.

## License

[MIT](LICENSE). Third-party code and data are listed in [NOTICE.md](NOTICE.md).
