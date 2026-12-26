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
 *       strictly distinct opaque tokens (&entries[slot]) so outer mods'
 *       non-refcounted HandleSlotMaps (materials/heavy-shaders/vehicle-opt)
 *       never alias or prematurely remove an active pipeline, while released
 *       pipelines park in a bounded LRU cache (256 graphics + 128 compute) for
 *       <5 us reuse across Main Menu -> Site transitions and live reloads.
 *     - Fail-closed on unknown shader handles, malformed DXIL, or non-zero props.
 *
 *   Layer B — Speculative Cold Compute PSO Pre-Warm (Top 15 Slowest Stock):
 *     - Starts on SDL_CreateGPUDevice (verified direct3d12 + DXIL) so the
 *       shared worker pool pre-compiles the top 15 slowest stock compute PSOs
 *       during audio initialization directly into Layer A's Parked cache.
 *     - Exact DXIL PSV0 resource-binding validator ensures pre-warm skips any
 *       shader modified on disk with incompatible resource counts.
 *
 *   Layer C — Parallel Async Graphics & Compute PSO Compilation:
 *     - Deep-copies SDL_GPUGraphicsPipelineCreateInfo (in-place fixed arrays,
 *       zero heap allocs) and pins (vs, fs) in ShaderHandleTable so immediate
 *       SDL_ReleaseGPUShader never frees shaders before compilation finishes.
 *     - Deep-copies SDL_GPUComputePipelineCreateInfo bytecode + entrypoint.
 *     - Dispatches all eligible D3D12 DXIL graphics and compute PSOs onto the
 *       unified multi-threaded worker pool using Longest-Processing-Time-First
 *       (LPT) scheduling (largest shader bytecode first), returning opaque
 *       future tokens immediately so the main thread never stalls sequentially.
 *     - SDL_BindGPU*Pipeline resolves tokens via a lock-free 2-instruction fast
 *       path (range check + atomic acquire load of real_handle), falling back
 *       to on-demand work-stealing (Queued -> compile immediately on caller) or
 *       CV wait (Compiling) only if a pipeline is bound before completion.
 *     - SDL_ReleaseGPU*Pipeline is non-blocking even while Queued/Compiling,
 *       keeping background compilation running straight into Layer A's cache.
 *     - Cold graphics cache misses compile synchronously on the caller thread by
 *       default on both Windows and Wine/Proton (ComputeOnly mode), keeping
 *       Layer A graphics+compute caching, Layer B compute pre-warm, and Layer C
 *       async compute active while gating unproven cold async graphics workers
 *       behind explicit opt-in (`DT_SHADER_ASYNC_PSO=on`).
 *       Every shader/pipeline release runs on the caller thread.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_core_opt {

enum class ShaderAsyncMode : uint8_t {
    Disabled,
    ComputeOnly,
    GraphicsAndCompute,
};

inline bool cstr_eq_ci(const char* a, const char* b) {
    if (!a || !b)
        return false;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb)
            return false;
    }
    return *a == *b;
}

inline bool shader_option_disabled(const char* value) {
    return cstr_eq_ci(value, "off") || cstr_eq_ci(value, "0")
        || cstr_eq_ci(value, "false") || cstr_eq_ci(value, "no");
}

inline ShaderAsyncMode choose_shader_async_mode(bool is_wine, const char* value) {
    (void)is_wine;
    if (shader_option_disabled(value))
        return ShaderAsyncMode::Disabled;
    if (cstr_eq_ci(value, "on") || cstr_eq_ci(value, "1")
        || cstr_eq_ci(value, "true") || cstr_eq_ci(value, "yes")
        || cstr_eq_ci(value, "gfx") || cstr_eq_ci(value, "all"))
        return ShaderAsyncMode::GraphicsAndCompute;
    // Cold async graphics PSO creation hits SDL3/D3D12 format checks, root-signature
    // serialization, and error reporting concurrently without live cold-cache GPU
    // proof; default safely to ComputeOnly on both native Windows and Wine/Proton.
    return ShaderAsyncMode::ComputeOnly;
}

// ============================================================================
// Verified SDL3 GPU Struct Layouts (Win64 ABI, verified against D3D12 backend)
// ============================================================================

constexpr uint32_t kSdlShaderFmtDxil = 1u << 3; // SDL_GPU_SHADERFORMAT_DXIL = 8
constexpr uint32_t kSdlShaderStageVertex = 0u;
constexpr uint32_t kSdlShaderStageFragment = 1u;

constexpr uint32_t kMaxPipelineVbs = 32u;
constexpr uint32_t kMaxPipelineAttrs = 64u;
// SDL3's D3D12_CreateGraphicsPipeline uses 16 vertex_buffer_pitches slots and a
// 32-element D3D12_INPUT_ELEMENT_DESC stack buffer; async graphics dispatch must
// stay strictly within those verified D3D12 bounds and fail closed otherwise.
constexpr uint32_t kMaxAsyncPipelineVbs = 16u;
constexpr uint32_t kMaxAsyncPipelineAttrs = 32u;
constexpr uint32_t kMaxPipelineColorTargets = 8u;
constexpr size_t kMaxComputeEntrypointLen = 128u;

inline bool compute_entrypoint_fits(const char* entrypoint) {
    if (!entrypoint || entrypoint[0] == '\0')
        return false;
    for (size_t i = 0u; i < kMaxComputeEntrypointLen; ++i) {
        if (entrypoint[i] == '\0')
            return true;
    }
    return false;
}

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

