#include "d3d12-device.h"
#include "dt_mod_api.h"
#include "fsr-sharpness.h"

namespace {

// Windows x64 descriptors for the FidelityFX SDK 2.4 upscaler ABI.
struct Header { uint64_t type; Header* next; };
struct Size { uint32_t width, height; };
struct Pair { float x, y; };
struct Backend { Header header; void* device; };
struct Version { Header header; uint32_t version; };
struct Create {
    Header header;
    uint32_t flags;
    Size render, output;
    void* message;
};
struct Resource {
    void* native;
    uint32_t type, format, width, height, layers, levels, flags, usage;
    uint32_t initial_state;
};
struct Dispatch {
    Header header;
    void* command;
    Resource color, depth, motion, exposure, reactive, composition, output;
    Pair jitter, motion_scale;
    Size render_size, output_size;
    bool sharpen;
    float sharpening, elapsed_ms, exposure_multiplier;
    bool reset;
    float near_z, far_z, fov_y, units_to_meters;
    uint32_t flags;
};
struct Versions {
    Header header;
    uint64_t effect;
    void* device;
    uint64_t* count;
    uint64_t* ids;
    const char** names;
};
struct ContextVersion { Header header; uint64_t id; const char* name; };

static_assert(sizeof(Create) == 48 && sizeof(Resource) == 48);
static_assert(sizeof(Dispatch) == 432 && offsetof(Dispatch, jitter) == 360);
static_assert(offsetof(Dispatch, near_z) == 412 && offsetof(Dispatch, flags) == 428);

struct NativeDesc {
    uint32_t dimension, alignment_padding;
    uint64_t alignment, width;
    uint32_t height;
    uint16_t layers, mips;
    uint32_t format, samples, quality, layout, flags;
};
static_assert(sizeof(NativeDesc) == 56 && offsetof(NativeDesc, format) == 32);

using CreateContext = uint32_t (__attribute__((ms_abi)) *)(void**, Header*, const void*);
using DestroyContext = uint32_t (__attribute__((ms_abi)) *)(void**, const void*);
using QueryContext = uint32_t (__attribute__((ms_abi)) *)(void**, Header*);
using DispatchContext = uint32_t (__attribute__((ms_abi)) *)(void**, const Header*);

struct FsrSession {
    void* device;
    void* module;
    void* context;
    CreateContext create;
    DestroyContext destroy;
    QueryContext query;
    DispatchContext dispatch;
    void* depth;
};
static_assert(sizeof(FsrSession) <= temporal_session_bytes);

struct FsrStatus {
    void* attempted_device;
    uint64_t provider_id;
    uint32_t stage, version_result, available_versions, native_interfaces;
    float near_z, far_z, fov_y;
    uint32_t depth_format;
    char name[48];
};
static_assert(sizeof(FsrStatus) == 96);

constexpr uint32_t ffx_ok = 0;
constexpr uint64_t create_upscale = 0x10000, dispatch_upscale = 0x10001, api_version = 0x1000b;
constexpr uint64_t backend_dx12 = 2, get_versions = 4, context_version = 6;
constexpr uint32_t sdk_version = (4u << 22) | (1u << 12) | 2;
constexpr uint32_t depth_inverted = 1u << 3, auto_exposure = 1u << 5, nonlinear_color = 1u << 8;
constexpr uint32_t nonlinear_srgb = 1u << 1;
constexpr uint32_t surface_2d = 2, sampled_by_graphics_and_compute = 12;
// Exact FfxApiSurfaceFormat enum values from AMD FidelityFX SDK 2.4 (ffx_api_types.h).
constexpr uint32_t r16g16b16a16_float = 4u, rgba8_unorm = 10u, b8g8r8a8_unorm = 14u, r16g16_float = 18u;
constexpr uint32_t r32_float = 28u, r32_typeless = 37u, depth_target = 4u, uav = 2u;
constexpr uint32_t sdl_bgra8_unorm = 12u;

void append_str(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u)
        return;
    size_t n = 0u;
    while (n < cap && dst[n])
        ++n;
    for (size_t i = 0u; src[i] && n + 1u < cap; ++i)
        dst[n++] = src[i];
    if (n < cap)
        dst[n] = '\0';
}

