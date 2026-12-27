/* Dirt Town Materials & Shaders — Unified Runtime Plugin (materials.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Combines 1K PBR materials (hex anti-tiled terrain, vehicles, foliage, motion-locked particles)
 * and pure-HLSL procedural ground shaders in one mod with:
 *   1. Live per-category shader toggles (Ground & Terrain, Vehicles & Props, Foliage & Trees,
 *      Grass, Particles & Soil) + one-click presets + instant zero-reload Textures On/Off bypass
 *   2. 1K GPU Texture2DArray atlas (materials.dtmat) streaming & automatic fragment-sampler binding
 *   3. Synchronized UI in BOTH Settings -> Graphics AND ESC Pause / Main Menu -> MOD SETTINGS
 */

#include "dt_mod_api.h"
#include "dt_graphics_quality.h"
#include "dt_vehicle_opt_api.h"
#include "material_core.h"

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
using WinThreadProc = uint32_t (__stdcall *)(void*);
__declspec(dllimport) void* __stdcall CreateThread(void*, size_t, WinThreadProc, void*, uint32_t, uint32_t*);
__declspec(dllimport) uint32_t __stdcall WaitForSingleObject(void*, uint32_t);

void* g_mat_renderer = nullptr;

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

namespace {

using namespace dt_mat;

#define WIN_ABI __attribute__((ms_abi))

struct Point {
    float x, y;
};

struct StockStdString {
    const char* data;
    size_t length;
    char inline_buf[16];
};

struct StockPath {
    const char* data;
    size_t length;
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

struct TextureInfo {
    uint32_t type, format, usage, width, height, layers, levels, samples, properties;
};
static_assert(sizeof(TextureInfo) == 36);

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

struct SdlGpuGraphicsPipelineHead {
    void* vertex_shader;
    void* fragment_shader;
};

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

struct SdlGpuTransferBufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(SdlGpuTransferBufferCreateInfo) == 12);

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

struct MaterialBuildTable {
    uint32_t reload_scene_shaders;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t get_settings_rva;
    uint32_t off_settings_graphics;
    uint32_t off_renderer_clods_reach;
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
    uint32_t read_shader_0;
    uint32_t read_shader_1;
    uint32_t read_shader_target;
    uint32_t scene_post_call;
    uint32_t scene_post_target;
    uint32_t imgui_render_sites[4];
    uint32_t imgui_render_target;
    uint32_t renderer_gpu_ctx_off;
    uint32_t renderer_look_delta;
};

constexpr MaterialBuildTable kBuild27700264 = {
    0xBC95E0u, -0x51440, 0x665C0u,
    0xABDBB0u, 0x28u, 0x93Cu,
    0x7E56E0u, 0x12885E0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
    0x129E637u, 0x129E73Du, 0x129C7D0u,
    0xBFEAC1u, 0xBF69D0u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u}, 0x17515B0u,
    0xB90u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27634278 = {
    0xC24860u, 0x893A0, 0x1D2B80u,
    0xB2E100u, 0x28u, 0x93Cu,
    0x7E7BE0u, 0x1369100u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
    0x1378427u, 0x137855Du, 0x1377AD0u,
    0xC676B8u, 0xC4FCB0u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u}, 0x182BD70u,
    0xB90u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27601761 = {
    0xC1D8A0u, 0x67360, 0x1ADB60u,
    0xB27680u, 0x28u, 0x93Cu,
    0x7E0120u, 0x13470C0u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
    0x13563E7u, 0x135651Du, 0x1355A90u,
    0xC61948u, 0xC4A070u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u}, 0x1809D30u,
    0xB90u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27535554 = {
    0xC7BBE0u, 0xD9FE0, 0x234FA0u,
    0xB83820u, 0x28u, 0x93Cu,
    0x7FF580u, 0x13BE2D0u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
    0x13C92F7u, 0x13C942Du, 0x13C89A0u,
    0xCBAA98u, 0xCA4230u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u}, 0x187C9B0u,
    0xB90u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27489676 = {
    0xCD19B0u, 0x139E60, 0x233F80u,
    0xBA34C0u, 0x28u, 0x93Cu,
    0x7F6630u, 0x1419730u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
    0x1424527u, 0x142465Du, 0x1423BD0u,
    0xCE3BC2u, 0xCC9530u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u}, 0x18DC830u,
    0xB90u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27427751 = {
    0xCC7380u, 0x124220, 0x21CF80u,
    0xB98BA0u, 0x28u, 0x93Cu,
    0x7EC4B0u, 0x1403AF0u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
    0x140E8E7u, 0x140EA1Du, 0x140DF90u,
    0xCD949Cu, 0xCBEE70u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u}, 0x18C6470u,
    0xB88u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27397682 = {
    0xCB7A40u, 0x102920, 0x1F9EC0u,
    0xB89460u, 0x28u, 0x93Cu,
    0x7DEC70u, 0x13E21F0u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
    0x13ECFE7u, 0x13ED11Du, 0x13EC690u,
    0xCC9B5Cu, 0xCAF530u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u}, 0x18A4B70u,
    0xB88u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27366926 = {
    0xC4F5C0u, 0x615E0, 0x144E80u,
    0xB23860u, 0x28u, 0x93Cu,
    0x794E30u, 0x13418B0u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
    0x134C6A7u, 0x134C7DDu, 0x134BD50u,
    0xC61804u, 0xC470B0u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u}, 0x1803730u,
    0xB88u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27314317 = {
    0xBF3A80u, -0x5C60, 0xDADE0u,
    0xACF400u, 0x28u, 0x93Cu,
    0x7468F0u, 0x12DA670u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
    0x12E5467u, 0x12E559Du, 0x12E4B10u,
    0xC05CC4u, 0xBEB570u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u}, 0x179C4F0u,
    0xB88u,
    0x8u,
};

constexpr MaterialBuildTable kBuild27290801 = {
    0xBDBC40u, -0x14560, 0xCAE20u,
    0xAB75C0u, 0x28u, 0x934u,
    0x72F7B0u, 0x12CBD70u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
    0x12D6B67u, 0x12D6C9Du, 0x12D6210u,
    0xBEDE84u, 0xBD3730u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u}, 0x178DBF0u,
    0xB88u,
    0u,
};

constexpr MaterialBuildTable kBuild27267753 = {
    0xBA1CC0u, -0x53AE0, 0x8AE20u,
    0xA7DF40u, 0x28u, 0x934u,
    0x6F6870u, 0x128C830u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
    0x12975E7u, 0x129771Du, 0x1296C90u,
    0xBB3EC4u, 0xB997B0u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0xB88u,
    0u,
};

constexpr MaterialBuildTable kBuild27184849 = {
    0xC19E80u, 0x73200, 0x780E0u,
    0xA22CB0u, 0x28u, 0x934u,
    0x647610u, 0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0xB70u,
    0u,
};

constexpr MaterialBuildTable kBuild27140130 = {
    0xBD4040u, 0, 0x0u,
    0x9E6C90u, 0x20u, 0x900u,
    0x617550u, 0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0xB28u,
    0u,
};

uint32_t g_renderer_gpu_ctx_off = 0xB70u;
uint32_t g_off_settings_graphics = 0x28u;
uint32_t g_off_renderer_clods_reach = 0x934u;
uint32_t g_renderer_look_delta = 0u;
constexpr uint32_t kOffRendererGrassNear = 0x598u;
constexpr uint32_t kOffRendererGrassRadius = 0x5B8u;
constexpr uint32_t kOffRendererTerrainLodScale = 0x780u;
constexpr uint32_t kOffRendererQualityPreset = 0x870u;
constexpr float kAnisoTiers[4] = {2.0f, 4.0f, 8.0f, 16.0f};
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;
constexpr uint32_t kWaitInfinite = 0xFFFFFFFFu;
constexpr char kTag[] = "materials";
constexpr uint32_t kMaxAtlasShaders = 256u;
constexpr uint32_t kMaxAtlasPipelines = 512u;
constexpr uint32_t kSdlTexType2DArray = 1u;
constexpr uint32_t kSdlTexFmtRgba8Unorm = 4u;
constexpr uint32_t kSdlTexFmtBc7Unorm = 18u;
constexpr uint32_t kSdlTexFmtRgba8Srgb = 52u;
constexpr uint32_t kSdlTexFmtBc7Srgb = 57u;
constexpr uint32_t kSdlTexUsageSampler = 1u;
constexpr uint32_t kSdlFilterLinear = 1u;
constexpr uint32_t kSdlMipLinear = 1u;
constexpr uint32_t kSdlAddrRepeat = 0u;
constexpr uint32_t kSdlAddrClamp = 2u;
constexpr uint32_t kSdlShaderFmtDxil = 8u;
constexpr uint32_t kSdlShaderStageFragment = 1u;
constexpr int kComboHeightRegular = 1 << 2;
constexpr int kSelectableDisabled = 1 << 3;

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kGenericWrite = 0x40000000u;
constexpr uint32_t kFileShareRead = 1u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kCreateAlways = 2u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kFileAttrDir = 0x10u;
constexpr uint32_t kInvalidFileAttrs = 0xFFFFFFFFu;
constexpr uint32_t kMoveReplaceExisting = 1u;

