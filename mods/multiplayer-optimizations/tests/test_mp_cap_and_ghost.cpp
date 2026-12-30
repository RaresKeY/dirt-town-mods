/* Host-side C++20 unit tests, differential oracles, and deterministic microbenchmarks
 * for Dirt Town 16-Player Cap, Wire Extensions (0xF1/0xF2), and Ghost/Machine-State
 * Optimizations.
 *
 * Build & run with ASan + UBSan:
 *   clang++ -std=c++20 -O2 -mf16c -Wall -Wextra -Werror -fsanitize=address,undefined \
 *     -DDT_MP_OPT_HOST_TEST -I<src_dir> test_mp_cap_and_ghost.cpp -o /tmp/test_mp_cap_and_ghost
 */

#include "mp_cap_16p.h"
#include "mp_chain_net_opt.h"
#include "mp_ghost_state_opt.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <new>
#include <vector>

using namespace dt_mp_opt;

// Global allocation counter to assert 0 heap allocations in hot zero-alloc paths.
static std::atomic<uint64_t> g_heap_alloc_count{0u};

__attribute__((noinline)) void* operator new(size_t sz) {
    g_heap_alloc_count.fetch_add(1u, std::memory_order_relaxed);
    void* p = std::malloc(sz ? sz : 1u);
    if (!p)
        throw std::bad_alloc();
    return p;
}

__attribute__((noinline)) void operator delete(void* p) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete(void* p, size_t) noexcept {
    std::free(p);
}

namespace {

struct XorShift64 {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    uint64_t next_u64() {
        uint64_t x = s;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        s = x;
        return x;
    }
    uint32_t next_u32() { return static_cast<uint32_t>(next_u64()); }
    uint8_t next_u8() { return static_cast<uint8_t>(next_u64()); }
};

// Direct line-for-line reference oracle of stock f32 -> f16 (0x6FD9C0).
uint16_t stock_f32_to_f16_oracle(float f) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, 4u);
    const uint32_t mag = bits & 0x7FFFFFFFu;
    const uint32_t sign = (bits >> 16) & 0x8000u;
    if (mag > 0x7F7FFFFFu) {
        return static_cast<uint16_t>(((mag != 0x7F800000u ? 1u : 0u) << 9) | sign | 0x7C00u);
    }
    if (mag < 0x477FF000u) {
        if (mag < 0x38800000u) {
            if (mag > 0x32FFFFFFu) {
                uint32_t mant = (bits & 0x7FFFFFu) | 0x800000u;
                const uint32_t exp = mag >> 23;
                const uint32_t sh = (0x7Eu - exp) & 31u;
                uint32_t q = mant >> sh;
                const uint32_t rem = mant & ~(~0u << sh);
                const uint32_t half = 1u << ((0x7Du - exp) & 31u);
                if (rem > half || (rem == half && (q & 1u) != 0u))
                    ++q;
                return static_cast<uint16_t>(q | sign);
            }
            return static_cast<uint16_t>(sign);
        }
        return static_cast<uint16_t>(((mag + 0xC8000FFFu + ((mag >> 13) & 1u)) >> 13) | sign);
    }
    return static_cast<uint16_t>(sign | 0x7C00u);
}

// Direct line-for-line reference oracle of stock f16 -> f32 (0x6FE0A0).
float stock_f16_to_f32_oracle(uint16_t h) {
    const uint32_t exp = (static_cast<uint32_t>(h) >> 10) & 0x1Fu;
    const uint32_t mant = static_cast<uint32_t>(h) & 0x3FFu;
    if (exp == 0u && mant != 0u) {
        float v = std::ldexp(static_cast<float>(mant), -24);
        if ((h & 0x8000u) != 0u)
            v = -v;
        return v;
    }
    uint32_t out_bits = static_cast<uint32_t>(h & 0x8000u) << 16;
    if (exp == 31u) {
        out_bits |= 0x7F800000u | (mant << 13);
    } else if (exp != 0u) {
        out_bits |= ((exp + 0x70u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &out_bits, 4u);
    return out;
}

// Stock multi-pass heap-allocating 0x0B ghost serializer oracle (matching 0x70C230).
void stock_ghost_0b_oracle(
    const uint8_t* msg_hdr,
    const uint8_t* grains_aos,
    size_t count,
    std::vector<uint8_t>& out_hdr_vec,
    std::vector<uint8_t>& out_soa_vec
) {
    out_hdr_vec.clear();
    out_hdr_vec.push_back(0x0Bu);
    for (size_t i = 0; i < 4u; ++i) out_hdr_vec.push_back(msg_hdr[i]);
    for (size_t i = 0; i < 4u; ++i) out_hdr_vec.push_back(msg_hdr[4u + i]);
    out_hdr_vec.push_back(msg_hdr[8]);
    out_hdr_vec.push_back(msg_hdr[9]);
    out_hdr_vec.push_back(msg_hdr[10]);
    for (size_t i = 0; i < 4u; ++i) out_hdr_vec.push_back(msg_hdr[0x0Cu + i]);
    for (size_t i = 0; i < 12u; ++i) out_hdr_vec.push_back(msg_hdr[0x10u + i]);

    // Stock does unreserved vector growth across 8 separate byte-plane passes.
    std::vector<uint8_t> soa;
    soa.resize(2u);
    soa[0] = static_cast<uint8_t>(count & 0xFFu);
    soa[1] = static_cast<uint8_t>((count >> 8) & 0xFFu);
    for (size_t plane = 0; plane < 8u; ++plane) {
        for (size_t i = 0; i < count; ++i)
            soa.push_back(grains_aos[i * 8u + plane]);
    }
    out_soa_vec = std::move(soa);
}

// Stock two-pass 0x05 machine-state serializer oracle (matching 0x70E0A0, excluding rigid body body-encode).
void stock_mach05_oracle(
    const uint8_t* msg,
    bool full_precision,
    std::vector<uint8_t>& out
) {
    auto push_u8 = [&](uint8_t v) { out.push_back(v); };
    auto push_u16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    };
    auto push_u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto push_u64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };

    out.clear();
    push_u8(0x05u);
    push_u8(msg[0x00u]);
    push_u16(static_cast<uint16_t>(read_u32_le(msg + 0x04u) & 0xFFFFu));
    push_u32(read_u32_le(msg + 0x08u));
    push_u8(msg[0x0Cu]);

    const uint32_t body_count = mach05_active_body_count(msg);
    push_u8(static_cast<uint8_t>((static_cast<uint32_t>(msg[0x27Cu]) << 6) |
                                 (full_precision ? 0x80u : 0x00u) |
                                 body_count));

    // In host differential tests we compare raw body bytes for full_precision, and deterministic
    // placeholder body tag for compressed mode (runtime delegates bodies directly to stock 0x70DBB0).
    if (body_count != 0u) {
        if (full_precision) {
            for (size_t i = 0; i < static_cast<size_t>(body_count) * 0x40u; ++i)
                push_u8(msg[0x10u + i]);
        } else {
            for (uint32_t b = 0; b < body_count; ++b)
                push_u8(static_cast<uint8_t>(0xA0u + b));
        }
    }

    // 20-float block (stock two-pass: converts every float TWICE!).
    if (full_precision) {
        for (size_t i = 0; i < 20u * 4u; ++i)
            push_u8(msg[0x150u + i]);
    } else {
        uint32_t mask = 0u;
        for (uint32_t i = 0; i < 20u; ++i) {
            float f = 0.0f;
            std::memcpy(&f, msg + 0x150u + i * 4u, 4u);
            const uint16_t h = stock_f32_to_f16_oracle(f);
            const float rt = stock_f16_to_f32_oracle(h);
            const float diff = std::fabs(rt - f);
            if (!(diff <= 0.001f))
                mask |= (1u << i);
        }
        push_u32(mask);
        for (uint32_t i = 0; i < 20u; ++i) {
            if (((mask >> i) & 1u) != 0u) {
                for (size_t k = 0; k < 4u; ++k) push_u8(msg[0x150u + i * 4u + k]);
            } else {
                float f = 0.0f;
                std::memcpy(&f, msg + 0x150u + i * 4u, 4u);
                push_u16(stock_f32_to_f16_oracle(f));
            }
        }
    }

    // 32-slot bitmasks & byte arrays.
    const uint8_t* arr_a = msg + 0x234u;
    const uint8_t* arr_b = msg + 0x254u;
    const uint32_t bits0 = read_u32_le(msg + 0x274u);
    const uint32_t bits1 = read_u32_le(msg + 0x278u);
    uint32_t count = 0u;
    for (int i = 31; i >= 0; --i) {
        const uint32_t ui = static_cast<uint32_t>(i);
        if (((bits0 >> ui) & 1u) || ((bits1 >> ui) & 1u) || arr_a[ui] != 0u || arr_b[ui] != 0u) {
            count = ui + 1u;
            break;
        }
    }
    const uint32_t byte_count = (count + 7u) >> 3;
    bool has_a = false, has_b = false;
    for (uint32_t i = 0; i < count; ++i) {
        if (arr_a[i] != 0u) has_a = true;
        if (arr_b[i] != 0u) has_b = true;
    }
    push_u8(static_cast<uint8_t>((has_b ? 0x80u : 0u) | (has_a ? 0x40u : 0u) | count));
    for (uint32_t b = 0; b < byte_count; ++b) push_u8(static_cast<uint8_t>((bits0 >> (b * 8u)) & 0xFFu));
    for (uint32_t b = 0; b < byte_count; ++b) push_u8(static_cast<uint8_t>((bits1 >> (b * 8u)) & 0xFFu));
    if (has_a) {
        for (uint32_t i = 0; i < count; ++i) push_u8(arr_a[i]);
    }
    if (has_b) {
        for (uint32_t i = 0; i < count; ++i) push_u8(arr_b[i]);
    }

    // Optional trailing 37-float block when flags bit 2 is set.
    if ((msg[0x0Cu] & 0x04u) != 0u) {
        if (full_precision) {
            for (size_t i = 0; i < 37u * 4u; ++i) push_u8(msg[0x1A0u + i]);
        } else {
            uint64_t mask64 = 0ull;
            for (uint32_t i = 0; i < 37u; ++i) {
                float f = 0.0f;
                std::memcpy(&f, msg + 0x1A0u + i * 4u, 4u);
                const uint16_t h = stock_f32_to_f16_oracle(f);
                const float rt = stock_f16_to_f32_oracle(h);
                if (!(std::fabs(rt - f) <= 0.001f))
                    mask64 |= (1ull << i);
            }
            push_u64(mask64);
            for (uint32_t i = 0; i < 37u; ++i) {
                if (((mask64 >> i) & 1ull) != 0ull) {
                    for (size_t k = 0; k < 4u; ++k) push_u8(msg[0x1A0u + i * 4u + k]);
                } else {
                    float f = 0.0f;
                    std::memcpy(&f, msg + 0x1A0u + i * 4u, 4u);
                    push_u16(stock_f32_to_f16_oracle(f));
                }
            }
        }
    }
}

