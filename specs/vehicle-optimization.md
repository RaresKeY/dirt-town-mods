# Stock Vehicle Optimization Spec (`mods/vehicle-optimization/`)

## 1. Purpose & Clean-Room Ownership

Standalone freestanding Win64 runtime plugin (`vehicle_optimization.dll`, schema v2, priority `55`) targeting Dirt Town Steam App `5275590` Build `27184849` (with backwards compatibility for Build `27140130`). Reduces stock vehicle geometry cost for 16-player co-op while preserving visual edge fidelity through baked tangent-space bevel normals, AO, and curvature delivered via a companion GPU vertex stream and `Texture2DArray`.

## 2. Binary Formats

### `.dtuv` (`DTUV` v1) — Companion MikkTSpace UV + Tangent Stream
- **Header (32 B, packed little-endian `<4sIIIIQI`)**:
  - `0..3`: `magic` = `"DTUV"` (`0x56555444`)
  - `4..7`: `version` = `1`
  - `8..11`: `layer_id` (`0..31`)
  - `12..15`: `vertex_count` (`1..524288`)
  - `16..19`: `mesh_vb_bytes` (`== vertex_count * 28`)
  - `20..27`: `head_fnv64` (FNV-1a 64-bit of first `min(mesh_vb_bytes, 4096)` bytes of the optimized 28-byte vertex buffer; parsed byte-wise to avoid struct padding/alignment issues)
  - `28..31`: `reserved` (`0`)
- **Payload (`vertex_count * 8` B)**: per-vertex `{uint16 u_unorm, uint16 v_unorm, int8 tx, int8 ty, int8 tz, int8 tw}`.
- **Matching**: inside `UploadMeshToGPU -> UploadBuffer(verts)` (`offset == 0 && byte_size >= 28 && byte_size % 28 == 0`), fast-checks `src_ptr[27] < 32` (stock unoptimized meshes store `0xFF`), then matches `(layer_id, mesh_vb_bytes, fnv1a_64(src_ptr, min(byte_size, 4096)))` against the startup `.dtuv` catalog and uploads the companion VB into a 64-entry `mesh_vb -> uv_vb` map. Non-optimized meshes bind a lazily created zero-filled 327,680-vertex (`2,621,440` B) dummy companion VB so no draw ever reads out of bounds.

### `vehicles_baked.dtbak` (`DTBK` v1) — Baked Normal + AO + Bevel `Texture2DArray`
- **Header (32 B, little-endian `<4s7I`)**: `magic = "DTBK"`, `version = 1`, `width`, `height`, `layers` (`1..32`), `mip_levels`, `format = 4` (`SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM`), `reserved`.
- **Payload**: `layers` contiguous mip chains (`for layer in 0..layers-1: for mip in 0..mip_levels-1: max(1, w >> mip) * max(1, h >> mip) * 4` bytes).
- **Upload**: streamed layer-by-layer through a single 1-layer staging `SDL_GPUTransferBuffer` (keeping peak staging memory ~21 MiB for 2048×2048 layers) into `SDL_GPU_TEXTURETYPE_2D_ARRAY` (`RGBA8_UNORM`, `SAMPLER` usage) paired with a `CLAMP_TO_EDGE` linear+mip+8× anisotropic sampler. When `.dtbak` is missing or the mod is disabled, binds a 1×1×1 neutral `(128, 128, 255, 0)` fallback array.

## 3. Pipeline Layout Extension & Service Integration

- **DXBC `ISG1` / `ISGN` Vertex Input Detection (`detect_vs_companion_layout`)**:
  - `mesh_vs` patched: `TEXCOORD0..4` (without `SV_InstanceID`, FLOAT32 on `TEXCOORD3` & `TEXCOORD4`, cleanly excluding stock `skin_vs` / `skin_shadow_vs` whose `TEXCOORD3` is UINT32 joints) → appends VB slot `1` (`pitch = 8`, `VERTEX`) and attributes `location = 3` (`USHORT2_NORM`, offset `0`) and `location = 4` (`BYTE4_NORM`, offset `4`).
  - `part_vs` patched: `TEXCOORD0..5` + `SV_InstanceID` (FLOAT32 on `TEXCOORD4` & `TEXCOORD5`) → appends VB slot `2` (`pitch = 8`, `VERTEX`) and attributes `location = 4` (`USHORT2_NORM`, offset `0`) and `location = 5` (`BYTE4_NORM`, offset `4`).
  - Defense-in-depth rejects extending any pipeline that already declares the target slot or attribute locations.
