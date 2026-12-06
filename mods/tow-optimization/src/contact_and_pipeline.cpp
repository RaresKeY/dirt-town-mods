#include "chain_types.h"

#include <immintrin.h>

namespace dt_chain {
namespace {

inline double dot3_arr(const double a[3], const double b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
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
    // Verified from destructor 0x141318790: contains only plain scalars, raw JPH::Ref* pointer,
    // and libstdc++ std::vector {begin,end,cap} — bitwise relocation is 100% safe and refcount-neutral.
    const auto* s = reinterpret_cast<const char*>(src);
    auto* d = reinterpret_cast<char*>(dst);
    for (int i = 0; i < 15; ++i) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s + i * 32));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(d + i * 32), v);
    }
}

inline uint32_t hash_contact_key(uintptr_t shape,
                                      const Vec4f* rot,
                                      const Vec4f* scale) noexcept {
    auto fbits = [](float f) noexcept -> uint32_t {
        uint32_t u = 0;
        copy_bytes(&u, &f, 4);
        return u;
    };
    uint64_t h = static_cast<uint64_t>(shape) * 0x9e3779b97f4a7c15ULL;
    h ^= static_cast<uint64_t>(fbits(rot->v[0])) << 1;
    h ^= static_cast<uint64_t>(fbits(rot->v[1])) << 17;
    h ^= static_cast<uint64_t>(fbits(rot->v[2])) << 33;
    h ^= static_cast<uint64_t>(fbits(rot->v[3])) << 49;
    h ^= static_cast<uint64_t>(fbits(scale->v[0])) * 0x517cc1b727220a95ULL;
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

inline double fabs_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
}

}  // namespace

extern "C" {

// Reworked replacement for ClosestPointToContact (0x14130ccc0, callers 0x141310754 & 0x141311b5d).
//   - Triangle list (shape == nullptr): AABB-culled double-precision Ericson Voronoi (zero sqrt, zero calls).
//   - ConvexShape GJK (shape != nullptr): thread-safe direct-mapped 1-Lipschitz projection cache
//     (|dq| <= 1e-5 m guarantees |proj(q1) - proj(q2)| <= 1e-5 m by non-expansiveness of convex projection).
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

    // ConvexShape GJK branch: non-blocking direct-mapped 1-Lipschitz cache.
    const uintptr_t shape_key = reinterpret_cast<uintptr_t>(convex_shape);
    const uint32_t h = hash_contact_key(shape_key, shape_rot, shape_scale);
    const uint32_t bank_idx = (h >> 6) & (kContactCacheSlots - 1);
    const uint32_t slot_idx = h & (kContactCacheEntries - 1);
    ContactCacheBank& bank = dt_chain_state.contact_banks[bank_idx];

    if (__atomic_exchange_n(&bank.lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
        ContactCacheEntry& e = bank.entries[slot_idx];
        if (e.valid != 0 && e.shape == shape_key &&
            float4_eq_bits(e.rot, shape_rot->v) && float4_eq_bits(e.scale, shape_scale->v)) {
            const double dq0 = query_rel->v[0] - e.query[0];
            const double dq1 = query_rel->v[1] - e.query[1];
            const double dq2 = query_rel->v[2] - e.query[2];
            if (dq0 * dq0 + dq1 * dq1 + dq2 * dq2 <= 1.0e-10) {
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
// Replaces stock std::stable_sort + operator new/delete churn in FindContacts (0x14131844d..0x1413187f1).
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

        // Stable insertion sort on compact 16-byte keys.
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

        // Apply permutation in-place via cycle decomposition (each 480-byte element moved at most once!).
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

    // Rare fallback (n > 128 contacts on a single node): in-place stable insertion sort (still zero alloc).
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
// Preserves full geometry/wrap/IRLS builds for builds 0..2 (3 full builds), measures true post-solve
// impulse delta |lam_after - lam_before| (since stock copies lam_cur -> lam_prev before returning!),
// allows up to 5 full builds on genuine shock frames (rel delta > 4%), and routes remaining Jolt
// velocity iterations cleanly to stock's built-in solve-only path (updating c_eff + SolveActiveSet
// across all 10 Jolt iterations without redundant 10x GJK/wrap/BuildBase rebuilds!).
DT_MS_ABI uint8_t dt_chain_build_and_solve_gate(void* tow, void* line_raw) {
    auto* line = static_cast<uint8_t*>(line_raw);
    auto* lambda_converged = line + 0x799;
    const int32_t build_count_before = *reinterpret_cast<const int32_t*>(line + 0xbb0);

    // Hard cap at 5 full builds per tick (even if another chain perturbs this line during solve-only).
    if (*lambda_converged == 0 && build_count_before >= 5) {
        *lambda_converged = 1;
        __atomic_fetch_add(&dt_chain_state.build_gated_solve_only, 1u, __ATOMIC_RELAXED);
        return dt_stock_build_and_solve(tow, line_raw);
    }

    // For builds 2..4 (3rd..5th full build), snapshot lam_cur before stock overwrites lam_prev at 0x14130e500.
    constexpr size_t kMaxLamSnap = 512;
    double lam_snap[kMaxLamSnap];
    size_t snap_m = 0;
    const bool track_delta = (*lambda_converged == 0 && build_count_before >= 2);
    if (track_delta) {
        const auto* lam_cur = reinterpret_cast<const RawVec<double>*>(line + 0x9b0);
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
        const int32_t build_count_after = *reinterpret_cast<const int32_t*>(line + 0xbb0);
        bool gate_next = (build_count_after >= 5);
        if (!gate_next && build_count_after >= 3 && snap_m > 0) {
            const auto* lam_cur = reinterpret_cast<const RawVec<double>*>(line + 0x9b0);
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
                // Converged within 4% relative impulse change after >= 3 full builds -> solve-only!
                if (max_d <= max_l * 0.04 + 1.0e-6) {
                    gate_next = true;
                }
            }
        }
        if (gate_next) {
            *lambda_converged = 1;
            __atomic_fetch_add(&dt_chain_state.build_gated_solve_only, 1u, __ATOMIC_RELAXED);
        }
    }

    return ret;
}

}  // extern "C"

}  // namespace dt_chain
