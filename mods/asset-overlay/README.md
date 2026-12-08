# Dirt Town Asset & TOML Overlay (`mods/asset-overlay/`)

Optional standalone freestanding Win64 plugin (`asset_overlay.dll`, priority `75`) loaded by **Dirt Town Native Mod Loader (`version.dll`, ABI v1)** for Steam Builds `27184849` and `27140130`.

## What It Does
- **Non-destructive `data.pack` overrides:** Place loose files under `<game_dir>/overlay/` (priority `100`) or `<game_dir>/mods/<id>/overlay/` (priority `50`) mirroring internal `data.pack` paths (e.g. `machines/excavator.toml`, `sites/...`, textures, audio). Stock `data.pack` is never modified on disk.
- **Composable key-level `.toml` patching:** Place `*.toml.patch` files (e.g. `overlay/shop.toml.patch`) to override individual keys inside existing `[sections]`, add new keys/sections, or append `[[array_table]]` blocks (such as `[[catalog]]`) without clobbering other mods touching the same file.
- **Public `"dt.asset_overlay"` v1 C service API ([sdk/dt_asset_overlay_api.h](../../sdk/dt_asset_overlay_api.h)):** Other native plugins (Vehicle Framework, Engine Sounds, custom maps, tweaks) can query `"dt.asset_overlay"` via `DtHostApi::query_service()` to register virtual files, disk roots, or TOML key patches cleanly at startup.

## Architecture & Guarantees
- **6 chainable `hook_call` sites** on Dirt Town's central `Pack` facade (`readEntry`, `findEntry` ×2, `isDir` ×2, `listDir`) — zero `hook_jump` collisions with any other plugin.
- **O(1) FNV-1a open-addressed hash table:** un-overridden stock `data.pack` lookups exit on the first probe in nanoseconds.
- **Freestanding Win64 DLL:** `kernel32.dll`-only imports, `dt_mod_init`-only export, zero CRT, zero network calls.
