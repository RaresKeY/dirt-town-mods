#include "../src/tow_chain_opt.cpp"
#include "../../../host/host_core.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

// Compile the real initializer without interposing its freestanding CRT or Win32
// imports on the native test executable.
#pragma push_macro("__declspec")
#pragma push_macro("__stdcall")
#undef __declspec
#undef __stdcall
#define __declspec(attribute)
#define __stdcall
#define _fltused test_core_fltused
#define memcpy test_core_memcpy
#define memset test_core_memset
#define memmove test_core_memmove
#define DisableThreadLibraryCalls test_core_disable_thread_notifications
#define GetEnvironmentVariableA test_core_get_environment
#define DllMain test_core_dll_main
#include "../src/plugin_main.cpp"
#undef DllMain
#undef GetEnvironmentVariableA
#undef DisableThreadLibraryCalls
#undef memmove
#undef memset
#undef memcpy
#undef _fltused
#pragma pop_macro("__stdcall")
#pragma pop_macro("__declspec")

extern "C" {
void dt_chain_build_base() {}
void dt_chain_factor_active() {}
void dt_chain_solve_active_linear() {}
void dt_chain_eval_residuals() {}
void dt_chain_eval_energy() {}
void dt_chain_solve_active_set() {}
void dt_chain_solve_wrap_tangents() {}
void dt_chain_eval_wrap_plane_height() {}
void dt_chain_pick_initial_wrap_dir() {}
void dt_chain_closest_point_to_contact() {}
void dt_chain_closest_point_contact0_hook() {}
void dt_chain_build_and_solve_gate() {}
void dt_chain_solve_velocity_constraint() {}
void dt_chain_collide_shape_vs_hf() {}
void dt_chain_has_active_hf_edge() {}
void dt_chain_node_sort_hook() {}
void dt_gen2_block4_factor() {}
void dt_gen2_block4_solve() {}
void dt_gen2_skip_sort_temp_buf() {}
void dt_gen2_sort_node_contacts() {}
void dt_gen2_sort_temp_free() {}
}

namespace {

using dt_core_opt::CpuFeatures;
using dt_core_opt::GameBuild;
using dt_core_opt::init_tow_chain_opt;

constexpr CpuFeatures kAvx2Fma{true, true, false};
constexpr uint32_t kImageSize = 0x2300000u;
constexpr uint32_t kGrainGpuWrite = 1;
constexpr uint32_t kCpuSimulationWrite = 2;
constexpr uint32_t kShaderPsoWrite = 3;
constexpr uint8_t kStockMarker = 0;
constexpr uint8_t kCoreMarker = 0x5au;
bool core_off = false;
bool tow_off = false;

void** const kFallbacks[] = {
    &dt_ptr_dt_chain_alloc,
    &dt_ptr_dt_chain_free,
    &dt_ptr_dt_stock_proxy_get_support,
    &dt_ptr_dt_stock_closest_point,
    &dt_ptr_dt_stock_build_and_solve,
    &dt_ptr_dt_stock_solve_velocity_constraint,
    &dt_ptr_dt_stock_collide_shape_vs_hf,
    &dt_ptr_stock_node_sort_continue,
    &dt_ptr_dt_gen2_stock_aligned_delete,
};

struct Site {
    uint32_t rva;
    std::vector<uint8_t> stock;
    std::vector<uint8_t> patch;
    bool direct_branch;
};

// Capture the real install walk to create a synthetic stock image. The offline
// verifier separately checks these operations against the actual executables.
struct MockHost {
    static inline MockHost* current = nullptr;
    std::vector<uint8_t> image = std::vector<uint8_t>(kImageSize);
    std::vector<Site> sites;
    std::vector<uint32_t> resolved;
    std::vector<uint32_t> core_writes;
    std::string last_log;
    const TowBuildTable& profile;
    size_t write_count = 0;
    size_t fail_at_write = 0;
    uint32_t write_error = DT_MOD_ERR_LIMIT_REACHED;
    uint32_t missing_rva = 0u;
    dt_host::HookTransaction* transaction = nullptr;
    bool seeding = true;

    explicit MockHost(const TowBuildTable& table) : profile(table) {
        current = this;
    }

    DtHostApi api() const {
        DtHostApi result{};
        result.api_version = DT_HOST_API_VERSION;
        result.struct_size = sizeof(result);
        result.exe_base = reinterpret_cast<uintptr_t>(image.data());
        result.exe_image_size = kImageSize;
        result.resolve_rva = &resolve;
        result.patch_bytes = &patch_bytes;
        result.hook_call = &hook_call;
        result.hook_jump = &hook_jump;
        result.log = [](uint32_t, const char*, const char* text) { current->last_log = text; };
        return result;
    }

