/* Dirt Town Multiplayer Optimizations & 16-Player Co-op (multiplayer_optimizations.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Requires Core Optimizations (core-optimizations); pair with Tow-Chain Optimization
 * (tow-optimization) as the second optimization for co-op tow chains.
 *
 * Combines full 16-player co-op support with deep multiplayer networking pipeline reworks:
 *   1. Full 16-player expansion across all 7 fixed 8-slot tables + stock-safe 16-bit
 *      direct-P2P link sync (0xF1) and 16-slot bed deposit_seq sync (0xF2).
 *   2. Terrain sync rework: peer dirty-block cap 32->256, pooled 312 KiB deflate compressor,
 *      zero-alloc pre-reserved pkt 0x07/0x0c/0x14 serializers, smooth non-cliff adaptive
 *      backpressure + cohort sharing, and O(1) bitset whole-block queue dedup.
 *   3. Ghost, machine-state & transport rework: zero-alloc stack-SoA pkt 0x0b serializer,
 *      peer-count-adaptive ghost backoff & packet budget + priority shedding, single-pass
 *      cached-F16 pkt 0x05 serializer, Steam send-rate/buffer scaling (4-16 MB/s + 4 MiB),
 *      1 Hz GetConnectionInfo cache, and hoisted 16-bit P2P broadcast/relay dispatch.
 */

#include "mp_shared_state.h"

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

namespace dt_mp_opt {

MpRuntimeContext g_mp_ctx{};
MpSharedState g_mp_state{};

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

void detect_cpu_features(bool& has_avx2, bool& has_f16c) {
    has_avx2 = false;
    has_f16c = false;
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    cpuid_query(0, 0, eax, ebx, ecx, edx);
    const uint32_t max_leaf = eax;
    if (max_leaf < 1u)
        return;

    cpuid_query(1, 0, eax, ebx, ecx, edx);
    const bool osxsave = ((ecx >> 27) & 1u) != 0u;
    const bool avx = ((ecx >> 28) & 1u) != 0u;
    const bool f16c = ((ecx >> 29) & 1u) != 0u;
    if (!osxsave || !avx)
        return;

    const uint64_t xcr0 = xgetbv_query(0);
    if ((xcr0 & 0x6ull) != 0x6ull)
        return;

    if (max_leaf >= 7u) {
        cpuid_query(7, 0, eax, ebx, ecx, edx);
        has_avx2 = ((ebx >> 5) & 1u) != 0u;
    }
    has_f16c = f16c;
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
    auto to_lo = [](char ch) -> char {
        return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
    };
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

} // namespace dt_mp_opt

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION)
        return DT_MOD_ERR_INVALID_ARG;
    dt_mp_opt::MpGameBuild build = dt_mp_opt::MpGameBuild::Build27184849;
    if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27700264Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27700264;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27634278Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27634278;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27601761Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27601761;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27535554Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27535554;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27489676Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27489676;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27427751Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27427751;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27397682Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27397682;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27366926Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27366926;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27314317Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27314317;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27290801Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27290801;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27267753Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27267753;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27184849Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27184849;
    } else if (dt_mp_opt::str_eq(api->exe_sha256, dt_mp_opt::kBuild27140130Sha)) {
        build = dt_mp_opt::MpGameBuild::Build27140130;
    } else {
        if (api->log)
            api->log(DT_LOG_WARN, "multiplayer-optimizations", "unsupported game build hash; skipping hooks.");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    dt_mp_opt::g_mp_ctx.api = api;
    dt_mp_opt::g_mp_ctx.game_base = api->exe_base;
    dt_mp_opt::g_mp_ctx.image_size = api->exe_image_size;
    dt_mp_opt::g_mp_ctx.build = build;
    dt_mp_opt::g_mp_ctx.net_off = dt_mp_opt::net_offsets_for(build);
    dt_mp_opt::g_mp_ctx.vec_size_abi = (build == dt_mp_opt::MpGameBuild::Build27601761
                                      || build == dt_mp_opt::MpGameBuild::Build27535554
                                      || build == dt_mp_opt::MpGameBuild::Build27634278
                                      || build == dt_mp_opt::MpGameBuild::Build27700264);
    dt_mp_opt::detect_cpu_features(dt_mp_opt::g_mp_ctx.has_avx2, dt_mp_opt::g_mp_ctx.has_f16c);
    dt_mp_opt::g_mp_ctx.verbose = dt_mp_opt::env_flag_enabled("DT_MP_OPT_LOG");
    dt_mp_opt::g_mp_state.effective_send_rate_kbs = 8192u;

    if (dt_mp_opt::env_flag_disabled("DT_MP_OPT")) {
        dt_mp_opt::mp_log("disabled via DT_MP_OPT=off; no hooks installed.");
        return DT_MOD_OK;
    }

    uint32_t rc = dt_mp_opt::init_mp_cap_16p(api);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_mp_opt::init_mp_terrain_opt(api);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_mp_opt::init_mp_ghost_state_opt(api, dt_mp_opt::g_mp_ctx.has_f16c);
    if (rc != DT_MOD_OK)
        return rc;

    rc = dt_mp_opt::init_mp_chain_net_opt(api);
    if (rc != DT_MOD_OK)
        return rc;

    dt_mp_opt::mp_log(
        "active (16-player co-op + 0xF1 P2P16 + 0xF2 BedSeq16, "
        "terrain dirty cap 256 + pooled deflate + smooth diff backpressure, "
        "stack-SoA ghosts + adaptive shedding, cached-F16 machine state, "
        "4-16 MB/s Steam transport, co-op tow-chain lease hysteresis)."
    );
    return DT_MOD_OK;
}
