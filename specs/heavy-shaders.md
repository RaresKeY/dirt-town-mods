# Heavy Shaders & Materials Spec (`mods/heavy-shaders/`)

Staging 3 `27489676`, `27427751` and `27397682`, Public `27366926` and Staging 2 `27314317` use the same
renderer offsets for grass distances (`0x5A0`, `0x5C0`), terrain LOD (`0x788`),
quality preset (`0x878`) and clod reach (`0x93C`). Both newer profiles use
the same shader deltas as Staging 2. The loader selects each variant by
stock digest, including the grass vertex and three terrain fragment shaders.

## 1. Scope & Clean-Room Ownership

Standalone freestanding Win64 runtime plugin + shader pack (`mods/heavy-shaders/` → `heavy_shaders.dll`, schema v2, plugin priority `38`, shader-pack priority `105`, conflicts with `materials`, recommends `vehicle-optimization`) targeting **Dirt Town** Steam App `5275590` on Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, and `27267753`, Public builds `27366926` and `27184849`, and Legacy build `27140130`. Uses proper UTF-8 ↔ UTF-16 (`CreateFileW` / `GetModuleFileNameW`) for Windows/Steam paths and includes `"dt_vehicle_opt_api.h"` directly.

- **Zero stock asset redistribution**: stock shaders are never committed or bundled; modified game shaders reconstruct locally via `DTDP0001` `.dxilpatch` deltas.
- **Clean-room embedded screen-space passes**: all four SM 6.2 screen-space HLSL shaders (`gtao_main.hlsl`, `gtao_bilateral.hlsl`, `fullscreen_vs.hlsl`, `heavy_post_apply.hlsl`) are authored clean-room under `mods/heavy-shaders/shaders/`, compiled via DXC at build time, and embedded directly into `heavy_shaders.dll` (zero runtime `.dxil` files for Pass D).

### Matching the Heavy lane

Standalone Heavy Shaders and the Heavy lane of Visual Overhaul share a
22-layer BC7 atlas and the same authored grass and vehicle shader recipe.
Keep the atlas and shader deltas together. Earlier standalone payloads had
different vehicle finishes on layers 4–7 and an obsolete wear mask on layer
20. The latter measured 10.01 dB on the red channel against the current
source, below the 36 dB minimum in Material Law 7.

For version 0.1.1 the Heavy lane was rebuilt from the corrected atlas for
each supported stock input. All 229 reconstructed shaders match the Visual
Overhaul Heavy lane byte for byte across seven builds. There are 61 distinct
stock shader variants. Legacy omits both optional glass-paint fragments.

## 2. Shared Interface Contracts

### `HeavyParams` (`cb3, space3`, 64 bytes)
Pushed to fragment uniform slot `3` via `SDL_PushGPUFragmentUniformData` on 3D scene render passes (`num_color > 0 && depth_target != nullptr`) and before `stock_post` using a lock-free seqlock `LiveParamsSnapshot` updated once per frame in `scene_post_hook` (zero spinlock overhead in `SDL_BeginGPURenderPass`) and a per-command-buffer `(last_cmd, last_seq)` dirty cache (`ParamsPushCache`, invalidated after `stock_post`):

