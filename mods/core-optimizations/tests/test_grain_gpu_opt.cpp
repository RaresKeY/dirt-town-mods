/* Host unit tests, randomized invariant fuzzing, and microbenchmark for
 * Core GPU & Grain Pipeline Optimizations (grain_gpu_opt.h).
 */

#include "grain_gpu_opt.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace dt_core_opt;

namespace {

int g_failures = 0;

void check_impl(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)

struct XorShift64 {
    uint64_t state;
    explicit XorShift64(uint64_t seed) : state(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t next() {
        uint64_t x = state;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        state = x;
        return x;
    }
    uint32_t next_u32() { return static_cast<uint32_t>(next()); }
    uint32_t bound(uint32_t n) { return n ? (next_u32() % n) : 0u; }
};

// ============================================================================
// 1. GPU Timestamp Scope Coalescing Tests
// ============================================================================

struct MockGpuTsProfiler {
    bool enabled = true;
    bool in_scope = false;
    uint32_t begin_calls = 0;
    uint32_t end_calls = 0;
    uint32_t balance_errors = 0;
    uint32_t bucket_begins[8]{};
    void* active_cmd = nullptr;

    uint32_t begin(void* cmd, uint8_t bucket) {
        if (!enabled || in_scope)
            return 0u;
        in_scope = true;
        active_cmd = cmd;
        ++begin_calls;
        if (bucket < 8u)
            ++bucket_begins[bucket];
        return 1u;
    }

    void end(void* cmd) {
        if (!in_scope || active_cmd != cmd) {
            ++balance_errors;
            return;
        }
        in_scope = false;
        active_cmd = nullptr;
        ++end_calls;
    }

    uint32_t total_queries() const { return begin_calls + end_calls; }
};

void run_coalesced_tick_test(uint32_t passes, uint8_t target_bucket) {
    MockGpuTsProfiler prof{};
    TsCoalesceState st{};
    int dummy_cmd = 0;
    void* const cmd = &dummy_cmd;

    auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
    auto end_cb = [&](void* c) { prof.end(c); };

    const TsScopeToken tok = ts_coalesce_enter(st, target_bucket, end_cb);
    for (uint32_t i = 0; i < passes; ++i) {
        const uint32_t started = ts_coalesce_begin(st, cmd, target_bucket, begin_cb, end_cb);
        if (started != 0u)
            prof.end(cmd);
    }
    ts_coalesce_on_submit(st, cmd, end_cb);
    ts_coalesce_leave(st, tok, end_cb);

    CHECK(!st.active);
    CHECK(!st.scope_open);
    CHECK(!prof.in_scope);
    CHECK(prof.balance_errors == 0u);
    CHECK(prof.begin_calls == prof.end_calls);
    const uint32_t expected_queries = (passes == 0u) ? 0u : 2u;
    CHECK(prof.total_queries() == expected_queries);
    CHECK(prof.bucket_begins[target_bucket] == (passes == 0u ? 0u : 1u));
}

void test_ts_coalescing() {
    // CoreSimOpt ts_begin_should_emit truth table.
    CHECK(ts_begin_should_emit(false, false));
    CHECK(ts_begin_should_emit(false, true));
    CHECK(ts_begin_should_emit(true, false));
    CHECK(!ts_begin_should_emit(true, true));

    // Pass counts 0, 1, 90, 220 across grain and ground buckets.
    const uint32_t pass_counts[] = {0u, 1u, 90u, 220u};
    for (uint32_t n : pass_counts) {
        run_coalesced_tick_test(n, kTsBucketGround);
        run_coalesced_tick_test(n, kTsBucketGrain);
    }

    // Passthrough when inactive for all buckets 0..6.
    {
        MockGpuTsProfiler prof{};
        TsCoalesceState st{};
        int cmd_obj = 0;
        void* const cmd = &cmd_obj;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        for (uint8_t b = 0u; b <= 6u; ++b) {
            const uint32_t started = ts_coalesce_begin(st, cmd, b, begin_cb, end_cb);
            CHECK(started == 1u);
            CHECK(prof.in_scope);
            prof.end(cmd);
            CHECK(!prof.in_scope);
        }
        CHECK(prof.begin_calls == 7u);
        CHECK(prof.end_calls == 7u);
        CHECK(prof.total_queries() == 14u);
        CHECK(prof.balance_errors == 0u);
    }

    // Interleaved non-target buckets (0..6) inside an active grain tick.
    {
        MockGpuTsProfiler prof{};
        TsCoalesceState st{};
        int cmd_obj = 0;
        void* const cmd = &cmd_obj;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGrain, end_cb);
        for (int i = 0; i < 10; ++i) {
            CHECK(ts_coalesce_begin(st, cmd, kTsBucketGrain, begin_cb, end_cb) == 0u);
        }
        // Other buckets flush open grain scope, pass through, then grain re-opens cleanly.
        for (uint8_t b = 0u; b <= 6u; ++b) {
            if (b == kTsBucketGrain)
                continue;
            const uint32_t started = ts_coalesce_begin(st, cmd, b, begin_cb, end_cb);
            CHECK(started == 1u);
            CHECK(!st.scope_open);
            prof.end(cmd);
        }
        for (int i = 0; i < 10; ++i) {
            CHECK(ts_coalesce_begin(st, cmd, kTsBucketGrain, begin_cb, end_cb) == 0u);
        }
        CHECK(ts_coalesce_on_submit(st, cmd, end_cb));
        CHECK(!ts_coalesce_leave(st, tok, end_cb));
        CHECK(prof.balance_errors == 0u);
        CHECK(!prof.in_scope);
        CHECK(prof.bucket_begins[kTsBucketGrain] == 2u);
        CHECK(prof.begin_calls == prof.end_calls);
    }

