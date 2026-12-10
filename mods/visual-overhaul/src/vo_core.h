#pragma once
/* Clean-room freestanding core logic for Dirt Town Visual Overhaul.
 *
 * Shared between Win64 freestanding visual_overhaul.dll and host ASan+UBSan tests.
 * Handles:
 *   - VisualParams (cb3, space3, 64 B — ABI-identical to HeavyParams)
 *   - VisualConfig, 7 built-in presets, dynamic custom TOML presets (presets/<id>.toml),
 *     external mods/<pack>/mod.toml pack discovery, dt_visual_overhaul.toml persistence,
 *     and one-way fallback migration from dt_heavy_shaders.toml / dt_materials.toml
 *   - Multi-lane shader classification & routing (shaders/, shaders_clean/, shaders_procedural/, Stock)
 *   - Dynamic VRAM unloading predicates (any_atlas_category_active, needs_shader_reload, resolve_gtao_mode)
 *   - Grass Hidden (+FPS) shader-stem pending tags & PassBindTracker grass-vs-scrub draw-skip tracking
 *   - DXBC PSV0 resource reflection (space2 samplers + space3 cbuffers)
 *   - DXBC ISG1/ISGN vertex input detection for Heavy GeoVert8 mesh_vs & part_vs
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

namespace dt_vo {

inline constexpr uint32_t kStateMagic = 0x4F565444u; // "DTVO"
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
inline constexpr uint32_t kMaxDescLen = 128u;
inline constexpr uint32_t kMaxUserPresets = 16u;
inline constexpr uint32_t kMaxExternalPacks = 16u;

inline constexpr uint32_t kGeoMapCap = 128u;
inline constexpr uint32_t kShaderMapCap = 256u;
inline constexpr uint32_t kPipelineMapCap = 512u;
inline constexpr uint32_t kMaxTrackedPasses = 8u;
inline constexpr uint32_t kMaxPipelineVbs = 8u;
inline constexpr uint32_t kMaxPipelineAttrs = 16u;

// Verified against SDL3/SDL_gpu.h
inline constexpr uint32_t kSdlVertexFmtByte4Norm = 18u;    // SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUbyte4Norm = 20u;   // SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUshort2Norm = 27u;  // SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM
inline constexpr uint32_t kSdlVertexInputRateVertex = 0u;  // SDL_GPU_VERTEXINPUTRATE_VERTEX

// Shared cb3, space3 GPU contract (64 bytes, 4x float4, pushed via SDL_PushGPUFragmentUniformData slot 3).
// Byte-for-byte identical layout to HeavyParams so shaders/ and shaders_clean/ share one uniform buffer.
struct VisualParams {
    // Row 0 (offsets 0..15) - hp_weights
    float master_enable;     // 0.0 (Off) or 1.0 (On)
    float wear_strength;     // 0.0 (Off), 0.55 (Subtle), 1.0 (Standard), 1.45 (Heavy)
    float glass_strength;    // 0.0 (Off) or 1.0 (On)
    float pbr_relight;       // 0.0 (Off) or 1.0 (On)
    // Row 1 (offsets 16..31) - hp_extra
    float world_strength;    // 0.0 (Stock World) or 1.0 (1K PBR World)
    float outline_interior;  // 1.0 (Stock) or 0.45 (Editorial Polish)
    float spec_strength;     // 1.0 default [0.0..1.5]
    float grass_strength;    // 0.0 (Off/Stock/Hidden) or 1.0 (Enhanced Grass)
    // Row 2 (offsets 32..47) - hp_fade_world
    float world_fade_near;   // World/rock/vehicle detail fade start (m): 45 / 65 / 85 / 105
    float world_fade_far;    // World/rock/vehicle detail fade end (m):  110 / 160 / 210 / 260
    float hex_lod_near;      // Hex -> 1-tap planar LOD start (m):         0 / 35 / 65 / 95
    float hex_lod_far;       // Hex -> 1-tap planar LOD end (m):           0 / 55 / 95 / 140 (<=1 => 1-tap planar)
    // Row 3 (offsets 48..63) - hp_fade_detail
    float grass_fade_near;   // Live LookConfig grass.near[q] (m):        25 / 40 / 60 / 60
    float grass_fade_far;    // Live LookConfig grass.radius[q] (m):      60 / 90 / 135 / 135
    float wear_fade_far;     // Vehicle edge wear fade end (m):           36 / 52 / 72 / 88 (near = 0.35 * far)
    float particle_fade_far; // Live LookConfig clods.reach[q]-scaled (m): 35 / 70 / 140 / 140
};
static_assert(sizeof(VisualParams) == 64);

enum VehicleMode : uint8_t {
    veh_heavy = 0, // Heavy PBR + Wear (shaders/ + GeoVert8)
    veh_clean = 1, // 1K Clean PBR (shaders_clean/, no GeoVert8)
    veh_stock = 2, // Stock
};

enum GroundMode : uint8_t {
    ground_pbr = 0,        // 1K PBR (shaders/)
    ground_procedural = 1, // Procedural (shaders_procedural/, 0 atlas VRAM)
    ground_stock = 2,      // Stock
};

enum ParticleMode : uint8_t {
    part_pbr = 0,        // 1K PBR (shaders/)
    part_procedural = 1, // Procedural (shaders_procedural/, 0 atlas VRAM)
    part_stock = 2,      // Stock
};

enum FoliageMode : uint8_t {
    foliage_pbr = 0,   // 1K PBR (shaders/)
    foliage_stock = 1, // Stock
};

enum GrassMode : uint8_t {
    grass_v5_blades = 0, // v5 3D Blades (shaders/: grass_vs + grass_fs + grass_tuft_fs)
    grass_tileable = 1,  // Tileable 1K (shaders_clean/: grass_fs + grass_tuft_fs, stock grass_vs)
    grass_stock = 2,     // Stock
    grass_hidden = 3,    // Disabled (Hidden / +FPS): skips tracked grass_vs/grass_tuft_fs draws at 0.00 ms
};

enum GtaoMode : uint8_t {
    gtao_off = 0,
    gtao_fast = 1,   // Half-Res 2 slices x 4 steps
    gtao_high = 2,   // Half-Res 3 slices x 4 steps
    gtao_ultra = 3,  // Full-Res 2 slices x 4 steps
    gtao_auto = 4,   // Follow stock Graphics tier: Low=Off, Med=Fast, High=Fast, Ultra=High
};

enum WearMode : uint8_t {
    wear_off = 0,
    wear_subtle = 1,
    wear_standard = 2,
    wear_heavy = 3,
};

enum OutlineMode : uint8_t {
    outline_stock = 0,
    outline_editorial = 1,
};

enum QualityScalingMode : uint8_t {
    qs_auto = 0,  // Scale fades, hex-LOD, aniso, outline polish & Auto GTAO with stock Graphics preset
    qs_ultra = 1, // Lock all quality-scaled parameters to Ultra tier regardless of stock preset
};

enum VisualPreset : uint8_t {
    preset_full_heavy = 0,
    preset_clean_1k = 1,
    preset_target_look = 2,
    preset_vehicles_ao = 3,
    preset_procedural = 4,
    preset_performance_no_grass = 5,
    preset_off = 6,
    preset_custom = 7,
};

enum ShaderCategory : uint8_t {
    scat_none = 0,
    scat_vehicle = 1,   // mesh*, part*, skin_tex*, skin_vs, tube_vs, glass*
    scat_outline = 2,   // outline_fs
    scat_ground = 3,    // terrain_fs, terrain_fs_sheet, terrain_culvert_fs, rock_fs, sheet_fs
    scat_particles = 4, // clod_vs, clod_fs, clump_vs, grain_vs, grain_fs, g_grain_fs, dust_fs
    scat_foliage = 5,   // tree_fs, tree_fade_fs, log_fs
    scat_grass = 6,     // grass_vs, grass_fs, grass_tuft_fs
};

enum ShaderLane : uint8_t {
    lane_stock = 0,
    lane_heavy = 1,      // <mod_dir>/shaders/<stem>.dxil
    lane_clean = 2,      // <mod_dir>/shaders_clean/<stem>.dxil
    lane_procedural = 3, // <mod_dir>/shaders_procedural/<stem>.dxil
};

enum UiSection : uint8_t {
    sec_overview = 0,
    sec_vehicles_materials = 1,
    sec_world_grass = 2,
    sec_lighting_post = 3,
};

struct VisualConfig {
    uint8_t master_enable;
    VehicleMode vehicles;
    GroundMode ground;
    ParticleMode particles;
    FoliageMode foliage;
    GrassMode grass;
    GtaoMode gtao_mode;
    WearMode wear_mode;
    uint8_t glass_enable;
    OutlineMode outline_mode;
    QualityScalingMode quality_scaling;
    float spec_strength;    // [0.0..1.5], default 1.0 -> cb3 VisualParams.spec_strength
    float ao_strength;      // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.ao_strength
    float contact_strength; // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.contact_strength
    float bounce_strength;  // [0.0..1.5], default 1.0 -> Pass D PostApplyCB.bounce_strength
};

struct UserPreset {
    char id[kMaxNameLen];
    char name[kMaxNameLen];
    char description[kMaxDescLen];
    VisualConfig cfg;
};

struct UserPresetList {
    uint32_t count;
    UserPreset presets[kMaxUserPresets];
};

struct ExternalPackEntry {
    char id[kMaxNameLen];
    char name[kMaxNameLen];
    char description[kMaxDescLen];
    int32_t priority;
    uint32_t shader_count;
    uint8_t has_shaders;
    uint8_t has_atlas;
    uint8_t in_dt_mods; // 0 = mods/<id>, 1 = dt_mods/<id>
    uint8_t pad;
};

struct ExternalPackList {
    uint32_t count;
    int32_t active_index; // -1 = none
    ExternalPackEntry packs[kMaxExternalPacks];
};

struct LookDistances {
    float grass_near;
    float grass_radius;
    float terrain_lod_scale;
    float clods_reach;
};

struct ResourceStatus {
    uint8_t master_enable;
    uint8_t atlas_loaded_real;
    uint8_t atlas_is_bc7;
    uint8_t atlas_fallback;
    uint8_t gtao_active;
    GrassMode grass_mode;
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

inline constexpr uint32_t effective_quality_tier(const VisualConfig& cfg, uint32_t live_quality) {
    return (cfg.quality_scaling == qs_ultra) ? 3u : (live_quality > 3u ? 3u : live_quality);
}

inline constexpr GtaoMode resolve_gtao_mode(const VisualConfig& cfg, uint32_t live_quality) {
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

inline constexpr float resolve_contact_max_z(const VisualConfig& cfg, uint32_t live_quality) {
    const GtaoMode resolved = resolve_gtao_mode(cfg, live_quality);
    if (resolved == gtao_off)
        return 0.0f;
    if (cfg.gtao_mode == gtao_ultra)
        return 72.0f;
    const uint32_t q = effective_quality_tier(cfg, live_quality);
    constexpr float kContactZ[4] = {32.0f, 32.0f, 56.0f, 72.0f};
    return kContactZ[q];
}

inline constexpr uint32_t effective_aniso_index(const VisualConfig& cfg, uint32_t live_quality) {
    return effective_quality_tier(cfg, live_quality);
}

inline constexpr bool is_outline_polish_active(const VisualConfig& cfg, uint32_t live_quality = 3u) {
    return cfg.master_enable != 0u
        && cfg.outline_mode == outline_editorial
        && (cfg.quality_scaling != qs_auto || live_quality >= 1u);
}

inline constexpr bool any_atlas_category_active(const VisualConfig& cfg, bool external_atlas_active = false) {
    if (cfg.master_enable == 0u)
        return false;
    if (external_atlas_active)
        return true;
    return cfg.vehicles == veh_heavy
        || cfg.vehicles == veh_clean
        || cfg.ground == ground_pbr
        || cfg.particles == part_pbr
        || cfg.foliage == foliage_pbr
        || cfg.grass == grass_v5_blades
        || cfg.grass == grass_tileable;
}

inline constexpr bool is_grass_hidden_active(const VisualConfig& cfg) {
    return cfg.master_enable != 0u && cfg.grass == grass_hidden;
}

inline constexpr bool is_geo_bake_active(const VisualConfig& cfg) {
    return cfg.master_enable != 0u && cfg.vehicles == veh_heavy;
}

inline constexpr bool is_scene_render_pass(uint32_t num_color, const void* depth_target) {
    return num_color > 0u && depth_target != nullptr;
}

struct PostApplyStrengths {
    float ao_strength;
    float contact_strength;
    float bounce_strength;
};

inline constexpr PostApplyStrengths build_post_apply_strengths(const VisualConfig& cfg, uint32_t live_quality = 3u) {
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
    uint32_t geo_slot;          // 0 = none, 2 = mesh_vs, 3 = part_vs
    uint32_t dummy_vopt_slot;   // 0 = none (vehicle-opt owns it or unused), 1 = mesh_vs, 2 = part_vs
    uint32_t atlas_packed;      // 0 = none; else pack_sampler_binding(first_slot, extra_count)
    uint8_t has_atlas;
    uint8_t is_grass_pipeline;  // 1 = grass_vs or grass_tuft_fs (NOT scrub_vs + grass_fs!)
    uint8_t pad[2];
};

struct PassBindState {
    void* pass;
    uint32_t geo_slot;
    uint32_t dummy_vopt_slot;
    void* slot0_vb;
    uint32_t slot0_offset;
    void* slot1_vb;
    uint32_t slot1_offset;
    uint32_t age;
    uint8_t is_grass_pipeline;
    uint8_t slot1_clobbered_by_vo;
    uint8_t pad[2];
};

struct GeoBindDecision {
    bool bind_geo;
    uint32_t geo_slot;
    void* geo_buffer;
    uint32_t geo_offset;
    bool bind_dummy_vopt;
    uint32_t dummy_vopt_slot;
    void* dummy_vopt_buffer;
    bool restore_slot1;
    void* restore_slot1_buffer;
    uint32_t restore_slot1_offset;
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
int str_cmp_ci(const char* a, const char* b);
void str_copy(char* dst, size_t cap, const char* src);
void str_copy_n(char* dst, size_t cap, const char* src, size_t n);
bool str_append(char* dst, size_t cap, const char* src);
bool str_append_uint(char* dst, size_t cap, uint32_t value);
bool utf8_to_wide(const char* src, char16_t* dst, size_t dst_cap);
bool wide_to_utf8(const char16_t* src, char* dst, size_t dst_cap);
bool is_safe_id(const char* s);
bool is_skipped_plugin_dir(const char* dir_id);

void default_config(VisualConfig& cfg);
void apply_preset(VisualConfig& cfg, VisualPreset preset);
VisualPreset detect_preset(const VisualConfig& cfg);
bool configs_equal(const VisualConfig& a, const VisualConfig& b);
bool needs_shader_reload(const VisualConfig& prev, const VisualConfig& next,
                         int32_t prev_ext_pack = -1, int32_t next_ext_pack = -1);

LookDistances default_look_distances(uint32_t quality);
LookDistances sanitize_look_distances(const LookDistances& raw, uint32_t quality);
VisualParams build_visual_params(const VisualConfig& cfg, uint32_t live_quality, const LookDistances& look);
VisualParams build_visual_params(const VisualConfig& cfg);
void format_strength_label(float strength, char* out, size_t cap);
void format_resource_status_line(const ResourceStatus& st, char* out, size_t cap);

const char* preset_label(VisualPreset preset);
const char* vehicle_mode_label(VehicleMode mode);
const char* vehicle_mode_token(VehicleMode mode);
const char* ground_mode_label(GroundMode mode);
const char* ground_mode_token(GroundMode mode);
const char* particle_mode_label(ParticleMode mode);
const char* particle_mode_token(ParticleMode mode);
const char* foliage_mode_label(FoliageMode mode);
const char* foliage_mode_token(FoliageMode mode);
const char* grass_mode_label(GrassMode mode);
const char* grass_mode_token(GrassMode mode);
const char* gtao_mode_label(GtaoMode mode);
const char* gtao_mode_token(GtaoMode mode);
const char* wear_mode_label(WearMode mode);
const char* wear_mode_token(WearMode mode);
const char* outline_mode_label(OutlineMode mode);
const char* outline_mode_token(OutlineMode mode);
const char* quality_scaling_label(QualityScalingMode mode);
const char* quality_scaling_token(QualityScalingMode mode);
const char* ui_section_label(UiSection sec);

bool parse_visual_env_token(const char* value, size_t len, VisualConfig& out_cfg,
                            const UserPresetList* user_presets = nullptr);
bool parse_visual_config(const char* text, size_t len, VisualConfig& cfg,
                         char* out_external_pack = nullptr, size_t ext_pack_cap = 0);
size_t serialize_visual_config(const VisualConfig& cfg, const char* external_pack, char* out, size_t cap);
bool import_heavy_shaders_config(const char* text, size_t len, VisualConfig& cfg);
bool import_materials_config(const char* text, size_t len, VisualConfig& cfg,
                             char* out_external_pack = nullptr, size_t ext_pack_cap = 0);

void reset_user_presets(UserPresetList& list);
bool parse_user_preset(const char* text, size_t len, const char* file_stem, UserPreset& out);
bool add_user_preset(UserPresetList& list, const UserPreset& preset);
void sort_user_presets(UserPresetList& list);
int32_t find_user_preset_by_id(const UserPresetList& list, const char* id);
int32_t find_matching_user_preset(const UserPresetList& list, const VisualConfig& cfg);

void reset_external_packs(ExternalPackList& list);
bool parse_external_pack_manifest(const char* text, size_t len, const char* dir_id, ExternalPackEntry& out);
bool add_external_pack(ExternalPackList& list, const ExternalPackEntry& entry);
void sort_external_packs(ExternalPackList& list);
bool select_external_pack(ExternalPackList& list, const char* pack_id);
const ExternalPackEntry* get_active_external_pack(const ExternalPackList& list);
bool has_active_external_atlas(const ExternalPackList& list);

ShaderCategory classify_shader_stem(const char* stem);
ShaderLane resolve_shader_lane(const VisualConfig& cfg, const char* stem);
void classify_pending_grass_stem(const char* stem,
                                 bool& out_update_vs, uint8_t& out_grass_vs,
                                 bool& out_update_fs, uint8_t& out_grass_tuft_fs);
bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool resolve_visual_shader_override_for_pack(const VisualConfig& cfg, const char* mod_dir, const char* game_dir,
                                             const ExternalPackEntry* active_pack,
                                             const char* stock_path,
                                             char* out_path, size_t out_cap,
                                             FileExistsFn file_exists, void* ctx);
bool resolve_visual_shader_override(const VisualConfig& cfg, const char* mod_dir, const char* game_dir,
                                    const ExternalPackList* ext_packs,
                                    const char* stock_path,
                                    char* out_path, size_t out_cap,
                                    FileExistsFn file_exists, void* ctx);
bool resolve_visual_atlas_path(const char* mod_dir, const char* game_dir,
                               const ExternalPackList* ext_packs,
                               char* out_path, size_t out_cap,
                               FileExistsFn file_exists, void* ctx);

bool parse_dxil_psv0_resources(const uint8_t* dxbc, size_t size, Psv0Resources& out);
bool detect_vs_geo_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out);
bool detect_vs_vopt_only_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out);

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

// Fills a 64x64 RGBA8 buffer (64*64*4 bytes) with the 2-channel toroidal Ulichney 1993 blue-noise LUT in RG.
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

// Small LRU-evicting per-render-pass binding tracker supporting arbitrary pipeline/VB bind order
// and O(1) tracked grass-pipeline lookup for Grass Hidden (+FPS) draw-skip.
struct PassBindTracker {
    PassBindState slots[kMaxTrackedPasses];
    uint32_t clock;

    void clear();
    void on_begin_render_pass(void* pass);
    void on_release_buffer(void* vb);
    void on_bind_slot1_vb(void* pass, void* slot1_vb, uint32_t slot1_offset);
    PassBindState* touch_pass(void* pass);
    bool is_grass_bound(void* pass) const;
    void sync_grass_fast_state(void*& out_single_pass, uint32_t& out_count) const;

    GeoBindDecision on_bind_pipeline(void* pass, uint32_t geo_slot, uint32_t dummy_vopt_slot,
                                     uint8_t is_grass_pipeline,
                                     const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
                                     void* dummy_vb);
    GeoBindDecision on_bind_slot0_vb(void* pass, void* slot0_vb, uint32_t slot0_offset,
                                     const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
                                     void* dummy_vb);
};

} // namespace dt_vo
