# Dirt Town Resolution Picker

Standalone native runtime plugin (`resolution_picker.dll`) for **Dirt Town** (Steam App `5275590`, Build `27184849`, with backwards compatibility for Build `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Outline Toggle, Tow-Chain Optimization, Stock Vehicle Optimization, and community plugins.

## Features

- Adds **Resolution** (and fullscreen **Refresh Rate**) controls to both **Settings → Graphics** and **Main Menu / ESC Pause Menu → MOD SETTINGS → DISPLAY**.
- **Fullscreen**: Offers **Desktop (Fullscreen)** plus all available SDL display modes (`>= 960 × 540` landscape or `>= 540 × 960` portrait) with selectable **Refresh Rate** (`Auto (Desktop)` or any monitor-supported Hz at the chosen resolution), persisted atomically in `settings.fullscreen.dat` (backwards-compatible with v1 files).
- **Windowed**: Offers landscape, ultrawide (`2560×1080`, `3440×1440`, `3840×1600`, `5120×1440`), 4K/5K (`3840×2160`, `5120×2160`, `5120×2880`), 4:3/16:10 (`1600×1200`, `1680×1050`), and portrait presets fitting your usable display area (with `SDL_GetDesktopDisplayMode` / window-bounds fallback), re-centering automatically and reverting cleanly to the prior size and position if a fractional HiDPI resize cannot be verified.

## Requirements

1. Stock **Dirt Town** Steam Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`) or backwards-compatible Build `27140130` (`2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing `version.dll`.
3. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select the release ZIP, check **Dirt Town Resolution Picker**, and click **Apply Mods to Steam**.
- **Standalone CLI** (Python 3.10+, requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py status "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

```bash
python3 build.py --out resolution_picker.dll
```
