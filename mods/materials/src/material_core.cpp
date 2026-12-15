#include "material_core.h"

namespace dt_mat {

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
    bool in_quotes = false;
    bool escaped = false;
    for (size_t i = 0; i < len; ++i) {
        const char c = data[i];
        if (in_quotes) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_quotes = false;
            }
        } else if (c == '"') {
            in_quotes = true;
        } else if (c == '#') {
            return trim_slice(data, i);
        }
    }
    return trim_slice(data, len);
}

bool slice_eq(Slice s, const char* lit) {
    size_t i = 0;
    while (i < s.len && lit[i] != '\0') {
        if (s.data[i] != lit[i])
            return false;
        ++i;
    }
    return i == s.len && lit[i] == '\0';
}

bool slice_eq_ci(Slice s, const char* lit) {
    size_t i = 0;
    while (i < s.len && lit[i] != '\0') {
        if (to_lower(s.data[i]) != to_lower(lit[i]))
            return false;
        ++i;
    }
    return i == s.len && lit[i] == '\0';
}

bool parse_quoted_string(Slice val, char* out, size_t cap) {
    if (cap == 0 || val.len < 2 || val.data[0] != '"' || val.data[val.len - 1] != '"')
        return false;
    size_t pos = 0;
    bool escaped = false;
    for (size_t i = 1; i + 1 < val.len; ++i) {
        char c = val.data[i];
        if (escaped) {
            if (c == 'n' || c == 't')
                c = ' ';
            escaped = false;
        } else if (c == '\\') {
            escaped = true;
            continue;
        }
        if (pos + 1 < cap)
            out[pos++] = c;
    }
    out[pos] = '\0';
    return !escaped;
}

bool parse_bool_val(Slice val, bool& out) {
    if (slice_eq_ci(val, "true")) {
        out = true;
        return true;
    }
    if (slice_eq_ci(val, "false")) {
        out = false;
        return true;
    }
    return false;
}

bool parse_int_val(Slice val, int32_t& out) {
    if (val.len == 0)
        return false;
    size_t i = 0;
    bool neg = false;
    if (val.data[0] == '-') {
        neg = true;
        i = 1;
    } else if (val.data[0] == '+') {
        i = 1;
    }
    if (i >= val.len)
        return false;
    int64_t acc = 0;
    for (; i < val.len; ++i) {
        const char c = val.data[i];
        if (c < '0' || c > '9')
            return false;
        acc = acc * 10 + (c - '0');
        if (acc > 1000000)
            return false;
    }
    out = static_cast<int32_t>(neg ? -acc : acc);
    return true;
}

bool parse_mode_val(Slice val, bool allow_procedural, ShaderMode& out) {
    char buf[32];
    if (val.len >= 2 && val.data[0] == '"' && val.data[val.len - 1] == '"') {
        if (!parse_quoted_string(val, buf, sizeof(buf)))
            return false;
    } else {
        if (val.len == 0 || val.len >= sizeof(buf))
            return false;
        str_copy_n(buf, sizeof(buf), val.data, val.len);
    }
    if (str_eq_ci(buf, "pbr") || str_eq_ci(buf, "1k") || str_eq_ci(buf, "on") || str_eq_ci(buf, "true")) {
        out = mode_pbr;
        return true;
    }
    if (allow_procedural && (str_eq_ci(buf, "procedural") || str_eq_ci(buf, "shader") || str_eq_ci(buf, "shaders"))) {
        out = mode_procedural;
        return true;
    }
    if (str_eq_ci(buf, "off") || str_eq_ci(buf, "none") || str_eq_ci(buf, "stock") || str_eq_ci(buf, "false")) {
        out = mode_off;
        return true;
    }
    return false;
}

int32_t find_pack_index(const MaterialState& state, const char* id) {
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        if (str_eq(state.packs[i].id, id))
            return static_cast<int32_t>(i);
    }
    return -1;
}

bool append_escaped_toml_str(char* out, size_t cap, const char* s) {
    if (!str_append(out, cap, "\""))
        return false;
    size_t len = str_len(out);
    for (size_t i = 0; s[i] != '\0'; ++i) {
        const char c = s[i];
        if (c == '"' || c == '\\') {
            if (len + 2 >= cap)
                return false;
            out[len++] = '\\';
            out[len++] = c;
        } else if (c >= 0x20 && c <= 0x7E) {
            if (len + 1 >= cap)
                return false;
            out[len++] = c;
        }
    }
    if (len + 1 >= cap)
        return false;
    out[len++] = '"';
    out[len] = '\0';
    return true;
}

bool append_int(char* out, size_t cap, int32_t value) {
    if (value < 0) {
        if (!str_append(out, cap, "-"))
            return false;
        const uint32_t mag = static_cast<uint32_t>(-static_cast<int64_t>(value));
        return str_append_uint(out, cap, mag);
    }
    return str_append_uint(out, cap, static_cast<uint32_t>(value));
}

bool pack_comes_before(const PackEntry& a, const PackEntry& b) {
    if (a.priority != b.priority)
        return a.priority > b.priority;
    return str_cmp(a.id, b.id) < 0;
}

