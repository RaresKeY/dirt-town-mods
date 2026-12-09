#pragma once
/* Clean-room freestanding on-the-fly CPU Geometry Analyzer (Pass A) for Dirt Town Heavy Shaders.
 *
 * Computes per-vertex geometric metadata (GeoVert8, 8 B/vert) for every uploaded mesh VB+IB:
 *   1. Quantized spatial welding (0.5 mm grid) across hard-edge split vertices
 *   2. Triangle deduplication (cyclic winding) & side-separated half-edge manifold welding
 *   3. Undirected welded edge dihedral analysis: signed convex outer ridges vs concave creases
 *   4. Distinct face-plane tracking per welded vertex -> 3-face sharp outer corner boost
 *   5. 2-ring inward geodesic propagation (~2-10 cm past ink outlines via exp(-edge_len / 0.065))
 *      iterating a compact active-edge list (zero O(edge_cap) empty-slot scans!)
 *   6. Crevice cavity AO combining concave dihedral, 1-ring crevice bleed, normal divergence & underbody occlusion
 *   7. Normalized rest-pose local height (0 = mesh bottom, 255 = mesh top)
 *
 * Performance & Memory:
 *   - GeoBakeScratch: persistent reusable scratch arena with generation-stamped hash tables
 *     (eliminates ~396 VirtualAlloc/VirtualFree syscalls and ~90 MB/mesh redundant zeroing)
 *   - GeoBakeCache: bounded content-hash (FNV-1a 64-bit) CPU cache (64 entries / 48 MiB)
 *     deduplicating identical meshes and surviving Main Menu -> World reloads at 0 ms bake cost.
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
    const float y = x * 1.4426950408889634f;
    const int32_t k = static_cast<int32_t>(-y);
    const float f = y + static_cast<float>(k);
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

inline size_t align16(size_t n) {
    return (n + 15u) & ~static_cast<size_t>(15u);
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
    size_t i = 0;
    const size_t n8 = n & ~static_cast<size_t>(7u);
    for (; i < n8; i += 8u) {
        const uint64_t z = 0u;
        __builtin_memcpy(b + i, &z, 8u);
    }
    for (; i < n; ++i)
        b[i] = 0u;
}

inline void copy_mem(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    const size_t n8 = n & ~static_cast<size_t>(7u);
    for (; i < n8; i += 8u) {
        uint64_t v = 0u;
        __builtin_memcpy(&v, s + i, 8u);
        __builtin_memcpy(d + i, &v, 8u);
    }
    for (; i < n; ++i)
        d[i] = s[i];
}

struct WeldBucket {
    int32_t qx, qy, qz;
    uint32_t weld_id;
    uint32_t gen;
};

struct TriBucket {
    uint32_t a, b, c;
    uint32_t ia, ib, ic;
    uint32_t gen;
};

struct CompactTri {
    uint32_t i0, i1, i2;
    uint32_t w0, w1, w2;
    Vec3 fn;
    Vec3 centroid;
};

struct HeSlot {
    uint32_t u, v;
    uint32_t head; // 1-based index into HeNode array; 0 = empty
    uint32_t gen;
};

struct HeNode {
    uint32_t tid;
    uint32_t w_opp;
    uint32_t ia; // original vertex at u
    uint32_t ib; // original vertex at v
    uint32_t next;
};

struct EdgeBucket {
    uint32_t u, v;
    uint32_t tid_flag; // low 31 bits = first triangle id; bit 31 set once >= 2 faces share this edge
    uint32_t gen;
};
static_assert(sizeof(EdgeBucket) == 16);

struct ActiveEdge {
    uint32_t u, v;
    float atten_c;  // exp(-edge_len / 0.065)
    float atten_ao; // exp(-edge_len / 0.080) * 0.50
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

inline uint32_t uf_find(uint32_t* parent, uint32_t x) {
    while (parent[x] != x) {
        parent[x] = parent[parent[x]];
        x = parent[x];
    }
    return x;
}

inline void uf_union(uint32_t* parent, uint32_t a, uint32_t b) {
    const uint32_t ra = uf_find(parent, a);
    const uint32_t rb = uf_find(parent, b);
    if (ra != rb)
        parent[rb] = ra;
}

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

struct ReusableBuf {
    void* ptr = nullptr;
    size_t cap_bytes = 0u;

    void release(GeoFreeFn free_fn) {
        if (ptr && free_fn)
            free_fn(ptr);
        ptr = nullptr;
        cap_bytes = 0u;
    }

    bool ensure(size_t need_bytes, bool zero_on_alloc, bool alloc_returns_zeroed,
                GeoAllocFn alloc_fn, GeoFreeFn free_fn) {
        if (need_bytes == 0u)
            return false;
        if (ptr && cap_bytes >= need_bytes)
            return true;
        if (!alloc_fn || !free_fn)
            return false;
        void* next = alloc_fn(need_bytes);
        if (!next)
            return false;
        if (zero_on_alloc && !alloc_returns_zeroed)
            zero_mem(next, need_bytes);
        if (ptr)
            free_fn(ptr);
        ptr = next;
        cap_bytes = need_bytes;
        return true;
    }
};

} // namespace geo_detail

// Persistent reusable scratch arena across mesh bakes; call release(free_fn) on DestroyGPUDevice.
struct GeoBakeScratch {
    geo_detail::ReusableBuf weld_tbl;
    geo_detail::ReusableBuf tri_tbl;
    geo_detail::ReusableBuf he_slots;
    geo_detail::ReusableBuf edge_tbl;
    geo_detail::ReusableBuf work_buf; // overlapping Phase 1+2 and Phase 3+4 scratch
    uint32_t gen = 0u;
    bool alloc_returns_zeroed = false; // true for Windows VirtualAlloc, false for malloc

    void release(GeoFreeFn free_fn) {
        weld_tbl.release(free_fn);
        tri_tbl.release(free_fn);
        he_slots.release(free_fn);
        edge_tbl.release(free_fn);
        work_buf.release(free_fn);
        gen = 0u;
    }
};

// Fast 2-lane 64-bit word-strided FNV-1a content hash for GeoBakeCache keying.
inline uint64_t geo_content_hash64(const void* data, size_t bytes, uint64_t seed = 14695981039346656037ull) {
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h0 = seed ^ (static_cast<uint64_t>(bytes) * 0x9E3779B185EBCA87ull);
    uint64_t h1 = (seed ^ 0xA0761D6478BD642Full) + static_cast<uint64_t>(bytes);
    size_t i = 0u;
    const size_t n16 = bytes & ~static_cast<size_t>(15u);
    for (; i < n16; i += 16u) {
        uint64_t w0 = 0u, w1 = 0u;
        __builtin_memcpy(&w0, p + i, 8u);
        __builtin_memcpy(&w1, p + i + 8u, 8u);
        h0 = (h0 ^ w0) * 1099511628211ull;
        h1 = (h1 ^ w1) * 1099511628211ull;
    }
    uint64_t h = h0 ^ (h1 * 0x9E3779B185EBCA87ull);
    for (; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    return h;
}

// Bounded LRU CPU cache for baked GeoVert8 buffers across duplicate meshes & Menu -> World reloads.
struct GeoBakeCache {
    static constexpr uint32_t kMaxEntries = 64u;
    static constexpr size_t kMaxTotalBytes = 48u * 1024u * 1024u; // 48 MiB cap

    struct Entry {
        uint64_t vb_hash;
        uint64_t ib_hash;
        uint32_t vert_count;
        uint32_t idx_count;
        uint32_t geo_bytes;
        uint32_t last_tick;
        GeoVert8* data;
    };

    Entry entries[kMaxEntries]{};
    uint32_t count = 0u;
    uint32_t clock = 0u;
    size_t total_bytes = 0u;

    void clear(GeoFreeFn free_fn) {
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            if (entries[i].data && free_fn)
                free_fn(entries[i].data);
            entries[i] = {};
        }
        count = 0u;
        clock = 0u;
        total_bytes = 0u;
    }

    const GeoVert8* lookup(uint64_t vb_hash, uint64_t ib_hash,
                           uint32_t vert_count, uint32_t idx_count) {
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            Entry& e = entries[i];
            if (e.data && e.vb_hash == vb_hash && e.ib_hash == ib_hash
                && e.vert_count == vert_count && e.idx_count == idx_count) {
                e.last_tick = ++clock;
                return e.data;
            }
        }
        return nullptr;
    }

    // Takes ownership of a copy allocated via alloc_fn (caller retains ownership of src_data).
    bool insert_copy(uint64_t vb_hash, uint64_t ib_hash,
                     uint32_t vert_count, uint32_t idx_count,
                     const GeoVert8* src_data, uint32_t geo_bytes,
                     GeoAllocFn alloc_fn, GeoFreeFn free_fn) {
        if (!src_data || geo_bytes == 0u || geo_bytes > kMaxTotalBytes || !alloc_fn || !free_fn)
            return false;
        if (lookup(vb_hash, ib_hash, vert_count, idx_count) != nullptr)
            return true;

        // Evict LRU entries until both entry-count and byte-budget caps have room.
        while (count >= kMaxEntries || (total_bytes + geo_bytes > kMaxTotalBytes && count > 0u)) {
            uint32_t victim = kMaxEntries;
            uint32_t oldest = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < kMaxEntries; ++i) {
                if (entries[i].data && entries[i].last_tick <= oldest) {
                    oldest = entries[i].last_tick;
                    victim = i;
                }
            }
            if (victim >= kMaxEntries)
                break;
            free_fn(entries[victim].data);
            total_bytes -= entries[victim].geo_bytes;
            entries[victim] = {};
            --count;
        }

        uint32_t slot = kMaxEntries;
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            if (!entries[i].data) {
                slot = i;
                break;
            }
        }
        if (slot >= kMaxEntries)
            return false;

        auto* copy = static_cast<GeoVert8*>(alloc_fn(geo_bytes));
        if (!copy)
            return false;
        geo_detail::copy_mem(copy, src_data, geo_bytes);
        entries[slot] = {vb_hash, ib_hash, vert_count, idx_count, geo_bytes, ++clock, copy};
        ++count;
        total_bytes += geo_bytes;
        return true;
    }
};

inline bool bake_mesh_geometry(const uint8_t* verts_raw, uint32_t vert_count,
                               const uint32_t* indices, uint32_t idx_count,
                               GeoVert8* out_verts,
                               GeoAllocFn alloc_fn, GeoFreeFn free_fn,
                               GeoBakeScratch* external_scratch) {
    using namespace geo_detail;

    if (!verts_raw || !indices || !out_verts || !alloc_fn || !free_fn)
        return false;
    if (vert_count == 0u || vert_count > 524288u || idx_count < 3u)
        return false;

    GeoBakeScratch local_scratch{};
    GeoBakeScratch* sc = external_scratch ? external_scratch : &local_scratch;
    struct LocalGuard {
        GeoBakeScratch* owned;
        GeoFreeFn fn;
        ~LocalGuard() {
            if (owned)
                owned->release(fn);
        }
    } local_guard{external_scratch ? nullptr : &local_scratch, free_fn};

    const uint32_t raw_tris = idx_count / 3u;
    const uint32_t max_tris = raw_tris > 524288u ? 524288u : raw_tris;

    // Advance generation counter for O(1) zero-cost hash table invalidation across bakes.
    uint32_t cur_gen = ++sc->gen;
    if (cur_gen == 0u) {
        if (sc->weld_tbl.ptr) zero_mem(sc->weld_tbl.ptr, sc->weld_tbl.cap_bytes);
        if (sc->tri_tbl.ptr)  zero_mem(sc->tri_tbl.ptr,  sc->tri_tbl.cap_bytes);
        if (sc->he_slots.ptr) zero_mem(sc->he_slots.ptr, sc->he_slots.cap_bytes);
        if (sc->edge_tbl.ptr) zero_mem(sc->edge_tbl.ptr, sc->edge_tbl.cap_bytes);
        cur_gen = ++sc->gen;
    }

    const uint32_t weld_cap = next_pow2(vert_count * 2u);
    const uint32_t weld_mask = weld_cap - 1u;
    const uint32_t tri_cap = next_pow2(max_tris * 2u);
    const uint32_t tri_mask = tri_cap - 1u;
    const uint32_t he_cap = next_pow2(max_tris * 4u);
    const uint32_t he_mask = he_cap - 1u;
    const uint32_t edge_cap = next_pow2(max_tris * 4u);
    const uint32_t edge_mask = edge_cap - 1u;
    const uint32_t max_he_nodes = max_tris * 3u + 1u;
    const uint32_t max_active_edges = max_tris * 3u;

    // Compute overlapping Phase 1+2 and Phase 3+4 work_buf footprint.
    const size_t off_v_to_weld  = 0u;
    const size_t off_valid_tris = align16(off_v_to_weld + static_cast<size_t>(vert_count) * sizeof(uint32_t));
    const size_t base_shared    = align16(off_valid_tris + static_cast<size_t>(max_tris) * sizeof(CompactTri));

    // Phase 1+2 slice
    const size_t off_v_to_pos   = base_shared;
    const size_t off_pos_coords = align16(off_v_to_pos   + static_cast<size_t>(vert_count) * sizeof(uint32_t));
    const size_t off_he_nodes   = align16(off_pos_coords + static_cast<size_t>(vert_count) * sizeof(Vec3));
    const size_t off_v_parent   = align16(off_he_nodes   + static_cast<size_t>(max_he_nodes) * sizeof(HeNode));
    const size_t off_root_to_sw = align16(off_v_parent   + static_cast<size_t>(vert_count) * sizeof(uint32_t));
    const size_t phase12_bytes  = align16(off_root_to_sw + static_cast<size_t>(vert_count) * sizeof(uint32_t));

    // Phase 3+4 upper-bound slice (weld_count <= vert_count)
    const size_t off_welds_max  = base_shared;
    const size_t off_aedges_max = align16(off_welds_max  + static_cast<size_t>(vert_count) * sizeof(WeldAccum));
    const size_t off_c3_max     = align16(off_aedges_max + static_cast<size_t>(max_active_edges) * sizeof(ActiveEdge));
    const size_t off_ca_max     = align16(off_c3_max     + static_cast<size_t>(vert_count) * sizeof(float));
    const size_t off_cb_max     = align16(off_ca_max     + static_cast<size_t>(vert_count) * sizeof(float));
    const size_t off_cp_max     = align16(off_cb_max     + static_cast<size_t>(vert_count) * sizeof(float));
    const size_t off_bu_max     = align16(off_cp_max     + static_cast<size_t>(vert_count) * sizeof(float));
    const size_t phase34_bytes  = align16(off_bu_max     + static_cast<size_t>(vert_count) * sizeof(Vec3));
    const size_t need_work      = phase12_bytes > phase34_bytes ? phase12_bytes : phase34_bytes;

    const bool z_alloc = sc->alloc_returns_zeroed;
    if (!sc->work_buf.ensure(need_work, false, z_alloc, alloc_fn, free_fn)
        || !sc->weld_tbl.ensure(static_cast<size_t>(weld_cap) * sizeof(WeldBucket), true, z_alloc, alloc_fn, free_fn)
        || !sc->tri_tbl.ensure(static_cast<size_t>(tri_cap) * sizeof(TriBucket), true, z_alloc, alloc_fn, free_fn)
        || !sc->he_slots.ensure(static_cast<size_t>(he_cap) * sizeof(HeSlot), true, z_alloc, alloc_fn, free_fn)
        || !sc->edge_tbl.ensure(static_cast<size_t>(edge_cap) * sizeof(EdgeBucket), true, z_alloc, alloc_fn, free_fn)) {
        return false;
    }

    auto* work = static_cast<uint8_t*>(sc->work_buf.ptr);
    auto* v_to_weld  = reinterpret_cast<uint32_t*>(work + off_v_to_weld);
    auto* valid_tris = reinterpret_cast<CompactTri*>(work + off_valid_tris);
    auto* weld_tbl   = static_cast<WeldBucket*>(sc->weld_tbl.ptr);
    auto* tri_tbl    = static_cast<TriBucket*>(sc->tri_tbl.ptr);
    auto* he_slots   = static_cast<HeSlot*>(sc->he_slots.ptr);
    auto* edge_tbl   = static_cast<EdgeBucket*>(sc->edge_tbl.ptr);

    uint32_t valid_tri_count = 0u;
    uint32_t weld_count = 0u;
    float min_y = 1e30f;
    float max_y = -1e30f;

    // 1. Spatial 0.5 mm vertex welding + 2. Side-separated half-edge manifold welding.
    {
        auto* v_to_pos   = reinterpret_cast<uint32_t*>(work + off_v_to_pos);
        auto* pos_coords = reinterpret_cast<Vec3*>(work + off_pos_coords);
        auto* he_nodes   = reinterpret_cast<HeNode*>(work + off_he_nodes);
        auto* v_parent   = reinterpret_cast<uint32_t*>(work + off_v_parent);
        auto* root_to_sw = reinterpret_cast<uint32_t*>(work + off_root_to_sw);

        uint32_t pos_weld_count = 0u;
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
                WeldBucket& b = weld_tbl[slot];
                if (b.gen != cur_gen) {
                    wid = pos_weld_count++;
                    b.qx = qx;
                    b.qy = qy;
                    b.qz = qz;
                    b.weld_id = wid;
                    b.gen = cur_gen;
                    pos_coords[wid] = {px, py, pz};
                    break;
                }
                if (b.qx == qx && b.qy == qy && b.qz == qz) {
                    wid = b.weld_id;
                    break;
                }
                slot = (slot + 1u) & weld_mask;
            }
            v_to_pos[v] = wid;
            v_parent[v] = v;
        }

        if (pos_weld_count == 0u)
            return false;

        uint32_t he_node_next = 1u; // 1-based; 0 = null
        auto insert_he = [&](uint32_t u, uint32_t v, uint32_t tid, uint32_t w_opp, uint32_t ia, uint32_t ib) {
            if (he_node_next > max_tris * 3u)
                return;
            uint32_t slot = static_cast<uint32_t>(hash_edge_key(u, v)) & he_mask;
            for (uint32_t probe = 0; probe < he_cap; ++probe) {
                HeSlot& hs = he_slots[slot];
                if (hs.gen != cur_gen) {
                    hs.u = u;
                    hs.v = v;
                    hs.gen = cur_gen;
                    const uint32_t ni = he_node_next++;
                    he_nodes[ni] = {tid, w_opp, ia, ib, 0u};
                    hs.head = ni;
                    return;
                }
                if (hs.u == u && hs.v == v) {
                    const uint32_t ni = he_node_next++;
                    he_nodes[ni] = {tid, w_opp, ia, ib, hs.head};
                    hs.head = ni;
                    return;
                }
                slot = (slot + 1u) & he_mask;
            }
        };

        auto find_he_head = [&](uint32_t u, uint32_t v) -> uint32_t {
            uint32_t slot = static_cast<uint32_t>(hash_edge_key(u, v)) & he_mask;
            for (uint32_t probe = 0; probe < he_cap; ++probe) {
                const HeSlot& hs = he_slots[slot];
                if (hs.gen != cur_gen)
                    return 0u;
                if (hs.u == u && hs.v == v)
                    return hs.head;
                slot = (slot + 1u) & he_mask;
            }
            return 0u;
        };

        for (uint32_t t = 0; t < max_tris; ++t) {
            const uint32_t i0 = indices[t * 3u + 0u];
            const uint32_t i1 = indices[t * 3u + 1u];
            const uint32_t i2 = indices[t * 3u + 2u];
            if (i0 >= vert_count || i1 >= vert_count || i2 >= vert_count)
                continue;
            const uint32_t wa = v_to_pos[i0];
            const uint32_t wb = v_to_pos[i1];
            const uint32_t wc = v_to_pos[i2];
            if (wa == wb || wb == wc || wc == wa)
                continue;

            // Canonical cyclic rotation keeping (ia, ib, ic) aligned with (ca, cb, cc).
            uint32_t ca = wa, cb = wb, cc = wc;
            uint32_t ia = i0, ib = i1, ic = i2;
            if (cb < ca && cb < cc) {
                const uint32_t tw = ca; ca = cb; cb = cc; cc = tw;
                const uint32_t ti = ia; ia = ib; ib = ic; ic = ti;
            } else if (cc < ca && cc < cb) {
                const uint32_t tw = cc; cc = cb; cb = ca; ca = tw;
                const uint32_t ti = ic; ic = ib; ib = ia; ia = ti;
            }

            uint32_t tslot = static_cast<uint32_t>(hash_tri_key(ca, cb, cc)) & tri_mask;
            bool duplicate = false;
            for (uint32_t probe = 0; probe < tri_cap; ++probe) {
                TriBucket& tb = tri_tbl[tslot];
                if (tb.gen != cur_gen) {
                    tb.a = ca; tb.b = cb; tb.c = cc;
                    tb.ia = ia; tb.ib = ib; tb.ic = ic;
                    tb.gen = cur_gen;
                    break;
                }
                if (tb.a == ca && tb.b == cb && tb.c == cc) {
                    uf_union(v_parent, ia, tb.ia);
                    uf_union(v_parent, ib, tb.ib);
                    uf_union(v_parent, ic, tb.ic);
                    duplicate = true;
                    break;
                }
                tslot = (tslot + 1u) & tri_mask;
            }
            if (duplicate)
                continue;

            const Vec3 pa = pos_coords[wa];
            const Vec3 pb = pos_coords[wb];
            const Vec3 pc = pos_coords[wc];
            const Vec3 cr = v_cross(v_sub(pb, pa), v_sub(pc, pa));
            const float twice_area = sqrt_f(v_dot(cr, cr));
            if (twice_area < 1e-10f)
                continue;

            const Vec3 fn = v_mul(cr, 1.0f / twice_area);
            const Vec3 centroid = v_mul(v_add(v_add(pa, pb), pc), 1.0f / 3.0f);
            const uint32_t tid = valid_tri_count++;
            valid_tris[tid] = {i0, i1, i2, wa, wb, wc, fn, centroid};
            insert_he(wa, wb, tid, wc, i0, i1);
            insert_he(wb, wc, tid, wa, i1, i2);
            insert_he(wc, wa, tid, wb, i2, i0);
        }

        // Pair same-side adjacent triangles across opposite directed half-edges.
        auto pair_half_edge = [&](uint32_t u, uint32_t v, uint32_t w_opp, uint32_t ia, uint32_t ib, Vec3 fn_a) {
            uint32_t ni = find_he_head(v, u);
            if (ni == 0u)
                return;
            uint32_t cand_count = 0u;
            float best_dot = -2.0f;
            uint32_t best_ja = 0u, best_jb = 0u;
            while (ni != 0u) {
                const HeNode& hn = he_nodes[ni];
                if (hn.w_opp != w_opp) {
                    const float d = v_dot(fn_a, valid_tris[hn.tid].fn);
                    if (d > -0.92f) {
                        ++cand_count;
                        if (d > best_dot) {
                            best_dot = d;
                            best_ja = hn.ib;
                            best_jb = hn.ia;
                        }
                    }
                }
                ni = hn.next;
            }
            if (cand_count == 1u || (cand_count > 1u && best_dot > 0.50f)) {
                uf_union(v_parent, ia, best_ja);
                uf_union(v_parent, ib, best_jb);
            }
        };

        for (uint32_t tid = 0; tid < valid_tri_count; ++tid) {
            const CompactTri& ct = valid_tris[tid];
            pair_half_edge(ct.w0, ct.w1, ct.w2, ct.i0, ct.i1, ct.fn);
            pair_half_edge(ct.w1, ct.w2, ct.w0, ct.i1, ct.i2, ct.fn);
            pair_half_edge(ct.w2, ct.w0, ct.w1, ct.i2, ct.i0, ct.fn);
        }

        zero_mem(root_to_sw, static_cast<size_t>(vert_count) * sizeof(uint32_t));
        for (uint32_t v = 0; v < vert_count; ++v) {
            const uint32_t r = uf_find(v_parent, v);
            if (root_to_sw[r] == 0u)
                root_to_sw[r] = ++weld_count;
            v_to_weld[v] = root_to_sw[r] - 1u;
        }
    }

    if (weld_count == 0u)
        return false;

    // 3. Accumulate angle-weighted bent normals, distinct face planes & edge dihedrals per side-separated weld.
    const size_t off_welds  = base_shared;
    const size_t off_aedges = align16(off_welds  + static_cast<size_t>(weld_count) * sizeof(WeldAccum));
    const size_t off_c3     = align16(off_aedges + static_cast<size_t>(max_active_edges) * sizeof(ActiveEdge));
    const size_t off_ca     = align16(off_c3     + static_cast<size_t>(weld_count) * sizeof(float));
    const size_t off_cb     = align16(off_ca     + static_cast<size_t>(weld_count) * sizeof(float));
    const size_t off_cp     = align16(off_cb     + static_cast<size_t>(weld_count) * sizeof(float));
    const size_t off_bu     = align16(off_cp     + static_cast<size_t>(weld_count) * sizeof(float));

    auto* welds        = reinterpret_cast<WeldAccum*>(work + off_welds);
    auto* active_edges = reinterpret_cast<ActiveEdge*>(work + off_aedges);
    auto* corner3      = reinterpret_cast<float*>(work + off_c3);
    auto* conv_a       = reinterpret_cast<float*>(work + off_ca);
    auto* conv_b       = reinterpret_cast<float*>(work + off_cb);
    auto* conc_prop    = reinterpret_cast<float*>(work + off_cp);
    auto* bent_unit    = reinterpret_cast<Vec3*>(work + off_bu);

    zero_mem(welds, static_cast<size_t>(weld_count) * sizeof(WeldAccum));

    for (uint32_t v = 0; v < vert_count; ++v) {
        const uint8_t* vp = verts_raw + static_cast<size_t>(v) * 28u;
        const uint32_t sw = v_to_weld[v];
        welds[sw].pos = {read_f32(vp + 0u), read_f32(vp + 4u), read_f32(vp + 8u)};
    }

    uint32_t active_edge_count = 0u;
    auto process_edge = [&](uint32_t a, uint32_t b, uint32_t tid, Vec3 fn, Vec3 centroid) {
        const uint32_t u = a < b ? a : b;
        const uint32_t v = a < b ? b : a;
        uint32_t slot = static_cast<uint32_t>(hash_edge_key(u, v)) & edge_mask;
        for (uint32_t probe = 0; probe < edge_cap; ++probe) {
            EdgeBucket& eb = edge_tbl[slot];
            if (eb.gen != cur_gen) {
                eb.u = u;
                eb.v = v;
                eb.tid_flag = tid;
                eb.gen = cur_gen;
                if (active_edge_count < max_active_edges) {
                    const Vec3 d = v_sub(welds[v].pos, welds[u].pos);
                    const float edge_len = sqrt_f(v_dot(d, d));
                    active_edges[active_edge_count++] = {
                        u, v,
                        fast_exp_neg(-edge_len / 0.065f),
                        fast_exp_neg(-edge_len / 0.080f) * 0.50f,
                    };
                }
                return;
            }
            if (eb.u == u && eb.v == v) {
                if ((eb.tid_flag & 0x80000000u) == 0u) {
                    const CompactTri& t0 = valid_tris[eb.tid_flag];
                    eb.tid_flag |= 0x80000000u;
                    const float cos_ang = clamp_f(v_dot(t0.fn, fn), -1.0f, 1.0f);
                    const float ang = fast_acosf(cos_ang);
                    const float sharp = clamp_f((ang - 0.18f) / 1.39f, 0.0f, 1.0f);
                    if (sharp > 0.0f) {
                        const Vec3 sep = v_sub(centroid, t0.centroid);
                        const float signed_bend = 0.5f * v_dot(v_sub(t0.fn, fn), sep);
                        if (signed_bend < -1e-6f) {
                            welds[u].convex_raw = max_f(welds[u].convex_raw, sharp);
                            welds[v].convex_raw = max_f(welds[v].convex_raw, sharp);
                            if (welds[u].convex_edges < 255u) welds[u].convex_edges++;
                            if (welds[v].convex_edges < 255u) welds[v].convex_edges++;
                        } else if (signed_bend > 1e-6f) {
                            welds[u].concave_max = max_f(welds[u].concave_max, sharp);
                            welds[v].concave_max = max_f(welds[v].concave_max, sharp);
                            welds[u].concave_sum += sharp;
                            welds[v].concave_sum += sharp;
                        }
                    }
                }
                return;
            }
            slot = (slot + 1u) & edge_mask;
        }
    };

    for (uint32_t tid = 0; tid < valid_tri_count; ++tid) {
        const CompactTri& ct = valid_tris[tid];
        const uint32_t sa = v_to_weld[ct.i0];
        const uint32_t sb = v_to_weld[ct.i1];
        const uint32_t sc_w = v_to_weld[ct.i2];
        if (sa == sb || sb == sc_w || sc_w == sa)
            continue;

        const Vec3 pa = welds[sa].pos;
        const Vec3 pb = welds[sb].pos;
        const Vec3 pc = welds[sc_w].pos;

        // Compute the 3 triangle edge lengths once (3 sqrtss instead of 6).
        const Vec3 e01 = v_sub(pb, pa);
        const Vec3 e12 = v_sub(pc, pb);
        const Vec3 e20 = v_sub(pa, pc);
        const float l01 = sqrt_f(v_dot(e01, e01));
        const float l12 = sqrt_f(v_dot(e12, e12));
        const float l20 = sqrt_f(v_dot(e20, e20));

        if (l01 > 1e-7f && l20 > 1e-7f) {
            const float c = clamp_f(-v_dot(e01, e20) / (l01 * l20), -1.0f, 1.0f);
            welds[sa].bent_acc = v_add(welds[sa].bent_acc, v_mul(ct.fn, fast_acosf(c)));
        }
        if (l12 > 1e-7f && l01 > 1e-7f) {
            const float c = clamp_f(-v_dot(e12, e01) / (l12 * l01), -1.0f, 1.0f);
            welds[sb].bent_acc = v_add(welds[sb].bent_acc, v_mul(ct.fn, fast_acosf(c)));
        }
        if (l20 > 1e-7f && l12 > 1e-7f) {
            const float c = clamp_f(-v_dot(e20, e12) / (l20 * l12), -1.0f, 1.0f);
            welds[sc_w].bent_acc = v_add(welds[sc_w].bent_acc, v_mul(ct.fn, fast_acosf(c)));
        }

        add_weld_plane(welds[sa], ct.fn);
        add_weld_plane(welds[sb], ct.fn);
        add_weld_plane(welds[sc_w], ct.fn);

        process_edge(sa, sb, tid, ct.fn, ct.centroid);
        process_edge(sb, sc_w, tid, ct.fn, ct.centroid);
        process_edge(sc_w, sa, tid, ct.fn, ct.centroid);
    }

    // 4. 3-face sharp outer corners & 2-ring inward geodesic propagation over compact active_edges[].
    for (uint32_t w = 0; w < weld_count; ++w) {
        const WeldAccum& wa = welds[w];
        const float blen = sqrt_f(v_dot(wa.bent_acc, wa.bent_acc));
        if (blen > 1e-8f) {
            bent_unit[w] = v_mul(wa.bent_acc, 1.0f / blen);
        } else {
            bent_unit[w] = {0.0f, 1.0f, 0.0f};
        }

        float c3 = 0.0f;
        if (wa.plane_cnt >= 3u && wa.convex_raw > 0.20f && wa.convex_raw >= wa.concave_max) {
            const float vol = compute_3face_corner_vol(wa);
            c3 = clamp_f(vol * clamp_f(wa.convex_raw * 1.15f, 0.0f, 1.0f), 0.0f, 1.0f);
        }
        corner3[w] = c3;
        conv_a[w] = clamp_f(wa.convex_raw + 0.25f * c3, 0.0f, 1.0f);
        conv_b[w] = conv_a[w];
        conc_prop[w] = wa.concave_max;
    }

    // Ring 1 inward propagation + 1-ring crevice AO bleed (compact active_edges[] only!).
    for (uint32_t i = 0; i < active_edge_count; ++i) {
        const ActiveEdge& ae = active_edges[i];
        const float atten = ae.atten_c * 0.78f;
        const float cu = conv_a[ae.u] * atten;
        const float cv = conv_a[ae.v] * atten;
        if (cv > conv_b[ae.u]) conv_b[ae.u] = cv;
        if (cu > conv_b[ae.v]) conv_b[ae.v] = cu;

        const float au = welds[ae.u].concave_max * ae.atten_ao;
        const float av = welds[ae.v].concave_max * ae.atten_ao;
        if (av > conc_prop[ae.u]) conc_prop[ae.u] = av;
        if (au > conc_prop[ae.v]) conc_prop[ae.v] = au;
    }

    // Ring 2 inward propagation.
    copy_mem(conv_a, conv_b, static_cast<size_t>(weld_count) * sizeof(float));
    for (uint32_t i = 0; i < active_edge_count; ++i) {
        const ActiveEdge& ae = active_edges[i];
        const float atten = ae.atten_c * 0.62f;
        const float cu = conv_b[ae.u] * atten;
        const float cv = conv_b[ae.v] * atten;
        if (cv > conv_a[ae.u]) conv_a[ae.u] = cv;
        if (cu > conv_a[ae.v]) conv_a[ae.v] = cu;
    }

    // 5. Pack per-vertex GeoVert8 stream (8 B/vert) with front-hemisphere bent-normal safety guard.
    const float height_span = max_f(max_y - min_y, 1e-4f);
    const float inv_height_span = 1.0f / height_span;

    for (uint32_t v = 0; v < vert_count; ++v) {
        const uint8_t* vp = verts_raw + static_cast<size_t>(v) * 28u;
        const float py = read_f32(vp + 4u);
        const Vec3 orig_n = {read_f32(vp + 12u), read_f32(vp + 16u), read_f32(vp + 20u)};
        const float onl = sqrt_f(v_dot(orig_n, orig_n));
        const bool has_orig_n = onl > 1e-6f;
        const Vec3 on = has_orig_n ? v_mul(orig_n, 1.0f / onl) : Vec3{0.0f, 1.0f, 0.0f};

        const uint32_t w = v_to_weld[v];
        const WeldAccum& wa = welds[w];
        Vec3 bn = bent_unit[w];
        if (v_dot(wa.bent_acc, wa.bent_acc) <= 1e-12f && has_orig_n) {
            bn = on;
        } else if (has_orig_n) {
            const float d = v_dot(on, bn);
            if (d <= 0.0f) {
                bn = on;
            } else if (d < 0.25f) {
                const float k = d / 0.25f;
                const Vec3 mix = v_add(v_mul(bn, k), v_mul(on, 1.0f - k));
                const float ml = sqrt_f(v_dot(mix, mix));
                bn = ml > 1e-6f ? v_mul(mix, 1.0f / ml) : on;
            }
        }

        const float h_norm = clamp_f((py - min_y) * inv_height_span, 0.0f, 1.0f);

        const float occ_crease = clamp_f(0.45f * conc_prop[w] + 0.15f * min_f(wa.concave_sum, 2.0f),
                                         0.0f, 0.56f);
        const float down_occ = clamp_f(-bn.y, 0.0f, 1.0f) * (1.0f - h_norm * 0.75f) * 0.20f;
        float div_occ = 0.0f;
        if (conc_prop[w] > 0.05f && has_orig_n) {
            const float nd = clamp_f(v_dot(on, bn), -1.0f, 1.0f);
            div_occ = clamp_f(1.0f - nd, 0.0f, 1.0f) * 0.16f;
        }
        const float ao = clamp_f(1.0f - (occ_crease + down_occ + div_occ), 0.42f, 1.0f);

        GeoVert8& dst = out_verts[v];
        dst.convexity_inward = quantize_u8(conv_a[w]);
        dst.cavity_ao = quantize_u8(ao);
        dst.local_height = quantize_u8(h_norm);
        dst.corner_3face = quantize_u8(corner3[w]);
        dst.bent_nx = quantize_s8(bn.x);
        dst.bent_ny = quantize_s8(bn.y);
        dst.bent_nz = quantize_s8(bn.z);
        dst.has_geo = 127;
    }

    return true;
}

inline bool bake_mesh_geometry(const uint8_t* verts_raw, uint32_t vert_count,
                               const uint32_t* indices, uint32_t idx_count,
                               GeoVert8* out_verts,
                               GeoAllocFn alloc_fn, GeoFreeFn free_fn) {
    return bake_mesh_geometry(verts_raw, vert_count, indices, idx_count, out_verts, alloc_fn, free_fn, nullptr);
}

} // namespace dt_heavy
