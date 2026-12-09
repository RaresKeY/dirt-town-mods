#pragma once
// RIDGE 10 Hang Glider — Direct SDL3 GPU / D3D12 Textured PBR Renderer for Dirt Town.
// Draws into Dirt Town's HDR scene (R16G16B16A16_FLOAT) + normal_depth MRT + reversed-Z D32_FLOAT
// chained on scene_post_site, with GPU mipmapped PBR textures and dt.temporal_mv rigid motion vectors.

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_temporal_mv_api.h")
#include "dt_temporal_mv_api.h"
#else
#include "../../../sdk/dt_temporal_mv_api.h"
#endif

#include "r10_flight.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include "r10_png.h"
#include "r10_pose.h"
#ifndef R10_NO_EMBEDDED_SHADERS
#include "r10_shaders.h"
#endif

namespace r10_gpu {

#ifdef _WIN32
#define R10_WIN_ABI
#else
#define R10_WIN_ABI __attribute__((ms_abi))
#endif

// Exact SDL3 3.4.16 GPU ABI structs (verified against SDL_gpu.h & vehicle-framework/qh400)
struct ShaderInfo {
    size_t size;
    const unsigned char* code;
    const char* entry;
    uint32_t format;
    uint32_t stage;
    uint32_t samplers;
    uint32_t storage_textures;
    uint32_t storage_buffers;
    uint32_t uniforms;
    uint32_t properties;
};
static_assert(sizeof(ShaderInfo) == 56);

struct VertexBufferLayout { uint32_t slot, stride, input_rate, step_rate; };
struct VertexAttribute { uint32_t location, slot, format, offset; };
struct VertexInput {
    const VertexBufferLayout* buffers;
    uint32_t buffer_count;
    const VertexAttribute* attributes;
    uint32_t attribute_count;
};
struct Rasterizer {
    uint32_t fill, cull, front_face;
    float bias, bias_clamp, bias_slope;
    bool enable_bias, enable_clip;
};
struct Multisample { uint32_t samples, mask; bool enable_mask, alpha_to_coverage; };
struct Stencil { uint32_t fail, depth_fail, pass, compare; };
struct DepthState {
    uint32_t compare;
    Stencil back, front;
    uint8_t compare_mask, write_mask;
    bool test, write, stencil_test;
    uint8_t padding[3];
};
struct ColorBlend {
    uint32_t src_rgb, dst_rgb, rgb, src_alpha, dst_alpha, alpha;
    uint8_t write_mask;
    bool blend, use_mask;
    uint8_t padding[5];
};
static_assert(sizeof(ColorBlend) == 32);
struct ColorFormat { uint32_t format; ColorBlend blend; };
static_assert(sizeof(ColorFormat) == 36);
struct PipelineTargets {
    const ColorFormat* colors;
    uint32_t count;
    uint32_t depth_format;
    bool has_depth;
};
struct GraphicsPipelineInfo {
    void* vertex_shader;
    void* pixel_shader;
    VertexInput input;
    uint32_t topology;
    Rasterizer raster;
    Multisample multisample;
    DepthState depth;
    PipelineTargets targets;
    uint32_t properties;
};
static_assert(sizeof(GraphicsPipelineInfo) == 168);

struct ColorTarget {
    void* texture;
    uint32_t mip, layer;
    float clear[4];
    uint32_t load, store;
    void* resolve;
    uint32_t resolve_mip, resolve_layer;
    bool cycle, resolve_cycle;
};
static_assert(sizeof(ColorTarget) == 64);

struct DepthTarget {
    void* texture;
    float clear;
    uint32_t load, store, stencil_load, stencil_store;
    uint8_t cycle, clear_stencil, mip, layer;
};
static_assert(sizeof(DepthTarget) == 32);

struct BufferBinding { void* buffer; uint32_t offset; };
struct BufferCreateInfo { uint32_t usage, size, props; };
struct TransferBufferCreateInfo { uint32_t usage, size, props; };
struct TransferBufferLocation { void* transfer_buffer; uint32_t offset; };
struct BufferRegion { void* buffer; uint32_t offset, size; };

struct TextureCreateInfo {
    uint32_t type;
    uint32_t format;
    uint32_t usage;
    uint32_t width, height, layer_count_or_depth, num_levels;
    uint32_t sample_count;
    uint32_t props;
};
static_assert(sizeof(TextureCreateInfo) == 36);

struct TextureTransferInfo {
    void* transfer_buffer;
    uint32_t offset;
    uint32_t pixels_per_row;
    uint32_t rows_per_layer;
};
static_assert(sizeof(TextureTransferInfo) == 24);

struct TextureRegion {
    void* texture;
    uint32_t mip_level, layer;
    uint32_t x, y, z;
    uint32_t w, h, d;
};
static_assert(sizeof(TextureRegion) == 40);

struct SamplerCreateInfo {
    uint32_t min_filter;
    uint32_t mag_filter;
    uint32_t mipmap_mode;
    uint32_t address_mode_u;
    uint32_t address_mode_v;
    uint32_t address_mode_w;
    float mip_lod_bias;
    float max_anisotropy;
    uint32_t compare_op;
    float min_lod;
    float max_lod;
    bool enable_anisotropy;
    bool enable_compare;
    uint8_t padding[2];
    uint32_t props;
};
static_assert(sizeof(SamplerCreateInfo) == 52);

struct TextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(TextureSamplerBinding) == 16);

struct Viewport { float x, y, w, h, min_depth, max_depth; };
struct Rect { int32_t x, y, w, h; };