| Offset | Field | Meaning |
|---|---|---|
| `0` | `master_enable` | `0.0` (Off) or `1.0` (On) |
| `4` | `wear_strength` | `0.0` (Off), `0.55` (Subtle), `1.0` (Standard), `1.45` (Heavy) |
| `8` | `glass_strength` | `0.0` (Off) or `1.0` (On) |
| `12` | `pbr_relight` | `0.0` (Off) or `1.0` (On) |
| `16` | `world_strength` | `0.0` (Stock World) or `1.0` (Cohesive 1K World) |
| `20` | `outline_interior` | `1.0` (Stock, or Low + Auto quality scaling) or `0.45` (Editorial Polish) |
| `24` | `spec_strength` | User-tunable specular strength `[0.0..1.5]`, `1.0` default |
| `28` | `grass_strength` | `0.0` (Off / Stock Grass) or `1.0` (1K Grass) |
| `32` | `world_fade_near` | Quality-scaled world/vehicle fade start (`45 / 65 / 85 / 105 m`) |
| `36` | `world_fade_far` | Quality-scaled world/vehicle fade end (`110 / 160 / 210 / 260 m`) |
| `40` | `hex_lod_near` | Dynamic hex-LOD crossfade start (`0 / 35 / 65 / 95 m`) |
| `44` | `hex_lod_far` | Dynamic hex-LOD end (`0 / 55 / 95 / 140 m`; `<= 1.0` on Low executes 1-tap planar!) |
| `48` | `grass_fade_near` | Live `Renderer` `LookConfig` `grass.near[q]` (`25 / 40 / 60 / 60 m`) |
| `52` | `grass_fade_far` | Live `Renderer` `LookConfig` `grass.radius[q]` (`60 / 90 / 135 / 135 m`) |
| `56` | `wear_fade_far` | Vehicle edge-wear fade end (`36 / 52 / 72 / 88 m`, near `= 0.35 * far`) |
| `60` | `particle_fade_far` | Live `clods.reach[q]`-scaled particle fade end (`clamp(reach * 40 * 1.75, 35, 180)`) |

### `"dt.heavy_shaders"` v1 Status Service ([dt_heavy_shaders_api.h](../sdk/dt_heavy_shaders_api.h))
Registered via `DtHostApi::register_service("dt.heavy_shaders", 1, &vtable)` with `struct DtHeavyShadersService { uint32_t abi_version; uint32_t struct_size; uint8_t (*is_outline_polish_active)(void); }`. Backed by a lock-free atomic flag returning `1` iff `master_enable != 0 && outline_mode == outline_editorial && (quality_scaling != qs_auto || live_quality >= 1)`, allowing `outlines.dll` to switch live back to its fast 0-copy Path 2/2Q/3 pipelines whenever Heavy Shaders is set to `Master = Off`, `Outline Polish = Stock`, or stock `Graphics = Low` without restarting the game.

### Live Stock `Low / Medium / High / Ultra` Quality Integration & Zero-Stall Loading
- **Live Quality & `LookConfig` Reader**: reads stock `Renderer+0x870` (`quality_preset`), `+0x598` (`grass.near`), `+0x5B8` (`grass.radius`), `+0x780` (`terrain.lod_scale`), and `+0x934`/`+0x900` (`clods.reach`, dual-build) once per frame in `scene_post_hook` with Frame-0 fallback to `GetSettings()->graphics` (`0xA22CB0`/`0x9E6C90`, `+0x28`/`+0x20`).
- **4 Pre-Created Quality-Tiered Samplers (`atlas.samplers[4]`)**: `2× / 4× / 8× / 16×` anisotropy created once at device init and selected live by effective quality tier (100% compatible with `dlss::DlssMipBiasCache`).
- **Post-Fog Attenuation & Warp-Coherent Hex-LOD**: world/vehicle/grass/particle shaders receive `V_0.air.x` (`cb0[20].x`, guarded by `cb0 >= 336 B`) and multiply `depth_fade` by exact stock `fog_trans = exp(-linear_depth * v0_air_density)`. Terrain/rock/tree execute warp-coherent `sample_layer_hex_lod` (1-tap planar on `Low`, 3× fewer texture taps; smooth hex→planar crossfade on `Med/High/Ultra`). `grass_vs`/`grass_fs` Bezier `arch_fade` stays untouched at `16..30 m`.
- **GTAO `Auto`, VRAM Release, & Safety Guards**: `gtao = "auto"` (new default) resolves via live quality (`Low=Off`, `Medium=Fast`, `High=Fast`, `Ultra=High`) while preserving manual `Off/Fast/High/Ultra` overrides; `contactMaxZ` scales (`0 / 32 / 56 / 72 m`); all 5 `RGBA16F` GTAO RTs are immediately released via `release_gtao_targets()` when resolved GTAO becomes `Off` (reclaiming 25–65 MB VRAM); `run_screen_space_gtao` validates `scene_tex`/`nd_tex` `TextureInfo` dims before copying and uses a bitmask check `(& kSdlShaderFmtDxil) == 0u`.
- **Background `.dtmat` Pre-Read & Zero-Stall Uploads**: spawns a Win32 worker thread during `dt_mod_init` to read `materials.dtmat` into cached RAM (`VirtualAlloc`) in parallel with game audio init, copies into the D3D12 transfer buffer via 64-bit word loops (never `ReadFile` into write-combined memory), and relies on SDL3 deferred transfer release across all GPU buffer/texture setup uploads (eliminating all startup `SDL_WaitForGPUIdle` stalls).

