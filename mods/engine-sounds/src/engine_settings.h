#pragma once

#include "dt_control_settings_file.h"
#include "engine_voice_pool.h"

namespace dt_eng_mod {

constexpr size_t kSettingsTomlCapacity = 2048u;

enum class SettingsField : uint8_t {
    None = 0u,
    MasterGain = 1u << 0u,
    StockMode = 1u << 1u,
    LayerMix = 1u << 2u,
    TrackGain = 1u << 3u,
};

class SettingsFile {
public:
    bool ready() const { return file_.ready(); }
    bool needs_service() const { return file_.needs_service(); }

    void changed(SettingsField field = SettingsField::None) {
        if (file_.ready()) {
            file_.changed();
        } else {
            early_changes_ |= static_cast<uint8_t>(field);
        }
    }

    template<class Read, class Write>
    void service(uint64_t now_ms, Read read, Write write) {
        auto read_current = [&] { return read(early_changes_); };
        file_.service(now_ms, read_current, [] {}, write);
        if (file_.ready() && early_changes_ != 0u) {
            early_changes_ = 0u;
            file_.changed();
            file_.service(now_ms, read_current, [] {}, write);
        }
    }

private:
    dt_control_settings::FileState file_;
    uint8_t early_changes_ = 0u;
};

#if defined(DT_ENGINE_COMPACT_LOGS)
[[gnu::noinline]]
#endif
inline bool cstr_append(char* dst, size_t cap, const char* src) {
    size_t pos = 0;
    while (pos < cap && dst[pos]) ++pos;
    for (size_t i = 0; src && src[i]; ++i) {
        if (pos + 1 >= cap) {
            if (cap) dst[cap - 1] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    if (cap) dst[pos] = '\0';
    return true;
}

#if defined(DT_ENGINE_COMPACT_LOGS)
[[gnu::noinline]]
#endif
inline void append_u32(char* dst, size_t cap, uint32_t v) {
    char tmp[16];
    size_t n = 0;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0; i < n; ++i) rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    cstr_append(dst, cap, rev);
}

inline void read_settings_toml(EngineSoundSettings& settings, const char* raw, size_t len,
                               bool can_replace_stock, uint8_t early_changes,
                               bool* diagnostics_logging = nullptr) {
    EngineSoundSettings loaded = settings;
    size_t pos = 0u;
    while (pos < len) {
        size_t line_start = pos;
        while (pos < len && raw[pos] != '\n' && raw[pos] != '\r') ++pos;
        size_t line_len = pos - line_start;
        while (pos < len && (raw[pos] == '\n' || raw[pos] == '\r')) ++pos;
        if (line_len == 0u || raw[line_start] == '#') continue;

        auto parse_key_u32 = [&](const char* key, uint32_t& out_val) -> bool {
            size_t klen = 0u;
            while (key[klen]) ++klen;
            if (line_len <= klen + 1u) return false;
            for (size_t i = 0; i < klen; ++i) {
                if (raw[line_start + i] != key[i]) return false;
            }
            size_t p = line_start + klen;
            while (p < line_start + line_len && (raw[p] == ' ' || raw[p] == '=' || raw[p] == '\t')) ++p;
            uint32_t v = 0u;
            bool any = false;
            while (p < line_start + line_len && raw[p] >= '0' && raw[p] <= '9') {
                v = v * 10u + static_cast<uint32_t>(raw[p] - '0');
                any = true;
                ++p;
            }
            if (!any) return false;
            out_val = v;
            return true;
        };

        uint32_t val = 0u;
        if (parse_key_u32("master_gain_pct", val)) {
            if (val > 150u) val = 150u;
            loaded.master_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("stock_mode", val)) {
            if (val <= DT_ENG_STOCK_REPLACE) {
                loaded.stock_mode = can_replace_stock ? val : DT_ENG_STOCK_CUSTOM_ONLY;
            }
        } else if (parse_key_u32("diagnostics_logging", val)) {
            if (diagnostics_logging) *diagnostics_logging = (val == 1u);
        } else if (parse_key_u32("muted", val)) {
            loaded.muted = (val != 0u);
        } else if (parse_key_u32("combustion_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.combustion_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("overrun_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.overrun_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("turbo_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.turbo_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("cvt_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.cvt_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("gravel_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.gravel_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("track_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.track_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("shots_pct", val)) {
            if (val > 200u) val = 200u;
            loaded.layer_mix.shots_gain = static_cast<float>(val) * 0.01f;
        }
    }

    auto changed = [early_changes](SettingsField field) {
        return (early_changes & static_cast<uint8_t>(field)) != 0u;
    };
    if (changed(SettingsField::MasterGain)) loaded.master_gain = settings.master_gain;
    if (changed(SettingsField::StockMode)) loaded.stock_mode = settings.stock_mode;

    // The public layer mix setter leaves the separately controlled track gain untouched.
    const float track_gain = changed(SettingsField::TrackGain) ? settings.layer_mix.track_gain : loaded.layer_mix.track_gain;
    if (changed(SettingsField::LayerMix)) loaded.layer_mix = settings.layer_mix;
    loaded.layer_mix.track_gain = track_gain;
    settings = loaded;
}

inline size_t write_settings_toml(const EngineSoundSettings& settings, char (&out)[kSettingsTomlCapacity],
                                  bool diagnostics_logging = false) {
    auto to_pct = [](float v, float hi) -> uint32_t {
        return static_cast<uint32_t>(dt_eng::clampf(v, 0.0f, hi) * 100.0f + 0.5f);
    };
    const auto& lm = settings.layer_mix;
    out[0] = '\0';
    cstr_append(out, sizeof(out), "# Dirt Town Engine Sounds Mod settings\nmaster_gain_pct = ");
    append_u32(out, sizeof(out), to_pct(settings.master_gain, 1.5f));
    cstr_append(out, sizeof(out), "\nstock_mode = ");
    append_u32(out, sizeof(out), settings.stock_mode);
    cstr_append(out, sizeof(out), "\nmuted = ");
    append_u32(out, sizeof(out), settings.muted ? 1u : 0u);
    cstr_append(out, sizeof(out), "\ncombustion_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.combustion_gain, 2.0f));
    cstr_append(out, sizeof(out), "\noverrun_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.overrun_gain, 2.0f));
    cstr_append(out, sizeof(out), "\nturbo_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.turbo_gain, 2.0f));
    cstr_append(out, sizeof(out), "\ncvt_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.cvt_gain, 2.0f));
    cstr_append(out, sizeof(out), "\ngravel_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.gravel_gain, 2.0f));
    cstr_append(out, sizeof(out), "\ntrack_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.track_gain, 2.0f));
    cstr_append(out, sizeof(out), "\nshots_pct = ");
    append_u32(out, sizeof(out), to_pct(lm.shots_gain, 2.0f));
    cstr_append(out, sizeof(out), "\n# Opt-in audio health diagnostics: at most 60 lines, 5 seconds apart per session.\ndiagnostics_logging = ");
    append_u32(out, sizeof(out), diagnostics_logging ? 1u : 0u);
    cstr_append(out, sizeof(out), "\n");

    size_t len = 0u;
    while (out[len]) ++len;
    return len;
}

} // namespace dt_eng_mod
