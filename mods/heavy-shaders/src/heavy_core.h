#pragma once
/* Clean-room freestanding core logic for Dirt Town Heavy Shaders & Materials.
 *
 * Shared between Win64 freestanding heavy_shaders.dll and host ASan+UBSan tests.
 * Handles:
 *   - HeavyParams (cb3, space3, 64 B) & HeavyConfig / presets / quality scaling / dt_heavy_shaders.toml
 *   - Shader stem classification & override routing (vehicle, outline, ground, foliage, grass)
 *   - DXBC PSV0 resource reflection (space2 samplers + space3 cbuffers)
 *   - DXBC ISG1/ISGN vertex input detection for mesh_vs (slot 2 + optional slot 1) & part_vs (slot 3 + optional slot 2)
 *   - SDL3 GPU vertex input state extension & dual-order per-pass companion VB tracking
 *   - .dtmat v1 (RGBA8) and v2 (BC7) header validation & mip stride helpers
 *   - View_0 projection + view-space sun vector extraction for GTAO & contact shadows
 *   - Deterministic 64x64 2-channel toroidal void-and-cluster blue-noise LUT (Ulichney 1993)
 *   - O(1) open-addressed HandleMap with backward-shift deletion (Knuth Algorithm R)
 *   - Lightweight "dt.heavy_shaders" v1 status service ABI & cb3 dirty-tracking cache
 */

#include <stddef.h>
#include <stdint.h>

#include "dt_heavy_shaders_api.h"

static_assert(sizeof(DtHeavyShadersService) == 16);

