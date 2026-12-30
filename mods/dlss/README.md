# Dirt Town DLSS & DLAA

Standalone native D3D12 NVIDIA DLSS and DLAA runtime plugin (`dlss.dll`) for **Dirt Town** (Steam App `5275590`).

Never modifies `dirttown.exe` on disk and runs alongside Outline Toggle, Resolution Picker, Tow-Chain Optimization, and other Dirt Town Native Mod Loader plugins simultaneously. *(Mutually exclusive with Dirt Town Temporal FSR — enable either DLSS or FSR.)*

## Features

- **Native D3D12 NGX integration**: Runs NVIDIA DLSS Super Resolution and native-resolution DLAA directly on the engine's D3D12 command list.
- **Full motion-vector pipeline & `"dt.temporal_mv"` v1 service**: Camera depth-reprojection compute pass + stock rigid/skinned motion replay (`src/*.hlsl`), plus the `"dt.temporal_mv"` v1 inter-mod service (`sdk/dt_temporal_mv_api.h`) so custom 3D vehicle mods (`vehicle-framework`, `qh400-helicopter`, etc.) submit 28-byte or 32-byte `Vertex32` opaque rigid draws for per-pixel motion-vector replay.
- **Halton jitter, negative mip LOD bias, FXAA bypass & swapchain fixes**: Aligns opaque mesh jitter with terrain/water, applies a cache-friendly negative texture mip LOD bias to world texture samplers while DLSS is active — **Balanced (0.5×)** `clamp(0.5 * log2(render_width / display_width), -1.5, 0.0)` by default, or **Full (1.0×)** `clamp(1.0 * log2(render_width / display_width), -3.0, 0.0)`, or **Off** (`0.0`, reverting cleanly to `0.0` on DLAA/Off) — skips the unused post-process `fxaa_fs` pass under steady-state DLSS (with on-demand materialization for screenshots/Workshop captures and safe fallback), and switches swapchain presentation to triple-buffered `MAILBOX` (`3` frames in flight) to prevent DXGI latency stalls.
- **Unified in-game Graphics & MOD SETTINGS controls** (**Settings → Graphics** and **Main Menu / ESC Pause Menu → MOD SETTINGS → DLSS & DLAA**; changes save automatically to `settings.machine.toml`):
  - **Upscaler**: `On` / `Off` (`dt_upscaler_enabled`)
  - **Quality / Render Scale**: `DLAA (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)` (`render_scale`)
  - **DLSS Preset** (live-switchable without restarting, persisted as `dt_dlss_preset`, displays detected GPU name & card-specific recommendation):
    - `Auto` — selects **Preset K (FP16 Transformer)** on detected RTX 20/30 cards and **Preset M (Transformer v2)** on detected RTX 40/50 cards
    - `Preset K` — Fast FP16 Transformer *(Recommended for RTX 20 / RTX 30)*
    - `Preset E` — Fast CNN *(Maximum FPS on RTX 20 / RTX 30)*
    - `Preset F` — CNN *(Legacy)*
    - `Preset M` — Transformer v2 *(Recommended for RTX 40 / RTX 50)*
    - `Preset L` — 4K Ultra Performance
    - `Preset J` — Legacy Transformer
    - `Driver Default` — NGX automatic preset (`0`)
  - **Mip Bias**: `Balanced (0.5x - Recommended)`, `Full (1.0x - Max Sharp)`, `Off (Max FPS)` (persisted as `dt_dlss_mip_bias`; shows `[Env Locked]` when `DT_DLSS_MIP_BIAS` is set)
- **Launch overrides (optional environment variables)**:
  - `DT_UPSCALER=dlss|off` — force DLSS or stock native rendering for the session
  - `DT_DLSS_PRESET=default|e|f|j|k|l|m` — lock DLSS render preset hint for the session (overrides both `Auto` and saved UI choice)
  - `DT_DLSS_MIP_BIAS=balanced|full|0|off` — lock negative mip LOD bias mode for the session
  - `DT_DLSS_SKIP_FXAA=0|off` — force running stock `fxaa_fs` even while DLSS is active
  - `DT_DLSS_OUTPUT_FP16=1` — force `RGBA16_FLOAT` upscaler output instead of native `BGRA8_UNORM` hardware copy
  - `DT_DLSS_LOG=1` — enable verbose NGX diagnostics
  - `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3` — override swapchain pacing if needed for Windows 11 HAGS/MPO compatibility
  - `DT_BYPASS_WATCHDOG=0|1` — override main-loop swapchain watchdog bypass
  - `DT_JITTER_SIGN_X=-1|1` / `DT_JITTER_SIGN_Y=-1|1` — override Halton jitter axis sign if debugging

## Requirements

1. Stock **Dirt Town** on Public and Staging 3 build `27535554`, earlier Public builds `27366926` or `27184849`, Staging builds `27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801` or `27267753`, or Legacy build `27140130`.
2. **Dirt Town Universal Mod Loader** with a host for your game build, providing the `version.dll` runtime plugin host.
3. User-supplied **`nvngx_dlss.dll`** downloaded locally by you from [NVIDIA DLSS 310.9.16 Windows x64](https://github.com/NVIDIA/DLSS/tree/9981c6350dc5/lib/Windows_x86_64/rel) (place next to `dirttown.exe` or inside your `dlss` plugin folder — `mods/dlss/` or `dt_mods/dlss/`):
   - Expected SHA-256: `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`
   - Never bundled and never downloaded by this mod or the Mod Loader (100% offline verification).
4. Compatible NVIDIA RTX GPU (RTX 20/30/40/50) and driver with NGX D3D12 support (RTX 50 Blackwell requires Windows R572+ / Linux R570+; Steam Deck / AMD / Intel / GTX 10-16 GPUs are unsupported — use `Dirt Town Temporal FSR` instead). On Optimus laptops, assign `dirttown.exe` to **High Performance (NVIDIA)** in Windows Graphics Settings.
5. **Linux / Steam Deck (Proton) only**: Set Dirt Town's Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%` (leave `PROTON_HIDE_NVIDIA_GPU` unset).

## Install

For Public or Staging 3 build `27535554`, use DLSS & DLAA `0.4.9` or later. Keep the native `mod.json` manifest intact. The loader checks the game executable and the provider DLL separately.

### Option A — Via Dirt Town Native Mod Loader (Recommended)
Import the DLSS & DLAA release ZIP in the Native Mod Loader, check **Dirt Town DLSS & DLAA** (alongside any other compatible plugins you want), pick your local `nvngx_dlss.dll`, and click **Apply to Steam**.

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
