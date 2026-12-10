// Host-Side C++20 ASan+UBSan Test Suite for Dirt Town Vehicle Framework Grade-Grid (vf_grade_grid.h).
// Verifies:
//   1. POD layout static assertions (DtGradeStick 0x18 B, DtGradeArea 0x20 B)
//   2. Pointer/memory safety against null, unaligned, non-canonical, inverted, misaligned-span,
//      oversized (> 4096) stick vectors, corrupt cap pointers, and non-finite stick coordinates
//   3. Fast-reject on empty grade areas and out-of-range queries (zero evaluator callbacks)
//   4. Multi-area nearest selection (pad TIN & road polyline), grade_revision tracking,
//      and distance-ordered fallback when closer areas return 0 or non-finite samples
//   5. on_grade_tol_m reading & clamping [0.01, 0.50] (both Build 27184849 & 27140130 layouts)
//      plus cut/fill sign convention (+CUT / 0 ON GRADE / -FILL)
//   6. Operator grade offset nudge (, / .) clamping [-1.50, +1.50] m and zero-return snap
//   7. S70 skid-steer bucket edge auto-grade closed-loop convergence within +/-15 mm without
//      oscillation, boom mechanical stops, and immediate yield on manual boom input
//   8. TX240 trencher depth-hold tracking across undulating terrain onto flat & sloped grade planes
//   9. Freestanding compact HUD cut/fill text formatting and truncation safety

#include "vf_grade_grid.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using namespace dt_vf;

int g_checks = 0;

void require_true(bool cond, const char* expr, int line) {
    ++g_checks;
    if (!cond) {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
        std::abort();
    }
}

#define CHECK(expr) require_true((expr), #expr, __LINE__)

constexpr GradeLookupOffsets kBuild27267753Offsets{
    0x1610u,  // off_world_grade_areas
    0x1710u,  // off_world_grade_surfaces
    0x1A10u,  // off_world_grade_revision
    0x1A3Cu,  // off_world_grade_cfg
    0x119D4u, // off_world_on_grade_tol
};

constexpr GradeLookupOffsets kBuild27184849Offsets{
    0x1640u,  // off_world_grade_areas
    0x1740u,  // off_world_grade_surfaces
    0x1980u,  // off_world_grade_revision
    0x19ACu,  // off_world_grade_cfg
    0x11750u, // off_world_on_grade_tol
};

constexpr GradeLookupOffsets kBuild27140130Offsets{
    0x1640u,  // off_world_grade_areas
    0x1740u,  // off_world_grade_surfaces
    0x1980u,  // off_world_grade_revision
    0x19ACu,  // off_world_grade_cfg
    0x11574u, // off_world_on_grade_tol
};

struct MockWorld {
    alignas(16) uint8_t mem[0x12000u]{};

    DtGradeArea* area_ptr(uint32_t idx, const GradeLookupOffsets& off = kBuild27184849Offsets) {
        return reinterpret_cast<DtGradeArea*>(mem + off.off_world_grade_areas) + idx;
    }

    void bind_area_sticks(uint32_t idx, uint8_t is_road, std::vector<DtGradeStick>& sticks,
                          const GradeLookupOffsets& off = kBuild27184849Offsets) {
        DtGradeArea* a = area_ptr(idx, off);
        a->is_road_mode = is_road;
        a->next_stick_id = static_cast<uint32_t>(sticks.size() + 1u);
        a->sticks_begin = sticks.empty() ? nullptr : sticks.data();
        a->sticks_end   = sticks.empty() ? nullptr : (sticks.data() + sticks.size());
        a->sticks_cap   = sticks.empty() ? nullptr : (sticks.data() + sticks.capacity());
    }

    void set_revision(uint32_t rev, const GradeLookupOffsets& off = kBuild27184849Offsets) {
        std::memcpy(mem + off.off_world_grade_revision, &rev, sizeof(rev));
    }

    void set_on_grade_tol(float tol_m, const GradeLookupOffsets& off = kBuild27184849Offsets) {
        std::memcpy(mem + off.off_world_on_grade_tol, &tol_m, sizeof(tol_m));
    }

    void set_grade_step(float step_m, const GradeLookupOffsets& off = kBuild27184849Offsets) {
        std::memcpy(mem + off.off_world_grade_cfg, &step_m, sizeof(step_m));
    }
};

// Direct Win64-ABI function pointer mock to verify GradeSampleAreaFn invocation path.
struct StaticAbMockState {
    int calls = 0;
    uint32_t last_area = 0xFFFFFFFFu;
    float plane_y0 = 10.0f;
    float slope_x  = 0.04f;
    float slope_z  = -0.02f;
};
StaticAbMockState g_abi_mock{};

