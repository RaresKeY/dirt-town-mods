/* Dirt Town Stock Vehicle Optimization — Native Runtime Plugin (vehicle_optimization.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1 (priority 55).
 * Supports Steam App 5275590 Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, and 27140130.
 *
 * Capabilities:
 *   1. Distance-based Multi-LOD + Dynamic Load: chains ReadPackOrFile (LoadDigm,
 *      HashMeshForCoarse, LoadMachineMesh .coarse) AND ExistsPackOrFile (LoadMachineMesh
 *      .coarse) so vehicles lacking stock .coarse still load mod multi-LOD assets.
 *   2. Concatenated Multi-LOD & Legacy v1 Companion UV+Tangent (.dtuv): matches uploaded
 *      mesh VBs by (mesh_vb_bytes, 4 KiB head FNV-1a 64-bit) without rejecting Stock LOD0
 *      vertex[0].color.a == 0xFF, dynamically indexes sibling .dtuv sidecars on load,
 *      uploads companion VBs without GPU pipeline stalls, and auto-grows the fallback
 *      dummy VB up to 1M vertices.
 *   3. DTBK v2 BC7 + v1 RGBA8 Baked Bevel/AO Texture2DArray: streams in <=64 MiB chunks
 *      with 4x4 block-aligned BC7 strides and lazy VRAM allocation (zero atlas VRAM when
 *      disabled), exposed via the backwards-compatible "dt.vehicle_opt" v2 service and
 *      priority-independent standalone +1 shaders.
 *   4. 16-Player Dynamic Adaptive LOD Controller: chainable x64 MeshDraw trampolines count
 *      active vehicle groups in World::draws and adjust Renderer coarse_m / coarse_far_m /
 *      coarse_shadow with deadband + hold-frame hysteresis and a pristine Stock LOD0
 *      safeguard when disabled live.
 *   5. Live MOD SETTINGS -> VEHICLE OPTIMIZATION controls (Enabled, LOD Mode, Baked
 *      Bevels & AO, and live telemetry readout) persisted atomically to dt_vehicle_opt.toml
 *      (overrideable via DT_VEHICLE_OPT and DT_VEHICLE_LOD_MODE).
 */

#include "dt_mod_api.h"
#include "vehicle_opt_core.h"

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    while (i + 8u <= n) {
        uint64_t v;
        __builtin_memcpy_inline(&v, s + i, 8);
        __builtin_memcpy_inline(d + i, &v, 8);
        i += 8u;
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
    while (i + 8u <= n) {
        __builtin_memcpy_inline(d + i, &w, 8);
        i += 8u;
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
__declspec(dllimport) int32_t __stdcall GetFileSizeEx(void*, int64_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall WriteFile(void*, const void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall FindFirstFileExW(const char16_t*, uint32_t, void*, uint32_t, void*, uint32_t);
__declspec(dllimport) int32_t __stdcall FindNextFileW(void*, void*);
__declspec(dllimport) int32_t __stdcall FindClose(void*);
__declspec(dllimport) uint32_t __stdcall GetFileAttributesW(const char16_t*);
__declspec(dllimport) int32_t __stdcall MoveFileExW(const char16_t*, const char16_t*, uint32_t);

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

// Chained MeshDraw trampoline targets (referenced directly by src/lod_trampoline.S).
void* g_orig_mesh_draw_0 = nullptr;
void* g_orig_mesh_draw_1 = nullptr;
void* g_orig_mesh_draw_mirror = nullptr;
void WIN_ABI dt_vopt_mesh_draw_site0();
void WIN_ABI dt_vopt_mesh_draw_site1();
void WIN_ABI dt_vopt_mesh_draw_mirror();
void WIN_ABI dt_vopt_pre_mesh_draw(void* renderer, const void* world, uint32_t site_index, uint8_t is_shadow);
uint8_t WIN_ABI dt_vopt_mirror_pre(void* renderer, const void* world);
void WIN_ABI dt_vopt_mirror_post(void* renderer, uint8_t guard_token);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

} // extern "C"

namespace {

using namespace dt_vopt;

constexpr char kTag[] = "vehicle-opt";
constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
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

// Exact SDL3 3.2+ GPU ABI structs verified against SDL3/SDL_gpu.h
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
    uint32_t load_coarse_exists_site;
    uint32_t exists_pack_or_file_target;
    uint32_t upload_mesh_vb_site;
    uint32_t upload_buffer_target;
    uint32_t mesh_draw_site_0;
    uint32_t mesh_draw_site_1;
    uint32_t mesh_draw_mirror_site;
    uint32_t mesh_draw_target;
    uint32_t off_renderer_is_mirror_pass;
    uint32_t off_renderer_debug_flags;
    uint32_t off_world_draws;
    uint32_t off_renderer_coarse_m;
    uint32_t off_renderer_coarse_far_m;
    uint32_t off_renderer_coarse_shadow;
    uint32_t off_renderer_quality_preset;
    uint32_t read_shader_0;
    uint32_t read_shader_1;
    uint32_t read_shader_target;
    int32_t sdl_thunk_delta;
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
    bool vec_size_abi;
};

constexpr VehicleOptBuildTable kBuild27700264 = {
    0x8EAAAAu, 0xE19DC2u, 0xE42203u, 0x12768F0u,
    0xE421EAu, 0x1276FA0u,
    0xBD47EAu, 0x129F140u,
    0xC00BD7u, 0xBFFFCAu, 0xBF7428u, 0xBE26F0u,
    0xB80u, 0x8D30u, 0x124A0u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x129E637u, 0x129E73Du, 0x129C7D0u,
    -0x51440, 0x665C0u,
    0x12885E0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
    true,
};

constexpr VehicleOptBuildTable kBuild27634278 = {
    0x90E9AAu, 0xE9F772u, 0xECF072u, 0x1358D90u,
    0xECF04Au, 0x13560B0u,
    0xC52619u, 0x1376520u,
    0xC6959Cu, 0xC6919Fu, 0xC506D8u, 0xC40790u,
    0xB80u, 0x8D30u, 0x124D8u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x1378427u, 0x137855Du, 0x1377AD0u,
    0x893A0, 0x1D2B80u,
    0x1369100u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
    true,
};

constexpr VehicleOptBuildTable kBuild27601761 = {
    0x906B6Au, 0xEB9AA2u, 0xEFD979u, 0x1336D50u,
    0xEFD951u, 0x1334070u,
    0xC4C9C9u, 0x13544E0u,
    0xC6392Eu, 0xC6359Bu, 0xC4AA98u, 0xC39810u,
    0xB80u, 0x8D30u, 0x14600u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x13563E7u, 0x135651Du, 0x1355A90u,
    0x67360, 0x1ADB60u,
    0x13470C0u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
    true,
};

constexpr VehicleOptBuildTable kBuild27535554 = {
    0x92AE0Au, 0xF2DD52u, 0xF7D2E9u, 0x13B2D70u,
    0xF7D2C1u, 0x13B0030u,
    0xCAAA89u, 0x13C76A0u,
    0xCBCC84u, 0xCBC5DFu, 0xCA4C58u, 0xC950B0u,
    0xB80u, 0x8D30u, 0x16CB0u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x13C92F7u, 0x13C942Du, 0x13C89A0u,
    0xD9FE0, 0x234FA0u,
    0x13BE380u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
    true,
};

constexpr VehicleOptBuildTable kBuild27366926 = {
    0x8D77EAu, 0xED3282u, 0xF15609u, 0x1336D80u,
    0xF155E1u, 0x1334250u,
    0xC2A52Eu, 0x134AA50u,
    0xC638ACu, 0xC62DB8u, 0xC47AD5u, 0xC373A0u,
    0xB78u, 0x8D30u, 0x165A0u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x134C6A7u, 0x134C7DDu, 0x134BD50u,
    0x615E0, 0x144E80u,
    0x13418B0u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
    false,
};

constexpr VehicleOptBuildTable kBuild27489676 = {
    0x93E3EAu, 0xF6E232u, 0xFAED79u, 0x140EC00u,
    0xFAED51u, 0x140C0D0u,
    0xCAC7EEu, 0x14228D0u,
    0xCE5D97u, 0xCE51B8u, 0xCC9F55u, 0xCB9810u,
    0xB80u, 0x8D30u, 0x169F0u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x1424527u, 0x142465Du, 0x1423BD0u,
    0x139E60, 0x233F80u,
    0x1419730u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
    false,
};

constexpr VehicleOptBuildTable kBuild27427751 = {
    0x93426Au, 0xF5E132u, 0xF9DB79u, 0x13F8FC0u,
    0xF9DB51u, 0x13F6490u,
    0xCA212Eu, 0x140CC90u,
    0xCDBA23u, 0xCDAAB7u, 0xCBF895u, 0xCAF150u,
    0xB78u, 0x8D30u, 0x16950u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x140E8E7u, 0x140EA1Du, 0x140DF90u,
    0x124220, 0x21CF80u,
    0x1403AF0u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
    false,
};

constexpr VehicleOptBuildTable kBuild27397682 = {
    0x926A2Au, 0xF4CB32u, 0xF8A549u, 0x13D76C0u,
    0xF8A521u, 0x13D4B90u,
    0xC927EEu, 0x13EB390u,
    0xCCC0E3u, 0xCCB177u, 0xCAFF55u, 0xC9F810u,
    0xB78u, 0x8D30u, 0x16790u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x13ECFE7u, 0x13ED11Du, 0x13EC690u,
    0x102920, 0x1F9EC0u,
    0x13E21F0u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
    false,
};

constexpr VehicleOptBuildTable kBuild27314317 = {
    0x887C2Au, 0xE76D42u, 0xEB8589u, 0x12CF5C0u,
    0xEB8561u, 0x12CCA90u,
    0xBCE9EEu, 0x12E3810u,
    0xC07D6Cu, 0xC07278u, 0xBEBF95u, 0xBDB860u,
    0xB78u, 0x8D30u, 0x16C20u,
    0x61Cu, 0x62Cu, 0x63Cu, 0x878u,
    0x12E5467u, 0x12E559Du, 0x12E4B10u,
    -0x5C60, 0xDADE0u,
    0x12DA670u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
    false,
};

constexpr VehicleOptBuildTable kBuild27290801 = {
    0x86FE2Au, 0xE69D42u, 0xEAB3D9u, 0x12C0CC0u,
    0xEAB3B1u, 0x12BE190u,
    0xBB6BAEu, 0x12D4F10u,
    0xBEFF2Cu, 0xBEF438u, 0xBD4155u, 0xBC3A20u,
    0xB78u, 0x8D30u, 0x16C00u,
    0x614u, 0x624u, 0x634u, 0x870u,
    0x12D6B67u, 0x12D6C9Du, 0x12D6210u,
    -0x14560, 0xCAE20u,
    0x12CBD70u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
    false,
};

constexpr VehicleOptBuildTable kBuild27267753 = {
    0x836D2Au, 0xE2F2C2u, 0xE705F9u, 0x1281800u,
    0xE705D1u, 0x127ECD0u,
    0xB7CC2Eu, 0x1295990u,
    0xBB5F6Cu, 0xBB5478u, 0xB9A1D5u, 0xB89AA0u,
    0xB78u, 0x8D30u, 0x16BE0u,
    0x614u, 0x624u, 0x634u, 0x870u,
    0x12975E7u, 0x129771Du, 0x1296C90u,
    -0x53AE0, 0x8AE20u,
    0x128C830u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
    false,
};

constexpr VehicleOptBuildTable kBuild27184849 = {
    0x78666Au, 0xEA1582u, 0xEF9E5Au, 0x13431C0u,
    0xEF9E32u, 0x1340690u,
    0xBF6AEEu, 0x13563C0u,
    0xC2A0EBu, 0xC2A7F5u, 0xC11F95u, 0xC02D70u,
    0xB60u, 0x8CF0u, 0x16380u,
    0x614u, 0x624u, 0x634u, 0x870u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0x73200, 0x780E0u,
    0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    false,
};

constexpr VehicleOptBuildTable kBuild27140130 = {
    0x754BAAu, 0xE4B7C2u, 0xEA1E1Au, 0x12D0480u,
    0xEA1DF2u, 0x12CD970u,
    0xBB0F6Eu, 0x12E3580u,
    0xBE376Au, 0xBE3ED5u, 0xBCC685u, 0xBBD230u,
    0xB20u, 0x8C90u, 0x15DF8u,
    0x614u, 0x624u, 0x634u, 0x870u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0, 0x0u,
    0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    false,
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
    uint32_t dummy_uv_verts;
    void* baked_tex;
    void* baked_samplers[4]; // Quality-tiered 2x / 4x / 8x / 16x anisotropy
    void* neutral_tex;
    void* neutral_sampler;
    uint32_t baked_width;
    uint32_t baked_height;
    uint32_t baked_layers;
    uint32_t baked_mips;
    uint32_t baked_format;
    uint8_t initialized;
    uint8_t baked_loaded;
    uint8_t baked_missing;
    HandleMap<kMeshUvMapCap, MeshUvBinding> mesh_uv;
    HandleMap<kShaderMapCap, VsCompanionLayout> vs_shaders;
    HandleMap<kShaderMapCap, uint32_t> baked_fs_shaders;
    HandleMap<kPipelineMapCap, PipelineTrackInfo> pipelines;
    PassBindTracker passes;
};

struct RuntimeState {
    uint8_t initialized;
    uint8_t enabled;
    uint8_t baked_bevels;
    uint8_t env_enabled_forced;
    uint8_t env_lod_forced;
    uint8_t save_failed;
    uint8_t logged_mesh_override;
    uint8_t logged_dtuv_match;
    uint8_t logged_shader_override;
    uint8_t pending_atlas_load;
    DtVehicleLodMode lod_mode;
    uint32_t mesh_redirects;
    uint32_t dtuv_uploads;
    const VehicleOptBuildTable* profile;
    char game_dir[kMaxPathLen];
    char mod_dir[kMaxPathLen];
    DtUvCatalog catalog;
    AdaptiveLodController lod_ctrl;
    GpuState gpu;
};

RuntimeState g_rt{};
SpinLock g_state_lock{0u};
SpinLock g_init_lock{0u};
void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
char g_host_game_dir[kMaxPathLen]{};
char g_host_mod_dir[kMaxPathLen]{};

using ReadPackOrFileFn = uint8_t (WIN_ABI *)(const StockStdString* path, void* out_std_string);
using ExistsPackOrFileFn = uint8_t (WIN_ABI *)(const StockStdString* path);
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
ExistsPackOrFileFn g_orig_exists_coarse = nullptr;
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

__attribute__((noinline))
void* win_open_read_utf8(const char* path) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_utf16(path, wpath, kMaxPathLen))
        return invalid_handle();
    return CreateFileW(wpath, kGenericRead, kFileShareRead, nullptr,
                       kOpenExisting, kFileAttrNormal, nullptr);
}

__attribute__((noinline))
void* win_open_write_utf8(const char* path) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_utf16(path, wpath, kMaxPathLen))
        return invalid_handle();
    return CreateFileW(wpath, kGenericWrite, 0u, nullptr,
                       kCreateAlways, kFileAttrNormal, nullptr);
}