struct GpuAtlasRuntime {
    void* device;
    void* albedo_tex;
    void* normal_tex;
    void* bypass_tex;
    void* baked_fallback_tex;
    void* samplers[4]; // Quality-tiered 2x / 4x / 8x / 16x aniso samplers
    uint32_t loaded_real;
    uint32_t width;
    uint32_t layers;
    uint32_t mip_levels;
    uint32_t bind_hits;
    uint32_t upload_count;
    char loaded_path[kMaxPathLen];
    HandleSlotMap<kMaxAtlasShaders> shaders;
    HandleSlotMap<kMaxAtlasPipelines> pipelines;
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

struct LiveMaterialSnapshot {
    volatile uint32_t seqlock;
    uint32_t version;
    MaterialParams params;
};

struct RuntimeState {
    MaterialState core;
    uint8_t textures_env_checked;
    uint8_t textures_config_loaded;
    uint8_t textures_disabled;
    uint8_t textures_env_forced;
    uint8_t textures_save_failed;
    uint8_t logged_first_override;
    uint8_t last_bind_mode; // 0 = unlogged, 1 = 1K atlas, 2 = bypass
    uint8_t logged_table_overflow;
    GpuAtlasRuntime atlas;
};

RuntimeState g_rt{};
AtlasPrefetchState g_atlas_prefetch{};
LiveMaterialSnapshot g_params_snap{};
ParamsPushCache g_params_cache{};
volatile uint32_t g_live_aniso_idx = 3u;
volatile uint32_t g_params_cache_reset = 0u;
char g_cfg_io_buf[4096]{};
void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
bool (*g_host_read_mod_choice)(size_t, DtModChoice*) = nullptr;
const void* (*g_host_query_service)(const char*, uint32_t, uint32_t*) = nullptr;
const DtVehicleOptService* g_vehicle_opt_svc = nullptr;
uint8_t g_vehicle_opt_queried = 0u;
char g_host_game_dir[kMaxPathLen]{};
char g_host_mod_dir[kMaxPathLen]{};

using ReadShaderFn = void (WIN_ABI *)(void* out_bytes, const StockStdString* path);
using ReloadShadersFn = uint8_t (WIN_ABI *)(void* renderer);
using ScenePostFn = void (WIN_ABI *)(void* renderer, void* cmd, const float* view_cb);
using ImGuiRenderFn = void (WIN_ABI *)();
using CreateShaderFn = void* (WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (WIN_ABI *)(void* device, void* shader);
using CreatePipelineFn = void* (WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineHead* info);
using ReleasePipelineFn = void (WIN_ABI *)(void* device, void* pipeline);
using BeginRenderPassFn = void* (WIN_ABI *)(void* cmd, const void* color_targets, uint32_t num_color, const void* depth_target);
using BindPipelineFn = void (WIN_ABI *)(void* pass, void* pipeline);
using DestroyDeviceFn = void (WIN_ABI *)(void* device);
using PushFragUniformFn = void (WIN_ABI *)(void* cmd, uint32_t slot, const void* data, uint32_t len);

using AcquireCmdBufFn = void* (WIN_ABI *)(void* device);
using SubmitCmdBufFn = bool (WIN_ABI *)(void* cmd);
using CreateTextureFn = void* (WIN_ABI *)(void* device, const TextureInfo* info);
using ReleaseTextureFn = void (WIN_ABI *)(void* device, void* tex);
using CreateSamplerFn = void* (WIN_ABI *)(void* device, const SdlGpuSamplerCreateInfo* info);
using ReleaseSamplerFn = void (WIN_ABI *)(void* device, void* sampler);
using CreateTransferFn = void* (WIN_ABI *)(void* device, const SdlGpuTransferBufferCreateInfo* info);
using MapTransferFn = void* (WIN_ABI *)(void* device, void* transfer, bool cycle);
using UnmapTransferFn = void (WIN_ABI *)(void* device, void* transfer);
using ReleaseTransferFn = void (WIN_ABI *)(void* device, void* transfer);
using BeginCopyFn = void* (WIN_ABI *)(void* cmd);
using UploadTextureFn = void (WIN_ABI *)(void* copy_pass, const SdlGpuTextureTransferInfo* src,
                                         const SdlGpuTextureRegion* dst, bool cycle);
using EndCopyFn = void (WIN_ABI *)(void* copy_pass);
using WaitGpuFn = bool (WIN_ABI *)(void* device);
using BindFragSamplersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot,
                                            const SdlGpuTextureSamplerBinding* bindings, uint32_t count);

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

ReadShaderFn g_orig_read_shader[2]{};
ScenePostFn g_orig_scene_post = nullptr;
ImGuiRenderFn g_orig_imgui_render[4]{};
CreateShaderFn g_orig_create_shader = nullptr;
ReleaseShaderFn g_orig_release_shader = nullptr;
CreatePipelineFn g_orig_create_pipeline = nullptr;
ReleasePipelineFn g_orig_release_pipeline = nullptr;
BeginRenderPassFn g_orig_begin_render_pass = nullptr;
BindPipelineFn g_orig_bind_pipeline = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

DtGraphicsSettingsFn g_get_settings = nullptr;
ReloadShadersFn g_reload_scene_shaders = nullptr;
PushFragUniformFn g_sdl_push_fragment_uniform = nullptr;
AcquireCmdBufFn g_sdl_acquire_cmdbuf = nullptr;
void* const* g_slot_sdl_submit = nullptr;
CreateTextureFn g_sdl_create_texture = nullptr;
ReleaseTextureFn g_sdl_release_texture = nullptr;
CreateSamplerFn g_sdl_create_sampler = nullptr;
ReleaseSamplerFn g_sdl_release_sampler = nullptr;
CreateTransferFn g_sdl_create_transfer = nullptr;
MapTransferFn g_sdl_map_transfer = nullptr;
UnmapTransferFn g_sdl_unmap_transfer = nullptr;
ReleaseTransferFn g_sdl_release_transfer = nullptr;
BeginCopyFn g_sdl_begin_copy = nullptr;
UploadTextureFn g_sdl_upload_texture = nullptr;
EndCopyFn g_sdl_end_copy = nullptr;
WaitGpuFn g_sdl_wait_gpu = nullptr;
BindFragSamplersFn g_sdl_bind_fragment_samplers = nullptr;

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

void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_rename_path = nullptr;
void* const* g_slot_sdl_free = nullptr;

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

void* win_alloc(size_t bytes) {
    if (bytes == 0u)
        return nullptr;
    return VirtualAlloc(nullptr, bytes, kMemCommitReserve, kPageReadWrite);
}

void win_free(void* ptr) {
    if (ptr)
        VirtualFree(ptr, 0u, kMemRelease);
}

// ---------- Live Quality & LookConfig Reader + Lock-Free Seqlock Snapshot ----------

uint32_t read_live_quality_and_look(QualityScalingMode qs, void* renderer, LookDistances& out_look) {
    const int32_t raw_q = dt_read_graphics_quality(
        renderer, g_renderer_look_delta + kOffRendererQualityPreset,
        g_get_settings, g_off_settings_graphics);
    const uint32_t live_q = clamp_quality_preset(raw_q);
    const uint32_t eff_q = effective_quality_tier(qs, live_q);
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

bool material_params_equal(const MaterialParams& a, const MaterialParams& b) {
    const auto* pa = reinterpret_cast<const uint32_t*>(&a);
    const auto* pb = reinterpret_cast<const uint32_t*>(&b);
    for (size_t i = 0; i < sizeof(MaterialParams) / 4u; ++i) {
        if (pa[i] != pb[i])
            return false;
    }
    return true;
}

void refresh_live_snapshot(QualityScalingMode qs, void* renderer) {
    LookDistances look{};
    const uint32_t live_q = read_live_quality_and_look(qs, renderer, look);
    const MaterialParams next_mp = build_material_params(qs, live_q, look);
    const uint32_t aniso_idx = effective_quality_tier(qs, live_q);
    __atomic_store_n(&g_live_aniso_idx, aniso_idx, __ATOMIC_RELEASE);

    if (g_params_snap.version == 0u || !material_params_equal(g_params_snap.params, next_mp)) {
        const uint32_t s = __atomic_load_n(&g_params_snap.seqlock, __ATOMIC_RELAXED);
        __atomic_store_n(&g_params_snap.seqlock, s + 1u, __ATOMIC_RELEASE);
        __atomic_thread_fence(__ATOMIC_ACQ_REL);
        g_params_snap.params = next_mp;
        g_params_snap.version = (g_params_snap.version == 0u) ? 1u : (g_params_snap.version + 1u);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&g_params_snap.seqlock, s + 2u, __ATOMIC_RELEASE);
    }
}

bool read_live_snapshot(MaterialParams& out_params, uint32_t& out_ver) {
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

void push_material_params_to_cmd(void* cmd, bool force) {
    if (!cmd || !g_sdl_push_fragment_uniform)
        return;
    if (__atomic_exchange_n(&g_params_cache_reset, 0u, __ATOMIC_ACQ_REL) != 0u)
        g_params_cache.reset();
    MaterialParams mp{};
    uint32_t ver = 0u;
    if (!read_live_snapshot(mp, ver))
        return;
    if (!g_params_cache.should_push(cmd, ver, force))
        return;
    g_sdl_push_fragment_uniform(cmd, 3u, &mp, sizeof(mp));
}

// ---------- Background materials.dtmat Pre-Reader ----------

void* win_open_read_utf8(const char* path);
bool win_read_exact(void* handle, void* dst, uint32_t byte_count);
bool win_file_exists(const char* path, void*);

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
    g_atlas_prefetch.started = 1u;
    if (!resolve_pack_atlas_path(g_rt.core, g_atlas_prefetch.path, sizeof(g_atlas_prefetch.path),
                                 win_file_exists, nullptr)) {
        g_atlas_prefetch.path[0] = '\0';
        return;
    }
    g_atlas_prefetch.thread_handle = CreateThread(
        nullptr, 0u, &atlas_prefetch_thread_proc, &g_atlas_prefetch, 0u, nullptr);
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
    return CreateFileW(wpath, kGenericWrite, 0, nullptr,
                       kCreateAlways, kFileAttrNormal, nullptr);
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
bool win_file_exists(const char* path, void*) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_wide(path, wpath, kMaxPathLen))
        return false;
    const uint32_t attrs = GetFileAttributesW(wpath);
    return attrs != kInvalidFileAttrs && (attrs & kFileAttrDir) == 0;
}

