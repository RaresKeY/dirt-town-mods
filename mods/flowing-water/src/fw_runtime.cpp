/* Dirt Town Flowing Water — Standalone Runtime Plugin (flowing_water.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1 (priority 36).
 * Supports Steam App 5275590 Builds 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, and 27140130.
 * Zero conflicts with Visual Overhaul, Heavy Shaders, Materials, DLSS, FSR, or Outlines:
 *   - Overrides ONLY water_patch_fs.dxil, water_patch_culvert_fs.dxil, and water_fs.dxil.
 *   - Uses +1 Texture2D<float4> sampler at space2[stock_samplers] (disjoint from +2/+3 atlas mods).
 *   - Pushes 64-byte WaterParams to fragment uniform slot 2 (cb2, space3; disjoint from cb3).
 *   - Synthesizes a 512x512 10-mip seamless periodic 2D water texture (NormalXY + Voronoi Caustics
 *     + Cellular Lacy Foam) deterministically on a background thread (~10 ms, 1.33 MiB VRAM).
 */

#include "dt_mod_api.h"
#include "fw_core.h"
#include "fw_texture.h"

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0u;
    while (i + 8u <= n) {
        uint64_t v;
        __builtin_memcpy_inline(&v, s + i, 8u);
        __builtin_memcpy_inline(d + i, &v, 8u);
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
    size_t i = 0u;
    while (i + 8u <= n) {
        __builtin_memcpy_inline(d + i, &w, 8u);
        i += 8u;
    }
    while (i < n) {
        d[i] = b;
        ++i;
    }
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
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

using namespace dt_fw;

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kTag[] = "flowing-water";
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

constexpr uint32_t kSdlShaderFmtDxil = 8u;
constexpr uint32_t kSdlShaderStageFragment = 1u;
constexpr uint32_t kSdlTexType2D = 0u;
constexpr uint32_t kSdlTexFmtRgba8Unorm = 4u;
constexpr uint32_t kSdlTexUsageSampler = 1u;
constexpr uint32_t kSdlFilterLinear = 1u;
constexpr uint32_t kSdlMipLinear = 1u;
constexpr uint32_t kSdlAddrRepeat = 0u;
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

// Exact SDL3 3.4+ GPU ABI structs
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
static_assert(sizeof(SdlGpuShaderCreateInfo) == 56u);

struct SdlGpuGraphicsPipelineCreateInfo {
    void* vertex_shader;
    void* fragment_shader;
    uint8_t rest[152];
};
static_assert(sizeof(SdlGpuGraphicsPipelineCreateInfo) == 168u);

struct SdlGpuTransferBufferCreateInfo {
    uint32_t usage;
    uint32_t size;
    uint32_t props;
};
static_assert(sizeof(SdlGpuTransferBufferCreateInfo) == 12u);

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
static_assert(sizeof(SdlGpuTextureCreateInfo) == 36u);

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
static_assert(sizeof(SdlGpuSamplerCreateInfo) == 52u);

struct SdlGpuTextureTransferInfo {
    void* transfer_buffer;
    uint32_t offset;
    uint32_t pixels_per_row;
    uint32_t rows_per_layer;
};
static_assert(sizeof(SdlGpuTextureTransferInfo) == 24u);

struct SdlGpuTextureRegion {
    void* texture;
    uint32_t mip_level;
    uint32_t layer;
    uint32_t x, y, z;
    uint32_t w, h, d;
};
static_assert(sizeof(SdlGpuTextureRegion) == 40u);

struct SdlGpuTextureSamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(SdlGpuTextureSamplerBinding) == 16u);

