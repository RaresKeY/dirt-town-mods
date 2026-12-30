# Provenance and Credits

## Authorship and AI Disclosure

This repository contains clean-room native runtime plugin host code (`host/`, `sdk/`), 20 independent native runtime plugins under `mods/` (including `asset-overlay`, `baja-buggy`, `core-optimizations`, `dlss`, `engine-sounds`, `flowing-water`, `fsr`, `heavy-shaders`, `ingame-control`, `materials`, `multiplayer-optimizations`, `outlines`, `qh400-helicopter`, `resolution-picker`, `ridge10-glider`, `s70-skidsteer`, `tx240-trencher`, `vehicle-framework`, `vehicle-optimization`, and `visual-overhaul`), HLSL shaders, build scripts, original CAD-authored vehicle/aircraft meshes (`.qh4m`), procedural 48 kHz WAV audio banks, deterministic procedural textures, and desktop/CLI loader tooling (`loader/`) targeting Dirt Town Steam builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849`, and `27140130`. Nineteen plugins ship as downloads. Resolution Picker remains source-only. Unrecognized builds permit a host trial. Pinned plugins stay disabled. Only independent checks can qualify service, overlay and shader paths.

- **`flowing-water` (`mods/flowing-water/`):** Clean-room freestanding Win64 plugin (`flowing_water.dll`), deterministic CPU-synthesized seamless `512×512` 10-mip 2D water wave/caustic/foam texture (`src/fw_texture.h`, zero external texture blobs), and multi-build water `.dxilpatch` shader deltas reconstructed strictly from the player's local stock shaders.
- **`tx240-trencher` (`mods/tx240-trencher/`):** Clean-room freestanding Win64 vehicle pack (`tx240_trencher.dll`), original 47-part parametric CAD mesh (`assets/tx240_trencher.qh4m`), and 31 clean-room procedurally synthesized 48 kHz mono PCM16 WAVs (`17`-WAV `tx240_diesel_i6` engine bank + `14` spatial mechanical/cab SFX).

Substantial portions of the Python loader, C++20/x86-64 host and plugin code, HLSL shaders, original parametric CAD vehicle/aircraft models, procedural DSP audio, tests, and documentation were authored with AI coding assistants (Codex and Gemini) under human direction, review, and verification. No stock Dirt Town assets or copyrighted third-party game art are redistributed here.

## Offline-Only Guarantee

Neither Dirt Town Native Mod Loader, `version.dll`, nor any plugin contains networking code or downloads external files. Players supply their own Steam copy of Dirt Town and any optional vendor DLLs (`nvngx_dlss.dll` for DLSS, `amd_fidelityfx_upscaler_dx12.dll` for FSR) locally. The loader verifies their hashes offline.

## Reuse

- The optional PySide6 dark theme ([loader/theme.py](loader/theme.py)), Steam discovery structure, and file-lock pattern adapt conventions from the author's earlier Moon Sweepers Mod Loader project.
- The 209 clean-room synthesized 48 kHz mono PCM16 WAVs under `mods/engine-sounds/assets/audio/` are free to reuse and redistribute in custom Dirt Town mods with credit (see [mods/engine-sounds/README.md](mods/engine-sounds/README.md)).
- All game files (`dirttown.exe`, `data.pack`, shaders) and vendor libraries remain local to the player's machine and are never redistributed here. See [vendored/THIRD_PARTY_NOTICES.md](vendored/THIRD_PARTY_NOTICES.md).
