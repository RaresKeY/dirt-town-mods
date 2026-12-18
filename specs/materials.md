# Unified Materials & Shaders Spec (`mods/materials/`)

Staging 3 `27489676`, `27427751` and `27397682`, Public `27366926` and Staging 2 `27314317` use the same
renderer offsets for grass distances (`0x5A0`, `0x5C0`), terrain LOD (`0x788`),
quality preset (`0x878`) and clod reach (`0x93C`). Both newer profiles use
the same shader deltas as Staging 2. The loader selects each variant by
stock digest, including the grass vertex and three terrain fragment shaders.

## Scope

Unified clean-room visual plugin + dual-set shader pack (`mods/materials/` -> `materials.dll` + 32 PBR shaders (30 on Legacy) + 2 stock-input vertex variants + 7 pure-HLSL procedural ground `.dxilpatch` deltas + single shared 20-layer 1K `materials.dtmat`) targeting Dirt Town on Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, and `27267753`, Public builds `27366926` and `27184849`, and Legacy build `27140130`.

## Vertex layouts and grass coverage

The installer reconstructs `clean_patches/` into `shaders_clean/` for the
standalone `mesh_vs` and `part_vs` variants. Their vertex inputs must match
the stock shaders byte for byte. Their output signatures match the companion
variants so the same PBR fragment shaders run with neutral baked data.
After plugin initialization, Materials uses the extended inputs only when
the Vehicle Optimization service is available. If either selected vertex
shader or either shared `skin_vs` and `tube_vs` variant is absent, the
vehicle group stays stock. Other categories remain available.

On builds from `27267753` through `27489676`, `grass_fs` must shade and clip
blades before the interaction grid bounds check. The in-grid and out-of-grid
paths both receive the shaded color, preserving the game's interaction tint,
decal color, normals and depth. This applies to Materials, Heavy and Visual
Overhaul, including the latter's tileable grass mode without blade clipping.
The earlier two builds retain a separate sky-fog output.

## Clean-Room Distribution Boundary

- **Zero stock shader redistribution**: Stock `shaders/*.dxil` bytecode is never committed to Git or bundled into release ZIPs.
- **Local reconstruction (`DTDP0001`)**: `loader/dxilpatch.py` encodes modified shaders as LSB-first bit-shifted copy/literal zlib deltas against verified stock `shaders/*.dxil` (verified by both stock input SHA-256 and exact target output SHA-256). During `deploy_to_steam()` (or standalone `install.py`), the loader reconstructs `<game_dir>/mods/materials/shaders/*.dxil` (32 PBR shaders, 30 on Legacy) and `<game_dir>/mods/materials/shaders_procedural/*.dxil` (7 procedural ground shaders) locally from the player's own Steam installation while leaving stock `shaders/*.dxil` untouched on disk.
- **Zero-AI vs AI-Media separation**:
  - `patches_procedural/` (7 ground/terrain/soil shaders, no atlas) is 100% hand-authored HLSL math with zero AI-generated media, using smooth biplanar X/Z cliff walls, true 3-axis triplanar rock, unlit surface-albedo classification, organic multi-scale transition breakup, smooth cliff-lip normals, C1-feathered 2×2 cell transitions, and attenuated cliff-facet shards; selecting the **Procedural Shaders** preset disables the 1K GPU atlas upload cleanly.
  - `patches/` (up to 32 PBR shaders including smooth 3-axis triplanar single-pass sharp height-interlocked hex anti-tiled terrain with symmetric top-3 blending across independent dry-earth/damp-earth/gravel/rock/needle-litter slots, shadow-independent unlit albedo classification with illumination-chroma-preserving transfer, smooth cliff-lip normals, C1-feathered 2×2 grid-cell boundaries, and attenuated low-poly cliff-facet shards + seamless 6-tap 3-axis local triplanar vehicle finishes (`DT_BLEND_MODE == 3`, branch-free `sample_layer_triplanar`, strict `part_kind == 1` rubber gating, zero `tile_chip`/speckle white dots, role-aware burnished steel/gunmetal edges, dark-iron readability lift, `ddx_fine`/`ddy_fine` derivatives, and `ndotv >= 0.05` firefly clamp) + 1K foliage/bark + default v5 arching/angled 3D grass blades via paired `grass_vs` (360° tuft splay + gravity bow) + `grass_fs`/`grass_tuft_fs` (4-blade strip sheet on layer 10, Bezier arch silhouette, blade-locked `needle-litter` layer 15 root weave, unclipped `scrub_vs` canopy layer 9) + motion-locked particle VS + single shared 1K×20 `materials.dtmat` with mip-safe anisotropic manufactured relief and spotless vehicle tiles; world-space tileable grass remains available via `--grass-mode tileable`) explicitly discloses AI-assisted 1K PBR tile generation in `mods/materials/README.md`.
