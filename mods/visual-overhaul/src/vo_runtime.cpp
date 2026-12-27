/* Dirt Town Visual Overhaul — Unified Runtime Plugin (visual_overhaul.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1 (priority 38).
 * Supports Steam App 5275590 Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, and 27140130.
 *
 * Capabilities:
 *   1. Multi-lane shader composer routing shaders/ (Heavy PBR + GeoVert8), shaders_clean/
 *      (1K Clean PBR vehicles without GeoVert8 + Tileable 1K grass), shaders_procedural/
 *      (0-VRAM pure-HLSL ground & particles), Stock, and optional external mods/<pack>/mod.toml.
 *   2. Pass A: On-the-fly CPU GeoVert8 geometry analysis hooked at UploadMeshToGPU (VB + IB),
 *      active ONLY when Vehicles = Heavy PBR + Wear (zero CPU/VRAM overhead in Clean/Procedural/Off).
 *   3. Pass B/C: DXBC PSV0 reflection for space2 samplers (+2 / +3 with "dt.vehicle_opt" v1/v2)
 *      and space3 cbuffers (64-byte VisualParams on cb3), 4 quality-tiered aniso samplers
 *      (2x/4x/8x/16x), conditional startup prefetch, and true dynamic GPU atlas unloading to 0 MiB.
 *   4. Pass D: Embedded clean-room SM 6.2 screen-space GTAO + sun contact shadows + colored
 *      diffuse bounce with immediate 5-RT VRAM release when resolved GTAO is Off.
 *   5. Grass: Disabled (Hidden / +FPS) draw-skip tracking grass_vs and grass_tuft_fs pipelines
 *      (leaving scrub_vs bushes/shrubs/flowers intact) with zero-reload Stock <-> Hidden toggle.
 *   6. Compact synchronized UI in Settings -> Graphics (5 rows) and MOD SETTINGS -> VISUAL OVERHAUL
 *      (sectioned <= 8 rows + compact dynamic resource status line), user-editable presets/<id>.toml,
 *      atomic dt_visual_overhaul.toml persistence with fallback migration from dt_heavy_shaders.toml
 *      and dt_materials.toml, and "dt.heavy_shaders" v1 service publishing for outlines.dll.
 */

#include "dt_mod_api.h"
#include "dt_graphics_quality.h"
#include "dt_vehicle_opt_api.h"
#include "geo_bake.h"
#include "vo_core.h"
#include "vo_switch_trace.h"
#include "vo_embedded_shaders.h"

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
__declspec(dllimport) void* __stdcall FindFirstFileExW(const char16_t*, uint32_t, void*, uint32_t, void*, uint32_t);
__declspec(dllimport) int32_t __stdcall FindNextFileW(void*, void*);
__declspec(dllimport) int32_t __stdcall FindClose(void*);
__declspec(dllimport) uint32_t __stdcall GetFileAttributesW(const char16_t*);
__declspec(dllimport) int32_t __stdcall MoveFileExW(const char16_t*, const char16_t*, uint32_t);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) int32_t __stdcall QueryPerformanceCounter(int64_t*);
__declspec(dllimport) int32_t __stdcall QueryPerformanceFrequency(int64_t*);
using WinThreadProc = uint32_t (__stdcall *)(void*);
__declspec(dllimport) void* __stdcall CreateThread(void*, size_t, WinThreadProc, void*, uint32_t, uint32_t*);
__declspec(dllimport) uint32_t __stdcall WaitForSingleObject(void*, uint32_t);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

} // extern "C"

namespace {

using namespace dt_vo;

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kTag[] = "visual-overhaul";
constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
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
constexpr uint32_t kWaitInfinite = 0xFFFFFFFFu;

// LookConfig and quality move together, independently of clods reach and the GPU context.
constexpr uint32_t kOffRendererGrassNear = 0x598u;
constexpr uint32_t kOffRendererGrassRadius = 0x5B8u;
constexpr uint32_t kOffRendererTerrainLodScale = 0x780u;
constexpr uint32_t kOffRendererQualityPreset = 0x870u;

constexpr float kAnisoTiers[4] = {2.0f, 4.0f, 8.0f, 16.0f};

// Verified SDL3 3.2+ GPU constants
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

// Exact SDL3 3.2+ GPU ABI structs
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
    float sun_view[4];
    float ao_params[4];
    float contact_params[4];
};
static_assert(sizeof(GtaoComputeCB) == 112);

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

struct VisualBuildTable {
    uint32_t reload_scene_shaders;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t renderer_tail_delta;
    uint32_t get_settings_rva;
    uint32_t off_settings_graphics;
    uint32_t off_renderer_clods_reach;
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
    uint32_t renderer_look_delta;
};

constexpr VisualBuildTable kBuild27700264 = {
    0xBC95E0u, -0x51440, 0x665C0u, 0x68u,
    0xABDBB0u, 0x28u, 0x93Cu,
    0xBD47EAu, 0xBD4810u, 0x129F140u,
    0x129E637u, 0x129E73Du, 0x129C7D0u,
    0xBFEAC1u, 0xBF69D0u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u}, 0x17515B0u,
    0x12885E0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
    0x8u,
};

constexpr VisualBuildTable kBuild27634278 = {
    0xC24860u, 0x893A0, 0x1D2B80u, 0x68u,
    0xB2E100u, 0x28u, 0x93Cu,
    0xC52619u, 0xC52646u, 0x1376520u,
    0x1378427u, 0x137855Du, 0x1377AD0u,
    0xC676B8u, 0xC4FCB0u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u}, 0x182BD70u,
    0x1369100u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
    0x8u,
};

constexpr VisualBuildTable kBuild27601761 = {
    0xC1D8A0u, 0x67360, 0x1ADB60u, 0x68u,
    0xB27680u, 0x28u, 0x93Cu,
    0xC4C9C9u, 0xC4C9F6u, 0x13544E0u,
    0x13563E7u, 0x135651Du, 0x1355A90u,
    0xC61948u, 0xC4A070u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u}, 0x1809D30u,
    0x13470C0u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
    0x8u,
};

constexpr VisualBuildTable kBuild27535554 = {
    0xC7BBE0u, 0xD9FE0, 0x234FA0u, 0x68u,
    0xB83820u, 0x28u, 0x93Cu,
    0xCAAA89u, 0xCAAAB6u, 0x13C76A0u,
    0x13C92F7u, 0x13C942Du, 0x13C89A0u,
    0xCBAA98u, 0xCA4230u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u}, 0x187C9B0u,
    0x13BE2D0u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
    0x8u,
};

constexpr VisualBuildTable kBuild27489676 = {
    0xCD19B0u, 0x139E60, 0x233F80u, 0x68u,
    0xBA34C0u, 0x28u, 0x93Cu,
    0xCAC7EEu, 0xCAC814u, 0x14228D0u,
    0x1424527u, 0x142465Du, 0x1423BD0u,
    0xCE3BC2u, 0xCC9530u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u}, 0x18DC830u,
    0x1419730u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
    0x8u,
};

constexpr VisualBuildTable kBuild27427751 = {
    0xCC7380u, 0x124220, 0x21CF80u, 0x60u,
    0xB98BA0u, 0x28u, 0x93Cu,
    0xCA212Eu, 0xCA2154u, 0x140CC90u,
    0x140E8E7u, 0x140EA1Du, 0x140DF90u,
    0xCD949Cu, 0xCBEE70u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u}, 0x18C6470u,
    0x1403AF0u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
    0x8u,
};

constexpr VisualBuildTable kBuild27397682 = {
    0xCB7A40u, 0x102920, 0x1F9EC0u, 0x60u,
    0xB89460u, 0x28u, 0x93Cu,
    0xC927EEu, 0xC92814u, 0x13EB390u,
    0x13ECFE7u, 0x13ED11Du, 0x13EC690u,
    0xCC9B5Cu, 0xCAF530u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u}, 0x18A4B70u,
    0x13E21F0u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
    0x8u,
};

constexpr VisualBuildTable kBuild27366926 = {
    0xC4F5C0u, 0x615E0, 0x144E80u, 0x60u,
    0xB23860u, 0x28u, 0x93Cu,
    0xC2A52Eu, 0xC2A554u, 0x134AA50u,
    0x134C6A7u, 0x134C7DDu, 0x134BD50u,
    0xC61804u, 0xC470B0u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u}, 0x1803730u,
    0x13418B0u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
    0x8u,
};

constexpr VisualBuildTable kBuild27314317 = {
    0xBF3A80u, -0x5C60, 0xDADE0u, 0x60u,
    0xACF400u, 0x28u, 0x93Cu,
    0xBCE9EEu, 0xBCEA14u, 0x12E3810u,
    0x12E5467u, 0x12E559Du, 0x12E4B10u,
    0xC05CC4u, 0xBEB570u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u}, 0x179C4F0u,
    0x12DA670u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
    0x8u,
};

constexpr VisualBuildTable kBuild27290801 = {
    0xBDBC40u, -0x14560, 0xCAE20u, 0x60u,
    0xAB75C0u, 0x28u, 0x934u,
    0xBB6BAEu, 0xBB6BD4u, 0x12D4F10u,
    0x12D6B67u, 0x12D6C9Du, 0x12D6210u,
    0xBEDE84u, 0xBD3730u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u}, 0x178DBF0u,
    0x12CBD70u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
    0u,
};

constexpr VisualBuildTable kBuild27267753 = {
    0xBA1CC0u, -0x53AE0, 0x8AE20u, 0x60u,
    0xA7DF40u, 0x28u, 0x934u,
    0xB7CC2Eu, 0xB7CC54u, 0x1295990u,
    0x12975E7u, 0x129771Du, 0x1296C90u,
    0xBB3EC4u, 0xB997B0u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0x128C830u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
    0u,
};

constexpr VisualBuildTable kBuild27184849 = {
    0xC19E80u, 0x73200, 0x780E0u, 0x48u,
    0xA22CB0u, 0x28u, 0x934u,
    0xBF6AEEu, 0xBF6B14u, 0x13563C0u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    0u,
};

