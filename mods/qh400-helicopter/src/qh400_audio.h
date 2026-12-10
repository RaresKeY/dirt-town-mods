#pragma once
// Freestanding real-time 48 kHz stereo 3D helicopter audio mixer backed by Dirt Town's SDL3 AudioStream.
// Loads the 10 mono 48 kHz PCM16 QH-400 WAV assets from <mod_dir>/assets/audio/ and mixes up to 4
// distance-prioritized helicopters with camera-yaw equal-power stereo panning (centered in 1st-person
// cab) and subtle bounded Doppler pitch shift for flybys.

#include "qh400_math.h"
#include "qh400_sim.h"
#include <stdint.h>

namespace qh_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0;
};

inline float sample_loop_cubic_qh(const WavClip& clip, double phase) {
    const uint32_t n = clip.count;
    const uint32_t ip = static_cast<uint32_t>(phase);
    const uint32_t i1 = (ip < n) ? ip : (ip % n);
    const uint32_t i0 = (i1 == 0u) ? (n - 1u) : (i1 - 1u);
    const uint32_t i2 = (i1 + 1u < n) ? (i1 + 1u) : 0u;
    const uint32_t i3 = (i2 + 1u < n) ? (i2 + 1u) : 0u;
    const float t = static_cast<float>(phase - static_cast<double>(ip));
    constexpr float kInv = 1.0f / 32768.0f;
    const float y0 = static_cast<float>(clip.samples[i0]) * kInv;
    const float y1 = static_cast<float>(clip.samples[i1]) * kInv;
    const float y2 = static_cast<float>(clip.samples[i2]) * kInv;
    const float y3 = static_cast<float>(clip.samples[i3]) * kInv;
    const float a0 = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    const float a1 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float a2 = -0.5f * y0 + 0.5f * y2;
    return ((a0 * t + a1) * t + a2) * t + y1;
}

inline float sample_oneshot_edge_safe_qh(const WavClip& clip, double phase) {
    const uint32_t idx = static_cast<uint32_t>(phase);
    if (idx >= clip.count) return 0.0f;
    const uint32_t idx1 = (idx + 1u < clip.count) ? (idx + 1u) : idx;
    const float frac = static_cast<float>(phase - static_cast<double>(idx));
    constexpr float kInv = 1.0f / 32768.0f;
    const float s0 = static_cast<float>(clip.samples[idx]) * kInv;
    const float s1 = static_cast<float>(clip.samples[idx1]) * kInv;
    float env = 1.0f;
    constexpr double kFadeIn = 24.0;
    constexpr double kFadeOut = 64.0;
    if (phase < kFadeIn && clip.count > 48u) {
        env *= static_cast<float>(phase / kFadeIn);
    }
    const double rem = static_cast<double>(clip.count) - phase;
    if (rem < kFadeOut && clip.count > 128u) {
        env *= qh::clampf(static_cast<float>(rem / kFadeOut), 0.0f, 1.0f);
    }
    return (s0 + (s1 - s0) * frac) * env;
}

struct LoopVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float cur_gain = 0.0f;
    float pitch = 1.0f;
    float cur_pitch = 1.0f;

    void hard_silence() {
        gain = 0.0f;
        cur_gain = 0.0f;
    }

    bool is_audible() const {
        return gain > 0.0002f || cur_gain > 0.0002f;
    }

    float sample_step() {
        if (!clip.samples || clip.count < 2) {
            cur_gain = 0.0f;
            return 0.0f;
        }
        const float target_p = qh::clampf(pitch, 0.2f, 2.5f);
        if (cur_gain <= 0.0002f && gain > 0.0002f) cur_pitch = target_p;
        cur_gain += (gain - cur_gain) * 0.008f;
        cur_pitch += (target_p - cur_pitch) * 0.012f;
        if (cur_gain <= 0.0002f) {
            if (gain <= 0.0002f) cur_gain = 0.0f;
            return 0.0f;
        }
        const float out = sample_loop_cubic_qh(clip, phase) * cur_gain;
        phase += static_cast<double>(cur_pitch);
        const double cnt = static_cast<double>(clip.count);
        if (phase >= cnt) phase -= cnt;
        return out;
    }
};

struct OneShotVoice {
    static constexpr uint32_t kRetrigFadeSamples = 192u; // ~4 ms overlap fade on retrigger
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;
    bool active = false;
    WavClip tail_clip{};
    double tail_phase = 0.0;
    float tail_gain = 0.0f;
    float tail_pitch = 1.0f;
    uint32_t tail_fade = 0u;

    void hard_stop() {
        active = false;
        tail_fade = 0u;
    }

    bool is_playing() const {
        return active || tail_fade > 0u;
    }

    void trigger(float g, float p = 1.0f) {
        if (!clip.samples || clip.count < 2) return;
        if (active && clip.samples && static_cast<uint32_t>(phase) < clip.count && gain > 0.0005f) {
            tail_clip = clip;
            tail_phase = phase;
            tail_gain = gain;
            tail_pitch = pitch;
            tail_fade = kRetrigFadeSamples;
        }
        phase = 0.0;
        gain = g;
        pitch = qh::clampf(p, 0.5f, 2.0f);
        active = true;
    }

