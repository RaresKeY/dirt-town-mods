/* Core GPU & Grain Pipeline Optimizations — Pure Freestanding Logic
 *
 * Host-testable (zero CRT, zero OS dependencies) implementations matching the
 * CoreSimOpt verified invariants:
 *   1. Per-command-buffer GPU timestamp scope coalescing (TsScope).
 *   2. Exact grain high-water tail-shrink & descending free-stack maintenance.
 *   3. Scratch-pooled grain hull-plane deduplication.
 *   4. Branchless scalar + AVX2 ground block-flag packing.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_core_opt {

// ============================================================================
// 1. Per-Command-Buffer GPU Timestamp Scope Coalescing
// ============================================================================

constexpr uint8_t kTsBucketGround = 0u;
constexpr uint8_t kTsBucketGrain = 1u;
constexpr uint8_t kTsBucketInvalid = 0xFFu;

struct TsCoalesceState {
    bool active = false;
    bool scope_open = false;
    uint8_t target_bucket = kTsBucketInvalid;
    uint8_t open_bucket = kTsBucketInvalid;
    void* open_cmd = nullptr;
};

struct TsScopeToken {
    bool prev_active = false;
    uint8_t prev_target_bucket = kTsBucketInvalid;
};

// Pure CoreSimOpt TsScope emit predicate: emit real BeginQuery when coalescing
// is inactive, or when active and no scope is open yet.
inline bool ts_begin_should_emit(bool coal_active, bool already_open) {
    return !coal_active || !already_open;
}

template <typename EndFn>
inline bool ts_coalesce_flush(TsCoalesceState& st, EndFn&& end_fn) {
    if (!st.scope_open)
        return false;
    void* const cmd = st.open_cmd;
    st.scope_open = false;
    st.open_cmd = nullptr;
    st.open_bucket = kTsBucketInvalid;
    end_fn(cmd);
    return true;
}

template <typename EndFn>
inline TsScopeToken ts_coalesce_enter(TsCoalesceState& st, uint8_t target_bucket, EndFn&& end_fn) {
    TsScopeToken tok{st.active, st.target_bucket};
    if (st.scope_open)
        ts_coalesce_flush(st, end_fn);
    st.active = true;
    st.target_bucket = target_bucket;
    return tok;
}

template <typename BeginFn, typename EndFn>
inline uint32_t ts_coalesce_begin(
    TsCoalesceState& st,
    void* cmd,
    uint8_t bucket,
    BeginFn&& begin_fn,
    EndFn&& end_fn
) {
    if (!st.active) {
        if (st.scope_open)
            ts_coalesce_flush(st, end_fn);
        return begin_fn(cmd, bucket);
    }

    if (bucket == st.target_bucket) {
        if (st.scope_open && st.open_cmd == cmd && st.open_bucket == bucket)
            return 0u;

        if (st.scope_open)
            ts_coalesce_flush(st, end_fn);

        if (begin_fn(cmd, bucket) != 0u) {
            st.scope_open = true;
            st.open_cmd = cmd;
            st.open_bucket = bucket;
        }
        // Return 0 so individual passes skip per-pass EndQuery; submit/exit closes it once.
        return 0u;
    }

    // Non-target bucket inside an active tick: close our open coalesced scope first
    // so stock ts_in_scope remains balanced, then pass through normally.
    if (st.scope_open)
        ts_coalesce_flush(st, end_fn);
    return begin_fn(cmd, bucket);
}

template <typename EndFn>
inline bool ts_coalesce_on_submit(TsCoalesceState& st, void* cmd, EndFn&& end_fn) {
    if (!st.scope_open || st.open_cmd != cmd)
        return false;
    return ts_coalesce_flush(st, end_fn);
}

template <typename EndFn>
inline bool ts_coalesce_leave(TsCoalesceState& st, const TsScopeToken& tok, EndFn&& end_fn) {
    const bool flushed = ts_coalesce_flush(st, end_fn);
    st.active = tok.prev_active;
    st.target_bucket = tok.prev_target_bucket;
    return flushed;
}

// ============================================================================
// 2. Exact Grain High-Water Tail-Shrink + Descending Free-Stack Maintenance
// ============================================================================

constexpr uint32_t kMaxGrainSlots = 0x80000u;
constexpr size_t kGrainRecordStride = 48u;
constexpr size_t kGrainWeightOffset = 0x1Cu;
constexpr uint32_t kInvalidSlotIndex = 0xFFFFFFFFu;

struct GrainPendingRemoval {
    uint32_t slot;
    uint32_t material;
};
static_assert(sizeof(GrainPendingRemoval) == 8u);

struct GrainTailShrinkView {
    uint32_t* free_stack = nullptr;
    size_t free_len = 0u;
    uint32_t hwm = 0u;
    bool mirror_enabled = false;
    uint32_t bytes_dl = 0u;
    const uint8_t* cpu_grains = nullptr;
    size_t cpu_grains_count = 0u;
    const GrainPendingRemoval* pending_removals = nullptr;
    size_t pending_removal_count = 0u;
    bool pending_bonded_empty = true;
    const uint32_t* bond_map = nullptr;
    size_t bond_map_len = 0u;
    const uint32_t* member_map = nullptr;
    size_t member_map_len = 0u;
};

struct GrainTailShrinkResult {
    uint32_t old_hwm = 0u;
    uint32_t new_hwm = 0u;
    bool sorted_suffix = false;
};

// Exact 5-guard CoreSimOpt tail-shrink safety predicate.
inline bool can_shrink_grain_top(
    bool top_dead,
    bool pending_rem,
    bool pending_bonded,
    bool has_bond,
    bool has_member
) {
    return top_dead && !pending_rem && !pending_bonded && !has_bond && !has_member;
}

inline bool is_sorted_desc_u32(const uint32_t* data, size_t n) {
    for (size_t i = 1u; i < n; ++i) {
        if (data[i - 1u] < data[i])
            return false;
    }
    return true;
}

inline void insertion_sort_desc_u32(uint32_t* data, size_t lo, size_t hi) {
    for (size_t i = lo + 1u; i < hi; ++i) {
        const uint32_t key = data[i];
        size_t j = i;
        while (j > lo && data[j - 1u] < key) {
            data[j] = data[j - 1u];
            --j;
        }
        data[j] = key;
    }
}

inline void sift_down_min_u32(uint32_t* a, size_t root, size_t len) {
    for (;;) {
        const size_t left = root * 2u + 1u;
        if (left >= len)
            break;
        size_t smallest = root;
        if (a[left] < a[smallest])
            smallest = left;
        const size_t right = left + 1u;
        if (right < len && a[right] < a[smallest])
            smallest = right;
        if (smallest == root)
            break;
        const uint32_t tmp = a[root];
        a[root] = a[smallest];
        a[smallest] = tmp;
        root = smallest;
    }
}

inline void heapsort_desc_u32(uint32_t* a, size_t len) {
    if (len <= 1u)
        return;
    for (size_t i = len / 2u; i > 0u; --i)
        sift_down_min_u32(a, i - 1u, len);
    for (size_t end = len - 1u; end > 0u; --end) {
        const uint32_t tmp = a[0];
        a[0] = a[end];
        a[end] = tmp;
        sift_down_min_u32(a, 0u, end);
    }
}

// Zero-allocation, bounded-stack O(n log n) in-place descending introsort.
inline void sort_u32_desc_inplace(uint32_t* data, size_t n) {
    if (!data || n <= 1u || is_sorted_desc_u32(data, n))
        return;
    if (n <= 24u) {
        insertion_sort_desc_u32(data, 0u, n);
        return;
    }

    uint32_t log2_n = 0u;
    for (size_t t = n; t > 1u; t >>= 1u)
        ++log2_n;
    const uint32_t init_depth = log2_n * 2u;

    struct Frame {
        size_t lo;
        size_t hi;
        uint32_t depth;
    };
    Frame stack[64];
    size_t sp = 0u;
    stack[sp++] = {0u, n, init_depth};

    while (sp > 0u) {
        const Frame f = stack[--sp];
        const size_t lo = f.lo;
        const size_t hi = f.hi;
        const size_t len = hi - lo;
        if (len <= 1u)
            continue;
        if (len <= 24u) {
            insertion_sort_desc_u32(data, lo, hi);
            continue;
        }
        if (f.depth == 0u || sp + 2u >= 64u) {
            heapsort_desc_u32(data + lo, len);
            continue;
        }

        const size_t mid = lo + (len >> 1u);
        const size_t last = hi - 1u;
        if (data[lo] < data[mid]) {
            const uint32_t t = data[lo];
            data[lo] = data[mid];
            data[mid] = t;
        }
        if (data[lo] < data[last]) {
            const uint32_t t = data[lo];
            data[lo] = data[last];
            data[last] = t;
        }
        if (data[mid] < data[last]) {
            const uint32_t t = data[mid];
            data[mid] = data[last];
            data[last] = t;
        }
        const uint32_t pivot = data[mid];

        size_t i = lo;
        size_t j = last;
        for (;;) {
            while (data[i] > pivot)
                ++i;
            while (data[j] < pivot)
                --j;
            if (i >= j)
                break;
            const uint32_t t = data[i];
            data[i] = data[j];
            data[j] = t;
            ++i;
            --j;
        }

        const size_t split = j + 1u;
        const size_t left_len = split - lo;
        const size_t right_len = hi - split;
        const uint32_t next_depth = f.depth - 1u;

        // Push larger partition first so stack depth stays O(log n).
        if (left_len >= right_len) {
            if (left_len > 1u)
                stack[sp++] = {lo, split, next_depth};
            if (right_len > 1u)
                stack[sp++] = {split, hi, next_depth};
        } else {
            if (right_len > 1u)
                stack[sp++] = {split, hi, next_depth};
            if (left_len > 1u)
                stack[sp++] = {lo, split, next_depth};
        }
    }
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline GrainTailShrinkResult grain_maintain_and_tail_shrink(GrainTailShrinkView& view) {
    GrainTailShrinkResult res{};
    res.old_hwm = view.hwm;
    res.new_hwm = view.hwm;

    if (!view.free_stack || view.hwm == 0u || view.hwm > kMaxGrainSlots || view.free_len > kMaxGrainSlots)
        return res;

    size_t p = static_cast<size_t>(kMaxGrainSlots - view.hwm);
    if (view.free_len < p)
        return res;
    if (p > 0u && view.free_stack[p - 1u] != view.hwm)
        return res;

    const size_t suffix_len = view.free_len - p;
    if (suffix_len == 0u)
        return res;

    if (!is_sorted_desc_u32(view.free_stack + p, suffix_len)) {
        sort_u32_desc_inplace(view.free_stack + p, suffix_len);
        res.sorted_suffix = true;
    }

    // Recycled suffix must contain only slots strictly below hwm.
    if (view.free_stack[p] >= view.hwm)
        return res;

    if (!view.mirror_enabled || !view.pending_bonded_empty || !view.cpu_grains || !view.bond_map)
        return res;

    const uint32_t dl_count = view.bytes_dl / static_cast<uint32_t>(kGrainRecordStride);
    bool has_rem_below_hwm = false;
    uint32_t max_rem_below_hwm = 0u;
    if (view.pending_removals && view.pending_removal_count > 0u) {
        for (size_t i = 0u; i < view.pending_removal_count; ++i) {
            const uint32_t rslot = view.pending_removals[i].slot;
            if (rslot < view.hwm && (!has_rem_below_hwm || rslot > max_rem_below_hwm)) {
                has_rem_below_hwm = true;
                max_rem_below_hwm = rslot;
            }
        }
    }

    uint32_t cur_hwm = view.hwm;
    while (cur_hwm > 0u && p < view.free_len && view.free_stack[p] == cur_hwm - 1u) {
        const uint32_t s = cur_hwm - 1u;
        const bool in_range = (s < dl_count) && (s < view.cpu_grains_count);
        const uint32_t weight_u32 =
            in_range ? read_u32_le(view.cpu_grains + static_cast<size_t>(s) * kGrainRecordStride + kGrainWeightOffset)
                     : 1u;
        const bool top_dead = in_range && (weight_u32 == 0u);
        const bool pending_rem = has_rem_below_hwm && (s == max_rem_below_hwm);
        const bool pending_bonded = !view.pending_bonded_empty;
        const bool has_bond = (s >= view.bond_map_len) || (view.bond_map[s] != kInvalidSlotIndex);
        // Stock lazily grows member_map only up to the highest bonded member slot, so s >= member_map_len has no member.
        const bool has_member = (view.member_map != nullptr) &&
                                (s < view.member_map_len) &&
                                (view.member_map[s] != kInvalidSlotIndex);

        if (!can_shrink_grain_top(top_dead, pending_rem, pending_bonded, has_bond, has_member))
            break;

        // S[p] == cur_hwm - 1 seamlessly joins the descending prefix S[0..p] with zero moves.
        --cur_hwm;
        ++p;
    }

    view.hwm = cur_hwm;
    res.new_hwm = cur_hwm;
    return res;
}

// ============================================================================
// 3. Scratch-Pooled Grain Hull-Plane Deduplication
// ============================================================================

constexpr size_t kMaxHullPlanes = 4096u;
constexpr size_t kHullPlaneBytes = 16u;
constexpr size_t kGrainHullStride = 0x70u;
constexpr size_t kGrainHullTypeOffset = 0x4Cu;
constexpr size_t kGrainHullMeshIdOffset = 0x5Cu;

struct HullPlaneSpan {
    int32_t offset = 0;
    int32_t count = 0;
};
static_assert(sizeof(HullPlaneSpan) == 8u);

struct HullMeshPlaneView {
    const uint8_t* planes_begin = nullptr;
    const uint8_t* planes_end = nullptr;
};

struct HullDedupResult {
    size_t plane_count = 0u;
    bool overflowed = false;
};

inline float read_f32_le(const uint8_t* p) {
    const uint32_t bits = read_u32_le(p);
    float out = 0.0f;
    auto* dst = reinterpret_cast<uint8_t*>(&out);
    dst[0] = static_cast<uint8_t>(bits & 0xFFu);
    dst[1] = static_cast<uint8_t>((bits >> 8u) & 0xFFu);
    dst[2] = static_cast<uint8_t>((bits >> 16u) & 0xFFu);
    dst[3] = static_cast<uint8_t>((bits >> 24u) & 0xFFu);
    return out;
}

// Deduplicates hull planes into pre-allocated out_planes (capacity >= kMaxHullPlanes * 16)
// and out_refs (length == hull_count), using caller-owned seen_scratch (length >= mesh_count).
template <typename MeshLookupFn>
inline HullDedupResult grain_dedup_hull_planes_into(
    const uint8_t* hulls_begin,
    size_t hull_count,
    size_t mesh_count,
    int32_t base_plane_offset,
    HullPlaneSpan* seen_scratch,
    uint8_t* out_planes,
    HullPlaneSpan* out_refs,
    MeshLookupFn&& mesh_lookup
) {
    HullDedupResult res{};
    for (size_t i = 0u; i < hull_count; ++i)
        out_refs[i] = {0, 0};
    if (hull_count == 0u || mesh_count == 0u)
        return res;

    for (size_t i = 0u; i < mesh_count; ++i)
        seen_scratch[i] = {0, 0};

    size_t cur_planes = 0u;
    for (size_t i = 0u; i < hull_count; ++i) {
        const uint8_t* const hull = hulls_begin + i * kGrainHullStride;
        if (read_f32_le(hull + kGrainHullTypeOffset) != 2.0f)
            continue;

        const float mesh_id_f = read_f32_le(hull + kGrainHullMeshIdOffset);
        // Guard float-to-int conversion before subtracting 1 to avoid signed INT_MIN - 1 UB.
        if (!(mesh_id_f >= 1.0f && mesh_id_f <= static_cast<float>(mesh_count)))
            continue;
        const size_t mesh_idx = static_cast<size_t>(static_cast<uint32_t>(mesh_id_f) - 1u);
        if (mesh_idx >= mesh_count)
            continue;

        const HullMeshPlaneView mv = mesh_lookup(mesh_idx);
        if (!mv.planes_begin || mv.planes_end <= mv.planes_begin)
            continue;

        HullPlaneSpan& entry = seen_scratch[mesh_idx];
        if (entry.count == 0) {
            const size_t add_bytes = static_cast<size_t>(mv.planes_end - mv.planes_begin);
            const size_t add_planes = add_bytes >> 4u;
            const size_t copy_bytes = add_planes * kHullPlaneBytes;
            if (add_planes == 0u || (add_bytes & (kHullPlaneBytes - 1u)) != 0u)
                continue;
            if (cur_planes + add_planes <= kMaxHullPlanes) {
                entry.offset = base_plane_offset + static_cast<int32_t>(cur_planes);
                entry.count = static_cast<int32_t>(add_planes);
                uint8_t* const dst = out_planes + cur_planes * kHullPlaneBytes;
                for (size_t b = 0u; b < copy_bytes; ++b)
                    dst[b] = mv.planes_begin[b];
                cur_planes += add_planes;
                out_refs[i] = entry;
            } else {
                res.overflowed = true;
            }
        } else {
            out_refs[i] = entry;
        }
    }

    res.plane_count = cur_planes;
    return res;
}

// ============================================================================
// 4. Branchless Scalar + AVX2 9,860-Block Ground Flag Packing
// ============================================================================

// Exact reference semantics matching stock branched ground flag packing.
inline uint8_t pack_ground_flag_stock_one(uint8_t base, uint8_t flag_b, uint8_t flag_c, uint8_t flag_d) {
    uint8_t ecx = base;
    if (flag_c != 0u) {
        ecx = static_cast<uint8_t>(ecx | 0x02u);
    } else if (flag_d != 0u) {
        ecx = static_cast<uint8_t>(ecx | 0xF8u);
    } else {
        ecx = static_cast<uint8_t>(ecx & 0x07u);
    }
    const uint8_t b_bit = (flag_b != 0u) ? 0x04u : 0x00u;
    return static_cast<uint8_t>(ecx | b_bit);
}

// Branchless scalar equivalent matching CoreSimOpt branchless_flag_mode.
inline uint8_t pack_ground_flag_branchless_one(uint8_t base, uint8_t flag_b, uint8_t flag_c, uint8_t flag_d) {
    const uint8_t mode_c = static_cast<uint8_t>(base | 0x02u);
    const uint8_t mode_d = static_cast<uint8_t>(base | 0xF8u);
    const uint8_t mode_m7 = static_cast<uint8_t>(base & 0x07u);
    const uint8_t not_c = (flag_d != 0u) ? mode_d : mode_m7;
    const uint8_t mode = (flag_c != 0u) ? mode_c : not_c;
    const uint8_t b_bit = (flag_b != 0u) ? 0x04u : 0x00u;
    return static_cast<uint8_t>(mode | b_bit);
}

inline void pack_ground_flags_scalar(
    uint8_t* dst,
    const uint8_t* src_base,
    const uint8_t* flag_b,
    const uint8_t* flag_c,
    const uint8_t* flag_d,
    size_t count
) {
    for (size_t i = 0u; i < count; ++i) {
        dst[i] = pack_ground_flag_branchless_one(src_base[i], flag_b[i], flag_c[i], flag_d[i]);
    }
}

#if defined(__x86_64__) || defined(_M_X64)
using V32I8 = char __attribute__((vector_size(32)));
struct __attribute__((packed)) V32I8Unaligned {
    V32I8 v;
};
static_assert(alignof(V32I8Unaligned) == 1u);

// Compiled with AVX2 target only on this function so the rest of the translation
// unit remains baseline x86-64 safe for CPUs without AVX2.
__attribute__((target("avx2"), noinline))
inline void pack_ground_flags_avx2(
    uint8_t* dst,
    const uint8_t* src_base,
    const uint8_t* flag_b,
    const uint8_t* flag_c,
    const uint8_t* flag_d,
    size_t count
) {
    const V32I8 v_zero = {};
    const V32I8 v_02 = v_zero + static_cast<char>(0x02);
    const V32I8 v_f8 = v_zero + static_cast<char>(0xF8);
    const V32I8 v_07 = v_zero + static_cast<char>(0x07);
    const V32I8 v_04 = v_zero + static_cast<char>(0x04);

    size_t i = 0u;
    for (; i + 32u <= count; i += 32u) {
        const V32I8 va = reinterpret_cast<const V32I8Unaligned*>(src_base + i)->v;
        const V32I8 vb = reinterpret_cast<const V32I8Unaligned*>(flag_b + i)->v;
        const V32I8 vc = reinterpret_cast<const V32I8Unaligned*>(flag_c + i)->v;
        const V32I8 vd = reinterpret_cast<const V32I8Unaligned*>(flag_d + i)->v;

        // Byte masks: 0xFF where input byte == 0, 0x00 where input byte != 0.
        const V32I8 mc_zero = (vc == v_zero);
        const V32I8 md_zero = (vd == v_zero);
        const V32I8 mb_zero = (vb == v_zero);

        const V32I8 mode_c = va | v_02;
        // (va & 0x07) | (~md_zero & 0xF8) == (d != 0 ? (va | 0xF8) : (va & 0x07)).
        const V32I8 not_c = (va & v_07) | ((~md_zero) & v_f8);
        const V32I8 mode = (mc_zero & not_c) | ((~mc_zero) & mode_c);
        const V32I8 b_bit = (~mb_zero) & v_04;

        reinterpret_cast<V32I8Unaligned*>(dst + i)->v = mode | b_bit;
    }

    for (; i < count; ++i) {
        dst[i] = pack_ground_flag_branchless_one(src_base[i], flag_b[i], flag_c[i], flag_d[i]);
    }
}
#endif

} // namespace dt_core_opt
