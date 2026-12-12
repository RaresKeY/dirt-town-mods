/* Pure C++20 state, routing, and stock-safe wire-extension logic for Dirt Town
 * 16-Player Co-op (multiplayer_optimizations.dll).
 *
 * Host-testable with zero OS/game dependencies. Covers:
 *   - 16-slot disjoint [0..7] vs [8..15] side-bank routing
 *   - Owned-machine RB-tree header initialization
 *   - 1024-bit sliding replay window reference & reset helpers
 *   - 2-digit SSO avatar name normalization ("avatar 10".."avatar 16")
 *   - 16-bit direct-P2P mask wire extension (0xF1) + stock 8-bit peer fallback
 *   - 16-slot bed deposit_seq wire extension (0xF2), deposit validation & reconcile
 *   - Per-slot and session-reset cleanup for shared state
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mp_shared_state.h"

namespace dt_mp_opt {

constexpr uint32_t kBaseSlots = 8u;
constexpr uint32_t kExtSlots = 8u;
constexpr uint32_t kReplayChannels = 4u;
constexpr size_t kMaxGrainBeds = 512u;
constexpr uint8_t kStockMaxDispatchOpcode = 0x31u;
constexpr uint8_t kMinStockSafeExtOpcode = 0xE0u;
constexpr size_t kStatusPkt6WireBytes = 0x40u;
constexpr size_t kStatusPkt6P2pMaskOffset = 0x3Fu;

// Observe only slot numbers. Pending peers can disappear before the next status tick.
struct JoinSnapshot {
    uint16_t remote_slots = 0;
    char local = '?';
    bool host = false;
    bool pending = false;
    bool duplicate = false;
    bool invalid = false;

    bool operator==(const JoinSnapshot&) const = default;
};

inline JoinSnapshot join_snapshot(bool host, uint32_t local, uint8_t* const* begin, uint8_t* const* end) {
    JoinSnapshot snapshot{};
    snapshot.host = host;
    if (local < kMaxPlayers)
        snapshot.local = "0123456789ABCDEF"[local];
    for (auto it = begin; it != end; ++it) {
        if (!*it)
            continue;
        const int32_t slot = *reinterpret_cast<const int32_t*>(*it + 0x08u);
        if (slot < 0) {
            snapshot.pending = true;
        } else if (static_cast<uint32_t>(slot) >= kMaxPlayers) {
            snapshot.invalid = true;
        } else {
            const uint16_t bit = static_cast<uint16_t>(1u << slot);
            snapshot.duplicate |= (snapshot.remote_slots & bit) != 0u;
            snapshot.remote_slots |= bit;
        }
    }
    return snapshot;
}

struct JoinTrace {
    JoinSnapshot last{};
    uint32_t lines = 0;
    static constexpr uint32_t limit = 128;

    template <typename Log>
    void observe(JoinSnapshot snapshot, Log log) {
        if (lines >= limit || (lines && snapshot == last))
            return;
        last = snapshot;
        ++lines;
        char message[96]{};
        char* out = message;
        auto append = [&](const char* text) {
            while (*text && out < message + sizeof(message) - 1)
                *out++ = *text++;
        };
        append(snapshot.host ? "join role=H local=" : "join role=C local=");
        const char local[] = {snapshot.local, 0};
        append(local);
        append(" peers=");
        char slots[kMaxPlayers + 1]{};
        for (uint32_t i = 0; i < kMaxPlayers; ++i)
            slots[i] = (snapshot.remote_slots & (1u << i)) ? "0123456789ABCDEF"[i] : '-';
        append(slots);
        append(snapshot.pending ? " pending=1" : " pending=0");
        append(snapshot.duplicate ? " duplicate=1" : " duplicate=0");
        append(snapshot.invalid ? " invalid=1" : " invalid=0");
        log(message);
        if (lines == limit)
            log("join trace limit reached for this session");
    }
};

// Matches stock 0x88-byte sliding sequence deduplication window layout.
struct ReplayWindow {
    uint8_t active;
    uint8_t pad[3];
    uint32_t high_seq;
    uint32_t bits[32];
};
static_assert(sizeof(ReplayWindow) == 0x88u, "ReplayWindow must be 0x88 bytes");

// Matches MinGW libstdc++ std::_Rb_tree_header layout (0x30 bytes per player slot).
struct RbTreeHeader {
    uint64_t pad_or_comp;   // +0x00
    uint32_t color;         // +0x08 (header node begins here at +0x08)
    uint32_t pad0;          // +0x0C
    void* parent;           // +0x10 (root pointer)
    void* left;             // +0x18 (leftmost; points to &color when empty)
    void* right;            // +0x20 (rightmost; points to &color when empty)
    uint64_t node_count;    // +0x28
};
static_assert(sizeof(RbTreeHeader) == 0x30u, "RbTreeHeader must be 0x30 bytes");

struct HoldPair {
    int32_t machine_idx;
    int32_t part_idx;
};
static_assert(sizeof(HoldPair) == 8u, "HoldPair must be 8 bytes");

enum class BankKind : uint8_t {
    Base = 0,
    Extended = 1,
    OutOfRange = 2,
};

struct BankRoute {
    BankKind kind;
    uint32_t index;
};

inline BankRoute route_slot(uint32_t slot) {
    if (slot < kBaseSlots)
        return {BankKind::Base, slot};
    if (slot < kMaxPlayers)
        return {BankKind::Extended, slot - kBaseSlots};
    return {BankKind::OutOfRange, 0u};
}

inline bool is_stock_safe_ext_opcode(uint8_t op) {
    return (op > kStockMaxDispatchOpcode) && (op >= kMinStockSafeExtOpcode);
}

inline void init_empty_rbtree(RbTreeHeader& h) {
    h.pad_or_comp = 0u;
    h.color = 0u;
    h.pad0 = 0u;
    h.parent = nullptr;
    h.left = &h.color;
    h.right = &h.color;
    h.node_count = 0u;
}

inline void init_replay_window(ReplayWindow& w, uint32_t seq) {
    for (size_t i = 0; i < 32u; ++i)
        w.bits[i] = 0u;
    w.active = 1u;
    w.high_seq = seq;
    w.bits[0] = 1u;
}

inline void reset_replay_window(ReplayWindow& w) {
    w.active = 0u;
    w.high_seq = 0u;
    for (size_t i = 0; i < 32u; ++i)
        w.bits[i] = 0u;
}

// Reference 1024-bit sliding replay window check (used in unit tests; runtime delegates active windows to stock).
inline bool replay_window_accept_ref(ReplayWindow& w, uint32_t seq) {
    if (!w.active) {
        init_replay_window(w, seq);
        return true;
    }
    const int32_t diff = static_cast<int32_t>(seq - w.high_seq);
    if (diff == 0)
        return false;
    if (diff > 0) {
        const uint32_t shift = static_cast<uint32_t>(diff);
        if (shift >= 1024u) {
            for (size_t i = 0; i < 32u; ++i)
                w.bits[i] = 0u;
        } else {
            const uint32_t word_shift = shift >> 5;
            const uint32_t bit_shift = shift & 31u;
            for (int i = 31; i >= 0; --i) {
                uint32_t v = 0u;
                const int src = i - static_cast<int>(word_shift);
                if (src >= 0) {
                    v = w.bits[src] << bit_shift;
                    if (bit_shift != 0u && src > 0)
                        v |= w.bits[src - 1] >> (32u - bit_shift);
                }
                w.bits[i] = v;
            }
        }
        w.high_seq = seq;
        w.bits[0] |= 1u;
        return true;
    }
    const uint32_t age = static_cast<uint32_t>(w.high_seq - seq);
    if (age >= 1024u)
        return false;
    const uint32_t word = age >> 5;
    const uint32_t bit = 1u << (age & 31u);
    if ((w.bits[word] & bit) != 0u)
        return false;
    w.bits[word] |= bit;
    return true;
}

// 16-bit client direct-P2P receive filter.
inline bool client_should_accept_relayed_16(bool p2p_relayable, uint16_t local_direct_mask, uint32_t src_slot) {
    if (!p2p_relayable)
        return true;
    if (src_slot >= kMaxPlayers)
        return true;
    return ((local_direct_mask >> src_slot) & 1u) == 0u;
}

// Rewrite stock single-char ASCII overflow ("avatar :".."avatar @" on 27140130/27184849,
// or "walker_:".."walker_@" on Staging 27267753+) to 2-digit "10".."16" in-place.
// Caller guarantees buffer has at least 16 bytes (MinGW libstdc++ SSO capacity).
inline bool fix_avatar_name_sso(char* buf, size_t& len) {
    if (!buf || len != 8u)
        return false;
    constexpr char kAvatarPrefix[7] = {'a', 'v', 'a', 't', 'a', 'r', ' '};
    constexpr char kWalkerPrefix[7] = {'w', 'a', 'l', 'k', 'e', 'r', '_'};
    bool is_avatar = true;
    bool is_walker = true;
    for (size_t i = 0; i < 7u; ++i) {
        if (buf[i] != kAvatarPrefix[i])
            is_avatar = false;
        if (buf[i] != kWalkerPrefix[i])
            is_walker = false;
    }
    if (!is_avatar && !is_walker)
        return false;
    const unsigned char ch = static_cast<unsigned char>(buf[7]);
    if (ch < static_cast<unsigned char>(':') || ch > static_cast<unsigned char>('@'))
        return false;
    // ':' (58) -> slot 9 -> player number 10; '@' (64) -> slot 15 -> player number 16.
    const unsigned int num = 10u + static_cast<unsigned int>(ch - static_cast<unsigned char>(':'));
    buf[7] = static_cast<char>('0' + (num / 10u));
    buf[8] = static_cast<char>('0' + (num % 10u));
    buf[9] = '\0';
    len = 9u;
    return true;
}

inline uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline void write_le16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void write_le32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

// --- 0xF1: Stock-safe 16-bit direct-P2P link bitmask wire extension ---

inline ExtP2pMaskPacket make_ext_p2p_mask_packet(uint16_t mask16) {
    ExtP2pMaskPacket pkt{};
    pkt.op = kExtOpP2pMask16;
    pkt.ver = kExtProtoVersion;
    pkt.magic = kExtProtoMagic;
    pkt.mask16 = mask16;
    pkt.reserved = 0u;
    return pkt;
}

inline bool decode_ext_p2p_mask_packet(const uint8_t* data, size_t len, uint16_t& out_mask16) {
    if (!data || len != sizeof(ExtP2pMaskPacket))
        return false;
    if (data[0] != kExtOpP2pMask16 || data[1] != kExtProtoVersion)
        return false;
    if (read_le16(data + 2u) != kExtProtoMagic)
        return false;
    out_mask16 = read_le16(data + 4u);
    return true;
}

// Triggers sync on ANY 16-bit connectivity change, including high-byte-only changes (slots 8..15).
inline bool should_trigger_p2p_mask_sync(uint16_t mask16, uint16_t last_sent_mask16) {
    return mask16 != last_sent_mask16;
}

// Process incoming 0xF1 or stock 0x06 packet for peer_slot.
// Returns true iff the packet was an extension packet consumed by this handler (do not pass to stock).
inline bool apply_incoming_p2p_packet(
    MpSharedState& st,
    int32_t peer_slot,
    uint8_t* peer_p2p_lo_out,
    const uint8_t* data,
    size_t len
) {
    if (!data || len == 0u)
        return false;

    uint16_t mask16 = 0u;
    if (decode_ext_p2p_mask_packet(data, len, mask16)) {
        if (peer_slot >= 0 && static_cast<uint32_t>(peer_slot) < kMaxPlayers) {
            const uint32_t slot = static_cast<uint32_t>(peer_slot);
            st.peer_p2p_mask16[slot] = mask16;
            st.peer_ext_p2p_capable[slot] = 1u;
            if (peer_p2p_lo_out)
                *peer_p2p_lo_out = static_cast<uint8_t>(mask16 & 0xFFu);
        }
        return true;
    }

    // Stock 8-bit peer fallback: mirror low byte from pkt 0x06 only when peer has not sent 0xF1.
    if (len == kStatusPkt6WireBytes && data[0] == 0x06u) {
        if (peer_slot >= 0 && static_cast<uint32_t>(peer_slot) < kMaxPlayers) {
            const uint32_t slot = static_cast<uint32_t>(peer_slot);
            if (st.peer_ext_p2p_capable[slot] == 0u) {
                st.peer_p2p_mask16[slot] = static_cast<uint16_t>(data[kStatusPkt6P2pMaskOffset]);
            }
        }
    }
    return false;
}

// --- 0xF2: Stock-safe 16-slot bed deposit_seq[8..15] wire extension ---

inline bool ext_bed_has_nonzero_seq(const MpSharedState& st, uint32_t bed_idx) {
    if (bed_idx >= kMaxExtBeds)
        return false;
    uint32_t acc = 0u;
    for (uint32_t i = 0; i < kExtSlots; ++i)
        acc |= st.ext_bed_seq[bed_idx][i];
    return acc != 0u;
}

// Encode beds with non-zero seq_hi[0..7] OR pending zero-reset dirty flags. Returns 0 if nothing to transmit.
inline size_t encode_ext_bed_seq_packet(const MpSharedState& st, uint8_t* out_buf, size_t out_cap) {
    if (!out_buf || out_cap < sizeof(ExtBedSeqHeader))
        return 0u;
    uint32_t limit = st.ext_bed_count;
    if (limit == 0u)
        return 0u;
    if (limit > kMaxExtBeds)
        limit = kMaxExtBeds;

    size_t pos = sizeof(ExtBedSeqHeader);
    uint16_t count = 0u;
    for (uint32_t b = 0; b < limit; ++b) {
        if (!ext_bed_has_nonzero_seq(st, b) && st.ext_bed_zero_dirty[b] == 0u)
            continue;
        if (pos + sizeof(ExtBedSeqEntry) > out_cap)
            break;
        write_le32(out_buf + pos, b);
        for (uint32_t i = 0; i < kExtSlots; ++i)
            write_le32(out_buf + pos + 4u + i * 4u, st.ext_bed_seq[b][i]);
        pos += sizeof(ExtBedSeqEntry);
        ++count;
    }
    if (count == 0u)
        return 0u;

    out_buf[0] = kExtOpBedSeq16;
    out_buf[1] = kExtProtoVersion;
    write_le16(out_buf + 2u, kExtProtoMagic);
    write_le16(out_buf + 4u, count);
    write_le16(out_buf + 6u, 0u);
    return pos;
}

// Encode ONLY beds changed since the last 0xF2 broadcast (delta_dirty or zero_dirty).
// Returns 0 when no beds changed (zero steady-state reliable channel-0 overhead).
inline size_t encode_ext_bed_seq_delta_packet(const MpSharedState& st, uint8_t* out_buf, size_t out_cap) {
    if (!out_buf || out_cap < sizeof(ExtBedSeqHeader))
        return 0u;
    uint32_t limit = st.ext_bed_count;
    if (limit == 0u)
        return 0u;
    if (limit > kMaxExtBeds)
        limit = kMaxExtBeds;

    size_t pos = sizeof(ExtBedSeqHeader);
    uint16_t count = 0u;
    for (uint32_t b = 0; b < limit; ++b) {
        if (st.ext_bed_delta_dirty[b] == 0u && st.ext_bed_zero_dirty[b] == 0u)
            continue;
        if (pos + sizeof(ExtBedSeqEntry) > out_cap)
            break;
        write_le32(out_buf + pos, b);
        for (uint32_t i = 0; i < kExtSlots; ++i)
            write_le32(out_buf + pos + 4u + i * 4u, st.ext_bed_seq[b][i]);
        pos += sizeof(ExtBedSeqEntry);
        ++count;
    }
    if (count == 0u)
        return 0u;

    out_buf[0] = kExtOpBedSeq16;
    out_buf[1] = kExtProtoVersion;
    write_le16(out_buf + 2u, kExtProtoMagic);
    write_le16(out_buf + 4u, count);
    write_le16(out_buf + 6u, 0u);
    return pos;
}

// Clear zero-reset and delta dirty flags for every bed included in a transmitted 0xF2 packet
// and trim trailing clean zero beds.
inline void consume_ext_bed_zero_dirty(MpSharedState& st, const uint8_t* pkt, size_t len) {
    if (!pkt || len < sizeof(ExtBedSeqHeader))
        return;
    const uint16_t count = read_le16(pkt + 4u);
    const size_t max_entries = (len - sizeof(ExtBedSeqHeader)) / sizeof(ExtBedSeqEntry);
    const size_t n = (static_cast<size_t>(count) <= max_entries) ? static_cast<size_t>(count) : max_entries;
    size_t pos = sizeof(ExtBedSeqHeader);
    for (size_t e = 0u; e < n; ++e) {
        const uint32_t bed_idx = read_le32(pkt + pos);
        if (bed_idx < kMaxExtBeds) {
            st.ext_bed_zero_dirty[bed_idx] = 0u;
            st.ext_bed_delta_dirty[bed_idx] = 0u;
        }
        pos += sizeof(ExtBedSeqEntry);
    }
    while (st.ext_bed_count > 0u) {
        const uint32_t last = st.ext_bed_count - 1u;
        if (last < kMaxExtBeds &&
            (ext_bed_has_nonzero_seq(st, last) || st.ext_bed_zero_dirty[last] != 0u || st.ext_bed_delta_dirty[last] != 0u)) {
            break;
        }
        --st.ext_bed_count;
    }
}

// Decode incoming 0xF2 payload into st.ext_bed_seq. Returns true iff the opcode/header matched 0xF2 (consumed).
inline bool decode_and_apply_ext_bed_seq_packet(
    MpSharedState& st,
    const uint8_t* data,
    size_t len,
    bool allow_apply = true
) {
    if (!data || len < sizeof(ExtBedSeqHeader))
        return false;
    if (data[0] != kExtOpBedSeq16 || data[1] != kExtProtoVersion)
        return false;
    if (read_le16(data + 2u) != kExtProtoMagic)
        return false;

    const uint16_t count = read_le16(data + 4u);
    const size_t max_entries = (len - sizeof(ExtBedSeqHeader)) / sizeof(ExtBedSeqEntry);
    if (!allow_apply || static_cast<size_t>(count) > max_entries)
        return true; // Still consume malformed/non-host 0xF2 so stock never sees it.

    size_t pos = sizeof(ExtBedSeqHeader);
    for (uint16_t e = 0; e < count; ++e) {
        const uint32_t bed_idx = read_le32(data + pos);
        if (bed_idx < kMaxExtBeds) {
            uint32_t any_nz = 0u;
            for (uint32_t i = 0; i < kExtSlots; ++i) {
                const uint32_t v = read_le32(data + pos + 4u + i * 4u);
                st.ext_bed_seq[bed_idx][i] = v;
                any_nz |= v;
            }
            st.ext_bed_zero_dirty[bed_idx] = 0u;
            st.ext_bed_delta_dirty[bed_idx] = 0u;
            if (any_nz != 0u && bed_idx + 1u > st.ext_bed_count)
                st.ext_bed_count = bed_idx + 1u;
        }
        pos += sizeof(ExtBedSeqEntry);
    }
    return true;
}

// Validate & advance extended bed deposit_seq for slots 8..15 matching stock BedDepositApply monotonicity.
inline bool ext_bed_deposit_accept(
    MpSharedState& st,
    uint32_t bed_idx,
    uint32_t slot,
    uint32_t pkt_seq,
    bool allow_jump
) {
    const BankRoute r = route_slot(slot);
    if (r.kind != BankKind::Extended || bed_idx >= kMaxExtBeds)
        return false;

    uint32_t& cur = st.ext_bed_seq[bed_idx][r.index];
    uint32_t expected = cur + 1u;
    if (allow_jump && expected < pkt_seq) {
        cur = pkt_seq - 1u;
        expected = pkt_seq;
    }
    if (pkt_seq != expected)
        return false;

    cur = pkt_seq;
    st.ext_bed_zero_dirty[bed_idx] = 0u;
    st.ext_bed_delta_dirty[bed_idx] = 1u;
    if (pkt_seq != 0u && bed_idx + 1u > st.ext_bed_count)
        st.ext_bed_count = bed_idx + 1u;
    return true;
}

// Read authoritative deposit_seq for local slot 8..15 during BedReconcile.
inline bool ext_bed_reconcile_seq(
    const MpSharedState& st,
    uint32_t bed_idx,
    uint32_t local_slot,
    uint32_t& out_seq
) {
    const BankRoute r = route_slot(local_slot);
    if (r.kind != BankKind::Extended)
        return false;
    out_seq = (bed_idx < kMaxExtBeds) ? st.ext_bed_seq[bed_idx][r.index] : 0u;
    return true;
}

// Clear per-slot (0..15) or full-session (< 0) shared P2P, queue, and extended bed sequence state.
inline void clear_shared_state_for_slot(MpSharedState& st, int32_t slot) {
    if (slot < 0) {
        st.active_peer_count = 0u;
        st.local_p2p_mask16 = 0u;
        st.last_sent_p2p_mask16 = 0u;
        for (uint32_t i = 0; i < kMaxPlayers; ++i) {
            st.peer_p2p_mask16[i] = 0u;
            st.peer_ext_p2p_capable[i] = 0u;
            st.peer_queued_bytes[i] = 0u;
            st.peer_reliable_queued_bytes[i] = 0u;
            st.peer_tick_tx_bytes[i] = 0u;
            st.peer_tick_tx_reliable_bytes[i] = 0u;
            st.peer_f2_synced[i] = 0u;
        }
        for (uint32_t b = 0; b < kMaxExtBeds; ++b) {
            for (uint32_t i = 0; i < kExtSlots; ++i)
                st.ext_bed_seq[b][i] = 0u;
            st.ext_bed_zero_dirty[b] = 0u;
            st.ext_bed_delta_dirty[b] = 0u;
        }
        st.ext_bed_count = 0u;
        return;
    }

    const uint32_t u_slot = static_cast<uint32_t>(slot);
    if (u_slot < kMaxPlayers) {
        const uint16_t slot_bit = static_cast<uint16_t>(1u << u_slot);
        st.peer_p2p_mask16[u_slot] = 0u;
        st.peer_ext_p2p_capable[u_slot] = 0u;
        st.peer_queued_bytes[u_slot] = 0u;
        st.peer_reliable_queued_bytes[u_slot] = 0u;
        st.peer_tick_tx_bytes[u_slot] = 0u;
        st.peer_tick_tx_reliable_bytes[u_slot] = 0u;
        st.peer_f2_synced[u_slot] = 0u;
        st.local_p2p_mask16 = static_cast<uint16_t>(st.local_p2p_mask16 & ~slot_bit);
        for (uint32_t other = 0u; other < kMaxPlayers; ++other)
            st.peer_p2p_mask16[other] = static_cast<uint16_t>(st.peer_p2p_mask16[other] & ~slot_bit);
    }
    const BankRoute r = route_slot(u_slot);
    if (r.kind == BankKind::Extended) {
        const uint32_t limit = (st.ext_bed_count <= kMaxExtBeds) ? st.ext_bed_count : kMaxExtBeds;
        for (uint32_t b = 0; b < limit; ++b) {
            if (st.ext_bed_seq[b][r.index] != 0u) {
                st.ext_bed_seq[b][r.index] = 0u;
                st.ext_bed_zero_dirty[b] = 1u;
                st.ext_bed_delta_dirty[b] = 1u;
            }
        }
    }
}

struct ExtendedTables {
    uint64_t steam_ids[kExtSlots];
    HoldPair hold_pairs[kExtSlots];
    ReplayWindow replay[kReplayChannels][kExtSlots];
    float bed_grain_mass[kMaxGrainBeds][kExtSlots];

    void clear_all() {
        for (uint32_t i = 0; i < kExtSlots; ++i) {
            steam_ids[i] = 0u;
            hold_pairs[i] = {-1, -1};
            for (uint32_t ch = 0; ch < kReplayChannels; ++ch)
                reset_replay_window(replay[ch][i]);
        }
        for (size_t b = 0; b < kMaxGrainBeds; ++b) {
            for (uint32_t i = 0; i < kExtSlots; ++i)
                bed_grain_mass[b][i] = 0.0f;
        }
    }

    void clear_slot(uint32_t slot) {
        const BankRoute r = route_slot(slot);
        if (r.kind != BankKind::Extended)
            return;
        steam_ids[r.index] = 0u;
        hold_pairs[r.index] = {-1, -1};
        for (uint32_t ch = 0; ch < kReplayChannels; ++ch)
            reset_replay_window(replay[ch][r.index]);
        for (size_t b = 0; b < kMaxGrainBeds; ++b)
            bed_grain_mass[b][r.index] = 0.0f;
    }

    float extra_grain_sum(uint32_t bed_idx) const {
        if (bed_idx >= kMaxGrainBeds)
            return 0.0f;
        float s = 0.0f;
        for (uint32_t i = 0; i < kExtSlots; ++i)
            s += bed_grain_mass[bed_idx][i];
        return s;
    }
};

// --- 16-slot HoldPair & SteamID read/write/hash/ban/reload helpers ---

constexpr uint64_t kFnv1a64Prime = 0x100000001B3ull;

// Fold hold_pairs[0..count-1] into the stock 64-bit FNV-1a world state hash using the
// exact stock word formula: ((int64_t)(machine_idx + 1) << 6) + (int64_t)(part_idx + 1).
inline uint64_t fold_hold_pairs_hash(uint64_t hash, const HoldPair* pairs, size_t count) {
    if (!pairs)
        return hash;
    for (size_t i = 0u; i < count; ++i) {
        const int64_t m1 = static_cast<int64_t>(pairs[i].machine_idx) + 1;
        const int64_t p1 = static_cast<int64_t>(pairs[i].part_idx) + 1;
        const uint64_t word = static_cast<uint64_t>((m1 << 6) + p1);
        hash = (hash ^ word) * kFnv1a64Prime;
    }
    return hash;
}

inline HoldPair read_hold_pair_16(const HoldPair* base8, const HoldPair* ext8, uint32_t slot) {
    const BankRoute r = route_slot(slot);
    if (r.kind == BankKind::Base && base8)
        return base8[r.index];
    if (r.kind == BankKind::Extended && ext8)
        return ext8[r.index];
    return {-1, -1};
}

inline bool write_hold_pair_16(HoldPair* base8, HoldPair* ext8, uint32_t slot, HoldPair pair) {
    const BankRoute r = route_slot(slot);
    if (r.kind == BankKind::Base && base8) {
        base8[r.index] = pair;
        return true;
    }
    if (r.kind == BankKind::Extended && ext8) {
        ext8[r.index] = pair;
        return true;
    }
    return false;
}

// Returns true iff any remote slot != local_slot across 0..15 currently holds (machine_idx, part_idx).
inline bool any_other_slot_holds_pair(
    const HoldPair* base8,
    const HoldPair* ext8,
    int32_t local_slot,
    int32_t machine_idx,
    int32_t part_idx
) {
    for (uint32_t s = 0u; s < kMaxPlayers; ++s) {
        if (static_cast<int32_t>(s) == local_slot)
            continue;
        const HoldPair hp = read_hold_pair_16(base8, ext8, s);
        if (hp.machine_idx == machine_idx && hp.part_idx == part_idx)
            return true;
    }
    return false;
}

inline uint64_t read_steam_id_16(const uint64_t* base8, const uint64_t* ext8, uint32_t slot) {
    const BankRoute r = route_slot(slot);
    if (r.kind == BankKind::Base && base8)
        return base8[r.index];
    if (r.kind == BankKind::Extended && ext8)
        return ext8[r.index];
    return 0ull;
}

inline bool can_ban_slot_16(const uint64_t* base8, const uint64_t* ext8, int32_t slot) {
    if (slot < 0 || static_cast<uint32_t>(slot) >= kMaxPlayers)
        return false;
    return read_steam_id_16(base8, ext8, static_cast<uint32_t>(slot)) != 0ull;
}

inline void snapshot_ext_steam_ids(const uint64_t src[kExtSlots], uint64_t dst[kExtSlots]) {
    for (uint32_t i = 0u; i < kExtSlots; ++i)
        dst[i] = src[i];
}

inline void restore_ext_steam_ids(const uint64_t src[kExtSlots], uint64_t dst[kExtSlots]) {
    for (uint32_t i = 0u; i < kExtSlots; ++i)
        dst[i] = src[i];
}

#ifndef DT_MP_OPT_HOST_TEST
// Cross-module helper invoked by broadcast path immediately before pkt 0x08 broadcasts.
void emit_ext_bed_seq_f2(uint8_t* net, const uint8_t* exclude_peer = nullptr);
#endif

} // namespace dt_mp_opt
