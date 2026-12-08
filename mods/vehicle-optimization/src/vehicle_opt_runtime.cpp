/* Dirt Town Stock Vehicle Optimization — Native Runtime Plugin (vehicle_optimization.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1 (priority 55).
 * Supports Steam App 5275590 Builds 27184849 and 27140130.
 *
 * Capabilities:
 *   1. Redirects stock machines/<name>.mesh and machines/<name>.coarse loads cleanly through
 *      chained ReadPackOrFile hooks to mod-local optimized meshes and matched DIGC LODs.
 *   2. Matches uploaded optimized mesh vertex buffers (byte 27 layer_id < 32 + byte size +
 *      4 KiB head FNV-1a 64-bit hash) to companion .dtuv (8 B/vert MikkTSpace UV+tangent)
 *      GPU vertex buffers, plus a zero-filled 327,680-vert dummy VB for unoptimized meshes.
 *   3. Parses DXBC ISG1/ISGN vertex input signatures on patched mesh_vs (slot 1) & part_vs
 *      (slot 2) to extend SDL_GPUGraphicsPipelineCreateInfo vertex layouts automatically and
 *      bind the companion UV+tangent VB regardless of pipeline/VB bind order.
 *   4. Streams vehicles_baked.dtbak (DTBK v1) into an RGBA8_UNORM Texture2DArray with a
 *      1x1x1 neutral (128,128,255,0) fallback, exposed via the "dt.vehicle_opt" v1 service
 *      for Materials & Shaders (+3 sampler mode) and bound directly for standalone +1 shaders.
 *   5. Registers MOD SETTINGS -> VEHICLE OPTIMIZATION toggle persisted to dt_vehicle_opt.toml
 *      (overrideable via DT_VEHICLE_OPT=on|off).
 */

#include "dt_mod_api.h"
#include "vehicle_opt_core.h"

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    for (size_t i = 0; i < n; ++i)
        d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s) {
        for (size_t i = 0; i < n; ++i)
            d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; --i)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameA(void*, char*, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) void* __stdcall CreateFileA(const char*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) int32_t __stdcall GetFileSizeEx(void*, int64_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall WriteFile(void*, const void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall FindFirstFileExW(const char16_t*, uint32_t, void*, uint32_t, void*, uint32_t);
__declspec(dllimport) int32_t __stdcall FindNextFileW(void*, void*);
__declspec(dllimport) int32_t __stdcall FindClose(void*);
__declspec(dllimport) uint32_t __stdcall GetFileAttributesW(const char16_t*);
__declspec(dllimport) int32_t __stdcall MoveFileExW(const char16_t*, const char16_t*, uint32_t);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

} // extern "C"

namespace {

using namespace dt_vopt;

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kTag[] = "vehicle-opt";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kGenericWrite = 0x40000000u;
constexpr uint32_t kFileShareRead = 1u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kCreateAlways = 2u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kFileAttrDir = 0x10u;
constexpr uint32_t kInvalidFileAttrs = 0xFFFFFFFFu;
constexpr uint32_t kMoveReplaceExisting = 1u;

constexpr uint32_t kSdlShaderFmtDxil = 8u;
constexpr uint32_t kSdlShaderStageVertex = 0u;
constexpr uint32_t kSdlShaderStageFragment = 1u;
constexpr uint32_t kSdlBufferUsageVertex = 1u;
constexpr uint32_t kSdlTexType2DArray = 1u;
constexpr uint32_t kSdlTexFmtRgba8Unorm = 4u;
constexpr uint32_t kSdlTexUsageSampler = 1u;
constexpr uint32_t kSdlFilterLinear = 1u;
constexpr uint32_t kSdlMipLinear = 1u;
constexpr uint32_t kSdlAddrClamp = 2u;
constexpr int kComboHeightRegular = 1 << 2;
constexpr int kSelectableDisabled = 1 << 3;

struct Point {
    float x, y;
};

struct StockStdString {
    const char* data;
    size_t length;
    char inline_buf[16];
};

struct Win32FindDataW {
    uint32_t attributes;
    uint32_t creation_time[2];
    uint32_t last_access_time[2];
    uint32_t last_write_time[2];
    uint32_t size_high;
    uint32_t size_low;
    uint32_t reserved0;
    uint32_t reserved1;
    char16_t file_name[260];
    char16_t alternate_name[14];
};
static_assert(offsetof(Win32FindDataW, file_name) == 44 && sizeof(Win32FindDataW) == 592);

// Exact SDL3 3.2+ GPU ABI structs verified against /usr/include/SDL3/SDL_gpu.h
struct SdlGpuShaderCreateInfo {
    size_t code_size;
    const uint8_t* code;
    const char* entrypoint;
    uint32_t format;
    uint32_t stage;
    uint32_t num_samplers;
    uint32_t num_storage_textures;
    uint32_t num_storage_buffers;
    uint32_t num_uniform_buffers;
    uint32_t props;
};
static_assert(sizeof(SdlGpuShaderCreateInfo) == 56 && offsetof(SdlGpuShaderCreateInfo, num_samplers) == 32);

struct SdlGpuVertexInputState {
    const SdlVertexBufferDesc* vertex_buffer_descriptions;
    uint32_t num_vertex_buffers;
    const SdlVertexAttribute* vertex_attributes;
    uint32_t num_vertex_attributes;
};
static_assert(sizeof(SdlGpuVertexInputState) == 32
              && offsetof(SdlGpuVertexInputState, num_vertex_buffers) == 8
              && offsetof(SdlGpuVertexInputState, vertex_attributes) == 16
              && offsetof(SdlGpuVertexInputState, num_vertex_attributes) == 24);

struct SdlGpuGraphicsPipelineCreateInfo {
    void* vertex_shader;
    void* fragment_shader;
    SdlGpuVertexInputState vertex_input_state;
    uint32_t primitive_type;
    uint8_t rasterizer_state[28];
    uint8_t multisample_state[12];
    uint8_t depth_stencil_state[44];
    uint8_t target_info[24];
    uint32_t props;
};
static_assert(sizeof(SdlGpuGraphicsPipelineCreateInfo) == 168
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, vertex_input_state) == 16
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, primitive_type) == 48
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, target_info) == 136
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, props) == 160);

struct SdlGpuBufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(SdlGpuBufferCreateInfo) == 12);

struct SdlGpuBufferBinding {
    void* buffer;
    uint32_t offset;
};
static_assert(sizeof(SdlGpuBufferBinding) == 16 && offsetof(SdlGpuBufferBinding, offset) == 8);

struct SdlGpuTransferBufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(SdlGpuTransferBufferCreateInfo) == 12);

struct SdlGpuTransferBufferLocation {
    void* transfer_buffer;
    uint32_t offset;
};
static_assert(sizeof(SdlGpuTransferBufferLocation) == 16 && offsetof(SdlGpuTransferBufferLocation, offset) == 8);

struct SdlGpuBufferRegion {
    void* buffer;
    uint32_t offset;
    uint32_t size;
};
static_assert(sizeof(SdlGpuBufferRegion) == 16
              && offsetof(SdlGpuBufferRegion, offset) == 8
              && offsetof(SdlGpuBufferRegion, size) == 12);

struct SdlGpuTextureCreateInfo {
    uint32_t type;
    uint32_t format;
    uint32_t usage;
    uint32_t width;
    uint32_t height;
    uint32_t layer_count_or_depth;
    uint32_t num_levels;
    uint32_t sample_count;
    uint32_t props;
};
static_assert(sizeof(SdlGpuTextureCreateInfo) == 36);

struct SdlGpuSamplerCreateInfo {
    uint32_t min_filter;
    uint32_t mag_filter;
    uint32_t mipmap_mode;
    uint32_t address_mode_u;
    uint32_t address_mode_v;
    uint32_t address_mode_w;
    float mip_lod_bias;
    float max_anisotropy;
    uint32_t compare_op;
    float min_lod;
    float max_lod;
    uint8_t enable_anisotropy;
    uint8_t enable_compare;
    uint8_t padding1;
    uint8_t padding2;
    uint32_t props;
};
static_assert(sizeof(SdlGpuSamplerCreateInfo) == 52 && offsetof(SdlGpuSamplerCreateInfo, props) == 48);

