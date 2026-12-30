# Dirt Town Quartz QH-400 Utility Helicopter

Standalone native runtime plugin (`qh400_heli.dll`) for **Dirt Town** (Steam App `5275590`, Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`) loaded by **Dirt Town Native Mod Loader (`version.dll` / `DtHostApi` v1)**. Stock `dirttown.exe` is never modified on disk.

On Public or Staging 3 build `27535554`, use QH-400 `0.2.9` or later. For multiplayer, all players need matching versions of the helicopter and Vehicle Framework that support their game build. Keep the native `mod.json` manifest intact.

![Quartz QH-400 Utility Helicopter live in Dirt Town](qh400-showcase.png)

## Features

- **Original CAD/PBR Quartz QH-400 Airframe (`assets/qh400_mesh.qh4m`)**: 48 articulated parts (`61,544` triangles, baked ORM AO/roughness/metallic), including spinning 4-blade main and tail rotors, swept motion-blur rotor discs, hinged crew doors with linked latch handles, dual curved-glass wipers, animated pilot & co-pilot cyclic sticks, collective lever, 4 anti-torque pedals, render-interpolated dark matte 3D cockpit gauges (9 smooth needles, attitude horizon, yaw-rate/sideslip turn coordinator, and avionics-gated night backlighting), panoramic glass, twin volumetric chin searchlights, 8 dynamic aviation lamps, a swaying center-CG belly cargo hook, and a terrain-conforming ground contact shadow.
- **Native Tow Chains, Dual Walkable Skid Decks & Full-Airframe Jolt Hull**: Registers a 9-part Jolt Kinematic `StaticCompoundShape` hull (`4` skid/cross-tube capsules + belly hook + lower/upper cabin + tail boom + vertical fin) plus walkable `skid_step_l` and `skid_step_r` decks (`ObjectLayer 8`) with **5 native tow-chain attachment points** — 4 wrap-around skid points (`QH-400 Front`, `QH-400 Rear`, `QH-400 Left`, `QH-400 Right`) plus 1 center-CG belly cargo hook (`QH-400 Belly`) — feeding live `ChainSolver` cable tension and off-axis torque directly into the 6-DOF flight simulation.
- **16-Heli Co-op Pool, Multi-Player Crew Posing & Persistence**: Integrates with `vehicle-framework` for up to 16 simultaneous helicopters in multiplayer co-op (per-instance paint, live remote spinning rotors & spatial audio, pilot + co-pilot seats with articulated IK posing for both local and remote crew members plus local-only 1st-person head hide, and elevated save-state preservation across reloads), and saves standalone helicopter state (`dt_qh400_<sitehash>.qhsave`) automatically when `vehicle-framework` is not loaded.
- **360° Airframe-Locked Cockpit Camera & Clean Boarding**: First-person cab camera rotates 1:1 with the airframe through full 360° barrel rolls and loops (while chase camera stays horizon-stabilized), hiding only the local seated player's head so hands and arms on cyclic and collective stay visible across both Pilot (left) and Co-Pilot (right) seats.
- **Native Dirt Town 3-Band Shading, Visual-Mod PBR Parity & Motion Vectors**: Renders directly into Dirt Town's `scene` (`R16G16B16A16_FLOAT`) + `normal_depth` (`R16G16B16A16_FLOAT`) + reversed-Z `D32_FLOAT` pass at `priority: 20` synced to live `View_0` lighting, blending smoothly into Cook-Torrance GGX PBR, satin clearcoat, and procedural surface micro-detail when `heavy_shaders`, `visual_overhaul`, or `materials` is loaded, and submits opaque airframe and rotor parts via `"dt.temporal_mv"` v1 so flying blades and fuselages remain ghost-free under `dlss` and `fsr`.
- **Vanilla Paper/Ink HUD (`100%`–`200%` UI Scaling) & Full In-Game Rebinds**: Compact Dirt Town cream-paper `F Enter Helicopter` / `F Enter Co-Pilot` prompt and bottom-left flight telemetry card (`km/h | m | VSI | HDG | NR/TRQ | Fuel | SAS/FLOAT` + live sling load when hooked; `[H]` toggles the complete controls card), scaling cleanly across `100%`–`200%` UI sizes, plus **Settings → Controls → EDIT** native **Helicopter** sections (**Flight**, **Switches & Systems**, **Camera & Setup**) with `SHOWING: helicopter` filtering and interactive KB/Mouse + Gamepad (including `LB +` chord) capture saved atomically to `settings.qh400.toml`.
- **Realistic 6-DOF Rotor Physics, 5-Step Obstacle Probes & Fuel System**: Twin-turbine N2 spool and high-inertia 4-blade main rotor NR spin-up (~10.5 s), ground effect (IGE), effective translational lift (ETL), vortex ring state (VRS), world obstacle & rotor-strike collision probes (terrain slopes/cliffs + 5-step binary-search Jolt raycasts with bounce, NR/torque transient, and emergency autorotation on severe strikes), fuel exhaustion to `0%` flameout autorotation with ground refueling (`R` / `LB + A` or **MOD SETTINGS → QH-400 HELICOPTER**), Hold Grade hover lock PID, SAS Auto-Level / Float (Raw Manual) modes, and 5-point (4 skids + tail bumper) spring-damper contact against Dirt Town's live dynamic terrain and water.
- **48 kHz Stereo 3D Spatial Audio + Procedural Cockpit Cues**: Real-time freestanding 2-channel stereo mixer over 10 originally synthesized 48 kHz PCM16 WAV clips plus clean-room procedural cockpit audio (intermittent low-RPM/flameout caution horn, metallic rotor-strike crunch, and tactile switch/door-latch/wiper clicks) streamed through SDL3 `AudioStream` with camera-yaw equal-power stereo panning (centered in 1st-person cab), bounded flyby Doppler shift, distance-prioritized multi-helicopter mixing, live **Settings → Sound → Volume** sync, pause/minimize mute, and independent trim (`0%`–`150%` / Mute) in **MOD SETTINGS → QH-400 HELICOPTER** (saved to `settings.qh400.toml`).

## Dirt Town-Inspired Control Layouts & Rebinding

Customize every Keyboard, Mouse button, Gamepad button, Trigger, or Stick direction inside Dirt Town's **Settings → Controls → EDIT** (select **helicopter** in `SHOWING`, or open Controls directly from the pilot seat). Switch flight presets live in flight with **`Tab`** or in **MOD SETTINGS → QH-400 HELICOPTER** (all bindings, presets, and audio trim save atomically to `settings.qh400.toml`):

| Layout | Collective (Lift) | Anti-Torque Yaw | Cyclic Pitch & Roll | Camera |
|---|---|---|---|---|
| **Dirt Town Dual-Hand** *(Default — Excavator / Mode-2)* | `W / S` | `A / D` | `Arrow Keys` *(or hold `LMB + Mouse`)* | Free Mouse Orbit + Scroll Zoom |
| **Farm-Sim Mouse-Cyclic** | `W / S` | `A / D` | Direct Mouse Virtual Stick | Hold `RMB + Mouse` Orbit + Scroll Zoom |
| **Classic WASD** | `Shift / Ctrl` *(or `Up / Down`)* | `Q / E` | `W / S / A / D` | Free Mouse Orbit + Scroll Zoom |
| **Native Gamepad (SDL3)** | `RT / LT` *(or Left Stick Y)* | Left Stick X | Right Stick X/Y | `D-Pad` or `LB + RS` Orbit, `LB + D-Up/Down` Zoom |

### Universal Dirt Town Flight Controls
- **`F`** (`Y` on pad): Board / Exit Quartz QH-400 (Pilot or Co-Pilot seat)
- **`F7`**: Summon the QH-400 ahead of you. If the first spot is blocked, F7 checks up to seven nearby alternatives. If none is clear, move to level, dry ground and try again. Occupied helicopters stay in place. Walk up to a cabin door until the boarding prompt appears, then press **F**. The game still uses **F8** for debug dumps.
- **`I`** (`LB` tap on pad): Twin-turbine ignition / shutdown *(or simply hold Collective Up to auto-ignite)*
- **`R`** (`LB + A` hold on pad): Refuel on ground when turbine is off or at idle *(also available in **MOD SETTINGS → QH-400 HELICOPTER**)*
- **`Space` (hold) / `J` (toggle)** (`A` hold / `LS` click on pad): **Hold Grade / Hover Lock** (holds altitude and damps horizontal drift)
- **`N`** (`B` on pad): Toggle **SAS Auto-Level ↔ Float (Raw Manual)**
- **`C`** (`RB` on pad): Switch **Chase Camera ↔ Pilot Cab Cockpit**. The cab hides the tow-chain preview. Your tool stays selected when you switch back or leave the helicopter.
- **`V`** (`RS` click on pad): Snap camera behind tail
- **`L`** (`X` on pad): Toggle twin chin searchlights & volumetric beams
- **`O`** (`LB + Y` on pad): Open / close crew doors *(works both seated and on foot beside the helicopter)*
- **`P`** (`LB + X` on pad): Toggle curved-glass windshield wipers
- **`B`** (`LB + B` on pad): Rotor brake on pad (stops spin-down below 55% NR)
- **`H`**: Show / hide the compact controls reference card
- **`Backspace`**: Recover upright after hard impact or water ditching

## Install

1. Open **Dirt Town Native Mod Loader**, click **Import Mod ZIP…**, and select the QH-400 ZIP from the same release as your loader.
2. Check **Dirt Town Quartz QH-400 Utility Helicopter** alongside any other plugins you want active, then click **Apply to Steam**.
3. On Linux / Steam Deck, **Dirt Town Native Mod Loader** configures Proton's `user.reg` (`version=native,builtin`) automatically; keep `WINEDLLOVERRIDES="version=n,b" %command%` only as a manual fallback if needed.

## Building & Testing (Zero Game Files Needed)

```bash
# Run host-side physics, control-layout, and 48 kHz audio mixer tests
c++ -std=c++20 -O2 -Wall -Wextra -Isdk mods/qh400-helicopter/tests/test_heli_sim.cpp -o /tmp/test_heli_sim && /tmp/test_heli_sim && rm -f /tmp/test_heli_sim

# Compile freestanding Win64 qh400_heli.dll (requires Clang + LLD + llvm-dlltool + DXC v1.10.2611)
python3 mods/qh400-helicopter/build.py --dxc /path/to/dxc --out dist/qh400_heli.dll
```

## Known Limits

- The helicopter draws into the main and cab shadow passes when their depth format matches. It also draws a terrain-conforming contact shadow.
- Tested on Linux with Steam Proton (NVIDIA RTX 2080 Ti) on stock Dirt Town Steam Builds `27184849` and `27140130`; native Windows live D3D12 verification is planned.
