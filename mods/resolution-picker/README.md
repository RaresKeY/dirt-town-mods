# Dirt Town Resolution Picker

**Source only.** Resolution Picker remains under review and excluded from
downloads and bundles. The Public / Staging 3 `27535554` profile is for
static verification. No in-game display changes have been tested on this build.

This native runtime plugin (`resolution_picker.dll`) adds display controls to
**Dirt Town** (Steam App `5275590`) without modifying `dirttown.exe` on disk.

## Features

- Adds **Resolution** (and fullscreen **Refresh Rate**) controls to both **Settings → Graphics** and **Main Menu / ESC Pause Menu → MOD SETTINGS → DISPLAY**.
- **Fullscreen**: Offers **Desktop (Fullscreen)** plus all available SDL display modes (`>= 960 × 540` landscape or `>= 540 × 960` portrait) with selectable **Refresh Rate** (`Auto (Desktop)` or any monitor-supported Hz at the chosen resolution), persisted atomically in `settings.fullscreen.dat` (backwards-compatible with v1 files).
- **Windowed**: Offers landscape, ultrawide (`2560×1080`, `3440×1440`, `3840×1600`, `5120×1440`), 4K/5K (`3840×2160`, `5120×2160`, `5120×2880`), 4:3/16:10 (`1600×1200`, `1680×1050`), and portrait presets fitting your usable display area (with `SDL_GetDesktopDisplayMode` / window-bounds fallback), re-centering automatically and reverting cleanly to the prior size and position if a fractional HiDPI resize cannot be verified.

## Requirements

1. Stock **Dirt Town** on Staging builds `27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, or `27267753`, Public builds `27535554`, `27366926` and `27184849`, or Legacy build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing `version.dll`.
3. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Local developer tools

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
