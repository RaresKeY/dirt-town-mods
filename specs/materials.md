# Unified Materials & Shaders Spec (`mods/materials/`)

## Scope

Unified clean-room visual plugin + dual-set shader pack (`mods/materials/` -> `materials.dll` + 25 PBR `.dxilpatch` deltas + 7 pure-HLSL procedural ground `.dxilpatch` deltas + single shared 20-layer 1K `materials.dtmat`) targeting Dirt Town Steam Build `27184849` with backwards compatibility for Build `27140130` (via per-build `<stem>.27140130.dxilpatch` deltas for shaders that changed between `27140130` and `27184849`).

## Clean-Room Distribution Boundary

- **Zero stock shader redistribution**: Stock `shaders/*.dxil` bytecode is never committed to Git or bundled into release ZIPs.
- **Local reconstruction (`DTDP0001`)**: `loader/dxilpatch.py` encodes modified shaders as LSB-first bit-shifted copy/literal zlib deltas against verified stock `shaders/*.dxil` (verified by both stock input SHA-256 and exact target output SHA-256). During `deploy_to_steam()` (or standalone `install.py`), the loader reconstructs `<game_dir>/mods/materials/shaders/*.dxil` (25 PBR shaders) and `<game_dir>/mods/materials/shaders_procedural/*.dxil` (7 procedural ground shaders) locally from the player's own Steam installation while leaving stock `shaders/*.dxil` untouched on disk.
- **Zero-AI vs AI-Media separation**:
  - `patches_procedural/` (7 ground/terrain/soil shaders, no atlas) is 100% hand-authored HLSL math with zero AI-generated media; selecting the **Procedural Shaders** preset disables the 1K GPU atlas upload cleanly.
  - `patches/` (25 PBR shaders including single-pass sharp height-interlocked hex anti-tiled terrain with per-vertex variant routing + clean 1K vehicle finishes + 1K foliage/bark/grass + motion-locked particle VS + single shared 1K×20 `materials.dtmat` with mip-safe normal survival) explicitly discloses AI-assisted 1K PBR tile generation in `mods/materials/README.md`.
- **Automated Visual-Quality & Anti-Tiling Laws**: Offline visual-quality and anti-tiling regression checks enforce 6 laws across every release (zero 2×2 tile repeats & distinct variants, mip-64 albedo contrast floors, `>=55%` mip-64 normal survival with zero 1-px noise collapse, single-pass hex sharpness `>=92%` + periodic grid autocorrelation drop `>=65%`, static HLSL ban on double-hex variant blur, and live D3D12 Flower Hill parity vs `v3-1k`).

## Unified Runtime (`mods/materials/` -> `materials.dll`)

- **ABI & Packaging**: Freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, priority `60`), hybrid `plugin` + `shader_pack` schema-v2 manifest (`mod.json`). Preserves user `[toggles]` in `<game_dir>/dt_materials.toml` across desktop re-deploys.
- **Per-Category Live Toggles & Presets (`material_core.{h,cpp}`)**:
  - **Textures (`On` / `Off`)**: Instant zero-reload next-frame swap to a 1×1×32 bypass texture persisted to `settings.textures.toml` (`DT_TEXTURES=on|off`). Shows `Off (no atlas)` when no category uses `1K PBR`, and auto-activates `1K Combined PBR` when toggled `On` from `Procedural Shaders` or `Off (Stock)`.
  - **Materials Preset**: `1K Combined PBR`, `1K Vehicles & Foliage`, `Procedural Shaders`, `Off (Stock)`, or `Custom` (auto-detected whenever categories are mixed); displays `<Preset> (Off)` when bypassed (`DT_MATERIAL_PACK=combined|vehicles|procedural|off`).
  - **Ground & Terrain**: `1K PBR` / `Procedural` / `Off` (`terrain_fs`, `terrain_fs_sheet`, `terrain_culvert_fs`, `rock_fs`, `sheet_fs`).
  - **Vehicles & Props**: `1K PBR` / `Off` (`mesh*`, `part*`, `skin_tex*`).
  - **Foliage & Trees**: `1K PBR` / `Off` (`tree*`, `log_fs`, `grass*`).
  - **Particles & Soil**: `1K PBR` / `Procedural` / `Off` (`clod_vs/fs`, `clump_vs`, `grain_vs/fs`, `g_grain_fs`, `dust_fs`; procedural mode overrides only stock-VS-compatible `clod_fs`/`grain_fs`).
  - Selecting any `1K PBR` category or preset automatically enables `Textures = On` so textures are never silently bypassed.
- **Synchronized UI Locations**:
  - Registered in **Settings → Graphics** (`api->register_graphics_row`) AND in the native **ESC Pause Menu / Main Menu → `MOD SETTINGS`** submenu (`api->register_mod_settings_section("MATERIALS & SHADERS", ...)`).
- **Hooks** (dual-build table supporting Steam Build `27184849` and Build `27140130`):
  - Shader file reads: chainable `api->hook_call` (`0x1358117`/`0x135824D -> 0x13577C0` on `27184849`; `0x12E5137`/`0x12E525D -> 0x12E47E0` on `27140130`).
  - Renderer capture: leaf x64 stub `dt_mat_capture_renderer` chained on `0xC2B051 -> 0xC11570` (`27184849`) / `0xBE46F7 -> 0xBCBC90` (`27140130`).
  - Chainable SDL3 GPU hooks (`api->hook_sdl_thunk`, shifted by `td=0x73200`/`sd=0x780E0` on `27184849`): `SDL_CreateGPUShader`, `SDL_ReleaseGPUShader`, `SDL_CreateGPUGraphicsPipeline`, `SDL_ReleaseGPUGraphicsPipeline`, `SDL_BindGPUGraphicsPipeline`, `SDL_DestroyGPUDevice` (`256` shader / `512` pipeline tracking tables + `Textures=On <-> Off` bind transition logging).
  - Frame-boundary live reload: chained `ImGui::Render` (`0x7BF612`/`0x7CB05A`/`0x82FF5E`/`0x842363 -> 0x18152F0` on `27184849`; `0x78E8F2`/`0x798BDA`/`0x7F7508`/`0x8083B3 -> 0x17A1FB0` on `27140130`) runs `SDL_WaitForGPUIdle` + atlas refresh + `dt_stock_reload_scene_shaders` (`0xC19E80` on `27184849`; `0xBD4040` on `27140130`).

