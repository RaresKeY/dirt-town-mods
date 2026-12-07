# Standalone Native Plugins Spec (Batch 2 — v0.3.0)

## Scope

Every mod under `mods/<slug>/` is an independent Win64 freestanding PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, zero stock game files needed to build) loaded by `version.dll` via [DtHostApi v1](runtime-host.md).

## 1. Outline Toggle (`mods/outlines/` -> `outlines.dll`)
- **Hooks**: Chainable `api->hook_call(0xBCBD16, 0xBCB9C0)` wrapping the `outline_fs` pass + `api->register_graphics_row()`.
- **Behavior**: When **Settings → Graphics → Outlines** is `Off` (or `DT_OUTLINES=off`), temporarily zeroes `View::outline_0.y` (`float[101]`, byte offset `404`) during `outline_fs` and restores it afterward — removing black world ink outlines immediately while preserving hover rings and the 3D aim dot.
- **Persistence**: Atomic `SDL_SaveFile` + `SDL_RenamePath` to `settings.outlines.toml` beside `settings.machine.toml` (live-dereferenced SDL dynapi table slots).

## 2. Resolution Picker (`mods/resolution-picker/` -> `resolution_picker.dll`)
- **Hooks**: Chainable `api->hook_call(0x9E7B0F, 0x9E6C90)` via `resolution_hooks.S` to capture `SDL_Window*` (`%rbp`) and apply pending resizes before stock saves settings, plus `api->register_graphics_row()` to draw **Settings → Graphics → Resolution**.
- **Behavior**: Offers **Desktop (Fullscreen)** and SDL fullscreen display modes (`>= 960 × 540`, matching desktop refresh rate, saved to `settings.fullscreen.dat`), or centered windowed presets fitting usable display bounds. Uses live-dereferenced SDL3 dynapi slots.

## 3. Tow-Chain Optimization (`mods/tow-optimization/` -> `tow_optimization.dll`)
- **CPUID Safety Guard**: `plugin_main.cpp` compiles without `-mavx2`/`-mfma` and checks `CPUID` (`OSXSAVE`, `AVX`, `FMA`, `AVX2`) + `XGETBV` (`XMM|YMM`) before installing hooks; unsupported CPUs log a warning and return `DT_MOD_ERR_UNSUPPORTED_BUILD` safely.
- **Hooks**:
  - 3 finalizer scratch-merge `patch_bytes` edits (`0x1301AAA`, `0x1301ACD`, `0x130211F`, NOP-padded to original instruction lengths).
  - 22 chainable `hook_call` sites (20 `0xE8` CALLs + 2 `0xE9` tail-JMPs at `0x1333AE9 -> 0x1331DA0` and `0x18A39A9 -> 0x1312330`) replacing `BuildBase`, `FactorActive`, `SolveActiveLinear`, `EvalResiduals`, `EvalEnergy`, `SolveActiveSet`, `SolveWrapTangents`, `EvalWrapPlaneHeight`, `PickInitialWrapDir`, `ClosestPointToContact`, `BuildAndSolveLine` gate, and `SolveVelocityConstraint` early-skip.
  - 1 `hook_jump` at `0x131844D` (`dt_chain_node_sort_hook`, continuing to `0x13187F1`) replacing per-node heap-allocating `std::stable_sort` with zero-alloc in-place AVX2 cycle-permuted stable sort.
- **Memory & Stack Safety**: 1,183,936-byte `ChainRuntimeState` resides in zero-initialized `.bss` (0 disk bytes); `chain_hooks.S` includes a freestanding Win64 TEB guard-page `__chkstk` prober for AVX2 solver stack frames.

## 4. Temporal FSR (`mods/fsr/` -> `fsr.dll`)
- **Hooks**: Shares the clean-room camera/rigid/skinned motion-vector pipeline, Halton jitter alignment, triple-buffered `MAILBOX + 3` swapchain latency fix, and persistent Graphics UI controls with `mods/dlss/`, compiled with `-DDT_PRESENT_FSR` (zero NGX code).
- **Mutual Exclusion**: Declares `"conflicts": ["dlss"]` in `mod.json` (and `mods/dlss/mod.json` declares `"conflicts": ["fsr"]`).
- **External Dependency**: Requires locally supplied `amd_fidelityfx_upscaler_dx12.dll` from AMD FidelityFX SDK `2.4.0` (Windows x64, SHA-256 `aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace`). Never bundled and never downloaded by the mod or loader.

## Verification
- `tests/test_plugins_freestanding.py` compiles and links all 5 plugin DLLs (`dlss`, `fsr`, `outlines`, `resolution-picker`, `tow-optimization`) in CI and asserts `kernel32.dll`-only imports, `dt_mod_init`-only export, and compact virtual `.bss` disk sizes.
- Live Steam Proton RTX verification confirms `version.dll` running all 4 compatible plugins simultaneously (`dlss` + `outlines` + `resolution-picker` + `tow-optimization`) against 100% unmodified stock `dirttown.exe`.
