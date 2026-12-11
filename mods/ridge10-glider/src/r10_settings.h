#pragma once

#include "r10_flight.h"
#include "r10_hud.h"
#include "r10_paint.h"

namespace r10 {

constexpr size_t kSettingsTomlCapacity = 1024u;

namespace settings_detail {

inline bool parse_toml_bool(const char* text, const char* key, bool& out) {
    if (!text || !key) return false;
    size_t klen = 0u;
    while (key[klen]) ++klen;
    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        bool match = true;
        for (size_t i = 0u; i < klen; ++i) {
            if (p[i] != key[i]) { match = false; break; }
        }
        if (match) {
            const char* q = p + klen;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q == '=') {
                ++q;
                while (*q == ' ' || *q == '\t') ++q;
                if (q[0] == 't' && q[1] == 'r' && q[2] == 'u' && q[3] == 'e') { out = true; return true; }
                if (q[0] == 'f' && q[1] == 'a' && q[2] == 'l' && q[3] == 's' && q[4] == 'e') { out = false; return true; }
            }
        }
        while (*p && *p != '\n') ++p;
    }
    return false;
}

inline bool parse_toml_int(const char* text, const char* key, int32_t& out) {
    if (!text || !key) return false;
    size_t klen = 0u;
    while (key[klen]) ++klen;
    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        bool match = true;
        for (size_t i = 0u; i < klen; ++i) {
            if (p[i] != key[i]) { match = false; break; }
        }
        if (match) {
            const char* q = p + klen;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q == '=') {
                ++q;
                while (*q == ' ' || *q == '\t') ++q;
                int32_t sign = 1;
                if (*q == '-') { sign = -1; ++q; }
                if (*q >= '0' && *q <= '9') {
                    int32_t val = 0;
                    while (*q >= '0' && *q <= '9') { val = val * 10 + (*q - '0'); ++q; }
                    out = val * sign;
                    return true;
                }
            }
        }
        while (*p && *p != '\n') ++p;
    }
    return false;
}

} // namespace settings_detail

template<class Load, class Release, class Missing>
bool read_settings_file(const char* path, GliderSettings& settings, GliderPaintState& paint,
                        Load load, Release release, Missing missing) {
    size_t bytes = 0u;
    auto* data = static_cast<char*>(load(path, &bytes));
    if (!data) return missing(path);

    settings_detail::parse_toml_bool(data, "enabled", settings.enabled);
    settings_detail::parse_toml_bool(data, "ridge_lift", settings.ridge_lift);
    settings_detail::parse_toml_bool(data, "thermals", settings.thermals);
    settings_detail::parse_toml_bool(data, "show_hud", settings.show_hud);
    settings_detail::parse_toml_bool(data, "invert_pitch", settings.invert_pitch);
    settings_detail::parse_toml_bool(data, "default_first_person", settings.default_first_person);
    settings_detail::parse_toml_bool(data, "deploy_diagnostics", settings.deploy_diagnostics);
    int32_t vol_pct = 85;
    if (settings_detail::parse_toml_int(data, "audio_volume_pct", vol_pct)) {
        settings.audio_volume = clampf(static_cast<float>(vol_pct) / 100.0f, 0.0f, 1.5f);
    }
    int32_t min_cm = 45;
    if (settings_detail::parse_toml_int(data, "min_deploy_cm", min_cm)) {
        settings.min_deploy_agl_m = clampf(static_cast<float>(min_cm) / 100.0f, 0.25f, 2.50f);
    }
    parse_paint_toml(data, paint);
    release(data);
    return true;
}

inline size_t write_settings_toml(const GliderSettings& settings, const GliderPaintState& paint,
                                  char (&out)[kSettingsTomlCapacity]) {
    out[0] = '\0';
    auto append_kv_b = [&](const char* k, bool v) {
        paint_detail::append_str(out, sizeof(out), k);
        paint_detail::append_str(out, sizeof(out), v ? " = true\n" : " = false\n");
    };
    auto append_kv_i = [&](const char* k, int32_t v) {
        paint_detail::append_str(out, sizeof(out), k);
        paint_detail::append_str(out, sizeof(out), " = ");
        r10_hud::StrBuf num;
        num.put_int(v);
        paint_detail::append_str(out, sizeof(out), num.data);
        paint_detail::append_str(out, sizeof(out), "\n");
    };
    paint_detail::append_str(out, sizeof(out), "# RIDGE 10 Hang Glider settings\n");
    append_kv_b("enabled", settings.enabled);
    append_kv_b("ridge_lift", settings.ridge_lift);
    append_kv_b("thermals", settings.thermals);
    append_kv_b("show_hud", settings.show_hud);
    append_kv_b("invert_pitch", settings.invert_pitch);
    append_kv_b("default_first_person", settings.default_first_person);
    append_kv_b("deploy_diagnostics", settings.deploy_diagnostics);
    append_kv_i("audio_volume_pct", static_cast<int32_t>(settings.audio_volume * 100.0f + 0.5f));
    append_kv_i("min_deploy_cm", static_cast<int32_t>(settings.min_deploy_agl_m * 100.0f + 0.5f));
    append_paint_toml_lines(paint, out, sizeof(out));

    size_t len = 0u;
    while (out[len]) ++len;
    return len;
}

} // namespace r10