void test_build_layouts_and_relay_bounds() {
    constexpr auto previous = net_offsets_for(MpGameBuild::Build27314317);
    constexpr auto current = net_offsets_for(MpGameBuild::Build27366926);
    constexpr auto staging = net_offsets_for(MpGameBuild::Build27397682);
    constexpr auto staging_new = net_offsets_for(MpGameBuild::Build27427751);
    constexpr auto staging_latest = net_offsets_for(MpGameBuild::Build27489676);
    constexpr auto public_build = net_offsets_for(MpGameBuild::Build27535554);
    constexpr auto staging4 = net_offsets_for(MpGameBuild::Build27601761);
    static_assert(previous.peers_begin == 0x1440 && previous.peer_queue == 0x130);
    static_assert(previous.peer_terrain_set == 0x290 && previous.peer_backoff == 0x31C);
    static_assert(current.relay_table_size == 0x35 && staging.relay_table_size == 0x3A
                  && staging_new.relay_table_size == 0x3A && staging_latest.relay_table_size == 0x3A
                  && public_build.relay_table_size == 0x3A && staging4.relay_table_size == 0x3A);
    static_assert(kStockMaxDispatchOpcode == staging.relay_table_size);
    for (const auto& offsets : {current, staging, staging_new, staging_latest, public_build, staging4}) {
        assert(offsets.peers_begin == 0x1460 && offsets.peers_end == 0x1468);
        assert(offsets.tick_div == 0x15B8 && offsets.last_status_tick == 0x1618);
        assert(offsets.stat_slot_base == 0x1798 && offsets.is_host == 0x1BBC);
        assert(offsets.peer_queue == 0x140 && offsets.peer_terrain_set == 0x2A0 && offsets.peer_backoff == 0x32C);
    }
    for (const auto& offsets : {previous, current, staging, staging_new, staging_latest, public_build, staging4}) {
        std::vector<uint8_t> table(offsets.relay_table_size, 1u);
        for (unsigned op = 0; op <= 255; ++op) {
            const uint8_t packet = static_cast<uint8_t>(op);
            const auto meta = classify_packet(&packet, 1u, table.data(), 60.0, offsets.relay_table_size);
            assert(meta.p2p_relayable == (op >= 1u && op <= offsets.relay_table_size));
        }
    }
}

void test_fifth_peer_transitions() {
    struct Peer { uint64_t unused; int32_t slot; };
    Peer a{0, 1}, b{0, 2}, c{0, 3}, d{0, -1}, host{0, 0};
    uint8_t* peers[] = {reinterpret_cast<uint8_t*>(&a), nullptr, reinterpret_cast<uint8_t*>(&b),
                        reinterpret_cast<uint8_t*>(&c), reinterpret_cast<uint8_t*>(&d)};
    JoinTrace trace{};
    char line[128]{};
    unsigned logged = 0;
    auto log = [&](const char* msg) {
        assert(std::strlen(msg) < sizeof(line));
        std::strcpy(line, msg);
        ++logged;
    };
    auto observe = [&](unsigned count) { trace.observe(join_snapshot(true, 0, peers, peers + count), log); };
    observe(4);
    observe(4);
    assert(logged == 1 && std::strcmp(line, "join role=H local=0 peers=-123------------ pending=0 duplicate=0 invalid=0") == 0);
    observe(5);
    assert(logged == 2 && std::strstr(line, "pending=1"));
    observe(4); // Attempt ended without an assigned slot.
    assert(logged == 3 && std::strstr(line, "pending=0"));

    MpSharedState state{};
    state.peer_p2p_mask16[2] = 0x0Au;
    state.peer_ext_p2p_capable[3] = 1;
    state.peer_f2_synced[3] = 1;
    state.peer_queued_bytes[3] = 42;
    clear_shared_state_for_slot(state, 3);
    assert(state.peer_p2p_mask16[2] == 2 && !state.peer_ext_p2p_capable[3]);
    assert(!state.peer_f2_synced[3] && !state.peer_queued_bytes[3]);
    observe(3);
    assert(std::strstr(line, "peers=-12-------------"));
    d.slot = 3;
    peers[3] = reinterpret_cast<uint8_t*>(&d);
    observe(4);
    assert(std::strstr(line, "peers=-123------------"));
    c.slot = 4;
    peers[4] = reinterpret_cast<uint8_t*>(&c);
    observe(5);
    assert(logged == 6 && std::strstr(line, "peers=-1234-----------"));
    assert(route_slot(4).kind == BankKind::Base && route_slot(4).index == 4);
    state.peer_p2p_mask16[3] = 0x12;
    state.peer_f2_synced[4] = 1;
    clear_shared_state_for_slot(state, 4);
    assert(state.peer_p2p_mask16[3] == 2 && !state.peer_f2_synced[4]);

    peers[4] = reinterpret_cast<uint8_t*>(&host);
    trace.observe(join_snapshot(false, 4, peers, peers + 5), log);
    assert(std::strcmp(line, "join role=C local=4 peers=0123------------ pending=0 duplicate=0 invalid=0") == 0);
    a.slot = 15;
    b.slot = 15;
    d.slot = 16;
    trace.observe(join_snapshot(false, UINT32_MAX, peers, peers + 5), log);
    assert(std::strcmp(line, "join role=C local=? peers=0--------------F pending=0 duplicate=1 invalid=1") == 0);
    for (unsigned i = 0; i < 2 * JoinTrace::limit; ++i)
        observe(i % 2);
    assert(logged == JoinTrace::limit + 1);
    trace = {};
    observe(0);
    assert(logged == JoinTrace::limit + 2);
}

void test_16p_tables_and_routing() {
    for (uint32_t s = 0; s < 8u; ++s) {
        const BankRoute r = route_slot(s);
        assert(r.kind == BankKind::Base && r.index == s);
    }
    for (uint32_t s = 8u; s < 16u; ++s) {
        const BankRoute r = route_slot(s);
        assert(r.kind == BankKind::Extended && r.index == s - 8u);
    }
    for (uint32_t s = 16u; s < 32u; ++s) {
        assert(route_slot(s).kind == BankKind::OutOfRange);
    }

    RbTreeHeader h{};
    init_empty_rbtree(h);
    assert(h.parent == nullptr && h.left == &h.color && h.right == &h.color && h.node_count == 0u);

    ReplayWindow w{};
    reset_replay_window(w);
    assert(replay_window_accept_ref(w, 100u));
    assert(!replay_window_accept_ref(w, 100u));
    assert(replay_window_accept_ref(w, 105u));
    assert(replay_window_accept_ref(w, 103u));
    assert(!replay_window_accept_ref(w, 103u));
    assert(!replay_window_accept_ref(w, 100u));
    assert(replay_window_accept_ref(w, 2000u));
    assert(!replay_window_accept_ref(w, 900u));
    // Regression: diff == INT32_MIN (seq == high_seq ^ 0x80000000u) must reject with zero signed-negation UB.
    assert(!replay_window_accept_ref(w, 2000u ^ 0x80000000u));

    // Avatar 2-digit SSO rewrite.
    const char* exp_names[7] = {
        "avatar 10", "avatar 11", "avatar 12", "avatar 13", "avatar 14", "avatar 15", "avatar 16"
    };
    for (int i = 0; i < 7; ++i) {
        char sso[16]{};
        std::memcpy(sso, "avatar ", 7u);
        sso[7] = static_cast<char>(':' + i);
        size_t len = 8u;
        assert(fix_avatar_name_sso(sso, len));
        assert(len == 9u && std::strcmp(sso, exp_names[i]) == 0);
    }
    char ok9[16] = "avatar 9";
    size_t len9 = 8u;
    assert(!fix_avatar_name_sso(ok9, len9) && std::strcmp(ok9, "avatar 9") == 0);
    // Staging 27267753+ renamed "avatar " -> "walker_".
    const char* exp_walkers[7] = {
        "walker_10", "walker_11", "walker_12", "walker_13", "walker_14", "walker_15", "walker_16"
    };
    for (int i = 0; i < 7; ++i) {
        char sso[16]{};
        std::memcpy(sso, "walker_", 7u);
        sso[7] = static_cast<char>(':' + i);
        size_t len = 8u;
        assert(fix_avatar_name_sso(sso, len));
        assert(len == 9u && std::strcmp(sso, exp_walkers[i]) == 0);
    }
    char okw9[16] = "walker_9";
    size_t lenw9 = 8u;
    assert(!fix_avatar_name_sso(okw9, lenw9) && std::strcmp(okw9, "walker_9") == 0);

    ExtendedTables tbl{};
    tbl.clear_all();
    tbl.steam_ids[0] = 0x1111111111111111ull;
    tbl.steam_ids[7] = 0xFFFFFFFFFFFFFFFFull;
    tbl.hold_pairs[0] = {12, 3};
    tbl.hold_pairs[7] = {44, 1};
    tbl.bed_grain_mass[5][0] = 12.5f;
    tbl.bed_grain_mass[5][7] = 7.25f;
    assert(std::fabs(tbl.extra_grain_sum(5u) - 19.75f) < 1e-6f);
    tbl.clear_slot(8u);
    assert(tbl.steam_ids[0] == 0u && tbl.hold_pairs[0].machine_idx == -1);
    assert(tbl.steam_ids[7] == 0xFFFFFFFFFFFFFFFFull && tbl.hold_pairs[7].machine_idx == 44);
    assert(std::fabs(tbl.extra_grain_sum(5u) - 7.25f) < 1e-6f);
}

