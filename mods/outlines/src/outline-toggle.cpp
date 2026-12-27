/* Dirt Town Outline Toggle & Core Optimization — Standalone Runtime Plugin (outlines.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Defaults Outlines to Off (overridable via Settings -> Graphics, MOD SETTINGS -> OUTLINES,
 * settings.outlines.toml, or DT_OUTLINES=on|off) and optimizes both Off and On paths across
 * main scene and vehicle cab mirrors:
 *   - Path 0 (Bypass): Outlines off & no hover/aimDot -> 0 GPU passes + O(1) lit/outlined swap.
 *   - Path 1 (Off + Hover): In-place premultiplied-blend hover/aimDot PS reading only nd_tex.
 *   - Path 2 (On, No Hover): In-place premultiplied-blend world outline PS with squared-length
 *     filtering, early discard before invViewProj/exp2/nbFade, and zero lit_tex SRV fetches.
 *   - Path 3 (On + Hover): Combined fast-reject hover + world outline PS with early discard.
 *   - Diagnostic A/B switch: DT_OUTLINE_OPT=off restores stock shader execution.
 */

#include "dt_mod_api.h"
#include "outline_embedded_shaders.h"
#include "outline-toggle.h"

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

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

namespace {

struct Point {
    float x, y;
};

struct StockPath {
    const char* data;
    size_t length;
};

// Exact SDL3 3.2+ GPU ABI structs verified against /usr/include/SDL3/SDL_gpu.h
constexpr uint32_t kSdlShaderFmtDxil = 8u;
constexpr uint32_t kSdlShaderStageVertex = 0u;
constexpr uint32_t kSdlShaderStageFragment = 1u;
constexpr uint32_t kSdlTexFmtRgba16Float = 29u;
constexpr uint32_t kSdlLoadOpLoad = 0u;
constexpr uint32_t kSdlStoreOpStore = 0u;
constexpr uint32_t kSdlPrimTriangleList = 0u;
constexpr uint32_t kSdlBlendOpAdd = 1u;
constexpr uint32_t kSdlBlendFactorZero = 1u;
constexpr uint32_t kSdlBlendFactorOne = 2u;
constexpr uint32_t kSdlBlendFactorOneMinusSrcAlpha = 8u;
constexpr uint8_t kSdlColorMaskRgb = 0x7u;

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
    const void* vertex_buffer_descriptions;
    uint32_t num_vertex_buffers;
    const void* vertex_attributes;
    uint32_t num_vertex_attributes;
};
static_assert(sizeof(SdlGpuVertexInputState) == 32);

struct SdlGpuColorBlendState {
    uint32_t src_rgb;
    uint32_t dst_rgb;
    uint32_t rgb_op;
    uint32_t src_alpha;
    uint32_t dst_alpha;
    uint32_t alpha_op;
    uint8_t write_mask;
    bool enable_blend;
    bool enable_write_mask;
    uint8_t pad1;
    uint8_t pad2;
};
static_assert(sizeof(SdlGpuColorBlendState) == 32);

struct SdlGpuColorTargetDesc {
    uint32_t format;
    SdlGpuColorBlendState blend;
};
static_assert(sizeof(SdlGpuColorTargetDesc) == 36);

struct SdlGpuTargetInfo {
    const SdlGpuColorTargetDesc* color_target_descriptions;
    uint32_t num_color_targets;
    uint32_t depth_stencil_format;
    bool has_depth_stencil_target;
    uint8_t pad[3];
};
static_assert(sizeof(SdlGpuTargetInfo) == 24);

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

struct SdlGpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(SdlGpuTextureSamplerBinding) == 16);

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

// Builds 27267753, 27184849, and 27140130 consume only the first 7 args inside runFullscreenPass;
// Win64 x64 is caller-cleanup so a 7-arg hook safely matches all callers without touching arg 8.
using OutlinePassFn = void (WIN_ABI *)(void*, void*, void*, void*, const void*, uint32_t, void*);
using GpuTimerBeginFn = bool (WIN_ABI *)(void* cmd, uint32_t scope);
using GpuTimerEndFn = void (WIN_ABI *)(void* cmd);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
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

using SdlLoadFileFn = void* (WIN_ABI *)(const char*, size_t*);
using SdlSaveFileFn = bool (WIN_ABI *)(const char*, const void*, size_t);
using SdlRenamePathFn = bool (WIN_ABI *)(const char*, const char*);
using SdlFreeFn = void (WIN_ABI *)(void*);

