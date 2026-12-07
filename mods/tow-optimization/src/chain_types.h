#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(DT_CHAIN_FREESTANDING)
#define DT_MS_ABI __attribute__((ms_abi))
#ifdef _WIN32
#define DT_IMAGE_DATA
#else
#define DT_IMAGE_DATA __attribute__((visibility("hidden")))
#endif
#else
#define DT_MS_ABI
#define DT_IMAGE_DATA
#endif

namespace dt_chain {

// Exact 24-byte libstdc++ std::vector<T> layout used by Dirt Town (MinGW GCC x64).
template <typename T>
struct RawVec {
    T* begin;
    T* end;
    T* cap;

    size_t size() const noexcept {
        return static_cast<size_t>(end - begin);
    }
    size_t capacity() const noexcept {
        return static_cast<size_t>(cap - begin);
    }
    bool empty() const noexcept { return begin == end; }
};

static_assert(sizeof(RawVec<double>) == 24);
static_assert(sizeof(RawVec<int32_t>) == 24);
static_assert(sizeof(RawVec<uint8_t>) == 24);

struct DVec3 {
    double v[4];
};
static_assert(sizeof(DVec3) == 32);

struct Vec4f {
    float v[4];
};
static_assert(sizeof(Vec4f) == 16);

struct Breakpoint {
    double alpha;
    int32_t row;
    int32_t pad;
};
static_assert(sizeof(Breakpoint) == 16);

// Exact 12-byte return struct of StructuredSystem::SolveActiveSet (0x141334c60),
// returned via hidden sret pointer in RCX (MinGW Win64 ABI) and returned in RAX.
struct ActiveSetResult {
    int32_t linear_solves;
    int32_t refactor_count;
    uint8_t converged;
    uint8_t failed;
    uint8_t pad[2];
};
static_assert(sizeof(ActiveSetResult) == 12);

// Exact layout of ProblemDesc (0x100 bytes) at StructuredSystem+0x000 and ChainLine+0xa88.
struct ProblemDesc {
    int32_t num_nodes;                 // +0x00
    int32_t pad0;                      // +0x04
    RawVec<double> node_inv_mass;           // +0x08
    int32_t num_bodies;                // +0x20
    int32_t pad1;                      // +0x24
    RawVec<double> body_inv_inertia_6x6;    // +0x28
    RawVec<int32_t> row_node;          // +0x40
    RawVec<double> row_J0;                  // +0x58
    RawVec<double> row_J1;                  // +0x70
    RawVec<double> row_compliance;          // +0x88
    RawVec<uint8_t> row_is_unilateral; // +0xa0
    RawVec<int32_t> row_body_ptr;      // +0xb8
    RawVec<int32_t> row_body_idx;      // +0xd0
    RawVec<double> row_body_jac;            // +0xe8
};
static_assert(sizeof(ProblemDesc) == 0x100);
static_assert(offsetof(ProblemDesc, node_inv_mass) == 0x08);
static_assert(offsetof(ProblemDesc, num_bodies) == 0x20);
static_assert(offsetof(ProblemDesc, body_inv_inertia_6x6) == 0x28);
static_assert(offsetof(ProblemDesc, row_node) == 0x40);
static_assert(offsetof(ProblemDesc, row_J0) == 0x58);
static_assert(offsetof(ProblemDesc, row_J1) == 0x70);
static_assert(offsetof(ProblemDesc, row_compliance) == 0x88);
static_assert(offsetof(ProblemDesc, row_is_unilateral) == 0xa0);
static_assert(offsetof(ProblemDesc, row_body_ptr) == 0xb8);
static_assert(offsetof(ProblemDesc, row_body_idx) == 0xd0);
static_assert(offsetof(ProblemDesc, row_body_jac) == 0xe8);

// Exact layout of StructuredSystem (0x3f8 bytes) embedded at ChainLine+0x2d8.
struct StructuredSystem {
    ProblemDesc desc;                       // +0x000
    int32_t N;                         // +0x100
    int32_t M;                         // +0x104
    int32_t dof_n;                     // +0x108 (3 * N)
    int32_t dof_b;                     // +0x10c (6 * B)
    uint8_t has_bad_compliance;        // +0x110
    uint8_t is_factored;               // +0x111
    uint8_t pad2[6];                   // +0x112
    double rel_tol;                         // +0x118
    double abs_tol;                         // +0x120
    RawVec<double> node_mass;               // +0x128 (N)
    RawVec<double> row_weight;              // +0x140 (M)
    RawVec<int32_t> node_ineq_ptr;     // +0x158 (N + 1)
    RawVec<int32_t> node_ineq_rows;    // +0x170 (|U|)
    RawVec<double> D_base;                  // +0x188 (9 * N)
    RawVec<double> L_base;                  // +0x1a0 (9 * N)
    RawVec<double> B_base;                  // +0x1b8 (dof_b * dof_n)
    RawVec<double> C_base;                  // +0x1d0 (dof_b * dof_b)
    RawVec<double> L_diag;                  // +0x1e8 (9 * N; slots [1],[2],[5] store inv_L00/11/22)
    RawVec<double> L_sub;                   // +0x200 (9 * N)
    RawVec<double> B_active;                // +0x218 (dof_b * dof_n)
    RawVec<double> C_active;                // +0x230 (dof_b * dof_b)
    RawVec<double> S_schur;                 // +0x248 (dof_b * dof_b)
    RawVec<double> W_trans;                 // +0x260 (dof_b * dof_n)
    RawVec<double> A_body_lu;               // +0x278 (dof_b * dof_b)
    RawVec<int32_t> first_nz_node;     // +0x290 (dof_b)
    RawVec<int32_t> body_lu_piv;       // +0x2a8 (dof_b)
    RawVec<int32_t> csr_cursor;        // +0x2c0 (N)
    RawVec<uint8_t> cached_active;     // +0x2d8 (M)
    RawVec<uint8_t> cur_active;        // +0x2f0 (M)
    RawVec<uint8_t> next_active;       // +0x308 (M)
    RawVec<double> trial_x;                 // +0x320
    RawVec<double> trial_body_imp;          // +0x338
    RawVec<double> cur_g;                   // +0x350
    RawVec<double> trial_g;                 // +0x368
    RawVec<double> solve_y_n;               // +0x380 (dof_n)
    RawVec<double> solve_f_b;               // +0x398 (dof_b)
    RawVec<double> solve_r_b;               // +0x3b0 (dof_b)
    RawVec<double> solve_x_b;               // +0x3c8 (dof_b)
    RawVec<Breakpoint> line_search_bp;      // +0x3e0
};
static_assert(sizeof(StructuredSystem) == 0x3f8);
static_assert(offsetof(StructuredSystem, N) == 0x100);
static_assert(offsetof(StructuredSystem, has_bad_compliance) == 0x110);
static_assert(offsetof(StructuredSystem, is_factored) == 0x111);
static_assert(offsetof(StructuredSystem, node_mass) == 0x128);
static_assert(offsetof(StructuredSystem, D_base) == 0x188);
static_assert(offsetof(StructuredSystem, L_diag) == 0x1e8);
static_assert(offsetof(StructuredSystem, B_active) == 0x218);
static_assert(offsetof(StructuredSystem, S_schur) == 0x248);
static_assert(offsetof(StructuredSystem, W_trans) == 0x260);
static_assert(offsetof(StructuredSystem, A_body_lu) == 0x278);
static_assert(offsetof(StructuredSystem, first_nz_node) == 0x290);
static_assert(offsetof(StructuredSystem, body_lu_piv) == 0x2a8);
static_assert(offsetof(StructuredSystem, cached_active) == 0x2d8);
static_assert(offsetof(StructuredSystem, solve_y_n) == 0x380);
static_assert(offsetof(StructuredSystem, solve_x_b) == 0x3c8);
static_assert(offsetof(StructuredSystem, line_search_bp) == 0x3e0);

// Exact layout of AnalyticShapeMeta (pointed to by WrapShapeProxy+0x68).
// Verified from 0x141336890 and 0x141993260 disassembly:
//   kind == 2: cylinder (axis at +0x20, half_height at +0x40, radius at +0x48, convex_radius at +0x50)
//   kind == 3: tapered cylinder (axis at +0x20, top_y at +0x40, top_r at +0x48, convex_r at +0x50,
//              bottom_y at +0x58, bottom_r at +0x60)
//   hull: convex_radius at +0x48 (only used when proxy->hull_verts != nullptr)
struct AnalyticShapeMeta {
    int32_t kind;          // +0x00 (2 = cylinder, 3 = tapered cylinder, else general)
    int32_t pad0[7];       // +0x04..+0x1f
    DVec3 axis;                 // +0x20 (unit axis in wrap frame)
    double p40;                 // +0x40 (cyl: half_height; tapered: top_y)
    double p48;                 // +0x48 (hull: convex_radius; cyl: radius; tapered: top_r)
    double p50;                 // +0x50 (cyl/tapered/general: convex_radius)
    double p58;                 // +0x58 (tapered: bottom_y)
    double p60;                 // +0x60 (tapered: bottom_r)
};
static_assert(offsetof(AnalyticShapeMeta, axis) == 0x20);
static_assert(offsetof(AnalyticShapeMeta, p40) == 0x40);
static_assert(offsetof(AnalyticShapeMeta, p48) == 0x48);
static_assert(offsetof(AnalyticShapeMeta, p50) == 0x50);
static_assert(offsetof(AnalyticShapeMeta, p58) == 0x58);
static_assert(offsetof(AnalyticShapeMeta, p60) == 0x60);

// Exact layout of WrapShapeProxy (0x70 bytes) passed to 0x141336890 / 0x141339650 / 0x141338f00 / 0x141993260.
struct WrapShapeProxy {
    const void* jolt_support;               // +0x00 (JPH::ConvexShape::Support*)
    uint8_t transform_opaque[0x38];    // +0x08..+0x3f (rot/scale used by 0x141993260)
    DVec3 offset;                           // +0x40..+0x5f (shift added to vertices/center)
    const RawVec<DVec3>* hull_verts;        // +0x60 (nullable)
    const AnalyticShapeMeta* meta;          // +0x68 (nullable)
};
static_assert(sizeof(WrapShapeProxy) == 0x70);
static_assert(offsetof(WrapShapeProxy, offset) == 0x40);
static_assert(offsetof(WrapShapeProxy, hull_verts) == 0x60);
static_assert(offsetof(WrapShapeProxy, meta) == 0x68);

// Exact layout of WrapResult (0xe0 bytes = 7 x 32B) written by SolveWrapTangents (0x141339650).
struct WrapResult {
    DVec3 t0;                   // +0x00
    DVec3 t1;                   // +0x20
    DVec3 apex;                 // +0x40
    DVec3 touch0;               // +0x60
    DVec3 touch1;               // +0x80
    double L0;                  // +0xa0
    double L1;                  // +0xa8
    double extra_path_len;      // +0xb0 (clamped to [0, L0 + L1 - seg_len])
    double apex_height;         // +0xb8
    double touch_len0;          // +0xc0
    double touch_len1;          // +0xc8
    double pad6[2];             // +0xd0
};
static_assert(sizeof(WrapResult) == 0xe0);
static_assert(offsetof(WrapResult, apex) == 0x40);
static_assert(offsetof(WrapResult, touch0) == 0x60);
static_assert(offsetof(WrapResult, touch1) == 0x80);
static_assert(offsetof(WrapResult, extra_path_len) == 0xb0);
static_assert(offsetof(WrapResult, apex_height) == 0xb8);
static_assert(offsetof(WrapResult, touch_len0) == 0xc0);
static_assert(offsetof(WrapResult, touch_len1) == 0xc8);

// Exact stride and sort key offset of NodeContact (0x1e0 bytes).
struct NodeContactRaw {
    int32_t node_idx;      // +0x00
    int32_t pad0;          // +0x04
    double gap;                 // +0x08 (ascending sort key in 0x141308ec0)
    uint8_t rest[0x1e0 - 0x10];
};
static_assert(sizeof(NodeContactRaw) == 0x1e0);
static_assert(offsetof(NodeContactRaw, gap) == 0x08);

// Runtime state residing in .dtview (composed full build) or .dtchnv (standalone tow build).
// Zero-initialized by PE loader; 100% thread-safe via per-slot atomic locks.
inline constexpr int32_t kSchurChunks = 8;
inline constexpr int32_t kMaxCachedDof = 60;  // up to B = 10 coupled dynamic bodies/chain
inline constexpr int32_t kUpperTriDoubles = (kMaxCachedDof * (kMaxCachedDof + 1)) / 2;  // 1830
inline constexpr int32_t kSchurSlots = 8;
inline constexpr int32_t kContactCacheSlots = 4;
inline constexpr int32_t kContactCacheEntries = 256;  // 1,024 entries (spatially hashed!)
inline constexpr int32_t kWrapCacheSlots = 4;
inline constexpr int32_t kWrapCacheEntries = 64;      // 256 entries

struct alignas(64) SchurCacheSlot {
    uintptr_t owner;       // atomic: StructuredSystem*
    uint32_t lock;         // atomic spin/try-lock (0 = free, 1 = busy)
    int32_t N;
    int32_t dof_b;
    int32_t chunk_nodes;
    int32_t num_chunks;
    int32_t valid_chunks;  // chunks [0 .. valid_chunks-1] are valid
    uint32_t pad[2];
    double chunk_gram[kSchurChunks][kUpperTriDoubles];
};

struct alignas(64) ContactCacheEntry {
    uintptr_t shape;
    float rot[4];
    float scale[4];
    double query[3];
    double closest[3];
    uint32_t valid;
    uint8_t result;
    uint8_t pad[3];
};

struct alignas(64) ContactCacheBank {
    uint32_t lock;
    uint32_t pad[15];
    ContactCacheEntry entries[kContactCacheEntries];
};

// Exact wrap cache entry: stores full 3-vertex triangle coords (when mode == 1),
// hull pointer+count+hash+convex_r (when mode == 2), or analytic cylinder params (mode == 3)
// so cache hits are strictly collision-free.
struct alignas(64) WrapCacheEntry {
    uintptr_t key_ptr;
    uint64_t geom_hash;
    double offset[3];
    double seg_dir[3];
    double wrap_dir[3];
    double seg_len;
    double margin;
    double extra_params[9];     // mode 1: 3 tri verts (9 doubles); mode 2: convex_r; mode 3: axis[3]+p40..p60
    WrapResult result;
    uint32_t valid;
    uint32_t count;
    uint8_t mode;          // 1 = tri3, 2 = hull, 3 = analytic cyl/tapered
    uint8_t ret;
    uint8_t pad[6];
};

struct alignas(64) WrapCacheBank {
    uint32_t lock;
    uint32_t pad[15];
    WrapCacheEntry entries[kWrapCacheEntries];
};

struct alignas(64) ChainRuntimeState {
    uint64_t factor_calls;
    uint64_t schur_chunks_reused;
    uint64_t schur_chunks_computed;
    uint64_t schur_fallback_calls;
    uint64_t solve_linear_calls;
    uint64_t wrap_tangent_calls;
    uint64_t wrap_height_calls;
    uint64_t wrap_init_dir_calls;
    uint64_t contact_tri_calls;
    uint64_t contact_gjk_cache_hits;
    uint64_t contact_gjk_cache_misses;
    uint64_t node_sort_calls;
    uint64_t build_gated_solve_only;
    uint64_t build_base_calls;
    uint64_t active_set_calls;
    uint64_t active_set_iters;
    uint64_t line_search_calls;
    uint64_t line_search_pass2_skipped;
    uint64_t tri_wrap_fast_calls;
    uint64_t wrap_cache_hits;
    uint64_t wrap_cache_misses;
    uint64_t analytic_cp_calls;
    uint64_t vel_step_skips;
    uint32_t line_tail_delta;  // 0x0 on build 27140130, 0x10 on build 27184849 (ChainLine fields >= 0x799)
    uint32_t reserved_pad;
    SchurCacheSlot schur_slots[kSchurSlots];
    ContactCacheBank contact_banks[kContactCacheSlots];
    WrapCacheBank wrap_banks[kWrapCacheSlots];
};
static_assert(sizeof(ChainRuntimeState) == 1183936);

// External runtime state & game allocator/helper symbols (bound by linker in freestanding build,
// or defined directly in host test harness).
extern "C" {
extern DT_IMAGE_DATA ChainRuntimeState dt_chain_state;
DT_MS_ABI void* dt_chain_alloc(size_t bytes);
DT_MS_ABI void dt_chain_free(void* ptr, size_t bytes);
DT_MS_ABI DVec3* dt_stock_proxy_get_support(DVec3* out, const WrapShapeProxy* proxy, const DVec3* dir);
DT_MS_ABI void dt_stock_build_base(StructuredSystem* sys, ProblemDesc* desc);
DT_MS_ABI uint8_t dt_stock_closest_point(const void* shape, const RawVec<DVec3>* tris,
                                              const Vec4f* rot, const Vec4f* scale,
                                              const DVec3* query_rel, DVec3* out_closest);
DT_MS_ABI uint8_t dt_stock_build_and_solve(void* tow, void* line);
DT_MS_ABI uint8_t dt_stock_solve_velocity_constraint(void* tow, void* line);
}

inline void copy_bytes(void* dst, const void* src, size_t n) noexcept {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i) {
        d[i] = s[i];
    }
}

