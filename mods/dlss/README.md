# Dirt Town DLSS & DLAA

Standalone native D3D12 NVIDIA DLSS and DLAA runtime plugin (`dlss.dll`) for **Dirt Town** (Steam App `5275590`, Build `27184849`, with backwards compatibility for Build `27140130`).

Never modifies `dirttown.exe` on disk and runs alongside Outline Toggle, Resolution Picker, Tow-Chain Optimization, and other Dirt Town Native Mod Loader plugins simultaneously. *(Mutually exclusive with Dirt Town Temporal FSR — enable either DLSS or FSR.)*

## Features

- **Native D3D12 NGX integration**: Runs NVIDIA DLSS Super Resolution and native-resolution DLAA directly on the engine's D3D12 command list.
- **Full motion-vector pipeline**: Camera depth-reprojection compute pass + rigid mesh and skinned avatar motion replay (`src/*.hlsl`).
- **Halton jitter, negative mip LOD bias, FXAA bypass & swapchain fixes**: Aligns opaque mesh jitter with terrain/water, applies NVIDIA's negative texture mip LOD bias (`clamp(log2(render_width / display_width) - 1.0, -3.0, 0.0)`) to world texture samplers while DLSS is active (reverting cleanly to `0.0` when Off/Native), skips the unused post-process `fxaa_fs` pass under steady-state DLSS (with on-demand materialization for screenshots/Workshop captures and safe fallback), and switches swapchain presentation to triple-buffered `MAILBOX` (`3` frames in flight) to prevent DXGI latency stalls.
- **Composable in-game Graphics & MOD SETTINGS controls** (**Settings → Graphics** and **Main Menu / ESC Pause Menu → MOD SETTINGS**):
  - **Upscaler**: `On` / `Off` (saved to `settings.machine.toml`)
  - **Quality / Render Scale**: `DLAA (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)`
  - **DLSS Preset** (live-switchable without restarting, persisted as `dt_dlss_preset` in `settings.machine.toml`, displays detected GPU name & card-specific recommendation):
    - `Auto` — selects **Preset K (FP16 Transformer)** on detected RTX 20/30 cards and **Preset M (Transformer v2)** on detected RTX 40/50 cards
    - `Preset K` — Fast FP16 Transformer *(Recommended for RTX 20 / RTX 30)*
    - `Preset M` — Transformer v2 *(Recommended for RTX 40 / RTX 50)*
    - `Preset L` — 4K Ultra Performance
    - `Preset J` — Legacy Transformer
    - `Driver Default` — NGX automatic preset (`0`)
- **Launch overrides (optional environment variables)**:
  - `DT_UPSCALER=off` — force stock native rendering for the session
  - `DT_DLSS_PRESET=default|j|k|l|m` — lock DLSS render preset hint for the session (overrides both `Auto` and saved UI choice)
  - `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3` — override swapchain pacing if needed for Windows 11 HAGS/MPO compatibility
  - `DT_DLSS_MIP_BIAS=0|off` — disable automatic negative mip LOD bias for A/B texture comparisons
  - `DT_DLSS_SKIP_FXAA=0|off` — force running stock `fxaa_fs` even while DLSS is active

## Requirements

1. Stock **Dirt Town** Steam Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`) or backwards-compatible Build `27140130` (`2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
2. **Dirt Town Native Mod Loader (`v0.4.0+`)** providing the `version.dll` runtime plugin host.
3. User-supplied **`nvngx_dlss.dll`** downloaded locally by you from [NVIDIA DLSS 310.9.16 Windows x64](https://github.com/NVIDIA/DLSS/tree/9981c6350dc5/lib/Windows_x86_64/rel) (place next to `dirttown.exe` or inside `mods/dlss/`):
   - Expected SHA-256: `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`
   - Never bundled and never downloaded by this mod or the Mod Loader (100% offline verification).
4. Compatible NVIDIA RTX GPU (RTX 20/30/40/50) and driver with NGX D3D12 support (RTX 50 Blackwell requires Windows R572+ / Linux R570+; Steam Deck / AMD / Intel / GTX 10-16 GPUs are unsupported — use `Dirt Town Temporal FSR` instead). On Optimus laptops, assign `dirttown.exe` to **High Performance (NVIDIA)** in Windows Graphics Settings.
5. **Linux / Steam Deck (Proton) only**: Set Dirt Town's Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%` (leave `PROTON_HIDE_NVIDIA_GPU` unset).

## Install

### Option A — Via Dirt Town Native Mod Loader (Recommended)
Import `dirt-town-dlss-dlaa-0.4.2-b27184849.zip` in the Native Mod Loader, check **Dirt Town DLSS & DLAA** (alongside any other compatible plugins you want), pick your local `nvngx_dlss.dll`, and click **Apply to Steam**.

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