void test_16p_hold_pairs_and_steam_ids_readers() {
    HoldPair base_hp[kBaseSlots];
    HoldPair ext_hp[kExtSlots];
    for (uint32_t i = 0u; i < kBaseSlots; ++i) {
        base_hp[i] = {-1, -1};
        ext_hp[i] = {-1, -1};
    }

    // 16-slot write & read parity across base [0..7], extended [8..15], and OOB rejections.
    for (uint32_t s = 0u; s < kMaxPlayers; ++s) {
        assert(write_hold_pair_16(base_hp, ext_hp, s, {static_cast<int32_t>(100 + s), static_cast<int32_t>(s)}));
    }
    assert(!write_hold_pair_16(base_hp, ext_hp, 16u, {999, 9}));
    for (uint32_t s = 0u; s < kMaxPlayers; ++s) {
        const HoldPair hp = read_hold_pair_16(base_hp, ext_hp, s);
        assert(hp.machine_idx == static_cast<int32_t>(100 + s));
        assert(hp.part_idx == static_cast<int32_t>(s));
    }
    const HoldPair oob = read_hold_pair_16(base_hp, ext_hp, 16u);
    assert(oob.machine_idx == -1 && oob.part_idx == -1);

    // HP1: FNV-1a 64-bit state hash folds slots 8..15 identically to a single 16-slot pass.
    constexpr uint64_t kSeed = 0xCBF29CE484222325ull;
    const uint64_t h_base = fold_hold_pairs_hash(kSeed, base_hp, kBaseSlots);
    const uint64_t h_split = fold_hold_pairs_hash(h_base, ext_hp, kExtSlots);
    HoldPair all16[kMaxPlayers];
    for (uint32_t i = 0u; i < kBaseSlots; ++i) {
        all16[i] = base_hp[i];
        all16[kBaseSlots + i] = ext_hp[i];
    }
    const uint64_t h_flat = fold_hold_pairs_hash(kSeed, all16, kMaxPlayers);
    assert(h_split == h_flat);
    // Changing slot 14's held part must perturb the state hash!
    ext_hp[6] = {555, 2};
    assert(fold_hold_pairs_hash(h_base, ext_hp, kExtSlots) != h_flat);

    // HP2: Remote-hold matcher sees slots 8..15 and skips local_slot cleanly.
    assert(any_other_slot_holds_pair(base_hp, ext_hp, 0, 555, 2));   // host sees slot 14 holding (555, 2)
    assert(any_other_slot_holds_pair(base_hp, ext_hp, 9, 555, 2));   // slot 9 sees slot 14 holding (555, 2)
    assert(!any_other_slot_holds_pair(base_hp, ext_hp, 14, 555, 2)); // slot 14 skips its own hold!
    assert(!any_other_slot_holds_pair(base_hp, ext_hp, 0, 555, 3));  // mismatched part_idx -> false
    assert(any_other_slot_holds_pair(base_hp, ext_hp, 14, 100, 0));  // slot 14 sees host slot 0 holding (100, 0)

    // SID1..SID4: Ban UI/backend, net peer status lookup, and world-reload snapshot/restore across 0..15.
    uint64_t base_sid[kBaseSlots]{};
    uint64_t ext_sid[kExtSlots]{};
    uint64_t snap_sid[kExtSlots]{};
    for (uint32_t s = 0u; s < kBaseSlots; ++s) {
        base_sid[s] = 76561198000000000ull + s;
        ext_sid[s] = 76561198000000100ull + s;
    }
    ext_sid[3] = 0ull; // slot 11 empty

    for (uint32_t s = 0u; s < kMaxPlayers; ++s) {
        const uint64_t sid = read_steam_id_16(base_sid, ext_sid, s);
        if (s == 11u) {
            assert(sid == 0ull);
            assert(!can_ban_slot_16(base_sid, ext_sid, static_cast<int32_t>(s)));
        } else {
            const uint64_t want = (s < 8u) ? (76561198000000000ull + s) : (76561198000000100ull + (s - 8u));
            assert(sid == want);
            assert(can_ban_slot_16(base_sid, ext_sid, static_cast<int32_t>(s)));
        }
    }
    assert(read_steam_id_16(base_sid, ext_sid, 16u) == 0ull);
    assert(!can_ban_slot_16(base_sid, ext_sid, -1));
    assert(!can_ban_slot_16(base_sid, ext_sid, 16));

    // World reload snapshot -> wipe ext_sid -> restore preserves slots 8..15 exactly.
    snapshot_ext_steam_ids(ext_sid, snap_sid);
    for (uint32_t i = 0u; i < kExtSlots; ++i)
        ext_sid[i] = 0ull;
    assert(!can_ban_slot_16(base_sid, ext_sid, 15));
    restore_ext_steam_ids(snap_sid, ext_sid);
    assert(can_ban_slot_16(base_sid, ext_sid, 15));
    assert(read_steam_id_16(base_sid, ext_sid, 15u) == 76561198000000107ull);
    assert(read_steam_id_16(base_sid, ext_sid, 11u) == 0ull);
}

void test_ext_opcodes_stock_safety() {
    assert(is_stock_safe_ext_opcode(kExtOpP2pMask16));
    assert(is_stock_safe_ext_opcode(kExtOpBedSeq16));
    assert(kExtOpP2pMask16 > 0x31u && kExtOpP2pMask16 >= 0xE0u);
    assert(kExtOpBedSeq16 > 0x31u && kExtOpBedSeq16 >= 0xE0u);
    assert(!is_stock_safe_ext_opcode(0x05u));
    assert(!is_stock_safe_ext_opcode(0x06u));
    assert(!is_stock_safe_ext_opcode(0x08u));
    assert(!is_stock_safe_ext_opcode(0x31u));
}

void test_f1_p2p_sync_and_16bit_relay_suppression() {
    MpSharedState st{};
    clear_shared_state_for_slot(st, -1);

    // High-byte-only changes MUST trigger 0xF1 sync even when low byte is unchanged!
    assert(!should_trigger_p2p_mask_sync(0x0000u, 0x0000u));
    assert(should_trigger_p2p_mask_sync(0x0100u, 0x0000u)); // slot 8 connected
    assert(should_trigger_p2p_mask_sync(0x4005u, 0x0005u)); // slot 14 connected, low byte 0x05 unchanged
    assert(should_trigger_p2p_mask_sync(0x0205u, 0x4205u)); // slot 14 disconnected, low byte unchanged

    // Slot 9 sends 0xF1 reporting direct link to slot 14 (bit 14) + slot 2 (bit 2).
    const uint16_t mask9 = static_cast<uint16_t>((1u << 14) | (1u << 2));
    const ExtP2pMaskPacket pkt9 = make_ext_p2p_mask_packet(mask9);
    uint8_t peer9_lo = 0u;
    assert(apply_incoming_p2p_packet(
        st, 9, &peer9_lo, reinterpret_cast<const uint8_t*>(&pkt9), sizeof(pkt9)));
    assert(st.peer_p2p_mask16[9] == mask9);
    assert(st.peer_ext_p2p_capable[9] == 1u);
    assert(peer9_lo == static_cast<uint8_t>(mask9 & 0xFFu));

    // Slot 14 sends 0xF1 reporting direct link to slot 9 (bit 9).
    const uint16_t mask14 = static_cast<uint16_t>(1u << 9);
    const ExtP2pMaskPacket pkt14 = make_ext_p2p_mask_packet(mask14);
    uint8_t peer14_lo = 0xFFu;
    assert(apply_incoming_p2p_packet(
        st, 14, &peer14_lo, reinterpret_cast<const uint8_t*>(&pkt14), sizeof(pkt14)));
    assert(st.peer_p2p_mask16[14] == mask14);
    assert(st.peer_ext_p2p_capable[14] == 1u);
    assert(peer14_lo == 0u);

    // Zero host relay between slots 9 <-> 14!
    assert(should_suppress_relay_16(true, 9u, 14u, st.peer_p2p_mask16[9], st.peer_p2p_mask16[14]));
    assert(should_suppress_relay_16(true, 14u, 9u, st.peer_p2p_mask16[14], st.peer_p2p_mask16[9]));
    // Self-slot suppression must always be false even if self-bit is set.
    assert(!should_suppress_relay_16(true, 9u, 9u, 0xFFFFu, 0xFFFFu));
    // Non-relayable packet still relayed.
    assert(!should_suppress_relay_16(false, 9u, 14u, st.peer_p2p_mask16[9], st.peer_p2p_mask16[14]));

    // Subsequent stock pkt 0x06 from slot 9 (which only carries low 8 bits) MUST NOT clobber high byte!
    uint8_t pkt6[0x40]{};
    pkt6[0] = 0x06u;
    pkt6[0x3F] = 0x04u;
    assert(!apply_incoming_p2p_packet(st, 9, &peer9_lo, pkt6, sizeof(pkt6)));
    assert(st.peer_p2p_mask16[9] == mask9);

    // Stock 8-bit peer at slot 3 (never sent 0xF1): pkt 0x06 mirrors low byte, high byte stays 0!
    pkt6[0x3F] = 0x5Au;
    assert(!apply_incoming_p2p_packet(st, 3, nullptr, pkt6, sizeof(pkt6)));
    assert(st.peer_ext_p2p_capable[3] == 0u);
    assert(st.peer_p2p_mask16[3] == 0x005Au);

    // Client-side 16-bit dedup filter rejects host-relayed copies from direct slots 11 & 15.
    const uint16_t local_mask = static_cast<uint16_t>((1u << 3) | (1u << 11) | (1u << 15));
    assert(!client_should_accept_relayed_16(true, local_mask, 11u));
    assert(!client_should_accept_relayed_16(true, local_mask, 15u));
    assert(client_should_accept_relayed_16(true, local_mask, 12u));
    assert(client_should_accept_relayed_16(false, local_mask, 11u));

    // Corrupt magic/version 0xF1 must not be consumed.
    ExtP2pMaskPacket bad = pkt9;
    bad.magic = 0x1234u;
    assert(!apply_incoming_p2p_packet(
        st, 9, &peer9_lo, reinterpret_cast<const uint8_t*>(&bad), sizeof(bad)));
}

