#pragma once
/* Clean-room freestanding core logic for Dirt Town Stock Vehicle Optimization.
 *
 * Handles:
 *   - .dtuv (DTUV v1) & .dtbak (DTBK v1) binary header parsing and validation
 *   - FNV-1a 64-bit mesh vertex-buffer head matching
 *   - Stock machines/<name>.mesh & machines/<name>.coarse path routing
 *   - DXBC ISG1/ISGN vertex input detection (patched mesh_vs & part_vs) and PSV0 sampler count
 *   - SDL3 GPU vertex input layout extension & per-pass companion VB binding state
 *   - dt_vehicle_opt.toml & DT_VEHICLE_OPT configuration parsing/serialization
 *   - O(1) open-addressed HandleMap with backward-shift deletion (zero heap allocations)
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_VEHICLE_OPT_SERVICE_NAME "dt.vehicle_opt"
#define DT_VEHICLE_OPT_ABI_VERSION 1u

typedef struct DtVehicleOptService {
    uint32_t abi_version;
    uint32_t (*get_baked_binding)(void* device, void** out_tex, void** out_sampler);
} DtVehicleOptService;

#ifdef __cplusplus
}
#endif

namespace dt_vopt {

inline constexpr uint32_t kDtUvMagic = 0x56555444u;          // "DTUV"
inline constexpr uint32_t kDtUvVersion = 1u;
inline constexpr uint32_t kDtUvHeaderBytes = 32u;

inline constexpr uint32_t kDtBakMagic = 0x4B425444u;         // "DTBK"
inline constexpr uint32_t kDtBakVersion = 1u;
inline constexpr uint32_t kDtBakHeaderBytes = 32u;
inline constexpr uint32_t kDtBakFormatRgba8Unorm = 4u;

inline constexpr uint32_t kMaxLayers = 32u;
inline constexpr uint32_t kMaxMeshVerts = 524288u;
inline constexpr uint32_t kDummyUvVerts = 327680u;           // 327,680 * 8 = 2,621,440 B
inline constexpr uint32_t kVertexStrideBytes = 28u;          // Dirt Town DIGM vertex stride
inline constexpr uint32_t kUvStrideBytes = 8u;               // uint16x2 + int8x4
inline constexpr uint32_t kHeadHashMaxBytes = 4096u;

inline constexpr uint32_t kMaxDtUvCatalog = 64u;
inline constexpr uint32_t kMeshUvMapCap = 64u;
inline constexpr uint32_t kShaderMapCap = 256u;
inline constexpr uint32_t kPipelineMapCap = 512u;
inline constexpr uint32_t kMaxTrackedPasses = 8u;
inline constexpr uint32_t kMaxPathLen = 512u;
inline constexpr uint32_t kMaxNameLen = 64u;
inline constexpr uint32_t kMaxPipelineVbs = 8u;
inline constexpr uint32_t kMaxPipelineAttrs = 16u;

// Verified against /usr/include/SDL3/SDL_gpu.h
inline constexpr uint32_t kSdlVertexFmtByte4Norm = 18u;      // SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM
inline constexpr uint32_t kSdlVertexFmtUshort2Norm = 27u;    // SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM
inline constexpr uint32_t kSdlVertexInputRateVertex = 0u;    // SDL_GPU_VERTEXINPUTRATE_VERTEX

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
    uint32_t age;
};

struct CompanionBindDecision {
    bool should_bind;
    uint32_t companion_slot;
    void* buffer;
    uint32_t offset;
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
bool is_safe_id(const char* s);

uint64_t fnv1a_64(const uint8_t* data, size_t len);
uint64_t hash_vb_head(const uint8_t* vb, size_t byte_size);

bool parse_dtuv_header(const uint8_t* raw, size_t raw_size, DtUvHeader& out);
bool validate_dtuv_file_size(const DtUvHeader& hdr, uint64_t file_size);
bool parse_dtbak_header(const uint8_t* raw, size_t raw_size, DtBakHeader& out,
                        uint32_t& out_layer_bytes, uint64_t& out_total_payload_bytes);

void reset_catalog(DtUvCatalog& cat);
bool catalog_add(DtUvCatalog& cat, const DtUvHeader& hdr, const char* file_path);
const DtUvCatalogEntry* catalog_match_vb(const DtUvCatalog& cat, const uint8_t* src_ptr, size_t byte_size);

bool extract_machine_asset_name(const char* stock_path, char* out_name, size_t out_cap);
bool resolve_machine_asset_override(const char* mod_dir, const char* stock_path,
                                    char* out_path, size_t out_cap,
                                    FileExistsFn file_exists, void* ctx);
bool resolve_baked_atlas_path(const char* mod_dir, const char* game_dir,
                              char* out_path, size_t out_cap,
                              FileExistsFn file_exists, void* ctx);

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

bool parse_bool_env(const char* value, size_t len, bool& out_enabled);
bool parse_vehicle_opt_config(const char* text, size_t len, bool& out_enabled);
size_t serialize_vehicle_opt_config(bool enabled, char* out, size_t cap);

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

    CompanionBindDecision on_bind_pipeline(void* pass, uint32_t companion_slot,
                                           const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                           void* dummy_uv_vb, bool enabled);
    CompanionBindDecision on_bind_slot0_vb(void* pass, void* slot0_vb, uint32_t slot0_offset,
                                           const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                           void* dummy_uv_vb, bool enabled);
};

} // namespace dt_vopt