constexpr VisualBuildTable kBuild27140130 = {
    0xBD4040u, 0, 0x0u, 0x0u,
    0x9E6C90u, 0x20u, 0x900u,
    0xBB0F6Eu, 0xBB0F94u, 0x12E3580u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    0u,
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

constexpr uint32_t kMaxDeferredRawBytes = 64u * 1024u * 1024u;

struct DeferredRawMesh {
    void* verts_copy;
    void* indices_copy;
    uint32_t vert_count;
    uint32_t idx_count;
    uint32_t total_bytes;
};

struct MeshGeoKey {
    uint64_t vb_hash;
    uint64_t ib_hash;
    uint32_t vert_count;
    uint32_t idx_count;
};

struct GpuAtlasState {
    void* device;
    void* albedo_tex;
    void* normal_tex;
    void* bypass_tex;
    void* baked_fallback_tex;
    void* samplers[4]; // Quality-tiered 2x / 4x / 8x / 16x anisotropy samplers
    uint32_t loaded_real;
    uint32_t is_bc7;
    char loaded_path[kMaxPathLen];
};

struct AtlasPrefetchState {
    void* thread_handle;
    char path[kMaxPathLen];
    DtMatHeader hdr;
    uint32_t array_bytes;
    void* ram_buf;
    uint32_t ram_bytes;
    uint8_t started;
    uint8_t ready_ok;
    uint8_t pad[2];
};

struct LiveParamsSnapshot {
    volatile uint32_t seqlock;
    uint32_t version;
    VisualParams params;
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
    HandleMap<kGeoMapCap, MeshGeoKey> mesh_geo_keys;
    HandleMap<kGeoMapCap, DeferredRawMesh> deferred_raw;
    uint32_t deferred_raw_bytes;
    HandleMap<kShaderMapCap, VsGeoLayout> vs_shaders;
    HandleMap<kShaderMapCap, uint32_t> fs_atlas_shaders;
    HandleMap<kShaderMapCap, uint8_t> grass_vs_shaders;
    HandleMap<kShaderMapCap, uint8_t> grass_tuft_fs_shaders;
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
    volatile uint8_t logged_grass_hidden;
    UiSection ui_section;
    uint8_t pad_rt[2];
    uint32_t params_seq;
    ParamsPushCache params_cache;
    uint32_t override_hits;
    uint32_t bake_count;
    VisualConfig cfg;
    UserPresetList user_presets;
    ExternalPackList ext_packs;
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
PresetSwitchTrace g_switch_trace{};
char g_switch_log[768]{};

RuntimeState g_rt{};
SpinLock g_state_lock{0u};
SpinLock g_init_lock{0u};
SpinLock g_bake_lock{0u};
GeoBakeScratch g_geo_scratch{};
GeoBakeCache g_geo_cache{};
geo_detail::ReusableBuf g_geo_out_buf{};
AtlasPrefetchState g_atlas_prefetch{};
LiveParamsSnapshot g_params_snap{};
char g_cfg_io_buf[4096]{};

volatile uint8_t g_outline_polish_active = 0u;
volatile uint8_t g_grass_hidden_live = 0u;
void* g_grass_bound_pass_fast = nullptr;
volatile uint32_t g_grass_bound_count_fast = 0u;
volatile uint8_t g_pending_grass_vs = 0u;
volatile uint8_t g_pending_grass_tuft_fs = 0u;
volatile uint32_t g_grass_draws_skipped = 0u;
volatile uint32_t g_live_quality = 3u;
volatile uint32_t g_live_aniso_idx = 3u;
volatile uint32_t g_params_cache_reset = 0u;

void* g_vo_renderer = nullptr;
uint32_t g_renderer_tail_delta = 0x48u;
uint32_t g_off_settings_graphics = 0x28u;
uint32_t g_off_renderer_clods_reach = 0x934u;
uint32_t g_renderer_look_delta = 0u;

DtGraphicsSettingsFn g_get_settings = nullptr;

void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
bool (*g_host_read_mod_choice)(size_t, DtModChoice*) = nullptr;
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
using DrawPrimitivesFn = void (WIN_ABI *)(void* pass, uint32_t num_vertices, uint32_t num_instances, uint32_t first_vertex, uint32_t first_instance);
using DrawIndexedPrimitivesFn = void (WIN_ABI *)(void* pass, uint32_t num_indices, uint32_t num_instances, uint32_t first_index, int32_t vertex_offset, uint32_t first_instance);
using DrawPrimitivesIndirectFn = void (WIN_ABI *)(void* pass, void* buffer, uint32_t offset, uint32_t draw_count);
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
DrawPrimitivesFn g_orig_draw_primitives = nullptr;
DrawIndexedPrimitivesFn g_orig_draw_indexed_primitives = nullptr;
DrawPrimitivesIndirectFn g_orig_draw_primitives_indirect = nullptr;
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
uint32_t win_count_dxil_shaders(const char* shaders_dir) {
    char pattern[kMaxPathLen];
    str_copy(pattern, sizeof(pattern), shaders_dir);
    if (!str_append(pattern, sizeof(pattern), "\\*.dxil"))
        return 0u;
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_wide(pattern, wpat, kMaxPathLen))
        return 0u;
    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return 0u;
    uint32_t count = 0u;
    do {
        if ((fd.attributes & kFileAttrDir) == 0u)
            ++count;
    } while (FindNextFileW(find, &fd) != 0);
    FindClose(find);
    return count;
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

bool is_sibling_mod_disabled(const char* mod_id) {
    if (!g_host_read_mod_choice || !mod_id || mod_id[0] == '\0')
        return false;
    for (size_t idx = 0; ; ++idx) {
        DtModChoice choice{};
        if (!g_host_read_mod_choice(idx, &choice))
            break;
        if (choice.id && str_eq(choice.id, mod_id))
            return choice.enabled == 0u;
    }
    return false;
}

__attribute__((noinline))
void scan_user_presets() {
    reset_user_presets(g_rt.user_presets);
    if (g_rt.mod_dir[0] == '\0')
        return;
    char pattern[kMaxPathLen];
    str_copy(pattern, sizeof(pattern), g_rt.mod_dir);
    if (!str_append(pattern, sizeof(pattern), "\\presets\\*.toml"))
        return;
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_wide(pattern, wpat, kMaxPathLen))
        return;

    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;

    do {
        if ((fd.attributes & kFileAttrDir) != 0u)
            continue;
        char fname[kMaxNameLen + 8u];
        if (!wide_to_utf8(fd.file_name, fname, sizeof(fname)))
            continue;
        const size_t flen = str_len(fname);
        if (flen <= 5u)
            continue;
        char stem[kMaxNameLen];
        str_copy_n(stem, sizeof(stem), fname, flen - 5u);
        if (!is_safe_id(stem))
            continue;

        char full_path[kMaxPathLen];
        str_copy(full_path, sizeof(full_path), g_rt.mod_dir);
        if (!str_append(full_path, sizeof(full_path), "\\presets\\")
            || !str_append(full_path, sizeof(full_path), fname)) {
            continue;
        }
        size_t text_len = 0u;
        if (!win_read_text_file(full_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), text_len))
            continue;
        UserPreset preset{};
        if (parse_user_preset(g_cfg_io_buf, text_len, stem, preset))
            add_user_preset(g_rt.user_presets, preset);
    } while (FindNextFileW(find, &fd) != 0);
    FindClose(find);
    sort_user_presets(g_rt.user_presets);
}

__attribute__((noinline))
void scan_external_packs_in_root(const char* root_sub, uint8_t in_dt_mods) {
    char pattern[kMaxPathLen];
    str_copy(pattern, sizeof(pattern), g_rt.game_dir);
    if (!str_append(pattern, sizeof(pattern), "\\")
        || !str_append(pattern, sizeof(pattern), root_sub)
        || !str_append(pattern, sizeof(pattern), "\\*")) {
        return;
    }
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_wide(pattern, wpat, kMaxPathLen))
        return;

    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;

    do {
        if ((fd.attributes & kFileAttrDir) == 0u)
            continue;
        char dir_id[kMaxNameLen];
        if (!wide_to_utf8(fd.file_name, dir_id, sizeof(dir_id)) || !is_safe_id(dir_id))
            continue;
        if (is_skipped_plugin_dir(dir_id) || is_sibling_mod_disabled(dir_id))
            continue;

        // Strictly require <root_sub>/<pack>/mod.toml (never absorb mod.json-only plugin folders).
        char probe[kMaxPathLen];
        str_copy(probe, sizeof(probe), g_rt.game_dir);
        if (!str_append(probe, sizeof(probe), "\\")
            || !str_append(probe, sizeof(probe), root_sub)
            || !str_append(probe, sizeof(probe), "\\")
            || !str_append(probe, sizeof(probe), dir_id)
            || !str_append(probe, sizeof(probe), "\\mod.toml")
            || !win_file_exists(probe, nullptr)) {
            continue;
        }
        size_t manifest_len = 0u;
        if (!win_read_text_file(probe, g_cfg_io_buf, sizeof(g_cfg_io_buf), manifest_len))
            continue;

        str_copy(probe, sizeof(probe), g_rt.game_dir);
        const bool has_sdir = str_append(probe, sizeof(probe), "\\")
            && str_append(probe, sizeof(probe), root_sub)
            && str_append(probe, sizeof(probe), "\\")
            && str_append(probe, sizeof(probe), dir_id)
            && str_append(probe, sizeof(probe), "\\shaders");
        const uint32_t shader_count = has_sdir ? win_count_dxil_shaders(probe) : 0u;

        str_copy(probe, sizeof(probe), g_rt.game_dir);
        const bool has_atlas = str_append(probe, sizeof(probe), "\\")
            && str_append(probe, sizeof(probe), root_sub)
            && str_append(probe, sizeof(probe), "\\")
            && str_append(probe, sizeof(probe), dir_id)
            && str_append(probe, sizeof(probe), "\\materials.dtmat")
            && win_file_exists(probe, nullptr);

        if (shader_count == 0u && !has_atlas)
            continue;

        ExternalPackEntry entry{};
        if (!parse_external_pack_manifest(g_cfg_io_buf, manifest_len, dir_id, entry))
            continue;
        entry.shader_count = shader_count;
        entry.has_shaders = shader_count > 0u ? 1u : 0u;
        entry.has_atlas = has_atlas ? 1u : 0u;
        entry.in_dt_mods = in_dt_mods;
        add_external_pack(g_rt.ext_packs, entry);
    } while (FindNextFileW(find, &fd) != 0);
    FindClose(find);
}

bool path_has_dt_mods_segment(const char* p) {
    if (!p)
        return false;
    const size_t len = str_len(p);
    constexpr char kTok[] = "dt_mods";
    for (size_t i = 0; i + 7u <= len; ++i) {
        const bool start_ok = (i == 0u || p[i - 1u] == '/' || p[i - 1u] == '\\');
        const bool end_ok = (i + 7u == len || p[i + 7u] == '/' || p[i + 7u] == '\\');
        if (!start_ok || !end_ok)
            continue;
        bool match = true;
        for (size_t j = 0; j < 7u; ++j) {
            char c = p[i + j];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
            if (c != kTok[j]) { match = false; break; }
        }
        if (match)
            return true;
    }
    return false;
}

__attribute__((noinline))
void scan_external_packs() {
    reset_external_packs(g_rt.ext_packs);
    if (g_rt.game_dir[0] == '\0')
        return;
    if (path_has_dt_mods_segment(g_rt.mod_dir)) {
        scan_external_packs_in_root("dt_mods", 1u);
        scan_external_packs_in_root("mods", 0u);
    } else {
        scan_external_packs_in_root("mods", 0u);
        scan_external_packs_in_root("dt_mods", 1u);
    }
    sort_external_packs(g_rt.ext_packs);
}

__attribute__((noinline))
bool save_visual_config_now(const VisualConfig& cfg, const char* external_pack_id) {
    if (g_rt.game_dir[0] == '\0')
        return false;
    char cfg_path[kMaxPathLen];
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (!str_append(cfg_path, sizeof(cfg_path), "\\dt_visual_overhaul.toml"))
        return false;
    char out[1280];
    const size_t n = serialize_visual_config(cfg, external_pack_id, out, sizeof(out));
    if (n == 0u)
        return false;
    return win_save_file_atomic(cfg_path, out, n);
}

// ---------- Live Quality & LookConfig Reader + Lock-Free Seqlock Snapshot ----------

uint32_t read_live_quality_and_look(const VisualConfig& cfg, void* renderer, LookDistances& out_look) {
    const int32_t raw_q = dt_read_graphics_quality(
        renderer, g_renderer_look_delta + kOffRendererQualityPreset,
        g_get_settings, g_off_settings_graphics);
    const uint32_t live_q = clamp_quality_preset(raw_q);
    const uint32_t eff_q = effective_quality_tier(cfg, live_q);
    if (renderer) {
        const auto* rbytes = static_cast<const unsigned char*>(renderer);
        LookDistances raw{};
        raw.grass_near = *reinterpret_cast<const float*>(rbytes + g_renderer_look_delta + kOffRendererGrassNear + eff_q * 4u);
        raw.grass_radius = *reinterpret_cast<const float*>(rbytes + g_renderer_look_delta + kOffRendererGrassRadius + eff_q * 4u);
        raw.terrain_lod_scale = *reinterpret_cast<const float*>(rbytes + g_renderer_look_delta + kOffRendererTerrainLodScale + eff_q * 4u);
        raw.clods_reach = *reinterpret_cast<const float*>(rbytes + g_off_renderer_clods_reach + eff_q * 4u);
        out_look = sanitize_look_distances(raw, eff_q);
    } else {
        out_look = default_look_distances(eff_q);
    }
    return live_q;
}

bool visual_params_equal(const VisualParams& a, const VisualParams& b) {
    const auto* pa = reinterpret_cast<const uint32_t*>(&a);
    const auto* pb = reinterpret_cast<const uint32_t*>(&b);
    for (size_t i = 0; i < sizeof(VisualParams) / 4u; ++i) {
        if (pa[i] != pb[i])
            return false;
    }
    return true;
}

uint32_t refresh_live_snapshot(const VisualConfig& cfg, void* renderer) {
    LookDistances look{};
    const uint32_t live_q = read_live_quality_and_look(cfg, renderer, look);
    const VisualParams next_vp = build_visual_params(cfg, live_q, look);
    const uint32_t aniso_idx = effective_aniso_index(cfg, live_q);
    const uint8_t outline_on = is_outline_polish_active(cfg, live_q) ? 1u : 0u;
    const uint8_t grass_hide = is_grass_hidden_active(cfg) ? 1u : 0u;

    __atomic_store_n(&g_live_quality, live_q, __ATOMIC_RELEASE);
    __atomic_store_n(&g_live_aniso_idx, aniso_idx, __ATOMIC_RELEASE);
    __atomic_store_n(&g_outline_polish_active, outline_on, __ATOMIC_RELEASE);
    __atomic_store_n(&g_grass_hidden_live, grass_hide, __ATOMIC_RELEASE);

    if (g_params_snap.version == 0u || !visual_params_equal(g_params_snap.params, next_vp)) {
        const uint32_t s = __atomic_load_n(&g_params_snap.seqlock, __ATOMIC_RELAXED);
        __atomic_store_n(&g_params_snap.seqlock, s + 1u, __ATOMIC_RELEASE);
        __atomic_thread_fence(__ATOMIC_ACQ_REL);
        g_params_snap.params = next_vp;
        g_params_snap.version = (g_params_snap.version == 0u) ? 1u : (g_params_snap.version + 1u);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&g_params_snap.seqlock, s + 2u, __ATOMIC_RELEASE);
    }
    return live_q;
}

