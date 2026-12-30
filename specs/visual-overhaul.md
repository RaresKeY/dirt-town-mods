# Visual Overhaul Spec (`mods/visual-overhaul/`)

Staging 3 `27489676`, `27427751` and `27397682`, Public `27366926` and Staging 2 `27314317` use the same
renderer offsets for grass distances (`0x5A0`, `0x5C0`), terrain LOD (`0x788`),
quality preset (`0x878`) and clod reach (`0x93C`). Both newer profiles use
the same shader deltas as Staging 2. The loader selects each variant by
stock digest, including the grass vertex and three terrain fragment shaders.

## 1. Scope & Clean-Room Ownership

Unified freestanding Win64 runtime plugin + multi-lane shader pack (`mods/visual-overhaul/` → `visual_overhaul.dll`, schema `2`, plugin priority `38`, shader-pack priority `110`, conflicts with `materials` and `heavy-shaders`, recommends `vehicle-optimization`) targeting **Dirt Town** Steam App `5275590` on Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, and `27267753`, Public builds `27366926` and `27184849`, and Legacy build `27140130`.

- **Zero stock asset redistribution**: stock shaders are never committed or bundled; modified game shaders reconstruct locally via `DTDP0001` `.dxilpatch` deltas into three independent shader lanes (`shaders/`, `shaders_clean/`, `shaders_procedural/`) alongside user-editable TOML presets (`presets/*.toml`).
- **Clean-room embedded screen-space passes**: all four SM 6.2 HLSL shaders (`gtao_main.hlsl`, `gtao_bilateral.hlsl`, `fullscreen_vs.hlsl`, `heavy_post_apply.hlsl`) compile via DXC at build time and embed directly into `visual_overhaul.dll`.

## 2. Shared Interface Contracts

### `VisualParams` (`cb3, space3`, 64 bytes)
Byte-for-byte identical layout to `HeavyParams` (`hp_weights`, `hp_extra`, `hp_fade_world`, `hp_fade_detail`) pushed to fragment uniform slot `3` via a lock-free seqlock `LiveParamsSnapshot` + per-command-buffer `ParamsPushCache`, so all three lanes — `shaders/` (Heavy), `shaders_clean/` (1K Clean), and `shaders_procedural/` (Procedural, compiled with `DT_USE_HEAVY_PARAMS=1`) — share one uniform buffer:

| Offset | Field | Meaning |
|---|---|---|
| `0` | `master_enable` | `0.0` (Off) or `1.0` (On) |
| `4` | `wear_strength` | `0.0` (Off or non-Heavy vehicles), `0.55` (Subtle), `1.0` (Standard), `1.45` (Heavy) |
| `8` | `glass_strength` | `0.0` (Off or non-Heavy vehicles) or `1.0` (Heavy vehicles + Glass On) |
| `12` | `pbr_relight` | `0.0` (Off or Stock vehicles) or `1.0` (Heavy or 1K Clean vehicles, including `skin_tex_fs` / `skin_tex_fade_fs`) |
| `16` | `world_strength` | `0.0` (Stock/Procedural world) or `1.0` (any 1K PBR ground/particles/foliage active) |
| `20` | `outline_interior` | `1.0` (Stock or Low + Auto quality scaling) or `0.45` (Editorial Polish) |
| `24` | `spec_strength` | User-tunable specular strength `[0.0..1.5]`, `1.0` default |
| `28` | `grass_strength` | `0.0` (Off / Stock / Hidden) or `1.0` (`v5 3D Blades` or `Tileable 1K`) |
| `32..63` | Fade & LOD curves | Quality-scaled `world_fade_{near,far}`, `hex_lod_{near,far}`, `grass_fade_{near,far}`, `wear_fade_far`, `particle_fade_far` |

### Inter-Mod Services
- **Publishes `"dt.heavy_shaders"` v1** ([dt_heavy_shaders_api.h](../sdk/dt_heavy_shaders_api.h)): lock-free atomic `is_outline_polish_active()` returning `1` iff `master_enable != 0 && outline_mode == outline_editorial && (quality_scaling != qs_auto || live_quality >= 1)` so `outlines.dll` switches live between Editorial polish and fast 0-copy pipelines.
- **Queries `"dt.vehicle_opt"` v1/v2** ([dt_vehicle_opt_api.h](../sdk/dt_vehicle_opt_api.h)): binds baked-bevel Texture2DArray on `+3` samplers and cooperates with `vehicle-optimization` (`is_visual_overhaul_path()` pass-through in `vehicle_opt_core.cpp`).