__attribute__((noinline))
bool win_file_exists(const char* path, void*) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_utf16(path, wpath, kMaxPathLen))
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
    if (!utf8_to_utf16(tmp_path, wtmp, kMaxPathLen)
        || !utf8_to_utf16(dst_path, wdst, kMaxPathLen)) {
        return false;
    }
    return MoveFileExW(wtmp, wdst, kMoveReplaceExisting) != 0;
}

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
    if (!utf16_to_utf8(wexe, exe_path, sizeof(exe_path)))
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

VehicleOptConfig snapshot_config_unlocked() {
    VehicleOptConfig cfg{};
    cfg.enabled = (g_rt.enabled != 0u);
    cfg.lod_mode = g_rt.lod_mode;
    cfg.baked_bevels = (g_rt.baked_bevels != 0u);
    return cfg;
}

bool save_config_now(const VehicleOptConfig& cfg) {
    if (g_rt.game_dir[0] == '\0')
        return false;
    char cfg_path[kMaxPathLen];
    str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
    if (!str_append(cfg_path, sizeof(cfg_path), "\\dt_vehicle_opt.toml"))
        return false;
    char content[256];
    const size_t n = serialize_vehicle_opt_config(cfg, content, sizeof(content));
    if (n == 0)
        return false;
    return win_save_file_atomic(cfg_path, content, n);
}

__attribute__((noinline))
bool probe_dtuv_path_unlocked(const char* full_path, DtUvHeader& out_hdr) {
    void* h = win_open_read_utf8(full_path);
    if (h == invalid_handle() || !h)
        return false;
    int64_t fsize = 0;
    uint8_t raw_hdr[kDtUvHeaderBytes];
    const bool ok = GetFileSizeEx(h, &fsize) != 0
        && fsize >= static_cast<int64_t>(kDtUvHeaderBytes)
        && win_read_exact(h, raw_hdr, kDtUvHeaderBytes);
    CloseHandle(h);
    if (!ok)
        return false;
    if (!parse_dtuv_header(raw_hdr, sizeof(raw_hdr), out_hdr))
        return false;
    if (!validate_dtuv_file_size(out_hdr, static_cast<uint64_t>(fsize)))
        return false;
    return true;
}