namespace dt_heavy {

inline constexpr uint32_t kStateMagic = 0x59564844u; // "DHVY"
inline constexpr uint32_t kDtMatMagic = 0x544D5444u; // "DTMT"
inline constexpr uint32_t kDtMatVersionRgba8 = 1u;
inline constexpr uint32_t kDtMatVersionBc7 = 2u;
inline constexpr uint32_t kDtMatMinLayers = 16u;
inline constexpr uint32_t kDtMatMaxLayers = 32u;

inline constexpr uint32_t kMaxMeshVerts = 524288u;
inline constexpr uint32_t kDummyGeoVerts = 327680u;      // 327,680 * 8 = 2,621,440 B
inline constexpr uint32_t kVertexStrideBytes = 28u;      // Dirt Town DIGM vertex stride
inline constexpr uint32_t kGeoStrideBytes = 8u;          // GeoVert8 companion stride
inline constexpr uint32_t kMaxPathLen = 512u;
inline constexpr uint32_t kMaxNameLen = 64u;

inline constexpr uint32_t kGeoMapCap = 128u;
inline constexpr uint32_t kShaderMapCap = 256u;
inline constexpr uint32_t kPipelineMapCap = 512u;
inline constexpr uint32_t kMaxTrackedPasses = 8u;
inline constexpr uint32_t kMaxPipelineVbs = 8u;
inline constexpr uint32_t kMaxPipelineAttrs = 16u;

// Verified against /usr/include/SDL3/SDL_gpu.h
inline constexpr uint32_t kSdlVertexFmtByte4Norm = 18u;    // SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUbyte4Norm = 20u;   // SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUshort2Norm = 27u;  // SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM
inline constexpr uint32_t kSdlVertexInputRateVertex = 0u;  // SDL_GPU_VERTEXINPUTRATE_VERTEX

// Shared cb3, space3 GPU contract (64 bytes, 4x float4, pushed via SDL_PushGPUFragmentUniformData slot 3).
// Offsets 0..31 are strictly preserved for ABI stability; rows 2..3 carry live stock-quality fade & hex-LOD curves.
struct HeavyParams {
    // Row 0 (offsets 0..15)
    float master_enable;     // 0.0 (Off) or 1.0 (On)
    float wear_strength;     // 0.0 (Off), 0.55 (Subtle), 1.0 (Standard), 1.45 (Heavy)
    float glass_strength;    // 0.0 (Off) or 1.0 (On)
    float pbr_relight;       // 0.0 (Off) or 1.0 (On)
    // Row 1 (offsets 16..31)
    float world_strength;    // 0.0 (Off/Stock World) or 1.0 (Cohesive 1K World)
    float outline_interior;  // 1.0 (Stock) or 0.45 (Editorial Polish)
    float spec_strength;     // 1.0 default
    float grass_strength;    // 0.0 (Off/Stock Grass) or 1.0 (Enhanced Grass)
    // Row 2 (offsets 32..47)
    float world_fade_near;   // World/rock/vehicle detail fade start (m): 45 / 65 / 85 / 105
    float world_fade_far;    // World/rock/vehicle detail fade end (m):  110 / 160 / 210 / 260
    float hex_lod_near;      // Hex -> 1-tap planar LOD start (m):         0 / 35 / 65 / 95
    float hex_lod_far;       // Hex -> 1-tap planar LOD end (m):           0 / 55 / 95 / 140 (<=1 => 1-tap planar)
    // Row 3 (offsets 48..63)
    float grass_fade_near;   // Live LookConfig grass.near[q] (m):        25 / 40 / 60 / 60
    float grass_fade_far;    // Live LookConfig grass.radius[q] (m):      60 / 90 / 135 / 135
    float wear_fade_far;     // Vehicle edge wear fade end (m):           36 / 52 / 72 / 88 (near = 0.35 * far)
    float particle_fade_far; // Live LookConfig clods.reach[q]-scaled (m): 35 / 70 / 140 / 140
};
static_assert(sizeof(HeavyParams) == 64);

enum GtaoMode : uint8_t {
    gtao_off = 0,
    gtao_fast = 1,   // Half-Res 2 slices x 4 steps
    gtao_high = 2,   // Half-Res 3 slices x 4 steps
    gtao_ultra = 3,  // Full-Res 2 slices x 4 steps
    gtao_auto = 4,   // Follow stock Graphics tier: Low=Off, Med=Fast, High=Fast, Ultra=High
};

enum QualityScalingMode : uint8_t {
    qs_auto = 0,     // Scale fades, hex-LOD, aniso, outline polish & Auto GTAO with stock Graphics preset
    qs_ultra = 1,    // Lock all quality-scaled parameters to Ultra tier regardless of stock preset
};

enum WearMode : uint8_t {
    wear_off = 0,
    wear_subtle = 1,
    wear_standard = 2,
    wear_heavy = 3,
};

enum WorldMode : uint8_t {
    world_cohesive_1k = 0,
    world_ground_only = 1,
    world_stock = 2,
};

enum OutlineMode : uint8_t {
    outline_stock = 0,
    outline_editorial = 1,
};

enum HeavyPreset : uint8_t {
    preset_full_heavy = 0,
    preset_target_look = 1,
    preset_vehicles_ao = 2,
    preset_vehicles_only = 3,
    preset_off = 4,
    preset_custom = 5,
};

enum HeavyShaderGroup : uint8_t {
    hgrp_none = 0,
    hgrp_vehicle = 1, // mesh*, part*, skin_tex*, skin_vs, tube_vs, glass*
    hgrp_outline = 2, // outline_fs
    hgrp_ground = 3,  // terrain*, rock_fs, sheet_fs, clod*, clump_vs, grain*, g_grain_fs, dust_fs
    hgrp_foliage = 4, // tree*, log_fs
    hgrp_grass = 5,   // grass_vs, grass_fs, grass_tuft_fs
};

struct HeavyConfig {
    uint8_t master_enable;
    uint8_t pbr_relight;
    WearMode wear_mode;
    uint8_t glass_enable;
    GtaoMode gtao_mode;
    WorldMode world_mode;
    OutlineMode outline_mode;
    uint8_t grass_enable;
    QualityScalingMode quality_scaling;
    float spec_strength;    // [0.0..1.5], default 1.0 -> cb3 HeavyParams.spec_strength
    float ao_strength;      // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.ao_strength
    float contact_strength; // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.contact_strength
    float bounce_strength;  // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.bounce_strength
};

struct LookDistances {
    float grass_near;
    float grass_radius;
    float terrain_lod_scale;
    float clods_reach;
};

inline constexpr float kStrengthMin = 0.0f;
inline constexpr float kStrengthMax = 1.5f;

inline constexpr float clamp_strength(float v) {
    if (!(v >= kStrengthMin)) // catches NaN and negative values
        return kStrengthMin;
    return v > kStrengthMax ? kStrengthMax : v;
}

inline constexpr uint32_t clamp_quality_preset(int32_t q) {
    if (q <= 0)
        return 0u;
    return q >= 3 ? 3u : static_cast<uint32_t>(q);
}

inline constexpr uint32_t effective_quality_tier(const HeavyConfig& cfg, uint32_t live_quality) {
    return (cfg.quality_scaling == qs_ultra) ? 3u : (live_quality > 3u ? 3u : live_quality);
}

inline constexpr GtaoMode resolve_gtao_mode(const HeavyConfig& cfg, uint32_t live_quality) {
    if (cfg.master_enable == 0u)
        return gtao_off;
    if (cfg.gtao_mode != gtao_auto)
        return cfg.gtao_mode;
    const uint32_t q = effective_quality_tier(cfg, live_quality);
    if (q == 0u)
        return gtao_off;
    if (q <= 2u)
        return gtao_fast;
    return gtao_high;
}

inline constexpr float resolve_contact_max_z(const HeavyConfig& cfg, uint32_t live_quality) {
    const GtaoMode resolved = resolve_gtao_mode(cfg, live_quality);
    if (resolved == gtao_off)
        return 0.0f;
    if (cfg.gtao_mode == gtao_ultra)
        return 72.0f;
    const uint32_t q = effective_quality_tier(cfg, live_quality);
    constexpr float kContactZ[4] = {32.0f, 32.0f, 56.0f, 72.0f};
    return kContactZ[q];
}

inline constexpr uint32_t effective_aniso_index(const HeavyConfig& cfg, uint32_t live_quality) {
    return effective_quality_tier(cfg, live_quality);
}

inline constexpr bool is_outline_polish_active(const HeavyConfig& cfg, uint32_t live_quality = 3u) {
    return cfg.master_enable != 0u
        && cfg.outline_mode == outline_editorial
        && (cfg.quality_scaling != qs_auto || live_quality >= 1u);
}

inline constexpr bool is_scene_render_pass(uint32_t num_color, const void* depth_target) {
    return num_color > 0u && depth_target != nullptr;
}

struct PostApplyStrengths {
    float ao_strength;
    float contact_strength;
    float bounce_strength;
};

inline constexpr PostApplyStrengths build_post_apply_strengths(const HeavyConfig& cfg, uint32_t live_quality = 3u) {
    if (resolve_gtao_mode(cfg, live_quality) == gtao_off)
        return {0.0f, 0.0f, 0.0f};
    return {
        clamp_strength(cfg.ao_strength),
        clamp_strength(cfg.contact_strength),
        clamp_strength(cfg.bounce_strength),
    };
}

inline constexpr bool any_post_apply_strength_active(const PostApplyStrengths& s) {
    return s.ao_strength > 0.001f || s.contact_strength > 0.001f || s.bounce_strength > 0.001f;
}

// Per-command-buffer cb3 dirty-tracking cache to avoid redundant SDL_PushGPUFragmentUniformData calls.
struct ParamsPushCache {
    void* last_cmd;
    uint32_t last_seq;

