# Dirt Town Tow-Chain Optimization

Standalone native AVX2+FMA tow-chain physics optimization plugin (`tow_optimization.dll`) for **Dirt Town** (Steam App `5275590`, Builds `27184849` & `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Materials & Shaders, Outline Toggle, Resolution Picker, Core/Multiplayer Optimizations, and community plugins.

## Benchmarks

### Round 3 (Native HeightField narrowphase, 1-build steady gate & B=1 fused Schur)

![Stock, Round 1, Round 2, and Round 3 tow-chain timings, live telemetry gains, and 3-chain gameplay captures](tow-chain-benchmarks-v3.png)

### Round 2 (Multi-chain & full solver pass)

![Stock, Round 1, and Round 2 tow-chain timings, multi-chain driving gains, and 3-chain gameplay captures](tow-chain-benchmarks-v2.png)

### Earlier pass (Round 1)

![Earlier stock vs Round 1 tow-chain timings, matched-input solver benchmarks, and gameplay captures](tow-chain-benchmarks.png)

## Features

- **Native HeightField Terrain Narrowphase (`heightfield_narrowphase.cpp`)**: Replaces `HasActiveHFEdgeInAABB` and `CollideShapeVsHeightField` with zero-division bit-unpacking (exact `+0.5f` quantization parity), an identity-rotation fast path skipping `quat_to_mat3` and all 6× `mat3_mul_v` per emitted hit on level terrain, rotation-tight Sphere/Capsule AABBs, active-edge-first culling, 4-neighbor `RangeBlock` Y-culling, 3-flop 2D XZ sphere-circle & capsule-line cell culling, rolling 2-row vertex Y caching, plane-distance early rejects, analytic Sphere/Capsule vs Triangle closest-point (0 Morton sort, 0 GJK/EPA), `ae == 0 && pen >= 0` dead-hit culling, bit-exact single-best `ae == 0 && pen < 0` capsule hit coalescing, and exact under-terrain Sphere fallback (`0.65 µs` Sphere / `1.73 µs` Capsule host).
- **Structured Linear & Active-Set Solver (`structured_solver.cpp`)**: Replaces `BuildBase` natively with AVX2 vectorization and uninitialized scratch reserves (~70% less buffer-clear traffic), adds a dedicated single-pass fused `B == 1` (`dof_b == 6`) AVX2 Schur factorization + 6-YMM `SolveActiveLinear` fast path (handling 100% of live single-vehicle coupled chains with zero general-Schur chunk work), caches reciprocal diagonal pivots, uses an outlined lock-free 8-slot checkpointed prefix-chunked Schur cache for `B = 2..10`, and replaces `SolveActiveSet` with an $O(K)$ Quickselect 1D line search (`1.58` solves/call live).
- **Wrap Geometry Solver (`wrap_solver.cpp`)**: Closed-form O(1) fast path for 3-vertex triangles (~94% of live wraps), outlined hull scratch (zero `__chkstk` on hot paths), closed-form analytic Cylinder/TaperedCylinder `PickInitialWrapDir` (`0` `GetSupport` calls), lock-free 4×64 2-way set-associative wrap result cache, pre-projected SOA convex-hull caches with AVX2 argmax, Kelley cutting-plane method, and monotone gift-wrapping tangent marching.
- **Contact Projection & Multi-Chain Pipeline (`contact_and_pipeline.cpp`, `chain_hooks.S`)**: Analytic O(1) closest-point math for Jolt Sphere, Box, Capsule, and Cylinder shapes (100% O(1) live, `0` GJK misses), 1-triangle zero-AABB fast path + AABB-culled double-precision Voronoi triangles, 1,024-entry spatially-hashed 1-Lipschitz GJK cache with world-switch `cache_epoch` invalidation, Win64 ABI speculative non-penetrating `NodeContact` early-skip trampoline, zero-alloc in-place AVX2 cycle-permuted stable sort (with O(n log n) large-contact fallback), geometry-driven unilateral-only 1-build steady / 2-build shock `BuildAndSolveLine` gate (~55% 1-build steady live), 40-step coupled vehicle velocity-step early-skip (~85% skipped), and finalizer scratch reuse.
- **Automatic CPUID Safety Check & Escape Hatch**: Checks for AVX2 + FMA + OSXSAVE + XCR0 XMM/YMM on init and safely skips loading on older pre-AVX2 CPUs; set `DT_TOW_OPT=off` to bypass all hooks cleanly for A/B testing or troubleshooting. Note that AVX2+FMA contraction and bounded contact/gate tolerances (`0.25 mm` 1-Lipschitz GJK cache, 1-build steady gate, velocity early-skip) preserve physical parity within solver tolerances rather than bit-identical float trajectories.

## Requirements

1. Stock **Dirt Town** Steam Build `27184849` (or archived Build `27140130`).
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing `version.dll`.
3. x86-64 CPU with AVX2 + FMA support (Intel Haswell 2013+ / AMD Excavator 2015+).
4. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-tow-optimization-0.4.0-b27184849.zip`, check **Dirt Town Tow-Chain Optimization**, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

```bash
python3 build.py --out tow_optimization.dll
```
