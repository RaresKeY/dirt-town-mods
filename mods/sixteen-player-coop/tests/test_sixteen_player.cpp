/* Host-side C++20 unit tests for Dirt Town 16-Player Co-op.
 * Build & run with AddressSanitizer + UndefinedBehaviorSanitizer.
 */

#include "../src/sixteen_player.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace dt_sixteen_player;

static void test_slot_routing_disjoint() {
    for (uint32_t s = 0; s < 8u; ++s) {
        const BankRoute r = route_slot(s);
        assert(r.kind == BankKind::Base);
        assert(r.index == s);
    }
    for (uint32_t s = 8u; s < 16u; ++s) {
        const BankRoute r = route_slot(s);
        assert(r.kind == BankKind::Extended);
        assert(r.index == s - 8u);
    }
    for (uint32_t s = 16u; s < 32u; ++s) {
        const BankRoute r = route_slot(s);
        assert(r.kind == BankKind::OutOfRange);
    }
}

static void test_rbtree_header_empty() {
    RbTreeHeader h{};
    init_empty_rbtree(h);
    assert(h.parent == nullptr);
    assert(h.left == &h.color);
    assert(h.right == &h.color);
    assert(h.node_count == 0u);
}

static void test_replay_window_monotonic_and_dedup() {
    ReplayWindow w{};
    reset_replay_window(w);
    assert(w.active == 0u);
    // First packet initializes window and is accepted.
    assert(replay_window_accept_ref(w, 100u));
    assert(w.active == 1u && w.high_seq == 100u);
    // Duplicate rejected.
    assert(!replay_window_accept_ref(w, 100u));
    // Newer packet advances high-water mark.
    assert(replay_window_accept_ref(w, 105u));
    assert(w.high_seq == 105u);
    // Out-of-order unseen packet inside 1024-bit window accepted once, then rejected.
    assert(replay_window_accept_ref(w, 103u));
    assert(!replay_window_accept_ref(w, 103u));
    // Original packet 100 still marked seen -> rejected.
    assert(!replay_window_accept_ref(w, 100u));
    // Packet older than 1024 ticks behind high-water rejected.
    assert(replay_window_accept_ref(w, 2000u));
    assert(!replay_window_accept_ref(w, 900u));
}

static void test_p2p_client_dedup_16() {
    const uint16_t mask = static_cast<uint16_t>((1u << 3) | (1u << 11) | (1u << 15));
    // Direct peers reject host-relayed copies of relayable packets.
    assert(!client_should_accept_relayed_16(true, mask, 3u));
    assert(!client_should_accept_relayed_16(true, mask, 11u));
    assert(!client_should_accept_relayed_16(true, mask, 15u));
    // Non-direct peers accept host-relayed copies.
    assert(client_should_accept_relayed_16(true, mask, 0u));
    assert(client_should_accept_relayed_16(true, mask, 8u));
    assert(client_should_accept_relayed_16(true, mask, 14u));
    // Non-relayable packets always accepted from host.
    assert(client_should_accept_relayed_16(false, mask, 11u));
}

static void test_avatar_name_sso_fix() {
    const char* expected[7] = {
        "avatar 10", "avatar 11", "avatar 12", "avatar 13",
        "avatar 14", "avatar 15", "avatar 16"
    };
    for (int i = 0; i < 7; ++i) {
        char sso[16]{};
        std::memcpy(sso, "avatar ", 7);
        sso[7] = static_cast<char>(':' + i);
        sso[8] = '\0';
        size_t len = 8u;
        assert(fix_avatar_name_sso(sso, len));
        assert(len == 9u);
        assert(std::strcmp(sso, expected[i]) == 0);
    }
    // "avatar 2".."avatar 9" must not be altered.
    char ok9[16] = "avatar 9";
    size_t len9 = 8u;
    assert(!fix_avatar_name_sso(ok9, len9));
    assert(std::strcmp(ok9, "avatar 9") == 0);
}

static void test_extended_tables_isolation_and_clear() {
    ExtendedTables tbl{};
    tbl.clear_all();
    for (uint32_t i = 0; i < kExtSlots; ++i) {
        assert(tbl.steam_ids[i] == 0u);
        assert(tbl.hold_pairs[i].machine_idx == -1 && tbl.hold_pairs[i].part_idx == -1);
    }

    // Write distinct values for slots 8 and 15.
    tbl.steam_ids[0] = 0x1111111111111111ull;
    tbl.steam_ids[7] = 0xFFFFFFFFFFFFFFFFull;
    tbl.hold_pairs[0] = {12, 3};
    tbl.hold_pairs[7] = {44, 1};
    tbl.bed_grain_mass[5][0] = 12.5f;
    tbl.bed_grain_mass[5][7] = 7.25f;
    assert(std::fabs(tbl.extra_grain_sum(5u) - 19.75f) < 1e-6f);

    // Clearing slot 8 must NOT disturb slot 15.
    tbl.clear_slot(8u);
    assert(tbl.steam_ids[0] == 0u);
    assert(tbl.hold_pairs[0].machine_idx == -1);
    assert(tbl.steam_ids[7] == 0xFFFFFFFFFFFFFFFFull);
    assert(tbl.hold_pairs[7].machine_idx == 44);
    assert(std::fabs(tbl.extra_grain_sum(5u) - 7.25f) < 1e-6f);

    // Clearing slot 3 (base bank) is a no-op on extended tables.
    tbl.clear_slot(3u);
    assert(tbl.steam_ids[7] == 0xFFFFFFFFFFFFFFFFull);
}

int main() {
    test_slot_routing_disjoint();
    test_rbtree_header_empty();
    test_replay_window_monotonic_and_dedup();
    test_p2p_client_dedup_16();
    test_avatar_name_sso_fix();
    test_extended_tables_isolation_and_clear();
    std::printf("sixteen-player-coop unit tests passed.\n");
    return 0;
}
