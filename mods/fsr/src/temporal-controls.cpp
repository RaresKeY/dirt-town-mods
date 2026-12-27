#include "fsr-mip-bias.h"
#include "fsr-sharpness.h"
#include "temporal-present.h"

namespace {

struct TemporalControls {
    bool off, saved_off, frame_off;
    uint8_t mip_bias_mode;        // 0 = Balanced (0.5x), 1 = Full (1.0x), 2 = Off
    uint8_t saved_mip_bias_mode;
    uint8_t sharpness_mode;       // 0 = Off, 1 = Low (0.25), 2 = Medium (0.50), 3 = High (0.80)
    uint8_t saved_sharpness_mode;
    uint8_t pad;
};
static_assert(sizeof(TemporalControls) <= 32);

struct TomlKey {
    size_t length;
    const char* text;
};

struct Point {
    float x, y;
};

uint8_t g_sharp_env_checked = 0u;
uint8_t g_sharp_env_override = 0xFFu;

extern "C" {
extern DT_HIDDEN TemporalControls dt_temporal_controls;
extern uint32_t dt_off_settings_render_scale;
extern void* dt_ptr_dt_stock_toml_find;
extern void* dt_ptr_dt_stock_toml_bool;
extern void* dt_ptr_dt_stock_toml_integer;
extern void* dt_ptr_dt_stock_save_machine_settings;
GAME_ABI const void* dt_stock_toml_find(const void* table, const TomlKey* key);
GAME_ABI bool dt_stock_toml_bool(const void* value, const bool* fallback);
GAME_ABI uint64_t dt_stock_toml_integer(const void* value);
GAME_ABI bool dt_stock_settings_equal(const void*, const void*);
GAME_ABI void* dt_stock_get_settings();
GAME_ABI void dt_stock_save_machine_settings(void* settings);
GAME_ABI void dt_stock_stream_init(void*);
GAME_ABI int dt_stock_fprintf(void* output, const char* format, ...);
GAME_ABI void dt_stock_render_size(void* renderer, uint32_t width, uint32_t height, float scale);
GAME_ABI const char* dt_translate(const char*);
GAME_ABI Point dt_ui_cursor();
GAME_ABI void dt_ui_set_cursor(const Point& point);
GAME_ABI Point dt_ui_available();
GAME_ABI void dt_ui_draw_label(int font, Point point, const char* label, float wrap, int color);
GAME_ABI void dt_ui_set_item_width(float width);
GAME_ABI bool dt_ui_begin_combo(const char* label, const char* preview, int flags);
GAME_ABI void dt_ui_end_combo();
GAME_ABI bool dt_ui_selectable(const char* label, bool selected, int flags, const Point& size);
GAME_ABI void dt_ui_default_focus();
}

void ensure_sharpness_env_checked() {
    if (g_sharp_env_checked)
        return;
    g_sharp_env_checked = 1u;
    char env[16]{};
    const uint32_t len = dt_get_env("DT_FSR_SHARPNESS", env, sizeof(env));
    if (len > 0u && len < sizeof(env)) {
        uint8_t parsed = 0u;
        if (dt_fsr::parse_sharpness_env_token(env, len, parsed))
            g_sharp_env_override = parsed;
    }
}

const char* scale_label() {
    const auto& present = dt_temporal_present;
    if (present.status == 3)
        return present.mode == mode_dlaa ? "FSR Native AA active" : "FSR active";
    if (present.status >= 4)
        return "FSR unavailable";
    return "Preset";
}

const void* toml_value(const void* table, const TomlKey* key, const void* end) {
    const auto* node = static_cast<const unsigned char*>(dt_stock_toml_find(table, key));
    return node == end ? nullptr : *reinterpret_cast<const void* const*>(node + 0x60);
}

bool begin_row(Point origin, float row_height, float fraction, const char* label,
               const char* id, const char* preview) {
    const float width = dt_ui_available().x;
    const float combo_width = width * fraction;
    dt_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, dt_translate(label), 0, 0);
    dt_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    dt_ui_set_item_width(combo_width);
    return dt_ui_begin_combo(id, preview, 1 << 2);
}

