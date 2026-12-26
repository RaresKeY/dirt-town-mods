#pragma once

#include "engine_settings.h"
#include "stock_fallback.h"

namespace dt_eng_diag {

// Main-thread aggregates only. Never store or log Machine* keys, paths,
// player names, or arbitrary strings from the stock game's voice vector.
struct StockSnapshot {
    bool fresh = false;
    bool audio_present = false;
    bool mutex_acquired = false;
    uint32_t stock_voices = 0u;
    uint32_t matched = 0u;
    uint32_t eligible = 0u;
    uint32_t running = 0u;
    uint32_t spinning = 0u;
    uint32_t in_cab = 0u;
    uint32_t invalid_signals = 0u;
    uint32_t max_rpm = 0u;
    uint32_t max_starter_milli = 0u;
    uint32_t max_rpm_target = 0u;
    uint32_t max_idle_rpm = 0u;
    uint32_t continuing_mask = 0u;
    uint32_t coasting_mask = 0u;
    uint32_t low_gain_mask = 0u;
    uint32_t slow_stop_mask = 0u;

    void observe(float rpm, float starter, bool is_running, bool cab, bool keep,
                 float rpm_target = 0.0f, float idle_rpm = 0.0f) {
        ++matched;
        if (keep) ++eligible;
        if (is_running) ++running;
        if (dt_eng::isfinite_f(rpm) && rpm >= 50.0f) ++spinning;
        if (cab) ++in_cab;
        if (!dt_eng::isfinite_f(rpm) || !dt_eng::isfinite_f(starter)
            || !dt_eng::isfinite_f(rpm_target) || !dt_eng::isfinite_f(idle_rpm)) ++invalid_signals;
        auto observe_rpm = [](float rpm_value, uint32_t& peak) {
            if (!dt_eng::isfinite_f(rpm_value)) return;
            const auto value = static_cast<uint32_t>(dt_eng::clampf(rpm_value, 0.0f, 20000.0f));
            if (value > peak) peak = value;
        };
        observe_rpm(rpm, max_rpm);
        observe_rpm(rpm_target, max_rpm_target);
        observe_rpm(idle_rpm, max_idle_rpm);
        if (dt_eng::isfinite_f(starter)) {
            const auto value = static_cast<uint32_t>(dt_eng::clampf(starter, 0.0f, 2.0f) * 1000.0f);
            if (value > max_starter_milli) max_starter_milli = value;
        }
    }
};

struct HealthLogGate {
    static constexpr uint64_t kIntervalMs = 5000u;
    static constexpr uint32_t kSessionLimit = 60u;
    uint64_t last_ms = 0u;
    uint32_t emitted = 0u;

    bool allow(bool enabled, uint64_t now_ms) {
        if (!enabled || emitted >= kSessionLimit) return false;
        if (emitted != 0u && (now_ms < last_ms || now_ms - last_ms < kIntervalMs)) return false;
        last_ms = now_ms;
        ++emitted;
        return true;
    }
};

struct ReplaceLossLog {
    static constexpr uint32_t kSessionLimit = 12u;
    HealthLogGate gate{};
    uint32_t previous_mask = 0u;
    uint32_t ran_after_start = 0u;

    // A failed crank can also fall below idle. Suppress spin-down only for
    // machines that made it past the starter and into sustained playback.
    void observe_mirror(uint32_t slot, bool acquired, bool starting, bool running) {
        const auto bit = 1u << slot;
        if (acquired || starting) ran_after_start &= ~bit;
        if (running && !starting) ran_after_start |= bit;
    }

    uint32_t lost_mirrors(const StockSnapshot& stock, uint32_t ready, bool sdl_failure) const {
        const auto expected = sdl_failure ? 0u : (stock.slow_stop_mask & ran_after_start);
        return previous_mask & stock.continuing_mask & ~ready & ~expected;
    }

    bool allow(uint64_t now_ms) {
        return gate.emitted < kSessionLimit && gate.allow(true, now_ms);
    }

    // Only compare slots matched by machine before the sweep. A normal
    // stop, despawn or slot reuse is not evidence that replacement failed.
    bool lost_readiness(const StockSnapshot& stock, uint32_t ready, bool sdl_failure = false) const {
        if (!previous_mask) return false;
        if (!stock.audio_present || !stock.mutex_acquired) return true;
        return (previous_mask & stock.low_gain_mask) || lost_mirrors(stock, ready, sdl_failure);
    }

