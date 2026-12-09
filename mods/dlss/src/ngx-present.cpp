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
using ResetParams = void(__attribute__((ms_abi)) *)(void*);

struct NgxSession {
    void* device;
    void* module;
    void* feature_module;
    void* params;
    void* feature;
    CreateFeature create;
    EvaluateFeature evaluate;
    ReleaseFeature release;
    NgxDestroyParameters destroy;
    NgxShutdown shutdown;
    uint32_t requested_preset;
    uint32_t reserved_pad;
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

bool take_ngx_session(void* native_device, void* module, void* feature_module, void* params,
                      NgxDestroyParameters destroy, NgxShutdown shutdown) {
    const auto create = reinterpret_cast<CreateFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_CreateFeature"));
    const auto evaluate = reinterpret_cast<EvaluateFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_EvaluateFeature"));
    const auto release = reinterpret_cast<ReleaseFeature>(dt_get_proc(module, "NVSDK_NGX_D3D12_ReleaseFeature"));
    if (!create || !evaluate || !release)
        return false;
    dt_ngx_session = {native_device, module, feature_module, params, nullptr,
                      create, evaluate, release, destroy, shutdown, 0u, 0u};
    return true;
}

extern "C" void dt_dlss_on_post_init(void*) {
    if (preferred_temporal_provider() == provider_off) {
        dt_dlss_log(DT_LOG_INFO, "DT_UPSCALER=off; skipping NGX startup preload");
        return;
    }
    if (dt_ngx_sync_init_requested()) {
        dt_dlss_log(DT_LOG_INFO, "DT_DLSS_SYNC_INIT=1; skipping NGX background preload");
        return;
    }
    if (dt_ngx_settings_disable_upscaler()) {
        dt_dlss_log(DT_LOG_INFO, "Upscaler disabled in settings.machine.toml; skipping NGX startup preload");
        return;
    }
    dt_ngx_start_preload();
}

#ifndef DT_DLSS_PRESET
#define DT_DLSS_PRESET 13u
#endif

static void append_cstr(char* dst, size_t cap, size_t& n, const char* src) {
    if (!src)
        return;
    for (size_t i = 0; src[i] && n + 1u < cap; ++i)
        dst[n++] = src[i];
    dst[n] = '\0';
}

// Query NVIDIA PCI DeviceId and adapter description via dynamically loaded dxgi.dll
// (keeps static imports strictly kernel32-only). Turing (RTX 20) and Ampere (RTX 30) lack native
// FP8 Tensor Cores, so Auto recommends Preset K (FP16 Transformer, +33% FPS on RTX 2080 Ti),
// while Ada (RTX 40) and Blackwell (RTX 50) recommend Preset M (Transformer v2).
const DetectedNvidiaGpu& dt_dlss_detected_gpu() {
    static DetectedNvidiaGpu s_gpu{};
    static void* s_checked_device = nullptr;
    void* active_device = dt_ngx_session.device;
    if (s_gpu.checked && (s_checked_device == active_device || !active_device))
        return s_gpu;
    s_gpu.checked = 1u;
    s_checked_device = active_device;
    s_gpu.arch = dlss_gpu_unknown;
    s_gpu.device_id = 0u;
    compact_nvidia_card_name(nullptr, s_gpu.card_name, sizeof(s_gpu.card_name));

    struct DxgiAdapterDesc1 {
        char16_t description[128];
        uint32_t vendor_id;
        uint32_t device_id;
        uint32_t subsys_id;
        uint32_t revision;
        size_t dedicated_vram;
        size_t dedicated_sysram;
        size_t shared_sysram;
        uint32_t luid_low;
        int32_t luid_high;
        uint32_t flags;
    };
    static_assert(sizeof(DxgiAdapterDesc1) == 312);
    static_assert(offsetof(DxgiAdapterDesc1, luid_low) == 0x128);

    using CreateFactory1 = int32_t(__attribute__((ms_abi)) *)(const d3d12::Guid*, void**);
    using EnumAdapters1 = int32_t(__attribute__((ms_abi)) *)(void*, uint32_t, void**);
    using GetDesc1 = int32_t(__attribute__((ms_abi)) *)(void*, DxgiAdapterDesc1*);

    static constexpr d3d12::Guid iid_factory1{
        0x770aae78u, 0xf26fu, 0x4dbau, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}
    };
    constexpr uint32_t kLoadLibrarySearchSystem32 = 0x00000800u;
    void* dxgi = dt_load_library(u"dxgi.dll", nullptr, kLoadLibrarySearchSystem32);
    if (!dxgi)
        dxgi = dt_load_library(u"dxgi.dll", nullptr, 0u);
    if (!dxgi)
        return s_gpu;