    float sample_step() {
        float out = 0.0f;
        if (tail_fade > 0u && tail_clip.samples && tail_clip.count >= 2u) {
            if (static_cast<uint32_t>(tail_phase) < tail_clip.count) {
                const float w = static_cast<float>(tail_fade) / static_cast<float>(kRetrigFadeSamples);
                out += sample_oneshot_edge_safe_qh(tail_clip, tail_phase) * (tail_gain * w);
                tail_phase += static_cast<double>(tail_pitch);
                --tail_fade;
            } else {
                tail_fade = 0u;
            }
        }
        if (!active || !clip.samples) return out;
        if (static_cast<uint32_t>(phase) >= clip.count) {
            active = false;
            return out;
        }
        out += sample_oneshot_edge_safe_qh(clip, phase) * gain;
        phase += static_cast<double>(pitch);
        return out;
    }
};

// Clean-room procedural cockpit caution horn (intermittent 4 Hz dual-tone aviation buzzer @ 48 kHz).
struct LowRpmHornVoice {
    static constexpr double kSampleRate = 48000.0;
    double tone_phase = 0.0;
    double pulse_phase = 0.0;
    float gain = 0.0f;
    float cur_gain = 0.0f;

    void hard_silence() {
        gain = 0.0f;
        cur_gain = 0.0f;
        pulse_phase = 0.0;
    }

    bool is_audible() const {
        return gain > 0.0002f || cur_gain > 0.0002f;
    }

    float sample_step() {
        cur_gain += (gain - cur_gain) * 0.008f;
        if (cur_gain <= 0.0002f) {
            if (gain <= 0.0002f) {
                cur_gain = 0.0f;
                pulse_phase = 0.0;
            }
            return 0.0f;
        }
        const float p = static_cast<float>(pulse_phase);
        const float gate = qh::smoothstep(0.0f, 0.025f, p) * (1.0f - qh::smoothstep(0.50f, 0.54f, p));
        const float th = static_cast<float>(tone_phase) * qh::kTau;
        const float wave = 0.62f * qh::sinf_fast(th)
                         + 0.28f * qh::sinf_fast(th * 2.0f)
                         + 0.10f * qh::sinf_fast(th * 3.0f);
        tone_phase += 840.0 / kSampleRate;
        if (tone_phase >= 1.0) tone_phase -= 1.0;
        pulse_phase += 4.0 / kSampleRate;
        if (pulse_phase >= 1.0) pulse_phase -= 1.0;
        return wave * gate * cur_gain;
    }
};

// Procedural metallic rotor-strike crunch & resonance (zero external WAVs).
struct MetallicCrunchVoice {
    static constexpr uint32_t kDurationSamples = 16320u; // 340 ms @ 48 kHz
    uint32_t sample_idx = 0u;
    uint32_t rng = 0x51484352u;
    float gain = 0.0f;
    float pitch = 1.0f;
    float lp_noise = 0.0f;
    bool active = false;

    void hard_stop() {
        active = false;
        sample_idx = 0u;
        gain = 0.0f;
        lp_noise = 0.0f;
    }

    bool is_playing() const { return active; }

    void trigger(float intensity, float p = 1.0f) {
        sample_idx = 0u;
        gain = qh::clampf(intensity, 0.15f, 1.0f);
        pitch = qh::clampf(p, 0.75f, 1.35f);
        lp_noise = 0.0f;
        rng = 0x51484352u ^ static_cast<uint32_t>(gain * 65535.0f);
        active = true;
    }

    float sample_step() {
        if (!active) return 0.0f;
        if (sample_idx >= kDurationSamples) {
            active = false;
            return 0.0f;
        }
        const float t = static_cast<float>(sample_idx) * (1.0f / 48000.0f);
        ++sample_idx;
        const float atk = qh::minf(1.0f, t * 500.0f);
        const float scrape_env = atk * qh::expf_fast(-t * 15.0f);
        const float ring_env = atk * qh::expf_fast(-t * 8.5f);

        rng = rng * 1664525u + 1013904223u;
        const float white = (static_cast<float>((rng >> 8) & 0xFFFFu) * (1.0f / 32768.0f)) - 1.0f;
        lp_noise += (white - lp_noise) * 0.36f;
        const float hp_grit = white - lp_noise * 0.65f;

        const float base_w = t * qh::kTau * pitch;
        const float clang = 0.36f * qh::sinf_fast(base_w * 392.0f)
                          + 0.30f * qh::sinf_fast(base_w * 718.0f)
                          + 0.22f * qh::sinf_fast(base_w * 1285.0f)
                          + 0.12f * qh::sinf_fast(base_w * 2130.0f);
        return (hp_grit * 0.55f * scrape_env + clang * 0.50f * ring_env) * gain * 0.42f;
    }
};

enum class ClickCueKind : uint8_t {
    None = 0u,
    Switch = 1u,
    Door = 2u,
    Wiper = 3u,
};

// Subtle 2-slot procedural cockpit mechanical click / door latch / wiper tick one-shot synthesizer.
struct CockpitClickVoice {
    struct Slot {
        ClickCueKind kind = ClickCueKind::None;
        uint32_t idx = 0u;
        uint32_t len = 0u;
        uint32_t rng = 0x13579BDFu;
        float gain = 0.0f;
    };
    Slot slots[2]{};

    void hard_stop() {
        for (int i = 0; i < 2; ++i) {
            slots[i].kind = ClickCueKind::None;
            slots[i].idx = 0u;
            slots[i].len = 0u;
            slots[i].gain = 0.0f;
        }
    }

    bool is_playing() const {
        return slots[0].kind != ClickCueKind::None || slots[1].kind != ClickCueKind::None;
    }

