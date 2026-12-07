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

constexpr char kBuild27184849Sha[] =
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] =
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kTargetExeSha256[] =
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";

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
    bool is_27184849 = true;
};

extern CoreRuntimeContext g_core_ctx;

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
#endif

} // namespace dt_core_opt
