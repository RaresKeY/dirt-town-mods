# RIDGE 10 Hang Glider Mod (`ridge10-glider`)

Committed specification for the standalone 16-player co-op non-vehicle player hang glider plugin in `mods/ridge10-glider/`.

## Scope & Architecture

- **Non-vehicle ability**: Standalone native plugin (`ridge10_glider.dll`, `priority: 32`, `abi_version: 1`, `version: 0.2.10`) with zero dependency on `vehicle-framework`. No shop entry, trailer dispatch, or `F`-to-enter seat flow.
- **Supported builds**: Steam App `5275590`, Staging builds `27700264`, `27634278`, `27601761`, `27489676`, `27427751`, `27397682`, `27314317`, `27290801` and `27267753`, Public and Staging 3 `27535554`, Public builds `27366926` and `27184849`, and Legacy build `27140130`. The glider selects a profile by executable hash (unknown builds stay disabled). Public `27535554` uses `vec_size_abi = true`, `walker_stride = 0x7260`, `walker_input_stride = 0xE4`, `off_avatar_jolt_body = 0x1048`, `off_avatar_climb_state = 0x18C4`, `off_vtable_get_seat_pose = 0x158`, and `off_vtable_get_seat_count = 0x180`. Public `27366926`, Staging 3 `27489676`/`27427751`/`27397682`, and Staging 4 `27601761` use different Walker strides, climb fields, input strides (`0xE8` on `27601761`), and seat dispatch slots. Hook sites are checked by `scripts/verify_plugin_offsets.py`. DLL rebuild (requires DXC), verifier runs, and live runtime verification on `27535554` remain pending.
- **Coexistence**: Every hook (`update_camera`, `scene_post`, `imgui_render`, `avatar_pose_prep`, `avatar_draw_prep`, `avatar_tool_draw_prep`, `avatar_world_step`, `walker_step`, `avatar_jolt_active`, `net_recv`, `clear_hold`, `sdl_poll_event`) is a zero-cost pass-through when no local or remote glider is active. Queries live Jolt `BodyInterface::IsActive` (`jolt_get_body_interface(physics) + 0xF8`) + `Walker::step` heartbeats so glider deploy never fires while seated in stock vehicles, `vehicle-framework` vehicles, or `qh400-helicopter`. Proxies each gliding player's own `Walker` machine vtable during `avatar_pose_prep` (never touching `World::machines[0]`), ensuring zero conflict with custom vehicles in mixed 16-player sessions.
- **Stock Fixed-Tick Lockstep & Live Engine Interpolation**: All deploy/stow transitions, terrain/water/obstacle probing, flight physics stepping (`snapshot_prev()` + `step(..., fixed_dt)`), remote glider dead-reckoning/smoothing, and seated avatar movement (`avatar_seat_sync` + `anim_timer += fixed_dt`) run strictly inside `hook_avatar_world_step` (`World::step` at exact `*g_fixed_dt = 1/60 s`). `hook_avatar_pose_prep` returns tick-`T` pose so Dirt Town's native `World::interpolate_for_render` SLERP/LERPs every gliding pilot cleanly at `*g_render_interp_alpha`, while `hook_update_camera` and `hook_scene_post` evaluate pure read-only `eval_render_pose(engine_alpha)` (`mat3_slerp` + `lerp_vec3d` + stock `d2 > 9.0` snap guard) — keeping pilot-to-harness drift `< 0.02 mm` at arbitrary frame rates.

## 16-Player Co-op Synchronization (`src/r10_multiplayer.h`)

- **Full 8p & 16p (`multiplayer-optimizations`) support**: Tracks all 16 player slots `[0..15]` simultaneously (`multiplayer.scope = "all_players"`), using a bounds-checked libstdc++ `std::deque<Walker>` + `slot_table` + `World::machines` resolver (`safe_find_avatar_for_slot`).
- **Stock-safe out-of-band wire protocol**:
  - `0xF9` (`R10StatePacket`, 52 B packed, magic `"RG"` `0x4752`, proto v1): reliable lane 0 for deploy/stow/snapshot events; unreliable lane 1 at 30 Hz (every 2 fixed ticks) during flight.
  - `0xFA` (`R10SyncRequestPacket`, 8 B packed): sent reliably to Host (slot 0) upon joining a multiplayer world; Host responds with reliable `kFlagSnapshot` packets for both Host and all active remote gliders.
  - Strictly disjoint from stock (`0x00..0x31`), `multiplayer-optimizations` (`0xF1..0xF2`), and `vehicle-framework` (`0xF3..0xF8`). Stock `NetRecvDispatch` silently ignores opcodes `> 0x31`, so vanilla peers never crash or disconnect.
