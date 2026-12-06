# Roadmap & TODO

## Core Rule: Keep Mods Separate

- [ ] **Enforce strict per-mod separation (ongoing)**: Every mod lives in its own directory (`mods/<slug>/`) with its own `mod.json` (schema v2), build script, standalone installer, docs, and independent release ZIP / Nexus page.
- [ ] **Never bundle gameplay/visual mods inside `dlss.dll` or inside the Mod Loader archive**: The Mod Loader distributes only loader code, the `version.dll` runtime host, `sdk/dt_mod_api.h`, and stock verification metadata; DLSS distributes only DLSS/DLAA.
- [x] **Runtime plugin host & multi-mod hook composition (`v0.2.0`)**:
  - Built freestanding Win64 `version.dll` runtime plugin host (`host/`, `sdk/dt_mod_api.h` ABI v1) with SHA-256 build verification, chainable `hook_call` / `hook_sdl_thunk`, composable `register_graphics_row`, `mods/<id>/mod.json` discovery, `dt_mods.toml`, and `dt_mod_loader.log`.
  - Converted DLSS into standalone `dlss.dll` plugin (`mods/dlss/`) with zero EXE modification and verified 2 simultaneous chained plugins on live Steam Proton RTX GPU.

## Pre-Public / Pre-Nexus Verification

- [ ] **Windows live game verification (Bottles / native Windows 11)**:
  - Portable Windows ZIP (`dirt-town-native-mod-loader-0.2.0-b27140130-windows-x64.zip`, bundled Python 3.12 + `tkinter` + `runtime/version.dll`) is built and smoke-tested on GitHub Actions `windows-latest` with no host Python on `PATH`.
  - Still verify live Steam registry discovery (`HKCU\Software\Valve\Steam`), `version.dll` proxy loading, and `mods/dlss/dlss.dll` NVIDIA D3D12 rendering on a real Windows / Bottles RTX GPU host.
- [ ] **Optional PySide6 Qt portable variant or signed launcher EXE**:
  - Current portable Windows build uses ComfyUI-style `Start Loader.cmd` + bundled CPython `tkinter` (zero LGPLv3, zero unsigned custom EXE). Evaluate a PySide6 or code-signed EXE launcher later only if needed.
- [ ] **License selection**: Choose and commit an explicit `LICENSE` before making the repository public.
- [ ] **Nexus branding & screenshots**: Capture clean in-game DLSS/DLAA comparison screenshots (free of personal paths, Steam IDs, or extracted game icons) and create distinct icons/banners for the Nexus pages.

## Future Separate Plugin Mods (Out of Scope for v0.2.0)

Each will be added in its own `mods/<slug>/` directory as an independent `DtHostApi` v1 plugin once individually verified:
- [ ] `mods/outlines/` — live **Settings → Graphics → Outlines** (`On`/`Off`) toggle via `register_graphics_row`
- [ ] `mods/resolution-picker/` — fullscreen/windowed resolution selector
- [ ] `mods/fsr/` — standalone AMD upscaler plugin
- [ ] `mods/tow-optimization/` — native tow solver scratch reuse
- [ ] `mods/materials/` — local shader/material rebuild packs (separate AI texture disclosure if AI-generated texture sheets are included)
- [ ] In-game `[MODS]` / `F6` overlay plugin reading active host registrations