struct SdlGpuTextureTransferInfo {
    void* transfer_buffer;
    uint32_t offset;
    uint32_t pixels_per_row;
    uint32_t rows_per_layer;
};
static_assert(sizeof(SdlGpuTextureTransferInfo) == 24 && offsetof(SdlGpuTextureTransferInfo, offset) == 8);

struct SdlGpuTextureRegion {
    void* texture;
    uint32_t mip_level;
    uint32_t layer;
    uint32_t x, y, z;
    uint32_t w, h, d;
};
static_assert(sizeof(SdlGpuTextureRegion) == 40 && offsetof(SdlGpuTextureRegion, w) == 28);

struct SdlGpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(SdlGpuTextureSamplerBinding) == 16);

struct VehicleOptBuildTable {
    uint32_t load_digm_read_site;
    uint32_t hash_mesh_read_site;
    uint32_t load_coarse_read_site;
    uint32_t read_pack_or_file_target;
    uint32_t upload_mesh_vb_site;
    uint32_t upload_buffer_target;
    uint32_t read_shader_0;
    uint32_t read_shader_1;
    uint32_t read_shader_target;
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t translate;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_available;
    uint32_t ui_draw_label;
    uint32_t ui_set_item_width;
    uint32_t ui_begin_combo;
    uint32_t ui_end_combo;
    uint32_t ui_selectable;
    uint32_t ui_default_focus;
};

constexpr VehicleOptBuildTable kBuild27184849 = {
    0x78666Au, 0xEA1582u, 0xEF9E5Au, 0x13431C0u,
    0xBF6AEEu, 0x13563C0u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0x73200u, 0x780E0u,
    0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
};

constexpr VehicleOptBuildTable kBuild27140130 = {
    0x754BAAu, 0xE4B7C2u, 0xEA1E1Au, 0x12D0480u,
    0xBB0F6Eu, 0x12E3580u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0x0u, 0x0u,
    0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
};

struct SpinLock {
    volatile uint32_t flag;
    void lock() {
        while (__atomic_exchange_n(&flag, 1u, __ATOMIC_ACQUIRE) != 0u) {
            __builtin_ia32_pause();
        }
    }
    void unlock() {
        __atomic_store_n(&flag, 0u, __ATOMIC_RELEASE);
    }
};

struct SpinGuard {
    SpinLock& l;
    explicit SpinGuard(SpinLock& lock_ref) : l(lock_ref) { l.lock(); }
    ~SpinGuard() { l.unlock(); }
};

struct GpuState {
    void* device;
    void* dummy_uv_vb;
    void* baked_tex;
    void* baked_sampler;
    void* neutral_tex;
    void* neutral_sampler;
    uint32_t baked_width;
    uint32_t baked_height;
    uint32_t baked_layers;
    uint32_t baked_mips;
    uint8_t initialized;
    uint8_t baked_loaded;
    HandleMap<kMeshUvMapCap, MeshUvBinding> mesh_uv;
    HandleMap<kShaderMapCap, VsCompanionLayout> vs_shaders;
    HandleMap<kShaderMapCap, uint32_t> baked_fs_shaders;
    HandleMap<kPipelineMapCap, PipelineTrackInfo> pipelines;
    PassBindTracker passes;
};

struct RuntimeState {
    uint8_t initialized;
    uint8_t enabled;
    uint8_t env_forced;
    uint8_t save_failed;
    uint8_t logged_mesh_override;
    uint8_t logged_dtuv_match;
    uint8_t logged_shader_override;
    uint32_t mesh_redirects;
    uint32_t dtuv_uploads;
    char game_dir[kMaxPathLen];
    char mod_dir[kMaxPathLen];
    DtUvCatalog catalog;
    GpuState gpu;
};

RuntimeState g_rt{};
SpinLock g_state_lock{0u};
SpinLock g_init_lock{0u};
void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
char g_host_game_dir[kMaxPathLen]{};
char g_host_mod_dir[kMaxPathLen]{};

using ReadPackOrFileFn = uint8_t (WIN_ABI *)(const StockStdString* path, void* out_std_string);
using UploadBufferFn = void (WIN_ABI *)(void* gpu_ctx, void* gpu_buffer, const void* src_ptr, size_t byte_size, size_t offset);
using ReadShaderFn = void (WIN_ABI *)(void* out_bytes, const StockStdString* path);

using CreateShaderFn = void* (WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (WIN_ABI *)(void* device, void* shader);
using CreatePipelineFn = void* (WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using ReleasePipelineFn = void (WIN_ABI *)(void* device, void* pipeline);
using BeginRenderPassFn = void* (WIN_ABI *)(void* cmd, const void* color_targets, uint32_t num_color, const void* depth_target);
using BindPipelineFn = void (WIN_ABI *)(void* pass, void* pipeline);
using BindVertexBuffersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot, const SdlGpuBufferBinding* bindings, uint32_t num_bindings);
using ReleaseBufferFn = void (WIN_ABI *)(void* device, void* buffer);
using DestroyDeviceFn = void (WIN_ABI *)(void* device);

using CreateBufferFn = void* (WIN_ABI *)(void* device, const SdlGpuBufferCreateInfo* info);
using CreateTextureFn = void* (WIN_ABI *)(void* device, const SdlGpuTextureCreateInfo* info);
using ReleaseTextureFn = void (WIN_ABI *)(void* device, void* tex);
using CreateSamplerFn = void* (WIN_ABI *)(void* device, const SdlGpuSamplerCreateInfo* info);
using ReleaseSamplerFn = void (WIN_ABI *)(void* device, void* sampler);
using CreateTransferFn = void* (WIN_ABI *)(void* device, const SdlGpuTransferBufferCreateInfo* info);
using ReleaseTransferFn = void (WIN_ABI *)(void* device, void* transfer);
using MapTransferFn = void* (WIN_ABI *)(void* device, void* transfer, bool cycle);
using UnmapTransferFn = void (WIN_ABI *)(void* device, void* transfer);
using AcquireCmdBufFn = void* (WIN_ABI *)(void* device);
using BeginCopyFn = void* (WIN_ABI *)(void* cmd);
using UploadToBufferFn = void (WIN_ABI *)(void* copy_pass, const SdlGpuTransferBufferLocation* src, const SdlGpuBufferRegion* dst, bool cycle);
using UploadToTextureFn = void (WIN_ABI *)(void* copy_pass, const SdlGpuTextureTransferInfo* src, const SdlGpuTextureRegion* dst, bool cycle);
using EndCopyFn = void (WIN_ABI *)(void* copy_pass);
using SubmitCmdBufFn = bool (WIN_ABI *)(void* cmd);
using WaitGpuFn = bool (WIN_ABI *)(void* device);
using BindFragSamplersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot, const SdlGpuTextureSamplerBinding* bindings, uint32_t count);

using TranslateFn = const char* (WIN_ABI *)(const char*);
using UiCursorFn = Point (WIN_ABI *)();
using UiSetCursorFn = void (WIN_ABI *)(const Point&);
using UiAvailableFn = Point (WIN_ABI *)();
using UiDrawLabelFn = void (WIN_ABI *)(int, Point, const char*, float, int);
using UiSetItemWidthFn = void (WIN_ABI *)(float);
using UiBeginComboFn = bool (WIN_ABI *)(const char*, const char*, int);
using UiEndComboFn = void (WIN_ABI *)();
using UiSelectableFn = bool (WIN_ABI *)(const char*, bool, int, const Point&);
using UiDefaultFocusFn = void (WIN_ABI *)();

ReadPackOrFileFn g_orig_read_pack[3]{};
UploadBufferFn g_orig_upload_mesh_vb = nullptr;
ReadShaderFn g_orig_read_shader[2]{};

CreateShaderFn g_orig_create_shader = nullptr;
ReleaseShaderFn g_orig_release_shader = nullptr;
CreatePipelineFn g_orig_create_pipeline = nullptr;
ReleasePipelineFn g_orig_release_pipeline = nullptr;
BeginRenderPassFn g_orig_begin_render_pass = nullptr;
BindPipelineFn g_orig_bind_pipeline = nullptr;
BindVertexBuffersFn g_orig_bind_vertex_buffers = nullptr;
ReleaseBufferFn g_orig_release_buffer = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