template <typename T>
inline void swap_raw_vec(RawVec<T>& a, RawVec<T>& b) noexcept {
    const RawVec<T> tmp = a;
    a = b;
    b = tmp;
}

template <typename T>
inline void vec_resize_uninit(RawVec<T>& v, size_t count) noexcept {
    const size_t cur_cap = v.capacity();
    if (count <= cur_cap) {
        v.end = v.begin + count;
        return;
    }
    const size_t new_bytes = count * sizeof(T);
    auto* mem = static_cast<T*>(dt_chain_alloc(new_bytes));
    const size_t cur_sz = v.size();
    for (size_t i = 0; i < cur_sz; ++i) {
        mem[i] = v.begin[i];
    }
    if (v.begin != nullptr) {
        dt_chain_free(v.begin, cur_cap * sizeof(T));
    }
    v.begin = mem;
    v.end = mem + count;
    v.cap = mem + count;
}

template <typename T>
inline void vec_reserve_uninit(RawVec<T>& v, size_t count) noexcept {
    const size_t cur_cap = v.capacity();
    if (count <= cur_cap) {
        v.end = v.begin + count;
        return;
    }
    const size_t new_bytes = count * sizeof(T);
    auto* mem = static_cast<T*>(dt_chain_alloc(new_bytes));
    if (v.begin != nullptr) {
        dt_chain_free(v.begin, cur_cap * sizeof(T));
    }
    v.begin = mem;
    v.end = mem + count;
    v.cap = mem + count;
}

