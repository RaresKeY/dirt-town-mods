#pragma once
/* Dirt Town Engine Sounds Mod — Polyphonic Engine Bank & Voice Pool (engine_voice_pool.h)
 *
 * Pure freestanding C++20 runtime shared between engine_sounds.dll and host ASan+UBSan tests.
 * Supports:
 *   - 13 built-in 48 kHz engine profiles (backed by 12 clean-room WAV banks + 5 shared
 *     wheeled/tracked undercarriage WAVs) matching Dirt Town machine configs, off-road UTVs,
 *     motocross 450 & hydrostatic V8 dozer
 *   - Additional third-party custom WAV banks registered at runtime via DtEngineSoundsApi
 *   - 40 concurrent voice slots (32 stock mirrors + 8 custom service vehicles)
 *   - Closest-12 distance-priority stereo 3D mixing with equal-power panning, bounded Doppler
 *     (+/- 12%), inverse-square attenuation & soft limiter
 *   - Stock Dirt Town machine-name -> profile resolution for CustomOnly / Blend / Replace modes
 *   - Zero dynamic allocation inside mix_pcm16() / mix_pcm16_stereo()
 */

#include "dt_engine_sounds_api.h"
#include "dt_engine_audio.h"
#include "dt_engine_math.h"
#include "dt_engine_sim.h"

#include <stddef.h>
#include <stdint.h>

namespace dt_eng_mod {

constexpr uint32_t kMaxEngineProfiles = 20u;
constexpr uint32_t kMaxEngineVoices = 40u;
constexpr uint32_t kMaxMixedVoices = 12u;
constexpr uint32_t kMaxWavSlotsPerBank = 17u;
constexpr float kStereoPanWidth = 0.80f;
constexpr float kDopplerMinRatio = 0.88f;
constexpr float kDopplerMaxRatio = 1.12f;
constexpr float kSpeedOfSoundMps = 343.0f;
constexpr float kTeleportThresholdM = 25.0f;

struct EngineWavBank {
    dt_audio::WavClip idle_ext;
    dt_audio::WavClip idle_cab;
    dt_audio::WavClip mid_ext;
    dt_audio::WavClip mid_cab;
    dt_audio::WavClip high_ext;
    dt_audio::WavClip high_cab;
    dt_audio::WavClip overrun_ext;
    dt_audio::WavClip overrun_cab;
    dt_audio::WavClip turbo_ext;
    dt_audio::WavClip turbo_cab;
    dt_audio::WavClip cvt_ext;
    dt_audio::WavClip cvt_cab;
    dt_audio::WavClip gravel;
    dt_audio::WavClip start_shot;
    dt_audio::WavClip stop_shot;
    dt_audio::WavClip bov_shot;
    dt_audio::WavClip limiter_shot;
    bool loaded;
};

enum BankLoadState : uint32_t {
    kBankUnloaded = 0u,
    kBankLoading  = 1u,
    kBankLoaded   = 2u,
    kBankFailed   = 3u,
};

struct EngineProfileEntry {
    char id[40];
    char bank_dir[256];
    dt_eng::EngineConfig cfg;
    EngineWavBank bank;
    uint32_t load_state; // BankLoadState (accessed atomically across main & loader threads)
    bool valid;
    bool is_custom;
};

struct EngineVoiceSlot {
    bool in_use;
    bool active;
    bool active_in_mix;
    bool is_stock_mirror;
    bool has_prev_pos;
    bool has_received_update;
    uint32_t generation;
    uint32_t profile_index;
    uintptr_t stock_machine_key;
    float world_pos[3];
    float prev_world_pos[3];
    float voice_vel[3];
    float listener_dist_m;
    float doppler_ratio;
    float stereo_pan;
    float cur_gain_l;
    float cur_gain_r;
    dt_eng::EngineState sim;
    dt_audio::EngineAudioMixer mixer;
};

inline bool str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return false;
        ++i;
    }
    return a[i] == b[i];
}

inline char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool str_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    for (size_t i = 0; haystack[i]; ++i) {
        size_t j = 0;
        while (needle[j] && haystack[i + j] &&
               to_lower_ascii(haystack[i + j]) == to_lower_ascii(needle[j])) {
            ++j;
        }
        if (!needle[j]) return true;
    }
    return false;
}

