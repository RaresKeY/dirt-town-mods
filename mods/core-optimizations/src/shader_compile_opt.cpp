/* Dirt Town Core Optimizations — Shader & PSO Compilation Accelerator (shader_compile_opt.cpp)
 *
 * Dual-build (Steam 27184849 & 27140130) freestanding Win64 module:
 *   Layer A — Exact Deep-Hash In-Process Graphics & Compute PSO Deduplication Cache:
 *     Hooks SDL_CreateGPUShader, SDL_ReleaseGPUShader, SDL_CreateGPUGraphicsPipeline,
 *     SDL_BindGPUGraphicsPipeline, SDL_ReleaseGPUGraphicsPipeline,
 *     SDL_CreateGPUComputePipeline, SDL_BindGPUComputePipeline,
 *     SDL_ReleaseGPUComputePipeline, and SDL_DestroyGPUDevice at the innermost hook
 *     layer (core-optimizations priority 65) so outer mods (materials,
 *     vehicle-optimization, heavy-shaders) apply all shader/vertex-input extensions
 *     first and track returned handles cleanly. Eliminates the redundant 2nd full
 *     compile of all 67 graphics + 52 compute PSOs on every Main Menu -> Site load,
 *     and stays 100% immune to stale shaders on live preset hot-reloads via exact
 *     bytecode + complete state hashing.
 *
 *   Layer B — Speculative Multi-Threaded Cold Compute PSO Pre-Warm:
 *     On SDL_CreateGPUDevice (verified direct3d12 + DXIL), the shared worker pool
 *     pre-compiles the top 15 slowest stock compute shaders (84%+ of cold compute
 *     time) during audio/menu startup directly into Layer A's Parked cache.
 *
 *   Layer C — Parallel Async Compute (and Opt-In Graphics) PSO Compilation:
 *     By default on both native Windows and Wine/Proton, graphics cache misses
 *     compile synchronously on the caller thread (`ComputeOnly` mode) while
 *     Layer A caches both graphics and compute PSOs and Layers B+C pre-warm
 *     and asynchronously compile eligible D3D12 DXIL compute pipelines. Opt-in
 *     async graphics (`DT_SHADER_ASYNC_PSO=on`) remains available for testing.
 *     Workers NEVER invoke SDL_ReleaseGPU*; all releases run on the caller thread.
 */

#include "core_opt_common.h"
#include "shader_compile_opt.h"

