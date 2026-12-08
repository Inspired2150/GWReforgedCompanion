# GW Companion

A companion overlay for **Guild Wars 1**: clean, Guild Wars 2 flavoured interface pieces that sit on top of the game.
It is a standalone project. It has its own launcher, its own settings and its own copy of the game library, and it
runs on its own or side by side with GWToolbox++ (see [NOTICE.md](NOTICE.md) for credits; GW Companion is not a fork).

## What is in it

- **Unit Frames**: party, heroes, henchmen and pets in separate, draggable groups, with portraits and a choice of
  classic or Guild Wars 2 style health bars. Effects sit in three rows as in Guild Wars 2: temporary buffs, lasting
  buffs, then conditions and hexes.
- **Experience Bar** with skill points earned.
- **Action Bar**: the Guild Wars 2 bottom bar, with a health globe, your skills split to either side, energy and effects.
- **Pet Bar**: for your own pet, above the left half of the action bar: fight, guard and avoid combat buttons, its health,
  and the Guild Wars 2 pet portrait that looks most like it.
- **Quest Tracker**: your active quest, the closest story quest with what is left to do on it, and the other quests on
  the map, laid out like Guild Wars 2's.
- **Damage Meter**: bars per player in the style of the minimap and target frame, with per-second, percentage and
  compact number options, a breakdown per skill and target, and sizes you can tune.
- **Loot Beams**: pillars of light over drops worth picking up, coloured by quality, with a price filter for valuables.
- **Fast Travel**: hold a key for a wheel of your cities and let go to travel there.
- **Target Frame**: your target's name, level and health, with the conditions, hexes and enchantments on them. The outline
  of each effect runs out as the effect does.
- **Navigation**: place a marker (or follow your active quest) and a line leads you there on the minimap, the mission
  map, the world map and on the ground in front of you, through other zones when it has to. For a destination on
  another continent it leads to the boat.
- **Minimap** and **Mission Map** overlays with the walkable terrain, markers, and your own pins. The minimap can paint
  that terrain with the zone's own ground textures, read from your Gw.dat.
- **Inventory** (I), **Bags** (B) and **Vault**: your own windows in place of the game's, drawn like Guild Wars 2's. The
  inventory shows the character or hero you pick, with their equipment, attributes and gear details, and you can apply a
  rune, insignia, inscription or staff wrapping to the character's or a hero's gear from the window. The bag window has
  a search box, a sort, your gold at the bottom, and the equipment pack as its own category. The vault is one resizable window for all
  your storage panes, with search, drag and drop between it and your bags, deposit and withdraw gold, materials you can
  drag out of, and a sort that groups by kind.
- **Items**: a right-click menu on any item (deposit or withdraw it and everything like it, open its wiki page, destroy
  it, identify or salvage everything of a quality from a kit), and tooltip extras: salvage materials, trader prices for
  runes, insignias, dyes and materials, and the quest a quest item belongs to, inside square-cornered tooltips.
- **World map**: quest exclamation points you can hover and right-click (make a quest active), and routes across zones.
- **World Completion**: in the top left corner of the world map, as in Guild Wars 2: your progress overall and on the
  continent shown, from what the game reports (missions, unlocked cities and outposts, vanquishes, elite skills, mission
  bonus objectives). The rest of the interface steps aside while the map is open.

Everything is configured from the GW Companion window (its own floating button, or the launcher).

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

The Guild Wars 2 style pieces are drawn from ArenaNet's textures, see [Art](#art) below.

## Using it

1. Download or build `GWCompanionLauncher.exe` and `GWCompanion.dll` (keep them, and the `assets` folder, together).
2. Start Guild Wars, then start the launcher and press **Load** for your character.
3. To update, unload it from the **About** page in the companion window, then load the new build.

Guild Wars is a 32-bit game, so GW Companion is a 32-bit (x86) build.

**Use at your own risk.** GW Companion reads and draws over a running game client, like other community tools do. It
does not automate gameplay, but it is not endorsed by ArenaNet and you are responsible for following the game's rules.

### Art

The Guild Wars 2 style bars, map icons, quest tracker icons, target bar and compass button come with the project, in `assets/gw2/`. They are ArenaNet's art; see
[NOTICE.md](NOTICE.md).

The interface works without any other game art. Portraits and profession icons show up when the files are present
under `assets/` next to the DLL:

```
assets/
  hero_portraits/  profession_portraits/  pet_portraits/  professions/
```

These are not distributed here. Scripts to fetch them are planned; until then the features simply show a plain
placeholder where a picture would be.

## Building

You need Visual Studio (C++ desktop workload), CMake and [vcpkg](https://github.com/microsoft/vcpkg) (set `VCPKG_ROOT`).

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