void test_f2_bed_deposit_reconcile_and_cleanup() {
    MpSharedState host_st{};
    clear_shared_state_for_slot(host_st, -1);

    uint8_t wire[sizeof(ExtBedSeqHeader) + kMaxExtBeds * sizeof(ExtBedSeqEntry)]{};

    // With zero deposits from slots 8..15, 0xF2 encodes 0 bytes (zero wire overhead for <= 8p).
    assert(encode_ext_bed_seq_packet(host_st, wire, sizeof(wire)) == 0u);

    // Reject slots < 8 (handled by stock) and slots >= 16 and bed_idx >= kMaxExtBeds (512).
    static_assert(kMaxExtBeds == kMaxGrainBeds, "ext_bed_seq must match kMaxGrainBeds (512)");
    assert(!ext_bed_deposit_accept(host_st, 0u, 0u, 1u, false));
    assert(!ext_bed_deposit_accept(host_st, 0u, 7u, 1u, false));
    assert(!ext_bed_deposit_accept(host_st, 0u, 16u, 1u, false));
    assert(!ext_bed_deposit_accept(host_st, 0u, 25u, 1u, true));
    assert(!ext_bed_deposit_accept(host_st, kMaxExtBeds, 8u, 1u, false));
    assert(ext_bed_deposit_accept(host_st, 511u, 15u, 1u, false));
    assert(host_st.ext_bed_seq[511][7] == 1u);
    clear_shared_state_for_slot(host_st, -1);

    // Accept monotonic deposits for every slot 8..15 across multiple beds.
    for (uint32_t s = 8u; s < 16u; ++s) {
        assert(ext_bed_deposit_accept(host_st, 3u, s, 1u, false));
        // Duplicate rejected.
        assert(!ext_bed_deposit_accept(host_st, 3u, s, 1u, false));
        // Gap rejected when allow_jump == false.
        assert(!ext_bed_deposit_accept(host_st, 3u, s, 5u, false));
        // Next monotonic seq accepted.
        assert(ext_bed_deposit_accept(host_st, 3u, s, 2u, false));
        // Forward jump accepted when allow_jump == true.
        assert(ext_bed_deposit_accept(host_st, 3u, s, 10u + (s - 8u), true));
        assert(host_st.ext_bed_seq[3][s - 8u] == 10u + (s - 8u));
    }
    assert(ext_bed_deposit_accept(host_st, 42u, 14u, 7u, true));
    assert(host_st.ext_bed_count == 43u);

    // Encode 0xF2: ONLY beds 3 and 42 should be emitted (2 records = 8 + 2*36 = 80 bytes).
    const size_t enc_len = encode_ext_bed_seq_packet(host_st, wire, sizeof(wire));
    assert(enc_len == sizeof(ExtBedSeqHeader) + 2u * sizeof(ExtBedSeqEntry));

    // Decode on client (slot 14) and verify speculative deque drain.
    MpSharedState client_st{};
    clear_shared_state_for_slot(client_st, -1);
    assert(decode_and_apply_ext_bed_seq_packet(client_st, wire, enc_len, true));

    // Verify every slot 8..15 reconciles its exact host-acknowledged seq and drains speculative deque.
    for (uint32_t s = 8u; s < 16u; ++s) {
        uint32_t auth_seq = 0u;
        assert(ext_bed_reconcile_seq(client_st, 3u, s, auth_seq));
        assert(auth_seq == 10u + (s - 8u));

        std::deque<uint32_t> spec_deque;
        for (uint32_t q = 8u; q <= auth_seq + 3u; ++q)
            spec_deque.push_back(q);
        while (!spec_deque.empty() && spec_deque.front() <= auth_seq)
            spec_deque.pop_front();
        assert(spec_deque.size() == 3u);
        assert(spec_deque.front() == auth_seq + 1u);
    }

    uint32_t auth42 = 0u;
    assert(ext_bed_reconcile_seq(client_st, 42u, 14u, auth42));
    assert(auth42 == 7u);
    // Out-of-range local slot rejected by ext_bed_reconcile_seq.
    assert(!ext_bed_reconcile_seq(client_st, 42u, 16u, auth42));

    // Disconnect cleanup for slot 14 clears slot 14 across all beds & P2P/queue state,
    // strips bit 14 from other peers' P2P masks while preserving their other bits, and marks
    // cleared beds dirty so 0xF2 transmits explicit zero resets to clients!
    host_st.peer_p2p_mask16[11] = static_cast<uint16_t>((1u << 14) | (1u << 2));
    host_st.peer_p2p_mask16[14] = static_cast<uint16_t>(1u << 11);
    host_st.peer_ext_p2p_capable[11] = 1u;
    host_st.peer_ext_p2p_capable[14] = 1u;
    host_st.peer_queued_bytes[14] = 64000u;
    host_st.local_p2p_mask16 = static_cast<uint16_t>((1u << 11) | (1u << 14));

    clear_shared_state_for_slot(host_st, 14);
    assert(host_st.peer_p2p_mask16[14] == 0u && host_st.peer_ext_p2p_capable[14] == 0u);
    assert(host_st.peer_queued_bytes[14] == 0u);
    assert(((host_st.local_p2p_mask16 >> 14) & 1u) == 0u);
    assert(((host_st.local_p2p_mask16 >> 11) & 1u) == 1u);
    assert(host_st.ext_bed_seq[3][14 - 8] == 0u && host_st.ext_bed_seq[42][14 - 8] == 0u);
    assert(host_st.ext_bed_seq[3][11 - 8] == 13u);
    assert(host_st.peer_p2p_mask16[11] == static_cast<uint16_t>(1u << 2));
    assert(host_st.ext_bed_zero_dirty[42] == 1u);

    // Bed 42 now has all-zero seq_hi[0..7], yet 0xF2 MUST still transmit it once so clients clear stale seq=7!
    const size_t reset_len = encode_ext_bed_seq_packet(host_st, wire, sizeof(wire));
    assert(reset_len == sizeof(ExtBedSeqHeader) + 2u * sizeof(ExtBedSeqEntry));
    assert(decode_and_apply_ext_bed_seq_packet(client_st, wire, reset_len, true));
    assert(ext_bed_reconcile_seq(client_st, 42u, 14u, auth42) && auth42 == 0u);
    consume_ext_bed_zero_dirty(host_st, wire, reset_len);
    assert(host_st.ext_bed_zero_dirty[42] == 0u);
    assert(host_st.ext_bed_count == 4u); // trimmed trailing clean zero beds back down to bed 3 + 1!
    // Next 0xF2 encodes ONLY bed 3 (bed 42 no longer consumes wire bandwidth).
    const size_t post_reset_len = encode_ext_bed_seq_packet(host_st, wire, sizeof(wire));
    assert(post_reset_len == sizeof(ExtBedSeqHeader) + 1u * sizeof(ExtBedSeqEntry));

    // Delta-only 0xF2: after consuming dirty flags, synced peers receive 0 bytes when idle!
    consume_ext_bed_zero_dirty(host_st, wire, post_reset_len);
    assert(encode_ext_bed_seq_delta_packet(host_st, wire, sizeof(wire)) == 0u);
    // Single deposit on bed 99 marks ONLY bed 99 dirty (delta = 1 record = 44 B; full snapshot = 2 records = 80 B).
    assert(ext_bed_deposit_accept(host_st, 99u, 10u, 1u, false));
    const size_t full_len = encode_ext_bed_seq_packet(host_st, wire, sizeof(wire));
    assert(full_len == sizeof(ExtBedSeqHeader) + 2u * sizeof(ExtBedSeqEntry));
    const size_t delta_len = encode_ext_bed_seq_delta_packet(host_st, wire, sizeof(wire));
    assert(delta_len == sizeof(ExtBedSeqHeader) + 1u * sizeof(ExtBedSeqEntry));
    consume_ext_bed_zero_dirty(host_st, wire, delta_len);
    assert(encode_ext_bed_seq_delta_packet(host_st, wire, sizeof(wire)) == 0u);
}

