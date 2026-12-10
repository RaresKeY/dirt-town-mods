/* Dirt Town S70 Compact Skid-Steer Mod — Standalone Vehicle Pack Plugin (s70_skidsteer.dll)
 *
 * Freestanding Win64 DLL loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Registers the S70 Compact Skid-Steer ("dt_skidsteer_compact") QH4M v2 CAD mesh, 17-WAV
 * 2.4L I4 hydrostatic turbo-diesel engine bank, and 15 spatial hydraulic/bucket/cab SFX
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

constexpr char kLogTag[] = "s70-skidsteer";
constexpr char kBlueprintId[] = "dt_skidsteer_compact";

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) DisableThreadLibraryCalls(self);
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    if (!api->mod_dir || !api->mod_dir[0] || !DT_HOST_HAS_FIELD(api, query_service) || !api->query_service)
        return DT_MOD_ERR_MISSING_REQUIREMENT;

    uint32_t version = 0u;
    const auto* vf = static_cast<const DtVehicleFrameworkApi*>(
        api->query_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &version));
    if (!DT_VF_HAS_FIELD(vf, register_vehicle_pack) || !vf->register_vehicle_pack)
        return DT_MOD_ERR_MISSING_REQUIREMENT;
    if (!vf->register_vehicle_pack(kBlueprintId, api->mod_dir)) {
        if (api->log) api->log(DT_LOG_ERROR, kLogTag, "Vehicle Framework rejected the pack blueprint");
        return DT_MOD_ERR_INVALID_ARG;
    }
    if (api->log) api->log(DT_LOG_INFO, kLogTag, "Registered S70 Compact Skid-Steer pack with dt.vehicle_framework");
    return DT_MOD_OK;
}

} // extern "C"
