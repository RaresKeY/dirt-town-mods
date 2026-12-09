/* Dirt Town Core Optimizations — Shader & PSO Compilation Accelerator (shader_compile_opt.cpp)
 *
 * Dual-build (Steam 27184849 & 27140130) freestanding Win64 module:
 *   Layer A — Exact Deep-Hash In-Process Graphics & Compute PSO Deduplication Cache:
 *     Hooks SDL_CreateGPUShader, SDL_ReleaseGPUShader, SDL_CreateGPUGraphicsPipeline,
 *     SDL_ReleaseGPUGraphicsPipeline, SDL_CreateGPUComputePipeline,
 *     SDL_ReleaseGPUComputePipeline, and SDL_DestroyGPUDevice at the innermost hook layer
 *     (core-optimizations priority 65) so outer mods (materials, vehicle-optimization,
 *     heavy-shaders) apply all shader/vertex-input extensions first and track returned
 *     handles cleanly. Eliminates the redundant 2nd full compile of all 67 graphics + 52
 *     compute PSOs on every Main Menu -> Site load, and stays 100% immune to stale shaders
 *     on live preset hot-reloads via exact bytecode + complete state hashing.
 *
 *   Layer B — Race-Free Multi-Threaded Cold Compute PSO Pre-Warm Pool:
 *     Disassembly-verified on Dirt Town's statically linked SDL3 D3D12 backend:
 *       - SDL_CreateGPUComputePipeline_REAL (0x13E73F0 on 27184849) reads only immutable
 *         SDL_GPUDevice fields (+0x2AC/+0x2A8/+0x298/+0x10) and tail-jumps to D3D12.
 *       - D3D12_CreateComputePipeline (0x15197C0) & D3D12_INTERNAL_CreateComputeRootSignature
 *         (0x1518170) allocate private heap structs, serialize root signatures on the stack,
 *         read immutable renderer->D3D12SerializeRootSignature (+0x78) and renderer->device
 *         (+0x70), and call thread-safe ID3D12Device::CreateRootSignature (+0x80) and
 *         ID3D12Device::CreateComputePipelineState (+0x58) with ZERO mutable writes to
 *         D3D12Renderer or global state.
 *     On SDL_CreateGPUDevice (verified direct3d12 + DXIL), spawns up to 4 Win32 worker
 *     threads that pre-compile the top 15 slowest stock compute shaders (84%+ of cold
 *     compute time) in parallel during audio/menu startup directly into Layer A's cache.
 *     All workers are cleanly joined before SDL_DestroyGPUDevice tears down cached PSOs.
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
constexpr size_t kMaxPrewarmWorkers = 4u;
constexpr size_t kMaxPathLen = 512u;
constexpr size_t kMaxPrewarmDxilBytes = 2u * 1024u * 1024u;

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
K32_IMPORT DWORD __stdcall GetEnvironmentVariableA(const char*, char*, DWORD);

struct SrwGuard {
    Win32SrwLock& lock;
    explicit SrwGuard(Win32SrwLock& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~SrwGuard() { ReleaseSRWLockExclusive(&lock); }
};

// Verified Steam builds 27184849 & 27140130 SDL3 GPU RVAs.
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
    uint32_t thunk_release_gfx_pipe;
    uint32_t slot_release_gfx_pipe;
    uint32_t thunk_create_cmp_pipe;
    uint32_t slot_create_cmp_pipe;
    uint32_t thunk_release_cmp_pipe;
    uint32_t slot_release_cmp_pipe;
    uint32_t thunk_destroy_device;
    uint32_t slot_destroy_device;
};

constexpr ShaderOptProfile kShaderOpt27184849 = {
    0x135679Fu, 0x13CF390u,
    0x13D0050u, 0x13D0070u,
    0x13CF3D0u, 0x1B5D368u,
    0x13D1B30u, 0x1B5E6B8u,
    0x13CF3B0u, 0x1B5D358u,
    0x13D1B10u, 0x1B5E6A8u,
    0x13CF380u, 0x1B5D340u,
    0x13D1AF0u, 0x1B5E698u,
    0x13CF610u, 0x1B5D488u,
};

constexpr ShaderOptProfile kShaderOpt27140130 = {
    0x12E383Fu, 0x135C190u,
    0x135CE50u, 0x135CE70u,
    0x135C1D0u, 0x1AE5288u,
    0x135E930u, 0x1AE65D8u,
    0x135C1B0u, 0x1AE5278u,
    0x135E910u, 0x1AE65C8u,
    0x135C180u, 0x1AE5260u,
    0x135E8F0u, 0x1AE65B8u,
    0x135C410u, 0x1AE53A8u,
};

using CreateGpuDeviceFn = void* (DT_WIN_ABI *)(uint32_t format_flags, bool debug_mode, const char* name);
using GetGpuDriverFn = const char* (DT_WIN_ABI *)(void* device);
using GetGpuFormatsFn = uint32_t (DT_WIN_ABI *)(void* device);
using CreateShaderFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuShaderCreateInfo* info);
using ReleaseShaderFn = void (DT_WIN_ABI *)(void* device, void* shader);
using CreateGfxPipeFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuGraphicsPipelineCreateInfo* info);
using ReleaseGfxPipeFn = void (DT_WIN_ABI *)(void* device, void* pipeline);
using CreateCmpPipeFn = void* (DT_WIN_ABI *)(void* device, const SdlGpuComputePipelineCreateInfo* info);
using ReleaseCmpPipeFn = void (DT_WIN_ABI *)(void* device, void* pipeline);
using DestroyDeviceFn = void (DT_WIN_ABI *)(void* device);

CreateGpuDeviceFn g_orig_create_gpu_device = nullptr;
GetGpuDriverFn g_sdl_get_gpu_driver = nullptr;
GetGpuFormatsFn g_sdl_get_gpu_shader_formats = nullptr;
CreateShaderFn g_orig_create_shader = nullptr;
ReleaseShaderFn g_orig_release_shader = nullptr;
CreateGfxPipeFn g_orig_create_gfx_pipe = nullptr;
ReleaseGfxPipeFn g_orig_release_gfx_pipe = nullptr;
CreateCmpPipeFn g_orig_create_cmp_pipe = nullptr;
ReleaseCmpPipeFn g_orig_release_cmp_pipe = nullptr;
DestroyDeviceFn g_orig_destroy_device = nullptr;

Win32SrwLock g_shader_lock{nullptr};
Win32SrwLock g_gfx_lock{nullptr};
Win32SrwLock g_cmp_lock{nullptr};
Win32CondVar g_cmp_cv{nullptr};
Win32SrwLock g_pool_lock{nullptr};

ShaderHandleTable<512> g_shader_table{};
PipelineCache<kGraphicsCacheCap> g_gfx_cache{};
PipelineCache<kComputeCacheCap> g_cmp_cache{};

void* g_drain_gfx_handles[kGraphicsCacheCap]{};
void* g_drain_cmp_handles[kComputeCacheCap]{};

bool g_prewarm_enabled = true;
char g_game_dir[kMaxPathLen]{};

struct PrewarmWorkerCtx {
    void* device;
    char path_u8[kMaxPathLen];
    char16_t path_w[kMaxPathLen];
};

PrewarmWorkerCtx g_worker_ctxs[kMaxPrewarmWorkers]{};
HANDLE g_worker_threads[kMaxPrewarmWorkers]{};
uint32_t g_worker_count = 0u;
void* g_prewarm_device = nullptr;
volatile uint32_t g_prewarm_next_idx = 0u;
volatile uint32_t g_prewarm_cancel = 0u;

// ============================================================================
// Minimal Freestanding String / UTF-8 / Env Helpers
// ============================================================================

bool cstr_eq_ci(const char* a, const char* b) {
    if (!a || !b)
        return false;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb)
            return false;
    }
    return *a == *b;
}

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
    return cstr_eq_ci(buf, "off") || cstr_eq_ci(buf, "0")
        || cstr_eq_ci(buf, "false") || cstr_eq_ci(buf, "no");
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

// ============================================================================
// Layer B — Multi-Threaded D3D12 Compute Pre-Warm Worker Pool
// ============================================================================

DWORD __stdcall prewarm_worker_proc(void* param) {
    auto* ctx = static_cast<PrewarmWorkerCtx*>(param);
    if (!ctx || !ctx->device || !g_orig_create_cmp_pipe || !g_orig_release_cmp_pipe)
        return 0u;

    for (;;) {
        if (__atomic_load_n(&g_prewarm_cancel, __ATOMIC_ACQUIRE) != 0u)
            break;
        const uint32_t idx = __atomic_fetch_add(&g_prewarm_next_idx, 1u, __ATOMIC_ACQ_REL);
        if (idx >= kComputePrewarmCount)
            break;

        const ComputePrewarmSpec& spec = kComputePrewarmSpecs[idx];
        cstr_copy(ctx->path_u8, sizeof(ctx->path_u8), g_game_dir);
        if (!cstr_append(ctx->path_u8, sizeof(ctx->path_u8), "\\shaders\\")
            || !cstr_append(ctx->path_u8, sizeof(ctx->path_u8), spec.name)
            || !cstr_append(ctx->path_u8, sizeof(ctx->path_u8), ".dxil")) {
            continue;
        }
        utf8_to_wide(ctx->path_u8, ctx->path_w, kMaxPathLen);

        size_t fsz = 0u;
        uint8_t* bytes = read_dxil_file_alloc(ctx->path_w, fsz);
        if (!bytes)
            continue;

        if (!verify_dxil_compute_psv0(bytes, fsz, spec.ro_buf, spec.rw_buf, spec.ubuf)) {
            VirtualFree(bytes, 0u, kMemRelease);
            continue;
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
        if (!hash_compute_pipeline_create_info(ctx->device, ci, key)) {
            VirtualFree(bytes, 0u, kMemRelease);
            continue;
        }

        size_t slot = kInvalidCacheSlot;
        {
            SrwGuard guard(g_cmp_lock);
            slot = g_cmp_cache.begin_prewarm(ctx->device, key);
        }
        if (slot == kInvalidCacheSlot) {
            VirtualFree(bytes, 0u, kMemRelease);
            continue;
        }

        // Compile outside the lock: D3D12_CreateComputePipeline is disassembly-proven
        // read-only on D3D12Renderer and delegates to thread-safe ID3D12Device methods.
        void* pipe = g_orig_create_cmp_pipe(ctx->device, &ci);
        VirtualFree(bytes, 0u, kMemRelease);

        bool kept = false;
        {
            SrwGuard guard(g_cmp_lock);
            kept = g_cmp_cache.finish_prewarm(slot, ctx->device, pipe);
            WakeAllConditionVariable(&g_cmp_cv);
        }
        if (!kept && pipe != nullptr)
            g_orig_release_cmp_pipe(ctx->device, pipe);
    }
    return 0u;
}

void start_prewarm_workers(void* device) {
    if (!g_prewarm_enabled || !device || !g_game_dir[0])
        return;

    // Gate Layer B strictly on verified Direct3D 12 + DXIL backend.
    if (!g_sdl_get_gpu_driver || !g_sdl_get_gpu_shader_formats)
        return;
    const char* driver = g_sdl_get_gpu_driver(device);
    if (!driver || !cstr_eq_ci(driver, "direct3d12"))
        return;
    if ((g_sdl_get_gpu_shader_formats(device) & kSdlShaderFmtDxil) == 0u)
        return;

    Win32SystemInfo si{};
    GetSystemInfo(&si);
    const uint32_t want = choose_prewarm_worker_count(si.number_of_processors);
    if (want == 0u)
        return;

    uint32_t started = 0u;
    {
        SrwGuard guard(g_pool_lock);
        if (g_prewarm_device != nullptr)
            return;
        g_prewarm_device = device;
        g_worker_count = 0u;
        __atomic_store_n(&g_prewarm_next_idx, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_prewarm_cancel, 0u, __ATOMIC_RELEASE);

        for (uint32_t i = 0u; i < want && i < kMaxPrewarmWorkers; ++i) {
            g_worker_ctxs[i].device = device;
            HANDLE th = CreateThread(nullptr, 0u, &prewarm_worker_proc, &g_worker_ctxs[i], 0u, nullptr);
            if (th) {
                g_worker_threads[g_worker_count++] = th;
                ++started;
            }
        }
        if (started == 0u)
            g_prewarm_device = nullptr;
    }

    if (started > 0u) {
        char msg[160];
        cstr_copy(msg, sizeof(msg), "Shader cache: launched ");
        cstr_append_u32(msg, sizeof(msg), started);
        cstr_append(msg, sizeof(msg), " D3D12 compute pre-warm worker(s) for top ");
        cstr_append_u32(msg, sizeof(msg), static_cast<uint32_t>(kComputePrewarmCount));
        cstr_append(msg, sizeof(msg), " stock compute PSOs.");
        core_log(msg);
    }
}

void stop_prewarm_workers(void* device) {
    HANDLE to_join[kMaxPrewarmWorkers]{};
    uint32_t n = 0u;
    {
        SrwGuard guard(g_pool_lock);
        if (!device || g_prewarm_device != device)
            return;
        __atomic_store_n(&g_prewarm_cancel, 1u, __ATOMIC_RELEASE);
        n = g_worker_count;
        for (uint32_t i = 0u; i < n; ++i) {
            to_join[i] = g_worker_threads[i];
            g_worker_threads[i] = nullptr;
        }
        g_worker_count = 0u;
        g_prewarm_device = nullptr;
    }
    if (n > 0u) {
        WaitForMultipleObjects(n, to_join, 1, kInfinite);
        for (uint32_t i = 0u; i < n; ++i) {
            if (to_join[i])
                CloseHandle(to_join[i]);
        }
    }
}

// ============================================================================
// Layer A — SDL3 GPU Shader & Pipeline Deduplication Hooks
// ============================================================================

void* DT_WIN_ABI hook_create_gpu_device(uint32_t format_flags, bool debug_mode, const char* name) {
    void* device = g_orig_create_gpu_device(format_flags, debug_mode, name);
    if (device)
        start_prewarm_workers(device);
    return device;
}

void* DT_WIN_ABI hook_create_shader(void* device, const SdlGpuShaderCreateInfo* info) {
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
    if (shader) {
        SrwGuard guard(g_shader_lock);
        g_shader_table.remove(shader);
    }
    g_orig_release_shader(device, shader);
}

void* DT_WIN_ABI hook_create_gfx_pipe(void* device, const SdlGpuGraphicsPipelineCreateInfo* info) {
    if (!device || !info || !info->vertex_shader || !info->fragment_shader)
        return g_orig_create_gfx_pipe(device, info);

    ShaderKey vs_key{};
    ShaderKey fs_key{};
    bool have_shaders = false;
    {
        SrwGuard guard(g_shader_lock);
        have_shaders = g_shader_table.lookup(info->vertex_shader, device, vs_key)
                    && g_shader_table.lookup(info->fragment_shader, device, fs_key);
    }
    if (!have_shaders)
        return g_orig_create_gfx_pipe(device, info);

    PipelineKey key{};
    if (!hash_graphics_pipeline_create_info(device, *info, vs_key, fs_key, key))
        return g_orig_create_gfx_pipe(device, info);

    {
        SrwGuard guard(g_gfx_lock);
        size_t slot = kInvalidCacheSlot;
        void* cached = nullptr;
        if (g_gfx_cache.lookup_for_checkout(device, key, slot, cached) == CacheLookupAction::Hit)
            return cached;
    }

    void* pipe = g_orig_create_gfx_pipe(device, info);
    if (!pipe)
        return nullptr;

    void* evict_dev = nullptr;
    void* evict_handle = nullptr;
    {
        SrwGuard guard(g_gfx_lock);
        g_gfx_cache.insert_checked_out(device, key, pipe, evict_dev, evict_handle);
    }
    if (evict_handle && evict_dev)
        g_orig_release_gfx_pipe(evict_dev, evict_handle);
    return pipe;
}

void DT_WIN_ABI hook_release_gfx_pipe(void* device, void* pipeline) {
    if (!device || !pipeline) {
        g_orig_release_gfx_pipe(device, pipeline);
        return;
    }
    bool retained = false;
    {
        SrwGuard guard(g_gfx_lock);
        retained = g_gfx_cache.release_handle(device, pipeline);
    }
    if (!retained)
        g_orig_release_gfx_pipe(device, pipeline);
}

void* DT_WIN_ABI hook_create_cmp_pipe(void* device, const SdlGpuComputePipelineCreateInfo* info) {
    if (!device || !info)
        return g_orig_create_cmp_pipe(device, info);

    PipelineKey key{};
    if (!hash_compute_pipeline_create_info(device, *info, key))
        return g_orig_create_cmp_pipe(device, info);

    {
        SrwGuard guard(g_cmp_lock);
        for (;;) {
            size_t slot = kInvalidCacheSlot;
            void* cached = nullptr;
            const CacheLookupAction act = g_cmp_cache.lookup_for_checkout(device, key, slot, cached);
            if (act == CacheLookupAction::Hit)
                return cached;
            if (act == CacheLookupAction::WaitOnCompiling && slot < kComputeCacheCap) {
                ++g_cmp_cache.entries[slot].waiters;
                while (g_cmp_cache.entries[slot].state == CacheEntryState::Compiling)
                    SleepConditionVariableSRW(&g_cmp_cv, &g_cmp_lock, kInfinite, 0u);
                --g_cmp_cache.entries[slot].waiters;
                continue;
            }
            break;
        }
    }

    void* pipe = g_orig_create_cmp_pipe(device, info);
    if (!pipe)
        return nullptr;

    void* evict_dev = nullptr;
    void* evict_handle = nullptr;
    {
        SrwGuard guard(g_cmp_lock);
        g_cmp_cache.insert_checked_out(device, key, pipe, evict_dev, evict_handle);
    }
    if (evict_handle && evict_dev)
        g_orig_release_cmp_pipe(evict_dev, evict_handle);
    return pipe;
}

void DT_WIN_ABI hook_release_cmp_pipe(void* device, void* pipeline) {
    if (!device || !pipeline) {
        g_orig_release_cmp_pipe(device, pipeline);
        return;
    }
    bool retained = false;
    {
        SrwGuard guard(g_cmp_lock);
        retained = g_cmp_cache.release_handle(device, pipeline);
    }
    if (!retained)
        g_orig_release_cmp_pipe(device, pipeline);
}

void DT_WIN_ABI hook_destroy_gpu_device(void* device) {
    if (device) {
        // 1. Signal teardown and wake any waiters, then join ALL pre-warm worker threads
        //    BEFORE releasing cached pipelines or forwarding to SDL_DestroyGPUDevice.
        {
            SrwGuard guard(g_cmp_lock);
            g_cmp_cache.begin_destroy_device(device);
            WakeAllConditionVariable(&g_cmp_cv);
        }
        {
            SrwGuard guard(g_gfx_lock);
            g_gfx_cache.begin_destroy_device(device);
        }
        stop_prewarm_workers(device);

        // 2. Drain and release every retained Graphics & Compute pipeline for this device.
        size_t gfx_n = 0u;
        PipelineCacheStats gfx_st{};
        {
            SrwGuard guard(g_gfx_lock);
            gfx_n = g_gfx_cache.drain_device(device, g_drain_gfx_handles, kGraphicsCacheCap);
            gfx_st = g_gfx_cache.stats;
        }
        for (size_t i = 0u; i < gfx_n; ++i)
            g_orig_release_gfx_pipe(device, g_drain_gfx_handles[i]);

        size_t cmp_n = 0u;
        PipelineCacheStats cmp_st{};
        {
            SrwGuard guard(g_cmp_lock);
            cmp_n = g_cmp_cache.drain_device(device, g_drain_cmp_handles, kComputeCacheCap);
            cmp_st = g_cmp_cache.stats;
        }
        for (size_t i = 0u; i < cmp_n; ++i)
            g_orig_release_cmp_pipe(device, g_drain_cmp_handles[i]);

        // 3. Remove any tracked shaders belonging to this device.
        {
            SrwGuard guard(g_shader_lock);
            g_shader_table.remove_device(device);
        }

        if (g_core_ctx.verbose || gfx_st.hits > 0u || cmp_st.hits > 0u || cmp_st.prewarm_completed > 0u) {
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Shader cache teardown: gfx(hits=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.hits);
            cstr_append(msg, sizeof(msg), " miss=");
            cstr_append_u32(msg, sizeof(msg), gfx_st.misses);
            cstr_append(msg, sizeof(msg), " rel=");
            cstr_append_u32(msg, sizeof(msg), static_cast<uint32_t>(gfx_n));
            cstr_append(msg, sizeof(msg), ") cmp(hits=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.hits);
            cstr_append(msg, sizeof(msg), " prewarm=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.prewarm_hits);
            cstr_append(msg, sizeof(msg), "/");
            cstr_append_u32(msg, sizeof(msg), cmp_st.prewarm_completed);
            cstr_append(msg, sizeof(msg), " miss=");
            cstr_append_u32(msg, sizeof(msg), cmp_st.misses);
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
        core_log("Shader PSO cache & pre-warm disabled via DT_SHADER_CACHE_OPT=off.");
        return DT_MOD_OK;
    }

    InitializeSRWLock(&g_shader_lock);
    InitializeSRWLock(&g_gfx_lock);
    InitializeSRWLock(&g_cmp_lock);
    InitializeConditionVariable(&g_cmp_cv);
    InitializeSRWLock(&g_pool_lock);

    g_shader_table.clear();
    g_gfx_cache.reset();
    g_cmp_cache.reset();
    g_prewarm_device = nullptr;
    g_worker_count = 0u;
    __atomic_store_n(&g_prewarm_next_idx, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_prewarm_cancel, 0u, __ATOMIC_RELEASE);
    g_prewarm_enabled = !env_flag_disabled("DT_SHADER_PREWARM");

    if (api->game_dir && api->game_dir[0])
        cstr_copy(g_game_dir, sizeof(g_game_dir), api->game_dir);
    else
        g_game_dir[0] = '\0';

    const ShaderOptProfile& p = g_core_ctx.is_27184849 ? kShaderOpt27184849 : kShaderOpt27140130;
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
