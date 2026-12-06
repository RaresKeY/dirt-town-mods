# Provenance and Credits

## Authorship and AI Disclosure

This repository contains clean-room native runtime plugin host code (`host/`, `sdk/`), DLSS plugin hook code and HLSL motion shaders (`mods/dlss/`), build scripts, and desktop/CLI loader tooling (`loader/`) written specifically for Dirt Town Steam build `27140130`.

Substantial portions of the Python loader, C++20/x86-64 host and plugin code, HLSL shaders, tests, and documentation were authored with AI coding assistants (Codex and Gemini) under human direction, review, and verification. No AI-generated textures or game art are shipped in v0.2.0.

## Offline-Only Guarantee

Neither Dirt Town Native Mod Loader, `version.dll`, nor `dlss.dll` contains networking code or downloads external files. Players supply their own Steam copy of Dirt Town and any optional vendor DLLs (`nvngx_dlss.dll`) locally; hashes are verified strictly offline.

## Reuse

- The optional PySide6 dark theme ([loader/theme.py](loader/theme.py)), Steam discovery structure, and file-lock pattern adapt conventions from the author's earlier Moon Sweepers Mod Loader project.
- All game files (`dirttown.exe`, `data.pack`, shaders) and vendor libraries (`nvngx_dlss.dll`) remain local to the player's machine and are never redistributed here. See [vendored/THIRD_PARTY_NOTICES.md](vendored/THIRD_PARTY_NOTICES.md).
