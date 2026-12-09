# Dirt Town Native Mod Loader Spec

## Status & Scope

- **Version**: `0.5.1` (Universal Multi-Kind Loader Core)
- **Target game**: Dirt Town Steam App `5275590`, Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`), with backwards compatibility for Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`) and update-safe survival support for newer Steam builds (including Staging `0.2.0+` official mods and maps).
- **Owning sources**: [loader/core.py](../loader/core.py), [loader/verify.py](../loader/verify.py), [loader/steam.py](../loader/steam.py), [loader/main.py](../loader/main.py), [loader/diagnostics.py](../loader/diagnostics.py), [loader/ui.py](../loader/ui.py), [loader/ui_tk.py](../loader/ui_tk.py), [loader/theme.py](../loader/theme.py), [loader/media/media.json](../loader/media/media.json), [loader/stock-files.sha256](../loader/stock-files.sha256), [loader/stock-files-27140130.sha256](../loader/stock-files-27140130.sha256), plus bundled `runtime/version.dll` ([specs/runtime-host.md](runtime-host.md)).

## Contracts

### 1. Offline-Only Operation
The loader makes zero network requests, performs no auto-updates, and never downloads vendor DLLs. Players supply their own local Steam installation and verified vendor libraries (`nvngx_dlss.dll` for DLSS).

### 2. Cross-Platform Steam, Branch & Profile Discovery & Launch
- **Windows**: Reads `HKCU\Software\Valve\Steam` (`SteamPath`), `HKLM\SOFTWARE\WOW6432Node\Valve\Steam` / `HKLM\SOFTWARE\Valve\Steam` (`InstallPath`), default `Program Files` paths, and `steamapps/libraryfolders.vdf` to locate `appmanifest_5275590.acf`.
- **Linux**: Checks `~/.steam/steam`, `~/.local/share/Steam`, `$XDG_DATA_HOME/Steam`, and Flatpak `~/.var/app/com.valvesoftware.Steam/.local/share/Steam`.
- **Branch & build detection (`steam.detect_steam_branch`)**: Reads sibling `../../appmanifest_5275590.acf` (`UserConfig.BetaKey` / `MountedConfig.BetaKey` and `buildid`) to return `(branch_name, steam_build_id)` (defaulting branch to `"public"` when `BetaKey` is empty/absent, or `(None, None)` when the manifest is missing).
- **User profile discovery (`steam.discover_profile_dirs`)**: Locates existing Dirt Town numeric Steam account profile folders cleanly without failing if missing:
  - Windows: `%APPDATA%\Dirt Town\<account_id>`
  - Linux/Proton: `<steamapps>/compatdata/5275590/pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town/<account_id>`
- **Launch**: Uses the standard `steam://rungameid/5275590` URI (`os.startfile` on Windows, `xdg-open` on Linux). Never modifies Steam account configuration files.
- **Linux/Proton automatic DLL override**: On Linux, `deploy_to_steam()` (when `version.dll` is deployed) and GUI **Launch via Steam** automatically write `"version"="native,builtin"` under `[Software\\Wine\\DllOverrides]` inside Dirt Town's own Proton prefix (`steamapps/compatdata/5275590/pfx/user.reg`) atomically so Proton loads `version.dll` without requiring manual Steam Launch Options; `uninstall_from_steam()` removes that entry cleanly. The loader still shows `WINEDLLOVERRIDES="version=n,b" %command%` as a manual fallback if the prefix has not been created yet.

