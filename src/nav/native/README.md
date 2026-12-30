# Detour

`Include/`, `Source/` and `License.txt` are the query half of [Recast & Detour](https://github.com/recastnavigation/recastnavigation) (zlib licence), byte for byte as WrathPlus keeps them in `third_party/detour`, which are AzerothCore's `deps/recastnavigation/Detour` at commit `93333d6a9eb00fdf0179adde30da3c17618207d6`. It is that copy because the server's mmaps are raw Detour tiles with its 64-bit polygon references (12, 21 and 31 bits), and because a client should find the way with the code the server uses. Don't edit these files.

`nav_shim.cpp` is wrathblood's own, ported from WrathPlus's `crates/wrathplus-nav/csrc/nav_shim.cpp` (MIT or Apache-2.0).
