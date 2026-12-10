#pragma once
// Quartz QH-400 Utility Helicopter — Direct SDL3 GPU / D3D12 Renderer for Dirt Town
// Draws into Dirt Town's HDR scene (R16G16B16A16_FLOAT) + normal_depth + reversed-Z D32_FLOAT
// right before stock post-process (outlines, bloom, tonemap, FXAA, DLSS/FSR).

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_heavy_shaders_api.h")
#include "dt_heavy_shaders_api.h"
#else
#include "../../../sdk/dt_heavy_shaders_api.h"
#endif
#if __has_include("dt_temporal_mv_api.h")
#include "dt_temporal_mv_api.h"
#else
#include "../../../sdk/dt_temporal_mv_api.h"
#endif
#include "qh400_math.h"
#include "qh400_mesh_format.h"
#ifndef QH400_NO_EMBEDDED_SHADERS
#include "qh400_shaders.h"
#endif
#include "qh400_sim.h"

namespace qh_gpu {

#ifdef _WIN32
#define QH_WIN_ABI
#else
#define QH_WIN_ABI __attribute__((ms_abi))
#endif

// Exact SDL3 3.4.16 ABI structs (verified against /usr/include/SDL3/SDL_gpu.h & dlss rigid-replay.cpp)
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

struct VertexBufferLayout {
    uint32_t slot, stride, input_rate, step_rate;
};
struct VertexAttribute {
    uint32_t location, slot, format, offset;
};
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
struct Multisample {
    uint32_t samples, mask;
    bool enable_mask, alpha_to_coverage;
};
struct Stencil {
    uint32_t fail, depth_fail, pass, compare;
};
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
struct ColorFormat {
    uint32_t format;
    ColorBlend blend;
};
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
static_assert(offsetof(GraphicsPipelineInfo, topology) == 48);
static_assert(offsetof(GraphicsPipelineInfo, targets) == 136);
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

struct BufferBinding {
    void* buffer;
    uint32_t offset;
};
static_assert(sizeof(BufferBinding) == 16);

struct TextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(TextureSamplerBinding) == 16);

struct BufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(BufferCreateInfo) == 12);

struct TransferBufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(TransferBufferCreateInfo) == 12);

struct TransferBufferLocation {
    void* transfer_buffer;
    uint32_t offset;
};
static_assert(sizeof(TransferBufferLocation) == 16);

struct BufferRegion {
    void* buffer;
    uint32_t offset;
    uint32_t size;
};
static_assert(sizeof(BufferRegion) == 16);

struct Viewport {
    float x, y, w, h, min_depth, max_depth;
};
static_assert(sizeof(Viewport) == 24);

struct Rect {
    int32_t x, y, w, h;
};
static_assert(sizeof(Rect) == 16);

// SDL3 3.4.16 constants (verified directly from SDL_gpu.h)
static constexpr uint32_t kFormatDxil = 8u;
static constexpr uint32_t kTexRgba16F = 29u;
static constexpr uint32_t kTexD32F = 60u;
static constexpr uint32_t kVfFloat3 = 11u;
static constexpr uint32_t kVfUbyte4Norm = 20u;
static constexpr uint32_t kCompareLess = 2u;      // Standard non-reversed-Z [0, 1] for shadow atlas
static constexpr uint32_t kCompareGeq = 7u;       // Reversed-Z!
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

// Shader cbuffers matching shaders/qh400.hlsl (16-byte aligned)
struct PartVS {
    float mvp[16];
    float model[16];
    float view_rot[16];
};
static_assert(sizeof(PartVS) == 192);

struct LightPS {
    float sun_dir_int[4];  // View::light_0  (+0x120)
    float band_param[4];   // View::band_0   (+0x130)
    float sun_color[4];    // View::sun_0    (+0x170) + night
    float amb_sky[4];      // View::ambSky_0 (+0x220)
    float amb_ground[4];   // View::ambGround_0 (+0x230) + fog density (ground_0.x)
    float sky_horizon[4];  // View::skyLow_0 (+0x150) + fxMode
    float sky_zenith[4];   // View::skyHigh_0(+0x160) + rotorPhase
    float mach_param[4];   // View::mach_0   (+0x280) xy + emissiveScale z + alphaScale w
    float warm_tint[4];    // View::warm_0   (+0x290) rgb + outlineNormalScale w
    float air_tint[4];     // View::air_0    (+0x210) rgb + cabFillBoost w
    float dome_light_pos[4];
    float gauge_param[4];  // pitch_rad, bank_rad, slip, gaugeMode
    float paint_primary[4]; // rgb = primary zone sRGB override, w = active weight [0..1]
    float paint_accent[4];  // rgb = accent/secondary zone sRGB override, w = active weight [0..1]
    float paint_detail[4];  // rgb = detail/skids-mast zone sRGB override, w = active weight [0..1]
    float paint_mode[4];    // x = mode (0..4), y = modVisualBoost [0..1], z = avionicsPower [0..1], w = reserved
};
static_assert(sizeof(LightPS) == 256);
static_assert(offsetof(LightPS, paint_primary) == 192);

// Fragment cbuffer (b1, space3) for Dirt Town's 3-cascade CSM shadow atlas (Cab -> Main -> Far).
struct ShadowPS {
    float light_view_proj[16];     // View_0 +0x080 (col-major, camera-relative)
    float cab_light_view_proj[16]; // View_0 +0x5F0 (col-major)
    float far_light_view_proj[16]; // View_0 +0x650 (col-major)
    float shadow_params[4];        // x=main_const_bias, y=main_slope_bias, z=texel_step (+0x11C), w=shadow_strength (+0x12C)
    float cab_shadow[4];           // View_0 +0x630 (x=main_u_scale, y=cab_enabled, z=cab_const_bias, w=cab_slope_bias)
    float cab_shadow_b[4];         // View_0 +0x640 (x=cab_z_center, y=cab_z_half_range, z=cab_main_extra_bias, w=0)
    float far_shadow[4];           // View_0 +0x690 (x=far_enabled, y=far_const_bias, z=far_slope_bias, w=far_u_scale)
};
static_assert(sizeof(ShadowPS) == 256);
static_assert(offsetof(ShadowPS, cab_light_view_proj) == 64);
static_assert(offsetof(ShadowPS, far_light_view_proj) == 128);
static_assert(offsetof(ShadowPS, shadow_params) == 192);
static_assert(offsetof(ShadowPS, cab_shadow) == 208);
static_assert(offsetof(ShadowPS, cab_shadow_b) == 224);
static_assert(offsetof(ShadowPS, far_shadow) == 240);

inline bool is_finite_f(float x) {
    uint32_t u = 0u;
    __builtin_memcpy(&u, &x, sizeof(u));
    return (u & 0x7F800000u) != 0x7F800000u;
}

