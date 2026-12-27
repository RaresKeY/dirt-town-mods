# STRATA TX240 Tracked Rock Trencher Mod (`tx240-trencher`)

The standalone **STRATA TX240 Tracked Rock Trencher** pack and Vehicle
Framework manifests declare Dirt Town Steam App `5275590` builds
`27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849`, and `27140130`.
The pack registers through the shared vehicle service (`allow_unknown_build: true`,
`requires_versions: {"vehicle-framework": "0.2.0"}`) and carries zero hardcoded game
offsets, so it loads whenever a compatible Vehicle Framework initializes for the
installed build. Use the matching Vehicle Framework for terrain queries on your installed build.

## Architecture & Packaging

- **Mod ID / Plugin:** `tx240-trencher` -> freestanding Win64 DLL `tx240_trencher.dll` (`priority: 23`, imports `kernel32.dll` only, exports `dt_mod_init` only).
- **Dependencies:** `requires: ["vehicle-framework"]`, `requires_versions: {"vehicle-framework": "0.2.0"}`, `allow_unknown_build: true`, `recommended: []` (engine synthesis runs natively inside `vehicle-framework`).
- **Blueprint Registration:** `vehicle-framework` builds `dt_trencher_tx240` inside `vf_trencher.h` (`init_tx240_trencher_blueprint`) and gates it (`valid = 0`) until `tx240_trencher.dll` calls `dt.vehicle_framework::register_vehicle_pack("dt_trencher_tx240", mod_dir)`. `load_pack_audio_toml` reads `assets/audio/tx240_audio.toml` via Win32 `CreateFileW` so pack registration during host bootstrap never invokes SDL before `dirttown.exe` initializes.

## 47-Part Rig, Kinematics & Generalized Framework Extensions

- **47-part canonical DAG (`+X` left, `+Y` up, `+Z` forward, `p0..p46`):**
  - Core chassis (`0..2`): `chassis`, `cooling_fan`, `exhaust_flap`
  - Crawler undercarriage (`3..22`): left/right drive sprockets, front idlers, 10 lower road rollers (`r = 0.155 m`), 4 carrier return rollers (`r = 0.115 m`), and spline-loop template track shoes (`p21`, `p22`)
  - Elevated trailing rock-cutter boom & twin lift hydraulics (`23..28`, `44..46`): `boom_assembly` (`{0.000, 1.920, -2.380}`, `0°` horizontal baked rest, `+16°..-62°` pitch, `+4°` default transport), `boom_head_sprocket`, `boom_tip_idler` (`{0.000, 0.000, -4.150}`, `4.150 m` length), `chain_flight_tpl` (`p26`), symmetric twin coaxial lift cylinders (`p27` `lift_cyl_barrel_l` `{+0.560, 2.720, -2.180}` / `p28` `lift_cyl_rod_l` `{+0.560, +0.260, -1.620}` and `p44` `lift_cyl_barrel_r` `{-0.560, 2.720, -2.180}` / `p45` `lift_cyl_rod_r` `{-0.560, +0.260, -1.620}`; barrel `1.440 m`, rod `1.380 m`, zero pull-out with `+399 mm` min overlap at `-62°`), and articulated `crumber_arm` (`p46`, parent `23`, `{0.000, +0.520, -2.150}`, auto-deploying `0° -> -42°` below `-18°` boom pitch with `B` manual fold toggle)
  - Elevated extended reversible cross-conveyor (`29..32`): `conveyor_frame` (`{0.000, 1.620, -1.600}`, `±0.55 m` lateral shift), `conveyor_drum_l` (`{+2.050, +0.340, 0.000}`), `conveyor_drum_r` (`{-2.050, +0.340, 0.000}`), and 10-point raised S-curve cleat belt template (`p32`, `34` cleats)
  - Hydraulically elevating port-side ROPS cab & controls (`33..43`): `rops_cab` (`{+0.550, 1.766, -0.490}`, telescoping `+0.720 m` lift at `0.45 m/s` on `T` toggle, carrying all cab children, live SDF displays, seated `Walker` avatar, and 1st-person cab camera together with fixed-step interpolation), `cab_door`, `wiper_front`, air-ride `cab_seat`, dual ISO joysticks (`joystick_l`, `joystick_r`), `safety_lock_bar`, `pedal_l`, `pedal_r`, `warning_beacon`, and `ground_shadow`.
