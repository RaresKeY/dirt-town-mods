#pragma once
// Dirt Town Utility Helicopter — Minimal Vanilla-Style Paper/Ink HUD
// Matches Dirt Town's cream parchment & charcoal ink cards (Balance / Jobs clipboard),
// leaving the entire center viewport and 1st-person 3D dashboard completely unobstructed.

#include <stddef.h>
#include <stdint.h>

#include "qh400_sim.h"

namespace qh_hud {

#ifdef _WIN32
#define QH_HUD_ABI
#else
#define QH_HUD_ABI __attribute__((ms_abi))
#endif

struct Vec2 {
    float x, y;
};

struct ImGuiApi {
    void* (QH_HUD_ABI *get_io)();
    void* (QH_HUD_ABI *get_main_viewport)();
    void* (QH_HUD_ABI *get_fg_drawlist)(void* viewport);
    void  (QH_HUD_ABI *add_line)(void* dl, const Vec2& p1, const Vec2& p2, uint32_t col, float thickness);
    // Dirt Town ImGui ABI order: (dl, p_min, p_max, col, rounding, thickness, flags)
    void  (QH_HUD_ABI *add_rect)(void* dl, const Vec2& p_min, const Vec2& p_max, uint32_t col, float rounding, float thickness, int flags);
    void  (QH_HUD_ABI *add_rect_filled)(void* dl, const Vec2& p_min, const Vec2& p_max, uint32_t col, float rounding, int flags);
    void  (QH_HUD_ABI *add_text)(void* dl, const Vec2& pos, uint32_t col, const char* text_begin, const char* text_end);

    Vec2  (QH_HUD_ABI *cursor)();
    void  (QH_HUD_ABI *set_cursor)(const Vec2&);
    Vec2  (QH_HUD_ABI *available)();
    void  (QH_HUD_ABI *draw_label)(int, Vec2, const char*, float, int);
    void  (QH_HUD_ABI *set_item_width)(float);
    bool  (QH_HUD_ABI *begin_combo)(const char*, const char*, int);
    void  (QH_HUD_ABI *end_combo)();
    bool  (QH_HUD_ABI *selectable)(const char*, bool, int, const Vec2&);
    void  (QH_HUD_ABI *default_focus)();
    const char* (QH_HUD_ABI *translate)(const char*);
};

inline constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

inline int cstr_len(const char* s) {
    int n = 0;
    while (s && s[n]) ++n;
    return n;
}

struct StrBuf {
    char data[192];
    int len = 0;