static constexpr uint32_t kFormatDxil = 8u;
static constexpr uint32_t kTexRgba8Unorm = 4u;  // SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
static constexpr uint32_t kTexRgba16F = 29u;
static constexpr uint32_t kTexD32F = 60u;
static constexpr uint32_t kTexUsageSampler = 1u;
static constexpr uint32_t kTexUsageColorTarget = 2u; // Required for SDL_GenerateMipmapsForGPUTexture
static constexpr uint32_t kVfFloat2 = 10u;
static constexpr uint32_t kVfFloat3 = 11u;
static constexpr uint32_t kVfFloat4 = 12u;
static constexpr uint32_t kVfUbyte4Norm = 20u;
static constexpr uint32_t kCompareGeq = 7u;     // Reversed-Z
static constexpr uint32_t kLoadOpLoad = 0u;
static constexpr uint32_t kLoadOpDontCare = 2u;
static constexpr uint32_t kStoreOpStore = 0u;
static constexpr uint32_t kStoreOpDontCare = 1u;
static constexpr uint32_t kBlendSrcAlpha = 7u;
static constexpr uint32_t kBlendOneMinusSrcAlpha = 8u;
static constexpr uint32_t kBlendOpAdd = 1u;
static constexpr uint32_t kIndex32Bit = 1u;
static constexpr uint32_t kBufUsageVertex = 1u;
static constexpr uint32_t kBufUsageIndex = 2u;
static constexpr uint32_t kXferUpload = 0u;

struct PartVS {
    float mvp[16];
    float model[16];
    float view_rot[16];
    float aero_flex[4];
};
static_assert(sizeof(PartVS) == 208);

struct LightPS {
    float sun_dir_int[4];
    float band_param[4];
    float sun_color[4];
    float amb_sky[4];
    float amb_ground[4];
    float sky_horizon[4];
    float sky_zenith[4];
    float mach_param[4];
    float warm_tint[4];
    float air_tint[4];
};
static_assert(sizeof(LightPS) == 160);

struct SdlGpuApi {
    void* (R10_WIN_ABI *create_buffer)(void* dev, const BufferCreateInfo*);
    void  (R10_WIN_ABI *release_buffer)(void* dev, void* buf);
    void* (R10_WIN_ABI *create_xfer)(void* dev, const TransferBufferCreateInfo*);
    void  (R10_WIN_ABI *release_xfer)(void* dev, void* xfer);
    void* (R10_WIN_ABI *map_xfer)(void* dev, void* xfer, bool cycle);
    void  (R10_WIN_ABI *unmap_xfer)(void* dev, void* xfer);
    void* (R10_WIN_ABI *begin_copy)(void* cmd);
    void  (R10_WIN_ABI *upload_buf)(void* copy_pass, const TransferBufferLocation*, const BufferRegion*, bool cycle);
    void  (R10_WIN_ABI *end_copy)(void* copy_pass);
    void* (R10_WIN_ABI *create_shader)(void* dev, const ShaderInfo*);
    void  (R10_WIN_ABI *release_shader)(void* dev, void* shader);
    void* (R10_WIN_ABI *create_pipeline)(void* dev, const GraphicsPipelineInfo*);
    void  (R10_WIN_ABI *release_pipeline)(void* dev, void* pipe);
    void* (R10_WIN_ABI *begin_render)(void* cmd, const ColorTarget*, uint32_t num_color, const DepthTarget*);
    void  (R10_WIN_ABI *end_render)(void* pass);
    void  (R10_WIN_ABI *bind_pipeline)(void* pass, void* pipe);
    void  (R10_WIN_ABI *bind_vertex)(void* pass, uint32_t first_slot, const BufferBinding*, uint32_t count);
    void  (R10_WIN_ABI *bind_index)(void* pass, const BufferBinding*, uint32_t index_size);
    void  (R10_WIN_ABI *set_viewport)(void* pass, const Viewport*);
    void  (R10_WIN_ABI *set_scissor)(void* pass, const Rect*);
    void  (R10_WIN_ABI *push_vs_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (R10_WIN_ABI *push_ps_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (R10_WIN_ABI *draw_indexed)(void* pass, uint32_t num_idx, uint32_t num_inst, uint32_t first_idx, int32_t v_off, uint32_t first_inst);
    void* (R10_WIN_ABI *create_texture)(void* dev, const TextureCreateInfo*);
    void  (R10_WIN_ABI *release_texture)(void* dev, void* tex);
    void* (R10_WIN_ABI *create_sampler)(void* dev, const SamplerCreateInfo*);
    void  (R10_WIN_ABI *release_sampler)(void* dev, void* smp);
    void  (R10_WIN_ABI *bind_frag_samplers)(void* pass, uint32_t first_slot, const TextureSamplerBinding*, uint32_t count);
    void  (R10_WIN_ABI *upload_to_texture)(void* copy_pass, const TextureTransferInfo*, const TextureRegion*, bool cycle);
    void  (R10_WIN_ABI *generate_mipmaps)(void* cmd, void* tex);
};

inline void build_col_major_model(const r10::Mat3& r, const r10::Vec3& s, const r10::Vec3& t, float out[16]) {
    out[0]  = r.c0.x * s.x; out[1]  = r.c0.y * s.x; out[2]  = r.c0.z * s.x; out[3]  = 0.0f;
    out[4]  = r.c1.x * s.y; out[5]  = r.c1.y * s.y; out[6]  = r.c1.z * s.y; out[7]  = 0.0f;
    out[8]  = r.c2.x * s.z; out[9]  = r.c2.y * s.z; out[10] = r.c2.z * s.z; out[11] = 0.0f;
    out[12] = t.x;          out[13] = t.y;          out[14] = t.z;          out[15] = 1.0f;
}

inline void mul_col_major_mat4(const float a[16], const float b[16], float out[16]) {
    for (int col = 0; col < 4; ++col) {
        const float b0 = b[col * 4 + 0];
        const float b1 = b[col * 4 + 1];
        const float b2 = b[col * 4 + 2];
        const float b3 = b[col * 4 + 3];
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] = a[0 + row] * b0 + a[4 + row] * b1 + a[8 + row] * b2 + a[12 + row] * b3;
        }
    }
}

struct DecodedTex {
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint8_t* rgba = nullptr; // Owned heap buffer freed after GPU upload
    size_t rgba_size = 0u;
};