uint8_t VF_GRADE_ABI mock_abi_sample_area(
    const void* world, uint32_t area, float x, float z,
    float* out_y, float* out_gx, float* out_gz) {
    (void)world;
    ++g_abi_mock.calls;
    g_abi_mock.last_area = area;
    if (out_y)  *out_y  = g_abi_mock.plane_y0 + g_abi_mock.slope_x * x + g_abi_mock.slope_z * z;
    if (out_gx) *out_gx = g_abi_mock.slope_x;
    if (out_gz) *out_gz = g_abi_mock.slope_z;
    return 1u;
}

uint8_t plain_cpp_sample_area(
    const void* world, uint32_t area, float x, float z,
    float* out_y, float* out_gx, float* out_gz) {
    (void)world;
    (void)area;
    (void)x;
    (void)z;
    if (out_y)  *out_y  = 12.5f;
    if (out_gx) *out_gx = 0.0f;
    if (out_gz) *out_gz = 0.0f;
    return 1u;
}

void test_corrupt_and_invalid_pointers() {
    uint32_t rev = 999u;
    CHECK(!safe_world_has_any_grade_sticks(nullptr, kBuild27184849Offsets, &rev));
    CHECK(rev == 0u);

    // Small integer / non-canonical / kernel-space / misaligned world pointers must never dereference.
    const void* bad_worlds[] = {
        reinterpret_cast<const void*>(uintptr_t{0x6u}),
        reinterpret_cast<const void*>(uintptr_t{0xFFFFu}),
        reinterpret_cast<const void*>(uintptr_t{0x0000800000000000ull}),
        reinterpret_cast<const void*>(uintptr_t{0xFFFF800000001000ull}),
        reinterpret_cast<const void*>(uintptr_t{0xFFFFFFFFFFFFFFF8ull}),
    };
    for (const void* bw : bad_worlds) {
        CHECK(!safe_world_has_any_grade_sticks(bw, kBuild27184849Offsets, &rev));
        CHECK(rev == 0u);
        CHECK(safe_find_nearest_grade_area(bw, kBuild27184849Offsets, 0.0f, 0.0f) == -1);
        CHECK(std::fabs(safe_read_on_grade_tol(bw, kBuild27184849Offsets) - 0.05f) < 1e-6f);
        g_abi_mock.calls = 0;
        const GradeSampleResult r = query_world_grade_surface(
            bw, kBuild27184849Offsets, mock_abi_sample_area, 0.0f, 0.0f, 10.0f);
        CHECK(!r.valid);
        CHECK(g_abi_mock.calls == 0);
    }

    // Misaligned world pointer (base + 1, base + 4) rejected by 8-byte alignment check.
    MockWorld w{};
    CHECK(!safe_world_has_any_grade_sticks(w.mem + 1u, kBuild27184849Offsets));
    CHECK(!safe_world_has_any_grade_sticks(w.mem + 4u, kBuild27184849Offsets));

    // Zero offsets safely rejected.
    const GradeLookupOffsets zero_off{};
    CHECK(!safe_world_has_any_grade_sticks(w.mem, zero_off));
    CHECK(safe_find_nearest_grade_area(w.mem, zero_off, 0.0f, 0.0f) == -1);
    CHECK(std::fabs(safe_read_on_grade_tol(w.mem, zero_off) - 0.05f) < 1e-6f);

    // Corrupt area vector slots must all be rejected cleanly without dereferencing.
    std::vector<DtGradeStick> real_sticks(2u);
    real_sticks[0] = {1.0f, 2.0f, 10.0f, 9.0f, 0, 1u};
    real_sticks[1] = {3.0f, 4.0f, 10.0f, 9.0f, 0, 2u};

    // Slot 0: small integer pointers
    w.area_ptr(0u)->sticks_begin = reinterpret_cast<DtGradeStick*>(uintptr_t{0x100u});
    w.area_ptr(0u)->sticks_end   = reinterpret_cast<DtGradeStick*>(uintptr_t{0x130u});
    // Slot 1: misaligned begin pointer
    w.area_ptr(1u)->sticks_begin = reinterpret_cast<DtGradeStick*>(
        reinterpret_cast<uintptr_t>(real_sticks.data()) + 2u);
    w.area_ptr(1u)->sticks_end   = reinterpret_cast<DtGradeStick*>(
        reinterpret_cast<uintptr_t>(real_sticks.data()) + 2u + sizeof(DtGradeStick));
    // Slot 2: inverted end < begin
    w.area_ptr(2u)->sticks_begin = real_sticks.data() + 1u;
    w.area_ptr(2u)->sticks_end   = real_sticks.data();
    // Slot 3: span not a multiple of sizeof(DtGradeStick) (0x18)
    w.area_ptr(3u)->sticks_begin = real_sticks.data();
    w.area_ptr(3u)->sticks_end   = reinterpret_cast<DtGradeStick*>(
        reinterpret_cast<uintptr_t>(real_sticks.data()) + 12u);
    // Slot 4: oversized stick count (4097 > 4096) — never dereferenced!
    w.area_ptr(4u)->sticks_begin = real_sticks.data();
    w.area_ptr(4u)->sticks_end   = real_sticks.data() + 4097u;
    w.area_ptr(4u)->sticks_cap   = real_sticks.data() + 4097u;
    // Slot 5: non-null corrupt sticks_cap (< end)
    w.area_ptr(5u)->sticks_begin = real_sticks.data();
    w.area_ptr(5u)->sticks_end   = real_sticks.data() + 2u;
    w.area_ptr(5u)->sticks_cap   = real_sticks.data() + 1u;
    // Slot 6: kernel-space pointers
    w.area_ptr(6u)->sticks_begin = reinterpret_cast<DtGradeStick*>(uintptr_t{0xFFFF800000100000ull});
    w.area_ptr(6u)->sticks_end   = reinterpret_cast<DtGradeStick*>(uintptr_t{0xFFFF800000100030ull});

    CHECK(!safe_world_has_any_grade_sticks(w.mem, kBuild27184849Offsets));
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 1.0f, 2.0f) == -1);

    // Exact upper bound: 4096 sticks IS accepted.
    std::vector<DtGradeStick> max_sticks(kMaxGradeSticksPerArea);
    for (size_t i = 0; i < max_sticks.size(); ++i) {
        max_sticks[i] = {1000.0f + static_cast<float>(i), 0.0f, 10.0f, 9.0f, 0, static_cast<uint32_t>(i + 1u)};
    }
    max_sticks[4095] = {5.0f, -3.0f, 10.0f, 9.0f, 0, 4096u};
    w.bind_area_sticks(7u, 0u, max_sticks);
    CHECK(safe_world_has_any_grade_sticks(w.mem, kBuild27184849Offsets));
    uint32_t found_id = 0u;
    float found_d2 = -1.0f;
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 5.0f, -3.0f, 250.0f,
                                       &found_id, &found_d2) == 7);
    CHECK(found_id == 4096u);
    CHECK(found_d2 < 1e-6f);

    // Null sticks_cap is tolerated for minimal mock fixtures when begin/end are valid.
    w.area_ptr(7u)->sticks_cap = nullptr;
    CHECK(safe_world_has_any_grade_sticks(w.mem, kBuild27184849Offsets));

    // Non-finite stick coordinates are skipped while valid sticks in the same vector still match.
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();
    std::vector<DtGradeStick> mixed_sticks = {
        {qnan, 0.0f, 10.0f, 9.0f, 0, 10u},
        {0.0f, pinf, 10.0f, 9.0f, 0, 11u},
        {0.0f, 0.0f, qnan,  9.0f, 0, 12u},
        {4.0f, 3.0f, 11.0f, 10.0f, 0, 13u},
    };
    w.bind_area_sticks(7u, 1u, mixed_sticks);
    uint8_t is_road = 0u;
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 0.0f, 0.0f, 250.0f,
                                       &found_id, &found_d2, &is_road) == 7);
    CHECK(found_id == 13u);
    CHECK(std::fabs(found_d2 - 25.0f) < 1e-4f);
    CHECK(is_road == 1u);

    // Non-finite query coordinates and negative search radius rejected cleanly.
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, qnan, 0.0f) == -1);
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 0.0f, pinf) == -1);
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 0.0f, 0.0f, -1.0f) == -1);
    CHECK(!query_world_grade_surface(w.mem, kBuild27184849Offsets, nullptr, 0.0f, 0.0f, 10.0f).valid);
    CHECK(!query_world_grade_surface(w.mem, kBuild27184849Offsets, mock_abi_sample_area, 0.0f, 0.0f, qnan).valid);
}

