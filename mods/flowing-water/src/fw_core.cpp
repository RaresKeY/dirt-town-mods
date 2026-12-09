#include "fw_core.h"

namespace dt_fw {

namespace {

inline char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool approx_eq(float a, float b) {
    const float d = a - b;
    return d > -0.005f && d < 0.005f;
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8u)
         | (static_cast<uint32_t>(p[2]) << 16u)
         | (static_cast<uint32_t>(p[3]) << 24u);
}

bool parse_float_simple(const char* s, float& out) {
    if (!s || !s[0]) return false;
    size_t i = 0u;
    bool neg = false;
    if (s[i] == '-') { neg = true; ++i; }
    else if (s[i] == '+') { ++i; }
    bool any_digit = false;
    double acc = 0.0;
    while (s[i] >= '0' && s[i] <= '9') {
        any_digit = true;
        acc = acc * 10.0 + static_cast<double>(s[i] - '0');
        ++i;
    }
    if (s[i] == '.') {
        ++i;
        double scale = 0.1;
        while (s[i] >= '0' && s[i] <= '9') {
            any_digit = true;
            acc += static_cast<double>(s[i] - '0') * scale;
            scale *= 0.1;
            ++i;
        }
    }
    if (!any_digit || s[i] != '\0') return false;
    out = static_cast<float>(neg ? -acc : acc);
    return true;
}

void append_float_2dp(char* dst, size_t cap, float v) {
    if (v < 0.0f) {
        str_append(dst, cap, "-");
        v = -v;
    }
    const uint32_t hundredths = static_cast<uint32_t>(v * 100.0f + 0.5f);
    const uint32_t whole = hundredths / 100u;
    const uint32_t frac = hundredths % 100u;
    str_append_uint(dst, cap, whole);
    str_append(dst, cap, ".");
    if (frac < 10u) str_append(dst, cap, "0");
    str_append_uint(dst, cap, frac);
}

} // namespace

size_t str_len(const char* s) {
    size_t n = 0u;
    if (!s) return 0u;
    while (s[n] != '\0') ++n;
    return n;
}

void str_copy(char* dst, size_t dst_cap, const char* src) {
    if (!dst || dst_cap == 0u) return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < dst_cap && src[i] != '\0') {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

void str_append(char* dst, size_t dst_cap, const char* src) {
    if (!dst || !src || dst_cap == 0u) return;
    size_t n = str_len(dst);
    size_t i = 0u;
    while (n + 1u < dst_cap && src[i] != '\0') {
        dst[n++] = src[i++];
    }
    dst[n] = '\0';
}

void str_append_uint(char* dst, size_t dst_cap, uint32_t v) {
    char tmp[16];
    size_t n = 0u;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0u; i < n; ++i)
        rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    str_append(dst, dst_cap, rev);
}

bool str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (*a != *b) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool str_ieq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (to_lower_ascii(*a) != to_lower_ascii(*b)) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

