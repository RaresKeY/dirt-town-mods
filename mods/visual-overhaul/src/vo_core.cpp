#include "vo_core.h"
#include "blue_noise_64.h"

namespace dt_vo {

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
        size_t pos = 0;
        for (size_t i = 1; i + 1 < val.len; ++i) {
            char c = val.data[i];
            if (c == '\\' && i + 2 < val.len) {
                ++i;
                const char esc = val.data[i];
                if (esc == 'n') c = '\n';
                else if (esc == 't') c = '\t';
                else if (esc == 'r') c = '\r';
                else c = esc;
            }
            if (pos + 1 >= cap)
                return false;
            out[pos++] = c;
        }
        out[pos] = '\0';
        return true;
    }
    if (val.len + 1 > cap)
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

bool parse_int_token(const char* tok, int32_t& out) {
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
    if (tok[i] < '0' || tok[i] > '9')
        return false;
    int64_t val = 0;
    while (tok[i] >= '0' && tok[i] <= '9') {
        val = val * 10 + (tok[i] - '0');
        if (val > 1000000000LL)
            return false;
        ++i;
    }
    if (tok[i] != '\0')
        return false;
    out = static_cast<int32_t>(neg ? -val : val);
    return true;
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

inline bool float_near(float a, float b) {
    return abs_f(a - b) < 0.005f;
}

inline bool is_default_strengths(const VisualConfig& c) {
    return float_near(clamp_strength(c.spec_strength), 1.0f)
        && float_near(clamp_strength(c.ao_strength), 1.0f)
        && float_near(clamp_strength(c.contact_strength), 1.0f)
        && float_near(clamp_strength(c.bounce_strength), 1.0f);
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

bool contains_ci(const char* s, size_t len, const char* needle, size_t needle_len) {
    if (needle_len == 0 || len < needle_len)
        return false;
    for (size_t i = 0; i + needle_len <= len; ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle_len; ++j) {
            if (to_lower(s[i + j]) != to_lower(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok)
            return true;
    }
    return false;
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

struct EffectiveLanes {
    ShaderLane vehicle;
    ShaderLane outline;
    ShaderLane ground;
    ShaderLane particles;
    ShaderLane foliage;
    ShaderLane grass_vs;
    ShaderLane grass_fs;
};

EffectiveLanes compute_effective_lanes(const VisualConfig& cfg) {
    EffectiveLanes el{};
    if (cfg.master_enable == 0u)
        return el;

    if (cfg.vehicles == veh_heavy) el.vehicle = lane_heavy;
    else if (cfg.vehicles == veh_clean) el.vehicle = lane_clean;

    if (cfg.outline_mode == outline_editorial) el.outline = lane_heavy;

    if (cfg.ground == ground_pbr) el.ground = lane_heavy;
    else if (cfg.ground == ground_procedural) el.ground = lane_procedural;

    if (cfg.particles == part_pbr) el.particles = lane_heavy;
    else if (cfg.particles == part_procedural) el.particles = lane_procedural;

    if (cfg.foliage == foliage_pbr) el.foliage = lane_heavy;

    if (cfg.grass == grass_v5_blades) {
        el.grass_vs = lane_heavy;
        el.grass_fs = lane_heavy;
    } else if (cfg.grass == grass_tileable) {
        el.grass_vs = lane_stock;
        el.grass_fs = lane_clean;
    }
    // grass_stock and grass_hidden both stay on lane_stock (zero shader reload on Stock <-> Hidden!).
    return el;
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

bool pack_comes_before(const ExternalPackEntry& a, const ExternalPackEntry& b) {
    if (a.priority != b.priority)
        return a.priority > b.priority;
    return str_cmp_ci(a.id, b.id) < 0;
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

int str_cmp_ci(const char* a, const char* b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        const char la = to_lower(a[i]);
        const char lb = to_lower(b[i]);
        if (la != lb)
            return static_cast<unsigned char>(la) - static_cast<unsigned char>(lb);
        ++i;
    }
    return static_cast<unsigned char>(to_lower(a[i])) - static_cast<unsigned char>(to_lower(b[i]));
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

bool is_skipped_plugin_dir(const char* dir_id) {
    if (!dir_id || dir_id[0] == '\0')
        return true;
    return str_eq_ci(dir_id, "materials")
        || str_eq_ci(dir_id, "heavy-shaders")
        || str_eq_ci(dir_id, "vehicle-optimization")
        || str_eq_ci(dir_id, "visual-overhaul");
}

void default_config(VisualConfig& cfg) {
    cfg.quality_scaling = qs_auto;
    apply_preset(cfg, preset_full_heavy);
}

void apply_preset(VisualConfig& cfg, VisualPreset preset) {
    switch (preset) {
    case preset_full_heavy:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_heavy;
        cfg.ground = ground_pbr;
        cfg.particles = part_pbr;
        cfg.foliage = foliage_pbr;
        cfg.grass = grass_v5_blades;
        cfg.gtao_mode = gtao_auto;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.outline_mode = outline_editorial;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_clean_1k:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_clean;
        cfg.ground = ground_pbr;
        cfg.particles = part_pbr;
        cfg.foliage = foliage_pbr;
        cfg.grass = grass_v5_blades;
        cfg.gtao_mode = gtao_off;
        cfg.wear_mode = wear_off;
        cfg.glass_enable = 0u;
        cfg.outline_mode = outline_stock;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_target_look:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_heavy;
        cfg.ground = ground_pbr;
        cfg.particles = part_pbr;
        cfg.foliage = foliage_pbr;
        cfg.grass = grass_v5_blades;
        cfg.gtao_mode = gtao_high;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.outline_mode = outline_editorial;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_vehicles_ao:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_heavy;
        cfg.ground = ground_stock;
        cfg.particles = part_stock;
        cfg.foliage = foliage_stock;
        cfg.grass = grass_stock;
        cfg.gtao_mode = gtao_auto;
        cfg.wear_mode = wear_standard;
        cfg.glass_enable = 1u;
        cfg.outline_mode = outline_editorial;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_procedural:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_stock;
        cfg.ground = ground_procedural;
        cfg.particles = part_procedural;
        cfg.foliage = foliage_stock;
        cfg.grass = grass_stock;
        cfg.gtao_mode = gtao_off;
        cfg.wear_mode = wear_off;
        cfg.glass_enable = 0u;
        cfg.outline_mode = outline_stock;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_performance_no_grass:
        cfg.master_enable = 1u;
        cfg.vehicles = veh_stock;
        cfg.ground = ground_procedural;
        cfg.particles = part_procedural;
        cfg.foliage = foliage_stock;
        cfg.grass = grass_hidden;
        cfg.gtao_mode = gtao_off;
        cfg.wear_mode = wear_off;
        cfg.glass_enable = 0u;
        cfg.outline_mode = outline_stock;
        cfg.spec_strength = 1.0f;
        cfg.ao_strength = 1.0f;
        cfg.contact_strength = 1.0f;
        cfg.bounce_strength = 1.0f;
        break;
    case preset_off:
        cfg.master_enable = 0u;
        cfg.vehicles = veh_stock;
        cfg.ground = ground_stock;
        cfg.particles = part_stock;
        cfg.foliage = foliage_stock;
        cfg.grass = grass_stock;
        cfg.gtao_mode = gtao_off;
        cfg.wear_mode = wear_off;
        cfg.glass_enable = 0u;
        cfg.outline_mode = outline_stock;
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

bool configs_equal(const VisualConfig& a, const VisualConfig& b) {
    return a.master_enable == b.master_enable
        && a.vehicles == b.vehicles
        && a.ground == b.ground
        && a.particles == b.particles
        && a.foliage == b.foliage
        && a.grass == b.grass
        && a.gtao_mode == b.gtao_mode
        && a.wear_mode == b.wear_mode
        && a.glass_enable == b.glass_enable
        && a.outline_mode == b.outline_mode
        && float_near(clamp_strength(a.spec_strength), clamp_strength(b.spec_strength))
        && float_near(clamp_strength(a.ao_strength), clamp_strength(b.ao_strength))
        && float_near(clamp_strength(a.contact_strength), clamp_strength(b.contact_strength))
        && float_near(clamp_strength(a.bounce_strength), clamp_strength(b.bounce_strength));
}

VisualPreset detect_preset(const VisualConfig& c) {
    if (c.master_enable == 0u)
        return preset_off;
    if (!is_default_strengths(c))
        return preset_custom;
    if (c.vehicles == veh_heavy && c.ground == ground_pbr && c.particles == part_pbr
        && c.foliage == foliage_pbr && c.grass == grass_v5_blades
        && c.gtao_mode == gtao_auto && c.wear_mode == wear_standard
        && c.glass_enable == 1u && c.outline_mode == outline_editorial) {
        return preset_full_heavy;
    }
    if (c.vehicles == veh_clean && c.ground == ground_pbr && c.particles == part_pbr
        && c.foliage == foliage_pbr && c.grass == grass_v5_blades
        && c.gtao_mode == gtao_off && c.wear_mode == wear_off
        && c.glass_enable == 0u && c.outline_mode == outline_stock) {
        return preset_clean_1k;
    }
    if (c.vehicles == veh_heavy && c.ground == ground_pbr && c.particles == part_pbr
        && c.foliage == foliage_pbr && c.grass == grass_v5_blades
        && c.gtao_mode == gtao_high && c.wear_mode == wear_standard
        && c.glass_enable == 1u && c.outline_mode == outline_editorial) {
        return preset_target_look;
    }
    if (c.vehicles == veh_heavy && c.ground == ground_stock && c.particles == part_stock
        && c.foliage == foliage_stock && c.grass == grass_stock
        && c.gtao_mode == gtao_auto && c.wear_mode == wear_standard
        && c.glass_enable == 1u && c.outline_mode == outline_editorial) {
        return preset_vehicles_ao;
    }
    if (c.vehicles == veh_stock && c.ground == ground_procedural && c.particles == part_procedural
        && c.foliage == foliage_stock && c.grass == grass_stock
        && c.gtao_mode == gtao_off && c.wear_mode == wear_off
        && c.glass_enable == 0u && c.outline_mode == outline_stock) {
        return preset_procedural;
    }
    if (c.vehicles == veh_stock && c.ground == ground_procedural && c.particles == part_procedural
        && c.foliage == foliage_stock && c.grass == grass_hidden
        && c.gtao_mode == gtao_off && c.wear_mode == wear_off
        && c.glass_enable == 0u && c.outline_mode == outline_stock) {
        return preset_performance_no_grass;
    }
    return preset_custom;
}

bool needs_shader_reload(const VisualConfig& prev, const VisualConfig& next,
                         int32_t prev_ext_pack, int32_t next_ext_pack) {
    const int32_t eff_prev_pack = (prev.master_enable != 0u) ? prev_ext_pack : -1;
    const int32_t eff_next_pack = (next.master_enable != 0u) ? next_ext_pack : -1;
    if (eff_prev_pack != eff_next_pack)
        return true;

    const EffectiveLanes a = compute_effective_lanes(prev);
    const EffectiveLanes b = compute_effective_lanes(next);
    return a.vehicle != b.vehicle
        || a.outline != b.outline
        || a.ground != b.ground
        || a.particles != b.particles
        || a.foliage != b.foliage
        || a.grass_vs != b.grass_vs
        || a.grass_fs != b.grass_fs;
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

VisualParams build_visual_params(const VisualConfig& cfg, uint32_t live_quality, const LookDistances& look) {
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

    VisualParams p{};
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
    if (cfg.vehicles != veh_heavy) {
        p.wear_strength = 0.0f;
    } else {
        switch (cfg.wear_mode) {
        case wear_off:      p.wear_strength = 0.0f;  break;
        case wear_subtle:   p.wear_strength = 0.55f; break;
        case wear_heavy:    p.wear_strength = 1.45f; break;
        case wear_standard:
        default:            p.wear_strength = 1.0f;  break;
        }
    }
    p.glass_strength = (cfg.vehicles == veh_heavy && cfg.glass_enable != 0u) ? 1.0f : 0.0f;
    p.pbr_relight = (cfg.vehicles != veh_stock) ? 1.0f : 0.0f;
    p.world_strength = (cfg.ground == ground_pbr || cfg.particles == part_pbr || cfg.foliage == foliage_pbr) ? 1.0f : 0.0f;
    p.outline_interior = is_outline_polish_active(cfg, live_quality) ? 0.45f : 1.0f;
    p.spec_strength = clamp_strength(cfg.spec_strength);
    p.grass_strength = (cfg.grass == grass_v5_blades || cfg.grass == grass_tileable) ? 1.0f : 0.0f;
    return p;
}

VisualParams build_visual_params(const VisualConfig& cfg) {
    return build_visual_params(cfg, 3u, default_look_distances(3u));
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

void format_resource_status_line(const ResourceStatus& st, char* out, size_t cap) {
    if (!out || cap == 0u)
        return;
    out[0] = '\0';
    str_append(out, cap, "Atlas: ");
    if (st.atlas_loaded_real) {
        str_append(out, cap, st.atlas_is_bc7 ? "1K BC7" : "1K RGBA8");
    } else if (st.atlas_fallback) {
        str_append(out, cap, "Fallback");
    } else {
        str_append(out, cap, "Unloaded");
    }
    str_append(out, cap, " | GTAO: ");
    str_append(out, cap, st.gtao_active ? "Active" : "Off");
    str_append(out, cap, " | Grass: ");
    if (st.master_enable == 0u) {
        str_append(out, cap, "Stock");
    } else {
        switch (st.grass_mode) {
        case grass_v5_blades: str_append(out, cap, "v5"); break;
        case grass_tileable:  str_append(out, cap, "Tileable"); break;
        case grass_hidden:    str_append(out, cap, "Hidden"); break;
        case grass_stock:
        default:              str_append(out, cap, "Stock"); break;
        }
    }
}

const char* preset_label(VisualPreset preset) {
    switch (preset) {
    case preset_full_heavy:           return "Full Heavy";
    case preset_clean_1k:             return "Clean 1K (Light)";
    case preset_target_look:          return "Target Look";
    case preset_vehicles_ao:          return "Vehicles + AO";
    case preset_procedural:           return "Procedural (0 VRAM)";
    case preset_performance_no_grass: return "Performance (No Grass)";
    case preset_off:                  return "Stock (Off)";
    case preset_custom:
    default:                          return "Custom";
    }
}

const char* vehicle_mode_label(VehicleMode mode) {
    switch (mode) {
    case veh_clean: return "1K Clean PBR";
    case veh_stock: return "Stock";
    case veh_heavy:
    default:        return "Heavy PBR + Wear";
    }
}

const char* vehicle_mode_token(VehicleMode mode) {
    switch (mode) {
    case veh_clean: return "clean";
    case veh_stock: return "stock";
    case veh_heavy:
    default:        return "heavy";
    }
}

const char* ground_mode_label(GroundMode mode) {
    switch (mode) {
    case ground_procedural: return "Procedural";
    case ground_stock:      return "Stock";
    case ground_pbr:
    default:                return "1K PBR";
    }
}

const char* ground_mode_token(GroundMode mode) {
    switch (mode) {
    case ground_procedural: return "procedural";
    case ground_stock:      return "stock";
    case ground_pbr:
    default:                return "pbr";
    }
}

const char* particle_mode_label(ParticleMode mode) {
    switch (mode) {
    case part_procedural: return "Procedural";
    case part_stock:      return "Stock";
    case part_pbr:
    default:              return "1K PBR";
    }
}

const char* particle_mode_token(ParticleMode mode) {
    switch (mode) {
    case part_procedural: return "procedural";
    case part_stock:      return "stock";
    case part_pbr:
    default:              return "pbr";
    }
}

const char* foliage_mode_label(FoliageMode mode) {
    return (mode == foliage_stock) ? "Stock" : "1K PBR";
}

const char* foliage_mode_token(FoliageMode mode) {
    return (mode == foliage_stock) ? "stock" : "pbr";
}

const char* grass_mode_label(GrassMode mode) {
    switch (mode) {
    case grass_tileable:  return "Tileable 1K";
    case grass_stock:     return "Stock";
    case grass_hidden:    return "Disabled (Hidden / +FPS)";
    case grass_v5_blades:
    default:              return "v5 3D Blades";
    }
}

const char* grass_mode_token(GrassMode mode) {
    switch (mode) {
    case grass_tileable:  return "tileable";
    case grass_stock:     return "stock";
    case grass_hidden:    return "hidden";
    case grass_v5_blades:
    default:              return "v5_blades";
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

const char* ui_section_label(UiSection sec) {
    switch (sec) {
    case sec_vehicles_materials: return "Vehicles & Materials";
    case sec_world_grass:        return "World & Grass";
    case sec_lighting_post:      return "Lighting & Post";
    case sec_overview:
    default:                     return "Overview";
    }
}

bool parse_visual_env_token(const char* value, size_t len, VisualConfig& out_cfg,
                            const UserPresetList* user_presets) {
    if (!value || len == 0)
        return false;
    const Slice tok = trim_slice(value, len);
    if (tok.len == 0 || tok.len >= kMaxNameLen)
        return false;
    char buf[kMaxNameLen];
    str_copy_n(buf, sizeof(buf), tok.data, tok.len);
    if (str_eq_ci(buf, "full") || str_eq_ci(buf, "full_heavy") || str_eq_ci(buf, "heavy") || str_eq_ci(buf, "on")) {
        apply_preset(out_cfg, preset_full_heavy);
        return true;
    }
    if (str_eq_ci(buf, "clean") || str_eq_ci(buf, "clean_1k") || str_eq_ci(buf, "clean-1k") || str_eq_ci(buf, "light")) {
        apply_preset(out_cfg, preset_clean_1k);
        return true;
    }
    if (str_eq_ci(buf, "target") || str_eq_ci(buf, "target_look") || str_eq_ci(buf, "target-look")) {
        apply_preset(out_cfg, preset_target_look);
        return true;
    }
    if (str_eq_ci(buf, "vehicles_ao") || str_eq_ci(buf, "vehicles-ao") || str_eq_ci(buf, "vehicles+ao")) {
        apply_preset(out_cfg, preset_vehicles_ao);
        return true;
    }
    if (str_eq_ci(buf, "procedural") || str_eq_ci(buf, "0vram") || str_eq_ci(buf, "zero_vram") || str_eq_ci(buf, "zero-vram")) {
        apply_preset(out_cfg, preset_procedural);
        return true;
    }
    if (str_eq_ci(buf, "performance") || str_eq_ci(buf, "no_grass") || str_eq_ci(buf, "no-grass")
        || str_eq_ci(buf, "performance_no_grass") || str_eq_ci(buf, "performance-no-grass")) {
        apply_preset(out_cfg, preset_performance_no_grass);
        return true;
    }
    if (str_eq_ci(buf, "off") || str_eq_ci(buf, "stock") || str_eq_ci(buf, "vanilla")
        || str_eq_ci(buf, "0") || str_eq_ci(buf, "false")) {
        apply_preset(out_cfg, preset_off);
        return true;
    }
    if (user_presets) {
        const int32_t idx = find_user_preset_by_id(*user_presets, buf);
        if (idx >= 0) {
            out_cfg = user_presets->presets[idx].cfg;
            return true;
        }
    }
    return false;
}

bool parse_visual_config(const char* text, size_t len, VisualConfig& cfg,
                         char* out_external_pack, size_t ext_pack_cap) {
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
        if (line.len == 0 || line.data[0] == '[')
            continue;
        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1u, line.len - eq - 1u);
        char vbuf[kMaxNameLen];
        if (!extract_value_token(val, vbuf, sizeof(vbuf)))
            continue;

        bool bval = false;
        if (slice_eq_ci(key, "master") || slice_eq_ci(key, "master_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.master_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "vehicles") || slice_eq_ci(key, "vehicle_mode")) {
            if (str_eq_ci(vbuf, "heavy") || str_eq_ci(vbuf, "heavy_pbr")) {
                cfg.vehicles = veh_heavy; parsed_any = true;
            } else if (str_eq_ci(vbuf, "clean") || str_eq_ci(vbuf, "clean_1k") || str_eq_ci(vbuf, "pbr")) {
                cfg.vehicles = veh_clean; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off")) {
                cfg.vehicles = veh_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "ground") || slice_eq_ci(key, "ground_mode") || slice_eq_ci(key, "terrain")) {
            if (str_eq_ci(vbuf, "pbr") || str_eq_ci(vbuf, "1k")) {
                cfg.ground = ground_pbr; parsed_any = true;
            } else if (str_eq_ci(vbuf, "procedural") || str_eq_ci(vbuf, "proc")) {
                cfg.ground = ground_procedural; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off")) {
                cfg.ground = ground_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "particles") || slice_eq_ci(key, "particle_mode")) {
            if (str_eq_ci(vbuf, "pbr") || str_eq_ci(vbuf, "1k")) {
                cfg.particles = part_pbr; parsed_any = true;
            } else if (str_eq_ci(vbuf, "procedural") || str_eq_ci(vbuf, "proc")) {
                cfg.particles = part_procedural; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off")) {
                cfg.particles = part_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "foliage") || slice_eq_ci(key, "foliage_mode")) {
            if (str_eq_ci(vbuf, "pbr") || str_eq_ci(vbuf, "1k") || str_eq_ci(vbuf, "on") || str_eq_ci(vbuf, "true")) {
                cfg.foliage = foliage_pbr; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off") || str_eq_ci(vbuf, "false")) {
                cfg.foliage = foliage_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "grass") || slice_eq_ci(key, "grass_mode")) {
            if (str_eq_ci(vbuf, "v5_blades") || str_eq_ci(vbuf, "v5") || str_eq_ci(vbuf, "blades")
                || str_eq_ci(vbuf, "pbr") || str_eq_ci(vbuf, "on") || str_eq_ci(vbuf, "true")) {
                cfg.grass = grass_v5_blades; parsed_any = true;
            } else if (str_eq_ci(vbuf, "tileable") || str_eq_ci(vbuf, "tileable_1k") || str_eq_ci(vbuf, "clean")) {
                cfg.grass = grass_tileable; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off") || str_eq_ci(vbuf, "false")) {
                cfg.grass = grass_stock; parsed_any = true;
            } else if (str_eq_ci(vbuf, "hidden") || str_eq_ci(vbuf, "disabled") || str_eq_ci(vbuf, "none")) {
                cfg.grass = grass_hidden; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "gtao") || slice_eq_ci(key, "gtao_mode")) {
            if (str_eq_ci(vbuf, "off")) { cfg.gtao_mode = gtao_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "fast")) { cfg.gtao_mode = gtao_fast; parsed_any = true; }
            else if (str_eq_ci(vbuf, "high")) { cfg.gtao_mode = gtao_high; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra")) { cfg.gtao_mode = gtao_ultra; parsed_any = true; }
            else if (str_eq_ci(vbuf, "auto")) { cfg.gtao_mode = gtao_auto; parsed_any = true; }
        } else if (slice_eq_ci(key, "wear") || slice_eq_ci(key, "edge_wear")) {
            if (str_eq_ci(vbuf, "off")) { cfg.wear_mode = wear_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "subtle")) { cfg.wear_mode = wear_subtle; parsed_any = true; }
            else if (str_eq_ci(vbuf, "standard")) { cfg.wear_mode = wear_standard; parsed_any = true; }
            else if (str_eq_ci(vbuf, "heavy")) { cfg.wear_mode = wear_heavy; parsed_any = true; }
        } else if (slice_eq_ci(key, "glass") || slice_eq_ci(key, "glass_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                cfg.glass_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "outline") || slice_eq_ci(key, "outline_mode")) {
            if (str_eq_ci(vbuf, "editorial") || str_eq_ci(vbuf, "polish")) {
                cfg.outline_mode = outline_editorial; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock")) {
                cfg.outline_mode = outline_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "quality_scaling") || slice_eq_ci(key, "quality_scale")) {
            if (str_eq_ci(vbuf, "auto")) { cfg.quality_scaling = qs_auto; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra") || str_eq_ci(vbuf, "full")) { cfg.quality_scaling = qs_ultra; parsed_any = true; }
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
        } else if (slice_eq_ci(key, "external_pack")) {
            if (out_external_pack && ext_pack_cap > 0) {
                if (vbuf[0] == '\0' || str_eq_ci(vbuf, "none") || str_eq_ci(vbuf, "off")) {
                    out_external_pack[0] = '\0';
                } else if (is_safe_id(vbuf)) {
                    str_copy(out_external_pack, ext_pack_cap, vbuf);
                }
            }
            parsed_any = true;
        }
    }
    return parsed_any;
}

size_t serialize_visual_config(const VisualConfig& cfg, const char* external_pack, char* out, size_t cap) {
    if (!out || cap == 0)
        return 0;
    out[0] = '\0';
    if (!str_append(out, cap, "# Dirt Town Visual Overhaul configuration\n\n[visual_overhaul]\n")
        || !str_append(out, cap, "master = ") || !str_append(out, cap, cfg.master_enable ? "true\n" : "false\n")
        || !str_append(out, cap, "vehicles = \"") || !str_append(out, cap, vehicle_mode_token(cfg.vehicles)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "ground = \"") || !str_append(out, cap, ground_mode_token(cfg.ground)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "particles = \"") || !str_append(out, cap, particle_mode_token(cfg.particles)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "foliage = \"") || !str_append(out, cap, foliage_mode_token(cfg.foliage)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "grass = \"") || !str_append(out, cap, grass_mode_token(cfg.grass)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "gtao = \"") || !str_append(out, cap, gtao_mode_token(cfg.gtao_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "wear = \"") || !str_append(out, cap, wear_mode_token(cfg.wear_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "glass = ") || !str_append(out, cap, cfg.glass_enable ? "true\n" : "false\n")
        || !str_append(out, cap, "outline = \"") || !str_append(out, cap, outline_mode_token(cfg.outline_mode)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "quality_scaling = \"") || !str_append(out, cap, quality_scaling_token(cfg.quality_scaling)) || !str_append(out, cap, "\"\n")
        || !str_append(out, cap, "spec_strength = ") || !append_float_2dp(out, cap, cfg.spec_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "ao_strength = ") || !append_float_2dp(out, cap, cfg.ao_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "contact_strength = ") || !append_float_2dp(out, cap, cfg.contact_strength) || !str_append(out, cap, "\n")
        || !str_append(out, cap, "bounce_strength = ") || !append_float_2dp(out, cap, cfg.bounce_strength) || !str_append(out, cap, "\n")) {
        return 0;
    }
    if (external_pack && external_pack[0] != '\0' && is_safe_id(external_pack)) {
        if (!str_append(out, cap, "external_pack = \"")
            || !str_append(out, cap, external_pack)
            || !str_append(out, cap, "\"\n")) {
            return 0;
        }
    }
    return str_len(out);
}

bool import_heavy_shaders_config(const char* text, size_t len, VisualConfig& cfg) {
    if (!text || len == 0)
        return false;
    VisualConfig next{};
    default_config(next);
    bool parsed_any = false;
    bool saw_world = false;
    bool saw_grass = false;
    bool world_was_cohesive = true;
    bool saw_pbr_relight = false;
    bool pbr_relight_val = true;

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
                next.master_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "pbr_relight") || slice_eq_ci(key, "vehicle_pbr")) {
            if (parse_bool_token(vbuf, bval)) {
                saw_pbr_relight = true;
                pbr_relight_val = bval;
                next.vehicles = bval ? veh_heavy : veh_stock;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "glass") || slice_eq_ci(key, "glass_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                next.glass_enable = bval ? 1u : 0u;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "wear") || slice_eq_ci(key, "edge_wear")) {
            if (str_eq_ci(vbuf, "off")) { next.wear_mode = wear_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "subtle")) { next.wear_mode = wear_subtle; parsed_any = true; }
            else if (str_eq_ci(vbuf, "standard")) { next.wear_mode = wear_standard; parsed_any = true; }
            else if (str_eq_ci(vbuf, "heavy")) { next.wear_mode = wear_heavy; parsed_any = true; }
        } else if (slice_eq_ci(key, "gtao") || slice_eq_ci(key, "gtao_mode")) {
            if (str_eq_ci(vbuf, "off")) { next.gtao_mode = gtao_off; parsed_any = true; }
            else if (str_eq_ci(vbuf, "fast")) { next.gtao_mode = gtao_fast; parsed_any = true; }
            else if (str_eq_ci(vbuf, "high")) { next.gtao_mode = gtao_high; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra")) { next.gtao_mode = gtao_ultra; parsed_any = true; }
            else if (str_eq_ci(vbuf, "auto")) { next.gtao_mode = gtao_auto; parsed_any = true; }
        } else if (slice_eq_ci(key, "quality_scaling") || slice_eq_ci(key, "quality_scale")) {
            if (str_eq_ci(vbuf, "auto")) { next.quality_scaling = qs_auto; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra") || str_eq_ci(vbuf, "full")) { next.quality_scaling = qs_ultra; parsed_any = true; }
        } else if (slice_eq_ci(key, "world") || slice_eq_ci(key, "world_mode")) {
            if (str_eq_ci(vbuf, "cohesive_1k") || str_eq_ci(vbuf, "cohesive") || str_eq_ci(vbuf, "1k")) {
                next.ground = ground_pbr;
                next.particles = part_pbr;
                next.foliage = foliage_pbr;
                world_was_cohesive = true;
                saw_world = true;
                parsed_any = true;
            } else if (str_eq_ci(vbuf, "ground_only") || str_eq_ci(vbuf, "ground")) {
                next.ground = ground_pbr;
                next.particles = part_pbr;
                next.foliage = foliage_stock;
                world_was_cohesive = false;
                saw_world = true;
                parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "off")) {
                next.ground = ground_stock;
                next.particles = part_stock;
                next.foliage = foliage_stock;
                world_was_cohesive = false;
                saw_world = true;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "grass") || slice_eq_ci(key, "grass_enable")) {
            if (parse_bool_token(vbuf, bval)) {
                next.grass = bval ? grass_v5_blades : grass_stock;
                saw_grass = true;
                parsed_any = true;
            }
        } else if (slice_eq_ci(key, "outline") || slice_eq_ci(key, "outline_mode")) {
            if (str_eq_ci(vbuf, "editorial") || str_eq_ci(vbuf, "polish")) {
                next.outline_mode = outline_editorial; parsed_any = true;
            } else if (str_eq_ci(vbuf, "stock")) {
                next.outline_mode = outline_stock; parsed_any = true;
            }
        } else if (slice_eq_ci(key, "spec_strength") || slice_eq_ci(key, "specular_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) { next.spec_strength = clamp_strength(fval); parsed_any = true; }
        } else if (slice_eq_ci(key, "ao_strength") || slice_eq_ci(key, "gtao_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) { next.ao_strength = clamp_strength(fval); parsed_any = true; }
        } else if (slice_eq_ci(key, "contact_strength") || slice_eq_ci(key, "contact_shadow_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) { next.contact_strength = clamp_strength(fval); parsed_any = true; }
        } else if (slice_eq_ci(key, "bounce_strength") || slice_eq_ci(key, "color_bounce_strength")) {
            float fval = 1.0f;
            if (parse_float_token(vbuf, fval)) { next.bounce_strength = clamp_strength(fval); parsed_any = true; }
        }
    }
    if (!parsed_any)
        return false;
    if (saw_pbr_relight && !pbr_relight_val) {
        // In legacy heavy-shaders, pbr_relight=false still kept wear & optical glass active on shaders/.
        next.vehicles = (next.wear_mode != wear_off || next.glass_enable != 0u) ? veh_heavy : veh_stock;
    }
    if (saw_world && !saw_grass)
        next.grass = world_was_cohesive ? grass_v5_blades : grass_stock;
    cfg = next;
    return true;
}

bool import_materials_config(const char* text, size_t len, VisualConfig& cfg,
                             char* out_external_pack, size_t ext_pack_cap) {
    if (out_external_pack && ext_pack_cap > 0)
        out_external_pack[0] = '\0';
    if (!text || len == 0)
        return false;
    VisualConfig next{};
    next.quality_scaling = qs_auto;
    apply_preset(next, preset_clean_1k);

    enum Section { sec_root, sec_toggles, sec_enabled, sec_other };
    Section sec = sec_root;
    bool parsed_any = false;
    bool saw_foliage = false;
    bool saw_grass = false;
    bool found_ext_pack = false;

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
        if (line.data[0] == '[' && line.data[line.len - 1] == ']') {
            const Slice s = trim_slice(line.data + 1u, line.len - 2u);
            if (slice_eq_ci(s, "toggles")) sec = sec_toggles;
            else if (slice_eq_ci(s, "enabled")) sec = sec_enabled;
            else sec = sec_other;
            continue;
        }
        if (sec == sec_other)
            continue;

        size_t eq = 0;
        while (eq < line.len && line.data[eq] != '=')
            ++eq;
        if (eq == 0 || eq >= line.len)
            continue;
        const Slice key = trim_slice(line.data, eq);
        const Slice val = trim_slice(line.data + eq + 1u, line.len - eq - 1u);
        char vbuf[kMaxNameLen];
        if (!extract_value_token(val, vbuf, sizeof(vbuf)))
            continue;

        if (sec == sec_enabled) {
            bool en = false;
            if (parse_bool_token(vbuf, en) && en && !found_ext_pack) {
                char pid[kMaxNameLen];
                if (extract_value_token(key, pid, sizeof(pid)) && is_safe_id(pid) && !is_skipped_plugin_dir(pid)) {
                    if (out_external_pack && ext_pack_cap > 0)
                        str_copy(out_external_pack, ext_pack_cap, pid);
                    found_ext_pack = true;
                    parsed_any = true;
                }
            }
            continue;
        }

        if (slice_eq_ci(key, "quality_scaling") || slice_eq_ci(key, "quality_scale")) {
            if (str_eq_ci(vbuf, "auto")) { next.quality_scaling = qs_auto; parsed_any = true; }
            else if (str_eq_ci(vbuf, "ultra") || str_eq_ci(vbuf, "full")) { next.quality_scaling = qs_ultra; parsed_any = true; }
            continue;
        }
        if (sec != sec_toggles)
            continue;

        const bool is_pbr = str_eq_ci(vbuf, "pbr") || str_eq_ci(vbuf, "1k") || str_eq_ci(vbuf, "on") || str_eq_ci(vbuf, "true");
        const bool is_proc = str_eq_ci(vbuf, "procedural") || str_eq_ci(vbuf, "proc") || str_eq_ci(vbuf, "shader") || str_eq_ci(vbuf, "shaders");
        const bool is_off = str_eq_ci(vbuf, "off") || str_eq_ci(vbuf, "stock") || str_eq_ci(vbuf, "false");

        if (slice_eq_ci(key, "terrain")) {
            if (is_pbr) { next.ground = ground_pbr; parsed_any = true; }
            else if (is_proc) { next.ground = ground_procedural; parsed_any = true; }
            else if (is_off) { next.ground = ground_stock; parsed_any = true; }
        } else if (slice_eq_ci(key, "vehicles")) {
            if (is_pbr) { next.vehicles = veh_clean; parsed_any = true; }
            else if (is_off) { next.vehicles = veh_stock; parsed_any = true; }
        } else if (slice_eq_ci(key, "foliage")) {
            if (is_pbr) { next.foliage = foliage_pbr; saw_foliage = true; parsed_any = true; }
            else if (is_off) { next.foliage = foliage_stock; saw_foliage = true; parsed_any = true; }
        } else if (slice_eq_ci(key, "grass")) {
            if (is_pbr) { next.grass = grass_v5_blades; saw_grass = true; parsed_any = true; }
            else if (is_off) { next.grass = grass_stock; saw_grass = true; parsed_any = true; }
        } else if (slice_eq_ci(key, "particles")) {
            if (is_pbr) { next.particles = part_pbr; parsed_any = true; }
            else if (is_proc) { next.particles = part_procedural; parsed_any = true; }
            else if (is_off) { next.particles = part_stock; parsed_any = true; }
        }
    }
    if (!parsed_any)
        return false;
    if (saw_foliage && !saw_grass)
        next.grass = (next.foliage == foliage_pbr) ? grass_v5_blades : grass_stock;
    if (!found_ext_pack && next.vehicles == veh_stock && next.ground == ground_stock
        && next.particles == part_stock && next.foliage == foliage_stock && next.grass == grass_stock) {
        next.master_enable = 0u;
    } else {
        next.master_enable = 1u;
    }
    cfg = next;
    return true;
}

void reset_user_presets(UserPresetList& list) {
    zero_bytes(&list, sizeof(list));
}

bool parse_user_preset(const char* text, size_t len, const char* file_stem, UserPreset& out) {
    zero_bytes(&out, sizeof(out));
    if (!text || len == 0 || !is_safe_id(file_stem))
        return false;
    str_copy(out.id, sizeof(out.id), file_stem);
    str_copy(out.name, sizeof(out.name), file_stem);
    default_config(out.cfg);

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
        if (slice_eq_ci(key, "name")) {
            char nb[kMaxNameLen];
            if (extract_value_token(val, nb, sizeof(nb)) && nb[0] != '\0')
                str_copy(out.name, sizeof(out.name), nb);
        } else if (slice_eq_ci(key, "description")) {
            char db[kMaxDescLen];
            if (extract_value_token(val, db, sizeof(db)))
                str_copy(out.description, sizeof(out.description), db);
        }
    }

    return parse_visual_config(text, len, out.cfg, nullptr, 0);
}

bool add_user_preset(UserPresetList& list, const UserPreset& preset) {
    if (!is_safe_id(preset.id) || list.count >= kMaxUserPresets)
        return false;
    if (find_user_preset_by_id(list, preset.id) >= 0)
        return false;
    list.presets[list.count++] = preset;
    return true;
}

void sort_user_presets(UserPresetList& list) {
    for (uint32_t i = 1; i < list.count; ++i) {
        UserPreset key = list.presets[i];
        uint32_t j = i;
        while (j > 0 && str_cmp_ci(key.name, list.presets[j - 1].name) < 0) {
            list.presets[j] = list.presets[j - 1];
            --j;
        }
        list.presets[j] = key;
    }
}

int32_t find_user_preset_by_id(const UserPresetList& list, const char* id) {
    if (!id || id[0] == '\0')
        return -1;
    for (uint32_t i = 0; i < list.count; ++i) {
        if (str_eq_ci(list.presets[i].id, id))
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t find_matching_user_preset(const UserPresetList& list, const VisualConfig& cfg) {
    for (uint32_t i = 0; i < list.count; ++i) {
        if (configs_equal(list.presets[i].cfg, cfg))
            return static_cast<int32_t>(i);
    }
    return -1;
}

void reset_external_packs(ExternalPackList& list) {
    zero_bytes(&list, sizeof(list));
    list.active_index = -1;
}

bool parse_external_pack_manifest(const char* text, size_t len, const char* dir_id, ExternalPackEntry& out) {
    zero_bytes(&out, sizeof(out));
    if (!is_safe_id(dir_id) || is_skipped_plugin_dir(dir_id))
        return false;
    str_copy(out.id, sizeof(out.id), dir_id);
    str_copy(out.name, sizeof(out.name), dir_id);
    out.priority = 50;

    if (!text || len == 0)
        return true;

    size_t pos = 0;
    bool in_root = true;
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
        const Slice val = trim_slice(line.data + eq + 1u, line.len - eq - 1u);

        if (slice_eq_ci(key, "id")) {
            char pid[kMaxNameLen];
            if (!extract_value_token(val, pid, sizeof(pid)) || !is_safe_id(pid) || !str_eq(pid, dir_id))
                return false;
        } else if (slice_eq_ci(key, "name")) {
            char pname[kMaxNameLen];
            if (extract_value_token(val, pname, sizeof(pname)) && pname[0] != '\0')
                str_copy(out.name, sizeof(out.name), pname);
        } else if (slice_eq_ci(key, "description")) {
            char pdesc[kMaxDescLen];
            if (extract_value_token(val, pdesc, sizeof(pdesc)))
                str_copy(out.description, sizeof(out.description), pdesc);
        } else if (slice_eq_ci(key, "priority")) {
            char pbuf[32];
            int32_t prio = 50;
            if (extract_value_token(val, pbuf, sizeof(pbuf)) && parse_int_token(pbuf, prio))
                out.priority = prio;
        }
    }
    return true;
}

bool add_external_pack(ExternalPackList& list, const ExternalPackEntry& entry) {
    if (!is_safe_id(entry.id) || is_skipped_plugin_dir(entry.id) || list.count >= kMaxExternalPacks)
        return false;
    for (uint32_t i = 0; i < list.count; ++i) {
        if (str_eq(list.packs[i].id, entry.id))
            return false;
    }
    list.packs[list.count++] = entry;
    return true;
}

void sort_external_packs(ExternalPackList& list) {
    char active_id[kMaxNameLen]{};
    if (list.active_index >= 0 && static_cast<uint32_t>(list.active_index) < list.count)
        str_copy(active_id, sizeof(active_id), list.packs[list.active_index].id);

    for (uint32_t i = 1; i < list.count; ++i) {
        ExternalPackEntry key = list.packs[i];
        uint32_t j = i;
        while (j > 0 && pack_comes_before(key, list.packs[j - 1])) {
            list.packs[j] = list.packs[j - 1];
            --j;
        }
        list.packs[j] = key;
    }

    list.active_index = -1;
    if (active_id[0] != '\0')
        select_external_pack(list, active_id);
}

bool select_external_pack(ExternalPackList& list, const char* pack_id) {
    if (!pack_id || pack_id[0] == '\0' || str_eq_ci(pack_id, "none") || str_eq_ci(pack_id, "off")) {
        list.active_index = -1;
        return true;
    }
    for (uint32_t i = 0; i < list.count; ++i) {
        if (str_eq(list.packs[i].id, pack_id)) {
            list.active_index = static_cast<int32_t>(i);
            return true;
        }
    }
    return false;
}

const ExternalPackEntry* get_active_external_pack(const ExternalPackList& list) {
    if (list.active_index < 0 || static_cast<uint32_t>(list.active_index) >= list.count)
        return nullptr;
    return &list.packs[list.active_index];
}

bool has_active_external_atlas(const ExternalPackList& list) {
    const ExternalPackEntry* active = get_active_external_pack(list);
    return active != nullptr && active->has_atlas != 0u;
}

ShaderCategory classify_shader_stem(const char* stem) {
    if (!stem || stem[0] == '\0')
        return scat_none;
    if (str_eq_ci(stem, "outline_fs"))
        return scat_outline;
    if (str_eq_ci(stem, "mesh_vs") || str_eq_ci(stem, "part_vs")
        || str_eq_ci(stem, "skin_vs") || str_eq_ci(stem, "tube_vs")
        || str_eq_ci(stem, "mesh_fs") || str_eq_ci(stem, "mesh_fade_fs")
        || str_eq_ci(stem, "mesh_paint_fs") || str_eq_ci(stem, "mesh_paint_fade_fs")
        || str_eq_ci(stem, "mesh_glass_paint_fs") || str_eq_ci(stem, "mesh_glass_paint_over_fs")
        || str_eq_ci(stem, "part_fs") || str_eq_ci(stem, "part_fade_fs")
        || str_eq_ci(stem, "skin_tex_fs") || str_eq_ci(stem, "skin_tex_fade_fs")) {
        return scat_vehicle;
    }
    if (str_eq_ci(stem, "terrain_fs") || str_eq_ci(stem, "terrain_fs_sheet")
        || str_eq_ci(stem, "terrain_culvert_fs") || str_eq_ci(stem, "rock_fs")
        || str_eq_ci(stem, "sheet_fs")) {
        return scat_ground;
    }
    if (str_eq_ci(stem, "clod_vs") || str_eq_ci(stem, "clod_fs")
        || str_eq_ci(stem, "clump_vs") || str_eq_ci(stem, "grain_vs")
        || str_eq_ci(stem, "grain_fs") || str_eq_ci(stem, "g_grain_fs")
        || str_eq_ci(stem, "dust_fs")) {
        return scat_particles;
    }
    if (str_eq_ci(stem, "tree_fs") || str_eq_ci(stem, "tree_fade_fs")
        || str_eq_ci(stem, "log_fs")) {
        return scat_foliage;
    }
    if (str_eq_ci(stem, "grass_vs") || str_eq_ci(stem, "grass_fs")
        || str_eq_ci(stem, "grass_tuft_fs")) {
        return scat_grass;
    }
    return scat_none;
}

ShaderLane resolve_shader_lane(const VisualConfig& cfg, const char* stem) {
    if (cfg.master_enable == 0u || !stem || stem[0] == '\0')
        return lane_stock;
    const EffectiveLanes el = compute_effective_lanes(cfg);
    switch (classify_shader_stem(stem)) {
    case scat_vehicle:   return el.vehicle;
    case scat_outline:   return el.outline;
    case scat_ground:    return el.ground;
    case scat_particles: return el.particles;
    case scat_foliage:   return el.foliage;
    case scat_grass:
        return str_eq_ci(stem, "grass_vs") ? el.grass_vs : el.grass_fs;
    case scat_none:
    default:
        return lane_stock;
    }
}

void classify_pending_grass_stem(const char* stem,
                                 bool& out_update_vs, uint8_t& out_grass_vs,
                                 bool& out_update_fs, uint8_t& out_grass_tuft_fs) {
    out_update_vs = false;
    out_grass_vs = 0u;
    out_update_fs = false;
    out_grass_tuft_fs = 0u;
    if (!stem || stem[0] == '\0')
        return;
    if (str_eq_ci(stem, "grass_vs")) {
        out_update_vs = true;
        out_grass_vs = 1u;
        return;
    }
    if (str_eq_ci(stem, "grass_tuft_fs")) {
        out_update_fs = true;
        out_grass_tuft_fs = 1u;
        return;
    }
    const size_t len = str_len(stem);
    if (ends_with_ci(stem, len, "_vs", 3u) || contains_ci(stem, len, "_vs_", 4u)) {
        out_update_vs = true;
        out_grass_vs = 0u;
    }
    if (ends_with_ci(stem, len, "_fs", 3u) || contains_ci(stem, len, "_fs_", 4u)) {
        out_update_fs = true;
        out_grass_tuft_fs = 0u;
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

bool resolve_visual_shader_override_for_pack(const VisualConfig& cfg, const char* mod_dir, const char* game_dir,
                                             const ExternalPackEntry* active_pack,
                                             const char* stock_path,
                                             char* out_path, size_t out_cap,
                                             FileExistsFn file_exists, void* ctx) {
    if (!stock_path || !out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';
    if (cfg.master_enable == 0u)
        return false;

    char stem[kMaxNameLen];
    if (!extract_shader_stem(stock_path, stem, sizeof(stem)))
        return false;

    // 1. Active external user pack (dt_mods/<pack>/ or mods/<pack>/shaders/<stem>.dxil) takes precedence when present.
    if (active_pack && active_pack->has_shaders != 0u && game_dir && game_dir[0] != '\0') {
        char rel[kMaxNameLen * 2u + 32u];
        str_copy(rel, sizeof(rel), active_pack->in_dt_mods != 0u ? "dt_mods/" : "mods/");
        if (str_append(rel, sizeof(rel), active_pack->id)
            && str_append(rel, sizeof(rel), "/shaders/")
            && str_append(rel, sizeof(rel), stem)
            && str_append(rel, sizeof(rel), ".dxil")
            && append_joined_path(game_dir, rel, out_path, out_cap)
            && file_exists(out_path, ctx)) {
            return true;
        }
        out_path[0] = '\0';
    }

    // 2. Built-in multi-lane routing (shaders/, shaders_clean/, shaders_procedural/).
    if (!mod_dir || mod_dir[0] == '\0')
        return false;
    const ShaderLane lane = resolve_shader_lane(cfg, stem);
    const char* subdir = nullptr;
    switch (lane) {
    case lane_heavy:      subdir = "shaders/"; break;
    case lane_clean:      subdir = "shaders_clean/"; break;
    case lane_procedural: subdir = "shaders_procedural/"; break;
    case lane_stock:
    default:
        return false;
    }

    char rel[kMaxNameLen + 32u];
    str_copy(rel, sizeof(rel), subdir);
    if (!str_append(rel, sizeof(rel), stem) || !str_append(rel, sizeof(rel), ".dxil"))
        return false;
    if (append_joined_path(mod_dir, rel, out_path, out_cap) && file_exists(out_path, ctx))
        return true;
    out_path[0] = '\0';
    return false;
}

bool resolve_visual_shader_override(const VisualConfig& cfg, const char* mod_dir, const char* game_dir,
                                    const ExternalPackList* ext_packs,
                                    const char* stock_path,
                                    char* out_path, size_t out_cap,
                                    FileExistsFn file_exists, void* ctx) {
    const ExternalPackEntry* active = ext_packs ? get_active_external_pack(*ext_packs) : nullptr;
    return resolve_visual_shader_override_for_pack(cfg, mod_dir, game_dir, active,
                                                   stock_path, out_path, out_cap, file_exists, ctx);
}

bool resolve_visual_atlas_path(const char* mod_dir, const char* game_dir,
                               const ExternalPackList* ext_packs,
                               char* out_path, size_t out_cap,
                               FileExistsFn file_exists, void* ctx) {
    if (!out_path || out_cap == 0 || !file_exists)
        return false;
    out_path[0] = '\0';

    if (ext_packs && game_dir && game_dir[0] != '\0') {
        const ExternalPackEntry* active = get_active_external_pack(*ext_packs);
        if (active && active->has_atlas != 0u) {
            char rel[kMaxNameLen + 32u];
            str_copy(rel, sizeof(rel), active->in_dt_mods != 0u ? "dt_mods/" : "mods/");
            if (str_append(rel, sizeof(rel), active->id)
                && str_append(rel, sizeof(rel), "/materials.dtmat")
                && append_joined_path(game_dir, rel, out_path, out_cap)
                && file_exists(out_path, ctx)) {
                return true;
            }
            out_path[0] = '\0';
        }
    }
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

namespace {

bool parse_vs_isg_texcoords(const uint8_t* dxbc, size_t size,
                            uint32_t& out_mask, uint32_t (&out_comp_type)[12], bool& out_has_instance_id) {
    out_mask = 0u;
    for (uint32_t i = 0; i < 12u; ++i)
        out_comp_type[i] = 0u;
    out_has_instance_id = false;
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
                out_has_instance_id = true;
            } else if (cstr_eq_ci_bounded(sptr, smax, "TEXCOORD") && sem_idx < 32u) {
                out_mask |= (1u << sem_idx);
                if (sem_idx < 12u)
                    out_comp_type[sem_idx] = comp_type;
            }
        }
        return true;
    }
    return false;
}

} // namespace

bool detect_vs_geo_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out) {
    out = {0u, 0u, 0u, 0u, 0u, 0u};
    uint32_t texcoord_mask = 0u;
    uint32_t tc_comp_type[12]{};
    bool has_instance_id = false;
    if (!parse_vs_isg_texcoords(dxbc, size, texcoord_mask, tc_comp_type, has_instance_id))
        return false;

    // Patched Heavy part_vs: SV_InstanceID + FLOAT32 TEXCOORD6 & TEXCOORD7 (geo slot 3);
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

    // Patched Heavy mesh_vs: no SV_InstanceID + FLOAT32 TEXCOORD5 & TEXCOORD6 (geo slot 2);
    // optionally also declares FLOAT32 TEXCOORD3 & TEXCOORD4 (vopt slot 1).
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

bool detect_vs_vopt_only_layout(const uint8_t* dxbc, size_t size, VsGeoLayout& out) {
    out = {0u, 0u, 0u, 0u, 0u, 0u};
    uint32_t texcoord_mask = 0u;
    uint32_t tc_comp_type[12]{};
    bool has_instance_id = false;
    if (!parse_vs_isg_texcoords(dxbc, size, texcoord_mask, tc_comp_type, has_instance_id))
        return false;

    // Clean 1K part_vs: SV_InstanceID + FLOAT32 TEXCOORD4 & TEXCOORD5 (vopt slot 2), NO GeoVert8 (6/7).
    if (has_instance_id && (texcoord_mask & 0x30u) == 0x30u && (texcoord_mask & 0xC0u) == 0u
        && tc_comp_type[4] == 3u && tc_comp_type[5] == 3u) {
        out.vopt_slot = 2u;
        out.vopt_uv_loc = 4u;
        out.vopt_tan_loc = 5u;
        return true;
    }

    // Clean 1K mesh_vs: no SV_InstanceID + FLOAT32 TEXCOORD3 & TEXCOORD4 (vopt slot 1), NO GeoVert8 (5/6).
    if (!has_instance_id && (texcoord_mask & 0x18u) == 0x18u && (texcoord_mask & 0x60u) == 0u
        && tc_comp_type[3] == 3u && tc_comp_type[4] == 3u) {
        out.vopt_slot = 1u;
        out.vopt_uv_loc = 3u;
        out.vopt_tan_loc = 4u;
        return true;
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
    const bool want_geo = (layout.geo_slot != 0u);
    const bool want_vopt = include_dummy_vopt_slot && (layout.vopt_slot != 0u);
    if (!want_geo && !want_vopt)
        return false;
    if ((src_vb_count > 0u && !src_vbs) || (src_attr_count > 0u && !src_attrs))
        return false;

    bool has_vopt_already = false;
    for (uint32_t i = 0; i < src_vb_count; ++i) {
        if (want_geo && src_vbs[i].slot == layout.geo_slot)
            return false;
        if (layout.vopt_slot != 0u && src_vbs[i].slot == layout.vopt_slot)
            has_vopt_already = true;
    }
    for (uint32_t i = 0; i < src_attr_count; ++i) {
        if (want_geo && (src_attrs[i].location == layout.geo_attr0_loc || src_attrs[i].location == layout.geo_attr1_loc))
            return false;
        if (layout.vopt_slot != 0u
            && (src_attrs[i].location == layout.vopt_uv_loc || src_attrs[i].location == layout.vopt_tan_loc)) {
            has_vopt_already = true;
        }
    }

    const bool add_vopt = want_vopt && !has_vopt_already;
    if (!want_geo && !add_vopt)
        return false;
    const uint32_t extra_vbs = (want_geo ? 1u : 0u) + (add_vopt ? 1u : 0u);
    const uint32_t extra_attrs = extra_vbs * 2u;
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

    if (want_geo) {
        dst_vbs[vb_n++] = {layout.geo_slot, kGeoStrideBytes, kSdlVertexInputRateVertex, 0u};
        dst_attrs[attr_n++] = {layout.geo_attr0_loc, layout.geo_slot, kSdlVertexFmtUbyte4Norm, 0u};
        dst_attrs[attr_n++] = {layout.geo_attr1_loc, layout.geo_slot, kSdlVertexFmtByte4Norm, 4u};
    }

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
        if (mw > 1u) mw >>= 1;
        if (mh > 1u) mh >>= 1;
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

    const float* vp = view_cb;
    const float* v = view_cb + 48;

    auto m = [](const float* mat, int row, int col) -> float {
        return mat[4 * col + row];
    };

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
        slots[i] = {nullptr, 0u, 0u, nullptr, 0u, nullptr, 0u, 0u, 0u, 0u, {0u, 0u}};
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
    slots[victim] = {pass, 0u, 0u, nullptr, 0u, nullptr, 0u, clock, 0u, 0u, {0u, 0u}};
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
        st->slot1_vb = nullptr;
        st->slot1_offset = 0u;
        st->is_grass_pipeline = 0u;
        st->slot1_clobbered_by_vo = 0u;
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
            slots[i].slot1_clobbered_by_vo = 0u;
        }
    }
}

void PassBindTracker::on_bind_slot1_vb(void* pass, void* slot1_vb, uint32_t slot1_offset) {
    PassBindState* st = touch_pass(pass);
    if (!st)
        return;
    st->slot1_vb = slot1_vb;
    st->slot1_offset = slot1_offset;
    st->slot1_clobbered_by_vo = 0u;
}

bool PassBindTracker::is_grass_bound(void* pass) const {
    if (!pass)
        return false;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        if (slots[i].pass == pass)
            return slots[i].is_grass_pipeline != 0u;
    }
    return false;
}

void PassBindTracker::sync_grass_fast_state(void*& out_single_pass, uint32_t& out_count) const {
    void* single = nullptr;
    uint32_t count = 0u;
    for (uint32_t i = 0; i < kMaxTrackedPasses; ++i) {
        if (slots[i].pass != nullptr && slots[i].is_grass_pipeline != 0u) {
            if (count == 0u)
                single = slots[i].pass;
            ++count;
        }
    }
    out_single_pass = (count == 1u) ? single : nullptr;
    out_count = count;
}

GeoBindDecision PassBindTracker::on_bind_pipeline(
    void* pass, uint32_t geo_slot, uint32_t dummy_vopt_slot, uint8_t is_grass_pipeline,
    const HandleMap<kGeoMapCap, MeshGeoBinding>& mesh_geo_map,
    void* dummy_vb) {
    GeoBindDecision dec{};
    PassBindState* st = touch_pass(pass);
    if (!st)
        return dec;
    st->geo_slot = geo_slot;
    st->dummy_vopt_slot = dummy_vopt_slot;
    st->is_grass_pipeline = is_grass_pipeline;
    // Restore the game's slot-1 VB (e.g. part_vs mesh_prims) when leaving a standalone mesh_vs
    // pipeline whose dummy_vopt_slot clobbered slot 1.
    if (dummy_vopt_slot != 1u && st->slot1_clobbered_by_vo != 0u) {
        if (st->slot1_vb != nullptr) {
            dec.restore_slot1 = true;
            dec.restore_slot1_buffer = st->slot1_vb;
            dec.restore_slot1_offset = st->slot1_offset;
        }
        st->slot1_clobbered_by_vo = 0u;
    }
    if (geo_slot == 0u && dummy_vopt_slot == 0u)
        return dec;
    const GeoBindDecision b = resolve_geo_binding(geo_slot, dummy_vopt_slot, st->slot0_vb, st->slot0_offset,
                                                  mesh_geo_map, dummy_vb);
    dec.bind_geo = b.bind_geo;
    dec.geo_slot = b.geo_slot;
    dec.geo_buffer = b.geo_buffer;
    dec.geo_offset = b.geo_offset;
    dec.bind_dummy_vopt = b.bind_dummy_vopt;
    dec.dummy_vopt_slot = b.dummy_vopt_slot;
    dec.dummy_vopt_buffer = b.dummy_vopt_buffer;
    if (dec.bind_dummy_vopt && dec.dummy_vopt_slot == 1u)
        st->slot1_clobbered_by_vo = 1u;
    return dec;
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
    GeoBindDecision dec = resolve_geo_binding(st->geo_slot, st->dummy_vopt_slot, st->slot0_vb, st->slot0_offset,
                                              mesh_geo_map, dummy_vb);
    if (dec.bind_dummy_vopt && dec.dummy_vopt_slot == 1u)
        st->slot1_clobbered_by_vo = 1u;
    return dec;
}

} // namespace dt_vo
