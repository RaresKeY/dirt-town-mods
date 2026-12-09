#include "temporal-present.h"
#ifdef DT_REPLAY_RIGID
#include "rigid-draws.h"
#endif

namespace {

struct BlitRegion {
    void* texture;
    uint32_t mip, layer, x, y, width, height;
};
struct BlitInfo {
    BlitRegion source, destination;
    uint32_t load;
    float clear_color[4];
    uint32_t flip, filter;
    uint32_t cycle;
};
static_assert(sizeof(BlitRegion) == 32 && sizeof(BlitInfo) == 96);

struct Transition {
    uint32_t type, flags;
    void* resource;
    uint32_t subresource, before, after, padding;
};
static_assert(sizeof(Transition) == 32);

struct GpuTextureLocation {
    void* texture;
    uint32_t mip_level, layer, x, y, z;
};
static_assert(sizeof(GpuTextureLocation) == 32);

struct TemporalRuntime {
    uint64_t attempt_sequence;
    uint32_t failed_providers;
    uint32_t output_format;
    uint8_t bgra8_failed;
    uint8_t fp16_env_checked;
    uint8_t force_fp16;
    uint8_t reserved_pad[5];
};
static_assert(sizeof(TemporalRuntime) == 24);

struct JitterSequence {
    float offsets[max_temporal_jitter_phases][2];
};

constexpr float halton(uint32_t index, uint32_t base) {
    double scale = 1.0, result = 0.0;
    while (index) {
        scale /= base;
        result += (index % base) * scale;
        index /= base;
    }
    return static_cast<float>(result - 0.5);
}

constexpr JitterSequence make_jitter_sequence() {
    JitterSequence sequence{};
    for (uint32_t phase = 0; phase < max_temporal_jitter_phases; ++phase) {
        sequence.offsets[phase][0] = halton(phase + 1, 2);
        sequence.offsets[phase][1] = halton(phase + 1, 3);
    }
    return sequence;
}

constexpr uint32_t rgba16_float = 29, rgba8_unorm = 4, bgra8_unorm = 12;
extern "C" uint32_t dt_off_renderer_tail;

constexpr uint32_t storage_write_and_sample = 0x21;
using SetHeaps = void(__attribute__((ms_abi)) *)(void*, uint32_t, void* const*);

bool full_mip_zero(const BlitRegion& region) {
    const auto& texture = *static_cast<const TextureInfo*>(region.texture);
    return region.mip == 0 && region.layer == 0 && region.x == 0 && region.y == 0
           && region.width == texture.width && region.height == texture.height;
}

bool fits_ratio(uint32_t source, uint32_t target, uint32_t numerator, uint32_t denominator) {
    const auto error = static_cast<int64_t>(source) * denominator - static_cast<int64_t>(target) * numerator;
    return error >= -static_cast<int64_t>(denominator) && error <= denominator;
}

bool temporal_input_matches(void* texture, const CameraHistory& frame) {
    const auto* info = static_cast<const TextureInfo*>(texture);
    return info && (info->usage & 1u) && info->width == frame.width && info->height == frame.height;
}

} // namespace

extern "C" {
extern constinit const JitterSequence dt_temporal_jitter_points = make_jitter_sequence();
extern DT_HIDDEN TemporalRuntime dt_temporal_runtime;
GAME_ABI void dt_stock_blit(void*, const BlitInfo*);
GAME_ABI void dt_stock_destroy_device(void*);
GAME_ABI bool dt_stock_swapchain_params(void*, void*, uint32_t, uint32_t);
GAME_ABI bool dt_stock_submit(void*);
GAME_ABI bool dt_stock_wait_acquire(void*, void*, void**, uint32_t*, uint32_t*);
GAME_ABI bool dt_stock_allowed_frames(void*, uint32_t);
GAME_ABI bool dt_stock_wait_swapchain(void*, void*);
GAME_ABI void* dt_begin_copy_pass(void*);
GAME_ABI void dt_copy_texture_to_texture(void*, const GpuTextureLocation*, const GpuTextureLocation*,
                                         uint32_t, uint32_t, uint32_t, bool);
GAME_ABI void dt_end_copy_pass(void*);
GAME_ABI uint64_t dt_get_window_flags(void*);
}

