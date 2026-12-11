#pragma once
/* Dirt Town Vehicle Framework — 16-Player Multiplayer Sync & Ownership (vf_multiplayer.h)
 *
 * Designed from day 1 for seamless coexistence with multiplayer-optimizations (16-player mod):
 *   - Supports all 16 player slots [0..15] (host = 0, remote peers = 1..15).
 *   - Per-player vehicle quota (kMaxVehiclesPerPlayer = 2) inside kMaxActiveVehicles = 32
 *     world pool guarantees EVERY ONE of the 16 players can always spawn their own vehicle!
 *   - Authoritative ownership & seat handoff with monotonic epoch + tick watermark (no ping-pong!).
 *   - Out-of-band wire opcodes 0xF3..0xF6 with "DT" magic (0x5444):
 *       * Strictly disjoint from stock Dirt Town opcodes 0x00..0x31
 *       * Strictly disjoint from multiplayer-optimizations opcodes 0xF1 (P2P mask) & 0xF2 (bed seq)
 *       * Sent directly over Peer::conn->vtable[0x10/8] (never calls BroadcastAll!)
 *       * Received by chainably hooking NetRecvDispatch CALL sites (zero hook_jump conflict!)
 */

#include "dt_vehicle_framework_api.h"
#include "vf_arrangement.h"
#include "vf_math.h"
#include "vf_paint.h"
#include "vf_skidsteer_controls.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxPlayers16 = 16u;
constexpr uint32_t kMaxVehiclesPerPlayer = 2u;
constexpr uint32_t kMaxActiveVehicles = 32u;

// Out-of-band wire extension opcodes (disjoint from stock 0x00..0x31 and mp_cap_16p 0xF1..0xF2)
constexpr uint8_t kVfOpSpawnDespawn = 0xF3u;
constexpr uint8_t kVfOpStateSync = 0xF4u;
constexpr uint8_t kVfOpOwnershipSeat = 0xF5u;
constexpr uint8_t kVfOpPaintConfig = 0xF6u;
constexpr uint8_t kVfOpSyncRequest = 0xF7u; /* Late-joiner full-state snapshot request */
constexpr uint8_t kVfOpEconomyReq = 0xF8u;  /* Non-host -> Host authoritative buy/paint request & unlock ack */
constexpr uint8_t kVfProtoVer = 4u;
constexpr uint16_t kVfProtoMagic = 0x5444u; /* "DT" */

constexpr uint8_t kVfStateFlagRunning = 0x01u;
constexpr uint8_t kVfStateFlagCabCam = 0x02u;
constexpr uint8_t kVfStateFlagFlooded = 0x04u;
constexpr uint8_t kVfStateFlagSnapshot = 0x80u; /* Host-authored late-join initial state snapshot */

constexpr uint8_t kVfOwnFlagHostAuthoritative = 0x01u;

/* Compact 16-bit operator state bitfield shared by VfStateSyncPacket (0xF4) & VfSavedVehicleRecord (VFSV v2). */
constexpr uint16_t kVfOpPackedValid = 0x8000u;

inline uint16_t pack_operator_bits(const VehicleOperatorState& op, bool winch_attached) {
    uint16_t bits = kVfOpPackedValid;
    bits |= static_cast<uint16_t>((op.tyre_pressure_idx & 0x3u) << 0u);
    bits |= static_cast<uint16_t>((op.light_mode & 0x3u) << 2u);
    bits |= static_cast<uint16_t>((op.wiper_mode & 0x3u) << 4u);
    bits |= static_cast<uint16_t>((op.lap_bar_up_target ? 1u : 0u) << 6u);
    bits |= static_cast<uint16_t>((op.door_open_target ? 1u : 0u) << 7u);
    bits |= static_cast<uint16_t>((op.boom_float ? 1u : 0u) << 8u);
    bits |= static_cast<uint16_t>((op.auto_level ? 1u : 0u) << 9u);
    bits |= static_cast<uint16_t>((op.speed_range_idx & 0x3u) << 10u);
    bits |= static_cast<uint16_t>((winch_attached ? 1u : 0u) << 12u);
    bits |= static_cast<uint16_t>((op.roof_lightbar_on ? 1u : 0u) << 13u);
    bits |= static_cast<uint16_t>((op.grade_follow ? 1u : 0u) << 14u);
    return bits;
}