struct CpuMeshBundle {
    uint32_t part_count = 0u;
    uint32_t chunk_count = 0u;
    uint32_t vertex_count = 0u;
    uint32_t index_count = 0u;
    uint32_t texture_count = 0u;
    r10_mesh::PartDesc parts[r10_mesh::kMaxParts]{};
    r10_mesh::ChunkDesc chunks[r10_mesh::kMaxChunks]{};
    r10_mesh::TextureBlobDesc tex_descs[r10_mesh::kMaxTextures]{};
    const r10_mesh::Vertex56* vertices = nullptr;
    const uint32_t* indices = nullptr;
    DecodedTex decoded_tex[r10_mesh::kMaxTextures]{};
    uint8_t* raw_file = nullptr;
    size_t raw_size = 0u;
    bool parsed = false;

    using AllocFn = void* (*)(size_t bytes);
    using FreeFn = void (*)(void* ptr);

    bool parse_and_decode(uint8_t* file_data, size_t file_size, AllocFn alloc_fn, FreeFn free_fn) {
        if (!file_data || file_size < sizeof(r10_mesh::FileHeader)) return false;
        const auto* hdr = reinterpret_cast<const r10_mesh::FileHeader*>(file_data);
        if (hdr->magic != r10_mesh::kMagic || hdr->version != r10_mesh::kVersion) return false;
        if (hdr->part_count == 0u || hdr->part_count > r10_mesh::kMaxParts) return false;
        if (hdr->chunk_count == 0u || hdr->chunk_count > r10_mesh::kMaxChunks) return false;
        if (hdr->texture_count > r10_mesh::kMaxTextures) return false;
        if (hdr->vertex_count == 0u || hdr->index_count == 0u) return false;

        const size_t parts_sz  = static_cast<size_t>(hdr->part_count) * sizeof(r10_mesh::PartDesc);
        const size_t chunks_sz = static_cast<size_t>(hdr->chunk_count) * sizeof(r10_mesh::ChunkDesc);
        const size_t tdesc_sz  = static_cast<size_t>(hdr->texture_count) * sizeof(r10_mesh::TextureBlobDesc);
        const size_t verts_sz  = static_cast<size_t>(hdr->vertex_count) * sizeof(r10_mesh::Vertex56);
        const size_t idxs_sz   = static_cast<size_t>(hdr->index_count) * sizeof(uint32_t);
        size_t off = sizeof(r10_mesh::FileHeader);
        if (off + parts_sz + chunks_sz + tdesc_sz + verts_sz + idxs_sz > file_size) return false;

        part_count = hdr->part_count;
        chunk_count = hdr->chunk_count;
        vertex_count = hdr->vertex_count;
        index_count = hdr->index_count;
        texture_count = hdr->texture_count;

        for (uint32_t i = 0u; i < part_count; ++i)
            parts[i] = reinterpret_cast<const r10_mesh::PartDesc*>(file_data + off)[i];
        off += parts_sz;
        for (uint32_t i = 0u; i < chunk_count; ++i)
            chunks[i] = reinterpret_cast<const r10_mesh::ChunkDesc*>(file_data + off)[i];
        off += chunks_sz;
        for (uint32_t i = 0u; i < texture_count; ++i)
            tex_descs[i] = reinterpret_cast<const r10_mesh::TextureBlobDesc*>(file_data + off)[i];
        off += tdesc_sz;
        vertices = reinterpret_cast<const r10_mesh::Vertex56*>(file_data + off);
        off += verts_sz;
        indices = reinterpret_cast<const uint32_t*>(file_data + off);
        raw_file = file_data;
        raw_size = file_size;

        // Decode all embedded PNG PBR textures into RGBA8 using a shared heap scratch buffer
        if (alloc_fn && free_fn && texture_count > 0u) {
            auto* huff = static_cast<r10_png::PngDecoderScratch*>(alloc_fn(sizeof(r10_png::PngDecoderScratch)));
            size_t max_raw = 0u;
            r10_png::PngImageInfo infos[r10_mesh::kMaxTextures]{};
            for (uint32_t i = 0u; i < texture_count; ++i) {
                const auto& td = tex_descs[i];
                if (td.tex_id >= r10_mesh::kMaxTextures) continue;
                if (static_cast<size_t>(td.byte_offset) + td.byte_size > file_size) continue;
                if (r10_png::parse_header(file_data + td.byte_offset, td.byte_size, infos[i])) {
                    const size_t r = r10_png::raw_scanlines_bytes(infos[i]);
                    if (r > max_raw) max_raw = r;
                }
            }
            auto* raw_sc = (max_raw > 0u) ? static_cast<uint8_t*>(alloc_fn(max_raw)) : nullptr;
            if (huff && raw_sc) {
                for (uint32_t i = 0u; i < texture_count; ++i) {
                    const auto& td = tex_descs[i];
                    if (td.tex_id >= r10_mesh::kMaxTextures || infos[i].width == 0u) continue;
                    const size_t rgba_sz = static_cast<size_t>(infos[i].width) * infos[i].height * 4u;
                    auto* rgba = static_cast<uint8_t*>(alloc_fn(rgba_sz));
                    if (!rgba) continue;
                    if (r10_png::decode_to_rgba8(file_data + td.byte_offset, td.byte_size, infos[i],
                                                 raw_sc, max_raw, rgba, rgba_sz, *huff)) {
                        decoded_tex[td.tex_id] = {infos[i].width, infos[i].height, rgba, rgba_sz};
                    } else {
                        free_fn(rgba);
                    }
                }
            }
            if (raw_sc) free_fn(raw_sc);
            if (huff) free_fn(huff);
        }
        parsed = true;
        return true;
    }

    void release_decoded_textures(FreeFn free_fn) {
        if (!free_fn) return;
        for (uint32_t i = 0u; i < r10_mesh::kMaxTextures; ++i) {
            if (decoded_tex[i].rgba) {
                free_fn(decoded_tex[i].rgba);
                decoded_tex[i] = {};
            }
        }
    }
};

