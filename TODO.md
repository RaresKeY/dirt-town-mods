# Roadmap & TODO

## Core Rule: Keep Mods Separate

- [ ] **Enforce strict per-mod separation**: Every mod lives in its own directory (`mods/<slug>/`) with its own `mod.json`, build script, standalone installer, docs, and independent release ZIP / Nexus page.
- [ ] **Never bundle gameplay/visual mods inside `dlss.patch` or inside the Mod Loader archive**: The Mod Loader distributes only loader code and stock verification metadata; DLSS distributes only DLSS/DLAA.
- [ ] **Runtime plugin / hook composition (replaces static single-EXE patching)**:
  - Currently, static PE section patching allows only one `.patch` active on `dirttown.exe` at a time.
  - Design a minimal, clean runtime bootstrapper / DLL-proxy host owned by the Mod Loader so independent mods (DLSS, Outlines, Resolution Picker, FSR, Tow, Materials, In-Game `[MODS]` menu) can load from `mods/<id>/` simultaneously without rebuilding combined `.patch` files.

## Pre-Public / Pre-Nexus Verification

- [ ] **Windows live game verification (Bottles / native Windows 11)**:
  - Portable Windows ZIP (`dirt-town-native-mod-loader-*-windows-x64.zip`, bundled Python 3.12 + `tkinter`) is built and smoke-tested on GitHub Actions `windows-latest` with no host Python on `PATH`.
  - Still verify live Steam registry discovery (`HKCU\Software\Valve\Steam`), backup/install/restore, and patched `dirttown.exe` (virtual `.dtview` BSS) DLSS/DLAA rendering on a real Windows / Bottles NVIDIA D3D12 GPU host.
- [ ] **Optional PySide6 Qt portable variant or signed launcher EXE**:
  - Current portable Windows build uses ComfyUI-style `Start Loader.cmd` + bundled CPython `tkinter` (zero LGPLv3, zero unsigned custom EXE). Evaluate a PySide6 or code-signed EXE launcher later only if needed.
- [ ] **License selection**: Choose and commit an explicit `LICENSE` before making the repository public.
- [ ] **Nexus branding & screenshots**: Capture clean in-game DLSS/DLAA comparison screenshots (free of personal paths, Steam IDs, or extracted game icons) and create distinct icons/banners for the Nexus pages.

## Future Separate Mods (Out of Scope for v0.1.0)

Each will be added in its own `mods/<slug>/` directory once individually verified:
- [ ] `mods/outlines/` — live **Settings → Graphics → Outlines** (`On`/`Off`) toggle
- [ ] `mods/resolution-picker/` — fullscreen/windowed resolution selector
- [ ] `mods/fsr/` — standalone AMD FSR temporal upscaler
- [ ] `mods/tow-optimization/` — native tow solver scratch reuse
- [ ] `mods/materials/` — local shader/material rebuild packs (separate AI texture disclosure if AI-generated texture sheets are included)
- [ ] In-game `[MODS]` / `F6` overlay once runtime plugin loading lands