    void clear() { len = 0; data[0] = '\0'; }
    void put(char c) {
        if (len < 190) {
            data[len++] = c;
            data[len] = '\0';
        }
    }
    void puts(const char* s) {
        if (!s) return;
        while (*s && len < 190) data[len++] = *s++;
        data[len] = '\0';
    }
    void put_int(int32_t v) {
        if (v < 0) {
            put('-');
            v = -v;
        }
        char tmp[16];
        int n = 0;
        if (v == 0) tmp[n++] = '0';
        while (v > 0 && n < 15) {
            tmp[n++] = static_cast<char>('0' + (v % 10));
            v /= 10;
        }
        while (n > 0) put(tmp[--n]);
    }
};

// Vanilla Dirt Town cream-paper card with subtle drop shadow & crisp dark-ink border
inline void draw_paper_card(const ImGuiApi& ui, void* dl, float x, float y, float w, float h, uint32_t border_col) {
    constexpr uint32_t kShadow = abgr(18, 16, 12, 68);
    constexpr uint32_t kPaper  = abgr(238, 229, 198, 248);
    constexpr uint32_t kPaperHi = abgr(248, 242, 220, 180);

    ui.add_rect_filled(dl, {x + 3.0f, y + 4.0f}, {x + w + 3.0f, y + h + 4.0f}, kShadow, 2.0f, 0);
    ui.add_rect_filled(dl, {x, y}, {x + w, y + h}, kPaper, 2.0f, 0);
    ui.add_line(dl, {x + 1.0f, y + 1.0f}, {x + w - 1.0f, y + 1.0f}, kPaperHi, 1.0f);
    ui.add_rect(dl, {x, y}, {x + w, y + h}, border_col, 2.0f, 1.5f, 0);
}

inline void draw_hud(const ImGuiApi& ui, const qh::HeliState& heli, float dist_to_player) {
    if (!ui.get_io || !ui.get_main_viewport || !ui.get_fg_drawlist || !ui.add_rect_filled || !ui.add_text) return;
    if (!heli.spawned) return;

    const auto* io = static_cast<const uint8_t*>(ui.get_io());
    if (!io) return;
    const float sw = *reinterpret_cast<const float*>(io + 0x08);
    const float sh = *reinterpret_cast<const float*>(io + 0x0C);
    if (sw < 320.0f || sh < 200.0f) return;

    void* vp = ui.get_main_viewport();
    if (!vp) return;
    void* dl = ui.get_fg_drawlist(vp);
    if (!dl) return;

    constexpr uint32_t kInk      = abgr(34, 30, 24, 255);
    constexpr uint32_t kInkMuted = abgr(104, 94, 78, 255);
    constexpr uint32_t kBorder   = abgr(48, 42, 34, 230);
    constexpr uint32_t kRedPen   = abgr(212, 62, 34, 255);
    constexpr uint32_t kRule     = abgr(74, 66, 54, 190);

    // 1) On-foot interaction prompt — single compact Dirt Town paper tag above the tool hotbar
    if (!heli.occupied) {
        if (dist_to_player < 7.5f) {
            const char* label = "F  Enter Helicopter";
            const float bw = static_cast<float>(cstr_len(label)) * 11.2f + 34.0f;
            const float bh = 38.0f;
            const float bx = (sw - bw) * 0.5f;
            const float by = sh - 138.0f;
            draw_paper_card(ui, dl, bx, by, bw, bh, kBorder);
            // Small crisp keycap box around 'F'
            ui.add_rect(dl, {bx + 11.0f, by + 7.0f}, {bx + 33.0f, by + bh - 7.0f}, kBorder, 2.0f, 1.3f, 0);
            ui.add_text(dl, {bx + 17.0f, by + 9.0f}, kInk, "F", nullptr);
            ui.add_text(dl, {bx + 42.0f, by + 9.0f}, kInk, "Enter Helicopter", nullptr);
        }
        return;
    }

    // 2) Minimal bottom-left paper tag (mirrors Dirt Town's bottom-right "Balance" tag;
    //    leaves the entire center viewport and 1st-person 3D dashboard completely clean!)
    StrBuf sb{};
    sb.clear();
    bool show_red_accent = false;
    float spool_frac = -1.0f;

    if (heli.crashed) {
        sb.puts("Crashed  -  Backspace to recover");
        show_red_accent = true;
    } else if (!heli.turbine_running && heli.rotor_nr < 0.08f) {
        sb.puts("Hold W to start   |   H Controls");
    } else if (heli.rotor_nr < 0.86f) {
        sb.puts("Rotor ");
        sb.put_int(static_cast<int32_t>(heli.rotor_nr * 100.0f + 0.5f));
        sb.puts("%   |   Spooling");
        spool_frac = qh::clampf(heli.rotor_nr / 0.88f, 0.0f, 1.0f);
    } else {
        sb.put_int(static_cast<int32_t>(heli.airspeed * 3.6f + 0.5f));
        sb.puts(" km/h   |   ");
        sb.put_int(static_cast<int32_t>(qh::maxf(0.0f, heli.altitude_agl) + 0.5f));
        sb.puts(" m");
        if (heli.low_rpm_warning) {
            sb.puts("   |   LOW RPM");
            show_red_accent = true;
        } else if (heli.hover_trim_active) {
            sb.puts("   |   HOVER");
            show_red_accent = true;
        } else {
            sb.puts("   |   H Help");
        }
    }

    const float tag_w = qh::maxf(240.0f, static_cast<float>(sb.len) * 10.6f + 34.0f);
    const float tag_h = 38.0f;
    const float tx = 24.0f;
    const float ty = sh - tag_h - 18.0f;
    draw_paper_card(ui, dl, tx, ty, tag_w, tag_h, show_red_accent ? kRedPen : kBorder);
    ui.add_text(dl, {tx + 16.0f, ty + 9.0f}, show_red_accent ? kRedPen : kInk, sb.data, nullptr);

    // Signature Dirt Town red-pen underline accent (matches "$16 211" underline on Balance card!)
    if (spool_frac >= 0.0f) {
        float bar_x0 = tx + 14.0f;
        float bar_x1 = tx + tag_w - 14.0f;
        float bar_y = ty + tag_h - 5.0f;
        ui.add_line(dl, {bar_x0, bar_y}, {bar_x1, bar_y}, abgr(188, 178, 152, 220), 2.2f);
        ui.add_line(dl, {bar_x0, bar_y}, {bar_x0 + (bar_x1 - bar_x0) * spool_frac, bar_y}, kRedPen, 2.4f);
    } else if (show_red_accent) {
        ui.add_line(dl, {tx + 14.0f, ty + tag_h - 5.0f}, {tx + tag_w - 14.0f, ty + tag_h - 5.0f}, kRedPen, 2.2f);
    }

    // 3) Optional [H] Controls Clipboard Note (HIDDEN by default — crisp Dirt Town paper card!)
    if (heli.help_open) {
        const float cw = 420.0f;
        const float ch = 224.0f;
        const float cx0 = 24.0f;
        const float cy0 = 76.0f;
        draw_paper_card(ui, dl, cx0, cy0, cw, ch, kBorder);

        ui.add_text(dl, {cx0 + 16.0f, cy0 + 11.0f}, kInk, "Helicopter Controls", nullptr);
        ui.add_text(dl, {cx0 + cw - 92.0f, cy0 + 11.0f}, kInkMuted, "[H] Hide", nullptr);
        ui.add_line(dl, {cx0 + 14.0f, cy0 + 36.0f}, {cx0 + cw - 14.0f, cy0 + 36.0f}, kRule, 1.4f);

        float ly = cy0 + 44.0f;
        auto row = [&](const char* key, const char* desc) {
            ui.add_text(dl, {cx0 + 16.0f, ly}, kInk, key, nullptr);
            ui.add_text(dl, {cx0 + 148.0f, ly}, kInkMuted, desc, nullptr);
            ly += 22.0f;
        };

        if (heli.layout == qh::ControlLayout::ClassicWasd) {
            row("W S A D",     "Tilt & fly");
            row("Shift / Ctrl","Lift up / down");
            row("Q / E",       "Turn left / right");
        } else if (heli.layout == qh::ControlLayout::FarmSimMouse) {
            row("W / S",       "Lift up / down");
            row("A / D",       "Turn left / right");
            row("Mouse",       "Tilt & fly (RMB look)");
        } else {
            row("W / S",       "Lift up / down");
            row("A / D",       "Turn left / right");
            row("Arrows / LMB","Tilt & fly");
        }
        row("Space / J",   "Hover hold");
        row("C / V",       "Cab view / center cam");
        row("L / O / F",   "Lights / doors / exit");
        row("Tab / F7",    "Control mode / summon");
    }
}

} // namespace qh_hud
