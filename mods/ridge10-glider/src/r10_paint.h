#pragma once
// RIDGE 10 Hang Glider — 4-Zone Paint Palette, Chunk Routing & TOML Persistence (r10_paint.h)
// Pure freestanding C++20 (zero CRT/STL, host-testable under ASan+UBSan).
//
// Maps ridge10_glider.qh4m (part_id, mat_set) pairs cleanly across 4 independent zones:
//   Zone 0: wing_sail   (PART_WING_FRAME, MAT_WING_SAIL)
//   Zone 1: wing_trim   (PART_WING_FRAME, MAT_NYLON)
//   Zone 2: frame_tubes (PART_WING_FRAME, MAT_ALUMINUM)
//   Zone 3: harness_pod (PART_HARNESS,    MAT_NYLON)
// MAT_CONST_PBR (steel cables, carabiners, dark hardware) and PART_GROUND_SHADOW remain unpainted.

#include "r10_math.h"
#include "r10_mesh_format.h"
#include <stddef.h>
#include <stdint.h>

namespace r10 {

static constexpr uint32_t kPaintZoneCount   = 4u;
static constexpr uint32_t kPaintZoneNone    = 0xFFFFFFFFu;
static constexpr uint32_t kStockSwatchCount = 9u;

enum PaintZoneId : uint32_t {
    PAINT_ZONE_WING_SAIL   = 0u,
    PAINT_ZONE_WING_TRIM   = 1u,
    PAINT_ZONE_FRAME_TUBES = 2u,
    PAINT_ZONE_HARNESS_POD = 3u,
};

struct PaintZoneDesc {
    const char* id;
    const char* label;
    const char* toml_key;
};

static constexpr PaintZoneDesc kPaintZones[kPaintZoneCount] = {
    {"wing_sail",   "Wing Sail",   "paint_sail_rgb"},
    {"wing_trim",   "Wing Trim",   "paint_trim_rgb"},
    {"frame_tubes", "Frame Tubes", "paint_frame_rgb"},
    {"harness_pod", "Harness Pod", "paint_harness_rgb"},
};

struct PaintSwatch {
    const char* name;
    float r;
    float g;
    float b;
};

// Matches Dirt Town's 9 stock palette swatches (identical to vf_paint.h kStockSwatches).
static constexpr PaintSwatch kStockSwatches[kStockSwatchCount] = {
    {"White",  0.92f, 0.92f, 0.90f},
    {"Black",  0.10f, 0.11f, 0.12f},
    {"Red",    0.78f, 0.14f, 0.12f},
    {"Orange", 0.90f, 0.42f, 0.08f},
    {"Yellow", 0.92f, 0.76f, 0.12f},
    {"Green",  0.18f, 0.56f, 0.24f},
    {"Blue",   0.15f, 0.40f, 0.78f},
    {"Purple", 0.48f, 0.22f, 0.68f},
    {"Pink",   0.88f, 0.38f, 0.62f},
};

struct PaintSlot {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float active = 0.0f; // 0 = exact zero-op stock livery, 1 = tinted to (r, g, b)