__attribute__((noinline))
bool index_dtuv_file_locked(const char* full_path) {
    if (!full_path || full_path[0] == '\0')
        return false;
    {
        SpinGuard guard(g_state_lock);
        if (catalog_has_path(g_rt.catalog, full_path))
            return true;
    }
    DtUvHeader hdr{};
    if (!probe_dtuv_path_unlocked(full_path, hdr))
        return false;
    SpinGuard guard(g_state_lock);
    return catalog_add(g_rt.catalog, hdr, full_path) || catalog_has_path(g_rt.catalog, full_path);
}

__attribute__((noinline))
void probe_single_dtuv_file(const char* dir_path, const char* file_name, DtUvCatalog& cat) {
    char full[kMaxPathLen];
    str_copy(full, sizeof(full), dir_path);
    if (!str_append(full, sizeof(full), "\\") || !str_append(full, sizeof(full), file_name))
        return;
    DtUvHeader hdr{};
    if (probe_dtuv_path_unlocked(full, hdr))
        catalog_add(cat, hdr, full);
}

__attribute__((noinline))
void scan_dtuv_directory(const char* dir_path, DtUvCatalog& cat) {
    char pattern[kMaxPathLen];
    str_copy(pattern, sizeof(pattern), dir_path);
    if (!str_append(pattern, sizeof(pattern), "\\*.dtuv"))
        return;
    char16_t wpat[kMaxPathLen];
    if (!utf8_to_utf16(pattern, wpat, kMaxPathLen))
        return;
    Win32FindDataW fd;
    zero_bytes(&fd, sizeof(fd));
    void* find = FindFirstFileExW(wpat, 1u, &fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;
    do {
        if ((fd.attributes & kFileAttrDir) != 0u)
            continue;
        char fname[kMaxNameLen];
        if (!utf16_to_utf8(fd.file_name, fname, sizeof(fname)) || !is_safe_id(fname))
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

    VehicleOptConfig cfg{};
    default_vehicle_opt_config(cfg);

    if (g_rt.game_dir[0] != '\0') {
        char cfg_path[kMaxPathLen];
        str_copy(cfg_path, sizeof(cfg_path), g_rt.game_dir);
        if (str_append(cfg_path, sizeof(cfg_path), "\\dt_vehicle_opt.toml")) {
            char cfg_buf[512];
            size_t cfg_len = 0;
            if (win_read_text_file(cfg_path, cfg_buf, sizeof(cfg_buf), cfg_len))
                parse_vehicle_opt_config(cfg_buf, cfg_len, cfg);
        }
    }

    g_rt.env_enabled_forced = 0u;
    g_rt.env_lod_forced = 0u;
    {
        char env_val[32];
        zero_bytes(env_val, sizeof(env_val));
        const uint32_t env_len = GetEnvironmentVariableA("DT_VEHICLE_OPT", env_val, sizeof(env_val));
        if (env_len > 0u && env_len < sizeof(env_val)) {
            bool parsed = true;
            if (parse_bool_env(env_val, env_len, parsed)) {
                cfg.enabled = parsed;
                g_rt.env_enabled_forced = 1u;
            }
        }
    }
    {
        char env_val[32];
        zero_bytes(env_val, sizeof(env_val));
        const uint32_t env_len = GetEnvironmentVariableA("DT_VEHICLE_LOD_MODE", env_val, sizeof(env_val));
        if (env_len > 0u && env_len < sizeof(env_val)) {
            DtVehicleLodMode parsed = DT_VOPT_LOD_AUTO;
            if (parse_lod_mode_token(env_val, env_len, parsed)) {
                cfg.lod_mode = parsed;
                g_rt.env_lod_forced = 1u;
            }
        }
    }

    g_rt.enabled = cfg.enabled ? 1u : 0u;
    g_rt.lod_mode = cfg.lod_mode;
    g_rt.baked_bevels = cfg.baked_bevels ? 1u : 0u;
    g_rt.lod_ctrl.reset();

    scan_dtuv_catalog(g_rt);

    char msg[256];
    str_copy(msg, sizeof(msg), "Vehicle Optimization ready (");
    str_append(msg, sizeof(msg), g_rt.enabled ? "Enabled" : "Disabled");
    if (g_rt.env_enabled_forced)
        str_append(msg, sizeof(msg), " via DT_VEHICLE_OPT");
    str_append(msg, sizeof(msg), ", LOD=");
    str_append(msg, sizeof(msg), lod_mode_token(g_rt.lod_mode));
    if (g_rt.env_lod_forced)
        str_append(msg, sizeof(msg), " [env]");
    str_append(msg, sizeof(msg), ", Bevels=");
    str_append(msg, sizeof(msg), g_rt.baked_bevels ? "On" : "Off");
    str_append(msg, sizeof(msg), ", ");
    str_append_uint(msg, sizeof(msg), g_rt.catalog.count);
    str_append(msg, sizeof(msg), " .dtuv indexed)");
    log_msg(DT_LOG_INFO, msg);

    __atomic_store_n(&g_rt.initialized, 1u, __ATOMIC_RELEASE);
}

void* create_clamp_linear_sampler(void* device, float max_aniso = 8.0f) {
    SdlGpuSamplerCreateInfo info;
    zero_bytes(&info, sizeof(info));
    info.min_filter = kSdlFilterLinear;
    info.mag_filter = kSdlFilterLinear;
    info.mipmap_mode = kSdlMipLinear;
    info.address_mode_u = kSdlAddrClamp;
    info.address_mode_v = kSdlAddrClamp;
    info.address_mode_w = kSdlAddrClamp;
    info.max_anisotropy = max_aniso;
    info.max_lod = 1000.0f;
    info.enable_anisotropy = (max_aniso > 1.0f) ? 1u : 0u;
    return g_sdl_create_sampler(device, &info);
}

void* select_baked_sampler_locked(const GpuState& gpu) {
    const uint32_t q = (g_rt.lod_ctrl.has_sampled != 0u)
        ? (g_rt.lod_ctrl.last_quality_preset <= 3u ? g_rt.lod_ctrl.last_quality_preset : 3u)
        : 2u;
    if (gpu.baked_samplers[q])
        return gpu.baked_samplers[q];
    for (uint32_t i = 0; i < 4u; ++i) {
        if (gpu.baked_samplers[i])
            return gpu.baked_samplers[i];
    }
    return nullptr;
}

// Zero-stall GPU upload: SDL3 defers transfer-buffer destruction until the submitted copy completes.
void* create_dummy_uv_vb(void* device, uint32_t vert_count) {
    if (!device || vert_count == 0u || vert_count > kMaxMeshVerts)
        return nullptr;
    const uint32_t bytes = vert_count * kUvStrideBytes;
    SdlGpuBufferCreateInfo binfo{kSdlBufferUsageVertex, bytes, 0u};
    void* buf = g_sdl_create_buffer(device, &binfo);
    if (!buf)
        return nullptr;

    SdlGpuTransferBufferCreateInfo tb_info{0u, bytes, 0u};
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
    memset(mapped, 0, bytes);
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
    SdlGpuBufferRegion dst{buf, 0u, bytes};
    g_sdl_upload_buffer(copy, &src, &dst, false);
    g_sdl_end_copy(copy);
    const bool submitted = sdl_submit_raw(cmd);
    g_sdl_release_transfer(device, transfer);
    if (!submitted) {
        g_orig_release_buffer(device, buf);
        return nullptr;
    }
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
    const bool submitted = sdl_submit_raw(cmd);
    g_sdl_release_transfer(device, transfer);
    if (!submitted) {
        g_sdl_release_texture(device, tex);
        return nullptr;
    }
    return tex;
}

bool load_dtbak_to_gpu(void* device, const char* path, void*& out_tex, DtBakHeader& out_hdr) {
    out_tex = nullptr;
    zero_bytes(&out_hdr, sizeof(out_hdr));

    void* h = win_open_read_utf8(path);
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

    const bool bc7 = is_dtbak_bc7(out_hdr.version, out_hdr.format);
    SdlGpuTextureCreateInfo tinfo;
    zero_bytes(&tinfo, sizeof(tinfo));
    tinfo.type = kSdlTexType2DArray;
    tinfo.format = out_hdr.format;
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

    // Batch multiple layers per copy command buffer (up to 64 MiB staging budget) to eliminate
    // per-layer GPU idle stalls while keeping peak staging RAM strictly bounded.
    const uint32_t layers_per_chunk = compute_dtbak_chunk_layers(out_hdr.layers, layer_bytes);
    const uint32_t staging_bytes = layers_per_chunk * layer_bytes;
    SdlGpuTransferBufferCreateInfo tb_info{0u, staging_bytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_texture(device, tex);
        CloseHandle(h);
        return false;
    }

    bool ok = true;
    for (uint32_t start_layer = 0u; start_layer < out_hdr.layers; start_layer += layers_per_chunk) {
        uint32_t chunk_layers = out_hdr.layers - start_layer;
        if (chunk_layers > layers_per_chunk)
            chunk_layers = layers_per_chunk;
        const uint32_t chunk_bytes = chunk_layers * layer_bytes;

        void* mapped = g_sdl_map_transfer(device, transfer, false);
        if (!mapped) {
            ok = false;
            break;
        }
        const bool read_ok = win_read_exact(h, mapped, chunk_bytes);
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
        for (uint32_t cl = 0u; cl < chunk_layers; ++cl) {
            const uint32_t layer = start_layer + cl;
            for (uint32_t mip = 0u; mip < out_hdr.mip_levels; ++mip) {
                uint32_t mw = out_hdr.width >> mip;
                uint32_t mh = out_hdr.height >> mip;
                if (mw == 0u) mw = 1u;
                if (mh == 0u) mh = 1u;
                const uint32_t ppr = dtbak_transfer_stride_texels(mw, bc7);
                const uint32_t rpl = dtbak_transfer_stride_texels(mh, bc7);
                SdlGpuTextureTransferInfo src{transfer, offset, ppr, rpl};
                SdlGpuTextureRegion dst{tex, mip, layer, 0u, 0u, 0u, mw, mh, 1u};
                g_sdl_upload_texture(copy, &src, &dst, false);
                offset += static_cast<uint32_t>(dtbak_mip_bytes(mw, mh, bc7));
            }
        }
        g_sdl_end_copy(copy);
        if (!sdl_submit_raw(cmd)) {
            ok = false;
            break;
        }
        // Wait ONLY before recycling the same staging buffer for a subsequent chunk;
        // single-chunk atlases (<= 64 MiB) incur zero GPU idle stalls.
        if (start_layer + chunk_layers < out_hdr.layers)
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

__attribute__((noinline))
void release_all_gpu_resources_for_device(void* target_device) {
    void* old_dev = nullptr;
    void* old_dummy = nullptr;
    void* old_baked_tex = nullptr;
    void* old_baked_smps[4]{};
    void* old_neutral_tex = nullptr;
    void* old_neutral_smp = nullptr;

    // Drain owned companion UV VBs in small stack batches (512 B) to stay well under 3 KiB frames.
    while (true) {
        void* batch[64];
        uint32_t batch_n = 0u;
        {
            SpinGuard guard(g_state_lock);
            auto& gpu = g_rt.gpu;
            if (!gpu.device || (target_device && gpu.device != target_device))
                break;
            old_dev = gpu.device;
            for (uint32_t i = 0; i < kMeshUvMapCap && batch_n < 64u; ++i) {
                if (gpu.mesh_uv.entries[i].active) {
                    if (gpu.mesh_uv.entries[i].value.owned_by_vopt != 0u && gpu.mesh_uv.entries[i].value.uv_vb)
                        batch[batch_n++] = gpu.mesh_uv.entries[i].value.uv_vb;
                    gpu.mesh_uv.entries[i].value.uv_vb = nullptr;
                    gpu.mesh_uv.entries[i].value.owned_by_vopt = 0u;
                }
            }
        }
        if (batch_n == 0u)
            break;
        for (uint32_t i = 0; i < batch_n; ++i)
            g_orig_release_buffer(old_dev, batch[i]);
    }

    {
        SpinGuard guard(g_state_lock);
        auto& gpu = g_rt.gpu;
        if (!gpu.device || (target_device && gpu.device != target_device))
            return;
        old_dev = gpu.device;
        old_dummy = gpu.dummy_uv_vb;
        old_baked_tex = gpu.baked_tex;
        for (uint32_t i = 0; i < 4u; ++i) {
            old_baked_smps[i] = gpu.baked_samplers[i];
            gpu.baked_samplers[i] = nullptr;
        }
        old_neutral_tex = gpu.neutral_tex;
        old_neutral_smp = gpu.neutral_sampler;

        gpu.device = nullptr;
        gpu.dummy_uv_vb = nullptr;
        gpu.dummy_uv_verts = 0u;
        gpu.baked_tex = nullptr;
        gpu.neutral_tex = nullptr;
        gpu.neutral_sampler = nullptr;
        gpu.baked_width = 0u;
        gpu.baked_height = 0u;
        gpu.baked_layers = 0u;
        gpu.baked_mips = 0u;
        gpu.baked_format = 0u;
        gpu.initialized = 0u;
        gpu.baked_loaded = 0u;
        gpu.baked_missing = 0u;
        gpu.mesh_uv.clear();
        gpu.vs_shaders.clear();
        gpu.baked_fs_shaders.clear();
        gpu.pipelines.clear();
        gpu.passes.clear();
    }

    if (old_dev) {
        if (old_dummy)
            g_orig_release_buffer(old_dev, old_dummy);
        if (old_baked_tex)
            g_sdl_release_texture(old_dev, old_baked_tex);
        for (uint32_t i = 0; i < 4u; ++i) {
            if (old_baked_smps[i])
                g_sdl_release_sampler(old_dev, old_baked_smps[i]);
        }
        if (old_neutral_tex)
            g_sdl_release_texture(old_dev, old_neutral_tex);
        if (old_neutral_smp)
            g_sdl_release_sampler(old_dev, old_neutral_smp);
    }
}

void ensure_baked_atlas_loaded(void* device) {
    if (!device)
        return;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.enabled == 0u || g_rt.baked_bevels == 0u)
            return;
        if (g_rt.gpu.device != device || g_rt.gpu.initialized == 0u)
            return;
        if (g_rt.gpu.baked_loaded != 0u || g_rt.gpu.baked_missing != 0u)
            return;
    }

    SpinGuard init_guard(g_init_lock);
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.enabled == 0u || g_rt.baked_bevels == 0u)
            return;
        if (g_rt.gpu.device != device || g_rt.gpu.initialized == 0u)
            return;
        if (g_rt.gpu.baked_loaded != 0u || g_rt.gpu.baked_missing != 0u)
            return;
    }

    void* baked_tex = nullptr;
    void* baked_smps[4]{};
    DtBakHeader hdr{};
    char atlas_path[kMaxPathLen];
    if (resolve_baked_atlas_path(g_rt.mod_dir, g_rt.game_dir, atlas_path, sizeof(atlas_path),
                                 win_file_exists, nullptr)) {
        if (load_dtbak_to_gpu(device, atlas_path, baked_tex, hdr)) {
            constexpr float kAniso[4] = {2.0f, 4.0f, 8.0f, 16.0f};
            bool all_ok = true;
            for (uint32_t i = 0; i < 4u; ++i) {
                baked_smps[i] = create_clamp_linear_sampler(device, kAniso[i]);
                if (!baked_smps[i])
                    all_ok = false;
            }
            if (!all_ok) {
                for (uint32_t i = 0; i < 4u; ++i) {
                    if (baked_smps[i]) {
                        g_sdl_release_sampler(device, baked_smps[i]);
                        baked_smps[i] = nullptr;
                    }
                }
                g_sdl_release_texture(device, baked_tex);
                baked_tex = nullptr;
            }
        }
    }

    bool attached = false;
    {
        SpinGuard guard(g_state_lock);
        auto& gpu = g_rt.gpu;
        if (gpu.device == device && gpu.initialized != 0u && gpu.baked_loaded == 0u) {
            if (baked_tex && baked_smps[0]) {
                gpu.baked_tex = baked_tex;
                for (uint32_t i = 0; i < 4u; ++i)
                    gpu.baked_samplers[i] = baked_smps[i];
                gpu.baked_loaded = 1u;
                gpu.baked_width = hdr.width;
                gpu.baked_height = hdr.height;
                gpu.baked_layers = hdr.layers;
                gpu.baked_mips = hdr.mip_levels;
                gpu.baked_format = hdr.format;
                attached = true;
            } else {
                gpu.baked_missing = 1u;
            }
        }
    }

    if (!attached) {
        if (baked_tex)
            g_sdl_release_texture(device, baked_tex);
        for (uint32_t i = 0; i < 4u; ++i) {
            if (baked_smps[i])
                g_sdl_release_sampler(device, baked_smps[i]);
        }
    }

    if (attached) {
        char msg[224];
        str_copy(msg, sizeof(msg), "Uploaded vehicles_baked.dtbak (");
        str_append_uint(msg, sizeof(msg), hdr.width);
        str_append(msg, sizeof(msg), "x");
        str_append_uint(msg, sizeof(msg), hdr.height);
        str_append(msg, sizeof(msg), " x ");
        str_append_uint(msg, sizeof(msg), hdr.layers);
        str_append(msg, sizeof(msg), " layers, ");
        str_append_uint(msg, sizeof(msg), hdr.mip_levels);
        str_append(msg, sizeof(msg), is_dtbak_bc7(hdr.version, hdr.format) ? " mips, BC7)" : " mips, RGBA8)");
        log_msg(DT_LOG_INFO, msg);
    } else if (!baked_tex) {
        log_msg(DT_LOG_INFO, "vehicles_baked.dtbak absent; neutral 1x1x1 (128,128,255,0) fallback active");
    }
}

