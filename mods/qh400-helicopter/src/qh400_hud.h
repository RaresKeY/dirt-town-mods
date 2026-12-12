#pragma once
// Dirt Town Utility Helicopter — Minimal Vanilla-Style Paper/Ink HUD
// Matches Dirt Town's cream parchment & charcoal ink cards (Balance / Jobs clipboard),
// leaving the entire center viewport and 1st-person 3D dashboard completely unobstructed.

#include <stddef.h>
#include <stdint.h>

#include "dt_paper_button.h"

#include "qh400_sim.h"

namespace qh_hud {

#ifdef _WIN32
#define QH_HUD_ABI
#else
#define QH_HUD_ABI __attribute__((ms_abi))
#endif

inline int cstr_len(const char* s) {
    int n = 0;
    while (s && s[n]) ++n;
    return n;
}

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

    void* (QH_HUD_ABI *get_window_drawlist)();
    void  (QH_HUD_ABI *same_line)(float offset_from_start_x, float spacing);
    float (QH_HUD_ABI *font_size)();
    void  (QH_HUD_ABI *push_id)(const char*);
    void  (QH_HUD_ABI *pop_id)();
    void  (QH_HUD_ABI *dummy)(const Vec2&);
    DtPaperButton paper_button;
    void  (QH_HUD_ABI *header)(const char*, float, const char*, uint32_t, float, uint32_t);
    bool  (QH_HUD_ABI *checkbox)(const char*, bool*);
    Vec2  (QH_HUD_ABI *calc_text_size)(const char*, const char*, bool, float);
};

inline int visible_cstr_len(const char* s) {
    int n = 0;
    while (s && s[n]) {
        if (s[n] == '#' && s[n + 1] == '#') break;
        ++n;
    }
    return n;
}

inline Vec2 measure_text(const ImGuiApi& ui, const char* txt, float fs) {
    if (!txt || !txt[0]) return {0.0f, fs};
    if (ui.calc_text_size) {
        Vec2 s = ui.calc_text_size(txt, nullptr, true, -1.0f);
        if (s.x > 0.0f && s.y > 0.0f) return s;
    }
    return {static_cast<float>(visible_cstr_len(txt)) * fs * 0.56f, fs * 1.15f};
}

