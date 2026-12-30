/* Host unit tests, differential oracles, and deterministic microbenchmarks
 * for Dirt Town Core CPU Simulation Optimizations (cpu_sim_opt.h).
 *
 * Build & run with ASan + UBSan:
 *   clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *     -DDT_CORE_OPT_HOST_TEST -Imods/core-optimizations/src \
 *     mods/core-optimizations/tests/test_cpu_sim_opt.cpp -o /tmp/test_cpu_sim_opt \
 *     && /tmp/test_cpu_sim_opt
 */

#include "core_opt_common.h"
#include "cpu_sim_opt.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace dt_core_opt;

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

struct SplitMix64 {
    uint64_t state;
    explicit SplitMix64(uint64_t seed) : state(seed) {}
    uint64_t next_u64() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31u);
    }
    uint32_t next_u32() { return static_cast<uint32_t>(next_u64()); }
};

// ============================================================================
// 1. FastDiv32 exact parity tests
// ============================================================================
void test_fast_div32() {
    // Zero-divisor guard
    {
        const FastDiv32 zero = FastDiv32::from_divisor(0u);
        CHECK(zero.divisor == 0u);
    }

    const uint32_t widths[] = {
        1u, 2u, 3u, 5u, 7u, 31u, 32u, 64u, 96u, 128u, 256u, 320u,
        512u, 1024u, 1536u, 2048u, 2720u, 4095u, 4096u, 65535u, 1000003u, 0xFFFFFFFFu
    };

    SplitMix64 rng(0x123456789ABCDEF0ull);
    for (uint32_t w : widths) {
        const FastDiv32 fd = FastDiv32::from_divisor(w);
        CHECK(fd.divisor == w);
        CHECK(fd.is_pow2 == (((w & (w - 1u)) == 0u) ? 1u : 0u));

        // Deterministic boundary values around multiples of w and uint32 limits.
        const uint32_t boundaries[] = {
            0u, 1u, 2u,
            (w > 0u) ? (w - 1u) : 0u,
            w,
            w + 1u,
            w * 2u - 1u,
            w * 2u,
            w * 32u - 1u,
            w * 32u,
            w * 32u + 1u,
            0x7FFFFFFEu, 0x7FFFFFFFu, 0x80000000u,
            0xFFFFFFFEu, 0xFFFFFFFFu
        };
        for (uint32_t n : boundaries) {
            uint32_t q = 0u;
            uint32_t r = 0u;
            fd.divmod(n, q, r);
            CHECK(q == n / w);
            CHECK(r == n % w);
            CHECK(fd.div(n) == n / w);
        }

        // 100,000+ randomized cell indices (dense low range + full 32-bit range).
        const uint32_t samples = (w == 256u || w == 512u || w == 1024u || w == 96u || w == 320u
                                  || w == 1536u || w == 2720u)
            ? 20000u
            : 2000u;
        const uint32_t blocks_x = (w >= 32u) ? (w >> 5u) : 1u;
        for (uint32_t i = 0u; i < samples; ++i) {
            const uint32_t n = (i < samples / 2u) ? (rng.next_u32() % (w < 65536u ? w * 2048u : 0x7FFFFFFFu))
                                                  : rng.next_u32();
            uint32_t q = 0u;
            uint32_t r = 0u;
            fd.divmod(n, q, r);
            CHECK(q == n / w);
            CHECK(r == n % w);
            CHECK(fd.div(n) == n / w);

            if ((w & 31u) == 0u && n < w * 2048u) {
                uint32_t row = 0u, col = 0u, blk = 0u, loc = 0u;
                fd.cell_to_block_local(n, blocks_x, row, col, blk, loc);
                CHECK(row == n / w);
                CHECK(col == n % w);
                CHECK(blk == (row >> 5u) * blocks_x + (col >> 5u));
                CHECK(loc == (((row & 31u) << 5u) | (col & 31u)));
            }
        }
    }
    std::printf("[PASS] test_fast_div32\n");
}