inline bool unpack_operator_bits(uint16_t bits, VehicleOperatorState& op, bool* out_winch_attached = nullptr) {
    if ((bits & kVfOpPackedValid) == 0u) return false;
    const uint8_t tp = static_cast<uint8_t>((bits >> 0u) & 0x3u);
    const uint8_t lm = static_cast<uint8_t>((bits >> 2u) & 0x3u);
    const uint8_t wm = static_cast<uint8_t>((bits >> 4u) & 0x3u);
    const uint8_t sr = static_cast<uint8_t>((bits >> 10u) & 0x3u);
    op.tyre_pressure_idx = (tp < 3u) ? tp : 0u;
    op.light_mode        = (lm < 3u) ? lm : 1u;
    op.wiper_mode        = (wm < 3u) ? wm : 0u;
    op.lap_bar_up_target = ((bits >> 6u) & 1u) ? 1u : 0u;
    op.door_open_target  = ((bits >> 7u) & 1u) ? 1u : 0u;
    op.boom_float        = ((bits >> 8u) & 1u) ? 1u : 0u;
    op.auto_level        = ((bits >> 9u) & 1u) ? 1u : 0u;
    op.speed_range_idx   = (sr < 3u) ? sr : 1u;
    op.roof_lightbar_on  = ((bits >> 13u) & 1u) ? 1u : 0u;
    op.grade_follow      = ((bits >> 14u) & 1u) ? 1u : 0u;
    if (out_winch_attached) *out_winch_attached = (((bits >> 12u) & 1u) != 0u);
    return true;
}

enum VfEconomyAction : uint8_t {
    kVfEconBuyBlueprint = 1u,
    kVfEconBuyPaint = 2u,
    kVfEconBuyAttachment = 3u, /* Non-host -> Host authoritative attachment purchase */
    kVfEconAckUnlock = 4u,     /* Host -> client confirmation of unlocked blueprint or attachment ownership */
};

enum VfSyncAuxKind : uint8_t {
    kVfSyncAuxNone     = 0u,
    kVfSyncAuxBaja     = 1u, /* Wheeled/winch: wheel_comp[4] + winch target/len */
    kVfSyncAuxSkid     = 2u, /* Skid-steer/loader: wheel_comp[4] + bucket_load + cab cmds + dig_load */
    kVfSyncAuxTx240    = 3u, /* Trencher: act[4] conveyor_shift + cab_elev + tx_flags + cut_load + depth */
    kVfSyncAuxExternal = 4u, /* External plugin (QH-400): ang_vel + ext_fuel + ext_flags */
};

constexpr uint8_t kVfAuxFlagSfxHiMask   = 0x03u; /* Bits 0..1 carry VfSfxEventBits bits 16..17 */
constexpr uint8_t kVfAuxFlagHydRelief   = 0x04u; /* Hydraulic relief stall active */
constexpr uint8_t kVfAuxFlagGrounded    = 0x08u; /* Vehicle grounded on surface */
constexpr uint8_t kVfAuxFlagBraking     = 0x10u; /* Service brake or handbrake active */

/* TX240 packed tx_flags_u8 bitfield (replicated in VfStateSyncPacket::aux.tx240). */
constexpr uint8_t kVfTxFlagCrumberStowed  = 0x01u;
constexpr uint8_t kVfTxFlagDepthHold      = 0x02u;
constexpr uint8_t kVfTxFlagChainModeShift = 2u;    /* 2 bits: 0=Off, 1=Cut, 2=Reverse */
constexpr uint8_t kVfTxFlagConvDirShift   = 4u;    /* 2 bits: 0=Off, 1=Left (+1), 2=Right (-1) */
constexpr uint8_t kVfTxFlagSawingRock     = 0x40u;
constexpr uint8_t kVfTxFlagCabElevTarget  = 0x80u;

