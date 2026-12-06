# Roadmap & TODO

## Core Rule: Keep Mods Separate

- [ ] **Enforce strict per-mod separation (ongoing)**: Every mod lives in its own directory (`mods/<slug>/`) with its own `mod.json` (schema v2), build script, standalone installer, docs, and independent release ZIP / Nexus page.
- [ ] **Never bundle gameplay/visual mods inside the Mod Loader archive or into combined monolith DLLs**: The Mod Loader distributes only loader code, the `version.dll` runtime host, `sdk/dt_mod_api.h`, and stock verification metadata.

## Completed Batches

- [x] **Batch 1 (`v0.2.0`) — Runtime Plugin Host (`version.dll`, `DtHostApi` v1) + Standalone `dlss.dll`**:
  - Zero on-disk modification of `dirttown.exe`, chainable hooks, composable Graphics UI rows, portable Windows CPython + `tkinter` loader, 100% offline verification.
- [x] **Batch 2 (`v0.3.0`) — First Multi-Mod Expansion + Conflict Guards**:
  - `mods/outlines/` — live **Settings → Graphics → Outlines** (`On`/`Off`) toggle (`outlines.dll`).
  - `mods/resolution-picker/` — **Settings → Graphics → Resolution** fullscreen + windowed selector (`resolution_picker.dll`).
  - `mods/tow-optimization/` — reworked AVX2+FMA tow-chain linear solver, wrap solver, contact/pipeline & scratch reuse with CPUID safety guard (`tow_optimization.dll`).
  - `mods/fsr/` — standalone native D3D12 AMD FidelityFX FSR plugin (`fsr.dll`) with mutual-exclusion `conflicts` support in `mod.json` and the desktop/CLI loader.
  - Extended `version.dll` `hook_call` to support both `0xE8` CALL and `0xE9` tail-JMP sites chainably.

## Pre-Public / Verification Backlog

- [ ] **Windows live game verification (Bottles / native Windows 11)**:
  - Portable Windows ZIP (`dirt-town-native-mod-loader-0.3.0-b27140130-windows-x64.zip`) is built and GUI smoke-tested on GitHub Actions `windows-latest` with no host Python on `PATH`.
  - Still verify live Steam registry discovery (`HKCU\Software\Valve\Steam`), `version.dll` proxy loading, and multi-plugin D3D12 rendering on a real Windows / Bottles GPU host.
- [ ] **License selection**: Choose and commit an explicit `LICENSE` file.
- [ ] **Per-mod Nexus screenshots & banners**: Capture clean screenshots for Outlines (on/off comparison), Resolution Picker, Tow-Chain Optimization, and FSR as each Nexus page is published.
- [ ] **Optional PySide6 Qt portable variant or signed launcher EXE**: Evaluate later only if needed (current portable Windows build uses ComfyUI-style `Start Loader.cmd` + bundled CPython `tkinter` with zero LGPLv3 and zero unsigned custom EXEs).

## Upcoming Batches (Prepared for Next Expansion)

Each future mod will land in its own independent `mods/<slug>/` directory and release ZIP:

### Batch 3 — Multiplayer & In-Game Runtime Infrastructure
- [ ] **`mods/eight-player-host/` — 8-Player Co-op Host Limit**:
  - Clean 3-byte `patch_bytes` plugin raising host admission cap from 4 → 8 players (`0xB5318E`, `0xB54E83`, `0xB54EA0`).
  - **Gate before public release**: Verify in a live multi-peer Steam co-op session (currently static-verified only).
- [ ] **`mods/material-runtime/` — In-Game `[MODS]` / `F6` Overlay + `materials.dtmat` GPU Atlas Runtime**:
  - Port the freestanding in-game `[MODS]` title-bar button, `F6` clipboard modal, live **Settings → Graphics → Textures** (`On`/`Off`) toggle, shader-path redirection (`mods/<id>/shaders/*.dxil`), and `SDL_GPU` 256×256 `Texture2DArray` (`materials.dtmat`) uploader/binder onto `DtHostApi` v1 so its `SDL_GPU` hooks chain cleanly with `dlss.dll` / `fsr.dll`.
- [ ] **Loader `.dxilpatch` Local Shader Delta Engine**:
  - Add clean-room binary delta patching in `loader/` for stock `shaders/*.dxil` files so visual shader/material packs never redistribute copyrighted stock DXIL bytecode and install in one click on Windows without requiring players to install DXC or compilers.

### Batch 4 — Visual Shader & Material Packs (Separate Nexus Pages)
- [ ] **`mods/surface-shaders/` — Procedural Surface Shaders (7 world shaders)**:
  - Footprint-filtered world-space detail across terrain, sheet, culvert, grain, clod, and rock passes via local `.dxilpatch` deltas. Zero AI art / media.
- [ ] **`mods/textures-atlas/` — 16-Surface PBR Material & Texture Atlas Pack (13–20 shaders + 256×256 `materials.dtmat`)**:
  - Full-resolution 256×256 mipmapped GPU `Texture2DArray` detail across all 16 surfaces (requires `mods/material-runtime/` + `.dxilpatch` loader support).
  - **Nexus rule**: Ship on its own separate Nexus page with the **AI Media** disclosure checked (keeping Mod Loader, DLSS, FSR, Outlines, Resolution, Tow, 8-Player, and Surface Shaders completely free of AI media).
