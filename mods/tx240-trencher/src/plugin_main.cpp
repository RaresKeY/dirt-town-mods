/* Dirt Town STRATA TX240 Tracked Rock Trencher Mod — Standalone Vehicle Pack Plugin (tx240_trencher.dll)
 *
 * Freestanding Win64 DLL loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Registers the STRATA TX240 Tracked Rock Trencher ("dt_trencher_tx240") 47-part QH4M v2 CAD mesh,
 * 17-WAV 6.8L I6 hydrostatic turbo-diesel engine bank, and 14 spatial rock-chain/conveyor/cab SFX
 * with the Dirt Town Vehicle Framework ("dt.vehicle_framework" v1.2).
 */

#include "dt_mod_api.h"
#include "dt_vehicle_framework_api.h"
#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    for (size_t i = 0; i < n; ++i) d[i] = b;
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);

} // extern "C"

namespace {

constexpr char kLogTag[] = "tx240-trencher";
constexpr char kBlueprintId[] = "dt_trencher_tx240";

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) DisableThreadLibraryCalls(self);
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    if (!api->mod_dir || !api->mod_dir[0] || !DT_HOST_HAS_FIELD(api, query_service) || !api->query_service) {
        if (api->log) {
            api->log(DT_LOG_ERROR, kLogTag,
                     "Requires Dirt Town Native Mod Loader with service registry (v0.4.0+)");
        }
        return DT_MOD_ERR_MISSING_REQUIREMENT;
    }

    uint32_t version = 0u;
    const auto* vf = static_cast<const DtVehicleFrameworkApi*>(
        api->query_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &version));
    if (!vf || !DT_VF_HAS_FIELD(vf, register_vehicle_pack) || !vf->register_vehicle_pack) {
        if (api->log) {
            api->log(DT_LOG_ERROR, kLogTag,
                     "Requires active Dirt Town Vehicle Framework (dt.vehicle_framework v1.2+); check that Vehicle Framework loaded for this game build");
        }
        return DT_MOD_ERR_MISSING_REQUIREMENT;
    }
    if (!vf->register_vehicle_pack(kBlueprintId, api->mod_dir)) {
        if (api->log) {
            api->log(DT_LOG_ERROR, kLogTag,
                     "Vehicle Framework rejected the dt_trencher_tx240 pack blueprint (update Vehicle Framework to v0.2.0+)");
        }
        return DT_MOD_ERR_INVALID_ARG;
    }
    if (api->log) api->log(DT_LOG_INFO, kLogTag, "Registered STRATA TX240 Tracked Rock Trencher pack with dt.vehicle_framework");
    return DT_MOD_OK;
}

} // extern "C"
