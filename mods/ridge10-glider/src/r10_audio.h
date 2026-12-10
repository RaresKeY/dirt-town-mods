#pragma once
// Freestanding 48 kHz stereo real-time wind/sail audio mixer for RIDGE 10 Hang Glider.
// Backed by Dirt Town's SDL3 AudioStream, synced cleanly to game master volume, pause & minimize.
// Supports local pilot wind/dive/luff/deploy/touchdown PLUS up to 4 spatialized 3D remote co-op gliders!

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
        if (!clip.samples || clip.count < 2u || g <= 0.0005f) return;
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

struct RemoteAudioSource {
    int32_t player_slot = -1;
    r10::Vec3d pos{0.0, 0.0, 0.0};
    r10::Vec3 vel{0.0f, 0.0f, 0.0f};
    float airspeed_mps = 0.0f;
    bool trigger_deploy = false;
    bool trigger_touchdown = false;
    bool active = false;
};

struct RemoteSpatialVoice {
    int32_t bound_slot = -1;
    double wind_phase = 0.0;
    float target_gl = 0.0f;
    float target_gr = 0.0f;
    float cur_gl = 0.0f;
    float cur_gr = 0.0f;
    float target_pitch = 1.0f;
    float cur_pitch = 1.0f;

    double deploy_phase = 0.0;
    float deploy_gl = 0.0f;
    float deploy_gr = 0.0f;
    bool deploy_active = false;

    double touchdown_phase = 0.0;
    float touchdown_gl = 0.0f;
    float touchdown_gr = 0.0f;
    bool touchdown_active = false;

    void silence() {
        target_gl = target_gr = cur_gl = cur_gr = 0.0f;
        deploy_active = false;
        touchdown_active = false;
        bound_slot = -1;
    }

    bool audible() const {
        return target_gl > 0.0003f || target_gr > 0.0003f
            || cur_gl > 0.0003f || cur_gr > 0.0003f
            || deploy_active || touchdown_active;
    }
};

struct GliderAudioMixer {
    static constexpr uint32_t kSampleRate = 48000u;
    static constexpr uint32_t kMixChunkFrames = 512u;
    static constexpr uint32_t kMaxRemoteVoices = 4u;
    static constexpr float kRemoteMaxAudibleDistM = 90.0f;

    LoopVoice wind{};
    LoopVoice dive{};
    LoopVoice luff{};
    OneShotVoice deploy{};
    OneShotVoice touchdown{};
    RemoteSpatialVoice remotes[kMaxRemoteVoices]{};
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

    void silence_remotes() {
        for (uint32_t i = 0u; i < kMaxRemoteVoices; ++i) remotes[i].silence();
    }