    void trigger(ClickCueKind kind, float gain) {
        if (kind == ClickCueKind::None || gain <= 0.001f) return;
        int pick = 0;
        if (slots[0].kind == ClickCueKind::None || slots[0].kind == kind) pick = 0;
        else if (slots[1].kind == ClickCueKind::None || slots[1].kind == kind) pick = 1;
        else pick = (slots[0].idx >= slots[1].idx) ? 0 : 1;

        auto& s = slots[pick];
        s.kind = kind;
        s.idx = 0u;
        s.gain = qh::clampf(gain, 0.0f, 0.50f);
        s.rng = 0x13579BDFu ^ (static_cast<uint32_t>(kind) * 2654435761u);
        if (kind == ClickCueKind::Switch) s.len = 720u;      // 15 ms crisp toggle click
        else if (kind == ClickCueKind::Door) s.len = 4320u;  // 90 ms solid latch clunk
        else s.len = 1152u;                                  // 24 ms subtle wiper tick
    }

    float sample_step() {
        float sum = 0.0f;
        for (int i = 0; i < 2; ++i) {
            auto& s = slots[i];
            if (s.kind == ClickCueKind::None) continue;
            if (s.idx >= s.len) {
                s.kind = ClickCueKind::None;
                continue;
            }
            const float t = static_cast<float>(s.idx) * (1.0f / 48000.0f);
            ++s.idx;
            s.rng = s.rng * 1664525u + 1013904223u;
            const float noise = (static_cast<float>((s.rng >> 8) & 0xFFFFu) * (1.0f / 32768.0f)) - 1.0f;
            float v = 0.0f;
            if (s.kind == ClickCueKind::Switch) {
                const float e1 = qh::expf_fast(-t * 420.0f);
                const float t2 = t - 0.0055f;
                const float e2 = (t2 > 0.0f) ? (0.65f * qh::expf_fast(-t2 * 520.0f)) : 0.0f;
                const float tick = qh::sinf_fast(t * qh::kTau * 2350.0f) * 0.65f + noise * 0.35f;
                v = tick * (e1 + e2);
            } else if (s.kind == ClickCueKind::Door) {
                const float atk = qh::minf(1.0f, t * 700.0f);
                const float thump = qh::sinf_fast(t * qh::kTau * 165.0f) * atk * qh::expf_fast(-t * 36.0f);
                const float t2 = t - 0.018f;
                const float latch = (t2 > 0.0f)
                    ? ((qh::sinf_fast(t2 * qh::kTau * 840.0f) * 0.6f + noise * 0.4f) * qh::expf_fast(-t2 * 130.0f))
                    : 0.0f;
                v = thump * 0.72f + latch * 0.45f;
            } else {
                const float env = qh::minf(1.0f, t * 600.0f) * qh::expf_fast(-t * 170.0f);
                v = (qh::sinf_fast(t * qh::kTau * 620.0f) * 0.55f + noise * 0.25f) * env;
            }
            sum += v * s.gain;
        }
        return sum;
    }
};

inline bool parse_pcm16_wav(const uint8_t* bytes, uint32_t len, WavClip& out) {
    if (!bytes || len < 44u) return false;
    if (bytes[0] != 'R' || bytes[1] != 'I' || bytes[2] != 'F' || bytes[3] != 'F') return false;
    if (bytes[8] != 'W' || bytes[9] != 'A' || bytes[10] != 'V' || bytes[11] != 'E') return false;
    uint32_t off = 12u;
    while (off + 8u <= len) {
        uint32_t csize = static_cast<uint32_t>(bytes[off + 4]) |
                         (static_cast<uint32_t>(bytes[off + 5]) << 8) |
                         (static_cast<uint32_t>(bytes[off + 6]) << 16) |
                         (static_cast<uint32_t>(bytes[off + 7]) << 24);
        if (bytes[off] == 'd' && bytes[off + 1] == 'a' && bytes[off + 2] == 't' && bytes[off + 3] == 'a') {
            uint32_t avail = len - (off + 8u);
            uint32_t use = csize < avail ? csize : avail;
            out.samples = reinterpret_cast<const int16_t*>(bytes + off + 8u);
            out.count = use / 2u;
            return out.count > 0;
        }
        off += 8u + csize + (csize & 1u);
    }
    return false;
}

struct Listener3D {
    qh::Vec3d pos{0.0, 0.0, 0.0};
    qh::Vec3 vel{0.0f, 0.0f, 0.0f};
    float cam_yaw = 0.0f; // Dirt Town DtCamera::yaw -> right axis = (cos(yaw), 0, sin(yaw))
};

struct SpatialParams {
    float dist_m = 0.0f;
    float pan = 0.0f;     // [-1 = left .. 0 = center .. +1 = right]
    float doppler = 1.0f; // [0.86 .. 1.16]
};

inline void equal_power_pan(float pan, float& out_l, float& out_r) {
    const float p = qh::clampf(pan, -1.0f, 1.0f);
    const float angle = (p * 0.5f + 0.5f) * qh::kHalfPi;
    out_l = qh::cosf_fast(angle);
    out_r = qh::sinf_fast(angle);
}