/* External plugin (QH-400) packed flags shared by VfStateSyncPacket & VFSV v3 persistence. */
constexpr uint8_t kVfExtFlagDoorsOpen     = 0x01u;
constexpr uint8_t kVfExtFlagLandingLights = 0x02u;
constexpr uint8_t kVfExtFlagWipersOn      = 0x04u;
constexpr uint8_t kVfExtFlagCrashed       = 0x08u;
constexpr uint8_t kVfExtFlagValid         = 0x80u; /* Set in wire ext_flags_u8 when ext state is populated */

inline uint8_t pack_unit_u8(float f) {
    const float c = clampf(isfinite_f(f) ? f : 0.0f, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
}

inline float unpack_unit_u8(uint8_t b) {
    return static_cast<float>(b) * (1.0f / 255.0f);
}

inline int8_t pack_signed_i8(float f) {
    const float c = clampf(isfinite_f(f) ? f : 0.0f, -1.0f, 1.0f) * 127.0f;
    return static_cast<int8_t>(c >= 0.0f ? (c + 0.5f) : (c - 0.5f));
}

inline float unpack_signed_i8(int8_t b) {
    return clampf(static_cast<float>(b) * (1.0f / 127.0f), -1.0f, 1.0f);
}

inline int16_t pack_scaled_i16(float f, float scale, float min_v, float max_v) {
    const float c = clampf(isfinite_f(f) ? f : 0.0f, min_v, max_v) * scale;
    const float clamped = clampf(c, -32767.0f, 32767.0f);
    return static_cast<int16_t>(clamped >= 0.0f ? (clamped + 0.5f) : (clamped - 0.5f));
}

inline uint16_t pack_scaled_u16(float f, float scale, float max_v) {
    const float c = clampf(isfinite_f(f) ? f : 0.0f, 0.0f, max_v) * scale;
    const float clamped = clampf(c, 0.0f, 65535.0f);
    return static_cast<uint16_t>(clamped + 0.5f);
}

inline uint8_t pack_tx240_flags_u8(
    bool crumber_stowed, bool depth_hold, uint8_t chain_mode, int8_t conveyor_dir,
    bool sawing_rock, bool cab_elev_target
) {
    const uint8_t cm = (chain_mode <= 2u) ? chain_mode : 0u;
    const uint8_t cd = (conveyor_dir > 0) ? 1u : ((conveyor_dir < 0) ? 2u : 0u);
    uint8_t bits = 0u;
    if (crumber_stowed)  bits |= kVfTxFlagCrumberStowed;
    if (depth_hold)      bits |= kVfTxFlagDepthHold;
    bits |= static_cast<uint8_t>((cm & 0x3u) << kVfTxFlagChainModeShift);
    bits |= static_cast<uint8_t>((cd & 0x3u) << kVfTxFlagConvDirShift);
    if (sawing_rock)     bits |= kVfTxFlagSawingRock;
    if (cab_elev_target) bits |= kVfTxFlagCabElevTarget;
    return bits;
}

inline void unpack_tx240_flags_u8(
    uint8_t bits,
    uint8_t& out_crumber_stowed, uint8_t& out_depth_hold,
    uint8_t& out_chain_mode, int8_t& out_conveyor_dir,
    uint8_t& out_sawing_rock, uint8_t& out_cab_elev_target
) {
    out_crumber_stowed  = ((bits & kVfTxFlagCrumberStowed) != 0u) ? 1u : 0u;
    out_depth_hold      = ((bits & kVfTxFlagDepthHold) != 0u) ? 1u : 0u;
    const uint8_t cm    = static_cast<uint8_t>((bits >> kVfTxFlagChainModeShift) & 0x3u);
    out_chain_mode      = (cm <= 2u) ? cm : 0u;
    const uint8_t cd    = static_cast<uint8_t>((bits >> kVfTxFlagConvDirShift) & 0x3u);
    out_conveyor_dir    = (cd == 1u) ? 1 : ((cd == 2u) ? -1 : 0);
    out_sawing_rock     = ((bits & kVfTxFlagSawingRock) != 0u) ? 1u : 0u;
    out_cab_elev_target = ((bits & kVfTxFlagCabElevTarget) != 0u) ? 1u : 0u;
}

enum class OwnershipApplyResult : uint8_t {
    Rejected = 0u,
    Applied = 1u,
    HostNeedsCanonicalBroadcast = 2u,
};

inline bool is_valid_player_slot(int32_t slot) {
    return slot >= 0 && static_cast<uint32_t>(slot) < kMaxPlayers16;
}

inline bool is_vf_ext_opcode(uint8_t op) {
    return op >= kVfOpSpawnDespawn && op <= kVfOpEconomyReq;
}

/* Creator-namespaced instance UID: top 4 bits = creator_slot (0..15), bottom 28 bits = seq >= 1.
 * Guarantees zero cross-peer UID collisions on concurrent spawns (Bend law Vf.uid_disjoint_across_peers). */
inline uint32_t make_instance_uid(int32_t creator_slot, uint32_t seq) {
    const uint32_t slot_bits = static_cast<uint32_t>(is_valid_player_slot(creator_slot) ? creator_slot : 0) & 0xFu;
    uint32_t low = seq & 0x0FFFFFFFu;
    if (low == 0u) low = 1u;
    return (slot_bits << 28) | low;
}

inline int32_t uid_creator_slot(uint32_t uid) {
    return static_cast<int32_t>((uid >> 28) & 0xFu);
}

/* Authoritative ownership + multi-seat lease record (matches Bend laws Vf.ownership_* & Vf.multiseat_*). */
struct VehicleAuthority {
    int32_t owner_slot;                           /* 0..15 permanent/spawn owner */
    int32_t driver_slot;                          /* Mirror of seat_occupants[0]: -1 unoccupied, else 0..15 */
    int32_t seat_occupants[kMaxSeatsPerVehicle];  /* seat 0 = driver/pilot, seats 1..3 = passengers */
    uint32_t epoch;                               /* Incremented on every ownership/seat handoff */
    uint32_t last_sync_tick;                      /* Monotonic per-epoch watermark (reset to 0 on epoch bump!) */

    void init(int32_t owner) {
        owner_slot = is_valid_player_slot(owner) ? owner : 0;
        driver_slot = -1;
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) seat_occupants[i] = -1;
        epoch = 1u;
        last_sync_tick = 0u;
    }

    int32_t find_player_seat(int32_t player_slot) const {
        if (!is_valid_player_slot(player_slot)) return -1;
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) {
            if (seat_occupants[i] == player_slot) return static_cast<int32_t>(i);
        }
        return -1;
    }

    bool has_occupants() const {
        for (int32_t player : seat_occupants) {
            if (player >= 0) return true;
        }
        return false;
    }

    /* Single active physics authority: driver (seat 0) if seated, else owner (never dual host+owner!). */
    int32_t active_controller() const {
        return (driver_slot >= 0) ? driver_slot : owner_slot;
    }

    /* Board vehicle into preferred_seat (or first available seat 0..seat_cap-1).
     * Enforces seat exclusivity: no seat double-booked, no player in two seats.
     * Returns assigned seat index (0..3) or -1 on failure. */
    int32_t try_enter_seat(int32_t player_slot, uint32_t seat_cap = 1u, int32_t preferred_seat = -1) {
        if (!is_valid_player_slot(player_slot)) return -1;
        if (seat_cap == 0u) seat_cap = 1u;
        if (seat_cap > kMaxSeatsPerVehicle) seat_cap = kMaxSeatsPerVehicle;

        const int32_t existing = find_player_seat(player_slot);
        if (existing >= 0) {
            if (preferred_seat < 0 || preferred_seat == existing) return existing;
            if (static_cast<uint32_t>(preferred_seat) >= seat_cap) return -1;
            if (seat_occupants[preferred_seat] >= 0) return -1;
            seat_occupants[existing] = -1;
            seat_occupants[preferred_seat] = player_slot;
            driver_slot = seat_occupants[0];
            ++epoch;
            last_sync_tick = 0u;
            return preferred_seat;
        }

        int32_t target = -1;
        if (preferred_seat >= 0) {
            if (static_cast<uint32_t>(preferred_seat) >= seat_cap) return -1;
            if (seat_occupants[preferred_seat] >= 0) return -1;
            target = preferred_seat;
        } else {
            for (uint32_t i = 0; i < seat_cap; ++i) {
                if (seat_occupants[i] < 0) { target = static_cast<int32_t>(i); break; }
            }
        }
        if (target < 0) return -1;
        seat_occupants[target] = player_slot;
        driver_slot = seat_occupants[0];
        ++epoch;
        last_sync_tick = 0u; // Reset tick watermark so new driver's sim_tick is never starved!
        return target;
    }

    bool try_exit_seat(int32_t player_slot) {
        const int32_t s = find_player_seat(player_slot);
        if (s < 0) return false;
        seat_occupants[s] = -1;
        driver_slot = seat_occupants[0];
        ++epoch;
        last_sync_tick = 0u;
        return true;
    }

    bool transfer_owner(int32_t new_owner, uint32_t expected_epoch) {
        if (!is_valid_player_slot(new_owner)) return false;
        if (expected_epoch != epoch) return false;
        owner_slot = new_owner;
        ++epoch;
        last_sync_tick = 0u;
        return true;
    }

    /* Validate incoming remote 0xF4 state packet against strict single active controller, epoch, and tick.
     * Supports Host-relayed controller packets (transport_sender == 0, pkt_sender == active_controller)
     * and Host-authored late-join snapshots (kVfStateFlagSnapshot when last_sync_tick == 0). */
    bool accept_remote_state(int32_t transport_sender, int32_t pkt_sender,
                             uint32_t pkt_epoch, uint32_t pkt_tick, bool is_snapshot = false) {
        if (!is_valid_player_slot(transport_sender)) return false;
        const int32_t effective_sender =
            (transport_sender == 0 && is_valid_player_slot(pkt_sender)) ? pkt_sender : transport_sender;
        if (effective_sender != active_controller()) return false;
        if (pkt_epoch < epoch) return false;
        if (is_snapshot && transport_sender == 0 && pkt_epoch == epoch && last_sync_tick == 0u) {
            last_sync_tick = pkt_tick;
            return true;
        }
        if (pkt_epoch == epoch && pkt_tick <= last_sync_tick) return false;
        epoch = pkt_epoch;
        last_sync_tick = pkt_tick;
        return true;
    }

    bool accept_remote_state(int32_t sender_slot, uint32_t pkt_epoch, uint32_t pkt_tick) {
        return accept_remote_state(sender_slot, sender_slot, pkt_epoch, pkt_tick, false);
    }

    /* Validate and apply an incoming 0xF5 ownership/seat packet with idempotent relay handling,
     * Host canonical conflict serialization (disjoint seat merge + lower-slot tie-break across
     * all seats 0..seat_cap-1), and strict non-host sender authorization. */
    OwnershipApplyResult apply_remote_ownership_v3(
        int32_t transport_sender,
        int32_t origin_slot,
        uint8_t pkt_flags,
        uint32_t pkt_epoch,
        int32_t pkt_owner,
        const int8_t pkt_seats[kMaxSeatsPerVehicle],
        uint32_t seat_cap,
        bool local_is_host
    ) {
        if (!is_valid_player_slot(transport_sender) || !is_valid_player_slot(pkt_owner))
            return OwnershipApplyResult::Rejected;
        if (seat_cap == 0u) seat_cap = 1u;
        if (seat_cap > kMaxSeatsPerVehicle) seat_cap = kMaxSeatsPerVehicle;

        uint16_t seen_players = 0u;
        int32_t next_seats[kMaxSeatsPerVehicle];
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) {
            if (i >= seat_cap) {
                next_seats[i] = -1;
                continue;
            }
            const int32_t p = static_cast<int32_t>(pkt_seats[i]);
            if (p < -1 || p >= static_cast<int32_t>(kMaxPlayers16))
                return OwnershipApplyResult::Rejected;
            if (p >= 0) {
                const uint16_t bit = static_cast<uint16_t>(1u << p);
                if ((seen_players & bit) != 0u) return OwnershipApplyResult::Rejected;
                seen_players |= bit;
            }
            next_seats[i] = p;
        }

        // Idempotent no-op: identical (epoch, owner, seats) never resets last_sync_tick or re-relays!
        bool identical = (pkt_epoch == epoch && pkt_owner == owner_slot);
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle && identical; ++i) {
            if (next_seats[i] != seat_occupants[i]) identical = false;
        }
        if (identical) return OwnershipApplyResult::Rejected;
        if (pkt_epoch < epoch) return OwnershipApplyResult::Rejected;

        const bool from_host_auth = (transport_sender == 0) && ((pkt_flags & kVfOwnFlagHostAuthoritative) != 0u);
        if (from_host_auth && !local_is_host) {
            owner_slot = pkt_owner;
            for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) seat_occupants[i] = next_seats[i];
            driver_slot = seat_occupants[0];
            epoch = pkt_epoch;
            last_sync_tick = 0u;
            return OwnershipApplyResult::Applied;
        }

        const int32_t actor = (transport_sender == 0 && is_valid_player_slot(origin_slot))
            ? origin_slot : transport_sender;

        // Host canonical serialization on equal-epoch concurrent seat requests from non-host peers:
        // merges disjoint seat entries, breaks same-seat races by lower slot, and bumps epoch so ALL
        // peers (including the sender & prior occupant) converge identically with zero split-brain.
        if (local_is_host && transport_sender != 0 && pkt_epoch == epoch) {
            if (pkt_owner != owner_slot && transport_sender != owner_slot)
                return OwnershipApplyResult::Rejected;
            int32_t req_seat = -1;
            for (uint32_t i = 0; i < seat_cap; ++i) {
                if (next_seats[i] == transport_sender) { req_seat = static_cast<int32_t>(i); break; }
            }
            const int32_t cur_seat = find_player_seat(transport_sender);
            bool mutated = false;
            if (pkt_owner != owner_slot && transport_sender == owner_slot) {
                owner_slot = pkt_owner;
                mutated = true;
            }
            if (req_seat < 0 && cur_seat >= 0) {
                // Concurrent self-exit
                seat_occupants[cur_seat] = -1;
                mutated = true;
            } else if (req_seat >= 0 && req_seat != cur_seat) {
                const int32_t incumbent = seat_occupants[req_seat];
                if (incumbent < 0 || transport_sender < incumbent) {
                    if (cur_seat >= 0) seat_occupants[cur_seat] = -1;
                    seat_occupants[req_seat] = transport_sender;
                    mutated = true;
                }
            }
            if (!mutated) return OwnershipApplyResult::Rejected;
            driver_slot = seat_occupants[0];
            ++epoch; // Bump epoch strictly above conflicting equal-epoch peers!
            last_sync_tick = 0u;
            return OwnershipApplyResult::HostNeedsCanonicalBroadcast;
        }

        // Non-host sender authorization (for higher-epoch or direct P2P packets)
        if (transport_sender != 0) {
            if (pkt_owner != owner_slot && actor != owner_slot) return OwnershipApplyResult::Rejected;
            for (uint32_t i = 0; i < seat_cap; ++i) {
                const int32_t cur_p = seat_occupants[i];
                const int32_t new_p = next_seats[i];
                if (cur_p == new_p) continue;
                const bool self_enter = (cur_p < 0 && new_p == actor);
                const bool self_exit = (cur_p == actor && new_p < 0);
                const bool equal_epoch_tiebreak =
                    (pkt_epoch == epoch && cur_p >= 0 && new_p == actor && actor < cur_p);
                if (!self_enter && !self_exit && !equal_epoch_tiebreak)
                    return OwnershipApplyResult::Rejected;
            }
        }

        if (pkt_epoch == epoch && transport_sender != 0) {
            // Generalized deterministic equal-epoch tie-break across ALL seats 0..seat_cap-1:
            // first differing seat wins if occupied beats empty or lower player slot beats higher.
            bool wins_tie = false;
            for (uint32_t i = 0; i < seat_cap; ++i) {
                if (next_seats[i] == seat_occupants[i]) continue;
                wins_tie = (next_seats[i] >= 0)
                    && (seat_occupants[i] < 0 || next_seats[i] < seat_occupants[i]);
                break;
            }
            if (!wins_tie) return OwnershipApplyResult::Rejected;
        }

        owner_slot = pkt_owner;
        for (uint32_t i = 0; i < kMaxSeatsPerVehicle; ++i) seat_occupants[i] = next_seats[i];
        driver_slot = seat_occupants[0];
        epoch = pkt_epoch;
        last_sync_tick = 0u;
        return OwnershipApplyResult::Applied;
    }

    bool apply_remote_ownership(int32_t sender_slot, uint32_t pkt_epoch, int32_t pkt_owner,
                                const int8_t pkt_seats[kMaxSeatsPerVehicle], uint32_t seat_cap) {
        const uint8_t flags = (sender_slot == 0) ? kVfOwnFlagHostAuthoritative : 0u;
        return apply_remote_ownership_v3(
            sender_slot, sender_slot, flags, pkt_epoch, pkt_owner, pkt_seats, seat_cap, false
        ) != OwnershipApplyResult::Rejected;
    }
};