struct WaterBuildTable {
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t read_shader_0;
    uint32_t read_shader_1;
    uint32_t read_shader_target;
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

constexpr WaterBuildTable kBuild27700264 = {
    -0x51440, 0x665C0u,
    0x129E637u, 0x129E73Du, 0x129C7D0u,
    0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
};

constexpr WaterBuildTable kBuild27634278 = {
    0x893A0, 0x1D2B80u,
    0x1378427u, 0x137855Du, 0x1377AD0u,
    0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
};

constexpr WaterBuildTable kBuild27601761 = {
    0x67360, 0x1ADB60u,
    0x13563E7u, 0x135651Du, 0x1355A90u,
    0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
};

constexpr WaterBuildTable kBuild27535554 = {
    0xD9FE0, 0x234FA0u,
    0x13C92F7u, 0x13C942Du, 0x13C89A0u,
    0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
};

constexpr WaterBuildTable kBuild27489676 = {
    0x139E60, 0x233F80u,
    0x1424527u, 0x142465Du, 0x1423BD0u,
    0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
};

constexpr WaterBuildTable kBuild27427751 = {
    0x124220, 0x21CF80u,
    0x140E8E7u, 0x140EA1Du, 0x140DF90u,
    0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
};

constexpr WaterBuildTable kBuild27397682 = {
    0x102920, 0x1F9EC0u,
    0x13ECFE7u, 0x13ED11Du, 0x13EC690u,
    0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
};

constexpr WaterBuildTable kBuild27366926 = {
    0x615E0, 0x144E80u,
    0x134C6A7u, 0x134C7DDu, 0x134BD50u,
    0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
};

constexpr WaterBuildTable kBuild27314317 = {
    -0x5C60, 0xDADE0u,
    0x12E5467u, 0x12E559Du, 0x12E4B10u,
    0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
};

constexpr WaterBuildTable kBuild27290801 = {
    -0x14560, 0xCAE20u,
    0x12D6B67u, 0x12D6C9Du, 0x12D6210u,
    0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
};

constexpr WaterBuildTable kBuild27267753 = {
    -0x53AE0, 0x8AE20u,
    0x12975E7u, 0x129771Du, 0x1296C90u,
    0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
};

constexpr WaterBuildTable kBuild27184849 = {
    0x73200, 0x780E0u,
    0x1358117u, 0x135824Du, 0x13577C0u,
    0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
};

constexpr WaterBuildTable kBuild27140130 = {
    0, 0x0u,
    0x12E5137u, 0x12E525Du, 0x12E47E0u,
    0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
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

using ReadShaderFn       = void (WIN_ABI *)(void* out_bytes, const StockStdString* path);
using CreateShaderFn     = void* (WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn    = void (WIN_ABI *)(void* device, void* shader);
using CreatePipelineFn   = void* (WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using ReleasePipelineFn  = void (WIN_ABI *)(void* device, void* pipeline);
using BeginRenderPassFn  = void* (WIN_ABI *)(void* cmd, const void* color_targets, uint32_t num_color, const void* depth_target);
using BindPipelineFn     = void (WIN_ABI *)(void* pass, void* pipeline);
using DestroyDeviceFn    = void (WIN_ABI *)(void* device);

using CreateTextureFn    = void* (WIN_ABI *)(void* device, const SdlGpuTextureCreateInfo* info);
using ReleaseTextureFn   = void (WIN_ABI *)(void* device, void* tex);
using CreateSamplerFn    = void* (WIN_ABI *)(void* device, const SdlGpuSamplerCreateInfo* info);
using ReleaseSamplerFn   = void (WIN_ABI *)(void* device, void* smp);
using CreateTransferFn   = void* (WIN_ABI *)(void* device, const SdlGpuTransferBufferCreateInfo* info);
using ReleaseTransferFn  = void (WIN_ABI *)(void* device, void* tb);
using MapTransferFn      = void* (WIN_ABI *)(void* device, void* tb, bool cycle);
using UnmapTransferFn    = void (WIN_ABI *)(void* device, void* tb);
using AcquireCmdBufFn    = void* (WIN_ABI *)(void* device);
using BeginCopyFn        = void* (WIN_ABI *)(void* cmd);
using UploadToTextureFn  = void (WIN_ABI *)(void* copy_pass, const SdlGpuTextureTransferInfo* src, const SdlGpuTextureRegion* dst, bool cycle);
using EndCopyFn          = void (WIN_ABI *)(void* copy_pass);
using SubmitCmdBufFn     = bool (WIN_ABI *)(void* cmd);
using BindFragSamplersFn = void (WIN_ABI *)(void* pass, uint32_t first_slot, const SdlGpuTextureSamplerBinding* bindings, uint32_t count);
using PushFragUniformFn  = void (WIN_ABI *)(void* cmd, uint32_t slot, const void* data, uint32_t len);

using UiCursorFn         = Point (WIN_ABI *)(void);
using UiSetCursorFn      = void (WIN_ABI *)(const Point&);
using UiAvailableFn      = Point (WIN_ABI *)(void);
using UiDrawLabelFn      = void (WIN_ABI *)(int, Point, const char*, float, int);
using UiSetItemWidthFn   = void (WIN_ABI *)(float);
using UiBeginComboFn     = bool (WIN_ABI *)(const char*, const char*, int);
using UiEndComboFn       = void (WIN_ABI *)(void);
using UiSelectableFn     = bool (WIN_ABI *)(const char*, bool, int, const Point&);
using UiDefaultFocusFn   = void (WIN_ABI *)(void);

struct TexSynthState {
    void* thread_handle;
    uint8_t* pixels;
    uint8_t started;
    uint8_t ready;
};

struct GpuState {
    void* device;
    void* water_tex;
    void* water_smp;
    HandleMap<kShaderMapCap, uint32_t> water_fs_shaders; // shader -> stock_samplers (bind slot for t1/s1)
    HandleMap<kPipelineMapCap, uint32_t> water_pipelines; // pipeline -> bind slot
    HandleMap<32u, void*> pass_cmds; // active render pass -> owning command buffer (for fresh cb2 push on water bind)
};

struct RuntimeState {
    uint8_t initialized;
    uint8_t env_locked;
    uint8_t logged_first_override;
    uint8_t logged_first_bind;
    char game_dir[kMaxPathLen];
    char mod_dir[kMaxPathLen];
    WaterConfig cfg;
    int64_t qpc_freq;
    int64_t qpc_start;
    TexSynthState synth;
    GpuState gpu;
};

SpinLock g_state_lock{};
SpinLock g_gpu_init_lock{};
RuntimeState g_rt{};

// Lock-free fast-path cache for non-water pipeline binds (99.5%+ of SDL_BindGPUGraphicsPipeline calls).
// Synchronized by g_state_lock on writes; read via acquire loads on hot bind path.
constexpr uint32_t kFastWaterPipeCap = 16u;
void* g_water_pipe_fast[kFastWaterPipeCap]{};
volatile uint32_t g_water_pipe_fast_n = 0u;
volatile uint8_t g_water_pipe_fast_overflow = 0u;
void* g_last_pass_fast = nullptr;
void* g_last_cmd_fast = nullptr;

inline void rebuild_water_pipe_fast_locked() {
    uint32_t n = 0u;
    uint8_t overflow = 0u;
    for (size_t i = 0u; i < kPipelineMapCap; ++i) {
        if (g_rt.gpu.water_pipelines.slots[i].used && g_rt.gpu.water_pipelines.slots[i].key) {
            if (n < kFastWaterPipeCap) {
                __atomic_store_n(&g_water_pipe_fast[n], g_rt.gpu.water_pipelines.slots[i].key, __ATOMIC_RELEASE);
                ++n;
            } else {
                overflow = 1u;
            }
        }
    }
    for (uint32_t i = n; i < kFastWaterPipeCap; ++i)
        __atomic_store_n(&g_water_pipe_fast[i], nullptr, __ATOMIC_RELEASE);
    __atomic_store_n(&g_water_pipe_fast_overflow, overflow, __ATOMIC_RELEASE);
    __atomic_store_n(&g_water_pipe_fast_n, n, __ATOMIC_RELEASE);
}

void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
char g_host_game_dir[kMaxPathLen]{};
char g_host_mod_dir[kMaxPathLen]{};

ReadShaderFn       g_orig_read_shader[2]{};
CreateShaderFn     g_orig_create_shader = nullptr;
ReleaseShaderFn    g_orig_release_shader = nullptr;
CreatePipelineFn   g_orig_create_pipeline = nullptr;
ReleasePipelineFn  g_orig_release_pipeline = nullptr;
BeginRenderPassFn  g_orig_begin_render_pass = nullptr;
BindPipelineFn     g_orig_bind_pipeline = nullptr;
DestroyDeviceFn    g_orig_destroy_device = nullptr;

CreateTextureFn    g_sdl_create_texture = nullptr;
ReleaseTextureFn   g_sdl_release_texture = nullptr;
CreateSamplerFn    g_sdl_create_sampler = nullptr;
ReleaseSamplerFn   g_sdl_release_sampler = nullptr;
CreateTransferFn   g_sdl_create_transfer = nullptr;
ReleaseTransferFn  g_sdl_release_transfer = nullptr;
MapTransferFn      g_sdl_map_transfer = nullptr;
UnmapTransferFn    g_sdl_unmap_transfer = nullptr;
AcquireCmdBufFn    g_sdl_acquire_cmdbuf = nullptr;
BeginCopyFn        g_sdl_begin_copy = nullptr;
UploadToTextureFn  g_sdl_upload_texture = nullptr;
EndCopyFn          g_sdl_end_copy = nullptr;
void* const*       g_slot_sdl_submit = nullptr;
BindFragSamplersFn g_sdl_bind_fragment_samplers = nullptr;
PushFragUniformFn  g_sdl_push_fragment_uniform = nullptr;

UiCursorFn         g_ui_cursor = nullptr;
UiSetCursorFn      g_ui_set_cursor = nullptr;
UiAvailableFn      g_ui_available = nullptr;
UiDrawLabelFn      g_ui_draw_label = nullptr;
UiSetItemWidthFn   g_ui_set_item_width = nullptr;
UiBeginComboFn     g_ui_begin_combo = nullptr;
UiEndComboFn       g_ui_end_combo = nullptr;
UiSelectableFn     g_ui_selectable = nullptr;
UiDefaultFocusFn   g_ui_default_focus = nullptr;

void log_msg(uint32_t level, const char* msg) {
    if (g_host_log && msg)
        g_host_log(level, kTag, msg);
}

inline void* invalid_handle() {
    return reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}

bool utf8_to_utf16(const char* src, char16_t* dst, size_t dst_cap) {
    if (!src || !dst || dst_cap == 0u) return false;
    size_t out = 0u;
    size_t i = 0u;
    while (src[i] != '\0') {
        const uint8_t c = static_cast<uint8_t>(src[i]);
        uint32_t cp = 0u;
        if (c < 0x80u) {
            cp = c;
            ++i;
        } else if ((c & 0xE0u) == 0xC0u && src[i + 1u]) {
            cp = ((c & 0x1Fu) << 6u) | (static_cast<uint8_t>(src[i + 1u]) & 0x3Fu);
            i += 2u;
        } else if ((c & 0xF0u) == 0xE0u && src[i + 1u] && src[i + 2u]) {
            cp = ((c & 0x0Fu) << 12u)
               | ((static_cast<uint8_t>(src[i + 1u]) & 0x3Fu) << 6u)
               | (static_cast<uint8_t>(src[i + 2u]) & 0x3Fu);
            i += 3u;
        } else if ((c & 0xF8u) == 0xF0u && src[i + 1u] && src[i + 2u] && src[i + 3u]) {
            cp = ((c & 0x07u) << 18u)
               | ((static_cast<uint8_t>(src[i + 1u]) & 0x3Fu) << 12u)
               | ((static_cast<uint8_t>(src[i + 2u]) & 0x3Fu) << 6u)
               | (static_cast<uint8_t>(src[i + 3u]) & 0x3Fu);
            i += 4u;
        } else {
            return false;
        }
        if (cp <= 0xFFFFu) {
            if (out + 1u >= dst_cap) return false;
            dst[out++] = static_cast<char16_t>(cp);
        } else {
            if (out + 2u >= dst_cap) return false;
            cp -= 0x10000u;
            dst[out++] = static_cast<char16_t>(0xD800u + (cp >> 10u));
            dst[out++] = static_cast<char16_t>(0xDC00u + (cp & 0x3FFu));
        }
    }
    dst[out] = 0;
    return true;
}

bool win_file_exists(const char* path, void*) {
    char16_t wpath[kMaxPathLen];
    if (!utf8_to_utf16(path, wpath, kMaxPathLen)) return false;
    const uint32_t attrs = GetFileAttributesW(wpath);
    return attrs != kInvalidFileAttrs && (attrs & kFileAttrDir) == 0u;
}

void build_config_path(char* out, size_t cap) {
    str_copy(out, cap, g_rt.game_dir);
    const size_t n = str_len(out);
    if (n > 0u && out[n - 1u] != '\\' && out[n - 1u] != '/')
        str_append(out, cap, "\\");
    str_append(out, cap, "dt_flowing_water.toml");
}

struct ConfigIoScratch {
    char path[kMaxPathLen];
    char tmp[kMaxPathLen];
    char text[1024];
    char16_t wtmp[kMaxPathLen];
    char16_t wdst[kMaxPathLen];
};
SpinLock g_io_lock{};
ConfigIoScratch g_io_scratch{};

void load_config_from_disk() {
    SpinGuard io_guard(g_io_lock);
    build_config_path(g_io_scratch.path, sizeof(g_io_scratch.path));
    if (!utf8_to_utf16(g_io_scratch.path, g_io_scratch.wdst, kMaxPathLen)) return;
    void* h = CreateFileW(g_io_scratch.wdst, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle()) return;
    uint32_t rd = 0u;
    const int32_t ok = ReadFile(h, g_io_scratch.text, sizeof(g_io_scratch.text) - 1u, &rd, nullptr);
    CloseHandle(h);
    if (ok && rd > 0u) {
        g_io_scratch.text[rd] = '\0';
        WaterConfig parsed{};
        if (parse_config_toml(g_io_scratch.text, rd, parsed))
            g_rt.cfg = parsed;
    }
}

__attribute__((noinline))
void save_config_to_disk(const WaterConfig& cfg) {
    SpinGuard io_guard(g_io_lock);
    build_config_path(g_io_scratch.path, sizeof(g_io_scratch.path));
    str_copy(g_io_scratch.tmp, sizeof(g_io_scratch.tmp), g_io_scratch.path);
    str_append(g_io_scratch.tmp, sizeof(g_io_scratch.tmp), ".tmp");

    const size_t len = format_config_toml(cfg, g_io_scratch.text, sizeof(g_io_scratch.text));
    if (len == 0u) return;

    if (!utf8_to_utf16(g_io_scratch.tmp, g_io_scratch.wtmp, kMaxPathLen)
        || !utf8_to_utf16(g_io_scratch.path, g_io_scratch.wdst, kMaxPathLen))
        return;
    void* h = CreateFileW(g_io_scratch.wtmp, kGenericWrite, 0u, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle()) return;
    uint32_t wr = 0u;
    const int32_t ok = WriteFile(h, g_io_scratch.text, static_cast<uint32_t>(len), &wr, nullptr);
    CloseHandle(h);
    if (ok && wr == len)
        MoveFileExW(g_io_scratch.wtmp, g_io_scratch.wdst, kMoveReplaceExisting);
}

uint32_t __stdcall tex_synth_worker(void*) {
    if (g_rt.synth.pixels && generate_water_2d_mips(g_rt.synth.pixels, kWaterTexTotalBytes))
        __atomic_store_n(&g_rt.synth.ready, 1u, __ATOMIC_RELEASE);
    return 0u;
}

void start_texture_synthesis() {
    if (g_rt.synth.started) return;
    g_rt.synth.started = 1u;
    g_rt.synth.pixels = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, kWaterTexTotalBytes, kMemCommitReserve, kPageReadWrite)
    );
    if (!g_rt.synth.pixels) return;
    uint32_t tid = 0u;
    g_rt.synth.thread_handle = CreateThread(nullptr, 0u, &tex_synth_worker, nullptr, 0u, &tid);
    if (!g_rt.synth.thread_handle) {
        // Synchronous fallback if thread creation fails
        if (generate_water_2d_mips(g_rt.synth.pixels, kWaterTexTotalBytes))
            __atomic_store_n(&g_rt.synth.ready, 1u, __ATOMIC_RELEASE);
    }
}

void ensure_initialized() {
    if (__atomic_load_n(&g_rt.initialized, __ATOMIC_ACQUIRE) != 0u)
        return;
    SpinGuard guard(g_state_lock);
    if (g_rt.initialized != 0u)
        return;
    str_copy(g_rt.game_dir, sizeof(g_rt.game_dir), g_host_game_dir);
    str_copy(g_rt.mod_dir, sizeof(g_rt.mod_dir), g_host_mod_dir);
    g_rt.cfg = make_preset_config(preset_classic_2d);
    load_config_from_disk();

    char env_val[64]{};
    const uint32_t env_n = GetEnvironmentVariableA("DT_FLOWING_WATER", env_val, sizeof(env_val));
    if (env_n > 0u && env_n < sizeof(env_val)) {
        WaterPreset p{};
        if (parse_preset_token(env_val, p)) {
            g_rt.cfg = make_preset_config(p);
            g_rt.env_locked = 1u;
        }
    }

    QueryPerformanceFrequency(&g_rt.qpc_freq);
    QueryPerformanceCounter(&g_rt.qpc_start);
    if (g_rt.qpc_freq <= 0) g_rt.qpc_freq = 10000000;

    g_rt.gpu.water_fs_shaders.clear();
    g_rt.gpu.water_pipelines.clear();
    g_rt.gpu.pass_cmds.clear();
    __atomic_store_n(&g_rt.initialized, 1u, __ATOMIC_RELEASE);
}

float current_elapsed_seconds() {
    int64_t now = 0;
    QueryPerformanceCounter(&now);
    const int64_t delta = (now >= g_rt.qpc_start) ? (now - g_rt.qpc_start) : 0;
    const double secs = static_cast<double>(delta) / static_cast<double>(g_rt.qpc_freq);
    // Wrap modulo 3600 seconds so float32 phase precision never degrades during long sessions.
    const double wrapped = secs - static_cast<double>(static_cast<int64_t>(secs / 3600.0)) * 3600.0;
    return static_cast<float>(wrapped);
}

void release_water_gpu_resources() {
    void* dev = g_rt.gpu.device;
    if (dev) {
        if (g_rt.gpu.water_tex && g_sdl_release_texture)
            g_sdl_release_texture(dev, g_rt.gpu.water_tex);
        if (g_rt.gpu.water_smp && g_sdl_release_sampler)
            g_sdl_release_sampler(dev, g_rt.gpu.water_smp);
    }
    g_rt.gpu.water_tex = nullptr;
    g_rt.gpu.water_smp = nullptr;
    g_rt.gpu.device = nullptr;
}

bool ensure_water_gpu_uploaded(void* device) {
    if (!device) return false;
    SpinGuard init_guard(g_gpu_init_lock);
    if (g_rt.gpu.device == device && g_rt.gpu.water_tex && g_rt.gpu.water_smp)
        return true;
    if (g_rt.gpu.device && g_rt.gpu.device != device)
        release_water_gpu_resources();

    // Wait for background 512x512 synthesis (~10 ms total, normally already finished before device init).
    if (g_rt.synth.thread_handle) {
        WaitForSingleObject(g_rt.synth.thread_handle, kWaitInfinite);
        CloseHandle(g_rt.synth.thread_handle);
        g_rt.synth.thread_handle = nullptr;
    }
    if (!g_rt.synth.pixels) {
        g_rt.synth.pixels = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, kWaterTexTotalBytes, kMemCommitReserve, kPageReadWrite)
        );
        if (!g_rt.synth.pixels) return false;
    }
    if (__atomic_load_n(&g_rt.synth.ready, __ATOMIC_ACQUIRE) == 0u) {
        if (!generate_water_2d_mips(g_rt.synth.pixels, kWaterTexTotalBytes))
            return false;
        __atomic_store_n(&g_rt.synth.ready, 1u, __ATOMIC_RELEASE);
    }

