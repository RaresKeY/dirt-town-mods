# Stock Vehicle Optimization Spec (`mods/vehicle-optimization/`)

## 1. Purpose & Clean-Room Ownership

Standalone freestanding Win64 runtime plugin (`vehicle_optimization.dll`, schema v2, priority `55`) for Dirt Town Steam App `5275590` on Staging builds `27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801` and `27267753`, Public builds `27535554`, `27366926` and `27184849`, and Legacy build `27140130`, plus public C ABI header [dt_vehicle_opt_api.h](../sdk/dt_vehicle_opt_api.h) (`"dt.vehicle_opt"` v2, strictly backwards-compatible with v1).

Provides 16-player density-adaptive LOD scaling on stock `.coarse` meshes and cab-mirror Stock-LOD0 safeguards out of the box, plus optional local Multi-LOD `.mesh`/`.coarse`/`.dtuv` streaming and baked tangent-space bevel normals/AO delivered through an auto-growing companion GPU vertex stream and a BC7/RGBA8 `Texture2DArray` (`vehicles_baked.dtbak`) when local assets are installed.

On Public 27535554, version 0.2.8 uses the same translation routine as Outline Toggle for both On and Off selectors. The offline verifier checks that plugins use a common translation routine within each build. In Mod Settings, check both labels and switch Enabled off and back on. Confirm the choice against the live status line and the saved setting.

## 2. Binary Formats

### Concatenated Multi-LOD Mesh & `.dtuv` (`DTUV` v1 / v2)
- **Concatenated Multi-LOD VB layout**: optimized `.mesh` + `.coarse` + `.dtuv` pack `[Stock LOD0 (color.a = 0xFF, has_bake = 0) | Baked LOD1 (color.a = layer_id) | Baked LOD2 (color.a = layer_id)]` per primitive, with one zero-area degenerate triangle in LOD0 so stock `LoadCoarse` and `UploadMeshToGPU` single-prim `part_vs` ownership work natively.
- **`.dtuv` Header (32 B, packed little-endian `<4sIIIIQI`)**:
  - `0..3`: `magic` = `"DTUV"` (`0x56555444`)
  - `4..7`: `version` = `1` or `2`
  - `8..11`: `layer_id` (`0..247`; values `248..255` including `0xFF` are reserved for stock unbaked vertices)
  - `12..15`: `vertex_count` (`1..1048576`)
  - `16..19`: `mesh_vb_bytes` (`== vertex_count * 28`)
  - `20..27`: `head_fnv64` (FNV-1a 64-bit of first `min(mesh_vb_bytes, 4096)` bytes of the 28-byte vertex buffer; parsed byte-wise)
  - `28..31`: `reserved` (`0`)
- **Payload (`vertex_count * 8` B)**: per-vertex `{uint16 u_unorm, uint16 v_unorm, int8 tx, int8 ty, int8 tz, int8 tw}`.
- **Matching & Dynamic Load**:
  - Startup scans up to `256` `.dtuv` sidecars; mid-session `.mesh` redirects also lazily index sibling `<stem>.dtuv` files before GPU upload, and external mods can register `.dtuv` files or caller-owned UV VBs at runtime through `"dt.vehicle_opt"` v2.
  - Inside `UploadMeshToGPU -> UploadBuffer(verts)`, `catalog_match_vb` matches by exact `(mesh_vb_bytes, head_fnv64)` without pre-rejecting `src_ptr[27] >= 32`, supporting both concatenated multi-LOD VBs (where vertex 0 is Stock LOD0 with `color.a == 0xFF`) and legacy v1 LOD0-replaced `.dtuv` files. Checking `mesh_vb_bytes` first avoids hashing non-matching prop/terrain VBs.
  - Matched `.dtuv` VBs upload without calling `SDL_WaitForGPUIdle` (relying on SDL3 deferred transfer-buffer release after submit) into a `256`-entry `mesh_vb -> uv_vb` table with explicit ownership tracking.
  - **Auto-growing `dummy_uv_vb`**: starts at `327,680` zero-filled vertices and grows in `65,536`-vertex increments up to `1,048,576` vertices whenever a larger mesh uploads, preventing out-of-bounds reads on fallback or disabled renders.