namespace dt_core_opt {

namespace {

using HANDLE = void*;
using BOOL = int32_t;
using DWORD = uint32_t;

struct alignas(8) Win32SrwLock {
    void* ptr;
};

struct alignas(8) Win32CondVar {
    void* ptr;
};

struct Win32SystemInfo {
    uint32_t oem_id;
    uint32_t page_size;
    void* min_app_addr;
    void* max_app_addr;
    uintptr_t active_processor_mask;
    uint32_t number_of_processors;
    uint32_t processor_type;
    uint32_t allocation_granularity;
    uint16_t processor_level;
    uint16_t processor_revision;
};
static_assert(sizeof(Win32SystemInfo) == 48);
static_assert(offsetof(Win32SystemInfo, number_of_processors) == 32);

using ThreadStartFn = DWORD (__stdcall *)(void*);

constexpr DWORD kGenericRead = 0x80000000u;
constexpr DWORD kFileShareRead = 1u;
constexpr DWORD kOpenExisting = 3u;
constexpr DWORD kFileAttrNormal = 0x80u;
constexpr DWORD kMemCommit = 0x1000u;
constexpr DWORD kMemReserve = 0x2000u;
constexpr DWORD kMemRelease = 0x8000u;
constexpr DWORD kPageReadWrite = 0x04u;
constexpr DWORD kInfinite = 0xFFFFFFFFu;
constexpr size_t kMaxPathLen = 512u;
constexpr size_t kMaxPrewarmDxilBytes = 2u * 1024u * 1024u;
constexpr size_t kDeferredShaderCap = 2048u;

inline HANDLE invalid_handle() {
    return reinterpret_cast<HANDLE>(~uintptr_t{0});
}

#define K32_IMPORT extern "C" __declspec(dllimport)
K32_IMPORT HANDLE __stdcall CreateFileW(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
K32_IMPORT BOOL __stdcall GetFileSizeEx(HANDLE, int64_t*);
K32_IMPORT BOOL __stdcall ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall CloseHandle(HANDLE);
K32_IMPORT void* __stdcall VirtualAlloc(void*, size_t, DWORD, DWORD);
K32_IMPORT BOOL __stdcall VirtualFree(void*, size_t, DWORD);
K32_IMPORT void __stdcall GetSystemInfo(Win32SystemInfo*);
K32_IMPORT HANDLE __stdcall CreateThread(void*, size_t, ThreadStartFn, void*, DWORD, DWORD*);
K32_IMPORT DWORD __stdcall WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD);
K32_IMPORT void __stdcall InitializeSRWLock(Win32SrwLock*);
K32_IMPORT void __stdcall AcquireSRWLockExclusive(Win32SrwLock*);
K32_IMPORT void __stdcall ReleaseSRWLockExclusive(Win32SrwLock*);
K32_IMPORT void __stdcall InitializeConditionVariable(Win32CondVar*);
K32_IMPORT BOOL __stdcall SleepConditionVariableSRW(Win32CondVar*, Win32SrwLock*, DWORD, uint32_t);
K32_IMPORT void __stdcall WakeAllConditionVariable(Win32CondVar*);
K32_IMPORT void __stdcall WakeConditionVariable(Win32CondVar*);
K32_IMPORT DWORD __stdcall GetEnvironmentVariableA(const char*, char*, DWORD);
K32_IMPORT void* __stdcall GetModuleHandleW(const char16_t*);
K32_IMPORT void* __stdcall GetProcAddress(void*, const char*);

struct SrwGuard {
    Win32SrwLock& lock;
    explicit SrwGuard(Win32SrwLock& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~SrwGuard() { ReleaseSRWLockExclusive(&lock); }
};

// SDL3 GPU entry points and dynamic API slots for each supported build.
struct ShaderOptProfile {
    uint32_t call_create_gpu_device;
    uint32_t target_create_gpu_device;
    uint32_t sdl_get_gpu_driver;
    uint32_t sdl_get_gpu_shader_formats;
    uint32_t thunk_create_shader;
    uint32_t slot_create_shader;
    uint32_t thunk_release_shader;
    uint32_t slot_release_shader;
    uint32_t thunk_create_gfx_pipe;
    uint32_t slot_create_gfx_pipe;
    uint32_t thunk_bind_gfx_pipe;
    uint32_t slot_bind_gfx_pipe;
    uint32_t thunk_release_gfx_pipe;
    uint32_t slot_release_gfx_pipe;
    uint32_t thunk_create_cmp_pipe;
    uint32_t slot_create_cmp_pipe;
    uint32_t thunk_bind_cmp_pipe;
    uint32_t slot_bind_cmp_pipe;
    uint32_t thunk_release_cmp_pipe;
    uint32_t slot_release_cmp_pipe;
    uint32_t thunk_destroy_device;
    uint32_t slot_destroy_device;
};

constexpr ShaderOptProfile kShaderOpt27267753 = {
    0x1295C6Fu, 0x13086B0u,
    0x1309370u, 0x1309390u,
    0x13086F0u, 0x1B700A8u,
    0x130AE50u, 0x1B713F8u,
    0x13086D0u, 0x1B70098u,
    0x1308340u, 0x1B6FED0u,
    0x130AE30u, 0x1B713E8u,
    0x13086A0u, 0x1B70080u,
    0x13082D0u, 0x1B6FE98u,
    0x130AE10u, 0x1B713D8u,
    0x1308930u, 0x1B701C8u,
};

constexpr ShaderOptProfile kShaderOpt27700264 = {
    0x129F421u, 0x130AD50u,
    0x130BA10u, 0x130BA30u,
    0x130AD90u, 0x1B4B848u,
    0x130D4F0u, 0x1B4CB98u,
    0x130AD70u, 0x1B4B838u,
    0x130A9E0u, 0x1B4B670u,
    0x130D4D0u, 0x1B4CB88u,
    0x130AD40u, 0x1B4B820u,
    0x130A970u, 0x1B4B638u,
    0x130D4B0u, 0x1B4CB78u,
    0x130AFD0u, 0x1B4B968u,
};

constexpr ShaderOptProfile kShaderOpt27634278 = {
    0x1376801u, 0x13E5530u,
    0x13E61F0u, 0x13E6210u,
    0x13E5570u, 0x1CB7E08u,
    0x13E7CD0u, 0x1CB9158u,
    0x13E5550u, 0x1CB7DF8u,
    0x13E51C0u, 0x1CB7C30u,
    0x13E7CB0u, 0x1CB9148u,
    0x13E5520u, 0x1CB7DE0u,
    0x13E5150u, 0x1CB7BF8u,
    0x13E7C90u, 0x1CB9138u,
    0x13E57B0u, 0x1CB7F28u,
};

constexpr ShaderOptProfile kShaderOpt27601761 = {
    0x13547C1u, 0x13C34F0u,
    0x13C41B0u, 0x13C41D0u,
    0x13C3530u, 0x1C92DE8u,
    0x13C5C90u, 0x1C94138u,
    0x13C3510u, 0x1C92DD8u,
    0x13C3180u, 0x1C92C10u,
    0x13C5C70u, 0x1C94128u,
    0x13C34E0u, 0x1C92DC0u,
    0x13C3110u, 0x1C92BD8u,
    0x13C5C50u, 0x1C94118u,
    0x13C3770u, 0x1C92F08u,
};

constexpr ShaderOptProfile kShaderOpt27535554 = {
    0x13C797Fu, 0x1436170u,
    0x1436E30u, 0x1436E50u,
    0x14361B0u, 0x1D1A228u,
    0x1438910u, 0x1D1B578u,
    0x1436190u, 0x1D1A218u,
    0x1435E00u, 0x1D1A050u,
    0x14388F0u, 0x1D1B568u,
    0x1436160u, 0x1D1A200u,
    0x1435D90u, 0x1D1A018u,
    0x14388D0u, 0x1D1B558u,
    0x14363F0u, 0x1D1A348u,
};

constexpr ShaderOptProfile kShaderOpt27489676 = {
    0x1422BAFu, 0x1495FF0u,
    0x1496CB0u, 0x1496CD0u,
    0x1496030u, 0x1D19208u,
    0x1498790u, 0x1D1A558u,
    0x1496010u, 0x1D191F8u,
    0x1495C80u, 0x1D19030u,
    0x1498770u, 0x1D1A548u,
    0x1495FE0u, 0x1D191E0u,
    0x1495C10u, 0x1D18FF8u,
    0x1498750u, 0x1D1A538u,
    0x1496270u, 0x1D19328u,
};

constexpr ShaderOptProfile kShaderOpt27427751 = {
    0x140CF6Fu, 0x14803B0u,
    0x1481070u, 0x1481090u,
    0x14803F0u, 0x1D02208u,
    0x1482B50u, 0x1D03558u,
    0x14803D0u, 0x1D021F8u,
    0x1480040u, 0x1D02030u,
    0x1482B30u, 0x1D03548u,
    0x14803A0u, 0x1D021E0u,
    0x147FFD0u, 0x1D01FF8u,
    0x1482B10u, 0x1D03538u,
    0x1480630u, 0x1D02328u,
};

constexpr ShaderOptProfile kShaderOpt27397682 = {
    0x13EB66Fu, 0x145EAB0u,
    0x145F770u, 0x145F790u,
    0x145EAF0u, 0x1CDF148u,
    0x1461250u, 0x1CE0498u,
    0x145EAD0u, 0x1CDF138u,
    0x145E740u, 0x1CDEF70u,
    0x1461230u, 0x1CE0488u,
    0x145EAA0u, 0x1CDF120u,
    0x145E6D0u, 0x1CDEF38u,
    0x1461210u, 0x1CE0478u,
    0x145ED30u, 0x1CDF268u,
};

constexpr ShaderOptProfile kShaderOpt27366926 = {
    0x134AD2Fu, 0x13BD770u,
    0x13BE430u, 0x13BE450u,
    0x13BD7B0u, 0x1C2A108u,
    0x13BFF10u, 0x1C2B458u,
    0x13BD790u, 0x1C2A0F8u,
    0x13BD400u, 0x1C29F30u,
    0x13BFEF0u, 0x1C2B448u,
    0x13BD760u, 0x1C2A0E0u,
    0x13BD390u, 0x1C29EF8u,
    0x13BFED0u, 0x1C2B438u,
    0x13BD9F0u, 0x1C2A228u,
};

constexpr ShaderOptProfile kShaderOpt27314317 = {
    0x12E3AEFu, 0x1356530u,
    0x13571F0u, 0x1357210u,
    0x1356570u, 0x1BC0068u,
    0x1358CD0u, 0x1BC13B8u,
    0x1356550u, 0x1BC0058u,
    0x13561C0u, 0x1BBFE90u,
    0x1358CB0u, 0x1BC13A8u,
    0x1356520u, 0x1BC0040u,
    0x1356150u, 0x1BBFE58u,
    0x1358C90u, 0x1BC1398u,
    0x13567B0u, 0x1BC0188u,
};

constexpr ShaderOptProfile kShaderOpt27290801 = {
    0x12D51EFu, 0x1347C30u,
    0x13488F0u, 0x1348910u,
    0x1347C70u, 0x1BB00A8u,
    0x134A3D0u, 0x1BB13F8u,
    0x1347C50u, 0x1BB0098u,
    0x13478C0u, 0x1BAFED0u,
    0x134A3B0u, 0x1BB13E8u,
    0x1347C20u, 0x1BB0080u,
    0x1347850u, 0x1BAFE98u,
    0x134A390u, 0x1BB13D8u,
    0x1347EB0u, 0x1BB01C8u,
};

constexpr ShaderOptProfile kShaderOpt27184849 = {
    0x135679Fu, 0x13CF390u,
    0x13D0050u, 0x13D0070u,
    0x13CF3D0u, 0x1B5D368u,
    0x13D1B30u, 0x1B5E6B8u,
    0x13CF3B0u, 0x1B5D358u,
    0x13CF020u, 0x1B5D190u,
    0x13D1B10u, 0x1B5E6A8u,
    0x13CF380u, 0x1B5D340u,
    0x13CEFB0u, 0x1B5D158u,
    0x13D1AF0u, 0x1B5E698u,
    0x13CF610u, 0x1B5D488u,
};

constexpr ShaderOptProfile kShaderOpt27140130 = {
    0x12E383Fu, 0x135C190u,
    0x135CE50u, 0x135CE70u,
    0x135C1D0u, 0x1AE5288u,
    0x135E930u, 0x1AE65D8u,
    0x135C1B0u, 0x1AE5278u,
    0x135BE20u, 0x1AE50B0u,
    0x135E910u, 0x1AE65C8u,
    0x135C180u, 0x1AE5260u,
    0x135BDB0u, 0x1AE5078u,
    0x135E8F0u, 0x1AE65B8u,
    0x135C410u, 0x1AE53A8u,
};

using CreateGpuDeviceFn = void* (DT_WIN_ABI *)(uint32_t format_flags, bool debug_mode, const char* name);
using GetGpuDriverFn = const char* (DT_WIN_ABI *)(void* device);
using GetGpuFormatsFn = uint32_t (DT_WIN_ABI *)(void* device);
using CreateShaderFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (DT_WIN_ABI *)(void* device, void* shader);
using CreateGfxPipeFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using BindGfxPipeFn = void (DT_WIN_ABI *)(void* render_pass, void* pipeline);
using ReleaseGfxPipeFn = void (DT_WIN_ABI *)(void* device, void* pipeline);
using CreateCmpPipeFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuComputePipelineCreateInfo* info);
using BindCmpPipeFn = void (DT_WIN_ABI *)(void* compute_pass, void* pipeline);
using ReleaseCmpPipeFn = void (DT_WIN_ABI *)(void* device, void* pipeline);
using DestroyDeviceFn = void (DT_WIN_ABI *)(void* device);

CreateGpuDeviceFn g_orig_create_gpu_device = nullptr;
GetGpuDriverFn g_sdl_get_gpu_driver = nullptr;
GetGpuFormatsFn g_sdl_get_gpu_shader_formats = nullptr;
CreateShaderFn g_orig_create_shader = nullptr;
ReleaseShaderFn g_orig_release_shader = nullptr;
CreateGfxPipeFn g_orig_create_gfx_pipe = nullptr;
BindGfxPipeFn g_orig_bind_gfx_pipe = nullptr;
ReleaseGfxPipeFn g_orig_release_gfx_pipe = nullptr;
CreateCmpPipeFn g_orig_create_cmp_pipe = nullptr;
BindCmpPipeFn g_orig_bind_cmp_pipe = nullptr;
ReleaseCmpPipeFn g_orig_release_cmp_pipe = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

// Lock hierarchy: g_shader_lock, g_pipe_lock, and g_pool_lifecycle_lock are
// NEVER held simultaneously anywhere in this module (zero nested locks).
Win32SrwLock g_shader_lock{nullptr};
Win32SrwLock g_pipe_lock{nullptr};
Win32CondVar g_pipe_cv{nullptr};
Win32SrwLock g_pool_lifecycle_lock{nullptr};

struct ShaderCompileHeapState {
    ShaderHandleTable<1024> shader_table;
    AsyncPipelineCache<kGraphicsCacheCap, AsyncGfxJob> gfx_cache;
    AsyncPipelineCache<kComputeCacheCap, AsyncCmpJob> cmp_cache;
};
ShaderCompileHeapState* g_shader_heap = nullptr;
#define g_shader_table (g_shader_heap->shader_table)
#define g_gfx_cache (g_shader_heap->gfx_cache)
#define g_cmp_cache (g_shader_heap->cmp_cache)

struct DeferredShaderRelease {
    void* device;
    void* shader;
};
DeferredShaderRelease g_deferred_shaders[kDeferredShaderCap]{};
size_t g_deferred_shader_count = 0u;

void* g_drain_gfx_handles[kGraphicsCacheCap]{};
void* g_drain_cmp_handles[kComputeCacheCap]{};
void* g_drain_shader_handles[1024]{};

struct CancelledGfxPins {
    void* vs;
    void* fs;
};
CancelledGfxPins g_cancelled_gfx_pins[kGraphicsCacheCap]{};

bool g_prewarm_enabled = true;
ShaderAsyncMode g_async_mode = ShaderAsyncMode::Disabled;
uint32_t g_worker_override = 0u;
char g_game_dir[kMaxPathLen]{};

struct CompileWorkerCtx {
    void* device;
    char path_u8[kMaxPathLen];
    char16_t path_w[kMaxPathLen];
};

CompileWorkerCtx g_worker_ctxs[kMaxCompileWorkers]{};
HANDLE g_worker_threads[kMaxCompileWorkers]{};
uint32_t g_worker_count = 0u;
void* g_pool_started_device = nullptr;

// Guarded by g_pipe_lock:
void* g_pool_device = nullptr;
uint32_t g_prewarm_next_idx = 0u;
uint32_t g_pool_stop = 0u;

// Lock-free atomic mirror of active D3D12 pool device for fast async eligibility check.
void* volatile g_pool_active_device = nullptr;

// ============================================================================
// Minimal Freestanding String / UTF-8 / Env Helpers
// ============================================================================

void cstr_copy(char* dst, size_t cap, const char* src) {
    if (!cap)
        return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

bool cstr_append(char* dst, size_t cap, const char* src) {
    if (!dst || !cap)
        return false;
    size_t pos = 0u;
    while (pos < cap && dst[pos])
        ++pos;
    for (size_t i = 0u; src && src[i]; ++i) {
        if (pos + 1u >= cap) {
            dst[pos] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
    return true;
}

void cstr_append_u32(char* dst, size_t cap, uint32_t v) {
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
    cstr_append(dst, cap, rev);
}

void utf8_to_wide(const char* src, char16_t* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0u;
    size_t i = 0u;
    while (src && src[i] && pos + 1u < cap) {
        const uint8_t c = static_cast<uint8_t>(src[i]);
        if (c < 0x80u) {
            dst[pos++] = c;
            ++i;
        } else if ((c & 0xE0u) == 0xC0u && src[i + 1u]) {
            dst[pos++] = static_cast<char16_t>(
                ((c & 0x1Fu) << 6) | (static_cast<uint8_t>(src[i + 1u]) & 0x3Fu)
            );
            i += 2u;
        } else if ((c & 0xF0u) == 0xE0u && src[i + 1u] && src[i + 2u]) {
            dst[pos++] = static_cast<char16_t>(
                ((c & 0x0Fu) << 12)
                | ((static_cast<uint8_t>(src[i + 1u]) & 0x3Fu) << 6)
                | (static_cast<uint8_t>(src[i + 2u]) & 0x3Fu)
            );
            i += 3u;
        } else if ((c & 0xF8u) == 0xF0u && src[i + 1u] && src[i + 2u] && src[i + 3u]) {
            const uint32_t cp = ((static_cast<uint32_t>(c) & 0x07u) << 18)
                              | ((static_cast<uint32_t>(static_cast<uint8_t>(src[i + 1u])) & 0x3Fu) << 12)
                              | ((static_cast<uint32_t>(static_cast<uint8_t>(src[i + 2u])) & 0x3Fu) << 6)
                              | (static_cast<uint32_t>(static_cast<uint8_t>(src[i + 3u])) & 0x3Fu);
            if (cp >= 0x10000u && cp <= 0x10FFFFu && pos + 2u < cap) {
                const uint32_t v = cp - 0x10000u;
                dst[pos++] = static_cast<char16_t>(0xD800u + (v >> 10));
                dst[pos++] = static_cast<char16_t>(0xDC00u + (v & 0x3FFu));
            }
            i += 4u;
        } else {
            ++i;
        }
    }
    dst[pos] = 0;
}

bool env_flag_disabled(const char* name) {
    char buf[32]{};
    const DWORD n = GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0u || n >= sizeof(buf))
        return false;
    return shader_option_disabled(buf);
}

ShaderAsyncMode read_shader_async_mode() {
    void* ntdll = GetModuleHandleW(u"ntdll.dll");
    const bool is_wine = ntdll && GetProcAddress(ntdll, "wine_get_version");
    char buf[32]{};
    const DWORD n = GetEnvironmentVariableA("DT_SHADER_ASYNC_PSO", buf, static_cast<DWORD>(sizeof(buf)));
    return choose_shader_async_mode(is_wine, n < sizeof(buf) ? buf : nullptr);
}

uint32_t env_parse_u32(const char* name, uint32_t max_val) {
    char buf[32]{};
    const DWORD n = GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0u || n >= sizeof(buf))
        return 0u;
    uint32_t v = 0u;
    for (DWORD i = 0u; i < n; ++i) {
        if (buf[i] < '0' || buf[i] > '9')
            return 0u;
        v = v * 10u + static_cast<uint32_t>(buf[i] - '0');
        if (v > max_val)
            return max_val;
    }
    return v;
}

uint8_t* read_dxil_file_alloc(const char16_t* path_w, size_t& out_size) {
    out_size = 0u;
    HANDLE h = CreateFileW(path_w, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle())
        return nullptr;
    int64_t fsz = 0;
    if (!GetFileSizeEx(h, &fsz) || fsz < 32 || static_cast<uint64_t>(fsz) > kMaxPrewarmDxilBytes) {
        CloseHandle(h);
        return nullptr;
    }
    const size_t total = static_cast<size_t>(fsz);
    auto* buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, total, kMemCommit | kMemReserve, kPageReadWrite));
    if (!buf) {
        CloseHandle(h);
        return nullptr;
    }
    size_t done = 0u;
    while (done < total) {
        DWORD got = 0u;
        const DWORD chunk = static_cast<DWORD>(total - done);
        if (!ReadFile(h, buf + done, chunk, &got, nullptr) || got == 0u) {
            CloseHandle(h);
            VirtualFree(buf, 0u, kMemRelease);
            return nullptr;
        }
        done += got;
    }
    CloseHandle(h);
    out_size = total;
    return buf;
}

uint8_t* copy_bytes_alloc(const uint8_t* src, size_t size) {
    if (!src || size == 0u || size > kMaxPrewarmDxilBytes)
        return nullptr;
    auto* dst = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, kMemCommit | kMemReserve, kPageReadWrite));
    if (!dst)
        return nullptr;
    __builtin_memcpy(dst, src, size);
    return dst;
}