- **Generalized `SplineLoopDef` (`vf_animation.h` + `vf_render.h`):** Up to 4 closed stadium/S-curve loops per blueprint (`YZ_PitchX` and `XY_RollZ`) rendered as repeated rigid draws in the opaque pass with high-Hz fixed-step `lerp_wrap` phase interpolation, zero near/mid-range shoe thinning (far-LOD `step = 2` only beyond `95 m`), and per-instance `dt.temporal_mv` submission (`part_id = 0x3000 + li*128 + k`). Drives `54×2` track shoes, `72` rock-chain flights, and `34` conveyor cleats.
- **Actuator expansion (`kMaxActuators = 6`), `VFSV` v3 Persistence & Protocol v4 MP Replication:** Expands internal framework actuators (`boom_pitch` at `0.56 rad/s`, `chain_drive`, `cab_door`, `conveyor_drive`, `conveyor_shift`, `safety_lock`) with a `0.13 s` hydraulic spool-valve command ramp on boom and conveyor shift. `VFSV` v3 (`232 B` record, backwards-compatible with v2) persists all 6 actuators plus `tx_cab_elev_m`, `tx_flags` (`cab_elev_target`/`crumber_stowed`/`depth_hold_enabled`), `tx_depth_hold_target_m`, `tx_chain_mode`, and `tx_conveyor_dir`; Protocol v4 `0xF4`/`0xF7` (`128 B`, `aux.tx240`) replicates `conveyor_shift`, `cab_elev_m`, TX240 flags, `cut_load_norm`, and `live_trench_depth_m` so remote proxies match visual pose and trigger remote `chain_dig_earth` SFX.
- **Head-only 1st-person cab hide & 16p crew posing (`SeatDef::hide_head_only_in_cab`):** Sets Dirt Town's `off_world_fp_machine` (`0x15300` on `27184849`, `0x15080` on `27140130`) inside `hook_avatar_pose_prep` so the local operator's head hides cleanly while dynamic shoulder-to-grip `Drive_Dozer` arms/hands on moving joysticks remain visible across both lowered and `+0.72 m` elevated cab heights, and remote 16-player operators render posed in their cabs.

## Tracked Physics, Trenching Excavation, Tree Felling & Spoil Windrows

