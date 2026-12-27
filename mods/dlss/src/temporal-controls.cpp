#include "dlss-mip-bias.h"
#include "temporal-present.h"

namespace {

struct TemporalControls {
    bool off, saved_off, frame_off;
    uint8_t mip_bias_mode;       // 0 = Balanced (0.5x log2), 1 = Full (1.0x log2), 2 = Off
    uint8_t saved_mip_bias_mode;
    uint8_t pad[3];
    uint32_t dlss_preset_choice;
    uint32_t saved_dlss_preset_choice;
};
static_assert(sizeof(TemporalControls) <= 32);

struct TomlKey {
    size_t length;
    const char* text;
};

struct Point {
    float x, y;
};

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

const char* scale_label() {
    const auto& present = dt_temporal_present;
    if (present.status == 3)
        return present.mode == mode_dlaa ? "DLAA active" : "DLSS active";
    if (present.status >= 4)
        return present.mode == mode_dlaa ? "DLAA unavailable" : "DLSS unavailable";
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

void draw_mip_bias_row(Point origin, float row_height, float fraction, const char* combo_id, bool immediate_save) {
    auto& controls = dt_temporal_controls;
    uint8_t env_mode = 0u;
    const bool env_locked = dt_dlss_env_mip_bias(env_mode);
    const uint8_t effective = env_locked ? env_mode : temporal_dlss_mip_bias_mode();
    const char* preview = dt_dlss::mip_bias_mode_preview(effective, env_locked);
    if (begin_row(origin, row_height, fraction, "Mip Bias", combo_id, preview)) {
        if (env_locked) {
            dt_ui_selectable("Locked by DT_DLSS_MIP_BIAS env###dt_dlss_mip_env_lock", false, 1 << 3, {});
        } else {
            const char* labels[3] = {
                "Balanced (0.5x - Recommended)###dt_mip_bal",
                "Full (1.0x - Max Sharp)###dt_mip_full",
                "Off (Max FPS)###dt_mip_off",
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

#ifdef DT_PRESENT_NGX
void copy_str(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0u)
        return;
    size_t i = 0u;
    if (src) {
        while (src[i] && i + 1u < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

void append_str(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u)
        return;
    size_t n = 0u;
    while (n < cap && dst[n])
        ++n;
    for (size_t i = 0u; src[i] && n + 1u < cap; ++i)
        dst[n++] = src[i];
    if (n < cap)
        dst[n] = '\0';
}

void format_dlss_preset_preview(uint32_t choice, const DetectedNvidiaGpu& gpu, bool has_env,
                                uint32_t env_preset, char* out, size_t cap) {
    const auto arch = static_cast<DlssGpuArch>(gpu.arch);
    if (has_env) {
        copy_str(out, cap, "Preset ");
        append_str(out, cap, dlss_preset_short_letter(env_preset));
        append_str(out, cap, " (launch env)");
        return;
    }
    switch (choice) {
        case dlss_choice_auto:
            if (dlss_arch_prefers_k(arch))
                copy_str(out, cap, "Auto (Preset K - Rec.)");
            else if (dlss_arch_prefers_m(arch))
                copy_str(out, cap, "Auto (Preset M - Rec.)");
            else
                copy_str(out, cap, "Auto (Preset M)");
            break;
        case dlss_choice_k:
            copy_str(out, cap, dlss_arch_prefers_k(arch) ? "Preset K (Recommended)" : "Preset K (FP16)");
            break;
        case dlss_choice_m:
            copy_str(out, cap, dlss_arch_prefers_m(arch) ? "Preset M (Recommended)" : "Preset M (Transf. v2)");
            break;
        case dlss_choice_l:
            copy_str(out, cap, "Preset L (4K Ultra)");
            break;
        case dlss_choice_j:
            copy_str(out, cap, "Preset J (Legacy)");
            break;
        case dlss_choice_e:
            copy_str(out, cap, "Preset E (Fast CNN)");
            break;
        case dlss_choice_f:
            copy_str(out, cap, "Preset F (CNN)");
            break;
        case dlss_choice_default:
            copy_str(out, cap, "Driver Default");
            break;
        default:
            copy_str(out, cap, "Auto");
            break;
    }
}

void draw_dlss_preset_row(Point origin, float row_height, float fraction, const char* combo_id, bool immediate_save) {
    auto& controls = dt_temporal_controls;
    const auto& gpu = dt_dlss_detected_gpu();
    const auto arch = static_cast<DlssGpuArch>(gpu.arch);
    uint32_t env_preset = 0u;
    const bool has_env = dt_dlss_env_preset(env_preset);

    char preview[48]{};
    format_dlss_preset_preview(controls.dlss_preset_choice, gpu, has_env, env_preset, preview, sizeof(preview));
    if (begin_row(origin, row_height, fraction, "DLSS Preset", combo_id, preview)) {
        // Non-selectable detected GPU & recommendation header at the top of the dropdown.
        char gpu_hdr[96]{};
        copy_str(gpu_hdr, sizeof(gpu_hdr), "GPU: ");
        append_str(gpu_hdr, sizeof(gpu_hdr), gpu.card_name);
        append_str(gpu_hdr, sizeof(gpu_hdr), " (Rec: Preset ");
        append_str(gpu_hdr, sizeof(gpu_hdr), dlss_preset_short_letter(recommended_ngx_preset_for_arch(arch)));
        append_str(gpu_hdr, sizeof(gpu_hdr), ")###dt_dlss_gpu_hdr");
        dt_ui_selectable(gpu_hdr, false, 1 << 3, {});

        if (has_env) {
            dt_ui_selectable("Locked by DT_DLSS_PRESET env###dt_dlss_env_lock", false, 1 << 3, {});
        } else {
            const uint32_t cur = controls.dlss_preset_choice;
            auto item = [&](uint32_t val, const char* label) {
                const bool selected = (cur == val);
                if (dt_ui_selectable(label, selected, 0, {}) && !selected) {
                    controls.dlss_preset_choice = val;
                    if (immediate_save)
                        persist_settings_now();
                }
                if (selected)
                    dt_ui_default_focus();
            };
            const char* auto_lbl = dlss_arch_prefers_k(arch)
                ? "Auto (Preset K - Recommended)###dt_dp_auto"
                : (dlss_arch_prefers_m(arch)
                    ? "Auto (Preset M - Recommended)###dt_dp_auto"
                    : "Auto (Preset M)###dt_dp_auto");
            const char* k_lbl = dlss_arch_prefers_k(arch)
                ? "Preset K - Fast FP16 (Recommended)###dt_dp_k"
                : "Preset K - Fast FP16 (Best RTX 20/30)###dt_dp_k";
            const char* e_lbl = dlss_arch_prefers_k(arch)
                ? "Preset E - Fast CNN (Max FPS RTX 20/30)###dt_dp_e"
                : "Preset E - Fast CNN (Legacy)###dt_dp_e";
            const char* m_lbl = dlss_arch_prefers_m(arch)
                ? "Preset M - Transformer v2 (Recommended)###dt_dp_m"
                : "Preset M - Transformer v2 (Best RTX 40/50)###dt_dp_m";
            item(dlss_choice_auto, auto_lbl);
            item(dlss_choice_k, k_lbl);
            item(dlss_choice_e, e_lbl);
            item(dlss_choice_f, "Preset F - CNN (Legacy)###dt_dp_f");
            item(dlss_choice_m, m_lbl);
            item(dlss_choice_l, "Preset L - 4K Ultra Performance###dt_dp_l");
            item(dlss_choice_j, "Preset J - Legacy Transformer###dt_dp_j");
            item(dlss_choice_default, "Driver Default (NGX Auto)###dt_dp_def");
        }
        dt_ui_end_combo();
    }
}
#endif

} // namespace

bool temporal_frame_disabled() {
    return dt_temporal_controls.frame_off;
}

void temporal_controls_set(bool off) {
    dt_temporal_controls.off = off;
    dt_temporal_controls.frame_off = off || preferred_temporal_provider() == provider_off;
#ifdef DT_PRESENT_NGX
    if (!dt_temporal_controls.frame_off)
        ngx_temporal::request_preload();
#endif
}

uint32_t temporal_dlss_preset_choice() {
    return dt_temporal_controls.dlss_preset_choice;
}

uint8_t temporal_dlss_mip_bias_mode() {
    return dt_temporal_controls.mip_bias_mode <= dt_dlss::kMipBiasOff
        ? dt_temporal_controls.mip_bias_mode
        : dt_dlss::kMipBiasBalanced;
}

extern "C" GAME_ABI void dt_temporal_read_settings(const void* table, const TomlKey* stock_key,
                                                   const void* end, uint32_t* render_scale) {
    constexpr char key[] = "dt_upscaler_enabled";
    const TomlKey upscaler{sizeof(key) - 1, key};
    if (const void* value = toml_value(table, &upscaler, end)) {
        const bool enabled = true;
        dt_temporal_controls.off = dt_temporal_controls.saved_off = !dt_stock_toml_bool(value, &enabled);
    }
#ifdef DT_PRESENT_NGX
    if (dt_temporal_controls.off) {
        // If Upscaler is explicitly disabled in settings.machine.toml (even on a custom settings path),
        // cancel any unused preload so NGX stays completely idle until re-enabled.
        ngx_temporal::shutdown_async();
    } else if (preferred_temporal_provider() != provider_off) {
        ngx_temporal::request_preload();
    }
#endif
#ifdef DT_PRESENT_NGX
    constexpr char pkey[] = "dt_dlss_preset";
    const TomlKey preset_key{sizeof(pkey) - 1, pkey};
    if (const void* value = toml_value(table, &preset_key, end)) {
        const uint64_t raw = dt_stock_toml_integer(value);
        const uint32_t parsed = static_cast<uint32_t>(raw);
        if ((raw & (UINT64_C(0xff) << 32)) && is_valid_dlss_preset_choice(parsed)) {
            dt_temporal_controls.dlss_preset_choice = parsed;
            dt_temporal_controls.saved_dlss_preset_choice = parsed;
        }
    }
#endif
    constexpr char mkey[] = "dt_dlss_mip_bias";
    const TomlKey mip_key{sizeof(mkey) - 1, mkey};
    if (const void* value = toml_value(table, &mip_key, end)) {
        const uint64_t raw = dt_stock_toml_integer(value);
        const uint32_t parsed = static_cast<uint32_t>(raw);
        if ((raw & (UINT64_C(0xff) << 32)) && dt_dlss::is_valid_mip_bias_mode(parsed)) {
            dt_temporal_controls.mip_bias_mode = static_cast<uint8_t>(parsed);
            dt_temporal_controls.saved_mip_bias_mode = static_cast<uint8_t>(parsed);
        }
    }
    if (const void* value = toml_value(table, stock_key, end)) {
        // The native integer getter packs its presence byte above the 32-bit value.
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
#ifdef DT_PRESENT_NGX
    if (dt_temporal_controls.off) {
        ngx_temporal::shutdown_async();
    } else if (preferred_temporal_provider() != provider_off) {
        ngx_temporal::request_preload();
    }
#endif
#ifdef DT_PRESENT_NGX
    constexpr char pkey[] = "dt_dlss_preset";
    const TomlKey preset_key{sizeof(pkey) - 1, pkey};
    if (const void* node = v2_find(table, &preset_key)) {
        const int32_t raw = v2_int(&node, -1);
        if (raw >= 0 && is_valid_dlss_preset_choice(static_cast<uint32_t>(raw))) {
            dt_temporal_controls.dlss_preset_choice = static_cast<uint32_t>(raw);
            dt_temporal_controls.saved_dlss_preset_choice = static_cast<uint32_t>(raw);
        }
    }
#endif
    constexpr char mkey[] = "dt_dlss_mip_bias";
    const TomlKey mip_key{sizeof(mkey) - 1, mkey};
    if (const void* node = v2_find(table, &mip_key)) {
        const int32_t raw = v2_int(&node, -1);
        if (raw >= 0 && dt_dlss::is_valid_mip_bias_mode(static_cast<uint32_t>(raw))) {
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
        && controls.dlss_preset_choice == controls.saved_dlss_preset_choice
        && controls.mip_bias_mode == controls.saved_mip_bias_mode
        && dt_stock_settings_equal(current, saved);
}

extern "C" GAME_ABI void dt_temporal_write_settings(void* stream, void* output) {
    auto& controls = dt_temporal_controls;
    // The stock writer has just emitted the root keys and has yet to open any table.
    const bool ok_up = dt_stock_fprintf(output, controls.off ? "dt_upscaler_enabled = false\n"
                                                             : "dt_upscaler_enabled = true\n") > 0;
    const bool ok_mip = dt_stock_fprintf(output, "dt_dlss_mip_bias = %u\n",
                                         static_cast<uint32_t>(temporal_dlss_mip_bias_mode())) > 0;
#ifdef DT_PRESENT_NGX
    const bool ok_pr = dt_stock_fprintf(output, "dt_dlss_preset = %u\n", controls.dlss_preset_choice) > 0;
    if (ok_up && ok_pr && ok_mip) {
        controls.saved_off = controls.off;
        controls.saved_dlss_preset_choice = controls.dlss_preset_choice;
        controls.saved_mip_bias_mode = controls.mip_bias_mode;
    }
#else
    if (ok_up && ok_mip) {
        controls.saved_off = controls.off;
        controls.saved_mip_bias_mode = controls.mip_bias_mode;
    }
#endif
    dt_stock_stream_init(stream);
}

extern "C" GAME_ABI void dt_temporal_render_size(void* renderer, uint32_t width, uint32_t height, float scale) {
    // Latch the setting with the scene's dimensions so a click cannot split a frame across modes.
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
#ifdef DT_PRESENT_NGX
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_dlss_preset_row(origin, row_height, 0.62f, "##DirtTownDlssModelPreset", false);
#endif
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_mip_bias_row(origin, row_height, 0.62f, "##DirtTownDlssMipBias", false);
    dt_ui_set_cursor({origin.x, origin.y + row_height});
}

#ifdef DT_PRESENT_NGX
extern "C" GAME_ABI void dt_temporal_mod_settings_section(float row_height, void*) {
    Point origin = dt_ui_cursor();
    draw_upscaler_row(origin, row_height, 0.48f, "##DirtTownModSettingsUpscaler", true);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    if (uint32_t* render_scale = live_render_scale_ptr()) {
        draw_quality_row(origin, row_height, 0.56f, "##DirtTownModSettingsQuality", render_scale, true);
        origin.y += row_height;
        dt_ui_set_cursor(origin);
    }
    draw_dlss_preset_row(origin, row_height, 0.56f, "##DirtTownModSettingsDlssPreset", true);
    origin.y += row_height;
    dt_ui_set_cursor(origin);
    draw_mip_bias_row(origin, row_height, 0.56f, "##DirtTownModSettingsMipBias", true);
    dt_ui_set_cursor({origin.x, origin.y + row_height});
}
#endif
