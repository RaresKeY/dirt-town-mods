#pragma once
/* Clean-room freestanding core logic for Dirt Town Stock Vehicle Optimization.
 *
 * Handles:
 *   - .dtuv (DTUV v1/v2) & .dtbak (DTBK v1 RGBA8 / v2 BC7) binary header parsing & mip math
 *   - Concatenated multi-LOD + legacy v1 FNV-1a 64-bit mesh vertex-buffer head matching
 *   - Stock machines/<name>.mesh & machines/<name>.coarse path routing & sibling .dtuv derivation
 *   - Priority-independent standalone shader routing (cooperates with materials.dll)
 *   - DXBC ISG1/ISGN vertex input detection (patched mesh_vs & part_vs) and PSV0 sampler count
 *   - SDL3 GPU vertex input layout extension, auto-growing dummy VB math, & per-pass VB binding
 *   - 16-player dynamic AdaptiveLodController with hysteresis, deadband, and Stock LOD0 safeguard
 *   - dt_vehicle_opt.toml & env configuration parsing/serialization and UTF-8 <-> UTF-16 helpers
 *   - O(1) open-addressed HandleMap with backward-shift deletion (zero heap allocations)
 */

#include "dt_vehicle_opt_api.h"

#include <stddef.h>
#include <stdint.h>

static_assert(offsetof(DtVehicleOptService, abi_version) == 0u, "v1 abi_version offset must stay 0");
static_assert(offsetof(DtVehicleOptService, struct_size) == 4u, "v2 struct_size occupies v1 alignment slot");
static_assert(offsetof(DtVehicleOptService, get_baked_binding) == 8u, "v1 get_baked_binding offset must stay 8");

namespace dt_vopt {

inline constexpr uint32_t kDtUvMagic = 0x56555444u;          // "DTUV"
inline constexpr uint32_t kDtUvVersion = 1u;
inline constexpr uint32_t kDtUvVersionMax = 2u;
inline constexpr uint32_t kDtUvHeaderBytes = 32u;

inline constexpr uint32_t kDtBakMagic = 0x4B425444u;         // "DTBK"
inline constexpr uint32_t kDtBakVersionRgba8 = 1u;
inline constexpr uint32_t kDtBakVersionBc7 = 2u;
inline constexpr uint32_t kDtBakVersion = kDtBakVersionRgba8;
inline constexpr uint32_t kDtBakHeaderBytes = 32u;
inline constexpr uint32_t kDtBakFormatRgba8Unorm = 4u;       // SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
inline constexpr uint32_t kDtBakFormatBc7Unorm = 18u;        // SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM
inline constexpr uint32_t kDtbakStagingBudgetBytes = 64u * 1024u * 1024u;

inline constexpr uint32_t kMaxLayers = 248u;                 // color.a 0..247 baked; 248..255 reserved (0xFF=stock)
inline constexpr uint32_t kMaxMeshVerts = 1048576u;          // 1M verts max per mesh/concatenated LOD VB
inline constexpr uint32_t kInitialDummyUvVerts = 327680u;    // 327,680 * 8 = 2,621,440 B initial fallback
inline constexpr uint32_t kDummyUvVerts = kInitialDummyUvVerts;
inline constexpr uint32_t kDummyUvGrowStep = 65536u;
inline constexpr uint32_t kVertexStrideBytes = 28u;          // Dirt Town DIGM vertex stride
inline constexpr uint32_t kUvStrideBytes = 8u;               // uint16x2 + int8x4
inline constexpr uint32_t kHeadHashMaxBytes = 4096u;

inline constexpr uint32_t kMaxDtUvCatalog = 256u;
inline constexpr uint32_t kMeshUvMapCap = 256u;
inline constexpr uint32_t kShaderMapCap = 256u;
inline constexpr uint32_t kPipelineMapCap = 512u;
inline constexpr uint32_t kMaxTrackedPasses = 8u;
inline constexpr uint32_t kMaxPathLen = 512u;
inline constexpr uint32_t kMaxNameLen = 64u;
inline constexpr uint32_t kMaxPipelineVbs = 8u;
inline constexpr uint32_t kMaxPipelineAttrs = 16u;

// Verified against SDL3/SDL_gpu.h
inline constexpr uint32_t kSdlVertexFmtByte4Norm = 18u;      // SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUshort2Norm = 27u;    // SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM
inline constexpr uint32_t kSdlVertexInputRateVertex = 0u;    // SDL_GPU_VERTEXINPUTRATE_VERTEX

// World::draws DrawRec binary layout constants (verified on builds 27184849 & 27140130).
inline constexpr uint32_t kDrawRecStride = 0x120u;
inline constexpr uint32_t kDrawRecTypeOff = 0x6Cu;
inline constexpr uint32_t kDrawRecGroupIdOff = 0x98u;
inline constexpr uint32_t kDrawTypeMesh = 3u;
inline constexpr uint32_t kMaxDrawRecordsScan = 16384u;

// Resolve [data, end) across legacy {begin, end, cap} and Staging 4 {data, size, cap} vector ABIs.
inline const uint8_t* resolve_vec_end_bytes(
    const uint8_t* data,
    uintptr_t second_word,
    size_t elem_stride,
    size_t max_elems,
    bool vec_size_abi
) {
    if (!data)
        return nullptr;
    if (!vec_size_abi)
        return reinterpret_cast<const uint8_t*>(second_word);
    if (elem_stride == 0u || second_word > max_elems)
        return data;
    return data + static_cast<size_t>(second_word) * elem_stride;
}

// Adaptive LOD hysteresis & safeguard constants.
inline constexpr uint32_t kLodMinHoldFrames = 30u;
inline constexpr float kStockForceLod0NearM = 10000.0f;
inline constexpr float kStockForceLod0FarM = 20000.0f;
inline constexpr uint32_t kRendererDebugForceLod0Bit = (1u << 19);

struct DtUvHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t layer_id;
    uint32_t vertex_count;
    uint32_t mesh_vb_bytes;
    uint64_t head_fnv64;
    uint32_t reserved;
};

