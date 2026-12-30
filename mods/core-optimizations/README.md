# Dirt Town Core Optimizations (`core_optimizations.dll`)

Runtime optimization plugin for Dirt Town builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849`, and `27140130`. It loads through the Dirt Town Native Mod Loader (`version.dll`).

Core Optimizations includes the GPU, CPU, pipeline cache, and tow-chain optimizations. It replaces standalone Tow-Chain Optimization. Use the same tow solver on peers that share chains. Set `DT_TOW_OPT=off` in lobbies that use stock tow physics.

On Public `27535554`, the game passes a cache to both soil-stencil functions. Core leaves those functions with the game and applies the remaining CPU, GPU, shader and tow optimizations.

## Benchmarks

![Stock vs Core Optimizations GPU and CPU pipeline timings, kernel gains, and proof gates](core-optimizations-benchmarks.png)

![Tow solver benchmark from the standalone plugin](tow-chain-benchmarks-v3.png)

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

### Shader & PSO Compilation Acceleration (`src/shader_compile_opt.{h,cpp}`)
9. **Layer A — In-Process Graphics & Compute PSO Deduplication Cache**: Deep-hashes every field of `SDL_GPUGraphicsPipelineCreateInfo` and `SDL_GPUComputePipelineCreateInfo` (128-bit WyMix, excluding struct padding and canonicalizing `-0.0f`, fail-closed on unknown shaders or non-zero `props`), parking released pipelines in bounded per-device LRU caches (`256` graphics + `128` compute) with distinct opaque tokens so Main Menu → Site transitions reuse compiled PSOs in `< 5 µs`.
10. **Layer B — Speculative Multi-Threaded Cold Compute PSO Pre-Warm**: Pre-compiles the top 15 slowest stock compute shaders (`shaders/*.dxil`, validated via DXIL `PSV0` binding metadata) into Layer A's cache while audio/menu initialize.
11. **Layer C — Async D3D12 Compute PSO Compiler (Opt-In Async Graphics)**. Compiles eligible D3D12 DXIL compute pipelines in parallel across up to six workers by default on both native Windows and Wine/Steam Proton (`ComputeOnly` mode), while keeping cold graphics pipeline misses synchronous on the caller thread until native cold-cache GPU validation completes. Opt-in background graphics compilation remains available for testing via `DT_SHADER_ASYNC_PSO=on`.

### Tow-Chain Solver (`src/tow_chain_opt.cpp`)

Builds `27184849` and `27140130` use the Gen-1 solver for active-set factorization, line wrapping, contacts, and stable sorting. Public `27535554`, `27366926` and all supported Staging builds use the Gen-2 factorization, solve, and contact sort for the unified tow and winch solver. The plugin checks every required hook site before installing the solver. A disabled solver, an unsupported CPU, or a preflight mismatch leaves the GPU, CPU, and cache optimizations active.

## Escape Hatches (Diagnostics / Native Windows Troubleshooting)
- `DT_CORE_OPT=off` disables all Core Optimizations hooks, including tow.
- `DT_TOW_OPT=off` keeps stock tow-chain physics with the other Core Optimizations active.
- `DT_SHADER_CACHE_OPT=off` — disables Shader/PSO Layers A–C while keeping GPU/CPU simulation hooks active.
- `DT_SHADER_PREWARM=off` — disables Layer B compute pre-warming only.
- `DT_SHADER_ASYNC_PSO=off` disables on-demand background graphics and compute compilation. Synchronous pipeline caching and speculative compute pre-warm retain their own settings.
- `DT_SHADER_ASYNC_PSO=compute` selects the default `ComputeOnly` mode (synchronous graphics misses + background compute compilation).
- `DT_SHADER_ASYNC_PSO=on` explicitly opts in to experimental background graphics and compute compilation on Windows or Wine/Proton for testing.
- `DT_SHADER_WORKERS=1..8` — overrides the parallel PSO compiler worker count.

## Build & Verify
```bash
python3 mods/core-optimizations/build.py
clang++ -std=c++20 -O2 -mavx2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
  mods/core-optimizations/tests/test_grain_gpu_opt.cpp -o /tmp/test_grain_gpu_opt && /tmp/test_grain_gpu_opt
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
  mods/core-optimizations/tests/test_cpu_sim_opt.cpp -o /tmp/test_cpu_sim_opt && /tmp/test_cpu_sim_opt
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
  -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
  mods/core-optimizations/tests/test_shader_compile_opt.cpp -o /tmp/test_shader_compile_opt && /tmp/test_shader_compile_opt
```