### `vehicles_baked.dtbak` (`DTBK` v1 RGBA8 & v2 BC7)
- **Header (32 B, little-endian `<4s7I`)**: `magic = "DTBK"`, `version`, `width`, `height`, `layers` (`1..248`), `mip_levels`, `format`, `reserved`:
  - `version = 1`, `format = 4` (`SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM`): `mw * mh * 4` B/mip.
  - `version = 2`, `format = 18` (`SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM`): `((max(1,mw)+3)/4) * ((max(1,mh)+3)/4) * 16` B/mip; base `width`/`height` must be multiples of 4, and `SDL_GPUTextureTransferInfo` strides align `pixels_per_row`/`rows_per_layer` to 4-texel block boundaries while passing logical `mw x mh` in `SDL_GPUTextureRegion`.
- **Batched Zero-Stall Upload, Quality-Tiered Samplers & Lazy VRAM**:
  - Streams layers in chunks up to a `64 MiB` staging budget (`<= 64 MiB` atlases upload in 1 command buffer with **zero** `SDL_WaitForGPUIdle` calls; larger atlases wait only between chunks).
  - Pre-creates 4 clamp-linear anisotropy samplers (`2× / 4× / 8× / 16×`) for `vehicles_baked.dtbak` indexed live by `Renderer::quality_preset` (`lod_ctrl.last_quality_preset`) in both `"dt.vehicle_opt"` `get_baked_binding` and standalone `bind_pipeline_hook`.
  - Never uploaded when disabled (`enabled = false` or `baked_bevels = false`); toggling either On live schedules lazy upload safely at the next `SDL_BeginGPURenderPass` boundary (outside any render pass).

## 3. 16-Player Adaptive LOD Controller & Cab-Mirror Safeguard

- Chainable x64 SEH-annotated trampolines (`src/lod_trampoline.S`) wrap the shadow and main `MeshDraw` call sites while preserving all volatile registers (`RAX, RCX, RDX, R8..R11, XMM0..XMM5`) and leaving caller stack arguments (`0x20..0x48(%rsp)`) untouched for downstream hooks (`dlss.dll`, `fsr.dll`, stock `MeshDraw`). Both `site_index` and the `is_shadow` stack argument (`0x30(%rsp)` at the call site) plus `Renderer::is_mirror_pass` (`+0xB60` on `27184849` / `+0xB20` on `27140130`) determine main-pass sampling, preventing stalls even if an upstream hook merges sites.
- A third SEH-annotated wrapping trampoline (`dt_vopt_mesh_draw_mirror`) hooks the cab-mirror `MeshDraw` call site (`0xC11F95` on `27184849`, `0xBCC685` on `27140130`, gated on non-zero RVA). Because stock `MeshDraw` bypasses `coarse_m`/`coarse_far_m` when `is_mirror_pass != 0`, `dt_vopt_mirror_pre`/`dt_vopt_mirror_post` temporarily set and restore `Renderer::debug_flags` bit 19 (`+0x8CF0` / `+0x8C90`, Force LOD0) whenever `Enabled = Off` or `LOD Mode = Stock (LOD0 Only)` with concatenated multi-LOD mod meshes loaded, preserving any caller-set bit 19.
- Reads `World::draws` (`DrawRec` stride `0x120`, `type == 3` at `+0x6C`, unique non-zero `group_id` at `+0x98`, capped at `16,384` records using a 512 B stack bitset) once per main frame and updates `Renderer` fields `coarse_m[4]` (`+0x614`), `coarse_far_m[4]` (`+0x624`), and `coarse_shadow[4]` (`+0x634`) for all 4 quality presets (`quality_preset` at `+0x870`).
- **LOD Modes**:
  - `Auto (16p Dynamic)` (default): 4 vehicle-density tiers (`<= 4`, `5..10`, `11..16`, `17+` active vehicles) with a 2-vehicle downgrade deadband (`[3..4]`, `[9..10]`, `[15..16]`) and `30`-frame dwell/hold hysteresis so LODs never oscillate as vehicles enter or leave the scene. Tier 0 (`<= 4` vehicles, solo / light play) preserves 100% stock far distances (`80 / 120 / 160 / 240 m`) and Ultra shadow `LOD1` (`{2, 2, 2, 1}`), while Tiers 1–3 (`45..130 m`, `24..52 m`, `16..28 m`) scale smoothly for co-op and 16-player fleets.
  - `Balanced`: fixed quality-scaled distances (`4.5/6/8/10 m` LOD1, `38/50/65/80 m` LOD2, shadow `2`).
  - `Performance (16p Max)`: fixed aggressive distances (`3.5/4/4.5/5 m` LOD1, `16/22/26/30 m` LOD2, shadow `2`).
  - `Stock (LOD0 Only)` / `Enabled = Off`: restores captured stock distances when vanilla meshes are loaded, or forces Stock LOD0 (`coarse_m = 10000 m`, `coarse_far_m = 20000 m`, `coarse_shadow = 0`, plus cab-mirror bit-19 guard) when concatenated multi-LOD mod meshes are resident so toggling Off live immediately renders pristine Stock LOD0 in both main and mirror passes.

