#pragma once
// Freestanding real-time 48 kHz multi-voice engine & drivetrain audio mixer for Dirt Town mods.
// Modeled directly after dirt-town-helicopter-mod/src/qh400_audio.h so it drops into a Win64
// Dirt Town SDL3 AudioStream plugin or runs inside the desktop Engine Sound Lab.

#include "dt_engine_math.h"
#include "dt_engine_sim.h"
#include <stdint.h>

namespace dt_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0;
};

struct LoopVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;

    void reset_phase(double normalized_pos = 0.0) {
        if (clip.count > 0) {
            double p = normalized_pos * static_cast<double>(clip.count);
            while (p >= static_cast<double>(clip.count)) p -= static_cast<double>(clip.count);
            while (p < 0.0) p += static_cast<double>(clip.count);
            phase = p;
        } else {
            phase = 0.0;
        }
    }

    float sample_step() {
        if (!clip.samples || clip.count < 2 || gain <= 0.0004f) {
            // Still advance phase softly when pitched if active, or stay parked at zero gain.
            return 0.0f;
        }
        uint32_t i0 = static_cast<uint32_t>(phase) % clip.count;
        uint32_t i1 = (i0 + 1u) % clip.count;
        float frac = static_cast<float>(phase - static_cast<double>(static_cast<uint32_t>(phase)));
        float s0 = static_cast<float>(clip.samples[i0]) * (1.0f / 32768.0f);
        float s1 = static_cast<float>(clip.samples[i1]) * (1.0f / 32768.0f);
        phase += static_cast<double>(dt_eng::clampf(pitch, 0.25f, 3.2f));
        if (phase >= static_cast<double>(clip.count))
            phase -= static_cast<double>(clip.count);
        return (s0 + (s1 - s0) * frac) * gain;
    }
};

struct OneShotVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;
    bool active = false;

    void trigger(float g, float p = 1.0f) {
        if (!clip.samples || clip.count < 2) return;
        phase = 0.0;
        gain = g;
        pitch = dt_eng::clampf(p, 0.5f, 2.0f);
        active = true;
    }

    float sample_step() {
        if (!active || !clip.samples) return 0.0f;
        uint32_t i0 = static_cast<uint32_t>(phase);
        if (i0 + 1u >= clip.count) {
            active = false;
            return 0.0f;
        }
        float frac = static_cast<float>(phase - static_cast<double>(i0));
        float s0 = static_cast<float>(clip.samples[i0]) * (1.0f / 32768.0f);
        float s1 = static_cast<float>(clip.samples[i0 + 1u]) * (1.0f / 32768.0f);
        phase += static_cast<double>(pitch);
        return (s0 + (s1 - s0) * frac) * gain;
    }
};

inline bool parse_pcm16_wav(const uint8_t* bytes, uint32_t len, WavClip& out) {
    out.samples = nullptr;
    out.count = 0u;
    if (!bytes || len < 44u) return false;
    if (bytes[0] != 'R' || bytes[1] != 'I' || bytes[2] != 'F' || bytes[3] != 'F') return false;
    if (bytes[8] != 'W' || bytes[9] != 'A' || bytes[10] != 'V' || bytes[11] != 'E') return false;
    bool has_valid_fmt = false;
    bool has_data = false;
    uint32_t off = 12u;
    while (off + 8u <= len) {
        const uint32_t csize = static_cast<uint32_t>(bytes[off + 4]) |
                               (static_cast<uint32_t>(bytes[off + 5]) << 8) |
                               (static_cast<uint32_t>(bytes[off + 6]) << 16) |
                               (static_cast<uint32_t>(bytes[off + 7]) << 24);
        const uint32_t avail = len - (off + 8u);
        if (bytes[off] == 'f' && bytes[off + 1] == 'm' && bytes[off + 2] == 't' && bytes[off + 3] == ' ') {
            if (csize < 16u || avail < 16u) return false;
            const uint8_t* fp = bytes + off + 8u;
            const uint16_t audio_fmt = static_cast<uint16_t>(fp[0] | (static_cast<uint16_t>(fp[1]) << 8));
            const uint16_t channels = static_cast<uint16_t>(fp[2] | (static_cast<uint16_t>(fp[3]) << 8));
            const uint32_t sample_rate = static_cast<uint32_t>(fp[4]) |
                                         (static_cast<uint32_t>(fp[5]) << 8) |
                                         (static_cast<uint32_t>(fp[6]) << 16) |
                                         (static_cast<uint32_t>(fp[7]) << 24);
            const uint16_t bits = static_cast<uint16_t>(fp[14] | (static_cast<uint16_t>(fp[15]) << 8));
            if (audio_fmt != 1u || channels != 1u || bits != 16u || sample_rate == 0u) return false;
            has_valid_fmt = true;
        } else if (bytes[off] == 'd' && bytes[off + 1] == 'a' && bytes[off + 2] == 't' && bytes[off + 3] == 'a') {
            const uint32_t use = csize < avail ? csize : avail;
            out.samples = reinterpret_cast<const int16_t*>(bytes + off + 8u);
            out.count = use / 2u;
            has_data = (out.count > 0u);
        }
        if (has_valid_fmt && has_data) return true;
        const uint64_t step = 8ull + static_cast<uint64_t>(csize) + static_cast<uint64_t>(csize & 1u);
        if (step > static_cast<uint64_t>(len - off)) break;
        off += static_cast<uint32_t>(step);
    }
    if (!has_valid_fmt || !has_data) {
        out.samples = nullptr;
        out.count = 0u;
        return false;
    }
    return true;
}

