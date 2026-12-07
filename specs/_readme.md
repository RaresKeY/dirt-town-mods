# Dirt Town Mods — Specs Index

Committed project specifications for `dirt-town-mods` targeting **Dirt Town** Steam App `5275590`, Build `27184849` (backwards-compatible with Build `27140130`).

| Spec | Owning Sources | Read When |
|---|---|---|
| [Architecture & Publication Boundary](architecture.md) | `scripts/`, `vendored/` | Checking mod separation rules, clean-room IP boundaries, release packaging, or adding a new mod under `mods/`. |
| [Runtime Plugin Host & SDK](runtime-host.md) | `host/`, `sdk/` | Working on `version.dll`, `DtHostApi` v1, hook chaining (`E8`/`E9`), `mods/<id>/mod.json` discovery, `dt_mods.toml`, or writing new native plugins. |
| [Native Mod Loader](mod-loader.md) | `loader/` | Working on Steam discovery, stock verification, multi-mod deployment/conflict checks/uninstall, mod ZIP import, or Windows/Linux GUI and CLI behavior. |
| [DLSS & DLAA Mod](dlss.md) | `mods/dlss/` | Modifying `dlss.dll` runtime hooks, motion-vector shaders, Graphics settings UI, or standalone `install.py` behavior. |
| [Standalone Native Plugins](plugins.md) | `mods/core-optimizations/`, `mods/fsr/`, `mods/multiplayer-optimizations/`, `mods/outlines/`, `mods/qh400-helicopter/`, `mods/resolution-picker/`, `mods/tow-optimization/` | Working on Core Optimizations, Multiplayer Optimizations & 16-Player Co-op, Outline Toggle, Resolution Picker, Tow-Chain Optimization, Temporal FSR, or Quartz QH-400 Utility Helicopter plugins. |
| [Materials & Shader Packs](materials.md) | `loader/dxilpatch.py`, `mods/material-runtime/`, `mods/surface-shaders/`, `mods/textures-atlas/`, `mods/materials-combined/` | Working on `material_runtime.dll`, `DTDP0001` DXIL delta reconstruction, `materials.dtmat` GPU atlas streaming, or visual shader/texture packs. |
| [In-game Mod Control](../mods/ingame-control/README.md) | `mods/ingame-control/` | Working on the standalone **MODS** and **F6** checkbox panel. |

See the [player roadmap](../ROADMAP.md) for planned updates.
