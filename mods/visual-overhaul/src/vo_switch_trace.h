#pragma once

#include "vo_core.h"

namespace dt_vo {

enum class SwitchPhase : uint8_t { queued, gpu_wait, atlas, geometry, shaders, cleanup, count };
enum class SwitchOutcome : uint8_t { pending, first_scene, reload_failed, superseded };

// Opt-in CPU timings for a bounded number of user changes. This records the
// next scene hook after reload, not a GPU timestamp or proof of visual parity.
struct PresetSwitchTrace {
    static constexpr uint32_t kMaxRequests = 32u;
    uint32_t requests = 0u;
    uint32_t from_preset = 0u, to_preset = 0u;
    uint32_t external_pack = 0u;
    bool active = false;
    bool needs_reload = false;
    bool reload_complete = false;
    SwitchOutcome outcome = SwitchOutcome::pending;
    uint64_t frequency = 0u, requested_at = 0u, last_phase_at = 0u;
    uint32_t config_us = 0u, scene_us = 0u, total_us = 0u;
    uint32_t phases[static_cast<size_t>(SwitchPhase::count)]{};

    static uint32_t elapsed_us(uint64_t begin, uint64_t end, uint64_t freq) {
        if (end <= begin || freq == 0u) return 0u;
        const double us = static_cast<double>(end - begin) * 1000000.0 / static_cast<double>(freq);
        return us >= 4294967295.0 ? 0xffffffffu : static_cast<uint32_t>(us);
    }

    bool begin(bool enabled, uint64_t now, uint64_t freq, VisualPreset from,
               VisualPreset to, bool reload, bool external) {
        if (!enabled || freq == 0u || requests >= kMaxRequests) return false;
        ++requests;
        from_preset = static_cast<uint32_t>(from);
        to_preset = static_cast<uint32_t>(to);
        external_pack = external ? 1u : 0u;
        active = true;
        needs_reload = reload;
        reload_complete = false;
        outcome = SwitchOutcome::pending;
        frequency = freq;
        requested_at = last_phase_at = now;
        config_us = scene_us = total_us = 0u;
        for (auto& value : phases) value = 0u;
        return true;
    }

    void config_saved(uint64_t now) {
        if (active) config_us = elapsed_us(requested_at, now, frequency);
    }

    void mark(SwitchPhase phase, uint64_t now, bool performed = true) {
        if (!active || !needs_reload || phase == SwitchPhase::count) return;
        phases[static_cast<size_t>(phase)] = performed ? elapsed_us(last_phase_at, now, frequency) : 0u;
        if (now > last_phase_at) last_phase_at = now;
    }

    void finish(SwitchOutcome result, uint64_t now) {
        if (!active) return;
        outcome = result;
        total_us = elapsed_us(requested_at, now, frequency);
        active = false;
    }

    void reloaded(bool success, uint64_t now) {
        if (!active || !needs_reload) return;
        reload_complete = success;
        if (!success) finish(SwitchOutcome::reload_failed, now);
    }

    bool first_scene(uint64_t now) {
        if (!active || (needs_reload && !reload_complete)) return false;
        scene_us = elapsed_us(last_phase_at, now, frequency);
        finish(SwitchOutcome::first_scene, now);
        return true;
    }
};

struct SwitchResources {
    uint32_t shader_overrides = 0u;
    uint32_t atlas_present = 0u, atlas_real = 0u;
    uint32_t geo_buffers = 0u, deferred_bytes = 0u;
    uint32_t gtao_targets = 0u;
    uint32_t live_quality = 0u;
};

template<size_t N>
void format_switch_result(char (&out)[N], const PresetSwitchTrace& trace, const SwitchResources& resources) {
    str_copy(out, N, "VO_SWITCH_RESULT");
    auto field = [&](const char* key, uint32_t value) {
        str_append(out, N, key);
        str_append_uint(out, N, value);
    };
    field(" id=", trace.requests);
    field(" from=", trace.from_preset);
    field(" to=", trace.to_preset);
    field(" external=", trace.external_pack);
    field(" reload=", trace.needs_reload ? 1u : 0u);
    const char* outcome = trace.outcome == SwitchOutcome::first_scene ? "first_scene"
        : trace.outcome == SwitchOutcome::reload_failed ? "reload_failed"
        : trace.outcome == SwitchOutcome::superseded ? "superseded" : "pending";
    str_append(out, N, " outcome=");
    str_append(out, N, outcome);
    field(" config_us=", trace.config_us);
    field(" queued_us=", trace.phases[static_cast<size_t>(SwitchPhase::queued)]);
    field(" gpu_wait_us=", trace.phases[static_cast<size_t>(SwitchPhase::gpu_wait)]);
    field(" atlas_us=", trace.phases[static_cast<size_t>(SwitchPhase::atlas)]);
    field(" geometry_us=", trace.phases[static_cast<size_t>(SwitchPhase::geometry)]);
    field(" shaders_us=", trace.phases[static_cast<size_t>(SwitchPhase::shaders)]);
    field(" cleanup_us=", trace.phases[static_cast<size_t>(SwitchPhase::cleanup)]);
    field(" scene_us=", trace.scene_us);
    field(" total_us=", trace.total_us);
    field(" overrides=", resources.shader_overrides);
    field(" atlas_present=", resources.atlas_present);
    field(" atlas_real=", resources.atlas_real);
    field(" geo_buffers=", resources.geo_buffers);
    field(" deferred_bytes=", resources.deferred_bytes);
    field(" gtao_targets=", resources.gtao_targets);
    field(" quality=", resources.live_quality);
}

} // namespace dt_vo