using CreateShaderFn = void* (WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (WIN_ABI *)(void* device, void* shader);
using CreatePipelineFn = void* (WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using ReleasePipelineFn = void (WIN_ABI *)(void* device, void* pipeline);
using BeginRenderPassFn = void* (WIN_ABI *)(void* cmd, const SdlGpuColorTargetInfo* color_targets,
                                            uint32_t num_color, const void* depth_target);
using BindPipelineFn = void (WIN_ABI *)(void* pass, void* pipeline);
using BindFragSamplersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot,
                                            const SdlGpuTextureSamplerBinding* bindings, uint32_t count);
using PushFragUniformFn = void (WIN_ABI *)(void* cmd, uint32_t slot, const void* data, uint32_t len);
using DrawPrimitivesFn = void (WIN_ABI *)(void* pass, uint32_t num_verts, uint32_t num_inst,
                                          uint32_t first_vert, uint32_t first_inst);
using EndRenderPassFn = void (WIN_ABI *)(void* pass);
using DestroyDeviceFn = void (WIN_ABI *)(void* device);

constexpr char kTag[] = "outlines";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct OutlineBuildTable {
    uint32_t settings_dir;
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
    uint32_t slot_sdl_load_file;
    uint32_t slot_sdl_save_file;
    uint32_t slot_sdl_rename_path;
    uint32_t slot_sdl_free;
    uint32_t outline_call_site;
    uint32_t composite_call_site;
    uint32_t mirror_outline_call_site;
    uint32_t outline_call_target;
    uint32_t gpu_timer_begin;
    uint32_t gpu_timer_end;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t off_is_mirror_pass;
    uint32_t off_device_holder;
    uint32_t off_lit_tex;
    uint32_t off_nd_tex;
    uint32_t off_outlined_tex;
    uint32_t off_point_sampler;
};

constexpr OutlineBuildTable kBuild27366926 = {
    0x794E30u, 0x13418B0u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
    0x1C2B138u, 0x1C2C2D8u, 0x1C2B4B0u, 0x1C2BE40u,
    0xC47142u, 0xC47276u, 0xC47CABu, 0xC46DE0u,
    0x134F5A0u, 0x134F6B0u,
    0x615E0, 0x144E80u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27700264 = {
    0x7E56E0u, 0x12885E0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
    0x1B4C878u, 0x1B4DA18u, 0x1B4CBF0u, 0x1B4D580u,
    0xBF6A62u, 0xBF6B96u, 0xBF75F8u, 0xBF66A0u,
    0x12A31A0u, 0x12A32B0u,
    -0x51440, 0x665C0u,
    0xB80u, 0xB90u, 0xBA0u, 0xBA8u, 0xBB0u, 0xBF0u,
};

constexpr OutlineBuildTable kBuild27634278 = {
    0x7E7BE0u, 0x1369100u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
    0x1CB8E38u, 0x1CB9FD8u, 0x1CB91B0u, 0x1CB9B40u,
    0xC4FD42u, 0xC4FE76u, 0xC508A8u, 0xC4F9E0u,
    0x137B320u, 0x137B430u,
    0x893A0, 0x1D2B80u,
    0xB80u, 0xB90u, 0xBA0u, 0xBA8u, 0xBB0u, 0xBF0u,
};

constexpr OutlineBuildTable kBuild27601761 = {
    0x7E0120u, 0x13470C0u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
    0x1C93E18u, 0x1C94FB8u, 0x1C94190u, 0x1C94B20u,
    0xC4A102u, 0xC4A236u, 0xC4AC68u, 0xC49DA0u,
    0x13592E0u, 0x13593F0u,
    0x67360, 0x1ADB60u,
    0xB80u, 0xB90u, 0xBA0u, 0xBA8u, 0xBB0u, 0xBF0u,
};

constexpr OutlineBuildTable kBuild27535554 = {
    0x7FF580u, 0x13BE2D0u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
    0x1D1B258u, 0x1D1C3F8u, 0x1D1B5D0u, 0x1D1BF60u,
    0xCA42C2u, 0xCA43F6u, 0xCA4E28u, 0xCA3F60u,
    0x13CC220u, 0x13CC330u,
    0xD9FE0, 0x234FA0u,
    0xB80u, 0xB90u, 0xBA0u, 0xBA8u, 0xBB0u, 0xBF0u,
};

constexpr OutlineBuildTable kBuild27489676 = {
    0x7F6630u, 0x1419730u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
    0x1D1A238u, 0x1D1B3D8u, 0x1D1A5B0u, 0x1D1AF40u,
    0xCC95C2u, 0xCC96F6u, 0xCCA12Bu, 0xCC9260u,
    0x1427420u, 0x1427530u,
    0x139E60, 0x233F80u,
    0xB80u, 0xB90u, 0xBA0u, 0xBA8u, 0xBB0u, 0xBF0u,
};

constexpr OutlineBuildTable kBuild27427751 = {
    0x7EC4B0u, 0x1403AF0u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
    0x1D03238u, 0x1D043D8u, 0x1D035B0u, 0x1D03F40u,
    0xCBEF02u, 0xCBF036u, 0xCBFA6Bu, 0xCBEBA0u,
    0x14117E0u, 0x14118F0u,
    0x124220, 0x21CF80u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27397682 = {
    0x7DEC70u, 0x13E21F0u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
    0x1CE0178u, 0x1CE1318u, 0x1CE04F0u, 0x1CE0E80u,
    0xCAF5C2u, 0xCAF6F6u, 0xCB012Bu, 0xCAF260u,
    0x13EFEE0u, 0x13EFFF0u,
    0x102920, 0x1F9EC0u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27314317 = {
    0x7468F0u, 0x12DA670u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
    0x1BC1098u, 0x1BC2238u, 0x1BC1410u, 0x1BC1DA0u,
    0xBEB602u, 0xBEB736u, 0xBEC16Bu, 0xBEB2A0u,
    0x12E8360u, 0x12E8470u,
    -0x5C60, 0xDADE0u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27290801 = {
    0x72F7B0u, 0x12CBD70u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
    0x1BB10D8u, 0x1BB2278u, 0x1BB1450u, 0x1BB1DE0u,
    0xBD37C2u, 0xBD38F6u, 0xBD432Bu, 0xBD3460u,
    0x12D9A60u, 0x12D9B70u,
    -0x14560, 0xCAE20u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27267753 = {
    0x6F6870u, 0x128C830u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
    0x1B710D8u, 0x1B72278u, 0x1B71450u, 0x1B71DE0u,
    0xB99842u, 0xB99976u, 0xB9A3ABu, 0xB994E0u,
    0x129A4E0u, 0x129A5F0u,
    -0x53AE0, 0x8AE20u,
    0xB78u, 0xB88u, 0xB98u, 0xBA0u, 0xBA8u, 0xBE8u,
};

constexpr OutlineBuildTable kBuild27184849 = {
    0x647610u, 0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    0x1B5E398u, 0x1B5F538u, 0x1B5E710u, 0x1B5F0A0u,
    0xC11602u, 0xC11736u, 0xC1216Bu, 0xC112A0u,
    0x13586E0u, 0x13587F0u,
    0x73200, 0x780E0u,
    0xB60u, 0xB70u, 0xB80u, 0xB88u, 0xB90u, 0xBD0u,
};

constexpr OutlineBuildTable kBuild27140130 = {
    0x617550u, 0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    0x1AE62B8u, 0x1AE7458u, 0x1AE6630u, 0x1AE6FC0u,
    0xBCBD16u, 0xBCBE26u, 0xBCC84Fu, 0xBCB9C0u,
    0x12E56E0u, 0x12E57F0u,
    0, 0x0u,
    0xB20u, 0xB28u, 0xB38u, 0xB40u, 0xB48u, 0xB88u,
};

constexpr uint32_t kOffRenderWidth = 0x140u;
constexpr uint32_t kOffRenderHeight = 0x144u;
constexpr int kComboHeightRegular = 1 << 2;
constexpr int kSelectableDisabled = 1 << 3;
constexpr char kConfigFile[] = "/settings.outlines.toml";

struct OutlineGpuCache {
    void* device;
    void* fullscreen_vs;
    void* pipes[dt_outline::kOutlinePipeCount];
    uint8_t vs_attempted;
    uint8_t pipe_attempted[dt_outline::kOutlinePipeCount];
    uint8_t logged_ready;
};

dt_outline::OutlineState g_state{};
dt_outline::PostChainSwapGuard g_main_swap{};
OutlineGpuCache g_gpu{};
const OutlineBuildTable* g_build = nullptr;
void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
const void* (*g_host_query_service)(const char*, uint32_t, uint32_t*) = nullptr;
const DtHeavyShadersService* g_heavy_shaders_svc = nullptr;
uint8_t g_heavy_service_queried = 0u;

void* g_stock_outline_main = nullptr;
void* g_stock_composite_main = nullptr;
void* g_stock_outline_mirror = nullptr;
GpuTimerBeginFn g_gpu_timer_begin = nullptr;
GpuTimerEndFn g_gpu_timer_end = nullptr;
SettingsDirFn g_settings_dir = nullptr;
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

// Live pointers into dirttown.exe's SDL3 dynapi jump table (populated lazily by SDL).
void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_rename_path = nullptr;
void* const* g_slot_sdl_free = nullptr;

// Resolved SDL3 GPU thunks.
CreateShaderFn g_sdl_create_shader = nullptr;
ReleaseShaderFn g_sdl_release_shader = nullptr;
CreatePipelineFn g_sdl_create_pipeline = nullptr;
ReleasePipelineFn g_sdl_release_pipeline = nullptr;
BeginRenderPassFn g_sdl_begin_render_pass = nullptr;
BindPipelineFn g_sdl_bind_pipeline = nullptr;
BindFragSamplersFn g_sdl_bind_frag_samplers = nullptr;
PushFragUniformFn g_sdl_push_frag_uniform = nullptr;
DrawPrimitivesFn g_sdl_draw_primitives = nullptr;
EndRenderPassFn g_sdl_end_render_pass = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}

void log_msg(uint32_t level, const char* msg) {
    if (g_host_log && msg)
        g_host_log(level, kTag, msg);
}

void append_str(char* dst, size_t cap, size_t& pos, const char* src) {
    if (!src)
        return;
    while (*src && pos + 1 < cap)
        dst[pos++] = *src++;
    if (pos < cap)
        dst[pos] = '\0';
}

void append_u32(char* dst, size_t cap, size_t& pos, uint32_t val) {
    char rev[12];
    size_t n = 0;
    do {
        rev[n++] = static_cast<char>('0' + (val % 10u));
        val /= 10u;
    } while (val != 0u && n < sizeof(rev));
    while (n > 0 && pos + 1 < cap)
        dst[pos++] = rev[--n];
    if (pos < cap)
        dst[pos] = '\0';
}

void* sdl_load_file(const char* path, size_t* bytes) {
    auto fn = g_slot_sdl_load_file ? reinterpret_cast<SdlLoadFileFn>(*g_slot_sdl_load_file) : nullptr;
    return fn ? fn(path, bytes) : nullptr;
}

bool sdl_save_file(const char* path, const void* data, size_t bytes) {
    auto fn = g_slot_sdl_save_file ? reinterpret_cast<SdlSaveFileFn>(*g_slot_sdl_save_file) : nullptr;
    return fn ? fn(path, data, bytes) : false;
}

bool sdl_rename_path(const char* old_path, const char* new_path) {
    auto fn = g_slot_sdl_rename_path ? reinterpret_cast<SdlRenamePathFn>(*g_slot_sdl_rename_path) : nullptr;
    return fn ? fn(old_path, new_path) : false;
}

void sdl_free(void* ptr) {
    auto fn = g_slot_sdl_free ? reinterpret_cast<SdlFreeFn>(*g_slot_sdl_free) : nullptr;
    if (fn && ptr)
        fn(ptr);
}

bool build_config_path(char (&path)[1024], bool temporary = false) {
    const StockPath* directory = g_settings_dir();
    constexpr char kTmp[] = ".tmp";
    if (!directory || !directory->data || !directory->length
        || directory->length > sizeof(path) - sizeof(kConfigFile) - sizeof(kTmp)) {
        return false;
    }
    char* end = path;
    for (size_t i = 0; i < directory->length; ++i)
        *end++ = directory->data[i];
    for (char ch : kConfigFile)
        *end++ = ch;
    if (temporary) {
        --end;
        for (char ch : kTmp)
            *end++ = ch;
    }
    return true;
}

void release_gpu_cache() {
    if (g_gpu.device) {
        if (g_sdl_release_pipeline) {
            for (uint32_t i = 0; i < dt_outline::kOutlinePipeCount; ++i) {
                if (g_gpu.pipes[i])
                    g_sdl_release_pipeline(g_gpu.device, g_gpu.pipes[i]);
            }
        }
        if (g_gpu.fullscreen_vs && g_sdl_release_shader)
            g_sdl_release_shader(g_gpu.device, g_gpu.fullscreen_vs);
    }
    g_gpu = OutlineGpuCache{};
}

void* create_in_place_pipeline(void* device, void* vs, const uint8_t* ps_code, uint32_t ps_len) {
    SdlGpuShaderCreateInfo ps_ci{};
    ps_ci.code_size = ps_len;
    ps_ci.code = ps_code;
    ps_ci.entrypoint = "main";
    ps_ci.format = kSdlShaderFmtDxil;
    ps_ci.stage = kSdlShaderStageFragment;
    ps_ci.num_samplers = 1u;
    ps_ci.num_uniform_buffers = 1u;
    void* ps = g_sdl_create_shader(device, &ps_ci);
    if (!ps)
        return nullptr;

    SdlGpuColorTargetDesc ct{};
    ct.format = kSdlTexFmtRgba16Float;
    ct.blend.src_rgb = kSdlBlendFactorOne;
    ct.blend.dst_rgb = kSdlBlendFactorOneMinusSrcAlpha;
    ct.blend.rgb_op = kSdlBlendOpAdd;
    ct.blend.src_alpha = kSdlBlendFactorZero;
    ct.blend.dst_alpha = kSdlBlendFactorOne;
    ct.blend.alpha_op = kSdlBlendOpAdd;
    ct.blend.write_mask = kSdlColorMaskRgb;
    ct.blend.enable_blend = true;
    ct.blend.enable_write_mask = true;

    SdlGpuGraphicsPipelineCreateInfo pi{};
    pi.vertex_shader = vs;
    pi.fragment_shader = ps;
    pi.primitive_type = kSdlPrimTriangleList;
    pi.target_info.color_target_descriptions = &ct;
    pi.target_info.num_color_targets = 1u;

    void* pipe = g_sdl_create_pipeline(device, &pi);
    g_sdl_release_shader(device, ps);
    return pipe;
}

__attribute__((noinline))
void* ensure_outline_pipeline(void* device, bool supports_dxil, dt_outline::OutlinePipeSlot slot) {
    const uint32_t idx = static_cast<uint32_t>(slot);
    if (!device || !supports_dxil || idx >= dt_outline::kOutlinePipeCount
        || !g_sdl_create_shader || !g_sdl_release_shader || !g_sdl_create_pipeline) {
        return nullptr;
    }
    if (g_gpu.device && g_gpu.device != device)
        g_gpu = OutlineGpuCache{}; // Live-device teardown happens in destroy_device_hook.
    g_gpu.device = device;

    if (g_gpu.pipes[idx])
        return g_gpu.pipes[idx];
    if (g_gpu.pipe_attempted[idx])
        return nullptr;

    if (!g_gpu.fullscreen_vs) {
        if (g_gpu.vs_attempted)
            return nullptr;
        g_gpu.vs_attempted = 1u;
        SdlGpuShaderCreateInfo vs_ci{};
        vs_ci.code_size = outline_embedded::fullscreen_vs_dxil_len;
        vs_ci.code = outline_embedded::fullscreen_vs_dxil;
        vs_ci.entrypoint = "main";
        vs_ci.format = kSdlShaderFmtDxil;
        vs_ci.stage = kSdlShaderStageVertex;
        g_gpu.fullscreen_vs = g_sdl_create_shader(device, &vs_ci);
        if (!g_gpu.fullscreen_vs) {
            log_msg(DT_LOG_WARN, "Failed to create outline fullscreen VS; falling back to stock pass");
            return nullptr;
        }
    }

    g_gpu.pipe_attempted[idx] = 1u;
    const uint8_t* ps_code = nullptr;
    uint32_t ps_len = 0u;
    switch (slot) {
        case dt_outline::OutlinePipeSlot::OffHover:
            ps_code = outline_embedded::outline_off_hover_ps_dxil;
            ps_len = outline_embedded::outline_off_hover_ps_dxil_len;
            break;
        case dt_outline::OutlinePipeSlot::OnNoHover:
            ps_code = outline_embedded::outline_on_no_hover_ps_dxil;
            ps_len = outline_embedded::outline_on_no_hover_ps_dxil_len;
            break;
        case dt_outline::OutlinePipeSlot::OnNoHoverQuad:
            ps_code = outline_embedded::outline_on_no_hover_quad_ps_dxil;
            ps_len = outline_embedded::outline_on_no_hover_quad_ps_dxil_len;
            break;
        case dt_outline::OutlinePipeSlot::OnHover:
            ps_code = outline_embedded::outline_on_hover_ps_dxil;
            ps_len = outline_embedded::outline_on_hover_ps_dxil_len;
            break;
        default:
            return nullptr;
    }

    g_gpu.pipes[idx] = create_in_place_pipeline(device, g_gpu.fullscreen_vs, ps_code, ps_len);
    if (!g_gpu.pipes[idx]) {
        log_msg(DT_LOG_WARN, "Failed to create lazy SM 6.2 outline pipeline; falling back to stock pass");
        return nullptr;
    }
    if (!g_gpu.logged_ready) {
        g_gpu.logged_ready = 1u;
        log_msg(DT_LOG_INFO, "Optimized SM 6.2 in-place outline pipelines active (lazy single-path PSO compile)");
    }
    return g_gpu.pipes[idx];
}

void log_stats_snapshot() {
    if (!g_state.stats_enabled || !g_host_log)
        return;
    char buf[256];
    size_t p = 0;
    buf[0] = '\0';
    append_str(buf, sizeof(buf), p, "stats: calls=");
    append_u32(buf, sizeof(buf), p, g_state.pass_calls);
    append_str(buf, sizeof(buf), p, " bypass=");
    append_u32(buf, sizeof(buf), p, g_state.bypass_calls);
    append_str(buf, sizeof(buf), p, " off_hover=");
    append_u32(buf, sizeof(buf), p, g_state.off_hover_calls);
    append_str(buf, sizeof(buf), p, " on_no_hover=");
    append_u32(buf, sizeof(buf), p, g_state.on_no_hover_calls);
    append_str(buf, sizeof(buf), p, " on_hover=");
    append_u32(buf, sizeof(buf), p, g_state.on_hover_calls);
    append_str(buf, sizeof(buf), p, " mirror=");
    append_u32(buf, sizeof(buf), p, g_state.mirror_calls);
    append_str(buf, sizeof(buf), p, " fallback=");
    append_u32(buf, sizeof(buf), p, g_state.fallback_calls);
    append_str(buf, sizeof(buf), p, " quad_fast=");
    append_u32(buf, sizeof(buf), p, g_state.quad_fast_calls);
    append_str(buf, sizeof(buf), p, " width_milli=");
    append_u32(buf, sizeof(buf), p, g_state.last_width_milli);
    log_msg(DT_LOG_INFO, buf);
}

void WIN_ABI destroy_device_hook(void* device) {
    log_stats_snapshot();
    g_main_swap.reset();
    if (device && device == g_gpu.device)
        release_gpu_cache();
    if (g_orig_destroy_device)
        g_orig_destroy_device(device);
}

void resolve_heavy_shaders_service() {
    if (g_heavy_service_queried || !g_host_query_service)
        return;
    g_heavy_service_queried = 1u;
    uint32_t ver = 0u;
    const auto* svc = static_cast<const DtHeavyShadersService*>(
        g_host_query_service(DT_HEAVY_SHADERS_SERVICE_NAME, DT_HEAVY_SHADERS_ABI_VERSION, &ver));
    if (svc && ver >= DT_HEAVY_SHADERS_ABI_VERSION
        && svc->abi_version >= DT_HEAVY_SHADERS_ABI_VERSION
        && svc->struct_size >= sizeof(DtHeavyShadersService)
        && svc->is_outline_polish_active != nullptr) {
        g_heavy_shaders_svc = svc;
        log_msg(DT_LOG_INFO, "Connected to dt.heavy_shaders v1 service for live outline coexistence");
    }
}

void on_post_init(void*) {
    resolve_heavy_shaders_service();
}

bool is_heavy_outline_polish_active() {
    resolve_heavy_shaders_service();
    return dt_outline::resolve_heavy_shaders_outline_active(
        g_heavy_shaders_svc, g_state.heavy_shaders_loaded != 0u);
}

__attribute__((noinline))
void ensure_loaded() {
    auto& state = g_state;
    if (state.initialized)
        return;
    state.initialized = 1u;
    state.env_forced = 0u;
    state.save_failed = 0u;
    state.opt_enabled = 1u;
    state.stats_enabled = 0u;
    state.heavy_shaders_loaded = (GetModuleHandleA("heavy_shaders.dll") != nullptr
        || GetModuleHandleA("visual_overhaul.dll") != nullptr) ? 1u : 0u;

    bool has_config = false;
    bool config_disabled = dt_outline::kDefaultOutlinesDisabled;
    char path[1024];
    if (build_config_path(path)) {
        size_t bytes = 0;
        if (auto* raw = static_cast<char*>(sdl_load_file(path, &bytes))) {
            bool parsed_disabled = false;
            if (dt_outline::parse_outline_config(raw, bytes, parsed_disabled)) {
                has_config = true;
                config_disabled = parsed_disabled;
            }
            sdl_free(raw);
        }
    }

    bool has_env = false;
    bool env_disabled = false;
    char env[24]{};
    const uint32_t len = GetEnvironmentVariableA("DT_OUTLINES", env, sizeof(env));
    if (len > 0u && len < sizeof(env)) {
        bool forced_disabled = false;
        if (dt_outline::parse_outline_env(env, len, forced_disabled)) {
            has_env = true;
            env_disabled = forced_disabled;
            state.env_forced = 1u;
        }
    }

    state.disabled = dt_outline::resolve_initial_disabled(has_config, config_disabled, has_env, env_disabled) ? 1u : 0u;

    char opt_env[24]{};
    const uint32_t opt_len = GetEnvironmentVariableA("DT_OUTLINE_OPT", opt_env, sizeof(opt_env));
    if (opt_len > 0u && opt_len < sizeof(opt_env)) {
        bool parsed_opt = true;
        if (dt_outline::parse_bool_toggle_env(opt_env, opt_len, parsed_opt))
            state.opt_enabled = parsed_opt ? 1u : 0u;
    }

    char stats_env[24]{};
    const uint32_t stats_len = GetEnvironmentVariableA("DT_OUTLINE_STATS", stats_env, sizeof(stats_env));
    if (stats_len > 0u && stats_len < sizeof(stats_env)) {
        bool parsed_stats = false;
        if (dt_outline::parse_bool_toggle_env(stats_env, stats_len, parsed_stats))
            state.stats_enabled = parsed_stats ? 1u : 0u;
    }

    char fh_env[24]{};
    const uint32_t fh_len = GetEnvironmentVariableA("DT_OUTLINE_FORCE_HOVER", fh_env, sizeof(fh_env));
    if (fh_len > 0u && fh_len < sizeof(fh_env)) {
        bool parsed_fh = false;
        if (dt_outline::parse_bool_toggle_env(fh_env, fh_len, parsed_fh))
            state.force_hover_diag = parsed_fh ? 1u : 0u;
    }

    if (!state.logged_mode) {
        state.logged_mode = 1u;
        char msg[160];
        size_t p = 0;
        msg[0] = '\0';
        append_str(msg, sizeof(msg), p, "Outlines=");
        append_str(msg, sizeof(msg), p, state.disabled ? "Off" : "On");
        append_str(msg, sizeof(msg), p, has_env ? " (env)" : (has_config ? " (toml)" : " (default)"));
        append_str(msg, sizeof(msg), p, ", core_opt=");
        append_str(msg, sizeof(msg), p, state.opt_enabled ? "on" : "off");
        if (g_heavy_shaders_svc)
            append_str(msg, sizeof(msg), p, ", heavy_shaders=service");
        else if (state.heavy_shaders_loaded)
            append_str(msg, sizeof(msg), p, ", heavy_shaders=legacy-dll");
        log_msg(DT_LOG_INFO, msg);
    }
}

bool save_config(bool disabled) {
    char path[1024], tmp[1024], content[32];
    const size_t len = dt_outline::serialize_outline_config(disabled, content, sizeof(content));
    return len > 0 && build_config_path(path) && build_config_path(tmp, true)
        && sdl_save_file(tmp, content, len)
        && sdl_rename_path(tmp, path);
}

void run_in_place_outline_pass(void* renderer, void* cmd, void* lit_tex, void* nd_tex,
                               void* point_sampler, void* opt_pipeline,
                               const float* view_floats, uint32_t render_w, uint32_t render_h,
                               uint8_t is_mirror_pass, bool track_main_swap) {
    dt_outline::OutlineUniforms cb{};
    dt_outline::pack_outline_uniforms(view_floats, render_w, render_h, cb);
    const float w_val = view_floats[dt_outline::kViewOutlineWidthIndex];
    g_state.last_width_milli = (w_val > 0.0f && w_val < 100.0f) ? static_cast<uint32_t>(w_val * 1000.0f + 0.5f) : 0u;

    const uint32_t scope = dt_outline::outline_timer_scope(is_mirror_pass);
    const bool timed = (g_gpu_timer_begin != nullptr) && g_gpu_timer_begin(cmd, scope);

    SdlGpuColorTargetInfo ct{};
    ct.texture = lit_tex;
    ct.load_op = kSdlLoadOpLoad;
    ct.store_op = kSdlStoreOpStore;
    ct.cycle = false;

    void* pass = g_sdl_begin_render_pass(cmd, &ct, 1u, nullptr);
    if (pass) {
        g_sdl_bind_pipeline(pass, opt_pipeline);
        SdlGpuTextureSamplerBinding nd_bind{nd_tex, point_sampler};
        g_sdl_bind_frag_samplers(pass, 0u, &nd_bind, 1u);
        g_sdl_push_frag_uniform(cmd, 0u, &cb, static_cast<uint32_t>(sizeof(cb)));
        g_sdl_draw_primitives(pass, 3u, 1u, 0u, 0u);
        g_sdl_end_render_pass(pass);
    }

    if (timed && g_gpu_timer_end)
        g_gpu_timer_end(cmd);

    auto* base = static_cast<uint8_t*>(renderer);
    void*& lit_slot = *reinterpret_cast<void**>(base + g_build->off_lit_tex);
    void*& out_slot = *reinterpret_cast<void**>(base + g_build->off_outlined_tex);
    if (track_main_swap)
        g_main_swap.apply_swap(renderer, lit_slot, out_slot);
    else
        dt_outline::swap_render_targets(lit_slot, out_slot);
}

void WIN_ABI composite_pass_hook(void* renderer, void* cmd, void* target,
                                 void* pipeline, const void* samplers,
                                 uint32_t sampler_count, void* view) {
    auto stock_fn = reinterpret_cast<OutlinePassFn>(g_stock_composite_main);
    stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
    if (renderer && g_build) {
        auto* base = static_cast<uint8_t*>(renderer);
        void*& lit_slot = *reinterpret_cast<void**>(base + g_build->off_lit_tex);
        void*& out_slot = *reinterpret_cast<void**>(base + g_build->off_outlined_tex);
        g_main_swap.restore_if_swapped(renderer, lit_slot, out_slot);
    }
}

template <bool IsMirrorSite>
void WIN_ABI outline_pass_hook(void* renderer, void* cmd, void* target,
                               void* pipeline, const void* samplers,
                               uint32_t sampler_count, void* view) {
    ensure_loaded();
    auto& state = g_state;
    ++state.pass_calls;
    if constexpr (IsMirrorSite)
        ++state.mirror_calls;
    else
        g_main_swap.reset();

    auto stock_fn = reinterpret_cast<OutlinePassFn>(IsMirrorSite ? g_stock_outline_mirror : g_stock_outline_main);
    auto* view_floats = static_cast<float*>(view);

    void* lit_tex = nullptr;
    void* nd_tex = nullptr;
    void* outlined_tex = nullptr;
    void* point_sampler = nullptr;
    void* device = nullptr;
    bool supports_dxil = false;
    uint32_t render_w = 0u;
    uint32_t render_h = 0u;
    uint8_t is_mirror_pass = IsMirrorSite ? 1u : 0u;

    if (renderer && g_build) {
        auto* base = static_cast<uint8_t*>(renderer);
        lit_tex = *reinterpret_cast<void**>(base + g_build->off_lit_tex);
        nd_tex = *reinterpret_cast<void**>(base + g_build->off_nd_tex);
        outlined_tex = *reinterpret_cast<void**>(base + g_build->off_outlined_tex);
        point_sampler = *reinterpret_cast<void**>(base + g_build->off_point_sampler);
        render_w = *reinterpret_cast<const uint32_t*>(base + kOffRenderWidth);
        render_h = *reinterpret_cast<const uint32_t*>(base + kOffRenderHeight);
        is_mirror_pass = *(base + g_build->off_is_mirror_pass);
        auto* dev_holder = *reinterpret_cast<void***>(base + g_build->off_device_holder);
        if (dev_holder) {
            device = *dev_holder;
            const uint32_t fmts = *reinterpret_cast<const uint32_t*>(
                reinterpret_cast<const uint8_t*>(dev_holder) + 0x30u);
            supports_dxil = (fmts & kSdlShaderFmtDxil) != 0u;
        }
    }

    const bool targets_valid = (renderer != nullptr && cmd != nullptr && view_floats != nullptr
                                && lit_tex != nullptr && nd_tex != nullptr && outlined_tex != nullptr
                                && point_sampler != nullptr && lit_tex != outlined_tex
                                && target == outlined_tex && render_w > 0u && render_h > 0u);

    const bool has_hover = (state.force_hover_diag != 0u) || dt_outline::view_has_hover_or_aimdot(view_floats);
    const float view_alpha = view_floats ? view_floats[dt_outline::kViewOutlineAlphaIndex] : 0.0f;

    // Determine the tentative route first, then lazily compile ONLY the single SM 6.2 PSO
    // required by the active path (zero pipeline compile on BypassSwap / Stock / Heavy Editorial).
    const bool heavy_active = is_heavy_outline_polish_active();
    const float outline_width = view_floats ? view_floats[dt_outline::kViewOutlineWidthIndex] : 0.0f;
    dt_outline::OutlineRouteInputs route_in{
        state.disabled != 0u,
        state.opt_enabled != 0u,
        heavy_active,
        targets_valid,
        true,
        has_hover,
        view_alpha,
    };
    dt_outline::OutlinePassRoute route = dt_outline::select_outline_route(route_in);
    const dt_outline::OutlinePipeSlot needed_slot = dt_outline::select_outline_pipe_slot(
        route, outline_width, render_w, render_h);
    void* active_pipe = nullptr;
    if (needed_slot != dt_outline::OutlinePipeSlot::None) {
        active_pipe = ensure_outline_pipeline(device, supports_dxil, needed_slot);
        if (!active_pipe) {
            route_in.pipelines_ready = false;
            route = dt_outline::select_outline_route(route_in);
        }
    }

    switch (route) {
        case dt_outline::OutlinePassRoute::BypassSwap: {
            ++state.bypass_calls;
            ++state.muted_calls;
            auto* base = static_cast<uint8_t*>(renderer);
            void*& lit_slot = *reinterpret_cast<void**>(base + g_build->off_lit_tex);
            void*& out_slot = *reinterpret_cast<void**>(base + g_build->off_outlined_tex);
            if constexpr (!IsMirrorSite)
                g_main_swap.apply_swap(renderer, lit_slot, out_slot);
            else
                dt_outline::swap_render_targets(lit_slot, out_slot);
            return;
        }
        case dt_outline::OutlinePassRoute::OffHoverInPlace:
            ++state.off_hover_calls;
            ++state.muted_calls;
            run_in_place_outline_pass(renderer, cmd, lit_tex, nd_tex, point_sampler,
                                      active_pipe, view_floats, render_w, render_h,
                                      is_mirror_pass, !IsMirrorSite);
            return;
        case dt_outline::OutlinePassRoute::OnNoHoverInPlace: {
            ++state.on_no_hover_calls;
            if (needed_slot == dt_outline::OutlinePipeSlot::OnNoHoverQuad)
                ++state.quad_fast_calls;
            run_in_place_outline_pass(renderer, cmd, lit_tex, nd_tex, point_sampler,
                                      active_pipe, view_floats, render_w, render_h,
                                      is_mirror_pass, !IsMirrorSite);
            return;
        }
        case dt_outline::OutlinePassRoute::OnHoverInPlace:
            ++state.on_hover_calls;
            run_in_place_outline_pass(renderer, cmd, lit_tex, nd_tex, point_sampler,
                                      active_pipe, view_floats, render_w, render_h,
                                      is_mirror_pass, !IsMirrorSite);
            return;
        case dt_outline::OutlinePassRoute::StockMuted: {
            ++state.fallback_calls;
            float saved_hover = 0.0f;
            const bool forced_hover = (state.force_hover_diag != 0u && view_floats != nullptr);
            if (forced_hover) {
                saved_hover = view_floats[dt_outline::kViewHasHoverIndex];
                view_floats[dt_outline::kViewHasHoverIndex] = 1.0f;
            }
            float saved_alpha = 0.0f;
            if (dt_outline::apply_outline_view_override(view_floats, true, saved_alpha)) {
                ++state.muted_calls;
                stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
                dt_outline::restore_outline_view_override(view_floats, saved_alpha);
            } else {
                stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
            }
            if (forced_hover)
                view_floats[dt_outline::kViewHasHoverIndex] = saved_hover;
            return;
        }
        case dt_outline::OutlinePassRoute::StockDirect:
        default: {
            ++state.fallback_calls;
            float saved_hover = 0.0f;
            const bool forced_hover = (state.force_hover_diag != 0u && view_floats != nullptr);
            if (forced_hover) {
                saved_hover = view_floats[dt_outline::kViewHasHoverIndex];
                view_floats[dt_outline::kViewHasHoverIndex] = 1.0f;
            }
            stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
            if (forced_hover)
                view_floats[dt_outline::kViewHasHoverIndex] = saved_hover;
            return;
        }
    }
}

void on_graphics_row(void*, float row_height, void*) {
    ensure_loaded();
    auto& state = g_state;
    const Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_width = width * 0.47f;
    const char* on = g_translate("On");
    const char* off = g_translate("Off");
    const char* preview = state.env_forced
        ? g_translate(state.disabled ? "Off (launch override)" : "On (launch override)")
        : (state.disabled ? off : on);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, g_translate("Outlines"), 0, 0);
    g_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_width);
    if (g_ui_begin_combo("##DirtTownOutlines", preview, kComboHeightRegular)) {
        if (state.env_forced) {
            g_ui_selectable(preview, false, kSelectableDisabled, {});
        } else {
            const bool is_on = state.disabled == 0u;
            if (g_ui_selectable(on, is_on, 0, {}) && !is_on) {
                state.disabled = 0u;
                state.save_failed = save_config(false) ? 0u : 1u;
            }
            if (is_on)
                g_ui_default_focus();
            if (g_ui_selectable(off, !is_on, 0, {}) && is_on) {
                state.disabled = 1u;
                state.save_failed = save_config(true) ? 0u : 1u;
            }
            if (!is_on)
                g_ui_default_focus();
            if (state.save_failed) {
                g_ui_selectable(g_translate("Could not save outline setting"), false, kSelectableDisabled, {});
            }
        }
        g_ui_end_combo();
    }
    g_ui_set_cursor({origin.x, origin.y + row_height});
}

void on_mod_settings_section(float row_height, void* user_data) {
    on_graphics_row(nullptr, row_height, user_data);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row))
        return DT_MOD_ERR_INVALID_ARG;
    const OutlineBuildTable* tbl = nullptr;
    const bool has_sha = api->exe_sha256 && *api->exe_sha256;
    if (has_sha && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        tbl = &kBuild27700264;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        tbl = &kBuild27634278;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        tbl = &kBuild27601761;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        tbl = &kBuild27535554;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        tbl = &kBuild27489676;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        tbl = &kBuild27427751;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        tbl = &kBuild27397682;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        tbl = &kBuild27366926;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        tbl = &kBuild27314317;
    } else if ((has_sha && str_eq(api->exe_sha256, kBuild27290801Sha))
        || (!has_sha && api->build_id && str_eq(api->build_id, "27290801"))) {
        tbl = &kBuild27290801;
    } else if ((has_sha && str_eq(api->exe_sha256, kBuild27267753Sha))
        || (!has_sha && api->build_id && str_eq(api->build_id, "27267753"))) {
        tbl = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town build (requires Steam build 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_build = tbl;
    g_host_log = api->log;

    g_gpu_timer_begin = reinterpret_cast<GpuTimerBeginFn>(api->resolve_rva(tbl->gpu_timer_begin));
    g_gpu_timer_end = reinterpret_cast<GpuTimerEndFn>(api->resolve_rva(tbl->gpu_timer_end));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(tbl->settings_dir));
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

    g_slot_sdl_load_file = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_load_file));
    g_slot_sdl_save_file = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_save_file));
    g_slot_sdl_rename_path = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_rename_path));
    g_slot_sdl_free = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_free));

    // sdl_thunk_delta is signed (negative on 27267753); modulo-2^32 conversion preserves exact RVA arithmetic.
    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;
    g_sdl_create_shader = reinterpret_cast<CreateShaderFn>(api->resolve_rva(0x135C1D0u + td));
    g_sdl_release_shader = reinterpret_cast<ReleaseShaderFn>(api->resolve_rva(0x135E930u + td));
    g_sdl_create_pipeline = reinterpret_cast<CreatePipelineFn>(api->resolve_rva(0x135C1B0u + td));
    g_sdl_release_pipeline = reinterpret_cast<ReleasePipelineFn>(api->resolve_rva(0x135E910u + td));
    g_sdl_begin_render_pass = reinterpret_cast<BeginRenderPassFn>(api->resolve_rva(0x135BD80u + td));
    g_sdl_bind_pipeline = reinterpret_cast<BindPipelineFn>(api->resolve_rva(0x135BE20u + td));
    g_sdl_bind_frag_samplers = reinterpret_cast<BindFragSamplersFn>(api->resolve_rva(0x135BDF0u + td));
    g_sdl_push_frag_uniform = reinterpret_cast<PushFragUniformFn>(api->resolve_rva(0x135E710u + td));
    g_sdl_draw_primitives = reinterpret_cast<DrawPrimitivesFn>(api->resolve_rva(0x135C570u + td));
    g_sdl_end_render_pass = reinterpret_cast<EndRenderPassFn>(api->resolve_rva(0x135C620u + td));

    uint32_t rc = api->hook_call(
        tbl->outline_call_site,
        tbl->outline_call_target,
        reinterpret_cast<void*>(&outline_pass_hook<false>),
        &g_stock_outline_main
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, kTag, "Failed to hook main outline post-process pass");
        return rc;
    }

    rc = api->hook_call(
        tbl->composite_call_site,
        tbl->outline_call_target,
        reinterpret_cast<void*>(&composite_pass_hook),
        &g_stock_composite_main
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, kTag, "Failed to hook composite pass for swap restoration");
        return rc;
    }

    rc = api->hook_call(
        tbl->mirror_outline_call_site,
        tbl->outline_call_target,
        reinterpret_cast<void*>(&outline_pass_hook<true>),
        &g_stock_outline_mirror
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, kTag, "Failed to hook mirror outline pass");
        return rc;
    }

    rc = api->hook_sdl_thunk(
        0x135C410u + td,
        0x1AE53A8u + sd,
        reinterpret_cast<void*>(&destroy_device_hook),
        reinterpret_cast<void**>(&g_orig_destroy_device)
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, kTag, "Failed to hook SDL_DestroyGPUDevice for pipeline cleanup");
        return rc;
    }

    rc = api->register_graphics_row(&on_graphics_row, nullptr);
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, kTag, "Failed to register Outlines row in Settings -> Graphics");
        return rc;
    }
    if (api->struct_size >= offsetof(DtHostApi, register_mod_settings_section) + sizeof(api->register_mod_settings_section)
        && api->register_mod_settings_section) {
        api->register_mod_settings_section("OUTLINES", &on_mod_settings_section, nullptr);
    }
    if (DT_HOST_HAS_FIELD(api, query_service) && api->query_service) {
        g_host_query_service = api->query_service;
        if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
            api->register_post_init(&on_post_init, nullptr);
        }
    }

    api->log(DT_LOG_INFO, kTag, "Dirt Town Outline Toggle & Core Optimization plugin initialized (default: Off)");
    return DT_MOD_OK;
}