void ensure_gpu_resources(void* device, bool allow_baked_atlas = true) {
    if (!device)
        return;
    ensure_initialized();
    bool need_base = false;
    bool need_atlas = false;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device != device || g_rt.gpu.initialized == 0u) {
            need_base = true;
        } else if (allow_baked_atlas && g_rt.enabled != 0u && g_rt.baked_bevels != 0u
                   && g_rt.gpu.baked_loaded == 0u && g_rt.gpu.baked_missing == 0u) {
            need_atlas = true;
        }
    }

    if (need_base) {
        SpinGuard init_guard(g_init_lock);
        void* prev_dev = nullptr;
        bool still_need_base = false;
        {
            SpinGuard guard(g_state_lock);
            if (g_rt.gpu.device != device || g_rt.gpu.initialized == 0u) {
                prev_dev = g_rt.gpu.device;
                still_need_base = true;
            }
        }
        if (still_need_base) {
            if (prev_dev && prev_dev != device)
                release_all_gpu_resources_for_device(prev_dev);

            void* dummy_vb = create_dummy_uv_vb(device, kInitialDummyUvVerts);
            void* neutral_tex = create_neutral_baked_texture(device);
            void* neutral_smp = create_clamp_linear_sampler(device);

            {
                SpinGuard guard(g_state_lock);
                auto& gpu = g_rt.gpu;
                gpu.device = device;
                gpu.dummy_uv_vb = dummy_vb;
                gpu.dummy_uv_verts = dummy_vb ? kInitialDummyUvVerts : 0u;
                gpu.neutral_tex = neutral_tex;
                gpu.neutral_sampler = neutral_smp;
                gpu.initialized = 1u;
            }
            need_atlas = allow_baked_atlas;
        }
    }

    // Only allocate baked atlas VRAM when enabled && baked_bevels are active.
    if (need_atlas && g_rt.enabled != 0u && g_rt.baked_bevels != 0u)
        ensure_baked_atlas_loaded(device);
}

