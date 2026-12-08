#pragma once
/* Pure freestanding DLSS preset selection and NVIDIA GPU recommendation policy.
 *
 * Shared by dlss.dll (ngx-present.cpp, temporal-controls.cpp) and host ASan+UBSan tests.
 * Zero CRT, zero Win32 headers, zero heap allocations.
 */

#include <stddef.h>
#include <stdint.h>

enum DlssGpuArch : uint8_t {
    dlss_gpu_unknown = 0u,
    dlss_gpu_turing = 1u,    // RTX 20 (PCI 0x1E00..0x21FF): FP16 Tensor Cores -> Preset K
    dlss_gpu_ampere = 2u,    // RTX 30 (PCI 0x2200..0x25FF): FP16 Tensor Cores -> Preset K
    dlss_gpu_ada = 3u,       // RTX 40 (PCI 0x2600..0x2AFF): Native FP8 Tensor Cores -> Preset M
    dlss_gpu_blackwell = 4u, // RTX 50 (PCI >= 0x2B00): Native FP8 Tensor Cores -> Preset M
};

// Stored in settings.machine.toml as integer `dt_dlss_preset`.
// Uses 0 for Auto (hardware-recommended) and 1 for explicit Driver Default (NGX preset 0)
// so absent/zero TOML entries remain 100% backwards-compatible with Auto.
enum DlssPresetChoice : uint32_t {
    dlss_choice_auto = 0u,
    dlss_choice_default = 1u,
    dlss_choice_e = 5u,
    dlss_choice_f = 6u,
    dlss_choice_j = 10u,
    dlss_choice_k = 11u,
    dlss_choice_l = 12u,
    dlss_choice_m = 13u,
};

struct DetectedNvidiaGpu {
    uint8_t checked;
    uint8_t arch;
    uint16_t pad;
    uint32_t device_id;
    char card_name[48];
};

inline constexpr bool is_valid_dlss_preset_choice(uint32_t choice) {
    return choice == dlss_choice_auto
        || choice == dlss_choice_default
        || choice == dlss_choice_e
        || choice == dlss_choice_f
        || choice == dlss_choice_j
        || choice == dlss_choice_k
        || choice == dlss_choice_l
        || choice == dlss_choice_m;
}

inline constexpr DlssGpuArch classify_nvidia_device_id(uint32_t device_id) {
    if (device_id >= 0x1E00u && device_id <= 0x21FFu)
        return dlss_gpu_turing;
    if (device_id >= 0x2200u && device_id <= 0x25FFu)
        return dlss_gpu_ampere;
    if (device_id >= 0x2600u && device_id <= 0x2AFFu)
        return dlss_gpu_ada;
    if (device_id >= 0x2B00u && device_id <= 0x3FFFu)
        return dlss_gpu_blackwell;
    return dlss_gpu_unknown;
}

inline constexpr uint32_t recommended_ngx_preset_for_arch(DlssGpuArch arch) {
    if (arch == dlss_gpu_turing || arch == dlss_gpu_ampere)
        return 11u; // Preset K: native FP16 Transformer (avoids ~3.7 ms FP8 emulation overhead)
    return 13u;     // Preset M: Transformer v2 (native FP8 on Ada/Blackwell, safe fallback cascade)
}

inline constexpr bool dlss_arch_prefers_k(DlssGpuArch arch) {
    return arch == dlss_gpu_turing || arch == dlss_gpu_ampere;
}

inline constexpr bool dlss_arch_prefers_m(DlssGpuArch arch) {
    return arch == dlss_gpu_ada || arch == dlss_gpu_blackwell;
}

inline constexpr uint32_t choice_to_explicit_ngx_preset(uint32_t choice) {
    if (choice == dlss_choice_default)
        return 0u;
    if (choice == dlss_choice_e || choice == dlss_choice_f
        || choice == dlss_choice_j || choice == dlss_choice_k
        || choice == dlss_choice_l || choice == dlss_choice_m)
        return choice;
    return 0xFFFFFFFFu;
}

// Precedence: DT_DLSS_PRESET env var > explicit UI preset choice > hardware-recommended Auto.
inline constexpr uint32_t resolve_dlss_ngx_preset(
    bool has_env_override,
    uint32_t env_ngx_preset,
    uint32_t user_choice,
    DlssGpuArch arch,
    uint32_t compiled_default = 13u) {
    if (has_env_override)
        return env_ngx_preset;
    const uint32_t explicit_preset = choice_to_explicit_ngx_preset(user_choice);
    if (explicit_preset != 0xFFFFFFFFu)
        return explicit_preset;
    if (arch == dlss_gpu_unknown)
        return compiled_default;
    return recommended_ngx_preset_for_arch(arch);
}