### 3. Universal Mod Archive Classification & Import
`import_mod_zip()` enforces strict path-traversal, symlink-entry, nested-archive (ZIP/7z magic), and streaming zip-bomb limits (`MAX_IMPORT_BYTES = 512 MiB`, `MAX_IMPORT_FILES = 2048`), strips top-level wrapper folders and `mods/<slug>/` wrappers cleanly, validates `SHA256SUMS` when present, and classifies archives into first-class `ModPackage.kind` values (writing a normalized `.dt-pkg.json` metadata sidecar for non-`mod.json` packages so `discover_mods()` loads every kind uniformly):
1. `plugin` / `shader_pack` (`Native` / `Native Shaders`) — Native `mod.json` schema v2 (`plugin.abi_version == 1`, Win64 PE32+ verified via `verify.verify_win64_dll`, `.dxilpatch`/`.dtmat` validated).
2. `proxy_version` (`Chainload DLL`) — Foreign `version.dll` proxy (PE32+ verified, safely inspected for `ModLoaderApi` and `DT-MOD-LOADER-VERSION=` markers without executing it). `import_foreign_dll_from_game()` also converts an unmanaged `<game_dir>/version.dll` or `<game_dir>/winmm.dll` into a managed proxy package in one click.
3. `proxy_winmm` (`Proxy DLL`) — Foreign `winmm.dll` proxy (PE32+ verified) plus tracked companion files (`data/*.toml`, `mod_tools/*`, config files); any two `proxy_winmm` mods conflict symmetrically.
4. `official` (`Official 0.2.0`) — Dirt Town `0.2.0+` official mod (`mod.toml` with `format = 1` and no community/overlay/DLL payload, or standalone `official/<id>/mod.toml`).
5. `map` (`Map`) — Custom site map (`sites/<name>/<name>.toml` or root `<name>.toml` alongside site terrain `.bin`/`.dig`/auxiliary files without `mod.toml`/`override/`).
6. `community` (`Community`) — Third-party `mod.toml` package containing `[[catalog]]`, `events`, `[[byte_patch]]`, or Win64 PE32+ code `.dll` files (recording optional hybrid `official/<subid>/` subdirectories and `sites/`).
7. `overlay` (`Overlay / TOML`) — Non-destructive data/TOML override pack (`override/` folder, `mod.toml` with `[[site_edit]]`, or mirrored `data.pack` `.toml`/`machines/`/`ui/`/`sounds/`/`textures/` trees). Automatically declares `requires = ("asset-overlay",)` so `reconcile_mod_selection()` enables `asset-overlay` automatically.
- **Clean rejection guards**: Rejects encrypted `.dtenc` archives, legacy Dirt Town Demo installers (`install_fps_mod.py`, `Install.command`, Demo patchers), and standalone external `.exe`/`.pyw`/`.py` tools with clear player-facing messages.

### 4. Install Health & Migration Report (`inspect_game()`)
`inspect_game()` extends `GameStatus` with `steam_branch`, `steam_manifest_build`, `profile_dir`, `foreign_host_kind` (`"modloader-api"` vs `"foreign-version-dll"`), `active_non_native`, and structured `GameHealthIssue(severity, code, title, detail, action)` records covering:
- Disk-modified `dirttown.exe` (manifest reports a known stock build whose SHA-256 no longer matches — recommends Steam file verification).
- Unrecognized / newer Steam build (e.g. Staging `0.2.0` — explains update-safe survival mode).
- Modified `data.pack` (non-fatal info notice).
- Unmanaged foreign `version.dll` (suggests 1-click import & chainload or automatic preservation on Apply).
- Coexisting unmanaged `winmm.dll`, `modloader_dt.exe`, and unmanaged `mods/*` folders.

### 5. Non-Destructive Multi-Kind Deployment, Namespace Isolation & Clean Uninstall
- Acquires a non-blocking exclusive lock (`msvcrt.locking` on Windows, `fcntl.flock` on POSIX) under `<data_dir>/loader.lock`.
- Verifies stock depot files in `stock-files.sha256` for Build `27184849` (or `stock-files-27140130.sha256` for Build `27140130`; optional `--skip-depot-verify` checks only `dirttown.exe`) before deploying on known builds. `dirttown.exe`, shaders, and core runtime binaries are hard-verified, while a modified `data.pack` produces a non-fatal compatibility notice.
- **Incremental no-op deployment & racily-clean cache guard (`full_verify=False` default)**:
  - `deploy_to_steam()` records persistent stat fingerprints inside `<game_dir>/.dt-mod-state.json` (schema v3: `stock_fingerprints`, `provider_fingerprints`, `deployed_fingerprints`) so repeated applies skip redundant hashing, `.dxilpatch` reconstruction, and multi-megabyte disk rewrites while preserving existing output mtimes:
    * **Verified providers** (`provider_fingerprints`): skips re-reading and rewriting unchanged vendor libraries (e.g. 56.2 MiB `nvngx_dlss.dll`) when `(src_path, src_size, src_mtime_ns, src_ino, expected_sha256, dst_size, dst_mtime_ns, dst_ino)` matches live `os.stat()` (or when reusing an unchanged verified in-place destination).
    * **Shaders, atlases, assets & DLLs** (`deployed_fingerprints`): skips unchanged `.dxil` reconstructions (keyed on patch path/stat, stock shader stat, and output stat), GPU atlases (`materials.dtmat`), declared `assets`, plugin/proxy/host DLLs, overlays, and synced directories; any missing/modified file, symlink, or changed patch/stock input invalidates only the affected target atomically.
    * **Stock depot verification cache** (`stock_fingerprints` + in-memory `_HASH_CACHE`): reuses `(size, mtime_ns, ino, sha256)` ONLY when a stock file's `st_mtime_ns` is strictly older than `now - 2 s` (classic `git`/`make` racily-clean guard), guaranteeing zero false positives when files are modified within filesystem timestamp granularity.
  - Passing `full_verify=True` (and `--full-verify` on `status`/`health`) bypasses all stat caches to unconditionally re-hash every stock depot file, re-verify providers, re-reconstruct all `.dxil` shaders, and atomically rewrite managed outputs.
