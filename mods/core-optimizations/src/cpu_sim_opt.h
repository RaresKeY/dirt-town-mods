/* Pure C++20 core CPU simulation optimizations for Dirt Town (core_optimizations.dll).
 *
 * Host-testable with zero OS, CRT, or game-binary dependencies.
 * Implements:
 *   1. FastDiv32 (power-of-2 shift/mask + 64-bit reciprocal multiply-high).
 *   2. Pooled O(1) ShadowEditIndex for Ground pending cell edits with overflow fallback.
 *   3. 512-slot epoch-keyed SoilStencilCache with 1-ring local sheet-free canonicalization.
 *   4. 128-slot ModelPartCache for immutable literals + verified hints + single-strlen scan.
 *   5. Pre-reserved save serialization buffer capacity estimator.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(DT_CORE_OPT_HOST_TEST) && !defined(DT_CORE_OPT_TELEMETRY)
#define DT_CORE_OPT_TELEMETRY 1
#endif

namespace dt_core_opt {

// Exact 32-byte GroundCell layout used in Ground base_cells, edit_map values, and sheet_cells.
struct GroundCell {
    float base_y;
    uint32_t meta[3];
    float thick[4];
};
static_assert(sizeof(GroundCell) == 32u, "GroundCell must be 32 bytes");

// Exact 24-byte std::vector<uint32_t> layout (MinGW libstdc++).
struct BlockSheetVec {
    const uint32_t* begin;
    const uint32_t* end;
    const uint32_t* cap;
};
static_assert(sizeof(BlockSheetVec) == 24u, "BlockSheetVec must be 24 bytes");

// Exact 12-byte LayerRef returned via sret by Ground::resolveLayer.
struct LayerRef {
    uint32_t cell;
    int32_t sheet_idx;
    uint32_t local_idx;
};
static_assert(sizeof(LayerRef) == 12u, "LayerRef must be 12 bytes");

// Exact 24-byte std::vector<uint8_t> layout for save serialization buffer.
struct StdVecU8 {
    uint8_t* begin;
    uint8_t* end;
    uint8_t* cap;
};
static_assert(sizeof(StdVecU8) == 24u, "StdVecU8 must be 24 bytes");

// Exact 64-byte Model part entry layout (leading libstdc++ std::string name).
struct ModelPartEntry {
    const char* name_data;
    size_t name_len;
    uint8_t rest[48];
};
static_assert(sizeof(ModelPartEntry) == 64u, "ModelPartEntry must be 64 bytes");

inline uint32_t float_to_bits(float v) {
    uint32_t bits = 0u;
    const auto* src = reinterpret_cast<const uint8_t*>(&v);
    auto* dst = reinterpret_cast<uint8_t*>(&bits);
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3];
    return bits;
}

inline float bits_to_float(uint32_t bits) {
    float v = 0.0f;
    const auto* src = reinterpret_cast<const uint8_t*>(&bits);
    auto* dst = reinterpret_cast<uint8_t*>(&v);
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3];
    return v;
}

// Bit-identical to stock left-to-right summation: (((base_y + t0) + t1) + t2) + t3.
inline float cell_top_height(const GroundCell& c) {
    return (((c.base_y + c.thick[0]) + c.thick[1]) + c.thick[2]) + c.thick[3];
}

inline bool cell_has_material(const GroundCell& c) {
    return (c.thick[0] > 0.0f) || (c.thick[1] > 0.0f) || (c.thick[2] > 0.0f) || (c.thick[3] > 0.0f);
}

// ============================================================================
// 1. Exact 32-bit unsigned division / modulo (power-of-2 + 64-bit reciprocal)
// ============================================================================
//
// Proof of exactness for all uint32_t n and non-power-of-2 uint32_t d >= 3:
//   Let M = floor((2^64 - 1) / d) + 1 = ceil(2^64 / d) = (2^64 + r) / d,
//   where 1 <= r <= d - 1 (since d is not a power of 2, d does not divide 2^64).
//   For n = q * d + rem (0 <= rem <= d - 1, 0 <= n <= 2^32 - 1):
//     n * M = q * 2^64 + (rem * 2^64 + n * r) / d.
//   Since rem <= d - 1 and n * r <= (2^32 - 1) * (d - 1) < 2^64,
//     0 <= rem * 2^64 + n * r < d * 2^64,
//   so floor((n * M) / 2^64) == q identically with zero correction step.
struct FastDiv32 {
    uint64_t magic = 0u;
    uint32_t divisor = 0u;
    uint32_t mask = 0u;
    uint8_t shift = 0u;
    uint8_t is_pow2 = 0u;
    uint8_t pad[2]{};

    static FastDiv32 from_divisor(uint32_t d) {
        FastDiv32 f{};
        if (d == 0u)
            return f;
        f.divisor = d;
        if ((d & (d - 1u)) == 0u) {
            f.is_pow2 = 1u;
            f.mask = d - 1u;
            uint8_t s = 0u;
            uint32_t tmp = d;
            while (tmp > 1u) {
                tmp >>= 1u;
                ++s;
            }
            f.shift = s;
        } else {
            f.is_pow2 = 0u;
            f.magic = (~uint64_t{0u} / static_cast<uint64_t>(d)) + 1ull;
        }
        return f;
    }

    inline uint32_t div(uint32_t n) const {
        if (is_pow2)
            return n >> shift;
        return static_cast<uint32_t>((static_cast<unsigned __int128>(n) * magic) >> 64u);
    }

    inline void divmod(uint32_t n, uint32_t& quot, uint32_t& rem) const {
        if (is_pow2) {
            quot = n >> shift;
            rem = n & mask;
            return;
        }
        const uint32_t q = static_cast<uint32_t>((static_cast<unsigned __int128>(n) * magic) >> 64u);
        quot = q;
        rem = n - q * divisor;
    }

    inline void cell_to_block_local(
        uint32_t cell,
        uint32_t blocks_x,
        uint32_t& out_row,
        uint32_t& out_col,
        uint32_t& out_block,
        uint32_t& out_local
    ) const {
        uint32_t row = 0u;
        uint32_t col = 0u;
        divmod(cell, row, col);
        out_row = row;
        out_col = col;
        out_block = (row >> 5u) * blocks_x + (col >> 5u);
        out_local = ((row & 31u) << 5u) | (col & 31u);
    }
};

// ============================================================================
// 2. Pooled O(1) Shadow Edit Index (SoA layout for L1/L2 bitmask density)
// ============================================================================
// Zero-initialized storage is immediately valid (slot encoding: 0 = empty,
// 1..kMaxShadowBlocks = slot_index + 1).
constexpr uint32_t kMaxGridBlocks = 65536u;
constexpr uint32_t kMaxShadowBlocks = 512u;

struct ShadowEditIndex {
    const void* bound_ground = nullptr;
    uint64_t total_tracked_edits = 0u;
    uint32_t allocated_slots = 0u;
    uint32_t free_top = 0u;
    uint8_t overflowed = 0u;
    uint8_t pad[7]{};

    // 0 = no slot assigned; otherwise (slot_idx + 1).
    uint16_t block_to_slot[kMaxGridBlocks]{};
    uint16_t free_slots[kMaxShadowBlocks]{};
    uint32_t slot_block_id[kMaxShadowBlocks]{};
    uint32_t slot_count[kMaxShadowBlocks]{};
    // SoA: 64 KiB compact presence bitmasks (128 B/block) separated from 4 MiB pointer table.
    uint64_t slot_present[kMaxShadowBlocks][16]{};
    void* slot_cells[kMaxShadowBlocks][1024]{};

    // O(allocated_slots) reset without scanning the full 65536-block table.
    void clear() {
        for (uint32_t i = 0u; i < allocated_slots; ++i) {
            const uint32_t bid = slot_block_id[i];
            if (bid < kMaxGridBlocks)
                block_to_slot[bid] = 0u;
            for (uint32_t w = 0u; w < 16u; ++w)
                slot_present[i][w] = 0ull;
            slot_block_id[i] = 0u;
            slot_count[i] = 0u;
        }
        allocated_slots = 0u;
        free_top = 0u;
        total_tracked_edits = 0u;
        overflowed = 0u;
    }

    void reset_for(const void* ground) {
        clear();
        bound_ground = ground;
    }

    inline bool can_serve(const void* ground, uint64_t stock_edit_count) const {
        return (ground == bound_ground) && (overflowed == 0u) && (total_tracked_edits == stock_edit_count);
    }

    // Returns edited cell pointer if present in the block, or nullptr if unedited.
    // Sets out_has_block_slot = false if the block has no shadow slot at all.
    inline void* lookup_in_block(uint32_t block_id, uint32_t local_idx, bool& out_has_block_slot) const {
        if (block_id >= kMaxGridBlocks) {
            out_has_block_slot = false;
            return nullptr;
        }
        const uint16_t enc = block_to_slot[block_id];
        if (enc == 0u) {
            out_has_block_slot = false;
            return nullptr;
        }
        out_has_block_slot = true;
        const uint32_t slot_idx = static_cast<uint32_t>(enc - 1u);
        const uint32_t word = local_idx >> 6u;
        const uint64_t bit = uint64_t{1u} << (local_idx & 63u);
        if ((slot_present[slot_idx][word] & bit) == 0ull)
            return nullptr;
        return slot_cells[slot_idx][local_idx];
    }

    inline void* lookup_if_present(uint32_t block_id, uint32_t local_idx) const {
        bool unused = false;
        return lookup_in_block(block_id, local_idx, unused);
    }

    // Insert or update a single edited cell pointer in O(1).
    // Returns false and marks overflowed if block_id or slot pool limits are exceeded.
    bool upsert(uint32_t block_id, uint32_t local_idx, void* cell_ptr) {
        if (overflowed != 0u || local_idx >= 1024u || cell_ptr == nullptr) {
            overflowed = 1u;
            return false;
        }
        if (block_id >= kMaxGridBlocks) {
            overflowed = 1u;
            return false;
        }
        uint16_t enc = block_to_slot[block_id];
        uint32_t slot_idx = 0u;
        if (enc == 0u) {
            if (free_top > 0u) {
                slot_idx = free_slots[--free_top];
            } else if (allocated_slots < kMaxShadowBlocks) {
                slot_idx = allocated_slots++;
            } else {
                overflowed = 1u;
                return false;
            }
            for (uint32_t w = 0u; w < 16u; ++w)
                slot_present[slot_idx][w] = 0ull;
            slot_block_id[slot_idx] = block_id;
            slot_count[slot_idx] = 0u;
            block_to_slot[block_id] = static_cast<uint16_t>(slot_idx + 1u);
        } else {
            slot_idx = static_cast<uint32_t>(enc - 1u);
        }

        const uint32_t word = local_idx >> 6u;
        const uint64_t bit = uint64_t{1u} << (local_idx & 63u);
        if ((slot_present[slot_idx][word] & bit) == 0ull) {
            slot_present[slot_idx][word] |= bit;
            ++slot_count[slot_idx];
            ++total_tracked_edits;
        }
        slot_cells[slot_idx][local_idx] = cell_ptr;
        return true;
    }

    // O(1) flush of a single block back to the free-slot stack.
    void clear_block(uint32_t block_id) {
        if (block_id >= kMaxGridBlocks)
            return;
        const uint16_t enc = block_to_slot[block_id];
        if (enc == 0u)
            return;
        const uint32_t slot_idx = static_cast<uint32_t>(enc - 1u);
        const uint32_t cnt = slot_count[slot_idx];
        if (total_tracked_edits >= cnt) {
            total_tracked_edits -= cnt;
        } else {
            total_tracked_edits = 0u;
            overflowed = 1u;
        }
        for (uint32_t w = 0u; w < 16u; ++w)
            slot_present[slot_idx][w] = 0ull;
        slot_block_id[slot_idx] = 0u;
        slot_count[slot_idx] = 0u;
        block_to_slot[block_id] = 0u;
        if (free_top < kMaxShadowBlocks)
            free_slots[free_top++] = static_cast<uint16_t>(slot_idx);
    }

    // Automatically exit overflow fallback once stock's edit map drains back to empty.
    void recover_if_empty(const void* ground, uint64_t stock_edit_count) {
        if (stock_edit_count == 0u && (overflowed != 0u || total_tracked_edits != 0u || bound_ground != ground)) {
            reset_for(ground);
        }
    }
};

// ============================================================================
// 3. 512-Slot Epoch-Keyed Soil-Stencil Cache & Exact Stencil Evaluators
// ============================================================================
constexpr size_t kSoilStencilSlots = 512u;
constexpr uint32_t kSoilStencilMask = static_cast<uint32_t>(kSoilStencilSlots - 1u);

// Exact IEEE-754 float constants verified against stock build 27140130.
constexpr float kStencilNegInf = -1.0e30f;    // 0xF149F2CA
constexpr float kStencilNegThresh = -1.0e29f; // 0xEFA18F08
constexpr float kRidgeMinFactor = 0.05f;      // 0x3D4CCCCD
constexpr float kRidgeMaxFactor = 1.0f;       // 0x3F800000
constexpr float kClipSheetEps = 0.0001f;      // 0x38D1B717

// Check the 3x3 1-ring of 32x32 blocks around (bx, by) for any active sheets.
// Stencil radius is <= 3 cells (wall) / <= 2 cells (ridge), strictly within 1 block ring.
inline bool has_local_sheets_1ring(
    const BlockSheetVec* block_sheets,
    uint32_t blocks_x,
    uint32_t blocks_y,
    uint32_t bx,
    uint32_t by
) {
    if (!block_sheets || blocks_x == 0u || blocks_y == 0u)
        return false;
    const uint32_t x0 = (bx > 0u) ? (bx - 1u) : 0u;
    const uint32_t x1 = (bx + 1u < blocks_x) ? (bx + 1u) : (blocks_x - 1u);
    const uint32_t y0 = (by > 0u) ? (by - 1u) : 0u;
    const uint32_t y1 = (by + 1u < blocks_y) ? (by + 1u) : (blocks_y - 1u);
    for (uint32_t ny = y0; ny <= y1; ++ny) {
        const uint32_t row_base = ny * blocks_x;
        for (uint32_t nx = x0; nx <= x1; ++nx) {
            const BlockSheetVec& vec = block_sheets[row_base + nx];
            if (vec.begin != vec.end)
                return true;
        }
    }
    return false;
}

// CoreSimOpt.stencil_y_key: canonicalize to 0 when the 1-ring neighborhood is sheet-free.
inline uint32_t stencil_y_key(bool has_local_sheets, float y) {
    return has_local_sheets ? float_to_bits(y) : 0u;
}

struct WallCacheSlot {
    uint64_t epoch;
    uint32_t cell;
    uint32_t y_key;
    float value;
    uint32_t pad;
};

struct RidgeCacheSlot {
    uint64_t epoch;
    uint32_t cell;
    uint32_t y_key;
    uint32_t cell_top_bits;
    float value;
};

struct SoilStencilCache {
    const void* bound_world = nullptr;
    uint64_t bound_terrain_epoch = 0u;
    uint64_t bound_ground_rev = 0u;
    uint64_t current_epoch = 0u;

    // 1-block memo for 3x3 1-ring sheet check (invalidated automatically when epoch changes).
    uint64_t last_ring_epoch = 0u;
    uint32_t last_ring_block = 0u;
    uint8_t last_ring_has_sheets = 0u;
    uint8_t pad[3]{};

#ifdef DT_CORE_OPT_TELEMETRY
    uint64_t wall_hits = 0u;
    uint64_t wall_misses = 0u;
    uint64_t ridge_hits = 0u;
    uint64_t ridge_misses = 0u;
#endif

    WallCacheSlot wall[kSoilStencilSlots]{};
    RidgeCacheSlot ridge[kSoilStencilSlots]{};

    void clear_entries() {
        for (size_t i = 0u; i < kSoilStencilSlots; ++i) {
            wall[i].epoch = 0u;
            ridge[i].epoch = 0u;
        }
        last_ring_epoch = 0u;
    }

    void reset() {
        bound_world = nullptr;
        bound_terrain_epoch = 0u;
        bound_ground_rev = 0u;
        current_epoch = 0u;
        last_ring_epoch = 0u;
        last_ring_block = 0u;
        last_ring_has_sheets = 0u;
#ifdef DT_CORE_OPT_TELEMETRY
        wall_hits = 0u;
        wall_misses = 0u;
        ridge_hits = 0u;
        ridge_misses = 0u;
#endif
        clear_entries();
    }

    // O(1) epoch synchronization; never clears arrays unless 64-bit generation wraps.
    inline uint64_t sync_epoch(const void* world, uint64_t terrain_epoch, uint64_t ground_rev) {
        if (current_epoch == 0u || world != bound_world || terrain_epoch != bound_terrain_epoch
            || ground_rev != bound_ground_rev) {
            bound_world = world;
            bound_terrain_epoch = terrain_epoch;
            bound_ground_rev = ground_rev;
            ++current_epoch;
            if (current_epoch == 0u) {
                clear_entries();
                current_epoch = 1u;
            }
        }
        return current_epoch;
    }

    inline bool check_local_sheets_cached(
        uint64_t epoch,
        bool any_sheets_globally,
        const BlockSheetVec* block_sheets,
        uint32_t blocks_x,
        uint32_t blocks_y,
        uint32_t bx,
        uint32_t by
    ) {
        if (!any_sheets_globally)
            return false;
        const uint32_t block = by * blocks_x + bx;
        if (last_ring_epoch == epoch && last_ring_block == block)
            return last_ring_has_sheets != 0u;
        const bool has = has_local_sheets_1ring(block_sheets, blocks_x, blocks_y, bx, by);
        last_ring_epoch = epoch;
        last_ring_block = block;
        last_ring_has_sheets = has ? 1u : 0u;
        return has;
    }

    // 2D spatial 32x16 tile indexing: zero conflict misses across any contiguous 32x16
    // terrain footprint when sheet-free (y_key == 0), while dispersing y layers inside sheets.
    static inline uint32_t spatial_slot_index(uint32_t col, uint32_t row, uint32_t y_key) {
        const uint32_t spatial = ((row & 15u) << 5u) | (col & 31u);
        const uint32_t y_mix = (y_key * 2654435761u) >> 23u;
        return (spatial ^ y_mix) & kSoilStencilMask;
    }

    inline bool lookup_wall(
        uint64_t epoch,
        uint32_t col,
        uint32_t row,
        uint32_t cell,
        uint32_t y_key,
        float& out_val
    ) {
        const WallCacheSlot& s = wall[spatial_slot_index(col, row, y_key)];
        if (s.epoch == epoch && s.cell == cell && s.y_key == y_key) {
            out_val = s.value;
#ifdef DT_CORE_OPT_TELEMETRY
            ++wall_hits;
#endif
            return true;
        }
#ifdef DT_CORE_OPT_TELEMETRY
        ++wall_misses;
#endif
        return false;
    }

    inline void store_wall(
        uint64_t epoch,
        uint32_t col,
        uint32_t row,
        uint32_t cell,
        uint32_t y_key,
        float val
    ) {
        WallCacheSlot& s = wall[spatial_slot_index(col, row, y_key)];
        s.epoch = epoch;
        s.cell = cell;
        s.y_key = y_key;
        s.value = val;
    }

    inline bool lookup_ridge(
        uint64_t epoch,
        uint32_t col,
        uint32_t row,
        uint32_t cell,
        uint32_t y_key,
        uint32_t cell_top_bits,
        float& out_val
    ) {
        const RidgeCacheSlot& s = ridge[spatial_slot_index(col, row, y_key)];
        if (s.epoch == epoch && s.cell == cell && s.y_key == y_key && s.cell_top_bits == cell_top_bits) {
            out_val = s.value;
#ifdef DT_CORE_OPT_TELEMETRY
            ++ridge_hits;
#endif
            return true;
        }
#ifdef DT_CORE_OPT_TELEMETRY
        ++ridge_misses;
#endif
        return false;
    }

    inline void store_ridge(
        uint64_t epoch,
        uint32_t col,
        uint32_t row,
        uint32_t cell,
        uint32_t y_key,
        uint32_t cell_top_bits,
        float val
    ) {
        RidgeCacheSlot& s = ridge[spatial_slot_index(col, row, y_key)];
        s.epoch = epoch;
        s.cell = cell;
        s.y_key = y_key;
        s.cell_top_bits = cell_top_bits;
        s.value = val;
    }
};

// Exact stock neighborWallHeight arithmetic over 4 cardinal directions * 3 steps.
// `read_height(col, row)` returns surface height at valid in-bounds (col, row).
template <typename ReadHeightFn>
inline float compute_neighbor_wall_height(
    uint32_t col,
    uint32_t row,
    uint32_t width,
    uint32_t height,
    ReadHeightFn&& read_height
) {
    const float center_h = read_height(col, row);
    const int32_t cx = static_cast<int32_t>(col);
    const int32_t cy = static_cast<int32_t>(row);
    const int32_t w = static_cast<int32_t>(width);
    const int32_t h = static_cast<int32_t>(height);

    static constexpr int32_t kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    float s[4][3];
    for (int d = 0; d < 4; ++d) {
        for (int step = 1; step <= 3; ++step) {
            const int32_t nx = cx + kDirs[d][0] * step;
            const int32_t ny = cy + kDirs[d][1] * step;
            if ((nx | ny) < 0 || nx >= w || ny >= h) {
                s[d][step - 1] = kStencilNegInf;
            } else {
                s[d][step - 1] = read_height(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny));
            }
        }
    }

    auto fmax_stock = [](float a, float b) -> float { return (a > b) ? a : b; };
    float best = kStencilNegInf;

    // Direction pairs: (+x vs -x[0]), (-x vs +x[0]), (+y vs -y[0]), (-y vs +y[0]).
    static constexpr int kOpp[4] = {1, 0, 3, 2};
    for (int d = 0; d < 4; ++d) {
        const float opp = s[kOpp[d]][0];
        float slope = 0.0f;
        float slope2 = 0.0f;
        float slope3 = 0.0f;
        if (opp > kStencilNegThresh) {
            slope = fmax_stock(center_h - opp, 0.0f);
            slope2 = slope + slope;
            slope3 = slope * 3.0f;
        }
        best = fmax_stock(s[d][0] - slope, best);
        best = fmax_stock(s[d][1] - slope2, best);
        best = fmax_stock(s[d][2] - slope3, best);
    }

    return (best > kStencilNegThresh) ? best : center_h;
}

// Exact stock ridgeFactor arithmetic over 4 cardinal directions * 2 steps.
template <typename ReadHeightFn>
inline float compute_ridge_factor(
    float cell_top,
    uint32_t col,
    uint32_t row,
    uint32_t width,
    uint32_t height,
    ReadHeightFn&& read_height
) {
    const int32_t cx = static_cast<int32_t>(col);
    const int32_t cy = static_cast<int32_t>(row);
    const int32_t w = static_cast<int32_t>(width);
    const int32_t h = static_cast<int32_t>(height);

    static constexpr int32_t kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    float s[4][2];
    for (int d = 0; d < 4; ++d) {
        for (int step = 1; step <= 2; ++step) {
            const int32_t nx = cx + kDirs[d][0] * step;
            const int32_t ny = cy + kDirs[d][1] * step;
            if ((nx | ny) < 0 || nx >= w || ny >= h) {
                s[d][step - 1] = kStencilNegInf;
            } else {
                s[d][step - 1] = read_height(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny));
            }
        }
    }

    auto fmax_stock = [](float a, float b) -> float { return (a > b) ? a : b; };
    auto fmin_stock = [](float a, float b) -> float { return (a < b) ? a : b; };

    float sum = 0.0f;
    int32_t cnt = 0;
    if (s[0][0] > kStencilNegThresh) {
        sum += s[0][0];
        ++cnt;
    }
    if (s[1][0] > kStencilNegThresh) {
        sum += s[1][0];
        ++cnt;
    }
    if (s[2][0] > kStencilNegThresh) {
        sum += s[2][0];
        ++cnt;
    }
    if (s[3][0] > kStencilNegThresh) {
        sum += s[3][0];
        ++cnt;
    }

    const float avg = (cnt != 0) ? (sum / static_cast<float>(cnt)) : cell_top;
    float f1 = -((cell_top - avg) * 2.0f) + kRidgeMaxFactor;
    f1 = fmax_stock(kRidgeMinFactor, f1);
    f1 = fmin_stock(kRidgeMaxFactor, f1);

    float prom = 0.0f;
    if (s[0][0] > kStencilNegThresh && s[1][0] > kStencilNegThresh) {
        const float hi = fmax_stock(s[1][0], s[0][0]);
        prom = fmax_stock(cell_top - hi, prom);
    }
    if (s[0][1] > kStencilNegThresh && s[1][1] > kStencilNegThresh) {
        const float hi = fmax_stock(s[1][1], s[0][1]);
        prom = fmax_stock(cell_top - hi, prom);
    }
    if (s[2][0] > kStencilNegThresh && s[3][0] > kStencilNegThresh) {
        const float hi = fmax_stock(s[3][0], s[2][0]);
        prom = fmax_stock(cell_top - hi, prom);
    }
    if (s[2][1] > kStencilNegThresh && s[3][1] > kStencilNegThresh) {
        const float hi = fmax_stock(s[3][1], s[2][1]);
        prom = fmax_stock(cell_top - hi, prom);
    }

    float f2 = -(prom * 4.0f) + kRidgeMaxFactor;
    f2 = fmax_stock(kRidgeMinFactor, f2);
    f2 = fmin_stock(kRidgeMaxFactor, f2);
    return fmin_stock(f2, f1);
}

// ============================================================================
// 4. Cached Model::findPartByName (128-slot direct-mapped + single strlen)
// ============================================================================
constexpr size_t kModelPartCacheSlots = 128u;
constexpr uint32_t kModelPartCacheMask = static_cast<uint32_t>(kModelPartCacheSlots - 1u);

inline size_t inline_cstr_len(const char* s) {
    if (!s)
        return 0u;
    const char* p = s;
    while (*p != '\0')
        ++p;
    return static_cast<size_t>(p - s);
}

inline bool inline_bytes_eq(const char* a, const char* b, size_t len) {
    size_t i = 0u;
    for (; i + 8u <= len; i += 8u) {
        uint64_t va = 0u;
        uint64_t vb = 0u;
        for (size_t k = 0u; k < 8u; ++k) {
            va |= static_cast<uint64_t>(static_cast<uint8_t>(a[i + k])) << (k * 8u);
            vb |= static_cast<uint64_t>(static_cast<uint8_t>(b[i + k])) << (k * 8u);
        }
        if (va != vb)
            return false;
    }
    for (; i < len; ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

inline int32_t linear_find_part(
    const ModelPartEntry* parts_begin,
    size_t count,
    const char* name,
    size_t name_len
) {
    for (size_t i = 0u; i < count; ++i) {
        if (parts_begin[i].name_len == name_len) {
            if (name_len == 0u || inline_bytes_eq(parts_begin[i].name_data, name, name_len))
                return static_cast<int32_t>(i);
        }
    }
    return -1;
}

struct ModelPartSlot {
    const void* model;
    const ModelPartEntry* parts_begin;
    const ModelPartEntry* parts_end;
    const char* name_ptr;
    int32_t index;
    uint32_t name_len;
    uint8_t immutable_key;
    uint8_t pad[7];
};

struct ModelPartCache {
    uintptr_t immutable_base = 0u;
    uintptr_t immutable_size = 0u;
#ifdef DT_CORE_OPT_TELEMETRY
    uint64_t hits = 0u;
    uint64_t verified_hint_hits = 0u;
    uint64_t misses = 0u;
#endif
    ModelPartSlot slots[kModelPartCacheSlots]{};

    void clear_slots() {
        for (size_t i = 0u; i < kModelPartCacheSlots; ++i) {
            slots[i] = {nullptr, nullptr, nullptr, nullptr, -1, 0u, 0u, {0u, 0u, 0u, 0u, 0u, 0u, 0u}};
        }
    }

    void reset(uintptr_t ro_base = 0u, uintptr_t ro_size = 0u) {
        immutable_base = ro_base;
        immutable_size = ro_size;
#ifdef DT_CORE_OPT_TELEMETRY
        hits = 0u;
        verified_hint_hits = 0u;
        misses = 0u;
#endif
        clear_slots();
    }

    inline bool is_immutable_literal(const char* name) const {
        if (immutable_size == 0u || name == nullptr)
            return false;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(name);
        return (addr >= immutable_base) && ((addr - immutable_base) < immutable_size);
    }

    static inline uint32_t slot_index(const void* model, const char* name) {
        const uint64_t a = reinterpret_cast<uintptr_t>(model);
        const uint64_t b = reinterpret_cast<uintptr_t>(name);
        uint64_t h = (a * 0x9E3779B97F4A7C15ull) ^ (b * 0xBF58476D1CE4E5B9ull);
        h ^= (h >> 30u);
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= (h >> 27u);
        return static_cast<uint32_t>(h) & kModelPartCacheMask;
    }

    int32_t lookup(
        const void* model,
        const ModelPartEntry* parts_begin,
        const ModelPartEntry* parts_end,
        const char* name,
        bool allow_cache = true
    ) {
        if (parts_begin == parts_end)
            return -1;
        const size_t count = static_cast<size_t>(
            reinterpret_cast<uintptr_t>(parts_end) - reinterpret_cast<uintptr_t>(parts_begin)
        ) >> 6u;
        if (count == 0u)
            return -1;

        if (!allow_cache || model == nullptr) {
            const size_t len = inline_cstr_len(name);
            return linear_find_part(parts_begin, count, name, len);
        }

        const bool is_imm = is_immutable_literal(name);
        const uint32_t idx = slot_index(model, name);
        ModelPartSlot& slot = slots[idx];

        const bool key_match = (slot.model == model) && (slot.parts_begin == parts_begin)
                            && (slot.parts_end == parts_end) && (slot.name_ptr == name);
        // For immutable .rdata literals, skip strlen using cached slot.name_len, but ALWAYS verify
        // the live ModelPartEntry bytes so freed/reallocated Models at the same address cannot alias.
        if (is_imm && key_match && slot.immutable_key != 0u && slot.index >= 0) {
            const size_t cand = static_cast<size_t>(slot.index);
            const size_t cached_len = static_cast<size_t>(slot.name_len);
            if (cand < count && parts_begin[cand].name_len == cached_len
                && (cached_len == 0u || inline_bytes_eq(parts_begin[cand].name_data, name, cached_len))) {
#ifdef DT_CORE_OPT_TELEMETRY
                ++hits;
#endif
                return slot.index;
            }
        }

        const size_t name_len = inline_cstr_len(name);

        // For non-immutable pointers (e.g. heap std::string::c_str() or stack buffers),
        // verify the cached part's exact bytes before returning a hit (zero stale aliasing).
        if (!is_imm && key_match && slot.index >= 0) {
            const size_t cand = static_cast<size_t>(slot.index);
            if (cand < count && parts_begin[cand].name_len == name_len
                && (name_len == 0u || inline_bytes_eq(parts_begin[cand].name_data, name, name_len))) {
#ifdef DT_CORE_OPT_TELEMETRY
                ++verified_hint_hits;
#endif
                return slot.index;
            }
        }

#ifdef DT_CORE_OPT_TELEMETRY
        ++misses;
#endif
        const int32_t found = linear_find_part(parts_begin, count, name, name_len);
        // Cache only positive matches (verified on read) so negative lookups can never poison
        // a newly allocated Model reusing the same address and part-vector span.
        if (found >= 0 && name_len <= 0xFFFFFFFFu) {
            slot.model = model;
            slot.parts_begin = parts_begin;
            slot.parts_end = parts_end;
            slot.name_ptr = name;
            slot.index = found;
            slot.name_len = static_cast<uint32_t>(name_len);
            slot.immutable_key = is_imm ? 1u : 0u;
        }
        return found;
    }
};

// ============================================================================
// 5. Save Serialization Buffer Capacity Estimator
// ============================================================================
inline size_t estimate_save_reserve_bytes(size_t ground_bytes, size_t machine_bytes) {
    constexpr size_t kMinReserve = 64u * 1024u;
    constexpr size_t kHeadroom = 256u * 1024u;
    constexpr size_t kMaxReserve = 128u * 1024u * 1024u;
    const size_t g = (ground_bytes > kMaxReserve) ? kMaxReserve : ground_bytes;
    const size_t m = (machine_bytes > (kMaxReserve / 4u)) ? (kMaxReserve / 4u) : machine_bytes;
    size_t est = g + m * 4u + kHeadroom;
    if (est < kMinReserve)
        est = kMinReserve;
    if (est > kMaxReserve)
        est = kMaxReserve;
    return est;
}

} // namespace dt_core_opt
