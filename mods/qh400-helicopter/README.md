# Dirt Town Quartz QH-400 Utility Helicopter

Standalone native runtime plugin (`qh400_heli.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`) loaded by **Dirt Town Native Mod Loader (`version.dll` / `DtHostApi` v1)**. Stock `dirttown.exe` is never modified on disk.

![Quartz QH-400 Utility Helicopter live in Dirt Town](qh400-showcase.png)

## Features

- **Original CAD/PBR Quartz QH-400 Airframe (`assets/qh400_mesh.qh4m`)**: 39 articulated parts (`57,628` triangles, baked ORM AO/roughness/metallic), including spinning 4-blade main and tail rotors, swept motion-blur rotor discs, hinged crew doors with linked latch handles, dual curved-glass wipers, animated pilot/co-pilot cyclic sticks, collective lever, 4 anti-torque pedals, live backlit 3D cockpit gauges & attitude horizon fitted into the instrument cluster bezels, panoramic glass, twin volumetric chin searchlights, 8 dynamic aviation lamps, and a terrain-conforming ground contact shadow.
- **Native Dirt Town 3-Band Vehicle Shader & Outlines**: Renders directly into Dirt Town's `scene` (`R16G16B16A16_FLOAT`) + `normal_depth` (`R16G16B16A16_FLOAT`) + reversed-Z `D32_FLOAT` pass at `priority: 20` synced to live `View_0` cel-bands (`band_0`, `mach_0`, `warm_0`, `ambSky`/`ambGround`, distance sky-fog, and hover outline signal) — so native ink outlines, depth occlusion, and bloom compose seamlessly alongside `dlss`, `fsr`, `outlines`, `resolution-picker`, `tow-optimization`, `core-mp-optimizations`, and `sixteen-player-coop`.
- **Vanilla Paper/Ink HUD**: Compact Dirt Town cream-paper `F Enter Helicopter` prompt and minimal bottom-left `km/h | m` telemetry tag (`[H]` toggles the optional paper controls card), leaving the center viewport and 1st-person 3D dashboard completely unobstructed.
- **Realistic 6-DOF Rotor Physics & Live Terrain Contact**: Twin-turbine N2 spool and high-inertia 4-blade main rotor NR spin-up (~10.5 s), ground effect (IGE), effective translational lift (ETL), vortex ring state (VRS), autorotation, Hold Grade hover lock PID, SAS Auto-Level / Float (Raw Manual) modes, and 5-point (4 skids + tail bumper) spring-damper contact against Dirt Town's live dynamic terrain and water.
- **48 kHz Spatialized Helicopter Audio**: Real-time freestanding mixer over 10 originally synthesized 48 kHz mono PCM16 WAV clips (exterior & cockpit rotor thump, collective BVI blade slap, twin-turbine whine, tail rotor buzz, ignition/shutdown, and skid touchdown) streamed through SDL3 `AudioStream`.

## Dirt Town-Inspired Control Layouts

Switch layouts live in flight with **`Tab`** or permanently in **Settings → Graphics → QH-400 Controls** (saved to `settings.qh400.toml`):

| Layout | Collective (Lift) | Anti-Torque Yaw | Cyclic Pitch & Roll | Camera |
|---|---|---|---|---|
| **Dirt Town Dual-Hand** *(Default — Excavator / Mode-2)* | `W / S` | `A / D` | `Arrow Keys` *(or hold `LMB + Mouse`)* | Free Mouse Orbit + Scroll Zoom |
| **Farm-Sim Mouse-Cyclic** | `W / S` | `A / D` | Direct Mouse Virtual Stick | Hold `RMB + Mouse` Orbit + Scroll Zoom |
| **Classic WASD** | `Shift / Ctrl` *(or `Up / Down`)* | `Q / E` | `W / S / A / D` | Free Mouse Orbit + Scroll Zoom |
| **Native Gamepad (SDL3)** | `RT / LT` *(or Left Stick Y)* | Left Stick X | Right Stick X/Y | `D-Pad` Orbit |

### Universal Dirt Town Flight Controls
- **`F`** (`Y` on pad): Board / Exit Quartz QH-400 (auto-spawns parked beside you on world load)
- **`F7`**: Summon QH-400 cleanly 6.8 m ahead of you on live terrain (within immediate `[F]` boarding range; leaves Dirt Town's built-in `F8` debug dump untouched)
- **`I`** (`LB`): Twin-turbine ignition / shutdown *(or simply hold Collective Up to auto-ignite)*
- **`Space` (hold) / `J` (toggle)** (`A` on pad): **Hold Grade / Hover Lock** (holds altitude and damps horizontal drift)
- **`N`** (`B` on pad): Toggle **SAS Auto-Level ↔ Float (Raw Manual)**
- **`C`** (`RB`): Switch **Chase Camera ↔ Pilot Cab Cockpit**
- **`V`**: Snap camera behind tail
- **`L`** (`X` on pad): Toggle twin chin searchlights & volumetric beams
- **`O`**: Open / close crew doors *(works both seated and on foot beside the helicopter)*
- **`P`**: Toggle curved-glass windshield wipers
- **`B`**: Rotor brake on pad (stops spin-down below 55% NR)
- **`H`**: Show / hide the compact controls reference card
- **`Backspace`**: Recover upright after hard impact or water ditching

## Install

1. Open **Dirt Town Native Mod Loader**, click **Import Mod ZIP…**, and select `dirt-town-qh400-helicopter-0.1.0-b27140130.zip`.
2. Check **Dirt Town Quartz QH-400 Utility Helicopter** alongside any other plugins you want active, then click **Apply to Steam**.
3. On Linux / Steam Deck, **Dirt Town Native Mod Loader** configures Proton's `user.reg` (`version=native,builtin`) automatically; keep `WINEDLLOVERRIDES="version=n,b" %command%` only as a manual fallback if needed.

## Building & Testing (Zero Game Files Needed)

```bash
# Run host-side physics, control-layout, and 48 kHz audio mixer tests
c++ -std=c++20 -O2 -Wall -Wextra mods/qh400-helicopter/tests/test_heli_sim.cpp -o /tmp/test_heli_sim && /tmp/test_heli_sim && rm -f /tmp/test_heli_sim

# Compile freestanding Win64 qh400_heli.dll (requires Clang + LLD + llvm-dlltool + DXC v1.10.2611)
python3 mods/qh400-helicopter/build.py --dxc /path/to/dxc --out dist/qh400_heli.dll
```

## Known Limits

- Dynamic ground shadows into Dirt Town's cascaded shadow map and Jolt solid collision against world trees/machines are not yet wired (the skids and tail bumper collide with live terrain and water surfaces).
- Tested on Linux with Steam Proton (NVIDIA RTX 2080 Ti) on stock Dirt Town Steam Build `27140130`; native Windows live D3D12 verification is planned.