struct GliderRenderer {
    SdlGpuApi gpu{};
    void* device = nullptr;
    uint32_t depth_format = 0u;
    uint32_t renderer_tail_delta = 0u; // 0x48 on 27184849, 0x0 on 27140130
    void* pipe_opaque = nullptr;
    void* pipe_shadow = nullptr;
    void* vb = nullptr;
    void* mv_vb = nullptr; // Compact 32-byte (pos3 + nrm3 + pad8) VB for dt.temporal_mv rigid replay
    void* ib = nullptr;
    void* gpu_tex[r10_mesh::kMaxTextures]{};
    void* fallback_white_tex = nullptr;
    void* sampler_repeat = nullptr;
    bool gpu_uploaded = false;
    bool init_failed = false;

    const DtTemporalMvApi* temporal_mv_svc = nullptr;

    static uint32_t mip_levels_for(uint32_t w, uint32_t h) {
        uint32_t m = (w > h) ? w : h;
        uint32_t lv = 1u;
        while (m > 1u) { m >>= 1u; ++lv; }
        return lv;
    }

    bool ensure_pipelines(void* dev, uint32_t dfmt) {
        if (pipe_opaque && pipe_shadow && device == dev && depth_format == dfmt) return true;
        if (init_failed || !dev || !gpu.create_shader || !gpu.create_pipeline) return false;
#ifdef R10_NO_EMBEDDED_SHADERS
        (void)dfmt;
        init_failed = true;
        return false;
#else
        device = dev;
        depth_format = dfmt;

        ShaderInfo vs_ci{};
        vs_ci.size = r10_shaders::vs_main_dxil_len;
        vs_ci.code = r10_shaders::vs_main_dxil;
        vs_ci.entry = "vs_main";
        vs_ci.format = kFormatDxil;
        vs_ci.stage = 0u;
        vs_ci.uniforms = 1u;

        ShaderInfo ps_op_ci{};
        ps_op_ci.size = r10_shaders::ps_opaque_dxil_len;
        ps_op_ci.code = r10_shaders::ps_opaque_dxil;
        ps_op_ci.entry = "ps_opaque";
        ps_op_ci.format = kFormatDxil;
        ps_op_ci.stage = 1u;
        ps_op_ci.samplers = 3u; // texBase, texNormal, texOrm
        ps_op_ci.uniforms = 1u;

        ShaderInfo ps_sh_ci{};
        ps_sh_ci.size = r10_shaders::ps_shadow_dxil_len;
        ps_sh_ci.code = r10_shaders::ps_shadow_dxil;
        ps_sh_ci.entry = "ps_shadow";
        ps_sh_ci.format = kFormatDxil;
        ps_sh_ci.stage = 1u;
        ps_sh_ci.samplers = 0u;
        ps_sh_ci.uniforms = 1u;

        void* vs = gpu.create_shader(dev, &vs_ci);
        void* ps_op = gpu.create_shader(dev, &ps_op_ci);
        void* ps_sh = gpu.create_shader(dev, &ps_sh_ci);
        if (!vs || !ps_op || !ps_sh) {
            if (vs) gpu.release_shader(dev, vs);
            if (ps_op) gpu.release_shader(dev, ps_op);
            if (ps_sh) gpu.release_shader(dev, ps_sh);
            init_failed = true;
            return false;
        }

        const VertexBufferLayout vbl = {0u, sizeof(r10_mesh::Vertex56), 0u, 0u};
        const VertexAttribute attrs[6] = {
            {0u, 0u, kVfFloat3,     0u},
            {1u, 0u, kVfFloat3,    12u},
            {2u, 0u, kVfFloat4,    24u},
            {3u, 0u, kVfFloat2,    40u},
            {4u, 0u, kVfUbyte4Norm,48u},
            {5u, 0u, kVfUbyte4Norm,52u},
        };

        // Opaque pipeline: double-sided (cull=0) because thin sail fabric & harness lining are double-sided!
        ColorFormat op_cols[2]{};
        op_cols[0].format = kTexRgba16F;
        op_cols[1].format = kTexRgba16F;

        GraphicsPipelineInfo op_pi{};
        op_pi.vertex_shader = vs;
        op_pi.pixel_shader = ps_op;
        op_pi.input = {&vbl, 1u, attrs, 6u};
        op_pi.topology = 0u;
        op_pi.raster = {0u, 0u /*CULL_NONE*/, 0u, 0.0f, 0.0f, 0.0f, false, true};
        op_pi.depth.compare = kCompareGeq;
        op_pi.depth.test = true;
        op_pi.depth.write = true;
        op_pi.targets = {op_cols, 2u, dfmt, true};
        pipe_opaque = gpu.create_pipeline(dev, &op_pi);

        // Ground shadow alpha-blended pipeline (single HDR color target, depth test on, depth write off)
        ColorFormat sh_col{};
        sh_col.format = kTexRgba16F;
        sh_col.blend.blend = true;
        sh_col.blend.src_rgb = kBlendSrcAlpha;
        sh_col.blend.dst_rgb = kBlendOneMinusSrcAlpha;
        sh_col.blend.rgb = kBlendOpAdd;
        sh_col.blend.src_alpha = kBlendSrcAlpha;
        sh_col.blend.dst_alpha = kBlendOneMinusSrcAlpha;
        sh_col.blend.alpha = kBlendOpAdd;

        GraphicsPipelineInfo sh_pi{};
        sh_pi.vertex_shader = vs;
        sh_pi.pixel_shader = ps_sh;
        sh_pi.input = {&vbl, 1u, attrs, 6u};
        sh_pi.topology = 0u;
        sh_pi.raster = {0u, 0u, 0u, 0.0f, 0.0f, 0.0f, false, true};
        sh_pi.depth.compare = kCompareGeq;
        sh_pi.depth.test = true;
        sh_pi.depth.write = false;
        sh_pi.targets = {&sh_col, 1u, dfmt, true};
        pipe_shadow = gpu.create_pipeline(dev, &sh_pi);

        gpu.release_shader(dev, vs);
        gpu.release_shader(dev, ps_op);
        gpu.release_shader(dev, ps_sh);

        if (gpu.create_sampler && !sampler_repeat) {
            SamplerCreateInfo sci{};
            sci.min_filter = 1u; // LINEAR
            sci.mag_filter = 1u; // LINEAR
            sci.mipmap_mode = 1u; // LINEAR
            sci.address_mode_u = 0u; // REPEAT
            sci.address_mode_v = 0u; // REPEAT
            sci.address_mode_w = 0u; // REPEAT
            sci.max_anisotropy = 8.0f;
            sci.max_lod = 12.0f;
            sci.enable_anisotropy = true;
            sampler_repeat = gpu.create_sampler(dev, &sci);
        }

        if (!pipe_opaque || !pipe_shadow || !sampler_repeat) {
            init_failed = true;
            return false;
        }
        return true;
#endif
    }