inline SpatialParams compute_spatial_params(const qh::HeliState& h, const Listener3D& listener) {
    SpatialParams out{};
    const qh::Vec3 to_src{
        static_cast<float>(h.pos.x - listener.pos.x),
        static_cast<float>(h.pos.y - listener.pos.y),
        static_cast<float>(h.pos.z - listener.pos.z),
    };
    const float dist = qh::length(to_src);
    out.dist_m = (dist == dist && dist > 0.0f) ? dist : 0.0f;

    // 1st-person pilot/co-pilot cab sits inside the cockpit -> centered stereo, unity Doppler
    if (h.occupied && h.cab_camera) {
        out.pan = 0.0f;
        out.doppler = 1.0f;
        return out;
    }

    if (out.dist_m > 0.20f) {
        const qh::Vec3 dir = to_src * (1.0f / out.dist_m);
        const qh::Vec3 right{qh::cosf_fast(listener.cam_yaw), 0.0f, qh::sinf_fast(listener.cam_yaw)};
        const float near_blend = qh::smoothstep(0.25f, 2.5f, out.dist_m);
        out.pan = qh::clampf(qh::dot(dir, right) * near_blend * 0.90f, -0.90f, 0.90f);

        // Subtle bounded Doppler pitch shift for flybys (c = 343 m/s, 0.75x perceptual softening)
        const qh::Vec3 rel_vel = h.vel - listener.vel;
        const float v_approach = -qh::dot(rel_vel, dir);
        const float denom = qh::clampf(343.0f - v_approach * 0.75f, 240.0f, 460.0f);
        out.doppler = qh::clampf(343.0f / denom, 0.86f, 1.16f);
    } else {
        out.pan = 0.0f;
        out.doppler = 1.0f;
    }
    return out;
}

struct AuxHeliVoice {
    LoopVoice thump_ext, thump_cab;
    LoopVoice slap_ext, slap_cab;
    LoopVoice turb_ext, turb_cab;
    LoopVoice tail_ext;
    OneShotVoice start_shot, stop_shot, touch_shot;
    MetallicCrunchVoice strike_crunch;
    uint32_t source_id = 0u;
    bool active = false;
    float last_shot_atten = 1.0f;
    float target_pan_l = 0.70710678f;
    float target_pan_r = 0.70710678f;
    float cur_pan_l = 0.70710678f;
    float cur_pan_r = 0.70710678f;
    float smooth_doppler = 1.0f;

    void silence() {
        thump_ext.hard_silence(); thump_cab.hard_silence();
        slap_ext.hard_silence();  slap_cab.hard_silence();
        turb_ext.hard_silence();  turb_cab.hard_silence();
        tail_ext.hard_silence();
        start_shot.hard_stop();
        stop_shot.hard_stop();
        touch_shot.hard_stop();
        strike_crunch.hard_stop();
        active = false;
    }

    bool has_sound() const {
        if (!active) return false;
        return thump_ext.is_audible() || thump_cab.is_audible()
            || slap_ext.is_audible() || slap_cab.is_audible()
            || turb_ext.is_audible() || turb_cab.is_audible()
            || tail_ext.is_audible()
            || start_shot.is_playing() || stop_shot.is_playing() || touch_shot.is_playing()
            || strike_crunch.is_playing();
    }
};

struct PoolAudioSource {
    const qh::HeliState* heli = nullptr;
    uint32_t source_id = 0u;
};

struct HeliAudioMixer {
    // Stereo mix trim calibrated so centered equal-power panning (0.48 * 0.7071 = 0.3394)
    // matches Dirt Town's stock heavy equipment mix (-29..-36 dBFS @ 70% Settings::volume).
    static constexpr float kMixTrim = 0.48f;
    static constexpr float kDefaultMasterVolume = 0.70f;
    static constexpr uint32_t kMaxSources = 4u;

    // Channel 0 (primary / local occupied helicopter) — clip bank source of truth
    LoopVoice thump_ext, thump_cab;
    LoopVoice slap_ext, slap_cab;
    LoopVoice turb_ext, turb_cab;
    LoopVoice tail_ext;
    OneShotVoice start_shot, stop_shot, touch_shot;
    LowRpmHornVoice low_rpm_horn;
    MetallicCrunchVoice strike_crunch;
    CockpitClickVoice cockpit_click;

    // Auxiliary distance-prioritized channels for simultaneous multi-helicopter co-op audio
    AuxHeliVoice aux[kMaxSources - 1u]{};

    bool output_muted = false;
    bool primary_active = false;
    uint32_t primary_source_id = 0u;
    float target_master_gain = 0.0f;
    float current_master_gain = 0.0f;
    float last_shot_atten = 1.0f;
    float target_pan_l = 0.70710678f;
    float target_pan_r = 0.70710678f;
    float cur_pan_l = 0.70710678f;
    float cur_pan_r = 0.70710678f;
    float smooth_doppler = 1.0f;

    void sync_aux_clips() {
        for (uint32_t i = 0; i < kMaxSources - 1u; ++i) {
            aux[i].thump_ext.clip = thump_ext.clip;
            aux[i].thump_cab.clip = thump_cab.clip;
            aux[i].slap_ext.clip  = slap_ext.clip;
            aux[i].slap_cab.clip  = slap_cab.clip;
            aux[i].turb_ext.clip  = turb_ext.clip;
            aux[i].turb_cab.clip  = turb_cab.clip;
            aux[i].tail_ext.clip  = tail_ext.clip;
            aux[i].start_shot.clip = start_shot.clip;
            aux[i].stop_shot.clip  = stop_shot.clip;
            aux[i].touch_shot.clip = touch_shot.clip;
        }
    }