uint32_t dt_temporal_output_format() {
    return dt_temporal_runtime.output_format;
}

void temporal_output_state(void* native, uint32_t before, uint32_t after) {
    using Barrier = void(__attribute__((ms_abi)) *)(void*, uint32_t, const Transition*);
    const Transition transition{0, 0, native_texture(dt_temporal_present.output),
                                UINT32_MAX, before, after, 0};
    native_method<Barrier>(native, 26)(native, 1, &transition);
}

TemporalProvider preferred_temporal_provider() {
    auto& meta = dt_temporal_meta;
    if (meta.preferred_provider)
        return meta.preferred_provider;
    char env[16]{};
    const uint32_t length = dt_get_env("DT_UPSCALER", env, sizeof(env));
    meta.preferred_provider = provider_auto;
    if (length > 0 && length < sizeof(env)) {
        if (env_equals(env, length, "fsr"))
            meta.preferred_provider = provider_fsr;
        else if (env_equals(env, length, "off") || env_equals(env, length, "none")
                 || env_equals(env, length, "0"))
            meta.preferred_provider = provider_off;
    }
    return meta.preferred_provider;
}

bool allows_dlaa() {
    const auto preferred = preferred_temporal_provider();
    return preferred == provider_auto || preferred == provider_fsr;
}

namespace {

TemporalMode match_mode(uint32_t width, uint32_t height, uint32_t display_width, uint32_t display_height) {
    if (temporal_frame_disabled() || display_width < 640 || display_height < 360)
        return mode_stock;
    if (width == display_width && height == display_height)
        return allows_dlaa() ? mode_dlaa : mode_stock;
    for (const auto& preset : temporal_presets) {
        if (preset.mode != mode_dlaa && fits_ratio(width, display_width, preset.numerator, preset.denominator)
            && fits_ratio(height, display_height, preset.numerator, preset.denominator))
            return preset.mode;
    }
    return mode_stock;
}

bool provider_failed(TemporalProvider provider) {
    return (dt_temporal_runtime.failed_providers & (1u << provider)) != 0;
}

bool native_provider_unavailable(TemporalMode mode, uint32_t width, uint32_t height) {
    const auto& present = dt_temporal_present;
    return mode != mode_stock && present.mode == mode && !present.output
        && present.output_width == width && present.output_height == height && provider_failed(provider_fsr);
}

TemporalProvider temporal_open(void* sdl_device, void* command, void* color, void* depth, void* motion) {
    const auto preferred = preferred_temporal_provider();
    if ((preferred == provider_auto || preferred == provider_fsr) && !provider_failed(provider_fsr)
        && fsr_temporal::open(sdl_device, command, color, depth, motion))
        return provider_fsr;
    dt_temporal_runtime.failed_providers |= 1u << provider_fsr;
    return provider_none;
}

bool temporal_create(void* native) {
    if (dt_temporal_meta.active_provider == provider_fsr)
        return fsr_temporal::create(native);
    return false;
}

bool temporal_evaluate(const TemporalInputs& input, bool reset) {
    if (dt_temporal_meta.active_provider == provider_fsr)
        return fsr_temporal::evaluate(input, reset);
    return false;
}

void temporal_destroy() {
    if (dt_temporal_meta.active_provider == provider_fsr)
        fsr_temporal::destroy();
    dt_temporal_meta.active_provider = provider_none;
}

void temporal_close() {
    fsr_temporal::close();
    dt_temporal_meta = {};
    dt_temporal_runtime = {};
}

} // namespace

