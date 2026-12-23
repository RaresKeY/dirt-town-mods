// Host ASan+UBSan deterministic unit tests for mods/fsr/ controls, sharpness, mip-bias, FXAA skip, and custom MV queue.
#include "fsr-fxaa-skip.h"
#include "fsr-mip-bias.h"
#include "fsr-sharpness.h"
#include "temporal-mv-queue.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

static void test_fsr_rcas_sharpness() {
    assert(dt_fsr::is_valid_sharpness_mode(0u));
    assert(dt_fsr::is_valid_sharpness_mode(1u));
    assert(dt_fsr::is_valid_sharpness_mode(2u));
    assert(dt_fsr::is_valid_sharpness_mode(3u));
    assert(!dt_fsr::is_valid_sharpness_mode(4u));

    assert(!dt_fsr::fsr_sharpness_enabled(dt_fsr::kSharpnessOff));
    assert(dt_fsr::fsr_sharpness_enabled(dt_fsr::kSharpnessLow));
    assert(dt_fsr::fsr_sharpness_enabled(dt_fsr::kSharpnessMedium));
    assert(dt_fsr::fsr_sharpness_enabled(dt_fsr::kSharpnessHigh));

    assert(dt_fsr::fsr_sharpness_value(dt_fsr::kSharpnessOff) == 0.0f);
    assert(std::fabs(dt_fsr::fsr_sharpness_value(dt_fsr::kSharpnessLow) - 0.25f) < 1e-6f);
    assert(std::fabs(dt_fsr::fsr_sharpness_value(dt_fsr::kSharpnessMedium) - 0.50f) < 1e-6f);
    assert(std::fabs(dt_fsr::fsr_sharpness_value(dt_fsr::kSharpnessHigh) - 0.80f) < 1e-6f);

    uint8_t mode = 99u;
    assert(dt_fsr::parse_sharpness_env_token("off", 3u, mode) && mode == dt_fsr::kSharpnessOff);
    assert(dt_fsr::parse_sharpness_env_token("0", 1u, mode) && mode == dt_fsr::kSharpnessOff);
    assert(dt_fsr::parse_sharpness_env_token("LOW", 3u, mode) && mode == dt_fsr::kSharpnessLow);
    assert(dt_fsr::parse_sharpness_env_token("0.25", 4u, mode) && mode == dt_fsr::kSharpnessLow);
    assert(dt_fsr::parse_sharpness_env_token("med", 3u, mode) && mode == dt_fsr::kSharpnessMedium);
    assert(dt_fsr::parse_sharpness_env_token("Medium", 6u, mode) && mode == dt_fsr::kSharpnessMedium);
    assert(dt_fsr::parse_sharpness_env_token("HIGH", 4u, mode) && mode == dt_fsr::kSharpnessHigh);
    assert(dt_fsr::parse_sharpness_env_token("0.80", 4u, mode) && mode == dt_fsr::kSharpnessHigh);
    assert(!dt_fsr::parse_sharpness_env_token("extreme", 7u, mode));

    assert(std::strstr(dt_fsr::sharpness_mode_preview(dt_fsr::kSharpnessMedium, true), "[Env Locked]") != nullptr);
    assert(std::strstr(dt_fsr::sharpness_mode_preview(dt_fsr::kSharpnessMedium, false), "[Env Locked]") == nullptr);
}

