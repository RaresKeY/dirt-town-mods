#pragma once
// RIDGE 10 Hang Glider — Vanilla-Matched Paper/Ink Flight Instrument HUD & Mod Settings Helpers.

#include "r10_flight.h"
#include "r10_math.h"
#include <stddef.h>
#include <stdint.h>

#include "dt_paper_button.h"

namespace r10_hud {

#ifdef _WIN32
#define R10_HUD_ABI
#else
#define R10_HUD_ABI __attribute__((ms_abi))
#endif

struct Vec2 { float x, y; };

struct ImGuiApi {
    void* (R10_HUD_ABI *get_io)();
    void* (R10_HUD_ABI *get_main_viewport)();
    void* (R10_HUD_ABI *get_fg_drawlist)(void* viewport);
    void  (R10_HUD_ABI *add_line)(void* dl, const Vec2& p1, const Vec2& p2, uint32_t col, float thickness);
    // Dirt Town ImGui ABI order: (dl, p_min, p_max, col, rounding, thickness, flags)
    void  (R10_HUD_ABI *add_rect)(void* dl, const Vec2& p_min, const Vec2& p_max, uint32_t col, float rounding, float thickness, int flags);
    void  (R10_HUD_ABI *add_rect_filled)(void* dl, const Vec2& p_min, const Vec2& p_max, uint32_t col, float rounding, int flags);
    void  (R10_HUD_ABI *add_text)(void* dl, const Vec2& pos, uint32_t col, const char* text_begin, const char* text_end);

    Vec2  (R10_HUD_ABI *cursor)();
    void  (R10_HUD_ABI *set_cursor)(const Vec2&);
    Vec2  (R10_HUD_ABI *available)();
    void  (R10_HUD_ABI *draw_label)(int, Vec2, const char*, float, int);
    void  (R10_HUD_ABI *same_line)(float offset_from_start_x, float spacing);
    float (R10_HUD_ABI *font_size)();
    DtPaperButton paper_button;
    Vec2  (R10_HUD_ABI *calc_text_size)(const char*, const char*, bool, float);
    void* (R10_HUD_ABI *get_win_drawlist)();
    void  (R10_HUD_ABI *dummy)(const Vec2&);
    bool  (R10_HUD_ABI *slider_float)(const char*, float*, float, float, float);
};

inline constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

struct StrBuf {
    char data[128]{};
    int len = 0;

