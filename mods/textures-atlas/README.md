# Dirt Town 1K Vehicles, Foliage & Particles

1K PBR texture & shader pack for Dirt Town vehicles, trees, grass, logs, and dust/grain particles (Steam build `27140130`).

## Features

- **15 textured surface shaders**: vehicles & parts (`mesh_fs`, `mesh_fade_fs`, `mesh_paint_fs`, `mesh_paint_fade_fs`, `part_fs`, `part_fade_fs`), skinned meshes (`skin_tex_fs`, `skin_tex_fade_fs`), trees & logs (`tree_fs`, `tree_fade_fs`, `log_fs`), grass (`grass_fs`, `grass_tuft_fs`), and particles (`dust_fs`, `g_grain_fs`).
- **Mipmapped 1K GPU PBR atlas (`materials.dtmat`)**: 1024×1024×20 `Texture2DArray` with full 11-level mip chain (albedo+height `RGBA8_SRGB` and tangent-space normal+roughness+metallic `RGBA8_UNORM`), sampled with 8× anisotropic filtering.
- **Instant in-game toggle**: Toggle **Settings → Graphics → Textures** (`On` / `Off`) with zero shader reload.
- **Pairs with Procedural Surface Shaders**: Leaves the 7 ground/terrain shaders untouched so you can pair this pack with `surface-shaders` (or use `materials-combined` for full 1K PBR terrain as well).
- **Clean-room delta distribution**: Ships compact `.dxilpatch` delta files (`DTDP0001`) + original `materials.dtmat`; reconstructs `.dxil` locally from your verified stock shaders without redistributing stock game files.

## AI-Generated Media Disclosure

The 1024×1024 seamless PBR texture tiles packed into `materials.dtmat` were created using AI-assisted image generation workflows and locally processed into seamless, color-calibrated, mipmapped normal/roughness/metallic/albedo GPU arrays. If you prefer a 100% zero-AI-media visual upgrade, use **Dirt Town Procedural Surface Shaders** (`surface-shaders`) instead.

## Requirements

1. **Dirt Town Native Mod Loader** (`version.dll` runtime host)
2. **Dirt Town Material & Shader Runtime** (`material-runtime`)