    SdlGpuTextureCreateInfo tinfo{};
    tinfo.type = kSdlTexType2D;
    tinfo.format = kSdlTexFmtRgba8Unorm;
    tinfo.usage = kSdlTexUsageSampler;
    tinfo.width = kWaterTexSize;
    tinfo.height = kWaterTexSize;
    tinfo.layer_count_or_depth = 1u;
    tinfo.num_levels = kWaterTexMips;
    void* tex = g_sdl_create_texture(device, &tinfo);
    if (!tex) {
        log_msg(DT_LOG_ERROR, "Failed to create 512x512 2D water texture");
        return false;
    }

    SdlGpuSamplerCreateInfo sinfo{};
    sinfo.min_filter = kSdlFilterLinear;
    sinfo.mag_filter = kSdlFilterLinear;
    sinfo.mipmap_mode = kSdlMipLinear;
    sinfo.address_mode_u = kSdlAddrRepeat;
    sinfo.address_mode_v = kSdlAddrRepeat;
    sinfo.address_mode_w = kSdlAddrRepeat;
    sinfo.max_anisotropy = 8.0f;
    sinfo.max_lod = 1000.0f;
    sinfo.enable_anisotropy = 1u;
    void* smp = g_sdl_create_sampler(device, &sinfo);
    if (!smp) {
        g_sdl_release_texture(device, tex);
        log_msg(DT_LOG_ERROR, "Failed to create 2D water sampler");
        return false;
    }

