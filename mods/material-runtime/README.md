# Dirt Town Material & Shader Runtime

Core runtime plugin (`material_runtime.dll`) for the Dirt Town Native Mod Loader (`version.dll`, ABI v1). Required by Dirt Town procedural surface shader packs and 1K PBR texture/material packs.

## What It Does

- **Non-destructive shader redirection**: Intercepts Dirt Town's DXIL shader file reads at runtime and resolves overrides from `<game_dir>/mods/<pack>/shaders/*.dxil` in priority order (`dt_materials.toml`). Stock `shaders/*.dxil` files on disk are never overwritten.
- **1K GPU Texture2DArray atlas streaming (`materials.dtmat`)**: Detects fragment shaders declaring two extra `space2` samplers via DXBC `PSV0` reflection, uploads the active pack's mipmapped `materials.dtmat` (`RGBA8_SRGB` albedo+height and `RGBA8_UNORM` tangent normal + roughness + metallic) onto D3D12, and binds both arrays automatically per pipeline with 8x anisotropic filtering.
- **Live Settings → Graphics controls**:
  - **Textures (`On` / `Off`)**: Instant next-frame swap to a 1x1x32 bypass texture with zero shader reload, persisted atomically to `settings.textures.toml` (supports `DT_TEXTURES=on|off`). Switching **Textures** to `On` when `Materials` is `Off (Stock)` or on a non-atlas pack automatically selects the highest-priority 1K atlas pack.
  - **Materials**: Switch between installed shader/material packs or `Off (Stock)` live in-game with a safe frame-boundary reload (`SDL_WaitForGPUIdle` + atlas refresh + scene shader rebuild; supports `DT_MATERIAL_PACK=<id|off>`). Selecting any 1K atlas pack automatically enables **Textures (`On`)** so textures are never silently bypassed, and when **Textures** is manually `Off` the active atlas pack displays `<Pack> (Off)`.
- **Composable coexistence**: Chains cleanly alongside `dlss`, `fsr`, `outlines`, `resolution-picker`, `tow-optimization`, `ingame-control`, and other ABI v1 plugins.

## Building From Source

```bash
python3 mods/material-runtime/build.py --out material_runtime.dll
```

Requires only Clang + LLD (`clang`, `clang++`, `llvm-dlltool`, `lld-link`). Zero game files and zero Windows SDK headers are needed.