bool needs_temporal_motion(uint32_t width, uint32_t height) {
    const auto& present = dt_temporal_present;
    const auto mode = match_mode(width, height, present.display_width, present.display_height);
    return mode != mode_stock && !native_provider_unavailable(mode, present.display_width, present.display_height);
}

static bool retire(TemporalPresent& present) {
    if (present.output) {
        ++present.waits;
        if (!dt_wait_gpu(present.sdl_device))
            return false;
    }
    temporal_destroy();
    if (present.output)
        dt_release_texture(present.sdl_device, present.output);
    present.output = nullptr;
    dt_temporal_runtime.output_format = 0;
    return true;
}

static bool force_fp16_output() {
    auto& rt = dt_temporal_runtime;
    if (!rt.fp16_env_checked) {
        char env[8]{};
        const uint32_t len = dt_get_env("DT_FSR_OUTPUT_FP16", env, sizeof(env));
        rt.force_fp16 = (len > 0 && env[0] == '1') ? 1u : 0u;
        rt.fp16_env_checked = 1u;
    }
    return rt.force_fp16 != 0u;
}

static void provider_failure(uint32_t status) {
    dt_temporal_runtime.failed_providers |= 1u << dt_temporal_meta.active_provider;
    dt_temporal_present.status = status;
    dt_temporal_present.last_sequence = 0;
}

static void* upscale(void* command, void* color, void* depth, TemporalMode mode, uint32_t dst_format) {
    auto& present = dt_temporal_present;
    const auto& frame = dt_view_history;
    const auto& motion = dt_motion_state;
    auto& active = dt_temporal_meta.active_provider;
    auto& rt = dt_temporal_runtime;
    rt.attempt_sequence = frame.sequence;
    if (present.sdl_device && present.sdl_device != motion.device) {
        present.status = 4;
        return nullptr;
    }
    present.sdl_device = motion.device;

    const uint32_t desired_format =
        (!force_fp16_output() && !rt.bgra8_failed && dst_format == bgra8_unorm)
            ? bgra8_unorm
            : rgba16_float;
    const bool format_changed = present.output && rt.output_format != desired_format;
    const bool changed = present.render_width != frame.width || present.render_height != frame.height
                      || present.output_width != present.display_width
                      || present.output_height != present.display_height || present.mode != mode
                      || format_changed;
    if (changed || provider_failed(active)) {
        present.status = 5;
        if (!retire(present))
            return nullptr;
        present.last_sequence = 0;
        present.last_counter = 0;
    }
    if (changed) {
        rt.failed_providers = 0;
        present.render_width = frame.width;
        present.render_height = frame.height;
        present.output_width = present.display_width;
        present.output_height = present.display_height;
        present.mode = mode;
    }
    if (active == provider_none)
        active = temporal_open(motion.device, command, color, depth, motion.surface);
    if (active == provider_none) {
        present.status = 4;
        return nullptr;
    }

    const auto* cmd = static_cast<const unsigned char*>(command);
    void* native = *reinterpret_cast<void* const*>(cmd + 0x120);
    if (!native)
        return nullptr;
    const bool fresh = !present.output;
    if (fresh) {
        void* saved_heaps[2];
        for (unsigned index = 0; index < 2; ++index) {
            auto* heap = *reinterpret_cast<void* const* const*>(cmd + 0x1e0 + 8 * index);
            if (!heap)
                return nullptr;
            saved_heaps[index] = *heap;
        }
        if (!saved_heaps[0] || !saved_heaps[1])
            return nullptr;
        const auto set_heaps = native_method<SetHeaps>(native, 28);
        present.status = 5;
        present.latest_create = UINT32_MAX;
        uint32_t chosen_format = desired_format;
        TextureInfo info{0, chosen_format, storage_write_and_sample, present.output_width,
                         present.output_height, 1, 1, 0, 0};
        present.output = dt_create_texture(present.sdl_device, &info);
        if (!present.output && chosen_format == bgra8_unorm) {
            rt.bgra8_failed = 1u;
            chosen_format = rgba16_float;
            info.format = rgba16_float;
            present.output = dt_create_texture(present.sdl_device, &info);
        }
        if (!present.output)
            return nullptr;
        rt.output_format = chosen_format;
        if (!temporal_create(native)) {
            set_heaps(native, 2, saved_heaps);
            if (rt.output_format == bgra8_unorm) {
                rt.bgra8_failed = 1u;
                present.status = 5;
                present.last_sequence = 0;
            } else {
                provider_failure(5);
            }
            return nullptr;
        }
        present.jitter_phases = temporal_jitter_phases(*temporal_preset_for_mode(mode), active);
    }

    if (!present.counter_frequency)
        dt_performance_frequency(&present.counter_frequency);
    const bool jittered = frame.jitter[0] != 0.0f || frame.jitter[1] != 0.0f;
    int64_t now = 0;
    float elapsed_ms = 0.0f;
    if (present.counter_frequency > 0 && dt_performance_counter(&now) && now > present.last_counter
        && present.last_counter != 0) {
        elapsed_ms = static_cast<float>(now - present.last_counter) * 1000.0f
                     / static_cast<float>(present.counter_frequency);
    }
    present.last_counter = now;
    const bool reset = fresh || motion.reset || present.last_sequence + 2 != frame.sequence
                       || jittered != present.last_jitter || elapsed_ms > 250.0f;
    present.frame_ms = elapsed_ms > 0.0f && elapsed_ms <= 250.0f ? elapsed_ms : 1000.0f / 60.0f;
    present.latest_evaluate = UINT32_MAX;
    const bool success = temporal_evaluate({command, native, color, depth, motion.surface}, reset);
    ++present.evaluated;
    if (!success) {
        if (rt.output_format == bgra8_unorm) {
            rt.bgra8_failed = 1u;
            present.status = 6;
            present.last_sequence = 0;
        } else {
            provider_failure(6);
        }
        return nullptr;
    }
    present.resets += reset;
    present.last_jitter = jittered;
    present.last_sequence = frame.sequence;
    return present.output;
}