    void reset() {
        last_cmd = nullptr;
        last_seq = 0u;
    }

    bool should_push(void* cmd, uint32_t seq, bool force = false) {
        if (!cmd)
            return false;
        if (!force && last_cmd == cmd && last_seq == seq)
            return false;
        last_cmd = cmd;
        last_seq = seq;
        return true;
    }
};

struct DtMatHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t layers;
    uint32_t mip_levels;
    uint32_t array_count;
    uint32_t data_bytes;
};
static_assert(sizeof(DtMatHeader) == 32);

struct Psv0Resources {
    uint32_t space2_samplers;
    uint32_t space3_cbuffers;
};

struct VsGeoLayout {
    uint32_t geo_slot;      // 0 = none, 2 = mesh_vs, 3 = part_vs
    uint32_t geo_attr0_loc; // 5 for mesh_vs, 6 for part_vs (UBYTE4_NORM = 20, off 0)
    uint32_t geo_attr1_loc; // 6 for mesh_vs, 7 for part_vs (BYTE4_NORM = 18, off 4)
    uint32_t vopt_slot;     // 0 = absent, 1 = mesh_vs, 2 = part_vs
    uint32_t vopt_uv_loc;   // 3 for mesh_vs, 4 for part_vs (USHORT2_NORM = 27, off 0)
    uint32_t vopt_tan_loc;  // 4 for mesh_vs, 5 for part_vs (BYTE4_NORM = 18, off 4)
};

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

