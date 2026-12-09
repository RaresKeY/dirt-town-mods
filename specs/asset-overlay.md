# Asset & TOML Overlay Mod (`mods/asset-overlay/`)

## 1. Purpose & Boundary
- **Owning sources**: [sdk/dt_asset_overlay_api.h](../sdk/dt_asset_overlay_api.h), [mods/asset-overlay/src/overlay_core.h](../mods/asset-overlay/src/overlay_core.h), [mods/asset-overlay/src/plugin_main.cpp](../mods/asset-overlay/src/plugin_main.cpp), [mods/asset-overlay/build.py](../mods/asset-overlay/build.py), [mods/asset-overlay/mod.json](../mods/asset-overlay/mod.json), [mods/asset-overlay/tests/test_asset_overlay.cpp](../mods/asset-overlay/tests/test_asset_overlay.cpp).
- **Separation rule**: Lives as an optional standalone freestanding Win64 plugin (`asset_overlay.dll`, version `0.2.0`, priority `75`), keeping `version.dll` small and free of VFS/TOML-merge bloat.
- **Target builds**: Full hook surface on Steam Builds `27184849` and `27140130`, plus `allow_unknown_build: true` fail-closed AOB survival mode for future builds (`kernel32.dll`-only imports, `dt_mod_init`-only export).

## 2. Hook Surface

### Known Builds (`27184849` & `27140130` — 6 Chainable `hook_call` Sites)
| Site | Build `27184849` (`call -> target`) | Build `27140130` (`call -> target`) | Behavior |
|---|---|---|---|
| `Pack::readEntry` | `0x1343229 -> 0x133EB70` | `0x12D04E9 -> 0x12CBE70` | Serves direct file override, stock bytes, or (when absent from stock `data.pack`) the lowest-priority `merge_toml` fallback `.toml`; then applies priority-ordered key-level TOML patches and declared `[[site_edit]]` edits in memory. |
| `Pack::findEntry` (`isFile`) | `0x1340536 -> 0x133E690` | `0x12CD816 -> 0x12CB990` | Reports direct overrides and `merge_toml` fallback `.toml` files as existing regular pack entries. |
| `Pack::findEntry` (`exists`) | `0x13406EE -> 0x133E690` | `0x12CD9CE -> 0x12CB990` | Reports direct overrides and `merge_toml` fallback `.toml` files as existing pack entries. |
| `Pack::isDir` (`isDir`) | `0x1340396 -> 0x133E7B0` | `0x12CD676 -> 0x12CBAB0` | Reports parent directories of virtual/loose files as pack directories. |
| `Pack::isDir` (`exists`) | `0x13407EB -> 0x133E7B0` | `0x12CDACB -> 0x12CBAB0` | Reports parent directories in `exists()` directory fallback. |
| `Pack::listDir` | `0x13422A1 -> 0x1340870` | `0x12CF561 -> 0x12CDB50` | Appends deduplicated immediate child names from virtual/loose directories using the game's libstdc++ `operator new`/`operator delete`. |

### Unknown Builds (`allow_unknown_build: true` — Fail-Closed AOB Survival Mode)
- Locates `.text` via a bounds-checked PE header walk (`find_pe_section`) and scans with `find_unique_pattern` for the unique 30-byte `ReadPackOrFile` prologue signature (`41 57 41 56 41 55 41 54 55 57 56 53 48 81 EC 28 04 00 00 48 8D BC 24 80 00 00 00 49 89 CC`).
- **Fail-closed contract**: requires **exact single match** in `.text`; if `0` or `> 1` matches occur, logs a warning and returns `DT_MOD_ERR_UNSUPPORTED_BUILD` without patching any bytes.
- Installs a 19-byte stolen-prologue trampoline (`dt_overlay_read_pack_or_file_orig`, living in the DLL's RX `.text` section with zero RWX allocations) via `DtHostApi::hook_jump` to redirect data-relative lookups to matching loose disk override files using a read-only local `GccString` (ABI-safe without requiring build-specific allocator RVAs), and logs clearly that loose-file overrides are active in AOB survival mode.

## 3. Discovery, Ordered Roots, Composable TOML Merging, `[[site_edit]]` & Public Service ABI v1
- **Ordered overlay roots (`<game_dir>/dt_overlays/order.toml`)**: Parses `[[overlay]]` entries (`id`, `path`, `priority`, `merge_toml`, optional `enabled`), rejecting any `..` traversal, drive letter, UNC, or absolute path escape via `normalize_rel_subpath`, and mounts valid enabled roots in ascending `(priority, sequence)` order.
- **Auto-discovered mod & user roots**: Mounts `<game_dir>/dt_mods/<id>/overlay/` (priority `50`), `<game_dir>/mods/<id>/overlay/` (priority `50`, skipped if `<id>` already exists under `dt_mods/`), and `<game_dir>/overlay/` (priority `100`).
- **Full-`.toml` key-level merging (`merge_toml = true`)**: Regular files override matching `data.pack` paths (higher priority wins); `*.toml.patch` files always register as key-level TOML patches. Inside `merge_toml = true` roots, standard `*.toml` files also register as key-level TOML patches (`allow_as_base = true`): existing stock `.toml` files merge key-by-key in ascending `(priority, sequence)` order without clobbering untouched keys or comments, while brand-new `.toml` files absent from `data.pack` are discovered via `findEntry`/`isDir`/`listDir` and served from the lowest-priority fallback `.toml` with higher-priority patches merged on top.
- **In-memory `[[site_edit]]` patching (`<game_dir>/dt_overlays/site_edits.toml`)**: Parses optional `[[site_edit]]` blocks (`file`, `find`, `replace`, and/or `append`, including multi-line TOML strings) and applies them in declared order after base file reads and key-level TOML merges. `find` requires an **exact single occurrence** (`0` or `> 1` occurrences skip safely without mutating); `append` cleanly adds a leading `\n` when the buffer does not already end in `\n`.
- **Index capacities & performance**: Fixed `.bss` tables (`kMaxFiles = 2048`, `kMaxPatches = 512`, `kHashSlots = 4096`, `kMaxTomlOps = 256`, `kMaxSiteEdits = 256`) keep un-overridden `data.pack` misses O(1) on the first probe while keeping the freestanding DLL compact (`< 64 KiB`) and every stack frame `< 3584` B.
- **Public `"dt.asset_overlay"` v1 service ([sdk/dt_asset_overlay_api.h](../sdk/dt_asset_overlay_api.h))**: Published via `DtHostApi::register_service()`. Keeps v1 layout and `DtAssetOverlayStats` strictly backwards-compatible, with an optional `struct_size`-gated tail (`DT_ASSET_OVERLAY_HAS_FIELD`) adding `register_disk_root_ex` (`merge_toml` flag) and `register_site_edit`.

## 4. Verification
- `tests/test_plugins_freestanding.py` compiles `asset_overlay.dll` freestanding (verifying `kernel32.dll`-only imports, `dt_mod_init`-only export, `< 64 KiB` size, and `-Wall -Wextra -Werror -Wframe-larger-than=3584`) and runs `mods/asset-overlay/tests/test_asset_overlay.cpp` under ASan+UBSan (covering path safety, `order.toml` parsing & escape rejection, multi-mod full-`.toml` key merging, `site_edits.toml` single-occurrence replace/skip/append, `find_unique_pattern` / PE section scanning, and libstdc++ SSO ABI helpers).
- `scripts/verify_plugin_offsets.py` verifies all 6 pinned `hook_call` RVAs for Builds `27184849` and `27140130` with 0 byte/target mismatches and 0 cross-mod collisions.