    void stop_all() {
        thump_ext.hard_silence(); thump_cab.hard_silence();
        slap_ext.hard_silence();  slap_cab.hard_silence();
        turb_ext.hard_silence();  turb_cab.hard_silence();
        tail_ext.hard_silence();
        start_shot.hard_stop();
        stop_shot.hard_stop();
        touch_shot.hard_stop();
        low_rpm_horn.hard_silence();
        strike_crunch.hard_stop();
        cockpit_click.hard_stop();
        primary_active = false;
        primary_source_id = 0u;
        for (uint32_t i = 0; i < kMaxSources - 1u; ++i) {
            aux[i].silence();
            aux[i].source_id = 0u;
        }
        output_muted = true;
        target_master_gain = 0.0f;
        current_master_gain = 0.0f;
        cur_pan_l = target_pan_l = 0.70710678f;
        cur_pan_r = target_pan_r = 0.70710678f;
        smooth_doppler = 1.0f;
    }

    static bool is_low_rpm_horn_active(const qh::HeliState& h) {
        return h.spawned && h.occupied && !h.crashed && !h.grounded
            && (h.rotor_nr < 0.86f || h.fuel_exhausted || (!h.turbine_running && h.rotor_nr < 0.92f));
    }

    static bool state_has_sound(const qh::HeliState& h) {
        return h.spawned && (h.turbine_running || h.rotor_nr > 0.005f || h.turbine_n2 > 0.005f
            || h.trig_sound_start || h.trig_sound_stop || h.trig_sound_strike
            || h.trig_sound_switch || h.trig_sound_door || h.trig_sound_wiper
            || h.last_touchdown_speed > 0.5f || is_low_rpm_horn_active(h));
    }

    bool has_active_output(const qh::HeliState& h) const {
        if (output_muted) return false;
        if (target_master_gain <= 0.0001f && current_master_gain <= 0.0001f) return false;
        if (h.spawned && (h.turbine_running || h.rotor_nr > 0.005f || h.turbine_n2 > 0.005f
            || start_shot.active || stop_shot.active || touch_shot.active
            || low_rpm_horn.is_audible() || strike_crunch.is_playing() || cockpit_click.is_playing())) {
            return true;
        }
        for (uint32_t i = 0; i < kMaxSources - 1u; ++i) {
            if (aux[i].has_sound()) return true;
        }
        return false;
    }

    bool has_any_pool_output() const {
        if (output_muted) return false;
        if (target_master_gain <= 0.0001f && current_master_gain <= 0.0001f) return false;
        if (primary_active && (thump_ext.gain > 0.0005f || thump_cab.gain > 0.0005f
            || slap_ext.gain > 0.0005f || slap_cab.gain > 0.0005f
            || turb_ext.gain > 0.0005f || turb_cab.gain > 0.0005f
            || tail_ext.gain > 0.0005f
            || start_shot.active || stop_shot.active || touch_shot.active
            || low_rpm_horn.is_audible() || strike_crunch.is_playing() || cockpit_click.is_playing())) {
            return true;
        }
        for (uint32_t i = 0; i < kMaxSources - 1u; ++i) {
            if (aux[i].has_sound()) return true;
        }
        return false;
    }

    // Single-helicopter update (supports explicit pan & Doppler or defaults to centered 1.0x)
    void update_params(const qh::HeliState& h, float listener_dist_m, bool muted,
                       float master_volume = kDefaultMasterVolume,
                       float pan = 0.0f, float doppler = 1.0f) {
        const float safe_vol = (master_volume == master_volume)
            ? qh::clampf(master_volume, 0.0f, 2.25f)
            : kDefaultMasterVolume;
        const float safe_dist = (listener_dist_m == listener_dist_m && listener_dist_m > 0.0f)
            ? listener_dist_m
            : 0.0f;

        for (uint32_t i = 0; i < kMaxSources - 1u; ++i) aux[i].silence();

        const bool eff_muted = muted || !h.spawned || safe_vol <= 0.0001f;
        output_muted = eff_muted;
        if (!h.spawned) {
            stop_all();
            return;
        }

        const float eff_pan = (h.occupied && h.cab_camera) ? 0.0f : qh::clampf(pan, -1.0f, 1.0f);
        const float eff_doppler = (h.occupied && h.cab_camera) ? 1.0f : qh::clampf(doppler, 0.86f, 1.16f);
        equal_power_pan(eff_pan, target_pan_l, target_pan_r);
        smooth_doppler = qh::lerpf(smooth_doppler, eff_doppler, 0.25f);

        apply_voice_params(h, safe_dist, eff_muted, smooth_doppler,
                           thump_ext, thump_cab, slap_ext, slap_cab, turb_ext, turb_cab, tail_ext,
                           start_shot, stop_shot, touch_shot, strike_crunch, last_shot_atten);
        update_primary_cockpit_cues(h, safe_dist, eff_muted);
        primary_active = !eff_muted;

        if (eff_muted) {
            low_rpm_horn.hard_silence();
            cockpit_click.hard_stop();
            strike_crunch.hard_stop();
            target_master_gain = 0.0f;
            current_master_gain = 0.0f;
            return;
        }
        target_master_gain = safe_vol * kMixTrim;
    }