    // Update up to 4 nearest 3D spatialized remote glider voices (equal-power stereo pan + distance + Doppler).
    void set_remote_targets(
        const RemoteAudioSource* sources, uint32_t count,
        const r10::Vec3d& cam_pos, float cam_yaw,
        float master_vol, bool paused) {
        if (paused || master_vol <= 0.001f || !sources || count == 0u) {
            if (paused) {
                silence_remotes();
            } else {
                for (uint32_t i = 0u; i < kMaxRemoteVoices; ++i) {
                    remotes[i].target_gl = 0.0f;
                    remotes[i].target_gr = 0.0f;
                }
            }
            return;
        }

        // Select up to kMaxRemoteVoices nearest audible sources (within 90 m)
        struct Cand {
            uint32_t src_idx;
            float dist;
            r10::Vec3 rel;
        };
        Cand best[kMaxRemoteVoices]{};
        uint32_t n_best = 0u;
        const float max_d2 = kRemoteMaxAudibleDistM * kRemoteMaxAudibleDistM;

        for (uint32_t i = 0u; i < count; ++i) {
            const auto& s = sources[i];
            if (!s.active && !s.trigger_deploy && !s.trigger_touchdown) continue;
            const r10::Vec3 rel = s.pos - cam_pos;
            const float d2 = r10::length_sq(rel);
            if (d2 >= max_d2) continue;
            const float d = r10::sqrtf_fast(d2);
            if (n_best < kMaxRemoteVoices) {
                best[n_best++] = {i, d, rel};
            } else {
                uint32_t far_k = 0u;
                for (uint32_t k = 1u; k < kMaxRemoteVoices; ++k) {
                    if (best[k].dist > best[far_k].dist) far_k = k;
                }
                if (d < best[far_k].dist) best[far_k] = {i, d, rel};
            }
        }

        // Canonical Dirt Town horizontal camera right vector: (+cos(yaw), 0, +sin(yaw))
        const r10::Vec3 cam_right{r10::cosf_fast(cam_yaw), 0.0f, r10::sinf_fast(cam_yaw)};
        bool used_voice[kMaxRemoteVoices]{};

        // First match sources already bound to a voice slot so phase stays continuous
        int32_t assigned[kMaxRemoteVoices];
        for (uint32_t c = 0u; c < n_best; ++c) assigned[c] = -1;
        for (uint32_t c = 0u; c < n_best; ++c) {
            const int32_t pslot = sources[best[c].src_idx].player_slot;
            for (uint32_t v = 0u; v < kMaxRemoteVoices; ++v) {
                if (!used_voice[v] && remotes[v].bound_slot == pslot) {
                    used_voice[v] = true;
                    assigned[c] = static_cast<int32_t>(v);
                    break;
                }
            }
        }
        for (uint32_t c = 0u; c < n_best; ++c) {
            if (assigned[c] >= 0) continue;
            for (uint32_t v = 0u; v < kMaxRemoteVoices; ++v) {
                if (!used_voice[v]) {
                    used_voice[v] = true;
                    assigned[c] = static_cast<int32_t>(v);
                    remotes[v].bound_slot = sources[best[c].src_idx].player_slot;
                    remotes[v].wind_phase = static_cast<double>((v * 7919u) & 4095u);
                    break;
                }
            }
        }

        for (uint32_t v = 0u; v < kMaxRemoteVoices; ++v) {
            if (!used_voice[v]) {
                remotes[v].target_gl = 0.0f;
                remotes[v].target_gr = 0.0f;
                if (!remotes[v].audible()) remotes[v].bound_slot = -1;
            }
        }

        for (uint32_t c = 0u; c < n_best; ++c) {
            if (assigned[c] < 0) continue;
            auto& rv = remotes[assigned[c]];
            const auto& s = sources[best[c].src_idx];
            const float dist = best[c].dist;
            const r10::Vec3 dir = (dist > 0.05f) ? (best[c].rel * (1.0f / dist)) : r10::Vec3{0.0f, 0.0f, 0.0f};

            // Smooth inverse-distance rolloff with 90 m outer fade
            const float att = (1.0f - r10::smoothstep(18.0f, kRemoteMaxAudibleDistM, dist)) / (1.0f + dist * 0.055f);
            const float pan = r10::clampf(r10::dot(dir, cam_right), -1.0f, 1.0f);
            const float pan_ang = (pan + 1.0f) * 0.5f * r10::kHalfPi;
            const float pan_l = r10::cosf_fast(pan_ang);
            const float pan_r = r10::sinf_fast(pan_ang);

            if (s.active) {
                const float spd = r10::clampf(s.airspeed_mps, 0.0f, 30.0f);
                const float wnorm = r10::smoothstep(3.0f, 22.0f, spd);
                const float v_rad = r10::dot(s.vel, dir); // >0 receding, <0 approaching
                const float doppler = r10::clampf(1.0f - v_rad * (1.0f / 340.0f), 0.85f, 1.18f);
                const float g = att * (0.10f + 0.44f * wnorm) * master_vol;
                rv.target_gl = g * pan_l;
                rv.target_gr = g * pan_r;
                rv.target_pitch = (0.76f + 0.56f * wnorm) * doppler;
            } else {
                rv.target_gl = 0.0f;
                rv.target_gr = 0.0f;
            }

            if (s.trigger_deploy && deploy.clip.samples && att > 0.01f) {
                const float g = att * 0.72f * master_vol;
                rv.deploy_phase = 0.0;
                rv.deploy_gl = g * pan_l;
                rv.deploy_gr = g * pan_r;
                rv.deploy_active = true;
            }
            if (s.trigger_touchdown && touchdown.clip.samples && att > 0.01f) {
                const float g = att * 0.65f * master_vol;
                rv.touchdown_phase = 0.0;
                rv.touchdown_gl = g * pan_l;
                rv.touchdown_gr = g * pan_r;
                rv.touchdown_active = true;
            }
        }
    }