    template<size_t N>
    void format(char (&out)[N], const StockSnapshot& stock, uint32_t ready,
                bool active_output, const dt_eng_fallback::SdlOutputHealth& output) const {
        const auto lost = lost_mirrors(stock, ready, output.last_fail_stage != dt_eng_fallback::kOutOk);
        const bool silent_pcm = output.stream_open && output.stream_draining && output.pushed_any && !output.audible_pcm;
        const char* cause = !stock.audio_present ? "no-manager"
                          : !stock.mutex_acquired ? "no-lock"
                          : !lost ? "low-gain"
                          : !active_output ? "mixer-inactive"
                          : silent_pcm ? "silent-pcm"
                          : !output.is_producing_audio() ? "sdl-not-ready"
                          : "mirror-inactive";
        out[0] = '\0';
        dt_eng_mod::cstr_append(out, N, "Replace readiness lost: gate=");
        dt_eng_mod::cstr_append(out, N, cause);
        auto field = [&](const char* key, uint32_t value) {
            dt_eng_mod::cstr_append(out, N, key);
            dt_eng_mod::append_u32(out, N, value);
        };
        field(" prior_ready=", __builtin_popcount(previous_mask));
        field(" ready=", __builtin_popcount(ready));
        field(" matched=", stock.matched);
        field(" eligible=", stock.eligible);
        field(" running=", stock.running);
        field(" spinning=", stock.spinning);
        field(" rpm_max=", stock.max_rpm);
        field(" cab=", stock.in_cab);
        field(" lost_coasting=", __builtin_popcount(lost & stock.coasting_mask));
        field(" lost_low_gain=", __builtin_popcount(previous_mask & stock.low_gain_mask));
        field(" invalid=", stock.invalid_signals);
        field(" active_output=", active_output);
        field(" stream_open=", output.stream_open);
        field(" draining=", output.stream_draining);
        field(" pushed=", output.pushed_any);
        field(" last_fail_stage=", static_cast<uint32_t>(output.last_fail_stage));
        field(" audible=", output.audible_pcm ? 1u : 0u);
        field(" peak_pcm=", output.last_peak_pcm);
    }
};

template<size_t N>
void format_health(char (&out)[N], const StockSnapshot& stock,
                   const dt_eng_mod::EngineVoicePool& pool,
                   const dt_eng_fallback::SdlOutputHealth& output,
                   const dt_eng_fallback::StockReadinessTable& readiness,
                   uint32_t mirror_count,
                   bool win_minimized = false) {
    out[0] = '\0';
    dt_eng_mod::cstr_append(out, N, "Audio health:");
    auto field = [&](const char* key, uint32_t value) {
        dt_eng_mod::cstr_append(out, N, key);
        dt_eng_mod::append_u32(out, N, value);
    };
    field(" mode=", pool.settings.stock_mode);
    field(" user_muted=", pool.settings.muted ? 1u : 0u);
    field(" runtime_muted=", pool.runtime_muted ? 1u : 0u);
    field(" snapshot=", stock.fresh ? 1u : 0u);
    field(" audio=", stock.audio_present ? 1u : 0u);
    field(" lock=", stock.mutex_acquired ? 1u : 0u);
    field(" stock=", stock.stock_voices);
    field(" matched=", stock.matched);
    field(" eligible=", stock.eligible);
    field(" running=", stock.running);
    field(" spinning=", stock.spinning);
    field(" cab=", stock.in_cab);
    field(" invalid=", stock.invalid_signals);
    field(" rpm_max=", stock.max_rpm);
    field(" starter_max_milli=", stock.max_starter_milli);
    field(" rpm_target_max=", stock.max_rpm_target);
    field(" idle_max=", stock.max_idle_rpm);
    field(" mirrors=", mirror_count);
    field(" mixed=", pool.count_mixed_voices());

    uintptr_t ready_keys[dt_eng_fallback::kMaxStockVoices]{};
    uint32_t ready_count = 0u, ready_seq = 0u;
    if (!readiness.snapshot_ready_keys(ready_keys, ready_count, ready_seq)) ready_count = 0u;
    field(" ready=", ready_count);

    uint32_t banks_ready = 0u, banks_loading = 0u, banks_failed = 0u;
    for (uint32_t i = 0u; i < pool.profile_count; ++i) {
        // Alias profiles share their donor's bank; report each physical bank once.
        if (!pool.profiles[i].valid || pool.resolve_bank_owner_index(i) != static_cast<int32_t>(i)) continue;
        const auto state = pool.profile_bank_state(i);
        if (state == dt_eng_mod::kBankLoaded) ++banks_ready;
        else if (state == dt_eng_mod::kBankLoading) ++banks_loading;
        else if (state == dt_eng_mod::kBankFailed) ++banks_failed;
    }
    field(" banks_ready=", banks_ready);
    field(" banks_loading=", banks_loading);
    field(" banks_failed=", banks_failed);
    field(" active_output=", pool.has_active_output() ? 1u : 0u);
    field(" stream_open=", output.stream_open ? 1u : 0u);
    field(" draining=", output.stream_draining ? 1u : 0u);
    field(" pushed=", output.pushed_any ? 1u : 0u);
    field(" queued=", output.prev_queued_after_push > 0 ? static_cast<uint32_t>(output.prev_queued_after_push) : 0u);
    field(" last_fail_stage=", static_cast<uint32_t>(output.last_fail_stage));
    field(" audible=", output.audible_pcm ? 1u : 0u);
    field(" peak_pcm=", output.last_peak_pcm);
    field(" win_min=", win_minimized ? 1u : 0u);
}

} // namespace dt_eng_diag