static void present_output_to_destination(void* command, const BlitInfo* info, void* output) {
    const auto& present = dt_temporal_present;
    const auto* dst_info = static_cast<const TextureInfo*>(info->destination.texture);
    if (output && dst_info && dt_temporal_runtime.output_format == dst_info->format
        && present.output_width == info->destination.width
        && present.output_height == info->destination.height
        && info->destination.x == 0 && info->destination.y == 0
        && info->destination.mip == 0 && info->destination.layer == 0
        && info->destination.width == dst_info->width
        && info->destination.height == dst_info->height) {
        if (void* copy_pass = dt_begin_copy_pass(command)) {
            const GpuTextureLocation src_loc{output, 0, 0, 0, 0, 0};
            const GpuTextureLocation dst_loc{info->destination.texture, 0, 0, 0, 0, 0};
            dt_copy_texture_to_texture(copy_pass, &src_loc, &dst_loc,
                                       present.output_width, present.output_height, 1, false);
            dt_end_copy_pass(copy_pass);
            return;
        }
    }
    BlitInfo replacement = *info;
    replacement.source = {output, 0, 0, 0, 0, present.output_width, present.output_height};
    replacement.filter = 0;
    dt_stock_blit(command, &replacement);
}

static uint64_t swapchain_policy_bits() {
    auto& present = dt_temporal_present;
    if (present.reserved[0] & 1u)
        return present.reserved[0];
    uint32_t desired_mode = 2u;
    uint32_t desired_frames = 3u;
    uint32_t bypass_mode = 0u;
    char env[24]{};
    const uint32_t len = dt_get_env("DT_SWAPCHAIN_MODE", env, sizeof(env));
    if (len > 0 && len < sizeof(env)) {
        if (env_equals(env, len, "stock")) {
            desired_mode = 0xffu; desired_frames = 2u;
        } else if (env_equals(env, len, "mailbox3")) {
            desired_mode = 2u; desired_frames = 3u;
        } else if (env_equals(env, len, "mailbox") || env_equals(env, len, "mailbox2")) {
            desired_mode = 2u; desired_frames = 2u;
        } else if (env_equals(env, len, "immediate3")) {
            desired_mode = 1u; desired_frames = 3u;
        } else if (env_equals(env, len, "immediate")) {
            desired_mode = 1u; desired_frames = 2u;
        } else if (env_equals(env, len, "vsync3")) {
            desired_mode = 0u; desired_frames = 3u;
        }
    }
    char wenv[8]{};
    const uint32_t wlen = dt_get_env("DT_BYPASS_WATCHDOG", wenv, sizeof(wenv));
    if (wlen > 0) {
        if (wenv[0] == '0')
            bypass_mode = 1u;
        else if (wenv[0] == '1')
            bypass_mode = 2u;
    }
    const uint64_t bits = 1u | (static_cast<uint64_t>(desired_mode & 0xffu) << 1)
                        | (static_cast<uint64_t>(desired_frames & 0xfu) << 9)
                        | (static_cast<uint64_t>(bypass_mode & 3u) << 13);
    present.reserved[0] = bits;
    return bits;
}

