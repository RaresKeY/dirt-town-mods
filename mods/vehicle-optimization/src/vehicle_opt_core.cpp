#include "vehicle_opt_core.h"

namespace dt_vopt {

namespace {

inline char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool is_sep(char c) {
    return c == '/' || c == '\\';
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

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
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

Slice strip_quotes(Slice s) {
    if (s.len >= 2u && ((s.data[0] == '"' && s.data[s.len - 1u] == '"')
                        || (s.data[0] == '\'' && s.data[s.len - 1u] == '\''))) {
        return {s.data + 1u, s.len - 2u};
    }
    return s;
}

Slice strip_comment(const char* data, size_t len) {
    bool in_quote = false;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '"')
            in_quote = !in_quote;
        else if (data[i] == '#' && !in_quote)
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
    if (len > 0 && !is_sep(out_path[len - 1])) {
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

constexpr LodTableValues kStockDefaultLodValues = {
    {4.0f, 6.0f, 8.0f, 12.0f},
    {80.0f, 120.0f, 160.0f, 240.0f},
    {2, 2, 2, 1},
};

constexpr LodTableValues kAutoTierTables[4] = {
    // Tier 0 (<= 4 vehicles, solo / light play): match stock far distances & Ultra shadow LOD1!
    {{6.0f, 8.0f, 10.0f, 14.0f}, {80.0f, 120.0f, 160.0f, 240.0f}, {2, 2, 2, 1}},
    // Tier 1 (5..10 vehicles): medium co-op
    {{4.5f, 6.0f, 7.5f, 10.0f}, {45.0f, 65.0f, 95.0f, 130.0f}, {2, 2, 2, 2}},
    // Tier 2 (11..16 vehicles): 16-player active site
    {{4.0f, 4.5f, 5.5f, 6.5f}, {24.0f, 32.0f, 42.0f, 52.0f}, {2, 2, 2, 2}},
    // Tier 3 (17+ vehicles): mega-fleet
    {{3.5f, 4.0f, 4.5f, 5.0f}, {16.0f, 20.0f, 24.0f, 28.0f}, {2, 2, 2, 2}},
};

constexpr LodTableValues kBalancedLodTable = {
    {4.5f, 6.0f, 8.0f, 10.0f},
    {38.0f, 50.0f, 65.0f, 80.0f},
    {2, 2, 2, 2},
};

constexpr LodTableValues kPerformanceLodTable = {
    {3.5f, 4.0f, 4.5f, 5.0f},
    {16.0f, 22.0f, 26.0f, 30.0f},
    {2, 2, 2, 2},
};

constexpr LodTableValues kForceStockLod0Table = {
    {kStockForceLod0NearM, kStockForceLod0NearM, kStockForceLod0NearM, kStockForceLod0NearM},
    {kStockForceLod0FarM, kStockForceLod0FarM, kStockForceLod0FarM, kStockForceLod0FarM},
    {0, 0, 0, 0},
};

CompanionBindDecision resolve_companion_binding(uint32_t companion_slot, void* slot0_vb, uint32_t slot0_offset,
                                                const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
                                                void* dummy_uv_vb, bool enabled) {
    CompanionBindDecision d{false, 0u, nullptr, 0u, {false, nullptr, 0u}};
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

bool str_append_tenths(char* dst, size_t cap, float value) {
    if (!(value >= 0.0f) || value > 999999.0f)
        return str_append(dst, cap, "0");
    const uint32_t scaled = static_cast<uint32_t>(value * 10.0f + 0.5f);
    const uint32_t whole = scaled / 10u;
    const uint32_t frac = scaled % 10u;
    if (!str_append_uint(dst, cap, whole))
        return false;
    if (frac != 0u) {
        char dec[3] = {'.', static_cast<char>('0' + frac), '\0'};
        return str_append(dst, cap, dec);
    }
    return true;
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

bool utf8_to_utf16(const char* src, char16_t* dst, size_t dst_cap) {
    if (!dst || dst_cap == 0u)
        return false;
    dst[0] = 0;
    if (!src)
        return false;

    size_t out = 0u;
    const auto* p = reinterpret_cast<const uint8_t*>(src);
    while (*p != 0u) {
        uint32_t cp = 0u;
        const uint8_t b0 = *p;
        if (b0 < 0x80u) {
            cp = b0;
            ++p;
        } else if ((b0 & 0xE0u) == 0xC0u) {
            const uint8_t b1 = p[1];
            if ((b1 & 0xC0u) != 0x80u) {
                dst[0] = 0;
                return false;
            }
            cp = ((static_cast<uint32_t>(b0) & 0x1Fu) << 6u) | (static_cast<uint32_t>(b1) & 0x3Fu);
            if (cp < 0x80u) {
                dst[0] = 0;
                return false;
            }
            p += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            const uint8_t b1 = p[1];
            const uint8_t b2 = (b1 != 0u) ? p[2] : 0u;
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
                dst[0] = 0;
                return false;
            }
            cp = ((static_cast<uint32_t>(b0) & 0x0Fu) << 12u)
                | ((static_cast<uint32_t>(b1) & 0x3Fu) << 6u)
                | (static_cast<uint32_t>(b2) & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                dst[0] = 0;
                return false;
            }
            p += 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            const uint8_t b1 = p[1];
            const uint8_t b2 = (b1 != 0u) ? p[2] : 0u;
            const uint8_t b3 = (b2 != 0u) ? p[3] : 0u;
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
                dst[0] = 0;
                return false;
            }
            cp = ((static_cast<uint32_t>(b0) & 0x07u) << 18u)
                | ((static_cast<uint32_t>(b1) & 0x3Fu) << 12u)
                | ((static_cast<uint32_t>(b2) & 0x3Fu) << 6u)
                | (static_cast<uint32_t>(b3) & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) {
                dst[0] = 0;
                return false;
            }
            p += 4;
        } else {
            dst[0] = 0;
            return false;
        }

        if (cp <= 0xFFFFu) {
            if (out + 1u >= dst_cap) {
                dst[0] = 0;
                return false;
            }
            dst[out++] = static_cast<char16_t>(cp);
        } else {
            if (out + 2u >= dst_cap) {
                dst[0] = 0;
                return false;
            }
            const uint32_t v = cp - 0x10000u;
            dst[out++] = static_cast<char16_t>(0xD800u + (v >> 10u));
            dst[out++] = static_cast<char16_t>(0xDC00u + (v & 0x3FFu));
        }
    }
    dst[out] = 0;
    return true;
}

bool utf16_to_utf8(const char16_t* src, char* dst, size_t dst_cap) {
    if (!dst || dst_cap == 0u)
        return false;
    dst[0] = '\0';
    if (!src)
        return false;

    size_t out = 0u;
    size_t i = 0u;
    while (src[i] != 0) {
        uint32_t cp = src[i++];
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            const uint32_t lo = src[i];
            if (lo < 0xDC00u || lo > 0xDFFFu) {
                dst[0] = '\0';
                return false;
            }
            ++i;
            cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
            dst[0] = '\0';
            return false;
        }

        if (cp < 0x80u) {
            if (out + 1u >= dst_cap) {
                dst[0] = '\0';
                return false;
            }
            dst[out++] = static_cast<char>(cp);
        } else if (cp < 0x800u) {
            if (out + 2u >= dst_cap) {
                dst[0] = '\0';
                return false;
            }
            dst[out++] = static_cast<char>(0xC0u | (cp >> 6u));
            dst[out++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            if (out + 3u >= dst_cap) {
                dst[0] = '\0';
                return false;
            }
            dst[out++] = static_cast<char>(0xE0u | (cp >> 12u));
            dst[out++] = static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu));
            dst[out++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else {
            if (out + 4u >= dst_cap) {
                dst[0] = '\0';
                return false;
            }
            dst[out++] = static_cast<char>(0xF0u | (cp >> 18u));
            dst[out++] = static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu));
            dst[out++] = static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu));
            dst[out++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    dst[out] = '\0';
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

    if (out.magic != kDtUvMagic || out.version < kDtUvVersion || out.version > kDtUvVersionMax)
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

    if (out.magic != kDtBakMagic)
        return false;
    const bool is_v1 = (out.version == kDtBakVersionRgba8 && out.format == kDtBakFormatRgba8Unorm);
    const bool is_v2 = (out.version == kDtBakVersionBc7 && out.format == kDtBakFormatBc7Unorm);
    if (!is_v1 && !is_v2)
        return false;
    if (out.width == 0u || out.width > 4096u || out.height == 0u || out.height > 4096u)
        return false;
    if (is_v2 && ((out.width & 3u) != 0u || (out.height & 3u) != 0u))
        return false;
    if (out.layers == 0u || out.layers > kMaxLayers)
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
        one_layer += dtbak_mip_bytes(mw, mh, is_v2);
    }
    if (one_layer == 0u || one_layer > (256ull * 1024ull * 1024ull))
        return false;
    const uint64_t total = one_layer * static_cast<uint64_t>(out.layers);
    if (total > (2048ull * 1024ull * 1024ull))
        return false;

    out_layer_bytes = static_cast<uint32_t>(one_layer);
    out_total_payload_bytes = total;
    return true;
}

void reset_catalog(DtUvCatalog& cat) {
    zero_bytes(&cat, sizeof(cat));
}

bool catalog_has_path(const DtUvCatalog& cat, const char* file_path) {
    if (!file_path || file_path[0] == '\0')
        return false;
    for (uint32_t i = 0; i < cat.count; ++i) {
        if (str_eq_ci(cat.entries[i].file_path, file_path))
            return true;
    }
    return false;
}

bool catalog_add(DtUvCatalog& cat, const DtUvHeader& hdr, const char* file_path) {
    if (!file_path || file_path[0] == '\0')
        return false;
    for (uint32_t i = 0; i < cat.count; ++i) {
        const auto& e = cat.entries[i];
        if (e.mesh_vb_bytes == hdr.mesh_vb_bytes && e.head_fnv64 == hdr.head_fnv64) {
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
    if (cat.count == 0u || !src_ptr || byte_size < kVertexStrideBytes || (byte_size % kVertexStrideBytes) != 0u)
        return nullptr;
    if (byte_size > 0xFFFFFFFFull)
        return nullptr;
    // Match by exact (mesh_vb_bytes, head_fnv64) without pre-rejecting vertex[0].color.a:
    // concatenated multi-LOD meshes start with pristine Stock LOD0 (color.a == 0xFF) followed
    // by baked LOD1/LOD2 (color.a == layer_id), while legacy v1 meshes start with layer_id.
    // Checking mesh_vb_bytes first avoids hashing non-matching prop/terrain VBs.
    const uint32_t vb_bytes = static_cast<uint32_t>(byte_size);
    bool hashed = false;
    uint64_t head_hash = 0ull;
    for (uint32_t i = 0; i < cat.count; ++i) {
        const auto& e = cat.entries[i];
        if (e.mesh_vb_bytes != vb_bytes)
            continue;
        if (!hashed) {
            head_hash = hash_vb_head(src_ptr, byte_size);
            hashed = true;
        }
        if (e.head_fnv64 == head_hash)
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
        if (is_sep(stock_path[i - 1])) {
            last_sep = i - 1;
            break;
        }
    }
    // Require explicit "machines/" parent folder so props/*.mesh and trees/*.mesh never match.
    if (last_sep == len || last_sep == 0)
        return false;
    size_t prev_sep = last_sep;
    for (size_t i = last_sep; i > 0; --i) {
        if (is_sep(stock_path[i - 1])) {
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

bool derive_sibling_dtuv_path(const char* mesh_path, char* out_dtuv_path, size_t out_cap) {
    if (!mesh_path || !out_dtuv_path || out_cap == 0u)
        return false;
    out_dtuv_path[0] = '\0';
    const size_t len = str_len(mesh_path);
    if (len < 6u || !ends_with_ci(mesh_path, len, ".mesh", 5u))
        return false;
    const size_t stem_len = len - 5u;
    if (stem_len + 6u > out_cap)
        return false;
    str_copy_n(out_dtuv_path, out_cap, mesh_path, stem_len);
    if (!str_append(out_dtuv_path, out_cap, ".dtuv")) {
        out_dtuv_path[0] = '\0';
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

namespace {

bool contains_mod_subdir_path(const char* path, const char* needle, size_t needle_len) {
    if (!path)
        return false;
    const size_t len = str_len(path);
    if (len < needle_len)
        return false;
    for (size_t i = 0; i + needle_len <= len; ++i) {
        if (i > 0u && !is_sep(path[i - 1u]))
            continue;
        bool matched = true;
        for (size_t j = 0; j < needle_len; ++j) {
            const char c = path[i + j];
            const char n = needle[j];
            if (n == '/') {
                if (!is_sep(c)) {
                    matched = false;
                    break;
                }
            } else if (to_lower(c) != n) {
                matched = false;
                break;
            }
        }
        if (matched)
            return true;
    }
    return false;
}

} // namespace

bool is_materials_shader_path(const char* path) {
    constexpr char kMods[] = "mods/materials/";
    constexpr char kDtMods[] = "dt_mods/materials/";
    return contains_mod_subdir_path(path, kMods, sizeof(kMods) - 1u)
        || contains_mod_subdir_path(path, kDtMods, sizeof(kDtMods) - 1u);
}

bool is_heavy_shaders_path(const char* path) {
    constexpr char kMods[] = "mods/heavy-shaders/";
    constexpr char kDtMods[] = "dt_mods/heavy-shaders/";
    return contains_mod_subdir_path(path, kMods, sizeof(kMods) - 1u)
        || contains_mod_subdir_path(path, kDtMods, sizeof(kDtMods) - 1u);
}

bool is_visual_overhaul_path(const char* path) {
    constexpr char kMods[] = "mods/visual-overhaul/";
    constexpr char kDtMods[] = "dt_mods/visual-overhaul/";
    return contains_mod_subdir_path(path, kMods, sizeof(kMods) - 1u)
        || contains_mod_subdir_path(path, kDtMods, sizeof(kDtMods) - 1u);
}

bool is_other_mod_shader_path(const char* path) {
    constexpr char kVoptMods[] = "mods/vehicle-optimization/";
    constexpr char kVoptDtMods[] = "dt_mods/vehicle-optimization/";
    if (contains_mod_subdir_path(path, kVoptMods, sizeof(kVoptMods) - 1u)
        || contains_mod_subdir_path(path, kVoptDtMods, sizeof(kVoptDtMods) - 1u))
        return false;
    constexpr char kMods[] = "mods/";
    constexpr char kDtMods[] = "dt_mods/";
    return contains_mod_subdir_path(path, kMods, sizeof(kMods) - 1u)
        || contains_mod_subdir_path(path, kDtMods, sizeof(kDtMods) - 1u);
}

bool is_external_shader_mod_path(const char* path) {
    return is_materials_shader_path(path)
        || is_heavy_shaders_path(path)
        || is_visual_overhaul_path(path)
        || is_other_mod_shader_path(path);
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
        if (is_sep(stock_path[i - 1])) {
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
    // Never clobber materials.dll or heavy-shaders (+3 combined shaders) regardless of priority order.
    if (is_external_shader_mod_path(stock_path))
        return false;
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
        uint32_t tc_comp_type[12]{};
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
                if (sem_idx < 12u)
                    tc_comp_type[sem_idx] = comp_type;
            }
        }

        // Patched part_vs: SV_InstanceID + FLOAT32 UV (TEXCOORD4) & tangent (TEXCOORD5).
        // Supports both standard 6-input part_vs (TEXCOORD0..5, mask 0x3F) and heavy-shaders
        // combined 8-input part_vs (TEXCOORD0..7, mask 0xFF with FLOAT32 TEXCOORD6 & TEXCOORD7).
        if (has_instance_id && tc_comp_type[4] == 3u && tc_comp_type[5] == 3u) {
            const bool standard_part = (texcoord_mask == 0x3Fu);
            const bool heavy_part = (texcoord_mask == 0xFFu
                                     && tc_comp_type[6] == 3u && tc_comp_type[7] == 3u);
            if (standard_part || heavy_part) {
                out = {2u, 4u, 5u};
                return true;
            }
        }
        // Patched mesh_vs: no SV_InstanceID + FLOAT32 UV (TEXCOORD3) & tangent (TEXCOORD4).
        // Supports both standard 5-input mesh_vs (TEXCOORD0..4, mask 0x1F) and heavy-shaders
        // combined 7-input mesh_vs (TEXCOORD0..6, mask 0x7F with FLOAT32 TEXCOORD5 & TEXCOORD6).
        // Checking comp_type[3] == 3 (FLOAT32) cleanly excludes stock skin_vs / skin_shadow_vs (UINT32 joints).
        if (!has_instance_id && tc_comp_type[3] == 3u && tc_comp_type[4] == 3u) {
            const bool standard_mesh = (texcoord_mask == 0x1Fu);
            const bool heavy_mesh = (texcoord_mask == 0x7Fu
                                     && tc_comp_type[5] == 3u && tc_comp_type[6] == 3u);
            if (standard_mesh || heavy_mesh) {
                out = {1u, 3u, 4u};
                return true;
            }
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

uint32_t count_active_vehicles_in_draws(const uint8_t* draws_begin, const uint8_t* draws_end) {
    if (!draws_begin || !draws_end || draws_end <= draws_begin)
        return 0u;
    const uintptr_t b = reinterpret_cast<uintptr_t>(draws_begin);
    const uintptr_t e = reinterpret_cast<uintptr_t>(draws_end);
    const uintptr_t diff = e - b;
    if ((diff % kDrawRecStride) != 0u)
        return 0u;

    size_t count = static_cast<size_t>(diff / kDrawRecStride);
    if (count > kMaxDrawRecordsScan)
        count = kMaxDrawRecordsScan;

    // 512 B stack bitset covers 4,096 group IDs (well within -Wframe-larger-than=3072).
    uint64_t seen[64];
    zero_bytes(seen, sizeof(seen));
    uint32_t unique_groups = 0u;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* rec = draws_begin + i * kDrawRecStride;
        if (read_u32_le(rec + kDrawRecTypeOff) != kDrawTypeMesh)
            continue;
        const uint16_t gid = read_u16_le(rec + kDrawRecGroupIdOff);
        if (gid == 0u)
            continue;
        const uint32_t idx = static_cast<uint32_t>(gid) & 4095u;
        const uint64_t bit = 1ull << (idx & 63u);
        if ((seen[idx >> 6u] & bit) == 0ull) {
            seen[idx >> 6u] |= bit;
            ++unique_groups;
        }
    }
    return unique_groups;
}

bool should_advance_lod_sample(uint32_t site_index, uint8_t is_shadow_arg, uint8_t is_mirror_pass) {
    if (is_mirror_pass != 0u)
        return false;
    // Advance once per main frame: either site 1 or any non-shadow, non-mirror MeshDraw pass.
    // Checking is_shadow_arg protects against upstream hooks that accidentally merge site 0 and site 1.
    return (site_index == 1u) || (is_shadow_arg == 0u);
}

bool should_force_mirror_lod0(bool enabled, DtVehicleLodMode mode, bool has_mod_meshes) {
    return has_mod_meshes && (!enabled || mode == DT_VOPT_LOD_STOCK);
}

uint8_t begin_mirror_lod0_guard(uint32_t* debug_flags, bool force_lod0) {
    if (!debug_flags || !force_lod0)
        return 0u;
    if ((*debug_flags & kRendererDebugForceLod0Bit) != 0u)
        return 0u;
    *debug_flags |= kRendererDebugForceLod0Bit;
    return 1u;
}

void end_mirror_lod0_guard(uint32_t* debug_flags, uint8_t guard_token) {
    if (!debug_flags || guard_token == 0u)
        return;
    *debug_flags &= ~kRendererDebugForceLod0Bit;
}

void AdaptiveLodController::reset() {
    stock_saved = 0u;
    has_sampled = 0u;
    current_tier = 0u;
    pending_tier = 0u;
    pending_frames = 0u;
    cooldown_frames = 0u;
    last_active_vehicles = 0u;
    last_quality_preset = 3u;
    stock_values = kStockDefaultLodValues;
    active_values = kAutoTierTables[0];
}

void AdaptiveLodController::capture_stock(const LodTableValues& stock) {
    if (stock_saved != 0u)
        return;
    bool valid = true;
    for (uint32_t i = 0; i < 4u; ++i) {
        if (!(stock.coarse_m[i] > 0.0f && stock.coarse_m[i] < 5000.0f)
            || !(stock.coarse_far_m[i] > 0.0f && stock.coarse_far_m[i] < 10000.0f)
            || stock.coarse_shadow[i] < 0 || stock.coarse_shadow[i] > 2) {
            valid = false;
            break;
        }
    }
    stock_values = valid ? stock : kStockDefaultLodValues;
    stock_saved = 1u;
}

uint32_t AdaptiveLodController::raw_tier_for_vehicles(uint32_t active_vehicles) {
    if (active_vehicles <= 4u)
        return 0u;
    if (active_vehicles <= 10u)
        return 1u;
    if (active_vehicles <= 16u)
        return 2u;
    return 3u;
}

uint32_t AdaptiveLodController::hysteresis_target_tier(uint32_t current, uint32_t active_vehicles) {
    const uint32_t raw = raw_tier_for_vehicles(active_vehicles);
    if (raw > current)
        return raw;
    if (raw == current)
        return current;
    // Downgrading requires crossing 2 vehicles below each tier's upgrade boundary
    // (deadbands: [3..4], [9..10], [15..16]) to eliminate oscillation when vehicles enter/leave.
    uint32_t down = current;
    if (down >= 3u && active_vehicles <= 14u)
        down = 2u;
    if (down >= 2u && active_vehicles <= 8u)
        down = 1u;
    if (down >= 1u && active_vehicles <= 2u)
        down = 0u;
    return down;
}

void AdaptiveLodController::fill_table_for_auto_tier(uint32_t tier, LodTableValues& out) {
    out = kAutoTierTables[tier <= 3u ? tier : 3u];
}

void AdaptiveLodController::fill_table_for_mode(DtVehicleLodMode mode, uint32_t auto_tier, LodTableValues& out) {
    switch (mode) {
        case DT_VOPT_LOD_BALANCED:
            out = kBalancedLodTable;
            break;
        case DT_VOPT_LOD_PERFORMANCE:
            out = kPerformanceLodTable;
            break;
        case DT_VOPT_LOD_STOCK:
            out = kStockDefaultLodValues;
            break;
        case DT_VOPT_LOD_AUTO:
        default:
            fill_table_for_auto_tier(auto_tier, out);
            break;
    }
}

void AdaptiveLodController::update(uint32_t active_vehicles, int32_t quality_preset,
                                   DtVehicleLodMode mode, bool enabled, bool has_mod_meshes,
                                   bool advance_frame, LodTableValues& out_values) {
    const uint32_t q = (quality_preset < 0) ? 0u : ((quality_preset > 3) ? 3u : static_cast<uint32_t>(quality_preset));
    last_quality_preset = q;
    last_active_vehicles = active_vehicles;

    if (has_sampled == 0u) {
        const uint32_t initial_tier = raw_tier_for_vehicles(active_vehicles);
        current_tier = static_cast<uint8_t>(initial_tier);
        pending_tier = static_cast<uint8_t>(initial_tier);
        pending_frames = 0u;
        cooldown_frames = 0u;
        has_sampled = 1u;
    } else if (advance_frame) {
        if (cooldown_frames > 0u)
            --cooldown_frames;
        const uint32_t desired = hysteresis_target_tier(current_tier, active_vehicles);
        if (desired == current_tier) {
            pending_tier = current_tier;
            pending_frames = 0u;
        } else {
            if (desired != pending_tier) {
                pending_tier = static_cast<uint8_t>(desired);
                pending_frames = 1u;
            } else if (pending_frames < kLodMinHoldFrames) {
                ++pending_frames;
            }
            if (pending_frames >= kLodMinHoldFrames && cooldown_frames == 0u) {
                current_tier = pending_tier;
                pending_frames = 0u;
                cooldown_frames = kLodMinHoldFrames;
            }
        }
    }

    if (!enabled || mode == DT_VOPT_LOD_STOCK) {
        // When concatenated multi-LOD mod meshes are already loaded in GPU memory, force
        // Stock LOD0 (color.a == 0xFF) instead of exposing unbaked coarse meshes.
        out_values = has_mod_meshes ? kForceStockLod0Table : stock_values;
    } else {
        fill_table_for_mode(mode, current_tier, out_values);
    }
    active_values = out_values;
}

DtVehicleOptLodDistances AdaptiveLodController::current_distances() const {
    const uint32_t q = (last_quality_preset <= 3u) ? last_quality_preset : 3u;
    return {
        active_values.coarse_m[q],
        active_values.coarse_far_m[q],
        active_values.coarse_shadow[q],
        static_cast<uint32_t>(current_tier),
    };
}

void default_vehicle_opt_config(VehicleOptConfig& out) {
    out.enabled = true;
    out.lod_mode = DT_VOPT_LOD_AUTO;
    out.baked_bevels = true;
}

bool parse_bool_env(const char* value, size_t len, bool& out_enabled) {
    if (!value || len == 0)
        return false;
    const Slice tok = strip_quotes(trim_slice(value, len));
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

bool parse_lod_mode_token(const char* value, size_t len, DtVehicleLodMode& out_mode) {
    if (!value || len == 0u)
        return false;
    const Slice tok = strip_quotes(trim_slice(value, len));
    if (tok.len == 0u || tok.len >= 24u)
        return false;
    char buf[24];
    str_copy_n(buf, sizeof(buf), tok.data, tok.len);
    if (str_eq_ci(buf, "auto") || str_eq_ci(buf, "0")) {
        out_mode = DT_VOPT_LOD_AUTO;
        return true;
    }
    if (str_eq_ci(buf, "balanced") || str_eq_ci(buf, "1")) {
        out_mode = DT_VOPT_LOD_BALANCED;
        return true;
    }
    if (str_eq_ci(buf, "performance") || str_eq_ci(buf, "2")) {
        out_mode = DT_VOPT_LOD_PERFORMANCE;
        return true;
    }
    if (str_eq_ci(buf, "stock") || str_eq_ci(buf, "off") || str_eq_ci(buf, "3")) {
        out_mode = DT_VOPT_LOD_STOCK;
        return true;
    }
    return false;
}

const char* lod_mode_token(DtVehicleLodMode mode) {
    switch (mode) {
        case DT_VOPT_LOD_BALANCED: return "balanced";
        case DT_VOPT_LOD_PERFORMANCE: return "performance";
        case DT_VOPT_LOD_STOCK: return "stock";
        case DT_VOPT_LOD_AUTO:
        default: return "auto";
    }
}

const char* lod_mode_label(DtVehicleLodMode mode) {
    switch (mode) {
        case DT_VOPT_LOD_BALANCED: return "Balanced";
        case DT_VOPT_LOD_PERFORMANCE: return "Performance (16p Max)";
        case DT_VOPT_LOD_STOCK: return "Stock (LOD0 Only)";
        case DT_VOPT_LOD_AUTO:
        default: return "Auto (16p Dynamic)";
    }
}

bool parse_vehicle_opt_config(const char* text, size_t len, VehicleOptConfig& out) {
    if (!text || len == 0)
        return false;
    bool parsed_any = false;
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
                out.enabled = parsed;
                parsed_any = true;
            }
        } else if (str_eq_ci(kbuf, "lod_mode")) {
            DtVehicleLodMode parsed = DT_VOPT_LOD_AUTO;
            if (parse_lod_mode_token(val.data, val.len, parsed)) {
                out.lod_mode = parsed;
                parsed_any = true;
            }
        } else if (str_eq_ci(kbuf, "baked_bevels")) {
            bool parsed = true;
            if (parse_bool_env(val.data, val.len, parsed)) {
                out.baked_bevels = parsed;
                parsed_any = true;
            }
        }
    }
    return parsed_any;
}

size_t serialize_vehicle_opt_config(const VehicleOptConfig& cfg, char* out, size_t cap) {
    if (!out || cap == 0u)
        return 0u;
    out[0] = '\0';
    if (!str_append(out, cap, "# Dirt Town Stock Vehicle Optimization\nenabled = ")
        || !str_append(out, cap, cfg.enabled ? "true" : "false")
        || !str_append(out, cap, "\nlod_mode = \"")
        || !str_append(out, cap, lod_mode_token(cfg.lod_mode))
        || !str_append(out, cap, "\"\nbaked_bevels = ")
        || !str_append(out, cap, cfg.baked_bevels ? "true" : "false")
        || !str_append(out, cap, "\n")) {
        out[0] = '\0';
        return 0u;
    }
    return str_len(out);
}

void format_lod_status_line(const DtVehicleOptStats& stats, char* out, size_t out_cap) {
    if (!out || out_cap == 0u)
        return;
    out[0] = '\0';
    str_append(out, out_cap, "Vehicles: ");
    str_append_uint(out, out_cap, stats.active_vehicles);
    str_append(out, out_cap, " | T");
    str_append_uint(out, out_cap, stats.adaptive_tier);
    if (stats.enabled == 0u || stats.lod_mode == DT_VOPT_LOD_STOCK) {
        str_append(out, out_cap, " | Stock LOD0 | ");
    } else {
        str_append(out, out_cap, " | L1: ");
        str_append_tenths(out, out_cap, stats.coarse_m);
        str_append(out, out_cap, "m L2: ");
        str_append_tenths(out, out_cap, stats.coarse_far_m);
        str_append(out, out_cap, "m | ");
    }
    if (stats.enabled != 0u && stats.baked_bevels != 0u && stats.atlas_format == kDtBakFormatBc7Unorm) {
        str_append(out, out_cap, "BC7");
    } else if (stats.enabled != 0u && stats.baked_bevels != 0u && stats.atlas_format == kDtBakFormatRgba8Unorm) {
        str_append(out, out_cap, "RGBA8");
    } else {
        str_append(out, out_cap, "Off");
    }
}

void PassBindTracker::clear() {
    clock = 0u;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        slots[i] = {nullptr, 0u, nullptr, 0u, nullptr, 0u, 0u, {0u, 0u, 0u}, 0u};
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
    slots[victim] = {pass, 0u, nullptr, 0u, nullptr, 0u, 0u, {0u, 0u, 0u}, clock};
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
        st->slot1_vb = nullptr;
        st->slot1_offset = 0u;
        st->slot1_clobbered_by_vopt = 0u;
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
        if (slots[i].slot1_vb == vb) {
            slots[i].slot1_vb = nullptr;
            slots[i].slot1_offset = 0u;
            slots[i].slot1_clobbered_by_vopt = 0u;
        }
    }
}

void PassBindTracker::on_bind_slot1_vb(void* pass, void* slot1_vb, uint32_t slot1_offset) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return;
    st->slot1_vb = slot1_vb;
    st->slot1_offset = slot1_offset;
    st->slot1_clobbered_by_vopt = 0u;
}

CompanionBindDecision PassBindTracker::on_bind_pipeline(
    void* pass, uint32_t companion_slot,
    const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
    void* dummy_uv_vb, bool enabled) {
    CompanionBindDecision dec{false, 0u, nullptr, 0u, {false, nullptr, 0u}};
    PassBindState* st = touch_pass(pass);
    if (!st)
        return dec;
    st->companion_slot = companion_slot;
    // Restore the game's slot-1 VB (e.g. part_vs mesh_prims) when leaving mesh_vs (slot 1)
    // so cached MeshDraw prim-buffer bindings are never corrupted across pipeline switches.
    if (companion_slot != 1u && st->slot1_clobbered_by_vopt != 0u) {
        if (st->slot1_vb != nullptr) {
            dec.restore_slot1 = {true, st->slot1_vb, st->slot1_offset};
        }
        st->slot1_clobbered_by_vopt = 0u;
    }
    if (companion_slot == 0u)
        return dec;
    const CompanionBindDecision comp = resolve_companion_binding(
        companion_slot, st->slot0_vb, st->slot0_offset, mesh_uv_map, dummy_uv_vb, enabled);
    dec.should_bind = comp.should_bind;
    dec.companion_slot = comp.companion_slot;
    dec.buffer = comp.buffer;
    dec.offset = comp.offset;
    if (dec.should_bind && dec.companion_slot == 1u)
        st->slot1_clobbered_by_vopt = 1u;
    return dec;
}

CompanionBindDecision PassBindTracker::on_bind_slot0_vb(
    void* pass, void* slot0_vb, uint32_t slot0_offset,
    const HandleMap<kMeshUvMapCap, MeshUvBinding>& mesh_uv_map,
    void* dummy_uv_vb, bool enabled) {
    CompanionBindDecision dec{false, 0u, nullptr, 0u, {false, nullptr, 0u}};
    PassBindState* st = touch_pass(pass);
    if (!st)
        return dec;
    st->slot0_vb = slot0_vb;
    st->slot0_offset = slot0_offset;
    if (st->companion_slot == 0u)
        return dec;
    dec = resolve_companion_binding(st->companion_slot, st->slot0_vb, st->slot0_offset,
                                    mesh_uv_map, dummy_uv_vb, enabled);
    if (dec.should_bind && dec.companion_slot == 1u)
        st->slot1_clobbered_by_vopt = 1u;
    return dec;
}

uint32_t remove_entries_by_uv_vb(HandleMap<kMeshUvMapCap, MeshUvBinding>& map, void* uv_vb) {
    if (!uv_vb || map.count == 0u)
        return 0u;
    uint32_t removed = 0u;
    // HandleMap::remove uses Knuth Algorithm R backward-shift deletion, which can relocate
    // unvisited entries backward across slot indices. Restarting from 0 after each removal
    // guarantees every matching binding is evicted cleanly with accurate map.count.
    bool progress = true;
    while (progress && map.count > 0u) {
        progress = false;
        for (uint32_t i = 0u; i < kMeshUvMapCap; ++i) {
            if (map.entries[i].active && map.entries[i].value.uv_vb == uv_vb) {
                void* const key = map.entries[i].handle;
                if (map.remove(key)) {
                    ++removed;
                    progress = true;
                    break;
                }
            }
        }
    }
    return removed;
}

} // namespace dt_vopt
