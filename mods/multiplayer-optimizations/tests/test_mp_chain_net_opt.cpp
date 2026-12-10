// Host unit & co-op stress tests for co-op tow-chain networking hysteresis
// (non-solver: lease dwell + bounded 0x31 line_pull carryover).
// Build: g++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -DDT_MP_OPT_HOST_TEST ...

#include "../src/mp_chain_net_opt.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

void write_i32(uint8_t* p, int32_t v) {
    std::memcpy(p, &v, sizeof(v));
}

void test_lease_duration_and_host_seat_priority() {
    using namespace dt_mp_opt;

    // Unattached props retain exact stock timeout (clamped to [1, 300]).
    assert(compute_effective_lease_ticks(0, false) == 1);
    assert(compute_effective_lease_ticks(-5, false) == 1);
    assert(compute_effective_lease_ticks(30, false) == 30);
    assert(compute_effective_lease_ticks(500, false) == 300);

    // Tow-attached machines get >= 180 ticks (3.0 s) and <= 300 ticks.
    assert(compute_effective_lease_ticks(0, true) == 180);
    assert(compute_effective_lease_ticks(30, true) == 180);
    assert(compute_effective_lease_ticks(240, true) == 240);
    assert(compute_effective_lease_ticks(900, true) == 300);

    // Host seated ALWAYS forces immediate reclaim even when attached and elapsed == 0.
    for (int32_t elapsed : {0, 1, 29, 179, 300}) {
        const auto d = evaluate_soft_lease(true, 1000 + elapsed, 1000, 30, true);
        assert(d.keep_flag == 0u);
        assert(d.new_lease_tick == kSoftLeaseExpiredSentinel);
    }

    // Tow-attached guest holds through 179 ticks of jitter, reclaims cleanly at tick 180.
    const auto keep_179 = evaluate_soft_lease(false, 1179, 1000, 30, true);
    assert(keep_179.keep_flag == 1u && keep_179.new_lease_tick == 1000);
    const auto exp_180 = evaluate_soft_lease(false, 1180, 1000, 30, true);
    assert(exp_180.keep_flag == 0u && exp_180.new_lease_tick == kSoftLeaseExpiredSentinel);

    // Unattached machine still expires at exact stock 30 ticks.
    const auto free_29 = evaluate_soft_lease(false, 1029, 1000, 30, false);
    assert(free_29.keep_flag == 1u);
    const auto free_30 = evaluate_soft_lease(false, 1030, 1000, 30, false);
    assert(free_30.keep_flag == 0u && free_30.new_lease_tick == kSoftLeaseExpiredSentinel);

    std::printf("[PASS] test_lease_duration_and_host_seat_priority\n");
}

