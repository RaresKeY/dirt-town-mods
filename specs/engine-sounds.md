# Engine Sounds Mod (`mods/engine-sounds/`)

## 1. Purpose & Clean-Room Ownership
Standalone freestanding Win64 plugin (`engine_sounds.dll`, priority `45`) providing a 48 kHz polyphonic physical/harmonic engine audio synthesizer for Dirt Town (Steam builds `27184849` & `27140130`). All 170 bundled WAVs (`assets/audio/<profile>/*.wav`, 10 banks × 17 files) are 100% original author-owned clean-room 48 kHz mono PCM16 assets.

## 2. Capabilities
- **10 Built-In Engine Banks**: `utv_turbo_i3`, `utv_vtwin`, `hauler_diesel` (4-spd powershift), `dozer_diesel` (hydrostatic `+500 RPM`), `excavator_diesel` (governor `+420 RPM`), `medium_loader` (4-spd powershift), `truck_v8` (3-spd), `bandvagn_v6` (3-spd), `dirtbike_2t` (5-spd 2-stroke), `snowmobile_2t` (CVT 2-stroke).
- **24-Voice Polyphonic Mixer (`src/engine_voice_pool.h`)**: Supports up to 24 concurrent voices with closest-12 distance-priority mixing (cab-occupied vehicles always win priority), single-stage inverse-square rolloff, float gravel scrub, flooded/shut-off stalling (`running_hint == 0`), O(1) NaN-safe math, strict PCM16 mono WAV `fmt ` & overflow validation, and soft limiting with zero heap allocation in the audio mix path.
- **Public Service ABI (`sdk/dt_engine_sounds_api.h` -> `"dt.engine_sounds"` v1)**: Registered transactionally via `DtHostApi::register_service`. Allows `vehicle-framework` and third-party vehicle mods to acquire/update/release voices, trigger one-shots (`Start`/`Stop`/`BOV`/`Limiter`), and register up to 6 external custom WAV banks.
- **Stock Vehicle Modes (`Custom Only` / `Blend` / `Replace Stock`)**: Hooked cleanly inside `AudioManager::MixBlock` (`0xA5C083 -> 0xA58ED0`, preserving `float` peak return and unscaled/advanced stereo `cur_l/cur_r` smoothing under stock mutex `audio_obj + 0x1AB8`) with stable `Machine*` (`+0x00`) mirror keying; configured live in **MOD SETTINGS** and saved atomically to `<settings_dir>/settings.engine_sounds.toml` (`Custom Only (27140130)` on Build `27140130`).

## 3. Hook Footprint & Verification
- Chainable `hook_call` on `update_camera` and (`27184849`) `SDL_SetAudioStreamGetCallback` + `AudioManager::MixBlock`, plus chainable `hook_sdl_thunk` on `SDL_DestroyGPUDevice`. Zero non-chainable `hook_jump` sites; Win64 stack frames enforced `< 3584` B (`-Wframe-larger-than=3584` + `-Werror`).
- Verified by `mods/engine-sounds/tests/test_engine_sounds.cpp` (ASan+UBSan), `tests/test_plugins_freestanding.py`, `tests/test_vehicle_and_audio_mods.py`, and `scripts/verify_plugin_offsets.py`.
