#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_outline {

// View::outline_0 sits at byte offset 400 (0x190): x=width, y=alpha/strength, z=depth_sens, w=normal_sens.
// Zeroing outline_0.y (float index 101, byte offset 404) disables all world black ink outlines in outline_fs
// while preserving interactive hover highlights (white, toolRing, gateRing) and the 3D aim dot.
inline constexpr size_t kViewOutlineAlphaIndex = 101;
inline constexpr size_t kViewOutlineAlphaByteOffset = 404;
static_assert(kViewOutlineAlphaIndex * sizeof(float) == kViewOutlineAlphaByteOffset);

struct OutlineState {
    uint8_t initialized;
    uint8_t disabled;
    uint8_t env_forced;
    uint8_t save_failed;
    uint32_t pass_calls;
    uint32_t muted_calls;
    uint32_t reserved;
};
static_assert(sizeof(OutlineState) == 16);

inline char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool token_equals_ci(const char* s, size_t len, const char* lit) {
    size_t i = 0;
    while (i < len && lit[i] != '\0') {
        if (ascii_lower(s[i]) != lit[i])
            return false;
        ++i;
    }
    return i == len && lit[i] == '\0';
}

inline bool parse_outline_env(const char* value, uint32_t length, bool& out_disabled) {
    if (!value || length == 0)
        return false;
    size_t b = 0, e = length;
    while (b < e && (value[b] == ' ' || value[b] == '\t' || value[b] == '\r' || value[b] == '\n'))
        ++b;
    while (e > b && (value[e - 1] == ' ' || value[e - 1] == '\t' || value[e - 1] == '\r' || value[e - 1] == '\n'))
        --e;
    const size_t n = e - b;
    if (n == 0)
        return false;
    const char* tok = value + b;
    if (token_equals_ci(tok, n, "0") || token_equals_ci(tok, n, "off")
        || token_equals_ci(tok, n, "false") || token_equals_ci(tok, n, "no")) {
        out_disabled = true;
        return true;
    }
    if (token_equals_ci(tok, n, "1") || token_equals_ci(tok, n, "on")
        || token_equals_ci(tok, n, "true") || token_equals_ci(tok, n, "yes")) {
        out_disabled = false;
        return true;
    }
    return false;
}

inline bool parse_outline_config(const char* text, size_t len, bool& out_disabled) {
    if (!text || len == 0)
        return false;
    size_t pos = 0;
    while (pos < len) {
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n' && text[line_end] != '\r')
            ++line_end;
        size_t i = pos;
        while (i < line_end && (text[i] == ' ' || text[i] == '\t'))
            ++i;
        if (i < line_end && text[i] != '#') {
            size_t eq = i;
            while (eq < line_end && text[eq] != '=' && text[eq] != '#')
                ++eq;
            if (eq < line_end && text[eq] == '=') {
                size_t key_end = eq;
                while (key_end > i && (text[key_end - 1] == ' ' || text[key_end - 1] == '\t'))
                    --key_end;
                if (token_equals_ci(text + i, key_end - i, "outlines")
                    || token_equals_ci(text + i, key_end - i, "dt_outlines_enabled")) {
                    size_t val_start = eq + 1;
                    size_t val_end = line_end;
                    for (size_t k = val_start; k < val_end; ++k) {
                        if (text[k] == '#') {
                            val_end = k;
                            break;
                        }
                    }
                    while (val_start < val_end && (text[val_start] == ' ' || text[val_start] == '\t'))
                        ++val_start;
                    while (val_end > val_start && (text[val_end - 1] == ' ' || text[val_end - 1] == '\t'))
                        --val_end;
                    if (val_end > val_start) {
                        bool parsed = false;
                        if (parse_outline_env(text + val_start,
                                              static_cast<uint32_t>(val_end - val_start), parsed)) {
                            out_disabled = parsed;
                            return true;
                        }
                    }
                }
            }
        }
        pos = line_end;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r'))
            ++pos;
    }
    return false;
}

inline size_t serialize_outline_config(bool disabled, char* out, size_t cap) {
    constexpr char kOn[] = "outlines = true\n";
    constexpr char kOff[] = "outlines = false\n";
    const char* src = disabled ? kOff : kOn;
    const size_t len = disabled ? (sizeof(kOff) - 1) : (sizeof(kOn) - 1);
    if (!out || cap < len + 1)
        return 0;
    for (size_t i = 0; i < len; ++i)
        out[i] = src[i];
    out[len] = '\0';
    return len;
}

inline bool apply_outline_view_override(float* view_floats, bool disabled, float& saved_alpha) {
    if (!view_floats || !disabled)
        return false;
    saved_alpha = view_floats[kViewOutlineAlphaIndex];
    view_floats[kViewOutlineAlphaIndex] = 0.0f;
    return true;
}

inline void restore_outline_view_override(float* view_floats, float saved_alpha) {
    if (view_floats)
        view_floats[kViewOutlineAlphaIndex] = saved_alpha;
}

} // namespace dt_outline