// Parse Dirt Town View_0 CSM uniforms into ShadowPS (identical View_0 layout on builds 27184849 & 27140130).
inline bool extract_shadow_ps_from_view(const void* view_ptr, ShadowPS& out) {
    out = {};
    if (!view_ptr) return false;
    const auto* v = static_cast<const uint8_t*>(view_ptr);

    const float* lvp = reinterpret_cast<const float*>(v + 0x080u);
    const float* clvp = reinterpret_cast<const float*>(v + 0x5F0u);
    const float* flvp = reinterpret_cast<const float*>(v + 0x650u);
    for (int i = 0; i < 16; ++i) {
        if (!is_finite_f(lvp[i])) {
            out = {};
            return false;
        }
        out.light_view_proj[i] = lvp[i];
        out.cab_light_view_proj[i] = is_finite_f(clvp[i]) ? clvp[i] : 0.0f;
        out.far_light_view_proj[i] = is_finite_f(flvp[i]) ? flvp[i] : 0.0f;
    }

    const float* shadow_0 = reinterpret_cast<const float*>(v + 0x180u);
    const float texel_step = *reinterpret_cast<const float*>(v + 0x11Cu);
    const float shadow_str = *reinterpret_cast<const float*>(v + 0x12Cu); // light_0.w
    const float* cab_sh = reinterpret_cast<const float*>(v + 0x630u);
    const float* cab_sh_b = reinterpret_cast<const float*>(v + 0x640u);
    const float* far_sh = reinterpret_cast<const float*>(v + 0x690u);

    out.shadow_params[0] = is_finite_f(shadow_0[0]) ? shadow_0[0] : 0.0005f;
    out.shadow_params[1] = is_finite_f(shadow_0[1]) ? shadow_0[1] : 0.0010f;
    out.shadow_params[2] = (is_finite_f(texel_step) && texel_step > 1e-6f && texel_step < 0.25f)
        ? texel_step : (1.0f / 2048.0f);
    out.shadow_params[3] = is_finite_f(shadow_str) ? qh::clampf(shadow_str, 0.0f, 1.0f) : 0.0f;

    for (int i = 0; i < 4; ++i) {
        out.cab_shadow[i] = is_finite_f(cab_sh[i]) ? cab_sh[i] : 0.0f;
        out.cab_shadow_b[i] = is_finite_f(cab_sh_b[i]) ? cab_sh_b[i] : 0.0f;
        out.far_shadow[i] = is_finite_f(far_sh[i]) ? far_sh[i] : 0.0f;
    }
    out.cab_shadow_b[3] = 0.0f;
    if (out.cab_shadow[0] <= 0.01f || out.cab_shadow[0] > 1.0f) {
        out.cab_shadow[0] = 0.5f;
    }
    return true;
}

// Cockpit avionics bus power [0..1]: 0 when cold & dark, smoothly ramps to 1 when turbine/N2/searchlights active.
inline float compute_avionics_power(const qh::HeliState& heli) {
    return qh::clampf(heli.display_avionics_level(), 0.0f, 1.0f);
}

// Physically grounded Turn Coordinator inputs:
//   - Miniature airplane tilt tracks actual body yaw rate (-yaw_rate: right turn = positive tilt)
//   - Curved inclinometer slip ball tracks actual body-frame lateral sideslip velocity (local_v.x)
inline void compute_turn_coord_params(const qh::HeliState& heli, float& out_tilt_rad, float& out_slip_norm) {
    out_tilt_rad = qh::clampf(-heli.display_yaw_rate() * 0.65f, -0.68f, 0.68f);
    out_slip_norm = qh::clampf(heli.display_lateral_slip() / 6.0f, -1.0f, 1.0f);
}

// Emissive brightness for exterior lamps and 4 cockpit annunciators (strictly zero when cold & dark).
inline float compute_lamp_emissive_scale(uint32_t part_id, const qh::HeliState& heli) {
    const float avionics = compute_avionics_power(heli);
    switch (part_id) {
        case qh_mesh::PART_LAMP_LANDING_L:
        case qh_mesh::PART_LAMP_LANDING_R:
            return heli.landing_lights ? 2.4f : 0.0f;
        case qh_mesh::PART_LAMP_NAV_RED:
        case qh_mesh::PART_LAMP_NAV_GREEN:
        case qh_mesh::PART_LAMP_TAIL_NAV:
            return heli.nav_lights_on() ? 1.35f : 0.0f;
        case qh_mesh::PART_LAMP_TOP_BEACON:
            return heli.beacon_pulse() * 2.2f;
        case qh_mesh::PART_LAMP_BELLY_STROBE:
            return heli.strobe_flash() * 3.0f;
        case qh_mesh::PART_LAMP_DOME_LIGHT:
            return heli.dome_level * 1.15f;
        case qh_mesh::PART_DASH_LAMP_ENG:
            return heli.turbine_running ? (heli.rotor_nr >= 0.88f ? 1.4f : 0.65f) : 0.0f;
        case qh_mesh::PART_DASH_LAMP_WARN: {
            const bool active_warn = heli.low_rpm_warning || heli.crashed || heli.rotor_strike_timer > 0.01f
                || heli.fuel_exhausted || heli.fuel_pct < 12.0f;
            const float gate = qh::maxf(avionics, heli.crashed ? 0.65f : 0.0f);
            return (active_warn && gate > 0.05f)
                ? (0.4f + 1.4f * (0.5f + 0.5f * qh::sinf_fast(heli.sim_clock * 12.0f))) * gate
                : 0.0f;
        }
        case qh_mesh::PART_DASH_LAMP_HOVER:
            // HOVER / BRAKE amber annunciator: solid bright on Hover Hold, pulsing amber on Rotor Brake.
            if (heli.hover_trim_active) return 1.35f;
            if (heli.rotor_brake) {
                return 0.55f + 0.80f * (0.5f + 0.5f * qh::sinf_fast(heli.sim_clock * 6.0f));
            }
            return 0.0f;
        case qh_mesh::PART_DASH_LAMP_LIGHTS:
            // LIGHTS / SAS annunciator: bright on searchlights, steady on SAS when powered, pulsing on Float/Manual.
            if (heli.landing_lights) return 1.35f;
            if (avionics > 0.05f) {
                if (!heli.sas_enabled) {
                    return (0.22f + 0.72f * (0.5f + 0.5f * qh::sinf_fast(heli.sim_clock * 5.0f))) * avionics;
                }
                return 0.52f * avionics;
            }
            return 0.0f;
        default:
            return 0.0f;
    }
}

// Per-area Vehicle Framework paint override slot (5 areas: fuselage, accent_stripe, skids_mast, rotor_tips, cargo_hook).
struct PaintSlot {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float active = 0.0f; // 0 = stock livery untouched, 1 = live repainted override
};

// Exact stock qh400_mesh.qh4m livery sRGB defaults (matches vf_blueprints.h QH-400 paint profile).
static constexpr float kStockPaintDefaults[5][3] = {
    {0.784f, 0.204f, 0.086f}, // 0: fuselage (200, 52, 22)
    {0.925f, 0.886f, 0.808f}, // 1: accent_stripe (236, 226, 206)
    {0.290f, 0.322f, 0.349f}, // 2: skids_mast (74, 82, 89)
    {0.863f, 0.596f, 0.133f}, // 3: rotor_tips (220, 152, 34)
    {0.204f, 0.227f, 0.259f}, // 4: cargo_hook (52, 58, 66)
};

// Detects unmodified stock paint (including VFSV/MP uint8 round-trip tolerance <= 0.012 L1).
inline bool is_stock_default_paint(uint32_t area_idx, float r, float g, float b) {
    if (area_idx >= 5u) return true;
    const float dr = qh::absf(qh::clampf(r, 0.0f, 1.0f) - kStockPaintDefaults[area_idx][0]);
    const float dg = qh::absf(qh::clampf(g, 0.0f, 1.0f) - kStockPaintDefaults[area_idx][1]);
    const float db = qh::absf(qh::clampf(b, 0.0f, 1.0f) - kStockPaintDefaults[area_idx][2]);
    return (dr + dg + db) < 0.020f;
}

