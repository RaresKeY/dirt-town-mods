#pragma once
/* Dirt Town Vehicle Framework — 48 kHz Spatial Vehicle SFX Mixer (vf_sfx_mixer.h)
 *
 * Freestanding Win64-safe real-time 48 kHz mono PCM16 spatial SFX mixer backed by
 * Dirt Town's SDL3 AudioStream (zero extra hooks, zero STL, zero CRT).
 *
 * Loads and plays all 27 bundled 48 kHz mono PCM16 WAVs declared in vf_sfx_bank.h:
 *   - S70 Compact Skid-Steer (15 cues): hydraulics raise/lower/tilt/relief, bucket
 *     scrape/slam/clonk/QA-lock, cab door open/close, lap-bar latch, wiper sweep,
 *     reverse backup alarm, horn, tyre air deflate.
 *   - Class-1 Baja Buggy (12 cues): suspension compress/bottom-out/rebound, gravel &
 *     dirt skid loops, turbo BOV flutter, handbrake click, gear shift clunk, radiator
 *     fan loop, chassis impact, horn, tyre air deflate.
 */

#include "vf_math.h"
#include "vf_sfx_bank.h"
#include <stddef.h>
#include <stdint.h>

namespace dt_vf_audio {

struct WavClip {
    const int16_t* samples = nullptr;
    uint32_t count = 0u;
    void* raw_alloc = nullptr;
};

inline bool parse_pcm16_wav(const uint8_t* bytes, size_t len, WavClip& out) {
    out.samples = nullptr;
    out.count = 0u;
    if (!bytes || len < 44u) return false;
    if (bytes[0] != 'R' || bytes[1] != 'I' || bytes[2] != 'F' || bytes[3] != 'F') return false;
    if (bytes[8] != 'W' || bytes[9] != 'A' || bytes[10] != 'V' || bytes[11] != 'E') return false;
    size_t off = 12u;
    while (off + 8u <= len) {
        const uint32_t csize = static_cast<uint32_t>(bytes[off + 4]) |
                               (static_cast<uint32_t>(bytes[off + 5]) << 8u) |
                               (static_cast<uint32_t>(bytes[off + 6]) << 16u) |
                               (static_cast<uint32_t>(bytes[off + 7]) << 24u);
        if (bytes[off] == 'd' && bytes[off + 1] == 'a' && bytes[off + 2] == 't' && bytes[off + 3] == 'a') {
            const size_t avail = len - (off + 8u);
            const size_t use = (static_cast<size_t>(csize) < avail) ? static_cast<size_t>(csize) : avail;
            out.samples = reinterpret_cast<const int16_t*>(bytes + off + 8u);
            out.count = static_cast<uint32_t>(use / 2u);
            return out.count >= 2u;
        }
        off += 8u + static_cast<size_t>(csize) + (csize & 1u);
    }
    return false;
}

// Skid-Steer cue indices (1:1 with dt_vf::kSkidSteerSfxCues[0..14])
enum SkidSfxId : uint32_t {
    SKID_HYD_BOOM_RAISE = 0u,
    SKID_HYD_BOOM_LOWER = 1u,
    SKID_HYD_BUCKET_TILT = 2u,
    SKID_HYD_RELIEF_STALL = 3u,
    SKID_BUCKET_SCRAPE_DIRT = 4u,
    SKID_BUCKET_SLAM_GROUND = 5u,
    SKID_BUCKET_CLONK_STOP = 6u,
    SKID_QA_LOCK = 7u,
    SKID_DOOR_OPEN = 8u,
    SKID_DOOR_CLOSE = 9u,
    SKID_LAP_BAR_LATCH = 10u,
    SKID_WIPER_SWEEP = 11u,
    SKID_BACKUP_ALARM = 12u,
    SKID_HORN = 13u,
    SKID_TYRE_DEFLATE = 14u,
};

// Baja Buggy cue indices (1:1 with dt_vf::kBuggySfxCues[0..11])
enum BuggySfxId : uint32_t {
    BUGGY_SUSP_COMPRESS = 0u,
    BUGGY_SUSP_BOTTOM_OUT = 1u,
    BUGGY_SUSP_REBOUND = 2u,
    BUGGY_SKID_GRAVEL = 3u,
    BUGGY_SKID_DIRT = 4u,
    BUGGY_TURBO_BOV = 5u,
    BUGGY_HANDBRAKE_CLICK = 6u,
    BUGGY_GEAR_SHIFT = 7u,
    BUGGY_RADIATOR_FAN = 8u,
    BUGGY_CHASSIS_IMPACT = 9u,
    BUGGY_HORN = 10u,
    BUGGY_TYRE_DEFLATE = 11u,
};

// Continuous loop channels (9 total across Skid-Steer + Buggy)
enum LoopChannel : uint32_t {
    LOOP_SKID_BOOM_UP = 0u,
    LOOP_SKID_BOOM_DN = 1u,
    LOOP_SKID_TILT = 2u,
    LOOP_SKID_RELIEF = 3u,
    LOOP_SKID_SCRAPE = 4u,
    LOOP_SKID_BACKUP = 5u,
    LOOP_BUGGY_GRAVEL = 6u,
    LOOP_BUGGY_DIRT = 7u,
    LOOP_BUGGY_FAN = 8u,
    LOOP_COUNT = 9u,
};

struct LoopVoice {
    WavClip clip{};
    double phase = 0.0;
    float cur_gain = 0.0f;
    float target_gain = 0.0f;
    float pitch = 0.0f;

