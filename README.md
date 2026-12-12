# GW Companion

GW Companion is an overlay for Guild Wars 1 that gives the game's interface a Guild Wars 2 look. The health bars,
action bar, minimap, inventory and a few other pieces are replaced with cleaner versions drawn on top of the game, and
a handful of things the game never had are added along the way, like a proper vault window and a damage meter.

It runs on its own, with its own launcher and settings, and it happily sits next to GWToolbox++ if you use that too.
It started from a copy of GWToolbox++'s code but is a separate project now (credits are in [NOTICE.md](NOTICE.md)).

## Download

### [⬇ Download GW Companion](https://github.com/Inspired2150/GWReforgedCompanion/releases/latest/download/GWCompanion.zip)

1. Click the link above to download `GWCompanion.zip`.
2. Right-click it and choose **Extract All**.
3. Start Guild Wars, double-click `GWCompanionLauncher.exe` and press **Load**.

Nothing else needs installing. The program is not code-signed, so Windows may say it "protected your PC" the first time:
choose **More info**, then **Run anyway**. Some antivirus programs dislike any program that loads into a game.

## What you get

**Your party and the fight**
- Party, hero, henchman and pet frames, in groups you can drag around. Health bars come in the classic style or the
  Guild Wars 2 one, and effects are laid out the way Guild Wars 2 does it: short buffs, long buffs, then conditions
  and hexes.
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
- Exits and dungeon entrances are marked, and pointing at one tells you where it leads. The way out of a dungeon is
  learned from where you appear the first time you walk in. Shrines, chests, merchants, collectors, storage, rune
  vendors, lost notes and dungeon maps and the like get their own icons, enemies show up as skulls (a horned one for
  bosses, told by the game's boss mark or by their health), the chest at the end of a dungeon has its own icon, and
  fallen heroes are marked so you can find them.
- Navigation: set a marker, or follow your active quest, and a line leads you there on the minimap, the mission map,
  the world map and on the ground in front of you. It goes through other zones when it has to, and to the boat if the
  place is on another continent. It leads to a dungeon's entrance too (a guess from where the dungeon's icon is on the
  world map, when the data does not know it), and when there is no way on foot from where you are, it names the
  unlocked town to travel to by the map first.
- Fast travel: hold a key to open a wheel of your cities and let go to travel there.
- On the world map you can hover and right-click quest markers to make a quest active, and the top left corner shows
  how much of the world you have completed (missions, cities and outposts, vanquishes, elite skills, bonus
  objectives), taken from what the game reports.
- A quest tracker that shows your active quest, the closest story quest with what is left on it, and the other quests
  in the zone. Steps are listed in the order of the quest log, with finished ones struck through and greyed. A goal of
  faction points shows how many you have against how many it asks for, and pointing at a step shows the quest's own
  text and reward. It also warns you when the way to a quest leads through a mission you have not unlocked. The place
  the game marks for the quest you are following is remembered, so quests you are not following can later be shown
  where they go.

**Inventory, bags and vault**
- The Inventory (I) shows the character or hero you pick, with their gear, attributes and weapon details. You can put
  a rune, insignia, inscription or staff wrapping onto a character's or hero's gear from the window.
- The Bags window (B) has a search box, a sort, your gold at the bottom, and your equipment pack as a section of its
  own. Double-click an identification or salvage kit, and then click the item to use it on. Drag an item out of the bags
  onto the world to drop it, or, in a town where it cannot be dropped, to destroy it after a prompt.
- The vault is one resizable window for all your storage panes. You can search it, drag items between it and your bags,
  deposit and withdraw gold, drag materials out, and sort everything by kind.
- A right-click menu on any item: deposit or withdraw it and everything like it, open its wiki page, destroy it, or
  identify or salvage everything of a quality with a kit. Tooltips also show salvage materials, trader prices for
  runes, insignias, dyes and materials, and which quest a quest item belongs to.

Everything is set up from the GW Companion window, which has its own floating button, or from the launcher.

## Screenshots

![The interface in game](docs/screenshots/overview.jpg)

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
| **Inventory** | **Vault** |
| ![Inventory](docs/screenshots/inventory.png) | ![Vault](docs/screenshots/vault.png) |

**Mission map with the fog of war**

![Mission map with the fog of war](docs/screenshots/mission-map-fog-of-war.jpg)

The Guild Wars 2 style pieces are drawn from ArenaNet's textures, see [Art](#art) below.

## Using it

1. Download or build `GWCompanionLauncher.exe` and `GWCompanion.dll` (keep them, and the `assets` folder, together).
2. Start Guild Wars, then start the launcher and press **Load** for your character.
3. To update, unload it from the **About** page in the companion window, then load the new build.

Guild Wars is a 32-bit game, so GW Companion is a 32-bit (x86) build.

**Use at your own risk.** GW Companion reads and draws over a running game client, like other community tools do. It
does not automate gameplay, but it is not endorsed by ArenaNet and you are responsible for following the game's rules.

### Art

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

## Migrating from GWToolbox++

If a GWToolbox++ settings folder is found in your Documents, GW Companion imports the matching Unit Frames and Mission
Map options, your custom markers, and remembered NPC health once, so it looks the way you left it. Nothing is written
back, and GWToolbox++ is not needed to run GW Companion.

## License

[MIT](LICENSE). Third-party code and data are listed in [NOTICE.md](NOTICE.md).