const char* preset_label(const TemporalPreset& preset) {
    return dt_translate(preset.mode == mode_dlaa && !allows_dlaa() ? "Native (100%)" : preset.label);
}

void persist_settings_now() {
    if (void* settings = dt_stock_get_settings(); settings && dt_ptr_dt_stock_save_machine_settings)
        dt_stock_save_machine_settings(settings);
}

uint32_t* live_render_scale_ptr() {
    void* settings = dt_stock_get_settings();
    if (!settings || dt_off_settings_render_scale == 0u)
        return nullptr;
    return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(settings) + dt_off_settings_render_scale);
}

void draw_upscaler_row(Point origin, float row_height, float fraction, const char* combo_id, bool immediate_save) {
    auto& controls = dt_temporal_controls;
    const bool forced_off = preferred_temporal_provider() == provider_off;
    const char* on = dt_translate("On");
    const char* off = dt_translate("Off");
    const char* preview = forced_off ? dt_translate("Off (launch override)") : (controls.off ? off : on);
    if (begin_row(origin, row_height, fraction, "Upscaler", combo_id, preview)) {
        if (forced_off) {
            dt_ui_selectable(preview, false, 1 << 3, {});
        } else {
            const bool was_off = controls.off;
            if (dt_ui_selectable(on, !was_off, 0, {}) && was_off) {
                temporal_controls_set(false);
                if (immediate_save)
                    persist_settings_now();
            }
            if (!was_off)
                dt_ui_default_focus();
            if (dt_ui_selectable(off, was_off, 0, {}) && !was_off) {
                temporal_controls_set(true);
                if (immediate_save)
                    persist_settings_now();
            }
            if (was_off)
                dt_ui_default_focus();
        }
        dt_ui_end_combo();
    }
}

void draw_quality_row(Point origin, float row_height, float fraction, const char* combo_id,
                      uint32_t* render_scale, bool immediate_save) {
    if (!render_scale)
        return;
    const auto& controls = dt_temporal_controls;
    const bool forced_off = preferred_temporal_provider() == provider_off;
    const auto* selected = temporal_preset_for_scale(*render_scale);
    const char* caption = controls.off || forced_off ? "Preset" : scale_label();
    const char* selected_label = preset_label(selected ? *selected : temporal_presets[0]);
    if (begin_row(origin, row_height, fraction, caption, combo_id, selected_label)) {
        for (const auto& preset : temporal_presets) {
            const bool current = &preset == selected;
            if (dt_ui_selectable(preset_label(preset), current, 0, {}) && !current) {
                *render_scale = preset.stored_percent;
                if (immediate_save)
                    persist_settings_now();
            }
            if (current)
                dt_ui_default_focus();
        }
        dt_ui_end_combo();
    }
}

void draw_sharpness_row(Point origin, float row_height, float fraction, const char* combo_id, bool immediate_save) {
    auto& controls = dt_temporal_controls;
    uint8_t env_mode = 0u;
    const bool env_locked = dt_fsr_env_sharpness(env_mode);
    const uint8_t effective = env_locked ? env_mode : temporal_fsr_sharpness_mode();
    const char* preview = dt_fsr::sharpness_mode_preview(effective, env_locked);
    if (begin_row(origin, row_height, fraction, "RCAS Sharpening", combo_id, preview)) {
        if (env_locked) {
            dt_ui_selectable("Locked by DT_FSR_SHARPNESS env###dt_fsr_sharp_env_lock", false, 1 << 3, {});
        } else {
            const char* labels[4] = {
                "Off###dt_fsr_sh_off",
                "Low (0.25)###dt_fsr_sh_low",
                "Medium (0.50)###dt_fsr_sh_med",
                "High (0.80)###dt_fsr_sh_high",
            };
            for (uint8_t s = 0u; s < 4u; ++s) {
                const bool cur = controls.sharpness_mode == s;
                if (dt_ui_selectable(labels[s], cur, 0, {}) && !cur) {
                    controls.sharpness_mode = s;
                    if (immediate_save)
                        persist_settings_now();
                }
                if (cur)
                    dt_ui_default_focus();
            }
        }
        dt_ui_end_combo();
    }
}

