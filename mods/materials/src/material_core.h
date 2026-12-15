#pragma once
/* Clean-room freestanding core logic for Dirt Town Materials & Shaders.
 *
 * Handles per-category shader toggles (Ground & Terrain, Vehicles & Props, Foliage & Trees,
 * Grass, Particles & Soil), presets, dt_materials.toml persistence, unified + external pack path
 * resolution, DXBC PSV0 reflection parsing, .dtmat header validation, and
 * settings.textures.toml persistence.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_mat {

inline constexpr uint32_t kStateMagic = 0x44544D52u; // "DTMR"
inline constexpr uint32_t kDtMatMagic = 0x544D5444u; // "DTMT"
inline constexpr uint32_t kDtMatVersionRgba8 = 1u;
inline constexpr uint32_t kDtMatVersionBc7 = 2u;
inline constexpr uint32_t kDtMatVersion = kDtMatVersionRgba8; // legacy v1 alias
inline constexpr uint32_t kDtMatMinLayers = 16u;
inline constexpr uint32_t kDtMatMaxLayers = 32u;
inline constexpr uint32_t kMaxPacks = 16u;
inline constexpr uint32_t kMaxIdLen = 64u;
inline constexpr uint32_t kMaxNameLen = 64u;
inline constexpr uint32_t kMaxDescLen = 128u;
inline constexpr uint32_t kMaxPathLen = 512u;

enum PackCategory : uint32_t {
    cat_materials = 0,
    cat_shaders = 1,
    cat_textures = 2,
    cat_other = 3,
};

enum ShaderMode : uint8_t {
    mode_off = 0,
    mode_procedural = 1,
    mode_pbr = 2,
};

enum ShaderCategory : uint8_t {
    scat_none = 0,
    scat_terrain = 1,   // terrain_fs, terrain_fs_sheet, terrain_culvert_fs, rock_fs, sheet_fs
    scat_vehicles = 2,  // mesh*, part*, skin_tex*
    scat_foliage = 3,   // tree*, log_fs
    scat_particles = 4, // clod_vs/fs, clump_vs, grain_vs/fs, g_grain_fs, dust_fs
    scat_grass = 5,     // grass_vs, grass_fs, grass_tuft_fs
};

enum MaterialPreset : uint8_t {
    preset_combined_pbr = 0,
    preset_vehicles_foliage = 1,
    preset_procedural = 2,
    preset_off = 3,
    preset_custom = 4,
};

enum QualityScalingMode : uint8_t {
    qs_auto = 0,  // Scale fades, hex-LOD, and sampler aniso with stock Graphics preset
    qs_ultra = 1, // Lock fades, hex-LOD, and aniso to Ultra tier
};

// Live cb3, space3 GPU contract (32 bytes, 2x float4, pushed via SDL_PushGPUFragmentUniformData slot 3).
struct MaterialParams {
    // Row 0 (offsets 0..15)
    float world_fade_near;   // 45 / 65 / 85 / 105 m
    float world_fade_far;    // 110 / 160 / 210 / 260 m
    float hex_lod_near;      // 0 / 35 / 65 / 95 m
    float hex_lod_far;       // 0 / 55 / 95 / 140 m (<= 1.0 => 1-tap planar on Low!)
    // Row 1 (offsets 16..31)
    float grass_fade_near;   // Live LookConfig grass.near[q]: 25 / 40 / 60 / 60 m
    float grass_fade_far;    // Live LookConfig grass.radius[q]: 60 / 90 / 135 / 135 m
    float wear_fade_far;     // Vehicle edge wear fade end (m): 36 / 52 / 72 / 88
    float particle_fade_far; // Live LookConfig clods.reach[q]-scaled: 35 / 70 / 140 / 140 m
};
static_assert(sizeof(MaterialParams) == 32);

struct LookDistances {
    float grass_near;
    float grass_radius;
    float terrain_lod_scale;
    float clods_reach;
};

struct Psv0Resources {
    uint32_t space2_samplers;
    uint32_t space3_cbuffers;
};

inline constexpr uint32_t clamp_quality_preset(int32_t q) {
    if (q <= 0)
        return 0u;
    return q >= 3 ? 3u : static_cast<uint32_t>(q);
}

inline constexpr uint32_t effective_quality_tier(QualityScalingMode qs, uint32_t live_quality) {
    return (qs == qs_ultra) ? 3u : (live_quality > 3u ? 3u : live_quality);
}

inline constexpr bool is_scene_render_pass(uint32_t num_color, const void* depth_target) {
    return num_color > 0u && depth_target != nullptr;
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

struct MaterialToggles {
    ShaderMode terrain;   // off | procedural | pbr
    ShaderMode vehicles;  // off | pbr
    ShaderMode foliage;   // off | pbr
    ShaderMode grass;     // off | pbr
    ShaderMode particles; // off | procedural | pbr
};

struct PackEntry {
    char id[kMaxIdLen];
    char name[kMaxNameLen];
    char description[kMaxDescLen];
    PackCategory category;
    int32_t priority;
    uint32_t shader_count;
    uint8_t enabled;
    uint8_t default_enabled;
    uint8_t has_shaders;
    uint8_t has_atlas;
};

enum VehicleInputs : uint8_t {
    vehicle_standalone = 0,
    vehicle_companion = 1,
    vehicle_unavailable = 2,
};

struct MaterialState {
    uint32_t magic;
    uint32_t initialized;
    uint8_t config_loaded;
    uint8_t pending_reload;
    uint8_t env_pack_forced;
    uint8_t has_unified_pbr;
    uint8_t has_unified_procedural;
    uint8_t has_unified_atlas;
    QualityScalingMode quality_scaling;
    VehicleInputs vehicle_inputs;
    MaterialToggles toggles;
    uint32_t reload_count;
    uint32_t override_hits;
    uint32_t last_reload_overrides;
    uint32_t pack_count;
    char game_dir[kMaxPathLen];
    char mod_dir[kMaxPathLen];
    PackEntry packs[kMaxPacks];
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

using FileExistsFn = bool (*)(const char* path, void* ctx);

void zero_bytes(void* dst, size_t n);
size_t str_len(const char* s);
bool str_eq(const char* a, const char* b);
bool str_eq_ci(const char* a, const char* b);
int str_cmp(const char* a, const char* b);
void str_copy(char* dst, size_t cap, const char* src);
void str_copy_n(char* dst, size_t cap, const char* src, size_t n);
bool str_append(char* dst, size_t cap, const char* src);
bool str_append_uint(char* dst, size_t cap, uint32_t value);
bool utf8_to_wide(const char* src, char16_t* dst, size_t dst_cap);
bool wide_to_utf8(const char16_t* src, char* dst, size_t dst_cap);

bool is_safe_id(const char* s);
bool is_safe_shader_stem(const char* s);
PackCategory parse_category(const char* s);

ShaderCategory classify_shader_stem(const char* stem);
void default_toggles(MaterialToggles& toggles);
void apply_preset(MaterialToggles& toggles, MaterialPreset preset);
MaterialPreset detect_preset(const MaterialToggles& toggles);
bool any_pbr_enabled(const MaterialToggles& toggles);
bool any_shader_enabled(const MaterialToggles& toggles);
const char* preset_label(MaterialPreset preset);
const char* shader_mode_name(ShaderMode mode);
const char* quality_scaling_label(QualityScalingMode mode);
const char* quality_scaling_token(QualityScalingMode mode);
bool parse_preset_token(const char* token, MaterialPreset& out_preset);
LookDistances default_look_distances(uint32_t quality);
LookDistances sanitize_look_distances(const LookDistances& raw, uint32_t quality);
MaterialParams build_material_params(QualityScalingMode qs, uint32_t live_quality, const LookDistances& look);

void reset_state(MaterialState& state);
bool parse_pack_manifest(const char* text, size_t len, const char* dir_id, PackEntry& out);
bool add_discovered_pack(MaterialState& state, const PackEntry& entry);
void sort_packs_by_priority(MaterialState& state);
bool parse_materials_config(const char* text, size_t len, MaterialState& state);
size_t serialize_materials_config(const MaterialState& state, char* out, size_t cap);

bool select_active_pack(MaterialState& state, const char* pack_id);
int32_t active_pack_index(const MaterialState& state);
int32_t first_atlas_pack_index(const MaterialState& state);
uint32_t count_enabled_packs(const MaterialState& state);

bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool build_dir_shader_path(const char* base_dir, const char* subdir, const char* stem,
                           char* out_path, size_t out_cap);
bool build_pack_shader_path(const char* game_dir, const char* pack_id, const char* stem,
                            char* out_path, size_t out_cap);
VehicleInputs select_vehicle_inputs(const char* mod_dir, bool has_companion, FileExistsFn file_exists, void* ctx);
bool resolve_shader_override(const MaterialState& state, const char* stock_path,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx);
bool build_pack_atlas_path(const char* game_dir, const char* pack_id,
                           char* out_path, size_t out_cap);
bool resolve_pack_atlas_path(const MaterialState& state,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx);

bool parse_dxil_psv0_resources(const uint8_t* data, size_t size, Psv0Resources& out);
bool parse_dxil_space2_samplers(const uint8_t* data, size_t size, uint32_t& out_samplers);
bool validate_dtmat_header(const DtMatHeader& hdr, uint32_t& out_array_bytes);

inline constexpr bool is_dtmat_bc7(uint32_t version) {
    return version == kDtMatVersionBc7;
}

inline constexpr uint32_t dtmat_mip_bytes(uint32_t width, uint32_t height, uint32_t version) {
    if (is_dtmat_bc7(version)) {
        const uint32_t blocks_w = (width + 3u) / 4u;
        const uint32_t blocks_h = (height + 3u) / 4u;
        return blocks_w * blocks_h * 16u;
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

// Pack/unpack (first_slot, extra_count) into HandleSlotMap's uint32_t value:
//   extra_count == 2: stock 1K PBR albedo + normal atlas
//   extra_count == 3: 1K PBR atlas + 3rd baked-bevel Texture2DArray from "dt.vehicle_opt"
inline constexpr uint32_t pack_sampler_binding(uint32_t first_slot, uint32_t extra_count) {
    return (first_slot & 0xFFFFu) | ((extra_count & 0xFFFFu) << 16u);
}

inline constexpr uint32_t unpack_sampler_first_slot(uint32_t packed) {
    return packed & 0xFFFFu;
}

inline constexpr uint32_t unpack_sampler_extra_count(uint32_t packed) {
    const uint32_t count = (packed >> 16u) & 0xFFFFu;
    return count != 0u ? count : 2u;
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

bool parse_textures_env(const char* value, size_t len, bool& out_disabled);
bool parse_textures_config(const char* text, size_t len, bool& out_disabled);
size_t serialize_textures_config(bool disabled, char* out, size_t cap);

// Fixed-capacity open-addressed hash table with backward-shift deletion (Knuth Algorithm R).
// Eliminates O(Cap) linear scans on hot SDL_BindGPUGraphicsPipeline draw calls without tombstones.
template <uint32_t Cap>
struct HandleSlotMap {
    static_assert((Cap & (Cap - 1u)) == 0u && Cap >= 4u, "HandleSlotMap capacity must be power-of-two >= 4");
    static constexpr uint32_t kMask = Cap - 1u;

    struct Entry {
        void* handle;
        uint32_t first_slot;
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
            entries[i].first_slot = 0u;
            entries[i].active = 0u;
        }
    }

    bool lookup(void* handle, uint32_t& out_slot) const {
        if (!handle || count == 0u)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            const Entry& e = entries[idx];
            if (!e.active)
                return false;
            if (e.handle == handle) {
                out_slot = e.first_slot;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    bool insert(void* handle, uint32_t first_slot) {
        if (!handle)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            Entry& e = entries[idx];
            if (!e.active) {
                if (count + 1u >= Cap)
                    return false;
                e.handle = handle;
                e.first_slot = first_slot;
                e.active = 1u;
                ++count;
                return true;
            }
            if (e.handle == handle) {
                e.first_slot = first_slot;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    bool remove(void* handle) {
        if (!handle || count == 0u)
            return false;
        uint32_t idx = hash_ptr(handle);
        for (uint32_t probe = 0; probe < Cap; ++probe) {
            if (!entries[idx].active)
                return false;
            if (entries[idx].handle == handle) {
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
                entries[hole].first_slot = 0u;
                entries[hole].active = 0u;
                --count;
                return true;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }
};

} // namespace dt_mat