// ============================================================================
// 2. ShadowEditIndex 1,000,000-op randomized differential oracle
// ============================================================================
void test_shadow_edit_index_oracle() {
    auto shadow = std::make_unique<ShadowEditIndex>();
    const uint32_t blocks_x = 32u;
    const uint32_t blocks_y = 24u;
    const uint32_t width = blocks_x * 32u;
    const uint32_t height = blocks_y * 32u;
    const uint32_t total_blocks = blocks_x * blocks_y;
    const FastDiv32 fd = FastDiv32::from_divisor(width);

    int dummy_ground_a = 1;
    int dummy_ground_b = 2;
    shadow->reset_for(&dummy_ground_a);

    std::vector<GroundCell> base_cells(static_cast<size_t>(width) * height);
    std::vector<uint32_t> block_edit_count(total_blocks, 0u);
    std::unordered_map<uint32_t, std::unique_ptr<GroundCell>> oracle;

    auto read_oracle = [&](uint32_t cell) -> GroundCell* {
        auto it = oracle.find(cell);
        return (it != oracle.end()) ? it->second.get() : &base_cells[cell];
    };

    auto write_cell = [&](uint32_t cell, float h, bool quiet) {
        (void)quiet;
        uint32_t row = 0u, col = 0u, blk = 0u, loc = 0u;
        fd.cell_to_block_local(cell, blocks_x, row, col, blk, loc);
        auto it = oracle.find(cell);
        if (it != oracle.end()) {
            it->second->base_y = h;
            // Existing node updated in place; shadow pointer stays identical.
            CHECK(shadow->lookup_if_present(blk, loc) == it->second.get());
        } else {
            auto node = std::make_unique<GroundCell>();
            node->base_y = h;
            GroundCell* ptr = node.get();
            oracle.emplace(cell, std::move(node));
            ++block_edit_count[blk];
            CHECK(shadow->upsert(blk, loc, ptr));
        }
    };

    auto flush_block = [&](uint32_t blk) {
        const uint32_t bx = blk % blocks_x;
        const uint32_t by = blk / blocks_x;
        for (uint32_t dy = 0u; dy < 32u; ++dy) {
            const uint32_t row = by * 32u + dy;
            for (uint32_t dx = 0u; dx < 32u; ++dx) {
                const uint32_t cell = row * width + bx * 32u + dx;
                auto it = oracle.find(cell);
                if (it != oracle.end()) {
                    base_cells[cell] = *it->second;
                    oracle.erase(it);
                }
            }
        }
        block_edit_count[blk] = 0u;
        shadow->clear_block(blk);
    };

    auto flush_all = [&]() {
        for (uint32_t b = 0u; b < total_blocks; ++b) {
            if (block_edit_count[b] != 0u)
                flush_block(b);
        }
    };

    // Keep edited working set inside 128 hot blocks during the 1M randomized ops so we test
    // heavy churn + recycling without prematurely triggering overflow (overflow tested separately).
    SplitMix64 rng(0xCAFEBABE12345678ull);
    constexpr uint32_t kOps = 1000000u;
    uint32_t reads = 0u;
    uint32_t writes = 0u;
    uint32_t flushes = 0u;

    for (uint32_t step = 0u; step < kOps; ++step) {
        const uint32_t roll = rng.next_u32() % 1000u;
        if (roll < 700u) {
            // Read
            const uint32_t blk = rng.next_u32() % 128u;
            const uint32_t bx = blk % blocks_x;
            const uint32_t by = blk / blocks_x;
            const uint32_t loc = rng.next_u32() & 1023u;
            const uint32_t cell = (by * 32u + (loc >> 5u)) * width + (bx * 32u + (loc & 31u));

            CHECK(shadow->can_serve(&dummy_ground_a, oracle.size()));
            GroundCell* got = nullptr;
            if (block_edit_count[blk] == 0u) {
                got = &base_cells[cell];
            } else {
                bool has_slot = false;
                void* p = shadow->lookup_in_block(blk, loc, has_slot);
                CHECK(has_slot);
                got = p ? static_cast<GroundCell*>(p) : &base_cells[cell];
            }
            CHECK(got == read_oracle(cell));
            ++reads;
        } else if (roll < 920u) {
            // Normal or quiet write
            const uint32_t blk = rng.next_u32() % 128u;
            const uint32_t bx = blk % blocks_x;
            const uint32_t by = blk / blocks_x;
            const uint32_t loc = rng.next_u32() & 1023u;
            const uint32_t cell = (by * 32u + (loc >> 5u)) * width + (bx * 32u + (loc & 31u));
            write_cell(cell, static_cast<float>(step & 0xFFu) * 0.25f, roll >= 850u);
            CHECK(shadow->total_tracked_edits == oracle.size());
            ++writes;
        } else if (roll < 995u) {
            // Flush single block
            const uint32_t blk = rng.next_u32() % 128u;
            flush_block(blk);
            CHECK(shadow->total_tracked_edits == oracle.size());
            ++flushes;
        } else if (roll < 998u) {
            // Flush all
            flush_all();
            CHECK(shadow->total_tracked_edits == 0u);
            CHECK(oracle.empty());
        } else {
            // Reinit
            oracle.clear();
            for (uint32_t& c : block_edit_count)
                c = 0u;
            shadow->reset_for(&dummy_ground_a);
            CHECK(shadow->total_tracked_edits == 0u);
            CHECK(shadow->allocated_slots == 0u);
        }
    }

    // Overflow & recovery test (> kMaxShadowBlocks simultaneously edited blocks)
    shadow->reset_for(&dummy_ground_a);
    std::vector<GroundCell> dummy_nodes(kMaxShadowBlocks + 4u);
    for (uint32_t b = 0u; b < kMaxShadowBlocks; ++b) {
        CHECK(shadow->upsert(b, b & 1023u, &dummy_nodes[b]));
    }
    CHECK(shadow->can_serve(&dummy_ground_a, kMaxShadowBlocks));
    CHECK(!shadow->can_serve(&dummy_ground_b, kMaxShadowBlocks));
    CHECK(!shadow->can_serve(&dummy_ground_a, kMaxShadowBlocks + 1u));
    // 513th distinct block triggers clean overflow fallback.
    CHECK(!shadow->upsert(kMaxShadowBlocks, 0u, &dummy_nodes[kMaxShadowBlocks]));
    CHECK(shadow->overflowed == 1u);
    CHECK(!shadow->can_serve(&dummy_ground_a, kMaxShadowBlocks + 1u));
    // Draining stock edit_map to 0 recovers automatically.
    shadow->recover_if_empty(&dummy_ground_a, 0u);
    CHECK(shadow->overflowed == 0u);
    CHECK(shadow->can_serve(&dummy_ground_a, 0u));
    CHECK(shadow->upsert(5u, 42u, &dummy_nodes[0]));
    CHECK(shadow->lookup_if_present(5u, 42u) == &dummy_nodes[0]);

    // Out-of-range block_id triggers overflow safely
    CHECK(!shadow->upsert(kMaxGridBlocks, 0u, &dummy_nodes[0]));
    CHECK(shadow->overflowed == 1u);

    std::printf("[PASS] test_shadow_edit_index_oracle (ops=%u, reads=%u, writes=%u, flushes=%u)\n",
                kOps, reads, writes, flushes);
}

