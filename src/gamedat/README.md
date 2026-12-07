# Game archive decoders

The files in this folder read Guild Wars' own data archive (`Gw.dat`) and decode its textures. They are derived from
**GuildWarsMapBrowser** by Jonathan Bjørn Greve, https://github.com/Jonathan-Greve/GuildWarsMapBrowser, used under its
license, which is reproduced in the repository's `NOTICE.md`:

- `xentax.cpp` / `xentax.h`: decompression of archive entries
- `AtexReader.cpp` / `AtexReader.h`: ATEX/ATTX textures to RGBA
- `AtexAsm.cpp` / `AtexAsm.h`: ATEX decompression sub-codes
- `AtexDecompress.cpp` / `AtexDecompress.h`: ATEX decompression driver

`../core/TerrainBake.cpp` reads the terrain parts of a map file following the same project's description of them.
