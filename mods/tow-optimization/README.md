# Dirt Town Tow-Chain Optimization

Standalone native AVX2+FMA tow-chain physics optimization plugin (`tow_optimization.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Outline Toggle, Resolution Picker, and community plugins.

## Benchmarks

![Stock and optimized tow-chain timings, matched-input solver benchmarks, and example gameplay captures](tow-chain-benchmarks.png)

## Features

- **Structured Linear Solver (`structured_solver.cpp`)**: Caches reciprocal diagonal pivots, fuses 4-DOF AVX2+FMA forward transforms, uses a lock-free 8-slot checkpointed prefix-chunked Schur cache with a 4×3 AVX2+FMA register-blocked SYRK microkernel, and vectorizes residual/energy passes.
- **Wrap Geometry Solver (`wrap_solver.cpp`)**: Pre-projected SOA convex-hull caches with AVX2 argmax, safeguarded quadratic Newton for cylinders/tapered cylinders, Kelley cutting-plane method (zero `tan()` calls), and monotone gift-wrapping tangent marching.
- **Contact Projection & Pipeline (`contact_and_pipeline.cpp`)**: AABB-culled double-precision Voronoi triangle projection, lock-free 1-Lipschitz GJK cache, zero-alloc in-place AVX2 cycle-permuted stable sort, adaptive multi-chain build gate, and finalizer scratch reuse.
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