    // Distance-prioritized multi-helicopter 3D stereo + Doppler pool mixer (up to 4 simultaneous voices).
    void update_pool(const PoolAudioSource* sources, uint32_t count, const Listener3D& listener,
                     bool muted, float master_volume = kDefaultMasterVolume) {
        const float safe_vol = (master_volume == master_volume)
            ? qh::clampf(master_volume, 0.0f, 2.25f)
            : kDefaultMasterVolume;
        const bool eff_muted = muted || !sources || count == 0u || safe_vol <= 0.0001f;
        output_muted = eff_muted;
        if (eff_muted) {
            stop_all();
            return;
        }

        sync_aux_clips();

        // Rank active audible helicopters: occupied helicopter always first, then closest by distance.
        struct Ranked {
            const qh::HeliState* heli;
            uint32_t source_id;
            SpatialParams sp;
            float score;
        };
        Ranked picked[kMaxSources]{};
        uint32_t picked_n = 0u;

        for (uint32_t i = 0; i < count; ++i) {
            const qh::HeliState* h = sources[i].heli;
            if (!h || !h->spawned) continue;
            const SpatialParams sp = compute_spatial_params(*h, listener);
            // Skip silent distant parked helicopters beyond 180m (unless occupied or playing a one-shot)
            if (!h->occupied && !state_has_sound(*h) && sp.dist_m > 180.0f) continue;
            if (!h->occupied && sp.dist_m > 260.0f) continue;

            // Occupied heli always wins priority slot 0; otherwise prioritize by proximity
            const float score = h->occupied ? -1e6f : sp.dist_m;
            if (picked_n < kMaxSources) {
                picked[picked_n++] = {h, sources[i].source_id, sp, score};
            } else {
                uint32_t worst = 0u;
                for (uint32_t j = 1u; j < kMaxSources; ++j) {
                    if (picked[j].score > picked[worst].score) worst = j;
                }
                if (score < picked[worst].score) {
                    picked[worst] = {h, sources[i].source_id, sp, score};
                }
            }
        }

        // Insertion sort small array (<= 4) by priority score ascending
        for (uint32_t i = 1u; i < picked_n; ++i) {
            Ranked key = picked[i];
            uint32_t j = i;
            while (j > 0u && picked[j - 1u].score > key.score) {
                picked[j] = picked[j - 1u];
                --j;
            }
            picked[j] = key;
        }

        if (picked_n == 0u) {
            primary_active = false;
            thump_ext.gain = thump_cab.gain = slap_ext.gain = slap_cab.gain = 0.0f;
            turb_ext.gain = turb_cab.gain = tail_ext.gain = 0.0f;
            low_rpm_horn.gain = 0.0f;
            for (uint32_t i = 0; i < kMaxSources - 1u; ++i) aux[i].silence();
            target_master_gain = 0.0f;
            return;
        }

        target_master_gain = safe_vol * kMixTrim;

        // Channel 0 = top-priority source (occupied or closest)
        {
            const auto& r0 = picked[0];
            if (primary_source_id != r0.source_id) {
                primary_source_id = r0.source_id;
                smooth_doppler = r0.sp.doppler;
                equal_power_pan(r0.sp.pan, cur_pan_l, cur_pan_r);
            }
            equal_power_pan(r0.sp.pan, target_pan_l, target_pan_r);
            smooth_doppler = qh::lerpf(smooth_doppler, r0.sp.doppler, 0.25f);
            apply_voice_params(*r0.heli, r0.sp.dist_m, false, smooth_doppler,
                               thump_ext, thump_cab, slap_ext, slap_cab, turb_ext, turb_cab, tail_ext,
                               start_shot, stop_shot, touch_shot, strike_crunch, last_shot_atten);
            update_primary_cockpit_cues(*r0.heli, r0.sp.dist_m, false);
            primary_active = true;
        }

        // Auxiliary channels 1..3 matched to existing source_id where possible to keep loop phase continuous
        bool aux_used[kMaxSources - 1u]{};
        for (uint32_t pi = 1u; pi < picked_n; ++pi) {
            const auto& rk = picked[pi];
            int32_t chosen = -1;
            for (uint32_t ai = 0; ai < kMaxSources - 1u; ++ai) {
                if (!aux_used[ai] && aux[ai].source_id == rk.source_id && rk.source_id != 0u) {
                    chosen = static_cast<int32_t>(ai);
                    break;
                }
            }
            if (chosen < 0) {
                for (uint32_t ai = 0; ai < kMaxSources - 1u; ++ai) {
                    if (!aux_used[ai]) {
                        chosen = static_cast<int32_t>(ai);
                        break;
                    }
                }
            }
            if (chosen < 0) continue;
            aux_used[chosen] = true;
            auto& ch = aux[chosen];
            if (ch.source_id != rk.source_id) {
                ch.source_id = rk.source_id;
                ch.smooth_doppler = rk.sp.doppler;
                equal_power_pan(rk.sp.pan, ch.cur_pan_l, ch.cur_pan_r);
            }
            equal_power_pan(rk.sp.pan, ch.target_pan_l, ch.target_pan_r);
            ch.smooth_doppler = qh::lerpf(ch.smooth_doppler, rk.sp.doppler, 0.25f);
            apply_voice_params(*rk.heli, rk.sp.dist_m, false, ch.smooth_doppler,
                               ch.thump_ext, ch.thump_cab, ch.slap_ext, ch.slap_cab,
                               ch.turb_ext, ch.turb_cab, ch.tail_ext,
                               ch.start_shot, ch.stop_shot, ch.touch_shot, ch.strike_crunch, ch.last_shot_atten);
            ch.active = true;
        }
        for (uint32_t ai = 0; ai < kMaxSources - 1u; ++ai) {
            if (!aux_used[ai]) {
                aux[ai].silence();
                aux[ai].source_id = 0u;
            }
        }
    }