- **Update-safe survival mode (`allow_unknown_build_survival=True`)**: On unrecognized/newer Steam builds, when at least one survival-eligible mod (`allow_unknown_build` native plugin, `overlay`, `official`, `map`, `community`, `proxy_version`, `proxy_winmm`, or explicit `chainload_dlls`) is selected, pinned native plugins (`not allow_unknown_build`) are skipped cleanly with warnings while `version.dll` (when needed) and all compatible mods deploy normally. When no survival-eligible mods are selected, deployment still fails closed without mutating `<game_dir>`.
- **Namespace isolation**: Whenever any `proxy_version` mod, preserved foreign `version.dll`, or explicit `[chainload]` DLL is active, native `mod.json` plugins deploy into `<game_dir>/dt_mods/<id>/` (cleaning any legacy loader-managed `<game_dir>/mods/<id>/` copies cleanly) so third-party `mods/` scanners never double-load or warn on native plugins. Without chainloading, native plugins deploy to `<game_dir>/mods/<id>/`.
- **Never modifies `dirttown.exe` on disk** (no EXE patching and no EXE backup mutation required).
- `deploy_to_steam()` enforces symmetric `conflicts` (including implicit mutual exclusion between any two `proxy_winmm` mods) and `requires` dependency checks (with `reconcile_mod_selection()` maintaining transitive closure), validates all Win64 PE32+ DLLs and required provider SHA-256 digests before touching `<game_dir>`, and atomically (`*.dt-tmp` + `os.replace()`) deploys:
  1. `<game_dir>/version.dll` (when needed), `<game_dir>/dt_mods.toml` (`[enabled]`, `[priority]`, `[chainload]`), and `<game_dir>/dt_materials.toml` (when standalone shader packs are active or when suppressing staged disabled hybrid shader packs such as `heavy-shaders` from being auto-discovered by `materials.dll`), while removing any stale `<game_dir>/dt_mods.ingame.toml` superseded by the new desktop deployment.
  2. Native plugins & shader packs into `<game_dir>/dt_mods/<id>/` (with chainload) or `<game_dir>/mods/<id>/` (without chainload), streaming declared `assets` atomically via `atomic_copy_file()` for both plugins and shader packs and pruning removed files inside retained `assets/` directories on re-deploy, plus validated provider DLLs beside `dirttown.exe`.
  3. `proxy_version` mods as `<game_dir>/dt_chainload_<id>.dll` registered in `[chainload]` (avoiding duplicate preservation when matching an existing `<game_dir>/version.dll` hash).
  4. `proxy_winmm` mod as `<game_dir>/winmm.dll` plus tracked companion files (preserving any different pre-existing unmanaged `winmm.dll` as `dt_backup_winmm.dll`).
  5. `overlay` mods into `<game_dir>/dt_overlays/<id>/`, generating `<game_dir>/dt_overlays/order.toml` (ascending priorities `10, 20, 30, ...` per `overlay_order`) and `<game_dir>/dt_overlays/site_edits.toml` (when `[[site_edit]]` entries exist).
  6. `community` mods into `<game_dir>/mods/<id>/` (and syncing any hybrid `official/<subid>/` into `<profile_dir>/mods/<subid>/` on unknown/newer `0.2.0` builds when `profile_dir` is available).
  7. `official` mods into `<profile_dir>/mods/<official_id>/` and `map` mods into `<profile_dir>/sites/<site_name>/`.
  8. Complete managed inventory and incremental fingerprints in `<game_dir>/.dt-mod-state.json` (schema v3).