void test_ghost_0b_stack_soa_differential_oracle() {
    XorShift64 rng{};
    uint8_t msg_hdr[0x20]{};
    uint8_t grains[kGhostMaxGrainsPerPacket * 8u]{};
    uint8_t fast_hdr[kGhostHeaderWireBytes]{};
    uint8_t fast_soa[kGhostSoaMaxBytes]{};
    std::vector<uint8_t> oracle_hdr;
    std::vector<uint8_t> oracle_soa;

    const size_t fixed_counts[] = {0u, 1u, 2u, 3u, 7u, 8u, 15u, 31u, 64u, 119u, 120u};
    for (int trial = 0; trial < 1000; ++trial) {
        const size_t n = (trial < static_cast<int>(sizeof(fixed_counts) / sizeof(fixed_counts[0])))
                       ? fixed_counts[trial]
                       : static_cast<size_t>(rng.next_u32() % (kGhostMaxGrainsPerPacket + 1u));
        for (size_t i = 0; i < sizeof(msg_hdr); ++i)
            msg_hdr[i] = rng.next_u8();
        for (size_t i = 0; i < n * 8u; ++i)
            grains[i] = rng.next_u8();

        stock_ghost_0b_oracle(msg_hdr, grains, n, oracle_hdr, oracle_soa);

        const uint64_t allocs_before = g_heap_alloc_count.load(std::memory_order_relaxed);
        write_ghost_0b_header(msg_hdr, fast_hdr);
        const size_t fast_len = transpose_ghost_aos_to_soa(grains, n, fast_soa);
        const uint64_t allocs_after = g_heap_alloc_count.load(std::memory_order_relaxed);

        assert(allocs_after == allocs_before);
        assert(oracle_hdr.size() == kGhostHeaderWireBytes);
        assert(std::memcmp(fast_hdr, oracle_hdr.data(), kGhostHeaderWireBytes) == 0);
        assert(fast_len == oracle_soa.size());
        assert(std::memcmp(fast_soa, oracle_soa.data(), fast_len) == 0);
    }
}

void test_f16_exhaustive_and_edge_cases() {
    // 1. Exhaustive all 65,536 half-float inputs for f16 -> f32 (soft & F16C).
    for (uint32_t h32 = 0; h32 < 65536u; ++h32) {
        const uint16_t h = static_cast<uint16_t>(h32);
        const uint32_t exp_bits = f32_to_bits(stock_f16_to_f32_oracle(h));
        const uint32_t soft_bits = f32_to_bits(f16_to_f32_soft(h));
        assert(soft_bits == exp_bits);
#if defined(__x86_64__) || defined(_M_X64)
        const uint32_t hw_bits = f32_to_bits(f16_to_f32_f16c(h));
        assert(hw_bits == exp_bits);
#endif
    }

    // 2. Targeted edge cases for f32 -> f16 (soft & F16C).
    const uint32_t edge_bits[] = {
        0x00000000u, 0x80000000u, // +0, -0
        0x00000001u, 0x80000001u, // f32 subnormals
        0x32FFFFFFu, 0xB2FFFFFFu, // just under 2^-25
        0x33000000u, 0xB3000000u, // exact 2^-25 (tie to even -> 0)
        0x33000001u, 0xB3000001u, // just above 2^-25 (-> 1)
        0x33800000u, 0xB3800000u, // 2^-24 (min half subnormal)
        0x33C00000u, 0xB3C00000u, // 1.5 * 2^-24 (tie to even -> 2)
        0x34400000u, 0xB4400000u, // 2.5 * 2^-24 (tie to even -> 2)
        0x387FEFFFu, 0x387FF000u, 0x387FFFFFu, 0x38800000u, // subnormal/normal boundary
        0xB87FEFFFu, 0xB87FF000u, 0xB87FFFFFu, 0xB8800000u,
        f32_to_bits(0.00099f), f32_to_bits(0.001f), f32_to_bits(0.00101f),
        f32_to_bits(-0.00099f), f32_to_bits(-0.001f), f32_to_bits(-0.00101f),
        f32_to_bits(1.0f), f32_to_bits(-1.0f), f32_to_bits(3.14159265f),
        0x477FE000u, 0xC77FE000u, // ±65504.0f (max finite f16)
        0x477FEFFFu, 0xC77FEFFFu, // max f32 rounding to 65504
        0x477FF000u, 0xC77FF000u, // ±65520.0f (overflow boundary -> ±Inf)
        0x47800000u, 0xC7800000u, // ±65536.0f
        0x7F7FFFFFu, 0xFF7FFFFFu, // ±FLT_MAX
        0x7F800000u, 0xFF800000u, // ±Inf
        0x7F800001u, 0xFF800001u, // ±sNaN
        0x7FC00000u, 0xFFC00000u, // ±canonical qNaN
        0x7FC12345u, 0xFFCABCDEu, // ±qNaN with payload
    };
    for (uint32_t b : edge_bits) {
        const float f = bits_to_f32(b);
        const uint16_t exp_h = stock_f32_to_f16_oracle(f);
        assert(f32_to_f16_soft(f) == exp_h);
#if defined(__x86_64__) || defined(_M_X64)
        assert(f32_to_f16_f16c(f) == exp_h);
#endif
    }

    // 3. 200,000 random float32 bit patterns covering every exponent & mantissa bucket.
    XorShift64 rng{0x123456789ABCDEF0ull};
    for (int i = 0; i < 200000; ++i) {
        uint32_t b = rng.next_u32();
        if ((i & 3) == 0) {
            // Focus extra density in the f16 subnormal & boundary exponents (100..145).
            const uint32_t sign = (b & 1u) << 31;
            const uint32_t exp = 100u + ((b >> 1) % 46u);
            const uint32_t mant = (b >> 9) & 0x7FFFFFu;
            b = sign | (exp << 23) | mant;
        }
        const float f = bits_to_f32(b);
        const uint16_t exp_h = stock_f32_to_f16_oracle(f);
        assert(f32_to_f16_soft(f) == exp_h);
#if defined(__x86_64__) || defined(_M_X64)
        assert(f32_to_f16_f16c(f) == exp_h);
#endif
    }
}

void test_mach05_single_pass_parity_and_zero_alloc() {
    XorShift64 rng{0xCAFEBABE01234567ull};
    uint8_t msg[0x280]{};
    uint8_t buf[kMachPkt05ReserveBytes]{};
    std::vector<uint8_t> oracle;

    const float tricky_floats[] = {
        0.0f, -0.0f, 0.00099f, 0.001f, 0.00101f, -0.00099f, -0.00101f,
        1.5f, 123.456f, 65504.0f, -65504.0f, 65520.0f, 100000.0f,
        bits_to_f32(0x7F800000u), bits_to_f32(0xFF800000u), bits_to_f32(0x7FC12345u),
        bits_to_f32(0x33800000u), bits_to_f32(0x387FFFFFu),
    };
    constexpr size_t kNumTricky = sizeof(tricky_floats) / sizeof(tricky_floats[0]);

    for (int trial = 0; trial < 500; ++trial) {
        std::memset(msg, 0, sizeof(msg));
        msg[0x00u] = rng.next_u8();
        const uint32_t seq = rng.next_u32();
        const uint32_t tick = rng.next_u32();
        std::memcpy(msg + 0x04u, &seq, 4u);
        std::memcpy(msg + 0x08u, &tick, 4u);
        msg[0x0Cu] = static_cast<uint8_t>((trial & 1) ? 0x04u : 0x00u);
        msg[0x27Cu] = static_cast<uint8_t>(trial % 2);

        // Set identity bodies for b >= active_bodies.
        const uint32_t active_bodies = static_cast<uint32_t>(trial % 6);
        for (uint32_t b = 0; b < 5u; ++b) {
            uint8_t* bp = msg + 0x10u + b * 0x40u;
            if (b < active_bodies) {
                for (size_t k = 0; k < 0x40u; ++k) bp[k] = rng.next_u8();
                bp[0] |= 1u; // guarantee non-identity
            } else {
                const uint64_t qw = 0x3F80000000000000ull;
                std::memcpy(bp + 0x20u, &qw, 8u);
            }
        }

        // Populate 20-float and 37-float blocks with mix of tricky edge cases and random floats.
        for (uint32_t i = 0; i < 57u; ++i) {
            float f = 0.0f;
            if ((rng.next_u32() & 3u) == 0u) {
                f = tricky_floats[rng.next_u32() % kNumTricky];
            } else {
                const int32_t r = static_cast<int32_t>(rng.next_u32() % 200000u) - 100000;
                f = static_cast<float>(r) * 0.00125f;
            }
            std::memcpy(msg + 0x150u + i * 4u, &f, 4u);
        }

        // Populate bitmasks and arrays (including count==0 case on trial % 17 == 0).
        if ((trial % 17) != 0) {
            const uint32_t b0 = (rng.next_u32() & 1u) ? rng.next_u32() : 0u;
            const uint32_t b1 = (rng.next_u32() & 1u) ? rng.next_u32() : 0u;
            std::memcpy(msg + 0x274u, &b0, 4u);
            std::memcpy(msg + 0x278u, &b1, 4u);
            const uint32_t n_a = rng.next_u32() % 33u;
            const uint32_t n_b = rng.next_u32() % 33u;
            for (uint32_t i = 0; i < n_a; ++i) msg[0x234u + i] = rng.next_u8();
            for (uint32_t i = 0; i < n_b; ++i) msg[0x254u + i] = rng.next_u8();
        }

        for (int full_i = 0; full_i < 2; ++full_i) {
            const bool full = (full_i != 0);
            stock_mach05_oracle(msg, full, oracle);

            for (int hw_i = 0; hw_i < 2; ++hw_i) {
                const bool use_f16c = (hw_i != 0);
                const uint64_t allocs_before = g_heap_alloc_count.load(std::memory_order_relaxed);
                size_t pos = 0u;
                const uint32_t bc = mach05_write_prefix(msg, full, buf, pos);
                assert(bc == active_bodies);
                if (bc != 0u) {
                    if (full) {
                        append_raw_bytes(buf, pos, msg + 0x10u, static_cast<size_t>(bc) * 0x40u);
                    } else {
                        for (uint32_t b = 0; b < bc; ++b)
                            append_u8(buf, pos, static_cast<uint8_t>(0xA0u + b));
                    }
                }
                mach05_write_post_bodies(msg, full, use_f16c, buf, pos);
                const uint64_t allocs_after = g_heap_alloc_count.load(std::memory_order_relaxed);

                assert(allocs_after == allocs_before);
                assert(pos <= sizeof(buf));
                assert(pos == oracle.size());
                assert(std::memcmp(buf, oracle.data(), pos) == 0);
            }
        }
    }
}