float clamp_param(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

WaterConfig make_preset_config(WaterPreset preset) {
    WaterConfig c{};
    c.preset = preset;
    c.master_enable = 1u;
    switch (preset) {
        case preset_classic_2d:
            c.ripple_strength   = 1.00f;
            c.flow_speed_scale  = 1.00f;
            c.foam_strength     = 1.00f;
            c.caustics_strength = 1.00f;
            c.sparkle_strength  = 1.00f;
            c.clarity_boost     = 1.00f;
            c.tint_richness     = 1.00f;
            c.shore_foam_scale  = 1.00f;
            c.sss_strength      = 1.00f;
            c.retro_stylized    = 0.00f;
            break;
        case preset_crisp_stream:
            c.ripple_strength   = 1.35f;
            c.flow_speed_scale  = 1.35f;
            c.foam_strength     = 1.35f;
            c.caustics_strength = 1.40f;
            c.sparkle_strength  = 1.45f;
            c.clarity_boost     = 1.40f;
            c.tint_richness     = 1.25f;
            c.shore_foam_scale  = 1.25f;
            c.sss_strength      = 1.25f;
            c.retro_stylized    = 0.00f;
            break;
        case preset_calm_glass:
            c.ripple_strength   = 0.55f;
            c.flow_speed_scale  = 0.70f;
            c.foam_strength     = 0.55f;
            c.caustics_strength = 0.70f;
            c.sparkle_strength  = 0.75f;
            c.clarity_boost     = 1.25f;
            c.tint_richness     = 0.85f;
            c.shore_foam_scale  = 0.65f;
            c.sss_strength      = 0.60f;
            c.retro_stylized    = 0.00f;
            break;
        case preset_stylized_2d:
            c.ripple_strength   = 1.10f;
            c.flow_speed_scale  = 1.15f;
            c.foam_strength     = 1.30f;
            c.caustics_strength = 1.45f;
            c.sparkle_strength  = 1.25f;
            c.clarity_boost     = 1.20f;
            c.tint_richness     = 1.35f;
            c.shore_foam_scale  = 1.40f;
            c.sss_strength      = 1.15f;
            c.retro_stylized    = 1.00f;
            break;
        case preset_stock:
            c.master_enable     = 0u;
            c.ripple_strength   = 0.00f;
            c.flow_speed_scale  = 1.00f;
            c.foam_strength     = 0.00f;
            c.caustics_strength = 0.00f;
            c.sparkle_strength  = 0.00f;
            c.clarity_boost     = 1.00f;
            c.tint_richness     = 0.00f;
            c.shore_foam_scale  = 0.00f;
            c.sss_strength      = 0.00f;
            c.retro_stylized    = 0.00f;
            break;
        case preset_custom:
        default:
            return make_preset_config(preset_classic_2d);
    }
    return c;
}

WaterPreset detect_preset(const WaterConfig& cfg) {
    if (cfg.master_enable == 0u)
        return preset_stock;
    constexpr WaterPreset kChecks[4] = {
        preset_classic_2d, preset_crisp_stream, preset_calm_glass, preset_stylized_2d
    };
    for (WaterPreset p : kChecks) {
        const WaterConfig ref = make_preset_config(p);
        if (approx_eq(cfg.ripple_strength, ref.ripple_strength)
            && approx_eq(cfg.flow_speed_scale, ref.flow_speed_scale)
            && approx_eq(cfg.foam_strength, ref.foam_strength)
            && approx_eq(cfg.caustics_strength, ref.caustics_strength)
            && approx_eq(cfg.sparkle_strength, ref.sparkle_strength)
            && approx_eq(cfg.clarity_boost, ref.clarity_boost)
            && approx_eq(cfg.retro_stylized, ref.retro_stylized)) {
            return p;
        }
    }
    return preset_custom;
}

const char* preset_label(WaterPreset preset) {
    switch (preset) {
        case preset_classic_2d:   return "Classic 2D Flow";
        case preset_crisp_stream: return "Crisp Stream";
        case preset_calm_glass:   return "Calm Glass";
        case preset_stylized_2d:  return "Stylized Retro 2D";
        case preset_stock:        return "Stock (Off)";
        case preset_custom:       return "Custom";
        default:                  return "Classic 2D Flow";
    }
}

const char* preset_toml_name(WaterPreset preset) {
    switch (preset) {
        case preset_classic_2d:   return "classic";
        case preset_crisp_stream: return "stream";
        case preset_calm_glass:   return "calm";
        case preset_stylized_2d:  return "stylized";
        case preset_stock:        return "stock";
        case preset_custom:       return "custom";
        default:                  return "classic";
    }
}

bool parse_preset_token(const char* text, WaterPreset& out) {
    if (!text || !text[0]) return false;
    if (str_ieq(text, "classic") || str_ieq(text, "classic_2d") || str_ieq(text, "default") || str_ieq(text, "on")) {
        out = preset_classic_2d;
        return true;
    }
    if (str_ieq(text, "stream") || str_ieq(text, "crisp") || str_ieq(text, "crisp_stream")) {
        out = preset_crisp_stream;
        return true;
    }
    if (str_ieq(text, "calm") || str_ieq(text, "glass") || str_ieq(text, "calm_glass")) {
        out = preset_calm_glass;
        return true;
    }
    if (str_ieq(text, "stylized") || str_ieq(text, "retro") || str_ieq(text, "stylized_2d")) {
        out = preset_stylized_2d;
        return true;
    }
    if (str_ieq(text, "stock") || str_ieq(text, "off") || str_ieq(text, "0")) {
        out = preset_stock;
        return true;
    }
    return false;
}

bool parse_config_toml(const char* text, size_t len, WaterConfig& out) {
    if (!text || len == 0u) return false;
    WaterConfig cfg = make_preset_config(preset_classic_2d);
    bool seen_any = false;

    size_t pos = 0u;
    while (pos < len) {
        while (pos < len && is_space(text[pos])) ++pos;
        if (pos >= len) break;
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n') ++line_end;

        // Strip comment
        size_t eff_end = pos;
        bool in_quote = false;
        while (eff_end < line_end) {
            if (text[eff_end] == '"') in_quote = !in_quote;
            else if (text[eff_end] == '#' && !in_quote) break;
            ++eff_end;
        }
        while (eff_end > pos && is_space(text[eff_end - 1u])) --eff_end;

        // Find '='
        size_t eq = pos;
        while (eq < eff_end && text[eq] != '=') ++eq;
        if (eq < eff_end) {
            size_t k_end = eq;
            while (k_end > pos && is_space(text[k_end - 1u])) --k_end;
            size_t v_beg = eq + 1u;
            while (v_beg < eff_end && is_space(text[v_beg])) ++v_beg;
            size_t v_end = eff_end;
            if (v_end >= v_beg + 2u && text[v_beg] == '"' && text[v_end - 1u] == '"') {
                ++v_beg; --v_end;
            }
            char key[48];
            char val[64];
            size_t kn = (k_end - pos < sizeof(key) - 1u) ? (k_end - pos) : (sizeof(key) - 1u);
            size_t vn = (v_end - v_beg < sizeof(val) - 1u) ? (v_end - v_beg) : (sizeof(val) - 1u);
            for (size_t i = 0u; i < kn; ++i) key[i] = text[pos + i];
            key[kn] = '\0';
            for (size_t i = 0u; i < vn; ++i) val[i] = text[v_beg + i];
            val[vn] = '\0';

            float fval = 0.0f;
            if (str_ieq(key, "preset")) {
                WaterPreset p{};
                if (parse_preset_token(val, p)) {
                    cfg = make_preset_config(p);
                    seen_any = true;
                }
            } else if (str_ieq(key, "enabled")) {
                cfg.master_enable = (str_ieq(val, "true") || str_ieq(val, "1")) ? 1u : 0u;
                seen_any = true;
            } else if (str_ieq(key, "ripple_strength") && parse_float_simple(val, fval)) {
                cfg.ripple_strength = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "flow_speed") && parse_float_simple(val, fval)) {
                cfg.flow_speed_scale = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "foam_strength") && parse_float_simple(val, fval)) {
                cfg.foam_strength = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "caustics_strength") && parse_float_simple(val, fval)) {
                cfg.caustics_strength = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "sparkle_strength") && parse_float_simple(val, fval)) {
                cfg.sparkle_strength = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "clarity_boost") && parse_float_simple(val, fval)) {
                cfg.clarity_boost = clamp_param(fval, 0.0f, 2.0f);
                seen_any = true;
            } else if (str_ieq(key, "retro_stylized") && parse_float_simple(val, fval)) {
                cfg.retro_stylized = clamp_param(fval, 0.0f, 1.0f);
                seen_any = true;
            }
        }
        pos = (line_end < len) ? (line_end + 1u) : len;
    }
    if (!seen_any) return false;
    cfg.preset = detect_preset(cfg);
    out = cfg;
    return true;
}