// ============================================================================
// 3. SoilStencilCache soundness (0 sheets, distant sheets, 1-ring sheets, epoch)
// ============================================================================
struct SyntheticWorld {
    uint32_t width = 320u;   // 10 blocks (non-power-of-2)
    uint32_t height = 256u;  // 8 blocks
    uint32_t blocks_x = 10u;
    uint32_t blocks_y = 8u;
    FastDiv32 fdiv = FastDiv32::from_divisor(320u);

    std::vector<GroundCell> base;
    std::vector<float> floor_h;
    std::vector<std::vector<uint32_t>> block_sheet_storage;
    std::vector<BlockSheetVec> block_sheets;
    std::vector<GroundCell> sheet_cells;
    uint64_t terrain_epoch = 1u;
    uint64_t ground_rev = 1u;

    SyntheticWorld() {
        const size_t n = static_cast<size_t>(width) * height;
        base.resize(n);
        floor_h.resize(n, -100.0f);
        block_sheet_storage.resize(static_cast<size_t>(blocks_x) * blocks_y);
        block_sheets.resize(block_sheet_storage.size());

        SplitMix64 rng(0x5011CAFEu);
        for (uint32_t row = 0u; row < height; ++row) {
            for (uint32_t col = 0u; col < width; ++col) {
                const uint32_t cell = row * width + col;
                GroundCell c{};
                c.base_y = 10.0f + 0.15f * static_cast<float>(col % 17u)
                         - 0.08f * static_cast<float>(row % 13u)
                         + static_cast<float>(rng.next_u32() % 50u) * 0.02f;
                c.thick[0] = 0.5f;
                c.thick[1] = 0.25f;
                c.thick[2] = 0.125f;
                c.thick[3] = 0.0625f;
                base[cell] = c;
            }
        }
        sync_sheet_vecs();
    }

    void sync_sheet_vecs() {
        for (size_t b = 0u; b < block_sheet_storage.size(); ++b) {
            const auto& v = block_sheet_storage[b];
            block_sheets[b] = {v.data(), v.data() + v.size(), v.data() + v.capacity()};
        }
    }

    void add_sheet_to_block(uint32_t bx, uint32_t by, float sheet_base_y, float sheet_thick) {
        const uint32_t sheet_id = static_cast<uint32_t>(sheet_cells.size() / 1024u);
        sheet_cells.resize(sheet_cells.size() + 1024u);
        for (uint32_t i = 0u; i < 1024u; ++i) {
            GroundCell& sc = sheet_cells[static_cast<size_t>(sheet_id) * 1024u + i];
            sc = {};
            sc.base_y = sheet_base_y + static_cast<float>(i & 31u) * 0.01f;
            sc.thick[0] = sheet_thick;
        }
        block_sheet_storage[by * blocks_x + bx].push_back(sheet_id);
        sync_sheet_vecs();
        ++ground_rev;
    }

    float stock_read_surface_height(uint32_t col, uint32_t row, float y) const {
        const uint32_t cell = row * width + col;
        const uint32_t blk = (row >> 5u) * blocks_x + (col >> 5u);
        const uint32_t loc = ((row & 31u) << 5u) | (col & 31u);
        const GroundCell* chosen = &base[cell];
        const BlockSheetVec& vec = block_sheets[blk];
        const int32_t count = static_cast<int32_t>(vec.end - vec.begin);
        if (count > 0) {
            float best_base = chosen->base_y;
            for (int32_t i = 0; i < count; ++i) {
                const GroundCell* cand = &sheet_cells[static_cast<size_t>(vec.begin[i]) * 1024u + loc];
                if (cell_has_material(*cand)) {
                    const float cy = cand->base_y;
                    if (!(cy > y) && best_base <= cy) {
                        best_base = cy;
                        chosen = cand;
                    }
                }
            }
        }
        const float h = cell_top_height(*chosen);
        const float fh = floor_h[cell];
        return (h > fh) ? h : fh;
    }

    float eval_wall_cached(SoilStencilCache& cache, uint32_t cell, float y) const {
        uint32_t row = 0u, col = 0u;
        fdiv.divmod(cell, row, col);
        const uint64_t epoch = cache.sync_epoch(this, terrain_epoch, ground_rev);
        const bool local_sheets = cache.check_local_sheets_cached(
            epoch, !sheet_cells.empty(), block_sheets.data(), blocks_x, blocks_y, col >> 5u, row >> 5u);
        const uint32_t y_key = stencil_y_key(local_sheets, y);
        float out = 0.0f;
        if (cache.lookup_wall(epoch, col, row, cell, y_key, out))
            return out;
        out = compute_neighbor_wall_height(col, row, width, height, [&](uint32_t nx, uint32_t ny) {
            return stock_read_surface_height(nx, ny, y);
        });
        cache.store_wall(epoch, col, row, cell, y_key, out);
        return out;
    }

    float eval_ridge_cached(SoilStencilCache& cache, const GroundCell& c, uint32_t cell, float y) const {
        uint32_t row = 0u, col = 0u;
        fdiv.divmod(cell, row, col);
        const float cell_top = cell_top_height(c);
        const uint32_t top_bits = float_to_bits(cell_top);
        const uint64_t epoch = cache.sync_epoch(this, terrain_epoch, ground_rev);
        const bool local_sheets = cache.check_local_sheets_cached(
            epoch, !sheet_cells.empty(), block_sheets.data(), blocks_x, blocks_y, col >> 5u, row >> 5u);
        const uint32_t y_key = stencil_y_key(local_sheets, y);
        float out = 0.0f;
        if (cache.lookup_ridge(epoch, col, row, cell, y_key, top_bits, out))
            return out;
        out = compute_ridge_factor(cell_top, col, row, width, height, [&](uint32_t nx, uint32_t ny) {
            return stock_read_surface_height(nx, ny, y);
        });
        cache.store_ridge(epoch, col, row, cell, y_key, top_bits, out);
        return out;
    }
};