inline void str_copy(char* dst, size_t cap, const char* src) {
    if (!cap) return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

inline dt_eng::EngineConfig make_cfg_from_c(const DtEngineVoiceConfig& c) {
    dt_eng::EngineConfig out{};
    out.idle_rpm = dt_eng::clampf(c.idle_rpm, 300.0f, 4000.0f);
    out.mid_anchor_rpm = dt_eng::clampf(c.mid_anchor_rpm, out.idle_rpm + 150.0f, 12000.0f);
    out.high_anchor_rpm = dt_eng::clampf(c.high_anchor_rpm, out.mid_anchor_rpm + 200.0f, 14000.0f);
    out.redline_rpm = dt_eng::clampf(c.redline_rpm, out.high_anchor_rpm, 15000.0f);
    out.crank_rpm = dt_eng::clampf(c.crank_rpm, 120.0f, 1000.0f);
    out.cvt_engage_rpm = dt_eng::clampf(c.engage_rpm, out.idle_rpm, out.redline_rpm);
    out.cvt_shift_rpm = dt_eng::clampf(c.shift_rpm, out.cvt_engage_rpm, out.redline_rpm);
    out.top_speed_mps = dt_eng::clampf(c.top_speed_mps, 1.5f, 80.0f);
    out.max_boost_psi = dt_eng::clampf(c.max_boost_psi, 0.0f, 45.0f);
    out.turbo_spool_rate = dt_eng::clampf(c.turbo_spool_rate, 1.0f, 16.0f);
    out.spool_up_rate = dt_eng::clampf(c.spool_up_rate, 1.5f, 25.0f);
    out.engine_brake_rate = dt_eng::clampf(c.engine_brake_rate, 1.0f, 12.0f);
    out.has_cvt = (c.has_cvt != 0u);
    out.has_turbo = (c.has_turbo != 0u);
    out.drivetrain = (c.drivetrain_kind <= 2u)
        ? static_cast<dt_eng::DrivetrainMode>(c.drivetrain_kind)
        : dt_eng::DrivetrainMode::Cvt;
    int32_t ng = static_cast<int32_t>(c.num_gears);
    if (ng < 1) ng = 1;
    if (ng > 6) ng = 6;
    out.num_gears = ng;
    for (int i = 0; i < 6; ++i) {
        out.gear_ratios[i] = (c.gear_ratios[i] > 0.25f) ? c.gear_ratios[i] : 1.0f;
    }
    out.shift_up_frac = dt_eng::clampf(c.shift_up_frac, 0.70f, 0.98f);
    out.shift_cut_s = dt_eng::clampf(c.shift_cut_s, 0.05f, 0.50f);
    out.load_rpm_surge = dt_eng::clampf(c.load_rpm_surge, 0.0f, 1500.0f);
    if (c.contact_kind <= DT_ENG_CONTACT_NONE) {
        out.default_contact = static_cast<dt_eng::ContactKind>(c.contact_kind);
        if (out.default_contact != dt_eng::ContactKind::Auto) {
            out.running_gear = dt_eng::running_gear_for_contact(out.default_contact);
        }
    }
    return out;
}

inline void bind_bank_to_mixer(const EngineWavBank& bank, const dt_eng::EngineConfig& cfg, dt_audio::EngineAudioMixer& mixer) {
    mixer.idle_ext.clip = bank.idle_ext;
    mixer.idle_cab.clip = bank.idle_cab;
    mixer.mid_ext.clip = bank.mid_ext;
    mixer.mid_cab.clip = bank.mid_cab;
    mixer.high_ext.clip = bank.high_ext;
    mixer.high_cab.clip = bank.high_cab;
    mixer.overrun_ext.clip = bank.overrun_ext;
    mixer.overrun_cab.clip = bank.overrun_cab;
    mixer.turbo_ext.clip = bank.turbo_ext;
    mixer.turbo_cab.clip = bank.turbo_cab;
    mixer.cvt_ext.clip = bank.cvt_ext;
    mixer.cvt_cab.clip = bank.cvt_cab;
    mixer.bank_gravel_clip = bank.gravel;
    mixer.gravel_loop.set_clip_safe(bank.gravel);
    mixer.start_shot.clip = bank.start_shot;
    mixer.stop_shot.clip = bank.stop_shot;
    mixer.bov_shot.clip = bank.bov_shot;
    mixer.limiter_shot.clip = bank.limiter_shot;
    mixer.idle_anchor_rpm = cfg.idle_rpm;
    mixer.mid_anchor_rpm = cfg.mid_anchor_rpm;
    mixer.high_anchor_rpm = cfg.high_anchor_rpm;
    mixer.overrun_anchor_rpm = 0.5f * (cfg.mid_anchor_rpm + cfg.high_anchor_rpm);
}

inline void bind_undercarriage_to_mixer(const dt_audio::WavClip clips[dt_audio::EngineAudioMixer::kUndercarriageSlots],
                                        dt_audio::EngineAudioMixer& mixer) {
    for (uint32_t i = 1u; i < dt_audio::EngineAudioMixer::kUndercarriageSlots; ++i) {
        mixer.undercarriage_clips[i] = clips[i];
    }
}

inline bool mixer_has_active_output(const dt_audio::EngineAudioMixer& m) {
    auto lv = [](const dt_audio::LoopVoice& v) {
        return v.clip.samples != nullptr && (v.gain > 0.0005f || v.cur_gain > 0.0005f);
    };
    auto os = [](const dt_audio::OneShotVoice& v) {
        return (v.active && v.clip.samples != nullptr && v.gain > 0.0005f) ||
               (v.tail_fade > 0.0005f && v.tail_clip.samples != nullptr);
    };
    return lv(m.idle_ext) || lv(m.idle_cab) || lv(m.mid_ext) || lv(m.mid_cab) ||
           lv(m.high_ext) || lv(m.high_cab) || lv(m.overrun_ext) || lv(m.overrun_cab) ||
           lv(m.turbo_ext) || lv(m.turbo_cab) || lv(m.cvt_ext) || lv(m.cvt_cab) ||
           lv(m.gravel_loop) || lv(m.track_loop) ||
           os(m.start_shot) || os(m.stop_shot) || os(m.bov_shot) || os(m.limiter_shot);
}

struct EngineSoundSettings {
    float master_gain = 0.90f;
    uint32_t stock_mode = DT_ENG_STOCK_CUSTOM_ONLY;
    bool muted = false;
    dt_audio::LayerMixControls layer_mix{};
};

// Maps Dirt Town stock machine names to our built-in engine sound profiles
// (calibrated against shipped machines/*.toml RPM bands and gearboxes).
inline const char* match_stock_machine_profile(const char* stock_name) {
    if (!stock_name || !stock_name[0]) return nullptr;
    if (str_contains_ci(stock_name, "hauler") || str_contains_ci(stock_name, "hooklift")) return "hauler_diesel";
    if (str_contains_ci(stock_name, "dozer") || str_contains_ci(stock_name, "feeder")) return "dozer_diesel";
    if (str_contains_ci(stock_name, "excavator") || str_contains_ci(stock_name, "crusher") || str_contains_ci(stock_name, "screener"))
        return "excavator_diesel";
    if (str_contains_ci(stock_name, "loader") || str_contains_ci(stock_name, "compactor")) return "medium_loader";
    if (str_contains_ci(stock_name, "tractor")) return "tractor_diesel";
    if (str_contains_ci(stock_name, "truck")) return "truck_v8";
    if (str_contains_ci(stock_name, "bandvagn")) return "bandvagn_v6";
    if (str_contains_ci(stock_name, "dirtbike")) return "dirtbike_2t";
    if (str_contains_ci(stock_name, "snowmobile")) return "snowmobile_2t";
    return nullptr;
}

/* Computes Dirt Town equal-power stereo pan in [-kStereoPanWidth, +kStereoPanWidth] from
 * camera yaw (camera right = (cos(yaw), 0, sin(yaw))) and relative world XZ offset. */
inline float compute_stereo_pan(float dx, float dz, float listener_yaw, bool cab_camera) {
    if (cab_camera) return 0.0f;
    if (!dt_eng::isfinite_f(dx) || !dt_eng::isfinite_f(dz) || !dt_eng::isfinite_f(listener_yaw))
        return 0.0f;
    const float horiz_sq = dx * dx + dz * dz;
    if (horiz_sq < 0.0225f) return 0.0f; // < 0.15 m: centered
    const float inv_h = 1.0f / dt_eng::sqrtf_fast(horiz_sq + 0.25f);
    const float rx = dt_eng::cosf_fast(listener_yaw);
    const float rz = dt_eng::sinf_fast(listener_yaw);
    const float dot_r = dt_eng::clampf((dx * rx + dz * rz) * inv_h, -1.0f, 1.0f);
    return dot_r * kStereoPanWidth;
}

/* Computes clamped Doppler pitch ratio [0.88, 1.12] from listener & voice velocities. */
inline float compute_doppler_ratio(
    const float voice_pos[3],
    const float voice_vel[3],
    const float listener_pos[3],
    const float listener_vel[3],
    bool cab_camera
) {
    if (cab_camera) return 1.0f;
    const float dx = voice_pos[0] - listener_pos[0];
    const float dy = voice_pos[1] - listener_pos[1];
    const float dz = voice_pos[2] - listener_pos[2];
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!dt_eng::isfinite_f(d2) || d2 < 0.0625f) return 1.0f;
    const float inv_d = 1.0f / dt_eng::sqrtf_fast(d2);
    const float rvx = voice_vel[0] - listener_vel[0];
    const float rvy = voice_vel[1] - listener_vel[1];
    const float rvz = voice_vel[2] - listener_vel[2];
    // Positive v_sep means moving apart (pitch drops); negative means approaching (pitch rises).
    const float v_sep = (rvx * dx + rvy * dy + rvz * dz) * inv_d;
    if (!dt_eng::isfinite_f(v_sep)) return 1.0f;
    const float denom = dt_eng::clampf(kSpeedOfSoundMps + v_sep, kSpeedOfSoundMps * 0.85f, kSpeedOfSoundMps * 1.15f);
    return dt_eng::clampf(kSpeedOfSoundMps / denom, kDopplerMinRatio, kDopplerMaxRatio);
}

/* Computes stock engine voice gain scale for CustomOnly / Blend / Replace modes. */
inline float stock_voice_gain_multiplier(uint32_t stock_mode, bool has_mirror_voice) {
    if (!has_mirror_voice) return 1.0f;
    if (stock_mode == DT_ENG_STOCK_CUSTOM_ONLY) return 1.0f;
    if (stock_mode == DT_ENG_STOCK_BLEND) return 0.55f;
    if (stock_mode == DT_ENG_STOCK_REPLACE) return 0.0f;
    return 1.0f;
}

struct EngineVoicePool {
    // Calibrates the 48 kHz mono engine mix to Dirt Town's stock heavy equipment (audio.toml
    // engine*vehicle gain + mono-to-stereo +3 dB) before applying live Settings::volume.
    static constexpr float kEngineMixTrim = 0.28f;
    static constexpr float kDefaultGameVolume = 0.70f;

    EngineProfileEntry profiles[kMaxEngineProfiles]{};
    uint32_t profile_count = 0u;
    uint32_t bank_request_mask = 0u; // Atomic bitmask of owner profile indices queued for async WAV load
    uint32_t loader_shutdown = 0u;   // Atomic flag stopping background WAV loader cleanly on destroy
    dt_audio::WavClip undercarriage_clips[dt_audio::EngineAudioMixer::kUndercarriageSlots]{};
    uint32_t undercarriage_loaded = 0u; // Published with __ATOMIC_RELEASE once shared undercarriage WAVs load

    EngineVoiceSlot voices[kMaxEngineVoices]{};
    uint32_t next_generation = 1u;

    float listener_pos[3] = {0.0f, 0.0f, 0.0f};
    float prev_listener_pos[3] = {0.0f, 0.0f, 0.0f};
    float listener_vel[3] = {0.0f, 0.0f, 0.0f};
    float listener_yaw = 0.0f;
    bool has_prev_listener = false;
    EngineSoundSettings settings{};
    float game_master_volume = kDefaultGameVolume;
    float smoothed_master_gain = 0.0f;
    bool runtime_muted = false;
    int16_t last_out_l = 0;
    int16_t last_out_r = 0;