void draw_mip_bias_row(Point origin, float row_height, float fraction, const char* combo_id, bool immediate_save) {
    auto& controls = dt_temporal_controls;
    uint8_t env_mode = 0u;
    const bool env_locked = dt_fsr_env_mip_bias(env_mode);
    const uint8_t effective = env_locked ? env_mode : temporal_fsr_mip_bias_mode();
    const char* preview = dt_fsr::mip_bias_mode_preview(effective, env_locked);
    if (begin_row(origin, row_height, fraction, "Mip Bias", combo_id, preview)) {
        if (env_locked) {
            dt_ui_selectable("Locked by DT_FSR_MIP_BIAS env###dt_fsr_mip_env_lock", false, 1 << 3, {});
        } else {
            const char* labels[3] = {
                "Balanced (0.5x - Recommended)###dt_fsr_mip_bal",
                "Full (1.0x - Max Sharp)###dt_fsr_mip_full",
                "Off (Max FPS)###dt_fsr_mip_off",
            };
            for (uint8_t m = 0u; m < 3u; ++m) {
                const bool cur = controls.mip_bias_mode == m;
                if (dt_ui_selectable(labels[m], cur, 0, {}) && !cur) {
                    controls.mip_bias_mode = m;
                    if (immediate_save)
                        persist_settings_now();
                }
                if (cur)
                    dt_ui_default_focus();
            }
        }
        dt_ui_end_combo();
    }
}

} // namespace

bool temporal_frame_disabled() {
    return dt_temporal_controls.frame_off;
}

void temporal_controls_set(bool off) {
    dt_temporal_controls.off = off;
    dt_temporal_controls.frame_off = off || preferred_temporal_provider() == provider_off;
}

uint8_t temporal_fsr_mip_bias_mode() {
    return dt_temporal_controls.mip_bias_mode <= dt_fsr::kMipBiasOff
        ? dt_temporal_controls.mip_bias_mode
        : dt_fsr::kMipBiasBalanced;
}

uint8_t temporal_fsr_sharpness_mode() {
    return dt_temporal_controls.sharpness_mode <= dt_fsr::kSharpnessHigh
        ? dt_temporal_controls.sharpness_mode
        : dt_fsr::kSharpnessOff;
}

bool dt_fsr_env_sharpness(uint8_t& out_mode) {
    ensure_sharpness_env_checked();
    if (g_sharp_env_override == 0xFFu)
        return false;
    out_mode = g_sharp_env_override;
    return true;
}

uint8_t dt_fsr_effective_sharpness_mode() {
    uint8_t env_mode = 0u;
    if (dt_fsr_env_sharpness(env_mode))
        return env_mode;
    return temporal_fsr_sharpness_mode();
}

