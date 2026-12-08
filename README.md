# Dirt Town Mods

Clean-room native runtime plugin host, desktop mod loader, and independent native plugin mods for **Dirt Town** (Steam App `5275590`, Build `27184849`, with backwards compatibility for Build `27140130`).

Stock `dirttown.exe` is **never modified on disk**. A lightweight `version.dll` runtime plugin host loads any number of independent `mods/<id>/*.dll` plugins simultaneously at startup, and the loader + plugins are **100% offline** (zero network requests, zero auto-downloads). No copyrighted game files, recovered assets, or third-party vendor DLLs are distributed in this repository or its release archives.

## Included in v0.5.0-rc3

| Component | Directory | Description |
|---|---|---|
| **Runtime Plugin Host & SDK** | [host/](host/), [sdk/](sdk/) | Clean-room freestanding Win64 `version.dll` (~68 KiB, `kernel32.dll` import only) with `DtHostApi` v1: multi-build SHA-256 guard (`27184849` + `27140130`, `supported_exe_sha256`, `allow_unknown_build`), fail-closed **Settings → Graphics** tail-hook scanner, native **MOD SETTINGS** submenu in both the **ESC Pause Menu** and **Main Menu** (`register_mod_settings_section`), transactional inter-mod service registry (`register_service` / `query_service` / `register_post_init`), ASLR-safe chainable `hook_call` (`E8` CALL + `E9` tail-JMP) & `hook_sdl_thunk`, conflict-checked `hook_jump`, transitive `requires` dependency + priority-guided topological load ordering, sibling `[chainload]` DLL support (`dt_chainload_version.dll` + user-configured DLLs), `mods/<id>/mod.json` discovery, `dt_mods.toml`, and `dt_mod_loader.log`. |
| **Dirt Town Native Mod Loader** | [loader/](loader/) | Cross-platform desktop GUI (PySide6 or bundled Python `tkinter`) and stdlib CLI for Windows & Linux Steam installations: imports standalone mod ZIPs (including hybrid `plugin` + `shader_pack` mods and `.dtmat` v1/v2 BC7 validation), verifies stock build `27184849` (and backwards-compatible `27140130`), selects per-build `.dxilpatch` deltas automatically, enables multiple mods simultaneously with transitive `requires` & symmetric `conflicts` guards, preserves and chainloads any existing third-party `version.dll` (`dt_chainload_version.dll` / `--chainload`), exports 100% offline privacy-scrubbed support bundles (**Export diagnostics…** / `export-diagnostics`), deploys without touching `dirttown.exe`, and uninstalls cleanly to vanilla. |
| **Dirt Town DLSS & DLAA** | [mods/dlss/](mods/dlss/) | Standalone native D3D12 NVIDIA DLSS & DLAA plugin (`dlss.dll`, ~113 KiB) with `R16G16_FLOAT` camera, rigid mesh, and 16-player avatar motion vectors, Halton jitter fix, negative texture mip LOD bias (`DT_DLSS_MIP_BIAS=0`), steady-state `fxaa_fs` bypass with on-demand readback materialization (`DT_DLSS_SKIP_FXAA=0`), `MAILBOX + 3` swapchain fix, Windows DCH `_nvngx.dll` DriverStore discovery + D3D12 descriptor-heap restore, and live-switchable **DLSS Preset** (`Auto` → Preset K on RTX 20/30, Preset M on RTX 40/50) in **Settings → Graphics** and **MOD SETTINGS**. *(Exclusive with FSR; requires local `nvngx_dlss.dll`.)* |
| **Dirt Town Temporal FSR** | [mods/fsr/](mods/fsr/) | Standalone native D3D12 AMD FidelityFX FSR plugin (`fsr.dll`, ~59 KiB) with the same motion-vector pipeline, Halton jitter fix, `MAILBOX + 3` swapchain fix, and persistent Graphics controls for AMD, Intel, and NVIDIA GPUs. *(Exclusive with DLSS; requires local `amd_fidelityfx_upscaler_dx12.dll`.)* |
| **Dirt Town Materials & Shaders** | [mods/materials/](mods/materials/) | All-in-one visual overhaul (`materials.dll`, ~55 KiB + 30 1K PBR shaders + 7 pure-HLSL procedural ground shaders + single 20-layer 1K BC7 GPU atlas `materials.dtmat` v2 via `DTDP0001` `.dxilpatch` deltas, 4× lower VRAM than v1): hex anti-tiled terrain/earth/gravel/grass/rock, clean 1K vehicle finishes (with `"dt.vehicle_opt"` baked-bevel synergy), bark & foliage with non-tileable 4-blade authored grass blades, and motion-locked soil particles with live per-category toggles (`Ground & Terrain`, `Vehicles & Props`, `Foliage & Trees`, `Particles & Soil`), presets, and instant `Textures` bypass in both **Settings → Graphics** and **MOD SETTINGS**. |
| **Dirt Town Outline Toggle** | [mods/outlines/](mods/outlines/) | Standalone plugin (`outlines.dll`, ~8 KiB) adding a live **Outlines** (`On`/`Off`) toggle in both **Settings → Graphics** and **MOD SETTINGS** persisted to `settings.outlines.toml` while preserving hover rings & 3D aim dot. |
| **Dirt Town Resolution Picker** | [mods/resolution-picker/](mods/resolution-picker/) | Standalone plugin (`resolution_picker.dll`, ~13 KiB) adding a **Resolution** selector in both **Settings → Graphics** and **MOD SETTINGS** supporting fullscreen display modes (`settings.fullscreen.dat`) and centered windowed presets. |
| **In-game Mod Control** | [mods/ingame-control/](mods/ingame-control/) | Optional standalone plugin (`ingame_control.dll`, ~6 KiB). The title-screen **MODS** button and **F6** open a list of installed mods with a checkbox for each (`dt_mods.ingame.toml`). Apply changes before restarting Dirt Town. |
| **Dirt Town Core Optimizations** | [mods/core-optimizations/](mods/core-optimizations/) | Standalone non-chain core GPU & CPU simulation optimization plugin (`core_optimizations.dll`, ~33 KiB): per-command-buffer GPU timestamp scope coalescing (`170–440 → 2` queries/tick), dynamic grain high-water tail-shrink + lowest-slot-first free stack, scratch-pooled hull-plane dedup, branchless AVX2 ground flag pack, Ground fastdiv + O(1) SoA shadow edit index, 512-slot epoch-keyed soil-stencil cache, cached model part-name lookup, and pre-reserved save buffers. *(Required by Multiplayer Optimizations & 16-Player Co-op; pair with Tow-Chain Optimization as the second optimization.)* |
| **Dirt Town Tow-Chain Optimization** | [mods/tow-optimization/](mods/tow-optimization/) | Standalone AVX2+FMA tow-chain physics optimization plugin (`tow_optimization.dll`, ~179 KiB): native `BuildBase`/`SolveActiveSet` + prefix-chunked Schur/SYRK solver, O(1) triangle + cached wrap solver, analytic vehicle contacts + Voronoi/GJK cache, zero-alloc sort, adaptive build gate, and 40-step vehicle velocity early-skip (auto-skips safely on pre-AVX2 CPUs). *(Second optimization for co-op tow chains.)* |
| **Dirt Town Multiplayer Optimizations & 16-Player Co-op** | [mods/multiplayer-optimizations/](mods/multiplayer-optimizations/) | Standalone multiplayer networking rework & 16-player cap plugin (`multiplayer_optimizations.dll`, ~61 KiB): expands all 7 fixed 8-slot tables plus stock-safe `0xF1` 16-bit P2P link sync and `0xF2` 16-slot bed `deposit_seq` sync; raises terrain dirty-block cap (`32 → 256`) with smooth non-cliff backpressure, pools the 312 KiB deflate compressor, eliminates reallocs across terrain/ghost/machine-state serializers, adds adaptive ghost throttling & priority shedding, scales Steam send limits (`4–16 MB/s` + `4 MiB`), caches `GetConnectionInfo` at 1 Hz, and adds co-op tow-chain soft-take lease hysteresis (`0.5 s → 3.0 s`) + bounded `0x31` `line_pull` handoff carryover. *(Requires `core-optimizations`; recommends `tow-optimization` as the second optimization.)* |
| **Dirt Town Asset & TOML Overlay** | [mods/asset-overlay/](mods/asset-overlay/) | Optional standalone plugin (`asset_overlay.dll`, ~33 KiB) providing non-destructive `data.pack` loose-file overrides (`<game_dir>/overlay/` and `mods/<id>/overlay/`), composable key-level `*.toml.patch` merging (preserving untouched keys/comments and appending `[[array_table]]` blocks), and the `"dt.asset_overlay"` v1 service API without touching `data.pack` on disk. |
| **Dirt Town Engine Sounds** | [mods/engine-sounds/](mods/engine-sounds/) | Standalone 48 kHz polyphonic physical/harmonic engine & drivetrain synthesizer (`engine_sounds.dll`, ~104 KiB + 170 clean-room 48 kHz mono PCM16 WAVs across 10 Dirt Town & UTV banks), 24-voice distance-prioritized mixer, live **MOD SETTINGS** stock vehicle modes (`Custom Only` / `Blend` / `Replace Stock`), and the `"dt.engine_sounds"` v1 inter-mod service API. |
| **Dirt Town Vehicle Framework** | [mods/vehicle-framework/](mods/vehicle-framework/) | Lean zero-asset modular vehicle runtime plugin (`vehicle_framework.dll`, ~170 KiB, `"dt.vehicle_framework"` v1.2 service) with 64-part hierarchical DAG kinematics, procedural/hydraulic animations, D3D12/SDL3 `.qh4m` + `TyreU_0` tyre-deflation renderer, multi-shape Jolt collisions & walkable decks, chain/winch hooks, stock-or-custom tracks & wheels, `"dt.engine_sounds"` audio bridge & spatial SFX mixer, Forward Station / **MOD SETTINGS** buy/spawn/8-zone paint catalog, 16-player co-op sync (`0xF3..0xF7`), and vanilla-safe `VFSV` v2 sidecar persistence. |
| **S70 Compact Skid-Steer** | [mods/s70-skidsteer/](mods/s70-skidsteer/) | Standalone vehicle mod (`s70_skidsteer.dll` + 27-part `skidsteer_compact.qh4m` + 17-WAV `skidsteer_diesel_i4` engine bank + 15 spatial SFX WAVs): compact hydrostatic skid-steer loader with coaxial boom/tilt hydraulics, live `TyreU_0` tyre deflation (`310/220/140 kPa`), hollow bucket + Quick-Attach forks, BICS lap-bar interlock, cab door/wiper/LEDs, and 5-layout Dirt Town operator controls. *(Requires `vehicle-framework`; recommends `engine-sounds`.)* |
| **Class-1 Baja 1-Seater Buggy** | [mods/baja-buggy/](mods/baja-buggy/) | Standalone vehicle mod (`baja_buggy.dll` + 43-part `buggy_1seater.qh4m` + 12 spatial SFX WAVs): long-travel double-wishbone/coilover off-road turbo buggy with live `TyreU_0` tyre air-down (`115/85/160 kPa`), dynamic coilover spring compression, gravel drift & turbo flutter SFX, and `utv_turbo_i3` engine audio hookup. *(Requires `vehicle-framework`; recommends `engine-sounds`.)* |
| **Quartz QH-400 Utility Helicopter** | [mods/qh400-helicopter/](mods/qh400-helicopter/) | Standalone flyable utility helicopter plugin (`qh400_heli.dll`, ~200 KiB + original `.qh4m` CAD mesh & 10 synthesized 48 kHz WAVs) with 6-DOF rotor aerodynamics, 40 articulated parts (`57,628+` triangles), Jolt Kinematic compound body + 5 native tow-chain attachment points (4 skid wrap + belly cargo hook), live 5-zone paint & optional bidirectional `"dt.vehicle_framework"` integration, Dirt Town-inspired Dual-Hand / Farm-Sim Mouse / Classic WASD / SDL3 Gamepad controls with full **Settings → Controls → EDIT** (`SHOWING: helicopter`) rebinding, `100%`–`200%` paper HUD, dynamic aviation lamps, native 3-band shading/outlines, and Chase / 360° Pilot Cab cameras. |