size_t format_config_toml(const WaterConfig& cfg, char* out, size_t out_cap) {
    if (!out || out_cap == 0u) return 0u;
    out[0] = '\0';
    str_append(out, out_cap, "# Dirt Town Flowing Water configuration\n");
    str_append(out, out_cap, "preset = \"");
    str_append(out, out_cap, preset_toml_name(detect_preset(cfg)));
    str_append(out, out_cap, "\"\n");
    str_append(out, out_cap, cfg.master_enable ? "enabled = true\n" : "enabled = false\n");
    str_append(out, out_cap, "ripple_strength = "); append_float_2dp(out, out_cap, cfg.ripple_strength); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "flow_speed = ");      append_float_2dp(out, out_cap, cfg.flow_speed_scale); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "foam_strength = ");   append_float_2dp(out, out_cap, cfg.foam_strength); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "caustics_strength = "); append_float_2dp(out, out_cap, cfg.caustics_strength); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "sparkle_strength = "); append_float_2dp(out, out_cap, cfg.sparkle_strength); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "clarity_boost = ");   append_float_2dp(out, out_cap, cfg.clarity_boost); str_append(out, out_cap, "\n");
    str_append(out, out_cap, "retro_stylized = ");  append_float_2dp(out, out_cap, cfg.retro_stylized); str_append(out, out_cap, "\n");
    return str_len(out);
}