    bool is_active() const {
        return isfinite_f(active) && active > 0.001f;
    }
};

inline uint8_t color_float_to_u8(float c) {
    if (!isfinite_f(c)) return 0u;
    const float clamped = clampf(c, 0.0f, 1.0f);
    const int32_t v = static_cast<int32_t>(clamped * 255.0f + 0.5f);
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

inline float color_u8_to_float(uint8_t c) {
    return static_cast<float>(c) * (1.0f / 255.0f);
}

inline uint32_t paint_zone_for_chunk(uint32_t part_id, uint32_t mat_set) {
    if (part_id == r10_mesh::PART_WING_FRAME) {
        if (mat_set == r10_mesh::MAT_WING_SAIL) return PAINT_ZONE_WING_SAIL;
        if (mat_set == r10_mesh::MAT_NYLON)     return PAINT_ZONE_WING_TRIM;
        if (mat_set == r10_mesh::MAT_ALUMINUM)  return PAINT_ZONE_FRAME_TUBES;
        return kPaintZoneNone;
    }
    if (part_id == r10_mesh::PART_HARNESS) {
        if (mat_set == r10_mesh::MAT_NYLON) return PAINT_ZONE_HARNESS_POD;
        return kPaintZoneNone;
    }
    return kPaintZoneNone;
}

struct GliderPaintState {
    PaintSlot slots[kPaintZoneCount]{};

    void reset_all() {
        for (uint32_t i = 0u; i < kPaintZoneCount; ++i) {
            slots[i] = {1.0f, 1.0f, 1.0f, 0.0f};
        }
    }

    bool reset_zone(uint32_t zone_idx) {
        if (zone_idx >= kPaintZoneCount) return false;
        slots[zone_idx] = {1.0f, 1.0f, 1.0f, 0.0f};
        return true;
    }

    bool set_zone_rgb(uint32_t zone_idx, float r, float g, float b) {
        if (zone_idx >= kPaintZoneCount) return false;
        if (!isfinite_f(r) || !isfinite_f(g) || !isfinite_f(b)) return false;
        slots[zone_idx] = {
            clampf(r, 0.0f, 1.0f),
            clampf(g, 0.0f, 1.0f),
            clampf(b, 0.0f, 1.0f),
            1.0f,
        };
        return true;
    }

    bool set_zone_u8(uint32_t zone_idx, uint8_t r8, uint8_t g8, uint8_t b8) {
        return set_zone_rgb(zone_idx, color_u8_to_float(r8), color_u8_to_float(g8), color_u8_to_float(b8));
    }

    bool apply_swatch(uint32_t zone_idx, uint32_t swatch_idx) {
        if (zone_idx >= kPaintZoneCount || swatch_idx >= kStockSwatchCount) return false;
        const auto& sw = kStockSwatches[swatch_idx];
        return set_zone_rgb(zone_idx, sw.r, sw.g, sw.b);
    }

    bool any_active() const {
        for (uint32_t i = 0u; i < kPaintZoneCount; ++i) {
            if (slots[i].is_active()) return true;
        }
        return false;
    }
};

namespace paint_detail {

inline void append_str(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u) return;
    size_t len = 0u;
    while (len + 1u < cap && dst[len]) ++len;
    size_t i = 0u;
    while (src[i] && len + 1u < cap) dst[len++] = src[i++];
    dst[len] = '\0';
}

inline void append_u8_dec(char* dst, size_t cap, uint8_t v) {
    char tmp[4]{};
    int n = 0;
    uint32_t x = v;
    if (x == 0u) tmp[n++] = '0';
    while (x > 0u && n < 3) {
        tmp[n++] = static_cast<char>('0' + (x % 10u));
        x /= 10u;
    }
    char rev[4]{};
    for (int i = 0; i < n; ++i) rev[i] = tmp[n - 1 - i];
    rev[n] = '\0';
    append_str(dst, cap, rev);
}

inline char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool parse_u8_channel(const char*& p, uint8_t& out) {
    while (*p == ' ' || *p == '\t') ++p;
    if (*p < '0' || *p > '9') return false;
    uint32_t v = 0u;
    uint32_t digits = 0u;
    while (*p >= '0' && *p <= '9') {
        if (digits >= 4u) return false;
        v = v * 10u + static_cast<uint32_t>(*p - '0');
        ++p;
        ++digits;
    }
    if (v > 255u) return false;
    out = static_cast<uint8_t>(v);
    return true;
}

} // namespace paint_detail

// Format a PaintSlot value as "stock" or "R,G,B" (0..255 integers, no surrounding quotes).
inline void format_paint_slot_value(const PaintSlot& slot, char* out, size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    if (!slot.is_active()) {
        paint_detail::append_str(out, cap, "stock");
        return;
    }
    paint_detail::append_u8_dec(out, cap, color_float_to_u8(slot.r));
    paint_detail::append_str(out, cap, ",");
    paint_detail::append_u8_dec(out, cap, color_float_to_u8(slot.g));
    paint_detail::append_str(out, cap, ",");
    paint_detail::append_u8_dec(out, cap, color_float_to_u8(slot.b));
}

// Parse a TOML right-hand value on a single line: "stock" or "R,G,B" (integers 0..255).
// Strictly rejects negative, >255, truncated, or trailing-junk values without modifying `out`.
inline bool parse_paint_slot_value(const char* raw, PaintSlot& out) {
    if (!raw) return false;
    const char* p = raw;
    while (*p == ' ' || *p == '\t') ++p;

    const bool quoted = (*p == '"');
    if (quoted) ++p;
    while (*p == ' ' || *p == '\t') ++p;

    auto verify_tail = [quoted](const char* q) -> bool {
        while (*q == ' ' || *q == '\t') ++q;
        if (quoted) {
            if (*q != '"') return false;
            ++q;
            while (*q == ' ' || *q == '\t') ++q;
        }
        return *q == '\0' || *q == '\r' || *q == '\n' || *q == '#';
    };

    // Check literal "stock" (case-insensitive)
    if (paint_detail::to_lower_ascii(p[0]) == 's'
        && paint_detail::to_lower_ascii(p[1]) == 't'
        && paint_detail::to_lower_ascii(p[2]) == 'o'
        && paint_detail::to_lower_ascii(p[3]) == 'c'
        && paint_detail::to_lower_ascii(p[4]) == 'k') {
        if (!verify_tail(p + 5)) return false;
        out = {1.0f, 1.0f, 1.0f, 0.0f};
        return true;
    }

    // Parse "R,G,B" integer channels in [0..255]
    uint8_t r8 = 0u, g8 = 0u, b8 = 0u;
    if (!paint_detail::parse_u8_channel(p, r8)) return false;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != ',') return false;
    ++p;
    if (!paint_detail::parse_u8_channel(p, g8)) return false;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != ',') return false;
    ++p;
    if (!paint_detail::parse_u8_channel(p, b8)) return false;
    if (!verify_tail(p)) return false;

    out = {
        color_u8_to_float(r8),
        color_u8_to_float(g8),
        color_u8_to_float(b8),
        1.0f,
    };
    return true;
}

