/* ASan+UBSan deterministic & multi-threaded unit tests for
 * Dirt Town Core Optimizations — Shader & PSO Cache + Parallel Compute Pre-Warm
 * (mods/core-optimizations/src/shader_compile_opt.h).
 */

#include "shader_compile_opt.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace dt_core_opt;

namespace {

int g_failures = 0;

void check_impl(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)

static void write_le32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

struct PsvBind {
    uint32_t rt;
    uint32_t sp;
    uint32_t lo;
    uint32_t hi;
};

static std::vector<uint8_t> make_dxil_with_psv0(const std::vector<PsvBind>& binds) {
    std::vector<uint8_t> psv;
    write_le32(psv, 24u); // info_sz = 24 bytes
    for (int i = 0; i < 24; ++i)
        psv.push_back(0u);
    write_le32(psv, static_cast<uint32_t>(binds.size()));
    if (!binds.empty()) {
        write_le32(psv, 16u); // res_sz = 16 bytes
        for (const auto& b : binds) {
            write_le32(psv, b.rt);
            write_le32(psv, b.sp);
            write_le32(psv, b.lo);
            write_le32(psv, b.hi);
        }
    }

    std::vector<uint8_t> out;
    out.insert(out.end(), {'D', 'X', 'B', 'C'});
    for (int i = 0; i < 16; ++i)
        out.push_back(0u); // digest
    write_le32(out, 1u);   // version
    const uint32_t part_off = 36u;
    const uint32_t total_sz = part_off + 8u + static_cast<uint32_t>(psv.size());
    write_le32(out, total_sz);
    write_le32(out, 1u); // part_count
    write_le32(out, part_off);
    out.insert(out.end(), {'P', 'S', 'V', '0'});
    write_le32(out, static_cast<uint32_t>(psv.size()));
    out.insert(out.end(), psv.begin(), psv.end());
    return out;
}

static SdlGpuGraphicsPipelineCreateInfo make_base_gfx_info(
    void* vs,
    void* fs,
    SdlVertexBufferDesc* vbs,
    SdlVertexAttribute* attrs,
    SdlGpuColorTargetDesc* cts
) {
    vbs[0] = {0u, 32u, 0u, 0u};
    vbs[1] = {1u, 16u, 0u, 0u};
    attrs[0] = {0u, 0u, 11u, 0u};
    attrs[1] = {1u, 0u, 11u, 12u};
    attrs[2] = {2u, 1u, 10u, 0u};

    cts[0] = {};
    cts[0].format = 12u;
    cts[0].blend_state.src_color_blendfactor = 2u;
    cts[0].blend_state.dst_color_blendfactor = 3u;
    cts[0].blend_state.color_blend_op = 0u;
    cts[0].blend_state.src_alpha_blendfactor = 1u;
    cts[0].blend_state.dst_alpha_blendfactor = 0u;
    cts[0].blend_state.alpha_blend_op = 0u;
    cts[0].blend_state.color_write_mask = 0xFu;
    cts[0].blend_state.enable_blend = 1u;
    cts[0].blend_state.enable_color_write_mask = 1u;

    SdlGpuGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.vertex_input_state = {vbs, 2u, attrs, 3u};
    info.primitive_type = 0u;
    info.rasterizer_state.fill_mode = 0u;
    info.rasterizer_state.cull_mode = 2u;
    info.rasterizer_state.front_face = 0u;
    info.rasterizer_state.depth_bias_constant_factor = 0.0f;
    info.rasterizer_state.depth_bias_clamp = 0.0f;
    info.rasterizer_state.depth_bias_slope_factor = 0.0f;
    info.rasterizer_state.enable_depth_bias = 0u;
    info.rasterizer_state.enable_depth_clip = 1u;
    info.multisample_state.sample_count = 0u;
    info.multisample_state.sample_mask = 0xFFFFFFFFu;
    info.multisample_state.enable_mask = 0u;
    info.multisample_state.enable_alpha_to_coverage = 0u;
    info.depth_stencil_state.compare_op = 5u;
    info.depth_stencil_state.back_stencil_state = {1u, 2u, 1u, 7u};
    info.depth_stencil_state.front_stencil_state = {1u, 2u, 1u, 7u};
    info.depth_stencil_state.compare_mask = 0xFFu;
    info.depth_stencil_state.write_mask = 0xFFu;
    info.depth_stencil_state.enable_depth_test = 1u;
    info.depth_stencil_state.enable_depth_write = 1u;
    info.depth_stencil_state.enable_stencil_test = 0u;
    info.target_info.color_target_descriptions = cts;
    info.target_info.num_color_targets = 1u;
    info.target_info.depth_stencil_format = 62u;
    info.target_info.has_depth_stencil_target = 1u;
    info.props = 0u;
    return info;
}

static void test_deep_graphics_and_compute_hashing() {
    uint8_t vs_bytes[64];
    uint8_t fs_bytes[96];
    for (size_t i = 0; i < sizeof(vs_bytes); ++i) vs_bytes[i] = static_cast<uint8_t>(i * 7u + 3u);
    for (size_t i = 0; i < sizeof(fs_bytes); ++i) fs_bytes[i] = static_cast<uint8_t>(i * 13u + 5u);

    SdlGpuShaderCreateInfo vs_ci{sizeof(vs_bytes), vs_bytes, "main", kSdlShaderFmtDxil, 0u, 0u, 0u, 1u, 2u, 0u};
    SdlGpuShaderCreateInfo fs_ci{sizeof(fs_bytes), fs_bytes, "main", kSdlShaderFmtDxil, 1u, 6u, 0u, 0u, 3u, 0u};

    ShaderKey vs_key{}, fs_key{};
    CHECK(hash_shader_create_info(vs_ci, vs_key));
    CHECK(hash_shader_create_info(fs_ci, fs_key));

    // Non-zero opaque props MUST fail closed.
    SdlGpuShaderCreateInfo bad_sh = fs_ci;
    bad_sh.props = 42u;
    ShaderKey dummy_sk{};
    CHECK(!hash_shader_create_info(bad_sh, dummy_sk));

    // Single bit flip in FS bytecode (e.g. PBR -> Procedural reload) MUST change ShaderKey.
    uint8_t fs_bytes_alt[96];
    std::memcpy(fs_bytes_alt, fs_bytes, sizeof(fs_bytes));
    fs_bytes_alt[77] ^= 0x01u;
    SdlGpuShaderCreateInfo fs_ci_alt = fs_ci;
    fs_ci_alt.code = fs_bytes_alt;
    ShaderKey fs_key_alt{};
    CHECK(hash_shader_create_info(fs_ci_alt, fs_key_alt));
    CHECK(fs_key_alt.hash != fs_key.hash);

    // Sampler / UBO count change (e.g. heavy-shaders bumping num_samplers or num_uniform_buffers) changes hash.
    SdlGpuShaderCreateInfo fs_ci_smp = fs_ci;
    fs_ci_smp.num_samplers += 2u;
    ShaderKey fs_key_smp{};
    CHECK(hash_shader_create_info(fs_ci_smp, fs_key_smp));
    CHECK(fs_key_smp.hash != fs_key.hash);

    void* dev1 = reinterpret_cast<void*>(0x10000);
    void* dev2 = reinterpret_cast<void*>(0x20000);
    void* vs_h = reinterpret_cast<void*>(0x101);
    void* fs_h = reinterpret_cast<void*>(0x102);

    SdlVertexBufferDesc vbs[4]{};
    SdlVertexAttribute attrs[6]{};
    SdlGpuColorTargetDesc cts[4]{};
    SdlGpuGraphicsPipelineCreateInfo base = make_base_gfx_info(vs_h, fs_h, vbs, attrs, cts);

    PipelineKey k_base{};
    CHECK(hash_graphics_pipeline_create_info(dev1, base, vs_key, fs_key, k_base));

    // Garbage in struct padding bytes MUST NOT change PipelineKey!
    SdlGpuGraphicsPipelineCreateInfo padded = base;
    padded.rasterizer_state.pad[0] = 0xAAu;
    padded.rasterizer_state.pad[1] = 0x55u;
    padded.multisample_state.pad[0] = 0xCCu;
    padded.multisample_state.pad[1] = 0x33u;
    padded.depth_stencil_state.pad[0] = 0xDEu;
    padded.depth_stencil_state.pad[1] = 0xADu;
    padded.depth_stencil_state.pad[2] = 0xBEu;
    padded.target_info.pad[0] = 0xEFu;
    SdlGpuColorTargetDesc cts_pad[4];
    std::memcpy(cts_pad, cts, sizeof(cts));
    cts_pad[0].blend_state.pad[0] = 0x77u;
    cts_pad[0].blend_state.pad[4] = 0x99u;
    padded.target_info.color_target_descriptions = cts_pad;
    PipelineKey k_padded{};
    CHECK(hash_graphics_pipeline_create_info(dev1, padded, vs_key, fs_key, k_padded));
    CHECK(k_padded == k_base);

    // Non-zero props fails closed.
    SdlGpuGraphicsPipelineCreateInfo props_ci = base;
    props_ci.props = 7u;
    PipelineKey k_tmp{};
    CHECK(!hash_graphics_pipeline_create_info(dev1, props_ci, vs_key, fs_key, k_tmp));

    // Mutating EVERY individual semantic field MUST change PipelineKey!
    auto expect_diff = [&](const SdlGpuGraphicsPipelineCreateInfo& mod, void* d, const ShaderKey& vk, const ShaderKey& fk) {
        PipelineKey km{};
        CHECK(hash_graphics_pipeline_create_info(d, mod, vk, fk, km));
        CHECK(km != k_base);
    };

    expect_diff(base, dev2, vs_key, fs_key);           // different device
    expect_diff(base, dev1, vs_key, fs_key_alt);       // changed FS bytecode
    expect_diff(base, dev1, vs_key, fs_key_smp);       // changed FS sampler count

    { // Added vertex buffer slot (e.g. heavy-shaders GeoVert8 slot 2)
        SdlVertexBufferDesc v2[4];
        std::memcpy(v2, vbs, sizeof(v2));
        v2[2] = {2u, 8u, 0u, 0u};
        auto m = base;
        m.vertex_input_state.vertex_buffer_descriptions = v2;
        m.vertex_input_state.num_vertex_buffers = 3u;
        expect_diff(m, dev1, vs_key, fs_key);
    }
    { // Changed vertex buffer pitch
        SdlVertexBufferDesc v2[4];
        std::memcpy(v2, vbs, sizeof(v2));
        v2[1].pitch = 24u;
        auto m = base;
        m.vertex_input_state.vertex_buffer_descriptions = v2;
        expect_diff(m, dev1, vs_key, fs_key);
    }
    { // Changed vertex attribute offset
        SdlVertexAttribute a2[6];
        std::memcpy(a2, attrs, sizeof(a2));
        a2[2].offset = 4u;
        auto m = base;
        m.vertex_input_state.vertex_attributes = a2;
        expect_diff(m, dev1, vs_key, fs_key);
    }
    { auto m = base; m.primitive_type = 1u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.rasterizer_state.cull_mode = 1u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.rasterizer_state.enable_depth_bias = 1u; m.rasterizer_state.depth_bias_slope_factor = 1.5f; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.multisample_state.sample_count = 2u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.multisample_state.enable_alpha_to_coverage = 1u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.depth_stencil_state.compare_op = 2u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.depth_stencil_state.front_stencil_state.pass_op = 3u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.depth_stencil_state.enable_depth_write = 0u; expect_diff(m, dev1, vs_key, fs_key); }
    {
        SdlGpuColorTargetDesc c2[4];
        std::memcpy(c2, cts, sizeof(c2));
        c2[0].blend_state.dst_color_blendfactor = 4u;
        auto m = base;
        m.target_info.color_target_descriptions = c2;
        expect_diff(m, dev1, vs_key, fs_key);
    }
    { auto m = base; m.target_info.depth_stencil_format = 63u; expect_diff(m, dev1, vs_key, fs_key); }
    { auto m = base; m.target_info.has_depth_stencil_target = 0u; expect_diff(m, dev1, vs_key, fs_key); }

    // Compute pipeline hashing sensitivity
    SdlGpuComputePipelineCreateInfo cci{
        sizeof(fs_bytes), fs_bytes, "g_solve_sheet", kSdlShaderFmtDxil,
        0u, 0u, 8u, 0u, 8u, 1u, 256u, 1u, 1u, 0u
    };
    PipelineKey ck_base{};
    CHECK(hash_compute_pipeline_create_info(dev1, cci, ck_base));

    auto expect_cmp_diff = [&](const SdlGpuComputePipelineCreateInfo& mod, void* d) {
        PipelineKey km{};
        CHECK(hash_compute_pipeline_create_info(d, mod, km));
        CHECK(km != ck_base);
    };
    expect_cmp_diff(cci, dev2);
    { auto m = cci; m.code = fs_bytes_alt; expect_cmp_diff(m, dev1); }
    { auto m = cci; m.entrypoint = "g_velocity_sheet"; expect_cmp_diff(m, dev1); }
    { auto m = cci; m.num_readwrite_storage_buffers = 7u; expect_cmp_diff(m, dev1); }
    { auto m = cci; m.threadcount_x = 64u; expect_cmp_diff(m, dev1); }
    { auto m = cci; m.props = 1u; PipelineKey bad{}; CHECK(!hash_compute_pipeline_create_info(dev1, m, bad)); }

    std::printf("[PASS] test_deep_graphics_and_compute_hashing\n");
}

static void test_psv0_compute_validator() {
    auto good = make_dxil_with_psv0({
        {4u, 0u, 0u, 7u}, // 8 RO structured/raw buffers (t0..t7 space0)
        {8u, 1u, 0u, 7u}, // 8 RW structured buffers (u0..u7 space1)
        {2u, 2u, 0u, 0u}, // 1 CBV (b0 space2)
    });
    CHECK(verify_dxil_compute_psv0(good.data(), good.size(), 8u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 8u, 7u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 7u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 8u, 8u, 2u));

    // Extra sampler binding must be rejected fail-closed.
    auto with_smp = make_dxil_with_psv0({
        {1u, 0u, 0u, 0u},
        {4u, 0u, 0u, 7u},
        {8u, 1u, 0u, 7u},
        {2u, 2u, 0u, 0u},
    });
    CHECK(!verify_dxil_compute_psv0(with_smp.data(), with_smp.size(), 8u, 8u, 1u));

    // Truncated & corrupted containers must be rejected safely.
    CHECK(!verify_dxil_compute_psv0(good.data(), 16u, 8u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size() - 4u, 8u, 8u, 1u));
    auto bad_magic = good;
    bad_magic[0] = 'X';
    CHECK(!verify_dxil_compute_psv0(bad_magic.data(), bad_magic.size(), 8u, 8u, 1u));

    // Verify worker count heuristic.
    CHECK(choose_prewarm_worker_count(0u) == 0u);
    CHECK(choose_prewarm_worker_count(1u) == 0u);
    CHECK(choose_prewarm_worker_count(2u) == 1u);
    CHECK(choose_prewarm_worker_count(4u) == 3u);
    CHECK(choose_prewarm_worker_count(8u) == 4u);
    CHECK(choose_prewarm_worker_count(32u) == 4u);

    std::printf("[PASS] test_psv0_compute_validator\n");
}

static void test_shader_handle_table_and_device_cleanup() {
    ShaderHandleTable<64> tbl{};
    void* dev1 = reinterpret_cast<void*>(0x1000);
    void* dev2 = reinterpret_cast<void*>(0x2000);

    // Insert 40 handles across 2 devices, remove half to stress backward-shift delete.
    for (uintptr_t i = 1; i <= 40; ++i) {
        ShaderKey k{{i * 11u, i * 29u}, static_cast<uint32_t>(i * 100u), 8u, 0u, 1u, 0u, 0u, 1u};
        CHECK(tbl.insert(reinterpret_cast<void*>(i * 16u), (i & 1u) ? dev1 : dev2, k));
    }
    CHECK(tbl.count == 40u);

    for (uintptr_t i = 2; i <= 40; i += 4)
        CHECK(tbl.remove(reinterpret_cast<void*>(i * 16u)));
    CHECK(tbl.count == 30u);

    // Remaining entries MUST still resolve cleanly after backward-shift deletes!
    for (uintptr_t i = 1; i <= 40; ++i) {
        void* h = reinterpret_cast<void*>(i * 16u);
        void* d = (i & 1u) ? dev1 : dev2;
        ShaderKey out{};
        const bool removed = ((i % 4u) == 2u);
        if (removed) {
            CHECK(!tbl.lookup(h, d, out));
        } else {
            CHECK(tbl.lookup(h, d, out));
            CHECK(out.hash.lo == i * 11u && out.hash.hi == i * 29u);
            // Cross-device lookup must fail.
            CHECK(!tbl.lookup(h, (d == dev1) ? dev2 : dev1, out));
        }
    }

    // Reusing a freed address updates cleanly.
    ShaderKey k_reused{{0xCAFEu, 0xBABEu}, 999u, 8u, 1u, 2u, 0u, 0u, 1u};
    CHECK(tbl.insert(reinterpret_cast<void*>(32u), dev1, k_reused));
    ShaderKey got{};
    CHECK(tbl.lookup(reinterpret_cast<void*>(32u), dev1, got) && got.hash.lo == 0xCAFEu);

    // remove_device(dev1) leaves dev2 entries intact.
    tbl.remove_device(dev1);
    for (uintptr_t i = 1; i <= 40; ++i) {
        void* h = reinterpret_cast<void*>(i * 16u);
        ShaderKey out{};
        if (i & 1u) {
            CHECK(!tbl.lookup(h, dev1, out));
        } else if ((i % 4u) != 2u) {
            CHECK(tbl.lookup(h, dev2, out));
        }
    }
    CHECK(!tbl.lookup(reinterpret_cast<void*>(32u), dev1, got));

    std::printf("[PASS] test_shader_handle_table_and_device_cleanup\n");
}

static void test_pso_cache_reload_toggle_and_outer_mod_coexistence() {
    PipelineCache<kGraphicsCacheCap> gfx{};
    PipelineCache<kComputeCacheCap> cmp{};

    void* dev = reinterpret_cast<void*>(0xD3D12);
    uintptr_t next_handle = 0x100000;
    std::set<void*> live_gpu_handles;
    std::unordered_map<void*, uint32_t> outer_mod_map; // simulates heavy-shaders/materials non-refcounted map

    auto create_gfx = [&](const PipelineKey& k, uint32_t tag) -> void* {
        size_t slot = kInvalidCacheSlot;
        void* h = nullptr;
        if (gfx.lookup_for_checkout(dev, k, slot, h) != CacheLookupAction::Hit) {
            h = reinterpret_cast<void*>(next_handle += 0x10);
            live_gpu_handles.insert(h);
            void* ev_d = nullptr;
            void* ev_h = nullptr;
            gfx.insert_checked_out(dev, k, h, ev_d, ev_h);
            if (ev_h) {
                CHECK(live_gpu_handles.erase(ev_h) == 1u);
            }
        }
        // Outer mod tracks every returned handle in its non-refcounted map.
        CHECK(outer_mod_map.find(h) == outer_mod_map.end());
        outer_mod_map[h] = tag;
        return h;
    };

    auto release_gfx = [&](void* h) {
        // Outer mod removes from its map FIRST, then forwards to core-optimizations.
        CHECK(outer_mod_map.erase(h) == 1u);
        if (!gfx.release_handle(dev, h)) {
            CHECK(live_gpu_handles.erase(h) == 1u);
        }
    };

    // 1. Main Menu creates 67 graphics pipelines + 52 compute pipelines.
    std::vector<PipelineKey> gfx_keys;
    std::vector<void*> menu_gfx;
    for (uint32_t i = 0; i < 67u; ++i) {
        PipelineKey k{{0xA000u + i, 0xB000u + i}, reinterpret_cast<uintptr_t>(dev), 1000u + i};
        gfx_keys.push_back(k);
        menu_gfx.push_back(create_gfx(k, i));
    }
    CHECK(gfx.stats.misses == 67u && gfx.stats.hits == 0u);
    CHECK(live_gpu_handles.size() == 67u);
    CHECK(outer_mod_map.size() == 67u);

    // 2. Concurrent identical pipeline live simultaneously MUST get a distinct handle!
    void* dup_a = create_gfx(gfx_keys[0], 999u);
    CHECK(dup_a != menu_gfx[0]); // distinct pointer identity -> outer_mod_map did NOT collide!
    CHECK(live_gpu_handles.size() == 68u);
    release_gfx(dup_a);
    // menu_gfx[0] MUST still be in outer_mod_map and live!
    CHECK(outer_mod_map.find(menu_gfx[0]) != outer_mod_map.end());

    // 3. Main Menu tears down -> all 67 pipelines park cleanly (outer_mod_map empties!).
    for (void* h : menu_gfx)
        release_gfx(h);
    CHECK(outer_mod_map.empty());
    CHECK(gfx.count_state(CacheEntryState::Parked) == 68u);

    // 4. Flower Hill recreates exact same 67 graphics pipelines -> 100% cache hits (0 new compiles)!
    const size_t handles_before_fh = live_gpu_handles.size();
    std::vector<void*> fh_gfx;
    for (uint32_t i = 0; i < 67u; ++i)
        fh_gfx.push_back(create_gfx(gfx_keys[i], 200u + i));
    CHECK(gfx.stats.hits == 67u);
    CHECK(live_gpu_handles.size() == handles_before_fh); // ZERO new GPU compiles!
    CHECK(outer_mod_map.size() == 67u);

    // 5. Live preset toggle (1K PBR -> Procedural -> 1K PBR):
    //    Procedural has different shader bytecode hash -> misses cleanly (no stale shader!).
    for (void* h : fh_gfx)
        release_gfx(h);
    std::vector<void*> proc_gfx;
    for (uint32_t i = 0; i < 10u; ++i) {
        PipelineKey pk{{0xC000u + i, 0xD000u + i}, reinterpret_cast<uintptr_t>(dev), 2000u + i};
        proc_gfx.push_back(create_gfx(pk, 300u + i));
    }
    CHECK(gfx.stats.misses == 68u + 10u);
    for (void* h : proc_gfx)
        release_gfx(h);
    // Toggling back to 1K PBR hits 100% again!
    std::vector<void*> pbr2_gfx;
    for (uint32_t i = 0; i < 67u; ++i)
        pbr2_gfx.push_back(create_gfx(gfx_keys[i], 400u + i));
    CHECK(gfx.stats.hits == 134u);
    for (void* h : pbr2_gfx)
        release_gfx(h);

    // 6. Compute cache: 52 shaders Menu -> Flower Hill -> 52/52 hits!
    std::vector<void*> cmp_live;
    for (uint32_t i = 0; i < 52u; ++i) {
        PipelineKey ck{{0xE000u + i, 0xF000u + i}, reinterpret_cast<uintptr_t>(dev), 500u + i};
        size_t slot = kInvalidCacheSlot;
        void* h = nullptr;
        CHECK(cmp.lookup_for_checkout(dev, ck, slot, h) == CacheLookupAction::Miss);
        h = reinterpret_cast<void*>(next_handle += 0x10);
        live_gpu_handles.insert(h);
        void* ev_d = nullptr; void* ev_h = nullptr;
        CHECK(cmp.insert_checked_out(dev, ck, h, ev_d, ev_h));
        cmp_live.push_back(h);
    }
    for (void* h : cmp_live)
        CHECK(cmp.release_handle(dev, h));
    for (uint32_t i = 0; i < 52u; ++i) {
        PipelineKey ck{{0xE000u + i, 0xF000u + i}, reinterpret_cast<uintptr_t>(dev), 500u + i};
        size_t slot = kInvalidCacheSlot;
        void* h = nullptr;
        CHECK(cmp.lookup_for_checkout(dev, ck, slot, h) == CacheLookupAction::Hit);
        CHECK(h == cmp_live[i]);
        CHECK(cmp.release_handle(dev, h));
    }
    CHECK(cmp.stats.hits == 52u);

    // 7. DestroyGPUDevice drains every single handle with zero leaks!
    void* drained_gfx[kGraphicsCacheCap]{};
    void* drained_cmp[kComputeCacheCap]{};
    const size_t ng = gfx.drain_device(dev, drained_gfx, kGraphicsCacheCap);
    const size_t nc = cmp.drain_device(dev, drained_cmp, kComputeCacheCap);
    for (size_t i = 0; i < ng; ++i)
        CHECK(live_gpu_handles.erase(drained_gfx[i]) == 1u);
    for (size_t i = 0; i < nc; ++i)
        CHECK(live_gpu_handles.erase(drained_cmp[i]) == 1u);
    CHECK(live_gpu_handles.empty());

    std::printf("[PASS] test_pso_cache_reload_toggle_and_outer_mod_coexistence\n");
}

static void test_lru_eviction_and_saturation() {
    PipelineCache<4> cache{};
    void* dev = reinterpret_cast<void*>(0x5000);
    std::set<void*> live;

    auto mk_key = [&](uint64_t id) {
        return PipelineKey{{id, id * 3u}, reinterpret_cast<uintptr_t>(dev), 64u};
    };

    void* h[5]{};
    for (uint64_t i = 0; i < 4; ++i) {
        h[i] = reinterpret_cast<void*>(0x1000u + i * 0x10u);
        live.insert(h[i]);
        void* ed = nullptr; void* eh = nullptr;
        CHECK(cache.insert_checked_out(dev, mk_key(i), h[i], ed, eh));
        CHECK(eh == nullptr);
        CHECK(cache.release_handle(dev, h[i])); // park all 4
    }

    // Refresh slot 0 by checking it out and parking it again -> slot 1 is now oldest LRU!
    size_t slot = kInvalidCacheSlot;
    void* got = nullptr;
    CHECK(cache.lookup_for_checkout(dev, mk_key(0), slot, got) == CacheLookupAction::Hit && got == h[0]);
    CHECK(cache.release_handle(dev, h[0]));

    // Insert 5th entry -> MUST evict h[1] (least recently used)!
    h[4] = reinterpret_cast<void*>(0x2000u);
    live.insert(h[4]);
    void* ed = nullptr; void* eh = nullptr;
    CHECK(cache.insert_checked_out(dev, mk_key(4), h[4], ed, eh));
    CHECK(ed == dev && eh == h[1]);
    CHECK(live.erase(eh) == 1u);
    CHECK(cache.stats.evictions == 1u);

    // Check out all 4 slots simultaneously (saturate cache with zero parked entries).
    CHECK(cache.lookup_for_checkout(dev, mk_key(0), slot, got) == CacheLookupAction::Hit);
    CHECK(cache.lookup_for_checkout(dev, mk_key(2), slot, got) == CacheLookupAction::Hit);
    CHECK(cache.lookup_for_checkout(dev, mk_key(3), slot, got) == CacheLookupAction::Hit);
    // Inserting a 5th live handle while all 4 are CheckedOut returns false (untracked, zero eviction of live handles).
    void* extra = reinterpret_cast<void*>(0x3000u);
    live.insert(extra);
    CHECK(!cache.insert_checked_out(dev, mk_key(99), extra, ed, eh));
    CHECK(eh == nullptr);
    // Releasing untracked handle returns false -> caller destroys immediately.
    CHECK(!cache.release_handle(dev, extra));
    CHECK(live.erase(extra) == 1u);

    // Multi-device isolation + leak-free drain.
    void* drained[4]{};
    const size_t n = cache.drain_device(dev, drained, 4);
    CHECK(n == 4u);
    for (size_t i = 0; i < n; ++i)
        CHECK(live.erase(drained[i]) == 1u);
    CHECK(live.empty());

    std::printf("[PASS] test_lru_eviction_and_saturation\n");
}

static void test_destroy_device_isolation() {
    PipelineCache<16> cache{};
    void* devA = reinterpret_cast<void*>(0xA000);
    void* devB = reinterpret_cast<void*>(0xB000);

    std::set<void*> liveA, liveB;
    for (uint64_t i = 1; i <= 5; ++i) {
        void* ha = reinterpret_cast<void*>(0xA0000u + i * 0x10u);
        void* hb = reinterpret_cast<void*>(0xB0000u + i * 0x10u);
        liveA.insert(ha);
        liveB.insert(hb);
        void* ed = nullptr; void* eh = nullptr;
        CHECK(cache.insert_checked_out(devA, {{i, i}, reinterpret_cast<uintptr_t>(devA), 1u}, ha, ed, eh));
        CHECK(cache.insert_checked_out(devB, {{i, i}, reinterpret_cast<uintptr_t>(devB), 1u}, hb, ed, eh));
        if (i <= 3) {
            CHECK(cache.release_handle(devA, ha));
            CHECK(cache.release_handle(devB, hb));
        }
    }

    cache.begin_destroy_device(devA);
    // Releases on devA during teardown return false (destroy immediately).
    CHECK(!cache.release_handle(devA, reinterpret_cast<void*>(0xA0040u)));
    CHECK(liveA.erase(reinterpret_cast<void*>(0xA0040u)) == 1u);

    void* drained[16]{};
    const size_t na = cache.drain_device(devA, drained, 16);
    CHECK(na == 4u);
    for (size_t i = 0; i < na; ++i)
        CHECK(liveA.erase(drained[i]) == 1u);
    CHECK(liveA.empty());

    // devB entries remain completely intact!
    CHECK(cache.count_state(CacheEntryState::Parked) == 3u);
    CHECK(cache.count_state(CacheEntryState::CheckedOut) == 2u);
    const size_t nb = cache.drain_device(devB, drained, 16);
    CHECK(nb == 5u);
    for (size_t i = 0; i < nb; ++i)
        CHECK(liveB.erase(drained[i]) == 1u);
    CHECK(liveB.empty());

    std::printf("[PASS] test_destroy_device_isolation\n");
}

static void test_multithreaded_prewarm_and_teardown() {
    for (int iter = 0; iter < 20; ++iter) {
        PipelineCache<kComputeCacheCap> cache{};
        std::mutex mtx;
        std::condition_variable cv;
        std::atomic<uint32_t> next_idx{0u};
        std::atomic<bool> cancel{false};
        std::atomic<uintptr_t> handle_gen{0x10000u};
        std::mutex alloc_mtx;
        std::set<void*> live_handles;
        std::atomic<uint32_t> double_frees{0u};

        void* dev = reinterpret_cast<void*>(0x90000 + iter * 0x100);

        auto mock_compile = [&](uint32_t idx) -> void* {
            // Simulate non-trivial compile work so main thread hits both WaitOnCompiling and Hit!
            std::this_thread::sleep_for(std::chrono::microseconds(80u + (idx % 5u) * 40u));
            // Simulate an occasional compile failure on idx == 13 (even iterations) to test fallback!
            if ((iter % 2 == 0) && idx == 13u)
                return nullptr;
            void* h = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
            std::lock_guard<std::mutex> g(alloc_mtx);
            live_handles.insert(h);
            return h;
        };

        auto mock_release = [&](void* h) {
            std::lock_guard<std::mutex> g(alloc_mtx);
            if (live_handles.erase(h) != 1u)
                double_frees.fetch_add(1u, std::memory_order_relaxed);
        };

        auto make_key = [&](uint32_t idx) -> PipelineKey {
            return {{0x55550000ull + idx, 0xAAAA0000ull ^ idx}, reinterpret_cast<uintptr_t>(dev), 1024u + idx};
        };

        // Launch 4 parallel pre-warm workers.
        std::vector<std::thread> workers;
        for (int w = 0; w < 4; ++w) {
            workers.emplace_back([&]() {
                for (;;) {
                    if (cancel.load(std::memory_order_acquire))
                        break;
                    const uint32_t idx = next_idx.fetch_add(1u, std::memory_order_acq_rel);
                    if (idx >= kComputePrewarmCount)
                        break;
                    const PipelineKey key = make_key(idx);
                    size_t slot = kInvalidCacheSlot;
                    {
                        std::lock_guard<std::mutex> lk(mtx);
                        slot = cache.begin_prewarm(dev, key);
                    }
                    if (slot == kInvalidCacheSlot)
                        continue;
                    void* h = mock_compile(idx);
                    bool kept = false;
                    {
                        std::lock_guard<std::mutex> lk(mtx);
                        kept = cache.finish_prewarm(slot, dev, h);
                    }
                    cv.notify_all();
                    if (!kept && h != nullptr)
                        mock_release(h);
                }
            });
        }

        // Main thread concurrently checks out shaders (triggering Hit, WaitOnCompiling, and Miss fallback).
        std::vector<void*> main_checked_out;
        const uint32_t main_limit = (iter % 3 == 0) ? 6u : static_cast<uint32_t>(kComputePrewarmCount);
        for (uint32_t idx = 0; idx < main_limit; ++idx) {
            const PipelineKey key = make_key(idx);
            void* got = nullptr;
            {
                std::unique_lock<std::mutex> lk(mtx);
                for (;;) {
                    size_t slot = kInvalidCacheSlot;
                    const CacheLookupAction act = cache.lookup_for_checkout(dev, key, slot, got);
                    if (act == CacheLookupAction::Hit)
                        break;
                    if (act == CacheLookupAction::WaitOnCompiling && slot < kComputeCacheCap) {
                        ++cache.entries[slot].waiters;
                        cv.wait(lk, [&]() {
                            return cache.entries[slot].state != CacheEntryState::Compiling;
                        });
                        --cache.entries[slot].waiters;
                        continue;
                    }
                    break;
                }
            }
            if (!got) {
                // Miss (e.g. failed pre-warm on idx==13 or main thread beat workers).
                got = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
                {
                    std::lock_guard<std::mutex> g(alloc_mtx);
                    live_handles.insert(got);
                }
                void* ev_d = nullptr; void* ev_h = nullptr;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    cache.insert_checked_out(dev, key, got, ev_d, ev_h);
                }
                if (ev_h)
                    mock_release(ev_h);
            }
            main_checked_out.push_back(got);
        }

        // Release main-thread pipelines, then simulate DestroyGPUDevice (including mid-flight cancel!).
        for (void* h : main_checked_out) {
            bool retained = false;
            {
                std::lock_guard<std::mutex> lk(mtx);
                retained = cache.release_handle(dev, h);
            }
            if (!retained)
                mock_release(h);
        }

        cancel.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(mtx);
            cache.begin_destroy_device(dev);
        }
        cv.notify_all();
        for (auto& t : workers)
            t.join();

        void* drained[kComputeCacheCap]{};
        size_t n = 0u;
        {
            std::lock_guard<std::mutex> lk(mtx);
            n = cache.drain_device(dev, drained, kComputeCacheCap);
        }
        for (size_t i = 0; i < n; ++i)
            mock_release(drained[i]);

        CHECK(double_frees.load() == 0u);
        CHECK(live_handles.empty());
    }

    std::printf("[PASS] test_multithreaded_prewarm_and_teardown (20 stress iterations)\n");
}

} // namespace

int main() {
    test_deep_graphics_and_compute_hashing();
    test_psv0_compute_validator();
    test_shader_handle_table_and_device_cleanup();
    test_pso_cache_reload_toggle_and_outer_mod_coexistence();
    test_lru_eviction_and_saturation();
    test_destroy_device_isolation();
    test_multithreaded_prewarm_and_teardown();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED with %d error(s)\n", g_failures);
        return 1;
    }
    std::printf("ALL SHADER COMPILE OPT TESTS PASSED!\n");
    return 0;
}
