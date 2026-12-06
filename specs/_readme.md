# Dirt Town Mods — Specs Index

Committed project specifications for `dirt-town-mods` targeting **Dirt Town** Steam App `5275590`, Build `27140130`.

| Spec | Owning Sources | Read When |
|---|---|---|
| [Architecture & Publication Boundary](architecture.md) | `scripts/`, `TODO.md`, `vendored/` | Checking mod separation rules, clean-room IP boundaries, release packaging, or adding a new mod under `mods/`. |
| [Native Mod Loader](mod-loader.md) | `loader/` | Working on Steam discovery, stock verification, backup/install/restore flows, mod ZIP import, or Windows/Linux GUI and CLI behavior. |
| [DLSS & DLAA Mod](dlss.md) | `mods/dlss/` | Modifying DLSS hooks, motion-vector shaders, Graphics settings UI, PE virtual BSS layout, or standalone `install.py` behavior. |

Backlog items and future modularization work live in [TODO.md](../TODO.md).
