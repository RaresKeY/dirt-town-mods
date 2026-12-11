/* ASan+UBSan deterministic & multi-threaded unit tests for
 * Dirt Town Core Optimizations — Shader & PSO Cache + Parallel Async Compiler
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
#include <memory>
#include <mutex>
#include <set>
#include <string>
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

static void test_shader_async_mode() {
    for (const char* value : {static_cast<const char*>(nullptr), "", "auto", "onwards"}) {
        CHECK(choose_shader_async_mode(false, value) == ShaderAsyncMode::GraphicsAndCompute);
        CHECK(choose_shader_async_mode(true, value) == ShaderAsyncMode::ComputeOnly);
    }
    for (const char* value : {"off", "0", "FALSE", "No"}) {
        CHECK(choose_shader_async_mode(false, value) == ShaderAsyncMode::Disabled);
        CHECK(choose_shader_async_mode(true, value) == ShaderAsyncMode::Disabled);
    }
    for (const char* value : {"on", "1", "TRUE", "Yes"}) {
        CHECK(choose_shader_async_mode(false, value) == ShaderAsyncMode::GraphicsAndCompute);
        CHECK(choose_shader_async_mode(true, value) == ShaderAsyncMode::GraphicsAndCompute);
    }
    std::printf("[PASS] test_shader_async_mode\n");
}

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
        out.push_back(0u);
    write_le32(out, 1u);
    const uint32_t part_off = 36u;
    const uint32_t total_sz = part_off + 8u + static_cast<uint32_t>(psv.size());
    write_le32(out, total_sz);
    write_le32(out, 1u);
    write_le32(out, part_off);
    out.insert(out.end(), {'P', 'S', 'V', '0'});
    write_le32(out, static_cast<uint32_t>(psv.size()));
    out.insert(out.end(), psv.begin(), psv.end());
    return out;
}

struct IsgElem {
    std::string semantic;
    uint32_t sem_idx;
    uint32_t sys_val;
};

static std::vector<uint8_t> make_dxil_with_isg1(const std::vector<IsgElem>& elems) {
    std::vector<uint8_t> isg;
    write_le32(isg, static_cast<uint32_t>(elems.size()));
    write_le32(isg, 8u);
    // Reserve elem_count * 32 bytes for ISG1 descriptors, then append string table.
    const size_t str_base = 8u + elems.size() * 32u;
    std::vector<uint8_t> strs;
    std::vector<uint32_t> name_offs;
    for (const auto& e : elems) {
        name_offs.push_back(static_cast<uint32_t>(str_base + strs.size()));
        for (char c : e.semantic)
            strs.push_back(static_cast<uint8_t>(c));
        strs.push_back(0u);
    }
    for (size_t i = 0; i < elems.size(); ++i) {
        write_le32(isg, 0u); // stream
        write_le32(isg, name_offs[i]);
        write_le32(isg, elems[i].sem_idx);
        write_le32(isg, elems[i].sys_val);
        write_le32(isg, 3u); // float32
        write_le32(isg, static_cast<uint32_t>(i));
        write_le32(isg, 0x0F0Fu);
        write_le32(isg, 0u);
    }
    isg.insert(isg.end(), strs.begin(), strs.end());

    std::vector<uint8_t> out;
    out.insert(out.end(), {'D', 'X', 'B', 'C'});
    for (int i = 0; i < 16; ++i)
        out.push_back(0u);
    write_le32(out, 1u);
    const uint32_t part_off = 36u;
    const uint32_t total_sz = part_off + 8u + static_cast<uint32_t>(isg.size());
    write_le32(out, total_sz);
    write_le32(out, 1u);
    write_le32(out, part_off);
    out.insert(out.end(), {'I', 'S', 'G', '1'});
    write_le32(out, static_cast<uint32_t>(isg.size()));
    out.insert(out.end(), isg.begin(), isg.end());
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
    info.multisample_state.sample_mask = 0u;
    info.multisample_state.enable_mask = 0u;
    info.multisample_state.enable_alpha_to_coverage = 0u;
    info.depth_stencil_state.compare_op = 5u;
    info.depth_stencil_state.enable_depth_test = 1u;
    info.depth_stencil_state.enable_depth_write = 1u;
    info.depth_stencil_state.enable_stencil_test = 0u;
    info.target_info = {cts, 1u, 60u, 1u, {0, 0, 0}};
    info.props = 0u;
    return info;
}

static void test_deep_graphics_and_compute_hashing() {
    uint8_t vs_code[64];
    uint8_t fs_code[64];
    for (size_t i = 0; i < 64; ++i) {
        vs_code[i] = static_cast<uint8_t>(i * 3u + 1u);
        fs_code[i] = static_cast<uint8_t>(i * 7u + 5u);
    }

    SdlGpuShaderCreateInfo vs_ci{sizeof(vs_code), vs_code, "main", kSdlShaderFmtDxil, 0u, 0u, 0u, 1u, 1u, 0u};
    SdlGpuShaderCreateInfo fs_ci{sizeof(fs_code), fs_code, "main", kSdlShaderFmtDxil, 1u, 3u, 0u, 0u, 2u, 0u};
    ShaderKey vs_key{}, fs_key{};
    CHECK(hash_shader_create_info(vs_ci, vs_key));
    CHECK(hash_shader_create_info(fs_ci, fs_key));

    // Opaque non-zero props must fail closed.
    auto bad_sh = fs_ci;
    bad_sh.props = 7u;
    ShaderKey tmp_sh{};
    CHECK(!hash_shader_create_info(bad_sh, tmp_sh));

    void* dev1 = reinterpret_cast<void*>(0x10000);
    void* dev2 = reinterpret_cast<void*>(0x20000);
    void* vs_h = reinterpret_cast<void*>(0x30000);
    void* fs_h = reinterpret_cast<void*>(0x40000);

    SdlVertexBufferDesc vbs[2];
    SdlVertexAttribute attrs[3];
    SdlGpuColorTargetDesc cts[1];
    auto base = make_base_gfx_info(vs_h, fs_h, vbs, attrs, cts);

    PipelineKey k0{};
    CHECK(hash_graphics_pipeline_create_info(dev1, base, vs_key, fs_key, k0));

    // Garbage padding bytes MUST NOT change the hash!
    auto padded = base;
    padded.rasterizer_state.pad[0] = 0xAAu;
    padded.rasterizer_state.pad[1] = 0x55u;
    padded.multisample_state.pad[0] = 0xCCu;
    padded.depth_stencil_state.pad[2] = 0xEEu;
    padded.target_info.pad[1] = 0x77u;
    SdlGpuColorTargetDesc cts_pad[1] = {cts[0]};
    cts_pad[0].blend_state.pad[0] = 0xDEu;
    cts_pad[0].blend_state.pad[4] = 0xADu;
    padded.target_info.color_target_descriptions = cts_pad;
    PipelineKey k_pad{};
    CHECK(hash_graphics_pipeline_create_info(dev1, padded, vs_key, fs_key, k_pad));
    CHECK(k0 == k_pad);

    // Non-zero props fails closed.
    auto with_props = base;
    with_props.props = 1u;
    PipelineKey k_fail{};
    CHECK(!hash_graphics_pipeline_create_info(dev1, with_props, vs_key, fs_key, k_fail));

    // Single bit change in fragment bytecode MUST invalidate the key (hot-reload safety).
    fs_code[31] ^= 0x01u;
    ShaderKey fs_mut{};
    CHECK(hash_shader_create_info(fs_ci, fs_mut));
    PipelineKey k_fs_mut{};
    CHECK(hash_graphics_pipeline_create_info(dev1, base, vs_key, fs_mut, k_fs_mut));
    CHECK(k0 != k_fs_mut);
    fs_code[31] ^= 0x01u;

    // Different device pointer -> different key.
    PipelineKey k_dev2{};
    CHECK(hash_graphics_pipeline_create_info(dev2, base, vs_key, fs_key, k_dev2));
    CHECK(k0 != k_dev2);

    // Every single structural field mutation must produce a distinct key.
    auto check_mut = [&](auto fn, const char* label) {
        SdlVertexBufferDesc mvbs[2] = {vbs[0], vbs[1]};
        SdlVertexAttribute mattrs[3] = {attrs[0], attrs[1], attrs[2]};
        SdlGpuColorTargetDesc mcts[1] = {cts[0]};
        auto mi = make_base_gfx_info(vs_h, fs_h, mvbs, mattrs, mcts);
        fn(mi, mvbs, mattrs, mcts);
        PipelineKey km{};
        CHECK(hash_graphics_pipeline_create_info(dev1, mi, vs_key, fs_key, km));
        if (km == k0) {
            std::fprintf(stderr, "Collision on mutation: %s\n", label);
            ++g_failures;
        }
    };

    check_mut([](auto&, auto* vb, auto*, auto*) { vb[1].pitch = 24u; }, "vb.pitch");
    check_mut([](auto&, auto*, auto* va, auto*) { va[2].offset = 8u; }, "va.offset");
    check_mut([](auto& i, auto*, auto*, auto*) { i.primitive_type = 1u; }, "primitive_type");
    check_mut([](auto& i, auto*, auto*, auto*) { i.rasterizer_state.cull_mode = 1u; }, "cull_mode");
    check_mut([](auto& i, auto*, auto*, auto*) { i.rasterizer_state.enable_depth_bias = 1u; i.rasterizer_state.depth_bias_slope_factor = 1.5f; }, "depth_bias");
    check_mut([](auto& i, auto*, auto*, auto*) { i.multisample_state.sample_count = 2u; }, "sample_count");
    check_mut([](auto& i, auto*, auto*, auto*) { i.depth_stencil_state.enable_depth_write = 0u; }, "depth_write");
    check_mut([](auto&, auto*, auto*, auto* ct) { ct[0].format = 14u; }, "color_format");
    check_mut([](auto&, auto*, auto*, auto* ct) { ct[0].blend_state.enable_blend = 0u; }, "blend_enable");
    check_mut([](auto& i, auto*, auto*, auto*) { i.target_info.depth_stencil_format = 61u; }, "ds_format");
    check_mut([](auto& i, auto*, auto*, auto*) { i.target_info.has_depth_stencil_target = 0u; }, "has_ds");

    // -0.0f and +0.0f depth bias canonicalize identically.
    SdlVertexBufferDesc zvbs1[2], zvbs2[2];
    SdlVertexAttribute zattrs1[3], zattrs2[3];
    SdlGpuColorTargetDesc zcts1[1], zcts2[1];
    auto z1 = make_base_gfx_info(vs_h, fs_h, zvbs1, zattrs1, zcts1);
    auto z2 = make_base_gfx_info(vs_h, fs_h, zvbs2, zattrs2, zcts2);
    z1.rasterizer_state.enable_depth_bias = 1u;
    z2.rasterizer_state.enable_depth_bias = 1u;
    z1.rasterizer_state.depth_bias_constant_factor = +0.0f;
    z2.rasterizer_state.depth_bias_constant_factor = -0.0f;
    PipelineKey kz1{}, kz2{};
    CHECK(hash_graphics_pipeline_create_info(dev1, z1, vs_key, fs_key, kz1));
    CHECK(hash_graphics_pipeline_create_info(dev1, z2, vs_key, fs_key, kz2));
    CHECK(kz1 == kz2);

    // Compute hashing checks.
    uint8_t cs_code[48];
    for (size_t i = 0; i < 48; ++i)
        cs_code[i] = static_cast<uint8_t>(0xA0u ^ i);
    SdlGpuComputePipelineCreateInfo ci{};
    ci.code_size = sizeof(cs_code);
    ci.code = cs_code;
    ci.entrypoint = "g_solve_sheet";
    ci.format = kSdlShaderFmtDxil;
    ci.num_readonly_storage_buffers = 8u;
    ci.num_readwrite_storage_buffers = 8u;
    ci.num_uniform_buffers = 1u;
    ci.threadcount_x = 256u;
    ci.threadcount_y = 1u;
    ci.threadcount_z = 1u;

    PipelineKey ck0{}, ck1{};
    CHECK(hash_compute_pipeline_create_info(dev1, ci, ck0));
    auto ci2 = ci;
    ci2.threadcount_x = 64u;
    CHECK(hash_compute_pipeline_create_info(dev1, ci2, ck1));
    CHECK(ck0 != ck1);

    auto ci_props = ci;
    ci_props.props = 3u;
    CHECK(!hash_compute_pipeline_create_info(dev1, ci_props, ck1));

    std::printf("[PASS] test_deep_graphics_and_compute_hashing\n");
}

static void test_psv0_and_isg1_validators() {
    auto good = make_dxil_with_psv0({
        {4u, 0u, 0u, 7u}, // 8 RO storage buffers (t0..t7, space0)
        {7u, 1u, 0u, 7u}, // 8 RW storage buffers (u0..u7, space1)
        {2u, 2u, 0u, 0u}, // 1 uniform buffer (b0, space2)
    });
    CHECK(verify_dxil_compute_psv0(good.data(), good.size(), 8u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 8u, 7u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 7u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size(), 8u, 8u, 2u));

    auto with_smp = make_dxil_with_psv0({
        {4u, 0u, 0u, 7u},
        {7u, 1u, 0u, 7u},
        {2u, 2u, 0u, 0u},
        {1u, 0u, 0u, 0u}, // sampler -> must reject!
    });
    CHECK(!verify_dxil_compute_psv0(with_smp.data(), with_smp.size(), 8u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), 16u, 8u, 8u, 1u));
    CHECK(!verify_dxil_compute_psv0(good.data(), good.size() - 4u, 8u, 8u, 1u));
    auto bad_magic = good;
    bad_magic[0] = 'X';
    CHECK(!verify_dxil_compute_psv0(bad_magic.data(), bad_magic.size(), 8u, 8u, 1u));

    // ISG1 vertex input validation tests:
    // 1. Fullscreen triangle VS (SV_VertexID only -> required mask 0).
    auto fs_vs = make_dxil_with_isg1({{"SV_VertexID", 0u, 6u}});
    uint32_t mask = kInvalidTexcoordMask;
    CHECK(parse_dxil_vs_texcoord_mask(fs_vs.data(), fs_vs.size(), mask));
    CHECK(mask == 0u);
    SdlGpuVertexInputState empty_vi{nullptr, 0u, nullptr, 0u};
    CHECK(vs_inputs_satisfied(mask, empty_vi));

    // 2. Heavy-shaders mesh_vs (TEXCOORD0..6 + SV_InstanceID).
    auto heavy_vs = make_dxil_with_isg1({
        {"TEXCOORD", 0u, 0u}, {"TEXCOORD", 1u, 0u}, {"TEXCOORD", 2u, 0u},
        {"TEXCOORD", 3u, 0u}, {"TEXCOORD", 4u, 0u}, {"TEXCOORD", 5u, 0u},
        {"TEXCOORD", 6u, 0u}, {"SV_InstanceID", 0u, 8u},
    });
    CHECK(parse_dxil_vs_texcoord_mask(heavy_vs.data(), heavy_vs.size(), mask));
    CHECK(mask == 0x7Fu);

    SdlVertexBufferDesc vbs_full[3] = {{0u, 28u, 0u, 0u}, {1u, 8u, 0u, 0u}, {2u, 8u, 0u, 0u}};
    SdlVertexAttribute attrs_full[7] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 10u, 24u},
        {3u, 1u, 27u, 0u}, {4u, 1u, 18u, 4u},
        {5u, 2u, 20u, 0u}, {6u, 2u, 18u, 4u},
    };
    SdlGpuVertexInputState vi_full{vbs_full, 3u, attrs_full, 7u};
    CHECK(vs_inputs_satisfied(mask, vi_full));

    // Missing vopt slot 1 (TEXCOORD3/4 absent) -> MUST fail closed so heavy-shaders sync retry triggers!
    SdlVertexBufferDesc vbs_miss[2] = {{0u, 28u, 0u, 0u}, {2u, 8u, 0u, 0u}};
    SdlVertexAttribute attrs_miss[5] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 10u, 24u},
        {5u, 2u, 20u, 0u}, {6u, 2u, 18u, 4u},
    };
    SdlGpuVertexInputState vi_miss{vbs_miss, 2u, attrs_miss, 5u};
    CHECK(!vs_inputs_satisfied(mask, vi_miss));

    // Attribute referencing nonexistent VB slot -> rejected!
    SdlVertexAttribute attrs_bad_slot[7] = {
        {0u, 0u, 11u, 0u}, {1u, 0u, 11u, 12u}, {2u, 0u, 10u, 24u},
        {3u, 9u, 27u, 0u}, {4u, 1u, 18u, 4u},
        {5u, 2u, 20u, 0u}, {6u, 2u, 18u, 4u},
    };
    SdlGpuVertexInputState vi_bad_slot{vbs_full, 3u, attrs_bad_slot, 7u};
    CHECK(!vs_inputs_satisfied(mask, vi_bad_slot));

    // Unknown non-TEXCOORD semantic -> fail closed!
    auto weird_vs = make_dxil_with_isg1({{"POSITION", 0u, 0u}});
    CHECK(!parse_dxil_vs_texcoord_mask(weird_vs.data(), weird_vs.size(), mask));
    CHECK(!vs_inputs_satisfied(mask, vi_full));

    // Verify worker count heuristic.
    CHECK(choose_compile_worker_count(0u) == 0u);
    CHECK(choose_compile_worker_count(1u) == 0u);
    CHECK(choose_compile_worker_count(2u) == 1u);
    CHECK(choose_compile_worker_count(4u) == 3u);
    CHECK(choose_compile_worker_count(8u) == 6u);
    CHECK(choose_compile_worker_count(32u) == 6u);
    CHECK(choose_prewarm_worker_count(8u) == 6u);

    std::printf("[PASS] test_psv0_and_isg1_validators\n");
}

static void test_shader_handle_table_and_deferred_release() {
    ShaderHandleTable<64> tbl{};
    void* dev1 = reinterpret_cast<void*>(0x1000);
    void* dev2 = reinterpret_cast<void*>(0x2000);

    // 1. Insert 40 handles across 2 devices, remove half to stress backward-shift delete.
    for (uintptr_t i = 1; i <= 40; ++i) {
        ShaderKey k{{i * 11u, i * 29u}, static_cast<uint32_t>(i * 100u), 8u, 0u, 1u, 0u, 0u, 1u, 0x7u};
        CHECK(tbl.insert(reinterpret_cast<void*>(i * 16u), (i & 1u) ? dev1 : dev2, k));
    }
    CHECK(tbl.count == 40u);

    for (uintptr_t i = 2; i <= 40; i += 4)
        CHECK(tbl.remove(reinterpret_cast<void*>(i * 16u)));
    CHECK(tbl.count == 30u);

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
            CHECK(!tbl.lookup(h, (d == dev1) ? dev2 : dev1, out));
        }
    }

    // 2. Deferred release reference counting with shared VS across 2 concurrent PSO jobs!
    void* shared_vs = reinterpret_cast<void*>(0x10u); // dev1
    ShaderKey got{};
    CHECK(tbl.lookup_and_pin(shared_vs, dev1, got, true));
    CHECK(tbl.lookup_and_pin(shared_vs, dev1, got, true));

    // Caller calls SDL_ReleaseGPUShader while 2 async compiles still hold pins -> MUST defer!
    CHECK(!tbl.request_release(shared_vs, dev1));
    // Once deferred, lookup must NOT expose it as a new live shader.
    CHECK(!tbl.lookup(shared_vs, dev1, got));

    // First job finishes -> still 1 pin left -> MUST NOT release yet!
    CHECK(!tbl.unpin_and_check_release(shared_vs, dev1));
    // Second job finishes -> 0 pins left + deferred -> MUST release now and remove slot!
    CHECK(tbl.unpin_and_check_release(shared_vs, dev1));
    CHECK(!tbl.unpin_and_check_release(shared_vs, dev1));

    // 3. Deferred release drained cleanly by remove_device().
    void* pinned_fs = reinterpret_cast<void*>(0x30u); // i=3 -> dev1
    CHECK(tbl.lookup_and_pin(pinned_fs, dev1, got, true));
    CHECK(!tbl.request_release(pinned_fs, dev1));

    void* deferred_out[64]{};
    const size_t ndef = tbl.remove_device(dev1, deferred_out, 64u);
    CHECK(ndef == 1u && deferred_out[0] == pinned_fs);

    // dev2 entries remain intact!
    for (uintptr_t i = 2; i <= 40; i += 2) {
        if ((i % 4u) != 2u) {
            CHECK(tbl.lookup(reinterpret_cast<void*>(i * 16u), dev2, got));
        }
    }

    std::printf("[PASS] test_shader_handle_table_and_deferred_release\n");
}

static void test_async_cache_lifecycle_lpt_and_coexistence() {
    auto gfx = std::make_unique<AsyncPipelineCache<kGraphicsCacheCap, AsyncGfxJob>>();
    auto cmp = std::make_unique<AsyncPipelineCache<kComputeCacheCap, AsyncCmpJob>>();
    gfx->reset();
    cmp->reset();

    void* dev = reinterpret_cast<void*>(0xD3D12);
    uintptr_t next_real = 0x100000;
    std::set<void*> live_gpu_handles;
    std::unordered_map<void*, uint32_t> outer_mod_map;

    SdlVertexBufferDesc vbs[2];
    SdlVertexAttribute attrs[3];
    SdlGpuColorTargetDesc cts[1];
    void* vs_h = reinterpret_cast<void*>(0x7001);
    void* fs_h = reinterpret_cast<void*>(0x7002);
    auto base_info = make_base_gfx_info(vs_h, fs_h, vbs, attrs, cts);

    auto queue_gfx = [&](const PipelineKey& k, uint32_t weight, uint32_t tag) -> void* {
        size_t slot = gfx->lookup_parked_for_checkout(dev, k);
        if (slot == kInvalidCacheSlot) {
            void* ed = nullptr;
            void* eh = nullptr;
            slot = gfx->reserve_async_checked_out(dev, k, weight, ed, eh);
            CHECK(slot != kInvalidCacheSlot);
            CHECK(gfx->entries[slot].job.populate_from(base_info, vs_h, fs_h));
            if (eh)
                CHECK(live_gpu_handles.erase(eh) == 1u);
        }
        void* tok = gfx->token_for_slot(slot);
        // Outer mod tracks every returned opaque token in its non-refcounted map.
        CHECK(outer_mod_map.find(tok) == outer_mod_map.end());
        outer_mod_map[tok] = tag;
        return tok;
    };

    auto release_gfx = [&](void* tok) {
        CHECK(outer_mod_map.erase(tok) == 1u);
        size_t slot = 0u;
        CHECK(gfx->slot_from_token(tok, slot));
        CHECK(gfx->release_token(slot, dev));
    };

    // 1. Main Menu queues 67 graphics pipelines with varying sizes.
    std::vector<PipelineKey> keys;
    std::vector<void*> menu_toks;
    for (uint32_t i = 0; i < 67u; ++i) {
        PipelineKey k{{0xA000u + i, 0xB000u + i}, reinterpret_cast<uintptr_t>(dev), 1000u + i};
        keys.push_back(k);
        menu_toks.push_back(queue_gfx(k, 10000u + ((i * 37u) % 67u) * 2000u, i));
    }
    CHECK(gfx->stats.async_queued == 67u);
    CHECK(gfx->count_compile_state(CompileState::Queued) == 67u);

    // 2. Verify LPT scheduling: peek_best_queued MUST pick the largest weight_bytes first!
    uint32_t last_w = ~0u;
    for (int step = 0; step < 10; ++step) {
        uint32_t prio = 0u, w = 0u;
        size_t s = gfx->peek_best_queued(prio, w);
        CHECK(s != kInvalidCacheSlot && prio == kPrioDemand && w <= last_w);
        last_w = w;
        CHECK(gfx->claim_queued(s));
        void* real = reinterpret_cast<void*>(next_real += 0x10);
        live_gpu_handles.insert(real);
        gfx->finish_compile(s, dev, real);
        // Lock-free fast_load_real now resolves instantly!
        CHECK(gfx->fast_load_real(s) == real);
    }

    // 3. Concurrent identical pipeline live simultaneously MUST get a distinct token!
    void* dup_tok = queue_gfx(keys[0], 50000u, 999u);
    CHECK(dup_tok != menu_toks[0]);
    release_gfx(dup_tok);

    // 4. Demand Bind on a still-Queued pipeline triggers work-stealing!
    size_t steal_slot = 0u;
    CHECK(gfx->slot_from_token(menu_toks[5], steal_slot));
    if (gfx->fast_load_real(steal_slot) == nullptr) {
        void* real_out = nullptr;
        CHECK(gfx->begin_resolve(steal_slot, real_out) == ResolveAction::Steal);
        void* stolen_real = reinterpret_cast<void*>(next_real += 0x10);
        live_gpu_handles.insert(stolen_real);
        gfx->finish_compile(steal_slot, dev, stolen_real);
        CHECK(gfx->fast_load_real(steal_slot) == stolen_real);
    }

    // 5. Main Menu tears down while 50+ pipelines are STILL Queued -> non-blocking park!
    for (void* t : menu_toks)
        release_gfx(t);
    CHECK(outer_mod_map.empty());
    CHECK(gfx->count_owner_state(OwnerState::Parked) == 68u);

    // 6. Flower Hill recreates all 67 pipelines -> 100% cache hits (re-attaching
    //    both Ready AND still-Queued slots with ZERO duplicate compiles!).
    const uint32_t queued_before = gfx->stats.async_queued;
    std::vector<void*> fh_toks;
    for (uint32_t i = 0; i < 67u; ++i)
        fh_toks.push_back(queue_gfx(keys[i], 20000u, 200u + i));
    CHECK(gfx->stats.hits == 67u);
    CHECK(gfx->stats.async_queued == queued_before);

    // 7. Compile a few remaining queued jobs, then release & drain device cleanly.
    for (void* t : fh_toks)
        release_gfx(t);
    void* drained[kGraphicsCacheCap]{};
    size_t cancelled = 0u;
    const size_t ng = gfx->drain_device(dev, drained, kGraphicsCacheCap, [&](AsyncGfxJob& j) {
        if (j.pins_held) {
            ++cancelled;
            j.pins_held = 0u;
        }
    });
    for (size_t i = 0; i < ng; ++i)
        CHECK(live_gpu_handles.erase(drained[i]) == 1u);
    CHECK(live_gpu_handles.empty());
    CHECK(cancelled > 0u);

    std::printf("[PASS] test_async_cache_lifecycle_lpt_and_coexistence\n");
}

static void test_lru_eviction_never_evicts_queued_or_compiling() {
    AsyncPipelineCache<4, AsyncCmpJob> cache{};
    cache.reset();
    void* dev = reinterpret_cast<void*>(0x5000);
    std::set<void*> live;

    auto mk_key = [&](uint64_t id) {
        return PipelineKey{{id, id * 3u}, reinterpret_cast<uintptr_t>(dev), 64u};
    };

    // Slot 0: Parked + Ready (oldest -> evictable).
    // Slot 1: Parked + Ready (newer).
    // Slot 2: Parked + Queued (in-flight -> MUST NOT be evicted!).
    // Slot 3: Parked + Compiling (in-flight -> MUST NOT be evicted!).
    void* ed = nullptr;
    void* eh = nullptr;
    void* r0 = reinterpret_cast<void*>(0x1010);
    void* r1 = reinterpret_cast<void*>(0x1020);
    live.insert(r0);
    live.insert(r1);

    size_t s0 = cache.insert_sync_ready_checked_out(dev, mk_key(0), r0, ed, eh);
    size_t s1 = cache.insert_sync_ready_checked_out(dev, mk_key(1), r1, ed, eh);
    size_t s2 = cache.reserve_async_checked_out(dev, mk_key(2), 100u, ed, eh);
    size_t s3 = cache.reserve_async_checked_out(dev, mk_key(3), 200u, ed, eh);
    CHECK(cache.claim_queued(s3));
    CHECK(cache.release_token(s0, dev));
    CHECK(cache.release_token(s1, dev));
    CHECK(cache.release_token(s2, dev));
    CHECK(cache.release_token(s3, dev));

    // Refresh s0 so s1 becomes LRU!
    CHECK(cache.lookup_parked_for_checkout(dev, mk_key(0)) == s0);
    CHECK(cache.release_token(s0, dev));

    // Insert key 4 -> MUST evict s1 (r1), leaving s0, s2 (Queued), s3 (Compiling) untouched!
    void* r4 = reinterpret_cast<void*>(0x1040);
    live.insert(r4);
    size_t s4 = cache.insert_sync_ready_checked_out(dev, mk_key(4), r4, ed, eh);
    CHECK(s4 == s1 && ed == dev && eh == r1);
    CHECK(live.erase(eh) == 1u);
    CHECK(cache.entries[s2].compile == CompileState::Queued);
    CHECK(cache.entries[s3].compile == CompileState::Compiling);

    // Finish s3 so drain sees it, then drain all.
    void* r3 = reinterpret_cast<void*>(0x1030);
    live.insert(r3);
    cache.finish_compile(s3, dev, r3);

    void* drained[4]{};
    size_t cancelled = 0u;
    const size_t n = cache.drain_device(dev, drained, 4, [&](AsyncCmpJob&) { ++cancelled; });
    CHECK(n == 3u && cancelled == 1u);
    for (size_t i = 0; i < n; ++i)
        CHECK(live.erase(drained[i]) == 1u);
    CHECK(live.empty());

    std::printf("[PASS] test_lru_eviction_never_evicts_queued_or_compiling\n");
}

static void test_multithreaded_async_gfx_cmp_and_teardown() {
    auto gfx = std::make_unique<AsyncPipelineCache<kGraphicsCacheCap, AsyncGfxJob>>();
    auto cmp = std::make_unique<AsyncPipelineCache<kComputeCacheCap, AsyncCmpJob>>();
    auto shaders = std::make_unique<ShaderHandleTable<1024>>();

    for (int iter = 0; iter < 15; ++iter) {
        gfx->reset();
        cmp->reset();
        shaders->clear();

        std::mutex pipe_mtx;
        std::condition_variable pipe_cv;
        std::mutex shader_mtx;
        std::vector<std::pair<void*, void*>> deferred_shaders;

        std::mutex alloc_mtx;
        std::set<void*> live_gfx_handles;
        std::set<void*> live_cmp_handles;
        std::set<void*> live_shaders;
        std::atomic<uint32_t> bad_ops{0u};
        std::atomic<uintptr_t> handle_gen{0x100000u + static_cast<uintptr_t>(iter) * 0x10000u};

        bool stop = false;
        uint32_t prewarm_idx = 0u;
        void* dev = reinterpret_cast<void*>(0x90000 + iter * 0x100);

        auto unpin_pair = [&](void* vs, void* fs) {
            std::lock_guard<std::mutex> lk(shader_mtx);
            if (vs && shaders->unpin_and_check_release(vs, dev))
                deferred_shaders.push_back({dev, vs});
            if (fs && shaders->unpin_and_check_release(fs, dev))
                deferred_shaders.push_back({dev, fs});
        };

        auto drain_shaders = [&]() {
            std::vector<std::pair<void*, void*>> batch;
            {
                std::lock_guard<std::mutex> lk(shader_mtx);
                batch.swap(deferred_shaders);
            }
            for (auto& [d, sh] : batch) {
                (void)d;
                std::lock_guard<std::mutex> g(alloc_mtx);
                if (live_shaders.erase(sh) != 1u)
                    bad_ops.fetch_add(1u, std::memory_order_relaxed);
            }
        };

        auto mock_compile_gfx = [&](const SdlGpuGraphicsPipelineCreateInfo& info) -> void* {
            // Assert BOTH shaders are STILL ALIVE (no use-after-free while compiling!).
            {
                std::lock_guard<std::mutex> g(alloc_mtx);
                if (!live_shaders.count(info.vertex_shader) || !live_shaders.count(info.fragment_shader))
                    bad_ops.fetch_add(1u, std::memory_order_relaxed);
            }
            std::this_thread::sleep_for(std::chrono::microseconds(60u + (reinterpret_cast<uintptr_t>(info.fragment_shader) % 5u) * 30u));
            void* h = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
            std::lock_guard<std::mutex> g(alloc_mtx);
            live_gfx_handles.insert(h);
            return h;
        };

        auto mock_compile_cmp = [&](const SdlGpuComputePipelineCreateInfo& info) -> void* {
            if (!info.code || info.code_size == 0u || !info.entrypoint)
                bad_ops.fetch_add(1u, std::memory_order_relaxed);
            std::this_thread::sleep_for(std::chrono::microseconds(50u + (info.code_size % 5u) * 25u));
            void* h = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
            std::lock_guard<std::mutex> g(alloc_mtx);
            live_cmp_handles.insert(h);
            return h;
        };

        // Launch 6 parallel worker threads sharing the unified LPT queue!
        std::vector<std::thread> workers;
        for (int w = 0; w < 6; ++w) {
            workers.emplace_back([&]() {
                for (;;) {
                    int kind = 0; // 1=gfx, 2=cmp, 3=prewarm
                    size_t slot = kInvalidCacheSlot;
                    uint32_t pw = 0u;
                    {
                        std::unique_lock<std::mutex> lk(pipe_mtx);
                        for (;;) {
                            if (stop)
                                return;
                            uint32_t gp = 0u, gw = 0u, cp = 0u, cw = 0u;
                            size_t gs = gfx->peek_best_queued(gp, gw);
                            size_t cs = cmp->peek_best_queued(cp, cw);
                            if (gs != kInvalidCacheSlot || cs != kInvalidCacheSlot) {
                                const bool pick_gfx = (gs != kInvalidCacheSlot)
                                    && (cs == kInvalidCacheSlot || gp > cp || (gp == cp && gw >= cw));
                                if (pick_gfx && gfx->claim_queued(gs)) {
                                    kind = 1; slot = gs; break;
                                }
                                if (!pick_gfx && cmp->claim_queued(cs)) {
                                    kind = 2; slot = cs; break;
                                }
                            }
                            if (prewarm_idx < 10u) {
                                kind = 3; pw = prewarm_idx++; break;
                            }
                            pipe_cv.wait(lk);
                        }
                    }

                    if (kind == 1) {
                        auto& e = gfx->entries[slot];
                        void* real = mock_compile_gfx(e.job.info);
                        void* vs = e.job.pinned_vs;
                        void* fs = e.job.pinned_fs;
                        uint8_t held = e.job.pins_held;
                        e.job.clear();
                        if (held)
                            unpin_pair(vs, fs);
                        {
                            std::lock_guard<std::mutex> lk(pipe_mtx);
                            gfx->finish_compile(slot, dev, real);
                        }
                        pipe_cv.notify_all();
                    } else if (kind == 2) {
                        auto& e = cmp->entries[slot];
                        void* real = mock_compile_cmp(e.job.info);
                        uint8_t* buf = e.job.owned_code;
                        e.job.clear();
                        delete[] buf;
                        {
                            std::lock_guard<std::mutex> lk(pipe_mtx);
                            cmp->finish_compile(slot, dev, real);
                        }
                        pipe_cv.notify_all();
                    } else if (kind == 3) {
                        PipelineKey pk{{0xC0000u + pw, 0xD0000u + pw}, reinterpret_cast<uintptr_t>(dev), 2048u + pw};
                        size_t ps = kInvalidCacheSlot;
                        {
                            std::lock_guard<std::mutex> lk(pipe_mtx);
                            if (!stop)
                                ps = cmp->begin_prewarm(dev, pk, 2048u + pw);
                        }
                        if (ps != kInvalidCacheSlot) {
                            uint8_t dummy[16]{};
                            SdlGpuComputePipelineCreateInfo ci{sizeof(dummy), dummy, "prewarm", kSdlShaderFmtDxil, 0,0,0,0,0,0,1,1,1,0};
                            void* real = mock_compile_cmp(ci);
                            {
                                std::lock_guard<std::mutex> lk(pipe_mtx);
                                cmp->finish_compile(ps, dev, real);
                            }
                            pipe_cv.notify_all();
                        }
                    }
                }
            });
        }

        // Main thread creates 48 graphics PSOs (and immediately calls SDL_ReleaseGPUShader
        // right after each pipeline, just like dirttown.exe!) + 24 compute PSOs.
        SdlVertexBufferDesc vbs[2];
        SdlVertexAttribute attrs[3];
        SdlGpuColorTargetDesc cts[1];
        std::vector<void*> gfx_toks;
        std::vector<PipelineKey> gfx_keys;
        std::vector<void*> cmp_toks;

        for (uint32_t i = 0; i < 48u; ++i) {
            void* vs = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
            void* fs = reinterpret_cast<void*>(handle_gen.fetch_add(0x10u, std::memory_order_relaxed));
            {
                std::lock_guard<std::mutex> g(alloc_mtx);
                live_shaders.insert(vs);
                live_shaders.insert(fs);
            }
            ShaderKey vk{{i * 3u + 1u, 1u}, 4096u, kSdlShaderFmtDxil, 0u, 0,0,0,0, 0x7u};
            ShaderKey fk{{i * 5u + 2u, 2u}, 16384u + i * 1024u, kSdlShaderFmtDxil, 1u, 0,0,0,0, kInvalidTexcoordMask};
            {
                std::lock_guard<std::mutex> lk(shader_mtx);
                CHECK(shaders->insert(vs, dev, vk));
                CHECK(shaders->insert(fs, dev, fk));
                ShaderKey tmp{};
                CHECK(shaders->lookup_and_pin(vs, dev, tmp, true));
                CHECK(shaders->lookup_and_pin(fs, dev, tmp, true));
            }
            auto info = make_base_gfx_info(vs, fs, vbs, attrs, cts);
            PipelineKey pk{{0x10000u + i, 0x20000u + i}, reinterpret_cast<uintptr_t>(dev), vk.code_size + fk.code_size};
            gfx_keys.push_back(pk);

            size_t slot = kInvalidCacheSlot;
            {
                std::lock_guard<std::mutex> lk(pipe_mtx);
                void* ed = nullptr; void* eh = nullptr;
                // Pair every 2 PSOs under the same FS group_hash (mirrors Dirt Town's duplicate FS variants).
                const uint64_t grp = 0x55550000ull + (i / 2u);
                slot = gfx->reserve_async_checked_out(dev, pk, vk.code_size + fk.code_size, ed, eh, grp);
                CHECK(slot != kInvalidCacheSlot);
                CHECK(gfx->entries[slot].job.populate_from(info, vs, fs));
            }
            pipe_cv.notify_all();
            gfx_toks.push_back(gfx->token_for_slot(slot));

            // Immediately release BOTH shaders while worker is compiling!
            bool rel_vs = false, rel_fs = false;
            {
                std::lock_guard<std::mutex> lk(shader_mtx);
                rel_vs = shaders->request_release(vs, dev);
                rel_fs = shaders->request_release(fs, dev);
            }
            if (rel_vs) {
                std::lock_guard<std::mutex> g(alloc_mtx);
                CHECK(live_shaders.erase(vs) == 1u);
            }
            if (rel_fs) {
                std::lock_guard<std::mutex> g(alloc_mtx);
                CHECK(live_shaders.erase(fs) == 1u);
            }
            drain_shaders();
        }

        for (uint32_t i = 0; i < 24u; ++i) {
            PipelineKey pk{{0xC0000u + i, 0xD0000u + i}, reinterpret_cast<uintptr_t>(dev), 2048u + i};
            size_t slot = kInvalidCacheSlot;
            {
                std::lock_guard<std::mutex> lk(pipe_mtx);
                slot = cmp->lookup_parked_for_checkout(dev, pk);
                if (slot == kInvalidCacheSlot) {
                    auto* buf = new uint8_t[32]{};
                    SdlGpuComputePipelineCreateInfo ci{32u, buf, "main", kSdlShaderFmtDxil, 0,0,0,0,0,0,64,1,1,0};
                    void* ed = nullptr; void* eh = nullptr;
                    slot = cmp->reserve_async_checked_out(dev, pk, 2048u + i, ed, eh);
                    CHECK(slot != kInvalidCacheSlot);
                    CHECK(cmp->entries[slot].job.populate_from(ci, buf));
                }
            }
            pipe_cv.notify_all();
            cmp_toks.push_back(cmp->token_for_slot(slot));
        }

        // Main thread binds 16 graphics + 10 compute pipelines (exercising fast-path, work-steal & CV wait!).
        for (size_t i = 0; i < 16u; ++i) {
            size_t slot = 0u;
            CHECK(gfx->slot_from_token(gfx_toks[i], slot));
            void* real = gfx->fast_load_real(slot);
            if (!real) {
                for (;;) {
                    ResolveAction act = ResolveAction::Failed;
                    {
                        std::unique_lock<std::mutex> lk(pipe_mtx);
                        act = gfx->begin_resolve(slot, real);
                        if (act == ResolveAction::Ready || act == ResolveAction::Failed)
                            break;
                        if (act == ResolveAction::Wait) {
                            ++gfx->entries[slot].waiters;
                            pipe_cv.wait(lk);
                            --gfx->entries[slot].waiters;
                            continue;
                        }
                    }
                    // Stolen!
                    auto& e = gfx->entries[slot];
                    real = mock_compile_gfx(e.job.info);
                    void* vs = e.job.pinned_vs;
                    void* fs = e.job.pinned_fs;
                    uint8_t held = e.job.pins_held;
                    e.job.clear();
                    if (held)
                        unpin_pair(vs, fs);
                    {
                        std::lock_guard<std::mutex> lk(pipe_mtx);
                        gfx->finish_compile(slot, dev, real);
                    }
                    pipe_cv.notify_all();
                    break;
                }
            }
            CHECK(real != nullptr);
        }

        for (size_t i = 0; i < 10u; ++i) {
            size_t slot = 0u;
            CHECK(cmp->slot_from_token(cmp_toks[i], slot));
            void* real = cmp->fast_load_real(slot);
            if (!real) {
                for (;;) {
                    ResolveAction act = ResolveAction::Failed;
                    {
                        std::unique_lock<std::mutex> lk(pipe_mtx);
                        act = cmp->begin_resolve(slot, real);
                        if (act == ResolveAction::Ready || act == ResolveAction::Failed)
                            break;
                        if (act == ResolveAction::Wait) {
                            ++cmp->entries[slot].waiters;
                            pipe_cv.wait(lk);
                            --cmp->entries[slot].waiters;
                            continue;
                        }
                    }
                    auto& e = cmp->entries[slot];
                    real = mock_compile_cmp(e.job.info);
                    uint8_t* buf = e.job.owned_code;
                    e.job.clear();
                    delete[] buf;
                    {
                        std::lock_guard<std::mutex> lk(pipe_mtx);
                        cmp->finish_compile(slot, dev, real);
                    }
                    pipe_cv.notify_all();
                    break;
                }
            }
            CHECK(real != nullptr);
        }

        // Release all tokens (Menu -> Site transition while workers are still active!),
        // then immediately re-checkout first 20 graphics pipelines!
        for (void* t : gfx_toks) {
            size_t s = 0u;
            CHECK(gfx->slot_from_token(t, s));
            std::lock_guard<std::mutex> lk(pipe_mtx);
            CHECK(gfx->release_token(s, dev));
        }
        for (size_t i = 0; i < 20u; ++i) {
            std::lock_guard<std::mutex> lk(pipe_mtx);
            size_t s = gfx->lookup_parked_for_checkout(dev, gfx_keys[i]);
            CHECK(s != kInvalidCacheSlot);
            CHECK(gfx->release_token(s, dev));
        }

        // Tear down device mid-flight (just like DestroyGPUDevice)!
        {
            std::lock_guard<std::mutex> lk(pipe_mtx);
            gfx->begin_destroy_device(dev);
            cmp->begin_destroy_device(dev);
            stop = true;
        }
        pipe_cv.notify_all();
        for (auto& th : workers)
            th.join();

        void* dg[kGraphicsCacheCap]{};
        void* dc[kComputeCacheCap]{};
        std::vector<std::pair<void*, void*>> cancelled_pins;
        const size_t ng = gfx->drain_device(dev, dg, kGraphicsCacheCap, [&](AsyncGfxJob& j) {
            if (j.pins_held) {
                cancelled_pins.push_back({j.pinned_vs, j.pinned_fs});
                j.pins_held = 0u;
            }
        });
        const size_t nc = cmp->drain_device(dev, dc, kComputeCacheCap, [&](AsyncCmpJob& j) {
            delete[] j.owned_code;
            j.owned_code = nullptr;
        });
        for (size_t i = 0; i < ng; ++i)
            CHECK(live_gfx_handles.erase(dg[i]) == 1u);
        for (size_t i = 0; i < nc; ++i)
            CHECK(live_cmp_handles.erase(dc[i]) == 1u);
        for (auto& [vs, fs] : cancelled_pins)
            unpin_pair(vs, fs);
        void* rem_sh[1024]{};
        const size_t nrem = shaders->remove_device(dev, rem_sh, 1024u);
        for (size_t i = 0; i < nrem; ++i)
            CHECK(live_shaders.erase(rem_sh[i]) == 1u);
        drain_shaders();

        CHECK(bad_ops.load() == 0u);
        CHECK(live_gfx_handles.empty());
        CHECK(live_cmp_handles.empty());
        CHECK(live_shaders.empty());
    }

    std::printf("[PASS] test_multithreaded_async_gfx_cmp_and_teardown (15 stress iterations x 6 workers)\n");
}

static void test_inflight_group_dedup() {
    auto gfx = std::make_unique<AsyncPipelineCache<kGraphicsCacheCap, AsyncGfxJob>>();
    gfx->reset();
    void* dev = reinterpret_cast<void*>(0xD3D12);
    void* ed = nullptr;
    void* eh = nullptr;

    // Two heavy PSOs sharing fragment shader group 0xA001, plus one distinct heavy PSO 0xB002.
    PipelineKey k1{{1u, 1u}, reinterpret_cast<uintptr_t>(dev), 192572u};
    PipelineKey k2{{2u, 2u}, reinterpret_cast<uintptr_t>(dev), 192572u};
    PipelineKey k3{{3u, 3u}, reinterpret_cast<uintptr_t>(dev), 150000u};
    const size_t s1 = gfx->reserve_async_checked_out(dev, k1, 192572u, ed, eh, 0xA001ull);
    const size_t s2 = gfx->reserve_async_checked_out(dev, k2, 192572u, ed, eh, 0xA001ull);
    const size_t s3 = gfx->reserve_async_checked_out(dev, k3, 150000u, ed, eh, 0xB002ull);
    CHECK(s1 != kInvalidCacheSlot && s2 != kInvalidCacheSlot && s3 != kInvalidCacheSlot);

    // Worker 0 claims s1 (largest weight, group 0xA001).
    uint32_t prio = 0u, w = 0u;
    CHECK(gfx->peek_best_queued(prio, w) == s1);
    CHECK(gfx->claim_queued(s1));

    // Worker 1 MUST skip s2 (same group 0xA001 as in-flight s1) and claim distinct s3!
    CHECK(gfx->peek_best_queued(prio, w) == s3);
    CHECK(gfx->claim_queued(s3));

    // Worker 2 sees NO runnable job (s2 waits for s1 to populate driver's FS stage cache).
    CHECK(gfx->peek_best_queued(prio, w) == kInvalidCacheSlot);

    // Main thread binding s2 while s1 is Compiling MUST Wait (NOT steal & duplicate-compile!).
    void* out_real = nullptr;
    CHECK(gfx->begin_resolve(s2, out_real) == ResolveAction::Wait);

    // Once s1 finishes compiling, s2 immediately becomes runnable & stealable!
    gfx->finish_compile(s1, dev, reinterpret_cast<void*>(0x9001));
    CHECK(gfx->peek_best_queued(prio, w) == s2);
    CHECK(gfx->begin_resolve(s2, out_real) == ResolveAction::Steal);
    gfx->finish_compile(s2, dev, reinterpret_cast<void*>(0x9002));
    gfx->finish_compile(s3, dev, reinterpret_cast<void*>(0x9003));
    CHECK(gfx->begin_resolve(s2, out_real) == ResolveAction::Ready && out_real == reinterpret_cast<void*>(0x9002));

    std::printf("[PASS] test_inflight_group_dedup\n");
}

} // namespace

int main() {
    test_shader_async_mode();
    test_deep_graphics_and_compute_hashing();
    test_psv0_and_isg1_validators();
    test_shader_handle_table_and_deferred_release();
    test_async_cache_lifecycle_lpt_and_coexistence();
    test_lru_eviction_never_evicts_queued_or_compiling();
    test_inflight_group_dedup();
    test_multithreaded_async_gfx_cmp_and_teardown();

    if (g_failures != 0) {
        std::fprintf(stderr, "FAILED with %d error(s)\n", g_failures);
        return 1;
    }
    std::printf("ALL SHADER COMPILE OPT TESTS PASSED!\n");
    return 0;
}
