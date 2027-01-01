# Architecture & Publication Boundary

## Separation Principle

Every product component in this repository has a single, bounded owner:

- `sdk/` owns the clean-room C plugin ABI ([dt_mod_api.h](../sdk/dt_mod_api.h)).
- `host/` owns the **Dirt Town Native Mod Loader runtime plugin host** (`version.dll`): transparent `version.dll` proxying, build hash verification, hook chaining, chainload forwarding, composable Graphics UI row registration, the built-in in-game **MODS** manager menu (Main Menu, ESC Pause Menu, conflict-free `F6` standalone / `F8` auto-chainload hotkey via `[ui]` in `dt_mods.toml`, Co-op compatibility badges/summary, Chainload manager tab, one-click Fix Deps, missing-provider guidance, unextracted-ZIP hints, and one-click privacy-scrubbed `dt_diagnostics.txt` export) alongside built-in **MOD SETTINGS**, and `dt_mods/<id>/` + `mods/<id>/` plugin loading.
- `loader/` owns the **Dirt Town Native Mod Loader** desktop GUI and CLI: Steam discovery, stock build verification, `mod.json` (schema v2) ZIP import, multi-mod checkbox deployment (`version.dll` + `dt_mods/<id>/` or `mods/<id>/` + `dt_mods.toml`), and clean uninstall. It never modifies `dirttown.exe` on disk and does **not** bundle any game-specific feature mod.
- `mods/<slug>/` owns one independent runtime plugin or unified plugin+shader pack (20 mods: `mods/asset-overlay/`, `mods/baja-buggy/`, `mods/core-optimizations/`, `mods/dlss/`, `mods/engine-sounds/`, `mods/flowing-water/`, `mods/fsr/`, `mods/heavy-shaders/`, `mods/ingame-control/`, `mods/materials/`, `mods/multiplayer-optimizations/`, `mods/outlines/`, `mods/qh400-helicopter/`, `mods/resolution-picker/`, `mods/ridge10-glider/`, `mods/s70-skidsteer/`, `mods/tx240-trencher/`, `mods/vehicle-framework/`, `mods/vehicle-optimization/`, `mods/visual-overhaul/`). Each mod contains its own `mod.json` manifest, clean-room source (`src/`), reproducible DLL/pack builder (`build.py`), optional original runtime assets declared in `mod.json` (`assets/`), and `README.md`. `mods/ingame-control/` is retained solely as a legacy compatibility package for older runtime hosts; its functionality is superseded by the built-in **MODS** menu in `host/` (`version.dll`), which automatically skips any leftover `ingame-control` folder unless `[ui] mods_menu = false`. Use the desktop loader or a mod’s standalone installer where supplied.
- `scripts/` owns release packaging (`build_release.py`, `build_windows_portable.py`).

Bundling unrelated mods together or shipping feature mods inside the Mod Loader archive is explicitly out of contract. Because `version.dll` loads arbitrary plugins from `mods/<id>/` and supports chained hooks + composable Graphics rows, independent first-party and community mods run simultaneously without conflicting.

## Clean-Room & IP Boundary

The `main` branch contains source and documentation, including reviewed README images. Compiled DLLs (`version.dll`, `dlss.dll`) and player `.zip` archives are published as release artifacts and ignored by Git.

- **Allowed**: Clean-room C++20/x86-64/HLSL/Python source, RVAs and struct offsets required for interoperability, original author-owned 3D mesh/audio assets (`mods/qh400-helicopter/assets/*.qh4m`, `*.wav`), SHA-256 checksum manifests, compiled clean-room `version.dll` / plugin `.dll` binaries in release ZIPs, and user-owned screenshots.
- **Prohibited**: Decompiled game pseudocode/disassembly/symbol dumps, stock or modified `dirttown.exe`, `data.pack`, `steam_api64.dll`, stock or stock-derived DXIL shaders, extracted game icons/resources, third-party vendor binaries (`nvngx_dlss.dll`, `amd_fidelityfx_upscaler_dx12.dll`), nested archives inside release ZIPs, workstation paths, credentials, and author-only Nexus checklists.
- **Offline-only rule**: Neither the Mod Loader, `version.dll`, nor any mod makes network requests or downloads third-party binaries (`nvngx_dlss.dll` is always supplied locally by the player and verified by SHA-256).
- **Clean-room tests and scripts**: Tracked `tests/` and `scripts/` must remain strictly generic and self-contained, using obviously synthetic fixtures and generic structural checks (zero real credentials, personal IDs, workstation paths, or private negative-guard lists).

## Comparing Steam builds