// Routes the 5 Vehicle Framework paint slots into per-draw LightPS cbuffer uniforms.
// Preserves paint_mode[1..3] (modVisualBoost & avionicsPower).
inline void apply_paint_to_light_ps(LightPS& lp, uint32_t part_id, uint32_t bucket, const PaintSlot* paint_slots) {
    for (int i = 0; i < 4; ++i) {
        lp.paint_primary[i] = 0.0f;
        lp.paint_accent[i] = 0.0f;
        lp.paint_detail[i] = 0.0f;
    }
    lp.paint_mode[0] = 0.0f;
    if (!paint_slots) return;

    auto set_slot = [](float dst[4], const PaintSlot& src) {
        if (src.active <= 0.001f) return;
        dst[0] = qh::clampf(src.r, 0.0f, 1.0f);
        dst[1] = qh::clampf(src.g, 0.0f, 1.0f);
        dst[2] = qh::clampf(src.b, 0.0f, 1.0f);
        dst[3] = qh::clampf(src.active, 0.0f, 1.0f);
    };

    if (bucket == qh_mesh::BUCKET_ROTOR_BLUR) {
        if (part_id == qh_mesh::PART_SWEPT_MAIN_DISC || part_id == qh_mesh::PART_SWEPT_TAIL_DISC) {
            set_slot(lp.paint_primary, paint_slots[3]); // rotor_tips
            lp.paint_mode[0] = 3.0f;
        }
        return;
    }
    if (bucket != qh_mesh::BUCKET_OPAQUE) return;

    switch (part_id) {
        case qh_mesh::PART_BODY:
            set_slot(lp.paint_primary, paint_slots[0]); // fuselage
            set_slot(lp.paint_accent,  paint_slots[1]); // accent_stripe
            set_slot(lp.paint_detail,  paint_slots[2]); // skids_mast
            lp.paint_mode[0] = 0.0f;
            break;
        case qh_mesh::PART_LEFT_DOOR:
        case qh_mesh::PART_RIGHT_DOOR:
            set_slot(lp.paint_primary, paint_slots[0]); // fuselage
            set_slot(lp.paint_accent,  paint_slots[1]); // accent_stripe
            lp.paint_mode[0] = 1.0f;
            break;
        case qh_mesh::PART_MAIN_ROTOR:
            set_slot(lp.paint_primary, paint_slots[0]); // fuselage hub cap
            set_slot(lp.paint_accent,  paint_slots[3]); // rotor_tips blade tips
            lp.paint_mode[0] = 2.0f;
            break;
        case qh_mesh::PART_TAIL_ROTOR:
            set_slot(lp.paint_primary, paint_slots[3]); // rotor_tips tail tips
            lp.paint_mode[0] = 3.0f;
            break;
        case qh_mesh::PART_BELLY_HOOK:
            set_slot(lp.paint_primary, paint_slots[4]); // cargo_hook
            lp.paint_mode[0] = 4.0f;
            break;
        case qh_mesh::PART_SKID_EYES:
            set_slot(lp.paint_primary, paint_slots[2]); // skids_mast
            lp.paint_mode[0] = 4.0f;
            break;
        default:
            break;
    }
}

// SDL3 GPU function pointers resolved from dirttown.exe thunks
struct SdlGpuApi {
    void* (QH_WIN_ABI *create_buffer)(void* dev, const BufferCreateInfo*);
    void  (QH_WIN_ABI *release_buffer)(void* dev, void* buf);
    void* (QH_WIN_ABI *create_xfer)(void* dev, const TransferBufferCreateInfo*);
    void  (QH_WIN_ABI *release_xfer)(void* dev, void* xfer);
    void* (QH_WIN_ABI *map_xfer)(void* dev, void* xfer, bool cycle);
    void  (QH_WIN_ABI *unmap_xfer)(void* dev, void* xfer);
    void* (QH_WIN_ABI *begin_copy)(void* cmd);
    void  (QH_WIN_ABI *upload_buf)(void* copy_pass, const TransferBufferLocation*, const BufferRegion*, bool cycle);
    void  (QH_WIN_ABI *end_copy)(void* copy_pass);
    void* (QH_WIN_ABI *create_shader)(void* dev, const ShaderInfo*);
    void  (QH_WIN_ABI *release_shader)(void* dev, void* shader);
    void* (QH_WIN_ABI *create_pipeline)(void* dev, const GraphicsPipelineInfo*);
    void  (QH_WIN_ABI *release_pipeline)(void* dev, void* pipe);
    void* (QH_WIN_ABI *begin_render)(void* cmd, const ColorTarget*, uint32_t num_color, const DepthTarget*);
    void  (QH_WIN_ABI *end_render)(void* pass);
    void  (QH_WIN_ABI *bind_pipeline)(void* pass, void* pipe);
    void  (QH_WIN_ABI *bind_vertex)(void* pass, uint32_t first_slot, const BufferBinding*, uint32_t count);
    void  (QH_WIN_ABI *bind_index)(void* pass, const BufferBinding*, uint32_t index_size);
    void  (QH_WIN_ABI *set_viewport)(void* pass, const Viewport*);
    void  (QH_WIN_ABI *set_scissor)(void* pass, const Rect*);
    void  (QH_WIN_ABI *push_vs_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (QH_WIN_ABI *push_ps_uniform)(void* cmd, uint32_t slot, const void* data, uint32_t len);
    void  (QH_WIN_ABI *bind_fragment_samplers)(void* pass, uint32_t first_slot, const TextureSamplerBinding*, uint32_t count);
    void  (QH_WIN_ABI *draw_indexed)(void* pass, uint32_t num_idx, uint32_t num_inst, uint32_t first_idx, int32_t v_off, uint32_t first_inst);
};

struct MeshCpuData {
    uint32_t part_count = 0;
    uint32_t chunk_count = 0;
    uint32_t vertex_count = 0;
    uint32_t index_count = 0;
    qh_mesh::PartDesc parts[qh_mesh::kMaxParts]{};
    qh_mesh::ChunkDesc chunks[qh_mesh::kMaxChunks]{};
    const qh_mesh::Vertex32* vertices = nullptr;
    const uint32_t* indices = nullptr;
    void* raw_alloc = nullptr;
    size_t raw_size = 0;
    bool loaded = false;

    bool parse_buffer(void* data, size_t size) {
        if (!data || size < sizeof(qh_mesh::FileHeader)) return false;
        const auto* hdr = static_cast<const qh_mesh::FileHeader*>(data);
        if (hdr->magic != qh_mesh::kMagic || hdr->version != qh_mesh::kVersion) return false;
        if (hdr->part_count == 0 || hdr->part_count > qh_mesh::kMaxParts) return false;
        if (hdr->chunk_count == 0 || hdr->chunk_count > qh_mesh::kMaxChunks) return false;

        size_t off = sizeof(qh_mesh::FileHeader);
        size_t parts_sz = size_t(hdr->part_count) * sizeof(qh_mesh::PartDesc);
        size_t chunks_sz = size_t(hdr->chunk_count) * sizeof(qh_mesh::ChunkDesc);
        size_t verts_sz = size_t(hdr->vertex_count) * sizeof(qh_mesh::Vertex32);
        size_t idxs_sz = size_t(hdr->index_count) * sizeof(uint32_t);
        if (off + parts_sz + chunks_sz + verts_sz + idxs_sz > size) return false;

        const auto* base = static_cast<const uint8_t*>(data);
        part_count = hdr->part_count;
        chunk_count = hdr->chunk_count;
        vertex_count = hdr->vertex_count;
        index_count = hdr->index_count;

        for (uint32_t i = 0; i < part_count; ++i) {
            parts[i] = reinterpret_cast<const qh_mesh::PartDesc*>(base + off)[i];
        }
        off += parts_sz;
        for (uint32_t i = 0; i < chunk_count; ++i) {
            chunks[i] = reinterpret_cast<const qh_mesh::ChunkDesc*>(base + off)[i];
        }
        off += chunks_sz;
        vertices = reinterpret_cast<const qh_mesh::Vertex32*>(base + off);
        off += verts_sz;
        indices = reinterpret_cast<const uint32_t*>(base + off);
        raw_alloc = data;
        raw_size = size;
        loaded = true;
        return true;
    }
};

struct HeliRenderer {
    SdlGpuApi gpu{};
    MeshCpuData mesh{};