bool win_read_exact(void* handle, void* dst, uint32_t byte_count) {
    auto* out = static_cast<uint8_t*>(dst);
    uint32_t total = 0;
    while (total < byte_count) {
        uint32_t chunk = 0;
        uint32_t want = byte_count - total;
        if (want > (4u * 1024u * 1024u))
            want = 4u * 1024u * 1024u;
        if (!ReadFile(handle, out + total, want, &chunk, nullptr) || chunk == 0)
            return false;
        total += chunk;
    }
    return true;
}

bool win_read_text_file(const char* path, char* buf, size_t cap, size_t& out_len) {
    out_len = 0;
    if (cap < 2)
        return false;
    void* handle = win_open_read_utf8(path);
    if (handle == invalid_handle() || !handle)
        return false;
    uint32_t total = 0;
    while (total + 1 < cap) {
        uint32_t chunk = 0;
        const uint32_t want = static_cast<uint32_t>(cap - 1 - total);
        if (!ReadFile(handle, buf + total, want, &chunk, nullptr) || chunk == 0)
            break;
        total += chunk;
    }
    CloseHandle(handle);
    buf[total] = '\0';
    out_len = total;
    return true;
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
    uint32_t written = 0;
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
        return 0;
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_wide(pattern, wpat, kMaxPathLen))
        return 0;
    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return 0;
    uint32_t count = 0;
    do {
        if ((fd.attributes & kFileAttrDir) == 0)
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

template <uint32_t Cap>
void register_handle_slot(HandleSlotMap<Cap>& table, void* handle, uint32_t first_slot) {
    if (!handle)
        return;
    if (!table.insert(handle, first_slot) && !g_rt.logged_table_overflow) {
        g_rt.logged_table_overflow = 1u;
        log_msg(DT_LOG_WARN, "Atlas handle table full; some hot-reloaded pipelines may not bind textures");
    }
}

void release_atlas_gpu_resources(GpuAtlasRuntime& atlas, bool release_bypass = false) {
    if (atlas.device) {
        if (atlas.albedo_tex)
            g_sdl_release_texture(atlas.device, atlas.albedo_tex);
        if (atlas.normal_tex)
            g_sdl_release_texture(atlas.device, atlas.normal_tex);
        if (release_bypass && atlas.bypass_tex)
            g_sdl_release_texture(atlas.device, atlas.bypass_tex);
        if (release_bypass && atlas.baked_fallback_tex)
            g_sdl_release_texture(atlas.device, atlas.baked_fallback_tex);
        for (uint32_t i = 0; i < 4u; ++i) {
            if (atlas.samplers[i])
                g_sdl_release_sampler(atlas.device, atlas.samplers[i]);
        }
    }
    atlas.albedo_tex = nullptr;
    atlas.normal_tex = nullptr;
    if (release_bypass) {
        atlas.bypass_tex = nullptr;
        atlas.baked_fallback_tex = nullptr;
    }
    for (uint32_t i = 0; i < 4u; ++i)
        atlas.samplers[i] = nullptr;
    atlas.loaded_real = 0;
    atlas.width = 0;
    atlas.layers = 0;
    atlas.mip_levels = 0;
    atlas.loaded_path[0] = '\0';
}

void ensure_baked_fallback_texture(void* device, GpuAtlasRuntime& atlas) {
    if (!device || (atlas.baked_fallback_tex && atlas.device == device))
        return;
    TextureInfo tex_info;
    zero_bytes(&tex_info, sizeof(tex_info));
    tex_info.type = kSdlTexType2DArray;
    tex_info.format = kSdlTexFmtRgba8Unorm;
    tex_info.usage = kSdlTexUsageSampler;
    tex_info.width = 1u;
    tex_info.height = 1u;
    tex_info.layers = 1u;
    tex_info.levels = 1u;
    void* tex = g_sdl_create_texture(device, &tex_info);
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

void resolve_vehicle_opt_service() {
    if (g_vehicle_opt_queried || !g_host_query_service)
        return;
    g_vehicle_opt_queried = 1u;
    uint32_t ver = 0u;
    const auto* svc = static_cast<const DtVehicleOptService*>(
        g_host_query_service(DT_VEHICLE_OPT_SERVICE_NAME, 1u, &ver));
    if (svc && ver >= 1u && svc->abi_version >= 1u && svc->get_baked_binding) {
        g_vehicle_opt_svc = svc;
        log_msg(DT_LOG_INFO, "Connected to dt.vehicle_opt v1 service for +3 baked-bevel vehicle binding");
    }
}

void on_post_init(void*) {
    resolve_vehicle_opt_service();
    auto& state = g_rt.core;
    if (!state.has_unified_pbr)
        return;
    state.vehicle_inputs = select_vehicle_inputs(state.mod_dir, g_vehicle_opt_svc != nullptr, win_file_exists, nullptr);
    if (state.vehicle_inputs == vehicle_unavailable)
        log_msg(DT_LOG_WARN, "Vehicle shader set incomplete, keeping stock vehicles");
    else
        log_msg(DT_LOG_INFO, state.vehicle_inputs == vehicle_companion
            ? "Vehicle vertex inputs supplied by Vehicle Optimization"
            : "Vehicle vertex shaders using stock input layouts");
}

void ensure_bypass_texture(void* device, GpuAtlasRuntime& atlas) {
    if (!device || (atlas.bypass_tex && atlas.device == device))
        return;
    TextureInfo tex_info;
    zero_bytes(&tex_info, sizeof(tex_info));
    tex_info.type = kSdlTexType2DArray;
    tex_info.format = kSdlTexFmtRgba8Unorm;
    tex_info.usage = kSdlTexUsageSampler;
    tex_info.width = 1u;
    tex_info.height = 1u;
    tex_info.layers = kDtMatMaxLayers;
    tex_info.levels = 1u;
    void* tex = g_sdl_create_texture(device, &tex_info);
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
    zero_bytes(mapped, kDtMatMaxLayers * 4u);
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
                           void* transfer_buf, GpuAtlasRuntime& atlas) {
    TextureInfo tex_info;
    zero_bytes(&tex_info, sizeof(tex_info));
    tex_info.type = kSdlTexType2DArray;
    tex_info.usage = kSdlTexUsageSampler;
    tex_info.width = hdr.width;
    tex_info.height = hdr.height;
    tex_info.layers = hdr.layers;
    tex_info.levels = hdr.mip_levels;

    const bool bc7 = is_dtmat_bc7(hdr.version);
    tex_info.format = bc7 ? kSdlTexFmtBc7Srgb : kSdlTexFmtRgba8Srgb;
    void* albedo_tex = g_sdl_create_texture(device, &tex_info);
    tex_info.format = bc7 ? kSdlTexFmtBc7Unorm : kSdlTexFmtRgba8Unorm;
    void* normal_tex = g_sdl_create_texture(device, &tex_info);

    void* samplers[4]{};
    bool samplers_ok = true;
    for (uint32_t i = 0; i < 4u; ++i) {
        SdlGpuSamplerCreateInfo smp_info;
        zero_bytes(&smp_info, sizeof(smp_info));
        smp_info.min_filter = kSdlFilterLinear;
        smp_info.mag_filter = kSdlFilterLinear;
        smp_info.mipmap_mode = kSdlMipLinear;
        smp_info.address_mode_u = kSdlAddrRepeat;
        smp_info.address_mode_v = kSdlAddrRepeat;
        smp_info.address_mode_w = kSdlAddrClamp;
        smp_info.max_anisotropy = kAnisoTiers[i];
        smp_info.max_lod = 1000.0f;
        smp_info.enable_anisotropy = 1u;
        samplers[i] = g_sdl_create_sampler(device, &smp_info);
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
                if (mw > 1u)
                    mw >>= 1;
                if (mh > 1u)
                    mh >>= 1;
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
    atlas.width = hdr.width;
    atlas.layers = hdr.layers;
    atlas.mip_levels = hdr.mip_levels;
    atlas.upload_count++;
    return true;
}

bool upload_fallback_atlas(void* device, GpuAtlasRuntime& atlas) {
    DtMatHeader hdr{kDtMatMagic, kDtMatVersion, 1u, 1u, kDtMatMaxLayers, 1u, 2u, kDtMatMaxLayers * 8u};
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
        atlas.loaded_real = 0;
        atlas.loaded_path[0] = '\0';
        log_msg(DT_LOG_INFO, "1K atlas inactive for current mode; bound 1x1x32 neutral fallback");
    }
    return ok;
}

bool load_dtmat_file_to_gpu(void* device, const char* path, GpuAtlasRuntime& atlas) {
    join_atlas_prefetch();

    DtMatHeader hdr;
    zero_bytes(&hdr, sizeof(hdr));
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
            log_msg(DT_LOG_ERROR, "Invalid materials.dtmat header; falling back");
            return false;
        }
        // Always read from disk into cached CPU RAM before 64-bit copying to write-combined upload heap.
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

void ensure_gpu_atlas_loaded(RuntimeState& rt, void* device, bool allow_reload_existing) {
    if (!device)
        return;
    auto& atlas = rt.atlas;
    if (atlas.device && atlas.device != device)
        release_atlas_gpu_resources(atlas, true);

    ensure_bypass_texture(device, atlas);

    // Fast path: atlas already uploaded on this device and caller does not request reload;
    // skip redundant filesystem path probes during shader creation bursts.
    const bool has_atlas = (atlas.albedo_tex && atlas.normal_tex && atlas.samplers[0] && atlas.device == device);
    if (!allow_reload_existing && has_atlas)
        return;

    char desired_path[kMaxPathLen];
    const bool found_file = resolve_pack_atlas_path(rt.core, desired_path, sizeof(desired_path),
                                                    win_file_exists, nullptr);

    if (has_atlas) {
        if (found_file && atlas.loaded_real && str_eq(atlas.loaded_path, desired_path))
            return;
        if (!found_file && !atlas.loaded_real)
            return;
        release_atlas_gpu_resources(atlas, false);
    }

    if (found_file && load_dtmat_file_to_gpu(device, desired_path, atlas))
        return;
    upload_fallback_atlas(device, atlas);
}

bool build_textures_config_path(char (&path)[1024], bool temporary = false) {
    constexpr char kFile[] = "/settings.textures.toml";
    constexpr char kTmp[] = ".tmp";
    const StockPath* dir = g_settings_dir ? g_settings_dir() : nullptr;
    if (!dir || !dir->data || !dir->length
        || dir->length > sizeof(path) - sizeof(kFile) - sizeof(kTmp)) {
        return false;
    }
    char* end = path;
    for (size_t i = 0; i < dir->length; ++i)
        *end++ = dir->data[i];
    for (char ch : kFile)
        *end++ = ch;
    if (temporary) {
        --end;
        for (char ch : kTmp)
            *end++ = ch;
    }
    return true;
}

void ensure_textures_toggle_loaded(RuntimeState& rt) {
    if (!rt.textures_env_checked) {
        rt.textures_env_checked = 1;
        char env[24];
        zero_bytes(env, sizeof(env));
        const uint32_t len = GetEnvironmentVariableA("DT_TEXTURES", env, sizeof(env));
        if (len > 0 && len < sizeof(env)) {
            bool forced_disabled = false;
            if (parse_textures_env(env, len, forced_disabled)) {
                rt.textures_disabled = forced_disabled ? 1u : 0u;
                rt.textures_env_forced = 1u;
                rt.textures_config_loaded = 1u;
                return;
            }
        }
    }
    if (rt.textures_env_forced || rt.textures_config_loaded)
        return;
    char path[1024];
    if (!build_textures_config_path(path))
        return;
    rt.textures_config_loaded = 1;
    size_t bytes = 0;
    if (auto* raw = static_cast<char*>(sdl_load_file(path, &bytes))) {
        bool parsed_disabled = false;
        if (parse_textures_config(raw, bytes, parsed_disabled))
            rt.textures_disabled = parsed_disabled ? 1u : 0u;
        sdl_free(raw);
    }
}

bool save_textures_config(bool disabled) {
    char path[1024], tmp[1024], content[32];
    const size_t len = serialize_textures_config(disabled, content, sizeof(content));
    return len > 0 && build_textures_config_path(path) && build_textures_config_path(tmp, true)
        && sdl_save_file(tmp, content, len)
        && sdl_rename_path(tmp, path);
}

__attribute__((noinline))
bool save_materials_config_now(const MaterialState& state) {
    if (state.game_dir[0] == '\0')
        return false;
    char cfg_path[kMaxPathLen];
    str_copy(cfg_path, sizeof(cfg_path), state.game_dir);
    if (!str_append(cfg_path, sizeof(cfg_path), "\\dt_materials.toml"))
        return false;
    const size_t n = serialize_materials_config(state, g_cfg_io_buf, sizeof(g_cfg_io_buf));
    if (n == 0)
        return false;
    return win_save_file_atomic(cfg_path, g_cfg_io_buf, n);
}

__attribute__((noinline))
void scan_external_packs(RuntimeState& rt) {
    char probe_path[kMaxPathLen];
    str_copy(probe_path, sizeof(probe_path), rt.core.game_dir);
    if (!str_append(probe_path, sizeof(probe_path), "\\mods\\*"))
        return;
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_wide(probe_path, wpat, kMaxPathLen))
        return;
    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;
    do {
        if ((fd.attributes & kFileAttrDir) == 0)
            continue;
        char dir_id[kMaxIdLen];
        if (!wide_to_utf8(fd.file_name, dir_id, sizeof(dir_id)) || !is_safe_id(dir_id))
            continue;
        if (str_eq(dir_id, "materials") || str_eq(dir_id, "heavy-shaders")
            || str_eq(dir_id, "vehicle-optimization"))
            continue;
        if (is_sibling_mod_disabled(dir_id))
            continue;

        str_copy(probe_path, sizeof(probe_path), rt.core.game_dir);
        const bool has_toml_file = str_append(probe_path, sizeof(probe_path), "\\mods\\")
            && str_append(probe_path, sizeof(probe_path), dir_id)
            && str_append(probe_path, sizeof(probe_path), "\\mod.toml")
            && win_file_exists(probe_path, nullptr);
        size_t manifest_len = 0;
        const bool has_manifest = has_toml_file
            && win_read_text_file(probe_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), manifest_len);
        if (!has_manifest) {
            // Skip native plugin directories (which carry mod.json and no mod.toml) without scanning shaders/.
            str_copy(probe_path, sizeof(probe_path), rt.core.game_dir);
            if (str_append(probe_path, sizeof(probe_path), "\\mods\\")
                && str_append(probe_path, sizeof(probe_path), dir_id)
                && str_append(probe_path, sizeof(probe_path), "\\mod.json")
                && win_file_exists(probe_path, nullptr)) {
                continue;
            }
        }

        str_copy(probe_path, sizeof(probe_path), rt.core.game_dir);
        const bool has_sdir = str_append(probe_path, sizeof(probe_path), "\\mods\\")
            && str_append(probe_path, sizeof(probe_path), dir_id)
            && str_append(probe_path, sizeof(probe_path), "\\shaders");
        const uint32_t shader_count = has_sdir ? win_count_dxil_shaders(probe_path) : 0;

        const bool has_atlas = build_pack_atlas_path(rt.core.game_dir, dir_id, probe_path, sizeof(probe_path))
            && win_file_exists(probe_path, nullptr);

        if (shader_count == 0 && !has_atlas)
            continue;

        PackEntry entry;
        if (!parse_pack_manifest(has_manifest ? g_cfg_io_buf : nullptr, manifest_len, dir_id, entry))
            continue;
        entry.shader_count = shader_count;
        entry.has_shaders = shader_count > 0 ? 1u : 0u;
        entry.has_atlas = has_atlas ? 1u : 0u;
        add_discovered_pack(rt.core, entry);
    } while (FindNextFileW(find, &fd) != 0);
    FindClose(find);
}