    void clear() { len = 0; data[0] = '\0'; }
    void put(char c) {
        if (len < 126) { data[len++] = c; data[len] = '\0'; }
    }
    void puts(const char* s) {
        if (!s) return;
        while (*s && len < 126) data[len++] = *s++;
        data[len] = '\0';
    }
    void put_int(int32_t v) {
        if (v < 0) { put('-'); v = -v; }
        char tmp[16];
        int n = 0;
        if (v == 0) tmp[n++] = '0';
        while (v > 0 && n < 15) { tmp[n++] = static_cast<char>('0' + (v % 10)); v /= 10; }
        while (n > 0) put(tmp[--n]);
    }
    void put_u3(int32_t v) {
        if (v < 0) v = 0;
        if (v > 999) v = 999;
        put(static_cast<char>('0' + (v / 100) % 10));
        put(static_cast<char>('0' + (v / 10) % 10));
        put(static_cast<char>('0' + (v % 10)));
    }
    void put_1dp(float v) {
        if (!r10::isfinite_f(v)) v = 0.0f;
        v = r10::clampf(v, -999.9f, 999.9f);
        if (v <= -0.05f) { put('-'); v = -v; }
        const int32_t tenths = static_cast<int32_t>(r10::absf(v) * 10.0f + 0.5f);
        put_int(tenths / 10);
        put('.');
        put(static_cast<char>('0' + (tenths % 10)));
    }
    void put_signed_1dp(float v) {
        if (!r10::isfinite_f(v)) v = 0.0f;
        v = r10::clampf(v, -999.9f, 999.9f);
        if (v >= 0.05f) put('+');
        else if (v <= -0.05f) { put('-'); v = -v; }
        const int32_t tenths = static_cast<int32_t>(r10::absf(v) * 10.0f + 0.5f);
        put_int(tenths / 10);
        put('.');
        put(static_cast<char>('0' + (tenths % 10)));
    }
};

inline int32_t heading_deg_int(float yaw_rad) {
    const float deg = r10::GliderState::bearing_deg_from_rad(yaw_rad);
    int32_t h = static_cast<int32_t>(deg + 0.5f);
    h %= 360;
    if (h < 0) h += 360;
    return h;
}

inline const char* compass_octant(float deg) {
    static constexpr const char* kOctants[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    if (!r10::isfinite_f(deg) || r10::absf(deg) > 1e6f) return "N";
    const int turns = static_cast<int>(deg / 360.0f);
    float d = deg - static_cast<float>(turns) * 360.0f;
    if (d < 0.0f) d += 360.0f;
    const int idx = static_cast<int>((d + 22.5f) / 45.0f) & 7;
    return kOctants[idx];
}

inline Vec2 measure_text(const ImGuiApi& ui, const char* s, float fs) {
    if (!s || !s[0]) return {0.0f, fs};
    if (ui.calc_text_size) {
        const Vec2 sz = ui.calc_text_size(s, nullptr, true, -1.0f);
        if (sz.x > 0.0f && sz.y > 0.0f) return sz;
    }
    int n = 0;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        if ((*p & 0xC0u) != 0x80u) ++n; // Count UTF-8 codepoints so multi-byte glyphs (e.g. degree) measure as 1 char
    }
    return {static_cast<float>(n) * fs * 0.58f, fs * 1.15f};
}

inline const char* select_flight_badge(const r10::GliderState& g, bool first_person, uint32_t& out_col) {
    constexpr uint32_t kMuted   = abgr(92, 84, 70, 255);
    constexpr uint32_t kAccent  = abgr(212, 82, 24, 255);
    constexpr uint32_t kLift    = abgr(26, 128, 72, 255);
    constexpr uint32_t kThermal = abgr(178, 96, 18, 255);
    constexpr uint32_t kWarn    = abgr(198, 42, 28, 255);

    if (g.stall_factor > 0.45f) {
        out_col = kWarn;
        return "STALL";
    }
    if (g.flare_factor > 0.25f) {
        out_col = kLift;
        return "FLARE";
    }
    const float ridge_lift = r10::maxf(g.last_ridge_lift_mps, g.ridge_lift_mps);
    const float thermal_lift = r10::maxf(g.last_thermal_lift_mps, g.thermal_lift_mps);
    if (ridge_lift + thermal_lift > 0.50f) {
        if (ridge_lift >= 0.45f && ridge_lift >= thermal_lift * 1.35f) {
            out_col = kLift;
            return "RIDGE";
        }
        if (thermal_lift >= 0.45f && thermal_lift >= ridge_lift * 1.35f) {
            out_col = kThermal;
            return "THERMAL";
        }
        out_col = kLift;
        return "LIFT";
    }
    if (g.speed_tuck_active) {
        out_col = kAccent;
        return "VG TUCK";
    }
    out_col = kMuted;
    return first_person ? "1ST PERSON" : "GLIDE";
}

inline void draw_glider_hud(const ImGuiApi& ui, const r10::GliderState& g, bool first_person) {
    if (!g.is_active()) return;
    if (!ui.get_io || !ui.get_main_viewport || !ui.get_fg_drawlist || !ui.add_rect_filled || !ui.add_rect || !ui.add_text) return;

    const auto* io = static_cast<const uint8_t*>(ui.get_io());
    if (!io) return;
    const float sw = *reinterpret_cast<const float*>(io + 0x08u);
    const float sh = *reinterpret_cast<const float*>(io + 0x0Cu);
    if (sw < 320.0f || sh < 200.0f) return;

    void* vp = ui.get_main_viewport();
    if (!vp) return;
    void* dl = ui.get_fg_drawlist(vp);
    if (!dl) return;

    constexpr uint32_t kShadow  = abgr(18, 16, 12, 74);
    constexpr uint32_t kPaper   = abgr(238, 229, 198, 244);
    constexpr uint32_t kPaperHi = abgr(248, 242, 220, 180);
    constexpr uint32_t kInk     = abgr(38, 34, 28, 255);
    constexpr uint32_t kMuted   = abgr(92, 84, 70, 255);
    constexpr uint32_t kAccent  = abgr(212, 82, 24, 255);
    constexpr uint32_t kLift    = abgr(26, 128, 72, 255);
    constexpr uint32_t kWarn    = abgr(198, 42, 28, 255);

    const float raw_fs = ui.font_size ? ui.font_size() : 18.0f;
    const float fs = r10::clampf(raw_fs > 1.0f ? raw_fs : 18.0f, 12.0f, 48.0f);
    const float res_cap = r10::clampf(sh / 720.0f, 0.85f, 2.50f) * 1.35f;
    const float ui_s = r10::clampf(fs / 18.0f, 0.70f, r10::minf(2.50f, res_cap));
    const float line_h = r10::maxf(fs * 1.12f, measure_text(ui, "Ay", fs).y);
    const float pad_x = 14.0f * ui_s;
    const float pad_y = 10.0f * ui_s;
    const float row_gap = 4.0f * ui_s;
    const float sep_gap = 8.0f * ui_s;
    const float col_gap = 18.0f * ui_s;
    const float margin = 20.0f * ui_s;

    // Keep bottom-left card clear of Dirt Town's bottom-center 8-slot tool hotbar from 100% to 200% UI scale.
    const float hotbar_w = r10::minf(sw * 0.46f, 520.0f * ui_s);
    const float hotbar_left = (sw - hotbar_w) * 0.5f;
    const float max_card_w = r10::maxf(200.0f * ui_s, hotbar_left - margin - 12.0f * ui_s);
    const float max_inner_w = r10::maxf(120.0f * ui_s, max_card_w - pad_x * 2.0f);

    const char* title = "RIDGE 10";
    uint32_t badge_col = kMuted;
    const char* badge = select_flight_badge(g, first_person, badge_col);

    // Row 1: Airspeed + AGL
    const int32_t kmh = static_cast<int32_t>(r10::clampf(g.airspeed_mps * 3.6f, 0.0f, 999.0f) + 0.5f);
    const int32_t agl = static_cast<int32_t>(r10::clampf(g.agl_m, 0.0f, 9999.0f) + 0.5f);
    StrBuf r1_l, r1_r;
    r1_l.clear(); r1_l.puts("SPD "); r1_l.put_int(kmh); r1_l.puts(" km/h");
    r1_r.clear(); r1_r.puts("AGL "); r1_r.put_int(agl); r1_r.puts(" m");
    Vec2 sz_r1_l = measure_text(ui, r1_l.data, fs);
    Vec2 sz_r1_r = measure_text(ui, r1_r.data, fs);
    if (sz_r1_l.x + col_gap + sz_r1_r.x > max_inner_w) {
        r1_l.clear(); r1_l.put_int(kmh); r1_l.puts(" km/h");
        r1_r.clear(); r1_r.put_int(agl); r1_r.puts("m AGL");
        sz_r1_l = measure_text(ui, r1_l.data, fs);
        sz_r1_r = measure_text(ui, r1_r.data, fs);
    }

    // Row 2: Compass Heading + Glide Ratio (or CLIMB when rising)
    const int32_t hdg = heading_deg_int(g.yaw);
    const bool climbing = (g.vertical_speed_mps >= 0.05f);
    StrBuf r2_l, r2_r;
    r2_l.clear(); r2_l.puts("HDG "); r2_l.put_u3(hdg); r2_l.puts("\xC2\xB0");
    r2_r.clear();
    if (climbing) {
        r2_r.puts("CLIMB");
    } else {
        r2_r.puts("L/D ");
        r2_r.put_1dp(r10::clampf(g.glide_ratio, 0.0f, 99.9f));
    }
    const uint32_t ld_col = climbing ? kLift : kInk;
    const Vec2 sz_r2_l = measure_text(ui, r2_l.data, fs);
    const Vec2 sz_r2_r = measure_text(ui, r2_r.data, fs);

    // Row 3: Variometer + Ambient Wind (compass octant + m/s)
    const int32_t wind_i = static_cast<int32_t>(r10::clampf(g.wind_speed_mps, 0.0f, 99.0f) + 0.5f);
    const bool has_wind = (g.wind_speed_mps >= 0.15f && wind_i > 0);
    const char* wind_oct = compass_octant(g.wind_dir_deg);
    StrBuf r3_l, r3_r;
    r3_l.clear(); r3_l.puts("VARIO "); r3_l.put_signed_1dp(g.vertical_speed_mps); r3_l.puts(" m/s");
    r3_r.clear();
    if (has_wind) {
        r3_r.puts(wind_oct); r3_r.put(' '); r3_r.put_int(wind_i); r3_r.puts(" m/s");
    } else {
        r3_r.puts("WIND CALM");
    }
    Vec2 sz_r3_l = measure_text(ui, r3_l.data, fs);
    Vec2 sz_r3_r = measure_text(ui, r3_r.data, fs);
    if (sz_r3_l.x + col_gap + sz_r3_r.x > max_inner_w) {
        r3_l.clear(); r3_l.puts("VAR "); r3_l.put_signed_1dp(g.vertical_speed_mps);
        r3_r.clear();
        if (has_wind) {
            r3_r.puts(wind_oct); r3_r.put(' '); r3_r.put_int(wind_i); r3_r.puts("m/s");
        } else {
            r3_r.puts("CALM");
        }
        sz_r3_l = measure_text(ui, r3_l.data, fs);
        sz_r3_r = measure_text(ui, r3_r.data, fs);
    }
    const uint32_t vario_col = (g.vertical_speed_mps > 0.15f) ? kLift : ((g.vertical_speed_mps < -3.8f) ? kWarn : kInk);

    const char* hint_full    = "Move: Steer/Pitch  |  [C] Cam  |  [Jump] Stow";
    const char* hint_compact = "Steer/Pitch  [C] Cam  [Jump] Stow";
    const char* hint_tiny    = "[C] Cam  [Jump] Stow";

    const Vec2 sz_title = measure_text(ui, title, fs);
    const Vec2 sz_badge = measure_text(ui, badge, fs);

    const char* hint = hint_full;
    Vec2 sz_hint = measure_text(ui, hint, fs);
    if (sz_hint.x > max_inner_w) {
        hint = hint_compact;
        sz_hint = measure_text(ui, hint, fs);
        if (sz_hint.x > max_inner_w) {
            hint = hint_tiny;
            sz_hint = measure_text(ui, hint, fs);
        }
    }

    float content_w = sz_title.x + col_gap + sz_badge.x;
    content_w = r10::maxf(content_w, sz_r1_l.x + col_gap + sz_r1_r.x);
    content_w = r10::maxf(content_w, sz_r2_l.x + col_gap + sz_r2_r.x);
    content_w = r10::maxf(content_w, sz_r3_l.x + col_gap + sz_r3_r.x);
    content_w = r10::maxf(content_w, sz_hint.x);
    const float card_w = r10::minf(sw - margin * 2.0f, content_w + pad_x * 2.0f);
    const float card_h = pad_y * 2.0f + line_h * 5.0f + row_gap * 3.0f + sep_gap;

    // Bottom-left paper tag (mirrors Dirt Town's bottom-right Balance tag without overlapping hotbar)
    const float x = margin;
    const float y = r10::maxf(margin, sh - card_h - margin);
    const float rnd = 4.0f * ui_s;
    const float border_t = r10::maxf(1.25f, 1.5f * ui_s);

    ui.add_rect_filled(dl, {x + 3.0f * ui_s, y + 4.0f * ui_s}, {x + card_w + 3.0f * ui_s, y + card_h + 4.0f * ui_s}, kShadow, rnd, 0);
    ui.add_rect_filled(dl, {x, y}, {x + card_w, y + card_h}, kPaper, rnd, 0);
    if (ui.add_line) {
        ui.add_line(dl, {x + 1.5f, y + 1.5f}, {x + card_w - 1.5f, y + 1.5f}, kPaperHi, 1.0f);
    }
    ui.add_rect(dl, {x, y}, {x + card_w, y + card_h}, (g.stall_factor > 0.45f) ? kWarn : kInk, rnd, border_t, 0);

    auto right_col_x = [&](float left_w, float right_w) -> float {
        return r10::maxf(x + pad_x + left_w + 6.0f * ui_s, x + card_w - pad_x - right_w);
    };

    float cy = y + pad_y;
    ui.add_text(dl, {x + pad_x, cy}, kAccent, title, nullptr);
    ui.add_text(dl, {right_col_x(sz_title.x, sz_badge.x), cy}, badge_col, badge, nullptr);
    cy += line_h + sep_gap * 0.5f;

    if (ui.add_line) {
        ui.add_line(dl, {x + pad_x, cy}, {x + card_w - pad_x, cy}, abgr(38, 34, 28, 65), r10::maxf(1.0f, 1.0f * ui_s));
    }
    cy += sep_gap * 0.5f;

    ui.add_text(dl, {x + pad_x, cy}, kInk, r1_l.data, nullptr);
    ui.add_text(dl, {right_col_x(sz_r1_l.x, sz_r1_r.x), cy}, kInk, r1_r.data, nullptr);
    cy += line_h + row_gap;

    ui.add_text(dl, {x + pad_x, cy}, kInk, r2_l.data, nullptr);
    ui.add_text(dl, {right_col_x(sz_r2_l.x, sz_r2_r.x), cy}, ld_col, r2_r.data, nullptr);
    cy += line_h + row_gap;

    ui.add_text(dl, {x + pad_x, cy}, vario_col, r3_l.data, nullptr);
    ui.add_text(dl, {right_col_x(sz_r3_l.x, sz_r3_r.x), cy}, kMuted, r3_r.data, nullptr);
    cy += line_h + row_gap;

    ui.add_text(dl, {x + pad_x, cy}, kMuted, hint, nullptr);
}

// Vanilla-matched airborne prompt pill centered cleanly above the bottom-center tool hotbar.
inline void draw_glider_deploy_prompt(const ImGuiApi& ui, float agl_m) {
    if (!ui.get_io || !ui.get_main_viewport || !ui.get_fg_drawlist || !ui.add_rect_filled || !ui.add_rect || !ui.add_text) return;

    const auto* io = static_cast<const uint8_t*>(ui.get_io());
    if (!io) return;
    const float sw = *reinterpret_cast<const float*>(io + 0x08u);
    const float sh = *reinterpret_cast<const float*>(io + 0x0Cu);
    if (sw < 320.0f || sh < 200.0f) return;

    void* vp = ui.get_main_viewport();
    if (!vp) return;
    void* dl = ui.get_fg_drawlist(vp);
    if (!dl) return;

    constexpr uint32_t kShadow  = abgr(18, 16, 12, 72);
    constexpr uint32_t kPaper   = abgr(238, 229, 198, 246);
    constexpr uint32_t kPaperHi = abgr(248, 242, 220, 180);
    constexpr uint32_t kInk     = abgr(38, 34, 28, 255);
    constexpr uint32_t kAccent  = abgr(212, 82, 24, 255);

    const float raw_fs = ui.font_size ? ui.font_size() : 18.0f;
    const float fs = r10::clampf(raw_fs > 1.0f ? raw_fs : 18.0f, 12.0f, 48.0f);
    const float res_cap = r10::clampf(sh / 720.0f, 0.85f, 2.50f) * 1.35f;
    const float ui_s = r10::clampf(fs / 18.0f, 0.70f, r10::minf(2.50f, res_cap));
    const float line_h = r10::maxf(fs * 1.12f, measure_text(ui, "Ay", fs).y);
    const float pad_x = 14.0f * ui_s;
    const float pad_y = 8.0f * ui_s;
    const float margin = 20.0f * ui_s;

    const char* keycap = "Jump";
    StrBuf verb;
    verb.clear();
    verb.puts("Deploy Glider");
    if (r10::isfinite_f(agl_m) && agl_m >= 1.5f) {
        const int32_t agl_i = static_cast<int32_t>(r10::clampf(agl_m, 0.0f, 9999.0f) + 0.5f);
        verb.puts("  |  ");
        verb.put_int(agl_i);
        verb.puts(" m");
    }

    const Vec2 key_sz = measure_text(ui, keycap, fs);
    const Vec2 verb_sz = measure_text(ui, verb.data, fs);
    const float key_gap = 10.0f * ui_s;
    const float kw = r10::maxf(line_h * 1.30f, key_sz.x + 12.0f * ui_s);
    const float bh = line_h + pad_y * 2.0f;
    const float bw = r10::minf(sw - margin * 2.0f, pad_x + kw + key_gap + verb_sz.x + pad_x);
    const float bx = (sw - bw) * 0.5f;
    // Stay well clear of Dirt Town's bottom-center tool hotbar from 100% to 200% UI scale.
    const float hotbar_clear = r10::maxf(138.0f, 92.0f * ui_s + bh);
    const float by = r10::maxf(margin, sh - hotbar_clear);
    const float rnd = 4.0f * ui_s;
    const float border_t = r10::maxf(1.25f, 1.5f * ui_s);

    ui.add_rect_filled(dl, {bx + 3.0f * ui_s, by + 4.0f * ui_s}, {bx + bw + 3.0f * ui_s, by + bh + 4.0f * ui_s}, kShadow, rnd, 0);
    ui.add_rect_filled(dl, {bx, by}, {bx + bw, by + bh}, kPaper, rnd, 0);
    if (ui.add_line) {
        ui.add_line(dl, {bx + 1.5f, by + 1.5f}, {bx + bw - 1.5f, by + 1.5f}, kPaperHi, 1.0f);
    }
    ui.add_rect(dl, {bx, by}, {bx + bw, by + bh}, kInk, rnd, border_t, 0);

    const float kx0 = bx + pad_x;
    const float kbox_pad = r10::maxf(4.0f, pad_y * 0.55f);
    ui.add_rect(dl, {kx0, by + kbox_pad}, {kx0 + kw, by + bh - kbox_pad}, kInk, 2.0f * ui_s, r10::maxf(1.1f, 1.3f * ui_s), 0);
    ui.add_text(dl, {kx0 + (kw - key_sz.x) * 0.5f, by + (bh - key_sz.y) * 0.5f}, kAccent, keycap, nullptr);
    ui.add_text(dl, {kx0 + kw + key_gap, by + (bh - verb_sz.y) * 0.5f}, kInk, verb.data, nullptr);
}

inline void draw_glider_overlay(const ImGuiApi& ui, const r10::GliderState& glider, bool first_person) {
    if (glider.is_active()) {
        draw_glider_hud(ui, glider, first_person);
    } else if (glider.on_foot_deploy_ready) {
        draw_glider_deploy_prompt(ui, glider.ground_clearance_m);
    }
}

} // namespace r10_hud