void format_strength_label(float val, char* out, size_t out_cap) {
    if (!out || out_cap == 0u) return;
    if (val <= 0.01f) {
        str_copy(out, out_cap, "Off (0%)");
        return;
    }
    const uint32_t pct = static_cast<uint32_t>(val * 100.0f + 0.5f);
    out[0] = '\0';
    if (pct <= 60u) str_append(out, out_cap, "Low (");
    else if (pct <= 115u) str_append(out, out_cap, "Standard (");
    else str_append(out, out_cap, "Strong (");
    str_append_uint(out, out_cap, pct);
    str_append(out, out_cap, "%)");
}

WaterParams build_water_params(const WaterConfig& cfg, float elapsed_time_s) {
    WaterParams p{};
    const float en = (cfg.master_enable != 0u) ? 1.0f : 0.0f;
    p.wp_weights[0] = en;
    p.wp_weights[1] = clamp_param(cfg.ripple_strength, 0.0f, 2.0f);
    p.wp_weights[2] = clamp_param(cfg.foam_strength, 0.0f, 2.0f);
    p.wp_weights[3] = clamp_param(cfg.caustics_strength, 0.0f, 2.0f);

    p.wp_flow[0] = elapsed_time_s;
    p.wp_flow[1] = clamp_param(cfg.flow_speed_scale, 0.0f, 2.0f);
    p.wp_flow[2] = clamp_param(cfg.sparkle_strength, 0.0f, 2.0f);
    p.wp_flow[3] = clamp_param(cfg.clarity_boost, 0.0f, 2.0f);

    p.wp_style[0] = clamp_param(cfg.tint_richness, 0.0f, 2.0f);
    p.wp_style[1] = clamp_param(cfg.shore_foam_scale, 0.0f, 2.0f);
    p.wp_style[2] = clamp_param(cfg.sss_strength, 0.0f, 2.0f);
    p.wp_style[3] = clamp_param(cfg.retro_stylized, 0.0f, 1.0f);

    // Distance LOD & UV tile densities (meters^-1): bold readable ~5.5m river tile, ~15m ocean swell tile.
    p.wp_lod[0] = 65.0f;
    p.wp_lod[1] = 260.0f;
    p.wp_lod[2] = 0.065f;
    p.wp_lod[3] = 0.18f;
    return p;
}

bool extract_shader_stem(const char* stock_path, char* out_stem, size_t out_cap) {
    if (!stock_path || !out_stem || out_cap == 0u) return false;
    const char* base = stock_path;
    for (const char* p = stock_path; *p; ++p) {
        if (*p == '/' || *p == '\\')
            base = p + 1;
    }
    const size_t blen = str_len(base);
    if (blen < 6u) return false;
    if (!str_ieq(base + blen - 5u, ".dxil")) return false;
    const size_t stem_len = blen - 5u;
    if (stem_len == 0u || stem_len + 1u > out_cap) return false;
    for (size_t i = 0u; i < stem_len; ++i)
        out_stem[i] = to_lower_ascii(base[i]);
    out_stem[stem_len] = '\0';
    return true;
}