    SdlGpuTransferBufferCreateInfo tb_info{0u, kWaterTexTotalBytes, 0u};
    void* transfer = g_sdl_create_transfer(device, &tb_info);
    if (!transfer) {
        g_sdl_release_sampler(device, smp);
        g_sdl_release_texture(device, tex);
        return false;
    }
    void* mapped = g_sdl_map_transfer(device, transfer, false);
    if (!mapped) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_sampler(device, smp);
        g_sdl_release_texture(device, tex);
        return false;
    }
    memcpy(mapped, g_rt.synth.pixels, kWaterTexTotalBytes);
    g_sdl_unmap_transfer(device, transfer);

    void* cmd = g_sdl_acquire_cmdbuf(device);
    if (!cmd) {
        g_sdl_release_transfer(device, transfer);
        g_sdl_release_sampler(device, smp);
        g_sdl_release_texture(device, tex);
        return false;
    }
    void* copy = g_sdl_begin_copy(cmd);
    if (copy) {
        uint32_t offset = 0u;
        uint32_t w = kWaterTexSize;
        for (uint32_t m = 0u; m < kWaterTexMips; ++m) {
            SdlGpuTextureTransferInfo src{transfer, offset, w, w};
            SdlGpuTextureRegion dst{tex, m, 0u, 0u, 0u, 0u, w, w, 1u};
            g_sdl_upload_texture(copy, &src, &dst, false);
            offset += w * w * 4u;
            w = (w > 1u) ? (w >> 1u) : 1u;
        }
        g_sdl_end_copy(copy);
    }
    if (g_slot_sdl_submit && *g_slot_sdl_submit) {
        auto submit_fn = reinterpret_cast<SubmitCmdBufFn>(*g_slot_sdl_submit);
        submit_fn(cmd);
    }
    g_sdl_release_transfer(device, transfer);

    {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.device = device;
        g_rt.gpu.water_tex = tex;
        g_rt.gpu.water_smp = smp;
    }

    // Free CPU synthesis buffer once uploaded to GPU (re-synthesized cleanly if device ever recreates).
    VirtualFree(g_rt.synth.pixels, 0u, kMemRelease);
    g_rt.synth.pixels = nullptr;
    __atomic_store_n(&g_rt.synth.ready, 0u, __ATOMIC_RELEASE);

    log_msg(DT_LOG_INFO, "Uploaded 512x512 10-mip seamless 2D water texture (1.33 MiB VRAM, 8x aniso)");
    return true;
}