Run `scripts/port_staging_build.py` with the previous and incoming stock executable and game directory pairs. Use `--compatibility-json` for per-plugin review actions and `--check-against-build` to measure predictions against a committed profile. Changed patch bytes require manual review because the operand position or the patch length can change. Evaluation fails on reference parse errors, expected-byte mismatches and false positives in sites, layouts or host settings.

A relocated Core ridge or neighbor routine needs a separate terrain cache review. Calls to the same function need review when the proposed call order reverses relative to an ambiguous caller. Grade surfaces and configuration share one block. Voice RPM and its target also form a pair. A proposed shift needs the same displacement change for its companion. Conflicting observations of one field require review regardless of the order in which its readers appear. The comparison cannot authorize runtime hooks.

## Release Policy & Readiness Checks

- `scripts/release_policy.py` is the single source of truth for `HELD_RELEASE_MOD_IDS` and `PARTIAL_SUPPORT_BUILDS`.
- `scripts/check_release_readiness.py` verifies `KNOWN_STOCK_BUILDS`, `KNOWN_BUILD_LABELS`, `verify_plugin_offsets.BUILD_SHAS`, `loader/stock-files*.sha256` executable digests, every `mods/*/mod.json` build/SHA matrix, `host/host_core.h` `supported_shas` buffer headroom, `loader/native-hook-catalog.json` parity, public doc currency, and generic clean-room tree/dist hygiene. Passing `--dist <dir> --check-packages` also validates every standalone mod ZIP through `loader/package_check.py`.
- See [Release Readiness and Clean-Room Boundary](../design/release-and-clean-room.md) for the full design and planned host/loader recognition improvements.

## Release Artifacts

`scripts/build_release.py` and `scripts/build_windows_portable.py` produce separate, flat `.zip` archives (zero nested archives) and `SHA256SUMS` with **zero stock game files required at build time**:

1. `dirt-town-all-mods-bundle-<version>-b27184849-windows-x64.zip` and `dirt-town-all-mods-bundle-<version>-b27184849.zip` — **mandatory** all-in-one loader + pre-staged mods under `mods/<id>/` distributed on **GitHub Releases** (Windows x64 portable `#1` and cross-platform `#2` at the top of every release and pre-release download list; built by default on full `scripts/build_release.py` runs). Starting in `v0.6.0`, the All-in-One Bundles consolidate shader/material overhauls into **`visual-overhaul`** (`Dirt Town Visual Overhaul`, enabled by default on its `Full Heavy` preset with lighter presets available in-game under `MOD SETTINGS -> VISUAL OVERHAUL`) while keeping non-conflicting `flowing-water` bundled; superseded standalone packs (`materials` and `heavy-shaders`, defined in `BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL`) are excluded from the All-in-One Bundles when `visual-overhaul` is present and shipped as lighter standalone release ZIPs outside the bundle.
2. `dirt-town-native-mod-loader-<version>-b27184849-windows-x64.zip` — portable Windows x64 Desktop GUI loader distributed on **GitHub Releases**, bundling hash-verified CPython 3.12 and `tkinter`, `runtime/version.dll`, and `sdk/*.h` so Windows users need no Python install. The native runtime allowlist lives in `vendored/windows-runtime.lock.json`. It keeps Tcl/Tk, the Windows DPI support used by the UI, and ZIP codecs. File verification uses CPython's built-in SHA-256. The standard library is unpacked and selected by the lockfile.
3. `dirt-town-native-mod-loader-<version>-b27184849.zip` — lightweight cross-platform / Linux Desktop GUI loader distributed on **GitHub Releases** (`loader/`, `runtime/version.dll`, `sdk/*.h`, docs, `SHA256SUMS`).
4. `dirt-town-native-mod-loader-runtime-<version>-b27184849.zip` — DLL-only **Runtime Only** archive containing strictly 3 files (`runtime/version.dll`, `README.md`, `SHA256SUMS`), zero `.exe`/`.cmd`/`.bat`/`.sh`/`.ps1`/`.py` scripts or executables, and the built-in **MODS** + **MOD SETTINGS** UI. The Nexus Mods loader page publishes the standalone Windows x64 portable ZIP as its Main desktop download and provides Runtime Only for manual installs. GitHub Releases also carries the lightweight loader and the All-in-One Bundles.
5. `dirt-town-<mod>-<version>-b27184849.zip` — one independent archive per standalone plugin or unified plugin+shader mod under `mods/<slug>/`, each containing `mod.json`, `<plugin>.dll` (and/or `.dxilpatch` deltas + optional `materials.dtmat`), any declared runtime `assets/`, `build.py`/`install.py`, `sdk/*.h`, `src/`, docs, and `SHA256SUMS`.