void copy_entry(PackEntry& dst, const PackEntry& src) {
    str_copy(dst.id, sizeof(dst.id), src.id);
    str_copy(dst.name, sizeof(dst.name), src.name);
    str_copy(dst.description, sizeof(dst.description), src.description);
    dst.category = src.category;
    dst.priority = src.priority;
    dst.shader_count = src.shader_count;
    dst.enabled = src.enabled;
    dst.default_enabled = src.default_enabled;
    dst.has_shaders = src.has_shaders;
    dst.has_atlas = src.has_atlas;
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

ShaderMode mode_for_category(const MaterialToggles& t, ShaderCategory cat) {
    switch (cat) {
    case scat_terrain:   return t.terrain;
    case scat_vehicles:  return t.vehicles;
    case scat_foliage:   return t.foliage;
    case scat_grass:     return t.grass;
    case scat_particles: return t.particles;
    case scat_none:
    default:             return mode_off;
    }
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

int str_cmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i])
            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[i]) ? -1 : 1;
        ++i;
    }
    if (a[i] == b[i])
        return 0;
    return a[i] == '\0' ? -1 : 1;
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
    if (value == 0) {
        digits[count++] = '0';
    } else {
        while (value > 0 && count < sizeof(digits)) {
            digits[count++] = static_cast<char>('0' + (value % 10));
            value /= 10;
        }
    }
    char reversed[16];
    for (size_t i = 0; i < count; ++i)
        reversed[i] = digits[count - 1 - i];
    reversed[count] = '\0';
    return str_append(dst, cap, reversed);
}

