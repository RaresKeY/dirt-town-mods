// Host-side ASan+UBSan deterministic tests for DLSS preset selection,
// NVIDIA GPU architecture classification, recommendation policy, and live-switch hysteresis.
#include "dlss-preset-policy.h"

#include <cassert>
#include <cstdio>
#include <cstring>

static void test_gpu_classification_and_recommendations() {
    // Turing (RTX 20 series) -> Preset K (11)
    assert(classify_nvidia_device_id(0x1E07u) == dlss_gpu_turing); // RTX 2080 Ti
    assert(classify_nvidia_device_id(0x1F08u) == dlss_gpu_turing); // RTX 2060
    assert(recommended_ngx_preset_for_arch(dlss_gpu_turing) == 11u);
    assert(dlss_arch_prefers_k(dlss_gpu_turing) && !dlss_arch_prefers_m(dlss_gpu_turing));

    // Ampere (RTX 30 series) -> Preset K (11)
    assert(classify_nvidia_device_id(0x2204u) == dlss_gpu_ampere); // RTX 3090
    assert(classify_nvidia_device_id(0x2503u) == dlss_gpu_ampere); // RTX 3060
    assert(recommended_ngx_preset_for_arch(dlss_gpu_ampere) == 11u);
    assert(dlss_arch_prefers_k(dlss_gpu_ampere) && !dlss_arch_prefers_m(dlss_gpu_ampere));

    // Ada Lovelace (RTX 40 series) -> Preset M (13)
    assert(classify_nvidia_device_id(0x2684u) == dlss_gpu_ada);    // RTX 4090
    assert(classify_nvidia_device_id(0x2786u) == dlss_gpu_ada);    // RTX 4070
    assert(recommended_ngx_preset_for_arch(dlss_gpu_ada) == 13u);
    assert(dlss_arch_prefers_m(dlss_gpu_ada) && !dlss_arch_prefers_k(dlss_gpu_ada));

    // Blackwell (RTX 50 series) -> Preset M (13)
    assert(classify_nvidia_device_id(0x2B85u) == dlss_gpu_blackwell); // RTX 5090
    assert(classify_nvidia_device_id(0x2C02u) == dlss_gpu_blackwell); // RTX 5080
    assert(recommended_ngx_preset_for_arch(dlss_gpu_blackwell) == 13u);
    assert(dlss_arch_prefers_m(dlss_gpu_blackwell) && !dlss_arch_prefers_k(dlss_gpu_blackwell));

    // Legacy/unknown -> unknown arch, safe default 13 (with driver fallback cascade)
    assert(classify_nvidia_device_id(0x0000u) == dlss_gpu_unknown);
    assert(classify_nvidia_device_id(0x1B06u) == dlss_gpu_unknown); // GTX 1080 Ti
    assert(recommended_ngx_preset_for_arch(dlss_gpu_unknown) == 13u);
}

static void test_precedence_and_valid_choices() {
    // Valid choice validation rejects corrupt TOML integers.
    assert(is_valid_dlss_preset_choice(dlss_choice_auto));
    assert(is_valid_dlss_preset_choice(dlss_choice_default));
    assert(is_valid_dlss_preset_choice(dlss_choice_e));
    assert(is_valid_dlss_preset_choice(dlss_choice_f));
    assert(is_valid_dlss_preset_choice(dlss_choice_j));
    assert(is_valid_dlss_preset_choice(dlss_choice_k));
    assert(is_valid_dlss_preset_choice(dlss_choice_l));
    assert(is_valid_dlss_preset_choice(dlss_choice_m));
    for (uint32_t bad = 2u; bad <= 4u; ++bad)
        assert(!is_valid_dlss_preset_choice(bad));
    for (uint32_t bad = 7u; bad <= 9u; ++bad)
        assert(!is_valid_dlss_preset_choice(bad));
    assert(!is_valid_dlss_preset_choice(14u));
    assert(!is_valid_dlss_preset_choice(99u));

    // Auto resolves to K on Turing/Ampere and M on Ada/Blackwell.
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_auto, dlss_gpu_turing) == 11u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_auto, dlss_gpu_ampere) == 11u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_auto, dlss_gpu_ada) == 13u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_auto, dlss_gpu_blackwell) == 13u);

    // Explicit user UI choice overrides Auto recommendation.
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_e, dlss_gpu_turing) == 5u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_e, dlss_gpu_ada) == 5u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_f, dlss_gpu_ampere) == 6u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_f, dlss_gpu_blackwell) == 6u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_m, dlss_gpu_turing) == 13u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_k, dlss_gpu_ada) == 11u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_l, dlss_gpu_blackwell) == 12u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_j, dlss_gpu_ampere) == 10u);
    assert(resolve_dlss_ngx_preset(false, 0u, dlss_choice_default, dlss_gpu_turing) == 0u);

    // DT_DLSS_PRESET environment override always wins over user UI choice and Auto.
    assert(resolve_dlss_ngx_preset(true, 5u, dlss_choice_k, dlss_gpu_turing) == 5u);
    assert(resolve_dlss_ngx_preset(true, 6u, dlss_choice_auto, dlss_gpu_ada) == 6u);
    assert(resolve_dlss_ngx_preset(true, 10u, dlss_choice_m, dlss_gpu_blackwell) == 10u);
    assert(resolve_dlss_ngx_preset(true, 0u, dlss_choice_e, dlss_gpu_turing) == 0u);
    assert(resolve_dlss_ngx_preset(true, 13u, dlss_choice_auto, dlss_gpu_turing) == 13u);

    // Short letter labels for logging and UI.
    assert(std::strcmp(dlss_preset_short_letter(5u), "E") == 0);
    assert(std::strcmp(dlss_preset_short_letter(6u), "F") == 0);
    assert(std::strcmp(dlss_preset_short_letter(10u), "J") == 0);
    assert(std::strcmp(dlss_preset_short_letter(11u), "K") == 0);
    assert(std::strcmp(dlss_preset_short_letter(12u), "L") == 0);
    assert(std::strcmp(dlss_preset_short_letter(13u), "M") == 0);
    assert(std::strcmp(dlss_preset_short_letter(0u), "Default") == 0);
}