void ensure_dummy_uv_capacity(void* device, uint32_t needed_verts) {
    if (!device || needed_verts == 0u)
        return;
    uint32_t cur_verts = 0u;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device != device || g_rt.gpu.initialized == 0u)
            return;
        cur_verts = g_rt.gpu.dummy_uv_verts;
    }
    const uint32_t target_verts = compute_required_dummy_verts(cur_verts, needed_verts);
    if (target_verts <= cur_verts)
        return;

    SpinGuard init_guard(g_init_lock);
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device != device || g_rt.gpu.dummy_uv_verts >= target_verts)
            return;
    }

    void* new_dummy = create_dummy_uv_vb(device, target_verts);
    if (!new_dummy)
        return;

    void* old_dummy = nullptr;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device && g_rt.gpu.dummy_uv_verts < target_verts) {
            old_dummy = g_rt.gpu.dummy_uv_vb;
            g_rt.gpu.dummy_uv_vb = new_dummy;
            g_rt.gpu.dummy_uv_verts = target_verts;
            new_dummy = nullptr;
        }
    }
    if (new_dummy)
        g_orig_release_buffer(device, new_dummy);
    if (old_dummy)
        g_orig_release_buffer(device, old_dummy);
}

void* upload_dtuv_file_to_gpu(void* device, const char* file_path, uint32_t expected_verts,
                              uint32_t& out_vertex_count) {
    out_vertex_count = 0u;
    if (!device || !file_path || file_path[0] == '\0')
        return nullptr;

    void* h = win_open_read_utf8(file_path);
    if (h == invalid_handle() || !h)
        return nullptr;

    int64_t fsize = 0;
    uint8_t raw_hdr[kDtUvHeaderBytes];
    DtUvHeader hdr{};
    const bool hdr_ok = GetFileSizeEx(h, &fsize) != 0
        && win_read_exact(h, raw_hdr, kDtUvHeaderBytes)
        && parse_dtuv_header(raw_hdr, sizeof(raw_hdr), hdr)
        && validate_dtuv_file_size(hdr, static_cast<uint64_t>(fsize))
        && (expected_verts == 0u || hdr.vertex_count == expected_verts);
    if (!hdr_ok) {
        CloseHandle(h);
        return nullptr;
    }

    const uint32_t payload_bytes = hdr.vertex_count * kUvStrideBytes;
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
    const bool submitted = sdl_submit_raw(cmd);
    g_sdl_release_transfer(device, transfer);
    if (!submitted) {
        g_orig_release_buffer(device, uv_vb);
        return nullptr;
    }
    out_vertex_count = hdr.vertex_count;
    return uv_vb;
}

uint32_t service_get_baked_binding(void* device, void** out_tex, void** out_sampler) {
    if (!device || !out_tex || !out_sampler)
        return 0u;
    *out_tex = nullptr;
    *out_sampler = nullptr;

    // Hot path: called inside render passes by materials.dll; never block or upload multi-chunk
    // textures here. If lazy atlas load is needed, defer to the next render-pass boundary.
    bool need_base = false;
    {
        SpinGuard guard(g_state_lock);
        const auto& gpu = g_rt.gpu;
        if (gpu.device == device && gpu.initialized != 0u) {
            if (g_rt.enabled != 0u && g_rt.baked_bevels != 0u) {
                void* smp = select_baked_sampler_locked(gpu);
                if (gpu.baked_tex && smp) {
                    *out_tex = gpu.baked_tex;
                    *out_sampler = smp;
                    return 1u;
                }
                if (gpu.baked_loaded == 0u && gpu.baked_missing == 0u)
                    __atomic_store_n(&g_rt.pending_atlas_load, 1u, __ATOMIC_RELEASE);
            }
            if (gpu.neutral_tex && gpu.neutral_sampler) {
                *out_tex = gpu.neutral_tex;
                *out_sampler = gpu.neutral_sampler;
                return 1u;
            }
            return 0u;
        }
        need_base = true;
    }

    if (need_base)
        ensure_gpu_resources(device, false);

    SpinGuard guard(g_state_lock);
    const auto& gpu = g_rt.gpu;
    if (gpu.device != device)
        return 0u;
    if (g_rt.enabled != 0u && g_rt.baked_bevels != 0u) {
        void* smp = select_baked_sampler_locked(gpu);
        if (gpu.baked_tex && smp) {
            *out_tex = gpu.baked_tex;
            *out_sampler = smp;
            return 1u;
        }
        if (gpu.baked_loaded == 0u && gpu.baked_missing == 0u)
            __atomic_store_n(&g_rt.pending_atlas_load, 1u, __ATOMIC_RELEASE);
    }
    if (gpu.neutral_tex && gpu.neutral_sampler) {
        *out_tex = gpu.neutral_tex;
        *out_sampler = gpu.neutral_sampler;
        return 1u;
    }
    return 0u;
}

uint8_t service_register_dynamic_uv(void* device, void* mesh_vb, void* uv_vb,
                                    uint32_t vertex_count, const char* dtuv_path_utf8) {
    ensure_initialized();

    // Mode 1: catalog-only dynamic .dtuv indexing (no mesh_vb yet).
    if (!mesh_vb) {
        if (!dtuv_path_utf8 || dtuv_path_utf8[0] == '\0')
            return 0u;
        return index_dtuv_file_locked(dtuv_path_utf8) ? 1u : 0u;
    }

    // Mode 2: bind caller-owned companion UV+tangent VB directly.
    if (uv_vb) {
        if (vertex_count == 0u || vertex_count > kMaxMeshVerts)
            return 0u;
        if (device) {
            ensure_gpu_resources(device, false);
            ensure_dummy_uv_capacity(device, vertex_count);
        }
        MeshUvBinding prev{};
        bool had_prev = false;
        bool stored = false;
        void* release_dev = nullptr;
        {
            SpinGuard guard(g_state_lock);
            stored = g_rt.gpu.mesh_uv.insert(mesh_vb, {uv_vb, vertex_count, 0u, {0u, 0u, 0u}}, &prev, &had_prev);
            release_dev = device ? device : g_rt.gpu.device;
        }
        if (!stored)
            return 0u;
        if (had_prev && prev.owned_by_vopt != 0u && prev.uv_vb && prev.uv_vb != uv_vb && release_dev)
            g_orig_release_buffer(release_dev, prev.uv_vb);
        return 1u;
    }

    // Mode 3: upload .dtuv file on demand and bind owned companion VB to mesh_vb.
    if (!device || !dtuv_path_utf8 || dtuv_path_utf8[0] == '\0')
        return 0u;
    ensure_gpu_resources(device, true);
    uint32_t uploaded_verts = 0u;
    void* owned_uv = upload_dtuv_file_to_gpu(device, dtuv_path_utf8, vertex_count, uploaded_verts);
    if (!owned_uv || uploaded_verts == 0u)
        return 0u;
    ensure_dummy_uv_capacity(device, uploaded_verts);

    MeshUvBinding prev{};
    bool had_prev = false;
    bool stored = false;
    {
        SpinGuard guard(g_state_lock);
        stored = g_rt.gpu.mesh_uv.insert(mesh_vb, {owned_uv, uploaded_verts, 1u, {0u, 0u, 0u}}, &prev, &had_prev);
    }
    if (!stored) {
        g_orig_release_buffer(device, owned_uv);
        return 0u;
    }
    if (had_prev && prev.owned_by_vopt != 0u && prev.uv_vb && prev.uv_vb != owned_uv)
        g_orig_release_buffer(device, prev.uv_vb);
    return 1u;
}