// ============================================================================
// Wire Packet Layouts (packed, fixed-size, freestanding)
// ============================================================================
#pragma pack(push, 1)

struct VfPacketHeader {
    uint8_t opcode;
    uint8_t version;
    uint16_t magic;
};

struct VfSpawnPacket {
    VfPacketHeader hdr;
    uint32_t instance_uid;
    uint32_t blueprint_hash;
    int32_t owner_slot;
    uint8_t is_spawn;               /* 1 = spawn/update, 0 = despawn */
    uint8_t undercarriage_source;   /* 0 = stock reuse, 1 = custom mesh */
    uint8_t module_mask;
    uint8_t paint_count;
    uint8_t stock_donor_id;         /* 0 = blueprint default, 1..6 = dozer/excavator/bandvagn/truck/medium_loader/hauler */
    uint8_t adopted_from_disconnect;/* 1 = quota-exempt orphan adopted by Host on peer disconnect */
    uint16_t config_seq;            /* Monotonic config sequence to reject stale out-of-order relays */
    double pos[3];
    float yaw;
    uint8_t paint_rgb8[kMaxPaintAreas][3];
};

struct VfStateSyncAuxBaja {
    uint8_t wheel_comp_u8[4];         /* [0..255] -> normalized suspension compression [0..1] */
    int16_t winch_target_rel_i16[3];  /* cm relative to vehicle pos (+/-320 m range) */
    uint16_t winch_len_u16;           /* cm taut cable length (0 = detached) */
};