    void* device = nullptr;
    uint32_t depth_format = 0;
    uint32_t shadow_depth_format = 0;
    uint32_t renderer_tail_delta = 0u; // Initialized from build table in dt_mod_init (0x48 on 27184849, 0x0 on 27140130)
    void* vb = nullptr;
    void* ib = nullptr;
    void* pipe_opaque = nullptr;
    void* pipe_opaque_shadow = nullptr;
    void* pipe_transparent = nullptr;
    void* pipe_shadow = nullptr;
    bool buffers_uploaded = false;
    bool init_failed = false;
    uint64_t frames_drawn = 0;
    const DtHeavyShadersService* heavy_shaders_svc = nullptr;
    float mod_visual_boost = 0.0f; // 0.0 vanilla -> 0.72 materials -> 0.92..1.0 heavy-shaders/visual-overhaul

    // Pre-allocated scratch in .bss (avoids >4KB stack frame under -mno-stack-arg-probe on Win64!)
    qh::Mat3 scratch_part_rot[qh_mesh::kMaxParts]{};
    qh::Vec3 scratch_part_pos[qh_mesh::kMaxParts]{};
    PartVS scratch_part_vs[qh_mesh::kMaxParts]{};
    double scratch_part_anchor[qh_mesh::kMaxParts][3]{};

    static DtTemporalRigidDraw build_temporal_rigid_draw(
        void* vb_ptr, void* ib_ptr, const qh_mesh::ChunkDesc& ch, uint32_t chunk_idx,
        uint32_t owner_id, const PartVS& vs_data, const double anchor[3])
    {
        DtTemporalRigidDraw td{};
        td.vertex_buffer = vb_ptr;
        td.index_buffer = ib_ptr;
        td.vertex_offset = 0u;
        td.index_offset = 0u;
        td.vertex_stride = static_cast<uint32_t>(sizeof(qh_mesh::Vertex32));
        td.index_size = kIndex32Bit;
        td.index_count = ch.index_count;
        td.first_index = ch.first_index;
        td.base_vertex = 0;
        td.owner_id = owner_id;
        td.part_id = (ch.part_id << 8) | (chunk_idx & 0xFFu);
        td.flags = 0u;
        for (int k = 0; k < 16; ++k) td.mvp[k] = vs_data.mvp[k];
        for (int k = 0; k < 12; ++k) td.model_basis[k] = vs_data.model[k];
        td.anchor[0] = anchor[0];
        td.anchor[1] = anchor[1];
        td.anchor[2] = anchor[2];
        return td;
    }

    void release_gpu_resources(void* dev) {
        if (!dev || dev != device) return;
        if (pipe_opaque && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_opaque);
        if (pipe_opaque_shadow && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_opaque_shadow);
        if (pipe_transparent && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_transparent);
        if (pipe_shadow && gpu.release_pipeline) gpu.release_pipeline(dev, pipe_shadow);
        if (vb && gpu.release_buffer) gpu.release_buffer(dev, vb);
        if (ib && gpu.release_buffer) gpu.release_buffer(dev, ib);
        pipe_opaque = nullptr;
        pipe_opaque_shadow = nullptr;
        pipe_transparent = nullptr;
        pipe_shadow = nullptr;
        vb = nullptr;
        ib = nullptr;
        buffers_uploaded = false;
        device = nullptr;
        depth_format = 0;
        shadow_depth_format = 0;
        init_failed = false;
    }

    bool ensure_ready(void* dev, void* cmd, uint32_t cur_depth_fmt, uint32_t cur_shadow_depth_fmt) {
        if (!mesh.loaded || !dev || !cmd) return false;
        if (init_failed && dev == device) return false;
        if (device != dev || depth_format != cur_depth_fmt || shadow_depth_format != cur_shadow_depth_fmt) {
            if (device) release_gpu_resources(device);
            device = dev;
            depth_format = cur_depth_fmt;
            shadow_depth_format = cur_shadow_depth_fmt;
            init_failed = false;
        }

        if (!pipe_opaque || !pipe_transparent) {
            if (!create_pipelines(dev, cur_depth_fmt, cur_shadow_depth_fmt)) {
                init_failed = true;
                return false;
            }
        }

        if (!buffers_uploaded) {
            if (!upload_mesh(dev, cmd)) {
                init_failed = true;
                return false;
            }
            buffers_uploaded = true;
        }
        return true;
    }

