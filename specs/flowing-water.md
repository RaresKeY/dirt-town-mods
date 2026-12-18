# Flowing Water Spec (`mods/flowing-water/`)

## 1. Scope & Clean-Room Ownership

Standalone freestanding Win64 runtime plugin + shader pack (`mods/flowing-water/` → `flowing_water.dll`, schema `2`, plugin priority `36`, shader-pack priority `115`, `conflicts: []`) targeting **Dirt Town** Steam App `5275590` on Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, and `27267753`, Public builds `27366926` and `27184849`, and Legacy build `27140130`.

- **Classic low-cost 2D water shader techniques**: combines Valve/Half-Life 2 / Left 4 Dead 2 dual-phase flow-map UV advection (`SampleGrad` to eliminate phase-wrap mip seams), classic dual counter-scrolling normal/detail UV layers for ocean and calm water, Beer-Lambert depth absorption, Schlick Fresnel grazing reflections, dual-phase sun glints, cheap projected 2D Voronoi bed caustics, and depth + rapids shoreline foam.
- **Zero stock asset redistribution**: stock shaders are never committed or bundled; modified `water_patch_fs.dxil`, `water_patch_culvert_fs.dxil`, and `water_fs.dxil` reconstruct locally from `DTDP0001` `.dxilpatch` deltas.
- **Zero external texture blobs**: synthesizes a deterministic `512×512` 10-mip seamless periodic RGBA8 2D water map (`1.33 MiB` VRAM, 8× anisotropic repeat) in a background Win32 thread at startup (`src/fw_texture.h`).
- **Faster than stock on dynamic water**: bypasses stock `water_patch_fs` / `water_patch_culvert_fs`'s unrolled 18–36-tap streak noise loop when active (`wp_weights.x > 0.001`), substituting 4 hardware-filtered 2D texture taps.

## 2. Zero-Conflict Coexistence Contract

`flowing-water` has **zero conflicts** with `visual-overhaul`, `heavy-shaders`, `materials`, `outlines`, `dlss`, `fsr`, `vehicle-optimization`, or any other mod:

- **Disjoint shader stems**: intercepts ONLY `water_patch_fs.dxil`, `water_patch_culvert_fs.dxil`, and `water_fs.dxil` (`is_water_shader_stem`). Never intercepts terrain, vehicles, foliage, grass, outlines, or debug `water_flow_fs`.
- **Disjoint sampler & cbuffer signature (`+1` sampler, `stock_cbuffers == 2`)**: patches water fragment shaders to `space2_samplers == stock_samplers + 1` (`t1/s1, space2`, with stock storage buffers shifted cleanly: `water_patch_culvert_fs` `t1,t2 → t2,t3`; `water_fs` `t1 → t2`) and `space3_cbuffers == 3` (`cb0..cb2`) while requiring `stock_cbuffers == 2` so standalone `vehicle-optimization` vehicle shaders (`stock_cbuffers == 3`) are strictly rejected. Visual Overhaul / Heavy Shaders / Materials exclusively match `+2` or `+3` samplers and `cb3`. Uses a lock-free 16-slot pipeline fast-path table in `SDL_BindGPUGraphicsPipeline` and `SDL_BeginGPURenderPass` so non-water draws incur zero spinlock contention.
- **Disjoint uniform slot (`cb2, space3`)**: pushes 64-byte `WaterParams` to fragment uniform slot `2` inside scene render passes.
- **Release packaging (`build.py`)**: exposes `build_shader_pack(stock_shaders_dir, target_shaders_dir, out_dir)` for `scripts/build_release.py` (`KNOWN_SHADER_SUBDIRS["flowing-water"]`).
- **Stock `SV_Target1` preserved**: leaves Dirt Town's smooth view-normal + linear-depth output unmodified so `outlines.dll` and screen-space GTAO never flicker on water waves.

## 3. Shared Interface Contract (`WaterParams`, `cb2, space3`, 64 bytes)

