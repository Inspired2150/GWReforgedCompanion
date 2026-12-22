# GW Companion

![GW Companion in North Kryta Province with party frames, quest tracker, skill bar and minimap](docs/screenshots/overview.png)

GW Companion brings a Guild Wars 2-style interface to Guild Wars 1. Manage your party, edit builds, organise your
bags and follow quests on the map. The overlay also includes a searchable vault and a damage meter.

GW Companion has its own launcher and settings. It started with code from GWToolbox++ and now runs independently.
We recommend running only one of the two at a time because their features overlap. See [NOTICE.md](NOTICE.md) for credits.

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

## Screenshots

### Build (K)

[Version 0.9.1](https://github.com/Inspired2150/GWReforgedCompanion/releases/tag/v0.9.1) groups skills under
full-width paintings for all 42 attributes across the ten professions. The skill bar stays in view while you scroll.

![A Mesmer and Necromancer build with skills grouped under Domination Magic, Fast Casting and Illusion Magic](docs/screenshots/build.png)

- Pick your character or a hero from the portraits at the top. You can change builds in towns and outposts.
- Drag a skill onto the bar, or select a slot and click a skill. Drag between slots to swap skills and right-click a slot to clear it.
- Click a trainable attribute's painting to see just its skills. Click it again to return to the full list.
  Use **Elite** or **Missing** to narrow the list, or search for a skill by name or effect.
- Choose **Ranks only** to compare attributes and spend points. The attributes with the most points come first.
  Bonuses from gear do not affect the order. The rows stay put until you move away from the **+** and **−** controls.
- Load a saved Guild Wars template or use **Paste code** and **Copy code** to share builds. If you lack any skills,
  the Build page lists them when you load the template.

### Skill tooltips

New in v0.10.0, below each skill description, and switched off in settings if you prefer the plain text:
**Facts under skills** reads English skill descriptions to show effects and their conditions at the displayed rank.

| Call of Haste | Signet of Clumsiness |
| --- | --- |
| ![Call of Haste showing a 30-second duration and 33% movement speed bonus](docs/screenshots/call-of-haste.png) | ![Signet of Clumsiness showing interruption, conditional damage, knockdown and adjacent range](docs/screenshots/signet-of-clumsiness.png) |

### Inventory (I)

| Your character | A hero |
| --- | --- |
| ![Character inventory and equipment](docs/screenshots/hero-window-character.jpg) | ![Hero inventory and equipment](docs/screenshots/hero-window.jpg) |

### Nameplates

![Three Echo enemies with overhead health bars, a target marker on Wavering Echo, and cast bars for Life Siphon and Power Shot](docs/screenshots/nameplates.png)

Hover a nameplate to highlight it. Click the name, health bar or cast bar to select that creature.
Enemy plates show casts and briefly flag interruptions. Smaller friendly plates appear when allies
take damage. Heroes have blue bars, pets and other allies green.

Priority casters such as Chill of Darkness have purple bars. To give a foe its own color, open
**Nameplates → Enemy colors** and choose **Use current enemy**, or type its full English name and
press **Add enemy**. Pick a color to apply it to every enemy with that name.

### Combat and exploration

| Pet bar, energy and action bar | Unit frames |
| --- | --- |
| ![Pet bar and action bar](docs/screenshots/pet-bar-and-action-bar.png) | ![Unit frames](docs/screenshots/unit-frames.png) |
| **Target frame** | **Quest tracker** |
| ![Target frame](docs/screenshots/target-frame.png) | ![Quest tracker](docs/screenshots/quest-tracker.png) |
| **Damage meter** | **Damage meter breakdown** |
| ![Damage meter](docs/screenshots/damage-meter.png) | ![Damage meter breakdown](docs/screenshots/damage-meter-tooltip.png) |
| **Minimap** | **Fast travel wheel** |
| ![Minimap](docs/screenshots/minimap.png) | ![Fast travel wheel](docs/screenshots/travel-wheel.png) |

### Vault

![Vault](docs/screenshots/vault.png)

### Mission map

![Mission map with fog of war](docs/screenshots/mission-map-fog-of-war.jpg)

## What you get

**Your party and the fight**
- Drag party, hero, henchman and pet frames as groups. Choose classic or Guild Wars 2 health bars.
  Hero health reflects buffs and debuffs in the field. In outposts or when live data is missing, Companion
  estimates maximum health from level, equipment, morale and death penalty.
- Short buffs appear as pennants, buffs lasting at least 30 seconds as squares, and conditions, hexes and death
  penalty as shields beneath them. Death penalty and morale boost show their percentages.
- Click a hero's profession icon to show or hide their skill bar below the party frame.
  The game's Party window is hidden by default. You can bring it back in Unit Frames settings.
- When you return to an outpost with a larger party limit, Companion can restore heroes who left because
  of a smaller limit. It only fills empty slots while you lead the same group.
- A bottom action bar with a health globe, your skills split to either side and your energy shown as gems. If you
  have a pet, its bar sits above it with fight, guard and avoid combat buttons.
- Weapon sets I to IV sit beside the skill bar, showing the equipped pair and the active set. Click one to switch;
  the game's own weapon bar can be restored in settings.
- A target frame with name, level and health, and the conditions, hexes and enchantments on your target. Each
  effect's outline runs down as the effect runs out.
- Combat text: damage you take and deal, healing, critical hits and blocked attacks flash at the point of impact.
- A damage monitor of its own, in its own settings page, for the skills that have just damaged you. Hover a row for
  the skill, and set its place, size, how many rows and how long they stay.
- An experience bar, with the skill points you have earned.
- The damage meter docks above the minimap. Click **+** or choose **Damage Meter → New window → Healing done → Add window**
  to compare healing and damage. Up to four windows can show different fights or share a fight selection.
  Click a row for a breakdown by skill and target. All windows share one combat history, so clearing it resets every meter.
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
  charm get a paw, and ordinary enemies get small red skulls. Enemy corpses have gray skulls while they remain
  in range. Minions and spirits are hidden on both maps. Bosses with a boss aura or a known boss ID get a horned
  skull, orange in explorable zones and red in dungeons. Dungeon chests and fallen heroes have their own icons.
- Left-click a dot on the minimap to target it, or hold Ctrl and click to ping a spot for your party.
- Navigation: set a marker, or follow your active quest, and a line leads you there on the minimap, the mission map,
  the world map and on the ground in front of you. It goes through other zones when it has to, and to the boat if the
  place is on another continent. It leads to a dungeon's entrance too (a guess from where the dungeon's icon is on the
  world map, when the data does not know it), and when there is no way on foot from where you are, it names the
  unlocked town to travel to by the map first.