bool read_live_snapshot(VisualParams& out_params, uint32_t& out_ver) {
    for (uint32_t tries = 0; tries < 64u; ++tries) {
        const uint32_t s0 = __atomic_load_n(&g_params_snap.seqlock, __ATOMIC_ACQUIRE);
        if ((s0 & 1u) != 0u) {
            __builtin_ia32_pause();
            continue;
        }
        out_params = g_params_snap.params;
        out_ver = g_params_snap.version;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        const uint32_t s1 = __atomic_load_n(&g_params_snap.seqlock, __ATOMIC_ACQUIRE);
        if (s0 == s1)
            return out_ver != 0u;
    }
    return false;
}

// ---------- Background materials.dtmat Pre-Reader (Conditional on Active Atlas Category) ----------

uint32_t __stdcall atlas_prefetch_thread_proc(void* param) {
    auto* pf = static_cast<AtlasPrefetchState*>(param);
    if (!pf || pf->path[0] == '\0')
        return 0u;
    void* handle = win_open_read_utf8(pf->path);
    if (handle == invalid_handle() || !handle)
        return 0u;
    DtMatHeader hdr{};
    uint32_t array_bytes = 0u;
    if (!win_read_exact(handle, &hdr, sizeof(hdr)) || !validate_dtmat_header(hdr, array_bytes)) {
        CloseHandle(handle);
        return 0u;
    }
    void* ram = win_alloc(hdr.data_bytes);
    if (!ram) {
        CloseHandle(handle);
        return 0u;
    }
    const bool ok = win_read_exact(handle, ram, hdr.data_bytes);
    CloseHandle(handle);
    if (!ok) {
        win_free(ram);
        return 0u;
    }
    pf->hdr = hdr;
    pf->array_bytes = array_bytes;
    pf->ram_buf = ram;
    pf->ram_bytes = hdr.data_bytes;
    __atomic_store_n(&pf->ready_ok, 1u, __ATOMIC_RELEASE);
    return 0u;
}

void start_atlas_prefetch() {
    if (g_atlas_prefetch.started)
        return;
    if (!any_atlas_category_active(g_rt.cfg, has_active_external_atlas(g_rt.ext_packs)))
        return;
    g_atlas_prefetch.started = 1u;
    if (!resolve_visual_atlas_path(g_rt.mod_dir, g_rt.game_dir, &g_rt.ext_packs,
                                   g_atlas_prefetch.path, sizeof(g_atlas_prefetch.path),
                                   win_file_exists, nullptr)) {
        g_atlas_prefetch.path[0] = '\0';
        return;
    }
    void* th = CreateThread(nullptr, 0u, &atlas_prefetch_thread_proc, &g_atlas_prefetch, 0u, nullptr);
    g_atlas_prefetch.thread_handle = th;
}

void join_atlas_prefetch() {
    if (g_atlas_prefetch.thread_handle) {
        WaitForSingleObject(g_atlas_prefetch.thread_handle, kWaitInfinite);
        CloseHandle(g_atlas_prefetch.thread_handle);
        g_atlas_prefetch.thread_handle = nullptr;
    }
}

void discard_atlas_prefetch() {
    join_atlas_prefetch();
    if (g_atlas_prefetch.ram_buf) {
        win_free(g_atlas_prefetch.ram_buf);
        g_atlas_prefetch.ram_buf = nullptr;
    }
    g_atlas_prefetch.ram_bytes = 0u;
    g_atlas_prefetch.ready_ok = 0u;
    g_atlas_prefetch.started = 0u;
    g_atlas_prefetch.path[0] = '\0';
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
        log_msg(DT_LOG_INFO, "Connected to dt.vehicle_opt service (+3 sampler & companion slot cooperation)");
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

__attribute__((noinline))
void load_initial_config_files() {
    if (g_rt.game_dir[0] == '\0')
        return;
    char cfg_path[kMaxPathLen];
    size_t cfg_len = 0u;

    // 1. Primary: dt_visual_overhaul.toml
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (str_append(cfg_path, sizeof(cfg_path), "\\dt_visual_overhaul.toml")
        && win_read_text_file(cfg_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), cfg_len)) {
        char ext_pack[kMaxNameLen]{};
        parse_visual_config(g_cfg_io_buf, cfg_len, g_rt.cfg, ext_pack, sizeof(ext_pack));
        if (ext_pack[0] != '\0')
            select_external_pack(g_rt.ext_packs, ext_pack);
        return;
    }

    // 2. Fallback one-way migration from dt_heavy_shaders.toml
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (str_append(cfg_path, sizeof(cfg_path), "\\dt_heavy_shaders.toml")
        && win_read_text_file(cfg_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), cfg_len)) {
        if (import_heavy_shaders_config(g_cfg_io_buf, cfg_len, g_rt.cfg)) {
            log_msg(DT_LOG_INFO, "Migrated initial settings from dt_heavy_shaders.toml");
            return;
        }
    }

    // 3. Fallback one-way migration from dt_materials.toml
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (str_append(cfg_path, sizeof(cfg_path), "\\dt_materials.toml")
        && win_read_text_file(cfg_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), cfg_len)) {
        char ext_pack[kMaxNameLen]{};
        if (import_materials_config(g_cfg_io_buf, cfg_len, g_rt.cfg, ext_pack, sizeof(ext_pack))) {
            if (ext_pack[0] != '\0')
                select_external_pack(g_rt.ext_packs, ext_pack);
            log_msg(DT_LOG_INFO, "Migrated initial settings from dt_materials.toml");
            return;
        }
    }
}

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
    g_rt.ui_section = sec_overview;
    g_rt.params_seq = 1u;
    g_rt.params_cache.reset();
    g_geo_scratch.alloc_returns_zeroed = true;

    scan_user_presets();
    scan_external_packs();
    load_initial_config_files();

    char env_val[64];
    zero_bytes(env_val, sizeof(env_val));
    const uint32_t env_len = GetEnvironmentVariableA("DT_VISUAL_OVERHAUL", env_val, sizeof(env_val));
    if (env_len > 0u && env_len < sizeof(env_val)) {
        if (parse_visual_env_token(env_val, env_len, g_rt.cfg, &g_rt.user_presets))
            g_rt.env_forced = 1u;
    }

    refresh_live_snapshot(g_rt.cfg, nullptr);

    char bench_env[8];
    zero_bytes(bench_env, sizeof(bench_env));
    if (GetEnvironmentVariableA("DT_VO_BENCH", bench_env, sizeof(bench_env)) > 0u && bench_env[0] == '1') {
        QueryPerformanceFrequency(&g_bench.freq);
        g_bench.enabled = (g_bench.freq > 0) ? 1u : 0u;
        g_bench.count = 0u;
        g_bench.last_qpc = 0;
    }

    char msg[256];
    str_copy(msg, sizeof(msg), "Visual Overhaul ready (preset: ");
    const VisualPreset cur_p = detect_preset(g_rt.cfg);
    const int32_t user_idx = (cur_p == preset_custom) ? find_matching_user_preset(g_rt.user_presets, g_rt.cfg) : -1;
    str_append(msg, sizeof(msg), user_idx >= 0 ? g_rt.user_presets.presets[user_idx].name : preset_label(cur_p));
    if (g_rt.user_presets.count > 0u) {
        str_append(msg, sizeof(msg), ", ");
        str_append_uint(msg, sizeof(msg), g_rt.user_presets.count);
        str_append(msg, sizeof(msg), " custom presets");
    }
    if (g_rt.ext_packs.count > 0u) {
        str_append(msg, sizeof(msg), ", ");
        str_append_uint(msg, sizeof(msg), g_rt.ext_packs.count);
        str_append(msg, sizeof(msg), " external packs");
    }
    if (g_rt.env_forced)
        str_append(msg, sizeof(msg), ", locked by DT_VISUAL_OVERHAUL");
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
        for (uint32_t i = 0; i < 4u; ++i) {
            if (atlas.samplers[i])
                g_sdl_release_sampler(atlas.device, atlas.samplers[i]);
        }
    }
    atlas.albedo_tex = nullptr;
    atlas.normal_tex = nullptr;
    if (release_aux) {
        atlas.bypass_tex = nullptr;
        atlas.baked_fallback_tex = nullptr;
    }
    for (uint32_t i = 0; i < 4u; ++i)
        atlas.samplers[i] = nullptr;
    atlas.loaded_real = 0u;
    atlas.is_bc7 = 0u;
    atlas.loaded_path[0] = '\0';
}

void sync_grass_fast_locked() {
    void* single = nullptr;
    uint32_t count = 0u;
    g_rt.gpu.passes.sync_grass_fast_state(single, count);
    __atomic_store_n(&g_grass_bound_pass_fast, single, __ATOMIC_RELEASE);
    __atomic_store_n(&g_grass_bound_count_fast, count, __ATOMIC_RELEASE);
}

void release_all_deferred_raw_meshes() {
    while (true) {
        DeferredRawMesh raw{};
        bool found = false;
        {
            SpinGuard guard(g_state_lock);
            for (uint32_t i = 0; i < kGeoMapCap; ++i) {
                if (g_rt.gpu.deferred_raw.entries[i].active) {
                    void* key = g_rt.gpu.deferred_raw.entries[i].handle;
                    g_rt.gpu.deferred_raw.remove(key, &raw);
                    if (g_rt.gpu.deferred_raw_bytes >= raw.total_bytes)
                        g_rt.gpu.deferred_raw_bytes -= raw.total_bytes;
                    else
                        g_rt.gpu.deferred_raw_bytes = 0u;
                    found = true;
                    break;
                }
            }
            if (!found)
                g_rt.gpu.deferred_raw_bytes = 0u;
        }
        if (!found)
            break;
        if (raw.verts_copy) win_free(raw.verts_copy);
        if (raw.indices_copy) win_free(raw.indices_copy);
    }
}

__attribute__((noinline))
void release_all_gpu_resources_for_device(void* target_device) {
    void* old_geo_vbs[kGeoMapCap]{};
    uint32_t old_geo_count = 0u;
    void* old_dummy = nullptr;
    void* old_dev = nullptr;
    GpuAtlasState old_atlas{};
    GtaoGpuState old_gtao{};
    bool clear_deferred = false;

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
            gpu.mesh_geo_keys.clear();
            clear_deferred = true;
            gpu.vs_shaders.clear();
            gpu.fs_atlas_shaders.clear();
            gpu.grass_vs_shaders.clear();
            gpu.grass_tuft_fs_shaders.clear();
            gpu.pipelines.clear();
            gpu.passes.clear();
            sync_grass_fast_locked();
            __atomic_store_n(&g_params_cache_reset, 1u, __ATOMIC_RELEASE);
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

    if (clear_deferred)
        release_all_deferred_raw_meshes();

    {
        SpinGuard bake_guard(g_bake_lock);
        g_geo_scratch.release(&win_free);
        g_geo_cache.clear(&win_free);
        g_geo_out_buf.release(&win_free);
    }
    discard_atlas_prefetch();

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

    void* samplers[4]{};
    bool samplers_ok = true;
    for (uint32_t i = 0; i < 4u; ++i) {
        SdlGpuSamplerCreateInfo smp{};
        smp.min_filter = kSdlFilterLinear;
        smp.mag_filter = kSdlFilterLinear;
        smp.mipmap_mode = kSdlMipLinear;
        smp.address_mode_u = kSdlAddrRepeat;
        smp.address_mode_v = kSdlAddrRepeat;
        smp.address_mode_w = kSdlAddrClamp;
        smp.max_anisotropy = kAnisoTiers[i];
        smp.max_lod = 1000.0f;
        smp.enable_anisotropy = 1u;
        samplers[i] = g_sdl_create_sampler(device, &smp);
        if (!samplers[i])
            samplers_ok = false;
    }

    auto cleanup_created = [&]() {
        if (albedo_tex) g_sdl_release_texture(device, albedo_tex);
        if (normal_tex) g_sdl_release_texture(device, normal_tex);
        for (uint32_t i = 0; i < 4u; ++i) {
            if (samplers[i])
                g_sdl_release_sampler(device, samplers[i]);
        }
    };

    if (!albedo_tex || !normal_tex || !samplers_ok) {
        cleanup_created();
        return false;
    }

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        cleanup_created();
        return false;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (!copy) {
        sdl_submit_raw(cmd);
        cleanup_created();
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

    atlas.device = device;
    atlas.albedo_tex = albedo_tex;
    atlas.normal_tex = normal_tex;
    for (uint32_t i = 0; i < 4u; ++i)
        atlas.samplers[i] = samplers[i];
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
        atlas.is_bc7 = 0u;
        atlas.loaded_path[0] = '\0';
        log_msg(DT_LOG_INFO, "materials.dtmat absent; bound 1x1x32 neutral PBR fallback");
    }
    return ok;
}