| Offset | Field | Meaning |
|---|---|---|
| `0` | `wp_weights.x` | `master_enable`: `0.0` (exact stock bypass, zero reload) or `1.0` (active) |
| `4` | `wp_weights.y` | `ripple_strength` `[0.0..2.0]` |
| `8` | `wp_weights.z` | `foam_strength` `[0.0..2.0]` |
| `12` | `wp_weights.w` | `caustics_strength` `[0.0..2.0]` |
| `16` | `wp_flow.x` | `elapsed_time_s` (monotonic QPC seconds wrapped modulo `3600.0`) |
| `20` | `wp_flow.y` | `flow_speed_scale` `[0.0..2.0]` |
| `24` | `wp_flow.z` | `sparkle_strength` `[0.0..2.0]` |
| `28` | `wp_flow.w` | `clarity_boost` `[0.0..2.0]` |
| `32` | `wp_style.x` | `tint_richness` `[0.0..2.0]` |
| `36` | `wp_style.y` | `shore_foam_scale` `[0.0..2.0]` |
| `40` | `wp_style.z` | `sss_strength` `[0.0..2.0]` |
| `44` | `wp_style.w` | `retro_stylized` (`0.0` classic realistic-stylized, `1.0` crisp stepped retro 2D) |
| `48..63` | `wp_lod` | Distance LOD fade (`near`, `far`) and world-locked UV scales (`ocean`, `river`) |

## 4. Seamless 512×512 2D Water Texture (`src/fw_texture.h`)

Synthesized deterministically with zero external assets (`kWaterTexTotalBytes = 1,398,100` bytes):
- **`R, G`**: isotropic 24-harmonic periodic trochoid waves + analytical toroidal Worley capillary ripples, with `0.93` per-mip Toksvig normal-variance damping to prevent horizon sparkle aliasing.
- **`B`**: domain-warped periodic toroidal Voronoi (`F2 - F1`) optical caustic network.
- **`A`**: multi-octave periodic cellular bubbly lacy foam mask for shorelines, rapids, and culvert outflows.

## 5. Presets, Persistence & Synchronized Live UI

- **Built-in presets**: `Classic 2D Flow` *(default)*, `Crisp Stream`, `Calm Glass`, `Stylized Retro 2D`, `Stock (Off)`, `Custom`.
- **Zero-reload live switching**: every preset and slider updates `cb2` on the very next frame with zero shader reload.
- **Persistence**: atomic write to `<game_dir>/dt_flowing_water.toml`; optional `DT_FLOWING_WATER=<preset>` launch override.
- **UI**: synchronized rows in **Settings → Graphics** (`Flowing Water` preset) and **MOD SETTINGS → FLOWING WATER** (`Preset`, `Waves & Ripples`, `Flow Speed`, `Caustics`, `Shore & Rapids Foam`, `Sun Sparkles`).

## 6. Build-Specific Hooks

| Build | Shader read calls | Target | SDL thunk and slot deltas |
|---|---|---|---|
| Staging 3 `27489676` | `0x1424527`, `0x142465D` | `0x1423BD0` | `0x139E60`, `0x233F80` |
| Staging 3 `27427751` | `0x140E8E7`, `0x140EA1D` | `0x140DF90` | `0x124220`, `0x21CF80` |
| Staging 3 `27397682` | `0x13ECFE7`, `0x13ED11D` | `0x13EC690` | `0x102920`, `0x1F9EC0` |
| Public `27366926` | `0x134C6A7`, `0x134C7DD` | `0x134BD50` | `0x615E0`, `0x144E80` |
| Staging 2 `27314317` | `0x12E5467`, `0x12E559D` | `0x12E4B10` | `-0x5C60`, `0xDADE0` |

All three water fragment shaders have identical stock digests across these builds.

| Hook | Type | Build `27290801` | Build `27267753` | Build `27184849` | Build `27140130` |
|---|---|---|---|---|---|
| `ReadShader` (×2) | `hook_call` (chained) | `0x12D6B67`, `0x12D6C9D -> 0x12D6210` | `0x12975E7`, `0x129771D -> 0x1296C90` | `0x1358117`, `0x135824D -> 0x13577C0` | `0x12E5137`, `0x12E525D -> 0x12E47E0` |
| SDL3 GPU thunks (`CreateShader`, `ReleaseShader`, `CreateGraphicsPipeline`, `ReleaseGraphicsPipeline`, `BeginGPURenderPass`, `BindGPUGraphicsPipeline`, `DestroyGPUDevice`) | `hook_sdl_thunk` (chained) | `td=-0x14560, sd=0xCAE20` | `td=-0x53AE0, sd=0x8AE20` | `td=0x73200, sd=0x780E0` | `td=0x0, sd=0x0` |
| Graphics Row & MOD SETTINGS | Host ABI v1 (`register_graphics_row`, `register_mod_settings_section`) | Build-independent | Build-independent | Build-independent | Build-independent |

Staging `27290801` reuses the same three verified shader deltas as `27267753`.