- `uninstall_from_steam()` removes all tracked loader-managed files across both `<game_dir>` (`version.dll`, `dt_mods.toml`, `dt_mods.ingame.toml`, `dt_materials.toml`, `dt_heavy_shaders.toml`, `dt_vehicle_opt.toml` and their `.tmp` files, `.dt_exe_hash.cache` / `.dt_exe_hash.cache.tmp`, logs, state, providers, `dt_mods/`, managed `mods/`, `dt_overlays/`, `dt_chainload_*.dll`, managed `winmm.dll` & companions) and `<profile_dir>` (managed `mods/` & `sites/`), restoring preserved foreign `version.dll` / `winmm.dll` backups and leaving stock files, saves, and unmanaged third-party mods untouched.

### 6. Overlay Conflict Checks, Config Editor & Named Profiles
- `detect_overlay_conflicts(mods, enabled_ids, overlay_order)` reports overlapping overlay file paths and parses overlapping `.toml` files at `[section].key` granularity, distinguishing `"key-merged"` (disjoint keys, info), `"same-key override"` (colliding keys with explicit winner, warn), and `"file-override"` (binary/asset replacement, warn), plus overlapping `[[site_edit]]` targets.
- `discover_mod_config_files(mod, game_dir, profile_dir)` locates editable `.toml`/`.ini`/`.cfg` files for any mod kind; `read_config_text()` and `write_config_text()` perform bounded (`<= 1 MiB`), UTF-8, atomic text I/O while rejecting symlinks, traversal (`..`), binary NUL bytes, and disallowed extensions.
- `load_profiles()`, `save_profile()`, and `delete_profile()` persist named mod sets (`enabled_ids`, `overlay_order`, `chainload_dlls`) atomically in `<data_dir>/profiles.json`.

