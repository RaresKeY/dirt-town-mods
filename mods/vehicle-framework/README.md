# Dirt Town Vehicle Framework (`vehicle-framework`)

Freestanding Win64 modular vehicle runtime (`vehicle_framework.dll`, ABI v1 service `"dt.vehicle_framework"`) for Dirt Town (Steam Builds `27184849` & `27140130`).

## Capabilities
- **Hierarchical Arrangement (`vf_arrangement.h`)**: 64-part acyclic DAG forward kinematics, modular attachment visibility groups, seats, cameras, lights, and moving-part anchors.
- **Animations (`vf_animation.h`)**: Wheel/rotor/fan spin, closed 2D spline track-shoe loops (`*_rig.toml` style), Ackermann steering, suspension travel, rate-limited hydraulic lift/tilt/door actuators with load-sense feedback, cockpit gauges, and swinging hook rings.
- **Multi-Shape Collisions (`vf_collision.h`)**: Box, Sphere, Capsule, Cylinder, ConvexHull (Jolt ObjectLayer 2), avatar WalkableDeck (ObjectLayer 8), non-solid TriggerZones, multi-point terrain & water flood-box contact, dynamic bucket/blade ground scrape, and pairwise vehicle-to-vehicle impulse separation.
- **Chain Hooks & Winches (`vf_chain_hooks.h`)**: Moving-part recovery eyes, belly slings, tow hitches, and powered winches with strictly disjoint `obj_idx` markers (`0x56460000..0x56460FFF`), zero conflict with stock machines or standalone `qh400-helicopter`.
- **Stock or Custom Tracks & Wheels (`vf_locomotion.h`)**: Live toggle between reusing Dirt Town stock wheel/track donors (`dozer`, `excavator`, `bandvagn`, `truck`, `hauler`, `medium_loader`) or custom mesh geometry.
- **Engine Sounds Hookup (`vf_audio_bridge.h`)**: Automatically binds to `dt.engine_sounds` v1 when `engine-sounds` is active, degrading cleanly when absent.
- **Buy Menu, Safe Spawning & Painting (`vf_catalog_spawn.h`, `vf_paint.h`)**: Forward Station / MOD SETTINGS catalog with exact credit accounting, flat/dry/clear pad finding, and 8-zone painting with Dirt Town's 9 stock swatches + custom RGB.
- **16-Player Co-op (`vf_multiplayer.h`, Protocol v3)**: Per-player quotas across slots `0..15` (32 active vehicles -> guaranteed room for all 16 players), creator-namespaced UIDs, quota-exempt Host orphan adoption on peer disconnect, Host-authenticated `0xF4` star-topology relay & `0xF7` late-join snapshots, canonical Host `0xF5` multi-seat conflict resolution, driver attachment swaps, stock donor sync, unreliable `0xF4` lane, and out-of-band wire opcodes `0xF3..0xF7` (disjoint from stock `0x00..0x31` and 16-player mod `0xF1..0xF2`).
- **Vanilla Round-Trip Safety (`vf_persistence.h`, `VFSV` v2)**: Atomic checksummed per-site sidecar saves (`World + 0x5B60` + `computeSiteSignature`, main-thread drained from async `SerializeSave`) + `.bak` fallback; never touches vanilla `DIGSAVEG`, `owned.toml`, or `paint.toml`, and automatically re-settles grounded vs elevated vehicles after vanilla terrain edits.
- **Ready Vehicle Blueprints (`vf_blueprints.h`)**: Bidirectional Quartz QH-400 Helicopter adapter, Compact Skidsteer Loader (Quick-Attach Bucket XOR Pallet Forks), and Maverick 900R Turbo Buggy (2-seat).
