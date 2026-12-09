#pragma once

#include "renderer-state.h"

struct TemporalPresent {
    // The camera hook reads the display size and jitter gate directly.
    uint32_t display_width, display_height, jitter_enabled;
    uint32_t status;
    uint64_t inspected, matching_blits, evaluated, presented, resets, waits;
    uint32_t latest_create, latest_evaluate;
    uint32_t render_width, render_height;
    uint32_t output_width, output_height, mode, last_jitter;
    uint64_t last_sequence;
    void* sdl_device;
    void* output;
    // Retain the established timing offsets for snapshot readers.
    uint32_t jitter_phases, reserved_alignment;
    uint64_t reserved[8];
    int64_t counter_frequency, last_counter;
    float frame_ms;
};
static_assert(offsetof(TemporalPresent, jitter_enabled) == 8);
static_assert(offsetof(TemporalPresent, render_width) == 72);
static_assert(offsetof(TemporalPresent, jitter_phases) == 120);
static_assert(offsetof(TemporalPresent, counter_frequency) == 192 && sizeof(TemporalPresent) == 216);

enum TemporalMode : uint32_t {
    mode_stock = 0,
    mode_ultra_quality = 1,
    mode_performance = 2,
    mode_dlaa = 3,
    mode_quality = 4,
    mode_balanced = 5,
    mode_ultra_performance = 6,
};

enum TemporalProvider : uint32_t {
    provider_none = 0,
    provider_dlss = 1,
    provider_fsr = 2,
    provider_off = 3,
    provider_auto = 4,
};

struct TemporalPreset {
    TemporalMode mode;
    uint32_t stored_percent, numerator, denominator;
    int32_t ngx_quality;
    // The injected image uses inline data so these strings need no PE relocations.
    char label[32];
    char ngx_hint[48];
};

// Preserve the original 75/50/100 settings and the established mode IDs in captures.
// Rounded percentages identify fractional presets in the stock TOML field.
inline constexpr TemporalPreset temporal_presets[] = {
    {mode_dlaa, 100, 1, 1, 5, "DLAA (100%)", "DLSS.Hint.Render.Preset.DLAA"},
    // NGX 310.9.16 rejects its legacy Ultra Quality enum. Quality accepts the 75% input.
    {mode_ultra_quality, 75, 3, 4, 2, "Ultra Quality (75%)", "DLSS.Hint.Render.Preset.Quality"},
    {mode_quality, 67, 2, 3, 2, "Quality (66.7%)", "DLSS.Hint.Render.Preset.Quality"},
    {mode_balanced, 58, 29, 50, 1, "Balanced (58%)", "DLSS.Hint.Render.Preset.Balanced"},
    {mode_performance, 50, 1, 2, 0, "Performance (50%)", "DLSS.Hint.Render.Preset.Performance"},
    {mode_ultra_performance, 33, 1, 3, 3, "Ultra Performance (33.3%)", "DLSS.Hint.Render.Preset.UltraPerformance"},
};

inline constexpr const TemporalPreset* temporal_preset_for_scale(uint32_t percent) {
    for (const auto& preset : temporal_presets) {
        if (preset.stored_percent == percent)
            return &preset;
    }
    return nullptr;
}

inline constexpr const TemporalPreset* temporal_preset_for_mode(TemporalMode mode) {
    for (const auto& preset : temporal_presets) {
        if (preset.mode == mode)
            return &preset;
    }
    return nullptr;
}

inline constexpr uint32_t temporal_jitter_phases(const TemporalPreset& preset, TemporalProvider provider) {
    if (preset.mode == mode_ultra_quality && provider == provider_dlss)
        return 16;
    const uint32_t num2 = preset.numerator * preset.numerator;
    const uint32_t den2 = preset.denominator * preset.denominator;
    return (8u * den2 + num2 - 1u) / num2;
}

inline constexpr uint32_t max_temporal_jitter_phases = 72;
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_dlaa), provider_dlss) == 8);
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_ultra_quality), provider_dlss) == 16);
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_quality), provider_dlss) == 18);
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_balanced), provider_dlss) == 24);
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_performance), provider_dlss) == 32);
static_assert(temporal_jitter_phases(*temporal_preset_for_mode(mode_ultra_performance), provider_dlss)
              == max_temporal_jitter_phases);

struct TemporalMeta {
    TemporalProvider active_provider;
    TemporalProvider preferred_provider;
    uint32_t dlss_preset;
    uint32_t static_pairs;
    float pair_rmse;
    float pair_max_diff;
    float pair_prev_jitter[2];
};
static_assert(sizeof(TemporalMeta) == 32);
static_assert(offsetof(TemporalMeta, active_provider) == 0 && provider_fsr == 2);

