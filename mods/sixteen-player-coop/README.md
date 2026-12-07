# Dirt Town 16-Player Co-op (`sixteen-player-coop`)

Standalone native runtime plugin (`sixteen_player_coop.dll`) for **Dirt Town** (Steam App `5275590`, Build `27140130`), loaded in memory by the Dirt Town Native Mod Loader (`version.dll`).

## Required & Recommended Optimization Mods

- **Required Optimization Mod**: **`core-mp-optimizations` (Dirt Town Core & Multiplayer Optimizations)**
  - Declared in `mod.json` (`"requires": ["core-mp-optimizations"]`) and checked by the mod loader and at runtime.
  - Scales Steam's 1,024 KB/s send cap and send buffer ceiling, limits redundant `GetConnectionInfo` calls to 1 Hz, hoists broadcast/relay classification, and integrates 16-bit P2P host-relay suppression.
- **Second Optimization Mod (Strongly Recommended for Co-op Tow Chains)**: **`tow-optimization` (Dirt Town Tow-Chain Optimization)**
  - Kept separate from `core-mp-optimizations` while tow-chain solver optimizations are developed independently.
  - **Roadmap TODO**: Investigate tow-chain behavior and ownership handoffs in co-op networking, and later consider combining `core-mp-optimizations` and `tow-optimization` into one unified optimizations mod.

## Why Stock Stopped at 4 and Simple Patches Stopped at 8

- Dirt Town requests 250 Steam lobby slots, enforces **4 players** (`0..3`) in the host join check, and compiles **seven internal fixed `[8]` per-player tables** (`0..7`).
- Dynamic structures (`net->peers`, `world->machines`, machine ownership vectors) already scale up to 254 players, so expanding cleanly to **16 players** requires lifting admission AND extending all seven fixed `[8]` tables without aliasing adjacent struct fields:
  1. **Host admission cap**: `3 -> 15` (plus host full log and joiner refusal message `4 -> 16`).
  2. **Pre-spawned avatars**: spawns 8 additional avatars (`"avatar 9"`..`"avatar 16"`) right after avatars `1..8` (the very last machines spawned in world init, preserving every vehicle index and save layout) and lifts remote `RightHand` lookup (`7 -> 15`).
  3. **SteamID table**: side table for slots `8..15` across all 6 join/dedup/disconnect/lookup sites.
  4. **Owned-machine roster RB-trees**: side RB-trees for slots `8..15` populated via the game's own tree clone/destroy helpers.
  5. **Active hold pairs**: side table for slots `8..15` cleared on leave and session reset.
  6. **Four sliding sequence replay windows**: side windows for slots `8..15` across all 4 packet channels plus channel-2 slot guard.
  7. **Per-bed remote grain mass**: side table for slots `8..15` summed into bed totals and cleared on leave/reset.
  8. **16-bit direct-P2P connected-peer mask**: extends client direct-P2P deduplication to 16 bits and shares per-slot connectivity with `core-mp-optimizations`.

## Installation Notes

- **Host and all joining clients** should install `sixteen-player-coop` and `core-mp-optimizations` (plus `tow-optimization` when using tow chains in co-op) so avatar indices (`avatar_base + 0..15`) match on every peer.
- **Known protocol boundary**: Packet type `8` (bed state) carries a fixed 32-byte (`8 × uint32`) deposit-ack array on the stock wire format; slots `8..15` safely skip the stock `[0..7]` array read without out-of-bounds access.
- **Verification status**: Freestanding Win64 build, byte-level RVA verification against stock `dirttown.exe`, formal Bend 2 + Lean 4 `BendTT` laws, and ASan/UBSan C++ unit tests pass; live 9–16 peer Steam co-op session testing remains to be run with live clients.

## Build From Source

```bash
python3 mods/sixteen-player-coop/build.py --out dist/sixteen_player_coop.dll
```
