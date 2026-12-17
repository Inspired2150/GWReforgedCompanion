# Notices and credits

GW Companion is its own project, but it stands on other people's work. This file lists what it uses and under which
license. If you think something is missing or wrong, please open an issue.

GW Companion is an unofficial, free fan project. It is not made by, affiliated with or endorsed by ArenaNet or NCSOFT.

© ArenaNet LLC. All rights reserved. NCSOFT, ArenaNet, Guild Wars, Guild Wars 2, GW2, Heart of Thorns, Path of Fire,
End of Dragons, Secrets of the Obscure, Janthir Wilds, Visions of Eternity, and all associated logos, designs, and
composite marks are trademarks or registered trademarks of NCSOFT Corporation. All other trademarks are the property of
their respective owners.

## GWToolbox++ (Guild Wars Dev Hub)

https://github.com/gwdevhub/GWToolboxpp, MIT license.

GW Companion is not a fork of GWToolbox++ and shares no build with it, but it grew out of ideas and code from it, and the
project would not exist without it. Specifically:

- `third_party/GWCA` (headers and the prebuilt `gwca.dll` / `gwca.lib`) is the GWCA library as shipped with GWToolbox++.
- `src/core/Shaders/*` are the world-line shaders from GWToolbox++'s minimap (compiled output).
- `src/core/DailyQuestData.cpp` holds the Zaishen quest cycles (the order of the missions, bounties, combat and vanquish quests) as GWToolbox++'s daily quests window has them.
- `resources/mission_map/portal_connections.json` and the map file id table `map_file_ids.json` are derived from data
  in GWToolbox++ (the zone connection data and `maps_constant_data.h`).
- `src/features/WorldMapConstants.h` takes the positions of the elite skill bosses from GWToolbox++.
- The list of travel portal models in `src/features/MissionMap.cpp` comes from GWToolbox++.
- `src/core/Prices.cpp` (the table that tells runes, insignias, dyes and materials apart) and the material names in
  `src/features/ItemTools.cpp` come from GWToolbox++'s price checker and encoded strings. The prices themselves are
  fetched from the public list at https://kamadan.gwtoolbox.com.
- The item right-click menu, bulk moves, and identify and salvage in bulk follow GWToolbox++'s inventory manager,
  re-implemented here.
- The approach for reading a map's pathing data and draping a line over stairs and bridges follows GWToolbox++'s
  pathfinding and terrain code, re-implemented here.

```text
MIT License

Copyright (c) 2024 Guild Wars Dev Hub

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## GWCA

https://github.com/GregLando113/GWCA (the library GWToolbox++ builds on). It reads and drives Guild Wars. GW Companion
loads its own copy of it.

```text
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, and/or merge copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## GuildWarsMapBrowser

https://github.com/Jonathan-Greve/GuildWarsMapBrowser by Jonathan Bjørn Greve. The files in `src/gamedat/` (archive
entry decompression and ATEX texture decoding) are derived from it and used under its license, which is reproduced here
as it requires. Credit to the original author: Jonathan Bjørn Greve, https://github.com/Jonathan-Greve/GuildWarsMapBrowser.

```text
Custom License

Copyright (c) [2023] [Jonathan Bjørn Greve]

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

1. The above copyright notice, this permission notice, and a link to the original repository (https://github.com/Jonathan-Greve/GuildWarsMapBrowser) shall be included in all
copies or substantial portions of the Software.

2. Users must provide credit to the original author [Jonathan Bjørn Greve], either by including the author's name and a link to the original repository (https://github.com/Jonathan-Greve/GuildWarsMapBrowser) in the documentation, or by visibly displaying the author's name and the link to the original repository in any derived software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Dear ImGui

https://github.com/ocornut/imgui, MIT license. `third_party/imgui_backends/` is its Win32 backend with one change
(described in the README there). The rest of Dear ImGui is fetched at build time.

```text
The MIT License (MIT)

Copyright (c) 2014-2026 Omar Cornut

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Fetched at build time

These are not stored in this repository; CMake / vcpkg download them when you build. Each keeps its own license.

- MinHook (BSD-2-Clause), https://github.com/TsudaKageyu/minhook
- glaze (MIT), https://github.com/stephenberry/glaze
- DirectXTex (MIT), https://github.com/microsoft/DirectXTex
- IconFontCppHeaders (zlib), https://github.com/juliettef/IconFontCppHeaders, with Font Awesome (free license:
  icons CC BY 4.0, fonts SIL OFL 1.1), https://fontawesome.com
- imgui-fonts, https://github.com/HasKha/imgui-fonts, which packages the fonts the interface uses
  (including Source Sans Pro, SIL OFL 1.1)

## Art

`assets/ui/` is original artwork for this project.

`assets/gw2/` holds user interface textures and map icons from Guild Wars 2, some of them cropped, resized or shaded.
They belong to ArenaNet / NCSOFT. The MIT license of this project does **not** cover them, and they will be removed if
ArenaNet asks.

`assets/gw1/attributes/` contains original attribute paintings made for this project.

The other folders in `assets/gw1/` hold Guild Wars art, including
hero, profession and pet portraits, cut from pictures on the Guild Wars Wiki
(https://wiki.guildwars.com) and resized, and profession icons. They belong to ArenaNet / NCSOFT. The MIT license of
this project does **not** cover them, and they will be removed if ArenaNet asks.