// ============================================================================
// DXIL Container Helpers (PSV0 Compute Validator & ISG1 Vertex Input Mask)
// ============================================================================

inline uint32_t dxil_read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline bool dxil_cstr_eq_ci_bounded(const uint8_t* ptr, size_t max_len, const char* target) {
    if (!ptr || !target)
        return false;
    size_t i = 0u;
    while (target[i]) {
        if (i >= max_len || ptr[i] == 0u)
            return false;
        char ca = static_cast<char>(ptr[i]);
        char cb = target[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb)
            return false;
        ++i;
    }
    return i < max_len && ptr[i] == 0u;
}

constexpr uint32_t kInvalidTexcoordMask = 0xFFFFFFFFu;

/* Parse the DXBC/DXIL ISG1/ISGN input signature chunk for a vertex shader.
 * Produces the bitmask of required TEXCOORD0..31 vertex attribute locations
 * (ignoring system values such as SV_VertexID / SV_InstanceID).
 * Returns false on malformed DXBC or unexpected non-TEXCOORD non-SV semantics
 * so async dispatch fails closed to synchronous pipeline creation. */
inline bool parse_dxil_vs_texcoord_mask(const uint8_t* data, size_t size, uint32_t& out_mask) {
    out_mask = kInvalidTexcoordMask;
    if (!data || size < 32u)
        return false;
    if (data[0] != 'D' || data[1] != 'X' || data[2] != 'B' || data[3] != 'C')
        return false;
    const uint32_t part_count = dxil_read_le32(data + 28u);
    if (part_count == 0u || part_count > 64u)
        return false;
    if (32u + static_cast<size_t>(part_count) * 4u > size)
        return false;

    for (uint32_t i = 0u; i < part_count; ++i) {
        const uint32_t part_off = dxil_read_le32(data + 32u + static_cast<size_t>(i) * 4u);
        if (part_off > size || size - part_off < 8u)
            return false;
        const uint32_t part_sz = dxil_read_le32(data + part_off + 4u);
        if (part_sz > size - part_off - 8u)
            return false;
        const bool is_isg1 = data[part_off] == 'I' && data[part_off + 1] == 'S'
                          && data[part_off + 2] == 'G' && data[part_off + 3] == '1';
        const bool is_isgn = data[part_off] == 'I' && data[part_off + 1] == 'S'
                          && data[part_off + 2] == 'G' && data[part_off + 3] == 'N';
        if (!is_isg1 && !is_isgn)
            continue;

        const uint8_t* base = data + part_off + 8u;
        if (part_sz < 8u)
            return false;
        const uint32_t elem_count = dxil_read_le32(base + 0u);
        if (elem_count > 64u)
            return false;
        const size_t stride = is_isg1 ? 32u : 24u;
        if (8u + static_cast<size_t>(elem_count) * stride > part_sz)
            return false;

        uint32_t mask = 0u;
        for (uint32_t e = 0u; e < elem_count; ++e) {
            const uint8_t* elem = base + 8u + static_cast<size_t>(e) * stride;
            const uint32_t name_off = dxil_read_le32(elem + (is_isg1 ? 4u : 0u));
            const uint32_t sem_idx = dxil_read_le32(elem + (is_isg1 ? 8u : 4u));
            const uint32_t sys_val = dxil_read_le32(elem + (is_isg1 ? 12u : 8u));
            if (name_off >= part_sz)
                return false;
            const uint8_t* sptr = base + name_off;
            const size_t smax = part_sz - name_off;
            if (sys_val != 0u
                || dxil_cstr_eq_ci_bounded(sptr, smax, "SV_VertexID")
                || dxil_cstr_eq_ci_bounded(sptr, smax, "SV_InstanceID")) {
                continue;
            }
            if (dxil_cstr_eq_ci_bounded(sptr, smax, "TEXCOORD") && sem_idx < 31u) {
                mask |= (1u << sem_idx);
            } else {
                return false;
            }
        }
        out_mask = mask;
        return true;
    }
    return false;
}

/* Verify that every TEXCOORD location required by the vertex shader is declared
 * in `vi` and binds cleanly within SDL3 D3D12's verified input-layout bounds
 * (<= 16 VBs, <= 32 attributes, unique vb.slot < 16, direct buffer_slot match).
 * Fails closed on any mismatch so outer-mod fallback retries or unusual layouts
 * run synchronously on the caller thread. */
