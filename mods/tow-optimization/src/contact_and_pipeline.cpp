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

struct JoltAABox {
    float min_v[4];
    float max_v[4];
};
static_assert(sizeof(JoltAABox) == 32);

using GetLocalBoundsFn = DT_MS_ABI void* (*)(JoltAABox* sret, const void* shape_this);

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
        __atomic_fetch_add(&dt_chain_state.contact_tri_calls, 1u, __ATOMIC_RELAXED);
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

        double best_d2 = __builtin_inf();
        double best_pt[3] = { 0.0, 0.0, 0.0 };

        for (size_t i = 0; i + 2 < nverts; i += 3) {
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
        __atomic_fetch_add(&dt_chain_state.analytic_cp_calls, 1u, __ATOMIC_RELAXED);
        return static_cast<uint8_t>(analytic);
    }

    // ConvexHull / TaperedCylinder branch: spatially-hashed 1,024-entry 1-Lipschitz GJK cache.
    const uintptr_t shape_key = reinterpret_cast<uintptr_t>(convex_shape);
    const uint32_t h = hash_contact_key(shape_key, shape_rot, shape_scale, query_rel);
    const uint32_t bank_idx = (h >> 8) & (kContactCacheSlots - 1);
    const uint32_t slot_idx = h & (kContactCacheEntries - 1);
    ContactCacheBank& bank = dt_chain_state.contact_banks[bank_idx];

    if (__atomic_exchange_n(&bank.lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        ContactCacheEntry& e = bank.entries[slot_idx];
        if (e.valid != 0 && e.shape == shape_key &&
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
                __atomic_fetch_add(&dt_chain_state.contact_gjk_cache_hits, 1u, __ATOMIC_RELAXED);
                return ret;
            }
        }
        __atomic_store_n(&bank.lock, 0u, __ATOMIC_RELEASE);
    }

    __atomic_fetch_add(&dt_chain_state.contact_gjk_cache_misses, 1u, __ATOMIC_RELAXED);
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
        e.valid = 1u;
        __atomic_store_n(&bank.lock, 0u, __ATOMIC_RELEASE);
    }
    return ret;
}

// Zero-allocation in-place stable sort of NodeContactRaw (0x1e0 B, ascending by gap at +0x08).
DT_MS_ABI void dt_chain_sort_node_contacts(NodeContactRaw* begin, NodeContactRaw* end) {
    __atomic_fetch_add(&dt_chain_state.node_sort_calls, 1u, __ATOMIC_RELAXED);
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

    NodeContactRaw tmp;
    for (size_t i = 1; i < n; ++i) {
        const double key = begin[i].gap;
        if (!(key < begin[i - 1].gap)) {
            continue;
        }
        copy_contact_480(&tmp, &begin[i]);
        size_t j = i;
        while (j > 0 && key < begin[j - 1].gap) {
            copy_contact_480(&begin[j], &begin[j - 1]);
            --j;
        }
        copy_contact_480(&begin[j], &tmp);
    }
}

