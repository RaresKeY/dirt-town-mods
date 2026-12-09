/* Clean-room Shader & PSO Compilation Optimization Core (shader_compile_opt.h)
 *
 * Freestanding Win64 / host-testable C++20 header shared between
 * mods/core-optimizations/src/shader_compile_opt.cpp and ASan+UBSan unit tests
 * (mods/core-optimizations/tests/test_shader_compile_opt.cpp):
 *
 *   Layer A — In-Process Graphics & Compute PSO Deduplication Cache:
 *     - Exact 128-bit dual-lane WyMix hashing of shader bytecode + every field
 *       of SDL_GPUShaderCreateInfo, SDL_GPUGraphicsPipelineCreateInfo (vertex
 *       buffers, vertex attributes, primitive type, rasterizer, multisample,
 *       depth/stencil, every color target + blend state, depth format, props),
 *       and SDL_GPUComputePipelineCreateInfo (bytecode, entrypoint, format,
 *       all 6 resource counts, threadcount X/Y/Z, props).
 *     - Checkout/checkin semantics: concurrently live pipelines always retain
 *       strictly distinct SDL_GPU*Pipeline* handles (so outer mods' non-refcounted
 *       HandleSlotMaps like materials/heavy-shaders/vehicle-optimization never
 *       alias or prematurely remove an active pipeline), while released pipelines
 *       park in a bounded LRU cache (256 graphics + 128 compute) for <5 us reuse
 *       across Main Menu -> Site transitions and live reloads.
 *     - Fail-closed on unknown shader handles or non-zero opaque SDL_PropertiesID.
 *
 *   Layer B — Parallel Multi-Threaded Cold Compute PSO Pre-Warm Coordination:
 *     - In-flight `Compiling` reservation slots allow background D3D12 worker
 *       threads to pre-compile the slowest stock compute shaders in parallel
 *       during audio/menu startup, depositing compiled pipelines straight into
 *       Layer A's cache (or letting the main thread join an in-flight compile
 *       without ever duplicating work).
 *     - Exact DXIL PSV0 resource-binding validator ensures pre-warm skips any
 *       shader modified on disk with incompatible resource counts.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_core_opt {

// ============================================================================
// Verified SDL3 GPU Struct Layouts (Win64 ABI, verified against D3D12 backend)
// ============================================================================

constexpr uint32_t kSdlShaderFmtDxil = 1u << 3; // SDL_GPU_SHADERFORMAT_DXIL = 8

struct SdlGpuShaderCreateInfo {
    size_t code_size;
    const uint8_t* code;
    const char* entrypoint;
    uint32_t format;
    uint32_t stage;
    uint32_t num_samplers;
    uint32_t num_storage_textures;
    uint32_t num_storage_buffers;
    uint32_t num_uniform_buffers;
    uint32_t props;
};
static_assert(sizeof(SdlGpuShaderCreateInfo) == 56);

struct SdlGpuComputePipelineCreateInfo {
    size_t code_size;
    const uint8_t* code;
    const char* entrypoint;
    uint32_t format;
    uint32_t num_samplers;
    uint32_t num_readonly_storage_textures;
    uint32_t num_readonly_storage_buffers;
    uint32_t num_readwrite_storage_textures;
    uint32_t num_readwrite_storage_buffers;
    uint32_t num_uniform_buffers;
    uint32_t threadcount_x;
    uint32_t threadcount_y;
    uint32_t threadcount_z;
    uint32_t props;
};
static_assert(sizeof(SdlGpuComputePipelineCreateInfo) == 72);

struct SdlVertexBufferDesc {
    uint32_t slot;
    uint32_t pitch;
    uint32_t input_rate;
    uint32_t instance_step_rate;
};
static_assert(sizeof(SdlVertexBufferDesc) == 16);

struct SdlVertexAttribute {
    uint32_t location;
    uint32_t buffer_slot;
    uint32_t format;
    uint32_t offset;
};
static_assert(sizeof(SdlVertexAttribute) == 16);

struct SdlGpuVertexInputState {
    const SdlVertexBufferDesc* vertex_buffer_descriptions;
    uint32_t num_vertex_buffers;
    const SdlVertexAttribute* vertex_attributes;
    uint32_t num_vertex_attributes;
};
static_assert(sizeof(SdlGpuVertexInputState) == 32);

struct SdlGpuRasterizerState {
    uint32_t fill_mode;
    uint32_t cull_mode;
    uint32_t front_face;
    float depth_bias_constant_factor;
    float depth_bias_clamp;
    float depth_bias_slope_factor;
    uint8_t enable_depth_bias;
    uint8_t enable_depth_clip;
    uint8_t pad[2];
};
static_assert(sizeof(SdlGpuRasterizerState) == 28);

struct SdlGpuMultisampleState {
    uint32_t sample_count;
    uint32_t sample_mask;
    uint8_t enable_mask;
    uint8_t enable_alpha_to_coverage;
    uint8_t pad[2];
};
static_assert(sizeof(SdlGpuMultisampleState) == 12);

struct SdlGpuStencilOpState {
    uint32_t fail_op;
    uint32_t pass_op;
    uint32_t depth_fail_op;
    uint32_t compare_op;
};
static_assert(sizeof(SdlGpuStencilOpState) == 16);

struct SdlGpuDepthStencilState {
    uint32_t compare_op;
    SdlGpuStencilOpState back_stencil_state;
    SdlGpuStencilOpState front_stencil_state;
    uint8_t compare_mask;
    uint8_t write_mask;
    uint8_t enable_depth_test;
    uint8_t enable_depth_write;
    uint8_t enable_stencil_test;
    uint8_t pad[3];
};
static_assert(sizeof(SdlGpuDepthStencilState) == 44);

struct SdlGpuColorTargetBlendState {
    uint32_t src_color_blendfactor;
    uint32_t dst_color_blendfactor;
    uint32_t color_blend_op;
    uint32_t src_alpha_blendfactor;
    uint32_t dst_alpha_blendfactor;
    uint32_t alpha_blend_op;
    uint8_t color_write_mask;
    uint8_t enable_blend;
    uint8_t enable_color_write_mask;
    uint8_t pad[5]; // SDL3 padding1 + padding2 + trailing 4B align -> 32B total
};
static_assert(sizeof(SdlGpuColorTargetBlendState) == 32);

struct SdlGpuColorTargetDesc {
    uint32_t format;
    SdlGpuColorTargetBlendState blend_state;
};
static_assert(sizeof(SdlGpuColorTargetDesc) == 36);

struct SdlGpuTargetInfo {
    const SdlGpuColorTargetDesc* color_target_descriptions;
    uint32_t num_color_targets;
    uint32_t depth_stencil_format;
    uint8_t has_depth_stencil_target;
    uint8_t pad[3];
};
static_assert(sizeof(SdlGpuTargetInfo) == 24);

struct SdlGpuGraphicsPipelineCreateInfo {
    void* vertex_shader;
    void* fragment_shader;
    SdlGpuVertexInputState vertex_input_state;
    uint32_t primitive_type;
    SdlGpuRasterizerState rasterizer_state;
    SdlGpuMultisampleState multisample_state;
    SdlGpuDepthStencilState depth_stencil_state;
    SdlGpuTargetInfo target_info;
    uint32_t props;
};
static_assert(sizeof(SdlGpuGraphicsPipelineCreateInfo) == 168);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, vertex_input_state) == 0x10);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, primitive_type) == 0x30);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, rasterizer_state) == 0x34);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, multisample_state) == 0x50);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, depth_stencil_state) == 0x5C);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, target_info) == 0x88);
static_assert(offsetof(SdlGpuGraphicsPipelineCreateInfo, props) == 0xA0);

// ============================================================================
// Fast Dual-Lane 128-Bit Streaming Hasher (Zero CRT, Zero Tables, Full Avalanche)
// ============================================================================

struct Hash128 {
    uint64_t lo;
    uint64_t hi;

    bool operator==(const Hash128& o) const {
        return lo == o.lo && hi == o.hi;
    }
    bool operator!=(const Hash128& o) const {
        return !(*this == o);
    }
};

struct StreamHash128 {
    uint64_t s0;
    uint64_t s1;
    uint64_t total_bytes;

    static inline uint64_t wymix(uint64_t a, uint64_t b) {
        const __uint128_t prod = static_cast<__uint128_t>(a) * static_cast<__uint128_t>(b);
        return static_cast<uint64_t>(prod) ^ static_cast<uint64_t>(prod >> 64);
    }

    static inline uint64_t read_u64_le(const uint8_t* p) {
        return static_cast<uint64_t>(p[0])
             | (static_cast<uint64_t>(p[1]) << 8)
             | (static_cast<uint64_t>(p[2]) << 16)
             | (static_cast<uint64_t>(p[3]) << 24)
             | (static_cast<uint64_t>(p[4]) << 32)
             | (static_cast<uint64_t>(p[5]) << 40)
             | (static_cast<uint64_t>(p[6]) << 48)
             | (static_cast<uint64_t>(p[7]) << 56);
    }

    void init(uint64_t domain_tag) {
        s0 = 0xA0761D6478BD642Full ^ domain_tag;
        s1 = 0xE7037ED1A0B428DBull ^ wymix(domain_tag, 0x8EBC6AF09C88C6E3ull);
        total_bytes = 0ull;
    }

    void mix_u64(uint64_t v) {
        s0 = wymix(s0 ^ v, 0x9E3779B97F4A7C15ull);
        s1 = wymix(s1 ^ (v + 0x589965CC75374CC3ull), 0xBF58476D1CE4E5B9ull);
        total_bytes += 8ull;
    }

    void mix_u32(uint32_t v) {
        mix_u64(static_cast<uint64_t>(v) | 0xA5A5000000000000ull);
    }

    void mix_u8(uint8_t v) {
        mix_u64(static_cast<uint64_t>(v) | 0x5C00000000000000ull);
    }

    void mix_f32_canon(float f) {
        uint32_t bits = 0u;
        const auto* src = reinterpret_cast<const uint8_t*>(&f);
        bits = static_cast<uint32_t>(src[0])
             | (static_cast<uint32_t>(src[1]) << 8)
             | (static_cast<uint32_t>(src[2]) << 16)
             | (static_cast<uint32_t>(src[3]) << 24);
        if (bits == 0x80000000u)
            bits = 0u; // Canonicalize -0.0f to +0.0f
        mix_u32(bits);
    }

    void mix_bytes(const uint8_t* data, size_t len) {
        mix_u64(static_cast<uint64_t>(len));
        if (!data || len == 0u)
            return;
        size_t off = 0u;
        while (off + 16u <= len) {
            const uint64_t a = read_u64_le(data + off);
            const uint64_t b = read_u64_le(data + off + 8u);
            s0 = wymix(s0 ^ a, b ^ 0xE7037ED1A0B428DBull);
            s1 = wymix(s1 ^ b, a ^ 0x8EBC6AF09C88C6E3ull);
            off += 16u;
        }
        if (off + 8u <= len) {
            const uint64_t a = read_u64_le(data + off);
            s0 = wymix(s0 ^ a, 0xA0761D6478BD642Full);
            s1 = wymix(s1 ^ a, 0x589965CC75374CC3ull);
            off += 8u;
        }
        if (off < len) {
            uint64_t tail = 0ull;
            for (size_t i = 0; off + i < len; ++i)
                tail |= static_cast<uint64_t>(data[off + i]) << (i * 8u);
            s0 = wymix(s0 ^ tail, 0x1D8E4E27C47D124Full);
            s1 = wymix(s1 ^ (tail ^ (static_cast<uint64_t>(len - off) << 56)), 0xEB44ACCAB455D165ull);
        }
        total_bytes += len;
    }

    void mix_cstr(const char* s) {
        if (!s) {
            mix_u64(0xFFFFFFFFFFFFFFFFull);
            return;
        }
        size_t n = 0u;
        while (s[n])
            ++n;
        mix_bytes(reinterpret_cast<const uint8_t*>(s), n);
    }

    Hash128 finish() const {
        const uint64_t lo = wymix(s0 ^ total_bytes, s1 ^ 0xA0761D6478BD642Full);
        const uint64_t hi = wymix(s1 ^ (total_bytes * 0x9E3779B97F4A7C15ull), s0 ^ 0xE7037ED1A0B428DBull);
        return {lo, hi};
    }
};

struct ShaderKey {
    Hash128 hash;
    uint32_t code_size;
    uint32_t format;
    uint32_t stage;
    uint32_t num_samplers;
    uint32_t num_storage_textures;
    uint32_t num_storage_buffers;
    uint32_t num_uniform_buffers;
};

struct PipelineKey {
    Hash128 hash;
    uint64_t device_tag;
    uint32_t aux_size;

    bool operator==(const PipelineKey& o) const {
        return hash == o.hash && device_tag == o.device_tag && aux_size == o.aux_size;
    }
    bool operator!=(const PipelineKey& o) const {
        return !(*this == o);
    }
};

// ============================================================================
// Exact Deep Hashing of Shader, Graphics PSO & Compute PSO CreateInfo
// ============================================================================

inline bool hash_shader_create_info(const SdlGpuShaderCreateInfo& info, ShaderKey& out) {
    if (!info.code || info.code_size == 0u || info.code_size > (64u * 1024u * 1024u) || info.props != 0u)
        return false;
    StreamHash128 h;
    h.init(0x534844524B455931ull); // "SHDRKEY1"
    h.mix_bytes(info.code, info.code_size);
    h.mix_cstr(info.entrypoint);
    h.mix_u32(info.format);
    h.mix_u32(info.stage);
    h.mix_u32(info.num_samplers);
    h.mix_u32(info.num_storage_textures);
    h.mix_u32(info.num_storage_buffers);
    h.mix_u32(info.num_uniform_buffers);
    h.mix_u32(info.props);

    out.hash = h.finish();
    out.code_size = static_cast<uint32_t>(info.code_size);
    out.format = info.format;
    out.stage = info.stage;
    out.num_samplers = info.num_samplers;
    out.num_storage_textures = info.num_storage_textures;
    out.num_storage_buffers = info.num_storage_buffers;
    out.num_uniform_buffers = info.num_uniform_buffers;
    return true;
}

inline bool hash_graphics_pipeline_create_info(
    void* device,
    const SdlGpuGraphicsPipelineCreateInfo& info,
    const ShaderKey& vs_key,
    const ShaderKey& fs_key,
    PipelineKey& out
) {
    if (!device || info.props != 0u)
        return false;
    const auto& vi = info.vertex_input_state;
    if (vi.num_vertex_buffers > 32u || vi.num_vertex_attributes > 64u)
        return false;
    if (vi.num_vertex_buffers > 0u && !vi.vertex_buffer_descriptions)
        return false;
    if (vi.num_vertex_attributes > 0u && !vi.vertex_attributes)
        return false;
    const auto& ti = info.target_info;
    if (ti.num_color_targets > 8u)
        return false;
    if (ti.num_color_targets > 0u && !ti.color_target_descriptions)
        return false;

    StreamHash128 h;
    h.init(0x47465850534F4B31ull); // "GFXPSOK1"
    const uint64_t dev_u64 = reinterpret_cast<uintptr_t>(device);
    h.mix_u64(dev_u64);

    // 1. Exact VS & FS content + binding-count keys.
    h.mix_u64(vs_key.hash.lo);
    h.mix_u64(vs_key.hash.hi);
    h.mix_u32(vs_key.code_size);
    h.mix_u32(vs_key.format);
    h.mix_u32(vs_key.stage);
    h.mix_u32(vs_key.num_samplers);
    h.mix_u32(vs_key.num_storage_textures);
    h.mix_u32(vs_key.num_storage_buffers);
    h.mix_u32(vs_key.num_uniform_buffers);

    h.mix_u64(fs_key.hash.lo);
    h.mix_u64(fs_key.hash.hi);
    h.mix_u32(fs_key.code_size);
    h.mix_u32(fs_key.format);
    h.mix_u32(fs_key.stage);
    h.mix_u32(fs_key.num_samplers);
    h.mix_u32(fs_key.num_storage_textures);
    h.mix_u32(fs_key.num_storage_buffers);
    h.mix_u32(fs_key.num_uniform_buffers);

    // 2. Complete vertex input state (every VB desc & every vertex attribute).
    h.mix_u32(vi.num_vertex_buffers);
    for (uint32_t i = 0; i < vi.num_vertex_buffers; ++i) {
        const auto& vb = vi.vertex_buffer_descriptions[i];
        h.mix_u32(vb.slot);
        h.mix_u32(vb.pitch);
        h.mix_u32(vb.input_rate);
        h.mix_u32(vb.instance_step_rate);
    }
    h.mix_u32(vi.num_vertex_attributes);
    for (uint32_t i = 0; i < vi.num_vertex_attributes; ++i) {
        const auto& va = vi.vertex_attributes[i];
        h.mix_u32(va.location);
        h.mix_u32(va.buffer_slot);
        h.mix_u32(va.format);
        h.mix_u32(va.offset);
    }

    // 3. Primitive topology & rasterizer state (excluding uninitialized padding).
    h.mix_u32(info.primitive_type);
    const auto& rs = info.rasterizer_state;
    h.mix_u32(rs.fill_mode);
    h.mix_u32(rs.cull_mode);
    h.mix_u32(rs.front_face);
    const uint8_t db_on = rs.enable_depth_bias ? 1u : 0u;
    const uint8_t dc_on = rs.enable_depth_clip ? 1u : 0u;
    h.mix_u8(db_on);
    h.mix_u8(dc_on);
    if (db_on) {
        h.mix_f32_canon(rs.depth_bias_constant_factor);
        h.mix_f32_canon(rs.depth_bias_clamp);
        h.mix_f32_canon(rs.depth_bias_slope_factor);
    }

    // 4. Multisample state (excluding padding).
    const auto& ms = info.multisample_state;
    h.mix_u32(ms.sample_count);
    h.mix_u32(ms.sample_mask);
    h.mix_u8(ms.enable_mask ? 1u : 0u);
    h.mix_u8(ms.enable_alpha_to_coverage ? 1u : 0u);

    // 5. Depth/stencil state (excluding padding).
    const auto& ds = info.depth_stencil_state;
    h.mix_u32(ds.compare_op);
    h.mix_u32(ds.back_stencil_state.fail_op);
    h.mix_u32(ds.back_stencil_state.pass_op);
    h.mix_u32(ds.back_stencil_state.depth_fail_op);
    h.mix_u32(ds.back_stencil_state.compare_op);
    h.mix_u32(ds.front_stencil_state.fail_op);
    h.mix_u32(ds.front_stencil_state.pass_op);
    h.mix_u32(ds.front_stencil_state.depth_fail_op);
    h.mix_u32(ds.front_stencil_state.compare_op);
    h.mix_u8(ds.compare_mask);
    h.mix_u8(ds.write_mask);
    h.mix_u8(ds.enable_depth_test ? 1u : 0u);
    h.mix_u8(ds.enable_depth_write ? 1u : 0u);
    h.mix_u8(ds.enable_stencil_test ? 1u : 0u);

    // 6. Complete color target descriptions + blend state + depth target format (excluding padding).
    h.mix_u32(ti.num_color_targets);
    for (uint32_t i = 0; i < ti.num_color_targets; ++i) {
        const auto& ct = ti.color_target_descriptions[i];
        const auto& bl = ct.blend_state;
        h.mix_u32(ct.format);
        h.mix_u32(bl.src_color_blendfactor);
        h.mix_u32(bl.dst_color_blendfactor);
        h.mix_u32(bl.color_blend_op);
        h.mix_u32(bl.src_alpha_blendfactor);
        h.mix_u32(bl.dst_alpha_blendfactor);
        h.mix_u32(bl.alpha_blend_op);
        h.mix_u8(bl.color_write_mask);
        h.mix_u8(bl.enable_blend ? 1u : 0u);
        h.mix_u8(bl.enable_color_write_mask ? 1u : 0u);
    }
    const uint8_t has_ds = ti.has_depth_stencil_target ? 1u : 0u;
    h.mix_u8(has_ds);
    h.mix_u32(has_ds ? ti.depth_stencil_format : 0u);
    h.mix_u32(info.props);

    out.hash = h.finish();
    out.device_tag = dev_u64;
    out.aux_size = vs_key.code_size ^ (fs_key.code_size * 2654435761u);
    return true;
}

inline bool hash_compute_pipeline_create_info(
    void* device,
    const SdlGpuComputePipelineCreateInfo& info,
    PipelineKey& out
) {
    if (!device || !info.code || info.code_size == 0u
        || info.code_size > (64u * 1024u * 1024u) || info.props != 0u)
        return false;
    StreamHash128 h;
    h.init(0x434D5050534F4B31ull); // "CMPPSOK1"
    const uint64_t dev_u64 = reinterpret_cast<uintptr_t>(device);
    h.mix_u64(dev_u64);
    h.mix_bytes(info.code, info.code_size);
    h.mix_cstr(info.entrypoint);
    h.mix_u32(info.format);
    h.mix_u32(info.num_samplers);
    h.mix_u32(info.num_readonly_storage_textures);
    h.mix_u32(info.num_readonly_storage_buffers);
    h.mix_u32(info.num_readwrite_storage_textures);
    h.mix_u32(info.num_readwrite_storage_buffers);
    h.mix_u32(info.num_uniform_buffers);
    h.mix_u32(info.threadcount_x);
    h.mix_u32(info.threadcount_y);
    h.mix_u32(info.threadcount_z);
    h.mix_u32(info.props);

    out.hash = h.finish();
    out.device_tag = dev_u64;
    out.aux_size = static_cast<uint32_t>(info.code_size);
    return true;
}

// ============================================================================
// DXIL PSV0 Compute Resource Binding Validator (Pre-Warm Safety Guard)
// ============================================================================

inline uint32_t dxil_read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

/* Parse the DXBC/DXIL PSV0 chunk and verify exact compute resource counts match
 * `(expected_ro_buf, expected_rw_buf, expected_ubuf)` with zero samplers or textures.
 * Fails closed if the container is malformed or modified with extra bindings. */