    d3d12::Luid target_luid{};
    const bool has_target_luid = d3d12::adapter_luid(active_device, target_luid);

    const auto create_factory = reinterpret_cast<CreateFactory1>(dt_get_proc(dxgi, "CreateDXGIFactory1"));
    void* factory = nullptr;
    if (create_factory && create_factory(&iid_factory1, &factory) >= 0 && factory) {
        const auto enum_adapters = native_method<EnumAdapters1>(factory, 12);
        bool have_fallback = false;
        DxgiAdapterDesc1 fallback_desc{};
        for (uint32_t idx = 0; idx < 16u; ++idx) {
            void* adapter = nullptr;
            if (enum_adapters(factory, idx, &adapter) < 0 || !adapter)
                break;
            DxgiAdapterDesc1 desc{};
            const auto get_desc1 = native_method<GetDesc1>(adapter, 10);
            if (get_desc1(adapter, &desc) >= 0 && desc.vendor_id == 0x10DEu && desc.device_id != 0u) {
                if (has_target_luid && desc.luid_low == target_luid.low && desc.luid_high == target_luid.high) {
                    s_gpu.device_id = desc.device_id;
                    s_gpu.arch = static_cast<uint8_t>(classify_nvidia_device_id(desc.device_id));
                    compact_nvidia_card_name(desc.description, s_gpu.card_name, sizeof(s_gpu.card_name));
                    have_fallback = false;
                    d3d12::release(adapter);
                    break;
                }
                if (!have_fallback) {
                    fallback_desc = desc;
                    have_fallback = true;
                }
                if (!has_target_luid) {
                    d3d12::release(adapter);
                    break;
                }
            }
            d3d12::release(adapter);
        }
        if (have_fallback) {
            s_gpu.device_id = fallback_desc.device_id;
            s_gpu.arch = static_cast<uint8_t>(classify_nvidia_device_id(fallback_desc.device_id));
            compact_nvidia_card_name(fallback_desc.description, s_gpu.card_name, sizeof(s_gpu.card_name));
        }
        d3d12::release(factory);
    }
    dt_free_library(dxgi);
    return s_gpu;
}

bool dt_dlss_env_preset(uint32_t& out_ngx_preset) {
    static uint8_t s_checked = 0u;
    static uint8_t s_has_env = 0u;
    static uint32_t s_env_preset = 0u;
    if (!s_checked) {
        s_checked = 1u;
        char env[16]{};
        const uint32_t length = dt_get_env("DT_DLSS_PRESET", env, sizeof(env));
        uint32_t parsed = 0u;
        if (length > 0u && length < sizeof(env) && parse_dlss_preset_env_token(env, length, parsed)) {
            s_has_env = 1u;
            s_env_preset = parsed;
        }
    }
    if (!s_has_env)
        return false;
    out_ngx_preset = s_env_preset;
    return true;
}

uint32_t dt_dlss_effective_preset() {
    uint32_t env_preset = 0u;
    const bool has_env = dt_dlss_env_preset(env_preset);
    const auto& gpu = dt_dlss_detected_gpu();
    return resolve_dlss_ngx_preset(
        has_env,
        env_preset,
        temporal_dlss_preset_choice(),
        static_cast<DlssGpuArch>(gpu.arch),
        DT_DLSS_PRESET);
}