struct MeshGeoBinding {
    void* geo_vb;
    uint32_t vertex_count;
};

struct PipelineTrackInfo {
    uint32_t geo_slot;         // 0 = none, 2 = mesh_vs, 3 = part_vs
    uint32_t dummy_vopt_slot;  // 0 = none (vehicle-opt owns it or unused), 1 = mesh_vs, 2 = part_vs
    uint32_t atlas_packed;     // 0 = none; else pack_sampler_binding(first_slot, extra_count)
    uint8_t has_atlas;
    uint8_t pad[3];
};

struct PassBindState {
    void* pass;
    uint32_t geo_slot;
    uint32_t dummy_vopt_slot;
    void* slot0_vb;
    uint32_t slot0_offset;
    uint32_t age;
};

struct GeoBindDecision {
    bool bind_geo;
    uint32_t geo_slot;
    void* geo_buffer;
    uint32_t geo_offset;
    bool bind_dummy_vopt;
    uint32_t dummy_vopt_slot;
    void* dummy_vopt_buffer;
};

struct GtaoCameraParams {
    float p00, p11, p02, p12;
    float inv_p00, inv_p11, p02_over_p00, p12_over_p11;
    float sun_view[3];
    bool valid;
};

using FileExistsFn = bool (*)(const char* path, void* ctx);

void zero_bytes(void* dst, size_t n);
size_t str_len(const char* s);
bool str_eq(const char* a, const char* b);
bool str_eq_ci(const char* a, const char* b);
void str_copy(char* dst, size_t cap, const char* src);
void str_copy_n(char* dst, size_t cap, const char* src, size_t n);
bool str_append(char* dst, size_t cap, const char* src);
bool str_append_uint(char* dst, size_t cap, uint32_t value);
bool utf8_to_wide(const char* src, char16_t* dst, size_t dst_cap);
bool wide_to_utf8(const char16_t* src, char* dst, size_t dst_cap);
bool is_safe_id(const char* s);

void default_config(HeavyConfig& cfg);
void apply_preset(HeavyConfig& cfg, HeavyPreset preset);
HeavyPreset detect_preset(const HeavyConfig& cfg);
LookDistances default_look_distances(uint32_t quality);
LookDistances sanitize_look_distances(const LookDistances& raw, uint32_t quality);
HeavyParams build_heavy_params(const HeavyConfig& cfg, uint32_t live_quality, const LookDistances& look);
HeavyParams build_heavy_params(const HeavyConfig& cfg);
void format_strength_label(float strength, char* out, size_t cap);

