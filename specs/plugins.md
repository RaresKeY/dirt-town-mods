# Standalone Native Plugins Spec (v0.4.0 — Builds 27184849 & 27140130)

## Scope

Every mod under `mods/<slug>/` is an independent Win64 freestanding PE DLL (`kernel32.dll` import only, `dt_mod_init` export only, zero stock game files needed to build) loaded by `version.dll` via [DtHostApi v1](runtime-host.md). All 10 native plugins select verified Build `27184849` or backwards-compatible Build `27140130` RVA/struct-offset profiles at runtime from `api->exe_sha256` (including `Settings::fullscreen +0x11`, `Renderer +0x48` tail shifts, `ChainLine +0x10` tail shifts, `World`/`Net` offset shifts, and build-specific mid-function trampoline registers). Below, legacy `27140130` RVAs remain documented as baseline reference alongside the dual-build `27184849` profile tables in each plugin's `src/`.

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

## 5. Core Optimizations (`mods/core-optimizations/` -> `core_optimizations.dll`)
- **Scope**: Non-chain core GPU & CPU simulation pipeline optimizations (leaves tow-chain physics hooks entirely to `tow-optimization`, which serves as the second optimization; ready to fold in later). Priority `60`.
- **GPU & Grain Pipeline (`src/grain_gpu_opt.{h,cpp}`)**:
  - Per-command-buffer GPU timestamp scope coalescing (`0x10F4BEB -> 0x12F4CB0`, `0x10F420A -> 0xC0EF30`, `0x12E56E0` entry, `0x12F879A`/`0xC1122F -> 0x12E2FA0`): collapses `170–440` grain and `12–80` ground D3D12 `EndQuery(TIMESTAMP)` calls per tick to `2` per command buffer while preserving live F8 `gpu_grains_ms` and `gpu_ground_ms` timers.
  - Exact grain high-water tail-shrink (`0xC60`) + lowest-slot-first descending free-stack maintenance (`0xE3EB26`, `0xB82B8A -> 0x12F3CA0`) guarded by all 5 dead/GPU-zero invariants with zero slot remapping.
  - Scratch-pooled grain hull-plane dedup (`0x12F58FA -> 0x12F1330`, pre-reserving 4,096 planes + `.bss` scratch).
  - Branchless AVX2 / scalar 9,860-block ground flag packing (`hook_jump` `0xC10541 -> 0xC105F8`, CPUID-isolated AVX2 with bit-exact scalar fallback).
- **CPU Simulation (`src/cpu_sim_opt.{h,cpp}`)**:
  - `Ground` Lemire/Barrett `FastDiv32` + O(1) SoA shadow edit index across `readCell` (`0x71F470`), `topCell` (`0x72FD50`), `resolveLayer` (`0x72F490`), `clipSheetHeight` (`0x72F5E0`), `readSurfaceHeight` (`0x1029660`), synchronized across all verified edit/readback/floor mutators (`0x737EE0`, `0x72C9E0`, `0x7355B0`, `0x73B960`, `0x734640`, `0x7325E0`, `0xE2BB10`).
  - 512-slot 2D-tiled epoch-keyed soil-stencil cache for `neighborWallHeight` (`0x1029720`) and `ridgeFactor` (`0x1029B70`), fixing stock's global sheet-presence disablement and selecting build-specific `Ground::terrain_revision` (`+0x940` on `27184849`, `+0x928` on `27140130`).
  - `.rdata`-guarded 128-slot `Model::findPartByName` cache (`0x350680`).
  - Save buffer pre-reservation (`0x33C75E -> 0x339360`).

## 6. Multiplayer Optimizations & 16-Player Co-op (`mods/multiplayer-optimizations/` -> `multiplayer_optimizations.dll`)
- **Dependencies**: Declares `"requires": ["core-optimizations"]` (enforced by both the loader and `version.dll`) and `"recommended": ["tow-optimization"]`. Priority `55`.
- **16-Player Cap & Stock-Safe Wire Extensions (`src/mp_cap_16p.{h,cpp}`)**:
  - All 7 fixed `[8]` per-player tables expanded cleanly to 16 slots via disjoint side tables (host admission `4 -> 16`, avatars `9..16` + remote `RightHand`, SteamIDs, roster RB-trees, hold pairs, four 1024-bit sliding replay windows, bed remote grain mass, and 16-bit P2P masks).
  - Out-of-band `0xF1` (`ExtP2pMaskPacket`, 8 B) for 16-bit direct-P2P link sync across `SendStatusPkt6` (`0xB1E870`), `ComputeP2PMask` (`0xB4D3DA`), and `NetRecvDispatch` (`0xB50DB0`) with automatic stock 8-bit peer fallback.
  - Out-of-band `0xF2` (`ExtBedSeqHeader`) fixing slot `8..15` bed deposit acceptance (`0x1130D3F`) and client speculative-deque reconciliation (`0x1132CB5`).