bool utf8_to_wide(const char* src, char16_t* dst, size_t dst_cap) {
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

bool wide_to_utf8(const char16_t* src, char* dst, size_t dst_cap) {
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

bool is_safe_id(const char* s) {
    if (!s || s[0] == '\0')
        return false;
    size_t len = 0;
    bool prev_dot = false;
    for (; s[len] != '\0'; ++len) {
        if (len + 1 >= kMaxIdLen)
            return false;
        const char c = s[len];
        if (!is_id_char(c))
            return false;
        if (c == '.' && prev_dot)
            return false;
        prev_dot = (c == '.');
    }
    if (len == 1 && s[0] == '.')
        return false;
    if (s[0] == '.' || s[len - 1] == '.')
        return false;
    return true;
}

bool is_safe_shader_stem(const char* s) {
    return is_safe_id(s);
}

PackCategory parse_category(const char* s) {
    if (!s)
        return cat_other;
    if (str_eq_ci(s, "materials") || str_eq_ci(s, "combined"))
        return cat_materials;
    if (str_eq_ci(s, "shaders") || str_eq_ci(s, "shader"))
        return cat_shaders;
    if (str_eq_ci(s, "textures") || str_eq_ci(s, "texture"))
        return cat_textures;
    return cat_other;
}

ShaderCategory classify_shader_stem(const char* stem) {
    if (!stem || stem[0] == '\0')
        return scat_none;
    if (str_eq_ci(stem, "terrain_fs") || str_eq_ci(stem, "terrain_fs_sheet")
        || str_eq_ci(stem, "terrain_culvert_fs") || str_eq_ci(stem, "rock_fs")
        || str_eq_ci(stem, "sheet_fs")) {
        return scat_terrain;
    }
    if (str_eq_ci(stem, "mesh_vs") || str_eq_ci(stem, "part_vs")
        || str_eq_ci(stem, "skin_vs") || str_eq_ci(stem, "tube_vs")
        || str_eq_ci(stem, "mesh_fs") || str_eq_ci(stem, "mesh_fade_fs")
        || str_eq_ci(stem, "mesh_paint_fs") || str_eq_ci(stem, "mesh_paint_fade_fs")
        || str_eq_ci(stem, "mesh_glass_paint_fs") || str_eq_ci(stem, "mesh_glass_paint_over_fs")
        || str_eq_ci(stem, "part_fs") || str_eq_ci(stem, "part_fade_fs")
        || str_eq_ci(stem, "skin_tex_fs") || str_eq_ci(stem, "skin_tex_fade_fs")) {
        return scat_vehicles;
    }
    if (str_eq_ci(stem, "tree_fs") || str_eq_ci(stem, "tree_fade_fs")
        || str_eq_ci(stem, "log_fs")) {
        return scat_foliage;
    }
    if (str_eq_ci(stem, "grass_vs") || str_eq_ci(stem, "grass_fs")
        || str_eq_ci(stem, "grass_tuft_fs")) {
        return scat_grass;
    }
    if (str_eq_ci(stem, "clod_vs") || str_eq_ci(stem, "clod_fs")
        || str_eq_ci(stem, "clump_vs") || str_eq_ci(stem, "grain_vs")
        || str_eq_ci(stem, "grain_fs") || str_eq_ci(stem, "g_grain_fs")
        || str_eq_ci(stem, "dust_fs")) {
        return scat_particles;
    }
    return scat_none;
}

void default_toggles(MaterialToggles& toggles) {
    toggles.terrain = mode_pbr;
    toggles.vehicles = mode_pbr;
    toggles.foliage = mode_pbr;
    toggles.grass = mode_pbr;
    toggles.particles = mode_pbr;
}

void apply_preset(MaterialToggles& toggles, MaterialPreset preset) {
    switch (preset) {
    case preset_combined_pbr:
        toggles.terrain = mode_pbr;
        toggles.vehicles = mode_pbr;
        toggles.foliage = mode_pbr;
        toggles.grass = mode_pbr;
        toggles.particles = mode_pbr;
        break;
    case preset_vehicles_foliage:
        toggles.terrain = mode_off;
        toggles.vehicles = mode_pbr;
        toggles.foliage = mode_pbr;
        toggles.grass = mode_pbr;
        toggles.particles = mode_pbr;
        break;
    case preset_procedural:
        toggles.terrain = mode_procedural;
        toggles.vehicles = mode_off;
        toggles.foliage = mode_off;
        toggles.grass = mode_off;
        toggles.particles = mode_procedural;
        break;
    case preset_off:
        toggles.terrain = mode_off;
        toggles.vehicles = mode_off;
        toggles.foliage = mode_off;
        toggles.grass = mode_off;
        toggles.particles = mode_off;
        break;
    case preset_custom:
    default:
        break;
    }
}

MaterialPreset detect_preset(const MaterialToggles& t) {
    if (t.terrain == mode_pbr && t.vehicles == mode_pbr
        && t.foliage == mode_pbr && t.grass == mode_pbr
        && t.particles == mode_pbr)
        return preset_combined_pbr;
    if (t.terrain == mode_off && t.vehicles == mode_pbr
        && t.foliage == mode_pbr && t.grass == mode_pbr
        && t.particles == mode_pbr)
        return preset_vehicles_foliage;
    if (t.terrain == mode_procedural && t.vehicles == mode_off
        && t.foliage == mode_off && t.grass == mode_off
        && t.particles == mode_procedural)
        return preset_procedural;
    if (t.terrain == mode_off && t.vehicles == mode_off
        && t.foliage == mode_off && t.grass == mode_off
        && t.particles == mode_off)
        return preset_off;
    return preset_custom;
}

bool any_pbr_enabled(const MaterialToggles& t) {
    return t.terrain == mode_pbr || t.vehicles == mode_pbr
        || t.foliage == mode_pbr || t.grass == mode_pbr
        || t.particles == mode_pbr;
}

bool any_shader_enabled(const MaterialToggles& t) {
    return t.terrain != mode_off || t.vehicles != mode_off
        || t.foliage != mode_off || t.grass != mode_off
        || t.particles != mode_off;
}

const char* preset_label(MaterialPreset preset) {
    switch (preset) {
    case preset_combined_pbr:     return "1K Combined PBR";
    case preset_vehicles_foliage: return "1K Vehicles & Foliage";
    case preset_procedural:       return "Procedural Shaders";
    case preset_off:              return "Off (Stock)";
    case preset_custom:           return "Custom";
    default:                      return "Custom";
    }
}

const char* shader_mode_name(ShaderMode mode) {
    switch (mode) {
    case mode_pbr:        return "pbr";
    case mode_procedural: return "procedural";
    case mode_off:
    default:              return "off";
    }
}

const char* quality_scaling_label(QualityScalingMode mode) {
    return (mode == qs_ultra) ? "Full (Ultra)" : "Auto (Follow Graphics)";
}

const char* quality_scaling_token(QualityScalingMode mode) {
    return (mode == qs_ultra) ? "ultra" : "auto";
}

LookDistances default_look_distances(uint32_t quality) {
    constexpr LookDistances kStock[4] = {
        {25.0f,  60.0f, 1.0f, 0.5f},
        {40.0f,  90.0f, 1.0f, 1.0f},
        {60.0f, 135.0f, 2.0f, 2.0f},
        {60.0f, 135.0f, 4.0f, 2.0f},
    };
    return kStock[quality > 3u ? 3u : quality];
}

LookDistances sanitize_look_distances(const LookDistances& raw, uint32_t quality) {
    const LookDistances def = default_look_distances(quality);
    LookDistances out = def;
    if (raw.grass_near >= 5.0f && raw.grass_near <= 500.0f)
        out.grass_near = raw.grass_near;
    if (raw.grass_radius >= 15.0f && raw.grass_radius <= 1000.0f && raw.grass_radius > out.grass_near + 2.0f)
        out.grass_radius = raw.grass_radius;
    else if (out.grass_radius <= out.grass_near + 2.0f)
        out.grass_radius = out.grass_near + 35.0f;
    if (raw.terrain_lod_scale >= 0.25f && raw.terrain_lod_scale <= 16.0f)
        out.terrain_lod_scale = raw.terrain_lod_scale;
    if (raw.clods_reach >= 0.1f && raw.clods_reach <= 16.0f)
        out.clods_reach = raw.clods_reach;
    return out;
}

MaterialParams build_material_params(QualityScalingMode qs, uint32_t live_quality, const LookDistances& look) {
    constexpr float kWorldFadeNear[4] = {45.0f, 65.0f, 85.0f, 105.0f};
    constexpr float kWorldFadeFar[4]  = {110.0f, 160.0f, 210.0f, 260.0f};
    constexpr float kHexLodNear[4]    = {0.0f, 35.0f, 65.0f, 95.0f};
    constexpr float kHexLodFar[4]     = {0.0f, 55.0f, 95.0f, 140.0f};
    constexpr float kWearFadeFar[4]   = {36.0f, 52.0f, 72.0f, 88.0f};

    const uint32_t q = effective_quality_tier(qs, live_quality);
    LookDistances ld = sanitize_look_distances(look, q);
    if (qs == qs_ultra) {
        const LookDistances u = default_look_distances(3u);
        if (ld.grass_near < u.grass_near) ld.grass_near = u.grass_near;
        if (ld.grass_radius < u.grass_radius) ld.grass_radius = u.grass_radius;
        if (ld.clods_reach < u.clods_reach) ld.clods_reach = u.clods_reach;
    }
    float particle_far = ld.clods_reach * 40.0f * 1.75f;
    if (particle_far < 35.0f) particle_far = 35.0f;
    if (particle_far > 180.0f) particle_far = 180.0f;

    MaterialParams p{};
    p.world_fade_near = kWorldFadeNear[q];
    p.world_fade_far = kWorldFadeFar[q];
    p.hex_lod_near = kHexLodNear[q];
    p.hex_lod_far = kHexLodFar[q];
    p.grass_fade_near = ld.grass_near;
    p.grass_fade_far = ld.grass_radius;
    p.wear_fade_far = kWearFadeFar[q];
    p.particle_fade_far = particle_far;
    return p;
}

bool parse_preset_token(const char* token, MaterialPreset& out_preset) {
    if (!token || token[0] == '\0')
        return false;
    if (str_eq_ci(token, "combined") || str_eq_ci(token, "materials-combined")
        || str_eq_ci(token, "pbr") || str_eq_ci(token, "all") || str_eq_ci(token, "on")) {
        out_preset = preset_combined_pbr;
        return true;
    }
    if (str_eq_ci(token, "vehicles") || str_eq_ci(token, "textures-atlas")
        || str_eq_ci(token, "foliage")) {
        out_preset = preset_vehicles_foliage;
        return true;
    }
    if (str_eq_ci(token, "procedural") || str_eq_ci(token, "surface-shaders")
        || str_eq_ci(token, "shaders")) {
        out_preset = preset_procedural;
        return true;
    }
    if (str_eq_ci(token, "off") || str_eq_ci(token, "stock") || str_eq_ci(token, "vanilla")) {
        out_preset = preset_off;
        return true;
    }
    return false;
}

void reset_state(MaterialState& state) {
    zero_bytes(&state, sizeof(state));
    state.magic = kStateMagic;
    state.quality_scaling = qs_auto;
    default_toggles(state.toggles);
}

bool parse_pack_manifest(const char* text, size_t len, const char* dir_id, PackEntry& out) {
    zero_bytes(&out, sizeof(out));
    if (!is_safe_id(dir_id))
        return false;
    str_copy(out.id, sizeof(out.id), dir_id);
    str_copy(out.name, sizeof(out.name), dir_id);
    out.category = cat_other;
    out.priority = 50;
    out.enabled = 1;
    out.default_enabled = 1;

    if (!text || len == 0)
        return true;

    size_t pos = 0;
    bool in_root = true;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n')
            ++eol;
        const Slice line = strip_comment(text + pos, eol - pos);
        pos = (eol < len) ? eol + 1 : len;
        if (line.len == 0)
            continue;
        if (line.data[0] == '[') {
            in_root = false;
            continue;
        }
        if (!in_root)
            continue;
        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1, line.len - eq - 1);

        if (slice_eq(key, "id")) {
            char parsed_id[kMaxIdLen];
            if (!parse_quoted_string(val, parsed_id, sizeof(parsed_id)))
                return false;
            if (!is_safe_id(parsed_id) || !str_eq(parsed_id, dir_id))
                return false;
        } else if (slice_eq(key, "name")) {
            char parsed_name[kMaxNameLen];
            if (parse_quoted_string(val, parsed_name, sizeof(parsed_name)) && parsed_name[0] != '\0')
                str_copy(out.name, sizeof(out.name), parsed_name);
        } else if (slice_eq(key, "description")) {
            char parsed_desc[kMaxDescLen];
            if (parse_quoted_string(val, parsed_desc, sizeof(parsed_desc)))
                str_copy(out.description, sizeof(out.description), parsed_desc);
        } else if (slice_eq(key, "category")) {
            char parsed_cat[32];
            if (parse_quoted_string(val, parsed_cat, sizeof(parsed_cat)))
                out.category = parse_category(parsed_cat);
        } else if (slice_eq(key, "priority")) {
            int32_t prio = 0;
            if (parse_int_val(val, prio))
                out.priority = prio;
        } else if (slice_eq(key, "enabled")) {
            bool en = false;
            if (parse_bool_val(val, en)) {
                out.enabled = en ? 1 : 0;
                out.default_enabled = out.enabled;
            }
        }
    }
    return true;
}