// Adaptive linearization gate wrapping BuildAndSolveLine (0x14130dfb0, callers 0x141312735 & 0x141326323).
// Runs >= 2 full geometry/wrap/BuildBase builds, measures true post-solve impulse delta |lam_after - lam_before|,
// gates steady ticks after 2 full builds (<= 3% delta) and hard-caps high-shock ticks at 4 full builds,
// routing remaining velocity iterations to stock's fast RHS-only solve path.
DT_MS_ABI uint8_t dt_chain_build_and_solve_gate(void* tow, void* line_raw) {
    auto* line = static_cast<uint8_t*>(line_raw);
    const size_t ld = dt_chain_state.line_tail_delta;
    auto* lambda_converged = line + 0x799 + ld;
    auto* fully_converged = line + 0x79a + ld;
    const int32_t build_count_before = *reinterpret_cast<const int32_t*>(line + 0xbb0 + ld);
    const int32_t non_conv_before = *reinterpret_cast<const int32_t*>(line + 0xba8 + ld);

    // Hard cap at 4 full builds per tick (even when multi-chain vehicle coupling perturbs impulses).
    if (*lambda_converged == 0 && build_count_before >= 4) {
        *lambda_converged = 1;
        __atomic_fetch_add(&dt_chain_state.build_gated_solve_only, 1u, __ATOMIC_RELAXED);
        return dt_stock_build_and_solve(tow, line_raw);
    }

    // For builds 1..3 (2nd..4th full build), snapshot lam_cur before stock overwrites lam_prev at 0x14130e500.
    constexpr size_t kMaxLamSnap = 4096;
    double lam_snap[kMaxLamSnap];
    size_t snap_m = 0;
    const bool track_delta = (*lambda_converged == 0 && build_count_before >= 1);
    if (track_delta) {
        const auto* lam_cur = reinterpret_cast<const RawVec<double>*>(line + 0x9b0 + ld);
        const size_t m = lam_cur->size();
        if (m > 0 && m <= kMaxLamSnap) {
            snap_m = m;
            const double* src = lam_cur->begin;
            for (size_t i = 0; i < m; ++i) {
                lam_snap[i] = src[i];
            }
        }
    }

    const uint8_t ret = dt_stock_build_and_solve(tow, line_raw);

    if (track_delta && *lambda_converged == 0) {
        const int32_t build_count_after = *reinterpret_cast<const int32_t*>(line + 0xbb0 + ld);
        const int32_t non_conv_after = *reinterpret_cast<const int32_t*>(line + 0xba8 + ld);
        bool gate_next = (build_count_after >= 4);
        bool promote_full = false;
        if (!gate_next && build_count_after >= 2 && snap_m > 0) {
            const auto* lam_cur = reinterpret_cast<const RawVec<double>*>(line + 0x9b0 + ld);
            if (lam_cur->size() == snap_m) {
                const double* c = lam_cur->begin;
                const __m256d sign_mask = _mm256_set1_pd(-0.0);
                __m256d vmax_l = _mm256_setzero_pd();
                __m256d vmax_d = _mm256_setzero_pd();
                size_t i = 0;
                for (; i + 4 <= snap_m; i += 4) {
                    const __m256d vc = _mm256_loadu_pd(c + i);
                    const __m256d vp = _mm256_loadu_pd(lam_snap + i);
                    vmax_l = _mm256_max_pd(vmax_l, _mm256_andnot_pd(sign_mask, vc));
                    vmax_d = _mm256_max_pd(vmax_d, _mm256_andnot_pd(sign_mask, _mm256_sub_pd(vc, vp)));
                }
                auto hmax4 = [](__m256d v) noexcept -> double {
                    __m128d lo = _mm256_castpd256_pd128(v);
                    __m128d hi = _mm256_extractf128_pd(v, 1);
                    __m128d m2 = _mm_max_pd(lo, hi);
                    return _mm_cvtsd_f64(_mm_max_sd(m2, _mm_unpackhi_pd(m2, m2)));
                };
                double max_l = hmax4(vmax_l);
                double max_d = hmax4(vmax_d);
                for (; i < snap_m; ++i) {
                    const double al = fabs_d(c[i]);
                    const double ad = fabs_d(c[i] - lam_snap[i]);
                    if (al > max_l) max_l = al;
                    if (ad > max_d) max_d = ad;
                }
                if (max_d <= max_l * 0.03 + 1.0e-5) {
                    gate_next = true;
                    if (non_conv_after == non_conv_before && max_d <= max_l * 0.02 + 1.0e-5) {
                        promote_full = true;
                    }
                }
            }
        }
        if (gate_next) {
            *lambda_converged = 1;
            if (promote_full) {
                *fully_converged = 1;
            }
            __atomic_fetch_add(&dt_chain_state.build_gated_solve_only, 1u, __ATOMIC_RELAXED);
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
                __atomic_fetch_add(&dt_chain_state.vel_step_skips, 1u, __ATOMIC_RELAXED);
                return 0;
            }
        }
    }

    return dt_stock_solve_velocity_constraint(tow, line_raw);
}

}  // extern "C"

}  // namespace dt_chain