template <size_t Site>
void WIN_ABI read_shader_hook(void* out_bytes, const StockStdString* stock_path) {
    ensure_initialized();
    if (stock_path && stock_path->data && stock_path->length > 0u) {
        char override_path[kMaxPathLen];
        if (resolve_water_shader_override(
                g_rt.mod_dir, stock_path->data, override_path, sizeof(override_path),
                &win_file_exists, nullptr)) {
            StockStdString fake{};
            fake.data = override_path;
            fake.length = str_len(override_path);
            if (!g_rt.logged_first_override) {
                g_rt.logged_first_override = 1u;
                char msg[256];
                str_copy(msg, sizeof(msg), "Flowing Water shader override active (first hit: ");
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
        if (parse_dxil_psv0_resources(info->code, info->code_size, psv)
            && is_water_extra_sampler(info->num_samplers, info->num_uniform_buffers,
                                      psv.space2_samplers, psv.space3_cbuffers)) {
            ensure_water_gpu_uploaded(device);
            SdlGpuShaderCreateInfo mod_info = *info;
            mod_info.num_samplers = psv.space2_samplers;
            if (psv.space3_cbuffers > mod_info.num_uniform_buffers)
                mod_info.num_uniform_buffers = psv.space3_cbuffers;
            void* shader = g_orig_create_shader(device, &mod_info);
            if (shader) {
                SpinGuard guard(g_state_lock);
                g_rt.gpu.water_fs_shaders.insert(shader, info->num_samplers);
            }
            return shader;
        }
    }
    return g_orig_create_shader(device, info);
}

void WIN_ABI release_shader_hook(void* device, void* shader) {
    if (shader) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.water_fs_shaders.remove(shader);
    }
    g_orig_release_shader(device, shader);
}

void* WIN_ABI create_pipeline_hook(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    uint32_t water_slot = 0u;
    bool is_water = false;
    if (info && info->fragment_shader) {
        SpinGuard guard(g_state_lock);
        is_water = g_rt.gpu.water_fs_shaders.lookup(info->fragment_shader, water_slot);
    }
    void* pipe = g_orig_create_pipeline(device, info);
    if (pipe && is_water) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.water_pipelines.insert(pipe, water_slot);
        rebuild_water_pipe_fast_locked();
    }
    return pipe;
}