bool add_discovered_pack(MaterialState& state, const PackEntry& entry) {
    if (!is_safe_id(entry.id))
        return false;
    if (find_pack_index(state, entry.id) >= 0)
        return false;
    if (state.pack_count >= kMaxPacks)
        return false;
    auto& dst = state.packs[state.pack_count++];
    zero_bytes(&dst, sizeof(dst));
    copy_entry(dst, entry);
    return true;
}

void sort_packs_by_priority(MaterialState& state) {
    for (uint32_t i = 1; i < state.pack_count; ++i) {
        PackEntry key;
        copy_entry(key, state.packs[i]);
        uint32_t j = i;
        while (j > 0 && pack_comes_before(key, state.packs[j - 1])) {
            copy_entry(state.packs[j], state.packs[j - 1]);
            --j;
        }
        copy_entry(state.packs[j], key);
    }
}

bool parse_materials_config(const char* text, size_t len, MaterialState& state) {
    if (!text || len == 0)
        return false;

    enum Section { sec_root, sec_toggles, sec_enabled, sec_priority, sec_other };
    Section section = sec_root;
    bool parsed_any = false;
    bool saw_foliage = false;
    bool saw_grass = false;

    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n')
            ++eol;
        const Slice line = strip_comment(text + pos, eol - pos);
        pos = (eol < len) ? eol + 1 : len;
        if (line.len == 0)
            continue;

        if (line.data[0] == '[' && line.data[line.len - 1] == ']') {
            const Slice sec = trim_slice(line.data + 1, line.len - 2);
            if (slice_eq(sec, "toggles"))
                section = sec_toggles;
            else if (slice_eq(sec, "enabled"))
                section = sec_enabled;
            else if (slice_eq(sec, "priority"))
                section = sec_priority;
            else
                section = sec_other;
            continue;
        }

        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1, line.len - eq - 1);

        if (section == sec_toggles || section == sec_root) {
            if (slice_eq_ci(key, "quality_scaling") || slice_eq_ci(key, "quality_scale")) {
                char qbuf[32];
                bool ok_tok = false;
                if (val.len >= 2 && val.data[0] == '"' && val.data[val.len - 1] == '"') {
                    ok_tok = parse_quoted_string(val, qbuf, sizeof(qbuf));
                } else if (val.len > 0 && val.len < sizeof(qbuf)) {
                    str_copy_n(qbuf, sizeof(qbuf), val.data, val.len);
                    ok_tok = true;
                }
                if (ok_tok) {
                    if (str_eq_ci(qbuf, "auto")) {
                        state.quality_scaling = qs_auto;
                        parsed_any = true;
                    } else if (str_eq_ci(qbuf, "ultra") || str_eq_ci(qbuf, "full")) {
                        state.quality_scaling = qs_ultra;
                        parsed_any = true;
                    }
                }
                continue;
            }
            if (section == sec_root)
                continue;
            ShaderMode m = mode_off;
            if (slice_eq_ci(key, "terrain") && parse_mode_val(val, true, m)) {
                state.toggles.terrain = m;
                parsed_any = true;
            } else if (slice_eq_ci(key, "vehicles") && parse_mode_val(val, false, m)) {
                state.toggles.vehicles = m;
                parsed_any = true;
            } else if (slice_eq_ci(key, "foliage") && parse_mode_val(val, false, m)) {
                state.toggles.foliage = m;
                saw_foliage = true;
                parsed_any = true;
            } else if (slice_eq_ci(key, "grass") && parse_mode_val(val, false, m)) {
                state.toggles.grass = m;
                saw_grass = true;
                parsed_any = true;
            } else if (slice_eq_ci(key, "particles") && parse_mode_val(val, true, m)) {
                state.toggles.particles = m;
                parsed_any = true;
            }
            continue;
        }

        if (section != sec_enabled && section != sec_priority)
            continue;

        char pack_id[kMaxIdLen];
        if (key.len >= 2 && key.data[0] == '"' && key.data[key.len - 1] == '"') {
            if (!parse_quoted_string(key, pack_id, sizeof(pack_id)))
                continue;
        } else {
            str_copy_n(pack_id, sizeof(pack_id), key.data, key.len);
        }
        if (!is_safe_id(pack_id))
            continue;
        const int32_t idx = find_pack_index(state, pack_id);
        if (idx < 0)
            continue;
        if (section == sec_enabled) {
            bool en = false;
            if (parse_bool_val(val, en)) {
                state.packs[idx].enabled = en ? 1 : 0;
                parsed_any = true;
            }
        } else {
            int32_t prio = 0;
            if (parse_int_val(val, prio)) {
                state.packs[idx].priority = prio;
                parsed_any = true;
            }
        }
    }

    if (!parsed_any)
        return false;
    // Backward compatibility: older dt_materials.toml files only stored `foliage` (which
    // covered both trees and grass), so inherit `grass` from `foliage` when omitted.
    if (saw_foliage && !saw_grass)
        state.toggles.grass = state.toggles.foliage;
    sort_packs_by_priority(state);
    state.config_loaded = 1;
    return true;
}

