#include "vehicle_opt_core.h"

namespace dt_vopt {

namespace {

inline char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool is_id_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t read_u64_le(const uint8_t* p) {
    return static_cast<uint64_t>(read_u32_le(p))
        | (static_cast<uint64_t>(read_u32_le(p + 4u)) << 32);
}

struct Slice {
    const char* data;
    size_t len;
};

Slice trim_slice(const char* data, size_t len) {
    size_t start = 0;
    while (start < len && is_space(data[start]))
        ++start;
    size_t end = len;
    while (end > start && is_space(data[end - 1]))
        --end;
    return {data + start, end - start};
}

Slice strip_comment(const char* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '#')
            return trim_slice(data, i);
    }
    return trim_slice(data, len);
}

bool ends_with_ci(const char* s, size_t len, const char* suffix, size_t suf_len) {
    if (len < suf_len)
        return false;
    for (size_t i = 0; i < suf_len; ++i) {
        if (to_lower(s[len - suf_len + i]) != to_lower(suffix[i]))
            return false;
    }
    return true;
}

bool cstr_eq_ci_bounded(const uint8_t* data, size_t max_len, const char* lit) {
    size_t i = 0;
    while (i < max_len && data[i] != 0 && lit[i] != '\0') {
        if (to_lower(static_cast<char>(data[i])) != to_lower(lit[i]))
            return false;
        ++i;
    }
    return i < max_len && data[i] == 0 && lit[i] == '\0';
}

bool append_joined_path(const char* base_dir, const char* rel_path, char* out_path, size_t out_cap) {
    if (!base_dir || base_dir[0] == '\0' || !rel_path || rel_path[0] == '\0' || !out_path || out_cap == 0)
        return false;
    out_path[0] = '\0';
    if (!str_append(out_path, out_cap, base_dir))
        return false;
    const size_t len = str_len(out_path);
    if (len > 0 && out_path[len - 1] != '/' && out_path[len - 1] != '\\') {
        if (!str_append(out_path, out_cap, "\\")) {
            out_path[0] = '\0';
            return false;
        }
    }
    if (!str_append(out_path, out_cap, rel_path)) {
        out_path[0] = '\0';
        return false;
    }
    return true;
}

uint32_t max_mip_levels_for(uint32_t w, uint32_t h) {
    uint32_t m = (w > h) ? w : h;
    uint32_t levels = 1u;
    while (m > 1u) {
        m >>= 1u;
        ++levels;
    }
    return levels;
}

CompanionBindDecision resolve_companion_binding(uint32_t companion_slot, void* slot0_vb, uint32_t slot0_offset,
                                                const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                                void* dummy_uv_vb, bool enabled) {
    CompanionBindDecision d{false, 0u, nullptr, 0u};
    if (companion_slot == 0u)
        return d;
    void* chosen = dummy_uv_vb;
    uint32_t chosen_off = 0u;
    if (enabled && slot0_vb) {
        MeshUvBinding uv{};
        if (mesh_uv_map.lookup(slot0_vb, uv) && uv.uv_vb) {
            if (slot0_offset == 0u) {
                chosen = uv.uv_vb;
                chosen_off = 0u;
            } else if ((slot0_offset % kVertexStrideBytes) == 0u) {
                const uint32_t vert_off = slot0_offset / kVertexStrideBytes;
                if (vert_off < uv.vertex_count) {
                    chosen = uv.uv_vb;
                    chosen_off = vert_off * kUvStrideBytes;
                }
            }
        }
    }
    if (!chosen)
        return d;
    d.should_bind = true;
    d.companion_slot = companion_slot;
    d.buffer = chosen;
    d.offset = chosen_off;
    return d;
}

} // namespace

void zero_bytes(void* dst, size_t n) {
    auto* p = static_cast<volatile uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i)
        p[i] = 0;
}

size_t str_len(const char* s) {
    if (!s)
        return 0;
    size_t n = 0;
    while (s[n] != '\0')
        ++n;
    return n;
}

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}

bool str_eq_ci(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (to_lower(a[i]) != to_lower(b[i]))
            return false;
        ++i;
    }
    return a[i] == b[i];
}

