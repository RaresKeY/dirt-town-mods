# Dirt Town Stock Vehicle Optimization (`vehicle_optimization.dll`)

Clean-room native runtime plugin (priority `55`) for **Dirt Town** (Steam App `5275590`, Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`) that delivers 16-player adaptive LOD scaling on stock `.coarse` meshes out of the box, plus optional multi-LOD `.mesh`/`.coarse`/`.dtuv` streaming and BC7/RGBA8 baked bevel/AO shading when local asset packs are installed.

## Out-of-the-Box vs Optional Local Assets

- **Works out of the box (DLL only, zero extra files)**:
  - **16-Player Dynamic Adaptive LOD Controller** on the game's stock `.coarse` meshes: counts active vehicle groups in `World::draws` once per main frame and tunes `coarse_m`, `coarse_far_m`, and `coarse_shadow` across 4 density tiers (`<=4`, `5..10`, `11..16`, `17+` vehicles) with a 2-vehicle downgrade deadband and 30-frame hold hysteresis.
  - **Live `MOD SETTINGS -> VEHICLE OPTIMIZATION`** controls (`Enabled`, `LOD Mode`, `Baked Bevels & AO`, live vehicle/tier/LOD/atlas telemetry) persisted atomically to `<game_dir>/dt_vehicle_opt.toml` (overrideable via `DT_VEHICLE_OPT=on|off` and `DT_VEHICLE_LOD_MODE=auto|balanced|performance|stock`).
  - **Cab-Mirror Stock-LOD0 Safeguard** and neutral `1x1x1` `(128, 128, 255, 0)` baked-atlas fallback via the `"dt.vehicle_opt"` v2 service ([sdk/dt_vehicle_opt_api.h](../../sdk/dt_vehicle_opt_api.h)).
- **Activated automatically when optional local assets are present** (`assets/machines/<vehicle>.mesh`, `.coarse`, `.dtuv`, `assets/vehicles_baked.dtbak`, and/or standalone `shaders/*.dxil` — not committed in this source repository):
  - **Concatenated Multi-LOD Mesh & Dynamic `.coarse`/`.dtuv` Loading**: chains `ReadPackOrFile` and `ExistsPackOrFile` to serve local optimized vehicle meshes without modifying `data.pack`, matching uploaded vertex buffers by `(mesh_vb_bytes, 4 KiB head FNV-1a 64-bit)` (supporting both Stock LOD0 `color.a == 0xFF` headers and legacy v1 `.dtuv` files) and streaming companion UV+tangent VBs with zero GPU stalls.
  - **BC7 & RGBA8 Baked Bevel / Normal / AO Array (`vehicles_baked.dtbak`, `DTBK` v2 & v1)**: streams in `<= 64 MiB` chunks with 4×4 block-aligned BC7 strides and lazy VRAM allocation (zero atlas VRAM when disabled).

## Capabilities

1. **16-Player Dynamic Adaptive LOD & Cab-Mirror Safeguard**:
   - Uses stack-preserving Win64 x86-64 SEH trampolines on all three `MeshDraw` sites (shadow, main, and cab-mirror; chainable alongside `dlss.dll` / `fsr.dll`).
   - Detects shadow vs main pass via both call-site identity and the `is_shadow` stack argument (excluding mirror passes) so adaptive LOD sampling never stalls even when chained with other `MeshDraw` hooks.
   - Supports `Auto (16p Dynamic)`, `Balanced`, `Performance (16p Max)`, and `Stock (LOD0 Only)` modes. When `Enabled = Off` or `LOD Mode = Stock (LOD0 Only)` with concatenated multi-LOD meshes loaded, forces pristine Stock LOD0 in both the main view (`coarse_m = 10000 m`) and cab mirrors (temporarily guarding `Renderer::debug_flags` bit 19 around the mirror `MeshDraw` call).
2. **Optional Multi-LOD Mesh & Companion UV + Tangent Stream (`.dtuv` v1/v2)**:
   - Supports up to `256` catalog entries, `256` active GPU bindings (with clean `HandleMap::remove` eviction on `SDL_ReleaseGPUBuffer`), `248` baked layers, and `1,048,576` vertices per mesh, with an auto-growing zero-filled dummy fallback VB (`327,680` up to `1,048,576` verts).
   - Extends patched `mesh_vs` (slot `1`, locations `3, 4` for standard 5-input and `heavy-shaders` 7-input VS) and `part_vs` (slot `2`, locations `4, 5` for standard 6-input and `heavy-shaders` 8-input VS) pipeline layouts via DXBC `ISG1`/`ISGN` inspection, preserving and restoring game slot-1 `mesh_prims` across pipeline switches.
3. **Optional BC7 & RGBA8 Baked Bevel / AO Atlas (`vehicles_baked.dtbak`) & Service `"dt.vehicle_opt"` v2**:
   - Publishes `"dt.vehicle_opt"` v2 (backwards-compatible with `materials.dll` and `heavy_shaders.dll`) and priority-independent standalone `+1` shader overrides (passing `mods/materials/` and `mods/heavy-shaders/` through untouched).

## Building

```bash
python3 mods/vehicle-optimization/build.py --out .local/build/vehicle_optimization.dll
```

Works both from this repository and from a standalone extracted release ZIP (automatically locating headers in `mods/vehicle-optimization/sdk` or `<repo>/sdk`). Produces a freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, `-funwind-tables`, `-fno-threadsafe-statics`, `-Wframe-larger-than=3072`, `/subsystem:windows`, `/opt:ref`, `/opt:icf`, `/timestamp:0`).