struct LayerMixControls {
    float master_gain = 1.0f;
    float combustion_gain = 1.0f;
    float overrun_gain = 1.0f;
    float turbo_gain = 1.0f;
    float cvt_gain = 1.0f;
    float gravel_gain = 1.0f;
    float shots_gain = 1.0f;
};

struct MixerMeters {
    float idle_w = 0.0f;
    float mid_w = 0.0f;
    float high_w = 0.0f;
    float overrun_w = 0.0f;
    float turbo_w = 0.0f;
    float cvt_w = 0.0f;
    float gravel_w = 0.0f;
    float cab_mix = 0.0f;
    float peak_linear = 0.0f;
};

struct EngineAudioMixer {
    // Looping stems (ext + cab pairs for realistic open-cage/cockpit vs exterior perspective)
    LoopVoice idle_ext, idle_cab;
    LoopVoice mid_ext, mid_cab;
    LoopVoice high_ext, high_cab;
    LoopVoice overrun_ext, overrun_cab;
    LoopVoice turbo_ext, turbo_cab;
    LoopVoice cvt_ext, cvt_cab;
    LoopVoice gravel_loop;

    // One-shot mechanical / transient cues
    OneShotVoice start_shot;
    OneShotVoice stop_shot;
    OneShotVoice bov_shot;
    OneShotVoice limiter_shot;

    // Anchor RPMs for pitch scaling (configured per engine profile)
    float idle_anchor_rpm = 1150.0f;
    float mid_anchor_rpm = 3600.0f;
    float high_anchor_rpm = 7200.0f;
    float overrun_anchor_rpm = 4200.0f;

    LayerMixControls layer_ctrl{};
    MixerMeters meters{};

    float cab_blend = 0.0f;
    float crank_env = 0.0f;
    float doppler_pitch = 1.0f;

    void reset_voices() {
        idle_ext.gain = idle_cab.gain = 0.0f;
        mid_ext.gain = mid_cab.gain = 0.0f;
        high_ext.gain = high_cab.gain = 0.0f;
        overrun_ext.gain = overrun_cab.gain = 0.0f;
        turbo_ext.gain = turbo_cab.gain = 0.0f;
        cvt_ext.gain = cvt_cab.gain = 0.0f;
        gravel_loop.gain = 0.0f;
        start_shot.active = stop_shot.active = bov_shot.active = limiter_shot.active = false;
        cab_blend = 0.0f;
        crank_env = 0.0f;
        doppler_pitch = 1.0f;
        meters = {};
    }

