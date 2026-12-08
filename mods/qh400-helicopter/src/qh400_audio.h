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
    // Internal mix trim calibrated to Dirt Town's stock heavy equipment (audio.toml engine*vehicle
    // gain), accounting for mono-to-stereo upmix (+3 dB) before applying live Settings::volume.
    static constexpr float kMixTrim = 0.34f;
    static constexpr float kDefaultMasterVolume = 0.70f;

    LoopVoice thump_ext, thump_cab;
    LoopVoice slap_ext, slap_cab;
    LoopVoice turb_ext, turb_cab;
    LoopVoice tail_ext;
    OneShotVoice start_shot, stop_shot, touch_shot;
    bool output_muted = false;
    float target_master_gain = 0.0f;
    float current_master_gain = 0.0f;
    float last_shot_atten = 1.0f;

    void stop_all() {
        thump_ext.gain = thump_cab.gain = slap_ext.gain = slap_cab.gain = 0.0f;
        turb_ext.gain = turb_cab.gain = tail_ext.gain = 0.0f;
        start_shot.active = false;
        stop_shot.active = false;
        touch_shot.active = false;
        output_muted = true;
        target_master_gain = 0.0f;
        current_master_gain = 0.0f;
    }

    bool has_active_output(const qh::HeliState& h) const {
        if (output_muted || !h.spawned) return false;
        if (target_master_gain <= 0.0001f && current_master_gain <= 0.0001f) return false;
        return h.turbine_running || h.rotor_nr > 0.005f || h.turbine_n2 > 0.005f
            || start_shot.active || stop_shot.active || touch_shot.active;
    }

    void update_params(const qh::HeliState& h, float listener_dist_m, bool muted,
                       float master_volume = kDefaultMasterVolume) {
        const float safe_vol = (master_volume == master_volume)
            ? qh::clampf(master_volume, 0.0f, 2.25f)
            : kDefaultMasterVolume;
        const float safe_dist = (listener_dist_m == listener_dist_m && listener_dist_m > 0.0f)
            ? listener_dist_m
            : 0.0f;

        const bool eff_muted = muted || !h.spawned || safe_vol <= 0.0001f;
        output_muted = eff_muted;
        if (!h.spawned) {
            stop_all();
            return;
        }

        // Real distance rolloff for both chase camera and on-foot listening; pilot cab sits inside
        // the insulated cockpit and opens up smoothly as crew doors swing open.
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
        last_shot_atten = dist_atten * ((cab > 0.5f) ? (cab_atten + 0.18f * door_open) : 1.0f);

        if (h.trig_sound_start && !eff_muted) start_shot.trigger(0.38f);
        if (h.trig_sound_stop && !eff_muted) stop_shot.trigger(0.34f);
        if (h.last_touchdown_speed > 0.5f && !eff_muted) {
            touch_shot.trigger(qh::clampf(h.last_touchdown_speed * 0.11f, 0.14f, 0.48f));
        }

        if (eff_muted) {
            thump_ext.gain = thump_cab.gain = slap_ext.gain = slap_cab.gain = 0.0f;
            turb_ext.gain = turb_cab.gain = tail_ext.gain = 0.0f;
            target_master_gain = 0.0f;
            current_master_gain = 0.0f;
            return;
        }

        target_master_gain = safe_vol * kMixTrim;

        const float nr = qh::clampf(h.rotor_nr, 0.0f, 1.15f);
        const float n2 = qh::clampf(h.turbine_n2, 0.0f, 1.05f);
        const float coll = qh::clampf(h.collective, 0.0f, 1.0f);
        const float slap = qh::clampf(h.blade_slap, 0.0f, 1.0f);
        const float torque = qh::clampf(h.torque_pct * 0.01f, 0.0f, 1.25f);
        const float rotor_env = qh::smoothstep(0.03f, 0.35f, nr);
        const float rotor_pitch = qh::clampf(0.28f + 0.72f * nr, 0.25f, 1.25f);
        const float turb_env = qh::smoothstep(0.06f, 0.45f, n2);
        const float turb_pitch = qh::clampf(0.55f + 0.48f * n2, 0.50f, 1.18f);

        const float thump_lvl = rotor_env * (0.30f + 0.16f * coll) * dist_atten;
        const float slap_lvl = rotor_env * (0.06f + 0.30f * slap + 0.10f * coll) * dist_atten;
        const float turb_lvl = turb_env * (0.14f + 0.07f * torque) * dist_atten;
        const float tail_lvl = rotor_env * (0.10f + 0.10f * qh::absf(h.pedal_cmd)) * dist_atten * ext;

        thump_ext.gain = thump_lvl * ext; thump_ext.pitch = rotor_pitch;
        thump_cab.gain = thump_lvl * cab * cab_atten; thump_cab.pitch = rotor_pitch;
        slap_ext.gain = slap_lvl * ext; slap_ext.pitch = rotor_pitch;
        slap_cab.gain = slap_lvl * cab * (cab_atten * 0.88f); slap_cab.pitch = rotor_pitch;
        turb_ext.gain = turb_lvl * ext; turb_ext.pitch = turb_pitch;
        turb_cab.gain = turb_lvl * cab * (cab_atten * 0.95f); turb_cab.pitch = turb_pitch;
        tail_ext.gain = tail_lvl; tail_ext.pitch = qh::clampf(0.35f + 0.65f * nr, 0.30f, 1.25f);
    }

    void render_pcm16(int16_t* out, uint32_t frames) {
        if (output_muted) {
            for (uint32_t i = 0; i < frames; ++i) out[i] = 0;
            current_master_gain = 0.0f;
            return;
        }
        for (uint32_t i = 0; i < frames; ++i) {
            // Smooth master gain transitions (~5 ms @ 48 kHz) to avoid clicks on volume/camera changes.
            current_master_gain += (target_master_gain - current_master_gain) * 0.004f;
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
            float mix = (loops + shots * last_shot_atten) * current_master_gain;
            // Soft tanh-like safety limiter to guarantee zero harsh clipping.
            mix = mix / (1.0f + qh::absf(mix) * 0.35f);
            int32_t s = static_cast<int32_t>(qh::clampf(mix, -0.98f, 0.98f) * 32767.0f);
            out[i] = static_cast<int16_t>(s);
        }
    }
};

} // namespace qh_audio
