# Dirt Town Mods

Clean-room native runtime plugin host, desktop mod loader, and independent native plugin mods for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Stock `dirttown.exe` is **never modified on disk**. A lightweight `version.dll` runtime plugin host loads any number of independent `mods/<id>/*.dll` plugins simultaneously at startup, and the loader + plugins are **100% offline** (zero network requests, zero auto-downloads). No copyrighted game files, recovered assets, or third-party vendor DLLs are distributed in this repository or its release archives.

## Included in v0.3.1

| Component | Directory | Description |
|---|---|---|
| **Runtime Plugin Host & SDK** | [host/](host/), [sdk/](sdk/) | Clean-room freestanding Win64 `version.dll` (~31 KiB, `kernel32.dll` import only) with `DtHostApi` v1: SHA-256 build guard, ASLR-safe chainable `hook_call` (`E8` CALL + `E9` tail-JMP) & `hook_sdl_thunk`, conflict-checked `hook_jump`, composable **Settings → Graphics** row registration, `mods/<id>/mod.json` discovery, `dt_mods.toml`, and `dt_mod_loader.log`. |
| **Dirt Town Native Mod Loader** | [loader/](loader/) | Cross-platform desktop GUI (PySide6 or bundled Python `tkinter`) and stdlib CLI for Windows & Linux Steam installations: imports standalone mod ZIPs, verifies stock build `27140130`, lets you enable multiple mods simultaneously with checkboxes (plus mutual-exclusion conflict guards), deploys `version.dll` + `mods/<id>/` + `dt_mods.toml` without touching `dirttown.exe`, and uninstalls cleanly to vanilla. |
| **Dirt Town DLSS & DLAA** | [mods/dlss/](mods/dlss/) | Standalone native D3D12 NVIDIA DLSS & DLAA plugin (`dlss.dll`, ~58 KiB) with camera, rigid mesh, and avatar motion vectors, rigid Halton jitter fix, `MAILBOX + 3` swapchain fix, and persistent Graphics controls. *(Exclusive with FSR; requires local `nvngx_dlss.dll`.)* |
| **Dirt Town Temporal FSR** | [mods/fsr/](mods/fsr/) | Standalone native D3D12 AMD FidelityFX FSR plugin (`fsr.dll`, ~56 KiB) with the same motion-vector pipeline, Halton jitter fix, swapchain fix, and Graphics controls for AMD, Intel, and NVIDIA GPUs. *(Exclusive with DLSS; requires local `amd_fidelityfx_upscaler_dx12.dll`.)* |
| **In-game Mod Control** | [mods/ingame-control/](mods/ingame-control/) | Optional standalone plugin. The title-screen **MODS** button and **F6** open a list of installed mods with a checkbox for each. Apply changes before restarting Dirt Town. |
| **Dirt Town Outline Toggle** | [mods/outlines/](mods/outlines/) | Standalone plugin (`outlines.dll`, ~8 KiB) adding a live **Settings → Graphics → Outlines** (`On`/`Off`) toggle persisted to `settings.outlines.toml` while preserving hover rings & 3D aim dot. |
| **Dirt Town Resolution Picker** | [mods/resolution-picker/](mods/resolution-picker/) | Standalone plugin (`resolution_picker.dll`, ~12 KiB) adding a **Settings → Graphics → Resolution** dropdown supporting fullscreen display modes (`settings.fullscreen.dat`) and centered windowed presets. |
| **Dirt Town Tow-Chain Optimization** | [mods/tow-optimization/](mods/tow-optimization/) | Standalone AVX2+FMA physics optimization plugin (`tow_optimization.dll`, ~134 KiB): native `BuildBase`/`SolveActiveSet` + prefix-chunked Schur/SYRK solver, O(1) triangle + cached wrap solver, analytic vehicle contacts + GJK cache, zero-alloc sort, adaptive build gate, and 40-step vehicle velocity early-skip (auto-skips safely on pre-AVX2 CPUs). *(Second optimization for co-op tow chains.)* |
| **Dirt Town Core & Multiplayer Optimizations** | [mods/core-mp-optimizations/](mods/core-mp-optimizations/) | Standalone non-chain core & multiplayer optimization plugin (`core_mp_optimizations.dll`, ~7 KiB): hoisted broadcast/relay dispatch with 16-bit P2P suppression bridge, Steam send-rate (`4–16 MB/s`) and `4 MiB` send-buffer scaling, 1 Hz Steam `GetConnectionInfo` cadence limiter, and single-allocation pre-reserved save and hot network packet buffers. *(Required by 16-Player Co-op; pair with Tow-Chain Optimization as the second optimization.)* |
| **Dirt Town 16-Player Co-op** | [mods/sixteen-player-coop/](mods/sixteen-player-coop/) | Standalone multiplayer cap expansion plugin (`sixteen_player_coop.dll`, ~11 KiB) raising Dirt Town co-op from 4 (stock) / 8 (internal fixed-array ceiling) to **16 players** via side tables across avatars, SteamIDs, roster RB-trees, hold pairs, replay windows, remote bed grain mass, and 16-bit P2P masks. *(Requires `core-mp-optimizations`; recommends `tow-optimization` as the second optimization.)* |
| **Quartz QH-400 Utility Helicopter** | [mods/qh400-helicopter/](mods/qh400-helicopter/) | Standalone flyable utility helicopter plugin (`qh400_heli.dll`, ~97 KiB + original CAD mesh & 48 kHz synthesized WAV bank) with 6-DOF rotor aerodynamics, Dirt Town-inspired Dual-Hand / Farm-Sim Mouse / Classic WASD / SDL3 Gamepad controls, 30 articulated parts, dynamic aviation lamps, native HDR/outline integration, and Chase/Pilot Cab cameras. |
| **Dirt Town Material & Shader Runtime** | [mods/material-runtime/](mods/material-runtime/) | Standalone SDL3 GPU shader-override and 1K `materials.dtmat` Texture2DArray atlas streaming plugin (`material_runtime.dll`, ~39 KiB) with instant **Settings → Graphics → Textures (`On`/`Off`)** toggle and live frame-boundary **Materials** pack switching. *(Required by the three shader/material packs below.)* |
| **Dirt Town 1K Combined PBR Materials** | [mods/materials-combined/](mods/materials-combined/) | Full 20-surface 1K PBR overhaul across 25 shaders (`DTDP0001` `.dxilpatch` deltas + 20-layer 1K mipmapped GPU atlas): hex anti-tiled terrain/earth/gravel/grass/shale/rock, clean 1K vehicle enamel/steel/rubber, bark & foliage, and motion-locked soil clod/grain particles. *(Requires `material-runtime`.)* |
| **Dirt Town 1K Vehicles, Foliage & Particles** | [mods/textures-atlas/](mods/textures-atlas/) | 15-shader 1K PBR pack + 20-layer 1K GPU atlas covering vehicles, foliage, bark, logs, grass, and particles without changing stock ground shaders (pairs with Procedural Surface Shaders or runs standalone). *(Requires `material-runtime`.)* |
| **Dirt Town Procedural Surface Shaders** | [mods/surface-shaders/](mods/surface-shaders/) | 7 pure-HLSL procedural ground/terrain/rock/earth shaders with zero texture atlas overhead and zero AI-generated media. *(Requires `material-runtime`.)* |