static void test_fsr_mip_bias_and_fxaa_skip() {
    // Native AA (100%) produces 0.0 bias; 50% Performance produces -0.5 (Balanced) / -1.0 (Full).
    assert(dt_fsr::compute_fsr_mip_lod_bias_for_mode(1920u, 1920u, true, dt_fsr::kMipBiasBalanced) == 0.0f);
    assert(std::fabs(dt_fsr::compute_fsr_mip_lod_bias_for_mode(960u, 1920u, true, dt_fsr::kMipBiasBalanced) + 0.5f) < 1e-5f);
    assert(std::fabs(dt_fsr::compute_fsr_mip_lod_bias_for_mode(960u, 1920u, true, dt_fsr::kMipBiasFull) + 1.0f) < 1e-5f);
    assert(dt_fsr::compute_fsr_mip_lod_bias_for_mode(960u, 1920u, true, dt_fsr::kMipBiasOff) == 0.0f);

    uint8_t m = 99u;
    assert(dt_fsr::parse_mip_bias_env_token("balanced", 8u, m) && m == dt_fsr::kMipBiasBalanced);
    assert(dt_fsr::parse_mip_bias_env_token("full", 4u, m) && m == dt_fsr::kMipBiasFull);
    assert(dt_fsr::parse_mip_bias_env_token("off", 3u, m) && m == dt_fsr::kMipBiasOff);
    assert(std::strstr(dt_fsr::mip_bias_mode_preview(dt_fsr::kMipBiasFull, true), "[Env Locked]") != nullptr);

    const dt_fsr::FxaaSkipInputs steady{
        true, true, true, 3u, dt_fsr::kFsrProviderId, true, true, true, true, true,
    };
    assert(dt_fsr::should_skip_fxaa_pass(steady));
    dt_fsr::FxaaSkipInputs wrong_provider = steady;
    wrong_provider.active_provider = 1u;
    assert(!dt_fsr::should_skip_fxaa_pass(wrong_provider));
}

static void test_fsr_custom_mv_queue() {
    static dt_mv::CustomRigidQueue q{};
    q.reset();
    void* vb = reinterpret_cast<void*>(0x11000u);
    void* ib = reinterpret_cast<void*>(0x22000u);
    float mvp0[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float mvp1[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0.5f,0,0,1};
    float zero_basis[12]{};
    double anc0[3] = {10.0, 1.0, 20.0};
    double anc1[3] = {10.2, 1.0, 20.0};
    float cam0[3] = {10.0f, 1.0f, 20.0f};
    float cam1[3] = {10.2f, 1.0f, 20.0f};
    float jit[2] = {0.0f, 0.0f};

    assert(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 600u, 0u, 0, 7u, 3u, mvp0, zero_basis, anc0));
    q.commit_pending(2u, vb, ib, 1920u, 1080u, jit, cam0);
    assert(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 600u, 0u, 0, 7u, 3u, mvp1, zero_basis, anc1));
    q.commit_pending(4u, vb, ib, 1920u, 1080u, jit, cam1);
    const auto* prior = dt_mv::CustomRigidQueue::find_match(q.previous_frame(), q.current_frame().draws[0].key, 0u);
    assert(prior != nullptr);
    assert(dt_mv::should_replay_custom_draw(q.current_frame().draws[0], *prior, cam1, cam0));
}

static void test_world_vec_abi_decoding() {
    constexpr size_t kDrawStride = 0x120u;
    constexpr size_t kAvatarStride = 32u;
    alignas(16) uint8_t draw_buf[kDrawStride * 4]{};
    alignas(16) uint8_t avatar_buf[kAvatarStride * 2]{};
    const auto draw_base = reinterpret_cast<uintptr_t>(draw_buf);
    const auto avatar_base = reinterpret_cast<uintptr_t>(avatar_buf);

    auto decode_count = [](uintptr_t first, uintptr_t second, size_t elem_size, bool size_abi) -> size_t {
        if (!first)
            return 0u;
        if (size_abi)
            return static_cast<size_t>(second);
        return second >= first ? static_cast<size_t>((second - first) / elem_size) : 0u;
    };

    assert(decode_count(draw_base, draw_base + 4u * kDrawStride, kDrawStride, false) == 4u);
    assert(decode_count(avatar_base, avatar_base + 2u * kAvatarStride, kAvatarStride, false) == 2u);
    assert(decode_count(draw_base, 4u, kDrawStride, true) == 4u);
    assert(decode_count(avatar_base, 2u, kAvatarStride, true) == 2u);
    assert(decode_count(0u, 3u, kDrawStride, true) == 0u);
}

int main() {
    test_fsr_rcas_sharpness();
    test_fsr_mip_bias_and_fxaa_skip();
    test_fsr_custom_mv_queue();
    test_world_vec_abi_decoding();
    std::printf("ALL FSR CONTROLS & CUSTOM MV TESTS PASSED!\n");
    return 0;
}