### 7. Offline Mod Media (`media` Schema, Banner, Gallery & Comparison Slider)
- Native `mod.json` (schema v2, backwards-compatible) and `.dt-pkg.json` packages support an optional `"media"` object describing 100% offline local imagery stored under `mods/<id>/media/` (plus `loader/media/media.json` for the Native Mod Loader's own empty-state showcase):
  - `"banner"`: `1300:372` aspect banner image (`media/banner.png`).
  - `"cover"`: primary cover image (`media/cover.png`, matched to the author's published Nexus cover).
  - `"gallery"`: ordered list of `{"path": "media/shot-01.png", "caption": "..."}` entries ("More Images").
  - `"comparisons"`: optional list of exact same-camera before/after pairs (`{"title", "before", "after", "before_label", "after_label"}`) powering the Nexus-style interactive split comparison slider.
- **Strict validation & isolation (`core._parse_mod_media`)**: Enforces safe relative paths (`_safe_relpath`), allowed image extensions (`.png`, `.jpg`, `.jpeg`, `.webp`, `.gif`), symlink rejection, package-root containment, 16 MiB per-file cap, and magic-header verification (`PNG`/`JPEG`/`GIF`/`WEBP`). `import_mod_zip()` preserves `media/` in `<data_dir>/mods/<id>/media/` and verifies `SHA256SUMS`; `deploy_to_steam()` never copies `media/` into `<game_dir>/mods/<id>/`.
- **Portable rendering**: Committed media assets ship as compact optimized PNGs so both `PySide6` (`QPixmap`) and zero-dependency Windows Portable `tkinter` (`tk.PhotoImage` via optional Pillow acceleration or built-in stdlib `zlib` PNG->PPM fallback) render banners, covers, thumbnails, lightboxes, and draggable before/after sliders identically without network calls or third-party dependencies.
- **UI behavior (`loader/ui.py` & `loader/ui_tk.py`)**:
  - Details pane displays the full-width aspect-preserving Banner Header, followed by the Mod Header/Summary and the compact Media Showcase (`Images` tab, `Compare` tab with interactive drag/click/arrow-key split divider + corner pills + pair switcher, scrollable horizontal thumbnail strip, `Hide`/`Show` toggle, and full-size modal `Lightbox` supporting `Prev`/`Next`/`Esc` and full-size comparisons).
  - Third-party or imported mods without `"media"` collapse/hide all media widgets cleanly with zero placeholder boxes.

### 8. UI, Portable Windows Bundle, CLI & Privacy-Scrubbed Diagnostics
- CLI requires only Python 3.10+ stdlib (`discover`, `list`, `import`, `status`, `health`, `apply`/`install` with repeatable `--mod`/`--order`/`--chainload` and `--profile-dir`/`--no-survival`, `uninstall`/`restore`, `profile list|save|load|delete`, `order`, `export-diagnostics`, `--smoke-test`).
- Desktop GUI prefers `PySide6` ([loader/ui.py](../loader/ui.py)) and automatically falls back to stdlib `tkinter` ([loader/ui_tk.py](../loader/ui_tk.py), with Windows DPI awareness); both present multi-mod checkboxes for simultaneous activation, automatically uncheck mutually exclusive conflicting mods, and provide an **"Export diagnostics…"** button backed by [loader/diagnostics.py](../loader/diagnostics.py) that saves a 100% offline, privacy-scrubbed support ZIP (`SUMMARY.txt`, `environment.json`, `game_and_mods.json`, `REDACTION_REPORT.txt`, scrubbed `dt_*.toml`, `dt_mods.ingame.toml`, `dt_overlays/*.toml`, and `SettingsDir()` plugin `settings.*.toml` configs, plus scrubbed runtime/crash logs) including mod kinds, `shaders_procedural/*.dxil`, `vehicles_baked.dtbak`, `*.qh4m`, declared `assets` presence, missing DLSS/FSR vendor DLL findings, branch status, and health issues after passing a built-in zero-PII self-audit that strictly redacts `%APPDATA%` paths and numeric Steam account IDs (never bundling saves, Steam account files, screenshots, or vendor DLLs).
- The Qt Status row sits below the game fields and wraps across the details pane.
- **In-game Mod Control** is a separate import and starts unchecked. The graphics
  settings remain with their owning mods. This plugin adds a title-screen **MODS**
  button and F6 menu with a checkbox per installed mod and an Apply action.
  The loader uses saved in-game choices (up to `16384` B, matching host-safe IDs and validating symmetric conflicts) when the desktop app opens. A new desktop
  deployment unlinks and takes precedence over previous in-game changes.
- `scripts/build_windows_portable.py` bundles hash-verified CPython 3.12 + `tkinter` (`vendored/windows-runtime.lock.json`) with unpacked `Lib/` (zero nested archives, zero LGPLv3 libraries), `loader/media/`, `runtime/version.dll`, all `sdk/*.h` headers, and `Start Loader.cmd` (`python\pythonw.exe -I` for GUI / `python\python.exe -I` for CLI args).
- `scripts/build_release.py` auto-discovers every plugin and shader pack under `mods/*/mod.json`, packages each mod's `media/` directory (and `loader/media/` in loader/bundle archives) under `SHA256SUMS`, and optionally packages all-in-one bundle ZIPs (`dirt-town-all-mods-bundle-*-windows-x64.zip` and cross-platform `dirt-town-all-mods-bundle-*.zip`) with every mod pre-staged under `mods/<id>/` (strictly rejecting nested archives, stock game files, and vendor DLLs). `default_enabled_for_mod()` keeps pre-bundled conflicting or vendor-DLL mods (`dlss`, `fsr`) unchecked and selectable by default in both GUIs and default CLI `apply`.

## Qualification Limits
- Linux CI covers unit tests, freestanding `version.dll` + `dlss.dll` Win64 PE compilation/link verification, and hygiene audit.
- Windows CI builds the portable Windows x64 ZIP with `runtime/version.dll`, audits it for zero nested archives/leaks, extracts it into a path containing spaces with host Python stripped from `PATH`, and passes `Start Loader.cmd --smoke-test` (live `tkinter` window creation) + CLI commands.
- Live NVIDIA D3D12 gameplay testing on native Windows is planned. [Roadmap](../ROADMAP.md)
