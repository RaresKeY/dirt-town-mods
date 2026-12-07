# Dirt Town Core Optimizations (`core_optimizations.dll`)

Standalone runtime optimization plugin for Dirt Town (Steam builds `27184849` & `27140130`), loaded by the Dirt Town Native Mod Loader (`version.dll`).

Targets non-chain GPU and CPU simulation pipeline bottlenecks while leaving tow-chain physics hooks completely separate (pair with **Tow-Chain Optimization** `tow-optimization` as the second optimization).

## Benchmarks

![Stock vs Core Optimizations GPU and CPU pipeline timings, kernel gains, and proof gates](core-optimizations-benchmarks.png)

## What It Optimizes

### GPU & Grain Pipeline (`src/grain_gpu_opt.{h,cpp}`)
1. **Per-Command-Buffer GPU Timestamp Scope Coalescing**: Collapses `170–440` grain and `12–80` ground D3D12 `EndQuery(TIMESTAMP)` calls per tick down to `2` queries per command buffer (`1` start + `1` end), eliminating hundreds of GPU pipeline-bottom timestamp stalls per tick while keeping live `gpu_grains_ms` and `gpu_ground_ms` profiler readouts intact.
2. **Dynamic Grain High-Water Tail-Shrink & Lowest-Slot-First Free Stack**: Keeps the free-hole suffix sorted descending so stock `pop_back` naturally fills lowest free slots first, then shrinks the grain high-water slot count from the tail with zero slot remapping whenever all five dead/GPU-zero guards clear — scaling down GPU compute workgroups, PCIe readbacks, CPU sync loops, and clump draw instances after loose dirt settles.
3. **Scratch-Pooled Grain Hull-Plane Deduplication**: Pre-reserves the 4,096-plane output table and eliminates per-tick temporary heap allocations via a `.bss` scratch pool.
4. **Branchless AVX2 Ground Block-Flag Packing**: Vectorizes the per-tick 9,860-block ground flag packer (`32` blocks/iteration with CPUID guard + bit-exact branchless scalar fallback; `77×` faster in host microbenchmarks).

### Core CPU Simulation (`src/cpu_sim_opt.{h,cpp}`)
5. **Ground FastDiv + SoA O(1) Shadow Edit Index**: Replaces repeated 64-bit hardware `DIV`/`MOD` operations in `readCell`, `topCell`, `resolveLayer`, `clipSheetHeight`, and `readSurfaceHeight` with Lemire/Barrett fast division (shift/mask for power-of-2 widths), adds an O(1) SoA per-block shadow edit lookup synced across all verified edit-map mutators, and guards stale-flag atomics with a non-atomic pre-check.
6. **512-Slot Epoch-Keyed Soil-Stencil Cache**: Fixes the stock global sheet-presence disablement on `neighborWallHeight` and `ridgeFactor` with a 2D-tiled `32×16` epoch-keyed cache that stays active across sheet-free blocks even when sheets exist elsewhere on the map (`6.95×` faster, `99.94%` hit rate in Valley footprint benchmarks).
7. **Cached Model Part-Name Lookup**: Eliminates repeated `strlen` scans inside `Model::findPartByName` during `buildDraws` via a `.rdata`-guarded 128-slot direct-mapped cache (`19.8×` faster on 48-part models).
8. **Pre-Reserved Save Serialization Buffer**: Pre-reserves the `DIGSAVEG` output buffer in one allocation using live ground and machine sizes.

## Build & Verify
```bash
python3 mods/core-optimizations/build.py
clang++ -std=c++20 -O2 -mavx2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
  mods/core-optimizations/tests/test_grain_gpu_opt.cpp -o /tmp/test_grain_gpu_opt && /tmp/test_grain_gpu_opt
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
  mods/core-optimizations/tests/test_cpu_sim_opt.cpp -o /tmp/test_cpu_sim_opt && /tmp/test_cpu_sim_opt
```
