#include "../src/tow_chain_opt.cpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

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
constexpr uint32_t kImageSize = 0x1c00000u;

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
    std::string last_log;
    const TowBuildTable& profile;
    size_t write_count = 0;
    size_t fail_at_write = 0;
    uint32_t missing_rva = 0u;
    bool seeding = true;

    explicit MockHost(const TowBuildTable& table) : profile(table) {
        current = this;
    }

    DtHostApi api() const {
        DtHostApi result{};
        result.api_version = DT_HOST_API_VERSION;
        result.struct_size = sizeof(result);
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
        last_log.clear();
        write_count = 0;
        fail_at_write = 0;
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
        return ++write_count == fail_at_write ? DT_MOD_ERR_LIMIT_REACHED : DT_MOD_OK;
    }

    static uint32_t patch_bytes(uint32_t rva, const uint8_t* stock, const uint8_t* patch, size_t size) {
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

void expect_tow_skip(const MockHost& host) {
    assert(host.write_count == 0);
    for (void** ptr : kFallbacks)
        assert(*ptr == nullptr);
    assert(dt_chain_state.line_tail_delta == 0);
}

void test_profile(GameBuild build, const TowBuildTable& profile, size_t site_count) {
    MockHost host(profile);
    DtHostApi api = host.api();
    assert(configure_tow_hooks(&api, &profile, TowPass::Apply) == DT_MOD_OK);
    assert(host.sites.size() == site_count);
    host.seeding = false;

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

int main() {
    test_profile(GameBuild::Build27140130, kBuild27140130, 29);
    test_profile(GameBuild::Build27184849, kBuild27184849, 29);
    test_profile(GameBuild::Build27267753, kBuild27267753, 6);
    test_profile(GameBuild::Build27290801, kBuild27290801, 6);
}