size_t serialize_materials_config(const MaterialState& state, char* out, size_t cap) {
    if (!out || cap == 0)
        return 0;
    out[0] = '\0';
    if (!str_append(out, cap, "# Dirt Town Materials & Shaders configuration\n\n[toggles]\n")
        || !str_append(out, cap, "terrain = \"") || !str_append(out, cap, shader_mode_name(state.toggles.terrain))
        || !str_append(out, cap, "\"\nvehicles = \"") || !str_append(out, cap, shader_mode_name(state.toggles.vehicles))
        || !str_append(out, cap, "\"\nfoliage = \"") || !str_append(out, cap, shader_mode_name(state.toggles.foliage))
        || !str_append(out, cap, "\"\ngrass = \"") || !str_append(out, cap, shader_mode_name(state.toggles.grass))
        || !str_append(out, cap, "\"\nparticles = \"") || !str_append(out, cap, shader_mode_name(state.toggles.particles))
        || !str_append(out, cap, "\"\nquality_scaling = \"") || !str_append(out, cap, quality_scaling_token(state.quality_scaling))
        || !str_append(out, cap, "\"\n")) {
        return 0;
    }
    if (state.pack_count > 0) {
        if (!str_append(out, cap, "\n[enabled]\n"))
            return 0;
        for (uint32_t i = 0; i < state.pack_count; ++i) {
            const auto& p = state.packs[i];
            if (!append_escaped_toml_str(out, cap, p.id)
                || !str_append(out, cap, p.enabled ? " = true\n" : " = false\n"))
                return 0;
        }
        if (!str_append(out, cap, "\n[priority]\n"))
            return 0;
        for (uint32_t i = 0; i < state.pack_count; ++i) {
            const auto& p = state.packs[i];
            if (!append_escaped_toml_str(out, cap, p.id)
                || !str_append(out, cap, " = ")
                || !append_int(out, cap, p.priority)
                || !str_append(out, cap, "\n"))
                return 0;
        }
    }
    return str_len(out);
}