void test_empty_fast_reject() {
    MockWorld w{};
    w.set_revision(19u);
    // Also test non-null empty vector (begin == end != nullptr).
    std::vector<DtGradeStick> dummy(1u);
    w.area_ptr(2u)->sticks_begin = dummy.data();
    w.area_ptr(2u)->sticks_end   = dummy.data();
    w.area_ptr(2u)->sticks_cap   = dummy.data() + 1u;

    uint32_t rev = 0u;
    CHECK(!safe_world_has_any_grade_sticks(w.mem, kBuild27184849Offsets, &rev));
    CHECK(rev == 19u);
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 0.0f, 0.0f) == -1);

    int calls = 0;
    const GradeSampleResult r = query_world_grade_surface(
        w.mem, kBuild27184849Offsets,
        [&](const void*, uint32_t, float, float, float* oy, float* ogx, float* ogz) -> uint8_t {
            ++calls;
            *oy = 10.0f; *ogx = 0.0f; *ogz = 0.0f;
            return 1u;
        },
        0.0f, 0.0f, 10.0f);
    CHECK(!r.valid);
    CHECK(r.area_idx == -1);
    CHECK(r.revision == 19u);
    CHECK(calls == 0);

    // Stick present but strictly outside max_search_dist_m -> fast-reject with zero callbacks.
    std::vector<DtGradeStick> far_stick = {{300.0f, 0.0f, 10.0f, 9.0f, 0, 1u}};
    w.bind_area_sticks(0u, 0u, far_stick);
    CHECK(safe_world_has_any_grade_sticks(w.mem, kBuild27184849Offsets));
    const GradeSampleResult r_far = query_world_grade_surface(
        w.mem, kBuild27184849Offsets,
        [&](const void*, uint32_t, float, float, float* oy, float* ogx, float* ogz) -> uint8_t {
            ++calls;
            *oy = 10.0f; *ogx = 0.0f; *ogz = 0.0f;
            return 1u;
        },
        0.0f, 0.0f, 10.0f, 0.0f, 250.0f);
    CHECK(!r_far.valid);
    CHECK(calls == 0);
}