- **Automated Visual-Quality & Anti-Tiling Laws**: Offline visual-quality and anti-tiling regression checks enforce 9 laws across every release (zero 2×2 tile repeats & distinct variants, mip-64 albedo contrast floors, `>=55%` mip-64 normal survival with zero 1-px noise collapse, single-pass hex sharpness `>=92%` + periodic grid autocorrelation drop `>=65%`, static HLSL ban on double-hex variant blur, live D3D12 parity, spotless vehicle tiles + BC7 wear masks, shared 64-byte `cb3`/3-lane ABI, and smooth triplanar cliff/cell-transition continuity).

## Unified Runtime (`mods/materials/` -> `materials.dll`)

- **ABI & Packaging**: Freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, priority `60`), hybrid `plugin` + `shader_pack` schema-v2 manifest (`mod.json`, conflicts with `heavy-shaders`, recommends `vehicle-optimization`, uses `dt_vehicle_opt_api.h` for `"dt.vehicle_opt"` v1 baked-bevel cooperation). Preserves user `[toggles]` in `<game_dir>/dt_materials.toml` across desktop re-deploys. Uses proper UTF-8 ↔ UTF-16 (`CreateFileW` / `GetModuleFileNameW`) for all Windows/Steam file paths.
- **Per-Category Live Toggles, External Packs & Presets (`material_core.{h,cpp}`)**:
  - **Textures (`On` / `Off`)**: Instant zero-reload next-frame swap to a 1×1×32 bypass texture persisted to `settings.textures.toml` (`DT_TEXTURES=on|off`). Shows `Off (no atlas)` when no category or active external pack uses an atlas (clicking already-inactive `Off` does not persist `textures = false`), and auto-activates `1K Combined PBR` when toggled `On` from `Procedural Shaders` or `Off (Stock)`.
  - **Materials Preset**: `1K Combined PBR`, `1K Vehicles & Foliage`, `Procedural Shaders`, `Off (Stock)`, or `Custom` (auto-detected whenever categories are mixed); displays `<Preset> (Off)` when bypassed (`DT_MATERIAL_PACK=combined|vehicles|procedural|off|<external-pack-id>`).
  - **Ground & Terrain**: `1K PBR` / `Procedural` / `Off` (`terrain_fs`, `terrain_fs_sheet`, `terrain_culvert_fs`, `rock_fs`, `sheet_fs`).
  - **Vehicles & Props**: `1K PBR` / `Off` (`mesh*`, including Build `27184849` `mesh_glass_paint_fs` and `mesh_glass_paint_over_fs`, `part*`, `skin_tex*`).
  - **Foliage & Trees**: `1K PBR` / `Off` (`tree_fs`, `tree_fade_fs`, `log_fs`).
  - **Grass**: `1K PBR` *(default)* / `Off` (`grass_vs`, `grass_fs`, `grass_tuft_fs`; persisted as `[toggles].grass = "pbr"|"off"` in `dt_materials.toml`; older TOML files without `grass` inherit `foliage` for backwards compatibility).
  - **Particles & Soil**: `1K PBR` / `Procedural` / `Off` (`clod_vs/fs`, `clump_vs`, `grain_vs/fs`, `g_grain_fs`, `dust_fs`; procedural mode overrides only stock-VS-compatible `clod_fs`/`grain_fs`).
  - **Quality Scaling (`Auto (Follow Graphics)` / `Full (Ultra)`)**: Persisted in `dt_materials.toml` (`quality_scaling = "auto" | "ultra"`) and exposed in **MOD SETTINGS → MATERIALS & SHADERS**. Reads stock `Renderer+0x870` (`quality_preset`, Frame-0 fallback `GetSettings()->graphics` `+0x28`/`+0x20`) and live `LookConfig` distances (`grass.near`, `grass.radius`, `terrain.lod_scale`, `clods.reach`) once per frame in `scene_post_hook` into a lock-free seqlock snapshot, switching live with zero shader reloads across:
    - 4 pre-created quality-tiered atlas samplers (`2× / 4× / 8× / 16×` anisotropy).
    - 32-byte `MaterialParams` (`cb3, space3`: `world_fade_near/far`, `hex_lod_near/far`, `grass_fade_near/far`, `wear_fade_far`, `particle_fade_far`) pushed via `SDL_BeginGPURenderPass` on scene passes (`num_color > 0 && depth_target != nullptr`) with `ParamsPushCache` dirty tracking (`create_shader_hook` bumps `num_uniform_buffers` when `PSV0` `space3_cbuffers <= 4`).
    - Exact stock post-fog transmittance (`V_0.air.x` at `cb0[20].x`, `fog_trans = exp(-linear_depth * v0_air_density)`) attenuating terrain, vehicle (including specular/clearcoat/baked AO), foliage, grass, particle, and procedural fades, plus warp-coherent `sample_layer_hex_lod` (1-tap planar on `Low`, 3× fewer texture taps).
  - **Background `.dtmat` Pre-Read & Zero-Stall Uploads**: reads `materials.dtmat` into cached RAM (`VirtualAlloc`) on a background Win32 worker thread during `dt_mod_init` (never `ReadFile` into write-combined D3D12 upload memory), copies via 64-bit word loops, and submits GPU atlas/fallback uploads without `SDL_WaitForGPUIdle` stalls.
  - **External Third-Party Shader Packs**: Auto-discovers enabled third-party shader packs under `<game_dir>/mods/<pack>/` (fast-skipping plugin-only `mod.json` directories without `mod.toml`/`shaders`/`materials.dtmat`) while explicitly skipping `"materials"`, `"heavy-shaders"`, `"vehicle-optimization"`, and any sibling plugin disabled via `DtHostApi::read_mod_choice`. Exposes an **External Pack** selector even when unified `materials` is present, allowing disabled unified categories (`Off`) or unmatched shader stems to fall through cleanly to the active external pack (including its `materials.dtmat` atlas when unified PBR is off).
  - Selecting any `1K PBR` category, preset, or atlas-backed external pack automatically enables `Textures = On` so textures are never silently bypassed.
