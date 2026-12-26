#pragma once
/* Dirt Town Engine Sounds Mod — Stock Audio Readiness & Fallback Control (stock_fallback.h)
 *
 * Engine-sounds-only freestanding C++20 header (shared between plugin_main.cpp and
 * host ASan+UBSan regression tests; keeps vehicle-framework's shared DSP headers byte-identical).
 *
 * Guarantees that stock engine audio and cab resonance are NEVER attenuated in Replace Stock
 * (or Blend) unless ALL of the following hold simultaneously:
 *   1. Mode is Replace Stock or Blend (never Off / API Only),
 *   2. The matched stock voice has an active, playable mirror voice in EngineVoicePool,
 *   3. That mirror voice's WAV bank is fully loaded and bound (never Unloaded/Loading/Failed),
 *   4. The replacement SDL3 playback stream is open, resumed, unmuted, actively pushing PCM,
 *      and confirmed draining (not failed, not paused/disconnected, not stalled).
 *
 * Thread ownership:
 *   - SdlOutputHealth & main BoundedLogGate: main thread only.
 *   - StockReadinessTable: single writer (main thread), lock-free wait-free reader (audio thread).
 *   - StockMixAttenuator: audio thread only (under Dirt Town's AudioManager mutex).
 */

#include "dt_engine_sounds_api.h"
#include "engine_voice_pool.h"

#include <stddef.h>
#include <stdint.h>