- **Terrain Sync & Deflate Rework (`src/mp_terrain_opt.{h,cpp}`)**:
  - Raises peer dirty-block eviction cap `32 -> 256` (`0xB2E69A`, `0xB2EC7A`, `0xB36F48`).
  - Pools the 312 KiB `tdefl_compressor` (`0x709C67 -> 0x182C1C0`) in an atomically guarded 320 KiB `.bss` slot (0 malloc/free per packet, RFC-1950 bit-exact).
  - Zero-alloc / pre-reserved packet `0x07` (`0xB3881F`, `0xB58F41`, `0xB752F5`, with 4-slot exact-match cohort wire cache), dual-build `0x0C` (`0xB41661`, `0xB3DEE1`, `0xB6E22C`; 17-byte header + shifted vectors on `27184849`, 13-byte header on `27140130`), and `0x14` (`0xB4190C`, `0xB3E3CC`) serializers.
  - Smooth adaptive terrain-diff backpressure (`0xB37ECE`, `0xB3859F`: `4..32 KiB/tick`, hard-pausing only at `>= 256 KiB` or `>= 500 ms`), raised whole-block steady cap (`32 -> 128 KiB`, `0xB4110F`) & lag cap (`500 ms`, `0xB4120F`), and O(1) lazy-resynced bitset whole-block dedup (`0xB3A2D3`, `0xB3A42C`).
- **Ghost, Machine-State & Transport Rework (`src/mp_ghost_state_opt.{h,cpp}`)**:
  - Steam send-rate (`4,096..16,384 KB/s`) & `4 MiB` `SendBufferSize` (`0xB1E120`, `0xB674FA`), 1 Hz `GetConnectionInfo` cache with outbound queue capture (`0xB88A3D`), and hoisted broadcast/relay (`0xB210E0`, `0xB21690`) with 16-bit symmetric P2P relay suppression and visual-only `0x0B` ghost priority shedding (`>= 48 KiB` queued).
  - Zero-alloc stack-SoA `0x0B` ghost serializer (`0xB3454B -> 0x70C230`), peer-count-adaptive ghost backoff (`0xB4EFE7 -> 0xB250B0`) and packet cap (`0xB4FFDB`, `0xB341A2`), single-pass cached-F16 `0x05` machine-state serializer (`0xB4E23F -> 0x70E0A0`), and pre-reserved packets `0x04`/`0x06`/`0x08`/`0x0E`/`0x30`.
- **Co-op Tow-Chain Networking Hysteresis (`src/mp_chain_net_opt.{h,cpp}`, non-solver)**:
  - Host soft-take lease hysteresis (`hook_jump` `0xB907DA` on `27184849` / `0xB5027D` on `27140130`): extends soft-take timeout from `0.5 s` (`30` ticks) to `3.0 s` (`180` ticks, max `300`) when a machine is attached to an active tow/winch chain while preserving immediate host-seat reclaim priority.
  - Bounded `0x31` `line_pull` handoff carryover (`hook_jump` `0xD97372` on `27184849` / `0xD4D432` on `27140130`): retains exact stock 90-tick expiry on matching owner and allows a 15-tick (`250 ms`) valid-slot carryover across ownership transitions, still gated by stock's endpoint geometry match.

