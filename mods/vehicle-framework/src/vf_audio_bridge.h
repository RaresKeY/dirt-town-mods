#pragma once
/* Dirt Town Vehicle Framework — Embedded + Optional External Engine Audio Bridge (vf_audio_bridge.h)
 *
 * Routes framework vehicle engine voices to:
 *   1. Primary (`local_svc`): Vehicle Framework's embedded 48 kHz stereo 3D engine synthesizer
 *      (plays pack-owned 17-WAV engine banks & shared wheeled/tracked undercarriage loops on
 *      VF's single unified SDL3 AudioStream with zero dependency on standalone engine-sounds).
 *   2. Optional fallback (`svc`): Standalone Engine Sounds Mod ("dt.engine_sounds" v1) when a
 *      third-party vehicle blueprint references one of engine-sounds' built-in stock banks
 *      (e.g. "hauler_diesel", "truck_v8") without bundling its own WAV bank.
 *
 * External handles are tagged with bit 31 (`kExternalHandleBit`) so both pools stay disjoint
 * (EngineVoicePool handles occupy bits 0..23). Gracefully degrades to a silent no-op if
 * neither service is attached (or for external vehicles like QH-400 with dedicated audio).
 */

#include "dt_engine_sounds_api.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

struct VehicleAudioBridge {
    static constexpr uint32_t kExternalHandleBit = 0x80000000u;

    const DtEngineSoundsApi* local_svc = nullptr;
    const DtEngineSoundsApi* svc = nullptr;

    static bool is_valid_api(const DtEngineSoundsApi* api) {
        return api != nullptr && api->api_version >= DT_ENGINE_SOUNDS_API_VERSION &&
               api->struct_size >= sizeof(DtEngineSoundsApi);
    }

    void attach_local_service(const DtEngineSoundsApi* api) {
        local_svc = is_valid_api(api) ? api : nullptr;
    }

    void attach_service(const DtEngineSoundsApi* api) {
        svc = is_valid_api(api) ? api : nullptr;
    }

    bool available() const {
        return (local_svc != nullptr && local_svc->acquire_voice != nullptr) ||
               (svc != nullptr && svc->acquire_voice != nullptr);
    }

    bool local_available() const {
        return local_svc != nullptr && local_svc->acquire_voice != nullptr;
    }

    static bool is_external_handle(uint32_t handle) {
        return (handle & kExternalHandleBit) != 0u;
    }

    const DtEngineSoundsApi* service_for_handle(uint32_t handle, uint32_t& out_raw_handle) const {
        if (handle == 0u) {
            out_raw_handle = 0u;
            return nullptr;
        }
        if (is_external_handle(handle)) {
            out_raw_handle = handle & ~kExternalHandleBit;
            return svc;
        }
        out_raw_handle = handle;
        return local_svc ? local_svc : svc;
    }

    uint32_t acquire(const char* profile_id) const {
        if (!profile_id || !profile_id[0]) return 0u;
        if (local_svc && local_svc->acquire_voice) {
            const uint32_t h = local_svc->acquire_voice(profile_id);
            if (h != 0u) return h & ~kExternalHandleBit;
        }
        if (svc && svc->acquire_voice) {
            const uint32_t h = svc->acquire_voice(profile_id);
            if (h != 0u) return h | kExternalHandleBit;
        }
        return 0u;
    }

    void release(uint32_t& io_handle) const {
        uint32_t raw = 0u;
        const DtEngineSoundsApi* target = service_for_handle(io_handle, raw);
        if (raw != 0u && target && target->release_voice) {
            target->release_voice(raw);
        }
        io_handle = 0u;
    }

    void update(uint32_t handle, const DtEngineVoiceInput& in) const {
        uint32_t raw = 0u;
        const DtEngineSoundsApi* target = service_for_handle(handle, raw);
        if (raw != 0u && target && target->update_voice) {
            target->update_voice(raw, &in);
        }
    }

    void trigger(uint32_t handle, uint32_t shot_kind, float strength = 0.85f) const {
        uint32_t raw = 0u;
        const DtEngineSoundsApi* target = service_for_handle(handle, raw);
        if (raw != 0u && target && target->trigger_oneshot) {
            target->trigger_oneshot(raw, shot_kind, strength);
        }
    }

    bool read_telemetry(uint32_t handle, DtEngineVoiceTelemetry& out) const {
        uint32_t raw = 0u;
        const DtEngineSoundsApi* target = service_for_handle(handle, raw);
        if (raw == 0u || !target || !target->get_voice_telemetry) return false;
        return target->get_voice_telemetry(raw, &out) != 0u;
    }
};

} // namespace dt_vf