bool select_active_pack(MaterialState& state, const char* pack_id) {
    const bool turn_off = (!pack_id || pack_id[0] == '\0'
                           || str_eq_ci(pack_id, "off")
                           || str_eq_ci(pack_id, "stock")
                           || str_eq_ci(pack_id, "vanilla"));
    if (turn_off) {
        for (uint32_t i = 0; i < state.pack_count; ++i)
            state.packs[i].enabled = 0;
        return true;
    }
    const int32_t target = find_pack_index(state, pack_id);
    if (target < 0)
        return false;
    for (uint32_t i = 0; i < state.pack_count; ++i)
        state.packs[i].enabled = (static_cast<int32_t>(i) == target) ? 1u : 0u;
    return true;
}

int32_t active_pack_index(const MaterialState& state) {
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        if (state.packs[i].enabled)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t first_atlas_pack_index(const MaterialState& state) {
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        if (state.packs[i].has_atlas)
            return static_cast<int32_t>(i);
    }
    return -1;
}

uint32_t count_enabled_packs(const MaterialState& state) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        if (state.packs[i].enabled)
            ++n;
    }
    return n;
}

bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap) {
    if (!stock_path || !out_stem || out_cap == 0)
        return false;
    out_stem[0] = '\0';
    const size_t len = str_len(stock_path);
    if (len < 6)
        return false;
    constexpr char ext[] = ".dxil";
    for (size_t i = 0; i < 5; ++i) {
        if (to_lower(stock_path[len - 5 + i]) != ext[i])
            return false;
    }
    size_t sep = len;
    for (size_t i = len; i > 0; --i) {
        const char c = stock_path[i - 1];
        if (c == '/' || c == '\\') {
            sep = i - 1;
            break;
        }
    }
    const size_t start = (sep == len) ? 0 : sep + 1;
    const size_t stem_len = (len - 5) - start;
    if (stem_len == 0 || stem_len + 1 > out_cap)
        return false;
    str_copy_n(out_stem, out_cap, stock_path + start, stem_len);
    if (!is_safe_shader_stem(out_stem)) {
        out_stem[0] = '\0';
        return false;
    }
    return true;
}

bool build_dir_shader_path(const char* base_dir, const char* subdir, const char* stem,
                           char* out_path, size_t out_cap) {
    if (!base_dir || base_dir[0] == '\0' || !subdir || subdir[0] == '\0'
        || !out_path || out_cap == 0 || !is_safe_shader_stem(stem))
        return false;
    out_path[0] = '\0';
    if (!str_append(out_path, out_cap, base_dir))
        return false;
    const size_t len = str_len(out_path);
    if (len > 0 && out_path[len - 1] != '/' && out_path[len - 1] != '\\') {
        if (!str_append(out_path, out_cap, "/"))
            return false;
    }
    if (!str_append(out_path, out_cap, subdir)
        || !str_append(out_path, out_cap, "/")
        || !str_append(out_path, out_cap, stem)
        || !str_append(out_path, out_cap, ".dxil")) {
        out_path[0] = '\0';
        return false;
    }
    return true;
}

bool build_pack_shader_path(const char* game_dir, const char* pack_id, const char* stem,
                            char* out_path, size_t out_cap) {
    if (!game_dir || game_dir[0] == '\0' || !out_path || out_cap == 0)
        return false;
    if (!is_safe_id(pack_id) || !is_safe_shader_stem(stem))
        return false;
    out_path[0] = '\0';
    if (!str_append(out_path, out_cap, game_dir))
        return false;
    const size_t g_len = str_len(out_path);
    if (g_len > 0 && out_path[g_len - 1] != '/' && out_path[g_len - 1] != '\\') {
        if (!str_append(out_path, out_cap, "/"))
            return false;
    }
    if (!str_append(out_path, out_cap, "mods/")
        || !str_append(out_path, out_cap, pack_id)
        || !str_append(out_path, out_cap, "/shaders/")
        || !str_append(out_path, out_cap, stem)
        || !str_append(out_path, out_cap, ".dxil")) {
        out_path[0] = '\0';
        return false;
    }
    return true;
}

VehicleInputs select_vehicle_inputs(const char* mod_dir, bool has_companion, FileExistsFn file_exists, void* ctx) {
    // All four vertex shaders share the mesh fragment interface. Keep the set together on partial installs.
    const char* primary = has_companion ? "shaders" : "shaders_clean";
    char path[kMaxPathLen];
    const char* stems[] = {"mesh_vs", "part_vs", "skin_vs", "tube_vs"};
    for (size_t i = 0; i < 4; ++i) {
        if (!file_exists || !build_dir_shader_path(mod_dir, i < 2 ? primary : "shaders", stems[i], path, sizeof(path))
            || !file_exists(path, ctx))
            return vehicle_unavailable;
    }
    return has_companion ? vehicle_companion : vehicle_standalone;
}