void test_soil_stencil_cache() {
    SyntheticWorld world;
    SoilStencilCache cache;
    cache.reset();

    auto oracle_wall = [&](uint32_t cell, float y) {
        const uint32_t row = cell / world.width;
        const uint32_t col = cell % world.width;
        return compute_neighbor_wall_height(col, row, world.width, world.height, [&](uint32_t nx, uint32_t ny) {
            return world.stock_read_surface_height(nx, ny, y);
        });
    };
    auto oracle_ridge = [&](const GroundCell& c, uint32_t cell, float y) {
        const uint32_t row = cell / world.width;
        const uint32_t col = cell % world.width;
        return compute_ridge_factor(
            cell_top_height(c), col, row, world.width, world.height,
            [&](uint32_t nx, uint32_t ny) { return world.stock_read_surface_height(nx, ny, y); }
        );
    };

    // Case A: 0 sheets — verify bit-exact parity including corners & edges, plus y-independence.
    const uint32_t test_cells[] = {
        0u, 1u, world.width - 1u,
        (world.height - 1u) * world.width,
        world.height * world.width - 1u,
        40u * world.width + 45u,
        65u * world.width + 70u,
    };
    for (uint32_t cell : test_cells) {
        const float w1 = world.eval_wall_cached(cache, cell, 12.0f);
        const float w2 = world.eval_wall_cached(cache, cell, 99.5f); // different y -> must HIT!
        CHECK(float_to_bits(w1) == float_to_bits(oracle_wall(cell, 12.0f)));
        CHECK(float_to_bits(w2) == float_to_bits(oracle_wall(cell, 99.5f)));

        const float r1 = world.eval_ridge_cached(cache, world.base[cell], cell, 12.0f);
        const float r2 = world.eval_ridge_cached(cache, world.base[cell], cell, -5.0f);
        CHECK(float_to_bits(r1) == float_to_bits(oracle_ridge(world.base[cell], cell, 12.0f)));
        CHECK(float_to_bits(r2) == float_to_bits(oracle_ridge(world.base[cell], cell, -5.0f)));
    }
    CHECK(cache.wall_hits == 7u && cache.wall_misses == 7u);
    CHECK(cache.ridge_hits == 7u && cache.ridge_misses == 7u);

    // Case B: Distant sheet in block (8, 6) — queries in block (1, 1) stay y-independent & hit!
    world.add_sheet_to_block(8u, 6u, 25.0f, 3.0f);
    cache.wall_hits = 0u;
    cache.wall_misses = 0u;
    const uint32_t distant_cell = 45u * world.width + 45u; // block (1, 1)
    CHECK(!has_local_sheets_1ring(world.block_sheets.data(), world.blocks_x, world.blocks_y, 1u, 1u));
    const float dw0 = world.eval_wall_cached(cache, distant_cell, 5.0f);
    for (int k = 1; k <= 20; ++k) {
        const float y = 10.0f + static_cast<float>(k) * 3.7f;
        const float dw = world.eval_wall_cached(cache, distant_cell, y);
        CHECK(float_to_bits(dw) == float_to_bits(dw0));
        CHECK(float_to_bits(dw) == float_to_bits(oracle_wall(distant_cell, y)));
    }
    CHECK(cache.wall_misses == 1u && cache.wall_hits == 20u);

    // Case C: Local & 1-ring boundary cells around block (8, 6) MUST be y-sensitive!
    // Cell (col=255, row=200) is in block (7, 6) — right on the border next to sheet block (8, 6)!
    const uint32_t border_cell = 200u * world.width + 255u;
    CHECK(has_local_sheets_1ring(world.block_sheets.data(), world.blocks_x, world.blocks_y, 7u, 6u));
    const float w_below = world.eval_wall_cached(cache, border_cell, 20.0f); // below sheet (base 25)
    const float w_above = world.eval_wall_cached(cache, border_cell, 40.0f); // sees sheet (top ~28)
    CHECK(float_to_bits(w_below) == float_to_bits(oracle_wall(border_cell, 20.0f)));
    CHECK(float_to_bits(w_above) == float_to_bits(oracle_wall(border_cell, 40.0f)));
    CHECK(w_above > w_below + 5.0f); // proves sheet actually changed neighbor wall height!

    // Same (border_cell, y) hits cache cleanly on repeat.
    const uint64_t hits_before = cache.wall_hits;
    const float w_above_repeat = world.eval_wall_cached(cache, border_cell, 40.0f);
    CHECK(float_to_bits(w_above_repeat) == float_to_bits(w_above));
    CHECK(cache.wall_hits == hits_before + 1u);

    // Case D: ridgeFactor differentiates cell_top even for identical (cell, y).
    GroundCell tall_cell = world.base[distant_cell];
    tall_cell.base_y += 1.5f;
    const float r_orig = world.eval_ridge_cached(cache, world.base[distant_cell], distant_cell, 15.0f);
    const float r_tall = world.eval_ridge_cached(cache, tall_cell, distant_cell, 15.0f);
    CHECK(float_to_bits(r_orig) == float_to_bits(oracle_ridge(world.base[distant_cell], distant_cell, 15.0f)));
    CHECK(float_to_bits(r_tall) == float_to_bits(oracle_ridge(tall_cell, distant_cell, 15.0f)));
    CHECK(r_orig != r_tall);

    // Case E: Epoch invalidation on terrain write.
    const uint32_t neighbor_cell = 45u * world.width + 46u;
    world.base[neighbor_cell].base_y += 8.0f;
    ++world.terrain_epoch;
    const float dw_after_edit = world.eval_wall_cached(cache, distant_cell, 5.0f);
    CHECK(float_to_bits(dw_after_edit) == float_to_bits(oracle_wall(distant_cell, 5.0f)));
    CHECK(dw_after_edit > dw0 + 5.0f);

    // Case F: World pointer switch invalidates immediately.
    SyntheticWorld world2;
    world2.base[neighbor_cell].base_y = 200.0f;
    world2.terrain_epoch = world.terrain_epoch;
    world2.ground_rev = world.ground_rev;
    const float w2_val = world2.eval_wall_cached(cache, distant_cell, 5.0f);
    CHECK(w2_val > 190.0f);

    std::printf("[PASS] test_soil_stencil_cache\n");
}