    void update_params(const dt_eng::EngineState& s, float dt, bool muted,
                       float surface_gravel = 1.0f, bool apply_dist_atten = true) {
        if (muted) {
            idle_ext.gain = idle_cab.gain = 0.0f;
            mid_ext.gain = mid_cab.gain = 0.0f;
            high_ext.gain = high_cab.gain = 0.0f;
            overrun_ext.gain = overrun_cab.gain = 0.0f;
            turbo_ext.gain = turbo_cab.gain = 0.0f;
            cvt_ext.gain = cvt_cab.gain = 0.0f;
            gravel_loop.gain = 0.0f;
            start_shot.active = stop_shot.active = bov_shot.active = limiter_shot.active = false;
            meters = {};
            return;
        }

        float m_gain = dt_eng::clampf(layer_ctrl.master_gain, 0.0f, 2.5f);
        cab_blend = dt_eng::move_toward(cab_blend, s.cab_camera ? 1.0f : 0.0f, dt / 0.16f);
        float ext = 1.0f - cab_blend;
        float cab = cab_blend;
        float cab_shot_atten = dt_eng::lerpf(1.0f, 0.78f, cab_blend);
        float shot_g = m_gain * dt_eng::clampf(layer_ctrl.shots_gain, 0.0f, 2.5f) * cab_shot_atten;
        float dp = s.cab_camera ? 1.0f : dt_eng::clampf(doppler_pitch, 0.88f, 1.12f);

        if (shot_g > 0.0005f) {
            if (s.trig_sound_start) start_shot.trigger(0.72f * shot_g, 1.0f * dp);
            if (s.trig_sound_stop) stop_shot.trigger(0.65f * shot_g, 1.0f * dp);
            if (s.trig_sound_bov) bov_shot.trigger(0.68f * s.last_bov_strength * shot_g, (0.94f + 0.14f * s.last_bov_strength) * dp);
            if (s.trig_sound_limiter) limiter_shot.trigger(0.60f * shot_g, (0.96f + 0.08f * dt_eng::sinf_fast(s.sim_clock * 31.0f)) * dp);
        }

        // Distance attenuation (close 1.0 when seated in cab or when VoicePool applies master rolloff)
        float dist_atten = (!apply_dist_atten || s.cab_camera)
            ? 1.0f
            : (1.0f / (1.0f + s.listener_dist_m * s.listener_dist_m * 0.0045f));

        // Smooth handoff from starter catch flare into steady idle loop (avoid pitched-down idle bleed during cranking)
        float target_env = s.running ? 1.0f : (s.cranking ? dt_eng::smoothstep(0.62f, 0.75f, s.crank_timer) * 0.35f : 0.0f);
        crank_env = dt_eng::exp_smooth(crank_env, target_env, s.running ? 7.5f : 6.0f, dt);

        if (crank_env <= 0.001f) {
            idle_ext.gain = idle_cab.gain = 0.0f;
            mid_ext.gain = mid_cab.gain = 0.0f;
            high_ext.gain = high_cab.gain = 0.0f;
            overrun_ext.gain = overrun_cab.gain = 0.0f;
            turbo_ext.gain = turbo_cab.gain = 0.0f;
            cvt_ext.gain = cvt_cab.gain = 0.0f;
            gravel_loop.gain = 0.0f;
            meters = {};
            meters.cab_mix = cab_blend;
            return;
        }

        float rpm = dt_eng::maxf(s.rpm, idle_anchor_rpm * 0.4f);

        // Log-RPM equal-power crossfades across Idle -> Mid -> High anchors
        float l_rpm = dt_eng::logf_fast(rpm);
        float l_idle = dt_eng::logf_fast(dt_eng::maxf(idle_anchor_rpm, 300.0f));
        float l_mid = dt_eng::logf_fast(dt_eng::maxf(mid_anchor_rpm, idle_anchor_rpm + 200.0f));
        float l_high = dt_eng::logf_fast(dt_eng::maxf(high_anchor_rpm, mid_anchor_rpm + 200.0f));

        float w_idle = 0.0f, w_mid = 0.0f, w_high = 0.0f;
        if (l_rpm <= l_mid) {
            float u = dt_eng::smoothstep(0.14f, 0.86f, (l_rpm - l_idle) / (l_mid - l_idle));
            w_idle = dt_eng::cosf_fast(u * (dt_eng::kHalfPi));
            w_mid = dt_eng::sinf_fast(u * (dt_eng::kHalfPi));
        } else {
            float u = dt_eng::smoothstep(0.14f, 0.86f, (l_rpm - l_mid) / (l_high - l_mid));
            w_mid = dt_eng::cosf_fast(u * (dt_eng::kHalfPi));
            w_high = dt_eng::sinf_fast(u * (dt_eng::kHalfPi));
        }

        // Load shaping: closed throttle eases primary exhaust pressure while overrun rises
        float load_drive = dt_eng::lerpf(0.62f, 1.18f, s.engine_load);
        float comb_base = crank_env * dist_atten * load_drive * m_gain * layer_ctrl.combustion_gain;

        // If overrun is active, slightly dip primary combustion and blend hollow overrun loop
        float ovr = s.overrun_amount;
        comb_base *= (1.0f - 0.35f * ovr);

        idle_ext.pitch = (rpm / dt_eng::maxf(idle_anchor_rpm, 300.0f)) * dp;
        idle_cab.pitch = idle_ext.pitch;
        mid_ext.pitch = (rpm / dt_eng::maxf(mid_anchor_rpm, 300.0f)) * dp;
        mid_cab.pitch = mid_ext.pitch;
        high_ext.pitch = (rpm / dt_eng::maxf(high_anchor_rpm, 300.0f)) * dp;
        high_cab.pitch = high_ext.pitch;
        overrun_ext.pitch = (rpm / dt_eng::maxf(overrun_anchor_rpm, 300.0f)) * dp;
        overrun_cab.pitch = overrun_ext.pitch;

        idle_ext.gain = w_idle * comb_base * ext;
        idle_cab.gain = w_idle * comb_base * cab * 0.88f;
        mid_ext.gain = w_mid * comb_base * ext;
        mid_cab.gain = w_mid * comb_base * cab * 0.88f;
        high_ext.gain = w_high * comb_base * ext;
        high_cab.gain = w_high * comb_base * cab * 0.86f;

        float ovr_base = crank_env * dist_atten * ovr * 0.85f * m_gain * layer_ctrl.overrun_gain;
        overrun_ext.gain = ovr_base * ext;
        overrun_cab.gain = ovr_base * cab * 0.85f;

        // Turbocharger spool whistle
        float turbo_lvl = s.cfg.has_turbo
            ? (crank_env * dist_atten * dt_eng::smoothstep(0.08f, 0.90f, s.turbo_spool) * 0.58f * m_gain * layer_ctrl.turbo_gain)
            : 0.0f;
        float turbo_p = dt_eng::lerpf(0.55f, 1.38f, s.turbo_spool) * dp;
        turbo_ext.pitch = turbo_p;
        turbo_cab.pitch = turbo_p;
        turbo_ext.gain = turbo_lvl * ext;
        turbo_cab.gain = turbo_lvl * cab * 0.72f;

        // CVT belt / driveline / hydrostatic pump whine.
        // For HydrostaticGovernor machines (excavators/dozers/skidsteers), blend RPM and
        // engine load when stationary so hydraulic work whines authentically at 0 m/s.
        float cvt_lvl = crank_env * dist_atten * s.belt_load * 0.42f * m_gain * layer_ctrl.cvt_gain;
        float cvt_drive = dt_eng::clampf(s.speed_mps / dt_eng::maxf(s.cfg.top_speed_mps, 1.0f), 0.0f, 1.0f);
        if (s.cfg.drivetrain == dt_eng::DrivetrainMode::HydrostaticGovernor) {
            const float rpm_norm = dt_eng::clampf(
                (rpm - s.cfg.idle_rpm) / dt_eng::maxf(s.cfg.redline_rpm - s.cfg.idle_rpm, 100.0f),
                0.0f, 1.0f
            );
            const float hyd_drive = dt_eng::clampf(0.55f * rpm_norm + 0.45f * s.engine_load, 0.0f, 1.0f);
            cvt_drive = dt_eng::maxf(cvt_drive, hyd_drive);
        }
        float cvt_p = dt_eng::lerpf(0.55f, 1.55f, cvt_drive) * dp;
        cvt_ext.pitch = cvt_p;
        cvt_cab.pitch = cvt_p;
        cvt_ext.gain = cvt_lvl * ext;
        cvt_cab.gain = cvt_lvl * cab * 0.92f;

        // Knobby gravel tire scrub loop (scales linearly with surface_gravel [0..1])
        float spd_norm = dt_eng::smoothstep(0.8f, 18.0f, s.speed_mps);
        float grav_lvl = dt_eng::clampf(surface_gravel, 0.0f, 1.0f) * dist_atten * spd_norm * 0.48f * m_gain * layer_ctrl.gravel_gain;
        gravel_loop.pitch = dt_eng::lerpf(0.65f, 1.45f, spd_norm) * dp;
        gravel_loop.gain = grav_lvl;

        meters.idle_w = w_idle * comb_base;
        meters.mid_w = w_mid * comb_base;
        meters.high_w = w_high * comb_base;
        meters.overrun_w = ovr_base;
        meters.turbo_w = turbo_lvl;
        meters.cvt_w = cvt_lvl;
        meters.gravel_w = grav_lvl;
        meters.cab_mix = cab_blend;
    }