    void draw_frame(void* renderer, void* cmd, const void* view_ptr, const qh::HeliState& heli,
                    bool hover_highlight = false, const PaintSlot* paint_slots = nullptr,
                    const DtTemporalMvApi* temporal_mv = nullptr, uint32_t owner_id = 0x51480001u) {
        if (!heli.spawned || !mesh.loaded || !renderer || !cmd || !view_ptr) return;

        const auto* r = static_cast<const uint8_t*>(renderer);
        const size_t rd = renderer_tail_delta;
        const auto* owner = *reinterpret_cast<const uint8_t* const*>(r + 0xb28 + rd);
        if (!owner) return;
        void* dev = *reinterpret_cast<void* const*>(owner + 0x00);
        uint32_t shader_fmt = *reinterpret_cast<const uint32_t*>(owner + 0x30);
        if (!dev || (shader_fmt & kFormatDxil) == 0u) return;

        void* depth_tex = *reinterpret_cast<void* const*>(r + 0xb30 + rd);
        void* scene_tex = *reinterpret_cast<void* const*>(r + 0xb38 + rd);
        void* nrm_tex = *reinterpret_cast<void* const*>(r + 0xb40 + rd);
        void* shadow_tex = *reinterpret_cast<void* const*>(r + 0xb78 + rd);
        void* shadow_sampler = *reinterpret_cast<void* const*>(r + 0xb88 + rd);
        uint32_t width = *reinterpret_cast<const uint32_t*>(r + 0x140);
        uint32_t height = *reinterpret_cast<const uint32_t*>(r + 0x144);
        uint32_t cur_depth_fmt = *reinterpret_cast<const uint32_t*>(r + 0xbb0 + rd);
        uint32_t cur_shadow_depth_fmt = *reinterpret_cast<const uint32_t*>(r + 0xbb4 + rd);
        if (cur_depth_fmt == 0u) cur_depth_fmt = kTexD32F;
        if (cur_shadow_depth_fmt == 0u) cur_shadow_depth_fmt = kTexD32F;
        if (!depth_tex || !scene_tex || !nrm_tex || width == 0u || height == 0u) return;

        if (!ensure_ready(dev, cmd, cur_depth_fmt, cur_shadow_depth_fmt)) return;

        // Read Dirt Town's live View_0 camera matrices & stylized vehicle shading uniforms!
        const auto* v = static_cast<const uint8_t*>(view_ptr);
        qh::Mat4 view_proj{};
        qh::Mat4 view_mat{};
        for (int i = 0; i < 16; ++i) {
            view_proj.m[i] = reinterpret_cast<const float*>(v + 0x000)[i];
            view_mat.m[i] = reinterpret_cast<const float*>(v + 0x0c0)[i];
        }
        const float* cam_world = reinterpret_cast<const float*>(v + 0x100);
        const float* sun_dir = reinterpret_cast<const float*>(v + 0x120);
        const float* band_0 = reinterpret_cast<const float*>(v + 0x130);
        const float* ground_0 = reinterpret_cast<const float*>(v + 0x140);
        const float* sky_low = reinterpret_cast<const float*>(v + 0x150);
        const float* sky_high = reinterpret_cast<const float*>(v + 0x160);
        const float* sun_col = reinterpret_cast<const float*>(v + 0x170);
        const float* air_0 = reinterpret_cast<const float*>(v + 0x210);
        const float* amb_sky = reinterpret_cast<const float*>(v + 0x220);
        const float* amb_gnd = reinterpret_cast<const float*>(v + 0x230);
        const float* mach_0 = reinterpret_cast<const float*>(v + 0x280);
        const float* warm_0 = reinterpret_cast<const float*>(v + 0x290);
        float night = *reinterpret_cast<const float*>(v + 0x52c);

        // Use engine-alpha interpolated pose (lockstepped with Dirt Town's World::interpolate_for_render!)
        const qh::Vec3d draw_pos = heli.display_pos();
        const qh::Mat3 draw_basis = heli.display_basis();
        const float draw_heading = heli.display_heading_rad();
        const float draw_agl = heli.display_altitude_agl();

        // Distance cull beyond 1600m + view-frustum bounding-sphere cull to skip off-screen passes.
        qh::Vec3 heli_rel{
            static_cast<float>(draw_pos.x - static_cast<double>(cam_world[0])),
            static_cast<float>(draw_pos.y - static_cast<double>(cam_world[1])),
            static_cast<float>(draw_pos.z - static_cast<double>(cam_world[2])),
        };
        const float dist_sq = qh::dot(heli_rel, heli_rel);
        if (dist_sq > 1600.0f * 1600.0f) return;
        if (!heli.occupied && dist_sq > 14.0f * 14.0f) {
            const qh::Vec3 c = heli_rel + draw_basis.mul(qh::Vec3{0.0f, 1.8f, 0.8f});
            constexpr float kCullRadiusSq = 11.5f * 11.5f;
            const float* m = view_proj.m;
            // Column-major Gribb-Hartmann planes for D3D12 reversed-Z clip space (0 <= z <= w):
            // left (r3+r0), right (r3-r0), bottom (r3+r1), top (r3-r1), far (r2), near (r3-r2).
            const float planes[6][4] = {
                {m[3] + m[0], m[7] + m[4], m[11] + m[8],  m[15] + m[12]},
                {m[3] - m[0], m[7] - m[4], m[11] - m[8],  m[15] - m[12]},
                {m[3] + m[1], m[7] + m[5], m[11] + m[9],  m[15] + m[13]},
                {m[3] - m[1], m[7] - m[5], m[11] - m[9],  m[15] - m[13]},
                {m[2],        m[6],        m[10],         m[14]},
                {m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]},
            };
            for (int p = 0; p < 6; ++p) {
                const float len_sq = planes[p][0] * planes[p][0]
                                   + planes[p][1] * planes[p][1]
                                   + planes[p][2] * planes[p][2];
                if (len_sq < 1e-12f) continue;
                const float sd = planes[p][0] * c.x + planes[p][1] * c.y + planes[p][2] * c.z + planes[p][3];
                if (sd < 0.0f && (sd * sd) > kCullRadiusSq * len_sq) return;
            }
        }

        // Solve all articulated part transforms in helicopter-local space (stored in .bss scratch)
        heli.compute_part_matrices(mesh.parts, mesh.part_count, scratch_part_rot, scratch_part_pos);

        // Precompute camera-relative world model + MVP for each part
        for (uint32_t i = 0; i < mesh.part_count; ++i) {
            qh::Mat3 wr{};
            qh::Vec3 wp{};
            if (i == qh_mesh::PART_GROUND_SHADOW) {
                // Keep ground contact shadow flat on the terrain surface directly under the helicopter!
                float scale = 1.0f + qh::clampf(draw_agl * 0.045f, 0.0f, 0.65f);
                qh::Mat3 yr = qh::Mat3::rot_y(draw_heading);
                wr.c0 = yr.c0 * scale;
                wr.c1 = yr.c1;
                wr.c2 = yr.c2 * scale;
                double ground_y = draw_pos.y - static_cast<double>(qh::maxf(0.0f, draw_agl));
                wp = {
                    static_cast<float>(draw_pos.x - static_cast<double>(cam_world[0])),
                    static_cast<float>(ground_y + 0.048 - static_cast<double>(cam_world[1])),
                    static_cast<float>(draw_pos.z - static_cast<double>(cam_world[2])),
                };
                scratch_part_anchor[i][0] = draw_pos.x;
                scratch_part_anchor[i][1] = ground_y + 0.048;
                scratch_part_anchor[i][2] = draw_pos.z;
            } else {
                wr = draw_basis.mul(scratch_part_rot[i]);
                const qh::Vec3 part_world_off = draw_basis.mul(scratch_part_pos[i]);
                wp = heli_rel + part_world_off;
                scratch_part_anchor[i][0] = draw_pos.x + static_cast<double>(part_world_off.x);
                scratch_part_anchor[i][1] = draw_pos.y + static_cast<double>(part_world_off.y);
                scratch_part_anchor[i][2] = draw_pos.z + static_cast<double>(part_world_off.z);
            }
            qh::Mat4 model = qh::Mat4::from_rt(wr, wp);
            qh::Mat4 mvp = qh::Mat4::mul(view_proj.m, model.m);
            for (int k = 0; k < 16; ++k) {
                scratch_part_vs[i].mvp[k] = mvp.m[k];
                scratch_part_vs[i].model[k] = model.m[k];
                scratch_part_vs[i].view_rot[k] = view_mat.m[k];
            }
        }

        // Base lighting cbuffer synced to Dirt Town's live View_0 vehicle shading parameters
        LightPS base_light{};
        qh::Vec3 ldir{sun_dir[0], sun_dir[1], sun_dir[2]};
        if (qh::length(ldir) < 0.05f) ldir = qh::normalize({0.45f, 0.82f, 0.35f});
        else ldir = qh::normalize(ldir);
        base_light.sun_dir_int[0] = ldir.x;
        base_light.sun_dir_int[1] = ldir.y;
        base_light.sun_dir_int[2] = ldir.z;
        base_light.sun_dir_int[3] = qh::clampf(sun_dir[3], 0.12f, 3.0f);

        base_light.band_param[0] = band_0[0];
        base_light.band_param[1] = band_0[1];
        base_light.band_param[2] = band_0[2];
        base_light.band_param[3] = band_0[3];