struct TemporalInputs {
    void* sdl_command;
    void* native_command;
    void* color;
    void* depth;
    void* motion;
};

inline constexpr uint32_t d3d12_sampled = 0xc0, d3d12_uav = 8;
inline constexpr size_t temporal_session_bytes = 96;

inline bool env_equals(const char* value, uint32_t length, const char* token) {
    for (uint32_t i = 0; i < length; ++i) {
        const char ch = value[i];
        const char lower = ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
        if (lower != token[i])
            return false;
    }
    return token[length] == '\0';
}

template<typename Method>
Method native_method(void* object, unsigned slot) {
    return reinterpret_cast<Method>((*static_cast<void***>(object))[slot]);
}

inline void* native_texture(void* texture) {
    const auto* container = static_cast<const unsigned char*>(texture);
    const auto* active = *reinterpret_cast<unsigned char* const*>(container + 0x28);
    return *reinterpret_cast<void* const*>(active + 0x20);
}

TemporalProvider preferred_temporal_provider();
bool allows_dlaa();
bool temporal_frame_disabled();
void temporal_controls_set(bool off);
uint32_t temporal_dlss_preset_choice();
uint8_t temporal_dlss_mip_bias_mode();
bool dt_dlss_env_mip_bias(uint8_t& out_mode);
bool needs_temporal_motion(uint32_t width, uint32_t height);
void temporal_output_state(void* native, uint32_t before, uint32_t after);

#ifdef DT_PRESENT_NGX
#include "dlss-async-init.h"
#include "dlss-preset-policy.h"
const DetectedNvidiaGpu& dt_dlss_detected_gpu();
bool dt_dlss_env_preset(uint32_t& out_ngx_preset);
uint32_t dt_dlss_effective_preset();
#endif

namespace ngx_temporal {
#ifdef DT_PRESENT_NGX
dt_dlss::NgxOpenStatus open_async(void* sdl_device, void* command, void* color, void* depth, void* motion);
void request_preload();
void kick_async_init(void* sdl_device, void* command);
void shutdown_async();
#endif
bool open(void* sdl_device, void* command, void* color, void* depth, void* motion);
bool create(void* native);
bool evaluate(const TemporalInputs& input, bool reset);
bool preset_dirty();
void destroy();
void close();
}

void dt_mip_bias_leave_scene();
void dt_mip_bias_sync_active(void* sdl_device, uint32_t temporal_mode,
                             uint32_t render_width, uint32_t display_width, bool dlss_active);
void dt_mip_bias_deactivate();
void dt_mip_bias_destroy_device(void* sdl_device);
void dt_fxaa_set_in_main_scene_post(bool active);
void* dt_fxaa_fallback_color_if_skipped(void* command, uint64_t sequence, void* renderer);

extern "C" {
extern DT_HIDDEN TemporalPresent dt_temporal_present;
extern DT_HIDDEN TemporalMeta dt_temporal_meta;
GAME_ABI void* dt_load_library(const char16_t* name, void* file, uint32_t flags);
GAME_ABI void* dt_get_proc(void*, const char*);
GAME_ABI int32_t dt_free_library(void*);
GAME_ABI uint32_t dt_get_env(const char* name, char* buffer, uint32_t size);
GAME_ABI int32_t dt_performance_counter(int64_t*);
GAME_ABI int32_t dt_performance_frequency(int64_t*);
}

#ifdef DT_VERIFY_PRESENT
void trace_record_submit(int64_t elapsed_qpc);
void trace_record_acquire(int64_t elapsed_qpc);
void trace_record_wait_swapchain(int64_t elapsed_qpc, bool ready);
void trace_set_swapchain_config(uint32_t mode, uint32_t in_flight);
#endif

inline float parse_jitter_sign_env(const char* name) {
    char env[16]{};
    const uint32_t length = dt_get_env(name, env, sizeof(env));
    if (length > 0 && length < sizeof(env)) {
        if (env[0] == '-')
            return -1.0f;
        if (env[0] == '1' || env[0] == '+')
            return 1.0f;
    }
    return 1.0f;
}

inline void cached_jitter_signs(float& sx, float& sy) {
    static uint8_t initialized = 0;
    static float cached_x = 1.0f;
    static float cached_y = 1.0f;
    if (!initialized) {
        cached_x = parse_jitter_sign_env("DT_JITTER_SIGN_X");
        cached_y = parse_jitter_sign_env("DT_JITTER_SIGN_Y");
        initialized = 1;
    }
    sx = cached_x;
    sy = cached_y;
}