__attribute__((noinline))
void scan_packs_and_load_config(RuntimeState& rt) {
    reset_state(rt.core);
    detect_game_dir(rt.core.game_dir, sizeof(rt.core.game_dir));
    str_copy(rt.core.mod_dir, sizeof(rt.core.mod_dir), g_host_mod_dir);

    uint32_t unified_pbr_count = 0;
    uint32_t unified_proc_count = 0;
    if (rt.core.mod_dir[0] != '\0') {
        char probe_path[kMaxPathLen];
        str_copy(probe_path, sizeof(probe_path), rt.core.mod_dir);
        if (str_append(probe_path, sizeof(probe_path), "\\shaders"))
            unified_pbr_count = win_count_dxil_shaders(probe_path);

        str_copy(probe_path, sizeof(probe_path), rt.core.mod_dir);
        if (str_append(probe_path, sizeof(probe_path), "\\shaders_procedural"))
            unified_proc_count = win_count_dxil_shaders(probe_path);

        str_copy(probe_path, sizeof(probe_path), rt.core.mod_dir);
        const bool has_atlas = str_append(probe_path, sizeof(probe_path), "\\materials.dtmat")
            && win_file_exists(probe_path, nullptr);

        rt.core.has_unified_pbr = unified_pbr_count > 0 ? 1u : 0u;
        rt.core.vehicle_inputs = select_vehicle_inputs(rt.core.mod_dir, false, win_file_exists, nullptr);
        rt.core.has_unified_procedural = unified_proc_count > 0 ? 1u : 0u;
        rt.core.has_unified_atlas = has_atlas ? 1u : 0u;
    }

    // Discover any optional external third-party shader packs under <game_dir>/mods/*.
    if (rt.core.game_dir[0] != '\0') {
        scan_external_packs(rt);
        sort_packs_by_priority(rt.core);

        char cfg_path[kMaxPathLen];
        str_copy(cfg_path, sizeof(cfg_path), rt.core.game_dir);
        if (str_append(cfg_path, sizeof(cfg_path), "\\dt_materials.toml")) {
            size_t cfg_len = 0;
            if (win_read_text_file(cfg_path, g_cfg_io_buf, sizeof(g_cfg_io_buf), cfg_len))
                parse_materials_config(g_cfg_io_buf, cfg_len, rt.core);
        }
    }

    char env_pack[64];
    zero_bytes(env_pack, sizeof(env_pack));
    const uint32_t env_len = GetEnvironmentVariableA("DT_MATERIAL_PACK", env_pack, sizeof(env_pack));
    if (env_len > 0 && env_len < sizeof(env_pack)) {
        MaterialPreset env_preset = preset_combined_pbr;
        if ((rt.core.has_unified_pbr || rt.core.has_unified_procedural)
            && parse_preset_token(env_pack, env_preset)) {
            apply_preset(rt.core.toggles, env_preset);
            if (env_preset == preset_off)
                select_active_pack(rt.core, "off");
            rt.core.env_pack_forced = 1u;
        } else if (select_active_pack(rt.core, env_pack)) {
            if (rt.core.has_unified_pbr || rt.core.has_unified_procedural)
                apply_preset(rt.core.toggles, preset_off);
            rt.core.env_pack_forced = 1u;
        }
    }

    rt.core.initialized = 1u;
    refresh_live_snapshot(rt.core.quality_scaling, nullptr);

    char msg[256];
    str_copy(msg, sizeof(msg), "Unified Materials & Shaders ready (");
    str_append_uint(msg, sizeof(msg), unified_pbr_count);
    str_append(msg, sizeof(msg), " PBR, ");
    str_append_uint(msg, sizeof(msg), unified_proc_count);
    str_append(msg, sizeof(msg), " procedural");
    if (rt.core.has_unified_atlas)
        str_append(msg, sizeof(msg), ", 1K atlas");
    if (rt.core.pack_count > 0) {
        str_append(msg, sizeof(msg), ", ");
        str_append_uint(msg, sizeof(msg), rt.core.pack_count);
        str_append(msg, sizeof(msg), " external packs");
    }
    str_append(msg, sizeof(msg), "; preset: ");
    str_append(msg, sizeof(msg), preset_label(detect_preset(rt.core.toggles)));
    str_append(msg, sizeof(msg), ")");
    log_msg(DT_LOG_INFO, msg);
}