    // Unbalanced early-exit recovery (no submit_with_fence reached).
    {
        MockGpuTsProfiler prof{};
        TsCoalesceState st{};
        int cmd_obj = 0;
        void* const cmd = &cmd_obj;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGrain, end_cb);
        CHECK(ts_coalesce_begin(st, cmd, kTsBucketGrain, begin_cb, end_cb) == 0u);
        CHECK(ts_coalesce_begin(st, cmd, kTsBucketGrain, begin_cb, end_cb) == 0u);
        CHECK(st.scope_open);
        CHECK(prof.in_scope);
        const bool safety_flushed = ts_coalesce_leave(st, tok, end_cb);
        CHECK(safety_flushed);
        CHECK(!st.scope_open);
        CHECK(!prof.in_scope);
        CHECK(prof.begin_calls == 1u);
        CHECK(prof.end_calls == 1u);
        CHECK(prof.balance_errors == 0u);
    }

    // Multiple command buffers within one tick stay balanced.
    {
        MockGpuTsProfiler prof{};
        TsCoalesceState st{};
        int cmd_a = 0, cmd_b = 0;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGround, end_cb);
        CHECK(ts_coalesce_begin(st, &cmd_a, kTsBucketGround, begin_cb, end_cb) == 0u);
        CHECK(ts_coalesce_begin(st, &cmd_b, kTsBucketGround, begin_cb, end_cb) == 0u);
        CHECK(ts_coalesce_on_submit(st, &cmd_b, end_cb));
        CHECK(!ts_coalesce_leave(st, tok, end_cb));
        CHECK(prof.begin_calls == 2u);
        CHECK(prof.end_calls == 2u);
        CHECK(prof.balance_errors == 0u);
    }

    // Combined 340 -> 4 query reduction (110 grain passes + 60 ground passes = 170 passes).
    {
        MockGpuTsProfiler prof{};
        TsCoalesceState st{};
        int cmd_grain = 0, cmd_ground = 0;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        const uint32_t grain_passes = 110u;
        const uint32_t ground_passes = 60u;
        const uint32_t stock_queries = 2u * (grain_passes + ground_passes);
        CHECK(stock_queries == 340u);

        {
            const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGround, end_cb);
            for (uint32_t i = 0; i < ground_passes; ++i)
                CHECK(ts_coalesce_begin(st, &cmd_ground, kTsBucketGround, begin_cb, end_cb) == 0u);
            CHECK(ts_coalesce_on_submit(st, &cmd_ground, end_cb));
            CHECK(!ts_coalesce_leave(st, tok, end_cb));
        }
        {
            const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGrain, end_cb);
            for (uint32_t i = 0; i < grain_passes; ++i)
                CHECK(ts_coalesce_begin(st, &cmd_grain, kTsBucketGrain, begin_cb, end_cb) == 0u);
            CHECK(ts_coalesce_on_submit(st, &cmd_grain, end_cb));
            CHECK(!ts_coalesce_leave(st, tok, end_cb));
        }
        CHECK(prof.total_queries() == 4u);
        CHECK(prof.balance_errors == 0u);
        CHECK(prof.bucket_begins[kTsBucketGround] == 1u);
        CHECK(prof.bucket_begins[kTsBucketGrain] == 1u);
    }

    // Disabled profiler returns 0 and leaves no dangling scope.
    {
        MockGpuTsProfiler prof{};
        prof.enabled = false;
        TsCoalesceState st{};
        int cmd_obj = 0;
        auto begin_cb = [&](void* c, uint8_t b) { return prof.begin(c, b); };
        auto end_cb = [&](void* c) { prof.end(c); };

        const TsScopeToken tok = ts_coalesce_enter(st, kTsBucketGrain, end_cb);
        for (int i = 0; i < 20; ++i)
            CHECK(ts_coalesce_begin(st, &cmd_obj, kTsBucketGrain, begin_cb, end_cb) == 0u);
        CHECK(!ts_coalesce_on_submit(st, &cmd_obj, end_cb));
        CHECK(!ts_coalesce_leave(st, tok, end_cb));
        CHECK(prof.total_queries() == 0u);
        CHECK(prof.balance_errors == 0u);
    }

    std::printf("[PASS] GPU timestamp scope coalescing tests\n");
}

// ============================================================================
// 2. Grain Tail-Shrink + Descending Free-Stack Tests
// ============================================================================

