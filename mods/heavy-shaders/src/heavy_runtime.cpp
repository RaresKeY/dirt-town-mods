/* Dirt Town Heavy Shaders & Materials — Standalone Runtime Plugin (heavy_shaders.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1 (priority 38).
 * Supports Steam App 5275590 Builds 27184849 and 27140130.
 *
 * Capabilities:
 *   1. Pass A: On-the-fly CPU geometry analyzer hooked at UploadMeshToGPU (VB + IB) baking
 *      welded inward convexity, 3-face sharp corners, crevice cavity AO, local height, and
 *      area-weighted smooth bent normals (GeoVert8, 8 B/vert) into companion GPU VBs for
 *      every uploaded vehicle/prop mesh, with DXBC ISG1 vertex layout extension (mesh_vs
 *      slot 2 + optional standalone slot 1; part_vs slot 3 + optional standalone slot 2).
 *   2. Pass B/C: Dual-build shader override routing, DXBC PSV0 reflection for both space2
 *      samplers (+2 / +3 with "dt.vehicle_opt" v1 cooperation) and space3 cbuffers (cb3),
 *      live 32-byte HeavyParams pushing to fragment slot 3, and .dtmat v1/v2 BC7 atlas upload.
 *   3. Pass D: Embedded clean-room SM 6.2 screen-space GTAO + 5-step sun contact shadows +
 *      colored diffuse bounce compute, separable 5-tap depth/normal bilateral denoise, and
 *      fullscreen gamma-2.2 linear-decoded composite back into scene_tex (0.00 ms bypass
 *      when Master=Off or GTAO=Off).
 *   4. Synchronized live UI in BOTH Settings -> Graphics AND ESC/Main Menu -> MOD SETTINGS
 *      -> HEAVY SHADERS persisted atomically to <game_dir>/dt_heavy_shaders.toml
 *      (overrideable via DT_HEAVY_SHADERS=full|target|vehicles_ao|vehicles|off).
 */

#include "dt_mod_api.h"
#include "dt_vehicle_opt_api.h"
#include "geo_bake.h"
#include "heavy_core.h"
#include "heavy_embedded_shaders.h"

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    while (i + 8 <= n) {
        uint64_t v;
        __builtin_memcpy_inline(&v, s + i, 8);
        __builtin_memcpy_inline(d + i, &v, 8);
        i += 8;
    }
    while (i < n) {
        d[i] = s[i];
        ++i;
    }
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t w = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    while (i + 8 <= n) {
        __builtin_memcpy_inline(d + i, &w, 8);
        i += 8;
    }
    while (i < n) {
        d[i] = b;
        ++i;
    }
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
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameW(void*, char16_t*, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) void* __stdcall CreateFileW(const char16_t*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall WriteFile(void*, const void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) uint32_t __stdcall GetFileAttributesW(const char16_t*);
__declspec(dllimport) int32_t __stdcall MoveFileExW(const char16_t*, const char16_t*, uint32_t);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) int32_t __stdcall QueryPerformanceCounter(int64_t*);
__declspec(dllimport) int32_t __stdcall QueryPerformanceFrequency(int64_t*);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

} // extern "C"

namespace {

using namespace dt_heavy;

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kTag[] = "heavy-shaders";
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
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;

// Verified SDL3 3.2+ GPU constants (/usr/include/SDL3/SDL_gpu.h)
constexpr uint32_t kSdlShaderFmtDxil = 8u;
constexpr uint32_t kSdlShaderStageVertex = 0u;
constexpr uint32_t kSdlShaderStageFragment = 1u;
constexpr uint32_t kSdlBufferUsageVertex = 1u;
constexpr uint32_t kSdlTexType2D = 0u;
constexpr uint32_t kSdlTexType2DArray = 1u;
constexpr uint32_t kSdlTexFmtRgba8Unorm = 4u;
constexpr uint32_t kSdlTexFmtBc7Unorm = 18u;
constexpr uint32_t kSdlTexFmtRgba16Float = 29u;
constexpr uint32_t kSdlTexFmtRgba8Srgb = 52u;
constexpr uint32_t kSdlTexFmtBc7Srgb = 57u;
constexpr uint32_t kSdlTexUsageSampler = 1u;
constexpr uint32_t kSdlTexUsageComputeWriteAndSample = 0x21u;
constexpr uint32_t kSdlFilterNearest = 0u;
constexpr uint32_t kSdlFilterLinear = 1u;
constexpr uint32_t kSdlMipNearest = 0u;
constexpr uint32_t kSdlMipLinear = 1u;
constexpr uint32_t kSdlAddrRepeat = 0u;
constexpr uint32_t kSdlAddrClamp = 2u;
constexpr uint32_t kSdlLoadOpDontCare = 2u;
constexpr uint32_t kSdlStoreOpStore = 0u;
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

struct SdlGpuComputePipelineCreateInfo {
    size_t code_size;
    const uint8_t* code;
    const char* entrypoint;
    uint32_t format;
    uint32_t num_samplers;
    uint32_t num_readonly_storage_textures;
    uint32_t num_readonly_storage_buffers;
    uint32_t num_readwrite_storage_textures;
    uint32_t num_readwrite_storage_buffers;
    uint32_t num_uniform_buffers;
    uint32_t threadcount_x;
    uint32_t threadcount_y;
    uint32_t threadcount_z;
    uint32_t props;
};
static_assert(sizeof(SdlGpuComputePipelineCreateInfo) == 72);

struct SdlGpuStorageTextureBinding {
    void* texture;
    uint32_t mip_level;
    uint32_t layer;
    uint32_t cycle;
};
static_assert(sizeof(SdlGpuStorageTextureBinding) == 24);

struct SdlGpuVertexInputState {
    const SdlVertexBufferDesc* vertex_buffer_descriptions;
    uint32_t num_vertex_buffers;
    const SdlVertexAttribute* vertex_attributes;
    uint32_t num_vertex_attributes;
};
static_assert(sizeof(SdlGpuVertexInputState) == 32);

struct SdlGpuColorBlendState {
    uint32_t src_rgb, dst_rgb, rgb_op, src_alpha, dst_alpha, alpha_op;
    uint8_t write_mask;
    bool enable_blend, enable_write_mask;
    uint8_t pad;
};
struct SdlGpuColorTargetDesc {
    uint32_t format;
    SdlGpuColorBlendState blend;
};
struct SdlGpuTargetInfo {
    const SdlGpuColorTargetDesc* color_target_descriptions;
    uint32_t num_color_targets;
    uint32_t depth_stencil_format;
    bool has_depth_stencil_target;
    uint8_t pad[3];
};
struct SdlGpuGraphicsPipelineCreateInfo {
    void* vertex_shader;
    void* fragment_shader;
    SdlGpuVertexInputState vertex_input_state;
    uint32_t primitive_type;
    uint8_t rasterizer_state[28];
    uint8_t multisample_state[12];
    uint8_t depth_stencil_state[44];
    SdlGpuTargetInfo target_info;
    uint32_t props;
};
static_assert(sizeof(SdlGpuGraphicsPipelineCreateInfo) == 168
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, vertex_input_state) == 16
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, primitive_type) == 48
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, target_info) == 136
              && offsetof(SdlGpuGraphicsPipelineCreateInfo, props) == 160);

struct SdlGpuColorTargetInfo {
    void* texture;
    uint32_t mip_level;
    uint32_t layer_or_depth_plane;
    float clear_color[4];
    uint32_t load_op;
    uint32_t store_op;
    void* resolve_texture;
    uint32_t resolve_mip_level;
    uint32_t resolve_layer;
    bool cycle;
    bool cycle_resolve_texture;
    uint8_t pad1;
    uint8_t pad2;
};
static_assert(sizeof(SdlGpuColorTargetInfo) == 64);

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
static_assert(sizeof(SdlGpuBufferBinding) == 16);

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
static_assert(sizeof(SdlGpuTransferBufferLocation) == 16);

struct SdlGpuBufferRegion {
    void* buffer;
    uint32_t offset;
    uint32_t size;
};
static_assert(sizeof(SdlGpuBufferRegion) == 16);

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

struct SdlGpuTextureLocation {
    void* texture;
    uint32_t mip_level;
    uint32_t layer;
    uint32_t x, y, z;
};
static_assert(sizeof(SdlGpuTextureLocation) == 32);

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
static_assert(sizeof(SdlGpuSamplerCreateInfo) == 52);

struct SdlGpuTextureTransferInfo {
    void* transfer_buffer;
    uint32_t offset;
    uint32_t pixels_per_row;
    uint32_t rows_per_layer;
};
static_assert(sizeof(SdlGpuTextureTransferInfo) == 24);

struct SdlGpuTextureRegion {
    void* texture;
    uint32_t mip_level;
    uint32_t layer;
    uint32_t x, y, z;
    uint32_t w, h, d;
};
static_assert(sizeof(SdlGpuTextureRegion) == 40);

struct SdlGpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(SdlGpuTextureSamplerBinding) == 16);

struct GtaoComputeCB {
    uint32_t out_w, out_h;
    uint32_t full_w, full_h;
    float inv_out_w, inv_out_h;
    float inv_full_w, inv_full_h;
    float proj[4];
    float inv_proj[4];
    float sun_view[4]; // xyz = sun dir in view space, w = slice count
    float ao_params[4]; // x = radius, y = max_px, z = contact_dist, w = frame
};
static_assert(sizeof(GtaoComputeCB) == 96);

struct BilateralComputeCB {
    uint32_t w, h;
    float inv_w, inv_h;
    float dir_x, dir_y;
    float pad0, pad1;
};
static_assert(sizeof(BilateralComputeCB) == 32);

struct PostApplyCB {
    float ao_strength;
    float contact_strength;
    float bounce_strength;
    float is_half_res;
    float ao_w, ao_h;
    float inv_ao_w, inv_ao_h;
};
static_assert(sizeof(PostApplyCB) == 32);

