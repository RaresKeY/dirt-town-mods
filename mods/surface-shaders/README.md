# Dirt Town Procedural Surface Shaders

Pure-HLSL procedural ground and terrain surface detail pack for Dirt Town (Steam build `27140130`).

## Features

- **7 procedural surface shaders**: `terrain_fs`, `terrain_fs_sheet`, `terrain_culvert_fs`, `sheet_fs`, `grain_fs`, `clod_fs`, `rock_fs`.
- **Zero texture atlas overhead**: Adds fine soil granularity, rock strata micro-relief, slope contrast, and wet/dry earth shading using math alone — no extra VRAM atlas required.
- **Zero AI-generated media**: 100% hand-authored HLSL math.
- **Clean-room delta distribution**: Ships only compact `.dxilpatch` delta files (`DTDP0001`). During install, the Native Mod Loader reconstructs the modified `.dxil` shaders locally from your own verified Steam `shaders/*.dxil` into `<game_dir>/mods/surface-shaders/shaders/`, leaving stock game files completely untouched.
- **Composable**: Can run alone for a lightweight procedural ground upgrade, or alongside `textures-atlas` (vehicles, foliage & particles), `dlss`, `fsr`, `outlines`, and other ABI v1 plugins.

## Requirements

1. **Dirt Town Native Mod Loader** (`version.dll` runtime host)
2. **Dirt Town Material & Shader Runtime** (`material-runtime`)

## Installation

1. Open **Dirt Town Native Mod Loader**.
2. Click **Import Mod ZIP…** and select `dirt-town-material-runtime-*.zip` and `dirt-town-surface-shaders-*.zip`.
3. Check **Dirt Town Procedural Surface Shaders** (automatically enables **Dirt Town Material & Shader Runtime**).
4. Click **Apply to Steam**.
