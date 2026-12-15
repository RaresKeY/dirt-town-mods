/* Pure C++20 logic for Dirt Town Multiplayer Ghost, Machine-State, and Transport
 * Optimizations (multiplayer_optimizations.dll).
 *
 * Host-testable with zero OS/game dependencies. Covers:
 *   - Steam send-rate and send-buffer ceiling scaling (4,096..16,384 KB/s, 4 MiB)
 *   - 1 Hz Steam GetConnectionInfo cadence limiter + per-handle/per-slot outbound queue cache
 *   - Hoisted broadcast & host-relay classification (0x0B ghost batch naming fixed)
 *   - 16-bit symmetric direct-P2P host-relay suppression
 *   - Priority packet shedding (sheds only 0x0B ghosts at >= 48 KiB total / >= 24 KiB reliable;
 *     never sheds critical state/terrain/extension packets)
 *   - Adaptive ghost backoff (peer-count floor 1..4, ceiling 8) & adaptive ghost packet budget
 *   - Zero-alloc stack-SoA 0x0B ghost grain serializer (28 B header + 2+8*N AoS->SoA transpose)
 *   - Bit-exact f32<->f16 (software + optional F16C hardware) & single-pass cached-F16 0x05
 *     machine-state serializer
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mp_shared_state.h"

namespace dt_mp_opt {

constexpr int32_t kStockSendRateKbs = 1024;
constexpr int32_t kMinFloorSendRateKbs = 256;
constexpr int32_t kMaxFloorSendRateKbs = 512;
constexpr int32_t kMinScaledSendRateKbs = 4096;
constexpr int32_t kMaxScaledSendRateKbs = 16384;
constexpr int32_t kPerPeerSendStepKbs = 512;
constexpr uint32_t kDefaultTargetPeers = 15u;
constexpr int32_t kSteamCfgSendBufferSize = 9;
constexpr int32_t kMinSteamSendBufferBytes = 4 * 1024 * 1024; // 4 MiB floor (never shrinks stock 128 MiB)

struct SteamSendRateBounds {
    int32_t min_kbs;
    int32_t max_kbs;
};

// Floor-clamp Steam SendBufferSize to >= 4 MiB without ever shrinking larger buffers (e.g. stock 128 MiB).
inline int32_t clamp_steam_send_buffer_bytes(int32_t current_bytes) {
    return (current_bytes < kMinSteamSendBufferBytes) ? kMinSteamSendBufferBytes : current_bytes;
}

// Compute bounded Steam send rate ceiling in KB/s: >= max(requested, 4096) and <= 16384 KB/s.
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

// Compute asymmetric SendRateMin / SendRateMax bounds so Valve's TFRC congestion control stays active
// (setting SendRateMin == SendRateMax disables TFRC and stalls residential uplinks / SDR relays).
inline SteamSendRateBounds compute_steam_send_rate_bounds(int32_t requested_kbs, uint32_t peer_count) {
    int32_t min_kbs = requested_kbs;
    if (min_kbs < kMinFloorSendRateKbs)
        min_kbs = kMinFloorSendRateKbs;
    if (min_kbs > kMaxFloorSendRateKbs)
        min_kbs = kMaxFloorSendRateKbs;
    const int32_t max_kbs = compute_scaled_send_rate_kbs(requested_kbs, peer_count);
    return {min_kbs, max_kbs};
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
    bool is_ghost_batch = false;
    bool has_ghost_tick = false;
    bool p2p_relayable = false;
    uint32_t rounded_ghost_tick = 0;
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
    double sim_hz,
    uint8_t relay_table_size = 0x31u
) {
    PacketMeta m{};
    if (!data || len == 0u)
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

    // Wire opcode 0x0B is a loose-grain ghost batch; bytes 5..8 carry raw_tick.
    m.is_ghost_batch = (t == 0x0Bu);
    if (m.is_ghost_batch && len > 8u) {
        const uint32_t raw_tick = static_cast<uint32_t>(data[5])
                                | (static_cast<uint32_t>(data[6]) << 8)
                                | (static_cast<uint32_t>(data[7]) << 16)
                                | (static_cast<uint32_t>(data[8]) << 24);
        m.has_ghost_tick = true;
        m.rounded_ghost_tick = round_nearest_even_u32((static_cast<double>(raw_tick) * sim_hz) / 60.0);
    }

    const uint8_t shifted = static_cast<uint8_t>(t - 1u);
    if (shifted < relay_table_size && relayable_table != nullptr)
        m.p2p_relayable = (relayable_table[shifted] == 1u);
    return m;
}

inline uint8_t resolve_peer_lane(const PacketMeta& meta, bool peer_direct_lane) {
    switch (meta.lane_class) {
    case LaneClass::FixedChannel1:
        return 1u;
    case LaneClass::DynamicDirectOrFallback:
        if (peer_direct_lane)
            return 2u;
        return meta.is_ghost_batch ? 1u : 0u;
    case LaneClass::FixedChannel0:
    default:
        return 0u;
    }
}

// Symmetric 16-bit direct-P2P host relay suppression.
inline bool should_suppress_relay_16(
    bool p2p_relayable,
    uint32_t src_slot,
    uint32_t dst_slot,
    uint16_t src_mask,
    uint16_t dst_mask
) {
    if (!p2p_relayable)
        return false;
    if (src_slot >= kMaxPlayers || dst_slot >= kMaxPlayers || src_slot == dst_slot)
        return false;
    const bool src_sees_dst = ((src_mask >> dst_slot) & 1u) != 0u;
    const bool dst_sees_src = ((dst_mask >> src_slot) & 1u) != 0u;
    return src_sees_dst && dst_sees_src;
}

// Priority shedding: drop ONLY visual-only 0x0B ghost batches when peer outbound queue is congested.
// Critical packets (0x05, 0x07, 0x08, 0x28, 0x30, 0x31, 0xF1, 0xF2, etc.) are NEVER shed.
constexpr uint32_t kGhostShedTotalQueuedBytes = 48u * 1024u;    // 48 KiB
constexpr uint32_t kGhostShedReliableQueuedBytes = 24u * 1024u; // 24 KiB

inline uint32_t effective_peer_queued_bytes(uint32_t sampled_queued, uint32_t tick_tx_bytes) {
    const uint64_t sum = static_cast<uint64_t>(sampled_queued) + static_cast<uint64_t>(tick_tx_bytes);
    return (sum > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(sum);
}

inline void record_peer_tick_tx(MpSharedState& st, uint32_t peer_slot, uint8_t lane, size_t pkt_len) {
    if (peer_slot >= kMaxPlayers || pkt_len == 0u)
        return;
    const uint32_t add = (pkt_len > 0xFFFFFFFFu) ? 0xFFFFFFFFu : static_cast<uint32_t>(pkt_len);
    st.peer_tick_tx_bytes[peer_slot] = effective_peer_queued_bytes(st.peer_tick_tx_bytes[peer_slot], add);
    if (lane != 2u) {
        st.peer_tick_tx_reliable_bytes[peer_slot] =
            effective_peer_queued_bytes(st.peer_tick_tx_reliable_bytes[peer_slot], add);
    }
}

inline bool should_shed_packet(uint8_t pkt_type, uint32_t queued_bytes, uint32_t reliable_queued_bytes) {
    if (pkt_type != 0x0Bu)
        return false;
    return (queued_bytes >= kGhostShedTotalQueuedBytes) ||
           (reliable_queued_bytes >= kGhostShedReliableQueuedBytes);
}

// Adaptive ghost backoff (matches peer-count floor 1..4, ceiling 8, lag/queue thresholds).
constexpr int32_t kMaxGhostBackoff = 8;
constexpr int32_t kGhostEscalateLagMs = 45;
constexpr int32_t kGhostRelaxLagMs = 20;
constexpr uint32_t kGhostEscalateQueuedBytes = 32u * 1024u; // 32 KiB
constexpr uint32_t kGhostRelaxQueuedBytes = 8u * 1024u;     // 8 KiB

inline int32_t min_ghost_backoff(uint32_t peer_count) {
    if (peer_count <= 4u)
        return 1;
    if (peer_count <= 8u)
        return 2;
    if (peer_count <= 12u)
        return 3;
    return 4;
}

inline int32_t next_ghost_backoff(
    int32_t cur_backoff,
    uint32_t peer_count,
    int32_t lag_ms,
    uint32_t queued_bytes
) {
    const int32_t floor_b = min_ghost_backoff(peer_count);
    int32_t cur = cur_backoff;
    if (cur < 1)
        cur = floor_b;
    if (cur > kMaxGhostBackoff)
        cur = kMaxGhostBackoff;
    int32_t next = cur;
    if (lag_ms >= kGhostEscalateLagMs || queued_bytes >= kGhostEscalateQueuedBytes) {
        next = cur * 2;
    } else if (lag_ms <= kGhostRelaxLagMs && queued_bytes <= kGhostRelaxQueuedBytes) {
        next = cur / 2;
    }
    if (next < floor_b)
        next = floor_b;
    if (next > kMaxGhostBackoff)
        next = kMaxGhostBackoff;
    return next;
}

// Peer-count-adaptive loose-grain ghost packet cap per tick.
inline uint32_t max_ghost_pkts(uint32_t peer_count) {
    if (peer_count <= 4u)
        return 32u;
    if (peer_count <= 8u)
        return 16u;
    if (peer_count <= 12u)
        return 12u;
    return 8u;
}

// Open-addressed (linear probing + LRU eviction) 1 Hz Steam GetConnectionInfo cadence limiter
// & per-handle outbound queue cache. Zero collisions for up to 64 active connections.
constexpr uint32_t kConnInfoCadenceTicks = 60u;
constexpr size_t kConnInfoCacheSize = 64u;

struct ConnInfoSlot {
    uint32_t handle;
    uint32_t phase;
    uint32_t queued_bytes;
    uint32_t reliable_queued_bytes;
    uint64_t last_seen_seq;
    int8_t peer_slot;
    uint8_t initialized;
    uint8_t pad[6];
};

struct ConnInfoLimiter {
    ConnInfoSlot slots[kConnInfoCacheSize];
    uint64_t seq_clock;
    uint64_t total_calls;
    uint64_t skipped_calls;

    void reset() {
        for (size_t i = 0; i < kConnInfoCacheSize; ++i)
            slots[i] = {0u, 0u, 0u, 0u, 0u, -1, 0u, {0u, 0u, 0u, 0u, 0u, 0u}};
        seq_clock = 0u;
        total_calls = 0u;
        skipped_calls = 0u;
    }

    static size_t slot_hash(uint32_t handle) {
        return (handle * 2654435761u) & (kConnInfoCacheSize - 1u);
    }

    ConnInfoSlot& find_or_alloc_slot(uint32_t handle, bool& out_is_new) {
        const size_t start = slot_hash(handle);
        size_t empty_idx = kConnInfoCacheSize;
        size_t lru_idx = start;
        uint64_t oldest_seq = ~0ull;

        for (size_t probe = 0u; probe < kConnInfoCacheSize; ++probe) {
            const size_t idx = (start + probe) & (kConnInfoCacheSize - 1u);
            ConnInfoSlot& s = slots[idx];
            if (s.initialized != 0u && s.handle == handle) {
                s.last_seen_seq = ++seq_clock;
                out_is_new = false;
                return s;
            }
            if (s.initialized == 0u) {
                if (empty_idx == kConnInfoCacheSize)
                    empty_idx = idx;
            } else if (s.last_seen_seq < oldest_seq) {
                oldest_seq = s.last_seen_seq;
                lru_idx = idx;
            }
        }

        const size_t target = (empty_idx != kConnInfoCacheSize) ? empty_idx : lru_idx;
        ConnInfoSlot& s = slots[target];
        s.handle = handle;
        s.phase = 0u;
        s.queued_bytes = 0u;
        s.reliable_queued_bytes = 0u;
        s.last_seen_seq = ++seq_clock;
        s.peer_slot = -1;
        s.initialized = 1u;
        out_is_new = true;
        return s;
    }

    void bind_handle_to_slot(uint32_t handle, uint32_t peer_slot, MpSharedState* st = nullptr) {
        if (handle == 0u || peer_slot >= kMaxPlayers)
            return;
        bool is_new = false;
        ConnInfoSlot& s = find_or_alloc_slot(handle, is_new);
        s.peer_slot = static_cast<int8_t>(peer_slot);
        if (!is_new && st) {
            st->peer_queued_bytes[peer_slot] = s.queued_bytes;
            st->peer_reliable_queued_bytes[peer_slot] = s.reliable_queued_bytes;
        }
    }

    void record_queue_depth(
        uint32_t handle,
        uint32_t total_queued,
        uint32_t reliable_queued,
        MpSharedState* st = nullptr
    ) {
        if (handle == 0u)
            return;
        bool is_new = false;
        ConnInfoSlot& s = find_or_alloc_slot(handle, is_new);
        s.queued_bytes = total_queued;
        s.reliable_queued_bytes = reliable_queued;
        if (st && s.peer_slot >= 0 && static_cast<uint32_t>(s.peer_slot) < kMaxPlayers) {
            const uint32_t pslot = static_cast<uint32_t>(s.peer_slot);
            st->peer_queued_bytes[pslot] = total_queued;
            st->peer_reliable_queued_bytes[pslot] = reliable_queued;
            st->peer_tick_tx_bytes[pslot] = 0u;
            st->peer_tick_tx_reliable_bytes[pslot] = 0u;
        }
    }

    bool should_poll(uint32_t handle, bool force_now = false, uint32_t cadence = kConnInfoCadenceTicks) {
        ++total_calls;
        if (cadence <= 1u)
            return true;
        bool is_new = false;
        ConnInfoSlot& slot = find_or_alloc_slot(handle, is_new);
        if (is_new || force_now) {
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

// Pre-reserved packet buffer capacity estimators (overflow-safe before multiplication).
constexpr size_t kStatusPkt6ExactBytes = 64u;
constexpr size_t kGhostPkt0BReserveBytes = 2048u;
constexpr size_t kMachPkt05ReserveBytes = 768u;
constexpr size_t kMaxPktReserveBytes = 4u * 1024u * 1024u;

inline size_t estimate_bed_packet_bytes(size_t bed_count, size_t total_cells) {
    if (bed_count >= kMaxPktReserveBytes / 128u || total_cells >= kMaxPktReserveBytes / 24u)
        return kMaxPktReserveBytes;
    size_t est = 16u + bed_count * 128u + total_cells * 24u;
    if (est < 256u)
        est = 256u;
    if (est > kMaxPktReserveBytes)
        est = kMaxPktReserveBytes;
    return est;
}

inline size_t estimate_pkt04_bytes(size_t count) {
    if (count >= kMaxPktReserveBytes / 4u)
        return kMaxPktReserveBytes;
    size_t est = 5u + count * 4u;
    if (est < 64u)
        est = 64u;
    if (est > kMaxPktReserveBytes)
        est = kMaxPktReserveBytes;
    return est;
}

inline size_t estimate_pkt0e_bytes(size_t entry_count) {
    if (entry_count >= kMaxPktReserveBytes / 160u)
        return kMaxPktReserveBytes;
    size_t est = 16u + entry_count * 160u;
    if (est < 256u)
        est = 256u;
    if (est > kMaxPktReserveBytes)
        est = kMaxPktReserveBytes;
    return est;
}

inline size_t estimate_pkt30_bytes(size_t point_count) {
    if (point_count >= kMaxPktReserveBytes / 6u)
        return kMaxPktReserveBytes;
    size_t est = 64u + point_count * 6u;
    if (est < 256u)
        est = 256u;
    if (est > kMaxPktReserveBytes)
        est = kMaxPktReserveBytes;
    return est;
}

// --- Zero-alloc stack-SoA ghost grain (0x0B) serializer helpers ---

constexpr size_t kGhostMaxGrainsPerPacket = 120u;
constexpr size_t kGhostHeaderWireBytes = 28u;
constexpr size_t kGhostSoaMaxBytes = 2u + kGhostMaxGrainsPerPacket * 8u;

// Write the exact 28-byte packet 0x0B header matching stock 0x70C230.
inline void write_ghost_0b_header(const uint8_t* msg, uint8_t out_hdr[kGhostHeaderWireBytes]) {
    out_hdr[0] = 0x0Bu;
    // msg+0x00 (4 B), msg+0x04 (4 B), msg+0x08..0x0A (3 B)
    for (size_t i = 0; i < 11u; ++i)
        out_hdr[1u + i] = msg[i];
    // msg+0x0C (4 B), msg+0x10..0x1B (12 B) -> 16 contiguous bytes from msg+0x0C
    for (size_t i = 0; i < 16u; ++i)
        out_hdr[12u + i] = msg[0x0Cu + i];
}

// Single-pass AoS (N * 8 B) -> SoA (2 B count + 8 contiguous N-byte planes).
// Returns total bytes written into out_soa (2 + 8*N). Zero heap allocations.
inline size_t transpose_ghost_aos_to_soa(const uint8_t* grains_aos, size_t count, uint8_t* out_soa) {
    out_soa[0] = static_cast<uint8_t>(count & 0xFFu);
    out_soa[1] = static_cast<uint8_t>((count >> 8) & 0xFFu);
    uint8_t* p0 = out_soa + 2u;
    uint8_t* p1 = p0 + count;
    uint8_t* p2 = p1 + count;
    uint8_t* p3 = p2 + count;
    uint8_t* p4 = p3 + count;
    uint8_t* p5 = p4 + count;
    uint8_t* p6 = p5 + count;
    uint8_t* p7 = p6 + count;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* g = grains_aos + i * 8u;
        p0[i] = g[0];
        p1[i] = g[1];
        p2[i] = g[2];
        p3[i] = g[3];
        p4[i] = g[4];
        p5[i] = g[5];
        p6[i] = g[6];
        p7[i] = g[7];
    }
    return 2u + count * 8u;
}

// --- Bit-exact f32 <-> f16 conversion (software + optional hardware F16C) ---

inline uint32_t f32_to_bits(float f) {
    return __builtin_bit_cast(uint32_t, f);
}

inline float bits_to_f32(uint32_t bits) {
    return __builtin_bit_cast(float, bits);
}

inline float fabs_f32(float f) {
    return bits_to_f32(f32_to_bits(f) & 0x7FFFFFFFu);
}

// Bit-exact software f32 -> f16 matching stock 0x6FD9C0 across all IEEE-754 bit patterns.
inline uint16_t f32_to_f16_soft(float f) {
    const uint32_t bits = f32_to_bits(f);
    const uint32_t mag = bits & 0x7FFFFFFFu;
    const uint32_t sign = (bits >> 16) & 0x8000u;

    if (mag > 0x7F7FFFFFu) {
        // Inf -> sign | 0x7C00; any NaN -> sign | 0x7E00 (canonical quiet NaN, payload cleared).
        return static_cast<uint16_t>(sign | 0x7C00u | (mag != 0x7F800000u ? 0x0200u : 0u));
    }
    if (mag > 0x477FEFFFu) {
        // >= 65520.0f overflows to ±Inf.
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    if (mag > 0x387FFFFFu) {
        // Normal half range: IEEE round-to-nearest-even.
        return static_cast<uint16_t>(((mag + 0xC8000FFFu + ((mag >> 13) & 1u)) >> 13) | sign);
    }
    if (mag <= 0x32FFFFFFu) {
        // Below 2^-25 underflows to signed zero.
        return static_cast<uint16_t>(sign);
    }

    // Subnormal half range (0x33000000..0x387FFFFF).
    const uint32_t mant = (bits & 0x7FFFFFu) | 0x800000u;
    const uint32_t exp = mag >> 23;
    const uint32_t shift = 0x7Eu - exp;
    uint32_t q = mant >> shift;
    const uint32_t rem = mant & ~(~0u << shift);
    const uint32_t half = 1u << (0x7Du - exp);
    if (rem > half || (rem == half && (q & 1u) != 0u))
        ++q;
    return static_cast<uint16_t>(q | sign);
}

// Bit-exact software f16 -> f32 matching stock 0x6FE0A0 across all 65,536 half values.
inline float f16_to_f32_soft(uint16_t h) {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t exp = (static_cast<uint32_t>(h) >> 10) & 0x1Fu;
    const uint32_t mant = static_cast<uint32_t>(h) & 0x3FFu;

    if (exp == 0u) {
        if (mant == 0u)
            return bits_to_f32(sign);
        // Subnormal: mant * 2^-24 (exact power-of-two scale, bit-identical to ldexpf(mant, -24)).
        constexpr float kScaleNeg24 = 1.0f / 16777216.0f;
        const float mag = static_cast<float>(mant) * kScaleNeg24;
        return bits_to_f32(f32_to_bits(mag) | sign);
    }
    if (exp == 31u)
        return bits_to_f32(sign | 0x7F800000u | (mant << 13));
    return bits_to_f32(sign | ((exp + 0x70u) << 23) | (mant << 13));
}

#if defined(__x86_64__) || defined(_M_X64)
// Hardware F16C conversion with NaN canonicalization matching stock 0x6FD9C0 bit-for-bit.
__attribute__((target("f16c"), noinline))
inline uint16_t f32_to_f16_f16c(float f) {
    const uint32_t bits = f32_to_bits(f);
    if ((bits & 0x7FFFFFFFu) > 0x7F800000u)
        return static_cast<uint16_t>(((bits >> 16) & 0x8000u) | 0x7E00u);
    uint32_t out = 0u;
    __asm__(
        "vcvtps2ph $0, %1, %1\n\t"
        "vmovd %1, %0"
        : "=r"(out), "+x"(f)
    );
    return static_cast<uint16_t>(out);
}

// Hardware F16C decode with sNaN bit-22 parity matching stock 0x6FE0A0 across all 65,536 inputs.
__attribute__((target("f16c"), noinline))
inline float f16_to_f32_f16c(uint16_t h) {
    if ((h & 0x7C00u) == 0x7C00u && (h & 0x03FFu) != 0u) {
        const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
        const uint32_t mant = static_cast<uint32_t>(h) & 0x3FFu;
        return bits_to_f32(sign | 0x7F800000u | (mant << 13));
    }
    float out = 0.0f;
    const uint32_t in = h;
    __asm__(
        "vmovd %1, %0\n\t"
        "vcvtph2ps %0, %0"
        : "=x"(out)
        : "r"(in)
    );
    return out;
}

// Single-pass hardware F16C block encoder: computes cached f16 values & f32 fallback mask in one pass.
__attribute__((target("f16c"), noinline))
inline void encode_f16_block_f16c(
    const uint8_t* src_bytes,
    uint32_t count,
    uint16_t* out_f16,
    uint64_t& out_f32_mask
) {
    constexpr float kF16ErrorLimit = 0.001f;
    uint64_t mask = 0ull;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = src_bytes + i * 4u;
        const uint32_t raw = static_cast<uint32_t>(p[0])
                           | (static_cast<uint32_t>(p[1]) << 8)
                           | (static_cast<uint32_t>(p[2]) << 16)
                           | (static_cast<uint32_t>(p[3]) << 24);
        const float f = bits_to_f32(raw);
        uint16_t h = 0u;
        float rt = 0.0f;
        if ((raw & 0x7FFFFFFFu) > 0x7F800000u) {
            h = static_cast<uint16_t>(((raw >> 16) & 0x8000u) | 0x7E00u);
            rt = f;
        } else {
            float tmp = f;
            uint32_t h32 = 0u;
            __asm__(
                "vcvtps2ph $0, %1, %1\n\t"
                "vmovd %1, %0\n\t"
                "vcvtph2ps %1, %1"
                : "=r"(h32), "+x"(tmp)
            );
            h = static_cast<uint16_t>(h32);
            rt = tmp;
        }
        out_f16[i] = h;
        // !(fabs(rt - f) <= 0.001f) matches stock comiss + jae including ±Inf and NaN.
        if (!(fabs_f32(rt - f) <= kF16ErrorLimit))
            mask |= (1ull << i);
    }
    out_f32_mask = mask;
}
#endif

// Single-pass software f16 block encoder: computes cached f16 values & f32 fallback mask in one pass.
inline void encode_f16_block_soft(
    const uint8_t* src_bytes,
    uint32_t count,
    uint16_t* out_f16,
    uint64_t& out_f32_mask
) {
    constexpr float kF16ErrorLimit = 0.001f;
    uint64_t mask = 0ull;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = src_bytes + i * 4u;
        const uint32_t raw = static_cast<uint32_t>(p[0])
                           | (static_cast<uint32_t>(p[1]) << 8)
                           | (static_cast<uint32_t>(p[2]) << 16)
                           | (static_cast<uint32_t>(p[3]) << 24);
        const float f = bits_to_f32(raw);
        const uint16_t h = f32_to_f16_soft(f);
        out_f16[i] = h;
        const float rt = f16_to_f32_soft(h);
        if (!(fabs_f32(rt - f) <= kF16ErrorLimit))
            mask |= (1ull << i);
    }
    out_f32_mask = mask;
}

// --- Single-pass cached-F16 Machine-State (0x05) serialization helpers ---

inline uint64_t read_u64_le(const uint8_t* p) {
    uint64_t v = 0ull;
    for (size_t i = 0; i < 8u; ++i)
        v |= static_cast<uint64_t>(p[i]) << (i * 8u);
    return v;
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline void append_u8(uint8_t* buf, size_t& pos, uint8_t v) {
    buf[pos++] = v;
}

inline void append_u16_le(uint8_t* buf, size_t& pos, uint16_t v) {
    buf[pos++] = static_cast<uint8_t>(v & 0xFFu);
    buf[pos++] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void append_u32_le(uint8_t* buf, size_t& pos, uint32_t v) {
    buf[pos++] = static_cast<uint8_t>(v & 0xFFu);
    buf[pos++] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[pos++] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    buf[pos++] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void append_u64_le(uint8_t* buf, size_t& pos, uint64_t v) {
    for (size_t i = 0; i < 8u; ++i)
        buf[pos++] = static_cast<uint8_t>((v >> (i * 8u)) & 0xFFu);
}

inline void append_raw_bytes(uint8_t* buf, size_t& pos, const uint8_t* src, size_t len) {
    for (size_t i = 0; i < len; ++i)
        buf[pos++] = src[i];
}

// Check whether rigid-body slot b (0..4, at msg + 0x10 + b*0x40) is identity (all 0 except quat.w = 1.0f).
inline bool mach05_body_is_identity(const uint8_t* body) {
    return read_u64_le(body + 0x00u) == 0ull &&
           read_u64_le(body + 0x08u) == 0ull &&
           read_u64_le(body + 0x10u) == 0ull &&
           read_u64_le(body + 0x18u) == 0ull &&
           read_u64_le(body + 0x20u) == 0x3F80000000000000ull &&
           read_u64_le(body + 0x28u) == 0ull &&
           read_u64_le(body + 0x30u) == 0ull &&
           read_u64_le(body + 0x38u) == 0ull;
}

inline uint32_t mach05_active_body_count(const uint8_t* msg) {
    for (int b = 4; b >= 0; --b) {
        if (!mach05_body_is_identity(msg + 0x10u + static_cast<size_t>(b) * 0x40u))
            return static_cast<uint32_t>(b + 1);
    }
    return 0u;
}

// Write the 10-byte packet 0x05 prefix (opcode, id, seq16, tick32, flags, body_hdr).
inline uint32_t mach05_write_prefix(
    const uint8_t* msg,
    bool full_precision,
    uint8_t* buf,
    size_t& pos
) {
    const uint32_t body_count = mach05_active_body_count(msg);
    append_u8(buf, pos, 0x05u);
    append_u8(buf, pos, msg[0x00u]);
    append_u16_le(buf, pos, static_cast<uint16_t>(read_u32_le(msg + 0x04u) & 0xFFFFu));
    append_u32_le(buf, pos, read_u32_le(msg + 0x08u));
    append_u8(buf, pos, msg[0x0Cu]);
    const uint8_t body_hdr = static_cast<uint8_t>(
        (static_cast<uint32_t>(msg[0x27Cu]) << 6) |
        (full_precision ? 0x80u : 0x00u) |
        (body_count & 0x3Fu)
    );
    append_u8(buf, pos, body_hdr);
    return body_count;
}

// Serialize everything after rigid bodies for packet 0x05 into stack buffer `buf` with single-pass cached F16.
inline void mach05_write_post_bodies(
    const uint8_t* msg,
    bool full_precision,
    bool has_f16c,
    uint8_t* buf,
    size_t& pos
) {
    // 1. Primary 20-float block (msg + 0x150 .. 0x19F).
    const uint8_t* block20 = msg + 0x150u;
    if (full_precision) {
        append_raw_bytes(buf, pos, block20, 20u * 4u);
    } else {
        uint16_t cached_f16[20];
        uint64_t f32_mask64 = 0ull;
#if defined(__x86_64__) || defined(_M_X64)
        if (has_f16c) {
            encode_f16_block_f16c(block20, 20u, cached_f16, f32_mask64);
        } else {
            encode_f16_block_soft(block20, 20u, cached_f16, f32_mask64);
        }
#else
        (void)has_f16c;
        encode_f16_block_soft(block20, 20u, cached_f16, f32_mask64);
#endif
        const uint32_t f32_mask = static_cast<uint32_t>(f32_mask64);
        append_u32_le(buf, pos, f32_mask);
        for (uint32_t i = 0; i < 20u; ++i) {
            if (((f32_mask >> i) & 1u) != 0u) {
                append_raw_bytes(buf, pos, block20 + i * 4u, 4u);
            } else {
                append_u16_le(buf, pos, cached_f16[i]);
            }
        }
    }

    // 2. 32-slot bitmasks (0x274, 0x278) & byte arrays (0x234, 0x254).
    const uint8_t* arr_a = msg + 0x234u;
    const uint8_t* arr_b = msg + 0x254u;
    const uint32_t bits0 = read_u32_le(msg + 0x274u);
    const uint32_t bits1 = read_u32_le(msg + 0x278u);

    uint32_t count = 0u;
    for (int i = 31; i >= 0; --i) {
        const uint32_t ui = static_cast<uint32_t>(i);
        if ((((bits0 >> ui) & 1u) != 0u) ||
            (((bits1 >> ui) & 1u) != 0u) ||
            (arr_a[ui] != 0u) ||
            (arr_b[ui] != 0u)) {
            count = ui + 1u;
            break;
        }
    }

    const uint32_t byte_count = (count + 7u) >> 3;
    bool has_a = false;
    bool has_b = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (arr_a[i] != 0u)
            has_a = true;
        if (arr_b[i] != 0u)
            has_b = true;
    }

    const uint8_t mask_hdr = static_cast<uint8_t>(
        (has_b ? 0x80u : 0x00u) |
        (has_a ? 0x40u : 0x00u) |
        (count & 0x3Fu)
    );
    append_u8(buf, pos, mask_hdr);

    if (byte_count != 0u) {
        for (uint32_t b = 0; b < byte_count; ++b)
            append_u8(buf, pos, static_cast<uint8_t>((bits0 >> (b * 8u)) & 0xFFu));
        for (uint32_t b = 0; b < byte_count; ++b)
            append_u8(buf, pos, static_cast<uint8_t>((bits1 >> (b * 8u)) & 0xFFu));
    }
    if (has_a && count != 0u)
        append_raw_bytes(buf, pos, arr_a, count);
    if (has_b && count != 0u)
        append_raw_bytes(buf, pos, arr_b, count);

    // 3. Optional trailing 37-float block (msg + 0x1A0 .. 0x233) when flags bit 2 is set.
    if ((msg[0x0Cu] & 0x04u) != 0u) {
        const uint8_t* block37 = msg + 0x1A0u;
        if (full_precision) {
            append_raw_bytes(buf, pos, block37, 37u * 4u);
        } else {
            uint16_t cached_f16_ext[37];
            uint64_t f32_mask64 = 0ull;
#if defined(__x86_64__) || defined(_M_X64)
            if (has_f16c) {
                encode_f16_block_f16c(block37, 37u, cached_f16_ext, f32_mask64);
            } else {
                encode_f16_block_soft(block37, 37u, cached_f16_ext, f32_mask64);
            }
#else
            encode_f16_block_soft(block37, 37u, cached_f16_ext, f32_mask64);
#endif
            append_u64_le(buf, pos, f32_mask64);
            for (uint32_t i = 0; i < 37u; ++i) {
                if (((f32_mask64 >> i) & 1ull) != 0ull) {
                    append_raw_bytes(buf, pos, block37 + i * 4u, 4u);
                } else {
                    append_u16_le(buf, pos, cached_f16_ext[i]);
                }
            }
        }
    }
}

} // namespace dt_mp_opt
