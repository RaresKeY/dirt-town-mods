#pragma once
// Freestanding real-time 48 kHz multi-voice engine & drivetrain audio mixer for Dirt Town mods.
// Shared 1:1 between the Engine Sound Lab and native Win64 Dirt Town plugins (engine-sounds).

#include "dt_engine_math.h"
#include "dt_engine_sim.h"
#include <stdint.h>

namespace dt_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0;
};

// 4-point cubic Hermite (Catmull-Rom) circular loop sample interpolation (~20 dB lower imaging than linear).
inline float sample_loop_cubic(const WavClip& c, double phase) {
    const uint32_t n = c.count;
    const uint32_t ip = static_cast<uint32_t>(phase);
    const uint32_t i1 = (ip < n) ? ip : (ip % n);
    const uint32_t i0 = (i1 == 0u) ? (n - 1u) : (i1 - 1u);
    const uint32_t i2 = (i1 + 1u < n) ? (i1 + 1u) : 0u;
    const uint32_t i3 = (i2 + 1u < n) ? (i2 + 1u) : 0u;
    const float t = static_cast<float>(phase - static_cast<double>(ip));
    constexpr float kScale = 1.0f / 32768.0f;
    const float y0 = static_cast<float>(c.samples[i0]) * kScale;
    const float y1 = static_cast<float>(c.samples[i1]) * kScale;
    const float y2 = static_cast<float>(c.samples[i2]) * kScale;
    const float y3 = static_cast<float>(c.samples[i3]) * kScale;
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

inline void advance_loop_phase(double& phase, double inc, uint32_t count) {
    phase += inc;
    const double dcount = static_cast<double>(count);
    if (phase >= dcount) {
        phase -= dcount;
        if (phase >= dcount) phase = 0.0;
    } else if (phase < 0.0) {
        phase = 0.0;
    }
}

struct LoopVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;       // Target gain updated per control step
    float pitch = 1.0f;      // Target pitch updated per control step
    float cur_gain = 0.0f;   // Per-sample smoothed gain (zipper/click-free)
    float cur_pitch = 1.0f;  // Per-sample smoothed pitch

    // Click-free 5.3 ms crossfade state when swapping clips live (e.g. ContactKind swap)
    WavClip prev_clip{};
    double prev_phase = 0.0;
    float xfade = 1.0f;

    void reset_phase(double normalized_pos = 0.0) {
        if (clip.count > 0u) {
            double p = normalized_pos * static_cast<double>(clip.count);
            while (p >= static_cast<double>(clip.count)) p -= static_cast<double>(clip.count);
            while (p < 0.0) p += static_cast<double>(clip.count);
            phase = p;
        } else {
            phase = 0.0;
        }
        prev_clip = {};
        prev_phase = 0.0;
        xfade = 1.0f;
    }

    void hard_silence() {
        gain = 0.0f;
        cur_gain = 0.0f;
        prev_clip = {};
        xfade = 1.0f;
    }

    void set_clip_safe(WavClip next) {
        if (clip.samples == next.samples && clip.count == next.count) return;
        // Preserve outgoing clip for a 256-sample (5.3 ms) crossfade when audible
        if (clip.samples && clip.count >= 2u && cur_gain > 0.0005f) {
            prev_clip = clip;
            prev_phase = phase;
            xfade = 0.0f;
        } else {
            prev_clip = {};
            xfade = 1.0f;
        }
        clip = next;
        if (clip.count == 0u || !clip.samples) {
            phase = 0.0;
        } else if (phase >= static_cast<double>(clip.count) || phase < 0.0) {
            phase = 0.0;
        }
    }

    float sample_step() {
        // ~2.6 ms gain ramp and ~1.7 ms pitch ramp at 48 kHz eliminate all block-boundary clicks/zipper noise
        const float tgt_g = dt_eng::isfinite_f(gain) ? dt_eng::clampf(gain, 0.0f, 4.0f) : 0.0f;
        const float tgt_p = dt_eng::clampf(dt_eng::isfinite_f(pitch) ? pitch : 1.0f, 0.25f, 3.2f);
        if (cur_gain <= 0.00002f && tgt_g > 0.00002f) {
            // Starting from silence: lock initial pitch immediately so startup does not chirp from 1.0
            cur_pitch = tgt_p;
        } else {
            cur_pitch += (tgt_p - cur_pitch) * 0.012f;
        }
        cur_gain += (tgt_g - cur_gain) * 0.008f;
        if (cur_gain < 0.00001f && tgt_g <= 0.00005f) {
            cur_gain = 0.0f;
            prev_clip = {};
            xfade = 1.0f;
            return 0.0f;
        }
        const double inc = static_cast<double>(dt_eng::clampf(cur_pitch, 0.25f, 3.2f));
        float sample = 0.0f;
        if (clip.samples && clip.count >= 2u) {
            sample = sample_loop_cubic(clip, phase);
            advance_loop_phase(phase, inc, clip.count);
        }
        if (xfade < 1.0f) {
            float prev_s = 0.0f;
            if (prev_clip.samples && prev_clip.count >= 2u) {
                prev_s = sample_loop_cubic(prev_clip, prev_phase);
                advance_loop_phase(prev_phase, inc, prev_clip.count);
            }
            sample = prev_s * (1.0f - xfade) + sample * xfade;
            xfade += (1.0f / 256.0f);
            if (xfade >= 1.0f) {
                xfade = 1.0f;
                prev_clip = {};
            }
        }
        return sample * cur_gain;
    }
};