// ============================================================================
// 4. ModelPartCache tests (literals, mutable stack, heap, reload, empty)
// ============================================================================
void test_model_part_cache() {
    // Simulated immutable .rdata literal pool
    static const char kRoArena[] = "chassis\0boom\0stick\0bucket\0wheel_fl\0missing_part\0";
    const char* kLitChassis = kRoArena + 0;
    const char* kLitBoom = kRoArena + 8;
    const char* kLitStick = kRoArena + 13;
    const char* kLitBucket = kRoArena + 19;
    const char* kLitWheel = kRoArena + 26;
    const char* kLitMissing = kRoArena + 35;

    ModelPartCache cache;
    cache.reset(reinterpret_cast<uintptr_t>(kRoArena), sizeof(kRoArena));

    auto make_parts = [](const std::vector<std::string>& names) {
        std::vector<ModelPartEntry> entries(names.size());
        for (size_t i = 0u; i < names.size(); ++i) {
            std::memset(&entries[i], 0, sizeof(ModelPartEntry));
            entries[i].name_data = names[i].c_str();
            entries[i].name_len = names[i].size();
        }
        return entries;
    };

    std::vector<std::string> names_v1 = {"chassis", "boom", "stick", "bucket", "wheel_fl", ""};
    auto parts_v1 = make_parts(names_v1);
    int fake_model = 0;

    const ModelPartEntry* beg1 = parts_v1.data();
    const ModelPartEntry* end1 = parts_v1.data() + parts_v1.size();

    // Immutable literal hits (positive matches cached & verified; negatives uncached so reused Models never alias)
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitChassis) == 0);
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitBoom) == 1);
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitStick) == 2);
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitWheel) == 4);
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitMissing) == -1);
    // Prime the measured key last. Any other positive lookup can evict it in this direct map.
    CHECK(cache.lookup(&fake_model, beg1, end1, kLitBucket) == 3);
    const uint64_t misses_after_prime = cache.misses;
    CHECK(misses_after_prime == 6u);
    for (int i = 0; i < 10; ++i) {
        CHECK(cache.lookup(&fake_model, beg1, end1, kLitBucket) == 3);
    }
    CHECK(cache.misses == misses_after_prime);
    CHECK(cache.hits == 10u);

    // Regression (Opus H1): freed & reallocated Model at the EXACT same model/parts addresses
    // and same part count must neither return a stale index nor a stale -1!
    {
        std::vector<std::string> swapped_names = {"wheel_fl", "missing_part", "chassis", "boom", "stick", "bucket"};
        for (size_t i = 0u; i < swapped_names.size(); ++i) {
            parts_v1[i].name_data = swapped_names[i].c_str();
            parts_v1[i].name_len = swapped_names[i].size();
        }
        CHECK(cache.lookup(&fake_model, beg1, end1, kLitBucket) == 5);
        CHECK(cache.lookup(&fake_model, beg1, end1, kLitBoom) == 3);
        CHECK(cache.lookup(&fake_model, beg1, end1, kLitMissing) == 1);
        // Restore original names_v1 for subsequent tests.
        for (size_t i = 0u; i < names_v1.size(); ++i) {
            parts_v1[i].name_data = names_v1[i].c_str();
            parts_v1[i].name_len = names_v1[i].size();
        }
    }

    // Non-immutable mutable stack string overwritten in place at the exact same address!
    char stack_buf[32]{};
    std::snprintf(stack_buf, sizeof(stack_buf), "%s", "boom");
    CHECK(cache.lookup(&fake_model, beg1, end1, stack_buf) == 1);
    // Repeat unchanged -> verified hint hit!
    const uint64_t vh_before = cache.verified_hint_hits;
    CHECK(cache.lookup(&fake_model, beg1, end1, stack_buf) == 1);
    CHECK(cache.verified_hint_hits == vh_before + 1u);
    // Mutate same stack address to another valid part -> MUST NOT return stale index 1!
    std::snprintf(stack_buf, sizeof(stack_buf), "%s", "bucket");
    CHECK(cache.lookup(&fake_model, beg1, end1, stack_buf) == 3);
    // Mutate same stack address to missing part -> MUST return -1!
    std::snprintf(stack_buf, sizeof(stack_buf), "%s", "not_here");
    CHECK(cache.lookup(&fake_model, beg1, end1, stack_buf) == -1);
    // Mutate to empty string -> matches index 5!
    stack_buf[0] = '\0';
    CHECK(cache.lookup(&fake_model, beg1, end1, stack_buf) == 5);

    // Reloaded model at same model pointer with reallocated parts vector (reordered parts!)
    std::vector<std::string> names_v2 = {"wheel_fl", "bucket", "chassis"};
    auto parts_v2 = make_parts(names_v2);
    const ModelPartEntry* beg2 = parts_v2.data();
    const ModelPartEntry* end2 = parts_v2.data() + parts_v2.size();
    CHECK(cache.lookup(&fake_model, beg2, end2, kLitBucket) == 1);
    CHECK(cache.lookup(&fake_model, beg2, end2, kLitBoom) == -1);
    CHECK(cache.lookup(&fake_model, beg2, end2, kLitChassis) == 2);

    // Empty model (0 parts) must return -1 without touching name
    CHECK(cache.lookup(&fake_model, beg1, beg1, nullptr) == -1);

    std::printf("[PASS] test_model_part_cache\n");
}

