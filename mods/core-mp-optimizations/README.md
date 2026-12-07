# Dirt Town Core & Multiplayer Optimizations (`core-mp-optimizations`)

Standalone native runtime plugin (`core_mp_optimizations.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`), loaded in memory by the Dirt Town Native Mod Loader (`version.dll`).

## What It Optimizes (Non-Chain Core + Multiplayer)

1. **Hoisted Broadcast & Host-Relay Fast Path**
   - Checks the global packet-enable mask once before looping over peers instead of inside every send call.
   - Hoists packet channel classification, queue-drop eligibility, P2P-relayable flags, and machine-state tick rounding out of the per-peer loop and avoids double channel classification inside single-peer dispatch.
   - Integrates with **16-Player Co-op** (`sixteen-player-coop`) via a process-local coordination block so host relay suppression covers all 16 player slots (`0..15`).
2. **Steam Send-Rate & Send-Buffer Scaling**
   - Scales Steam's global `SendRateMin`/`SendRateMax` from the stock 1,024 KB/s ceiling to a bounded `4,096..16,384 KB/s` range (8–12 MB/s for 8–16 player lobbies) and raises `SendBufferSize` to `4 MiB` so multi-peer terrain and machine bursts do not stall or trigger queue-drop thresholds.
3. **1 Hz Steam `GetConnectionInfo` Cadence Limiter**
   - Stock polls `GetConnectionInfo` for every connected peer on every simulation tick (900 calls/sec at 15 guests) solely to log direct/relay transitions.
   - Polls immediately when a connection is first seen and once every 60 ticks (~1 Hz) thereafter, cutting redundant Steamworks IPC calls by ~98%.
4. **Pre-Reserved Save & Hot Network Packet Buffers**
   - Pre-reserves the output buffer before save serialization (`DIGSAVEG`) based on live ground and machine sizes, avoiding multi-megabyte exponential reallocations during saves.
   - Pre-reserves output buffers for status packet type `6` and bed-state packet type `8` so stock serializers run with zero heap reallocations while preserving bit-identical wire formats.

## Relationship to Other Optimization Mods

- **Required by**: **Dirt Town 16-Player Co-op** (`sixteen-player-coop`).
- **Second Optimization (Tow Chains)**: **Dirt Town Tow-Chain Optimization** (`tow-optimization`) is kept separate and owns tow-chain physics solver optimizations. Enable both together for smooth large co-op sessions with active tow chains.
- **Future roadmap TODO**: Investigate tow-chain ownership handoffs and sync overhead in networking/co-op, and later evaluate combining `core-mp-optimizations` and `tow-optimization` into one unified optimizations mod.

## Build From Source

```bash
python3 mods/core-mp-optimizations/build.py --out dist/core_mp_optimizations.dll
```