void str_copy(char* dst, size_t cap, const char* src) {
    if (cap == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

void str_copy_n(char* dst, size_t cap, const char* src, size_t n) {
    if (cap == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < cap && i < n && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

bool str_append(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0)
        return false;
    size_t pos = str_len(dst);
    for (size_t i = 0; src[i] != '\0'; ++i) {
        if (pos + 1 >= cap) {
            dst[pos] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
    return true;
}

bool str_append_uint(char* dst, size_t cap, uint32_t value) {
    char digits[16];
    size_t count = 0;
    if (value == 0u) {
        digits[count++] = '0';
    } else {
        while (value > 0u && count < sizeof(digits)) {
            digits[count++] = static_cast<char>('0' + (value % 10u));
            value /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0; i < count; ++i)
        rev[i] = digits[count - 1 - i];
    rev[count] = '\0';
    return str_append(dst, cap, rev);
}

bool is_safe_id(const char* s) {
    if (!s || s[0] == '\0')
        return false;
    size_t len = 0;
    bool prev_dot = false;
    for (; s[len] != '\0'; ++len) {
        if (len + 1 >= kMaxNameLen)
            return false;
        const char c = s[len];
        if (!is_id_char(c))
            return false;
        if (c == '.' && prev_dot)
            return false;
        prev_dot = (c == '.');
    }
    if (s[0] == '.' || s[len - 1] == '.')
        return false;
    return true;
}

uint64_t fnv1a_64(const uint8_t* data, size_t len) {
    uint64_t h = 0xCBF29CE484222325ull;
    if (!data)
        return h;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 0x100000001B3ull;
    }
    return h;
}

uint64_t hash_vb_head(const uint8_t* vb, size_t byte_size) {
    const size_t n = (byte_size < kHeadHashMaxBytes) ? byte_size : kHeadHashMaxBytes;
    return fnv1a_64(vb, n);
}

bool parse_dtuv_header(const uint8_t* raw, size_t raw_size, DtUvHeader& out) {
    zero_bytes(&out, sizeof(out));
    if (!raw || raw_size < kDtUvHeaderBytes)
        return false;
    // Packed little-endian wire layout: <4sIIIIQI (head_fnv64 at byte offset 20, no padding).
    out.magic = read_u32_le(raw + 0u);
    out.version = read_u32_le(raw + 4u);
    out.layer_id = read_u32_le(raw + 8u);
    out.vertex_count = read_u32_le(raw + 12u);
    out.mesh_vb_bytes = read_u32_le(raw + 16u);
    out.head_fnv64 = read_u64_le(raw + 20u);
    out.reserved = read_u32_le(raw + 28u);

    if (out.magic != kDtUvMagic || out.version != kDtUvVersion)
        return false;
    if (out.layer_id >= kMaxLayers)
        return false;
    if (out.vertex_count == 0u || out.vertex_count > kMaxMeshVerts)
        return false;
    const uint64_t expected_vb_bytes = static_cast<uint64_t>(out.vertex_count) * kVertexStrideBytes;
    if (expected_vb_bytes != static_cast<uint64_t>(out.mesh_vb_bytes))
        return false;
    return true;
}

bool validate_dtuv_file_size(const DtUvHeader& hdr, uint64_t file_size) {
    const uint64_t expected = static_cast<uint64_t>(kDtUvHeaderBytes)
        + static_cast<uint64_t>(hdr.vertex_count) * kUvStrideBytes;
    return file_size == expected;
}

bool parse_dtbak_header(const uint8_t* raw, size_t raw_size, DtBakHeader& out,
                        uint32_t& out_layer_bytes, uint64_t& out_total_payload_bytes) {
    zero_bytes(&out, sizeof(out));
    out_layer_bytes = 0u;
    out_total_payload_bytes = 0u;
    if (!raw || raw_size < kDtBakHeaderBytes)
        return false;

    out.magic = read_u32_le(raw + 0u);
    out.version = read_u32_le(raw + 4u);
    out.width = read_u32_le(raw + 8u);
    out.height = read_u32_le(raw + 12u);
    out.layers = read_u32_le(raw + 16u);
    out.mip_levels = read_u32_le(raw + 20u);
    out.format = read_u32_le(raw + 24u);
    out.reserved = read_u32_le(raw + 28u);

    if (out.magic != kDtBakMagic || out.version != kDtBakVersion)
        return false;
    if (out.width == 0u || out.width > 4096u || out.height == 0u || out.height > 4096u)
        return false;
    if (out.layers == 0u || out.layers > kMaxLayers)
        return false;
    if (out.format != kDtBakFormatRgba8Unorm)
        return false;
    const uint32_t max_mips = max_mip_levels_for(out.width, out.height);
    if (out.mip_levels == 0u || out.mip_levels > max_mips)
        return false;

    uint64_t one_layer = 0u;
    for (uint32_t mip = 0; mip < out.mip_levels; ++mip) {
        uint32_t mw = out.width >> mip;
        uint32_t mh = out.height >> mip;
        if (mw == 0u) mw = 1u;
        if (mh == 0u) mh = 1u;
        one_layer += static_cast<uint64_t>(mw) * static_cast<uint64_t>(mh) * 4ull;
    }
    if (one_layer == 0u || one_layer > (256ull * 1024ull * 1024ull))
        return false;
    const uint64_t total = one_layer * static_cast<uint64_t>(out.layers);
    if (total > (1024ull * 1024ull * 1024ull))
        return false;

    out_layer_bytes = static_cast<uint32_t>(one_layer);
    out_total_payload_bytes = total;
    return true;
}

void reset_catalog(DtUvCatalog& cat) {
    zero_bytes(&cat, sizeof(cat));
}

bool catalog_add(DtUvCatalog& cat, const DtUvHeader& hdr, const char* file_path) {
    if (!file_path || file_path[0] == '\0')
        return false;
    for (uint32_t i = 0; i < cat.count; ++i) {
        const auto& e = cat.entries[i];
        if (e.layer_id == hdr.layer_id && e.mesh_vb_bytes == hdr.mesh_vb_bytes
            && e.head_fnv64 == hdr.head_fnv64) {
            return false; // Duplicate signature already registered
        }
    }
    if (cat.count >= kMaxDtUvCatalog)
        return false;
    auto& dst = cat.entries[cat.count++];
    dst.layer_id = hdr.layer_id;
    dst.vertex_count = hdr.vertex_count;
    dst.mesh_vb_bytes = hdr.mesh_vb_bytes;
    dst.head_fnv64 = hdr.head_fnv64;
    str_copy(dst.file_path, sizeof(dst.file_path), file_path);
    return true;
}

const DtUvCatalogEntry* catalog_match_vb(const DtUvCatalog& cat, const uint8_t* src_ptr, size_t byte_size) {
    if (!src_ptr || byte_size < kVertexStrideBytes || (byte_size % kVertexStrideBytes) != 0u)
        return nullptr;
    if (byte_size > 0xFFFFFFFFull)
        return nullptr;
    // Optimized vehicle meshes encode layer_id (< 32) in vertex[0].color.a (byte 27).
    // Stock unoptimized meshes carry 0xFF here, fast-rejecting non-vehicle uploads in O(1).
    const uint32_t layer_id = static_cast<uint32_t>(src_ptr[27u]);
    if (layer_id >= kMaxLayers)
        return nullptr;
    const uint32_t vb_bytes = static_cast<uint32_t>(byte_size);
    const uint64_t head_hash = hash_vb_head(src_ptr, byte_size);
    for (uint32_t i = 0; i < cat.count; ++i) {
        const auto& e = cat.entries[i];
        if (e.layer_id == layer_id && e.mesh_vb_bytes == vb_bytes && e.head_fnv64 == head_hash)
            return &e;
    }
    return nullptr;
}

bool extract_machine_asset_name(const char* stock_path, char* out_name, size_t out_cap) {
    if (!stock_path || !out_name || out_cap == 0)
        return false;
    out_name[0] = '\0';
    const size_t len = str_len(stock_path);
    if (len < 6u)
        return false;

    const bool is_mesh = ends_with_ci(stock_path, len, ".mesh", 5u);
    const bool is_coarse = ends_with_ci(stock_path, len, ".coarse", 7u);
    if (!is_mesh && !is_coarse)
        return false;

    size_t last_sep = len;
    for (size_t i = len; i > 0; --i) {
        if (stock_path[i - 1] == '/' || stock_path[i - 1] == '\\') {
            last_sep = i - 1;
            break;
        }
    }
    // Require explicit "machines/" parent folder so props/*.mesh and trees/*.mesh never match.
    if (last_sep == len || last_sep == 0)
        return false;
    size_t prev_sep = last_sep;
    for (size_t i = last_sep; i > 0; --i) {
        if (stock_path[i - 1] == '/' || stock_path[i - 1] == '\\') {
            prev_sep = i - 1;
            break;
        }
    }
    const size_t parent_start = (prev_sep == last_sep) ? 0u : (prev_sep + 1u);
    const size_t parent_len = last_sep - parent_start;
    if (parent_len != 8u)
        return false;
    char parent[16];
    str_copy_n(parent, sizeof(parent), stock_path + parent_start, parent_len);
    if (!str_eq_ci(parent, "machines"))
        return false;

    const size_t name_start = last_sep + 1u;
    const size_t name_len = len - name_start;
    if (name_len == 0 || name_len + 1u > out_cap)
        return false;
    str_copy_n(out_name, out_cap, stock_path + name_start, name_len);
    if (!is_safe_id(out_name)) {
        out_name[0] = '\0';
        return false;
    }
    return true;
}

bool resolve_machine_asset_override(const char* mod_dir, const char* stock_path,
                                    char* out_path, size_t out_cap,
                                    FileExistsFn file_exists, void* ctx) {
    if (!mod_dir || mod_dir[0] == '\0' || !stock_path || !out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    char fname[kMaxNameLen];
    if (!extract_machine_asset_name(stock_path, fname, sizeof(fname)))
        return false;

    char rel[kMaxNameLen + 32u];
    str_copy(rel, sizeof(rel), "assets\\machines\\");
    if (str_append(rel, sizeof(rel), fname)
        && append_joined_path(mod_dir, rel, out_path, out_cap)
        && file_exists(out_path, ctx)) {
        return true;
    }

    str_copy(rel, sizeof(rel), "machines\\");
    if (str_append(rel, sizeof(rel), fname)
        && append_joined_path(mod_dir, rel, out_path, out_cap)
        && file_exists(out_path, ctx)) {
        return true;
    }

    out_path[0] = '\0';
    return false;
}

bool resolve_baked_atlas_path(const char* mod_dir, const char* game_dir,
                              char* out_path, size_t out_cap,
                              FileExistsFn file_exists, void* ctx) {
    if (!out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    if (mod_dir && mod_dir[0] != '\0') {
        if (append_joined_path(mod_dir, "assets\\vehicles_baked.dtbak", out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
        if (append_joined_path(mod_dir, "vehicles_baked.dtbak", out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
    }
    if (game_dir && game_dir[0] != '\0') {
        if (append_joined_path(game_dir, "vehicles_baked.dtbak", out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
    }
    out_path[0] = '\0';
    return false;
}

bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap) {
    if (!stock_path || !out_stem || out_cap == 0)
        return false;
    out_stem[0] = '\0';
    const size_t len = str_len(stock_path);
    if (len < 6u || !ends_with_ci(stock_path, len, ".dxil", 5u))
        return false;
    size_t sep = len;
    for (size_t i = len; i > 0; --i) {
        if (stock_path[i - 1] == '/' || stock_path[i - 1] == '\\') {
            sep = i - 1;
            break;
        }
    }
    const size_t start = (sep == len) ? 0u : sep + 1u;
    const size_t stem_len = (len - 5u) - start;
    if (stem_len == 0u || stem_len + 1u > out_cap)
        return false;
    str_copy_n(out_stem, out_cap, stock_path + start, stem_len);
    if (!is_safe_id(out_stem)) {
        out_stem[0] = '\0';
        return false;
    }
    return true;
}

bool is_vehicle_shader_stem(const char* stem) {
    if (!stem || stem[0] == '\0')
        return false;
    return str_eq_ci(stem, "mesh_vs")
        || str_eq_ci(stem, "part_vs")
        || str_eq_ci(stem, "skin_vs")
        || str_eq_ci(stem, "tube_vs")
        || str_eq_ci(stem, "mesh_fs")
        || str_eq_ci(stem, "mesh_fade_fs")
        || str_eq_ci(stem, "mesh_paint_fs")
        || str_eq_ci(stem, "mesh_paint_fade_fs")
        || str_eq_ci(stem, "part_fs")
        || str_eq_ci(stem, "part_fade_fs");
}

bool resolve_standalone_shader_override(const char* mod_dir, const char* stock_path,
                                        char* out_path, size_t out_cap,
                                        FileExistsFn file_exists, void* ctx) {
    if (!mod_dir || mod_dir[0] == '\0' || !stock_path || !out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    char stem[kMaxNameLen];
    if (!extract_shader_stem(stock_path, stem, sizeof(stem)) || !is_vehicle_shader_stem(stem))
        return false;
    char rel[kMaxNameLen + 24u];
    str_copy(rel, sizeof(rel), "shaders\\");
    if (!str_append(rel, sizeof(rel), stem) || !str_append(rel, sizeof(rel), ".dxil"))
        return false;
    if (append_joined_path(mod_dir, rel, out_path, out_cap) && file_exists(out_path, ctx))
        return true;
    out_path[0] = '\0';
    return false;
}

bool detect_vs_companion_layout(const uint8_t* dxbc, size_t size, VsCompanionLayout& out) {
    out = {0u, 0u, 0u};
    if (!dxbc || size < 32u)
        return false;
    if (read_u32_le(dxbc) != 0x43425844u) // "DXBC"
        return false;
    const uint32_t part_count = read_u32_le(dxbc + 28u);
    if (part_count == 0u || part_count > 64u)
        return false;
    if (32u + static_cast<size_t>(part_count) * 4u > size)
        return false;

    for (uint32_t i = 0; i < part_count; ++i) {
        const uint32_t part_off = read_u32_le(dxbc + 32u + static_cast<size_t>(i) * 4u);
        if (part_off > size || size - part_off < 8u)
            return false;
        const uint32_t fcc = read_u32_le(dxbc + part_off);
        const uint32_t psize = read_u32_le(dxbc + part_off + 4u);
        if (psize > size - (part_off + 8u))
            return false;
        const bool is_isg1 = (fcc == 0x31475349u); // "ISG1"
        const bool is_isgn = (fcc == 0x4E475349u); // "ISGN"
        if (!is_isg1 && !is_isgn)
            continue;

        const uint8_t* base = dxbc + part_off + 8u;
        if (psize < 8u)
            return false;
        const uint32_t elem_count = read_u32_le(base + 0u);
        if (elem_count == 0u || elem_count > 64u)
            return false;
        const size_t stride = is_isg1 ? 32u : 24u;
        if (8u + static_cast<size_t>(elem_count) * stride > psize)
            return false;

        uint32_t texcoord_mask = 0u;
        uint32_t tc_comp_type[8]{};
        bool has_instance_id = false;
        for (uint32_t e = 0; e < elem_count; ++e) {
            const uint8_t* elem = base + 8u + static_cast<size_t>(e) * stride;
            const uint32_t name_off = read_u32_le(elem + (is_isg1 ? 4u : 0u));
            const uint32_t sem_idx = read_u32_le(elem + (is_isg1 ? 8u : 4u));
            const uint32_t sys_val = read_u32_le(elem + (is_isg1 ? 12u : 8u));
            const uint32_t comp_type = read_u32_le(elem + (is_isg1 ? 16u : 12u));
            if (name_off >= psize)
                return false;
            const uint8_t* sptr = base + name_off;
            const size_t smax = psize - name_off;
            if (sys_val == 8u || cstr_eq_ci_bounded(sptr, smax, "SV_InstanceID")) {
                has_instance_id = true;
            } else if (cstr_eq_ci_bounded(sptr, smax, "TEXCOORD") && sem_idx < 32u) {
                texcoord_mask |= (1u << sem_idx);
                if (sem_idx < 8u)
                    tc_comp_type[sem_idx] = comp_type;
            }
        }

        // Patched part_vs: TEXCOORD 0..5 + SV_InstanceID, with float UV (TEXCOORD4) & tangent (TEXCOORD5).
        if (has_instance_id && texcoord_mask == 0x3Fu
            && tc_comp_type[4] == 3u && tc_comp_type[5] == 3u) {
            out = {2u, 4u, 5u};
            return true;
        }
        // Patched mesh_vs: TEXCOORD 0..4 without SV_InstanceID, with float UV (TEXCOORD3) & tangent (TEXCOORD4).
        // Checking comp_type[3] == 3 (FLOAT32) cleanly excludes stock skin_vs / skin_shadow_vs (UINT32 joints).
        if (!has_instance_id && texcoord_mask == 0x1Fu
            && tc_comp_type[3] == 3u && tc_comp_type[4] == 3u) {
            out = {1u, 3u, 4u};
            return true;
        }
        return false;
    }
    return false;
}

bool parse_dxil_space2_samplers(const uint8_t* dxbc, size_t size, uint32_t& out_samplers) {
    out_samplers = 0u;
    if (!dxbc || size < 32u)
        return false;
    if (read_u32_le(dxbc) != 0x43425844u) // "DXBC"
        return false;
    const uint32_t part_count = read_u32_le(dxbc + 28u);
    if (part_count == 0u || part_count > 64u)
        return false;
    if (32u + static_cast<size_t>(part_count) * 4u > size)
        return false;

    for (uint32_t i = 0; i < part_count; ++i) {
        const uint32_t part_off = read_u32_le(dxbc + 32u + static_cast<size_t>(i) * 4u);
        if (part_off > size || size - part_off < 8u)
            return false;
        const uint32_t fcc = read_u32_le(dxbc + part_off);
        const uint32_t psize = read_u32_le(dxbc + part_off + 4u);
        if (psize > size - (part_off + 8u))
            return false;
        if (fcc != 0x30565350u) // "PSV0"
            continue;

        const uint8_t* psv = dxbc + part_off + 8u;
        if (psize < 12u)
            return false;
        const uint32_t info_size = read_u32_le(psv);
        if (info_size > psize || psize - info_size < 12u)
            return false;
        const uint32_t res_count = read_u32_le(psv + 4u + info_size);
        const uint32_t res_entry_size = read_u32_le(psv + 8u + info_size);
        if (res_count == 0u)
            return true;
        if (res_entry_size < 16u || res_entry_size > 256u || res_count > 256u)
            return false;
        const size_t table_off = 12u + static_cast<size_t>(info_size);
        if (static_cast<size_t>(res_count) * static_cast<size_t>(res_entry_size) > psize - table_off)
            return false;

        uint32_t sampler_count = 0u;
        for (uint32_t r = 0; r < res_count; ++r) {
            const uint8_t* entry = psv + table_off + static_cast<size_t>(r) * res_entry_size;
            const uint32_t rtype = read_u32_le(entry + 0u);
            const uint32_t space = read_u32_le(entry + 4u);
            const uint32_t lo = read_u32_le(entry + 8u);
            const uint32_t hi = read_u32_le(entry + 12u);
            if (rtype == 1u && space == 2u && hi >= lo && hi < 64u) {
                const uint32_t end_slot = hi + 1u;
                if (end_slot > sampler_count)
                    sampler_count = end_slot;
            }
        }
        out_samplers = sampler_count;
        return true;
    }
    return false;
}

bool extend_vertex_input_state(const SdlVertexBufferDesc* src_vbs, uint32_t src_vb_count,
                               const SdlVertexAttribute* src_attrs, uint32_t src_attr_count,
                               const VsCompanionLayout& layout,
                               SdlVertexBufferDesc (&dst_vbs)[kMaxPipelineVbs], uint32_t& dst_vb_count,
                               SdlVertexAttribute (&dst_attrs)[kMaxPipelineAttrs], uint32_t& dst_attr_count) {
    dst_vb_count = 0u;
    dst_attr_count = 0u;
    if (layout.companion_slot == 0u)
        return false;
    if (src_vb_count > kMaxPipelineVbs - 1u || src_attr_count > kMaxPipelineAttrs - 2u)
        return false;
    if ((src_vb_count > 0u && !src_vbs) || (src_attr_count > 0u && !src_attrs))
        return false;

    for (uint32_t i = 0; i < src_vb_count; ++i) {
        if (src_vbs[i].slot == layout.companion_slot)
            return false;
        dst_vbs[i] = src_vbs[i];
    }
    for (uint32_t i = 0; i < src_attr_count; ++i) {
        if (src_attrs[i].location == layout.uv_location || src_attrs[i].location == layout.tan_location)
            return false;
        dst_attrs[i] = src_attrs[i];
    }

    dst_vbs[src_vb_count] = {
        layout.companion_slot,
        kUvStrideBytes,
        kSdlVertexInputRateVertex,
        0u,
    };
    dst_vb_count = src_vb_count + 1u;

    dst_attrs[src_attr_count] = {
        layout.uv_location,
        layout.companion_slot,
        kSdlVertexFmtUshort2Norm,
        0u,
    };
    dst_attrs[src_attr_count + 1u] = {
        layout.tan_location,
        layout.companion_slot,
        kSdlVertexFmtByte4Norm,
        4u,
    };
    dst_attr_count = src_attr_count + 2u;
    return true;
}

bool parse_bool_env(const char* value, size_t len, bool& out_enabled) {
    if (!value || len == 0)
        return false;
    const Slice tok = trim_slice(value, len);
    if (tok.len == 0 || tok.len >= 16u)
        return false;
    char buf[16];
    str_copy_n(buf, sizeof(buf), tok.data, tok.len);
    if (str_eq_ci(buf, "1") || str_eq_ci(buf, "on") || str_eq_ci(buf, "true") || str_eq_ci(buf, "yes")) {
        out_enabled = true;
        return true;
    }
    if (str_eq_ci(buf, "0") || str_eq_ci(buf, "off") || str_eq_ci(buf, "false") || str_eq_ci(buf, "no")) {
        out_enabled = false;
        return true;
    }
    return false;
}

bool parse_vehicle_opt_config(const char* text, size_t len, bool& out_enabled) {
    if (!text || len == 0)
        return false;
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n' && text[eol] != '\r')
            ++eol;
        const Slice line = strip_comment(text + pos, eol - pos);
        pos = eol;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r'))
            ++pos;
        if (line.len == 0)
            continue;
        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1u, line.len - eq - 1u);
        char kbuf[32];
        if (key.len == 0 || key.len >= sizeof(kbuf))
            continue;
        str_copy_n(kbuf, sizeof(kbuf), key.data, key.len);
        if (str_eq_ci(kbuf, "enabled") || str_eq_ci(kbuf, "vehicle_optimization")) {
            bool parsed = true;
            if (parse_bool_env(val.data, val.len, parsed)) {
                out_enabled = parsed;
                return true;
            }
        }
    }
    return false;
}

size_t serialize_vehicle_opt_config(bool enabled, char* out, size_t cap) {
    constexpr char kOn[] = "# Dirt Town Stock Vehicle Optimization\nenabled = true\n";
    constexpr char kOff[] = "# Dirt Town Stock Vehicle Optimization\nenabled = false\n";
    const char* src = enabled ? kOn : kOff;
    const size_t len = enabled ? (sizeof(kOn) - 1u) : (sizeof(kOff) - 1u);
    if (!out || cap < len + 1u)
        return 0;
    for (size_t i = 0; i < len; ++i)
        out[i] = src[i];
    out[len] = '\0';
    return len;
}

void PassBindTracker::clear() {
    clock = 0u;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        slots[i] = {nullptr, 0u, nullptr, 0u, 0u};
    }
}

PassBindState* PassBindTracker::touch_pass(void* pass) {
    if (!pass)
        return nullptr;
    ++clock;
    uint32_t victim = 0u;
    uint32_t oldest = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        if (slots[i].pass == pass) {
            slots[i].age = clock;
            return &slots[i];
        }
        if (slots[i].pass == nullptr) {
            victim = i;
            oldest = 0u;
        } else if (oldest != 0u && slots[i].age < oldest) {
            oldest = slots[i].age;
            victim = i;
        }
    }
    slots[victim] = {pass, 0u, nullptr, 0u, clock};
    return &slots[victim];
}

void PassBindTracker::on_begin_render_pass(void* pass) {
    if (!pass)
        return;
    PassBindState* st = touch_pass(pass);
    if (st) {
        st->companion_slot = 0u;
        st->slot0_vb = nullptr;
        st->slot0_offset = 0u;
    }
}

void PassBindTracker::on_release_buffer(void* vb) {
    if (!vb)
        return;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        if (slots[i].slot0_vb == vb) {
            slots[i].slot0_vb = nullptr;
            slots[i].slot0_offset = 0u;
        }
    }
}

CompanionBindDecision PassBindTracker::on_bind_pipeline(
    void* pass, uint32_t companion_slot,
    const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
    void* dummy_uv_vb, bool enabled) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return {false, 0u, nullptr, 0u};
    st->companion_slot = companion_slot;
    if (companion_slot == 0u)
        return {false, 0u, nullptr, 0u};
    return resolve_companion_binding(companion_slot, st->slot0_vb, st->slot0_offset,
                                     mesh_uv_map, dummy_uv_vb, enabled);
}

CompanionBindDecision PassBindTracker::on_bind_slot0_vb(
    void* pass, void* slot0_vb, uint32_t slot0_offset,
    const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
    void* dummy_uv_vb, bool enabled) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return {false, 0u, nullptr, 0u};
    st->slot0_vb = slot0_vb;
    st->slot0_offset = slot0_offset;
    if (st->companion_slot == 0u)
        return {false, 0u, nullptr, 0u};
    return resolve_companion_binding(st->companion_slot, st->slot0_vb, st->slot0_offset,
                                     mesh_uv_map, dummy_uv_vb, enabled);
}

} // namespace dt_vopt