- **Synchronized UI Locations**:
  - Registered in **Settings → Graphics** (`api->register_graphics_row`) AND in the native **ESC Pause Menu / Main Menu → `MOD SETTINGS`** submenu (`api->register_mod_settings_section("MATERIALS & SHADERS", ...)`).
- **Hooks** (examples from Steam builds `27184849` and `27140130`):
  - Shader file reads: chainable `api->hook_call` (`0x1358117`/`0x135824D -> 0x13577C0` on `27184849`; `0x12E5137`/`0x12E525D -> 0x12E47E0` on `27140130`).
  - Scene post & live quality capture: C++ `scene_post_hook` chained on `0xC2B051 -> 0xC11570` (`27184849`) / `0xBE46F7 -> 0xBCBC90` (`27140130`) updating the lock-free `MaterialParams` + anisotropy snapshot once per frame and resetting `ParamsPushCache`.
  - Chainable SDL3 GPU hooks (`api->hook_sdl_thunk`, shifted by `td=0x73200`/`sd=0x780E0` on `27184849`): `SDL_CreateGPUShader`, `SDL_ReleaseGPUShader`, `SDL_CreateGPUGraphicsPipeline`, `SDL_ReleaseGPUGraphicsPipeline`, `SDL_BeginGPURenderPass`, `SDL_BindGPUGraphicsPipeline`, `SDL_DestroyGPUDevice` (`256` shader / `512` pipeline tracking tables + `Textures=On <-> Off` bind transition logging).
  - Frame-boundary live reload: chained `ImGui::Render` (`0x7BF612`/`0x7CB05A`/`0x82FF5E`/`0x842363 -> 0x18152F0` on `27184849`; `0x78E8F2`/`0x798BDA`/`0x7F7508`/`0x8083B3 -> 0x17A1FB0` on `27140130`) runs `SDL_WaitForGPUIdle` + atlas refresh + `dt_stock_reload_scene_shaders` (`0xC19E80` on `27184849`; `0xBD4040` on `27140130`).

## GPU Atlas Container (`.dtmat` v1 & v2 BC7)