void ensure_initialized() {
    if (g_rt.core.magic == kStateMagic && g_rt.core.initialized)
        return;
    scan_packs_and_load_config(g_rt);
}

void perform_safe_frame_boundary_reload(RuntimeState& rt) {
    void* renderer = g_mat_renderer;
    if (!renderer || !g_reload_scene_shaders)
        return;

    void* device = rt.atlas.device;
    if (!device) {
        auto** gpu_ctx = *reinterpret_cast<void***>(static_cast<unsigned char*>(renderer) + g_renderer_gpu_ctx_off);
        if (gpu_ctx)
            device = *gpu_ctx;
    }
    if (device) {
        g_sdl_wait_gpu(device);
        ensure_gpu_atlas_loaded(rt, device, true);
    }

    rt.core.override_hits = 0;
    const bool ok = g_reload_scene_shaders(renderer) != 0;
    rt.core.pending_reload = 0;
    if (ok) {
        rt.core.reload_count++;
        rt.core.last_reload_overrides = rt.core.override_hits;
        char msg[160];
        str_copy(msg, sizeof(msg), "Hot-reloaded scene shaders (");
        str_append_uint(msg, sizeof(msg), rt.core.last_reload_overrides);
        str_append(msg, sizeof(msg), " overrides applied)");
        log_msg(DT_LOG_INFO, msg);
    } else {
        log_msg(DT_LOG_ERROR, "Scene shader hot-reload returned false");
    }
}

void bind_atlas_if_needed(void* pass, void* pipeline) {
    auto& atlas = g_rt.atlas;
    const uint32_t aniso_idx = __atomic_load_n(&g_live_aniso_idx, __ATOMIC_ACQUIRE) & 3u;
    void* chosen_smp = atlas.samplers[aniso_idx] ? atlas.samplers[aniso_idx] : atlas.samplers[0];
    if (!pass || !pipeline || !atlas.albedo_tex || !atlas.normal_tex || !chosen_smp)
        return;
    uint32_t packed = 0;
    if (!atlas.pipelines.lookup(pipeline, packed))
        return;
    const uint32_t first_slot = unpack_sampler_first_slot(packed);
    const uint32_t extra_count = unpack_sampler_extra_count(packed);
    ensure_textures_toggle_loaded(g_rt);
    const bool use_bypass = (g_rt.textures_disabled != 0) && (atlas.bypass_tex != nullptr);
    SdlGpuTextureSamplerBinding bindings[3];
    bindings[0].texture = use_bypass ? atlas.bypass_tex : atlas.albedo_tex;
    bindings[0].sampler = chosen_smp;
    bindings[1].texture = use_bypass ? atlas.bypass_tex : atlas.normal_tex;
    bindings[1].sampler = chosen_smp;
    if (extra_count == 3u) {
        // Never bypass bindings[2] when Textures=Off so optimized vehicles keep smooth baked bevels.
        resolve_vehicle_opt_service();
        void* baked_tex = nullptr;
        void* baked_smp = nullptr;
        if (g_vehicle_opt_svc && atlas.device
            && g_vehicle_opt_svc->get_baked_binding(atlas.device, &baked_tex, &baked_smp) != 0u
            && baked_tex && baked_smp) {
            bindings[2].texture = baked_tex;
            bindings[2].sampler = baked_smp;
        } else {
            bindings[2].texture = atlas.baked_fallback_tex ? atlas.baked_fallback_tex : atlas.bypass_tex;
            bindings[2].sampler = chosen_smp;
        }
        g_sdl_bind_fragment_samplers(pass, first_slot, bindings, 3u);
    } else {
        g_sdl_bind_fragment_samplers(pass, first_slot, bindings, 2u);
    }
    atlas.bind_hits++;
    const uint8_t bind_mode = use_bypass ? 2u : 1u;
    if (g_rt.last_bind_mode != bind_mode) {
        g_rt.last_bind_mode = bind_mode;
        log_msg(DT_LOG_INFO, use_bypass
            ? "Bound bypass texture (Textures=Off)"
            : "Bound 1K GPU material atlas to active scene pipeline (Textures=On)");
    }
}

