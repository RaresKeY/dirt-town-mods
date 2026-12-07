#pragma once
/* Clean-room freestanding core logic for Dirt Town Material & Shader Runtime.
 *
 * Handles safe shader-pack discovery (mod.toml), dt_materials.toml parsing/serialization,
 * priority-ordered shader & GPU atlas path resolution, DXBC PSV0 reflection parsing,
 * .dtmat header validation, and settings.textures.toml persistence.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_mat {

inline constexpr uint32_t kStateMagic = 0x44544D52u; // "DTMR"
inline constexpr uint32_t kDtMatMagic = 0x544D5444u; // "DTMT"
inline constexpr uint32_t kDtMatVersion = 1u;
inline constexpr uint32_t kDtMatMinLayers = 16u;
inline constexpr uint32_t kDtMatMaxLayers = 32u;
inline constexpr uint32_t kMaxPacks = 16u;
inline constexpr uint32_t kMaxIdLen = 48u;
inline constexpr uint32_t kMaxNameLen = 64u;
inline constexpr uint32_t kMaxDescLen = 128u;
inline constexpr uint32_t kMaxPathLen = 512u;

enum PackCategory : uint32_t {
    cat_materials = 0,
    cat_shaders = 1,
    cat_textures = 2,
    cat_other = 3,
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

struct MaterialState {
    uint32_t magic;
    uint32_t initialized;
    uint8_t config_loaded;
    uint8_t pending_reload;
    uint8_t env_pack_forced;
    uint8_t reserved0;
    uint32_t reload_count;
    uint32_t override_hits;
    uint32_t last_reload_overrides;
    uint32_t pack_count;
    char game_dir[kMaxPathLen];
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

bool is_safe_id(const char* s);
bool is_safe_shader_stem(const char* s);
PackCategory parse_category(const char* s);

void reset_state(MaterialState& state);
bool parse_pack_manifest(const char* text, size_t len, const char* dir_id, PackEntry& out);
bool add_discovered_pack(MaterialState& state, const PackEntry& entry);
void sort_packs_by_priority(MaterialState& state);
bool parse_materials_config(const char* text, size_t len, MaterialState& state);
size_t serialize_materials_config(const MaterialState& state, char* out, size_t cap);

// Select a single exclusive active pack (or nullptr / "off" for vanilla stock shaders).
bool select_active_pack(MaterialState& state, const char* pack_id);
// Return index of highest-priority enabled pack, or -1 if none enabled (stock).
int32_t active_pack_index(const MaterialState& state);
// Return index of highest-priority discovered pack with a materials.dtmat atlas, or -1 if none.
int32_t first_atlas_pack_index(const MaterialState& state);
uint32_t count_enabled_packs(const MaterialState& state);

bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap);
bool build_pack_shader_path(const char* game_dir, const char* pack_id, const char* stem,
                            char* out_path, size_t out_cap);
bool resolve_shader_override(const MaterialState& state, const char* stock_path,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx);
bool build_pack_atlas_path(const char* game_dir, const char* pack_id,
                           char* out_path, size_t out_cap);
bool resolve_pack_atlas_path(const MaterialState& state,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx);

bool parse_dxil_space2_samplers(const uint8_t* data, size_t size, uint32_t& out_samplers);
bool validate_dtmat_header(const DtMatHeader& hdr, uint32_t& out_array_bytes);

bool parse_textures_env(const char* value, size_t len, bool& out_disabled);
bool parse_textures_config(const char* text, size_t len, bool& out_disabled);
size_t serialize_textures_config(bool disabled, char* out, size_t cap);

} // namespace dt_mat