static void test_live_recreate_hysteresis_and_tokens() {
    // No active feature -> create path handles it without marking dirty.
    assert(!should_recreate_ngx_for_preset(false, 11u, 13u));
    // Requested preset unchanged -> no churn (even if driver fell back internally).
    assert(!should_recreate_ngx_for_preset(true, 13u, 13u));
    assert(!should_recreate_ngx_for_preset(true, 11u, 11u));
    assert(!should_recreate_ngx_for_preset(true, 5u, 5u));
    assert(!should_recreate_ngx_for_preset(true, 6u, 6u));
    // User switches preset -> live recreate triggered once.
    assert(should_recreate_ngx_for_preset(true, 11u, 13u));
    assert(should_recreate_ngx_for_preset(true, 11u, 5u));
    assert(should_recreate_ngx_for_preset(true, 5u, 11u));
    assert(should_recreate_ngx_for_preset(true, 5u, 6u));
    assert(should_recreate_ngx_for_preset(true, 13u, 0u));

    // Env token parsing (case-insensitive + numeric).
    uint32_t p = 99u;
    assert(parse_dlss_preset_env_token("e", 1u, p) && p == 5u);
    assert(parse_dlss_preset_env_token("E", 1u, p) && p == 5u);
    assert(parse_dlss_preset_env_token("5", 1u, p) && p == 5u);
    assert(parse_dlss_preset_env_token("f", 1u, p) && p == 6u);
    assert(parse_dlss_preset_env_token("F", 1u, p) && p == 6u);
    assert(parse_dlss_preset_env_token("6", 1u, p) && p == 6u);
    assert(parse_dlss_preset_env_token("K", 1u, p) && p == 11u);
    assert(parse_dlss_preset_env_token("m", 1u, p) && p == 13u);
    assert(parse_dlss_preset_env_token("12", 2u, p) && p == 12u);
    assert(parse_dlss_preset_env_token("J", 1u, p) && p == 10u);
    assert(parse_dlss_preset_env_token("Default", 7u, p) && p == 0u);
    assert(parse_dlss_preset_env_token("0", 1u, p) && p == 0u);
    assert(!parse_dlss_preset_env_token("invalid", 7u, p));
    assert(!parse_dlss_preset_env_token("", 0u, p));
}

static void test_compact_card_name() {
    char buf[48]{};
    compact_nvidia_card_name(u"NVIDIA GeForce RTX 2080 Ti", buf, sizeof(buf));
    assert(std::strcmp(buf, "RTX 2080 Ti") == 0);

    compact_nvidia_card_name(u"NVIDIA RTX 4090  ", buf, sizeof(buf));
    assert(std::strcmp(buf, "RTX 4090") == 0);

    compact_nvidia_card_name(u"", buf, sizeof(buf));
    assert(std::strcmp(buf, "NVIDIA GPU") == 0);

    compact_nvidia_card_name(nullptr, buf, sizeof(buf));
    assert(std::strcmp(buf, "NVIDIA GPU") == 0);

    // Small buffer safety & exact NUL termination.
    char tiny[8]{};
    compact_nvidia_card_name(u"NVIDIA GeForce RTX 5090 Founder", tiny, sizeof(tiny));
    assert(tiny[7] == '\0');
    assert(std::strcmp(tiny, "RTX 509") == 0);
}

int main() {
    test_gpu_classification_and_recommendations();
    test_precedence_and_valid_choices();
    test_live_recreate_hysteresis_and_tokens();
    test_compact_card_name();
    std::printf("ALL dlss_preset_policy host tests PASSED.\n");
    return 0;
}
