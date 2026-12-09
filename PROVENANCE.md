# Provenance and Credits

## Authorship and AI Disclosure

This repository contains clean-room native runtime plugin host code (`host/`, `sdk/`), independent native runtime plugins under `mods/` (including `asset-overlay`, `baja-buggy`, `core-optimizations`, `dlss`, `engine-sounds`, `fsr`, `heavy-shaders`, `ingame-control`, `materials`, `multiplayer-optimizations`, `outlines`, `qh400-helicopter`, `resolution-picker`, `ridge10-glider`, `s70-skidsteer`, `tow-optimization`, `vehicle-framework`, `vehicle-optimization`, and `visual-overhaul`), HLSL shaders, build scripts, original CAD-authored vehicle/aircraft meshes (`.qh4m`), procedural 48 kHz WAV audio banks, and desktop/CLI loader tooling (`loader/`) targeting Dirt Town Steam builds `27184849` and `27140130` (with update-safe survival support for newer Steam builds).

Substantial portions of the Python loader, C++20/x86-64 host and plugin code, HLSL shaders, original parametric CAD vehicle/aircraft models, procedural DSP audio, tests, and documentation were authored with AI coding assistants (Codex and Gemini) under human direction, review, and verification. No stock Dirt Town assets or copyrighted third-party game art are redistributed here.

## Offline-Only Guarantee

Neither Dirt Town Native Mod Loader, `version.dll`, nor any plugin contains networking code or downloads external files. Players supply their own Steam copy of Dirt Town and any optional vendor DLLs (`nvngx_dlss.dll` for DLSS, `amd_fidelityfx_upscaler_dx12.dll` for FSR) locally; hashes are verified strictly offline.

## Reuse

- The optional PySide6 dark theme ([loader/theme.py](loader/theme.py)), Steam discovery structure, and file-lock pattern adapt conventions from the author's earlier Moon Sweepers Mod Loader project.
- All game files (`dirttown.exe`, `data.pack`, shaders) and vendor libraries remain local to the player's machine and are never redistributed here. See [vendored/THIRD_PARTY_NOTICES.md](vendored/THIRD_PARTY_NOTICES.md).