## 3. Multi-Lane Shader Composer & Built-In / Custom Presets

### Per-Category Routing (`resolve_shader_lane`)
When `master_enable == 0`, all built-in categories resolve to `lane_stock`. When `master_enable != 0`:
- **Vehicles** (`mesh*`, `part*`, `skin_vs`, `tube_vs`, `skin_tex*`, `mesh_glass*`): `Heavy PBR + Wear` → `shaders/` (+ GeoVert8), `1K Clean PBR` → `shaders_clean/` (no GeoVert8; standalone `vopt_slot` fallback + slot-1 `mesh_prims` save/restore when `vehicle-optimization` is absent), `Stock` → Stock.
- **Ground & Terrain** (`terrain*`, `rock_fs`, `sheet_fs`): `1K PBR` → `shaders/` (smooth 3-axis triplanar world/local projection with C1 branch-tapered plane blending, unlit surface-albedo classification with illumination-chroma-preserving transfer, symmetric top-3 height-interlocked blending across independent dry-earth/damp-earth/gravel/rock/needle-litter slots, smooth cliff-lip normals replacing flat per-triangle slope snaps, C1-feathered 2×2 grid-cell material boundaries, and attenuated low-poly cliff-facet normal shards), `Procedural` → `shaders_procedural/` (smooth biplanar X/Z cliff walls, true 3-axis triplanar rock, unlit classification, and the same smooth cliff-lip and cell-transition geometry passes), `Stock` → Stock.
- **Particles & Soil** (`clod*`, `clump_vs`, `grain*`, `g_grain_fs`, `dust_fs`): `1K PBR` → `shaders/`, `Procedural` → `shaders_procedural/`, `Stock` → Stock.
- **Foliage & Trees** (`tree*`, `log_fs`): `1K PBR` → `shaders/`, `Stock` → Stock.
- **Grass** (`grass_vs`, `grass_fs`, `grass_tuft_fs`): `v5 3D Blades` → `shaders/` (`grass_vs` + `grass_fs` + `grass_tuft_fs`), `Tileable 1K` → `shaders_clean/` (`grass_fs` + `grass_tuft_fs`, keeping stock `grass_vs`), `Stock` → Stock, `Disabled (Hidden / +FPS)` → Stock shaders + draw-skip.
- **Outline Polish** (`outline_fs`): `Editorial` → `shaders/outline_fs.dxil`, `Stock` → Stock.
- **External User Packs**: scans both `<game_dir>/dt_mods/<pack>/mod.toml` (v0.5.0+ isolated layout) and `<game_dir>/mods/<pack>/mod.toml` (strictly skipping `materials`, `heavy-shaders`, `vehicle-optimization`, `visual-overhaul`, disabled sibling mods, and `mod.json`-only folders).

### Built-In & Custom Presets

Natural Soil in 1.0.9 selects stock terrain and particle shaders together so deposited grains and the underlying surface retain the same palette. The clean vehicle, PBR foliage and v5 grass lanes stay active. This preset makes no weather changes. Check track visibility in dry and rainy conditions from the same cab and chase views before making a visual parity claim.

- Built-in presets: `Full Heavy` *(default)*, `Clean 1K (Light)`, `Target Look`, `Vehicles + AO`, `Procedural (0 VRAM)`, `Performance (No Grass)`, `Stock (Off)`, `Custom`.
- Dynamic user presets: loads up to 16 custom `.toml` files from `<mod_dir>/presets/*.toml` (ships with `natural-soil.toml`, `clean-meadow.toml`, `heavy-industrial.toml`, `performance-no-grass.toml`, `procedural-zero-vram.toml`). Dropdown deduplicates templates whose config currently matches a built-in preset while keeping all `.toml` stems usable via `DT_VISUAL_OVERHAUL=<stem>` and showing them immediately once edited.
- Atomic persistence to `<game_dir>/dt_visual_overhaul.toml` with automatic one-way fallback import from `dt_heavy_shaders.toml` (preserving `veh_heavy` when wear/glass are active even if `pbr_relight = false`) or `dt_materials.toml` (supporting legacy aliases and `[enabled]` external packs) when `dt_visual_overhaul.toml` is absent, and `DT_VISUAL_OVERHAUL=<preset>` launch lock.

