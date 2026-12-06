# Dirt Town DLSS & DLAA Spec

## Status & Scope

- **Version**: `0.1.0`
- **Target game**: Dirt Town Steam App `5275590`, Build `27140130`.
- **Owning sources**: [mods/dlss/mod.json](../mods/dlss/mod.json), [mods/dlss/build.py](../mods/dlss/build.py), [mods/dlss/install.py](../mods/dlss/install.py), `mods/dlss/src/*`.
- **Strict isolation**: Contains **only** NVIDIA DLSS/DLAA, motion-vector generation/replay, jitter alignment, swapchain latency fix, and persistent Graphics upscaler controls. Excludes AMD FSR, outline toggle, resolution picker, tow optimization, materials, and in-game mod menu hooks.

## Runtime Behavior

1. **PE Layout**:
   - `.dtview` (`0xC0000080`, `SizeOfRawData = 0`, `PointerToRawData = 0`): ~2.7 MiB virtual zero-initialized BSS for camera history, NGX session state, and rigid/skinned draw history. Keeps `dlss.patch` compact (~80 KiB raw instead of ~2.86 MiB).
   - `.dtprobe` (`0x60000020`): Freestanding C++20/x86-64 hook code and 4 embedded DXIL 6.2 motion shaders (`camera-motion`, `rigid-vs`, `rigid-ps`, `skin-motion`), linked with zero `.data`/`.bss`/`.got` relocations.
2. **Rendering & Motion Pipeline**:
   - Preserves scene depth attachment with sampler usage (`DEPTH_EDITS`).
   - Applies phase-matched Halton sub-pixel jitter to main camera projection and aligns opaque rigid/skinned mesh draws (`0x140BE3EA4`) to the same jittered view.
   - Dispatches `camera-motion` compute pass, then replays dynamic rigid and skinned avatar draws into the RG32 motion buffer.
   - Loads `nvngx_dlss.dll` dynamically via NVIDIA driver NGX exports (`_nvngx.dll` / `nvngx.dll` restricted to System32, feature DLL discovered beside `dirttown.exe`) and evaluates DLSS/DLAA before HUD blit.
   - Switches swapchain presentation to triple-buffered `MAILBOX` (3 frames in flight) to avoid DXGI latency stalls (overrideable via `DT_SWAPCHAIN_MODE`).
3. **Settings & Controls**:
   - Adds **Upscaler** (`On`/`Off`) and **Preset** (`DLAA 100%`, `Ultra Quality 75%`, `Quality 66.7%`, `Balanced 58%`, `Performance 50%`, `Ultra Performance 33.3%`) under **Settings → Graphics**, persisted to `settings.machine.toml` (`dt_upscaler_enabled`, `render_scale`).
   - Environment overrides: `DT_UPSCALER=dlss|off`, `DT_DLSS_PRESET=default|j|k|l|m`, `DT_SWAPCHAIN_MODE=...`, `DT_JITTER_SIGN_X/Y`.

## External Dependency
- Requires locally supplied `nvngx_dlss.dll` from NVIDIA DLSS `310.9.16` (Windows x64, SHA-256 `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e`). Never bundled.

## Verification & Limits
- Freestanding C++20 compilation (`-Wall -Wextra -Werror -ffreestanding`) with zero undefined non-`dt_` symbols and zero `.data`/`.bss`/`.got` sections is enforced in `tests/test_dlss_freestanding.py` and CI.
- Rebuilt standalone `dlss.patch` is verified via round-trip patch application against stock build `27140130` and Proton runtime boot verification.
- Native Windows host execution and online co-op remain unverified (tracked in [TODO.md](../TODO.md)).