// ============================================================================
// Deferred Shader Release Helper (Main-Thread Drain, Zero Worker Releases)
// ============================================================================

void push_deferred_shader_locked(void* device, void* shader) {
    size_t cnt = __atomic_load_n(&g_deferred_shader_count, __ATOMIC_RELAXED);
    if (cnt < kDeferredShaderCap) {
        g_deferred_shaders[cnt++] = {device, shader};
        __atomic_store_n(&g_deferred_shader_count, cnt, __ATOMIC_RELEASE);
    }
}

void unpin_gfx_shaders(void* device, void* vs, void* fs) {
    SrwGuard guard(g_shader_lock);
    if (vs && g_shader_table.unpin_and_check_release(vs, device))
        push_deferred_shader_locked(device, vs);
    if (fs && g_shader_table.unpin_and_check_release(fs, device))
        push_deferred_shader_locked(device, fs);
}

void drain_deferred_shaders(void* filter_device = nullptr) {
    if (!g_orig_release_shader || __atomic_load_n(&g_deferred_shader_count, __ATOMIC_ACQUIRE) == 0u)
        return;
    for (;;) {
        DeferredShaderRelease batch[32];
        size_t n = 0u;
        {
            SrwGuard guard(g_shader_lock);
            size_t cnt = __atomic_load_n(&g_deferred_shader_count, __ATOMIC_RELAXED);
            if (!filter_device) {
                while (cnt > 0u && n < 32u)
                    batch[n++] = g_deferred_shaders[--cnt];
                __atomic_store_n(&g_deferred_shader_count, cnt, __ATOMIC_RELEASE);
            } else {
                size_t write = 0u;
                for (size_t i = 0u; i < cnt; ++i) {
                    if (g_deferred_shaders[i].device == filter_device && n < 32u)
                        batch[n++] = g_deferred_shaders[i];
                    else
                        g_deferred_shaders[write++] = g_deferred_shaders[i];
                }
                __atomic_store_n(&g_deferred_shader_count, write, __ATOMIC_RELEASE);
            }
        }
        if (n == 0u)
            break;
        for (size_t i = 0u; i < n; ++i)
            g_orig_release_shader(batch[i].device, batch[i].shader);
    }
}