void test_multi_area_selection_revision_and_fallback() {
    MockWorld w{};
    w.set_revision(7u);
    w.set_on_grade_tol(0.05f);

    std::vector<DtGradeStick> pad_a5  = {{5.0f, 0.0f, 10.0f, 9.5f, 0, 501u}};
    std::vector<DtGradeStick> road_a6 = {{12.0f, 0.0f, 11.2f, 10.8f, 0, 601u}, {24.0f, 0.0f, 11.6f, 11.2f, 0, 602u}};
    std::vector<DtGradeStick> pad_a2  = {{25.0f, 0.0f, 9.0f, 8.5f, 0, 201u}};
    std::vector<DtGradeStick> pad_a1  = {{40.0f, 0.0f, 8.0f, 7.5f, 0, 101u}};

    w.bind_area_sticks(5u, 0u, pad_a5);
    w.bind_area_sticks(6u, 1u, road_a6);
    w.bind_area_sticks(2u, 0u, pad_a2);
    w.bind_area_sticks(1u, 0u, pad_a1);

    uint32_t stick_id = 0u;
    float dist_sq = 0.0f;
    uint8_t is_road = 99u;
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 0.0f, 0.0f, 250.0f,
                                       &stick_id, &dist_sq, &is_road) == 5);
    CHECK(stick_id == 501u);
    CHECK(std::fabs(dist_sq - 25.0f) < 1e-4f);
    CHECK(is_road == 0u);

    // Query near road area 6 -> selects road_a6 directly.
    CHECK(safe_find_nearest_grade_area(w.mem, kBuild27184849Offsets, 13.0f, 0.0f, 250.0f,
                                       &stick_id, &dist_sq, &is_road) == 6);
    CHECK(stick_id == 601u);
    CHECK(is_road == 1u);

    // Fallback test: at (0, 0), nearest is Area 5 (5 m), then Area 6 (12 m), Area 2 (25 m), Area 1 (40 m).
    // Area 5 returns 0 (query point outside Area 5's TIN); Area 6 (road) covers (0, 0) and returns 1.
    std::vector<uint32_t> order;
    const GradeSampleResult r_fb = query_world_grade_surface(
        w.mem, kBuild27184849Offsets,
        [&](const void* world_arg, uint32_t area, float x, float z,
            float* oy, float* ogx, float* ogz) -> uint8_t {
            CHECK(world_arg == w.mem);
            order.push_back(area);
            if (area == 5u) return 0u;
            if (area == 6u) {
                *oy  = 11.0f + 0.03f * x - 0.01f * z;
                *ogx = 0.03f;
                *ogz = -0.01f;
                return 1u;
            }
            *oy = 8.0f; *ogx = 0.0f; *ogz = 0.0f;
            return 1u;
        },
        0.0f, 0.0f, 11.24f, 0.0f);

    CHECK(r_fb.valid);
    CHECK(r_fb.area_idx == 6);
    CHECK(r_fb.is_road_mode == 1u);
    CHECK(r_fb.revision == 7u);
    CHECK(order.size() == 2u && order[0] == 5u && order[1] == 6u);
    CHECK(std::fabs(r_fb.target_y_m - 11.0f) < 1e-5f);
    CHECK(std::fabs(r_fb.grad_x - 0.03f) < 1e-5f);
    CHECK(std::fabs(r_fb.grad_z - (-0.01f)) < 1e-5f);
    CHECK(std::fabs(r_fb.cut_fill_m - 0.24f) < 1e-5f);
    CHECK(r_fb.status == 1);

    // Non-finite sample from nearest area triggers distance-ordered fallback to next valid area.
    order.clear();
    w.set_revision(42u);
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const GradeSampleResult r_nan_fb = query_world_grade_surface(
        w.mem, kBuild27184849Offsets,
        [&](const void*, uint32_t area, float, float, float* oy, float* ogx, float* ogz) -> uint8_t {
            order.push_back(area);
            if (area == 5u) { *oy = qnan; *ogx = 0.0f; *ogz = 0.0f; return 1u; }
            if (area == 6u) return 0u;
            if (area == 2u) { *oy = 9.5f; *ogx = 0.0f; *ogz = 0.0f; return 1u; }
            return 0u;
        },
        0.0f, 0.0f, 9.35f);
    CHECK(r_nan_fb.valid);
    CHECK(r_nan_fb.area_idx == 2);
    CHECK(r_nan_fb.is_road_mode == 0u);
    CHECK(r_nan_fb.revision == 42u);
    CHECK(order.size() == 3u && order[0] == 5u && order[1] == 6u && order[2] == 2u);
    CHECK(std::fabs(r_nan_fb.cut_fill_m - (-0.15f)) < 1e-5f);
    CHECK(r_nan_fb.status == -1);

    // Verify both Win64-ABI function pointer AND plain C++ function overloads work cleanly.
    g_abi_mock = {};
    const GradeSampleResult r_abi = query_world_grade_surface(
        w.mem, kBuild27184849Offsets, mock_abi_sample_area, 10.0f, 5.0f, 10.30f);
    CHECK(r_abi.valid);
    CHECK(g_abi_mock.calls == 1);
    CHECK(g_abi_mock.last_area == 6u);
    CHECK(std::fabs(r_abi.target_y_m - 10.30f) < 1e-5f);
    CHECK(r_abi.status == 0);

    const GradeSampleResult r_plain = query_world_grade_surface(
        w.mem, kBuild27184849Offsets, plain_cpp_sample_area, 5.0f, 0.0f, 12.50f);
    CHECK(r_plain.valid);
    CHECK(r_plain.area_idx == 5);
    CHECK(r_plain.status == 0);
}