- Every portal the data knows is marked on the minimap and mission map, with where it leads and whether it is one-way
  (the Domain of Anguish's four are told apart). Right-click near one and choose **Lead me to** to follow a line there.
  Statues and monuments are marked too.
- **Daily Quests** (a page in the Companion window) shows today's Zaishen Mission, Bounty and Vanquish quests, whether
  their zones are open to you, and buttons to travel there or be led there.
- Fast travel: hold a key to open a wheel of your cities and let go to travel there.
- Hover a dungeon entrance on the world map to check its quest requirements and whether you have the quest.
  You can hover and right-click quest markers to make a quest
  active, and see where the elite skill bosses are, filtered by profession and by whether you have the skill. A panel in the top left corner shows how much
  of the world you have completed (missions, cities and outposts, vanquishes, elite skills, bonus objectives) and your
  Hall of Monuments points. The rest of the interface steps aside while the map is open.
- A quest tracker that shows your active quest, the closest story quest with what is left on it, and the other quests
  in the zone. Steps are listed in the order of the quest log, with finished ones struck through and greyed. A goal of
  faction points shows how many you have against how many it asks for, and pointing at a step shows the quest's own
  text and reward. In a mission or dungeon it leads with the area's objectives. It also warns you when the way to a quest leads through a mission you have not unlocked, says how to open the Gate of Anguish, and
  turns its "travel to" lines into links you can click where travelling is allowed. The place
  the game marks for the quest you are following is remembered, so quests you are not following can later be shown
  where they go.

**Inventory, bags and vault**
- The Inventory (I) is rebuilt after Guild Wars 2's Hero window: your character or hero large in the middle (drag to turn
  them), armour and weapon sets beside them, attributes, and on the left everything you carry, with a filter and a
  search. The faces along the top switch between your party: in a town, add a hero from a plus, and right-click a face
  to remove them. Drag things onto the slots or double-click them to equip,
  and double-click a rune, insignia, inscription or staff wrapping to choose the piece to give it to. Move the window
  by the dotted strip in its title bar.
- Choose **Achievements** (the trophy in Inventory) to see all five Hall of Monuments tracks.
  **Point goals** explains how to earn each milestone. **Collection** shows individual unlocks or miniature counts
  by rarity. Select **Missing only** to plan your next dedication. **Refresh** checks the latest calculator data.
  New dedications appear after you log out of your character. Companion checks again when you return.
  The guide also works with Hall of Monuments lookup disabled under World Completion.
- The Bags window (B) is laid out like Guild Wars 2's: all your bags as one grid, with a search box that leaves only what matches,
  a sort, a size you can drag both ways, a row for your kits and keys, your equipment pack as a section of its own, and your gold and faction points along the bottom.
  A button identifies everything at once. Double-click an identification or salvage kit, and then click the item to use it on. Drag an item out of the bags onto
  the world to drop it, or, in a town where it cannot be dropped, to destroy it after a prompt.
