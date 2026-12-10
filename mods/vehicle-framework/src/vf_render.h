#pragma once
/* Dirt Town Vehicle Framework — Direct SDL3 GPU / D3D12 QH4M Renderer (vf_render.h)
 *
 * Renders all active built-in/custom QH4M v2 framework vehicles (S70 Compact Skid-Steer,
 * Class-1 Baja 1-Seater Buggy, etc.) directly into Dirt Town's HDR scene
 * (R16G16B16A16_FLOAT) + SV_Target1 normal_depth MRT + reversed-Z D32_FLOAT depth buffer,
 * chaining cleanly alongside qh400-helicopter on scene_post_site.
 *
 * Features:
 *   - Multi-blueprint QH4M v2 GPU mesh cache (lazy upload, device-reset safe)
 *   - Direct consumption of ArrangementPose::model_space[] + visible[]
 *   - Exact Dirt Town TyreU_0 pneumatic tyre flattening & sidewall bulge per wheel
 *   - Live 8-zone PaintState remapping + work-light/beacon emissives + ground shadow
 *   - Zero large stack frames (-Wframe-larger-than=3584): all per-part scratch lives in .bss
 */

#include <stddef.h>
#include <stdint.h>

#include "dt_heavy_shaders_api.h"
#include "dt_temporal_mv_api.h"
#include "dt_vehicle_opt_api.h"
#include "vf_lights.h"
#include "vf_math.h"
#include "vf_mesh_format.h"
#include "vf_world.h"
#ifndef VF_NO_EMBEDDED_SHADERS
#include "vf_shaders.h"
#endif

namespace dt_vf_gpu {

#ifdef _WIN32
#define VF_WIN_ABI
#else
#define VF_WIN_ABI __attribute__((ms_abi))
#endif

// Exact SDL3 3.4.16 GPU ABI structs (verified against SDL3/SDL_gpu.h & qh400_render.h)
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
struct GpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(GpuTextureSamplerBinding) == 16);
struct BufferCreateInfo { uint32_t usage, size, props; };
struct TransferBufferCreateInfo { uint32_t usage, size, props; };
struct TransferBufferLocation { void* transfer_buffer; uint32_t offset; };
struct BufferRegion { void* buffer; uint32_t offset, size; };
struct TextureCreateInfo {
    uint32_t type;
    uint32_t format;
    uint32_t usage;
    uint32_t width;
    uint32_t height;
    uint32_t layer_count_or_depth;
    uint32_t num_levels;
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
    uint32_t mip_level;
    uint32_t layer;
    uint32_t x, y, z;
    uint32_t w, h, d;
};
static_assert(sizeof(TextureRegion) == 40);
struct Viewport { float x, y, w, h, min_depth, max_depth; };
struct Rect { int32_t x, y, w, h; };

static constexpr uint32_t kFormatDxil = 8u;
static constexpr uint32_t kTexRgba16F = 29u;
static constexpr uint32_t kTexD32F = 60u;
static constexpr uint32_t kVfFloat3 = 11u;
static constexpr uint32_t kVfUbyte4Norm = 20u;
static constexpr uint32_t kCompareLess = 2u;      // Standard non-reversed Z (shadow atlas [0, 1])
static constexpr uint32_t kCompareGeq = 7u;       // Reversed-Z (main HDR scene)
static constexpr uint32_t kLoadOpLoad = 0u;
static constexpr uint32_t kLoadOpDontCare = 2u;
static constexpr uint32_t kStoreOpStore = 0u;
static constexpr uint32_t kStoreOpDontCare = 1u;
static constexpr uint32_t kBlendZero = 1u;
static constexpr uint32_t kBlendOne = 2u;
static constexpr uint32_t kBlendSrcAlpha = 7u;
static constexpr uint32_t kBlendOneMinusSrcAlpha = 8u;
static constexpr uint32_t kBlendOpAdd = 1u;
static constexpr uint32_t kIndex32Bit = 1u;
static constexpr uint32_t kBufUsageVertex = 1u;
static constexpr uint32_t kBufUsageIndex = 2u;
static constexpr uint32_t kXferUpload = 0u;

// Shader cbuffers matching vf_vehicle.hlsl (16-byte aligned)
struct PartVS {
    float mvp[16];
    float model[16];
    float view_rot[16];
    float veh_params[4]; // x = veh_rel.y (veh_origin_y - cam_world.y), y = wheel_rim_radius_m (0 if non-wheel)
};
static_assert(sizeof(PartVS) == 208);

struct TyreDefVS {
    float flat_plane[4]; // xyz = R_wheel^T * up_world, w = R_tyre - squash_m
    float side_axis[4];  // xyz = axle_local / half_width_m, w = R_tyre
    float bulge_axis[4]; // xyz = axle_local, w = max_squash_m (0 disables)
    float rim_params[4]; // x = rim_radius_m, y = 1 / (R_tyre - rim_radius_m), z = bulge_k, w = live_squash_m
};
static_assert(sizeof(TyreDefVS) == 64);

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
    float dome_light_pos[4];
    float paint_target[4];
    float paint_default[4];
};
static_assert(sizeof(LightPS) == 208);

inline bool light_ps_equal(const LightPS& a, const LightPS& b) {
    const auto* fa = reinterpret_cast<const uint32_t*>(&a);
    const auto* fb = reinterpret_cast<const uint32_t*>(&b);
    for (size_t i = 0u; i < sizeof(LightPS) / sizeof(uint32_t); ++i) {
        if (fa[i] != fb[i]) return false;
    }
    return true;
}

// 3-Cascade CSM Shadow receiving cbuffer matching vf_vehicle.hlsl (register(b2, space3), 256 bytes)
struct ShadowPS {
    float light_view_proj[16];     // +0x00 (64 B): View_0 +0x080 col-major camera-relative Main cascade VP
    float cab_light_view_proj[16]; // +0x40 (64 B): View_0 +0x5F0 col-major camera-relative Cab cascade VP
    float far_light_view_proj[16]; // +0x80 (64 B): View_0 +0x650 col-major camera-relative Far cascade VP
    float shadow0[4];              // +0xC0 (16 B): x=main const bias, y=main slope bias, z=texel_step, w=shadow_strength
    float cab_shadow0[4];          // +0xD0 (16 B): x=main_u_scale, y=cab_enabled, z=cab_const_bias, w=cab_slope_bias
    float cab_shadow_b0[4];        // +0xE0 (16 B): x=cab_z_center, y=cab_z_half_range, z=cab_main_extra_bias, w=shadow_enabled
    float far_shadow0[4];          // +0xF0 (16 B): x=far_enabled, y=far_const_bias, z=far_slope_bias, w=far_u_scale
};
static_assert(sizeof(ShadowPS) == 256);

inline float read_view0_f32(const uint8_t* base, size_t offset) {
    float v = 0.0f;
    __builtin_memcpy(&v, base + offset, sizeof(v));
    return v;
}

inline bool read_view0_mat4_valid(const uint8_t* base, size_t offset, float out[16]) {
    float sum_abs = 0.0f;
    for (int i = 0; i < 16; ++i) {
        const float v = read_view0_f32(base, offset + static_cast<size_t>(i) * sizeof(float));
        if (!dt_vf::isfinite_f(v)) {
            for (int k = 0; k < 16; ++k) out[k] = 0.0f;
            return false;
        }
        out[i] = v;
        if (i < 12) sum_abs += dt_vf::absf(v);
    }
    return (sum_abs > 1e-8f) && (dt_vf::absf(out[15]) > 1e-6f);
}

/* Build validated 256-byte ShadowPS uniform from live Dirt Town View_0 bytes (identical offsets on 27184849 & 27140130).
 * Pure freestanding helper — directly unit-tested under host ASan+UBSan! */
inline ShadowPS build_shadow_ps_from_view0(const uint8_t* view_bytes, bool shadow_enabled) {
    ShadowPS out{};
    if (!view_bytes || !shadow_enabled) return out;

    if (!read_view0_mat4_valid(view_bytes, 0x080u, out.light_view_proj)) {
        return ShadowPS{};
    }

    const float raw_texel_step = read_view0_f32(view_bytes, 0x11Cu);
    const float raw_strength   = read_view0_f32(view_bytes, 0x12Cu);
    const float raw_main_cbias = read_view0_f32(view_bytes, 0x180u);
    const float raw_main_sbias = read_view0_f32(view_bytes, 0x184u);

    const float raw_main_u_scale = read_view0_f32(view_bytes, 0x630u);
    const float raw_cab_enabled  = read_view0_f32(view_bytes, 0x634u);
    const float raw_cab_cbias    = read_view0_f32(view_bytes, 0x638u);
    const float raw_cab_sbias    = read_view0_f32(view_bytes, 0x63Cu);

    const float raw_cab_z_center = read_view0_f32(view_bytes, 0x640u);
    const float raw_cab_z_half   = read_view0_f32(view_bytes, 0x644u);
    const float raw_cab_extra    = read_view0_f32(view_bytes, 0x648u);

    const float raw_far_enabled  = read_view0_f32(view_bytes, 0x690u);
    const float raw_far_cbias    = read_view0_f32(view_bytes, 0x694u);
    const float raw_far_sbias    = read_view0_f32(view_bytes, 0x698u);
    const float raw_far_u_scale  = read_view0_f32(view_bytes, 0x69Cu);

    const float main_cbias = dt_vf::isfinite_f(raw_main_cbias) ? dt_vf::clampf(raw_main_cbias, 0.0f, 0.05f) : 0.0005f;
    const float main_sbias = dt_vf::isfinite_f(raw_main_sbias) ? dt_vf::clampf(raw_main_sbias, 0.0f, 0.05f) : 0.0010f;
    const float texel_step = (dt_vf::isfinite_f(raw_texel_step) && raw_texel_step > 1e-6f && raw_texel_step <= 0.05f)
        ? raw_texel_step : (1.0f / 2048.0f);
    const float strength   = dt_vf::isfinite_f(raw_strength) ? dt_vf::clampf(raw_strength, 0.0f, 1.0f) : 0.0f;

    out.shadow0[0] = main_cbias;
    out.shadow0[1] = main_sbias;
    out.shadow0[2] = texel_step;
    out.shadow0[3] = strength;

    const bool main_u_valid = dt_vf::isfinite_f(raw_main_u_scale) && raw_main_u_scale >= 0.05f && raw_main_u_scale <= 1.0f;
    const float main_u_scale = main_u_valid ? raw_main_u_scale : 1.0f;

    bool cab_ok = main_u_valid && (main_u_scale <= 0.501f)
        && dt_vf::isfinite_f(raw_cab_enabled) && (raw_cab_enabled > 0.5f)
        && dt_vf::isfinite_f(raw_cab_z_center) && (raw_cab_z_center >= -0.5f && raw_cab_z_center <= 1.5f)
        && dt_vf::isfinite_f(raw_cab_z_half) && (raw_cab_z_half > 1e-5f && raw_cab_z_half <= 2.0f);
    if (cab_ok) {
        cab_ok = read_view0_mat4_valid(view_bytes, 0x5F0u, out.cab_light_view_proj);
    }

    out.cab_shadow0[0] = main_u_scale;
    out.cab_shadow0[1] = cab_ok ? 1.0f : 0.0f;
    out.cab_shadow0[2] = dt_vf::isfinite_f(raw_cab_cbias) ? dt_vf::clampf(raw_cab_cbias, 0.0f, 0.05f) : 0.0003f;
    out.cab_shadow0[3] = dt_vf::isfinite_f(raw_cab_sbias) ? dt_vf::clampf(raw_cab_sbias, 0.0f, 0.05f) : 0.0006f;

    out.cab_shadow_b0[0] = cab_ok ? raw_cab_z_center : 0.5f;
    out.cab_shadow_b0[1] = cab_ok ? raw_cab_z_half : 0.0f;
    out.cab_shadow_b0[2] = dt_vf::isfinite_f(raw_cab_extra) ? dt_vf::clampf(raw_cab_extra, 0.0f, 0.05f) : 0.0f;
    out.cab_shadow_b0[3] = 1.0f; // Main shadow matrix validated & enabled

    bool far_ok = dt_vf::isfinite_f(raw_far_enabled) && (raw_far_enabled > 0.5f)
        && dt_vf::isfinite_f(raw_far_u_scale) && (raw_far_u_scale >= 0.02f && raw_far_u_scale <= 1.0f);
    if (far_ok) {
        far_ok = read_view0_mat4_valid(view_bytes, 0x650u, out.far_light_view_proj);
    }

    out.far_shadow0[0] = far_ok ? 1.0f : 0.0f;
    out.far_shadow0[1] = dt_vf::isfinite_f(raw_far_cbias) ? dt_vf::clampf(raw_far_cbias, 0.0f, 0.05f) : 0.0008f;
    out.far_shadow0[2] = dt_vf::isfinite_f(raw_far_sbias) ? dt_vf::clampf(raw_far_sbias, 0.0f, 0.05f) : 0.0015f;
    out.far_shadow0[3] = far_ok ? raw_far_u_scale : 0.0f;

    return out;
}

// Multi-vehicle cab display panel_mode values packed into CabDisplayPS::disp0[3] (profile * 2 + subpanel):
// avoids float32 mantissa bit-packing pressure while keeping redline_rpm_u14 exact in disp2[1] bits 8..21.
static constexpr float kCabPanelS70Digital   = 0.0f;
static constexpr float kCabPanelS70Analog    = 1.0f;
static constexpr float kCabPanelTx240Digital = 2.0f;
static constexpr float kCabPanelTx240Analog  = 3.0f;
static constexpr float kCabPanelBajaDigital  = 4.0f;

// Live cab instrumentation cbuffer matching vf_cab_display.hlsl (64 bytes, 16-byte aligned)
struct CabDisplayPS {
    float disp0[4]; // x=rpm_norm, y=rpm_raw, z=speed_kmh, w=panel_mode (0/1=S70, 2/3=TX240, 4=Baja)
    float disp1[4]; // S70: bkt/hyd/boom/pitch; TX240: cut/hyd/boom/depth; Baja: boost/tyre_kpa/winch_frac/tension
    float disp2[4]; // x=range_or_gear, y=flags_u8|(redline_u14<<8), z=fuel_or_conv, w=coolant_or_elev_or_winch_m
    float disp3[4]; // x=backlight_gain, y=time_s, z=engine_running, w=aspect_ratio
};
static_assert(sizeof(CabDisplayPS) == 64);

using BindFragmentSamplersFn = void (VF_WIN_ABI *)(void* pass, uint32_t first_slot,
                                                   const GpuTextureSamplerBinding* bindings,
                                                   uint32_t num_bindings);

