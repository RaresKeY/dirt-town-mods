#pragma once
// RIDGE 10 Hang Glider — Vanilla-Matched Paper/Ink Flight Instrument HUD & Mod Settings Helpers.

#include "r10_flight.h"
#include "r10_math.h"
#include <stddef.h>
#include <stdint.h>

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
    bool  (R10_HUD_ABI *paper_button)(const char*, uint32_t, uint8_t, float, const char*);
    Vec2  (R10_HUD_ABI *calc_text_size)(const char*, const char*, bool, float);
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
    void put_signed_1dp(float v) {
        if (v >= 0.05f) put('+');
        else if (v <= -0.05f) { put('-'); v = -v; }
        const int32_t tenths = static_cast<int32_t>(r10::absf(v) * 10.0f + 0.5f);
        put_int(tenths / 10);
        put('.');
        put(static_cast<char>('0' + (tenths % 10)));
    }
};

inline Vec2 measure_text(const ImGuiApi& ui, const char* s, float fs) {
    if (!s || !s[0]) return {0.0f, fs};
    if (ui.calc_text_size) {
        const Vec2 sz = ui.calc_text_size(s, nullptr, true, -1.0f);
        if (sz.x > 0.0f && sz.y > 0.0f) return sz;
    }
    int n = 0;
    while (s[n]) ++n;
    return {static_cast<float>(n) * fs * 0.58f, fs * 1.15f};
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

    constexpr uint32_t kShadow = abgr(18, 16, 12, 74);
    constexpr uint32_t kPaper  = abgr(238, 229, 198, 244);
    constexpr uint32_t kInk    = abgr(38, 34, 28, 255);
    constexpr uint32_t kMuted  = abgr(92, 84, 70, 255);
    constexpr uint32_t kAccent = abgr(212, 82, 24, 255);
    constexpr uint32_t kLift   = abgr(26, 128, 72, 255);
    constexpr uint32_t kWarn   = abgr(198, 42, 28, 255);

    const float raw_fs = ui.font_size ? ui.font_size() : 18.0f;
    const float fs = r10::clampf(raw_fs > 1.0f ? raw_fs : 18.0f, 12.0f, 48.0f);
    const float res_cap = r10::clampf(sh / 720.0f, 0.85f, 2.50f) * 1.35f;
    const float ui_s = r10::clampf(fs / 18.0f, 0.70f, r10::minf(2.50f, res_cap));
    const float line_h = r10::maxf(fs * 1.12f, measure_text(ui, "Ay", fs).y);
    const float pad_x = 14.0f * ui_s;
    const float pad_y = 10.0f * ui_s;
    const float row_gap = 4.0f * ui_s;
    const float sep_gap = 8.0f * ui_s;
    const float margin = 20.0f * ui_s;

    // Keep bottom-left card clear of Dirt Town's bottom-center 8-slot tool hotbar at all resolutions/scales.
    const float hotbar_w = r10::minf(sw * 0.46f, 520.0f * ui_s);
    const float hotbar_left = (sw - hotbar_w) * 0.5f;
    const float max_card_w = r10::maxf(200.0f * ui_s, hotbar_left - margin - 12.0f * ui_s);

    const char* title = "RIDGE 10";
    const char* badge = nullptr;
    uint32_t badge_col = kMuted;
    if (g.stall_factor > 0.45f) { badge = "STALL"; badge_col = kWarn; }
    else if (g.flare_factor > 0.25f) { badge = "FLARE"; badge_col = kLift; }
    else if (g.ridge_lift_mps + g.thermal_lift_mps > 0.75f) { badge = "LIFT"; badge_col = kLift; }
    else { badge = first_person ? "1ST PERSON" : "GLIDE"; }

    StrBuf row1;
    const int32_t kmh = static_cast<int32_t>(g.airspeed_mps * 3.6f + 0.5f);
    const int32_t agl = static_cast<int32_t>(g.agl_m + 0.5f);
    row1.clear();
    row1.puts("SPD "); row1.put_int(kmh); row1.puts(" km/h  |  AGL "); row1.put_int(agl); row1.puts(" m");

    StrBuf row2;
    row2.clear();
    row2.puts("VARIO "); row2.put_signed_1dp(g.vertical_speed_mps); row2.puts(" m/s");
    const uint32_t vario_col = (g.vertical_speed_mps > 0.15f) ? kLift : ((g.vertical_speed_mps < -3.8f) ? kWarn : kInk);

    const char* hint_full    = "Move: Steer/Pitch  |  [C] Cam  |  [Jump] Stow";
    const char* hint_compact = "Steer/Pitch  [C] Cam  [Jump] Stow";
    const char* hint_tiny    = "[C] Cam  [Jump] Stow";

    const Vec2 sz_title = measure_text(ui, title, fs);
    const Vec2 sz_badge = measure_text(ui, badge, fs);
    const Vec2 sz_r1    = measure_text(ui, row1.data, fs);
    const Vec2 sz_r2    = measure_text(ui, row2.data, fs);

    const float max_inner_w = r10::maxf(120.0f * ui_s, max_card_w - pad_x * 2.0f);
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

    float content_w = sz_title.x + 24.0f * ui_s + sz_badge.x;
    content_w = r10::maxf(content_w, sz_r1.x);
    content_w = r10::maxf(content_w, sz_r2.x);
    content_w = r10::maxf(content_w, sz_hint.x);
    const float card_w = r10::minf(sw - margin * 2.0f, content_w + pad_x * 2.0f);
    const float card_h = pad_y * 2.0f + line_h * 4.0f + row_gap * 2.0f + sep_gap;

    // Bottom-left paper tag (mirrors Dirt Town's bottom-right Balance tag without overlapping hotbar)
    const float x = margin;
    const float y = r10::maxf(margin, sh - card_h - margin);
    const float rnd = 4.0f * ui_s;
    const float border_t = r10::maxf(1.25f, 1.5f * ui_s);

    ui.add_rect_filled(dl, {x + 3.0f * ui_s, y + 4.0f * ui_s}, {x + card_w + 3.0f * ui_s, y + card_h + 4.0f * ui_s}, kShadow, rnd, 0);
    ui.add_rect_filled(dl, {x, y}, {x + card_w, y + card_h}, kPaper, rnd, 0);
    ui.add_rect(dl, {x, y}, {x + card_w, y + card_h}, (g.stall_factor > 0.45f) ? kWarn : kInk, rnd, border_t, 0);

    float cy = y + pad_y;
    ui.add_text(dl, {x + pad_x, cy}, kAccent, title, nullptr);
    ui.add_text(dl, {x + card_w - pad_x - sz_badge.x, cy}, badge_col, badge, nullptr);
    cy += line_h + sep_gap * 0.5f;

    if (ui.add_line) {
        ui.add_line(dl, {x + pad_x, cy}, {x + card_w - pad_x, cy}, abgr(38, 34, 28, 65), r10::maxf(1.0f, 1.0f * ui_s));
    }
    cy += sep_gap * 0.5f;

    ui.add_text(dl, {x + pad_x, cy}, kInk, row1.data, nullptr);
    cy += line_h + row_gap;
    ui.add_text(dl, {x + pad_x, cy}, vario_col, row2.data, nullptr);
    cy += line_h + row_gap;
    ui.add_text(dl, {x + pad_x, cy}, kMuted, hint, nullptr);
}

} // namespace r10_hud
