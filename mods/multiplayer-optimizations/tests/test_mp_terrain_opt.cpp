/* Host verification & microbenchmark suite for Dirt Town Multiplayer Terrain Sync
 * & Deflate Pipeline Optimizations (mp_terrain_opt.h).
 *
 * Build & run:
 *   clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *     -DDT_MP_OPT_HOST_TEST -I../src test_mp_terrain_opt.cpp -o test_mp_terrain_opt \
 *     && ./test_mp_terrain_opt
 */

#include "mp_terrain_opt.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>
#include <unordered_set>
#include <vector>

// ---------------------------------------------------------------------------
// Global allocation counter for strict zero-alloc verification
// ---------------------------------------------------------------------------

static std::atomic<uint64_t> g_heap_alloc_count{0};
static thread_local bool g_count_allocs = false;

__attribute__((noinline)) void* operator new(std::size_t sz) {
    if (g_count_allocs)
        g_heap_alloc_count.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(sz == 0 ? 1 : sz);
    if (!p)
        throw std::bad_alloc();
    return p;
}

__attribute__((noinline)) void* operator new(std::size_t sz, const std::nothrow_t&) noexcept {
    if (g_count_allocs)
        g_heap_alloc_count.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(sz == 0 ? 1 : sz);
}

__attribute__((noinline)) void* operator new[](std::size_t sz) {
    if (g_count_allocs)
        g_heap_alloc_count.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(sz == 0 ? 1 : sz);
    if (!p)
        throw std::bad_alloc();
    return p;
}

__attribute__((noinline)) void* operator new[](std::size_t sz, const std::nothrow_t&) noexcept {
    if (g_count_allocs)
        g_heap_alloc_count.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(sz == 0 ? 1 : sz);
}

__attribute__((noinline)) void operator delete(void* p) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete(void* p, const std::nothrow_t&) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete[](void* p) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

__attribute__((noinline)) void operator delete[](void* p, const std::nothrow_t&) noexcept {
    std::free(p);
}

