#pragma once
/* Clean-room freestanding on-the-fly CPU Geometry Analyzer (Pass A) for Dirt Town Heavy Shaders.
 *
 * Computes per-vertex geometric metadata (GeoVert8, 8 B/vert) for every uploaded mesh VB+IB:
 *   1. Quantized spatial welding (0.5 mm grid) across hard-edge split vertices
 *   2. Triangle deduplication (cyclic winding) & area-weighted smooth bent normals
 *   3. Undirected welded edge dihedral analysis: signed convex outer ridges vs concave creases
 *   4. Distinct face-plane tracking per welded vertex -> 3-face sharp outer corner boost
 *   5. 2-ring inward geodesic propagation (~2-10 cm past ink outlines via exp(-edge_len / 0.065))
 *   6. Crevice cavity AO combining concave dihedral, 1-ring crevice bleed, normal divergence & underbody rest occlusion
 *   7. Normalized rest-pose local height (0 = mesh bottom, 255 = mesh top)
 *
 * Zero CRT / zero STL / zero heap leaks: uses injectable VirtualAlloc/VirtualFree (or malloc/free in tests).
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_heavy {

struct GeoVert8 {
    uint8_t convexity_inward; // 0..255: convex corner/ridge + 2-ring inward falloff (2..10cm past ink outlines)
    uint8_t cavity_ao;        // 0..255: 255=open, lower=deep concave crease/overhang/recess
    uint8_t local_height;     // 0..255: normalized Y in mesh rest-pose bounding box (0=bottom, 255=top)
    uint8_t corner_3face;     // 0..255: 3-face sharp corner boost (bumper/fender/blade corners)
    int8_t  bent_nx;          // -127..127: area-weighted smooth welded normal X
    int8_t  bent_ny;          // -127..127: smooth normal Y
    int8_t  bent_nz;          // -127..127: smooth normal Z
    int8_t  has_geo;          // 127 (~1.0) on baked meshes, 0 on dummy fallback VB
};
static_assert(sizeof(GeoVert8) == 8);

using GeoAllocFn = void* (*)(size_t bytes);
using GeoFreeFn = void (*)(void* ptr);

namespace geo_detail {

struct Vec3 {
    float x, y, z;
};

inline Vec3 v_sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 v_add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 v_mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float v_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 v_cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float abs_f(float x) { return x < 0.0f ? -x : x; }
inline float max_f(float a, float b) { return a > b ? a : b; }
inline float min_f(float a, float b) { return a < b ? a : b; }
inline float clamp_f(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float sqrt_f(float x) {
    if (x <= 0.0f)
        return 0.0f;
#if defined(__x86_64__) || defined(_M_X64)
    float r;
    __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
    return r;
#else
    return __builtin_sqrtf(x);
#endif
}

inline float read_f32(const uint8_t* p) {
    float v = 0.0f;
    __builtin_memcpy(&v, p, sizeof(float));
    return v;
}

inline int32_t round_to_i32(float x) {
    const float c = clamp_f(x, -2000000000.0f, 2000000000.0f);
    return static_cast<int32_t>(c >= 0.0f ? (c + 0.5f) : (c - 0.5f));
}

// Fast freestanding acos(x) for x in [-1, 1] (Abramowitz & Stegun 4.4.45, max error < 7e-5 rad).
inline float fast_acosf(float x) {
    const float neg = x < 0.0f ? 1.0f : 0.0f;
    const float ax = clamp_f(abs_f(x), 0.0f, 1.0f);
    float ret = -0.0187293f;
    ret = ret * ax + 0.0742610f;
    ret = ret * ax - 0.2121144f;
    ret = ret * ax + 1.5707288f;
    ret = ret * sqrt_f(max_f(0.0f, 1.0f - ax));
    return neg * 3.14159265f + (1.0f - 2.0f * neg) * ret;
}

// Fast freestanding exp(x) for x <= 0 (range-reduced base-2 minimax, max error < 2e-4).
inline float fast_exp_neg(float x) {
    if (x >= 0.0f)
        return 1.0f;
    if (x <= -20.0f)
        return 0.0f;
    // exp(x) = 2^(x * log2(e)) = 2^(-k) * 2^f with f in [-1, 0]
    const float y = x * 1.4426950408889634f;
    const int32_t k = static_cast<int32_t>(-y); // >= 0
    const float f = y + static_cast<float>(k);  // in (-1, 0]
    // 2^f on [-1, 0] via degree-4 Taylor around 0 (ln2 = 0.69314718):
    const float t = f * 0.6931471805599453f;
    const float p = 1.0f + t * (1.0f + t * (0.5f + t * (0.16666667f + t * 0.04166667f)));
    if (k >= 30)
        return 0.0f;
    const float scale = 1.0f / static_cast<float>(1u << static_cast<uint32_t>(k));
    return max_f(0.0f, p * scale);
}

inline uint8_t quantize_u8(float x) {
    const float c = clamp_f(x, 0.0f, 1.0f);
    const uint32_t q = static_cast<uint32_t>(c * 255.0f + 0.5f);
    return static_cast<uint8_t>(q > 255u ? 255u : q);
}

inline int8_t quantize_s8(float x) {
    const float c = clamp_f(x, -1.0f, 1.0f);
    const int32_t q = round_to_i32(c * 127.0f);
    if (q < -127) return -127;
    if (q > 127) return 127;
    return static_cast<int8_t>(q);
}

inline uint32_t next_pow2(uint32_t v) {
    if (v < 64u)
        return 64u;
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

inline uint64_t mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
}

inline uint64_t hash_pos_key(int32_t qx, int32_t qy, int32_t qz) {
    uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(qx)) * 0x9E3779B185EBCA87ull;
    h ^= static_cast<uint64_t>(static_cast<uint32_t>(qy)) * 0xC2B2AE3D27D4EB4Full;
    h ^= static_cast<uint64_t>(static_cast<uint32_t>(qz)) * 0x165667B19E3779F9ull;
    return mix64(h);
}

inline uint64_t hash_tri_key(uint32_t a, uint32_t b, uint32_t c) {
    uint64_t h = static_cast<uint64_t>(a) * 0x9E3779B185EBCA87ull;
    h ^= static_cast<uint64_t>(b) * 0xC2B2AE3D27D4EB4Full;
    h ^= static_cast<uint64_t>(c) * 0x165667B19E3779F9ull;
    return mix64(h);
}

inline uint64_t hash_edge_key(uint32_t u, uint32_t v) {
    const uint64_t packed = (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
    return mix64(packed);
}

inline void zero_mem(void* p, size_t n) {
    auto* b = static_cast<uint8_t*>(p);
    for (size_t i = 0; i < n; ++i)
        b[i] = 0u;
}

template <typename T>
struct ScratchArray {
    T* ptr = nullptr;
    GeoFreeFn free_fn = nullptr;

    ScratchArray() = default;
    ScratchArray(const ScratchArray&) = delete;
    ScratchArray& operator=(const ScratchArray&) = delete;

    bool alloc(size_t count, GeoAllocFn a, GeoFreeFn f) {
        if (!a || !f || count == 0u)
            return false;
        const size_t bytes = count * sizeof(T);
        if (bytes / sizeof(T) != count)
            return false;
        ptr = static_cast<T*>(a(bytes));
        if (!ptr)
            return false;
        free_fn = f;
        zero_mem(ptr, bytes);
        return true;
    }

    ~ScratchArray() {
        if (ptr && free_fn)
            free_fn(ptr);
    }
};

struct WeldBucket {
    int32_t qx, qy, qz;
    uint32_t weld_id;
    uint32_t used;
};

struct TriBucket {
    uint32_t a, b, c;
    uint32_t used;
};

struct EdgeBucket {
    uint32_t u, v;
    Vec3 n0;
    Vec3 c0;
    float edge_len;
    uint8_t count;
    uint8_t used;
    uint8_t pad[2];
};

struct WeldAccum {
    Vec3 pos;
    Vec3 bent_acc;
    Vec3 plane_n[4];
    float convex_raw;
    float concave_max;
    float concave_sum;
    uint8_t plane_cnt;
    uint8_t convex_edges;
    uint8_t pad[2];
};

inline void add_weld_plane(WeldAccum& wa, Vec3 fn) {
    for (uint8_t i = 0; i < wa.plane_cnt; ++i) {
        // cos(30 deg) ~= 0.866: treat nearly coplanar faces as the same plane.
        if (v_dot(wa.plane_n[i], fn) > 0.866f)
            return;
    }
    if (wa.plane_cnt < 4u) {
        wa.plane_n[wa.plane_cnt++] = fn;
    }
}

inline float compute_3face_corner_vol(const WeldAccum& wa) {
    if (wa.plane_cnt < 3u)
        return 0.0f;
    float best = 0.0f;
    for (uint8_t i = 0; i < wa.plane_cnt; ++i) {
        for (uint8_t j = static_cast<uint8_t>(i + 1u); j < wa.plane_cnt; ++j) {
            const Vec3 cr = v_cross(wa.plane_n[i], wa.plane_n[j]);
            for (uint8_t k = static_cast<uint8_t>(j + 1u); k < wa.plane_cnt; ++k) {
                const float vol = abs_f(v_dot(cr, wa.plane_n[k]));
                if (vol > best)
                    best = vol;
            }
        }
    }
    return clamp_f(best, 0.0f, 1.0f);
}

inline void canonical_cyclic_tri(uint32_t& a, uint32_t& b, uint32_t& c) {
    if (b < a && b < c) {
        const uint32_t t = a; a = b; b = c; c = t;
    } else if (c < a && c < b) {
        const uint32_t t = c; c = b; b = a; a = t;
    }
}

} // namespace geo_detail

inline bool bake_mesh_geometry(const uint8_t* verts_raw, uint32_t vert_count,
                               const uint32_t* indices, uint32_t idx_count,
                               GeoVert8* out_verts,
                               GeoAllocFn alloc_fn, GeoFreeFn free_fn) {
    using namespace geo_detail;

    if (!verts_raw || !indices || !out_verts || !alloc_fn || !free_fn)
        return false;
    if (vert_count == 0u || vert_count > 524288u || idx_count < 3u)
        return false;

    const uint32_t raw_tris = idx_count / 3u;
    const uint32_t max_tris = raw_tris > 524288u ? 524288u : raw_tris;

    // 1. Spatial 0.5 mm vertex welding table + per-vertex weld index mapping.
    const uint32_t weld_cap = next_pow2(vert_count * 2u);
    const uint32_t weld_mask = weld_cap - 1u;

    ScratchArray<WeldBucket> weld_tbl;
    ScratchArray<uint32_t> v_to_weld;
    ScratchArray<WeldAccum> welds;
    if (!weld_tbl.alloc(weld_cap, alloc_fn, free_fn)
        || !v_to_weld.alloc(vert_count, alloc_fn, free_fn)
        || !welds.alloc(vert_count, alloc_fn, free_fn)) {
        return false;
    }

    float min_y = 1e30f;
    float max_y = -1e30f;
    uint32_t weld_count = 0u;

    for (uint32_t v = 0; v < vert_count; ++v) {
        const uint8_t* vp = verts_raw + static_cast<size_t>(v) * 28u;
        const float px = read_f32(vp + 0u);
        const float py = read_f32(vp + 4u);
        const float pz = read_f32(vp + 8u);
        if (py < min_y) min_y = py;
        if (py > max_y) max_y = py;

        const int32_t qx = round_to_i32(px * 2000.0f);
        const int32_t qy = round_to_i32(py * 2000.0f);
        const int32_t qz = round_to_i32(pz * 2000.0f);

        uint32_t slot = static_cast<uint32_t>(hash_pos_key(qx, qy, qz)) & weld_mask;
        uint32_t wid = 0u;
        for (uint32_t probe = 0; probe < weld_cap; ++probe) {
            WeldBucket& b = weld_tbl.ptr[slot];
            if (!b.used) {
                wid = weld_count++;
                b.qx = qx;
                b.qy = qy;
                b.qz = qz;
                b.weld_id = wid;
                b.used = 1u;
                welds.ptr[wid].pos = {px, py, pz};
                break;
            }
            if (b.qx == qx && b.qy == qy && b.qz == qz) {
                wid = b.weld_id;
                break;
            }
            slot = (slot + 1u) & weld_mask;
        }
        v_to_weld.ptr[v] = wid;
    }

    if (weld_count == 0u)
        return false;

    // 2. Triangle deduplication + face normal / smooth bent normal / edge dihedral accumulation.
    const uint32_t tri_cap = next_pow2(max_tris * 2u);
    const uint32_t tri_mask = tri_cap - 1u;
    const uint32_t edge_cap = next_pow2(max_tris * 4u);
    const uint32_t edge_mask = edge_cap - 1u;

    ScratchArray<TriBucket> tri_tbl;
    ScratchArray<EdgeBucket> edge_tbl;
    if (!tri_tbl.alloc(tri_cap, alloc_fn, free_fn)
        || !edge_tbl.alloc(edge_cap, alloc_fn, free_fn)) {
        return false;
    }

    auto process_edge = [&](uint32_t a, uint32_t b, Vec3 fn, Vec3 centroid) {
        const uint32_t u = a < b ? a : b;
        const uint32_t v = a < b ? b : a;
        uint32_t slot = static_cast<uint32_t>(hash_edge_key(u, v)) & edge_mask;
        for (uint32_t probe = 0; probe < edge_cap; ++probe) {
            EdgeBucket& eb = edge_tbl.ptr[slot];
            if (!eb.used) {
                eb.u = u;
                eb.v = v;
                eb.n0 = fn;
                eb.c0 = centroid;
                const Vec3 d = v_sub(welds.ptr[v].pos, welds.ptr[u].pos);
                eb.edge_len = sqrt_f(v_dot(d, d));
                eb.count = 1u;
                eb.used = 1u;
                return;
            }
            if (eb.u == u && eb.v == v) {
                if (eb.count == 1u) {
                    const float cos_ang = clamp_f(v_dot(eb.n0, fn), -1.0f, 1.0f);
                    const float ang = fast_acosf(cos_ang);
                    // Ignore smooth curvature below ~10 deg; saturate at 90 deg (pi/2).
                    const float sharp = clamp_f((ang - 0.18f) / 1.39f, 0.0f, 1.0f);
                    if (sharp > 0.0f) {
                        // Symmetrized signed bend: < 0 for convex outer edges, > 0 for concave inner creases.
                        const Vec3 sep = v_sub(centroid, eb.c0);
                        const float signed_bend = 0.5f * v_dot(v_sub(eb.n0, fn), sep);
                        if (signed_bend < -1e-6f) {
                            welds.ptr[u].convex_raw = max_f(welds.ptr[u].convex_raw, sharp);
                            welds.ptr[v].convex_raw = max_f(welds.ptr[v].convex_raw, sharp);
                            if (welds.ptr[u].convex_edges < 255u) welds.ptr[u].convex_edges++;
                            if (welds.ptr[v].convex_edges < 255u) welds.ptr[v].convex_edges++;
                        } else if (signed_bend > 1e-6f) {
                            welds.ptr[u].concave_max = max_f(welds.ptr[u].concave_max, sharp);
                            welds.ptr[v].concave_max = max_f(welds.ptr[v].concave_max, sharp);
                            welds.ptr[u].concave_sum += sharp;
                            welds.ptr[v].concave_sum += sharp;
                        }
                    }
                }
                if (eb.count < 255u)
                    eb.count++;
                return;
            }
            slot = (slot + 1u) & edge_mask;
        }
    };

    for (uint32_t t = 0; t < max_tris; ++t) {
        const uint32_t i0 = indices[t * 3u + 0u];
        const uint32_t i1 = indices[t * 3u + 1u];
        const uint32_t i2 = indices[t * 3u + 2u];
        if (i0 >= vert_count || i1 >= vert_count || i2 >= vert_count)
            continue;
        const uint32_t wa = v_to_weld.ptr[i0];
        const uint32_t wb = v_to_weld.ptr[i1];
        const uint32_t wc = v_to_weld.ptr[i2];
        if (wa == wb || wb == wc || wc == wa)
            continue;

        // Deduplicate identical directed cyclic welded triangles (handles concatenated/duplicate passes).
        uint32_t ca = wa, cb = wb, cc = wc;
        canonical_cyclic_tri(ca, cb, cc);
        uint32_t tslot = static_cast<uint32_t>(hash_tri_key(ca, cb, cc)) & tri_mask;
        bool duplicate = false;
        for (uint32_t probe = 0; probe < tri_cap; ++probe) {
            TriBucket& tb = tri_tbl.ptr[tslot];
            if (!tb.used) {
                tb.a = ca;
                tb.b = cb;
                tb.c = cc;
                tb.used = 1u;
                break;
            }
            if (tb.a == ca && tb.b == cb && tb.c == cc) {
                duplicate = true;
                break;
            }
            tslot = (tslot + 1u) & tri_mask;
        }
        if (duplicate)
            continue;

        const Vec3 pa = welds.ptr[wa].pos;
        const Vec3 pb = welds.ptr[wb].pos;
        const Vec3 pc = welds.ptr[wc].pos;
        const Vec3 cross = v_cross(v_sub(pb, pa), v_sub(pc, pa));
        const float twice_area = sqrt_f(v_dot(cross, cross));
        if (twice_area < 1e-10f)
            continue;

        const Vec3 fn = v_mul(cross, 1.0f / twice_area);
        const Vec3 centroid = v_mul(v_add(v_add(pa, pb), pc), 1.0f / 3.0f);

        // Angle-weighted smooth welded normal accumulation (Thürrner & Wüthrich):
        // invariant to quad triangulation diagonal splits across vehicle panels & corners.
        auto add_angle_weighted_nrm = [&](uint32_t w_corner, Vec3 p_corner, Vec3 p_other1, Vec3 p_other2) {
            const Vec3 d1 = v_sub(p_other1, p_corner);
            const Vec3 d2 = v_sub(p_other2, p_corner);
            const float l1 = sqrt_f(v_dot(d1, d1));
            const float l2 = sqrt_f(v_dot(d2, d2));
            if (l1 > 1e-7f && l2 > 1e-7f) {
                const float c = clamp_f(v_dot(d1, d2) / (l1 * l2), -1.0f, 1.0f);
                const float ang = fast_acosf(c);
                welds.ptr[w_corner].bent_acc = v_add(welds.ptr[w_corner].bent_acc, v_mul(fn, ang));
            }
        };
        add_angle_weighted_nrm(wa, pa, pb, pc);
        add_angle_weighted_nrm(wb, pb, pc, pa);
        add_angle_weighted_nrm(wc, pc, pa, pb);

        // Distinct face planes per welded vertex for 3-face corner detection.
        add_weld_plane(welds.ptr[wa], fn);
        add_weld_plane(welds.ptr[wb], fn);
        add_weld_plane(welds.ptr[wc], fn);

        // Edge dihedral processing.
        process_edge(wa, wb, fn, centroid);
        process_edge(wb, wc, fn, centroid);
        process_edge(wc, wa, fn, centroid);
    }

    // 3. 3-face sharp outer corners & 2-ring inward geodesic propagation (~2-10 cm past ink outlines).
    ScratchArray<float> corner3;
    ScratchArray<float> conv_a;
    ScratchArray<float> conv_b;
    ScratchArray<float> conc_prop;
    ScratchArray<Vec3> bent_unit;
    if (!corner3.alloc(weld_count, alloc_fn, free_fn)
        || !conv_a.alloc(weld_count, alloc_fn, free_fn)
        || !conv_b.alloc(weld_count, alloc_fn, free_fn)
        || !conc_prop.alloc(weld_count, alloc_fn, free_fn)
        || !bent_unit.alloc(weld_count, alloc_fn, free_fn)) {
        return false;
    }

    for (uint32_t w = 0; w < weld_count; ++w) {
        const WeldAccum& wa = welds.ptr[w];
        const float blen = sqrt_f(v_dot(wa.bent_acc, wa.bent_acc));
        if (blen > 1e-8f) {
            bent_unit.ptr[w] = v_mul(wa.bent_acc, 1.0f / blen);
        } else {
            bent_unit.ptr[w] = {0.0f, 1.0f, 0.0f};
        }

        // Only outer convex 3-face corners receive corner_3face boost (concave inside corners stay 0).
        if (wa.plane_cnt >= 3u && wa.convex_raw > 0.20f && wa.convex_raw >= wa.concave_max) {
            const float vol = compute_3face_corner_vol(wa);
            corner3.ptr[w] = clamp_f(vol * clamp_f(wa.convex_raw * 1.15f, 0.0f, 1.0f), 0.0f, 1.0f);
        }
        conv_a.ptr[w] = clamp_f(wa.convex_raw + 0.25f * corner3.ptr[w], 0.0f, 1.0f);
        conv_b.ptr[w] = conv_a.ptr[w];
        conc_prop.ptr[w] = wa.concave_max;
    }

    // Ring 1 inward propagation (attenuated by exp(-edge_len / 0.065) * 0.78) + 1-ring crevice AO bleed.
    for (uint32_t i = 0; i < edge_cap; ++i) {
        const EdgeBucket& eb = edge_tbl.ptr[i];
        if (!eb.used)
            continue;
        const float atten = fast_exp_neg(-eb.edge_len / 0.065f) * 0.78f;
        const float cu = conv_a.ptr[eb.u] * atten;
        const float cv = conv_a.ptr[eb.v] * atten;
        if (cv > conv_b.ptr[eb.u]) conv_b.ptr[eb.u] = cv;
        if (cu > conv_b.ptr[eb.v]) conv_b.ptr[eb.v] = cu;

        const float ao_atten = fast_exp_neg(-eb.edge_len / 0.080f) * 0.50f;
        const float au = welds.ptr[eb.u].concave_max * ao_atten;
        const float av = welds.ptr[eb.v].concave_max * ao_atten;
        if (av > conc_prop.ptr[eb.u]) conc_prop.ptr[eb.u] = av;
        if (au > conc_prop.ptr[eb.v]) conc_prop.ptr[eb.v] = au;
    }

    // Ring 2 inward propagation (attenuated by exp(-edge_len / 0.065) * 0.62).
    for (uint32_t w = 0; w < weld_count; ++w)
        conv_a.ptr[w] = conv_b.ptr[w];
    for (uint32_t i = 0; i < edge_cap; ++i) {
        const EdgeBucket& eb = edge_tbl.ptr[i];
        if (!eb.used)
            continue;
        const float atten = fast_exp_neg(-eb.edge_len / 0.065f) * 0.62f;
        const float cu = conv_b.ptr[eb.u] * atten;
        const float cv = conv_b.ptr[eb.v] * atten;
        if (cv > conv_a.ptr[eb.u]) conv_a.ptr[eb.u] = cv;
        if (cu > conv_a.ptr[eb.v]) conv_a.ptr[eb.v] = cu;
    }

    // 4. Pack per-vertex GeoVert8 stream (8 B/vert).
    const float height_span = max_f(max_y - min_y, 1e-4f);
    const float inv_height_span = 1.0f / height_span;

    for (uint32_t v = 0; v < vert_count; ++v) {
        const uint8_t* vp = verts_raw + static_cast<size_t>(v) * 28u;
        const float py = read_f32(vp + 4u);
        const Vec3 orig_n = {read_f32(vp + 12u), read_f32(vp + 16u), read_f32(vp + 20u)};

        const uint32_t w = v_to_weld.ptr[v];
        const WeldAccum& wa = welds.ptr[w];
        Vec3 bn = bent_unit.ptr[w];
        if (v_dot(wa.bent_acc, wa.bent_acc) <= 1e-12f) {
            const float onl = sqrt_f(v_dot(orig_n, orig_n));
            if (onl > 1e-6f)
                bn = v_mul(orig_n, 1.0f / onl);
        }

        const float h_norm = clamp_f((py - min_y) * inv_height_span, 0.0f, 1.0f);

        // Cavity AO: concave dihedral crease + welded normal divergence + low underbody rest occlusion.
        const float occ_crease = clamp_f(0.45f * conc_prop.ptr[w] + 0.15f * min_f(wa.concave_sum, 2.0f),
                                         0.0f, 0.60f);
        const float down_occ = clamp_f(-bn.y, 0.0f, 1.0f) * (1.0f - h_norm * 0.75f) * 0.22f;
        float div_occ = 0.0f;
        if (conc_prop.ptr[w] > 0.05f) {
            const float onl = sqrt_f(v_dot(orig_n, orig_n));
            if (onl > 1e-6f) {
                const float nd = clamp_f(v_dot(v_mul(orig_n, 1.0f / onl), bn), -1.0f, 1.0f);
                div_occ = clamp_f(1.0f - nd, 0.0f, 1.0f) * 0.18f;
            }
        }
        const float ao = clamp_f(1.0f - (occ_crease + down_occ + div_occ), 0.35f, 1.0f);

        GeoVert8& dst = out_verts[v];
        dst.convexity_inward = quantize_u8(conv_a.ptr[w]);
        dst.cavity_ao = quantize_u8(ao);
        dst.local_height = quantize_u8(h_norm);
        dst.corner_3face = quantize_u8(corner3.ptr[w]);
        dst.bent_nx = quantize_s8(bn.x);
        dst.bent_ny = quantize_s8(bn.y);
        dst.bent_nz = quantize_s8(bn.z);
        dst.has_geo = 127;
    }

    return true;
}

} // namespace dt_heavy
