/* Dirt Town Tow-Chain Optimization — Standalone Runtime Plugin (tow_optimization.dll)
 *
 * Compiled WITHOUT -mavx2/-mfma so dt_mod_init() safely checks CPUID for AVX2 + FMA + OSXSAVE
 * before installing hooks into the AVX2+FMA solver translation units.
 */

#include "dt_mod_api.h"
#include "chain_types.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        __builtin_memcpy(&w, s + i, sizeof(w));
        __builtin_memcpy(d + i, &w, sizeof(w));
    }
    for (; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t w = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
        __builtin_memcpy(d + i, &w, sizeof(w));
    for (; i < n; ++i)
        d[i] = b;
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
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

/* Zero-initialized 1,184,320-byte .bss runtime state (0 raw bytes on disk). */
alignas(64) dt_chain::ChainRuntimeState dt_chain_state;

/* Resolved game function pointers consumed by chain_hooks.S. */
void* dt_ptr_dt_chain_alloc = nullptr;
void* dt_ptr_dt_chain_free = nullptr;
void* dt_ptr_dt_stock_proxy_get_support = nullptr;
void* dt_ptr_dt_stock_closest_point = nullptr;
void* dt_ptr_dt_stock_build_and_solve = nullptr;
void* dt_ptr_dt_stock_solve_velocity_constraint = nullptr;
void* dt_ptr_dt_stock_collide_shape_vs_hf = nullptr;
void* dt_ptr_stock_node_sort_continue = nullptr;
void* dt_ptr_dt_gen2_stock_aligned_delete = nullptr;

/* Hook targets exported by structured_solver.cpp, wrap_solver.cpp, contact_and_pipeline.cpp,
 * heightfield_narrowphase.cpp, gen2_solver.cpp, and chain_hooks.S. */
void dt_chain_build_base();
void dt_chain_factor_active();
void dt_chain_solve_active_linear();
void dt_chain_eval_residuals();
void dt_chain_eval_energy();
void dt_chain_solve_active_set();
void dt_chain_solve_wrap_tangents();
void dt_chain_eval_wrap_plane_height();
void dt_chain_pick_initial_wrap_dir();
void dt_chain_closest_point_to_contact();
void dt_chain_closest_point_contact0_hook();
void dt_chain_build_and_solve_gate();
void dt_chain_solve_velocity_constraint();
void dt_chain_collide_shape_vs_hf();
void dt_chain_has_active_hf_edge();
void dt_chain_node_sort_hook();

/* Gen-2 Staging 27267753+ pure-math block-tridiagonal solver & NodeContact sort hooks. */
void dt_gen2_block4_factor();
void dt_gen2_block4_solve();
void dt_gen2_skip_sort_temp_buf();
void dt_gen2_sort_node_contacts();
void dt_gen2_sort_temp_free();

} // extern "C"