namespace {

using Clock = std::chrono::steady_clock;

uint64_t xorshift64(uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

// ---------------------------------------------------------------------------
// Test 1: MpReworkOpt policy laws + 16-Player Simultaneous Digging Stress Sim
// ---------------------------------------------------------------------------

struct SimMetrics {
    uint64_t total_evictions = 0;
    uint64_t total_stalled_peer_ticks = 0;
    uint64_t sub_hard_cliff_stalls = 0;
    uint64_t total_wire_bytes = 0;
    uint64_t peak_dirty_queue = 0;
    double peak_host_uplink_kbs = 0.0;
};

SimMetrics run_16p_digging_sim(bool reworked) {
    constexpr uint32_t kNumPeers = 15u;
    constexpr uint32_t kTicks = 600u; // 600 terrain ticks (60 seconds at 10 Hz diff pump).
    constexpr uint32_t kDirtyBlocksPerSec = 120u;
    constexpr uint32_t kDirtyBlocksPerTick = kDirtyBlocksPerSec / 10u; // 12 dirty blocks / 100 ms tick.
    constexpr uint32_t kRawBytesPerBlock = 1600u; // ~43 cells * 37 B per dirty block.
    constexpr double kDeflateRatio = 0.48; // Typical level-1 deflate ratio on 37-plane delta terrain.
    constexpr uint32_t kWholeBlockWireBytes = 14336u; // ~14 KiB compressed whole-block eviction penalty.
    constexpr uint32_t kLinkDrainBytesPerTick = 24576u; // ~240 KiB/s steady per-peer ack drain.

    const uint32_t dirty_cap = reworked ? dt_mp_opt::kExpandedDirtyBlockCap : dt_mp_opt::kStockDirtyBlockCap;

    struct PeerState {
        std::vector<uint32_t> dirty_blocks;
        uint64_t inflight_bytes = 0;
        int32_t lag_ms = 35;
    };

    std::vector<PeerState> peers(kNumPeers);
    SimMetrics out{};

    for (uint32_t tick = 0u; tick < kTicks; ++tick) {
        uint64_t tick_host_wire_bytes = 0u;

        // Periodic transient latency / congestion bursts (realistic residential Wi-Fi jitter).
        const bool burst_window = ((tick % 120u) >= 40u && (tick % 120u) < 75u);

        for (uint32_t p = 0u; p < kNumPeers; ++p) {
            PeerState& ps = peers[p];

            // Deterministic per-peer RTT ripple (up to 215 ms during bursts for subset of peers).
            if (burst_window && (p % 3u == 0u)) {
                ps.lag_ms = 215;
            } else if (burst_window) {
                ps.lag_ms = 135;
            } else {
                ps.lag_ms = 35 + static_cast<int32_t>((p * 7u) % 45u);
            }

            // Insert 12 newly dirtied blocks from 16 players digging simultaneously.
            for (uint32_t b = 0u; b < kDirtyBlocksPerTick; ++b) {
                const uint32_t block_id = (tick * kDirtyBlocksPerTick + b) % 4096u;
                bool exists = false;
                for (uint32_t existing : ps.dirty_blocks) {
                    if (existing == block_id) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    const dt_mp_opt::DirtyInsertResult res =
                        dt_mp_opt::dirty_block_insert(static_cast<uint32_t>(ps.dirty_blocks.size()), dirty_cap);
                    if (res.evicted) {
                        ++out.total_evictions;
                        // Eviction forces an expensive whole-block snapshot onto channel 1.
                        ps.dirty_blocks.erase(ps.dirty_blocks.begin());
                        ps.dirty_blocks.push_back(block_id);
                        ps.inflight_bytes += kWholeBlockWireBytes;
                        tick_host_wire_bytes += kWholeBlockWireBytes;
                    } else {
                        ps.dirty_blocks.push_back(block_id);
                    }
                }
            }

            if (ps.dirty_blocks.size() > out.peak_dirty_queue)
                out.peak_dirty_queue = ps.dirty_blocks.size();

            // Compute terrain-diff byte budget for this peer.
            const uint32_t inflight_kib = static_cast<uint32_t>(ps.inflight_bytes >> 10);
            const uint32_t budget_kib = reworked
                ? dt_mp_opt::terrain_diff_budget_kib(inflight_kib, ps.lag_ms)
                : dt_mp_opt::stock_terrain_diff_budget_kib(inflight_kib, ps.lag_ms);

            if (budget_kib == 0u && !ps.dirty_blocks.empty()) {
                ++out.total_stalled_peer_ticks;
                if (inflight_kib < dt_mp_opt::kTerrainDiffHardInflightKib &&
                    ps.lag_ms < dt_mp_opt::kTerrainDiffHardLagMs) {
                    ++out.sub_hard_cliff_stalls;
                }
            } else if (budget_kib > 0u && !ps.dirty_blocks.empty()) {
                const uint32_t budget_bytes = budget_kib * 1024u;
                uint32_t raw_packed = 0u;
                while (!ps.dirty_blocks.empty() && (raw_packed + kRawBytesPerBlock <= budget_bytes || raw_packed == 0u)) {
                    ps.dirty_blocks.erase(ps.dirty_blocks.begin());
                    raw_packed += kRawBytesPerBlock;
                }
                const uint32_t wire_bytes = 21u + static_cast<uint32_t>(static_cast<double>(raw_packed) * kDeflateRatio);
                ps.inflight_bytes += wire_bytes;
                tick_host_wire_bytes += wire_bytes;
            }

            // Network ack drain for this peer (reduced slightly during burst windows).
            const uint64_t drain = (burst_window && (p % 3u == 0u))
                ? (kLinkDrainBytesPerTick / 2u)
                : kLinkDrainBytesPerTick;
            ps.inflight_bytes = (ps.inflight_bytes > drain) ? (ps.inflight_bytes - drain) : 0u;
        }

        out.total_wire_bytes += tick_host_wire_bytes;
        const double tick_kbs = (static_cast<double>(tick_host_wire_bytes) * 10.0) / 1024.0;
        if (tick_kbs > out.peak_host_uplink_kbs)
            out.peak_host_uplink_kbs = tick_kbs;
    }

    return out;
}

void test_policy_laws_and_16p_sim() {
    // Exhaustive boundary check of MpReworkOpt.terrain_diff_budget_kib & dirty_block_insert.
    assert(!dt_mp_opt::dirty_block_insert(0u, 256u).evicted);
    assert(dt_mp_opt::dirty_block_insert(255u, 256u).new_size == 256u);
    assert(!dt_mp_opt::dirty_block_insert(255u, 256u).evicted);
    assert(dt_mp_opt::dirty_block_insert(256u, 256u).evicted);
    assert(dt_mp_opt::dirty_block_insert(256u, 256u).new_size == 256u);

    // Negative lag treated as healthy (< 150 ms).
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, -1) == 32u);
    assert(dt_mp_opt::terrain_diff_budget_kib(63u, 149) == 32u);
    assert(dt_mp_opt::terrain_diff_budget_kib(64u, 149) == 12u);
    assert(dt_mp_opt::terrain_diff_budget_kib(191u, 149) == 12u);
    assert(dt_mp_opt::terrain_diff_budget_kib(192u, 149) == 4u);
    assert(dt_mp_opt::terrain_diff_budget_kib(255u, 499) == 4u);
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, 150) == 16u);
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, 299) == 16u);
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, 300) == 4u);
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, 499) == 4u);

    // Hard limits cleanly pause (0 KiB / 0 B).
    assert(dt_mp_opt::terrain_diff_budget_kib(256u, 0) == 0u);
    assert(dt_mp_opt::terrain_diff_budget_kib(512u, 20) == 0u);
    assert(dt_mp_opt::terrain_diff_budget_kib(0u, 500) == 0u);
    assert(dt_mp_opt::terrain_diff_budget_kib(100u, 750) == 0u);
    assert(dt_mp_opt::terrain_diff_budget_bytes(256ull * 1024ull, 10) == 0ull);
    assert(dt_mp_opt::terrain_diff_budget_bytes(65535ull, 149) == 32768ull);
    assert(dt_mp_opt::terrain_diff_budget_bytes(65536ull, 149) == 12288ull);
    assert(dt_mp_opt::terrain_diff_budget_bytes(196608ull, 149) == 4096ull);

    // Every state strictly below hard limits must maintain >= 4 KiB trickle floor.
    for (uint32_t q = 0u; q < 256u; ++q) {
        for (int32_t lag : {-5, 0, 50, 149, 150, 250, 299, 300, 499}) {
            const uint32_t b = dt_mp_opt::terrain_diff_budget_kib(q, lag);
            assert(b >= dt_mp_opt::kTerrainDiffTrickleKib);
            assert(b <= dt_mp_opt::kTerrainDiffHealthyKib);
        }
    }

    const SimMetrics stock = run_16p_digging_sim(false);
    const SimMetrics reworked = run_16p_digging_sim(true);

    std::printf(
        "[SIM 16p-dig 600t] Stock:    evictions=%llu stalled_peer_ticks=%llu (sub_hard_cliffs=%llu) peak_dirty=%llu peak_uplink=%.1f KiB/s\n"
        "[SIM 16p-dig 600t] Reworked: evictions=%llu stalled_peer_ticks=%llu (sub_hard_cliffs=%llu) peak_dirty=%llu peak_uplink=%.1f KiB/s\n",
        static_cast<unsigned long long>(stock.total_evictions),
        static_cast<unsigned long long>(stock.total_stalled_peer_ticks),
        static_cast<unsigned long long>(stock.sub_hard_cliff_stalls),
        static_cast<unsigned long long>(stock.peak_dirty_queue),
        stock.peak_host_uplink_kbs,
        static_cast<unsigned long long>(reworked.total_evictions),
        static_cast<unsigned long long>(reworked.total_stalled_peer_ticks),
        static_cast<unsigned long long>(reworked.sub_hard_cliff_stalls),
        static_cast<unsigned long long>(reworked.peak_dirty_queue),
        reworked.peak_host_uplink_kbs
    );

    assert(stock.total_evictions > 1000u);
    assert(stock.total_stalled_peer_ticks > 1000u);
    assert(stock.sub_hard_cliff_stalls > 0u);
    assert(reworked.total_evictions == 0u);
    assert(reworked.total_stalled_peer_ticks == 0u);
    assert(reworked.sub_hard_cliff_stalls == 0u);
    assert(reworked.peak_host_uplink_kbs < 4096.0); // Well inside 4-16 MB/s scaled host uplink.
}

// ---------------------------------------------------------------------------
// Test 2: Single Lagging Peer (250 ms RTT + 128 KiB backlog) + 14 Healthy Peers
// ---------------------------------------------------------------------------