inline bool vs_inputs_satisfied(uint32_t required_mask, const SdlGpuVertexInputState& vi) {
    if (required_mask == kInvalidTexcoordMask)
        return false;
    if (vi.num_vertex_buffers > kMaxAsyncPipelineVbs || vi.num_vertex_attributes > kMaxAsyncPipelineAttrs)
        return false;
    if (vi.num_vertex_buffers > 0u && !vi.vertex_buffer_descriptions)
        return false;
    if (vi.num_vertex_attributes > 0u && !vi.vertex_attributes)
        return false;

    uint32_t seen_vb_slots = 0u;
    for (uint32_t b = 0u; b < vi.num_vertex_buffers; ++b) {
        const uint32_t s = vi.vertex_buffer_descriptions[b].slot;
        if (s >= kMaxAsyncPipelineVbs)
            return false;
        const uint32_t bit = 1u << s;
        if ((seen_vb_slots & bit) != 0u)
            return false;
        seen_vb_slots |= bit;
    }

    uint32_t provided = 0u;
    for (uint32_t i = 0u; i < vi.num_vertex_attributes; ++i) {
        const auto& va = vi.vertex_attributes[i];
        if (va.buffer_slot >= vi.num_vertex_buffers
            || vi.vertex_buffer_descriptions[va.buffer_slot].slot != va.buffer_slot)
            return false;
        if (va.location < 31u)
            provided |= (1u << va.location);
    }
    return (required_mask & ~provided) == 0u;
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
// Exact Deep Hashing of Shader, Graphics PSO & Compute PSO CreateInfo
// ============================================================================

struct ShaderKey {
    Hash128 hash;
    uint32_t code_size;
    uint32_t format;
    uint32_t stage;
    uint32_t num_samplers;
    uint32_t num_storage_textures;
    uint32_t num_storage_buffers;
    uint32_t num_uniform_buffers;
    uint32_t vs_texcoord_mask; // Valid bitmask for DXIL VS; kInvalidTexcoordMask if unknown/malformed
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
    out.vs_texcoord_mask = kInvalidTexcoordMask;
    if (info.stage == kSdlShaderStageVertex && info.format == kSdlShaderFmtDxil) {
        uint32_t mask = kInvalidTexcoordMask;
        if (parse_dxil_vs_texcoord_mask(info.code, info.code_size, mask))
            out.vs_texcoord_mask = mask;
    }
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
    if (vi.num_vertex_buffers > kMaxPipelineVbs || vi.num_vertex_attributes > kMaxPipelineAttrs)
        return false;
    if (vi.num_vertex_buffers > 0u && !vi.vertex_buffer_descriptions)
        return false;
    if (vi.num_vertex_attributes > 0u && !vi.vertex_attributes)
        return false;
    const auto& ti = info.target_info;
    if (ti.num_color_targets > kMaxPipelineColorTargets)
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
// Open-Addressed Shader Handle Table with Deferred-Release Reference Counting
// ============================================================================

template <size_t Cap>
struct ShaderHandleTable {
    static_assert((Cap & (Cap - 1u)) == 0u, "ShaderHandleTable Cap must be power of two");

    struct Slot {
        void* handle;
        void* device;
        ShaderKey key;
        uint32_t pending_refs;
        uint8_t occupied;
        uint8_t release_deferred;
        uint8_t pad[2];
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
            slots[i] = Slot{};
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
                s.pending_refs = 0u;
                s.occupied = 1u;
                s.release_deferred = 0u;
                ++count;
                return true;
            }
            if (s.handle == handle) {
                if (s.pending_refs > 0u)
                    return false; // Refuse to overwrite a shader still pinned by an async job.
                s.device = device;
                s.key = key;
                s.release_deferred = 0u;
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
            if (s.handle == handle && s.device == device && !s.release_deferred) {
                out_key = s.key;
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    /* Atomically (under shader lock) look up a live shader and optionally pin
     * it so SDL_ReleaseGPUShader defers freeing it until async PSO compile ends. */
    bool lookup_and_pin(void* handle, void* device, ShaderKey& out_key, bool pin) {
        if (!handle || !device)
            return false;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            auto& s = slots[idx];
            if (!s.occupied)
                return false;
            if (s.handle == handle && s.device == device && !s.release_deferred) {
                out_key = s.key;
                if (pin)
                    ++s.pending_refs;
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    void remove_at(size_t hole) {
        slots[hole] = Slot{};
        --count;
        size_t cur = (hole + 1u) & (Cap - 1u);
        while (slots[cur].occupied) {
            const size_t natural = hash_ptr(slots[cur].handle);
            const bool need_move = (cur > hole)
                ? (natural <= hole || natural > cur)
                : (natural <= hole && natural > cur);
            if (need_move) {
                slots[hole] = slots[cur];
                slots[cur] = Slot{};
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

    /* Called from SDL_ReleaseGPUShader(device, handle).
     * Returns true if caller should invoke orig_release_shader immediately
     * (either untracked or pending_refs == 0), or false if deferred until
     * in-flight async PSO compiles unpin this shader. */
    bool request_release(void* handle, void* device) {
        if (!handle)
            return true;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            auto& s = slots[idx];
            if (!s.occupied)
                return true;
            if (s.handle == handle && (!device || s.device == device)) {
                if (s.pending_refs > 0u) {
                    s.release_deferred = 1u;
                    return false;
                }
                remove_at(idx);
                return true;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return true;
    }

    /* Release one async-job pin on `handle`. Returns true if this was the last
     * pin on a deferred-release shader (slot has been removed and caller must
     * schedule/invoke orig_release_shader(device, handle)). */
    bool unpin_and_check_release(void* handle, void* device) {
        if (!handle)
            return false;
        size_t idx = hash_ptr(handle);
        for (size_t probe = 0; probe < Cap; ++probe) {
            auto& s = slots[idx];
            if (!s.occupied)
                return false;
            if (s.handle == handle && (!device || s.device == device)) {
                if (s.pending_refs > 0u)
                    --s.pending_refs;
                if (s.pending_refs == 0u && s.release_deferred) {
                    remove_at(idx);
                    return true;
                }
                return false;
            }
            idx = (idx + 1u) & (Cap - 1u);
        }
        return false;
    }

    /* Remove all tracked shaders for `device` (called at SDL_DestroyGPUDevice
     * AFTER workers join). Appends any still-deferred handles into `out_deferred`
     * so caller releases them before destroying the device. */
    size_t remove_device(void* device, void** out_deferred = nullptr, size_t max_deferred = 0u) {
        if (!device)
            return 0u;
        size_t n_def = 0u;
        size_t i = 0u;
        while (i < Cap) {
            if (slots[i].occupied && slots[i].device == device) {
                if (slots[i].release_deferred && out_deferred && n_def < max_deferred)
                    out_deferred[n_def++] = slots[i].handle;
                remove_at(i);
            } else {
                ++i;
            }
        }
        return n_def;
    }
};

// ============================================================================
// Deep-Copied Async Pipeline Job Payloads (Zero Heap Allocs for Graphics)
// ============================================================================

struct AsyncGfxJob {
    SdlGpuGraphicsPipelineCreateInfo info;
    SdlVertexBufferDesc vbs[kMaxAsyncPipelineVbs];
    SdlVertexAttribute attrs[kMaxAsyncPipelineAttrs];
    SdlGpuColorTargetDesc targets[kMaxPipelineColorTargets];
    void* pinned_vs;
    void* pinned_fs;
    uint8_t pins_held;
    uint8_t pad[7];

    void clear() {
        info = SdlGpuGraphicsPipelineCreateInfo{};
        pinned_vs = nullptr;
        pinned_fs = nullptr;
        pins_held = 0u;
    }

    bool populate_from(const SdlGpuGraphicsPipelineCreateInfo& src, void* vs, void* fs) {
        const auto& vi = src.vertex_input_state;
        const auto& ti = src.target_info;
        if (vi.num_vertex_buffers > kMaxAsyncPipelineVbs
            || vi.num_vertex_attributes > kMaxAsyncPipelineAttrs
            || ti.num_color_targets > kMaxPipelineColorTargets)
            return false;
        if (vi.num_vertex_buffers > 0u && !vi.vertex_buffer_descriptions)
            return false;
        if (vi.num_vertex_attributes > 0u && !vi.vertex_attributes)
            return false;
        if (ti.num_color_targets > 0u && !ti.color_target_descriptions)
            return false;
        for (uint32_t i = 0u; i < vi.num_vertex_buffers; ++i) {
            if (vi.vertex_buffer_descriptions[i].slot >= kMaxAsyncPipelineVbs)
                return false;
        }
        for (uint32_t i = 0u; i < vi.num_vertex_attributes; ++i) {
            const uint32_t bs = vi.vertex_attributes[i].buffer_slot;
            if (bs >= vi.num_vertex_buffers || vi.vertex_buffer_descriptions[bs].slot != bs)
                return false;
        }

        info = src;
        for (uint32_t i = 0u; i < vi.num_vertex_buffers; ++i)
            vbs[i] = vi.vertex_buffer_descriptions[i];
        for (uint32_t i = 0u; i < vi.num_vertex_attributes; ++i)
            attrs[i] = vi.vertex_attributes[i];
        for (uint32_t i = 0u; i < ti.num_color_targets; ++i)
            targets[i] = ti.color_target_descriptions[i];

        info.vertex_input_state.vertex_buffer_descriptions = (vi.num_vertex_buffers > 0u) ? vbs : nullptr;
        info.vertex_input_state.vertex_attributes = (vi.num_vertex_attributes > 0u) ? attrs : nullptr;
        info.target_info.color_target_descriptions = (ti.num_color_targets > 0u) ? targets : nullptr;
        info.vertex_shader = vs;
        info.fragment_shader = fs;
        pinned_vs = vs;
        pinned_fs = fs;
        pins_held = 1u;
        return true;
    }
};

struct AsyncCmpJob {
    SdlGpuComputePipelineCreateInfo info;
    char entrypoint[kMaxComputeEntrypointLen];
    uint8_t* owned_code; // Caller-allocated buffer freed after compile/cancel

    void clear() {
        info = SdlGpuComputePipelineCreateInfo{};
        entrypoint[0] = '\0';
        owned_code = nullptr;
    }

    bool populate_from(const SdlGpuComputePipelineCreateInfo& src, uint8_t* code_copy) {
        if (!code_copy || src.code_size == 0u || !src.entrypoint)
            return false;
        size_t len = 0u;
        while (src.entrypoint[len]) {
            if (len + 1u >= kMaxComputeEntrypointLen)
                return false;
            entrypoint[len] = src.entrypoint[len];
            ++len;
        }
        entrypoint[len] = '\0';
        info = src;
        info.code = code_copy;
        info.entrypoint = entrypoint;
        owned_code = code_copy;
        return true;
    }
};

// ============================================================================
// Unified Layer A/B/C Async + LRU Pipeline Cache
// ============================================================================

constexpr size_t kGraphicsCacheCap = 256u;
constexpr size_t kComputeCacheCap = 128u;
constexpr size_t kInvalidCacheSlot = ~size_t{0};

constexpr uint32_t kPrioPrewarm = 1u;
constexpr uint32_t kPrioDemand = 2u;

enum class CompileState : uint8_t {
    Empty = 0u,
    Queued = 1u,
    Compiling = 2u,
    Ready = 3u,
    Failed = 4u,
};

enum class OwnerState : uint8_t {
    None = 0u,
    Parked = 1u,
    CheckedOut = 2u,
};

enum class ResolveAction : uint8_t {
    Ready = 0u,
    Steal = 1u,
    Wait = 2u,
    Failed = 3u,
};

struct AsyncPipelineCacheStats {
    uint32_t hits;
    uint32_t prewarm_hits;
    uint32_t async_queued;
    uint32_t steals;
    uint32_t bind_waits;
    uint32_t misses;
    uint32_t parks;
    uint32_t evictions;
    uint32_t prewarm_started;
    uint32_t prewarm_completed;
    uint32_t destroyed_released;
};

template <size_t Cap, typename JobPayload>
struct AsyncPipelineCache {
    struct alignas(64) Entry {
        void* real_handle; // Atomic acquire/release published real SDL pipeline
        PipelineKey key;
        void* device;
        uint64_t lru_tick;
        uint64_t group_hash; // Non-zero FS/stage dedup key preventing concurrent duplicate compiles
        uint32_t priority;
        uint32_t weight_bytes;
        uint32_t waiters;
        CompileState compile;
        OwnerState owner;
        uint8_t from_prewarm; // Bit 0: pre-warm origin, Bit 1: counted as pre-warm hit
        uint8_t pad;
        JobPayload job;
    };

    Entry entries[Cap]{};
    uint64_t lru_clock = 0u;
    void* destroying_device = nullptr;
    AsyncPipelineCacheStats stats{};

    void reset() {
        for (size_t i = 0; i < Cap; ++i) {
            __atomic_store_n(&entries[i].real_handle, nullptr, __ATOMIC_RELAXED);
            entries[i].key = PipelineKey{};
            entries[i].device = nullptr;
            entries[i].lru_tick = 0u;
            entries[i].group_hash = 0u;
            entries[i].priority = 0u;
            entries[i].weight_bytes = 0u;
            entries[i].waiters = 0u;
            entries[i].compile = CompileState::Empty;
            entries[i].owner = OwnerState::None;
            entries[i].from_prewarm = 0u;
            entries[i].job.clear();
        }
        lru_clock = 0u;
        destroying_device = nullptr;
        stats = AsyncPipelineCacheStats{};
    }

    inline void* token_for_slot(size_t slot) {
        return static_cast<void*>(&entries[slot]);
    }

    /* Lock-free O(1) range check distinguishing an opaque future token from a
     * raw heap-allocated SDL_GPU*Pipeline* handle. */
    inline bool slot_from_token(const void* tok, size_t& out_slot) const {
        const uintptr_t base = reinterpret_cast<uintptr_t>(&entries[0]);
        const uintptr_t addr = reinterpret_cast<uintptr_t>(tok);
        if (addr < base)
            return false;
        const uintptr_t off = addr - base;
        if (off >= sizeof(entries) || (off % sizeof(Entry)) != 0u)
            return false;
        out_slot = static_cast<size_t>(off / sizeof(Entry));
        return true;
    }

    /* Lock-free hot-path load for SDL_BindGPU*Pipeline. Returns non-null real
     * SDL pipeline handle if already compiled, or nullptr if slow-path resolve
     * is required. */
    inline void* fast_load_real(size_t slot) const {
        return __atomic_load_n(&entries[slot].real_handle, __ATOMIC_ACQUIRE);
    }

    /* Step 1 of SDL_CreateGPU*Pipeline (call while holding g_pipe_lock):
     * Looks for a matching Parked entry (preferring Ready > Compiling > Queued),
     * checks it out (Parked -> CheckedOut), boosts priority to demand, and
     * returns its slot index (or kInvalidCacheSlot on miss). Never aliases an
     * already CheckedOut entry. */
    size_t lookup_parked_for_checkout(void* device, const PipelineKey& key) {
        if (!device || destroying_device == device)
            return kInvalidCacheSlot;

        size_t best_slot = kInvalidCacheSlot;
        int best_rank = -1;
        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.owner != OwnerState::Parked || e.device != device || e.key != key)
                continue;
            int rank = -1;
            if (e.compile == CompileState::Ready
                && __atomic_load_n(&e.real_handle, __ATOMIC_ACQUIRE) != nullptr)
                rank = 3;
            else if (e.compile == CompileState::Compiling)
                rank = 2;
            else if (e.compile == CompileState::Queued)
                rank = 1;
            if (rank > best_rank) {
                best_rank = rank;
                best_slot = i;
                if (rank == 3)
                    break;
            }
        }
        if (best_slot == kInvalidCacheSlot)
            return kInvalidCacheSlot;

        auto& e = entries[best_slot];
        e.owner = OwnerState::CheckedOut;
        e.priority = kPrioDemand;
        e.lru_tick = ++lru_clock;
        ++stats.hits;
        if ((e.from_prewarm & 3u) == 1u) {
            ++stats.prewarm_hits;
            e.from_prewarm |= 2u;
        }
        return best_slot;
    }

    /* Internal helper: find an Empty slot (waiters == 0), reclaim an abandoned
     * Parked+Failed slot (waiters == 0), or evict LRU Parked+Ready slot
     * (waiters == 0). Caller must release out_evicted_handle OUTSIDE lock. */
    size_t acquire_slot_for_insert(void*& out_evicted_device, void*& out_evicted_handle) {
        out_evicted_device = nullptr;
        out_evicted_handle = nullptr;

        size_t free_slot = kInvalidCacheSlot;
        size_t failed_slot = kInvalidCacheSlot;
        size_t lru_slot = kInvalidCacheSlot;
        uint64_t lru_best = ~uint64_t{0};

        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.compile == CompileState::Empty && e.owner == OwnerState::None && e.waiters == 0u) {
                free_slot = i;
                break;
            }
            if (e.owner == OwnerState::Parked && e.compile == CompileState::Failed && e.waiters == 0u) {
                if (failed_slot == kInvalidCacheSlot)
                    failed_slot = i;
                continue;
            }
            if (e.owner == OwnerState::Parked
                && e.compile == CompileState::Ready
                && e.waiters == 0u
                && e.lru_tick < lru_best) {
                lru_best = e.lru_tick;
                lru_slot = i;
            }
        }

        if (free_slot != kInvalidCacheSlot)
            return free_slot;
        if (failed_slot != kInvalidCacheSlot) {
            auto& ev = entries[failed_slot];
            __atomic_store_n(&ev.real_handle, nullptr, __ATOMIC_RELAXED);
            ev.device = nullptr;
            ev.group_hash = 0u;
            ev.compile = CompileState::Empty;
            ev.owner = OwnerState::None;
            ev.from_prewarm = 0u;
            ev.job.clear();
            return failed_slot;
        }
        if (lru_slot == kInvalidCacheSlot)
            return kInvalidCacheSlot;

        auto& ev = entries[lru_slot];
        out_evicted_device = ev.device;
        out_evicted_handle = __atomic_load_n(&ev.real_handle, __ATOMIC_RELAXED);
        __atomic_store_n(&ev.real_handle, nullptr, __ATOMIC_RELAXED);
        ev.device = nullptr;
        ev.group_hash = 0u;
        ev.compile = CompileState::Empty;
        ev.owner = OwnerState::None;
        ev.from_prewarm = 0u;
        ev.job.clear();
        ++stats.evictions;
        return lru_slot;
    }

    /* Reserve a CheckedOut + Queued slot for async worker compilation.
     * Caller populates `entries[slot].job` right after (under lock), then unlocks
     * and wakes worker pool. */
    size_t reserve_async_checked_out(
        void* device,
        const PipelineKey& key,
        uint32_t weight_bytes,
        void*& out_evicted_device,
        void*& out_evicted_handle,
        uint64_t group_hash = 0u
    ) {
        out_evicted_device = nullptr;
        out_evicted_handle = nullptr;
        if (!device || destroying_device == device)
            return kInvalidCacheSlot;

        const size_t dst = acquire_slot_for_insert(out_evicted_device, out_evicted_handle);
        if (dst == kInvalidCacheSlot)
            return kInvalidCacheSlot;

        auto& e = entries[dst];
        __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
        e.key = key;
        e.device = device;
        e.lru_tick = ++lru_clock;
        e.group_hash = group_hash;
        e.priority = kPrioDemand;
        e.weight_bytes = weight_bytes;
        e.compile = CompileState::Queued;
        e.owner = OwnerState::CheckedOut;
        e.from_prewarm = 0u;
        e.job.clear();
        ++stats.misses;
        ++stats.async_queued;
        return dst;
    }

    /* Roll back a slot reserved by reserve_async_checked_out when job payload
     * population fails before the worker pool is notified. */
    void rollback_reserved_async(size_t slot) {
        if (slot >= Cap)
            return;
        auto& e = entries[slot];
        __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
        e.device = nullptr;
        e.group_hash = 0u;
        e.compile = CompileState::Empty;
        e.owner = OwnerState::None;
        e.from_prewarm = 0u;
        e.job.clear();
        if (stats.misses > 0u)
            --stats.misses;
        if (stats.async_queued > 0u)
            --stats.async_queued;
    }

    /* Insert an already-compiled synchronous pipeline as CheckedOut + Ready
     * (used when async is disabled or fallback-sync succeeded). */
    size_t insert_sync_ready_checked_out(
        void* device,
        const PipelineKey& key,
        void* real_handle,
        void*& out_evicted_device,
        void*& out_evicted_handle
    ) {
        out_evicted_device = nullptr;
        out_evicted_handle = nullptr;
        if (!device || !real_handle || destroying_device == device)
            return kInvalidCacheSlot;

        const size_t dst = acquire_slot_for_insert(out_evicted_device, out_evicted_handle);
        if (dst == kInvalidCacheSlot)
            return kInvalidCacheSlot;

        auto& e = entries[dst];
        e.key = key;
        e.device = device;
        e.lru_tick = ++lru_clock;
        e.group_hash = 0u;
        e.priority = kPrioDemand;
        e.weight_bytes = 0u;
        e.compile = CompileState::Ready;
        e.owner = OwnerState::CheckedOut;
        e.from_prewarm = 0u;
        e.job.clear();
        __atomic_store_n(&e.real_handle, real_handle, __ATOMIC_RELEASE);
        ++stats.misses;
        return dst;
    }

    /* Reserve a Parked + Compiling slot for Layer B pre-warm (called by worker
     * immediately before compiling, skipping if key already exists in any state). */
    size_t begin_prewarm(void* device, const PipelineKey& key, uint32_t weight_bytes) {
        if (!device || destroying_device == device)
            return kInvalidCacheSlot;

        size_t free_slot = kInvalidCacheSlot;
        size_t failed_slot = kInvalidCacheSlot;
        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.compile == CompileState::Empty && e.owner == OwnerState::None) {
                if (e.waiters == 0u && free_slot == kInvalidCacheSlot)
                    free_slot = i;
                continue;
            }
            if (e.owner == OwnerState::Parked && e.compile == CompileState::Failed && e.waiters == 0u) {
                if (failed_slot == kInvalidCacheSlot)
                    failed_slot = i;
                continue;
            }
            if (e.device == device && e.key == key && e.compile != CompileState::Failed)
                return kInvalidCacheSlot; // Already queued, compiling, or ready!
        }
        if (free_slot == kInvalidCacheSlot)
            free_slot = failed_slot;
        if (free_slot == kInvalidCacheSlot)
            return kInvalidCacheSlot;

        auto& e = entries[free_slot];
        __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
        e.key = key;
        e.device = device;
        e.lru_tick = ++lru_clock;
        e.group_hash = 0u;
        e.priority = kPrioPrewarm;
        e.weight_bytes = weight_bytes;
        e.compile = CompileState::Compiling;
        e.owner = OwnerState::Parked;
        e.from_prewarm = 1u;
        e.job.clear();
        ++stats.prewarm_started;
        return free_slot;
    }

    bool has_compiling_group(void* device, uint64_t group_hash, size_t skip_slot = kInvalidCacheSlot) const {
        if (!device || group_hash == 0u)
            return false;
        for (size_t i = 0; i < Cap; ++i) {
            if (i == skip_slot)
                continue;
            const auto& e = entries[i];
            if (e.compile == CompileState::Compiling && e.device == device && e.group_hash == group_hash)
                return true;
        }
        return false;
    }

    /* Inspect best Queued entry for LPT scheduling (highest priority, then
     * largest shader weight_bytes, then oldest lru_tick). Skips any queued
     * entry whose non-zero `group_hash` (e.g. fragment shader) is already
     * actively compiling on another worker so identical heavy shaders are never
     * compiled twice in parallel before populating the driver's stage cache. */
    size_t peek_best_queued(uint32_t& out_priority, uint32_t& out_weight) const {
        constexpr size_t kMaxActiveTracked = 16u;
        void* active_dev[kMaxActiveTracked]{};
        uint64_t active_grp[kMaxActiveTracked]{};
        size_t active_n = 0u;
        bool active_overflow = false;
        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.compile == CompileState::Compiling && e.group_hash != 0u && e.device) {
                if (active_n < kMaxActiveTracked) {
                    active_dev[active_n] = e.device;
                    active_grp[active_n] = e.group_hash;
                    ++active_n;
                } else {
                    active_overflow = true;
                }
            }
        }

        size_t best = kInvalidCacheSlot;
        uint32_t best_prio = 0u;
        uint32_t best_weight = 0u;
        uint64_t best_tick = ~uint64_t{0};

        for (size_t i = 0; i < Cap; ++i) {
            const auto& e = entries[i];
            if (e.compile != CompileState::Queued || !e.device || e.device == destroying_device)
                continue;
            if (e.group_hash != 0u && active_n > 0u) {
                bool dup_in_flight = false;
                for (size_t a = 0; a < active_n; ++a) {
                    if (active_dev[a] == e.device && active_grp[a] == e.group_hash) {
                        dup_in_flight = true;
                        break;
                    }
                }
                if (!dup_in_flight && active_overflow)
                    dup_in_flight = has_compiling_group(e.device, e.group_hash, i);
                if (dup_in_flight)
                    continue;
            }
            const bool better = (best == kInvalidCacheSlot)
                || (e.priority > best_prio)
                || (e.priority == best_prio && e.weight_bytes > best_weight)
                || (e.priority == best_prio && e.weight_bytes == best_weight && e.lru_tick < best_tick);
            if (better) {
                best = i;
                best_prio = e.priority;
                best_weight = e.weight_bytes;
                best_tick = e.lru_tick;
            }
        }
        out_priority = best_prio;
        out_weight = best_weight;
        return best;
    }

    bool claim_queued(size_t slot) {
        if (slot >= Cap)
            return false;
        auto& e = entries[slot];
        if (e.compile != CompileState::Queued || !e.device || e.device == destroying_device)
            return false;
        e.compile = CompileState::Compiling;
        return true;
    }

    /* Slow-path bind resolution (call while holding g_pipe_lock).
     * - Ready: returns real_handle immediately.
     * - Queued (distinct group_hash): transitions Queued -> Compiling so caller
     *   steals & compiles it directly.
     * - Queued (sibling with same group_hash is Compiling) or Compiling: returns
     *   Wait so caller sleeps on CV until the in-flight compile completes (avoids
     *   duplicate heavy shader compilation on the main thread!).
     * - Failed/Empty/destroying: returns Failed (bind is safely skipped). */
    ResolveAction begin_resolve(size_t slot, void*& out_real) {
        out_real = nullptr;
        if (slot >= Cap)
            return ResolveAction::Failed;
        auto& e = entries[slot];
        if (e.compile == CompileState::Ready) {
            out_real = __atomic_load_n(&e.real_handle, __ATOMIC_ACQUIRE);
            return out_real ? ResolveAction::Ready : ResolveAction::Failed;
        }
        if (e.compile == CompileState::Queued) {
            if (!e.device || e.device == destroying_device)
                return ResolveAction::Failed;
            if (has_compiling_group(e.device, e.group_hash, slot)) {
                ++stats.bind_waits;
                return ResolveAction::Wait;
            }
            e.compile = CompileState::Compiling;
            ++stats.steals;
            return ResolveAction::Steal;
        }
        if (e.compile == CompileState::Compiling) {
            ++stats.bind_waits;
            return ResolveAction::Wait;
        }
        return ResolveAction::Failed;
    }

    /* Complete an in-flight compile (worker, pre-warm, or main-thread steal).
     * Always retains non-null `real_handle` inside the slot (even if device is
     * destroying, so main-thread drain_device frees every handle on the main
     * thread!). Caller MUST WakeAllConditionVariable afterward. */
    void finish_compile(size_t slot, void* device, void* real_handle) {
        if (slot >= Cap)
            return;
        auto& e = entries[slot];
        if (e.compile != CompileState::Compiling || e.device != device)
            return;
        if (real_handle != nullptr) {
            __atomic_store_n(&e.real_handle, real_handle, __ATOMIC_RELEASE);
            e.compile = CompileState::Ready;
            e.lru_tick = ++lru_clock;
            if (e.from_prewarm & 1u)
                ++stats.prewarm_completed;
            return;
        }
        __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
        if (e.owner == OwnerState::Parked && e.waiters == 0u) {
            e.device = nullptr;
            e.group_hash = 0u;
            e.compile = CompileState::Empty;
            e.owner = OwnerState::None;
            e.from_prewarm = 0u;
        } else {
            e.compile = CompileState::Failed;
        }
    }

    /* Decrement waiter count after CV wakeup and immediately reclaim any
     * abandoned Parked+Failed slot once the last waiter exits. */
    void end_wait_and_reclaim(size_t slot) {
        if (slot >= Cap)
            return;
        auto& e = entries[slot];
        if (e.waiters > 0u)
            --e.waiters;
        if (e.waiters == 0u && e.owner == OwnerState::Parked && e.compile == CompileState::Failed) {
            __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
            e.device = nullptr;
            e.group_hash = 0u;
            e.compile = CompileState::Empty;
            e.owner = OwnerState::None;
            e.from_prewarm = 0u;
            e.job.clear();
        }
    }

    /* Non-blocking SDL_ReleaseGPU*Pipeline handler for a token slot (call while
     * holding g_pipe_lock). Always retains live/compiling/queued pipelines as
     * Parked so background compiles finish straight into Layer A's cache. */
    bool release_token(size_t slot, void* device) {
        if (slot >= Cap || !device)
            return false;
        auto& e = entries[slot];
        if (e.owner != OwnerState::CheckedOut || e.device != device)
            return false;
        if (e.compile == CompileState::Failed && e.waiters == 0u) {
            __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELEASE);
            e.device = nullptr;
            e.group_hash = 0u;
            e.compile = CompileState::Empty;
            e.owner = OwnerState::None;
            e.from_prewarm = 0u;
            e.job.clear();
            return true;
        }
        e.owner = OwnerState::Parked;
        e.priority = kPrioPrewarm;
        e.lru_tick = ++lru_clock;
        ++stats.parks;
        return true;
    }

    void begin_destroy_device(void* device) {
        if (device)
            destroying_device = device;
    }

    /* Drain all slots belonging to `device` AFTER all workers have joined.
     * Writes every real SDL pipeline handle to `out_handles` for main-thread
     * release, and invokes `on_cancel_job(entry.job)` for any still-Queued job
     * so shader pins / compute buffers are cleanly released. */
    template <typename CancelFn>
    size_t drain_device(void* device, void** out_handles, size_t max_handles, CancelFn&& on_cancel_job) {
        size_t n = 0u;
        for (size_t i = 0; i < Cap; ++i) {
            auto& e = entries[i];
            if (e.compile == CompileState::Empty && e.owner == OwnerState::None)
                continue;
            if (e.device != device)
                continue;
            void* real = __atomic_load_n(&e.real_handle, __ATOMIC_RELAXED);
            if (real != nullptr && out_handles && n < max_handles)
                out_handles[n++] = real;
            if (e.compile == CompileState::Queued)
                on_cancel_job(e.job);
            __atomic_store_n(&e.real_handle, nullptr, __ATOMIC_RELAXED);
            e.device = nullptr;
            e.group_hash = 0u;
            e.compile = CompileState::Empty;
            e.owner = OwnerState::None;
            e.from_prewarm = 0u;
            e.job.clear();
        }
        if (destroying_device == device)
            destroying_device = nullptr;
        stats.destroyed_released += static_cast<uint32_t>(n);
        return n;
    }

    size_t count_compile_state(CompileState st) const {
        size_t n = 0u;
        for (size_t i = 0; i < Cap; ++i) {
            if (entries[i].compile == st)
                ++n;
        }
        return n;
    }

    size_t count_owner_state(OwnerState st) const {
        size_t n = 0u;
        for (size_t i = 0; i < Cap; ++i) {
            if (entries[i].owner == st)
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

constexpr uint32_t kMaxCompileWorkers = 8u;

/* Select parallel D3D12 shader compiler worker count: leaves >=1 logical core
 * responsive for main-thread loading UI / audio while saturating multi-core
 * CPUs (including SMT on 4C/8T where DXIL->SPIR-V->SASS compilation scales
 * cleanly up to 6 workers). */
inline uint32_t choose_compile_worker_count(uint32_t logical_cpus) {
    if (logical_cpus <= 1u)
        return 0u;
    uint32_t n = logical_cpus - 1u;
    if (n > 6u)
        n = 6u;
    return n;
}

inline uint32_t choose_prewarm_worker_count(uint32_t logical_cpus) {
    return choose_compile_worker_count(logical_cpus);
}

} // namespace dt_core_opt
