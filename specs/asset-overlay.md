# Asset & TOML Overlay Mod (`mods/asset-overlay/`)

## 1. Purpose & Boundary
- **Owning sources**: [sdk/dt_asset_overlay_api.h](../sdk/dt_asset_overlay_api.h), [mods/asset-overlay/src/overlay_core.h](../mods/asset-overlay/src/overlay_core.h), [mods/asset-overlay/src/plugin_main.cpp](../mods/asset-overlay/src/plugin_main.cpp), [mods/asset-overlay/build.py](../mods/asset-overlay/build.py), [mods/asset-overlay/mod.json](../mods/asset-overlay/mod.json), [mods/asset-overlay/tests/test_asset_overlay.cpp](../mods/asset-overlay/tests/test_asset_overlay.cpp).
- **Separation rule**: Lives as an optional standalone freestanding Win64 plugin (`asset_overlay.dll`, priority `75`), keeping `version.dll` small and free of VFS/TOML-merge bloat.
- **Target builds**: Steam Builds `27184849` and `27140130` (`kernel32.dll`-only imports, `dt_mod_init`-only export).

## 2. Hook Surface (6 Chainable `hook_call` Sites)
| Site | Build `27184849` (`call -> target`) | Build `27140130` (`call -> target`) | Behavior |
|---|---|---|---|
| `Pack::readEntry` | `0x1343229 -> 0x133EB70` | `0x12D04E9 -> 0x12CBE70` | Serves memory/disk loose override or stock bytes, then applies priority-ordered key-level TOML patches. |
| `Pack::findEntry` (`isFile`) | `0x1340536 -> 0x133E690` | `0x12CD816 -> 0x12CB990` | Reports virtual/loose files as existing regular pack entries. |
| `Pack::findEntry` (`exists`) | `0x13406EE -> 0x133E690` | `0x12CD9CE -> 0x12CB990` | Reports virtual/loose files as existing pack entries. |
| `Pack::isDir` (`isDir`) | `0x1340396 -> 0x133E7B0` | `0x12CD676 -> 0x12CBAB0` | Reports parent directories of virtual/loose files as pack directories. |
| `Pack::isDir` (`exists`) | `0x13407EB -> 0x133E7B0` | `0x12CDACB -> 0x12CBAB0` | Reports parent directories in `exists()` directory fallback. |
| `Pack::listDir` | `0x13422A1 -> 0x1340870` | `0x12CF561 -> 0x12CDB50` | Appends deduplicated immediate child names from virtual/loose directories using the game's libstdc++ `operator new`/`operator delete`. |

## 3. Discovery, Composable TOML Patching & Public Service ABI v1
- Auto-mounts `<game_dir>/mods/<id>/overlay/` (priority `50`) and `<game_dir>/overlay/` (priority `100`) at startup.
- Regular files replace matching `data.pack` paths (higher priority wins); `*.toml.patch` files register as composable key-level TOML patches applied in ascending `(priority, sequence)` order.
- Key-level TOML merger preserves comments and untouched sections, updates matching `[section]` keys in place, inserts new keys into existing sections, appends new `[section]` tables, and appends `[[array_table]]` blocks (e.g. `[[catalog]]`) cleanly.
- Publishes `"dt.asset_overlay"` v1 ([sdk/dt_asset_overlay_api.h](../sdk/dt_asset_overlay_api.h)) via `DtHostApi::register_service()` so Vehicle Framework, Engine Sounds, and third-party native plugins can register runtime file overrides, disk roots, and TOML patches without touching `data.pack`.
- Uses a fixed-size 2048-slot open-addressed FNV-1a table so un-overridden `data.pack` lookups exit on the first probe with negligible overhead.

## 4. Verification
- `tests/test_plugins_freestanding.py` compiles `asset_overlay.dll` freestanding (verifying `kernel32.dll`-only imports, `dt_mod_init`-only export, `< 64 KiB` size, and `-Wframe-larger-than=3584`) and runs `mods/asset-overlay/tests/test_asset_overlay.cpp` under ASan+UBSan.
- `scripts/verify_plugin_offsets.py` verifies all 6 `hook_call` RVAs for Builds `27184849` and `27140130` with 0 byte/target mismatches and 0 cross-mod collisions.