bool resolve_shader_override(const MaterialState& state, const char* stock_path,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx) {
    if (!file_exists || !stock_path || !out_path || out_cap == 0)
        return false;
    out_path[0] = '\0';
    char stem[kMaxIdLen];
    if (!extract_shader_stem(stock_path, stem, sizeof(stem)))
        return false;

    // 1. Unified per-category overrides, including stock-input vehicle vertex shaders.
    //    Disabled unified categories (mode_off) and unmatched/missing stems fall through cleanly
    //    to any active external third-party shader pack below.
    if (state.mod_dir[0] != '\0' && (state.has_unified_pbr || state.has_unified_procedural)) {
        const ShaderCategory cat = classify_shader_stem(stem);
        if (cat != scat_none) {
            const ShaderMode mode = mode_for_category(state.toggles, cat);
            if (mode == mode_pbr && state.has_unified_pbr) {
                const char* subdir = "shaders";
                if (cat == scat_vehicles) {
                    if (state.vehicle_inputs == vehicle_unavailable)
                        return false;
                    if (state.vehicle_inputs == vehicle_standalone
                        && (str_eq_ci(stem, "mesh_vs") || str_eq_ci(stem, "part_vs")))
                        subdir = "shaders_clean";
                }
                if (build_dir_shader_path(state.mod_dir, subdir, stem, out_path, out_cap)
                    && file_exists(out_path, ctx))
                    return true;
            } else if (mode == mode_procedural && state.has_unified_procedural) {
                if (build_dir_shader_path(state.mod_dir, "shaders_procedural", stem, out_path, out_cap)
                    && file_exists(out_path, ctx))
                    return true;
            }
            out_path[0] = '\0';
        }
    }

    // 2. Fallback: external third-party shader packs discovered under <game_dir>/mods/<pack>/.
    if (state.game_dir[0] == '\0' || state.pack_count == 0)
        return false;
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        const auto& pack = state.packs[i];
        if (!pack.enabled || !pack.has_shaders)
            continue;
        if (!build_pack_shader_path(state.game_dir, pack.id, stem, out_path, out_cap))
            continue;
        if (file_exists(out_path, ctx))
            return true;
    }
    out_path[0] = '\0';
    return false;
}

bool build_pack_atlas_path(const char* game_dir, const char* pack_id,
                           char* out_path, size_t out_cap) {
    if (!game_dir || game_dir[0] == '\0' || !out_path || out_cap == 0)
        return false;
    out_path[0] = '\0';
    if (!str_append(out_path, out_cap, game_dir))
        return false;
    const size_t g_len = str_len(out_path);
    if (g_len > 0 && out_path[g_len - 1] != '/' && out_path[g_len - 1] != '\\') {
        if (!str_append(out_path, out_cap, "/"))
            return false;
    }
    if (pack_id && pack_id[0] != '\0') {
        if (!is_safe_id(pack_id)) {
            out_path[0] = '\0';
            return false;
        }
        if (!str_append(out_path, out_cap, "mods/")
            || !str_append(out_path, out_cap, pack_id)
            || !str_append(out_path, out_cap, "/materials.dtmat")) {
            out_path[0] = '\0';
            return false;
        }
        return true;
    }
    if (!str_append(out_path, out_cap, "materials.dtmat")) {
        out_path[0] = '\0';
        return false;
    }
    return true;
}

bool resolve_pack_atlas_path(const MaterialState& state,
                             char* out_path, size_t out_cap,
                             FileExistsFn file_exists, void* ctx) {
    if (!file_exists || !out_path || out_cap == 0)
        return false;
    out_path[0] = '\0';

    const bool unified_atlas_mode = (state.mod_dir[0] != '\0' && state.has_unified_atlas != 0u);
    if (unified_atlas_mode && any_pbr_enabled(state.toggles)) {
        str_copy(out_path, out_cap, state.mod_dir);
        const size_t len = str_len(out_path);
        if (len > 0 && out_path[len - 1] != '/' && out_path[len - 1] != '\\') {
            if (!str_append(out_path, out_cap, "/")) {
                out_path[0] = '\0';
                return false;
            }
        }
        if (str_append(out_path, out_cap, "materials.dtmat") && file_exists(out_path, ctx))
            return true;
        out_path[0] = '\0';
    }

    if (state.game_dir[0] == '\0')
        return false;
    for (uint32_t i = 0; i < state.pack_count; ++i) {
        const auto& pack = state.packs[i];
        if (!pack.enabled)
            continue;
        if (!build_pack_atlas_path(state.game_dir, pack.id, out_path, out_cap))
            continue;
        if (file_exists(out_path, ctx))
            return true;
    }
    // Preserve pure-procedural/stock atlas bypass when unified atlas is present and no PBR or external pack is active.
    if (unified_atlas_mode && !any_pbr_enabled(state.toggles)) {
        out_path[0] = '\0';
        return false;
    }
    if (build_pack_atlas_path(state.game_dir, nullptr, out_path, out_cap)
        && file_exists(out_path, ctx))
        return true;
    out_path[0] = '\0';
    return false;
}