namespace dt_eng_fallback {

constexpr uint32_t kMaxStockVoices = 32u;
constexpr float kStockRampStepPerSample = 1.0f / 288.0f; // ~6.0 ms anti-click linear ramp @ 48 kHz
constexpr uint32_t kAudioRetryCooldownFrames = 180u;     // ~3 s backoff @ 60 FPS on SDL stream errors
constexpr float kStallTimeoutSec = 0.50f;                // 500 ms of non-decreasing queue -> stalled stream
constexpr float kSilentPushTimeoutSec = 0.15f;           // 150 ms of all-zero pushed PCM -> silent output fallback
constexpr uint32_t kMaxStaleAudioFrames = 24000u;        // 500 ms @ 48 kHz without main-thread pump heartbeat

// SDL3 SDL_EventType window & audio device event values (verified against SDL3 SDL_events.h):
//   0x202  = SDL_EVENT_WINDOW_SHOWN
//   0x203  = SDL_EVENT_WINDOW_HIDDEN
//   0x204  = SDL_EVENT_WINDOW_EXPOSED
//   0x205  = SDL_EVENT_WINDOW_MOVED
//   0x206  = SDL_EVENT_WINDOW_RESIZED (must NOT trigger minimize mute!)
//   0x207  = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED
//   0x209  = SDL_EVENT_WINDOW_MINIMIZED
//   0x20A  = SDL_EVENT_WINDOW_MAXIMIZED
//   0x20B  = SDL_EVENT_WINDOW_RESTORED
//   0x20E  = SDL_EVENT_WINDOW_FOCUS_GAINED
//   0x20F  = SDL_EVENT_WINDOW_FOCUS_LOST
//   0x213  = SDL_EVENT_WINDOW_DISPLAY_CHANGED
//   0x216  = SDL_EVENT_WINDOW_OCCLUDED
//   0x217  = SDL_EVENT_WINDOW_ENTER_FULLSCREEN
//   0x218  = SDL_EVENT_WINDOW_LEAVE_FULLSCREEN
//   0x1100 = SDL_EVENT_AUDIO_DEVICE_ADDED
//   0x1101 = SDL_EVENT_AUDIO_DEVICE_REMOVED
//   0x1102 = SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED
constexpr uint32_t kSdlEventWindowShown            = 0x202u;
constexpr uint32_t kSdlEventWindowHidden           = 0x203u;
constexpr uint32_t kSdlEventWindowExposed          = 0x204u;
constexpr uint32_t kSdlEventWindowMoved            = 0x205u;
constexpr uint32_t kSdlEventWindowResized          = 0x206u;
constexpr uint32_t kSdlEventWindowPixelSizeChanged = 0x207u;
constexpr uint32_t kSdlEventWindowMinimized        = 0x209u;
constexpr uint32_t kSdlEventWindowMaximized        = 0x20Au;
constexpr uint32_t kSdlEventWindowRestored         = 0x20Bu;
constexpr uint32_t kSdlEventWindowFocusGained      = 0x20Eu;
constexpr uint32_t kSdlEventWindowFocusLost        = 0x20Fu;
constexpr uint32_t kSdlEventWindowDisplayChanged   = 0x213u;
constexpr uint32_t kSdlEventWindowOccluded         = 0x216u;
constexpr uint32_t kSdlEventWindowEnterFullscreen  = 0x217u;
constexpr uint32_t kSdlEventWindowLeaveFullscreen  = 0x218u;
constexpr uint32_t kSdlEventAudioDeviceAdded         = 0x1100u;
constexpr uint32_t kSdlEventAudioDeviceRemoved       = 0x1101u;
constexpr uint32_t kSdlEventAudioDeviceFormatChanged = 0x1102u;

inline bool update_window_minimized_from_sdl_event(uint32_t event_type, bool cur_minimized) {
    if (event_type == kSdlEventWindowMinimized) return true;
    if (event_type == kSdlEventWindowRestored
        || event_type == kSdlEventWindowMaximized
        || event_type == kSdlEventWindowShown
        || event_type == kSdlEventWindowFocusGained
        || event_type == kSdlEventWindowEnterFullscreen
        || event_type == kSdlEventWindowLeaveFullscreen) {
        return false;
    }
    return cur_minimized;
}

enum class AudioDeviceEventAction : uint32_t {
    None = 0u,
    PlaybackRemovedOrChanged = 1u,
    PlaybackAdded = 2u,
};

inline AudioDeviceEventAction classify_sdl_audio_device_event(uint32_t event_type, bool is_recording) {
    if (is_recording) return AudioDeviceEventAction::None;
    if (event_type == kSdlEventAudioDeviceRemoved || event_type == kSdlEventAudioDeviceFormatChanged) {
        return AudioDeviceEventAction::PlaybackRemovedOrChanged;
    }
    if (event_type == kSdlEventAudioDeviceAdded) {
        return AudioDeviceEventAction::PlaybackAdded;
    }
    return AudioDeviceEventAction::None;
}

inline uint16_t measure_pcm16_peak(const int16_t* pcm, size_t sample_count) {
    if (!pcm) return 0u;
    int32_t peak = 0;
    for (size_t i = 0u; i < sample_count; ++i) {
        int32_t v = static_cast<int32_t>(pcm[i]);
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    return static_cast<uint16_t>(peak > 32768 ? 32768 : peak);
}

enum OutputFailStage : uint32_t {
    kOutOk              = 0u,
    kOutApiMissing      = 1u,
    kOutOpenFailed      = 2u,
    kOutResumeFailed    = 3u,
    kOutGetQueuedFailed = 4u,
    kOutPutFailed       = 5u,
    kOutStalled         = 6u,
    kOutClearFailed     = 7u,
};

inline const char* output_fail_stage_name(OutputFailStage stage) {
    switch (stage) {
    case kOutApiMissing:      return "SDL audio API unavailable";
    case kOutOpenFailed:      return "SDL_OpenAudioDeviceStream failed";
    case kOutResumeFailed:    return "SDL_ResumeAudioStreamDevice failed";
    case kOutGetQueuedFailed: return "SDL_GetAudioStreamQueued failed";
    case kOutPutFailed:       return "SDL_PutAudioStreamData failed";
    case kOutStalled:         return "SDL audio stream stalled (no playback drain)";
    case kOutClearFailed:     return "SDL_ClearAudioStream failed";
    default:                  return "ok";
    }
}

// Strictly bounded-rate failure & recovery diagnostic log gate.
// Logs immediately on first failure or failure-stage transition, suppresses identical repeats
// for `min_repeat_ticks`, emits at most `max_total_emits` messages per session, and permits
// one recovery log when health returns after a logged failure.
struct BoundedLogGate {
    uint32_t last_code = 0u;
    uint32_t last_log_tick = 0u;
    uint32_t total_emitted = 0u;
    uint32_t min_repeat_ticks = 1800u;
    uint32_t max_total_emits = 8u;
    bool had_logged_failure = false;

    void reset(uint32_t repeat_ticks = 1800u, uint32_t max_emits = 8u) {
        last_code = 0u;
        last_log_tick = 0u;
        total_emitted = 0u;
        min_repeat_ticks = repeat_ticks;
        max_total_emits = max_emits;
        had_logged_failure = false;
    }

    bool allow_failure(uint32_t code, uint32_t tick) {
        if (code == 0u || total_emitted >= max_total_emits) {
            if (code != 0u) last_code = code;
            return false;
        }
        const bool is_new_transition = (last_code != code);
        const bool cooldown_elapsed = (tick - last_log_tick) >= min_repeat_ticks;
        if (is_new_transition || cooldown_elapsed) {
            last_code = code;
            last_log_tick = tick;
            ++total_emitted;
            had_logged_failure = true;
            return true;
        }
        return false;
    }

    bool notify_recovered(uint32_t tick) {
        last_code = 0u;
        if (had_logged_failure) {
            had_logged_failure = false;
            last_log_tick = tick;
            if (total_emitted < max_total_emits) {
                ++total_emitted;
                return true;
            }
        }
        return false;
    }
};

// Main-thread health & drain tracker for the replacement SDL3 AudioStream.
// Requires open + resumed + pushed nonzero audible PCM + observed drain before reporting is_producing_audio().
struct SdlOutputHealth {
    bool stream_open = false;
    bool stream_draining = false;
    bool pushed_any = false;
    bool audible_pcm = false;
    uint16_t last_peak_pcm = 0u;
    int prev_queued_after_push = 0;
    float stall_accum_s = 0.0f;
    float silent_push_accum_s = 0.0f;
    uint32_t retry_cooldown_frames = 0u;
    OutputFailStage last_fail_stage = kOutOk;

    void reset() {
        stream_open = false;
        stream_draining = false;
        pushed_any = false;
        audible_pcm = false;
        last_peak_pcm = 0u;
        prev_queued_after_push = 0;
        stall_accum_s = 0.0f;
        silent_push_accum_s = 0.0f;
        retry_cooldown_frames = 0u;
        last_fail_stage = kOutOk;
    }

    bool can_attempt_open() {
        if (retry_cooldown_frames > 0u) {
            --retry_cooldown_frames;
            return false;
        }
        return true;
    }

    void on_stream_opened() {
        stream_open = true;
        stream_draining = false;
        pushed_any = false;
        audible_pcm = false;
        last_peak_pcm = 0u;
        prev_queued_after_push = 0;
        stall_accum_s = 0.0f;
        silent_push_accum_s = 0.0f;
        retry_cooldown_frames = 0u;
    }

    // Pause/mute flush or idle period with no active voices: clear push tracking so the
    // next active resume starts cleanly without tripping stall detection, while remembering
    // whether this open stream was already confirmed draining.
    void on_stream_cleared() {
        pushed_any = false;
        audible_pcm = false;
        last_peak_pcm = 0u;
        prev_queued_after_push = 0;
        stall_accum_s = 0.0f;
        silent_push_accum_s = 0.0f;
    }

    void on_idle() {
        pushed_any = false;
        audible_pcm = false;
        last_peak_pcm = 0u;
        prev_queued_after_push = 0;
        stall_accum_s = 0.0f;
        silent_push_accum_s = 0.0f;
    }

    // Playback device removal or format change: immediately revoke draining confidence so stock
    // audio restores without waiting for the 500 ms stall watchdog; a healthy migrated stream
    // confirms drain again on the very next active frame.
    void on_device_changed() {
        stream_draining = false;
        stall_accum_s = 0.0f;
    }

    // New playback device connected: allow an immediate reopen attempt when currently closed.
    void on_device_added() {
        if (!stream_open) {
            retry_cooldown_frames = 0u;
        }
    }

    void on_failure(OutputFailStage stage) {
        stream_open = false;
        stream_draining = false;
        pushed_any = false;
        audible_pcm = false;
        last_peak_pcm = 0u;
        prev_queued_after_push = 0;
        stall_accum_s = 0.0f;
        silent_push_accum_s = 0.0f;
        retry_cooldown_frames = kAudioRetryCooldownFrames;
        last_fail_stage = stage;
    }

    // Evaluate SDL_GetAudioStreamQueued() BEFORE pushing new chunks on an active unmuted frame.
    // Returns kOutOk if healthy, kOutGetQueuedFailed on negative queue error, or kOutStalled
    // if queued bytes stay non-decreasing for >= kStallTimeoutSec.
    OutputFailStage observe_queued_before_push(int queued_before, float dt) {
        if (!stream_open) return kOutOpenFailed;
        if (queued_before < 0) return kOutGetQueuedFailed;
        const float safe_dt = dt_eng::clampf(dt, 0.0f, 0.05f);
        if (prev_queued_after_push > 0) {
            if (queued_before < prev_queued_after_push) {
                stream_draining = true;
                stall_accum_s = 0.0f;
            } else {
                stall_accum_s += safe_dt;
                if (stall_accum_s >= kStallTimeoutSec) {
                    return kOutStalled;
                }
            }
        }
        return kOutOk;
    }

    void record_after_push(int queued_after, int bytes_pushed, uint16_t peak_pcm = 1u) {
        prev_queued_after_push = (queued_after > 0) ? queued_after : 0;
        if (bytes_pushed > 0) {
            pushed_any = true;
            last_peak_pcm = peak_pcm;
            if (peak_pcm > 0u) {
                audible_pcm = true;
                silent_push_accum_s = 0.0f;
            } else if (audible_pcm) {
                silent_push_accum_s += static_cast<float>(bytes_pushed) * (1.0f / (48000.0f * 4.0f));
                if (silent_push_accum_s >= kSilentPushTimeoutSec) {
                    audible_pcm = false;
                }
            }
        }
        if (is_producing_audio()) {
            last_fail_stage = kOutOk;
        }
    }

    bool is_producing_audio() const {
        return stream_open && stream_draining && pushed_any && audible_pcm;
    }
};

// The stock starter target clears when ignition succeeds. Stock loops fade
// in above 60% of the machine's idle reference. Use the unsmoothed target
// here so residual RPM during a real shutdown cannot restart a mirror.
constexpr float kStockLoopFadeFloor = 0.6f;
inline bool stock_engine_active(float starter, float rpm_target, float idle_rpm) {
    if (!dt_eng::isfinite_f(starter)) return false;
    if (starter > 0.5f) return true;
    return dt_eng::isfinite_f(rpm_target) && dt_eng::isfinite_f(idle_rpm)
        && idle_rpm > 1.0f && rpm_target > idle_rpm * kStockLoopFadeFloor;
}

// Evaluates whether a stock mirror voice handle in `pool` is genuinely active, bound to a
// loaded WAV bank, actively producing mixer output, and included in the live stereo mix.
inline bool is_mirror_voice_playable(
    const dt_eng_mod::EngineVoicePool& pool,
    uint32_t handle,
    uintptr_t expected_machine_key
) {
    if (handle == 0u || expected_machine_key == 0u) return false;
    uint32_t slot = 0u, gen = 0u;
    if (!dt_eng_mod::EngineVoicePool::decode_handle(handle, slot, gen)) return false;
    const auto& v = pool.voices[slot];
    if (!v.in_use || v.generation != gen) return false;
    if (!v.active || !v.is_stock_mirror) return false;
    if (v.stock_machine_key != expected_machine_key) return false;
    if (v.profile_index >= pool.profile_count) return false;
    if (!pool.profile_bank_is_ready(v.profile_index)) return false;
    if (!v.active_in_mix) return false;
    if (!dt_eng_mod::mixer_has_active_output(v.mixer)) return false;
    return true;
}

// Lock-free main-thread -> audio-thread readiness publication table.
// Keyed by stable Machine* pointer (AudioVoice + 0x00) so vector shifts in AudioManager::voices
// never mis-attenuate an unready vehicle.
struct StockReadinessTable {
    uint32_t output_ready = 0u;
    uint32_t ready_slot_mask = 0u;
    uint32_t publish_seq = 0u;
    uintptr_t ready_keys[kMaxStockVoices]{};

    void clear_all() {
        __atomic_store_n(&output_ready, 0u, __ATOMIC_RELEASE);
    }

    void publish(bool is_output_ready, const uintptr_t slot_keys[kMaxStockVoices], uint32_t slot_mask) {
        if (!is_output_ready || !slot_mask || !slot_keys) {
            clear_all();
            return;
        }
        // Single writer. Even epochs are complete. Audio must never wait for a
        // concurrent frame or combine a previous slot mask with new keys.
        __atomic_fetch_add(&publish_seq, 1u, __ATOMIC_ACQ_REL);
        uint32_t clean_mask = 0u;
        for (uint32_t i = 0u; i < kMaxStockVoices; ++i) {
            const bool bit = ((slot_mask >> i) & 1u) != 0u;
            const uintptr_t k = (bit && slot_keys) ? slot_keys[i] : uintptr_t{0u};
            __atomic_store_n(&ready_keys[i], k, __ATOMIC_RELEASE);
            if (k != 0u) clean_mask |= (1u << i);
        }
        __atomic_store_n(&ready_slot_mask, clean_mask, __ATOMIC_RELEASE);
        __atomic_store_n(&output_ready, clean_mask != 0u ? 1u : 0u, __ATOMIC_RELEASE);
        __atomic_fetch_add(&publish_seq, 1u, __ATOMIC_RELEASE);
    }

    bool snapshot_ready_keys(uintptr_t out_keys[kMaxStockVoices], uint32_t& out_count, uint32_t& out_seq) const {
        out_count = 0u;
        out_seq = 0u;
        if (__atomic_load_n(&output_ready, __ATOMIC_ACQUIRE) == 0u) {
            return false;
        }
        out_seq = __atomic_load_n(&publish_seq, __ATOMIC_ACQUIRE);
        if ((out_seq & 1u) != 0u) return false;
        uint32_t mask = __atomic_load_n(&ready_slot_mask, __ATOMIC_ACQUIRE);
        if (mask == 0u) {
            return false;
        }
        while (mask != 0u && out_count < kMaxStockVoices) {
            const uint32_t s = static_cast<uint32_t>(__builtin_ctz(mask));
            mask &= (mask - 1u);
            const uintptr_t k = __atomic_load_n(&ready_keys[s], __ATOMIC_ACQUIRE);
            if (k != 0u) {
                out_keys[out_count++] = k;
            }
        }
        if (__atomic_load_n(&output_ready, __ATOMIC_ACQUIRE) == 0u
            || __atomic_load_n(&publish_seq, __ATOMIC_ACQUIRE) != out_seq) {
            out_count = 0u;
            return false;
        }
        return out_count > 0u;
    }

    static bool contains_key(const uintptr_t* keys, uint32_t count, uintptr_t key) {
        if (key == 0u || !keys) return false;
        for (uint32_t i = 0u; i < count; ++i) {
            if (keys[i] == key) return true;
        }
        return false;
    }
};

// Main-thread publication used by the runtime and host regression tests. Stock
// attenuation is permitted only after usable mirror PCM has reached a draining
// SDL stream; missing/failed/culled voices remain outside the readiness table.
// Return that same mask for main-thread diagnostics. clear_all() invalidates
// the previous mask via output_ready without rewriting its bits.
inline uint32_t publish_stock_readiness(
    StockReadinessTable& table, const dt_eng_mod::EngineVoicePool& pool,
    const SdlOutputHealth& output, const uint32_t* handles, const uintptr_t* keys,
    uint32_t count, bool shutting_down = false) {
    const bool output_ok = pool.settings.stock_mode != DT_ENG_STOCK_CUSTOM_ONLY
        && !shutting_down && !pool.settings.muted && !pool.runtime_muted
        && pool.has_active_output() && output.is_producing_audio();
    if (!output_ok || !handles || !keys) {
        table.clear_all();
        return 0u;
    }
    if (count > kMaxStockVoices) count = kMaxStockVoices;
    uintptr_t ready_keys[kMaxStockVoices]{};
    uint32_t mask = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        if (is_mirror_voice_playable(pool, handles[i], keys[i])) {
            ready_keys[i] = keys[i];
            mask |= (1u << i);
        }
    }
    table.publish(output_ok, ready_keys, mask);
    return mask;
}

// Audio-thread stock attenuation state (accessed ONLY while Dirt Town's AudioManager mutex is held).
// Provides per-voice readiness gating, key-tracked vector-reorder stability, stale-pump watchdog,
// and click-free ~6 ms linear ramps across readiness drop-outs, recoveries, and live mode switches.
struct StockMixAttenuator {
    uintptr_t slot_keys[kMaxStockVoices]{};
    float cur_scale[kMaxStockVoices]{};
    float target_scale[kMaxStockVoices]{};
    // Previous-block scratch kept inside object (.bss) to keep Win64 callback stack frames tiny.
    uintptr_t prev_keys[kMaxStockVoices]{};
    float prev_scale[kMaxStockVoices]{};
    uint32_t prev_count = 0u;

