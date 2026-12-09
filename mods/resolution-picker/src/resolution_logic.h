#pragma once
/* Clean-room freestanding display mode matching, refresh-rate formatting, and
 * persistence helpers for Dirt Town Resolution Picker (resolution_picker.dll).
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_res {

struct Size {
    int width;
    int height;

    bool valid() const { return width > 0 && height > 0; }
    bool operator==(const Size&) const = default;
};

struct DisplayMode {
    unsigned display;
    unsigned format;
    Size size;
    float pixel_density;
    float refresh_rate;
    int refresh_rate_numerator;
    int refresh_rate_denominator;
    void* internal;

    Size pixels() const {
        return {static_cast<int>(size.width * pixel_density + 0.5f),
                static_cast<int>(size.height * pixel_density + 0.5f)};
    }
};
static_assert(sizeof(DisplayMode) == 40);

struct Geometry {
    Size window;
    Size pixels;
    Size available;
    unsigned display;
};

struct SavedFullscreenV1 {
    uint32_t version;
    Size size;
};
static_assert(sizeof(SavedFullscreenV1) == 12);

struct SavedFullscreenV2 {
    uint32_t version;
    Size size;
    uint32_t refresh_mhz;
};
static_assert(sizeof(SavedFullscreenV2) == 16);

struct FullscreenPref {
    Size size;
    uint32_t refresh_mhz; // 0 = auto / match desktop Hz
};

inline constexpr uint32_t kSizeFileVersionV1 = 1u;
inline constexpr uint32_t kSizeFileVersionV2 = 2u;
inline constexpr Size kMinimumLandscape{960, 540};
inline constexpr Size kMinimumPortrait{540, 960};

inline constexpr Size kWindowedPresets[] = {
    // Landscape (16:9, 16:10, 4:3, 21:9, 32:9, 4K, 5K)
    {960, 540},   {1024, 576},  {1024, 768},  {1152, 648},  {1280, 720},
    {1280, 800},  {1366, 768},  {1440, 900},  {1600, 900},  {1600, 1000},
    {1600, 1200}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1080},
    {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 1600}, {3840, 2160},
    {3840, 2400}, {5120, 1440}, {5120, 2160}, {5120, 2880},
    // Portrait
    {540, 960},   {720, 1280},  {900, 1600},  {1080, 1920}, {1440, 2560},
    {2160, 3840},
};

inline bool meets_minimum_size(Size s) {
    return (s.width >= kMinimumLandscape.width && s.height >= kMinimumLandscape.height)
        || (s.width >= kMinimumPortrait.width && s.height >= kMinimumPortrait.height);
}

inline uint32_t mode_refresh_mhz(const DisplayMode* mode) {
    if (!mode)
        return 0u;
    if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0) {
        const uint64_t num = static_cast<uint64_t>(mode->refresh_rate_numerator) * 1000ull;
        const uint64_t den = static_cast<uint64_t>(mode->refresh_rate_denominator);
        return static_cast<uint32_t>((num + den / 2ull) / den);
    }
    if (mode->refresh_rate > 0.0f)
        return static_cast<uint32_t>(mode->refresh_rate * 1000.0f + 0.5f);
    return 0u;
}

inline uint32_t mhz_diff(uint32_t a, uint32_t b) {
    return a >= b ? (a - b) : (b - a);
}

inline bool refresh_rates_equivalent(uint32_t a_mhz, uint32_t b_mhz) {
    return mhz_diff(a_mhz, b_mhz) <= 10u; // 0.01 Hz grouping tolerance
}

inline const DisplayMode* matching_mode(DisplayMode* const* modes, Size pixels,
                                        uint32_t requested_mhz, const DisplayMode* desktop) {
    const uint32_t target_mhz = requested_mhz > 0u ? requested_mhz : mode_refresh_mhz(desktop);
    const DisplayMode* best = nullptr;
    uint32_t best_diff = 0xFFFFFFFFu;
    uint32_t best_mhz = 0u;
    for (; modes && *modes; ++modes) {
        const DisplayMode* mode = *modes;
        if (mode->pixels() != pixels)
            continue;
        const uint32_t mhz = mode_refresh_mhz(mode);
        if (target_mhz > 0u) {
            const uint32_t diff = mhz_diff(mhz, target_mhz);
            if (!best || diff < best_diff || (diff == best_diff && mhz > best_mhz)) {
                best = mode;
                best_diff = diff;
                best_mhz = mhz;
            }
        } else {
            if (!best || mhz > best_mhz) {
                best = mode;
                best_mhz = mhz;
            }
        }
    }
    return best;
}

inline bool parse_saved_fullscreen(const void* data, size_t bytes, FullscreenPref& out) {
    out = {};
    if (!data)
        return false;
    if (bytes == sizeof(SavedFullscreenV2)) {
        SavedFullscreenV2 v2{};
        __builtin_memcpy(&v2, data, sizeof(v2));
        if (v2.version == kSizeFileVersionV2 && v2.size.valid()) {
            out = {v2.size, v2.refresh_mhz};
            return true;
        }
        return false;
    }
    if (bytes == sizeof(SavedFullscreenV1)) {
        SavedFullscreenV1 v1{};
        __builtin_memcpy(&v1, data, sizeof(v1));
        if (v1.version == kSizeFileVersionV1 && v1.size.valid()) {
            out = {v1.size, 0u};
            return true;
        }
    }
    return false;
}

inline Size resolve_available_size(bool has_usable_bounds, Size usable_bounds,
                                   const DisplayMode* desktop_mode, Size window_size,
                                   int border_left, int border_right, int border_top, int border_bottom) {
    auto subtract_borders = [&](Size base) -> Size {
        if (!base.valid())
            return {};
        const Size trimmed{base.width - border_left - border_right,
                           base.height - border_top - border_bottom};
        return trimmed.valid() ? trimmed : base;
    };
    if (has_usable_bounds && usable_bounds.valid())
        return subtract_borders(usable_bounds);
    if (desktop_mode && desktop_mode->size.valid())
        return subtract_borders(desktop_mode->size);
    return window_size.valid() ? window_size : Size{};
}

inline char* write_number(char* output, unsigned value) {
    char digits[10];
    unsigned count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value);
    while (count)
        *output++ = digits[--count];
    return output;
}

inline void format_size(char (&label)[32], Size size) {
    char* end = write_number(label, static_cast<unsigned>(size.width));
    *end++ = ' ';
    *end++ = '\xc3';
    *end++ = '\x97';
    *end++ = ' ';
    *write_number(end, static_cast<unsigned>(size.height)) = '\0';
}

inline void format_refresh_rate(char (&label)[32], uint32_t mhz) {
    if (mhz == 0u) {
        const char* fallback = "Auto";
        char* p = label;
        while (*fallback)
            *p++ = *fallback++;
        *p = '\0';
        return;
    }
    const uint32_t hz100 = (mhz + 5u) / 10u;
    const uint32_t whole = hz100 / 100u;
    const uint32_t frac = hz100 % 100u;
    char* end = write_number(label, whole);
    if (frac != 0u) {
        *end++ = '.';
        *end++ = static_cast<char>('0' + (frac / 10u));
        *end++ = static_cast<char>('0' + (frac % 10u));
    }
    *end++ = ' ';
    *end++ = 'H';
    *end++ = 'z';
    *end = '\0';
}

} // namespace dt_res