- **Host relay, deduplication, anti-spoofing & lifecycle**:
  - Direct transport send via `Peer::conn->vtable[0x10/8]` (never `BroadcastAll`).
  - Host performs star-topology relay (`kFlagHostRelayed`) for non-host packets so peers without direct P2P links see all gliders; monotonic wrapping `(epoch, seq)` filtering deduplicates direct-P2P + Host-relayed copies and blocks stale out-of-order UDP packets from resurrecting a stowed flight.
  - Strict sender validation (`transport_sender == owner_slot` for non-host; relay/snapshot flag required for Host-forwarded remote slots) and finite-coordinate validation.
  - Immediate remote cleanup on `ClearPlayerHoldPairs` disconnect/reset hooks, automatic reconciliation if a remote player enters a vehicle or ragdolls, and a 3.5 s stale-peer auto-stow timeout.

## Control-Scheme-Independent Input & Live Look Settings

- Reads the active machine's resolved `WalkerInput` from the world input vector.
  The stock record is `0xE8` bytes on Staging 4 `27601761`–`27700264`, `0xE4` bytes on Public `27535554`, earlier
  supported Staging builds and Public `27366926`, and `0x68` bytes on Public `27184849`
  and Legacy `27140130`. The corresponding offsets relative to `stride - 0x0C` are
  `+0xDC/+0xE0` (`+0xD8/+0xDC`, `+0x5C/+0x60`) for world-XZ movement, `+0xE4/+0xE5`
  (`+0xE0/+0xE1`, `+0x64/+0x65`) for speed trim, and `+0xE6` (`+0xE2`, `+0x66`) for Jump. Movement projects onto the live
  camera axes. A fresh `player.jump` edge deploys after takeoff grace and
  sufficient terrain clearance, or stows after the in-flight grace period.
  A second Jump pressed after the first airborne tick can wait up to 100 ms
  for those checks. Landing, a menu, lost input, cooldown or losing control
  of the local Walker clears the pending tap. Holding takeoff never queues it.
- With the HUD enabled, **Jump · Deploy Glider** appears when the fixed-tick
  deploy check is ready. It uses the action name for keyboard, controller, and
  custom bindings. Pause, menus, and ineligible player states hide it.
- For a deploy investigation, set `deploy_diagnostics = true` in the copied
  profile's `settings.ridge10_glider.toml` before launch. RIDGE 10 logs the first
  occurrence of each deployment marker per world in `dt_mod_loader.log`.
  Events wait until the next gameplay render. Loading and title screens
  discard their own events, even when the background scene steps a Walker.
  The markers show whether the stock input resolved to a Jump edge, whether
  the player reached the airborne readiness check, and what blocked or
  accepted a Jump. Diagnostics default to off.
- Camera toggle uses `C` or Gamepad Right-Stick click; Chase & 1st-Person mouse/stick look reads Dirt Town's live `Settings::mouse`, `invert_look`, and `invert_look_stick` (`off_settings_volume + 0x0C/+0x10/+0x11`) with canonical `0.002443461 rad/px` scale (`+yaw` RIGHT, `+pitch` UP, `-yrel` UP when uninverted) and skips high-altitude (`agl > 16 m`) camera terrain probes.

## Flight Physics & Soaring HUD (`src/r10_flight.h`, `src/r10_hud.h`)

- 10.1 m span / 17.7 m² Dacron sail / 105 kg all-up mass flex-wing polar (~12:1 best glide at ~12.2 m/s, ~24 m/s pulled-in dive, coordinated bank-to-turn yaw up to ±52° bank, soft self-recovering stall onset).
- Terrain slope ridge lift (3-point terrain elevation normal vs ambient valley breeze; skips slope probes when `ridge_lift` is off), ground-effect cushion below 6.5 m AGL, deterministic sunlit thermals, smooth flare landing transferring bounded run-out velocity back to on-foot `Walker`, water splashdown into swimming, and active Jolt raycast forward obstacle protection (`forward_hit_dist_m <= 1.65 m` triggers glancing scrape / hard-impact stow on the `1.5 m` inner probe while keeping the `3.5 m` outer proximity probe clear for ridge soaring).
- Exports live soaring telemetry (`last_ridge_lift_mps`, `last_thermal_lift_mps`, `speed_tuck_active`, `glide_ratio`, `wind_speed_mps`, `wind_dir_deg`) plus pure-math `r10::compute_vario_signal()` for variometer audio/display. Paper HUD renders `RIDGE` / `THERMAL` / `VG TUCK` badges, `HDG`, `L/D` or `CLIMB` readout, ambient wind octant/speed, and airborne `draw_glider_deploy_prompt()`.