void test_single_lagging_peer_and_cohort_sharing() {
    auto cache = std::make_unique<dt_mp_opt::Pkt07CohortCache>();
    cache->reset();

    // Build two distinct raw transposed payloads: Cohort A (14 healthy peers) and Cohort B (1 lagging peer).
    std::vector<uint8_t> healthy_raw(128u * dt_mp_opt::kPkt07PlaneCount);
    std::vector<uint8_t> lagging_raw(48u * dt_mp_opt::kPkt07PlaneCount);
    for (size_t i = 0; i < healthy_raw.size(); ++i)
        healthy_raw[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
    for (size_t i = 0; i < lagging_raw.size(); ++i)
        lagging_raw[i] = static_cast<uint8_t>((i * 53u + 7u) & 0xFFu);

    std::vector<uint8_t> healthy_wire(2048u, 0xA5u);
    std::vector<uint8_t> lagging_wire(896u, 0x5Au);

    constexpr uint32_t kPeers = 15u;
    constexpr uint32_t kLagPeerIdx = 7u; // Interleaved right in the middle of healthy peers.

    uint32_t healthy_cohort_hits = 0u;
    uint32_t lagging_evictions = 0u;
    uint32_t lagging_dirty = 40u;

    for (uint32_t tick = 0u; tick < 10u; ++tick) {
        const uint32_t hdr0 = 1000u + tick;
        const uint32_t hdr1 = 42u;
        for (uint32_t p = 0u; p < kPeers; ++p) {
            const bool is_lag = (p == kLagPeerIdx);
            const uint32_t inflight_kib = is_lag ? 128u : 8u;
            const int32_t lag_ms = is_lag ? 250 : 35;

            const uint32_t budget_kib = dt_mp_opt::terrain_diff_budget_kib(inflight_kib, lag_ms);
            if (is_lag) {
                // Lagging peer (128 KiB, 250 ms) retains smooth 12 KiB budget (>= 4 KiB trickle floor),
                // whereas stock would cliff-stall at 0 KiB.
                assert(dt_mp_opt::stock_terrain_diff_budget_kib(inflight_kib, lag_ms) == 0u);
                assert(budget_kib == 12u);
                assert(budget_kib >= dt_mp_opt::kTerrainDiffTrickleKib);

                // Verify even deeper pressure below hard limit keeps >= 4 KiB trickle floor.
                assert(dt_mp_opt::terrain_diff_budget_kib(220u, 380) == 4u);
                // Verify hard limits pause cleanly (0 B).
                assert(dt_mp_opt::terrain_diff_budget_kib(256u, 250) == 0u);
                assert(dt_mp_opt::terrain_diff_budget_kib(128u, 500) == 0u);

                const auto ins = dt_mp_opt::dirty_block_insert(lagging_dirty, dt_mp_opt::kExpandedDirtyBlockCap);
                assert(!ins.evicted);
                if (ins.evicted)
                    ++lagging_evictions;
                lagging_dirty = (ins.new_size > 2u) ? (ins.new_size - 2u) : 0u;
            } else {
                assert(budget_kib == 32u);
            }

            const auto& raw = is_lag ? lagging_raw : healthy_raw;
            const auto& wire = is_lag ? lagging_wire : healthy_wire;
            const uint32_t cell_count = is_lag ? 48u : 128u;

            size_t out_wire_len = 0u;
            uint64_t ha = 0u, hb = 0u;
            const uint8_t* hit = cache->lookup(
                hdr0, hdr1, cell_count, raw.data(), raw.size(), out_wire_len, ha, hb);
            if (hit != nullptr) {
                assert(out_wire_len == wire.size());
                assert(std::memcmp(hit, wire.data(), wire.size()) == 0);
                if (!is_lag)
                    ++healthy_cohort_hits;
            } else {
                cache->store(hdr0, hdr1, cell_count, ha, hb, raw.data(), raw.size(), wire.data(), wire.size());
            }
        }
    }

    // Across 10 ticks: 14 healthy peers/tick -> 1 miss (first healthy peer) + 13 hits/tick = 130 hits.
    // Interleaved lagging peer at index 7 must NOT evict Cohort A from the 4-slot cohort cache!
    assert(healthy_cohort_hits == 130u);
    assert(lagging_evictions == 0u);
    std::printf(
        "[COHORT 14+1] healthy_cohort_hits=%u/130 lagging_budget=12KiB lagging_evictions=%u\n",
        healthy_cohort_hits,
        lagging_evictions
    );
}

// ---------------------------------------------------------------------------
// Test 3: Bit-Exact Packet 0x07 37-Plane Transpose & Delta Encoding Oracle
// ---------------------------------------------------------------------------

std::vector<uint8_t> oracle_encode_pkt07_raw(const std::vector<dt_mp_opt::CellDiffEntry>& entries) {
    const size_t n = entries.size();
    if (n == 0u)
        return {};

    std::vector<uint32_t> indices(n);
    for (size_t i = 0u; i < n; ++i)
        indices[i] = static_cast<uint32_t>(i);

    std::stable_sort(indices.begin(), indices.end(), [&](uint32_t a, uint32_t b) {
        return entries[a].cell_idx < entries[b].cell_idx;
    });

    size_t total_sub_bytes = 0u;
    for (const auto& e : entries)
        total_sub_bytes += static_cast<size_t>(e.sub_end - e.sub_beg);

    std::vector<uint8_t> raw(n * 37u + total_sub_bytes, 0u);
    size_t tail_off = n * 37u;
    uint32_t prev_idx = 0u;

    for (size_t i = 0u; i < n; ++i) {
        const auto& e = entries[indices[i]];
        const uint32_t delta = e.cell_idx - prev_idx;
        prev_idx = e.cell_idx;

        raw[i + 0u * n] = static_cast<uint8_t>(delta & 0xFFu);
        raw[i + 1u * n] = static_cast<uint8_t>((delta >> 8) & 0xFFu);
        raw[i + 2u * n] = static_cast<uint8_t>((delta >> 16) & 0xFFu);
        raw[i + 3u * n] = static_cast<uint8_t>((delta >> 24) & 0xFFu);
        for (size_t b = 0u; b < 32u; ++b)
            raw[i + (4u + b) * n] = e.payload[b];
        const size_t sb = static_cast<size_t>(e.sub_end - e.sub_beg);
        raw[i + 36u * n] = static_cast<uint8_t>(sb >> 5u);
        if (sb != 0u) {
            std::memcpy(raw.data() + tail_off, e.sub_beg, sb);
            tail_off += sb;
        }
    }
    return raw;
}

void test_pkt07_oracle_and_bench() {
    uint64_t rng = 0x123456789ABCDEF0ull;
    const size_t counts[] = {0u, 1u, 17u, 256u, 1024u};

    std::vector<uint32_t> scratch_indices(dt_mp_opt::kPkt07ScratchMaxCells);
    std::vector<uint32_t> scratch_tmp(dt_mp_opt::kPkt07ScratchMaxCells);
    std::vector<uint8_t> scratch_raw(dt_mp_opt::kPkt07ScratchRawBytes);

    for (size_t n : counts) {
        // Test 3 patterns per count: random+duplicates+high-bit, reverse-sorted, already-sorted.
        for (int pattern = 0; pattern < 3; ++pattern) {
            std::vector<std::vector<uint8_t>> sub_storage(n);
            std::vector<dt_mp_opt::CellDiffEntry> entries(n);

            for (size_t i = 0u; i < n; ++i) {
                dt_mp_opt::CellDiffEntry& e = entries[i];
                std::memset(&e, 0, sizeof(e));
                if (pattern == 0) {
                    // Mix normal indices, duplicates (to verify stability), and high-bit unsigned keys.
                    const uint64_t r = xorshift64(rng);
                    if ((i % 7u) == 0u && i > 0u)
                        e.cell_idx = entries[i - 1u].cell_idx; // Duplicate key!
                    else if ((i % 13u) == 0u)
                        e.cell_idx = 0x80000000u | static_cast<uint32_t>(r & 0xFFFFFu);
                    else
                        e.cell_idx = static_cast<uint32_t>(r & 0x3FFFFu);
                } else if (pattern == 1) {
                    e.cell_idx = static_cast<uint32_t>((n - i) * 19u);
                } else {
                    e.cell_idx = static_cast<uint32_t>(i * 11u + 5u);
                }

                for (size_t b = 0u; b < 32u; ++b)
                    e.payload[b] = static_cast<uint8_t>(xorshift64(rng) & 0xFFu);
                // Stamp unique original index into payload[0..1] so stability bugs fail immediately.
                e.payload[0] = static_cast<uint8_t>(i & 0xFFu);
                e.payload[1] = static_cast<uint8_t>((i >> 8) & 0xFFu);

                const size_t sub_count = static_cast<size_t>(xorshift64(rng) % 9u); // 0..8 sublayers.
                sub_storage[i].resize(sub_count * dt_mp_opt::kPkt07SublayerBytes);
                for (uint8_t& byte : sub_storage[i])
                    byte = static_cast<uint8_t>(xorshift64(rng) & 0xFFu);
                e.sub_beg = sub_storage[i].empty() ? nullptr : sub_storage[i].data();
                e.sub_end = sub_storage[i].empty() ? nullptr : (sub_storage[i].data() + sub_storage[i].size());
                e.sub_cap = e.sub_end;
            }

            const std::vector<uint8_t> expected = oracle_encode_pkt07_raw(entries);

            // Verify zero heap allocations during reworked encode!
            g_heap_alloc_count.store(0, std::memory_order_relaxed);
            g_count_allocs = true;
            size_t actual_len = 0u;
            const bool ok = dt_mp_opt::encode_pkt07_raw_planes(
                entries.data(),
                entries.size(),
                scratch_indices.data(),
                scratch_tmp.data(),
                scratch_raw.data(),
                scratch_raw.size(),
                actual_len
            );
            g_count_allocs = false;
            const uint64_t allocs = g_heap_alloc_count.load(std::memory_order_relaxed);

            assert(ok);
            assert(allocs == 0u);
            assert(actual_len == expected.size());
            if (actual_len != 0u)
                assert(std::memcmp(scratch_raw.data(), expected.data(), actual_len) == 0);
        }
    }

    // Regression: reject unaligned sublayers or sublayer count > 255 (fallback to stock without u8 truncation).
    {
        std::vector<uint8_t> bad_align(33u, 0xABu);
        dt_mp_opt::CellDiffEntry e{};
        e.cell_idx = 7u;
        e.sub_beg = bad_align.data();
        e.sub_end = bad_align.data() + bad_align.size();
        size_t bad_len = 999u;
        assert(!dt_mp_opt::encode_pkt07_raw_planes(
            &e, 1u, scratch_indices.data(), scratch_tmp.data(), scratch_raw.data(), scratch_raw.size(), bad_len));
        assert(bad_len == 0u);

        std::vector<uint8_t> too_many(256u * 32u, 0xCDu);
        e.sub_beg = too_many.data();
        e.sub_end = too_many.data() + too_many.size();
        bad_len = 999u;
        assert(!dt_mp_opt::encode_pkt07_raw_planes(
            &e, 1u, scratch_indices.data(), scratch_tmp.data(), scratch_raw.data(), scratch_raw.size(), bad_len));
        assert(bad_len == 0u);
    }

    // Microbenchmark: N = 256 cells with 0..4 sublayers (realistic ~16 KiB terrain diff).
    constexpr size_t kBenchN = 256u;
    constexpr size_t kIters = 2000u;
    std::vector<std::vector<uint8_t>> subs(kBenchN);
    std::vector<dt_mp_opt::CellDiffEntry> bench_entries(kBenchN);
    for (size_t i = 0u; i < kBenchN; ++i) {
        std::memset(&bench_entries[i], 0, sizeof(bench_entries[i]));
        bench_entries[i].cell_idx = static_cast<uint32_t>(xorshift64(rng) & 0xFFFFFu);
        for (size_t b = 0u; b < 32u; ++b)
            bench_entries[i].payload[b] = static_cast<uint8_t>((i + b) & 0xFFu);
        const size_t sc = i % 5u;
        subs[i].assign(sc * 32u, static_cast<uint8_t>(i & 0xFFu));
        bench_entries[i].sub_beg = subs[i].empty() ? nullptr : subs[i].data();
        bench_entries[i].sub_end = subs[i].empty() ? nullptr : (subs[i].data() + subs[i].size());
    }

    volatile uint64_t sink = 0;
    const auto t0 = Clock::now();
    for (size_t it = 0u; it < kIters; ++it) {
        auto v = oracle_encode_pkt07_raw(bench_entries);
        sink += v[0] + v.back();
    }
    const auto t1 = Clock::now();
    for (size_t it = 0u; it < kIters; ++it) {
        size_t len = 0u;
        (void)dt_mp_opt::encode_pkt07_raw_planes(
            bench_entries.data(), bench_entries.size(),
            scratch_indices.data(), scratch_tmp.data(),
            scratch_raw.data(), scratch_raw.size(), len
        );
        sink += scratch_raw[0] + scratch_raw[len - 1u];
    }
    const auto t2 = Clock::now();
    (void)sink;

    const double stock_ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / kIters;
    const double opt_ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count()) / kIters;
    std::printf(
        "[BENCH pkt07-transpose N=256] stock=%.1f ns/op reworked=%.1f ns/op speedup=%.2fx (0 heap allocs)\n",
        stock_ns, opt_ns, stock_ns / (opt_ns > 0.1 ? opt_ns : 0.1)
    );
}