## 4. Pipeline Extension, Service `"dt.vehicle_opt"` v2 & UI

- **DXBC `ISG1` / `ISGN` Vertex Input Detection & Slot-1 Save/Restore**: extends patched `mesh_vs` (slot `1`, locations `3, 4` for both standard 5-input `TEXCOORD0..4` and `heavy-shaders` combined 7-input `TEXCOORD0..6`) and `part_vs` (slot `2`, locations `4, 5` for both standard 6-input `TEXCOORD0..5` and `heavy-shaders` combined 8-input `TEXCOORD0..7`, with `SV_InstanceID`) while excluding stock `skin_vs` / `skin_shadow_vs` (UINT32 joints on `TEXCOORD3`). Because `MeshDraw` caches `part_vs` slot-1 (`mesh_prims`) across pipeline switches, `PassBindTracker` saves game slot-1 bindings and automatically restores `slot1_vb` whenever leaving `mesh_vs` (`companion_slot != 1`) after a slot-1 companion bind (clearing cached state on pass begin or `SDL_ReleaseGPUBuffer`).
- **Priority-Independent `ReadShader` Chaining & Auto-Only Scan**: passes through any shader path already routed into `mods/` or `dt_mods/` (`materials`, `heavy-shaders`, `visual-overhaul`, or third-party external shader packs) so combined vehicle shaders are never overwritten with standalone `+1` shaders regardless of load/priority order or chainload directory isolation. Skips the per-frame `World::draws` vehicle-count scan whenever `enabled == 0` or `lod_mode != Auto`.
- **Inter-Mod Service `"dt.vehicle_opt"` v2** ([dt_vehicle_opt_api.h](../sdk/dt_vehicle_opt_api.h)):
  - Keeps `abi_version` at offset `0` (`2u`) and `get_baked_binding` at offset `8` for zero-change v1 compatibility with `materials.dll` and `heavy_shaders.dll`.
  - Adds `struct_size`, `register_dynamic_uv`, `unregister_dynamic_uv`, `get_lod_distances`, and `get_lod_stats` for `vehicle-framework` and custom vehicle mods.
- **Configuration & UI**: `MOD SETTINGS → VEHICLE OPTIMIZATION` exposes `Enabled`, `LOD Mode`, `Baked Bevels & AO`, and a compact single-line telemetry status row (`Vehicles: N | T<tier> | L1: Xm L2: Ym | BC7/RGBA8/Off`, `< 44` chars, non-wrapping). Saved atomically via UTF-16 Win32 `*W` APIs to `<game_dir>/dt_vehicle_opt.toml` (backwards-compatible with v1 `enabled`-only files); overrideable via `DT_VEHICLE_OPT=on|off` and `DT_VEHICLE_LOD_MODE=auto|balanced|performance|stock`.

## 5. Hook Footprint (Zero `hook_jump` / Zero `patch_bytes`)