    float step() {
        cur_gain += (target_gain - cur_gain) * 0.0045f; // ~4.6 ms zipper-free smoothing at 48 kHz
        if (!clip.samples || clip.count < 2u || cur_gain <= 0.0004f) return 0.0f;
        const uint32_t i0 = static_cast<uint32_t>(phase) % clip.count;
        const uint32_t i1 = (i0 + 1u) % clip.count;
        const float frac = static_cast<float>(phase - static_cast<double>(static_cast<uint32_t>(phase)));
        const float s0 = static_cast<float>(clip.samples[i0]) * (1.0f / 32768.0f);
        const float s1 = static_cast<float>(clip.samples[i1]) * (1.0f / 32768.0f);
        phase += static_cast<double>(dt_vf::clampf(pitch, 0.45f, 1.85f));
        if (phase >= static_cast<double>(clip.count)) {
            phase -= static_cast<double>(clip.count);
        }
        return (s0 + (s1 - s0) * frac) * cur_gain;
    }
};

struct OneShotVoice {
    WavClip clip{};
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 0.0f;
    uint8_t active = 0u;

    void start(const WavClip& c, float g, float p = 1.0f) {
        if (!c.samples || c.count < 2u || g <= 0.001f) return;
        clip = c;
        phase = 0.0;
        gain = dt_vf::clampf(g, 0.0f, 1.5f);
        pitch = dt_vf::clampf(p, 0.55f, 1.65f);
        active = 1u;
    }

    float step() {
        if (!active || !clip.samples) return 0.0f;
        const uint32_t i0 = static_cast<uint32_t>(phase);
        if (i0 + 1u >= clip.count) {
            active = 0u;
            return 0.0f;
        }
        const float frac = static_cast<float>(phase - static_cast<double>(i0));
        const float s0 = static_cast<float>(clip.samples[i0]) * (1.0f / 32768.0f);
        const float s1 = static_cast<float>(clip.samples[i0 + 1u]) * (1.0f / 32768.0f);
        phase += static_cast<double>(pitch);
        return (s0 + (s1 - s0) * frac) * gain;
    }
};

/* Distance attenuation helper matching VfSfxCueDesc::min_dist_m .. max_dist_m. */
inline float sfx_distance_atten(float dist_m, float min_dist_m, float max_dist_m, bool in_cab) {
    if (dist_m >= max_dist_m) return 0.0f;
    const float eff_min = dt_vf::maxf(min_dist_m, 0.5f);
    float a = (dist_m <= eff_min)
        ? 1.0f
        : (eff_min / (eff_min + (dist_m - eff_min) * 1.15f));
    const float tail = dt_vf::clampf((max_dist_m - dist_m) / dt_vf::maxf(max_dist_m * 0.25f, 1.0f), 0.0f, 1.0f);
    a *= tail;
    if (in_cab) a *= 0.78f;
    return dt_vf::clampf(a, 0.0f, 1.0f);
}

using LoadSfxFileFn = void* (*)(const char* rel_path, size_t* out_size, void* user_ctx);
using FreeSfxFileFn = void (*)(void* ptr, void* user_ctx);

struct VehicleSfxMixer {
    static constexpr uint32_t kMaxOneShots = 10u;
    // Calibrates the -23 LUFS authored mono SFX cues for mono-to-stereo (+3 dB) upmix
    // before applying Dirt Town's live Settings::volume and per-mod SFX trim.
    static constexpr float kSfxMixTrim = 0.72f;
    static constexpr float kDefaultMasterVolume = 0.70f;

