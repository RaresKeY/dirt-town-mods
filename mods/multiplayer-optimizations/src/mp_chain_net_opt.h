/* Clean-room co-op tow-chain networking hysteresis helpers (non-solver).
 *
 * Strictly outside the local tow-chain physics solver (owned by tow-optimization).
 * Targets the two networking-layer triggers of co-op tow-chain ping-pong:
 *   1. Tight 0.5 s (30-tick) soft-take lease expiry on host for tow/winch-attached
 *      machines, which triggers repeated ownership oscillation, interpolation wipes,
 *      and chain shape-buffer resets during RTT jitter or terrain bumps.
 *   2. Instant 0x31 line_pull tension drop during brief cross-owner transitions
 *      before the new owner's first 0x31 packet arrives.
 *
 * Pure freestanding C++20 header (testable on Linux host under ASan+UBSan).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_mp_opt {

constexpr int32_t kSoftLeaseExpiredSentinel = static_cast<int32_t>(0xC0000000u);
constexpr int32_t kTowLeaseAttachedMinTicks = 180; // 3.0 s at 60 Hz
constexpr int32_t kTowLeaseMaxTicks = 300;         // 5.0 s upper bound (always reclaims)

constexpr int32_t kLinePullStockMaxAgeTicks = 90;  // 0x5A (1.5 s at 60 Hz)
constexpr uint32_t kLinePullHandoffGraceTicks = 15u; // 0.25 s bounded post-handoff carryover
constexpr uint32_t kLinePullMaxValidSlots = 16u;

// Verified ChainEntry layout (identical on Steam builds 27184849 & 27140130).
constexpr size_t kChainEntryStride = 0x3A0u;
constexpr uint8_t kChainEndTypeMachine = 2u;
constexpr size_t kChainEnd0TypeOff = 0x00u;
constexpr size_t kChainEnd0MachineIdxOff = 0x0Cu;
constexpr size_t kChainEnd1TypeOff = 0x60u;
constexpr size_t kChainEnd1MachineIdxOff = 0x6Cu;
constexpr size_t kMaxChainScanCount = 4096u;

struct SoftLeaseDecision {
    int32_t new_lease_tick;
    uint8_t keep_flag; // 1 = keep current guest owner, 0 = expired / reclaim to host
};

// Scan active world chains to check if `machine_idx` is attached to either endpoint.
inline bool is_machine_attached_to_active_chain(
    const uint8_t* chains_beg,
    const uint8_t* chains_end,
    int32_t machine_idx
) {
    if (!chains_beg || !chains_end || chains_end <= chains_beg || machine_idx < 0)
        return false;
    const size_t total_bytes = static_cast<size_t>(chains_end - chains_beg);
    size_t count = total_bytes / kChainEntryStride;
    if (count > kMaxChainScanCount)
        count = kMaxChainScanCount;

    for (size_t i = 0; i < count; ++i) {
        const uint8_t* entry = chains_beg + i * kChainEntryStride;
        if (entry[kChainEnd0TypeOff] == kChainEndTypeMachine) {
            const int32_t m0 = *reinterpret_cast<const int32_t*>(entry + kChainEnd0MachineIdxOff);
            if (m0 == machine_idx)
                return true;
        }
        if (entry[kChainEnd1TypeOff] == kChainEndTypeMachine) {
            const int32_t m1 = *reinterpret_cast<const int32_t*>(entry + kChainEnd1MachineIdxOff);
            if (m1 == machine_idx)
                return true;
        }
    }
    return false;
}

// Compute effective soft-take lease duration in ticks (matches Bend law Mp.tow_lease_ticks).
inline int32_t compute_effective_lease_ticks(int32_t stock_timeout_ticks, bool attached_to_chain) {
    int32_t base = (stock_timeout_ticks < 1) ? 1 : stock_timeout_ticks;
    int32_t eff = attached_to_chain
        ? ((base < kTowLeaseAttachedMinTicks) ? kTowLeaseAttachedMinTicks : base)
        : base;
    if (eff > kTowLeaseMaxTicks)
        eff = kTowLeaseMaxTicks;
    return eff;
}

// Evaluate soft-take lease keep/expire (host_seated always forces immediate host reclaim).
inline SoftLeaseDecision evaluate_soft_lease(
    bool host_seated,
    int32_t world_tick,
    int32_t lease_tick,
    int32_t stock_timeout_ticks,
    bool attached_to_chain
) {
    if (host_seated)
        return SoftLeaseDecision{kSoftLeaseExpiredSentinel, 0u};

    const int32_t eff_limit = compute_effective_lease_ticks(stock_timeout_ticks, attached_to_chain);
    const int32_t elapsed = static_cast<int32_t>(
        static_cast<uint32_t>(world_tick) - static_cast<uint32_t>(lease_tick)
    );
    if (eff_limit > elapsed)
        return SoftLeaseDecision{lease_tick, 1u};
    return SoftLeaseDecision{kSoftLeaseExpiredSentinel, 0u};
}

// Decide whether cached 0x31 line_pull tension should pass owner+freshness gate
// (matches Bend law Mp.line_pull_accept; caller still runs stock endpoint geometry verification).
inline bool should_accept_line_pull(
    int32_t cur_owner,
    int32_t sender_slot,
    int32_t world_tick,
    int32_t pull_tick
) {
    const int32_t age = static_cast<int32_t>(
        static_cast<uint32_t>(world_tick) - static_cast<uint32_t>(pull_tick)
    );
    if (sender_slot == cur_owner)
        return age <= kLinePullStockMaxAgeTicks;

    // Brief post-handoff carryover: only valid 16-player sender slots and strictly 0 <= age <= 15 ticks.
    return (static_cast<uint32_t>(sender_slot) < kLinePullMaxValidSlots) &&
           (static_cast<uint32_t>(age) <= kLinePullHandoffGraceTicks);
}

// Per-chain-end ownership transition tracker: anchors 0x31 line_pull carryover strictly to the
// outgoing owner within 15 ticks of a real ownership change (blocks 3rd-party / indefinite pulls).
constexpr size_t kChainOwnerHistorySlots = 64u;

struct ChainOwnerSlot {
    uintptr_t chain_end_key;
    int32_t last_owner;
    int32_t prev_owner;
    int32_t handoff_tick;
    uint8_t valid;
    uint8_t has_handoff;
    uint8_t pad[2];
};

struct ChainOwnerHistory {
    ChainOwnerSlot slots[kChainOwnerHistorySlots];

    void reset() {
        for (size_t i = 0u; i < kChainOwnerHistorySlots; ++i)
            slots[i] = {0u, -1, -1, 0, 0u, 0u, {0u, 0u}};
    }

    static size_t slot_index(uintptr_t key) {
        return static_cast<size_t>((key >> 2u) * 2654435761ull) & (kChainOwnerHistorySlots - 1u);
    }

    // Returns true iff owner+handoff gate passes (caller still runs stock 90-tick & geometry checks).
    bool evaluate_line_pull_gate(
        uintptr_t chain_end_key,
        int32_t cur_owner,
        int32_t sender_slot,
        int32_t world_tick,
        int32_t pull_tick
    ) {
        ChainOwnerSlot& s = slots[slot_index(chain_end_key)];
        if (s.valid == 0u || s.chain_end_key != chain_end_key) {
            s.chain_end_key = chain_end_key;
            s.last_owner = cur_owner;
            s.prev_owner = -1;
            s.handoff_tick = world_tick;
            s.valid = 1u;
            s.has_handoff = 0u;
        } else if (s.last_owner != cur_owner) {
            s.prev_owner = s.last_owner;
            s.last_owner = cur_owner;
            s.handoff_tick = world_tick;
            s.has_handoff = 1u;
        }

        if (sender_slot == cur_owner)
            return true;

        if (s.has_handoff == 0u || sender_slot != s.prev_owner)
            return false;
        if (static_cast<uint32_t>(sender_slot) >= kLinePullMaxValidSlots)
            return false;

        const uint32_t since_handoff =
            static_cast<uint32_t>(world_tick) - static_cast<uint32_t>(s.handoff_tick);
        const uint32_t pull_age =
            static_cast<uint32_t>(world_tick) - static_cast<uint32_t>(pull_tick);
        return (since_handoff <= kLinePullHandoffGraceTicks) &&
               (pull_age <= kLinePullHandoffGraceTicks);
    }
};

} // namespace dt_mp_opt