On Nexus, individual mods install under `mods/<manifest-id>/`. Their packages contain the manifest, plugin DLL, and declared runtime assets, including shader deltas, presets, and atlases where used. The desktop loader imports the same hierarchy through **Import Mod / Pack…**.

### Release Rule — All-in-One Bundle Always at Top of Downloads (Releases & Pre-Releases)

- **Mandatory for every release and pre-release**: Every published GitHub release and pre-release (including `-rc*` tags) **must** include both All-in-One Bundle archives:
  1. `dirt-town-all-mods-bundle-<version>-b27184849-windows-x64.zip` (**#1 top download**)
  2. `dirt-town-all-mods-bundle-<version>-b27184849.zip` (**#2 download, directly under the Windows x64 bundle**)
- **Top-of-downloads sort invariant**: GitHub Releases orders assets case-insensitively by filename (`A–Z`). Because `dirt-town-all-mods-bundle-*-windows-x64.zip` sorts before `dirt-town-all-mods-bundle-*.zip` (`'-' < '.'`), and both sort ahead of every individual `dirt-town-<mod>-*` ZIP, loader ZIP, and `SHA256SUMS`, no release asset filename may sort case-insensitively before `dirt-town-all-mods-bundle-`.
- **Release notes**: Lead every release and pre-release description with the All-in-One Bundle downloads at the top before individual mod highlights.
- **Release Rule Automation**: Full `scripts/build_release.py` builds produce the all-in-one bundle(s) by default (use `--windows-runtime-cache` or `--windows-runtime-input` so the Windows x64 bundle is always generated alongside the cross-platform bundle; `--no-bundle` is reserved for non-release dev builds only) and run `verify_release_bundle_at_top()` fail-closed to verify bundle presence, `SHA256SUMS` coverage, and `#1`/`#2` top-of-downloads ordering.

### Bundle Size & Deduplication Gate

- [x] **`.dtmat` v2 BC7 GPU block compression & loader validation** (tracked in [Materials & Shaders](materials.md)): raw atlas reduced from `213.33 MiB` to `53.33 MiB` (`4.00×`), full `dirt-town-materials` ZIP reduced from `128.83 MiB` to `43.61 MiB` (`-85.23 MiB`, `41.88 MiB` atlas at deflate-6 / `40.91 MiB` at deflate-9); `loader/core.py` validates both `.dtmat` v1 and v2 headers and payloads.
- [x] **`v0.6.0` All-in-One Bundle visual-overhaul consolidation**: `stage_mod_zips_for_bundle()` ships `visual-overhaul` as the single bundled PBR/shader/grass overhaul (defaulting ON on its `Full Heavy` preset, with `flowing-water` kept alongside it) and omits superseded standalone packs (`materials`, `heavy-shaders`) from the All-in-One Bundles when `visual-overhaul` is present — eliminating duplicate ~41 MiB `materials.dtmat` atlases across `mods/<id>/` inside the bundle while keeping `materials` and `heavy-shaders` available as lighter standalone release ZIPs. Final Windows x64 and cross-platform bundle archive sizes are verified during full release packaging. Within a bundled mod, a comparison can reuse a gallery PNG with the same verified SHA-256. The packager retains every image still referenced by the manifest and leaves standalone archives unchanged.

## Verification

- The portable smoke check requires the Tk startup marker and verifies the launcher returns CLI failure codes. The local Wine check exercised the bundled Windows interpreter, SHA-256, and stored, Deflate, BZIP2 and LZMA ZIP imports.
- `python3 -m unittest tests.test_public_hygiene` validates the repository tree and committed spec index.
- `python3 -m unittest tests.test_runtime_bundle_contract` verifies the 3-file DLL-only Runtime Only ZIP (`runtime/version.dll`, `README.md`, `SHA256SUMS`), zero forbidden executable/script extensions or nested archives, built-in MODS UI / `[ui]` / `dt_diagnostics.txt` documentation, and `mods/ingame-control/README.md` legacy supersession notice.
- `.github/workflows/ci.yml` runs unit tests, compiles and links freestanding Win64 `version.dll` and `dlss.dll` (verifying `kernel32.dll`-only imports and exact export tables), builds and audits the portable Windows x64 ZIP with `runtime/version.dll`, and smoke-tests the portable Windows ZIP on `windows-latest` with no host Python on `PATH`.

## Shader package verification

Release packaging checks every shipped shader stem in each declared main, clean and procedural patch directory against the stock SHA-256 receipts for every supported build. A delta can cover multiple builds with identical stock bytes. Build-specific optional shaders can be absent from older depots. Apply reconstructs changed shaders and checks target hashes before replacing the runtime host or writing a mod directory.
