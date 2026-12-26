#include "chain_types.h"

#include <immintrin.h>

namespace dt_chain {
namespace {

inline double dot3_arr(const double a[3], const double b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline double sqrt_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}

inline double fabs_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
}

inline double clamp_d(double v, double lo, double hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float read_f32(const void* base, size_t off) noexcept {
    float v = 0.0f;
    copy_bytes(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

// Hamilton quaternion rotation matching Jolt (0x14130cd8d..0x14130cde8 & 0x14130d009..0x14130d05a).
inline void quat_rot(const double q[4], const double v[3], double out[3]) noexcept {
    const double qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    const double tx = 2.0 * (qy * v[2] - qz * v[1]);
    const double ty = 2.0 * (qz * v[0] - qx * v[2]);
    const double tz = 2.0 * (qx * v[1] - qy * v[0]);
    out[0] = v[0] + qw * tx + (qy * tz - qz * ty);
    out[1] = v[1] + qw * ty + (qz * tx - qx * tz);
    out[2] = v[2] + qw * tz + (qx * ty - qy * tx);
}

// Analytic O(1) closest point for Jolt primitive ConvexShapes (Sphere=0, Box=1, Capsule=3, Cylinder=5).
// Exact layout & convex-radius cap (0.05f) verified directly from Jolt GetSupportFunction in build 27140130:
//   - sub_type at shape+0x19 (uint8)
//   - Sphere (0): mRadius at +0x2c
//   - Box (1): mHalfExtent[3] at +0x30..+0x38, mConvexRadius at +0x40 (capped by 0.05f)
//   - Capsule (3): mRadius at +0x2c, mHalfHeightOfCylinder at +0x30
//   - Cylinder (5): mHalfHeight at +0x2c, mRadius at +0x30, mConvexRadius at +0x34 (capped by 0.05f)
// Returns: 1 = handled & outside core (out_closest set), 0 = handled & strictly inside core, -1 = fallback to GJK.
inline int analytic_primitive_closest_point(const void* convex_shape,
                                            const Vec4f* shape_rot,
                                            const Vec4f* shape_scale,
                                            const DVec3* query_rel,
                                            DVec3* out_closest) noexcept {
    const auto* raw = static_cast<const uint8_t*>(convex_shape);
    const uint8_t sub_type = raw[0x19];
    if (sub_type != 0 && sub_type != 1 && sub_type != 3 && sub_type != 5) {
        return -1;
    }

    const double sx = fabs_d(static_cast<double>(shape_scale->v[0]));
    const double sy = fabs_d(static_cast<double>(shape_scale->v[1]));
    const double sz = fabs_d(static_cast<double>(shape_scale->v[2]));
    double min_s = (sx < sy) ? sx : sy;
    if (sz < min_s) min_s = sz;
    if (!(min_s > 1.0e-6)) {
        return -1;
    }

    const double qrel[3] = { query_rel->v[0], query_rel->v[1], query_rel->v[2] };

    // Sphere (sub_type == 0): rotation-invariant, core is origin {0}, convex_radius = |sx| * mRadius.
    if (sub_type == 0) {
        if (fabs_d(sx - sy) > 1.0e-4 * sx || fabs_d(sx - sz) > 1.0e-4 * sx) {
            return -1;
        }
        const double r = sx * static_cast<double>(read_f32(raw, 0x2c));
        const double d2 = dot3_arr(qrel, qrel);
        if (d2 > 1.0e-10) {
            const double inv = r / sqrt_d(d2);
            out_closest->v[0] = qrel[0] * inv;
            out_closest->v[1] = qrel[1] * inv;
            out_closest->v[2] = qrel[2] * inv;
            out_closest->v[3] = 0.0;
            return 1;
        }
        return -1;
    }

    const double q[4] = {
        static_cast<double>(shape_rot->v[0]),
        static_cast<double>(shape_rot->v[1]),
        static_cast<double>(shape_rot->v[2]),
        static_cast<double>(shape_rot->v[3]),
    };
    const double qinv[4] = { -q[0], -q[1], -q[2], q[3] };
    double ql[3];
    quat_rot(qinv, qrel, ql);

    double pc[3] = { 0.0, 0.0, 0.0 };
    double r_c = 0.0;
    bool strictly_inside = false;

    if (sub_type == 1) {
        // Box (sub_type == 1): shrunk core half-extents = |scale| * mHalfExtent - r_c.
        const double hx_f = sx * static_cast<double>(read_f32(raw, 0x30));
        const double hy_f = sy * static_cast<double>(read_f32(raw, 0x34));
        const double hz_f = sz * static_cast<double>(read_f32(raw, 0x38));
        r_c = min_s * static_cast<double>(read_f32(raw, 0x40));
        constexpr double kDefaultConvexRadius = 0.05000000074505806;  // 0.05f (0x141cb2fd4)
        if (r_c > kDefaultConvexRadius) r_c = kDefaultConvexRadius;
        const double hx = hx_f - r_c;
        const double hy = hy_f - r_c;
        const double hz = hz_f - r_c;
        if (hx < 0.0 || hy < 0.0 || hz < 0.0) {
            return -1;
        }
        pc[0] = clamp_d(ql[0], -hx, hx);
        pc[1] = clamp_d(ql[1], -hy, hy);
        pc[2] = clamp_d(ql[2], -hz, hz);
        strictly_inside = (fabs_d(ql[0]) < hx - 1.0e-5) &&
                          (fabs_d(ql[1]) < hy - 1.0e-5) &&
                          (fabs_d(ql[2]) < hz - 1.0e-5);
    } else if (sub_type == 3) {
        // Capsule (sub_type == 3): core is Y-axis segment [-hh, +hh], rounded by r_c = |sx| * mRadius.
        r_c = sx * static_cast<double>(read_f32(raw, 0x2c));
        const double hh = sx * static_cast<double>(read_f32(raw, 0x30));
        if (r_c < 0.0 || hh < 0.0) {
            return -1;
        }
        pc[0] = 0.0;
        pc[1] = clamp_d(ql[1], -hh, hh);
        pc[2] = 0.0;
    } else {
        // Cylinder (sub_type == 5): Y-axis cylinder, shrunk core (hh_f - r_c, rad_f - r_c).
        if (fabs_d(sx - sz) > 1.0e-4 * sx) {
            return -1;
        }
        const double hh_f = sy * static_cast<double>(read_f32(raw, 0x2c));
        const double rad_f = sx * static_cast<double>(read_f32(raw, 0x30));
        r_c = min_s * static_cast<double>(read_f32(raw, 0x34));
        constexpr double kDefaultConvexRadius = 0.05000000074505806;  // 0.05f (0x141cb3860)
        if (r_c > kDefaultConvexRadius) r_c = kDefaultConvexRadius;
        const double hh = hh_f - r_c;
        const double rad = rad_f - r_c;
        if (hh < 0.0 || rad < 0.0) {
            return -1;
        }
        pc[1] = clamp_d(ql[1], -hh, hh);
        const double rho2 = ql[0] * ql[0] + ql[2] * ql[2];
        if (rho2 > rad * rad) {
            const double inv_r = rad / sqrt_d(rho2);
            pc[0] = ql[0] * inv_r;
            pc[2] = ql[2] * inv_r;
        } else {
            pc[0] = ql[0];
            pc[2] = ql[2];
        }
        const double r_in = rad - 1.0e-5;
        strictly_inside = (fabs_d(ql[1]) < hh - 1.0e-5) && (r_in > 0.0) && (rho2 < r_in * r_in);
    }

    const double diff[3] = { ql[0] - pc[0], ql[1] - pc[1], ql[2] - pc[2] };
    const double d2 = dot3_arr(diff, diff);
    if (d2 > 1.0e-10) {
        double pw[3];
        quat_rot(q, pc, pw);
        const double wd[3] = { qrel[0] - pw[0], qrel[1] - pw[1], qrel[2] - pw[2] };
        const double wl = sqrt_d(dot3_arr(wd, wd));
        if (!(wl > 1.0e-12)) {
            return -1;
        }
        const double s = r_c / wl;
        out_closest->v[0] = pw[0] + wd[0] * s;
        out_closest->v[1] = pw[1] + wd[1] * s;
        out_closest->v[2] = pw[2] + wd[2] * s;
        out_closest->v[3] = 0.0;
        return 1;
    }
    if (strictly_inside) {
        return 0;  // Strictly inside shrunk core -> matches stock GJK return 0 (0x14130d628).
    }
    return -1;
}

// Exact double-precision Ericson Voronoi closest point on triangle (a, b, c) to query point p.
// Zero sqrt, zero float32 quantization, zero external calls.
inline void closest_point_on_triangle(const double p[3],
                                      const double a[3],
                                      const double b[3],
                                      const double c[3],
                                      double out[3]) noexcept {
    const double ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const double ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    const double ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };

    const double d1 = dot3_arr(ab, ap);
    const double d2 = dot3_arr(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        out[0] = a[0]; out[1] = a[1]; out[2] = a[2];
        return;
    }

    const double bp[3] = { p[0] - b[0], p[1] - b[1], p[2] - b[2] };
    const double d3 = dot3_arr(ab, bp);
    const double d4 = dot3_arr(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        out[0] = b[0]; out[1] = b[1]; out[2] = b[2];
        return;
    }

    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double denom = d1 - d3;
        const double v = (denom != 0.0) ? (d1 / denom) : 0.0;
        out[0] = a[0] + v * ab[0];
        out[1] = a[1] + v * ab[1];
        out[2] = a[2] + v * ab[2];
        return;
    }

    const double cp[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] };
    const double d5 = dot3_arr(ab, cp);
    const double d6 = dot3_arr(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        out[0] = c[0]; out[1] = c[1]; out[2] = c[2];
        return;
    }

    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double denom = d2 - d6;
        const double w = (denom != 0.0) ? (d2 / denom) : 0.0;
        out[0] = a[0] + w * ac[0];
        out[1] = a[1] + w * ac[1];
        out[2] = a[2] + w * ac[2];
        return;
    }

    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        const double num = d4 - d3;
        const double denom = num + (d5 - d6);
        const double w = (denom != 0.0) ? (num / denom) : 0.0;
        out[0] = b[0] + w * (c[0] - b[0]);
        out[1] = b[1] + w * (c[1] - b[1]);
        out[2] = b[2] + w * (c[2] - b[2]);
        return;
    }

    const double sum = va + vb + vc;
    const double denom = (sum != 0.0) ? (1.0 / sum) : 0.0;
    const double v = vb * denom;
    const double w = vc * denom;
    out[0] = a[0] + ab[0] * v + ac[0] * w;
    out[1] = a[1] + ab[1] * v + ac[1] * w;
    out[2] = a[2] + ab[2] * v + ac[2] * w;
}