Public `27535554` uses the `{data, size, cap}` engine vector ABI (`vec_size_abi = true`) and reads `World::draws` at `World+0x16CB0` (`size` at `+0x16CB8`), `Renderer::is_mirror_pass` at `+0xB80`, `Renderer::debug_flags` at `+0x8D30`, `coarse_m`/`coarse_far_m`/`coarse_shadow` at `+0x61C`/`+0x62C`/`+0x63C`, and `quality_preset` at `+0x878`. Staging 3 `27489676`, Staging 3 `27427751`, Staging 3 `27397682`, Public `27366926` and Staging 2 `27314317` read the draw vector at
`World+0x169F0`, `World+0x16950`, `World+0x16790`, `World+0x165A0` and `World+0x16C20` respectively. The near,
far and shadow arrays begin at renderer offsets `0x61C`, `0x62C` and
`0x63C`. The quality preset sits at `0x878`. Both the adaptive override
and its restoration use the selected build profile.

Staging `27290801` uses a separate executable profile for the same hook paths. MeshDraw reads `World::draws` at `+0x16C00` and uses the existing mirror-pass and debug flag layout. The earlier Public and Legacy sites are listed below.

| Hook | Type | Build `27184849` | Build `27140130` |
|---|---|---|---|
| `LoadDigm -> ReadPackOrFile` | `hook_call` | `0x78666A -> 0x13431C0` | `0x754BAA -> 0x12D0480` |
| `HashMeshForCoarse -> ReadPackOrFile` | `hook_call` | `0xEA1582 -> 0x13431C0` | `0xE4B7C2 -> 0x12D0480` |
| `LoadMachineMesh -> ExistsPackOrFile(.coarse)` | `hook_call` | `0xEF9E32 -> 0x1340690` | `0xEA1DF2 -> 0x12CD970` |
| `LoadMachineMesh -> ReadPackOrFile(.coarse)` | `hook_call` | `0xEF9E5A -> 0x13431C0` | `0xEA1E1A -> 0x12D0480` |
| `UploadMeshToGPU -> UploadBuffer(verts)` | `hook_call` | `0xBF6AEE -> 0x13563C0` | `0xBB0F6E -> 0x12E3580` |
| `MeshDraw` (shadow, main, cab-mirror; chained) | `hook_call` (×3) | `0xC2A0EB`, `0xC2A7F5`, `0xC11F95 -> 0xC02D70` | `0xBE376A`, `0xBE3ED5`, `0xBCC685 -> 0xBBD230` |
| `ReadShader` (standalone shaders, chained) | `hook_call` (×2) | `0x1358117`, `0x135824D -> 0x13577C0` | `0x12E5137`, `0x12E525D -> 0x12E47E0` |
| SDL3 GPU thunks (9 chained hooks) | `hook_sdl_thunk` | `td=0x73200, sd=0x780E0` | `td=0x0, sd=0x0` |

## 6. Verification

- Freestanding Win64 build (`mods/vehicle-optimization/build.py`) with `-Wall -Wextra -Werror`, `-funwind-tables`, `-Wframe-larger-than=3072`, `/timestamp:0`, SEH `.pdata` entries on `lod_trampoline.S`, `kernel32.dll`-only imports (`*W` Unicode file paths), and `dt_mod_init`-only export.
- Strict C11 header check for `sdk/dt_vehicle_opt_api.h` in `tests/test_vehicle_and_audio_mods.py`.
- Host ASan+UBSan unit test suite (`mods/vehicle-optimization/tests/test_vehicle_opt.cpp`, wired into `tests/test_plugins_freestanding.py`) covering DTBK v1/v2 BC7 block math & chunking, DTUV v1/v2 & concatenated `0xFF` multi-LOD matching, dummy VB auto-grow, `AdaptiveLodController` tiers/deadband/hysteresis/Stock LOD0 safeguard, `ReadShader` materials pass-through, UTF-8/UTF-16 conversion, config round-trip, DXBC parsers, and `HandleMap<256>` stress testing.
- Offline PE RVA & disassembly struct-offset verification via `scripts/verify_plugin_offsets.py` confirming all hooks, legal chaining with `dlss.dll`/`fsr.dll`/`materials.dll`/`heavy_shaders.dll` across all 4 stacks (`dlss-full`, `fsr-full`, `dlss-heavy`, `fsr-heavy`), and `MeshDraw` struct offsets on Build `27184849` plus dual-build self-test coverage for `27184849` and `27140130`.