- **24-tonne Jolt Dynamic hydrostatic crawler (`DT_VF_LOCO_TRACKED`):** Runs as a true Jolt Physics Dynamic rigid body (Layer `1`, `OffsetCenterOfMassShape`, `24,000 kg`, `com_local = {0.0, 0.80, +0.20}`), `380 kN` hydrostatic drive force (`225 kW`, `0.65 m/s` tracked power-curve floor), `280 kN` brake (`0.11 s` rise), `0.68 rad/s` heavy crawler pivot turn rate, tempered `0.36 / 0.38` drive/brake servo inertia (`drive_servo_gain = 0.36`, `brake_servo_gain = 0.38`), `0.22` yaw assist (`inv_ng`-normalized multi-station traction), `2.4 / 0.45` grounded/airborne rate-based angular damping, `0.26 m` lateral track pad feelers (`track_pad_half_width_m = 0.26 m`), 10-station (`5×2` CoG-balanced lower road-roller) Jolt surface-probed suspension (`probe_y = 0.628 m`, `rest_len = 0.160 m`, `r = 0.528 m`), `0.14 m` hull underbody clearance (`min_hull_bottom_y = 0.14 m`), 8 solid Jolt shapes (including `conveyor_carriage` as a non-tool `kGrainToolObbBody` collider and guarded `jolt_boom_cutting_mode` that excludes the boom OBB via in-place `SetShape` only in forward `Cut` mode below `-0.18 rad` and holds exclusion until the boom clears ground `<= 0.02 m` or rises above `-0.10 rad`) + 7 walkable boarding/service decks + boarding trigger, engine flood box (`Y ~ 2.25 m`), 4 recovery hooks (`240 kN` front / `180 kN` rear), and 3 speed ranges (`0.90 / 1.75 / 2.85 m/s` -> `3.2 / 6.3 / 10.3 km/h`; default Range 2 Work, reverse `2.45 m/s`) with tighter SmartTEC auto-creep (`1.0 -> 0.32×`, load start `0.25`).
- **Real tactile 7-sample rock-chain excavation (`step_tx240_trenching`):**
  - Samples 7 points (`t ∈ [0.15, 1.00]`, `kTrenchWidthM = 0.64 m`, `kCutSampleRad = 0.30 m` -> bold 3-cell flat-bottomed trench) along the submerged boom underside at 60 Hz inside `GrainSystem::setTools` (with offline fallback when `GrainSystem` is inactive), using a hardness-scaled `36 mm/tick` base plunge cut rate (`kBasePlungeCutM = 0.036 m`, `0.35–1.18×` across sand/topsoil/clay/gravel/rock) and strictly monotonic hardness-vs-load `cut_load_norm` (`tx240_material_hardness` `[0.28..0.95]`, `0.84..0.96` on rock) that drives `chain_bog_factor` (`1.0 -> 0.56×`).
  - Reads the active terrain material's cutting resistance and canonical name. The chain cuts loose soil at `0.80–1.35×` and saws hard materials such as ice, rock and quartz at `0.35×`. Asphalt, concrete and slabs rated at `8 MPa` or higher trigger refusal with zero plunge and a `42 kN` upward reaction. Terrain locks, protected chunks and the hydraulic interlock prevent edits. Contacting ground with a stopped chain sets `boom_ground_blocked` and applies up to `32 kN` upward.
  - Feeds `1.20×` swelled spoil through a `0.18 s` conveyor transit buffer into reversible Left (`+X`) or Right (`-X`) upward-outward ballistic rooster-tail 3D physical `GrainSystem` arcs (`{±1.0, +0.24, 0}` at `3.10 m/s` from `Y ≈ 2.05 m, X ≈ ±2.15 m`, up to `96` grains/tick). Transit, grain output and the heightfield fallback preserve each material ID across cuts. `ExcavationLoadFeedback` applies up to `0.32×` machine weight as longitudinal drag at the buried teeth, `12–42 kN/(m/s)` lateral resistance, `45–160 kN·m/(rad/s)` yaw damping, and rock or refusal vertical reaction.
- **Blueprint / Laser Grade-Grid Depth Follow (`vf_grade_grid.h`):** When `N` (`Depth Hold`) is active over a placed Dirt Town blueprint/grade-grid surface, automatically tracks target grade cut depth (`compute_tx240_grade_follow_target_depth`) with live `ON GRADE` / `CUT` / `FILL` HUD feedback. Manual boom input above 12% in either direction cancels Depth Hold from the first tick the lap bar permits motion.
- **Dual-channel tree felling & log bucking (`TreeInteractionSpec`):** Supports both **Channel 1** (`can_push_trees = true`, `min_push_mass_kg = 4000 kg`, `0.55 m` wake margin, `28 kN` push assist, `0.38/s` root-tear, `0.16×` weight drag) for 24t crawler ramming/felling and **Channel 2** (powered `boom_assembly` rock-chain cutter segment `{0, -0.35, -0.55}`..`{0, -0.35, -4.15}`, `0.45 m` radius, `0.09 m²/s` cut power, `0.14×` weight drag) for standing trunk sawing and felled-log bucking / short-stub removal.

## Lighting, Audio, Cameras, Live Cab Instrumentation & HUD