## Quick Install (Players)

> **Requirements**: Stock **Dirt Town** Steam Build `27140130`, plus your own local vendor DLL only if enabling DLSS (`nvngx_dlss.dll`) or FSR (`amd_fidelityfx_upscaler_dx12.dll`) — see [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md). **Windows players do not need Python installed** when using the Portable Windows ZIP.

### Windows Portable (Recommended — No Python Needed)
1. Download `dirt-town-native-mod-loader-0.3.1-b27140130-windows-x64.zip` and whichever standalone plugin ZIPs you want from Releases (or Nexus Mods).
2. Extract the portable Mod Loader to any folder **outside** your Steam library (for example `C:\Tools\DirtTownModLoader`).
3. Double-click `Start Loader.cmd` (uses its bundled isolated Python + `tkinter` runtime).
4. Click **Import Mod ZIP…** for each plugin you want (for example DLSS + Outlines + Resolution Picker + Tow-Chain Optimization).
5. Check every mod you want active simultaneously, confirm your Steam `Dirt Town` folder, provide your local vendor DLL if DLSS or FSR is checked, and click **Apply to Steam**.
   - Installs `version.dll` + enabled `mods/<id>/` + `dt_mods.toml`. Stock `dirttown.exe` stays 100% untouched.
   - Click **Launch via Steam** (or play normally from Steam).
   - Click **Uninstall (Vanilla)** at any time for clean vanilla.