// ---------------------------------------------------------------------------
// Test 4: Pooled Deflate Slot Concurrency / Reentrancy & Zero-Alloc Check
// ---------------------------------------------------------------------------

void test_pooled_deflate_slot() {
    auto backing = std::make_unique<uint8_t[]>(dt_mp_opt::kDeflatePoolSlotBytes);
    dt_mp_opt::DeflatePoolSlot pool{};
    pool.init(backing.get(), dt_mp_opt::kDeflatePoolSlotBytes);

    // 1. 1,000 sequential cycles: 0 heap allocations, 100% pool hit rate.
    g_heap_alloc_count.store(0, std::memory_order_relaxed);
    g_count_allocs = true;
    for (int i = 0; i < 1000; ++i) {
        uint8_t* p = pool.try_acquire(dt_mp_opt::kMinizCompressorSize);
        assert(p == backing.get());
        p[0] = static_cast<uint8_t>(i & 0xFF);
        p[dt_mp_opt::kMinizCompressorSize - 1u] = static_cast<uint8_t>((i + 1) & 0xFF);
        pool.release(p);
    }
    g_count_allocs = false;
    assert(g_heap_alloc_count.load(std::memory_order_relaxed) == 0u);
    assert(pool.pool_hits == 1000u);
    assert(pool.fallback_calls == 0u);

    // 2. Reentrant nested acquire cleanly falls back without corrupting outer slot.
    uint8_t* outer = pool.try_acquire(dt_mp_opt::kMinizCompressorSize);
    assert(outer == backing.get());
    uint8_t* nested = pool.try_acquire(dt_mp_opt::kMinizCompressorSize);
    assert(nested == nullptr);
    assert(pool.fallback_calls == 1u);
    pool.release(outer);
    uint8_t* reused = pool.try_acquire(dt_mp_opt::kMinizCompressorSize);
    assert(reused == backing.get());
    pool.release(reused);

    // 3. Oversized request rejected cleanly.
    assert(pool.try_acquire(dt_mp_opt::kDeflatePoolSlotBytes + 1u) == nullptr);

    // 4. Multi-threaded mutual-exclusion stress test.
    pool.init(backing.get(), dt_mp_opt::kDeflatePoolSlotBytes);
    std::atomic<int> active_holders{0};
    std::atomic<uint64_t> max_concurrent{0};
    constexpr int kThreads = 4;
    constexpr int kOpsPerThread = 25000;

    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < kOpsPerThread; ++i) {
                uint8_t* p = pool.try_acquire(dt_mp_opt::kMinizCompressorSize);
                if (p != nullptr) {
                    const int cur = active_holders.fetch_add(1, std::memory_order_acq_rel) + 1;
                    uint64_t prev_max = max_concurrent.load(std::memory_order_relaxed);
                    while (static_cast<uint64_t>(cur) > prev_max &&
                           !max_concurrent.compare_exchange_weak(prev_max, static_cast<uint64_t>(cur))) {}
                    p[0] = static_cast<uint8_t>(t);
                    active_holders.fetch_sub(1, std::memory_order_acq_rel);
                    pool.release(p);
                }
            }
        });
    }
    for (auto& th : threads)
        th.join();

    assert(max_concurrent.load() == 1u);
    assert(pool.total_calls == static_cast<uint64_t>(kThreads * kOpsPerThread));
    assert(pool.pool_hits + pool.fallback_calls == pool.total_calls);
    assert(pool.in_use == 0u);
    std::printf(
        "[DEFLATE-POOL] mt_calls=%llu pool_hits=%llu clean_fallbacks=%llu max_concurrent=%llu\n",
        static_cast<unsigned long long>(pool.total_calls),
        static_cast<unsigned long long>(pool.pool_hits),
        static_cast<unsigned long long>(pool.fallback_calls),
        static_cast<unsigned long long>(max_concurrent.load())
    );
}