- Your backpack, belt pouch, bags and equipment pack wear Guild Wars 2's bag icons, by how many places each holds.
  Hover over a bag to highlight its contents in Bags or Inventory.
  Drag a carried bag onto its slot or double-click it to equip it, right-click a worn one to take it off once it is empty,
  and double-click a rune of holding, then click the bag to upgrade.
- Alt-click a stack in Bags or Inventory, or use its right-click menu, to mark or unmark it as junk. Search for
  `junk` to review your marks, or click the junk total in Bags. Right-click that total to clear all marks.
  Marks last for the current session. **Items → Junk Management** lets you turn on automatic selling when you
  open a merchant. It is off by default and leaves your chosen tab open.
- Right-click a trophy for **Deposit all trophies**, or right-click the deposit button on the Bags window.
- A small grid of dots beside the minimap shows how full your bags are.
- The vault is one resizable window for all your storage panes. You can search it, drag items between it and your bags,
  deposit and withdraw gold, and drag materials out. Sort fills Material Storage from your vault panes first,
  then sorts the remaining items by kind. Any excess stays in the vault.
- Searching your bags, vault or hero's item list finds more than names: kind (`trophy`, `sword`, `armor`), rarity or its colour
  (`gold`, `purple`), anything the item's text says, what it salvages into (`iron`), and `q9` for "Requires 9". Every word has to match;
  `-word` leaves items out and `"quoted words"` are matched as one piece. The kind and rarity words are English.
- **`/export`** in the game's chat writes your bags, vault and worn gear, your heroes' included, to a text file with each
  item's stats and value (`/export short` for just a list).
- A right-click menu on any item: deposit or withdraw it and everything like it, open its wiki page, destroy it, or
  identify or salvage everything of a quality with a kit.

**Chat**
- The game's chat log appears in a Guild Wars 2 style pane with tabs you can rename and filter, channel routing,
  unread highlights, and a collapsed recent-only view. Turn it off in settings to use the game's own chat window.

**Hero pages and contacts**
- The [Build page (K)](#build-k) replaces Skills and Attributes. Turn it off in settings to use the game's own window.
- In an outpost, click **+** above Equipment or Build to add a hero. The list sorts by profession and name.
  Hover a profession icon to see its name and available hero count. Click it to filter, or choose **All** to reset.
- **Quest Log (J)** lets you search quests, review objectives and rewards, travel or abandon a quest.
  Mission objectives appear first during a mission. You can switch back to the game's Quest Log in settings.
- **Training (H)** shows your level, skill points, experience, factions, titles and unlocked skills.
  Tick a title to display it under your name.
- **Contacts (N)** shows your status, friends and their locations, and your ignore list. Type a name and press
  **+** to add someone. Double-click a friend to whisper or right-click to invite, ignore or remove them.
- The top-left menu icons open Contacts, Hero, Bags, Build, Training, Quest Log, Party Search, Guild and the
  world map. The gear opens the game's menu.

**Tooltips**
- Skills, items, things lying on the ground and map icons get tooltips in the Guild Wars 2 style, which fade in above
  the cursor.
- Elite skill bosses on the world map say when a boss is only there during a quest, in a mission or in a dungeon.
- Item tooltips name the rarity and show runes, insignias and weapon upgrades the way Guild Wars 2 shows runes and
  sigils, empty places included. They also say how many you have in the vault, list salvage materials and which quest a
  quest item belongs to, and can show what traders pay for runes, insignias, dyes and materials. Upgrades also show
  what they can roll, such as `[10-15%]`, where that is known.

Everything is set up from the GW Companion window, which opens from its floating button. Each feature's page also
has font size controls for the text it draws.

## What goes online

Apart from the game's own connection, GW Companion makes three requests of its own. The first two can be switched off.

- **Trader prices:** the public price list is fetched from `kamadan.gwtoolbox.com`, for the loot beams' price
  threshold and for trader prices in item tooltips, which are off unless you turn them on (switch both off to stop it). Nothing about you or your game is sent.
- **Hall of Monuments:** your points are asked of `hom.guildwars2.com`, which sends your character's name.
- **Updates:** the launcher asks `github.com` whether there is a newer release, and downloads it only when you press
  **Update**. Nothing about you is sent.

## Art

The download includes the interface artwork. The original attribute paintings are in
[`assets/gw1/attributes/`](assets/gw1/attributes/). The other Guild Wars portraits and profession icons live in
`assets/gw1/`, the Guild Wars 2 interface textures and map icons in `assets/gw2/`, and the project's other artwork
in `assets/ui/`.

ArenaNet's artwork is excluded from the project's MIT license. See [NOTICE.md](NOTICE.md) for credits and details.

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
