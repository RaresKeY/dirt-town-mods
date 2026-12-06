# Dirt Town Mods

Clean-room native mods and desktop loader for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Each mod lives in its own independent directory under `mods/` and ships as a separate package. No copyrighted game files, recovered assets, or third-party vendor DLLs are distributed in this repository or its release archives.

## Included in v0.1.0

| Component | Directory | Description |
|---|---|---|
| **Dirt Town Native Mod Loader** | [loader/](loader/) | Cross-platform desktop GUI (PySide6 or built-in Python `tkinter`) and stdlib CLI for Windows & Linux Steam installations: imports mod ZIPs, verifies stock build `27140130`, saves verified `dirttown.exe` backups, installs/restores mods cleanly, or stages separate copies. |
| **Dirt Town DLSS & DLAA** | [mods/dlss/](mods/dlss/) | Standalone native D3D12 NVIDIA DLSS and DLAA integration with camera, rigid mesh, and avatar motion vectors, rigid Halton jitter fix, `MAILBOX + 3` swapchain latency fix, and persistent **Settings → Graphics** controls. |

## Quick Install (Players)

> **Requirements**: Stock **Dirt Town** Steam Build `27140130`, and for DLSS/DLAA your own local `nvngx_dlss.dll` (`310.9.16`, Windows x64 — see [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)). **Windows players do not need Python installed** when using the Portable Windows ZIP.

### Windows Portable (Recommended — No Python Needed)
1. Download `dirt-town-native-mod-loader-0.1.0-b27140130-windows-x64.zip` and `dirt-town-dlss-dlaa-0.1.0-b27140130.zip` from Releases (or Nexus Mods).
2. Extract the portable Mod Loader to any folder **outside** your Steam library.
3. Double-click `Start Loader.cmd` (uses its bundled isolated Python + `tkinter` runtime).
4. Click **Import Mod ZIP…** and select `dirt-town-dlss-dlaa-0.1.0-b27140130.zip`.
5. Confirm your Steam `Dirt Town` folder, select your local `nvngx_dlss.dll`, and click **Install to Steam**.
   - The loader verifies your stock game, saves an immutable verified backup of `dirttown.exe`, applies the patch atomically, and copies `nvngx_dlss.dll`.
   - Click **Launch via Steam** (or play normally from Steam).
   - Click **Restore Stock** at any time to revert cleanly.

### Linux / Lightweight ZIP (Requires Python 3.10+)
Download `dirt-town-native-mod-loader-0.1.0-b27140130.zip` (~32 KiB), extract outside Steam, and run `bash 'Start Loader.sh'` (uses `PySide6` if installed or falls back to `tkinter`).

### CLI Usage (Zero External Dependencies)
```bash
python3 loader/main.py discover
python3 loader/main.py import dirt-town-dlss-dlaa-0.1.0-b27140130.zip
python3 loader/main.py install --game "/path/to/Dirt Town" --mod dlss --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py restore --game "/path/to/Dirt Town"
```

DLSS & DLAA also includes a standalone `install.py` inside its archive if you prefer installing without the Mod Loader — see [mods/dlss/README.md](mods/dlss/README.md).

## Compatibility & Known Limits

- **Pinned Steam build**: Targets Dirt Town Steam build **27140130** (`dirttown.exe` SHA-256 `2c00bcf7...`). A game update will fail safely on hash check until an updated patch is built.
- **Platform verification**: Runtime DLSS/DLAA presentation is verified on Linux + Steam Proton (NVIDIA RTX 2080 Ti). **Native Windows execution is currently experimental / pending Windows host testing** (the loader and patch format are cross-platform, and Windows testing is tracked in [TODO.md](TODO.md)).
- **Co-op / online**: Tested in single-player; online co-op behavior with native renderer hooks is unverified.
- **One static EXE patch at a time**: Until the runtime plugin host is built (see [TODO.md](TODO.md)), only one static `.patch` mod can be active on `dirttown.exe` at once.

## Building & Verification

```bash
# Run unit tests, freestanding C++20 compilation checks, and public-tree hygiene audit
python3 -m unittest discover -s tests -v

# Build portable Windows x64 Mod Loader ZIP (hash-verified against vendored/windows-runtime.lock.json)
python3 scripts/build_windows_portable.py --cache-dir .local/win-inputs --fetch --out dist/

# Reproducibly build dlss.patch and lightweight release ZIPs (requires Linux clang++, GNU binutils, DXC v1.10.2611, and local stock dirttown.exe)
python3 scripts/build_release.py --stock-exe "/path/to/Dirt Town/dirttown.exe" --dxc "/path/to/dxc" --out dist/
```

## Documentation

- [Specs Index](specs/_readme.md) — architecture, loader contract, and DLSS contract
- [Roadmap & Modularity TODO](TODO.md) — keeping mods separate, Windows testing, and future mods
- [Provenance & AI Disclosure](PROVENANCE.md)
- [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)
