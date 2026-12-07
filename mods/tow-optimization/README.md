# Dirt Town Tow-Chain Optimization

Standalone native AVX2+FMA tow-chain physics optimization plugin (`tow_optimization.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Outline Toggle, Resolution Picker, In-game Mod Control, and community plugins.

## Benchmarks

### Round 2 (Multi-chain & full solver pass)

![Stock, Round 1, and Round 2 tow-chain timings, multi-chain driving gains, and 3-chain gameplay captures](tow-chain-benchmarks-v2.png)

### Earlier pass (Round 1)

![Earlier stock vs Round 1 tow-chain timings, matched-input solver benchmarks, and gameplay captures](tow-chain-benchmarks.png)

## Features

- **Structured Linear & Active-Set Solver (`structured_solver.cpp`)**: Replaces `BuildBase` natively with AVX2 vectorization and uninitialized scratch reserves (cutting redundant buffer clears by ~70%), caches reciprocal diagonal pivots, fuses 4-DOF AVX2+FMA forward transforms, uses a lock-free 8-slot checkpointed prefix-chunked Schur cache with a 4x3 AVX2+FMA register-blocked SYRK microkernel, and replaces `SolveActiveSet` with an $O(K)$ Quickselect 1D line search that fixes post-line-search active-set overshoot and skips redundant pass-2 sums.
- **Wrap Geometry Solver (`wrap_solver.cpp`)**: Closed-form O(1) fast path for 3-vertex triangles (~84% of live wraps), lock-free 4x64 2-way set-associative wrap result cache keyed on immutable obstacle geometry, pre-projected SOA convex-hull caches with AVX2 argmax, safeguarded quadratic Newton for cylinders and tapered cylinders, Kelley cutting-plane method (zero `tan()` calls), and monotone gift-wrapping tangent marching.
- **Contact Projection & Multi-Chain Pipeline (`contact_and_pipeline.cpp`)**: Analytic O(1) closest-point math for Jolt Sphere, Box, Capsule, and Cylinder shapes (handling >99.99% of non-triangle queries directly), AABB-culled double-precision Voronoi triangle projection, 1,024-entry spatially-hashed 1-Lipschitz GJK cache, zero-alloc in-place AVX2 cycle-permuted stable sort, adaptive multi-chain build gate covering full 1,647+ row chains, 40-step coupled vehicle velocity-step early-skip (~85% of vehicle velocity iterations skipped), and finalizer scratch reuse.
- **Automatic CPUID Safety Check**: Checks for AVX2 + FMA + OSXSAVE on init and safely skips loading on older pre-AVX2 CPUs.

## Requirements

1. Stock **Dirt Town** Steam Build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.3.0+`)** providing `version.dll`.
3. x86-64 CPU with AVX2 + FMA support (Intel Haswell 2013+ / AMD Excavator 2015+).
4. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-tow-optimization-0.3.0-b27140130.zip`, check **Dirt Town Tow-Chain Optimization**, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

```bash
python3 build.py --out tow_optimization.dll
```