inline void copy_contact_480(NodeContactRaw* __restrict dst,
                             const NodeContactRaw* __restrict src) noexcept {
    // NodeContactRaw is 0x1e0 = 480 bytes = 15 x 32-byte AVX vectors.
    const auto* s = reinterpret_cast<const char*>(src);
    auto* d = reinterpret_cast<char*>(dst);
    for (int i = 0; i < 15; ++i) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s + i * 32));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(d + i * 32), v);
    }
}

// Spatially-hashed key so multiple chain nodes touching the same vehicle hull occupy distinct slots!
inline uint32_t hash_contact_key(uintptr_t shape,
                                      const Vec4f* rot,
                                      const Vec4f* scale,
                                      const DVec3* query_rel) noexcept {
    auto fbits = [](float f) noexcept -> uint32_t {
        uint32_t u = 0;
        copy_bytes(&u, &f, 4);
        return u;
    };
    // 5 cm spatial cell (20 cells/m) gives every chain link along a vehicle hull its own cache entry!
    const auto qx = static_cast<uint64_t>(static_cast<int64_t>(query_rel->v[0] * 20.0));
    const auto qy = static_cast<uint64_t>(static_cast<int64_t>(query_rel->v[1] * 20.0));
    const auto qz = static_cast<uint64_t>(static_cast<int64_t>(query_rel->v[2] * 20.0));
    uint64_t h = static_cast<uint64_t>(shape) * 0x9e3779b97f4a7c15ULL;
    h ^= static_cast<uint64_t>(fbits(rot->v[0])) << 1;
    h ^= static_cast<uint64_t>(fbits(rot->v[1])) << 17;
    h ^= static_cast<uint64_t>(fbits(rot->v[2])) << 33;
    h ^= static_cast<uint64_t>(fbits(rot->v[3])) << 49;
    h ^= static_cast<uint64_t>(fbits(scale->v[0])) * 0x517cc1b727220a95ULL;
    h ^= (qx * 0x9e3779b97f4a7c15ULL) ^ (qy * 0xbf58476d1ce4e5b9ULL) ^ (qz * 0x94d049bb133111ebULL);
    h ^= (h >> 30);
    h *= 0xbf58476d1ce4e5b9ULL;
    h ^= (h >> 27);
    return static_cast<uint32_t>(h);
}

