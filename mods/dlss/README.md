# Dirt Town DLSS & DLAA

Standalone native D3D12 NVIDIA DLSS and DLAA runtime plugin (`dlss.dll`) for **Dirt Town** (Steam App `5275590`, Build `27184849`, with backwards compatibility for Build `27140130`).

Never modifies `dirttown.exe` on disk and runs alongside Outline Toggle, Resolution Picker, Tow-Chain Optimization, and other Dirt Town Native Mod Loader plugins simultaneously. *(Mutually exclusive with Dirt Town Temporal FSR — enable either DLSS or FSR.)*

## Features

- **Native D3D12 NGX integration**: Runs NVIDIA DLSS Super Resolution and native-resolution DLAA directly on the engine's D3D12 command list.
- **Full motion-vector pipeline**: Camera depth-reprojection compute pass + rigid mesh and skinned avatar motion replay (`src/*.hlsl`).
- **Halton jitter & swapchain fixes**: Aligns opaque mesh jitter with terrain/water and switches swapchain presentation to triple-buffered `MAILBOX` (`3` frames in flight) to prevent DXGI latency stalls.
- **Composable in-game Graphics controls** (**Settings → Graphics**, registered via `DtHostApi::register_graphics_row`):
  - **Upscaler**: `On` / `Off` (saved to `settings.machine.toml`)
  - **Preset**: `DLAA (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)`
- **Launch overrides (optional environment variables)**:
  - `DT_UPSCALER=off` — force stock native rendering for the session
  - `DT_DLSS_PRESET=default|j|k|l|m` — override DLSS render preset hint (default: `m`)
  - `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3`

## Requirements

1. Stock **Dirt Town** Steam Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`) or backwards-compatible Build `27140130` (`2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing the `version.dll` runtime plugin host.
3. User-supplied **`nvngx_dlss.dll`** downloaded locally by you from [NVIDIA DLSS 310.9.16 Windows x64](https://github.com/NVIDIA/DLSS/tree/9981c6350dc5/lib/Windows_x86_64/rel):
   - Expected SHA-256: `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`
   - Never bundled and never downloaded by this mod or the Mod Loader (100% offline verification).
4. Compatible NVIDIA RTX GPU and driver with NGX D3D12 support.
5. **Linux / Steam Deck (Proton) only**: Set Dirt Town's Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

### Option A — Via Dirt Town Native Mod Loader (Recommended)
Import `dirt-town-dlss-dlaa-0.4.1-b27184849.zip` in the Native Mod Loader, check **Dirt Town DLSS & DLAA** (alongside any other compatible plugins you want), pick your local `nvngx_dlss.dll`, and click **Apply to Steam**.

### Option B — Standalone CLI (Python 3.10+, zero external dependencies)
Requires `version.dll` from Dirt Town Native Mod Loader in the game directory:
```bash
# Install mods/dlss/ and verified nvngx_dlss.dll (dirttown.exe stays untouched)
python3 install.py install "/path/to/Dirt Town" --ngx-dll "/path/to/nvngx_dlss.dll"

# Check status
python3 install.py status "/path/to/Dirt Town"

# Remove mods/dlss/
python3 install.py uninstall "/path/to/Dirt Town"
```

## Rebuilding `dlss.dll` from Source (Zero Game Files Required)

Requires only Clang + LLD (`clang`, `clang++`, `lld-link`, `llvm-dlltool`) and Microsoft DXC v1.10.2611:

```bash
python3 build.py --dxc "/path/to/dxc" --out dlss.dll
```