struct HeavyBuildTable {
    uint32_t reload_scene_shaders;
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t renderer_tail_delta;
    uint32_t upload_mesh_vb_site;
    uint32_t upload_mesh_ib_site;
    uint32_t upload_buffer_target;
    uint32_t read_shader_0;
    uint32_t read_shader_1;
    uint32_t read_shader_target;
    uint32_t scene_post_call;
    uint32_t scene_post_target;
    uint32_t imgui_render_sites[4];
    uint32_t imgui_render_target;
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

constexpr HeavyBuildTable kBuild27184849 = {
    0xC19E80u, 0x73200u, 0x780E0u, 0x48u,
    0xBF6AEEu, 0xBF6B14u, 0x13563C0u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
};

constexpr HeavyBuildTable kBuild27140130 = {
    0xBD4040u, 0x0u, 0x0u, 0x0u,
    0xBB0F6Eu, 0xBB0F94u, 0x12E3580u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
};

struct SpinLock {
    volatile uint32_t flag;
    void lock() {
        while (__atomic_exchange_n(&flag, 1u, __ATOMIC_ACQUIRE) != 0u)
            __builtin_ia32_pause();
    }
    void unlock() {
        __atomic_store_n(&flag, 0u, __ATOMIC_RELEASE);
    }
};

struct SpinGuard {
    SpinLock& l;
    explicit SpinGuard(SpinLock& ref) : l(ref) { l.lock(); }
    ~SpinGuard() { l.unlock(); }
};

struct PendingVbEntry {
    void* gpu_ctx;
    void* vb_handle;
    const uint8_t* verts_ptr;
    uint32_t vert_count;
    uint32_t active;
};

struct GpuAtlasState {
    void* device;
    void* albedo_tex;
    void* normal_tex;
    void* bypass_tex;
    void* baked_fallback_tex;
    void* sampler;
    uint32_t loaded_real;
    char loaded_path[kMaxPathLen];
};

struct GtaoGpuState {
    void* device;
    void* gtao_pipe;
    void* bilateral_pipe;
    void* post_pipe;
    void* noise_tex;
    void* point_smp;
    void* linear_smp;
    void* scene_copy_tex;
    void* ao_a_tex;
    void* ao_b_tex;
    void* bounce_a_tex;
    void* bounce_b_tex;
    uint32_t full_w, full_h;
    uint32_t ao_w, ao_h;
    uint32_t frame_index;
    uint8_t pipelines_tried;
    uint8_t pipelines_ok;
};

struct GpuState {
    void* device;
    void* dummy_vb;
    HandleMap<kGeoMapCap, MeshGeoBinding> mesh_geo;
    HandleMap<kShaderMapCap, VsGeoLayout> vs_shaders;
    HandleMap<kShaderMapCap, uint32_t> fs_atlas_shaders;
    HandleMap<kPipelineMapCap, PipelineTrackInfo> pipelines;
    PassBindTracker passes;
    GpuAtlasState atlas;
    GtaoGpuState gtao;
};

struct RuntimeState {
    uint32_t magic;
    uint8_t initialized;
    uint8_t env_forced;
    uint8_t pending_reload;
    uint8_t save_failed;
    uint8_t logged_first_override;
    uint8_t logged_first_bake;
    uint8_t logged_geo_overflow;
    uint8_t logged_gtao_active;
    uint32_t params_seq;
    ParamsPushCache params_cache;
    uint32_t override_hits;
    uint32_t bake_count;
    HeavyConfig cfg;
    char game_dir[kMaxPathLen];
    char mod_dir[kMaxPathLen];
    PendingVbEntry vb_stash[4];
    GpuState gpu;
};

struct BenchState {
    uint8_t enabled;
    uint8_t _pad[3];
    uint32_t count;
    int64_t freq;
    int64_t last_qpc;
    uint32_t samples_us[180];
};
BenchState g_bench{};

RuntimeState g_rt{};
SpinLock g_state_lock{0u};
SpinLock g_init_lock{0u};
volatile uint8_t g_outline_polish_active = 0u;
void* g_heavy_renderer = nullptr;
uint32_t g_renderer_tail_delta = 0x48u;

void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
const void* (*g_host_query_service)(const char*, uint32_t, uint32_t*) = nullptr;
const DtVehicleOptService* g_vehicle_opt_svc = nullptr;
uint8_t g_vehicle_opt_queried = 0u;
char g_host_game_dir[kMaxPathLen]{};
char g_host_mod_dir[kMaxPathLen]{};

// Game & SDL3 GPU function typedefs
using UploadBufferFn = void (WIN_ABI *)(void* gpu_ctx, void* gpu_buffer, const void* src_ptr, size_t byte_size, size_t offset);
using ReadShaderFn = void (WIN_ABI *)(void* out_bytes, const StockStdString* path);
using ReloadShadersFn = uint8_t (WIN_ABI *)(void* renderer);
using ScenePostFn = void (WIN_ABI *)(void* renderer, void* cmd, const float* view_cb);
using ImGuiRenderFn = void (WIN_ABI *)();

using CreateShaderFn = void* (WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (WIN_ABI *)(void* device, void* shader);
using CreatePipelineFn = void* (WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using ReleasePipelineFn = void (WIN_ABI *)(void* device, void* pipeline);
using BeginRenderPassFn = void* (WIN_ABI *)(void* cmd, const void* color_targets, uint32_t num_color, const void* depth_target);
using EndRenderPassFn = void (WIN_ABI *)(void* pass);
using BindPipelineFn = void (WIN_ABI *)(void* pass, void* pipeline);
using BindVertexBuffersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot, const SdlGpuBufferBinding* bindings, uint32_t num_bindings);
using DrawPrimitivesFn = void (WIN_ABI *)(void* pass, uint32_t num_verts, uint32_t num_inst, uint32_t first_vert, uint32_t first_inst);
using ReleaseBufferFn = void (WIN_ABI *)(void* device, void* buffer);
using DestroyDeviceFn = void (WIN_ABI *)(void* device);

using CreateBufferFn = void* (WIN_ABI *)(void* device, const SdlGpuBufferCreateInfo* info);
using CreateComputePipeFn = void* (WIN_ABI *)(void* device, const SdlGpuComputePipelineCreateInfo* info);
using ReleaseComputePipeFn = void (WIN_ABI *)(void* device, void* pipe);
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
using CopyTextureFn = void (WIN_ABI *)(void* copy_pass, const SdlGpuTextureLocation* src, const SdlGpuTextureLocation* dst, uint32_t w, uint32_t h, uint32_t d, bool cycle);
using EndCopyFn = void (WIN_ABI *)(void* copy_pass);
using SubmitCmdBufFn = bool (WIN_ABI *)(void* cmd);
using WaitGpuFn = bool (WIN_ABI *)(void* device);
using BeginComputeFn = void* (WIN_ABI *)(void* cmd, const SdlGpuStorageTextureBinding* tex_binds, uint32_t num_tex, const void* buf_binds, uint32_t num_buf);
using BindComputePipeFn = void (WIN_ABI *)(void* cpass, void* pipe);
using BindComputeSamplersFn = void (WIN_ABI *)(void* cpass, uint32_t first_slot, const SdlGpuTextureSamplerBinding* binds, uint32_t count);
using PushComputeUniformFn = void (WIN_ABI *)(void* cmd, uint32_t slot, const void* data, uint32_t len);
using DispatchComputeFn = void (WIN_ABI *)(void* cpass, uint32_t gx, uint32_t gy, uint32_t gz);
using EndComputeFn = void (WIN_ABI *)(void* cpass);
using BindFragSamplersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot, const SdlGpuTextureSamplerBinding* bindings, uint32_t count);
using PushFragUniformFn = void (WIN_ABI *)(void* cmd, uint32_t slot, const void* data, uint32_t len);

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

// Hooked originals
UploadBufferFn g_orig_upload_mesh_vb = nullptr;
UploadBufferFn g_orig_upload_mesh_ib = nullptr;
ReadShaderFn g_orig_read_shader[2]{};
ScenePostFn g_orig_scene_post = nullptr;
ImGuiRenderFn g_orig_imgui_render[4]{};
CreateShaderFn g_orig_create_shader = nullptr;
ReleaseShaderFn g_orig_release_shader = nullptr;
CreatePipelineFn g_orig_create_pipeline = nullptr;
ReleasePipelineFn g_orig_release_pipeline = nullptr;
BeginRenderPassFn g_orig_begin_render_pass = nullptr;
BindPipelineFn g_orig_bind_pipeline = nullptr;
BindVertexBuffersFn g_orig_bind_vertex_buffers = nullptr;
ReleaseBufferFn g_orig_release_buffer = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

// Resolved unhooked game/SDL3/UI entry points
ReloadShadersFn g_reload_scene_shaders = nullptr;
CreateBufferFn g_sdl_create_buffer = nullptr;
CreateComputePipeFn g_sdl_create_compute_pipe = nullptr;
ReleaseComputePipeFn g_sdl_release_compute_pipe = nullptr;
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
CopyTextureFn g_sdl_copy_texture = nullptr;
EndCopyFn g_sdl_end_copy = nullptr;
void* const* g_slot_sdl_submit = nullptr;
WaitGpuFn g_sdl_wait_gpu = nullptr;
BeginComputeFn g_sdl_begin_compute = nullptr;
BindComputePipeFn g_sdl_bind_compute_pipe = nullptr;
BindComputeSamplersFn g_sdl_bind_compute_samplers = nullptr;
PushComputeUniformFn g_sdl_push_compute_uniform = nullptr;
DispatchComputeFn g_sdl_dispatch_compute = nullptr;
EndComputeFn g_sdl_end_compute = nullptr;
BindFragSamplersFn g_sdl_bind_fragment_samplers = nullptr;
PushFragUniformFn g_sdl_push_fragment_uniform = nullptr;
DrawPrimitivesFn g_sdl_draw_primitives = nullptr;
EndRenderPassFn g_sdl_end_render_pass = nullptr;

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

void* win_alloc(size_t bytes) {
    if (bytes == 0u)
        return nullptr;
    return VirtualAlloc(nullptr, bytes, kMemCommitReserve, kPageReadWrite);
}

void win_free(void* ptr) {
    if (ptr)
        VirtualFree(ptr, 0u, kMemRelease);
}

__attribute__((noinline))
void* win_open_read_utf8(const char* path) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_wide(path, wpath, kMaxPathLen))
        return invalid_handle();
    return CreateFileW(wpath, kGenericRead, kFileShareRead, nullptr,
                       kOpenExisting, kFileAttrNormal, nullptr);
}

__attribute__((noinline))
void* win_open_write_utf8(const char* path) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_wide(path, wpath, kMaxPathLen))
        return invalid_handle();
    return CreateFileW(wpath, kGenericWrite, 0u, nullptr,
                       kCreateAlways, kFileAttrNormal, nullptr);
}

__attribute__((noinline))
bool win_file_exists(const char* path, void*) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_wide(path, wpath, kMaxPathLen))
        return false;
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
    void* handle = win_open_read_utf8(path);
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
bool win_move_replace_utf8(const char* tmp_path, const char* dst_path) {
    char16_t wtmp[kMaxPathLen];
    char16_t wdst[kMaxPathLen];
    if (!utf8_to_wide(tmp_path, wtmp, kMaxPathLen) || !utf8_to_wide(dst_path, wdst, kMaxPathLen))
        return false;
    return MoveFileExW(wtmp, wdst, kMoveReplaceExisting) != 0;
}

__attribute__((noinline))
bool win_save_file_atomic(const char* path, const char* data, size_t len) {
    char tmp_path[kMaxPathLen];
    str_copy(tmp_path, sizeof(tmp_path), path);
    if (!str_append(tmp_path, sizeof(tmp_path), ".tmp"))
        return false;
    void* handle = win_open_write_utf8(tmp_path);
    if (handle == invalid_handle() || !handle)
        return false;
    uint32_t written = 0u;
    const bool write_ok = WriteFile(handle, data, static_cast<uint32_t>(len), &written, nullptr) != 0
        && written == len;
    CloseHandle(handle);
    if (!write_ok)
        return false;
    return win_move_replace_utf8(tmp_path, path);
}

__attribute__((noinline))
void detect_game_dir(char* out, size_t cap) {
    if (g_host_game_dir[0] != '\0') {
        str_copy(out, cap, g_host_game_dir);
        return;
    }
    out[0] = '\0';
    char16_t wexe[kMaxPathLen];
    const uint32_t wlen = GetModuleFileNameW(nullptr, wexe, kMaxPathLen - 1u);
    if (wlen == 0u || wlen >= kMaxPathLen)
        return;
    wexe[wlen] = 0;
    char exe_path[kMaxPathLen];
    if (!wide_to_utf8(wexe, exe_path, sizeof(exe_path)))
        return;
    const size_t len = str_len(exe_path);
    size_t last_sep = 0;
    for (size_t i = 0; i < len; ++i) {
        if (exe_path[i] == '\\' || exe_path[i] == '/')
            last_sep = i;
    }
    if (last_sep > 0)
        str_copy_n(out, cap, exe_path, last_sep);
}

bool save_heavy_config_now(const HeavyConfig& cfg) {
    if (g_rt.game_dir[0] == '\0')
        return false;
    char cfg_path[kMaxPathLen];
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (!str_append(cfg_path, sizeof(cfg_path), "\\dt_heavy_shaders.toml"))
        return false;
    char out[768];
    const size_t n = serialize_heavy_config(cfg, out, sizeof(out));
    if (n == 0u)
        return false;
    return win_save_file_atomic(cfg_path, out, n);
}

void resolve_vehicle_opt_service() {
    if (g_vehicle_opt_queried || !g_host_query_service)
        return;
    g_vehicle_opt_queried = 1u;
    uint32_t ver = 0u;
    const auto* svc = static_cast<const DtVehicleOptService*>(
        g_host_query_service(DT_VEHICLE_OPT_SERVICE_NAME, 1u, &ver));
    if (svc && ver >= 1u && svc->abi_version >= 1u && svc->get_baked_binding) {
        g_vehicle_opt_svc = svc;
        log_msg(DT_LOG_INFO, "Connected to dt.vehicle_opt v1 service (+3 sampler & companion slot cooperation)");
    }
}

void on_post_init(void*) {
    resolve_vehicle_opt_service();
}

void ensure_initialized();

uint8_t svc_is_outline_polish_active() {
    ensure_initialized();
    return __atomic_load_n(&g_outline_polish_active, __ATOMIC_ACQUIRE);
}