struct DtBakHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t layers;
    uint32_t mip_levels;
    uint32_t format;
    uint32_t reserved;
};

struct DtUvCatalogEntry {
    uint32_t layer_id;
    uint32_t vertex_count;
    uint32_t mesh_vb_bytes;
    uint64_t head_fnv64;
    char file_path[kMaxPathLen];
};

struct DtUvCatalog {
    uint32_t count;
    DtUvCatalogEntry entries[kMaxDtUvCatalog];
};

struct VsCompanionLayout {
    uint32_t companion_slot; // 0 = unpatched, 1 = mesh_vs, 2 = part_vs
    uint32_t uv_location;    // 3 for mesh_vs, 4 for part_vs
    uint32_t tan_location;   // 4 for mesh_vs, 5 for part_vs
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

struct MeshUvBinding {
    void* uv_vb;
    uint32_t vertex_count;
    uint8_t owned_by_vopt;
    uint8_t pad[3];
};

struct PipelineTrackInfo {
    uint32_t companion_slot; // 0 = none, 1 = mesh_vs, 2 = part_vs
    uint32_t baked_slot;     // valid iff has_baked_fs != 0
    uint8_t has_baked_fs;    // 1 = standalone +1 space2 sampler shader
    uint8_t pad[3];
};

struct PassBindState {
    void* pass;
    uint32_t companion_slot;
    void* slot0_vb;
    uint32_t slot0_offset;
    void* slot1_vb;
    uint32_t slot1_offset;
    uint8_t slot1_clobbered_by_vopt;
    uint8_t pad[3];
    uint32_t age;
};

struct RestoreSlot1Decision {
    bool should_restore;
    void* buffer;
    uint32_t offset;
};

struct CompanionBindDecision {
    bool should_bind;
    uint32_t companion_slot;
    void* buffer;
    uint32_t offset;
    RestoreSlot1Decision restore_slot1;
};

struct LodTableValues {
    float coarse_m[4];
    float coarse_far_m[4];
    int32_t coarse_shadow[4];
};

struct AdaptiveLodController {
    uint8_t stock_saved;
    uint8_t has_sampled;
    uint8_t current_tier;
    uint8_t pending_tier;
    uint32_t pending_frames;
    uint32_t cooldown_frames;
    uint32_t last_active_vehicles;
    uint32_t last_quality_preset;
    LodTableValues stock_values;
    LodTableValues active_values;