- **Per-Pass Companion VB Binding**: tracks `(pass, companion_slot, slot0_vb, slot0_offset)` across chained `SDL_BeginGPURenderPass`, `SDL_BindGPUGraphicsPipeline`, `SDL_BindGPUVertexBuffers`, and `SDL_ReleaseGPUBuffer` hooks so companion VBs bind cleanly regardless of pipeline/VB bind order and even when SDL reuses render-pass pointers across passes.
- **Inter-Mod Service `"dt.vehicle_opt"` v1 & `materials.dll` Cooperation**:
  - Publishes `DtVehicleOptService { uint32_t abi_version; uint32_t (*get_baked_binding)(void* device, void** out_tex, void** out_sampler); }`.
  - `mods/materials/` (`materials.dll`, priority `60`) supports both `+2` (1K PBR) and `+3` (1K PBR + baked bevel) space2 fragment samplers, connects to `"dt.vehicle_opt"` v1 in `register_post_init`, binds slot 2 from the service (or its own 1×1×1 neutral `(128, 128, 255, 0)` fallback), and never bypasses slot 2 when `Textures = Off`.
  - When `materials.dll` is not loaded (or its `Vehicles & Props` category is `Off`), `vehicle_optimization.dll` serves standalone baked-only shaders from `mods/vehicle-optimization/shaders/` with `+1` space2 sampler binding.
- **Configuration & UI**: `MOD SETTINGS → VEHICLE OPTIMIZATION` (`Enabled: On / Off`), saved atomically to `<game_dir>/dt_vehicle_opt.toml`, overrideable via `DT_VEHICLE_OPT=on|off`.

## 4. Dual-Build Hook Footprint (Zero `hook_jump` / Zero `patch_bytes`)

| Hook | Type | Build `27184849` | Build `27140130` |
|---|---|---|---|
| `LoadDigm -> ReadPackOrFile` | `hook_call` | `0x78666A -> 0x13431C0` | `0x754BAA -> 0x12D0480` |
| `HashMeshForCoarse -> ReadPackOrFile` | `hook_call` | `0xEA1582 -> 0x13431C0` | `0xE4B7C2 -> 0x12D0480` |
| `LoadMachineMesh -> ReadPackOrFile(.coarse)` | `hook_call` | `0xEF9E5A -> 0x13431C0` | `0xEA1E1A -> 0x12D0480` |
| `UploadMeshToGPU -> UploadBuffer(verts)` | `hook_call` | `0xBF6AEE -> 0x13563C0` | `0xBB0F6E -> 0x12E3580` |
| `ReadShader` (standalone shaders) | `hook_call` (×2, chained) | `0x1358117`, `0x135824D -> 0x13577C0` | `0x12E5137`, `0x12E525D -> 0x12E47E0` |
| SDL3 GPU thunks (9 chained hooks) | `hook_sdl_thunk` | `td=0x73200, sd=0x780E0` | `td=0x0, sd=0x0` |

## 5. Verification

- Freestanding Win64 builds (`mods/vehicle-optimization/build.py` and `mods/materials/build.py`) with `-Wall -Wextra -Werror`, `-funwind-tables`, `-Wframe-larger-than=3072`, `/timestamp:0`, `kernel32.dll`-only imports, and `dt_mod_init`-only export.
- Host ASan+UBSan unit test suite (`mods/vehicle-optimization/tests/test_vehicle_opt.cpp`) covering `.dtuv`/`.dtbak` parsing, FNV-1a 64-bit matching, path routing, DXBC `ISG1`/`ISGN`/`PSV0` parsing (including `skin_vs` false-positive exclusion), vertex input extension, dual-order pass binding, and `HandleMap<64>` stress testing.
- Offline PE RVA verification against Build `27184849` `dirttown.exe` confirming exact `E8` opcodes, rel32 targets, SDL3 dynapi thunk slots, and zero collisions with all existing plugins.
