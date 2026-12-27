# Dirt Town Materials & Shaders

All-in-one visual overhaul plugin and shader pack (`materials.dll` + 32 1K PBR shaders (30 on Legacy) + 2 stock-input vehicle vertex variants + 7 pure-HLSL procedural ground shaders + 20-layer 1K GPU PBR atlas `materials.dtmat`) for **Dirt Town** (Steam Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`). Loaded by the Dirt Town Native Mod Loader (`version.dll`, ABI v1).

## What's Included in One Mod

- **Ground & Terrain (`1K PBR` / `Procedural` / `Off`)**: Single-pass sharp height-interlocked hex anti-tiled 1K terrain, dirt, gravel, meadow turf, rock, and culvert surfaces (zero repeating grid, mip-safe normal survival), or pure-HLSL procedural ground shading with zero atlas overhead.
- **Vehicles & Props (`1K PBR` / `Off`)**: Clean satin/enamel paint, bare steel, rubber tires, and equipment parts with realistic micro-wear (preserves Dirt Town's dynamic dirt coat).
- **Foliage & Trees (`1K PBR` / `Off`)**: 1K pine needles, deciduous canopy, birch/pine bark, and felled logs (`tree_fs`, `tree_fade_fs`, `log_fs`).
- **Grass (`1K PBR` / `Off`, default `1K PBR`)**: Independent live toggle for v5 arching turf-harmonized 3D grass blades (`grass_vs` 360° tuft splay + gravity bow, `grass_fs` / `grass_tuft_fs` 4-blade strip sheet with Bezier arch silhouette, blade-locked root weave, sunlit tip translucency, and unclipped `scrub_vs` canopy shrubs). Set to `Off` to revert grass to stock while keeping trees, ground, and vehicles active.
- **Particles & Soil (`1K PBR` / `Procedural` / `Off`)**: Motion-locked textured 3D soil clods, grains, clumps, and airborne dust clouds.
- **Instant `Textures` Toggle (`On` / `Off`)**: Zero-reload next-frame GPU bypass swap persisted to `settings.textures.toml` (`DT_TEXTURES=on|off`).
- **One-Click Presets (`Materials`)**: Switch live between **1K Combined PBR**, **1K Vehicles & Foliage**, **Procedural Shaders**, **Custom**, and **Off (Stock)** (`DT_MATERIAL_PACK=combined|vehicles|procedural|off`).

## In-Game Controls

All toggles are synchronized in real time across two locations:
1. **Settings → Graphics** — instant `Textures`, `Materials` preset, and all 5 per-category toggles (`Ground & Terrain`, `Vehicles & Props`, `Foliage & Trees`, `Grass`, `Particles & Soil`).
2. **ESC Pause Menu / Main Menu → `MOD SETTINGS`** — dedicated Dirt Town paper-card submenu hosting **MATERIALS & SHADERS** alongside other mods' live settings (`Outlines`, `Display`, etc.).

Settings persist automatically to `<game_dir>/dt_materials.toml` and `settings.textures.toml`. Selecting any 1K option automatically ensures `Textures = On` so textures are never silently bypassed.

## Clean-Room & AI Media Disclosure

- **Zero stock shader redistribution**: All modified DXIL shaders are distributed as verified `DTDP0001` bit-shifted delta patches (`patches/*.dxilpatch`, `clean_patches/*.dxilpatch` and `patches_procedural/*.dxilpatch`) and reconstructed locally against your own Steam installation. Stock `shaders/*.dxil` files on disk are never overwritten.
- **AI-assisted 1K texture tiles**: The 20-layer 1024×1024 `materials.dtmat` GPU PBR atlas uses AI-assisted seamless texture tiles baked into mipmapped albedo+height and tangent-normal+roughness+metallic arrays. The 7 procedural ground/soil shaders under `patches_procedural/` are 100% hand-authored HLSL math with zero AI-generated media.

Standalone installations use the stock vertex layout for vehicle meshes and parts. The same vehicle material shaders still run. With Vehicle Optimization enabled, Materials automatically selects its companion UV and tangent inputs for baked bevels. Reinstall the entire pack when upgrading so the loader can reconstruct both variants from `clean_patches/`.

## Building From Source

```bash
python3 mods/materials/build.py --out materials.dll
```

Requires only Clang + LLD (`clang`, `clang++`, `llvm-dlltool`, `lld-link`). Zero game files and zero Windows SDK headers are needed to build `materials.dll`.