CreateBufferFn g_sdl_create_buffer = nullptr;
CreateTextureFn g_sdl_create_texture = nullptr;
ReleaseTextureFn g_sdl_release_texture = nullptr;
CreateSamplerFn g_sdl_create_sampler = nullptr;
ReleaseSamplerFn g_sdl_release_sampler = nullptr;
CreateTransferFn g_sdl_create_transfer = nullptr;
ReleaseTransferFn g_sdl_release_transfer = nullptr;
MapTransferFn g_sdl_map_transfer = nullptr;
UnmapTransferFn g_sdl_unmap_transfer = nullptr;
AcquireCmdBufFn g_sdl_acquire_cmdbuf = nullptr;
BeginCopyFn g_sdl_begin_copy = nullptr;
UploadToBufferFn g_sdl_upload_buffer = nullptr;
UploadToTextureFn g_sdl_upload_texture = nullptr;
EndCopyFn g_sdl_end_copy = nullptr;
void* const* g_slot_sdl_submit = nullptr;
WaitGpuFn g_sdl_wait_gpu = nullptr;
BindFragSamplersFn g_sdl_bind_fragment_samplers = nullptr;

TranslateFn g_translate = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiAvailableFn g_ui_available = nullptr;
UiDrawLabelFn g_ui_draw_label = nullptr;
UiSetItemWidthFn g_ui_set_item_width = nullptr;
UiBeginComboFn g_ui_begin_combo = nullptr;
UiEndComboFn g_ui_end_combo = nullptr;
UiSelectableFn g_ui_selectable = nullptr;
UiDefaultFocusFn g_ui_default_focus = nullptr;

inline void* invalid_handle() {
    return reinterpret_cast<void*>(~uintptr_t{0});
}

void log_msg(uint32_t level, const char* msg) {
    if (g_host_log && msg)
        g_host_log(level, kTag, msg);
}

bool sdl_submit_raw(void* cmd) {
    auto fn = g_slot_sdl_submit ? reinterpret_cast<SubmitCmdBufFn>(*g_slot_sdl_submit) : nullptr;
    return fn ? fn(cmd) : false;
}

void ascii_to_wide(const char* src, char16_t* dst, size_t cap) {
    if (cap == 0)
        return;
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0') {
        dst[i] = static_cast<char16_t>(static_cast<unsigned char>(src[i]));
        ++i;
    }
    dst[i] = 0;
}

bool wide_to_ascii(const char16_t* src, char* dst, size_t cap) {
    if (cap == 0)
        return false;
    size_t i = 0;
    while (src[i] != 0) {
        if (i + 1 >= cap || src[i] > 0x7Fu) {
            dst[0] = '\0';
            return false;
        }
        dst[i] = static_cast<char>(src[i]);
        ++i;
    }
    dst[i] = '\0';
    return true;
}

bool win_file_exists(const char* path, void*) {
    char16_t wpath[kMaxPathLen];
    ascii_to_wide(path, wpath, kMaxPathLen);
    const uint32_t attrs = GetFileAttributesW(wpath);
    return attrs != kInvalidFileAttrs && (attrs & kFileAttrDir) == 0u;
}

bool win_read_exact(void* handle, void* dst, uint32_t byte_count) {
    auto* out = static_cast<uint8_t*>(dst);
    uint32_t total = 0u;
    while (total < byte_count) {
        uint32_t chunk = 0u;
        uint32_t want = byte_count - total;
        if (want > (4u * 1024u * 1024u))
            want = 4u * 1024u * 1024u;
        if (!ReadFile(handle, out + total, want, &chunk, nullptr) || chunk == 0u)
            return false;
        total += chunk;
    }
    return true;
}

bool win_read_text_file(const char* path, char* buf, size_t cap, size_t& out_len) {
    out_len = 0;
    if (cap < 2u)
        return false;
    void* handle = CreateFileA(path, kGenericRead, kFileShareRead, nullptr,
                               kOpenExisting, kFileAttrNormal, nullptr);
    if (handle == invalid_handle() || !handle)
        return false;
    uint32_t total = 0u;
    while (total + 1u < cap) {
        uint32_t chunk = 0u;
        const uint32_t want = static_cast<uint32_t>(cap - 1u - total);
        if (!ReadFile(handle, buf + total, want, &chunk, nullptr) || chunk == 0u)
            break;
        total += chunk;
    }
    CloseHandle(handle);
    buf[total] = '\0';
    out_len = total;
    return true;
}

__attribute__((noinline))
bool win_move_replace_ascii(const char* tmp_path, const char* dst_path) {
    char16_t wtmp[kMaxPathLen];
    char16_t wdst[kMaxPathLen];
    ascii_to_wide(tmp_path, wtmp, kMaxPathLen);
    ascii_to_wide(dst_path, wdst, kMaxPathLen);
    return MoveFileExW(wtmp, wdst, kMoveReplaceExisting) != 0;
}

bool win_save_file_atomic(const char* path, const char* data, size_t len) {
    char tmp_path[kMaxPathLen];
    str_copy(tmp_path, sizeof(tmp_path), path);
    if (!str_append(tmp_path, sizeof(tmp_path), ".tmp"))
        return false;
    void* handle = CreateFileA(tmp_path, kGenericWrite, 0u, nullptr,
                               kCreateAlways, kFileAttrNormal, nullptr);
    if (handle == invalid_handle() || !handle)
        return false;
    uint32_t written = 0u;
    const bool write_ok = WriteFile(handle, data, static_cast<uint32_t>(len), &written, nullptr) != 0
        && written == len;
    CloseHandle(handle);
    if (!write_ok)
        return false;
    return win_move_replace_ascii(tmp_path, path);
}

void detect_game_dir(char* out, size_t cap) {
    if (g_host_game_dir[0] != '\0') {
        str_copy(out, cap, g_host_game_dir);
        return;
    }
    out[0] = '\0';
    char exe_path[kMaxPathLen];
    const uint32_t len = GetModuleFileNameA(nullptr, exe_path, sizeof(exe_path) - 1u);
    if (len == 0u || len >= sizeof(exe_path))
        return;
    exe_path[len] = '\0';
    size_t last_sep = 0;
    for (size_t i = 0; i < len; ++i) {
        if (exe_path[i] == '\\' || exe_path[i] == '/')
            last_sep = i;
    }
    if (last_sep > 0)
        str_copy_n(out, cap, exe_path, last_sep);
}

bool save_config_now(bool enabled) {
    if (g_rt.game_dir[0] == '\0')
        return false;
    char cfg_path[kMaxPathLen];
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (!str_append(cfg_path, sizeof(cfg_path), "\\dt_vehicle_opt.toml"))
        return false;
    char content[128];
    const size_t n = serialize_vehicle_opt_config(enabled, content, sizeof(content));
    if (n == 0)
        return false;
    return win_save_file_atomic(cfg_path, content, n);
}

