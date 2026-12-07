# Architecture & Publication Boundary

## Separation Principle

Every product component in this repository has a single, bounded owner:

- `sdk/` owns the clean-room C plugin ABI ([dt_mod_api.h](../sdk/dt_mod_api.h)).
- `host/` owns the **Dirt Town Native Mod Loader runtime plugin host** (`version.dll`): transparent `version.dll` proxying, build hash verification, hook chaining, composable Graphics UI row registration, and `mods/<id>/` plugin loading.
- `loader/` owns the **Dirt Town Native Mod Loader** desktop GUI and CLI: Steam discovery, stock build verification, `mod.json` (schema v2) ZIP import, multi-mod checkbox deployment (`version.dll` + `mods/<id>/` + `dt_mods.toml`), and clean uninstall. It never modifies `dirttown.exe` on disk and does **not** bundle any game-specific feature mod.
- `mods/<slug>/` owns one independent runtime plugin (`mods/core-optimizations/`, `mods/dlss/`, `mods/fsr/`, `mods/ingame-control/`, `mods/multiplayer-optimizations/`, `mods/outlines/`, `mods/qh400-helicopter/`, `mods/resolution-picker/`, `mods/tow-optimization/`). Each mod contains its own `mod.json` manifest, clean-room source (`src/`), reproducible DLL builder (`build.py`), optional original runtime assets declared in `mod.json` (`assets/`), and `README.md`. Use the desktop loader or a mod’s standalone installer where supplied.
- `scripts/` owns release packaging (`build_release.py`, `build_windows_portable.py`).

Bundling unrelated mods together or shipping feature mods inside the Mod Loader archive is explicitly out of contract. Because `version.dll` loads arbitrary plugins from `mods/<id>/` and supports chained hooks + composable Graphics rows, independent first-party and community mods run simultaneously without conflicting.

## Clean-Room & IP Boundary

The `main` branch contains source and documentation, including reviewed README images. Compiled DLLs (`version.dll`, `dlss.dll`) and player `.zip` archives are published as release artifacts and ignored by Git.

- **Allowed**: Clean-room C++20/x86-64/HLSL/Python source, RVAs and struct offsets required for interoperability, original author-owned 3D mesh/audio assets (`mods/qh400-helicopter/assets/*.qh4m`, `*.wav`), SHA-256 checksum manifests, compiled clean-room `version.dll` / plugin `.dll` binaries in release ZIPs, and user-owned screenshots.
- **Prohibited**: Decompiled game pseudocode/disassembly/symbol dumps, stock or modified `dirttown.exe`, `data.pack`, `steam_api64.dll`, stock or stock-derived DXIL shaders, extracted game icons/resources, third-party vendor binaries (`nvngx_dlss.dll`, `amd_fidelityfx_upscaler_dx12.dll`), nested archives inside release ZIPs, workstation paths, credentials, and author-only Nexus checklists.
- **Offline-only rule**: Neither the Mod Loader, `version.dll`, nor any mod makes network requests or downloads third-party binaries (`nvngx_dlss.dll` is always supplied locally by the player and verified by SHA-256).

## Release Artifacts

`scripts/build_release.py` and `scripts/build_windows_portable.py` produce separate, flat `.zip` archives (zero nested archives) and `SHA256SUMS` with **zero stock game files required at build time**:

1. `dirt-town-native-mod-loader-<version>-b27184849-windows-x64.zip` — portable Windows x64 loader bundling hash-verified CPython 3.12 and `tkinter`, `runtime/version.dll`, and `sdk/dt_mod_api.h` so Windows users need no Python install. The native runtime allowlist lives in `vendored/windows-runtime.lock.json`. It keeps Tcl/Tk, the Windows DPI support used by the UI, and ZIP codecs. File verification uses CPython's built-in SHA-256. The standard library is unpacked and selected by the lockfile.
2. `dirt-town-native-mod-loader-<version>-b27184849.zip` — lightweight cross-platform / Linux loader (`loader/`, `runtime/version.dll`, `sdk/dt_mod_api.h`, docs, `SHA256SUMS`).
3. `dirt-town-native-mod-loader-runtime-<version>-b27184849.zip` — minimal manual-install runtime (`version.dll`, docs, `SHA256SUMS`) for Nexus Mods and manual setups.
4. `dirt-town-<mod>-<version>-b27184849.zip` — one independent archive per standalone plugin or shader pack (`core-optimizations`, `dlss-dlaa`, `fsr`, `ingame-control`, `material-runtime`, `materials-combined`, `multiplayer-optimizations`, `outlines`, `qh400-helicopter`, `resolution-picker`, `surface-shaders`, `textures-atlas`, `tow-optimization`), each containing `mod.json`, `<plugin>.dll` (or `.dxilpatch` deltas + optional `materials.dtmat`), any declared runtime `assets/`, `build.py`/`install.py`, `sdk/dt_mod_api.h`, `src/`, docs, and `SHA256SUMS`.

## Verification

- The portable smoke check requires the Tk startup marker and verifies the launcher returns CLI failure codes. The local Wine check exercised the bundled Windows interpreter, SHA-256, and stored, Deflate, BZIP2 and LZMA ZIP imports.
- `python3 -m unittest tests.test_public_hygiene` validates the repository tree and committed spec index.
- `.github/workflows/ci.yml` runs unit tests, compiles and links freestanding Win64 `version.dll` and `dlss.dll` (verifying `kernel32.dll`-only imports and exact export tables), builds and audits the portable Windows x64 ZIP with `runtime/version.dll`, and smoke-tests the portable Windows ZIP on `windows-latest` with no host Python on `PATH`.
