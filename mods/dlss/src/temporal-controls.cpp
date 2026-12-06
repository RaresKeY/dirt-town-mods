#include "temporal-present.h"

namespace {

struct TemporalControls {
    bool off, saved_off, frame_off;
};
static_assert(sizeof(TemporalControls) <= 16);

struct TomlKey {
    size_t length;
    const char* text;
};

struct Point {
    float x, y;
};

extern "C" {
extern __attribute__((visibility("hidden"))) TemporalControls dt_temporal_controls;
GAME_ABI const void* dt_stock_toml_find(const void* table, const TomlKey* key);
GAME_ABI bool dt_stock_toml_bool(const void* value, const bool* fallback);
GAME_ABI uint64_t dt_stock_toml_integer(const void* value);
GAME_ABI bool dt_stock_settings_equal(const void*, const void*);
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

} // namespace

bool temporal_frame_disabled() {
    return dt_temporal_controls.frame_off;
}

bool temporal_controls_off() {
    return dt_temporal_controls.off;
}

void temporal_controls_set(bool off) {
    dt_temporal_controls.off = off;
    dt_temporal_controls.frame_off = off || preferred_temporal_provider() == provider_off;
}

extern "C" GAME_ABI void dt_temporal_read_settings(const void* table, const TomlKey* stock_key,
                                                   const void* end, uint32_t* render_scale) {
    constexpr char key[] = "dt_upscaler_enabled";
    const TomlKey upscaler{sizeof(key) - 1, key};
    if (const void* value = toml_value(table, &upscaler, end)) {
        const bool enabled = true;
        dt_temporal_controls.off = dt_temporal_controls.saved_off = !dt_stock_toml_bool(value, &enabled);
    }
    if (const void* value = toml_value(table, stock_key, end)) {
        // The native integer getter packs its presence byte above the 32-bit value.
        const uint64_t raw = dt_stock_toml_integer(value);
        if ((raw & (UINT64_C(0xff) << 32)) && temporal_preset_for_scale(static_cast<uint32_t>(raw)))
            *render_scale = static_cast<uint32_t>(raw);
    }
}

extern "C" GAME_ABI bool dt_temporal_settings_equal(const void* current, const void* saved) {
    const auto& controls = dt_temporal_controls;
    return controls.off == controls.saved_off && dt_stock_settings_equal(current, saved);
}

extern "C" GAME_ABI void dt_temporal_write_settings(void* stream, void* output) {
    auto& controls = dt_temporal_controls;
    // The stock writer has just emitted the root keys and has yet to open any table.
    if (dt_stock_fprintf(output, controls.off ? "dt_upscaler_enabled = false\n"
                                             : "dt_upscaler_enabled = true\n") > 0)
        controls.saved_off = controls.off;
    dt_stock_stream_init(stream);
}

extern "C" GAME_ABI void dt_temporal_render_size(void* renderer, uint32_t width, uint32_t height, float scale) {
    // Latch the setting with the scene's dimensions so a click cannot split a frame across modes.
    auto& controls = dt_temporal_controls;
    controls.frame_off = controls.off || preferred_temporal_provider() == provider_off;
    if (controls.frame_off) {
        scale = 1.0f;
        dt_temporal_present.jitter_enabled = 0;
    } else if (const auto* preset = temporal_preset_for_scale(static_cast<uint32_t>(scale * 100.0f + 0.5f))) {
        scale = static_cast<float>(preset->numerator) / static_cast<float>(preset->denominator);
    }
    dt_stock_render_size(renderer, width, height, scale);
}

extern "C" GAME_ABI void dt_temporal_graphics(uint32_t* render_scale, float row_height) {
    auto& controls = dt_temporal_controls;
    const bool forced_off = preferred_temporal_provider() == provider_off;
    const char* on = dt_translate("On");
    const char* off = dt_translate("Off");
    const char* preview = forced_off ? dt_translate("Off (launch override)") : (controls.off ? off : on);
    Point origin = dt_ui_cursor();
    if (begin_row(origin, row_height, 0.47f, "Upscaler", "##DirtTownUpscaler", preview)) {
        if (forced_off) {
            dt_ui_selectable(preview, false, 1 << 3, {});
        } else {
            const bool was_off = controls.off;
            if (dt_ui_selectable(on, !was_off, 0, {}))
                controls.off = false;
            if (!was_off)
                dt_ui_default_focus();
            if (dt_ui_selectable(off, was_off, 0, {}))
                controls.off = true;
            if (was_off)
                dt_ui_default_focus();
        }
        dt_ui_end_combo();
    }

    origin.y += row_height;
    dt_ui_set_cursor(origin);
    const auto* selected = temporal_preset_for_scale(*render_scale);
    const char* caption = controls.off || forced_off ? "Preset" : scale_label();
    const char* selected_label = preset_label(selected ? *selected : temporal_presets[0]);
    if (begin_row(origin, row_height, 0.62f, caption, "##DirtTownUpscalerPreset", selected_label)) {
        for (const auto& preset : temporal_presets) {
            const bool current = &preset == selected;
            if (dt_ui_selectable(preset_label(preset), current, 0, {}))
                *render_scale = preset.stored_percent;
            if (current)
                dt_ui_default_focus();
        }
        dt_ui_end_combo();
    }
    dt_ui_set_cursor({origin.x, origin.y + row_height});
}
