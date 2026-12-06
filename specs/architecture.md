# Architecture & Publication Boundary

## Separation Principle

Every product component in this repository has a single, bounded owner:

- `loader/` owns the **Dirt Town Native Mod Loader**: Steam discovery, stock build verification, backup/install/restore, separate-copy staging, and `mod.json` ZIP import. It does **not** bundle any mod's `.patch` payload or game-specific feature hooks.
- `mods/<slug>/` owns one independent mod (`mods/dlss/` in v0.1.0). Each mod contains its own `mod.json` manifest, clean-room source (`src/`), reproducible builder (`build.py`), standalone CLI installer (`install.py`), and `README.md`.
- `scripts/` owns release packaging (`build_release.py`) and public-tree hygiene verification (`audit_public_tree.py`).

Combining multiple unrelated mods into one `.patch` file or bundling unshipped mods into the Mod Loader archive is explicitly out of contract. Supporting multiple simultaneous mods cleanly is tracked as a runtime plugin-host milestone in [TODO.md](../TODO.md).

## Clean-Room & IP Boundary

This repository is strictly **source-only** on `main`; compiled `.patch` payloads and player `.zip` archives are published exclusively via release artifacts and ignored by Git.

- **Allowed**: Clean-room C++20/x86-64/HLSL/Python source, virtual addresses and struct offsets required for interoperability, SHA-256 checksum manifests, binary `.patch` payloads containing only hook edits and appended original sections, and user-owned screenshots.
- **Prohibited**: Decompiled game pseudocode/disassembly/symbol dumps, stock or patched `dirttown.exe`, `data.pack`, `steam_api64.dll`, stock or stock-derived DXIL shaders, extracted game icons/resources, third-party vendor binaries (`nvngx_dlss.dll`), nested archives inside release ZIPs, workstation paths, credentials, and author-only Nexus checklists.

## Release Artifacts

`scripts/build_release.py` and `scripts/build_windows_portable.py` produce separate, flat `.zip` archives (zero nested archives) and `SHA256SUMS`:

1. `dirt-town-native-mod-loader-<version>-b27140130-windows-x64.zip` — portable Windows x64 loader bundling hash-verified CPython 3.12 + `tkinter` (`vendored/windows-runtime.lock.json`, unpacked `Lib/`, zero nested archives, zero LGPLv3 libraries) so Windows users need no Python install.
2. `dirt-town-native-mod-loader-<version>-b27140130.zip` — lightweight cross-platform / Linux loader (`loader/` contents + `README.md`, `PROVENANCE.md`, `vendored/THIRD_PARTY_NOTICES.md`, `SHA256SUMS`).
3. `dirt-town-dlss-dlaa-<version>-b27140130.zip` — standalone DLSS mod (`mod.json`, `dlss.patch`, `install.py`, `README.md`, `PROVENANCE.md`, `vendored/THIRD_PARTY_NOTICES.md`, `SHA256SUMS`, plus `src/` and `build.py` for auditability).

## Verification

- `python3 scripts/audit_public_tree.py` validates the tracked repository tree and (when `--dist` is supplied) every generated `.zip` and `.patch`.
- `.github/workflows/ci.yml` runs unit tests, freestanding C++20 compilation checks, and the public-tree hygiene audit on every push and pull request.