    WavClip skid_clips[dt_vf::kSkidSteerSfxCount]{};
    WavClip buggy_clips[dt_vf::kBuggySfxCount]{};
    bool skid_loaded = false;
    bool buggy_loaded = false;

    LoopVoice loops[LOOP_COUNT]{};
    OneShotVoice oneshots[kMaxOneShots]{};
    uint32_t next_oneshot_slot = 0u;
    bool output_muted = false;
    float target_master_gain = kDefaultMasterVolume * kSfxMixTrim;
    float current_master_gain = 0.0f;

    LoadSfxFileFn load_fn = nullptr;
    FreeSfxFileFn free_fn = nullptr;
    void* file_ctx = nullptr;

    void ensure_skid_loaded() {
        if (skid_loaded || !load_fn) return;
        skid_loaded = true;
        for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
            size_t sz = 0u;
            void* buf = load_fn(dt_vf::kSkidSteerSfxCues[i].rel_path, &sz, file_ctx);
            if (buf) {
                if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, skid_clips[i])) {
                    skid_clips[i].raw_alloc = buf;
                } else if (free_fn) {
                    free_fn(buf, file_ctx);
                }
            }
        }
        loops[LOOP_SKID_BOOM_UP].clip = skid_clips[SKID_HYD_BOOM_RAISE];
        loops[LOOP_SKID_BOOM_DN].clip = skid_clips[SKID_HYD_BOOM_LOWER];
        loops[LOOP_SKID_TILT].clip    = skid_clips[SKID_HYD_BUCKET_TILT];
        loops[LOOP_SKID_RELIEF].clip  = skid_clips[SKID_HYD_RELIEF_STALL];
        loops[LOOP_SKID_SCRAPE].clip  = skid_clips[SKID_BUCKET_SCRAPE_DIRT];
        loops[LOOP_SKID_BACKUP].clip  = skid_clips[SKID_BACKUP_ALARM];
    }

    void ensure_buggy_loaded() {
        if (buggy_loaded || !load_fn) return;
        buggy_loaded = true;
        for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
            size_t sz = 0u;
            void* buf = load_fn(dt_vf::kBuggySfxCues[i].rel_path, &sz, file_ctx);
            if (buf) {
                if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, buggy_clips[i])) {
                    buggy_clips[i].raw_alloc = buf;
                } else if (free_fn) {
                    free_fn(buf, file_ctx);
                }
            }
        }
        loops[LOOP_BUGGY_GRAVEL].clip = buggy_clips[BUGGY_SKID_GRAVEL];
        loops[LOOP_BUGGY_DIRT].clip   = buggy_clips[BUGGY_SKID_DIRT];
        loops[LOOP_BUGGY_FAN].clip    = buggy_clips[BUGGY_RADIATOR_FAN];
    }

    void release_clips() {
        for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
            if (skid_clips[i].raw_alloc && free_fn) free_fn(skid_clips[i].raw_alloc, file_ctx);
            skid_clips[i] = WavClip{};
        }
        for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
            if (buggy_clips[i].raw_alloc && free_fn) free_fn(buggy_clips[i].raw_alloc, file_ctx);
            buggy_clips[i] = WavClip{};
        }
        for (uint32_t i = 0u; i < LOOP_COUNT; ++i) loops[i] = LoopVoice{};
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) oneshots[i] = OneShotVoice{};
        skid_loaded = false;
        buggy_loaded = false;
    }

    void begin_frame_targets() {
        for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
            loops[i].target_gain = 0.0f;
            loops[i].pitch = 1.0f;
        }
    }

    void accumulate_loop(LoopChannel ch, float gain, float pitch = 1.0f) {
        if (ch >= LOOP_COUNT || gain <= 0.001f) return;
        if (gain > loops[ch].target_gain) {
            loops[ch].target_gain = dt_vf::clampf(gain, 0.0f, 1.0f);
            loops[ch].pitch = pitch;
        }
    }

    void trigger_skid_oneshot(SkidSfxId id, float dist_m, bool in_cab, float intensity = 1.0f, float pitch = 1.0f) {
        if (output_muted || static_cast<uint32_t>(id) >= dt_vf::kSkidSteerSfxCount) return;
        ensure_skid_loaded();
        const auto& desc = dt_vf::kSkidSteerSfxCues[id];
        const float atten = sfx_distance_atten(dist_m, desc.min_dist_m, desc.max_dist_m, in_cab);
        const float g = desc.gain * atten * dt_vf::clampf(intensity, 0.1f, 1.4f);
        if (g <= 0.005f) return;
        oneshots[next_oneshot_slot].start(skid_clips[id], g, pitch);
        next_oneshot_slot = (next_oneshot_slot + 1u) % kMaxOneShots;
    }

    void trigger_buggy_oneshot(BuggySfxId id, float dist_m, bool in_cab, float intensity = 1.0f, float pitch = 1.0f) {
        if (output_muted || static_cast<uint32_t>(id) >= dt_vf::kBuggySfxCount) return;
        ensure_buggy_loaded();
        const auto& desc = dt_vf::kBuggySfxCues[id];
        const float atten = sfx_distance_atten(dist_m, desc.min_dist_m, desc.max_dist_m, in_cab);
        const float g = desc.gain * atten * dt_vf::clampf(intensity, 0.1f, 1.4f);
        if (g <= 0.005f) return;
        oneshots[next_oneshot_slot].start(buggy_clips[id], g, pitch);
        next_oneshot_slot = (next_oneshot_slot + 1u) % kMaxOneShots;
    }

    void set_master_volume(float master_vol, bool muted) {
        const float safe_vol = (master_vol == master_vol)
            ? dt_vf::clampf(master_vol, 0.0f, 2.25f)
            : kDefaultMasterVolume;
        const bool eff_muted = muted || safe_vol <= 0.0001f;
        output_muted = eff_muted;
        if (eff_muted) {
            target_master_gain = 0.0f;
            current_master_gain = 0.0f;
        } else {
            target_master_gain = safe_vol * kSfxMixTrim;
        }
    }

    void stop_all() {
        for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
            loops[i].cur_gain = 0.0f;
            loops[i].target_gain = 0.0f;
        }
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) {
            oneshots[i].active = 0u;
        }
        output_muted = true;
        target_master_gain = 0.0f;
        current_master_gain = 0.0f;
    }

    bool has_active_output() const {
        if (output_muted) return false;
        if (target_master_gain <= 0.0001f && current_master_gain <= 0.0001f) return false;
        for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
            if (loops[i].target_gain > 0.002f || loops[i].cur_gain > 0.002f) return true;
        }
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) {
            if (oneshots[i].active) return true;
        }
        return false;
    }

    void render_pcm16(int16_t* out, uint32_t frames) {
        if (!out || frames == 0u) return;
        if (output_muted) {
            for (uint32_t i = 0u; i < frames; ++i) out[i] = 0;
            current_master_gain = 0.0f;
            return;
        }
        for (uint32_t i = 0u; i < frames; ++i) {
            // Smooth master gain transitions (~3.5 ms @ 48 kHz) to prevent clicks.
            current_master_gain += (target_master_gain - current_master_gain) * 0.006f;
            float mix = 0.0f;
            for (uint32_t l = 0u; l < LOOP_COUNT; ++l) mix += loops[l].step();
            for (uint32_t o = 0u; o < kMaxOneShots; ++o) mix += oneshots[o].step();
            mix *= current_master_gain;
            // Soft tanh-like limiter preventing hard digital clipping
            mix = mix / (1.0f + dt_vf::absf(mix) * 0.35f);
            const int32_t s = static_cast<int32_t>(dt_vf::clampf(mix, -0.98f, 0.98f) * 32767.0f);
            out[i] = static_cast<int16_t>(s);
        }
    }
};

} // namespace dt_vf_audio
