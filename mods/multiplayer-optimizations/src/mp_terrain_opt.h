/* Pure C++20 logic for Dirt Town Multiplayer Terrain Sync & Deflate Pipeline
 * Optimizations (Worker C module of multiplayer_optimizations.dll).
 *
 * Host-testable with zero OS/game/CRT dependencies; directly mirrors the verified
 * MpReworkOpt laws:
 *   1. Raised peer dirty-block eviction cap (32 -> 256) preventing whole-block
 *      eviction spirals under 16-player simultaneous excavation.
 *   2. Smooth non-cliff adaptive terrain-diff budget with a 4 KiB/tick trickle floor
 *      below hard limits (256 KiB inflight / 500 ms lag) and 32 KiB healthy ceiling.
 *   3. Zero-allocation 37-plane delta-transposed Packet 0x07 encoding + multi-slot
 *      cross-peer cohort wire cache.
 *   4. Atomic single-slot pooled miniz tdefl_compressor guard (0 heap allocs after init).
 *   5. O(1) lazy-resynced per-peer 8,192-block bitset whole-block queue deduplicator.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_mp_opt {

// ---------------------------------------------------------------------------
// Verified policy & protocol constants
// ---------------------------------------------------------------------------

constexpr uint32_t kStockDirtyBlockCap = 32u;
constexpr uint32_t kExpandedDirtyBlockCap = 256u;

constexpr uint32_t kTerrainDiffHardInflightKib = 256u;
constexpr uint64_t kTerrainDiffHardInflightBytes = 256ull * 1024ull;
constexpr int32_t kTerrainDiffHardLagMs = 500;
constexpr uint32_t kTerrainDiffTrickleKib = 4u;
constexpr uint32_t kTerrainDiffMidQueueKib = 12u;
constexpr uint32_t kTerrainDiffMidLagKib = 16u;
constexpr uint32_t kTerrainDiffHealthyKib = 32u;

constexpr uint32_t kWholeBlockInitCapBytes = 256u * 1024u;
constexpr uint32_t kWholeBlockSteadyCapBytes = 128u * 1024u;
constexpr int32_t kWholeBlockLagLimitMs = 499; // Skips only when lag_ms > 499 (>= 500 ms).

constexpr size_t kMinizCompressorSize = 0x4DF78u; // 319,352 bytes (tdefl_compressor).
constexpr size_t kDeflatePoolSlotBytes = 0x50000u; // 320 KiB aligned persistent slot.

constexpr size_t kPkt07HeaderBytes = 13u; // u8(0x07) + u32(hdr0) + u32(hdr1) + u32(count).
constexpr size_t kPkt07DeflateHeaderBytes = 8u; // u32(comp_len) + u32(raw_len).
constexpr size_t kPkt07PlaneCount = 37u; // 4 delta-idx + 32 cell payload + 1 sublayer count.
constexpr size_t kPkt07CellStride = 0x50u; // 80 bytes per CellDiffEntry.
constexpr size_t kPkt07SublayerBytes = 0x20u; // 32 bytes per sublayer entry.

constexpr size_t kPkt0CReserveMinBytes = 16384u;
constexpr size_t kPkt14ReserveMinBytes = 4096u;
constexpr size_t kPkt14WaterCells = 1024u;
constexpr size_t kPkt14RawPayloadBytes = kPkt14WaterCells * sizeof(uint32_t);

constexpr size_t kPkt07ScratchMaxCells = 4096u;
constexpr size_t kPkt07ScratchRawBytes = 256u * 1024u;

constexpr size_t kPkt07CohortSlots = 4u;
constexpr size_t kPkt07CohortMaxRawBytes = 64u * 1024u;
constexpr size_t kPkt07CohortMaxWireBytes = 72u * 1024u;

constexpr size_t kPkt0CCohortSlots = 8u;
constexpr size_t kPkt0CCohortMaxRawBytes = 64u * 1024u;
constexpr size_t kPkt0CCohortMaxWireBytes = 72u * 1024u;

constexpr size_t kPkt14CohortSlots = 16u;
constexpr size_t kPkt14CohortMaxRawBytes = kPkt14RawPayloadBytes;
constexpr size_t kPkt14CohortMaxWireBytes = 4608u;

constexpr size_t kWholeBlockBitsetBlocks = 16384u;
constexpr size_t kWholeBlockBitsetWords = kWholeBlockBitsetBlocks / 64u;
constexpr size_t kWholeBlockDedupPeerSlots = 32u;

// ---------------------------------------------------------------------------
// Freestanding byte helpers (no CRT memcmp dependency)
// ---------------------------------------------------------------------------

inline bool terrain_bytes_equal(const uint8_t* a, const uint8_t* b, size_t n) {
    size_t i = 0u;
    while (i + 8u <= n) {
        uint64_t va = 0u;
        uint64_t vb = 0u;
        __builtin_memcpy_inline(&va, a + i, 8u);
        __builtin_memcpy_inline(&vb, b + i, 8u);
        if (va != vb)
            return false;
        i += 8u;
    }
    while (i < n) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return true;
}

inline void terrain_copy_bytes(uint8_t* dst, const uint8_t* src, size_t n) {
    size_t i = 0u;
    while (i + 8u <= n) {
        uint64_t v = 0u;
        __builtin_memcpy_inline(&v, src + i, 8u);
        __builtin_memcpy_inline(dst + i, &v, 8u);
        i += 8u;
    }
    while (i < n) {
        dst[i] = src[i];
        ++i;
    }
}

inline void terrain_zero_bytes(uint8_t* dst, size_t n) {
    constexpr uint64_t kZero = 0u;
    size_t i = 0u;
    while (i + 8u <= n) {
        __builtin_memcpy_inline(dst + i, &kZero, 8u);
        i += 8u;
    }
    while (i < n) {
        dst[i] = 0u;
        ++i;
    }
}

inline void write_le32(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint32_t read_le32(const uint8_t* src) {
    return static_cast<uint32_t>(src[0])
        | (static_cast<uint32_t>(src[1]) << 8)
        | (static_cast<uint32_t>(src[2]) << 16)
        | (static_cast<uint32_t>(src[3]) << 24);
}

// ---------------------------------------------------------------------------
// 1. Dirty-block eviction policy (mirrors MpReworkOpt.dirty_insert)
// ---------------------------------------------------------------------------

struct DirtyInsertResult {
    uint32_t new_size;
    bool evicted;
};

inline constexpr DirtyInsertResult dirty_block_insert(uint32_t current_size, uint32_t cap) {
    if (current_size >= cap)
        return {cap, true};
    return {current_size + 1u, false};
}

// ---------------------------------------------------------------------------
// 2. Smooth non-cliff adaptive terrain-diff budget (MpReworkOpt.terrain_diff_budget_kib)
// ---------------------------------------------------------------------------

inline constexpr uint32_t terrain_diff_budget_kib(uint32_t inflight_kib, int32_t lag_ms) {
    if (inflight_kib >= kTerrainDiffHardInflightKib || lag_ms >= kTerrainDiffHardLagMs)
        return 0u;
    const uint32_t q_budget = (inflight_kib < 64u)
        ? kTerrainDiffHealthyKib
        : ((inflight_kib < 192u) ? kTerrainDiffMidQueueKib : kTerrainDiffTrickleKib);
    const uint32_t l_budget = (lag_ms < 150)
        ? kTerrainDiffHealthyKib
        : ((lag_ms < 300) ? kTerrainDiffMidLagKib : kTerrainDiffTrickleKib);
    return (q_budget < l_budget) ? q_budget : l_budget;
}

inline constexpr uint64_t terrain_diff_budget_bytes(uint64_t inflight_bytes, int32_t lag_ms) {
    if (inflight_bytes >= kTerrainDiffHardInflightBytes || lag_ms >= kTerrainDiffHardLagMs)
        return 0ull;
    const uint32_t inflight_kib = static_cast<uint32_t>(inflight_bytes >> 10);
    return static_cast<uint64_t>(terrain_diff_budget_kib(inflight_kib, lag_ms)) * 1024ull;
}

// Stock reference policy (64 KiB / 200 ms cliff stall, flat 8 KiB budget) for simulations.
inline constexpr uint32_t stock_terrain_diff_budget_kib(uint32_t inflight_kib, int32_t lag_ms) {
    if (inflight_kib >= 64u || lag_ms >= 200)
        return 0u;
    return 8u;
}

// ---------------------------------------------------------------------------
// 3. Pooled tdefl_compressor slot guard (0 heap allocs once initialized)
// ---------------------------------------------------------------------------

struct DeflatePoolSlot {
    uint8_t* storage = nullptr;
    size_t capacity = 0u;
    volatile uint32_t in_use = 0u;
    uint64_t total_calls = 0u;
    uint64_t pool_hits = 0u;
    uint64_t fallback_calls = 0u;
    uint64_t heap_allocs_after_init = 0u;

    void init(uint8_t* backing_storage, size_t backing_bytes) {
        storage = backing_storage;
        capacity = backing_bytes;
        __atomic_store_n(&in_use, 0u, __ATOMIC_RELEASE);
        total_calls = 0u;
        pool_hits = 0u;
        fallback_calls = 0u;
        heap_allocs_after_init = 0u;
    }

    uint8_t* try_acquire(size_t required_bytes = kMinizCompressorSize) {
        __atomic_fetch_add(&total_calls, 1ull, __ATOMIC_RELAXED);
        if (!storage || capacity < required_bytes) {
            __atomic_fetch_add(&fallback_calls, 1ull, __ATOMIC_RELAXED);
            return nullptr;
        }
        if (__atomic_exchange_n(&in_use, 1u, __ATOMIC_ACQUIRE) != 0u) {
            __atomic_fetch_add(&fallback_calls, 1ull, __ATOMIC_RELAXED);
            return nullptr;
        }
        __atomic_fetch_add(&pool_hits, 1ull, __ATOMIC_RELAXED);
        return storage;
    }

    void release(uint8_t* ptr) {
        if (ptr && ptr == storage) {
            __atomic_store_n(&in_use, 0u, __ATOMIC_RELEASE);
        }
    }
};

// ---------------------------------------------------------------------------
// 4. Packet 0x07 binary layout, stable index sort, 37-plane transpose & cohort cache
// ---------------------------------------------------------------------------

struct CellDiffEntry {
    uint32_t cell_idx;      // +0x00
    uint32_t pad04[3];      // +0x04..+0x0F
    uint8_t payload[32];    // +0x10..+0x2F
    const uint8_t* sub_beg; // +0x30 (32-byte sublayer array begin)
    const uint8_t* sub_end; // +0x38 (32-byte sublayer array end)
    const uint8_t* sub_cap; // +0x40
    uint64_t pad48;         // +0x48
};

struct TerrainDiffMsg {
    uint32_t header0;         // +0x00
    uint32_t header1;         // +0x04
    const CellDiffEntry* beg; // +0x08
    const CellDiffEntry* end; // +0x10
    const CellDiffEntry* cap; // +0x18
};

static_assert(sizeof(CellDiffEntry) == kPkt07CellStride, "CellDiffEntry must be 0x50 bytes");
static_assert(offsetof(CellDiffEntry, cell_idx) == 0x00u, "cell_idx offset mismatch");
static_assert(offsetof(CellDiffEntry, payload) == 0x10u, "payload offset mismatch");
static_assert(offsetof(CellDiffEntry, sub_beg) == 0x30u, "sub_beg offset mismatch");
static_assert(offsetof(CellDiffEntry, sub_end) == 0x38u, "sub_end offset mismatch");
static_assert(offsetof(TerrainDiffMsg, beg) == 0x08u, "TerrainDiffMsg.beg offset mismatch");
static_assert(offsetof(TerrainDiffMsg, end) == 0x10u, "TerrainDiffMsg.end offset mismatch");

// Bottom-up strictly stable merge sort of cell indices by unsigned CellDiffEntry::cell_idx.
// Uses caller-provided scratch buffer `tmp` (zero heap allocations, zero recursion).
inline void stable_sort_cell_indices(
    const CellDiffEntry* entries,
    uint32_t* indices,
    uint32_t* tmp,
    size_t count
) {
    if (count <= 1u)
        return;

    // Fast path: check if already non-decreasing (common when dirty blocks do not wrap).
    bool already_sorted = true;
    uint32_t prev_key = entries[indices[0]].cell_idx;
    for (size_t i = 1u; i < count; ++i) {
        const uint32_t cur_key = entries[indices[i]].cell_idx;
        if (cur_key < prev_key) {
            already_sorted = false;
            break;
        }
        prev_key = cur_key;
    }
    if (already_sorted)
        return;

    // Adaptive 8-bit LSD radix sort for larger arrays: strictly stable, O(N) time,
    // skips constant high bytes (typically 2-3 passes for terrain cell indices).
    if (count >= 48u) {
        uint32_t diff_bits = 0u;
        const uint32_t first_key = entries[indices[0]].cell_idx;
        for (size_t i = 1u; i < count; ++i)
            diff_bits |= (entries[indices[i]].cell_idx ^ first_key);

        uint32_t* src = indices;
        uint32_t* dst = tmp;
        for (uint32_t shift = 0u; shift < 32u; shift += 8u) {
            if (((diff_bits >> shift) & 0xFFu) == 0u)
                continue;
            uint32_t counts[256];
            for (size_t b = 0u; b < 256u; ++b)
                counts[b] = 0u;
            for (size_t i = 0u; i < count; ++i)
                ++counts[(entries[src[i]].cell_idx >> shift) & 0xFFu];
            uint32_t sum = 0u;
            for (size_t b = 0u; b < 256u; ++b) {
                const uint32_t c = counts[b];
                counts[b] = sum;
                sum += c;
            }
            for (size_t i = 0u; i < count; ++i) {
                const uint32_t idx_val = src[i];
                const uint32_t bucket = (entries[idx_val].cell_idx >> shift) & 0xFFu;
                dst[counts[bucket]++] = idx_val;
            }
            uint32_t* swap_p = src;
            src = dst;
            dst = swap_p;
        }
        if (src != indices) {
            for (size_t i = 0u; i < count; ++i)
                indices[i] = src[i];
        }
        return;
    }

    // Insertion-sort small runs of width 16 to reduce merge passes.
    constexpr size_t kRun = 16u;
    for (size_t base = 0u; base < count; base += kRun) {
        const size_t lim = (base + kRun < count) ? (base + kRun) : count;
        for (size_t i = base + 1u; i < lim; ++i) {
            const uint32_t idx_val = indices[i];
            const uint32_t key = entries[idx_val].cell_idx;
            size_t j = i;
            while (j > base && key < entries[indices[j - 1u]].cell_idx) {
                indices[j] = indices[j - 1u];
                --j;
            }
            indices[j] = idx_val;
        }
    }
    if (count <= kRun)
        return;

    uint32_t* src = indices;
    uint32_t* dst = tmp;
    for (size_t width = kRun; width < count; width <<= 1u) {
        for (size_t left = 0u; left < count; left += (width << 1u)) {
            const size_t mid = (left + width < count) ? (left + width) : count;
            const size_t right = (left + (width << 1u) < count) ? (left + (width << 1u)) : count;
            size_t i = left;
            size_t j = mid;
            size_t k = left;
            while (i < mid && j < right) {
                // Strictly `<` on right vs left preserves stability when keys are equal.
                if (entries[src[j]].cell_idx < entries[src[i]].cell_idx) {
                    dst[k++] = src[j++];
                } else {
                    dst[k++] = src[i++];
                }
            }
            while (i < mid)
                dst[k++] = src[i++];
            while (j < right)
                dst[k++] = src[j++];
        }
        uint32_t* swap_p = src;
        src = dst;
        dst = swap_p;
    }

    if (src != indices) {
        for (size_t i = 0u; i < count; ++i)
            indices[i] = src[i];
    }
}

inline size_t cell_sub_bytes(const CellDiffEntry& entry, bool vec_size_abi) {
    if (vec_size_abi) {
        if (!entry.sub_beg) return 0u;
        const size_t n = reinterpret_cast<size_t>(entry.sub_end);
        // Guard against << 5 shift overflow while preserving encode_pkt07_raw_planes rejection (> 255).
        return (n > 255u) ? (256u << 5u) : (n << 5u);
    }
    const uintptr_t b = reinterpret_cast<uintptr_t>(entry.sub_beg);
    const uintptr_t e = reinterpret_cast<uintptr_t>(entry.sub_end);
    return (e > b) ? static_cast<size_t>(e - b) : 0u;
}

inline size_t compute_pkt07_raw_size(const CellDiffEntry* entries, size_t count, bool vec_size_abi = false) {
    size_t sub_bytes = 0u;
    for (size_t i = 0u; i < count; ++i)
        sub_bytes += cell_sub_bytes(entries[i], vec_size_abi);
    return count * kPkt07PlaneCount + sub_bytes;
}

// Encodes Packet 0x07's uncompressed 37-plane transposed + delta-encoded payload
// directly into `raw_out` with zero heap allocations and zero redundant memset.
inline bool encode_pkt07_raw_planes(
    const CellDiffEntry* entries,
    size_t count,
    uint32_t* indices,
    uint32_t* sort_tmp,
    uint8_t* raw_out,
    size_t raw_cap,
    size_t& out_raw_len,
    bool vec_size_abi = false
) {
    out_raw_len = 0u;
    if (count == 0u)
        return true;

    const size_t total_raw = compute_pkt07_raw_size(entries, count, vec_size_abi);
    if (total_raw > raw_cap)
        return false;

    for (size_t i = 0u; i < count; ++i)
        indices[i] = static_cast<uint32_t>(i);

    stable_sort_cell_indices(entries, indices, sort_tmp, count);

    uint8_t* plane0 = raw_out;
    uint8_t* plane1 = raw_out + count;
    uint8_t* plane2 = raw_out + count * 2u;
    uint8_t* plane3 = raw_out + count * 3u;
    uint8_t* payload_planes = raw_out + count * 4u;
    uint8_t* sub_count_plane = raw_out + count * 36u;
    uint8_t* tail_cursor = raw_out + count * kPkt07PlaneCount;

    uint32_t prev_cell_idx = 0u;
    size_t i = 0u;

    // 8-wide L1-tiled AoS -> SoA transpose: replaces 32 strided single-byte stores per cell
    // with sequential 8-byte writes per byte plane (eliminates cache-set thrashing).
    for (; i + 8u <= count; i += 8u) {
        const CellDiffEntry* e[8];
        for (size_t k = 0u; k < 8u; ++k) {
            const CellDiffEntry& entry = entries[indices[i + k]];
            e[k] = &entry;
            const uint32_t cur_idx = entry.cell_idx;
            const uint32_t delta = cur_idx - prev_cell_idx;
            prev_cell_idx = cur_idx;

            plane0[i + k] = static_cast<uint8_t>(delta & 0xFFu);
            plane1[i + k] = static_cast<uint8_t>((delta >> 8) & 0xFFu);
            plane2[i + k] = static_cast<uint8_t>((delta >> 16) & 0xFFu);
            plane3[i + k] = static_cast<uint8_t>((delta >> 24) & 0xFFu);

            const size_t sub_bytes = cell_sub_bytes(entry, vec_size_abi);
            if ((sub_bytes & 31u) != 0u || (sub_bytes >> 5u) > 255u) {
                out_raw_len = 0u;
                return false;
            }
            sub_count_plane[i + k] = static_cast<uint8_t>(sub_bytes >> 5u);
            if (sub_bytes != 0u) {
                terrain_copy_bytes(tail_cursor, entry.sub_beg, sub_bytes);
                tail_cursor += sub_bytes;
            }
        }

        const uint8_t* p0 = e[0]->payload;
        const uint8_t* p1 = e[1]->payload;
        const uint8_t* p2 = e[2]->payload;
        const uint8_t* p3 = e[3]->payload;
        const uint8_t* p4 = e[4]->payload;
        const uint8_t* p5 = e[5]->payload;
        const uint8_t* p6 = e[6]->payload;
        const uint8_t* p7 = e[7]->payload;
        for (size_t b = 0u; b < 32u; ++b) {
            uint8_t* dst = payload_planes + b * count + i;
            dst[0] = p0[b];
            dst[1] = p1[b];
            dst[2] = p2[b];
            dst[3] = p3[b];
            dst[4] = p4[b];
            dst[5] = p5[b];
            dst[6] = p6[b];
            dst[7] = p7[b];
        }
    }

    for (; i < count; ++i) {
        const CellDiffEntry& entry = entries[indices[i]];
        const uint32_t cur_idx = entry.cell_idx;
        const uint32_t delta = cur_idx - prev_cell_idx;
        prev_cell_idx = cur_idx;

        plane0[i] = static_cast<uint8_t>(delta & 0xFFu);
        plane1[i] = static_cast<uint8_t>((delta >> 8) & 0xFFu);
        plane2[i] = static_cast<uint8_t>((delta >> 16) & 0xFFu);
        plane3[i] = static_cast<uint8_t>((delta >> 24) & 0xFFu);

        for (size_t b = 0u; b < 32u; ++b)
            payload_planes[b * count + i] = entry.payload[b];

        const size_t sub_bytes = cell_sub_bytes(entry, vec_size_abi);
        if ((sub_bytes & 31u) != 0u || (sub_bytes >> 5u) > 255u) {
            out_raw_len = 0u;
            return false;
        }
        sub_count_plane[i] = static_cast<uint8_t>(sub_bytes >> 5u);

        if (sub_bytes != 0u) {
            terrain_copy_bytes(tail_cursor, entry.sub_beg, sub_bytes);
            tail_cursor += sub_bytes;
        }
    }

    out_raw_len = total_raw;
    return true;
}

// Fast 128-bit digest for O(1) cohort-cache mismatch rejection (always followed by exact compare).
inline void hash_pkt07_key(
    uint32_t header0,
    uint32_t header1,
    uint32_t cell_count,
    const uint8_t* raw,
    size_t raw_len,
    uint64_t& out_a,
    uint64_t& out_b
) {
    uint64_t h1 = 0xCBF29CE484222325ull ^ (static_cast<uint64_t>(header0) | (static_cast<uint64_t>(header1) << 32));
    uint64_t h2 = 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(cell_count) | (static_cast<uint64_t>(raw_len) << 32));
    size_t i = 0u;
    while (i + 8u <= raw_len) {
        uint64_t w = 0u;
        for (size_t k = 0u; k < 8u; ++k)
            w |= static_cast<uint64_t>(raw[i + k]) << (k * 8u);
        h1 = (h1 ^ w) * 0x100000001B3ull;
        h2 = ((h2 << 13) | (h2 >> 51)) ^ (w * 0x9E3779B185EBCA87ull);
        i += 8u;
    }
    while (i < raw_len) {
        const uint64_t v = raw[i++];
        h1 = (h1 ^ v) * 0x100000001B3ull;
        h2 = ((h2 << 7) | (h2 >> 57)) ^ (v * 0xC2B2AE3D27D4EB4Full);
    }
    out_a = h1;
    out_b = h2;
}

// Multi-slot exact-match cohort wire cache for Packet 0x07.
// Healthy peers receiving the same terrain diff set skip deflation and copy the
// already-compressed wire bytes directly, while interleaved lagging peers do not evict them.
struct Pkt07CohortSlot {
    bool valid = false;
    uint64_t lru_stamp = 0u;
    uint32_t header0 = 0u;
    uint32_t header1 = 0u;
    uint32_t cell_count = 0u;
    uint64_t hash_a = 0u;
    uint64_t hash_b = 0u;
    size_t raw_len = 0u;
    size_t wire_len = 0u;
    uint8_t raw_buf[kPkt07CohortMaxRawBytes];
    uint8_t wire_buf[kPkt07CohortMaxWireBytes];
};

struct Pkt07CohortCache {
    Pkt07CohortSlot slots[kPkt07CohortSlots];
    uint64_t clock = 0u;
    uint64_t hits = 0u;
    uint64_t misses = 0u;

    void reset() {
        clock = 0u;
        hits = 0u;
        misses = 0u;
        for (size_t i = 0u; i < kPkt07CohortSlots; ++i) {
            slots[i].valid = false;
            slots[i].lru_stamp = 0u;
            slots[i].raw_len = 0u;
            slots[i].wire_len = 0u;
        }
    }

    const uint8_t* lookup(
        uint32_t header0,
        uint32_t header1,
        uint32_t cell_count,
        const uint8_t* raw,
        size_t raw_len,
        size_t& out_wire_len,
        uint64_t& out_hash_a,
        uint64_t& out_hash_b
    ) {
        out_wire_len = 0u;
        if (raw_len > kPkt07CohortMaxRawBytes) {
            out_hash_a = 0u;
            out_hash_b = 0u;
            ++misses;
            return nullptr;
        }
        hash_pkt07_key(header0, header1, cell_count, raw, raw_len, out_hash_a, out_hash_b);
        for (size_t i = 0u; i < kPkt07CohortSlots; ++i) {
            Pkt07CohortSlot& s = slots[i];
            if (!s.valid)
                continue;
            if (s.header0 != header0 || s.header1 != header1 || s.cell_count != cell_count ||
                s.raw_len != raw_len || s.hash_a != out_hash_a || s.hash_b != out_hash_b)
                continue;
            if (raw_len == 0u || terrain_bytes_equal(s.raw_buf, raw, raw_len)) {
                s.lru_stamp = ++clock;
                out_wire_len = s.wire_len;
                ++hits;
                return s.wire_buf;
            }
        }
        ++misses;
        return nullptr;
    }

    void store(
        uint32_t header0,
        uint32_t header1,
        uint32_t cell_count,
        uint64_t hash_a,
        uint64_t hash_b,
        const uint8_t* raw,
        size_t raw_len,
        const uint8_t* wire,
        size_t wire_len
    ) {
        if (raw_len > kPkt07CohortMaxRawBytes || wire_len > kPkt07CohortMaxWireBytes)
            return;
        size_t victim = 0u;
        uint64_t oldest = ~0ull;
        for (size_t i = 0u; i < kPkt07CohortSlots; ++i) {
            if (!slots[i].valid) {
                victim = i;
                break;
            }
            if (slots[i].lru_stamp < oldest) {
                oldest = slots[i].lru_stamp;
                victim = i;
            }
        }
        Pkt07CohortSlot& s = slots[victim];
        s.valid = true;
        s.lru_stamp = ++clock;
        s.header0 = header0;
        s.header1 = header1;
        s.cell_count = cell_count;
        s.hash_a = hash_a;
        s.hash_b = hash_b;
        s.raw_len = raw_len;
        s.wire_len = wire_len;
        if (raw_len != 0u)
            terrain_copy_bytes(s.raw_buf, raw, raw_len);
        if (wire_len != 0u)
            terrain_copy_bytes(s.wire_buf, wire, wire_len);
    }
};

// Generic exact-match LRU cohort wire cache for deflated Packet 0x0C & 0x14 payloads.
// Eliminates redundant per-peer miniz deflate passes during multi-peer joins and whole-block sync.
template <size_t kSlots, size_t kMaxRaw, size_t kMaxWire>
struct DeflateCohortCache {
    struct Slot {
        bool valid = false;
        uint64_t lru_stamp = 0u;
        uint32_t tag = 0u;
        uint64_t hash_a = 0u;
        uint64_t hash_b = 0u;
        size_t raw_len = 0u;
        size_t wire_len = 0u;
        uint8_t raw_buf[kMaxRaw];
        uint8_t wire_buf[kMaxWire];
    };

    Slot slots[kSlots];
    uint64_t clock = 0u;
    uint64_t hits = 0u;
    uint64_t misses = 0u;

    void reset() {
        clock = 0u;
        hits = 0u;
        misses = 0u;
        for (size_t i = 0u; i < kSlots; ++i) {
            slots[i].valid = false;
            slots[i].lru_stamp = 0u;
            slots[i].raw_len = 0u;
            slots[i].wire_len = 0u;
        }
    }

    const uint8_t* lookup(
        uint32_t tag,
        const uint8_t* raw,
        size_t raw_len,
        size_t& out_wire_len,
        uint64_t& out_hash_a,
        uint64_t& out_hash_b
    ) {
        out_wire_len = 0u;
        if (raw_len > kMaxRaw) {
            out_hash_a = 0u;
            out_hash_b = 0u;
            ++misses;
            return nullptr;
        }
        hash_pkt07_key(tag, 0u, static_cast<uint32_t>(raw_len), raw, raw_len, out_hash_a, out_hash_b);
        for (size_t i = 0u; i < kSlots; ++i) {
            Slot& s = slots[i];
            if (!s.valid)
                continue;
            if (s.tag != tag || s.raw_len != raw_len || s.hash_a != out_hash_a || s.hash_b != out_hash_b)
                continue;
            if (raw_len == 0u || terrain_bytes_equal(s.raw_buf, raw, raw_len)) {
                s.lru_stamp = ++clock;
                out_wire_len = s.wire_len;
                ++hits;
                return s.wire_buf;
            }
        }
        ++misses;
        return nullptr;
    }

    void store(
        uint32_t tag,
        uint64_t hash_a,
        uint64_t hash_b,
        const uint8_t* raw,
        size_t raw_len,
        const uint8_t* wire,
        size_t wire_len
    ) {
        if (raw_len > kMaxRaw || wire_len > kMaxWire || wire_len == 0u)
            return;
        size_t victim = 0u;
        uint64_t oldest = ~0ull;
        for (size_t i = 0u; i < kSlots; ++i) {
            if (!slots[i].valid) {
                victim = i;
                break;
            }
            if (slots[i].lru_stamp < oldest) {
                oldest = slots[i].lru_stamp;
                victim = i;
            }
        }
        Slot& s = slots[victim];
        s.valid = true;
        s.lru_stamp = ++clock;
        s.tag = tag;
        s.hash_a = hash_a;
        s.hash_b = hash_b;
        s.raw_len = raw_len;
        s.wire_len = wire_len;
        if (raw_len != 0u)
            terrain_copy_bytes(s.raw_buf, raw, raw_len);
        terrain_copy_bytes(s.wire_buf, wire, wire_len);
    }
};

using Pkt0CCohortCache = DeflateCohortCache<kPkt0CCohortSlots, kPkt0CCohortMaxRawBytes, kPkt0CCohortMaxWireBytes>;
using Pkt14CohortCache = DeflateCohortCache<kPkt14CohortSlots, kPkt14CohortMaxRawBytes, kPkt14CohortMaxWireBytes>;

// ---------------------------------------------------------------------------
// 5. O(1) lazy-resynced per-peer bitset whole-block queue deduplicator
// ---------------------------------------------------------------------------

struct PeerWholeBlockBitset {
    uintptr_t peer_key = 0u;
    uint64_t lru_stamp = 0u;
    const uint32_t* cached_beg = nullptr;
    const uint32_t* cached_end = nullptr;
    size_t cached_head = 0u;
    uint32_t cached_first = 0u;
    uint32_t cached_mid = 0u;
    uint32_t cached_last = 0u;
    uint32_t active_count = 0u;
    uint32_t overflow_count = 0u;
    uint64_t bits[kWholeBlockBitsetWords];
};

struct WholeBlockDedupCache {
    PeerWholeBlockBitset slots[kWholeBlockDedupPeerSlots];
    size_t last_slot_idx = 0u;
    uint64_t clock = 0u;
    uint64_t total_lookups = 0u;
    uint64_t fast_o1_lookups = 0u;
    uint64_t incremental_drains = 0u;
    uint64_t full_resyncs = 0u;

    void reset() {
        last_slot_idx = 0u;
        clock = 0u;
        total_lookups = 0u;
        fast_o1_lookups = 0u;
        incremental_drains = 0u;
        full_resyncs = 0u;
        for (size_t i = 0u; i < kWholeBlockDedupPeerSlots; ++i) {
            slots[i].peer_key = 0u;
            slots[i].lru_stamp = 0u;
            slots[i].cached_beg = nullptr;
            slots[i].cached_end = nullptr;
            slots[i].cached_head = 0u;
            slots[i].cached_first = 0u;
            slots[i].cached_mid = 0u;
            slots[i].cached_last = 0u;
            slots[i].active_count = 0u;
            slots[i].overflow_count = 0u;
            for (size_t w = 0u; w < kWholeBlockBitsetWords; ++w)
                slots[i].bits[w] = 0ull;
        }
    }

    PeerWholeBlockBitset* acquire_slot(uintptr_t peer_key) {
        if (last_slot_idx < kWholeBlockDedupPeerSlots && slots[last_slot_idx].peer_key == peer_key) {
            slots[last_slot_idx].lru_stamp = ++clock;
            return &slots[last_slot_idx];
        }
        size_t victim = 0u;
        uint64_t oldest = ~0ull;
        for (size_t i = 0u; i < kWholeBlockDedupPeerSlots; ++i) {
            if (slots[i].peer_key == peer_key) {
                slots[i].lru_stamp = ++clock;
                last_slot_idx = i;
                return &slots[i];
            }
            if (slots[i].peer_key == 0u) {
                victim = i;
                oldest = 0u;
            } else if (slots[i].lru_stamp < oldest) {
                oldest = slots[i].lru_stamp;
                victim = i;
            }
        }
        PeerWholeBlockBitset& s = slots[victim];
        last_slot_idx = victim;
        s.peer_key = peer_key;
        s.lru_stamp = ++clock;
        s.cached_beg = nullptr;
        s.cached_end = nullptr;
        s.cached_head = 0u;
        s.cached_first = 0u;
        s.cached_mid = 0u;
        s.cached_last = 0u;
        s.active_count = 0u;
        s.overflow_count = 0u;
        for (size_t w = 0u; w < kWholeBlockBitsetWords; ++w)
            s.bits[w] = 0ull;
        return &s;
    }

    static void clear_bits(PeerWholeBlockBitset& s) {
        if (s.active_count != 0u) {
            for (size_t w = 0u; w < kWholeBlockBitsetWords; ++w)
                s.bits[w] = 0ull;
        }
        s.active_count = 0u;
        s.overflow_count = 0u;
    }

    void rebuild_slot(
        PeerWholeBlockBitset& s,
        const uint32_t* beg,
        const uint32_t* end,
        size_t safe_head,
        size_t total_len
    ) {
        ++full_resyncs;
        clear_bits(s);
        for (size_t i = safe_head; i < total_len; ++i) {
            const uint32_t bid = beg[i];
            if (bid < kWholeBlockBitsetBlocks) {
                s.bits[bid >> 6u] |= (1ull << (bid & 63u));
            } else {
                ++s.overflow_count;
            }
        }
        s.active_count = static_cast<uint32_t>(total_len - safe_head);
        s.cached_beg = beg;
        s.cached_end = end;
        s.cached_head = safe_head;
        s.cached_first = (s.active_count != 0u) ? beg[safe_head] : 0u;
        s.cached_mid = (s.active_count != 0u) ? beg[safe_head + ((total_len - safe_head) >> 1u)] : 0u;
        s.cached_last = (s.active_count != 0u) ? beg[total_len - 1u] : 0u;
    }

    void sync_slot(
        PeerWholeBlockBitset& s,
        const uint32_t* beg,
        const uint32_t* end,
        size_t head
    ) {
        const size_t total_len = (beg && end && end >= beg) ? static_cast<size_t>(end - beg) : 0u;
        const size_t safe_head = (head <= total_len) ? head : total_len;
        const size_t active_len = total_len - safe_head;

        if (active_len == 0u) {
            if (s.active_count != 0u || s.cached_beg != beg || s.cached_end != end || s.cached_head != safe_head) {
                clear_bits(s);
                s.cached_beg = beg;
                s.cached_end = end;
                s.cached_head = safe_head;
                s.cached_first = 0u;
                s.cached_mid = 0u;
                s.cached_last = 0u;
            }
            return;
        }

        const uint32_t cur_first = beg[safe_head];
        const uint32_t cur_mid = beg[safe_head + (active_len >> 1u)];
        const uint32_t cur_last = beg[total_len - 1u];

        // Exact cursor & 3-point fingerprint match (0 work).
        if (beg == s.cached_beg && end == s.cached_end && safe_head == s.cached_head &&
            cur_first == s.cached_first && cur_mid == s.cached_mid && cur_last == s.cached_last) {
            return;
        }

        // Incremental front drain only: clear popped bits in O(popped) instead of scanning full queue.
        // Valid whenever the queue tail is untouched and popped count is smaller than active count.
        if (beg == s.cached_beg && end == s.cached_end &&
            safe_head > s.cached_head &&
            cur_last == s.cached_last &&
            s.active_count == static_cast<uint32_t>(total_len - s.cached_head) &&
            (safe_head - s.cached_head) < active_len) {
            ++incremental_drains;
            for (size_t i = s.cached_head; i < safe_head; ++i) {
                const uint32_t popped = beg[i];
                if (popped < kWholeBlockBitsetBlocks) {
                    s.bits[popped >> 6u] &= ~(1ull << (popped & 63u));
                } else if (s.overflow_count != 0u) {
                    --s.overflow_count;
                }
            }
            s.cached_head = safe_head;
            s.cached_first = cur_first;
            s.cached_mid = cur_mid;
            s.active_count = static_cast<uint32_t>(active_len);
            return;
        }

        rebuild_slot(s, beg, end, safe_head, total_len);
    }

    bool queue_contains(
        uintptr_t peer_key,
        const uint32_t* beg,
        const uint32_t* end,
        size_t head,
        uint32_t block_id,
        PeerWholeBlockBitset** out_slot = nullptr
    ) {
        ++total_lookups;
        PeerWholeBlockBitset* s = acquire_slot(peer_key);
        if (out_slot)
            *out_slot = s;

        sync_slot(*s, beg, end, head);
        if (s->active_count == 0u) {
            ++fast_o1_lookups;
            return false;
        }

        if (block_id < kWholeBlockBitsetBlocks) {
            ++fast_o1_lookups;
            return ((s->bits[block_id >> 6u] >> (block_id & 63u)) & 1ull) != 0ull;
        }

        if (s->overflow_count == 0u) {
            ++fast_o1_lookups;
            return false;
        }

        const size_t total_len = static_cast<size_t>(end - beg);
        const size_t safe_head = (head <= total_len) ? head : total_len;
        for (size_t i = safe_head; i < total_len; ++i) {
            if (beg[i] == block_id)
                return true;
        }
        return false;
    }

    void record_push(
        PeerWholeBlockBitset* s,
        const uint32_t* new_beg,
        const uint32_t* new_end,
        size_t new_head,
        uint32_t block_id
    ) {
        if (!s)
            return;
        const size_t total_len = (new_beg && new_end && new_end >= new_beg)
            ? static_cast<size_t>(new_end - new_beg)
            : 0u;
        const size_t safe_head = (new_head <= total_len) ? new_head : total_len;
        const size_t active_len = total_len - safe_head;

        if (block_id < kWholeBlockBitsetBlocks) {
            s->bits[block_id >> 6u] |= (1ull << (block_id & 63u));
        } else {
            ++s->overflow_count;
        }
        s->cached_beg = new_beg;
        s->cached_end = new_end;
        s->cached_head = safe_head;
        s->active_count = static_cast<uint32_t>(active_len);
        s->cached_first = (active_len != 0u) ? new_beg[safe_head] : 0u;
        s->cached_mid = (active_len != 0u) ? new_beg[safe_head + (active_len >> 1u)] : 0u;
        s->cached_last = (active_len != 0u) ? new_beg[total_len - 1u] : 0u;
    }
};

// Dual-build Packet 0x0C BlockSyncEntry wire & struct layout (matches Bend law Mp.pkt0c_*).
struct Pkt0CWireLayout {
    size_t hdr_bytes;
    size_t off_cells;
    size_t off_floats;
    size_t off_subvecs;
    size_t off_trailing;
};

constexpr Pkt0CWireLayout pkt0c_wire_layout(bool is_27184849) {
    return is_27184849
        ? Pkt0CWireLayout{17u, 0x18u, 0x30u, 0x48u, 0x60u}
        : Pkt0CWireLayout{13u, 0x10u, 0x28u, 0x40u, 0x58u};
}

inline size_t write_pkt0c_wire_header(const uint8_t* msg, const Pkt0CWireLayout& layout, uint8_t* out_hdr) {
    for (size_t i = 0; i < 4u; ++i)
        out_hdr[i] = msg[i];
    out_hdr[4] = msg[0x04u];
    for (size_t i = 0; i < 4u; ++i)
        out_hdr[5u + i] = msg[0x08u + i];
    for (size_t i = 0; i < 4u; ++i)
        out_hdr[9u + i] = msg[0x0Cu + i];
    if (layout.hdr_bytes == 17u) {
        for (size_t i = 0; i < 4u; ++i)
            out_hdr[13u + i] = msg[0x10u + i];
    }
    return layout.hdr_bytes;
}

} // namespace dt_mp_opt