### DXBC `PSV0` Reflection (`parse_dxil_psv0_resources`)
In `SDL_CreateGPUShader` for DXIL fragment shaders, parses `PSV0` for BOTH:
- `space2` samplers (`rtype == 1`): bumps `num_samplers` for `+2` (1K PBR albedo + normal) and `+3` (1K PBR + `"dt.vehicle_opt"` v1 baked bevel array, with `1×1×1 (128,128,255,0)` fallback).
- `space3` constant buffers (`rtype == 2`): if `space3_cbuffers > num_uniform_buffers && space3_cbuffers <= 4`, bumps `num_uniform_buffers = space3_cbuffers`.

## 3. Pass A — On-the-Fly CPU Geometry Analyzer (`src/geo_bake.h`)

Hooks `UploadMeshToGPU` VB (`0xBF6AEE` / `0xBB0F6E`) and IB (`0xBF6B14` / `0xBB0F94`, pre-rebased global `uint32_t[]`) to compute an 8 B/vert `GeoVert8` companion vertex buffer automatically for every uploaded mesh (`offset == 0 && byte_size >= 28 && byte_size % 28 == 0 && vert_count <= 524288`):

```cpp
struct GeoVert8 {
    uint8_t convexity_inward; // 0..255: convex corner/ridge + 2-ring inward falloff
    uint8_t cavity_ao;        // 0..255: 255=open, lower=deep concave crease/recess/underbody
    uint8_t local_height;     // 0..255: normalized Y in rest-pose bounding box
    uint8_t corner_3face;     // 0..255: 3-face sharp outer corner boost
    int8_t  bent_nx, bent_ny, bent_nz; // -127..127: area-weighted smooth welded normal
    int8_t  has_geo;          // 127 (~1.0) on baked meshes, 0 on dummy fallback VB
};
```

- **Algorithm**: 0.5 mm quantized spatial vertices combined with **side-separated manifold half-edge Union-Find welding** across hard-edge splits (`HeSlot`/`HeNode` directed half-edge hash table): skips exact reversed-winding back-twins (`hn.w_opp == w_opp`) and 180° opposite thin-wall folds (`dot <= -0.92`), and guards non-manifold T-junctions (`cand_count > 1` only bridges smooth continuations `best_dot > 0.50`) so thin back-to-back double-sided vehicle plates (e.g. loader buckets) never weld opposite faces into flipped bent normals (`26.0% -> 0.00%` flipped bucket vertices on stock `machines/large_loader.mesh`). Followed by area-weighted smooth bent normal accumulation with a front-hemisphere packing guard (`dot(orig_n, bn) >= 0.25`), undirected welded-edge dihedral analysis (`signed_bend = 0.5 * dot(n0 - n1, c1 - c0)`), distinct plane triple-product (`|dot(n0, n1 × n2)|`) 3-face outer corner detection, 2-ring inward geodesic propagation (`exp(-edge_len / 0.065)`) past ink outlines, and 1-ring crevice AO bleed + welded divergence + low underbody occlusion clamped to `[0.42, 1.0]`.
- **Fast Persistent Scratch & Content-Hash Cache**: `GeoBakeScratch` reuses `VirtualAlloc` arenas across meshes with generation-stamped hash tables (`gen` invalidation, zero per-mesh `VirtualAlloc`/`VirtualFree` syscalls), compact 16 B `EdgeBucket` + `ActiveEdge[]` (replacing full `O(edge_cap)` Ring 1/2 scans), and a bounded 64-entry / 48 MiB `GeoBakeCache` keyed by 2-lane 64-bit content hash (`fnv1a64(verts, indices)`) surviving Main Menu → World reloads and freed on `DestroyGPUDevice` (`522.4 ms -> 221.7 ms` cold, `< 1 ms` cache hit on stock `large_loader.mesh`, bit-identical `0 / 1,651,432` byte diff).
- **Pipeline Vertex Layout Extension (`detect_vs_geo_layout` / `extend_vertex_input_state_geo`)**:
  - `mesh_vs` (`TEXCOORD5/6` FLOAT32, no `SV_InstanceID`): appends VB **slot 2** (`pitch=8`, `loc 5 = UBYTE4_NORM(20)` off 0, `loc 6 = BYTE4_NORM(18)` off 4). When `TEXCOORD3/4` are also declared and `vehicle-optimization` is absent (or skipped adding slot 1), also appends and binds zero-filled dummy **slot 1** (`loc 3 = USHORT2_NORM(27)` off 0, `loc 4 = BYTE4_NORM(18)` off 4).
  - `part_vs` (`TEXCOORD6/7` FLOAT32 + `SV_InstanceID`): appends VB **slot 3** (`loc 6, 7`) plus optional dummy **slot 2** (`loc 4, 5`) with the same coexistence rule.
  - Managed via `HandleMap<128, MeshGeoBinding>` + 327,680-vert zero-filled dummy VB fallback + dual-order `PassBindTracker`.