// ---------------------------------------------------------------------------
// Test 5: O(1) Bitset Whole-Block Dedup Oracle & Microbenchmark
// ---------------------------------------------------------------------------

struct MockPeerQueue {
    std::vector<uint32_t> queue;
    size_t head = 0;
    std::unordered_set<uint32_t> terrain_set;
    std::unordered_set<uint32_t> water_set;
};

bool oracle_enqueue(MockPeerQueue& p, uint32_t bid, bool is_water) {
    if (p.terrain_set.count(bid))
        return false;
    if (!is_water) {
        if (p.water_set.erase(bid)) {
            p.terrain_set.insert(bid);
            return true;
        }
    } else {
        if (p.water_set.count(bid))
            return false;
    }
    for (size_t i = p.head; i < p.queue.size(); ++i) {
        if (p.queue[i] == bid)
            return false;
    }
    if (!is_water)
        p.terrain_set.insert(bid);
    else
        p.water_set.insert(bid);
    p.queue.push_back(bid);
    return true;
}

bool fast_enqueue(
    dt_mp_opt::WholeBlockDedupCache& cache,
    uintptr_t peer_key,
    MockPeerQueue& p,
    uint32_t bid,
    bool is_water
) {
    if (p.terrain_set.count(bid))
        return false;
    if (!is_water) {
        if (p.water_set.erase(bid)) {
            p.terrain_set.insert(bid);
            return true;
        }
    } else {
        if (p.water_set.count(bid))
            return false;
    }
    const uint32_t* beg = p.queue.empty() ? nullptr : p.queue.data();
    const uint32_t* end = p.queue.empty() ? nullptr : (p.queue.data() + p.queue.size());
    dt_mp_opt::PeerWholeBlockBitset* slot = nullptr;
    if (cache.queue_contains(peer_key, beg, end, p.head, bid, &slot))
        return false;

    if (!is_water)
        p.terrain_set.insert(bid);
    else
        p.water_set.insert(bid);
    p.queue.push_back(bid);
    cache.record_push(slot, p.queue.data(), p.queue.data() + p.queue.size(), p.head, bid);
    return true;
}

void drain_front(MockPeerQueue& p, size_t count) {
    for (size_t i = 0; i < count && p.head < p.queue.size(); ++i) {
        const uint32_t bid = p.queue[p.head++];
        p.terrain_set.erase(bid);
        p.water_set.erase(bid);
    }
}

void compact_queue(MockPeerQueue& p) {
    const size_t rem = p.queue.size() - p.head;
    if (rem > 0u && p.head > 0u) {
        std::memmove(p.queue.data(), p.queue.data() + p.head, rem * sizeof(uint32_t));
    }
    p.queue.resize(rem);
    p.head = 0u;
}