// Recreate an active NGX feature only when the *requested* preset changes, so a driver fallback
// (e.g. M -> K -> Default) settles cleanly without recreating every frame.
inline constexpr bool should_recreate_ngx_for_preset(
    bool has_active_feature,
    uint32_t last_requested_preset,
    uint32_t desired_preset) {
    return has_active_feature && last_requested_preset != desired_preset;
}

inline bool dlss_token_equals(const char* value, uint32_t length, const char* token) {
    for (uint32_t i = 0; i < length; ++i) {
        const char ch = value[i];
        const char lower = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
        if (lower != token[i])
            return false;
    }
    return token[length] == '\0';
}

inline bool parse_dlss_preset_env_token(const char* value, uint32_t length, uint32_t& out_ngx_preset) {
    if (!value || length == 0u)
        return false;
    if (dlss_token_equals(value, length, "e") || dlss_token_equals(value, length, "5")) {
        out_ngx_preset = 5u;
        return true;
    }
    if (dlss_token_equals(value, length, "f") || dlss_token_equals(value, length, "6")) {
        out_ngx_preset = 6u;
        return true;
    }
    if (dlss_token_equals(value, length, "j") || dlss_token_equals(value, length, "10")) {
        out_ngx_preset = 10u;
        return true;
    }
    if (dlss_token_equals(value, length, "k") || dlss_token_equals(value, length, "11")) {
        out_ngx_preset = 11u;
        return true;
    }
    if (dlss_token_equals(value, length, "l") || dlss_token_equals(value, length, "12")) {
        out_ngx_preset = 12u;
        return true;
    }
    if (dlss_token_equals(value, length, "m") || dlss_token_equals(value, length, "13")) {
        out_ngx_preset = 13u;
        return true;
    }
    if (dlss_token_equals(value, length, "default") || dlss_token_equals(value, length, "0")) {
        out_ngx_preset = 0u;
        return true;
    }
    return false;
}

inline const char* dlss_preset_short_letter(uint32_t ngx_preset) {
    switch (ngx_preset) {
        case 5u:  return "E";
        case 6u:  return "F";
        case 10u: return "J";
        case 11u: return "K";
        case 12u: return "L";
        case 13u: return "M";
        default:  return "Default";
    }
}

inline const char* dlss_arch_family_label(DlssGpuArch arch) {
    switch (arch) {
        case dlss_gpu_turing:    return "RTX 20";
        case dlss_gpu_ampere:    return "RTX 30";
        case dlss_gpu_ada:       return "RTX 40";
        case dlss_gpu_blackwell: return "RTX 50";
        default:                 return "NVIDIA GPU";
    }
}

inline bool dlss_starts_with_ci(const char* s, const char* prefix) {
    size_t i = 0;
    while (prefix[i]) {
        if (!s[i])
            return false;
        char a = s[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + ('a' - 'A'));
        if (a != b)
            return false;
        ++i;
    }
    return true;
}

// Convert UTF-16 DXGI adapter description to a compact ASCII card label (e.g. "RTX 2080 Ti").
inline void compact_nvidia_card_name(const char16_t* wide_desc, char* out, size_t cap) {
    if (!out || cap == 0u)
        return;
    char raw[128]{};
    size_t rlen = 0u;
    if (wide_desc) {
        for (size_t i = 0; i < 127u && wide_desc[i] != 0; ++i) {
            const char16_t ch = wide_desc[i];
            raw[rlen++] = (ch >= 0x20u && ch < 0x7Fu) ? static_cast<char>(ch) : ' ';
        }
    }
    while (rlen > 0u && raw[rlen - 1u] == ' ')
        --rlen;
    raw[rlen] = '\0';

    const char* p = raw;
    while (*p == ' ')
        ++p;
    if (dlss_starts_with_ci(p, "NVIDIA GeForce "))
        p += 15;
    else if (dlss_starts_with_ci(p, "NVIDIA "))
        p += 7;
    while (*p == ' ')
        ++p;

    if (*p == '\0')
        p = "NVIDIA GPU";

    size_t i = 0u;
    while (p[i] && i + 1u < cap) {
        out[i] = p[i];
        ++i;
    }
    out[i] = '\0';
}
