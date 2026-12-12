/* Shared clean-room runtime header for Dirt Town Core Optimizations (core_optimizations.dll).
 *
 * Compiled freestanding (no CRT) on Win64; host-safe when DT_CORE_OPT_HOST_TEST is defined.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef DT_CORE_OPT_HOST_TEST
#include "dt_mod_api.h"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define DT_WIN_ABI __attribute__((ms_abi))
#else
#define DT_WIN_ABI
#endif

namespace dt_core_opt {

constexpr char kBuild27314317Sha[] =
    "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] =
    "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] =
    "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] =
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

enum class GameBuild : uint8_t {
    Build27140130 = 0,
    Build27184849 = 1,
    Build27267753 = 2,
    Build27290801 = 3,
    Build27314317 = 4,
};

// Ground dimensions, storage, generation counters and GPU flag sources moved together.
// World and revision offsets remain absolute in the CPU profile.
constexpr size_t ground_field_shift(GameBuild build) {
    return build == GameBuild::Build27314317 ? 0x18u : 0u;
}

struct CpuFeatures {
    bool has_avx2 = false;
    bool has_fma = false;
    bool has_f16c = false;
};

#ifndef DT_CORE_OPT_HOST_TEST
struct CoreRuntimeContext {
    const DtHostApi* api = nullptr;
    uintptr_t game_base = 0;
    uint32_t image_size = 0;
    CpuFeatures cpu{};
    bool verbose = false;
    GameBuild build = GameBuild::Build27184849;
};

extern CoreRuntimeContext g_core_ctx;

template <typename Byte>
inline Byte* ground_fields(Byte* ground) {
    return ground + ground_field_shift(g_core_ctx.build);
}

inline uintptr_t game_va(uint32_t rva) {
    return g_core_ctx.game_base + static_cast<uintptr_t>(rva);
}

inline void core_log(const char* msg) {
    if (g_core_ctx.api && g_core_ctx.api->log)
        g_core_ctx.api->log(DT_LOG_INFO, "core-optimizations", msg);
}

inline void core_warn(const char* msg) {
    if (g_core_ctx.api && g_core_ctx.api->log)
        g_core_ctx.api->log(DT_LOG_WARN, "core-optimizations", msg);
}

// Module registration entry points implemented in disjoint compilation units.
uint32_t init_grain_gpu_opt(const DtHostApi* api, const CpuFeatures& cpu);
uint32_t init_cpu_sim_opt(const DtHostApi* api, const CpuFeatures& cpu);
uint32_t init_shader_compile_opt(const DtHostApi* api);
uint32_t init_tow_chain_opt(const DtHostApi* api, const CpuFeatures& cpu, GameBuild build, bool disabled);
#endif

} // namespace dt_core_opt