const DtHeavyShadersService g_heavy_shaders_service = {
    DT_HEAVY_SHADERS_ABI_VERSION,
    static_cast<uint32_t>(sizeof(DtHeavyShadersService)),
    &svc_is_outline_polish_active,
};

void ensure_initialized() {
    if (__atomic_load_n(&g_rt.initialized, __ATOMIC_ACQUIRE) != 0u)
        return;
    SpinGuard init_guard(g_init_lock);
    if (g_rt.initialized != 0u)
        return;

    g_rt.magic = kStateMagic;
    default_config(g_rt.cfg);
    detect_game_dir(g_rt.game_dir, sizeof(g_rt.game_dir));
    str_copy(g_rt.mod_dir, sizeof(g_rt.mod_dir), g_host_mod_dir);
    g_rt.env_forced = 0u;
    g_rt.params_seq = 1u;
    g_rt.params_cache.reset();

    if (g_rt.game_dir[0] != '\0') {
        char cfg_path[kMaxPathLen];
        str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
        if (str_append(cfg_path, sizeof(cfg_path), "\\dt_heavy_shaders.toml")) {
            char cfg_buf[1536];
            size_t cfg_len = 0;
            if (win_read_text_file(cfg_path, cfg_buf, sizeof(cfg_buf), cfg_len))
                parse_heavy_config(cfg_buf, cfg_len, g_rt.cfg);
        }
    }

    char env_val[48];
    zero_bytes(env_val, sizeof(env_val));
    const uint32_t env_len = GetEnvironmentVariableA("DT_HEAVY_SHADERS", env_val, sizeof(env_val));
    if (env_len > 0u && env_len < sizeof(env_val)) {
        if (parse_heavy_env_token(env_val, env_len, g_rt.cfg))
            g_rt.env_forced = 1u;
    }

    __atomic_store_n(&g_outline_polish_active, is_outline_polish_active(g_rt.cfg) ? 1u : 0u, __ATOMIC_RELEASE);

    char bench_env[8];
    zero_bytes(bench_env, sizeof(bench_env));
    if (GetEnvironmentVariableA("DT_HEAVY_BENCH", bench_env, sizeof(bench_env)) > 0u && bench_env[0] == '1') {
        QueryPerformanceFrequency(&g_bench.freq);
        g_bench.enabled = (g_bench.freq > 0) ? 1u : 0u;
        g_bench.count = 0u;
        g_bench.last_qpc = 0;
    }

    char msg[192];
    str_copy(msg, sizeof(msg), "Heavy Shaders ready (preset: ");
    str_append(msg, sizeof(msg), preset_label(detect_preset(g_rt.cfg)));
    if (g_rt.env_forced)
        str_append(msg, sizeof(msg), ", locked by DT_HEAVY_SHADERS");
    str_append(msg, sizeof(msg), ")");
    log_msg(DT_LOG_INFO, msg);

    __atomic_store_n(&g_rt.initialized, 1u, __ATOMIC_RELEASE);
}

// ---------- GPU Resource Management (Geo VB, Atlas, GTAO) ----------

void release_gtao_targets(GtaoGpuState& gtao, void* device) {
    if (!device)
        return;
    if (gtao.scene_copy_tex) { g_sdl_release_texture(device, gtao.scene_copy_tex); gtao.scene_copy_tex = nullptr; }
    if (gtao.ao_a_tex)       { g_sdl_release_texture(device, gtao.ao_a_tex);       gtao.ao_a_tex = nullptr; }
    if (gtao.ao_b_tex)       { g_sdl_release_texture(device, gtao.ao_b_tex);       gtao.ao_b_tex = nullptr; }
    if (gtao.bounce_a_tex)   { g_sdl_release_texture(device, gtao.bounce_a_tex);   gtao.bounce_a_tex = nullptr; }
    if (gtao.bounce_b_tex)   { g_sdl_release_texture(device, gtao.bounce_b_tex);   gtao.bounce_b_tex = nullptr; }
    gtao.full_w = 0u;
    gtao.full_h = 0u;
    gtao.ao_w = 0u;
    gtao.ao_h = 0u;
}

void release_gtao_all(GtaoGpuState& gtao, void* device) {
    if (device) {
        release_gtao_targets(gtao, device);
        if (gtao.gtao_pipe)      g_sdl_release_compute_pipe(device, gtao.gtao_pipe);
        if (gtao.bilateral_pipe) g_sdl_release_compute_pipe(device, gtao.bilateral_pipe);
        if (gtao.post_pipe)      g_orig_release_pipeline(device, gtao.post_pipe);
        if (gtao.noise_tex)      g_sdl_release_texture(device, gtao.noise_tex);
        if (gtao.point_smp)      g_sdl_release_sampler(device, gtao.point_smp);
        if (gtao.linear_smp)     g_sdl_release_sampler(device, gtao.linear_smp);
    }
    zero_bytes(&gtao, sizeof(gtao));
}

void release_atlas_gpu(GpuAtlasState& atlas, bool release_aux) {
    if (atlas.device) {
        if (atlas.albedo_tex) g_sdl_release_texture(atlas.device, atlas.albedo_tex);
        if (atlas.normal_tex) g_sdl_release_texture(atlas.device, atlas.normal_tex);
        if (release_aux && atlas.bypass_tex) g_sdl_release_texture(atlas.device, atlas.bypass_tex);
        if (release_aux && atlas.baked_fallback_tex) g_sdl_release_texture(atlas.device, atlas.baked_fallback_tex);
        if (atlas.sampler) g_sdl_release_sampler(atlas.device, atlas.sampler);
    }
    atlas.albedo_tex = nullptr;
    atlas.normal_tex = nullptr;
    if (release_aux) {
        atlas.bypass_tex = nullptr;
        atlas.baked_fallback_tex = nullptr;
    }
    atlas.sampler = nullptr;
    atlas.loaded_real = 0u;
    atlas.loaded_path[0] = '\0';
}

__attribute__((noinline))
void release_all_gpu_resources_for_device(void* target_device) {
    void* old_geo_vbs[kGeoMapCap]{};
    uint32_t old_geo_count = 0u;
    void* old_dummy = nullptr;
    void* old_dev = nullptr;
    GpuAtlasState old_atlas{};
    GtaoGpuState old_gtao{};

    {
        SpinGuard guard(g_state_lock);
        auto& gpu = g_rt.gpu;
        const bool match_main = (gpu.device != nullptr && (!target_device || gpu.device == target_device));
        const bool match_atlas = (gpu.atlas.device != nullptr && (!target_device || gpu.atlas.device == target_device));
        const bool match_gtao = (gpu.gtao.device != nullptr && (!target_device || gpu.gtao.device == target_device));
        if (!match_main && !match_atlas && !match_gtao)
            return;

        if (match_main) {
            old_dev = gpu.device;
            for (uint32_t i = 0; i < kGeoMapCap; ++i) {
                if (gpu.mesh_geo.entries[i].active && gpu.mesh_geo.entries[i].value.geo_vb)
                    old_geo_vbs[old_geo_count++] = gpu.mesh_geo.entries[i].value.geo_vb;
            }
            old_dummy = gpu.dummy_vb;
            gpu.device = nullptr;
            gpu.dummy_vb = nullptr;
            gpu.mesh_geo.clear();
            gpu.vs_shaders.clear();
            gpu.fs_atlas_shaders.clear();
            gpu.pipelines.clear();
            gpu.passes.clear();
            g_rt.params_cache.reset();
        }
        if (match_atlas) {
            old_atlas = gpu.atlas;
            zero_bytes(&gpu.atlas, sizeof(gpu.atlas));
        }
        if (match_gtao) {
            old_gtao = gpu.gtao;
            zero_bytes(&gpu.gtao, sizeof(gpu.gtao));
        }
    }

    if (old_dev) {
        for (uint32_t i = 0; i < old_geo_count; ++i)
            g_orig_release_buffer(old_dev, old_geo_vbs[i]);
        if (old_dummy)
            g_orig_release_buffer(old_dev, old_dummy);
    }
    if (old_atlas.device)
        release_atlas_gpu(old_atlas, true);
    if (old_gtao.device)
        release_gtao_all(old_gtao, old_gtao.device);
}

void* upload_vertex_buffer_bytes(void* device, const void* src_bytes, uint32_t byte_size) {
    if (!device || !src_bytes || byte_size == 0u)
        return nullptr;
    SdlGpuBufferCreateInfo binfo{kSdlBufferUsageVertex, byte_size, 0u};
    void* buf = g_sdl_create_buffer(device, &binfo);
    if (!buf)
        return nullptr;

    SdlGpuTransferBufferCreateInfo tb_info{0u, byte_size, 0u};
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
    memcpy(mapped, src_bytes, byte_size);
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
    SdlGpuBufferRegion dst{buf, 0u, byte_size};
    g_sdl_upload_buffer(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    return buf;
}

void* create_zero_dummy_vb(void* device) {
    constexpr uint32_t kBytes = kDummyGeoVerts * kGeoStrideBytes;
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

void ensure_geo_dummy_vb(void* device) {
    if (!device)
        return;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device && g_rt.gpu.dummy_vb != nullptr)
            return;
    }
    SpinGuard init_guard(g_init_lock);
    void* prev_dev = nullptr;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device && g_rt.gpu.dummy_vb != nullptr)
            return;
        prev_dev = g_rt.gpu.device;
    }
    if (prev_dev && prev_dev != device)
        release_all_gpu_resources_for_device(prev_dev);

    void* dummy = create_zero_dummy_vb(device);
    SpinGuard guard(g_state_lock);
    g_rt.gpu.device = device;
    g_rt.gpu.dummy_vb = dummy;
}

void ensure_baked_fallback_texture(void* device) {
    if (!device)
        return;
    auto& atlas = g_rt.gpu.atlas;
    if (atlas.baked_fallback_tex && atlas.device == device)
        return;
    SdlGpuTextureCreateInfo tinfo{};
    tinfo.type = kSdlTexType2DArray;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = 1u;
    tinfo.height = 1u;
    tinfo.layer_count_or_depth = 1u;
    tinfo.num_levels = 1u;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex)
        return;

    SdlGpuTransferBufferCreateInfo tb_info{0u, 4u, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_texture(device, tex);
        return;
    }
    auto* mapped = static_cast<uint8_t*>(g_sdl_map_transfer(device, transfer, false));
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    mapped[0] = 128u;
    mapped[1] = 128u;
    mapped[2] = 255u;
    mapped[3] = 0u;
    g_sdl_unmap_transfer(device, transfer);

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    SdlGpuTextureTransferInfo src{transfer, 0u, 1u, 1u};
    SdlGpuTextureRegion dst{tex, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u};
    g_sdl_upload_texture(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    atlas.baked_fallback_tex = tex;
}

void ensure_bypass_texture(void* device) {
    if (!device)
        return;
    auto& atlas = g_rt.gpu.atlas;
    if (atlas.bypass_tex && atlas.device == device)
        return;
    SdlGpuTextureCreateInfo tinfo{};
    tinfo.type = kSdlTexType2DArray;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = 1u;
    tinfo.height = 1u;
    tinfo.layer_count_or_depth = kDtMatMaxLayers;
    tinfo.num_levels = 1u;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex)
        return;

    SdlGpuTransferBufferCreateInfo tb_info{0u, kDtMatMaxLayers * 4u, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_texture(device, tex);
        return;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    memset(mapped, 0, kDtMatMaxLayers * 4u);
    g_sdl_unmap_transfer(device, transfer);

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_texture(device, tex);
        return;
    }
    for (uint32_t layer = 0; layer < kDtMatMaxLayers; ++layer) {
        SdlGpuTextureTransferInfo src{transfer, layer * 4u, 1u, 1u};
        SdlGpuTextureRegion dst{tex, 0u, layer, 0u, 0u, 0u, 1u, 1u, 1u};
        g_sdl_upload_texture(copy, &src, &dst, false);
    }
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    atlas.bypass_tex = tex;
}