bool parse_dxil_psv0_resources(const uint8_t* data, size_t size, Psv0Resources& out) {
    out.space2_samplers = 0u;
    out.space3_cbuffers = 0u;
    if (!data || size < 32u)
        return false;
    if (read_u32_le(data) != 0x43425844u) // "DXBC"
        return false;
    const uint32_t part_count = read_u32_le(data + 28u);
    if (part_count == 0u || part_count > 64u)
        return false;
    if (32u + static_cast<size_t>(part_count) * 4u > size)
        return false;

    for (uint32_t i = 0; i < part_count; ++i) {
        const uint32_t part_off = read_u32_le(data + 32u + static_cast<size_t>(i) * 4u);
        if (part_off > size || size - part_off < 8u)
            return false;
        const uint32_t fcc = read_u32_le(data + part_off);
        const uint32_t psize = read_u32_le(data + part_off + 4u);
        if (psize > size - (part_off + 8u))
            return false;
        if (fcc != 0x30565350u) // "PSV0"
            continue;

        const uint8_t* psv = data + part_off + 8u;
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
        uint32_t cbuffer_count = 0u;
        for (uint32_t r = 0; r < res_count; ++r) {
            const uint8_t* entry = psv + table_off + static_cast<size_t>(r) * res_entry_size;
            const uint32_t rtype = read_u32_le(entry + 0u);
            const uint32_t space = read_u32_le(entry + 4u);
            const uint32_t lo = read_u32_le(entry + 8u);
            const uint32_t hi = read_u32_le(entry + 12u);
            if (hi >= lo && hi < 64u) {
                const uint32_t end_slot = hi + 1u;
                if (rtype == 1u && space == 2u && end_slot > sampler_count)
                    sampler_count = end_slot;
                else if (rtype == 2u && space == 3u && end_slot > cbuffer_count)
                    cbuffer_count = end_slot;
            }
        }
        out.space2_samplers = sampler_count;
        out.space3_cbuffers = cbuffer_count;
        return true;
    }
    return false;
}

bool parse_dxil_space2_samplers(const uint8_t* data, size_t size, uint32_t& out_samplers) {
    out_samplers = 0u;
    Psv0Resources psv{};
    if (!parse_dxil_psv0_resources(data, size, psv))
        return false;
    out_samplers = psv.space2_samplers;
    return true;
}

bool validate_dtmat_header(const DtMatHeader& hdr, uint32_t& out_array_bytes) {
    out_array_bytes = 0;
    if (hdr.magic != kDtMatMagic
        || (hdr.version != kDtMatVersionRgba8 && hdr.version != kDtMatVersionBc7))
        return false;
    if (hdr.width < 16u || hdr.width > 2048u || hdr.width != hdr.height)
        return false;
    if ((hdr.width & (hdr.width - 1u)) != 0u)
        return false;
    if (hdr.layers < kDtMatMinLayers || hdr.layers > kDtMatMaxLayers || hdr.array_count != 2u)
        return false;

    uint32_t expected_mips = 1u;
    uint32_t mw = hdr.width;
    uint32_t mh = hdr.height;
    uint64_t one_layer_bytes = 0;
    while (true) {
        one_layer_bytes += static_cast<uint64_t>(dtmat_mip_bytes(mw, mh, hdr.version));
        if (mw == 1u && mh == 1u)
            break;
        if (mw > 1u)
            mw >>= 1;
        if (mh > 1u)
            mh >>= 1;
        ++expected_mips;
    }
    if (hdr.mip_levels != expected_mips)
        return false;
    const uint64_t one_array_bytes = one_layer_bytes * static_cast<uint64_t>(hdr.layers);
    const uint64_t total_bytes = one_array_bytes * static_cast<uint64_t>(hdr.array_count);
    if (total_bytes > (384ull * 1024ull * 1024ull) || total_bytes != hdr.data_bytes)
        return false;
    out_array_bytes = static_cast<uint32_t>(one_array_bytes);
    return true;
}

bool parse_textures_env(const char* value, size_t len, bool& out_disabled) {
    if (!value || len == 0)
        return false;
    const Slice tok = trim_slice(value, len);
    if (tok.len == 0)
        return false;
    char buf[16];
    if (tok.len >= sizeof(buf))
        return false;
    str_copy_n(buf, sizeof(buf), tok.data, tok.len);
    if (str_eq_ci(buf, "0") || str_eq_ci(buf, "off")
        || str_eq_ci(buf, "false") || str_eq_ci(buf, "no")) {
        out_disabled = true;
        return true;
    }
    if (str_eq_ci(buf, "1") || str_eq_ci(buf, "on")
        || str_eq_ci(buf, "true") || str_eq_ci(buf, "yes")) {
        out_disabled = false;
        return true;
    }
    return false;
}

bool parse_textures_config(const char* text, size_t len, bool& out_disabled) {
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
        const Slice val = trim_slice(line.data + eq + 1, line.len - eq - 1);
        char kbuf[32];
        if (key.len == 0 || key.len >= sizeof(kbuf))
            continue;
        str_copy_n(kbuf, sizeof(kbuf), key.data, key.len);
        if (str_eq_ci(kbuf, "textures") || str_eq_ci(kbuf, "dt_textures_enabled")) {
            bool parsed = false;
            if (parse_textures_env(val.data, val.len, parsed)) {
                out_disabled = parsed;
                return true;
            }
        }
    }
    return false;
}

size_t serialize_textures_config(bool disabled, char* out, size_t cap) {
    constexpr char kOn[] = "textures = true\n";
    constexpr char kOff[] = "textures = false\n";
    const char* src = disabled ? kOff : kOn;
    const size_t len = disabled ? (sizeof(kOff) - 1u) : (sizeof(kOn) - 1u);
    if (!out || cap < len + 1u)
        return 0;
    for (size_t i = 0; i < len; ++i)
        out[i] = src[i];
    out[len] = '\0';
    return len;
}

} // namespace dt_mat
