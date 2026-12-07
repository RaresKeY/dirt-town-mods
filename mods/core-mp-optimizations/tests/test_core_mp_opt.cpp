/* Host-side C++20 unit tests for Dirt Town Core & Multiplayer Optimizations.
 * Build & run with AddressSanitizer + UndefinedBehaviorSanitizer.
 */

#include "../src/core_mp_opt.h"

#include <cassert>
#include <cstdio>
#include <cstring>

using namespace dt_core_mp_opt;

static void test_send_rate_scaling() {
    assert(compute_scaled_send_rate_kbs(1024, 0) == 4096);
    assert(compute_scaled_send_rate_kbs(1024, 8) == 8192);
    assert(compute_scaled_send_rate_kbs(1024, 15) == 11776);
    assert(compute_scaled_send_rate_kbs(1024, 30) == 16384);
    assert(compute_scaled_send_rate_kbs(1024, 100) == 16384);
    assert(compute_scaled_send_rate_kbs(12000, 4) == 12000);
    assert(compute_scaled_send_rate_kbs(30000, 4) == 16384);
    assert(compute_scaled_send_rate_kbs(-10, 0) == 4096);
}

static void test_packet_classification() {
    uint8_t relay_tbl[0x31]{};
    relay_tbl[0x0B - 1] = 1; // packet 11 relayable

    // Packet 11 (machine state) with tick 120 at 60 Hz -> 120.
    uint8_t pkt11[12]{};
    pkt11[0] = 0x0Bu;
    pkt11[5] = 120u;
    const PacketMeta m11 = classify_packet(pkt11, sizeof(pkt11), relay_tbl, 60.0);
    assert(m11.type == 0x0Bu);
    assert(m11.lane_class == LaneClass::DynamicDirectOrFallback);
    assert(m11.is_machine_state);
    assert(m11.has_machine_tick);
    assert(m11.rounded_machine_tick == 120u);
    assert(m11.p2p_relayable);
    assert(resolve_peer_lane(m11, true) == 2u);
    assert(resolve_peer_lane(m11, false) == 1u);

    // Packet 3 (bit 3 in 0x193088) -> FixedChannel1.
    uint8_t pkt3[4] = {0x03u, 0, 0, 0};
    const PacketMeta m3 = classify_packet(pkt3, sizeof(pkt3), relay_tbl, 60.0);
    assert(m3.lane_class == LaneClass::FixedChannel1);
    assert(resolve_peer_lane(m3, false) == 1u);
    assert(resolve_peer_lane(m3, true) == 1u);

    // Packet 0x16 queue-drop flag depends on bit 0 of byte 10 being clear.
    uint8_t pkt22a[12]{};
    pkt22a[0] = 0x16u;
    pkt22a[10] = 0x00u;
    assert(classify_packet(pkt22a, sizeof(pkt22a), relay_tbl, 60.0).queue_drop_eligible);
    pkt22a[10] = 0x01u;
    assert(!classify_packet(pkt22a, sizeof(pkt22a), relay_tbl, 60.0).queue_drop_eligible);
}

static void test_p2p_relay_suppression_16() {
    // Slots 9 and 14 both see each other -> suppress host relay.
    const uint16_t mask9 = static_cast<uint16_t>(1u << 14);
    const uint16_t mask14 = static_cast<uint16_t>(1u << 9);
    assert(should_suppress_relay_16(true, 9, 14, mask9, mask14));
    // Asymmetric -> must NOT suppress.
    assert(!should_suppress_relay_16(true, 9, 14, mask9, 0u));
    assert(!should_suppress_relay_16(true, 9, 14, 0u, mask14));
    // Non-relayable -> must NOT suppress.
    assert(!should_suppress_relay_16(false, 9, 14, mask9, mask14));
    // Out-of-range slot -> must NOT suppress.
    assert(!should_suppress_relay_16(true, 16, 14, 0xFFFFu, 0xFFFFu));
}

static void test_conn_info_cadence() {
    ConnInfoLimiter lim{};
    lim.reset();
    // First call for handle 101 polls immediately.
    assert(lim.should_poll(101u, false, 60u));
    // Next 59 ticks skip.
    for (int i = 0; i < 59; ++i)
        assert(!lim.should_poll(101u, false, 60u));
    // 61st call polls again (1 Hz).
    assert(lim.should_poll(101u, false, 60u));
    // Force flag always polls immediately.
    assert(lim.should_poll(101u, true, 60u));
    // Brand new handle polls immediately.
    assert(lim.should_poll(202u, false, 60u));
    assert(lim.skipped_calls == 59u);
}

static void test_buffer_estimators() {
    assert(estimate_save_reserve_bytes(0, 0) == 256u * 1024u);
    assert(estimate_save_reserve_bytes(10u * 1024u * 1024u, 256u * 1024u)
           == 10u * 1024u * 1024u + 1024u * 1024u + 256u * 1024u);
    assert(estimate_save_reserve_bytes(500u * 1024u * 1024u, 500u * 1024u * 1024u)
           == 128u * 1024u * 1024u);
    assert(estimate_bed_packet_bytes(0, 0) == 256u);
    assert(estimate_bed_packet_bytes(10, 500) == 16u + 1280u + 12000u);
}

int main() {
    test_send_rate_scaling();
    test_packet_classification();
    test_p2p_relay_suppression_16();
    test_conn_info_cadence();
    test_buffer_estimators();
    std::printf("core-mp-optimizations unit tests passed.\n");
    return 0;
}
