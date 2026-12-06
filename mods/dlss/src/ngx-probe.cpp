// One-shot NGX capability probe and D3D12 session initialization.
#include "d3d12-device.h"
#ifdef DT_PRESENT_NGX
#include "ngx-present.h"
#endif

namespace {
constexpr uint32_t ngx_success = 1;
constexpr uint32_t ngx_api = 0x15;

using LogCallback = void(__attribute__((ms_abi)) *)(const char*, uint32_t, uint32_t);
struct FeatureInfo {
    const char16_t* const* paths;
    uint32_t path_count;
    const void* internal;
    LogCallback log;
    uint32_t log_level;
    bool disable_other_sinks;
};
static_assert(sizeof(FeatureInfo) == 40);

struct ProbeResult {
    void* device;
    uint32_t native_interfaces;
    uint32_t stage;
    uint32_t initialize_result, capabilities_result, availability_result, driver_result, shutdown_result;
    int32_t available, needs_driver;
};
static_assert(sizeof(ProbeResult) == 48);

using Cleanup = uint32_t(__attribute__((ms_abi)) *)(void*);
// The raw Windows driver export also returns the remaining client count.
// The public SDK form calls through an adapter and takes only the device.
using Shutdown = uint32_t(__attribute__((ms_abi)) *)(void*, uint32_t*);

}

using d3d12::child_device;
using d3d12::release;
using d3d12::same_device;

extern "C" {
extern __attribute__((visibility("hidden"))) ProbeResult dt_ngx_status;
GAME_ABI void* dt_load_library(const char16_t* name, void* file, uint32_t flags);
GAME_ABI void* dt_get_proc(void* module, const char* name);
GAME_ABI int32_t dt_free_library(void* module);
GAME_ABI uint32_t dt_module_filename(void* module, char16_t* path, uint32_t capacity);
GAME_ABI void dt_debug_string(const char* text);

static void __attribute__((ms_abi)) log_ngx(const char* message, uint32_t, uint32_t) {
    dt_debug_string(message);
}

GAME_ABI void dt_probe_ngx(void* sdl_device, void* command, void* color, void* depth, void* motion,
                          [[maybe_unused]] const float* jitter) {
    auto& result = dt_ngx_status;
    if (sdl_device == result.device)
        return;
    result = {};
    result.device = sdl_device;
    result.stage = 1;
    result.available = result.needs_driver = -1;
    dt_debug_string("Dirt Town NGX probe: checking native command list");

    void* native = d3d12::list_for_sdl_device(command, sdl_device);
    if (!native)
        return;
    void* device = child_device(native);
    if (!device) {
        release(native);
        return;
    }
    result.native_interfaces = 1 | (same_device(color, device) << 1)
                                 | (same_device(depth, device) << 2)
                                 | (same_device(motion, device) << 3);
    result.stage = 2;
    if (result.native_interfaces != 15) {
        release(native);
        release(device);
        return;
    }

    // Restrict the driver loader to the prefix's system directory. The feature DLL
    // itself is discovered by NGX beside the game in the isolated runtime.
    constexpr uint32_t search_system32 = 0x800;
    dt_debug_string("Dirt Town NGX probe: native D3D12 inputs verified");
    void* module = dt_load_library(u"_nvngx.dll", nullptr, search_system32);
    if (!module)
        module = dt_load_library(u"nvngx.dll", nullptr, search_system32);
    result.stage = 3;
    if (module) {
        using Init = uint32_t(__attribute__((ms_abi)) *)(const char*, uint32_t, const char*,
                                                         const char16_t*, void*, uint32_t, const FeatureInfo*);
        using Caps = uint32_t(__attribute__((ms_abi)) *)(void**);
        using DeviceCaps = uint32_t(__attribute__((ms_abi)) *)(void*, void**);
        const auto init = reinterpret_cast<Init>(dt_get_proc(module, "NVSDK_NGX_D3D12_Init_ProjectID"));
        const auto caps = reinterpret_cast<Caps>(dt_get_proc(module, "NVSDK_NGX_D3D12_GetCapabilityParameters"));
        const auto device_caps = reinterpret_cast<DeviceCaps>(
            dt_get_proc(module, "NVSDK_NGX_D3D12_GetDeviceCapabilityParameters"));
        const auto destroy = reinterpret_cast<Cleanup>(dt_get_proc(module, "NVSDK_NGX_D3D12_DestroyParameters"));
        const auto shutdown = reinterpret_cast<Shutdown>(dt_get_proc(module, "NVSDK_NGX_D3D12_Shutdown1"));
        result.stage = 4;
        if (init && (device_caps || caps) && destroy && shutdown) {
            constexpr char project[] = "f6154546-9aa4-4737-9008-d822bc5391a4";
            // Resolve the game directory even when Steam or a mod loader changes the working directory.
            char16_t game_directory[1024];
            uint32_t length = dt_module_filename(nullptr, game_directory, 1024);
            if (length >= 1024)
                length = 0;
            while (length && game_directory[length - 1] != u'\\' && game_directory[length - 1] != u'/')
                --length;
            game_directory[length] = 0;
            const char16_t* const paths[] = {game_directory};
            const FeatureInfo info{paths, length ? 1u : 0u, nullptr, log_ngx, 2, true};
            dt_debug_string("Dirt Town NGX probe: initializing D3D12");
            result.initialize_result = init(project, 0, "0.1.0", u".", device, ngx_api, &info);
            result.stage = 5;
            if (result.initialize_result == ngx_success) {
                dt_debug_string(device_caps ? "Dirt Town NGX probe: reading device capability parameters"
                                           : "Dirt Town NGX probe: reading global capability parameters");
                void* params = nullptr;
                result.capabilities_result = device_caps ? device_caps(device, &params) : caps(&params);
                result.stage = 6;
                if (result.capabilities_result == ngx_success && params) {
                    // This is the slot used by the Win64 SDK's signed int getter.
                    using GetInt = uint32_t(__attribute__((ms_abi)) *)(void*, const char*, int32_t*);
                    const auto get_int = native_method<GetInt>(params, 11);
                    result.availability_result = get_int(params, "SuperSampling.Available", &result.available);
                    result.driver_result = get_int(params, "SuperSampling.NeedsUpdatedDriver", &result.needs_driver);
#ifdef DT_PRESENT_NGX
                    if (result.availability_result == ngx_success && result.driver_result == ngx_success
                        && result.available == 1 && result.needs_driver == 0
                        && take_ngx_session(device, module, params, destroy, shutdown)) {
                        release(native);
                        result.stage = 8;
                        return;
                    }
#endif
                    result.stage = 7;
                }
                if (params)
                    destroy(params);
                uint32_t remaining_clients = 0;
                result.shutdown_result = shutdown(device, &remaining_clients);
                dt_debug_string("Dirt Town NGX probe: shut down");
            }
        }
        dt_free_library(module);
    }
    release(native);
    release(device);
}
}

#ifdef DT_PRESENT_NGX
void clear_ngx_probe(void* sdl_device) {
    if (dt_ngx_status.device == sdl_device)
        dt_ngx_status = {};
}
#endif