void assert_no_duplicates(const MockPeerQueue& p) {
    std::unordered_set<uint32_t> seen;
    for (size_t i = p.head; i < p.queue.size(); ++i) {
        const bool inserted = seen.insert(p.queue[i]).second;
        assert(inserted);
    }
}

void test_whole_block_dedup_oracle_and_bench() {
    auto cache = std::make_unique<dt_mp_opt::WholeBlockDedupCache>();
    cache->reset();

    MockPeerQueue ref_peer{};
    MockPeerQueue opt_peer{};
    const uintptr_t peer_key = 0x1000u;
    uint64_t rng = 0xCAFEBABE00112233ull;

    // Phase 1: 2,048 join blocks (mix of standard 0..8191 and overflow >= 8192).
    for (uint32_t i = 0u; i < 2048u; ++i) {
        const uint32_t bid = (i < 2000u) ? (i * 3u) : (9000u + (i - 2000u));
        const bool is_water = (i % 5u == 0u);
        const bool r1 = oracle_enqueue(ref_peer, bid, is_water);
        const bool r2 = fast_enqueue(*cache, peer_key, opt_peer, bid, is_water);
        assert(r1 == r2);
    }
    assert(ref_peer.queue == opt_peer.queue);
    assert_no_duplicates(opt_peer);

    // Phase 2: 500 interleaved terrain/water enqueues + mid-drain pops + mid-drain compaction!
    for (uint32_t step = 0u; step < 500u; ++step) {
        if (step == 100u || step == 220u || step == 360u) {
            // Drain front elements without compacting (tests incremental drain resync).
            drain_front(ref_peer, 64u);
            drain_front(opt_peer, 64u);
        }
        if (step == 250u || step == 420u) {
            // Compact vector in-place and reset head = 0 (tests full resync after compaction).
            compact_queue(ref_peer);
            compact_queue(opt_peer);
        }

        // Occasionally clear sets without removing from queue (stresses pure queue dedup path).
        if ((step % 25u) == 0u && ref_peer.head < ref_peer.queue.size()) {
            const uint32_t existing = ref_peer.queue[ref_peer.head + ((step * 7u) % (ref_peer.queue.size() - ref_peer.head))];
            ref_peer.terrain_set.erase(existing);
            ref_peer.water_set.erase(existing);
            opt_peer.terrain_set.erase(existing);
            opt_peer.water_set.erase(existing);
        }

        const uint64_t r = xorshift64(rng);
        uint32_t bid = 0u;
        if ((step % 4u) == 0u && ref_peer.head < ref_peer.queue.size()) {
            // Deliberately probe an already-queued block (tests dedup hit & water->terrain upgrade).
            bid = ref_peer.queue[ref_peer.head + (r % (ref_peer.queue.size() - ref_peer.head))];
        } else if ((step % 19u) == 0u) {
            bid = 9000u + static_cast<uint32_t>(r % 120u); // Overflow ID >= 8192.
        } else {
            bid = static_cast<uint32_t>(r % 6500u);
        }
        const bool is_water = ((r >> 16) & 1u) != 0u;

        const bool r1 = oracle_enqueue(ref_peer, bid, is_water);
        const bool r2 = fast_enqueue(*cache, peer_key, opt_peer, bid, is_water);
        assert(r1 == r2);
        assert(ref_peer.queue.size() == opt_peer.queue.size());
        assert(ref_peer.head == opt_peer.head);
    }

    assert(ref_peer.queue == opt_peer.queue);
    assert_no_duplicates(opt_peer);

    // Phase 3: Full drain to empty + refill.
    drain_front(ref_peer, ref_peer.queue.size());
    drain_front(opt_peer, opt_peer.queue.size());
    compact_queue(ref_peer);
    compact_queue(opt_peer);
    for (uint32_t bid = 10u; bid < 50u; ++bid) {
        assert(oracle_enqueue(ref_peer, bid, false) == fast_enqueue(*cache, peer_key, opt_peer, bid, false));
        assert(oracle_enqueue(ref_peer, bid, false) == fast_enqueue(*cache, peer_key, opt_peer, bid, false));
    }
    assert(ref_peer.queue == opt_peer.queue);
    assert_no_duplicates(opt_peer);

    // Phase 4: Verify 16,384-block bitset covers all 9,860+ live map blocks (e.g. 9859 & 16383) in O(1).
    static_assert(dt_mp_opt::kWholeBlockBitsetBlocks >= 9860u, "Bitset must cover full 9860-block map");
    assert(dt_mp_opt::kWholeBlockBitsetBlocks == 16384u);
    for (uint32_t hi_bid : {8192u, 9859u, 16383u}) {
        assert(oracle_enqueue(ref_peer, hi_bid, false) == fast_enqueue(*cache, peer_key, opt_peer, hi_bid, false));
        assert(oracle_enqueue(ref_peer, hi_bid, false) == fast_enqueue(*cache, peer_key, opt_peer, hi_bid, false));
    }
    assert(ref_peer.queue == opt_peer.queue);
    assert_no_duplicates(opt_peer);

    // Phase 4: Regression for in-place midpoint mutation without changing beg/end/head/first/last.
    {
        std::vector<uint32_t> q = {10u, 20u, 30u, 40u, 50u};
        cache->reset();
        assert(cache->queue_contains(0x3000u, q.data(), q.data() + q.size(), 0u, 30u));
        assert(!cache->queue_contains(0x3000u, q.data(), q.data() + q.size(), 0u, 35u));
        q[2] = 35u; // mutate midpoint in-place while preserving beg, end, head, first=10, last=50
        assert(!cache->queue_contains(0x3000u, q.data(), q.data() + q.size(), 0u, 30u));
        assert(cache->queue_contains(0x3000u, q.data(), q.data() + q.size(), 0u, 35u));
    }

    // Deterministic microbenchmark: 2,048 active blocks, 200,000 membership lookups.
    std::vector<uint32_t> bench_q(2048u);
    for (uint32_t i = 0u; i < 2048u; ++i)
        bench_q[i] = i * 2u;
    cache->reset();
    // Warm up bitset once.
    (void)cache->queue_contains(0x2000u, bench_q.data(), bench_q.data() + bench_q.size(), 0u, 1u);

    constexpr size_t kLookups = 200000u;
    volatile uint64_t linear_hits = 0u;
    volatile uint64_t bitset_hits = 0u;

    const auto t0 = Clock::now();
    for (size_t i = 0u; i < kLookups; ++i) {
        const uint32_t probe = static_cast<uint32_t>((i * 131u) & 4095u);
        bool found = false;
        for (size_t j = 0u; j < bench_q.size(); ++j) {
            if (bench_q[j] == probe) {
                found = true;
                break;
            }
        }
        linear_hits += found ? 1u : 0u;
    }
    const auto t1 = Clock::now();
    for (size_t i = 0u; i < kLookups; ++i) {
        const uint32_t probe = static_cast<uint32_t>((i * 131u) & 4095u);
        const bool found = cache->queue_contains(
            0x2000u, bench_q.data(), bench_q.data() + bench_q.size(), 0u, probe);
        bitset_hits += found ? 1u : 0u;
    }
    const auto t2 = Clock::now();
    assert(linear_hits == bitset_hits);

    const double linear_ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / kLookups;
    const double bitset_ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count()) / kLookups;
    std::printf(
        "[BENCH whole-block-dedup Q=2048] linear=%.1f ns/op bitset=%.1f ns/op speedup=%.1fx (hits=%llu)\n",
        linear_ns, bitset_ns, linear_ns / (bitset_ns > 0.1 ? bitset_ns : 0.1),
        static_cast<unsigned long long>(bitset_hits)
    );
}