- **Declarative 15-Emitter Lighting Bank (`VehicleLightBankDef`):** Anchors 15 emitters into `vehicle-framework`'s clustered Forward+ `Lights_0` & additive `pipe_light_fx` pipeline: 2 nose headlights, 2 rear gantry boom/trench floods, 2 elevating `rops_cab` front brow floods, 2 elevating `rops_cab` rear brow floods, 1× rotating sweeping amber beacon on `rops_cab` (`1×` synchronized sweep with `18°` downward ground-splash tilt & directional `pow(dot, 6)` eye-flash flare), 2 rear tail lamps, 2 rear brake lamps, 1 reverse flood, and 1 cab dome light.
- **Engine Bank (`tx240_diesel_i6`, 17 WAVs):** 6.8L turbo-diesel I6 (`820..2200 RPM`, `mid_anchor = 1420`, `high_anchor = 2050`, `1520 RPM` working governor engage, `580 RPM` load surge, `24 psi` max boost, `turbo_spool = 3.4` / `spool_up = 3.6` / `engine_brake = 2.8`, `num_gears = 2` hydrostatic governor bark, `0.55` steer / `0.65` hyd / `0.90` tool throttle load weights, `top_speed_mps = 2.85`, binary steel-track contact audio `DT_ENG_CONTACT_STEEL_TRACKS`) registered lazily into `vehicle-framework`'s embedded 48 kHz engine synthesizer (zero dependency on `engine-sounds`).
- **Spatial SFX (`assets/audio/sfx/tx240/`, 14 WAVs):** Driven at 48 kHz stereo by `VehicleSfxMixer` with 7 continuous loop channels (`chain_spin_idle`, `chain_dig_earth`, `conveyor_belt`, `hyd_boom_raise`, `hyd_boom_lower`, `hyd_relief_stall`, `backup_alarm_beep`) using smooth `0.14 s` attack / `0.50 s` release exponential envelopes (including smooth hydraulic audio during `+0.72 m` cab lift and crumber swing) and 7 spatial one-shots (`chain_clutch_engage`, `boom_ground_thud`, `cab_door_open/close`, `safety_lock_latch`, `wiper_sweep`, `tx240_horn`), tuned via `assets/audio/tx240_audio.toml` (including runtime TOML emitter/offset overrides).
- **Cameras, Controls, Cab Instrumentation & HUD:** Vanilla-matched Chase (`11.4 m / 4.6 m / 68°`), elevating 1st-person Cab (`80°` FOV, `±145°` look, declarative `Drive_Dozer` `SeatIkDef` with dynamic forearms on joysticks & pedals), and Rear-Left Trench Work cameras; full native **Settings → Controls → EDIT** rebinding via `"dt.controls_ui"` v1 + one-handed KB+M controls (`R`/`E` boom alongside `Up`/`Down`/`KP8`/`KP2`, `T` cab lift, `B` crumber fold, `Q`/`Shift+Q` chain, `G` conveyor dir, `L` lights/beacon, `1`/`2`/`3` ranges) and complete Gamepad parity (`Y` Enter/Exit, `RB` chain, `X` lights, `B` depth hold, `LB+D-Up/Dn/L/R` cab lift/crumber/layout/horn, `LB+X/Y/RB` door/lock/wiper, `Back` HUD); streamlined 6-row cream-paper status card (`RANGE`, `DEPTH`, `CHAIN`, `CONV`, `LOAD`, `LIGHTS` + `CAB UP`/`LOCKED`/`GRADE` badges and pad-reactive `[LB+Y]` lock banner) and layout-reactive 10-row `[H]` controls card in `vf_hud.h`; dedicated TX240 `CabDisplayPS` `panel_mode` `2`/`3` inside `rops_cab` (`2200 RPM` redline, `1.5000`/`1.3704` aspect, worklight bit 4, numeric trench depth, side-profile trench/boom/crumber schematic, rock-saw load bar, conveyor dir/shift rail, and `+0.72 m` cab elevation bar) plus 3-cascade CSM shadow casting & receiving via `vehicle-framework`.

## Forward Station crash on build 27290801

