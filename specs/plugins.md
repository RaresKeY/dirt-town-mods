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

## 5. Core & Multiplayer Optimizations (`mods/core-mp-optimizations/` -> `core_mp_optimizations.dll`)
- **Scope**: Non-chain core CPU and multiplayer optimizations (leaves tow-chain physics hooks entirely to `tow-optimization`, which serves as the second optimization). Priority `60`.
- **Hooks**:
  - Save buffer pre-reservation (`hook_call` at `0x33C75E -> 0x339360`) using live ground + machine sizes and the game's own `operator new` (`0x1ACC5C0`).
  - Pre-reserved hot packet buffers for status packet type `6` (`0xB1EAB4`, `0xB82CFB -> 0x712DF0`) and bed-state packet type `8` (`0xB33692`, `0xB72813 -> 0x70ADB0`).
  - Steam send-rate (`4,096..16,384 KB/s`) and `SendBufferSize` (`4 MiB`) scaling (`0xB1E120`, `0xB674FA -> 0xB86820`).
  - 1 Hz Steam `GetConnectionInfo` cadence gate (`hook_jump` at `0xB88A3D`, 6-byte IAT call).
  - Hoisted broadcast and host-relay dispatch (`hook_jump` at `0xB210E0` and `0xB21690`) with a process-local `CreateFileMappingA` coordination bridge supporting 16-bit P2P host-relay suppression when `sixteen-player-coop` is active.

## 6. 16-Player Co-op (`mods/sixteen-player-coop/` -> `sixteen_player_coop.dll`)
- **Dependencies**: Declares `"requires": ["core-mp-optimizations"]` (enforced by both the loader and `version.dll`) and `"recommended": ["tow-optimization"]` (second optimization for co-op tow chains). Priority `55`.
- **Patches & Side-Table Hooks** (slots `0..7` remain in stock `[8]` tables; slots `8..15` route to disjoint side tables):
  - Host admission cap (`0xB53D8B`: `3 -> 15`) and full-session host/joiner messages (`0xB55A82`, `0xB55A9F`: `4 -> 16`).
  - Pre-spawned avatars `9..16` (`hook_jump` at `0xED73D3` reusing slot-0's live `MachineDesc` + SSO name fix at `0xED73A7 -> 0xE4A250`) and remote `RightHand` lookup (`0xD418A6`: `7 -> 15`).
  - 16-slot SteamID table across all 6 read/write/clear/dedup/lookup sites (`0xB53E4F`, `0xB55CFE`, `0xB4AD44`, `0xC7A45B`, `0xC7B75D`/`0xC7B858`, `0xFC2A2F`).
  - 16-slot owned-machine roster RB-trees (`hook_call` `0xB4753D`/`0xB518FB -> 0xB2CFE0`; `0xC82A64` + `0xC823DA`).
  - 16-slot hold pairs (`0xB58044`, `0xB5807D`, and unified leave/reset cleanup via `0x11B0010` at 4 call sites).
  - Four 1024-bit sliding replay windows (`0xB5AFBA`, `0xB578F7`, `0xB56DDE`, `0xB58564`) + channel-2 guard (`0xC60EBB`).
  - Per-bed remote grain mass (`0xB579D4`, `0xB57CFA`, and 7 summation call sites to `0x110F7F0`).
  - 16-bit direct-P2P mask (`ComputeP2PMask` at 4 call sites + `ShouldAcceptP2P` at `0xB1E7C0`).

## 7. Quartz QH-400 Utility Helicopter (`mods/qh400-helicopter/` -> `qh400_heli.dll`)
- **Scope**: Flyable twin-turbine utility helicopter with original CAD/PBR airframe (`assets/qh400_mesh.qh4m`, 30 articulated parts, 57,032 triangles), 10 synthesized 48 kHz mono PCM16 WAV loops/one-shots (`assets/audio/*.wav`), 6-DOF rotor aerodynamics, Dirt Town-inspired control layouts (`Dual-Hand Mode-2`, `Farm-Sim Mouse-Cyclic`, `Classic WASD`, native SDL3 Gamepad), and Chase/Pilot Cab cameras. Priority `20` (renders ahead of `dlss`/`fsr`, `outlines`, and stock post-process).
- **Hooks & Runtime Patch**:
  - Depth store preservation (`0xBC57C4`: `1 -> 0` only if still stock so it composes cleanly with or without `dlss`/`fsr`).
  - Live gameplay & camera hook (`hook_call` at `0x797EE4 -> 0x7726A0`): auto-spawns QH-400 near local walking avatar, manages boarding/exiting (`0x2E2A20` Jolt body active toggle, `0x42A9B0` seat/exit sync), steps 6-DOF flight + 5-point skid/bumper contact against live terrain (`0xC4E680`) and water (`0xC4F530`), overrides `Camera` in Chase/Cab views, and feeds SDL3 `AudioStream`.
  - Scene render hook (`hook_call` at `0xBE46F7 -> 0xBCBC90`): renders opaque + 8 dynamic emissive lamps into dual MRT (`scene` `R16G16B16A16_FLOAT` + `normal_depth` `R16G16B16A16_FLOAT`) and reversed-Z `D32_FLOAT` (`GREATER_OR_EQUAL`), followed by alpha-blended panoramic glass, swept 4-blade rotor blur discs, volumetric searchlight cones, and pulsing beacon/strobe halos.
  - HUD hook (`hook_call` at `0x798BDA -> 0x17A1FB0`) + Settings → Graphics row (`api->register_graphics_row()`, persisted atomically to `settings.qh400.toml`).
  - Input & teardown hooks (`hook_sdl_thunk` on `SDL_PollEvent` `0x135E690`, `SDL_GetKeyboardState` `0x135D500`, `SDL_DestroyGPUDevice` `0x135C410`).

## Verification
- `tests/test_plugins_freestanding.py` compiles and links all 9 plugin DLLs (`core-mp-optimizations`, `dlss`, `fsr`, `ingame-control`, `outlines`, `qh400-helicopter`, `resolution-picker`, `sixteen-player-coop`, `tow-optimization`) in CI and asserts `kernel32.dll`-only imports (empty for `ingame-control`), `dt_mod_init`-only export, and compact virtual `.bss` disk sizes, plus runs the host-side `qh400-helicopter` 6-DOF physics, controls, and 48 kHz audio mixer unit tests.
- Host-side ASan/UBSan C++ unit tests verify pure routing, cadence, send-rate scaling, replay window, and P2P logic for `core-mp-optimizations` and `sixteen-player-coop`.
- Live Steam Proton RTX verification confirms `version.dll` running compatible plugins simultaneously against 100% unmodified stock `dirttown.exe`; live 9–16 peer Steam co-op session testing remains open.