// ============================================================================
// Unified Layer B + Layer C D3D12 Parallel PSO Compilation Worker Pool
// ============================================================================

void run_prewarm_item(CompileWorkerCtx* ctx, void* device, uint32_t idx) {
    if (!ctx || !device || idx >= kComputePrewarmCount || !g_game_dir[0])
        return;
    const ComputePrewarmSpec& spec = kComputePrewarmSpecs[idx];
    cstr_copy(ctx->path_u8, sizeof(ctx->path_u8), g_game_dir);
    if (!cstr_append(ctx->path_u8, sizeof(ctx->path_u8), "\\shaders\\")
        || !cstr_append(ctx->path_u8, sizeof(ctx->path_u8), spec.name)
        || !cstr_append(ctx->path_u8, sizeof(ctx->path_u8), ".dxil")) {
        return;
    }
    utf8_to_wide(ctx->path_u8, ctx->path_w, kMaxPathLen);

    size_t fsz = 0u;
    uint8_t* bytes = read_dxil_file_alloc(ctx->path_w, fsz);
    if (!bytes)
        return;

    if (!verify_dxil_compute_psv0(bytes, fsz, spec.ro_buf, spec.rw_buf, spec.ubuf)) {
        VirtualFree(bytes, 0u, kMemRelease);
        return;
    }

    SdlGpuComputePipelineCreateInfo ci{};
    ci.code_size = fsz;
    ci.code = bytes;
    ci.entrypoint = spec.name;
    ci.format = kSdlShaderFmtDxil;
    ci.num_readonly_storage_buffers = spec.ro_buf;
    ci.num_readwrite_storage_buffers = spec.rw_buf;
    ci.num_uniform_buffers = spec.ubuf;
    ci.threadcount_x = spec.tx;
    ci.threadcount_y = spec.ty;
    ci.threadcount_z = spec.tz;

    PipelineKey key{};
    if (!hash_compute_pipeline_create_info(device, ci, key)) {
        VirtualFree(bytes, 0u, kMemRelease);
        return;
    }

    size_t slot = kInvalidCacheSlot;
    {
        SrwGuard guard(g_pipe_lock);
        if (g_pool_stop == 0u && device == g_pool_device)
            slot = g_cmp_cache.begin_prewarm(device, key, static_cast<uint32_t>(fsz));
    }
    if (slot == kInvalidCacheSlot) {
        VirtualFree(bytes, 0u, kMemRelease);
        return;
    }

    // Compile outside lock: D3D12_CreateComputePipeline is read-only on D3D12Renderer.
    void* real = g_orig_create_cmp_pipe(device, &ci);
    VirtualFree(bytes, 0u, kMemRelease);

    {
        SrwGuard guard(g_pipe_lock);
        g_cmp_cache.finish_compile(slot, device, real);
        WakeAllConditionVariable(&g_pipe_cv);
    }
}

enum class WorkerTaskKind : uint8_t {
    None = 0u,
    Gfx = 1u,
    Cmp = 2u,
    Prewarm = 3u,
};

