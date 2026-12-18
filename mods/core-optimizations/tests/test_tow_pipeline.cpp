// Host-side deterministic ASan+UBSan unit tests for tow-optimization contact cache epoch
// invalidation, O(n log n) large contact sorting, and build_and_solve gating.
#include "../src/contact_and_pipeline.cpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
alignas(64) static dt_chain::ChainRuntimeState g_test_chain_state{};
dt_chain::ChainRuntimeState* dt_chain_state_ptr = &g_test_chain_state;

static int g_stock_cp_calls = 0;
static int g_stock_bas_calls = 0;

DT_MS_ABI void* dt_chain_alloc(size_t bytes) { return std::malloc(bytes); }
DT_MS_ABI void dt_chain_free(void* ptr, size_t) { std::free(ptr); }
DT_MS_ABI dt_chain::DVec3* dt_stock_proxy_get_support(
    dt_chain::DVec3* out, const dt_chain::WrapShapeProxy*, const dt_chain::DVec3*) {
    if (out) *out = {{0.0, 0.0, 0.0, 0.0}};
    return out;
}
DT_MS_ABI uint8_t dt_stock_closest_point(
    const void*, const dt_chain::RawVec<dt_chain::DVec3>*,
    const dt_chain::Vec4f*, const dt_chain::Vec4f*,
    const dt_chain::DVec3* q, dt_chain::DVec3* out_closest) {
    ++g_stock_cp_calls;
    if (out_closest && q) {
        out_closest->v[0] = q->v[0] * 0.5;
        out_closest->v[1] = q->v[1] * 0.5;
        out_closest->v[2] = q->v[2] * 0.5;
        out_closest->v[3] = 0.0;
    }
    return 1u;
}
DT_MS_ABI uint8_t dt_stock_build_and_solve(void*, void* line_raw) {
    ++g_stock_bas_calls;
    auto* line = static_cast<uint8_t*>(line_raw);
    const size_t ld = dt_chain_state.line_tail_delta;
    *reinterpret_cast<int32_t*>(line + 0xbb0 + ld) += 1;
    return 1u;
}
DT_MS_ABI uint8_t dt_stock_solve_velocity_constraint(void*, void*) { return 1u; }
}  // extern "C"

namespace {

void test_contact_sort_small_medium_large() {
    using namespace dt_chain;
    // 1) Medium (n = 300 > 128): verify ascending order AND exact stability on ties.
    {
        constexpr size_t kN = 300;
        std::vector<NodeContactRaw> arr(kN);
        for (size_t i = 0; i < kN; ++i) {
            std::memset(&arr[i], 0, sizeof(NodeContactRaw));
            arr[i].node_idx = static_cast<int32_t>(i);
            arr[i].gap = static_cast<double>((i * 37u) % 23u) - 10.0;
            arr[i].rest[0] = static_cast<uint8_t>(i & 0xFFu);
            arr[i].rest[400] = static_cast<uint8_t>((i * 7u) & 0xFFu);
        }
        dt_chain_sort_node_contacts(arr.data(), arr.data() + arr.size());
        for (size_t i = 1; i < kN; ++i) {
            assert(arr[i - 1].gap <= arr[i].gap);
            if (arr[i - 1].gap == arr[i].gap) {
                assert(arr[i - 1].node_idx < arr[i].node_idx);
            }
            assert(arr[i].rest[0] == static_cast<uint8_t>(arr[i].node_idx & 0xFFu));
            assert(arr[i].rest[400] == static_cast<uint8_t>((arr[i].node_idx * 7u) & 0xFFu));
        }
    }

    // 2) Large (n = 1400 > 1024): verify O(n log n) in-place heapsort orders all gaps ascending.
    {
        constexpr size_t kN = 1400;
        std::vector<NodeContactRaw> arr(kN);
        uint32_t rng = 0xCAFEBABEu;
        for (size_t i = 0; i < kN; ++i) {
            rng = rng * 1664525u + 1013904223u;
            std::memset(&arr[i], 0, sizeof(NodeContactRaw));
            arr[i].node_idx = static_cast<int32_t>(i);
            arr[i].gap = static_cast<double>(static_cast<int32_t>(rng % 1000u) - 500) * 0.01;
        }
        dt_chain_sort_node_contacts(arr.data(), arr.data() + arr.size());
        for (size_t i = 1; i < kN; ++i) {
            assert(arr[i - 1].gap <= arr[i].gap);
        }
    }
}

void test_contact_cache_epoch_invalidation_on_world_switch() {
    using namespace dt_chain;
    alignas(16) uint8_t fake_hull[64]{};
    fake_hull[0x19] = 9u;  // Non-primitive subtype -> routes to GJK cache

    const Vec4f rot{{0.0f, 0.0f, 0.0f, 1.0f}};
    const Vec4f scale{{1.0f, 1.0f, 1.0f, 0.0f}};
    const DVec3 q{{1.25, -0.5, 0.75, 0.0}};
    DVec3 out{};

    alignas(16) uint8_t fake_line[0xC00]{};
    int world_a = 1, world_b = 2;

    // Bind World A via build_and_solve_gate.
    dt_chain_build_and_solve_gate(&world_a, fake_line);
    g_stock_cp_calls = 0;

    // First call misses GJK cache; second identical call hits cache (0 extra stock calls).
    assert(dt_chain_closest_point_to_contact(fake_hull, nullptr, &rot, &scale, &q, &out) == 1u);
    assert(g_stock_cp_calls == 1);
    assert(dt_chain_closest_point_to_contact(fake_hull, nullptr, &rot, &scale, &q, &out) == 1u);
    assert(g_stock_cp_calls == 1);

    // Switching to World B bumps cache_epoch -> even identical shape pointer address misses cleanly!
    dt_chain_build_and_solve_gate(&world_b, fake_line);
    assert(dt_chain_closest_point_to_contact(fake_hull, nullptr, &rot, &scale, &q, &out) == 1u);
    assert(g_stock_cp_calls == 2);
}

void test_build_and_solve_hard_cap() {
    using namespace dt_chain;
    alignas(16) uint8_t fake_line[0xC00]{};
    int world = 7;
    const size_t ld = dt_chain_state.line_tail_delta;
    const int calls_before = g_stock_bas_calls;
    *reinterpret_cast<int32_t*>(fake_line + 0xbb0 + ld) = 4;
    fake_line[0x799 + ld] = 0;
    dt_chain_build_and_solve_gate(&world, fake_line);
    assert(fake_line[0x799 + ld] == 1);
    assert(g_stock_bas_calls == calls_before + 1);
}

}  // namespace

int main() {
    test_contact_sort_small_medium_large();
    test_contact_cache_epoch_invalidation_on_world_switch();
    test_build_and_solve_hard_cap();
    std::printf("ALL tow_pipeline host tests PASSED.\n");
    return 0;
}