__attribute__((noinline))
void probe_single_dtuv_file(const char* dir_path, const char* file_name, DtUvCatalog& cat) {
    char full[kMaxPathLen];
    str_copy(full, sizeof(full), dir_path);
    if (!str_append(full, sizeof(full), "\\") || !str_append(full, sizeof(full), file_name))
        return;
    void* h = CreateFileA(full, kGenericRead, kFileShareRead, nullptr,
                          kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return;
    int64_t fsize = 0;
    uint8_t raw_hdr[kDtUvHeaderBytes];
    const bool ok = GetFileSizeEx(h, &fsize) != 0 && fsize >= static_cast<int64_t>(kDtUvHeaderBytes)
        && win_read_exact(h, raw_hdr, kDtUvHeaderBytes);
    CloseHandle(h);
    if (!ok)
        return;
    DtUvHeader hdr{};
    if (!parse_dtuv_header(raw_hdr, sizeof(raw_hdr), hdr))
        return;
    if (!validate_dtuv_file_size(hdr, static_cast<uint64_t>(fsize)))
        return;
    catalog_add(cat, hdr, full);
}

__attribute__((noinline))
void scan_dtuv_directory(const char* dir_path, DtUvCatalog& cat) {
    char pattern[kMaxPathLen];
    str_copy(pattern, sizeof(pattern), dir_path);
    if (!str_append(pattern, sizeof(pattern), "\\*.dtuv"))
        return;
    char16_t wpat[kMaxPathLen];
    ascii_to_wide(pattern, wpat, kMaxPathLen);
    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;
    do {
        if ((fd.attributes & kFileAttrDir) != 0u)
            continue;
        char fname[kMaxNameLen];
        if (!wide_to_ascii(fd.file_name, fname, sizeof(fname)) || !is_safe_id(fname))
            continue;
        probe_single_dtuv_file(dir_path, fname, cat);
    } while (FindNextFileW(find, &fd) != 0);
    FindClose(find);
}

void scan_dtuv_catalog(RuntimeState& rt) {
    reset_catalog(rt.catalog);
    if (rt.mod_dir[0] == '\0')
        return;
    constexpr const char* kSubdirs[3] = {"\\assets\\machines", "\\machines", "\\assets"};
    for (const char* sub : kSubdirs) {
        char dir[kMaxPathLen];
        str_copy(dir, sizeof(dir), rt.mod_dir);
        if (str_append(dir, sizeof(dir), sub))
            scan_dtuv_directory(dir, rt.catalog);
    }
}

void ensure_initialized() {
    if (__atomic_load_n(&g_rt.initialized, __ATOMIC_ACQUIRE) != 0u)
        return;
    SpinGuard init_guard(g_init_lock);
    if (g_rt.initialized != 0u)
        return;

    detect_game_dir(g_rt.game_dir, sizeof(g_rt.game_dir));
    str_copy(g_rt.mod_dir, sizeof(g_rt.mod_dir), g_host_mod_dir);
    g_rt.enabled = 1u;
    g_rt.env_forced = 0u;

    char env_val[24];
    zero_bytes(env_val, sizeof(env_val));
    const uint32_t env_len = GetEnvironmentVariableA("DT_VEHICLE_OPT", env_val, sizeof(env_val));
    if (env_len > 0u && env_len < sizeof(env_val)) {
        bool parsed = true;
        if (parse_bool_env(env_val, env_len, parsed)) {
            g_rt.enabled = parsed ? 1u : 0u;
            g_rt.env_forced = 1u;
        }
    }

    if (!g_rt.env_forced && g_rt.game_dir[0] != '\0') {
        char cfg_path[kMaxPathLen];
        str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
        if (str_append(cfg_path, sizeof(cfg_path), "\\dt_vehicle_opt.toml")) {
            char cfg_buf[256];
            size_t cfg_len = 0;
            if (win_read_text_file(cfg_path, cfg_buf, sizeof(cfg_buf), cfg_len)) {
                bool parsed = true;
                if (parse_vehicle_opt_config(cfg_buf, cfg_len, parsed))
                    g_rt.enabled = parsed ? 1u : 0u;
            }
        }
    }

    scan_dtuv_catalog(g_rt);

    char msg[192];
    str_copy(msg, sizeof(msg), "Vehicle Optimization ready (");
    str_append(msg, sizeof(msg), g_rt.enabled ? "Enabled" : "Disabled");
    if (g_rt.env_forced)
        str_append(msg, sizeof(msg), " via DT_VEHICLE_OPT");
    str_append(msg, sizeof(msg), ", ");
    str_append_uint(msg, sizeof(msg), g_rt.catalog.count);
    str_append(msg, sizeof(msg), " .dtuv sidecars indexed)");
    log_msg(DT_LOG_INFO, msg);

    __atomic_store_n(&g_rt.initialized, 1u, __ATOMIC_RELEASE);
}

void* create_clamp_linear_sampler(void* device) {
    SdlGpuSamplerCreateInfo info;
    zero_bytes(&info, sizeof(info));
    info.min_filter = kSdlFilterLinear;
    info.mag_filter = kSdlFilterLinear;
    info.mipmap_mode = kSdlMipLinear;
    info.address_mode_u = kSdlAddrClamp;
    info.address_mode_v = kSdlAddrClamp;
    info.address_mode_w = kSdlAddrClamp;
    info.max_anisotropy = 8.0f;
    info.max_lod = 1000.0f;
    info.enable_anisotropy = 1u;
    return g_sdl_create_sampler(device, &info);
}

void* create_dummy_uv_vb(void* device) {
    constexpr uint32_t kBytes = kDummyUvVerts * kUvStrideBytes;
    SdlGpuBufferCreateInfo binfo{kSdlBufferUsageVertex, kBytes, 0u};
    void* buf = g_sdl_create_buffer(device, &binfo);
    if (!buf)
        return nullptr;

    SdlGpuTransferBufferCreateInfo tb_info{0u, kBytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_orig_release_buffer(device, buf);
        return nullptr;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, buf);
        return nullptr;
    }
    memset(mapped, 0, kBytes);
    g_sdl_unmap_transfer(device, transfer);

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, buf);
        return nullptr;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, buf);
        return nullptr;
    }
    SdlGpuTransferBufferLocation src{transfer, 0u};
    SdlGpuBufferRegion dst{buf, 0u, kBytes};
    g_sdl_upload_buffer(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    return buf;
}

void* create_neutral_baked_texture(void* device) {
    SdlGpuTextureCreateInfo tinfo;
    zero_bytes(&tinfo, sizeof(tinfo));
    tinfo.type = kSdlTexType2DArray;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = 1u;
    tinfo.height = 1u;
    tinfo.layer_count_or_depth = 1u;
    tinfo.num_levels = 1u;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex)
        return nullptr;

    SdlGpuTransferBufferCreateInfo tb_info{0u, 4u, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_texture(device, tex);
        return nullptr;
    }
    auto* mapped = static_cast<uint8_t*>(g_sdl_map_transfer(device, transfer, false));
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return nullptr;
    }
    // Neutral baked normal+AO+bevel: (0.502, 0.502, 1.0, 0.0) -> flat tangent normal, full AO, zero bevel mask.
    mapped[0] = 128u;
    mapped[1] = 128u;
    mapped[2] = 255u;
    mapped[3] = 0u;
    g_sdl_unmap_transfer(device, transfer);

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return nullptr;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return nullptr;
    }
    SdlGpuTextureTransferInfo src{transfer, 0u, 1u, 1u};
    SdlGpuTextureRegion dst{tex, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u};
    g_sdl_upload_texture(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    return tex;
}

bool load_dtbak_to_gpu(void* device, const char* path, void*& out_tex, DtBakHeader& out_hdr) {
    out_tex = nullptr;
    zero_bytes(&out_hdr, sizeof(out_hdr));

    void* h = CreateFileA(path, kGenericRead, kFileShareRead, nullptr,
                          kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return false;

    int64_t fsize = 0;
    uint8_t raw_hdr[kDtBakHeaderBytes];
    uint32_t layer_bytes = 0u;
    uint64_t total_payload = 0u;
    const bool hdr_ok = GetFileSizeEx(h, &fsize) != 0
        && win_read_exact(h, raw_hdr, kDtBakHeaderBytes)
        && parse_dtbak_header(raw_hdr, sizeof(raw_hdr), out_hdr, layer_bytes, total_payload)
        && static_cast<uint64_t>(fsize) == static_cast<uint64_t>(kDtBakHeaderBytes) + total_payload;
    if (!hdr_ok) {
        CloseHandle(h);
        log_msg(DT_LOG_ERROR, "Invalid vehicles_baked.dtbak header or file size; using neutral fallback");
        return false;
    }

    SdlGpuTextureCreateInfo tinfo;
    zero_bytes(&tinfo, sizeof(tinfo));
    tinfo.type = kSdlTexType2DArray;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = out_hdr.width;
    tinfo.height = out_hdr.height;
    tinfo.layer_count_or_depth = out_hdr.layers;
    tinfo.num_levels = out_hdr.mip_levels;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex) {
        CloseHandle(h);
        return false;
    }

    // Stream one layer mip-chain at a time so 23x 2K layers peak at ~21 MiB staging instead of >500 MiB.
    SdlGpuTransferBufferCreateInfo tb_info{0u, layer_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_texture(device, tex);
        CloseHandle(h);
        return false;
    }

    bool ok = true;
    for (uint32_t layer = 0; layer < out_hdr.layers; ++layer) {
        void* mapped = g_sdl_map_transfer(device, transfer, false);
        if (!mapped) {
            ok = false;
            break;
        }
        const bool read_ok = win_read_exact(h, mapped, layer_bytes);
        g_sdl_unmap_transfer(device, transfer);
        if (!read_ok) {
            ok = false;
            break;
        }

        void* cmd = g_sdl_acquire_cmdbuf(device);
        if (!cmd) {
            ok = false;
            break;
        }
        void* copy = g_sdl_begin_copy(cmd);
        if (!copy) {
            sdl_submit_raw(cmd);
            ok = false;
            break;
        }
        uint32_t offset = 0u;
        for (uint32_t mip = 0; mip < out_hdr.mip_levels; ++mip) {
            uint32_t mw = out_hdr.width >> mip;
            uint32_t mh = out_hdr.height >> mip;
            if (mw == 0u) mw = 1u;
            if (mh == 0u) mh = 1u;
            SdlGpuTextureTransferInfo src{transfer, offset, mw, mh};
            SdlGpuTextureRegion dst{tex, mip, layer, 0u, 0u, 0u, mw, mh, 1u};
            g_sdl_upload_texture(copy, &src, &dst, false);
            offset += mw * mh * 4u;
        }
        g_sdl_end_copy(copy);
        sdl_submit_raw(cmd);
        g_sdl_wait_gpu(device);
    }

    g_sdl_release_transfer(device, transfer);
    CloseHandle(h);
    if (!ok) {
        g_sdl_release_texture(device, tex);
        log_msg(DT_LOG_ERROR, "Failed streaming vehicles_baked.dtbak layers to GPU; using neutral fallback");
        return false;
    }

    out_tex = tex;
    return true;
}

