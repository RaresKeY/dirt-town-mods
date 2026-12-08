# Dirt Town Stock Vehicle Optimization (`vehicle_optimization.dll`)

Clean-room native runtime plugin (priority `55`) for **Dirt Town** (Steam App `5275590`, Builds `27184849` & `27140130`) designed to keep 16-player co-op framerates high when many stock heavy vehicles are active simultaneously.

## Capabilities

1. **Stock Vehicle Mesh & Coarse LOD Redirection**:
   - Chains `ReadPackOrFile` at `LoadDigm`, `HashMeshForCoarse`, and `LoadMachineMesh(.coarse)` to transparently serve optimized `assets/machines/<vehicle>.mesh` and matched `assets/machines/<vehicle>.coarse` files without modifying `data.pack` or `dirttown.exe`.
2. **8-Byte Companion MikkTSpace UV + Tangent Stream (`.dtuv` v1)**:
   - Indexes `*.dtuv` sidecars at startup and matches uploaded mesh vertex buffers in `UploadMeshToGPU -> UploadBuffer` by `layer_id` (`vertex[0].color.a < 32`), exact `mesh_vb_bytes`, and 4 KiB head FNV-1a 64-bit hash.
   - Uploads each matched `.dtuv` (`uint16x2` UV + `int8x4` tangent) into a companion `SDL_GPUBuffer` and automatically maintains a zero-filled 327,680-vertex dummy companion VB so non-optimized meshes, props, and trees never read out of bounds.
   - Extends patched `mesh_vs` (slot `1`, locations `3, 4`) and `part_vs` (slot `2`, locations `4, 5`) graphics pipeline vertex input layouts via DXBC `ISG1`/`ISGN` inspection, binding the companion VB in either pipeline/VB bind order.
3. **Baked Bevel / Normal / AO Array (`vehicles_baked.dtbak`, `DTBK` v1)**:
   - Streams `vehicles_baked.dtbak` layer-by-layer (~21 MiB peak staging RAM) into an `RGBA8_UNORM` `Texture2DArray` with linear/mip/8x anisotropic clamp sampling and a 1×1×1 neutral `(128, 128, 255, 0)` fallback.
   - Publishes the `"dt.vehicle_opt"` v1 service (`DtVehicleOptService`) consumed by `materials.dll` for `+3` space2 sampler vehicle shaders (never bypassed when `Textures = Off`), and also supports standalone baked-only `+1` space2 sampler shaders in `mods/vehicle-optimization/shaders/` when `materials.dll` is absent or vehicle 1K PBR is off.
4. **Live `MOD SETTINGS` Control**:
   - Registers **MOD SETTINGS → VEHICLE OPTIMIZATION** (`Enabled: On / Off`), persisted atomically to `<game_dir>/dt_vehicle_opt.toml` and overrideable via `DT_VEHICLE_OPT=on|off`.

## Building

```bash
python3 mods/vehicle-optimization/build.py --out .local/build/vehicle_optimization.dll
```

Produces a freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, `-funwind-tables`, `-Wframe-larger-than=3072`, `/timestamp:0`).