void test_model_part_cache_collision() {
    // More distinct suffixes than slots guarantee a collision for any address layout.
    int model = 0;
    char arena[kModelPartCacheSlots + 2]{};
    std::memset(arena, 'x', sizeof(arena) - 1);
    const char* seen[kModelPartCacheSlots]{};
    const char* first = nullptr;
    const char* second = nullptr;
    for (size_t i = 0; i <= kModelPartCacheSlots; ++i) {
        const char* name = arena + i;
        const uint32_t slot = ModelPartCache::slot_index(&model, name);
        CHECK(slot < kModelPartCacheSlots);
        if (seen[slot]) {
            first = seen[slot];
            second = name;
            break;
        }
        seen[slot] = name;
    }
    CHECK(first && second);
    const ModelPartEntry parts[] = {
        {first, std::strlen(first), {}},
        {second, std::strlen(second), {}},
    };
    ModelPartCache cache;
    cache.reset(reinterpret_cast<uintptr_t>(arena), sizeof(arena));
    CHECK(cache.lookup(&model, parts, parts + 2, first) == 0);
    CHECK(cache.lookup(&model, parts, parts + 2, second) == 1);
    CHECK(cache.lookup(&model, parts, parts + 2, second) == 1);
    CHECK(cache.misses == 2u && cache.hits == 1u);
    CHECK(cache.lookup(&model, parts, parts + 2, first) == 0);
    CHECK(cache.lookup(&model, parts, parts + 2, first) == 0);
    CHECK(cache.misses == 3u && cache.hits == 2u);
    std::printf("[PASS] test_model_part_cache_collision\n");
}

// ============================================================================
// 5. Save buffer pre-reserve sizing & zero-realloc append checks
// ============================================================================
void test_save_reserve() {
    CHECK(estimate_save_reserve_bytes(0u, 0u) == 256u * 1024u);
    CHECK(estimate_save_reserve_bytes(1024u, 0u) == 1024u + 256u * 1024u);
    CHECK(estimate_save_reserve_bytes(8u * 1024u * 1024u, 512u * 1024u)
          == 8u * 1024u * 1024u + 2u * 1024u * 1024u + 256u * 1024u);
    // Overflow saturation clamp to 128 MiB
    CHECK(estimate_save_reserve_bytes(SIZE_MAX, SIZE_MAX) == 128u * 1024u * 1024u);
    CHECK(estimate_save_reserve_bytes(0u, SIZE_MAX) == 128u * 1024u * 1024u);

    // Simulated append into pre-reserved buffer: 0 reallocations for a realistic 10 MiB save.
    const size_t ground_bytes = 8u * 1024u * 1024u;
    const size_t mach_bytes = 500u * 1024u;
    const size_t reserve = estimate_save_reserve_bytes(ground_bytes, mach_bytes);
    std::vector<uint8_t> buf;
    buf.reserve(reserve);
    const uint8_t* initial_data = buf.data();
    const size_t simulated_payload = ground_bytes + mach_bytes * 3u + 128u * 1024u;
    for (size_t i = 0u; i < simulated_payload; i += 64u) {
        buf.insert(buf.end(), 64u, static_cast<uint8_t>(i & 0xFFu));
    }
    CHECK(buf.data() == initial_data); // 0 reallocations!

    std::printf("[PASS] test_save_reserve\n");
}

// ============================================================================
// 6. Deterministic microbenchmarks
// ============================================================================
static volatile uint64_t g_bench_sink = 0u;

double ns_per_op(std::chrono::steady_clock::time_point t0,
                 std::chrono::steady_clock::time_point t1,
                 uint64_t ops) {
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    return static_cast<double>(ns) / static_cast<double>(ops);
}