    void reset() {
        resolved.clear();
        core_writes.clear();
        last_log.clear();
        write_count = 0;
        fail_at_write = 0;
        write_error = DT_MOD_ERR_LIMIT_REACHED;
        missing_rva = 0u;
        for (void** ptr : kFallbacks)
            *ptr = nullptr;
        dt_chain_state.line_tail_delta = 0u;
    }

    static void* resolve(uint32_t rva) {
        assert(rva < kImageSize);
        current->resolved.push_back(rva);
        return current->missing_rva == rva ? nullptr : current->image.data() + rva;
    }

    uint32_t mutate(Site site) {
        if (seeding) {
            std::copy(site.stock.begin(), site.stock.end(), image.begin() + site.rva);
            sites.push_back(std::move(site));
            return DT_MOD_OK;
        }
        if (write_count == 0) {
            for (const Site& expected : sites) {
                assert(std::find(resolved.begin(), resolved.end(), expected.rva) != resolved.end());
            }
        }
        if (++write_count == fail_at_write)
            return write_error;
        if (transaction)
            write_byte(site.rva, image[site.rva] ^ 0xffu);
        return DT_MOD_OK;
    }

    void write_byte(uint32_t rva, uint8_t value) {
        transaction->record_write(&image[rva], &image[rva], 1);
        assert(!transaction->overflowed);
        image[rva] = value;
    }

    static uint32_t patch_bytes(uint32_t rva, const uint8_t* stock, const uint8_t* patch, size_t size) {
        if (rva >= kGrainGpuWrite && rva <= kShaderPsoWrite) {
            assert(current->transaction && size == 1 && current->image[rva] == *stock);
            current->core_writes.push_back(rva);
            current->write_byte(rva, *patch);
            return DT_MOD_OK;
        }
        return current->mutate({rva, {stock, stock + size}, {patch, patch + size}, false});
    }

    static uint32_t hook_call(uint32_t rva, uint32_t target, void*, void** original) {
        const auto& p = current->profile;
        const uint8_t opcode = (rva == p.gen1_solve_lin_sites[2] || rva == p.solve_vel_site) ? 0xe9u : 0xe8u;
        const uint32_t rel = target - (rva + 5u);
        const uint32_t rc = current->mutate({
            rva,
            {opcode, static_cast<uint8_t>(rel), static_cast<uint8_t>(rel >> 8u),
             static_cast<uint8_t>(rel >> 16u), static_cast<uint8_t>(rel >> 24u)},
            {},
            true,
        });
        if (original && rc == DT_MOD_OK)
            *original = current->image.data() + target;
        return rc;
    }