extern "C" GAME_ABI bool dt_present_swapchain_params(void* sdl_device, void* window,
                                                     uint32_t composition, uint32_t mode) {
    const uint64_t policy = swapchain_policy_bits();
    const uint32_t desired_mode = static_cast<uint32_t>((policy >> 1) & 0xffu);
    const uint32_t desired_frames = static_cast<uint32_t>((policy >> 9) & 0xfu);
    const uint64_t device_tag = reinterpret_cast<uint64_t>(sdl_device);
    if (desired_frames == 3u && dt_temporal_present.reserved[1] != device_tag) {
        if (dt_stock_allowed_frames(sdl_device, 3u))
            dt_temporal_present.reserved[1] = device_tag;
    }
    const uint32_t actual_mode = desired_mode <= 2u ? desired_mode : mode;
    if (dt_stock_swapchain_params(sdl_device, window, composition, actual_mode))
        return true;
    if (actual_mode == 2u && mode != 1u) {
        if (dt_stock_swapchain_params(sdl_device, window, composition, 1u))
            return true;
    }
    return dt_stock_swapchain_params(sdl_device, window, composition, mode);
}

extern "C" GAME_ABI bool dt_present_submit(void* command) {
    return dt_stock_submit(command);
}

extern "C" GAME_ABI bool dt_present_wait_acquire(void* command, void* window, void** texture,
                                                 uint32_t* width, uint32_t* height) {
    return dt_stock_wait_acquire(command, window, texture, width, height);
}

extern "C" GAME_ABI bool dt_present_wait_swapchain(void* renderer, void* window) {
    const uint64_t policy = swapchain_policy_bits();
    const uint32_t bypass_mode = static_cast<uint32_t>((policy >> 13) & 3u);
    constexpr uint64_t sdl_window_minimized = 0x40u;
    const bool minimized = !window || ((dt_get_window_flags(window) & sdl_window_minimized) != 0);
    const bool bypass_active = !minimized
        && (bypass_mode == 2u || (bypass_mode == 0u && !temporal_frame_disabled()));
    if (bypass_active)
        return true;
    return dt_stock_wait_swapchain(renderer, window);
}