void release_all_gpu_resources_for_device(void* target_device) {
    void* old_uv_vbs[kMeshUvMapCap]{};
    uint32_t old_uv_count = 0u;
    void* old_dummy = nullptr;
    void* old_baked_tex = nullptr;
    void* old_baked_smp = nullptr;
    void* old_neutral_tex = nullptr;
    void* old_neutral_smp = nullptr;
    void* old_dev = nullptr;

    {
        SpinGuard guard(g_state_lock);
        auto& gpu = g_rt.gpu;
        if (!gpu.device || (target_device && gpu.device != target_device))
            return;
        old_dev = gpu.device;
        for (uint32_t i = 0; i < kMeshUvMapCap; ++i) {
            if (gpu.mesh_uv.entries[i].active && gpu.mesh_uv.entries[i].value.uv_vb)
                old_uv_vbs[old_uv_count++] = gpu.mesh_uv.entries[i].value.uv_vb;
        }
        old_dummy = gpu.dummy_uv_vb;
        old_baked_tex = gpu.baked_tex;
        old_baked_smp = gpu.baked_sampler;
        old_neutral_tex = gpu.neutral_tex;
        old_neutral_smp = gpu.neutral_sampler;

        gpu.device = nullptr;
        gpu.dummy_uv_vb = nullptr;
        gpu.baked_tex = nullptr;
        gpu.baked_sampler = nullptr;
        gpu.neutral_tex = nullptr;
        gpu.neutral_sampler = nullptr;
        gpu.baked_width = 0u;
        gpu.baked_height = 0u;
        gpu.baked_layers = 0u;
        gpu.baked_mips = 0u;
        gpu.initialized = 0u;
        gpu.baked_loaded = 0u;
        gpu.mesh_uv.clear();
        gpu.vs_shaders.clear();
        gpu.baked_fs_shaders.clear();
        gpu.pipelines.clear();
        gpu.passes.clear();
    }

    if (old_dev) {
        for (uint32_t i = 0; i < old_uv_count; ++i)
            g_orig_release_buffer(old_dev, old_uv_vbs[i]);
        if (old_dummy)
            g_orig_release_buffer(old_dev, old_dummy);
        if (old_baked_tex)
            g_sdl_release_texture(old_dev, old_baked_tex);
        if (old_baked_smp)
            g_sdl_release_sampler(old_dev, old_baked_smp);
        if (old_neutral_tex)
            g_sdl_release_texture(old_dev, old_neutral_tex);
        if (old_neutral_smp)
            g_sdl_release_sampler(old_dev, old_neutral_smp);
    }
}

void ensure_gpu_resources(void* device) {
    if (!device)
        return;
    ensure_initialized();
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device && g_rt.gpu.initialized != 0u)
            return;
    }

    // Serialize one-time GPU resource creation outside g_state_lock so hot bind hooks never stall.
    SpinGuard init_guard(g_init_lock);
    void* prev_dev = nullptr;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device && g_rt.gpu.initialized != 0u)
            return;
        prev_dev = g_rt.gpu.device;
    }
    if (prev_dev && prev_dev != device)
        release_all_gpu_resources_for_device(prev_dev);

    void* dummy_vb = create_dummy_uv_vb(device);
    void* neutral_tex = create_neutral_baked_texture(device);
    void* neutral_smp = create_clamp_linear_sampler(device);

    void* baked_tex = nullptr;
    void* baked_smp = nullptr;
    DtBakHeader hdr{};
    char atlas_path[kMaxPathLen];
    if (resolve_baked_atlas_path(g_rt.mod_dir, g_rt.game_dir, atlas_path, sizeof(atlas_path),
                                 win_file_exists, nullptr)) {
        if (load_dtbak_to_gpu(device, atlas_path, baked_tex, hdr)) {
            baked_smp = create_clamp_linear_sampler(device);
            if (!baked_smp) {
                g_sdl_release_texture(device, baked_tex);
                baked_tex = nullptr;
            }
        }
    }

    {
        SpinGuard guard(g_state_lock);
        auto& gpu = g_rt.gpu;
        gpu.device = device;
        gpu.dummy_uv_vb = dummy_vb;
        gpu.neutral_tex = neutral_tex;
        gpu.neutral_sampler = neutral_smp;
        gpu.baked_tex = baked_tex;
        gpu.baked_sampler = baked_smp;
        if (baked_tex && baked_smp) {
            gpu.baked_loaded = 1u;
            gpu.baked_width = hdr.width;
            gpu.baked_height = hdr.height;
            gpu.baked_layers = hdr.layers;
            gpu.baked_mips = hdr.mip_levels;
        }
        gpu.initialized = 1u;
    }

    if (baked_tex && baked_smp) {
        char msg[192];
        str_copy(msg, sizeof(msg), "Uploaded vehicles_baked.dtbak (");
        str_append_uint(msg, sizeof(msg), hdr.width);
        str_append(msg, sizeof(msg), "x");
        str_append_uint(msg, sizeof(msg), hdr.height);
        str_append(msg, sizeof(msg), " x ");
        str_append_uint(msg, sizeof(msg), hdr.layers);
        str_append(msg, sizeof(msg), " layers, ");
        str_append_uint(msg, sizeof(msg), hdr.mip_levels);
        str_append(msg, sizeof(msg), " mips)");
        log_msg(DT_LOG_INFO, msg);
    } else {
        log_msg(DT_LOG_INFO, "vehicles_baked.dtbak absent; neutral 1x1x1 (128,128,255,0) fallback active");
    }
}

void* upload_dtuv_companion_vb(void* device, const DtUvCatalogEntry& entry) {
    const uint32_t payload_bytes = entry.vertex_count * kUvStrideBytes;
    if (payload_bytes == 0u)
        return nullptr;

    void* h = CreateFileA(entry.file_path, kGenericRead, kFileShareRead, nullptr,
                          kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return nullptr;

    int64_t fsize = 0;
    uint8_t raw_hdr[kDtUvHeaderBytes];
    DtUvHeader hdr{};
    const bool hdr_ok = GetFileSizeEx(h, &fsize) != 0
        && win_read_exact(h, raw_hdr, kDtUvHeaderBytes)
        && parse_dtuv_header(raw_hdr, sizeof(raw_hdr), hdr)
        && validate_dtuv_file_size(hdr, static_cast<uint64_t>(fsize))
        && hdr.vertex_count == entry.vertex_count;
    if (!hdr_ok) {
        CloseHandle(h);
        return nullptr;
    }

    SdlGpuBufferCreateInfo binfo{kSdlBufferUsageVertex, payload_bytes, 0u};
    void* uv_vb = g_sdl_create_buffer(device, &binfo);
    if (!uv_vb) {
        CloseHandle(h);
        return nullptr;
    }

    SdlGpuTransferBufferCreateInfo tb_info{0u, payload_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_orig_release_buffer(device, uv_vb);
        CloseHandle(h);
        return nullptr;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, uv_vb);
        CloseHandle(h);
        return nullptr;
    }
    const bool read_ok = win_read_exact(h, mapped, payload_bytes);
    g_sdl_unmap_transfer(device, transfer);
    CloseHandle(h);
    if (!read_ok) {
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, uv_vb);
        return nullptr;
    }

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, uv_vb);
        return nullptr;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_transfer(device, transfer);
        g_orig_release_buffer(device, uv_vb);
        return nullptr;
    }
    SdlGpuTransferBufferLocation src{transfer, 0u};
    SdlGpuBufferRegion dst{uv_vb, 0u, payload_bytes};
    g_sdl_upload_buffer(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    return uv_vb;
}

