#include "ngx-present.h"
#include "d3d12-device.h"
#include "dt_mod_api.h"

namespace {

using CreateFeature = uint32_t(__attribute__((ms_abi)) *)(void*, uint32_t, void*, void**);
using EvaluateFeature = uint32_t(__attribute__((ms_abi)) *)(void*, const void*, const void*, void*);
using ReleaseFeature = uint32_t(__attribute__((ms_abi)) *)(void*);
using SetFloat = void(__attribute__((ms_abi)) *)(void*, const char*, float);
using SetUint = void(__attribute__((ms_abi)) *)(void*, const char*, uint32_t);
using SetInt = void(__attribute__((ms_abi)) *)(void*, const char*, int32_t);
using SetResource = void(__attribute__((ms_abi)) *)(void*, const char*, void*);

struct NgxSession {
    void* device;
    void* module;
    void* params;
    void* feature;
    CreateFeature create;
    EvaluateFeature evaluate;
    ReleaseFeature release;
    NgxDestroyParameters destroy;
    NgxShutdown shutdown;
};
static_assert(sizeof(NgxSession) <= temporal_session_bytes);
constexpr uint32_t ngx_success = 1;

} // namespace

extern "C" {
extern DT_HIDDEN NgxSession dt_ngx_session;
GAME_ABI void dt_probe_ngx(void*, void*, void*, void*, void*, const float*);
GAME_ABI void dt_dlss_log(uint32_t level, const char* text);
}

static void log_ngx_rc(const char* prefix, uint32_t rc) {
    static constexpr char hex[] = "0123456789ABCDEF";
    char buf[96];
    size_t n = 0;
    while (prefix[n] && n + 14 < sizeof(buf)) {
        buf[n] = prefix[n];
        ++n;
    }
    buf[n++] = '0';
    buf[n++] = 'x';
    for (int i = 0; i < 8; ++i)
        buf[n++] = hex[(rc >> (28 - 4 * i)) & 0xFu];
    buf[n] = '\0';
    dt_dlss_log(DT_LOG_ERROR, buf);
}

bool take_ngx_session(void* native_device, void* module, void* params,
                      NgxDestroyParameters destroy, NgxShutdown shutdown) {
    const auto create = reinterpret_cast<CreateFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_CreateFeature"));
    const auto evaluate = reinterpret_cast<EvaluateFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_EvaluateFeature"));
    const auto release = reinterpret_cast<ReleaseFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_ReleaseFeature"));
    if (!create || !evaluate || !release)
        return false;
    dt_ngx_session = {native_device, module, params, nullptr, create, evaluate, release, destroy, shutdown};
    return true;
}

#ifndef DT_DLSS_PRESET
#define DT_DLSS_PRESET 13u
#endif

static uint32_t resolve_dlss_preset() {
    char env[16]{};
    const uint32_t length = dt_get_env("DT_DLSS_PRESET", env, sizeof(env));
    if (length > 0 && length < sizeof(env)) {
        if (env_equals(env, length, "j") || env_equals(env, length, "10"))
            return 10;
        if (env_equals(env, length, "k") || env_equals(env, length, "11"))
            return 11;
        if (env_equals(env, length, "l") || env_equals(env, length, "12"))
            return 12;
        if (env_equals(env, length, "m") || env_equals(env, length, "13"))
            return 13;
        if (env_equals(env, length, "default") || env_equals(env, length, "0"))
            return 0;
    }
    return DT_DLSS_PRESET;
}