extern "C" GAME_ABI void dt_present_blit(void* command, const BlitInfo* info) {
    auto& present = dt_temporal_present;
    const auto& frame = dt_view_history;
    const auto& motion = dt_motion_state;
    ++present.inspected;
    if (info->source.texture == frame.output && frame.output && info->destination.texture
        && full_mip_zero(info->source) && full_mip_zero(info->destination) && info->flip == 0) {
        dt_mip_bias_leave_scene();
        ++present.matching_blits;
        const auto display_width = info->destination.width;
        const auto display_height = info->destination.height;
        const auto dst_format = static_cast<const TextureInfo*>(info->destination.texture)->format;
        const auto mode = match_mode(frame.width, frame.height, display_width, display_height);
        if (dt_temporal_runtime.attempt_sequence == frame.sequence && command == motion.last_command) {
            const bool used_present = present.output && present.last_sequence == frame.sequence
                                      && display_width == present.output_width && display_height == present.output_height;
            if (used_present) {
                present_output_to_destination(command, info, present.output);
            } else {
                BlitInfo replacement = *info;
                if (void* fallback_color = dt_fxaa_fallback_color_if_skipped(command, frame.sequence, frame.renderer))
                    replacement.source.texture = fallback_color;
                dt_stock_blit(command, &replacement);
            }
            return;
        }
        present.display_width = display_width;
        present.display_height = display_height;
        present.jitter_enabled = 0;
        present.status = 1;
        if (native_provider_unavailable(mode, display_width, display_height)) {
            present.status = 4;
            dt_mip_bias_deactivate();
        } else if (mode != mode_stock && frame.sequence == motion.last_sequence && command == motion.last_command) {
            const auto* renderer = static_cast<const unsigned char*>(frame.renderer);
            const size_t rd = dt_off_renderer_tail;
            void* color = *reinterpret_cast<void* const*>(renderer + 0xb50 + rd);
            void* depth = *reinterpret_cast<void* const*>(renderer + 0xb30 + rd);
            present.status = 2;
            if (temporal_input_matches(color, frame) && temporal_input_matches(depth, frame)
                && temporal_input_matches(motion.surface, frame)
                && static_cast<const TextureInfo*>(color)->format == rgba8_unorm) {
                if (void* output = upscale(command, color, depth, mode, dst_format)) {
                    present.status = 3;
                    present.jitter_enabled = 1;
                    ++present.presented;
                    dt_mip_bias_sync_active(present.sdl_device, present.mode,
                                            present.render_width, present.output_width,
                                            dt_temporal_meta.active_provider == provider_fsr);
                    present_output_to_destination(command, info, output);
                    return;
                }
            }
            dt_mip_bias_deactivate();
        } else if (mode == mode_stock) {
            if (present.output)
                retire(present);
            present.last_sequence = 0;
            present.last_counter = 0;
            present.mode = mode_stock;
            dt_mip_bias_deactivate();
        } else {
            dt_mip_bias_deactivate();
        }
        if (void* fallback_color = dt_fxaa_fallback_color_if_skipped(command, frame.sequence, frame.renderer)) {
            BlitInfo fallback = *info;
            fallback.source.texture = fallback_color;
            dt_stock_blit(command, &fallback);
            return;
        }
        dt_stock_blit(command, info);
        return;
    }
    dt_stock_blit(command, info);
}

extern "C" GAME_ABI void dt_present_destroy_device(void* sdl_device) {
    auto& present = dt_temporal_present;
#ifdef DT_REPLAY_RIGID
    clear_rigid_device(sdl_device);
#endif
    dt_mip_bias_destroy_device(sdl_device);
    if (dt_motion_state.device == sdl_device) {
        if (dt_motion_state.pipeline)
            dt_release_compute_pipeline(sdl_device, dt_motion_state.pipeline);
        if (dt_motion_state.surface)
            dt_release_texture(sdl_device, dt_motion_state.surface);
        dt_motion_state = {};
    }
    if (present.sdl_device != sdl_device) {
        dt_stock_destroy_device(sdl_device);
        return;
    }
    const bool retired = retire(present);
    if (!retired) {
        dt_stock_destroy_device(sdl_device);
        temporal_destroy();
    }
    temporal_close();
    present = {};
    if (retired)
        dt_stock_destroy_device(sdl_device);
}