    // Render 2-channel interleaved stereo 48 kHz PCM16 (writes frames * 2 int16 samples: L, R, L, R...).
    void render_pcm16_stereo(int16_t* out_lr, uint32_t frames) {
        if (!out_lr || frames == 0u) return;
        if (output_muted) {
            for (uint32_t i = 0; i < frames * 2u; ++i) out_lr[i] = 0;
            current_master_gain = 0.0f;
            return;
        }
        for (uint32_t i = 0; i < frames; ++i) {
            float l = 0.0f, r = 0.0f;
            step_stereo_sample(l, r);
            out_lr[i * 2u + 0u] = static_cast<int16_t>(qh::clampf(l, -0.98f, 0.98f) * 32767.0f);
            out_lr[i * 2u + 1u] = static_cast<int16_t>(qh::clampf(r, -0.98f, 0.98f) * 32767.0f);
        }
    }

    // Legacy mono helper (safe downmix of stereo sum into `frames` int16 samples).
    void render_pcm16(int16_t* out, uint32_t frames) {
        if (!out || frames == 0u) return;
        if (output_muted) {
            for (uint32_t i = 0; i < frames; ++i) out[i] = 0;
            current_master_gain = 0.0f;
            return;
        }
        for (uint32_t i = 0; i < frames; ++i) {
            float l = 0.0f, r = 0.0f;
            step_stereo_sample(l, r);
            const float mono = (l + r) * 0.5f;
            out[i] = static_cast<int16_t>(qh::clampf(mono, -0.98f, 0.98f) * 32767.0f);
        }
    }

private:
    void update_primary_cockpit_cues(const qh::HeliState& h, float safe_dist, bool eff_muted) {
        if (eff_muted) {
            low_rpm_horn.hard_silence();
            cockpit_click.hard_stop();
            return;
        }
        if (is_low_rpm_horn_active(h)) {
            low_rpm_horn.gain = h.cab_camera ? 0.16f : 0.065f;
        } else {
            low_rpm_horn.gain = 0.0f;
        }
        const float cab_focus = (h.occupied && h.cab_camera)
            ? 1.0f
            : (h.occupied ? 0.42f : (1.0f / (1.0f + safe_dist * safe_dist * 0.012f)));
        if (h.trig_sound_door && cab_focus > 0.04f) {
            cockpit_click.trigger(ClickCueKind::Door, 0.22f * cab_focus);
        }
        if (h.trig_sound_switch && h.occupied) {
            cockpit_click.trigger(ClickCueKind::Switch, 0.14f * (h.cab_camera ? 1.0f : 0.45f));
        }
        if (h.trig_sound_wiper && h.occupied && h.cab_camera) {
            cockpit_click.trigger(ClickCueKind::Wiper, 0.065f);
        }
    }

    static void apply_voice_params(
        const qh::HeliState& h, float safe_dist, bool eff_muted, float doppler,
        LoopVoice& v_thump_ext, LoopVoice& v_thump_cab,
        LoopVoice& v_slap_ext, LoopVoice& v_slap_cab,
        LoopVoice& v_turb_ext, LoopVoice& v_turb_cab,
        LoopVoice& v_tail_ext,
        OneShotVoice& v_start, OneShotVoice& v_stop, OneShotVoice& v_touch,
        MetallicCrunchVoice& v_crunch,
        float& io_shot_atten)
    {
        float dist_atten = 1.0f;
        if (h.occupied && h.cab_camera) {
            dist_atten = 1.0f;
        } else if (h.occupied) {
            dist_atten = qh::clampf(1.0f / (1.0f + safe_dist * safe_dist * 0.0018f), 0.58f, 0.88f);
        } else {
            dist_atten = 1.0f / (1.0f + safe_dist * safe_dist * 0.0045f);
        }

        const float cab = (h.occupied && h.cab_camera) ? 1.0f : 0.0f;
        const float door_open = qh::clampf(h.door_frac, 0.0f, 1.0f);
        const float cab_atten = 0.54f + 0.08f * door_open;
        const float ext = (1.0f - cab) + cab * (0.40f * door_open);
        io_shot_atten = dist_atten * ((cab > 0.5f) ? (cab_atten + 0.18f * door_open) : 1.0f);

        if (h.trig_sound_start && !eff_muted) v_start.trigger(0.38f, doppler);
        if (h.trig_sound_stop && !eff_muted) v_stop.trigger(0.34f, doppler);
        if (h.trig_sound_strike && !eff_muted) {
            v_touch.trigger(qh::clampf(0.32f + h.last_strike_intensity * 0.48f, 0.32f, 0.80f),
                            qh::clampf(1.16f * doppler, 0.85f, 1.45f));
            v_crunch.trigger(qh::clampf(0.38f + h.last_strike_intensity * 0.62f, 0.38f, 1.0f), doppler);
        } else if (h.last_touchdown_speed > 0.5f && !eff_muted) {
            v_touch.trigger(qh::clampf(h.last_touchdown_speed * 0.11f, 0.14f, 0.48f), doppler);
        }

        if (eff_muted) {
            v_thump_ext.gain = v_thump_cab.gain = v_slap_ext.gain = v_slap_cab.gain = 0.0f;
            v_turb_ext.gain = v_turb_cab.gain = v_tail_ext.gain = 0.0f;
            return;
        }

        const float nr = qh::clampf(h.rotor_nr, 0.0f, 1.15f);
        const float n2 = qh::clampf(h.turbine_n2, 0.0f, 1.05f);
        const float coll = qh::clampf(h.collective, 0.0f, 1.0f);
        const float slap = qh::clampf(h.blade_slap, 0.0f, 1.0f);
        const float torque = qh::clampf(h.torque_pct * 0.01f, 0.0f, 1.25f);
        const float rotor_env = qh::smoothstep(0.03f, 0.35f, nr);
        const float rotor_pitch_cab = qh::clampf(0.28f + 0.72f * nr, 0.25f, 1.25f);
        const float rotor_pitch_ext = qh::clampf(rotor_pitch_cab * doppler, 0.22f, 1.50f);
        const float turb_env = qh::smoothstep(0.06f, 0.45f, n2);
        const float turb_pitch_cab = qh::clampf(0.55f + 0.48f * n2, 0.50f, 1.18f);
        const float turb_pitch_ext = qh::clampf(turb_pitch_cab * doppler, 0.44f, 1.42f);

        const float thump_lvl = rotor_env * (0.30f + 0.16f * coll) * dist_atten;
        const float slap_lvl  = rotor_env * (0.06f + 0.30f * slap + 0.10f * coll) * dist_atten;
        const float turb_lvl  = turb_env  * (0.14f + 0.07f * torque) * dist_atten;
        const float tail_lvl  = rotor_env * (0.10f + 0.10f * qh::absf(h.pedal_cmd)) * dist_atten * ext;

        v_thump_ext.gain = thump_lvl * ext;                   v_thump_ext.pitch = rotor_pitch_ext;
        v_thump_cab.gain = thump_lvl * cab * cab_atten;       v_thump_cab.pitch = rotor_pitch_cab;
        v_slap_ext.gain  = slap_lvl  * ext;                   v_slap_ext.pitch  = rotor_pitch_ext;
        v_slap_cab.gain  = slap_lvl  * cab * (cab_atten * 0.88f); v_slap_cab.pitch = rotor_pitch_cab;
        v_turb_ext.gain  = turb_lvl  * ext;                   v_turb_ext.pitch  = turb_pitch_ext;
        v_turb_cab.gain  = turb_lvl  * cab * (cab_atten * 0.95f); v_turb_cab.pitch = turb_pitch_cab;
        v_tail_ext.gain  = tail_lvl;
        v_tail_ext.pitch = qh::clampf((0.35f + 0.65f * nr) * doppler, 0.28f, 1.48f);
    }

