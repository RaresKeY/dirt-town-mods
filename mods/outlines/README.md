# Dirt Town Outline Toggle & Core Optimization

Standalone native runtime plugin (`outlines.dll`) for **Dirt Town** (Steam App `5275590`).

Defaults world black ink outlines to **Off** on fresh installs (with a zero-cost `O(1)` render-target bypass) and optimizes the core GPU outline pass for both **Off** and **On** gameplay while keeping exact functional and visual parity across main scenes, interactive hover rings, the 3D aim dot, and vehicle cab mirrors. Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Heavy Shaders, Materials, Core Optimizations, Tow-Chain Optimization, Resolution Picker, and vehicle mods.

![Dirt Town outline optimization Round 3 GPU benchmarks, telemetry table, and 4K visual parity captures](outlines-benchmarks.png)

## Features

- **Off by Default**: Starts with world outlines **Off** when no `settings.outlines.toml` or `DT_OUTLINES` override is present.
- **Live Synchronized UI**: Adds an **Outlines** (`Off` / `On`) dropdown to both **Settings → Graphics** and **ESC Pause Menu / Main Menu → `MOD SETTINGS` → `OUTLINES`** that switches on the next frame with zero shader reload or stutter, persisted atomically to `settings.outlines.toml` beside `settings.machine.toml`.
- **Core Outline Pass Optimization (Paths 0–3 + 2Q)**:
  - **Path 0 (`BypassSwap`)**: When Outlines are Off and no hover ring or 3D aim dot is active, skips the GPU outline pass completely (`0 µs`) via an intra-pass `O(1)` render-target pointer swap, restored cleanly at `composite` so temporal upscalers (DLSS/DLAA/FSR) never see a texture swap across frames.
  - **Path 1 (`OffHoverInPlace`)**: When Outlines are Off and a hover ring or 3D aim dot is active, blends only ring/aim-dot pixels directly into the lit target using hardware premultiplied blending (`ONE`, `ONE_MINUS_SRC_ALPHA`) with a single wave-coherent 8-tap gate that discards >99% of pixels without reading the lit color buffer.
  - **Path 2 (`OnNoHoverInPlace`) & Path 2Q (`1-px Quad Shuffle`)**: When Outlines are On, removes the full-screen `lit_tex` read/write copy via in-place hardware premultiplied blending (`lerp(lit, (ink + lit) * 0.35, a) == (0.35 * a) * ink + (1 - 0.65 * a) * lit`), packs a `160 B` precomputed uniform buffer (down from `2128 B`), skips all 4 normal `rsqrt` calls on smooth surfaces with a squared-dot fast reject, discards non-edge pixels before fog/depth-ray math, and automatically selects a dedicated SM 6.2 `QuadReadAcrossX/Y` 3-load pipeline when effective point-clamp width is `±1 px` (1080p & mirrors).
  - **Path 3 (`OnHoverInPlace`)**: Combines the wave-coherent scalar-SSA hover evaluator with the optimized in-place world outline core.
  - **Dynamic Cross-Mod Coexistence**: Queries the `"dt.heavy_shaders"` v1 status service (with legacy `heavy_shaders.dll` module fallback) so Path 0 bypass / Path 1 hover stay active when Off, Heavy Shaders Editorial outline styling stays intact when active, and turning Heavy Shaders to `Master = Off` or `Outline Polish = Stock` restores fast Path 2 / 2Q / 3 pipelines live without restarting.
- **Launch Overrides**:
  - `DT_OUTLINES=on|off` — overrides config and default-Off policy.
  - `DT_OUTLINE_OPT=on|off` — A/B diagnostic toggle between optimized Paths 0–3 + 2Q (`on`, default) and stock fallback (`off`).
  - `DT_OUTLINE_STATS=1` — logs per-path call counters and active outline width to `dt_mod_loader.log`.

## Live RTX 2080 Ti Benchmarks (Uncontended A/B)

Measured on an NVIDIA GeForce RTX 2080 Ti (`D3D12` 1 GHz hardware timestamps, headless Gamescope, Flower Hill scene, `DT_OUTLINE_OPT=off` vs `on`, `0` errors across all runs):

| Scenario | Stock `post_ms` (isolated outline) | Round 3 `post_ms` (isolated outline) | Isolated Core Gain |
|---|---:|---:|---:|
| 4K Off · No hover (Path 0 default) | `0.95 ms` (`230 µs`) | `0.72 ms` (`0 µs`) | **100% skipped (`-24%` post)** |
| 4K On · No hover (Path 2 general) | `0.90 ms` (`180 µs`) | `0.80 ms` (`80 µs`) | **2.25× faster core** |
| 4K Off · Hover / aim dot (Path 1) | `1.32 ms` (`600 µs`) | `0.94 ms` (`220 µs`) | **2.73× faster core (`-29%` post)** |
| 4K On · Hover / aim dot (Path 3) | `1.32 ms` (`600 µs`) | `0.99 ms` (`270 µs`) | **2.22× faster core (`-25%` post)** |
| 1080p Off · No hover (Path 0) | `0.26 ms` (`60 µs`) | `0.20 ms` (`0 µs`) | **100% skipped (`-23%` post)** |
| 1080p On · No hover (Path 2Q quad) | `0.27 ms` (`70 µs`) | `0.23 ms` (`30 µs`) | **2.33× faster core** |
| 4K Full-Modded (9 mods) + DLSS Quality | `0.36 ms` (On) | `0.29 ms` (Off) | **0 DLSS resets · 0 errors** |

## Requirements

1. Stock **Dirt Town** on Staging 5 build `27700264`, Staging 4 builds `27634278` and `27601761`, Public and Staging 3 build `27535554`, Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, or `27267753`, Public builds `27366926` and `27184849`, or Legacy build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing `version.dll`.
3. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-outlines-0.5.0-b27184849.zip`, check **Dirt Town Outline Toggle**, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

Requires `clang++` (`x86_64-w64-mingw32`), `lld-link`, and `dxc` (DirectX Shader Compiler, SM 6.2):

```bash
python3 build.py --dxc /path/to/dxc --out outlines.dll
```
