// Runtime hooks for B8: DLSS negative mip LOD bias (world samplers) and
// skipping the redundant post-process `fxaa_fs` pass under steady-state DLSS.
#include "dlss-fxaa-skip.h"
#include "dlss-mip-bias.h"
#include "dt_mod_api.h"
#include "temporal-present.h"

namespace {

struct SamplerLockGuard {
    volatile uint32_t& flag;
    explicit SamplerLockGuard(volatile uint32_t& f) : flag(f) {
        while (__atomic_exchange_n(&flag, 1u, __ATOMIC_ACQUIRE) != 0u) {
            __builtin_ia32_pause();
        }
    }
    ~SamplerLockGuard() {
        __atomic_store_n(&flag, 0u, __ATOMIC_RELEASE);
    }
};

struct ColorTarget {
    void* texture;
    uint32_t mip, layer;
    float clear[4];
    uint32_t load, store;
    void* resolve;
    uint32_t resolve_mip, resolve_layer;
    bool cycle, resolve_cycle;
};
static_assert(sizeof(ColorTarget) == 64);

constexpr uint32_t kRgba8Unorm = 4u;
constexpr uint32_t kViewBlockBytes = 0x850u; // 2128 bytes (View_0 in fxaa_fs)

volatile uint32_t g_sampler_lock = 0u;
dt_dlss::DlssMipBiasCache g_mip_cache{};
dt_dlss::FxaaSkipTracker g_fxaa_tracker{};
uint8_t g_in_main_scene_post = 0u;
uint8_t g_mip_env_checked = 0u;
uint8_t g_mip_env_override = 0xFFu; // 0xFF = unset, 0 = Balanced, 1 = Full, 2 = Off
uint8_t g_mip_bias_active = 0u;     // Lock-free fast-path gate (1 iff active_slot > 0 && entry_count > 0)
uint8_t g_fxaa_env_checked = 0u;
uint8_t g_fxaa_env_disabled = 0u;
uint8_t g_logged_mip_active = 0u;
uint8_t g_logged_fxaa_skip = 0u;

// Zero-initialized 2128-byte View block in .bss (`flags_0.x == 0.0f < 0.5f`),
// causing `fxaa_fs` to execute its 1-tap pass-through copy with A = 1.0f on demand.
alignas(16) uint8_t g_fxaa_passthrough_view[kViewBlockBytes]{};

void ensure_mip_env_checked() {
    if (g_mip_env_checked)
        return;
    g_mip_env_checked = 1u;
    char env[16]{};
    const uint32_t len = dt_get_env("DT_DLSS_MIP_BIAS", env, sizeof(env));
    if (len > 0u && len < sizeof(env)) {
        uint8_t parsed = 0u;
        if (dt_dlss::parse_mip_bias_env_token(env, len, parsed))
            g_mip_env_override = parsed;
    }
}

uint8_t resolved_mip_bias_mode() {
    ensure_mip_env_checked();
    if (g_mip_env_override != 0xFFu)
        return g_mip_env_override;
    const uint8_t ui_mode = temporal_dlss_mip_bias_mode();
    return ui_mode <= dt_dlss::kMipBiasOff ? ui_mode : dt_dlss::kMipBiasBalanced;
}

constexpr uint32_t kFastSamplerMapCap = 64u;
constexpr uint32_t kFastSamplerMapMask = kFastSamplerMapCap - 1u;
struct FastSamplerSlot {
    void* base;
    void* clone;
};
FastSamplerSlot g_mip_fast_map[kFastSamplerMapCap]{};
volatile uint32_t g_mip_fast_seq = 0u;

inline uint32_t fast_sampler_hash(void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    v ^= v >> 16;
    v *= 0x45d9f3bu;
    v ^= v >> 16;
    return static_cast<uint32_t>(v) & kFastSamplerMapMask;
}

void update_mip_bias_fast_flag() {
    const uint8_t active = (g_mip_cache.active_slot > 0u && g_mip_cache.entry_count > 0u) ? 1u : 0u;
    const uint32_t seq = __atomic_load_n(&g_mip_fast_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_mip_fast_seq, seq + 1u, __ATOMIC_RELEASE); // odd = writer active
    for (uint32_t i = 0u; i < kFastSamplerMapCap; ++i) {
        g_mip_fast_map[i].base = nullptr;
        g_mip_fast_map[i].clone = nullptr;
    }
    if (active != 0u && g_mip_cache.active_device) {
        const uint32_t slot_idx = g_mip_cache.active_slot - 1u;
        for (uint32_t e = 0u; e < g_mip_cache.entry_count; ++e) {
            const auto& entry = g_mip_cache.entries[e];
            if (entry.device != g_mip_cache.active_device || !entry.base_sampler)
                continue;
            void* clone = entry.clones[slot_idx].sampler;
            if (!clone)
                continue;
            uint32_t h = fast_sampler_hash(entry.base_sampler);
            for (uint32_t p = 0u; p < kFastSamplerMapCap; ++p) {
                const uint32_t idx = (h + p) & kFastSamplerMapMask;
                if (!g_mip_fast_map[idx].base) {
                    g_mip_fast_map[idx].base = entry.base_sampler;
                    g_mip_fast_map[idx].clone = clone;
                    break;
                }
            }
        }
    }
    __atomic_store_n(&g_mip_fast_seq, seq + 2u, __ATOMIC_RELEASE); // even = stable
    __atomic_store_n(&g_mip_bias_active, active, __ATOMIC_RELEASE);
}

inline bool try_substitute_bindings_lockfree(const dt_dlss::SdlGpuTextureSamplerBinding* in, uint32_t count,
                                             dt_dlss::SdlGpuTextureSamplerBinding* out, bool& out_modified) {
    const uint32_t s0 = __atomic_load_n(&g_mip_fast_seq, __ATOMIC_ACQUIRE);
    if ((s0 & 1u) != 0u)
        return false;
    bool modified = false;
    for (uint32_t i = 0u; i < count; ++i) {
        void* smp = in[i].sampler;
        void* repl = nullptr;
        if (smp) {
            uint32_t h = fast_sampler_hash(smp);
            for (uint32_t p = 0u; p < kFastSamplerMapCap; ++p) {
                const auto& sl = g_mip_fast_map[(h + p) & kFastSamplerMapMask];
                if (!sl.base) break;
                if (sl.base == smp) {
                    repl = sl.clone;
                    break;
                }
            }
        }
        if (repl) {
            if (!modified) {
                for (uint32_t k = 0u; k < i; ++k)
                    out[k] = in[k];
                modified = true;
            }
            out[i] = {in[i].texture, repl};
        } else if (modified) {
            out[i] = in[i];
        }
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_mip_fast_seq, __ATOMIC_RELAXED) != s0)
        return false;
    out_modified = modified;
    return true;
}