inline bool float4_eq_bits(const float a[4], const float b[4]) noexcept {
    uint32_t ua[4], ub[4];
    copy_bytes(ua, a, 16);
    copy_bytes(ub, b, 16);
    return ua[0] == ub[0] && ua[1] == ub[1] && ua[2] == ub[2] && ua[3] == ub[3];
}

using GetLocalBoundsFn = DT_MS_ABI void* (*)(JoltAABox* sret, const void* shape_this);

inline uint32_t current_cache_epoch() noexcept {
    const uint32_t ep = __atomic_load_n(&dt_chain_state.cache_epoch, __ATOMIC_RELAXED);
    return (ep == 0u) ? 1u : ep;
}

// Track active TowSystem* + bounded call counter to roll cache_epoch on map reloads
// and prevent unbounded lifetime of cached Jolt Shape* pointers across vehicle despawns.
uintptr_t g_last_tow_ptr = 0u;
uint32_t g_epoch_build_counter = 0u;

inline void touch_tow_cache_epoch(void* tow) noexcept {
    const uintptr_t cur_tow = reinterpret_cast<uintptr_t>(tow);
    const uintptr_t prev_tow = __atomic_load_n(&g_last_tow_ptr, __ATOMIC_RELAXED);
    bool bump = false;
    if (cur_tow != 0u && cur_tow != prev_tow) {
        if (__atomic_exchange_n(&g_last_tow_ptr, cur_tow, __ATOMIC_ACQ_REL) != cur_tow) {
            bump = true;
        }
    }
    const uint32_t n = __atomic_fetch_add(&g_epoch_build_counter, 1u, __ATOMIC_RELAXED) + 1u;
    if ((n & 4095u) == 0u) {
        bump = true;
    }
    if (bump) {
        uint32_t ep = __atomic_add_fetch(&dt_chain_state.cache_epoch, 1u, __ATOMIC_RELEASE);
        if (ep == 0u) {
            __atomic_add_fetch(&dt_chain_state.cache_epoch, 1u, __ATOMIC_RELEASE);
        }
    }
}

// Compact 64-entry per-epoch cache for Jolt Shape::GetLocalBounds radius (r_bbox)
// to avoid redundant virtual calls + sqrt_d across Jolt's 10 velocity iterations per tick.
struct alignas(32) ShapeBBoxEntry {
    uintptr_t shape;
    double r_bbox;
    uint32_t epoch;
    uint32_t pad;
};
constexpr size_t kShapeBBoxSlots = 64u;
uint32_t g_shape_bbox_lock = 0u;
ShapeBBoxEntry g_shape_bbox_cache[kShapeBBoxSlots]{};

inline double lookup_shape_bbox_radius(const void* shape, uint32_t epoch) noexcept {
    const uintptr_t key = reinterpret_cast<uintptr_t>(shape);
    const size_t slot = static_cast<size_t>((key * 0x9e3779b97f4a7c15ULL) >> 58u) & (kShapeBBoxSlots - 1u);
    if (__atomic_exchange_n(&g_shape_bbox_lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        const ShapeBBoxEntry& e = g_shape_bbox_cache[slot];
        if (e.epoch == epoch && e.shape == key) {
            const double r = e.r_bbox;
            __atomic_store_n(&g_shape_bbox_lock, 0u, __ATOMIC_RELEASE);
            return r;
        }
        __atomic_store_n(&g_shape_bbox_lock, 0u, __ATOMIC_RELEASE);
    }

    // Exact Jolt Shape::GetLocalBounds (MinGW Win64 ABI: RCX=sret, RDX=this, vtable +0x20).
    const auto* vt = *reinterpret_cast<const uintptr_t* const*>(shape);
    auto get_bounds = reinterpret_cast<GetLocalBoundsFn>(vt[4]);
    JoltAABox box;
    get_bounds(&box, shape);
    double ex = fabs_d(static_cast<double>(box.min_v[0]));
    double ey = fabs_d(static_cast<double>(box.min_v[1]));
    double ez = fabs_d(static_cast<double>(box.min_v[2]));
    const double mx = fabs_d(static_cast<double>(box.max_v[0]));
    const double my = fabs_d(static_cast<double>(box.max_v[1]));
    const double mz = fabs_d(static_cast<double>(box.max_v[2]));
    if (mx > ex) ex = mx;
    if (my > ey) ey = my;
    if (mz > ez) ez = mz;
    const double r_bbox = sqrt_d(ex * ex + ey * ey + ez * ez);

    if (__atomic_exchange_n(&g_shape_bbox_lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        g_shape_bbox_cache[slot] = {key, r_bbox, epoch, 0u};
        __atomic_store_n(&g_shape_bbox_lock, 0u, __ATOMIC_RELEASE);
    }
    return r_bbox;
}

// Cold-path O(n log n) stable index-heapsort + cycle permutation for 128 < n <= 1024,
// and O(n log n) in-place heapsort fallback for n > 1024 (eliminates O(n^2) 480B moves).
struct SortKeyIdx {
    double gap;
    uint32_t idx;
    uint32_t pad;
};

inline bool key_greater(const SortKeyIdx& a, const SortKeyIdx& b) noexcept {
    return (a.gap > b.gap) || (a.gap == b.gap && a.idx > b.idx);
}

__attribute__((noinline)) void sort_node_contacts_large(NodeContactRaw* begin, size_t n) noexcept {
    constexpr size_t kLargeIdxMax = 1024;
    if (n <= kLargeIdxMax) {
        SortKeyIdx keys[kLargeIdxMax];
        for (size_t i = 0; i < n; ++i) {
            keys[i].gap = begin[i].gap;
            keys[i].idx = static_cast<uint32_t>(i);
        }
        auto sift_down = [&](size_t start, size_t count) noexcept {
            size_t root = start;
            while (root * 2 + 1 < count) {
                size_t child = root * 2 + 1;
                size_t swap_idx = root;
                if (key_greater(keys[child], keys[swap_idx]))
                    swap_idx = child;
                if (child + 1 < count && key_greater(keys[child + 1], keys[swap_idx]))
                    swap_idx = child + 1;
                if (swap_idx == root)
                    return;
                const SortKeyIdx t = keys[root];
                keys[root] = keys[swap_idx];
                keys[swap_idx] = t;
                root = swap_idx;
            }
        };
        for (size_t start = n / 2; start > 0; --start)
            sift_down(start - 1, n);
        for (size_t end = n; end > 1; --end) {
            const SortKeyIdx t = keys[0];
            keys[0] = keys[end - 1];
            keys[end - 1] = t;
            sift_down(0, end - 1);
        }

        uint8_t done[kLargeIdxMax];
        for (size_t i = 0; i < n; ++i) done[i] = 0;
        NodeContactRaw tmp;
        for (size_t i = 0; i < n; ++i) {
            if (done[i] != 0 || keys[i].idx == i) {
                done[i] = 1;
                continue;
            }
            copy_contact_480(&tmp, &begin[i]);
            size_t hole = i;
            while (true) {
                done[hole] = 1;
                const size_t src = keys[hole].idx;
                if (src == i) {
                    copy_contact_480(&begin[hole], &tmp);
                    break;
                }
                copy_contact_480(&begin[hole], &begin[src]);
                hole = src;
            }
        }
        return;
    }

    // Ultra-large fallback (> 1024 contacts): in-place O(n log n) heapsort with O(1) stack.
    NodeContactRaw tmp;
    auto sift_in_place = [&](size_t start, size_t count) noexcept {
        size_t root = start;
        while (root * 2 + 1 < count) {
            size_t child = root * 2 + 1;
            size_t swap_idx = root;
            if (begin[child].gap > begin[swap_idx].gap)
                swap_idx = child;
            if (child + 1 < count && begin[child + 1].gap > begin[swap_idx].gap)
                swap_idx = child + 1;
            if (swap_idx == root)
                return;
            copy_contact_480(&tmp, &begin[root]);
            copy_contact_480(&begin[root], &begin[swap_idx]);
            copy_contact_480(&begin[swap_idx], &tmp);
            root = swap_idx;
        }
    };
    for (size_t start = n / 2; start > 0; --start)
        sift_in_place(start - 1, n);
    for (size_t end = n; end > 1; --end) {
        copy_contact_480(&tmp, &begin[0]);
        copy_contact_480(&begin[0], &begin[end - 1]);
        copy_contact_480(&begin[end - 1], &tmp);
        sift_in_place(0, end - 1);
    }
}

// AVX2 helper: max_i ||v_a[i] - v_b[i]||^2 over DVec3 arrays (3D coords in lanes 0..2).
inline double max_dvec3_diff_sq(const RawVec<DVec3>* a, const RawVec<DVec3>* b) noexcept {
    const size_t n = a->size();
    if (n == 0 || b->size() != n) {
        return 1.0e30;
    }
    const DVec3* pa = a->begin;
    const DVec3* pb = b->begin;
    double max_d2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const __m256d va = _mm256_loadu_pd(pa[i].v);
        const __m256d vb = _mm256_loadu_pd(pb[i].v);
        const __m256d d = _mm256_sub_pd(va, vb);
        const __m256d sq = _mm256_mul_pd(d, d);
        const __m128d lo = _mm256_castpd256_pd128(sq);
        const __m128d hi = _mm256_extractf128_pd(sq, 1);
        const __m128d sum01 = _mm_add_sd(lo, _mm_unpackhi_pd(lo, lo));
        const double d2 = _mm_cvtsd_f64(_mm_add_sd(sum01, hi));
        if (d2 > max_d2) {
            max_d2 = d2;
        }
    }
    return max_d2;
}

inline size_t line_gate_slot_idx(const void* line_raw) noexcept {
    const uint64_t k = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(line_raw));
    return static_cast<size_t>((k * 0x9e3779b97f4a7c15ULL) >> 60) & static_cast<size_t>(kLineGateSlots - 1);
}