## 4. Pass D — Embedded Screen-Space GTAO, Contact Shadows & Colored Bounce

- Hooked at `scene_post_call` (`0xC2B051 -> 0xC11570` on `27184849`; `0xBE46F7 -> 0xBCBC90` on `27140130`), running prior to `dlss`/`fsr` and `stock_post` (`outline_fs`/bloom/FXAA). Reads `nd_tex` (view-space normal + linear depth) and `scene_tex` directly without touching `depth_tex` (no `depth_usage` / `depth_store` byte patches, avoiding unnecessary full-res `D32_FLOAT` store bandwidth when `dlss`/`fsr` are not enabled).
- **0.00 ms bypass**: skipped completely when `Master Enable = Off`, `GTAO & Contact = Off`, or all three Pass D strengths (`ao_strength`, `contact_strength`, `bounce_strength`) are `0.0`.
- **Pipeline** (when active):
  1. `gtao_main.hlsl` (`cs_6_2`, 8×8, half-res for Fast/High, full-res for Ultra): reads `nd_tex`, `scene_tex`, and the precomputed 64×64 2-channel toroidal void-and-cluster blue-noise LUT (`Ulichney 1993`, `sigma=1.9`, `src/blue_noise_64.h`) animated temporally across frames via toroidal offset `(px + uint2(frame * 27u, frame * 43u)) & 63u` from `aoParams.w`; computes exact slice-normalized Jimenez GTAO (`2×4` Fast/Ultra, `3×4` High, `R = 1.30 m`, grass attenuation `0.35`, using Abramowitz & Stegun minimax `fastAcos` with 0 SFU `acos` ops), 5-step sun contact shadows (`0.05..0.45 m`), and 1-tap linear-decoded colored diffuse bounce into two `RGBA16F` UAVs.
  2. `gtao_bilateral.hlsl` (`cs_6_2`, H + V): 5-tap cross-bilateral filter using a cooperative `groupshared` LDS tile cache (`12×8` H / `8×12` V, `3.84 KB`/group, cutting `SampleLevel` from `16` to `7`) with depth (`exp(-|dz| / (0.015*z + 0.02))`) and normal (`pow(saturate(N·N0), 8)`) edge-stopping.
  3. `SDL_CopyGPUTextureToTexture` (`scene_tex -> scene_copy_tex`) + fullscreen `fullscreen_vs.hlsl`/`heavy_post_apply.hlsl` pass into `scene_tex` (`LOADOP_DONT_CARE`, `STOREOP_STORE`): `GatherBlue` flat-surface depth check (2 hardware bilinear taps + 0 `exp()` on flat surfaces, exact 4-tap bilateral fallback on depth silhouettes), gamma-2.2 → linear decode, Jimenez multi-bounce colored AO with sunlit highlight protection, contact shadow darkening, bounce lift scaled by live `PostApplyCB` strengths (`ao_strength`, `contact_strength`, `bounce_strength` in `[0.0..1.5]`), linear → gamma-2.2 re-encode, and bit-for-bit sky passthrough.