template <typename T>
inline void vec_assign_zero(RawVec<T>& v, size_t count) noexcept {
    const size_t cur_cap = v.capacity();
    if (count > cur_cap) {
        const size_t new_bytes = count * sizeof(T);
        auto* mem = static_cast<T*>(dt_chain_alloc(new_bytes));
        if (v.begin != nullptr) {
            dt_chain_free(v.begin, cur_cap * sizeof(T));
        }
        v.begin = mem;
        v.cap = mem + count;
    }
    v.end = v.begin + count;
    for (size_t i = 0; i < count; ++i) {
        v.begin[i] = T{};
    }
}

template <typename T>
inline void vec_assign_copy(RawVec<T>& dst, const RawVec<T>& src) noexcept {
    if (&dst == &src) {
        return;
    }
    const size_t count = src.size();
    const size_t cur_cap = dst.capacity();
    if (count > cur_cap) {
        const size_t new_bytes = count * sizeof(T);
        auto* mem = static_cast<T*>(dt_chain_alloc(new_bytes));
        if (dst.begin != nullptr) {
            dt_chain_free(dst.begin, cur_cap * sizeof(T));
        }
        dst.begin = mem;
        dst.cap = mem + count;
    }
    dst.end = dst.begin + count;
    for (size_t i = 0; i < count; ++i) {
        dst.begin[i] = src.begin[i];
    }
}

}  // namespace dt_chain