void run_benchmarks() {
    std::printf("\n--- Deterministic Microbenchmarks ---\n");

    // BM_FastDiv (non-pow2 width = 1536, matching real map grids)
    {
        constexpr uint64_t kIters = 10000000u;
        volatile uint32_t v_width = 1536u;
        const uint32_t w = v_width;
        const FastDiv32 fd = FastDiv32::from_divisor(w);

        uint64_t acc_stock = 0u;
        auto t0 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = static_cast<uint32_t>((i * 2654435761u) & 0x1FFFFFu);
            const uint32_t ww = v_width;
            const uint32_t row = cell / ww;
            const uint32_t col = cell % ww;
            acc_stock += (row >> 5u) * 48u + (col >> 5u);
        }
        auto t1 = std::chrono::steady_clock::now();

        uint64_t acc_fast = 0u;
        auto t2 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = static_cast<uint32_t>((i * 2654435761u) & 0x1FFFFFu);
            uint32_t row = 0u, col = 0u;
            fd.divmod(cell, row, col);
            acc_fast += (row >> 5u) * 48u + (col >> 5u);
        }
        auto t3 = std::chrono::steady_clock::now();

        CHECK(acc_stock == acc_fast);
        g_bench_sink ^= acc_fast;
        const double before = ns_per_op(t0, t1, kIters);
        const double after = ns_per_op(t2, t3, kIters);
        std::printf("BM_FastDiv (w=1536):            before=%.2f ns/op  after=%.2f ns/op  speedup=%.2fx\n",
                    before, after, before / after);
    }

    // BM_ShadowReadCell (realistic dirty-block Ground::readCell: runtime width=1536 div +
    // heap-node std::unordered_map<uint32_t, GroundCell> vs FastDiv32 + SoA ShadowEditIndex)
    {
        constexpr uint64_t kIters = 2000000u;
        volatile uint32_t v_width = 1536u;
        const uint32_t width = v_width;
        const uint32_t blocks_x = width >> 5u;
        auto shadow = std::make_unique<ShadowEditIndex>();
        int ground_tag = 0;
        shadow->reset_for(&ground_tag);

        std::vector<GroundCell> base(static_cast<size_t>(width) * 1024u);
        std::vector<uint32_t> block_edit_count(static_cast<size_t>(blocks_x) * 32u, 0u);
        std::unordered_map<uint32_t, GroundCell> stock_map;
        stock_map.reserve(32768u);

        for (uint32_t b = 0u; b < 64u; ++b) {
            const uint32_t bx = b % blocks_x;
            const uint32_t by = b / blocks_x;
            for (uint32_t i = 0u; i < 256u; ++i) {
                const uint32_t loc = i * 4u;
                const uint32_t cell = (by * 32u + (loc >> 5u)) * width + (bx * 32u + (loc & 31u));
                GroundCell gc{};
                gc.base_y = static_cast<float>((b * 256u + i) & 1023u) * 0.1f;
                auto [it, inserted] = stock_map.emplace(cell, gc);
                CHECK(inserted);
                ++block_edit_count[b];
                CHECK(shadow->upsert(b, loc, &it->second));
            }
        }

        std::vector<uint32_t> queries(8192u);
        SplitMix64 rng(0x11223344ull);
        for (uint32_t& q : queries) {
            const uint32_t b = rng.next_u32() % 64u;
            const uint32_t bx = b % blocks_x;
            const uint32_t by = b / blocks_x;
            const uint32_t loc = rng.next_u32() & 1023u;
            q = (by * 32u + (loc >> 5u)) * width + (bx * 32u + (loc & 31u));
        }

        double sum_stock = 0.0;
        auto t0 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = queries[i & 8191u];
            const uint32_t ww = v_width;
            const uint32_t blk = ((cell / ww) >> 5u) * blocks_x + ((cell % ww) >> 5u);
            const GroundCell* p = &base[cell];
            if (block_edit_count[blk] != 0u) {
                auto it = stock_map.find(cell);
                if (it != stock_map.end())
                    p = &it->second;
            }
            sum_stock += static_cast<double>(p->base_y);
        }
        auto t1 = std::chrono::steady_clock::now();

        const FastDiv32 fd = FastDiv32::from_divisor(width);
        const uint64_t map_sz = stock_map.size();
        double sum_fast = 0.0;
        auto t2 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = queries[i & 8191u];
            uint32_t row = 0u, col = 0u, blk = 0u, loc = 0u;
            fd.cell_to_block_local(cell, blocks_x, row, col, blk, loc);
            const GroundCell* p = &base[cell];
            if (block_edit_count[blk] != 0u && shadow->can_serve(&ground_tag, map_sz)) {
                bool has_slot = false;
                void* e = shadow->lookup_in_block(blk, loc, has_slot);
                if (has_slot && e)
                    p = static_cast<const GroundCell*>(e);
            }
            sum_fast += static_cast<double>(p->base_y);
        }
        auto t3 = std::chrono::steady_clock::now();

        CHECK(std::fabs(sum_stock - sum_fast) < 1e-6);
        g_bench_sink ^= static_cast<uint64_t>(sum_fast);
        const double before = ns_per_op(t0, t1, kIters);
        const double after = ns_per_op(t2, t3, kIters);
        std::printf("BM_ShadowReadCell:              before=%.2f ns/op  after=%.2f ns/op  speedup=%.2fx\n",
                    before, after, before / after);
    }

    // BM_SoilStencil_DistantSheets (Valley scenario: distant sheet breaks stock global cache)
    {
        SyntheticWorld world;
        world.add_sheet_to_block(8u, 6u, 30.0f, 2.0f);
        SoilStencilCache cache;
        cache.reset();

        // 128-cell hot footprint around machine tracks in block (1,1) queried repeatedly with varying y.
        constexpr uint64_t kIters = 200000u;
        std::vector<uint32_t> cells(128u);
        for (uint32_t i = 0u; i < 128u; ++i) {
            cells[i] = (40u + (i >> 4u)) * world.width + (40u + (i & 15u));
        }

        double sum_stock = 0.0;
        auto t0 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = cells[i & 127u];
            const float y = 10.0f + static_cast<float>(i & 63u) * 0.1f;
            const uint32_t row = cell / world.width;
            const uint32_t col = cell % world.width;
            sum_stock += static_cast<double>(compute_neighbor_wall_height(
                col, row, world.width, world.height,
                [&](uint32_t nx, uint32_t ny) { return world.stock_read_surface_height(nx, ny, y); }
            ));
        }
        auto t1 = std::chrono::steady_clock::now();

        double sum_fast = 0.0;
        auto t2 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            const uint32_t cell = cells[i & 127u];
            const float y = 10.0f + static_cast<float>(i & 63u) * 0.1f;
            sum_fast += static_cast<double>(world.eval_wall_cached(cache, cell, y));
        }
        auto t3 = std::chrono::steady_clock::now();

        CHECK(std::fabs(sum_stock - sum_fast) < 1e-3);
        g_bench_sink ^= static_cast<uint64_t>(sum_fast);
        const double before = ns_per_op(t0, t1, kIters);
        const double after = ns_per_op(t2, t3, kIters);
        const double hit_pct = 100.0 * static_cast<double>(cache.wall_hits)
                             / static_cast<double>(cache.wall_hits + cache.wall_misses);
        std::printf("BM_SoilStencil_DistantSheets:   before=%.2f ns/op  after=%.2f ns/op  speedup=%.2fx (hit=%.2f%%)\n",
                    before, after, before / after, hit_pct);
    }

    // BM_ModelPartLookup (48-part vehicle model, stock per-iter strlen+memcmp vs ModelPartCache)
    {
        constexpr uint64_t kIters = 2000000u;
        std::vector<std::string> part_names;
        part_names.reserve(48u);
        for (int i = 0; i < 48; ++i) {
            part_names.push_back("excavator_hydraulic_part_" + std::to_string(i));
        }
        std::vector<ModelPartEntry> parts(part_names.size());
        for (size_t i = 0u; i < part_names.size(); ++i) {
            std::memset(&parts[i], 0, sizeof(ModelPartEntry));
            parts[i].name_data = part_names[i].c_str();
            parts[i].name_len = part_names[i].size();
        }
        static const char kQueryArena[] =
            "excavator_hydraulic_part_39\0excavator_hydraulic_part_44\0"
            "excavator_hydraulic_part_27\0excavator_hydraulic_part_47\0";
        const char* queries[4] = {
            kQueryArena + 0, kQueryArena + 28, kQueryArena + 56, kQueryArena + 84
        };

        auto stock_find = [](const ModelPartEntry* beg, const ModelPartEntry* end, const char* name) -> int32_t {
            const size_t n = static_cast<size_t>(end - beg);
            for (size_t i = 0u; i < n; ++i) {
                volatile const char* vn = name;
                const size_t qlen = std::strlen(const_cast<const char*>(vn));
                if (beg[i].name_len == qlen && (qlen == 0u || std::memcmp(beg[i].name_data, name, qlen) == 0))
                    return static_cast<int32_t>(i);
            }
            return -1;
        };

        int model_tag = 0;
        const ModelPartEntry* beg = parts.data();
        const ModelPartEntry* end = parts.data() + parts.size();

        int64_t acc_stock = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            acc_stock += stock_find(beg, end, queries[i & 3u]);
        }
        auto t1 = std::chrono::steady_clock::now();

        ModelPartCache cache;
        cache.reset(reinterpret_cast<uintptr_t>(kQueryArena), sizeof(kQueryArena));
        int64_t acc_fast = 0;
        auto t2 = std::chrono::steady_clock::now();
        for (uint64_t i = 0u; i < kIters; ++i) {
            acc_fast += cache.lookup(&model_tag, beg, end, queries[i & 3u]);
        }
        auto t3 = std::chrono::steady_clock::now();

        CHECK(acc_stock == acc_fast);
        // Verify clear_slots() drops cached pointers while keeping immutable .rdata bounds intact.
        const uint64_t misses_before = cache.misses;
        cache.clear_slots();
        CHECK(cache.immutable_base == reinterpret_cast<uintptr_t>(kQueryArena));
        CHECK(cache.immutable_size == sizeof(kQueryArena));
        CHECK(cache.lookup(&model_tag, beg, end, queries[0]) == 39);
        CHECK(cache.misses == misses_before + 1u);
        g_bench_sink ^= static_cast<uint64_t>(acc_fast);
        const double before = ns_per_op(t0, t1, kIters);
        const double after = ns_per_op(t2, t3, kIters);
        std::printf("BM_ModelPartLookup (48 parts):  before=%.2f ns/op  after=%.2f ns/op  speedup=%.2fx\n",
                    before, after, before / after);
    }
}

} // namespace