bool upload_atlas_textures(void* device, const DtMatHeader& hdr, uint32_t array_bytes,
                           void* transfer_buf, GpuAtlasState& atlas) {
    SdlGpuTextureCreateInfo tinfo{};
    tinfo.type = kSdlTexType2DArray;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = hdr.width;
    tinfo.height = hdr.height;
    tinfo.layer_count_or_depth = hdr.layers;
    tinfo.num_levels = hdr.mip_levels;

    const bool bc7 = is_dtmat_bc7(hdr.version);
    tinfo.format = bc7 ? kSdlTexFmtBc7Srgb : kSdlTexFmtRgba8Srgb;
    void* albedo_tex = g_sdl_create_texture(device, &tinfo);
    tinfo.format = bc7 ? kSdlTexFmtBc7Unorm : kSdlTexFmtRgba8Unorm;
    void* normal_tex = g_sdl_create_texture(device, &tinfo);

    SdlGpuSamplerCreateInfo smp{};
    smp.min_filter = kSdlFilterLinear;
    smp.mag_filter = kSdlFilterLinear;
    smp.mipmap_mode = kSdlMipLinear;
    smp.address_mode_u = kSdlAddrRepeat;
    smp.address_mode_v = kSdlAddrRepeat;
    smp.address_mode_w = kSdlAddrClamp;
    smp.max_anisotropy = 8.0f;
    smp.max_lod = 1000.0f;
    smp.enable_anisotropy = 1u;
    void* sampler = g_sdl_create_sampler(device, &smp);

    if (!albedo_tex || !normal_tex || !sampler) {
        if (albedo_tex) g_sdl_release_texture(device, albedo_tex);
        if (normal_tex) g_sdl_release_texture(device, normal_tex);
        if (sampler) g_sdl_release_sampler(device, sampler);
        return false;
    }

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_texture(device, albedo_tex);
        g_sdl_release_texture(device, normal_tex);
        g_sdl_release_sampler(device, sampler);
        return false;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        g_sdl_release_texture(device, albedo_tex);
        g_sdl_release_texture(device, normal_tex);
        g_sdl_release_sampler(device, sampler);
        return false;
    }

    void* targets[2] = {albedo_tex, normal_tex};
    for (uint32_t arr = 0; arr < 2u; ++arr) {
        uint32_t offset = arr * array_bytes;
        for (uint32_t layer = 0; layer < hdr.layers; ++layer) {
            uint32_t mw = hdr.width;
            uint32_t mh = hdr.height;
            for (uint32_t mip = 0; mip < hdr.mip_levels; ++mip) {
                const uint32_t ppr = dtmat_transfer_stride_texels(mw, hdr.version);
                const uint32_t rpl = dtmat_transfer_stride_texels(mh, hdr.version);
                SdlGpuTextureTransferInfo src{transfer_buf, offset, ppr, rpl};
                SdlGpuTextureRegion dst{targets[arr], mip, layer, 0u, 0u, 0u, mw, mh, 1u};
                g_sdl_upload_texture(copy, &src, &dst, false);
                offset += dtmat_mip_bytes(mw, mh, hdr.version);
                if (mw > 1u) mw >>= 1;
                if (mh > 1u) mh >>= 1;
            }
        }
    }

    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);

    atlas.device = device;
    atlas.albedo_tex = albedo_tex;
    atlas.normal_tex = normal_tex;
    atlas.sampler = sampler;
    return true;
}

bool upload_fallback_atlas(void* device, GpuAtlasState& atlas) {
    DtMatHeader hdr{kDtMatMagic, kDtMatVersionRgba8, 1u, 1u, kDtMatMaxLayers, 1u, 2u, kDtMatMaxLayers * 8u};
    const uint32_t array_bytes = kDtMatMaxLayers * 4u;
    SdlGpuTransferBufferCreateInfo tb_info{0u, hdr.data_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer)
        return false;
    auto* mapped = static_cast<uint8_t*>(g_sdl_map_transfer(device, transfer, false));
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        return false;
    }
    for (uint32_t i = 0; i < kDtMatMaxLayers; ++i) {
        mapped[i * 4u + 0u] = 128u;
        mapped[i * 4u + 1u] = 128u;
        mapped[i * 4u + 2u] = 128u;
        mapped[i * 4u + 3u] = 128u;
        mapped[array_bytes + i * 4u + 0u] = 128u;
        mapped[array_bytes + i * 4u + 1u] = 128u;
        mapped[array_bytes + i * 4u + 2u] = 204u;
        mapped[array_bytes + i * 4u + 3u] = 0u;
    }
    g_sdl_unmap_transfer(device, transfer);
    const bool ok = upload_atlas_textures(device, hdr, array_bytes, transfer, atlas);
    g_sdl_release_transfer(device, transfer);
    if (ok) {
        atlas.loaded_real = 0u;
        atlas.loaded_path[0] = '\0';
        log_msg(DT_LOG_INFO, "materials.dtmat absent; bound 1x1x32 neutral PBR fallback");
    }
    return ok;
}

bool load_dtmat_file_to_gpu(void* device, const char* path, GpuAtlasState& atlas) {
    void* handle = win_open_read_utf8(path);
    if (handle == invalid_handle() || !handle)
        return false;

    DtMatHeader hdr{};
    uint32_t array_bytes = 0u;
    if (!win_read_exact(handle, &hdr, sizeof(hdr)) || !validate_dtmat_header(hdr, array_bytes)) {
        CloseHandle(handle);
        log_msg(DT_LOG_ERROR, "Invalid materials.dtmat header; using neutral fallback");
        return false;
    }

    SdlGpuTransferBufferCreateInfo tb_info{0u, hdr.data_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        CloseHandle(handle);
        return false;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        CloseHandle(handle);
        return false;
    }
    const bool read_ok = win_read_exact(handle, mapped, hdr.data_bytes);
    g_sdl_unmap_transfer(device, transfer);
    CloseHandle(handle);
    if (!read_ok) {
        g_sdl_release_transfer(device, transfer);
        return false;
    }

    const bool ok = upload_atlas_textures(device, hdr, array_bytes, transfer, atlas);
    g_sdl_release_transfer(device, transfer);
    if (ok) {
        atlas.loaded_real = 1u;
        str_copy(atlas.loaded_path, sizeof(atlas.loaded_path), path);
        char msg[256];
        str_copy(msg, sizeof(msg), "Uploaded GPU material atlas (");
        str_append_uint(msg, sizeof(msg), hdr.width);
        str_append(msg, sizeof(msg), "x");
        str_append_uint(msg, sizeof(msg), hdr.height);
        str_append(msg, sizeof(msg), " x ");
        str_append_uint(msg, sizeof(msg), hdr.layers);
        str_append(msg, sizeof(msg), " layers, ");
        str_append_uint(msg, sizeof(msg), hdr.mip_levels);
        str_append(msg, sizeof(msg), is_dtmat_bc7(hdr.version) ? " mips, BC7)" : " mips, RGBA8)");
        log_msg(DT_LOG_INFO, msg);
    }
    return ok;
}

void ensure_gpu_atlas_loaded(void* device, bool allow_reload_existing) {
    if (!device)
        return;
    SpinGuard init_guard(g_init_lock);
    auto& atlas = g_rt.gpu.atlas;
    if (atlas.device && atlas.device != device)
        release_atlas_gpu(atlas, true);

    atlas.device = device;
    ensure_bypass_texture(device);

    if (!allow_reload_existing && atlas.albedo_tex && atlas.normal_tex && atlas.sampler && atlas.device == device)
        return;

    char desired_path[kMaxPathLen];
    const bool found_file = resolve_heavy_atlas_path(g_rt.mod_dir, g_rt.game_dir,
                                                     desired_path, sizeof(desired_path),
                                                     win_file_exists, nullptr);
    if (atlas.albedo_tex && atlas.normal_tex && atlas.sampler && atlas.device == device) {
        if (found_file && atlas.loaded_real && str_eq(atlas.loaded_path, desired_path))
            return;
        if (!found_file && !atlas.loaded_real)
            return;
        release_atlas_gpu(atlas, false);
    }

    if (found_file && load_dtmat_file_to_gpu(device, desired_path, atlas))
        return;
    upload_fallback_atlas(device, atlas);
}

void* create_blue_noise_texture(void* device) {
    SdlGpuTextureCreateInfo tinfo{};
    tinfo.type = kSdlTexType2D;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = 64u;
    tinfo.height = 64u;
    tinfo.layer_count_or_depth = 1u;
    tinfo.num_levels = 1u;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex)
        return nullptr;

    constexpr uint32_t kBytes = 64u * 64u * 4u;
    SdlGpuTransferBufferCreateInfo tb_info{0u, kBytes, 0u};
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
    generate_blue_noise_64x64_rgba8(mapped, kBytes);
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
    SdlGpuTextureTransferInfo src{transfer, 0u, 64u, 64u};
    SdlGpuTextureRegion dst{tex, 0u, 0u, 0u, 0u, 0u, 64u, 64u, 1u};
    g_sdl_upload_texture(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    sdl_submit_raw(cmd);
    g_sdl_wait_gpu(device);
    g_sdl_release_transfer(device, transfer);
    return tex;
}

void* create_clamp_sampler(void* device, bool linear) {
    SdlGpuSamplerCreateInfo smp{};
    smp.min_filter = linear ? kSdlFilterLinear : kSdlFilterNearest;
    smp.mag_filter = linear ? kSdlFilterLinear : kSdlFilterNearest;
    smp.mipmap_mode = linear ? kSdlMipLinear : kSdlMipNearest;
    smp.address_mode_u = kSdlAddrClamp;
    smp.address_mode_v = kSdlAddrClamp;
    smp.address_mode_w = kSdlAddrClamp;
    smp.max_lod = 0.0f;
    return g_sdl_create_sampler(device, &smp);
}

bool ensure_gtao_pipelines(void* device) {
    auto& gtao = g_rt.gpu.gtao;
    if (gtao.device == device && gtao.pipelines_tried)
        return gtao.pipelines_ok != 0u;

    if (gtao.device && gtao.device != device)
        release_gtao_all(gtao, gtao.device);

    gtao.device = device;
    gtao.pipelines_tried = 1u;
    gtao.pipelines_ok = 0u;

    // 1. GTAO + Contact Shadows + Bounce compute pipeline (3 samplers, 2 RW textures, 1 CB, 8x8x1).
    SdlGpuComputePipelineCreateInfo cinfo{};
    cinfo.code_size = heavy_embedded::gtao_main_dxil_len;
    cinfo.code = heavy_embedded::gtao_main_dxil;
    cinfo.entrypoint = "main";
    cinfo.format = kSdlShaderFmtDxil;
    cinfo.num_samplers = 3u;
    cinfo.num_readwrite_storage_textures = 2u;
    cinfo.num_uniform_buffers = 1u;
    cinfo.threadcount_x = 8u;
    cinfo.threadcount_y = 8u;
    cinfo.threadcount_z = 1u;
    gtao.gtao_pipe = g_sdl_create_compute_pipe(device, &cinfo);

    // 2. Separable bilateral denoiser compute pipeline (3 samplers, 2 RW textures, 1 CB, 8x8x1).
    cinfo.code_size = heavy_embedded::gtao_bilateral_dxil_len;
    cinfo.code = heavy_embedded::gtao_bilateral_dxil;
    gtao.bilateral_pipe = g_sdl_create_compute_pipe(device, &cinfo);

    // 3. Fullscreen composite graphics pipeline (VS 0/0, PS 4 samplers / 1 CB, R16G16B16A16_FLOAT target).
    SdlGpuShaderCreateInfo vs_info{
        heavy_embedded::fullscreen_vs_dxil_len, heavy_embedded::fullscreen_vs_dxil,
        "main", kSdlShaderFmtDxil, kSdlShaderStageVertex, 0u, 0u, 0u, 0u, 0u
    };
    SdlGpuShaderCreateInfo ps_info{
        heavy_embedded::heavy_post_apply_dxil_len, heavy_embedded::heavy_post_apply_dxil,
        "main", kSdlShaderFmtDxil, kSdlShaderStageFragment, 4u, 0u, 0u, 1u, 0u
    };
    void* vs = g_orig_create_shader(device, &vs_info);
    void* ps = vs ? g_orig_create_shader(device, &ps_info) : nullptr;
    if (vs && ps) {
        SdlGpuColorTargetDesc color_desc{};
        color_desc.format = kSdlTexFmtRgba16Float;
        SdlGpuGraphicsPipelineCreateInfo pinfo{};
        pinfo.vertex_shader = vs;
        pinfo.fragment_shader = ps;
        pinfo.primitive_type = 0u; // TRIANGLELIST
        // rasterizer_state zero-initialized => FILL, CULL_NONE, CCW
        pinfo.target_info.color_target_descriptions = &color_desc;
        pinfo.target_info.num_color_targets = 1u;
        pinfo.target_info.has_depth_stencil_target = false;
        gtao.post_pipe = g_orig_create_pipeline(device, &pinfo);
    }
    if (ps) g_orig_release_shader(device, ps);
    if (vs) g_orig_release_shader(device, vs);

    gtao.noise_tex = create_blue_noise_texture(device);
    gtao.point_smp = create_clamp_sampler(device, false);
    gtao.linear_smp = create_clamp_sampler(device, true);

    if (gtao.gtao_pipe && gtao.bilateral_pipe && gtao.post_pipe
        && gtao.noise_tex && gtao.point_smp && gtao.linear_smp) {
        gtao.pipelines_ok = 1u;
        log_msg(DT_LOG_INFO, "Initialized embedded SM 6.2 GTAO + bilateral + linear-composite GPU pipelines");
        return true;
    }

    log_msg(DT_LOG_ERROR, "Failed creating embedded GTAO GPU pipelines; screen-space pass bypassed");
    release_gtao_all(gtao, device);
    gtao.device = device;
    gtao.pipelines_tried = 1u;
    gtao.pipelines_ok = 0u;
    return false;
}