## 4. True Dynamic VRAM & GPU Unloading

- **Material Atlas (`materials.dtmat`)**: `any_atlas_category_active(cfg, external_atlas)` gates startup background prefetch (`start_atlas_prefetch`). During frame-boundary shader reloads (`perform_safe_frame_boundary_reload`), after `SDL_WaitForGPUIdle` and a successful `ReloadSceneShaders`, if `!any_atlas_category_active(...)`, GPU atlas textures and samplers are released immediately (`release_atlas_gpu(atlas, false)`) and `"Released GPU material atlas (0 MiB VRAM)"` is logged. Re-enabling any 1K PBR category lazily re-uploads `materials.dtmat`.
- **GTAO Render Targets**: whenever `resolve_gtao_mode(cfg, live_q) == gtao_off` (or all Pass D strengths are zero), all 5 `RGBA16F` render targets are immediately released (`release_gtao_targets`) and `"Released GTAO render targets (0 MiB VRAM)"` is logged (0.00 ms Pass D).
- **GeoVert8 Geometry Analysis & Deferred Materialization**: while `!is_geo_bake_active(cfg)` (`master_enable == 0 || vehicles != veh_heavy`), `upload_mesh_ib_hook` performs zero CPU geometry baking and allocates zero GPU GeoVert8 VBs, instead stashing a bounded CPU copy (≤ 64 MiB) of raw uploaded meshes (`deferred_raw`). Switching into `Heavy PBR + Wear` mid-session materializes and uploads GeoVert8 for all already-loaded meshes at the frame boundary before `ReloadSceneShaders`; leaving `Heavy PBR + Wear` releases all GeoVert8 GPU companion VBs (`release_geo_vbs_for_non_heavy`, keeping CPU cache keys for instant re-upload). Standalone `Clean 1K` (without `vehicle-optimization`) extends only the `vopt` vertex input slot (`detect_vs_vopt_only_layout`) and saves/restores the game's slot-1 `mesh_prims` VB in `PassBindTracker` whenever `dummy_vopt_slot == 1` is bound.

## 5. Grass: Disabled (Hidden / +FPS) Draw-Skip Invariants

- `read_shader_hook` classifies stems via `classify_pending_grass_stem()`: sets `g_pending_grass_vs = 1` on `"grass_vs"` (clears on any other `*_vs` such as `"scrub_vs"`), and sets `g_pending_grass_tuft_fs = 1` on `"grass_tuft_fs"` (clears on any other `*_fs` such as `"grass_fs"`).
- `create_shader_hook` consumes the respective pending flag into `grass_vs_shaders` / `grass_tuft_fs_shaders`.
- `create_pipeline_hook` sets `PipelineTrackInfo::is_grass_pipeline = (vs_is_grass || fs_is_grass_tuft) ? 1 : 0`. Because `scrub_vs + grass_fs` has neither flag set, bushes, shrubs, and flowers are never hidden.
- `bind_pipeline_hook`, `begin_render_pass_hook`, and `bind_vertex_buffers_hook` synchronize the lock-free grass fast-path (`g_grass_bound_count_fast`, `g_grass_bound_pass_fast`) directly from `PassBindTracker::sync_grass_fast_state()` so multi-pass transitions, pass reuse, and LRU eviction never desync draw skipping.
- Hooked `SDL_DrawGPUPrimitives`, `SDL_DrawGPUIndexedPrimitives`, and `SDL_DrawGPUPrimitivesIndirect` check `g_grass_hidden_live` (relaxed atomic fast path) and `passes.is_grass_bound(pass)`, skipping tracked grass draw calls at `0.00 ms` GPU cost. The embedded GTAO composite calls `g_orig_draw_primitives` directly.
- Switching `Stock <-> Disabled (Hidden / +FPS)` requires zero shader reload (`needs_shader_reload == false`).

## 6. Compact Synchronized UI & Build Profiles