On December 11, 2026, a player reported that the TX240 card appeared on the
Forward Station trailer board, clicking it crashed the game, and it was
absent from F10. The download history supplied with the report shows TX240
`0.1.0-0.6.4` (Public-Staging). The tagged `v0.6.4` TX240 and Vehicle
Framework manifests both list `27290801`. The installed runtime and Vehicle
Framework revisions are unknown. The indexed Nexus description lists only
the two older builds. [TX240 listing and requirements](https://www.nexusmods.com/dirttown/mods/156)
· [Nexus discussion](https://www.nexusmods.com/dirttown/mods/156?tab=posts)
· [v0.6.4 source](https://github.com/RaresKeY/dirt-town-mods/tree/v0.6.4)

The retained v0.6.4 packaging run on `27290801` completed host bootstrap
and registered `dt_trencher_tx240` with Vehicle Framework. The TX240 and
Vehicle Framework DLLs on that copied installation match the checksummed
v0.6.4 archives. The card uses Vehicle Framework's safe spawn pad search.
Disassembly of the v0.6.4 Framework DLL confirms that its Staging terrain
call passes four arguments. The Framework DLL in v0.6.6 and v0.6.9 supplies
the writable terrain normal buffer as the fifth argument. The player's
loaded DLL hashes and crash stack remain unknown.

The Vehicle Framework host regression test selects the unlocked TX240,
rejects a flooded pad, deploys on dry ground, blocks recall and stow while
occupied, then checks relocation, serialized save reload and stow. It passes
under ASan and UBSan with both the four-argument terrain callback for `27184849` and
the five-argument callback for newer builds writing an aligned normal on every probe.
The test uses simulated terrain and does not exercise the live UI or Jolt.

- [ ] **Reproduce the card click and verify the later Staging fixes.** On a
  copied `27290801` profile, compare the reported TX240 revision with a matched
  `0.6.4` runtime and Vehicle Framework set, then with a matched newer set.
  Confirm the loaded build, DLL hashes, and crash stack, then compare the
  fault with the spawn pad terrain call. Verify spawn, recall, and stow with
  TX240 and Vehicle Framework alone,
  then add Asset and TOML Overlay, Core Optimizations, and Temporal FSR one
  at a time. Repeat the card path on Public `27184849`.
  [Vehicle Framework](https://www.nexusmods.com/dirttown/mods/128)
  · [Asset and TOML Overlay](https://www.nexusmods.com/dirttown/mods/132)
  · [Core Optimizations](https://www.nexusmods.com/dirttown/mods/96)
  · [Temporal FSR](https://www.nexusmods.com/dirttown/mods/84)
- [ ] **Reconcile the Nexus file labels and requirements.** Check the
  distributed TX240, runtime, and Vehicle Framework files against the
  manifests and verified spawn results. Align the advertised build IDs
  and required package revisions with the usable combinations.
  [Small Loop Works runtime and desktop loader](https://www.nexusmods.com/dirttown/mods/77)
- [ ] **Check TX240 discovery in the F10 spawner.** Record which loader owns
  F10 in the reproduction. TX240 calls `register_vehicle_pack` through
  `dt.vehicle_framework`, which provides its Forward Station card. Verify whether the
  DTML spawner can see that registration and assess a catalog bridge if
  the two catalogs need to share entries.
  [DTML and community mod compatibility](mod-loader.md#dtml-and-community-mod-compatibility)

## Cab door and dismount verification

- [ ] **Verify the reported inward cab door swing is fixed.** The `cab_door`
  mesh extends rearward from its hinge (`-Z`). The `Actuator2` channel in
  `vf_trencher.h` now uses the exported rig's `-Y` axis and the
  `0°..72°` actuator range. With the cab lowered and raised, verify the free
  edge swings outward toward vehicle left (`+X`) when toggled from the seat or
  on foot and when opened by dismounting.
- [ ] **Verify exit after the reported launch.** The TX240 exit offset now
  targets ground outside the left track. Check that the operator lands there
  on foot with the cab lowered and raised. Use the
  [shared dismount playtest](vehicle-framework.md#vehicle-dismount-verification)
  for slopes, slow movement, and capsule clearance.

## Verification

- Host ASan+UBSan suites: `mods/tx240-trencher/tests/test_tx240_trencher.cpp` and `mods/vehicle-framework/tests/test_vehicle_framework.cpp`.
- Audits & hygiene: `dt-mod-tools audit-motion`, `dt-mod-tools audit-ui`, `tests/test_public_hygiene.py`.
- Freestanding Win64 DLL builds & PE checks: `mods/vehicle-framework/build.py`, `mods/tx240-trencher/build.py`, `tests/test_plugins_freestanding.py`, and `scripts/verify_plugin_offsets.py --self-test`.
