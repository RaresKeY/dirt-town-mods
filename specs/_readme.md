# Dirt Town Mods — Specs Index

Committed project specifications for `dirt-town-mods` targeting **Dirt Town** Steam App `5275590`, Build `27184849` (backwards-compatible with Build `27140130`).

| Spec | Owning Sources | Read When |
|---|---|---|
| [Architecture & Publication Boundary](architecture.md) | `scripts/`, `vendored/` | Checking mod separation rules, clean-room IP boundaries, release packaging, or adding a new mod under `mods/`. |
| [Runtime Plugin Host & SDK](runtime-host.md) | `host/`, `sdk/` | Working on `version.dll`, built-in **MODS** / **MOD SETTINGS** UI, `DtHostApi` v1, hook chaining (`E8`/`E9`), `dt_mods/<id>/` & `mods/<id>/` discovery, `dt_mods.toml`, or writing new native plugins. |
| [Native Mod Loader](mod-loader.md) | `loader/` | Working on Steam discovery, stock verification, multi-mod deployment/conflict checks/uninstall, mod ZIP import, or Windows/Linux GUI and CLI behavior. |
| [DLSS & DLAA Mod](dlss.md) | `mods/dlss/` | Modifying `dlss.dll` runtime hooks, motion-vector shaders, Graphics settings UI, or standalone `install.py` behavior. |
| [Standalone Native Plugins](plugins.md) | `mods/core-optimizations/`, `mods/fsr/`, `mods/multiplayer-optimizations/`, `mods/outlines/`, `mods/qh400-helicopter/`, `mods/resolution-picker/`, `mods/tow-optimization/` | Working on Core Optimizations, Multiplayer Optimizations & 16-Player Co-op, Outline Toggle, Resolution Picker, Tow-Chain Optimization, Temporal FSR, or Quartz QH-400 Utility Helicopter plugins. |
| [Asset & TOML Overlay](asset-overlay.md) | `mods/asset-overlay/`, `sdk/dt_asset_overlay_api.h` | Working on non-destructive `data.pack` loose-file overrides, key-level TOML merging, or the `"dt.asset_overlay"` v1 inter-mod service API. |
| [Engine Sounds Mod](engine-sounds.md) | `mods/engine-sounds/`, `sdk/dt_engine_sounds_api.h` | Working on `engine_sounds.dll`, the 12 clean-room 48 kHz WAV banks (209 WAVs), 40-voice mixer, stock audio modes, or `dt.engine_sounds` v1 service. |
| [Vehicle Framework Mod](vehicle-framework.md) | `mods/vehicle-framework/`, `sdk/dt_vehicle_framework_api.h` | Working on `vehicle_framework.dll`, hierarchical arrangement, animations, collisions, chain hooks, stock/custom tracks & wheels, buy/spawn/paint, 16-player sync, vanilla-safe sidecar saves, or QH-400/Skidsteer/Buggy blueprints. |
| [Vehicle Optimization Mod](vehicle-optimization.md) | `mods/vehicle-optimization/`, `sdk/dt_vehicle_opt_api.h` | Working on `vehicle_optimization.dll`, multi-LOD & 16p adaptive LOD runtime, BC7/RGBA8 `.dtbak`/`.dtuv` streaming, or `"dt.vehicle_opt"` v2 service. |
| [Materials & Shaders](materials.md) | `loader/dxilpatch.py`, `mods/materials/` | Working on unified `materials.dll`, `DTDP0001` DXIL delta reconstruction, `materials.dtmat` GPU atlas streaming, per-category live shader toggles, or visual presets. |
| [Heavy Shaders & Materials](heavy-shaders.md) | `mods/heavy-shaders/` | Working on `heavy_shaders.dll`, on-the-fly CPU geometry analysis (`geo_bake.h`), `HeavyParams` (`cb3`), embedded SM 6.2 GTAO + contact shadows + colored bounce, or live Heavy Shaders presets. |
| [Visual Overhaul](visual-overhaul.md) | `mods/visual-overhaul/` | Working on unified `visual_overhaul.dll`, multi-lane shaders (`shaders/`, `shaders_clean/`, `shaders_procedural/`), custom TOML presets (`presets/`), true dynamic VRAM unloading, or Grass Hidden (`+FPS`) draw-skip. |
| [Flowing Water](flowing-water.md) | `mods/flowing-water/` | Working on standalone `flowing_water.dll`, seamless 512×512 2D water texture synthesis (`fw_texture.h`), `WaterParams` (`cb2`), `+1` sampler hook contract, or dual-build water `.dxilpatch` shaders. |
| [RIDGE 10 Hang Glider](ridge10-glider.md) | `mods/ridge10-glider/` | Working on `ridge10_glider.dll`, non-vehicle mid-air Jump deploy, prone harness/bar-grip IK posing, weight-shift soaring physics, PBR QH4M v3 rendering, or glider audio/HUD. |
| [STRATA TX240 Tracked Rock Trencher](tx240-trencher.md) | `mods/tx240-trencher/`, `mods/vehicle-framework/src/vf_trencher.h` | Working on `tx240_trencher.dll`, the 47-part tracked rock trencher rig, `SplineLoopDef` closed belts, Jolt Dynamic crawler tracks, 7-sample rock-chain terrain excavation, reversible spoil conveyor, `Drive_Dozer` head-only cab hide, or TX240 audio/HUD. |
| [In-game Mod Control](../mods/ingame-control/README.md) | `mods/ingame-control/` | Legacy compatibility package for older runtime hosts; the **MODS** menu is now built directly into `host/` (`version.dll`) and retained only as legacy compatibility. |

See the [player roadmap](../ROADMAP.md) for planned updates and [Official Modding Strategy](../design/official-modding-strategy.md) for the forward-looking two-lane architecture (Native Mod Loader vs. Official Supported Modding).
