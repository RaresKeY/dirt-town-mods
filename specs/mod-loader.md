# Dirt Town Native Mod Loader Spec

## Status & Scope

- **Version**: `0.7.9`
- Import the original native ZIP. The runtime discovers `mod.json` and loads its `plugin.dll` entry. An official `mod.toml` cannot start that DLL. Import checks the supplied checksums before normalizing case variants of root manifests and receipts. Conflicting paths and converted native manifests fail before replacing a stored revision.
- A new executable can still use pure shader deltas after every selected lane matches a local input digest. Apply verifies reconstructed outputs as well. A hybrid package also needs its native profile. The desktop and CLI distinguish partial selections, excluded dependents, missing native profiles and unverified builds with matching inputs. A matching manifest alone says nothing about provider availability or frame output.
- Disabled in-game options are staged only if their complete dependency chain can also be installed. Providers and DLL trust still apply. See [the update procedure](../design/release-and-clean-room.md).
- Staging 5 [27700264](../loader/stock-files-27700264.sha256) uses game commit `d92831bb5c11`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles (using the `{data, size, cap}` engine vector ABI, heap-pointer indirections for `World+0x910` grade, `World+0xDF58` hold pairs, `World+0xDF60` chains, `World+0xE018` credits, and `World+0x14A38` tool scratch/floor heights, cloned `read_entry` wrapper coverage in Asset Overlay, 12 `chain_validate` sites, flat `Ground+0x138` edit map, and inlined `save_machine_settings` in upscalers) and standard Win64 PE metadata.
- Staging 4 [27634278](../loader/stock-files-27634278.sha256) uses game commit `778e4f870e24`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles (using the `{data, size, cap}` engine vector ABI and heap-pointer indirections for `World+0x950` grade, `World+0xDF98` hold pairs, `World+0xDFA0` chains, and `World+0xE058` credits where applicable) and standard Win64 PE metadata.
- Staging 4 [27601761](../loader/stock-files-27601761.sha256) uses game commit `c0b48cb517ec`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles (using the `{data, size, cap}` engine vector ABI where applicable) and standard Win64 PE metadata.
- Public and Staging 3 [27535554](../loader/stock-files-27535554.sha256) share game commit `8bc760ee0dcf` and 139 stock files. The verified native profiles cover 8 entries (built-in host menu plus Asset Overlay, Flowing Water, Outlines, Visual Overhaul, standalone Materials and Heavy Shaders, and the legacy In-Game Control menu). Other plugins retain their earlier build restrictions on `27535554`.
- Staging 3 [27489676](../loader/stock-files-27489676.sha256) uses game commit `6b14b4017d86`. Full verification checks 139 files. The runtime and all native plugins have build-specific profiles and standard Win64 PE metadata.
- Staging 3 [27427751](../loader/stock-files-27427751.sha256) uses game commit `a6b08be93651`. Full verification checks 139 files. The runtime and all 19 downloadable native plugins have build-specific profiles.
- Staging 3 [27397682](../loader/stock-files-27397682.sha256) uses game commit `2d4db417ddf2`. Full verification checks 139 files. The runtime and all 17 bundled native plugins have build-specific profiles.
- Public [27366926](../loader/stock-files-27366926.sha256) uses game commit `25c710534b58`. The loader verifies 139 stock files. The runtime and all 17 bundled native plugins have build-specific profiles.
- **Target game**: Dirt Town Steam App `5275590`, Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`), with full Staging `0.2.0` Build `27267753` (`dirttown.exe` SHA-256 `bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f`, official `format = 2` mods & maps), backwards compatibility for Legacy Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`), and update-safe survival support for newer unrecognized Steam builds (`verify.format_build_label()` renders clean labels such as `Public 27184849`, `Legacy 27140130`, and `Staging 27267753`).
- Staging [27314317](../loader/stock-files-27314317.sha256) corresponds to game commit `4b79ec0bbdee`. The loader checks all 139 stock file hashes during full verification. Native plugins need an explicit executable pin. Shader packs select a matching input digest for each shader and lane.
- **Staging depot recognition**. The loader verifies Build `27290801` against the Windows depot (`dirttown.exe` SHA-256 `669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1`). Native package compatibility is checked separately against the executable digest. [Stock checksums](../loader/stock-files-27290801.sha256)
- **Owning sources**: [loader/core.py](../loader/core.py), [loader/saves.py](../loader/saves.py), [loader/packs.py](../loader/packs.py), [loader/win_dnd.py](../loader/win_dnd.py), [loader/verify.py](../loader/verify.py), [loader/steam.py](../loader/steam.py), [loader/main.py](../loader/main.py), [loader/diagnostics.py](../loader/diagnostics.py), [loader/ui.py](../loader/ui.py), [loader/ui_pack_qt.py](../loader/ui_pack_qt.py), [loader/ui_tk.py](../loader/ui_tk.py), [loader/ui_pack_tk.py](../loader/ui_pack_tk.py), [loader/theme.py](../loader/theme.py), [loader/media/media.json](../loader/media/media.json), [loader/stock-files.sha256](../loader/stock-files.sha256), [loader/stock-files-27140130.sha256](../loader/stock-files-27140130.sha256), [loader/stock-files-27267753.sha256](../loader/stock-files-27267753.sha256), plus bundled `runtime/version.dll` ([specs/runtime-host.md](runtime-host.md)).

## Contracts

### 1. Offline-Only Operation
The loader makes zero network requests, performs no auto-updates, and never downloads vendor DLLs. Players supply their own local Steam installation and verified vendor libraries (`nvngx_dlss.dll` for DLSS).

### 2. Cross-Platform Steam, Branch & Profile Discovery & Launch
- **Windows**: Reads `HKCU\Software\Valve\Steam` (`SteamPath`), `HKLM\SOFTWARE\WOW6432Node\Valve\Steam` / `HKLM\SOFTWARE\Valve\Steam` (`InstallPath`), default `Program Files` paths, and `steamapps/libraryfolders.vdf` to locate `appmanifest_5275590.acf`.
- **Linux**: Checks `~/.steam/steam`, `~/.local/share/Steam`, `$XDG_DATA_HOME/Steam`, and Flatpak `~/.var/app/com.valvesoftware.Steam/.local/share/Steam`.
- Steam library and app manifest keys are matched case-insensitively for game and profile discovery. A secondary library still selects only the Steam installation that owns it for Proton overrides; differently capitalized keys must not hide the game or its saves.
- **Branch & build detection (`steam.detect_steam_branch`)**: Reads sibling `../../appmanifest_5275590.acf` (`UserConfig.BetaKey` / `MountedConfig.BetaKey` and `buildid`) to return `(branch_name, steam_build_id)` (defaulting branch to `"public"` when `BetaKey` is empty/absent, or `(None, None)` when the manifest is missing).
- **User profile discovery (`steam.discover_profile_dirs`)**: Locates existing Dirt Town numeric Steam account profile folders cleanly without failing if missing:
  - Windows: `%APPDATA%\Dirt Town\<account_id>`
  - Linux/Proton: `<steamapps>/compatdata/5275590/pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town/<account_id>`
- **Launch**: Uses the standard `steam://rungameid/5275590` URI (`os.startfile` on Windows, `xdg-open` on Linux). Never modifies Steam account configuration files.
- **Launch preflight.** Before updating the Proton DLL override or handing off to Steam, both desktop loaders check for an unfinished Apply in the selected game's loader data directory. They also check for an unfinished loader backup restore or save-set switch in the explicitly selected profile, or in the sole profile discovered for that game when the profile field is blank. Complete the indicated recovery before launching.
- **Linux/Proton automatic DLL override**: On Linux, `deploy_to_steam()` (when `version.dll` is deployed) and GUI **Launch via Steam** automatically write `"version"="native,builtin"` under `[Software\\Wine\\DllOverrides]` inside Dirt Town's own Proton prefix (`steamapps/compatdata/5275590/pfx/user.reg`) atomically so Proton loads `version.dll` without requiring manual Steam Launch Options; `uninstall_from_steam()` removes that entry cleanly. The loader still shows `WINEDLLOVERRIDES="version=n,b" %command%` as a manual fallback if the prefix has not been created yet.

### 3. Universal Mod Archive Classification & Import
`import_mod_source()` accepts ZIPs, extracted folders, and standalone Win64 DLLs. Qt and Tk expose **Import Mod / Pack…**, **Import Folder…**, and drag-and-drop. The CLI accepts `import <path>`. Folder imports snapshot regular files, reject links, junctions and case-insensitive path collisions, and use the ZIP importer's classification, checksums and trust checks. New folder and loose DLL imports are staged unchecked.

On Linux, `.7z` and `.rar` single-mod archives can use the same import, author
`check-package`, and Update Preview flows when Bubblewrap and libarchive
3.8.11 or later pass the loader's local capability check. When the reader is
unavailable, extract the archive and import the mod folder. Modpacks and
All-in-One Bundles use ZIP.

The [archive reader](../loader/archive_reader.py) receives a regular archive file
descriptor and writes a temporary ZIP for the existing importer. Bubblewrap
isolates the reader from the library, game files, and network. The reader checks
the format signature and typed UTF-8 paths, rejects links, special files,
encryption and sparse entries, and checks declared sizes against decoded
bytes. The same 512 MiB limit applies to decoded payloads, and the direct
reader counts directories and files toward the 2,048-entry limit.
The ZIP importer still checks package paths, checksums, and DLL trust.
The desktop stages direct archive imports unchecked.