namespace ngx_temporal {

bool open(void* sdl_device, void* command, void* color, void* depth, void* motion) {
    if (!dt_ngx_session.device)
        dt_probe_ngx(sdl_device, command, color, depth, motion, dt_view_history.jitter);
    return dt_ngx_session.params != nullptr;
}

bool create(void* native) {
    auto& sdk = dt_ngx_session;
    auto& present = dt_temporal_present;
    const auto set_resource = native_method<SetResource>(sdk.params, 1);
    const auto set_uint = native_method<SetUint>(sdk.params, 4);
    const auto set_int = native_method<SetInt>(sdk.params, 3);
    const uint32_t preset = resolve_dlss_preset();
    dt_temporal_meta.dlss_preset = preset;
    // Clear previous frame resource pointers before recreating a resized/mode-switched feature.
    set_resource(sdk.params, "Color", nullptr);
    set_resource(sdk.params, "Depth", nullptr);
    set_resource(sdk.params, "MotionVectors", nullptr);
    set_resource(sdk.params, "Output", nullptr);
    set_uint(sdk.params, "CreationNodeMask", 1);
    set_uint(sdk.params, "VisibilityNodeMask", 1);
    set_uint(sdk.params, "Width", present.render_width);
    set_uint(sdk.params, "Height", present.render_height);
    set_uint(sdk.params, "OutWidth", present.output_width);
    set_uint(sdk.params, "OutHeight", present.output_height);
    const auto* mode = temporal_preset_for_mode(static_cast<TemporalMode>(present.mode));
    if (!mode)
        return false;
    set_int(sdk.params, "PerfQualityValue", mode->ngx_quality);
    constexpr int32_t low_resolution_vectors = 2, reversed_z = 8;
    set_int(sdk.params, "DLSS.Feature.Create.Flags", low_resolution_vectors | reversed_z);
    set_int(sdk.params, "DLSS.Enable.Output.Subrects", 0);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.DLAA", preset);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.Quality", preset);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.Balanced", preset);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.Performance", preset);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.UltraPerformance", preset);
    set_uint(sdk.params, "DLSS.Hint.Render.Preset.UltraQuality", preset);
    constexpr uint32_t super_resolution = 1;
    present.latest_create = sdk.create(native, super_resolution, sdk.params, &sdk.feature);
    if (present.latest_create != ngx_success || !sdk.feature) {
        log_ngx_rc("NVSDK_NGX_D3D12_CreateFeature failed: ", present.latest_create);
        return false;
    }
    return true;
}

bool evaluate(const TemporalInputs& input, bool reset) {
    const auto& sdk = dt_ngx_session;
    auto& present = dt_temporal_present;
    const auto& frame = dt_view_history;
    const auto set_resource = native_method<SetResource>(sdk.params, 1);
    const auto set_float = native_method<SetFloat>(sdk.params, 6);
    const auto set_uint = native_method<SetUint>(sdk.params, 4);
    const auto set_int = native_method<SetInt>(sdk.params, 3);
    const float sx = jitter_sign_env("DT_JITTER_SIGN_X");
    const float sy = jitter_sign_env("DT_JITTER_SIGN_Y");
    set_resource(sdk.params, "Color", native_texture(input.color));
    set_resource(sdk.params, "Depth", native_texture(input.depth));
    set_resource(sdk.params, "MotionVectors", native_texture(input.motion));
    set_resource(sdk.params, "Output", native_texture(present.output));
    set_uint(sdk.params, "DLSS.Render.Subrect.Dimensions.Width", frame.width);
    set_uint(sdk.params, "DLSS.Render.Subrect.Dimensions.Height", frame.height);
    set_float(sdk.params, "Jitter.Offset.X", frame.jitter[0] * sx);
    set_float(sdk.params, "Jitter.Offset.Y", frame.jitter[1] * sy);
    set_float(sdk.params, "MV.Scale.X", 1.0f);
    set_float(sdk.params, "MV.Scale.Y", 1.0f);
    set_float(sdk.params, "DLSS.Pre.Exposure", 1.0f);
    set_float(sdk.params, "DLSS.Exposure.Scale", 1.0f);
    set_float(sdk.params, "FrameTimeDeltaInMsec", present.frame_ms);
    set_int(sdk.params, "Reset", reset);
    temporal_output_state(input.native_command, d3d12_sampled, d3d12_uav);
    present.latest_evaluate = sdk.evaluate(input.native_command, sdk.feature, sdk.params, nullptr);
    temporal_output_state(input.native_command, d3d12_uav, d3d12_sampled);
    if (present.latest_evaluate != ngx_success) {
        log_ngx_rc("NVSDK_NGX_D3D12_EvaluateFeature failed: ", present.latest_evaluate);
        return false;
    }
    return true;
}

void destroy() {
    auto& sdk = dt_ngx_session;
    if (sdk.feature) {
        sdk.release(sdk.feature);
        sdk.feature = nullptr;
    }
}

void close() {
    auto& sdk = dt_ngx_session;
    if (sdk.params) {
        sdk.destroy(sdk.params);
        uint32_t clients = 0;
        sdk.shutdown(sdk.device, &clients);
        d3d12::release(sdk.device);
        dt_free_library(sdk.module);
    }
    sdk = {};
    clear_ngx_probe(dt_temporal_present.sdl_device);
}

} // namespace ngx_temporal