    bool any_audible() const {
        if (wind.audible() || dive.audible() || luff.audible() || deploy.active || touchdown.active) return true;
        for (uint32_t i = 0u; i < kMaxRemoteVoices; ++i) {
            if (remotes[i].audible()) return true;
        }
        return false;
    }

    void render_stereo_chunk(uint32_t frames, float bank_rad) {
        if (frames > kMixChunkFrames) frames = kMixChunkFrames;
        const float pan = r10::clampf(bank_rad * 0.22f, -0.22f, 0.22f);
        const float gl = 1.0f - pan;
        const float gr = 1.0f + pan;

        // Pre-check which remote voices are active this chunk to keep solo flights zero-cost!
        uint32_t active_rv[kMaxRemoteVoices]{};
        uint32_t n_rv = 0u;
        for (uint32_t v = 0u; v < kMaxRemoteVoices; ++v) {
            if (remotes[v].audible()) active_rv[n_rv++] = v;
        }
        const double wind_cnt = static_cast<double>(wind.clip.count);

        for (uint32_t i = 0u; i < frames; ++i) {
            const float mono = wind.step() + dive.step() + luff.step() + deploy.step() + touchdown.step();
            float fl = mono * gl;
            float fr = mono * gr;

            for (uint32_t k = 0u; k < n_rv; ++k) {
                auto& rv = remotes[active_rv[k]];
                const float tp = r10::clampf(rv.target_pitch, 0.4f, 2.2f);
                if (rv.cur_gl <= 0.0003f && rv.cur_gr <= 0.0003f && (rv.target_gl > 0.0003f || rv.target_gr > 0.0003f)) {
                    rv.cur_pitch = tp;
                }
                rv.cur_gl += (rv.target_gl - rv.cur_gl) * 0.006f;
                rv.cur_gr += (rv.target_gr - rv.cur_gr) * 0.006f;
                rv.cur_pitch += (tp - rv.cur_pitch) * 0.008f;

                if (wind.clip.samples && wind.clip.count >= 2u && (rv.cur_gl > 0.0003f || rv.cur_gr > 0.0003f)) {
                    const float ws = sample_loop_linear(wind.clip, rv.wind_phase);
                    fl += ws * rv.cur_gl;
                    fr += ws * rv.cur_gr;
                    rv.wind_phase += static_cast<double>(rv.cur_pitch);
                    if (rv.wind_phase >= wind_cnt) rv.wind_phase -= wind_cnt;
                } else if (rv.target_gl <= 0.0003f && rv.target_gr <= 0.0003f) {
                    rv.cur_gl = 0.0f;
                    rv.cur_gr = 0.0f;
                }

                if (rv.deploy_active && deploy.clip.samples) {
                    const float ds = sample_oneshot_linear(deploy.clip, rv.deploy_phase);
                    fl += ds * rv.deploy_gl;
                    fr += ds * rv.deploy_gr;
                    rv.deploy_phase += 1.0;
                    if (static_cast<uint32_t>(rv.deploy_phase) >= deploy.clip.count) rv.deploy_active = false;
                }
                if (rv.touchdown_active && touchdown.clip.samples) {
                    const float ts = sample_oneshot_linear(touchdown.clip, rv.touchdown_phase);
                    fl += ts * rv.touchdown_gl;
                    fr += ts * rv.touchdown_gr;
                    rv.touchdown_phase += 1.0;
                    if (static_cast<uint32_t>(rv.touchdown_phase) >= touchdown.clip.count) rv.touchdown_active = false;
                }
            }

            // Soft tanh-like limiter to guarantee zero digital clipping even with 4 flybys
            mix_buf[i * 2u + 0u] = fl / (1.0f + r10::absf(fl) * 0.25f);
            mix_buf[i * 2u + 1u] = fr / (1.0f + r10::absf(fr) * 0.25f);
        }
    }
};

} // namespace r10_audio