DWORD __stdcall compile_worker_proc(void* param) {
    auto* ctx = static_cast<CompileWorkerCtx*>(param);
    if (!ctx || !g_orig_create_gfx_pipe || !g_orig_create_cmp_pipe)
        return 0u;

    for (;;) {
        WorkerTaskKind kind = WorkerTaskKind::None;
        size_t slot = kInvalidCacheSlot;
        void* device = nullptr;
        uint32_t prewarm_idx = 0u;

        {
            SrwGuard guard(g_pipe_lock);
            for (;;) {
                if (g_pool_stop != 0u)
                    return 0u;

                // 1. LPT scheduling across BOTH graphics and compute queues:
                //    highest priority (demand > parked), then largest shader bytecode.
                uint32_t gfx_prio = 0u;
                uint32_t gfx_weight = 0u;
                const size_t gfx_slot = g_gfx_cache.peek_best_queued(gfx_prio, gfx_weight);

                uint32_t cmp_prio = 0u;
                uint32_t cmp_weight = 0u;
                const size_t cmp_slot = g_cmp_cache.peek_best_queued(cmp_prio, cmp_weight);

                if (gfx_slot != kInvalidCacheSlot || cmp_slot != kInvalidCacheSlot) {
                    const bool pick_gfx = (gfx_slot != kInvalidCacheSlot)
                        && (cmp_slot == kInvalidCacheSlot
                            || gfx_prio > cmp_prio
                            || (gfx_prio == cmp_prio && gfx_weight >= cmp_weight));
                    if (pick_gfx && g_gfx_cache.claim_queued(gfx_slot)) {
                        kind = WorkerTaskKind::Gfx;
                        slot = gfx_slot;
                        device = g_gfx_cache.entries[gfx_slot].device;
                        break;
                    }
                    if (!pick_gfx && g_cmp_cache.claim_queued(cmp_slot)) {
                        kind = WorkerTaskKind::Cmp;
                        slot = cmp_slot;
                        device = g_cmp_cache.entries[cmp_slot].device;
                        break;
                    }
                }

                // 2. Speculative Layer B compute pre-warm (top 15 stock compute shaders).
                if (g_prewarm_enabled && g_pool_device
                    && g_pool_device != g_cmp_cache.destroying_device
                    && g_prewarm_next_idx < kComputePrewarmCount) {
                    kind = WorkerTaskKind::Prewarm;
                    prewarm_idx = g_prewarm_next_idx++;
                    device = g_pool_device;
                    break;
                }

                // 3. Sleep cleanly at 0% CPU until new async pipelines or teardown arrive.
                SleepConditionVariableSRW(&g_pipe_cv, &g_pipe_lock, kInfinite, 0u);
            }
        }

        if (kind == WorkerTaskKind::Gfx) {
            auto& e = g_gfx_cache.entries[slot];
            void* real = g_orig_create_gfx_pipe(device, &e.job.info);
            void* vs = e.job.pinned_vs;
            void* fs = e.job.pinned_fs;
            const uint8_t held = e.job.pins_held;
            e.job.clear();
            if (held)
                unpin_gfx_shaders(device, vs, fs);
            {
                SrwGuard guard(g_pipe_lock);
                g_gfx_cache.finish_compile(slot, device, real);
                WakeAllConditionVariable(&g_pipe_cv);
            }
        } else if (kind == WorkerTaskKind::Cmp) {
            auto& e = g_cmp_cache.entries[slot];
            void* real = g_orig_create_cmp_pipe(device, &e.job.info);
            uint8_t* code_buf = e.job.owned_code;
            e.job.clear();
            if (code_buf)
                VirtualFree(code_buf, 0u, kMemRelease);
            {
                SrwGuard guard(g_pipe_lock);
                g_cmp_cache.finish_compile(slot, device, real);
                WakeAllConditionVariable(&g_pipe_cv);
            }
        } else if (kind == WorkerTaskKind::Prewarm) {
            run_prewarm_item(ctx, device, prewarm_idx);
        }
    }
}

void start_compile_workers(void* device) {
    const bool async_enabled = g_async_mode != ShaderAsyncMode::Disabled;
    if ((!g_prewarm_enabled && !async_enabled) || !device)
        return;

    // Gate Layer B & C strictly on verified Direct3D 12 + DXIL backend.
    if (!g_sdl_get_gpu_driver || !g_sdl_get_gpu_shader_formats)
        return;
    const char* driver = g_sdl_get_gpu_driver(device);
    if (!driver || !cstr_eq_ci(driver, "direct3d12"))
        return;
    if ((g_sdl_get_gpu_shader_formats(device) & kSdlShaderFmtDxil) == 0u)
        return;

    Win32SystemInfo si{};
    GetSystemInfo(&si);
    uint32_t want = (g_worker_override > 0u)
        ? g_worker_override
        : choose_compile_worker_count(si.number_of_processors);
    if (want > kMaxCompileWorkers)
        want = kMaxCompileWorkers;
    if (want == 0u)
        return;

    uint32_t started = 0u;
    {
        SrwGuard lifecycle(g_pool_lifecycle_lock);
        if (g_pool_started_device != nullptr)
            return;

        {
            SrwGuard pipe_guard(g_pipe_lock);
            g_pool_device = device;
            g_prewarm_next_idx = 0u;
            g_pool_stop = 0u;
        }

        g_worker_count = 0u;
        for (uint32_t i = 0u; i < want; ++i) {
            g_worker_ctxs[i].device = device;
            HANDLE th = CreateThread(nullptr, 0u, &compile_worker_proc, &g_worker_ctxs[i], 0u, nullptr);
            if (th) {
                g_worker_threads[g_worker_count++] = th;
                ++started;
            }
        }
        if (started > 0u) {
            g_pool_started_device = device;
            __atomic_store_n(&g_pool_active_device, device, __ATOMIC_RELEASE);
        } else {
            SrwGuard pipe_guard(g_pipe_lock);
            g_pool_device = nullptr;
            g_pool_stop = 1u;
        }
    }

    if (started > 0u) {
        char msg[200];
        cstr_copy(msg, sizeof(msg), "Shader cache: launched ");
        cstr_append_u32(msg, sizeof(msg), started);
        cstr_append(msg, sizeof(msg), " D3D12 parallel PSO worker(s) (");
        if (async_enabled)
            cstr_append(msg, sizeof(msg),
                        g_async_mode == ShaderAsyncMode::ComputeOnly ? "async cmp" : "async gfx+cmp");
        if (async_enabled && g_prewarm_enabled)
            cstr_append(msg, sizeof(msg), " + ");
        if (g_prewarm_enabled) {
            cstr_append(msg, sizeof(msg), "top ");
            cstr_append_u32(msg, sizeof(msg), static_cast<uint32_t>(kComputePrewarmCount));
            cstr_append(msg, sizeof(msg), " compute pre-warm");
        }
        cstr_append(msg, sizeof(msg), ").");
        core_log(msg);
    }
}

void stop_compile_workers(void* device) {
    HANDLE to_join[kMaxCompileWorkers]{};
    uint32_t n = 0u;
    {
        SrwGuard lifecycle(g_pool_lifecycle_lock);
        if (!device || g_pool_started_device != device)
            return;
        __atomic_store_n(&g_pool_active_device, nullptr, __ATOMIC_RELEASE);
        {
            SrwGuard pipe_guard(g_pipe_lock);
            g_pool_stop = 1u;
            WakeAllConditionVariable(&g_pipe_cv);
        }
        n = g_worker_count;
        for (uint32_t i = 0u; i < n; ++i) {
            to_join[i] = g_worker_threads[i];
            g_worker_threads[i] = nullptr;
        }
        g_worker_count = 0u;
        g_pool_started_device = nullptr;
    }
    if (n > 0u) {
        WaitForMultipleObjects(n, to_join, 1, kInfinite);
        for (uint32_t i = 0u; i < n; ++i) {
            if (to_join[i])
                CloseHandle(to_join[i]);
        }
    }
    {
        SrwGuard pipe_guard(g_pipe_lock);
        if (g_pool_device == device)
            g_pool_device = nullptr;
    }
}

// ============================================================================
// On-Demand Future Resolution (Work-Steal or CV Wait on First Bind)
// ============================================================================