void test_tolerance_clamping_and_cut_fill_signs() {
    MockWorld w{};
    std::vector<DtGradeStick> s = {{0.0f, 0.0f, 10.0f, 9.5f, 0, 1u}};
    w.bind_area_sticks(0u, 0u, s);

    // Build 27267753 (0x1610..0x119D4) & Build 27140130 (0x11574) offsets work identically to Build 27184849 (0x11750).
    {
        MockWorld w_staging{};
        w_staging.set_on_grade_tol(0.09f, kBuild27267753Offsets);
        CHECK(std::fabs(safe_read_on_grade_tol(w_staging.mem, kBuild27267753Offsets) - 0.09f) < 1e-6f);
        w_staging.set_grade_step(0.15f, kBuild27267753Offsets);
        CHECK(std::fabs(safe_read_grade_step_m(w_staging.mem, kBuild27267753Offsets) - 0.15f) < 1e-6f);
        w_staging.set_revision(77u, kBuild27267753Offsets);
        w_staging.bind_area_sticks(2u, 1u, s, kBuild27267753Offsets);
        uint32_t staging_rev = 0u;
        CHECK(safe_world_has_any_grade_sticks(w_staging.mem, kBuild27267753Offsets, &staging_rev));
        CHECK(staging_rev == 77u);
    }
    w.set_on_grade_tol(0.08f, kBuild27140130Offsets);
    CHECK(std::fabs(safe_read_on_grade_tol(w.mem, kBuild27140130Offsets) - 0.08f) < 1e-6f);

    // Invalid / zero / negative / NaN / Inf / corrupt huge -> fallback 0.05 m.
    const float invalid_tols[] = {
        0.0f, -0.05f, 1e-40f, 50.0f,
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
    };
    for (float t : invalid_tols) {
        w.set_on_grade_tol(t);
        CHECK(std::fabs(safe_read_on_grade_tol(w.mem, kBuild27184849Offsets) - 0.05f) < 1e-6f);
    }

    // Clamping to [0.01, 0.50] m.
    w.set_on_grade_tol(0.005f);
    CHECK(std::fabs(safe_read_on_grade_tol(w.mem, kBuild27184849Offsets) - 0.01f) < 1e-6f);
    w.set_on_grade_tol(0.12f);
    CHECK(std::fabs(safe_read_on_grade_tol(w.mem, kBuild27184849Offsets) - 0.12f) < 1e-6f);
    w.set_on_grade_tol(0.85f);
    CHECK(std::fabs(safe_read_on_grade_tol(w.mem, kBuild27184849Offsets) - 0.50f) < 1e-6f);

    // Grade step config helper.
    w.set_grade_step(0.0f);
    CHECK(std::fabs(safe_read_grade_step_m(w.mem, kBuild27184849Offsets) - 0.05f) < 1e-6f);
    w.set_grade_step(0.10f);
    CHECK(std::fabs(safe_read_grade_step_m(w.mem, kBuild27184849Offsets) - 0.10f) < 1e-6f);

    // Cut/Fill sign & status with tol = 0.05 m, target_y = 10.00 m, offset = +0.10 m (effective = 10.10 m).
    w.set_on_grade_tol(0.05f);
    auto flat_10 = [](const void*, uint32_t, float, float, float* oy, float* ogx, float* ogz) -> uint8_t {
        *oy = 10.0f; *ogx = 0.0f; *ogz = 0.0f;
        return 1u;
    };

    const GradeSampleResult cut = query_world_grade_surface(w.mem, kBuild27184849Offsets, flat_10, 0.0f, 0.0f, 10.34f, 0.10f);
    CHECK(cut.valid && cut.status == 1);
    CHECK(std::fabs(cut.effective_target_y_m - 10.10f) < 1e-5f);
    CHECK(std::fabs(cut.cut_fill_m - 0.24f) < 1e-5f);

    const GradeSampleResult on_hi = query_world_grade_surface(w.mem, kBuild27184849Offsets, flat_10, 0.0f, 0.0f, 10.145f, 0.10f);
    CHECK(on_hi.valid && on_hi.status == 0);

    const GradeSampleResult on_lo = query_world_grade_surface(w.mem, kBuild27184849Offsets, flat_10, 0.0f, 0.0f, 10.055f, 0.10f);
    CHECK(on_lo.valid && on_lo.status == 0);

    const GradeSampleResult fill = query_world_grade_surface(w.mem, kBuild27184849Offsets, flat_10, 0.0f, 0.0f, 9.95f, 0.10f);
    CHECK(fill.valid && fill.status == -1);
    CHECK(std::fabs(fill.cut_fill_m - (-0.15f)) < 1e-5f);
}

