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

/* Hook targets exported by structured_solver.cpp, wrap_solver.cpp, contact_and_pipeline.cpp,
 * heightfield_narrowphase.cpp, and chain_hooks.S. */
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

} // extern "C"

namespace {

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct TowBuildTable {
    uint32_t chain_alloc;
    uint32_t chain_free;
    uint32_t proxy_get_support;
    uint32_t tow_delta;        // +0x73200 for almost all tow functions on 27184849
    uint32_t closest_point;
    uint32_t scratch_0;
    uint32_t scratch_1;
    uint32_t scratch_2;
    uint8_t e1_exp[24];
    uint8_t e2_exp[23];
    uint32_t solve_vel_site;
    uint32_t line_tail_delta;
};

constexpr TowBuildTable kBuild27184849 = {
    0x1B43C40u, 0x1B43BC0u, 0x1A08780u, 0x73200u, 0x137FEF0u,
    0x1374B7Bu, 0x1374B9Eu, 0x1375230u,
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
    0x1918289u,
    0x10u,
};

constexpr TowBuildTable kBuild27140130 = {
    0x1ACC5C0u, 0x1ACC540u, 0x1993260u, 0x0u, 0x130CCC0u,
    0x1301AAAu, 0x1301ACDu, 0x130211Fu,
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
    0x18A39A9u,
    0x0u,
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
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, "tow-optimization", "Unsupported Dirt Town build (requires Steam build 27184849 or 27140130); skipping");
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

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, "tow-optimization", "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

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
        CHECK_OK(api->patch_bytes(tbl->scratch_0, e0_exp, e0_new, sizeof(e0_exp)), "scratch_0");
        CHECK_OK(api->patch_bytes(tbl->scratch_1, tbl->e1_exp, e1_new, sizeof(e1_new)), "scratch_1");
        CHECK_OK(api->patch_bytes(tbl->scratch_2, tbl->e2_exp, e2_new, sizeof(e2_new)), "scratch_2");
    }

    // 2. All 25 call/tail-jump solver, wrap geometry, HeightField narrowphase, contact & multi-chain pipeline hooks.
    CHECK_OK(api->hook_call(0x1311A2Au + d, 0x132C320u + d, reinterpret_cast<void*>(&dt_chain_build_base), nullptr), "build_base");
    CHECK_OK(api->hook_call(0x1331E79u + d, 0x132F740u + d, reinterpret_cast<void*>(&dt_chain_factor_active), nullptr), "factor_active");
    CHECK_OK(api->hook_call(0x133500Bu + d, 0x1331DA0u + d, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_0");
    CHECK_OK(api->hook_call(0x1335A2Au + d, 0x1331DA0u + d, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_1");
    CHECK_OK(api->hook_call(0x1333AE9u + d, 0x1331DA0u + d, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_tail");
    CHECK_OK(api->hook_call(0x1334EF7u + d, 0x1333B00u + d, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_0");
    CHECK_OK(api->hook_call(0x133503Du + d, 0x1333B00u + d, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_1");
    CHECK_OK(api->hook_call(0x1335EAAu + d, 0x1333B00u + d, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_2");
    CHECK_OK(api->hook_call(0x1334F08u + d, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_0");
    CHECK_OK(api->hook_call(0x1335145u + d, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_1");
    CHECK_OK(api->hook_call(0x13355CBu + d, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_2");
    CHECK_OK(api->hook_call(0x1335EBFu + d, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_3");
    CHECK_OK(api->hook_call(0x130E284u + d, 0x1334C60u + d, reinterpret_cast<void*>(&dt_chain_solve_active_set), nullptr), "solve_active_set");
    CHECK_OK(api->hook_call(0x130F390u + d, 0x1339650u + d, reinterpret_cast<void*>(&dt_chain_solve_wrap_tangents), nullptr), "wrap_tangents");
    CHECK_OK(api->hook_call(0x131AE31u + d, 0x1339550u + d, reinterpret_cast<void*>(&dt_chain_eval_wrap_plane_height), nullptr), "wrap_height");
    CHECK_OK(api->hook_call(0x1310ABEu + d, 0x1338F00u + d, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir_0");
    CHECK_OK(api->hook_call(0x131AD60u + d, 0x1338F00u + d, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir_1");
    CHECK_OK(api->hook_call(0x1310754u + d, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_contact0_hook), &dt_ptr_dt_stock_closest_point), "contact_0");
    CHECK_OK(api->hook_call(0x1311B5Du + d, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_to_contact), nullptr), "contact_1");
    CHECK_OK(api->hook_call(0x1312735u + d, 0x130DFB0u + d, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), &dt_ptr_dt_stock_build_and_solve), "gate_0");
    CHECK_OK(api->hook_call(0x1326323u + d, 0x130DFB0u + d, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), nullptr), "gate_1");
    CHECK_OK(api->hook_call(tbl->solve_vel_site, 0x1312330u + d, reinterpret_cast<void*>(&dt_chain_solve_velocity_constraint), &dt_ptr_dt_stock_solve_velocity_constraint), "solve_vel_constraint");
    CHECK_OK(api->hook_call(0x13177AAu + d, 0x1327B70u + d, reinterpret_cast<void*>(&dt_chain_collide_shape_vs_hf), &dt_ptr_dt_stock_collide_shape_vs_hf), "hf_collide_node");
    CHECK_OK(api->hook_call(0x131A418u + d, 0x1327B70u + d, reinterpret_cast<void*>(&dt_chain_collide_shape_vs_hf), nullptr), "hf_collide_seg");
    CHECK_OK(api->hook_call(0x131A3C7u + d, 0x132A8E0u + d, reinterpret_cast<void*>(&dt_chain_has_active_hf_edge), nullptr), "hf_has_active_edge");

    // 3. Inline zero-alloc NodeContact stable sort hook.
    {
        const uint8_t sort_exp[10] = {0x48, 0xb8, 0xef, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
        CHECK_OK(api->hook_jump(0x131844Du + d, sort_exp, sizeof(sort_exp), reinterpret_cast<void*>(&dt_chain_node_sort_hook), nullptr), "node_sort");
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, "tow-optimization", "Dirt Town Tow-Chain Optimization (AVX2+FMA) plugin initialized");
    return DT_MOD_OK;
}