void append_uint(char* dst, size_t cap, uint32_t v) {
    char tmp[16];
    size_t n = 0u;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0u; i < n; ++i)
        rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    append_str(dst, cap, rev);
}

void log_ffx_rc(uint32_t level, const char* prefix, uint32_t rc) {
    char buf[160]{};
    append_str(buf, sizeof(buf), prefix);
    append_uint(buf, sizeof(buf), rc);
    dt_fsr_log(level, buf);
}

void* load_fsr_provider_dll() {
    // 1. Prefer mods/fsr/amd_fidelityfx_upscaler_dx12.dll (via mod_dir from DtHostApi).
    const char16_t* mod_dir = dt_fsr_mod_dir_w();
    if (mod_dir && mod_dir[0] != 0) {
        constexpr char16_t kDllName[] = u"amd_fidelityfx_upscaler_dx12.dll";
        char16_t full[560]{};
        size_t pos = 0u;
        while (mod_dir[pos] != 0 && pos + 40u < sizeof(full) / sizeof(full[0])) {
            full[pos] = mod_dir[pos];
            ++pos;
        }
        if (pos > 0u && full[pos - 1u] != u'\\' && full[pos - 1u] != u'/')
            full[pos++] = u'\\';
        for (size_t i = 0u; kDllName[i] != 0 && pos + 1u < sizeof(full) / sizeof(full[0]); ++i)
            full[pos++] = kDllName[i];
        full[pos] = 0;
        constexpr uint32_t kLoadWithAlteredSearchPath = 0x00000008u;
        if (void* mod = dt_load_library(full, nullptr, kLoadWithAlteredSearchPath)) {
            dt_fsr_log(DT_LOG_INFO, "Loaded amd_fidelityfx_upscaler_dx12.dll from mods/fsr/");
            return mod;
        }
    }
    // 2. Fallback to game application directory or System32.
    constexpr uint32_t search_game_and_system = 0x200u | 0x800u;
    if (void* mod = dt_load_library(u"amd_fidelityfx_upscaler_dx12.dll", nullptr, search_game_and_system)) {
        dt_fsr_log(DT_LOG_INFO, "Loaded amd_fidelityfx_upscaler_dx12.dll from game directory / System32");
        return mod;
    }
    return nullptr;
}

Resource surface(void* texture, uint32_t format, uint32_t usage) {
    const auto& description = *static_cast<const TextureInfo*>(texture);
    return {native_texture(texture), surface_2d, format, description.width, description.height,
            description.layers, description.levels, 0, usage, sampled_by_graphics_and_compute};
}

uint32_t native_format(void* texture) {
    using GetDesc = NativeDesc* (__attribute__((ms_abi)) *)(void*, NativeDesc*);
    void* resource = native_texture(texture);
    NativeDesc description{};
    native_method<GetDesc>(resource, 10)(resource, &description);
    return description.format;
}

bool read_projection(const float* matrix, float& near_z, float& far_z, float& fov_y) {
    float w2 = 0, y2 = 0, zw = 0;
    for (unsigned column = 0; column < 12; column += 4) {
        w2 += matrix[column + 3] * matrix[column + 3];
        zw += matrix[column + 2] * matrix[column + 3];
        y2 += matrix[column + 1] * matrix[column + 1];
    }
    if (!(w2 > 0.0f && y2 > 0.0f && zw < 0.0f))
        return false;
    const float slope = zw / w2;
    const float intercept = matrix[14] - slope * matrix[15];
    near_z = intercept / (1.0f - slope);
    far_z = intercept / -slope;
    float cotangent;
    const float ratio = y2 / w2;
    asm("sqrtss %1, %0" : "=x"(cotangent) : "x"(ratio));
    float angle;
    asm("fpatan" : "=t"(angle) : "0"(cotangent), "u"(1.0f) : "st(1)");
    fov_y = 2.0f * angle;
    return near_z > 0.0f && far_z > near_z && __builtin_isfinite(far_z)
           && fov_y > 0.0f && fov_y < 3.141593f;
}

} // namespace

extern "C" {
extern DT_HIDDEN FsrSession dt_fsr_session;
extern DT_HIDDEN FsrStatus dt_fsr_status;
}