struct VfStateSyncAuxSkid {
    uint8_t wheel_comp_u8[4];         /* [0..255] -> normalized suspension compression [0..1] */
    uint8_t bucket_load_u8;           /* [0..255] -> [0..1] bucket fill fraction */
    int8_t steer_cmd_i8;              /* [-127..+127] -> [-1..+1] steer command */
    int8_t boom_cmd_i8;               /* [-127..+127] -> [-1..+1] boom command */
    int8_t bucket_cmd_i8;             /* [-127..+127] -> [-1..+1] bucket tilt command */
    uint8_t dig_load_u8;              /* [0..255] -> [0..1] cutting-edge scrape load */
    uint8_t pad[3];
};

struct VfStateSyncAuxTx240 {
    int16_t conveyor_shift_i16;       /* mm actuator_val[4] conveyor lateral shift */
    uint8_t cab_elev_u8;              /* [0..255] -> [0..1.0 m] cab elevation */
    uint8_t tx_flags_u8;              /* kVfTxFlag*: crumber|depth_hold|chain|conv|rock|cab_target */
    uint8_t cut_load_u8;              /* [0..255] -> [0..1.0] rock-chain cut load */
    uint8_t trench_depth_u8;          /* [0..255] -> [0..2.55 m] live trench depth */
    int8_t steer_cmd_i8;              /* [-127..+127] -> [-1..+1] steer command */
    int8_t boom_cmd_i8;               /* [-127..+127] -> [-1..+1] boom command */
    int8_t conv_shift_cmd_i8;         /* [-127..+127] -> [-1..+1] conveyor shift command */
    uint8_t pad[3];
};