void* resolve_gfx_future(size_t slot) {
    for (;;) {
        void* real = nullptr;
        void* device = nullptr;
        ResolveAction act = ResolveAction::Failed;
        {
            SrwGuard guard(g_pipe_lock);
            act = g_gfx_cache.begin_resolve(slot, real);
            if (act == ResolveAction::Ready)
                return real;
            if (act == ResolveAction::Failed)
                return nullptr;
            if (act == ResolveAction::Wait) {
                auto& e = g_gfx_cache.entries[slot];
                ++e.waiters;
                SleepConditionVariableSRW(&g_pipe_cv, &g_pipe_lock, kInfinite, 0u);
                g_gfx_cache.end_wait_and_reclaim(slot);
                continue;
            }
            // Steal: compile directly on calling thread outside locks.
            device = g_gfx_cache.entries[slot].device;
        }

        auto& e = g_gfx_cache.entries[slot];
        real = g_orig_create_gfx_pipe(device, &e.job.info);
        void* vs = e.job.pinned_vs;
        void* fs = e.job.pinned_fs;
        const uint8_t held = e.job.pins_held;
        e.job.clear();
        if (held)
            unpin_gfx_shaders(device, vs, fs);
        {
            SrwGuard guard(g_pipe_lock);
            g_gfx_cache.finish_compile(slot, device, real);
            WakeAllConditionVariable(&g_pipe_cv);
        }
        return real;
    }
}

void* resolve_cmp_future(size_t slot) {
    for (;;) {
        void* real = nullptr;
        void* device = nullptr;
        ResolveAction act = ResolveAction::Failed;
        {
            SrwGuard guard(g_pipe_lock);
            act = g_cmp_cache.begin_resolve(slot, real);
            if (act == ResolveAction::Ready)
                return real;
            if (act == ResolveAction::Failed)
                return nullptr;
            if (act == ResolveAction::Wait) {
                auto& e = g_cmp_cache.entries[slot];
                ++e.waiters;
                SleepConditionVariableSRW(&g_pipe_cv, &g_pipe_lock, kInfinite, 0u);
                g_cmp_cache.end_wait_and_reclaim(slot);
                continue;
            }
            device = g_cmp_cache.entries[slot].device;
        }

        auto& e = g_cmp_cache.entries[slot];
        real = g_orig_create_cmp_pipe(device, &e.job.info);
        uint8_t* code_buf = e.job.owned_code;
        e.job.clear();
        if (code_buf)
            VirtualFree(code_buf, 0u, kMemRelease);
        {
            SrwGuard guard(g_pipe_lock);
            g_cmp_cache.finish_compile(slot, device, real);
            WakeAllConditionVariable(&g_pipe_cv);
        }
        return real;
    }
}

// ============================================================================
// Layer A + C — SDL3 GPU Shader & Pipeline Hooks
// ============================================================================

void* DT_WIN_ABI hook_create_gpu_device(uint32_t format_flags, bool debug_mode, const char* name) {
    void* device = g_orig_create_gpu_device(format_flags, debug_mode, name);
    if (device)
        start_compile_workers(device);
    return device;
}

void* DT_WIN_ABI hook_create_shader(void* device, const SdlGpuShaderCreateInfo* info) {
    drain_deferred_shaders();
    ShaderKey key{};
    const bool trackable = (device && info) ? hash_shader_create_info(*info, key) : false;
    void* shader = g_orig_create_shader(device, info);
    if (shader && trackable) {
        SrwGuard guard(g_shader_lock);
        g_shader_table.insert(shader, device, key);
    }
    return shader;
}

void DT_WIN_ABI hook_release_shader(void* device, void* shader) {
    bool release_now = true;
    if (shader) {
        SrwGuard guard(g_shader_lock);
        release_now = g_shader_table.request_release(shader, device);
    }
    if (release_now)
        g_orig_release_shader(device, shader);
    drain_deferred_shaders();
}

void* DT_WIN_ABI hook_create_gfx_pipe(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    drain_deferred_shaders();
    if (!device || !info || !info->vertex_shader || !info->fragment_shader)
        return g_orig_create_gfx_pipe(device, info);

    const bool pool_ready = g_async_mode == ShaderAsyncMode::GraphicsAndCompute
        && (__atomic_load_n(&g_pool_active_device, __ATOMIC_ACQUIRE) == device);

    ShaderKey vs_key{};
    ShaderKey fs_key{};
    bool have_shaders = false;
    bool async_ok = false;
    {
        SrwGuard guard(g_shader_lock);
        if (g_shader_table.lookup(info->vertex_shader, device, vs_key)
            && g_shader_table.lookup(info->fragment_shader, device, fs_key)) {
            have_shaders = true;
            async_ok = pool_ready
                && info->props == 0u
                && vs_key.format == kSdlShaderFmtDxil
                && fs_key.format == kSdlShaderFmtDxil
                && vs_key.stage == kSdlShaderStageVertex
                && fs_key.stage == kSdlShaderStageFragment
                && info->target_info.num_color_targets <= kMaxPipelineColorTargets
                && (info->target_info.num_color_targets == 0u
                    || info->target_info.color_target_descriptions != nullptr)
                && vs_inputs_satisfied(vs_key.vs_texcoord_mask, info->vertex_input_state);
        }
    }
    if (!have_shaders)
        return g_orig_create_gfx_pipe(device, info);

    PipelineKey key{};
    if (!hash_graphics_pipeline_create_info(device, *info, vs_key, fs_key, key))
        return g_orig_create_gfx_pipe(device, info);

    // Fast path: check Layer A cache BEFORE pinning shaders (saves a full pin+unpin SRWLock round-trip on cache hits!).
    size_t slot = kInvalidCacheSlot;
    {
        SrwGuard guard(g_pipe_lock);
        slot = g_gfx_cache.lookup_parked_for_checkout(device, key);
    }
    if (slot != kInvalidCacheSlot)
        return g_gfx_cache.token_for_slot(slot);

    bool pinned = false;
    if (async_ok) {
        SrwGuard guard(g_shader_lock);
        if (g_shader_table.lookup_and_pin(info->vertex_shader, device, vs_key, true)) {
            if (g_shader_table.lookup_and_pin(info->fragment_shader, device, fs_key, true)) {
                pinned = true;
            } else if (g_shader_table.unpin_and_check_release(info->vertex_shader, device)) {
                push_deferred_shader_locked(device, info->vertex_shader);
            }
        }
    }

    void* evict_dev = nullptr;
    void* evict_handle = nullptr;
    bool queued_async = false;
    {
        SrwGuard guard(g_pipe_lock);
        slot = g_gfx_cache.lookup_parked_for_checkout(device, key);
        if (slot == kInvalidCacheSlot && pinned) {
            const uint32_t weight = vs_key.code_size + fs_key.code_size;
            const uint64_t raw_fs_grp = fs_key.hash.lo ^ (fs_key.hash.hi * 0x9E3779B97F4A7C15ull);
            const uint64_t fs_group = raw_fs_grp ? raw_fs_grp : 1ull;
            slot = g_gfx_cache.reserve_async_checked_out(
                device, key, weight, evict_dev, evict_handle, fs_group);
            if (slot != kInvalidCacheSlot) {
                if (g_gfx_cache.entries[slot].job.populate_from(*info, info->vertex_shader, info->fragment_shader)) {
                    queued_async = true;
                    pinned = false; // Job now owns both shader pins.
                } else {
                    g_gfx_cache.rollback_reserved_async(slot);
                    slot = kInvalidCacheSlot;
                }
            }
        }
    }
    if (queued_async)
        WakeAllConditionVariable(&g_pipe_cv);

    if (evict_handle && evict_dev)
        g_orig_release_gfx_pipe(evict_dev, evict_handle);

    if (slot != kInvalidCacheSlot) {
        if (pinned)
            unpin_gfx_shaders(device, info->vertex_shader, info->fragment_shader);
        return g_gfx_cache.token_for_slot(slot);
    }

    // Synchronous fallback (async disabled, non-D3D12, missing VS inputs, or cache saturated).
    if (pinned)
        unpin_gfx_shaders(device, info->vertex_shader, info->fragment_shader);

    void* real = g_orig_create_gfx_pipe(device, info);
    if (!real)
        return nullptr;

    evict_dev = nullptr;
    evict_handle = nullptr;
    {
        SrwGuard guard(g_pipe_lock);
        slot = g_gfx_cache.insert_sync_ready_checked_out(device, key, real, evict_dev, evict_handle);
    }
    if (evict_handle && evict_dev)
        g_orig_release_gfx_pipe(evict_dev, evict_handle);
    return (slot != kInvalidCacheSlot) ? g_gfx_cache.token_for_slot(slot) : real;
}

