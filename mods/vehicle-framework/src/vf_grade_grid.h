#pragma once
/* Dirt Town Vehicle Framework — Blueprint / Laser Grade-Grid Query & Auto-Grade (vf_grade_grid.h)
 *
 * Pure freestanding C++20 header (zero CRT/STL/heap, small stack frames) shared 1:1 between
 * vehicle_framework.dll and host ASan+UBSan tests.
 *
 * Responsibilities:
 *   1. Hardened pure-data inspection of Dirt Town's 8-slot World grade-stick areas
 *      (validating canonical user pointers, alignment, vector span, and stick-count bounds
 *      before every dereference so uninitialized or corrupt World memory never faults).
 *   2. Fast-rejecting world grade surface evaluation with distance-ordered multi-area fallback,
 *      grade revision tracking, clamped on-grade tolerance, and vanilla-matched cut/fill sign.
 *   3. Pure-math auto-grade controllers:
 *        - Operator grade nudge (, / .) clamped to [-1.50, +1.50] m
 *        - S70 skid-steer boom grade-follow solver (smooth deadband, travel limits, manual yield)
 *        - TX240 tracked trencher depth-hold target solver across undulating terrain
 *        - Freestanding compact HUD/status formatter ("ON GRADE", "CUT 0.24m", "FILL 0.15m")
 */

#include "vf_avatar_safety.h"
#include "vf_math.h"
#include <stddef.h>
#include <stdint.h>

#ifndef VF_GRADE_ABI
#if defined(_WIN32)
#define VF_GRADE_ABI
#elif defined(__x86_64__)
#define VF_GRADE_ABI __attribute__((ms_abi))
#else
#define VF_GRADE_ABI
#endif
#endif