void test_chain_attachment_scanner() {
    using namespace dt_mp_opt;

    assert(!is_machine_attached_to_active_chain(nullptr, nullptr, 0));
    std::vector<uint8_t> chains(3u * kChainEntryStride, 0u);
    const uint8_t* beg = chains.data();
    const uint8_t* end = chains.data() + chains.size();

    // Empty / hand-only chains match nothing.
    assert(!is_machine_attached_to_active_chain(beg, end, 0));
    assert(!is_machine_attached_to_active_chain(beg, end, -1));

    // Attach chain #1 end0 -> machine 4, end1 -> machine 11.
    uint8_t* c1 = chains.data() + 1u * kChainEntryStride;
    c1[kChainEnd0TypeOff] = kChainEndTypeMachine;
    write_i32(c1 + kChainEnd0MachineIdxOff, 4);
    c1[kChainEnd1TypeOff] = kChainEndTypeMachine;
    write_i32(c1 + kChainEnd1MachineIdxOff, 11);

    // Chain #2 end0 -> world/hand (type 0), end1 -> machine 7.
    uint8_t* c2 = chains.data() + 2u * kChainEntryStride;
    c2[kChainEnd0TypeOff] = 0u;
    write_i32(c2 + kChainEnd0MachineIdxOff, 99); // ignored because type != 2
    c2[kChainEnd1TypeOff] = kChainEndTypeMachine;
    write_i32(c2 + kChainEnd1MachineIdxOff, 7);

    assert(is_machine_attached_to_active_chain(beg, end, 4));
    assert(is_machine_attached_to_active_chain(beg, end, 11));
    assert(is_machine_attached_to_active_chain(beg, end, 7));
    assert(!is_machine_attached_to_active_chain(beg, end, 99));
    assert(!is_machine_attached_to_active_chain(beg, end, 0));

    // Also verify build 27267753 TowRecord stride (0x420 bytes).
    std::vector<uint8_t> chains_420(2u * kChainEntryStride27267753, 0u);
    uint8_t* c420 = chains_420.data() + 1u * kChainEntryStride27267753;
    c420[kChainEnd0TypeOff] = kChainEndTypeMachine;
    write_i32(c420 + kChainEnd0MachineIdxOff, 14);
    c420[kChainEnd1TypeOff] = kChainEndTypeMachine;
    write_i32(c420 + kChainEnd1MachineIdxOff, 22);
    assert(is_machine_attached_to_active_chain(
        chains_420.data(), chains_420.data() + chains_420.size(), 14, kChainEntryStride27267753));
    assert(is_machine_attached_to_active_chain(
        chains_420.data(), chains_420.data() + chains_420.size(), 22, kChainEntryStride27267753));
    assert(!is_machine_attached_to_active_chain(
        chains_420.data(), chains_420.data() + chains_420.size(), 14, kChainEntryStride));

    std::printf("[PASS] test_chain_attachment_scanner\n");
}

void test_line_pull_handoff_carryover_bounds() {
    using namespace dt_mp_opt;

    // Verify ChainOwnerHistory::evaluate_line_pull_gate across all 16 player slots,
    // invalid sender slots, future pull ticks, and strict 15-tick handoff expiry.
    for (int32_t slot : {0, 1, 7, 8, 15}) {
        ChainOwnerHistory hist{};
        hist.reset();
        const uintptr_t key = 0x20000000u + static_cast<uintptr_t>(slot) * 0x40u;
        const int32_t new_owner = (slot + 1) % 16;

        // Current owner always passes the owner gate (stock handles 90-tick expiry downstream).
        assert(hist.evaluate_line_pull_gate(key, slot, slot, 1990, 1990));
        // Unrelated sender rejected when no handoff has occurred.
        assert(!hist.evaluate_line_pull_gate(key, slot, new_owner, 1995, 1995));

        // Transition slot -> new_owner at tick 2000: outgoing owner gets 0..15 tick carryover.
        assert(hist.evaluate_line_pull_gate(key, new_owner, slot, 2000, 2000));
        assert(hist.evaluate_line_pull_gate(key, new_owner, slot, 2015, 2000));
        assert(!hist.evaluate_line_pull_gate(key, new_owner, slot, 2016, 2000));
        // Future/negative pull age rejected on mismatch (unsigned underflow > 15).
        assert(!hist.evaluate_line_pull_gate(key, new_owner, slot, 2005, 2006));
        // Invalid sender slots (<0 or >=16) rejected immediately on mismatch.
        assert(!hist.evaluate_line_pull_gate(key, new_owner, -1, 2000, 2000));
        assert(!hist.evaluate_line_pull_gate(key, new_owner, 16, 2000, 2000));
        assert(!hist.evaluate_line_pull_gate(key, new_owner, 255, 2000, 2000));
    }

    // Even if prev_owner was somehow out-of-range (<0 or >=16), mismatch carryover stays rejected.
    {
        ChainOwnerHistory hist{};
        hist.reset();
        const uintptr_t key = 0x30000040u;
        assert(hist.evaluate_line_pull_gate(key, -1, -1, 100, 100));
        assert(!hist.evaluate_line_pull_gate(key, 0, -1, 101, 101));
        assert(hist.evaluate_line_pull_gate(key, 16, 16, 200, 200));
        assert(!hist.evaluate_line_pull_gate(key, 0, 16, 201, 201));
    }

    std::printf("[PASS] test_line_pull_handoff_carryover_bounds\n");
}

