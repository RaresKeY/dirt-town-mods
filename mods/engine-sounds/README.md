# Dirt Town Engine Sounds Mod (`engine-sounds`)

Clean-room 48 kHz stereo 3D polyphonic engine & drivetrain audio synthesizer for Dirt Town (Steam builds `27184849` & `27140130`).

## Features
- **13 Calibrated Built-In Profiles Backed by 12 Clean-Room 48 kHz Engine Banks (204 original PCM16 WAVs) + 5 Shared Wheeled/Tracked Undercarriage WAVs (209 WAVs total)**:
  - `utv_turbo_i3` (Sport UTV 900cc Turbo I3 CVT — Buggy / Maverick X3)
  - `utv_vtwin` (Utility UTV 1000cc V-Twin CVT)
  - `hauler_diesel` (Articulated Hauler / Hooklift I6 Turbo Diesel, powershift)
  - `dozer_diesel` (Tracked Dozer / Feeder I6 Diesel, hydrostatic load-sense governor +500 RPM)
  - `excavator_diesel` (Hydraulic Excavator / Wheeled Crusher / Screener I6 Diesel, governor +420 RPM)
  - `medium_loader` (Wheel Loader / Large Loader / Compactor I6 Turbo Diesel, 4-speed powershift)
  - `tractor_diesel` (Wheeled Tractor / Tractor Terror I4/I6 Diesel, 4-speed powershift 800–2300 RPM)
  - `truck_v8` (Dirt Town Truck Cross-Plane V8, 3-speed)
  - `bandvagn_v6` (Bandvagn Utility Spark V6, 3-speed)
  - `dirtbike_2t` (Dirtbike 2-Stroke Single, 6-speed matching `dirtbike.toml`)
  - `snowmobile_2t` (Snowmobile 2-Stroke Twin CVT)
  - `dirtbike_450_4t` (Motocross 450cc 4-Stroke Single Thumper, 5-speed, 2.0k–11.2k RPM)
  - `dozer_liebherr_v8` (Heavy Hydrostatic V8 Turbo Crawler Dozer, chugging 800 RPM idle, steady 1340–1560 RPM governor + breathy 540–1340 Hz turbo whistle/wind-up)
- **40-Voice Stereo 3D Polyphonic Mixer** with closest-12 distance priority, equal-power stereo panning from `DtCamera::yaw` (centered in cab), smooth bounded Doppler (`+/- 12%`), decoupled wheeled/tracked undercarriage contact loops (`moto_tires`, `offroad_tires`, `heavy_tires`, `rubber_tracks`, `steel_tracks`), stationary hydrostatic pump whine pitch tracking, single-stage inverse-square rolloff, cab/exterior crossfade, turbo spool/BOV, flooded-engine shutoff, O(1) NaN-safe DSP math, calibrated stock-matched loudness synced live to **Settings → Sound → Volume** (plus immediate `SDL_ClearAudioStream` flush on pause/menu/minimize/mute), and soft limiting (zero heap allocation in the mix path).
- **Inter-Mod Service ABI (`dt.engine_sounds` v1)** via `DtHostApi::register_service`, enabling `vehicle-framework` and custom vehicle mods to bind voices, tune global `DtEngineLayerMix` trims, or register custom WAV banks (with atomic failure rollback and placeholder upgrade).
- **Dual-Build Stock Vehicle Modes** (`Custom Only` / `Blend` / `Replace Stock`) hooked across `AudioManager::MixBlock` and all 3 `SampleEngine` call sites on BOTH Steam builds (`27184849` & `27140130`) with zero reflection/reverb bleed, 32-voice mirror parity, true cab detection, and start/stop edge detection — toggled live in **MOD SETTINGS** and persisted cleanly to `<settings_dir>/settings.engine_sounds.toml` (never modifies vanilla save files).
