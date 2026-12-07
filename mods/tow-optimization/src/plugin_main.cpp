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

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

/* Zero-initialized 1,183,936-byte .bss runtime state (0 raw bytes on disk). */
alignas(64) dt_chain::ChainRuntimeState dt_chain_state;

/* Resolved game function pointers consumed by chain_hooks.S. */
void* dt_ptr_dt_chain_alloc = nullptr;
void* dt_ptr_dt_chain_free = nullptr;
void* dt_ptr_dt_stock_proxy_get_support = nullptr;
void* dt_ptr_dt_stock_build_base = nullptr;
void* dt_ptr_dt_stock_closest_point = nullptr;
void* dt_ptr_dt_stock_build_and_solve = nullptr;
void* dt_ptr_dt_stock_solve_velocity_constraint = nullptr;
void* dt_ptr_stock_node_sort_continue = nullptr;

/* Hook targets exported by structured_solver.cpp, wrap_solver.cpp, contact_and_pipeline.cpp, chain_hooks.S. */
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
void dt_chain_build_and_solve_gate();
void dt_chain_solve_velocity_constraint();
void dt_chain_node_sort_hook();

} // extern "C"

namespace {

constexpr char kTargetExeSha256[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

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

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;
    if (!api->exe_sha256 || !str_eq(api->exe_sha256, kTargetExeSha256)) {
        api->log(DT_LOG_WARN, "tow-optimization", "Unsupported Dirt Town build (requires Steam build 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    if (!cpu_supports_avx2_fma()) {
        api->log(DT_LOG_WARN, "tow-optimization", "CPU lacks AVX2+FMA support; skipping tow-chain optimization safely");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    dt_ptr_dt_chain_alloc = api->resolve_rva(0x1ACC5C0u);
    dt_ptr_dt_chain_free = api->resolve_rva(0x1ACC540u);
    dt_ptr_dt_stock_proxy_get_support = api->resolve_rva(0x1993260u);
    dt_ptr_dt_stock_build_base = api->resolve_rva(0x132C320u);
    dt_ptr_dt_stock_closest_point = api->resolve_rva(0x130CCC0u);
    dt_ptr_dt_stock_build_and_solve = api->resolve_rva(0x130DFB0u);
    dt_ptr_dt_stock_solve_velocity_constraint = api->resolve_rva(0x1312330u);
    dt_ptr_stock_node_sort_continue = api->resolve_rva(0x13187F1u);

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
        const uint8_t e1_exp[24] = {
            0x4c, 0x89, 0xf9, 0xe8, 0xeb, 0xaa, 0x7c, 0x00,
            0x4d, 0x89, 0xf8, 0x31, 0xd2, 0x48, 0x89, 0xc1,
            0xe8, 0x6e, 0xd5, 0x55, 0x00, 0x49, 0x89, 0xc1,
        };
        const uint8_t e1_new[24] = {
            0x4d, 0x89, 0xf9, 0x49, 0xd1, 0xe9, 0x49, 0x01,
            0xf1, 0xeb, 0x0d, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        };
        const uint8_t e2_exp[23] = {
            0x4d, 0x85, 0xc9, 0x0f, 0x84, 0x38, 0x02, 0x00,
            0x00, 0x4c, 0x89, 0xfa, 0x4c, 0x89, 0xc9, 0xc5,
            0xf8, 0x77, 0xe8, 0x2a, 0xa4, 0x7c, 0x00,
        };
        const uint8_t e2_new[23] = {
            0xc5, 0xf8, 0x77, 0xeb, 0x12, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        };
        CHECK_OK(api->patch_bytes(0x1301AAAu, e0_exp, e0_new, sizeof(e0_exp)), "scratch_0");
        CHECK_OK(api->patch_bytes(0x1301ACDu, e1_exp, e1_new, sizeof(e1_exp)), "scratch_1");
        CHECK_OK(api->patch_bytes(0x130211Fu, e2_exp, e2_new, sizeof(e2_exp)), "scratch_2");
    }

    // 2. All 22 call/tail-jump solver, wrap geometry, contact & multi-chain pipeline hooks.
    CHECK_OK(api->hook_call(0x1311A2Au, 0x132C320u, reinterpret_cast<void*>(&dt_chain_build_base), &dt_ptr_dt_stock_build_base), "build_base");
    CHECK_OK(api->hook_call(0x1331E79u, 0x132F740u, reinterpret_cast<void*>(&dt_chain_factor_active), nullptr), "factor_active");
    CHECK_OK(api->hook_call(0x133500Bu, 0x1331DA0u, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_0");
    CHECK_OK(api->hook_call(0x1335A2Au, 0x1331DA0u, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_1");
    CHECK_OK(api->hook_call(0x1333AE9u, 0x1331DA0u, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin_tail");
    CHECK_OK(api->hook_call(0x1334EF7u, 0x1333B00u, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_0");
    CHECK_OK(api->hook_call(0x133503Du, 0x1333B00u, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_1");
    CHECK_OK(api->hook_call(0x1335EAAu, 0x1333B00u, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals_2");
    CHECK_OK(api->hook_call(0x1334F08u, 0x1333E30u, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_0");
    CHECK_OK(api->hook_call(0x1335145u, 0x1333E30u, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_1");
    CHECK_OK(api->hook_call(0x13355CBu, 0x1333E30u, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_2");
    CHECK_OK(api->hook_call(0x1335EBFu, 0x1333E30u, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy_3");
    CHECK_OK(api->hook_call(0x130E284u, 0x1334C60u, reinterpret_cast<void*>(&dt_chain_solve_active_set), nullptr), "solve_active_set");
    CHECK_OK(api->hook_call(0x130F390u, 0x1339650u, reinterpret_cast<void*>(&dt_chain_solve_wrap_tangents), nullptr), "wrap_tangents");
    CHECK_OK(api->hook_call(0x131AE31u, 0x1339550u, reinterpret_cast<void*>(&dt_chain_eval_wrap_plane_height), nullptr), "wrap_height");
    CHECK_OK(api->hook_call(0x1310ABEu, 0x1338F00u, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir_0");
    CHECK_OK(api->hook_call(0x131AD60u, 0x1338F00u, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir_1");
    CHECK_OK(api->hook_call(0x1310754u, 0x130CCC0u, reinterpret_cast<void*>(&dt_chain_closest_point_to_contact), &dt_ptr_dt_stock_closest_point), "contact_0");
    CHECK_OK(api->hook_call(0x1311B5Du, 0x130CCC0u, reinterpret_cast<void*>(&dt_chain_closest_point_to_contact), nullptr), "contact_1");
    CHECK_OK(api->hook_call(0x1312735u, 0x130DFB0u, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), &dt_ptr_dt_stock_build_and_solve), "gate_0");
    CHECK_OK(api->hook_call(0x1326323u, 0x130DFB0u, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), nullptr), "gate_1");
    CHECK_OK(api->hook_call(0x18A39A9u, 0x1312330u, reinterpret_cast<void*>(&dt_chain_solve_velocity_constraint), &dt_ptr_dt_stock_solve_velocity_constraint), "solve_vel_constraint");

    // 3. Inline zero-alloc NodeContact stable sort hook.
    {
        const uint8_t sort_exp[10] = {0x48, 0xb8, 0xef, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
        CHECK_OK(api->hook_jump(0x131844Du, sort_exp, sizeof(sort_exp), reinterpret_cast<void*>(&dt_chain_node_sort_hook), nullptr), "node_sort");
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, "tow-optimization", "Dirt Town Tow-Chain Optimization (AVX2+FMA) plugin initialized");
    return DT_MOD_OK;
}
