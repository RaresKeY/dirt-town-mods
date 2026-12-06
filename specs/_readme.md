# Dirt Town Mods — Specs Index

Committed project specifications for `dirt-town-mods` targeting **Dirt Town** Steam App `5275590`, Build `27140130`.

| Spec | Owning Sources | Read When |
|---|---|---|
| [Architecture & Publication Boundary](architecture.md) | `scripts/`, `TODO.md`, `vendored/` | Checking mod separation rules, clean-room IP boundaries, release packaging, or adding a new mod under `mods/`. |
| [Runtime Plugin Host & SDK](runtime-host.md) | `host/`, `sdk/` | Working on `version.dll`, `DtHostApi` v1, hook chaining, `mods/<id>/mod.json` discovery, `dt_mods.toml`, or writing new native plugins. |
| [Native Mod Loader](mod-loader.md) | `loader/` | Working on Steam discovery, stock verification, multi-mod deployment/uninstall, mod ZIP import, or Windows/Linux GUI and CLI behavior. |
| [DLSS & DLAA Mod](dlss.md) | `mods/dlss/` | Modifying `dlss.dll` runtime hooks, motion-vector shaders, Graphics settings UI, or standalone `install.py` behavior. |

Backlog items and future modularization work live in [TODO.md](../TODO.md).