    bool ensure_gpu_assets(void* dev, void* cmd, CpuMeshBundle& cpu, CpuMeshBundle::FreeFn free_fn) {
        if (gpu_uploaded) return true;
        if (!cpu.parsed || !dev || !cmd || !gpu.create_buffer || !gpu.create_xfer) return false;

        const uint32_t vb_sz = cpu.vertex_count * sizeof(r10_mesh::Vertex56);
        const uint32_t mv_vb_sz = cpu.vertex_count * 32u;
        const uint32_t ib_sz = cpu.index_count * sizeof(uint32_t);
        const BufferCreateInfo vb_ci = {kBufUsageVertex, vb_sz, 0u};
        const BufferCreateInfo mv_ci = {kBufUsageVertex, mv_vb_sz, 0u};
        const BufferCreateInfo ib_ci = {kBufUsageIndex, ib_sz, 0u};
        vb = gpu.create_buffer(dev, &vb_ci);
        mv_vb = gpu.create_buffer(dev, &mv_ci);
        ib = gpu.create_buffer(dev, &ib_ci);
        if (!vb || !mv_vb || !ib) { init_failed = true; return false; }

        // Upload PBR VB (56B/vert), temporal-MV VB (32B/vert), and IB in one transfer buffer
        {
            const uint32_t total = vb_sz + mv_vb_sz + ib_sz;
            const TransferBufferCreateInfo xci = {kXferUpload, total, 0u};
            void* xfer = gpu.create_xfer(dev, &xci);
            if (!xfer) { init_failed = true; return false; }
            auto* mapped = static_cast<uint8_t*>(gpu.map_xfer(dev, xfer, false));
            if (mapped) {
                const auto* vs = reinterpret_cast<const uint8_t*>(cpu.vertices);
                const auto* is = reinterpret_cast<const uint8_t*>(cpu.indices);
                for (uint32_t i = 0u; i < vb_sz; ++i) mapped[i] = vs[i];
                uint8_t* mv_dst = mapped + vb_sz;
                for (uint32_t v = 0u; v < cpu.vertex_count; ++v) {
                    const auto& sv = cpu.vertices[v];
                    float* f = reinterpret_cast<float*>(mv_dst + v * 32u);
                    f[0] = sv.pos[0]; f[1] = sv.pos[1]; f[2] = sv.pos[2];
                    f[3] = sv.normal[0]; f[4] = sv.normal[1]; f[5] = sv.normal[2];
                    f[6] = 0.0f; f[7] = 0.0f;
                }
                for (uint32_t i = 0u; i < ib_sz; ++i) mapped[vb_sz + mv_vb_sz + i] = is[i];
                gpu.unmap_xfer(dev, xfer);
                void* cp = gpu.begin_copy(cmd);
                if (cp) {
                    const TransferBufferLocation l0 = {xfer, 0u};
                    const BufferRegion r0 = {vb, 0u, vb_sz};
                    gpu.upload_buf(cp, &l0, &r0, false);
                    const TransferBufferLocation l1 = {xfer, vb_sz};
                    const BufferRegion r1 = {mv_vb, 0u, mv_vb_sz};
                    gpu.upload_buf(cp, &l1, &r1, false);
                    const TransferBufferLocation l2 = {xfer, vb_sz + mv_vb_sz};
                    const BufferRegion r2 = {ib, 0u, ib_sz};
                    gpu.upload_buf(cp, &l2, &r2, false);
                    gpu.end_copy(cp);
                }
            }
            gpu.release_xfer(dev, xfer);
        }

        // Upload 4x4 neutral fallback texture (128, 128, 255, 255) plus all 7 decoded PBR textures with GPU mipmaps!
        auto upload_rgba_tex = [&](uint32_t w, uint32_t h, const uint8_t* rgba) -> void* {
            if (!gpu.create_texture || !gpu.upload_to_texture) return nullptr;
            const uint32_t mips = (w >= 4u && h >= 4u && gpu.generate_mipmaps) ? mip_levels_for(w, h) : 1u;
            TextureCreateInfo tci{};
            tci.type = 0u; // 2D
            tci.format = kTexRgba8Unorm;
            tci.usage = kTexUsageSampler | ((mips > 1u) ? kTexUsageColorTarget : 0u);
            tci.width = w;
            tci.height = h;
            tci.layer_count_or_depth = 1u;
            tci.num_levels = mips;
            void* tex = gpu.create_texture(dev, &tci);
            if (!tex) return nullptr;

            const uint32_t bytes = w * h * 4u;
            const TransferBufferCreateInfo xci = {kXferUpload, bytes, 0u};
            void* xfer = gpu.create_xfer(dev, &xci);
            if (!xfer) { gpu.release_texture(dev, tex); return nullptr; }
            auto* mapped = static_cast<uint8_t*>(gpu.map_xfer(dev, xfer, false));
            if (mapped) {
                for (uint32_t i = 0u; i < bytes; ++i) mapped[i] = rgba[i];
                gpu.unmap_xfer(dev, xfer);
                void* cp = gpu.begin_copy(cmd);
                if (cp) {
                    const TextureTransferInfo tti = {xfer, 0u, w, h};
                    const TextureRegion tr = {tex, 0u, 0u, 0u, 0u, 0u, w, h, 1u};
                    gpu.upload_to_texture(cp, &tti, &tr, false);
                    gpu.end_copy(cp);
                }
                if (mips > 1u && gpu.generate_mipmaps) {
                    gpu.generate_mipmaps(cmd, tex);
                }
            }
            gpu.release_xfer(dev, xfer);
            return tex;
        };

        uint8_t white_4x4[4 * 4 * 4];
        for (int i = 0; i < 64; ++i) white_4x4[i] = 255u;
        fallback_white_tex = upload_rgba_tex(4u, 4u, white_4x4);

        for (uint32_t i = 0u; i < r10_mesh::kMaxTextures; ++i) {
            if (cpu.decoded_tex[i].rgba && cpu.decoded_tex[i].width > 0u) {
                gpu_tex[i] = upload_rgba_tex(cpu.decoded_tex[i].width, cpu.decoded_tex[i].height, cpu.decoded_tex[i].rgba);
            }
        }
        // Free CPU RGBA pixel buffers once queued onto GPU command buffer
        cpu.release_decoded_textures(free_fn);
        gpu_uploaded = true;
        return true;
    }