        base_light.sun_color[0] = sun_col[0];
        base_light.sun_color[1] = sun_col[1];
        base_light.sun_color[2] = sun_col[2];
        base_light.sun_color[3] = qh::clampf(night, 0.0f, 1.0f);

        base_light.amb_sky[0] = amb_sky[0];
        base_light.amb_sky[1] = amb_sky[1];
        base_light.amb_sky[2] = amb_sky[2];
        base_light.amb_sky[3] = amb_sky[3];

        base_light.amb_ground[0] = amb_gnd[0];
        base_light.amb_ground[1] = amb_gnd[1];
        base_light.amb_ground[2] = amb_gnd[2];
        base_light.amb_ground[3] = qh::clampf(ground_0[0], 0.0f, 0.02f); // fog density

        base_light.sky_horizon[0] = sky_low[0];
        base_light.sky_horizon[1] = sky_low[1];
        base_light.sky_horizon[2] = sky_low[2];
        base_light.sky_horizon[3] = 0.0f; // fxMode per draw

        base_light.sky_zenith[0] = sky_high[0];
        base_light.sky_zenith[1] = sky_high[1];
        base_light.sky_zenith[2] = sky_high[2];
        base_light.sky_zenith[3] = 0.0f; // rotorPhase per draw

        base_light.mach_param[0] = mach_0[0];
        base_light.mach_param[1] = mach_0[1];
        base_light.mach_param[2] = 0.0f; // emissiveScale per draw
        base_light.mach_param[3] = 1.0f; // alphaScale per draw

        base_light.warm_tint[0] = warm_0[0];
        base_light.warm_tint[1] = warm_0[1];
        base_light.warm_tint[2] = warm_0[2];
        base_light.warm_tint[3] = hover_highlight ? 1.5f : 1.0f; // 1.5 triggers native white vehicle hover outline!

        const float n_fac = qh::clampf(night, 0.0f, 1.0f);
        const float avionics_pwr = compute_avionics_power(heli);
        float active_visual_boost = mod_visual_boost;
        if (heavy_shaders_svc && heavy_shaders_svc->is_outline_polish_active) {
            active_visual_boost = heavy_shaders_svc->is_outline_polish_active()
                ? 1.0f
                : qh::maxf(active_visual_boost, 0.85f);
        }

        base_light.air_tint[0] = air_0[0];
        base_light.air_tint[1] = air_0[1];
        base_light.air_tint[2] = air_0[2];
        const float base_cab_fill = (heli.occupied && heli.cab_camera) ? 1.0f : 0.45f;
        base_light.air_tint[3] = base_cab_fill * qh::lerpf(1.0f, qh::lerpf(0.08f, 0.45f, avionics_pwr), n_fac);

        base_light.paint_mode[0] = 0.0f;
        base_light.paint_mode[1] = qh::clampf(active_visual_boost, 0.0f, 1.0f);
        base_light.paint_mode[2] = avionics_pwr;
        base_light.paint_mode[3] = 0.0f;

        qh::Vec3 dome_local{0.0f, 2.02f, -0.42f};
        if (mesh.part_count > qh_mesh::PART_LAMP_DOME_LIGHT) {
            dome_local = scratch_part_pos[qh_mesh::PART_LAMP_DOME_LIGHT];
        }
        qh::Vec3 dome_rel = heli_rel + draw_basis.mul(dome_local);
        base_light.dome_light_pos[0] = dome_rel.x;
        base_light.dome_light_pos[1] = dome_rel.y;
        base_light.dome_light_pos[2] = dome_rel.z;
        const float cab_boost = (heli.occupied && heli.cab_camera)
            ? qh::lerpf(0.85f, 0.28f * avionics_pwr, n_fac)
            : 0.0f;
        base_light.dome_light_pos[3] = qh::maxf(heli.dome_level * qh::lerpf(0.45f, 1.15f, n_fac), cab_boost);