uint32_t service_get_baked_binding(void* device, void** out_tex, void** out_sampler) {
    if (!device || !out_tex || !out_sampler)
        return 0u;
    *out_tex = nullptr;
    *out_sampler = nullptr;

    // Fast path: already initialized on this device (typical hot-path during render passes).
    bool need_init = false;
    {
        SpinGuard guard(g_state_lock);
        const auto& gpu = g_rt.gpu;
        if (gpu.device == device && gpu.initialized != 0u) {
            if (g_rt.enabled != 0u && gpu.baked_tex && gpu.baked_sampler) {
                *out_tex = gpu.baked_tex;
                *out_sampler = gpu.baked_sampler;
                return 1u;
            }
            if (gpu.neutral_tex && gpu.neutral_sampler) {
                *out_tex = gpu.neutral_tex;
                *out_sampler = gpu.neutral_sampler;
                return 1u;
            }
            return 0u;
        }
        need_init = true;
    }

    if (need_init)
        ensure_gpu_resources(device);

    SpinGuard guard(g_state_lock);
    const auto& gpu = g_rt.gpu;
    if (gpu.device != device)
        return 0u;
    if (g_rt.enabled != 0u && gpu.baked_tex && gpu.baked_sampler) {
        *out_tex = gpu.baked_tex;
        *out_sampler = gpu.baked_sampler;
        return 1u;
    }
    if (gpu.neutral_tex && gpu.neutral_sampler) {
        *out_tex = gpu.neutral_tex;
        *out_sampler = gpu.neutral_sampler;
        return 1u;
    }
    return 0u;
}

const DtVehicleOptService g_service = {
    DT_VEHICLE_OPT_ABI_VERSION,
    &service_get_baked_binding,
};

template <size_t Site>
uint8_t WIN_ABI read_pack_hook(const StockStdString* stock_path, void* out_std_string) {
    ensure_initialized();
    if (g_rt.enabled != 0u && stock_path && stock_path->data && stock_path->length > 0) {
        char override_path[kMaxPathLen];
        if (resolve_machine_asset_override(g_rt.mod_dir, stock_path->data, override_path,
                                           sizeof(override_path), win_file_exists, nullptr)) {
            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            const uint8_t ok = g_orig_read_pack[Site](&fake, out_std_string);
            if (ok != 0u) {
                g_rt.mesh_redirects++;
                if (!g_rt.logged_mesh_override) {
                    g_rt.logged_mesh_override = 1u;
                    char msg[256];
                    str_copy(msg, sizeof(msg), "Optimized stock vehicle asset active (first hit: ");
                    str_append(msg, sizeof(msg), stock_path->data);
                    str_append(msg, sizeof(msg), ")");
                    log_msg(DT_LOG_INFO, msg);
                }
                return ok;
            }
        }
    }
    return g_orig_read_pack[Site](stock_path, out_std_string);
}

void WIN_ABI upload_mesh_vb_hook(void* gpu_ctx, void* gpu_buffer, const void* src_ptr,
                                 size_t byte_size, size_t offset) {
    g_orig_upload_mesh_vb(gpu_ctx, gpu_buffer, src_ptr, byte_size, offset);
    ensure_initialized();
    if (g_rt.enabled == 0u || !gpu_ctx || !gpu_buffer || !src_ptr || offset != 0u)
        return;

    const DtUvCatalogEntry* entry = catalog_match_vb(
        g_rt.catalog, static_cast<const uint8_t*>(src_ptr), byte_size);
    if (!entry)
        return;

    void* device = *static_cast<void* const*>(gpu_ctx);
    if (!device)
        return;
    ensure_gpu_resources(device);

    void* uv_vb = upload_dtuv_companion_vb(device, *entry);
    if (!uv_vb)
        return;

    MeshUvBinding prev{};
    bool had_prev = false;
    bool stored = false;
    {
        SpinGuard guard(g_state_lock);
        stored = g_rt.gpu.mesh_uv.insert(gpu_buffer, {uv_vb, entry->vertex_count}, &prev, &had_prev);
    }
    if (!stored) {
        g_orig_release_buffer(device, uv_vb);
        log_msg(DT_LOG_WARN, "Companion mesh_vb->uv_vb table full (64 entries); skipped sidecar");
        return;
    }
    if (had_prev && prev.uv_vb && prev.uv_vb != uv_vb)
        g_orig_release_buffer(device, prev.uv_vb);

    g_rt.dtuv_uploads++;
    if (!g_rt.logged_dtuv_match) {
        g_rt.logged_dtuv_match = 1u;
        char msg[192];
        str_copy(msg, sizeof(msg), "Uploaded companion .dtuv stream (layer ");
        str_append_uint(msg, sizeof(msg), entry->layer_id);
        str_append(msg, sizeof(msg), ", ");
        str_append_uint(msg, sizeof(msg), entry->vertex_count);
        str_append(msg, sizeof(msg), " verts)");
        log_msg(DT_LOG_INFO, msg);
    }
}

template <size_t Site>
void WIN_ABI read_shader_hook(void* out_bytes, const StockStdString* stock_path) {
    ensure_initialized();
    if (g_rt.enabled != 0u && stock_path && stock_path->data && stock_path->length > 0) {
        char override_path[kMaxPathLen];
        if (resolve_standalone_shader_override(g_rt.mod_dir, stock_path->data, override_path,
                                               sizeof(override_path), win_file_exists, nullptr)) {
            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            if (!g_rt.logged_shader_override) {
                g_rt.logged_shader_override = 1u;
                char msg[256];
                str_copy(msg, sizeof(msg), "Vehicle shader override active (first hit: ");
                str_append(msg, sizeof(msg), stock_path->data);
                str_append(msg, sizeof(msg), ")");
                log_msg(DT_LOG_INFO, msg);
            }
            g_orig_read_shader[Site](out_bytes, &fake);
            return;
        }
    }
    g_orig_read_shader[Site](out_bytes, stock_path);
}

void* WIN_ABI create_shader_hook(void* device, const SdlGpuShaderCreateInfo* info) {
    ensure_initialized();
    if (device && info && info->code && info->code_size >= 32u && info->format == kSdlShaderFmtDxil) {
        if (info->stage == kSdlShaderStageVertex) {
            VsCompanionLayout layout{};
            if (detect_vs_companion_layout(info->code, info->code_size, layout)) {
                ensure_gpu_resources(device);
                void* shader = g_orig_create_shader(device, info);
                if (shader) {
                    SpinGuard guard(g_state_lock);
                    g_rt.gpu.vs_shaders.insert(shader, layout);
                }
                return shader;
            }
        } else if (info->stage == kSdlShaderStageFragment) {
            uint32_t dxil_samplers = 0u;
            if (parse_dxil_space2_samplers(info->code, info->code_size, dxil_samplers) && dxil_samplers <= 16u) {
                if (dxil_samplers == info->num_samplers + 3u) {
                    // Preload baked texture array outside render passes for Materials +3 sampler vehicle shaders.
                    ensure_gpu_resources(device);
                } else if (dxil_samplers == info->num_samplers + 1u) {
                    // Standalone baked-only shader (+1 space2 sampler): bump sampler count & track binding slot.
                    ensure_gpu_resources(device);
                    SdlGpuShaderCreateInfo mod_info = *info;
                    mod_info.num_samplers = dxil_samplers;
                    void* shader = g_orig_create_shader(device, &mod_info);
                    if (shader) {
                        SpinGuard guard(g_state_lock);
                        g_rt.gpu.baked_fs_shaders.insert(shader, info->num_samplers);
                    }
                    return shader;
                }
            }
        }
    }
    return g_orig_create_shader(device, info);
}