    void draw_glider(
        void* renderer_ptr,
        void* cmd,
        const void* view_ptr,
        const r10::GliderState& g,
        float ground_y,
        bool ground_valid,
        CpuMeshBundle& cpu,
        CpuMeshBundle::FreeFn free_fn) {
        if (!g.is_active() || !renderer_ptr || !cmd || !view_ptr || !cpu.parsed) return;

        // Read Dirt Town Renderer live render targets & View_0 lighting (verified across 27184849 & 27140130)
        const auto* rb = static_cast<const uint8_t*>(renderer_ptr);
        const uint32_t d = renderer_tail_delta;
        const auto* owner = *reinterpret_cast<const uint8_t* const*>(rb + 0xB28u + d);
        if (!owner) return;
        void* dev = *reinterpret_cast<void* const*>(owner + 0x00u);
        const uint32_t shader_fmt = *reinterpret_cast<const uint32_t*>(owner + 0x30u);
        if (!dev || (shader_fmt & kFormatDxil) == 0u) return;

        void* d_tex   = *reinterpret_cast<void* const*>(rb + 0xB30u + d);
        void* hdr_tex = *reinterpret_cast<void* const*>(rb + 0xB38u + d);
        void* nd_tex  = *reinterpret_cast<void* const*>(rb + 0xB40u + d);
        const uint32_t rw = *reinterpret_cast<const uint32_t*>(rb + 0x140u);
        const uint32_t rh = *reinterpret_cast<const uint32_t*>(rb + 0x144u);
        uint32_t dfmt = *reinterpret_cast<const uint32_t*>(rb + 0xBB0u + d);
        if (dfmt == 0u) dfmt = kTexD32F;
        if (!hdr_tex || !nd_tex || !d_tex || rw == 0u || rh == 0u) return;

        if (!ensure_pipelines(dev, dfmt)) return;
        if (!ensure_gpu_assets(dev, cmd, cpu, free_fn)) return;

        // Dirt Town View_0 block passed as 3rd argument to scene_post
        const auto* v0 = static_cast<const uint8_t*>(view_ptr);
        const float* view_proj = reinterpret_cast<const float*>(v0 + 0x000u);
        const float* view_mat  = reinterpret_cast<const float*>(v0 + 0x0C0u);
        const float* cam_w     = reinterpret_cast<const float*>(v0 + 0x100u);
        const float* light_0   = reinterpret_cast<const float*>(v0 + 0x120u);
        const float* band_0    = reinterpret_cast<const float*>(v0 + 0x130u);
        const float* ground_0  = reinterpret_cast<const float*>(v0 + 0x140u);
        const float* sky_low   = reinterpret_cast<const float*>(v0 + 0x150u);
        const float* sky_high  = reinterpret_cast<const float*>(v0 + 0x160u);
        const float* sun_0     = reinterpret_cast<const float*>(v0 + 0x170u);
        const float* air_0     = reinterpret_cast<const float*>(v0 + 0x210u);
        const float* amb_sky   = reinterpret_cast<const float*>(v0 + 0x220u);
        const float* amb_gnd   = reinterpret_cast<const float*>(v0 + 0x230u);
        const float* mach_0    = reinterpret_cast<const float*>(v0 + 0x280u);
        const float* warm_0    = reinterpret_cast<const float*>(v0 + 0x290u);
        const float night      = *reinterpret_cast<const float*>(v0 + 0x52Cu);

        const r10::Vec3d cam_pos{static_cast<double>(cam_w[0]), static_cast<double>(cam_w[1]), static_cast<double>(cam_w[2])};
        const r10::Mat3 wing_rot = g.world_basis();
        const r10::Vec3 wing_scale = g.wing_deploy_scale();
        const r10::Vec3d wing_pos = g.pos;

        const r10::HarnessPose hp = r10::compute_harness_pose(g.weight_pitch, g.weight_roll, g.deploy_t);
        const r10::Mat3 harness_rot = wing_rot.mul_mat(hp.harness_in_glider);
        const r10::Vec3d harness_pos = wing_pos + wing_rot.mul({
            hp.hang_pivot_glider.x * wing_scale.x,
            hp.hang_pivot_glider.y * wing_scale.y,
            hp.hang_pivot_glider.z * wing_scale.z,
        });

        // Build base LightPS from live Dirt Town View_0
        LightPS lp{};
        for (int i = 0; i < 4; ++i) {
            lp.sun_dir_int[i] = light_0[i];
            lp.band_param[i]  = band_0[i];
            lp.sun_color[i]   = sun_0[i];
            lp.amb_sky[i]     = amb_sky[i];
            lp.amb_ground[i]  = amb_gnd[i];
            lp.sky_horizon[i] = sky_low[i];
            lp.sky_zenith[i]  = sky_high[i];
            lp.mach_param[i]  = mach_0[i];
            lp.warm_tint[i]   = warm_0[i];
            lp.air_tint[i]    = air_0[i];
        }
        lp.sun_color[3]  = r10::clampf(night, 0.0f, 1.0f);
        lp.amb_ground[3] = r10::clampf(ground_0[0], 0.0f, 0.02f); // Fog density
        lp.warm_tint[3]  = g.deploy_t;

        const Viewport vp = {0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh), 0.0f, 1.0f};
        const Rect sc = {0, 0, static_cast<int32_t>(rw), static_cast<int32_t>(rh)};
        const BufferBinding vb_bind = {vb, 0u};
        const BufferBinding ib_bind = {ib, 0u};

