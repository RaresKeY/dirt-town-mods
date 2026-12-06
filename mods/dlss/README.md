# Dirt Town DLSS & DLAA

Standalone native D3D12 NVIDIA DLSS and DLAA mod for **Dirt Town** (Steam App `5275590`, Build `27140130`).

## Features

- **Native D3D12 NGX integration**: Runs NVIDIA DLSS Super Resolution and native-resolution DLAA directly on the engine's D3D12 command list.
- **Full motion-vector pipeline**: Camera depth-reprojection compute pass + rigid mesh and skinned avatar motion replay (`src/*.hlsl`).
- **Halton jitter & swapchain fixes**: Aligns opaque mesh jitter with terrain/water and switches swapchain presentation to triple-buffered `MAILBOX` (`3` frames in flight) to prevent DXGI latency stalls.
- **In-game Graphics controls** (**Settings → Graphics**):
  - **Upscaler**: `On` / `Off` (saved to `settings.machine.toml`)
  - **Preset**: `DLAA (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)`
- **Launch overrides (optional environment variables)**:
  - `DT_UPSCALER=off` — force stock native rendering for the session
  - `DT_DLSS_PRESET=default|j|k|l|m` — override DLSS render preset hint (default: `m`)
  - `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3`

## Requirements

1. Stock **Dirt Town** Steam Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
2. User-supplied **`nvngx_dlss.dll`** from [NVIDIA DLSS 310.9.16 Windows x64](https://github.com/NVIDIA/DLSS/tree/9981c6350dc5/lib/Windows_x86_64/rel):
   - Expected SHA-256: `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`
   - Not bundled here per NVIDIA's DLSS SDK EULA.
3. Compatible NVIDIA RTX GPU and driver with NGX D3D12 support.

## Install

### Option A — Via Dirt Town Native Mod Loader (Recommended)
Import `dirt-town-dlss-dlaa-0.1.0-b27140130.zip` in the Native Mod Loader, pick your local `nvngx_dlss.dll`, and click **Install to Steam**.

### Option B — Standalone CLI (Python 3.10+, zero external dependencies)
```bash
# Back up stock dirttown.exe and install into Steam
python3 install.py install "/path/to/Dirt Town" --ngx-dll "/path/to/nvngx_dlss.dll"

# Check status
python3 install.py status "/path/to/Dirt Town"

# Restore stock dirttown.exe and remove nvngx_dlss.dll
python3 install.py restore "/path/to/Dirt Town"
```

## Rebuilding `dlss.patch` from Source

Requires Linux `clang++`, GNU binutils (`as`, `ld`, `objcopy`, `nm`), Microsoft DXC v1.10.2611, and your local stock `dirttown.exe`:

```bash
python3 mods/dlss/build.py "/path/to/Dirt Town/dirttown.exe" \
  --dxc "/path/to/dxc" \
  --out-patch dist/dlss.patch
```