void WIN_ABI release_shader_hook(void* device, void* shader) {
    if (shader) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.vs_shaders.remove(shader);
        g_rt.gpu.baked_fs_shaders.remove(shader);
    }
    g_orig_release_shader(device, shader);
}

void* WIN_ABI create_pipeline_hook(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    VsCompanionLayout vs_layout{};
    bool has_vs = false;
    uint32_t baked_slot = 0u;
    bool has_baked_fs = false;

    if (info) {
        SpinGuard guard(g_state_lock);
        if (info->vertex_shader)
            has_vs = g_rt.gpu.vs_shaders.lookup(info->vertex_shader, vs_layout);
        if (info->fragment_shader)
            has_baked_fs = g_rt.gpu.baked_fs_shaders.lookup(info->fragment_shader, baked_slot);
    }

    const SdlGpuGraphicsPipelineCreateInfo* create_ptr = info;
    SdlGpuGraphicsPipelineCreateInfo mod_info;
    SdlVertexBufferDesc vbs[kMaxPipelineVbs];
    SdlVertexAttribute attrs[kMaxPipelineAttrs];
    uint32_t extended_slot = 0u;

    if (has_vs && info) {
        uint32_t new_vb_count = 0u;
        uint32_t new_attr_count = 0u;
        if (extend_vertex_input_state(
                info->vertex_input_state.vertex_buffer_descriptions,
                info->vertex_input_state.num_vertex_buffers,
                info->vertex_input_state.vertex_attributes,
                info->vertex_input_state.num_vertex_attributes,
                vs_layout, vbs, new_vb_count, attrs, new_attr_count)) {
            mod_info = *info;
            mod_info.vertex_input_state.vertex_buffer_descriptions = vbs;
            mod_info.vertex_input_state.num_vertex_buffers = new_vb_count;
            mod_info.vertex_input_state.vertex_attributes = attrs;
            mod_info.vertex_input_state.num_vertex_attributes = new_attr_count;
            create_ptr = &mod_info;
            extended_slot = vs_layout.companion_slot;
        }
    }

    void* pipeline = g_orig_create_pipeline(device, create_ptr);
    if (pipeline && (extended_slot != 0u || has_baked_fs)) {
        PipelineTrackInfo track{extended_slot, baked_slot, static_cast<uint8_t>(has_baked_fs ? 1u : 0u), {0u, 0u, 0u}};
        SpinGuard guard(g_state_lock);
        g_rt.gpu.pipelines.insert(pipeline, track);
    }
    return pipeline;
}

void WIN_ABI release_pipeline_hook(void* device, void* pipeline) {
    if (pipeline) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.pipelines.remove(pipeline);
    }
    g_orig_release_pipeline(device, pipeline);
}

void* WIN_ABI begin_render_pass_hook(void* cmd, const void* color_targets, uint32_t num_color,
                                     const void* depth_target) {
    void* pass = g_orig_begin_render_pass(cmd, color_targets, num_color, depth_target);
    if (pass) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.passes.on_begin_render_pass(pass);
    }
    return pass;
}

void WIN_ABI bind_pipeline_hook(void* pass, void* pipeline) {
    g_orig_bind_pipeline(pass, pipeline);
    if (!pass)
        return;

    CompanionBindDecision vb_dec{false, 0u, nullptr, 0u};
    bool bind_baked = false;
    uint32_t baked_slot = 0u;
    void* baked_tex = nullptr;
    void* baked_smp = nullptr;

    {
        SpinGuard guard(g_state_lock);
        PipelineTrackInfo info{0u, 0u, 0u, {0u, 0u, 0u}};
        const bool tracked = pipeline ? g_rt.gpu.pipelines.lookup(pipeline, info) : false;
        const bool enabled = (g_rt.enabled != 0u);
        vb_dec = g_rt.gpu.passes.on_bind_pipeline(
            pass, tracked ? info.companion_slot : 0u,
            g_rt.gpu.mesh_uv, g_rt.gpu.dummy_uv_vb, enabled);
        if (tracked && info.has_baked_fs != 0u) {
            baked_slot = info.baked_slot;
            if (enabled && g_rt.gpu.baked_tex && g_rt.gpu.baked_sampler) {
                baked_tex = g_rt.gpu.baked_tex;
                baked_smp = g_rt.gpu.baked_sampler;
                bind_baked = true;
            } else if (g_rt.gpu.neutral_tex && g_rt.gpu.neutral_sampler) {
                baked_tex = g_rt.gpu.neutral_tex;
                baked_smp = g_rt.gpu.neutral_sampler;
                bind_baked = true;
            }
        }
    }

    if (vb_dec.should_bind) {
        SdlGpuBufferBinding binding{vb_dec.buffer, vb_dec.offset};
        g_orig_bind_vertex_buffers(pass, vb_dec.companion_slot, &binding, 1u);
    }
    if (bind_baked) {
        SdlGpuTextureSamplerBinding sampler_binding{baked_tex, baked_smp};
        g_sdl_bind_fragment_samplers(pass, baked_slot, &sampler_binding, 1u);
    }
}

void WIN_ABI bind_vertex_buffers_hook(void* pass, uint32_t first_slot,
                                      const SdlGpuBufferBinding* bindings, uint32_t num_bindings) {
    g_orig_bind_vertex_buffers(pass, first_slot, bindings, num_bindings);
    if (!pass || !bindings || first_slot != 0u || num_bindings == 0u)
        return;

    CompanionBindDecision vb_dec{false, 0u, nullptr, 0u};
    {
        SpinGuard guard(g_state_lock);
        vb_dec = g_rt.gpu.passes.on_bind_slot0_vb(
            pass, bindings[0].buffer, bindings[0].offset,
            g_rt.gpu.mesh_uv, g_rt.gpu.dummy_uv_vb, g_rt.enabled != 0u);
    }
    if (vb_dec.should_bind) {
        SdlGpuBufferBinding binding{vb_dec.buffer, vb_dec.offset};
        g_orig_bind_vertex_buffers(pass, vb_dec.companion_slot, &binding, 1u);
    }
}

void WIN_ABI release_buffer_hook(void* device, void* buffer) {
    void* companion = nullptr;
    if (buffer) {
        SpinGuard guard(g_state_lock);
        MeshUvBinding removed{};
        if (g_rt.gpu.mesh_uv.remove(buffer, &removed))
            companion = removed.uv_vb;
        g_rt.gpu.passes.on_release_buffer(buffer);
    }
    g_orig_release_buffer(device, buffer);
    if (companion && device)
        g_orig_release_buffer(device, companion);
}

void WIN_ABI destroy_device_hook(void* device) {
    if (device)
        release_all_gpu_resources_for_device(device);
    g_orig_destroy_device(device);
}