struct VfStateSyncAuxExt {
    int16_t ang_vel_i16[3];           /* millirad/s angular velocity (+/-32.7 rad/s) */
    uint8_t ext_fuel_u8;              /* [0..255] -> [0..100%] external fuel */
    uint8_t ext_flags_u8;             /* kVfExtFlag*: doors|landing_lights|wipers|crashed | bit7=valid */
    uint8_t pad[4];
};

union VfStateSyncAuxPayload {
    uint8_t raw[12];
    VfStateSyncAuxBaja baja;
    VfStateSyncAuxSkid skid;
    VfStateSyncAuxTx240 tx240;
    VfStateSyncAuxExt ext;
};

struct VfStateSyncPacket {
    VfPacketHeader hdr;
    uint32_t instance_uid;
    uint32_t epoch;
    uint32_t sim_tick;
    int32_t sender_slot;            /* Authoritative controller slot (preserved across Host relay & snapshots) */
    double pos[3];
    float quat[4];
    float vel[3];
    float rpm;
    float throttle;
    float steer_rad;
    float wheel_speed_l;
    float wheel_speed_r;
    float actuators[4];
    uint8_t gear;
    uint8_t flags;                  /* bit0=running, bit1=cab_cam, bit2=flooded, bit7=Host snapshot */
    uint16_t op_packed_bits;        /* Packed VehicleOperatorState + winch state (kVfOpPackedValid bit15) */
    uint16_t sfx_oneshot_mask;      /* Edge-triggered VfSfxEventBits [0..15] for remote 3D SFX playback */
    uint8_t aux_kind;               /* VfSyncAuxKind (0..4) */
    uint8_t aux_flags;              /* kVfAuxFlag*: sfx_hi[16..17] | hyd_relief | grounded | braking */
    VfStateSyncAuxPayload aux;      /* 12-byte vehicle-class auxiliary telemetry payload */
};