static void log_dlss_preset_selection(uint32_t active_preset, bool fell_back) {
    uint32_t env_preset = 0u;
    const bool has_env = dt_dlss_env_preset(env_preset);
    const auto& gpu = dt_dlss_detected_gpu();
    const uint32_t choice = temporal_dlss_preset_choice();
    char msg[192]{};
    size_t n = 0u;
    append_cstr(msg, sizeof(msg), n, "DLSS Preset ");
    append_cstr(msg, sizeof(msg), n, dlss_preset_short_letter(active_preset));
    append_cstr(msg, sizeof(msg), n, " active on ");
    append_cstr(msg, sizeof(msg), n, gpu.card_name);
    if (has_env)
        append_cstr(msg, sizeof(msg), n, " [DT_DLSS_PRESET override]");
    else if (choice == dlss_choice_auto)
        append_cstr(msg, sizeof(msg), n, " [Auto-Recommended]");
    else
        append_cstr(msg, sizeof(msg), n, " [User Preset]");
    if (fell_back)
        append_cstr(msg, sizeof(msg), n, " (driver fallback)");
    dt_dlss_log(fell_back ? DT_LOG_WARN : DT_LOG_INFO, msg);
}

namespace ngx_temporal {

dt_dlss::NgxOpenStatus open_async(void* sdl_device, void* command, void* color, void* depth, void* motion) {
    if (dt_ngx_session.params != nullptr)
        return dt_dlss::kNgxOpenReady;
    const auto st = dt_ngx_poll_async_open(sdl_device, command, color, depth, motion);
    if (st == dt_dlss::kNgxOpenReady)
        return (dt_ngx_session.params != nullptr) ? dt_dlss::kNgxOpenReady : dt_dlss::kNgxOpenFailed;
    return st;
}

void request_preload() {
    if (preferred_temporal_provider() == provider_off || dt_ngx_sync_init_requested())
        return;
    if (dt_ngx_session.params != nullptr)
        return;
    dt_ngx_start_preload();
}

void kick_async_init(void* sdl_device, void* command) {
    if (preferred_temporal_provider() == provider_off || dt_ngx_sync_init_requested())
        return;
    if (dt_ngx_session.params != nullptr)
        return;
    dt_ngx_kick_async_init(sdl_device, command);
}

void shutdown_async() {
    dt_ngx_shutdown_async();
}

bool open(void* sdl_device, void* command, void* color, void* depth, void* motion) {
    return open_async(sdl_device, command, color, depth, motion) == dt_dlss::kNgxOpenReady;
}

bool create(void* native) {
    auto& sdk = dt_ngx_session;
    auto& present = dt_temporal_present;
    // Clear stale keys from prior sessions/modes before configuring creation parameters.
    native_method<ResetParams>(sdk.params, 16)(sdk.params);
    const auto set_resource = native_method<SetResource>(sdk.params, 1);
    const auto set_float = native_method<SetFloat>(sdk.params, 6);
    const auto set_uint = native_method<SetUint>(sdk.params, 4);
    const auto set_int = native_method<SetInt>(sdk.params, 3);
    const uint32_t preset = dt_dlss_effective_preset();
    sdk.requested_preset = preset;
    dt_temporal_meta.dlss_preset = preset;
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
    // AutoExposure prevents dark/shadowy trailing on moving high-contrast geometry (e.g. vehicle grills)
    // in Preset K when no explicit ExposureTexture is supplied.
    constexpr int32_t low_resolution_vectors = 2, reversed_z = 8, auto_exposure = 64;
    set_int(sdk.params, "DLSS.Feature.Create.Flags", low_resolution_vectors | reversed_z | auto_exposure);
    set_int(sdk.params, "DLSS.Enable.Output.Subrects", 0);

    // Try selected preset first; fall back to Preset K (11) -> Default (0) if drivers/DLLs reject Preset M (13) or CNN (E/F).
    const uint32_t candidates[3] = {preset, 11u, 0u};
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t p = candidates[i];
        bool duplicate = false;
        for (unsigned j = 0; j < i; ++j) {
            if (candidates[j] == p)
                duplicate = true;
        }
        if (duplicate)
            continue;
        dt_temporal_meta.dlss_preset = p;
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.DLAA", p);
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.Quality", p);
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.Balanced", p);
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.Performance", p);
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.UltraPerformance", p);
        set_uint(sdk.params, "DLSS.Hint.Render.Preset.UltraQuality", p);
        constexpr uint32_t super_resolution = 1;
        sdk.feature = nullptr;
        present.latest_create = sdk.create(native, super_resolution, sdk.params, &sdk.feature);
        if (present.latest_create == ngx_success && sdk.feature) {
            // Cache invariant per-session evaluation parameters once after feature creation.
            set_resource(sdk.params, "Output", native_texture(present.output));
            set_uint(sdk.params, "DLSS.Render.Subrect.Dimensions.Width", present.render_width);
            set_uint(sdk.params, "DLSS.Render.Subrect.Dimensions.Height", present.render_height);
            set_float(sdk.params, "MV.Scale.X", 1.0f);
            set_float(sdk.params, "MV.Scale.Y", 1.0f);
            set_float(sdk.params, "DLSS.Pre.Exposure", 1.0f);
            set_float(sdk.params, "DLSS.Exposure.Scale", 1.0f);
            log_dlss_preset_selection(p, i > 0);
            return true;
        }
    }
    log_ngx_rc("NVSDK_NGX_D3D12_CreateFeature failed: ", present.latest_create);
    return false;
}