void test_transport_backoff_budget_and_shedding() {
    // 1. Send rate scaling bounds + TFRC-preserving SendRateMin < SendRateMax invariants.
    assert(compute_scaled_send_rate_kbs(1024, 0u) == 4096);
    assert(compute_scaled_send_rate_kbs(1024, 8u) == 8192);
    assert(compute_scaled_send_rate_kbs(1024, 15u) == 11776);
    assert(compute_scaled_send_rate_kbs(1024, 30u) == 16384);
    assert(compute_scaled_send_rate_kbs(30000, 4u) == 16384);
    for (int32_t req : {0, 128, 256, 512, 1024, 8192, 30000}) {
        for (uint32_t peers : {0u, 4u, 8u, 15u, 32u}) {
            const SteamSendRateBounds b = compute_steam_send_rate_bounds(req, peers);
            assert(b.min_kbs >= kMinFloorSendRateKbs && b.min_kbs <= kMaxFloorSendRateKbs);
            assert(b.max_kbs >= kMinScaledSendRateKbs && b.max_kbs <= kMaxScaledSendRateKbs);
            assert(b.min_kbs < b.max_kbs);
        }
    }

    // 1b. SendBufferSize (option 9) floor clamp: >= 4 MiB, NEVER shrinking stock 128 MiB!
    static_assert(kSteamCfgSendBufferSize == 9, "SendBufferSize enum value must be 9");
    static_assert(kMinSteamSendBufferBytes == 4 * 1024 * 1024, "SendBufferSize floor must be 4 MiB");
    assert(clamp_steam_send_buffer_bytes(-1) == kMinSteamSendBufferBytes);
    assert(clamp_steam_send_buffer_bytes(0) == kMinSteamSendBufferBytes);
    assert(clamp_steam_send_buffer_bytes(512 * 1024) == kMinSteamSendBufferBytes);
    assert(clamp_steam_send_buffer_bytes(kMinSteamSendBufferBytes - 1) == kMinSteamSendBufferBytes);
    assert(clamp_steam_send_buffer_bytes(kMinSteamSendBufferBytes) == kMinSteamSendBufferBytes);
    assert(clamp_steam_send_buffer_bytes(16 * 1024 * 1024) == 16 * 1024 * 1024);
    assert(clamp_steam_send_buffer_bytes(128 * 1024 * 1024) == 128 * 1024 * 1024);

    // 2. Packet classification (0x0B ghost batch naming fixed).
    uint8_t relay_tbl[0x31]{};
    relay_tbl[0x0B - 1] = 1u;
    uint8_t pkt0b[12]{};
    pkt0b[0] = 0x0Bu;
    pkt0b[5] = 120u;
    const PacketMeta m0b = classify_packet(pkt0b, sizeof(pkt0b), relay_tbl, 60.0);
    assert(m0b.is_ghost_batch && m0b.has_ghost_tick && m0b.rounded_ghost_tick == 120u);
    assert(m0b.p2p_relayable);
    assert(resolve_peer_lane(m0b, true) == 2u);
    assert(resolve_peer_lane(m0b, false) == 1u);

    // 3. Peer-count adaptive ghost packet budget max_ghost_pkts(P).
    for (uint32_t p = 0; p <= 16u; ++p) {
        const uint32_t cap = max_ghost_pkts(p);
        if (p <= 4u) assert(cap == 32u);
        else if (p <= 8u) assert(cap == 16u);
        else if (p <= 12u) assert(cap == 12u);
        else assert(cap == 8u);
    }

    // 4. Adaptive ghost backoff sweep: P=1..15, lag=0..200, queued=0..128 KiB.
    for (uint32_t p = 1u; p <= 15u; ++p) {
        const int32_t expected_floor = (p <= 4u) ? 1 : (p <= 8u) ? 2 : (p <= 12u) ? 3 : 4;
        assert(min_ghost_backoff(p) == expected_floor);

        for (int32_t lag = 0; lag <= 200; lag += 5) {
            for (uint32_t q = 0u; q <= 128u * 1024u; q += 8u * 1024u) {
                for (int32_t cur = 1; cur <= 8; ++cur) {
                    const int32_t nxt = next_ghost_backoff(cur, p, lag, q);
                    assert(nxt >= expected_floor && nxt <= 8);
                    if (lag >= 45 || q >= 32u * 1024u) {
                        const int32_t want = (cur * 2 > 8) ? 8 : (cur * 2 < expected_floor ? expected_floor : cur * 2);
                        assert(nxt == want);
                    } else if (lag <= 20 && q <= 8u * 1024u) {
                        const int32_t want = (cur / 2 < expected_floor) ? expected_floor : (cur / 2);
                        assert(nxt == want);
                    } else {
                        const int32_t want = (cur < expected_floor) ? expected_floor : cur;
                        assert(nxt == want);
                    }
                }
            }
        }
    }
    // Regression: extreme/uninitialized cur_backoff values must never trigger signed overflow UB.
    assert(next_ghost_backoff(0, 15u, 100, 65536u) == 8);
    assert(next_ghost_backoff(-50, 4u, 10, 0u) == 1);
    assert(next_ghost_backoff(0x7FFFFFFF, 15u, 100, 65536u) == 8);
    assert(next_ghost_backoff(static_cast<int32_t>(0x80000000u), 12u, 50, 0u) == 6);

    // 5. Priority shedding: 0% shedding of critical opcodes at ANY congestion level; 0x0B sheds at >=48 KiB or >=24 KiB reliable.
    const uint8_t critical_ops[] = {
        0x01u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x0Eu, 0x16u, 0x17u,
        0x28u, 0x30u, 0x31u, kExtOpP2pMask16, kExtOpBedSeq16
    };
    for (uint8_t op : critical_ops) {
        assert(!should_shed_packet(op, 0u, 0u));
        assert(!should_shed_packet(op, 48u * 1024u, 24u * 1024u));
        assert(!should_shed_packet(op, 1024u * 1024u, 512u * 1024u));
    }
    assert(!should_shed_packet(0x0Bu, 0u, 0u));
    assert(!should_shed_packet(0x0Bu, 48u * 1024u - 1u, 24u * 1024u - 1u));
    assert(should_shed_packet(0x0Bu, 48u * 1024u, 0u));
    assert(should_shed_packet(0x0Bu, 24u * 1024u, 24u * 1024u));
    assert(should_shed_packet(0x0Bu, 128u * 1024u, 64u * 1024u));

    // 5b. Intra-tick TX queue accounting prevents 1-tick overshoot after large 0x0C bursts.
    {
        MpSharedState qst{};
        clear_shared_state_for_slot(qst, -1);
        qst.peer_queued_bytes[5] = 16u * 1024u;
        qst.peer_reliable_queued_bytes[5] = 12u * 1024u;
        assert(!should_shed_packet(
            0x0Bu,
            effective_peer_queued_bytes(qst.peer_queued_bytes[5], qst.peer_tick_tx_bytes[5]),
            effective_peer_queued_bytes(qst.peer_reliable_queued_bytes[5], qst.peer_tick_tx_reliable_bytes[5])
        ));
        // Enqueue a 14 KiB reliable 0x0C block on lane 1 within the same tick -> immediate 0x0B shedding!
        record_peer_tick_tx(qst, 5u, 1u, 14u * 1024u);
        assert(should_shed_packet(
            0x0Bu,
            effective_peer_queued_bytes(qst.peer_queued_bytes[5], qst.peer_tick_tx_bytes[5]),
            effective_peer_queued_bytes(qst.peer_reliable_queued_bytes[5], qst.peer_tick_tx_reliable_bytes[5])
        ));
        // Critical packets still NEVER shed even with high intra-tick TX.
        assert(!should_shed_packet(
            0x07u,
            effective_peer_queued_bytes(qst.peer_queued_bytes[5], qst.peer_tick_tx_bytes[5]),
            effective_peer_queued_bytes(qst.peer_reliable_queued_bytes[5], qst.peer_tick_tx_reliable_bytes[5])
        ));
        // Fresh Steam RealTimeStatus refresh resets intra-tick accumulator cleanly.
        ConnInfoLimiter qlim{};
        qlim.reset();
        qlim.bind_handle_to_slot(555u, 5u, &qst);
        qlim.record_queue_depth(555u, 8u * 1024u, 4u * 1024u, &qst);
        assert(qst.peer_tick_tx_bytes[5] == 0u && qst.peer_tick_tx_reliable_bytes[5] == 0u);
        assert(!should_shed_packet(
            0x0Bu,
            effective_peer_queued_bytes(qst.peer_queued_bytes[5], qst.peer_tick_tx_bytes[5]),
            effective_peer_queued_bytes(qst.peer_reliable_queued_bytes[5], qst.peer_tick_tx_reliable_bytes[5])
        ));
    }

    // 6. 1 Hz ConnInfoLimiter + outbound queue caching into MpSharedState.
    ConnInfoLimiter lim{};
    lim.reset();
    MpSharedState st{};
    clear_shared_state_for_slot(st, -1);

    lim.bind_handle_to_slot(777u, 11u, &st);
    lim.record_queue_depth(777u, 52000u, 12000u, &st);
    assert(st.peer_queued_bytes[11] == 52000u);
    assert(st.peer_reliable_queued_bytes[11] == 12000u);
    // First call polls immediately despite prior bind/record.
    assert(lim.should_poll(777u, false, 60u));
    for (int i = 0; i < 59; ++i)
        assert(!lim.should_poll(777u, false, 60u));
    assert(lim.should_poll(777u, false, 60u));
    assert(lim.skipped_calls == 59u);

    // Regression: forced hash-collision handles + full 64-connection table must suffer ZERO thrashing!
    lim.reset();
    clear_shared_state_for_slot(st, -1);
    const uint32_t h_a = 100u;
    // Find a distinct handle with the exact same hash bucket as h_a.
    uint32_t h_b = h_a + 1u;
    while (ConnInfoLimiter::slot_hash(h_b) != ConnInfoLimiter::slot_hash(h_a))
        ++h_b;
    lim.bind_handle_to_slot(h_a, 8u, &st);
    lim.bind_handle_to_slot(h_b, 9u, &st);
    lim.record_queue_depth(h_a, 50000u, 25000u, &st);
    lim.record_queue_depth(h_b, 1000u, 500u, &st);
    assert(st.peer_queued_bytes[8] == 50000u && st.peer_queued_bytes[9] == 1000u);
    assert(lim.should_poll(h_a, false, 60u));
    assert(lim.should_poll(h_b, false, 60u));
    for (int t = 0; t < 59; ++t) {
        assert(!lim.should_poll(h_a, false, 60u));
        assert(!lim.should_poll(h_b, false, 60u));
    }
    assert(lim.should_poll(h_a, false, 60u));
    assert(lim.should_poll(h_b, false, 60u));
    // Rebinding must preserve both handles' cached queue depths (zero collision clobber).
    st.peer_queued_bytes[8] = 0u;
    st.peer_queued_bytes[9] = 0u;
    lim.bind_handle_to_slot(h_a, 8u, &st);
    lim.bind_handle_to_slot(h_b, 9u, &st);
    assert(st.peer_queued_bytes[8] == 50000u && st.peer_queued_bytes[9] == 1000u);

    // Full 64-handle capacity test: zero evictions across all 64 concurrent handles.
    lim.reset();
    for (uint32_t h = 1u; h <= kConnInfoCacheSize; ++h)
        assert(lim.should_poll(h, false, 60u));
    for (int t = 0; t < 59; ++t) {
        for (uint32_t h = 1u; h <= kConnInfoCacheSize; ++h)
            assert(!lim.should_poll(h, false, 60u));
    }
    assert(lim.skipped_calls == 59u * kConnInfoCacheSize);

    // 7. Packet reserve estimators + overflow guards.
    assert(kStatusPkt6ExactBytes == 64u);
    assert(estimate_bed_packet_bytes(10u, 500u) == 16u + 1280u + 12000u);
    assert(estimate_pkt04_bytes(10u) == 64u);
    assert(estimate_pkt04_bytes(100u) == 405u);
    assert(estimate_pkt0e_bytes(16u) == 16u + 16u * 160u);
    assert(estimate_pkt30_bytes(200u) == 64u + 1200u);
    assert(estimate_bed_packet_bytes(~static_cast<size_t>(0u), 1u) == kMaxPktReserveBytes);
    assert(estimate_bed_packet_bytes(1u, ~static_cast<size_t>(0u)) == kMaxPktReserveBytes);
    assert(estimate_pkt04_bytes(~static_cast<size_t>(0u)) == kMaxPktReserveBytes);
    assert(estimate_pkt0e_bytes(~static_cast<size_t>(0u)) == kMaxPktReserveBytes);
    assert(estimate_pkt30_bytes(~static_cast<size_t>(0u)) == kMaxPktReserveBytes);
}

