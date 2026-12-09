#include "heavy_core.h"
#include "blue_noise_64.h"

namespace dt_heavy {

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

inline float abs_f(float x) {
    return x < 0.0f ? -x : x;
}

inline float sqrt_f(float x) {
    if (x <= 0.0f)
        return 0.0f;
#if defined(__x86_64__) || defined(_M_X64)
    float r;
    __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
    return r;
#else
    return __builtin_sqrtf(x);
#endif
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

bool slice_eq_ci(Slice s, const char* lit) {
    size_t i = 0;
    while (i < s.len && lit[i] != '\0') {
        if (to_lower(s.data[i]) != to_lower(lit[i]))
            return false;
        ++i;
    }
    return i == s.len && lit[i] == '\0';
}

bool extract_value_token(Slice val, char* out, size_t cap) {
    if (cap == 0 || val.len == 0)
        return false;
    if (val.len >= 2 && val.data[0] == '"' && val.data[val.len - 1] == '"') {
        const size_t inner = val.len - 2;
        if (inner + 1 >= cap)
            return false;
        str_copy_n(out, cap, val.data + 1, inner);
        return true;
    }
    if (val.len + 1 >= cap)
        return false;
    str_copy_n(out, cap, val.data, val.len);
    return true;
}

bool parse_bool_token(const char* tok, bool& out) {
    if (str_eq_ci(tok, "true") || str_eq_ci(tok, "1") || str_eq_ci(tok, "on") || str_eq_ci(tok, "yes")) {
        out = true;
        return true;
    }
    if (str_eq_ci(tok, "false") || str_eq_ci(tok, "0") || str_eq_ci(tok, "off") || str_eq_ci(tok, "no")) {
        out = false;
        return true;
    }
    return false;
}

bool parse_float_token(const char* tok, float& out) {
    if (!tok || tok[0] == '\0')
        return false;
    size_t i = 0;
    bool neg = false;
    if (tok[i] == '-') {
        neg = true;
        ++i;
    } else if (tok[i] == '+') {
        ++i;
    }
    bool saw_digit = false;
    double int_part = 0.0;
    while (tok[i] >= '0' && tok[i] <= '9') {
        saw_digit = true;
        int_part = int_part * 10.0 + static_cast<double>(tok[i] - '0');
        if (int_part > 1e6)
            return false;
        ++i;
    }
    double frac_part = 0.0;
    double frac_scale = 0.1;
    if (tok[i] == '.') {
        ++i;
        while (tok[i] >= '0' && tok[i] <= '9') {
            saw_digit = true;
            frac_part += static_cast<double>(tok[i] - '0') * frac_scale;
            frac_scale *= 0.1;
            ++i;
        }
    }
    if (!saw_digit || tok[i] != '\0')
        return false;
    const double val = neg ? -(int_part + frac_part) : (int_part + frac_part);
    out = static_cast<float>(val);
    return true;
}

bool append_float_2dp(char* out, size_t cap, float val) {
    const float clamped = clamp_strength(val);
    const uint32_t hundredths = static_cast<uint32_t>(clamped * 100.0f + 0.5f);
    const uint32_t whole = hundredths / 100u;
    const uint32_t frac = hundredths % 100u;
    char frac_str[4] = {
        '.',
        static_cast<char>('0' + (frac / 10u)),
        static_cast<char>('0' + (frac % 10u)),
        '\0',
    };
    return str_append_uint(out, cap, whole) && str_append(out, cap, frac_str);
}

inline bool is_default_strengths(const HeavyConfig& c) {
    return abs_f(clamp_strength(c.spec_strength) - 1.0f) < 0.005f
        && abs_f(clamp_strength(c.ao_strength) - 1.0f) < 0.005f
        && abs_f(clamp_strength(c.contact_strength) - 1.0f) < 0.005f
        && abs_f(clamp_strength(c.bounce_strength) - 1.0f) < 0.005f;
}

bool ends_with_ci(const char* s, size_t len, const char* suf, size_t suf_len) {
    if (len < suf_len)
        return false;
    for (size_t i = 0; i < suf_len; ++i) {
        if (to_lower(s[len - suf_len + i]) != to_lower(suf[i]))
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
        if (!str_append(out_path, out_cap, "/")) {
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

GeoBindDecision resolve_geo_binding(uint32_t geo_slot, uint32_t dummy_vopt_slot,
                                    void* slot0_vb, uint32_t slot0_offset,
                                    const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
                                    void* dummy_vb) {
    GeoBindDecision d{};
    if (geo_slot != 0u) {
        void* chosen = dummy_vb;
        uint32_t chosen_off = 0u;
        if (slot0_vb) {
            MeshGeoBinding gb{};
            if (mesh_geo_map.lookup(slot0_vb, gb) && gb.geo_vb) {
                if (slot0_offset == 0u) {
                    chosen = gb.geo_vb;
                    chosen_off = 0u;
                } else if ((slot0_offset % kVertexStrideBytes) == 0u) {
                    const uint32_t vert_off = slot0_offset / kVertexStrideBytes;
                    if (vert_off < gb.vertex_count) {
                        chosen = gb.geo_vb;
                        chosen_off = vert_off * kGeoStrideBytes;
                    }
                }
            }
        }
        if (chosen) {
            d.bind_geo = true;
            d.geo_slot = geo_slot;
            d.geo_buffer = chosen;
            d.geo_offset = chosen_off;
        }
    }
    if (dummy_vopt_slot != 0u && dummy_vb) {
        d.bind_dummy_vopt = true;
        d.dummy_vopt_slot = dummy_vopt_slot;
        d.dummy_vopt_buffer = dummy_vb;
    }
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

void default_config(HeavyConfig& cfg) {
    cfg.quality_scaling = qs_auto;
    apply_preset(cfg, preset_full_heavy);
}

void apply_preset(HeavyConfig& cfg, HeavyPreset preset) {
    switch (preset) {
    case preset_full_heavy:
        cfg.master_enable = 1u;
        cfg.pbr_relight = 1u;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.gtao_mode = gtao_auto;
        cfg.world_mode = world_cohesive_1k;
        cfg.outline_mode = outline_editorial;
        cfg.grass_enable = 1u;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_target_look:
        cfg.master_enable = 1u;
        cfg.pbr_relight = 1u;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.gtao_mode = gtao_auto;
        cfg.world_mode = world_stock;
        cfg.outline_mode = outline_editorial;
        cfg.grass_enable = 0u;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_vehicles_ao:
        cfg.master_enable = 1u;
        cfg.pbr_relight = 1u;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.gtao_mode = gtao_auto;
        cfg.world_mode = world_ground_only;
        cfg.outline_mode = outline_editorial;
        cfg.grass_enable = 0u;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_vehicles_only:
        cfg.master_enable = 1u;
        cfg.pbr_relight = 1u;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.gtao_mode = gtao_off;
        cfg.world_mode = world_stock;
        cfg.outline_mode = outline_stock;
        cfg.grass_enable = 0u;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_off:
        cfg.master_enable = 0u;
        cfg.pbr_relight = 0u;
        cfg.wear_mode = wear_off;
        cfg.glass_enable = 0u;
        cfg.gtao_mode = gtao_off;
        cfg.world_mode = world_stock;
        cfg.outline_mode = outline_stock;
        cfg.grass_enable = 0u;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_custom:
    default:
        break;
    }
}

HeavyPreset detect_preset(const HeavyConfig& c) {
    if (c.master_enable == 0u)
        return preset_off;
    if (!is_default_strengths(c))
        return preset_custom;
    if (c.pbr_relight == 1u && c.wear_mode == wear_standard && c.glass_enable == 1u
        && c.gtao_mode == gtao_auto && c.world_mode == world_cohesive_1k
        && c.outline_mode == outline_editorial && c.grass_enable == 1u) {
        return preset_full_heavy;
    }
    if (c.pbr_relight == 1u && c.wear_mode == wear_standard && c.glass_enable == 1u
        && c.gtao_mode == gtao_auto && c.world_mode == world_stock
        && c.outline_mode == outline_editorial && c.grass_enable == 0u) {
        return preset_target_look;
    }
    if (c.pbr_relight == 1u && c.wear_mode == wear_standard && c.glass_enable == 1u
        && c.gtao_mode == gtao_auto && c.world_mode == world_ground_only
        && c.outline_mode == outline_editorial && c.grass_enable == 0u) {
        return preset_vehicles_ao;
    }
    if (c.pbr_relight == 1u && c.wear_mode == wear_standard && c.glass_enable == 1u
        && c.gtao_mode == gtao_off && c.world_mode == world_stock
        && c.outline_mode == outline_stock && c.grass_enable == 0u) {
        return preset_vehicles_only;
    }
    return preset_custom;
}

LookDistances default_look_distances(uint32_t quality) {
    constexpr LookDistances kStock[4] = {
        {25.0f,  60.0f, 1.0f, 0.5f}, // Low
        {40.0f,  90.0f, 1.0f, 1.0f}, // Medium
        {60.0f, 135.0f, 2.0f, 2.0f}, // High
        {60.0f, 135.0f, 4.0f, 2.0f}, // Ultra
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

HeavyParams build_heavy_params(const HeavyConfig& cfg, uint32_t live_quality, const LookDistances& look) {
    constexpr float kWorldFadeNear[4] = {45.0f, 65.0f, 85.0f, 105.0f};
    constexpr float kWorldFadeFar[4]  = {110.0f, 160.0f, 210.0f, 260.0f};
    constexpr float kHexLodNear[4]    = {0.0f, 35.0f, 65.0f, 95.0f};
    constexpr float kHexLodFar[4]     = {0.0f, 55.0f, 95.0f, 140.0f};
    constexpr float kWearFadeFar[4]   = {36.0f, 52.0f, 72.0f, 88.0f};

    const uint32_t q = effective_quality_tier(cfg, live_quality);
    LookDistances ld = sanitize_look_distances(look, q);
    if (cfg.quality_scaling == qs_ultra) {
        const LookDistances u = default_look_distances(3u);
        if (ld.grass_near < u.grass_near) ld.grass_near = u.grass_near;
        if (ld.grass_radius < u.grass_radius) ld.grass_radius = u.grass_radius;
        if (ld.clods_reach < u.clods_reach) ld.clods_reach = u.clods_reach;
    }
    float particle_far = ld.clods_reach * 40.0f * 1.75f;
    if (particle_far < 35.0f) particle_far = 35.0f;
    if (particle_far > 180.0f) particle_far = 180.0f;

    HeavyParams p{};
    p.world_fade_near = kWorldFadeNear[q];
    p.world_fade_far = kWorldFadeFar[q];
    p.hex_lod_near = kHexLodNear[q];
    p.hex_lod_far = kHexLodFar[q];
    p.grass_fade_near = ld.grass_near;
    p.grass_fade_far = ld.grass_radius;
    p.wear_fade_far = kWearFadeFar[q];
    p.particle_fade_far = particle_far;

    if (cfg.master_enable == 0u) {
        p.master_enable = 0.0f;
        p.wear_strength = 0.0f;
        p.glass_strength = 0.0f;
        p.pbr_relight = 0.0f;
        p.world_strength = 0.0f;
        p.outline_interior = 1.0f;
        p.spec_strength = 1.0f;
        p.grass_strength = 0.0f;
        return p;
    }
    p.master_enable = 1.0f;
    switch (cfg.wear_mode) {
    case wear_off:      p.wear_strength = 0.0f;  break;
    case wear_subtle:   p.wear_strength = 0.55f; break;
    case wear_heavy:    p.wear_strength = 1.45f; break;
    case wear_standard:
    default:            p.wear_strength = 1.0f;  break;
    }
    p.glass_strength = cfg.glass_enable ? 1.0f : 0.0f;
    p.pbr_relight = cfg.pbr_relight ? 1.0f : 0.0f;
    p.world_strength = (cfg.world_mode == world_stock) ? 0.0f : 1.0f;
    p.outline_interior = is_outline_polish_active(cfg, live_quality) ? 0.45f : 1.0f;
    p.spec_strength = clamp_strength(cfg.spec_strength);
    p.grass_strength = cfg.grass_enable ? 1.0f : 0.0f;
    return p;
}

HeavyParams build_heavy_params(const HeavyConfig& cfg) {
    return build_heavy_params(cfg, 3u, default_look_distances(3u));
}

void format_strength_label(float strength, char* out, size_t cap) {
    if (!out || cap == 0u)
        return;
    const float v = clamp_strength(strength);
    if (v < 0.005f) {
        str_copy(out, cap, "Off (0%)");
    } else if (abs_f(v - 0.50f) < 0.005f) {
        str_copy(out, cap, "Low (50%)");
    } else if (abs_f(v - 1.00f) < 0.005f) {
        str_copy(out, cap, "Standard (100%)");
    } else if (abs_f(v - 1.50f) < 0.005f) {
        str_copy(out, cap, "Strong (150%)");
    } else {
        const uint32_t pct = static_cast<uint32_t>(v * 100.0f + 0.5f);
        str_copy(out, cap, "Custom (");
        str_append_uint(out, cap, pct);
        str_append(out, cap, "%)");
    }
}

const char* preset_label(HeavyPreset preset) {
    switch (preset) {
    case preset_full_heavy:    return "Full Heavy";
    case preset_target_look:   return "Target Look (Stock Foliage)";
    case preset_vehicles_ao:   return "Vehicles + AO";
    case preset_vehicles_only: return "Vehicles Only";
    case preset_off:           return "Off (Stock)";
    case preset_custom:
    default:                   return "Custom";
    }
}

const char* gtao_mode_label(GtaoMode mode) {
    switch (mode) {
    case gtao_off:   return "Off";
    case gtao_high:  return "High (Half-Res)";
    case gtao_ultra: return "Ultra (Full-Res)";
    case gtao_auto:  return "Auto (Follow Graphics)";
    case gtao_fast:
    default:         return "Fast (Half-Res)";
    }
}

const char* gtao_mode_token(GtaoMode mode) {
    switch (mode) {
    case gtao_off:   return "off";
    case gtao_high:  return "high";
    case gtao_ultra: return "ultra";
    case gtao_auto:  return "auto";
    case gtao_fast:
    default:         return "fast";
    }
}

const char* wear_mode_label(WearMode mode) {
    switch (mode) {
    case wear_off:    return "Off";
    case wear_subtle: return "Subtle";
    case wear_heavy:  return "Heavy";
    case wear_standard:
    default:          return "Standard";
    }
}

const char* wear_mode_token(WearMode mode) {
    switch (mode) {
    case wear_off:    return "off";
    case wear_subtle: return "subtle";
    case wear_heavy:  return "heavy";
    case wear_standard:
    default:          return "standard";
    }
}

const char* world_mode_label(WorldMode mode) {
    switch (mode) {
    case world_ground_only: return "Ground Only";
    case world_stock:       return "Stock World";
    case world_cohesive_1k:
    default:                return "Cohesive 1K";
    }
}

const char* world_mode_token(WorldMode mode) {
    switch (mode) {
    case world_ground_only: return "ground_only";
    case world_stock:       return "stock";
    case world_cohesive_1k:
    default:                return "cohesive_1k";
    }
}

const char* outline_mode_label(OutlineMode mode) {
    return (mode == outline_editorial) ? "Editorial" : "Stock";
}

const char* outline_mode_token(OutlineMode mode) {
    return (mode == outline_editorial) ? "editorial" : "stock";
}

const char* quality_scaling_label(QualityScalingMode mode) {
    return (mode == qs_ultra) ? "Full (Ultra)" : "Auto (Follow Graphics)";
}

const char* quality_scaling_token(QualityScalingMode mode) {
    return (mode == qs_ultra) ? "ultra" : "auto";
}

bool parse_heavy_env_token(const char* value, size_t len, HeavyConfig& out_cfg) {
    if (!value || len == 0)
        return false;
    const Slice tok = trim_slice(value, len);
    if (tok.len == 0 || tok.len >= 32u)
        return false;
    char buf[32];
    str_copy_n(buf, sizeof(buf), tok.data, tok.len);
    if (str_eq_ci(buf, "full") || str_eq_ci(buf, "full_heavy") || str_eq_ci(buf, "heavy") || str_eq_ci(buf, "on")) {
        apply_preset(out_cfg, preset_full_heavy);
        return true;
    }
    if (str_eq_ci(buf, "target") || str_eq_ci(buf, "target_look")) {
        apply_preset(out_cfg, preset_target_look);
        return true;
    }
    if (str_eq_ci(buf, "vehicles_ao") || str_eq_ci(buf, "vehicles+ao")) {
        apply_preset(out_cfg, preset_vehicles_ao);
        return true;
    }
    if (str_eq_ci(buf, "vehicles") || str_eq_ci(buf, "vehicles_only")) {
        apply_preset(out_cfg, preset_vehicles_only);
        return true;
    }
    if (str_eq_ci(buf, "off") || str_eq_ci(buf, "stock") || str_eq_ci(buf, "0") || str_eq_ci(buf, "false")) {
        apply_preset(out_cfg, preset_off);
        return true;
    }
    return false;
}

bool parse_heavy_config(const char* text, size_t len, HeavyConfig& cfg) {
    if (!text || len == 0)
        return false;
    bool parsed_any = false;
    bool saw_world = false;
    bool saw_grass = false;
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n' && text[eol] != '\r')
            ++eol;
        const Slice line = strip_comment(text + pos, eol - pos);
        pos = eol;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r'))
            ++pos;
        if (line.len == 0 || line.data[0] == '[')
            continue;
        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1u, line.len - eq - 1u);
        char vbuf[32];
        if (!extract_value_token(val, vbuf, sizeof(vbuf)))
            continue;

        bool bval = false;
        if (slice_eq_ci(key, "master") || slice_eq_ci(key, "master_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.master_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "pbr_relight") || slice_eq_ci(key, "vehicle_pbr")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.pbr_relight = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "glass") || slice_eq_ci(key, "glass_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.glass_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "wear") || slice_eq_ci(key, "edge_wear")) {
            if (str_eq_ci(vbuf, "off")) { cfg.wear_mode = wear_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "subtle")) { cfg.wear_mode = wear_subtle; parsed_any = true; }
            else if (str_eq_ci(vbuf, "standard")) { cfg.wear_mode = wear_standard; parsed_any = true; }
            else if (str_eq_ci(vbuf, "heavy")) { cfg.wear_mode = wear_heavy; parsed_any = true; }
        } else if (slice_eq_ci(key, "gtao") || slice_eq_ci(key, "gtao_mode")) {
            if (str_eq_ci(vbuf, "off")) { cfg.gtao_mode = gtao_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "fast")) { cfg.gtao_mode = gtao_fast; parsed_any = true; }
            else if (str_eq_ci(vbuf, "high")) { cfg.gtao_mode = gtao_high; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra")) { cfg.gtao_mode = gtao_ultra; parsed_any = true; }
            else if (str_eq_ci(vbuf, "auto")) { cfg.gtao_mode = gtao_auto; parsed_any = true; }
        } else if (slice_eq_ci(key, "quality_scaling") || slice_eq_ci(key, "quality_scale")) {
            if (str_eq_ci(vbuf, "auto")) { cfg.quality_scaling = qs_auto; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra") || str_eq_ci(vbuf, "full")) { cfg.quality_scaling = qs_ultra; parsed_any = true; }
        } else if (slice_eq_ci(key, "world") || slice_eq_ci(key, "world_mode")) {
            if (str_eq_ci(vbuf, "cohesive_1k") || str_eq_ci(vbuf, "cohesive") || str_eq_ci(vbuf, "1k")) {
                cfg.world_mode = world_cohesive_1k;
                saw_world = true;
                parsed_any = true;
            } else if (str_eq_ci(vbuf, "ground_only") || str_eq_ci(vbuf, "ground")) {
                cfg.world_mode = world_ground_only;
                saw_world = true;
                parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off")) {
                cfg.world_mode = world_stock;
                saw_world = true;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "grass") || slice_eq_ci(key, "grass_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.grass_enable = bval ? 1u : 0u;
                saw_grass = true;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "outline") || slice_eq_ci(key, "outline_mode")) {
            if (str_eq_ci(vbuf, "editorial") || str_eq_ci(vbuf, "polish")) {
                cfg.outline_mode = outline_editorial;
                parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock")) {
                cfg.outline_mode = outline_stock;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "spec_strength") || slice_eq_ci(key, "specular_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) {
                cfg.spec_strength = clamp_strength(fval);
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "ao_strength") || slice_eq_ci(key, "gtao_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) {
                cfg.ao_strength = clamp_strength(fval);
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "contact_strength") || slice_eq_ci(key, "contact_shadow_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) {
                cfg.contact_strength = clamp_strength(fval);
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "bounce_strength") || slice_eq_ci(key, "color_bounce_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) {
                cfg.bounce_strength = clamp_strength(fval);
                parsed_any = true;
            }
        }
    }
    // Backward compatibility: older dt_heavy_shaders.toml files coupled grass to world=cohesive_1k.
    if (saw_world && !saw_grass)
        cfg.grass_enable = (cfg.world_mode == world_cohesive_1k) ? 1u : 0u;
    return parsed_any;
}

size_t serialize_heavy_config(const HeavyConfig& cfg, char* out, size_t cap) {
    if (!out || cap == 0)
        return 0;
    out[0] = '\0';
    if (!str_append(out, cap, "# Dirt Town Heavy Shaders & Materials configuration\n\n[heavy_shaders]\n")
        || !str_append(out, cap, "master = ") || !str_append(out, cap, cfg.master_enable ? "true\n" : "false\n")
        || !str_append(out, cap, "pbr_relight = ") || !str_append(out, cap, cfg.pbr_relight ? "true\n" : "false\n")
        || !str_append(out, cap, "wear = \"") || !str_append(out, cap, wear_mode_token(cfg.wear_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "glass = ") || !str_append(out, cap, cfg.glass_enable ? "true\n" : "false\n")
        || !str_append(out, cap, "gtao = \"") || !str_append(out, cap, gtao_mode_token(cfg.gtao_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "world = \"") || !str_append(out, cap, world_mode_token(cfg.world_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "grass = ") || !str_append(out, cap, cfg.grass_enable ? "true\n" : "false\n")
        || !str_append(out, cap, "outline = \"") || !str_append(out, cap, outline_mode_token(cfg.outline_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "quality_scaling = \"") || !str_append(out, cap, quality_scaling_token(cfg.quality_scaling)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "spec_strength = ") || !append_float_2dp(out, cap, cfg.spec_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "ao_strength = ") || !append_float_2dp(out, cap, cfg.ao_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "contact_strength = ") || !append_float_2dp(out, cap, cfg.contact_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "bounce_strength = ") || !append_float_2dp(out, cap, cfg.bounce_strength) || !str_append(out, cap, "\n")) {
        return 0;
    }
    return str_len(out);
}

HeavyShaderGroup classify_shader_stem(const char* stem) {
    if (!stem || stem[0] == '\0')
        return hgrp_none;
    if (str_eq_ci(stem, "outline_fs"))
        return hgrp_outline;
    if (str_eq_ci(stem, "mesh_vs") || str_eq_ci(stem, "part_vs")
        || str_eq_ci(stem, "skin_vs") || str_eq_ci(stem, "tube_vs")
        || str_eq_ci(stem, "mesh_fs") || str_eq_ci(stem, "mesh_fade_fs")
        || str_eq_ci(stem, "mesh_paint_fs") || str_eq_ci(stem, "mesh_paint_fade_fs")
        || str_eq_ci(stem, "mesh_glass_paint_fs") || str_eq_ci(stem, "mesh_glass_paint_over_fs")
        || str_eq_ci(stem, "part_fs") || str_eq_ci(stem, "part_fade_fs")
        || str_eq_ci(stem, "skin_tex_fs") || str_eq_ci(stem, "skin_tex_fade_fs")) {
        return hgrp_vehicle;
    }
    if (str_eq_ci(stem, "terrain_fs") || str_eq_ci(stem, "terrain_fs_sheet")
        || str_eq_ci(stem, "terrain_culvert_fs") || str_eq_ci(stem, "rock_fs")
        || str_eq_ci(stem, "sheet_fs") || str_eq_ci(stem, "clod_vs")
        || str_eq_ci(stem, "clod_fs") || str_eq_ci(stem, "clump_vs")
        || str_eq_ci(stem, "grain_vs") || str_eq_ci(stem, "grain_fs")
        || str_eq_ci(stem, "g_grain_fs") || str_eq_ci(stem, "dust_fs")) {
        return hgrp_ground;
    }
    if (str_eq_ci(stem, "tree_fs") || str_eq_ci(stem, "tree_fade_fs")
        || str_eq_ci(stem, "log_fs")) {
        return hgrp_foliage;
    }
    if (str_eq_ci(stem, "grass_vs") || str_eq_ci(stem, "grass_fs")
        || str_eq_ci(stem, "grass_tuft_fs")) {
        return hgrp_grass;
    }
    return hgrp_none;
}

bool should_override_shader_stem(const HeavyConfig& cfg, const char* stem) {
    switch (classify_shader_stem(stem)) {
    case hgrp_vehicle:
    case hgrp_outline:
        // Always load patched vehicle + outline shaders so cb3 HeavyParams toggles instantaneously!
        return true;
    case hgrp_ground:
        return cfg.world_mode == world_cohesive_1k || cfg.world_mode == world_ground_only;
    case hgrp_foliage:
        return cfg.world_mode == world_cohesive_1k;
    case hgrp_grass:
        // grass_vs alters vertex geometry (360-deg tuft splay + gravity bow) and does not read
        // cb3 HeavyParams, so gate override on both master_enable and grass_enable and reload cleanly.
        return cfg.master_enable != 0u && cfg.grass_enable != 0u;
    case hgrp_none:
    default:
        return false;
    }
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

bool resolve_heavy_shader_override(const HeavyConfig& cfg, const char* mod_dir,
                                   const char* stock_path,
                                   char* out_path, size_t out_cap,
                                   FileExistsFn file_exists, void* ctx) {
    if (!mod_dir || mod_dir[0] == '\0' || !stock_path || !out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    char stem[kMaxNameLen];
    if (!extract_shader_stem(stock_path, stem, sizeof(stem)))
        return false;
    if (!should_override_shader_stem(cfg, stem))
        return false;
    char rel[kMaxNameLen + 24u];
    str_copy(rel, sizeof(rel), "shaders/");
    if (!str_append(rel, sizeof(rel), stem) || !str_append(rel, sizeof(rel), ".dxil"))
        return false;
    if (append_joined_path(mod_dir, rel, out_path, out_cap) && file_exists(out_path, ctx))
        return true;
    out_path[0] = '\0';
    return false;
}

bool resolve_heavy_atlas_path(const char* mod_dir, const char* game_dir,
                              char* out_path, size_t out_cap,
                              FileExistsFn file_exists, void* ctx) {
    if (!out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    if (mod_dir && mod_dir[0] != '\0') {
        if (append_joined_path(mod_dir, "materials.dtmat", out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
    }
    if (game_dir && game_dir[0] != '\0') {
        if (append_joined_path(game_dir, "materials.dtmat", out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
    }
    out_path[0] = '\0';
    return false;
}

bool parse_dxil_psv0_resources(const uint8_t* dxbc, size_t size, Psv0Resources& out) {
    out = {0u, 0u};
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
        uint32_t cbuffer_count = 0u;
        for (uint32_t r = 0; r < res_count; ++r) {
            const uint8_t* entry = psv + table_off + static_cast<size_t>(r) * res_entry_size;
            const uint32_t rtype = read_u32_le(entry + 0u);
            const uint32_t space = read_u32_le(entry + 4u);
            const uint32_t lo = read_u32_le(entry + 8u);
            const uint32_t hi = read_u32_le(entry + 12u);
            // PSVResourceType: 1 = Sampler, 2 = CBV.
            if (rtype == 1u && space == 2u && hi >= lo && hi < 64u) {
                if (hi + 1u > sampler_count)
                    sampler_count = hi + 1u;
            } else if (rtype == 2u && space == 3u && hi >= lo && hi < 16u) {
                if (hi + 1u > cbuffer_count)
                    cbuffer_count = hi + 1u;
            }
        }
        out.space2_samplers = sampler_count;
        out.space3_cbuffers = cbuffer_count;
        return true;
    }
    return false;
}

bool detect_vs_geo_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out) {
    out = {0u, 0u, 0u, 0u, 0u, 0u};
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

        // Patched part_vs: SV_InstanceID + FLOAT32 TEXCOORD6 & TEXCOORD7 (geo slot 3);
        // optionally also declares FLOAT32 TEXCOORD4 & TEXCOORD5 (vopt slot 2).
        if (has_instance_id && (texcoord_mask & 0xC0u) == 0xC0u
            && tc_comp_type[6] == 3u && tc_comp_type[7] == 3u) {
            out.geo_slot = 3u;
            out.geo_attr0_loc = 6u;
            out.geo_attr1_loc = 7u;
            if ((texcoord_mask & 0x30u) == 0x30u && tc_comp_type[4] == 3u && tc_comp_type[5] == 3u) {
                out.vopt_slot = 2u;
                out.vopt_uv_loc = 4u;
                out.vopt_tan_loc = 5u;
            }
            return true;
        }

        // Patched mesh_vs: no SV_InstanceID + FLOAT32 TEXCOORD5 & TEXCOORD6 (geo slot 2);
        // optionally also declares FLOAT32 TEXCOORD3 & TEXCOORD4 (vopt slot 1).
        // Checking bits 5 & 6 excludes stock skin_vs / skin_shadow_vs (which only have TEXCOORD0..4).
        if (!has_instance_id && (texcoord_mask & 0x60u) == 0x60u
            && tc_comp_type[5] == 3u && tc_comp_type[6] == 3u) {
            out.geo_slot = 2u;
            out.geo_attr0_loc = 5u;
            out.geo_attr1_loc = 6u;
            if ((texcoord_mask & 0x18u) == 0x18u && tc_comp_type[3] == 3u && tc_comp_type[4] == 3u) {
                out.vopt_slot = 1u;
                out.vopt_uv_loc = 3u;
                out.vopt_tan_loc = 4u;
            }
            return true;
        }

        return false;
    }
    return false;
}

bool extend_vertex_input_state_geo(const SdlVertexBufferDesc* src_vbs, uint32_t src_vb_count,
                                   const SdlVertexAttribute* src_attrs, uint32_t src_attr_count,
                                   const VsGeoLayout& layout, bool include_dummy_vopt_slot,
                                   SdlVertexBufferDesc (&dst_vbs)[kMaxPipelineVbs], uint32_t& dst_vb_count,
                                   SdlVertexAttribute (&dst_attrs)[kMaxPipelineAttrs], uint32_t& dst_attr_count) {
    dst_vb_count = 0u;
    dst_attr_count = 0u;
    if (layout.geo_slot == 0u)
        return false;
    if ((src_vb_count > 0u && !src_vbs) || (src_attr_count > 0u && !src_attrs))
        return false;

    bool has_vopt_already = false;
    for (uint32_t i = 0; i < src_vb_count; ++i) {
        if (src_vbs[i].slot == layout.geo_slot)
            return false;
        if (layout.vopt_slot != 0u && src_vbs[i].slot == layout.vopt_slot)
            has_vopt_already = true;
    }
    for (uint32_t i = 0; i < src_attr_count; ++i) {
        if (src_attrs[i].location == layout.geo_attr0_loc || src_attrs[i].location == layout.geo_attr1_loc)
            return false;
        if (layout.vopt_slot != 0u
            && (src_attrs[i].location == layout.vopt_uv_loc || src_attrs[i].location == layout.vopt_tan_loc)) {
            has_vopt_already = true;
        }
    }

    const bool add_vopt = include_dummy_vopt_slot && layout.vopt_slot != 0u && !has_vopt_already;
    const uint32_t extra_vbs = add_vopt ? 2u : 1u;
    const uint32_t extra_attrs = add_vopt ? 4u : 2u;
    if (src_vb_count + extra_vbs > kMaxPipelineVbs || src_attr_count + extra_attrs > kMaxPipelineAttrs)
        return false;

    for (uint32_t i = 0; i < src_vb_count; ++i)
        dst_vbs[i] = src_vbs[i];
    for (uint32_t i = 0; i < src_attr_count; ++i)
        dst_attrs[i] = src_attrs[i];

    uint32_t vb_n = src_vb_count;
    uint32_t attr_n = src_attr_count;

    if (add_vopt) {
        dst_vbs[vb_n++] = {layout.vopt_slot, 8u, kSdlVertexInputRateVertex, 0u};
        dst_attrs[attr_n++] = {layout.vopt_uv_loc, layout.vopt_slot, kSdlVertexFmtUshort2Norm, 0u};
        dst_attrs[attr_n++] = {layout.vopt_tan_loc, layout.vopt_slot, kSdlVertexFmtByte4Norm, 4u};
    }

    dst_vbs[vb_n++] = {layout.geo_slot, kGeoStrideBytes, kSdlVertexInputRateVertex, 0u};
    dst_attrs[attr_n++] = {layout.geo_attr0_loc, layout.geo_slot, kSdlVertexFmtUbyte4Norm, 0u};
    dst_attrs[attr_n++] = {layout.geo_attr1_loc, layout.geo_slot, kSdlVertexFmtByte4Norm, 4u};

    dst_vb_count = vb_n;
    dst_attr_count = attr_n;
    return true;
}

bool validate_dtmat_header(const DtMatHeader& hdr, uint32_t& out_array_bytes) {
    out_array_bytes = 0u;
    if (hdr.magic != kDtMatMagic
        || (hdr.version != kDtMatVersionRgba8 && hdr.version != kDtMatVersionBc7)) {
        return false;
    }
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

GtaoCameraParams extract_view_proj_params(const float* view_cb) {
    GtaoCameraParams out{};
    if (!view_cb)
        return out;

    // View_0 layout (verified from stock shader DXIL):
    //   [0..15]  : column_major float4x4 viewProj_0
    //   [48..63] : column_major float4x4 view_0
    //   [72..75] : float4 light_0 (xyz points towards sun in world space)
    const float* vp = view_cb;
    const float* v = view_cb + 48;

    auto m = [](const float* mat, int row, int col) -> float {
        return mat[4 * col + row];
    };

    // Since view_0 upper-3x3 R is orthonormal, P = VP * V^-1 has:
    //   P[r][c] = sum_{k=0..2} VP[r][k] * R[c][k]
    const float p00 = m(vp, 0, 0) * m(v, 0, 0) + m(vp, 0, 1) * m(v, 0, 1) + m(vp, 0, 2) * m(v, 0, 2);
    const float p11 = m(vp, 1, 0) * m(v, 1, 0) + m(vp, 1, 1) * m(v, 1, 1) + m(vp, 1, 2) * m(v, 1, 2);
    const float p02 = m(vp, 0, 0) * m(v, 2, 0) + m(vp, 0, 1) * m(v, 2, 1) + m(vp, 0, 2) * m(v, 2, 2);
    const float p12 = m(vp, 1, 0) * m(v, 2, 0) + m(vp, 1, 1) * m(v, 2, 1) + m(vp, 1, 2) * m(v, 2, 2);

    if (abs_f(p00) < 1e-4f || abs_f(p11) < 1e-4f)
        return out;

    out.p00 = p00;
    out.p11 = p11;
    out.p02 = p02;
    out.p12 = p12;
    out.inv_p00 = 1.0f / p00;
    out.inv_p11 = 1.0f / p11;
    out.p02_over_p00 = p02 / p00;
    out.p12_over_p11 = p12 / p11;

    float lx = view_cb[72];
    float ly = view_cb[73];
    float lz = view_cb[74];
    const float llen = sqrt_f(lx * lx + ly * ly + lz * lz);
    if (llen > 1e-5f) {
        const float inv_l = 1.0f / llen;
        lx *= inv_l;
        ly *= inv_l;
        lz *= inv_l;
    } else {
        lx = 0.4f;
        ly = 0.8f;
        lz = 0.4472136f;
    }

    float vx = m(v, 0, 0) * lx + m(v, 0, 1) * ly + m(v, 0, 2) * lz;
    float vy = m(v, 1, 0) * lx + m(v, 1, 1) * ly + m(v, 1, 2) * lz;
    float vz = m(v, 2, 0) * lx + m(v, 2, 1) * ly + m(v, 2, 2) * lz;
    const float vlen = sqrt_f(vx * vx + vy * vy + vz * vz);
    if (vlen > 1e-5f) {
        const float inv_v = 1.0f / vlen;
        vx *= inv_v;
        vy *= inv_v;
        vz *= inv_v;
    } else {
        vx = 0.0f;
        vy = 0.70710678f;
        vz = 0.70710678f;
    }
    out.sun_view[0] = vx;
    out.sun_view[1] = vy;
    out.sun_view[2] = vz;
    out.valid = true;
    return out;
}

void generate_blue_noise_64x64_rgba8(uint8_t* out_rgba, size_t out_bytes) {
    if (!out_rgba || out_bytes < 64u * 64u * 4u)
        return;
    // True 64x64 2-channel toroidal void-and-cluster blue-noise LUT (Ulichney 1993, sigma=1.9).
    for (uint32_t i = 0; i < 64u * 64u; ++i) {
        out_rgba[i * 4u + 0u] = kBlueNoise64[i * 2u + 0u];
        out_rgba[i * 4u + 1u] = kBlueNoise64[i * 2u + 1u];
        out_rgba[i * 4u + 2u] = 0u;
        out_rgba[i * 4u + 3u] = 255u;
    }
}

void PassBindTracker::clear() {
    clock = 0u;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i)
        slots[i] = {nullptr, 0u, 0u, nullptr, 0u, 0u};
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
    slots[victim] = {pass, 0u, 0u, nullptr, 0u, clock};
    return &slots[victim];
}

void PassBindTracker::on_begin_render_pass(void* pass) {
    if (!pass)
        return;
    PassBindState* st = touch_pass(pass);
    if (st) {
        st->geo_slot = 0u;
        st->dummy_vopt_slot = 0u;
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

GeoBindDecision PassBindTracker::on_bind_pipeline(
    void* pass, uint32_t geo_slot, uint32_t dummy_vopt_slot,
    const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
    void* dummy_vb) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return {};
    st->geo_slot = geo_slot;
    st->dummy_vopt_slot = dummy_vopt_slot;
    if (geo_slot == 0u && dummy_vopt_slot == 0u)
        return {};
    return resolve_geo_binding(geo_slot, dummy_vopt_slot, st->slot0_vb, st->slot0_offset,
                               mesh_geo_map, dummy_vb);
}

GeoBindDecision PassBindTracker::on_bind_slot0_vb(
    void* pass, void* slot0_vb, uint32_t slot0_offset,
    const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
    void* dummy_vb) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return {};
    st->slot0_vb = slot0_vb;
    st->slot0_offset = slot0_offset;
    if (st->geo_slot == 0u && st->dummy_vopt_slot == 0u)
        return {};
    return resolve_geo_binding(st->geo_slot, st->dummy_vopt_slot, st->slot0_vb, st->slot0_offset,
                               mesh_geo_map, dummy_vb);
}

} // namespace dt_heavy
