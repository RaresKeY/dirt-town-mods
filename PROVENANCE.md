# Provenance and Credits

## Authorship and AI Disclosure

This repository contains clean-room native hooks, HLSL motion shaders, build scripts, and desktop/CLI loader tooling written specifically for Dirt Town Steam build `27140130`.

Substantial portions of the Python loader, C++20/x86-64 hook code, HLSL shaders, tests, and documentation were authored with AI coding assistants (Codex and Gemini) under human direction, review, and verification. No AI-generated textures or game art are shipped in v0.1.0.

## Reuse

- The optional PySide6 dark theme ([loader/theme.py](loader/theme.py)), Steam discovery structure, and file-lock pattern adapt conventions from the author's earlier Moon Sweepers Mod Loader project.
- All game files (`dirttown.exe`, `data.pack`, shaders) and vendor libraries (`nvngx_dlss.dll`) remain local to the player's machine and are never redistributed here. See [vendored/THIRD_PARTY_NOTICES.md](vendored/THIRD_PARTY_NOTICES.md).