namespace fsr_temporal {

bool open(void* sdl_device, void* command, void* color, void* depth, void* motion) {
    auto& sdk = dt_fsr_session;
    auto& status = dt_fsr_status;
    if (status.attempted_device == sdl_device)
        return sdk.module != nullptr;
    status = {};
    status.attempted_device = sdl_device;
    status.stage = 1;

    void* list = d3d12::list_for_sdl_device(command, sdl_device);
    if (!list) {
        dt_fsr_log(DT_LOG_ERROR, "FSR open failed: could not query D3D12 command list from SDL");
        return false;
    }
    void* device = d3d12::child_device(list);
    d3d12::release(list);
    if (!device) {
        dt_fsr_log(DT_LOG_ERROR, "FSR open failed: could not query ID3D12Device from command list");
        return false;
    }
    status.native_interfaces = 1 | (d3d12::same_device(color, device) << 1)
                                 | (d3d12::same_device(depth, device) << 2)
                                 | (d3d12::same_device(motion, device) << 3);
    status.stage = 2;
    if (status.native_interfaces != 15u) {
        log_ffx_rc(DT_LOG_ERROR, "FSR open failed: native D3D12 resource mismatch mask=", status.native_interfaces);
        d3d12::release(device);
        return false;
    }

    void* module = load_fsr_provider_dll();
    if (!module) {
        dt_fsr_log(DT_LOG_WARN,
                   "FSR unavailable: amd_fidelityfx_upscaler_dx12.dll not found in mods/fsr/ or game directory");
        d3d12::release(device);
        return false;
    }

    status.stage = 3;
    const auto create = reinterpret_cast<CreateContext>(dt_get_proc(module, "ffxCreateContext"));
    const auto destroy = reinterpret_cast<DestroyContext>(dt_get_proc(module, "ffxDestroyContext"));
    const auto query = reinterpret_cast<QueryContext>(dt_get_proc(module, "ffxQuery"));
    const auto dispatch = reinterpret_cast<DispatchContext>(dt_get_proc(module, "ffxDispatch"));
    if (!create || !destroy || !query || !dispatch) {
        dt_fsr_log(DT_LOG_ERROR, "FSR open failed: amd_fidelityfx_upscaler_dx12.dll missing required ffx* exports");
        dt_free_library(module);
        d3d12::release(device);
        return false;
    }
    uint64_t count = 0;
    Versions versions{{get_versions, nullptr}, create_upscale, device, &count, nullptr, nullptr};
    status.version_result = query(nullptr, &versions.header);
    status.available_versions = static_cast<uint32_t>(count);
    if (status.version_result != ffx_ok || !count) {
        log_ffx_rc(DT_LOG_ERROR, "FSR open failed: ffxQuery(GET_VERSIONS) returned rc=", status.version_result);
        dt_free_library(module);
        d3d12::release(device);
        return false;
    }
    sdk = {device, module, nullptr, create, destroy, query, dispatch, nullptr};
    status.stage = 4;
    return true;
}

bool create(void*) {
    auto& sdk = dt_fsr_session;
    auto& present = dt_temporal_present;
    auto& status = dt_fsr_status;
    Backend backend{{backend_dx12, nullptr}, sdk.device};
    Version version{{api_version, &backend.header}, sdk_version};
    Create create{{create_upscale, &version.header}, depth_inverted | auto_exposure | nonlinear_color,
                  {present.render_width, present.render_height},
                  {present.output_width, present.output_height}, nullptr};
    present.latest_create = sdk.create(&sdk.context, &create.header, nullptr);
    if (present.latest_create != ffx_ok || !sdk.context) {
        log_ffx_rc(DT_LOG_ERROR, "FSR ffxCreateContext failed: rc=", present.latest_create);
        return false;
    }
    ContextVersion description{{context_version, nullptr}, 0, nullptr};
    status.version_result = sdk.query(&sdk.context, &description.header);
    status.provider_id = description.id;
    for (unsigned i = 0; i + 1 < sizeof(status.name); ++i) {
        const char ch = description.name ? description.name[i] : '\0';
        status.name[i] = ch;
        if (!ch)
            break;
    }
    status.stage = 5;

    char msg[192]{};
    append_str(msg, sizeof(msg), "FSR active (");
    append_str(msg, sizeof(msg), status.name[0] ? status.name : "FidelityFX");
    append_str(msg, sizeof(msg), ", ");
    append_uint(msg, sizeof(msg), present.render_width);
    append_str(msg, sizeof(msg), "x");
    append_uint(msg, sizeof(msg), present.render_height);
    append_str(msg, sizeof(msg), " -> ");
    append_uint(msg, sizeof(msg), present.output_width);
    append_str(msg, sizeof(msg), "x");
    append_uint(msg, sizeof(msg), present.output_height);
    append_str(msg, sizeof(msg), present.mode == mode_dlaa ? ", Native AA)" : ")");
    dt_fsr_log(DT_LOG_INFO, msg);
    return true;
}

bool evaluate(const TemporalInputs& input, bool reset) {
    auto& sdk = dt_fsr_session;
    auto& status = dt_fsr_status;
    auto& present = dt_temporal_present;
    const auto& camera = dt_view_history;
    if (!read_projection(camera.current_vp, status.near_z, status.far_z, status.fov_y))
        return false;
    if (sdk.depth != input.depth) {
        status.depth_format = native_format(input.depth);
        sdk.depth = input.depth;
    }
    constexpr uint32_t dxgi_r32_typeless = 39, dxgi_d32_float = 40;
    if (status.depth_format != dxgi_r32_typeless && status.depth_format != dxgi_d32_float)
        return false;

    const uint32_t out_fmt = (dt_temporal_output_format() == sdl_bgra8_unorm)
        ? b8g8r8a8_unorm
        : r16g16b16a16_float;
    const uint8_t sharp_mode = dt_fsr_effective_sharpness_mode();

    Dispatch dispatch;
    __builtin_memset_inline(&dispatch, 0, sizeof(dispatch));
    dispatch.header.type = dispatch_upscale;
    dispatch.command = input.native_command;
    dispatch.color = surface(input.color, rgba8_unorm, 0);
    dispatch.depth = surface(input.depth, status.depth_format == dxgi_r32_typeless ? r32_typeless : r32_float,
                             depth_target);
    dispatch.motion = surface(input.motion, r16g16_float, 0);
    dispatch.output = surface(present.output, out_fmt, uav);
    float sx = 1.0f, sy = 1.0f;
    cached_jitter_signs(sx, sy);
    dispatch.jitter = {camera.jitter[0] * sx, camera.jitter[1] * sy};
    dispatch.motion_scale = {1.0f, 1.0f};
    dispatch.render_size = {present.render_width, present.render_height};
    dispatch.output_size = {present.output_width, present.output_height};
    dispatch.sharpen = dt_fsr::fsr_sharpness_enabled(sharp_mode);
    dispatch.sharpening = dt_fsr::fsr_sharpness_value(sharp_mode);
    dispatch.elapsed_ms = present.frame_ms;
    dispatch.exposure_multiplier = 1.0f;
    dispatch.reset = reset;
    dispatch.near_z = status.near_z;
    dispatch.far_z = status.far_z;
    dispatch.fov_y = status.fov_y;
    dispatch.units_to_meters = 1.0f;
    dispatch.flags = nonlinear_srgb;
    // FidelityFX restores resource states after dispatch; restore SDL3 descriptor heaps explicitly.
    present.latest_evaluate = sdk.dispatch(&sdk.context, &dispatch.header);
    d3d12::restore_sdl_descriptor_heaps(input.sdl_command, input.native_command);
    if (present.latest_evaluate != ffx_ok) {
        log_ffx_rc(out_fmt == b8g8r8a8_unorm ? DT_LOG_WARN : DT_LOG_ERROR,
                   out_fmt == b8g8r8a8_unorm
                       ? "FSR ffxDispatch failed on BGRA8 output (retrying RGBA16F): rc="
                       : "FSR ffxDispatch failed: rc=",
                   present.latest_evaluate);
        return false;
    }
    status.stage = 6;
    return true;
}

void destroy() {
    auto& sdk = dt_fsr_session;
    if (sdk.context) {
        sdk.destroy(&sdk.context, nullptr);
        sdk.context = nullptr;
    }
    sdk.depth = nullptr;
    dt_fsr_status.depth_format = 0;
}

void close() {
    auto& sdk = dt_fsr_session;
    if (sdk.module) {
        d3d12::release(sdk.device);
        dt_free_library(sdk.module);
    }
    sdk = {};
    dt_fsr_status = {};
}

} // namespace fsr_temporal
