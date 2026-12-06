# Dirt Town Outline Toggle

Standalone native runtime plugin (`outlines.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Never modifies `dirttown.exe` on disk and composes cleanly alongside DLSS/FSR, Resolution Picker, Tow-Chain Optimization, and community plugins.

## Features

- Adds a live **Outlines** (`On` / `Off`) dropdown to **Settings → Graphics**.
- Disables black ink world outlines on the very next frame with zero shader reload or stutter, while preserving interactive hover rings (`white`, `toolRing`, `gateRing`) and the 3D aim dot.
- Persists atomically to `settings.outlines.toml` beside `settings.machine.toml`.
- Optional launch override: `DT_OUTLINES=on|off`.

## Requirements

1. Stock **Dirt Town** Steam Build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.2.0+`)** providing `version.dll`.
3. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-outlines-0.3.0-b27140130.zip`, check **Dirt Town Outline Toggle**, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding from Source (Zero Game Files Needed)

```bash
python3 build.py --out outlines.dll
```