struct VfOwnershipPacket {
    VfPacketHeader hdr;
    uint32_t instance_uid;
    uint32_t epoch;
    int32_t owner_slot;
    int8_t origin_slot;             /* Originating player slot (0..15) */
    uint8_t flags;                  /* bit0 = kVfOwnFlagHostAuthoritative */
    uint8_t pad[2];
    int8_t seat_occupants[kMaxSeatsPerVehicle];
};

struct VfPaintPacket {
    VfPacketHeader hdr;
    uint32_t instance_uid;
    int32_t requester_slot;
    uint8_t area_idx;
    uint8_t r8;
    uint8_t g8;
    uint8_t b8;
};

struct VfSyncRequestPacket {
    VfPacketHeader hdr;
    int32_t requester_slot;
};

struct VfEconomyReqPacket {
    VfPacketHeader hdr;
    uint8_t action;          /* VfEconomyAction */
    uint8_t area_idx;        /* Paint area index (kVfEconBuyPaint) */
    uint8_t rgb8[3];         /* Paint target RGB8 (kVfEconBuyPaint) */
    uint8_t is_custom_color; /* 1=custom RGB (200 cr), 0=swatch (300 cr) */
    uint16_t pad;
    int32_t player_slot;     /* Requester/owner player slot 0..15 */
    uint32_t target_id;      /* blueprint_hash (BuyBlueprint/AckUnlock) or instance_uid (BuyPaint) */
};