extern "C" GAME_ABI void dt_temporal_read_settings(const void* table, const TomlKey* stock_key,
                                                   const void* end, uint32_t* render_scale) {
    constexpr char key[] = "dt_upscaler_enabled";
    const TomlKey upscaler{sizeof(key) - 1, key};
    if (const void* value = toml_value(table, &upscaler, end)) {
        const bool enabled = true;
        dt_temporal_controls.off = dt_temporal_controls.saved_off = !dt_stock_toml_bool(value, &enabled);
    }
    constexpr char skey[] = "dt_fsr_sharpness";
    const TomlKey sharp_key{sizeof(skey) - 1, skey};
    if (const void* value = toml_value(table, &sharp_key, end)) {
        const uint64_t raw = dt_stock_toml_integer(value);
        const uint32_t parsed = static_cast<uint32_t>(raw);
        if ((raw & (UINT64_C(0xff) << 32)) && dt_fsr::is_valid_sharpness_mode(parsed)) {
            dt_temporal_controls.sharpness_mode = static_cast<uint8_t>(parsed);
            dt_temporal_controls.saved_sharpness_mode = static_cast<uint8_t>(parsed);
        }
    }
    constexpr char mkey[] = "dt_fsr_mip_bias";
    const TomlKey mip_key{sizeof(mkey) - 1, mkey};
    if (const void* value = toml_value(table, &mip_key, end)) {
        const uint64_t raw = dt_stock_toml_integer(value);
        const uint32_t parsed = static_cast<uint32_t>(raw);
        if ((raw & (UINT64_C(0xff) << 32)) && dt_fsr::is_valid_mip_bias_mode(parsed)) {
            dt_temporal_controls.mip_bias_mode = static_cast<uint8_t>(parsed);
            dt_temporal_controls.saved_mip_bias_mode = static_cast<uint8_t>(parsed);
        }
    }
    if (const void* value = toml_value(table, stock_key, end)) {
        const uint64_t raw = dt_stock_toml_integer(value);
        if ((raw & (UINT64_C(0xff) << 32)) && temporal_preset_for_scale(static_cast<uint32_t>(raw)))
            *render_scale = static_cast<uint32_t>(raw);
    }
}

extern "C" GAME_ABI void dt_temporal_read_settings_v2(const void* table, const TomlKey* stock_key,
                                                       const void*, uint32_t* render_scale) {
    using V2FindFn = const void* (GAME_ABI *)(const void*, const TomlKey*);
    using V2BoolFn = bool (GAME_ABI *)(const void* const*, bool);
    using V2IntFn = int32_t (GAME_ABI *)(const void* const*, int32_t);
    auto v2_find = reinterpret_cast<V2FindFn>(dt_ptr_dt_stock_toml_find);
    auto v2_bool = reinterpret_cast<V2BoolFn>(dt_ptr_dt_stock_toml_bool);
    auto v2_int = reinterpret_cast<V2IntFn>(dt_ptr_dt_stock_toml_integer);
    if (!v2_find || !v2_bool || !v2_int)
        return;
    constexpr char key[] = "dt_upscaler_enabled";
    const TomlKey upscaler{sizeof(key) - 1, key};
    if (const void* node = v2_find(table, &upscaler)) {
        dt_temporal_controls.off = dt_temporal_controls.saved_off = !v2_bool(&node, true);
    }
    constexpr char skey[] = "dt_fsr_sharpness";
    const TomlKey sharp_key{sizeof(skey) - 1, skey};
    if (const void* node = v2_find(table, &sharp_key)) {
        const int32_t raw = v2_int(&node, -1);
        if (raw >= 0 && dt_fsr::is_valid_sharpness_mode(static_cast<uint32_t>(raw))) {
            dt_temporal_controls.sharpness_mode = static_cast<uint8_t>(raw);
            dt_temporal_controls.saved_sharpness_mode = static_cast<uint8_t>(raw);
        }
    }
    constexpr char mkey[] = "dt_fsr_mip_bias";
    const TomlKey mip_key{sizeof(mkey) - 1, mkey};
    if (const void* node = v2_find(table, &mip_key)) {
        const int32_t raw = v2_int(&node, -1);
        if (raw >= 0 && dt_fsr::is_valid_mip_bias_mode(static_cast<uint32_t>(raw))) {
            dt_temporal_controls.mip_bias_mode = static_cast<uint8_t>(raw);
            dt_temporal_controls.saved_mip_bias_mode = static_cast<uint8_t>(raw);
        }
    }
    if (const void* node = v2_find(table, stock_key)) {
        const int32_t raw = v2_int(&node, -1);
        if (raw >= 0 && temporal_preset_for_scale(static_cast<uint32_t>(raw)))
            *render_scale = static_cast<uint32_t>(raw);
    }
}

