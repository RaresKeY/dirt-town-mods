# Engine Sounds Mod (`mods/engine-sounds/`)

## 1. Purpose & Clean-Room Ownership
Standalone freestanding `client_only` Win64 plugin (`engine_sounds.dll`, priority `45`) providing a 48 kHz stereo 3D polyphonic physical/harmonic **stock Dirt Town vehicle** engine audio overhaul and reusable clean-room WAV bank library for Dirt Town (Steam builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`). Unsupported executables return `DT_MOD_ERR_UNSUPPORTED_BUILD` before registering any hooks or services. Safe to run alone in vanilla or modded lobbies without `vehicle-framework` (custom Vehicle Framework vehicles now run 48 kHz engine synthesis natively inside `vehicle-framework` using byte-identical shared DSP headers). All 209 bundled WAVs (`assets/audio/<profile>/*.wav`, 12 banks × 17 files + 5 shared wheeled/tracked undercarriage WAVs in `assets/audio/undercarriage/`) are 100% original author-owned clean-room 48 kHz mono PCM16 assets.

## 2. Capabilities
- **13 Calibrated Built-In Profiles (backed by 12 Clean-Room WAV Banks + 5 Shared Undercarriage WAVs)**: `utv_turbo_i3`, `utv_vtwin`, `hauler_diesel` (4-spd powershift; also maps `hooklift`), `dozer_diesel` (hydrostatic `+500 RPM`; also maps `feeder`), `excavator_diesel` (governor `+420 RPM`; also maps `wheeled_crusher` & `screener`), `medium_loader` (4-spd powershift; also maps `large_loader` & `compactor`), `tractor_diesel` (4-spd wheeled tractor 800–2300 RPM sharing `dozer_diesel` WAV bank; maps `tractor` & `tractor_terror`), `truck_v8` (3-spd), `bandvagn_v6` (3-spd), `dirtbike_2t` (6-spd 2-stroke matching `dirtbike.toml`), `snowmobile_2t` (CVT 2-stroke), `dirtbike_450_4t` (5-spd 450cc 4-stroke motocross single, 2.0k–11.2k RPM), `dozer_liebherr_v8` (hydrostatic V8 turbo crawler dozer, 800–1560 RPM governed range + cavernous muffler & breathy 540–1340 Hz turbo whistle/wind-up).
- **Decoupled Shared Undercarriage / Ground-Contact Library (`DtEngineContactKind`)**: Separates wheeled vs tracked rolling contact cleanly into 5 shared clean-room WAVs (`moto_tires.wav`, `offroad_tires.wav`, `heavy_tires.wav`, `rubber_tracks.wav`, `steel_tracks.wav`, loaded lazily on the background worker on first bank request) routed through `contact_curve_for(ContactKind, top_speed_mps)` onto independent `gravel_loop` (wheels) and `track_loop` (tracks) voices. Individual engine banks retain the 17-WAV contract (with clean non-periodic wheel gravel in `tire_gravel.wav` as standalone fallback), allowing any engine bank to pair live with any wheeled or tracked chassis (including live donor swaps) with independent `Whl`/`Trk` trims in **MOD SETTINGS** (`track_pct` in `settings.engine_sounds.toml`).
- **40-Voice Stereo 3D Polyphonic Mixer (`src/engine_voice_pool.h`)**: Supports up to 40 concurrent voices (32 stock mirrors + 8 custom service vehicles) with closest-12 distance-priority mixing (cab-occupied vehicles always win priority), 4-point cubic Hermite loop resampling + per-sample gain/pitch/panning smoothing (`cur_gain_l`/`cur_gain_r`, `~2.6 ms`) + `256`-sample live undercarriage clip crossfade + `192`-sample overlapping one-shot retrigger tails + `24`/`64`-sample one-shot edge micro-fades, smooth fade-out on voice cull/deactivation, single-stage float summation (`render_float()`) feeding one final stereo soft limiter and 16-bit quantization pass, stereo 48 kHz PCM16 equal-power spatial panning from `DtCamera::yaw` (centered equal L/R when `cab_camera == true`), smooth bounded Doppler pitch shift (`+/- 12%` clamp with spawn/teleport immunity), stationary `HydrostaticGovernor` hydraulic pump whine pitch tracking RPM + load at 0 m/s, single-stage inverse-square rolloff, float gravel/track contact intensity, flooded/shut-off stalling (`running_hint == 0`), `shots_gain` + cab attenuation on one-shots, O(1) NaN-safe math, strict PCM16 mono WAV `fmt ` & overflow validation, calibrated stock-matched output trim (`kEngineMixTrim = 0.28f`) synced live to Dirt Town's `Settings::volume` (`get_settings` `0xA22CB0 + 0x14` / `0x9E6C90 + 0x0C`), `AudioManager::muted` (`+0x1A98`), pause/menu & Windows minimize mute with `SDL_ClearAudioStream` + `128`-frame (`2.7 ms`) cosine ramp-to-zero flush (`0x13CF140` / `0x135BF40`), `128 ms` (`24576 B`) push-stream hitch cushion, audio-device open retry cooldown, and zero heap allocation in the audio mix path.
- **Public Service ABI (`sdk/dt_engine_sounds_api.h` -> `"dt.engine_sounds"` v1)**: Registered transactionally via `DtHostApi::register_service`. Exposes the 12 built-in stock WAV banks as an optional fallback for third-party vehicle mods (and for `vehicle-framework` blueprints that reference a built-in stock profile without bundling their own WAV bank), allowing callers to acquire/update/release voices, pass per-profile or live per-frame `DtEngineContactKind` overrides (`DT_ENG_CONTACT_AUTO .. DT_ENG_CONTACT_NONE`), trigger one-shots (`Start`/`Stop`/`BOV`/`Limiter`), adjust global `DtEngineLayerMix` and `set_track_gain`/`get_track_gain` trims (additive tail checked via `DT_ENG_API_HAS_FIELD`), and register custom WAV banks (fast metadata validation checking `engine_idle_ext.wav` presence in `< 0.05 ms` without blocking startup on 17-WAV disk decode, deferring PCM decoding to the background loader on first voice demand with atomic `VirtualFree` rollback on failure and clean upgrade of unloaded placeholder profiles).
- **On-Demand Asynchronous Per-Bank WAV Loader (`src/engine_voice_pool.h`, `src/plugin_main.cpp`)**: Eliminates Frame-1 `UpdateCamera` disk I/O hitches by performing **zero** eager built-in WAV loading at startup (0 files read, 0 worker threads spawned until an active stock vehicle or API voice actually requests a bank). Tracks per-bank atomic `BankLoadState` (`Unloaded -> Loading -> Loaded / Failed`) and a lock-free `bank_request_mask` serviced by a lazily created persistent Win32 worker thread woken via auto-reset `CreateEventW`/`SetEvent` using worker-private `.bss` path/log scratch buffers. Alias profiles (`tractor_diesel -> dozer_diesel`) resolve via `resolve_bank_owner_index()` to share one physical bank with zero duplicate disk reads or RAM. While a requested bank is `Loading`, active voices output clean silence and smoothly fade in (`crank_env = 0.0f` reset on binding) as soon as the bank publishes with `__ATOMIC_RELEASE`. Uses 64-bit word-copy `memcpy`/`memset` (`__builtin_memcpy_inline`), and joins/closes the worker thread cleanly in `hook_destroy_gpu_device()` (never waiting inside `DllMain`).
- **Stock Vehicle Modes (`Replace Stock` default / `Blend` / `Off (API Only)`)**: Available on all supported builds via `AudioManager::MixBlock` and all 3 `SampleEngine` call sites inside `MixBlock`. Defaults to `Replace Stock` on supported builds (overridable via `settings.engine_sounds.toml` and live **MOD SETTINGS**) now that custom vehicles do not depend on `engine-sounds`. Scales synthesized engine samples + cab body rumble (`+off_voice_cab_res_a/b`) BEFORE spatial reflections/reverb so `Replace Stock` has zero stock reflection/reverb bleed while leaving gain smoothers and non-engine material/rolling sub-channels intact. Scans up to 256 `AudioManager::voices` entries and packs up to 32 active matched engines (always reserving priority for the active cab vehicle and prioritizing running/ramping vehicles over walkers, non-motorized trailers, and parked machines so vehicles past index 31 in crowded or co-op saves are never skipped), with stable `Machine*` (`+0x00`) keying, bounds-guarded `low_gain_keys` dropout tracking, live cab detection against the true voice index, stereo power/azimuth recovery from `aim_l/aim_r`, and starter and RPM target checks for cold-start (`DT_ENG_SHOT_START`) and stop transitions. Per-voice & output readiness gating (`src/stock_fallback.h`) publishes lock-free `Machine*` readiness and SDL output liveness (open + resumed + actively pushing **nonzero audible PCM16** with `150 ms` sustained-silence revocation + confirmed draining, with `500 ms` stall & stale-pump watchdogs, checked `SDL_GetAudioStreamQueued` / `SDL_ClearAudioStream` / `SDL_PutAudioStreamData`, playback `SDL_EVENT_AUDIO_DEVICE_REMOVED` / `FORMAT_CHANGED` (`0x1101`/`0x1102`) immediate 0-ms drain revocation + `SDL_EVENT_AUDIO_DEVICE_ADDED` (`0x1100`) retry-cooldown wake while ignoring recording devices, bounded-rate bank/SDL failure logging, and ~`6 ms` anti-click stock gain ramps) so matched stock voices are NEVER attenuated while a mirror voice is missing/culled, its WAV bank is loading/failed/silent, or the replacement SDL stream is unavailable, disconnected, muted, or stalled. Window minimize mute classifies SDL3 `SDL_EVENT_WINDOW_MINIMIZED` (`0x209`) vs `RESTORED`/`MAXIMIZED`/`SHOWN`/`FOCUS_GAINED`/`ENTER_FULLSCREEN`/`LEAVE_FULLSCREEN` (`0x20B`/`0x20A`/`0x202`/`0x20E`/`0x217`/`0x218`) without misclassifying `SDL_EVENT_WINDOW_RESIZED` (`0x206`), `PIXEL_SIZE_CHANGED` (`0x207`), `FOCUS_LOST` (`0x20F`), `DISPLAY_CHANGED` (`0x213`), or `OCCLUDED` (`0x216`). Configured live in **MOD SETTINGS** (including layer balance trims) and saved atomically to `<settings_dir>/settings.engine_sounds.toml`.

### Mixer settings persistence

The gain and voice counts sit beside the two volume buttons. Engine, turbo
and CVT trims use a separate row. Wheel, track and one-shot trims share
the next row with Reset Mix.


The mixer uses its current values while the settings directory or file is
unavailable. The settings panel makes edits available after a successful
read or confirmed absence. A mixer service setter still takes effect
immediately. If called before that read, the setter's fields are applied
over the settings file when it becomes available. The layer-mix setter
updates its six layer gains. The track setter updates the independent
tracked undercarriage gain.

The plugin writes settings through a temporary file and retries failed
writes and replacements. Host regressions cover delayed reads, preserving
untouched gains and mute state, repeated setters, independent layer and
track gains, first-run defaults, and retry after failed replacement. The
shipping DLL still needs an in-game settings and relaunch check.

### Background bank loading

Voice requests queue bank loads. The scene callback starts or wakes the
worker after collecting the frame's requests. If a scene callback was
skipped, the camera callback services the same queue after its fallback
audio pump. A failed event or thread creation leaves the queue pending.
The next eligible callback retries at most once every 500 ms, including
when the same voices remain active. The worker alone reads and decodes
the WAV files. Stock replacement waits for bank and output readiness.

The host regression injects event and thread creation failures followed
by recovery. It checks retry timing, handle cleanup, and that each queued
bank becomes ready only after the worker consumes its request.

## 3. Hook Footprint & Verification

Engine Sounds 0.2.11 supports Staging 5 `27700264` (`0x1BA0` voice stride, cab resonance `+0x1ABC/+0x1AC0`), Staging 4 `27634278` and `27601761` (`{data, size, cap}` vector ABI, `0x1B60` voice stride, cab resonance `+0x1A7C/+0x1A80`), and Public/Staging 3 `27535554` (`{data, size, cap}` vector ABI, `0x1B60` voice stride, cab resonance `+0x1A7C/+0x1A80`) alongside Staging 3 `27489676`, `27427751`, `27397682`, Public `27366926`, Staging 2 `27314317`, `27290801`, `27267753`, Public `27184849`, and Legacy `27140130` (13 builds total). It scans up to 256 `AudioManager::voices` slots packed into the 32-slot active attenuator/mirror tables with cab-vehicle priority, fires `DT_ENG_SHOT_START` on newly acquired cold starts (`starter > 0.5`), and verifies nonzero replacement PCM16 and playback device liveness before attenuating stock voices. The plugin selects a profile using the exact executable SHA-256. An unknown or unverified executable returns `DT_MOD_ERR_UNSUPPORTED_BUILD` before any hook or service is registered.

- Public `27535554` and Staging 4 `27634278`/`27601761` use `{data, size, cap}` vector ABI (`vec_size_abi = true`), `0x1B60` voice stride, and cab resonance at `+0x1A7C`/`+0x1A80`, while keeping audio mutex (`+0x1AF0`), voice vector (`+0x1B78`), and gain/RPM/starter/idle offsets aligned with `27489676`..`27290801`. On `27535554`, `hook_audio_mix_block` wraps `MixBlock` (`0xBB1763 -> 0xBAD3E0`) under mutex lock/unlock (`0x19D1A30`/`0x19D1C60`), all three `SampleEngine` (`0xB99F30`) call sites (`0xBAEB50`, `0xBAEDC7`, `0xBAF162`) are hooked, `DtPaperButton` uses the 6-argument ABI (`0x137AAF0`), and SDL thunks/dynapi slots follow `sdl_thunk_delta = 0xD9FE0` / `sdl_slot_delta = 0x234FA0`. Public `27366926` and Staging `27489676`, `27427751`, `27397682`, `27314317` and `27290801` have separate executable profiles with `0x1B20` stride and cab resonance `+0x1A3C`/`+0x1A40`. The three `SampleEngine` hooks still run within `MixBlock` under the audio mutex.
- Chainable `hook_call` on `update_camera`, `scene_post` (deferring unmuted listener updates & audio mixing until after `vehicle-framework`, `ridge10-glider`, and `qh400-helicopter` finalize camera overrides in `View_0`), `SDL_SetAudioStreamGetCallback`, `AudioManager::MixBlock`, and all 3 `SampleEngine` call sites inside `MixBlock` (using compile-time constant stride division for `0x1B60`, `0x1B20`, `0x1B00`, and `0x1AE0` in the audio callback and branchless-fast loop indexing in `sample_loop_cubic`), plus chainable `hook_sdl_thunk` on `SDL_DestroyGPUDevice` and `SDL_PollEvent` (window minimize/fullscreen & playback audio-device event handling). Zero non-chainable `hook_jump` sites; Win64 stack frames enforced `< 3584` B (`-Wframe-larger-than=3584` + `-Werror`).
- Verified offline by `mods/engine-sounds/tests/test_engine_sounds.cpp` (ASan+UBSan), `mods/engine-sounds/tests/test_stock_bridge.cpp` (ASan+UBSan across all 10 supported builds), `tests/test_engine_sounds_build.py`, `tests/test_plugins_freestanding.py`, `tests/test_vehicle_and_audio_mods.py`, `tests/test_engine_build_budget.py`, and `scripts/verify_plugin_offsets.py` (0 mismatches, 0 illegal overlaps, 0 contract failures on `27601761`, `27290801`, and `27140130`).

The Linux host test `tests/test_engine_sounds_build.py` checks profile selection,
unsupported-build gating, DLL size ceiling (`< 256 KiB`),
manifest-version startup log string, and hook registration across all 13 manifest
hashes. On all 13 builds, `mods/engine-sounds/tests/test_stock_bridge.cpp` runs
the production callbacks with synthetic hauler, dozer, pickup truck (`truck` ->
`truck_v8`, 700 RPM idle) and hooklift (`hooklift` -> `hauler_diesel`, 600 RPM
idle) voice records, unmatched neighboring voices (including crowded worlds with
40+ walkers, trailers, parked machines, and 40+ distant low-gain running trucks
ahead of the player's cab vehicle at slot 41), the shipped WAV files, and a
simulated draining SDL queue. It checks that stock audio plays during bank
loading, failed bank loads, and silent all-zero WAV banks; that cold starts fire
`start_shot` and replacement PCM continues seamlessly without mirror recreation
after the starter disengages, through steady idle in exterior and cab views,
under throttle, and on returning to idle; that window resize, Alt+Enter
fullscreen transitions, focus loss/gain, and skipped `scene_post` frames never
stall or falsely mute playback; and that SDL open, resume, queue, put, clear,
stall, and playback device-removal failures restore stock audio cleanly and
recover upon device reconnect (`SDL_EVENT_AUDIO_DEVICE_ADDED`). Live vehicle
data and physical playback still require an in-game check.

## 4. Bug Fix & Verification — No engine audio in Replace Stock

A 10 December 2026 Nexus Mods report for Engine Sounds `0.2.0-0.6.4` (Public-Staging) describes silent vehicles in **Replace Stock** and audio returning in **Blend** or **Off (API Only)**. The exact Dirt Town build, vehicle, platform, loader version, and other enabled mods are unknown.

Two compounding runtime defects in `mods/engine-sounds/src/plugin_main.cpp` explained the symptom:
1. **Unconditional stock attenuation before replacement readiness**: `hook_audio_mix_block()` matched stock voices by profile name alone, causing `hook_sample_engine()` to zero engine samples and cab resonance in Replace Stock even when a mirror voice was missing/culled, its WAV bank was unloaded/loading/failed, or the replacement SDL stream failed to open/resume/push, was muted, or stalled. Blend retained 55% stock signal and Off retained 100%, so switching modes restored audio whenever replacement output was unavailable.
2. **Misclassified SDL3 window resize event (`0x206`)**: `hook_sdl_poll_event()` treated `0x206` (`SDL_EVENT_WINDOW_RESIZED` in SDL3) as `SDL_EVENT_WINDOW_MINIMIZED` (actual SDL3 value `0x209`) and treated `0x209` as `RESTORED` (`0x20B`) / `0x208` as `MAXIMIZED` (`0x20A`). Any launch fullscreen/borderless transition or window resize delivering `0x206` after `SHOWN`/`FOCUS_GAINED` latched `g_window_minimized = true`, muting the replacement stream while Replace Stock continued zeroing stock engines.

- [x] **Keep stock engine audio until replacement playback is ready & fix SDL3 window event mute (`src/stock_fallback.h`, `src/plugin_main.cpp`, `tests/test_engine_sounds.cpp`).**
  - Published lock-free per-voice `Machine*` readiness and SDL output health (`StockReadinessTable` + `SdlOutputHealth` + `StockMixAttenuator`) to the audio callback with ~`6 ms` anti-click linear ramps, key-tracked vector-reorder stability, checked `SDL_ResumeAudioStreamDevice` / `SDL_GetAudioStreamQueued` / `SDL_PutAudioStreamData`, `500 ms` drain-stall & audio-thread stale-pump watchdogs, and bounded-rate failure/recovery logging (`BoundedLogGate`) for WAV bank and SDL output stages.
  - Fixed `hook_sdl_poll_event()` to use SDL3 `SDL_EVENT_WINDOW_MINIMIZED` (`0x209`) and `RESTORED`/`MAXIMIZED`/`SHOWN`/`FOCUS_GAINED` (`0x20B`/`0x20A`/`0x202`/`0x20E`).
  - Added host ASan+UBSan regression coverage in `mods/engine-sounds/tests/test_engine_sounds.cpp` for loading/failed banks, missing/culled mirrors, SDL open/resume/push/queue/stall/mute failures, stale-pump watchdog, live drop-out & recovery, Off/Blend/Replace mode switches, bounded-rate logging, SDL3 window events, and concurrent lock-free writer/reader stress.
The main thread publishes the replacement machine keys and mask as one
generation. If publication overlaps an audio read, the mixer uses its
stock fallback for that block. It never waits on the render thread. The
host test rotates all 32 keys through 30,000 generations and checks that
each accepted snapshot belongs to a single frame.

- [ ] **Live in-game verification on Staging 4 `27601761` (and Public/Staging regression baselines).**
  - Verify the fixed build starting with Engine Sounds alone. Compare the same supported stock vehicle across Off, Blend, and Replace from a cold start, through steady idle and throttle, across window resize/Alt+Enter fullscreen transitions, audio output disconnect/reconnect, and live mode switches. Record the vehicle, game and loader builds, platform, enabled mods, bank state, stream results, and whether replacement audio reaches the physical output. Repeat with Vehicle Framework enabled if the standalone run differs.
  - Verify audible replacement at idle and under throttle in cab and exterior views, stock fallback during a delayed or failed bank load and a stream/device failure, and clean recovery when replacement output becomes available. Cover Blend and Off in the same run.

## 5. Bundled audio storage

The Windows All-in-One ZIP exceeds 65 MiB even with every WAV removed.
[v0.6.5 release](https://github.com/RaresKeY/dirt-town-mods/releases/tag/v0.6.5)

In an offline check, all 209 shipped Engine Sounds WAVs were encoded
with FLAC level 8, with padding and seek tables disabled. Every decoded
48 kHz mono PCM16 sample matched the original, for a total of 36,017,060
decoded bytes.

| Quantity | Bytes | MiB |
|---|---:|---:|
| Released Windows All-in-One ZIP | 194,180,044 | 185.18 |
| Compressed member data excluding all 321 WAVs | 144,260,661 | 137.58 |
| Current Engine Sounds WAV members (ZIP-compressed) | 33,588,541 | 32.03 |
| Engine Sounds FLAC members with ZIP Deflate level 9 | 13,675,927 | 13.04 |
| Projected savings from the audio payload swap | 19,912,614 | 18.99 |
| Projected ZIP before decoder and packaging changes | 174,267,430 | 166.19 |

The current reader opens individual PCM16 WAV files on the bank worker.
Any compressed bank implementation needs to decode and validate those
clips before publishing readiness, preserve sample counts and the custom
WAV registration path, and keep decoded PCM available to the mixer.

A standalone native proof encoded the same clips with fourth-order sample
differences, a signed fold, byte-plane shuffling and DEFLATE. It decoded all
36,017,060 PCM bytes exactly and rejected 442 malformed inputs under ASan and
UBSan. The compressed members totaled 17,004,939 bytes. With the v0.6.6
Windows bundle, that projects a 15.82 MiB saving before decoder and packaging
changes.

In the Linux proof, median warm bank read and decode time rose from 0.62 ms
with WAV to 19.27 ms packed. The first pass with advisory cache eviction
measured 7.26 ms and 25.13 ms respectively. These timings measure the
standalone decoder and file reads. An A/B test on the same packed bytes
lowered median warm bank read and decode from 19.07 ms to 15.79 ms across
96 matched observations. SSE2 reconstruction and slicing-by-eight IEEE
CRC-32 reduced that part of the work from 5.87 ms to 2.71 ms. Both variants
reproduced all PCM bytes and rejected all 442 malformed inputs under ASan
and UBSan. Inflation accounts for 75.2% of the optimized decode time.

A freestanding Win64 fixture used the in-tree inflater and ran under Proton
in a private offscreen session. All 209 packed clips matched the original
36,017,060 PCM bytes. The decoder staged PCM until the stream and checksums
passed. It rejected 442 malformed inputs and 418 mismatched output lengths
with the caller buffer unchanged, and decoded the original clips again
after the malformed cases. This exercised serial, standalone decoding.

A private prototype ran the packed reader through the actual Win64 bank
worker under Proton. Twelve built-in banks and the five shared undercarriage
clips published all 209 clips with byte-for-byte PCM matches. A paused first
decode kept the tractor and its donor bank Loading. Once ready, both used the
same PCM allocation. Simulated SDL drain, stall, and recovery exercised the
existing stock replacement gate.

The prototype preferred each existing WAV. Its packed reader ran only when
a built-in or shared WAV was missing. A corrupt sixth clip failed the bank
and released its five staged PCM allocations. Missing banks preserved stock
audio, and custom banks still required WAV files. This check exercised the
worker and readiness gate without game hooks or a live audio device.

On Linux, the production playback functions fed the SDL 3.4.22 dummy
backend. The WAV and packed tractor donor produced identical first-pump
stereo PCM (20,480 bytes). Replacement became ready after the queue drained.
Pausing the stream triggered stall fallback. The stream reopened after 180
retry ticks and replacement resumed after a fresh drain. Off kept stock
attenuation disabled. The test used no physical audio device or game hooks.

Keep WAV packaging until native Windows bank readiness and live stock
fallback are verified. The Windows check includes a first load with shared
undercarriage assets and a delayed worker start.

## Audio issue diagnostics

The startup log version comes from `mod.json`. The Win64 regression checks the actual DLL message.

Export diagnostics soon after an unexpected return to stock audio. By default
the exported `logs/dt_mod_loader.log` tail can include a `Replace readiness lost`
entry when a previously ready mirror becomes unavailable during Replace.
The main thread emits at most one entry every five seconds and 12 per plugin
session. Mute, a stopped engine at rest and leaving Replace do not trigger
an entry. The main thread matches machines before mirror slots can be reused,
then records only fixed labels and numeric aggregates. Expected spin-down
after successful ignition stays quiet once both RPM values have dropped
below the stock loop threshold. A failed crank, a loss above the threshold
or an SDL fault can still trigger an entry.

- `gate` identifies the observed condition. `no-manager` and `no-lock` mean the
  stock voice snapshot was unavailable. `low-gain` means the game supplied
  negligible exterior stereo gain. `mixer-inactive`, `silent-pcm`, `sdl-not-ready`
  and `mirror-inactive` distinguish mixer, all-zero mixed PCM16, output stream
  and individual voice gates.
- `prior_ready` and `ready` count voices eligible for stock attenuation before
  and after the main-thread update. `lost_coasting` counts continuing mirrors
  that lost readiness while winding down at 50 RPM or more.
  `lost_low_gain` counts previously ready machines rejected by the exterior
  gain check. These observations can also occur during normal spin-down or
  camera movement. Only a recording or live check can establish what was heard.

For periodic snapshots, close the game, set `diagnostics_logging = 1` in `<settings_dir>/settings.engine_sounds.toml`, then restart and reproduce the issue. This is off by default. It adds at most one `Audio health:` line every five seconds, capped at 60 lines per plugin session, including:

- Stock mode (`0` = Off/API only, `1` = Blend, `2` = Replace), user/runtime mute flags, whether the stock voice snapshot and mutex read succeeded.
- Aggregate stock/matched/eligible/running/spinning/cab voice counts and the number of invalid numeric signals. `starter_max_milli = 1000` means a starter target was `1.0`. `rpm_max`, `rpm_target_max` and `idle_max` report the peak smoothed RPM, RPM target and idle reference across matched voices. Each peak can come from a different vehicle.
- Mirror/mixed/ready counts, unique bank loading/loaded/failed counts, and replacement output open/drain/push/queue/audible/peak_pcm state, most recent failure stage, and window-minimized flag (`win_min`). `ready` counts voices eligible for stock attenuation, not merely loaded WAV banks. A muted frame reports `snapshot = 0` because no new stock voice read occurred.

These snapshots contain numeric aggregates only, with no player names, paths, or machine pointer identifiers. Set `diagnostics_logging = 0` and restart to disable periodic snapshots. The publisher and native regression suite share the same readiness function. Unavailable banks, missing or culled mirrors, unavailable output, mute, shutdown and stale publication preserve stock audio.

### Replacement returning to stock after startup

The [December 12 report](https://github.com/RaresKeY/dirt-town-mods/issues/3)
on build `27314317` described stock idle after an audible replacement start.
A Staging 3 Dozer run on `27397682` reproduced the readiness loss at 732 RPM
with a draining SDL stream. Earlier versions interpreted the starter target
as a persistent running flag, so releasing the starter triggered the stop sound
and the mirror faded out.

The stock bridge now reads the starter target, raw RPM target, smoothed RPM
and idle reference under the game audio mutex. Across all seven profiles the
starter clears on ignition, and stock engine loops fade in above 60% of the
vehicle's idle reference. The bridge keeps the mirror active during cranking
or while the target exceeds that threshold. Using the target allows a real
shutdown to start the stop tail even while smoothed RPM remains high. Smoothed
RPM still drives the sound and preserves the existing low-speed coast-down.
The public engine service keeps its explicit `running_hint` behavior.

On Public `27366926` the Dozer retained one mixed and ready voice after the
starter disengaged, at 796 RPM, under throttle at 1130 RPM and back at idle
at 801 RPM. After dismount the mixer went inactive at 92 RPM and the engine
returned to rest. A native regression verifies that this low-speed shutdown
restores stock audio quietly, while failed cranking at the same speed still
produces a diagnostic.

The Win64 builder uses `-O2` and disables automatic loop unrolling.
If the DLL reaches 256 KiB, the builder links again with inlining disabled
only for the two string formatting helpers `cstr_append` and `append_u32`.
This avoids duplicated diagnostic code while keeping the mixer optimized.
Only a DLL strictly below the limit replaces the output. Compiler and linker
failures stop the build immediately.