    // Scratch buffers live in object (.bss when static) to keep Win64 stack frames < 4 KiB
    float voice_float_scratch[1024]{};
    float mix_accum_l[1024]{};
    float mix_accum_r[1024]{};
    int16_t stereo_pcm_scratch[2048]{};

    void set_listener_pose(float x, float y, float z, float yaw, float dt) {
        if (!dt_eng::isfinite_f(x) || !dt_eng::isfinite_f(y) || !dt_eng::isfinite_f(z)) return;
        const float safe_yaw = dt_eng::isfinite_f(yaw) ? yaw : listener_yaw;
        const float safe_dt = dt_eng::clampf(dt, 0.0f, 0.05f);
        if (!has_prev_listener) {
            listener_pos[0] = prev_listener_pos[0] = x;
            listener_pos[1] = prev_listener_pos[1] = y;
            listener_pos[2] = prev_listener_pos[2] = z;
            listener_vel[0] = listener_vel[1] = listener_vel[2] = 0.0f;
            listener_yaw = safe_yaw;
            has_prev_listener = true;
            return;
        }
        const float dx = x - prev_listener_pos[0];
        const float dy = y - prev_listener_pos[1];
        const float dz = z - prev_listener_pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (!dt_eng::isfinite_f(d2) || d2 > kTeleportThresholdM * kTeleportThresholdM) {
            listener_vel[0] = listener_vel[1] = listener_vel[2] = 0.0f;
        } else if (safe_dt > 1e-4f) {
            const float inv_dt = 1.0f / safe_dt;
            listener_vel[0] = dt_eng::exp_smooth(listener_vel[0], dx * inv_dt, 12.0f, safe_dt);
            listener_vel[1] = dt_eng::exp_smooth(listener_vel[1], dy * inv_dt, 12.0f, safe_dt);
            listener_vel[2] = dt_eng::exp_smooth(listener_vel[2], dz * inv_dt, 12.0f, safe_dt);
        }
        prev_listener_pos[0] = listener_pos[0] = x;
        prev_listener_pos[1] = listener_pos[1] = y;
        prev_listener_pos[2] = listener_pos[2] = z;
        listener_yaw = safe_yaw;
    }

    void reset_listener_velocity() {
        has_prev_listener = false;
        listener_vel[0] = listener_vel[1] = listener_vel[2] = 0.0f;
    }