- **Settings → Graphics**: 5 compact rows (`Visual Overhaul` Preset, `Master Enable`, `Vehicles`, `Grass`, `GTAO & Contact`).
- **MOD SETTINGS → VISUAL OVERHAUL**: 2 header rows (`Preset`, `Section`: `Overview` / `Vehicles & Materials` / `World & Grass` / `Lighting & Post`) + 5–6 section rows + 1 compact read-only dynamic resource status line (`Atlas: ... | GTAO: ... | Grass: ...`).

| Hook / Patch | Type | Build `27184849` | Build `27140130` |
|---|---|---|---|
| `UploadMeshToGPU -> UploadBuffer` (VB, IB) | `hook_call` (chained) | `0xBF6AEE`, `0xBF6B14 -> 0x13563C0` | `0xBB0F6E`, `0xBB0F94 -> 0x12E3580` |
| `ReadShader` (×2) | `hook_call` (chained) | `0x1358117`, `0x135824D -> 0x13577C0` | `0x12E5137`, `0x12E525D -> 0x12E47E0` |
| `ScenePost` (pre-post GTAO + renderer capture) | `hook_call` (chained) | `0xC2B051 -> 0xC11570` | `0xBE46F7 -> 0xBCBC90` |
| `ImGui::Render` (×4, frame-boundary reload) | `hook_call` (chained) | `0x7BF612`, `0x7CB05A`, `0x82FF5E`, `0x842363 -> 0x18152F0` | `0x78E8F2`, `0x798BDA`, `0x7F7508`, `0x8083B3 -> 0x17A1FB0` |
| SDL3 GPU thunks (12 chained hooks incl. 3 DrawGPU) | `hook_sdl_thunk` | `td=0x73200, sd=0x780E0` | `td=0x0, sd=0x0` |

### Current Public and Staging runtime bindings

| Hook | Public `27366926` | Staging 3 `27397682` | Staging 3 `27427751` | Staging 3 `27489676` |
|---|---|---|---|---|
| Mesh upload calls → target | `0xC2A52E`, `0xC2A554` → `0x134AA50` | `0xC927EE`, `0xC92814` → `0x13EB390` | `0xCA212E`, `0xCA2154` → `0x140CC90` | `0xCAC7EE`, `0xCAC814` → `0x14228D0` |
| Shader read calls → target | `0x134C6A7`, `0x134C7DD` → `0x134BD50` | `0x13ECFE7`, `0x13ED11D` → `0x13EC690` | `0x140E8E7`, `0x140EA1D` → `0x140DF90` | `0x1424527`, `0x142465D` → `0x1423BD0` |
| Scene post call → target | `0xC61804` → `0xC470B0` | `0xCC9B5C` → `0xCAF530` | `0xCD949C` → `0xCBEE70` | `0xCE3BC2` → `0xCC9530` |
| Shader reload | `0xC4F5C0` | `0xCB7A40` | `0xCC7380` | `0xCD19B0` |
| GPU context, scene color, normal-depth | `+0xB88`, `+0xB98`, `+0xBA0` | `+0xB88`, `+0xB98`, `+0xBA0` | `+0xB88`, `+0xB98`, `+0xBA0` | `+0xB90`, `+0xBA0`, `+0xBA8` |

### Earlier Staging runtime bindings

| Hook or renderer offset | Staging `27267753` | Staging `27290801` |
|---|---|---|
| Mesh upload calls → target | `0xB7CC2E`, `0xB7CC54` → `0x1295990` | `0xBB6BAE`, `0xBB6BD4` → `0x12D4F10` |
| Shader read calls → target | `0x12975E7`, `0x129771D` → `0x1296C90` | `0x12D6B67`, `0x12D6C9D` → `0x12D6210` |
| Scene post call → target | `0xBB3EC4` → `0xB997B0` | `0xBEDE84` → `0xBD3730` |
| Shader reload | `0xBA1CC0` | `0xBDBC40` |
| GPU context, scene color, normal-depth | `+0xB88`, `+0xB98`, `+0xBA0` | `+0xB88`, `+0xB98`, `+0xBA0` |

### Offline port verification