### Vehicle & World Material Polish & GPU Optimization Invariants
- **Branch-free inner shader paths & seamless triplanar**: patched vehicle shaders (`mesh_fs`, `part_fs`, etc.) use **6-tap local triplanar on primary finish + 3-tap seamless local-normal triplanar on Layer 20 (`heavy-wear-masks`)** (`9` helper / `10` total `SampleGrad` ops, `-212` IR instructions vs prior planar `wear`/`chrome` split, zero hard 45° `project_plane_uv` seams on curved bucket interiors), share `env_raw` across specular and clearcoat (at most 2× `EvalProceduralSkyEnv` per pixel instead of 3×), and use lean 2-plane `value_noise` macro breakup. Terrain, sheet, culvert, and rock shaders use smooth 3-axis triplanar projection with C1 branch-tapered plane skip (exact zero wall cost on flat ground `<= 22°`, smooth blends across 45° cliff lips and curved vertical corners), reconstructed smooth object-local normals on rotated rocks/trees, `ddx_fine`/`ddy_fine` derivatives, shadow-independent unlit surface-albedo classification with illumination-chroma-preserving transfer + neutral-stone guard (eliminating reddish-brown mud cast on shadowed rock, gravel, roads, and grass), symmetric top-3 height-interlocked terrain layer blending across independent dry-earth, damp-earth, gravel, cliff-rock, and needle-litter slots (eliminating binary dry/damp snaps and 50/50 hex-vs-planar pops), calmer cliff rock/shale strata rotation, and pre-detail terrain smoothing (pure smooth vertex normals on cliff lips with a widened `±0.16` ramp instead of flat per-triangle `min()` snaps, C1-feathered 2×2 grid-cell material transitions replacing binary winner-take-all cutouts, and attenuated coarse 3D-Voronoi cliff-facet shards). Only warp-uniform `cb3` early-outs (`hp_weights.x <= 0.001` and `hp_extra.x <= 0.001`) branch, avoiding Turing warp divergence and VGPR pressure regressions while giving near-zero overhead when toggled `Off` or `Target Look`.
- **Zero white dots, grazing fireflies, or chalky bucket wear**:
  - Spotless 1K vehicle tiles (`enamel`, `powder-coat`, `rubber`, `bare-steel` in `author_materials.py`, zero baked silver paint chips/flecks) paired with continuous organic Layer 20 micro-chip and directional earth-drag masks (`BC7 PSNR 44.8–47.3 dB`).
  - Removed `tile_chip` and `fine_flake` white-dot triggers in `heavy_vehicle.hlsl`; switched local/world screen-space derivatives to `ddx_fine`/`ddy_fine`; bounded `cotangent_plane_delta <= 0.75` (`heavy_common.hlsl`) and clamped grazing `NoV >= 0.05` / `NoV_flat >= 0.04` to prevent GGX/Fresnel fireflies.
  - Added shader-side `bent_valid` front-hemisphere check, `open_outer = smoothstep(0.62, 0.86, geo_ao)` (excludes concave inner bucket creases from convex wear), `vert_coh = smoothstep(0.88, 0.985, bent_len)` (prevents smeared diagonal wear across wide low-poly plates), `lower_work` height gating (keeps upper cab roofs clean), subtle dark-iron charcoal lift (`0.036, 0.038, 0.042` lin) + `cavity_ao >= 0.44` floor for readable shaded bucket interiors, and role-aware burnished metals (warm brushed steel `0.44, 0.42, 0.39` lin on enamel; dark burnished gunmetal `0.165, 0.172, 0.184` lin on dark powder-coat/buckets instead of chalky white).
