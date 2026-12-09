#pragma once
/* Pure freestanding AMD FidelityFX FSR RCAS sharpening configuration policy.
 *
 * Shared by fsr.dll (fsr-present.cpp, temporal-controls.cpp) and host ASan+UBSan tests.
 * Zero CRT, zero Win32 headers, zero heap allocations.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_fsr {

// Persisted in settings.machine.toml as integer `dt_fsr_sharpness` (0..3).
enum FsrSharpnessMode : uint8_t {
    kSharpnessOff = 0u,
    kSharpnessLow = 1u,    // 0.25
    kSharpnessMedium = 2u, // 0.50
    kSharpnessHigh = 3u,   // 0.80
};

inline constexpr bool is_valid_sharpness_mode(uint32_t mode) {
    return mode <= static_cast<uint32_t>(kSharpnessHigh);
}

inline constexpr bool fsr_sharpness_enabled(uint8_t mode) {
    return mode >= kSharpnessLow && mode <= kSharpnessHigh;
}

inline constexpr float fsr_sharpness_value(uint8_t mode) {
    switch (mode) {
        case kSharpnessLow:    return 0.25f;
        case kSharpnessMedium: return 0.50f;
        case kSharpnessHigh:   return 0.80f;
        case kSharpnessOff:
        default:               return 0.0f;
    }
}

inline bool parse_sharpness_env_token(const char* value, uint32_t length, uint8_t& out_mode) {
    if (!value || length == 0u)
        return false;
    auto eq = [&](const char* tok) -> bool {
        for (uint32_t i = 0u; i < length; ++i) {
            char c = value[i];
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
            if (c != tok[i])
                return false;
        }
        return tok[length] == '\0';
    };
    if (eq("0") || eq("off") || eq("false") || eq("none") || eq("0.0")) {
        out_mode = kSharpnessOff;
        return true;
    }
    if (eq("1") || eq("low") || eq("0.25")) {
        out_mode = kSharpnessLow;
        return true;
    }
    if (eq("2") || eq("medium") || eq("med") || eq("0.5") || eq("0.50")) {
        out_mode = kSharpnessMedium;
        return true;
    }
    if (eq("3") || eq("high") || eq("0.8") || eq("0.80")) {
        out_mode = kSharpnessHigh;
        return true;
    }
    return false;
}

inline const char* sharpness_mode_preview(uint8_t mode, bool env_locked) {
    if (env_locked) {
        switch (mode) {
            case kSharpnessLow:    return "Low (0.25) [Env Locked]";
            case kSharpnessMedium: return "Medium (0.50) [Env Locked]";
            case kSharpnessHigh:   return "High (0.80) [Env Locked]";
            case kSharpnessOff:
            default:               return "Off [Env Locked]";
        }
    }
    switch (mode) {
        case kSharpnessLow:    return "Low (0.25)";
        case kSharpnessMedium: return "Medium (0.50)";
        case kSharpnessHigh:   return "High (0.80)";
        case kSharpnessOff:
        default:               return "Off";
    }
}

} // namespace dt_fsr