        // 1) Opaque dual-MRT pass (HDR scene + normal_depth + reversed-Z depth)
        {
            ColorTarget cts[2]{};
            cts[0].texture = hdr_tex; cts[0].load = kLoadOpLoad; cts[0].store = kStoreOpStore;
            cts[1].texture = nd_tex;  cts[1].load = kLoadOpLoad; cts[1].store = kStoreOpStore;
            DepthTarget dt{};
            dt.texture = d_tex; dt.load = kLoadOpLoad; dt.store = kStoreOpStore;
            dt.stencil_load = kLoadOpDontCare; dt.stencil_store = kStoreOpDontCare;

            void* pass = gpu.begin_render(cmd, cts, 2u, &dt);
            if (pass) {
                gpu.bind_pipeline(pass, pipe_opaque);
                gpu.set_viewport(pass, &vp);
                gpu.set_scissor(pass, &sc);
                gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                gpu.bind_index(pass, &ib_bind, kIndex32Bit);

                for (uint32_t ci = 0u; ci < cpu.chunk_count; ++ci) {
                    const auto& ch = cpu.chunks[ci];
                    if (ch.bucket != r10_mesh::BUCKET_OPAQUE || ch.index_count == 0u) continue;

                    PartVS pvs{};
                    for (int i = 0; i < 16; ++i) pvs.view_rot[i] = view_mat[i];
                    if (ch.part_id == r10_mesh::PART_HARNESS) {
                        const r10::Vec3 rel = harness_pos - cam_pos;
                        build_col_major_model(harness_rot, {1.0f, 1.0f, 1.0f}, rel, pvs.model);
                        pvs.aero_flex[3] = 0.0f;
                    } else {
                        const r10::Vec3 rel = wing_pos - cam_pos;
                        build_col_major_model(wing_rot, wing_scale, rel, pvs.model);
                        // Gentle upward wingtip bend proportional to G-load & airspeed + stall luffing flutter
                        pvs.aero_flex[0] = r10::clampf((g.lift_g - 0.6f) * 0.14f, -0.05f, 0.24f) * g.deploy_t;
                        pvs.aero_flex[1] = (0.005f + 0.032f * g.stall_factor) * g.deploy_t;
                        pvs.aero_flex[2] = g.sail_billow_phase;
                        pvs.aero_flex[3] = 1.0f;
                    }
                    mul_col_major_mat4(view_proj, pvs.model, pvs.mvp);
                    gpu.push_vs_uniform(cmd, 0u, &pvs, sizeof(pvs));

                    lp.mach_param[2] = static_cast<float>(ch.mat_set);
                    gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(lp));

                    // Bind matching 3 PBR texture slots (t0=base, t1=normal, t2=orm)
                    void* t0 = fallback_white_tex;
                    void* t1 = fallback_white_tex;
                    void* t2 = fallback_white_tex;
                    if (ch.mat_set == r10_mesh::MAT_WING_SAIL) {
                        if (gpu_tex[r10_mesh::TEX_WING_BASECOLOR]) t0 = gpu_tex[r10_mesh::TEX_WING_BASECOLOR];
                        if (gpu_tex[r10_mesh::TEX_WING_NORMAL])    t1 = gpu_tex[r10_mesh::TEX_WING_NORMAL];
                        if (gpu_tex[r10_mesh::TEX_WING_ORM])       t2 = gpu_tex[r10_mesh::TEX_WING_ORM];
                    } else if (ch.mat_set == r10_mesh::MAT_NYLON) {
                        if (gpu_tex[r10_mesh::TEX_NYLON_NORMAL])   t1 = gpu_tex[r10_mesh::TEX_NYLON_NORMAL];
                        if (gpu_tex[r10_mesh::TEX_NYLON_ORM])      t2 = gpu_tex[r10_mesh::TEX_NYLON_ORM];
                    } else if (ch.mat_set == r10_mesh::MAT_ALUMINUM) {
                        if (gpu_tex[r10_mesh::TEX_ALUMINUM_NORMAL]) t1 = gpu_tex[r10_mesh::TEX_ALUMINUM_NORMAL];
                        if (gpu_tex[r10_mesh::TEX_ALUMINUM_ORM])    t2 = gpu_tex[r10_mesh::TEX_ALUMINUM_ORM];
                    }
                    const TextureSamplerBinding tsb[3] = {
                        {t0, sampler_repeat},
                        {t1, sampler_repeat},
                        {t2, sampler_repeat},
                    };
                    gpu.bind_frag_samplers(pass, 0u, tsb, 3u);
                    gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                }
                gpu.end_render(pass);
            }
        }

        // 2) Soft delta-wing ground shadow quad (when within 38 m of terrain for clean landing height cues)
        if (ground_valid && g.agl_m < 38.0f) {
            const float sh_alpha = (1.0f - r10::smoothstep(1.5f, 36.0f, g.agl_m)) * 0.44f * g.deploy_t;
            if (sh_alpha > 0.01f) {
                ColorTarget ct{};
                ct.texture = hdr_tex; ct.load = kLoadOpLoad; ct.store = kStoreOpStore;
                DepthTarget dt{};
                dt.texture = d_tex; dt.load = kLoadOpLoad; dt.store = kStoreOpStore;
                dt.stencil_load = kLoadOpDontCare; dt.stencil_store = kStoreOpDontCare;

                void* pass = gpu.begin_render(cmd, &ct, 1u, &dt);
                if (pass) {
                    gpu.bind_pipeline(pass, pipe_shadow);
                    gpu.set_viewport(pass, &vp);
                    gpu.set_scissor(pass, &sc);
                    gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                    gpu.bind_index(pass, &ib_bind, kIndex32Bit);

                    // Project shadow slightly along sun direction onto terrain surface
                    const float sh_scale = r10::lerpf(0.95f, 1.55f, r10::smoothstep(0.0f, 28.0f, g.agl_m));
                    const r10::Mat3 flat_yaw = r10::basis_from_ypb(g.yaw, 0.0f, 0.0f);
                    const r10::Vec3d sh_pos{g.pos.x, static_cast<double>(ground_y) + 0.08, g.pos.z};
                    const r10::Vec3 rel = sh_pos - cam_pos;

                    PartVS pvs{};
                    for (int i = 0; i < 16; ++i) pvs.view_rot[i] = view_mat[i];
                    build_col_major_model(flat_yaw, {sh_scale * wing_scale.x, 1.0f, sh_scale * wing_scale.z}, rel, pvs.model);
                    mul_col_major_mat4(view_proj, pvs.model, pvs.mvp);
                    gpu.push_vs_uniform(cmd, 0u, &pvs, sizeof(pvs));

                    lp.sky_horizon[3] = sh_alpha;
                    gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(lp));

                    for (uint32_t ci = 0u; ci < cpu.chunk_count; ++ci) {
                        const auto& ch = cpu.chunks[ci];
                        if (ch.bucket == r10_mesh::BUCKET_SHADOW && ch.index_count > 0u) {
                            gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                        }
                    }
                    gpu.end_render(pass);
                }
            }
        }

        // 3) Submit rigid motion vectors to dt.temporal_mv (DLSS/FSR crispness with zero ghosting!)
        if (temporal_mv_svc && temporal_mv_svc->is_active && temporal_mv_svc->submit_rigid_draw
            && temporal_mv_svc->is_active() && mv_vb) {
            auto submit_part_mv = [&](uint32_t part_id, const r10::Vec3d& cur_p, const r10::Mat3& cur_r, const r10::Vec3& cur_s) {
                float model_m[16]{};
                float mvp_m[16]{};
                const r10::Vec3 rel = cur_p - cam_pos;
                build_col_major_model(cur_r, cur_s, rel, model_m);
                mul_col_major_mat4(view_proj, model_m, mvp_m);
                for (uint32_t ci = 0u; ci < cpu.chunk_count; ++ci) {
                    const auto& ch = cpu.chunks[ci];
                    if (ch.bucket != r10_mesh::BUCKET_OPAQUE || ch.part_id != part_id || ch.index_count == 0u) continue;
                    DtTemporalRigidDraw dmv{};
                    dmv.vertex_buffer = mv_vb;
                    dmv.index_buffer = ib;
                    dmv.vertex_offset = 0u;
                    dmv.index_offset = 0u;
                    dmv.vertex_stride = 32u;
                    dmv.index_size = 1u; // 32-bit
                    dmv.index_count = ch.index_count;
                    dmv.first_index = ch.first_index;
                    dmv.base_vertex = 0;
                    dmv.owner_id = 0x52313047u; // "R10G" stable UID
                    dmv.part_id = (part_id << 8u) | ci;
                    dmv.flags = 0u;
                    for (int i = 0; i < 16; ++i) dmv.mvp[i] = mvp_m[i];
                    for (int i = 0; i < 12; ++i) dmv.model_basis[i] = model_m[i];
                    dmv.anchor[0] = cur_p.x;
                    dmv.anchor[1] = cur_p.y;
                    dmv.anchor[2] = cur_p.z;
                    temporal_mv_svc->submit_rigid_draw(&dmv);
                }
            };
            const r10::Vec3 unit{1.0f, 1.0f, 1.0f};
            submit_part_mv(r10_mesh::PART_WING_FRAME, wing_pos, wing_rot, wing_scale);
            submit_part_mv(r10_mesh::PART_HARNESS, harness_pos, harness_rot, unit);
        }
    }

    void reset_motion_history() {}

    void release_gpu() {
        if (!device) return;
        if (pipe_opaque && gpu.release_pipeline) gpu.release_pipeline(device, pipe_opaque);
        if (pipe_shadow && gpu.release_pipeline) gpu.release_pipeline(device, pipe_shadow);
        if (vb && gpu.release_buffer) gpu.release_buffer(device, vb);
        if (mv_vb && gpu.release_buffer) gpu.release_buffer(device, mv_vb);
        if (ib && gpu.release_buffer) gpu.release_buffer(device, ib);
        if (sampler_repeat && gpu.release_sampler) gpu.release_sampler(device, sampler_repeat);
        if (fallback_white_tex && gpu.release_texture) gpu.release_texture(device, fallback_white_tex);
        for (uint32_t i = 0u; i < r10_mesh::kMaxTextures; ++i) {
            if (gpu_tex[i] && gpu.release_texture) gpu.release_texture(device, gpu_tex[i]);
            gpu_tex[i] = nullptr;
        }
        pipe_opaque = pipe_shadow = vb = mv_vb = ib = sampler_repeat = fallback_white_tex = nullptr;
        gpu_uploaded = false;
        device = nullptr;
    }
};

} // namespace r10_gpu