- **32-byte header (`DtMatHeader`)**: `<4s7I` (`magic="DTMT"`, `version`, `width`, `height`, `layers`, `mip_levels`, `array_count=2`, `data_bytes`) followed by 2 contiguous `Texture2DArray` payloads (`array 0 = albedo.rgb + height.a`, `array 1 = normal.xy + roughness + metallic`), layer-major, mip 0..N-1.
- **`.dtmat` v2 (`version=2`, default — BC7 GPU block compression)**:
  - Stores `SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB` (`57`, albedo+height) and `SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM` (`18`, normal+roughness+metallic) at 16 bytes per 4×4 block (`((max(1, mw) + 3) / 4) * ((max(1, mh) + 3) / 4) * 16`, including 16 B each for 2×2 and 1×1 sub-block mips).
  - For 20 layers × 1024×1024 × 11 mips × 2 arrays: `55,925,152 B` (`53.33 MiB`) raw (exact 4.00× raw/VRAM reduction vs v1 `213.33 MiB`), `41.88 MiB` zipped (`43.61 MiB` full `dirt-town-materials` ZIP vs `128.83 MiB` in v1).
  - `upload_atlas_textures` in `mods/materials/src/material_runtime.cpp` rounds `SDL_GPUTextureTransferInfo` texel strides (`pixels_per_row`, `rows_per_layer`) up to 4-texel block boundaries (`max(4, (dim + 3) & ~3)`) while passing logical `mw × mh` in `SDL_GPUTextureRegion`.
  - Offline BC7 vs RGBA8 fidelity across all 20 layers averages `44.3 dB` PSNR (albedo+height) and `51.3 dB` PSNR (normal+roughness+metallic); all 5 offline Material Laws pass on the BC7 atlas (mip-64 normal retention `68.3%–91.7%` vs `>=55%` floor, hex anti-tiling grid drop `98.3%–99.7%` vs `>=65%` floor).
- **`.dtmat` v1 (`version=1`, backwards-compatible — uncompressed RGBA8)**:
  - Retained in `validate_dtmat_header`, `upload_atlas_textures` (`SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB` = `52` / `R8G8B8A8_UNORM` = `4`), and `mods/materials/build.py` so existing v1 packs continue to load without modification.

## Offline verification

The standalone installer reconstructs 32 PBR and 7 procedural shaders on
both current builds. Legacy lacks the two optional glass-paint fragments.
All seven builds passed reconstruction against the exact stock files and
the local installer restored the originals. The 20-layer BC7 atlas passed
the offline Material Laws, including mip survival, anti-tiling and blade
sheet checks. The live Flower Hill capture comparison is a separate gate.

## Release Gate Status & Release Rules

- [x] **`.dtmat` v2 BC7 GPU Block Compression** implemented across `material_core.{h,cpp}`, `material_runtime.cpp`, `mods/materials/build.py`, `loader/core.py` (`_validate_dtmat_file`), `tests/test_materials.py`, and offline BC7 verification (`53.33 MiB` raw, `43.61 MiB` full materials ZIP; 4× VRAM reduction).
- [x] **Default v5 Arching 3D Grass Blades & Independent Live `Grass` Toggle (`grass_vs` / `grass_fs` / `grass_tuft_fs`)**: v5 arching turf-harmonized 3D grass blades (layer 10 `veg-grass-blades` 4-blade strip sheet + `grass_vs` 360° tuft splay & gravity bow + unclipped `scrub_vs` canopy layer 9 + blade-locked `needle-litter` layer 15 root weave) are the default across both `materials` and `heavy-shaders`, with an independent live `Grass` toggle in both `Settings → Graphics` and `MOD SETTINGS`, verified against offline Material Laws 1–5 and dual-build (`27184849` + `27140130`) `dxv` validation.
- [ ] **Release Rule — Multi-Build `.dxilpatch` Lockstep**: Before cutting any standalone or all-mods release ZIP after modifying shaders or `materials.dtmat`, regenerate `.dxilpatch` deltas for every build listed in `mods/materials/mod.json` (`supported_steam_builds`) against the exact same baked `materials.dtmat` (passing `--legacy-materials 27140130 ...` to `scripts/build_release.py` so the 6 shaders that differ between `27140130` and `27184849`—`mesh_fs`, `mesh_fade_fs`, `mesh_paint_fs`, `mesh_paint_fade_fs`, `terrain_culvert_fs`, `terrain_fs_sheet`—stay synchronized; `grass_fs`/`grass_tuft_fs` stock hashes are identical across both builds).
- [x] **Release Rule Automation**: `scripts/build_release.py` (`verify_shader_pack_multi_build_coverage`) fails closed when packaging a shader pack whose `mod.json` declares multiple `supported_steam_builds` without legacy `.dxilpatch` coverage, unless `--allow-single-build-dev` is explicitly passed for a single-build dev preview.
- [ ] **Release Gate — Visual & Material Law Parity**: Require offline Material Laws 1–5, `tests/test_materials.py`, `tests/test_public_hygiene.py`, and live offscreen D3D12 Law 6 + turf color-harmony verification before replacing any blade/foliage texture sheet or shipping a materials release.


