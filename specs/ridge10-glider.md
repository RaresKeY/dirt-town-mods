# RIDGE 10 Hang Glider Mod (`ridge10-glider`)

Committed specification for the standalone non-vehicle player hang glider plugin in `mods/ridge10-glider/`.

## Scope & Architecture

- **Non-vehicle ability**: Standalone native plugin (`ridge10_glider.dll`, `priority: 32`, `abi_version: 1`) with zero dependency on `vehicle-framework`. No shop entry, trailer dispatch, or `F`-to-enter seat flow.
- **Supported builds**: Steam App `5275590`, Build `27184849` (primary) and Build `27140130` (backwards-compatible dual-build RVA table verified via `scripts/verify_plugin_offsets.py`).
- **Coexistence**: Every hook (`update_camera`, `scene_post`, `imgui_render`, `avatar_pose_prep`, `avatar_draw_prep`, `avatar_tool_draw_prep`, `avatar_world_step`, `walker_step`, `avatar_jolt_active`, `sdl_poll_event`) is a pass-through when stowed. Queries live Jolt `BodyInterface::IsActive` (`jolt_get_body_interface(physics) + 0xF8`) + `Walker::step` heartbeats so glider deploy never fires while seated in stock vehicles, `vehicle-framework` vehicles, or `qh400-helicopter`.
- **Stock Fixed-Tick Lockstep & Live Engine Interpolation**: All deploy/stow transitions, terrain/water/obstacle probing, flight physics stepping (`snapshot_prev()` + `step(..., fixed_dt)`), and seated avatar movement (`avatar_seat_sync` + `anim_timer += fixed_dt`) run strictly inside `hook_avatar_world_step` (`World::step` at exact `*g_fixed_dt = 1/60 s`). `hook_avatar_pose_prep` returns tick-`T` pose so Dirt Town's native `World::interpolate_for_render` SLERP/LERPs the pilot cleanly at `*g_render_interp_alpha` (`0x1B596A0` / `0x1AE1680`), while `hook_update_camera` and `hook_scene_post` evaluate pure read-only `eval_render_pose(engine_alpha)` (`mat3_slerp` + `lerp_vec3d` + stock `d2 > 9.0` snap guard) for wing, harness, motion vectors, and lag-free chase/FP camera — keeping pilot-to-harness drift `< 0.02 mm` at arbitrary frame rates.

## Control-Scheme-Independent Input

- Reads Dirt Town's resolved per-player `WalkerInput` (`0x68` bytes at `world + off_world_inputs + slot * 0x68`):
  - `+0x5C` / `+0x60`: world-XZ movement vector (projected onto camera forward/right to recover `pitch_axis` and `roll_axis` across Keyboard, Gamepad, Dual-Stick, and custom rebinds).
  - `+0x64` / `+0x65`: sprint / dev-run (VG speed trim).
  - `+0x66`: `player.jump` rising edge (deploys mid-air when airborne on foot above `min_deploy_agl_m` after takeoff grace; stows mid-flight after deploy grace).
- Camera toggle uses `C` or Gamepad Right-Stick click; Chase & 1st-Person mouse/stick look follows Dirt Town's canonical `DtCamera` convention (`+yaw` RIGHT, `+pitch` UP, `-yrel` UP with `invert=false`).

## Flight Physics & Soaring HUD (`src/r10_flight.h`, `src/r10_hud.h`)

- 10.1 m span / 17.7 m² Dacron sail / 105 kg all-up mass flex-wing polar (~12:1 best glide at ~12.2 m/s, ~24 m/s pulled-in dive, coordinated bank-to-turn yaw up to ±52° bank, soft self-recovering stall onset).
- Terrain slope ridge lift (3-point terrain elevation normal vs ambient valley breeze), ground-effect cushion below 6.5 m AGL, deterministic sunlit thermals, smooth flare landing transferring bounded run-out velocity back to on-foot `Walker`, water splashdown into swimming, and active Jolt raycast forward obstacle protection (`forward_hit_dist_m <= 1.65 m` triggers glancing scrape / hard-impact stow on the `1.5 m` inner probe while keeping the `3.5 m` outer proximity probe clear for ridge soaring).
- Exports live soaring telemetry (`last_ridge_lift_mps`, `last_thermal_lift_mps`, `speed_tuck_active`, `glide_ratio`, `wind_speed_mps`, `wind_dir_deg`) plus pure-math `r10::compute_vario_signal()` for variometer audio/display. Paper HUD renders `RIDGE` / `THERMAL` / `VG TUCK` badges, `HDG`, `L/D` or `CLIMB` readout, ambient wind octant/speed, and airborne `draw_glider_deploy_prompt()`.

## Prone Posing & Hand-on-Control-Bar IK (`src/r10_pose.h`)

- Uses Dirt Town's native `PoseSeatedAvatar` path with symmetric clip `"Ride_Stand"`, laying the pilot prone inside the live swinging `PART_HARNESS` pendulum pivoted at `SOCKET_Hang_Point (0, -0.320, -0.100)`.
- Locks both hands onto RIDGE 10's curved rubber control bar grips (`(±0.395, -1.695, -0.941)`, radius `0.029 m`) via `DtIkTarget` direct bar-wrist mode (`+0x31 = 1`), finger curl (`+0x61 = 1`), and cylindrical finger wrap (`+0x63 = 1`), with outward elbow poles and foot tuck IK inside the harness boot.
- Hides the pilot head in 1st-person mode via Dirt Town's native 1st-person head-hide flag while keeping arms and hands on the bar visible.

## Rendering & Audio (`src/r10_render.h`, `src/r10_glider.hlsl`, `src/r10_audio.h`)

- Self-contained `assets/ridge10_glider.qh4m` (QH4M v3): 64,262-triangle LOD0 mesh split into `PART_WING_FRAME`, swinging `PART_HARNESS`, and `PART_GROUND_SHADOW`, plus 7 embedded RGB PNG PBR textures (1024² wing basecolor/normal/ORM, 512² tiling nylon & brushed aluminum normal/ORM) decoded off-thread via freestanding `src/r10_png.h` and uploaded with GPU mipmaps.
- Dual-MRT HDR + `normal_depth` + reversed-Z depth rendering on `scene_post_site` with backlit Dacron sail translucency, dynamic aero wingtip flex/sail billow, and `dt.temporal_mv` 32-byte rigid motion-vector replay for DLSS/FSR.
- 5 clean-room 48 kHz mono PCM16 WAVs mixed to stereo via SDL3 AudioStream, synced to Dirt Town's master volume, pause, and window minimize, plus **MOD SETTINGS → RIDGE 10 GLIDER** (`settings.ridge10_glider.toml`).