## Quick Install (Players)

> **Requirements**: Stock **Dirt Town** Steam Build `27184849` (backwards-compatible with Build `27140130`), plus your own local vendor DLL only if enabling DLSS (`nvngx_dlss.dll`) or FSR (`amd_fidelityfx_upscaler_dx12.dll`) — see [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md). **Windows players do not need Python installed** when using either Windows Portable ZIP.
>
> **Releases**: `v0.5.0-rc3` is the latest pre-release on [Releases](https://github.com/RaresKeY/dirt-town-mods/releases) (and `v0.4.2` is the latest stable release). If upgrading from an earlier desktop loader cache, import the new ZIPs (or clear cached mods under your loader data folder's `mods/`) so older versions do not shadow newer builds.

### All-in-One Bundle (Fastest — Loader + All Current Mods)
1. Download `dirt-town-all-mods-bundle-0.5.0-rc3-b27184849-windows-x64.zip` (~80.2 MiB, Windows, no Python needed) or `dirt-town-all-mods-bundle-0.5.0-rc3-b27184849.zip` (~72.0 MiB, Linux / Steam Deck, Python 3.10+) from [Releases](https://github.com/RaresKeY/dirt-town-mods/releases).
2. Extract the entire archive to a folder **outside** your Steam library (for example `C:\Tools\DirtTownMods`).
3. Run `Start Loader.cmd` (Windows) or `bash 'Start Loader.sh'` (Linux / Steam Deck). Every mod is already pre-loaded under `mods/` — no manual ZIP imports needed.
4. Pick the mods you want active. Conflicting or vendor-DLL mods (`DLSS` vs `FSR`) start unchecked so you can choose one and point to your local vendor DLL if needed, then confirm your Steam `Dirt Town` folder and click **Apply to Steam** (use **Export diagnostics…** anytime for a 100% offline, privacy-scrubbed support ZIP).

### Windows Portable (Loader Only — Pick Individual Mod ZIPs)
1. Download `dirt-town-native-mod-loader-0.5.0-rc3-b27184849-windows-x64.zip` (~8.3 MiB) and whichever standalone plugin ZIPs you want from Releases (or Nexus Mods).
2. Extract the portable Mod Loader to any folder **outside** your Steam library (for example `C:\Tools\DirtTownModLoader`).
3. Double-click `Start Loader.cmd` (uses its bundled isolated Python + `tkinter` runtime).
4. Click **Import Mod ZIP…** for each plugin you want (for example DLSS + Outlines + Resolution Picker + Tow-Chain Optimization).
5. Check every mod you want active simultaneously, confirm your Steam `Dirt Town` folder, provide your local vendor DLL if DLSS or FSR is checked, and click **Apply to Steam**.
   - Installs `version.dll` + enabled `mods/<id>/` + `dt_mods.toml` (any existing third-party `version.dll` is preserved and chainloaded via `dt_chainload_version.dll` unless unchecked). Stock `dirttown.exe` stays 100% untouched.
   - Click **Launch via Steam** (or play normally from Steam).
   - Click **Uninstall (Vanilla)** at any time for clean vanilla.

### Linux / Steam Deck (Proton — Requires Python 3.10+)
1. Download `dirt-town-all-mods-bundle-0.5.0-rc3-b27184849.zip` (all mods included, ~72.0 MiB) or `dirt-town-native-mod-loader-0.5.0-rc3-b27184849.zip` (loader only, ~103 KiB), extract outside Steam, and run `bash 'Start Loader.sh'` (uses `PySide6` if installed or falls back to `tkinter`).
2. Import and apply your selected mods, then click **Launch via Steam**. On Linux, the loader automatically writes `"version"="native,builtin"` to Dirt Town's Proton prefix (`compatdata/5275590/pfx/user.reg`) so no manual Steam Launch Options are required (and cleans it up on **Uninstall (Vanilla)**).
3. Only if you have never launched Dirt Town once yet or use a custom Proton prefix path, either launch Dirt Town once and re-apply or set Steam → **Dirt Town → Properties → Launch Options**:
   ```text
   WINEDLLOVERRIDES="version=n,b" %command%
   ```

### In-game Mod Control

Import the separate **In-game Mod Control** ZIP (`dirt-town-ingame-control-0.4.0-b27184849.zip`, or enable it in the bundle), check its box, and apply from the desktop.
Use **MODS** or **F6** to change the selection in Dirt Town, then click **Apply**.
Changes take effect when Dirt Town restarts. Mods that still need a local vendor DLL
require desktop setup before they can appear in the in-game list.

### CLI Usage (Zero External Dependencies)
```bash
python3 loader/main.py discover
python3 loader/main.py import dirt-town-dlss-dlaa-0.4.2-b27184849.zip
python3 loader/main.py import dirt-town-outlines-0.4.0-b27184849.zip
python3 loader/main.py import dirt-town-resolution-picker-0.4.0-b27184849.zip
python3 loader/main.py import dirt-town-tow-optimization-0.4.0-b27184849.zip
python3 loader/main.py apply --game "/path/to/Dirt Town" \
  --mod dlss --mod outlines --mod resolution-picker --mod tow-optimization \
  --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py export-diagnostics --game "/path/to/Dirt Town"
python3 loader/main.py uninstall --game "/path/to/Dirt Town"
```

## Compatibility & Known Limits

- **Supported Steam builds**: Targets Dirt Town Steam build **27184849** (`dirttown.exe` SHA-256 `7de2c857...`) with full backwards compatibility for Steam build **27140130** (`dirttown.exe` SHA-256 `2c00bcf7...`) across the runtime host, loader, and all 16 mods under `mods/`. On an unknown future game update, `version.dll` safely detects the changed hash, skips plugins that do not declare `allow_unknown_build`, and scans the **Settings → Graphics** tail hook fail-closed. See [Roadmap](ROADMAP.md) for the broader backwards/forwards compatibility TODO.
- **Platform verification**: All 13 simultaneously active mods (`dlss` and `fsr` are mutually exclusive) have been verified together on Linux with Steam Proton (D3D12/VKD3D-Proton, NVIDIA RTX 2080 Ti) using stock `dirttown.exe`. The portable Windows loader passes a Windows GUI smoke test in CI (`windows-latest`). Live D3D12 gameplay testing on native Windows is planned. [Roadmap](ROADMAP.md)
- **Co-op / online**: Tested in single-player and offline simulations; live multi-peer Steam co-op sessions (including 9–16 player tests) remain unverified.

## Building & Verification (Zero Game Files Needed)

```bash
# Run unit tests, freestanding Win64 builds for version.dll + plugins, offset self-tests, and hygiene audit
python3 -m unittest discover -s tests -v

# Verify dual-build hook/patch and struct-offset contracts offline (pass --exe for live EXE verification)
python3 scripts/verify_plugin_offsets.py --self-test

# Build the runtime plugin host (version.dll) directly from clean-room source (requires Clang + LLD + llvm-dlltool)
python3 host/build.py --out dist/version.dll

# Build portable Windows x64 Mod Loader ZIP (hash-verified against vendored/windows-runtime.lock.json)
python3 scripts/build_windows_portable.py --host-dll dist/version.dll --cache-dir .local/win-inputs --fetch --out dist/

# Reproducibly build lightweight Mod Loader ZIP and all plugin ZIPs (requires Clang + LLD + DXC v1.10.2611; add --bundle for all-in-one ZIPs)
python3 scripts/build_release.py --host-dll dist/version.dll --dxc "/path/to/dxc" --out dist/
```

## Writing Compatible Mods

Third-party and future first-party native plugins simply include [sdk/dt_mod_api.h](sdk/dt_mod_api.h), export `uint32_t dt_mod_init(const DtHostApi* api)`, and ship a `mod.json` (schema v2) beside their Win64 DLL. Optional inter-mod service headers ([dt_asset_overlay_api.h](sdk/dt_asset_overlay_api.h), [dt_engine_sounds_api.h](sdk/dt_engine_sounds_api.h), [dt_vehicle_framework_api.h](sdk/dt_vehicle_framework_api.h)) expose overlay, audio, and vehicle-framework APIs via `query_service()`. See [specs/runtime-host.md](specs/runtime-host.md) for the full ABI contract.

## Documentation

- [Specs Index](specs/_readme.md) — architecture, runtime plugin host ABI, loader contract, DLSS & standalone plugin specs
- [Player roadmap](ROADMAP.md)
- [Provenance & AI Disclosure](PROVENANCE.md)
- [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)