bool ensure_gtao_targets(void* device, uint32_t full_w, uint32_t full_h, uint32_t ao_w, uint32_t ao_h) {
    auto& gtao = g_rt.gpu.gtao;
    if (gtao.scene_copy_tex && gtao.ao_a_tex && gtao.ao_b_tex && gtao.bounce_a_tex && gtao.bounce_b_tex
        && gtao.full_w == full_w && gtao.full_h == full_h && gtao.ao_w == ao_w && gtao.ao_h == ao_h) {
        return true;
    }

    release_gtao_targets(gtao, device);

    SdlGpuTextureCreateInfo full_info{};
    full_info.type = kSdlTexType2D;
    full_info.format = kSdlTexFmtRgba16Float;
    full_info.usage = kSdlTexUsageSampler;
    full_info.width = full_w;
    full_info.height = full_h;
    full_info.layer_count_or_depth = 1u;
    full_info.num_levels = 1u;

    SdlGpuTextureCreateInfo ao_info = full_info;
    ao_info.usage = kSdlTexUsageComputeWriteAndSample;
    ao_info.width = ao_w;
    ao_info.height = ao_h;

    gtao.scene_copy_tex = g_sdl_create_texture(device, &full_info);
    gtao.ao_a_tex = g_sdl_create_texture(device, &ao_info);
    gtao.ao_b_tex = g_sdl_create_texture(device, &ao_info);
    gtao.bounce_a_tex = g_sdl_create_texture(device, &ao_info);
    gtao.bounce_b_tex = g_sdl_create_texture(device, &ao_info);

    if (!gtao.scene_copy_tex || !gtao.ao_a_tex || !gtao.ao_b_tex || !gtao.bounce_a_tex || !gtao.bounce_b_tex) {
        release_gtao_targets(gtao, device);
        return false;
    }

    gtao.full_w = full_w;
    gtao.full_h = full_h;
    gtao.ao_w = ao_w;
    gtao.ao_h = ao_h;
    return true;
}

void push_heavy_params_to_cmd(void* cmd, bool force) {
    if (!cmd || !g_sdl_push_fragment_uniform)
        return;
    HeavyConfig cfg{};
    {
        SpinGuard guard(g_state_lock);
        if (!g_rt.params_cache.should_push(cmd, g_rt.params_seq, force))
            return;
        cfg = g_rt.cfg;
    }
    const HeavyParams hp = build_heavy_params(cfg);
    g_sdl_push_fragment_uniform(cmd, 3u, &hp, sizeof(hp));
}

void perform_safe_frame_boundary_reload() {
    void* renderer = g_heavy_renderer;
    if (!renderer || !g_reload_scene_shaders)
        return;

    void* device = g_rt.gpu.device;
    if (!device) {
        auto** gpu_ctx = *reinterpret_cast<void***>(
            static_cast<unsigned char*>(renderer) + 0xB28u + g_renderer_tail_delta);
        if (gpu_ctx)
            device = *gpu_ctx;
    }
    if (device) {
        g_sdl_wait_gpu(device);
        ensure_gpu_atlas_loaded(device, true);
    }

    g_rt.override_hits = 0u;
    const bool ok = g_reload_scene_shaders(renderer) != 0u;
    g_rt.pending_reload = 0u;
    if (ok) {
        char msg[160];
        str_copy(msg, sizeof(msg), "Hot-reloaded world shaders (");
        str_append_uint(msg, sizeof(msg), g_rt.override_hits);
        str_append(msg, sizeof(msg), " overrides applied)");
        log_msg(DT_LOG_INFO, msg);
    } else {
        log_msg(DT_LOG_ERROR, "Scene shader hot-reload returned false");
    }
}

// ---------- Runtime Hooks ----------