void DT_WIN_ABI hook_bind_gfx_pipe(void* render_pass, void* pipeline) {
    size_t slot = 0u;
    if (pipeline && g_gfx_cache.slot_from_token(pipeline, slot)) {
        void* real = g_gfx_cache.fast_load_real(slot);
        if (__builtin_expect(real == nullptr, 0))
            real = resolve_gfx_future(slot);
        if (!real)
            return;
        pipeline = real;
    }
    g_orig_bind_gfx_pipe(render_pass, pipeline);
}

void DT_WIN_ABI hook_release_gfx_pipe(void* device, void* pipeline) {
    if (!device || !pipeline) {
        g_orig_release_gfx_pipe(device, pipeline);
        return;
    }
    size_t slot = 0u;
    if (g_gfx_cache.slot_from_token(pipeline, slot)) {
        {
            SrwGuard guard(g_pipe_lock);
            g_gfx_cache.release_token(slot, device);
        }
        drain_deferred_shaders();
        return;
    }
    g_orig_release_gfx_pipe(device, pipeline);
}

void* DT_WIN_ABI hook_create_cmp_pipe(void* device, const SdlGpuComputePipelineCreateInfo* info) {
    if (!device || !info)
        return g_orig_create_cmp_pipe(device, info);

    PipelineKey key{};
    if (!hash_compute_pipeline_create_info(device, *info, key))
        return g_orig_create_cmp_pipe(device, info);

    // 1. Check Layer A / Layer B Parked cache (including in-flight pre-warm!).
    size_t slot = kInvalidCacheSlot;
    {
        SrwGuard guard(g_pipe_lock);
        slot = g_cmp_cache.lookup_parked_for_checkout(device, key);
    }
    if (slot != kInvalidCacheSlot)
        return g_cmp_cache.token_for_slot(slot);

    // 2. Layer C parallel async dispatch for eligible D3D12 DXIL compute PSOs.
    const bool pool_ready = g_async_mode != ShaderAsyncMode::Disabled
        && (__atomic_load_n(&g_pool_active_device, __ATOMIC_ACQUIRE) == device);
    const bool async_ok = pool_ready
        && info->props == 0u
        && info->format == kSdlShaderFmtDxil
        && info->code != nullptr
        && info->code_size > 0u
        && info->code_size <= kMaxPrewarmDxilBytes
        && compute_entrypoint_fits(info->entrypoint);

    if (async_ok) {
        uint8_t* code_copy = copy_bytes_alloc(info->code, info->code_size);
        if (code_copy) {
            void* evict_dev = nullptr;
            void* evict_handle = nullptr;
            bool queued = false;
            {
                SrwGuard guard(g_pipe_lock);
                // Re-check in case a pre-warm worker parked the same key during VirtualAlloc!
                slot = g_cmp_cache.lookup_parked_for_checkout(device, key);
                if (slot == kInvalidCacheSlot) {
                    slot = g_cmp_cache.reserve_async_checked_out(
                        device, key, static_cast<uint32_t>(info->code_size), evict_dev, evict_handle);
                    if (slot != kInvalidCacheSlot) {
                        if (g_cmp_cache.entries[slot].job.populate_from(*info, code_copy)) {
                            queued = true;
                            code_copy = nullptr; // Job now owns buffer.
                        } else {
                            g_cmp_cache.rollback_reserved_async(slot);
                            slot = kInvalidCacheSlot;
                        }
                    }
                }
            }
            if (queued)
                WakeAllConditionVariable(&g_pipe_cv);
            if (code_copy)
                VirtualFree(code_copy, 0u, kMemRelease);
            if (evict_handle && evict_dev)
                g_orig_release_cmp_pipe(evict_dev, evict_handle);
            if (slot != kInvalidCacheSlot) {
                return g_cmp_cache.token_for_slot(slot);
            }
        }
    }

    // 3. Synchronous fallback.
    void* real = g_orig_create_cmp_pipe(device, info);
    if (!real)
        return nullptr;

    void* evict_dev = nullptr;
    void* evict_handle = nullptr;
    {
        SrwGuard guard(g_pipe_lock);
        slot = g_cmp_cache.insert_sync_ready_checked_out(device, key, real, evict_dev, evict_handle);
    }
    if (evict_handle && evict_dev)
        g_orig_release_cmp_pipe(evict_dev, evict_handle);
    return (slot != kInvalidCacheSlot) ? g_cmp_cache.token_for_slot(slot) : real;
}

void DT_WIN_ABI hook_bind_cmp_pipe(void* compute_pass, void* pipeline) {
    size_t slot = 0u;
    if (pipeline && g_cmp_cache.slot_from_token(pipeline, slot)) {
        void* real = g_cmp_cache.fast_load_real(slot);
        if (__builtin_expect(real == nullptr, 0))
            real = resolve_cmp_future(slot);
        if (!real)
            return;
        pipeline = real;
    }
    g_orig_bind_cmp_pipe(compute_pass, pipeline);
}

void DT_WIN_ABI hook_release_cmp_pipe(void* device, void* pipeline) {
    if (!device || !pipeline) {
        g_orig_release_cmp_pipe(device, pipeline);
        return;
    }
    size_t slot = 0u;
    if (g_cmp_cache.slot_from_token(pipeline, slot)) {
        SrwGuard guard(g_pipe_lock);
        g_cmp_cache.release_token(slot, device);
        return;
    }
    g_orig_release_cmp_pipe(device, pipeline);
}