struct SdlGpuApi {
    void* (VF_WIN_ABI *create_buffer)(void* dev, const BufferCreateInfo*);
    void  (VF_WIN_ABI *release_buffer)(void* dev, void* buf);
    void* (VF_WIN_ABI *create_xfer)(void* dev, const TransferBufferCreateInfo*);
    void  (VF_WIN_ABI *release_xfer)(void* dev, void* xfer);
    void* (VF_WIN_ABI *map_xfer)(void* dev, void* xfer, bool cycle);
    void  (VF_WIN_ABI *unmap_xfer)(void* dev, void* xfer);
    void* (VF_WIN_ABI *begin_copy)(void* cmd);
    void  (VF_WIN_ABI *upload_buf)(void* copy_pass, const TransferBufferLocation*, const BufferRegion*, bool cycle);
    void  (VF_WIN_ABI *end_copy)(void* copy_pass);
    void* (VF_WIN_ABI *create_shader)(void* dev, const ShaderInfo*);
    void  (VF_WIN_ABI *release_shader)(void* dev, void* shader);
    void* (VF_WIN_ABI *create_pipeline)(void* dev, const GraphicsPipelineInfo*);
    void  (VF_WIN_ABI *release_pipeline)(void* dev, void* pipe);
    void* (VF_WIN_ABI *begin_render)(void* cmd, const ColorTarget*, uint32_t num_color, const DepthTarget*);
    void  (VF_WIN_ABI *end_render)(void* pass);
    void  (VF_WIN_ABI *bind_pipeline)(void* pass, void* pipe);
    void  (VF_WIN_ABI *bind_vertex)(void* pass, uint32_t first_slot, const BufferBinding*, uint32_t count);
    void  (VF_WIN_ABI *bind_index)(void* pass, const BufferBinding*, uint32_t index_size);
    void  (VF_WIN_ABI *set_viewport)(void* pass, const Viewport*);
    void  (VF_WIN_ABI *set_scissor)(void* pass, const Rect*);
    void  (VF_WIN_ABI *push_vs_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (VF_WIN_ABI *push_ps_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (VF_WIN_ABI *draw_indexed)(void* pass, uint32_t num_idx, uint32_t num_inst, uint32_t first_idx, int32_t v_off, uint32_t first_inst);
    // Verified SDL3 GPU texture upload & fence thunks (for Forward Station custom vehicle cards)
    void* (VF_WIN_ABI *create_texture)(void* dev, const TextureCreateInfo*);
    void  (VF_WIN_ABI *release_texture)(void* dev, void* tex);
    void* (VF_WIN_ABI *acquire_cmd)(void* dev);
    void  (VF_WIN_ABI *upload_to_texture)(void* copy_pass, const TextureTransferInfo*, const TextureRegion*, bool cycle);
    void  (VF_WIN_ABI *generate_mipmaps)(void* cmd, void* tex);
    void* (VF_WIN_ABI *submit_and_fence)(void* cmd);
    bool  (VF_WIN_ABI *wait_fences)(void* dev, bool wait_all, void* const* fences, uint32_t num_fences);
    void  (VF_WIN_ABI *release_fence)(void* dev, void* fence);
    // Optional fragment sampler binding thunk (SDL_BindGPUFragmentSamplers) for 3-cascade CSM shadows
    BindFragmentSamplersFn bind_fragment_samplers = nullptr;
};

// Pure-math column-major 4x4 helpers (matching Dirt Town View_0 & qh400_render.h)
inline void build_col_major_model(const dt_vf::Mat3& r, const dt_vf::Vec3& s, const dt_vf::Vec3& t, float out[16]) {
    out[0]  = r.m[0] * s.x; out[1]  = r.m[3] * s.x; out[2]  = r.m[6] * s.x; out[3]  = 0.0f;
    out[4]  = r.m[1] * s.y; out[5]  = r.m[4] * s.y; out[6]  = r.m[7] * s.y; out[7]  = 0.0f;
    out[8]  = r.m[2] * s.z; out[9]  = r.m[5] * s.z; out[10] = r.m[8] * s.z; out[11] = 0.0f;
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

/* Compute exact Dirt Town TyreDefVS parameters for a single wheel part.
 * Pure freestanding helper — directly unit-tested under host ASan+UBSan!
 * Computes squash/bulge from RELATIVE pressure ratio (tyre_pressure_bar / nominal_pressure_bar)
 * where S70 nominal = 2.20 bar (310/220/140 kPa -> 1.41/1.00/0.64) and Buggy nominal = 1.15 bar
 * (160/115/85 kPa -> 1.39/1.00/0.74), giving 3 clearly distinct profiles on EVERY vehicle! */
inline TyreDefVS compute_wheel_tyre_uniform(
    const dt_vf::Mat3& wheel_world_rot,
    float wheel_radius_m,
    float wheel_width_m,
    float tyre_pressure_bar,
    float wheel_susp_comp,
    bool grounded,
    float nominal_pressure_bar = 2.20f) {
    TyreDefVS u{};
    if (wheel_radius_m < 0.15f || wheel_width_m < 0.08f) return u;

    // Derive rim radius and sidewall compliance from live tyre geometry & relative pressure ratio:
    //   S70 10-16.5 HD tyre (R=0.3655m, nom=2.20 bar): rim=0.1883m; 310/220/140 kPa -> firm / normal / mud bulge
    //   Baja 29" beadlock (R=0.3650m, nom=1.15 bar):   rim=0.1900m; 160/115/85 kPa  -> firm road / baja / wide desert bulge
    const float rim_r = (dt_vf::absf(wheel_radius_m - 0.3655f) < 0.015f)
        ? 0.189f
        : dt_vf::clampf(wheel_radius_m * 0.515f, 0.12f, wheel_radius_m - 0.08f);
    const float sidewall_h = dt_vf::maxf(wheel_radius_m - rim_r, 0.05f);
    const float half_w = dt_vf::maxf(wheel_width_m * 0.5f, 0.05f);

    const float nom_bar = dt_vf::maxf(nominal_pressure_bar, 0.35f);
    const float ratio = dt_vf::clampf(tyre_pressure_bar / nom_bar, 0.45f, 1.80f);
    float static_sag = 0.036f;
    float max_squash = 0.062f;
    if (ratio <= 0.84f) {
        // Aired-down wide desert/mud contact patch (S70 140 kPa = 0.64, Buggy 85 kPa = 0.74)
        const float t = dt_vf::clampf((0.84f - ratio) / 0.25f, 0.0f, 1.0f);
        static_sag = dt_vf::lerpf(0.048f, 0.058f, t);
        max_squash = dt_vf::lerpf(0.076f, 0.090f, t);
    } else if (ratio >= 1.18f) {
        // Firm haul/road pressure (S70 310 kPa = 1.41, Buggy 160 kPa = 1.39)
        const float t = dt_vf::clampf((ratio - 1.18f) / 0.30f, 0.0f, 1.0f);
        static_sag = dt_vf::lerpf(0.028f, 0.022f, t);
        max_squash = dt_vf::lerpf(0.046f, 0.038f, t);
    } else {
        // Nominal working pressure (ratio ~ 1.0)
        const float t = dt_vf::clampf((ratio - 0.84f) / 0.34f, 0.0f, 1.0f);
        static_sag = dt_vf::lerpf(0.044f, 0.030f, t);
        max_squash = dt_vf::lerpf(0.070f, 0.050f, t);
    }
    // Scale proportionally for smaller/larger tyres relative to S70 0.425 m baseline
    const float r_scale = dt_vf::clampf(wheel_radius_m / 0.425f, 0.65f, 1.35f);
    static_sag *= r_scale;
    max_squash *= r_scale;

    float live_squash = 0.0f;
    if (grounded) {
        const float comp_norm = dt_vf::clampf(wheel_susp_comp, 0.0f, 1.0f);
        live_squash = dt_vf::clampf(static_sag * (0.65f + 1.15f * comp_norm), 0.0f, max_squash);
    }

    // Transform world +Y up into wheel-local space so rolling wheel always flattens at bottom
    const dt_vf::Vec3 up_local = dt_vf::normalize_or(wheel_world_rot.mul_transpose({0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
    u.flat_plane[0] = up_local.x;
    u.flat_plane[1] = up_local.y;
    u.flat_plane[2] = up_local.z;
    u.flat_plane[3] = wheel_radius_m - live_squash;

    u.side_axis[0] = 1.0f / half_w;
    u.side_axis[1] = 0.0f;
    u.side_axis[2] = 0.0f;
    u.side_axis[3] = wheel_radius_m;

    u.bulge_axis[0] = 1.0f;
    u.bulge_axis[1] = 0.0f;
    u.bulge_axis[2] = 0.0f;
    u.bulge_axis[3] = (live_squash > 1e-4f) ? max_squash : 0.0f;

    u.rim_params[0] = rim_r;
    u.rim_params[1] = 1.0f / sidewall_h;
    u.rim_params[2] = 0.60f;
    u.rim_params[3] = live_squash;
    return u;
}

inline bool is_paint_modified(const dt_vf::PaintProfileDef& def, const dt_vf::PaintState& st, uint8_t area_idx) {
    if (area_idx >= def.area_count || area_idx >= st.area_count || area_idx >= dt_vf::kMaxPaintAreas) return false;
    const auto& cur = st.colors[area_idx];
    const auto& d = def.areas[area_idx].default_rgb;
    const float l1 = dt_vf::absf(cur.r - d.r) + dt_vf::absf(cur.g - d.g) + dt_vf::absf(cur.b - d.b);
    return l1 >= 0.020f;
}

// C++20 safe accessors: automatically adopt display_ground_y()/display_wheel_comp(i) once present on VehicleInstance.
template <typename VehicleT>
inline float vehicle_display_ground_y(const VehicleT& v) {
    if constexpr (requires { v.display_ground_y(); }) {
        return v.display_ground_y();
    } else {
        return v.last_ground_y;
    }
}

template <typename VehicleT>
inline float vehicle_display_wheel_comp(const VehicleT& v, uint32_t idx) {
    if constexpr (requires { v.display_wheel_comp(idx); }) {
        return v.display_wheel_comp(idx);
    } else {
        return (idx < 4u) ? v.last_wheel_comp[idx] : 0.0f;
    }
}

/* Pack bits 0..7 indicator flags + bits 8..21 blueprint redline RPM (clamped 500..16000) for vf_cab_display.hlsl. */
inline float pack_cab_display_flags_and_redline(uint32_t low8_flags, const dt_vf::VehicleBlueprint& bp) {
    const bool has_panel_rl = (bp.cab_display.has_right_digital || bp.cab_display.has_left_analog)
        && (bp.cab_display.redline_rpm > 100.0f);
    const float rl_f = has_panel_rl ? bp.cab_display.redline_rpm : bp.redline_rpm;
    const uint32_t redline_u = static_cast<uint32_t>(dt_vf::clampf(rl_f, 500.0f, 16000.0f) + 0.5f);
    const uint32_t packed = (low8_flags & 0xFFu) | ((redline_u & 0x3FFFu) << 8u);
    return static_cast<float>(packed);
}

/* Render-side engine running check matching seat-driven local state and replicated net_flags bit 0 remotely. */
inline bool is_vehicle_engine_running_for_render(const dt_vf::VehicleInstance& v) {
    if (v.engine_flooded) return false;
    return v.engine_running || ((v.net_flags & dt_vf::kVfStateFlagRunning) != 0u);
}

/* Build declarative VfLightEvalInput from live VehicleInstance + VehicleBlueprint state.
 * Shared by vf_render.h (volumetric cones / lens glows) and plugin_main.cpp (Lights_0 collector). */
inline dt_vf::VfLightEvalInput build_vehicle_light_eval_input(
    const dt_vf::VehicleInstance& v,
    const dt_vf::VehicleBlueprint& bp,
    bool occupied_local,
    float night_factor
) {
    dt_vf::VfLightEvalInput in{};
    in.light_mode = v.op.light_mode;
    in.high_beam_on = (bp.meta.has_cap(dt_vf::kCapRoofLightbar)
                       && ((v.pose.module_mask & 0x04u) != 0u)) ? 1u : 0u;
    in.engine_running = is_vehicle_engine_running_for_render(v) ? 1u : 0u;
    in.braking = (v.controls.brake > 0.12f || v.controls.handbrake > 0.50f) ? 1u : 0u;
    in.reversing = (v.controls.reverse_gear != 0u) ? 1u : 0u;
    in.door_open = (bp.meta.has_cap(dt_vf::kCapCabDoor) && v.op.door_open_target != 0u) ? 1u : 0u;
    in.cab_camera = (occupied_local && v.cab_camera) ? 1u : 0u;
    in.module_mask = v.pose.module_mask;
    in.night_factor = dt_vf::clampf(night_factor, 0.0f, 1.0f);
    in.beacon_clock_s = v.op.beacon_clock_s;
    in.beacon_phase_rad = v.op.beacon_phase_rad;
    in.has_to_eye = 0u;
    return in;
}

inline bool is_baja_cab_display_bp(const dt_vf::VehicleBlueprint& bp) {
    return dt_vf::cstr_eq(bp.id, "dt_buggy_maverick");
}

/* Pack live S70 telemetry into CabDisplayPS for both the Right A-Pillar Digital Monitor (panel 0)
 * and Left A-Pillar Analog Gauge Pod (panel 1). Freestanding & host unit-tested! */
inline CabDisplayPS compute_s70_cab_display_uniform(
    const dt_vf::VehicleInstance& v,
    const dt_vf::VehicleBlueprint& bp,
    float panel_mode,
    float aspect_ratio,
    float night,
    uint32_t sim_tick
) {
    CabDisplayPS u{};
    const bool eng_on = is_vehicle_engine_running_for_render(v);
    const float rpm_span = dt_vf::maxf(100.0f, bp.redline_rpm - bp.idle_rpm);
    const float rpm_cap  = dt_vf::maxf(bp.redline_rpm * 1.15f, 3200.0f);
    const float rpm_raw  = v.engine_flooded ? 0.0f : dt_vf::clampf(v.current_rpm, 0.0f, rpm_cap);
    const float rpm_norm = (eng_on || rpm_raw > 1.0f)
        ? dt_vf::clampf((rpm_raw - bp.idle_rpm) / rpm_span, 0.0f, 1.0f) : 0.0f;
    const float speed_kmh = dt_vf::clampf(v.current_speed_mps * 3.6f, 0.0f, 99.0f);

    const bool has_bucket = (v.pose.module_mask & 0x04u) != 0u;
    const float cap_m3 = (bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.bucket_capacity_m3 > 0.05f)
        ? bp.collision.cutting_edge.bucket_capacity_m3 : 0.38f;
    const float bkt_load = has_bucket ? dt_vf::clampf(v.bucket_load_m3 / cap_m3, 0.0f, 1.0f) : 0.0f;
    const float hyd_cmd  = dt_vf::maxf(dt_vf::absf(v.controls.actuator_cmd[0]), dt_vf::absf(v.controls.actuator_cmd[1]));
    const float hyd_load = dt_vf::clampf(
        dt_vf::maxf(v.anim.hydraulic_load_out,
                    dt_vf::maxf(v.last_tool_dig_load * 0.90f,
                                dt_vf::maxf(hyd_cmd * 0.72f, v.hyd_relief_active ? 1.0f : 0.0f))),
        0.0f, 1.0f);
    const float boom_min = (bp.anim_rig.actuator_count > 0u) ? bp.anim_rig.actuators[0].min_val : -0.16f;
    const float boom_max = (bp.anim_rig.actuator_count > 0u) ? bp.anim_rig.actuators[0].max_val : 1.01f;
    const float boom_norm = dt_vf::clampf(
        (v.anim.actuator_val[0] - boom_min) / dt_vf::maxf(boom_max - boom_min, 0.1f), 0.0f, 1.0f);
    const float bkt_pitch = v.last_has_cutting_edge ? v.last_bucket_world_pitch_rad
                                                    : (v.anim.actuator_val[1] - v.anim.actuator_val[0]);

    uint32_t flags = 0u;
    if (v.op.hydraulics_interlocked != 0u) flags |= (1u << 0);
    if (v.op.boom_float != 0u)             flags |= (1u << 1);
    if (v.op.auto_level != 0u)             flags |= (1u << 2);
    if (v.controls.handbrake > 0.5f)       flags |= (1u << 3);
    if (v.op.light_mode >= 1u)             flags |= (1u << 4);
    if (v.controls.reverse_gear != 0u)     flags |= (1u << 5);
    if ((v.pose.module_mask & 0x04u) == 0u) flags |= (1u << 6); // Pallet Forks mounted
    if (v.op.light_mode >= 2u)             flags |= (1u << 7); // Roof beacon active

    u.disp0[0] = rpm_norm;
    u.disp0[1] = rpm_raw;
    u.disp0[2] = speed_kmh;
    u.disp0[3] = panel_mode;
    u.disp1[0] = bkt_load;
    u.disp1[1] = hyd_load;
    u.disp1[2] = boom_norm;
    u.disp1[3] = bkt_pitch;
    u.disp2[0] = static_cast<float>(v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u);
    u.disp2[1] = pack_cab_display_flags_and_redline(flags, bp);
    u.disp2[2] = 0.82f;
    u.disp2[3] = dt_vf::clampf(0.46f + 0.18f * rpm_norm + 0.14f * hyd_load, 0.25f, 0.88f);
    u.disp3[0] = dt_vf::lerpf(1.18f, 1.48f, dt_vf::clampf(night, 0.0f, 1.0f));
    u.disp3[1] = static_cast<float>(sim_tick) * (1.0f / 60.0f);
    u.disp3[2] = eng_on ? 1.0f : 0.0f;
    u.disp3[3] = aspect_ratio;
    return u;
}

/* Build live 64-byte CabDisplayPS uniform for STRATA TX240 digital monitor (panel 2) & analog pod (panel 3). */
inline CabDisplayPS compute_tx240_cab_display_uniform(
    const dt_vf::VehicleInstance& v,
    const dt_vf::VehicleBlueprint& bp,
    float panel_mode,
    float aspect_ratio,
    float night,
    uint32_t sim_tick
) {
    CabDisplayPS u{};
    // Accept either subpanel (0=dig, 1=ana) or explicit profile-encoded mode (2=TX240 dig, 3=TX240 ana).
    const float eff_mode = (panel_mode >= 1.5f)
        ? panel_mode
        : ((panel_mode >= 0.5f) ? kCabPanelTx240Analog : kCabPanelTx240Digital);
    const bool is_digital = (eff_mode < 2.5f);

    const bool eng_on = is_vehicle_engine_running_for_render(v);
    const float rpm_span = dt_vf::maxf(100.0f, bp.redline_rpm - bp.idle_rpm);
    const float rpm_raw  = v.engine_flooded ? 0.0f : dt_vf::clampf(v.current_rpm, 0.0f, bp.redline_rpm * 1.05f);
    const float rpm_norm = (eng_on || rpm_raw > 1.0f)
        ? dt_vf::clampf((rpm_raw - bp.idle_rpm) / rpm_span, 0.0f, 1.0f) : 0.0f;
    const float speed_kmh = dt_vf::clampf(v.current_speed_mps * 3.6f, 0.0f, 99.0f);
    const float cut_load = dt_vf::clampf(v.trencher.cut_load_norm, 0.0f, 1.0f);
    const float hyd_load = dt_vf::clampf(
        dt_vf::maxf(v.anim.hydraulic_load_out, dt_vf::maxf(cut_load, v.hyd_relief_active ? 1.0f : 0.0f)),
        0.0f, 1.0f);
    const float boom_span = dt_vf::maxf(0.1f, dt_vf::tx240_cfg::kBoomPitchMaxRad - dt_vf::tx240_cfg::kBoomPitchMinRad);
    const float boom_norm = dt_vf::clampf(
        (v.anim.actuator_val[0] - dt_vf::tx240_cfg::kBoomPitchMinRad) / boom_span, 0.0f, 1.0f);
    const float depth_norm = dt_vf::clampf(v.trencher.live_trench_depth_m / 2.20f, 0.0f, 1.0f);

    uint32_t flags = 0u;
    if (v.op.hydraulics_interlocked != 0u)   flags |= (1u << 0); // LOCK
    if (v.trencher.depth_hold_enabled != 0u) flags |= (1u << 1); // DEPTH
    if (v.trencher.chain_mode != 0u)         flags |= (1u << 2); // CHAIN active (Cut or Reverse)
    if (v.controls.handbrake > 0.5f)         flags |= (1u << 3); // Park brake
    if (v.op.light_mode >= 1u)               flags |= (1u << 4); // Worklights ON
    if (v.controls.reverse_gear != 0u)       flags |= (1u << 5); // Reverse gear
    if (v.trencher.sawing_rock != 0u)        flags |= (1u << 6); // Rock-sawing active
    if (v.op.light_mode >= 2u)               flags |= (1u << 7); // Roof amber beacon active

    u.disp0[0] = rpm_norm;
    u.disp0[1] = rpm_raw;
    u.disp0[2] = speed_kmh;
    u.disp0[3] = eff_mode;
    u.disp1[0] = cut_load;
    u.disp1[1] = hyd_load;
    u.disp1[2] = boom_norm;
    u.disp1[3] = depth_norm;
    u.disp2[0] = static_cast<float>(v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u);
    u.disp2[1] = pack_cab_display_flags_and_redline(flags, bp);

    if (is_digital) {
        // Pack conveyor direction (0=OFF, 1=LEFT +X, 2=RIGHT -X), running state, and +/-0.55m shift into disp2[2].
        const uint32_t conv_code = (v.trencher.conveyor_dir > 0) ? 1u
                                 : ((v.trencher.conveyor_dir < 0) ? 2u : 0u);
        const bool conv_running = (v.trencher.conveyor_dir != 0)
            && (dt_vf::absf(v.trencher.conveyor_speed_mps) > 0.15f);
        // Vehicle +X is driver-left, so +0.55 m maps to 0.0 (screen left) and -0.55 m maps to 1.0 (screen right).
        const float shift_lim = dt_vf::maxf(dt_vf::tx240_cfg::kConveyorShiftLimitM, 0.10f);
        const float conv_shift_01 = dt_vf::clampf(0.5f - v.anim.actuator_val[4] / (2.0f * shift_lim), 0.0f, 1.0f);
        u.disp2[2] = (conv_running ? 16.0f : 0.0f) + static_cast<float>(conv_code) * 4.0f + conv_shift_01;

        // Pack cab elevation [0..1] + crumber stowed (+2) + chain reverse (+4) + boom refused (+8) into disp2[3].
        const float cab_elev_01 = dt_vf::clampf(
            v.display_cab_elev_m() / dt_vf::maxf(dt_vf::tx240_cfg::kCabElevationMaxM, 0.10f), 0.0f, 1.0f);
        const bool chain_rev = (v.trencher.chain_mode == static_cast<uint8_t>(dt_vf::TrencherChainMode::Reverse));
        u.disp2[3] = (v.trencher.boom_refused != 0u ? 8.0f : 0.0f)
                   + (chain_rev ? 4.0f : 0.0f)
                   + (v.trencher.crumber_stowed != 0u ? 2.0f : 0.0f)
                   + cab_elev_01;
    } else {
        u.disp2[2] = 0.86f;
        u.disp2[3] = dt_vf::clampf(0.48f + 0.16f * rpm_norm + 0.22f * cut_load, 0.25f, 0.92f);
    }

    u.disp3[0] = dt_vf::lerpf(1.18f, 1.48f, dt_vf::clampf(night, 0.0f, 1.0f));
    u.disp3[1] = static_cast<float>(sim_tick) * (1.0f / 60.0f);
    u.disp3[2] = eng_on ? 1.0f : 0.0f;
    u.disp3[3] = aspect_ratio;
    return u;
}

/* Build live 64-byte CabDisplayPS uniform for Class-1 Baja Buggy Motorsport Digital Dash (panel 4). */
inline CabDisplayPS compute_baja_cab_display_uniform(
    const dt_vf::VehicleInstance& v,
    const dt_vf::VehicleBlueprint& bp,
    float aspect_ratio,
    float night,
    uint32_t sim_tick
) {
    CabDisplayPS u{};
    const bool eng_on = is_vehicle_engine_running_for_render(v);
    const float idle_rpm = (bp.idle_rpm > 100.0f) ? bp.idle_rpm : 1150.0f;
    const float redline  = (bp.redline_rpm > idle_rpm + 100.0f) ? bp.redline_rpm : 8100.0f;
    const float rpm_span = dt_vf::maxf(100.0f, redline - idle_rpm);
    const float rpm_raw  = v.engine_flooded ? 0.0f : dt_vf::clampf(v.current_rpm, 0.0f, redline * 1.05f);
    const float rpm_norm = (eng_on || rpm_raw > 1.0f)
        ? dt_vf::clampf((rpm_raw - idle_rpm) / rpm_span, 0.0f, 1.0f) : 0.0f;
    const float speed_kmh = dt_vf::clampf(v.current_speed_mps * 3.6f, 0.0f, 199.0f);
    const float boost_norm = eng_on ? dt_vf::clampf(v.last_boost_norm, 0.0f, 1.0f) : 0.0f;
    const float tyre_kpa = dt_vf::clampf(v.undercarriage.tyre_pressure_bar * 100.0f, 0.0f, 350.0f);

    const bool winch_on = (v.chain.winch_attached != 0u);
    const float winch_len_m = winch_on ? dt_vf::clampf(v.chain.winch_cable_len_m, 0.0f, 99.0f) : 0.0f;
    const float winch_frac  = winch_on ? dt_vf::clampf(v.chain.winch_cable_len_m / 20.0f, 0.0f, 1.0f) : 0.0f;
    const float winch_tens  = winch_on ? dt_vf::clampf(v.chain.last_tension_n / 16000.0f, 0.0f, 1.0f) : 0.0f;

    uint32_t gear_code = 0u; // 0=N, 1..4=Virtual Gears, 5=LO, 6=R
    if (v.controls.reverse_gear != 0u) {
        gear_code = 6u;
    } else if (v.controls.low_range != 0u) {
        gear_code = 5u;
    } else if (v.current_speed_mps < 0.20f && v.controls.throttle < 0.05f) {
        gear_code = 0u;
    } else if (v.prev_buggy_vgear >= 1u && v.prev_buggy_vgear <= 4u) {
        gear_code = v.prev_buggy_vgear;
    } else {
        const float g1 = (bp.powertrain_audio.virtual_gear_speeds_mps[0] > 0.5f)
            ? bp.powertrain_audio.virtual_gear_speeds_mps[0] : 6.5f;
        const float g2 = (bp.powertrain_audio.virtual_gear_speeds_mps[1] > g1)
            ? bp.powertrain_audio.virtual_gear_speeds_mps[1] : 14.0f;
        const float g3 = (bp.powertrain_audio.virtual_gear_speeds_mps[2] > g2)
            ? bp.powertrain_audio.virtual_gear_speeds_mps[2] : 22.0f;
        gear_code = (v.current_speed_mps < g1) ? 1u
                  : ((v.current_speed_mps < g2) ? 2u
                  : ((v.current_speed_mps < g3) ? 3u : 4u));
    }

    uint32_t flags = 0u;
    if (v.controls.brake > 0.12f || v.controls.handbrake > 0.50f) flags |= (1u << 0); // BRK
    if (v.op.light_mode >= 1u)                                    flags |= (1u << 1); // LGT
    if (v.op.roof_lightbar_on != 0u)                              flags |= (1u << 2); // BAR
    if (winch_on)                                                 flags |= (1u << 3); // WNC
    if (v.controls.low_range != 0u)                               flags |= (1u << 4); // LO
    if (v.controls.reverse_gear != 0u)                            flags |= (1u << 5); // R
    if (rpm_raw >= redline * 0.91f)                               flags |= (1u << 6); // Shift flash
    if (v.controls.handbrake > 0.50f)                             flags |= (1u << 7); // Handbrake

    u.disp0[0] = rpm_norm;
    u.disp0[1] = rpm_raw;
    u.disp0[2] = speed_kmh;
    u.disp0[3] = kCabPanelBajaDigital;
    u.disp1[0] = boost_norm;
    u.disp1[1] = tyre_kpa;
    u.disp1[2] = winch_frac;
    u.disp1[3] = winch_tens;
    u.disp2[0] = static_cast<float>(gear_code);
    u.disp2[1] = pack_cab_display_flags_and_redline(flags, bp);
    u.disp2[2] = 0.84f;
    u.disp2[3] = winch_len_m;
    u.disp3[0] = dt_vf::lerpf(1.15f, 1.52f, dt_vf::clampf(night, 0.0f, 1.0f));
    u.disp3[1] = static_cast<float>(sim_tick) * (1.0f / 60.0f);
    u.disp3[2] = eng_on ? 1.0f : 0.0f;
    u.disp3[3] = aspect_ratio;
    return u;
}

/* Unified cab display uniform dispatcher driven by blueprint capability / vehicle profile. */
inline CabDisplayPS compute_cab_display_uniform(
    const dt_vf::VehicleInstance& v,
    const dt_vf::VehicleBlueprint& bp,
    float panel_mode,
    float aspect_ratio,
    float night,
    uint32_t sim_tick
) {
    if (bp.meta.has_cap(dt_vf::kCapDepthHold)) {
        return compute_tx240_cab_display_uniform(v, bp, panel_mode, aspect_ratio, night, sim_tick);
    }
    if (is_baja_cab_display_bp(bp) || panel_mode >= 3.5f) {
        return compute_baja_cab_display_uniform(v, bp, aspect_ratio, night, sim_tick);
    }
    return compute_s70_cab_display_uniform(v, bp, panel_mode, aspect_ratio, night, sim_tick);
}

enum MeshLoadState : uint32_t {
    kMeshUnloaded = 0u,
    kMeshLoading  = 1u,
    kMeshReady    = 2u,
    kMeshFailed   = 3u,
};

struct Qh4mCpuMesh {
    uint32_t path_hash = 0u;
    uint32_t part_count = 0u;
    uint32_t chunk_count = 0u;
    uint32_t vertex_count = 0u;
    uint32_t index_count = 0u;
    uint32_t load_state = kMeshUnloaded; // MeshLoadState (atomic across render & async worker)
    char req_pack_dir[260]{};
    char req_rel_path[128]{};
    dt_vf_mesh::PartDesc parts[dt_vf_mesh::kMaxParts]{};
    dt_vf_mesh::ChunkDesc chunks[dt_vf_mesh::kMaxChunks]{};
    // Precomputed per-part lookup tables built once on parse_buffer() (eliminates O(parts * chunks) per-frame scans!)
    uint8_t part_is_shadow[dt_vf_mesh::kMaxParts]{};
    uint16_t part_opaque_offset[dt_vf_mesh::kMaxParts]{};
    uint16_t part_opaque_count[dt_vf_mesh::kMaxParts]{};
    uint16_t part_opaque_chunks[dt_vf_mesh::kMaxChunks]{};
    const dt_vf_mesh::Vertex32* vertices = nullptr;
    const uint32_t* indices = nullptr;
    void* raw_alloc = nullptr;
    size_t raw_size = 0u;
    void* vb = nullptr;
    void* ib = nullptr;
    bool loaded = false;
    bool load_attempted = false;
    bool uploaded = false;

    bool parse_buffer(void* data, size_t size, uint32_t hash) {
        if (!data || size < sizeof(dt_vf_mesh::FileHeader)) return false;
        const auto* hdr = static_cast<const dt_vf_mesh::FileHeader*>(data);
        if (hdr->magic != dt_vf_mesh::kMagic || hdr->version != dt_vf_mesh::kVersion) return false;
        if (hdr->part_count == 0u || hdr->part_count > dt_vf_mesh::kMaxParts) return false;
        if (hdr->chunk_count == 0u || hdr->chunk_count > dt_vf_mesh::kMaxChunks) return false;
        if (hdr->vertex_count == 0u || hdr->index_count == 0u) return false;

        const size_t parts_sz  = static_cast<size_t>(hdr->part_count) * sizeof(dt_vf_mesh::PartDesc);
        const size_t chunks_sz = static_cast<size_t>(hdr->chunk_count) * sizeof(dt_vf_mesh::ChunkDesc);
        const size_t verts_sz  = static_cast<size_t>(hdr->vertex_count) * sizeof(dt_vf_mesh::Vertex32);
        const size_t idxs_sz   = static_cast<size_t>(hdr->index_count) * sizeof(uint32_t);
        size_t off = sizeof(dt_vf_mesh::FileHeader);
        if (off + parts_sz + chunks_sz + verts_sz + idxs_sz > size) return false;

        const auto* base = static_cast<const uint8_t*>(data);
        path_hash = hash;
        part_count = hdr->part_count;
        chunk_count = hdr->chunk_count;
        vertex_count = hdr->vertex_count;
        index_count = hdr->index_count;

        for (uint32_t i = 0u; i < part_count; ++i) {
            parts[i] = reinterpret_cast<const dt_vf_mesh::PartDesc*>(base + off)[i];
            part_is_shadow[i] = 0u;
            part_opaque_offset[i] = 0u;
            part_opaque_count[i] = 0u;
        }
        off += parts_sz;
        for (uint32_t i = 0u; i < chunk_count; ++i) {
            chunks[i] = reinterpret_cast<const dt_vf_mesh::ChunkDesc*>(base + off)[i];
            const auto& ch = chunks[i];
            if (ch.part_id < part_count) {
                if (ch.bucket == dt_vf_mesh::BUCKET_SHADOW) {
                    part_is_shadow[ch.part_id] = 1u;
                } else if ((ch.bucket == dt_vf_mesh::BUCKET_OPAQUE || ch.bucket == dt_vf_mesh::BUCKET_LAMP)
                           && ch.index_count > 0u) {
                    ++part_opaque_count[ch.part_id];
                }
            }
        }
        // Build compact CSR per-part opaque/lamp chunk index array for O(1) spline-loop rendering
        uint16_t cursor = 0u;
        uint16_t write_pos[dt_vf_mesh::kMaxParts]{};
        for (uint32_t p = 0u; p < part_count; ++p) {
            part_opaque_offset[p] = cursor;
            write_pos[p] = cursor;
            cursor = static_cast<uint16_t>(cursor + part_opaque_count[p]);
        }
        for (uint32_t i = 0u; i < chunk_count; ++i) {
            const auto& ch = chunks[i];
            if (ch.part_id < part_count && ch.index_count > 0u
                && (ch.bucket == dt_vf_mesh::BUCKET_OPAQUE || ch.bucket == dt_vf_mesh::BUCKET_LAMP)) {
                part_opaque_chunks[write_pos[ch.part_id]++] = static_cast<uint16_t>(i);
            }
        }
        off += chunks_sz;
        vertices = reinterpret_cast<const dt_vf_mesh::Vertex32*>(base + off);
        off += verts_sz;
        indices = reinterpret_cast<const uint32_t*>(base + off);
        raw_alloc = data;
        raw_size = size;
        loaded = true;
        return true;
    }
};

using LoadAssetFileFn = void* (*)(const char* pack_dir, const char* rel_path, size_t* out_size, void* user_ctx);
using FreeAssetFileFn = void (*)(void* ptr, void* user_ctx);

struct VehicleFrameworkRenderer {
    static constexpr uint32_t kMaxCachedMeshes = 16u;
    static constexpr uint32_t kMaxCabInstSlots = 8u;
    static constexpr uint32_t kWinchCableVertCount = 12u;
    static constexpr uint32_t kWinchCableIdxCount = 36u;
    // Shared unit volumetric light cone (dual sheath: outer 4x16 + inner 3x16 = 112 verts, 480 idxs)
    // and unit camera-facing radial lens glow quad (4 verts, 6 idxs).
    static constexpr uint32_t kLightConeSegs = 16u;
    static constexpr uint32_t kLightConeVertCount = (4u + 3u) * kLightConeSegs;
    static constexpr uint32_t kLightConeIdxCount = (3u + 2u) * kLightConeSegs * 6u;
    static constexpr uint32_t kLightGlowVertCount = 4u;
    static constexpr uint32_t kLightGlowIdxCount = 6u;
    // Cab instrumentation mesh slices (in bp.cab_display.parent_part_idx local coords):
    //   2 oriented boxes for Left A-Pillar Analog Pod + Strut (48 verts / 72 idxs)
    //   + 2 quads for Right Digital Monitor & Left Analog Gauge Face (8 verts / 12 idxs)
    static constexpr uint32_t kCabPodIdxOffset    = 0u;
    static constexpr uint32_t kCabPodIdxCount     = 72u;
    static constexpr uint32_t kCabScreenIdxOffset = 72u;
    static constexpr uint32_t kCabScreenIdxCount  = 6u;
    static constexpr uint32_t kCabGaugeIdxOffset  = 78u;
    static constexpr uint32_t kCabGaugeIdxCount   = 6u;
    static constexpr uint32_t kCabInstVertCount   = 56u;
    static constexpr uint32_t kCabInstIdxCount    = 84u;
    // Baja center dash overlay quad (verified from buggy_1seater.qh4m p0 ch42 v133958..v133961)
    static constexpr uint32_t kBajaCabVertCount   = 4u;
    static constexpr uint32_t kBajaCabIdxCount    = 6u;
    static constexpr float    kBajaDashHalfW      = 0.1125f;
    static constexpr float    kBajaDashHalfH      = 0.0475f;
    static constexpr float    kBajaDashAspect     = kBajaDashHalfW / kBajaDashHalfH; // 2.368421f

    struct CabInstGpuSlot {
        uint32_t bp_id_hash = 0u;
        void* vb = nullptr;
        void* ib = nullptr;
        float right_aspect = 0.0f; // Keep all-zero so g_vf_renderer stays in .bss (0 bytes on disk!)
        float left_aspect = 0.0f;
    };

    SdlGpuApi gpu{};
    Qh4mCpuMesh meshes[kMaxCachedMeshes]{};
    uint32_t mesh_count = 0u;

    void* device = nullptr;
    uint32_t depth_format = 0u;
    uint32_t renderer_tail_delta = 0u; // Set in dt_mod_init (0x48 on 27184849, 0x0 on 27140130)
    void* pipe_opaque = nullptr;
    void* pipe_opaque_shadow = nullptr;
    void* pipe_shadow = nullptr;
    uint32_t pipe_shadow_depth_fmt = 0u;
    void* pipe_transparent = nullptr;
    void* pipe_light_fx = nullptr;
    void* pipe_cab_display = nullptr;
    void* winch_cable_vb = nullptr;
    void* winch_cable_ib = nullptr;
    void* light_cone_vb = nullptr;
    void* light_cone_ib = nullptr;
    void* light_glow_vb = nullptr;
    void* light_glow_ib = nullptr;
    CabInstGpuSlot cab_inst_slots[kMaxCabInstSlots]{};
    uint32_t cab_inst_slot_count = 0u;
    void* baja_cab_vb = nullptr;
    void* baja_cab_ib = nullptr;
    bool empty_lights0_ready = false;
    bool init_failed = false;
    bool shadow_init_failed = false;
    uint64_t frames_drawn = 0u;
    uint64_t vehicles_drawn = 0u;
    uint64_t shadow_passes_drawn = 0u;
    uint64_t shadow_vehicles_drawn = 0u;

    // Optional inter-mod services (bound in post-init)
    const DtTemporalMvApi* temporal_mv_svc = nullptr;
    const DtVehicleOptService* vehicle_opt_svc = nullptr;
    const DtHeavyShadersService* heavy_shaders_svc = nullptr;
    float mod_visual_boost = 0.0f; // 0 = vanilla Dirt Town, 0.72 = materials, 0.85..1.0 = heavy-shaders

    LoadAssetFileFn load_file_fn = nullptr;
    FreeAssetFileFn free_file_fn = nullptr;
    void* file_ctx = nullptr;

    // Optional non-blocking background CPU mesh loader coordination (enabled in vehicle_framework.dll)
    bool async_mesh_loading = false;
    uint32_t mesh_request_mask = 0u; // Atomic bitmask over meshes[0..kMaxCachedMeshes-1]
    void (*on_mesh_queued_fn)(void* ctx) = nullptr;
    void* on_mesh_queued_ctx = nullptr;

    // Pre-allocated .bss scratch (keeps stack frames tiny under -mno-stack-arg-probe!)
    dt_vf::DtLights0Cbuf empty_lights0_cbuf{};
    ShadowPS scratch_shadow_ps{};
    PartVS scratch_part_vs[dt_vf_mesh::kMaxParts]{};
    TyreDefVS scratch_tyre_vs[dt_vf_mesh::kMaxParts]{};
    uint8_t scratch_part_vis[dt_vf_mesh::kMaxParts]{};
    dt_vf_mesh::Vertex32 winch_cable_verts[kWinchCableVertCount]{};
    uint32_t winch_cable_idxs[kWinchCableIdxCount]{};
    dt_vf_mesh::Vertex32 light_cone_verts[kLightConeVertCount]{};
    uint32_t light_cone_idxs[kLightConeIdxCount]{};
    dt_vf_mesh::Vertex32 light_glow_verts[kLightGlowVertCount]{};
    uint32_t light_glow_idxs[kLightGlowIdxCount]{};
    dt_vf_mesh::Vertex32 cab_inst_verts[kCabInstVertCount]{};
    uint32_t cab_inst_idxs[kCabInstIdxCount]{};
    dt_vf_mesh::Vertex32 baja_cab_verts[kBajaCabVertCount]{};
    uint32_t baja_cab_idxs[kBajaCabIdxCount]{};

    /* Upload an RGBA8 UI card thumbnail as an SDL3 GPU 2D texture with mipmaps (matches Dirt Town ui_create_gpu_tex). */
    void* upload_rgba8_ui_texture(void* dev, const uint8_t* rgba, uint32_t w, uint32_t h) const {
        if (!dev || !rgba || w == 0u || h == 0u || w > 1024u || h > 1024u) return nullptr;
        if (!gpu.create_texture || !gpu.release_texture || !gpu.create_xfer || !gpu.release_xfer
            || !gpu.map_xfer || !gpu.unmap_xfer || !gpu.acquire_cmd || !gpu.begin_copy
            || !gpu.upload_to_texture || !gpu.end_copy || !gpu.generate_mipmaps
            || !gpu.submit_and_fence || !gpu.wait_fences || !gpu.release_fence) {
            return nullptr;
        }
        uint32_t max_dim = (w > h) ? w : h;
        uint32_t mips = 1u;
        while ((max_dim >> mips) > 0u) ++mips;

        TextureCreateInfo tci{};
        tci.type = 0u;   // SDL_GPU_TEXTURETYPE_2D
        tci.format = 4u; // SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
        tci.usage = 3u;  // SAMPLER (1) | COLOR_TARGET (2, required for GenerateMipmaps)
        tci.width = w;
        tci.height = h;
        tci.layer_count_or_depth = 1u;
        tci.num_levels = mips;
        tci.sample_count = 0u;
        tci.props = 0u;

        void* tex = gpu.create_texture(dev, &tci);
        if (!tex) return nullptr;

        const uint32_t nbytes = w * h * 4u;
        const TransferBufferCreateInfo xci{kXferUpload, nbytes, 0u};
        void* xfer = gpu.create_xfer(dev, &xci);
        if (!xfer) {
            gpu.release_texture(dev, tex);
            return nullptr;
        }
        void* mapped = gpu.map_xfer(dev, xfer, false);
        if (!mapped) {
            gpu.release_xfer(dev, xfer);
            gpu.release_texture(dev, tex);
            return nullptr;
        }
        auto* dst = static_cast<uint8_t*>(mapped);
        for (uint32_t i = 0u; i < nbytes; ++i) dst[i] = rgba[i];
        gpu.unmap_xfer(dev, xfer);

        void* cmd = gpu.acquire_cmd(dev);
        if (!cmd) {
            gpu.release_xfer(dev, xfer);
            gpu.release_texture(dev, tex);
            return nullptr;
        }
        void* cp = gpu.begin_copy(cmd);
        if (cp) {
            TextureTransferInfo tti{xfer, 0u, w, h};
            TextureRegion reg{tex, 0u, 0u, 0u, 0u, 0u, w, h, 1u};
            gpu.upload_to_texture(cp, &tti, &reg, false);
            gpu.end_copy(cp);
        }
        if (mips > 1u) gpu.generate_mipmaps(cmd, tex);
        void* fence = gpu.submit_and_fence(cmd);
        if (fence) {
            gpu.wait_fences(dev, true, &fence, 1u);
            gpu.release_fence(dev, fence);
        }
        gpu.release_xfer(dev, xfer);
        return tex;
    }

    void release_scene_pipelines(void* dev) {
        if (!dev) return;
        if (pipe_opaque && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_opaque);
        if (pipe_opaque_shadow && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_opaque_shadow);
        if (pipe_transparent && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_transparent);
        if (pipe_light_fx && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_light_fx);
        if (pipe_cab_display && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_cab_display);
        pipe_opaque = nullptr;
        pipe_opaque_shadow = nullptr;
        pipe_transparent = nullptr;
        pipe_light_fx = nullptr;
        pipe_cab_display = nullptr;
    }

    void release_gpu_resources(void* dev) {
        if (!dev || dev != device) return;
        release_scene_pipelines(dev);
        if (pipe_shadow && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_shadow);
        pipe_shadow = nullptr;
        pipe_shadow_depth_fmt = 0u;
        shadow_init_failed = false;
        if (winch_cable_vb && gpu.release_buffer) gpu.release_buffer(dev, winch_cable_vb);
        if (winch_cable_ib && gpu.release_buffer) gpu.release_buffer(dev, winch_cable_ib);
        winch_cable_vb = nullptr;
        winch_cable_ib = nullptr;
        if (light_cone_vb && gpu.release_buffer) gpu.release_buffer(dev, light_cone_vb);
        if (light_cone_ib && gpu.release_buffer) gpu.release_buffer(dev, light_cone_ib);
        light_cone_vb = nullptr;
        light_cone_ib = nullptr;
        if (light_glow_vb && gpu.release_buffer) gpu.release_buffer(dev, light_glow_vb);
        if (light_glow_ib && gpu.release_buffer) gpu.release_buffer(dev, light_glow_ib);
        light_glow_vb = nullptr;
        light_glow_ib = nullptr;
        for (uint32_t i = 0u; i < cab_inst_slot_count && i < kMaxCabInstSlots; ++i) {
            if (cab_inst_slots[i].vb && gpu.release_buffer) gpu.release_buffer(dev, cab_inst_slots[i].vb);
            if (cab_inst_slots[i].ib && gpu.release_buffer) gpu.release_buffer(dev, cab_inst_slots[i].ib);
            cab_inst_slots[i] = CabInstGpuSlot{};
        }
        cab_inst_slot_count = 0u;
        if (baja_cab_vb && gpu.release_buffer) gpu.release_buffer(dev, baja_cab_vb);
        if (baja_cab_ib && gpu.release_buffer) gpu.release_buffer(dev, baja_cab_ib);
        baja_cab_vb = nullptr;
        baja_cab_ib = nullptr;
        for (uint32_t i = 0u; i < mesh_count; ++i) {
            if (meshes[i].vb && gpu.release_buffer) gpu.release_buffer(dev, meshes[i].vb);
            if (meshes[i].ib && gpu.release_buffer) gpu.release_buffer(dev, meshes[i].ib);
            meshes[i].vb = nullptr;
            meshes[i].ib = nullptr;
            meshes[i].uploaded = false;
        }
        device = nullptr;
        depth_format = 0u;
        init_failed = false;
    }

    void release_cpu_meshes() {
        for (uint32_t i = 0u; i < mesh_count; ++i) {
            if (meshes[i].raw_alloc && free_file_fn) {
                free_file_fn(meshes[i].raw_alloc, file_ctx);
            }
            __builtin_memset(&meshes[i], 0, sizeof(meshes[i]));
        }
        mesh_count = 0u;
        __atomic_store_n(&mesh_request_mask, 0u, __ATOMIC_RELAXED);
    }

    static uint32_t compute_mesh_hash(const char* pack_dir, const char* rel_path) {
        uint32_t h = dt_vf::fnv1a_str(rel_path);
        if (pack_dir && pack_dir[0]) h ^= dt_vf::fnv1a_str(pack_dir) * 16777619u;
        return h;
    }

    /* Main thread: enqueue an async CPU read+parse of a .qh4m mesh (idempotent, zero disk I/O).
     * Returns slot index (< kMaxCachedMeshes) or UINT32_MAX on invalid args/full table. */
    uint32_t request_mesh_async(const char* pack_dir, const char* rel_path) {
        if (!rel_path || !rel_path[0]) return 0xFFFFFFFFu;
        const uint32_t h = compute_mesh_hash(pack_dir, rel_path);
        for (uint32_t i = 0u; i < mesh_count; ++i) {
            if (meshes[i].path_hash == h) return i;
        }
        if (mesh_count >= kMaxCachedMeshes) return 0xFFFFFFFFu;
        const uint32_t idx = mesh_count++;
        auto& slot = meshes[idx];
        __builtin_memset(&slot, 0, sizeof(slot));
        slot.path_hash = h;
        slot.load_attempted = true;
        dt_vf::cstr_copy(slot.req_pack_dir, sizeof(slot.req_pack_dir), pack_dir ? pack_dir : "");
        dt_vf::cstr_copy(slot.req_rel_path, sizeof(slot.req_rel_path), rel_path);
        __atomic_store_n(&slot.load_state, kMeshLoading, __ATOMIC_RELEASE);
        __atomic_fetch_or(&mesh_request_mask, 1u << idx, __ATOMIC_RELEASE);
        if (on_mesh_queued_fn) on_mesh_queued_fn(on_mesh_queued_ctx);
        return idx;
    }

    /* Worker thread: pop lowest pending mesh slot index, or -1 if none queued. */
    int32_t pop_next_mesh_request() {
        for (;;) {
            uint32_t mask = __atomic_load_n(&mesh_request_mask, __ATOMIC_ACQUIRE);
            if (mask == 0u) return -1;
            const uint32_t idx = static_cast<uint32_t>(__builtin_ctz(mask));
            const uint32_t next = mask & ~(1u << idx);
            if (__atomic_compare_exchange_n(&mesh_request_mask, &mask, next, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                return static_cast<int32_t>(idx);
            }
        }
    }

    /* Worker thread: parse raw .qh4m bytes into slot `idx` and publish Ready/Failed via release barrier. */
    bool worker_complete_mesh(uint32_t idx, void* raw_buf, size_t raw_size) {
        if (idx >= kMaxCachedMeshes) {
            if (raw_buf && free_file_fn) free_file_fn(raw_buf, file_ctx);
            return false;
        }
        auto& slot = meshes[idx];
        bool ok = false;
        if (raw_buf && raw_size > 0u) {
            ok = slot.parse_buffer(raw_buf, raw_size, slot.path_hash);
            if (!ok && free_file_fn) free_file_fn(raw_buf, file_ctx);
        }
        __atomic_store_n(&slot.load_state, ok ? kMeshReady : kMeshFailed, __ATOMIC_RELEASE);
        return ok;
    }

    Qh4mCpuMesh* get_or_load_mesh(const char* pack_dir, const char* rel_path) {
        if (!rel_path || !rel_path[0]) return nullptr;
        const uint32_t h = compute_mesh_hash(pack_dir, rel_path);
        for (uint32_t i = 0u; i < mesh_count; ++i) {
            if (meshes[i].path_hash == h) {
                const uint32_t st = __atomic_load_n(&meshes[i].load_state, __ATOMIC_ACQUIRE);
                if (st == kMeshReady || (st == kMeshUnloaded && meshes[i].loaded))
                    return &meshes[i];
                return nullptr; // Loading asynchronously or permanently failed
            }
        }
        if (async_mesh_loading) {
            request_mesh_async(pack_dir, rel_path);
            return nullptr;
        }
        if (mesh_count >= kMaxCachedMeshes || !load_file_fn) return nullptr;
        auto& slot = meshes[mesh_count++];
        __builtin_memset(&slot, 0, sizeof(slot));
        slot.path_hash = h;
        slot.load_attempted = true;
        size_t sz = 0u;
        void* buf = load_file_fn(pack_dir, rel_path, &sz, file_ctx);
        if (!buf) {
            __atomic_store_n(&slot.load_state, kMeshFailed, __ATOMIC_RELEASE);
            return nullptr;
        }
        if (!slot.parse_buffer(buf, sz, h)) {
            if (free_file_fn) free_file_fn(buf, file_ctx);
            __atomic_store_n(&slot.load_state, kMeshFailed, __ATOMIC_RELEASE);
            return nullptr;
        }
        __atomic_store_n(&slot.load_state, kMeshReady, __ATOMIC_RELEASE);
        return &slot;
    }

    const Qh4mCpuMesh* find_uploaded_mesh(const char* pack_dir, const char* rel_path) const {
        if (!rel_path || !rel_path[0]) return nullptr;
        const uint32_t h = compute_mesh_hash(pack_dir, rel_path);
        for (uint32_t i = 0u; i < mesh_count; ++i) {
            if (meshes[i].path_hash == h) {
                const uint32_t st = __atomic_load_n(&meshes[i].load_state, __ATOMIC_ACQUIRE);
                if ((st == kMeshReady || (st == kMeshUnloaded && meshes[i].loaded))
                    && meshes[i].uploaded && meshes[i].vb && meshes[i].ib) {
                    return &meshes[i];
                }
                return nullptr;
            }
        }
        return nullptr;
    }

    bool ensure_pipelines(void* dev, uint32_t cur_depth_fmt) {
        if (!dev) return false;
        if (!empty_lights0_ready) {
            dt_vf::init_empty_lights0_cbuf(empty_lights0_cbuf);
            empty_lights0_ready = true;
        }
        if (device != nullptr && device != dev) {
            release_gpu_resources(device);
        }
        if (device == nullptr) {
            device = dev;
        }
        if (depth_format != 0u && depth_format != cur_depth_fmt) {
            release_scene_pipelines(dev);
            init_failed = false;
        }
        depth_format = cur_depth_fmt;
        if (init_failed) return false;
        if (pipe_opaque && pipe_transparent && pipe_light_fx) return true;
        if (!create_pipelines(dev, cur_depth_fmt)) {
            init_failed = true;
            return false;
        }
        return true;
    }

    bool ensure_shadow_pipeline(void* dev, uint32_t shadow_depth_fmt) {
        if (!dev || shadow_depth_fmt == 0u) return false;
        if (device != nullptr && device != dev) {
            release_gpu_resources(device);
        }
        if (device == nullptr) {
            device = dev;
        }
        if (pipe_shadow != nullptr && pipe_shadow_depth_fmt == shadow_depth_fmt) return true;
        if (pipe_shadow != nullptr && pipe_shadow_depth_fmt != shadow_depth_fmt) {
            if (gpu.release_pipeline) gpu.release_pipeline(dev, pipe_shadow);
            pipe_shadow = nullptr;
            pipe_shadow_depth_fmt = 0u;
            shadow_init_failed = false;
        }
        if (shadow_init_failed && pipe_shadow_depth_fmt == shadow_depth_fmt) return false;
        pipe_shadow_depth_fmt = shadow_depth_fmt;
        if (!create_shadow_pipeline(dev, shadow_depth_fmt)) {
            shadow_init_failed = true;
            return false;
        }
        shadow_init_failed = false;
        return true;
    }

    /* Render all active, already-uploaded VF vehicles into an active Dirt Town CSM shadow pass (Main or Cab).
     * Inherits the active pass viewport/scissor (atlas tile) untouched; never begins a copy pass inside render pass. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_world_vehicles_shadow_pass(
        void* dev,
        void* cmd,
        void* pass,
        uint32_t shadow_depth_fmt,
        const float light_vp[16],
        const double cam_pos[3],
        const dt_vf::VehicleFrameworkWorld& world,
        float lod_scale = 1.0f
    ) {
        if (!dev || !cmd || !pass || !light_vp || !cam_pos || shadow_depth_fmt == 0u) return;
        if (!gpu.bind_pipeline || !gpu.bind_vertex || !gpu.bind_index
            || !gpu.push_vs_uniform || !gpu.draw_indexed) {
            return;
        }
        if (dt_vf::isfinite_f(lod_scale) && lod_scale <= 0.0f) return;
        for (int i = 0; i < 3; ++i) {
            if (!dt_vf::isfinite_d(cam_pos[i])) return;
        }
        for (int i = 0; i < 16; ++i) {
            if (!dt_vf::isfinite_f(light_vp[i])) return;
        }

        const float eff_scale = dt_vf::isfinite_f(lod_scale)
            ? dt_vf::clampf(lod_scale, 0.05f, 1.0f) : 1.0f;
        const float max_dist_m = 140.0f * eff_scale;
        const float max_dist_sq = max_dist_m * max_dist_m;

        // Fast pre-scan: avoid creating/binding pipe_shadow when no uploaded VF vehicle is within shadow range
        const Qh4mCpuMesh* veh_meshes[dt_vf::kMaxActiveVehicles]{};
        float veh_dist_sq[dt_vf::kMaxActiveVehicles]{};
        uint32_t eligible = 0u;
        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            const auto& v = world.vehicles[vi];
            if (!v.active || v.blueprint_idx >= world.blueprint_count) continue;
            const auto& bp = world.blueprints[v.blueprint_idx];
            if (bp.is_external_plugin || bp.arrangement.mesh_asset.format != dt_vf::MeshPackFormat::Qh4mV2
                || bp.arrangement.mesh_asset.asset_path[0] == '\0') {
                continue;
            }
            const dt_vf::Vec3d pos = v.display_pos();
            const dt_vf::Vec3 rel{
                static_cast<float>(pos.x - cam_pos[0]),
                static_cast<float>(pos.y - cam_pos[1]),
                static_cast<float>(pos.z - cam_pos[2]),
            };
            const float d2 = dt_vf::dot(rel, rel);
            if (!dt_vf::isfinite_f(d2) || d2 > max_dist_sq) continue;
            const Qh4mCpuMesh* mesh = find_uploaded_mesh(
                world.get_blueprint_pack_dir(v.blueprint_idx), bp.arrangement.mesh_asset.asset_path);
            if (!mesh) continue;
            veh_meshes[vi] = mesh;
            veh_dist_sq[vi] = d2;
            ++eligible;
        }
        if (eligible == 0u) return;

        if (!ensure_shadow_pipeline(dev, shadow_depth_fmt)) return;
        gpu.bind_pipeline(pass, pipe_shadow);

        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            const Qh4mCpuMesh* mesh_ptr = veh_meshes[vi];
            if (!mesh_ptr) continue;
            const auto& v = world.vehicles[vi];
            const auto& bp = world.blueprints[v.blueprint_idx];
            const auto& mesh = *mesh_ptr;
            const dt_vf::Vec3d draw_pos = v.display_pos();
            const dt_vf::Quat  draw_rot = v.display_rot();
            const dt_vf::Mat3 veh_basis = dt_vf::quat_to_mat3(draw_rot);
            const dt_vf::Vec3 veh_rel{
                static_cast<float>(draw_pos.x - cam_pos[0]),
                static_cast<float>(draw_pos.y - cam_pos[1]),
                static_cast<float>(draw_pos.z - cam_pos[2]),
            };

            uint32_t wheel_ordinal = 0u;
            for (uint32_t p = 0u; p < mesh.part_count; ++p) {
                const bool in_arr = (p < bp.arrangement.part_count);
                const bool is_roof_lightbar_part = in_arr && bp.meta.has_cap(dt_vf::kCapRoofLightbar)
                    && (bp.arrangement.parts[p].role == dt_vf::PartRole::Light)
                    && ((bp.arrangement.parts[p].material_flags & dt_vf::kMatFlagEmissiveHeadlight) != 0u);
                scratch_part_vis[p] = in_arr ? (is_roof_lightbar_part ? 1u : v.pose.visible[p]) : 1u;
                scratch_tyre_vs[p] = TyreDefVS{};

                // Never cast shadows from the terrain-conforming elliptical ground-shadow card
                if (mesh.part_is_shadow[p] != 0u) {
                    scratch_part_vis[p] = 0u;
                    continue;
                }

                dt_vf::Mat3 wr{};
                dt_vf::Vec3 wp{};
                dt_vf::Vec3 ws{1.0f, 1.0f, 1.0f};
                if (in_arr) {
                    const auto& ms = v.pose.model_space[p];
                    const dt_vf::Mat3 part_r = dt_vf::quat_to_mat3(ms.rot);
                    for (int row = 0; row < 3; ++row) {
                        for (int col = 0; col < 3; ++col) {
                            wr.m[row * 3 + col] =
                                veh_basis.m[row * 3 + 0] * part_r.m[0 * 3 + col] +
                                veh_basis.m[row * 3 + 1] * part_r.m[1 * 3 + col] +
                                veh_basis.m[row * 3 + 2] * part_r.m[2 * 3 + col];
                        }
                    }
                    ws = ms.scale;
                    wp = veh_rel + veh_basis.mul(ms.pos);

                    if (bp.arrangement.parts[p].role == dt_vf::PartRole::Wheel) {
                        const uint32_t widx = (wheel_ordinal < 4u) ? wheel_ordinal : 3u;
                        ++wheel_ordinal;
                        if (v.undercarriage.locomotion_kind != DT_VF_LOCO_TRACKED) {
                            const float nom_bar = (bp.nominal_tire_bar > 0.35f) ? bp.nominal_tire_bar : 2.20f;
                            scratch_tyre_vs[p] = compute_wheel_tyre_uniform(
                                wr,
                                v.undercarriage.wheel_radius_m,
                                v.undercarriage.wheel_width_m,
                                v.undercarriage.tyre_pressure_bar,
                                vehicle_display_wheel_comp(v, widx),
                                v.was_grounded != 0u,
                                nom_bar
                            );
                        }
                    }
                } else {
                    wr = veh_basis;
                    wp = veh_rel + veh_basis.mul({mesh.parts[p].origin[0], mesh.parts[p].origin[1], mesh.parts[p].origin[2]});
                }

                float model_m[16]{};
                float mvp_m[16]{};
                build_col_major_model(wr, ws, wp, model_m);
                mul_col_major_mat4(light_vp, model_m, mvp_m);
                for (int k = 0; k < 16; ++k) {
                    scratch_part_vs[p].mvp[k] = mvp_m[k];
                    scratch_part_vs[p].model[k] = model_m[k];
                    scratch_part_vs[p].view_rot[k] = 0.0f;
                }
                scratch_part_vs[p].veh_params[0] = veh_rel.y;
                scratch_part_vs[p].veh_params[1] = scratch_tyre_vs[p].rim_params[0];
                scratch_part_vs[p].veh_params[2] = 0.0f;
                scratch_part_vs[p].veh_params[3] = 0.0f;
            }

            const BufferBinding vb_bind{mesh.vb, 0u};
            const BufferBinding ib_bind{mesh.ib, 0u};
            gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
            gpu.bind_index(pass, &ib_bind, kIndex32Bit);

            const bool occupied_local = (v.auth.find_player_seat(world.local_player_slot) >= 0);
            const bool skip_interior = (!occupied_local && veh_dist_sq[vi] > 60.0f * 60.0f);
            uint32_t last_part_pushed = 0xFFFFFFFFu;
            bool tyre_pushed = false;
            bool last_tyre_zero = false;
            for (uint32_t ci = 0u; ci < mesh.chunk_count; ++ci) {
                const auto& ch = mesh.chunks[ci];
                if (ch.bucket != dt_vf_mesh::BUCKET_OPAQUE && ch.bucket != dt_vf_mesh::BUCKET_LAMP) continue;
                if (ch.part_id >= mesh.part_count || ch.index_count == 0u || !scratch_part_vis[ch.part_id]) continue;
                if (bp.anim_rig.is_spline_loop_template(ch.part_id)) continue;
                if (skip_interior) {
                    const bool is_cab_shell = (ch.part_id < bp.arrangement.part_count)
                        && (bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Cabin
                            || bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Door);
                    if (!is_cab_shell && dt_vf_mesh::part_flags_is_interior(mesh.parts[ch.part_id].flags)) continue;
                }
                if (ch.part_id != last_part_pushed) {
                    gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                    const bool is_zero_tyre = (scratch_tyre_vs[ch.part_id].bulge_axis[3] == 0.0f
                        && scratch_tyre_vs[ch.part_id].side_axis[3] == 0.0f);
                    if (!tyre_pushed || !(is_zero_tyre && last_tyre_zero)) {
                        gpu.push_vs_uniform(cmd, 1u, &scratch_tyre_vs[ch.part_id], sizeof(TyreDefVS));
                        tyre_pushed = true;
                        last_tyre_zero = is_zero_tyre;
                    }
                    last_part_pushed = ch.part_id;
                }
                gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
            }

            if (bp.anim_rig.spline_loop_count > 0u) {
                draw_spline_loops_shadow(
                    pass, cmd, mesh, v, bp, veh_basis, veh_rel, light_vp, veh_dist_sq[vi]);
            }
            ++shadow_vehicles_drawn;
        }
        ++shadow_passes_drawn;
    }

    void draw_world_vehicles(void* renderer, void* cmd, const void* view_ptr,
                             const dt_vf::VehicleFrameworkWorld& world,
                             int32_t hover_vehicle_slot = -1,
                             const dt_vf::DtLights0Cbuf* lights0_cbuf = nullptr,
                             void* shadow_tex = nullptr,
                             void* shadow_sampler = nullptr) {
        if (!renderer || !cmd || !view_ptr) return;

        // Fast check: any active non-external QH4M vehicle?
        bool any_drawable = false;
        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            const auto& v = world.vehicles[vi];
            if (!v.active || v.blueprint_idx >= world.blueprint_count) continue;
            const auto& bp = world.blueprints[v.blueprint_idx];
            if (!bp.is_external_plugin && bp.arrangement.mesh_asset.format == dt_vf::MeshPackFormat::Qh4mV2
                && bp.arrangement.mesh_asset.asset_path[0] != '\0') {
                any_drawable = true;
                break;
            }
        }
        if (!any_drawable) return;

        const auto* r = static_cast<const uint8_t*>(renderer);
        const size_t rd = renderer_tail_delta;
        const auto* owner = *reinterpret_cast<const uint8_t* const*>(r + 0xb28 + rd);
        if (!owner) return;
        void* dev = *reinterpret_cast<void* const*>(owner + 0x00);
        const uint32_t shader_fmt = *reinterpret_cast<const uint32_t*>(owner + 0x30);
        if (!dev || (shader_fmt & kFormatDxil) == 0u) return;

        void* depth_tex = *reinterpret_cast<void* const*>(r + 0xb30 + rd);
        void* scene_tex = *reinterpret_cast<void* const*>(r + 0xb38 + rd);
        void* nrm_tex   = *reinterpret_cast<void* const*>(r + 0xb40 + rd);
        const uint32_t width  = *reinterpret_cast<const uint32_t*>(r + 0x140);
        const uint32_t height = *reinterpret_cast<const uint32_t*>(r + 0x144);
        uint32_t cur_depth_fmt = *reinterpret_cast<const uint32_t*>(r + 0xbb0 + rd);
        if (cur_depth_fmt == 0u) cur_depth_fmt = kTexD32F;
        if (!depth_tex || !scene_tex || !nrm_tex || width == 0u || height == 0u) return;

        if (!ensure_pipelines(dev, cur_depth_fmt)) return;

        // Read Dirt Town live View_0 camera & lighting parameters
        const auto* vp_raw = static_cast<const uint8_t*>(view_ptr);
        float view_proj[16]{};
        float view_mat[16]{};
        for (int i = 0; i < 16; ++i) {
            view_proj[i] = reinterpret_cast<const float*>(vp_raw + 0x000)[i];
            view_mat[i]  = reinterpret_cast<const float*>(vp_raw + 0x0c0)[i];
        }
        const float* cam_world = reinterpret_cast<const float*>(vp_raw + 0x100);
        const float* sun_dir   = reinterpret_cast<const float*>(vp_raw + 0x120);
        const float* band_0    = reinterpret_cast<const float*>(vp_raw + 0x130);
        const float* ground_0  = reinterpret_cast<const float*>(vp_raw + 0x140);
        const float* sky_low   = reinterpret_cast<const float*>(vp_raw + 0x150);
        const float* sky_high  = reinterpret_cast<const float*>(vp_raw + 0x160);
        const float* sun_col   = reinterpret_cast<const float*>(vp_raw + 0x170);
        const float* air_0     = reinterpret_cast<const float*>(vp_raw + 0x210);
        const float* amb_sky   = reinterpret_cast<const float*>(vp_raw + 0x220);
        const float* amb_gnd   = reinterpret_cast<const float*>(vp_raw + 0x230);
        const float* mach_0    = reinterpret_cast<const float*>(vp_raw + 0x280);
        const float* warm_0    = reinterpret_cast<const float*>(vp_raw + 0x290);
        const float night      = dt_vf::clampf(*reinterpret_cast<const float*>(vp_raw + 0x52c), 0.0f, 1.0f);

        LightPS base_light{};
        dt_vf::Vec3 ldir{sun_dir[0], sun_dir[1], sun_dir[2]};
        ldir = (dt_vf::length(ldir) < 0.05f) ? dt_vf::normalize_or({0.45f, 0.82f, 0.35f}) : dt_vf::normalize_or(ldir);
        base_light.sun_dir_int[0] = ldir.x;
        base_light.sun_dir_int[1] = ldir.y;
        base_light.sun_dir_int[2] = ldir.z;
        base_light.sun_dir_int[3] = dt_vf::clampf(sun_dir[3], 0.12f, 3.0f);
        for (int i = 0; i < 4; ++i) {
            base_light.band_param[i] = band_0[i];
            base_light.amb_sky[i]    = amb_sky[i];
        }
        base_light.sun_color[0] = sun_col[0]; base_light.sun_color[1] = sun_col[1];
        base_light.sun_color[2] = sun_col[2]; base_light.sun_color[3] = night;
        base_light.amb_ground[0] = amb_gnd[0]; base_light.amb_ground[1] = amb_gnd[1];
        base_light.amb_ground[2] = amb_gnd[2]; base_light.amb_ground[3] = dt_vf::clampf(ground_0[0], 0.0f, 0.02f);
        base_light.sky_horizon[0] = sky_low[0]; base_light.sky_horizon[1] = sky_low[1];
        base_light.sky_horizon[2] = sky_low[2]; base_light.sky_horizon[3] = 0.0f;
        float active_visual_boost = mod_visual_boost;
        if (heavy_shaders_svc && heavy_shaders_svc->is_outline_polish_active) {
            active_visual_boost = heavy_shaders_svc->is_outline_polish_active()
                ? 1.0f
                : dt_vf::maxf(mod_visual_boost, 0.85f);
        }
        base_light.sky_zenith[0] = sky_high[0]; base_light.sky_zenith[1] = sky_high[1];
        base_light.sky_zenith[2] = sky_high[2]; base_light.sky_zenith[3] = dt_vf::clampf(active_visual_boost, 0.0f, 1.0f);
        base_light.mach_param[0] = mach_0[0]; base_light.mach_param[1] = mach_0[1];
        base_light.mach_param[2] = 0.0f; base_light.mach_param[3] = 1.0f;
        base_light.warm_tint[0] = warm_0[0]; base_light.warm_tint[1] = warm_0[1];
        base_light.warm_tint[2] = warm_0[2]; base_light.warm_tint[3] = 1.0f;
        base_light.air_tint[0] = air_0[0]; base_light.air_tint[1] = air_0[1];
        base_light.air_tint[2] = air_0[2]; base_light.air_tint[3] = 0.50f;

        // Query active 16-player LOD policy from "dt.vehicle_opt" v2 when available!
        float cull_dist_m = 650.0f;
        float detail_far_m = 160.0f;
        if (vehicle_opt_svc && DT_VOPT_SVC_HAS_FIELD(vehicle_opt_svc, get_lod_distances)
            && vehicle_opt_svc->get_lod_distances) {
            DtVehicleOptLodDistances lod{};
            if (vehicle_opt_svc->get_lod_distances(&lod) != 0u) {
                detail_far_m = dt_vf::clampf(lod.coarse_m * 1.45f, 45.0f, 240.0f);
                cull_dist_m = dt_vf::clampf(lod.coarse_far_m * 3.2f, 220.0f, 650.0f);
            }
        }
        const bool mv_active = temporal_mv_svc
            && DT_TEMPORAL_MV_HAS_FIELD(temporal_mv_svc, submit_rigid_draw)
            && temporal_mv_svc->is_active && temporal_mv_svc->submit_rigid_draw
            && (temporal_mv_svc->is_active() != 0u);

        // Pre-upload any needed meshes + winch cable + light FX + cab displays BEFORE render passes!
        Qh4mCpuMesh* veh_meshes[dt_vf::kMaxActiveVehicles]{};
        float veh_dist_sq[dt_vf::kMaxActiveVehicles]{};
        bool veh_culled[dt_vf::kMaxActiveVehicles]{};
        bool any_winch_visible = false;
        bool any_light_fx_visible = false;
        uint32_t visible_count = 0u;
        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            veh_culled[vi] = true;
            const auto& v = world.vehicles[vi];
            if (!v.active || v.blueprint_idx >= world.blueprint_count) continue;
            const auto& bp = world.blueprints[v.blueprint_idx];
            if (bp.is_external_plugin || bp.arrangement.mesh_asset.format != dt_vf::MeshPackFormat::Qh4mV2) continue;

            // Distance (scaled by dt.vehicle_opt LOD policy) & reversed-Z frustum sphere culling
            const dt_vf::Vec3d cull_pos = v.display_pos();
            const dt_vf::Vec3 v_rel{
                static_cast<float>(cull_pos.x - static_cast<double>(cam_world[0])),
                static_cast<float>(cull_pos.y - static_cast<double>(cam_world[1])),
                static_cast<float>(cull_pos.z - static_cast<double>(cam_world[2])),
            };
            const float dist_sq = dt_vf::dot(v_rel, v_rel);
            veh_dist_sq[vi] = dist_sq;
            if (dist_sq > cull_dist_m * cull_dist_m) continue;
            const bool occupied_local = (v.auth.find_player_seat(world.local_player_slot) >= 0);
            if (!occupied_local && dist_sq > 12.0f * 12.0f) {
                const dt_vf::Vec3 c = v_rel + dt_vf::Vec3{0.0f, 1.1f, 0.0f};
                const float r_cull = dt_vf::maxf(bp.collision.bounding_radius_m + 1.8f, 4.5f);
                const float r_sq = r_cull * r_cull;
                const float* m = view_proj;
                const float planes[6][4] = {
                    {m[3] + m[0], m[7] + m[4], m[11] + m[8],  m[15] + m[12]},
                    {m[3] - m[0], m[7] - m[4], m[11] - m[8],  m[15] - m[12]},
                    {m[3] + m[1], m[7] + m[5], m[11] + m[9],  m[15] + m[13]},
                    {m[3] - m[1], m[7] - m[5], m[11] - m[9],  m[15] - m[13]},
                    {m[2],        m[6],        m[10],         m[14]},
                    {m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]},
                };
                bool outside = false;
                for (int p = 0; p < 6; ++p) {
                    const float len_sq = planes[p][0] * planes[p][0] + planes[p][1] * planes[p][1] + planes[p][2] * planes[p][2];
                    if (len_sq < 1e-12f) continue;
                    const float sd = planes[p][0] * c.x + planes[p][1] * c.y + planes[p][2] * c.z + planes[p][3];
                    if (sd < 0.0f && (sd * sd) > r_sq * len_sq) { outside = true; break; }
                }
                if (outside) continue;
            }

            Qh4mCpuMesh* mesh = get_or_load_mesh(world.get_blueprint_pack_dir(v.blueprint_idx), bp.arrangement.mesh_asset.asset_path);
            if (!mesh) continue;
            if (!mesh->uploaded && !upload_mesh(dev, cmd, *mesh)) continue;
            veh_meshes[vi] = mesh;
            veh_culled[vi] = false;
            if (v.chain.winch_attached != 0u) any_winch_visible = true;
            if (bp.lights.emitter_count > 0u) any_light_fx_visible = true;
            if (is_baja_cab_display_bp(bp)) {
                ensure_baja_cab_inst_mesh(dev, cmd);
            } else if (bp.meta.has_cap(dt_vf::kCapCabDisplays)
                       && (bp.cab_display.has_right_digital || bp.cab_display.has_left_analog)) {
                ensure_cab_inst_mesh(dev, cmd, bp);
            }
            ++visible_count;
        }
        if (visible_count == 0u) return;
        if (any_winch_visible && (!winch_cable_vb || !winch_cable_ib)) {
            ensure_winch_cable_mesh(dev, cmd);
        }
        if (any_light_fx_visible && (!light_cone_vb || !light_glow_vb)) {
            ensure_light_fx_meshes(dev, cmd);
        }
        const dt_vf::DtLights0Cbuf* active_lights0 = lights0_cbuf ? lights0_cbuf : &empty_lights0_cbuf;

        // Resolve live Dirt Town 3-cascade CSM shadow atlas (explicit params or renderer +0xB78/+0xB88 + rd)
        void* active_shadow_tex = shadow_tex;
        void* active_shadow_sampler = shadow_sampler;
        if (!active_shadow_tex && !active_shadow_sampler && gpu.bind_fragment_samplers) {
            active_shadow_tex = *reinterpret_cast<void* const*>(r + 0xb78 + rd);
            active_shadow_sampler = *reinterpret_cast<void* const*>(r + 0xb88 + rd);
        }
        const bool can_use_csm = (pipe_opaque_shadow != nullptr)
            && (active_shadow_tex != nullptr)
            && (active_shadow_sampler != nullptr)
            && (gpu.bind_fragment_samplers != nullptr)
            && (vp_raw != nullptr);
        scratch_shadow_ps = can_use_csm
            ? build_shadow_ps_from_view0(vp_raw, true)
            : ShadowPS{};
        const bool use_csm_shadow = can_use_csm && (scratch_shadow_ps.cab_shadow_b0[3] > 0.5f);
        void* const active_opaque_pipe = use_csm_shadow ? pipe_opaque_shadow : pipe_opaque;
        const GpuTextureSamplerBinding shadow_bind{active_shadow_tex, active_shadow_sampler};
        const GpuTextureSamplerBinding* shadow_bind_opt = use_csm_shadow ? &shadow_bind : nullptr;
        const ShadowPS* shadow_ps_opt = use_csm_shadow ? &scratch_shadow_ps : nullptr;

        const Viewport vp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        const Rect scissor{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};

        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            if (veh_culled[vi] || !veh_meshes[vi]) continue;
            const auto& v = world.vehicles[vi];
            const auto& bp = world.blueprints[v.blueprint_idx];
            const auto& mesh = *veh_meshes[vi];
            const dt_vf::Vec3d draw_pos = v.display_pos();
            const dt_vf::Quat  draw_rot = v.display_rot();
            const float        draw_yaw = v.display_yaw();
            const float        draw_gnd = vehicle_display_ground_y(v);
            const dt_vf::Mat3 veh_basis = dt_vf::quat_to_mat3(draw_rot);
            const dt_vf::Vec3 veh_rel{
                static_cast<float>(draw_pos.x - static_cast<double>(cam_world[0])),
                static_cast<float>(draw_pos.y - static_cast<double>(cam_world[1])),
                static_cast<float>(draw_pos.z - static_cast<double>(cam_world[2])),
            };

            // Precompute per-part camera-relative Model/MVP & TyreDefVS from ArrangementPose
            uint32_t wheel_ordinal = 0u;
            for (uint32_t p = 0u; p < mesh.part_count; ++p) {
                const bool in_arr = (p < bp.arrangement.part_count);
                // Keep kCapRoofLightbar housing visible when switched off (B toggles emissive LED lenses cleanly)
                const bool is_roof_lightbar_part = in_arr && bp.meta.has_cap(dt_vf::kCapRoofLightbar)
                    && (bp.arrangement.parts[p].role == dt_vf::PartRole::Light)
                    && ((bp.arrangement.parts[p].material_flags & dt_vf::kMatFlagEmissiveHeadlight) != 0u);
                scratch_part_vis[p] = in_arr ? (is_roof_lightbar_part ? 1u : v.pose.visible[p]) : 1u;
                scratch_tyre_vs[p] = TyreDefVS{};

                dt_vf::Mat3 wr{};
                dt_vf::Vec3 wp{};
                dt_vf::Vec3 ws{1.0f, 1.0f, 1.0f};

                // Precomputed shadow-part flag (has a BUCKET_SHADOW chunk) -> conform flat onto live terrain
                const bool is_shadow_part = (mesh.part_is_shadow[p] != 0u);

                if (is_shadow_part) {
                    const float agl = dt_vf::maxf(0.0f, static_cast<float>(draw_pos.y) - draw_gnd);
                    const float sh_scale = 1.0f + dt_vf::clampf(agl * 0.06f, 0.0f, 0.55f);
                    wr = dt_vf::quat_to_mat3(dt_vf::quat_from_axis_angle({0.0f, 1.0f, 0.0f}, draw_yaw));
                    ws = {sh_scale, 1.0f, sh_scale};
                    wp = {
                        static_cast<float>(draw_pos.x - static_cast<double>(cam_world[0])),
                        static_cast<float>(static_cast<double>(draw_gnd) + 0.025 - static_cast<double>(cam_world[1])),
                        static_cast<float>(draw_pos.z - static_cast<double>(cam_world[2])),
                    };
                } else if (in_arr) {
                    const auto& ms = v.pose.model_space[p];
                    const dt_vf::Mat3 part_r = dt_vf::quat_to_mat3(ms.rot);
                    // World rotation = veh_basis * part_r (row-major product)
                    for (int row = 0; row < 3; ++row) {
                        for (int col = 0; col < 3; ++col) {
                            wr.m[row * 3 + col] =
                                veh_basis.m[row * 3 + 0] * part_r.m[0 * 3 + col] +
                                veh_basis.m[row * 3 + 1] * part_r.m[1 * 3 + col] +
                                veh_basis.m[row * 3 + 2] * part_r.m[2 * 3 + col];
                        }
                    }
                    ws = ms.scale;
                    wp = veh_rel + veh_basis.mul(ms.pos);

                    // Compute Dirt Town TyreU_0 deflation uniform for rubber wheel parts!
                    if (bp.arrangement.parts[p].role == dt_vf::PartRole::Wheel) {
                        const uint32_t widx = (wheel_ordinal < 4u) ? wheel_ordinal : 3u;
                        ++wheel_ordinal;
                        if (v.undercarriage.locomotion_kind != DT_VF_LOCO_TRACKED) {
                            const float nom_bar = (bp.nominal_tire_bar > 0.35f) ? bp.nominal_tire_bar : 2.20f;
                            scratch_tyre_vs[p] = compute_wheel_tyre_uniform(
                                wr,
                                v.undercarriage.wheel_radius_m,
                                v.undercarriage.wheel_width_m,
                                v.undercarriage.tyre_pressure_bar,
                                vehicle_display_wheel_comp(v, widx),
                                v.was_grounded != 0u,
                                nom_bar
                            );
                        }
                    }
                } else {
                    wr = veh_basis;
                    wp = veh_rel + veh_basis.mul({mesh.parts[p].origin[0], mesh.parts[p].origin[1], mesh.parts[p].origin[2]});
                }

                float model_m[16]{};
                float mvp_m[16]{};
                build_col_major_model(wr, ws, wp, model_m);
                mul_col_major_mat4(view_proj, model_m, mvp_m);
                for (int k = 0; k < 16; ++k) {
                    scratch_part_vs[p].mvp[k] = mvp_m[k];
                    scratch_part_vs[p].model[k] = model_m[k];
                    scratch_part_vs[p].view_rot[k] = view_mat[k];
                }
                scratch_part_vs[p].veh_params[0] = veh_rel.y;
                scratch_part_vs[p].veh_params[1] = scratch_tyre_vs[p].rim_params[0];
                scratch_part_vs[p].veh_params[2] = 0.0f;
                scratch_part_vs[p].veh_params[3] = 0.0f;
            }

            LightPS veh_light = base_light;
            veh_light.warm_tint[3] = (static_cast<int32_t>(vi) == hover_vehicle_slot) ? 1.5f : 1.0f;
            const bool occupied_local = (v.auth.find_player_seat(world.local_player_slot) >= 0);
            veh_light.air_tint[3] = (occupied_local && v.cab_camera) ? 1.25f : 0.50f;
            dt_vf::Vec3 dome_local{0.0f, 1.55f, 0.0f};
            bool has_dome_def = false;
            for (uint32_t li = 0u; li < bp.lights.emitter_count && li < dt_vf::kMaxLightEmitters; ++li) {
                const auto& em = bp.lights.emitters[li];
                if (em.circuit == dt_vf::VfLightCircuit::CabDome) {
                    dome_local = v.pose.point_in_vehicle_space(
                        em.part_idx, {em.local_pos[0], em.local_pos[1], em.local_pos[2]});
                    has_dome_def = true;
                    break;
                }
            }
            if (!has_dome_def) {
                if (is_baja_cab_display_bp(bp)) {
                    dome_local = {0.0f, 1.32f, 0.08f};
                } else {
                    for (uint32_t ci = 0u; ci < bp.arrangement.camera_count && ci < dt_vf::kMaxCamerasPerVehicle; ++ci) {
                        const auto& cam = bp.arrangement.cameras[ci];
                        if (cam.is_cab != 0u && cam.parent_part_idx >= 0) {
                            dome_local = v.pose.point_in_vehicle_space(
                                static_cast<uint32_t>(cam.parent_part_idx),
                                cam.local_pos + dt_vf::Vec3{0.0f, 0.26f, 0.16f});
                            break;
                        }
                    }
                }
            }
            const dt_vf::Vec3 dome_rel = veh_rel + veh_basis.mul(dome_local);
            veh_light.dome_light_pos[0] = dome_rel.x;
            veh_light.dome_light_pos[1] = dome_rel.y;
            veh_light.dome_light_pos[2] = dome_rel.z;
            veh_light.dome_light_pos[3] = (occupied_local && v.cab_camera)
                ? 1.45f
                : ((has_dome_def && bp.meta.has_cap(dt_vf::kCapCabDoor) && v.op.door_open_target != 0u) ? 0.95f : (night * 0.48f));

            const BufferBinding vb_bind{mesh.vb, 0u};
            const BufferBinding ib_bind{mesh.ib, 0u};

            // 1) OPAQUE + EMISSIVE LAMP PASS (dual MRT: scene + normal_depth, reversed-Z depth test+write)
            {
                ColorTarget targets[2]{};
                targets[0].texture = scene_tex; targets[0].load = kLoadOpLoad; targets[0].store = kStoreOpStore;
                targets[1].texture = nrm_tex;   targets[1].load = kLoadOpLoad; targets[1].store = kStoreOpStore;
                DepthTarget dt{};
                dt.texture = depth_tex; dt.load = kLoadOpLoad; dt.store = kStoreOpStore;
                dt.stencil_load = kLoadOpDontCare; dt.stencil_store = kLoadOpDontCare;

                void* pass = gpu.begin_render(cmd, targets, 2u, &dt);
                if (pass) {
                    gpu.bind_pipeline(pass, active_opaque_pipe);
                    gpu.push_ps_uniform(cmd, 1u, active_lights0, sizeof(dt_vf::DtLights0Cbuf));
                    if (use_csm_shadow) {
                        gpu.bind_fragment_samplers(pass, 0u, &shadow_bind, 1u);
                        gpu.push_ps_uniform(cmd, 2u, &scratch_shadow_ps, sizeof(ShadowPS));
                    }
                    gpu.set_viewport(pass, &vp);
                    gpu.set_scissor(pass, &scissor);
                    gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                    gpu.bind_index(pass, &ib_bind, kIndex32Bit);

                    const bool far_lod = (!occupied_local && veh_dist_sq[vi] > detail_far_m * detail_far_m);
                    uint32_t last_part_pushed = 0xFFFFFFFFu;
                    bool tyre_pushed = false;
                    bool last_tyre_zero = false;
                    bool light_pushed = false;
                    LightPS last_light_pushed{};
                    for (uint32_t ci = 0u; ci < mesh.chunk_count; ++ci) {
                        const auto& ch = mesh.chunks[ci];
                        if (ch.bucket != dt_vf_mesh::BUCKET_OPAQUE && ch.bucket != dt_vf_mesh::BUCKET_LAMP) continue;
                        if (ch.part_id >= mesh.part_count || ch.index_count == 0u || !scratch_part_vis[ch.part_id]) continue;
                        if (bp.anim_rig.is_spline_loop_template(ch.part_id)) continue;
                        // Never treat exterior cab shell or door as interior (prevents far-LOD vanishing & keeps roof lights on L)
                        const bool is_cab_shell = (ch.part_id < bp.arrangement.part_count)
                            && (bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Cabin
                                || bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Door);
                        const bool is_interior = !is_cab_shell && dt_vf_mesh::part_flags_is_interior(mesh.parts[ch.part_id].flags);
                        if (far_lod && is_interior) continue;

                        LightPS lp = veh_light;
                        const bool eng_on = is_vehicle_engine_running_for_render(v);
                        if (ch.bucket == dt_vf_mesh::BUCKET_LAMP) {
                            const bool is_beacon = (ch.part_id < bp.arrangement.part_count)
                                && ((bp.arrangement.parts[ch.part_id].material_flags & dt_vf::kMatFlagEmissiveBeacon) != 0u);
                            const bool is_roof_lightbar = (ch.part_id < bp.arrangement.part_count)
                                && bp.meta.has_cap(dt_vf::kCapRoofLightbar)
                                && (bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Light)
                                && ((bp.arrangement.parts[ch.part_id].material_flags & dt_vf::kMatFlagEmissiveHeadlight) != 0u);
                            const bool is_interior_lamp = is_interior;
                            if (is_beacon) {
                                const float pulse = 0.5f + 0.5f * dt_vf::sinf_fast(v.op.beacon_clock_s * 14.4f);
                                lp.mach_param[2] = (v.light_mode >= 2u) ? (0.4f + 2.4f * pulse * pulse) : 0.0f;
                            } else if (is_roof_lightbar) {
                                // Independent roof LED lightbar switch (B), gated strictly from roof_lightbar_on
                                lp.mach_param[2] = (v.op.roof_lightbar_on != 0u) ? dt_vf::lerpf(1.65f, 3.10f, night) : 0.0f;
                            } else if (is_interior_lamp) {
                                // Keep cab interior lamps/rocker backlights softly illuminated whenever engine is running!
                                lp.mach_param[2] = eng_on ? dt_vf::lerpf(0.75f, 1.35f, night) : 0.0f;
                            } else {
                                lp.mach_param[2] = (v.light_mode >= 1u) ? dt_vf::lerpf(1.35f, 2.65f, night) : 0.0f;
                            }
                        } else {
                            // Subtle backlit night readability for physical PartRole::GaugeNeedle (e.g. Baja p5/p6)
                            const bool is_gauge_needle = (ch.part_id < bp.arrangement.part_count)
                                && (bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::GaugeNeedle);
                            if (is_gauge_needle && (eng_on || v.op.light_mode >= 1u)) {
                                const float l_boost = (v.op.light_mode >= 1u) ? 1.25f : 0.85f;
                                lp.mach_param[2] = dt_vf::lerpf(0.14f, 0.52f, night) * l_boost;
                            }
                            const uint8_t pa = (ch.part_id < bp.arrangement.part_count)
                                ? bp.arrangement.parts[ch.part_id].paint_area
                                : dt_vf_mesh::part_flags_paint_area(mesh.parts[ch.part_id].flags);
                            if (is_paint_modified(bp.paint, v.paint, pa)) {
                                const auto& c = v.paint.colors[pa];
                                const auto& d = bp.paint.areas[pa].default_rgb;
                                lp.paint_target[0] = c.r; lp.paint_target[1] = c.g; lp.paint_target[2] = c.b; lp.paint_target[3] = 1.0f;
                                lp.paint_default[0] = d.r; lp.paint_default[1] = d.g; lp.paint_default[2] = d.b;
                                const bool is_wheel = (ch.part_id < bp.arrangement.part_count)
                                    && (bp.arrangement.parts[ch.part_id].role == dt_vf::PartRole::Wheel);
                                lp.paint_default[3] = is_wheel ? 1.0f : 0.0f;
                            }
                        }
                        if (ch.part_id != last_part_pushed) {
                            gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                            const bool is_zero_tyre = (scratch_tyre_vs[ch.part_id].bulge_axis[3] == 0.0f
                                && scratch_tyre_vs[ch.part_id].side_axis[3] == 0.0f);
                            if (!tyre_pushed || !(is_zero_tyre && last_tyre_zero)) {
                                gpu.push_vs_uniform(cmd, 1u, &scratch_tyre_vs[ch.part_id], sizeof(TyreDefVS));
                                tyre_pushed = true;
                                last_tyre_zero = is_zero_tyre;
                            }
                            last_part_pushed = ch.part_id;
                        }
                        if (!light_pushed || !light_ps_equal(lp, last_light_pushed)) {
                            gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                            last_light_pushed = lp;
                            light_pushed = true;
                        }
                        gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);

                        // Submit rigid opaque draw to "dt.temporal_mv" v1 for crisp zero-ghosting DLSS/FSR motion vectors!
                        if (mv_active) {
                            DtTemporalRigidDraw mvd{};
                            mvd.vertex_buffer = mesh.vb;
                            mvd.index_buffer = mesh.ib;
                            mvd.vertex_stride = sizeof(dt_vf_mesh::Vertex32);
                            mvd.index_size = kIndex32Bit;
                            mvd.index_count = ch.index_count;
                            mvd.first_index = ch.first_index;
                            mvd.base_vertex = 0;
                            mvd.owner_id = v.instance_uid;
                            mvd.part_id = ch.part_id;
                            for (int k = 0; k < 16; ++k) mvd.mvp[k] = scratch_part_vs[ch.part_id].mvp[k];
                            for (int k = 0; k < 12; ++k) mvd.model_basis[k] = scratch_part_vs[ch.part_id].model[k];
                            mvd.anchor[0] = static_cast<double>(cam_world[0]);
                            mvd.anchor[1] = static_cast<double>(cam_world[1]);
                            mvd.anchor[2] = static_cast<double>(cam_world[2]);
                            temporal_mv_svc->submit_rigid_draw(&mvd);
                        }
                    }

                    // Render closed-spline repeated belt/track/chain/conveyor instances (smooth high-Hz interp + temporal MV!)
                    if (bp.anim_rig.spline_loop_count > 0u) {
                        draw_spline_loops_opaque(
                            pass, cmd, mesh, v, bp, veh_basis, veh_rel, view_proj, view_mat,
                            cam_world, veh_light, far_lod, veh_dist_sq[vi], mv_active);
                    }

                    // Render live 3D cab instrumentation (Baja Digital Center Dash or S70/TX240 Dual Panels)
                    if (is_baja_cab_display_bp(bp) && !far_lod && pipe_cab_display
                        && baja_cab_vb && baja_cab_ib && mesh.part_count > 0u && scratch_part_vis[0u]) {
                        draw_baja_cab_display(
                            pass, cmd, v, bp, active_lights0, active_opaque_pipe, shadow_bind_opt, shadow_ps_opt,
                            cam_world, night, world.sim_tick, mv_active);
                    } else if (bp.meta.has_cap(dt_vf::kCapCabDisplays) && !far_lod && pipe_cab_display
                               && bp.cab_display.parent_part_idx < mesh.part_count
                               && scratch_part_vis[bp.cab_display.parent_part_idx]) {
                        draw_vehicle_cab_displays(
                            pass, cmd, v, bp, veh_light, active_lights0, active_opaque_pipe, shadow_bind_opt, shadow_ps_opt,
                            cam_world, night, world.sim_tick, mv_active);
                    }

                    // Render visible 3D taut steel winch cable (4 catenary segments) when winch is attached!
                    if (v.chain.winch_attached != 0u && winch_cable_vb && winch_cable_ib) {
                        const dt_vf::Vec3d fair_w = bp.hooks.hook_world_pos(v.chain.winch_hook_idx, v.pose, draw_pos, veh_basis);
                        const dt_vf::Vec3 a_rel{
                            static_cast<float>(fair_w.x - static_cast<double>(cam_world[0])),
                            static_cast<float>(fair_w.y - static_cast<double>(cam_world[1])),
                            static_cast<float>(fair_w.z - static_cast<double>(cam_world[2])),
                        };
                        const dt_vf::Vec3 b_rel{
                            static_cast<float>(v.chain.winch_target_world.x - static_cast<double>(cam_world[0])),
                            static_cast<float>(v.chain.winch_target_world.y - static_cast<double>(cam_world[1])),
                            static_cast<float>(v.chain.winch_target_world.z - static_cast<double>(cam_world[2])),
                        };
                        const float span = dt_vf::length(b_rel - a_rel);
                        if (span > 0.08f && span < 60.0f) {
                            const BufferBinding wvb{winch_cable_vb, 0u};
                            const BufferBinding wib{winch_cable_ib, 0u};
                            gpu.bind_vertex(pass, 0u, &wvb, 1u);
                            gpu.bind_index(pass, &wib, kIndex32Bit);

                            const float slack = dt_vf::maxf(0.0f, v.chain.winch_cable_len_m - span);
                            const float tension_n = dt_vf::clampf(v.chain.last_tension_n / 8000.0f, 0.0f, 1.0f);
                            const float sag = dt_vf::clampf(slack * 0.35f + span * 0.015f * (1.0f - tension_n), 0.0f, 1.6f);
                            constexpr int kSegs = 4;
                            const TyreDefVS zero_tyre{};
                            LightPS cable_lp = veh_light;
                            const dt_vf::Vec3 ab = b_rel - a_rel;
                            for (int s = 0; s < kSegs; ++s) {
                                const float t0 = static_cast<float>(s) / static_cast<float>(kSegs);
                                const float t1 = static_cast<float>(s + 1) / static_cast<float>(kSegs);
                                dt_vf::Vec3 p0 = a_rel + ab * t0;
                                dt_vf::Vec3 p1 = a_rel + ab * t1;
                                p0.y -= 4.0f * sag * t0 * (1.0f - t0);
                                p1.y -= 4.0f * sag * t1 * (1.0f - t1);
                                const dt_vf::Vec3 seg = p1 - p0;
                                const float seg_len = dt_vf::length(seg);
                                if (seg_len < 1e-4f) continue;
                                const dt_vf::Vec3 fwd = seg * (1.0f / seg_len);
                                const dt_vf::Vec3 ref_up = (dt_vf::absf(fwd.y) < 0.92f) ? dt_vf::Vec3{0.0f, 1.0f, 0.0f} : dt_vf::Vec3{1.0f, 0.0f, 0.0f};
                                const dt_vf::Vec3 right = dt_vf::normalize_or(dt_vf::cross(ref_up, fwd), {1.0f, 0.0f, 0.0f});
                                const dt_vf::Vec3 up = dt_vf::cross(fwd, right);
                                dt_vf::Mat3 rot_m{};
                                rot_m.m[0] = right.x; rot_m.m[1] = up.x; rot_m.m[2] = fwd.x;
                                rot_m.m[3] = right.y; rot_m.m[4] = up.y; rot_m.m[5] = fwd.y;
                                rot_m.m[6] = right.z; rot_m.m[7] = up.z; rot_m.m[8] = fwd.z;
                                PartVS cvs{};
                                float cm[16]{};
                                float cmvp[16]{};
                                build_col_major_model(rot_m, {1.0f, 1.0f, seg_len}, p0, cm);
                                mul_col_major_mat4(view_proj, cm, cmvp);
                                for (int k = 0; k < 16; ++k) {
                                    cvs.mvp[k] = cmvp[k];
                                    cvs.model[k] = cm[k];
                                    cvs.view_rot[k] = view_mat[k];
                                }
                                cvs.veh_params[0] = veh_rel.y;
                                cvs.veh_params[1] = 0.0f;
                                cvs.veh_params[2] = 0.0f;
                                cvs.veh_params[3] = 0.0f;
                                gpu.push_vs_uniform(cmd, 0u, &cvs, sizeof(PartVS));
                                gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));
                                gpu.push_ps_uniform(cmd, 0u, &cable_lp, sizeof(LightPS));
                                gpu.draw_indexed(pass, kWinchCableIdxCount, 1u, 0u, 0, 0u);

                                if (mv_active) {
                                    DtTemporalRigidDraw mvd{};
                                    mvd.vertex_buffer = winch_cable_vb;
                                    mvd.index_buffer = winch_cable_ib;
                                    mvd.vertex_stride = sizeof(dt_vf_mesh::Vertex32);
                                    mvd.index_size = kIndex32Bit;
                                    mvd.index_count = kWinchCableIdxCount;
                                    mvd.first_index = 0u;
                                    mvd.base_vertex = 0;
                                    mvd.owner_id = v.instance_uid;
                                    mvd.part_id = 0x2000u + static_cast<uint32_t>(s);
                                    for (int k = 0; k < 16; ++k) mvd.mvp[k] = cvs.mvp[k];
                                    for (int k = 0; k < 12; ++k) mvd.model_basis[k] = cvs.model[k];
                                    mvd.anchor[0] = static_cast<double>(cam_world[0]);
                                    mvd.anchor[1] = static_cast<double>(cam_world[1]);
                                    mvd.anchor[2] = static_cast<double>(cam_world[2]);
                                    temporal_mv_svc->submit_rigid_draw(&mvd);
                                }
                            }
                        }
                    }
                    gpu.end_render(pass);
                }
            }

            // 2) TRANSPARENT PASS (cab glass + terrain-conforming ground contact shadow)
            {
                const bool far_lod = (!occupied_local && veh_dist_sq[vi] > detail_far_m * detail_far_m);
                ColorTarget target{};
                target.texture = scene_tex; target.load = kLoadOpLoad; target.store = kStoreOpStore;
                DepthTarget dt{};
                dt.texture = depth_tex; dt.load = kLoadOpLoad; dt.store = kStoreOpStore;
                dt.stencil_load = kLoadOpDontCare; dt.stencil_store = kLoadOpDontCare;

                void* pass = gpu.begin_render(cmd, &target, 1u, &dt);
                if (pass) {
                    gpu.bind_pipeline(pass, pipe_transparent);
                    gpu.set_viewport(pass, &vp);
                    gpu.set_scissor(pass, &scissor);
                    gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                    gpu.bind_index(pass, &ib_bind, kIndex32Bit);

                    const float agl = dt_vf::maxf(0.0f, static_cast<float>(draw_pos.y) - draw_gnd);
                    for (uint32_t ci = 0u; ci < mesh.chunk_count; ++ci) {
                        const auto& ch = mesh.chunks[ci];
                        if (ch.bucket != dt_vf_mesh::BUCKET_GLASS && ch.bucket != dt_vf_mesh::BUCKET_SHADOW) continue;
                        if (far_lod && ch.bucket == dt_vf_mesh::BUCKET_SHADOW) continue;
                        if (ch.part_id >= mesh.part_count || ch.index_count == 0u || !scratch_part_vis[ch.part_id]) continue;

                        LightPS lp = veh_light;
                        if (ch.bucket == dt_vf_mesh::BUCKET_GLASS) {
                            lp.sky_horizon[3] = 0.0f;
                            lp.mach_param[3] = (occupied_local && v.cab_camera) ? 0.14f : 0.94f;
                        } else {
                            const float sh_fade = 1.0f - dt_vf::clampf((agl - 0.5f) / 6.0f, 0.0f, 1.0f);
                            if (sh_fade < 0.02f) continue;
                            lp.sky_horizon[3] = 3.0f;
                            lp.mach_param[3] = sh_fade * dt_vf::lerpf(0.95f, 0.35f, night);
                        }
                        gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                        gpu.push_vs_uniform(cmd, 1u, &scratch_tyre_vs[ch.part_id], sizeof(TyreDefVS));
                        gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                        gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                    }

                    // 2b) ADDITIVE HDR LIGHT FX PASS (authored BUCKET_LIGHT_FX + declarative beam cones & lens glows)
                    if (pipe_light_fx) {
                        draw_vehicle_light_fx(
                            pass, cmd, mesh, v, bp, draw_pos, veh_basis, veh_rel,
                            view_proj, view_mat, cam_world, veh_light, occupied_local, far_lod, night);
                    }
                    gpu.end_render(pass);
                }
            }
            ++vehicles_drawn;
        }
        ++frames_drawn;
    }

private:
    bool create_shadow_pipeline(void* dev, uint32_t shadow_depth_fmt) {
        if (!gpu.create_shader || !gpu.create_pipeline || !gpu.release_shader || shadow_depth_fmt == 0u) {
            return false;
        }
#ifdef VF_NO_EMBEDDED_SHADERS
        static constexpr uint8_t kStubShader[4] = {0u, 0u, 0u, 0u};
        const ShaderInfo vs_info{
            sizeof(kStubShader), kStubShader, "vs_main",
            kFormatDxil, 0u, 0u, 0u, 0u, 2u, 0u
        };
        const ShaderInfo ps_sh_info{
            sizeof(kStubShader), kStubShader, "ps_shadow",
            kFormatDxil, 1u, 0u, 0u, 0u, 0u, 0u
        };
#else
        const ShaderInfo vs_info{
            vf_shaders::vs_main_dxil_len, vf_shaders::vs_main_dxil, "vs_main",
            kFormatDxil, 0u, 0u, 0u, 0u, 2u, 0u // 2 VS uniform buffers: PartVS (b0) + TyreDefVS (b1)
        };
        const ShaderInfo ps_sh_info{
            vf_shaders::ps_shadow_dxil_len, vf_shaders::ps_shadow_dxil, "ps_shadow",
            kFormatDxil, 1u, 0u, 0u, 0u, 0u, 0u // 0 PS samplers, 0 PS uniforms, 0 color targets
        };
#endif
        void* vs = gpu.create_shader(dev, &vs_info);
        void* ps_sh = vs ? gpu.create_shader(dev, &ps_sh_info) : nullptr;
        if (!vs || !ps_sh) {
            if (ps_sh) gpu.release_shader(dev, ps_sh);
            if (vs) gpu.release_shader(dev, vs);
            return false;
        }

        const VertexBufferLayout vlayout{0u, sizeof(dt_vf_mesh::Vertex32), 0u, 0u};
        const VertexAttribute vattrs[4]{
            {0u, 0u, kVfFloat3, 0u},
            {1u, 0u, kVfFloat3, 12u},
            {2u, 0u, kVfUbyte4Norm, 24u},
            {3u, 0u, kVfUbyte4Norm, 28u},
        };

        // Depth-only shadow caster PSO: 0 color targets, standard non-reversed Z (SDL_GPU_COMPAREOP_LESS = 2)
        GraphicsPipelineInfo info{};
        info.vertex_shader = vs;
        info.pixel_shader = ps_sh;
        info.input = {&vlayout, 1u, vattrs, 4u};
        info.topology = 0u;
        info.raster.cull = 0u;
        info.depth.compare = kCompareLess;
        info.depth.test = true;
        info.depth.write = true;
        info.targets = {nullptr, 0u, shadow_depth_fmt, true};
        pipe_shadow = gpu.create_pipeline(dev, &info);

        gpu.release_shader(dev, ps_sh);
        gpu.release_shader(dev, vs);
        return (pipe_shadow != nullptr);
    }

    bool create_pipelines(void* dev, uint32_t cur_depth_fmt) {
        if (!gpu.create_shader || !gpu.create_pipeline || !gpu.release_shader) return false;
#ifdef VF_NO_EMBEDDED_SHADERS
        static constexpr uint8_t kStubShader[4] = {0u, 0u, 0u, 0u};
        const ShaderInfo vs_info{
            sizeof(kStubShader), kStubShader, "vs_main",
            kFormatDxil, 0u, 0u, 0u, 0u, 2u, 0u
        };
        const ShaderInfo ps_opq_info{
            sizeof(kStubShader), kStubShader, "ps_opaque",
            kFormatDxil, 1u, 0u, 0u, 0u, 2u, 0u
        };
        const ShaderInfo ps_opq_sh_info{
            sizeof(kStubShader), kStubShader, "ps_opaque",
            kFormatDxil, 1u, 1u, 0u, 0u, 3u, 0u
        };
        const ShaderInfo ps_trn_info{
            sizeof(kStubShader), kStubShader, "ps_transparent",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
        const ShaderInfo ps_cab_info{
            sizeof(kStubShader), kStubShader, "ps_cab_display",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
#else
        const ShaderInfo vs_info{
            vf_shaders::vs_main_dxil_len, vf_shaders::vs_main_dxil, "vs_main",
            kFormatDxil, 0u, 0u, 0u, 0u, 2u, 0u // 2 VS uniform buffers: PartVS (b0) + TyreDefVS (b1)
        };
        const ShaderInfo ps_opq_info{
            vf_shaders::ps_opaque_dxil_len, vf_shaders::ps_opaque_dxil, "ps_opaque",
            kFormatDxil, 1u, 0u, 0u, 0u, 2u, 0u // 2 PS uniform buffers: LightPS (b0) + Lights0 (b1)
        };
        const ShaderInfo ps_opq_sh_info{
            vf_shaders::ps_opaque_shadow_dxil_len, vf_shaders::ps_opaque_shadow_dxil, "ps_opaque",
            kFormatDxil, 1u, 1u, 0u, 0u, 3u, 0u // 1 PS sampler (shadow atlas) + 3 PS uniforms: LightPS (b0) + Lights0 (b1) + ShadowPS (b2)
        };
        const ShaderInfo ps_trn_info{
            vf_shaders::ps_transparent_dxil_len, vf_shaders::ps_transparent_dxil, "ps_transparent",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
        const ShaderInfo ps_cab_info{
            vf_shaders::ps_cab_display_dxil_len, vf_shaders::ps_cab_display_dxil, "ps_cab_display",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
#endif

        void* vs = gpu.create_shader(dev, &vs_info);
        void* ps_opq = vs ? gpu.create_shader(dev, &ps_opq_info) : nullptr;
        void* ps_trn = ps_opq ? gpu.create_shader(dev, &ps_trn_info) : nullptr;
        void* ps_cab = ps_trn ? gpu.create_shader(dev, &ps_cab_info) : nullptr;
        if (!vs || !ps_opq || !ps_trn || !ps_cab) {
            if (ps_cab) gpu.release_shader(dev, ps_cab);
            if (ps_trn) gpu.release_shader(dev, ps_trn);
            if (ps_opq) gpu.release_shader(dev, ps_opq);
            if (vs) gpu.release_shader(dev, vs);
            return false;
        }
        // CSM-receiving opaque shader is best-effort: pipe_opaque remains 0-sampler fallback if absent
        void* ps_opq_sh = gpu.create_shader(dev, &ps_opq_sh_info);

        const VertexBufferLayout vlayout{0u, sizeof(dt_vf_mesh::Vertex32), 0u, 0u};
        const VertexAttribute vattrs[4]{
            {0u, 0u, kVfFloat3, 0u},
            {1u, 0u, kVfFloat3, 12u},
            {2u, 0u, kVfUbyte4Norm, 24u},
            {3u, 0u, kVfUbyte4Norm, 28u},
        };

        // Opaque dual-MRT pipelines (scene + normal_depth, reversed-Z depth test + write)
        {
            ColorBlend opq_blend{};
            opq_blend.write_mask = 0xFu;
            opq_blend.blend = false;
            opq_blend.use_mask = true;
            const ColorFormat colors[2]{
                {kTexRgba16F, opq_blend},
                {kTexRgba16F, opq_blend},
            };
            GraphicsPipelineInfo info{};
            info.vertex_shader = vs;
            info.pixel_shader = ps_opq;
            info.input = {&vlayout, 1u, vattrs, 4u};
            info.topology = 0u;
            info.raster.cull = 0u;
            info.depth.compare = kCompareGeq;
            info.depth.test = true;
            info.depth.write = true;
            info.targets = {colors, 2u, cur_depth_fmt, true};
            pipe_opaque = gpu.create_pipeline(dev, &info);
            if (ps_opq_sh) {
                info.pixel_shader = ps_opq_sh;
                pipe_opaque_shadow = gpu.create_pipeline(dev, &info);
            }
            info.pixel_shader = ps_cab;
            pipe_cab_display = gpu.create_pipeline(dev, &info);
        }

        // Transparent alpha-blended pipeline (scene only, reversed-Z depth test, no depth write)
        {
            ColorBlend blend{};
            blend.src_rgb = kBlendSrcAlpha;
            blend.dst_rgb = kBlendOneMinusSrcAlpha;
            blend.rgb = kBlendOpAdd;
            blend.src_alpha = kBlendOne;
            blend.dst_alpha = kBlendOneMinusSrcAlpha;
            blend.alpha = kBlendOpAdd;
            blend.write_mask = 0xFu;
            blend.blend = true;
            blend.use_mask = true;

            const ColorFormat colors[1]{{kTexRgba16F, blend}};
            GraphicsPipelineInfo info{};
            info.vertex_shader = vs;
            info.pixel_shader = ps_trn;
            info.input = {&vlayout, 1u, vattrs, 4u};
            info.topology = 0u;
            info.raster.cull = 0u;
            info.depth.compare = kCompareGeq;
            info.depth.test = true;
            info.depth.write = false;
            info.targets = {colors, 1u, cur_depth_fmt, true};
            pipe_transparent = gpu.create_pipeline(dev, &info);
        }

        // Additive HDR Light FX pipeline (volumetric headlight/worklight cones + lens glows + beacon flashes)
        {
            ColorBlend add_blend{};
            add_blend.src_rgb = kBlendSrcAlpha;
            add_blend.dst_rgb = kBlendOne;
            add_blend.rgb = kBlendOpAdd;
            add_blend.src_alpha = kBlendZero;
            add_blend.dst_alpha = kBlendOne;
            add_blend.alpha = kBlendOpAdd;
            add_blend.write_mask = 0xFu;
            add_blend.blend = true;
            add_blend.use_mask = true;

            const ColorFormat colors[1]{{kTexRgba16F, add_blend}};
            GraphicsPipelineInfo info{};
            info.vertex_shader = vs;
            info.pixel_shader = ps_trn;
            info.input = {&vlayout, 1u, vattrs, 4u};
            info.topology = 0u;
            info.raster.cull = 0u;
            info.depth.compare = kCompareGeq;
            info.depth.test = true;
            info.depth.write = false;
            info.targets = {colors, 1u, cur_depth_fmt, true};
            pipe_light_fx = gpu.create_pipeline(dev, &info);
        }

        if (ps_opq_sh) gpu.release_shader(dev, ps_opq_sh);
        gpu.release_shader(dev, ps_cab);
        gpu.release_shader(dev, ps_trn);
        gpu.release_shader(dev, ps_opq);
        gpu.release_shader(dev, vs);
        return (pipe_opaque != nullptr) && (pipe_transparent != nullptr)
            && (pipe_light_fx != nullptr) && (pipe_cab_display != nullptr);
    }

    bool upload_mesh(void* dev, void* cmd, Qh4mCpuMesh& mesh) {
        if (!gpu.create_buffer || !gpu.create_xfer || !gpu.map_xfer || !gpu.unmap_xfer
            || !gpu.begin_copy || !gpu.upload_buf || !gpu.end_copy || !gpu.release_xfer) {
            return false;
        }
        const uint32_t vb_bytes = mesh.vertex_count * sizeof(dt_vf_mesh::Vertex32);
        const uint32_t ib_bytes = mesh.index_count * sizeof(uint32_t);
        if (vb_bytes == 0u || ib_bytes == 0u) return false;

        const BufferCreateInfo vb_ci{kBufUsageVertex, vb_bytes, 0u};
        const BufferCreateInfo ib_ci{kBufUsageIndex, ib_bytes, 0u};
        mesh.vb = gpu.create_buffer(dev, &vb_ci);
        mesh.ib = gpu.create_buffer(dev, &ib_ci);
        if (!mesh.vb || !mesh.ib) {
            if (mesh.vb && gpu.release_buffer) gpu.release_buffer(dev, mesh.vb);
            if (mesh.ib && gpu.release_buffer) gpu.release_buffer(dev, mesh.ib);
            mesh.vb = nullptr;
            mesh.ib = nullptr;
            return false;
        }

        const uint32_t total = vb_bytes + ib_bytes;
        const TransferBufferCreateInfo xfer_ci{kXferUpload, total, 0u};
        void* xfer = gpu.create_xfer(dev, &xfer_ci);
        if (!xfer) return false;

        void* mapped = gpu.map_xfer(dev, xfer, false);
        if (!mapped) {
            gpu.release_xfer(dev, xfer);
            return false;
        }
        auto copy_fast = [](uint8_t* dst, const uint8_t* src, uint32_t n) {
            uint32_t i = 0u;
            for (; i + 8u <= n; i += 8u) {
                uint64_t w;
                __builtin_memcpy(&w, src + i, sizeof(w));
                __builtin_memcpy(dst + i, &w, sizeof(w));
            }
            for (; i < n; ++i) dst[i] = src[i];
        };
        auto* dst = static_cast<uint8_t*>(mapped);
        copy_fast(dst, reinterpret_cast<const uint8_t*>(mesh.vertices), vb_bytes);
        copy_fast(dst + vb_bytes, reinterpret_cast<const uint8_t*>(mesh.indices), ib_bytes);
        gpu.unmap_xfer(dev, xfer);

        void* cpass = gpu.begin_copy(cmd);
        if (!cpass) {
            gpu.release_xfer(dev, xfer);
            return false;
        }
        const TransferBufferLocation vloc{xfer, 0u};
        const BufferRegion vreg{mesh.vb, 0u, vb_bytes};
        gpu.upload_buf(cpass, &vloc, &vreg, false);
        const TransferBufferLocation iloc{xfer, vb_bytes};
        const BufferRegion ireg{mesh.ib, 0u, ib_bytes};
        gpu.upload_buf(cpass, &iloc, &ireg, false);
        gpu.end_copy(cpass);
        gpu.release_xfer(dev, xfer);
        mesh.uploaded = true;
        return true;
    }

    bool ensure_winch_cable_mesh(void* dev, void* cmd) {
        if (winch_cable_vb && winch_cable_ib) return true;
        if (!gpu.create_buffer || !gpu.create_xfer || !gpu.map_xfer || !gpu.unmap_xfer
            || !gpu.begin_copy || !gpu.upload_buf || !gpu.end_copy || !gpu.release_xfer) {
            return false;
        }
        // Build unit-length braided steel hexagonal cable prism along +Z in [0..1], radius 0.015 m
        constexpr float kRad = 0.015f;
        for (uint32_t s = 0u; s < 6u; ++s) {
            const float ang = static_cast<float>(s) * (dt_vf::kTwoPi / 6.0f);
            const float cx = dt_vf::cosf_fast(ang);
            const float cy = dt_vf::sinf_fast(ang);
            auto fill_v = [&](dt_vf_mesh::Vertex32& v, float z) {
                v.pos[0] = cx * kRad; v.pos[1] = cy * kRad; v.pos[2] = z;
                v.normal[0] = cx; v.normal[1] = cy; v.normal[2] = 0.0f;
                v.rgba[0] = 158u; v.rgba[1] = 166u; v.rgba[2] = 176u; v.rgba[3] = 255u;
                v.pbr[0] = 235u; v.pbr[1] = 88u; v.pbr[2] = 232u; v.pbr[3] = 0u;
            };
            fill_v(winch_cable_verts[s], 0.0f);
            fill_v(winch_cable_verts[6u + s], 1.0f);
            const uint32_t s_next = (s + 1u) % 6u;
            const uint32_t base = s * 6u;
            winch_cable_idxs[base + 0u] = s;
            winch_cable_idxs[base + 1u] = s_next;
            winch_cable_idxs[base + 2u] = 6u + s_next;
            winch_cable_idxs[base + 3u] = s;
            winch_cable_idxs[base + 4u] = 6u + s_next;
            winch_cable_idxs[base + 5u] = 6u + s;
        }
        const uint32_t vb_bytes = sizeof(winch_cable_verts);
        const uint32_t ib_bytes = sizeof(winch_cable_idxs);
        const BufferCreateInfo vb_ci{kBufUsageVertex, vb_bytes, 0u};
        const BufferCreateInfo ib_ci{kBufUsageIndex, ib_bytes, 0u};
        winch_cable_vb = gpu.create_buffer(dev, &vb_ci);
        winch_cable_ib = gpu.create_buffer(dev, &ib_ci);
        if (!winch_cable_vb || !winch_cable_ib) {
            if (winch_cable_vb && gpu.release_buffer) gpu.release_buffer(dev, winch_cable_vb);
            if (winch_cable_ib && gpu.release_buffer) gpu.release_buffer(dev, winch_cable_ib);
            winch_cable_vb = nullptr;
            winch_cable_ib = nullptr;
            return false;
        }
        const TransferBufferCreateInfo xfer_ci{kXferUpload, vb_bytes + ib_bytes, 0u};
        void* xfer = gpu.create_xfer(dev, &xfer_ci);
        if (!xfer) return false;
        void* mapped = gpu.map_xfer(dev, xfer, false);
        if (!mapped) { gpu.release_xfer(dev, xfer); return false; }
        __builtin_memcpy(mapped, winch_cable_verts, vb_bytes);
        __builtin_memcpy(static_cast<uint8_t*>(mapped) + vb_bytes, winch_cable_idxs, ib_bytes);
        gpu.unmap_xfer(dev, xfer);
        void* cpass = gpu.begin_copy(cmd);
        if (!cpass) { gpu.release_xfer(dev, xfer); return false; }
        const TransferBufferLocation vloc{xfer, 0u};
        const BufferRegion vreg{winch_cable_vb, 0u, vb_bytes};
        gpu.upload_buf(cpass, &vloc, &vreg, false);
        const TransferBufferLocation iloc{xfer, vb_bytes};
        const BufferRegion ireg{winch_cable_ib, 0u, ib_bytes};
        gpu.upload_buf(cpass, &iloc, &ireg, false);
        gpu.end_copy(cpass);
        gpu.release_xfer(dev, xfer);
        return true;
    }

    bool upload_static_vb_ib(void* dev, void* cmd,
                             const void* verts, uint32_t vb_bytes,
                             const void* idxs, uint32_t ib_bytes,
                             void*& out_vb, void*& out_ib) const {
        if (!gpu.create_buffer || !gpu.create_xfer || !gpu.map_xfer || !gpu.unmap_xfer
            || !gpu.begin_copy || !gpu.upload_buf || !gpu.end_copy || !gpu.release_xfer) {
            return false;
        }
        const BufferCreateInfo vb_ci{kBufUsageVertex, vb_bytes, 0u};
        const BufferCreateInfo ib_ci{kBufUsageIndex, ib_bytes, 0u};
        void* vb = gpu.create_buffer(dev, &vb_ci);
        void* ib = gpu.create_buffer(dev, &ib_ci);
        if (!vb || !ib) {
            if (vb && gpu.release_buffer) gpu.release_buffer(dev, vb);
            if (ib && gpu.release_buffer) gpu.release_buffer(dev, ib);
            return false;
        }
        const TransferBufferCreateInfo xfer_ci{kXferUpload, vb_bytes + ib_bytes, 0u};
        void* xfer = gpu.create_xfer(dev, &xfer_ci);
        if (!xfer) {
            if (gpu.release_buffer) { gpu.release_buffer(dev, vb); gpu.release_buffer(dev, ib); }
            return false;
        }
        void* mapped = gpu.map_xfer(dev, xfer, false);
        if (!mapped) {
            gpu.release_xfer(dev, xfer);
            if (gpu.release_buffer) { gpu.release_buffer(dev, vb); gpu.release_buffer(dev, ib); }
            return false;
        }
        __builtin_memcpy(mapped, verts, vb_bytes);
        __builtin_memcpy(static_cast<uint8_t*>(mapped) + vb_bytes, idxs, ib_bytes);
        gpu.unmap_xfer(dev, xfer);
        void* cpass = gpu.begin_copy(cmd);
        if (!cpass) {
            gpu.release_xfer(dev, xfer);
            if (gpu.release_buffer) { gpu.release_buffer(dev, vb); gpu.release_buffer(dev, ib); }
            return false;
        }
        const TransferBufferLocation vloc{xfer, 0u};
        const BufferRegion vreg{vb, 0u, vb_bytes};
        gpu.upload_buf(cpass, &vloc, &vreg, false);
        const TransferBufferLocation iloc{xfer, vb_bytes};
        const BufferRegion ireg{ib, 0u, ib_bytes};
        gpu.upload_buf(cpass, &iloc, &ireg, false);
        gpu.end_copy(cpass);
        gpu.release_xfer(dev, xfer);
        out_vb = vb;
        out_ib = ib;
        return true;
    }

    const CabInstGpuSlot* find_cab_inst_slot(uint32_t bp_id_hash) const {
        for (uint32_t i = 0u; i < cab_inst_slot_count && i < kMaxCabInstSlots; ++i) {
            if (cab_inst_slots[i].bp_id_hash == bp_id_hash && cab_inst_slots[i].vb && cab_inst_slots[i].ib) {
                return &cab_inst_slots[i];
            }
        }
        return nullptr;
    }

    /* Build declarative 3D Cab Instrumentation VB/IB in bp.cab_display.parent_part_idx local space:
     *   - Slice 0: Left A-Pillar Analog Gauge Pod 3D housing + pillar mounting bracket (pipe_opaque)
     *   - Slice 1: Right Digital Operator Screen quad (pipe_cab_display mode 0)
     *   - Slice 2: Left Analog Gauge Cluster Face quad (pipe_cab_display mode 1) */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    bool ensure_cab_inst_mesh(void* dev, void* cmd, const dt_vf::VehicleBlueprint& bp) {
        if (find_cab_inst_slot(bp.id_hash) != nullptr) return true;
        if (cab_inst_slot_count >= kMaxCabInstSlots) return false;
        const auto& cd = bp.cab_display;
        if (!cd.has_right_digital && !cd.has_left_analog) return false;

        uint32_t vc = 0u;
        uint32_t ic = 0u;
        auto emit_quad = [&](const dt_vf::Vec3& c, const dt_vf::Vec3& u_ax, const dt_vf::Vec3& v_ax,
                             const dt_vf::Vec3& nrm, float hw, float hh,
                             const uint8_t rgba[4], const uint8_t pbr[4], bool uv_in_rg) {
            const uint32_t base = vc;
            const float su[4] = {-1.0f,  1.0f,  1.0f, -1.0f};
            const float sv[4] = {-1.0f, -1.0f,  1.0f,  1.0f};
            const uint8_t u8[4] = {0u, 255u, 255u, 0u};
            const uint8_t v8[4] = {0u, 0u, 255u, 255u};
            for (int k = 0; k < 4; ++k) {
                auto& vt = cab_inst_verts[vc++];
                const dt_vf::Vec3 p = c + u_ax * (su[k] * hw) + v_ax * (sv[k] * hh);
                vt.pos[0] = p.x; vt.pos[1] = p.y; vt.pos[2] = p.z;
                vt.normal[0] = nrm.x; vt.normal[1] = nrm.y; vt.normal[2] = nrm.z;
                if (uv_in_rg) {
                    vt.rgba[0] = u8[k]; vt.rgba[1] = v8[k]; vt.rgba[2] = rgba[2]; vt.rgba[3] = 255u;
                } else {
                    for (int j = 0; j < 4; ++j) vt.rgba[j] = rgba[j];
                }
                for (int j = 0; j < 4; ++j) vt.pbr[j] = pbr[j];
            }
            cab_inst_idxs[ic++] = base + 0u; cab_inst_idxs[ic++] = base + 1u; cab_inst_idxs[ic++] = base + 2u;
            cab_inst_idxs[ic++] = base + 0u; cab_inst_idxs[ic++] = base + 2u; cab_inst_idxs[ic++] = base + 3u;
        };

        auto emit_box = [&](const dt_vf::Vec3& c, const dt_vf::Vec3& u_ax, const dt_vf::Vec3& v_ax,
                            const dt_vf::Vec3& w_ax, float hx, float hy, float hz,
                            const uint8_t rgba[4], const uint8_t pbr[4]) {
            emit_quad(c + w_ax *  hz, u_ax,        v_ax,       w_ax,        hx, hy, rgba, pbr, false);
            emit_quad(c + w_ax * -hz, u_ax * -1.f, v_ax,       w_ax * -1.f, hx, hy, rgba, pbr, false);
            emit_quad(c + u_ax *  hx, w_ax * -1.f, v_ax,       u_ax,        hz, hy, rgba, pbr, false);
            emit_quad(c + u_ax * -hx, w_ax,        v_ax,       u_ax * -1.f, hz, hy, rgba, pbr, false);
            emit_quad(c + v_ax *  hy, u_ax,        w_ax * -1.f, v_ax,       hx, hz, rgba, pbr, false);
            emit_quad(c + v_ax * -hy, u_ax,        w_ax,       v_ax * -1.f, hx, hz, rgba, pbr, false);
        };

        const bool large_cab = bp.meta.has_cap(dt_vf::kCapDepthHold);
        const dt_vf::Vec3 u_r = cd.right_right;
        const dt_vf::Vec3 v_r = cd.right_up;
        const dt_vf::Vec3 w_r = cd.right_fwd;
        const dt_vf::Vec3 u_l = cd.left_right;
        const dt_vf::Vec3 v_l = cd.left_up;
        const dt_vf::Vec3 w_l = cd.left_fwd;
        const dt_vf::Vec3 left_housing_c = cd.left_origin;
        const dt_vf::Vec3 right_screen_c = cd.right_origin;

        const uint8_t pod_rgba[4] = {44u, 48u, 54u, 255u};
        const uint8_t pod_pbr[4]  = {232u, 132u, 82u, 1u};
        const float pod_hx = large_cab ? 0.0880f : 0.0796f;
        const float pod_hy = large_cab ? 0.0660f : 0.0602f;
        const float pod_hz = large_cab ? 0.0150f : 0.0129f;
        emit_box(left_housing_c, u_l, v_l, w_l, pod_hx, pod_hy, pod_hz, pod_rgba, pod_pbr);

        // Support bracket connecting left analog pod to cab pillar/console
        const dt_vf::Vec3 st_a = large_cab ? (left_housing_c + dt_vf::Vec3{0.060f, 0.0f, 0.040f})
                                           : (left_housing_c + dt_vf::Vec3{0.006f, -0.3079f, -0.0671f});
        const dt_vf::Vec3 st_b = large_cab ? (left_housing_c + dt_vf::Vec3{0.005f, 0.0f, 0.010f})
                                           : (left_housing_c + dt_vf::Vec3{0.006f, -0.0155f,  0.0189f});
        const dt_vf::Vec3 st_dir = dt_vf::normalize_or(st_b - st_a, {0.0f, 1.0f, 0.0f});
        const float st_half = dt_vf::maxf(0.01f, dt_vf::length(st_b - st_a) * 0.5f);
        const dt_vf::Vec3 st_ref = (dt_vf::absf(st_dir.x) < 0.85f) ? dt_vf::Vec3{1.0f, 0.0f, 0.0f} : dt_vf::Vec3{0.0f, 1.0f, 0.0f};
        const dt_vf::Vec3 st_w = dt_vf::normalize_or(dt_vf::cross(st_ref, st_dir), {0.0f, 0.0f, 1.0f});
        const dt_vf::Vec3 st_u = dt_vf::cross(st_dir, st_w);
        emit_box((st_a + st_b) * 0.5f, st_u, st_dir, st_w,
                 large_cab ? 0.0120f : 0.0103f, st_half, large_cab ? 0.0140f : 0.0125f, pod_rgba, pod_pbr);

        const uint8_t scr_rgba[4] = {0u, 0u, 0u, 255u};
        const uint8_t scr_pbr[4]  = {255u, 48u, 0u, 1u};
        const float r_hw = large_cab ? 0.1440f : 0.06708f;
        const float r_hh = large_cab ? 0.0960f : 0.04816f;
        emit_quad(right_screen_c, u_r, v_r, w_r, r_hw, r_hh, scr_rgba, scr_pbr, true);

        const uint8_t gau_rgba[4] = {0u, 0u, 255u, 255u};
        const float l_hw = large_cab ? 0.0740f : 0.0680f;
        const float l_hh = large_cab ? 0.0540f : 0.0500f;
        const dt_vf::Vec3 left_gauge_c = left_housing_c + w_l * (pod_hz + 0.0019f);
        emit_quad(left_gauge_c, u_l, v_l, w_l, l_hw, l_hh, gau_rgba, scr_pbr, true);

        if (vc != kCabInstVertCount || ic != kCabInstIdxCount) return false;

        void* vb = nullptr;
        void* ib = nullptr;
        if (!upload_static_vb_ib(dev, cmd, cab_inst_verts, sizeof(cab_inst_verts),
                                 cab_inst_idxs, sizeof(cab_inst_idxs), vb, ib)) {
            return false;
        }
        auto& slot = cab_inst_slots[cab_inst_slot_count++];
        slot.bp_id_hash = bp.id_hash;
        slot.vb = vb;
        slot.ib = ib;
        // Exact geometric aspect ratios matching emitted quad half-extents:
        //   TX240: 0.1440 / 0.0960 = 1.5000f (digital), 0.0740 / 0.0540 = 1.3704f (analog)
        //   S70:   0.06708 / 0.04816 = 1.3929f (digital), 0.0680 / 0.0500 = 1.3600f (analog)
        slot.right_aspect = r_hw / r_hh;
        slot.left_aspect  = l_hw / l_hh;
        return true;
    }

    /* Build Class-1 Baja Buggy center digital dash overlay quad in p0 (tub_chassis) local space.
     * Verified front face of buggy_1seater.qh4m p0 ch42 (v133958..v133961):
     *   X in [-0.112, +0.112], bottom (Y=0.759614, Z=0.421035), top (Y=0.849013, Z=0.450083),
     *   tilted 18 deg toward cockpit camera; offset +2.5 mm along face normal to eliminate Z-fighting. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    bool ensure_baja_cab_inst_mesh(void* dev, void* cmd) {
        if (baja_cab_vb && baja_cab_ib) return true;
        const dt_vf::Vec3 u_ax{-1.0f, 0.0f, 0.0f};                  // Driver screen-right (-X)
        const dt_vf::Vec3 v_ax{ 0.0f, 0.951057f,  0.309017f};       // Screen-up along 18 deg dash tilt
        const dt_vf::Vec3 w_ax{ 0.0f, 0.309017f, -0.951057f};       // Outward normal facing cockpit camera
        const dt_vf::Vec3 base_c{0.0f, 0.804314f, 0.435559f};
        const dt_vf::Vec3 c = base_c + w_ax * 0.0025f;              // +2.5 mm toward cockpit eye

        static constexpr float su[4] = {-1.0f,  1.0f,  1.0f, -1.0f};
        static constexpr float sv[4] = {-1.0f, -1.0f,  1.0f,  1.0f};
        static constexpr uint8_t u8[4] = {0u, 255u, 255u, 0u};
        static constexpr uint8_t v8[4] = {0u, 0u, 255u, 255u};
        for (uint32_t k = 0u; k < 4u; ++k) {
            auto& vt = baja_cab_verts[k];
            const dt_vf::Vec3 p = c + u_ax * (su[k] * kBajaDashHalfW) + v_ax * (sv[k] * kBajaDashHalfH);
            vt.pos[0] = p.x; vt.pos[1] = p.y; vt.pos[2] = p.z;
            vt.normal[0] = w_ax.x; vt.normal[1] = w_ax.y; vt.normal[2] = w_ax.z;
            vt.rgba[0] = u8[k]; vt.rgba[1] = v8[k]; vt.rgba[2] = 0u; vt.rgba[3] = 255u;
            vt.pbr[0]  = 255u;  vt.pbr[1]  = 48u;   vt.pbr[2]  = 0u; vt.pbr[3]  = 1u;
        }
        baja_cab_idxs[0] = 0u; baja_cab_idxs[1] = 1u; baja_cab_idxs[2] = 2u;
        baja_cab_idxs[3] = 0u; baja_cab_idxs[4] = 2u; baja_cab_idxs[5] = 3u;

        return upload_static_vb_ib(dev, cmd, baja_cab_verts, sizeof(baja_cab_verts),
                                   baja_cab_idxs, sizeof(baja_cab_idxs), baja_cab_vb, baja_cab_ib);
    }

    /* Build shared unit GPU volumetric dual-sheath beam cone (z in [0..1]) and radial glow billboard quad (xy in [-1..+1]). */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    bool ensure_light_fx_meshes(void* dev, void* cmd) {
        if (!light_cone_vb || !light_cone_ib) {
            uint32_t vc = 0u;
            uint32_t ic = 0u;
            auto add_sheath = [&](const float* zs, const float* rs, const uint8_t* as, uint32_t rings) {
                const uint32_t base_v = vc;
                for (uint32_t ri = 0u; ri < rings; ++ri) {
                    const float z = zs[ri];
                    const float rad = rs[ri];
                    const uint8_t a8 = as[ri];
                    for (uint32_t s = 0u; s < kLightConeSegs; ++s) {
                        const float ang = static_cast<float>(s) * (dt_vf::kTwoPi / static_cast<float>(kLightConeSegs));
                        const float cx = dt_vf::cosf_fast(ang);
                        const float sy = dt_vf::sinf_fast(ang);
                        auto& vt = light_cone_verts[vc++];
                        vt.pos[0] = cx * rad;
                        vt.pos[1] = sy * rad;
                        vt.pos[2] = z;
                        // Pure radial normal preserves unit direction under non-uniform {beam_r1, beam_r1, beam_len} scale
                        vt.normal[0] = cx;
                        vt.normal[1] = sy;
                        vt.normal[2] = 0.0f;
                        vt.rgba[0] = 255u; vt.rgba[1] = 255u; vt.rgba[2] = 255u; vt.rgba[3] = a8;
                        vt.pbr[0]  = 255u; vt.pbr[1]  = 255u; vt.pbr[2]  = 0u;   vt.pbr[3]  = 0u;
                    }
                }
                for (uint32_t ri = 0u; ri + 1u < rings; ++ri) {
                    const uint32_t r0 = base_v + ri * kLightConeSegs;
                    const uint32_t r1 = base_v + (ri + 1u) * kLightConeSegs;
                    for (uint32_t s = 0u; s < kLightConeSegs; ++s) {
                        const uint32_t sn = (s + 1u) % kLightConeSegs;
                        light_cone_idxs[ic++] = r0 + s;
                        light_cone_idxs[ic++] = r0 + sn;
                        light_cone_idxs[ic++] = r1 + sn;
                        light_cone_idxs[ic++] = r0 + s;
                        light_cone_idxs[ic++] = r1 + sn;
                        light_cone_idxs[ic++] = r1 + s;
                    }
                }
            };
            static constexpr float kOuterZ[4]   = {0.00f, 0.25f, 0.65f, 1.00f};
            static constexpr float kOuterR[4]   = {0.06f, 0.295f, 0.671f, 1.00f};
            static constexpr uint8_t kOuterA[4] = {195u,  112u,   38u,    0u};
            static constexpr float kInnerZ[3]   = {0.00f, 0.30f, 0.72f};
            static constexpr float kInnerR[3]   = {0.035f, 0.165f, 0.340f};
            static constexpr uint8_t kInnerA[3] = {245u,  105u,   0u};
            add_sheath(kOuterZ, kOuterR, kOuterA, 4u);
            add_sheath(kInnerZ, kInnerR, kInnerA, 3u);
            if (vc == kLightConeVertCount && ic == kLightConeIdxCount) {
                upload_static_vb_ib(dev, cmd, light_cone_verts, sizeof(light_cone_verts),
                                    light_cone_idxs, sizeof(light_cone_idxs), light_cone_vb, light_cone_ib);
            }
        }
        if (!light_glow_vb || !light_glow_ib) {
            static constexpr float kQx[4] = {-1.0f,  1.0f,  1.0f, -1.0f};
            static constexpr float kQy[4] = {-1.0f, -1.0f,  1.0f,  1.0f};
            for (uint32_t k = 0u; k < 4u; ++k) {
                auto& vt = light_glow_verts[k];
                vt.pos[0] = kQx[k]; vt.pos[1] = kQy[k]; vt.pos[2] = 0.0f;
                vt.normal[0] = 0.0f; vt.normal[1] = 0.0f; vt.normal[2] = 1.0f;
                vt.rgba[0] = 255u; vt.rgba[1] = 255u; vt.rgba[2] = 255u; vt.rgba[3] = 255u;
                vt.pbr[0]  = 255u; vt.pbr[1]  = 255u; vt.pbr[2]  = 0u;   vt.pbr[3]  = 0u;
            }
            light_glow_idxs[0] = 0u; light_glow_idxs[1] = 1u; light_glow_idxs[2] = 2u;
            light_glow_idxs[3] = 0u; light_glow_idxs[4] = 2u; light_glow_idxs[5] = 3u;
            upload_static_vb_ib(dev, cmd, light_glow_verts, sizeof(light_glow_verts),
                                light_glow_idxs, sizeof(light_glow_idxs), light_glow_vb, light_glow_ib);
        }
        return (light_cone_vb != nullptr) && (light_glow_vb != nullptr);
    }

    /* Unified opaque-pass cab instrumentation renderer (re-binds active opaque pipeline + CSM/Lights0 afterward). */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_vehicle_cab_displays(
        void* pass, void* cmd,
        const dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
        const LightPS& veh_light, const dt_vf::DtLights0Cbuf* active_lights0,
        void* active_opaque_pipe, const GpuTextureSamplerBinding* shadow_bind_opt, const ShadowPS* shadow_ps_opt,
        const float cam_world[3], float night, uint32_t sim_tick, bool mv_active
    ) const {
        const CabInstGpuSlot* slot = find_cab_inst_slot(bp.id_hash);
        if (!slot) return;
        const uint32_t cab_p = bp.cab_display.parent_part_idx;
        const BufferBinding cvb{slot->vb, 0u};
        const BufferBinding cib{slot->ib, 0u};
        const TyreDefVS zero_tyre{};
        gpu.bind_vertex(pass, 0u, &cvb, 1u);
        gpu.bind_index(pass, &cib, kIndex32Bit);
        gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[cab_p], sizeof(PartVS));
        gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));

        // Slice 0: Solid 3D Analog Gauge Pod housing + mounting bracket (pipe_opaque)
        gpu.push_ps_uniform(cmd, 0u, &veh_light, sizeof(LightPS));
        gpu.draw_indexed(pass, kCabPodIdxCount, 1u, kCabPodIdxOffset, 0, 0u);

        // Slice 1 & 2: Live GPU SDF Digital Monitor + Illuminated Analog Gauge Cluster
        const bool is_tx240 = bp.meta.has_cap(dt_vf::kCapDepthHold);
        gpu.bind_pipeline(pass, pipe_cab_display);
        if (bp.cab_display.has_right_digital) {
            const float r_asp = (slot->right_aspect > 0.01f) ? slot->right_aspect : (is_tx240 ? 1.5000f : 1.3929f);
            const CabDisplayPS dig_u = compute_cab_display_uniform(
                v, bp, is_tx240 ? kCabPanelTx240Digital : kCabPanelS70Digital, r_asp, night, sim_tick);
            gpu.push_ps_uniform(cmd, 0u, &dig_u, sizeof(CabDisplayPS));
            gpu.draw_indexed(pass, kCabScreenIdxCount, 1u, kCabScreenIdxOffset, 0, 0u);
        }
        if (bp.cab_display.has_left_analog) {
            const float l_asp = (slot->left_aspect > 0.01f) ? slot->left_aspect : (is_tx240 ? 1.3704f : 1.3600f);
            const CabDisplayPS ana_u = compute_cab_display_uniform(
                v, bp, is_tx240 ? kCabPanelTx240Analog : kCabPanelS70Analog, l_asp, night, sim_tick);
            gpu.push_ps_uniform(cmd, 0u, &ana_u, sizeof(CabDisplayPS));
            gpu.draw_indexed(pass, kCabGaugeIdxCount, 1u, kCabGaugeIdxOffset, 0, 0u);
        }

        if (mv_active) {
            DtTemporalRigidDraw mvd{};
            mvd.vertex_buffer = slot->vb;
            mvd.index_buffer = slot->ib;
            mvd.vertex_stride = sizeof(dt_vf_mesh::Vertex32);
            mvd.index_size = kIndex32Bit;
            mvd.index_count = kCabInstIdxCount;
            mvd.first_index = 0u;
            mvd.base_vertex = 0;
            mvd.owner_id = v.instance_uid;
            mvd.part_id = 0x1000u + (bp.id_hash & 0x0FFFu);
            for (int k = 0; k < 16; ++k) mvd.mvp[k] = scratch_part_vs[cab_p].mvp[k];
            for (int k = 0; k < 12; ++k) mvd.model_basis[k] = scratch_part_vs[cab_p].model[k];
            mvd.anchor[0] = static_cast<double>(cam_world[0]);
            mvd.anchor[1] = static_cast<double>(cam_world[1]);
            mvd.anchor[2] = static_cast<double>(cam_world[2]);
            temporal_mv_svc->submit_rigid_draw(&mvd);
        }

        gpu.bind_pipeline(pass, active_opaque_pipe);
        gpu.push_ps_uniform(cmd, 1u, active_lights0, sizeof(dt_vf::DtLights0Cbuf));
        if (shadow_bind_opt && shadow_ps_opt && gpu.bind_fragment_samplers) {
            gpu.bind_fragment_samplers(pass, 0u, shadow_bind_opt, 1u);
            gpu.push_ps_uniform(cmd, 2u, shadow_ps_opt, sizeof(ShadowPS));
        }
    }

    /* Render Baja Buggy live digital center dash overlay quad (parented to p0 tub_chassis, MV part_id = 0x1002u). */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_baja_cab_display(
        void* pass, void* cmd,
        const dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
        const dt_vf::DtLights0Cbuf* active_lights0,
        void* active_opaque_pipe, const GpuTextureSamplerBinding* shadow_bind_opt, const ShadowPS* shadow_ps_opt,
        const float cam_world[3], float night, uint32_t sim_tick, bool mv_active
    ) const {
        if (!baja_cab_vb || !baja_cab_ib) return;
        const BufferBinding cvb{baja_cab_vb, 0u};
        const BufferBinding cib{baja_cab_ib, 0u};
        const TyreDefVS zero_tyre{};
        gpu.bind_vertex(pass, 0u, &cvb, 1u);
        gpu.bind_index(pass, &cib, kIndex32Bit);
        gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[0u], sizeof(PartVS));
        gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));

        gpu.bind_pipeline(pass, pipe_cab_display);
        const CabDisplayPS dash_u = compute_baja_cab_display_uniform(v, bp, kBajaDashAspect, night, sim_tick);
        gpu.push_ps_uniform(cmd, 0u, &dash_u, sizeof(CabDisplayPS));
        gpu.draw_indexed(pass, kBajaCabIdxCount, 1u, 0u, 0, 0u);

        if (mv_active) {
            DtTemporalRigidDraw mvd{};
            mvd.vertex_buffer = baja_cab_vb;
            mvd.index_buffer = baja_cab_ib;
            mvd.vertex_stride = sizeof(dt_vf_mesh::Vertex32);
            mvd.index_size = kIndex32Bit;
            mvd.index_count = kBajaCabIdxCount;
            mvd.first_index = 0u;
            mvd.base_vertex = 0;
            mvd.owner_id = v.instance_uid;
            mvd.part_id = 0x1002u;
            for (int k = 0; k < 16; ++k) mvd.mvp[k] = scratch_part_vs[0u].mvp[k];
            for (int k = 0; k < 12; ++k) mvd.model_basis[k] = scratch_part_vs[0u].model[k];
            mvd.anchor[0] = static_cast<double>(cam_world[0]);
            mvd.anchor[1] = static_cast<double>(cam_world[1]);
            mvd.anchor[2] = static_cast<double>(cam_world[2]);
            temporal_mv_svc->submit_rigid_draw(&mvd);
        }

        gpu.bind_pipeline(pass, active_opaque_pipe);
        gpu.push_ps_uniform(cmd, 1u, active_lights0, sizeof(dt_vf::DtLights0Cbuf));
        if (shadow_bind_opt && shadow_ps_opt && gpu.bind_fragment_samplers) {
            gpu.bind_fragment_samplers(pass, 0u, shadow_bind_opt, 1u);
            gpu.push_ps_uniform(cmd, 2u, shadow_ps_opt, sizeof(ShadowPS));
        }
    }

    /* Render authored BUCKET_LIGHT_FX submeshes + declarative volumetric light cones & radial lens glows. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_vehicle_light_fx(
        void* pass, void* cmd, const Qh4mCpuMesh& mesh,
        const dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
        const dt_vf::Vec3d& draw_pos, const dt_vf::Mat3& veh_basis, const dt_vf::Vec3& veh_rel,
        const float view_proj[16], const float view_mat[16], const float cam_world[3],
        const LightPS& veh_light, bool occupied_local, bool far_lod, float night
    ) const {
        bool bound_fx_pipe = false;
        const TyreDefVS zero_tyre{};

        // 1) Authored BUCKET_LIGHT_FX chunks in the vehicle's QH4M mesh (if any)
        if (v.light_mode >= 1u) {
            for (uint32_t ci = 0u; ci < mesh.chunk_count; ++ci) {
                const auto& ch = mesh.chunks[ci];
                if (ch.bucket != dt_vf_mesh::BUCKET_LIGHT_FX) continue;
                if (ch.part_id >= mesh.part_count || ch.index_count == 0u || !scratch_part_vis[ch.part_id]) continue;
                if (!bound_fx_pipe) {
                    gpu.bind_pipeline(pass, pipe_light_fx);
                    bound_fx_pipe = true;
                }
                LightPS lp = veh_light;
                lp.sky_horizon[3] = 2.0f;
                lp.mach_param[2] = 1.6f;
                lp.mach_param[3] = dt_vf::lerpf(0.16f, 0.52f, night);
                gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));
                gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
            }
        }

        // 2) Declarative volumetric beam cones (Mode 2) + radial lens glow / directional beacon flares (Mode 4)
        if (bp.lights.emitter_count == 0u || !light_cone_vb || !light_cone_ib || !light_glow_vb || !light_glow_ib) {
            return;
        }
        const dt_vf::Vec3d cam_world_d{
            static_cast<double>(cam_world[0]),
            static_cast<double>(cam_world[1]),
            static_cast<double>(cam_world[2]),
        };
        const dt_vf::Vec3 cam_right = dt_vf::normalize_or({view_mat[0], view_mat[4], view_mat[8]}, {1.0f, 0.0f, 0.0f});
        const dt_vf::Vec3 cam_up    = dt_vf::normalize_or({view_mat[1], view_mat[5], view_mat[9]}, {0.0f, 1.0f, 0.0f});
        const dt_vf::Vec3 cam_back  = dt_vf::normalize_or({view_mat[2], view_mat[6], view_mat[10]}, {0.0f, 0.0f, 1.0f});
        dt_vf::Mat3 bill_rot{};
        bill_rot.m[0] = cam_right.x; bill_rot.m[1] = cam_up.x; bill_rot.m[2] = cam_back.x;
        bill_rot.m[3] = cam_right.y; bill_rot.m[4] = cam_up.y; bill_rot.m[5] = cam_back.y;
        bill_rot.m[6] = cam_right.z; bill_rot.m[7] = cam_up.z; bill_rot.m[8] = cam_back.z;

        const dt_vf::VfLightEvalInput eval_in = build_vehicle_light_eval_input(v, bp, occupied_local, night);
        uint32_t bound_mesh_kind = 0u; // 1 = cone, 2 = glow

        for (uint32_t ei = 0u; ei < bp.lights.emitter_count && ei < dt_vf::kMaxLightEmitters; ++ei) {
            const auto& def = bp.lights.emitters[ei];
            if ((def.flags & (dt_vf::kLightEmitBeamCone | dt_vf::kLightEmitLensGlow)) == 0u) continue;
            if (def.part_idx < mesh.part_count && !scratch_part_vis[def.part_idx]) continue;

            const dt_vf::VfLightEvalOut ev = dt_vf::evaluate_light_emitter(def, eval_in);
            if (!ev.active) continue;

            dt_vf::Vec3d em_world_pos{};
            dt_vf::Vec3 em_world_aim{};
            dt_vf::compute_emitter_world_pose(def, ev, v.pose, draw_pos, veh_basis, em_world_pos, em_world_aim);
            const dt_vf::Vec3 em_rel{
                static_cast<float>(em_world_pos.x - cam_world_d.x),
                static_cast<float>(em_world_pos.y - cam_world_d.y),
                static_cast<float>(em_world_pos.z - cam_world_d.z),
            };
            const float dist = dt_vf::length(em_rel);
            const float dist_fade = 1.0f - dt_vf::clampf((dist - 120.0f) / 180.0f, 0.0f, 1.0f);
            if (dist_fade < 0.02f) continue;

            if (!bound_fx_pipe) {
                gpu.bind_pipeline(pass, pipe_light_fx);
                gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));
                bound_fx_pipe = true;
            }

            // Volumetric beam cone (Mode 2)
            if ((def.flags & dt_vf::kLightEmitBeamCone) != 0u && !far_lod
                && def.beam_len_m > 0.05f && def.beam_r1_m > 0.02f) {
                const float cab_soft = (occupied_local && v.cab_camera && dist < 1.8f) ? 0.45f : 1.0f;
                const dt_vf::Vec3 b_fwd = em_world_aim;
                const dt_vf::Vec3 ref_u = (dt_vf::absf(b_fwd.y) < 0.92f)
                    ? dt_vf::Vec3{0.0f, 1.0f, 0.0f} : dt_vf::Vec3{1.0f, 0.0f, 0.0f};
                const dt_vf::Vec3 b_rgt = dt_vf::normalize_or(dt_vf::cross(ref_u, b_fwd), {1.0f, 0.0f, 0.0f});
                const dt_vf::Vec3 b_up  = dt_vf::cross(b_fwd, b_rgt);
                dt_vf::Mat3 b_rot{};
                b_rot.m[0] = b_rgt.x; b_rot.m[1] = b_up.x; b_rot.m[2] = b_fwd.x;
                b_rot.m[3] = b_rgt.y; b_rot.m[4] = b_up.y; b_rot.m[5] = b_fwd.y;
                b_rot.m[6] = b_rgt.z; b_rot.m[7] = b_up.z; b_rot.m[8] = b_fwd.z;

                PartVS pvs{};
                build_col_major_model(b_rot, {def.beam_r1_m, def.beam_r1_m, def.beam_len_m}, em_rel, pvs.model);
                mul_col_major_mat4(view_proj, pvs.model, pvs.mvp);
                for (int k = 0; k < 16; ++k) pvs.view_rot[k] = view_mat[k];
                pvs.veh_params[0] = veh_rel.y;

                LightPS lp = veh_light;
                lp.sky_horizon[3] = 2.0f;
                lp.paint_target[0] = def.color_rgb[0];
                lp.paint_target[1] = def.color_rgb[1];
                lp.paint_target[2] = def.color_rgb[2];
                lp.paint_target[3] = 1.0f;
                lp.mach_param[2] = dt_vf::clampf(1.0f + ev.intensity * 0.22f, 1.0f, 2.8f);
                lp.mach_param[3] = dt_vf::clampf(
                    ev.circuit_gain * dt_vf::lerpf(0.032f, 0.165f, night) * dist_fade * cab_soft, 0.0f, 0.30f);

                if (bound_mesh_kind != 1u) {
                    const BufferBinding cvb{light_cone_vb, 0u};
                    const BufferBinding cib{light_cone_ib, 0u};
                    gpu.bind_vertex(pass, 0u, &cvb, 1u);
                    gpu.bind_index(pass, &cib, kIndex32Bit);
                    bound_mesh_kind = 1u;
                }
                gpu.push_vs_uniform(cmd, 0u, &pvs, sizeof(PartVS));
                gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                gpu.draw_indexed(pass, kLightConeIdxCount, 1u, 0u, 0, 0u);
            }

            // Camera-facing radial lens glow / directional beacon flash (Mode 4)
            if ((def.flags & dt_vf::kLightEmitLensGlow) != 0u && def.glow_size_m > 0.01f) {
                float flare_gain = ev.flare_gain;
                float dir_flash = 0.35f;
                if ((def.flags & dt_vf::kLightEmitDirectionalFlare) != 0u) {
                    dir_flash = dt_vf::evaluate_emitter_world_directional_flash(em_world_aim, em_world_pos, cam_world_d);
                    flare_gain = ev.intensity * (0.15f + 0.85f * dir_flash);
                } else {
                    const dt_vf::Vec3 to_eye = dt_vf::normalize_or(cam_world_d - em_world_pos, cam_back);
                    const float facing = dt_vf::dot(em_world_aim, to_eye);
                    if (facing < -0.15f) continue;
                    const float f_vis = dt_vf::clampf((facing + 0.15f) / 0.55f, 0.0f, 1.0f);
                    flare_gain *= f_vis;
                    dir_flash = f_vis * 0.55f;
                }
                if (flare_gain <= 0.02f) continue;
                const float half_sz = def.glow_size_m * 0.5f * dt_vf::lerpf(0.85f, 1.65f, dir_flash);
                const dt_vf::Vec3 glow_pos = em_rel + cam_back * 0.035f;

                PartVS pvs{};
                build_col_major_model(bill_rot, {half_sz, half_sz, 1.0f}, glow_pos, pvs.model);
                mul_col_major_mat4(view_proj, pvs.model, pvs.mvp);
                for (int k = 0; k < 16; ++k) pvs.view_rot[k] = view_mat[k];
                pvs.veh_params[0] = veh_rel.y;

                LightPS lp = veh_light;
                lp.sky_horizon[3] = 4.0f;
                lp.paint_target[0] = def.color_rgb[0];
                lp.paint_target[1] = def.color_rgb[1];
                lp.paint_target[2] = def.color_rgb[2];
                lp.paint_target[3] = 1.0f;
                lp.mach_param[2] = dt_vf::clampf(1.0f + flare_gain * 0.60f, 1.0f, 5.2f);
                lp.mach_param[3] = dt_vf::clampf(
                    dt_vf::lerpf(0.32f, 0.84f, night) * dt_vf::clampf(flare_gain / 1.4f, 0.15f, 1.0f) * dist_fade,
                    0.0f, 0.95f);

                if (bound_mesh_kind != 2u) {
                    const BufferBinding gvb{light_glow_vb, 0u};
                    const BufferBinding gib{light_glow_ib, 0u};
                    gpu.bind_vertex(pass, 0u, &gvb, 1u);
                    gpu.bind_index(pass, &gib, kIndex32Bit);
                    bound_mesh_kind = 2u;
                }
                gpu.push_vs_uniform(cmd, 0u, &pvs, sizeof(PartVS));
                gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                gpu.draw_indexed(pass, kLightGlowIdxCount, 1u, 0u, 0, 0u);
            }
        }
    }

    /* Render all enabled SplineLoopDef repeated belts/tracks/chains/conveyors in the opaque pass.
     * Kept out-of-line so draw_world_vehicles() stays comfortably below -Wframe-larger-than=3584. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_spline_loops_opaque(
        void* pass, void* cmd, const Qh4mCpuMesh& mesh,
        const dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
        const dt_vf::Mat3& veh_basis, const dt_vf::Vec3& veh_rel,
        const float view_proj[16], const float view_mat[16], const float cam_world[3],
        const LightPS& veh_light, bool far_lod, float veh_dist_sq_hint, bool mv_active
    ) const {
        const TyreDefVS zero_tyre{};
        const bool very_far = far_lod && (veh_dist_sq_hint > 140.0f * 140.0f);
        const uint32_t step = very_far ? 2u : 1u;
        const float alpha = dt_vf::clampf(dt_vf::isfinite_f(v.render_interp_alpha) ? v.render_interp_alpha : 1.0f, 0.0f, 1.0f);

        for (uint32_t li = 0u; li < bp.anim_rig.spline_loop_count && li < dt_vf::kMaxSplineLoops; ++li) {
            const auto& sl = bp.anim_rig.spline_loops[li];
            if (!sl.enabled || sl.instance_count == 0u) continue;
            if (sl.parent_part_idx >= bp.arrangement.part_count || sl.template_part_idx >= mesh.part_count) continue;
            if (!scratch_part_vis[sl.parent_part_idx] || !scratch_part_vis[sl.template_part_idx]) continue;

            const float loop_len = dt_vf::maxf(sl.path.total_length, 1e-3f);
            float travel_m = 0.0f;
            switch (sl.phase_signal) {
            case dt_vf::SplineLoopPhaseSignal::TrackDistL:
                travel_m = dt_vf::lerp_wrap(v.anim.prev_track_dist_l, v.anim.track_dist_l, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::TrackDistR:
                travel_m = dt_vf::lerp_wrap(v.anim.prev_track_dist_r, v.anim.track_dist_r, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::ChainDist:
                travel_m = -dt_vf::lerp_wrap(v.trencher.prev_chain_dist_m, v.trencher.chain_dist_m, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::ConveyorDist:
                travel_m = dt_vf::lerp_wrap(v.trencher.prev_conveyor_dist_m, v.trencher.conveyor_dist_m, alpha, loop_len);
                break;
            default: break;
            }

            LightPS lp = veh_light;
            const uint8_t pa = (sl.template_part_idx < bp.arrangement.part_count)
                ? bp.arrangement.parts[sl.template_part_idx].paint_area
                : dt_vf_mesh::part_flags_paint_area(mesh.parts[sl.template_part_idx].flags);
            if (is_paint_modified(bp.paint, v.paint, pa)) {
                const auto& c = v.paint.colors[pa];
                const auto& d = bp.paint.areas[pa].default_rgb;
                lp.paint_target[0] = c.r; lp.paint_target[1] = c.g; lp.paint_target[2] = c.b; lp.paint_target[3] = 1.0f;
                lp.paint_default[0] = d.r; lp.paint_default[1] = d.g; lp.paint_default[2] = d.b; lp.paint_default[3] = 0.0f;
            }
            gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));
            gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));

            const uint32_t op_off = mesh.part_opaque_offset[sl.template_part_idx];
            const uint32_t op_cnt = mesh.part_opaque_count[sl.template_part_idx];
            if (op_cnt == 0u) continue;
            const dt_vf::Transform& parent_ms = v.pose.model_space[sl.parent_part_idx];
            for (uint32_t k = 0u; k < sl.instance_count; k += step) {
                dt_vf::Transform inst_loc = sl.sample_instance_local(k, travel_m);
                if (step > 1u) {
                    if (sl.axis_mode == dt_vf::SplineLoopAxisMode::XY_RollZ) inst_loc.scale.x *= 1.85f;
                    else inst_loc.scale.z *= 1.85f;
                }
                const dt_vf::Transform inst_veh = dt_vf::combine_transform(parent_ms, inst_loc);
                const dt_vf::Mat3 part_r = dt_vf::quat_to_mat3(inst_veh.rot);
                dt_vf::Mat3 wr{};
                for (int row = 0; row < 3; ++row) {
                    for (int col = 0; col < 3; ++col) {
                        wr.m[row * 3 + col] =
                            veh_basis.m[row * 3 + 0] * part_r.m[0 * 3 + col] +
                            veh_basis.m[row * 3 + 1] * part_r.m[1 * 3 + col] +
                            veh_basis.m[row * 3 + 2] * part_r.m[2 * 3 + col];
                    }
                }
                const dt_vf::Vec3 wp = veh_rel + veh_basis.mul(inst_veh.pos);
                PartVS inst_vs{};
                build_col_major_model(wr, inst_veh.scale, wp, inst_vs.model);
                mul_col_major_mat4(view_proj, inst_vs.model, inst_vs.mvp);
                for (int m = 0; m < 16; ++m) inst_vs.view_rot[m] = view_mat[m];
                inst_vs.veh_params[0] = veh_rel.y;
                gpu.push_vs_uniform(cmd, 0u, &inst_vs, sizeof(PartVS));

                for (uint32_t oi = 0u; oi < op_cnt; ++oi) {
                    const auto& ch = mesh.chunks[mesh.part_opaque_chunks[op_off + oi]];
                    gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                    if (mv_active) {
                        DtTemporalRigidDraw mvd{};
                        mvd.vertex_buffer = mesh.vb;
                        mvd.index_buffer = mesh.ib;
                        mvd.vertex_stride = sizeof(dt_vf_mesh::Vertex32);
                        mvd.index_size = kIndex32Bit;
                        mvd.index_count = ch.index_count;
                        mvd.first_index = ch.first_index;
                        mvd.base_vertex = 0;
                        mvd.owner_id = v.instance_uid;
                        mvd.part_id = 0x3000u + li * 128u + k;
                        for (int m = 0; m < 16; ++m) mvd.mvp[m] = inst_vs.mvp[m];
                        for (int m = 0; m < 12; ++m) mvd.model_basis[m] = inst_vs.model[m];
                        mvd.anchor[0] = static_cast<double>(cam_world[0]);
                        mvd.anchor[1] = static_cast<double>(cam_world[1]);
                        mvd.anchor[2] = static_cast<double>(cam_world[2]);
                        temporal_mv_svc->submit_rigid_draw(&mvd);
                    }
                }
            }
        }
    }

    /* Render all enabled SplineLoopDef repeated track shoes / rock-chain cleats / conveyor flights into a shadow pass. */
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((noinline))
#endif
    void draw_spline_loops_shadow(
        void* pass, void* cmd, const Qh4mCpuMesh& mesh,
        const dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
        const dt_vf::Mat3& veh_basis, const dt_vf::Vec3& veh_rel,
        const float light_vp[16], float veh_dist_sq_hint
    ) const {
        const TyreDefVS zero_tyre{};
        const uint32_t step = (veh_dist_sq_hint > 70.0f * 70.0f) ? 2u : 1u;
        const float alpha = dt_vf::clampf(dt_vf::isfinite_f(v.render_interp_alpha) ? v.render_interp_alpha : 1.0f, 0.0f, 1.0f);

        for (uint32_t li = 0u; li < bp.anim_rig.spline_loop_count && li < dt_vf::kMaxSplineLoops; ++li) {
            const auto& sl = bp.anim_rig.spline_loops[li];
            if (!sl.enabled || sl.instance_count == 0u) continue;
            if (sl.parent_part_idx >= bp.arrangement.part_count || sl.template_part_idx >= mesh.part_count) continue;
            if (!scratch_part_vis[sl.parent_part_idx] || !scratch_part_vis[sl.template_part_idx]) continue;

            const uint32_t op_off = mesh.part_opaque_offset[sl.template_part_idx];
            const uint32_t op_cnt = mesh.part_opaque_count[sl.template_part_idx];
            if (op_cnt == 0u) continue;

            const float loop_len = dt_vf::maxf(sl.path.total_length, 1e-3f);
            float travel_m = 0.0f;
            switch (sl.phase_signal) {
            case dt_vf::SplineLoopPhaseSignal::TrackDistL:
                travel_m = dt_vf::lerp_wrap(v.anim.prev_track_dist_l, v.anim.track_dist_l, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::TrackDistR:
                travel_m = dt_vf::lerp_wrap(v.anim.prev_track_dist_r, v.anim.track_dist_r, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::ChainDist:
                travel_m = -dt_vf::lerp_wrap(v.trencher.prev_chain_dist_m, v.trencher.chain_dist_m, alpha, loop_len);
                break;
            case dt_vf::SplineLoopPhaseSignal::ConveyorDist:
                travel_m = dt_vf::lerp_wrap(v.trencher.prev_conveyor_dist_m, v.trencher.conveyor_dist_m, alpha, loop_len);
                break;
            default: break;
            }

            gpu.push_vs_uniform(cmd, 1u, &zero_tyre, sizeof(TyreDefVS));
            const dt_vf::Transform& parent_ms = v.pose.model_space[sl.parent_part_idx];
            for (uint32_t k = 0u; k < sl.instance_count; k += step) {
                dt_vf::Transform inst_loc = sl.sample_instance_local(k, travel_m);
                if (step > 1u) {
                    if (sl.axis_mode == dt_vf::SplineLoopAxisMode::XY_RollZ) inst_loc.scale.x *= 1.85f;
                    else inst_loc.scale.z *= 1.85f;
                }
                const dt_vf::Transform inst_veh = dt_vf::combine_transform(parent_ms, inst_loc);
                const dt_vf::Mat3 part_r = dt_vf::quat_to_mat3(inst_veh.rot);
                dt_vf::Mat3 wr{};
                for (int row = 0; row < 3; ++row) {
                    for (int col = 0; col < 3; ++col) {
                        wr.m[row * 3 + col] =
                            veh_basis.m[row * 3 + 0] * part_r.m[0 * 3 + col] +
                            veh_basis.m[row * 3 + 1] * part_r.m[1 * 3 + col] +
                            veh_basis.m[row * 3 + 2] * part_r.m[2 * 3 + col];
                    }
                }
                const dt_vf::Vec3 wp = veh_rel + veh_basis.mul(inst_veh.pos);
                PartVS inst_vs{};
                build_col_major_model(wr, inst_veh.scale, wp, inst_vs.model);
                mul_col_major_mat4(light_vp, inst_vs.model, inst_vs.mvp);
                inst_vs.veh_params[0] = veh_rel.y;
                gpu.push_vs_uniform(cmd, 0u, &inst_vs, sizeof(PartVS));

                for (uint32_t oi = 0u; oi < op_cnt; ++oi) {
                    const auto& ch = mesh.chunks[mesh.part_opaque_chunks[op_off + oi]];
                    gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                }
            }
        }
    }
};

} // namespace dt_vf_gpu
