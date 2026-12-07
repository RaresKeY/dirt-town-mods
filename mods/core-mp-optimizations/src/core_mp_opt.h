/* Pure C++20 logic for Dirt Town Core & Multiplayer Optimizations.
 *
 * Host-testable with zero OS/game dependencies; directly mirrors the verified
 * CoreMpOpt laws (broadcast hoist equivalence, send-rate scaling bounds,
 * connection-info polling cadence, and pre-reserved serialization sizing).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_core_mp_opt {

constexpr uint32_t kBridgeMagic = 0x31504D44u; // "DMP1"
constexpr uint32_t kBridgeVersion = 1u;
constexpr uint32_t kMaxExpandedPlayers = 16u;

// Process-local shared coordination block between core-mp-optimizations and
// sixteen-player-coop (mapped via kernel32 CreateFileMappingA keyed by PID).
struct MpBridgeState {
    uint32_t magic;
    uint32_t version;
    uint32_t core_mp_opt_active;
    uint32_t sixteen_player_active;
    uint32_t observed_peer_count;
    uint32_t reserved0;
    // Full 16-bit direct-P2P connectivity bitmasks reported per player slot 0..15.
    uint16_t peer_p2p_mask[kMaxExpandedPlayers];
    uint16_t local_p2p_mask;
    uint16_t reserved1;
};

constexpr int32_t kStockSendRateKbs = 1024;
constexpr int32_t kMinScaledSendRateKbs = 4096;
constexpr int32_t kMaxScaledSendRateKbs = 16384;
constexpr int32_t kPerPeerSendStepKbs = 512;
constexpr int32_t kDefaultTargetPeers = 8;
constexpr int32_t kTargetSendBufferBytes = 4 * 1024 * 1024; // 4 MiB

// Compute bounded Steam send rate in KB/s matching CoreMpOpt.scaled_send_rate_units:
// guaranteed >= max(stock_arg, 4096) and <= 16384 KB/s.
inline int32_t compute_scaled_send_rate_kbs(int32_t requested_kbs, uint32_t peer_count) {
    uint32_t eff_peers = peer_count;
    if (eff_peers > 48u)
        eff_peers = 48u;
    int32_t scaled = kMinScaledSendRateKbs + static_cast<int32_t>(eff_peers) * kPerPeerSendStepKbs;
    if (requested_kbs > scaled)
        scaled = requested_kbs;
    if (scaled < kMinScaledSendRateKbs)
        scaled = kMinScaledSendRateKbs;
    if (scaled > kMaxScaledSendRateKbs)
        scaled = kMaxScaledSendRateKbs;
    return scaled;
}

// Packet channel classification hoisted outside per-peer broadcast loops.
enum class LaneClass : uint8_t {
    FixedChannel0 = 0,
    FixedChannel1 = 1,
    DynamicDirectOrFallback = 2,
};

struct PacketMeta {
    uint8_t type = 0;
    LaneClass lane_class = LaneClass::FixedChannel0;
    bool queue_drop_eligible = false;
    bool is_machine_state = false;
    bool has_machine_tick = false;
    bool p2p_relayable = false;
    uint32_t rounded_machine_tick = 0;
};

inline uint32_t round_nearest_even_u32(double value) {
    if (!(value > 0.0))
        return 0u;
    if (value >= 4294967295.0)
        return 4294967295u;
    const uint32_t fl = static_cast<uint32_t>(value);
    const double frac = value - static_cast<double>(fl);
    if (frac > 0.5)
        return fl + 1u;
    if (frac < 0.5)
        return fl;
    return (fl & 1u) ? (fl + 1u) : fl;
}

inline PacketMeta classify_packet(
    const uint8_t* data,
    size_t len,
    const uint8_t* relayable_table,
    double sim_hz
) {
    PacketMeta m{};
    if (!data || len == 0)
        return m;
    const uint8_t t = data[0];
    m.type = t;

    if (t == 0x16u) {
        if (len > 10u)
            m.queue_drop_eligible = ((~data[10]) & 1u) != 0u;
    } else if (t == 0x17u || t == 0x05u) {
        m.queue_drop_eligible = true;
    } else if (static_cast<uint8_t>(t - 0x30u) < 2u) {
        m.queue_drop_eligible = true;
    }

    if (t < 0x32u) {
        const uint64_t bit = 1ull << (t & 0x3Fu);
        if ((bit & 0x193088ull) != 0ull) {
            m.lane_class = LaneClass::FixedChannel1;
        } else if ((bit & 0x3000000060820ull) != 0ull) {
            m.lane_class = LaneClass::DynamicDirectOrFallback;
        } else {
            m.lane_class = LaneClass::FixedChannel0;
        }
    } else {
        m.lane_class = LaneClass::FixedChannel0;
    }

    m.is_machine_state = (t == 0x0Bu);
    if (m.is_machine_state && len > 8u) {
        uint32_t raw_tick = 0;
        raw_tick = static_cast<uint32_t>(data[5])
                 | (static_cast<uint32_t>(data[6]) << 8)
                 | (static_cast<uint32_t>(data[7]) << 16)
                 | (static_cast<uint32_t>(data[8]) << 24);
        m.has_machine_tick = true;
        m.rounded_machine_tick = round_nearest_even_u32((static_cast<double>(raw_tick) * sim_hz) / 60.0);
    }

    const uint8_t shifted = static_cast<uint8_t>(t - 1u);
    if (shifted < 0x31u && relayable_table != nullptr) {
        m.p2p_relayable = (relayable_table[shifted] == 1u);
    }
    return m;
}

inline uint8_t resolve_peer_lane(const PacketMeta& meta, bool peer_direct_lane) {
    switch (meta.lane_class) {
    case LaneClass::FixedChannel1:
        return 1u;
    case LaneClass::DynamicDirectOrFallback:
        if (peer_direct_lane)
            return 2u;
        return meta.is_machine_state ? 1u : 0u;
    case LaneClass::FixedChannel0:
    default:
        return 0u;
    }
}

// Symmetric direct-P2P host relay suppression (matches MultiplayerCap.host_should_relay).
inline bool should_suppress_relay_16(
    bool p2p_relayable,
    uint32_t src_slot,
    uint32_t dst_slot,
    uint16_t src_mask,
    uint16_t dst_mask
) {
    if (!p2p_relayable)
        return false;
    if (src_slot >= kMaxExpandedPlayers || dst_slot >= kMaxExpandedPlayers)
        return false;
    const bool src_sees_dst = ((src_mask >> dst_slot) & 1u) != 0u;
    const bool dst_sees_src = ((dst_mask >> src_slot) & 1u) != 0u;
    return src_sees_dst && dst_sees_src;
}

// Direct-mapped Steam GetConnectionInfo cadence limiter (matches CoreMpOpt.step_poll).
constexpr uint32_t kConnInfoCadenceTicks = 60u; // ~1 Hz at 60 Hz sim tick
constexpr size_t kConnInfoCacheSize = 64u;

struct ConnInfoSlot {
    uint32_t handle;
    uint32_t phase;
    uint8_t initialized;
    uint8_t pad[3];
};

struct ConnInfoLimiter {
    ConnInfoSlot slots[kConnInfoCacheSize];
    uint64_t total_calls;
    uint64_t skipped_calls;

    void reset() {
        for (size_t i = 0; i < kConnInfoCacheSize; ++i) {
            slots[i] = {0u, 0u, 0u, {0u, 0u, 0u}};
        }
        total_calls = 0u;
        skipped_calls = 0u;
    }

    bool should_poll(uint32_t handle, bool force_now = false, uint32_t cadence = kConnInfoCadenceTicks) {
        ++total_calls;
        if (cadence <= 1u)
            return true;
        const size_t idx = (handle * 2654435761u) & (kConnInfoCacheSize - 1u);
        ConnInfoSlot& slot = slots[idx];
        const bool is_new = (slot.initialized == 0u) || (slot.handle != handle);
        if (is_new || force_now) {
            slot.handle = handle;
            slot.initialized = 1u;
            slot.phase = 1u % cadence;
            return true;
        }
        if (slot.phase == 0u) {
            slot.phase = 1u % cadence;
            return true;
        }
        slot.phase = (slot.phase + 1u < cadence) ? (slot.phase + 1u) : 0u;
        ++skipped_calls;
        return false;
    }
};

// Pre-reserved save buffer capacity estimator (clamped to [64 KiB, 128 MiB]).
inline size_t estimate_save_reserve_bytes(size_t ground_bytes, size_t machine_bytes) {
    constexpr size_t kMinReserve = 64u * 1024u;
    constexpr size_t kHeadroom = 256u * 1024u;
    constexpr size_t kMaxReserve = 128u * 1024u * 1024u;
    // Cap individual terms before adding to avoid overflow.
    const size_t g = (ground_bytes > kMaxReserve) ? kMaxReserve : ground_bytes;
    const size_t m = (machine_bytes > (kMaxReserve / 4u)) ? (kMaxReserve / 4u) : machine_bytes;
    size_t est = g + m * 4u + kHeadroom;
    if (est < kMinReserve)
        est = kMinReserve;
    if (est > kMaxReserve)
        est = kMaxReserve;
    return est;
}

// Pre-reserved packet type 8 (bed state) byte size estimator.
// Each bed header is ~112 bytes + 22 bytes per active voxel cell entry.
inline size_t estimate_bed_packet_bytes(size_t bed_count, size_t total_cells) {
    constexpr size_t kMaxPktReserve = 4u * 1024u * 1024u;
    size_t est = 16u + bed_count * 128u + total_cells * 24u;
    if (est < 256u)
        est = 256u;
    if (est > kMaxPktReserve)
        est = kMaxPktReserve;
    return est;
}

} // namespace dt_core_mp_opt