        const Viewport vp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        const Rect scissor{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
        const BufferBinding vb_bind{vb, 0u};
        const BufferBinding ib_bind{ib, 0u};

        // 1) OPAQUE + EMISSIVE LAMP PASS (dual MRT: scene + normal_depth, depth test & write)
        {
            ColorTarget targets[2]{};
            targets[0].texture = scene_tex;
            targets[0].load = kLoadOpLoad;
            targets[0].store = kStoreOpStore;
            targets[1].texture = nrm_tex;
            targets[1].load = kLoadOpLoad;
            targets[1].store = kStoreOpStore;

            DepthTarget dt{};
            dt.texture = depth_tex;
            dt.load = kLoadOpLoad;
            dt.store = kStoreOpStore;
            dt.stencil_load = kLoadOpDontCare;
            dt.stencil_store = kStoreOpDontCare;

            void* pass = gpu.begin_render(cmd, targets, 2u, &dt);
            if (pass) {
                ShadowPS shadow_ps{};
                const bool use_csm = (pipe_opaque_shadow != nullptr)
                    && (shadow_tex != nullptr)
                    && (shadow_sampler != nullptr)
                    && (gpu.bind_fragment_samplers != nullptr)
                    && extract_shadow_ps_from_view(view_ptr, shadow_ps);

                gpu.bind_pipeline(pass, use_csm ? pipe_opaque_shadow : pipe_opaque);
                gpu.set_viewport(pass, &vp);
                gpu.set_scissor(pass, &scissor);
                gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                gpu.bind_index(pass, &ib_bind, kIndex32Bit);
                if (use_csm) {
                    const TextureSamplerBinding tsb{shadow_tex, shadow_sampler};
                    gpu.bind_fragment_samplers(pass, 0u, &tsb, 1u);
                    gpu.push_ps_uniform(cmd, 1u, &shadow_ps, sizeof(ShadowPS));
                }

                const bool submit_mv = (temporal_mv != nullptr)
                    && DT_TEMPORAL_MV_HAS_FIELD(temporal_mv, submit_rigid_draw)
                    && temporal_mv->is_active != nullptr
                    && temporal_mv->submit_rigid_draw != nullptr
                    && temporal_mv->is_active() != 0u;

                for (uint32_t ci = 0; ci < mesh.chunk_count; ++ci) {
                    const auto& ch = mesh.chunks[ci];
                    if (ch.bucket != qh_mesh::BUCKET_OPAQUE && ch.bucket != qh_mesh::BUCKET_LAMP) continue;
                    if (ch.part_id >= mesh.part_count || ch.index_count == 0u) continue;

                    LightPS lp = base_light;
                    if (ch.part_id == qh_mesh::PART_ATTITUDE_BALL) {
                        lp.gauge_param[0] = heli.display_pitch_rad();
                        lp.gauge_param[1] = heli.display_bank_rad();
                        lp.gauge_param[2] = 0.0f;
                        lp.gauge_param[3] = 1.0f;
                    } else if (ch.part_id == qh_mesh::PART_TURN_COORD) {
                        float tc_tilt = 0.0f;
                        float tc_slip = 0.0f;
                        compute_turn_coord_params(heli, tc_tilt, tc_slip);
                        lp.gauge_param[0] = 0.0f;
                        lp.gauge_param[1] = tc_tilt;
                        lp.gauge_param[2] = tc_slip;
                        lp.gauge_param[3] = 2.0f;
                    }
                    if (ch.bucket == qh_mesh::BUCKET_LAMP) {
                        lp.mach_param[2] = compute_lamp_emissive_scale(ch.part_id, heli);
                    }
                    apply_paint_to_light_ps(lp, ch.part_id, ch.bucket, paint_slots);
                    gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                    gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                    gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                    if (submit_mv) {
                        const DtTemporalRigidDraw td = build_temporal_rigid_draw(
                            vb, ib, ch, ci, owner_id, scratch_part_vs[ch.part_id], scratch_part_anchor[ch.part_id]);
                        temporal_mv->submit_rigid_draw(&td);
                    }
                }
                gpu.end_render(pass);
            }
        }

        // 2) TRANSPARENT PASS (glass, swept rotor blur discs, volumetric landing beams & halos)
        {
            ColorTarget target{};
            target.texture = scene_tex;
            target.load = kLoadOpLoad;
            target.store = kStoreOpStore;

            DepthTarget dt{};
            dt.texture = depth_tex;
            dt.load = kLoadOpLoad;
            dt.store = kStoreOpStore;
            dt.stencil_load = kLoadOpDontCare;
            dt.stencil_store = kStoreOpDontCare;

            void* pass = gpu.begin_render(cmd, &target, 1u, &dt);
            if (pass) {
                gpu.bind_pipeline(pass, pipe_transparent);
                gpu.set_viewport(pass, &vp);
                gpu.set_scissor(pass, &scissor);
                gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
                gpu.bind_index(pass, &ib_bind, kIndex32Bit);

                float blur_alpha = qh::smoothstep(0.45f, 0.90f, heli.rotor_nr);

                for (uint32_t ci = 0; ci < mesh.chunk_count; ++ci) {
                    const auto& ch = mesh.chunks[ci];
                    if (ch.bucket == qh_mesh::BUCKET_OPAQUE || ch.bucket == qh_mesh::BUCKET_LAMP) continue;
                    if (ch.part_id >= mesh.part_count || ch.index_count == 0u) continue;

                    LightPS lp = base_light;
                    if (ch.bucket == qh_mesh::BUCKET_GLASS) {
                        lp.sky_horizon[3] = 0.0f;
                        lp.mach_param[3] = (heli.occupied && heli.cab_camera) ? 0.14f : 0.96f;
                    } else if (ch.bucket == qh_mesh::BUCKET_ROTOR_BLUR) {
                        if (blur_alpha < 0.02f) continue;
                        lp.sky_horizon[3] = 1.0f;
                        float cab_disc_scale = (heli.occupied && heli.cab_camera) ? 0.42f : 1.0f;
                        lp.mach_param[3] = blur_alpha * 0.86f * cab_disc_scale;
                        lp.sky_zenith[3] = (ch.part_id == qh_mesh::PART_SWEPT_MAIN_DISC)
                                               ? heli.display_main_rotor_phase()
                                               : heli.display_tail_rotor_phase();
                    } else if (ch.bucket == qh_mesh::BUCKET_LIGHT_FX) {
                        lp.sky_horizon[3] = 2.0f;
                        if (ch.part_id == qh_mesh::PART_BEAM_CONE_L || ch.part_id == qh_mesh::PART_BEAM_CONE_R) {
                            if (!heli.landing_lights) continue;
                            lp.mach_param[3] = qh::lerpf(0.28f, 0.78f, n_fac);
                            lp.mach_param[2] = qh::lerpf(1.45f, 3.20f, n_fac);
                        } else if (ch.part_id == qh_mesh::PART_HALO_TOP_BEACON) {
                            float p = heli.beacon_pulse();
                            if (p < 0.04f) continue;
                            lp.mach_param[3] = p * qh::lerpf(0.45f, 0.92f, n_fac);
                            lp.mach_param[2] = 2.4f;
                        } else if (ch.part_id == qh_mesh::PART_HALO_BELLY_STROBE) {
                            float p = heli.strobe_flash();
                            if (p < 0.04f) continue;
                            lp.mach_param[3] = p * qh::lerpf(0.55f, 1.0f, n_fac);
                            lp.mach_param[2] = 3.2f;
                        } else {
                            continue;
                        }
                    } else if (ch.bucket == qh_mesh::BUCKET_SHADOW) {
                        float sh_fade = 1.0f - qh::smoothstep(1.0f, 18.0f, draw_agl);
                        if (sh_fade < 0.02f) continue;
                        lp.sky_horizon[3] = 3.0f;
                        lp.mach_param[3] = sh_fade * qh::lerpf(1.0f, 0.35f, n_fac);
                    } else {
                        continue;
                    }

                    apply_paint_to_light_ps(lp, ch.part_id, ch.bucket, paint_slots);
                    gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
                    gpu.push_ps_uniform(cmd, 0u, &lp, sizeof(LightPS));
                    gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
                }
                gpu.end_render(pass);
            }
        }
        ++frames_drawn;
    }

    // Cast real 3D shadows into Dirt Town's active Main / Cab shadow pass (non-reversed-Z [0, 1]).
    // Preserves Dirt Town's active shadow atlas viewport & scissor on `pass` and never opens copy passes.
    void draw_helicopter_shadow_pass(void* renderer, void* cmd, void* pass,
                                     const float* light_vp, const double* cam_pos,
                                     const qh::HeliState& heli) {
        if (!heli.spawned || !mesh.loaded || !buffers_uploaded || !vb || !ib || !pipe_shadow) return;
        if (!renderer || !cmd || !pass || !light_vp || !cam_pos) return;
        if (!gpu.bind_pipeline || !gpu.bind_vertex || !gpu.bind_index || !gpu.push_vs_uniform || !gpu.draw_indexed) return;

        const auto* r = static_cast<const uint8_t*>(renderer);
        const size_t rd = renderer_tail_delta;
        const auto* owner = *reinterpret_cast<const uint8_t* const*>(r + 0xb28 + rd);
        if (!owner) return;
        void* dev = *reinterpret_cast<void* const*>(owner + 0x00);
        uint32_t cur_shadow_depth_fmt = *reinterpret_cast<const uint32_t*>(r + 0xbb4 + rd);
        if (cur_shadow_depth_fmt == 0u) cur_shadow_depth_fmt = kTexD32F;
        if (!dev || dev != device || cur_shadow_depth_fmt != shadow_depth_format) return;

        const qh::Vec3d draw_pos = heli.display_pos();
        const qh::Mat3 draw_basis = heli.display_basis();
        const qh::Vec3 heli_rel{
            static_cast<float>(draw_pos.x - cam_pos[0]),
            static_cast<float>(draw_pos.y - cam_pos[1]),
            static_cast<float>(draw_pos.z - cam_pos[2]),
        };
        if (!is_finite_f(heli_rel.x) || !is_finite_f(heli_rel.y) || !is_finite_f(heli_rel.z)) return;
        if (qh::dot(heli_rel, heli_rel) > 650.0f * 650.0f) return;

        heli.compute_part_matrices(mesh.parts, mesh.part_count, scratch_part_rot, scratch_part_pos);
        for (uint32_t i = 0; i < mesh.part_count; ++i) {
            if (i == qh_mesh::PART_GROUND_SHADOW) continue;
            const qh::Mat3 wr = draw_basis.mul(scratch_part_rot[i]);
            const qh::Vec3 wp = heli_rel + draw_basis.mul(scratch_part_pos[i]);
            const qh::Mat4 model = qh::Mat4::from_rt(wr, wp);
            const qh::Mat4 mvp = qh::Mat4::mul(light_vp, model.m);
            for (int k = 0; k < 16; ++k) {
                scratch_part_vs[i].mvp[k] = mvp.m[k];
                scratch_part_vs[i].model[k] = model.m[k];
                scratch_part_vs[i].view_rot[k] = (k % 5 == 0) ? 1.0f : 0.0f;
            }
        }

        const BufferBinding vb_bind{vb, 0u};
        const BufferBinding ib_bind{ib, 0u};
        gpu.bind_pipeline(pass, pipe_shadow);
        gpu.bind_vertex(pass, 0u, &vb_bind, 1u);
        gpu.bind_index(pass, &ib_bind, kIndex32Bit);

        for (uint32_t ci = 0; ci < mesh.chunk_count; ++ci) {
            const auto& ch = mesh.chunks[ci];
            if (ch.bucket != qh_mesh::BUCKET_OPAQUE && ch.bucket != qh_mesh::BUCKET_LAMP) continue;
            if (ch.part_id >= mesh.part_count || ch.part_id == qh_mesh::PART_GROUND_SHADOW || ch.index_count == 0u) continue;
            gpu.push_vs_uniform(cmd, 0u, &scratch_part_vs[ch.part_id], sizeof(PartVS));
            gpu.draw_indexed(pass, ch.index_count, 1u, ch.first_index, 0, 0u);
        }
    }

private:
    static float lamp_emissive_scale(uint32_t part_id, const qh::HeliState& heli) {
        return compute_lamp_emissive_scale(part_id, heli);
    }

