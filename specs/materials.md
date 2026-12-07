# Material & Shader Runtime and Visual Packs Spec

## Scope

Clean-room shader-override runtime (`mods/material-runtime/` -> `material_runtime.dll`), bit-shifted DXIL delta patcher (`loader/dxilpatch.py`), and three separate visual shader/material packs (`mods/surface-shaders/`, `mods/textures-atlas/`, `mods/materials-combined/`) targeting Dirt Town Steam Build `27184849` with backwards compatibility for Build `27140130` (via per-build `<stem>.27140130.dxilpatch` deltas for the 6 shaders that changed between `27140130` and `27184849`, and shared `<stem>.dxilpatch` deltas for the 19 unchanged shaders).

## Clean-Room Distribution Boundary

- **Zero stock shader redistribution**: Stock `shaders/*.dxil` bytecode is never committed to Git or bundled into release ZIPs.
- **Local reconstruction (`DTDP0001`)**: `loader/dxilpatch.py` encodes modified shaders as LSB-first bit-shifted copy/literal zlib deltas against verified stock `shaders/*.dxil` (verified by both stock input SHA-256 and exact target output SHA-256). During `deploy_to_steam()` (or standalone `install.py`), the loader reconstructs `<game_dir>/mods/<pack>/shaders/*.dxil` locally from the player's own Steam installation while leaving stock `shaders/*.dxil` untouched on disk.
- **Zero-AI vs AI-Media separation**:
  - `surface-shaders` (7 ground/terrain shaders, no atlas) is 100% hand-authored HLSL math with zero AI-generated media.
  - `textures-atlas` (15 vehicle/foliage/particle shaders + 1K×20 `materials.dtmat`) and `materials-combined` (25 shaders including single-pass sharp height-interlocked hex anti-tiled terrain with per-vertex variant routing + motion-locked particle VS + 1K×20 `materials.dtmat` with mip-safe normal survival) explicitly disclose AI-assisted 1K PBR tile generation in their READMEs.
- **Automated Visual-Quality & Anti-Tiling Laws**: Offline visual-quality and anti-tiling regression checks enforce 6 laws across every release (zero 2×2 tile repeats & distinct variants, mip-64 albedo contrast floors, `>=55%` mip-64 normal survival with zero 1-px noise collapse, single-pass hex sharpness `>=92%` + periodic grid autocorrelation drop `>=65%`, static HLSL ban on double-hex variant blur, and live D3D12 Flower Hill parity vs `v3-1k`).

## Material & Shader Runtime (`mods/material-runtime/` -> `material_runtime.dll`)

- **ABI & Packaging**: Freestanding Win64 PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, priority `60`), zero collision with `mods/ingame-control/` (`[MODS]` / `F6`).
- **Hooks**:
  - Shader file reads: chainable `api->hook_call(0x12E5137, 0x12E47E0)` and `api->hook_call(0x12E525D, 0x12E47E0)` redirecting matching `.dxil` stems in priority order from `<game_dir>/mods/<pack>/shaders/` per `<game_dir>/dt_materials.toml` (overrideable via `DT_MATERIAL_PACK=<id|off>`).
  - Renderer capture: leaf x64 stub `dt_mat_capture_renderer` chained on `0xBE46F7 -> 0xBCBC90`.
  - Chainable SDL3 GPU hooks (`api->hook_sdl_thunk`): `SDL_CreateGPUShader` (`0x135C1D0`/`0x1AE5288`), `SDL_ReleaseGPUShader` (`0x135E930`/`0x1AE65D8`), `SDL_CreateGPUGraphicsPipeline` (`0x135C1B0`/`0x1AE5278`), `SDL_ReleaseGPUGraphicsPipeline` (`0x135E910`/`0x1AE65C8`), `SDL_BindGPUGraphicsPipeline` (`0x135BE20`/`0x1AE50B0`), `SDL_DestroyGPUDevice` (`0x135C410`/`0x1AE53A8`). Detects fragment shaders declaring `+2` extra `space2` samplers via DXBC `PSV0` reflection, uploads mipmapped `materials.dtmat` (`RGBA8_SRGB` albedo+height + `RGBA8_UNORM` normal+roughness+metallic) + 8× anisotropic sampler + 1×1×32 bypass texture, and binds per pipeline.
  - Frame-boundary live reload: chained `ImGui::Render` (`0x78E8F2`, `0x798BDA`, `0x7F7508`, `0x8083B3` -> `0x17A1FB0`) runs `SDL_WaitForGPUIdle` + atlas reload + `0xBD4040` (`dt_stock_reload_scene_shaders`).
  - Settings → Graphics composable rows (`api->register_graphics_row`): **Textures (`On` / `Off`)** (instant next-frame bypass swap persisted to `settings.textures.toml`, respects `DT_TEXTURES=on|off`) and **Materials** (live pack switcher persisted to `dt_materials.toml`).