int main() {
    test_fast_div32();
    test_shadow_edit_index_oracle();
    test_soil_stencil_cache();
    test_model_part_cache();
    test_model_part_cache_collision();
    test_save_reserve();
    {
        constexpr auto g276 = dt_core_opt::ground_layout(dt_core_opt::GameBuild::Build27601761);
        static_assert(g276.dimensions == 0u && g276.cells == 0x08u && g276.blocks == 0x40u);
        static_assert(g276.flag_base == 0x7D8u && g276.flag_b == 0x4D8u && g276.flag_c == 0x508u && g276.flag_d == 0x538u);
        constexpr auto public_ground = dt_core_opt::ground_layout(dt_core_opt::GameBuild::Build27535554);
        static_assert(public_ground.dimensions == 0u && public_ground.cells == 0x08u && public_ground.blocks == 0x40u);
        static_assert(public_ground.flag_base == 0x7D8u && public_ground.flag_b == 0x4D8u &&
                      public_ground.flag_c == 0x508u && public_ground.flag_d == 0x538u);
        constexpr auto g274 = dt_core_opt::ground_layout(dt_core_opt::GameBuild::Build27489676);
        static_assert(g274.blocks == 0x40u && g274.flag_base == 0x7D0u && g274.flag_b == 0x4D0u && g274.flag_c == 0x500u && g274.flag_d == 0x530u);
        constexpr auto g273 = dt_core_opt::ground_layout(dt_core_opt::GameBuild::Build27366926);
        static_assert(g273.blocks == 0x18u && g273.flag_base == 0x7A8u && g273.flag_b == 0x4A8u && g273.flag_c == 0x4D8u && g273.flag_d == 0x508u);
        constexpr auto g272 = dt_core_opt::ground_layout(dt_core_opt::GameBuild::Build27290801);
        static_assert(g272.blocks == 0u && g272.flag_base == 0x790u && g272.flag_b == 0x490u && g272.flag_c == 0x4C0u && g272.flag_d == 0x4F0u);
        std::printf("[PASS] test_ground_layout_contracts\n");
    }
    run_benchmarks();
    std::printf("\nAll cpu_sim_opt tests passed.\n");
    return 0;
}