void WIN_ABI release_pipeline_hook(void* device, void* pipeline) {
    if (pipeline) {
        SpinGuard guard(g_state_lock);
        g_rt.gpu.water_pipelines.remove(pipeline);
        rebuild_water_pipe_fast_locked();
    }
    g_orig_release_pipeline(device, pipeline);
}

void* WIN_ABI begin_render_pass_hook(void* cmd, const void* color_targets, uint32_t num_color,
                                     const void* depth_target) {
    void* pass = g_orig_begin_render_pass(cmd, color_targets, num_color, depth_target);
    if (pass && cmd) {
        __atomic_store_n(&g_last_cmd_fast, cmd, __ATOMIC_RELEASE);
        __atomic_store_n(&g_last_pass_fast, pass, __ATOMIC_RELEASE);
        if (__atomic_load_n(&g_water_pipe_fast_n, __ATOMIC_ACQUIRE) != 0u
            || __atomic_load_n(&g_water_pipe_fast_overflow, __ATOMIC_ACQUIRE) != 0u) {
            SpinGuard guard(g_state_lock);
            if (!g_rt.gpu.pass_cmds.insert(pass, cmd)) {
                // Reclaim stale pass pointers if SDL ever allocates >32 distinct pass handles.
                g_rt.gpu.pass_cmds.clear();
                g_rt.gpu.pass_cmds.insert(pass, cmd);
            }
        }
    }
    return pass;
}

void WIN_ABI bind_pipeline_hook(void* pass, void* pipeline) {
    g_orig_bind_pipeline(pass, pipeline);
    if (!pass || !pipeline || !g_sdl_bind_fragment_samplers)
        return;

    // Lock-free fast-path: scan only active water pipelines (typically 3 pointers in one cache line).
    // Eliminates SpinLock + 128-slot HandleMap scan on 99.5%+ non-water pipeline binds!
    const uint32_t fast_n = __atomic_load_n(&g_water_pipe_fast_n, __ATOMIC_ACQUIRE);
    const uint8_t fast_ov = __atomic_load_n(&g_water_pipe_fast_overflow, __ATOMIC_ACQUIRE);
    if (fast_n == 0u && fast_ov == 0u)
        return;
    bool maybe_water = (fast_ov != 0u);
    for (uint32_t i = 0u; !maybe_water && i < fast_n && i < kFastWaterPipeCap; ++i) {
        if (__atomic_load_n(&g_water_pipe_fast[i], __ATOMIC_ACQUIRE) == pipeline)
            maybe_water = true;
    }
    if (!maybe_water)
        return;

    uint32_t slot = 0u;
    void* tex = nullptr;
    void* smp = nullptr;
    void* cmd = nullptr;
    WaterConfig cfg{};
    bool hit = false;
    {
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.water_pipelines.lookup(pipeline, slot) && g_rt.gpu.water_tex && g_rt.gpu.water_smp) {
            tex = g_rt.gpu.water_tex;
            smp = g_rt.gpu.water_smp;
            if (!g_rt.gpu.pass_cmds.lookup(pass, cmd)
                && __atomic_load_n(&g_last_pass_fast, __ATOMIC_ACQUIRE) == pass) {
                cmd = __atomic_load_n(&g_last_cmd_fast, __ATOMIC_ACQUIRE);
            }
            cfg = g_rt.cfg;
            hit = true;
        }
    }
    if (hit) {
        // Push WaterParams directly on water pipeline bind so earlier scene draws that use cb2
        // (terrain/objects/decals) can never clobber our cb2 before water_patch_fs / water_fs execute.
        if (cmd && g_sdl_push_fragment_uniform) {
            const WaterParams params = build_water_params(cfg, current_elapsed_seconds());
            g_sdl_push_fragment_uniform(cmd, 2u, &params, sizeof(params));
        }
        SdlGpuTextureSamplerBinding binding{tex, smp};
        g_sdl_bind_fragment_samplers(pass, slot, &binding, 1u);
        if (!g_rt.logged_first_bind) {
            g_rt.logged_first_bind = 1u;
            log_msg(DT_LOG_INFO, "Bound 2D flowing water texture & pushed live cb2 WaterParams on water render pass");
        }
    }
}