inline bool verify_dxil_compute_psv0(
    const uint8_t* data,
    size_t size,
    uint32_t expected_ro_buf,
    uint32_t expected_rw_buf,
    uint32_t expected_ubuf
) {
    if (!data || size < 32u)
        return false;
    if (data[0] != 'D' || data[1] != 'X' || data[2] != 'B' || data[3] != 'C')
        return false;
    const uint32_t part_count = dxil_read_le32(data + 28u);
    if (part_count == 0u || part_count > 64u)
        return false;
    if (32u + static_cast<size_t>(part_count) * 4u > size)
        return false;

    for (uint32_t i = 0; i < part_count; ++i) {
        const uint32_t part_off = dxil_read_le32(data + 32u + i * 4u);
        if (part_off > size || size - part_off < 8u)
            return false;
        const uint32_t part_sz = dxil_read_le32(data + part_off + 4u);
        if (part_sz > size - part_off - 8u)
            return false;
        if (data[part_off] != 'P' || data[part_off + 1] != 'S'
            || data[part_off + 2] != 'V' || data[part_off + 3] != '0')
            continue;

        const uint8_t* base = data + part_off + 8u;
        size_t pos = 0u;
        if (pos + 4u > part_sz)
            return false;
        const uint32_t info_sz = dxil_read_le32(base + pos);
        pos += 4u;
        if (info_sz > part_sz - pos)
            return false;
        pos += info_sz;
        if (pos + 4u > part_sz)
            return false;
        const uint32_t res_count = dxil_read_le32(base + pos);
        pos += 4u;

        uint32_t ro_buf = 0u;
        uint32_t rw_buf = 0u;
        uint32_t ubuf = 0u;
        if (res_count > 0u) {
            if (pos + 4u > part_sz)
                return false;
            const uint32_t res_sz = dxil_read_le32(base + pos);
            pos += 4u;
            if (res_sz < 16u || res_count > 256u)
                return false;
            if (static_cast<size_t>(res_count) * res_sz > part_sz - pos)
                return false;
            for (uint32_t r = 0; r < res_count; ++r) {
                const uint8_t* e = base + pos + static_cast<size_t>(r) * res_sz;
                const uint32_t rt = dxil_read_le32(e + 0u);
                const uint32_t sp = dxil_read_le32(e + 4u);
                const uint32_t lo = dxil_read_le32(e + 8u);
                const uint32_t hi = dxil_read_le32(e + 12u);
                if (hi == 0xFFFFFFFFu || hi < lo || hi >= 64u)
                    return false;
                const uint32_t cnt = hi + 1u;
                if (rt == 2u && sp == 2u) {
                    if (cnt > ubuf) ubuf = cnt;
                } else if ((rt == 4u || rt == 5u) && sp == 0u) {
                    if (cnt > ro_buf) ro_buf = cnt;
                } else if ((rt == 7u || rt == 8u || rt == 9u) && sp == 1u) {
                    if (cnt > rw_buf) rw_buf = cnt;
                } else {
                    return false; // Unexpected sampler/texture/space binding
                }
            }
        }
        return ro_buf == expected_ro_buf && rw_buf == expected_rw_buf && ubuf == expected_ubuf;
    }
    return false;
}

