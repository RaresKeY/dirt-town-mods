#pragma once
/* Dirt Town Vehicle Framework — 48 kHz Spatial Vehicle SFX Mixer (vf_sfx_mixer.h)
 *
 * Freestanding Win64-safe real-time 48 kHz mono PCM16 spatial SFX mixer backed by
 * Dirt Town's SDL3 AudioStream (zero extra hooks, zero STL, zero CRT).
 *
 * Loads and plays all 41 bundled 48 kHz mono PCM16 WAVs declared in vf_sfx_bank.h:
 *   - S70 Compact Skid-Steer (15 cues): hydraulics raise/lower/tilt/relief, bucket
 *     scrape/slam/clonk/QA-lock, cab door open/close, lap-bar latch, wiper sweep,
 *     reverse backup alarm, horn, tyre air deflate.
 *   - Class-1 Baja Buggy (12 cues): suspension compress/bottom-out/rebound, gravel &
 *     dirt skid loops, turbo BOV flutter, handbrake click, gear shift clunk, radiator
 *     fan loop, chassis impact, horn, tyre air deflate.
 *   - STRATA TX240 Tracked Rock Trencher (14 cues): rock-chain spin/dig/clutch,
 *     cross-conveyor belt, boom hydraulics/relief/thud, cab door/safety-lock/wiper,
 *     OSHA backup alarm, heavy air horn.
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

// STRATA TX240 Trencher cue indices (1:1 with dt_vf::kTx240SfxCues[0..13])
enum Tx240SfxId : uint32_t {
    TX240_CHAIN_SPIN_IDLE = 0u,
    TX240_CHAIN_DIG_EARTH = 1u,
    TX240_CHAIN_CLUTCH_ENGAGE = 2u,
    TX240_CONVEYOR_BELT = 3u,
    TX240_HYD_BOOM_RAISE = 4u,
    TX240_HYD_BOOM_LOWER = 5u,
    TX240_HYD_RELIEF_STALL = 6u,
    TX240_BOOM_GROUND_THUD = 7u,
    TX240_DOOR_OPEN = 8u,
    TX240_DOOR_CLOSE = 9u,
    TX240_SAFETY_LOCK_LATCH = 10u,
    TX240_WIPER_SWEEP = 11u,
    TX240_BACKUP_ALARM = 12u,
    TX240_HORN = 13u,
};

// Continuous loop channels (16 total across Skid-Steer + Buggy + TX240)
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
    LOOP_TX240_CHAIN_IDLE = 9u,
    LOOP_TX240_CHAIN_DIG = 10u,
    LOOP_TX240_CONVEYOR = 11u,
    LOOP_TX240_BOOM_UP = 12u,
    LOOP_TX240_BOOM_DN = 13u,
    LOOP_TX240_RELIEF = 14u,
    LOOP_TX240_BACKUP = 15u,
    LOOP_COUNT = 16u,
};

inline float sample_loop_cubic_vf(const WavClip& c, double phase) {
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

// Interior cab cue classifiers: when listener is inside this vehicle's cab (in_cab && dist < 3 m),
// switches, latches, doors, wipers & levers bypass the exterior cab-occlusion low-pass filter!
inline bool is_interior_skid_sfx(SkidSfxId id) {
    return id == SKID_DOOR_OPEN || id == SKID_DOOR_CLOSE
        || id == SKID_LAP_BAR_LATCH || id == SKID_WIPER_SWEEP;
}

inline bool is_interior_buggy_sfx(BuggySfxId id) {
    return id == BUGGY_HANDBRAKE_CLICK || id == BUGGY_GEAR_SHIFT;
}

inline bool is_interior_tx240_sfx(Tx240SfxId id) {
    return id == TX240_DOOR_OPEN || id == TX240_DOOR_CLOSE
        || id == TX240_SAFETY_LOCK_LATCH || id == TX240_WIPER_SWEEP;
}

struct LoopVoice {
    double phase = 0.0;
    float cur_gain = 0.0f;
    float target_gain = 0.0f;
    float pitch = 1.0f;
    float cur_pitch = 1.0f;
    float cur_pan = 0.0f;    // [-1 = left, +1 = right]
    float target_pan = 0.0f;
    float cur_pan_l = 0.70710678f;
    float cur_pan_r = 0.70710678f;
    float target_pan_l = 0.70710678f;
    float target_pan_r = 0.70710678f;
    uint8_t is_exterior = 1u;
    uint8_t pad[3]{};

    void prepare_block() {
        const float clamped_pan = dt_vf::clampf(target_pan, -1.0f, 1.0f);
        const float a = (clamped_pan + 1.0f) * (dt_vf::kHalfPi * 0.5f);
        target_pan_l = dt_vf::cosf_fast(a);
        target_pan_r = dt_vf::sinf_fast(a);
        if (cur_gain <= 0.00005f && target_gain > 0.00005f) {
            cur_pan = clamped_pan;
            cur_pan_l = target_pan_l;
            cur_pan_r = target_pan_r;
        }
    }

    void step_stereo(const WavClip& clip, float& ext_l, float& ext_r,
                     float& int_l, float& int_r, float start_phase_frac = 0.0f) {
        const float tgt_p = dt_vf::clampf(pitch, 0.45f, 1.85f);
        if (cur_gain <= 0.00005f && target_gain > 0.00005f) {
            cur_pitch = tgt_p;
            cur_pan = target_pan;
            cur_pan_l = target_pan_l;
            cur_pan_r = target_pan_r;
            if (phase == 0.0 && start_phase_frac > 0.0f && clip.count >= 4u) {
                phase = static_cast<double>(clip.count) * static_cast<double>(start_phase_frac);
            }
        } else {
            cur_pitch += (tgt_p - cur_pitch) * 0.008f; // ~2.6 ms pitch smoothing eliminates block pitch zipper
            cur_pan   += (target_pan - cur_pan) * 0.0045f;
            cur_pan_l += (target_pan_l - cur_pan_l) * 0.0045f;
            cur_pan_r += (target_pan_r - cur_pan_r) * 0.0045f;
        }
        cur_gain += (target_gain - cur_gain) * 0.0045f; // ~4.6 ms zipper-free smoothing at 48 kHz
        if (cur_gain < 0.00002f && target_gain <= 0.00005f) {
            cur_gain = 0.0f;
            return;
        }
        if (!clip.samples || clip.count < 2u) return;
        const float raw_s = sample_loop_cubic_vf(clip, phase);
        phase += static_cast<double>(dt_vf::clampf(cur_pitch, 0.45f, 1.85f));
        if (phase >= static_cast<double>(clip.count)) {
            phase -= static_cast<double>(clip.count);
        }
        const float sample = raw_s * cur_gain;
        const float sl = sample * cur_pan_l;
        const float sr = sample * cur_pan_r;
        if (is_exterior != 0u) {
            ext_l += sl;
            ext_r += sr;
        } else {
            int_l += sl;
            int_r += sr;
        }
    }
};

struct OneShotVoice {
    WavClip clip{};
    double phase = 0.0;
    float gain = 0.0f;
    float pitch = 1.0f;
    float gain_l = 0.7071f;
    float gain_r = 0.7071f;
    uint8_t active = 0u;
    uint8_t is_exterior = 1u;
    uint8_t tail_is_exterior = 1u;
    uint8_t pad = 0u;

    // 2.7 ms overlapping tail avoids hard pops when stealing/retriggering an active one-shot slot
    WavClip tail_clip{};
    double tail_phase = 0.0;
    float tail_pitch = 1.0f;
    float tail_l = 0.0f;
    float tail_r = 0.0f;
    float tail_fade = 0.0f;

    void hard_stop() {
        active = 0u;
        tail_fade = 0.0f;
        tail_clip = {};
    }

    void start(const WavClip& c, float g, float p = 1.0f, float pan = 0.0f, bool exterior = true) {
        if (!c.samples || c.count < 2u || g <= 0.001f) return;
        if (active && clip.samples && static_cast<uint32_t>(phase) + 1u < clip.count) {
            tail_clip = clip;
            tail_phase = phase;
            tail_pitch = pitch;
            tail_l = gain_l;
            tail_r = gain_r;
            tail_fade = 1.0f;
            tail_is_exterior = is_exterior;
        }
        clip = c;
        phase = 0.0;
        gain = dt_vf::clampf(g, 0.0f, 1.5f);
        pitch = dt_vf::clampf(p, 0.55f, 1.65f);
        const float a = (dt_vf::clampf(pan, -1.0f, 1.0f) + 1.0f) * (dt_vf::kHalfPi * 0.5f);
        gain_l = gain * dt_vf::cosf_fast(a);
        gain_r = gain * dt_vf::sinf_fast(a);
        is_exterior = exterior ? 1u : 0u;
        active = 1u;
    }

    static float sample_edge_safe(const WavClip& c, double& ph, float p, uint8_t& alive) {
        const uint32_t i0 = static_cast<uint32_t>(ph);
        if (i0 + 1u >= c.count) {
            alive = 0u;
            return 0.0f;
        }
        const float frac = static_cast<float>(ph - static_cast<double>(i0));
        const float s0 = static_cast<float>(c.samples[i0]) * (1.0f / 32768.0f);
        const float s1 = static_cast<float>(c.samples[i0 + 1u]) * (1.0f / 32768.0f);
        float env = 1.0f;
        if (ph < 24.0) env *= static_cast<float>(ph) * (1.0f / 24.0f);
        const double rem = static_cast<double>(c.count - 1u) - ph;
        if (rem < 64.0) env *= dt_vf::clampf(static_cast<float>(rem) * (1.0f / 64.0f), 0.0f, 1.0f);
        ph += static_cast<double>(p);
        return (s0 + (s1 - s0) * frac) * env;
    }

    void step_stereo(float& ext_l, float& ext_r, float& int_l, float& int_r) {
        if (active && clip.samples) {
            const float s = sample_edge_safe(clip, phase, pitch, active);
            if (is_exterior != 0u) {
                ext_l += s * gain_l;
                ext_r += s * gain_r;
            } else {
                int_l += s * gain_l;
                int_r += s * gain_r;
            }
        }
        if (tail_fade > 0.0005f && tail_clip.samples) {
            uint8_t alive = 1u;
            const float ts = sample_edge_safe(tail_clip, tail_phase, tail_pitch, alive);
            if (tail_is_exterior != 0u) {
                ext_l += ts * tail_l * tail_fade;
                ext_r += ts * tail_r * tail_fade;
            } else {
                int_l += ts * tail_l * tail_fade;
                int_r += ts * tail_r * tail_fade;
            }
            tail_fade -= (1.0f / 128.0f);
            if (!alive || tail_fade <= 0.0f) {
                tail_fade = 0.0f;
                tail_clip = {};
            }
        }
    }
};

struct VehicleLoopBank {
    uint32_t vehicle_uid = 0u;       /* 0 = free; kLegacyVehicleUid = legacy unkeyed accumulate_loop() */
    float dist_m = 1e6f;             /* Nearest listener distance for this vehicle in current frame */
    uint8_t touched_this_frame = 0u; /* 1 if updated via accumulate_loop_for_vehicle this frame */
    uint8_t pad[3]{};
    LoopVoice voices[LOOP_COUNT]{};

    bool is_silent() const {
        for (uint32_t c = 0u; c < LOOP_COUNT; ++c) {
            if (voices[c].cur_gain > 0.00002f || voices[c].target_gain > 0.00005f) return false;
        }
        return true;
    }

    float peak_cur_gain() const {
        float pk = 0.0f;
        for (uint32_t c = 0u; c < LOOP_COUNT; ++c) {
            if (voices[c].cur_gain > pk) pk = voices[c].cur_gain;
        }
        return pk;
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

/* Compute equal-power 3D stereo pan [-1=left, +1=right] from camera world position & yaw.
 * Canonical Dirt Town DtCamera basis: forward(yaw) = (+sin(yaw), 0, -cos(yaw)), right(yaw) = (+cos(yaw), 0, +sin(yaw)). */
inline float sfx_stereo_pan(const dt_vf::Vec3d& emitter_w, const dt_vf::Vec3d& cam_w,
                            float cam_yaw_rad, bool in_cab) {
    const float dx = static_cast<float>(emitter_w.x - cam_w.x);
    const float dz = static_cast<float>(emitter_w.z - cam_w.z);
    const float dist_xz = dt_vf::sqrtf_fast(dx * dx + dz * dz);
    if (dist_xz < 0.15f) return 0.0f;
    // Matches DtCamera::right(yaw) = (+cos(yaw), 0, +sin(yaw)) across all camera headings.
    const float right_x = +dt_vf::cosf_fast(cam_yaw_rad);
    const float right_z =  dt_vf::sinf_fast(cam_yaw_rad);
    float pan = (dx * right_x + dz * right_z) / dist_xz;
    // Soften extreme panning inside cab or within 1 m so audio stays natural
    const float near_scale = dt_vf::clampf(dist_xz / 1.2f, 0.25f, 1.0f);
    pan *= in_cab ? (0.42f * near_scale) : (0.88f * near_scale);
    return dt_vf::clampf(pan, -0.92f, 0.92f);
}

using LoadSfxFileFn = void* (*)(const char* rel_path, size_t* out_size, void* user_ctx);
using FreeSfxFileFn = void (*)(void* ptr, void* user_ctx);

enum SfxBankLoadState : uint32_t {
    kSfxUnloaded = 0u,
    kSfxLoading  = 1u,
    kSfxReady    = 2u,
    kSfxFailed   = 3u,
};

struct RuntimeSfxCue {
    char emitter_part[32]{};
    float emitter_offset_m[3]{0.0f, 0.0f, 0.0f};
    float gain = 1.0f;
    float min_dist_m = 2.0f;
    float max_dist_m = 30.0f;
};

struct VehicleSfxMixer {
    static constexpr uint32_t kMaxConcurrentSfxVehicles = 4u;
    static constexpr uint32_t kLegacyVehicleUid = 0xFFFFFFFFu;
    static constexpr uint32_t kMaxOneShots = 10u;
    // Calibrates the -23 LUFS authored mono SFX cues for mono-to-stereo (+3 dB) upmix
    // before applying Dirt Town's live Settings::volume and per-mod SFX trim.
    static constexpr float kSfxMixTrim = 0.72f;
    static constexpr float kDefaultMasterVolume = 0.70f;

    WavClip skid_clips[dt_vf::kSkidSteerSfxCount]{};
    WavClip buggy_clips[dt_vf::kBuggySfxCount]{};
    WavClip tx240_clips[dt_vf::kTx240SfxCount]{};
    // Staging clips populated exclusively by background worker thread before release publication.
    WavClip skid_staging[dt_vf::kSkidSteerSfxCount]{};
    WavClip buggy_staging[dt_vf::kBuggySfxCount]{};
    WavClip tx240_staging[dt_vf::kTx240SfxCount]{};
    uint32_t skid_async_state = kSfxUnloaded;
    uint32_t buggy_async_state = kSfxUnloaded;
    uint32_t tx240_async_state = kSfxUnloaded;
    bool async_sfx_loading = false;
    void (*on_sfx_queued_fn)(bool is_skid, void* ctx) = nullptr;
    void* on_sfx_queued_ctx = nullptr;
    void (*on_tx240_sfx_queued_fn)(void* ctx) = nullptr;
    void* on_tx240_sfx_queued_ctx = nullptr;
    float skid_gain_ovr[dt_vf::kSkidSteerSfxCount]{};
    float skid_min_d_ovr[dt_vf::kSkidSteerSfxCount]{};
    float skid_max_d_ovr[dt_vf::kSkidSteerSfxCount]{};
    float buggy_gain_ovr[dt_vf::kBuggySfxCount]{};
    float buggy_min_d_ovr[dt_vf::kBuggySfxCount]{};
    float buggy_max_d_ovr[dt_vf::kBuggySfxCount]{};
    float tx240_gain_ovr[dt_vf::kTx240SfxCount]{};
    float tx240_min_d_ovr[dt_vf::kTx240SfxCount]{};
    float tx240_max_d_ovr[dt_vf::kTx240SfxCount]{};
    RuntimeSfxCue skid_cues[dt_vf::kSkidSteerSfxCount]{};
    RuntimeSfxCue buggy_cues[dt_vf::kBuggySfxCount]{};
    RuntimeSfxCue tx240_cues[dt_vf::kTx240SfxCount]{};
    uint32_t skid_cue_gen = 0u;
    uint32_t buggy_cue_gen = 0u;
    uint32_t tx240_cue_gen = 0u;
    bool cue_ovr_init = false;
    bool skid_loaded = false;
    bool buggy_loaded = false;
    bool tx240_loaded = false;

    template <uint32_t N>
    static void init_pack_sfx_defaults(
        const dt_vf::VfSfxCueDesc (&defs)[N],
        RuntimeSfxCue (&rt)[N],
        float (&gain_ovr)[N],
        float (&min_d_ovr)[N],
        float (&max_d_ovr)[N]
    ) {
        for (uint32_t i = 0u; i < N; ++i) {
            dt_vf::cstr_copy(rt[i].emitter_part, sizeof(rt[i].emitter_part),
                             defs[i].emitter_part ? defs[i].emitter_part : "");
            rt[i].emitter_offset_m[0] = defs[i].emitter_offset_m[0];
            rt[i].emitter_offset_m[1] = defs[i].emitter_offset_m[1];
            rt[i].emitter_offset_m[2] = defs[i].emitter_offset_m[2];
            rt[i].gain = defs[i].gain;
            rt[i].min_dist_m = defs[i].min_dist_m;
            rt[i].max_dist_m = defs[i].max_dist_m;
            gain_ovr[i] = defs[i].gain;
            min_d_ovr[i] = defs[i].min_dist_m;
            max_d_ovr[i] = defs[i].max_dist_m;
        }
    }

    /* Shared generic helper applying gain, distance, emitter_part, and emitter_offset_m TOML overrides. */
    template <uint32_t N>
    static void apply_pack_sfx_overrides(
        const dt_vf::VfSfxCueDesc (&defs)[N],
        const dt_vf::VfPackAudioConfig& cfg,
        RuntimeSfxCue (&rt)[N],
        float (&gain_ovr)[N],
        float (&min_d_ovr)[N],
        float (&max_d_ovr)[N],
        uint32_t& io_gen
    ) {
        for (uint32_t oi = 0u; oi < cfg.sfx_count && oi < dt_vf::VfPackAudioConfig::kMaxSfxOverrides; ++oi) {
            const auto& ov = cfg.sfx[oi];
            for (uint32_t i = 0u; i < N; ++i) {
                if (dt_vf::cstr_eq(ov.id, defs[i].id)) {
                    if (ov.has_gain) {
                        rt[i].gain = ov.gain;
                        gain_ovr[i] = ov.gain;
                    }
                    if (ov.has_min_dist) {
                        rt[i].min_dist_m = ov.min_dist_m;
                        min_d_ovr[i] = ov.min_dist_m;
                    }
                    if (ov.has_max_dist) {
                        rt[i].max_dist_m = ov.max_dist_m;
                        max_d_ovr[i] = ov.max_dist_m;
                    }
                    if (ov.has_emitter_part && ov.emitter_part[0] != '\0') {
                        dt_vf::cstr_copy(rt[i].emitter_part, sizeof(rt[i].emitter_part), ov.emitter_part);
                    }
                    if (ov.has_emitter_offset) {
                        rt[i].emitter_offset_m[0] = ov.emitter_offset_m[0];
                        rt[i].emitter_offset_m[1] = ov.emitter_offset_m[1];
                        rt[i].emitter_offset_m[2] = ov.emitter_offset_m[2];
                    }
                    break;
                }
            }
        }
        ++io_gen;
    }

    void ensure_cue_defaults() {
        if (cue_ovr_init) return;
        cue_ovr_init = true;
        init_pack_sfx_defaults(dt_vf::kSkidSteerSfxCues, skid_cues, skid_gain_ovr, skid_min_d_ovr, skid_max_d_ovr);
        init_pack_sfx_defaults(dt_vf::kBuggySfxCues, buggy_cues, buggy_gain_ovr, buggy_min_d_ovr, buggy_max_d_ovr);
        init_pack_sfx_defaults(dt_vf::kTx240SfxCues, tx240_cues, tx240_gain_ovr, tx240_min_d_ovr, tx240_max_d_ovr);
    }

    const RuntimeSfxCue& skid_cue(uint32_t idx) {
        ensure_cue_defaults();
        return skid_cues[(idx < dt_vf::kSkidSteerSfxCount) ? idx : 0u];
    }
    const RuntimeSfxCue& buggy_cue(uint32_t idx) {
        ensure_cue_defaults();
        return buggy_cues[(idx < dt_vf::kBuggySfxCount) ? idx : 0u];
    }
    const RuntimeSfxCue& tx240_cue(uint32_t idx) {
        ensure_cue_defaults();
        return tx240_cues[(idx < dt_vf::kTx240SfxCount) ? idx : 0u];
    }

    /* Apply runtime gain, attenuation & 3D emitter overrides parsed from skidsteer_audio.toml. */
    void apply_skidsteer_toml_config(const dt_vf::VfPackAudioConfig& cfg) {
        ensure_cue_defaults();
        apply_pack_sfx_overrides(dt_vf::kSkidSteerSfxCues, cfg, skid_cues,
                                 skid_gain_ovr, skid_min_d_ovr, skid_max_d_ovr, skid_cue_gen);
    }

    /* Apply runtime gain, attenuation & 3D emitter overrides parsed from buggy_audio.toml. */
    void apply_buggy_toml_config(const dt_vf::VfPackAudioConfig& cfg) {
        ensure_cue_defaults();
        apply_pack_sfx_overrides(dt_vf::kBuggySfxCues, cfg, buggy_cues,
                                 buggy_gain_ovr, buggy_min_d_ovr, buggy_max_d_ovr, buggy_cue_gen);
    }

    /* Apply runtime gain, attenuation & 3D emitter overrides parsed from tx240_audio.toml. */
    void apply_tx240_toml_config(const dt_vf::VfPackAudioConfig& cfg) {
        ensure_cue_defaults();
        apply_pack_sfx_overrides(dt_vf::kTx240SfxCues, cfg, tx240_cues,
                                 tx240_gain_ovr, tx240_min_d_ovr, tx240_max_d_ovr, tx240_cue_gen);
    }

    /* Backwards-compatible dispatcher for Skid-Steer (true) vs Baja Buggy (false). */
    void apply_toml_config(bool is_skid, const dt_vf::VfPackAudioConfig& cfg) {
        if (is_skid) apply_skidsteer_toml_config(cfg);
        else apply_buggy_toml_config(cfg);
    }

    VehicleLoopBank banks[kMaxConcurrentSfxVehicles]{};
    OneShotVoice oneshots[kMaxOneShots]{};
    uint32_t next_oneshot_slot = 0u;
    bool output_muted = false;
    float target_master_gain = kDefaultMasterVolume * kSfxMixTrim;
    float current_master_gain = 0.0f;
    int16_t last_out_l = 0;
    int16_t last_out_r = 0;

    // Freestanding cab-occlusion DSP filter state (1-pole LPF ~1150 Hz + subtle 195 Hz cabin resonance)
    float target_cab_blend = 0.0f;
    float cur_cab_blend = 0.0f;
    float cab_lp_l = 0.0f;
    float cab_lp_r = 0.0f;
    float cab_res_bp_l = 0.0f;
    float cab_res_bp_r = 0.0f;
    float cab_res_lp_l = 0.0f;
    float cab_res_lp_r = 0.0f;

    const WavClip& clip_for_loop(LoopChannel ch) const {
        switch (ch) {
        case LOOP_SKID_BOOM_UP:     return skid_clips[SKID_HYD_BOOM_RAISE];
        case LOOP_SKID_BOOM_DN:     return skid_clips[SKID_HYD_BOOM_LOWER];
        case LOOP_SKID_TILT:        return skid_clips[SKID_HYD_BUCKET_TILT];
        case LOOP_SKID_RELIEF:      return skid_clips[SKID_HYD_RELIEF_STALL];
        case LOOP_SKID_SCRAPE:      return skid_clips[SKID_BUCKET_SCRAPE_DIRT];
        case LOOP_SKID_BACKUP:      return skid_clips[SKID_BACKUP_ALARM];
        case LOOP_BUGGY_GRAVEL:     return buggy_clips[BUGGY_SKID_GRAVEL];
        case LOOP_BUGGY_DIRT:       return buggy_clips[BUGGY_SKID_DIRT];
        case LOOP_BUGGY_FAN:        return buggy_clips[BUGGY_RADIATOR_FAN];
        case LOOP_TX240_CHAIN_IDLE: return tx240_clips[TX240_CHAIN_SPIN_IDLE];
        case LOOP_TX240_CHAIN_DIG:  return tx240_clips[TX240_CHAIN_DIG_EARTH];
        case LOOP_TX240_CONVEYOR:   return tx240_clips[TX240_CONVEYOR_BELT];
        case LOOP_TX240_BOOM_UP:    return tx240_clips[TX240_HYD_BOOM_RAISE];
        case LOOP_TX240_BOOM_DN:    return tx240_clips[TX240_HYD_BOOM_LOWER];
        case LOOP_TX240_RELIEF:     return tx240_clips[TX240_HYD_RELIEF_STALL];
        case LOOP_TX240_BACKUP:     return tx240_clips[TX240_BACKUP_ALARM];
        default:                    return skid_clips[0];
        }
    }

    void reset_cab_filter_state() {
        cab_lp_l = cab_lp_r = 0.0f;
        cab_res_bp_l = cab_res_bp_r = 0.0f;
        cab_res_lp_l = cab_res_lp_r = 0.0f;
    }

    static float flush_denormal(float x) {
        return (dt_vf::absf(x) < 1e-18f) ? 0.0f : x;
    }

    static float soft_clip_bus(float x) {
        const float ax = dt_vf::absf(x);
        constexpr float kKnee = 0.65f;
        if (ax <= kKnee) return x;
        const float over = ax - kKnee;
        const float comp = kKnee + (0.33f * over) / (0.33f + over);
        return (x < 0.0f) ? -comp : comp;
    }

    LoadSfxFileFn load_fn = nullptr;
    FreeSfxFileFn free_fn = nullptr;
    void* file_ctx = nullptr;

    /* Main thread: request async background loading of Skidsteer or Buggy SFX WAVs (zero disk I/O). */
    bool request_sfx_async(bool is_skid) {
        if (is_skid ? skid_loaded : buggy_loaded) return false;
        uint32_t* st = is_skid ? &skid_async_state : &buggy_async_state;
        uint32_t expected = kSfxUnloaded;
        if (!__atomic_compare_exchange_n(st, &expected, kSfxLoading, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return false;
        }
        if (on_sfx_queued_fn) on_sfx_queued_fn(is_skid, on_sfx_queued_ctx);
        return true;
    }

    /* Worker thread: load all WAVs for Skidsteer or Buggy into staging clips and publish via release barrier. */
    void worker_load_sfx_bank(bool is_skid, LoadSfxFileFn worker_load, void* worker_ctx) {
        if (!worker_load) {
            __atomic_store_n(is_skid ? &skid_async_state : &buggy_async_state, kSfxFailed, __ATOMIC_RELEASE);
            return;
        }
        if (is_skid) {
            for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
                skid_staging[i] = WavClip{};
                size_t sz = 0u;
                void* buf = worker_load(dt_vf::kSkidSteerSfxCues[i].rel_path, &sz, worker_ctx);
                if (buf) {
                    if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, skid_staging[i])) {
                        skid_staging[i].raw_alloc = buf;
                    } else if (free_fn) {
                        free_fn(buf, file_ctx);
                    }
                }
            }
            __atomic_store_n(&skid_async_state, kSfxReady, __ATOMIC_RELEASE);
        } else {
            for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
                buggy_staging[i] = WavClip{};
                size_t sz = 0u;
                void* buf = worker_load(dt_vf::kBuggySfxCues[i].rel_path, &sz, worker_ctx);
                if (buf) {
                    if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, buggy_staging[i])) {
                        buggy_staging[i].raw_alloc = buf;
                    } else if (free_fn) {
                        free_fn(buf, file_ctx);
                    }
                }
            }
            __atomic_store_n(&buggy_async_state, kSfxReady, __ATOMIC_RELEASE);
        }
    }

    /* Main thread: request async background loading of TX240 SFX WAVs (zero disk I/O). */
    bool request_tx240_sfx_async() {
        if (tx240_loaded) return false;
        uint32_t expected = kSfxUnloaded;
        if (!__atomic_compare_exchange_n(&tx240_async_state, &expected, kSfxLoading, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return false;
        }
        if (on_tx240_sfx_queued_fn) on_tx240_sfx_queued_fn(on_tx240_sfx_queued_ctx);
        return true;
    }

    /* Worker thread: load all 14 TX240 WAVs into staging clips and publish via release barrier. */
    void worker_load_tx240_sfx_bank(LoadSfxFileFn worker_load, void* worker_ctx) {
        if (!worker_load) {
            __atomic_store_n(&tx240_async_state, kSfxFailed, __ATOMIC_RELEASE);
            return;
        }
        for (uint32_t i = 0u; i < dt_vf::kTx240SfxCount; ++i) {
            tx240_staging[i] = WavClip{};
            size_t sz = 0u;
            void* buf = worker_load(dt_vf::kTx240SfxCues[i].rel_path, &sz, worker_ctx);
            if (buf) {
                if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, tx240_staging[i])) {
                    tx240_staging[i].raw_alloc = buf;
                } else if (free_fn) {
                    free_fn(buf, file_ctx);
                }
            }
        }
        __atomic_store_n(&tx240_async_state, kSfxReady, __ATOMIC_RELEASE);
    }

    /* Main thread: adopt completed async staging clips with zero hitch (idempotent). */
    void poll_async_sfx_ready() {
        if (!skid_loaded && __atomic_load_n(&skid_async_state, __ATOMIC_ACQUIRE) == kSfxReady) {
            for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
                skid_clips[i] = skid_staging[i];
                skid_staging[i] = WavClip{};
            }
            skid_loaded = true;
        }
        if (!buggy_loaded && __atomic_load_n(&buggy_async_state, __ATOMIC_ACQUIRE) == kSfxReady) {
            for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
                buggy_clips[i] = buggy_staging[i];
                buggy_staging[i] = WavClip{};
            }
            buggy_loaded = true;
        }
        if (!tx240_loaded && __atomic_load_n(&tx240_async_state, __ATOMIC_ACQUIRE) == kSfxReady) {
            for (uint32_t i = 0u; i < dt_vf::kTx240SfxCount; ++i) {
                tx240_clips[i] = tx240_staging[i];
                tx240_staging[i] = WavClip{};
            }
            tx240_loaded = true;
        }
    }

    void ensure_skid_loaded() {
        if (skid_loaded) return;
        poll_async_sfx_ready();
        if (skid_loaded) return;
        if (async_sfx_loading) {
            request_sfx_async(true);
            return;
        }
        if (!load_fn) return;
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
        __atomic_store_n(&skid_async_state, kSfxReady, __ATOMIC_RELEASE);
    }

    void ensure_buggy_loaded() {
        if (buggy_loaded) return;
        poll_async_sfx_ready();
        if (buggy_loaded) return;
        if (async_sfx_loading) {
            request_sfx_async(false);
            return;
        }
        if (!load_fn) return;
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
        __atomic_store_n(&buggy_async_state, kSfxReady, __ATOMIC_RELEASE);
    }

    void ensure_tx240_loaded() {
        if (tx240_loaded) return;
        poll_async_sfx_ready();
        if (tx240_loaded) return;
        if (async_sfx_loading) {
            request_tx240_sfx_async();
            return;
        }
        if (!load_fn) return;
        tx240_loaded = true;
        for (uint32_t i = 0u; i < dt_vf::kTx240SfxCount; ++i) {
            size_t sz = 0u;
            void* buf = load_fn(dt_vf::kTx240SfxCues[i].rel_path, &sz, file_ctx);
            if (buf) {
                if (parse_pcm16_wav(static_cast<const uint8_t*>(buf), sz, tx240_clips[i])) {
                    tx240_clips[i].raw_alloc = buf;
                } else if (free_fn) {
                    free_fn(buf, file_ctx);
                }
            }
        }
        __atomic_store_n(&tx240_async_state, kSfxReady, __ATOMIC_RELEASE);
    }

    void release_clips() {
        for (uint32_t i = 0u; i < dt_vf::kSkidSteerSfxCount; ++i) {
            if (skid_clips[i].raw_alloc && free_fn) free_fn(skid_clips[i].raw_alloc, file_ctx);
            if (skid_staging[i].raw_alloc && free_fn) free_fn(skid_staging[i].raw_alloc, file_ctx);
            skid_clips[i] = WavClip{};
            skid_staging[i] = WavClip{};
        }
        for (uint32_t i = 0u; i < dt_vf::kBuggySfxCount; ++i) {
            if (buggy_clips[i].raw_alloc && free_fn) free_fn(buggy_clips[i].raw_alloc, file_ctx);
            if (buggy_staging[i].raw_alloc && free_fn) free_fn(buggy_staging[i].raw_alloc, file_ctx);
            buggy_clips[i] = WavClip{};
            buggy_staging[i] = WavClip{};
        }
        for (uint32_t i = 0u; i < dt_vf::kTx240SfxCount; ++i) {
            if (tx240_clips[i].raw_alloc && free_fn) free_fn(tx240_clips[i].raw_alloc, file_ctx);
            if (tx240_staging[i].raw_alloc && free_fn) free_fn(tx240_staging[i].raw_alloc, file_ctx);
            tx240_clips[i] = WavClip{};
            tx240_staging[i] = WavClip{};
        }
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) banks[b] = VehicleLoopBank{};
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) oneshots[i] = OneShotVoice{};
        reset_cab_filter_state();
        target_cab_blend = 0.0f;
        cur_cab_blend = 0.0f;
        skid_loaded = false;
        buggy_loaded = false;
        tx240_loaded = false;
        __atomic_store_n(&skid_async_state, kSfxUnloaded, __ATOMIC_RELAXED);
        __atomic_store_n(&buggy_async_state, kSfxUnloaded, __ATOMIC_RELAXED);
        __atomic_store_n(&tx240_async_state, kSfxUnloaded, __ATOMIC_RELAXED);
    }

    void set_listener_cab_mode(bool in_cab) {
        target_cab_blend = in_cab ? 1.0f : 0.0f;
    }

    void begin_frame_targets() {
        ensure_cue_defaults();
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            banks[b].touched_this_frame = 0u;
            banks[b].dist_m = 1e6f;
            bool any_live = false;
            for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
                banks[b].voices[i].target_gain = 0.0f;
                banks[b].voices[i].pitch = 1.0f;
                banks[b].voices[i].target_pan = 0.0f;
                if (banks[b].voices[i].cur_gain > 0.00002f) any_live = true;
            }
            if (!any_live) {
                banks[b].vehicle_uid = 0u;
            }
        }
    }

    void begin_frame_targets(bool listener_in_cab) {
        set_listener_cab_mode(listener_in_cab);
        begin_frame_targets();
    }

    int32_t find_or_acquire_vehicle_bank(uint32_t vehicle_uid, float dist_m) {
        const uint32_t key = (vehicle_uid != 0u) ? vehicle_uid : kLegacyVehicleUid;
        const float safe_d = dt_vf::isfinite_f(dist_m) ? dt_vf::maxf(0.0f, dist_m) : 100.0f;

        // 1. Existing bank already bound to this vehicle
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].vehicle_uid == key) {
                banks[b].touched_this_frame = 1u;
                if (safe_d < banks[b].dist_m) banks[b].dist_m = safe_d;
                return static_cast<int32_t>(b);
            }
        }
        // 2. Free or untouched silent bank
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].touched_this_frame == 0u && banks[b].is_silent()) {
                banks[b].vehicle_uid = key;
                banks[b].dist_m = safe_d;
                banks[b].touched_this_frame = 1u;
                return static_cast<int32_t>(b);
            }
        }
        // 3. Untouched bank currently fading out from a previous frame (steal quietest)
        int32_t best_idle = -1;
        float best_gain = 1e9f;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].touched_this_frame == 0u) {
                const float pk = banks[b].peak_cur_gain();
                if (pk < best_gain) {
                    best_gain = pk;
                    best_idle = static_cast<int32_t>(b);
                }
            }
        }
        if (best_idle >= 0) {
            auto& bk = banks[best_idle];
            for (uint32_t i = 0u; i < LOOP_COUNT; ++i) bk.voices[i].target_gain = 0.0f;
            bk.vehicle_uid = key;
            bk.dist_m = safe_d;
            bk.touched_this_frame = 1u;
            return best_idle;
        }
        // 4. All 4 banks active this frame: distance-prioritize by evicting strictly farther vehicle
        int32_t farthest_idx = -1;
        float farthest_d = -1.0f;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].dist_m > farthest_d) {
                farthest_d = banks[b].dist_m;
                farthest_idx = static_cast<int32_t>(b);
            }
        }
        if (farthest_idx >= 0 && safe_d < farthest_d - 0.05f) {
            auto& bk = banks[farthest_idx];
            for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
                bk.voices[i].target_gain = 0.0f;
                bk.voices[i].cur_gain = 0.0f;
                bk.voices[i].phase = 0.0;
            }
            bk.vehicle_uid = key;
            bk.dist_m = safe_d;
            bk.touched_this_frame = 1u;
            return farthest_idx;
        }
        return -1;
    }

    /* Multi-vehicle distance-prioritized concurrent loop accumulation (up to 4 nearby vehicles). */
    void accumulate_loop_for_vehicle(uint32_t vehicle_uid, float dist_m, LoopChannel ch,
                                     float gain, float pitch = 1.0f, float pan = 0.0f,
                                     bool is_interior_cue = false) {
        if (ch >= LOOP_COUNT || gain <= 0.001f) return;
        const int32_t b = find_or_acquire_vehicle_bank(vehicle_uid, dist_m);
        if (b < 0) return;
        auto& v = banks[b].voices[ch];
        const float clamped_g = dt_vf::clampf(gain, 0.0f, 1.0f);
        if (clamped_g > v.target_gain) {
            v.target_gain = clamped_g;
            v.pitch = pitch;
            v.target_pan = dt_vf::clampf(pan, -1.0f, 1.0f);
            v.is_exterior = is_interior_cue ? 0u : 1u;
        }
    }

    /* Backwards-compatible single-bus loop accumulation (routes to legacy vehicle slot). */
    void accumulate_loop(LoopChannel ch, float gain, float pitch = 1.0f, float pan = 0.0f) {
        accumulate_loop_for_vehicle(kLegacyVehicleUid, 0.0f, ch, gain, pitch, pan, false);
    }

    uint32_t active_loop_vehicle_count() const {
        uint32_t n = 0u;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].vehicle_uid != 0u && !banks[b].is_silent()) ++n;
        }
        return n;
    }

    bool is_vehicle_in_loop_pool(uint32_t vehicle_uid) const {
        if (vehicle_uid == 0u) return false;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].vehicle_uid == vehicle_uid && !banks[b].is_silent()) return true;
        }
        return false;
    }

    uint32_t pick_oneshot_slot() {
        // Prefer an idle slot so dense bursts never prematurely steal an active horn/impact
        for (uint32_t k = 0u; k < kMaxOneShots; ++k) {
            const uint32_t idx = (next_oneshot_slot + k) % kMaxOneShots;
            if (!oneshots[idx].active && oneshots[idx].tail_fade <= 0.0005f) {
                next_oneshot_slot = (idx + 1u) % kMaxOneShots;
                return idx;
            }
        }
        const uint32_t idx = next_oneshot_slot;
        next_oneshot_slot = (next_oneshot_slot + 1u) % kMaxOneShots;
        return idx;
    }

    void trigger_skid_oneshot(SkidSfxId id, float dist_m, bool in_cab, float intensity = 1.0f,
                              float pitch = 1.0f, float pan = 0.0f) {
        if (output_muted || static_cast<uint32_t>(id) >= dt_vf::kSkidSteerSfxCount) return;
        ensure_cue_defaults();
        ensure_skid_loaded();
        const bool is_int = in_cab && (dist_m < 3.0f) && is_interior_skid_sfx(id);
        const float atten = sfx_distance_atten(dist_m, skid_min_d_ovr[id], skid_max_d_ovr[id], in_cab && !is_int);
        const float g = skid_gain_ovr[id] * atten * dt_vf::clampf(intensity, 0.1f, 1.4f);
        if (g <= 0.005f) return;
        oneshots[pick_oneshot_slot()].start(skid_clips[id], g, pitch, pan, !is_int);
    }

    void trigger_buggy_oneshot(BuggySfxId id, float dist_m, bool in_cab, float intensity = 1.0f,
                               float pitch = 1.0f, float pan = 0.0f) {
        if (output_muted || static_cast<uint32_t>(id) >= dt_vf::kBuggySfxCount) return;
        ensure_cue_defaults();
        ensure_buggy_loaded();
        const bool is_int = in_cab && (dist_m < 3.0f) && is_interior_buggy_sfx(id);
        const float atten = sfx_distance_atten(dist_m, buggy_min_d_ovr[id], buggy_max_d_ovr[id], in_cab && !is_int);
        const float g = buggy_gain_ovr[id] * atten * dt_vf::clampf(intensity, 0.1f, 1.4f);
        if (g <= 0.005f) return;
        oneshots[pick_oneshot_slot()].start(buggy_clips[id], g, pitch, pan, !is_int);
    }

    void trigger_tx240_oneshot(Tx240SfxId id, float dist_m, bool in_cab, float intensity = 1.0f,
                               float pitch = 1.0f, float pan = 0.0f) {
        if (output_muted || static_cast<uint32_t>(id) >= dt_vf::kTx240SfxCount) return;
        ensure_cue_defaults();
        ensure_tx240_loaded();
        const bool is_int = in_cab && (dist_m < 3.0f) && is_interior_tx240_sfx(id);
        const float atten = sfx_distance_atten(dist_m, tx240_min_d_ovr[id], tx240_max_d_ovr[id], in_cab && !is_int);
        const float g = tx240_gain_ovr[id] * atten * dt_vf::clampf(intensity, 0.1f, 1.4f);
        if (g <= 0.005f) return;
        oneshots[pick_oneshot_slot()].start(tx240_clips[id], g, pitch, pan, !is_int);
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
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            banks[b].vehicle_uid = 0u;
            banks[b].dist_m = 1e6f;
            banks[b].touched_this_frame = 0u;
            for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
                banks[b].voices[i].cur_gain = 0.0f;
                banks[b].voices[i].target_gain = 0.0f;
            }
        }
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) {
            oneshots[i].hard_stop();
        }
        reset_cab_filter_state();
        output_muted = true;
        target_master_gain = 0.0f;
        current_master_gain = 0.0f;
        last_out_l = 0;
        last_out_r = 0;
    }

    bool has_active_output() const {
        if (output_muted) return false;
        if (target_master_gain <= 0.0001f && current_master_gain <= 0.0001f) return false;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            for (uint32_t i = 0u; i < LOOP_COUNT; ++i) {
                if (banks[b].voices[i].target_gain > 0.0002f || banks[b].voices[i].cur_gain > 0.0002f) return true;
            }
        }
        for (uint32_t i = 0u; i < kMaxOneShots; ++i) {
            if (oneshots[i].active || oneshots[i].tail_fade > 0.0005f) return true;
        }
        return false;
    }

    void prepare_all_banks() {
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            if (banks[b].vehicle_uid == 0u && banks[b].is_silent()) continue;
            for (uint32_t l = 0u; l < LOOP_COUNT; ++l) {
                banks[b].voices[l].prepare_block();
            }
        }
    }

    void mix_sample_stereo(float& out_l, float& out_r) {
        float ext_l = 0.0f;
        float ext_r = 0.0f;
        float int_l = 0.0f;
        float int_r = 0.0f;
        for (uint32_t b = 0u; b < kMaxConcurrentSfxVehicles; ++b) {
            auto& bk = banks[b];
            if (bk.vehicle_uid == 0u && bk.is_silent()) continue;
            const float phase_seed = (b > 0u) ? (0.23f * static_cast<float>(b)) : 0.0f;
            for (uint32_t l = 0u; l < LOOP_COUNT; ++l) {
                auto& v = bk.voices[l];
                if (v.cur_gain <= 0.00002f && v.target_gain <= 0.00005f) continue;
                v.step_stereo(clip_for_loop(static_cast<LoopChannel>(l)), ext_l, ext_r, int_l, int_r, phase_seed);
            }
        }
        for (uint32_t o = 0u; o < kMaxOneShots; ++o) {
            oneshots[o].step_stereo(ext_l, ext_r, int_l, int_r);
        }

        cur_cab_blend += (target_cab_blend - cur_cab_blend) * 0.0045f;
        if (cur_cab_blend > 0.0005f || target_cab_blend > 0.0005f) {
            // 1-pole LPF (~1150 Hz @ 48 kHz) + passive Chamberlin SVF cabin warmth (~195 Hz, Q~1.8)
            cab_lp_l += 0.140f * (ext_l - cab_lp_l);
            cab_lp_r += 0.140f * (ext_r - cab_lp_r);
            const float hp_l = cab_lp_l - cab_res_lp_l - 0.55f * cab_res_bp_l;
            const float hp_r = cab_lp_r - cab_res_lp_r - 0.55f * cab_res_bp_r;
            cab_res_bp_l += 0.025525f * hp_l;
            cab_res_bp_r += 0.025525f * hp_r;
            cab_res_lp_l += 0.025525f * cab_res_bp_l;
            cab_res_lp_r += 0.025525f * cab_res_bp_r;
            const float cab_ext_l = cab_lp_l * 0.86f + cab_res_bp_l * 0.22f;
            const float cab_ext_r = cab_lp_r * 0.86f + cab_res_bp_r * 0.22f;
            out_l = ext_l + (cab_ext_l - ext_l) * cur_cab_blend + int_l;
            out_r = ext_r + (cab_ext_r - ext_r) * cur_cab_blend + int_r;
        } else {
            cur_cab_blend = 0.0f;
            out_l = ext_l + int_l;
            out_r = ext_r + int_r;
        }
    }

    void flush_cab_denormals() {
        cab_lp_l = flush_denormal(cab_lp_l);
        cab_lp_r = flush_denormal(cab_lp_r);
        cab_res_bp_l = flush_denormal(cab_res_bp_l);
        cab_res_bp_r = flush_denormal(cab_res_bp_r);
        cab_res_lp_l = flush_denormal(cab_res_lp_l);
        cab_res_lp_r = flush_denormal(cab_res_lp_r);
    }

    /* Accumulate unquantized spatial SFX into caller-provided stereo float buffers (`io_l`, `io_r`)
     * so Vehicle Framework can mix engine synthesis + spatial SFX together in float and apply ONE
     * soft limiter & PCM16 quantization pass onto its single unified SDL3 AudioStream. */
    void add_float_stereo(float* io_l, float* io_r, uint32_t frames) {
        if (!io_l || !io_r || frames == 0u) return;
        if (output_muted) {
            current_master_gain = 0.0f;
            return;
        }
        prepare_all_banks();
        for (uint32_t i = 0u; i < frames; ++i) {
            current_master_gain += (target_master_gain - current_master_gain) * 0.006f;
            float mix_l = 0.0f;
            float mix_r = 0.0f;
            mix_sample_stereo(mix_l, mix_r);
            io_l[i] += soft_clip_bus(mix_l * current_master_gain);
            io_r[i] += soft_clip_bus(mix_r * current_master_gain);
        }
        flush_cab_denormals();
    }

    void render_pcm16_stereo(int16_t* out_lr, uint32_t frames) {
        if (!out_lr || frames == 0u) return;
        if (output_muted) {
            for (uint32_t i = 0u; i < frames * 2u; ++i) out_lr[i] = 0;
            current_master_gain = 0.0f;
            last_out_l = 0;
            last_out_r = 0;
            return;
        }
        prepare_all_banks();
        for (uint32_t i = 0u; i < frames; ++i) {
            // Smooth master gain transitions (~3.5 ms @ 48 kHz) to prevent clicks.
            current_master_gain += (target_master_gain - current_master_gain) * 0.006f;
            float mix_l = 0.0f;
            float mix_r = 0.0f;
            mix_sample_stereo(mix_l, mix_r);
            mix_l *= current_master_gain;
            mix_r *= current_master_gain;
            // Soft tanh-like limiter preventing hard digital clipping
            mix_l = mix_l / (1.0f + dt_vf::absf(mix_l) * 0.35f);
            mix_r = mix_r / (1.0f + dt_vf::absf(mix_r) * 0.35f);
            out_lr[i * 2u + 0u] = static_cast<int16_t>(dt_vf::clampf(mix_l, -0.98f, 0.98f) * 32767.0f);
            out_lr[i * 2u + 1u] = static_cast<int16_t>(dt_vf::clampf(mix_r, -0.98f, 0.98f) * 32767.0f);
        }
        flush_cab_denormals();
        last_out_l = out_lr[(frames - 1u) * 2u + 0u];
        last_out_r = out_lr[(frames - 1u) * 2u + 1u];
    }

    void render_pcm16(int16_t* out, uint32_t frames) {
        if (!out || frames == 0u) return;
        if (output_muted) {
            for (uint32_t i = 0u; i < frames; ++i) out[i] = 0;
            current_master_gain = 0.0f;
            return;
        }
        prepare_all_banks();
        for (uint32_t i = 0u; i < frames; ++i) {
            current_master_gain += (target_master_gain - current_master_gain) * 0.006f;
            float mix_l = 0.0f;
            float mix_r = 0.0f;
            mix_sample_stereo(mix_l, mix_r);
            float mix = (mix_l + mix_r) * 0.70710678f * current_master_gain;
            mix = mix / (1.0f + dt_vf::absf(mix) * 0.35f);
            out[i] = static_cast<int16_t>(dt_vf::clampf(mix, -0.98f, 0.98f) * 32767.0f);
        }
        flush_cab_denormals();
    }
};

} // namespace dt_vf_audio