void WIN_ABI upload_mesh_vb_hook(void* gpu_ctx, void* gpu_buffer, const void* src_ptr,
                                 size_t byte_size, size_t offset) {
    g_orig_upload_mesh_vb(gpu_ctx, gpu_buffer, src_ptr, byte_size, offset);
    ensure_initialized();
    if (!gpu_ctx || !gpu_buffer || !src_ptr || offset != 0u)
        return;
    if (byte_size < kVertexStrideBytes || (byte_size % kVertexStrideBytes) != 0u)
        return;
    const uint32_t vert_count = static_cast<uint32_t>(byte_size / kVertexStrideBytes);
    if (vert_count == 0u || vert_count > kMaxMeshVerts)
        return;

    SpinGuard guard(g_state_lock);
    int slot = -1;
    for (int i = 0; i < 4; ++i) {
        if (g_rt.vb_stash[i].active && g_rt.vb_stash[i].gpu_ctx == gpu_ctx) {
            slot = i;
            break;
        }
        if (!g_rt.vb_stash[i].active && slot < 0)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    g_rt.vb_stash[slot] = {gpu_ctx, gpu_buffer, static_cast<const uint8_t*>(src_ptr), vert_count, 1u};
}

void WIN_ABI upload_mesh_ib_hook(void* gpu_ctx, void* gpu_buffer, const void* src_ptr,
                                 size_t byte_size, size_t offset) {
    g_orig_upload_mesh_ib(gpu_ctx, gpu_buffer, src_ptr, byte_size, offset);
    ensure_initialized();
    if (!gpu_ctx || !src_ptr || offset != 0u || byte_size < 12u || (byte_size % 4u) != 0u)
        return;

    PendingVbEntry stashed{};
    {
        SpinGuard guard(g_state_lock);
        for (int i = 0; i < 4; ++i) {
            if (g_rt.vb_stash[i].active && g_rt.vb_stash[i].gpu_ctx == gpu_ctx) {
                stashed = g_rt.vb_stash[i];
                g_rt.vb_stash[i].active = 0u;
                break;
            }
        }
    }
    if (!stashed.active || !stashed.vb_handle || !stashed.verts_ptr || stashed.vert_count == 0u)
        return;

    void* device = *static_cast<void* const*>(gpu_ctx);
    if (!device)
        return;
    ensure_geo_dummy_vb(device);

    const uint32_t idx_count = static_cast<uint32_t>(byte_size / 4u);
    const uint32_t geo_bytes = stashed.vert_count * kGeoStrideBytes;
    auto* geo_cpu = static_cast<GeoVert8*>(win_alloc(geo_bytes));
    if (!geo_cpu)
        return;

    const bool baked = bake_mesh_geometry(
        stashed.verts_ptr, stashed.vert_count,
        static_cast<const uint32_t*>(src_ptr), idx_count,
        geo_cpu, &win_alloc, &win_free);
    void* geo_vb = baked ? upload_vertex_buffer_bytes(device, geo_cpu, geo_bytes) : nullptr;
    win_free(geo_cpu);
    if (!geo_vb)
        return;

    MeshGeoBinding prev{};
    bool had_prev = false;
    bool stored = false;
    {
        SpinGuard guard(g_state_lock);
        stored = g_rt.gpu.mesh_geo.insert(stashed.vb_handle, {geo_vb, stashed.vert_count}, &prev, &had_prev);
    }
    if (!stored) {
        g_orig_release_buffer(device, geo_vb);
        if (!g_rt.logged_geo_overflow) {
            g_rt.logged_geo_overflow = 1u;
            log_msg(DT_LOG_WARN, "GeoVert8 companion map full (128 meshes); using dummy fallback for excess");
        }
        return;
    }
    if (had_prev && prev.geo_vb && prev.geo_vb != geo_vb)
        g_orig_release_buffer(device, prev.geo_vb);

    g_rt.bake_count++;
    if (!g_rt.logged_first_bake) {
        g_rt.logged_first_bake = 1u;
        char msg[160];
        str_copy(msg, sizeof(msg), "On-the-fly CPU geometry bake active (first mesh: ");
        str_append_uint(msg, sizeof(msg), stashed.vert_count);
        str_append(msg, sizeof(msg), " verts, ");
        str_append_uint(msg, sizeof(msg), idx_count / 3u);
        str_append(msg, sizeof(msg), " tris)");
        log_msg(DT_LOG_INFO, msg);
    }
}

template <size_t Site>
void WIN_ABI read_shader_hook(void* out_bytes, const StockStdString* stock_path) {
    ensure_initialized();
    if (stock_path && stock_path->data && stock_path->length > 0) {
        HeavyConfig cfg{};
        {
            SpinGuard guard(g_state_lock);
            cfg = g_rt.cfg;
        }
        char override_path[kMaxPathLen];
        if (resolve_heavy_shader_override(cfg, g_rt.mod_dir, stock_path->data,
                                          override_path, sizeof(override_path),
                                          win_file_exists, nullptr)) {
            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            g_rt.override_hits++;
            if (!g_rt.logged_first_override) {
                g_rt.logged_first_override = 1u;
                char msg[256];
                str_copy(msg, sizeof(msg), "Heavy shader override active (first hit: ");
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
            VsGeoLayout layout{};
            if (detect_vs_geo_layout(info->code, info->code_size, layout)) {
                ensure_geo_dummy_vb(device);
                void* shader = g_orig_create_shader(device, info);
                if (shader) {
                    SpinGuard guard(g_state_lock);
                    g_rt.gpu.vs_shaders.insert(shader, layout);
                }
                return shader;
            }
        } else if (info->stage == kSdlShaderStageFragment) {
            Psv0Resources psv{};
            if (parse_dxil_psv0_resources(info->code, info->code_size, psv)) {
                SdlGpuShaderCreateInfo mod_info = *info;
                bool modified = false;
                uint32_t extra_samplers = 0u;
                if (is_supported_extra_samplers(info->num_samplers, psv.space2_samplers, extra_samplers)) {
                    ensure_gpu_atlas_loaded(device, false);
                    if (extra_samplers == 3u)
                        ensure_baked_fallback_texture(device);
                    mod_info.num_samplers = psv.space2_samplers;
                    modified = true;
                }
                if (psv.space3_cbuffers > mod_info.num_uniform_buffers && psv.space3_cbuffers <= 4u) {
                    mod_info.num_uniform_buffers = psv.space3_cbuffers;
                    modified = true;
                }
                if (modified) {
                    void* shader = g_orig_create_shader(device, &mod_info);
                    if (shader && extra_samplers != 0u) {
                        SpinGuard guard(g_state_lock);
                        g_rt.gpu.fs_atlas_shaders.insert(shader, pack_sampler_binding(info->num_samplers, extra_samplers));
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
        g_rt.gpu.fs_atlas_shaders.remove(shader);
    }
    g_orig_release_shader(device, shader);
}

void* WIN_ABI create_pipeline_hook(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    VsGeoLayout vs_layout{};
    bool has_vs = false;
    uint32_t atlas_packed = 0u;
    bool has_atlas = false;

    if (info) {
        SpinGuard guard(g_state_lock);
        if (info->vertex_shader)
            has_vs = g_rt.gpu.vs_shaders.lookup(info->vertex_shader, vs_layout);
        if (info->fragment_shader)
            has_atlas = g_rt.gpu.fs_atlas_shaders.lookup(info->fragment_shader, atlas_packed);
    }

    const SdlGpuGraphicsPipelineCreateInfo* create_ptr = info;
    SdlGpuGraphicsPipelineCreateInfo mod_info;
    SdlVertexBufferDesc vbs[kMaxPipelineVbs];
    SdlVertexAttribute attrs[kMaxPipelineAttrs];
    uint32_t geo_slot = 0u;
    uint32_t dummy_vopt_slot = 0u;
    void* pipeline = nullptr;

    if (has_vs && info) {
        resolve_vehicle_opt_service();
        const bool standalone_vopt = (vs_layout.vopt_slot != 0u) && (g_vehicle_opt_svc == nullptr);
        uint32_t new_vb_count = 0u;
        uint32_t new_attr_count = 0u;
        if (extend_vertex_input_state_geo(
                info->vertex_input_state.vertex_buffer_descriptions,
                info->vertex_input_state.num_vertex_buffers,
                info->vertex_input_state.vertex_attributes,
                info->vertex_input_state.num_vertex_attributes,
                vs_layout, standalone_vopt,
                vbs, new_vb_count, attrs, new_attr_count)) {
            mod_info = *info;
            mod_info.vertex_input_state.vertex_buffer_descriptions = vbs;
            mod_info.vertex_input_state.num_vertex_buffers = new_vb_count;
            mod_info.vertex_input_state.vertex_attributes = attrs;
            mod_info.vertex_input_state.num_vertex_attributes = new_attr_count;
            create_ptr = &mod_info;
            geo_slot = vs_layout.geo_slot;
            if (standalone_vopt)
                dummy_vopt_slot = vs_layout.vopt_slot;
        }
        pipeline = g_orig_create_pipeline(device, create_ptr);

        // Coexistence safety net: if vehicle-optimization is loaded but skipped adding its slot
        // (e.g. its ISG1 detector saw TEXCOORD0..6 instead of 0..4), retry with dummy vopt slot!
        if (!pipeline && !standalone_vopt && vs_layout.vopt_slot != 0u) {
            if (extend_vertex_input_state_geo(
                    info->vertex_input_state.vertex_buffer_descriptions,
                    info->vertex_input_state.num_vertex_buffers,
                    info->vertex_input_state.vertex_attributes,
                    info->vertex_input_state.num_vertex_attributes,
                    vs_layout, true,
                    vbs, new_vb_count, attrs, new_attr_count)) {
                mod_info = *info;
                mod_info.vertex_input_state.vertex_buffer_descriptions = vbs;
                mod_info.vertex_input_state.num_vertex_buffers = new_vb_count;
                mod_info.vertex_input_state.vertex_attributes = attrs;
                mod_info.vertex_input_state.num_vertex_attributes = new_attr_count;
                pipeline = g_orig_create_pipeline(device, &mod_info);
                if (pipeline)
                    dummy_vopt_slot = vs_layout.vopt_slot;
            }
        }
    } else {
        pipeline = g_orig_create_pipeline(device, create_ptr);
    }

    if (pipeline && (geo_slot != 0u || dummy_vopt_slot != 0u || has_atlas)) {
        PipelineTrackInfo track{geo_slot, dummy_vopt_slot, atlas_packed,
                                static_cast<uint8_t>(has_atlas ? 1u : 0u), {0u, 0u, 0u}};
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
    if (is_scene_render_pass(num_color, depth_target))
        push_heavy_params_to_cmd(cmd, false);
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

    GeoBindDecision dec{};
    bool bind_atlas = false;
    uint32_t atlas_packed = 0u;
    bool master_on = true;
    void* atlas_device = nullptr;
    void* albedo_tex = nullptr;
    void* normal_tex = nullptr;
    void* bypass_tex = nullptr;
    void* baked_fb_tex = nullptr;
    void* atlas_smp = nullptr;

    {
        SpinGuard guard(g_state_lock);
        PipelineTrackInfo info{};
        const bool tracked = pipeline ? g_rt.gpu.pipelines.lookup(pipeline, info) : false;
        dec = g_rt.gpu.passes.on_bind_pipeline(
            pass, tracked ? info.geo_slot : 0u, tracked ? info.dummy_vopt_slot : 0u,
            g_rt.gpu.mesh_geo, g_rt.gpu.dummy_vb);
        if (tracked && info.has_atlas != 0u) {
            const auto& atlas = g_rt.gpu.atlas;
            if (atlas.albedo_tex && atlas.normal_tex && atlas.sampler) {
                bind_atlas = true;
                atlas_packed = info.atlas_packed;
                master_on = (g_rt.cfg.master_enable != 0u);
                atlas_device = atlas.device;
                albedo_tex = atlas.albedo_tex;
                normal_tex = atlas.normal_tex;
                bypass_tex = atlas.bypass_tex;
                baked_fb_tex = atlas.baked_fallback_tex;
                atlas_smp = atlas.sampler;
            }
        }
    }

    if (dec.bind_geo) {
        SdlGpuBufferBinding b{dec.geo_buffer, dec.geo_offset};
        g_orig_bind_vertex_buffers(pass, dec.geo_slot, &b, 1u);
    }
    if (dec.bind_dummy_vopt) {
        SdlGpuBufferBinding b{dec.dummy_vopt_buffer, 0u};
        g_orig_bind_vertex_buffers(pass, dec.dummy_vopt_slot, &b, 1u);
    }
    if (bind_atlas) {
        const uint32_t first_slot = unpack_sampler_first_slot(atlas_packed);
        const uint32_t extra_count = unpack_sampler_extra_count(atlas_packed);
        const bool use_bypass = !master_on && (bypass_tex != nullptr);
        SdlGpuTextureSamplerBinding bindings[3];
        bindings[0] = {use_bypass ? bypass_tex : albedo_tex, atlas_smp};
        bindings[1] = {use_bypass ? bypass_tex : normal_tex, atlas_smp};
        if (extra_count == 3u) {
            resolve_vehicle_opt_service();
            void* baked_tex = nullptr;
            void* baked_smp = nullptr;
            if (g_vehicle_opt_svc && atlas_device
                && g_vehicle_opt_svc->get_baked_binding(atlas_device, &baked_tex, &baked_smp) != 0u
                && baked_tex && baked_smp) {
                bindings[2] = {baked_tex, baked_smp};
            } else {
                bindings[2] = {baked_fb_tex ? baked_fb_tex : bypass_tex, atlas_smp};
            }
            g_sdl_bind_fragment_samplers(pass, first_slot, bindings, 3u);
        } else {
            g_sdl_bind_fragment_samplers(pass, first_slot, bindings, 2u);
        }
    }
}

void WIN_ABI bind_vertex_buffers_hook(void* pass, uint32_t first_slot,
                                      const SdlGpuBufferBinding* bindings, uint32_t num_bindings) {
    g_orig_bind_vertex_buffers(pass, first_slot, bindings, num_bindings);
    if (!pass || !bindings || first_slot != 0u || num_bindings == 0u)
        return;

    GeoBindDecision dec{};
    {
        SpinGuard guard(g_state_lock);
        dec = g_rt.gpu.passes.on_bind_slot0_vb(
            pass, bindings[0].buffer, bindings[0].offset,
            g_rt.gpu.mesh_geo, g_rt.gpu.dummy_vb);
    }
    if (dec.bind_geo) {
        SdlGpuBufferBinding b{dec.geo_buffer, dec.geo_offset};
        g_orig_bind_vertex_buffers(pass, dec.geo_slot, &b, 1u);
    }
    if (dec.bind_dummy_vopt) {
        SdlGpuBufferBinding b{dec.dummy_vopt_buffer, 0u};
        g_orig_bind_vertex_buffers(pass, dec.dummy_vopt_slot, &b, 1u);
    }
}

void WIN_ABI release_buffer_hook(void* device, void* buffer) {
    void* companion = nullptr;
    if (buffer) {
        SpinGuard guard(g_state_lock);
        MeshGeoBinding removed{};
        if (g_rt.gpu.mesh_geo.remove(buffer, &removed))
            companion = removed.geo_vb;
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

void run_screen_space_gtao(void* renderer, void* cmd, const float* view_cb, const HeavyConfig& cfg) {
    const PostApplyStrengths strengths = build_post_apply_strengths(cfg);
    if (!any_post_apply_strength_active(strengths))
        return;
    const GtaoMode mode = cfg.gtao_mode;
    const auto* rbytes = static_cast<const unsigned char*>(renderer);
    const size_t rd = g_renderer_tail_delta;
    const auto* gpu_ctx = *reinterpret_cast<const unsigned char* const*>(rbytes + 0xB28u + rd);
    void* scene_tex = *reinterpret_cast<void* const*>(rbytes + 0xB38u + rd);
    void* nd_tex = *reinterpret_cast<void* const*>(rbytes + 0xB40u + rd);
    const uint32_t full_w = *reinterpret_cast<const uint32_t*>(rbytes + 0x140u);
    const uint32_t full_h = *reinterpret_cast<const uint32_t*>(rbytes + 0x144u);

    if (!gpu_ctx || !scene_tex || !nd_tex || full_w < 64u || full_h < 64u || full_w > 8192u || full_h > 8192u)
        return;
    if (*reinterpret_cast<const uint32_t*>(gpu_ctx + 0x30u) != kSdlShaderFmtDxil)
        return;

    void* device = *reinterpret_cast<void* const*>(gpu_ctx);
    if (!device)
        return;

    const GtaoCameraParams cam = extract_view_proj_params(view_cb);
    if (!cam.valid)
        return;

    if (!ensure_gtao_pipelines(device))
        return;

    const bool half_res = (mode != gtao_ultra);
    const uint32_t ao_w = half_res ? (full_w + 1u) / 2u : full_w;
    const uint32_t ao_h = half_res ? (full_h + 1u) / 2u : full_h;
    if (!ensure_gtao_targets(device, full_w, full_h, ao_w, ao_h))
        return;

    auto& gtao = g_rt.gpu.gtao;
    const uint32_t gx = (ao_w + 7u) / 8u;
    const uint32_t gy = (ao_h + 7u) / 8u;

    // Pass 1: GTAO + 5-step Sun Contact Shadows + 1-tap Colored Diffuse Bounce -> (ao_a, bounce_a)
    {
        SdlGpuStorageTextureBinding uavs[2] = {
            {gtao.ao_a_tex, 0u, 0u, 1u},
            {gtao.bounce_a_tex, 0u, 0u, 1u},
        };
        if (void* cpass = g_sdl_begin_compute(cmd, uavs, 2u, nullptr, 0u)) {
            GtaoComputeCB cb{};
            cb.out_w = ao_w;
            cb.out_h = ao_h;
            cb.full_w = full_w;
            cb.full_h = full_h;
            cb.inv_out_w = 1.0f / static_cast<float>(ao_w);
            cb.inv_out_h = 1.0f / static_cast<float>(ao_h);
            cb.inv_full_w = 1.0f / static_cast<float>(full_w);
            cb.inv_full_h = 1.0f / static_cast<float>(full_h);
            cb.proj[0] = cam.p00;
            cb.proj[1] = cam.p11;
            cb.proj[2] = cam.p02;
            cb.proj[3] = cam.p12;
            cb.inv_proj[0] = cam.inv_p00;
            cb.inv_proj[1] = cam.inv_p11;
            cb.inv_proj[2] = cam.p02_over_p00;
            cb.inv_proj[3] = cam.p12_over_p11;
            cb.sun_view[0] = cam.sun_view[0];
            cb.sun_view[1] = cam.sun_view[1];
            cb.sun_view[2] = cam.sun_view[2];
            cb.sun_view[3] = (mode == gtao_high) ? 3.0f : 2.0f;
            cb.ao_params[0] = 1.30f; // worldRadius = 1.30 m
            cb.ao_params[1] = 44.0f; // maxScreenPx = 44 px
            cb.ao_params[2] = 0.45f; // contact shadow distance = 0.45 m
            cb.ao_params[3] = static_cast<float>(gtao.frame_index & 63u);

            SdlGpuTextureSamplerBinding smps[3] = {
                {nd_tex, gtao.point_smp},
                {scene_tex, gtao.linear_smp},
                {gtao.noise_tex, gtao.point_smp},
            };
            g_sdl_bind_compute_pipe(cpass, gtao.gtao_pipe);
            g_sdl_bind_compute_samplers(cpass, 0u, smps, 3u);
            g_sdl_push_compute_uniform(cmd, 0u, &cb, sizeof(cb));
            g_sdl_dispatch_compute(cpass, gx, gy, 1u);
            g_sdl_end_compute(cpass);
        }
    }

    // Pass 2: Horizontal 5-tap depth+normal cross-bilateral filter (A -> B)
    {
        SdlGpuStorageTextureBinding uavs[2] = {
            {gtao.ao_b_tex, 0u, 0u, 1u},
            {gtao.bounce_b_tex, 0u, 0u, 1u},
        };
        if (void* cpass = g_sdl_begin_compute(cmd, uavs, 2u, nullptr, 0u)) {
            BilateralComputeCB cb{
                ao_w, ao_h,
                1.0f / static_cast<float>(ao_w), 1.0f / static_cast<float>(ao_h),
                1.0f, 0.0f, 0.0f, 0.0f
            };
            SdlGpuTextureSamplerBinding smps[3] = {
                {gtao.ao_a_tex, gtao.point_smp},
                {gtao.bounce_a_tex, gtao.point_smp},
                {nd_tex, gtao.point_smp},
            };
            g_sdl_bind_compute_pipe(cpass, gtao.bilateral_pipe);
            g_sdl_bind_compute_samplers(cpass, 0u, smps, 3u);
            g_sdl_push_compute_uniform(cmd, 0u, &cb, sizeof(cb));
            g_sdl_dispatch_compute(cpass, gx, gy, 1u);
            g_sdl_end_compute(cpass);
        }
    }

    // Pass 3: Vertical 5-tap depth+normal cross-bilateral filter (B -> A)
    {
        SdlGpuStorageTextureBinding uavs[2] = {
            {gtao.ao_a_tex, 0u, 0u, 1u},
            {gtao.bounce_a_tex, 0u, 0u, 1u},
        };
        if (void* cpass = g_sdl_begin_compute(cmd, uavs, 2u, nullptr, 0u)) {
            BilateralComputeCB cb{
                ao_w, ao_h,
                1.0f / static_cast<float>(ao_w), 1.0f / static_cast<float>(ao_h),
                0.0f, 1.0f, 0.0f, 0.0f
            };
            SdlGpuTextureSamplerBinding smps[3] = {
                {gtao.ao_b_tex, gtao.point_smp},
                {gtao.bounce_b_tex, gtao.point_smp},
                {nd_tex, gtao.point_smp},
            };
            g_sdl_bind_compute_pipe(cpass, gtao.bilateral_pipe);
            g_sdl_bind_compute_samplers(cpass, 0u, smps, 3u);
            g_sdl_push_compute_uniform(cmd, 0u, &cb, sizeof(cb));
            g_sdl_dispatch_compute(cpass, gx, gy, 1u);
            g_sdl_end_compute(cpass);
        }
    }

    // Pass 4: Copy scene_tex -> scene_copy_tex, then fullscreen linear-decoded composite back into scene_tex.
    if (void* copy = g_sdl_begin_copy(cmd)) {
        SdlGpuTextureLocation src{scene_tex, 0u, 0u, 0u, 0u, 0u};
        SdlGpuTextureLocation dst{gtao.scene_copy_tex, 0u, 0u, 0u, 0u, 0u};
        g_sdl_copy_texture(copy, &src, &dst, full_w, full_h, 1u, false);
        g_sdl_end_copy(copy);
    } else {
        return;
    }

    SdlGpuColorTargetInfo ct{};
    ct.texture = scene_tex;
    ct.load_op = kSdlLoadOpDontCare;
    ct.store_op = kSdlStoreOpStore;
    if (void* rpass = g_orig_begin_render_pass(cmd, &ct, 1u, nullptr)) {
        PostApplyCB acb{
            strengths.ao_strength, strengths.contact_strength, strengths.bounce_strength,
            half_res ? 1.0f : 0.0f,
            static_cast<float>(ao_w), static_cast<float>(ao_h),
            1.0f / static_cast<float>(ao_w), 1.0f / static_cast<float>(ao_h)
        };
        SdlGpuTextureSamplerBinding smps[4] = {
            {gtao.scene_copy_tex, gtao.point_smp},
            {nd_tex, gtao.point_smp},
            {gtao.ao_a_tex, gtao.linear_smp},
            {gtao.bounce_a_tex, gtao.linear_smp},
        };
        g_orig_bind_pipeline(rpass, gtao.post_pipe);
        g_sdl_bind_fragment_samplers(rpass, 0u, smps, 4u);
        g_sdl_push_fragment_uniform(cmd, 0u, &acb, sizeof(acb));
        g_sdl_draw_primitives(rpass, 3u, 1u, 0u, 0u);
        g_sdl_end_render_pass(rpass);
    }

    gtao.frame_index++;
    if (!g_rt.logged_gtao_active) {
        g_rt.logged_gtao_active = 1u;
        char msg[160];
        str_copy(msg, sizeof(msg), "Screen-space GTAO + Contact Shadows active (");
        str_append_uint(msg, sizeof(msg), ao_w);
        str_append(msg, sizeof(msg), "x");
        str_append_uint(msg, sizeof(msg), ao_h);
        str_append(msg, sizeof(msg), " -> ");
        str_append_uint(msg, sizeof(msg), full_w);
        str_append(msg, sizeof(msg), "x");
        str_append_uint(msg, sizeof(msg), full_h);
        str_append(msg, sizeof(msg), ")");
        log_msg(DT_LOG_INFO, msg);
    }
}

void record_bench_frame() {
    if (!g_bench.enabled || g_bench.freq <= 0)
        return;
    int64_t now = 0;
    QueryPerformanceCounter(&now);
    if (g_bench.last_qpc != 0 && now > g_bench.last_qpc) {
        const uint64_t dt_us = static_cast<uint64_t>(now - g_bench.last_qpc) * 1000000ull
                             / static_cast<uint64_t>(g_bench.freq);
        if (dt_us > 100u && dt_us < 2000000u) {
            g_bench.samples_us[g_bench.count++] = static_cast<uint32_t>(dt_us);
            if (g_bench.count == 180u) {
                uint64_t sum = 0u;
                for (uint32_t i = 0; i < 180u; ++i)
                    sum += g_bench.samples_us[i];
                for (uint32_t i = 1; i < 180u; ++i) {
                    const uint32_t key = g_bench.samples_us[i];
                    uint32_t j = i;
                    while (j > 0 && g_bench.samples_us[j - 1] > key) {
                        g_bench.samples_us[j] = g_bench.samples_us[j - 1];
                        --j;
                    }
                    g_bench.samples_us[j] = key;
                }
                const uint32_t mean_us = static_cast<uint32_t>(sum / 180u);
                const uint32_t p50_us = g_bench.samples_us[90];
                const uint32_t p95_us = g_bench.samples_us[171];
                char msg[160];
                str_copy(msg, sizeof(msg), "BENCH_WINDOW n=180 mean_us=");
                str_append_uint(msg, sizeof(msg), mean_us);
                str_append(msg, sizeof(msg), " p50_us=");
                str_append_uint(msg, sizeof(msg), p50_us);
                str_append(msg, sizeof(msg), " p95_us=");
                str_append_uint(msg, sizeof(msg), p95_us);
                log_msg(DT_LOG_INFO, msg);
                g_bench.count = 0u;
            }
        }
    }
    g_bench.last_qpc = now;
}

void WIN_ABI scene_post_hook(void* renderer, void* cmd, const float* view_cb) {
    g_heavy_renderer = renderer;
    ensure_initialized();

    HeavyConfig cfg{};
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
    }

    if (cfg.master_enable != 0u && cfg.gtao_mode != gtao_off && renderer && cmd && view_cb)
        run_screen_space_gtao(renderer, cmd, view_cb, cfg);

    // Ensure outline_fs (inside stock_post) has current HeavyParams on cb3 without pushing
    // redundantly when the same command buffer already holds params_seq, then clear the cache
    // after stock_post so the next frame's pooled command buffer pushes fresh params.
    push_heavy_params_to_cmd(cmd, false);

    g_orig_scene_post(renderer, cmd, view_cb);
    {
        SpinGuard guard(g_state_lock);
        g_rt.params_cache.reset();
    }
    record_bench_frame();
}

template <size_t Site>
void WIN_ABI imgui_render_hook() {
    if (g_rt.pending_reload)
        perform_safe_frame_boundary_reload();
    g_orig_imgui_render[Site]();
}

// ---------- Synchronized Live UI (Settings -> Graphics & MOD SETTINGS -> HEAVY SHADERS) ----------

bool effective_grass_on(const HeavyConfig& c) {
    return c.master_enable != 0u && c.grass_enable != 0u;
}

void commit_config_change(const HeavyConfig& next_cfg) {
    {
        SpinGuard guard(g_state_lock);
        const bool reload_needed = (next_cfg.world_mode != g_rt.cfg.world_mode)
            || (effective_grass_on(next_cfg) != effective_grass_on(g_rt.cfg));
        g_rt.cfg = next_cfg;
        g_rt.params_seq++;
        if (reload_needed)
            g_rt.pending_reload = 1u;
    }
    __atomic_store_n(&g_outline_polish_active, is_outline_polish_active(next_cfg) ? 1u : 0u, __ATOMIC_RELEASE);
    g_rt.save_failed = save_heavy_config_now(next_cfg) ? 0u : 1u;
}

void make_combo_id(char (&out)[64], const char* prefix, const char* key) {
    str_copy(out, sizeof(out), "##DtHeavy_");
    str_append(out, sizeof(out), prefix);
    str_append(out, sizeof(out), "_");
    str_append(out, sizeof(out), key);
}

void draw_strength_row(Point& origin, float width, float row_height, float combo_w,
                       const char* label, const char* id_prefix, const char* id_key,
                       HeavyConfig& cfg, float& field, bool locked) {
    char cid[64];
    char preview[32];
    make_combo_id(cid, id_prefix, id_key);
    format_strength_label(field, preview, sizeof(preview));

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            struct StrengthChoice {
                const char* label;
                float value;
            };
            constexpr StrengthChoice kChoices[4] = {
                {"Off (0%)", 0.0f},
                {"Low (50%)", 0.50f},
                {"Standard (100%)", 1.00f},
                {"Strong (150%)", 1.50f},
            };
            const float cur_val = clamp_strength(field);
            for (const auto& ch : kChoices) {
                const float diff = cur_val - ch.value;
                const bool sel = (diff > -0.005f && diff < 0.005f);
                if (g_ui_selectable(ch.label, sel, 0, {}) && !sel) {
                    field = ch.value;
                    commit_config_change(cfg);
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_heavy_controls(float row_height, const char* id_prefix, bool show_tuning) {
    ensure_initialized();
    if (!g_ui_cursor || !g_ui_set_cursor || !g_ui_available || !g_ui_draw_label
        || !g_ui_set_item_width || !g_ui_begin_combo || !g_ui_end_combo
        || !g_ui_selectable || !g_ui_default_focus || !g_translate) {
        return;
    }

    HeavyConfig cfg{};
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
    }

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_w = width * 0.47f;
    const float preset_w = width * 0.56f;
    const char* on_lbl = g_translate("On");
    const char* off_lbl = g_translate("Off");
    const bool locked = (g_rt.env_forced != 0u);

    char cid[64];

    // Row 1: Preset selector
    const HeavyPreset cur_preset = detect_preset(cfg);
    make_combo_id(cid, id_prefix, "Preset");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Heavy Shaders", 0, 0);
    g_ui_set_cursor({origin.x + width - preset_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(preset_w);
    if (g_ui_begin_combo(cid, preset_label(cur_preset), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            constexpr HeavyPreset kPresets[5] = {
                preset_full_heavy, preset_target_look, preset_vehicles_ao,
                preset_vehicles_only, preset_off,
            };
            for (HeavyPreset p : kPresets) {
                const bool sel = (cur_preset == p);
                if (g_ui_selectable(preset_label(p), sel, 0, {}) && !sel) {
                    HeavyConfig next = cfg;
                    apply_preset(next, p);
                    commit_config_change(next);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
            if (g_rt.save_failed)
                g_ui_selectable("Could not save dt_heavy_shaders.toml", false, kSelectableDisabled, {});
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 2: Master Enable (instant 0 ms bypass!)
    make_combo_id(cid, id_prefix, "Master");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Master Enable", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, cfg.master_enable ? on_lbl : off_lbl, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            const bool is_on = (cfg.master_enable != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                HeavyConfig next = cfg;
                next.master_enable = 1u;
                if (next.pbr_relight == 0u && next.wear_mode == wear_off
                    && next.gtao_mode == gtao_off && next.grass_enable == 0u)
                    apply_preset(next, preset_full_heavy);
                commit_config_change(next);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                HeavyConfig next = cfg;
                next.master_enable = 0u;
                commit_config_change(next);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 3: GTAO & Contact Shadows (instant next-frame)
    make_combo_id(cid, id_prefix, "GTAO");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "GTAO & Contact", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, gtao_mode_label(cfg.gtao_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            constexpr GtaoMode kModes[4] = {gtao_fast, gtao_high, gtao_ultra, gtao_off};
            for (GtaoMode m : kModes) {
                const bool sel = (cfg.gtao_mode == m);
                if (g_ui_selectable(gtao_mode_label(m), sel, 0, {}) && !sel) {
                    HeavyConfig next = cfg;
                    next.gtao_mode = m;
                    if (m != gtao_off) next.master_enable = 1u;
                    commit_config_change(next);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 4: Vehicle PBR Relight (instant cb3)
    make_combo_id(cid, id_prefix, "PbrRelight");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Vehicle PBR", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, cfg.pbr_relight ? on_lbl : off_lbl, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            const bool is_on = (cfg.pbr_relight != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                HeavyConfig next = cfg;
                next.pbr_relight = 1u;
                next.master_enable = 1u;
                commit_config_change(next);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                HeavyConfig next = cfg;
                next.pbr_relight = 0u;
                commit_config_change(next);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 5: Edge Wear (instant cb3)
    make_combo_id(cid, id_prefix, "Wear");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Edge Wear", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, wear_mode_label(cfg.wear_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            constexpr WearMode kWears[4] = {wear_off, wear_subtle, wear_standard, wear_heavy};
            for (WearMode w : kWears) {
                const bool sel = (cfg.wear_mode == w);
                if (g_ui_selectable(wear_mode_label(w), sel, 0, {}) && !sel) {
                    HeavyConfig next = cfg;
                    next.wear_mode = w;
                    if (w != wear_off) next.master_enable = 1u;
                    commit_config_change(next);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 6: Glass Polish (instant cb3)
    make_combo_id(cid, id_prefix, "Glass");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Glass Polish", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, cfg.glass_enable ? on_lbl : off_lbl, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            const bool is_on = (cfg.glass_enable != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                HeavyConfig next = cfg;
                next.glass_enable = 1u;
                next.master_enable = 1u;
                commit_config_change(next);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                HeavyConfig next = cfg;
                next.glass_enable = 0u;
                commit_config_change(next);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 7: World Materials (triggers clean frame-boundary shader reload!)
    make_combo_id(cid, id_prefix, "World");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "World Materials", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, world_mode_label(cfg.world_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            constexpr WorldMode kWorlds[3] = {world_cohesive_1k, world_ground_only, world_stock};
            for (WorldMode w : kWorlds) {
                const bool sel = (cfg.world_mode == w);
                if (g_ui_selectable(world_mode_label(w), sel, 0, {}) && !sel) {
                    HeavyConfig next = cfg;
                    next.world_mode = w;
                    commit_config_change(next);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 8: Grass (independent live toggle for v5 arching 3D grass blades; triggers frame-boundary reload)
    make_combo_id(cid, id_prefix, "Grass");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Grass", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, cfg.grass_enable ? on_lbl : off_lbl, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            const bool is_on = (cfg.grass_enable != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                HeavyConfig next = cfg;
                next.grass_enable = 1u;
                next.master_enable = 1u;
                commit_config_change(next);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                HeavyConfig next = cfg;
                next.grass_enable = 0u;
                commit_config_change(next);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 9: Outline Polish (instant cb3)
    make_combo_id(cid, id_prefix, "Outline");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Outline Polish", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, outline_mode_label(cfg.outline_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_HEAVY_SHADERS", false, kSelectableDisabled, {});
        } else {
            constexpr OutlineMode kOutlines[2] = {outline_editorial, outline_stock};
            for (OutlineMode o : kOutlines) {
                const bool sel = (cfg.outline_mode == o);
                if (g_ui_selectable(outline_mode_label(o), sel, 0, {}) && !sel) {
                    HeavyConfig next = cfg;
                    next.outline_mode = o;
                    commit_config_change(next);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    if (show_tuning) {
        // Compact strength tuning rows in MOD SETTINGS -> HEAVY SHADERS (instant 1-frame live updates).
        draw_strength_row(origin, width, row_height, combo_w, "Specular Strength", id_prefix, "SpecStr",
                          cfg, cfg.spec_strength, locked);
        draw_strength_row(origin, width, row_height, combo_w, "GTAO Strength", id_prefix, "AoStr",
                          cfg, cfg.ao_strength, locked);
        draw_strength_row(origin, width, row_height, combo_w, "Contact Shadows", id_prefix, "ContactStr",
                          cfg, cfg.contact_strength, locked);
        draw_strength_row(origin, width, row_height, combo_w, "Color Bounce", id_prefix, "BounceStr",
                          cfg, cfg.bounce_strength, locked);
    }
}

void on_graphics_row(void*, float row_height, void*) {
    draw_heavy_controls(row_height, "Gfx", false);
}

void on_mod_settings_section(float row_height, void*) {
    draw_heavy_controls(row_height, "Ms", true);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

    const HeavyBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town build (requires Steam build 27184849 or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_log = api->log;
    g_renderer_tail_delta = tbl->renderer_tail_delta;
    if (api->game_dir && api->game_dir[0] != '\0')
        str_copy(g_host_game_dir, sizeof(g_host_game_dir), api->game_dir);
    if (api->mod_dir && api->mod_dir[0] != '\0')
        str_copy(g_host_mod_dir, sizeof(g_host_mod_dir), api->mod_dir);

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;

    // Resolve unhooked game, SDL3 GPU, and UI entry points.
    g_reload_scene_shaders = reinterpret_cast<ReloadShadersFn>(api->resolve_rva(tbl->reload_scene_shaders));
    g_sdl_create_buffer = reinterpret_cast<CreateBufferFn>(api->resolve_rva(0x135C170u + td));
    g_sdl_create_compute_pipe = reinterpret_cast<CreateComputePipeFn>(api->resolve_rva(0x135C180u + td));
    g_sdl_release_compute_pipe = reinterpret_cast<ReleaseComputePipeFn>(api->resolve_rva(0x135E8F0u + td));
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
    g_sdl_copy_texture = reinterpret_cast<CopyTextureFn>(api->resolve_rva(0x135C0E0u + td));
    g_sdl_end_copy = reinterpret_cast<EndCopyFn>(api->resolve_rva(0x135C610u + td));
    g_slot_sdl_submit = static_cast<void* const*>(api->resolve_rva(0x1AE6C28u + sd));
    g_sdl_wait_gpu = reinterpret_cast<WaitGpuFn>(api->resolve_rva(0x135F9A0u + td));
    g_sdl_begin_compute = reinterpret_cast<BeginComputeFn>(api->resolve_rva(0x135BD60u + td));
    g_sdl_bind_compute_pipe = reinterpret_cast<BindComputePipeFn>(api->resolve_rva(0x135BDB0u + td));
    g_sdl_bind_compute_samplers = reinterpret_cast<BindComputeSamplersFn>(api->resolve_rva(0x135BDC0u + td));
    g_sdl_push_compute_uniform = reinterpret_cast<PushComputeUniformFn>(api->resolve_rva(0x135E6F0u + td));
    g_sdl_dispatch_compute = reinterpret_cast<DispatchComputeFn>(api->resolve_rva(0x135C510u + td));
    g_sdl_end_compute = reinterpret_cast<EndComputeFn>(api->resolve_rva(0x135C600u + td));
    g_sdl_bind_fragment_samplers = reinterpret_cast<BindFragSamplersFn>(api->resolve_rva(0x135BDF0u + td));
    g_sdl_push_fragment_uniform = reinterpret_cast<PushFragUniformFn>(api->resolve_rva(0x135E710u + td));
    g_sdl_draw_primitives = reinterpret_cast<DrawPrimitivesFn>(api->resolve_rva(0x135C570u + td));
    g_sdl_end_render_pass = reinterpret_cast<EndRenderPassFn>(api->resolve_rva(0x135C620u + td));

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

    // 1. On-the-fly CPU geometry analysis hooks at UploadMeshToGPU (VB + IB).
    CHECK_OK(api->hook_call(tbl->upload_mesh_vb_site, tbl->upload_buffer_target,
                            reinterpret_cast<void*>(&upload_mesh_vb_hook),
                            reinterpret_cast<void**>(&g_orig_upload_mesh_vb)), "upload_mesh_vb");
    CHECK_OK(api->hook_call(tbl->upload_mesh_ib_site, tbl->upload_buffer_target,
                            reinterpret_cast<void*>(&upload_mesh_ib_hook),
                            reinterpret_cast<void**>(&g_orig_upload_mesh_ib)), "upload_mesh_ib");

    // 2. Chained shader file override hooks.
    CHECK_OK(api->hook_call(tbl->read_shader_0, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_shader[0])), "read_shader_0");
    CHECK_OK(api->hook_call(tbl->read_shader_1, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_shader[1])), "read_shader_1");

    // 3. Pre-post screen-space GTAO + Contact Shadows + Bounce + renderer capture hook.
    CHECK_OK(api->hook_call(tbl->scene_post_call, tbl->scene_post_target,
                            reinterpret_cast<void*>(&scene_post_hook),
                            reinterpret_cast<void**>(&g_orig_scene_post)), "scene_post");

    // 4. Chainable SDL3 GPU shader/pipeline/pass/buffer/device hooks.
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

    // 5. Frame-boundary ImGui::Render hooks for safe world-mode shader hot-reload.
    constexpr ImGuiRenderFn kRenderHooks[4] = {
        imgui_render_hook<0>, imgui_render_hook<1>, imgui_render_hook<2>, imgui_render_hook<3>
    };
    for (size_t i = 0; i < 4; ++i) {
        CHECK_OK(api->hook_call(tbl->imgui_render_sites[i], tbl->imgui_render_target,
                                reinterpret_cast<void*>(kRenderHooks[i]),
                                reinterpret_cast<void**>(&g_orig_imgui_render[i])), "imgui_render");
    }

    // 6. Register synchronized live UI in Settings -> Graphics and ESC/Main Menu -> MOD SETTINGS,
    //    publish lightweight "dt.heavy_shaders" v1 status service (for outlines live coexistence),
    //    and connect to "dt.vehicle_opt" v1 in post-init.
    CHECK_OK(api->register_graphics_row(&on_graphics_row, nullptr), "graphics_row");
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section)
        api->register_mod_settings_section("HEAVY SHADERS", &on_mod_settings_section, nullptr);
    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        CHECK_OK(api->register_service(DT_HEAVY_SHADERS_SERVICE_NAME, DT_HEAVY_SHADERS_ABI_VERSION,
                                       &g_heavy_shaders_service), "register_service");
    }
    if (DT_HOST_HAS_FIELD(api, query_service) && api->query_service) {
        g_host_query_service = api->query_service;
        if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init)
            api->register_post_init(&on_post_init, nullptr);
    }

#undef CHECK_OK

    ensure_initialized();
    api->log(DT_LOG_INFO, kTag, "Dirt Town Heavy Shaders & Materials plugin initialized");
    return DT_MOD_OK;
}