void set_grain_weight(std::vector<uint8_t>& cpu_grains, uint32_t slot, uint32_t weight_u32) {
    uint8_t* p = cpu_grains.data() + static_cast<size_t>(slot) * kGrainRecordStride + kGrainWeightOffset;
    p[0] = static_cast<uint8_t>(weight_u32 & 0xFFu);
    p[1] = static_cast<uint8_t>((weight_u32 >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((weight_u32 >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((weight_u32 >> 24u) & 0xFFu);
}

struct GrainSimModel {
    std::vector<uint32_t> free_stack;
    std::vector<uint8_t> cpu_grains;
    std::vector<uint32_t> bond_map;
    std::vector<uint32_t> member_map;
    std::vector<GrainPendingRemoval> pending_rem;
    std::vector<uint32_t> pending_bonded_slots;
    std::vector<uint8_t> slot_live;
    std::vector<uint32_t> live_list;
    std::vector<uint32_t> slot_to_live_pos;
    uint32_t hwm = 0u;
    uint32_t bytes_dl = 0u;
    bool mirror_enabled = true;

    GrainSimModel() {
        free_stack.resize(kMaxGrainSlots);
        for (uint32_t i = 0u; i < kMaxGrainSlots; ++i)
            free_stack[i] = (kMaxGrainSlots - 1u) - i;
        bond_map.assign(kMaxGrainSlots, kInvalidSlotIndex);
        member_map.assign(1024u, kInvalidSlotIndex);
        slot_live.assign(kMaxGrainSlots, 0u);
        slot_to_live_pos.assign(kMaxGrainSlots, kInvalidSlotIndex);
    }

    uint32_t spawn_regular() {
        if (free_stack.empty())
            return kInvalidSlotIndex;
        const uint32_t s = free_stack.back();
        free_stack.pop_back();
        if (hwm < s + 1u) {
            hwm = s + 1u;
            cpu_grains.resize(static_cast<size_t>(hwm) * kGrainRecordStride, 0u);
        }
        set_grain_weight(cpu_grains, s, 0x3F800000u); // 1.0f
        slot_live[s] = 1u;
        slot_to_live_pos[s] = static_cast<uint32_t>(live_list.size());
        live_list.push_back(s);
        return s;
    }

    uint32_t queue_bonded_spawn() {
        if (free_stack.empty())
            return kInvalidSlotIndex;
        const uint32_t s = free_stack.back();
        free_stack.pop_back();
        pending_bonded_slots.push_back(s);
        return s;
    }

    void commit_pending_bonded() {
        for (uint32_t s : pending_bonded_slots) {
            if (hwm < s + 1u) {
                hwm = s + 1u;
                cpu_grains.resize(static_cast<size_t>(hwm) * kGrainRecordStride, 0u);
            }
            set_grain_weight(cpu_grains, s, 0x3F800000u);
            slot_live[s] = 1u;
            slot_to_live_pos[s] = static_cast<uint32_t>(live_list.size());
            live_list.push_back(s);
        }
        pending_bonded_slots.clear();
    }

    void queue_removal(uint32_t s) {
        if (!slot_live[s])
            return;
        slot_live[s] = 0u;
        const uint32_t pos = slot_to_live_pos[s];
        const uint32_t back_slot = live_list.back();
        live_list[pos] = back_slot;
        slot_to_live_pos[back_slot] = pos;
        live_list.pop_back();
        slot_to_live_pos[s] = kInvalidSlotIndex;
        pending_rem.push_back({s, 1u});
        if (s < cpu_grains.size() / kGrainRecordStride)
            set_grain_weight(cpu_grains, s, 0u);
    }

    void commit_removals_tick() {
        for (const auto& r : pending_rem) {
            free_stack.push_back(r.slot);
            bond_map[r.slot] = kInvalidSlotIndex;
            if (r.slot < member_map.size())
                member_map[r.slot] = kInvalidSlotIndex;
            if (r.slot < cpu_grains.size() / kGrainRecordStride)
                set_grain_weight(cpu_grains, r.slot, 0u);
        }
        pending_rem.clear();
        bytes_dl = hwm * static_cast<uint32_t>(kGrainRecordStride);
    }

    GrainTailShrinkResult run_readback_shrink() {
        GrainTailShrinkView view{};
        view.free_stack = free_stack.data();
        view.free_len = free_stack.size();
        view.hwm = hwm;
        view.mirror_enabled = mirror_enabled;
        view.bytes_dl = bytes_dl;
        view.cpu_grains = cpu_grains.data();
        view.cpu_grains_count = cpu_grains.size() / kGrainRecordStride;
        view.pending_removals = pending_rem.data();
        view.pending_removal_count = pending_rem.size();
        view.pending_bonded_empty = pending_bonded_slots.empty();
        view.bond_map = bond_map.data();
        view.bond_map_len = bond_map.size();
        view.member_map = member_map.data();
        view.member_map_len = member_map.size();

        const GrainTailShrinkResult res = grain_maintain_and_tail_shrink(view);
        if (res.new_hwm < res.old_hwm) {
            hwm = res.new_hwm;
            if (cpu_grains.size() > static_cast<size_t>(hwm) * kGrainRecordStride)
                cpu_grains.resize(static_cast<size_t>(hwm) * kGrainRecordStride);
        }
        return res;
    }

    void verify_partition_and_invariants(bool expect_sorted_suffix) const {
        std::vector<uint8_t> seen(kMaxGrainSlots, 0u);
        for (uint32_t s : free_stack) {
            CHECK(s < kMaxGrainSlots);
            CHECK(seen[s] == 0u);
            seen[s] = 1u;
        }
        for (uint32_t s : live_list) {
            CHECK(s < hwm);
            CHECK(slot_live[s] == 1u);
            CHECK(seen[s] == 0u);
            seen[s] = 2u;
        }
        for (const auto& r : pending_rem) {
            CHECK(r.slot < hwm);
            CHECK(seen[r.slot] == 0u);
            seen[r.slot] = 3u;
        }
        for (uint32_t s : pending_bonded_slots) {
            CHECK(s < kMaxGrainSlots);
            CHECK(seen[s] == 0u);
            seen[s] = 4u;
        }
        size_t total_accounted = free_stack.size() + live_list.size() + pending_rem.size() + pending_bonded_slots.size();
        CHECK(total_accounted == kMaxGrainSlots);

        const size_t p = static_cast<size_t>(kMaxGrainSlots - hwm);
        if (pending_bonded_slots.empty()) {
            CHECK(free_stack.size() >= p);
            for (size_t i = 0u; i < p; ++i) {
                if (free_stack[i] != (kMaxGrainSlots - 1u) - static_cast<uint32_t>(i)) {
                    CHECK(false);
                    break;
                }
            }
            if (expect_sorted_suffix && free_stack.size() > p) {
                CHECK(is_sorted_desc_u32(free_stack.data() + p, free_stack.size() - p));
                CHECK(free_stack[p] < hwm);
            }
        }
    }
};

void test_sort_u32_desc() {
    // Edge sizes and adversarial distributions (forces insertion, introsort, and heapsort paths).
    const size_t sizes[] = {0u, 1u, 2u, 3u, 16u, 24u, 25u, 64u, 513u, 4096u};
    XorShift64 rng(0x123456789ABCDEF0ull);
    for (size_t n : sizes) {
        std::vector<uint32_t> v(n);
        // Ascending worst-case
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<uint32_t>(i);
        sort_u32_desc_inplace(v.data(), v.size());
        CHECK(is_sorted_desc_u32(v.data(), v.size()));
        for (size_t i = 0; i < n; ++i)
            CHECK(v[i] == static_cast<uint32_t>(n - 1u - i));

        // Organ-pipe / duplicate pattern
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<uint32_t>((i < n / 2u) ? i : (n - i));
        sort_u32_desc_inplace(v.data(), v.size());
        CHECK(is_sorted_desc_u32(v.data(), v.size()));

        // Random
        uint64_t sum_before = 0u;
        for (size_t i = 0; i < n; ++i) {
            v[i] = rng.bound(kMaxGrainSlots);
            sum_before += v[i];
        }
        sort_u32_desc_inplace(v.data(), v.size());
        CHECK(is_sorted_desc_u32(v.data(), v.size()));
        uint64_t sum_after = 0u;
        for (uint32_t x : v)
            sum_after += x;
        CHECK(sum_before == sum_after);
    }
}

void test_grain_tail_shrink() {
    test_sort_u32_desc();

    // Exhaustive 32-case CoreSimOpt can_shrink_grain_top truth table.
    for (uint32_t mask = 0u; mask < 32u; ++mask) {
        const bool top_dead = (mask & 1u) != 0u;
        const bool pending_rem = (mask & 2u) != 0u;
        const bool pending_bonded = (mask & 4u) != 0u;
        const bool has_bond = (mask & 8u) != 0u;
        const bool has_member = (mask & 16u) != 0u;
        const bool expected = top_dead && !pending_rem && !pending_bonded && !has_bond && !has_member;
        CHECK(can_shrink_grain_top(top_dead, pending_rem, pending_bonded, has_bond, has_member) == expected);
    }

    // Verify all 5 individual guards block tail-shrink cleanly.
    auto make_shrinkable_model = []() {
        GrainSimModel m;
        for (int i = 0; i < 16; ++i)
            m.spawn_regular();
        for (uint32_t s = 8u; s < 16u; ++s)
            m.queue_removal(s);
        m.commit_removals_tick();
        return m;
    };

    // Guard 1a: mirror_enabled == false blocks shrink.
    {
        GrainSimModel m = make_shrinkable_model();
        m.mirror_enabled = false;
        const auto r = m.run_readback_shrink();
        CHECK(r.old_hwm == 16u && r.new_hwm == 16u);
    }
    // Guard 1b: bytes_dl covers only 0..11 -> shrinks 16 -> 12, stops at 11? No, 15..12 >= dl_count!
    // Wait: if bytes_dl covers only 0..13 (14 slots), s=15 fails s < dl_count so stops at 16!
    {
        GrainSimModel m = make_shrinkable_model();
        m.bytes_dl = 14u * static_cast<uint32_t>(kGrainRecordStride);
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 16u);
    }
    // Guard 1c: non-zero weight at s=13 stops shrink at 14 (15,14 shrink, 13 stays).
    {
        GrainSimModel m = make_shrinkable_model();
        set_grain_weight(m.cpu_grains, 13u, 0x3F800000u);
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 14u);
    }
    // Guard 2: pending removal at slot 12 stops shrink at 13 (even if weight is 0).
    {
        GrainSimModel m = make_shrinkable_model();
        m.pending_rem.push_back({12u, 0u});
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 13u);
    }
    // Guard 3: non-empty pending_bonded blocks shrink completely.
    {
        GrainSimModel m = make_shrinkable_model();
        m.queue_bonded_spawn();
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 16u);
    }
    // Guard 4: bond_map[11] != 0xFFFFFFFF stops shrink at 12.
    {
        GrainSimModel m = make_shrinkable_model();
        m.bond_map[11u] = 42u;
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 12u);
    }
    // Guard 5: member_map[10] != 0xFFFFFFFF stops shrink at 11; slots >= member_map_len allowed.
    {
        GrainSimModel m = make_shrinkable_model();
        m.member_map[10u] = 7u;
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 11u);
    }
    // All 5 guards clear -> full shrink 16 -> 8.
    {
        GrainSimModel m = make_shrinkable_model();
        const auto r = m.run_readback_shrink();
        CHECK(r.new_hwm == 8u);
        m.verify_partition_and_invariants(true);
    }

    // Burst to 64,000 then drain to 500 -> verify hwm shrinks 64,000 -> 500 with 0 lost/duplicate slots.
    {
        GrainSimModel m;
        for (uint32_t i = 0u; i < 64000u; ++i)
            CHECK(m.spawn_regular() == i);
        CHECK(m.hwm == 64000u);

        // Despawn slots 500..63999 in shuffled order to test sorting + tail shrink.
        XorShift64 rng(0xCAFEBABE12345678ull);
        std::vector<uint32_t> to_kill;
        to_kill.reserve(63500u);
        for (uint32_t s = 500u; s < 64000u; ++s)
            to_kill.push_back(s);
        for (size_t i = to_kill.size() - 1u; i > 0u; --i) {
            const size_t j = rng.bound(static_cast<uint32_t>(i + 1u));
            const uint32_t tmp = to_kill[i];
            to_kill[i] = to_kill[j];
            to_kill[j] = tmp;
        }
        for (uint32_t s : to_kill)
            m.queue_removal(s);
        m.commit_removals_tick();

        const auto res = m.run_readback_shrink();
        CHECK(res.old_hwm == 64000u);
        CHECK(res.new_hwm == 500u);
        CHECK(m.hwm == 500u);
        CHECK(m.live_list.size() == 500u);
        // Verify zero live-index relocation: slots 0..499 are still alive in-place.
        for (uint32_t s = 0u; s < 500u; ++s)
            CHECK(m.slot_live[s] == 1u);
        m.verify_partition_and_invariants(true);
    }

    // Burst to 64,000, remove 63,500 random scattered slots, then churn 20,000 spawns/despawns
    // so lowest-slot-first allocation naturally compacts live slots down near ~500.
    {
        GrainSimModel m;
        XorShift64 rng(0xD17700AA55BBCCDDull);
        for (uint32_t i = 0u; i < 64000u; ++i)
            m.spawn_regular();
        CHECK(m.hwm == 64000u);

        for (uint32_t i = 0u; i < 63500u; ++i) {
            const uint32_t idx = rng.bound(static_cast<uint32_t>(m.live_list.size()));
            m.queue_removal(m.live_list[idx]);
        }
        m.commit_removals_tick();
        m.run_readback_shrink();

        // Churn: despawn random live grains and spawn replacements (which pop lowest holes first).
        // After 500 rounds of 20/500 turnover, (480/500)^500 < 2e-9 so all high scattered slots clear.
        for (int round = 0; round < 500; ++round) {
            for (int k = 0; k < 20; ++k) {
                if (!m.live_list.empty()) {
                    const uint32_t idx = rng.bound(static_cast<uint32_t>(m.live_list.size()));
                    m.queue_removal(m.live_list[idx]);
                }
            }
            m.commit_removals_tick();
            m.run_readback_shrink();
            for (int k = 0; k < 20; ++k)
                m.spawn_regular();
            m.commit_removals_tick();
            m.run_readback_shrink();
        }
        CHECK(m.live_list.size() == 500u);
        CHECK(m.hwm <= 600u); // Dramatic compaction from 64,000 -> ~500 without relocating live slots!
        m.verify_partition_and_invariants(true);
    }

    // 100,000 randomized spawn/despawn/pending-removal/bonded/member/bond operations.
    {
        GrainSimModel m;
        XorShift64 rng(0xFACEFEED99887766ull);
        uint32_t max_hwm_seen = 0u;
        uint32_t total_shrinks = 0u;

        for (uint32_t op = 0u; op < 100000u; ++op) {
            const uint32_t action = rng.bound(100u);
            if (action < 40u) {
                if (m.live_list.size() < 4000u)
                    m.spawn_regular();
            } else if (action < 78u) {
                if (!m.live_list.empty()) {
                    const uint32_t idx = rng.bound(static_cast<uint32_t>(m.live_list.size()));
                    m.queue_removal(m.live_list[idx]);
                }
            } else if (action < 84u) {
                if (m.pending_bonded_slots.size() < 16u && m.live_list.size() < 4000u)
                    m.queue_bonded_spawn();
            } else if (action < 90u) {
                if (!m.live_list.empty()) {
                    const uint32_t s = m.live_list[rng.bound(static_cast<uint32_t>(m.live_list.size()))];
                    m.bond_map[s] = (rng.bound(2u) == 0u) ? rng.bound(1000u) : kInvalidSlotIndex;
                    if (s < m.member_map.size())
                        m.member_map[s] = (rng.bound(2u) == 0u) ? rng.bound(100u) : kInvalidSlotIndex;
                }
            } else if (action < 96u) {
                // Commit pending ops and run readback + shrink.
                m.commit_pending_bonded();
                m.commit_removals_tick();
                const auto r = m.run_readback_shrink();
                if (r.new_hwm < r.old_hwm)
                    total_shrinks += (r.old_hwm - r.new_hwm);
            } else {
                // Run readback while pending ops are still in-flight (must respect guards!).
                const auto r = m.run_readback_shrink();
                if (!m.pending_bonded_slots.empty())
                    CHECK(r.new_hwm == r.old_hwm);
            }

            if (m.hwm > max_hwm_seen)
                max_hwm_seen = m.hwm;

            if ((op & 0x3FFFu) == 0x3FFFu) {
                m.commit_pending_bonded();
                m.commit_removals_tick();
                m.run_readback_shrink();
                m.verify_partition_and_invariants(true);
            }
        }

        m.commit_pending_bonded();
        m.commit_removals_tick();
        m.run_readback_shrink();
        m.verify_partition_and_invariants(true);
        CHECK(total_shrinks > 0u);
        std::printf(
            "[PASS] Grain tail-shrink & free-stack tests (100k ops, max_hwm=%u, final_hwm=%u, total_shrunk=%u)\n",
            max_hwm_seen,
            m.hwm,
            total_shrinks
        );
    }
}