- **Opt-in frame-time telemetry**: setting `DT_HEAVY_BENCH=1` logs rolling 180-frame QPC `mean_us`/`p50_us`/`p95_us` windows (`BENCH_WINDOW`) to `dt_mod_loader.log`; when unset, the hot loop skips QPC entirely.

## 5. Live UI, Presets & Dual-Build Hooks

- Synchronized controls in **Settings → Graphics** and **ESC / Main Menu → MOD SETTINGS → HEAVY SHADERS**, saved atomically to `<game_dir>/dt_heavy_shaders.toml` (including `[heavy_shaders].quality_scaling = "auto"|"ultra"`, `gtao = "auto"|"off"|"fast"|"high"|"ultra"`, and `grass = true|false`; older TOML files without `grass` derive `grass_enable` from `world == cohesive_1k`), overrideable via `DT_HEAVY_SHADERS=full|target|vehicles_ao|vehicles|off`.
- Presets: `Full Heavy` *(default, `gtao = auto`, `quality_scaling = auto`, `world = cohesive_1k`, `grass = true`)*, `Target Look (Stock Foliage)` (`gtao = auto`, `world = stock`, `grass = false`), `Vehicles + AO` (`gtao = auto`, `world = ground_only`, `grass = false`), `Vehicles Only` (`gtao = off`, `world = stock`, `grass = false`), `Off (Stock)`.
- Compact tuning controls in **MOD SETTINGS → HEAVY SHADERS** (`Quality Scaling`: `Auto (Follow Graphics)` / `Full (Ultra)`, `GTAO & Contact`: `Auto (Follow Graphics)` / `Off` / `Fast` / `High` / `Ultra`, `Specular Strength`, `GTAO Strength`, `Contact Shadows`, `Color Bounce`).
- Instant 1-frame updates via `cb3` / `PostApplyCB` for `Master`, `Quality Scaling`, `GTAO`, `Vehicle PBR`, `Edge Wear`, `Glass Polish`, `Outline Polish`, stock `Low ↔ Ultra` quality changes, and all four tuning strengths (zero shader reloads on quality switching); changes to `World Materials` or effective `Grass` schedule a clean frame-boundary `ReloadSceneShaders` at `ImGui::Render`.
- **Default v5 Arching 3D Grass Blades**: Built from `veg-grass-blades` (layer 10, `blade_sheet: true`) + `grass_vs.dxil` (360° tuft splay + gravity bow) + `grass_fs.dxil`/`grass_tuft_fs.dxil` (`DT_BLEND_MODE = 9`, `hp_extra.w` grass gate, Bezier arch silhouette, unclipped `scrub_vs` canopy layer 9, root weave layer 15, sunlit tip translucency, and world-locked macro meadow dapple). Can be toggled `On` / `Off` independently of `World Materials`.

| Hook / Patch | Type | Build `27184849` | Build `27140130` |
|---|---|---|---|
| `UploadMeshToGPU -> UploadBuffer(verts)` | `hook_call` (chained) | `0xBF6AEE -> 0x13563C0` | `0xBB0F6E -> 0x12E3580` |
| `UploadMeshToGPU -> UploadBuffer(indices)` | `hook_call` (chained) | `0xBF6B14 -> 0x13563C0` | `0xBB0F94 -> 0x12E3580` |
| `ReadShader` (×2) | `hook_call` (chained) | `0x1358117`, `0x135824D -> 0x13577C0` | `0x12E5137`, `0x12E525D -> 0x12E47E0` |
| `ScenePost` (pre-post GTAO + renderer capture) | `hook_call` (chained) | `0xC2B051 -> 0xC11570` | `0xBE46F7 -> 0xBCBC90` |
| `ImGui::Render` (×4, frame-boundary reload) | `hook_call` (chained) | `0x7BF612`, `0x7CB05A`, `0x82FF5E`, `0x842363 -> 0x18152F0` | `0x78E8F2`, `0x798BDA`, `0x7F7508`, `0x8083B3 -> 0x17A1FB0` |
| SDL3 GPU thunks (9 chained hooks) | `hook_sdl_thunk` | `td=0x73200, sd=0x780E0` | `td=0x0, sd=0x0` |