namespace {

constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct TowBuildTable {
    uint32_t build_id;
    uint32_t is_gen2;
    uint32_t chain_alloc;
    uint32_t chain_free;
    // Gen-1 fields (builds 27140130 & 27184849; zero/empty on Gen-2 builds)
    uint32_t proxy_get_support;
    uint32_t tow_delta;        // +0x73200 for almost all Gen-1 tow functions on 27184849
    uint32_t closest_point;
    uint32_t scratch_0[1];
    uint32_t scratch_1[1];
    uint32_t scratch_2[1];
    uint8_t e1_exp[24];
    uint8_t e2_exp[23];
    uint32_t solve_vel_site;
    uint32_t line_tail_delta;
    uint32_t gen1_node_sort_site[1];
    uint32_t gen1_build_base_site;
    uint32_t gen1_factor_site;
    uint32_t gen1_solve_lin_sites[3];
    uint32_t gen1_residuals_sites[3];
    uint32_t gen1_energy_sites[4];
    uint32_t gen1_active_set_site;
    uint32_t gen1_wrap_tangents_site;
    uint32_t gen1_wrap_height_site;
    uint32_t gen1_wrap_dir_sites[2];
    uint32_t gen1_contact0_site;
    uint32_t gen1_contact1_site;
    uint32_t gen1_gate_sites[2];
    uint32_t gen1_hf_collide_sites[2];
    uint32_t gen1_hf_edge_site;
    // Gen-2 fields (Staging build 27267753+; zero on Gen-1 builds)
    uint32_t gen2_factor_site;
    uint32_t gen2_factor_target;
    uint32_t gen2_solve_sites[2];
    uint32_t gen2_solve_target;
    uint32_t gen2_sort_buf_site;
    uint32_t gen2_sort_buf_target;
    uint32_t gen2_sort_inplace_site;
    uint32_t gen2_sort_inplace_target;
    uint32_t gen2_sort_free_site;
    uint32_t gen2_sort_free_target;
};

constexpr TowBuildTable kBuild27267753 = {
    27267753u, 1u,
    0x1B55180u, 0x1B55120u,
    // Gen-1 unused on Staging 27267753
    0u, 0u, 0u,
    {}, {}, {},
    {0u}, {0u},
    0u, 0u,
    {},
    0u, 0u,
    {0u, 0u, 0u},
    {0u, 0u, 0u},
    {0u, 0u, 0u, 0u},
    0u, 0u, 0u,
    {0u, 0u},
    0u, 0u,
    {0u, 0u},
    {0u, 0u},
    0u,
    // Gen-2 verified Staging 27267753 call sites
    0x12B7F8Bu, 0x12B2470u,
    {0x12B91DAu, 0x12B958Au}, 0x12B1B00u,
    0x12DB0F5u, 0x1ACB320u,
    0x12DE2D2u, 0x12B5270u,
    0x12DB183u, 0x1B55130u,
};

constexpr TowBuildTable kBuild27290801 = {
    27290801u, 1u,
    0x1B95D40u, 0x1B95CE0u,
    // Gen-1 unused on Staging 27290801
    0u, 0u, 0u,
    {}, {}, {},
    {0u}, {0u},
    0u, 0u,
    {},
    0u, 0u,
    {0u, 0u, 0u},
    {0u, 0u, 0u},
    {0u, 0u, 0u, 0u},
    0u, 0u, 0u,
    {0u, 0u},
    0u, 0u,
    {0u, 0u},
    {0u, 0u},
    0u,
    // Gen-2 verified Staging 27290801 call sites
    0x12F750Bu, 0x12F19F0u,
    {0x12F875Au, 0x12F8B0Au}, 0x12F1080u,
    0x131A675u, 0x1B0AB60u,
    0x131D852u, 0x12F47F0u,
    0x131A703u, 0x1B95CF0u,
};

constexpr TowBuildTable kBuild27184849 = {
    27184849u, 0u,
    0x1B43C40u, 0x1B43BC0u,
    0x1A08780u, 0x73200u, 0x137FEF0u,
    {0x1374B7Bu}, {0x1374B9Eu}, {0x1375230u},
    {
        0x4c, 0x89, 0xf9, 0xe8, 0x9a, 0xf0, 0x7c, 0x00,
        0x4d, 0x89, 0xf8, 0x31, 0xd2, 0x48, 0x89, 0xc1,
        0xe8, 0x1d, 0xd8, 0x55, 0x00, 0x49, 0x89, 0xc1,
    },
    {
        0x4d, 0x85, 0xc9, 0x0f, 0x84, 0x37, 0x02, 0x00,
        0x00, 0x4c, 0x89, 0xfa, 0x4c, 0x89, 0xc9, 0xc5,
        0xf8, 0x77, 0xe8, 0x99, 0xe9, 0x7c, 0x00,
    },
    0x1918289u, 0x10u,
    {0x138B64Du},
    0x1384C2Au, 0x13A5079u,
    {0x13A820Bu, 0x13A8C2Au, 0x13A6CE9u},
    {0x13A80F7u, 0x13A823Du, 0x13A90AAu},
    {0x13A8108u, 0x13A8345u, 0x13A87CBu, 0x13A90BFu},
    0x1381484u, 0x1382590u, 0x138E031u,
    {0x1383CBEu, 0x138DF60u},
    0x1383954u, 0x1384D5Du,
    {0x1385935u, 0x1399523u},
    {0x138A9AAu, 0x138D618u},
    0x138D5C7u,
    // Gen-2 unused on 27184849
    0u, 0u,
    {0u, 0u}, 0u,
    0u, 0u,
    0u, 0u,
    0u, 0u,
};

constexpr TowBuildTable kBuild27140130 = {
    27140130u, 0u,
    0x1ACC5C0u, 0x1ACC540u,
    0x1993260u, 0x0u, 0x130CCC0u,
    {0x1301AAAu}, {0x1301ACDu}, {0x130211Fu},
    {
        0x4c, 0x89, 0xf9, 0xe8, 0xeb, 0xaa, 0x7c, 0x00,
        0x4d, 0x89, 0xf8, 0x31, 0xd2, 0x48, 0x89, 0xc1,
        0xe8, 0x6e, 0xd5, 0x55, 0x00, 0x49, 0x89, 0xc1,
    },
    {
        0x4d, 0x85, 0xc9, 0x0f, 0x84, 0x38, 0x02, 0x00,
        0x00, 0x4c, 0x89, 0xfa, 0x4c, 0x89, 0xc9, 0xc5,
        0xf8, 0x77, 0xe8, 0x2a, 0xa4, 0x7c, 0x00,
    },
    0x18A39A9u, 0x0u,
    {0x131844Du},
    0x1311A2Au, 0x1331E79u,
    {0x133500Bu, 0x1335A2Au, 0x1333AE9u},
    {0x1334EF7u, 0x133503Du, 0x1335EAAu},
    {0x1334F08u, 0x1335145u, 0x13355CBu, 0x1335EBFu},
    0x130E284u, 0x130F390u, 0x131AE31u,
    {0x1310ABEu, 0x131AD60u},
    0x1310754u, 0x1311B5Du,
    {0x1312735u, 0x1326323u},
    {0x13177AAu, 0x131A418u},
    0x131A3C7u,
    // Gen-2 unused on 27140130
    0u, 0u,
    {0u, 0u}, 0u,
    0u, 0u,
    0u, 0u,
    0u, 0u,
};

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}