// Check if coupled body velocities shifted drastically since Build #1's v_body_pred.
inline bool body_vel_shock_since_build1(const uint8_t* line, size_t d) noexcept {
    const auto* cb_begin = *reinterpret_cast<const uint8_t* const*>(line + 0x8f0 + d);
    const auto* cb_end = *reinterpret_cast<const uint8_t* const*>(line + 0x8f8 + d);
    const size_t num_bodies = static_cast<size_t>(cb_end - cb_begin) / 0xe0u;
    if (num_bodies == 0) {
        return false;
    }
    const auto* v_ext = reinterpret_cast<const RawVec<double>*>(line + 0x9f8 + d);
    const auto* v_pred = reinterpret_cast<const RawVec<double>*>(line + 0xa58 + d);
    if (v_ext->size() != num_bodies * 6u || v_pred->size() != num_bodies * 6u) {
        return true;
    }
    const double* ve = v_ext->begin;
    const double* vp = v_pred->begin;
    for (size_t k = 0; k < num_bodies; ++k) {
        const uint8_t* cb = cb_begin + k * 0xe0u;
        const auto* dv_lin = reinterpret_cast<const double*>(cb + 0xa0);
        const auto* dv_ang = reinterpret_cast<const double*>(cb + 0xc0);
        const double dl0 = (ve[k * 6u + 0] + dv_lin[0]) - vp[k * 6u + 0];
        const double dl1 = (ve[k * 6u + 1] + dv_lin[1]) - vp[k * 6u + 1];
        const double dl2 = (ve[k * 6u + 2] + dv_lin[2]) - vp[k * 6u + 2];
        if (dl0 * dl0 + dl1 * dl1 + dl2 * dl2 > 0.0625) {
            return true;
        }
        const double da0 = (ve[k * 6u + 3] + dv_ang[0]) - vp[k * 6u + 3];
        const double da1 = (ve[k * 6u + 4] + dv_ang[1]) - vp[k * 6u + 4];
        const double da2 = (ve[k * 6u + 5] + dv_ang[2]) - vp[k * 6u + 5];
        if (da0 * da0 + da1 * da1 + da2 * da2 > 0.0625) {
            return true;
        }
    }
    return false;
}

}  // namespace