// ============================================================================
// 3. Scratch-Pooled Grain Hull-Plane Deduplication Tests
// ============================================================================

void write_f32_le(uint8_t* p, float v) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, 4u);
    p[0] = static_cast<uint8_t>(bits & 0xFFu);
    p[1] = static_cast<uint8_t>((bits >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((bits >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((bits >> 24u) & 0xFFu);
}

void test_hull_plane_dedup() {
    // 4 meshes: mesh 0 (3 planes), mesh 1 (empty), mesh 2 (5 planes), mesh 3 (4092 planes -> overflow test).
    std::vector<std::vector<uint8_t>> meshes(4);
    meshes[0].resize(3u * kHullPlaneBytes);
    for (size_t i = 0; i < meshes[0].size(); ++i)
        meshes[0][i] = static_cast<uint8_t>(0x10u + i);
    meshes[2].resize(5u * kHullPlaneBytes);
    for (size_t i = 0; i < meshes[2].size(); ++i)
        meshes[2][i] = static_cast<uint8_t>(0x80u + i);
    meshes[3].resize(4092u * kHullPlaneBytes, 0x5Au);

    // 6 hulls:
    //   0: type=1.0 (not convex hull)
    //   1: type=2.0, mesh_id=1 (mesh 0, 3 planes -> offset 100, count 3)
    //   2: type=2.0, mesh_id=2 (mesh 1, empty -> {0,0})
    //   3: type=2.0, mesh_id=1 (mesh 0 duplicate -> reuses offset 100, count 3)
    //   4: type=2.0, mesh_id=4 (mesh 3, 4092 planes -> 3+4092=4095 <= 4096 -> offset 103, count 4092)
    //   5: type=2.0, mesh_id=3 (mesh 2, 5 planes -> 4095+5=4100 > 4096 -> overflow! {0,0})
    std::vector<uint8_t> hulls(6u * kGrainHullStride, 0u);
    auto set_hull = [&](size_t idx, float type, float mesh_id) {
        uint8_t* h = hulls.data() + idx * kGrainHullStride;
        write_f32_le(h + kGrainHullTypeOffset, type);
        write_f32_le(h + kGrainHullMeshIdOffset, mesh_id);
    };
    set_hull(0, 1.0f, 1.0f);
    set_hull(1, 2.0f, 1.0f);
    set_hull(2, 2.0f, 2.0f);
    set_hull(3, 2.0f, 1.0f);
    set_hull(4, 2.0f, 4.0f);
    set_hull(5, 2.0f, 3.0f);

    std::vector<HullPlaneSpan> scratch(meshes.size());
    std::vector<uint8_t> out_planes(kMaxHullPlanes * kHullPlaneBytes, 0u);
    std::vector<HullPlaneSpan> out_refs(6u);

    const HullDedupResult r = grain_dedup_hull_planes_into(
        hulls.data(),
        6u,
        meshes.size(),
        100,
        scratch.data(),
        out_planes.data(),
        out_refs.data(),
        [&](size_t m) -> HullMeshPlaneView {
            if (meshes[m].empty())
                return {nullptr, nullptr};
            return {meshes[m].data(), meshes[m].data() + meshes[m].size()};
        }
    );

    CHECK(r.overflowed);
    CHECK(r.plane_count == 4095u);
    CHECK(out_refs[0].offset == 0 && out_refs[0].count == 0);
    CHECK(out_refs[1].offset == 100 && out_refs[1].count == 3);
    CHECK(out_refs[2].offset == 0 && out_refs[2].count == 0);
    CHECK(out_refs[3].offset == 100 && out_refs[3].count == 3);
    CHECK(out_refs[4].offset == 103 && out_refs[4].count == 4092);
    CHECK(out_refs[5].offset == 0 && out_refs[5].count == 0);
    CHECK(std::memcmp(out_planes.data(), meshes[0].data(), meshes[0].size()) == 0);
    CHECK(std::memcmp(out_planes.data() + 3u * kHullPlaneBytes, meshes[3].data(), meshes[3].size()) == 0);

    // Exact 4096 boundary succeeds without overflow.
    meshes[2].resize(1u * kHullPlaneBytes, 0xCCu);
    const HullDedupResult r2 = grain_dedup_hull_planes_into(
        hulls.data(),
        6u,
        meshes.size(),
        100,
        scratch.data(),
        out_planes.data(),
        out_refs.data(),
        [&](size_t m) -> HullMeshPlaneView {
            if (meshes[m].empty())
                return {nullptr, nullptr};
            return {meshes[m].data(), meshes[m].data() + meshes[m].size()};
        }
    );
    CHECK(!r2.overflowed);
    CHECK(r2.plane_count == 4096u);
    CHECK(out_refs[5].offset == 4195 && out_refs[5].count == 1);

    std::printf("[PASS] Scratch-pooled grain hull-plane deduplication tests\n");
}

// ============================================================================
// 4. Ground Flag Packing Tests + Deterministic Microbenchmark
// ============================================================================

// Branched stock-equivalent baseline for differential parity & benchmark comparison.
__attribute__((noinline))
void pack_ground_flags_stock_branched(
    uint8_t* dst,
    const uint8_t* src_base,
    const uint8_t* flag_b,
    const uint8_t* flag_c,
    const uint8_t* flag_d,
    size_t count
) {
    for (size_t i = 0u; i < count; ++i) {
        const uint8_t base = src_base[i];
        uint8_t ecx = base;
        if (flag_c[i] != 0u) {
            ecx = static_cast<uint8_t>(ecx | 0x02u);
        } else if (flag_d[i] != 0u) {
            ecx = static_cast<uint8_t>(ecx | 0xF8u);
        } else {
            ecx = static_cast<uint8_t>(ecx & 0x07u);
        }
        const uint8_t b_bit = (flag_b[i] != 0u) ? 0x04u : 0x00u;
        dst[i] = static_cast<uint8_t>(ecx | b_bit);
    }
}

void test_ground_flag_packing() {
    // 1. Exhaustive 2,048-case truth table (256 base bytes * 8 (b,c,d) combos),
    //    verified with multiple non-zero byte patterns (0x01, 0x7F, 0x80, 0xFF).
    constexpr size_t kCases = 256u * 8u;
    const uint8_t nz_vals[] = {0x01u, 0x02u, 0x7Fu, 0x80u, 0xFFu};

    for (uint8_t nz : nz_vals) {
        std::vector<uint8_t> a(kCases), b(kCases), c(kCases), d(kCases);
        std::vector<uint8_t> out_stock(kCases), out_scalar(kCases), out_avx2(kCases);

        size_t idx = 0u;
        for (uint32_t base = 0u; base < 256u; ++base) {
            for (uint32_t flags = 0u; flags < 8u; ++flags) {
                a[idx] = static_cast<uint8_t>(base);
                b[idx] = (flags & 1u) ? nz : 0u;
                c[idx] = (flags & 2u) ? nz : 0u;
                d[idx] = (flags & 4u) ? nz : 0u;
                const uint8_t s1 = pack_ground_flag_stock_one(a[idx], b[idx], c[idx], d[idx]);
                const uint8_t s2 = pack_ground_flag_branchless_one(a[idx], b[idx], c[idx], d[idx]);
                CHECK(s1 == s2);
                ++idx;
            }
        }
        CHECK(idx == kCases);

        pack_ground_flags_stock_branched(out_stock.data(), a.data(), b.data(), c.data(), d.data(), kCases);
        pack_ground_flags_scalar(out_scalar.data(), a.data(), b.data(), c.data(), d.data(), kCases);
        pack_ground_flags_avx2(out_avx2.data(), a.data(), b.data(), c.data(), d.data(), kCases);

        CHECK(std::memcmp(out_stock.data(), out_scalar.data(), kCases) == 0);
        CHECK(std::memcmp(out_stock.data(), out_avx2.data(), kCases) == 0);
    }

    // 2. Random differential parity across 9,860 blocks, edge sizes, and unaligned offsets.
    XorShift64 rng(0x986012345678ABCDull);
    const size_t test_sizes[] = {0u, 1u, 7u, 15u, 16u, 31u, 32u, 33u, 63u, 64u, 9859u, 9860u, 9861u};
    for (size_t sz : test_sizes) {
        const size_t pad = 32u;
        std::vector<uint8_t> a(sz + pad), b(sz + pad), c(sz + pad), d(sz + pad);
        std::vector<uint8_t> out_stock(sz + pad, 0xAAu);
        std::vector<uint8_t> out_scalar(sz + pad, 0xAAu);
        std::vector<uint8_t> out_avx2(sz + pad, 0xAAu);

        for (size_t i = 0; i < sz + pad; ++i) {
            a[i] = static_cast<uint8_t>(rng.next_u32());
            b[i] = (rng.bound(3u) == 0u) ? static_cast<uint8_t>(1u + rng.bound(255u)) : 0u;
            c[i] = (rng.bound(3u) == 0u) ? static_cast<uint8_t>(1u + rng.bound(255u)) : 0u;
            d[i] = (rng.bound(3u) == 0u) ? static_cast<uint8_t>(1u + rng.bound(255u)) : 0u;
        }

        const size_t off = rng.bound(17u);
        pack_ground_flags_stock_branched(
            out_stock.data() + off, a.data() + off, b.data() + off, c.data() + off, d.data() + off, sz
        );
        pack_ground_flags_scalar(
            out_scalar.data() + off, a.data() + off, b.data() + off, c.data() + off, d.data() + off, sz
        );
        pack_ground_flags_avx2(
            out_avx2.data() + off, a.data() + off, b.data() + off, c.data() + off, d.data() + off, sz
        );

        CHECK(std::memcmp(out_stock.data(), out_scalar.data(), sz + pad) == 0);
        CHECK(std::memcmp(out_stock.data(), out_avx2.data(), sz + pad) == 0);
    }

    // 3. Deterministic 9,860-block microbenchmark (stock branched vs scalar vs AVX2).
    constexpr size_t kBlockCount = 9860u;
    constexpr int kWarmup = 500;
    constexpr int kIters = 20000;
    std::vector<uint8_t> a(kBlockCount), b(kBlockCount), c(kBlockCount), d(kBlockCount);
    std::vector<uint8_t> dst_stock(kBlockCount), dst_scalar(kBlockCount), dst_avx2(kBlockCount);

    XorShift64 bench_rng(0x517CC1B727220A95ull);
    for (size_t i = 0; i < kBlockCount; ++i) {
        a[i] = static_cast<uint8_t>(bench_rng.next_u32());
        b[i] = (bench_rng.bound(4u) == 0u) ? 1u : 0u;
        c[i] = (bench_rng.bound(3u) == 0u) ? 1u : 0u;
        d[i] = (bench_rng.bound(2u) == 0u) ? 1u : 0u;
    }

    volatile uint8_t sink = 0u;
    auto bench_ns = [&](auto&& fn, uint8_t* dst) -> double {
        for (int i = 0; i < kWarmup; ++i)
            fn(dst, a.data(), b.data(), c.data(), d.data(), kBlockCount);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            fn(dst, a.data(), b.data(), c.data(), d.data(), kBlockCount);
            sink = static_cast<uint8_t>(sink ^ dst[i % kBlockCount]);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double total_ns =
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        return total_ns / static_cast<double>(kIters);
    };

    const double ns_stock = bench_ns(pack_ground_flags_stock_branched, dst_stock.data());
    const double ns_scalar = bench_ns(pack_ground_flags_scalar, dst_scalar.data());
    const double ns_avx2 = bench_ns(pack_ground_flags_avx2, dst_avx2.data());
    CHECK(std::memcmp(dst_stock.data(), dst_scalar.data(), kBlockCount) == 0);
    CHECK(std::memcmp(dst_stock.data(), dst_avx2.data(), kBlockCount) == 0);
    (void)sink;

    std::printf(
        "[PASS] Ground flag packing (2,048 truth table + 9,860-block parity) | "
        "stock=%.1f ns/call, branchless_scalar=%.1f ns/call, avx2=%.1f ns/call (%.2fx vs stock)\n",
        ns_stock,
        ns_scalar,
        ns_avx2,
        ns_stock / (ns_avx2 > 0.1 ? ns_avx2 : 0.1)
    );
}

} // namespace

int main() {
    test_ts_coalescing();
    test_grain_tail_shrink();
    test_hull_plane_dedup();
    test_ground_flag_packing();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED: %d check(s) failed.\n", g_failures);
        return 1;
    }
    std::printf("ALL GRAIN/GPU CORE OPTIMIZATION TESTS PASSED.\n");
    return 0;
}