void on_mod_settings_section(float row_height, void*) {
    ensure_initialized();
    if (!g_ui_cursor || !g_ui_set_cursor || !g_ui_available || !g_ui_draw_label
        || !g_ui_set_item_width || !g_ui_begin_combo || !g_ui_end_combo
        || !g_ui_selectable || !g_ui_default_focus || !g_translate) {
        return;
    }

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float toggle_width = width * 0.47f;
    const char* on = g_translate("On");
    const char* off = g_translate("Off");
    const bool is_on = (g_rt.enabled != 0u);
    const char* preview = g_rt.env_forced
        ? (is_on ? "On (launch override)" : "Off (launch override)")
        : (is_on ? on : off);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Enabled", 0, 0);
    g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(toggle_width);
    if (g_ui_begin_combo("##DtVehOpt_Enabled", preview, kComboHeightRegular)) {
        if (g_rt.env_forced) {
            g_ui_selectable(preview, false, kSelectableDisabled, {});
        } else {
            if (g_ui_selectable(on, is_on, 0, {}) && !is_on) {
                g_rt.enabled = 1u;
                g_rt.save_failed = save_config_now(true) ? 0u : 1u;
                log_msg(DT_LOG_INFO, "Vehicle Optimization set to On (reload save to swap meshes)");
            }
            if (is_on)
                g_ui_default_focus();
            if (g_ui_selectable(off, !is_on, 0, {}) && is_on) {
                g_rt.enabled = 0u;
                g_rt.save_failed = save_config_now(false) ? 0u : 1u;
                log_msg(DT_LOG_INFO, "Vehicle Optimization set to Off (reload save to restore stock meshes)");
            }
            if (!is_on)
                g_ui_default_focus();
            if (g_rt.save_failed)
                g_ui_selectable("Could not save dt_vehicle_opt.toml", false, kSelectableDisabled, {});
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, hook_sdl_thunk) + sizeof(api->hook_sdl_thunk)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

    const VehicleOptBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town build (requires Steam build 27184849 or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_log = api->log;
    if (api->game_dir && api->game_dir[0] != '\0')
        str_copy(g_host_game_dir, sizeof(g_host_game_dir), api->game_dir);
    if (api->mod_dir && api->mod_dir[0] != '\0')
        str_copy(g_host_mod_dir, sizeof(g_host_mod_dir), api->mod_dir);

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;

    // Resolve unhooked SDL3 GPU helpers and UI entry points.
    g_sdl_create_buffer = reinterpret_cast<CreateBufferFn>(api->resolve_rva(0x135C170u + td));
    g_sdl_create_texture = reinterpret_cast<CreateTextureFn>(api->resolve_rva(0x135C1E0u + td));
    g_sdl_release_texture = reinterpret_cast<ReleaseTextureFn>(api->resolve_rva(0x135E940u + td));
    g_sdl_create_sampler = reinterpret_cast<CreateSamplerFn>(api->resolve_rva(0x135C1C0u + td));
    g_sdl_release_sampler = reinterpret_cast<ReleaseSamplerFn>(api->resolve_rva(0x135E920u + td));
    g_sdl_create_transfer = reinterpret_cast<CreateTransferFn>(api->resolve_rva(0x135C1F0u + td));
    g_sdl_release_transfer = reinterpret_cast<ReleaseTransferFn>(api->resolve_rva(0x135E950u + td));
    g_sdl_map_transfer = reinterpret_cast<MapTransferFn>(api->resolve_rva(0x135E3B0u + td));
    g_sdl_unmap_transfer = reinterpret_cast<UnmapTransferFn>(api->resolve_rva(0x135F800u + td));
    g_sdl_acquire_cmdbuf = reinterpret_cast<AcquireCmdBufFn>(api->resolve_rva(0x135BC80u + td));
    g_sdl_begin_copy = reinterpret_cast<BeginCopyFn>(api->resolve_rva(0x135BD70u + td));
    g_sdl_upload_buffer = reinterpret_cast<UploadToBufferFn>(api->resolve_rva(0x135F8C0u + td));
    g_sdl_upload_texture = reinterpret_cast<UploadToTextureFn>(api->resolve_rva(0x135F8D0u + td));
    g_sdl_end_copy = reinterpret_cast<EndCopyFn>(api->resolve_rva(0x135C610u + td));
    g_slot_sdl_submit = static_cast<void* const*>(api->resolve_rva(0x1AE6C28u + sd));
    g_sdl_wait_gpu = reinterpret_cast<WaitGpuFn>(api->resolve_rva(0x135F9A0u + td));
    g_sdl_bind_fragment_samplers = reinterpret_cast<BindFragSamplersFn>(api->resolve_rva(0x135BDF0u + td));

    g_translate = reinterpret_cast<TranslateFn>(api->resolve_rva(tbl->translate));
    g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(tbl->ui_cursor));
    g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(tbl->ui_set_cursor));
    g_ui_available = reinterpret_cast<UiAvailableFn>(api->resolve_rva(tbl->ui_available));
    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(tbl->ui_draw_label));
    g_ui_set_item_width = reinterpret_cast<UiSetItemWidthFn>(api->resolve_rva(tbl->ui_set_item_width));
    g_ui_begin_combo = reinterpret_cast<UiBeginComboFn>(api->resolve_rva(tbl->ui_begin_combo));
    g_ui_end_combo = reinterpret_cast<UiEndComboFn>(api->resolve_rva(tbl->ui_end_combo));
    g_ui_selectable = reinterpret_cast<UiSelectableFn>(api->resolve_rva(tbl->ui_selectable));
    g_ui_default_focus = reinterpret_cast<UiDefaultFocusFn>(api->resolve_rva(tbl->ui_default_focus));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    // 1. Stock vehicle .mesh / .coarse ReadPackOrFile hooks & mesh VB upload hook.
    CHECK_OK(api->hook_call(tbl->load_digm_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_pack[0])), "load_digm_read");
    CHECK_OK(api->hook_call(tbl->hash_mesh_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_pack[1])), "hash_mesh_read");
    CHECK_OK(api->hook_call(tbl->load_coarse_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<2>),
                            reinterpret_cast<void**>(&g_orig_read_pack[2])), "load_coarse_read");
    CHECK_OK(api->hook_call(tbl->upload_mesh_vb_site, tbl->upload_buffer_target,
                            reinterpret_cast<void*>(&upload_mesh_vb_hook),
                            reinterpret_cast<void**>(&g_orig_upload_mesh_vb)), "upload_mesh_vb");

    // 2. Chainable shader read hooks for standalone baked-only shaders (cooperates with materials.dll).
    CHECK_OK(api->hook_call(tbl->read_shader_0, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_shader[0])), "read_shader_0");
    CHECK_OK(api->hook_call(tbl->read_shader_1, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_shader[1])), "read_shader_1");

    // 3. Chainable SDL3 GPU shader/pipeline/pass/buffer/device hooks.
    CHECK_OK(api->hook_sdl_thunk(0x135C1D0u + td, 0x1AE5288u + sd,
                                 reinterpret_cast<void*>(&create_shader_hook),
                                 reinterpret_cast<void**>(&g_orig_create_shader)), "create_shader");
    CHECK_OK(api->hook_sdl_thunk(0x135E930u + td, 0x1AE65D8u + sd,
                                 reinterpret_cast<void*>(&release_shader_hook),
                                 reinterpret_cast<void**>(&g_orig_release_shader)), "release_shader");
    CHECK_OK(api->hook_sdl_thunk(0x135C1B0u + td, 0x1AE5278u + sd,
                                 reinterpret_cast<void*>(&create_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_create_pipeline)), "create_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135E910u + td, 0x1AE65C8u + sd,
                                 reinterpret_cast<void*>(&release_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_release_pipeline)), "release_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135BD80u + td, 0x1AE5060u + sd,
                                 reinterpret_cast<void*>(&begin_render_pass_hook),
                                 reinterpret_cast<void**>(&g_orig_begin_render_pass)), "begin_render_pass");
    CHECK_OK(api->hook_sdl_thunk(0x135BE20u + td, 0x1AE50B0u + sd,
                                 reinterpret_cast<void*>(&bind_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_bind_pipeline)), "bind_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135BE40u + td, 0x1AE50C0u + sd,
                                 reinterpret_cast<void*>(&bind_vertex_buffers_hook),
                                 reinterpret_cast<void**>(&g_orig_bind_vertex_buffers)), "bind_vertex_buffers");
    CHECK_OK(api->hook_sdl_thunk(0x135E8E0u + td, 0x1AE65B0u + sd,
                                 reinterpret_cast<void*>(&release_buffer_hook),
                                 reinterpret_cast<void**>(&g_orig_release_buffer)), "release_buffer");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd,
                                 reinterpret_cast<void*>(&destroy_device_hook),
                                 reinterpret_cast<void**>(&g_orig_destroy_device)), "destroy_device");

#undef CHECK_OK

    // 4. Publish "dt.vehicle_opt" v1 service for Materials & Shaders integration.
    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        const uint32_t rc = api->register_service(DT_VEHICLE_OPT_SERVICE_NAME,
                                                  DT_VEHICLE_OPT_ABI_VERSION,
                                                  &g_service);
        if (rc != DT_MOD_OK)
            api->log(DT_LOG_WARN, kTag, "Could not register dt.vehicle_opt service");
    }

    // 5. Register ESC Pause / Main Menu -> MOD SETTINGS toggle.
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("VEHICLE OPTIMIZATION", &on_mod_settings_section, nullptr);
    }

    ensure_initialized();
    api->log(DT_LOG_INFO, kTag, "Dirt Town Stock Vehicle Optimization plugin initialized");
    return DT_MOD_OK;
}