template <size_t Site>
void WIN_ABI read_shader_hook(void* out_bytes, const StockStdString* stock_path) {
    ensure_initialized();
    auto& state = g_rt.core;
    if (stock_path && stock_path->data) {
        char override_path[kMaxPathLen];
        if (resolve_shader_override(state, stock_path->data, override_path, sizeof(override_path),
                                    win_file_exists, nullptr)) {
            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            state.override_hits++;
            if (!g_rt.logged_first_override) {
                g_rt.logged_first_override = 1u;
                char msg[256];
                str_copy(msg, sizeof(msg), "Shader override active (first hit: ");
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
    if (device && info && info->code && info->code_size >= 32u
        && info->format == kSdlShaderFmtDxil && info->stage == kSdlShaderStageFragment) {
        Psv0Resources psv{};
        if (parse_dxil_psv0_resources(info->code, info->code_size, psv)) {
            SdlGpuShaderCreateInfo mod_info = *info;
            bool modified = false;
            uint32_t extra_count = 0u;
            if (is_supported_extra_samplers(info->num_samplers, psv.space2_samplers, extra_count)) {
                ensure_gpu_atlas_loaded(g_rt, device, false);
                if (extra_count == 3u)
                    ensure_baked_fallback_texture(device, g_rt.atlas);
                mod_info.num_samplers = psv.space2_samplers;
                modified = true;
            }
            if (psv.space3_cbuffers > mod_info.num_uniform_buffers && psv.space3_cbuffers <= 4u) {
                mod_info.num_uniform_buffers = psv.space3_cbuffers;
                modified = true;
            }
            if (modified) {
                void* shader = g_orig_create_shader(device, &mod_info);
                if (shader && extra_count != 0u)
                    register_handle_slot(g_rt.atlas.shaders, shader, pack_sampler_binding(info->num_samplers, extra_count));
                return shader;
            }
        }
    }
    return g_orig_create_shader(device, info);
}

void WIN_ABI release_shader_hook(void* device, void* shader) {
    g_rt.atlas.shaders.remove(shader);
    g_orig_release_shader(device, shader);
}

void* WIN_ABI create_pipeline_hook(void* device, const SdlGpuGraphicsPipelineHead* info) {
    void* pipeline = g_orig_create_pipeline(device, info);
    if (pipeline && info && info->fragment_shader) {
        uint32_t packed = 0;
        if (g_rt.atlas.shaders.lookup(info->fragment_shader, packed))
            register_handle_slot(g_rt.atlas.pipelines, pipeline, packed);
    }
    return pipeline;
}

void WIN_ABI release_pipeline_hook(void* device, void* pipeline) {
    g_rt.atlas.pipelines.remove(pipeline);
    g_orig_release_pipeline(device, pipeline);
}

void* WIN_ABI begin_render_pass_hook(void* cmd, const void* color_targets, uint32_t num_color,
                                     const void* depth_target) {
    if (is_scene_render_pass(num_color, depth_target))
        push_material_params_to_cmd(cmd, false);
    return g_orig_begin_render_pass(cmd, color_targets, num_color, depth_target);
}

void WIN_ABI bind_pipeline_hook(void* pass, void* pipeline) {
    g_orig_bind_pipeline(pass, pipeline);
    bind_atlas_if_needed(pass, pipeline);
}

void WIN_ABI scene_post_hook(void* renderer, void* cmd, const float* view_cb) {
    g_mat_renderer = renderer;
    ensure_initialized();
    refresh_live_snapshot(g_rt.core.quality_scaling, renderer);
    g_orig_scene_post(renderer, cmd, view_cb);
    g_params_cache.reset();
}

void WIN_ABI destroy_device_hook(void* device) {
    auto& atlas = g_rt.atlas;
    if (atlas.device && atlas.device == device)
        release_atlas_gpu_resources(atlas, true);
    atlas.shaders.clear();
    atlas.pipelines.clear();
    __atomic_store_n(&g_params_cache_reset, 1u, __ATOMIC_RELEASE);
    discard_atlas_prefetch();
    if (atlas.device == device)
        atlas.device = nullptr;
    g_orig_destroy_device(device);
}

template <size_t Site>
void WIN_ABI imgui_render_hook() {
    if (g_rt.core.pending_reload)
        perform_safe_frame_boundary_reload(g_rt);
    g_orig_imgui_render[Site]();
}

void auto_enable_textures_if_bypassed() {
    if (g_rt.textures_disabled != 0 && !g_rt.textures_env_forced) {
        g_rt.textures_disabled = 0;
        g_rt.textures_save_failed = save_textures_config(false) ? 0u : 1u;
        log_msg(DT_LOG_INFO, "Auto-enabled Textures=On for selected 1K material option");
    }
}

void make_combo_id(char (&out)[64], const char* prefix, const char* suffix) {
    str_copy(out, sizeof(out), "##DtMat_");
    str_append(out, sizeof(out), prefix);
    str_append(out, sizeof(out), "_");
    str_append(out, sizeof(out), suffix);
}

const char* mode_ui_label(ShaderMode mode, bool allow_procedural) {
    if (mode == mode_pbr)
        return "1K PBR";
    if (mode == mode_procedural && allow_procedural)
        return "Procedural";
    return "Off";
}

void draw_category_row(Point& origin, float width, float row_height, float combo_width,
                       const char* label, const char* id_prefix, const char* id_key,
                       ShaderMode& target_mode, bool allow_procedural, bool allow_pbr) {
    char combo_id[64];
    make_combo_id(combo_id, id_prefix, id_key);
    const char* preview = mode_ui_label(target_mode, allow_procedural);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0, 0);
    g_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_width);
    if (g_ui_begin_combo(combo_id, preview, kComboHeightRegular)) {
        if (g_rt.core.env_pack_forced) {
            g_ui_selectable("Locked by DT_MATERIAL_PACK", false, kSelectableDisabled, {});
        } else {
            if (allow_pbr) {
                const bool sel = (target_mode == mode_pbr);
                if (g_ui_selectable("1K PBR", sel, 0, {})) {
                    if (!sel) {
                        target_mode = mode_pbr;
                        save_materials_config_now(g_rt.core);
                        g_rt.core.pending_reload = 1u;
                    }
                    auto_enable_textures_if_bypassed();
                }
                if (sel)
                    g_ui_default_focus();
            }
            if (allow_procedural) {
                const bool sel = (target_mode == mode_procedural);
                if (g_ui_selectable("Procedural", sel, 0, {}) && !sel) {
                    target_mode = mode_procedural;
                    save_materials_config_now(g_rt.core);
                    g_rt.core.pending_reload = 1u;
                }
                if (sel)
                    g_ui_default_focus();
            }
            const bool is_off = (target_mode == mode_off);
            if (g_ui_selectable("Off", is_off, 0, {}) && !is_off) {
                target_mode = mode_off;
                save_materials_config_now(g_rt.core);
                g_rt.core.pending_reload = 1u;
            }
            if (is_off)
                g_ui_default_focus();
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void draw_material_controls(float row_height, const char* id_prefix, bool show_tuning) {
    ensure_initialized();
    ensure_textures_toggle_loaded(g_rt);

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float toggle_width = width * 0.47f;
    const float preset_width = width * 0.56f;
    const char* on = g_translate("On");
    const char* off = g_translate("Off");

    const bool has_unified = (g_rt.core.has_unified_pbr != 0) || (g_rt.core.has_unified_procedural != 0);
    const int32_t cur_ext = active_pack_index(g_rt.core);
    const bool ext_has_atlas = (cur_ext >= 0) && (g_rt.core.packs[cur_ext].has_atlas != 0);
    const bool pbr_active = (has_unified && any_pbr_enabled(g_rt.core.toggles)) || ext_has_atlas;
    const bool effective_tex_on = (g_rt.textures_disabled == 0) && pbr_active;

    // Row 1: Instant Textures (On/Off) GPU bypass toggle persisted to settings.textures.toml.
    const char* tex_preview = g_rt.textures_env_forced
        ? g_translate(g_rt.textures_disabled ? "Off (launch override)" : "On (launch override)")
        : (effective_tex_on ? on : (g_rt.textures_disabled ? off : "Off (no atlas)"));

    char tex_id[64];
    make_combo_id(tex_id, id_prefix, "Textures");
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, g_translate("Textures"), 0, 0);
    g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(toggle_width);
    if (g_ui_begin_combo(tex_id, tex_preview, kComboHeightRegular)) {
        if (g_rt.textures_env_forced) {
            g_ui_selectable(tex_preview, false, kSelectableDisabled, {});
        } else {
            if (g_ui_selectable(on, effective_tex_on, 0, {}) && !effective_tex_on) {
                if (g_rt.textures_disabled != 0) {
                    g_rt.textures_disabled = 0;
                    g_rt.textures_save_failed = save_textures_config(false) ? 0u : 1u;
                    log_msg(DT_LOG_INFO, "Textures set to On");
                }
                if (!pbr_active && !g_rt.core.env_pack_forced) {
                    if (has_unified && g_rt.core.has_unified_pbr) {
                        apply_preset(g_rt.core.toggles, preset_combined_pbr);
                        save_materials_config_now(g_rt.core);
                        g_rt.core.pending_reload = 1u;
                        log_msg(DT_LOG_INFO, "Auto-selected 1K Combined PBR for Textures=On");
                    } else {
                        const int32_t best = first_atlas_pack_index(g_rt.core);
                        if (best >= 0) {
                            select_active_pack(g_rt.core, g_rt.core.packs[best].id);
                            save_materials_config_now(g_rt.core);
                            g_rt.core.pending_reload = 1u;
                        }
                    }
                }
            }
            if (effective_tex_on)
                g_ui_default_focus();
            if (g_ui_selectable(off, !effective_tex_on, 0, {}) && effective_tex_on) {
                g_rt.textures_disabled = 1;
                g_rt.textures_save_failed = save_textures_config(true) ? 0u : 1u;
                log_msg(DT_LOG_INFO, "Textures set to Off");
            }
            if (!effective_tex_on)
                g_ui_default_focus();
            if (g_rt.textures_save_failed)
                g_ui_selectable(g_translate("Could not save texture setting"), false, kSelectableDisabled, {});
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    if (has_unified) {
        // Row 2: One-click Material Preset selector.
        const MaterialPreset cur_preset = detect_preset(g_rt.core.toggles);
        char preset_preview_buf[80];
        const char* preset_preview = preset_label(cur_preset);
        if (any_pbr_enabled(g_rt.core.toggles) && g_rt.textures_disabled != 0) {
            str_copy(preset_preview_buf, sizeof(preset_preview_buf), preset_preview);
            str_append(preset_preview_buf, sizeof(preset_preview_buf), " (Off)");
            preset_preview = preset_preview_buf;
        }

        char preset_id[64];
        make_combo_id(preset_id, id_prefix, "Preset");
        g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Materials", 0, 0);
        g_ui_set_cursor({origin.x + width - preset_width, origin.y + row_height * 0.09f});
        g_ui_set_item_width(preset_width);
        if (g_ui_begin_combo(preset_id, preset_preview, kComboHeightRegular)) {
            if (g_rt.core.env_pack_forced) {
                g_ui_selectable("Locked by DT_MATERIAL_PACK", false, kSelectableDisabled, {});
            } else {
                constexpr MaterialPreset kPresets[4] = {
                    preset_combined_pbr,
                    preset_vehicles_foliage,
                    preset_procedural,
                    preset_off,
                };
                for (MaterialPreset p : kPresets) {
                    if ((p == preset_combined_pbr || p == preset_vehicles_foliage) && !g_rt.core.has_unified_pbr)
                        continue;
                    if (p == preset_procedural && !g_rt.core.has_unified_procedural)
                        continue;
                    const bool selected = (cur_preset == p);
                    if (g_ui_selectable(preset_label(p), selected, 0, {})) {
                        if (!selected) {
                            apply_preset(g_rt.core.toggles, p);
                            save_materials_config_now(g_rt.core);
                            g_rt.core.pending_reload = 1u;
                        }
                        if (p == preset_combined_pbr || p == preset_vehicles_foliage)
                            auto_enable_textures_if_bypassed();
                    }
                    if (selected)
                        g_ui_default_focus();
                }
            }
            g_ui_end_combo();
        }
        origin.y += row_height;
        g_ui_set_cursor(origin);

        // Rows 3-7: Per-category live shader & material toggles.
        const bool pbr_ok = g_rt.core.has_unified_pbr != 0;
        const bool proc_ok = g_rt.core.has_unified_procedural != 0;
        draw_category_row(origin, width, row_height, toggle_width, "Ground & Terrain", id_prefix, "Terrain",
                          g_rt.core.toggles.terrain, proc_ok, pbr_ok);
        draw_category_row(origin, width, row_height, toggle_width, "Vehicles & Props", id_prefix, "Vehicles",
                          g_rt.core.toggles.vehicles, false, pbr_ok);
        draw_category_row(origin, width, row_height, toggle_width, "Foliage & Trees", id_prefix, "Foliage",
                          g_rt.core.toggles.foliage, false, pbr_ok);
        draw_category_row(origin, width, row_height, toggle_width, "Grass", id_prefix, "Grass",
                          g_rt.core.toggles.grass, false, pbr_ok);
        draw_category_row(origin, width, row_height, toggle_width, "Particles & Soil", id_prefix, "Particles",
                          g_rt.core.toggles.particles, proc_ok, pbr_ok);
    }

    if (show_tuning) {
        // Quality Scaling row in MOD SETTINGS -> MATERIALS & SHADERS (instant 0-reload live switch).
        char qs_id[64];
        make_combo_id(qs_id, id_prefix, "QualityScale");
        g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Quality Scaling", 0, 0);
        g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
        g_ui_set_item_width(toggle_width);
        if (g_ui_begin_combo(qs_id, quality_scaling_label(g_rt.core.quality_scaling), kComboHeightRegular)) {
            constexpr QualityScalingMode kModes[2] = {qs_auto, qs_ultra};
            for (QualityScalingMode m : kModes) {
                const bool sel = (g_rt.core.quality_scaling == m);
                if (g_ui_selectable(quality_scaling_label(m), sel, 0, {}) && !sel) {
                    g_rt.core.quality_scaling = m;
                    save_materials_config_now(g_rt.core);
                    refresh_live_snapshot(m, g_mat_renderer);
                }
                if (sel)
                    g_ui_default_focus();
            }
            g_ui_end_combo();
        }
        origin.y += row_height;
        g_ui_set_cursor(origin);
    }

    if (g_rt.core.pack_count > 0) {
        // External third-party shader pack selector (shown standalone AND alongside unified materials
        // so disabled unified categories or unmatched shader stems can route to an active external pack).
        const int32_t cur = active_pack_index(g_rt.core);
        const char* none_label = has_unified ? "None" : "Off (Stock)";
        const char* pack_preview = (cur >= 0) ? g_rt.core.packs[cur].name : none_label;
        char ext_id[64];
        make_combo_id(ext_id, id_prefix, "External");
        g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f},
                        has_unified ? "External Pack" : "Materials", 0, 0);
        g_ui_set_cursor({origin.x + width - preset_width, origin.y + row_height * 0.09f});
        g_ui_set_item_width(preset_width);
        if (g_ui_begin_combo(ext_id, pack_preview, kComboHeightRegular)) {
            if (g_rt.core.env_pack_forced) {
                g_ui_selectable("Locked by DT_MATERIAL_PACK", false, kSelectableDisabled, {});
            } else {
                for (uint32_t i = 0; i < g_rt.core.pack_count; ++i) {
                    const bool sel = (cur == static_cast<int32_t>(i));
                    if (g_ui_selectable(g_rt.core.packs[i].name, sel, 0, {})) {
                        if (!sel) {
                            select_active_pack(g_rt.core, g_rt.core.packs[i].id);
                            save_materials_config_now(g_rt.core);
                            g_rt.core.pending_reload = 1u;
                        }
                        if (g_rt.core.packs[i].has_atlas)
                            auto_enable_textures_if_bypassed();
                    }
                    if (sel)
                        g_ui_default_focus();
                }
                const bool is_none = (cur < 0);
                if (g_ui_selectable(none_label, is_none, 0, {}) && !is_none) {
                    select_active_pack(g_rt.core, "off");
                    save_materials_config_now(g_rt.core);
                    g_rt.core.pending_reload = 1u;
                }
                if (is_none)
                    g_ui_default_focus();
            }
            g_ui_end_combo();
        }
        origin.y += row_height;
        g_ui_set_cursor(origin);
    }
}

void on_graphics_row(void*, float row_height, void*) {
    draw_material_controls(row_height, "Gfx", false);
}

void on_mod_settings_section(float row_height, void*) {
    draw_material_controls(row_height, "Ms", true);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row))
        return DT_MOD_ERR_INVALID_ARG;
    const MaterialBuildTable* tbl = nullptr;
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
        api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town executable for Materials & Shaders");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    g_renderer_gpu_ctx_off = tbl->renderer_gpu_ctx_off;
    g_off_settings_graphics = tbl->off_settings_graphics;
    g_off_renderer_clods_reach = tbl->off_renderer_clods_reach;
    g_renderer_look_delta = tbl->renderer_look_delta;

    g_host_log = api->log;
    if (DT_HOST_HAS_FIELD(api, read_mod_choice) && api->read_mod_choice)
        g_host_read_mod_choice = api->read_mod_choice;
    if (api->game_dir && api->game_dir[0] != '\0')
        str_copy(g_host_game_dir, sizeof(g_host_game_dir), api->game_dir);
    if (api->mod_dir && api->mod_dir[0] != '\0')
        str_copy(g_host_mod_dir, sizeof(g_host_mod_dir), api->mod_dir);

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;
    g_get_settings = reinterpret_cast<DtGraphicsSettingsFn>(api->resolve_rva(tbl->get_settings_rva));
    g_reload_scene_shaders = reinterpret_cast<ReloadShadersFn>(api->resolve_rva(tbl->reload_scene_shaders));
    g_sdl_acquire_cmdbuf = reinterpret_cast<AcquireCmdBufFn>(api->resolve_rva(0x135BC80u + td));
    g_slot_sdl_submit = static_cast<void* const*>(api->resolve_rva(0x1AE6C28u + sd));
    g_sdl_create_texture = reinterpret_cast<CreateTextureFn>(api->resolve_rva(0x135C1E0u + td));
    g_sdl_release_texture = reinterpret_cast<ReleaseTextureFn>(api->resolve_rva(0x135E940u + td));
    g_sdl_create_sampler = reinterpret_cast<CreateSamplerFn>(api->resolve_rva(0x135C1C0u + td));
    g_sdl_release_sampler = reinterpret_cast<ReleaseSamplerFn>(api->resolve_rva(0x135E920u + td));
    g_sdl_create_transfer = reinterpret_cast<CreateTransferFn>(api->resolve_rva(0x135C1F0u + td));
    g_sdl_map_transfer = reinterpret_cast<MapTransferFn>(api->resolve_rva(0x135E3B0u + td));
    g_sdl_unmap_transfer = reinterpret_cast<UnmapTransferFn>(api->resolve_rva(0x135F800u + td));
    g_sdl_release_transfer = reinterpret_cast<ReleaseTransferFn>(api->resolve_rva(0x135E950u + td));
    g_sdl_begin_copy = reinterpret_cast<BeginCopyFn>(api->resolve_rva(0x135BD70u + td));
    g_sdl_upload_texture = reinterpret_cast<UploadTextureFn>(api->resolve_rva(0x135F8D0u + td));
    g_sdl_end_copy = reinterpret_cast<EndCopyFn>(api->resolve_rva(0x135C610u + td));
    g_sdl_wait_gpu = reinterpret_cast<WaitGpuFn>(api->resolve_rva(0x135F9A0u + td));
    g_sdl_bind_fragment_samplers = reinterpret_cast<BindFragSamplersFn>(api->resolve_rva(0x135BDF0u + td));
    g_sdl_push_fragment_uniform = reinterpret_cast<PushFragUniformFn>(api->resolve_rva(0x135E710u + td));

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

    g_slot_sdl_load_file = static_cast<void* const*>(api->resolve_rva(0x1AE62B8u + sd));
    g_slot_sdl_save_file = static_cast<void* const*>(api->resolve_rva(0x1AE7458u + sd));
    g_slot_sdl_rename_path = static_cast<void* const*>(api->resolve_rva(0x1AE6630u + sd));
    g_slot_sdl_free = static_cast<void* const*>(api->resolve_rva(0x1AE6FC0u + sd));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    // 1. Shader file read redirection (two stock shader-load call sites).
    CHECK_OK(api->hook_call(tbl->read_shader_0, tbl->read_shader_target, reinterpret_cast<void*>(&read_shader_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_shader[0])), "read_shader_0");
    CHECK_OK(api->hook_call(tbl->read_shader_1, tbl->read_shader_target, reinterpret_cast<void*>(&read_shader_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_shader[1])), "read_shader_1");

    // 2. Chainable per-frame renderer capture & live stock-quality/LookConfig snapshot refresh.
    CHECK_OK(api->hook_call(tbl->scene_post_call, tbl->scene_post_target, reinterpret_cast<void*>(&scene_post_hook),
                            reinterpret_cast<void**>(&g_orig_scene_post)), "scene_post");

    // 3. Chainable SDL3 GPU shader/pipeline/pass/device hooks for 1K atlas streaming & live cb3 MaterialParams.
    CHECK_OK(api->hook_sdl_thunk(0x135C1D0u + td, 0x1AE5288u + sd, reinterpret_cast<void*>(&create_shader_hook),
                                 reinterpret_cast<void**>(&g_orig_create_shader)), "create_shader");
    CHECK_OK(api->hook_sdl_thunk(0x135E930u + td, 0x1AE65D8u + sd, reinterpret_cast<void*>(&release_shader_hook),
                                 reinterpret_cast<void**>(&g_orig_release_shader)), "release_shader");
    CHECK_OK(api->hook_sdl_thunk(0x135C1B0u + td, 0x1AE5278u + sd, reinterpret_cast<void*>(&create_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_create_pipeline)), "create_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135E910u + td, 0x1AE65C8u + sd, reinterpret_cast<void*>(&release_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_release_pipeline)), "release_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135BD80u + td, 0x1AE5060u + sd, reinterpret_cast<void*>(&begin_render_pass_hook),
                                 reinterpret_cast<void**>(&g_orig_begin_render_pass)), "begin_render_pass");
    CHECK_OK(api->hook_sdl_thunk(0x135BE20u + td, 0x1AE50B0u + sd, reinterpret_cast<void*>(&bind_pipeline_hook),
                                 reinterpret_cast<void**>(&g_orig_bind_pipeline)), "bind_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd, reinterpret_cast<void*>(&destroy_device_hook),
                                 reinterpret_cast<void**>(&g_orig_destroy_device)), "destroy_device");

    // 4. Chainable ImGui::Render frame-boundary hooks for live shader hot-reload.
    constexpr ImGuiRenderFn kRenderHooks[4] = {
        imgui_render_hook<0>, imgui_render_hook<1>, imgui_render_hook<2>, imgui_render_hook<3>
    };
    for (size_t i = 0; i < 4; ++i) {
        CHECK_OK(api->hook_call(tbl->imgui_render_sites[i], tbl->imgui_render_target, reinterpret_cast<void*>(kRenderHooks[i]),
                                reinterpret_cast<void**>(&g_orig_imgui_render[i])), "imgui_render");
    }

    // 5. Register live toggles in BOTH Settings -> Graphics AND ESC/Main Menu -> MOD SETTINGS,
    //    and connect to "dt.vehicle_opt" v1 after all plugins initialize.
    CHECK_OK(api->register_graphics_row(&on_graphics_row, nullptr), "graphics_row");
    if (api->struct_size >= offsetof(DtHostApi, register_mod_settings_section) + sizeof(api->register_mod_settings_section)
        && api->register_mod_settings_section) {
        api->register_mod_settings_section("MATERIALS & SHADERS", &on_mod_settings_section, nullptr);
    }
    if (DT_HOST_HAS_FIELD(api, query_service) && api->query_service) {
        g_host_query_service = api->query_service;
        if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
            api->register_post_init(&on_post_init, nullptr);
        }
    }

#undef CHECK_OK

    ensure_initialized();
    start_atlas_prefetch();
    api->log(DT_LOG_INFO, kTag, "Dirt Town Materials & Shaders unified plugin initialized");
    return DT_MOD_OK;
}