    static uint32_t hook_jump(uint32_t rva, const uint8_t* stock, size_t size, void*, void**) {
        return current->mutate({rva, {stock, stock + size}, {}, false});
    }
};

struct StartupResult {
    uint32_t status;
    size_t transaction_writes;
    bool multiplayer_eligible;
};

StartupResult run_startup(MockHost& host, const DtHostApi& api) {
    dt_host::HookTransaction transaction{};
    transaction.begin(0, 0, 0, 0, 0, 0, false, nullptr);
    host.transaction = &transaction;
    const uint32_t status = dt_mod_init(&api);
    host.transaction = nullptr;
    const size_t transaction_writes = transaction.write_count;
    if (status != DT_MOD_OK) {
        for (size_t i = transaction.write_count; i > 0; --i) {
            const auto& write = transaction.writes[i - 1];
            std::memcpy(write.dst, write.orig_bytes, write.len);
        }
    }
    transaction.commit();

    dt_host::DiscoveredPlugin plugins[2]{};
    dt_host::cstr_copy(plugins[0].id, sizeof(plugins[0].id), "core-optimizations");
    dt_host::cstr_copy(plugins[1].id, sizeof(plugins[1].id), "multiplayer-optimizations");
    dt_host::cstr_copy(plugins[1].requires_list, sizeof(plugins[1].requires_list), "[\"core-optimizations\"]");
    plugins[0].enabled = plugins[1].enabled = true;
    const uint8_t runtime_active[] = {static_cast<uint8_t>(status == DT_MOD_OK), 0};
    char detail[64]{};
    const bool multiplayer_eligible = dt_host::requires_satisfied_against(
        plugins[1], plugins, std::size(plugins), runtime_active, detail, sizeof(detail));
    if (!multiplayer_eligible)
        assert(std::strcmp(detail, "core-optimizations") == 0);
    return {status, transaction_writes, multiplayer_eligible};
}

void test_exported_startup(MockHost& host, const DtHostApi& api) {
    const std::vector<uint32_t> stages{kGrainGpuWrite, kCpuSimulationWrite, kShaderPsoWrite};
    const auto expect_core_writes = [&](const StartupResult& result) {
        assert(result.status == DT_MOD_OK && result.multiplayer_eligible);
        assert(result.transaction_writes == stages.size() && host.core_writes == stages);
        assert(host.write_count == 0);
        for (uint32_t rva : stages) {
            assert(host.image[rva] == kCoreMarker);
            host.image[rva] = kStockMarker;
        }
    };

    core_off = true;
    const StartupResult global_skip = run_startup(host, api);
    assert(global_skip.status == DT_MOD_OK && global_skip.multiplayer_eligible);
    assert(global_skip.transaction_writes == 0 && host.core_writes.empty() && host.resolved.empty());
    core_off = false;

    tow_off = true;
    expect_core_writes(run_startup(host, api));
    assert(host.resolved.empty());
    tow_off = false;
    host.reset();

    const CpuFeatures cpu = dt_core_opt::detect_cpu_features();
    if (!cpu.has_avx2 || !cpu.has_fma) {
        expect_core_writes(run_startup(host, api));
        assert(host.resolved.empty());
        host.reset();
        std::printf("Build %u: mutation scenarios require AVX2+FMA.\n", host.profile.build_id);
        return;
    }

    const uint32_t last_site = host.sites.back().rva;
    host.image[last_site] ^= 1u;
    expect_core_writes(run_startup(host, api));
    assert(host.resolved.size() == host.sites.size());
    host.image[last_site] ^= 1u;

    host.reset();
    const auto stock_image = host.image;
    host.fail_at_write = 3;
    host.write_error = DT_MOD_ERR_CONFLICT;
    const StartupResult failed = run_startup(host, api);
    assert(failed.status == DT_MOD_ERR_CONFLICT && !failed.multiplayer_eligible);
    assert(host.core_writes == stages && host.write_count == host.fail_at_write);
    assert(failed.transaction_writes == stages.size() + host.fail_at_write - 1);
    assert(host.image == stock_image);
    host.reset();
    std::printf("Build %u passed Core startup, rollback and Multiplayer dependency tests.\n", host.profile.build_id);
}

void expect_tow_skip(const MockHost& host) {
    assert(host.write_count == 0);
    for (void** ptr : kFallbacks)
        assert(*ptr == nullptr);
    assert(dt_chain_state.line_tail_delta == 0);
}

struct ExpectedGround {
    size_t width;
    size_t base_cells;
    size_t edit_count;
    size_t sheet_ids;
    size_t gpu_flags;
    size_t cpu_generation;
};

constexpr ExpectedGround kOriginal{0x09C, 0x0E8, 0x148, 0x1F8, 0x790, 0x818};
constexpr ExpectedGround kExpanded{0x0B4, 0x100, 0x160, 0x210, 0x7A8, 0x830};
constexpr ExpectedGround kStaging3{0x09C, 0x0F0, 0x150, 0x238, 0x7D0, 0x858};

void test_profile(GameBuild build, const TowBuildTable& profile, const char* exe_sha, size_t site_count,
                  ExpectedGround expected) {
    MockHost host(profile);
    DtHostApi api = host.api();
    assert(configure_tow_hooks(&api, &profile, TowPass::Apply) == DT_MOD_OK);
    assert(host.sites.size() == site_count);
    host.seeding = false;
    api.exe_sha256 = exe_sha;
    host.reset();
    test_exported_startup(host, api);
    assert(dt_core_opt::g_core_ctx.build == build);
    if (build == GameBuild::Build27535554) {
        assert(dt_core_opt::g_core_ctx.vec_size_abi);
        assert(dt_gen2_vec_size_abi == 1u);
        assert(dt_core_opt::g_core_ctx.ground.flag_base == 0x7D8u);
    }
    uint8_t ground[0x990]{};
    assert(dt_core_opt::ground_dimensions(ground) + 0x09C == ground + expected.width);
    assert(dt_core_opt::ground_cells(ground) + 0x0E8 == ground + expected.base_cells);
    assert(dt_core_opt::ground_cells(ground) + 0x148 == ground + expected.edit_count);
    assert(dt_core_opt::ground_blocks(ground) + 0x1F8 == ground + expected.sheet_ids);
    assert(dt_core_opt::ground_blocks(ground) + 0x790 == ground + expected.gpu_flags);
    assert(dt_core_opt::ground_blocks(ground) + 0x818 == ground + expected.cpu_generation);

    DtHostApi unknown = api;
    std::string different_sha(exe_sha);
    different_sha.back() = different_sha.back() == '0' ? '1' : '0';
    unknown.exe_sha256 = different_sha.c_str();
    host.reset();
    const auto unsupported = run_startup(host, unknown);
    assert(unsupported.status == DT_MOD_ERR_UNSUPPORTED_BUILD && !unsupported.multiplayer_eligible);
    assert(unsupported.transaction_writes == 0 && host.resolved.empty());

    for (const CpuFeatures cpu : {CpuFeatures{}, CpuFeatures{true, false, false}}) {
        host.reset();
        assert(init_tow_chain_opt(&api, cpu, build, false) == DT_MOD_OK);
        expect_tow_skip(host);
        assert(host.resolved.empty());
    }
    host.reset();
    assert(init_tow_chain_opt(&api, kAvx2Fma, build, true) == DT_MOD_OK);
    expect_tow_skip(host);
    assert(host.resolved.empty());

    for (const Site& site : host.sites) {
        for (size_t i = 0; i < (site.direct_branch ? 2u : 1u); ++i) {
            host.reset();
            host.image[site.rva + i] ^= 1u;
            assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_OK);
            expect_tow_skip(host);
            assert(host.last_log.starts_with("Tow preflight mismatch at "));
            host.image[site.rva + i] ^= 1u;
        }
    }