const char* preset_label(HeavyPreset preset);
const char* gtao_mode_label(GtaoMode mode);
const char* gtao_mode_token(GtaoMode mode);
const char* wear_mode_label(WearMode mode);
const char* wear_mode_token(WearMode mode);
const char* world_mode_label(WorldMode mode);
const char* world_mode_token(WorldMode mode);
const char* outline_mode_label(OutlineMode mode);
const char* outline_mode_token(OutlineMode mode);
const char* quality_scaling_label(QualityScalingMode mode);
const char* quality_scaling_token(QualityScalingMode mode);

bool parse_heavy_env_token(const char* value, size_t len, HeavyConfig& out_cfg);
bool parse_heavy_config(const char* text, size_t len, HeavyConfig& cfg);
size_t serialize_heavy_config(const HeavyConfig& cfg, char* out, size_t cap);

HeavyShaderGroup classify_shader_stem(const char* stem);
bool should_override_shader_stem(const HeavyConfig& cfg, const char* stem);
bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool resolve_heavy_shader_override(const HeavyConfig& cfg, const char* mod_dir,
                                   const char* stock_path,
                                   char* out_path, size_t out_cap,
                                   FileExistsFn file_exists, void* ctx);
bool resolve_heavy_atlas_path(const char* mod_dir, const char* game_dir,
                              char* out_path, size_t out_cap,
                              FileExistsFn file_exists, void* ctx);

bool parse_dxil_psv0_resources(const uint8_t* dxbc, size_t size, Psv0Resources& out);
bool detect_vs_geo_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out);

bool extend_vertex_input_state_geo(const SdlVertexBufferDesc* src_vbs, uint32_t src_vb_count,
                                   const SdlVertexAttribute* src_attrs, uint32_t src_attr_count,
                                   const VsGeoLayout& layout, bool include_dummy_vopt_slot,
                                   SdlVertexBufferDesc (&dst_vbs)[kMaxPipelineVbs], uint32_t& dst_vb_count,
                                   SdlVertexAttribute (&dst_attrs)[kMaxPipelineAttrs], uint32_t& dst_attr_count);

bool validate_dtmat_header(const DtMatHeader& hdr, uint32_t& out_array_bytes);

inline constexpr bool is_dtmat_bc7(uint32_t version) {
    return version == kDtMatVersionBc7;
}

inline constexpr uint32_t dtmat_mip_bytes(uint32_t width, uint32_t height, uint32_t version) {
    if (is_dtmat_bc7(version)) {
        const uint32_t bw = (width + 3u) / 4u;
        const uint32_t bh = (height + 3u) / 4u;
        return bw * bh * 16u;
    }
    return width * height * 4u;
}

inline constexpr uint32_t dtmat_transfer_stride_texels(uint32_t dim, uint32_t version) {
    if (is_dtmat_bc7(version)) {
        const uint32_t aligned = (dim + 3u) & ~3u;
        return aligned < 4u ? 4u : aligned;
    }
    return dim;
}

inline constexpr uint32_t pack_sampler_binding(uint32_t first_slot, uint32_t extra_count) {
    return (first_slot & 0xFFFFu) | ((extra_count & 0xFFFFu) << 16u);
}

inline constexpr uint32_t unpack_sampler_first_slot(uint32_t packed) {
    return packed & 0xFFFFu;
}

inline constexpr uint32_t unpack_sampler_extra_count(uint32_t packed) {
    const uint32_t c = (packed >> 16u) & 0xFFFFu;
    return c != 0u ? c : 2u;
}

inline constexpr bool is_supported_extra_samplers(uint32_t stock_samplers, uint32_t dxil_samplers,
                                                  uint32_t& out_extra_count) {
    if (dxil_samplers <= 16u && (dxil_samplers == stock_samplers + 2u || dxil_samplers == stock_samplers + 3u)) {
        out_extra_count = dxil_samplers - stock_samplers;
        return true;
    }
    out_extra_count = 0u;
    return false;
}

