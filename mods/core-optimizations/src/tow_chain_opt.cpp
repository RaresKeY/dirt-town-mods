/* Dirt Town Tow-Chain Optimization initializes from Core's baseline ISA.
 * The AVX2/FMA solvers live in separate translation units.
 */

#include "core_opt_common.h"
#include "chain_types.h"

extern "C" {

#ifdef DT_CHAIN_FREESTANDING
__declspec(dllimport) void* __stdcall VirtualAlloc(void* addr, size_t size, uint32_t alloc_type, uint32_t protect);

/* Heap-allocated 1,184,320-byte Gen-1 runtime state (allocated via VirtualAlloc in Gen-1 Apply). */
dt_chain::ChainRuntimeState* dt_chain_state_ptr = nullptr;
#else
alignas(64) static dt_chain::ChainRuntimeState g_host_chain_state{};
dt_chain::ChainRuntimeState* dt_chain_state_ptr = &g_host_chain_state;
#endif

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
uint8_t dt_gen2_vec_size_abi = 0u;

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

constexpr TowBuildTable kBuild27700264 = {
    27700264u, 1u,
    0x1B24CE0u, 0x1B24C80u,
    // Gen-1 unused on Staging 27700264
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
    // Gen-2 verified Staging 27700264 call sites (block4 factor is inlined; contact sort uses shared 0x1298720)
    0u, 0u,
    {0x12BB851u, 0x12BD12Eu}, 0x12B5E30u,
    0u, 0u,
    0u, 0u,
    0u, 0u,
};

constexpr TowBuildTable kBuild27634278 = {
    27634278u, 1u,
    0x1C974D0u, 0x1C97470u,
    // Gen-1 unused on Staging 27634278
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
    // Gen-2 verified Staging 27634278 call sites (block4 factor is inlined in step)
    0u, 0u,
    {0x1397023u, 0x1398910u}, 0x138EA10u,
    0x13B166Au, 0x1C36D60u,
    0x13B4468u, 0x1392670u,
    0x13B16B2u, 0x1C97480u,
};

constexpr TowBuildTable kBuild27601761 = {
    27601761u, 1u,
    0x1C73E10u, 0x1C73DB0u,
    // Gen-1 unused on Staging 27601761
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
    // Gen-2 verified Staging 27601761 call sites (block4 factor is inlined in step)
    0u, 0u,
    {0x1374FE3u, 0x13768D0u}, 0x136C9D0u,
    0x138F62Au, 0x1C13430u,
    0x1392428u, 0x1370630u,
    0x138F672u, 0x1C73DC0u,
};

constexpr TowBuildTable kBuild27535554 = {
    27535554u, 1u,
    0x1CFA9F0u, 0x1CFA990u,
    // Gen-1 unused on Public 27535554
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
    // Gen-2 factorization is inlined. Hook both solves and all three sort paths.
    0u, 0u,
    {0x13E7F13u, 0x13E9800u}, 0x13DF910u,
    0x140248Au, 0x1C9C060u,
    0x14052F1u, 0x13E3570u,
    0x14024D2u, 0x1CFA9A0u,
};

constexpr TowBuildTable kBuild27489676 = {
    27489676u, 1u,
    0x1CFCE40u, 0x1CFCDE0u,
    // Gen-1 unused on Staging 27489676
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
    // Gen-2 verified Staging 27489676 call sites
    0x1444ECBu, 0x143F3B0u,
    {0x144611Au, 0x14464CAu}, 0x143EA40u,
    0x1468A35u, 0x1C6E020u,
    0x146BC12u, 0x14421B0u,
    0x1468AC3u, 0x1CFCDF0u,
};

constexpr TowBuildTable kBuild27427751 = {
    27427751u, 1u,
    0x1CE5A00u, 0x1CE59A0u,
    // Gen-1 unused on Staging 27427751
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
    // Gen-2 verified Staging 27427751 call sites
    0x142F28Bu, 0x1429770u,
    {0x14304DAu, 0x143088Au}, 0x1428E00u,
    0x1452DF5u, 0x1C573A0u,
    0x1455FD2u, 0x142C570u,
    0x1452E83u, 0x1CE59B0u,
};

constexpr TowBuildTable kBuild27397682 = {
    27397682u, 1u,
    0x1CC2B00u, 0x1CC2AA0u,
    // Gen-1 unused on Staging 27397682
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
    // Gen-2 verified Staging 27397682 call sites
    0x140D98Bu, 0x1407E70u,
    {0x140EBDAu, 0x140EF8Au}, 0x1407500u,
    0x14314F5u, 0x1C34150u,
    0x14346D2u, 0x140AC70u,
    0x1431583u, 0x1CC2AB0u,
};

constexpr TowBuildTable kBuild27366926 = {
    27366926u, 1u,
    0x1C0E800u, 0x1C0E7A0u,
    // Gen-1 unused on Public 27366926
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
    // Gen-2 verified Public 27366926 call sites
    0x136D04Bu, 0x1367530u,
    {0x136E29Au, 0x136E64Au}, 0x1366BC0u,
    0x13901B5u, 0x1B85720u,
    0x1393392u, 0x136A330u,
    0x1390243u, 0x1C0E7B0u,
};

constexpr TowBuildTable kBuild27314317 = {
    27314317u, 1u,
    0x1BA5B40u, 0x1BA5AE0u,
    // Gen-1 unused on Staging 27314317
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
    // Gen-2 verified Staging 27314317 call sites
    0x1305E0Bu, 0x13002F0u,
    {0x130705Au, 0x130740Au}, 0x12FF980u,
    0x1328F75u, 0x1B1B720u,
    0x132C152u, 0x13030F0u,
    0x1329003u, 0x1BA5AF0u,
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

enum class TowPass { ReadOnly, Apply };

bool bytes_equal(const uint8_t* a, const uint8_t* b, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

struct TowHookPass {
    const DtHostApi& api;
    TowPass pass;
    uint32_t first_tail_jump;
    uint32_t second_tail_jump;
    uint32_t last_rva = 0u;

    const uint8_t* read_site(uint32_t rva, size_t size) {
        last_rva = rva;
        if (rva >= api.exe_image_size || size > api.exe_image_size - rva)
            return nullptr;
        return static_cast<const uint8_t*>(api.resolve_rva(rva));
    }

    uint32_t patch_bytes(uint32_t rva, const uint8_t* stock, const uint8_t* replacement, size_t size) {
        if (pass == TowPass::Apply) {
            last_rva = rva;
            return api.patch_bytes(rva, stock, replacement, size);
        }
        const uint8_t* bytes = read_site(rva, size);
        return bytes && (bytes_equal(bytes, stock, size) || bytes_equal(bytes, replacement, size))
            ? DT_MOD_OK : DT_MOD_ERR_BYTES_MISMATCH;
    }

    uint32_t hook_call(uint32_t rva, uint32_t target, void* replacement, void** original) {
        if (pass == TowPass::Apply) {
            last_rva = rva;
            return api.hook_call(rva, target, replacement, original);
        }
        // Some solver hooks replace the stock call entirely. A live detour
        // cannot use this path even if the host could chain another plugin.
        const uint8_t* bytes = read_site(rva, 5u);
        const uint8_t opcode = (rva == first_tail_jump || rva == second_tail_jump) ? 0xe9u : 0xe8u;
        if (!bytes || bytes[0] != opcode || target >= api.exe_image_size)
            return DT_MOD_ERR_BYTES_MISMATCH;
        const uint32_t rel = target - (rva + 5u);
        for (uint32_t i = 0; i < 4u; ++i) {
            if (bytes[i + 1u] != static_cast<uint8_t>(rel >> (i * 8u)))
                return DT_MOD_ERR_BYTES_MISMATCH;
        }
        return DT_MOD_OK;
    }

    uint32_t hook_jump(uint32_t rva, const uint8_t* stock, size_t size, void* replacement, void** continuation) {
        if (pass == TowPass::Apply) {
            last_rva = rva;
            return api.hook_jump(rva, stock, size, replacement, continuation);
        }
        const uint8_t* bytes = read_site(rva, size);
        return bytes && bytes_equal(bytes, stock, size) ? DT_MOD_OK : DT_MOD_ERR_BYTES_MISMATCH;
    }
};

void log_tow(const DtHostApi& api, uint32_t level, const char* message) {
    if (api.log)
        api.log(level, "core-optimizations", message);
}

void log_site_failure(const TowHookPass& tow, const char* name) {
    const bool read_only = tow.pass == TowPass::ReadOnly;
    const char* prefix = read_only ? "Tow preflight mismatch at " : "Tow hook failed at ";
    char message[128];
    size_t n = 0;
    while (*prefix)
        message[n++] = *prefix++;
    while (*name)
        message[n++] = *name++;
    for (const char* location = " (RVA 0x"; *location; ++location)
        message[n++] = *location;
    constexpr char hex[] = "0123456789abcdef";
    for (int shift = 28; shift >= 0; shift -= 4)
        message[n++] = hex[(tow.last_rva >> shift) & 0x0fu];
    message[n++] = ')';
    message[n] = '\0';
    log_tow(tow.api, read_only ? DT_LOG_WARN : DT_LOG_ERROR, message);
}

uint32_t configure_tow_hooks(const DtHostApi* api, const TowBuildTable* tbl, TowPass pass) {
    TowHookPass tow{*api, pass, tbl->gen1_solve_lin_sites[2], tbl->solve_vel_site};
#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        log_site_failure(tow, label); \
        return _rc; \
    } \
} while (0)

    if (tbl->is_gen2) {
        if (pass == TowPass::Apply) {
            dt_ptr_dt_chain_alloc = api->resolve_rva(tbl->chain_alloc);
            dt_ptr_dt_chain_free = api->resolve_rva(tbl->chain_free);
            dt_gen2_vec_size_abi = (tbl->build_id >= 27535554u) ? 1u : 0u;
        }

        if (tbl->gen2_factor_site != 0u) {
            CHECK_OK(tow.hook_call(tbl->gen2_factor_site, tbl->gen2_factor_target,
                                    reinterpret_cast<void*>(&dt_gen2_block4_factor), nullptr),
                     "gen2_block4_factor");
        }
        for (uint32_t site : tbl->gen2_solve_sites) {
            CHECK_OK(tow.hook_call(site, tbl->gen2_solve_target,
                                    reinterpret_cast<void*>(&dt_gen2_block4_solve), nullptr),
                     "gen2_block4_solve");
        }
        if (tbl->gen2_sort_buf_site != 0u) {
            CHECK_OK(tow.hook_call(tbl->gen2_sort_buf_site, tbl->gen2_sort_buf_target,
                                    reinterpret_cast<void*>(&dt_gen2_skip_sort_temp_buf), nullptr),
                     "gen2_sort_temp_buf");
        }
        if (tbl->gen2_sort_inplace_site != 0u) {
            CHECK_OK(tow.hook_call(tbl->gen2_sort_inplace_site, tbl->gen2_sort_inplace_target,
                                    reinterpret_cast<void*>(&dt_gen2_sort_node_contacts), nullptr),
                     "gen2_sort_node_contacts");
        }
        if (tbl->gen2_sort_free_site != 0u) {
            CHECK_OK(tow.hook_call(tbl->gen2_sort_free_site, tbl->gen2_sort_free_target,
                                    reinterpret_cast<void*>(&dt_gen2_sort_temp_free),
                                    &dt_ptr_dt_gen2_stock_aligned_delete),
                     "gen2_sort_temp_free");
        }

        return DT_MOD_OK;
    }

    const uint32_t d = tbl->tow_delta;
    if (pass == TowPass::Apply) {
#ifdef DT_CHAIN_FREESTANDING
        if (!dt_chain_state_ptr) {
            dt_chain_state_ptr = static_cast<dt_chain::ChainRuntimeState*>(
                VirtualAlloc(nullptr, sizeof(dt_chain::ChainRuntimeState), 0x3000u, 0x04u)
            );
            if (!dt_chain_state_ptr)
                return DT_MOD_ERR_LIMIT_REACHED;
        }
#endif
        dt_chain_state.line_tail_delta = tbl->line_tail_delta;

        dt_ptr_dt_chain_alloc = api->resolve_rva(tbl->chain_alloc);
        dt_ptr_dt_chain_free = api->resolve_rva(tbl->chain_free);
        dt_ptr_dt_stock_proxy_get_support = api->resolve_rva(tbl->proxy_get_support);
        dt_ptr_dt_stock_closest_point = api->resolve_rva(tbl->closest_point);
        dt_ptr_dt_stock_build_and_solve = api->resolve_rva(0x130DFB0u + d);
        dt_ptr_dt_stock_solve_velocity_constraint = api->resolve_rva(0x1312330u + d);
        dt_ptr_dt_stock_collide_shape_vs_hf = api->resolve_rva(0x1327B70u + d);
        dt_ptr_stock_node_sort_continue = api->resolve_rva(0x13187F1u + d);
    }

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
            CHECK_OK(tow.patch_bytes(rva, e0_exp, e0_new, sizeof(e0_exp)), "scratch_0");
        }
        for (uint32_t rva : tbl->scratch_1) {
            CHECK_OK(tow.patch_bytes(rva, tbl->e1_exp, e1_new, sizeof(e1_new)), "scratch_1");
        }
        for (uint32_t rva : tbl->scratch_2) {
            CHECK_OK(tow.patch_bytes(rva, tbl->e2_exp, e2_new, sizeof(e2_new)), "scratch_2");
        }
    }

    // 2. All 25 Gen-1 call/tail-jump solver, wrap geometry, HeightField narrowphase, contact & multi-chain pipeline hooks.
    CHECK_OK(tow.hook_call(tbl->gen1_build_base_site, 0x132C320u + d, reinterpret_cast<void*>(&dt_chain_build_base), nullptr), "build_base");
    CHECK_OK(tow.hook_call(tbl->gen1_factor_site, 0x132F740u + d, reinterpret_cast<void*>(&dt_chain_factor_active), nullptr), "factor_active");
    for (uint32_t site : tbl->gen1_solve_lin_sites) {
        CHECK_OK(tow.hook_call(site, 0x1331DA0u + d, reinterpret_cast<void*>(&dt_chain_solve_active_linear), nullptr), "solve_lin");
    }
    for (uint32_t site : tbl->gen1_residuals_sites) {
        CHECK_OK(tow.hook_call(site, 0x1333B00u + d, reinterpret_cast<void*>(&dt_chain_eval_residuals), nullptr), "residuals");
    }
    for (uint32_t site : tbl->gen1_energy_sites) {
        CHECK_OK(tow.hook_call(site, 0x1333E30u + d, reinterpret_cast<void*>(&dt_chain_eval_energy), nullptr), "energy");
    }
    CHECK_OK(tow.hook_call(tbl->gen1_active_set_site, 0x1334C60u + d, reinterpret_cast<void*>(&dt_chain_solve_active_set), nullptr), "solve_active_set");
    CHECK_OK(tow.hook_call(tbl->gen1_wrap_tangents_site, 0x1339650u + d, reinterpret_cast<void*>(&dt_chain_solve_wrap_tangents), nullptr), "wrap_tangents");
    CHECK_OK(tow.hook_call(tbl->gen1_wrap_height_site, 0x1339550u + d, reinterpret_cast<void*>(&dt_chain_eval_wrap_plane_height), nullptr), "wrap_height");
    for (uint32_t site : tbl->gen1_wrap_dir_sites) {
        CHECK_OK(tow.hook_call(site, 0x1338F00u + d, reinterpret_cast<void*>(&dt_chain_pick_initial_wrap_dir), nullptr), "wrap_dir");
    }
    CHECK_OK(tow.hook_call(tbl->gen1_contact0_site, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_contact0_hook), &dt_ptr_dt_stock_closest_point), "contact_0");
    CHECK_OK(tow.hook_call(tbl->gen1_contact1_site, tbl->closest_point, reinterpret_cast<void*>(&dt_chain_closest_point_to_contact), nullptr), "contact_1");
    for (uint32_t site : tbl->gen1_gate_sites) {
        CHECK_OK(tow.hook_call(site, 0x130DFB0u + d, reinterpret_cast<void*>(&dt_chain_build_and_solve_gate), &dt_ptr_dt_stock_build_and_solve), "gate");
    }
    CHECK_OK(tow.hook_call(tbl->solve_vel_site, 0x1312330u + d, reinterpret_cast<void*>(&dt_chain_solve_velocity_constraint), &dt_ptr_dt_stock_solve_velocity_constraint), "solve_vel_constraint");
    for (uint32_t site : tbl->gen1_hf_collide_sites) {
        CHECK_OK(tow.hook_call(site, 0x1327B70u + d, reinterpret_cast<void*>(&dt_chain_collide_shape_vs_hf), &dt_ptr_dt_stock_collide_shape_vs_hf), "hf_collide");
    }
    CHECK_OK(tow.hook_call(tbl->gen1_hf_edge_site, 0x132A8E0u + d, reinterpret_cast<void*>(&dt_chain_has_active_hf_edge), nullptr), "hf_has_active_edge");

    // 3. Inline zero-alloc NodeContact stable sort hook.
    {
        const uint8_t sort_exp[10] = {0x48, 0xb8, 0xef, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
        for (uint32_t rva : tbl->gen1_node_sort_site) {
            CHECK_OK(tow.hook_jump(rva, sort_exp, sizeof(sort_exp), reinterpret_cast<void*>(&dt_chain_node_sort_hook), nullptr), "node_sort");
        }
    }

#undef CHECK_OK

    return DT_MOD_OK;
}

} // namespace