bool preset_dirty() {
    const auto& sdk = dt_ngx_session;
    return should_recreate_ngx_for_preset(sdk.feature != nullptr, sdk.requested_preset, dt_dlss_effective_preset());
}

bool evaluate(const TemporalInputs& input, bool reset) {
    const auto& sdk = dt_ngx_session;
    auto& present = dt_temporal_present;
    const auto& frame = dt_view_history;
    const auto set_resource = native_method<SetResource>(sdk.params, 1);
    const auto set_float = native_method<SetFloat>(sdk.params, 6);
    const auto set_int = native_method<SetInt>(sdk.params, 3);
    float sx = 1.0f, sy = 1.0f;
    cached_jitter_signs(sx, sy);
    set_resource(sdk.params, "Color", native_texture(input.color));
    set_resource(sdk.params, "Depth", native_texture(input.depth));
    set_resource(sdk.params, "MotionVectors", native_texture(input.motion));
    set_float(sdk.params, "Jitter.Offset.X", frame.jitter[0] * sx);
    set_float(sdk.params, "Jitter.Offset.Y", frame.jitter[1] * sy);
    set_float(sdk.params, "FrameTimeDeltaInMsec", present.frame_ms);
    set_int(sdk.params, "Reset", reset);
    temporal_output_state(input.native_command, d3d12_sampled, d3d12_uav);
    present.latest_evaluate = sdk.evaluate(input.native_command, sdk.feature, sdk.params, nullptr);
    d3d12::restore_sdl_descriptor_heaps(input.sdl_command, input.native_command);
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
    shutdown_async();
    auto& sdk = dt_ngx_session;
    if (sdk.params) {
        if (sdk.destroy)
            sdk.destroy(sdk.params);
        uint32_t clients = 0;
        sdk.shutdown(sdk.device, &clients);
        d3d12::release(sdk.device);
        if (sdk.feature_module)
            dt_free_library(sdk.feature_module);
        dt_free_library(sdk.module);
    }
    sdk = {};
    clear_ngx_probe(dt_temporal_present.sdl_device);
}

} // namespace ngx_temporal