void test_pkt0c_dual_build_wire_headers() {
    using namespace dt_mp_opt;
    const Pkt0CWireLayout l_new = pkt0c_wire_layout(true);
    const Pkt0CWireLayout l_old = pkt0c_wire_layout(false);

    assert(l_new.hdr_bytes == 17u && l_new.off_cells == 0x18u && l_new.off_floats == 0x30u &&
           l_new.off_subvecs == 0x48u && l_new.off_trailing == 0x60u);
    assert(l_old.hdr_bytes == 13u && l_old.off_cells == 0x10u && l_old.off_floats == 0x28u &&
           l_old.off_subvecs == 0x40u && l_old.off_trailing == 0x58u);
    assert(l_new.off_cells >= l_new.hdr_bytes && l_old.off_cells >= l_old.hdr_bytes);

    uint8_t msg[0x78]{};
    const uint32_t block_id = 0x11223344u;
    const uint32_t field_a = 0x55667788u;
    const uint32_t field_b = 0x99AABBCCu;
    const uint32_t field_c = 0xDDEEFF01u;
    std::memcpy(msg + 0x00u, &block_id, 4);
    msg[0x04u] = 0x03u;
    std::memcpy(msg + 0x08u, &field_a, 4);
    std::memcpy(msg + 0x0Cu, &field_b, 4);
    std::memcpy(msg + 0x10u, &field_c, 4);

    uint8_t hdr_new[32]{};
    const size_t n_new = write_pkt0c_wire_header(msg, l_new, hdr_new);
    assert(n_new == 17u);
    assert(std::memcmp(hdr_new + 0, &block_id, 4) == 0);
    assert(hdr_new[4] == 0x03u);
    assert(std::memcmp(hdr_new + 5, &field_a, 4) == 0);
    assert(std::memcmp(hdr_new + 9, &field_b, 4) == 0);
    assert(std::memcmp(hdr_new + 13, &field_c, 4) == 0);

    uint8_t hdr_old[32]{};
    const size_t n_old = write_pkt0c_wire_header(msg, l_old, hdr_old);
    assert(n_old == 13u);
    assert(std::memcmp(hdr_old, hdr_new, 13u) == 0);
    assert(hdr_old[13] == 0u);
    std::printf("[PASS] test_pkt0c_dual_build_wire_headers (27184849=17B, 27140130=13B)\n");
}

void test_pkt0c_and_pkt14_cohort_caches() {
    auto c0c = std::make_unique<dt_mp_opt::Pkt0CCohortCache>();
    auto c14 = std::make_unique<dt_mp_opt::Pkt14CohortCache>();
    c0c->reset();
    c14->reset();

    // 15 peers receiving 8 identical 0x0C whole blocks -> 8 misses + 112 hits (14x fewer deflates).
    std::vector<std::vector<uint8_t>> raw0c(8u, std::vector<uint8_t>(20480u, 0u));
    std::vector<std::vector<uint8_t>> wire0c(8u, std::vector<uint8_t>(9216u, 0u));
    for (size_t b = 0u; b < 8u; ++b) {
        for (size_t i = 0u; i < raw0c[b].size(); ++i)
            raw0c[b][i] = static_cast<uint8_t>((b * 31u + i * 17u) & 0xFFu);
        for (size_t i = 0u; i < wire0c[b].size(); ++i)
            wire0c[b][i] = static_cast<uint8_t>((b * 53u + i) & 0xFFu);
    }

    for (uint32_t peer = 0u; peer < 15u; ++peer) {
        for (uint32_t b = 0u; b < 8u; ++b) {
            size_t out_len = 0u;
            uint64_t ha = 0u, hb = 0u;
            const uint8_t* hit = c0c->lookup(100u + b, raw0c[b].data(), raw0c[b].size(), out_len, ha, hb);
            if (peer == 0u) {
                assert(hit == nullptr);
                c0c->store(100u + b, ha, hb, raw0c[b].data(), raw0c[b].size(), wire0c[b].data(), wire0c[b].size());
            } else {
                assert(hit != nullptr && out_len == wire0c[b].size());
                assert(std::memcmp(hit, wire0c[b].data(), wire0c[b].size()) == 0);
            }
        }
    }
    assert(c0c->misses == 8u && c0c->hits == 112u);

    // 1-bit raw mutation MUST miss even with same block_id and length (0% false positives).
    raw0c[3][12345] ^= 0x01u;
    size_t out_len = 0u;
    uint64_t ha = 0u, hb = 0u;
    assert(c0c->lookup(103u, raw0c[3].data(), raw0c[3].size(), out_len, ha, hb) == nullptr);

    // 15 peers receiving 16 identical 0x14 water blocks -> 16 misses + 224 hits.
    std::vector<std::vector<uint8_t>> raw14(16u, std::vector<uint8_t>(dt_mp_opt::kPkt14RawPayloadBytes, 0u));
    std::vector<std::vector<uint8_t>> wire14(16u, std::vector<uint8_t>(1024u, 0u));
    for (size_t b = 0u; b < 16u; ++b) {
        raw14[b][0] = static_cast<uint8_t>(b + 1u);
        raw14[b][4095] = static_cast<uint8_t>(0xF0u - b);
        wire14[b][0] = static_cast<uint8_t>(0x80u + b);
    }
    for (uint32_t peer = 0u; peer < 15u; ++peer) {
        for (uint32_t b = 0u; b < 16u; ++b) {
            const uint8_t* hit = c14->lookup(200u + b, raw14[b].data(), raw14[b].size(), out_len, ha, hb);
            if (peer == 0u) {
                assert(hit == nullptr);
                c14->store(200u + b, ha, hb, raw14[b].data(), raw14[b].size(), wire14[b].data(), wire14[b].size());
            } else {
                assert(hit != nullptr && out_len == wire14[b].size());
                assert(std::memcmp(hit, wire14[b].data(), wire14[b].size()) == 0);
            }
        }
    }
    assert(c14->misses == 16u && c14->hits == 224u);
    std::printf("[PASS] test_pkt0c_and_pkt14_cohort_caches (0x0C hits=112/112, 0x14 hits=224/224)\n");
}

