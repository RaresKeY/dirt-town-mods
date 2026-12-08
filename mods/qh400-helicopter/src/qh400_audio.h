#pragma once
// Freestanding real-time 48 kHz helicopter audio mixer backed by Dirt Town's SDL3 AudioStream.
// Loads the 10 mono 48 kHz PCM16 QH-400 WAV assets from <mod_dir>/audio/ and mixes
// turbine start/stop, rotor thump, collective BVI blade slap, tail rotor buzz, and skid touchdown.

#include "qh400_math.h"
#include "qh400_sim.h"
#include <stdint.h>

namespace qh_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0;
};

struct LoopVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;

    float sample_step() {
        if (!clip.samples || clip.count < 2 || gain <= 0.0005f) return 0.0f;
        uint32_t i0 = static_cast<uint32_t>(phase) % clip.count;
        uint32_t i1 = (i0 + 1u) % clip.count;
        float frac = static_cast<float>(phase - static_cast<double>(static_cast<uint32_t>(phase)));
        float s0 = static_cast<float>(clip.samples[i0]) * (1.0f / 32768.0f);
        float s1 = static_cast<float>(clip.samples[i1]) * (1.0f / 32768.0f);
        phase += static_cast<double>(qh::clampf(pitch, 0.2f, 2.5f));
        if (phase >= static_cast<double>(clip.count))
            phase -= static_cast<double>(clip.count);
        return (s0 + (s1 - s0) * frac) * gain;
    }
};

struct OneShotVoice {
    WavClip clip;
    double phase = 0.0;
    float gain = 0.0f;
    bool active = false;

    void trigger(float g) {
        if (!clip.samples || clip.count < 2) return;
        phase = 0.0;
        gain = g;
        active = true;
    }

    float sample_step() {
        if (!active || !clip.samples) return 0.0f;
        uint32_t idx = static_cast<uint32_t>(phase);
        if (idx >= clip.count) {
            active = false;
            return 0.0f;
        }
        phase += 1.0;
        return static_cast<float>(clip.samples[idx]) * (1.0f / 32768.0f) * gain;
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

struct HeliAudioMixer {
    LoopVoice thump_ext, thump_cab;
    LoopVoice slap_ext, slap_cab;
    LoopVoice turb_ext, turb_cab;
    LoopVoice tail_ext;
    OneShotVoice start_shot, stop_shot, touch_shot;
    bool output_muted = false;

    void stop_all() {
        thump_ext.gain = thump_cab.gain = slap_ext.gain = slap_cab.gain = 0.0f;
        turb_ext.gain = turb_cab.gain = tail_ext.gain = 0.0f;
        start_shot.active = false;
        stop_shot.active = false;
        touch_shot.active = false;
        output_muted = true;
    }

    bool has_active_output(const qh::HeliState& h) const {
        if (output_muted || !h.spawned) return false;
        return h.turbine_running || h.rotor_nr > 0.005f || h.turbine_n2 > 0.005f
            || start_shot.active || stop_shot.active || touch_shot.active;
    }

    void update_params(const qh::HeliState& h, float listener_dist_m, bool muted) {
        output_muted = muted || !h.spawned;
        if (!h.spawned) {
            stop_all();
            return;
        }
        if (h.trig_sound_start && !muted) start_shot.trigger(0.45f);
        if (h.trig_sound_stop && !muted) stop_shot.trigger(0.42f);
        if (h.last_touchdown_speed > 0.5f && !muted) {
            touch_shot.trigger(qh::clampf(h.last_touchdown_speed * 0.14f, 0.18f, 0.65f));
        }

        if (muted) {
            thump_ext.gain = thump_cab.gain = slap_ext.gain = slap_cab.gain = 0.0f;
            turb_ext.gain = turb_cab.gain = tail_ext.gain = 0.0f;
            return;
        }

        float dist_atten = h.occupied ? 1.0f : (1.0f / (1.0f + listener_dist_m * listener_dist_m * 0.0022f));
        float cab = (h.occupied && h.cab_camera) ? 1.0f : 0.0f;
        float ext = 1.0f - cab;

        float nr = qh::clampf(h.rotor_nr, 0.0f, 1.15f);
        float n2 = qh::clampf(h.turbine_n2, 0.0f, 1.05f);
        float rotor_env = qh::smoothstep(0.03f, 0.35f, nr);
        float rotor_pitch = qh::clampf(0.28f + 0.72f * nr, 0.25f, 1.25f);
        float turb_env = qh::smoothstep(0.06f, 0.45f, n2);
        float turb_pitch = qh::clampf(0.55f + 0.48f * n2, 0.50f, 1.18f);

        float thump_lvl = rotor_env * (0.34f + 0.16f * h.collective) * dist_atten;
        float slap_lvl = rotor_env * (0.08f + 0.36f * h.blade_slap + 0.12f * h.collective) * dist_atten;
        float turb_lvl = turb_env * (0.18f + 0.08f * (h.torque_pct * 0.01f)) * dist_atten;
        float tail_lvl = rotor_env * (0.14f + 0.14f * qh::absf(h.pedal_cmd)) * dist_atten * ext;

        thump_ext.gain = thump_lvl * ext; thump_ext.pitch = rotor_pitch;
        thump_cab.gain = thump_lvl * cab * 0.82f; thump_cab.pitch = rotor_pitch;
        slap_ext.gain = slap_lvl * ext; slap_ext.pitch = rotor_pitch;
        slap_cab.gain = slap_lvl * cab * 0.75f; slap_cab.pitch = rotor_pitch;
        turb_ext.gain = turb_lvl * ext; turb_ext.pitch = turb_pitch;
        turb_cab.gain = turb_lvl * cab * 0.85f; turb_cab.pitch = turb_pitch;
        tail_ext.gain = tail_lvl; tail_ext.pitch = qh::clampf(0.35f + 0.65f * nr, 0.30f, 1.25f);
    }

    void render_pcm16(int16_t* out, uint32_t frames) {
        if (output_muted) {
            for (uint32_t i = 0; i < frames; ++i) out[i] = 0;
            return;
        }
        for (uint32_t i = 0; i < frames; ++i) {
            float mix = 0.0f;
            mix += thump_ext.sample_step();
            mix += thump_cab.sample_step();
            mix += slap_ext.sample_step();
            mix += slap_cab.sample_step();
            mix += turb_ext.sample_step();
            mix += turb_cab.sample_step();
            mix += tail_ext.sample_step();
            mix += start_shot.sample_step();
            mix += stop_shot.sample_step();
            mix += touch_shot.sample_step();
            // Soft tanh-like limiter to guarantee zero harsh clipping!
            mix = mix / (1.0f + qh::absf(mix) * 0.35f);
            int32_t s = static_cast<int32_t>(qh::clampf(mix, -0.98f, 0.98f) * 32767.0f);
            out[i] = static_cast<int16_t>(s);
        }
    }
};

} // namespace qh_audio