    bool create_pipelines(void* dev, uint32_t cur_depth_fmt, uint32_t cur_shadow_depth_fmt) {
#ifdef QH400_NO_EMBEDDED_SHADERS
        (void)dev;
        (void)cur_depth_fmt;
        (void)cur_shadow_depth_fmt;
        return false;
#else
        const ShaderInfo vs_info{
            qh400_shaders::vs_main_dxil_len, qh400_shaders::vs_main_dxil, "vs_main",
            kFormatDxil, 0u, 0u, 0u, 0u, 1u, 0u
        };
        const ShaderInfo ps_opq_info{
            qh400_shaders::ps_opaque_dxil_len, qh400_shaders::ps_opaque_dxil, "ps_opaque",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
        const ShaderInfo ps_opq_sh_info{
            qh400_shaders::ps_opaque_shadow_dxil_len, qh400_shaders::ps_opaque_shadow_dxil, "ps_opaque",
            kFormatDxil, 1u, 1u /*g_shadowAtlas*/, 0u, 0u, 2u /*LightPS + ShadowPS*/, 0u
        };
        const ShaderInfo ps_trn_info{
            qh400_shaders::ps_transparent_dxil_len, qh400_shaders::ps_transparent_dxil, "ps_transparent",
            kFormatDxil, 1u, 0u, 0u, 0u, 1u, 0u
        };
        const ShaderInfo ps_sh_info{
            qh400_shaders::ps_shadow_dxil_len, qh400_shaders::ps_shadow_dxil, "ps_shadow",
            kFormatDxil, 1u, 0u, 0u, 0u, 0u, 0u
        };

        void* vs = gpu.create_shader(dev, &vs_info);
        void* ps_opq = vs ? gpu.create_shader(dev, &ps_opq_info) : nullptr;
        void* ps_trn = ps_opq ? gpu.create_shader(dev, &ps_trn_info) : nullptr;
        if (!vs || !ps_opq || !ps_trn) {
            if (ps_trn) gpu.release_shader(dev, ps_trn);
            if (ps_opq) gpu.release_shader(dev, ps_opq);
            if (vs) gpu.release_shader(dev, vs);
            return false;
        }
        // Optional CSM shadow-receiving & depth-only shadow-casting shaders (graceful fallback to pipe_opaque).
        void* ps_opq_sh = gpu.create_shader(dev, &ps_opq_sh_info);
        void* ps_sh = gpu.create_shader(dev, &ps_sh_info);

        const VertexBufferLayout vlayout{0u, sizeof(qh_mesh::Vertex32), 0u, 0u};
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
            info.topology = 0u; // TRIANGLELIST
            info.raster.cull = 0u; // NONE (safe for double-sided thin blades/doors/trim)
            info.depth.compare = kCompareGeq;
            info.depth.test = true;
            info.depth.write = true;
            info.targets = {colors, 2u, cur_depth_fmt, true};
            pipe_opaque = gpu.create_pipeline(dev, &info);

            if (ps_opq_sh) {
                info.pixel_shader = ps_opq_sh;
                pipe_opaque_shadow = gpu.create_pipeline(dev, &info);
            }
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

        // Depth-only shadow caster pipeline (0 color targets, standard non-reversed-Z [0, 1], LESS = 2)
        if (ps_sh) {
            GraphicsPipelineInfo info{};
            info.vertex_shader = vs;
            info.pixel_shader = ps_sh;
            info.input = {&vlayout, 1u, vattrs, 4u};
            info.topology = 0u;
            info.raster.cull = 0u; // NONE so rotor blades, open doors & thin struts cast solid shadows
            info.depth.compare = kCompareLess;
            info.depth.test = true;
            info.depth.write = true;
            info.targets = {nullptr, 0u, cur_shadow_depth_fmt, true};
            pipe_shadow = gpu.create_pipeline(dev, &info);
        }

        if (ps_sh) gpu.release_shader(dev, ps_sh);
        if (ps_opq_sh) gpu.release_shader(dev, ps_opq_sh);
        gpu.release_shader(dev, ps_trn);
        gpu.release_shader(dev, ps_opq);
        gpu.release_shader(dev, vs);
        return (pipe_opaque != nullptr) && (pipe_transparent != nullptr);
#endif
    }

    bool upload_mesh(void* dev, void* cmd) {
        uint32_t vb_bytes = mesh.vertex_count * sizeof(qh_mesh::Vertex32);
        uint32_t ib_bytes = mesh.index_count * sizeof(uint32_t);
        if (vb_bytes == 0u || ib_bytes == 0u) return false;

        BufferCreateInfo vb_ci{kBufUsageVertex, vb_bytes, 0u};
        BufferCreateInfo ib_ci{kBufUsageIndex, ib_bytes, 0u};
        vb = gpu.create_buffer(dev, &vb_ci);
        ib = gpu.create_buffer(dev, &ib_ci);
        if (!vb || !ib) return false;

        uint32_t total = vb_bytes + ib_bytes;
        TransferBufferCreateInfo xfer_ci{kXferUpload, total, 0u};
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
        const auto* vsrc = reinterpret_cast<const uint8_t*>(mesh.vertices);
        const auto* isrc = reinterpret_cast<const uint8_t*>(mesh.indices);
        copy_fast(dst, vsrc, vb_bytes);
        copy_fast(dst + vb_bytes, isrc, ib_bytes);
        gpu.unmap_xfer(dev, xfer);

        void* cpass = gpu.begin_copy(cmd);
        if (!cpass) {
            gpu.release_xfer(dev, xfer);
            return false;
        }
        TransferBufferLocation vloc{xfer, 0u};
        BufferRegion vreg{vb, 0u, vb_bytes};
        gpu.upload_buf(cpass, &vloc, &vreg, false);

        TransferBufferLocation iloc{xfer, vb_bytes};
        BufferRegion ireg{ib, 0u, ib_bytes};
        gpu.upload_buf(cpass, &iloc, &ireg, false);
        gpu.end_copy(cpass);
        gpu.release_xfer(dev, xfer);
        return true;
    }
};

} // namespace qh_gpu
