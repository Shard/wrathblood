# What comes from others

- **[WrathPlus](https://github.com/artivus-labs/wrathplus)**, MIT or Apache-2.0. wrathblood is ported from it, at commit `1cba98f`. Test values are taken from its tests. Its licences are `LICENSE-MIT` and `LICENSE-APACHE`. Its Lua library for agents, `wp.*`, is in `src/wp` word for word, but for the few fixes that `tools/gen-wp.py` lists.
- **`uint`**, one of [Blood](https://blood-lang.org)'s own packages, MIT. It is fetched when building, not kept here.
- **[Recast Navigation](https://github.com/recastnavigation/recastnavigation)'s Detour**, zlib licence, as WrathPlus has it. In `src/nav/native`, with its `License.txt`.
- **[skrifa](https://github.com/googlefonts/fontations) 0.40**, MIT or Apache-2.0, copyright 2019 Colin Rothfels. `src/ui/hint.blood`, which runs the programs in TrueType fonts, is ported from it, and the pixels that `src/paint/glyphs_tests.blood` expects of letters are what it and [zeno](https://github.com/dfrg/zeno) 0.3.3, MIT or Apache-2.0, make of them.
- **[font-rs](https://github.com/raphlinus/font-rs)**, Apache-2.0, copyright 2015 Google Inc. Letters are filled its way in `src/paint/glyphs.blood`: each side of an outline adds to a table of sums.
- **[Lua](https://www.lua.org) 5.1.5**, MIT, with WrathPlus's changes and ours. In `src/luavm/native/lua`, with its `LICENSE`; `src/luavm/native/PATCHES.md` lists our changes.
- **[wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1**, MIT or Apache-2.0, with the [WebGPU headers](https://github.com/webgpu-native/webgpu-headers), BSD-3-Clause, copyright 2019-2023 the WebGPU native developers. `tools/gfx-fetch` brings them; they are linked into the programs that draw and are not kept here.
- **[minimp3](https://github.com/lieff/minimp3)**, CC0, at commit `e73087a`. Reads MP3 on Linux. In `src/sound/native/minimp3`, with its `LICENSE`.
- **[SDL 3](https://www.libsdl.org)**, zlib licence. On Linux the system's own is loaded when a window opens. Nothing of it is kept here.

**Nothing of the game is here.** Blizzard's interface, pictures, fonts and tables are read from the player's own install when a program runs, and what wrathblood makes of them stays in the player's folder. World of Warcraft belongs to Blizzard Entertainment, which has nothing to do with this project.