GtaoCameraParams extract_view_proj_params(const float* view_cb);

// Fills a 64x64 RGBA8 buffer (64*64*4 bytes) with the 2-channel toroidal Ulichney 1993 void-and-cluster blue-noise LUT in RG.
void generate_blue_noise_64x64_rgba8(uint8_t* out_rgba, size_t out_bytes);

// Fixed-capacity open-addressed hash table with backward-shift deletion (Knuth Algorithm R).
template <uint32_t Cap, typename Value>
struct HandleMap {
    static_assert((Cap & (Cap - 1u)) == 0u && Cap >= 4u, "HandleMap capacity must be power-of-two >= 4");
    static constexpr uint32_t kMask = Cap - 1u;

    struct Entry {
        void* handle;
        Value value;
        uint32_t active;
    };

    Entry entries[Cap];
    uint32_t count;

    static inline uint32_t hash_ptr(void* p) {
        const uint64_t x = reinterpret_cast<uintptr_t>(p);
        const uint64_t h = (x ^ (x >> 4)) * 11400714819323198485ull;
        return static_cast<uint32_t>((h >> 48) ^ (h >> 32)) & kMask;
    }

    void clear() {
        count = 0u;
        for (uint32_t i = 0; i < Cap; ++i) {
            entries[i].handle = nullptr;
            entries[i].value = Value{};
            entries[i].active = 0u;
        }
    }

    bool lookup(void* handle, Value& out_val) const {
        if (!handle || count == 0u)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            const Entry& e = entries[idx];
            if (!e.active)
                return false;
            if (e.handle == handle) {
                out_val = e.value;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    bool insert(void* handle, const Value& val, Value* out_prev = nullptr, bool* had_prev = nullptr) {
        if (had_prev)
            *had_prev = false;
        if (!handle)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            Entry& e = entries[idx];
            if (!e.active) {
                if (count + 1u >= Cap)
                    return false;
                e.handle = handle;
                e.value = val;
                e.active = 1u;
                ++count;
                return true;
            }
            if (e.handle == handle) {
                if (out_prev)
                    *out_prev = e.value;
                if (had_prev)
                    *had_prev = true;
                e.value = val;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    bool remove(void* handle, Value* out_removed = nullptr) {
        if (!handle || count == 0u)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            if (!entries[idx].active)
                return false;
            if (entries[idx].handle == handle) {
                if (out_removed)
                    *out_removed = entries[idx].value;
                uint32_t hole = idx;
                uint32_t next = (hole + 1u) & kMask;
                while (entries[next].active) {
                    const uint32_t home = hash_ptr(entries[next].handle);
                    const uint32_t dist_next = (next - home) & kMask;
                    const uint32_t dist_hole = (hole - home) & kMask;
                    if (dist_hole < dist_next) {
                        entries[hole] = entries[next];
                        hole = next;
                    }
                    next = (next + 1u) & kMask;
                }
                entries[hole].handle = nullptr;
                entries[hole].value = Value{};
                entries[hole].active = 0u;
                --count;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }
};

// Small LRU-evicting per-render-pass binding tracker supporting arbitrary pipeline/VB bind order.
struct PassBindTracker {
    PassBindState slots[kMaxTrackedPasses];
    uint32_t clock;

    void clear();
    void on_begin_render_pass(void* pass);
    void on_release_buffer(void* vb);
    PassBindState* touch_pass(void* pass);

    GeoBindDecision on_bind_pipeline(void* pass, uint32_t geo_slot, uint32_t dummy_vopt_slot,
                                     const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
                                     void* dummy_vb);
    GeoBindDecision on_bind_slot0_vb(void* pass, void* slot0_vb, uint32_t slot0_offset,
                                     const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
                                     void* dummy_vb);
};

} // namespace dt_heavy