void test_pkt07_vec_size_abi() {
    // Build 27601761 stores CellDiffEntry sublayer vectors as {data, elem_count, elem_cap}
    // where elem_count is a count of 32-byte sublayer records, not an end pointer.
    std::vector<uint8_t> sub0(2u * dt_mp_opt::kPkt07SublayerBytes);
    std::vector<uint8_t> sub1(1u * dt_mp_opt::kPkt07SublayerBytes);
    for (size_t i = 0u; i < sub0.size(); ++i)
        sub0[i] = static_cast<uint8_t>(0x10u + i);
    for (size_t i = 0u; i < sub1.size(); ++i)
        sub1[i] = static_cast<uint8_t>(0x80u + i);

    std::vector<dt_mp_opt::CellDiffEntry> size_entries(3u);
    std::vector<dt_mp_opt::CellDiffEntry> ptr_entries(3u);
    for (auto& e : size_entries) std::memset(&e, 0, sizeof(e));
    for (auto& e : ptr_entries) std::memset(&e, 0, sizeof(e));

    const uint32_t ids[3] = {50u, 10u, 35u};
    for (size_t i = 0u; i < 3u; ++i) {
        size_entries[i].cell_idx = ids[i];
        ptr_entries[i].cell_idx = ids[i];
        for (size_t b = 0u; b < 32u; ++b) {
            const uint8_t v = static_cast<uint8_t>(i * 19u + b);
            size_entries[i].payload[b] = v;
            ptr_entries[i].payload[b] = v;
        }
    }
    // Entry 0: 2 sublayers
    size_entries[0].sub_beg = sub0.data();
    size_entries[0].sub_end = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(2u));
    size_entries[0].sub_cap = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(4u));
    ptr_entries[0].sub_beg = sub0.data();
    ptr_entries[0].sub_end = sub0.data() + sub0.size();
    ptr_entries[0].sub_cap = ptr_entries[0].sub_end;
    // Entry 1: empty (non-null data with 0 count, and null data with stale count ignored)
    size_entries[1].sub_beg = nullptr;
    size_entries[1].sub_end = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(99u));
    ptr_entries[1].sub_beg = nullptr;
    ptr_entries[1].sub_end = nullptr;
    // Entry 2: 1 sublayer
    size_entries[2].sub_beg = sub1.data();
    size_entries[2].sub_end = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(1u));
    size_entries[2].sub_cap = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(1u));
    ptr_entries[2].sub_beg = sub1.data();
    ptr_entries[2].sub_end = sub1.data() + sub1.size();
    ptr_entries[2].sub_cap = ptr_entries[2].sub_end;

    assert(dt_mp_opt::cell_sub_bytes(size_entries[0], true) == sub0.size());
    assert(dt_mp_opt::cell_sub_bytes(size_entries[1], true) == 0u);
    assert(dt_mp_opt::cell_sub_bytes(size_entries[2], true) == sub1.size());
    assert(dt_mp_opt::cell_sub_bytes(ptr_entries[0], false) == sub0.size());
    assert(dt_mp_opt::cell_sub_bytes(ptr_entries[1], false) == 0u);
    assert(dt_mp_opt::cell_sub_bytes(ptr_entries[2], false) == sub1.size());

    const size_t size_raw_total = dt_mp_opt::compute_pkt07_raw_size(size_entries.data(), 3u, true);
    const size_t ptr_raw_total = dt_mp_opt::compute_pkt07_raw_size(ptr_entries.data(), 3u, false);
    assert(size_raw_total == ptr_raw_total);
    assert(size_raw_total == 3u * dt_mp_opt::kPkt07PlaneCount + sub0.size() + sub1.size());

    std::vector<uint32_t> idx_a(3u), tmp_a(3u), idx_b(3u), tmp_b(3u);
    std::vector<uint8_t> raw_a(size_raw_total, 0u), raw_b(ptr_raw_total, 0u);
    size_t len_a = 0u, len_b = 0u;
    assert(dt_mp_opt::encode_pkt07_raw_planes(
        size_entries.data(), 3u, idx_a.data(), tmp_a.data(), raw_a.data(), raw_a.size(), len_a, true));
    assert(dt_mp_opt::encode_pkt07_raw_planes(
        ptr_entries.data(), 3u, idx_b.data(), tmp_b.data(), raw_b.data(), raw_b.size(), len_b, false));
    assert(len_a == len_b && raw_a == raw_b);

    // Overflow guard: sub_end > 255 must not shift-overflow and must fail encoding cleanly.
    dt_mp_opt::CellDiffEntry ovf{};
    ovf.sub_beg = sub0.data();
    ovf.sub_end = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(~size_t{0}));
    assert(dt_mp_opt::cell_sub_bytes(ovf, true) == (256u << 5u));
    uint32_t ovf_idx = 0u, ovf_tmp = 0u;
    std::vector<uint8_t> ovf_raw(16384u, 0u);
    size_t ovf_len = 0u;
    assert(!dt_mp_opt::encode_pkt07_raw_planes(&ovf, 1u, &ovf_idx, &ovf_tmp, ovf_raw.data(), ovf_raw.size(), ovf_len, true));
    std::printf("[PASS] test_pkt07_vec_size_abi ({data,size,cap} == {begin,end,cap}, %zu bytes)\n", len_a);
}

} // namespace

int main() {
    test_policy_laws_and_16p_sim();
    test_single_lagging_peer_and_cohort_sharing();
    test_pkt07_oracle_and_bench();
    test_pooled_deflate_slot();
    test_whole_block_dedup_oracle_and_bench();
    test_pkt0c_dual_build_wire_headers();
    test_pkt0c_and_pkt14_cohort_caches();
    test_pkt07_vec_size_abi();
    std::printf("ALL mp_terrain_opt host tests PASSED.\n");
    return 0;
}