    void set_undercarriage_clip(dt_eng::ContactKind kind, const dt_audio::WavClip& clip) {
        const uint32_t idx = static_cast<uint32_t>(kind);
        if (idx < 1u || idx >= dt_audio::EngineAudioMixer::kUndercarriageSlots) return;
        undercarriage_clips[idx] = clip;
        if (clip.samples && clip.count >= 2u) {
            __atomic_store_n(&undercarriage_loaded, 1u, __ATOMIC_RELEASE);
        }
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use) {
                voices[i].mixer.set_undercarriage_clip(kind, clip);
            }
        }
    }

    // Worker-safe publication of shared undercarriage WAVs without touching live voice mixers off-thread.
    void publish_undercarriage_clips_worker(const dt_audio::WavClip clips[dt_audio::EngineAudioMixer::kUndercarriageSlots]) {
        bool any = false;
        for (uint32_t i = 1u; i < dt_audio::EngineAudioMixer::kUndercarriageSlots; ++i) {
            undercarriage_clips[i] = clips[i];
            if (clips[i].samples && clips[i].count >= 2u) any = true;
        }
        if (any) {
            __atomic_store_n(&undercarriage_loaded, 1u, __ATOMIC_RELEASE);
        }
    }

    void apply_layer_mix_to_voice(EngineVoiceSlot& v) const {
        v.mixer.layer_ctrl.master_gain = 1.0f;
        v.mixer.layer_ctrl.combustion_gain = dt_eng::clampf(settings.layer_mix.combustion_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.overrun_gain = dt_eng::clampf(settings.layer_mix.overrun_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.turbo_gain = dt_eng::clampf(settings.layer_mix.turbo_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.cvt_gain = dt_eng::clampf(settings.layer_mix.cvt_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.gravel_gain = dt_eng::clampf(settings.layer_mix.gravel_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.track_gain = dt_eng::clampf(settings.layer_mix.track_gain, 0.0f, 2.0f);
        v.mixer.layer_ctrl.shots_gain = dt_eng::clampf(settings.layer_mix.shots_gain, 0.0f, 2.0f);
    }

    void set_track_gain(float gain) {
        settings.layer_mix.track_gain = dt_eng::clampf(gain, 0.0f, 2.0f);
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use) apply_layer_mix_to_voice(voices[i]);
        }
    }

    float get_track_gain() const {
        return settings.layer_mix.track_gain;
    }

    void set_layer_mix(const DtEngineLayerMix& mix) {
        settings.layer_mix.combustion_gain = dt_eng::clampf(mix.combustion_gain, 0.0f, 2.0f);
        settings.layer_mix.overrun_gain = dt_eng::clampf(mix.overrun_gain, 0.0f, 2.0f);
        settings.layer_mix.turbo_gain = dt_eng::clampf(mix.turbo_gain, 0.0f, 2.0f);
        settings.layer_mix.cvt_gain = dt_eng::clampf(mix.cvt_gain, 0.0f, 2.0f);
        settings.layer_mix.gravel_gain = dt_eng::clampf(mix.gravel_gain, 0.0f, 2.0f);
        settings.layer_mix.shots_gain = dt_eng::clampf(mix.shots_gain, 0.0f, 2.0f);
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use) apply_layer_mix_to_voice(voices[i]);
        }
    }

    DtEngineLayerMix get_layer_mix() const {
        DtEngineLayerMix out{};
        out.combustion_gain = settings.layer_mix.combustion_gain;
        out.overrun_gain = settings.layer_mix.overrun_gain;
        out.turbo_gain = settings.layer_mix.turbo_gain;
        out.cvt_gain = settings.layer_mix.cvt_gain;
        out.gravel_gain = settings.layer_mix.gravel_gain;
        out.shots_gain = settings.layer_mix.shots_gain;
        return out;
    }

    static uint32_t make_handle(uint32_t slot, uint32_t gen) {
        return ((gen & 0xFFFFu) << 8) | ((slot + 1u) & 0xFFu);
    }

    static bool decode_handle(uint32_t handle, uint32_t& out_slot, uint32_t& out_gen) {
        const uint32_t s = (handle & 0xFFu);
        if (s == 0u || s > kMaxEngineVoices) return false;
        out_slot = s - 1u;
        out_gen = (handle >> 8) & 0xFFFFu;
        return out_gen != 0u;
    }

    void init_custom_only_pool() {
        profile_count = 0u;
        __atomic_store_n(&bank_request_mask, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&loader_shutdown, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&undercarriage_loaded, 0u, __ATOMIC_RELAXED);
        for (uint32_t i = 0; i < dt_audio::EngineAudioMixer::kUndercarriageSlots; ++i) {
            undercarriage_clips[i] = dt_audio::WavClip{};
        }
        for (uint32_t i = 0; i < kMaxEngineProfiles; ++i) {
            profiles[i] = EngineProfileEntry{};
        }
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            voices[i] = EngineVoiceSlot{};
        }
        settings.stock_mode = DT_ENG_STOCK_CUSTOM_ONLY;
    }

    void init_builtin_profiles() {
        profile_count = 0u;
        __atomic_store_n(&bank_request_mask, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&loader_shutdown, 0u, __ATOMIC_RELAXED);
        for (uint32_t i = 0; i < kMaxEngineProfiles; ++i) {
            profiles[i] = EngineProfileEntry{};
        }
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            voices[i] = EngineVoiceSlot{};
        }

        auto add = [&](const char* id, const dt_eng::EngineConfig& cfg, const char* shared_bank_id = "") {
            if (profile_count >= kMaxEngineProfiles) return;
            auto& e = profiles[profile_count++];
            str_copy(e.id, sizeof(e.id), id);
            if (shared_bank_id && shared_bank_id[0]) {
                str_copy(e.bank_dir, sizeof(e.bank_dir), shared_bank_id);
            }
            e.cfg = cfg;
            e.valid = true;
            e.is_custom = false;
        };

        // 0: utv_turbo_i3 (Sport UTV / Baja Buggy)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 1150.0f; c.mid_anchor_rpm = 3600.0f; c.high_anchor_rpm = 7200.0f; c.redline_rpm = 8100.0f;
            c.crank_rpm = 430.0f; c.cvt_engage_rpm = 2150.0f; c.cvt_shift_rpm = 6800.0f; c.top_speed_mps = 35.0f;
            c.max_boost_psi = 15.5f; c.turbo_spool_rate = 6.2f; c.spool_up_rate = 10.5f; c.engine_brake_rate = 3.4f;
            c.has_cvt = true; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::Cvt; c.num_gears = 1;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::OffroadTires;
            add("utv_turbo_i3", c);
        }
        // 1: utv_vtwin
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 1100.0f; c.mid_anchor_rpm = 3200.0f; c.high_anchor_rpm = 6400.0f; c.redline_rpm = 7200.0f;
            c.crank_rpm = 380.0f; c.cvt_engage_rpm = 1900.0f; c.cvt_shift_rpm = 5900.0f; c.top_speed_mps = 29.0f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 8.6f; c.engine_brake_rate = 3.6f;
            c.has_cvt = true; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::Cvt; c.num_gears = 1;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::OffroadTires;
            add("utv_vtwin", c);
        }
        // 2: hauler_diesel (4-speed powershift matching hauler.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 680.0f; c.mid_anchor_rpm = 1380.0f; c.high_anchor_rpm = 2050.0f; c.redline_rpm = 2150.0f;
            c.crank_rpm = 250.0f; c.cvt_engage_rpm = 1480.0f; c.cvt_shift_rpm = 2020.0f; c.top_speed_mps = 14.5f;
            c.max_boost_psi = 26.0f; c.turbo_spool_rate = 3.4f; c.spool_up_rate = 4.8f; c.engine_brake_rate = 2.6f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 4; c.gear_ratios[0] = 6.0f; c.gear_ratios[1] = 3.4f; c.gear_ratios[2] = 2.0f; c.gear_ratios[3] = 1.1f;
            c.shift_up_frac = 0.91f; c.shift_cut_s = 0.24f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::HeavyTires;
            add("hauler_diesel", c);
        }
        // 3: dozer_diesel (Hydrostatic load-sense +500 RPM matching dozer.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 820.0f; c.mid_anchor_rpm = 1450.0f; c.high_anchor_rpm = 2150.0f; c.redline_rpm = 2250.0f;
            c.crank_rpm = 270.0f; c.cvt_engage_rpm = 1680.0f; c.cvt_shift_rpm = 2200.0f; c.top_speed_mps = 3.4f;
            c.max_boost_psi = 22.0f; c.turbo_spool_rate = 4.2f; c.spool_up_rate = 5.4f; c.engine_brake_rate = 3.2f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::HydrostaticGovernor;
            c.num_gears = 2; c.gear_ratios[0] = 2.2f; c.gear_ratios[1] = 1.2f; c.load_rpm_surge = 500.0f;
            c.running_gear = dt_eng::RunningGear::Tracks; c.default_contact = dt_eng::ContactKind::SteelTracks;
            add("dozer_diesel", c);
        }
        // 4: excavator_diesel (Hydrostatic governor +420 RPM matching excavator.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 900.0f; c.mid_anchor_rpm = 1460.0f; c.high_anchor_rpm = 1880.0f; c.redline_rpm = 1950.0f;
            c.crank_rpm = 280.0f; c.cvt_engage_rpm = 1480.0f; c.cvt_shift_rpm = 1900.0f; c.top_speed_mps = 3.7f;
            c.max_boost_psi = 19.0f; c.turbo_spool_rate = 4.8f; c.spool_up_rate = 6.2f; c.engine_brake_rate = 3.4f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::HydrostaticGovernor;
            c.num_gears = 2; c.gear_ratios[0] = 2.0f; c.gear_ratios[1] = 1.2f; c.load_rpm_surge = 420.0f;
            c.running_gear = dt_eng::RunningGear::Tracks; c.default_contact = dt_eng::ContactKind::SteelTracks;
            add("excavator_diesel", c);
        }
        // 5: medium_loader (4-speed powershift matching medium_loader.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 720.0f; c.mid_anchor_rpm = 1250.0f; c.high_anchor_rpm = 1950.0f; c.redline_rpm = 2050.0f;
            c.crank_rpm = 265.0f; c.cvt_engage_rpm = 1480.0f; c.cvt_shift_rpm = 1950.0f; c.top_speed_mps = 14.0f;
            c.max_boost_psi = 21.0f; c.turbo_spool_rate = 5.0f; c.spool_up_rate = 5.8f; c.engine_brake_rate = 2.9f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 4; c.gear_ratios[0] = 6.75f; c.gear_ratios[1] = 3.37f; c.gear_ratios[2] = 1.81f; c.gear_ratios[3] = 1.1f;
            c.shift_up_frac = 0.91f; c.shift_cut_s = 0.22f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::HeavyTires;
            add("medium_loader", c);
        }
        // 6: truck_v8 (3-speed V8 matching truck.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 760.0f; c.mid_anchor_rpm = 2000.0f; c.high_anchor_rpm = 4100.0f; c.redline_rpm = 4600.0f;
            c.crank_rpm = 320.0f; c.cvt_engage_rpm = 1050.0f; c.cvt_shift_rpm = 4300.0f; c.top_speed_mps = 28.0f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 6.8f; c.engine_brake_rate = 2.9f;
            c.has_cvt = false; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 3; c.gear_ratios[0] = 4.0f; c.gear_ratios[1] = 2.4f; c.gear_ratios[2] = 1.5f;
            c.shift_up_frac = 0.93f; c.shift_cut_s = 0.17f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::OffroadTires;
            add("truck_v8", c);
        }
        // 7: bandvagn_v6 (3-speed V6 matching bandvagn.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 860.0f; c.mid_anchor_rpm = 2100.0f; c.high_anchor_rpm = 4100.0f; c.redline_rpm = 4550.0f;
            c.crank_rpm = 340.0f; c.cvt_engage_rpm = 2150.0f; c.cvt_shift_rpm = 4200.0f; c.top_speed_mps = 21.6f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 7.4f; c.engine_brake_rate = 3.1f;
            c.has_cvt = false; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 3; c.gear_ratios[0] = 3.5f; c.gear_ratios[1] = 2.0f; c.gear_ratios[2] = 1.1f;
            c.shift_up_frac = 0.92f; c.shift_cut_s = 0.18f;
            c.running_gear = dt_eng::RunningGear::Tracks; c.default_contact = dt_eng::ContactKind::RubberTracks;
            add("bandvagn_v6", c);
        }
        // 8: dirtbike_2t (6-speed 2-stroke single matching dirtbike.toml gear_speeds [11,15,19.5,24,28,33])
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 1400.0f; c.mid_anchor_rpm = 4000.0f; c.high_anchor_rpm = 7500.0f; c.redline_rpm = 8000.0f;
            c.crank_rpm = 520.0f; c.cvt_engage_rpm = 2100.0f; c.cvt_shift_rpm = 7600.0f; c.top_speed_mps = 33.0f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 14.5f; c.engine_brake_rate = 4.6f;
            c.has_cvt = false; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 6;
            c.gear_ratios[0] = 3.00f; c.gear_ratios[1] = 2.20f; c.gear_ratios[2] = 1.69f;
            c.gear_ratios[3] = 1.38f; c.gear_ratios[4] = 1.18f; c.gear_ratios[5] = 1.00f;
            c.shift_up_frac = 0.92f; c.shift_cut_s = 0.10f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::MotoTires;
            add("dirtbike_2t", c);
        }
        // 9: snowmobile_2t (2-stroke twin CVT matching snowmobile.toml)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 1500.0f; c.mid_anchor_rpm = 4200.0f; c.high_anchor_rpm = 7600.0f; c.redline_rpm = 8300.0f;
            c.crank_rpm = 500.0f; c.cvt_engage_rpm = 3200.0f; c.cvt_shift_rpm = 7400.0f; c.top_speed_mps = 34.0f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 13.5f; c.engine_brake_rate = 4.4f;
            c.has_cvt = true; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::Cvt; c.num_gears = 1;
            c.running_gear = dt_eng::RunningGear::Tracks; c.default_contact = dt_eng::ContactKind::RubberTracks;
            c.surface_gain_scale = 0.85f;
            add("snowmobile_2t", c);
        }
        // 10: tractor_diesel (4-speed wheeled tractor matching tractor.toml / tractor_terror.toml; shares dozer_diesel WAV bank)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 800.0f; c.mid_anchor_rpm = 1480.0f; c.high_anchor_rpm = 2180.0f; c.redline_rpm = 2300.0f;
            c.crank_rpm = 260.0f; c.cvt_engage_rpm = 1200.0f; c.cvt_shift_rpm = 2180.0f; c.top_speed_mps = 10.5f;
            c.max_boost_psi = 16.0f; c.turbo_spool_rate = 4.5f; c.spool_up_rate = 6.2f; c.engine_brake_rate = 3.0f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 4;
            c.gear_ratios[0] = 2.40f; c.gear_ratios[1] = 1.65f; c.gear_ratios[2] = 1.15f; c.gear_ratios[3] = 0.80f;
            c.shift_up_frac = 0.91f; c.shift_cut_s = 0.20f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::HeavyTires;
            add("tractor_diesel", c, "dozer_diesel");
        }
        // 11: dirtbike_450_4t (5-speed 450cc 4-stroke motocross single thumper)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 2000.0f; c.mid_anchor_rpm = 5000.0f; c.high_anchor_rpm = 9600.0f; c.redline_rpm = 11200.0f;
            c.crank_rpm = 460.0f; c.cvt_engage_rpm = 2700.0f; c.cvt_shift_rpm = 10400.0f; c.top_speed_mps = 36.5f;
            c.max_boost_psi = 0.0f; c.turbo_spool_rate = 3.0f; c.spool_up_rate = 17.5f; c.engine_brake_rate = 5.8f;
            c.has_cvt = false; c.has_turbo = false; c.drivetrain = dt_eng::DrivetrainMode::PowershiftAuto;
            c.num_gears = 5;
            c.gear_ratios[0] = 2.45f; c.gear_ratios[1] = 1.92f; c.gear_ratios[2] = 1.54f;
            c.gear_ratios[3] = 1.26f; c.gear_ratios[4] = 1.04f;
            c.shift_up_frac = 0.93f; c.shift_cut_s = 0.08f;
            c.running_gear = dt_eng::RunningGear::Wheels; c.default_contact = dt_eng::ContactKind::MotoTires;
            c.surface_full_speed_mps = 24.0f; c.surface_gain_scale = 1.0f;
            add("dirtbike_450_4t", c);
        }
        // 12: dozer_liebherr_v8 (Heavy hydrostatic V8 turbo crawler dozer — chugging 800 RPM idle, cavernous muffler & breathy turbo wind-up)
        {
            dt_eng::EngineConfig c{};
            c.idle_rpm = 800.0f; c.mid_anchor_rpm = 1200.0f; c.high_anchor_rpm = 1560.0f; c.redline_rpm = 1680.0f;
            c.crank_rpm = 225.0f; c.cvt_engage_rpm = 1340.0f; c.cvt_shift_rpm = 1560.0f; c.top_speed_mps = 3.4f;
            c.max_boost_psi = 26.0f; c.turbo_spool_rate = 1.55f; c.spool_up_rate = 3.4f; c.engine_brake_rate = 2.4f;
            c.has_cvt = false; c.has_turbo = true; c.drivetrain = dt_eng::DrivetrainMode::HydrostaticGovernor;
            c.num_gears = 2; c.gear_ratios[0] = 2.2f; c.gear_ratios[1] = 1.2f;
            c.shift_up_frac = 0.94f; c.shift_cut_s = 0.16f; c.load_rpm_surge = 155.0f;
            c.running_gear = dt_eng::RunningGear::Tracks; c.default_contact = dt_eng::ContactKind::SteelTracks;
            c.surface_full_speed_mps = 2.6f; c.surface_gain_scale = 0.92f;
            add("dozer_liebherr_v8", c);
        }
    }

    int32_t find_profile_index(const char* profile_id) const {
        if (!profile_id || !profile_id[0]) return -1;
        for (uint32_t i = 0; i < profile_count; ++i) {
            if (profiles[i].valid && str_eq(profiles[i].id, profile_id))
                return static_cast<int32_t>(i);
        }
        return -1;
    }

    /* Resolve alias built-in profiles (e.g. tractor_diesel -> dozer_diesel) to their owning WAV bank index. */
    int32_t resolve_bank_owner_index(uint32_t pidx) const {
        if (pidx >= profile_count || !profiles[pidx].valid) return -1;
        const auto& p = profiles[pidx];
        if (!p.is_custom && p.bank_dir[0] != '\0') {
            const int32_t donor = find_profile_index(p.bank_dir);
            if (donor >= 0) return donor;
        }
        return static_cast<int32_t>(pidx);
    }

    BankLoadState profile_bank_state(uint32_t pidx) const {
        const int32_t owner = resolve_bank_owner_index(pidx);
        if (owner < 0) return kBankFailed;
        const uint32_t st = __atomic_load_n(&profiles[owner].load_state, __ATOMIC_ACQUIRE);
        if (st == kBankUnloaded && profiles[owner].bank.loaded)
            return kBankLoaded; // Backwards-compatible direct single-thread bank load in tests
        return static_cast<BankLoadState>(st);
    }

    bool profile_bank_is_ready(uint32_t pidx) const {
        return profile_bank_state(pidx) == kBankLoaded;
    }

    /* Queue an on-demand async WAV load for profile `pidx` (resolving aliases to their donor bank).
     * Returns true ONLY when this call transitioned Unloaded -> Loading and enqueued a new job. */
    bool request_profile_bank_load(uint32_t pidx, uint32_t* out_owner_idx = nullptr) {
        const int32_t owner = resolve_bank_owner_index(pidx);
        if (owner < 0 || static_cast<uint32_t>(owner) >= kMaxEngineProfiles) return false;
        const uint32_t uowner = static_cast<uint32_t>(owner);
        if (out_owner_idx) *out_owner_idx = uowner;
        auto& op = profiles[uowner];
        if (op.is_custom && op.bank_dir[0] == '\0') return false;
        uint32_t expected = kBankUnloaded;
        if (!__atomic_compare_exchange_n(&op.load_state, &expected, kBankLoading, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return false;
        }
        if (op.bank.loaded) {
            __atomic_store_n(&op.load_state, kBankLoaded, __ATOMIC_RELEASE);
            return false;
        }
        __atomic_fetch_or(&bank_request_mask, 1u << uowner, __ATOMIC_RELEASE);
        return true;
    }

    bool has_pending_bank_requests() const {
        return __atomic_load_n(&bank_request_mask, __ATOMIC_ACQUIRE) != 0u;
    }

    /* Background worker: pop the lowest queued owner profile index, or -1 if none pending. */
    int32_t pop_next_bank_request() {
        for (;;) {
            uint32_t mask = __atomic_load_n(&bank_request_mask, __ATOMIC_ACQUIRE);
            if (mask == 0u) return -1;
            const uint32_t idx = static_cast<uint32_t>(__builtin_ctz(mask));
            const uint32_t next = mask & ~(1u << idx);
            if (__atomic_compare_exchange_n(&bank_request_mask, &mask, next, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                return static_cast<int32_t>(idx);
            }
        }
    }

    /* Background worker: publish Loaded or Failed after populating profiles[owner_idx].bank. */
    void publish_bank_load_result(uint32_t owner_idx, bool ok) {
        if (owner_idx >= kMaxEngineProfiles) return;
        if (!ok) profiles[owner_idx].bank.loaded = false;
        __atomic_store_n(&profiles[owner_idx].load_state, ok ? kBankLoaded : kBankFailed, __ATOMIC_RELEASE);
    }

    void request_loader_shutdown() {
        __atomic_store_n(&loader_shutdown, 1u, __ATOMIC_RELEASE);
    }

    bool is_loader_shutting_down() const {
        return __atomic_load_n(&loader_shutdown, __ATOMIC_ACQUIRE) != 0u;
    }

    uint32_t count_loaded_banks() const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < profile_count; ++i) {
            if (profiles[i].valid && profile_bank_is_ready(i)) ++n;
        }
        return n;
    }

    bool register_custom_profile(const char* profile_id, const char* bank_dir, const DtEngineVoiceConfig& cfg,
                                 const EngineWavBank* preloaded_bank = nullptr) {
        if (!profile_id || !profile_id[0])
            return false;
        const int32_t existing = find_profile_index(profile_id);
        if (existing >= 0) {
            auto& e = profiles[existing];
            const uint32_t st = __atomic_load_n(&e.load_state, __ATOMIC_ACQUIRE);
            const bool already_loaded = (st == kBankLoaded) || (st == kBankUnloaded && e.bank.loaded);
            // Allow upgrading an existing unloaded profile when a valid loaded bank arrives later,
            // or when a placeholder without bank_dir receives its directory for lazy loading.
            if (!already_loaded && st == kBankUnloaded) {
                const bool has_preloaded = (preloaded_bank && preloaded_bank->loaded);
                const bool upgrades_dir = (e.bank_dir[0] == '\0' && bank_dir && bank_dir[0] != '\0');
                if (has_preloaded || upgrades_dir) {
                    str_copy(e.bank_dir, sizeof(e.bank_dir), bank_dir ? bank_dir : "");
                    e.cfg = make_cfg_from_c(cfg);
                    if (has_preloaded) {
                        e.bank = *preloaded_bank;
                        __atomic_store_n(&e.load_state, kBankLoaded, __ATOMIC_RELEASE);
                        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
                            if (voices[i].in_use && voices[i].profile_index == static_cast<uint32_t>(existing)) {
                                voices[i].sim.cfg = e.cfg;
                                bind_bank_to_mixer(e.bank, e.cfg, voices[i].mixer);
                            }
                        }
                    } else {
                        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
                            if (voices[i].in_use && voices[i].profile_index == static_cast<uint32_t>(existing)) {
                                voices[i].sim.cfg = e.cfg;
                            }
                        }
                    }
                    return true;
                }
            }
            return false;
        }
        if (profile_count >= kMaxEngineProfiles)
            return false;
        auto& e = profiles[profile_count++];
        str_copy(e.id, sizeof(e.id), profile_id);
        str_copy(e.bank_dir, sizeof(e.bank_dir), bank_dir ? bank_dir : "");
        e.cfg = make_cfg_from_c(cfg);
        if (preloaded_bank && preloaded_bank->loaded) {
            e.bank = *preloaded_bank;
            __atomic_store_n(&e.load_state, kBankLoaded, __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&e.load_state, kBankUnloaded, __ATOMIC_RELEASE);
        }
        e.valid = true;
        e.is_custom = true;
        return true;
    }

    uint32_t acquire_voice(const char* profile_id, bool is_stock_mirror = false, uintptr_t stock_key = 0u) {
        const int32_t pidx = find_profile_index(profile_id);
        if (pidx < 0) return 0u;
        const int32_t owner = resolve_bank_owner_index(static_cast<uint32_t>(pidx));
        const bool bank_ready = (owner >= 0) && profile_bank_is_ready(static_cast<uint32_t>(pidx));
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (!voices[i].in_use) {
                auto& v = voices[i];
                v = EngineVoiceSlot{};
                v.in_use = true;
                v.active = true;
                v.is_stock_mirror = is_stock_mirror;
                v.stock_machine_key = stock_key;
                v.doppler_ratio = 1.0f;
                v.generation = next_generation++;
                if (next_generation == 0u || next_generation > 0xFFFFu) next_generation = 1u;
                v.profile_index = static_cast<uint32_t>(pidx);
                v.sim.cfg = profiles[pidx].cfg;
                v.sim.reset(true);
                v.mixer.reset_voices();
                apply_layer_mix_to_voice(v);
                if (bank_ready) {
                    bind_bank_to_mixer(profiles[owner].bank, profiles[pidx].cfg, v.mixer);
                }
                if (__atomic_load_n(&undercarriage_loaded, __ATOMIC_ACQUIRE) != 0u) {
                    bind_undercarriage_to_mixer(undercarriage_clips, v.mixer);
                }
                return make_handle(i, v.generation);
            }
        }
        return 0u;
    }

    void release_voice(uint32_t handle) {
        uint32_t slot = 0u, gen = 0u;
        if (!decode_handle(handle, slot, gen)) return;
        if (voices[slot].in_use && voices[slot].generation == gen) {
            voices[slot].mixer.reset_voices();
            voices[slot].in_use = false;
            voices[slot].active = false;
            voices[slot].active_in_mix = false;
            voices[slot].stock_machine_key = 0u;
        }
    }

    bool set_voice_profile(uint32_t handle, const char* profile_id) {
        uint32_t slot = 0u, gen = 0u;
        if (!decode_handle(handle, slot, gen)) return false;
        auto& v = voices[slot];
        if (!v.in_use || v.generation != gen) return false;
        const int32_t pidx = find_profile_index(profile_id);
        if (pidx < 0) return false;
        v.profile_index = static_cast<uint32_t>(pidx);
        v.sim.cfg = profiles[pidx].cfg;
        const int32_t owner = resolve_bank_owner_index(static_cast<uint32_t>(pidx));
        if (owner >= 0 && profile_bank_is_ready(static_cast<uint32_t>(pidx))) {
            bind_bank_to_mixer(profiles[owner].bank, profiles[pidx].cfg, v.mixer);
        } else {
            // Clear stale clips from previous profile while new bank loads asynchronously.
            EngineWavBank empty{};
            bind_bank_to_mixer(empty, profiles[pidx].cfg, v.mixer);
            v.mixer.crank_env = 0.0f;
        }
        if (__atomic_load_n(&undercarriage_loaded, __ATOMIC_ACQUIRE) != 0u) {
            bind_undercarriage_to_mixer(undercarriage_clips, v.mixer);
        }
        return true;
    }

    void trigger_oneshot(uint32_t handle, uint32_t shot_kind, float strength) {
        uint32_t slot = 0u, gen = 0u;
        if (!decode_handle(handle, slot, gen)) return;
        auto& v = voices[slot];
        if (!v.in_use || v.generation != gen) return;
        const float s = dt_eng::clampf(strength, 0.1f, 1.0f);
        const float shots_g = dt_eng::clampf(settings.layer_mix.shots_gain, 0.0f, 2.0f);
        const float cab_atten = dt_eng::lerpf(1.0f, 0.78f, v.mixer.cab_blend);
        const float scale = s * shots_g * cab_atten;
        if (scale <= 0.0005f) return;
        const float dp = v.sim.cab_camera ? 1.0f : dt_eng::clampf(v.doppler_ratio, kDopplerMinRatio, kDopplerMaxRatio);
        switch (shot_kind) {
        case DT_ENG_SHOT_START:
            v.mixer.start_shot.trigger(0.88f * scale, 1.0f * dp);
            break;
        case DT_ENG_SHOT_STOP:
            v.mixer.stop_shot.trigger(0.82f * scale, 1.0f * dp);
            break;
        case DT_ENG_SHOT_BOV:
            v.mixer.bov_shot.trigger(0.75f * scale, (0.94f + 0.12f * s) * dp);
            break;
        case DT_ENG_SHOT_LIMITER:
            v.mixer.limiter_shot.trigger(0.78f * scale, 1.0f * dp);
            break;
        default:
            break;
        }
    }

    void update_voice(uint32_t handle, const DtEngineVoiceInput& in) {
        uint32_t slot = 0u, gen = 0u;
        if (!decode_handle(handle, slot, gen)) return;
        auto& v = voices[slot];
        if (!v.in_use || v.generation != gen) return;

        v.active = (in.active != 0u);
        const float dt = dt_eng::clampf(in.dt, 0.0f, 0.05f);
        if (dt_eng::isfinite_f(in.world_pos[0]) && dt_eng::isfinite_f(in.world_pos[1]) && dt_eng::isfinite_f(in.world_pos[2])) {
            v.world_pos[0] = in.world_pos[0];
            v.world_pos[1] = in.world_pos[1];
            v.world_pos[2] = in.world_pos[2];
        } else {
            v.world_pos[0] = listener_pos[0];
            v.world_pos[1] = listener_pos[1];
            v.world_pos[2] = listener_pos[2];
            v.has_prev_pos = false;
        }

        const bool in_cab = (in.cab_camera != 0u);
        if (!v.has_prev_pos || in_cab) {
            v.prev_world_pos[0] = v.world_pos[0];
            v.prev_world_pos[1] = v.world_pos[1];
            v.prev_world_pos[2] = v.world_pos[2];
            v.voice_vel[0] = v.voice_vel[1] = v.voice_vel[2] = 0.0f;
            v.doppler_ratio = 1.0f;
            v.has_prev_pos = !in_cab;
        } else {
            const float mdx = v.world_pos[0] - v.prev_world_pos[0];
            const float mdy = v.world_pos[1] - v.prev_world_pos[1];
            const float mdz = v.world_pos[2] - v.prev_world_pos[2];
            const float md2 = mdx * mdx + mdy * mdy + mdz * mdz;
            if (!dt_eng::isfinite_f(md2) || md2 > kTeleportThresholdM * kTeleportThresholdM) {
                v.voice_vel[0] = v.voice_vel[1] = v.voice_vel[2] = 0.0f;
                v.doppler_ratio = 1.0f;
            } else if (dt > 1e-4f) {
                const float inv_dt = 1.0f / dt;
                v.voice_vel[0] = dt_eng::exp_smooth(v.voice_vel[0], mdx * inv_dt, 12.0f, dt);
                v.voice_vel[1] = dt_eng::exp_smooth(v.voice_vel[1], mdy * inv_dt, 12.0f, dt);
                v.voice_vel[2] = dt_eng::exp_smooth(v.voice_vel[2], mdz * inv_dt, 12.0f, dt);
            }
            v.prev_world_pos[0] = v.world_pos[0];
            v.prev_world_pos[1] = v.world_pos[1];
            v.prev_world_pos[2] = v.world_pos[2];
        }

        const float dx = v.world_pos[0] - listener_pos[0];
        const float dy = v.world_pos[1] - listener_pos[1];
        const float dz = v.world_pos[2] - listener_pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        v.listener_dist_m = dt_eng::isfinite_f(d2) ? dt_eng::sqrtf_fast(d2) : 0.0f;
        v.stereo_pan = compute_stereo_pan(dx, dz, listener_yaw, in_cab);
        const float target_doppler = compute_doppler_ratio(v.world_pos, v.voice_vel, listener_pos, listener_vel, in_cab);
        v.doppler_ratio = dt_eng::clampf(
            dt_eng::exp_smooth(v.doppler_ratio, target_doppler, 10.0f, dt),
            kDopplerMinRatio,
            kDopplerMaxRatio
        );

        if (!v.active) return;

        dt_eng::EngineControls ctrl{};
        ctrl.throttle = dt_eng::clampf(in.throttle, 0.0f, 1.0f);
        ctrl.brake = dt_eng::clampf(in.brake, 0.0f, 1.0f);
        ctrl.external_load = dt_eng::clampf(in.external_load, 0.0f, 1.0f);
        ctrl.surface_gravel = dt_eng::clampf(in.surface_gravel, 0.0f, 1.0f);
        ctrl.gear = (in.gear_mode <= 3u) ? static_cast<dt_eng::GearMode>(in.gear_mode) : dt_eng::GearMode::High;
        ctrl.cab_camera = in_cab;
        ctrl.trig_ignition = (in.trig_ignition != 0u);
        ctrl.trig_bov = (in.trig_bov != 0u);
        ctrl.auto_start_on_throttle = (in.auto_start_on_throttle != 0u);
        ctrl.contact_override = (in.contact_kind <= DT_ENG_CONTACT_NONE)
            ? static_cast<dt_eng::ContactKind>(in.contact_kind)
            : dt_eng::ContactKind::Auto;

        const bool first_update = !v.has_received_update;
        v.has_received_update = true;
        if (in.running_hint) {
            if (!v.sim.running && !v.sim.cranking && !ctrl.trig_ignition) {
                v.sim.running = true;
                v.sim.rpm = dt_eng::maxf(v.sim.rpm, v.sim.cfg.idle_rpm);
            }
        } else if (!ctrl.trig_ignition && !ctrl.auto_start_on_throttle) {
            if (first_update) {
                // First update reports a cold/off vehicle: initialize cleanly at 0 RPM & silent
                // instead of coasting down from acquire_voice()'s default idle RPM.
                v.sim.reset(false);
                v.mixer.crank_env = 0.0f;
            } else if (v.sim.running || v.sim.cranking) {
                v.sim.running = false;
                v.sim.cranking = false;
                v.sim.crank_timer = 0.0f;
            }
        }

        // Keep per-voice mixer unattenuated so mix_pcm16_stereo applies uniform 1/d^2 rolloff ONCE across loops & one-shots.
        v.sim.listener_dist_m = 0.0f;
        v.sim.step(dt, ctrl);
        if (!v.sim.running && !v.sim.cranking && v.sim.rpm < 1.0f) {
            v.sim.rpm = 0.0f;
        }

        if (dt_eng::isfinite_f(in.override_rpm) && in.override_rpm > 1.0f && (v.sim.running || in.running_hint)) {
            v.sim.rpm = dt_eng::clampf(in.override_rpm, v.sim.cfg.idle_rpm * 0.6f, v.sim.cfg.redline_rpm * 1.08f);
        }
        if (dt_eng::isfinite_f(in.override_speed_mps) && in.override_speed_mps >= 0.0f) {
            v.sim.speed_mps = dt_eng::clampf(in.override_speed_mps, 0.0f, 120.0f);
        }

        // Bind clips cleanly with zero-click fade-in once on-demand async bank load completes.
        if (v.profile_index < profile_count && !v.mixer.idle_ext.clip.samples) {
            const int32_t owner = resolve_bank_owner_index(v.profile_index);
            if (owner >= 0 && profile_bank_is_ready(v.profile_index)) {
                bind_bank_to_mixer(profiles[owner].bank, profiles[v.profile_index].cfg, v.mixer);
                v.mixer.crank_env = 0.0f;
            }
        }
        if (__atomic_load_n(&undercarriage_loaded, __ATOMIC_ACQUIRE) != 0u
            && !v.mixer.undercarriage_clips[1].samples) {
            bind_undercarriage_to_mixer(undercarriage_clips, v.mixer);
        }

        apply_layer_mix_to_voice(v);
        v.mixer.doppler_pitch = v.doppler_ratio;
        v.mixer.update_params(v.sim, dt, settings.muted, ctrl.surface_gravel, false);
    }

    bool get_voice_telemetry(uint32_t handle, DtEngineVoiceTelemetry& out) const {
        uint32_t slot = 0u, gen = 0u;
        if (!decode_handle(handle, slot, gen)) return false;
        const auto& v = voices[slot];
        if (!v.in_use || v.generation != gen) return false;
        out.rpm = v.sim.rpm;
        out.speed_mps = v.sim.speed_mps;
        out.boost_psi = v.sim.boost_psi;
        out.engine_load = v.sim.engine_load;
        out.cvt_ratio = v.sim.cvt_ratio;
        out.current_gear = v.sim.current_gear;
        out.running = v.sim.running ? 1u : 0u;
        out.cranking = v.sim.cranking ? 1u : 0u;
        out.shift_cutting = (v.sim.shift_cut_timer > 0.0f) ? 1u : 0u;
        out.active_in_mix = v.active_in_mix ? 1u : 0u;
        return true;
    }

    uint32_t count_in_use_voices() const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use) ++n;
        }
        return n;
    }

    uint32_t count_mixed_voices() const {
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use && voices[i].active_in_mix) ++n;
        }
        return n;
    }

    bool has_active_output() const {
        if (settings.muted || runtime_muted) return false;
        const float safe_gvol = dt_eng::isfinite_f(game_master_volume)
            ? dt_eng::clampf(game_master_volume, 0.0f, 1.5f)
            : kDefaultGameVolume;
        if (dt_eng::clampf(settings.master_gain, 0.0f, 1.5f) * safe_gvol * kEngineMixTrim <= 0.0001f) {
            return false;
        }
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (!voices[i].in_use) continue;
            if (voices[i].cur_gain_l > 0.0002f || voices[i].cur_gain_r > 0.0002f) return true;
            if (!voices[i].active) continue;
            if (!mixer_has_active_output(voices[i].mixer)) continue;
            const float eff_d = voices[i].sim.cab_camera ? 0.0f : voices[i].listener_dist_m;
            if (eff_d <= 140.0f) return true;
        }
        return false;
    }

    /* Mix up to kMaxMixedVoices closest active voices into unquantized 32-bit stereo float
     * buffers (`out_l`, `out_r`, each `frames` samples) scaled by `smoothed_master_gain`, without
     * soft-limiting or PCM16 quantization so callers like vehicle-framework can sum engine audio
     * and spatial SFX in float and soft-limit ONCE on a single SDL3 AudioStream.
     * Returns true when active audio was mixed, or false when muted/silent (buffers zeroed). */
    bool mix_float_stereo(float* out_l, float* out_r, uint32_t frames) {
        if (!out_l || !out_r || frames == 0u) return false;
        if (frames > 1024u) frames = 1024u;

        const float safe_gvol = dt_eng::isfinite_f(game_master_volume)
            ? dt_eng::clampf(game_master_volume, 0.0f, 1.5f)
            : kDefaultGameVolume;
        const float mg = dt_eng::clampf(settings.master_gain, 0.0f, 1.5f) * safe_gvol * kEngineMixTrim;

        if (settings.muted || runtime_muted || mg <= 0.0001f) {
            for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
                voices[i].active_in_mix = false;
                voices[i].cur_gain_l = 0.0f;
                voices[i].cur_gain_r = 0.0f;
            }
            for (uint32_t f = 0; f < frames; ++f) {
                out_l[f] = 0.0f;
                out_r[f] = 0.0f;
            }
            smoothed_master_gain = 0.0f;
            return false;
        }

        // Build candidate list sorted by effective distance (cab voice gets 0.0 priority)
        uint32_t order[kMaxEngineVoices];
        float score[kMaxEngineVoices];
        uint32_t cand_n = 0u;

        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            voices[i].active_in_mix = false;
            if (!voices[i].in_use || !voices[i].active) continue;
            if (!mixer_has_active_output(voices[i].mixer)) continue;
            float eff_d = voices[i].sim.cab_camera ? 0.0f : voices[i].listener_dist_m;
            if (eff_d > 140.0f) continue; // Beyond audible range
            order[cand_n] = i;
            score[cand_n] = eff_d;
            ++cand_n;
        }

        // Insertion sort small list (<= 40 elements)
        for (uint32_t i = 1; i < cand_n; ++i) {
            uint32_t key_idx = order[i];
            float key_sc = score[i];
            uint32_t j = i;
            while (j > 0u && score[j - 1u] > key_sc) {
                order[j] = order[j - 1u];
                score[j] = score[j - 1u];
                --j;
            }
            order[j] = key_idx;
            score[j] = key_sc;
        }

        for (uint32_t f = 0; f < frames; ++f) {
            out_l[f] = 0.0f;
            out_r[f] = 0.0f;
        }

        const uint32_t mix_n = (cand_n < kMaxMixedVoices) ? cand_n : kMaxMixedVoices;
        for (uint32_t m = 0; m < mix_n; ++m) {
            voices[order[m]].active_in_mix = true;
        }

        // Mix active top-12 voices with per-sample pan/atten smoothing AND smoothly fade out
        // any recently deactivated/culled voices whose cur_gain_l/r has not yet reached zero.
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            auto& v = voices[i];
            const bool is_active_mix = v.in_use && v.active_in_mix;
            const bool is_fading_out = v.in_use && !is_active_mix &&
                                       (v.cur_gain_l > 0.0002f || v.cur_gain_r > 0.0002f);
            if (!is_active_mix && !is_fading_out) {
                v.cur_gain_l = 0.0f;
                v.cur_gain_r = 0.0f;
                continue;
            }

            float tgt_l = 0.0f;
            float tgt_r = 0.0f;
            if (is_active_mix) {
                // Distance rolloff: cab camera = 1.0, exterior = inverse-square smooth falloff
                const float d = v.sim.cab_camera ? 0.0f : dt_eng::maxf(0.0f, v.listener_dist_m - 3.0f);
                const float att = 1.0f / (1.0f + d * d * 0.0032f);

                // Recompute azimuth live in case listener_yaw changed after update_voice.
                const float dx = v.world_pos[0] - listener_pos[0];
                const float dz = v.world_pos[2] - listener_pos[2];
                const float pan = compute_stereo_pan(dx, dz, listener_yaw, v.sim.cab_camera);
                v.stereo_pan = pan;
                // Constant-power stereo law normalized so center (pan = 0) equals 1.0 per channel
                // (L^2 + R^2 = 2.0 across all azimuths, matching calibrated stereo output loudness).
                tgt_l = att * dt_eng::sqrtf_fast(dt_eng::clampf(1.0f - pan, 0.0f, 2.0f));
                tgt_r = att * dt_eng::sqrtf_fast(dt_eng::clampf(1.0f + pan, 0.0f, 2.0f));
            }

            v.mixer.render_float(voice_float_scratch, frames);
            float gl = v.cur_gain_l;
            float gr = v.cur_gain_r;
            for (uint32_t f = 0; f < frames; ++f) {
                gl += (tgt_l - gl) * 0.008f; // ~2.6 ms zipper-free stereo pan & cull ramp
                gr += (tgt_r - gr) * 0.008f;
                const float s = voice_float_scratch[f];
                out_l[f] += s * gl;
                out_r[f] += s * gr;
            }
            if (!is_active_mix && gl < 0.0002f && gr < 0.0002f) {
                gl = 0.0f;
                gr = 0.0f;
            }
            v.cur_gain_l = gl;
            v.cur_gain_r = gr;
        }

        for (uint32_t f = 0; f < frames; ++f) {
            // Smooth master gain (~3.5 ms @ 48 kHz) to avoid clicks on volume/mute changes.
            smoothed_master_gain += (mg - smoothed_master_gain) * 0.006f;
            out_l[f] *= smoothed_master_gain;
            out_r[f] *= smoothed_master_gain;
        }
        return true;
    }

    /* Select up to kMaxMixedVoices closest active voices (cab-occupied voices always win priority)
     * and mix into 48 kHz interleaved stereo PCM16 (2 * frames samples) with per-sample smoothed
     * equal-power 3D panning, smooth voice cull fade-out, single-stage float soft limiting & live game-volume sync. */
    void mix_pcm16_stereo(int16_t* out_interleaved, uint32_t frames) {
        if (!out_interleaved || frames == 0u) return;
        if (frames > 1024u) frames = 1024u;

        if (!mix_float_stereo(mix_accum_l, mix_accum_r, frames)) {
            for (uint32_t f = 0; f < frames * 2u; ++f) out_interleaved[f] = 0;
            last_out_l = 0;
            last_out_r = 0;
            return;
        }

        for (uint32_t f = 0; f < frames; ++f) {
            float xl = mix_accum_l[f];
            float xr = mix_accum_r[f];
            xl = xl / (1.0f + dt_eng::absf(xl) * 0.35f);
            xr = xr / (1.0f + dt_eng::absf(xr) * 0.35f);
            xl = dt_eng::clampf(xl, -0.98f, 0.98f);
            xr = dt_eng::clampf(xr, -0.98f, 0.98f);
            out_interleaved[f * 2u] = static_cast<int16_t>(xl * 32767.0f);
            out_interleaved[f * 2u + 1u] = static_cast<int16_t>(xr * 32767.0f);
        }
        last_out_l = out_interleaved[(frames - 1u) * 2u];
        last_out_r = out_interleaved[(frames - 1u) * 2u + 1u];
    }

    /* Mono downmix wrapper around mix_pcm16_stereo for mono diagnostic callers/tests. */
    void mix_pcm16(int16_t* out_pcm, uint32_t frames) {
        if (!out_pcm || frames == 0u) return;
        if (frames > 1024u) frames = 1024u;
        mix_pcm16_stereo(stereo_pcm_scratch, frames);
        for (uint32_t f = 0; f < frames; ++f) {
            const int32_t sum = static_cast<int32_t>(stereo_pcm_scratch[f * 2u]) +
                                static_cast<int32_t>(stereo_pcm_scratch[f * 2u + 1u]);
            out_pcm[f] = static_cast<int16_t>(sum / 2);
        }
    }

    void reset_stock_mirrors() {
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use && voices[i].is_stock_mirror) {
                voices[i].mixer.reset_voices();
                voices[i].in_use = false;
                voices[i].active = false;
                voices[i].active_in_mix = false;
                voices[i].stock_machine_key = 0u;
            }
        }
    }

    void stop_all_voices() {
        for (uint32_t i = 0; i < kMaxEngineVoices; ++i) {
            if (voices[i].in_use) {
                voices[i].mixer.reset_voices();
                voices[i].active_in_mix = false;
            }
        }
    }
};

} // namespace dt_eng_mod