extern "C" GAME_ABI bool dt_temporal_settings_equal(const void* current, const void* saved) {
    const auto& controls = dt_temporal_controls;
    return controls.off == controls.saved_off
        && controls.sharpness_mode == controls.saved_sharpness_mode
        && controls.mip_bias_mode == controls.saved_mip_bias_mode
        && dt_stock_settings_equal(current, saved);
}

extern "C" GAME_ABI void dt_temporal_write_settings(void* stream, void* output) {
    auto& controls = dt_temporal_controls;
    const bool ok_up = dt_stock_fprintf(output, controls.off ? "dt_upscaler_enabled = false\n"
                                                             : "dt_upscaler_enabled = true\n") > 0;
    const bool ok_sh = dt_stock_fprintf(output, "dt_fsr_sharpness = %u\n",
                                        static_cast<uint32_t>(temporal_fsr_sharpness_mode())) > 0;
    const bool ok_mip = dt_stock_fprintf(output, "dt_fsr_mip_bias = %u\n",
                                         static_cast<uint32_t>(temporal_fsr_mip_bias_mode())) > 0;
    if (ok_up && ok_sh && ok_mip) {
        controls.saved_off = controls.off;
        controls.saved_sharpness_mode = controls.sharpness_mode;
        controls.saved_mip_bias_mode = controls.mip_bias_mode;
    }
    dt_stock_stream_init(stream);
}

extern "C" GAME_ABI void dt_temporal_render_size(void* renderer, uint32_t width, uint32_t height, float scale) {
    auto& controls = dt_temporal_controls;
    controls.frame_off = controls.off || preferred_temporal_provider() == provider_off;
    if (controls.frame_off) {
        scale = 1.0f;
        dt_temporal_present.jitter_enabled = 0;
        dt_mip_bias_deactivate();
    } else if (const auto* preset = temporal_preset_for_scale(static_cast<uint32_t>(scale * 100.0f + 0.5f))) {
        scale = static_cast<float>(preset->numerator) / static_cast<float>(preset->denominator);
    }
    dt_stock_render_size(renderer, width, height, scale);
}

extern "C" GAME_ABI void dt_temporal_graphics(uint32_t* render_scale, float row_height) {
    Point origin = dt_ui_cursor();
    draw_upscaler_row(origin, row_height, 0.47f, "##DirtTownUpscaler", false);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_quality_row(origin, row_height, 0.62f, "##DirtTownUpscalerPreset", render_scale, false);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_sharpness_row(origin, row_height, 0.62f, "##DirtTownFsrSharpness", false);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_mip_bias_row(origin, row_height, 0.62f, "##DirtTownFsrMipBias", false);
    dt_ui_set_cursor({origin.x, origin.y + row_height});
}

extern "C" GAME_ABI void dt_temporal_mod_settings_section(float row_height, void*) {
    Point origin = dt_ui_cursor();
    draw_upscaler_row(origin, row_height, 0.48f, "##DirtTownModSettingsFsrUpscaler", true);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    if (uint32_t* render_scale = live_render_scale_ptr()) {
        draw_quality_row(origin, row_height, 0.56f, "##DirtTownModSettingsFsrQuality", render_scale, true);
        origin.y += row_height;
        dt_ui_set_cursor(origin);
    }
    draw_sharpness_row(origin, row_height, 0.56f, "##DirtTownModSettingsFsrSharpness", true);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_mip_bias_row(origin, row_height, 0.56f, "##DirtTownModSettingsFsrMipBias", true);
    dt_ui_set_cursor({origin.x, origin.y + row_height});
}
