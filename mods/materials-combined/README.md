# Dirt Town 1K Combined PBR Materials

Full 20-surface 1K PBR material and shader overhaul for Dirt Town (Steam build `27140130`).

## Features

- **25 shaders upgraded**:
  - **Terrain & Earth** (`terrain_fs`, `terrain_fs_sheet`, `terrain_culvert_fs`, `sheet_fs`, `rock_fs`, `grain_fs`, `clod_fs`): dry/damp earth, gravel, meadow needle-litter turf, shale, rock, and soil clods with 4 contrast-matched non-repeating 1K variant slices and single-pass sharp height-interlocked hex-tiling (per-vertex variant routing + variance-preserving contrast/normal restoration, breaking grid periodicity by >98% while preserving full 1-tap crispness).
  - **Motion-Locked Particle Geometry** (`clod_vs`, `clump_vs`, `grain_vs`) + `dust_fs`, `g_grain_fs`: soil clods and loose gravel particles stay locked to surface grain as bulldozers and loaders push earth.
  - **Clean 1K Vehicles & Foliage** (`mesh_*`, `part_*`, `skin_tex_*`, `tree_*`, `log_fs`, `grass_*`): painted enamel, powder coat, bare steel, rubber tracks/tires, pine needles, canopy, birch/pine bark, and grass tufts.
- **Mipmapped 1K GPU PBR Atlas (`materials.dtmat`)**: 1024×1024×20 `Texture2DArray` with full 11-level mip chain, sampled with 8× anisotropic filtering.
- **Live Settings → Graphics Controls**: Toggle **Textures (`On` / `Off`)** on the next frame with zero shader reload, or switch between installed material packs live in **Settings → Graphics → Materials**.
- **Clean-room delta distribution**: Ships compact `.dxilpatch` delta files (`DTDP0001`) + original `materials.dtmat`; reconstructs `.dxil` locally from your verified Steam `shaders/*.dxil` without redistributing stock game files.

## AI-Generated Media Disclosure

The 20 seamless 1024×1024 PBR surface texture tiles packed into `materials.dtmat` were created using AI-assisted image generation workflows and locally processed into seamless, color-calibrated, mipmapped normal/roughness/metallic/albedo GPU arrays. If you prefer a 100% zero-AI-media upgrade, install **Dirt Town Procedural Surface Shaders** (`surface-shaders`) instead.

## Requirements

1. **Dirt Town Native Mod Loader** (`version.dll` runtime host)
2. **Dirt Town Material & Shader Runtime** (`material-runtime`)