inline constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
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
    void put_fixed1_signed(float v) {
        const int32_t tenths = static_cast<int32_t>(v >= 0.0f ? (v * 10.0f + 0.5f) : (v * 10.0f - 0.5f));
        if (tenths > 0) put('+');
        else if (tenths < 0) put('-');
        const int32_t mag = (tenths < 0) ? -tenths : tenths;
        put_int(mag / 10);
        put('.');
        put(static_cast<char>('0' + (mag % 10)));
    }
    void put_hdg3(int32_t deg) {
        int32_t d = deg % 360;
        if (d < 0) d += 360;
        put(static_cast<char>('0' + ((d / 100) % 10)));
        put(static_cast<char>('0' + ((d / 10) % 10)));
        put(static_cast<char>('0' + (d % 10)));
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

inline void draw_hud(const ImGuiApi& ui, const qh::HeliState* state, const qh::HeliBindings& bindings,
                     float dist_to_player, int32_t board_seat_hint = 0, const char* notice = nullptr) {
    if (!ui.get_io || !ui.get_main_viewport || !ui.get_fg_drawlist || !ui.add_rect_filled || !ui.add_text) return;
    if (!notice && (!state || !state->spawned)) return;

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

    const float fs = ui.font_size ? qh::maxf(12.0f, ui.font_size()) : 18.0f;
    const float ui_s = qh::clampf(fs / 18.0f, 0.75f, 2.5f);
    const float line_h = qh::maxf(fs, measure_text(ui, "Ay", fs).y);
    const float pad_x = 14.0f * ui_s;
    const float pad_y = 8.0f * ui_s;
    const float card_h = line_h + pad_y * 2.0f;
    const float margin = 22.0f * ui_s;
    const float max_card_w = qh::maxf(240.0f * ui_s, (sw - qh::minf(sw * 0.46f, 520.0f * ui_s)) * 0.5f - margin - 12.0f * ui_s);
    (void)max_card_w;

    if (notice) {
        const Vec2 size = measure_text(ui, notice, fs);
        const float width = size.x + 2.0f * pad_x;
        const float x = (sw - width) * 0.5f;
        const float y = qh::maxf(margin, sh - qh::maxf(138.0f, 92.0f * ui_s + card_h));
        draw_paper_card(ui, dl, x, y, width, card_h, kRedPen);
        ui.add_text(dl, {x + pad_x, y + pad_y}, kInk, notice, nullptr);
        return;
    }
    const auto& heli = *state;
    // 1) On-foot interaction prompt — single compact Dirt Town paper tag above the tool hotbar
    if (!heli.occupied) {
        if (dist_to_player < 4.2f) {
            char keycap[24]{};
            bindings.format_primary_kb(qh::ActBoardExit, keycap, sizeof(keycap));
            const Vec2 key_sz = measure_text(ui, keycap, fs);
            StrBuf verb_sb{};
            verb_sb.clear();
            float fuel_bar = -1.0f;
            if (heli.refueling) {
                verb_sb.puts("Refueling ");
                verb_sb.put_int(static_cast<int32_t>(heli.fuel_pct + 0.5f));
                verb_sb.puts("%");
                fuel_bar = qh::clampf(heli.fuel_pct * 0.01f, 0.0f, 1.0f);
            } else {
                verb_sb.puts((board_seat_hint == 1) ? "Enter Co-Pilot" : "Enter Helicopter");
                if (heli.can_refuel_now() && heli.fuel_pct < 98.0f) {
                    char k_ref[16]{};
                    bindings.format_primary_kb(qh::ActRefuel, k_ref, sizeof(k_ref));
                    verb_sb.puts("  |  [");
                    verb_sb.puts(k_ref);
                    verb_sb.puts("] Refuel ");
                    verb_sb.put_int(static_cast<int32_t>(heli.fuel_pct + 0.5f));
                    verb_sb.puts("%");
                }
            }
            const Vec2 verb_sz = measure_text(ui, verb_sb.data, fs);
            const float kw = qh::maxf(line_h * 1.30f, key_sz.x + 12.0f * ui_s);
            const float bw = qh::minf(sw - margin * 2.0f, pad_x + kw + 10.0f * ui_s + verb_sz.x + pad_x);
            const float bh = card_h;
            const float bx = (sw - bw) * 0.5f;
            // Keep well clear of Dirt Town's bottom hotbar at all UI scales (100%..200%).
            const float hotbar_clear = qh::maxf(138.0f, 92.0f * ui_s + bh);
            const float by = qh::maxf(margin, sh - hotbar_clear);
            const float kx0 = bx + pad_x * 0.8f;
            const float kbox_pad = qh::maxf(4.0f, pad_y * 0.55f);
            draw_paper_card(ui, dl, bx, by, bw, bh, fuel_bar >= 0.0f ? kRedPen : kBorder);
            ui.add_rect(dl, {kx0, by + kbox_pad}, {kx0 + kw, by + bh - kbox_pad}, kBorder, 2.0f, 1.3f, 0);
            ui.add_text(dl, {kx0 + (kw - key_sz.x) * 0.5f, by + (bh - key_sz.y) * 0.5f}, kInk, keycap, nullptr);
            ui.add_text(dl, {kx0 + kw + 10.0f * ui_s, by + (bh - verb_sz.y) * 0.5f}, kInk, verb_sb.data, nullptr);
            if (fuel_bar >= 0.0f) {
                float bar_x0 = bx + pad_x * 0.85f;
                float bar_x1 = bx + bw - pad_x * 0.85f;
                float bar_y = by + bh - qh::maxf(4.0f, 4.5f * ui_s);
                ui.add_line(dl, {bar_x0, bar_y}, {bar_x1, bar_y}, abgr(188, 178, 152, 220), 2.2f);
                ui.add_line(dl, {bar_x0, bar_y}, {bar_x0 + (bar_x1 - bar_x0) * fuel_bar, bar_y}, kRedPen, 2.4f);
            }
        }
        return;
    }

    // 2) Compact bottom-left vanilla paper card (mirrors Dirt Town's bottom-right "Balance" tag;
    //    leaves the entire center viewport and 1st-person 3D dashboard completely unobstructed!)
    char k_hlp[20]{};
    bindings.format_primary_kb(qh::ActHelpToggle, k_hlp, sizeof(k_hlp));

    StrBuf sb{};
    sb.clear();
    StrBuf sb2{};
    sb2.clear();
    bool show_red_accent = false;
    float spool_frac = -1.0f;

    const int32_t ias_kmh = static_cast<int32_t>(heli.display_airspeed() * 3.6f + 0.5f);
    const int32_t agl_m   = static_cast<int32_t>(qh::maxf(0.0f, heli.display_altitude_agl()) + 0.5f);
    const int32_t nr_pct  = static_cast<int32_t>(heli.display_rotor_nr() * 100.0f + 0.5f);
    const int32_t trq_pct = static_cast<int32_t>(heli.display_torque_pct() + 0.5f);
    const int32_t fuel_p  = static_cast<int32_t>(qh::clampf(heli.display_fuel_pct(), 0.0f, 100.0f) + 0.5f);
    const int32_t hdg_deg = static_cast<int32_t>(qh::fposmod(-heli.display_heading_rad() * qh::kRadToDeg, 360.0f) + 0.5f);
    const float vsi_ms    = heli.display_climb_rate();
    bool help_shown_row1  = false;

    if (heli.crashed) {
        char k_rec[20]{};
        bindings.format_primary_kb(qh::ActRecover, k_rec, sizeof(k_rec));
        sb.puts("Crashed  -  ");
        sb.puts(k_rec);
        sb.puts(" to recover");
        show_red_accent = true;
    } else if (heli.refueling) {
        sb.puts("Refueling ");
        sb.put_int(fuel_p);
        sb.puts("%  |  Jet-A");
        spool_frac = qh::clampf(heli.fuel_pct * 0.01f, 0.0f, 1.0f);
    } else if (heli.rotor_strike_timer > 0.01f) {
        sb.puts(heli.turbine_running ? "ROTOR STRIKE" : "ROTOR STRIKE  -  AUTOROTATE");
        sb.puts("  |  NR ");
        sb.put_int(nr_pct);
        sb.puts("%");
        show_red_accent = true;
    } else if (heli.fuel_pct <= 0.05f) {
        if (!heli.grounded) {
            sb.puts("FUEL EMPTY  -  AUTOROTATE  |  ");
            sb.put_int(agl_m);
            sb.puts(" m");
        } else {
            char k_ref[20]{};
            bindings.format_primary_kb(qh::ActRefuel, k_ref, sizeof(k_ref));
            sb.puts("FUEL EMPTY  -  Hold ");
            sb.puts(k_ref);
            sb.puts(" to refuel");
        }
        show_red_accent = true;
    } else if (!heli.turbine_running && heli.rotor_nr < 0.08f) {
        if (heli.controls_locked_passenger) {
            sb.puts("Co-Pilot  |  ");
            sb.puts(k_hlp);
            sb.puts(" Controls");
        } else {
            char k_up[20]{};
            bindings.format_primary_kb(qh::ActCollectiveUp, k_up, sizeof(k_up));
            sb.puts("Hold ");
            sb.puts(k_up);
            sb.puts(" to start  |  ");
            sb.puts(k_hlp);
            sb.puts(" Controls");
        }
        help_shown_row1 = true;
    } else if (heli.rotor_nr < 0.86f) {
        sb.puts("Rotor ");
        sb.put_int(nr_pct);
        sb.puts("%  |  Spooling  |  HDG ");
        sb.put_hdg3(hdg_deg);
        spool_frac = qh::clampf(heli.rotor_nr / 0.88f, 0.0f, 1.0f);
    } else {
        if (heli.local_seat == 1 && heli.controls_locked_passenger) {
            sb.puts("Co-Pilot  |  ");
        }
        sb.put_int(ias_kmh);
        sb.puts(" km/h  |  ");
        sb.put_int(agl_m);
        sb.puts(" m  |  VSI ");
        sb.put_fixed1_signed(vsi_ms);
        sb.puts("  |  HDG ");
        sb.put_hdg3(hdg_deg);
        if (heli.low_rpm_warning) {
            sb.puts("  |  LOW RPM");
            show_red_accent = true;
        } else if (heli.fuel_pct < 12.0f) {
            sb.puts("  |  LOW FUEL");
            show_red_accent = true;
        } else if (heli.hover_trim_active) {
            sb.puts("  |  HOVER");
            show_red_accent = true;
        }
    }

    // Concise second telemetry line (powertrain, fuel, SAS/FLOAT, sling load when hooked)
    if (!heli.crashed) {
        sb2.puts("NR ");
        sb2.put_int(nr_pct);
        sb2.puts("%  TRQ ");
        sb2.put_int(trq_pct);
        sb2.puts("%  |  FUEL ");
        sb2.put_int(fuel_p);
        sb2.puts("%  |  ");
        sb2.puts(heli.sas_enabled ? "SAS" : "FLOAT");
        if (heli.rotor_brake) {
            sb2.puts("  BRAKE");
        }
        if (heli.sling_tension_n > 50.0f) {
            const int32_t load_kg = static_cast<int32_t>(heli.sling_tension_n / 9.81f + 0.5f);
            const int32_t kn_tenths = static_cast<int32_t>(heli.sling_tension_n * 0.01f + 0.5f);
            sb2.puts("  |  SLING ");
            sb2.put_int(load_kg);
            sb2.puts(" kg (");
            sb2.put_int(kn_tenths / 10);
            sb2.put('.');
            sb2.put(static_cast<char>('0' + (kn_tenths % 10)));
            sb2.puts(" kN)");
        }
        if (!help_shown_row1) {
            sb2.puts("  |  ");
            sb2.puts(k_hlp);
            sb2.puts(" Help");
        }
    }

    const Vec2 sb_sz = measure_text(ui, sb.data, fs);
    const bool has_row2 = (sb2.len > 0);
    const Vec2 sb2_sz = has_row2 ? measure_text(ui, sb2.data, fs) : Vec2{0.0f, 0.0f};
    const float row_gap = 4.0f * ui_s;
    const float content_w = qh::maxf(sb_sz.x, sb2_sz.x);
    const float tag_w = qh::clampf(qh::maxf(200.0f * ui_s, content_w + pad_x * 2.0f), 160.0f, sw - margin * 2.0f);
    const float tag_h = has_row2 ? (pad_y * 2.0f + line_h * 2.0f + row_gap) : card_h;
    const float tx = margin;
    const float ty = sh - tag_h - 18.0f;
    draw_paper_card(ui, dl, tx, ty, tag_w, tag_h, show_red_accent ? kRedPen : kBorder);
    if (has_row2) {
        ui.add_text(dl, {tx + pad_x, ty + pad_y}, show_red_accent ? kRedPen : kInk, sb.data, nullptr);
        ui.add_text(dl, {tx + pad_x, ty + pad_y + line_h + row_gap}, kInkMuted, sb2.data, nullptr);
    } else {
        ui.add_text(dl, {tx + pad_x, ty + (tag_h - sb_sz.y) * 0.5f}, show_red_accent ? kRedPen : kInk, sb.data, nullptr);
    }

    // Signature Dirt Town red-pen underline accent (matches "$16 211" underline on Balance card!)
    if (spool_frac >= 0.0f) {
        float bar_x0 = tx + pad_x * 0.85f;
        float bar_x1 = tx + tag_w - pad_x * 0.85f;
        float bar_y = ty + tag_h - qh::maxf(4.0f, 4.5f * ui_s);
        ui.add_line(dl, {bar_x0, bar_y}, {bar_x1, bar_y}, abgr(188, 178, 152, 220), 2.2f);
        ui.add_line(dl, {bar_x0, bar_y}, {bar_x0 + (bar_x1 - bar_x0) * spool_frac, bar_y}, kRedPen, 2.4f);
    } else if (show_red_accent) {
        ui.add_line(dl,
                    {tx + pad_x * 0.85f, ty + tag_h - qh::maxf(4.0f, 4.5f * ui_s)},
                    {tx + tag_w - pad_x * 0.85f, ty + tag_h - qh::maxf(4.0f, 4.5f * ui_s)},
                    kRedPen, 2.2f);
    }

    // 3) Optional [H] Controls Clipboard Note (complete keyset, scaled accurately at every UI size 100%..200%)
    if (heli.help_open) {
        char k_up[16]{}, k_dn[16]{}, k_yl[16]{}, k_yr[16]{};
        char k_pf[16]{}, k_pb[16]{}, k_rl[16]{}, k_rr[16]{};
        char k_hov[16]{}, k_htog[16]{}, k_ign[16]{}, k_brk[16]{};
        char k_sas[16]{}, k_ref[16]{}, k_cam[16]{}, k_snap[16]{};
        char k_lgt[16]{}, k_dor[16]{}, k_wip[16]{}, k_ex[16]{};
        char k_rec[16]{}, k_tab[16]{}, k_sum[16]{};
        bindings.format_primary_kb(qh::ActCollectiveUp, k_up, sizeof(k_up));
        bindings.format_primary_kb(qh::ActCollectiveDown, k_dn, sizeof(k_dn));
        bindings.format_primary_kb(qh::ActYawLeft, k_yl, sizeof(k_yl));
        bindings.format_primary_kb(qh::ActYawRight, k_yr, sizeof(k_yr));
        bindings.format_primary_kb(qh::ActPitchFwd, k_pf, sizeof(k_pf));
        bindings.format_primary_kb(qh::ActPitchBack, k_pb, sizeof(k_pb));
        bindings.format_primary_kb(qh::ActRollLeft, k_rl, sizeof(k_rl));
        bindings.format_primary_kb(qh::ActRollRight, k_rr, sizeof(k_rr));
        bindings.format_primary_kb(qh::ActHoverHold, k_hov, sizeof(k_hov));
        bindings.format_primary_kb(qh::ActHoverToggle, k_htog, sizeof(k_htog));
        bindings.format_primary_kb(qh::ActIgnition, k_ign, sizeof(k_ign));
        bindings.format_primary_kb(qh::ActRotorBrake, k_brk, sizeof(k_brk));
        bindings.format_primary_kb(qh::ActSasToggle, k_sas, sizeof(k_sas));
        bindings.format_primary_kb(qh::ActRefuel, k_ref, sizeof(k_ref));
        bindings.format_primary_kb(qh::ActCamToggle, k_cam, sizeof(k_cam));
        bindings.format_primary_kb(qh::ActCamSnap, k_snap, sizeof(k_snap));
        bindings.format_primary_kb(qh::ActLights, k_lgt, sizeof(k_lgt));
        bindings.format_primary_kb(qh::ActDoors, k_dor, sizeof(k_dor));
        bindings.format_primary_kb(qh::ActWipers, k_wip, sizeof(k_wip));
        bindings.format_primary_kb(qh::ActBoardExit, k_ex, sizeof(k_ex));
        bindings.format_primary_kb(qh::ActRecover, k_rec, sizeof(k_rec));
        bindings.format_primary_kb(qh::ActLayoutCycle, k_tab, sizeof(k_tab));
        bindings.format_primary_kb(qh::ActSummon, k_sum, sizeof(k_sum));

        struct KeyCap {
            char data[48];
            int len = 0;
            void clear() { len = 0; data[0] = '\0'; }
            void puts(const char* s) {
                if (!s) return;
                while (*s && len < 46) data[len++] = *s++;
                data[len] = '\0';
            }
        };
        auto pair_txt = [](const char* a, const char* b, KeyCap& out) {
            out.clear();
            out.puts(a);
            out.puts(" / ");
            out.puts(b);
        };
        auto triple_txt = [](const char* a, const char* b, const char* c, KeyCap& out) {
            out.clear();
            out.puts(a); out.puts(" / "); out.puts(b); out.puts(" / "); out.puts(c);
        };
        struct HelpRow {
            KeyCap key;
            const char* desc;
        };
        constexpr int kHelpRows = 10;
        HelpRow rows[kHelpRows]{};
        pair_txt(k_up, k_dn, rows[0].key);            rows[0].desc = "Lift up / down";
        pair_txt(k_yl, k_yr, rows[1].key);            rows[1].desc = "Turn left / right";
        rows[2].key.clear();
        rows[2].key.puts(k_pf); rows[2].key.puts(" "); rows[2].key.puts(k_pb);
        rows[2].key.puts(" "); rows[2].key.puts(k_rl); rows[2].key.puts(" "); rows[2].key.puts(k_rr);
        if (bindings.mouse_cyclic != qh::MouseCyclicMode::Off) rows[2].key.puts(" / Mouse");
        rows[2].desc = "Tilt & fly";
        pair_txt(k_hov, k_htog, rows[3].key);         rows[3].desc = "Hover hold / lock";
        pair_txt(k_ign, k_brk, rows[4].key);          rows[4].desc = "Ignition / rotor brake";
        pair_txt(k_sas, k_ref, rows[5].key);          rows[5].desc = "SAS-Float / refuel";
        pair_txt(k_cam, k_snap, rows[6].key);         rows[6].desc = "Cab view / center cam";
        triple_txt(k_lgt, k_dor, k_wip, rows[7].key); rows[7].desc = "Lights / doors / wipers";
        pair_txt(k_ex, k_rec, rows[8].key);           rows[8].desc = "Exit / recover heli";
        pair_txt(k_tab, k_sum, rows[9].key);          rows[9].desc = "Preset / summon (Esc Controls)";

        KeyCap hsb{};
        hsb.clear();
        hsb.puts("["); hsb.puts(k_hlp); hsb.puts("] Hide");

        const char* title_txt = "Helicopter Controls";
        const Vec2 title_sz = measure_text(ui, title_txt, fs);
        const Vec2 hide_sz = measure_text(ui, hsb.data, fs);

        float max_key_w = 0.0f;
        float max_desc_w = 0.0f;
        for (int r = 0; r < kHelpRows; ++r) {
            max_key_w = qh::maxf(max_key_w, measure_text(ui, rows[r].key.data, fs).x);
            max_desc_w = qh::maxf(max_desc_w, measure_text(ui, rows[r].desc, fs).x);
        }

        const float col_gap = qh::maxf(18.0f * ui_s, line_h * 1.0f);
        const float desc_rel_x = pad_x + max_key_w + col_gap;
        const float header_min_w = pad_x * 2.0f + title_sz.x + col_gap + hide_sz.x;
        const float body_min_w = desc_rel_x + max_desc_w + pad_x;
        const float cw = qh::minf(sw - margin * 2.0f, qh::maxf(header_min_w, body_min_w));

        const float cy0 = qh::clampf(76.0f * qh::maxf(1.0f, ui_s * 0.88f), 56.0f, 118.0f);
        const float max_avail_h = qh::maxf(160.0f, ty - cy0 - 12.0f);
        const float hdr_h = line_h + 16.0f * ui_s;
        const float row_h = qh::minf(line_h * 1.26f, (max_avail_h - hdr_h - pad_y) / static_cast<float>(kHelpRows));
        const float ch = hdr_h + static_cast<float>(kHelpRows) * row_h + pad_y * 0.9f;
        const float cx0 = margin;

        draw_paper_card(ui, dl, cx0, cy0, cw, ch, kBorder);
        ui.add_text(dl, {cx0 + pad_x, cy0 + 8.0f * ui_s}, kInk, title_txt, nullptr);
        ui.add_text(dl, {cx0 + cw - pad_x - hide_sz.x, cy0 + 8.0f * ui_s}, kInkMuted, hsb.data, nullptr);
        const float rule_y = cy0 + hdr_h - 4.0f * ui_s;
        ui.add_line(dl, {cx0 + pad_x * 0.85f, rule_y}, {cx0 + cw - pad_x * 0.85f, rule_y}, kRule, 1.4f);

        float ly = cy0 + hdr_h + 2.0f * ui_s;
        for (int r = 0; r < kHelpRows; ++r) {
            ui.add_text(dl, {cx0 + pad_x, ly}, kInk, rows[r].key.data, nullptr);
            ui.add_text(dl, {cx0 + desc_rel_x, ly}, kInkMuted, rows[r].desc, nullptr);
            ly += row_h;
        }
    }
}

} // namespace qh_hud