#pragma pack(pop)

static_assert(sizeof(VfPacketHeader) == 4);
static_assert(sizeof(VfSpawnPacket) <= 96);
static_assert(sizeof(VfStateSyncAuxPayload) == 12);
static_assert(sizeof(VfStateSyncPacket) == 128);
static_assert(sizeof(VfStateSyncPacket) <= 128);
static_assert(sizeof(VfOwnershipPacket) == 24);
static_assert(sizeof(VfPaintPacket) == 16);
static_assert(sizeof(VfSyncRequestPacket) == 8);
static_assert(sizeof(VfEconomyReqPacket) == 20);

inline bool validate_vf_header(const uint8_t* data, size_t len, uint8_t expected_op, size_t expected_size) {
    if (!data || len != expected_size) return false;
    VfPacketHeader h{};
    __builtin_memcpy(&h, data, sizeof(h));
    return h.opcode == expected_op && h.version == kVfProtoVer && h.magic == kVfProtoMagic;
}

inline uint8_t float_to_u8_color(float f) {
    return static_cast<uint8_t>(clampf(f, 0.0f, 1.0f) * 255.0f + 0.5f);
}

inline float u8_to_float_color(uint8_t b) {
    return static_cast<float>(b) / 255.0f;
}

} // namespace dt_vf
