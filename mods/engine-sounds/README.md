# Dirt Town Engine Sounds Mod (`engine-sounds`)

Standalone `client_only` 48 kHz stereo 3D polyphonic stock-vehicle engine audio overhaul & clean-room WAV bank library for Dirt Town (Staging builds `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801` and `27267753`, Public `27535554`, `27366926` and `27184849`, and Legacy `27140130`). Safe to run alone in vanilla or modded multiplayer lobbies without installing `vehicle-framework`. *(Custom Vehicle Framework vehicles such as S70 Skid-Steer, Baja Buggy, and STRATA TX240 now run 48 kHz engine synthesis natively inside `vehicle-framework` with zero dependency on this mod.)*

**Direct Download (Latest Release ZIP):** <https://github.com/RaresKeY/dirt-town-mods/releases/latest>

## Modder Reuse & Format

- **Audio format:** 209 **48 kHz mono PCM16 WAVs** (`12` engine banks × `17` stems = `204` WAVs + `5` shared undercarriage loops in `assets/audio/undercarriage/`).
- **100% clean-room synthesized:** Every WAV in `assets/audio/` is procedurally synthesized from scratch (**no vanilla game audio**).
- **Usage:** Drop the raw WAVs directly from `assets/audio/` into your own mods, or reference built-in stock profiles through the `dt.engine_sounds` v1 plugin API (automatically used as an optional stock-bank fallback by `vehicle-framework` if a third-party vehicle pack borrows a built-in stock profile without bundling its own WAV bank).
- **Reuse terms:** **Free to reuse and redistribute in your mods with credit** (credit `Dirt Town Mods` / `RaresKeY`).

## Included Sound Banks (12 Engine Banks, 13 Profiles, 209 WAVs)

### UTVs (2 banks)
- `utv_turbo_i3` — Sport UTV 900cc Turbo I3 (CVT — Buggy / Maverick X3)
- `utv_vtwin` — Utility UTV 1000cc V-Twin (CVT)

### Heavy Diesel (5 banks, 6 profiles)
- `hauler_diesel` — Articulated Hauler / Hooklift I6 Turbo Diesel (4-speed powershift)
- `dozer_diesel` — Tracked Dozer / Feeder I6 Diesel (hydrostatic load-sense governor `+500 RPM`; also backs the `tractor_diesel` Wheeled Tractor / Tractor Terror 4-speed powershift `800–2300 RPM` profile)
- `dozer_liebherr_v8` — Heavy Hydrostatic V8 Turbo Crawler Dozer (chugging `800 RPM` idle, steady `1340–1560 RPM` governor + breathy `540–1340 Hz` turbo whistle/wind-up)
- `excavator_diesel` — Hydraulic Excavator / Wheeled Crusher / Screener I6 Diesel (governor `+420 RPM`)
- `medium_loader` — Wheel Loader / Large Loader / Compactor I6 Turbo Diesel (4-speed powershift)

### Vehicles & Small Engines (5 banks)
- `truck_v8` — Dirt Town Truck Cross-Plane V8 (3-speed)
- `bandvagn_v6` — Bandvagn Utility Spark V6 (3-speed)
- `dirtbike_2t` — Dirtbike 2-Stroke Single (6-speed matching `dirtbike.toml`)
- `dirtbike_450_4t` — Motocross 450cc 4-Stroke Single Thumper (5-speed, `2.0k–11.2k RPM`)
- `snowmobile_2t` — Snowmobile 2-Stroke Twin (CVT)

### Shared Undercarriage Loops (`assets/audio/undercarriage/`, 5 WAVs)
- `moto_tires.wav`, `offroad_tires.wav`, `heavy_tires.wav`, `rubber_tracks.wav`, `steel_tracks.wav`

### 17 Stems Included in Every Engine Bank (`assets/audio/<bank>/`)
- **Engine loops (cab + exterior):** `engine_idle_cab.wav`, `engine_idle_ext.wav`, `engine_mid_cab.wav`, `engine_mid_ext.wav`, `engine_high_cab.wav`, `engine_high_ext.wav`, `engine_overrun_cab.wav`, `engine_overrun_ext.wav`
- **Ignition & limiter one-shots:** `engine_start.wav`, `engine_stop.wav`, `rev_limiter_pop.wav`
- **Turbo & boost:** `turbo_whine_cab.wav`, `turbo_whine_ext.wav`, `turbo_bov.wav`
- **Drivetrain & rolling fallback:** `cvt_belt_cab.wav`, `cvt_belt_ext.wav`, `tire_gravel.wav`

## Runtime Features

- **40-Voice Stereo 3D Polyphonic Mixer** with closest-12 distance priority, equal-power stereo panning from `DtCamera::yaw` (centered in cab), smooth bounded Doppler (`+/- 12%`), decoupled wheeled/tracked undercarriage contact loops (`moto_tires`, `offroad_tires`, `heavy_tires`, `rubber_tracks`, `steel_tracks`), stationary hydrostatic pump whine pitch tracking, single-stage inverse-square rolloff, cab/exterior crossfade, turbo spool/BOV, flooded-engine shutoff, O(1) NaN-safe DSP math, calibrated stock-matched loudness synced live to **Settings → Sound → Volume** (plus immediate `SDL_ClearAudioStream` flush on pause/menu/minimize/mute), and soft limiting (zero heap allocation in the mix path).
- **Inter-Mod Stock-Bank Service ABI (`dt.engine_sounds` v1)** via `DtHostApi::register_service`, letting third-party vehicle mods borrow any of the 12 built-in stock WAV banks or tune global `DtEngineLayerMix` trims.
- **Stock Vehicle Modes** (`Replace Stock` default / `Blend` / `Off (API Only)`) hooked across `AudioManager::MixBlock` and all 3 `SampleEngine` call sites on all supported builds with zero reflection/reverb bleed, 32-voice mirror parity, true cab detection, on-demand background WAV loading (zero startup disk I/O), and start/stop edge detection — toggled live in **MOD SETTINGS** and persisted cleanly to `<settings_dir>/settings.engine_sounds.toml` (never modifies vanilla save files).
