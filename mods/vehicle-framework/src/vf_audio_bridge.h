#pragma once
/* Dirt Town Vehicle Framework — Engine Sounds Mod Service Bridge (vf_audio_bridge.h)
 *
 * Connects any framework vehicle instance to the standalone Engine Sounds Mod via
 * DtHostApi::query_service("dt.engine_sounds", 1, ...).
 * Gracefully degrades to a silent no-op if engine-sounds is disabled (or for external vehicles
 * like QH-400 Helicopter that provide their own dedicated turbine/rotor audio mixer).
 */

#include "../../../sdk/dt_engine_sounds_api.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

struct VehicleAudioBridge {
    const DtEngineSoundsApi* svc = nullptr;

    void attach_service(const DtEngineSoundsApi* api) {
        if (api && api->api_version >= DT_ENGINE_SOUNDS_API_VERSION &&
            api->struct_size >= sizeof(DtEngineSoundsApi)) {
            svc = api;
        } else {
            svc = nullptr;
        }
    }

    bool available() const { return svc != nullptr && svc->acquire_voice != nullptr; }

    uint32_t acquire(const char* profile_id) const {
        if (!available() || !profile_id || !profile_id[0]) return 0u;
        return svc->acquire_voice(profile_id);
    }

    void release(uint32_t& io_handle) const {
        if (io_handle != 0u && svc && svc->release_voice) {
            svc->release_voice(io_handle);
        }
        io_handle = 0u;
    }

    void update(uint32_t handle, const DtEngineVoiceInput& in) const {
        if (handle != 0u && svc && svc->update_voice) {
            svc->update_voice(handle, &in);
        }
    }

    void trigger(uint32_t handle, uint32_t shot_kind, float strength = 0.85f) const {
        if (handle != 0u && svc && svc->trigger_oneshot) {
            svc->trigger_oneshot(handle, shot_kind, strength);
        }
    }

    bool read_telemetry(uint32_t handle, DtEngineVoiceTelemetry& out) const {
        if (handle == 0u || !svc || !svc->get_voice_telemetry) return false;
        return svc->get_voice_telemetry(handle, &out) != 0u;
    }
};

} // namespace dt_vf