namespace dt_vf {

inline constexpr uint32_t kGradeAreaCount        = 8u;
inline constexpr uint32_t kMaxGradeSticksPerArea = 4096u;
inline constexpr uint32_t kGradeSurfaceStride    = 0x48u;
inline constexpr float    kDefaultOnGradeTolM    = 0.05f;
inline constexpr float    kMinOnGradeTolM        = 0.01f;
inline constexpr float    kMaxOnGradeTolM        = 0.50f;
inline constexpr float    kDefaultGradeStepM     = 0.05f;
inline constexpr float    kMinGradeOffsetM       = -1.50f;
inline constexpr float    kMaxGradeOffsetM       =  1.50f;
inline constexpr float    kDefaultGradeSearchM   = 250.0f;

struct DtGradeStick {      // sizeof == 0x18 (24 bytes)
    float    x;            // +0x00
    float    z;            // +0x04
    float    mark_y;       // +0x08 (target grade elevation)
    float    foot_y;       // +0x0C
    int32_t  steps;        // +0x10
    uint32_t id;           // +0x14
};
static_assert(sizeof(DtGradeStick) == 0x18u);
static_assert(offsetof(DtGradeStick, x) == 0x00u);
static_assert(offsetof(DtGradeStick, z) == 0x04u);
static_assert(offsetof(DtGradeStick, mark_y) == 0x08u);
static_assert(offsetof(DtGradeStick, foot_y) == 0x0Cu);
static_assert(offsetof(DtGradeStick, steps) == 0x10u);
static_assert(offsetof(DtGradeStick, id) == 0x14u);

struct DtGradeArea {       // sizeof == 0x20 (32 bytes), 8 slots
    uint8_t       is_road_mode;  // +0x00 (0 = pad TIN, 1 = road polyline)
    uint8_t       pad[3];
    uint32_t      next_stick_id; // +0x04
    DtGradeStick* sticks_begin;  // +0x08
    DtGradeStick* sticks_end;    // +0x10
    DtGradeStick* sticks_cap;    // +0x18
};
static_assert(sizeof(DtGradeArea) == 0x20u);
static_assert(offsetof(DtGradeArea, is_road_mode) == 0x00u);
static_assert(offsetof(DtGradeArea, next_stick_id) == 0x04u);
static_assert(offsetof(DtGradeArea, sticks_begin) == 0x08u);
static_assert(offsetof(DtGradeArea, sticks_end) == 0x10u);
static_assert(offsetof(DtGradeArea, sticks_cap) == 0x18u);

/* Build-supplied World byte offsets (no hardcoded build RVAs in this header). */
struct GradeLookupOffsets {
    uint32_t off_world_grade_areas    = 0u;
    uint32_t off_world_grade_surfaces = 0u;
    uint32_t off_world_grade_revision = 0u;
    uint32_t off_world_grade_cfg      = 0u;
    uint32_t off_world_on_grade_tol   = 0u;
    bool     vec_size_abi             = false;
    uint32_t off_world_grade_ptr      = 0u; // Non-zero when grade block lives behind a World heap pointer (27634278+)
};

/* Win64 game evaluator callback signature supplied by plugin_main.cpp. */
using GradeSampleAreaFn = uint8_t (VF_GRADE_ABI *)(
    const void* world, uint32_t area, float x, float z,
    float* out_y, float* out_gx, float* out_gz);

/* Evaluated grade surface readout matching Dirt Town's blade cut/fill sign convention:
 *   cut_fill_m > 0 -> tool above grade (CUT / HIGH, status = +1)
 *   cut_fill_m < 0 -> tool below grade (FILL / LOW, status = -1)
 *   |cut_fill_m| <= on_grade_tol_m -> ON GRADE (status = 0) */
struct GradeSampleResult {
    bool     valid                = false;
    int32_t  area_idx             = -1;
    uint8_t  is_road_mode         = 0u;
    uint32_t revision             = 0u;
    float    target_y_m           = 0.0f;
    float    grad_x               = 0.0f;
    float    grad_z               = 0.0f;
    float    on_grade_tol_m       = kDefaultOnGradeTolM;
    float    offset_m             = 0.0f; // Operator nudge via ,/.
    float    effective_target_y_m = 0.0f; // target_y_m + offset_m
    float    tool_y_m             = 0.0f;
    float    cut_fill_m           = 0.0f; // tool_y_m - effective_target_y_m
    int8_t   status               = 0;    // -1 = FILL/LOW, 0 = ON GRADE, +1 = CUT/HIGH
};

namespace detail_grade {

struct AreaStickSlice {
    const DtGradeStick* sticks       = nullptr;
    size_t              count        = 0u;
    uint8_t             is_road_mode = 0u;
};

inline bool safe_field_addr(const void* base, uint32_t offset, size_t size, uintptr_t& out_addr) {
    if (!is_aligned_user_ptr(base) || offset == 0u || size == 0u) {
        return false;
    }
    const uintptr_t b = reinterpret_cast<uintptr_t>(base);
    const uintptr_t a = b + static_cast<uintptr_t>(offset);
    if (a < b) return false;
    const uintptr_t last = a + (size - 1u);
    if (last < a || !is_canonical_user_ptr(a) || !is_canonical_user_ptr(last)) {
        return false;
    }
    out_addr = a;
    return true;
}

inline const void* grade_block_ptr(const void* world, const GradeLookupOffsets& off) {
    if (!is_aligned_user_ptr(world)) return nullptr;
    if (off.off_world_grade_ptr == 0u) return world;
    uintptr_t slot_addr = 0u;
    if (!safe_field_addr(world, off.off_world_grade_ptr, sizeof(uintptr_t), slot_addr)) {
        return nullptr;
    }
    uintptr_t blk = 0u;
    __builtin_memcpy(&blk, reinterpret_cast<const void*>(slot_addr), sizeof(blk));
    if (!is_aligned_user_ptr(blk)) return nullptr;
    return reinterpret_cast<const void*>(blk);
}

inline bool safe_read_area_sticks(
    const void* world,
    const GradeLookupOffsets& off,
    uint32_t area_idx,
    AreaStickSlice& out) {
    out = {};
    if (area_idx >= kGradeAreaCount) return false;
    const void* grade_base = grade_block_ptr(world, off);
    if (!grade_base) return false;

    uintptr_t areas_addr = 0u;
    if (!safe_field_addr(grade_base, off.off_world_grade_areas,
                         static_cast<size_t>(kGradeAreaCount) * sizeof(DtGradeArea), areas_addr)) {
        return false;
    }

    const auto* slot = reinterpret_cast<const uint8_t*>(
        areas_addr + static_cast<uintptr_t>(area_idx) * sizeof(DtGradeArea));

    uint8_t road_mode = 0u;
    uintptr_t beg_addr = 0u;
    uintptr_t second_word = 0u;
    uintptr_t third_word = 0u;
    __builtin_memcpy(&road_mode,   slot + offsetof(DtGradeArea, is_road_mode), sizeof(road_mode));
    __builtin_memcpy(&beg_addr,    slot + offsetof(DtGradeArea, sticks_begin), sizeof(beg_addr));
    __builtin_memcpy(&second_word, slot + offsetof(DtGradeArea, sticks_end),   sizeof(second_word));
    __builtin_memcpy(&third_word,  slot + offsetof(DtGradeArea, sticks_cap),   sizeof(third_word));

    if (!is_aligned_user_ptr(beg_addr, 4u)) {
        return false;
    }
    size_t count = 0u;
    if (off.vec_size_abi) {
        if (second_word == 0u || second_word > kMaxGradeSticksPerArea) {
            return false;
        }
        // Accept zero cap for minimal mock fixtures; otherwise require valid capacity >= size.
        if (third_word != 0u && (third_word < second_word || third_word > (1u << 24u))) {
            return false;
        }
        count = static_cast<size_t>(second_word);
    } else {
        if (!is_aligned_user_ptr(second_word, 4u) || second_word <= beg_addr) {
            return false;
        }
        const uintptr_t span_bytes = second_word - beg_addr;
        if ((span_bytes % sizeof(DtGradeStick)) != 0u) {
            return false;
        }
        count = static_cast<size_t>(span_bytes / sizeof(DtGradeStick));
        if (count == 0u || count > kMaxGradeSticksPerArea) {
            return false;
        }
        // Accept null cap_addr for minimal mock fixtures; otherwise require valid aligned vector capacity >= end.
        if (third_word != 0u) {
            if (!is_aligned_user_ptr(third_word, 4u) || third_word < second_word
                || ((third_word - beg_addr) % sizeof(DtGradeStick)) != 0u) {
                return false;
            }
        }
    }

    out.sticks = reinterpret_cast<const DtGradeStick*>(beg_addr);
    out.count = count;
    out.is_road_mode = (road_mode != 0u) ? 1u : 0u;
    return true;
}

inline void accepts_grade_fn_ptr(GradeSampleAreaFn) {}

inline void append_cstr(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u) return;
    size_t n = 0u;
    while (n < cap && dst[n] != '\0') ++n;
    if (n >= cap) return;
    size_t i = 0u;
    while (src[i] != '\0' && n + 1u < cap) {
        dst[n++] = src[i++];
    }
    dst[n] = '\0';
}

inline void append_u32(char* dst, size_t cap, uint32_t v) {
    char rev[16]{};
    uint32_t n = 0u;
    if (v == 0u) {
        rev[n++] = '0';
    } else {
        while (v > 0u && n < 15u) {
            rev[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char out[16]{};
    for (uint32_t i = 0u; i < n; ++i) {
        out[i] = rev[n - 1u - i];
    }
    out[n] = '\0';
    append_cstr(dst, cap, out);
}

inline void append_f2(char* dst, size_t cap, float v, float max_display = 999.99f) {
    const float clamped = isfinite_f(v) ? clampf(v, 0.0f, max_display) : 0.0f;
    const uint32_t hundredths = static_cast<uint32_t>(clamped * 100.0f + 0.5f);
    append_u32(dst, cap, hundredths / 100u);
    append_cstr(dst, cap, ".");
    const uint32_t frac = hundredths % 100u;
    if (frac < 10u) append_cstr(dst, cap, "0");
    append_u32(dst, cap, frac);
}

inline void finalize_grade_result(
    GradeSampleResult& out,
    int32_t area_idx,
    uint8_t is_road_mode,
    float target_y_m,
    float grad_x,
    float grad_z) {
    out.valid                = true;
    out.area_idx             = area_idx;
    out.is_road_mode         = is_road_mode;
    out.target_y_m           = target_y_m;
    out.grad_x               = grad_x;
    out.grad_z               = grad_z;
    out.effective_target_y_m = target_y_m + out.offset_m;
    out.cut_fill_m           = out.tool_y_m - out.effective_target_y_m;
    if (out.cut_fill_m > out.on_grade_tol_m) {
        out.status = 1;
    } else if (out.cut_fill_m < -out.on_grade_tol_m) {
        out.status = -1;
    } else {
        out.status = 0;
    }
}

} // namespace detail_grade

/* Read World's monotonic grade-surface rebuild counter (0 if unavailable). */
inline uint32_t safe_read_grade_revision(const void* world, const GradeLookupOffsets& off) {
    const void* grade_base = detail_grade::grade_block_ptr(world, off);
    uintptr_t rev_addr = 0u;
    if (!grade_base || !detail_grade::safe_field_addr(grade_base, off.off_world_grade_revision, sizeof(uint32_t), rev_addr)) {
        return 0u;
    }
    uint32_t rev = 0u;
    __builtin_memcpy(&rev, reinterpret_cast<const void*>(rev_addr), sizeof(rev));
    return rev;
}

/* Read World's on-grade tolerance in meters, clamped to [0.01, 0.50] m (default 0.05 m if invalid/0). */
inline float safe_read_on_grade_tol(const void* world, const GradeLookupOffsets& off) {
    uintptr_t tol_addr = 0u;
    if (!detail_grade::safe_field_addr(world, off.off_world_on_grade_tol, sizeof(float), tol_addr)) {
        return kDefaultOnGradeTolM;
    }
    float raw = 0.0f;
    __builtin_memcpy(&raw, reinterpret_cast<const void*>(tol_addr), sizeof(raw));
    // Reject zero, negative, non-finite, subnormal/integer-bit-pattern (< 1 mm), or corrupt (> 5 m) values.
    if (!isfinite_f(raw) || raw < 0.001f || raw > 5.0f) {
        return kDefaultOnGradeTolM;
    }
    return clampf(raw, kMinOnGradeTolM, kMaxOnGradeTolM);
}

/* Read World's configured grade step size in meters from grade_cfg +0x00 (default 0.05 m if invalid/0). */
inline float safe_read_grade_step_m(const void* world, const GradeLookupOffsets& off) {
    const void* grade_base = detail_grade::grade_block_ptr(world, off);
    uintptr_t cfg_addr = 0u;
    if (!grade_base || !detail_grade::safe_field_addr(grade_base, off.off_world_grade_cfg, sizeof(float), cfg_addr)) {
        return kDefaultGradeStepM;
    }
    float raw = 0.0f;
    __builtin_memcpy(&raw, reinterpret_cast<const void*>(cfg_addr), sizeof(raw));
    if (!isfinite_f(raw) || raw < 0.005f || raw > 1.0f) {
        return kDefaultGradeStepM;
    }
    return clampf(raw, 0.01f, 0.50f);
}

/* O(8)-slot fast check: returns true iff at least one grade area holds a valid, bounded stick vector. */
inline bool safe_world_has_any_grade_sticks(
    const void* world,
    const GradeLookupOffsets& off,
    uint32_t* out_revision = nullptr) {
    if (out_revision) *out_revision = 0u;
    if (!is_aligned_user_ptr(world) || off.off_world_grade_areas == 0u) {
        return false;
    }
    if (out_revision) {
        *out_revision = safe_read_grade_revision(world, off);
    }
    for (uint32_t a = 0u; a < kGradeAreaCount; ++a) {
        detail_grade::AreaStickSlice slice{};
        if (detail_grade::safe_read_area_sticks(world, off, a, slice)) {
            return true;
        }
    }
    return false;
}

/* Scan valid sticks across all 8 grade areas and return nearest area index 0..7 within max_search_dist_m,
 * or -1 if no finite stick lies within range. */
inline int32_t safe_find_nearest_grade_area(
    const void* world,
    const GradeLookupOffsets& off,
    float x,
    float z,
    float max_search_dist_m = kDefaultGradeSearchM,
    uint32_t* out_stick_id = nullptr,
    float* out_dist_sq = nullptr,
    uint8_t* out_is_road = nullptr) {
    if (out_stick_id) *out_stick_id = 0u;
    if (out_dist_sq)  *out_dist_sq  = 0.0f;
    if (out_is_road)  *out_is_road  = 0u;

    if (!is_aligned_user_ptr(world) || off.off_world_grade_areas == 0u) {
        return -1;
    }
    if (!isfinite_f(x) || !isfinite_f(z) || !isfinite_f(max_search_dist_m) || max_search_dist_m < 0.0f) {
        return -1;
    }

    const double qx = static_cast<double>(x);
    const double qz = static_cast<double>(z);
    const double max_d2 = static_cast<double>(max_search_dist_m) * static_cast<double>(max_search_dist_m);

    int32_t  best_area     = -1;
    double   best_d2       = max_d2;
    uint32_t best_stick_id = 0u;
    uint8_t  best_is_road  = 0u;

    for (uint32_t a = 0u; a < kGradeAreaCount; ++a) {
        detail_grade::AreaStickSlice slice{};
        if (!detail_grade::safe_read_area_sticks(world, off, a, slice)) {
            continue;
        }
        for (size_t i = 0u; i < slice.count; ++i) {
            const DtGradeStick& s = slice.sticks[i];
            if (!isfinite_f(s.x) || !isfinite_f(s.z) || !isfinite_f(s.mark_y)) {
                continue;
            }
            const double dx = static_cast<double>(s.x) - qx;
            const double dz = static_cast<double>(s.z) - qz;
            const double d2 = dx * dx + dz * dz;
            if (!isfinite_d(d2) || d2 > max_d2) {
                continue;
            }
            if (best_area < 0 || d2 < best_d2) {
                best_d2       = d2;
                best_area     = static_cast<int32_t>(a);
                best_stick_id = s.id;
                best_is_road  = slice.is_road_mode;
            }
        }
    }

    if (best_area >= 0) {
        if (out_stick_id) *out_stick_id = best_stick_id;
        if (out_dist_sq)  *out_dist_sq  = static_cast<float>(best_d2);
        if (out_is_road)  *out_is_road  = best_is_road;
    }
    return best_area;
}

namespace detail_grade {

template <typename SampleFn>
inline GradeSampleResult query_world_grade_surface_impl(
    const void* world,
    const GradeLookupOffsets& off,
    SampleFn& sample_area_fn,
    float x,
    float z,
    float tool_y_m,
    float offset_m,
    float max_search_dist_m) {
    GradeSampleResult out{};
    out.on_grade_tol_m = safe_read_on_grade_tol(world, off);
    out.revision       = safe_read_grade_revision(world, off);
    out.offset_m       = isfinite_f(offset_m) ? clampf(offset_m, kMinGradeOffsetM, kMaxGradeOffsetM) : 0.0f;
    out.tool_y_m       = isfinite_f(tool_y_m) ? tool_y_m : 0.0f;

    if (!is_aligned_user_ptr(world) || off.off_world_grade_areas == 0u) {
        return out;
    }
    if (!isfinite_f(x) || !isfinite_f(z) || !isfinite_f(tool_y_m)
        || !isfinite_f(max_search_dist_m) || max_search_dist_m < 0.0f) {
        return out;
    }

    // Fast-reject via nearest-area search before calling into the game evaluator.
    uint8_t nearest_is_road = 0u;
    const int32_t nearest_area = safe_find_nearest_grade_area(
        world, off, x, z, max_search_dist_m, nullptr, nullptr, &nearest_is_road);
    if (nearest_area < 0) {
        return out;
    }

    // Common fast path: evaluate the closest area directly.
    float y = 0.0f, gx = 0.0f, gz = 0.0f;
    if (static_cast<uint8_t>(sample_area_fn(
            world, static_cast<uint32_t>(nearest_area), x, z, &y, &gx, &gz)) != 0u
        && isfinite_f(y) && isfinite_f(gx) && isfinite_f(gz)
        && isfinite_f(y + out.offset_m) && isfinite_f(out.tool_y_m - (y + out.offset_m))) {
        finalize_grade_result(out, nearest_area, nearest_is_road, y, gx, gz);
        return out;
    }

    // Fallback: closer area did not cover (x, z); collect remaining non-empty areas within
    // max_search_dist_m and try them in ascending order of nearest-stick distance.
    struct Candidate {
        double   min_d2;
        uint32_t area_idx;
        uint8_t  is_road;
    };
    Candidate cands[kGradeAreaCount]{};
    uint32_t cand_count = 0u;

    const double qx = static_cast<double>(x);
    const double qz = static_cast<double>(z);
    const double max_d2 = static_cast<double>(max_search_dist_m) * static_cast<double>(max_search_dist_m);

    for (uint32_t a = 0u; a < kGradeAreaCount; ++a) {
        if (static_cast<int32_t>(a) == nearest_area) continue;
        AreaStickSlice slice{};
        if (!safe_read_area_sticks(world, off, a, slice)) continue;

        bool found_stick = false;
        double area_best_d2 = max_d2;
        for (size_t i = 0u; i < slice.count; ++i) {
            const DtGradeStick& s = slice.sticks[i];
            if (!isfinite_f(s.x) || !isfinite_f(s.z) || !isfinite_f(s.mark_y)) continue;
            const double dx = static_cast<double>(s.x) - qx;
            const double dz = static_cast<double>(s.z) - qz;
            const double d2 = dx * dx + dz * dz;
            if (!isfinite_d(d2) || d2 > max_d2) continue;
            if (!found_stick || d2 < area_best_d2) {
                found_stick = true;
                area_best_d2 = d2;
            }
        }
        if (found_stick) {
            // Insertion sort into ascending min_d2 order (at most 7 entries).
            uint32_t pos = cand_count;
            while (pos > 0u && area_best_d2 < cands[pos - 1u].min_d2) {
                cands[pos] = cands[pos - 1u];
                --pos;
            }
            cands[pos] = {area_best_d2, a, slice.is_road_mode};
            ++cand_count;
        }
    }

    for (uint32_t i = 0u; i < cand_count; ++i) {
        y = 0.0f;
        gx = 0.0f;
        gz = 0.0f;
        if (static_cast<uint8_t>(sample_area_fn(
                world, cands[i].area_idx, x, z, &y, &gx, &gz)) != 0u
            && isfinite_f(y) && isfinite_f(gx) && isfinite_f(gz)
            && isfinite_f(y + out.offset_m) && isfinite_f(out.tool_y_m - (y + out.offset_m))) {
            finalize_grade_result(out, static_cast<int32_t>(cands[i].area_idx), cands[i].is_road, y, gx, gz);
            return out;
        }
    }

    return out;
}

} // namespace detail_grade

/* Query Dirt Town's grade surface at (x, z) using the game's Win64 evaluator function pointer. */
inline GradeSampleResult query_world_grade_surface(
    const void* world,
    const GradeLookupOffsets& off,
    GradeSampleAreaFn sample_area_fn,
    float x,
    float z,
    float tool_y_m,
    float offset_m = 0.0f,
    float max_search_dist_m = kDefaultGradeSearchM) {
    if (!sample_area_fn) {
        GradeSampleResult out{};
        out.on_grade_tol_m = safe_read_on_grade_tol(world, off);
        out.revision       = safe_read_grade_revision(world, off);
        out.offset_m       = isfinite_f(offset_m) ? clampf(offset_m, kMinGradeOffsetM, kMaxGradeOffsetM) : 0.0f;
        out.tool_y_m       = isfinite_f(tool_y_m) ? tool_y_m : 0.0f;
        return out;
    }
    return detail_grade::query_world_grade_surface_impl(
        world, off, sample_area_fn, x, z, tool_y_m, offset_m, max_search_dist_m);
}

/* Host-testable overload accepting arbitrary C++ callables/lambdas with matching signature. */
template <typename SampleFn>
requires (!requires(SampleFn&& fn) { detail_grade::accepts_grade_fn_ptr(static_cast<SampleFn&&>(fn)); }
          && requires(SampleFn& fn, const void* w, uint32_t area, float x, float z,
                      float* oy, float* ogx, float* ogz) {
                 static_cast<uint8_t>(fn(w, area, x, z, oy, ogx, ogz));
             })
inline GradeSampleResult query_world_grade_surface(
    const void* world,
    const GradeLookupOffsets& off,
    SampleFn&& sample_area_fn,
    float x,
    float z,
    float tool_y_m,
    float offset_m = 0.0f,
    float max_search_dist_m = kDefaultGradeSearchM) {
    return detail_grade::query_world_grade_surface_impl(
        world, off, sample_area_fn, x, z, tool_y_m, offset_m, max_search_dist_m);
}

/* Nudge operator grade elevation offset by +/-step_m (default 0.05 m), clamped to [-1.50, +1.50] m. */
inline float nudge_grade_offset_m(float cur_offset_m, int dir, float step_m = kDefaultGradeStepM) {
    const float base = isfinite_f(cur_offset_m) ? cur_offset_m : 0.0f;
    const float step = (isfinite_f(step_m) && step_m > 0.0f) ? step_m : kDefaultGradeStepM;
    const float sign = (dir > 0) ? 1.0f : ((dir < 0) ? -1.0f : 0.0f);
    float next = clampf(base + sign * step, kMinGradeOffsetM, kMaxGradeOffsetM);
    // Eliminate binary float residue when nudging back across zero (e.g. 20x +0.05 then 20x -0.05).
    if (absf(next) < 1e-4f) next = 0.0f;
    return next;
}

inline bool s70_manual_boom_override(float input) {
    return input > 0.01f || input <= -0.05f;
}

/* S70 skid-steer boom auto-grade controller:
 *   - Returns boom-rate command in [-0.85, +0.85] driving cut_fill_m -> 0
 *     (cut_fill_m > 0 => edge too high => lower boom < 0; cut_fill_m < 0 => edge too low => raise > 0).
 *   - Immediately yields (returns 0.0f) on any deliberate Raise (> +0.01) or Lower (<= -0.05),
 *     matching official Dirt Town crawler_dozer.luau Raise priority.
 *   - Smooth continuous deadband prevents on-grade chatter; tapers cleanly into boom travel stops. */
inline float compute_s70_grade_follow_boom_cmd(
    const GradeSampleResult& grade,
    float cur_boom_rad,
    float min_boom_rad,
    float max_boom_rad,
    float manual_boom_input,
    float kp = 2.6f,
    float deadband_m = 0.012f) {
    if (!grade.valid || !isfinite_f(grade.cut_fill_m)) return 0.0f;
    if (!isfinite_f(cur_boom_rad) || !isfinite_f(min_boom_rad) || !isfinite_f(max_boom_rad)) return 0.0f;
    if (max_boom_rad <= min_boom_rad) return 0.0f;
    if (!isfinite_f(manual_boom_input) || s70_manual_boom_override(manual_boom_input)) return 0.0f;

    const float gain = (isfinite_f(kp) && kp > 0.0f) ? kp : 2.6f;
    const float db   = (isfinite_f(deadband_m) && deadband_m >= 0.0f) ? deadband_m : 0.012f;

    const float abs_err = absf(grade.cut_fill_m);
    if (abs_err <= db) return 0.0f;

    const float mag = clampf((abs_err - db) * gain, 0.0f, 0.85f);
    float cmd = (grade.cut_fill_m > 0.0f) ? -mag : mag;

    // Respect boom mechanical stops with a soft 0.03 rad approach cushion so the arm never slams.
    constexpr float kStopEpsRad     = 1e-4f;
    constexpr float kStopCushionRad = 0.03f;
    if (cmd < 0.0f) {
        const float avail = cur_boom_rad - min_boom_rad;
        if (avail <= kStopEpsRad) return 0.0f;
        if (avail < kStopCushionRad) {
            cmd *= clampf(avail / kStopCushionRad, 0.0f, 1.0f);
        }
    } else if (cmd > 0.0f) {
        const float avail = max_boom_rad - cur_boom_rad;
        if (avail <= kStopEpsRad) return 0.0f;
        if (avail < kStopCushionRad) {
            cmd *= clampf(avail / kStopCushionRad, 0.0f, 1.0f);
        }
    }
    return clampf(cmd, -0.85f, 0.85f);
}

/* TX240 tracked trencher grade-follow target depth solver:
 * Converts absolute grade elevation into trench cut depth below live terrain surface:
 *   desired_depth = clamp(ground_y_at_trench_m - grade.effective_target_y_m, min_depth_m, max_depth_m)
 * so TX240's Depth Hold cuts flat-bottomed or road-sloped trenches directly onto Dirt Town's blueprint grade. */
inline float compute_tx240_grade_follow_target_depth(
    const GradeSampleResult& grade,
    float ground_y_at_trench_m,
    float min_depth_m = 0.25f,
    float max_depth_m = 2.05f,
    float fallback_depth_m = 0.85f) {
    const float lo = (isfinite_f(min_depth_m) && min_depth_m >= 0.0f) ? min_depth_m : 0.25f;
    const float hi = (isfinite_f(max_depth_m) && max_depth_m >= lo) ? max_depth_m : maxf(lo, 2.05f);
    const float fb = isfinite_f(fallback_depth_m) ? clampf(fallback_depth_m, lo, hi) : clampf(0.85f, lo, hi);

    if (!grade.valid || !isfinite_f(grade.effective_target_y_m) || !isfinite_f(ground_y_at_trench_m)) {
        return fb;
    }
    const float raw_depth = ground_y_at_trench_m - grade.effective_target_y_m;
    if (!isfinite_f(raw_depth)) {
        return fb;
    }
    return clampf(raw_depth, lo, hi);
}

/* Freestanding compact HUD/status formatter:
 *   - Invalid:  "NO GRADE"
 *   - On grade: "ON GRADE"   (or "ON GRADE +0.10" when operator offset is non-zero)
 *   - Cut/high: "CUT 0.24m"  (or "CUT 0.24m +0.10")
 *   - Fill/low: "FILL 0.15m" (or "FILL 0.15m -0.05") */
inline void format_grade_cut_fill_text(const GradeSampleResult& grade, char* out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0u) return;
    out_buf[0] = '\0';
    if (out_cap == 1u) return;

    if (!grade.valid) {
        detail_grade::append_cstr(out_buf, out_cap, "NO GRADE");
        return;
    }

    if (grade.status > 0) {
        detail_grade::append_cstr(out_buf, out_cap, "CUT ");
        detail_grade::append_f2(out_buf, out_cap, absf(grade.cut_fill_m));
        detail_grade::append_cstr(out_buf, out_cap, "m");
    } else if (grade.status < 0) {
        detail_grade::append_cstr(out_buf, out_cap, "FILL ");
        detail_grade::append_f2(out_buf, out_cap, absf(grade.cut_fill_m));
        detail_grade::append_cstr(out_buf, out_cap, "m");
    } else {
        detail_grade::append_cstr(out_buf, out_cap, "ON GRADE");
    }

    if (isfinite_f(grade.offset_m) && absf(grade.offset_m) >= 0.005f) {
        detail_grade::append_cstr(out_buf, out_cap, (grade.offset_m > 0.0f) ? " +" : " -");
        detail_grade::append_f2(out_buf, out_cap, absf(grade.offset_m), 99.99f);
    }
}

} // namespace dt_vf