    uint32_t active_mask = 0u;
    uint32_t voice_count = 0u;
    uint32_t last_seen_seq = 0u;
    uint32_t frames_since_publish = 0u;
    bool any_attenuated = false;
    bool initialized = false;

    void reset() {
        for (uint32_t i = 0u; i < kMaxStockVoices; ++i) {
            slot_keys[i] = 0u;
            cur_scale[i] = 1.0f;
            target_scale[i] = 1.0f;
            prev_keys[i] = 0u;
            prev_scale[i] = 1.0f;
        }
        prev_count = 0u;
        active_mask = 0u;
        voice_count = 0u;
        last_seen_seq = 0u;
        frames_since_publish = 0u;
        any_attenuated = false;
        initialized = true;
    }

    bool has_any_attenuated() const {
        return initialized && any_attenuated;
    }

    bool is_key_attenuated(uintptr_t key) const {
        if (!initialized || !any_attenuated || key == 0u) return false;
        for (uint32_t i = 0u; i < prev_count; ++i) {
            if (slot_keys[i] == key) return cur_scale[i] < 0.9995f;
        }
        return false;
    }

    static float desired_scale(uint32_t stock_mode, bool voice_ready) {
        return dt_eng_mod::stock_voice_gain_multiplier(stock_mode, voice_ready);
    }