void test_nudge_offset_clamping() {
    float off = 0.0f;
    for (int i = 0; i < 40; ++i) {
        off = nudge_grade_offset_m(off, +1);
    }
    CHECK(std::fabs(off - 1.50f) < 1e-6f);

    for (int i = 0; i < 80; ++i) {
        off = nudge_grade_offset_m(off, -1);
    }
    CHECK(std::fabs(off - (-1.50f)) < 1e-6f);

    // 20 nudges up then 20 nudges down returns to exact 0.0f with no binary-float residue.
    off = 0.0f;
    for (int i = 0; i < 20; ++i) off = nudge_grade_offset_m(off, +1, 0.05f);
    CHECK(std::fabs(off - 1.00f) < 1e-5f);
    for (int i = 0; i < 20; ++i) off = nudge_grade_offset_m(off, -1, 0.05f);
    CHECK(off == 0.0f);

    // Dir == 0 clamps without stepping; NaN recovers cleanly.
    CHECK(std::fabs(nudge_grade_offset_m(3.0f, 0) - 1.50f) < 1e-6f);
    CHECK(std::fabs(nudge_grade_offset_m(std::numeric_limits<float>::quiet_NaN(), +1) - 0.05f) < 1e-6f);
}

void test_s70_grade_follow_convergence_and_override() {
    // S70 lift_arms actuator bounds from vf_blueprints.h: [-0.16, +1.01] rad, rate 0.58 rad/s.
    constexpr float kMinBoomRad = -0.16f;
    constexpr float kMaxBoomRad =  1.01f;
    constexpr float kBoomRateRadS = 0.58f;
    constexpr float kChassisY = 10.00f;
    constexpr float kArmLenM = 2.05f;
    constexpr float kDt = 1.0f / 60.0f;

    auto bucket_edge_y = [&](float boom_rad) -> float {
        return kChassisY + 0.35f + kArmLenM * std::sin(boom_rad);
    };

    // Case A: Lower from high boom (+0.65 rad) onto target_y = 10.45 m + 0.10 m offset = 10.55 m.
    {
        float boom = 0.65f;
        const float target_y = 10.45f;
        const float offset_m = 0.10f;
        const float eff_y = target_y + offset_m;
        int sign_flips = 0;
        float prev_err = bucket_edge_y(boom) - eff_y;
        CHECK(prev_err > 0.50f);

        for (int step = 0; step < 240; ++step) {
            const float edge_y = bucket_edge_y(boom);
            GradeSampleResult g{};
            g.valid = true;
            g.target_y_m = target_y;
            g.offset_m = offset_m;
            g.effective_target_y_m = eff_y;
            g.tool_y_m = edge_y;
            g.cut_fill_m = edge_y - eff_y;

            const float cmd = compute_s70_grade_follow_boom_cmd(
                g, boom, kMinBoomRad, kMaxBoomRad, 0.0f);
            CHECK(cmd >= -0.85f && cmd <= 0.85f);
            CHECK(cmd <= 0.0f); // Strictly lowering, never overshoots and bounces back up!

            boom = clampf(boom + cmd * kBoomRateRadS * kDt, kMinBoomRad, kMaxBoomRad);
            const float cur_err = bucket_edge_y(boom) - eff_y;
            if ((prev_err > 0.001f && cur_err < -0.001f) || (prev_err < -0.001f && cur_err > 0.001f)) {
                ++sign_flips;
            }
            prev_err = cur_err;
        }
        const float final_err = std::fabs(bucket_edge_y(boom) - eff_y);
        CHECK(final_err <= 0.015f);
        CHECK(sign_flips == 0);
    }

    // Case B: Raise from low boom (-0.12 rad) onto higher target_y = 11.20 m.
    {
        float boom = -0.12f;
        const float eff_y = 11.20f;
        int sign_flips = 0;
        float prev_err = bucket_edge_y(boom) - eff_y;
        CHECK(prev_err < -0.50f);

        for (int step = 0; step < 240; ++step) {
            const float edge_y = bucket_edge_y(boom);
            GradeSampleResult g{};
            g.valid = true;
            g.effective_target_y_m = eff_y;
            g.tool_y_m = edge_y;
            g.cut_fill_m = edge_y - eff_y;

            const float cmd = compute_s70_grade_follow_boom_cmd(
                g, boom, kMinBoomRad, kMaxBoomRad, 0.0f);
            CHECK(cmd >= 0.0f && cmd <= 0.85f);
            boom = clampf(boom + cmd * kBoomRateRadS * kDt, kMinBoomRad, kMaxBoomRad);

            const float cur_err = bucket_edge_y(boom) - eff_y;
            if ((prev_err > 0.001f && cur_err < -0.001f) || (prev_err < -0.001f && cur_err > 0.001f)) {
                ++sign_flips;
            }
            prev_err = cur_err;
        }
        CHECK(std::fabs(bucket_edge_y(boom) - eff_y) <= 0.015f);
        CHECK(sign_flips == 0);
    }

    // Case C: Immediate yield on manual boom input, deadband silence, and travel-limit stops.
    {
        GradeSampleResult high{};
        high.valid = true;
        high.cut_fill_m = 0.40f;

        GradeSampleResult low{};
        low.valid = true;
        low.cut_fill_m = -0.40f;

        // Manual override yields immediately on ANY deliberate Raise (> +0.01) or Lower (<= -0.05).
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  0.015f) == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  0.04f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  0.08f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  0.12f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  1.00f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad, -0.05f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad, -0.25f)  == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,
                                                std::numeric_limits<float>::quiet_NaN()) == 0.0f);
        // Tiny sub-deadzone neutral noise (<= +0.01 and > -0.05) does not cancel grade-follow.
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad,  0.005f) < -0.50f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, 0.30f, kMinBoomRad, kMaxBoomRad, -0.04f)  < -0.50f);

        // Inside deadband (<= 0.012 m) returns exact 0.0f (zero chatter).
        GradeSampleResult on_grade{};
        on_grade.valid = true;
        on_grade.cut_fill_m = 0.011f;
        CHECK(compute_s70_grade_follow_boom_cmd(on_grade, 0.30f, kMinBoomRad, kMaxBoomRad, 0.0f) == 0.0f);

        // Travel limits block motion past stop while permitting motion back off stop.
        CHECK(compute_s70_grade_follow_boom_cmd(high, kMinBoomRad, kMinBoomRad, kMaxBoomRad, 0.0f) == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(low,  kMinBoomRad, kMinBoomRad, kMaxBoomRad, 0.0f) > 0.50f);
        CHECK(compute_s70_grade_follow_boom_cmd(low,  kMaxBoomRad, kMinBoomRad, kMaxBoomRad, 0.0f) == 0.0f);
        CHECK(compute_s70_grade_follow_boom_cmd(high, kMaxBoomRad, kMinBoomRad, kMaxBoomRad, 0.0f) < -0.50f);

        // Invalid grade -> 0.0f.
        GradeSampleResult invalid{};
        invalid.valid = false;
        invalid.cut_fill_m = 0.50f;
        CHECK(compute_s70_grade_follow_boom_cmd(invalid, 0.30f, kMinBoomRad, kMaxBoomRad, 0.0f) == 0.0f);
    }
}

