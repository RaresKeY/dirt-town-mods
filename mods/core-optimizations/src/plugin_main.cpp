/* Dirt Town Core Optimizations — Standalone Runtime Plugin (core_optimizations.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Core GPU & CPU simulation pipeline optimizations:
 *   1. Per-command-buffer GPU timestamp scope coalescing (collapses 170-440 grain
 *      and 12-80 ground EndQuery calls/tick down to 2/tick each, preserving F8 timers).
 *   2. Exact grain high-water tail-shrink + lowest-slot-first free-stack maintenance.
 *   3. Scratch-pooled grain hull-plane deduplication + branchless AVX2 ground flag pack.
 *   4. Ground fastdiv + O(1) shadow edit index across all 7 edit-map mutators.
 *   5. 512-slot epoch-keyed soil-stencil cache (fixes global sheet-flush bug on Valley).
 *   6. Cached model part-name lookup (eliminates per-part strlen scans in buildDraws).
 *   7. Pre-reserved save serialization buffer (eliminates multi-MB realloc churn).
 *
 * Supported CPUs can also enable the build-specific tow-chain solver.
 */

#include "core_opt_common.h"

extern "C" {
int _fltused = 0;

using dt_u64_unaligned __attribute__((aligned(1), __may_alias__)) = uint64_t;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
    for (; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t word = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = word;
    for (; i < n; ++i)
        d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s || d >= s + n) {
        size_t i = 0;
        for (; i + 8u <= n; i += 8u)
            *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
        for (; i < n; ++i)
            d[i] = s[i];
    } else if (d > s) {
        size_t i = n;
        while (i >= 8u) {
            i -= 8u;
            *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
        }
        while (i > 0u) {
            --i;
            d[i] = s[i];
        }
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

bool env_flag_disabled(const char* name) {
    char buf[16]{};
    const uint32_t n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0u || n >= sizeof(buf))
        return false;
    auto to_lo = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c; };
    const char c0 = to_lo(buf[0]);
    if (n == 1u && c0 == '0')
        return true;
    if (n == 2u && c0 == 'n' && to_lo(buf[1]) == 'o')
        return true;
    if (n == 3u && c0 == 'o' && to_lo(buf[1]) == 'f' && to_lo(buf[2]) == 'f')
        return true;
    if (n == 5u && c0 == 'f' && to_lo(buf[1]) == 'a' && to_lo(buf[2]) == 'l'
        && to_lo(buf[3]) == 's' && to_lo(buf[4]) == 'e')
        return true;
    return false;
}

} // namespace

} // namespace dt_core_opt

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, hook_jump))
        return DT_MOD_ERR_INVALID_ARG;
    dt_core_opt::GameBuild build = dt_core_opt::GameBuild::Build27184849;
    if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27700264Sha)) {
        build = dt_core_opt::GameBuild::Build27700264;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27634278Sha)) {
        build = dt_core_opt::GameBuild::Build27634278;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27601761Sha)) {
        build = dt_core_opt::GameBuild::Build27601761;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27535554Sha)) {
        build = dt_core_opt::GameBuild::Build27535554;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27489676Sha)) {
        build = dt_core_opt::GameBuild::Build27489676;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27427751Sha)) {
        build = dt_core_opt::GameBuild::Build27427751;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27397682Sha)) {
        build = dt_core_opt::GameBuild::Build27397682;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27366926Sha)) {
        build = dt_core_opt::GameBuild::Build27366926;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27314317Sha)) {
        build = dt_core_opt::GameBuild::Build27314317;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27290801Sha)) {
        build = dt_core_opt::GameBuild::Build27290801;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27267753Sha)) {
        build = dt_core_opt::GameBuild::Build27267753;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27184849Sha)) {
        build = dt_core_opt::GameBuild::Build27184849;
    } else if (dt_core_opt::str_eq(api->exe_sha256, dt_core_opt::kBuild27140130Sha)) {
        build = dt_core_opt::GameBuild::Build27140130;
    } else {
        if (api->log)
            api->log(DT_LOG_WARN, "core-optimizations", "unsupported game build hash (requires 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping hooks.");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    dt_core_opt::g_core_ctx.api = api;
    dt_core_opt::g_core_ctx.game_base = api->exe_base;
    dt_core_opt::g_core_ctx.image_size = api->exe_image_size;
    dt_core_opt::g_core_ctx.cpu = dt_core_opt::detect_cpu_features();
    dt_core_opt::g_core_ctx.verbose = dt_core_opt::env_flag_enabled("DT_CORE_OPT_LOG");
    dt_core_opt::g_core_ctx.build = build;
    dt_core_opt::g_core_ctx.ground = dt_core_opt::ground_layout(build);
    dt_core_opt::g_core_ctx.vec_size_abi = (build == dt_core_opt::GameBuild::Build27601761
                                         || build == dt_core_opt::GameBuild::Build27535554
                                         || build == dt_core_opt::GameBuild::Build27634278
                                         || build == dt_core_opt::GameBuild::Build27700264);

    if (dt_core_opt::env_flag_disabled("DT_CORE_OPT")) {
        dt_core_opt::core_log("disabled via DT_CORE_OPT=off; no hooks installed.");
        return DT_MOD_OK;
    }

    uint32_t rc = dt_core_opt::init_grain_gpu_opt(api, dt_core_opt::g_core_ctx.cpu);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_core_opt::init_cpu_sim_opt(api, dt_core_opt::g_core_ctx.cpu);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_core_opt::init_shader_compile_opt(api);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_core_opt::init_tow_chain_opt(
        api, dt_core_opt::g_core_ctx.cpu, build, dt_core_opt::env_flag_disabled("DT_TOW_OPT"));
    if (rc != DT_MOD_OK)
        return rc;

    dt_core_opt::core_log(
        dt_core_opt::g_core_ctx.cpu.has_avx2
            ? "active (GPU ts coalesce, grain tail-shrink, AVX2 ground pack, Ground shadow index, part cache, save pre-reserve, shader PSO cache + D3D12 compute compiler)."
            : "active (scalar fallback; GPU ts coalesce, grain tail-shrink, Ground shadow index, part cache, save pre-reserve, shader PSO cache + D3D12 compute compiler)."
    );
    return DT_MOD_OK;
}