void run_microbenchmarks() {
    using Clock = std::chrono::steady_clock;
    XorShift64 rng{0xBEEFCAFE55AA1234ull};

    // Benchmark 1: 0x0B ghost AoS->SoA (N = 120 grains).
    uint8_t msg_hdr[0x20]{};
    uint8_t grains[kGhostMaxGrainsPerPacket * 8u]{};
    for (size_t i = 0; i < sizeof(msg_hdr); ++i) msg_hdr[i] = rng.next_u8();
    for (size_t i = 0; i < sizeof(grains); ++i) grains[i] = rng.next_u8();

    constexpr int kGhostIters = 100000;
    uint64_t sink = 0u;

    auto t0 = Clock::now();
    for (int i = 0; i < kGhostIters; ++i) {
        std::vector<uint8_t> h, s;
        stock_ghost_0b_oracle(msg_hdr, grains, kGhostMaxGrainsPerPacket, h, s);
        sink += h[0] + s[i & 255];
    }
    auto t1 = Clock::now();

    uint8_t fast_hdr[kGhostHeaderWireBytes]{};
    uint8_t fast_soa[kGhostSoaMaxBytes]{};
    auto t2 = Clock::now();
    for (int i = 0; i < kGhostIters; ++i) {
        write_ghost_0b_header(msg_hdr, fast_hdr);
        const size_t len = transpose_ghost_aos_to_soa(grains, kGhostMaxGrainsPerPacket, fast_soa);
        sink += fast_hdr[0] + fast_soa[i & 255] + len;
    }
    auto t3 = Clock::now();

    const double ghost_stock_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kGhostIters;
    const double ghost_fast_ns = std::chrono::duration<double, std::nano>(t3 - t2).count() / kGhostIters;

    // Benchmark 2: 0x05 machine-state 57-float + bitmask serialization (stock 2-pass vs cached soft & F16C).
    uint8_t mach[0x280]{};
    mach[0x0Cu] = 0x04u;
    for (uint32_t b = 0; b < 5u; ++b) {
        const uint64_t qw = 0x3F80000000000000ull;
        std::memcpy(mach + 0x10u + b * 0x40u + 0x20u, &qw, 8u);
    }
    for (uint32_t i = 0; i < 57u; ++i) {
        const float f = static_cast<float>(static_cast<int32_t>(rng.next_u32() % 20000u) - 10000) * 0.005f;
        std::memcpy(mach + 0x150u + i * 4u, &f, 4u);
    }
    const uint32_t b0 = 0x0000F0F0u;
    std::memcpy(mach + 0x274u, &b0, 4u);
    for (uint32_t i = 0; i < 16u; ++i) mach[0x234u + i] = static_cast<uint8_t>(i + 1u);

    constexpr int kMachIters = 100000;
    auto m0 = Clock::now();
    for (int i = 0; i < kMachIters; ++i) {
        std::vector<uint8_t> out;
        stock_mach05_oracle(mach, false, out);
        sink += out.size() + out[0];
    }
    auto m1 = Clock::now();

    uint8_t mach_buf[kMachPkt05ReserveBytes]{};
    auto m2 = Clock::now();
    for (int i = 0; i < kMachIters; ++i) {
        size_t pos = 0u;
        mach05_write_prefix(mach, false, mach_buf, pos);
        mach05_write_post_bodies(mach, false, false, mach_buf, pos);
        sink += pos + mach_buf[0];
    }
    auto m3 = Clock::now();

    auto m4 = Clock::now();
    for (int i = 0; i < kMachIters; ++i) {
        size_t pos = 0u;
        mach05_write_prefix(mach, false, mach_buf, pos);
        mach05_write_post_bodies(mach, false, true, mach_buf, pos);
        sink += pos + mach_buf[0];
    }
    auto m5 = Clock::now();

    const double mach_stock_ns = std::chrono::duration<double, std::nano>(m1 - m0).count() / kMachIters;
    const double mach_soft_ns = std::chrono::duration<double, std::nano>(m3 - m2).count() / kMachIters;
    const double mach_f16c_ns = std::chrono::duration<double, std::nano>(m5 - m4).count() / kMachIters;

    std::printf(
        "Benchmarks (sink=%llu):\n"
        "  0x0B ghost stack-SoA (N=120): stock=%.1f ns/op, fast=%.1f ns/op (%.2fx speedup)\n"
        "  0x05 mach single-pass F16   : stock=%.1f ns/op, soft=%.1f ns/op (%.2fx), f16c=%.1f ns/op (%.2fx)\n",
        static_cast<unsigned long long>(sink),
        ghost_stock_ns, ghost_fast_ns, ghost_stock_ns / ghost_fast_ns,
        mach_stock_ns, mach_soft_ns, mach_stock_ns / mach_soft_ns,
        mach_f16c_ns, mach_stock_ns / mach_f16c_ns
    );
}

} // namespace