namespace dt_core_opt {

uint32_t init_tow_chain_opt(
    const DtHostApi* api, const CpuFeatures& cpu, GameBuild build, bool disabled
) {
    if (!api || !api->resolve_rva || !api->patch_bytes || !api->hook_call || !api->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;
    if (disabled) {
        log_tow(*api, DT_LOG_INFO, "Tow disabled via DT_TOW_OPT=off.");
        return DT_MOD_OK;
    }
    if (!cpu.has_avx2 || !cpu.has_fma) {
        log_tow(*api, DT_LOG_WARN, "CPU lacks AVX2+FMA support. Tow hooks skipped.");
        return DT_MOD_OK;
    }

    const TowBuildTable* tbl = nullptr;
    switch (build) {
        case GameBuild::Build27140130: tbl = &kBuild27140130; break;
        case GameBuild::Build27184849: tbl = &kBuild27184849; break;
        case GameBuild::Build27267753: tbl = &kBuild27267753; break;
        case GameBuild::Build27314317: tbl = &kBuild27314317; break;
        case GameBuild::Build27366926: tbl = &kBuild27366926; break;
        case GameBuild::Build27700264: tbl = &kBuild27700264; break;
        case GameBuild::Build27634278: tbl = &kBuild27634278; break;
        case GameBuild::Build27601761: tbl = &kBuild27601761; break;
        case GameBuild::Build27535554: tbl = &kBuild27535554; break;
        case GameBuild::Build27489676: tbl = &kBuild27489676; break;
        case GameBuild::Build27427751: tbl = &kBuild27427751; break;
        case GameBuild::Build27397682: tbl = &kBuild27397682; break;
        case GameBuild::Build27290801: tbl = &kBuild27290801; break;
    }
    if (!tbl) {
        log_tow(*api, DT_LOG_WARN, "Tow profile unavailable. Tow hooks skipped.");
        return DT_MOD_OK;
    }
    if (configure_tow_hooks(api, tbl, TowPass::ReadOnly) != DT_MOD_OK)
        return DT_MOD_OK;

    // The host rolls back the entire mod transaction if a mutation fails.
    const uint32_t rc = configure_tow_hooks(api, tbl, TowPass::Apply);
    if (rc == DT_MOD_OK)
        log_tow(*api, DT_LOG_INFO, tbl->is_gen2 ? "Tow Gen-2 AVX2+FMA hooks active." : "Tow Gen-1 AVX2+FMA hooks active.");
    return rc;
}

} // namespace dt_core_opt