    void render_pcm16(int16_t* out, uint32_t frames) {
        float peak = 0.0f;
        for (uint32_t i = 0; i < frames; ++i) {
            float mix = 0.0f;
            mix += idle_ext.sample_step();
            mix += idle_cab.sample_step();
            mix += mid_ext.sample_step();
            mix += mid_cab.sample_step();
            mix += high_ext.sample_step();
            mix += high_cab.sample_step();
            mix += overrun_ext.sample_step();
            mix += overrun_cab.sample_step();
            mix += turbo_ext.sample_step();
            mix += turbo_cab.sample_step();
            mix += cvt_ext.sample_step();
            mix += cvt_cab.sample_step();
            mix += gravel_loop.sample_step();
            mix += start_shot.sample_step();
            mix += stop_shot.sample_step();
            mix += bov_shot.sample_step();
            mix += limiter_shot.sample_step();
            // Soft limiter (matching qh400_audio.h) to guarantee zero harsh clipping
            mix = mix / (1.0f + dt_eng::absf(mix) * 0.35f);
            float clamped = dt_eng::clampf(mix, -0.98f, 0.98f);
            float a = dt_eng::absf(clamped);
            if (a > peak) peak = a;
            out[i] = static_cast<int16_t>(clamped * 32767.0f);
        }
        meters.peak_linear = peak;
    }
};

} // namespace dt_audio