bool fxaa_skip_feature_enabled() {
    if (!g_fxaa_env_checked) {
        g_fxaa_env_checked = 1u;
        char env[16]{};
        const uint32_t len = dt_get_env("DT_DLSS_SKIP_FXAA", env, sizeof(env));
        if (len > 0u && len < sizeof(env) && dt_dlss::env_token_is_disabled(env, len))
            g_fxaa_env_disabled = 1u;
    }
    return g_fxaa_env_disabled == 0u;
}

bool valid_composite_color(void* tex, const CameraHistory& frame) {
    const auto* info = static_cast<const TextureInfo*>(tex);
    return info && (info->usage & 1u) && info->format == kRgba8Unorm
        && info->width == frame.width && info->height == frame.height;
}

} // namespace

extern "C" {

// Written by jitter-view.S (1 during main 3D scene pass when DLSS is active, 0 otherwise)
// and cleared by motion-pass.cpp / temporal-present.cpp before post-processing & ImGui UI.
DT_HIDDEN uint8_t dt_mip_bias_in_scene = 0u;

extern uint32_t dt_off_renderer_tail;
GAME_ABI void dt_dlss_log(uint32_t level, const char* text);

GAME_ABI void* dt_stock_create_sampler(void* device, const dt_dlss::SdlGpuSamplerCreateInfo* info);
GAME_ABI void dt_stock_release_sampler(void* device, void* sampler);
GAME_ABI void dt_stock_bind_fragment_samplers(void* pass, uint32_t first_slot,
                                              const dt_dlss::SdlGpuTextureSamplerBinding* bindings, uint32_t count);
GAME_ABI void dt_stock_fxaa_pass(void* renderer, void* command, void* target, void* pipeline,
                                 const void* samplers, uint32_t sampler_count, void* view, const void* label);
GAME_ABI bool dt_stock_screenshot(void* renderer, void* path, uint32_t max_w, float aspect);

GAME_ABI void* dt_acquire_cmdbuf(void* device);
GAME_ABI bool dt_stock_submit(void* command);
GAME_ABI void* dt_stock_begin_render(void* command, const ColorTarget* colors, uint32_t count, const void* depth);
GAME_ABI void dt_stock_bind_graphics(void* pass, void* pipeline);
GAME_ABI void dt_push_fragment_uniform(void* command, uint32_t slot, const void* data, uint32_t length);
GAME_ABI void dt_stock_draw_primitives(void* pass, uint32_t vertices, uint32_t instances,
                                       uint32_t first_vertex, uint32_t first_instance);
GAME_ABI void dt_end_render(void* pass);

GAME_ABI void* dt_create_sampler_hook(void* device, const dt_dlss::SdlGpuSamplerCreateInfo* info) {
    void* base = dt_stock_create_sampler(device, info);
    ensure_mip_env_checked();
    if (base && device && info && g_mip_env_override != dt_dlss::kMipBiasOff) {
        SamplerLockGuard lock(g_sampler_lock);
        g_mip_cache.register_sampler(device, base, *info, dt_stock_create_sampler);
        update_mip_bias_fast_flag();
    }
    return base;
}

GAME_ABI void dt_release_sampler_hook(void* device, void* sampler) {
    if (sampler) {
        SamplerLockGuard lock(g_sampler_lock);
        g_mip_cache.unregister_sampler(device, sampler, dt_stock_release_sampler);
        update_mip_bias_fast_flag();
    }
    dt_stock_release_sampler(device, sampler);
}

GAME_ABI void dt_bind_fragment_samplers_hook(void* pass, uint32_t first_slot,
                                             const dt_dlss::SdlGpuTextureSamplerBinding* bindings, uint32_t count) {
    // Lock-free fast-path: zero atomic spinlock traffic on DLAA (bias 0.0), Off, or non-scene passes.
    if (!dt_mip_bias_in_scene || !__atomic_load_n(&g_mip_bias_active, __ATOMIC_ACQUIRE)
        || !bindings || count == 0u || count > dt_dlss::kMaxSubstitutedBindings) {
        dt_stock_bind_fragment_samplers(pass, first_slot, bindings, count);
        return;
    }
    dt_dlss::SdlGpuTextureSamplerBinding tmp[dt_dlss::kMaxSubstitutedBindings];
    bool modified = false;
    if (!try_substitute_bindings_lockfree(bindings, count, tmp, modified)) {
        SamplerLockGuard lock(g_sampler_lock);
        modified = g_mip_cache.substitute_bindings(bindings, count, tmp, dt_dlss::kMaxSubstitutedBindings);
    }
    dt_stock_bind_fragment_samplers(pass, first_slot, modified ? tmp : bindings, count);
}

GAME_ABI void dt_fxaa_pass_hook(void* renderer, void* command, void* target, void* pipeline,
                                const void* samplers, uint32_t sampler_count, void* view, const void* label) {
    const auto& frame = dt_view_history;
    const auto& motion = dt_motion_state;
    const auto& present = dt_temporal_present;
    const auto* rbytes = static_cast<const unsigned char*>(renderer);
    void* composite_color = rbytes ? *reinterpret_cast<void* const*>(rbytes + 0xb50u + dt_off_renderer_tail) : nullptr;
#ifdef DT_PRESENT_NGX
    const bool preset_dirty = (dt_temporal_meta.active_provider == provider_dlss) && ngx_temporal::preset_dirty();
#else
    const bool preset_dirty = false;
#endif
    const dt_dlss::FxaaSkipInputs in{
        fxaa_skip_feature_enabled(),
        g_in_main_scene_post != 0u,
        needs_temporal_motion(frame.width, frame.height),
        preset_dirty,
        present.status,
        static_cast<uint32_t>(dt_temporal_meta.active_provider),
        present.output != nullptr,
        renderer && renderer == motion.last_renderer && command && command == motion.last_command
            && frame.sequence == motion.last_sequence,
        present.render_width == frame.width && present.render_height == frame.height
            && present.output_width == present.display_width && present.output_height == present.display_height
            && frame.width > 0u && frame.height > 0u,
        target != nullptr && target == frame.output,
        valid_composite_color(composite_color, frame),
    };
    if (dt_dlss::should_skip_fxaa_pass(in)) {
        g_fxaa_tracker.record_skip(renderer, command, frame.sequence);
        if (!g_logged_fxaa_skip) {
            g_logged_fxaa_skip = 1u;
            dt_dlss_log(DT_LOG_INFO, "Skipping redundant fxaa_fs post-process pass while DLSS is active");
        }
        return;
    }
    g_fxaa_tracker.record_stock_run(renderer);
    dt_stock_fxaa_pass(renderer, command, target, pipeline, samplers, sampler_count, view, label);
}

GAME_ABI bool dt_screenshot_hook(void* renderer, void* path, uint32_t max_w, float aspect) {
    if (g_fxaa_tracker.needs_screenshot_materialize(renderer)) {
        // Materialize renderer->0x138 on demand via fxaa_fs's 1-tap pass-through branch
        // (View.flags_0.x == 0 -> exact RGB copy with opaque A = 1.0f) before PNG/JPG readback.
        const auto* rbytes = static_cast<const unsigned char*>(renderer);
        const size_t rd = dt_off_renderer_tail;
        const auto* owner = *reinterpret_cast<const unsigned char* const*>(rbytes + 0xb28u + rd);
        void* device = owner ? *reinterpret_cast<void* const*>(owner) : nullptr;
        void* output_tex = *reinterpret_cast<void* const*>(rbytes + 0x138u);
        void* composite_tex = *reinterpret_cast<void* const*>(rbytes + 0xb50u + rd);
        void* linear_sampler = *reinterpret_cast<void* const*>(rbytes + 0xb90u + rd);
        void* fxaa_pipeline = *reinterpret_cast<void* const*>(rbytes + 0xc60u + rd);
        const auto* out_info = static_cast<const TextureInfo*>(output_tex);
        const auto* comp_info = static_cast<const TextureInfo*>(composite_tex);
        if (device && out_info && comp_info && linear_sampler && fxaa_pipeline
            && out_info->width > 0u && out_info->height > 0u
            && out_info->width == comp_info->width && out_info->height == comp_info->height) {
            if (void* cmd = dt_acquire_cmdbuf(device)) {
                ColorTarget target{};
                target.texture = output_tex;
                target.load = 2u;  // SDL_GPU_LOADOP_DONT_CARE
                target.store = 0u; // SDL_GPU_STOREOP_STORE
                if (void* pass = dt_stock_begin_render(cmd, &target, 1u, nullptr)) {
                    const dt_dlss::SdlGpuTextureSamplerBinding binding{composite_tex, linear_sampler};
                    dt_stock_bind_graphics(pass, fxaa_pipeline);
                    dt_stock_bind_fragment_samplers(pass, 0u, &binding, 1u);
                    dt_push_fragment_uniform(cmd, 0u, g_fxaa_passthrough_view, kViewBlockBytes);
                    dt_stock_draw_primitives(pass, 3u, 1u, 0u, 0u);
                    dt_end_render(pass);
                }
                dt_stock_submit(cmd);
            }
        }
        g_fxaa_tracker.mark_materialized(renderer);
    }
    return dt_stock_screenshot(renderer, path, max_w, aspect);
}

} // extern "C"