void cpuid_query(uint32_t leaf, uint32_t subleaf, uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) {
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(subleaf));
}

bool cpu_supports_avx2_fma() {
    uint32_t a = 0, b = 0, c = 0, d = 0;
    cpuid_query(0, 0, a, b, c, d);
    if (a < 7u)
        return false;
    cpuid_query(1, 0, a, b, c, d);
    constexpr uint32_t kFmaBit = 1u << 12;
    constexpr uint32_t kOsxsaveBit = 1u << 27;
    constexpr uint32_t kAvxBit = 1u << 28;
    if ((c & (kFmaBit | kOsxsaveBit | kAvxBit)) != (kFmaBit | kOsxsaveBit | kAvxBit))
        return false;
    uint32_t xcr0_lo = 0, xcr0_hi = 0;
    asm volatile("xgetbv" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0u));
    if ((xcr0_lo & 0x6u) != 0x6u)
        return false;
    cpuid_query(7, 0, a, b, c, d);
    constexpr uint32_t kAvx2Bit = 1u << 5;
    return (b & kAvx2Bit) != 0;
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

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, hook_jump))
        return DT_MOD_ERR_INVALID_ARG;
    const TowBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27290801Sha)) {
        tbl = &kBuild27290801;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        tbl = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, "tow-optimization",
                 "Unsupported Dirt Town build (requires Steam build 27290801, 27267753, 27184849, or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    if (env_flag_disabled("DT_TOW_OPT")) {
        api->log(DT_LOG_INFO, "tow-optimization", "disabled via DT_TOW_OPT=off; no hooks installed.");
        return DT_MOD_OK;
    }
    if (!cpu_supports_avx2_fma()) {
        api->log(DT_LOG_WARN, "tow-optimization", "CPU lacks AVX2+FMA support; skipping tow-chain optimization safely");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, "tow-optimization", "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    if (tbl->is_gen2) {
        dt_ptr_dt_chain_alloc = api->resolve_rva(tbl->chain_alloc);
        dt_ptr_dt_chain_free = api->resolve_rva(tbl->chain_free);

        CHECK_OK(api->hook_call(tbl->gen2_factor_site, tbl->gen2_factor_target,
                                reinterpret_cast<void*>(&dt_gen2_block4_factor), nullptr),
                 "gen2_block4_factor");
        for (uint32_t site : tbl->gen2_solve_sites) {
            CHECK_OK(api->hook_call(site, tbl->gen2_solve_target,
                                    reinterpret_cast<void*>(&dt_gen2_block4_solve), nullptr),
                     "gen2_block4_solve");
        }
        CHECK_OK(api->hook_call(tbl->gen2_sort_buf_site, tbl->gen2_sort_buf_target,
                                reinterpret_cast<void*>(&dt_gen2_skip_sort_temp_buf), nullptr),
                 "gen2_sort_temp_buf");
        CHECK_OK(api->hook_call(tbl->gen2_sort_inplace_site, tbl->gen2_sort_inplace_target,
                                reinterpret_cast<void*>(&dt_gen2_sort_node_contacts), nullptr),
                 "gen2_sort_node_contacts");
        CHECK_OK(api->hook_call(tbl->gen2_sort_free_site, tbl->gen2_sort_free_target,
                                reinterpret_cast<void*>(&dt_gen2_sort_temp_free),
                                &dt_ptr_dt_gen2_stock_aligned_delete),
                 "gen2_sort_temp_free");

        api->log(DT_LOG_INFO, "tow-optimization",
                 "Dirt Town Tow-Chain Optimization Gen-2 (AVX2+FMA) plugin initialized");
        return DT_MOD_OK;
    }

    const uint32_t d = tbl->tow_delta;
    dt_chain_state.line_tail_delta = tbl->line_tail_delta;

    dt_ptr_dt_chain_alloc = api->resolve_rva(tbl->chain_alloc);
    dt_ptr_dt_chain_free = api->resolve_rva(tbl->chain_free);
    dt_ptr_dt_stock_proxy_get_support = api->resolve_rva(tbl->proxy_get_support);
    dt_ptr_dt_stock_closest_point = api->resolve_rva(tbl->closest_point);
    dt_ptr_dt_stock_build_and_solve = api->resolve_rva(0x130DFB0u + d);
    dt_ptr_dt_stock_solve_velocity_constraint = api->resolve_rva(0x1312330u + d);
    dt_ptr_dt_stock_collide_shape_vs_hf = api->resolve_rva(0x1327B70u + d);
    dt_ptr_stock_node_sort_continue = api->resolve_rva(0x13187F1u + d);

    // 1. Tow finalizer scratch-storage merge edits (NOP-padded to original instruction ranges).
    {
        const uint8_t e0_exp[8] = {0x4c, 0x8d, 0x3c, 0xc5, 0x00, 0x00, 0x00, 0x00};
        const uint8_t e0_new[8] = {0x49, 0x89, 0xc7, 0x49, 0xc1, 0xe7, 0x04, 0x90};
        const uint8_t e1_new[24] = {
            0x4d, 0x89, 0xf9, 0x49, 0xd1, 0xe9, 0x49, 0x01,
            0xf1, 0xeb, 0x0d, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        };
        const uint8_t e2_new[23] = {
            0xc5, 0xf8, 0x77, 0xeb, 0x12, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        };
        for (uint32_t rva : tbl->scratch_0) {
            CHECK_OK(api->patch_bytes(rva, e0_exp, e0_new, sizeof(e0_exp)), "scratch_0");
        }
        for (uint32_t rva : tbl->scratch_1) {
            CHECK_OK(api->patch_bytes(rva, tbl->e1_exp, e1_new, sizeof(e1_new)), "scratch_1");
        }
        for (uint32_t rva : tbl->scratch_2) {
            CHECK_OK(api->patch_bytes(rva, tbl->e2_exp, e2_new, sizeof(e2_new)), "scratch_2");
        }
    }

    // 2. All 25 Gen-1 call/tail-jump solver, wrap geometry, HeightField narrowphase, contact & multi-chain pipeline hooks.
    CHECK_OK(api->hook_call(tbl->gen1_build_base_site, 0x132C320u + d, reinterpret_cast<void*>(&dt_chain_build_base), nullptr), "build_base");
    CHECK_OK(api->hook_call(tbl->gen1_factor_site, 0x132F740u + d, reinterpret_cast<void*>(&dt_chain_factor_active), nullptr), "factor_active");
    for (uint32_t site : tbl->gen1_solve_lin_sites) {
        CHECK_OK(api->hook_call(site, 0x1331DA0u + d, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin");
    }
    for (uint32_t site : tbl->gen1_residuals_sites) {
        CHECK_OK(api->hook_call(site, 0x1333B00u + d, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals");
    }
    for (uint32_t site : tbl->gen1_energy_sites) {
        CHECK_OK(api->hook_call(site, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy");
    }
    CHECK_OK(api->hook_call(tbl->gen1_active_set_site, 0x1334C60u + d, reinterpret_cast<void*>(&dt_chain_solve_active_set), nullptr), "solve_active_set");
    CHECK_OK(api->hook_call(tbl->gen1_wrap_tangents_site, 0x1339650u + d, reinterpret_cast<void*>(&dt_chain_solve_wrap_tangents), nullptr), "wrap_tangents");
    CHECK_OK(api->hook_call(tbl->gen1_wrap_height_site, 0x1339550u + d, reinterpret_cast<void*>(&dt_chain_eval_wrap_plane_height), nullptr), "wrap_height");
    for (uint32_t site : tbl->gen1_wrap_dir_sites) {
        CHECK_OK(api->hook_call(site, 0x1338F00u + d, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir");
    }
    CHECK_OK(api->hook_call(tbl->gen1_contact0_site, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_contact0_hook), &dt_ptr_dt_stock_closest_point), "contact_0");
    CHECK_OK(api->hook_call(tbl->gen1_contact1_site, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_to_contact), nullptr), "contact_1");
    for (uint32_t site : tbl->gen1_gate_sites) {
        CHECK_OK(api->hook_call(site, 0x130DFB0u + d, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), &dt_ptr_dt_stock_build_and_solve), "gate");
    }
    CHECK_OK(api->hook_call(tbl->solve_vel_site, 0x1312330u + d, reinterpret_cast<void*>(&dt_chain_solve_velocity_constraint), &dt_ptr_dt_stock_solve_velocity_constraint), "solve_vel_constraint");
    for (uint32_t site : tbl->gen1_hf_collide_sites) {
        CHECK_OK(api->hook_call(site, 0x1327B70u + d, reinterpret_cast<void*>(&dt_chain_collide_shape_vs_hf), &dt_ptr_dt_stock_collide_shape_vs_hf), "hf_collide");
    }
    CHECK_OK(api->hook_call(tbl->gen1_hf_edge_site, 0x132A8E0u + d, reinterpret_cast<void*>(&dt_chain_has_active_hf_edge), nullptr), "hf_has_active_edge");

    // 3. Inline zero-alloc NodeContact stable sort hook.
    {
        const uint8_t sort_exp[10] = {0x48, 0xb8, 0xef, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
        for (uint32_t rva : tbl->gen1_node_sort_site) {
            CHECK_OK(api->hook_jump(rva, sort_exp, sizeof(sort_exp), reinterpret_cast<void*>(&dt_chain_node_sort_hook), nullptr), "node_sort");
        }
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, "tow-optimization", "Dirt Town Tow-Chain Optimization (AVX2+FMA) plugin initialized");
    return DT_MOD_OK;
}