void test_tx240_grade_follow_trench_depth() {
    // 1. Undulating terrain onto a flat blueprint invert plane (target = 10.85, offset = -0.15 -> 10.70 m).
    int in_range_samples = 0;
    for (int i = 0; i <= 80; ++i) {
        const float x = static_cast<float>(i) * 0.5f;
        const float ground_y = 11.85f + 0.55f * std::sin(0.25f * x) + 0.25f * std::cos(0.60f * x);
        GradeSampleResult g{};
        g.valid = true;
        g.target_y_m = 10.85f;
        g.offset_m = -0.15f;
        g.effective_target_y_m = 10.70f;

        const float depth = compute_tx240_grade_follow_target_depth(g, ground_y);
        CHECK(depth >= 0.25f && depth <= 2.05f);
        const float raw_depth = ground_y - g.effective_target_y_m;
        if (raw_depth >= 0.25f && raw_depth <= 2.05f) {
            const float trench_bottom_y = ground_y - depth;
            CHECK(std::fabs(trench_bottom_y - 10.70f) < 1e-5f);
            ++in_range_samples;
        }
    }
    CHECK(in_range_samples > 60);

    // 2. Sloped blueprint road grade (+4% slope) across hills & shallow hollows + clamping checks.
    bool saw_min_clamp = false;
    bool saw_max_clamp = false;
    bool saw_sloped_match = false;
    for (int i = 0; i <= 60; ++i) {
        const float x = static_cast<float>(i);
        const float grade_y = 10.00f + 0.04f * x;
        const float ground_y = grade_y + 1.15f + 1.35f * std::sin(0.15f * x);
        GradeSampleResult g{};
        g.valid = true;
        g.is_road_mode = 1u;
        g.target_y_m = grade_y;
        g.effective_target_y_m = grade_y;

        const float depth = compute_tx240_grade_follow_target_depth(g, ground_y, 0.25f, 2.05f, 0.85f);
        CHECK(depth >= 0.25f && depth <= 2.05f);
        if (ground_y - grade_y < 0.25f) {
            CHECK(std::fabs(depth - 0.25f) < 1e-6f);
            saw_min_clamp = true;
        } else if (ground_y - grade_y > 2.05f) {
            CHECK(std::fabs(depth - 2.05f) < 1e-6f);
            saw_max_clamp = true;
        } else {
            CHECK(std::fabs((ground_y - depth) - grade_y) < 1e-5f);
            saw_sloped_match = true;
        }
    }
    CHECK(saw_min_clamp && saw_max_clamp && saw_sloped_match);

    // 3. Invalid grade or non-finite ground falls back to clamped fallback_depth_m.
    GradeSampleResult inv{};
    inv.valid = false;
    CHECK(std::fabs(compute_tx240_grade_follow_target_depth(inv, 12.0f) - 0.85f) < 1e-6f);
    GradeSampleResult valid{};
    valid.valid = true;
    valid.effective_target_y_m = 10.0f;
    CHECK(std::fabs(compute_tx240_grade_follow_target_depth(
              valid, std::numeric_limits<float>::quiet_NaN(), 0.25f, 2.05f, 1.10f) - 1.10f) < 1e-6f);
}

