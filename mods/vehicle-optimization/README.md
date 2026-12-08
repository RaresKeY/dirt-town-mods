# Dirt Town Stock Vehicle Optimization (`vehicle_optimization.dll`)

Clean-room native runtime plugin (priority `55`) for **Dirt Town** (Steam App `5275590`, Builds `27184849` & `27140130`) that delivers distance-based multi-LOD rendering, 16-player adaptive LOD scaling, dynamic `.coarse`/`.dtuv` loading, and BC7/RGBA8 baked bevel/AO shading.

## Capabilities

1. **Distance-Based Multi-LOD & Dynamic Load**:
   - Chains `ReadPackOrFile` (`LoadDigm`, `HashMeshForCoarse`, `LoadMachineMesh`) and `ExistsPackOrFile` (`LoadMachineMesh(.coarse)`) to serve optimized `assets/machines/<vehicle>.mesh` and `.coarse` assets—including vehicles that lack a stock `.coarse` in `data.pack`—without modifying `data.pack` or `dirttown.exe`.
   - Dynamically indexes sibling `.dtuv` sidecars on mid-session loads and supports runtime registration via `"dt.vehicle_opt"` v2.
2. **16-Player Dynamic Adaptive LOD Controller**:
   - Uses stack-preserving Win64 x86-64 SEH trampolines on `MeshDraw` (chainable alongside `dlss.dll` / `fsr.dll`) to count active vehicle groups in `World::draws` and tune `coarse_m`, `coarse_far_m`, and `coarse_shadow` across 4 density tiers (`<=4`, `5..10`, `11..16`, `17+` vehicles) with a 2-vehicle deadband and 30-frame hold hysteresis.
   - Supports `Auto (16p Dynamic)`, `Balanced`, `Performance (16p Max)`, and `Stock (LOD0 Only)` modes; toggling `Enabled = Off` live with concatenated multi-LOD meshes loaded immediately forces pristine Stock LOD0 (`color.a == 0xFF`).
3. **Concatenated Multi-LOD & Legacy Companion UV + Tangent Stream (`.dtuv` v1/v2)**:
   - Matches uploaded mesh vertex buffers in `UploadMeshToGPU -> UploadBuffer` by exact `(mesh_vb_bytes, 4 KiB head FNV-1a 64-bit)` without pre-rejecting Stock LOD0 `vertex[0].color.a == 0xFF`, supporting up to `256` catalog entries, `256` active GPU bindings, `248` baked layers, and `1,048,576` vertices per mesh.
   - Uploads companion VBs with zero GPU pipeline stalls and automatically grows the zero-filled dummy fallback VB (from `327,680` up to `1,048,576` verts) as needed.
   - Extends patched `mesh_vs` (slot `1`, locations `3, 4` for standard 5-input and `heavy-shaders` 7-input VS) and `part_vs` (slot `2`, locations `4, 5` for standard 6-input and `heavy-shaders` 8-input VS) pipeline layouts via DXBC `ISG1`/`ISGN` inspection.
4. **BC7 & RGBA8 Baked Bevel / Normal / AO Array (`vehicles_baked.dtbak`, `DTBK` v2 & v1)**:
   - Streams `DTBK` v2 (`BC7_RGBA_UNORM`, 4×4 block-aligned transfer strides) and v1 (`RGBA8_UNORM`) in batched `<= 64 MiB` chunks (zero `SDL_WaitForGPUIdle` stalls for single-chunk atlases), with lazy VRAM allocation (zero atlas VRAM consumed when disabled) and a 1×1×1 neutral `(128, 128, 255, 0)` fallback.
   - Publishes the `"dt.vehicle_opt"` v2 C service ([sdk/dt_vehicle_opt_api.h](../../sdk/dt_vehicle_opt_api.h), backwards-compatible with `materials.dll` and `heavy_shaders.dll`) and priority-independent standalone `+1` shader overrides (passing `mods/materials/` and `mods/heavy-shaders/` through untouched).
5. **Live `MOD SETTINGS` Controls**:
   - Registers **MOD SETTINGS → VEHICLE OPTIMIZATION** (`Enabled`, `LOD Mode`, `Baked Bevels & AO`, plus live vehicle/tier/LOD/atlas telemetry), persisted atomically via Unicode `*W` Win32 file APIs to `<game_dir>/dt_vehicle_opt.toml` and overrideable via `DT_VEHICLE_OPT=on|off` and `DT_VEHICLE_LOD_MODE=auto|balanced|performance|stock`.

## Building

```bash
python3 mods/vehicle-optimization/build.py --out .local/build/vehicle_optimization.dll
```

Produces a freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, `-funwind-tables`, `-Wframe-larger-than=3072`, `/timestamp:0`).
