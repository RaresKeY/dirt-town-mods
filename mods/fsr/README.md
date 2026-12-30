# Dirt Town Temporal FSR

Standalone native D3D12 AMD FidelityFX FSR runtime plugin (`fsr.dll`) for **Dirt Town** (Steam App `5275590`).

Works on AMD, Intel, and NVIDIA D3D12 GPUs without modifying `dirttown.exe` on disk, and composes cleanly alongside Outline Toggle, Resolution Picker, Tow-Chain Optimization, Stock Vehicle Optimization, and community plugins. *(Mutually exclusive with Dirt Town DLSS & DLAA — enable either FSR or DLSS.)*

## Features

- **Native D3D12 FidelityFX FSR + Native AA (100%)**: Evaluates AMD FidelityFX FSR Super Resolution and 100% FSR Native AA directly on the engine's D3D12 command list before HUD presentation, using native `B8G8R8A8_UNORM` output + hardware `SDL_CopyGPUTextureToTexture` DMA copies (with automatic `RGBA16_FLOAT` fallback if a driver rejects BGRA8 UAVs).
- **Full `R16G16_FLOAT` motion-vector pipeline & `"dt.temporal_mv"` v1 service**: Optimized CPU-precomputed camera depth-reprojection compute pass + stock rigid/skinned motion replay (`src/*.hlsl`), plus the `"dt.temporal_mv"` v1 inter-mod service (`sdk/dt_temporal_mv_api.h`) so custom 3D vehicle mods (`vehicle-framework`, `qh400-helicopter`, etc.) submit 28-byte or 32-byte `Vertex32` opaque rigid draws for per-pixel motion-vector replay.
- **Halton jitter, negative mip LOD bias, FXAA bypass & swapchain fixes**: Aligns opaque mesh jitter with terrain/water using ceiling Halton phase counts (`{8, 15, 18, 24, 32, 72}`), applies negative mip LOD bias to world texture samplers (`Balanced 0.5x`: `clamp(0.5 * log2(render/display), -1.5, 0.0)` by default, `Full 1.0x`: `clamp(log2(render/display), -3.0, 0.0)`, or `Off`), skips the redundant `fxaa_fs` pass under steady-state FSR (with on-demand materialization for screenshots and safe fallback), and uses triple-buffered `MAILBOX -> IMMEDIATE -> stock` swapchain presentation with minimized-window-safe watchdog gating.
- **Unified in-game Graphics & MOD SETTINGS controls** (**Settings → Graphics** and **Main Menu / ESC Pause Menu → MOD SETTINGS → TEMPORAL FSR**; changes save automatically to `settings.machine.toml`):
  - **Upscaler**: `On` / `Off` (`dt_upscaler_enabled`)
  - **Quality / Render Scale**: `Native AA (100%)`, `Ultra Quality (75%)`, `Quality (66.7%)`, `Balanced (58%)`, `Performance (50%)`, `Ultra Performance (33.3%)` (`render_scale`)
  - **RCAS Sharpening**: `Off`, `Low (0.25)`, `Medium (0.50)`, `High (0.80)` (`dt_fsr_sharpness`)
  - **Mip Bias**: `Balanced (0.5x - Recommended)`, `Full (1.0x - Max Sharp)`, `Off (Max FPS)` (`dt_fsr_mip_bias`; shows `[Env Locked]` when `DT_FSR_MIP_BIAS` is set)
- **Launch overrides (optional environment variables)**:
  - `DT_UPSCALER=fsr|off` — force FSR or stock native rendering for the session
  - `DT_FSR_SHARPNESS=off|low|medium|high|0|1|2|3` — lock RCAS sharpening preset for the session
  - `DT_FSR_MIP_BIAS=balanced|full|0|off` — lock negative mip LOD bias mode for the session
  - `DT_FSR_SKIP_FXAA=0|off` — force running stock `fxaa_fs` even while FSR is active
  - `DT_FSR_OUTPUT_FP16=1` — force `RGBA16_FLOAT` upscaler output instead of native `BGRA8_UNORM` hardware copy
  - `DT_SWAPCHAIN_MODE=stock|mailbox3|mailbox2|immediate3|immediate|vsync3` — override swapchain pacing
  - `DT_BYPASS_WATCHDOG=0|1` — override main-loop swapchain watchdog bypass
  - `DT_JITTER_SIGN_X=-1|1` / `DT_JITTER_SIGN_Y=-1|1` — override Halton jitter axis sign if debugging

## Requirements

1. Stock **Dirt Town** on Public and Staging 3 build `27535554`, earlier Public builds `27366926` or `27184849`, Staging builds `27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801` or `27267753`, or Legacy build `27140130`.
2. **Dirt Town Universal Mod Loader** with a host for your game build, providing `version.dll`.
3. User-supplied **`amd_fidelityfx_upscaler_dx12.dll`** downloaded locally by you from [AMD FidelityFX SDK 2.4.0 (Windows x64)](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/7539ae8b6568ad29ed78a753404351daf3b5cca7) (place inside `mods/fsr/` or next to `dirttown.exe`):
   - Expected SHA-256: `aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace`
   - Never bundled and never downloaded by this mod or the Mod Loader (100% offline verification).
4. **Linux / Steam Deck (Proton) only**: Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`.

## Install

For Public or Staging 3 build `27535554`, use Temporal FSR `0.4.7` or later. Keep the native `mod.json` manifest intact. The loader checks the game executable and the provider DLL separately.

- **Via Native Mod Loader (Recommended)**: Import the release ZIP, check **Dirt Town Temporal FSR** (uncheck DLSS if imported), select your local `amd_fidelityfx_upscaler_dx12.dll`, and click **Apply Mods to Steam**.
- **Standalone CLI** (Python 3.10+, requires `version.dll` from Native Mod Loader):
  ```bash
  python3 install.py install "/path/to/Dirt Town" --fsr-dll "/path/to/amd_fidelityfx_upscaler_dx12.dll"
  python3 install.py status "/path/to/Dirt Town"
  python3 install.py uninstall "/path/to/Dirt Town"
  ```

## Rebuilding `fsr.dll` from Source (Zero Game Files Needed)

Requires only Clang + LLD (`clang`, `clang++`, `lld-link`, `llvm-dlltool`) and Microsoft DXC v1.10.2611:

```bash
python3 build.py --dxc "/path/to/dxc" --out fsr.dll
```
