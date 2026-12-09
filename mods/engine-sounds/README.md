# Dirt Town Engine Sounds Mod (`engine-sounds`)

Clean-room 48 kHz polyphonic engine & drivetrain audio synthesizer for Dirt Town (Steam builds `27184849` & `27140130`).

## Features
- **12 Built-In Clean-Room 48 kHz Engine Banks (204 original PCM16 WAVs)**:
  - `utv_turbo_i3` (Sport UTV 900cc Turbo I3 CVT — Buggy / Maverick X3)
  - `utv_vtwin` (Utility UTV 1000cc V-Twin CVT)
  - `hauler_diesel` (Articulated Hauler I6 Turbo Diesel, 4-speed powershift)
  - `dozer_diesel` (Tracked Dozer I6 Diesel, hydrostatic load-sense governor +500 RPM)
  - `excavator_diesel` (Hydraulic Excavator I6 Diesel, governor +420 RPM)
  - `medium_loader` (Wheel Loader I6 Turbo Diesel, 4-speed powershift)
  - `truck_v8` (Dirt Town Truck Cross-Plane V8, 3-speed)
  - `bandvagn_v6` (Bandvagn Utility Spark V6, 3-speed)
  - `dirtbike_2t` (Dirtbike 2-Stroke Single, 5-speed)
  - `snowmobile_2t` (Snowmobile 2-Stroke Twin CVT)
  - `dirtbike_450_4t` (Motocross 450cc 4-Stroke Single Thumper, 5-speed, 2.0k–11.2k RPM)
  - `dozer_liebherr_v8` (Heavy Hydrostatic V8 Turbo Crawler Dozer, chugging 800 RPM idle, steady 1340–1560 RPM governor + breathy 540–1340 Hz turbo whistle/wind-up)
- **24-Voice Polyphonic Mixer** with closest-12 distance priority, single-stage inverse-square rolloff, cab/exterior crossfade, turbo spool/BOV, CVT/gear whine, gravel scrub, flooded-engine shutoff, O(1) NaN-safe DSP math, calibrated stock-matched loudness synced live to **Settings → Sound → Volume** (plus automatic pause/menu/minimize/stock-mute silencing), and soft limiting (zero heap allocation in the mix path).
- **Inter-Mod Service ABI (`dt.engine_sounds` v1)** via `DtHostApi::register_service`, enabling `vehicle-framework` and custom vehicle mods to bind voices or register custom WAV banks.
- **Stock Vehicle Modes** (`Custom Only` / `Blend` / `Replace Stock`) hooked inside `AudioManager::MixBlock` under stock mutex with smooth stereo fade preservation and stable `Machine*` mirror keying, toggled live in **MOD SETTINGS** and persisted cleanly to `<settings_dir>/settings.engine_sounds.toml` (never modifies vanilla save files).