void test_16p_full_lifecycle_disconnect_reuse_and_sync_boundaries() {
    // Full 16-player lifecycle: 5th join (slot 4), 9th join (slot 8), 16th join (slot 15),
    // 17th rejection (slot 16), upper-slot disconnect & reuse, plus vehicle/terrain/tow boundaries.
    struct Peer { uint64_t conn; int32_t slot; };
    Peer peers_storage[16]{};
    uint8_t* peer_ptrs[16]{};
    ExtendedTables tbl{};
    tbl.clear_all();
    MpSharedState st{};
    clear_shared_state_for_slot(st, -1);

    HoldPair base_hp[kBaseSlots];
    uint64_t base_sid[kBaseSlots]{};
    for (uint32_t i = 0; i < kBaseSlots; ++i) {
        base_hp[i] = {-1, -1};
        base_sid[i] = 0ull;
    }
    base_sid[0] = 76561198000001000ull; // host at slot 0

    // Join players 1..15 sequentially (testing 5th player = slot 4, 9th = slot 8, 16th = slot 15).
    for (uint32_t s = 1u; s < kMaxPlayers; ++s) {
        const BankRoute route = route_slot(s);
        if (s < kBaseSlots) {
            assert(route.kind == BankKind::Base && route.index == s);
            base_sid[s] = 76561198000001000ull + s;
        } else {
            assert(route.kind == BankKind::Extended && route.index == s - kBaseSlots);
            tbl.steam_ids[route.index] = 76561198000001000ull + s;
            assert(ext_bed_deposit_accept(st, s * 2u, s, 1u, false));
            tbl.bed_grain_mass[s * 2u][route.index] = 3.5f + static_cast<float>(s);
            assert(replay_window_accept_ref(tbl.replay[0][route.index], 100u + s));
        }
        assert(write_hold_pair_16(base_hp, tbl.hold_pairs, s, {static_cast<int32_t>(50 + s), static_cast<int32_t>(s)}));
        assert(can_ban_slot_16(base_sid, tbl.steam_ids, static_cast<int32_t>(s)));

        // Direct P2P link between slot s and host (bit 0) + neighbor (bit s-1).
        const uint16_t mask = static_cast<uint16_t>(1u | (1u << (s - 1u)));
        const ExtP2pMaskPacket pkt = make_ext_p2p_mask_packet(mask);
        uint8_t lo = 0u;
        assert(apply_incoming_p2p_packet(
            st, static_cast<int32_t>(s), &lo, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt)));
        st.peer_queued_bytes[s] = 1024u * s;
        st.peer_f2_synced[s] = 1u;

        peers_storage[s - 1u] = {0x1000ull + s, static_cast<int32_t>(s)};
        peer_ptrs[s - 1u] = reinterpret_cast<uint8_t*>(&peers_storage[s - 1u]);

        if (s == 4u || s == 8u || s == 15u) {
            const JoinSnapshot snap = join_snapshot(true, 0, peer_ptrs, peer_ptrs + s);
            assert(!snap.pending && !snap.duplicate && !snap.invalid);
            assert(snap.remote_slots == static_cast<uint16_t>(((1u << (s + 1u)) - 1u) & ~1u));
        }
    }

    // 17th player (slot 16) MUST be rejected across every guard & table.
    assert(route_slot(16u).kind == BankKind::OutOfRange);
    assert(!write_hold_pair_16(base_hp, tbl.hold_pairs, 16u, {777, 1}));
    assert(!can_ban_slot_16(base_sid, tbl.steam_ids, 16));
    assert(read_steam_id_16(base_sid, tbl.steam_ids, 16u) == 0ull);
    assert(!ext_bed_deposit_accept(st, 0u, 16u, 1u, true));
    uint32_t auth_oob = 99u;
    assert(!ext_bed_reconcile_seq(st, 0u, 16u, auth_oob));
    {
        const ExtP2pMaskPacket pkt = make_ext_p2p_mask_packet(0xFFFFu);
        uint8_t lo_sentinel = 0xAAu;
        // 0xF1 is consumed safely so stock NetRecvDispatch never sees it, while OOB slot 16 writes nothing.
        assert(apply_incoming_p2p_packet(
            st, 16, &lo_sentinel, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt)));
        assert(lo_sentinel == 0xAAu);
    }
    Peer p17{0x9999ull, 16};
    peer_ptrs[15] = reinterpret_cast<uint8_t*>(&p17);
    const JoinSnapshot snap17 = join_snapshot(true, 0, peer_ptrs, peer_ptrs + 16);
    assert(snap17.invalid);

    // Disconnect upper slots 8, 12, 15 and verify complete state scrub without disturbing other slots.
    st.peer_p2p_mask16[9] = static_cast<uint16_t>((1u << 8) | (1u << 12) | (1u << 15) | (1u << 4));
    for (uint32_t gone : {8u, 12u, 15u}) {
        tbl.clear_slot(gone);
        clear_shared_state_for_slot(st, static_cast<int32_t>(gone));
        const uint32_t ext = gone - kBaseSlots;
        assert(tbl.steam_ids[ext] == 0ull);
        assert(tbl.hold_pairs[ext].machine_idx == -1 && tbl.hold_pairs[ext].part_idx == -1);
        assert(tbl.bed_grain_mass[gone * 2u][ext] == 0.0f);
        assert(tbl.replay[0][ext].active == 0u);
        assert(!can_ban_slot_16(base_sid, tbl.steam_ids, static_cast<int32_t>(gone)));
        assert(st.peer_p2p_mask16[gone] == 0u && st.peer_ext_p2p_capable[gone] == 0u);
        assert(st.peer_queued_bytes[gone] == 0u && st.peer_f2_synced[gone] == 0u);
        assert(st.ext_bed_seq[gone * 2u][ext] == 0u && st.ext_bed_zero_dirty[gone * 2u] == 1u);
    }
    // Slot 9's mask had bits 8, 12, 15 stripped while keeping bit 4 intact!
    assert(st.peer_p2p_mask16[9] == static_cast<uint16_t>(1u << 4));
    // Surviving upper slot 14 remains intact.
    assert(read_steam_id_16(base_sid, tbl.steam_ids, 14u) == 76561198000001014ull);
    assert(read_hold_pair_16(base_hp, tbl.hold_pairs, 14u).machine_idx == 64);

    // Re-join fresh players into reused upper slots 8, 12, 15 -> zero stale state or replay rejection.
    for (uint32_t reused : {8u, 12u, 15u}) {
        const uint32_t ext = reused - kBaseSlots;
        tbl.steam_ids[ext] = 76561198000009000ull + reused;
        assert(write_hold_pair_16(base_hp, tbl.hold_pairs, reused, {static_cast<int32_t>(200 + reused), 3}));
        assert(ext_bed_deposit_accept(st, reused * 2u, reused, 1u, false));
        assert(replay_window_accept_ref(tbl.replay[0][ext], 1u));
        assert(read_steam_id_16(base_sid, tbl.steam_ids, reused) == 76561198000009000ull + reused);
        assert(read_hold_pair_16(base_hp, tbl.hold_pairs, reused).machine_idx == static_cast<int32_t>(200 + reused));
    }

    // Vehicle (0x05) active-body boundary and tow (ChainOwnerHistory) sync boundaries across slots 4, 8, 15.
    uint8_t mach[0x280]{};
    for (uint32_t b = 0; b < 5u; ++b) {
        const uint64_t id_w = 0x3F80000000000000ull;
        std::memcpy(mach + 0x10u + b * 0x40u + 0x20u, &id_w, 8u);
    }
    assert(mach05_active_body_count(mach) == 0u);
    mach[0x10u + 4u * 0x40u] = 1u;
    assert(mach05_active_body_count(mach) == 5u);

    ChainOwnerHistory tow_hist{};
    tow_hist.reset();
    const uintptr_t chain_key = 0x40001000u;
    assert(tow_hist.evaluate_line_pull_gate(chain_key, 4, 4, 100, 100));
    // Ownership handoff: slot 4 -> slot 8 -> slot 15 (15-tick grace strictly enforced, slot 16 rejected).
    assert(tow_hist.evaluate_line_pull_gate(chain_key, 8, 4, 110, 105));
    assert(!tow_hist.evaluate_line_pull_gate(chain_key, 8, 4, 126, 120)); // > 15 ticks after handoff
    assert(tow_hist.evaluate_line_pull_gate(chain_key, 15, 8, 130, 125));
    assert(!tow_hist.evaluate_line_pull_gate(chain_key, 15, 16, 131, 130)); // invalid 17th slot
}

int main() {
    test_build_layouts_and_relay_bounds();
    test_fifth_peer_transitions();
    test_16p_tables_and_routing();
    test_16p_hold_pairs_and_steam_ids_readers();
    test_16p_full_lifecycle_disconnect_reuse_and_sync_boundaries();
    test_ext_opcodes_stock_safety();
    test_f1_p2p_sync_and_16bit_relay_suppression();
    test_f2_bed_deposit_reconcile_and_cleanup();
    test_ghost_0b_stack_soa_differential_oracle();
    test_f16_exhaustive_and_edge_cases();
    test_mach05_single_pass_parity_and_zero_alloc();
    test_transport_backoff_budget_and_shedding();
    run_microbenchmarks();
    std::printf("ALL 16P CAP, WIRE EXTENSION & GHOST/STATE TESTS PASSED!\n");
    return 0;
}