    void step_stereo_sample(float& out_l, float& out_r) {
        // Smooth master gain & stereo pan transitions (~5 ms @ 48 kHz) to eliminate clicks/zipper noise.
        current_master_gain += (target_master_gain - current_master_gain) * 0.004f;
        cur_pan_l += (target_pan_l - cur_pan_l) * 0.004f;
        cur_pan_r += (target_pan_r - cur_pan_r) * 0.004f;

        float sum_l = 0.0f;
        float sum_r = 0.0f;

        if (primary_active || start_shot.is_playing() || stop_shot.is_playing() || touch_shot.is_playing()
            || low_rpm_horn.is_audible() || strike_crunch.is_playing() || cockpit_click.is_playing()) {
            float loops = 0.0f;
            loops += thump_ext.sample_step();
            loops += thump_cab.sample_step();
            loops += slap_ext.sample_step();
            loops += slap_cab.sample_step();
            loops += turb_ext.sample_step();
            loops += turb_cab.sample_step();
            loops += tail_ext.sample_step();
            float shots = 0.0f;
            shots += start_shot.sample_step();
            shots += stop_shot.sample_step();
            shots += touch_shot.sample_step();
            shots += strike_crunch.sample_step();
            const float ch0 = loops + shots * last_shot_atten;
            sum_l += ch0 * cur_pan_l;
            sum_r += ch0 * cur_pan_r;
            // Centered cockpit warning horn & tactile switch/door/wiper cues
            const float cab_cues = (low_rpm_horn.sample_step() + cockpit_click.sample_step()) * 0.70710678f;
            sum_l += cab_cues;
            sum_r += cab_cues;
        }

        for (uint32_t k = 0; k < kMaxSources - 1u; ++k) {
            auto& c = aux[k];
            if (!c.active && !c.start_shot.is_playing() && !c.stop_shot.is_playing()
                && !c.touch_shot.is_playing() && !c.strike_crunch.is_playing()) continue;
            c.cur_pan_l += (c.target_pan_l - c.cur_pan_l) * 0.004f;
            c.cur_pan_r += (c.target_pan_r - c.cur_pan_r) * 0.004f;
            float loops = 0.0f;
            loops += c.thump_ext.sample_step();
            loops += c.thump_cab.sample_step();
            loops += c.slap_ext.sample_step();
            loops += c.slap_cab.sample_step();
            loops += c.turb_ext.sample_step();
            loops += c.turb_cab.sample_step();
            loops += c.tail_ext.sample_step();
            float shots = 0.0f;
            shots += c.start_shot.sample_step();
            shots += c.stop_shot.sample_step();
            shots += c.touch_shot.sample_step();
            shots += c.strike_crunch.sample_step();
            const float ck = loops + shots * c.last_shot_atten;
            sum_l += ck * c.cur_pan_l;
            sum_r += ck * c.cur_pan_r;
        }

        float mix_l = sum_l * current_master_gain;
        float mix_r = sum_r * current_master_gain;
        // Soft tanh-like safety limiter per channel to guarantee zero harsh clipping
        out_l = mix_l / (1.0f + qh::absf(mix_l) * 0.35f);
        out_r = mix_r / (1.0f + qh::absf(mix_r) * 0.35f);
    }
};

} // namespace qh_audio