bool dt_dlss_env_mip_bias(uint8_t& out_mode) {
    ensure_mip_env_checked();
    if (g_mip_env_override == 0xFFu)
        return false;
    out_mode = g_mip_env_override;
    return true;
}

void dt_mip_bias_leave_scene() {
    dt_mip_bias_in_scene = 0u;
}

void dt_mip_bias_sync_active(void* sdl_device, uint32_t temporal_mode,
                             uint32_t render_width, uint32_t display_width, bool dlss_active) {
    const uint8_t mode = resolved_mip_bias_mode();
    const bool enable = dlss_active && mode != dt_dlss::kMipBiasOff;
    SamplerLockGuard lock(g_sampler_lock);
    g_mip_cache.sync_active(sdl_device, temporal_mode, render_width, display_width, enable,
                            dt_stock_create_sampler, dt_stock_release_sampler, mode);
    update_mip_bias_fast_flag();
    if (enable && g_mip_cache.active_slot > 0u && !g_logged_mip_active) {
        g_logged_mip_active = 1u;
        dt_dlss_log(DT_LOG_INFO, "DLSS negative mip LOD bias active for world texture samplers");
    }
}

void dt_mip_bias_deactivate() {
    dt_mip_bias_in_scene = 0u;
    SamplerLockGuard lock(g_sampler_lock);
    g_mip_cache.deactivate();
    update_mip_bias_fast_flag();
}

void dt_mip_bias_destroy_device(void* sdl_device) {
    dt_mip_bias_in_scene = 0u;
    g_fxaa_tracker.reset();
    SamplerLockGuard lock(g_sampler_lock);
    g_mip_cache.destroy_device(sdl_device, dt_stock_release_sampler);
    update_mip_bias_fast_flag();
}

void dt_fxaa_set_in_main_scene_post(bool active) {
    g_in_main_scene_post = active ? 1u : 0u;
}

void* dt_fxaa_fallback_color_if_skipped(void* command, uint64_t sequence, void* renderer) {
    if (!g_fxaa_tracker.needs_blit_fallback_color(command, sequence) || !renderer)
        return nullptr;
    const auto* rbytes = static_cast<const unsigned char*>(renderer);
    void* composite_color = *reinterpret_cast<void* const*>(rbytes + 0xb50u + dt_off_renderer_tail);
    if (!valid_composite_color(composite_color, dt_view_history))
        return nullptr;
    g_fxaa_tracker.note_fallback_substitution();
    return composite_color;
}