inline bool parse_paint_toml_key(const char* text, const char* key, PaintSlot& out) {
    if (!text || !key || !key[0]) return false;
    size_t klen = 0u;
    while (key[klen]) ++klen;

    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        if (*p == '#') {
            while (*p && *p != '\n') ++p;
            continue;
        }
        bool match = true;
        for (size_t i = 0u; i < klen; ++i) {
            if (p[i] != key[i]) { match = false; break; }
        }
        if (match) {
            const char* q = p + klen;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q == '=') {
                PaintSlot parsed{};
                if (parse_paint_slot_value(q + 1, parsed)) {
                    out = parsed;
                    return true;
                }
            }
        }
        while (*p && *p != '\n') ++p;
    }
    return false;
}

inline uint32_t parse_paint_toml(const char* text, GliderPaintState& io_state) {
    if (!text) return 0u;
    uint32_t parsed_count = 0u;
    for (uint32_t z = 0u; z < kPaintZoneCount; ++z) {
        if (parse_paint_toml_key(text, kPaintZones[z].toml_key, io_state.slots[z])) {
            ++parsed_count;
        }
    }
    return parsed_count;
}

inline void append_paint_toml_lines(const GliderPaintState& state, char* dst, size_t cap) {
    if (!dst || cap == 0u) return;
    char val[32]{};
    for (uint32_t z = 0u; z < kPaintZoneCount; ++z) {
        format_paint_slot_value(state.slots[z], val, sizeof(val));
        paint_detail::append_str(dst, cap, kPaintZones[z].toml_key);
        paint_detail::append_str(dst, cap, " = \"");
        paint_detail::append_str(dst, cap, val);
        paint_detail::append_str(dst, cap, "\"\n");
    }
}

} // namespace r10
