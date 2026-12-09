#pragma once

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_heavy_shaders_api.h")
#include "dt_heavy_shaders_api.h"
#else
#include "../../../sdk/dt_heavy_shaders_api.h"
#endif

namespace dt_outline {

// View constant buffer layout (2128 bytes / 532 floats, cb0 space3):
//   cb0[4..7]   invViewProj (cols 0, 1, 3 used -> float indices 16..19, 20..23, 28..31)
//   cb0[12..14] view cols 0..2 (.z components -> indices 50, 54, 58)
//   cb0[20].x   ground_0.x fog density (index 80)
//   cb0[25]     outline_0 (width, alpha, depth_sens, normal_sens -> indices 100..103, byte offset 400)
//   cb0[26]     ink_0 rgb (indices 104..106)
//   cb0[49].xy  post01_0 target dims (indices 196..197)
//   cb0[57].z   caveB_0.z active hover-ring / 3D aim-dot flag (index 230, byte offset 920)
//   cb0[91].z   grainD_0.z grain depth edge threshold (index 366, byte offset 1464)
//   cb0[117]    toolRing_0 rgb (indices 468..471)
//   cb0[118]    gateRing_0 rgb (indices 472..475)
inline constexpr size_t kViewFloatCount = 532;
inline constexpr size_t kViewByteSize = 2128;
inline constexpr size_t kViewInvVpCol0Index = 16;
inline constexpr size_t kViewInvVpCol1Index = 20;
inline constexpr size_t kViewInvVpCol3Index = 28;
inline constexpr size_t kViewCamFwdXIndex = 50;
inline constexpr size_t kViewCamFwdYIndex = 54;
inline constexpr size_t kViewCamFwdZIndex = 58;
inline constexpr size_t kViewFogDensityIndex = 80;
inline constexpr size_t kViewOutlineWidthIndex = 100;
inline constexpr size_t kViewOutlineAlphaIndex = 101;
inline constexpr size_t kViewOutlineAlphaByteOffset = 404;
inline constexpr size_t kViewInkRgbIndex = 104;
inline constexpr size_t kViewHasHoverIndex = 230;
inline constexpr size_t kViewHasHoverByteOffset = 920;
inline constexpr size_t kViewGrainDepthThreshIndex = 366;
inline constexpr size_t kViewToolRingIndex = 468;
inline constexpr size_t kViewGateRingIndex = 472;

static_assert(kViewFloatCount * sizeof(float) == kViewByteSize);
static_assert(kViewOutlineAlphaIndex * sizeof(float) == kViewOutlineAlphaByteOffset);
static_assert(kViewHasHoverIndex * sizeof(float) == kViewHasHoverByteOffset);

// Outlines default to Off when neither settings.outlines.toml nor DT_OUTLINES specifies a choice.
inline constexpr bool kDefaultOutlinesDisabled = true;

// Exact float32 diagonal tap weight matching stock outline_fs kRingTaps_0 (0x3f350481).
inline constexpr float kRingDiagFactor = 0.7071f;

enum class OutlinePassRoute : uint8_t {
    BypassSwap = 0,       // Outlines off (or alpha <= 0) & no hover/aimDot: 0 GPU passes + O(1) swap
    OffHoverInPlace = 1,  // Outlines off (or alpha <= 0) & hover/aimDot active: Path 1 hover-only PS
    OnNoHoverInPlace = 2, // Outlines on & no hover/aimDot: Path 2 optimized world-outline PS
    OnHoverInPlace = 3,   // Outlines on & hover/aimDot active: Path 3 optimized hover + world PS
    StockMuted = 4,       // Diagnostic/fallback: zero outline_0.y + stock pipeline
    StockDirect = 5,      // Diagnostic/heavy-shaders/fallback: direct stock pipeline
};

struct OutlineRouteInputs {
    bool outlines_disabled;
    bool opt_enabled;
    bool heavy_shaders_active;
    bool targets_valid;
    bool pipelines_ready;
    bool has_hover;
    float view_outline_alpha;
};

struct OutlineUniforms {
    float inv_vp_c0[4];
    float inv_vp_c1[4];
    float inv_vp_c3[4];
    float cam_fwd_fog[4];
    float outline[4];
    float ink_grain[4];
    float steps[4];
    float ring_diag[4];
    float tool_ring[4];
    float gate_ring[4];
};
static_assert(sizeof(OutlineUniforms) == 160);

struct OutlineState {
    uint8_t initialized;
    uint8_t disabled;
    uint8_t env_forced;
    uint8_t save_failed;
    uint8_t opt_enabled;
    uint8_t stats_enabled;
    uint8_t heavy_shaders_loaded;
    uint8_t logged_mode;
    uint8_t force_hover_diag;
    uint8_t pad_state[3];
    uint32_t pass_calls;
    uint32_t muted_calls;
    uint32_t bypass_calls;
    uint32_t off_hover_calls;
    uint32_t on_no_hover_calls;
    uint32_t on_hover_calls;
    uint32_t mirror_calls;
    uint32_t fallback_calls;
    uint32_t last_width_milli;
    uint32_t quad_fast_calls;
};
static_assert(sizeof(OutlineState) == 52);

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

// Parses boolean tokens: 0/off/false/no -> out_disabled=true; 1/on/true/yes -> out_disabled=false.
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

inline bool parse_bool_toggle_env(const char* value, uint32_t length, bool& out_enabled) {
    bool parsed_disabled = false;
    if (!parse_outline_env(value, length, parsed_disabled))
        return false;
    out_enabled = !parsed_disabled;
    return true;
}

inline bool parse_outline_config(const char* text, size_t len, bool& out_disabled) {
    if (!text || len == 0)
        return false;
    size_t pos = 0;
    if (len >= 3
        && static_cast<unsigned char>(text[0]) == 0xEFu
        && static_cast<unsigned char>(text[1]) == 0xBBu
        && static_cast<unsigned char>(text[2]) == 0xBFu) {
        pos = 3;
    }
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

// Resolves effective disabled state with strict precedence: DT_OUTLINES env > config file > default Off.
inline bool resolve_initial_disabled(bool has_config, bool config_disabled,
                                     bool has_env, bool env_disabled) {
    if (has_env)
        return env_disabled;
    if (has_config)
        return config_disabled;
    return kDefaultOutlinesDisabled;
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

inline bool view_has_hover_or_aimdot(const float* view_floats) {
    return view_floats && (view_floats[kViewHasHoverIndex] > 0.5f);
}

inline bool resolve_heavy_shaders_outline_active(const DtHeavyShadersService* svc,
                                                 bool legacy_dll_loaded) {
    if (svc && svc->abi_version >= DT_HEAVY_SHADERS_ABI_VERSION
        && svc->struct_size >= sizeof(DtHeavyShadersService)
        && svc->is_outline_polish_active != nullptr) {
        return svc->is_outline_polish_active() != 0u;
    }
    return legacy_dll_loaded;
}

inline OutlinePassRoute select_outline_route(const OutlineRouteInputs& in) {
    const bool world_active = (!in.outlines_disabled) && (in.view_outline_alpha > 0.0f);
    if (!in.opt_enabled || !in.targets_valid)
        return in.outlines_disabled ? OutlinePassRoute::StockMuted : OutlinePassRoute::StockDirect;

    if (!world_active) {
        if (!in.has_hover)
            return OutlinePassRoute::BypassSwap;
        return in.pipelines_ready ? OutlinePassRoute::OffHoverInPlace
                                  : (in.outlines_disabled ? OutlinePassRoute::StockMuted : OutlinePassRoute::StockDirect);
    }

    // Preserve heavy-shaders Editorial outline styling when Outlines are On and heavy_shaders.dll is co-loaded.
    if (in.heavy_shaders_active || !in.pipelines_ready)
        return OutlinePassRoute::StockDirect;

    return in.has_hover ? OutlinePassRoute::OnHoverInPlace : OutlinePassRoute::OnNoHoverInPlace;
}

inline uint32_t outline_timer_scope(uint8_t is_mirror_pass) {
    return (is_mirror_pass != 0u) ? 3u : 5u;
}

inline void swap_render_targets(void*& lit_tex, void*& outlined_tex) {
    void* tmp = lit_tex;
    lit_tex = outlined_tex;
    outlined_tex = tmp;
}

// Tracks an active intra-PostChain lit_tex <-> outlined_tex swap so composite restores
// the exact original pointers before PostChain returns, keeping renderer->lit_tex
// invariant across frames for DLSS/DLAA/FSR temporal view-history checks.
struct PostChainSwapGuard {
    void* swapped_renderer;

    void apply_swap(void* renderer, void*& lit_tex, void*& outlined_tex) {
        swap_render_targets(lit_tex, outlined_tex);
        swapped_renderer = renderer;
    }

    bool restore_if_swapped(void* renderer, void*& lit_tex, void*& outlined_tex) {
        if (!renderer || swapped_renderer != renderer)
            return false;
        swapped_renderer = nullptr;
        if (lit_tex && outlined_tex && lit_tex != outlined_tex) {
            swap_render_targets(lit_tex, outlined_tex);
            return true;
        }
        return false;
    }

    void reset() { swapped_renderer = nullptr; }
};

// Point-clamp sampling at (px + 0.5 +- w) lands on exact integer offset +-1 px with a >=0.01 px
// safety margin from any integer rounding boundary whenever 0.51 < w < 1.49 (e.g. 1080p w=1.404).
inline bool can_use_quad_1px_fast_path(float outline_width, uint32_t render_w, uint32_t render_h) {
    return (outline_width > 0.51f) && (outline_width < 1.49f)
        && (render_w >= 2u) && (render_h >= 2u)
        && ((render_w & 1u) == 0u) && ((render_h & 1u) == 0u);
}

// Path 2Q (pipe_on_no_hover_quad) is used ONLY on OnNoHoverInPlace, never on OffHoverInPlace or OnHoverInPlace.
inline bool should_use_quad_fast_pipeline(OutlinePassRoute route, float outline_width,
                                          uint32_t render_w, uint32_t render_h) {
    return route == OutlinePassRoute::OnNoHoverInPlace
        && can_use_quad_1px_fast_path(outline_width, render_w, render_h);
}

enum class OutlinePipeSlot : uint8_t {
    OffHover = 0,
    OnNoHover = 1,
    OnNoHoverQuad = 2,
    OnHover = 3,
    None = 4,
};

inline constexpr uint32_t kOutlinePipeCount = 4u;

// Selects the single SM 6.2 in-place PSO required by an active optimized route so unused variants
// are never compiled during startup or first-use hitches (lazy single-path PSO compilation).
inline OutlinePipeSlot select_outline_pipe_slot(OutlinePassRoute route, float outline_width,
                                                uint32_t render_w, uint32_t render_h) {
    switch (route) {
        case OutlinePassRoute::OffHoverInPlace:
            return OutlinePipeSlot::OffHover;
        case OutlinePassRoute::OnNoHoverInPlace:
            return should_use_quad_fast_pipeline(route, outline_width, render_w, render_h)
                ? OutlinePipeSlot::OnNoHoverQuad
                : OutlinePipeSlot::OnNoHover;
        case OutlinePassRoute::OnHoverInPlace:
            return OutlinePipeSlot::OnHover;
        default:
            return OutlinePipeSlot::None;
    }
}

inline void pack_outline_uniforms(const float* v, uint32_t render_w, uint32_t render_h, OutlineUniforms& out) {
    for (size_t i = 0; i < 4; ++i) {
        out.inv_vp_c0[i] = v[kViewInvVpCol0Index + i];
        out.inv_vp_c1[i] = v[kViewInvVpCol1Index + i];
        out.inv_vp_c3[i] = v[kViewInvVpCol3Index + i];
        out.outline[i] = v[kViewOutlineWidthIndex + i];
        out.tool_ring[i] = v[kViewToolRingIndex + i];
        out.gate_ring[i] = v[kViewGateRingIndex + i];
    }
    out.cam_fwd_fog[0] = -v[kViewCamFwdXIndex];
    out.cam_fwd_fog[1] = -v[kViewCamFwdYIndex];
    out.cam_fwd_fog[2] = -v[kViewCamFwdZIndex];
    out.cam_fwd_fog[3] = v[kViewFogDensityIndex];

    out.ink_grain[0] = v[kViewInkRgbIndex + 0];
    out.ink_grain[1] = v[kViewInkRgbIndex + 1];
    out.ink_grain[2] = v[kViewInkRgbIndex + 2];
    out.ink_grain[3] = v[kViewGrainDepthThreshIndex];

    const float fw = static_cast<float>(render_w > 0u ? render_w : 1u);
    const float fh = static_cast<float>(render_h > 0u ? render_h : 1u);
    const float w = v[kViewOutlineWidthIndex];
    const float sx = w / fw;
    const float sy = w / fh;
    const float rx = (w * 2.0f) / fw;
    const float ry = (w * 2.0f) / fh;
    out.steps[0] = sx;
    out.steps[1] = sy;
    out.steps[2] = rx;
    out.steps[3] = ry;

    out.ring_diag[0] = rx * kRingDiagFactor;
    out.ring_diag[1] = ry * kRingDiagFactor;
    const bool quad_fast = can_use_quad_1px_fast_path(w, render_w, render_h);
    out.ring_diag[2] = quad_fast ? static_cast<float>(render_w - 1u) : -1.0f;
    out.ring_diag[3] = quad_fast ? static_cast<float>(render_h - 1u) : -1.0f;
}

} // namespace dt_outline