    void begin_block(
        uint32_t stock_mode,
        const StockReadinessTable& readiness,
        const uintptr_t* voice_keys,
        uint32_t count,
        uint32_t matched_mask,
        int block_frames
    ) {
        if (!initialized) reset();
        if (count > kMaxStockVoices) count = kMaxStockVoices;
        voice_count = count;

        uintptr_t ready_snap[kMaxStockVoices];
        uint32_t ready_n = 0u;
        uint32_t pub_seq = 0u;
        bool out_ready = (stock_mode != DT_ENG_STOCK_CUSTOM_ONLY)
            && readiness.snapshot_ready_keys(ready_snap, ready_n, pub_seq);

        if (out_ready) {
            if (pub_seq != last_seen_seq) {
                last_seen_seq = pub_seq;
                frames_since_publish = 0u;
            } else {
                const uint32_t bf = (block_frames > 0)
                    ? ((block_frames > 4096) ? 4096u : static_cast<uint32_t>(block_frames))
                    : 0u;
                if (frames_since_publish <= kMaxStaleAudioFrames) {
                    frames_since_publish += bf;
                }
                if (frames_since_publish > kMaxStaleAudioFrames) {
                    out_ready = false;
                }
            }
        } else {
            frames_since_publish = 0u;
        }

        // Preserve cur_scale across AudioManager::voices element shifts by Machine* key.
        bool any_slot_shift = (count != prev_count);
        if (!any_slot_shift && voice_keys) {
            for (uint32_t i = 0u; i < count; ++i) {
                if (voice_keys[i] != slot_keys[i]) {
                    any_slot_shift = true;
                    break;
                }
            }
        }
        if (any_slot_shift) {
            for (uint32_t i = 0u; i < prev_count; ++i) {
                prev_keys[i] = slot_keys[i];
                prev_scale[i] = cur_scale[i];
            }
            const uint32_t old_n = prev_count;
            for (uint32_t i = 0u; i < count; ++i) {
                const uintptr_t k = voice_keys ? voice_keys[i] : uintptr_t{0u};
                float carried = 1.0f;
                if (k != 0u) {
                    for (uint32_t j = 0u; j < old_n; ++j) {
                        if (prev_keys[j] == k) {
                            carried = prev_scale[j];
                            break;
                        }
                    }
                }
                slot_keys[i] = k;
                cur_scale[i] = carried;
            }
            for (uint32_t i = count; i < kMaxStockVoices; ++i) {
                slot_keys[i] = 0u;
                cur_scale[i] = 1.0f;
                target_scale[i] = 1.0f;
            }
            prev_count = count;
        }

        uint32_t mask = 0u;
        for (uint32_t i = 0u; i < count; ++i) {
            const uintptr_t k = slot_keys[i];
            const bool matched = ((matched_mask >> i) & 1u) != 0u;
            const bool v_ready = matched && out_ready && StockReadinessTable::contains_key(ready_snap, ready_n, k);
            const float tgt = desired_scale(stock_mode, v_ready);
            target_scale[i] = tgt;
            if (tgt < 0.9995f || cur_scale[i] < 0.9995f) {
                mask |= (1u << i);
            } else {
                cur_scale[i] = 1.0f;
            }
        }
        active_mask = mask;
        any_attenuated = (mask != 0u);
    }

    float step_sample_scale(uint32_t idx) {
        if (idx >= voice_count || ((active_mask >> idx) & 1u) == 0u) {
            return 1.0f;
        }
        float c = cur_scale[idx];
        const float t = target_scale[idx];
        if (c < t) {
            c += kStockRampStepPerSample;
            if (c >= t) c = t;
        } else if (c > t) {
            c -= kStockRampStepPerSample;
            if (c <= t) c = t;
        }
        cur_scale[idx] = c;
        return c;
    }

    void apply_to_voice_sample(uint32_t idx, float& sample, float& cab_res_a, float& cab_res_b) {
        const float mul = step_sample_scale(idx);
        if (mul < 0.9999f) {
            sample *= mul;
            cab_res_a *= mul;
            cab_res_b *= mul;
        }
    }

    void end_block() {
        active_mask = 0u;
        voice_count = 0u;
    }
};

} // namespace dt_eng_fallback