On all eight non-Legacy builds the installer reconstructed 33 Heavy, 16 Clean
and 7 Procedural shaders. Legacy `27140130` reconstructed 31 Heavy, 14 Clean
and all 7 Procedural shaders because its depot lacks the two optional
glass-paint fragments. All nine builds pass the compiled shader interface
checks against their own stock sampler layouts. The validator in DXC
v1.10.2611 accepted all 103 distinct reconstructed shaders and the four
embedded SM 6.2 shaders. The two-array, 22-layer BC7 atlas has 1024 × 1024
textures and 11 mip levels.

The Win64 plugin compiled and linked with Clang and LLD. All nine native
profiles matched the expected direct calls and SDL thunks. The current
Public and Staging 3 builds read scene color and normal-depth and reload
shaders using the GPU context at the renderer offsets shown above.

Installation and removal restored each copied build byte for byte. Six full
copies also passed loader deployment, reapplication and removal alongside
Flowing Water. The `27314317` fixture contained only the stock executable
and shaders, so it covered the standalone installer only.

A prior offscreen Proton run on Staging `27290801` initialized the plugin
with Full Heavy. Atlas GPU upload, GTAO execution and rendered parity on a
loaded site still require in-game verification.

### Startup and profile selection

Visual Overhaul, Heavy Shaders and Materials use the same graphics-quality
reader. Before the renderer exists, plugin initialization uses the default
quality and look distances. Reading stock settings during bootstrap can
select the offline data directory before Steam identifies the active account.
From the first rendered frame onward, settings take precedence over the
renderer preset. Check that saves and game-format mods remain visible on
a copied Steam profile after enabling each plugin and restarting.

## 7. Open work

- [ ] **Investigate incorrect rendering with Full Heavy.** The issue was
  reported on a local install and may depend on that setup. Compare the same
  scene and game build on that install and on a clean mod setup. Check the
  effective preset, launch overrides, active shader and material paths, and
  any enabled graphics mods before attributing the issue to the preset.
- [ ] **Speed up Visual Overhaul preset switching.** Measure the time from
  choosing a preset to the first frame rendered with it, including cold and
  repeat switches to and from Full Heavy. Profile shader reloads, atlas
  uploads, and geometry preparation. Verify that faster switches still apply
  the selected look and update GPU resource usage correctly.
- [ ] **Verify Visual Overhaul during gameplay on Steam Staging.** Load the
  same copied site on Staging and Public. Confirm atlas upload and the Full
  Heavy GTAO composite, then compare matched views with Full Heavy, Clean 1K,
  and Procedural. Check vehicles, terrain, soil particles, foliage, grass,
  and lighting for missing materials, shader artifacts, or unexpected stock
  fallbacks.


## Preset switch measurements

Launch with the existing opt-in `DT_VO_BENCH=1` to collect `VO_SWITCH_REQUEST` and `VO_SWITCH_RESULT` records for at most 32 user configuration changes per plugin session. Ordinary runs do not query the clock or format these records on each frame. Each request gets a numeric ID and source/target preset IDs; its result distinguishes `first_scene`, `reload_failed` and `superseded`.

The microsecond timings cover configuration persistence, waiting for the safe reload boundary, `SDL_WaitForGPUIdle`, atlas preparation, deferred GeoVert8 bake/upload, stock shader reload, resource cleanup, and the next scene hook. Long phases, including stalls longer than two seconds, are retained and very large durations saturate instead of wrapping. `config_us` is included in `queued_us`; do not add it a second time. `total_us` measures from the user change to its recorded outcome. `scene_us` measures from completed cleanup to the next scene hook, or from the request for changes that require no reload.

Result records include applied shader override count, real/fallback atlas presence, GeoVert8 buffer count, deferred geometry bytes, GTAO target count and effective quality tier. These are CPU-side state snapshots. `first_scene` means the next scene hook ran after a successful shader reload (or a change without reload); it is not a GPU timestamp or evidence that the displayed frame is visually correct.

For the outstanding Full Heavy checks, use a copied site and capture Full Heavy → Clean 1K → Procedural → Full Heavy, then repeat the sequence. Pair the request/result IDs with matched screenshots and active-mod/config information. Compare cold/repeat phase timings and the resource counters before choosing a cache, upload or reload optimization. The measurement addition does not establish that Full Heavy rendering or preset latency is fixed.
