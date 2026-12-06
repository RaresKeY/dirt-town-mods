# Dirt Town Resolution Picker

Standalone native runtime plugin (`resolution_picker.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Outline Toggle, Tow-Chain Optimization, and community plugins.

## Features

- Adds a **Resolution** dropdown to **Settings → Graphics**.
- **Fullscreen**: Offers **Desktop (Fullscreen)** plus available SDL display modes (`>= 960 × 540`) matching your desktop refresh rate, persisted in `settings.fullscreen.dat`.
- **Windowed**: Offers presets fitting your usable display area and re-centers the window automatically.

## Requirements

1. Stock **Dirt Town** Steam Build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.2.0+`)** providing `version.dll`.
3. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-resolution-picker-0.3.0-b27140130.zip`, check **Dirt Town Resolution Picker**, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

```bash
python3 build.py --out resolution_picker.dll
```
