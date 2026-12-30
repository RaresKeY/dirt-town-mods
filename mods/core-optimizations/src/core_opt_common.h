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

constexpr char kBuild27700264Sha[] =
    "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] =
    "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] =
    "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] =
    "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] =
    "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] =
    "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] =
    "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27366926Sha[] =
    "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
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
    Build27366926 = 5,
    Build27397682 = 6,
    Build27427751 = 7,
    Build27489676 = 8,
    Build27601761 = 9,
    Build27634278 = 10,
    Build27700264 = 11,
    Build27535554 = 12,
};

// The dimension, cell storage, block, and GPU flag-pack fields moved independently on Staging 3/4.
// Resolve the layout once so the simulation and GPU hooks share the exact verified offsets.
struct GroundLayout {
    uint32_t dimensions;
    uint32_t cells;
    uint32_t blocks;
    uint32_t flag_base;
    uint32_t flag_b;
    uint32_t flag_c;
    uint32_t flag_d;
};

constexpr GroundLayout ground_layout(GameBuild build) {
    switch (build) {
        case GameBuild::Build27700264:
            return {0u, 0x08u, 0x28u, 0x7C0u, 0x4C0u, 0x4F0u, 0x520u};
        case GameBuild::Build27634278:
        case GameBuild::Build27601761:
        case GameBuild::Build27535554:
            return {0u, 0x08u, 0x40u, 0x7D8u, 0x4D8u, 0x508u, 0x538u};
        case GameBuild::Build27489676:
        case GameBuild::Build27427751:
        case GameBuild::Build27397682:
            return {0u, 0x08u, 0x40u, 0x7D0u, 0x4D0u, 0x500u, 0x530u};
        case GameBuild::Build27366926:
        case GameBuild::Build27314317:
            return {0x18u, 0x18u, 0x18u, 0x7A8u, 0x4A8u, 0x4D8u, 0x508u};
        default:
            return {0u, 0u, 0u, 0x790u, 0x490u, 0x4C0u, 0x4F0u};
    }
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
    GroundLayout ground{};
    bool vec_size_abi = false;
};

extern CoreRuntimeContext g_core_ctx;

template <typename Byte>
inline Byte* ground_dimensions(Byte* ground) {
    return ground + g_core_ctx.ground.dimensions;
}

template <typename Byte>
inline Byte* ground_cells(Byte* ground) {
    return ground + g_core_ctx.ground.cells;
}

template <typename Byte>
inline Byte* ground_blocks(Byte* ground) {
    return ground + g_core_ctx.ground.blocks;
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