struct OneShotVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;
    bool active = false;

    // Overlapping 4 ms tail voice prevents hard clicks when retriggering mid-waveform (e.g. rev limiter / BOV)
    WavClip tail_clip{};
    double tail_phase = 0.0;
    float tail_gain = 0.0f;
    float tail_pitch = 1.0f;
    float tail_fade = 0.0f;

    void hard_stop() {
        active = false;
        tail_fade = 0.0f;
        tail_clip = {};
    }

    void trigger(float g, float p = 1.0f) {
        if (!clip.samples || clip.count < 2u) return;
        if (active && clip.samples && static_cast<uint32_t>(phase) + 1u < clip.count) {
            tail_clip = clip;
            tail_phase = phase;
            tail_gain = gain;
            tail_pitch = pitch;
            tail_fade = 1.0f;
        }
        phase = 0.0;
        gain = g;
        pitch = dt_eng::clampf(p, 0.5f, 2.0f);
        active = true;
    }

    static float sample_oneshot_edge_safe(const WavClip& c, double& ph, float p, bool& is_active) {
        const uint32_t i0 = static_cast<uint32_t>(ph);
        if (i0 + 1u >= c.count) {
            is_active = false;
            return 0.0f;
        }
        const float frac = static_cast<float>(ph - static_cast<double>(i0));
        const float s0 = static_cast<float>(c.samples[i0]) * (1.0f / 32768.0f);
        const float s1 = static_cast<float>(c.samples[i0 + 1u]) * (1.0f / 32768.0f);
        // Micro boundary fades (0.5 ms in, 1.3 ms out) guarantee zero start/end clicks even on raw/third-party WAVs
        float env = 1.0f;
        if (ph < 24.0) {
            env *= static_cast<float>(ph) * (1.0f / 24.0f);
        }
        const double rem = static_cast<double>(c.count - 1u) - ph;
        if (rem < 64.0) {
            env *= dt_eng::clampf(static_cast<float>(rem) * (1.0f / 64.0f), 0.0f, 1.0f);
        }
        ph += static_cast<double>(p);
        return (s0 + (s1 - s0) * frac) * env;
    }

    float sample_step() {
        float out = 0.0f;
        if (active && clip.samples) {
            out += sample_oneshot_edge_safe(clip, phase, pitch, active) * gain;
        }
        if (tail_fade > 0.0005f && tail_clip.samples) {
            bool tail_alive = true;
            const float ts = sample_oneshot_edge_safe(tail_clip, tail_phase, tail_pitch, tail_alive);
            out += ts * tail_gain * tail_fade;
            tail_fade -= (1.0f / 192.0f); // 4 ms linear fade-out
            if (!tail_alive || tail_fade <= 0.0f) {
                tail_fade = 0.0f;
                tail_clip = {};
            }
        }
        return out;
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

struct ContactCurveParams {
    float min_speed_mps;
    float full_speed_mps;
    float base_gain;
    float pitch_lo;
    float pitch_hi;
};

// Generalized speed/gain/pitch calibration per ground-contact class so wheeled motorcycles,
// off-road buggies, heavy earthmovers, rubber-tracked carriers, and slow steel crawlers each
// scale authentically across built-in and third-party vehicles.
inline ContactCurveParams contact_curve_for(dt_eng::ContactKind kind, float top_speed_mps) {
    const float vmax = dt_eng::maxf(top_speed_mps, 2.0f);
    switch (kind) {
    case dt_eng::ContactKind::MotoTires:
        return {0.80f, dt_eng::clampf(vmax * 0.68f, 14.0f, 25.0f), 0.22f, 0.78f, 1.36f};
    case dt_eng::ContactKind::OffroadTires:
        return {0.70f, dt_eng::clampf(vmax * 0.55f, 12.0f, 20.0f), 0.34f, 0.72f, 1.38f};
    case dt_eng::ContactKind::HeavyTires:
        return {0.40f, dt_eng::clampf(vmax * 0.85f, 3.8f, 12.5f), 0.40f, 0.68f, 1.32f};
    case dt_eng::ContactKind::RubberTracks:
        return {0.25f, dt_eng::clampf(vmax * 0.70f, 3.0f, 16.0f), 0.44f, 0.64f, 1.44f};
    case dt_eng::ContactKind::SteelTracks:
        return {0.14f, dt_eng::clampf(vmax * 0.80f, 2.2f, 5.2f), 0.50f, 0.60f, 1.48f};
    default:
        return {0.80f, 18.0f, 0.0f, 1.0f, 1.0f};
    }
}

struct LayerMixControls {
    float master_gain = 1.0f;
    float combustion_gain = 1.0f;
    float overrun_gain = 1.0f;
    float turbo_gain = 1.0f;
    float cvt_gain = 1.0f;
    float gravel_gain = 1.0f; // Wheel rolling/gravel scrub gain
    float shots_gain = 1.0f;
    float track_gain = 1.0f;  // Tracked undercarriage clatter & belt scrub gain
};

struct MixerMeters {
    float idle_w = 0.0f;
    float mid_w = 0.0f;
    float high_w = 0.0f;
    float overrun_w = 0.0f;
    float turbo_w = 0.0f;
    float cvt_w = 0.0f;
    float gravel_w = 0.0f; // Active wheel rolling weight
    float cab_mix = 0.0f;
    float peak_linear = 0.0f;
    float track_w = 0.0f;  // Active track contact weight
};

struct EngineAudioMixer {
    // Looping stems (ext + cab pairs for realistic open-cage/cockpit vs exterior perspective)
    LoopVoice idle_ext, idle_cab;
    LoopVoice mid_ext, mid_cab;
    LoopVoice high_ext, high_cab;
    LoopVoice overrun_ext, overrun_cab;
    LoopVoice turbo_ext, turbo_cab;
    LoopVoice cvt_ext, cvt_cab;
    LoopVoice gravel_loop; // Active wheeled contact voice
    LoopVoice track_loop;  // Active tracked contact voice

    // Shared undercarriage contact clip table indexed by ContactKind [1..5]
    // (1=MotoTires, 2=OffroadTires, 3=HeavyTires, 4=RubberTracks, 5=SteelTracks)
    // plus per-bank fallback clips (e.g. legacy 17-WAV packs without shared library).
    static constexpr uint32_t kUndercarriageSlots = 6u;
    WavClip undercarriage_clips[kUndercarriageSlots]{};
    WavClip bank_gravel_clip{};
    WavClip bank_track_clip{};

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

    void set_undercarriage_clip(dt_eng::ContactKind kind, WavClip clip) {
        const uint32_t idx = static_cast<uint32_t>(kind);
        if (idx >= 1u && idx < kUndercarriageSlots) {
            undercarriage_clips[idx] = clip;
        }
    }

    void clear_clip_references() {
        auto clr_l = [](LoopVoice& lv) { lv.prev_clip = {}; lv.prev_phase = 0.0; lv.xfade = 1.0f; };
        clr_l(idle_ext); clr_l(idle_cab); clr_l(mid_ext); clr_l(mid_cab);
        clr_l(high_ext); clr_l(high_cab); clr_l(overrun_ext); clr_l(overrun_cab);
        clr_l(turbo_ext); clr_l(turbo_cab); clr_l(cvt_ext); clr_l(cvt_cab);
        clr_l(gravel_loop); clr_l(track_loop);
        start_shot.hard_stop(); stop_shot.hard_stop(); bov_shot.hard_stop(); limiter_shot.hard_stop();
    }

    void reset_voices() {
        idle_ext.hard_silence(); idle_cab.hard_silence();
        mid_ext.hard_silence(); mid_cab.hard_silence();
        high_ext.hard_silence(); high_cab.hard_silence();
        overrun_ext.hard_silence(); overrun_cab.hard_silence();
        turbo_ext.hard_silence(); turbo_cab.hard_silence();
        cvt_ext.hard_silence(); cvt_cab.hard_silence();
        gravel_loop.hard_silence();
        track_loop.hard_silence();
        start_shot.hard_stop(); stop_shot.hard_stop(); bov_shot.hard_stop(); limiter_shot.hard_stop();
        cab_blend = 0.0f;
        crank_env = 0.0f;
        doppler_pitch = 1.0f;
        meters = {};
    }

    void update_params(const dt_eng::EngineState& s, float dt, bool muted,
                       float surface_gravel = 1.0f, bool apply_dist_atten = true) {
        if (muted) {
            idle_ext.hard_silence(); idle_cab.hard_silence();
            mid_ext.hard_silence(); mid_cab.hard_silence();
            high_ext.hard_silence(); high_cab.hard_silence();
            overrun_ext.hard_silence(); overrun_cab.hard_silence();
            turbo_ext.hard_silence(); turbo_cab.hard_silence();
            cvt_ext.hard_silence(); cvt_cab.hard_silence();
            gravel_loop.hard_silence();
            track_loop.hard_silence();
            start_shot.hard_stop(); stop_shot.hard_stop(); bov_shot.hard_stop(); limiter_shot.hard_stop();
            meters = {};
            return;
        }

        const float dp = s.cab_camera ? 1.0f : dt_eng::clampf(doppler_pitch, 0.85f, 1.15f);
        float m_gain = dt_eng::clampf(layer_ctrl.master_gain, 0.0f, 2.5f);
        float shot_g = m_gain * dt_eng::clampf(layer_ctrl.shots_gain, 0.0f, 2.5f);

        // Distance attenuation (close 1.0 when seated in cab, or bypassed when outer 3D pool attenuates once)
        float dist_atten = (!apply_dist_atten || s.cab_camera)
            ? 1.0f
            : (1.0f / (1.0f + s.listener_dist_m * s.listener_dist_m * 0.0045f));

        cab_blend = dt_eng::move_toward(cab_blend, s.cab_camera ? 1.0f : 0.0f, dt / 0.16f);
        float ext = 1.0f - cab_blend;
        float cab = cab_blend;
        const float shot_cab_atten = dt_eng::lerpf(1.0f, 0.78f, cab_blend);

        if (s.trig_sound_start) start_shot.trigger(0.72f * shot_g * shot_cab_atten, 1.0f * dp);
        if (s.trig_sound_stop) stop_shot.trigger(0.65f * shot_g * shot_cab_atten, 1.0f * dp);
        if (s.trig_sound_bov) bov_shot.trigger(0.68f * s.last_bov_strength * shot_g * shot_cab_atten, (0.94f + 0.14f * s.last_bov_strength) * dp);
        if (s.trig_sound_limiter) limiter_shot.trigger(0.60f * shot_g * shot_cab_atten, (0.96f + 0.08f * dt_eng::sinf_fast(s.sim_clock * 31.0f)) * dp);

        // Smooth handoff from starter catch flare into steady idle loop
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
            track_loop.gain = 0.0f;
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

        // Generalized ground-contact routing: resolve active ContactKind (Wheels vs Tracks)
        // against the shared undercarriage library (falling back to bank clips when standalone).
        const float surf_amt = dt_eng::clampf(surface_gravel, 0.0f, 1.0f);
        const dt_eng::ContactKind ck = s.active_contact;
        const bool is_tracks = dt_eng::is_tracked_contact(ck);
        const bool is_wheels = dt_eng::is_wheeled_contact(ck);
        const float cab_surface_atten = dt_eng::lerpf(1.0f, 0.76f, cab_blend);
        float wheel_lvl = 0.0f;
        float track_lvl = 0.0f;

        if (surf_amt > 0.001f && (is_wheels || is_tracks)) {
            const ContactCurveParams curve = contact_curve_for(ck, s.cfg.top_speed_mps);
            const dt_eng::ContactKind def_ck = dt_eng::resolve_default_contact(s.cfg.default_contact, s.cfg.running_gear);
            const bool using_default = (ck == def_ck);
            const float full_spd = (using_default && s.cfg.surface_full_speed_mps > 0.5f)
                ? s.cfg.surface_full_speed_mps
                : curve.full_speed_mps;
            const float min_spd = dt_eng::minf(curve.min_speed_mps, full_spd * 0.20f);
            const float spd_norm = dt_eng::smoothstep(min_spd, full_spd, s.speed_mps);
            const float g_scale = using_default ? dt_eng::clampf(s.cfg.surface_gain_scale, 0.20f, 1.80f) : 1.0f;

            const uint32_t cidx = static_cast<uint32_t>(ck);
            WavClip chosen{};
            if (cidx >= 1u && cidx < kUndercarriageSlots && undercarriage_clips[cidx].samples && undercarriage_clips[cidx].count >= 2u) {
                chosen = undercarriage_clips[cidx];
            } else if (is_tracks) {
                chosen = (bank_track_clip.samples && bank_track_clip.count >= 2u) ? bank_track_clip : track_loop.clip;
            } else {
                chosen = (bank_gravel_clip.samples && bank_gravel_clip.count >= 2u) ? bank_gravel_clip : gravel_loop.clip;
            }

            if (is_tracks) {
                if (chosen.samples && chosen.count >= 2u) {
                    track_loop.set_clip_safe(chosen);
                    track_lvl = surf_amt * dist_atten * cab_surface_atten * spd_norm * curve.base_gain * g_scale * m_gain * layer_ctrl.track_gain;
                    track_loop.pitch = dt_eng::lerpf(curve.pitch_lo, curve.pitch_hi, spd_norm) * dp;
                }
            } else {
                if (chosen.samples && chosen.count >= 2u) {
                    gravel_loop.set_clip_safe(chosen);
                    wheel_lvl = surf_amt * dist_atten * cab_surface_atten * spd_norm * curve.base_gain * g_scale * m_gain * layer_ctrl.gravel_gain;
                    gravel_loop.pitch = dt_eng::lerpf(curve.pitch_lo, curve.pitch_hi, spd_norm) * dp;
                }
            }
        }
        gravel_loop.gain = wheel_lvl;
        track_loop.gain = track_lvl;

        meters.idle_w = w_idle * comb_base;
        meters.mid_w = w_mid * comb_base;
        meters.high_w = w_high * comb_base;
        meters.overrun_w = ovr_base;
        meters.turbo_w = turbo_lvl;
        meters.cvt_w = cvt_lvl;
        meters.gravel_w = wheel_lvl;
        meters.track_w = track_lvl;
        meters.cab_mix = cab_blend;
    }

    // Render unquantized 32-bit float mix (allows multi-voice pools to sum cleanly and soft-limit ONCE).
    void render_float(float* out, uint32_t frames) {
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
            mix += track_loop.sample_step();
            mix += start_shot.sample_step();
            mix += stop_shot.sample_step();
            mix += bov_shot.sample_step();
            mix += limiter_shot.sample_step();
            out[i] = mix;
            const float a = dt_eng::absf(mix);
            if (a > peak) peak = a;
        }
        meters.peak_linear = peak;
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
            mix += track_loop.sample_step();
            mix += start_shot.sample_step();
            mix += stop_shot.sample_step();
            mix += bov_shot.sample_step();
            mix += limiter_shot.sample_step();
            // Soft limiter to guarantee zero harsh digital clipping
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
