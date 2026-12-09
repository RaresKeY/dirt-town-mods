# Dirt Town Asset & TOML Overlay (`mods/asset-overlay/`)

Optional standalone freestanding Win64 plugin (`asset_overlay.dll`, v0.2.0, priority `75`) loaded by **Dirt Town Native Mod Loader (`version.dll`, ABI v1)** for Steam Builds `27184849` and `27140130`, with fail-closed unknown-build survival (`allow_unknown_build: true`) for future updates.

## What It Does
- **Ordered overlay roots (`<game_dir>/dt_overlays/order.toml`):** Mounts declared `[[overlay]]` roots (`id`, safe relative `path`, `priority`, `merge_toml = true|false`, optional `enabled`) in ascending priority order without modifying `data.pack` on disk.
- **Auto-discovered mod & user overlays:** Automatically mounts `<game_dir>/dt_mods/<id>/overlay/` (priority `50`), `<game_dir>/mods/<id>/overlay/` (priority `50`, skipped if `<id>` is already present under `dt_mods/`), and `<game_dir>/overlay/` (priority `100`).
- **Composable key-level `.toml` merging:**
  - `*.toml.patch` files anywhere (and standard `*.toml` files inside `merge_toml = true` roots) merge key-by-key on top of stock `data.pack` in ascending `(priority, sequence)` order, preserving comments, untouched stock keys, and edits from other mods touching different keys in the same file, while appending `[[array_table]]` blocks (such as `[[catalog]]`) cleanly.
  - Brand-new `.toml` files introduced inside `merge_toml = true` roots are served automatically as virtual base files when absent from stock `data.pack`.
- **In-memory `[[site_edit]]` patching (`<game_dir>/dt_overlays/site_edits.toml`):** Applies single-occurrence `find`/`replace` and clean `append` text edits in memory after base reads and TOML merges, skipping safely without mutating if a `find` pattern has 0 or >1 matches.
- **Unknown-build AOB survival (`allow_unknown_build: true`):** On unrecognized builds, scans `.text` for the unique `ReadPackOrFile` prologue signature (failing closed on 0 or >1 matches) and redirects matching data-relative lookups to loose disk override files via a 19-byte stolen-prologue trampoline.
- **Public `"dt.asset_overlay"` v1 C service API ([sdk/dt_asset_overlay_api.h](../../sdk/dt_asset_overlay_api.h)):** Other native plugins can query `"dt.asset_overlay"` via `DtHostApi::query_service()` to register virtual files, disk roots (with optional `merge_toml`), TOML key patches, or in-memory `site_edit` rules at startup.

## Architecture & Guarantees
- **6 chainable `hook_call` sites** on Dirt Town's central `Pack` facade (`readEntry`, `findEntry` ×2, `isDir` ×2, `listDir`) on known builds — zero `hook_jump` collisions with any other plugin.
- **O(1) FNV-1a open-addressed hash table (4096 slots, 2048 files, 512 TOML patches, 256 site edits):** un-overridden stock `data.pack` lookups exit on the first probe in nanoseconds.
- **Freestanding Win64 DLL:** `kernel32.dll`-only imports, `dt_mod_init`-only export, zero CRT, zero network calls, `< 64 KiB` on disk, every stack frame `< 3584` B.
