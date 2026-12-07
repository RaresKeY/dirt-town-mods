/* Pure C++20 state & routing logic for Dirt Town 16-Player Co-op.
 *
 * Host-testable with zero OS/game dependencies; directly mirrors the verified
 * MultiplayerCap laws (16-slot bounds, disjoint [0..7] vs [8..15] side-bank routing,
 * replay window high-water monotonicity, 16-bit P2P mask dedup, and 2-digit avatar names).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_sixteen_player {

constexpr uint32_t kBridgeMagic = 0x31504D44u; // "DMP1"
constexpr uint32_t kBridgeVersion = 1u;
constexpr uint32_t kBaseSlots = 8u;
constexpr uint32_t kExtSlots = 8u;
constexpr uint32_t kMaxPlayers = 16u;
constexpr uint32_t kReplayChannels = 4u;
constexpr size_t kMaxBeds = 512u;

// Process-local shared coordination block with core-mp-optimizations.
struct MpBridgeState {
    uint32_t magic;
    uint32_t version;
    uint32_t core_mp_opt_active;
    uint32_t sixteen_player_active;
    uint32_t observed_peer_count;
    uint32_t reserved0;
    uint16_t peer_p2p_mask[kMaxPlayers];
    uint16_t local_p2p_mask;
    uint16_t reserved1;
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
    const uint32_t age = static_cast<uint32_t>(-diff);
    if (age >= 1024u)
        return false;
    const uint32_t word = age >> 5;
    const uint32_t bit = 1u << (age & 31u);
    if ((w.bits[word] & bit) != 0u)
        return false;
    w.bits[word] |= bit;
    return true;
}

// 16-bit client direct-P2P receive filter (matches MultiplayerCap.client_accepts_relayed).
inline bool client_should_accept_relayed_16(bool p2p_relayable, uint16_t local_direct_mask, uint32_t src_slot) {
    if (!p2p_relayable)
        return true;
    if (src_slot >= kMaxPlayers)
        return true;
    return ((local_direct_mask >> src_slot) & 1u) == 0u;
}

// Rewrite stock single-char ASCII overflow ("avatar :".."avatar @") to "avatar 10".."avatar 16" in-place.
// Caller guarantees buffer has at least 16 bytes (MinGW libstdc++ SSO capacity).
inline bool fix_avatar_name_sso(char* buf, size_t& len) {
    if (!buf || len != 8u)
        return false;
    constexpr char kPrefix[7] = {'a', 'v', 'a', 't', 'a', 'r', ' '};
    for (size_t i = 0; i < 7u; ++i) {
        if (buf[i] != kPrefix[i])
            return false;
    }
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

struct ExtendedTables {
    uint64_t steam_ids[kExtSlots];
    HoldPair hold_pairs[kExtSlots];
    ReplayWindow replay[kReplayChannels][kExtSlots];
    float bed_grain_mass[kMaxBeds][kExtSlots];

    void clear_all() {
        for (uint32_t i = 0; i < kExtSlots; ++i) {
            steam_ids[i] = 0u;
            hold_pairs[i] = {-1, -1};
            for (uint32_t ch = 0; ch < kReplayChannels; ++ch)
                reset_replay_window(replay[ch][i]);
        }
        for (size_t b = 0; b < kMaxBeds; ++b) {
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
        for (size_t b = 0; b < kMaxBeds; ++b)
            bed_grain_mass[b][r.index] = 0.0f;
    }

    float extra_grain_sum(uint32_t bed_idx) const {
        if (bed_idx >= kMaxBeds)
            return 0.0f;
        float s = 0.0f;
        for (uint32_t i = 0; i < kExtSlots; ++i)
            s += bed_grain_mass[bed_idx][i];
        return s;
    }
};

} // namespace dt_sixteen_player