    host.reset();
    host.missing_rva = host.sites.back().rva;
    assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_OK);
    expect_tow_skip(host);
    assert(host.resolved.size() == site_count);

    host.reset();
    const Site& first = host.sites.front();
    api.exe_image_size = first.rva + static_cast<uint32_t>(first.stock.size()) - 1u;
    assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_OK);
    expect_tow_skip(host);
    assert(host.resolved.empty());
    api.exe_image_size = kImageSize;

    host.reset();
    host.fail_at_write = site_count / 2u;
    assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_ERR_LIMIT_REACHED);
    assert(host.write_count == host.fail_at_write);
    assert(host.last_log.starts_with("Tow hook failed at "));

    host.reset();
    assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_OK);
    assert(host.write_count == site_count);

    if (!profile.is_gen2) {
        for (const Site& site : host.sites)
            std::copy(site.patch.begin(), site.patch.end(), host.image.begin() + site.rva);
        host.reset();
        assert(init_tow_chain_opt(&api, kAvx2Fma, build, false) == DT_MOD_OK);
        assert(host.write_count == site_count);
    }
    std::printf("Build %u passed the tow preflight and installation tests (%zu sites).\n", profile.build_id, site_count);
}

} // namespace

extern "C" int32_t test_core_disable_thread_notifications(void*) {
    return 1;
}

extern "C" uint32_t test_core_get_environment(const char* name, char* value, uint32_t capacity) {
    const bool disabled = (std::strcmp(name, "DT_CORE_OPT") == 0 && core_off)
        || (std::strcmp(name, "DT_TOW_OPT") == 0 && tow_off);
    if (!disabled)
        return 0;
    assert(capacity >= 4);
    std::memcpy(value, "off", 4);
    return 3;
}

namespace dt_core_opt {

uint32_t init_grain_gpu_opt(const DtHostApi* api, const CpuFeatures&) {
    return api->patch_bytes(kGrainGpuWrite, &kStockMarker, &kCoreMarker, 1);
}

uint32_t init_cpu_sim_opt(const DtHostApi* api, const CpuFeatures&) {
    return api->patch_bytes(kCpuSimulationWrite, &kStockMarker, &kCoreMarker, 1);
}

uint32_t init_shader_compile_opt(const DtHostApi* api) {
    return api->patch_bytes(kShaderPsoWrite, &kStockMarker, &kCoreMarker, 1);
}

} // namespace dt_core_opt

int main() {
    using namespace dt_core_opt;
    test_profile(GameBuild::Build27140130, kBuild27140130, kBuild27140130Sha, 29, kOriginal);
    test_profile(GameBuild::Build27184849, kBuild27184849, kBuild27184849Sha, 29, kOriginal);
    test_profile(GameBuild::Build27267753, kBuild27267753, kBuild27267753Sha, 6, kOriginal);
    test_profile(GameBuild::Build27290801, kBuild27290801, kBuild27290801Sha, 6, kOriginal);
    test_profile(GameBuild::Build27314317, kBuild27314317, kBuild27314317Sha, 6, kExpanded);
    test_profile(GameBuild::Build27366926, kBuild27366926, kBuild27366926Sha, 6, kExpanded);
    test_profile(GameBuild::Build27397682, kBuild27397682, kBuild27397682Sha, 6, kStaging3);
    test_profile(GameBuild::Build27427751, kBuild27427751, kBuild27427751Sha, 6, kStaging3);
    test_profile(GameBuild::Build27489676, kBuild27489676, kBuild27489676Sha, 6, kStaging3);
    test_profile(GameBuild::Build27535554, kBuild27535554, kBuild27535554Sha, 5, kStaging3);
    test_profile(GameBuild::Build27601761, kBuild27601761, kBuild27601761Sha, 5, kStaging3);
}