    void reset();
    void capture_stock(const LodTableValues& stock);
    static uint32_t raw_tier_for_vehicles(uint32_t active_vehicles);
    static uint32_t hysteresis_target_tier(uint32_t current, uint32_t active_vehicles);
    static void fill_table_for_auto_tier(uint32_t tier, LodTableValues& out);
    static void fill_table_for_mode(DtVehicleLodMode mode, uint32_t auto_tier, LodTableValues& out);

    void update(uint32_t active_vehicles, int32_t quality_preset,
                DtVehicleLodMode mode, bool enabled, bool has_mod_meshes,
                bool advance_frame, LodTableValues& out_values);
    DtVehicleOptLodDistances current_distances() const;
};

struct VehicleOptConfig {
    bool enabled;
    DtVehicleLodMode lod_mode;
    bool baked_bevels;
};

using FileExistsFn = bool (*)(const char* path, void* ctx);

inline constexpr bool is_dtbak_bc7(uint32_t version, uint32_t format) {
    return version == kDtBakVersionBc7 && format == kDtBakFormatBc7Unorm;
}

inline constexpr uint64_t dtbak_mip_bytes(uint32_t width, uint32_t height, bool bc7) {
    const uint32_t w = width > 0u ? width : 1u;
    const uint32_t h = height > 0u ? height : 1u;
    if (bc7) {
        const uint64_t bw = (static_cast<uint64_t>(w) + 3ull) / 4ull;
        const uint64_t bh = (static_cast<uint64_t>(h) + 3ull) / 4ull;
        return bw * bh * 16ull;
    }
    return static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ull;
}

inline constexpr uint32_t dtbak_transfer_stride_texels(uint32_t dim, bool bc7) {
    const uint32_t d = dim > 0u ? dim : 1u;
    if (bc7) {
        const uint32_t aligned = (d + 3u) & ~3u;
        return aligned < 4u ? 4u : aligned;
    }
    return d;
}

inline constexpr uint32_t compute_dtbak_chunk_layers(uint32_t total_layers, uint32_t layer_bytes,
                                                     uint32_t budget_bytes = kDtbakStagingBudgetBytes) {
    if (total_layers == 0u || layer_bytes == 0u)
        return 1u;
    uint32_t per_chunk = budget_bytes / layer_bytes;
    if (per_chunk == 0u)
        per_chunk = 1u;
    if (per_chunk > total_layers)
        per_chunk = total_layers;
    return per_chunk;
}

inline constexpr uint32_t compute_required_dummy_verts(uint32_t current_verts, uint32_t needed_verts) {
    if (needed_verts <= current_verts)
        return current_verts;
    if (needed_verts >= kMaxMeshVerts)
        return kMaxMeshVerts;
    const uint32_t rounded = ((needed_verts + kDummyUvGrowStep - 1u) / kDummyUvGrowStep) * kDummyUvGrowStep;
    return rounded > kMaxMeshVerts ? kMaxMeshVerts : rounded;
}

void zero_bytes(void* dst, size_t n);
size_t str_len(const char* s);
bool str_eq(const char* a, const char* b);
bool str_eq_ci(const char* a, const char* b);
void str_copy(char* dst, size_t cap, const char* src);
void str_copy_n(char* dst, size_t cap, const char* src, size_t n);
bool str_append(char* dst, size_t cap, const char* src);
bool str_append_uint(char* dst, size_t cap, uint32_t value);
bool str_append_tenths(char* dst, size_t cap, float value);
bool is_safe_id(const char* s);

bool utf8_to_utf16(const char* src, char16_t* dst, size_t dst_cap);
bool utf16_to_utf8(const char16_t* src, char* dst, size_t dst_cap);

uint64_t fnv1a_64(const uint8_t* data, size_t len);
uint64_t hash_vb_head(const uint8_t* vb, size_t byte_size);

bool parse_dtuv_header(const uint8_t* raw, size_t raw_size, DtUvHeader& out);
bool validate_dtuv_file_size(const DtUvHeader& hdr, uint64_t file_size);
bool parse_dtbak_header(const uint8_t* raw, size_t raw_size, DtBakHeader& out,
                        uint32_t& out_layer_bytes, uint64_t& out_total_payload_bytes);

void reset_catalog(DtUvCatalog& cat);
bool catalog_has_path(const DtUvCatalog& cat, const char* file_path);
bool catalog_add(DtUvCatalog& cat, const DtUvHeader& hdr, const char* file_path);
const DtUvCatalogEntry* catalog_match_vb(const DtUvCatalog& cat, const uint8_t* src_ptr, size_t byte_size);

bool extract_machine_asset_name(const char* stock_path, char* out_name, size_t out_cap);
bool derive_sibling_dtuv_path(const char* mesh_path, char* out_dtuv_path, size_t out_cap);
bool resolve_machine_asset_override(const char* mod_dir, const char* stock_path,
                                    char* out_path, size_t out_cap,
                                    FileExistsFn file_exists, void* ctx);
bool resolve_baked_atlas_path(const char* mod_dir, const char* game_dir,
                              char* out_path, size_t out_cap,
                              FileExistsFn file_exists, void* ctx);

bool is_materials_shader_path(const char* path);
bool is_heavy_shaders_path(const char* path);
bool is_visual_overhaul_path(const char* path);
bool is_external_shader_mod_path(const char* path);
bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool is_vehicle_shader_stem(const char* stem);
bool resolve_standalone_shader_override(const char* mod_dir, const char* stock_path,
                                        char* out_path, size_t out_cap,
                                        FileExistsFn file_exists, void* ctx);

bool detect_vs_companion_layout(const uint8_t* dxbc, size_t size, VsCompanionLayout& out);
bool parse_dxil_space2_samplers(const uint8_t* dxbc, size_t size, uint32_t& out_samplers);

bool extend_vertex_input_state(const SdlVertexBufferDesc* src_vbs, uint32_t src_vb_count,
                               const SdlVertexAttribute* src_attrs, uint32_t src_attr_count,
                               const VsCompanionLayout& layout,
                               SdlVertexBufferDesc (&dst_vbs)[kMaxPipelineVbs], uint32_t& dst_vb_count,
                               SdlVertexAttribute (&dst_attrs)[kMaxPipelineAttrs], uint32_t& dst_attr_count);

uint32_t count_active_vehicles_in_draws(const uint8_t* draws_begin, const uint8_t* draws_end);
bool should_advance_lod_sample(uint32_t site_index, uint8_t is_shadow_arg, uint8_t is_mirror_pass);
bool should_force_mirror_lod0(bool enabled, DtVehicleLodMode mode, bool has_mod_meshes);
uint8_t begin_mirror_lod0_guard(uint32_t* debug_flags, bool force_lod0);
void end_mirror_lod0_guard(uint32_t* debug_flags, uint8_t guard_token);

void default_vehicle_opt_config(VehicleOptConfig& out);
bool parse_bool_env(const char* value, size_t len, bool& out_enabled);
bool parse_lod_mode_token(const char* value, size_t len, DtVehicleLodMode& out_mode);
const char* lod_mode_token(DtVehicleLodMode mode);
const char* lod_mode_label(DtVehicleLodMode mode);
bool parse_vehicle_opt_config(const char* text, size_t len, VehicleOptConfig& out);
size_t serialize_vehicle_opt_config(const VehicleOptConfig& cfg, char* out, size_t cap);
void format_lod_status_line(const DtVehicleOptStats& stats, char* out, size_t out_cap);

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

    // Inserts or replaces key; if replaced, writes previous value to out_prev and sets had_prev=true.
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

    void on_bind_slot1_vb(void* pass, void* slot1_vb, uint32_t slot1_offset);
    CompanionBindDecision on_bind_pipeline(void* pass, uint32_t companion_slot,
                                           const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                           void* dummy_uv_vb, bool enabled);
    CompanionBindDecision on_bind_slot0_vb(void* pass, void* slot0_vb, uint32_t slot0_offset,
                                           const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                           void* dummy_uv_vb, bool enabled);
};

uint32_t remove_entries_by_uv_vb(HandleMap<kMeshUvMapCap, MeshUvBinding>& map, void* uv_vb);

} // namespace dt_vopt