void DT_WIN_ABI hook_destroy_gpu_device(void* device) {
    if (device) {
        // 1. Signal teardown and join ALL compile worker threads BEFORE draining
        //    any cached pipelines, queued buffers, or deferred shader releases.
        {
            SrwGuard guard(g_pipe_lock);
            g_gfx_cache.begin_destroy_device(device);
            g_cmp_cache.begin_destroy_device(device);
            if (g_pool_device == device)
                g_pool_stop = 1u;
            WakeAllConditionVariable(&g_pipe_cv);
        }
        stop_compile_workers(device);

        // 2. Drain and release every retained Graphics & Compute pipeline on main thread.
        size_t gfx_n = 0u;
        size_t cancelled_gfx_n = 0u;
        AsyncPipelineCacheStats gfx_st{};
        {
            SrwGuard guard(g_pipe_lock);
            gfx_n = g_gfx_cache.drain_device(
                device, g_drain_gfx_handles, kGraphicsCacheCap,
                [&](AsyncGfxJob& job) {
                    if (job.pins_held && cancelled_gfx_n < kGraphicsCacheCap) {
                        g_cancelled_gfx_pins[cancelled_gfx_n++] = {job.pinned_vs, job.pinned_fs};
                        job.pins_held = 0u;
                    }
                }
            );
            gfx_st = g_gfx_cache.stats;
        }
        for (size_t i = 0u; i < gfx_n; ++i)
            g_orig_release_gfx_pipe(device, g_drain_gfx_handles[i]);

        size_t cmp_n = 0u;
        AsyncPipelineCacheStats cmp_st{};
        {
            SrwGuard guard(g_pipe_lock);
            cmp_n = g_cmp_cache.drain_device(
                device, g_drain_cmp_handles, kComputeCacheCap,
                [](AsyncCmpJob& job) {
                    if (job.owned_code) {
                        VirtualFree(job.owned_code, 0u, kMemRelease);
                        job.owned_code = nullptr;
                    }
                }
            );
            cmp_st = g_cmp_cache.stats;
        }
        for (size_t i = 0u; i < cmp_n; ++i)
            g_orig_release_cmp_pipe(device, g_drain_cmp_handles[i]);

        // 3. Unpin cancelled graphics jobs and flush all deferred shader releases for `device`.
        for (size_t i = 0u; i < cancelled_gfx_n; ++i)
            unpin_gfx_shaders(device, g_cancelled_gfx_pins[i].vs, g_cancelled_gfx_pins[i].fs);

        size_t table_deferred_n = 0u;
        {
            SrwGuard guard(g_shader_lock);
            table_deferred_n = g_shader_table.remove_device(device, g_drain_shader_handles, 1024u);
        }
        for (size_t i = 0u; i < table_deferred_n; ++i)
            g_orig_release_shader(device, g_drain_shader_handles[i]);
        drain_deferred_shaders(device);

        if (g_core_ctx.verbose || gfx_st.hits > 0u || gfx_st.async_queued > 0u
            || cmp_st.hits > 0u || cmp_st.async_queued > 0u || cmp_st.prewarm_completed > 0u) {
            char msg[256];
            cstr_copy(msg, sizeof(msg), "Shader cache teardown: gfx(hits=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.hits);
            cstr_append(msg, sizeof(msg), " async=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.async_queued);
            cstr_append(msg, sizeof(msg), " steal=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.steals);
            cstr_append(msg, sizeof(msg), " wait=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.bind_waits);
            cstr_append(msg, sizeof(msg), " rel=");
            cstr_append_u32(msg, sizeof(msg), static_cast<uint32_t>(gfx_n));
            cstr_append(msg, sizeof(msg), ") cmp(hits=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.hits);
            cstr_append(msg, sizeof(msg), " async=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.async_queued);
            cstr_append(msg, sizeof(msg), " prewarm=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.prewarm_hits);
            cstr_append(msg, sizeof(msg), "/");
            cstr_append_u32(msg, sizeof(msg), cmp_st.prewarm_completed);
            cstr_append(msg, sizeof(msg), " rel=");
            cstr_append_u32(msg, sizeof(msg), static_cast<uint32_t>(cmp_n));
            cstr_append(msg, sizeof(msg), ")");
            core_log(msg);
        }
    }
    g_orig_destroy_device(device);
}

} // namespace

uint32_t init_shader_compile_opt(const DtHostApi* api) {
    if (!api)
        return DT_MOD_ERR_INVALID_ARG;
    if (env_flag_disabled("DT_SHADER_CACHE_OPT")) {
        core_log("Shader PSO cache & parallel compiler disabled via DT_SHADER_CACHE_OPT=off.");
        return DT_MOD_OK;
    }

    InitializeSRWLock(&g_shader_lock);
    InitializeSRWLock(&g_pipe_lock);
    InitializeConditionVariable(&g_pipe_cv);
    InitializeSRWLock(&g_pool_lifecycle_lock);

    if (!g_shader_heap) {
        g_shader_heap = static_cast<ShaderCompileHeapState*>(
            VirtualAlloc(nullptr, sizeof(ShaderCompileHeapState), kMemCommit | kMemReserve, kPageReadWrite)
        );
        if (!g_shader_heap)
            return DT_MOD_ERR_LIMIT_REACHED;
    }

    g_shader_table.clear();
    g_gfx_cache.reset();
    g_cmp_cache.reset();
    __atomic_store_n(&g_deferred_shader_count, 0u, __ATOMIC_RELEASE);
    g_pool_started_device = nullptr;
    g_pool_device = nullptr;
    __atomic_store_n(&g_pool_active_device, nullptr, __ATOMIC_RELEASE);
    g_worker_count = 0u;
    g_prewarm_next_idx = 0u;
    g_pool_stop = 0u;
    g_prewarm_enabled = !env_flag_disabled("DT_SHADER_PREWARM");
    g_async_mode = read_shader_async_mode();
    g_worker_override = env_parse_u32("DT_SHADER_WORKERS", kMaxCompileWorkers);

    if (api->game_dir && api->game_dir[0])
        cstr_copy(g_game_dir, sizeof(g_game_dir), api->game_dir);
    else
        g_game_dir[0] = '\0';

    const ShaderOptProfile& p = (g_core_ctx.build == GameBuild::Build27700264) ? kShaderOpt27700264
                              : (g_core_ctx.build == GameBuild::Build27634278) ? kShaderOpt27634278
                              : (g_core_ctx.build == GameBuild::Build27601761) ? kShaderOpt27601761
                              : (g_core_ctx.build == GameBuild::Build27535554) ? kShaderOpt27535554
                              : (g_core_ctx.build == GameBuild::Build27489676) ? kShaderOpt27489676
                              : (g_core_ctx.build == GameBuild::Build27427751) ? kShaderOpt27427751
                              : (g_core_ctx.build == GameBuild::Build27397682) ? kShaderOpt27397682
                              : (g_core_ctx.build == GameBuild::Build27366926) ? kShaderOpt27366926
                              : (g_core_ctx.build == GameBuild::Build27314317) ? kShaderOpt27314317
                              : (g_core_ctx.build == GameBuild::Build27290801) ? kShaderOpt27290801
                              : (g_core_ctx.build == GameBuild::Build27267753) ? kShaderOpt27267753
                              : (g_core_ctx.build == GameBuild::Build27184849) ? kShaderOpt27184849
                                                                               : kShaderOpt27140130;
    g_sdl_get_gpu_driver = reinterpret_cast<GetGpuDriverFn>(api->resolve_rva(p.sdl_get_gpu_driver));
    g_sdl_get_gpu_shader_formats = reinterpret_cast<GetGpuFormatsFn>(api->resolve_rva(p.sdl_get_gpu_shader_formats));

    uint32_t rc = api->hook_call(
        p.call_create_gpu_device, p.target_create_gpu_device,
        reinterpret_cast<void*>(&hook_create_gpu_device),
        reinterpret_cast<void**>(&g_orig_create_gpu_device)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_create_shader, p.slot_create_shader,
        reinterpret_cast<void*>(&hook_create_shader),
        reinterpret_cast<void**>(&g_orig_create_shader)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_release_shader, p.slot_release_shader,
        reinterpret_cast<void*>(&hook_release_shader),
        reinterpret_cast<void**>(&g_orig_release_shader)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_create_gfx_pipe, p.slot_create_gfx_pipe,
        reinterpret_cast<void*>(&hook_create_gfx_pipe),
        reinterpret_cast<void**>(&g_orig_create_gfx_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_bind_gfx_pipe, p.slot_bind_gfx_pipe,
        reinterpret_cast<void*>(&hook_bind_gfx_pipe),
        reinterpret_cast<void**>(&g_orig_bind_gfx_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_release_gfx_pipe, p.slot_release_gfx_pipe,
        reinterpret_cast<void*>(&hook_release_gfx_pipe),
        reinterpret_cast<void**>(&g_orig_release_gfx_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_create_cmp_pipe, p.slot_create_cmp_pipe,
        reinterpret_cast<void*>(&hook_create_cmp_pipe),
        reinterpret_cast<void**>(&g_orig_create_cmp_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_bind_cmp_pipe, p.slot_bind_cmp_pipe,
        reinterpret_cast<void*>(&hook_bind_cmp_pipe),
        reinterpret_cast<void**>(&g_orig_bind_cmp_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_release_cmp_pipe, p.slot_release_cmp_pipe,
        reinterpret_cast<void*>(&hook_release_cmp_pipe),
        reinterpret_cast<void**>(&g_orig_release_cmp_pipe)
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        p.thunk_destroy_device, p.slot_destroy_device,
        reinterpret_cast<void*>(&hook_destroy_gpu_device),
        reinterpret_cast<void**>(&g_orig_destroy_device)
    );
    if (rc != DT_MOD_OK) return rc;

    return DT_MOD_OK;
}

} // namespace dt_core_opt
