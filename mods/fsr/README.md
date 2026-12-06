# Dirt Town Temporal FSR

Standalone native D3D12 AMD FidelityFX FSR runtime plugin (`fsr.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Works on AMD, Intel, and NVIDIA D3D12 GPUs without modifying `dirttown.exe` on disk, and composes cleanly alongside Outline Toggle, Resolution Picker, Tow-Chain Optimization, and community plugins. *(Mutually exclusive with Dirt Town DLSS & DLAA — enable either DLSS or FSR.)*

## Features

- **Native D3D12 FidelityFX FSR integration**: Evaluates AMD FSR directly on the engine's D3D12 command list before HUD presentation.
- **Full motion-vector pipeline**: Camera depth-reprojection compute pass + rigid mesh and skinned avatar motion replay (`src/*.hlsl`).
- **Halton jitter & swapchain fixes**: Aligns opaque mesh jitter with terrain/water and switches swapchain presentation to triple-buffered `MAILBOX` (`3` frames in flight) to prevent DXGI latency stalls.
- **In-game Graphics controls** (**Settings → Graphics**):
  - **Upscaler**: `On` / `Off` (saved to `settings.machine.toml`)
  - **Preset**: `Native (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)`
- **Optional launch overrides**: `DT_UPSCALER=off`, `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3`.

## Requirements

1. Stock **Dirt Town** Steam Build `27140130`.
2. **Dirt Town Native Mod Loader (`v0.3.0+`)** providing `version.dll`.
3. User-supplied **`amd_fidelityfx_upscaler_dx12.dll`** downloaded locally by you from [AMD FidelityFX SDK 2.4.0 (Windows x64)](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/7539ae8b6568ad29ed78a753404351daf3b5cca7):
   - Expected SHA-256: `aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace`
   - Never bundled and never downloaded by this mod or the Mod Loader (100% offline verification).
4. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

- **Via Native Mod Loader (Recommended)**: Click **Import Mod ZIP…**, select `dirt-town-fsr-0.3.0-b27140130.zip`, check **Dirt Town Temporal FSR** (uncheck DLSS if imported), select your local `amd_fidelityfx_upscaler_dx12.dll`, and click **Apply Mods to Steam**.
- **Standalone CLI** (requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town" --fsr-dll "/path/to/amd_fidelityfx_upscaler_dx12.dll"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding `fsr.dll` from Source (Zero Game Files Needed)

```bash
python3 build.py --dxc "/path/to/dxc" --out fsr.dll
```