uint8_t service_unregister_dynamic_uv(void* device, void* mesh_vb) {
    if (!mesh_vb)
        return 0u;
    MeshUvBinding removed{};
    bool found = false;
    void* release_dev = nullptr;
    {
        SpinGuard guard(g_state_lock);
        found = g_rt.gpu.mesh_uv.remove(mesh_vb, &removed);
        g_rt.gpu.passes.on_release_buffer(mesh_vb);
        release_dev = device ? device : g_rt.gpu.device;
    }
    if (!found)
        return 0u;
    if (removed.owned_by_vopt != 0u && removed.uv_vb && release_dev)
        g_orig_release_buffer(release_dev, removed.uv_vb);
    return 1u;
}

uint8_t service_get_lod_distances(DtVehicleOptLodDistances* out_distances) {
    if (!out_distances)
        return 0u;
    ensure_initialized();
    SpinGuard guard(g_state_lock);
    *out_distances = g_rt.lod_ctrl.current_distances();
    return 1u;
}

uint8_t service_get_lod_stats(DtVehicleOptStats* out_stats) {
    if (!out_stats)
        return 0u;
    ensure_initialized();
    DtVehicleOptStats s{};
    {
        SpinGuard guard(g_state_lock);
        const DtVehicleOptLodDistances d = g_rt.lod_ctrl.current_distances();
        s.struct_size = sizeof(DtVehicleOptStats);
        s.enabled = g_rt.enabled;
        s.lod_mode = static_cast<uint32_t>(g_rt.lod_mode);
        s.baked_bevels = g_rt.baked_bevels;
        s.active_vehicles = g_rt.lod_ctrl.last_active_vehicles;
        s.adaptive_tier = d.tier;
        s.quality_preset = g_rt.lod_ctrl.last_quality_preset;
        s.catalog_entries = g_rt.catalog.count;
        s.dynamic_uv_bindings = g_rt.gpu.mesh_uv.count;
        s.atlas_format = g_rt.gpu.baked_loaded ? g_rt.gpu.baked_format : 0u;
        s.atlas_layers = g_rt.gpu.baked_loaded ? g_rt.gpu.baked_layers : 0u;
        s.dummy_uv_verts = g_rt.gpu.dummy_uv_verts;
        s.coarse_m = d.coarse_m;
        s.coarse_far_m = d.coarse_far_m;
        s.coarse_shadow = d.coarse_shadow;
        s.reserved0 = 0u;
    }
    *out_stats = s;
    return 1u;
}

const DtVehicleOptService g_service = {
    DT_VEHICLE_OPT_ABI_VERSION,
    sizeof(DtVehicleOptService),
    &service_get_baked_binding,
    &service_register_dynamic_uv,
    &service_unregister_dynamic_uv,
    &service_get_lod_distances,
    &service_get_lod_stats,
};

uint8_t WIN_ABI exists_coarse_hook(const StockStdString* stock_path) {
    ensure_initialized();
    if (g_rt.enabled != 0u && stock_path && stock_path->data && stock_path->length > 0) {
        char override_path[kMaxPathLen];
        if (resolve_machine_asset_override(g_rt.mod_dir, stock_path->data, override_path,
                                           sizeof(override_path), win_file_exists, nullptr)) {
            return 1u;
        }
    }
    return g_orig_exists_coarse(stock_path);
}

