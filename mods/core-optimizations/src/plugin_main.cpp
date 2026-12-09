/* Dirt Town Core Optimizations — Standalone Runtime Plugin (core_optimizations.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Unified non-chain core GPU & CPU simulation pipeline optimizations:
 *   1. Per-command-buffer GPU timestamp scope coalescing (collapses 170-440 grain
 *      and 12-80 ground EndQuery calls/tick down to 2/tick each, preserving F8 timers).
 *   2. Exact grain high-water tail-shrink + lowest-slot-first free-stack maintenance.
 *   3. Scratch-pooled grain hull-plane deduplication + branchless AVX2 ground flag pack.
 *   4. Ground fastdiv + O(1) shadow edit index across all 7 edit-map mutators.
 *   5. 512-slot epoch-keyed soil-stencil cache (fixes global sheet-flush bug on Valley).
 *   6. Cached model part-name lookup (eliminates per-part strlen scans in buildDraws).
 *   7. Pre-reserved save serialization buffer (eliminates multi-MB realloc churn).
 *
 * Tow-chain solver hooks are intentionally excluded; pair with Tow-Chain Optimization
 * (tow-optimization) as the second optimization.
 */

#include "core_opt_common.h"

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
    for (size_t i = 0; i < n; ++i)
        d[i] = static_cast<uint8_t>(ch);
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s || d >= s + n) {
        for (size_t i = 0; i < n; ++i)
            d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; --i)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

namespace dt_core_opt {

CoreRuntimeContext g_core_ctx{};

namespace {

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    while (*a && *b) {
        if (*a != *b)
            return false;
        ++a;
        ++b;
    }
    return *a == *b;
}

void cpuid_query(uint32_t leaf, uint32_t subleaf, uint32_t& eax, uint32_t& ebx, uint32_t& ecx, uint32_t& edx) {
    __asm__ __volatile__(
        "cpuid"
        : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
        : "a"(leaf), "c"(subleaf)
    );
}

uint64_t xgetbv_query(uint32_t xcr) {
    uint32_t lo = 0, hi = 0;
    __asm__ __volatile__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(xcr));
    return (static_cast<uint64_t>(hi) << 32) | static_cast<uint64_t>(lo);
}

CpuFeatures detect_cpu_features() {
    CpuFeatures f{};
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    cpuid_query(0, 0, eax, ebx, ecx, edx);
    const uint32_t max_leaf = eax;
    if (max_leaf < 1u)
        return f;

    cpuid_query(1, 0, eax, ebx, ecx, edx);
    const bool osxsave = ((ecx >> 27) & 1u) != 0u;
    const bool avx = ((ecx >> 28) & 1u) != 0u;
    const bool fma = ((ecx >> 12) & 1u) != 0u;
    const bool f16c = ((ecx >> 29) & 1u) != 0u;
    if (!osxsave || !avx)
        return f;

    const uint64_t xcr0 = xgetbv_query(0);
    if ((xcr0 & 0x6ull) != 0x6ull)
        return f;

    if (max_leaf >= 7u) {
        cpuid_query(7, 0, eax, ebx, ecx, edx);
        f.has_avx2 = ((ebx >> 5) & 1u) != 0u;
    }
    f.has_fma = fma && f.has_avx2;
    f.has_f16c = f16c;
    return f;
}

bool env_flag_enabled(const char* name) {
    char buf[16]{};
    const uint32_t n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0u || n >= sizeof(buf))
        return false;
    return buf[0] == '1' || buf[0] == 'y' || buf[0] == 'Y' || buf[0] == 't' || buf[0] == 'T';
}

} // namespace

} // namespace dt_core_opt

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, hook_jump))
        return DT_MOD_ERR_INVALID_ARG;
    bool is_27184849 = false;
    if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27184849Sha)) {
        is_27184849 = true;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27140130Sha)) {
        is_27184849 = false;
    } else {
        if (api->log)
            api->log(DT_LOG_WARN, "core-optimizations", "unsupported game build hash (requires 27184849 or 27140130); skipping hooks.");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    dt_core_opt::g_core_ctx.api = api;
    dt_core_opt::g_core_ctx.game_base = api->exe_base;
    dt_core_opt::g_core_ctx.image_size = api->exe_image_size;
    dt_core_opt::g_core_ctx.cpu = dt_core_opt::detect_cpu_features();
    dt_core_opt::g_core_ctx.verbose = dt_core_opt::env_flag_enabled("DT_CORE_OPT_LOG");
    dt_core_opt::g_core_ctx.is_27184849 = is_27184849;

    uint32_t rc = dt_core_opt::init_grain_gpu_opt(api, dt_core_opt::g_core_ctx.cpu);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_core_opt::init_cpu_sim_opt(api, dt_core_opt::g_core_ctx.cpu);
    if (rc != DT_MOD_OK)
        return rc;

    dt_core_opt::core_log(
        dt_core_opt::g_core_ctx.cpu.has_avx2
            ? "active (GPU ts coalesce, grain tail-shrink, AVX2 ground pack, Ground shadow index, soil epoch cache, part cache, save pre-reserve)."
            : "active (scalar fallback; GPU ts coalesce, grain tail-shrink, Ground shadow index, soil epoch cache, part cache, save pre-reserve)."
    );
    return DT_MOD_OK;
}
