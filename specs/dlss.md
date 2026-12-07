# Dirt Town DLSS & DLAA Spec

## Status & Scope

- **Version**: `0.4.0`
- **Target game**: Dirt Town Steam App `5275590`, Build `27184849` (backwards-compatible with Build `27140130`).
- **Owning sources**: [mods/dlss/mod.json](../mods/dlss/mod.json), [mods/dlss/build.py](../mods/dlss/build.py), [mods/dlss/install.py](../mods/dlss/install.py), `mods/dlss/src/*`.
- **Strict isolation**: Contains **only** NVIDIA DLSS/DLAA, motion-vector generation/replay, jitter alignment, swapchain latency fix, and persistent Graphics upscaler controls. Excludes AMD FSR, outline toggle, resolution picker, tow optimization, materials, and unrelated mod features.

## Runtime Plugin Architecture (`dlss.dll`)

1. **Standalone Win64 Freestanding Plugin**:
   - Compiled by [mods/dlss/build.py](../mods/dlss/build.py) using Clang + LLD (`--target=x86_64-pc-windows-msvc -ffreestanding /nodefaultlib`) + DXC v1.10.2611 with **zero stock game files required at build time**.
   - Compact PE DLL (~59 KiB on disk): imports **only** `kernel32.dll`, exports **only** `dt_mod_init`, embeds the 4 DXIL 6.2 motion-vector shaders in `.rdata`, and keeps ~2.7 MiB of camera/NGX/draw history buffers zero-initialized in `.bss` (`0` raw bytes on disk).
   - Loaded by Dirt Town Native Mod Loader's `version.dll` runtime host via [DtHostApi v1](../sdk/dt_mod_api.h). Never modifies `dirttown.exe` on disk.
2. **Rendering & Motion Pipeline**:
   - Patches scene depth attachment sampler usage in memory via `api->patch_bytes()`.
   - Installs chainable hooks (`api->hook_call`, `api->hook_sdl_thunk`) and mid-function capture hooks (`api->hook_jump`) using ASLR-safe RVAs.
   - Applies phase-matched Halton sub-pixel jitter to main camera projection and aligns opaque rigid/skinned mesh draws (`rva 0xC2A7C4` on `27184849`, `0xBE3EA4` on `27140130`) to the same jittered view, adapting automatically to `Renderer +0x48` tail offsets and build-specific trampoline registers.
   - Dispatches `camera-motion` compute pass, then replays dynamic rigid and skinned avatar draws into the RG32 motion buffer.
   - Loads `nvngx_dlss.dll` dynamically via NVIDIA driver NGX exports (`_nvngx.dll` / `nvngx.dll` restricted to System32, feature DLL discovered beside `dirttown.exe`) and evaluates DLSS/DLAA before HUD blit.
   - Switches swapchain presentation to triple-buffered `MAILBOX` (3 frames in flight) to avoid DXGI latency stalls (overrideable via `DT_SWAPCHAIN_MODE`).
3. **Composable Settings & Controls**:
   - Registers **Upscaler** (`On`/`Off`) and **Preset** (`DLAA 100%`, `Ultra Quality 75%`, `Quality 66.7%`, `Balanced 58%`, `Performance 50%`, `Ultra Performance 33.3%`) under **Settings → Graphics** via `api->register_graphics_row()`, composing cleanly with any other mod that adds Graphics rows.
   - Persists settings in `settings.machine.toml` (`dt_upscaler_enabled`, `render_scale`).
   - Environment overrides: `DT_UPSCALER=dlss|off`, `DT_DLSS_PRESET=default|j|k|l|m`, `DT_SWAPCHAIN_MODE=...`, `DT_JITTER_SIGN_X/Y`.

## External Dependency
- Requires locally supplied `nvngx_dlss.dll` from NVIDIA DLSS `310.9.16` (Windows x64, SHA-256 `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`). Never bundled and never downloaded by the mod or loader.

## Verification & Limits
- `tests/test_plugins_freestanding.py` compiles and links all Win64 COFF sources into `dlss.dll` in CI and verifies `kernel32.dll`-only imports, `dt_mod_init`-only export, and compact virtual `.bss` size (< 256 KiB).
- Verified live on Linux + Steam Proton (NVIDIA RTX 2080 Ti) against 100% untouched stock `dirttown.exe` alongside a second chained plugin (`Host bootstrap complete: 2 plugin(s) active.` + `NvAPI_D3D12_LaunchCubinShader: OK`).
- Native Windows host execution and online co-op remain unverified. [Roadmap](../ROADMAP.md)