void test_hud_formatting() {
    char buf[32]{};

    GradeSampleResult g{};
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "NO GRADE") == 0);

    g.valid = true;
    g.status = 0;
    g.cut_fill_m = 0.01f;
    g.offset_m = 0.0f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "ON GRADE") == 0);

    g.offset_m = 0.10f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "ON GRADE +0.10") == 0);

    g.status = 1;
    g.cut_fill_m = 0.24f;
    g.offset_m = 0.0f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "CUT 0.24m") == 0);

    g.offset_m = 0.10f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "CUT 0.24m +0.10") == 0);

    g.status = -1;
    g.cut_fill_m = -0.15f;
    g.offset_m = 0.0f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "FILL 0.15m") == 0);

    g.offset_m = -0.05f;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "FILL 0.15m -0.05") == 0);

    // Boundary safety: zero cap, 1-byte cap, short truncation, and extreme non-finite inputs.
    format_grade_cut_fill_text(g, nullptr, 16u);
    format_grade_cut_fill_text(g, buf, 0u);

    char one[1] = {'X'};
    format_grade_cut_fill_text(g, one, sizeof(one));
    CHECK(one[0] == '\0');

    char tiny[6]{};
    format_grade_cut_fill_text(g, tiny, sizeof(tiny));
    CHECK(std::strcmp(tiny, "FILL ") == 0);

    g.cut_fill_m = 1e25f;
    g.offset_m = -1e25f;
    g.status = 1;
    format_grade_cut_fill_text(g, buf, sizeof(buf));
    CHECK(std::strcmp(buf, "CUT 999.99m -99.99") == 0);
}

} // namespace

int main() {
    test_corrupt_and_invalid_pointers();
    test_empty_fast_reject();
    test_multi_area_selection_revision_and_fallback();
    test_tolerance_clamping_and_cut_fill_signs();
    test_nudge_offset_clamping();
    test_s70_grade_follow_convergence_and_override();
    test_tx240_grade_follow_trench_depth();
    test_hud_formatting();

    std::printf("ALL %d vf_grade_grid checks PASSED.\n", g_checks);
    return 0;
}