## Prone Posing & Hand-on-Control-Bar IK (`src/r10_pose.h`)

- Uses Dirt Town's native `PoseSeatedAvatar` path with symmetric clip `"Ride_Stand"` for **every active gliding player (local + up to 15 remote peers)**, laying each pilot prone inside their live swinging `PART_HARNESS` pendulum pivoted at `SOCKET_Hang_Point (0, -0.320, -0.100)`.
- Locks both hands onto RIDGE 10's curved rubber control bar grips (`(±0.345, -1.700, -0.961)`, radius `0.029 m`) via `DtIkTarget` direct bar-wrist mode (`+0x31 = 1`), finger curl (`+0x61 = 1`), and cylindrical finger wrap (`+0x63 = 1`), with outward elbow poles and foot tuck IK keeping boots strictly inside the swinging nylon pod across all weight-shift extremes.
- Hides ONLY the local pilot's head in 1st-person mode (`fp_machine = local_m_idx + 1`) while keeping all remote pilots' heads visible and suppressing held tools for every gliding player.

## Multi-LOD Mesh, Batched Rendering & 3D Spatial Audio (`src/r10_mesh_format.h`, `src/r10_render.h`, `src/r10_glider.hlsl`, `src/r10_png.h`, `src/r10_audio.h`)

- **Optimized `assets/ridge10_glider.qh4m` (QH4M v4, ~2.46 MB, -50.2% vs v3)**:
  - 3 parametric LODs (`LOD0 = 16,624 tris`, `LOD1 = 6,188 tris`, `LOD2 = 1,828 tris`, vs legacy 64,262 tris — **-74.1% LOD0**), genuinely split into `PART_WING_FRAME`, swinging `PART_HARNESS`, and `PART_GROUND_SHADOW`.
  - Compact `Vertex44` (44 B/vert using `SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM` SNORM8 tangent+sign, **-66.1% VB**), `uint16_t` index buffer (**-80.8% IB**), attribute deduplication, conditional Forsyth vertex-cache optimization, and sequential vertex fetch ordering.
  - 7 embedded PNG PBR textures (`1024²` wing basecolor/normal, `512²` wing ORM & tiling nylon normal/ORM, `256²` satin aluminum normal/ORM -> **-28% VRAM**), lazily streamed off-thread on first airborne eligible frame / deploy / incoming `0xF9` packet, decoded via a 9-bit Huffman lookup table (`src/r10_png.h`), uploaded via a single coalesced GPU transfer buffer + copy pass, and immediately freed from CPU RAM post-upload.
- **Single-pass batched 16-glider PBR renderer**:
  - Renders all visible gliders in **one opaque dual-MRT pass** (HDR scene + `normal_depth` + reversed-Z depth) + **one ground shadow pass**, with per-glider frustum sphere culling (`650 m` far cull), 16-player density-adaptive LOD + optional `dt.vehicle_opt` v2 distance integration, material-state batching, fast polynomial sRGB-to-linear / 3-mul Schlick Fresnel / `MAT_CONST_PBR` TBN skip shaders, and unique per-slot (`0x52313000 | slot`) LOD-matched `dt.temporal_mv` rigid motion-vector replay.
- **48 kHz stereo + 3D spatial remote audio**:
  - 5 clean-room 48 kHz mono PCM16 WAVs mixed via SDL3 AudioStream for local wind/dive/luff/deploy/touchdown PLUS up to 4 nearest spatialized 3D remote co-op glider voices (90 m rolloff, equal-power horizontal stereo pan, radial Doppler pitch shift, and spatial deploy/touchdown one-shots), synced to Dirt Town's master volume, pause, and window minimize, plus **MOD SETTINGS → RIDGE 10 GLIDER** (`settings.ridge10_glider.toml`).

## Paint

**MOD SETTINGS → RIDGE 10 GLIDER** provides paint controls for Wing Sail, Wing
Trim, Frame Tubes, and Harness Pod. Select a stock swatch or apply a custom
RGB value. Reset the selected zone or reset all zones to their authored
finish. The plugin persists active tints in `settings.ridge10_glider.toml`
and routes them by mesh part and material.

Before offering flight, audio, or paint edits, the plugin reads the settings
file or confirms that it is absent. It retries an unavailable settings path or
unreadable file while retaining existing settings on disk. Edits write a
temporary file and retry replacement if saving fails.

Host checks cover delayed reads, first-run defaults, and failed replacement
followed by a successful retry that preserves other flight and paint settings.
They also cover material routing, reset, and a settings round trip. Live
verification remains open for tint coverage on the rendered glider, resetting
to stock, and reading the tints after relaunch.
