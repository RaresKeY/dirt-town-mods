# RIDGE 10 Hang Glider (`ridge10-glider`)

Standalone 16-player co-op player-deployed hang glider ability mod for **Dirt Town** (Steam App `5275590`, Builds `27601761`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`).

## Features

- **Not a vehicle**: No shop slot, no trailer dispatch, and no `F`-to-enter prompt — the glider is a lightweight personal flight ability that works anywhere on foot and coexists cleanly with `multiplayer-optimizations`, `vehicle-framework`, `qh400-helicopter`, `vehicle-optimization`, `dlss`, `fsr`, `materials`, and `heavy-shaders`.
- **Full 16-player co-op support**: Synchronizes up to 16 simultaneous gliders across both stock 8-player and `multiplayer-optimizations` 16-player sessions over stock-safe out-of-band opcodes (`0xF9` / `0xFA`), with Host star-topology relay, late-join full snapshot sync, per-player prone control-bar IK posing, single-pass batched rendering, and 3D spatial remote flyby audio. Vanilla peers without the mod silently ignore `0xF9` / `0xFA` without crashing or disconnecting.
- **Works on every control scheme**: Reads Dirt Town's native resolved `player.jump`, `player.walk_fwd`, `player.walk_side`, and sprint actions directly, so Keyboard (`WASD` + `Space`), Gamepad (`Left Stick` + `A`), Dual-Stick, and custom key rebinds all work out of the box.
- **Optimized multi-LOD RIDGE 10 10.1 m wing with PBR textures**: 3-LOD mesh (`16,624` / `6,188` / `1,828` tris) with 44-byte vertices, 16-bit indices, genuine swinging prone harness split, embedded PBR color/normal/ORM maps, backlit sun translucency through the Dacron sail, frustum culling, 16-player density-adaptive LOD (`dt.vehicle_opt` v2 aware), lazy async asset streaming, and per-slot `dt.temporal_mv` rigid motion vectors for DLSS/FSR.
- **Prone harness posing & hands-on-control-bar IK**: Positions every gliding pilot prone inside their swinging harness with Dirt Town's native 2-bone arm IK, bar-wrist alignment, and cylindrical finger wrapping locked onto the control bar grips as the pilot shifts weight in turns and dives.
- **Weight-shift hang glider aerodynamics**:
  - Push forward (`W` / Stick Up) to pull the control bar in and accelerate into a fast glide/dive.
  - Pull back (`S` / Stick Down) to push the control bar out, slow to minimum sink, or flare smoothly onto your feet near the ground.
  - Steer (`A`/`D` / Stick Left/Right) to shift weight laterally and carve coordinated banked turns.
  - Ride windward hillside **ridge lift**, **ground effect**, and **thermals** to soar across Dirt Town.
- **Chase & 1st-Person views**: Press `C` (or Gamepad Right-Stick click) while gliding to switch between smooth Chase camera and 1st-Person prone pilot view looking over your hands on the control bar, respecting Dirt Town's live mouse/stick sensitivity and invert settings.
- **Dynamic 48 kHz stereo + 3D spatial remote audio** plus **MOD SETTINGS → RIDGE 10 GLIDER** configuration (`settings.ridge10_glider.toml`).

## Controls

| Action | Input (any control scheme) |
| --- | --- |
| Deploy Glider | Release **Jump** after takeoff and press it again while airborne on foot. The HUD shows **Jump · Deploy Glider** when ready. |
| Stow Glider | Press **Jump** again mid-flight, or land smoothly on ground/water |
| Weight-Shift Pitch (Dive / Flare) | Move Forward / Back (`W`/`S` or Left Stick Y) |
| Weight-Shift Bank & Turn | Move Left / Right (`A`/`D` or Left Stick X) |
| Speed Trim (VG Tuck) | Hold **Sprint** (`Shift`) |
| Toggle Chase / 1st-Person Cam | `C` or Gamepad Right-Stick click |
| Free-Look / Zoom | Mouse / Right Stick & Scroll Wheel |

## Building

```bash
python3 mods/ridge10-glider/build.py --dxc /path/to/dxc --out mods/ridge10-glider/ridge10_glider.dll
```