// ============================================================================
// Open-Addressed Shader Handle Table (Zero Allocation, Backward-Shift Delete)
// ============================================================================

template <size_t Cap>
struct ShaderHandleTable {
    static_assert((Cap & (Cap - 1u)) == 0u, "ShaderHandleTable Cap must be power of two");

    struct Slot {
        void* handle;
        void* device;
        ShaderKey key;
        uint8_t occupied;
    };

    Slot slots[Cap]{};
    size_t count = 0u;

    static inline size_t hash_ptr(void* p) {
        uint64_t x = reinterpret_cast<uintptr_t>(p);
        x ^= x >> 33;
        x *= 0xFF51AFD7ED558CCDull;
        x ^= x >> 33;
        return static_cast<size_t>(x) & (Cap - 1u);
    }

    void clear() {
        for (size_t i = 0; i < Cap; ++i) {
            slots[i].occupied = 0u;
            slots[i].handle = nullptr;
            slots[i].device = nullptr;
        }
        count = 0u;
    }

    bool insert(void* handle, void* device, const ShaderKey& key) {
        if (!handle || !device)
            return false;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            auto& s = slots[idx];
            if (!s.occupied) {
                if (count + 1u >= Cap)
                    return false;
                s.handle = handle;
                s.device = device;
                s.key = key;
                s.occupied = 1u;
                ++count;
                return true;
            }
            if (s.handle == handle) {
                s.device = device;
                s.key = key;
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    bool lookup(void* handle, void* device, ShaderKey& out_key) const {
        if (!handle || !device)
            return false;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            const auto& s = slots[idx];
            if (!s.occupied)
                return false;
            if (s.handle == handle && s.device == device) {
                out_key = s.key;
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    void remove_at(size_t hole) {
        slots[hole].occupied = 0u;
        slots[hole].handle = nullptr;
        slots[hole].device = nullptr;
        --count;
        size_t cur = (hole + 1u) & (Cap - 1u);
        while (slots[cur].occupied) {
            const size_t natural = hash_ptr(slots[cur].handle);
            // Move entry back if hole lies cyclically between natural and cur.
            const bool need_move = (cur > hole)
                ? (natural <= hole || natural > cur)
                : (natural <= hole && natural > cur);
            if (need_move) {
                slots[hole] = slots[cur];
                slots[cur].occupied = 0u;
                slots[cur].handle = nullptr;
                slots[cur].device = nullptr;
                hole = cur;
            }
            cur = (cur + 1u) & (Cap - 1u);
        }
    }

    bool remove(void* handle) {
        if (!handle)
            return false;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            if (!slots[idx].occupied)
                return false;
            if (slots[idx].handle == handle) {
                remove_at(idx);
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    void remove_device(void* device) {
        if (!device)
            return;
        size_t i = 0u;
        while (i < Cap) {
            if (slots[i].occupied && slots[i].device == device)
                remove_at(i);
            else
                ++i;
        }
    }
};

// ============================================================================
// Bounded LRU Pipeline Cache with Checkout/Checkin + In-Flight Pre-Warm Slots
// ============================================================================

constexpr size_t kGraphicsCacheCap = 256u;
constexpr size_t kComputeCacheCap = 128u;
constexpr size_t kInvalidCacheSlot = ~size_t{0};

enum class CacheEntryState : uint8_t {
    Empty = 0u,
    Compiling = 1u,
    Parked = 2u,
    CheckedOut = 3u,
};

enum class CacheLookupAction : uint8_t {
    Hit = 0u,
    WaitOnCompiling = 1u,
    Miss = 2u,
};

struct PipelineCacheStats {
    uint32_t hits;
    uint32_t prewarm_hits;
    uint32_t misses;
    uint32_t parks;
    uint32_t evictions;
    uint32_t prewarm_started;
    uint32_t prewarm_completed;
    uint32_t destroyed_released;
};

template <size_t Cap>
struct PipelineCache {
    struct Entry {
        PipelineKey key;
        void* device;
        void* handle;
        uint64_t lru_tick;
        CacheEntryState state;
        uint8_t from_prewarm;
        uint8_t failed;
        uint8_t pad;
        uint32_t waiters;
    };

    Entry entries[Cap]{};
    uint64_t lru_clock = 0u;
    void* destroying_device = nullptr;
    PipelineCacheStats stats{};

    void reset() {
        for (size_t i = 0; i < Cap; ++i) {
            entries[i] = Entry{};
        }
        lru_clock = 0u;
        destroying_device = nullptr;
        stats = PipelineCacheStats{};
    }

    /* Step 1 of SDL_CreateGPU*Pipeline (call while holding lock):
     *   - Hit: transitions a matching Parked entry -> CheckedOut and returns handle.
     *   - WaitOnCompiling: matching pre-warm compile is in progress at `out_slot`.
     *     Caller increments `entries[out_slot].waiters`, waits on CV while
     *     `entries[out_slot].state == Compiling`, decrements `waiters`, and retries.
     *   - Miss: caller unlocks and compiles a fresh pipeline. */
    CacheLookupAction lookup_for_checkout(
        void* device,
        const PipelineKey& key,
        size_t& out_slot,
        void*& out_handle
    ) {
        out_slot = kInvalidCacheSlot;
        out_handle = nullptr;
        if (!device || destroying_device == device)
            return CacheLookupAction::Miss;

        size_t compiling_slot = kInvalidCacheSlot;
        for (size_t i = 0; i < Cap; ++i) {
            auto& e = entries[i];
            if (e.state == CacheEntryState::Empty || e.device != device || e.key != key)
                continue;
            if (e.state == CacheEntryState::Parked && e.handle != nullptr) {
                e.state = CacheEntryState::CheckedOut;
                e.lru_tick = ++lru_clock;
                ++stats.hits;
                if (e.from_prewarm) {
                    ++stats.prewarm_hits;
                    e.from_prewarm = 0u;
                }
                out_slot = i;
                out_handle = e.handle;
                return CacheLookupAction::Hit;
            }
            if (e.state == CacheEntryState::Compiling && compiling_slot == kInvalidCacheSlot)
                compiling_slot = i;
        }
        if (compiling_slot != kInvalidCacheSlot) {
            out_slot = compiling_slot;
            return CacheLookupAction::WaitOnCompiling;
        }
        ++stats.misses;
        return CacheLookupAction::Miss;
    }

    /* Step 2 of SDL_CreateGPU*Pipeline on Miss (call while holding lock):
     * Records a newly compiled `handle` as CheckedOut. If the cache is full, evicts
     * the least-recently-used Parked entry (with waiters == 0) into `out_evicted_*`
     * so the caller can release it OUTSIDE the lock. Returns false if `device` is
     * destroying or all Cap entries are currently CheckedOut/Compiling. */
    bool insert_checked_out(
        void* device,
        const PipelineKey& key,
        void* handle,
        void*& out_evicted_device,
        void*& out_evicted_handle
    ) {
        out_evicted_device = nullptr;
        out_evicted_handle = nullptr;
        if (!device || !handle || destroying_device == device)
            return false;

        size_t free_slot = kInvalidCacheSlot;
        size_t lru_slot = kInvalidCacheSlot;
        uint64_t lru_best = ~uint64_t{0};

        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.state == CacheEntryState::Empty && e.waiters == 0u) {
                free_slot = i;
                break;
            }
            if (e.state == CacheEntryState::Parked && e.waiters == 0u && e.lru_tick < lru_best) {
                lru_best = e.lru_tick;
                lru_slot = i;
            }
        }

        size_t dst = free_slot;
        if (dst == kInvalidCacheSlot) {
            if (lru_slot == kInvalidCacheSlot)
                return false; // Fully saturated with live/in-flight handles -> leave untracked
            out_evicted_device = entries[lru_slot].device;
            out_evicted_handle = entries[lru_slot].handle;
            ++stats.evictions;
            dst = lru_slot;
        }

        auto& e = entries[dst];
        e.key = key;
        e.device = device;
        e.handle = handle;
        e.lru_tick = ++lru_clock;
        e.state = CacheEntryState::CheckedOut;
        e.from_prewarm = 0u;
        e.failed = 0u;
        return true;
    }

    /* SDL_ReleaseGPU*Pipeline handler (call while holding lock):
     * Returns true if `handle` was parked in cache (caller MUST NOT release it yet).
     * Returns false if `handle` was untracked or device is destroying (caller MUST
     * forward immediately to orig_release_*_pipeline). */
    bool release_handle(void* device, void* handle) {
        if (!device || !handle)
            return false;
        for (size_t i = 0; i < Cap; ++i) {
            auto& e = entries[i];
            if (e.state == CacheEntryState::CheckedOut && e.device == device && e.handle == handle) {
                if (destroying_device == device) {
                    e.handle = nullptr;
                    e.device = nullptr;
                    e.state = CacheEntryState::Empty;
                    return false;
                }
                e.state = CacheEntryState::Parked;
                e.lru_tick = ++lru_clock;
                ++stats.parks;
                return true;
            }
        }
        return false;
    }

    /* Pre-warm worker reservation (call while holding lock):
     * Returns a reserved Compiling slot, or kInvalidCacheSlot if the key is already
     * present (Compiling/Parked/CheckedOut), device is destroying, or no free slot. */
    size_t begin_prewarm(void* device, const PipelineKey& key) {
        if (!device || destroying_device == device)
            return kInvalidCacheSlot;
        size_t free_slot = kInvalidCacheSlot;
        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.state == CacheEntryState::Empty) {
                if (e.waiters == 0u && free_slot == kInvalidCacheSlot)
                    free_slot = i;
                continue;
            }
            if (e.device == device && e.key == key)
                return kInvalidCacheSlot; // Already compiling, parked, or checked out!
        }
        if (free_slot == kInvalidCacheSlot)
            return kInvalidCacheSlot;
        auto& e = entries[free_slot];
        e.key = key;
        e.device = device;
        e.handle = nullptr;
        e.lru_tick = ++lru_clock;
        e.state = CacheEntryState::Compiling;
        e.from_prewarm = 1u;
        e.failed = 0u;
        ++stats.prewarm_started;
        return free_slot;
    }

    /* Pre-warm worker completion (call while holding lock):
     * Parks compiled `handle` for instant checkout (returns true -> caller keeps it
     * alive and wakes waiters). Returns false if `handle == nullptr` or `device` is
     * destroying (clears slot, caller wakes waiters and releases `handle` if non-null). */
    bool finish_prewarm(size_t slot, void* device, void* handle) {
        if (slot >= Cap)
            return false;
        auto& e = entries[slot];
        if (e.state != CacheEntryState::Compiling || e.device != device)
            return false;
        if (handle != nullptr && destroying_device != device) {
            e.handle = handle;
            e.lru_tick = ++lru_clock;
            e.state = CacheEntryState::Parked;
            e.from_prewarm = 1u;
            e.failed = 0u;
            ++stats.prewarm_completed;
            return true;
        }
        e.handle = nullptr;
        e.device = nullptr;
        e.state = CacheEntryState::Empty;
        e.from_prewarm = 0u;
        e.failed = 1u;
        return false;
    }

    void begin_destroy_device(void* device) {
        if (device)
            destroying_device = device;
    }

    /* Drain all cached pipeline handles belonging to `device` AFTER all pre-warm
     * workers have joined. Returns number of handles written to `out_handles`. */
    size_t drain_device(void* device, void** out_handles, size_t max_handles) {
        size_t n = 0u;
        for (size_t i = 0; i < Cap; ++i) {
            auto& e = entries[i];
            if (e.state != CacheEntryState::Empty && e.device == device) {
                if (e.handle != nullptr && out_handles && n < max_handles)
                    out_handles[n++] = e.handle;
                e.handle = nullptr;
                e.device = nullptr;
                e.state = CacheEntryState::Empty;
                e.from_prewarm = 0u;
                e.failed = 0u;
            }
        }
        if (destroying_device == device)
            destroying_device = nullptr;
        stats.destroyed_released += static_cast<uint32_t>(n);
        return n;
    }

    size_t count_state(CacheEntryState st) const {
        size_t n = 0u;
        for (size_t i = 0; i < Cap; ++i) {
            if (entries[i].state == st)
                ++n;
        }
        return n;
    }
};

// ============================================================================
// Top Slowest Stock Compute Shaders for Layer B Parallel Pre-Warm
// ============================================================================

struct ComputePrewarmSpec {
    const char* name;
    uint32_t ro_buf;
    uint32_t rw_buf;
    uint32_t ubuf;
    uint32_t tx;
    uint32_t ty;
    uint32_t tz;
};

// Ordered slowest-first (verified against both dirttown.exe build 27184849/27140130
// call sites AND each DXIL's PSV0 resource binding table).
// Top 10 alone account for 17.29 s / 20.64 s (83.8%) of stock cold compute compile!
constexpr ComputePrewarmSpec kComputePrewarmSpecs[] = {
    {"g_solve_sheet",    8u, 8u, 1u, 256u,  1u, 1u},
    {"g_velocity_sheet", 8u, 8u, 1u, 256u,  1u, 1u},
    {"g_build_sheet",    8u, 8u, 1u, 256u,  1u, 1u},
    {"g_solve",          8u, 7u, 1u, 256u,  1u, 1u},
    {"g_velocity",       8u, 7u, 1u, 256u,  1u, 1u},
    {"water_lay",        7u, 8u, 1u,  64u,  1u, 1u},
    {"water_derive",     4u, 6u, 1u,  64u,  1u, 1u},
    {"flow_out",         8u, 8u, 1u,  32u, 32u, 1u},
    {"g_build",          8u, 7u, 1u, 256u,  1u, 1u},
    {"water_apply_t",    5u, 4u, 1u,  64u,  1u, 1u},
    {"flow_apply",       7u, 6u, 1u,  32u, 32u, 1u},
    {"water_out",        8u, 7u, 1u,  64u,  1u, 1u},
    {"flow_apply_sheet", 6u, 4u, 1u,  32u, 32u, 1u},
    {"water_apply",      7u, 6u, 1u,  64u,  1u, 1u},
    {"water_count_t",    5u, 3u, 1u,  64u,  1u, 1u},
};
constexpr size_t kComputePrewarmCount = sizeof(kComputePrewarmSpecs) / sizeof(kComputePrewarmSpecs[0]);

inline uint32_t choose_prewarm_worker_count(uint32_t logical_cpus) {
    if (logical_cpus <= 1u)
        return 0u;
    uint32_t n = logical_cpus - 1u;
    if (n > 4u)
        n = 4u;
    return n;
}

} // namespace dt_core_opt