template <size_t Site>
uint8_t WIN_ABI read_pack_hook(const StockStdString* stock_path, void* out_std_string) {
    ensure_initialized();
    if (g_rt.enabled != 0u && stock_path && stock_path->data && stock_path->length > 0) {
        char override_path[kMaxPathLen];
        if (resolve_machine_asset_override(g_rt.mod_dir, stock_path->data, override_path,
                                           sizeof(override_path), win_file_exists, nullptr)) {
            // Dynamically index sibling .dtuv before UploadMeshToGPU if added after startup.
            char dtuv_path[kMaxPathLen];
            if (derive_sibling_dtuv_path(override_path, dtuv_path, sizeof(dtuv_path)))
                index_dtuv_file_locked(dtuv_path);

            StockStdString fake;
            fake.data = override_path;
            fake.length = str_len(override_path);
            zero_bytes(fake.inline_buf, sizeof(fake.inline_buf));
            const uint8_t ok = g_orig_read_pack[Site](&fake, out_std_string);
            if (ok != 0u) {
                __atomic_add_fetch(&g_rt.mesh_redirects, 1u, __ATOMIC_RELAXED);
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
    if (!gpu_ctx || !gpu_buffer || !src_ptr || offset != 0u)
        return;

    void* device = *static_cast<void* const*>(gpu_ctx);
    if (!device)
        return;

    // Auto-grow fallback dummy VB whenever a larger concatenated or custom mesh uploads so
    // non-matched draws or live-disabled fallbacks can never read past dummy_uv_vb.
    if (byte_size >= kVertexStrideBytes && (byte_size % kVertexStrideBytes) == 0u) {
        const uint64_t vc64 = byte_size / kVertexStrideBytes;
        if (vc64 > kInitialDummyUvVerts && vc64 <= kMaxMeshVerts) {
            ensure_gpu_resources(device, false);
            ensure_dummy_uv_capacity(device, static_cast<uint32_t>(vc64));
        }
    }

    if (g_rt.enabled == 0u)
        return;

    DtUvCatalogEntry matched{};
    bool found = false;
    {
        SpinGuard guard(g_state_lock);
        const DtUvCatalogEntry* entry = catalog_match_vb(
            g_rt.catalog, static_cast<const uint8_t*>(src_ptr), byte_size);
        if (entry) {
            matched = *entry;
            found = true;
        }
    }
    if (!found)
        return;

    ensure_gpu_resources(device, true);
    ensure_dummy_uv_capacity(device, matched.vertex_count);

    uint32_t uploaded_verts = 0u;
    void* uv_vb = upload_dtuv_file_to_gpu(device, matched.file_path, matched.vertex_count, uploaded_verts);
    if (!uv_vb)
        return;

    MeshUvBinding prev{};
    bool had_prev = false;
    bool stored = false;
    {
        SpinGuard guard(g_state_lock);
        stored = g_rt.gpu.mesh_uv.insert(gpu_buffer, {uv_vb, uploaded_verts, 1u, {0u, 0u, 0u}}, &prev, &had_prev);
    }
    if (!stored) {
        g_orig_release_buffer(device, uv_vb);
        log_msg(DT_LOG_WARN, "Companion mesh_vb->uv_vb table full (256 entries); skipped sidecar");
        return;
    }
    if (had_prev && prev.owned_by_vopt != 0u && prev.uv_vb && prev.uv_vb != uv_vb)
        g_orig_release_buffer(device, prev.uv_vb);

    __atomic_add_fetch(&g_rt.dtuv_uploads, 1u, __ATOMIC_RELAXED);
    if (!g_rt.logged_dtuv_match) {
        g_rt.logged_dtuv_match = 1u;
        char msg[192];
        str_copy(msg, sizeof(msg), "Uploaded companion .dtuv stream (layer ");
        str_append_uint(msg, sizeof(msg), matched.layer_id);
        str_append(msg, sizeof(msg), ", ");
        str_append_uint(msg, sizeof(msg), uploaded_verts);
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
                ensure_gpu_resources(device, true);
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
                    // Preload baked texture array outside render passes when enabled for Materials +3 shaders.
                    ensure_gpu_resources(device, true);
                } else if (dxil_samplers == info->num_samplers + 1u) {
                    // Standalone baked-only shader (+1 space2 sampler): bump sampler count & track binding slot.
                    ensure_gpu_resources(device, true);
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
    // Fulfill deferred baked-atlas upload safely BEFORE opening the render pass.
    if (__atomic_load_n(&g_rt.pending_atlas_load, __ATOMIC_ACQUIRE) != 0u) {
        __atomic_store_n(&g_rt.pending_atlas_load, 0u, __ATOMIC_RELEASE);
        void* dev = nullptr;
        {
            SpinGuard guard(g_state_lock);
            dev = g_rt.gpu.device;
        }
        if (dev)
            ensure_baked_atlas_loaded(dev);
    }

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

    CompanionBindDecision vb_dec{false, 0u, nullptr, 0u, {false, nullptr, 0u}};
    bool bind_baked = false;
    uint32_t baked_slot = 0u;
    void* baked_tex = nullptr;
    void* baked_smp = nullptr;

    {
        SpinGuard guard(g_state_lock);
        PipelineTrackInfo info{0u, 0u, 0u, {0u, 0u, 0u}};
        const bool tracked = pipeline ? g_rt.gpu.pipelines.lookup(pipeline, info) : false;
        const bool use_baked = (g_rt.enabled != 0u && g_rt.baked_bevels != 0u);
        vb_dec = g_rt.gpu.passes.on_bind_pipeline(
            pass, tracked ? info.companion_slot : 0u,
            g_rt.gpu.mesh_uv, g_rt.gpu.dummy_uv_vb, use_baked);
        if (tracked && info.has_baked_fs != 0u) {
            baked_slot = info.baked_slot;
            void* smp = select_baked_sampler_locked(g_rt.gpu);
            if (use_baked && g_rt.gpu.baked_tex && smp) {
                baked_tex = g_rt.gpu.baked_tex;
                baked_smp = smp;
                bind_baked = true;
            } else if (g_rt.gpu.neutral_tex && g_rt.gpu.neutral_sampler) {
                baked_tex = g_rt.gpu.neutral_tex;
                baked_smp = g_rt.gpu.neutral_sampler;
                bind_baked = true;
            }
        }
    }

    if (vb_dec.restore_slot1.should_restore) {
        SdlGpuBufferBinding restore_binding{vb_dec.restore_slot1.buffer, vb_dec.restore_slot1.offset};
        g_orig_bind_vertex_buffers(pass, 1u, &restore_binding, 1u);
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
    if (!pass || !bindings || num_bindings == 0u || first_slot > 1u)
        return;

    const bool touches_slot0 = (first_slot == 0u);
    const bool touches_slot1 = (first_slot <= 1u && (first_slot + num_bindings) > 1u);
    if (!touches_slot0 && !touches_slot1)
        return;

    CompanionBindDecision vb_dec{false, 0u, nullptr, 0u, {false, nullptr, 0u}};
    {
        SpinGuard guard(g_state_lock);
        // Record game slot-1 VB (e.g. part_vs mesh_prims) before any mesh_vs slot-1 companion
        // bind so combined BindVertexBuffers(0, 2, ...) preserves slot1_vb for later restore.
        if (touches_slot1) {
            const auto& b1 = bindings[1u - first_slot];
            g_rt.gpu.passes.on_bind_slot1_vb(pass, b1.buffer, b1.offset);
        }
        if (touches_slot0) {
            const bool use_baked = (g_rt.enabled != 0u && g_rt.baked_bevels != 0u);
            vb_dec = g_rt.gpu.passes.on_bind_slot0_vb(
                pass, bindings[0].buffer, bindings[0].offset,
                g_rt.gpu.mesh_uv, g_rt.gpu.dummy_uv_vb, use_baked);
        }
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
        if (g_rt.gpu.mesh_uv.remove(buffer, &removed) && removed.owned_by_vopt != 0u)
            companion = removed.uv_vb;
        // Cleanly evict any entries referencing a caller-owned uv_vb that is being released
        // so HandleMap::count never leaks zombie slots.
        remove_entries_by_uv_vb(g_rt.gpu.mesh_uv, buffer);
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

void apply_lod_table_if_changed(uint8_t* renderer_bytes, const LodTableValues& vals) {
    auto* cm = reinterpret_cast<float*>(renderer_bytes + g_rt.profile->off_renderer_coarse_m);
    auto* cf = reinterpret_cast<float*>(renderer_bytes + g_rt.profile->off_renderer_coarse_far_m);
    auto* cs = reinterpret_cast<int32_t*>(renderer_bytes + g_rt.profile->off_renderer_coarse_shadow);
    for (uint32_t i = 0; i < 4u; ++i) {
        if (cm[i] != vals.coarse_m[i])
            cm[i] = vals.coarse_m[i];
        if (cf[i] != vals.coarse_far_m[i])
            cf[i] = vals.coarse_far_m[i];
        if (cs[i] != vals.coarse_shadow[i])
            cs[i] = vals.coarse_shadow[i];
    }
}

void request_lazy_atlas_if_needed() {
    SpinGuard guard(g_state_lock);
    if (g_rt.enabled != 0u && g_rt.baked_bevels != 0u
        && g_rt.gpu.device && g_rt.gpu.initialized != 0u
        && g_rt.gpu.baked_loaded == 0u && g_rt.gpu.baked_missing == 0u) {
        __atomic_store_n(&g_rt.pending_atlas_load, 1u, __ATOMIC_RELEASE);
    }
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

    // Row 1: Enabled
    const bool is_on = (g_rt.enabled != 0u);
    const char* en_preview = g_rt.env_enabled_forced
        ? (is_on ? "On (launch override)" : "Off (launch override)")
        : (is_on ? on : off);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Enabled", 0, 0);
    g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(toggle_width);
    if (g_ui_begin_combo("##DtVehOpt_Enabled", en_preview, kComboHeightRegular)) {
        if (g_rt.env_enabled_forced) {
            g_ui_selectable(en_preview, false, kSelectableDisabled, {});
        } else {
            if (g_ui_selectable(on, is_on, 0, {}) && !is_on) {
                g_rt.enabled = 1u;
                request_lazy_atlas_if_needed();
                g_rt.save_failed = save_config_now(snapshot_config_unlocked()) ? 0u : 1u;
                log_msg(DT_LOG_INFO, "Vehicle Optimization set to On");
            }
            if (is_on)
                g_ui_default_focus();
            if (g_ui_selectable(off, !is_on, 0, {}) && is_on) {
                g_rt.enabled = 0u;
                g_rt.save_failed = save_config_now(snapshot_config_unlocked()) ? 0u : 1u;
                log_msg(DT_LOG_INFO, "Vehicle Optimization set to Off (Stock LOD0 active)");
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

    // Row 2: LOD Mode
    const DtVehicleLodMode cur_mode = g_rt.lod_mode;
    const char* mode_preview = lod_mode_label(cur_mode);
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "LOD Mode", 0, 0);
    g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(toggle_width);
    if (g_ui_begin_combo("##DtVehOpt_LodMode", mode_preview, kComboHeightRegular)) {
        if (g_rt.env_lod_forced) {
            g_ui_selectable("Locked by DT_VEHICLE_LOD_MODE", false, kSelectableDisabled, {});
        } else {
            constexpr DtVehicleLodMode kModes[4] = {
                DT_VOPT_LOD_AUTO,
                DT_VOPT_LOD_BALANCED,
                DT_VOPT_LOD_PERFORMANCE,
                DT_VOPT_LOD_STOCK,
            };
            for (DtVehicleLodMode m : kModes) {
                const bool selected = (cur_mode == m);
                if (g_ui_selectable(lod_mode_label(m), selected, 0, {}) && !selected) {
                    g_rt.lod_mode = m;
                    g_rt.save_failed = save_config_now(snapshot_config_unlocked()) ? 0u : 1u;
                }
                if (selected)
                    g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 3: Baked Bevels & AO
    const bool bevels_on = (g_rt.baked_bevels != 0u);
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Baked Bevels & AO", 0, 0);
    g_ui_set_cursor({origin.x + width - toggle_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(toggle_width);
    if (g_ui_begin_combo("##DtVehOpt_BakedBevels", bevels_on ? on : off, kComboHeightRegular)) {
        if (g_ui_selectable(on, bevels_on, 0, {}) && !bevels_on) {
            g_rt.baked_bevels = 1u;
            request_lazy_atlas_if_needed();
            g_rt.save_failed = save_config_now(snapshot_config_unlocked()) ? 0u : 1u;
        }
        if (bevels_on)
            g_ui_default_focus();
        if (g_ui_selectable(off, !bevels_on, 0, {}) && bevels_on) {
            g_rt.baked_bevels = 0u;
            g_rt.save_failed = save_config_now(snapshot_config_unlocked()) ? 0u : 1u;
        }
        if (!bevels_on)
            g_ui_default_focus();
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 4: Live Adaptive LOD & Atlas Status Readout (compact single-line, no wrap)
    DtVehicleOptStats stats{};
    service_get_lod_stats(&stats);
    char status[160];
    format_lod_status_line(stats, status, sizeof(status));
    g_ui_draw_label(0, {origin.x, origin.y + row_height * 0.18f}, status, 0.0f, 0);
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

} // namespace

extern "C" void WIN_ABI dt_vopt_pre_mesh_draw(void* renderer, const void* world,
                                              uint32_t site_index, uint8_t is_shadow) {
    if (!renderer || !world || !g_rt.profile)
        return;
    ensure_initialized();

    auto* r = static_cast<uint8_t*>(renderer);
    const auto* w = static_cast<const uint8_t*>(world);

    const int32_t preset = *reinterpret_cast<const int32_t*>(r + g_rt.profile->off_renderer_quality_preset);
    const uint8_t is_mirror_pass = (g_rt.profile->off_renderer_is_mirror_pass != 0u)
        ? *(r + g_rt.profile->off_renderer_is_mirror_pass)
        : 0u;
    const bool advance_frame = should_advance_lod_sample(site_index, is_shadow, is_mirror_pass);

    bool need_sample = false;
    bool need_capture_stock = false;
    uint32_t active_vehicles = 0u;
    {
        SpinGuard guard(g_state_lock);
        const bool auto_lod = (g_rt.enabled != 0u && g_rt.lod_mode == DT_VOPT_LOD_AUTO);
        if (auto_lod && (advance_frame || g_rt.lod_ctrl.has_sampled == 0u))
            need_sample = true;
        if (g_rt.lod_ctrl.stock_saved == 0u)
            need_capture_stock = true;
        active_vehicles = g_rt.lod_ctrl.last_active_vehicles;
    }

    LodTableValues stock_snap{};
    if (need_capture_stock) {
        const auto* cm = reinterpret_cast<const float*>(r + g_rt.profile->off_renderer_coarse_m);
        const auto* cf = reinterpret_cast<const float*>(r + g_rt.profile->off_renderer_coarse_far_m);
        const auto* cs = reinterpret_cast<const int32_t*>(r + g_rt.profile->off_renderer_coarse_shadow);
        for (uint32_t i = 0; i < 4u; ++i) {
            stock_snap.coarse_m[i] = cm[i];
            stock_snap.coarse_far_m[i] = cf[i];
            stock_snap.coarse_shadow[i] = cs[i];
        }
    }

    if (need_sample) {
        const uint8_t* draws_data = *reinterpret_cast<const uint8_t* const*>(w + g_rt.profile->off_world_draws);
        const uintptr_t draws_second = *reinterpret_cast<const uintptr_t*>(w + g_rt.profile->off_world_draws + 8u);
        const uint8_t* draws_end = resolve_vec_end_bytes(
            draws_data, draws_second, kDrawRecStride, kMaxDrawRecordsScan, g_rt.profile->vec_size_abi);
        active_vehicles = count_active_vehicles_in_draws(draws_data, draws_end);
    }

    LodTableValues desired{};
    const bool has_mod_meshes = (__atomic_load_n(&g_rt.mesh_redirects, __ATOMIC_RELAXED) > 0u)
        || (__atomic_load_n(&g_rt.dtuv_uploads, __ATOMIC_RELAXED) > 0u);
    {
        SpinGuard guard(g_state_lock);
        if (need_capture_stock)
            g_rt.lod_ctrl.capture_stock(stock_snap);
        g_rt.lod_ctrl.update(active_vehicles, preset, g_rt.lod_mode,
                             g_rt.enabled != 0u, has_mod_meshes,
                             advance_frame, desired);
    }

    apply_lod_table_if_changed(r, desired);
}

extern "C" uint8_t WIN_ABI dt_vopt_mirror_pre(void* renderer, const void* world) {
    (void)world;
    if (!renderer || !g_rt.profile || g_rt.profile->off_renderer_debug_flags == 0u)
        return 0u;
    ensure_initialized();

    const bool has_mod_meshes = (__atomic_load_n(&g_rt.mesh_redirects, __ATOMIC_RELAXED) > 0u)
        || (__atomic_load_n(&g_rt.dtuv_uploads, __ATOMIC_RELAXED) > 0u);
    bool enabled = true;
    DtVehicleLodMode mode = DT_VOPT_LOD_AUTO;
    {
        SpinGuard guard(g_state_lock);
        enabled = (g_rt.enabled != 0u);
        mode = g_rt.lod_mode;
    }

    auto* debug_flags = reinterpret_cast<uint32_t*>(
        static_cast<uint8_t*>(renderer) + g_rt.profile->off_renderer_debug_flags);
    return begin_mirror_lod0_guard(debug_flags, should_force_mirror_lod0(enabled, mode, has_mod_meshes));
}

extern "C" void WIN_ABI dt_vopt_mirror_post(void* renderer, uint8_t guard_token) {
    if (!renderer || guard_token == 0u || !g_rt.profile || g_rt.profile->off_renderer_debug_flags == 0u)
        return;
    auto* debug_flags = reinterpret_cast<uint32_t*>(
        static_cast<uint8_t*>(renderer) + g_rt.profile->off_renderer_debug_flags);
    end_mirror_lod0_guard(debug_flags, guard_token);
}

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, hook_sdl_thunk) + sizeof(api->hook_sdl_thunk)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

    const VehicleOptBuildTable* tbl = nullptr;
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
        if (api->log)
            api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town executable for Vehicle Optimization");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_log = api->log;
    g_rt.profile = tbl;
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

    // 1. Stock vehicle .mesh / .coarse ReadPackOrFile + ExistsPackOrFile hooks & mesh VB upload hook.
    CHECK_OK(api->hook_call(tbl->load_digm_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_pack[0])), "load_digm_read");
    CHECK_OK(api->hook_call(tbl->hash_mesh_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_pack[1])), "hash_mesh_read");
    CHECK_OK(api->hook_call(tbl->load_coarse_exists_site, tbl->exists_pack_or_file_target,
                            reinterpret_cast<void*>(&exists_coarse_hook),
                            reinterpret_cast<void**>(&g_orig_exists_coarse)), "load_coarse_exists");
    CHECK_OK(api->hook_call(tbl->load_coarse_read_site, tbl->read_pack_or_file_target,
                            reinterpret_cast<void*>(&read_pack_hook<2>),
                            reinterpret_cast<void**>(&g_orig_read_pack[2])), "load_coarse_read");
    CHECK_OK(api->hook_call(tbl->upload_mesh_vb_site, tbl->upload_buffer_target,
                            reinterpret_cast<void*>(&upload_mesh_vb_hook),
                            reinterpret_cast<void**>(&g_orig_upload_mesh_vb)), "upload_mesh_vb");

    // 2. Chainable MeshDraw trampolines (x64 stack-preserving SEH) for 16p Adaptive LOD
    //    and cab-mirror Stock-LOD0 safeguard.
    CHECK_OK(api->hook_call(tbl->mesh_draw_site_0, tbl->mesh_draw_target,
                            reinterpret_cast<void*>(&dt_vopt_mesh_draw_site0),
                            &g_orig_mesh_draw_0), "mesh_draw_0");
    CHECK_OK(api->hook_call(tbl->mesh_draw_site_1, tbl->mesh_draw_target,
                            reinterpret_cast<void*>(&dt_vopt_mesh_draw_site1),
                            &g_orig_mesh_draw_1), "mesh_draw_1");
    if (tbl->mesh_draw_mirror_site != 0u) {
        CHECK_OK(api->hook_call(tbl->mesh_draw_mirror_site, tbl->mesh_draw_target,
                                reinterpret_cast<void*>(&dt_vopt_mesh_draw_mirror),
                                &g_orig_mesh_draw_mirror), "mesh_draw_mirror");
    }

    // 3. Chainable shader read hooks for standalone baked-only shaders (priority-safe with materials.dll).
    CHECK_OK(api->hook_call(tbl->read_shader_0, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_shader[0])), "read_shader_0");
    CHECK_OK(api->hook_call(tbl->read_shader_1, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_shader[1])), "read_shader_1");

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

#undef CHECK_OK

    // 5. Publish "dt.vehicle_opt" v2 service (backwards-compatible with v1 consumers).
    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        const uint32_t rc = api->register_service(DT_VEHICLE_OPT_SERVICE_NAME,
                                                  DT_VEHICLE_OPT_ABI_VERSION,
                                                  &g_service);
        if (rc != DT_MOD_OK)
            api->log(DT_LOG_WARN, kTag, "Could not register dt.vehicle_opt service");
    }

    // 6. Register ESC Pause / Main Menu -> MOD SETTINGS section.
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("VEHICLE OPTIMIZATION", &on_mod_settings_section, nullptr);
    }

    ensure_initialized();
    api->log(DT_LOG_INFO, kTag, "Dirt Town Stock Vehicle Optimization v2 plugin initialized");
    return DT_MOD_OK;
}