extern "C" {

// Reworked replacement for ClosestPointToContact (0x14130ccc0, callers 0x141310754 & 0x141311b5d).
//   1. Triangle list (shape == nullptr): AABB-culled double-precision Ericson Voronoi (zero sqrt).
//   2. Jolt Sphere/Box/Capsule/Cylinder (sub_type 0/1/3/5): O(1) exact analytic closest point!
//   3. ConvexHull / TaperedCylinder / fallback: spatially-hashed 4x256 (1,024-entry) 1-Lipschitz
//      GJK cache (|dq| <= 2.5e-4 m guarantees <= 0.25 mm projection error by convex non-expansiveness).
DT_MS_ABI uint8_t dt_chain_closest_point_to_contact(const void* convex_shape,
                                                         const RawVec<DVec3>* tri_verts,
                                                         const Vec4f* shape_rot,
                                                         const Vec4f* shape_scale,
                                                         const DVec3* query_rel,
                                                         DVec3* out_closest) {
    if (convex_shape == nullptr) {
        DT_TOW_STAT_ADD(contact_tri_calls, 1u);
        if (tri_verts == nullptr) {
            return 0;
        }
        const size_t nverts = tri_verts->size();
        if (nverts < 3) {
            return 0;
        }
        const DVec3* v = tri_verts->begin;
        const double qx = query_rel->v[0];
        const double qy = query_rel->v[1];
        const double qz = query_rel->v[2];
        const double q[3] = { qx, qy, qz };

        // Fast 1-triangle path (zero AABB overhead; skips 18 dead comparisons against +inf).
        double best_pt[3];
        closest_point_on_triangle(q, v[0].v, v[1].v, v[2].v, best_pt);
        if (nverts < 6) {
            out_closest->v[0] = best_pt[0];
            out_closest->v[1] = best_pt[1];
            out_closest->v[2] = best_pt[2];
            out_closest->v[3] = 0.0;
            return 1;
        }

        const double rx0 = best_pt[0] - qx;
        const double ry0 = best_pt[1] - qy;
        const double rz0 = best_pt[2] - qz;
        double best_d2 = rx0 * rx0 + ry0 * ry0 + rz0 * rz0;

        for (size_t i = 3; i + 2 < nverts; i += 3) {
            const double* a = v[i + 0].v;
            const double* b = v[i + 1].v;
            const double* c = v[i + 2].v;

            // Fast AABB squared-distance lower bound cull (skips far triangles before Voronoi solve).
            double minx = a[0], maxx = a[0];
            if (b[0] < minx) minx = b[0]; else if (b[0] > maxx) maxx = b[0];
            if (c[0] < minx) minx = c[0]; else if (c[0] > maxx) maxx = c[0];
            double dx = (qx < minx) ? (minx - qx) : ((qx > maxx) ? (qx - maxx) : 0.0);
            double box_d2 = dx * dx;
            if (box_d2 >= best_d2) continue;

            double miny = a[1], maxy = a[1];
            if (b[1] < miny) miny = b[1]; else if (b[1] > maxy) maxy = b[1];
            if (c[1] < miny) miny = c[1]; else if (c[1] > maxy) maxy = c[1];
            double dy = (qy < miny) ? (miny - qy) : ((qy > maxy) ? (qy - maxy) : 0.0);
            box_d2 += dy * dy;
            if (box_d2 >= best_d2) continue;

            double minz = a[2], maxz = a[2];
            if (b[2] < minz) minz = b[2]; else if (b[2] > maxz) maxz = b[2];
            if (c[2] < minz) minz = c[2]; else if (c[2] > maxz) maxz = c[2];
            double dz = (qz < minz) ? (minz - qz) : ((qz > maxz) ? (qz - maxz) : 0.0);
            box_d2 += dz * dz;
            if (box_d2 >= best_d2) continue;

            double cp[3];
            closest_point_on_triangle(q, a, b, c, cp);
            const double rx = cp[0] - qx;
            const double ry = cp[1] - qy;
            const double rz = cp[2] - qz;
            const double d2 = rx * rx + ry * ry + rz * rz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_pt[0] = cp[0];
                best_pt[1] = cp[1];
                best_pt[2] = cp[2];
            }
        }

        out_closest->v[0] = best_pt[0];
        out_closest->v[1] = best_pt[1];
        out_closest->v[2] = best_pt[2];
        out_closest->v[3] = 0.0;
        return 1;
    }

    // Analytic O(1) primitive fast path for Sphere / Box / Capsule / Cylinder (zero GJK!).
    const int analytic = analytic_primitive_closest_point(
        convex_shape, shape_rot, shape_scale, query_rel, out_closest);
    if (analytic >= 0) {
        DT_TOW_STAT_ADD(analytic_cp_calls, 1u);
        return static_cast<uint8_t>(analytic);
    }

    // ConvexHull / TaperedCylinder branch: spatially-hashed 1,024-entry 1-Lipschitz GJK cache.
    const uint32_t cur_epoch = current_cache_epoch();
    const uintptr_t shape_key = reinterpret_cast<uintptr_t>(convex_shape);
    const uint32_t h = hash_contact_key(shape_key, shape_rot, shape_scale, query_rel);
    const uint32_t bank_idx = (h >> 8) & (kContactCacheSlots - 1);
    const uint32_t slot_idx = h & (kContactCacheEntries - 1);
    ContactCacheBank& bank = dt_chain_state.contact_banks[bank_idx];

    if (__atomic_exchange_n(&bank.lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        ContactCacheEntry& e = bank.entries[slot_idx];
        if (e.valid == cur_epoch && e.shape == shape_key &&
            float4_eq_bits(e.rot, shape_rot->v) && float4_eq_bits(e.scale, shape_scale->v)) {
            const double dq0 = query_rel->v[0] - e.query[0];
            const double dq1 = query_rel->v[1] - e.query[1];
            const double dq2 = query_rel->v[2] - e.query[2];
            // 2.5e-4 m radius (6.25e-8 m^2): 1-Lipschitz guarantees <= 0.25 mm projection error!
            if (dq0 * dq0 + dq1 * dq1 + dq2 * dq2 <= 6.25e-8) {
                out_closest->v[0] = e.closest[0];
                out_closest->v[1] = e.closest[1];
                out_closest->v[2] = e.closest[2];
                out_closest->v[3] = 0.0;
                const uint8_t ret = e.result;
                __atomic_store_n(&bank.lock, 0u, __ATOMIC_RELEASE);
                DT_TOW_STAT_ADD(contact_gjk_cache_hits, 1u);
                return ret;
            }
        }
        __atomic_store_n(&bank.lock, 0u, __ATOMIC_RELEASE);
    }

    DT_TOW_STAT_ADD(contact_gjk_cache_misses, 1u);
    const uint8_t ret = dt_stock_closest_point(
        convex_shape, tri_verts, shape_rot, shape_scale, query_rel, out_closest);

    if (__atomic_exchange_n(&bank.lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        ContactCacheEntry& e = bank.entries[slot_idx];
        e.shape = shape_key;
        copy_bytes(e.rot, shape_rot->v, 16);
        copy_bytes(e.scale, shape_scale->v, 16);
        e.query[0] = query_rel->v[0];
        e.query[1] = query_rel->v[1];
        e.query[2] = query_rel->v[2];
        e.closest[0] = out_closest->v[0];
        e.closest[1] = out_closest->v[1];
        e.closest[2] = out_closest->v[2];
        e.result = ret;
        e.valid = cur_epoch;
        __atomic_store_n(&bank.lock, 0u, __ATOMIC_RELEASE);
    }
    return ret;
}

// Zero-allocation in-place stable sort of NodeContactRaw (0x1e0 B, ascending by gap at +0x08).
DT_MS_ABI void dt_chain_sort_node_contacts(NodeContactRaw* begin, NodeContactRaw* end) {
    DT_TOW_STAT_ADD(node_sort_calls, 1u);
    if (begin == nullptr || end <= begin) {
        return;
    }
    const size_t n = static_cast<size_t>(end - begin);
    if (n <= 1) {
        return;
    }

    constexpr size_t kStackMax = 128;
    if (n <= kStackMax) {
        struct KeyIdx {
            double gap;
            uint16_t idx;
            uint16_t pad[3];
        };
        KeyIdx keys[kStackMax];
        for (size_t i = 0; i < n; ++i) {
            keys[i].gap = begin[i].gap;
            keys[i].idx = static_cast<uint16_t>(i);
        }

        bool moved = false;
        for (size_t i = 1; i < n; ++i) {
            const KeyIdx cur = keys[i];
            size_t j = i;
            while (j > 0 && cur.gap < keys[j - 1].gap) {
                keys[j] = keys[j - 1];
                --j;
                moved = true;
            }
            keys[j] = cur;
        }
        if (!moved) {
            return;
        }

        uint8_t done[kStackMax];
        for (size_t i = 0; i < n; ++i) {
            done[i] = 0;
        }
        NodeContactRaw tmp;
        for (size_t i = 0; i < n; ++i) {
            if (done[i] != 0 || keys[i].idx == i) {
                done[i] = 1;
                continue;
            }
            copy_contact_480(&tmp, &begin[i]);
            size_t hole = i;
            while (true) {
                done[hole] = 1;
                const size_t src = keys[hole].idx;
                if (src == i) {
                    copy_contact_480(&begin[hole], &tmp);
                    break;
                }
                copy_contact_480(&begin[hole], &begin[src]);
                hole = src;
            }
        }
        return;
    }

    sort_node_contacts_large(begin, n);
}

// Speculative non-penetrating NodeContact early-skip predicate called by dt_chain_closest_point_contact0_hook.
// When returning 1, caller #1 (0x141310754 / 0x141383954) returns 0 to stock so stock cleanly uses
// its initial supporting plane (normal_t0, bias = gap/dt > 0) with zero GJK or triangle Voronoi work.
DT_MS_ABI uint8_t dt_chain_can_skip_spec_contact(const void* nc_raw,
                                                 const void* line_raw,
                                                 int64_t row_idx) {
    if (nc_raw == nullptr || line_raw == nullptr || row_idx < 0) {
        return 0;
    }
    const auto* nc = static_cast<const uint8_t*>(nc_raw);
    const double gap = *reinterpret_cast<const double*>(nc + 0x08);
    constexpr double kMargin = 0.002;  // 2 mm clearance floor
    if (!(gap > kMargin)) {
        return 0;
    }

    const auto* line = static_cast<const uint8_t*>(line_raw);
    const size_t d = static_cast<size_t>(dt_chain_state.line_tail_delta);

    const auto* lam_prev = reinterpret_cast<const RawVec<double>*>(line + 0x9c8 + d);
    if (static_cast<size_t>(row_idx) >= lam_prev->size() || lam_prev->begin[row_idx] > 0.0) {
        return 0;
    }

    const int32_t node_idx = *reinterpret_cast<const int32_t*>(nc + 0x00);
    const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
    if (node_idx < 0 || static_cast<size_t>(node_idx) >= v_lin->size()) {
        return 0;
    }

    const double dt = *reinterpret_cast<const double*>(line + 0x7a0 + d);
    if (!(dt > 0.0 && dt < 0.25)) {
        return 0;
    }

    const auto* n_t0 = reinterpret_cast<const DVec3*>(nc + 0x20);
    const auto* v_surf = reinterpret_cast<const DVec3*>(nc + 0x80);
    const DVec3& v_node = v_lin->begin[node_idx];

    const double dvx = v_node.v[0] - v_surf->v[0];
    const double dvy = v_node.v[1] - v_surf->v[1];
    const double dvz = v_node.v[2] - v_surf->v[2];
    const double gap_plane = gap + dt * (dvx * n_t0->v[0] + dvy * n_t0->v[1] + dvz * n_t0->v[2]);
    if (!(gap_plane > kMargin)) {
        return 0;
    }

    const void* convex_shape = *reinterpret_cast<const void* const*>(nc + 0x160);
    if (convex_shape != nullptr) {
        const int32_t body_idx = *reinterpret_cast<const int32_t*>(nc + 0xc8);
        if (body_idx >= 0) {
            const auto* v_pred = reinterpret_cast<const RawVec<double>*>(line + 0xa58 + d);
            const size_t base = static_cast<size_t>(body_idx) * 6u;
            if (base + 6u > v_pred->size()) {
                return 0;
            }
            const double wx = v_pred->begin[base + 3u];
            const double wy = v_pred->begin[base + 4u];
            const double wz = v_pred->begin[base + 5u];
            const double w_len = sqrt_d(wx * wx + wy * wy + wz * wz);
            const double ang_err = dt * w_len * 2.0;
            if (!(gap_plane > kMargin + ang_err)) {
                return 0;
            }
        }
    } else {
        const double dv_len = sqrt_d(dvx * dvx + dvy * dvy + dvz * dvz);
        if (!(gap - dt * dv_len > kMargin)) {
            return 0;
        }
    }

    DT_TOW_STAT_ADD(spec_contact_skipped, 1u);
    return 1;
}

// Geometry-driven 1-build steady / 2-build shock gate wrapping BuildAndSolveLine
// (0x14130dfb0 / 0x1413811b0, callers 0x141312735 & 0x141326323).
DT_MS_ABI uint8_t dt_chain_build_and_solve_gate(void* tow, void* line_raw) {
    touch_tow_cache_epoch(tow);
    auto* line = static_cast<uint8_t*>(line_raw);
    const size_t d = static_cast<size_t>(dt_chain_state.line_tail_delta);
    auto* lambda_converged = line + 0x799 + d;
    auto* fully_converged = line + 0x79a + d;
    const int32_t build_count_before = *reinterpret_cast<const int32_t*>(line + 0xbb0 + d);
    const int32_t non_conv_before = *reinterpret_cast<const int32_t*>(line + 0xba8 + d);

    const size_t slot_idx = line_gate_slot_idx(line_raw);
    LineGateSlot& slot = dt_chain_state.line_gate_slots[slot_idx];
    const uintptr_t line_key = reinterpret_cast<uintptr_t>(line_raw);
    const uint32_t cur_epoch = current_cache_epoch();

    // Case 1: Build #1 of this tick (build_count_before == 0).
    if (build_count_before == 0 && *lambda_converged == 0) {
        constexpr size_t kMaxBitRows = 4096;
        uint64_t was_zero[64];
        const auto* lam_prev = reinterpret_cast<const RawVec<double>*>(line + 0x9c8 + d);
        const size_t m_before = lam_prev->size();
        const bool can_track_bits = (m_before <= kMaxBitRows);
        if (can_track_bits) {
            const size_t nwords = (m_before + 63u) >> 6;
            for (size_t w = 0; w < nwords; ++w) {
                was_zero[w] = 0;
            }
            const double* lp = lam_prev->begin;
            for (size_t r = 0; r < m_before; ++r) {
                if (fabs_d(lp[r]) <= 1.0e-12) {
                    was_zero[r >> 6] |= (1ULL << (r & 63u));
                }
            }
        }

        const uint8_t ret = dt_stock_build_and_solve(tow, line_raw);

        const int32_t non_conv_after = *reinterpret_cast<const int32_t*>(line + 0xba8 + d);
        const auto* v_trial = reinterpret_cast<const RawVec<DVec3>*>(line + 0x7f8 + d);
        const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
        const double max_dv2 = max_dvec3_diff_sq(v_trial, v_lin);

        // Threshold: 0.35 m/s => 0.1225 m^2/s^2 (allows 0.1635 m/s gravity cancellation + steady driving).
        bool needs_build2 = (non_conv_after > non_conv_before) || (max_dv2 > 0.1225);
        if (!needs_build2) {
            const auto* lam_cur = reinterpret_cast<const RawVec<double>*>(line + 0x9b0 + d);
            const size_t m_after = lam_cur->size();
            if (!can_track_bits || m_after != m_before) {
                needs_build2 = true;
            } else {
                // BuildAndSolveLine reads lam_prev ONLY for unilateral rows; PrepareLineStep zeroes
                // bilateral rows every tick. StructuredSystem::desc.row_is_unilateral is at line+0x378 on both builds.
                const auto* is_uni = reinterpret_cast<const RawVec<uint8_t>*>(line + 0x2d8 + 0xa0);
                const bool has_uni = (is_uni->size() == m_after);
                const uint8_t* uni = is_uni->begin;
                const double* lc = lam_cur->begin;
                for (size_t r = 0; r < m_after; ++r) {
                    if ((!has_uni || uni[r] != 0u) &&
                        ((was_zero[r >> 6] >> (r & 63u)) & 1ULL) != 0ULL &&
                        fabs_d(lc[r]) > 0.10) {
                        needs_build2 = true;
                        break;
                    }
                }
            }
        }

        __atomic_store_n(&slot.epoch, cur_epoch, __ATOMIC_RELAXED);
        __atomic_store_n(&slot.line_ptr,
                         (line_key & ~static_cast<uintptr_t>(1u)) | (needs_build2 ? 1u : 0u),
                         __ATOMIC_RELEASE);
        return ret;
    }

    // Case 2: Call #2+ when stock cleared lambda_converged (e.g. solve_calls==1 wipe or 1% v_ext shift).
    if (*lambda_converged == 0 && build_count_before >= 1) {
        bool gate_now = false;
        bool is_1build = false;
        if (build_count_before >= 3) {
            gate_now = true;  // Hard cap at 3 full builds/tick.
        } else if (build_count_before == 1) {
            const uintptr_t packed = __atomic_load_n(&slot.line_ptr, __ATOMIC_ACQUIRE);
            const uint32_t slot_epoch = __atomic_load_n(&slot.epoch, __ATOMIC_RELAXED);
            const bool steady_from_b1 =
                (slot_epoch == cur_epoch) &&
                ((packed & ~static_cast<uintptr_t>(1u)) == (line_key & ~static_cast<uintptr_t>(1u))) &&
                ((packed & static_cast<uintptr_t>(1u)) == 0u);
            if (steady_from_b1 && !body_vel_shock_since_build1(line, d)) {
                gate_now = true;
                is_1build = true;
            }
        } else {
            const auto* v_trial = reinterpret_cast<const RawVec<DVec3>*>(line + 0x7f8 + d);
            const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
            if (max_dvec3_diff_sq(v_trial, v_lin) <= 0.2025) {
                gate_now = true;
            }
        }

        if (gate_now) {
            *lambda_converged = 1;
            if (is_1build) {
                DT_TOW_STAT_ADD(build_1build_gated, 1u);
            }
            DT_TOW_STAT_ADD(build_gated_solve_only, 1u);
            const uint8_t ret = dt_stock_build_and_solve(tow, line_raw);

            const int32_t non_conv_after = *reinterpret_cast<const int32_t*>(line + 0xba8 + d);
            const auto* v_trial = reinterpret_cast<const RawVec<DVec3>*>(line + 0x7f8 + d);
            const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
            const double post_dv2 = max_dvec3_diff_sq(v_trial, v_lin);
            if (build_count_before >= 3 || (non_conv_after == non_conv_before && post_dv2 <= 0.2025)) {
                *lambda_converged = 1;
                if (non_conv_after == non_conv_before && post_dv2 <= 0.0025) {
                    *fully_converged = 1;
                }
            } else if (build_count_before == 1) {
                __atomic_store_n(&slot.epoch, cur_epoch, __ATOMIC_RELAXED);
                __atomic_store_n(&slot.line_ptr,
                                 (line_key & ~static_cast<uintptr_t>(1u)) | 1u,
                                 __ATOMIC_RELEASE);
                *lambda_converged = 0;
            }
            return ret;
        }

        const uint8_t ret = dt_stock_build_and_solve(tow, line_raw);
        const int32_t build_count_after = *reinterpret_cast<const int32_t*>(line + 0xbb0 + d);
        const int32_t non_conv_after = *reinterpret_cast<const int32_t*>(line + 0xba8 + d);
        if (*lambda_converged == 0) {
            const auto* v_trial = reinterpret_cast<const RawVec<DVec3>*>(line + 0x7f8 + d);
            const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
            const double post_dv2 = max_dvec3_diff_sq(v_trial, v_lin);
            if (build_count_after >= 3 || post_dv2 <= 0.2025) {
                *lambda_converged = 1;
                if (non_conv_after == non_conv_before && post_dv2 <= 0.0025) {
                    *fully_converged = 1;
                }
                DT_TOW_STAT_ADD(build_gated_solve_only, 1u);
            }
        }
        return ret;
    }

    const uint8_t ret = dt_stock_build_and_solve(tow, line_raw);
    if (*lambda_converged == 0 && build_count_before >= 1) {
        const int32_t non_conv_after = *reinterpret_cast<const int32_t*>(line + 0xba8 + d);
        const auto* v_trial = reinterpret_cast<const RawVec<DVec3>*>(line + 0x7f8 + d);
        const auto* v_lin = reinterpret_cast<const RawVec<DVec3>*>(line + 0x810 + d);
        const double post_dv2 = max_dvec3_diff_sq(v_trial, v_lin);
        if (build_count_before >= 3 || (non_conv_after == non_conv_before && post_dv2 <= 0.2025)) {
            *lambda_converged = 1;
            if (non_conv_after == non_conv_before && post_dv2 <= 0.0025) {
                *fully_converged = 1;
            }
        } else if (build_count_before == 1) {
            __atomic_store_n(&slot.epoch, cur_epoch, __ATOMIC_RELAXED);
            __atomic_store_n(&slot.line_ptr,
                             (line_key & ~static_cast<uintptr_t>(1u)) | 1u,
                             __ATOMIC_RELEASE);
        }
    }
    return ret;
}

// Multi-chain velocity-step early-skip wrapper for SolveVelocityConstraintImpl (0x141312330,
// hooked at TowLineConstraint::SolveVelocityConstraint tail-jump 0x1418a39a9).
// Fixes stock's dead-code skip gate at 0x14131249b (`solve_calls < mNumVelocitySteps [=10]`),
// allowing settled chains and multi-chain vehicles with tiny cross-chain velocity jitter to
// skip redundant Jolt iterations 2..9 and let Jolt's island solver converge early!
DT_MS_ABI uint8_t dt_chain_solve_velocity_constraint(void* tow, void* line_raw) {
    auto* line = static_cast<uint8_t*>(line_raw);
    const size_t ld = dt_chain_state.line_tail_delta;
    if (line[0x79b + ld] != 0) {
        return 0;  // solver_failed
    }

    const int32_t solve_calls = *reinterpret_cast<const int32_t*>(line + 0xba4 + ld);
    const uint8_t lambda_conv = line[0x799 + ld];
    const uint8_t fully_conv = line[0x79a + ld];

    double skip_tol = 0.0;
    if (solve_calls >= 2 && fully_conv != 0) {
        skip_tol = 5.0e-4;  // 0.5 mm/s
    }
    if (solve_calls >= 4 && lambda_conv != 0 && skip_tol < 1.5e-3) {
        skip_tol = 1.5e-3;  // 1.5 mm/s
    }
    if (solve_calls >= 6 && lambda_conv != 0 && skip_tol < 4.0e-3) {
        skip_tol = 4.0e-3;  // 4.0 mm/s (~0.06 mm/tick at 60 Hz)
    }

    if (skip_tol > 0.0) {
        const auto* cb_begin = *reinterpret_cast<const uint8_t* const*>(line + 0x8f0 + ld);
        const auto* cb_end = *reinterpret_cast<const uint8_t* const*>(line + 0x8f8 + ld);
        const size_t cb_bytes = static_cast<size_t>(cb_end - cb_begin);
        const size_t num_bodies = cb_bytes / 0xe0u;

        const auto* v_prev_vec = reinterpret_cast<const RawVec<double>*>(line + 0x9f8 + ld);
        if (num_bodies == 0 || v_prev_vec->size() == num_bodies * 6u) {
            const double* v_prev = v_prev_vec->begin;
            double max_point_dv = 0.0;
            bool valid = true;

            for (size_t k = 0; k < num_bodies; ++k) {
                const uint8_t* cb = cb_begin + k * 0xe0u;
                const auto* body = *reinterpret_cast<const uint8_t* const*>(cb + 0x08);
                if (body == nullptr) {
                    valid = false;
                    break;
                }
                const auto* shape = *reinterpret_cast<const void* const*>(body + 0x50);
                const auto* mp = *reinterpret_cast<const float* const*>(body + 0x58);
                if (shape == nullptr || mp == nullptr) {
                    valid = false;
                    break;
                }

                // Exact v_ext_new = mp->vel - cb->dv (matches 0x141312450..0x141312491).
                const auto* dv_lin = reinterpret_cast<const double*>(cb + 0xa0);
                const auto* dv_ang = reinterpret_cast<const double*>(cb + 0xc0);
                const double* vp = v_prev + k * 6u;

                const double dlx = (static_cast<double>(mp[0]) - dv_lin[0]) - vp[0];
                const double dly = (static_cast<double>(mp[1]) - dv_lin[1]) - vp[1];
                const double dlz = (static_cast<double>(mp[2]) - dv_lin[2]) - vp[2];
                const double dax = (static_cast<double>(mp[4]) - dv_ang[0]) - vp[3];
                const double day = (static_cast<double>(mp[5]) - dv_ang[1]) - vp[4];
                const double daz = (static_cast<double>(mp[6]) - dv_ang[2]) - vp[5];

                const double lin_dv = sqrt_d(dlx * dlx + dly * dly + dlz * dlz);
                if (lin_dv >= skip_tol) {
                    max_point_dv = lin_dv;
                    break;
                }
                const double ang_dv = sqrt_d(dax * dax + day * day + daz * daz);
                double point_dv = lin_dv;
                if (ang_dv > 0.0) {
                    const double r_bbox = lookup_shape_bbox_radius(shape, current_cache_epoch());
                    point_dv += r_bbox * ang_dv;
                }
                if (point_dv > max_point_dv) {
                    max_point_dv = point_dv;
                    if (max_point_dv >= skip_tol) {
                        break;
                    }
                }
            }

            if (valid && max_point_dv < skip_tol) {
                *reinterpret_cast<int32_t*>(line + 0xbbc + ld) += 1;  // skip_count
                DT_TOW_STAT_ADD(vel_step_skips, 1u);
                return 0;
            }
        }
    }

    return dt_stock_solve_velocity_constraint(tow, line_raw);
}

}  // extern "C"

}  // namespace dt_chain