void WIN_ABI destroy_device_hook(void* device) {
    {
        SpinGuard init_guard(g_gpu_init_lock);
        SpinGuard guard(g_state_lock);
        if (g_rt.gpu.device == device)
            release_water_gpu_resources();
        g_rt.gpu.water_fs_shaders.clear();
        g_rt.gpu.water_pipelines.clear();
        g_rt.gpu.pass_cmds.clear();
        rebuild_water_pipe_fast_locked();
        __atomic_store_n(&g_last_pass_fast, nullptr, __ATOMIC_RELEASE);
        __atomic_store_n(&g_last_cmd_fast, nullptr, __ATOMIC_RELEASE);
    }
    g_orig_destroy_device(device);
}

// =============================================================================
// Compact Synchronized UI (Settings -> Graphics + MOD SETTINGS -> FLOWING WATER)
// All toggles update cb2 on the very next frame with ZERO shader reload!
// =============================================================================

void commit_config(const WaterConfig& next) {
    WaterConfig c = next;
    c.preset = detect_preset(c);
    {
        SpinGuard guard(g_state_lock);
        g_rt.cfg = c;
    }
    save_config_to_disk(c);
}

void draw_preset_row(Point& origin, float width, float row_height, float combo_w,
                     const char* combo_id, WaterConfig& cfg, bool locked) {
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, "Flowing Water", 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(combo_id, preset_label(detect_preset(cfg)), kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_FLOWING_WATER", false, kSelectableDisabled, {});
        } else {
            constexpr WaterPreset kPresets[5] = {
                preset_classic_2d, preset_crisp_stream, preset_calm_glass, preset_stylized_2d, preset_stock
            };
            const WaterPreset cur = detect_preset(cfg);
            for (WaterPreset p : kPresets) {
                const bool sel = (cur == p);
                if (g_ui_selectable(preset_label(p), sel, 0, {}) && !sel) {
                    cfg = make_preset_config(p);
                    commit_config(cfg);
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
                       const char* label, const char* combo_id,
                       WaterConfig& cfg, float& field, bool locked) {
    char preview[32];
    format_strength_label(field, preview, sizeof(preview));
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0, 0);
    g_ui_set_cursor({origin.x + width - combo_w, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_w);
    if (g_ui_begin_combo(combo_id, preview, kComboHeightRegular)) {
        if (locked) {
            g_ui_selectable("Locked by DT_FLOWING_WATER", false, kSelectableDisabled, {});
        } else {
            struct Choice { const char* lbl; float val; };
            constexpr Choice kChoices[5] = {
                {"Off (0%)", 0.0f},
                {"Low (50%)", 0.50f},
                {"Standard (100%)", 1.00f},
                {"Strong (140%)", 1.40f},
                {"Max (180%)", 1.80f},
            };
            for (const auto& ch : kChoices) {
                const float d = field - ch.val;
                const bool sel = (d > -0.02f && d < 0.02f);
                if (g_ui_selectable(ch.lbl, sel, 0, {}) && !sel) {
                    field = ch.val;
                    cfg.master_enable = 1u;
                    commit_config(cfg);
                }
                if (sel) g_ui_default_focus();
            }
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);
}

void on_graphics_row(void*, float row_height, void*) {
    if (!g_ui_cursor || !g_ui_available || !g_ui_draw_label || !g_ui_begin_combo) return;
    ensure_initialized();
    WaterConfig cfg{};
    bool locked = false;
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
        locked = (g_rt.env_locked != 0u);
    }
    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_w = (width > 120.0f) ? (width * 0.46f) : width;
    draw_preset_row(origin, width, row_height, combo_w, "##DTFlowWaterGfx", cfg, locked);
}

void on_mod_settings_section(float row_height, void*) {
    if (!g_ui_cursor || !g_ui_available || !g_ui_draw_label || !g_ui_begin_combo) return;
    ensure_initialized();
    WaterConfig cfg{};
    bool locked = false;
    {
        SpinGuard guard(g_state_lock);
        cfg = g_rt.cfg;
        locked = (g_rt.env_locked != 0u);
    }
    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_w = (width > 120.0f) ? (width * 0.46f) : width;

    draw_preset_row(origin, width, row_height, combo_w, "##DTFlowWaterPreset", cfg, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Wave Ripples", "##DTFWRipple", cfg, cfg.ripple_strength, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Flow Speed", "##DTFWFlow", cfg, cfg.flow_speed_scale, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Shore & Rapids Foam", "##DTFWFoam", cfg, cfg.foam_strength, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Underwater Caustics", "##DTFWCaustics", cfg, cfg.caustics_strength, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Sun Sparkle", "##DTFWSparkle", cfg, cfg.sparkle_strength, locked);
    draw_strength_row(origin, width, row_height, combo_w, "Water Clarity", "##DTFWClarity", cfg, cfg.clarity_boost, locked);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !api->resolve_rva || !api->hook_call || !api->hook_sdl_thunk)
        return DT_MOD_ERR_INVALID_ARG;

    const WaterBuildTable* tbl = nullptr;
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
            api->log(DT_LOG_WARN, kTag, "Unsupported Dirt Town executable for Flowing Water");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_log = api->log;
    if (api->game_dir && api->game_dir[0])
        str_copy(g_host_game_dir, sizeof(g_host_game_dir), api->game_dir);
    if (api->mod_dir && api->mod_dir[0])
        str_copy(g_host_mod_dir, sizeof(g_host_mod_dir), api->mod_dir);

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;

    g_sdl_create_texture         = reinterpret_cast<CreateTextureFn>(api->resolve_rva(0x135C1E0u + td));
    g_sdl_release_texture        = reinterpret_cast<ReleaseTextureFn>(api->resolve_rva(0x135E940u + td));
    g_sdl_create_sampler         = reinterpret_cast<CreateSamplerFn>(api->resolve_rva(0x135C1C0u + td));
    g_sdl_release_sampler        = reinterpret_cast<ReleaseSamplerFn>(api->resolve_rva(0x135E920u + td));
    g_sdl_create_transfer        = reinterpret_cast<CreateTransferFn>(api->resolve_rva(0x135C1F0u + td));
    g_sdl_release_transfer       = reinterpret_cast<ReleaseTransferFn>(api->resolve_rva(0x135E950u + td));
    g_sdl_map_transfer           = reinterpret_cast<MapTransferFn>(api->resolve_rva(0x135E3B0u + td));
    g_sdl_unmap_transfer         = reinterpret_cast<UnmapTransferFn>(api->resolve_rva(0x135F800u + td));
    g_sdl_acquire_cmdbuf         = reinterpret_cast<AcquireCmdBufFn>(api->resolve_rva(0x135BC80u + td));
    g_sdl_begin_copy             = reinterpret_cast<BeginCopyFn>(api->resolve_rva(0x135BD70u + td));
    g_sdl_upload_texture         = reinterpret_cast<UploadToTextureFn>(api->resolve_rva(0x135F8D0u + td));
    g_sdl_end_copy               = reinterpret_cast<EndCopyFn>(api->resolve_rva(0x135C610u + td));
    g_slot_sdl_submit            = static_cast<void* const*>(api->resolve_rva(0x1AE6C28u + sd));
    g_sdl_bind_fragment_samplers = reinterpret_cast<BindFragSamplersFn>(api->resolve_rva(0x135BDF0u + td));
    g_sdl_push_fragment_uniform  = reinterpret_cast<PushFragUniformFn>(api->resolve_rva(0x135E710u + td));

    g_ui_cursor         = reinterpret_cast<UiCursorFn>(api->resolve_rva(tbl->ui_cursor));
    g_ui_set_cursor     = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(tbl->ui_set_cursor));
    g_ui_available      = reinterpret_cast<UiAvailableFn>(api->resolve_rva(tbl->ui_available));
    g_ui_draw_label     = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(tbl->ui_draw_label));
    g_ui_set_item_width = reinterpret_cast<UiSetItemWidthFn>(api->resolve_rva(tbl->ui_set_item_width));
    g_ui_begin_combo    = reinterpret_cast<UiBeginComboFn>(api->resolve_rva(tbl->ui_begin_combo));
    g_ui_end_combo      = reinterpret_cast<UiEndComboFn>(api->resolve_rva(tbl->ui_end_combo));
    g_ui_selectable     = reinterpret_cast<UiSelectableFn>(api->resolve_rva(tbl->ui_selectable));
    g_ui_default_focus  = reinterpret_cast<UiDefaultFocusFn>(api->resolve_rva(tbl->ui_default_focus));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        if (api->log) api->log(DT_LOG_ERROR, kTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    // 1. Chained shader overrides for water_patch_fs, water_patch_culvert_fs, and water_fs only.
    CHECK_OK(api->hook_call(tbl->read_shader_0, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<0>),
                            reinterpret_cast<void**>(&g_orig_read_shader[0])), "read_shader_0");
    CHECK_OK(api->hook_call(tbl->read_shader_1, tbl->read_shader_target,
                            reinterpret_cast<void*>(&read_shader_hook<1>),
                            reinterpret_cast<void**>(&g_orig_read_shader[1])), "read_shader_1");

    // 2. Chainable SDL3 GPU hooks for +1 2D water texture & cb2 WaterParams binding.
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
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd,
                                 reinterpret_cast<void*>(&destroy_device_hook),
                                 reinterpret_cast<void**>(&g_orig_destroy_device)), "destroy_device");

    // 3. Synchronized live UI (Settings -> Graphics + MOD SETTINGS -> FLOWING WATER).
    CHECK_OK(api->register_graphics_row(&on_graphics_row, nullptr), "graphics_row");
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section)
        api->register_mod_settings_section("FLOWING WATER", &on_mod_settings_section, nullptr);

#undef CHECK_OK

    ensure_initialized();
    start_texture_synthesis();
    log_msg(DT_LOG_INFO, "Dirt Town Flowing Water plugin initialized");
    return DT_MOD_OK;
}