### Linux / Steam Deck (Proton — Requires Python 3.10+)
1. Download `dirt-town-native-mod-loader-0.3.1-b27140130.zip` (~52 KiB), extract outside Steam, and run `bash 'Start Loader.sh'` (uses `PySide6` if installed or falls back to `tkinter`).
2. Import and apply your selected mods.
3. In Steam → **Dirt Town → Properties → Launch Options**, set once:
   ```text
   WINEDLLOVERRIDES="version=n,b" %command%
   ```

### In-game Mod Control

Import the separate **In-game Mod Control** ZIP, check its box, and apply from the desktop.
Use **MODS** or **F6** to change the selection in Dirt Town, then click **Apply**.
Changes take effect when Dirt Town restarts. Mods that still need a local vendor DLL
require desktop setup before they can appear in the in-game list.

### CLI Usage (Zero External Dependencies)
```bash
python3 loader/main.py discover
python3 loader/main.py import dirt-town-dlss-dlaa-0.3.0-b27140130.zip
python3 loader/main.py import dirt-town-outlines-0.3.0-b27140130.zip
python3 loader/main.py import dirt-town-resolution-picker-0.3.0-b27140130.zip
python3 loader/main.py import dirt-town-tow-optimization-0.3.0-b27140130.zip
python3 loader/main.py apply --game "/path/to/Dirt Town" \
  --mod dlss --mod outlines --mod resolution-picker --mod tow-optimization \
  --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py uninstall --game "/path/to/Dirt Town"
```

## Compatibility & Known Limits

- **Pinned Steam build**: Targets Dirt Town Steam build **27140130** (`dirttown.exe` SHA-256 `2c00bcf7...`). On a future game update, `version.dll` safely detects the changed hash and skips incompatible plugins instead of crashing.
- **Platform verification**: Multiple plug-ins have been tested together on Linux with Steam Proton and an NVIDIA RTX 2080 Ti using stock `dirttown.exe`. The portable loader passes a Windows GUI smoke test in CI. Live D3D12 testing on native Windows is planned. [Roadmap](ROADMAP.md)
- **Co-op / online**: Tested in single-player; online co-op behavior with native hooks is unverified.

## Building & Verification (Zero Game Files Needed)

```bash
# Run unit tests, freestanding Win64 builds for version.dll + all plugins, and hygiene audit
python3 -m unittest discover -s tests -v

# Build the runtime plugin host (version.dll) directly from clean-room source (requires Clang + LLD + llvm-dlltool)
python3 host/build.py --out dist/version.dll

# Build portable Windows x64 Mod Loader ZIP (hash-verified against vendored/windows-runtime.lock.json)
python3 scripts/build_windows_portable.py --host-dll dist/version.dll --cache-dir .local/win-inputs --fetch --out dist/

# Reproducibly build lightweight Mod Loader ZIP and all plugin ZIPs (requires Clang + LLD + DXC v1.10.2611)
python3 scripts/build_release.py --host-dll dist/version.dll --dxc "/path/to/dxc" --out dist/
```

## Writing Compatible Mods

Third-party and future first-party native plugins simply include [sdk/dt_mod_api.h](sdk/dt_mod_api.h), export `uint32_t dt_mod_init(const DtHostApi* api)`, and ship a `mod.json` (schema v2) beside their Win64 DLL. See [specs/runtime-host.md](specs/runtime-host.md) for the full ABI contract.

## Documentation

- [Specs Index](specs/_readme.md) — architecture, runtime plugin host ABI, loader contract, DLSS & standalone plugin specs
- [Player roadmap](ROADMAP.md)
- [Provenance & AI Disclosure](PROVENANCE.md)
- [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)
