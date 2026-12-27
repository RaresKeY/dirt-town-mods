# Dirt Town Heavy Shaders & Materials (`mods/heavy-shaders/`)

Standalone clean-room Win64 runtime plugin (`heavy_shaders.dll`, priority `38`, conflicts with `materials`) for **Dirt Town** (Steam App `5275590`, Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`).

## Features

1. **Pass A — On-the-Fly CPU Geometry Analyzer (`geo_bake.h`)**:
   - Hooks `UploadMeshToGPU` (VB + IB) automatically for every uploaded vehicle and prop mesh (stock, optimized, or custom modded).
   - Welds split hard-edge vertices on a `0.5 mm` grid, deduplicates cyclic triangles, computes signed convex outer edges vs. concave inner creases, detects 3-face sharp outer corners, runs 2-ring inward geodesic propagation (`exp(-edge_len / 0.065)`) so edge wear reaches cleanly 2–10 cm past black ink outlines, computes crevice cavity AO and normalized rest-pose height, and packs smooth area-weighted bent normals into an 8 B/vert `GeoVert8` companion GPU vertex buffer.
   - Automatically extends `mesh_vs` (slot 2) and `part_vs` (slot 3) vertex layouts via DXBC `ISG1` inspection, and cooperates seamlessly with `vehicle-optimization` (`"dt.vehicle_opt"` v1) both when loaded together and in standalone mode.

2. **Pass B/C — Live `HeavyParams` (`cb3`), 1K BC7 PBR Atlas & v5 3D Grass Blades**:
   - Reflects DXBC `PSV0` for both `space2` samplers (`+2` PBR atlas / `+3` PBR + baked bevels) and `space3` constant buffers (`cb3`).
   - Streams `.dtmat` v2 (BC7) and v1 (RGBA8) atlases with a neutral fallback and pushes the 32-byte `HeavyParams` struct to fragment uniform slot 3 every frame for instant zero-reload toggles.
   - Defaults to **v5 arching turf-harmonized 3D grass blades** (`grass_vs`, `grass_fs`, `grass_tuft_fs` with 360° tuft splay, Bezier arch silhouette, root weave, sunlit tip glow, and unclipped shrubs) with its own independent live **`Grass` (`On` / `Off`)** toggle.

3. **Pass D — Embedded Screen-Space GTAO + Sun Contact Shadows + Colored Diffuse Bounce**:
   - Four clean-room SM 6.2 shaders compiled via DXC and embedded directly into `heavy_shaders.dll`:
     - `gtao_main.hlsl` (`cs_6_2`): Jimenez horizon-based GTAO (`R = 1.30 m`, grass softening), 5-step short-range sun contact shadows (`0.05..0.45 m`), and 1-tap colored diffuse bounce using a 64×64 2-channel toroidal void-and-cluster blue-noise LUT (`Ulichney 1993`, `sigma=1.9`) animated across frames.
     - `gtao_bilateral.hlsl` (`cs_6_2`): separable H + V 5-tap depth + normal cross-bilateral denoiser.
     - `fullscreen_vs.hlsl` + `heavy_post_apply.hlsl` (`vs_6_2` / `ps_6_2`): bilateral-aware half-res upsample, gamma-2.2 -> linear decode, multi-bounce colored AO, contact darkening, bounce lift, and linear -> gamma-2.2 re-encode with exact sky passthrough.
   - When `Master Enable = Off` or `GTAO & Contact = Off`, all compute/copy/apply dispatches are skipped completely (`0.00 ms` GPU overhead).

4. **Synchronized Live UI, Tuning Strengths & Persistence**:
   - Available in both **Settings → Graphics** and **ESC / Main Menu → MOD SETTINGS → HEAVY SHADERS** (which also exposes compact live strength tuning for `Specular Strength`, `GTAO Strength`, `Contact Shadows`, and `Color Bounce`).
   - Controls: `Heavy Shaders` preset (`Full Heavy` *(default)*, `Target Look (Stock Foliage)`, `Vehicles + AO`, `Vehicles Only`, `Off (Stock)`), `Master Enable`, `GTAO & Contact`, `Vehicle PBR`, `Edge Wear`, `Glass Polish`, `World Materials`, independent **`Grass`** (`On` / `Off`), and `Outline Polish`.
   - Publishes lightweight `"dt.heavy_shaders"` v1 status service so `outlines.dll` dynamically switches back to its fast optimized paths whenever Heavy Shaders is `Off` or `Outline Polish = Stock`.
   - Persisted atomically to `<game_dir>/dt_heavy_shaders.toml` and overrideable via `DT_HEAVY_SHADERS=full|target|vehicles_ao|vehicles|off`.

## Build & Test

```bash
# Build freestanding Win64 DLL (requires Clang, LLD, llvm-dlltool, and DXC v1.10.2611)
python3 mods/heavy-shaders/build.py \
  --dxc /path/to/dxc \
  --out /tmp/heavy_shaders.dll

# Run host ASan+UBSan unit test suite
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -Imods/heavy-shaders/src \
  mods/heavy-shaders/src/heavy_core.cpp \
  mods/heavy-shaders/tests/test_heavy_shaders.cpp \
  -o /tmp/test_heavy_shaders && /tmp/test_heavy_shaders
```