bool load_dtmat_file_to_gpu(void* device, const char* path, GpuAtlasState& atlas) {
    join_atlas_prefetch();

    DtMatHeader hdr{};
    uint32_t array_bytes = 0u;
    void* ram_payload = nullptr;

    if (__atomic_load_n(&g_atlas_prefetch.ready_ok, __ATOMIC_ACQUIRE) != 0u
        && g_atlas_prefetch.ram_buf != nullptr
        && str_eq(g_atlas_prefetch.path, path)) {
        hdr = g_atlas_prefetch.hdr;
        array_bytes = g_atlas_prefetch.array_bytes;
        ram_payload = g_atlas_prefetch.ram_buf;
        g_atlas_prefetch.ram_buf = nullptr;
        g_atlas_prefetch.ram_bytes = 0u;
        g_atlas_prefetch.ready_ok = 0u;
    } else {
        discard_atlas_prefetch();
        void* handle = win_open_read_utf8(path);
        if (handle == invalid_handle() || !handle)
            return false;
        if (!win_read_exact(handle, &hdr, sizeof(hdr)) || !validate_dtmat_header(hdr, array_bytes)) {
            CloseHandle(handle);
            log_msg(DT_LOG_ERROR, "Invalid materials.dtmat header; using neutral fallback");
            return false;
        }
        ram_payload = win_alloc(hdr.data_bytes);
        if (!ram_payload) {
            CloseHandle(handle);
            return false;
        }
        const bool read_ok = win_read_exact(handle, ram_payload, hdr.data_bytes);
        CloseHandle(handle);
        if (!read_ok) {
            win_free(ram_payload);
            return false;
        }
    }

    SdlGpuTransferBufferCreateInfo tb_info{0u, hdr.data_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        win_free(ram_payload);
        return false;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        win_free(ram_payload);
        return false;
    }
    memcpy(mapped, ram_payload, hdr.data_bytes);
    g_sdl_unmap_transfer(device, transfer);
    win_free(ram_payload);

    const bool ok = upload_atlas_textures(device, hdr, array_bytes, transfer, atlas);
    g_sdl_release_transfer(device, transfer);
    if (ok) {
        atlas.loaded_real = 1u;
        atlas.is_bc7 = is_dtmat_bc7(hdr.version) ? 1u : 0u;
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
        str_append(msg, sizeof(msg), atlas.is_bc7 ? " mips, BC7)" : " mips, RGBA8)");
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

    const bool has_atlas = (atlas.albedo_tex && atlas.normal_tex && atlas.samplers[0] && atlas.device == device);
    if (!allow_reload_existing && has_atlas)
        return;

    char desired_path[kMaxPathLen];
    const bool found_file = resolve_visual_atlas_path(g_rt.mod_dir, g_rt.game_dir, &g_rt.ext_packs,
                                                      desired_path, sizeof(desired_path),
                                                      win_file_exists, nullptr);
    if (has_atlas) {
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

    SdlGpuComputePipelineCreateInfo cinfo{};
    cinfo.code_size = vo_embedded::gtao_main_dxil_len;
    cinfo.code = vo_embedded::gtao_main_dxil;
    cinfo.entrypoint = "main";
    cinfo.format = kSdlShaderFmtDxil;
    cinfo.num_samplers = 3u;
    cinfo.num_readwrite_storage_textures = 2u;
    cinfo.num_uniform_buffers = 1u;
    cinfo.threadcount_x = 8u;
    cinfo.threadcount_y = 8u;
    cinfo.threadcount_z = 1u;
    gtao.gtao_pipe = g_sdl_create_compute_pipe(device, &cinfo);

    cinfo.code_size = vo_embedded::gtao_bilateral_dxil_len;
    cinfo.code = vo_embedded::gtao_bilateral_dxil;
    gtao.bilateral_pipe = g_sdl_create_compute_pipe(device, &cinfo);

    SdlGpuShaderCreateInfo vs_info{
        vo_embedded::fullscreen_vs_dxil_len, vo_embedded::fullscreen_vs_dxil,
        "main", kSdlShaderFmtDxil, kSdlShaderStageVertex, 0u, 0u, 0u, 0u, 0u
    };
    SdlGpuShaderCreateInfo ps_info{
        vo_embedded::heavy_post_apply_dxil_len, vo_embedded::heavy_post_apply_dxil,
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

void push_visual_params_to_cmd(void* cmd, bool force) {
    if (!cmd || !g_sdl_push_fragment_uniform)
        return;
    if (__atomic_exchange_n(&g_params_cache_reset, 0u, __ATOMIC_ACQ_REL) != 0u)
        g_rt.params_cache.reset();
    VisualParams vp{};
    uint32_t ver = 0u;
    if (!read_live_snapshot(vp, ver))
        return;
    if (!g_rt.params_cache.should_push(cmd, ver, force))
        return;
    g_sdl_push_fragment_uniform(cmd, 3u, &vp, sizeof(vp));
}

bool bake_or_upload_geo_for_vb(void* device, void* vb_handle,
                               const uint8_t* verts_ptr, uint32_t vert_count,
                               const uint32_t* indices_ptr, uint32_t idx_count) {
    if (!device || !vb_handle || !verts_ptr || !indices_ptr || vert_count == 0u || idx_count < 3u)
        return false;
    ensure_geo_dummy_vb(device);

    const uint32_t geo_bytes = vert_count * kGeoStrideBytes;
    const uint64_t vb_hash = geo_content_hash64(
        verts_ptr, static_cast<size_t>(vert_count) * kVertexStrideBytes);
    const uint64_t ib_hash = geo_content_hash64(indices_ptr, static_cast<size_t>(idx_count) * 4u);

    void* geo_vb = nullptr;
    {
        SpinGuard bake_guard(g_bake_lock);
        if (const GeoVert8* cached = g_geo_cache.lookup(vb_hash, ib_hash, vert_count, idx_count)) {
            geo_vb = upload_vertex_buffer_bytes(device, cached, geo_bytes);
        } else if (g_geo_out_buf.ensure(geo_bytes, false, true, &win_alloc, &win_free)) {
            auto* geo_cpu = static_cast<GeoVert8*>(g_geo_out_buf.ptr);
            const bool baked = bake_mesh_geometry(
                verts_ptr, vert_count, indices_ptr, idx_count,
                geo_cpu, &win_alloc, &win_free, &g_geo_scratch);
            if (baked) {
                g_geo_cache.insert_copy(vb_hash, ib_hash, vert_count, idx_count,
                                        geo_cpu, geo_bytes, &win_alloc, &win_free);
                geo_vb = upload_vertex_buffer_bytes(device, geo_cpu, geo_bytes);
            }
        }
    }
    if (!geo_vb)
        return false;

    MeshGeoBinding prev{};
    bool had_prev = false;
    bool stored = false;
    DeferredRawMesh stale_raw{};
    bool had_stale_raw = false;
    {
        SpinGuard guard(g_state_lock);
        stored = g_rt.gpu.mesh_geo.insert(vb_handle, {geo_vb, vert_count}, &prev, &had_prev);
        if (stored) {
            g_rt.gpu.mesh_geo_keys.insert(vb_handle, {vb_hash, ib_hash, vert_count, idx_count});
            if (g_rt.gpu.deferred_raw.remove(vb_handle, &stale_raw)) {
                had_stale_raw = true;
                if (g_rt.gpu.deferred_raw_bytes >= stale_raw.total_bytes)
                    g_rt.gpu.deferred_raw_bytes -= stale_raw.total_bytes;
                else
                    g_rt.gpu.deferred_raw_bytes = 0u;
            }
        }
    }
    if (had_stale_raw) {
        if (stale_raw.verts_copy) win_free(stale_raw.verts_copy);
        if (stale_raw.indices_copy) win_free(stale_raw.indices_copy);
    }
    if (!stored) {
        g_orig_release_buffer(device, geo_vb);
        if (!g_rt.logged_geo_overflow) {
            g_rt.logged_geo_overflow = 1u;
            log_msg(DT_LOG_WARN, "GeoVert8 companion map full (128 meshes); using dummy fallback for excess");
        }
        return false;
    }
    if (had_prev && prev.geo_vb && prev.geo_vb != geo_vb)
        g_orig_release_buffer(device, prev.geo_vb);

    g_rt.bake_count++;
    if (!g_rt.logged_first_bake) {
        g_rt.logged_first_bake = 1u;
        char msg[160];
        str_copy(msg, sizeof(msg), "On-the-fly CPU geometry bake active (first mesh: ");
        str_append_uint(msg, sizeof(msg), vert_count);
        str_append(msg, sizeof(msg), " verts, ");
        str_append_uint(msg, sizeof(msg), idx_count / 3u);
        str_append(msg, sizeof(msg), " tris)");
        log_msg(DT_LOG_INFO, msg);
    }
    return true;
}

void stash_deferred_raw_mesh(void* vb_handle, const uint8_t* verts_ptr, uint32_t vert_count,
                             const uint32_t* indices_ptr, uint32_t idx_count) {
    if (!vb_handle || !verts_ptr || !indices_ptr || vert_count == 0u || idx_count < 3u)
        return;
    const size_t vb_bytes = static_cast<size_t>(vert_count) * kVertexStrideBytes;
    const size_t ib_bytes = static_cast<size_t>(idx_count) * 4u;
    const size_t total = vb_bytes + ib_bytes;
    if (total == 0u || total > kMaxDeferredRawBytes)
        return;

    size_t cur_bytes = 0u;
    size_t prev_bytes = 0u;
    {
        SpinGuard guard(g_state_lock);
        cur_bytes = g_rt.gpu.deferred_raw_bytes;
        DeferredRawMesh existing{};
        if (g_rt.gpu.deferred_raw.lookup(vb_handle, existing))
            prev_bytes = existing.total_bytes;
    }
    const size_t adj_cur = (prev_bytes <= cur_bytes) ? (cur_bytes - prev_bytes) : 0u;
    if (adj_cur + total > kMaxDeferredRawBytes)
        return;

    auto* verts_copy = static_cast<uint8_t*>(win_alloc(vb_bytes));
    auto* indices_copy = static_cast<uint32_t*>(win_alloc(ib_bytes));
    if (!verts_copy || !indices_copy) {
        if (verts_copy) win_free(verts_copy);
        if (indices_copy) win_free(indices_copy);
        return;
    }
    memcpy(verts_copy, verts_ptr, vb_bytes);
    memcpy(indices_copy, indices_ptr, ib_bytes);

    const uint32_t total_u32 = static_cast<uint32_t>(total);
    DeferredRawMesh prev{};
    bool had_prev = false;
    bool stored = false;
    {
        SpinGuard guard(g_state_lock);
        DeferredRawMesh existing{};
        const size_t old_b = g_rt.gpu.deferred_raw.lookup(vb_handle, existing) ? existing.total_bytes : 0u;
        const size_t base_b = (old_b <= g_rt.gpu.deferred_raw_bytes) ? (g_rt.gpu.deferred_raw_bytes - old_b) : 0u;
        if (base_b + total <= kMaxDeferredRawBytes) {
            stored = g_rt.gpu.deferred_raw.insert(
                vb_handle, {verts_copy, indices_copy, vert_count, idx_count, total_u32}, &prev, &had_prev);
            if (stored) {
                g_rt.gpu.deferred_raw_bytes = static_cast<uint32_t>(base_b + total);
                g_rt.gpu.mesh_geo_keys.remove(vb_handle);
            }
        }
    }
    if (!stored) {
        win_free(verts_copy);
        win_free(indices_copy);
        return;
    }
    if (had_prev) {
        if (prev.verts_copy) win_free(prev.verts_copy);
        if (prev.indices_copy) win_free(prev.indices_copy);
    }
}

__attribute__((noinline))
void materialize_deferred_geo_meshes(void* device) {
    if (!device)
        return;
    ensure_geo_dummy_vb(device);

    uint32_t restored = 0u;
    uint32_t baked_now = 0u;

    // 1. Fast-path: re-upload previously baked meshes from CPU g_geo_cache if GPU VBs were unloaded.
    for (uint32_t i = 0; i < kGeoMapCap; ++i) {
        void* vb_handle = nullptr;
        MeshGeoKey key{};
        {
            SpinGuard guard(g_state_lock);
            const auto& e = g_rt.gpu.mesh_geo_keys.entries[i];
            if (e.active) {
                MeshGeoBinding existing{};
                if (!g_rt.gpu.mesh_geo.lookup(e.handle, existing)) {
                    vb_handle = e.handle;
                    key = e.value;
                }
            }
        }
        if (!vb_handle || key.vert_count == 0u)
            continue;

        void* geo_vb = nullptr;
        {
            SpinGuard bake_guard(g_bake_lock);
            if (const GeoVert8* cached = g_geo_cache.lookup(key.vb_hash, key.ib_hash, key.vert_count, key.idx_count))
                geo_vb = upload_vertex_buffer_bytes(device, cached, key.vert_count * kGeoStrideBytes);
        }
        if (!geo_vb)
            continue;

        bool keep = false;
        {
            SpinGuard guard(g_state_lock);
            MeshGeoKey check_key{};
            MeshGeoBinding existing{};
            if (g_rt.gpu.mesh_geo_keys.lookup(vb_handle, check_key)
                && !g_rt.gpu.mesh_geo.lookup(vb_handle, existing)) {
                keep = g_rt.gpu.mesh_geo.insert(vb_handle, {geo_vb, key.vert_count});
            }
        }
        if (keep)
            ++restored;
        else
            g_orig_release_buffer(device, geo_vb);
    }

    // 2. Bake & upload raw vehicle meshes that were loaded while in Clean/Procedural/Stock mode.
    while (true) {
        void* vb_handle = nullptr;
        DeferredRawMesh raw{};
        {
            SpinGuard guard(g_state_lock);
            for (uint32_t i = 0; i < kGeoMapCap; ++i) {
                if (g_rt.gpu.deferred_raw.entries[i].active) {
                    vb_handle = g_rt.gpu.deferred_raw.entries[i].handle;
                    g_rt.gpu.deferred_raw.remove(vb_handle, &raw);
                    if (g_rt.gpu.deferred_raw_bytes >= raw.total_bytes)
                        g_rt.gpu.deferred_raw_bytes -= raw.total_bytes;
                    else
                        g_rt.gpu.deferred_raw_bytes = 0u;
                    break;
                }
            }
            if (!vb_handle)
                g_rt.gpu.deferred_raw_bytes = 0u;
        }
        if (!vb_handle)
            break;
        if (bake_or_upload_geo_for_vb(device, vb_handle,
                                      static_cast<const uint8_t*>(raw.verts_copy), raw.vert_count,
                                      static_cast<const uint32_t*>(raw.indices_copy), raw.idx_count)) {
            ++baked_now;
        }
        if (raw.verts_copy) win_free(raw.verts_copy);
        if (raw.indices_copy) win_free(raw.indices_copy);
    }

    if (restored > 0u || baked_now > 0u) {
        char msg[160];
        str_copy(msg, sizeof(msg), "Materialized GeoVert8 GPU buffers (");
        str_append_uint(msg, sizeof(msg), baked_now);
        str_append(msg, sizeof(msg), " baked, ");
        str_append_uint(msg, sizeof(msg), restored);
        str_append(msg, sizeof(msg), " restored from cache)");
        log_msg(DT_LOG_INFO, msg);
    }
}

__attribute__((noinline))
void release_geo_vbs_for_non_heavy(void* device) {
    if (!device)
        return;
    uint32_t released = 0u;
    while (true) {
        void* geo_vb = nullptr;
        {
            SpinGuard guard(g_state_lock);
            for (uint32_t i = 0; i < kGeoMapCap; ++i) {
                if (g_rt.gpu.mesh_geo.entries[i].active) {
                    MeshGeoBinding removed{};
                    void* key = g_rt.gpu.mesh_geo.entries[i].handle;
                    g_rt.gpu.mesh_geo.remove(key, &removed);
                    geo_vb = removed.geo_vb;
                    break;
                }
            }
        }
        if (!geo_vb)
            break;
        g_orig_release_buffer(device, geo_vb);
        ++released;
    }

    void* old_dummy = nullptr;
    {
        SpinGuard guard(g_state_lock);
        bool any_pipe_needs_dummy = false;
        for (uint32_t i = 0; i < kPipelineMapCap; ++i) {
            if (g_rt.gpu.pipelines.entries[i].active) {
                const auto& p = g_rt.gpu.pipelines.entries[i].value;
                if (p.geo_slot != 0u || p.dummy_vopt_slot != 0u) {
                    any_pipe_needs_dummy = true;
                    break;
                }
            }
        }
        if (!any_pipe_needs_dummy && g_rt.gpu.dummy_vb != nullptr) {
            old_dummy = g_rt.gpu.dummy_vb;
            g_rt.gpu.dummy_vb = nullptr;
        }
    }
    if (old_dummy)
        g_orig_release_buffer(device, old_dummy);

    if (released > 0u) {
        char msg[128];
        str_copy(msg, sizeof(msg), "Released ");
        str_append_uint(msg, sizeof(msg), released);
        str_append(msg, sizeof(msg), " GeoVert8 companion VBs (0 MiB VRAM)");
        log_msg(DT_LOG_INFO, msg);
    }
}

uint64_t switch_clock() {
    if (!g_switch_trace.active) return 0u;
    int64_t now = 0;
    return QueryPerformanceCounter(&now) && now > 0 ? static_cast<uint64_t>(now) : 0u;
}

void mark_switch_phase(SwitchPhase phase, bool performed = true) {
    if (g_switch_trace.active) g_switch_trace.mark(phase, switch_clock(), performed);
}

void emit_switch_result() {
    SwitchResources resources{};
    {
        SpinGuard guard(g_state_lock);
        resources.shader_overrides = g_switch_trace.needs_reload ? g_rt.override_hits : 0u;
        resources.atlas_present = g_rt.gpu.atlas.albedo_tex && g_rt.gpu.atlas.normal_tex ? 1u : 0u;
        resources.atlas_real = g_rt.gpu.atlas.loaded_real;
        for (const auto& entry : g_rt.gpu.mesh_geo.entries) {
            if (entry.active && entry.value.geo_vb) ++resources.geo_buffers;
        }
        resources.deferred_bytes = g_rt.gpu.deferred_raw_bytes;
        const auto& gtao = g_rt.gpu.gtao;
        resources.gtao_targets = (gtao.scene_copy_tex ? 1u : 0u) + (gtao.ao_a_tex ? 1u : 0u)
            + (gtao.ao_b_tex ? 1u : 0u) + (gtao.bounce_a_tex ? 1u : 0u) + (gtao.bounce_b_tex ? 1u : 0u);
        resources.live_quality = __atomic_load_n(&g_live_quality, __ATOMIC_ACQUIRE);
    }
    format_switch_result(g_switch_log, g_switch_trace, resources);
    log_msg(DT_LOG_INFO, g_switch_log);
}

void perform_safe_frame_boundary_reload() {
    void* renderer = g_vo_renderer;
    if (!renderer || !g_reload_scene_shaders)
        return;

    VisualConfig cfg{};
    bool ext_atlas = false;
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
        ext_atlas = has_active_external_atlas(g_rt.ext_packs);
    }
    const bool need_atlas = any_atlas_category_active(cfg, ext_atlas);
    const bool need_geo = is_geo_bake_active(cfg);

    void* device = g_rt.gpu.device;
    if (!device)
        device = g_rt.gpu.atlas.device;
    if (!device) {
        auto** gpu_ctx = *reinterpret_cast<void***>(
            static_cast<unsigned char*>(renderer) + 0xB28u + g_renderer_tail_delta);
        if (gpu_ctx)
            device = *gpu_ctx;
    }

    mark_switch_phase(SwitchPhase::queued);
    if (device) g_sdl_wait_gpu(device);
    mark_switch_phase(SwitchPhase::gpu_wait, device != nullptr);
    if (device && need_atlas) ensure_gpu_atlas_loaded(device, true);
    mark_switch_phase(SwitchPhase::atlas, device && need_atlas);
    if (device && need_geo) materialize_deferred_geo_meshes(device);
    mark_switch_phase(SwitchPhase::geometry, device && need_geo);

    g_rt.override_hits = 0u;
    const bool ok = g_reload_scene_shaders(renderer) != 0u;
    mark_switch_phase(SwitchPhase::shaders);
    g_rt.pending_reload = 0u;

    // True dynamic GPU VRAM unloading: only release atlas / GeoVert8 GPU buffers after reload succeeded.
    if (!need_atlas && ok) {
        bool released = false;
        {
            SpinGuard init_guard(g_init_lock);
            SpinGuard state_guard(g_state_lock);
            if (g_rt.gpu.atlas.albedo_tex != nullptr || g_rt.gpu.atlas.normal_tex != nullptr) {
                release_atlas_gpu(g_rt.gpu.atlas, false);
                released = true;
            }
        }
        discard_atlas_prefetch();
        if (released)
            log_msg(DT_LOG_INFO, "Released GPU material atlas (0 MiB VRAM)");
    }
    if (!need_geo && ok && device)
        release_geo_vbs_for_non_heavy(device);
    mark_switch_phase(SwitchPhase::cleanup);
    if (g_switch_trace.active) {
        g_switch_trace.reloaded(ok, switch_clock());
        if (!ok) emit_switch_result();
    }

    if (ok) {
        char msg[160];
        str_copy(msg, sizeof(msg), "Hot-reloaded Visual Overhaul shaders (");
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
    bool geo_active = false;
    {
        SpinGuard guard(g_state_lock);
        geo_active = is_geo_bake_active(g_rt.cfg);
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

    const uint32_t idx_count = static_cast<uint32_t>(byte_size / 4u);
    if (!geo_active) {
        // Defer CPU bake & GPU upload until Heavy PBR is enabled, keeping Clean/Procedural/Off at 0 bake cost & 0 VRAM.
        stash_deferred_raw_mesh(stashed.vb_handle, stashed.verts_ptr, stashed.vert_count,
                                static_cast<const uint32_t*>(src_ptr), idx_count);
        return;
    }

    void* device = *static_cast<void* const*>(gpu_ctx);
    if (!device)
        return;
    bake_or_upload_geo_for_vb(device, stashed.vb_handle, stashed.verts_ptr, stashed.vert_count,
                              static_cast<const uint32_t*>(src_ptr), idx_count);
}

template <size_t Site>
void WIN_ABI read_shader_hook(void* out_bytes, const StockStdString* stock_path) {
    ensure_initialized();
    if (stock_path && stock_path->data && stock_path->length > 0) {
        // Track pending grass_vs / grass_tuft_fs tags for ALL lanes (including Stock!) so
        // Grass Hidden (+FPS) works immediately without requiring any shader reload.
        char stem[kMaxNameLen];
        if (extract_shader_stem(stock_path->data, stem, sizeof(stem))) {
            bool upd_vs = false, upd_fs = false;
            uint8_t val_vs = 0u, val_fs = 0u;
            classify_pending_grass_stem(stem, upd_vs, val_vs, upd_fs, val_fs);
            if (upd_vs)
                __atomic_store_n(&g_pending_grass_vs, val_vs, __ATOMIC_RELEASE);
            if (upd_fs)
                __atomic_store_n(&g_pending_grass_tuft_fs, val_fs, __ATOMIC_RELEASE);
        }

        VisualConfig cfg{};
        ExternalPackEntry active_pack{};
        bool has_active_pack = false;
        {
            SpinGuard guard(g_state_lock);
            cfg = g_rt.cfg;
            if (const ExternalPackEntry* ap = get_active_external_pack(g_rt.ext_packs)) {
                active_pack = *ap;
                has_active_pack = true;
            }
        }
        char override_path[kMaxPathLen];
        if (resolve_visual_shader_override_for_pack(
                cfg, g_rt.mod_dir, g_rt.game_dir, has_active_pack ? &active_pack : nullptr,
                stock_path->data, override_path, sizeof(override_path),
                win_file_exists, nullptr)) {
            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            g_rt.override_hits++;
            if (!g_rt.logged_first_override) {
                g_rt.logged_first_override = 1u;
                char msg[256];
                str_copy(msg, sizeof(msg), "Visual Overhaul shader override active (first hit: ");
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
            const uint8_t is_grass_vs = __atomic_exchange_n(&g_pending_grass_vs, 0u, __ATOMIC_ACQ_REL);
            bool geo_active = false;
            bool clean_active = false;
            bool has_ext_pack = false;
            {
                SpinGuard guard(g_state_lock);
                geo_active = is_geo_bake_active(g_rt.cfg);
                clean_active = (g_rt.cfg.master_enable != 0u && g_rt.cfg.vehicles == veh_clean);
                has_ext_pack = (g_rt.cfg.master_enable != 0u && get_active_external_pack(g_rt.ext_packs) != nullptr);
            }
            VsGeoLayout layout{};
            bool has_vs_layout = false;
            if (geo_active || has_ext_pack)
                has_vs_layout = detect_vs_geo_layout(info->code, info->code_size, layout);
            if (!has_vs_layout && (geo_active || clean_active || has_ext_pack))
                has_vs_layout = detect_vs_vopt_only_layout(info->code, info->code_size, layout);
            if (has_vs_layout && layout.geo_slot != 0u)
                ensure_geo_dummy_vb(device);

            void* shader = g_orig_create_shader(device, info);
            if (shader && (has_vs_layout || is_grass_vs != 0u)) {
                SpinGuard guard(g_state_lock);
                if (!g_rt.gpu.device)
                    g_rt.gpu.device = device;
                if (has_vs_layout)
                    g_rt.gpu.vs_shaders.insert(shader, layout);
                if (is_grass_vs != 0u)
                    g_rt.gpu.grass_vs_shaders.insert(shader, 1u);
            }
            return shader;
        } else if (info->stage == kSdlShaderStageFragment) {
            const uint8_t is_grass_tuft_fs = __atomic_exchange_n(&g_pending_grass_tuft_fs, 0u, __ATOMIC_ACQ_REL);
            Psv0Resources psv{};
            SdlGpuShaderCreateInfo mod_info = *info;
            bool modified = false;
            uint32_t extra_samplers = 0u;
            if (parse_dxil_psv0_resources(info->code, info->code_size, psv)) {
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
            }
            void* shader = g_orig_create_shader(device, modified ? &mod_info : info);
            if (shader && (extra_samplers != 0u || is_grass_tuft_fs != 0u)) {
                SpinGuard guard(g_state_lock);
                if (!g_rt.gpu.device)
                    g_rt.gpu.device = device;
                if (extra_samplers != 0u)
                    g_rt.gpu.fs_atlas_shaders.insert(shader, pack_sampler_binding(info->num_samplers, extra_samplers));
                if (is_grass_tuft_fs != 0u)
                    g_rt.gpu.grass_tuft_fs_shaders.insert(shader, 1u);
            }
            return shader;
        }
    }
    return g_orig_create_shader(device, info);
}

void WIN_ABI release_shader_hook(void* device, void* shader) {
    if (shader) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.vs_shaders.remove(shader);
        g_rt.gpu.fs_atlas_shaders.remove(shader);
        g_rt.gpu.grass_vs_shaders.remove(shader);
        g_rt.gpu.grass_tuft_fs_shaders.remove(shader);
    }
    g_orig_release_shader(device, shader);
}

void* WIN_ABI create_pipeline_hook(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    VsGeoLayout vs_layout{};
    bool has_vs = false;
    uint32_t atlas_packed = 0u;
    bool has_atlas = false;
    uint8_t vs_is_grass = 0u;
    uint8_t fs_is_grass_tuft = 0u;

    if (info) {
        SpinGuard guard(g_state_lock);
        if (info->vertex_shader) {
            has_vs = g_rt.gpu.vs_shaders.lookup(info->vertex_shader, vs_layout);
            g_rt.gpu.grass_vs_shaders.lookup(info->vertex_shader, vs_is_grass);
        }
        if (info->fragment_shader) {
            has_atlas = g_rt.gpu.fs_atlas_shaders.lookup(info->fragment_shader, atlas_packed);
            g_rt.gpu.grass_tuft_fs_shaders.lookup(info->fragment_shader, fs_is_grass_tuft);
        }
    }
    const uint8_t is_grass_pipeline = (vs_is_grass != 0u || fs_is_grass_tuft != 0u) ? 1u : 0u;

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
        bool src_has_vopt = false;
        if (vs_layout.vopt_slot != 0u && info->vertex_input_state.vertex_buffer_descriptions) {
            for (uint32_t i = 0; i < info->vertex_input_state.num_vertex_buffers; ++i) {
                if (info->vertex_input_state.vertex_buffer_descriptions[i].slot == vs_layout.vopt_slot) {
                    src_has_vopt = true;
                    break;
                }
            }
        }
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
            if (standalone_vopt && !src_has_vopt)
                dummy_vopt_slot = vs_layout.vopt_slot;
            if (geo_slot != 0u || dummy_vopt_slot != 0u)
                ensure_geo_dummy_vb(device);
        }
        pipeline = g_orig_create_pipeline(device, create_ptr);

        if (!pipeline && !standalone_vopt && !src_has_vopt && vs_layout.vopt_slot != 0u) {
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
                if (pipeline) {
                    dummy_vopt_slot = vs_layout.vopt_slot;
                    ensure_geo_dummy_vb(device);
                }
            }
        }
    } else {
        pipeline = g_orig_create_pipeline(device, create_ptr);
    }

    if (pipeline && (geo_slot != 0u || dummy_vopt_slot != 0u || has_atlas || is_grass_pipeline != 0u)) {
        PipelineTrackInfo track{geo_slot, dummy_vopt_slot, atlas_packed,
                                static_cast<uint8_t>(has_atlas ? 1u : 0u),
                                is_grass_pipeline, {0u, 0u}};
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
        push_visual_params_to_cmd(cmd, false);
    void* pass = g_orig_begin_render_pass(cmd, color_targets, num_color, depth_target);
    if (pass) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.passes.on_begin_render_pass(pass);
        sync_grass_fast_locked();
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
        const bool now_grass = tracked && (info.is_grass_pipeline != 0u);
        dec = g_rt.gpu.passes.on_bind_pipeline(
            pass,
            tracked ? info.geo_slot : 0u,
            tracked ? info.dummy_vopt_slot : 0u,
            now_grass ? 1u : 0u,
            g_rt.gpu.mesh_geo,
            g_rt.gpu.dummy_vb);
        sync_grass_fast_locked();
        if (tracked && info.has_atlas != 0u) {
            const auto& atlas = g_rt.gpu.atlas;
            const uint32_t aniso_idx = __atomic_load_n(&g_live_aniso_idx, __ATOMIC_ACQUIRE) & 3u;
            void* chosen_smp = atlas.samplers[aniso_idx] ? atlas.samplers[aniso_idx] : atlas.samplers[0];
            if (atlas.albedo_tex && atlas.normal_tex && chosen_smp) {
                bind_atlas = true;
                atlas_packed = info.atlas_packed;
                master_on = (g_rt.cfg.master_enable != 0u);
                atlas_device = atlas.device;
                albedo_tex = atlas.albedo_tex;
                normal_tex = atlas.normal_tex;
                bypass_tex = atlas.bypass_tex;
                baked_fb_tex = atlas.baked_fallback_tex;
                atlas_smp = chosen_smp;
            }
        }
    }

    if (dec.restore_slot1) {
        SdlGpuBufferBinding b{dec.restore_slot1_buffer, dec.restore_slot1_offset};
        g_orig_bind_vertex_buffers(pass, 1u, &b, 1u);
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
    if (!pass || !bindings || num_bindings == 0u)
        return;
    const bool has_slot0 = (first_slot == 0u);
    const bool has_slot1 = (first_slot <= 1u && first_slot + num_bindings > 1u);
    if (!has_slot0 && !has_slot1)
        return;

    GeoBindDecision dec{};
    {
        SpinGuard guard(g_state_lock);
        if (has_slot1) {
            const auto& b1 = bindings[1u - first_slot];
            g_rt.gpu.passes.on_bind_slot1_vb(pass, b1.buffer, b1.offset);
        }
        if (has_slot0) {
            dec = g_rt.gpu.passes.on_bind_slot0_vb(
                pass, bindings[0].buffer, bindings[0].offset,
                g_rt.gpu.mesh_geo, g_rt.gpu.dummy_vb);
        }
        sync_grass_fast_locked();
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

inline bool should_skip_grass_draw(void* pass) {
    if (__builtin_expect(__atomic_load_n(&g_grass_hidden_live, __ATOMIC_RELAXED) == 0u, 1))
        return false;
    // Lock-free fast-path: eliminates per-draw SpinLock + PassBindTracker scan across all non-grass draws!
    const uint32_t active_n = __atomic_load_n(&g_grass_bound_count_fast, __ATOMIC_ACQUIRE);
    if (__builtin_expect(active_n == 0u, 1))
        return false;
    bool skip = false;
    if (active_n == 1u) {
        skip = (__atomic_load_n(&g_grass_bound_pass_fast, __ATOMIC_ACQUIRE) == pass);
    } else {
        SpinGuard guard(g_state_lock);
        skip = g_rt.gpu.passes.is_grass_bound(pass);
    }
    if (skip) {
        __atomic_add_fetch(&g_grass_draws_skipped, 1u, __ATOMIC_RELAXED);
        if (__atomic_exchange_n(&g_rt.logged_grass_hidden, 1u, __ATOMIC_ACQ_REL) == 0u)
            log_msg(DT_LOG_INFO, "Grass Disabled (Hidden / +FPS) active: skipping tracked grass draw calls");
    }
    return skip;
}

void WIN_ABI draw_primitives_hook(void* pass, uint32_t num_vertices, uint32_t num_instances,
                                  uint32_t first_vertex, uint32_t first_instance) {
    if (should_skip_grass_draw(pass))
        return;
    g_orig_draw_primitives(pass, num_vertices, num_instances, first_vertex, first_instance);
}

void WIN_ABI draw_indexed_primitives_hook(void* pass, uint32_t num_indices, uint32_t num_instances,
                                          uint32_t first_index, int32_t vertex_offset,
                                          uint32_t first_instance) {
    if (should_skip_grass_draw(pass))
        return;
    g_orig_draw_indexed_primitives(pass, num_indices, num_instances, first_index, vertex_offset, first_instance);
}

void WIN_ABI draw_primitives_indirect_hook(void* pass, void* buffer, uint32_t offset, uint32_t draw_count) {
    if (should_skip_grass_draw(pass))
        return;
    g_orig_draw_primitives_indirect(pass, buffer, offset, draw_count);
}

void WIN_ABI release_buffer_hook(void* device, void* buffer) {
    void* companion = nullptr;
    DeferredRawMesh removed_raw{};
    bool had_raw = false;
    if (buffer) {
        SpinGuard guard(g_state_lock);
        MeshGeoBinding removed{};
        if (g_rt.gpu.mesh_geo.remove(buffer, &removed))
            companion = removed.geo_vb;
        g_rt.gpu.mesh_geo_keys.remove(buffer);
        if (g_rt.gpu.deferred_raw.remove(buffer, &removed_raw)) {
            had_raw = true;
            if (g_rt.gpu.deferred_raw_bytes >= removed_raw.total_bytes)
                g_rt.gpu.deferred_raw_bytes -= removed_raw.total_bytes;
            else
                g_rt.gpu.deferred_raw_bytes = 0u;
        }
        g_rt.gpu.passes.on_release_buffer(buffer);
    }
    if (had_raw) {
        if (removed_raw.verts_copy) win_free(removed_raw.verts_copy);
        if (removed_raw.indices_copy) win_free(removed_raw.indices_copy);
    }
    g_orig_release_buffer(device, buffer);
    if (companion && device)
        g_orig_release_buffer(device, companion);
}

void WIN_ABI destroy_device_hook(void* device) {
    __atomic_store_n(&g_grass_bound_count_fast, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_grass_bound_pass_fast, nullptr, __ATOMIC_RELEASE);
    if (device)
        release_all_gpu_resources_for_device(device);
    g_orig_destroy_device(device);
}

void run_screen_space_gtao(void* renderer, void* cmd, const float* view_cb,
                           const VisualConfig& cfg, uint32_t live_quality,
                           GtaoMode mode, const PostApplyStrengths& strengths) {
    const auto* rbytes = static_cast<const unsigned char*>(renderer);
    const size_t rd = g_renderer_tail_delta;
    const auto* gpu_ctx = *reinterpret_cast<const unsigned char* const*>(rbytes + 0xB28u + rd);
    void* scene_tex = *reinterpret_cast<void* const*>(rbytes + 0xB38u + rd);
    void* nd_tex = *reinterpret_cast<void* const*>(rbytes + 0xB40u + rd);
    const uint32_t full_w = *reinterpret_cast<const uint32_t*>(rbytes + 0x140u);
    const uint32_t full_h = *reinterpret_cast<const uint32_t*>(rbytes + 0x144u);

    if (!gpu_ctx || !scene_tex || !nd_tex || full_w < 64u || full_h < 64u || full_w > 8192u || full_h > 8192u)
        return;
    if (((*reinterpret_cast<const uint32_t*>(gpu_ctx + 0x30u)) & kSdlShaderFmtDxil) == 0u)
        return;

    const auto* scene_info = static_cast<const SdlGpuTextureCreateInfo*>(scene_tex);
    const auto* nd_info = static_cast<const SdlGpuTextureCreateInfo*>(nd_tex);
    if (scene_info->width != full_w || scene_info->height != full_h
        || nd_info->width != full_w || nd_info->height != full_h) {
        return;
    }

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
            const float contact_max_z = resolve_contact_max_z(cfg, live_quality);
            const float contact_fade_start = contact_max_z * 0.625f;
            const float contact_fade_span = (contact_max_z - contact_fade_start) > 1.0f
                ? (contact_max_z - contact_fade_start) : 1.0f;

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
            cb.ao_params[0] = 1.30f;
            cb.ao_params[1] = 44.0f;
            cb.ao_params[2] = 0.45f;
            cb.ao_params[3] = static_cast<float>(gtao.frame_index & 63u);
            cb.contact_params[0] = contact_max_z;
            cb.contact_params[1] = contact_fade_start;
            cb.contact_params[2] = 1.0f / contact_fade_span;
            cb.contact_params[3] = 0.0f;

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
        // Use g_orig_draw_primitives directly (never pass through our grass draw-skip hook).
        g_orig_draw_primitives(rpass, 3u, 1u, 0u, 0u);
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
    g_vo_renderer = renderer;
    ensure_initialized();

    VisualConfig cfg{};
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
    }

    const uint32_t live_q = refresh_live_snapshot(cfg, renderer);
    const GtaoMode resolved_gtao = resolve_gtao_mode(cfg, live_q);
    const PostApplyStrengths strengths = build_post_apply_strengths(cfg, live_q);

    if (resolved_gtao != gtao_off && any_post_apply_strength_active(strengths)
        && renderer && cmd && view_cb) {
        run_screen_space_gtao(renderer, cmd, view_cb, cfg, live_q, resolved_gtao, strengths);
    } else if (g_rt.gpu.gtao.scene_copy_tex != nullptr && g_rt.gpu.gtao.device != nullptr) {
        release_gtao_targets(g_rt.gpu.gtao, g_rt.gpu.gtao.device);
        log_msg(DT_LOG_INFO, "Released GTAO render targets (0 MiB VRAM)");
    }

    push_visual_params_to_cmd(cmd, false);

    g_orig_scene_post(renderer, cmd, view_cb);
    g_rt.params_cache.reset();
    record_bench_frame();
    if (g_switch_trace.active && g_switch_trace.first_scene(switch_clock())) emit_switch_result();
}

template <size_t Site>
void WIN_ABI imgui_render_hook() {
    if (g_rt.pending_reload)
        perform_safe_frame_boundary_reload();
    g_orig_imgui_render[Site]();
}

// ---------- Compact Synchronized UI (Settings -> Graphics & MOD SETTINGS -> VISUAL OVERHAUL) ----------

void commit_config_change(const VisualConfig& next_cfg, int32_t next_ext_pack_idx) {
    char ext_id[kMaxNameLen]{};
    int64_t requested_at = 0;
    if (g_bench.enabled) QueryPerformanceCounter(&requested_at);
    VisualPreset previous_preset = preset_custom;
    bool changed = false;
    bool will_reload = false;
    {
        SpinGuard guard(g_state_lock);
        const int32_t prev_ext = g_rt.ext_packs.active_index;
        previous_preset = detect_preset(g_rt.cfg);
        changed = !configs_equal(g_rt.cfg, next_cfg)
            || g_rt.cfg.quality_scaling != next_cfg.quality_scaling || prev_ext != next_ext_pack_idx;
        const bool reload_needed = needs_shader_reload(g_rt.cfg, next_cfg, prev_ext, next_ext_pack_idx);
        g_rt.cfg = next_cfg;
        g_rt.ext_packs.active_index = next_ext_pack_idx;
        if (const ExternalPackEntry* ep = get_active_external_pack(g_rt.ext_packs))
            str_copy(ext_id, sizeof(ext_id), ep->id);
        g_rt.params_seq++;
        if (reload_needed)
            g_rt.pending_reload = 1u;
        will_reload = g_rt.pending_reload != 0u;
    }
    if (g_bench.enabled && changed && requested_at > 0) {
        if (g_switch_trace.active) {
            g_switch_trace.finish(SwitchOutcome::superseded, static_cast<uint64_t>(requested_at));
            emit_switch_result();
        }
        if (g_switch_trace.begin(true, static_cast<uint64_t>(requested_at), static_cast<uint64_t>(g_bench.freq),
                                 previous_preset, detect_preset(next_cfg), will_reload, next_ext_pack_idx >= 0)) {
            char msg[160];
            str_copy(msg, sizeof(msg), "VO_SWITCH_REQUEST id=");
            str_append_uint(msg, sizeof(msg), g_switch_trace.requests);
            str_append(msg, sizeof(msg), " from=");
            str_append_uint(msg, sizeof(msg), g_switch_trace.from_preset);
            str_append(msg, sizeof(msg), " to=");
            str_append_uint(msg, sizeof(msg), g_switch_trace.to_preset);
            str_append(msg, sizeof(msg), " reload=");
            str_append_uint(msg, sizeof(msg), will_reload ? 1u : 0u);
            str_append(msg, sizeof(msg), " renderer=");
            str_append_uint(msg, sizeof(msg), g_vo_renderer ? 1u : 0u);
            log_msg(DT_LOG_INFO, msg);
        }
    }
    refresh_live_snapshot(next_cfg, g_vo_renderer);
    g_rt.save_failed = save_visual_config_now(next_cfg, ext_id) ? 0u : 1u;
    if (g_switch_trace.active) g_switch_trace.config_saved(switch_clock());
}

void make_combo_id(char (&out)[64], const char* prefix, const char* key) {
    str_copy(out, sizeof(out), "##DtVO_");
    str_append(out, sizeof(out), prefix);
    str_append(out, sizeof(out), "_");
    str_append(out, sizeof(out), key);
}

void draw_preset_row(Point& origin, float width, float row_height, float preset_w,
                     const char* label, const char* id_prefix,
                     VisualConfig& cfg, int32_t& ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Preset");

    const VisualPreset cur_preset = detect_preset(cfg);
    const int32_t cur_user = (cur_preset == preset_custom)
        ? find_matching_user_preset(g_rt.user_presets, cfg)
        : -1;
    const char* preview = (cur_user >= 0) ? g_rt.user_presets.presets[cur_user].name : preset_label(cur_preset);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0, 0);
    g_ui_set_cursor({origin.x + width - preset_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(preset_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr VisualPreset kPresets[7] = {
                preset_full_heavy, preset_clean_1k, preset_target_look,
                preset_vehicles_ao, preset_procedural, preset_performance_no_grass,
                preset_off,
            };
            for (VisualPreset p : kPresets) {
                const bool sel = (cur_preset == p);
                if (g_ui_selectable(preset_label(p), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    apply_preset(next, p);
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
            bool any_custom_preset = false;
            for (uint32_t i = 0; i < g_rt.user_presets.count; ++i) {
                if (detect_preset(g_rt.user_presets.presets[i].cfg) == preset_custom) {
                    any_custom_preset = true;
                    break;
                }
            }
            if (any_custom_preset) {
                g_ui_selectable("-- Custom Presets --", false, kSelectableDisabled, {});
                for (uint32_t i = 0; i < g_rt.user_presets.count; ++i) {
                    const auto& up = g_rt.user_presets.presets[i];
                    if (detect_preset(up.cfg) != preset_custom)
                        continue;
                    char item_lbl[kMaxNameLen * 2u + 16u];
                    str_copy(item_lbl, sizeof(item_lbl), up.name);
                    str_append(item_lbl, sizeof(item_lbl), "##DtVO_UP_");
                    str_append(item_lbl, sizeof(item_lbl), up.id);
                    const bool sel = (cur_user == static_cast<int32_t>(i));
                    if (g_ui_selectable(item_lbl, sel, 0, {}) && !sel) {
                        VisualConfig next = up.cfg;
                        commit_config_change(next, ext_idx);
                        cfg = next;
                    }
                    if (sel) g_ui_default_focus();
                }
            }
            if (g_rt.save_failed)
                g_ui_selectable("Could not save dt_visual_overhaul.toml", false, kSelectableDisabled, {});
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_master_row(Point& origin, float width, float row_height, float combo_w,
                     const char* id_prefix, const char* on_lbl, const char* off_lbl,
                     VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Master");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Master Enable", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, cfg.master_enable ? on_lbl : off_lbl, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            const bool is_on = (cfg.master_enable != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                VisualConfig next = cfg;
                next.master_enable = 1u;
                if (next.vehicles == veh_stock && next.ground == ground_stock
                    && next.particles == part_stock && next.foliage == foliage_stock
                    && next.grass == grass_stock && next.gtao_mode == gtao_off
                    && next.outline_mode == outline_stock && ext_idx < 0) {
                    apply_preset(next, preset_full_heavy);
                }
                commit_config_change(next, ext_idx);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                VisualConfig next = cfg;
                next.master_enable = 0u;
                commit_config_change(next, ext_idx);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_vehicles_row(Point& origin, float width, float row_height, float combo_w,
                       const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Vehicles");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Vehicles", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, vehicle_mode_label(cfg.vehicles), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr VehicleMode kModes[3] = {veh_heavy, veh_clean, veh_stock};
            for (VehicleMode m : kModes) {
                const bool sel = (cfg.vehicles == m);
                if (g_ui_selectable(vehicle_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.vehicles = m;
                    if (m != veh_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_ground_row(Point& origin, float width, float row_height, float combo_w,
                     const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Ground");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Ground & Terrain", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, ground_mode_label(cfg.ground), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr GroundMode kModes[3] = {ground_pbr, ground_procedural, ground_stock};
            for (GroundMode m : kModes) {
                const bool sel = (cfg.ground == m);
                if (g_ui_selectable(ground_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.ground = m;
                    if (m != ground_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_particles_row(Point& origin, float width, float row_height, float combo_w,
                        const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Particles");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Particles & Soil", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, particle_mode_label(cfg.particles), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr ParticleMode kModes[3] = {part_pbr, part_procedural, part_stock};
            for (ParticleMode m : kModes) {
                const bool sel = (cfg.particles == m);
                if (g_ui_selectable(particle_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.particles = m;
                    if (m != part_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_foliage_row(Point& origin, float width, float row_height, float combo_w,
                      const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Foliage");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Foliage & Trees", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, foliage_mode_label(cfg.foliage), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr FoliageMode kModes[2] = {foliage_pbr, foliage_stock};
            for (FoliageMode m : kModes) {
                const bool sel = (cfg.foliage == m);
                if (g_ui_selectable(foliage_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.foliage = m;
                    if (m != foliage_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_grass_row(Point& origin, float width, float row_height, float combo_w,
                    const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Grass");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Grass", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, grass_mode_label(cfg.grass), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr GrassMode kModes[4] = {grass_v5_blades, grass_tileable, grass_stock, grass_hidden};
            for (GrassMode m : kModes) {
                const bool sel = (cfg.grass == m);
                if (g_ui_selectable(grass_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.grass = m;
                    if (m != grass_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_gtao_row(Point& origin, float width, float row_height, float combo_w,
                   const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "GTAO");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "GTAO & Contact", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, gtao_mode_label(cfg.gtao_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr GtaoMode kModes[5] = {gtao_auto, gtao_fast, gtao_high, gtao_ultra, gtao_off};
            for (GtaoMode m : kModes) {
                const bool sel = (cfg.gtao_mode == m);
                if (g_ui_selectable(gtao_mode_label(m), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.gtao_mode = m;
                    if (m != gtao_off) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_wear_row(Point& origin, float width, float row_height, float combo_w,
                   const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Wear");
    char preview[64];
    str_copy(preview, sizeof(preview), wear_mode_label(cfg.wear_mode));
    if (cfg.vehicles != veh_heavy)
        str_append(preview, sizeof(preview), " (Heavy only)");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Edge Wear", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            if (cfg.vehicles != veh_heavy)
                g_ui_selectable("Active when Vehicles = Heavy PBR + Wear", false, kSelectableDisabled, {});
            constexpr WearMode kWears[4] = {wear_off, wear_subtle, wear_standard, wear_heavy};
            for (WearMode w : kWears) {
                const bool sel = (cfg.wear_mode == w);
                if (g_ui_selectable(wear_mode_label(w), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.wear_mode = w;
                    if (w != wear_off) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_glass_row(Point& origin, float width, float row_height, float combo_w,
                    const char* id_prefix, const char* on_lbl, const char* off_lbl,
                    VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Glass");
    char preview[64];
    str_copy(preview, sizeof(preview), cfg.glass_enable ? on_lbl : off_lbl);
    if (cfg.vehicles != veh_heavy)
        str_append(preview, sizeof(preview), " (Heavy only)");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Glass Polish", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            if (cfg.vehicles != veh_heavy)
                g_ui_selectable("Active when Vehicles = Heavy PBR + Wear", false, kSelectableDisabled, {});
            const bool is_on = (cfg.glass_enable != 0u);
            if (g_ui_selectable(on_lbl, is_on, 0, {}) && !is_on) {
                VisualConfig next = cfg;
                next.glass_enable = 1u;
                next.master_enable = 1u;
                commit_config_change(next, ext_idx);
                cfg = next;
            }
            if (is_on) g_ui_default_focus();
            if (g_ui_selectable(off_lbl, !is_on, 0, {}) && is_on) {
                VisualConfig next = cfg;
                next.glass_enable = 0u;
                commit_config_change(next, ext_idx);
                cfg = next;
            }
            if (!is_on) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_outline_row(Point& origin, float width, float row_height, float combo_w,
                      const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "Outline");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Outline Polish", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, outline_mode_label(cfg.outline_mode), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr OutlineMode kOutlines[2] = {outline_editorial, outline_stock};
            for (OutlineMode o : kOutlines) {
                const bool sel = (cfg.outline_mode == o);
                if (g_ui_selectable(outline_mode_label(o), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.outline_mode = o;
                    if (o != outline_stock) next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_quality_scaling_row(Point& origin, float width, float row_height, float combo_w,
                              const char* id_prefix, VisualConfig& cfg, int32_t ext_idx, bool locked) {
    char cid[64];
    make_combo_id(cid, id_prefix, "QualityScale");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Quality Scaling", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, quality_scaling_label(cfg.quality_scaling), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            constexpr QualityScalingMode kScales[2] = {qs_auto, qs_ultra};
            for (QualityScalingMode s : kScales) {
                const bool sel = (cfg.quality_scaling == s);
                if (g_ui_selectable(quality_scaling_label(s), sel, 0, {}) && !sel) {
                    VisualConfig next = cfg;
                    next.quality_scaling = s;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_strength_row(Point& origin, float width, float row_height, float combo_w,
                       const char* label, const char* id_prefix, const char* id_key,
                       VisualConfig& cfg, float& field, int32_t ext_idx, bool locked) {
    char cid[64];
    char preview[32];
    make_combo_id(cid, id_prefix, id_key);
    format_strength_label(field, preview, sizeof(preview));

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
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
                    commit_config_change(cfg, ext_idx);
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_external_pack_row(Point& origin, float width, float row_height, float combo_w,
                            const char* id_prefix, VisualConfig& cfg, int32_t& ext_idx, bool locked) {
    if (g_rt.ext_packs.count == 0u)
        return;
    char cid[64];
    make_combo_id(cid, id_prefix, "ExtPack");
    const char* preview = (ext_idx >= 0 && static_cast<uint32_t>(ext_idx) < g_rt.ext_packs.count)
        ? g_rt.ext_packs.packs[ext_idx].name
        : "None (Built-in)";
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "External Pack", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_VISUAL_OVERHAUL", false, kSelectableDisabled, {});
        } else {
            const bool none_sel = (ext_idx < 0);
            if (g_ui_selectable("None (Built-in)", none_sel, 0, {}) && !none_sel) {
                ext_idx = -1;
                commit_config_change(cfg, ext_idx);
            }
            if (none_sel) g_ui_default_focus();
            for (uint32_t i = 0; i < g_rt.ext_packs.count; ++i) {
                const bool sel = (ext_idx == static_cast<int32_t>(i));
                if (g_ui_selectable(g_rt.ext_packs.packs[i].name, sel, 0, {}) && !sel) {
                    ext_idx = static_cast<int32_t>(i);
                    VisualConfig next = cfg;
                    next.master_enable = 1u;
                    commit_config_change(next, ext_idx);
                    cfg = next;
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

bool ui_funcs_ready() {
    return g_ui_cursor && g_ui_set_cursor && g_ui_available && g_ui_draw_label
        && g_ui_set_item_width && g_ui_begin_combo && g_ui_end_combo
        && g_ui_selectable && g_ui_default_focus && g_translate;
}

__attribute__((noinline))
void on_graphics_row(void*, float row_height, void*) {
    ensure_initialized();
    if (!ui_funcs_ready())
        return;

    VisualConfig cfg{};
    int32_t ext_idx = -1;
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
        ext_idx = g_rt.ext_packs.active_index;
    }

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_w = width * 0.47f;
    const float preset_w = width * 0.56f;
    const char* on_lbl = g_translate("On");
    const char* off_lbl = g_translate("Off");
    const bool locked = (g_rt.env_forced != 0u);

    // 5 compact rows in Settings -> Graphics (scale-safe, zero overflow)
    draw_preset_row(origin, width, row_height, preset_w, "Visual Overhaul", "Gfx", cfg, ext_idx, locked);
    draw_master_row(origin, width, row_height, combo_w, "Gfx", on_lbl, off_lbl, cfg, ext_idx, locked);
    draw_vehicles_row(origin, width, row_height, combo_w, "Gfx", cfg, ext_idx, locked);
    draw_grass_row(origin, width, row_height, combo_w, "Gfx", cfg, ext_idx, locked);
    draw_gtao_row(origin, width, row_height, combo_w, "Gfx", cfg, ext_idx, locked);
}

__attribute__((noinline))
void on_mod_settings_section(float row_height, void*) {
    ensure_initialized();
    if (!ui_funcs_ready())
        return;

    VisualConfig cfg{};
    int32_t ext_idx = -1;
    UiSection cur_sec = sec_overview;
    ResourceStatus status{};
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
        ext_idx = g_rt.ext_packs.active_index;
        cur_sec = g_rt.ui_section;
        status.master_enable = cfg.master_enable;
        status.atlas_loaded_real = g_rt.gpu.atlas.loaded_real ? 1u : 0u;
        status.atlas_is_bc7 = g_rt.gpu.atlas.is_bc7 ? 1u : 0u;
        status.atlas_fallback = (!g_rt.gpu.atlas.loaded_real && g_rt.gpu.atlas.albedo_tex != nullptr) ? 1u : 0u;
        const uint32_t live_q = __atomic_load_n(&g_live_quality, __ATOMIC_ACQUIRE);
        const PostApplyStrengths ps = build_post_apply_strengths(cfg, live_q);
        status.gtao_active = (resolve_gtao_mode(cfg, live_q) != gtao_off && any_post_apply_strength_active(ps)) ? 1u : 0u;
        status.grass_mode = cfg.grass;
    }

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_w = width * 0.47f;
    const float preset_w = width * 0.56f;
    const char* on_lbl = g_translate("On");
    const char* off_lbl = g_translate("Off");
    const bool locked = (g_rt.env_forced != 0u);

    // Header Row 1: Preset
    draw_preset_row(origin, width, row_height, preset_w, "Preset", "Ms", cfg, ext_idx, locked);

    // Header Row 2: Section selector (Overview / Vehicles & Materials / World & Grass / Lighting & Post)
    char cid[64];
    make_combo_id(cid, "Ms", "Section");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Section", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(cid, ui_section_label(cur_sec), kComboHeightRegular)) {
        constexpr UiSection kSections[4] = {
            sec_overview, sec_vehicles_materials, sec_world_grass, sec_lighting_post,
        };
        for (UiSection s : kSections) {
            const bool sel = (cur_sec == s);
            if (g_ui_selectable(ui_section_label(s), sel, 0, {}) && !sel) {
                cur_sec = s;
                SpinGuard guard(g_state_lock);
                g_rt.ui_section = s;
            }
            if (sel) g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Section rows (5-6 rows max -> total height <= 8 rows, zero overflow at 1280x800)
    switch (cur_sec) {
    case sec_vehicles_materials:
        draw_vehicles_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_wear_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_glass_row(origin, width, row_height, combo_w, "Ms", on_lbl, off_lbl, cfg, ext_idx, locked);
        draw_outline_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_strength_row(origin, width, row_height, combo_w, "Specular Strength", "Ms", "SpecStr",
                          cfg, cfg.spec_strength, ext_idx, locked);
        break;
    case sec_world_grass:
        draw_ground_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_particles_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_foliage_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_grass_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_quality_scaling_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        break;
    case sec_lighting_post:
        draw_gtao_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_strength_row(origin, width, row_height, combo_w, "GTAO Strength", "Ms", "AoStr",
                          cfg, cfg.ao_strength, ext_idx, locked);
        draw_strength_row(origin, width, row_height, combo_w, "Contact Shadows", "Ms", "ContactStr",
                          cfg, cfg.contact_strength, ext_idx, locked);
        draw_strength_row(origin, width, row_height, combo_w, "Color Bounce", "Ms", "BounceStr",
                          cfg, cfg.bounce_strength, ext_idx, locked);
        draw_quality_scaling_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        break;
    case sec_overview:
    default:
        draw_master_row(origin, width, row_height, combo_w, "Ms", on_lbl, off_lbl, cfg, ext_idx, locked);
        draw_vehicles_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_ground_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_grass_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_gtao_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        draw_external_pack_row(origin, width, row_height, combo_w, "Ms", cfg, ext_idx, locked);
        break;
    }

    // Compact read-only dynamic resource status line
    char status_line[160];
    format_resource_status_line(status, status_line, sizeof(status_line));
    g_ui_draw_label(0, {origin.x, origin.y + row_height * 0.18f}, status_line, 0.0f, 0);
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

    const VisualBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        tbl = &kBuild27700264;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        tbl = &kBuild27634278;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        tbl = &kBuild27601761;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        tbl = &kBuild27535554;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        tbl = &kBuild27489676;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        tbl = &kBuild27427751;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        tbl = &kBuild27397682;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        tbl = &kBuild27366926;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        tbl = &kBuild27314317;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27290801Sha)) {
        tbl = &kBuild27290801;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        tbl = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town executable for Visual Overhaul");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_log = api->log;
    if (DT_HOST_HAS_FIELD(api, read_mod_choice) && api->read_mod_choice)
        g_host_read_mod_choice = api->read_mod_choice;
    g_renderer_tail_delta = tbl->renderer_tail_delta;
    g_off_settings_graphics = tbl->off_settings_graphics;
    g_off_renderer_clods_reach = tbl->off_renderer_clods_reach;
    g_renderer_look_delta = tbl->renderer_look_delta;
    if (api->game_dir && api->game_dir[0] != '\0')
        str_copy(g_host_game_dir, sizeof(g_host_game_dir), api->game_dir);
    if (api->mod_dir && api->mod_dir[0] != '\0')
        str_copy(g_host_mod_dir, sizeof(g_host_mod_dir), api->mod_dir);

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;

    // Resolve unhooked game, SDL3 GPU, and UI entry points.
    g_get_settings = reinterpret_cast<DtGraphicsSettingsFn>(api->resolve_rva(tbl->get_settings_rva));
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

    // 2. Chained shader file override & grass-stem tracking hooks.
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

    // 4. Chainable SDL3 GPU shader/pipeline/pass/draw/buffer/device hooks.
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
    CHECK_OK(api->hook_sdl_thunk(0x135C550u + td, 0x1AE5448u + sd,
                                 reinterpret_cast<void*>(&draw_indexed_primitives_hook),
                                 reinterpret_cast<void**>(&g_orig_draw_indexed_primitives)), "draw_indexed_primitives");
    CHECK_OK(api->hook_sdl_thunk(0x135C570u + td, 0x1AE5458u + sd,
                                 reinterpret_cast<void*>(&draw_primitives_hook),
                                 reinterpret_cast<void**>(&g_orig_draw_primitives)), "draw_primitives");
    CHECK_OK(api->hook_sdl_thunk(0x135C580u + td, 0x1AE5460u + sd,
                                 reinterpret_cast<void*>(&draw_primitives_indirect_hook),
                                 reinterpret_cast<void**>(&g_orig_draw_primitives_indirect)), "draw_primitives_indirect");
    CHECK_OK(api->hook_sdl_thunk(0x135E8E0u + td, 0x1AE65B0u + sd,
                                 reinterpret_cast<void*>(&release_buffer_hook),
                                 reinterpret_cast<void**>(&g_orig_release_buffer)), "release_buffer");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd,
                                 reinterpret_cast<void*>(&destroy_device_hook),
                                 reinterpret_cast<void**>(&g_orig_destroy_device)), "destroy_device");

    // 5. Frame-boundary ImGui::Render hooks for safe shader hot-reload & dynamic VRAM unloading.
    constexpr ImGuiRenderFn kRenderHooks[4] = {
        imgui_render_hook<0>, imgui_render_hook<1>, imgui_render_hook<2>, imgui_render_hook<3>
    };
    for (size_t i = 0; i < 4; ++i) {
        CHECK_OK(api->hook_call(tbl->imgui_render_sites[i], tbl->imgui_render_target,
                                reinterpret_cast<void*>(kRenderHooks[i]),
                                reinterpret_cast<void**>(&g_orig_imgui_render[i])), "imgui_render");
    }

    // 6. Register synchronized compact UI, publish "dt.heavy_shaders" v1 service (for outlines.dll),
    //    and connect to "dt.vehicle_opt" v1/v2 in post-init.
    CHECK_OK(api->register_graphics_row(&on_graphics_row, nullptr), "graphics_row");
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section)
        api->register_mod_settings_section("VISUAL OVERHAUL", &on_mod_settings_section, nullptr);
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
    start_atlas_prefetch();
    api->log(DT_LOG_INFO, kTag, "Dirt Town Visual Overhaul plugin initialized");
    return DT_MOD_OK;
}