bool is_water_shader_stem(const char* stem) {
    if (!stem) return false;
    return str_ieq(stem, "water_patch_fs")
        || str_ieq(stem, "water_patch_culvert_fs")
        || str_ieq(stem, "water_fs");
}

bool resolve_water_shader_override(const char* mod_dir, const char* stock_path,
                                   char* out_path, size_t out_cap,
                                   FileExistsFn file_exists, void* user) {
    if (!mod_dir || !mod_dir[0] || !stock_path || !out_path || out_cap == 0u)
        return false;
    char stem[kMaxNameLen];
    if (!extract_shader_stem(stock_path, stem, sizeof(stem)))
        return false;
    if (!is_water_shader_stem(stem))
        return false;

    out_path[0] = '\0';
    str_copy(out_path, out_cap, mod_dir);
    const size_t mlen = str_len(out_path);
    if (mlen > 0u && out_path[mlen - 1u] != '\\' && out_path[mlen - 1u] != '/')
        str_append(out_path, out_cap, "\\");
    str_append(out_path, out_cap, "shaders\\");
    str_append(out_path, out_cap, stem);
    str_append(out_path, out_cap, ".dxil");

    if (file_exists && !file_exists(out_path, user))
        return false;
    return true;
}

bool parse_dxil_psv0_resources(const uint8_t* code, size_t code_size, Psv0Resources& out) {
    out = {};
    if (!code || code_size < 32u) return false;
    if (code[0] != 'D' || code[1] != 'X' || code[2] != 'B' || code[3] != 'C') return false;
    const uint32_t total = read_u32_le(code + 24u);
    const uint32_t part_count = read_u32_le(code + 28u);
    if (total > code_size || part_count > 64u || 32u + part_count * 4u > code_size)
        return false;

    for (uint32_t i = 0u; i < part_count; ++i) {
        const uint32_t off = read_u32_le(code + 32u + i * 4u);
        if (off + 8u > code_size) continue;
        const uint8_t* p = code + off;
        if (p[0] != 'P' || p[1] != 'S' || p[2] != 'V' || p[3] != '0') continue;
        const uint32_t plen = read_u32_le(p + 4u);
        if (off + 8u + plen > code_size || plen < 8u) return false;

        const uint8_t* body = p + 8u;
        const uint32_t info_size = read_u32_le(body);
        if (4u + info_size + 4u > plen) return false;
        const uint32_t res_count = read_u32_le(body + 4u + info_size);
        if (res_count == 0u) return true;
        if (4u + info_size + 8u > plen) return false;
        const uint32_t res_stride = read_u32_le(body + 4u + info_size + 4u);
        if (res_stride < 16u || res_count > 256u) return false;
        const size_t table_off = 4u + info_size + 8u;
        if (table_off + static_cast<size_t>(res_count) * res_stride > plen) return false;

        uint32_t max_smp_end = 0u;
        uint32_t max_cbv_end = 0u;
        for (uint32_t r = 0u; r < res_count; ++r) {
            const uint8_t* row = body + table_off + static_cast<size_t>(r) * res_stride;
            const uint32_t res_type = read_u32_le(row + 0u);
            const uint32_t space = read_u32_le(row + 4u);
            const uint32_t lo = read_u32_le(row + 8u);
            const uint32_t hi = read_u32_le(row + 12u);
            const uint32_t end = (hi >= lo && hi < 1024u) ? (hi + 1u) : (lo + 1u);
            // PSVResourceType: 1 = Sampler, 2 = CBV.
            if (res_type == 1u && space == 2u && hi >= lo && hi < 64u) {
                if (end > max_smp_end) max_smp_end = end;
            } else if (res_type == 2u && space == 3u && hi >= lo && hi < 16u) {
                if (end > max_cbv_end) max_cbv_end = end;
            }
        }
        out.space2_samplers = max_smp_end;
        out.space3_cbuffers = max_cbv_end;
        return true;
    }
    return false;
}

} // namespace dt_fw