## 7. Quartz QH-400 Utility Helicopter (`mods/qh400-helicopter/` -> `qh400_heli.dll`)
- **Scope**: Flyable twin-turbine utility helicopter with original CAD/PBR airframe (`assets/qh400_mesh.qh4m`, 39 articulated parts including live 3D cockpit gauges & contact shadow, 57,628 triangles), 10 synthesized 48 kHz mono PCM16 WAV loops/one-shots (`assets/audio/*.wav`), 6-DOF rotor aerodynamics, Dirt Town-inspired control layouts (`Dual-Hand Mode-2`, `Farm-Sim Mouse-Cyclic`, `Classic WASD`, native SDL3 Gamepad) with full KB/Mouse + Gamepad rebinding inside Dirt Town's native `CONTROLS` menu, Chase/Pilot Cab cameras, clean invisible avatar boarding/seat attachment, and vanilla cream-paper HUD. Priority `20` (renders ahead of `dlss`/`fsr`, `outlines`, and stock post-process).
- **Hooks & Runtime Patch**:
  - Depth store preservation (`27184849` `0xC0B044` / `27140130` `0xBC57C4`: `1 -> 0` only if still stock so it composes cleanly with or without `dlss`/`fsr`).
  - Live gameplay & camera hook (`hook_call` at `0x7C9336 -> 0x7A1160` on `27184849` / `0x797EE4 -> 0x7726A0` on `27140130`): auto-spawns QH-400 near local walking avatar, manages boarding/exiting (`0x2FFFA0`/`0x2E2A20` Jolt body active toggle, `0x44CE70`/`0x42A9B0` seat/exit sync), steps 6-DOF flight + 5-point skid/bumper contact against live terrain and water, overrides `Camera` in Chase/Cab views, and feeds SDL3 `AudioStream`.
  - Clean boarding & invisible pilot hooks (`avatar_draw_prep` `0x1151FBE -> 0xD47B80` / `0x10F39A2 -> 0xCFA6C0`, `avatar_tool_draw_prep` `0x1151FC6 -> 0xD49F80` / `0x10F39AA -> 0xCFCAC0`, `avatar_world_step` `0x1152343 -> 0xCBE030` / `0x10F3F60 -> 0xC74C30`, `walker_step` `0xCBE242 -> 0x454E00` / `0xC74E32 -> 0x432940`, and `avatar_jolt_active` `0xCBE28C` / `0xC74E7C`): suppresses ground walking physics & Jolt reactivation while seated, hides local avatar mesh & held tools cleanly without indexing `world->machines`, and syncs the avatar to the cockpit seat across flight and exit.
  - Native `CONTROLS` UI injection (`controls_panel` `0x1251010 -> 0x1245410` / `0x11E68D0 -> 0x11DAE20`, `controls_showing_begin` `0x12459AB` / `0x11DB3BE`, `controls_showing_end` `0x1245A40` / `0x11DB458`, `controls_before_filter` `0x1245E3A` / `0x11DB85C`, `controls_scroll_end` `0x124C556 -> 0x12DE6D0` / `0x11E1E7A -> 0x126C210`, `controls_auto_showing` `0x1260416 -> 0x131EEB0` / `0x11F3C13 -> 0x12AC810`): adds a `helicopter` filter entry in `SHOWING` (auto-selected when opening Controls from the pilot seat), renders 3 collapsible paper-UI sections (**Helicopter - Flight**, **Switches & Systems**, **Camera & Setup**) synced with `open all / fold all` and `reset all controls`, and supports live KB/Mouse/Gamepad button & analog capture saved alongside presets in `settings.qh400.toml`.
  - Scene render hook (`hook_call` at `0xC2B051 -> 0xC11570` / `0xBE46F7 -> 0xBCBC90`): renders opaque + dynamic emissive/cockpit lamps with Dirt Town's 3-band vehicle lighting into dual MRT (`scene` + `normal_depth` with hover outline signaling) and reversed-Z `D32_FLOAT`, followed by alpha-blended cab glass, swept rotor blur discs, volumetric searchlight cones, beacon/strobe halos, and ground contact shadow.
  - HUD hook (`hook_call` at `0x7CB05A -> 0x18152F0` / `0x798BDA -> 0x17A1FB0`) + dynamic prompt/help labels + Settings → Graphics preset row (`api->register_graphics_row()`, persisted atomically to `settings.qh400.toml`).
  - Input & teardown hooks (`hook_sdl_thunk` on `SDL_PollEvent`, `SDL_GetKeyboardState`, `SDL_DestroyGPUDevice`), dynamically masking all active keyboard bindings in `qh400_bindings.h` while keeping Escape free.

## Verification
- `tests/test_plugins_freestanding.py` compiles and links all 9 plugin DLLs (`core-optimizations`, `dlss`, `fsr`, `ingame-control`, `multiplayer-optimizations`, `outlines`, `qh400-helicopter`, `resolution-picker`, `tow-optimization`) in CI and asserts `kernel32.dll`-only imports (empty for `ingame-control`), `dt_mod_init`-only export, and compact virtual `.bss` disk sizes, runs all 5 host-side ASan+UBSan suites for `core-optimizations`, `multiplayer-optimizations`, and `qh400-helicopter`, and runs `scripts/verify_plugin_offsets.py --self-test` (which can also verify live `dirttown.exe` builds `27184849` & `27140130` offline).
- Live Steam Proton RTX verification confirms `version.dll` running compatible plugins simultaneously against 100% unmodified stock `dirttown.exe`; live 9–16 peer Steam co-op session testing remains open.
