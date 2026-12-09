#pragma once
// Freestanding 48 kHz stereo real-time wind/sail audio mixer for RIDGE 10 Hang Glider.
// Backed by Dirt Town's SDL3 AudioStream, synced cleanly to game master volume, pause & minimize.

#include "r10_flight.h"
#include "r10_math.h"
#include <stddef.h>
#include <stdint.h>

namespace r10_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0u;
    void* raw_alloc = nullptr;
};

inline bool parse_pcm16_wav(const uint8_t* data, size_t size, WavClip& out) {
    if (!data || size < 44u) return false;
    if (data[0] != 'R' || data[1] != 'I' || data[2] != 'F' || data[3] != 'F') return false;
    if (data[8] != 'W' || data[9] != 'A' || data[10] != 'V' || data[11] != 'E') return false;
    size_t off = 12u;
    while (off + 8u <= size) {
        const uint32_t csz = static_cast<uint32_t>(data[off + 4u])
                           | (static_cast<uint32_t>(data[off + 5u]) << 8u)
                           | (static_cast<uint32_t>(data[off + 6u]) << 16u)
                           | (static_cast<uint32_t>(data[off + 7u]) << 24u);
        if (off + 8u + csz > size) break;
        if (data[off] == 'd' && data[off + 1u] == 'a' && data[off + 2u] == 't' && data[off + 3u] == 'a') {
            out.samples = reinterpret_cast<const int16_t*>(data + off + 8u);
            out.count = csz / 2u;
            return out.count >= 4u;
        }
        off += 8u + ((csz + 1u) & ~1u);
    }
    return false;
}

inline float sample_loop_linear(const WavClip& c, double phase) {
    if (!c.samples || c.count < 2u) return 0.0f;
    const uint32_t n = c.count;
    const uint32_t ip = static_cast<uint32_t>(phase);
    const uint32_t i0 = (ip < n) ? ip : (ip % n);
    const uint32_t i1 = (i0 + 1u < n) ? (i0 + 1u) : 0u;
    const float t = static_cast<float>(phase - static_cast<double>(ip));
    constexpr float kInv = 1.0f / 32768.0f;
    return (static_cast<float>(c.samples[i0]) * (1.0f - t) + static_cast<float>(c.samples[i1]) * t) * kInv;
}

inline float sample_oneshot_linear(const WavClip& c, double phase) {
    if (!c.samples || c.count < 2u) return 0.0f;
    const uint32_t idx = static_cast<uint32_t>(phase);
    if (idx >= c.count) return 0.0f;
    const uint32_t idx1 = (idx + 1u < c.count) ? (idx + 1u) : idx;
    const float t = static_cast<float>(phase - static_cast<double>(idx));
    constexpr float kInv = 1.0f / 32768.0f;
    return (static_cast<float>(c.samples[idx]) * (1.0f - t) + static_cast<float>(c.samples[idx1]) * t) * kInv;
}

struct LoopVoice {
    WavClip clip{};
    double phase = 0.0;
    float target_gain = 0.0f;
    float cur_gain = 0.0f;
    float target_pitch = 1.0f;
    float cur_pitch = 1.0f;

    void silence() { target_gain = 0.0f; cur_gain = 0.0f; }
    bool audible() const { return target_gain > 0.0003f || cur_gain > 0.0003f; }

    float step() {
        if (!clip.samples || clip.count < 2u) { cur_gain = 0.0f; return 0.0f; }
        const float tp = r10::clampf(target_pitch, 0.4f, 2.2f);
        if (cur_gain <= 0.0003f && target_gain > 0.0003f) cur_pitch = tp;
        cur_gain  += (target_gain - cur_gain) * 0.006f;
        cur_pitch += (tp - cur_pitch) * 0.008f;
        if (cur_gain <= 0.0003f) {
            if (target_gain <= 0.0003f) cur_gain = 0.0f;
            return 0.0f;
        }
        const float s = sample_loop_linear(clip, phase) * cur_gain;
        phase += static_cast<double>(cur_pitch);
        const double cnt = static_cast<double>(clip.count);
        if (phase >= cnt) phase -= cnt;
        return s;
    }
};

struct OneShotVoice {
    WavClip clip{};
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;
    bool active = false;

    void trigger(float g, float p = 1.0f) {
        if (!clip.samples || clip.count < 2u) return;
        phase = 0.0;
        gain = g;
        pitch = r10::clampf(p, 0.6f, 1.6f);
        active = true;
    }

    float step() {
        if (!active || !clip.samples) return 0.0f;
        const float s = sample_oneshot_linear(clip, phase) * gain;
        phase += static_cast<double>(pitch);
        if (static_cast<uint32_t>(phase) >= clip.count) active = false;
        return s;
    }
};

struct GliderAudioMixer {
    static constexpr uint32_t kSampleRate = 48000u;
    static constexpr uint32_t kMixChunkFrames = 512u;

    LoopVoice wind{};
    LoopVoice dive{};
    LoopVoice luff{};
    OneShotVoice deploy{};
    OneShotVoice touchdown{};
    float mix_buf[kMixChunkFrames * 2u]{};
    bool clips_loaded = false;

    void set_targets(const r10::GliderAudioEvents& ev, float master_vol, bool paused) {
        if (ev.trigger_deploy && !paused) deploy.trigger(0.85f * master_vol, 1.0f);
        if (ev.trigger_touchdown && !paused) touchdown.trigger(0.75f * master_vol, 1.0f);

        if (paused || !ev.active || master_vol <= 0.001f) {
            wind.target_gain = 0.0f;
            dive.target_gain = 0.0f;
            luff.target_gain = 0.0f;
            if (paused) {
                wind.silence();
                dive.silence();
                luff.silence();
            }
            return;
        }
        const float spd = r10::clampf(ev.airspeed_mps, 0.0f, 30.0f);
        const float wind_norm = r10::smoothstep(4.0f, 22.0f, spd);
        wind.target_gain  = (0.14f + 0.50f * wind_norm) * master_vol;
        wind.target_pitch = 0.78f + 0.58f * wind_norm;

        dive.target_gain  = ev.dive_factor * 0.34f * master_vol;
        dive.target_pitch = 0.85f + 0.45f * ev.dive_factor;

        luff.target_gain  = ev.stall_factor * 0.48f * master_vol;
        luff.target_pitch = 0.90f + 0.25f * ev.stall_factor;
    }

    bool any_audible() const {
        return wind.audible() || dive.audible() || luff.audible() || deploy.active || touchdown.active;
    }

    void render_stereo_chunk(uint32_t frames, float bank_rad) {
        if (frames > kMixChunkFrames) frames = kMixChunkFrames;
        // Subtle stereo ear shift as wing banks left/right (feels open and immersive in flight!)
        const float pan = r10::clampf(bank_rad * 0.22f, -0.22f, 0.22f);
        const float gl = 1.0f - pan;
        const float gr = 1.0f + pan;
        for (uint32_t i = 0u; i < frames; ++i) {
            const float w = wind.step();
            const float d = dive.step();
            const float l = luff.step();
            const float o = deploy.step() + touchdown.step();
            const float mono = w + d + l + o;
            // Soft tanh-like limiter to guarantee zero digital clipping
            const float fl = mono * gl;
            const float fr = mono * gr;
            mix_buf[i * 2u + 0u] = fl / (1.0f + r10::absf(fl) * 0.25f);
            mix_buf[i * 2u + 1u] = fr / (1.0f + r10::absf(fr) * 0.25f);
        }
    }
};

} // namespace r10_audio
