# Dirt Town Multiplayer Optimizations & 16-Player Co-op (`multiplayer_optimizations.dll`)

Standalone networking rework and 16-player co-op expansion plugin for Dirt Town. The Dirt Town Native Mod Loader (`version.dll`) selects the profile for Staging `27314317`, `27290801` or `27267753`, Public `27184849`, or Legacy `27140130`.

- **Requires**: `core-optimizations` (enforced by both the loader and `version.dll`)
- Core Optimizations includes the optional tow-chain solver. Use the same tow solver on peers that share chains.

## Benchmarks

![Stock vs 16-player Multiplayer Optimizations network load, hotpath gains, and tow-handoff hysteresis](multiplayer-optimizations-benchmarks.png)

## What It Changes

### 16-Player Co-op Cap & Stock-Safe Wire Extensions (`src/mp_cap_16p.{h,cpp}`)

Staging joiners accept slots 1–15 in the welcome from the selected host.
The roster, peer identity, and ownership handlers accept slots 0–15.
The existing replay bank selector handles empty channel-0 updates as
well as updates with entries. These changes keep stock packet validation
and the guards around fixed eight-slot storage.

1. **All 7 Fixed 8-Slot Tables Expanded to 16 Players**: Raises host admission (`4 → 16`), pre-spawns avatars `9..16` (reusing slot 0's live descriptor with safe SSO naming) + remote `RightHand`, and routes slots `8..15` through disjoint side tables across SteamIDs (including ESC Pause Menu Ban UI, Host Ban backend, net peer status, and world-reload snapshot/restore), owned-machine roster RB-trees, active hold pairs (write + all 6 reader/hash/scan/dump paths), four 1024-bit sliding replay windows, per-bed remote grain mass, and 16-bit P2P masks.
2. **Stock-Safe 16-Bit Direct-P2P Link Sync (`0xF1`)**: Fixes the missing high-byte trigger for slots `8..15` and advertises full `uint16_t` direct-P2P connectivity using out-of-band opcode `0xF1` (silently ignored past stock's `0x31` guard with zero OOB writes or logs), eliminating `O(N²)` host relay traffic for slots `8..15` while preserving stock 8-bit peer fallback.
3. **Stock-Safe 16-Slot Bed `deposit_seq` Sync (`0xF2`)**: Fixes the stock `slot > 7` deposit drop (`BedDepositApply`) and client speculative-deque leak (`BedReconcile`) for slots `8..15` using out-of-band opcode `0xF2` sent on reliable channel 0 immediately ahead of packet `0x08`.

### Terrain Sync & Deflate Pipeline Rework (`src/mp_terrain_opt.{h,cpp}`)
4. **Raised Peer Dirty-Block Cap (`32 → 256`)**: Prevents crew-wide digging across 8–16 sites from triggering whole-block eviction spirals (`107,220 → 0` evictions in 16-player 600-tick excavation stress sims).
5. **Pooled 320 KiB Deflate Compressor**: Eliminates per-packet 312 KiB compressor `malloc`/`free` churn (`~47 MiB/s → 0 B/s` at 15 peers × 10 Hz) while emitting bit-exact RFC-1950 zlib streams.
6. **Zero-Alloc Pre-Reserved Packet `0x07`/`0x0C`/`0x14` Serializers + Cohort Cache**: Uses `.bss` scratch transpose buffers, O(N) stable radix sort, and a 4-slot exact-match cohort wire cache so caught-up peers share one deflate pass instead of redoing it per peer.
7. **Smooth Adaptive Terrain-Diff Backpressure & O(1) Whole-Block Dedup**: Replaces stock's `64 KiB` / `200 ms` cliff-stall and `8 KiB` cap with smooth `4..32 KiB/tick` pacing (pausing only at `>= 256 KiB` or `>= 500 ms`), lifts steady-state whole-block cap `32 → 128 KiB`, and replaces the `O(Q)` whole-block linear scan with a lazy-resynced O(1) flat bitset (`94.3×` faster at `Q=2048`).

### Ghost, Machine-State & Transport Rework (`src/mp_ghost_state_opt.{h,cpp}`)
8. **Zero-Alloc Stack-SoA Ghost Serializer (`0x0B`) + Adaptive Throttling & Shedding**: Eliminates 10 heap reallocs/packet (`7.53×` faster), scales ghost backoff floor (`1..4`, ceil `8`) and packet cap (`32/16/12/8`) by peer count, and sheds visual-only `0x0B` ghosts under `>= 48 KiB` outbound queue pressure while never shedding critical terrain, machine-state, bed, or tow packets.
9. **Single-Pass Cached-F16 Machine-State Serializer (`0x05`)**: Eliminates double software f32→f16 conversion and intermediate resizes using stack staging + hardware F16C (with bit-exact software fallback; `1.77×` faster, exhaustive 65,536-value parity).
10. **Steam Transport Scaling & 1 Hz `GetConnectionInfo` Cache**: Lifts Steam send rate `1,024 → 4,096..16,384 KB/s` (keeping `SendRateMin` at `256..512 KiB/s` so TFRC stays active) and applies a `>= 4 MiB` floor clamp to global `SendBufferSize` (option `9`) without ever shrinking larger stock buffers (such as per-socket `128 MiB`), cuts redundant Steam IPC polling ~98% while caching per-peer outbound queue bytes, hoists broadcast/relay dispatch with true 16-bit P2P suppression, and pre-reserves packets `0x04`/`0x06`/`0x08`/`0x0E`/`0x30`.

### Co-op Tow-Chain Networking Hysteresis (`src/mp_chain_net_opt.{h,cpp}`)
11. **Tow-Attached Soft-Take Lease Hysteresis**: Extends host soft-take lease timeout from `0.5 s` (`30` ticks) to `3.0 s` (`180` ticks, hard-capped at `300` ticks) specifically for machines attached to an active tow/winch chain, eliminating bump/jitter ownership ping-pong (`10 → 0` handoff flips in 20 s co-op stress sims) while preserving immediate host-seat priority reclaim and stock `0.5 s` behavior on unattached props.
12. **Bounded `0x31` `line_pull` Handoff Carryover**: Preserves exact stock 90-tick expiry when `sender_slot == cur_owner`, and allows a bounded 15-tick (`250 ms`) carryover across valid 16-player slots during ownership transitions (still gated by stock's endpoint geometry check) to prevent transient slack-snap jerks without touching local solver physics.

## Escape Hatches & Verification Status
- Set `DT_MP_OPT=off` to bypass all hooks cleanly for A/B testing or troubleshooting; set `DT_MP_OPT_LOG=1` for verbose init/runtime diagnostics.
- Host sanitizer suites and offline multi-peer simulations cover the networking helpers. The Staging recipient patches passed exact stock byte checks and slot-boundary tests. Live verification still needs the fifth-player join and a full lobby with upper-slot disconnect and reuse.

### Diagnosing a fifth-player join

Use the same game build, runtime, Core and Multiplayer packages on all five
machines. Check that both plugins loaded. Enable `DT_MP_OPT_LOG=1` on the host
and joining clients before starting the game. Try the fifth join, have a guest
leave, let the same joiner take the fourth place, then have the departing guest
rejoin. Compare the host and joiner logs for each attempt, including any game
messages about the assigned player number or a mod mismatch.

The plugin logs changed slot snapshots on receive and status calls, up to
128 per session. For example, a host might see
`join role=H local=0 peers=-1234----------- pending=0 duplicate=0 invalid=0`.
Slots use hexadecimal digits 0–F. A dash marks an absent peer slot and
`local=?` means no valid local slot was observed. A client with `role=C local=4`
has observed the fifth slot locally. The flags identify an unassigned peer,
a repeated slot or a slot above 15. These lines omit names, account IDs,
addresses and packet data. Short attempts may fall between samples. A missing
slot alone cannot identify a rejection cause or confirm a mod mismatch.

## Build & Verify
```bash
python3 mods/multiplayer-optimizations/build.py
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_MP_OPT_HOST_TEST -Imods/multiplayer-optimizations/src \
  mods/multiplayer-optimizations/tests/test_mp_terrain_opt.cpp -o /tmp/test_mp_terrain_opt && /tmp/test_mp_terrain_opt
clang++ -std=c++20 -O2 -mf16c -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_MP_OPT_HOST_TEST -Imods/multiplayer-optimizations/src \
  mods/multiplayer-optimizations/tests/test_mp_cap_and_ghost.cpp -o /tmp/test_mp_cap_and_ghost && /tmp/test_mp_cap_and_ghost
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -DDT_MP_OPT_HOST_TEST -Imods/multiplayer-optimizations/src \
  mods/multiplayer-optimizations/tests/test_mp_chain_net_opt.cpp -o /tmp/test_mp_chain_net_opt && /tmp/test_mp_chain_net_opt
```

### Execute the compiled admission checks

With Wine and the MinGW C++ compiler installed, this runner loads the built
multiplayer DLL and invokes its actual `dt_mod_init` through a callback host
that verifies every requested patch and hook against an exact stock EXE.
The EXE is mapped as data; its entry point and imports are never loaded.
The runner then executes isolated copies of the stock and patched admission
instructions across 65,536 slot values, checks fourth/fifth/sixteenth-slot
agreement, and verifies disabled, unsupported-build and byte-conflict paths.

```bash
python3 mods/multiplayer-optimizations/tests/run_admission_runtime.py \
  --exe /path/to/stock/dirttown.exe \
  --out ../dirt-town-checks/mp-admission \
  --wine-prefix /path/to/owned/wine-prefix
```

Repeat `--exe` for other available supported builds. Pass `--dll` to qualify an
existing first-party release DLL instead of rebuilding current source. The
runner hashes the input EXEs, clears proxy variables for Wine, records the DLL
hash and per-case results in `result.json`, and confirms the stock files were
unchanged. Each run requires a new output directory to preserve prior evidence.
Receipts distinguish expected and completed cases and mark incomplete runs as
failed. Use a dedicated prefix with no concurrent Wine job; a timeout stops only
that prefix's Wine server.

The Staging welcome guard originally rejects the fifth slot with the same
modified-host message reported by players. The current patch widens that guard
while retaining rejection of slot zero and slots above fifteen. Public and
Legacy do not use that Staging welcome guard; the runner checks their host
admission instead. These checks qualify the installed guard and initialization
path. A live five-player Steam session, mismatched-package rejection, and
upper-slot disconnect/reuse still require separate qualification.