void test_valley_coop_towing_pingpong_elimination() {
    using namespace dt_mp_opt;

    // Simulate 1,200 ticks (20 s @ 60 Hz) of a guest towing a heavy truck on Valley with
    // realistic terrain-bump/jitter soft-take gaps of 45 ticks every 90 ticks, followed by
    // a genuine detach at tick 900.
    auto run_sim = [](bool with_hysteresis) -> std::pair<int, int> {
        int reclaims_while_towing = 0;
        int reclaim_tick_after_detach = -1;
        bool guest_owns = true;
        int32_t lease_tick = 0;
        for (int32_t t = 0; t < 1200; ++t) {
            const bool towing = (t < 900);
            const bool in_refresh_burst = towing && ((t % 90) < 45);
            if (in_refresh_burst) {
                if (!guest_owns)
                    guest_owns = true; // guest re-takes via 0x0A
                lease_tick = t;
            }
            if (guest_owns) {
                const auto d = evaluate_soft_lease(false, t, lease_tick, 30, with_hysteresis);
                if (d.keep_flag == 0u) {
                    guest_owns = false;
                    if (towing)
                        ++reclaims_while_towing;
                    else if (reclaim_tick_after_detach < 0)
                        reclaim_tick_after_detach = t;
                }
            }
        }
        return {reclaims_while_towing, reclaim_tick_after_detach};
    };

    const auto [stock_flips, stock_detach] = run_sim(false);
    const auto [opt_flips, opt_detach] = run_sim(true);

    assert(stock_flips >= 8);            // Stock ping-pongs repeatedly while towing!
    assert(opt_flips == 0);              // Hysteresis eliminates 100% of towing ping-pong!
    assert(opt_detach > 900 && opt_detach <= 1120); // Still cleanly reclaims after genuine detach!
    (void)stock_detach;

    std::printf("[PASS] test_valley_coop_towing_pingpong_elimination (stock_flips=%d -> opt_flips=%d, clean_detach_tick=%d)\n",
                stock_flips, opt_flips, opt_detach);
}

void test_chain_owner_handoff_anchoring() {
    using namespace dt_mp_opt;

    ChainOwnerHistory hist{};
    hist.reset();
    const uintptr_t chain_end = 0x12345670u;

    // Steady-state owner = slot 3: slot 3 accepted; 3rd-party slot 7 rejected even at age 0.
    assert(hist.evaluate_line_pull_gate(chain_end, 3, 3, 1000, 1000));
    assert(!hist.evaluate_line_pull_gate(chain_end, 3, 7, 1000, 1000));

    // Ownership transitions slot 3 -> slot 0 at tick 1010:
    // Outgoing owner (slot 3) gets strictly 15-tick carryover (ticks 1010..1025).
    assert(hist.evaluate_line_pull_gate(chain_end, 0, 3, 1010, 1010));
    assert(hist.evaluate_line_pull_gate(chain_end, 0, 3, 1025, 1010));
    // 3rd-party slot 7 is STILL rejected even during the handoff grace window!
    assert(!hist.evaluate_line_pull_gate(chain_end, 0, 7, 1010, 1010));
    // At tick 1026 (16 ticks after handoff), slot 3 is rejected EVEN IF it sends a brand-new pull_tick == 1026!
    assert(!hist.evaluate_line_pull_gate(chain_end, 0, 3, 1026, 1026));
    // New owner slot 0 is accepted cleanly.
    assert(hist.evaluate_line_pull_gate(chain_end, 0, 0, 1026, 1026));

    std::printf("[PASS] test_chain_owner_handoff_anchoring\n");
}

} // namespace

int main() {
    test_lease_duration_and_host_seat_priority();
    test_chain_attachment_scanner();
    test_line_pull_handoff_carryover_bounds();
    test_valley_coop_towing_pingpong_elimination();
    test_chain_owner_handoff_anchoring();
    std::printf("ALL mp_chain_net_opt tests passed.\n");
    return 0;
}
