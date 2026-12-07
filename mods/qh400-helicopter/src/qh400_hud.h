#pragma once
// Quartz QH-400 Utility Helicopter — Native ImGui HUD, Boarding Prompt & Settings Row
// Sized cleanly for Dirt Town's 100%-150% UI scale without overlapping stock HUD elements.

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
    // CRITICAL Dirt Town ImGui ABI order: (dl, p_min, p_max, col, rounding, thickness, flags)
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
    char data[256];
    int len = 0;

    void clear() { len = 0; data[0] = '\0'; }
    void put(char c) {
        if (len < 254) {
            data[len++] = c;
            data[len] = '\0';
        }
    }
    void puts(const char* s) {
        if (!s) return;
        while (*s && len < 254) data[len++] = *s++;
        data[len] = '\0';
    }
    void put_int(int32_t v, bool plus_sign = false) {
        if (v < 0) {
            put('-');
            v = -v;
        } else if (plus_sign) {
            put('+');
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
    void put_fixed1(float f, bool plus_sign = false) {
        if (f < 0.0f) {
            put('-');
            f = -f;
        } else if (plus_sign) {
            put('+');
        }
        int32_t scaled = static_cast<int32_t>(f * 10.0f + 0.5f);
        put_int(scaled / 10, false);
        put('.');
        put(static_cast<char>('0' + (scaled % 10)));
    }
};

// Draws a cleanly auto-sized status pill and advances x past it
inline void draw_pill(const ImGuiApi& ui, void* dl, float& x, float y, float h,
                      uint32_t bg, uint32_t border, uint32_t fg, const char* text) {
    float w = static_cast<float>(cstr_len(text)) * 11.8f + 22.0f;
    ui.add_rect_filled(dl, {x, y}, {x + w, y + h}, bg, 5.0f, 0);
    ui.add_rect(dl, {x, y}, {x + w, y + h}, border, 5.0f, 1.2f, 0);
    ui.add_text(dl, {x + 11.0f, y + 3.0f}, fg, text, nullptr);
    x += w + 8.0f;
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

    constexpr uint32_t kBg = abgr(18, 22, 27, 222);
    constexpr uint32_t kBgDark = abgr(12, 15, 19, 236);
    constexpr uint32_t kBorder = abgr(82, 96, 114, 230);
    constexpr uint32_t kAmber = abgr(246, 184, 56, 255);
    constexpr uint32_t kGreen = abgr(92, 224, 134, 255);
    constexpr uint32_t kCyan = abgr(98, 212, 246, 255);
    constexpr uint32_t kRed = abgr(248, 82, 70, 255);
    constexpr uint32_t kWhite = abgr(240, 244, 248, 255);
    constexpr uint32_t kMuted = abgr(178, 190, 204, 255);

    // 1) On-foot boarding / summon prompt (positioned cleanly ABOVE Dirt Town's bottom hotbar!)
    if (!heli.occupied) {
        if (dist_to_player < 7.5f) {
            const float bw = 640.0f;
            const float bh = 42.0f;
            const float bx = (sw - bw) * 0.5f;
            const float by = sh - 148.0f;
            ui.add_rect_filled(dl, {bx, by}, {bx + bw, by + bh}, kBg, 7.0f, 0);
            ui.add_rect(dl, {bx, by}, {bx + bw, by + bh}, kAmber, 7.0f, 1.6f, 0);
            ui.add_text(dl, {bx + 18.0f, by + 11.0f}, kWhite,
                        "[F] Board Quartz QH-400   |   [O] Doors   |   [F7] Summon", nullptr);
        }
        return;
    }

    // 2) Active flight deck bottom strip (centered cleanly clear of bottom-right Balance box!)
    const float bar_w = 970.0f;
    const float bar_h = 104.0f;
    const float bx = (sw - bar_w) * 0.5f;
    const float by = sh - bar_h - 18.0f;

    ui.add_rect_filled(dl, {bx, by}, {bx + bar_w, by + bar_h}, kBg, 9.0f, 0);
    ui.add_rect(dl, {bx, by}, {bx + bar_w, by + bar_h}, heli.low_rpm_warning ? kRed : kBorder, 9.0f, 1.6f, 0);

    // Left: Virtual Cyclic Stick Box
    const float sc = 72.0f;
    const float sx = bx + 16.0f;
    const float sy = by + 16.0f;
    ui.add_rect_filled(dl, {sx, sy}, {sx + sc, sy + sc}, kBgDark, 5.0f, 0);
    ui.add_rect(dl, {sx, sy}, {sx + sc, sy + sc}, kBorder, 5.0f, 1.2f, 0);
    const float cx = sx + sc * 0.5f;
    const float cy = sy + sc * 0.5f;
    ui.add_line(dl, {sx + 5.0f, cy}, {sx + sc - 5.0f, cy}, abgr(64, 74, 86, 150), 1.0f);
    ui.add_line(dl, {cx, sy + 5.0f}, {cx, sy + sc - 5.0f}, abgr(64, 74, 86, 150), 1.0f);
    const float px = cx + heli.cyclic_roll * (sc * 0.42f);
    const float py = cy + heli.cyclic_pitch * (sc * 0.42f);
    ui.add_line(dl, {cx, cy}, {px, py}, kAmber, 1.8f);
    ui.add_rect_filled(dl, {px - 4.0f, py - 4.0f}, {px + 4.0f, py + 4.0f}, kAmber, 2.0f, 0);

    // Collective vertical gauge bar right next to cyclic
    const float col_x = sx + sc + 12.0f;
    const float col_w = 14.0f;
    ui.add_rect_filled(dl, {col_x, sy}, {col_x + col_w, sy + sc}, kBgDark, 3.0f, 0);
    float col_h = sc * qh::clampf(heli.collective, 0.0f, 1.0f);
    if (col_h > 2.0f) {
        ui.add_rect_filled(dl, {col_x + 2.0f, sy + sc - col_h}, {col_x + col_w - 2.0f, sy + sc - 2.0f}, kCyan, 2.0f, 0);
    }
    ui.add_rect(dl, {col_x, sy}, {col_x + col_w, sy + sc}, kBorder, 3.0f, 1.2f, 0);

    const float text_x = col_x + col_w + 18.0f;

    // Row 1: Primary flight telemetry tape
    StrBuf sb{};
    sb.clear();
    sb.puts("NR ");
    sb.put_int(static_cast<int32_t>(heli.rotor_nr * 100.0f + 0.5f));
    sb.puts("%   COL ");
    sb.put_int(static_cast<int32_t>(heli.collective * 100.0f + 0.5f));
    sb.puts("%   IAS ");
    sb.put_int(static_cast<int32_t>(heli.airspeed * 3.6f + 0.5f));
    sb.puts(" km/h   AGL ");
    sb.put_fixed1(qh::maxf(0.0f, heli.altitude_agl));
    sb.puts(" m   V/S ");
    sb.put_fixed1(heli.climb_rate, true);
    sb.puts(" m/s   TRQ ");
    sb.put_int(static_cast<int32_t>(heli.torque_pct + 0.5f));
    sb.puts("%");

    uint32_t tape_col = heli.low_rpm_warning ? kRed : (heli.rotor_nr >= 0.90f ? kGreen : kAmber);
    ui.add_text(dl, {text_x, by + 13.0f}, tape_col, sb.data, nullptr);

    // Row 2: Auto-spaced status pills (zero overlap at any UI scale!)
    float pill_x = text_x;
    float pill_y = by + 40.0f;
    const float ph = 25.0f;

    draw_pill(ui, dl, pill_x, pill_y, ph, abgr(34, 48, 66, 240), kCyan, kCyan, qh::layout_name(heli.layout));
    draw_pill(ui, dl, pill_x, pill_y, ph,
              heli.sas_enabled ? abgr(24, 54, 38, 240) : abgr(68, 42, 20, 240),
              heli.sas_enabled ? kGreen : kAmber,
              heli.sas_enabled ? kGreen : kAmber,
              heli.sas_enabled ? "SAS" : "FLOAT");
    if (heli.hover_trim_active) {
        draw_pill(ui, dl, pill_x, pill_y, ph, abgr(22, 58, 72, 244), kCyan, kCyan, "HOVER");
    }
    if (heli.landing_lights) {
        draw_pill(ui, dl, pill_x, pill_y, ph, abgr(68, 56, 20, 240), kAmber, kAmber, "LAMPS");
    }
    if (heli.doors_open) {
        draw_pill(ui, dl, pill_x, pill_y, ph, abgr(58, 42, 24, 240), kAmber, kAmber, "DOORS");
    }
    if (heli.wipers_on) {
        draw_pill(ui, dl, pill_x, pill_y, ph, abgr(32, 46, 56, 240), kWhite, kWhite, "WIPER");
    }
    if (heli.rotor_brake) {
        draw_pill(ui, dl, pill_x, pill_y, ph, abgr(72, 24, 24, 244), kRed, kRed, "BRAKE");
    }
    draw_pill(ui, dl, pill_x, pill_y, ph, kBgDark, kBorder, kMuted, heli.cab_camera ? "CAB" : "CHASE");

    // Row 3: Compact contextual hint (guaranteed to fit comfortably inside bar_w)
    const char* hint = nullptr;
    if (heli.crashed) {
        hint = heli.crash_reason ? heli.crash_reason : "CRASHED — Press [Backspace] to recover QH-400";
    } else if (!heli.turbine_running && heli.rotor_nr < 0.08f) {
        hint = "[I] Ignite Turbines (or hold [W])  |  [Tab] Layout  |  [H] Controls  |  [F] Exit";
    } else if (heli.rotor_nr < 0.85f) {
        hint = "Spooling 4-blade rotor... Wait for NR > 88% to lift  |  [C] Cab  |  [H] Controls";
    } else {
        hint = "[Space/J] Hover Lock  |  [N] SAS/Float  |  [C] Cab  |  [L] Lamps  |  [Tab] Layout  |  [H] Help";
    }
    ui.add_text(dl, {text_x, by + 73.0f}, heli.crashed ? kRed : kMuted, hint, nullptr);

    // 3) Toggleable [H] Dirt Town Controls Reference Card — TOP-LEFT below "Debug dump F8"
    //    (completely clear of Dirt Town's top-right mission clipboard!)
    if (heli.help_open) {
        const float cw = 648.0f;
        const float ch = 312.0f;
        const float cx0 = 24.0f;
        const float cy0 = 76.0f;
        ui.add_rect_filled(dl, {cx0, cy0}, {cx0 + cw, cy0 + ch}, kBgDark, 8.0f, 0);
        ui.add_rect(dl, {cx0, cy0}, {cx0 + cw, cy0 + ch}, kAmber, 8.0f, 1.6f, 0);

        float ty = cy0 + 14.0f;
        auto line = [&](uint32_t col, const char* txt) {
            ui.add_text(dl, {cx0 + 16.0f, ty}, col, txt, nullptr);
            ty += 22.0f;
        };
        line(kAmber, "QUARTZ QH-400 UTILITY HELICOPTER   [H] Hide");
        ty += 4.0f;
        if (heli.layout == qh::ControlLayout::DualHand) {
            line(kCyan,  "Layout: Dirt Town Dual-Hand (Excavator Mode-2)  [Tab]");
            line(kWhite, "  W / S          Collective Up / Down (Lift)");
            line(kWhite, "  A / D          Anti-Torque Yaw Slew Left / Right");
            line(kWhite, "  Arrow Keys     Cyclic Pitch & Roll (or LMB + Mouse)");
            line(kWhite, "  Mouse / Wheel  Orbit Camera / Chase Zoom");
        } else if (heli.layout == qh::ControlLayout::FarmSimMouse) {
            line(kCyan,  "Layout: Farm-Sim Mouse-Cyclic  [Tab]");
            line(kWhite, "  W / S          Collective Up / Down (Lift)");
            line(kWhite, "  A / D          Anti-Torque Yaw Slew Left / Right");
            line(kWhite, "  Mouse          Virtual Cyclic Stick (RMB = Orbit)");
            line(kWhite, "  Wheel / V      Chase Zoom / Snap Camera Behind");
        } else {
            line(kCyan,  "Layout: Classic WASD Flight  [Tab]");
            line(kWhite, "  W / S / A / D  Cyclic Pitch & Roll");
            line(kWhite, "  Shift / Ctrl   Collective Up / Down (or Up / Down)");
            line(kWhite, "  Q / E          Yaw Pedals Left / Right");
            line(kWhite, "  Mouse / Wheel  Orbit Camera / Chase Zoom");
        }
        ty += 6.0f;
        line(kMuted, "Universal Dirt Town Flight Controls:");
        line(kWhite, "  F  Board / Exit      I  Turbine Ignition   B  Brake");
        line(kWhite, "  Space / J  Hold Grade Hover Lock           N  SAS/Float");
        line(kWhite, "  C  Chase / Pilot Cab   V  Snap Behind      L  Searchlights");
        line(kWhite, "  O  Crew Doors        P  Wipers             F7 Summon");
        line(kMuted, "  Gamepad: Mode-2 Sticks + RT/LT Lift + D-Pad Orbit");
    }
}

} // namespace qh_hud