`import_mod_zip()` rejects unsafe relative paths, names reserved on Windows, case-insensitive path collisions, symlinks, nested ZIP/7z/RAR archives and oversized packages (`MAX_IMPORT_BYTES = 512 MiB`, `MAX_IMPORT_FILES = 2048`). It strips wrapper folders, validates `SHA256SUMS` when present, and classifies archives into `ModPackage.kind` values. Non-native packages get a normalized `.dt-pkg.json` sidecar so `discover_mods()` can load every kind:
1. `plugin` / `shader_pack` (`Native` / `Native Shaders`) — Native `mod.json` schema v2 (`plugin.abi_version == 1`, Win64 PE32+ verified via `verify.verify_win64_dll`, `.dxilpatch`/`.dtmat` validated).
2. `proxy_version` (`Chainload DLL`) — Foreign `version.dll` proxy (PE32+ verified, safely inspected without executing for `ModLoaderApi`/`ModLoaderMachineDisplay`/`DT-MOD-LOADER-VERSION=`, `DT_PROTECTED_PACKS`, and `Mod Menu Files` markers, while rejecting any build of Dirt Town Native Mod Loader's own runtime host via `OWN_HOST_SIGNATURE` so it can never be imported or self-chainloaded). `import_foreign_dll_from_game()` also converts an unmanaged foreign `<game_dir>/version.dll` or `<game_dir>/winmm.dll` into a managed proxy package in one click.
3. `proxy_winmm` (`Proxy DLL`) — Foreign `winmm.dll` proxy (PE32+ verified) plus tracked companion files (`data/*.toml`, `mod_tools/*`, config files); any two `proxy_winmm` mods conflict symmetrically.
4. `official` (`Official 0.2.0`) — Dirt Town `0.2.0+` official mod (`mod.toml` with `format = 1` or `format = 2` and no community/overlay/DLL payload, or standalone `official/<id>/mod.toml`), recording `source_format` (`"official_v1"` / `"official_v2"`) and `deploy_meta.format` (defaulting to `1` when loading legacy `.dt-pkg.json` metadata that omits `format`).
   The loader records the manifest's whole-number version as text for display and preserves version strings from older packages.
5. `map` (`Map`) — Custom site map (`sites/<name>/<name>.toml` or root `<name>.toml` alongside site terrain `.bin`/`.dig`/auxiliary files without `mod.toml`/`override/`).
6. `community` (`Community`) — Third-party `mod.toml` package containing `[[catalog]]`, `events`, `[[byte_patch]]`, or Win64 PE32+ code `.dll` files (recording optional hybrid `official/<subid>/` subdirectories, per-subdir `official_subdir_formats`, and `sites/`).
7. `overlay` (`Overlay / TOML`) — Non-destructive data/TOML override pack (`override/` folder, `mod.toml` with `[[site_edit]]`, or mirrored `data.pack` `.toml`/`machines/`/`ui/`/`sounds/`/`textures/` trees). Automatically declares `requires = ("asset-overlay",)` so `reconcile_mod_selection()` enables `asset-overlay` automatically.
- After normal classification runs, an unrecognized ZIP with one Win64 DLL and optional documentation or checksums is eligible for **Load this DLL anyway** in both desktop apps. The prompt shows the DLL and its hash and requires a choice on every attempted import. Acceptance stages the DLL as a managed `proxy_version` package with `source_format = "chainload_dll_override"`, ready for **Apply to Steam**. Deployment rejects collisions with unmanaged files and selections exceeding the 16 active chainload slots. Bundled modpacks round-trip these packages using their declared chainload kind and the usual pack integrity checks.
- A loose DLL uses the same explicit chainload confirmation on every import. The CLI requires `--load-dll-anyway`. The loader checks the Win64 DLL header, refuses its own runtime host, and only stages the DLL. Apply is a separate action.
- **Clean rejection guards**: Rejects encrypted `.dtenc` archives, legacy Dirt Town Demo installers (`install_fps_mod.py`, `Install.command`, Demo patchers), and standalone external `.exe`/`.pyw`/`.py` tools with clear player-facing messages.

#### Authored chainload companions

Place one third-party `version.dll` and `dt-chainload.json` in the package root.
The descriptor gives the adapter a stable mod ID and maps each package-relative
file to its exact game-relative destination.

```json
{
  "schema": 1,
  "id": "example-loader",
  "companions": {
    "payload/helper.dll": "helper.dll",
    "payload/settings.ini": "mod_tools/example-loader.ini",
    "payload/icon.png": "mod_tools/example-loader/icon.png"
  }
}
```

Use regular files and canonical paths with forward slashes. The loader validates
Win64 DLLs and lists their hashes in its trust check. It retains the authored
descriptor in bundled modpacks and reads it again on Apply. A destination
overlapping stock files, loader control paths, or another managed deployment
is rejected before writes. Apply can reuse an identical unmanaged file while
leaving its ownership with the player.

The official DTML `2.4.0` archive also works without an authored descriptor.
The loader recognizes the root DLL and the seven files under
`mods/mod_loader/` by their exact SHA-256 hashes. It chainloads the root
DLL through the library alias and installs the companion tree at its upstream
paths. Only this reviewed payload can place the companion
`mods/mod_loader/loader/version.dll`. A DLL trust confirmation still applies.
Local imports of just `version.dll` leave the companions unmanaged. Import
the full upstream archive to manage them through Apply and Uninstall.
If an existing companion has different bytes, Apply reports the conflict
before writing.

### 4. Install Health & Migration Report (`inspect_game()`)
`inspect_game()` extends `GameStatus` with `steam_branch`, `steam_manifest_build`, `profile_dir`, `foreign_host_kind` (`"modloader-api"`, `"componentopierce-sideloader"`, `"jewaldt-mod-menu"`, or `"foreign-version-dll"`), `active_non_native`, standalone `dt_chainload_*.dll` auto-discovery awareness, and structured `GameHealthIssue(severity, code, title, detail, action)` records covering:
- Disk-modified `dirttown.exe` (manifest reports a known stock build whose SHA-256 no longer matches — recommends Steam file verification).
- Apply only compares a game against the stock file list for its recognized
  executable hash. If the hash is unknown and no update-safe selection
  applies, the loader reports the build Steam supplied, when available.
  A Steam build number alone cannot enable pinned native plugins. A known
  build number with an unexpected executable prompts Steam verification.
- Unrecognized Steam builds display update-safe survival guidance. Staging `27267753` and later builds are expected to read `format = 2` official packs.
- Non-blocking Official `0.2.0` format guidance (`official_format_guidance`): inspects `<profile>/mods/*/mod.toml` against `expected_official_format_for_build()` and surfaces clear informational notes when `format = 1/2` packs sit in a Public `0.1.0` install (`27184849`/`27140130`), when `format = 1` packs sit in a Staging `27267753+` install, or when `format = 2` packs target an earlier Staging build.
- Modified `data.pack` (non-fatal info notice).
- Unmanaged foreign `version.dll` (suggests 1-click import & chainload or automatic preservation on Apply; older or alternate builds of Dirt Town Native Mod Loader's own runtime host are recognized by signature as `host_installed=True, host_up_to_date=False` and replaced cleanly rather than treated as foreign).
- Duplicate self-host in `[chainload]` / `dt_chainload_version.dll` (`self_chainload_host` warning; automatically removed and synced out of GUI chainload preferences on Apply or Uninstall).
- Coexisting unmanaged `winmm.dll`, `dxgi.dll`, `vrprobe.dll` (SDL3 VR shim), `modloader_dt.exe`, `DirtTownLauncher.exe` (overwrite warning unless `keep_installed_sideloader` is set), modified `data.pack` alongside a stock-pack-requiring sideloader, unmanaged `mods/*` folders, and refused saves Dirt Town moved to `<profile>/backup/` (`refused_saves` warning with 1-click **Restore Save…** action).

Health reads the next-launch chainload settings from `dt_mods.toml`, then
applies any `dt_mods.ingame.toml` choices that match the base file's SHA-256.
It applies explicit disables before discovering `dt_chainload_*.dll` files.
The deployment receipt still identifies library and preserved DLLs and
retains the desktop's manual choices.

For the reviewed DTML `2.4.0` SHA-256, Health distinguishes configured copies,
parked files, a missing or changed recorded primary, and duplicate active
sources. It checks the optional updater copy and identifies startup coverage
using the actual game executable hash. Apply blocks duplicate reviewed copies
before deploying and reports unverified startup coverage and missing or
changed updater copies. These checks describe files and configuration.
Runtime initialization and mod discovery are checked in the game logs.

### 5. Non-Destructive Multi-Kind Deployment, Namespace Isolation & Clean Uninstall
- Acquires a non-blocking exclusive lock (`msvcrt.locking` on Windows, `fcntl.flock` on POSIX) under `<data_dir>/loader.lock`.
- Selects the stock depot manifest by the SHA-256 of `dirttown.exe` before deploying on a known build. Deployment strictly verifies `dirttown.exe`, `shaders/*.dxil`, `steam_api64.dll`, and the presence of `data.pack` (failing with Steam file-verification guidance when any runtime file is missing or altered). A modified regular `data.pack` produces a compatibility notice. Missing or altered non-runtime documentation files listed in the manifest (`THIRD-PARTY-LICENSES.md`) log a non-fatal warning instead of blocking deployment or save-set verification (symlinks remain rejected, and manifest entries stay protected against mod overwrites). The optional `--skip-depot-verify` checks only `dirttown.exe`. Each enabled native package must separately support the executable digest. The cross-platform loader, all-in-one bundle, and Windows portable loader include every registered depot manifest.
- **Incremental no-op deployment & racily-clean cache guard (`full_verify=False` default)**:
  - `deploy_to_steam()` records persistent stat fingerprints inside `<game_dir>/.dt-mod-state.json` (schema v3: `stock_fingerprints`, `provider_fingerprints`, `deployed_fingerprints`) so repeated applies skip redundant hashing, `.dxilpatch` reconstruction, and multi-megabyte disk rewrites while preserving existing output mtimes:
    * **Verified providers** (`provider_fingerprints`): skips re-reading and rewriting unchanged vendor libraries (e.g. 56.2 MiB `nvngx_dlss.dll`) when `(src_path, src_size, src_mtime_ns, src_ino, expected_sha256, dst_size, dst_mtime_ns, dst_ino)` matches live `os.stat()` (or when reusing an unchanged verified in-place destination).
    * **Shaders, atlases, assets & DLLs** (`deployed_fingerprints`): skips unchanged `.dxil` reconstructions (keyed on patch path/stat, stock shader stat, and output stat), GPU atlases (`materials.dtmat`), declared `assets`, plugin/proxy/host DLLs, overlays, and synced directories; any missing/modified file, symlink, or changed patch/stock input invalidates only the affected target atomically.
    * **Stock depot verification cache** (`stock_fingerprints` + in-memory `_HASH_CACHE`): reuses `(size, mtime_ns, ino, sha256)` ONLY when a stock file's `st_mtime_ns` is strictly older than `now - 2 s` (classic `git`/`make` racily-clean guard), guaranteeing zero false positives when files are modified within filesystem timestamp granularity.
  - Passing `full_verify=True` (and `--full-verify` on `status`/`health`) bypasses all stat caches to unconditionally re-hash every stock depot file, re-verify providers, re-reconstruct all `.dxil` shaders, and atomically rewrite managed outputs.
- **Update-safe survival mode (`allow_unknown_build_survival=True`)**: On an unrecognized executable, the loader skips pinned native mods whose manifests exclude its SHA-256 and skips their dependents transitively. Forward-compatible and non-native selections can deploy with their requirements intact. With no eligible mods or explicit chainloads, both desktop interfaces offer a runtime trial with Cancel as the default. CLI users can pass `apply --try-unknown-host`. The trial installs the runtime without relaxing plugin pins, retained revision checks or trust prompts. It requires a fresh opt-in on each Apply, rejects mismatches against known Steam builds and cannot switch saves. Declining leaves the deployment untouched.
- Compatibility previews use the Steam build number for expected official pack format only. Native support requires an audited executable hash.
- **Namespace isolation & opt-in multi-loader IAT `mods/` virtualization**: Whenever any `proxy_version` mod, preserved foreign `version.dll`, explicit `[chainload]` DLL, or external `mods/`-scanning launcher (`modloader_dt.exe`, `DirtTownLauncher.exe`) is active, native `mod.json` plugins deploy into `<game_dir>/dt_mods/<id>/` (cleaning any legacy loader-managed `<game_dir>/mods/<id>/` copies cleanly) so third-party `mods/` scanners never double-load or warn on native plugins. Unselected `dt_chainload_*.dll` files in `<game_dir>` receive explicit `"<dll>" = false` entries in `dt_mods.toml` `[chainload]` so desktop choices override Runtime Only auto-discovery. When 2+ third-party `mods/`-scanning chainload loaders coexist, `inspect_game()` surfaces an informational `multi_loader_mods_collision` health note and players can optionally assign per-DLL isolated relative folders (`dt_loader_mods/<slug>`, validated fail-closed against traversal, symlinks, device names, and reserved `mods`/`dt_mods`/`dt_overlays` roots) via `[chainload_mods_dir]` in `dt_mods.toml`, `--chainload-mods-dir DLL[=REL_DIR]` on CLI `apply`/`profile save`, or the Advanced `Isolated mods/` field in both GUIs. Targeting a detected `modloader-api` (`DllMain`-sync) loader emits a clear `iat_isolation_dllmain_sync` warning recommending keeping `DllMain`-sync loaders on default `mods/` and isolating EP-hooking loaders (such as `componentopierce-sideloader`) instead. Without opt-in `[chainload_mods_dir]` entries, chainloaded DLLs remain untouched black boxes. Without chainloading or external `mods/` scanners, native plugins deploy to `<game_dir>/mods/<id>/`. Profile cleanup preserves third-party `%APPDATA%/Dirt Town/<id>/mods/<folder>` directories carrying a `.modloader` ownership marker, and uninstall removes managed isolated `dt_loader_mods/...` directories only when empty so user-placed third-party mods are never deleted.
- **Never modifies `dirttown.exe` on disk** (no EXE patching and no EXE backup mutation required).
- `deploy_to_steam()` enforces symmetric `conflicts` (including implicit mutual exclusion between any two `proxy_winmm` mods) and `requires` dependency checks (with `reconcile_mod_selection()` maintaining transitive closure). Before installation writes it validates required DLLs, providers and mod destination directories. Ownership is scoped to the exact root and directory from the prior receipt. The preflight rejects unmanaged destinations, linked or reparse-point destination roots, and multiple selected packages targeting the same directory. Hybrid official payloads are selected during preflight and reused during Apply. Individual files deploy atomically using `*.dt-tmp` and `os.replace()`:
  1. `<game_dir>/version.dll` (when needed), `<game_dir>/dt_mods.toml` (`[enabled]`, `[priority]`, `[chainload]`, optional `[chainload_mods_dir]`), and `<game_dir>/dt_materials.toml` (when standalone shader packs are active or when suppressing staged disabled hybrid shader packs such as `heavy-shaders` from being auto-discovered by `materials.dll`), while removing any stale `<game_dir>/dt_mods.ingame.toml` superseded by the new desktop deployment.
  2. Native plugins & shader packs into `<game_dir>/dt_mods/<id>/` (with chainload) or `<game_dir>/mods/<id>/` (without chainload), streaming declared `assets` atomically via `atomic_copy_file()` for both plugins and shader packs and pruning removed files inside retained `assets/` directories on re-deploy, plus validated provider DLLs beside `dirttown.exe`.
  3. `proxy_version` mods as `<game_dir>/dt_chainload_<id>.dll` registered in `[chainload]`. Apply rejects occupied aliases unless the previous receipt owns the exact path and its digest matches. Older receipts can identify an alias by its saved file fingerprint. Reapply and Uninstall preserve and report aliases with modified contents or uncertain ownership.
     If a selected proxy matches an existing foreign `version.dll`, Apply saves the original as `dt_backup_version.dll` for restoration outside automatic chainload discovery. A different foreign `version.dll` is backed up as `dt_chainload_version.dll` for coexistence. An occupied backup path stops automatic preservation before Apply writes. A recorded backup with changed or unverifiable contents stays inactive.
     Explicit chainload adapters also declare exact companion destinations. Apply rejects overlapping game paths and reuses identical unmanaged files in place. It records the installing adapter ID and source SHA-256 for each managed companion. Reapply and Uninstall use those records to remove unchanged companions and preserve player edits.
  4. `proxy_winmm` mod as `<game_dir>/winmm.dll` plus tracked companion files. Apply preserves a pre-existing unmanaged `winmm.dll` as `dt_backup_winmm.dll` and stops if the backup path is occupied. It reuses identical unmanaged companions in place. A modified managed proxy or conflicting companion stops Apply before deployment writes. Reapply and Uninstall remove stale files only when the receipt owns the exact path and the SHA-256 matches. Older receipts can identify unchanged files by their saved fingerprints. Cleanup keeps modified or unverified files and their parent directories. Automatic restoration of a foreign DLL requires a recorded backup SHA-256 and a vacant original path. The loader reports retained backups, including WinMM backups from older receipts that only recorded their filename.
  5. `overlay` mods into `<game_dir>/dt_overlays/<id>/`, generating `<game_dir>/dt_overlays/order.toml` (ascending priorities `10, 20, 30, ...` per `overlay_order`) and `<game_dir>/dt_overlays/site_edits.toml` (when `[[site_edit]]` entries exist).
  6. `community` mods into `<game_dir>/mods/<id>/`. When the game expects official format 1 or 2, Apply copies only matching hybrid `official/<subid>/` payloads to `<profile_dir>/mods/<subid>/`, warns about skipped formats, and removes stale copies owned by the loader. The community package stays installed when none of its official payloads match. For an unverified executable, a Steam build hint selects a matching variant when present. If none matches, the loader retains the fallback because the executable is unverified.
  7. `official` mods into `<profile_dir>/mods/<official_id>/` (with non-blocking build/format guidance warnings when mismatched against Public `0.1.0` or Staging `format = 1` vs `format = 2`) and `map` mods into `<profile_dir>/sites/<site_name>/`.
  8. Complete managed inventory and incremental fingerprints in `<game_dir>/.dt-mod-state.json` (schema v3).
- **Failed Apply recovery.** Apply writes before-images and absence records for the game and profile paths it is about to mutate. The journal is stored in the selected loader data directory. A failed Apply restores those paths, including removed mod files and the previous receipt. An interrupted process leaves the journal available to `recover-apply --game <folder>`. Use the same loader data directory and repeat `--profile-dir <folder>` for every profile whose mod or site paths were affected. Apply and Uninstall require recovery first when a journal is present.
- Apply commits the deployment receipt before attempting the optional Proton override and finishing a save-set switch. An interrupted save switch retains its existing retry procedure for the committed loadout. Automatic save backups and edited-site backups remain available. A restored copy can have a new file ID, so the existing stat caches recheck affected files and map cleanup may conservatively preserve an affected file as a player edit.
- `uninstall_from_steam()` removes all tracked loader-managed files across both `<game_dir>` (`version.dll`, `dt_mods.toml`, `dt_mods.ingame.toml`, `dt_materials.toml`, `dt_heavy_shaders.toml`, `dt_visual_overhaul.toml`, `dt_flowing_water.toml`, `dt_vehicle_opt.toml` and their `.tmp` files, `.dt_exe_hash.cache` / `.dt_exe_hash.cache.tmp`, logs, state, providers, `dt_mods/`, managed `mods/`, `dt_overlays/`, `dt_chainload_*.dll`, managed `winmm.dll` & companions) and `<profile_dir>` (managed `mods/` & `sites/`), restoring preserved foreign `version.dll` / `winmm.dll` backups and leaving stock files, saves, and unmanaged third-party mods untouched.
  When a verified DLL backup cannot be restored, Uninstall keeps the original
  SHA-256 and its backup slot in the game folder's `.dt-foreign-proxy-restore.json`
  after removing the deployment receipt. Close the game and use
  `restore-foreign --game PATH` after resolving the conflicts reported by Uninstall.
  The command verifies the recorded bytes, requires a vacant destination for
  each move, and needs no profile. It restores each eligible DLL independently
  and exits with status 1 while any remain pending. Apply keeps pending backup
  aliases inactive and stops before deploying a proxy into a slot with a pending
  restore. Backups from older deployments without a recorded hash require manual
  restoration.

### 6. Overlay Conflict Checks, Config Editor & Named Profiles
- `detect_overlay_conflicts(mods, enabled_ids, overlay_order)` reports file replacement order and individual winners for contested settings in bare, single-line TOML patches. It also reports disjoint patches, mixed whole-file replacements and merges, and TOML syntax whose key precedence is unverified. A site-edit overlap reports the sequence because its result depends on the current site text and preceding edits. Use `order --json` for all setting-key results and `order --profile <name> --json` to inspect the overlays enabled in that profile.
- `discover_mod_config_files(mod, game_dir, profile_dir)` locates editable `.toml`/`.ini`/`.cfg` files for any mod kind; `read_config_text()` and `write_config_text()` perform bounded (`<= 1 MiB`), UTF-8, atomic text I/O while rejecting symlinks, traversal (`..`), binary NUL bytes, and disallowed extensions.
- `load_profiles()`, `save_profile()`, and `delete_profile()` persist named mod sets (`enabled_ids`, `overlay_order`, `chainload_dlls`, optional `chainload_mods_dirs`) atomically in `<data_dir>/profiles.json`.

When Core Optimizations includes the tow solver, the loader treats an older
profile that selects both packages as a Core selection and reports the change.
A profile that selects only the older package can still use an installed copy.
If it is missing, the loader reports the skipped entry and keeps the saved
profile intact. The All-in-One Bundle enables Core Optimizations by default
when the only conflict is standalone Tow-Chain Optimization. Share codes still
verify the exact packages and direct a missing standalone Tow entry to older
releases.

### 7. Offline Mod Media (`media` Schema, Banner, Gallery & Comparison Slider)
- Native `mod.json` (schema v2, backwards-compatible) and `.dt-pkg.json` packages support an optional `"media"` object describing 100% offline local imagery stored under `mods/<id>/media/` (plus `loader/media/media.json` for the Native Mod Loader's own empty-state showcase):
  - `"banner"`: `1300:372` aspect banner image (`media/banner.png`).
  - `"cover"`: primary cover image (`media/cover.png`, matched to the author's published Nexus cover).
  - `"gallery"`: ordered list of `{"path": "media/shot-01.png", "caption": "..."}` entries ("More Images").
  - `"comparisons"`: optional list of exact same-camera before/after pairs (`{"title", "before", "after", "before_label", "after_label"}`) powering the Nexus-style interactive split comparison slider.
- **Strict validation & isolation (`core._parse_mod_media`)**: Enforces safe relative paths (`_safe_relpath`), allowed image extensions (`.png`, `.jpg`, `.jpeg`, `.webp`, `.gif`), symlink rejection, package-root containment, 16 MiB per-file cap, and magic-header verification (`PNG`/`JPEG`/`GIF`/`WEBP`). `import_mod_zip()` preserves `media/` in `<data_dir>/mods/<id>/media/` and verifies `SHA256SUMS`; `deploy_to_steam()` never copies `media/` into `<game_dir>/mods/<id>/`.
- **Portable rendering**: Committed media assets ship as compact optimized PNGs so both `PySide6` (`QPixmap`) and zero-dependency Windows Portable `tkinter` (`tk.PhotoImage` via optional Pillow acceleration or built-in stdlib `zlib` PNG->PPM fallback) render banners, covers, thumbnails, lightboxes, and draggable before/after sliders identically without network calls or third-party dependencies.
- **UI behavior (`loader/ui.py` & `loader/ui_tk.py`)**:
  - The right pane uses a clean 2-zone vertical split (`QSplitter` / `tk.PanedWindow`) keeping the **Mod Inspector** above an always-visible **Steam Installation & Deployment Log** zone (with `Chainload`, Linux `Proton option`, and optional `Profile folder` tucked behind a collapsible `▸ Advanced` toggle unless needed).
  - Inside the top Mod Inspector, a responsive 2-column hero places the flush-left aspect-preserving Banner Header, mod title, quiet inline metadata (`kind · version · state`), borderless multiplayer strip, and summary on the left, paired via a hairline divider with an integrated borderless 16:9 Media Showcase (`Images` / `Compare` tabs, compact pair selector dropdown in Qt, interactive drag/click/arrow-key split divider + corner pills, scrollable thumbnail strip in gallery mode, `Hide`/`Show` toggle, and modal `Lightbox`) on the right. The hero expands to 100% width when no media is present and stacks cleanly at narrow window widths (`780×580`).
  - Third-party or imported mods without `"media"` collapse/hide all media widgets cleanly with zero placeholder boxes.

### 8. Multiplayer Compatibility Categories, Filtering & Co-op Loadout Summary
- Native `mod.json` (schema v2, backwards-compatible) and `.dt-pkg.json` packages support an optional `"multiplayer"` object `{"scope": "<scope>", "note": "..."}` (or scope string shorthand) validated by `core._parse_multiplayer_compat()` across three canonical multiplayer tags:
  1. `client_only` (`Client Only`, green `#8fc29d`) — Works locally on your PC alone without requiring other players to install it (graphics/upscalers, shaders, engine audio, LOD optimization, core bit-exact CPU/GPU optimizations, in-game mod menu, `asset-overlay` by itself).
  2. `all_players` (`All Players`, blue `#8eb9e8`) — Host and every joining player should install the mod (`vehicle-framework`, custom vehicle packs, `qh400-helicopter` with Vehicle Framework, `ridge10-glider` 16p synced hang glider, `multiplayer-optimizations` for 5–16p co-op, Core Optimizations with its tow solver enabled, Official `0.2.0+` content-hashed mods, custom site maps, gameplay/TOML overlays, and undeclared third-party packs/DLLs).
  3. `solo_only` (`Solo Only`, muted gray `#9ba4ae`) — Runs locally without remote multiplayer replication; works solo, but does not sync across players in co-op even if everyone installs it.
- **Backwards-compatible legacy scope normalization**: Previously imported manifests carrying legacy v0.6.x scopes (`host_only`, `host_or_all`, `may_desync`, `unsynced`, `depends`, `unknown`) normalize transparently into `client_only`, `all_players`, or `solo_only` (`unsynced` -> `solo_only`) while keeping their declared detail notes intact.
- **Conservative fallback inference (`core.infer_multiplayer_compat` & `KNOWN_MOD_MULTIPLAYER`)**: Packages omitting `"multiplayer"` first match known first-party native plugin IDs (so older cached `data_dir/mods/*/mod.json` imports show accurate tags immediately), then infer `client_only` for pure `shader_pack` and presentation-only asset overlays (UI/textures/audio/shaders with no `.toml`/`site_edits`), and `all_players` conservatively for `official`, `map`, TOML/`[[site_edit]]` overlays, `community` mods, undeclared third-party native plugins, and proxy DLLs.
- **UI, CLI & Diagnostics (`loader/ui.py`, `loader/ui_tk.py`, `loader/main.py`, `loader/diagnostics.py`)**:
  - Both GUIs render calm single-line sidebar mod rows (`checkbox + mod name + one right-aligned status tag`: green `Client Only`, blue `All Players`, muted gray `Solo Only`, or yellow `#dfba7c` `Conflict` when mutually exclusive, omitting repetitive `Native` boxes while showing a subtle kind prefix for non-native imports), a non-destructive sidebar MP filter dropdown (`All mods`, `Client Only`, `All Players`, `Solo Only`; filtering never unchecks hidden mods), a quiet borderless **Co-op Loadout Summary** indicator above `Import Mod / Pack…` summarizing the checked selection with a per-mod hover breakdown, and a borderless **Multiplayer Compatibility** line (colored pill + concise note) inside the Mod Inspector.
  - CLI `list` / `import` display each mod's multiplayer scope, and `game_and_mods.json` records `multiplayer_scope` and `multiplayer_label`.

### 9. Save Safety, Automatic Backups, `DIGSAVEG` Stamp Inspection & Refused-Save Recovery ([loader/saves.py](../loader/saves.py))
- **Never deletes player saves**: `deploy_to_steam()` and `uninstall_from_steam()` never delete files in `<profile>/saves/` or Vehicle Framework `dt_vf_*.vfsave` sidecars, and strictly ignore `steam_autocloud.vdf`.
- **Readable restore points:** Both desktop backup lists show the backup purpose and local date/time instead of leading with an internal ID. Restoration still selects the exact stored backup ID; missing or malformed dates fall back to that ID. The dialog explains that a full snapshot restore includes player settings and key bindings, with current files backed up first.
- **Automatic snapshots (`<profile>/dt_save_backups/`)**:
  - Before a profile's first modded `deploy_to_steam()`, captures a permanent pinned `auto-vanilla-baseline` snapshot of `saves/*.save`, `player/*.toml` (`owned.toml`, `paint.toml`, `logbook.toml`, `briefed.toml`, `bindings.toml`), profile-local custom mod control settings (`settings.vehicle_framework.toml`, `settings.qh400.toml`), and `dt_vf_*.vfsave` / `dt_qh400_*.qhsave` primary + `.bak` sidecars alongside each save's read-only parsed `DIGSAVEG` `(site_path, site_stamp)` baseline.
  - Before deploying site/catalog-altering mods (`overlay` with `[[site_edit]]`/`sites/`, `official`, `community`, `proxy_version`, `proxy_winmm`, or `[chainload]`) and before `uninstall_from_steam()`, captures a content-deduplicated rolling automatic snapshot (`MAX_AUTO_BACKUPS = 12`; never prunes pinned `auto-vanilla-baseline`, `manual`, or `modded-before-vanilla-swap` snapshots).
  - Status, deduplication, and rotation use published backup directories.
    Interrupted staging directories stay on disk for manual inspection.
  - Backups are ordered newest-first by parsed UTC `created_at` timestamp (handling
    second-resolution and sub-second ISO-8601 UTC strings), then monotonic
    `created_seq` (tracked in each snapshot's `meta.json` and persisted via
    `next_backup_seq` in `manifest.json`), then a natural suffix-aware backup ID key
    so legacy same-second snapshots without `created_seq` still order numerically
    (`-14` ahead of `-9` and the unsuffixed first snapshot), with full `backup_id`
    as a deterministic tie-breaker. Same-second suffix allocation advances past
    both the highest existing matching directory suffix and the bounded
    `last_backup_suffixes` high-water mark in `manifest.json`, so pruned lower
    suffixes are never reused.
  - Apply, Uninstall, and `inspect_game()` retain the receipt-owned profile when multiple Steam profiles exist (while rejecting linked or reparse-point profile directories before resolving them). Reapply keeps player-modified and added map files in place while updating untouched package files. Uninstall validates preconditions and preserves edited managed map files before mutating live saves during **Swap to Vanilla Saves** or recording pending foreign DLL recovery; a failed preservation copy aborts removal and leaves the receipt available for retry.
  - Apply, Uninstall and interrupted Apply recovery check each supplied profile directory before path resolution. A missing or linked selection or a stale deployment profile stops the operation before writes. A vanilla swap with no explicit or recorded profile requires exactly one discovered Steam account. Refused-save notices never read files through a linked backup directory.
  - Restore protects the chosen snapshot during creation and pruning of the pre-restore backup. It checks available file counts for the selected categories before copying into the live profile.
  - Before removing a managed custom map from `<profile>/sites/<map>/`,
    Apply and Uninstall stage player edits under `<profile>/dt_save_backups/`.
    The loader checks each staged file against its source digest and publishes
    the backup directory atomically before removing the live map.
- **Per-mod Save Safety classification (`classify_mod_save_impact`)**: Surfaces clear save impact in Mod Inspector (`format_mod_summary`) across `Vanilla-Save Safe` (native plugins/shaders, presentation overlays, and Vehicle Framework `.vfsave` sidecar isolation), `Custom Map Save` (`map`), and `Modifies Site / Game Data` (`overlay` site edits, `official`, `community`, proxy DLLs).
- **Smart `Uninstall (Vanilla)` transfer (`inspect_uninstall_plan`)**: Parses active `DIGSAVEG` save headers read-only before uninstall:
  - When all active saves match vanilla stamps (the normal case for native/visual/audio/optimization/Vehicle Framework mods), `Uninstall (Vanilla)` runs in one click with zero modal nag while creating a pre-uninstall backup and preserving saves & `.vfsave` sidecars as-is.
  - When site-altering mods changed an active save's `DIGSAVEG` stamp relative to the recorded `auto-vanilla-baseline`, the GUI offers a 1-click choice to **Swap to Vanilla Saves** (stashing current modded saves into a pinned `modded-before-vanilla-swap` snapshot so they remain available if the player re-applies mods, then restoring the vanilla baseline) or **Keep Current Saves** (backed up first); CLI supports `--restore-vanilla-saves` and `--no-save-backup`.
  - **Swap to Vanilla Saves** restores the baseline's saves and player progression while preserving the current `player/bindings.toml` and profile-local custom mod control settings (`settings.vehicle_framework.toml`, `settings.qh400.toml`). The pinned snapshot includes those current bindings and mod control settings. A full loader snapshot restore from **Saves & Backups…** or `saves restore` also restores the selected snapshot's stock bindings and custom mod control settings atomically through the manual restore journal when present.
- **Refused-save detection & Steam-Cloud-safe restore**: Scans the newest `<profile>/log/run.*.log` for `save: refused` lines (including quoted paths and mixed-case `.save` extensions) matched against `<profile>/backup/<stem>-YYYYMMDD-HHMMSS.save`, surfaces a `refused_saves` Health Banner row with a **Restore Save…** button, and provides a **Saves & Backups…** dialog (`SavesBackupsDialog` / `TkSavesBackupsDialog`) plus CLI `saves status|backup|restore`. All restores refuse fail-closed while `dirttown.exe` is running (`is_dirt_town_running()`), snapshot active saves first, reject case-colliding live targets, write atomically without touching `steam_autocloud.vdf`, preserve original `.save` extension casing, clear the refusal notice once the matching bytes are restored, and bump restored `mtime` to `now` (nanosecond precision) so Steam Cloud accepts the restored file as newest.
  Dirt Town backup entries with an unreadable `DIGSAVEG` header remain visible
  with restoration disabled. Restore checks the header under the save-operation
  lock before taking a snapshot, then checks the staged copy before replacing
  the active save. Header checks leave gameplay and loadout compatibility open.
  **Saves & Backups…** uses the explicitly selected profile or the sole profile
  discovered for the selected game. The loader asks for a profile selection if
  the specified directory is unavailable or discovery finds multiple profiles.
  CLI `saves backup` and `saves restore` also require an explicit `--profile-dir`
  or one discovered profile. `saves status` can still inspect the first
  discovered profile without changing it.
- **Diagnostics privacy invariant**: `game_and_mods.json` records strictly numeric/boolean `save_summary` counts only — save files, backup trees, profile paths, and Steam IDs are never bundled.

### 10. Third-Party DLL Trust Confirmation & Shared Preferences

The loader hashes the complete DLL and checks its offline first-party catalog on ZIP import, modpack preview and Apply. A verified project DLL produces no executable trust warning. Each additional DLL is checked separately. A package's ID, author name and bundled checksums establish no first-party identity. The catalog ships with the source, lightweight loader and both portable layouts. Project release builds extend it with hashes of DLLs compiled from the checkout. [First-party DLL hashes](../loader/first-party-dlls.sha256)

- `<data_dir>/trust-prefs.json` (shared between PySide6 `ui.py` and Tkinter `ui_tk.py` via `core.load_trust_prefs()`, `save_trust_prefs()`, `record_acknowledged_dlls()`, and `reset_trust_prefs()`) persists `suppress_unknown_dll_warning: bool` (default `False`) and `acknowledged_dll_hashes: list[str]` (lowercase 64-hex SHA-256 digests so repeat deployments of an already-confirmed DLL do not re-prompt).
- `core.collect_untrusted_dll_entries()` performs read-only archive inspection and game-folder/loadout scanning across third-party `Chainload DLL`, `Proxy DLL`, `Community` code `.dll`, `.dtpack.zip` bundled DLLs, explicit Advanced `[chainload]` DLLs, and auto-preserved unmanaged `version.dll` / `winmm.dll` files (skipping our own runtime host and managed files).
- Both GUIs show a modal **Trust Confirmation Dialog** (`TrustWarningDialog` in `ui.py`, `TkTrustWarningDialog` in `ui_tk.py`) before finalizing third-party executable imports (`Import Mod / Pack…` / drag-and-drop), Install Health banner 1-click foreign DLL imports (`Import & Chainload` / `Import winmm.dll`), Advanced `Add DLL`, or `Apply to Steam` with unacknowledged third-party DLLs. The dialog lists exact filenames, classifications, sources, and short SHA-256 prefixes, warns that native DLLs run with full computer access and should only be added/run from trusted sources, defaults safely to **Cancel** (aborting cleanly without leaving files in `mods/` or changing preferences), provides **Allow & Continue** and **"Don't show this warning again"**, and exposes **Reset trust warnings** under **Advanced**.
- The Tk dialog used by Windows Portable opens at the measured height of its wrapped warning and DLL details. Its footer keeps **Cancel** and the confirmation button visible at high display scaling and after resizing. Scroll the content pane to inspect details when space is limited.
- The Qt confirmation dialog fits the available screen, scrolls its explanation independently of the action buttons, and allows button height to follow the font. Long action names use an ellipsis with the complete name in a tooltip; both decisions remain reachable on a constrained high-DPI screen.
- CLI commands (`loader/main.py`) remain strictly non-interactive: they print clear third-party DLL trust warning lines on `import`, `pack import`, `apply`, and `profile load --game` without ever blocking on `stdin`.

Qt and Tk share provider DLL selections in `provider-paths.json` under the
loader data directory. Both can reuse local paths from older desktop
preferences. Applying with an unambiguous legacy path saves it to the shared
file. Conflicting or unavailable legacy choices ask for a fresh selection,
and a saved clear takes precedence over the old files. Apply verifies the
selected DLL by its expected SHA-256. The CLI accepts its existing explicit
provider arguments.

Fixtures on Linux and Windows Python under Proton covered migration,
conflicts, saved clears, and a missing legacy DLL with a verified deployed
copy. Both desktop frontends passed offscreen. The package contract includes
the shared preferences module in the portable loader.

- [ ] Ship default trust for the STRATA MG190 Motor Grader and its companion
  Vehicle Framework build. Pin the full SHA-256 hashes of `motor_grader.dll`
  and `vehicle_framework.dll` from the verified release archives in the offline
  first-party catalog shipped with each loader distribution. With no saved
  trust acknowledgments, verify that ZIP import, modpack preview, and Apply
  recognize those builds and still warn for an unrecognized hash. Reviewed
  Standard and Realistic builds exist. Retained release receipts still lack
  exact identities for the released grader and companion archives. Vehicle
  Framework binaries can share a version label while having different bytes.

### 11. UI, Portable Windows Bundle, CLI & Privacy-Scrubbed Diagnostics
- CLI requires only Python 3.10+ stdlib (`discover`, `list`, `import`, `status`, `health`, `apply`/`install` with repeatable `--mod`/`--order`/`--chainload`/`--chainload-mods-dir` and `--profile-dir`/`--no-survival`/`--no-save-backup`, `uninstall`/`restore` with `--no-save-backup`/`--restore-vanilla-saves`, `saves status|backup|restore`, `profile list|save|load|delete`, `order`, `export-diagnostics`, `--smoke-test`).
- Desktop GUI prefers `PySide6` ([loader/ui.py](../loader/ui.py)) and automatically falls back to stdlib `tkinter` ([loader/ui_tk.py](../loader/ui_tk.py), with Windows DPI awareness); both present multi-mod checkboxes for simultaneous activation, automatically uncheck mutually exclusive conflicting mods, and provide an **"Export diagnostics…"** button backed by [loader/diagnostics.py](../loader/diagnostics.py) that saves a 100% offline, privacy-scrubbed support ZIP (`SUMMARY.txt`, `environment.json`, `game_and_mods.json`, `REDACTION_REPORT.txt`, scrubbed `dt_*.toml`, `dt_mods.ingame.toml`, `dt_overlays/*.toml`, and `SettingsDir()` plugin `settings.*.toml` configs, plus scrubbed runtime/crash logs) including mod kinds, `shaders_procedural/*.dxil`, `vehicles_baked.dtbak`, `*.qh4m`, declared `assets` presence, missing DLSS/FSR vendor DLL findings, branch status, and health issues after passing a built-in zero-PII self-audit that strictly redacts `%APPDATA%` paths and numeric Steam account IDs (never bundling saves, Steam account files, screenshots, or vendor DLLs).
- The Qt Status row sits below the game fields and wraps across the details pane.
- **In-game Mod Control** is a separate import and starts unchecked. The graphics
  settings remain with their owning mods. This plugin adds a title-screen **MODS**
  button and F6 menu with a checkbox per installed mod and an Apply action.
  The loader uses saved in-game choices (up to `16384` B, matching host-safe IDs and validating symmetric conflicts) when the desktop app opens. A new desktop
  deployment regenerates the selection, preserves the current built-in menu preferences and accepts UI overrides from the overlay matching the base file digest.
- `scripts/build_windows_portable.py` bundles hash-verified CPython 3.12 + `tkinter` (`vendored/windows-runtime.lock.json`) with unpacked `Lib/` (zero nested archives, zero LGPLv3 libraries), `loader/media/`, `runtime/version.dll`, all `sdk/*.h` headers, and `Start Loader.cmd` (`python\pythonw.exe -I` for GUI / `python\python.exe -I` for CLI args).
- `scripts/build_release.py` auto-discovers every plugin and shader pack under `mods/*/mod.json` except explicit distribution holds in `scripts/release_policy.py`, packages each mod's `media/` directory (and `loader/media/` in loader/bundle archives) under `SHA256SUMS`, builds mandatory all-in-one bundle ZIPs (`dirt-town-all-mods-bundle-*-windows-x64.zip` and cross-platform `dirt-town-all-mods-bundle-*.zip`) by default on full release/pre-release builds with mods pre-staged under `mods/<id>/` (strictly rejecting nested archives, stock game files, and vendor DLLs), and verifies fail-closed via `verify_release_bundle_at_top()` that the bundle archives occupy the top of the GitHub Release downloads list. When `visual-overhaul` is present among the candidate mod ZIPs, `stage_mod_zips_for_bundle()` automatically excludes `BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL` (`materials`, `heavy-shaders`) from the All-in-One Bundles while keeping `flowing-water` in the bundles and continuing to publish standalone `materials` and `heavy-shaders` as individual lighter release ZIPs. `default_enabled_for_mod(mod, kit_dir, enabled_so_far=None, available_mods=None)` scopes bundle conflict checks to mods actually present in `available_mods` (falling back to `bool(mod.conflicts)` when `available_mods is None`), so `visual-overhaul` starts checked/enabled by default in the v0.6.0 All-in-One Bundle when `materials` and `heavy-shaders` are absent, while mutually conflicting present pairs (`dlss`, `fsr`), vendor-DLL mods, and `ingame-control` remain unchecked and selectable by default in both GUIs (`loader/ui.py`, `loader/ui_tk.py`) and default CLI `apply` (`loader/main.py`).

### 10. Shareable Modlists, Presets, Drag-and-Drop Modpacks & Windows Portable DnD
- **Unified offline schema (`dirt-town-modpack` v1 in [loader/packs.py](../loader/packs.py))**: 100% offline, stdlib-only engine backing three interchangeable sharing formats:
  1. **Modpack ZIP (`*.dtpack.zip`)**: self-contained drag-and-drop archive containing root `dt-pack.json`, unpacked `mods/<id>/...` payloads (strictly zero nested archives — every entry checked against ZIP/7z/gzip magics), optional privacy-scrubbed `configs/<target>/...` files, and root `SHA256SUMS`.
  2. **Modlist Preset (`*.dtpreset.json`)**: lightweight JSON manifest carrying `enabled_ids`, `overlay_order`, `chainload_dlls`, per-mod versions, deterministic runtime-content SHA-256 hashes (`compute_mod_content_sha256`, excluding `media/`, `__pycache__/`, `.dt-pkg.json`, and `SHA256SUMS` so omitted-media packs exact-match local installs), multiplayer scopes, optional display-only `source_hint` text (never auto-downloaded), and optional bounded scrubbed inline configs (`<= 64 KiB` per file, `<= 256 KiB` total).
  3. **Share Code (`DTPACK1:<urlsafe_base64_zlib_json>`)**: compact clipboard string for chat/Discord sharing, strictly bounded (`MAX_SHARE_CODE_CHARS = 65536`, incremental bounded `zlib` decompression capped at `MAX_PRESET_JSON_BYTES = 512 KiB`).
- **Co-op scope filtering & vendor/hygiene protection**:
  - `canonical_mp_scope()` normalizes both 3-scope and legacy 8-scope metadata into `client_only`, `all_players`, or `solo_only`.
  - Exporting with `coop_only=True` includes `all_players` mods plus transitive `requires` dependencies (such as `asset-overlay` when required by an `all_players` overlay), skips non-dependency `client_only` mods so personal graphics/audio picks (`dlss`, `fsr`, `visual-overhaul`, `engine-sounds`) are not forced onto friends, warns on skipped `solo_only` mods, defaults to `omit_media=True` for compact co-op ZIPs, and scrubs opt-in configs through `PrivacyScrubber`.
  - Strictly forbids exporting or importing vendor DLLs (`nvngx_dlss.dll`, `amd_fidelityfx_upscaler_dx12.dll`, etc.), stock game binaries (`dirttown.exe`, `data.pack`), `OWN_HOST_SIGNATURE` `version.dll`, symlinks, traversal paths, case-colliding paths, undeclared smuggled files, or oversized payloads (`MAX_PACK_IMPORT_BYTES = 2 GiB`, `MAX_PACK_IMPORT_FILES = 16384`, `MAX_PACK_MODS = 128`).
- **Read-only trust preview & safe non-destructive import**:
  - `inspect_pack()` never mutates `data_dir` or `game_dir`; it verifies archive integrity/`SHA256SUMS`, scans bundled subtrees directly for Win64 `.dll` executables (`dll_mod_ids`) independent of manifest claims, and classifies every mod against local installs as `exact_match`, `version_mismatch` (distinguishing `different_version`, `same_version_diff_hash`, and `kit_shadow`), `new_bundled`, or `missing`.
  - `apply_pack_import()` validates every bundled mod through `import_mod_zip()` (enforcing PE32+ verification, `OWN_HOST_SIGNATURE` rejection, anti-spoofing ID/kind verification, and `.dt-pkg.json` metadata creation), skips exact matches, protects existing different-version mods unless `overwrite_existing=True`, optionally preserves local `client_only` picks when `include_client_only=False` (`preserve_local_client_only`), writes opt-in configs safely via `write_config_text()`, and saves a deduplicated named profile via `save_profile()` without clobbering existing profiles.
- **Desktop GUI, Windows Portable DnD & CLI**:
  - Both PySide6 ([loader/ui.py](../loader/ui.py), [loader/ui_pack_qt.py](../loader/ui_pack_qt.py)) and stdlib `tkinter` ([loader/ui_tk.py](../loader/ui_tk.py), [loader/ui_pack_tk.py](../loader/ui_pack_tk.py)) add a **`Share…`** menu on the profile bar (`Export Modpack / Preset…`, `Copy Share Code`, `Import Pack / Preset File…`, `Paste Share Code…`), accept `.zip` and `.json` on drag-and-drop and `Import`, and show an explicit Trust & Diff Preview dialog with amber warnings for DLLs whose hashes are unknown to the loader.
  - [loader/win_dnd.py](../loader/win_dnd.py) provides a zero-dependency `ctypes` Win32 `WM_DROPFILES` drag-and-drop bridge for `tkinter` on Windows (clean no-op on Linux/macOS), while `Start Loader.cmd` (both lightweight and portable) uses parenthesis-safe `goto` dispatch to open dropped `.zip`/`.json` files via `loader/main.py --open %*`.
  - CLI (`loader/main.py`) adds `pack export`, `pack inspect` (with `--json`), `pack import` (with `--coop-only`, `--overwrite-mods`, `--import-configs`, `--mod`, `--apply`), `pack code` (with `--raw`), `--open`, and automatic pack detection in `import`.

## Planned legacy mod compatibility on Staging

Use the first-party ports as references for what the loader can reuse. The
loader and host know Legacy `27140130`, Public `27184849` and `27366926`, and Staging
`27267753`, `27290801`, `27314317`, `27397682` and `27427751` by executable SHA-256. First-party native mods still
select their own build profiles, and shader deltas bind to exact stock shader
hashes. On a recognized build, Apply currently rejects a selected native mod
whose manifest excludes that executable. On an unrecognized build, survival
mode can skip a pinned mod if another selected component qualifies. Chainloading
lets loaders coexist. Each foreign loader still needs its own build support.
[Deployment contract](#5-non-destructive-multi-kind-deployment-namespace-isolation--clean-uninstall) · [Port verifier](../scripts/verify_plugin_offsets.py) · [Chainloading design](../design/chainload-and-staged-abi.md)

| Work | What the loader can do |
| --- | --- |
| **Clean candidate — translate an address the host receives** | For an exact third-party mod revision, map a known Legacy or Public address to its verified Staging equivalent when the mod passes it to the host. A simple `hook_call` is a good first case because the host receives both the call site and its expected target. [Host SDK](../sdk/dt_mod_api.h) |
| **Clean — reuse existing data and deltas** | Resolve compatible variants at Apply time. For a data-only overlay, verify the destination exists, the asset or TOML contract still matches, and the overlay order resolves any collisions. For a shader pack, select a delta with the exact local stock shader hash and verify its reconstructed output. Assess any bundled native DLL separately. |
| **Clean with author opt-in — use a shared host contract** | Let plugins use versioned `DtHostApi` services with `DT_HOST_HAS_FIELD` guards or declare the exact build profiles they support. Extract shared mappings where multiple ports use the same verified contract. Existing unique-match scanners can help a participating plugin locate a verified entry point. A match alone establishes neither its calling contract nor game behavior. [Host SDK](../sdk/dt_mod_api.h) |
| **Likely dirty — port and test per mod** | A DLL that computes `exe_base + offset` itself or patches memory directly gives the host no address to translate. Self-imposed executable hash checks, embedded struct layouts, mid-function trampolines, and opaque proxies also need individual review. Declarative `[[byte_patch]]` records expose their addresses, but each replacement still needs review of what the new instructions do. The Staging tow/winch solver rewrite needed its own backend. Changed shader interfaces and official format 1 to 2 item-schema changes need content work. |

Use **Compatibility** in the Steam Installation header in either desktop UI,
`health --game GAME --mod ID`, or `apply --game GAME --preview --mod ID` to
review the selected mods. The report checks native manifest executable hashes
and the declared official format on recognized builds. It identifies excluded
mods, unverified packages, and dependencies blocked by exclusions or missing
selections. Apply separately validates files, providers, and conflicts.

On executables 27267753, 27290801 and 27314317, **Plugin update required** flags
specific QH-400 and Vehicle Framework DLLs from 0.6.2 through 0.6.9,
 the affected Vehicle Framework 0.2.2 build, and RIDGE 10 DLLs from
0.6.2 through 0.6.5. Their manifests can list
the build even though boarding or sampling terrain can crash the game.
The check uses DLL bytes so changing the manifest version cannot bypass
it. Update the affected package or deselect it and its hard dependents.
The [runtime](runtime-host.md#avatar-crash-checks) checks manual installs too.

On every build, the loader and native host skip the exact Resolution Picker
DLL from Nexus file 630 while the file is under review. Both distribution
bundles and standalone release downloads omit the plugin. The shared
`scripts/release_policy.py` hold excludes it from release discovery and
rejects direct release packaging before compiling. Release receipt auditing
rejects a held archive and requires every other audited mod. Catalog generation
omits held DLLs and sites while the source/profile verifier still audits all
20 plugins. Direct source builds remain available for local developer testing.

Health and compatibility preview also flag earlier Visual Overhaul,
Heavy Shaders and Materials DLLs that could read graphics settings before
Steam selected the player profile. Update the graphics pack, then restart
through Steam. Check which profile is active before changing saves.

On all three expanded-avatar builds, Health checks the standard first-party
DLL locations under `mods/` and `dt_mods/` even for manual installs.
It reports matching crash-prone files and recommends updates for older
multiplayer, glider and engine audio builds. Installed files can be
disabled. Recommendations leave the selected loadout intact. For sessions
above four players, check the host and every joining computer separately.

When the desktop Apply would omit mods, confirm the reduced selection or
cancel. CLI Apply uses this behavior when passed `--compatible-only`. Apply
stops if no mod qualifies and no explicit chainload is selected. Omitted
packages stay out of the in-game menu. Checked mods and saved profiles keep
their original selection for use on another build.

Read-only previews of the released Core Optimizations and DLSS packages
matched both Staging executables. Offscreen Qt and Tk tests cover preview,
cancel, and subset confirmation. The CLI regression checks cover a legacy
native manifest, two levels of blocked dependents, and an incompatible
official format. Survival checks cover retaining independent mods and
refusing a loadout with no surviving mod or chainload.

Use `native-hooks --game GAME --from-build 27140130` to compare
named host calls from the Legacy build with the selected executable.
The read-only comparison joins the same role in both verified build
profiles and checks both target signatures and the bundled host digest.
It reads the executable and DLL bytes again instead of trusting cached
file timestamps. Every source call role must have a verified destination;
a partial match stops the comparison and names the missing roles.
It never applies a patch or authorizes a third-party DLL. Missing,
ambiguous or changed evidence stops translation.

- [ ] Pilot a per-mod address adapter with one legacy third-party plugin whose
  patching goes through `DtHostApi::hook_call` during initialization. Use the
  first-party profiles and verifier to find the equivalent call site and target
  on both known Staging builds. Check the stock instruction and target, the
  function signature and behavior, and any game data the callback reads.
  Match the exact DLL and the source and target executable SHA-256s. Let only
  that adapter satisfy the build gate for that package. Keep the actual build
  identity visible to the plugin and scope translation to its reviewed hook
  requests. Reject unmapped requests or contract mismatches and roll back any
  hooks from the failed initialization using the existing host transaction.
  [Host SDK](../sdk/dt_mod_api.h) · [Runtime host](runtime-host.md)
- [ ] Pilot one data-only adapter and one exact-hash shader variant. Match each
  reviewed adapter to the input package's content SHA-256, the target executable
  SHA-256, and affected stock input hashes. Apply only after opt-in and recheck
  the inputs before writing. Keep derived files in the loader's managed output
  and preserve the imported ZIP, stock game files and existing DLL trust checks.
  Unknown or changed inputs leave the mod inactive with a reason. Require
  evidence from the DLL or its author before extending native build eligibility.
  Verify a derived mod's effective content in co-op.
- [ ] Verify the preview and pilot on both known Staging builds and verify that
  switching back to Public or Legacy selects the original variant. Cover a
  mismatched hash, an unmapped or conflicting hook, transaction rollback, an
  unsupported DLL with dependents, an overlay conflict, repeated Apply and clean
  removal. Compare the legacy mod's behavior on its original build and on
  Staging alongside a first-party mod using the same host. Check boot, save/reload
  and a two-player session for any adapter that changes gameplay or co-op content
  before marking it compatible.

## More universal loader support

- [x] Add direct Linux import and preview for `.7z` and `.rar` single-mod
  archives. Compressed 7-Zip and synthetic stored RAR4 and RAR5 fixtures
  exercised the reader and ZIP importer, including a UTF-8 RAR5 pathname.
  Packaged compressed RAR4 and RAR5 regression fixtures matched independently
  verified payload hashes through Import and read-only Update Preview.
- [ ] Add a provenance-pinned reader with typed entries and bounded decoding
  for Windows Portable. Direct import needs a reviewed, pinned Win64 decoder
  and its dependencies, plus native Windows verification of its sandbox and
  resource limits. Windows players can import extracted folders.
- [x] Report installed Workshop, loader-recorded and unrecorded mod files.
  [Installed mod inventory](#installed-mod-inventory)
- [x] Deploy declared companion DLLs, configs, and assets alongside a third-party
  loader and remove its owned files on Uninstall.
  [Authored chainload companions](#authored-chainload-companions)
  Live startup with a real third-party loader and its declared files remains open.
- [x] Let native packages require a minimum version of an existing hard
  dependency. [Versioned dependencies](#versioned-dependencies)
- [x] Add a declarative way to require a registered service version.
  [Native service requirements](#native-service-requirements)
- [x] Retain exact package revisions and select them per profile and verified
  game build. [Exact package revisions](mod-library.md#exact-package-revisions-in-profiles)
- [x] Extend conflict reporting to verified native hook overlaps. [Native hook overlap report](#native-hook-overlap-report)
- [x] Roll back a failed Apply with game and profile before-images.
- [x] Preview the last applied loadout after a game update and stage it with
  recently added mods disabled. [Review after a game update](#review-after-a-game-update)
- [x] Add an author package checker for missing files, dependencies, and build
  compatibility gaps. [Package check](#package-check)

### Portable loader and Steam

The Windows portable ZIPs include both launchers. Windows uses bundled
Python with `Start Loader.cmd`. Linux and Steam Deck use system Python
3.10+ with Tk or PySide6. Run `bash 'Start Loader.sh'` even when extraction
lost executable permissions. The smaller cross-platform ZIP remains available.

Apply checks the game library's own Proton registry first. A fallback
must belong to a Steam installation that lists this game directory.
An ambiguous registry is left alone. A failed override write and a missing
prefix have separate recovery messages. Launch via Steam reports dispatch
and watches for a failing desktop handler without freezing the window.
The most recent handler failure is available to diagnostics in that session.

- [ ] Check fresh extraction and upgrades on native Windows and Linux.
- [ ] **Reproduce Linux Apply and Launch via Steam failures.** Test
  native and Flatpak Steam with default and secondary libraries. Verify the
  selected game folder, Proton prefix, profile, deployed files and DLL
  override. Confirm the GitHub release tag and archive used. Even with the
  correct Linux package, the launch failure could originate outside the
  loader. Compare Launch via Steam, `xdg-open steam://rungameid/5275590`
  from the same desktop session and Steam's Play button. If both URI
  launches fail while Play works, check the desktop's Steam URI handler
  and Flatpak integration. Track Apply separately from launch.
  Confirm the host and selected mods load in game after restarting.
  Surface which step failed and a recovery action in the UI and diagnostics.

### Desktop accessibility

The **UI scale** control saves a preference in the loader data directory
as `ui-scale.txt`. Reopen the loader to apply the setting. The default
100% keeps the platform scale. The other choices add 25% steps through
200%. Qt provides scrolling when space runs out. Tk caps extra zoom to
fit smaller screens. Invalid settings fall back to the default.

Offscreen Linux tests covered both frontends at 3840×2160 and on a
constrained display. Verify native Windows DPI, keyboard focus, scrolling
and resizing on real monitors with mixed scaling. Keep Apply and
diagnostic export reachable at every setting.

### Chainload import and removal

The December 11 report describes a detected root `version.dll`, a disabled
import button with a checkmark, and a DLL that remained in the desktop list.
The checkmark is based on matching a library entry's file hash. The desktop
supports managed import and automatic preservation. The in-game Chainload
tab shows the host's DLL load result after launch.
[Desktop setup](../README.md#option-a--desktop-mod-loader-recommended)
· [Removal and troubleshooting](../README.md#verifying--troubleshooting-chainloading)
[Nexus discussion](https://www.nexusmods.com/dirttown/mods/156?tab=posts)

- [x] **Keep manual selections separate from deployed chainload aliases.**
  Qt and Tk save **Manual chainload** with the user's Advanced entries.
  Deployed aliases and the effective isolation settings appear in the
  deployment log. Both offscreen fixtures applied a managed proxy, then
  removed it by unchecking or archiving, restarted the loader, and applied
  again with the manual entries intact. Older saved text stays available for
  editing. Apply checks receipt-owned aliases and explains how to resolve
  one that belongs to a proxy the player has deselected.
- [x] **Expose the source and loading controls for chainloads.**
  Installation details identify the root `version.dll` owner and the
  configured library, manual, and preserved DLLs. Use **Manual chainload**
  for manually entered files and **Remove from Library** for an imported
  proxy. Clear **Load preserved version.dll** in Advanced and Apply to
  disable the preserved DLL. Apply records the choice for that game folder.
  Uninstall restores the verified original DLL. A matching library DLL
  takes precedence over the retained copy, including a duplicate alias
  that an older loader saved in Advanced.

  The preserved copy stays available when disabled. Apply writes its
  explicit veto before other inactive aliases, and the new deployment
  supersedes earlier in-game choices. Linux, Windows Python under Proton,
  and both offscreen desktop loaders exercised disabling, reapplying,
  duplicate handling, and restoring the original bytes. The failure
  fixture verified rollback of the previously applied configuration,
  receipt, and in-game override. Live startup with third-party loaders
  is tracked under [DTML and community mod compatibility](#dtml-and-community-mod-compatibility).

### DTML and community mod compatibility

DTML here means veilednet/keemm4's Dirt Town Mod Loader. Its upstream
`2.4.0` release first lists support for executable `5c25db8fe242`
(Steam build `27290801`), including F10 and the code and Luau APIs. Its
documented standalone install owns the root `version.dll` and discovers
packages in the game-local `mods/`. Our desktop supports moving the proxy
behind our host. The reported DTML version and startup log are unknown.
[DTML on Nexus](https://www.nexusmods.com/dirttown/mods/87)
· [DTML 2.4.0 release](https://github.com/veilednet/DirtTownModLoader/releases/tag/v2.4.0)
· [Upstream install and compatibility](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/COMPATIBILITY.md)

Community packages with a numeric `loader` minimum show it in the package
summary. Apply and the installed game check flag disabled manifests, missing
providers, unverified loaders and requirements above the pinned DTML 2.4.0
version. They check `needs` against ordinary files under `override/` if
present or the package root otherwise. An independent game-format payload
can replace a catalog. Other community features retain their own checks. The
checks read manifests and file metadata. They cannot confirm startup or
establish which features a third-party loader implements.

Compatibility previews resolve the selected proxy by its actual DLL digest.
Community game lists accept `any` or a 7–12 digit hexadecimal prefix of the
known executable's embedded commit. Unknown builds remain unverified.
Apply and Health use the same game check. A package with a loader declaration
and a Luau script can use community discovery without a native DLL.
Apply reads the current hybrid manifests again before selecting a format.
A disabled root skips the profile copy, including on a previously active
install. A missing manifest stops the transaction and an unsupported format
is skipped. An official payload only establishes that content route.

#### Choosing a loader and a discovery folder

On import, a top-level game format can include native Luau scripts.
A community script outside an official pack without a game format is
classified as community content even without a minimum loader version.
A separate `[compatibility]` contract with launcher version bounds or
capabilities requires its own launcher. Import refuses to treat that
package as a generic overlay. A DLL redirected to its own folder does
not count as a verified provider for the shared `mods/` directory.
Apply and Health report missing shared providers and distinguish scripts,
events and byte patches from a catalog supplied by the game.

For a hybrid package, use `apply --game GAME --profile-dir PROFILE
--mod ID --official-only ID` to copy matching game content without the
parent package in the shared folder. Repeat the last two options per
package. Add `--preview` to check the format first. This is a per-Apply
option. A subsequent ordinary Apply with the same mod selected installs
its community files again. The selected official content can include
game Luau. Use only trusted content. The loader requires a known game
executable and one selected profile and rejects an empty selection of
matching payloads. Health checks the recorded profile and installed
format again. Recovery omits these packages to avoid restoring community
code on a different game build.

A version proxy can declare ordering in `dt-chainload.json` schema 2.
For example, a companion proxy that depends on a library proxy named
`base-loader` can use the following descriptor.

```json
{"schema":2,"id":"companion-loader","companions":{},"load_after":["base-loader"],"priority":65}
```

Both additional fields are required. A dependency is the ID of another
selected library proxy. Priority is an integer from 0 to 100. Among
proxies whose dependencies have been placed, higher priorities come
first and ties retain selection order. An explicit priority overrides
the descriptor. Schema 1 keeps the original defaults. Missing providers,
self-dependencies and cycles stop Apply before deployment. Preserved
and manually selected DLLs retain their existing positions. These
declarations neither select another DLL nor establish its compatibility.

- [ ] **Reproduce and fix missing vehicles and the missing F10 menu on
  Linux.** Identify the reported D11 dozer archive and version before
  assigning a loader. Collect the game build, Steam branch, loader versions
  and desktop **Export diagnostics…** ZIP. Check a second affected vehicle
  and compare with Windows on the same build.
- [ ] **Test vehicle discovery across vanilla and modded installs.** Start
  with a clean game and a game-format machine, then compare DTML alone,
  DTML chainloaded by our host, and a mixed loadout with Vehicle Framework.
  Check the active profile, companion files and loader logs. In a loaded
  site, open F10 where supported and spawn each vehicle through its intended
  menu. Verify stock and game-format machines remain available after Apply,
  restart, disabling the other loader and returning to vanilla. Fix missing
  or duplicate entries and explain unmet requirements or a different spawn
  menu in the loader.

- [ ] **Verify DTML standalone and chainloaded on the exact executable.**
  With DTML `2.4.0` on `27290801`, the private startup comparison passed
  DTML initialization in both lanes. File-level checks exercised managed
  import and automatic preservation, including the original
  `mods/mod_loader/` companions, a fresh loader process and Uninstall.
  Check that DTML's own update and restore behavior
  leaves our host as the root DLL in chainloaded setups. Start with DTML's
  default `mods/`, since isolation is applied after DLL load. Capture
  `dt_mod_loader.log`, `mods/modloader.log`, the deployed roots and
  versions, and the game mod log. Add our native plugins one at a time
  if a coexistence failure appears.
  [Host verification](runtime-host.md#third-party-startup-verification)
- [ ] **Check the TX240 and F10 catalogs in a copied Staging site.** On
  `27290801` (`5c25db8fe242`), DTML `2.4.0` builds its F10 machine list
  from the game's station catalog, which includes the game's own machine
  mods. The TX240 native pack registers its blueprint with
  `dt.vehicle_framework`. That registration supplies the Vehicle Framework
  Forward Station card, whose deploy action uses the framework's safe spawn
  pad search. The framework's registered blueprints are outside the F10
  catalog. Standalone and chainloaded checks reached F10 initialization
  before loading a site. Load a copied site with DTML, Vehicle Framework and
  TX240 to verify the F10 list and the Forward Station card separately.
  [DTML F10 catalog](https://github.com/veilednet/DirtTownModLoader/blob/0cd00ad4c743b1c1ecc7c41c7f66dbe2a8ee676e/src/kit_spawner.cpp#L358-L387)
  · [TX240 pack registration](../mods/tx240-trencher/src/plugin_main.cpp)
  · [Forward Station follow-up](tx240-trencher.md#forward-station-crash-on-build-27290801)
- [ ] **Diagnose absent MJ-Series and VT-55 machines.** Test exact
  package revisions from the report where available. Use MJ DT10 and
  MJ DA45 as named DTML fixtures. Check the ZIP layout, DTML's mod
  discovery, the executable allowlist, any `official/` payload and its
  format, Forward Station registration, and F10 spawn. The VT-55 page
  names the older `0.1.0` public executable as its target. Establish its
  working baseline there and check for a supported format 2 revision
  before attempting a Staging port. Add a reviewed provider or content
  adapter where the package contract allows it.
  [MJ DT10](https://www.nexusmods.com/dirttown/mods/90)
  · [MJ DA45](https://www.nexusmods.com/dirttown/mods/145)
  · [VT-55 Dozer](https://www.nexusmods.com/dirttown/mods/178)
- [ ] **Verify the direct game-format controls.** Check the active profile's
  `%APPDATA%/Dirt Town/<profile>/mods/` paths, manifest format, game log,
  and Forward Station spawn with a format 2 machine. Check the reported
  Portable bridge v1 and Liebherr R9400 separately. Record exact files
  and verify the same controls with the chainload enabled, including F10
  with the DTML spawner. The bridge's
  listing describes an independent game-format install. The Liebherr
  download's format still needs checking.
  [Portable bridge v1](https://www.nexusmods.com/dirttown/mods/180)
  · [Liebherr R9400](https://www.nexusmods.com/dirttown/mods/166)
  · [Game-format install guidance](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/OFFICIAL_MODS.md)
- [ ] **Check Better Blasting as a DTML code mod.** On the same build,
  compare its startup and grouped in-game blasts with DTML alone and
  chainloaded. Record the mod version, build gate, and any rejected API
  calls or hooks before adding other plugins. Use the results to identify
  a package, provider, or coexistence fix.
  [Better Blasting](https://www.nexusmods.com/dirttown/mods/153)
- [ ] **Add provider-aware import and diagnostics.** Extend reviewed
  chainload descriptors and community package metadata with a loader
  identity, tested version and build ranges, required companions, and
  discovery roots. Check those before Apply and distinguish missing or
  incompatible providers from package rejection and runtime startup
  failures. Cover game-format payloads and legacy catalog entries, code
  mods, and DTML Luau extensions. Offer an official-format deployment
  when a matching independent payload exists. Keep package support
  tied to proved versions and executable hashes.
  [Authored chainload companions](#authored-chainload-companions)
  · [Upstream build matrix](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/GAME_VERSIONS.md)
- [ ] **Inventory adjacent loader integrations.** Evaluate DTMM as a
  manager that deploys DTML, masterknack's ModLoader as an external
  launcher, and Dirt Town Mod Menu's standalone proxy and DTML package
  independently. Check install ownership, path and hotkey conflicts,
  and any overlapping hooks on their advertised builds before listing
  supported combinations.
  [DTMM](https://www.nexusmods.com/dirttown/mods/54)
  · [ModLoader](https://www.nexusmods.com/dirttown/mods/9)
  · [Dirt Town Mod Menu](https://www.nexusmods.com/dirttown/mods/122?tab=description)

### Versioned dependencies

Native `mod.json` schema 2 supports an optional `requires_versions` object.
Each key also appears in `requires`. For example, a package with
`"requires": ["vehicle-framework"]` can declare
`"requires_versions": {"vehicle-framework": "0.2.1"}`.

Each value is an inclusive minimum in `MAJOR.MINOR.PATCH` form. Components
are decimal numbers from 0 through 65535 with no leading zeros. The object
can contain up to 16 dependency IDs. A versioned `requires` list must fit the
host's 1,023-byte limit for quoted IDs and comma separators. Older providers
with an absent or unparseable version still satisfy a plain ID requirement. A versioned edge
requires a known version at or above its minimum. When a native DLL declares
the floor, its dependency must also supply a native DLL.

Compatibility, package checks, selection, and Apply all evaluate the same
minimum. A blocked dependency can also block its dependents. The desktop shows
the minimum and the version found. The updated native host checks floors
when building the initialization order and validating in-game selections.
Older hosts continue to enforce the existing plain `requires` list.

### Native service requirements

A schema 2 plugin with a DLL can advertise service versions with
`"provides_services": {"dt.vehicle_framework": 1}`. A dependent lists that
plugin in `requires` and can declare
`"requires_services": {"vehicle-framework": {"dt.vehicle_framework": 1}}`.
Each required service names one provider. A package can advertise up to 16
services and require up to 16. Service names start with a lowercase ASCII
letter and use lowercase letters, digits, periods, underscores, or hyphens,
up to 63 bytes. Versions are positive 32-bit integers. A required version is
an inclusive minimum.

Compatibility, selection, `check-package`, and Apply inspect the named
provider's manifest. The host checks the same declarations when planning and
validating selections. Before loading a dependent DLL, it also verifies that
the named provider initialized successfully and registered the required
service version during its own `dt_mod_init`. A registration by another
plugin cannot satisfy this edge. A skipped dependent also blocks plugins
that require it. [Runtime service registration](runtime-host.md#plugin-abi-v1-sdkdt_mod_apih)

### Native hook overlap report

**Compatibility** in Qt and Tk reports native hook evidence for checked mods
in the deployment log. Use `native-hooks --game <folder>` from the CLI. It
uses the normal default selection, or accepts `--profile <name>` or repeated
`--mod <id>` to compare a particular set. Text output lists conflicting or
unverified ranges first and groups shared sites by component pair. `--json`
includes coverage per component and each intersecting half-open RVA range.

The catalog is part of the loader and matches the exact SHA-256 of the
selected executable and each audited DLL, including the bundled host used
for Apply. The v0.7.2 catalog covers eight executable hashes and 20 DLLs
including the host. Resolution Picker remains excluded. Changed, missing, and unaudited
DLLs have unverified coverage. The report never reads a catalog from a mod
package or loads its DLL.

An exact call or SDL thunk with the same original target or slot can chain.
An exact patch with matching verified expected and replacement bytes can
share the site. Partial intersections, jump intersections, incompatible
operation types, and mismatched signatures report conflicting ranges. An
exact otherwise comparable overlap without the evidence to establish a shared
effect remains unverified. The report covers static audited sites. Runtime
conditions, dynamic hooks, and foreign chainloads can change what loads.
The runtime host still validates actual writes and controls initialization.

Regenerate the catalog with
`scripts/verify_plugin_offsets.py --write-hook-catalog loader/native-hook-catalog.json`
using `--release-tag` and `--release-dist` for the checksummed release and
one `--exe` for each exact supported executable. The catalog stores site
ranges and signatures. Keep the stock executables out of the loader.

### Installed mod inventory

Run `installed-mods --game <folder>` to inspect game mod folders, non-stock
root executables and DLLs, mod configuration files, profile mods and sites,
and the selected Steam library's Dirt Town Workshop cache. Use
`--profile-dir <folder>` to select a profile, or `--json` to consume the
same inventory programmatically.

The report compares each file's size, modification time and file ID with its
exact-path loader receipt. It distinguishes matching and differing metadata,
missing files, and older records without a fingerprint. A copy can preserve
file contents while changing the file ID. Package-level records appear alongside
extra unrecorded files in those folders. An unrecorded file may come from a
manual install, another manager or a player edit.

Add `--verify-dlls` to hash DLLs in the game portion of the inventory.
The separate report includes each file's SHA-256 and the loader's expected
SHA-256 when a receipt identifies that exact deployed DLL. It reports
content mismatches even when size, timestamps and file ID still match.
Unmanaged or older deployments can report a digest without a recorded
baseline. Missing files and links are reported without reading them.
Unreadable or changing files have no reported digest. With `--json` these
results appear in the optional `dlls` list.

Workshop item provenance requires a local record in Steam's
`WorkshopItemsInstalled` section and a regular payload in that item's local
cache. The report treats individual cache files as having unverified origins.
It skips discovered linked directories. The command is read-only.

Open **Steam Installation → Advanced → Storage Locations…** in either
desktop loader or run `installed-mods --storage --game <folder>` to locate
where the installation keeps mods and saved data. The view shows the kit
and loader library (`--kit` and `--data`), mod inbox, deployment and
recovery paths, and the selected profile's saves, player settings, backup
folders, and save sets. It also lists runtime settings and Vehicle Framework and standalone
QH-400 sidecars, including their `.bak` recovery copies. The current stock builds
normally use the numeric account profile when Steam is available. The
game can fall back to a profile inside the installation when its usual
preferences path is unavailable, and uses the local profile without Steam.
Files beside the account folders may also remain from older layouts.
Use `--profile-dir` to select the profile whose saves you intend to inspect.

The storage view reports missing and linked paths without creating
directories or opening save contents. Its absolute paths can contain a
local username or Steam account identifier. The regular inventory keeps
its relative paths and omits the storage view unless requested. The
view passed filesystem fixtures on Linux and Windows Python under Proton,
including duplicate settings names, both sidecar recovery formats,
and linked backup paths. A retained Staging install also reported its
profile saves, Steam Cloud marker, and profile sidecar on a read-only mount.

### Package check

Run `check-package <path>` from the loader CLI before publishing a single mod
ZIP, extracted mod folder or standalone Win64 DLL. Supply required mod packages
with repeatable `--dependency <path>`. Add `--build <id>` to require coverage of
a known Steam build beyond the package's declared builds. Use `--json` for
machine-readable results.

The command runs the same importer as the desktop and CLI in a temporary
library. It validates payload files and supplied checksums, resolves transitive
requirements, checks conflicts and cycles, and reports external providers and
DLL hashes that need trust review. For native packages it checks declared
executable hashes and shipped shader deltas against the loader's stock
profiles. Official packages are checked for their supported format. It reports
unverified compatibility for formats that lack a build check. Missing or
incompatible requirements, invalid payloads, and unsupported build claims
return exit status 1.

The check never loads a DLL or writes to the game, loader library, preferences
or profiles. Results cover the supplied packages and the shipped stock
profiles. Live gameplay and provider checks happen separately.

### Vanilla and modded save switching

Open **Map Edit Backups…** in **Saves & Backups** or run
`saves status --game <folder>` to find files preserved from a managed map.
The list checks archive files when opened. **Verified** means
the file list and recorded SHA-256 hashes match. **Legacy** entries from an
older loader have no recorded hashes and can still be opened. **Invalid**
identifies a copy that failed verification. Use **Open Folder** to
find the preserved files for manual recovery.

Linux and Windows Python under Proton verified staged capture, rollback
after a failed promotion, and detection of modified copies. On a read-only
mount of the v0.6.9 launcher replay, both legacy Quarry backup folders
were found and all four archived files retained their hashes.

- [ ] **Verify save recovery in the Windows All-in-One Bundle.** A player
  reported missing saves after installing the GitHub bundle. Reproduce on a
  copy of an existing vanilla profile with the published bundle and repeat
  with the next bundle to confirm it includes the save-handling updates.
  Check that compatible saves still load after Apply and Uninstall (Vanilla).
  For a refused save, check that the game's `backup/` copy is preserved and
  the loader offers the matching backup. Verify that restoring with the game
  closed and a compatible loadout preserves any current save before restoring
  progress.
  The published v0.6.5, v0.6.7, v0.6.8, and v0.6.9 Windows All-in-One CLIs passed
  Apply, Uninstall, and backup recovery on isolated Public copies in Wine.
  The v0.6.8 and v0.6.9 archives each passed 19 checks. Apply and Uninstall preserved a copied
  Flower Hill save. A replayed refusal restored the original game backup
  byte-for-byte after backing up newer progress. Two save-set round trips
  restored the latest vanilla slots, a synthetic mod save and sidecar, player
  progress, and edits in the managed map. The named profile switch passed and
  the Apply journal was clear at all seven checkpoints. Native Windows CI
  passed the standalone loader's automated save-set tests. A private Windows
  All-in-One build packaged the updated loader with the retained v0.6.9 host
  and mod packages. Its Start Loader launcher repeated all 19 checks under
  Proton without a display or network. Both copies retained all 138 stock
  files, the backup, and the Steam Cloud marker. Live game loading, repeated
  in-game switches, a game-generated refusal, and Steam Cloud sync still
  need verification.

- [ ] **Preserve stock and mod controls across All-in-One installs.** The same
  Windows bundle user reported that both stock and custom controls reset.
  Start with a copy of an existing profile with a working save, remapped stock
  controls, and remapped QH-400 and Vehicle Framework controls. Check first
  Apply, first game launch, reapply or upgrade, and Uninstall (Vanilla). Find
  where any bindings change and verify that the normal flow keeps compatible
  saves and existing bindings automatically. Keep the game's confirmed Reset
  All Controls action working. If recovery needs a player decision, offer the
  matching backup in the existing Saves & Backups dialog and preserve current
  progress and bindings before restoring.
  The synthetic save-swap regression verifies that **Swap to Vanilla Saves**
  restores baseline saves and progression byte-for-byte, keeps a stock remap
  made after first Apply, and captures that remap in the pinned snapshot.
  QH-400 and Vehicle Framework retry an unavailable settings file. Editing
  waits until the file is read or its absence is confirmed. A confirmed Reset
  All Controls is queued through failed reads and writes and preserves other
  plugin settings. Host regression tests cover those retry and reset paths.
  On a copied Public install in Wine, the Windows v0.6.9 CLI applied the
  bundle and the updated loader reapplied and uninstalled it. All three
  settings files kept their exact bytes. A second Apply with a custom map,
  followed by a simulated stock remap and **Swap to Vanilla Saves**, restored
  the original save and preserved all three settings files.
  First launch with existing stock and mod remaps still needs an in-game
  Windows check.

Use **Advanced → Save sets** in either desktop loader or pass
`--switch-saves` to `apply`, `profile load --game GAME`, or `uninstall`.
Start from a verified vanilla install and keep using the switch actions for that
profile. Close the game before switching. The loader archives the departing
mode before installing or removing mods. After verifying the deployment, it
resumes the latest matching vanilla or modded progress, including exact save
slots, Vehicle Framework and standalone QH-400 sidecars in the selected
profile, player progression, and files in managed map directories.
Unrelated sites, player controls, and the Steam Cloud marker stay in place.

New save-set snapshots capture both primary and `.bak` sidecars. The
game plugins can fall back to `.bak` when a primary fails, so a switch
between these snapshots parks or restores both versions together. An
older snapshot covers only Vehicle Framework primaries. Resuming one
or finishing a switch started before the update preserves the other live
sidecar files in place. A later snapshot records them in the active mode.

Ordinary loader backups also capture these account-local sidecars and
verify each copy by SHA-256. A profile with only sidecars can have a
manual or rolling backup. Loader snapshots preserve the spelling of each save
filename, including uppercase letters in the `.save` extension.
In **Saves & Backups…**, opt in to restoring
vehicle sidecars and recovery copies, or use
`saves restore --backup <id> --with-vehicle-sidecars`. The loader checks
the archived bytes and pins a backup of the current profile first. For
each site and vehicle type represented in a complete snapshot, it
restores the recorded pair and parks a live counterpart the snapshot
recorded as absent. Files for other vehicles or sites stay in place.
Older archives can restore the files they recorded and preserve unknown
counterparts. The CLI's `--with-vf-sidecars` option still restores only
Vehicle Framework primaries.

New snapshots also record SHA-256 hashes of individual saves and player
files. The loader checks those copies before publishing a snapshot and
checks the selected files before restore. A binding excluded from restore
does not block recovery. Reusing a rolling backup requires matching file
names, counts, sizes and hashes on disk. Older snapshots remain readable
without the additional hashes.

Manual loader snapshot restores use a recovery journal for the selected
saves, player files, and any requested vehicle sidecars. If interrupted,
retry the same backup with the same options while the game is closed.
The loader verifies the staged files and preserves live files that
changed outside the restore. **Launch via Steam** waits until the
pending restore has finished.

On an isolated Windows loader run under Proton, a forced process exit
interrupted a restore after a recovery sidecar was replaced. The loader
required the original restore options and completed the retry from the
staged files. It restored a copied save and its sidecars, kept a pinned
copy of the newer progress, and preserved the Steam Cloud marker and
files outside the affected vehicle pairs.

The Windows v0.6.9 CLI created legacy snapshots on copied Public
installations. Under Proton, the updated loader resumed those snapshots,
then switched back to newly captured modded and vanilla versions.
Both the account profile with a custom map and the explicitly selected
offline profile with a game-folder overlay passed three byte-for-byte
checkpoints. Files beside the selected profile and the Steam Cloud marker
kept their bytes.

Dirt Town can use `out` → `home` → `local` inside the game installation
as an offline profile. Select that existing folder under
**Steam Installation → Advanced → Profile folder** or pass it explicitly
with `--profile-dir` for Apply and Uninstall. Apply supports custom maps
and official mods in that profile on a recognized game build. It validates
the nested path before preparing a save switch. On Windows the loader
expands short (8.3) folder names before matching the offline profile,
including during launch checks for a pending restore. Link and junction
checks still apply to the original directory hierarchy. The deployment journal
records writes under the selected profile's `mods` and `sites` separately
from game-folder writes. Recover an interrupted Apply with the same
explicit profile and any other affected profiles.

On a copied Public installation, the Windows loader completed three
offline map switches under Proton. It restored the edited map, saves,
and vehicle sidecars byte-for-byte. The updated loader also resumed
a switch left pending by v0.6.9 when that version rejected the nested
profile. Both replays kept unrelated sidecars and the Steam Cloud marker
intact.

Presentation-only mods can share the active vanilla saves. A new map-only
loadout can start with a copy of vanilla progress. A new site-changing
loadout archives mismatched save slots and starts with separate saves. Package
bytes, load order, game build, and the verified deployed inputs determine
whether a previous save set can be resumed. The switch requires the same
profile and game installation and defers when stock files have changed, a
foreign loader is present, or pending in-game choices would change the loadout.

When two loadouts use different revisions of the same map, the loader backs
up departing edits before installing the next revision. The first visit uses
the packaged map. Returning to a set restores its edits, additions, and
deletions. A Steam Cloud marker inside a managed map blocks replacement or
removal in both external and offline profiles. Separate sets can use different
capitalization for a slot filename.
A single set must have unambiguous filenames and directory names.

Retry the same action with the original profile after a failed switch. Apply
and Uninstall check both the selected profile and the deployment owner so
changing profiles cannot discard a receipt needed for recovery. The loader
checks the pending destination against the saved set index and verifies the
archived file list and contents before replacing live saves.

Isolated tests cover round trips, changed package bytes, edited map revisions,
exact sidecars, incomplete snapshot records, and recovery after interrupted
Apply and Uninstall. In-game behavior and live Steam Cloud sync still need
verification.

### Review after a game update

When the current executable differs from the last completed Apply, open
**Review Loadout…** in Install Health. **Loadout…** in the Steam Installation
section also opens the report. It shows the recorded package IDs and their
compatibility with the current build using the packages now in the library.
`preview-loadout --game <folder>` gives the same report and `--json` exposes
the selection and omissions.

**Stage Without Recent Mods** prepares a working selection. Use **Apply to
Steam** to deploy it, then launch through Steam. `apply --game <folder>
--without-recent` uses the same reduced selection and runs the usual Apply
checks. Apply verifies the executable hash from the recovery report before
deploying the selection. Add `--preview` to inspect it before applying.

The reduced selection drops package IDs added in the last successful Apply
that changed the selection for that profile. Reapplying the same IDs keeps
that group. It also omits missing or incompatible packages and dependents
that require an omitted package. It retains the order of remaining overlays,
available explicit chainloads, and isolation settings for DLLs in the reduced
loadout. Managed DLL aliases follow their package selections. Review works with older
receipts. Staging a reduced loadout requires recorded additions, the correct
profile, and a resolved Apply journal. If no mods or explicit chainloads can
run on an unrecognized build, use **Uninstall (Vanilla)** for that installation.

### Update from a bundle or local downloads

**Update…** in either desktop UI opens the official All-in-One Bundle download
page on request and previews a local mod archive, bundle ZIP, or directory.
Use **Scan Downloads** or choose a different directory to inspect completed
ZIPs and, on Linux with direct import available, `.7z` and `.rar` archives.
Choose the extracted standalone mod folder when a compressed format requires
manual extraction. A folder containing only one standalone mod directory also
works, including a `mods/` folder containing one official package with
`mod.toml`. A directory can also be an extracted bundle or its `mods/` folder.
The offline CLI equivalent is `updates [SOURCE] [--game GAME]`.

Update previews show matching library versions, changed content, game build
support, and available checksum results. Bundles also show loader Python file
differences and the runtime host comparison. A bundle ZIP requires complete
payload checksums. An extracted copy can be inspected with missing checksums
identified. Imported copies take precedence over bundled copies in the library.

Use the existing import and Apply actions to adopt a standalone mod. The
preview preserves the current library, profiles, and deployment. A future
install step for the bundle needs explicit replacement confirmation and a
transaction that preserves installed third-party packages and preferences
across both mod updates and loader replacement.

The v0.6.5 Windows ZIP and its extracted bundle each passed all 2,124 listed
checksums and previewed the bundled mods against the two pinned Staging builds.
Offscreen tests cover both desktop dialogs. Package checks cover the
cross-platform loader, All-in-One, and Windows portable layouts.

## Verification

Run every Mod Loader GUI launch for local verification offscreen, including
smoke tests and screenshot capture. Use Qt's offscreen platform for Qt-only
checks or a private headless display for Qt and Tk. Confirm the test process
targets the private display before launching the loader. If the offscreen
setup fails, stop the GUI check. Sending mouse or keyboard input requires
explicit permission, including on a private display.
Use a verified private display for any test module that mixes GUI and CLI
checks, including tests that create a withdrawn Tk window.

- Linux CI covers unit tests, `scripts/check_release_readiness.py` (build-matrix/manifest/catalog parity, `host_core.h` `supported_shas` headroom, and doc currency), freestanding `version.dll` + `dlss.dll` Win64 PE compilation/link verification, and clean-room hygiene audit. Passing `--dist <dir> --check-packages` to `scripts/check_release_readiness.py` validates every shipped standalone mod ZIP through `loader/package_check.py`.
- Windows CI builds the portable Windows x64 ZIP with `runtime/version.dll`, audits it for zero nested archives/leaks, extracts it into a path containing spaces with host Python stripped from `PATH`, and passes `Start Loader.cmd --smoke-test` (live `tkinter` window creation) + CLI commands.
- Live NVIDIA D3D12 gameplay testing on native Windows is planned. [Roadmap](../ROADMAP.md)

### Desktop startup

Measure the time to first layout and to completion of deferred game inspection.
Run each UI with fresh loader preferences and then repeat with those same
preferences. Record platform, game build, installed mod count, and file hashing
separately. Use the extracted Windows portable loader and All-in-One Bundle
for Windows measurements.

The Linux source baseline at `f36aead` used Public build `27184849` and a
19-mod bundle. Each median is from three offscreen runs at a system load average
of 34–37 on eight logical CPUs. First-layout timing starts after toolkit imports.
Settled includes deferred inspection and media loading. Fresh runs used an empty
loader data directory and retained the OS file cache.

| UI | Fresh first layout / settled | Repeat first layout / settled |
| --- | ---: | ---: |
| Tk without Pillow | 1.23 / 3.52 s | 0.92 / 2.05 s |
| Qt | 0.57 / 2.02 s | 0.55 / 0.57 s |

Each fresh process hashed 321.23 MiB, including 290.04 MiB for `data.pack`.
Repeat processes reused stored hashes and hashed zero bytes.

The published v0.6.7 Windows packages ran under isolated Wine on Linux
with Public build `27184849`. Each median covers three fresh and repeat
pairs, with the OS page cache warm. Timing starts after imports and ends
at the Tk mapped layout callback or after deferred inspection and media work.
It excludes extraction, Wine initialization and compositor presentation.

| Windows package under Wine | Fresh layout / settled | Repeat layout / settled |
| --- | ---: | ---: |
| Standalone loader, 0 bundled mods | 0.513 / 2.099 s | 0.522 / 0.531 s |
| All-in-One Bundle, 18 mods | 1.248 / 2.855 s | 1.227 / 1.237 s |

Fresh processes hashed 336,562,656 bytes of stock files. Repeat processes
hashed zero bytes. Native Windows and Steam Deck measurements remain open.
