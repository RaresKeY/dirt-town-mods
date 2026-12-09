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
    bool  (QH_HUD_ABI *paper_button)(const char*, uint32_t, uint8_t, float, const char*);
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

inline void draw_hud(const ImGuiApi& ui, const qh::HeliState& heli, const qh::HeliBindings& bindings,
                     float dist_to_player, int32_t board_seat_hint = 0) {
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

    const float fs = ui.font_size ? qh::maxf(12.0f, ui.font_size()) : 18.0f;
    const float ui_s = qh::clampf(fs / 18.0f, 0.75f, 2.5f);
    const float line_h = qh::maxf(fs, measure_text(ui, "Ay", fs).y);
    const float pad_x = 14.0f * ui_s;
    const float pad_y = 8.0f * ui_s;
    const float card_h = line_h + pad_y * 2.0f;
    const float margin = 22.0f * ui_s;
    const float max_card_w = qh::maxf(240.0f * ui_s, (sw - qh::minf(sw * 0.46f, 520.0f * ui_s)) * 0.5f - margin - 12.0f * ui_s);
    (void)max_card_w;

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

    // 2) Minimal bottom-left paper tag (mirrors Dirt Town's bottom-right "Balance" tag;
    //    leaves the entire center viewport and 1st-person 3D dashboard completely clean!)
    // Format only the 1-2 keycaps needed for the status strip; defer full 19-key formatting to [H] help card.
    char k_hlp[20]{};
    bindings.format_primary_kb(qh::ActHelpToggle, k_hlp, sizeof(k_hlp));

    StrBuf sb{};
    sb.clear();
    bool show_red_accent = false;
    float spool_frac = -1.0f;

    if (heli.crashed) {
        char k_rec[20]{};
        bindings.format_primary_kb(qh::ActRecover, k_rec, sizeof(k_rec));
        sb.puts("Crashed  -  ");
        sb.puts(k_rec);
        sb.puts(" to recover");
        show_red_accent = true;
    } else if (heli.refueling) {
        sb.puts("Refueling ");
        sb.put_int(static_cast<int32_t>(heli.fuel_pct + 0.5f));
        sb.puts("%   |   Jet-A");
        spool_frac = qh::clampf(heli.fuel_pct * 0.01f, 0.0f, 1.0f);
    } else if (heli.rotor_strike_timer > 0.01f) {
        sb.puts(heli.turbine_running ? "ROTOR STRIKE" : "ROTOR STRIKE  -  AUTOROTATE");
        sb.puts("   |   NR ");
        sb.put_int(static_cast<int32_t>(heli.rotor_nr * 100.0f + 0.5f));
        sb.puts("%");
        show_red_accent = true;
    } else if (heli.fuel_pct <= 0.05f) {
        if (!heli.grounded) {
            sb.puts("FUEL EMPTY  -  AUTOROTATE   |   ");
            sb.put_int(static_cast<int32_t>(qh::maxf(0.0f, heli.altitude_agl) + 0.5f));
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
            sb.puts("Co-Pilot   |   ");
            sb.puts(k_hlp);
            sb.puts(" Controls");
        } else {
            char k_up[20]{};
            bindings.format_primary_kb(qh::ActCollectiveUp, k_up, sizeof(k_up));
            sb.puts("Hold ");
            sb.puts(k_up);
            sb.puts(" to start   |   ");
            sb.puts(k_hlp);
            sb.puts(" Controls");
        }
    } else if (heli.rotor_nr < 0.86f) {
        sb.puts("Rotor ");
        sb.put_int(static_cast<int32_t>(heli.rotor_nr * 100.0f + 0.5f));
        sb.puts("%   |   Spooling");
        spool_frac = qh::clampf(heli.rotor_nr / 0.88f, 0.0f, 1.0f);
    } else {
        if (heli.local_seat == 1 && heli.controls_locked_passenger) {
            sb.puts("Co-Pilot   |   ");
        }
        sb.put_int(static_cast<int32_t>(heli.airspeed * 3.6f + 0.5f));
        sb.puts(" km/h   |   ");
        sb.put_int(static_cast<int32_t>(qh::maxf(0.0f, heli.altitude_agl) + 0.5f));
        sb.puts(" m");
        if (heli.low_rpm_warning) {
            sb.puts("   |   LOW RPM");
            show_red_accent = true;
        } else if (heli.fuel_pct < 12.0f) {
            sb.puts("   |   LOW FUEL ");
            sb.put_int(static_cast<int32_t>(heli.fuel_pct + 0.5f));
            sb.puts("%");
            show_red_accent = true;
        } else if (heli.hover_trim_active) {
            sb.puts("   |   HOVER");
            show_red_accent = true;
        } else {
            sb.puts("   |   ");
            sb.puts(k_hlp);
            sb.puts(" Help");
        }
    }

    const Vec2 sb_sz = measure_text(ui, sb.data, fs);
    const float tag_w = qh::clampf(qh::maxf(200.0f * ui_s, sb_sz.x + pad_x * 2.0f), 160.0f, sw - margin * 2.0f);
    const float tag_h = card_h;
    const float tx = margin;
    const float ty = sh - tag_h - 18.0f;
    draw_paper_card(ui, dl, tx, ty, tag_w, tag_h, show_red_accent ? kRedPen : kBorder);
    ui.add_text(dl, {tx + pad_x, ty + (tag_h - sb_sz.y) * 0.5f}, show_red_accent ? kRedPen : kInk, sb.data, nullptr);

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

    // 3) Optional [H] Controls Clipboard Note (scaled accurately at every UI size 100%..200%)
    if (heli.help_open) {
        char k_up[20]{}, k_dn[20]{}, k_yl[20]{}, k_yr[20]{};
        char k_pf[20]{}, k_pb[20]{}, k_rl[20]{}, k_rr[20]{};
        char k_hov[20]{}, k_htog[20]{}, k_cam[20]{}, k_snap[20]{};
        char k_lgt[20]{}, k_dor[20]{}, k_ex[20]{}, k_tab[20]{}, k_sum[20]{};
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
        bindings.format_primary_kb(qh::ActCamToggle, k_cam, sizeof(k_cam));
        bindings.format_primary_kb(qh::ActCamSnap, k_snap, sizeof(k_snap));
        bindings.format_primary_kb(qh::ActLights, k_lgt, sizeof(k_lgt));
        bindings.format_primary_kb(qh::ActDoors, k_dor, sizeof(k_dor));
        bindings.format_primary_kb(qh::ActBoardExit, k_ex, sizeof(k_ex));
        bindings.format_primary_kb(qh::ActLayoutCycle, k_tab, sizeof(k_tab));
        bindings.format_primary_kb(qh::ActSummon, k_sum, sizeof(k_sum));

        auto pair_txt = [](const char* a, const char* b, StrBuf& out) {
            out.clear();
            out.puts(a);
            out.puts(" / ");
            out.puts(b);
        };
        struct HelpRow {
            StrBuf key;
            const char* desc;
        };
        HelpRow rows[7]{};
        pair_txt(k_up, k_dn, rows[0].key);   rows[0].desc = "Lift up / down";
        pair_txt(k_yl, k_yr, rows[1].key);   rows[1].desc = "Turn left / right";
        rows[2].key.clear();
        rows[2].key.puts(k_pf); rows[2].key.puts(" "); rows[2].key.puts(k_pb);
        rows[2].key.puts(" "); rows[2].key.puts(k_rl); rows[2].key.puts(" "); rows[2].key.puts(k_rr);
        if (bindings.mouse_cyclic != qh::MouseCyclicMode::Off) rows[2].key.puts(" / Mouse");
        rows[2].desc = "Tilt & fly";
        pair_txt(k_hov, k_htog, rows[3].key); rows[3].desc = "Hover hold / lock";
        pair_txt(k_cam, k_snap, rows[4].key); rows[4].desc = "Cab view / center cam";
        rows[5].key.clear();
        rows[5].key.puts(k_lgt); rows[5].key.puts(" / "); rows[5].key.puts(k_dor); rows[5].key.puts(" / "); rows[5].key.puts(k_ex);
        rows[5].desc = "Lights / doors / exit";
        pair_txt(k_tab, k_sum, rows[6].key); rows[6].desc = "Preset / summon (Esc Controls)";

        StrBuf hsb{};
        hsb.clear();
        hsb.puts("["); hsb.puts(k_hlp); hsb.puts("] Hide");

        const char* title_txt = "Helicopter Controls";
        const Vec2 title_sz = measure_text(ui, title_txt, fs);
        const Vec2 hide_sz = measure_text(ui, hsb.data, fs);

        float max_key_w = 0.0f;
        float max_desc_w = 0.0f;
        for (int r = 0; r < 7; ++r) {
            max_key_w = qh::maxf(max_key_w, measure_text(ui, rows[r].key.data, fs).x);
            max_desc_w = qh::maxf(max_desc_w, measure_text(ui, rows[r].desc, fs).x);
        }

        const float col_gap = qh::maxf(18.0f * ui_s, line_h * 1.0f);
        const float desc_rel_x = pad_x + max_key_w + col_gap;
        const float header_min_w = pad_x * 2.0f + title_sz.x + col_gap + hide_sz.x;
        const float body_min_w = desc_rel_x + max_desc_w + pad_x;
        const float cw = qh::minf(sw - margin * 2.0f, qh::maxf(header_min_w, body_min_w));

        const float cy0 = qh::clampf(76.0f * qh::maxf(1.0f, ui_s * 0.88f), 56.0f, 118.0f);
        const float max_avail_h = qh::maxf(140.0f, ty - cy0 - 12.0f);
        const float hdr_h = line_h + 16.0f * ui_s;
        const float row_h = qh::minf(line_h * 1.32f, (max_avail_h - hdr_h - pad_y) / 7.0f);
        const float ch = hdr_h + 7.0f * row_h + pad_y * 0.9f;
        const float cx0 = margin;

        draw_paper_card(ui, dl, cx0, cy0, cw, ch, kBorder);
        ui.add_text(dl, {cx0 + pad_x, cy0 + 8.0f * ui_s}, kInk, title_txt, nullptr);
        ui.add_text(dl, {cx0 + cw - pad_x - hide_sz.x, cy0 + 8.0f * ui_s}, kInkMuted, hsb.data, nullptr);
        const float rule_y = cy0 + hdr_h - 4.0f * ui_s;
        ui.add_line(dl, {cx0 + pad_x * 0.85f, rule_y}, {cx0 + cw - pad_x * 0.85f, rule_y}, kRule, 1.4f);

        float ly = cy0 + hdr_h + 2.0f * ui_s;
        for (int r = 0; r < 7; ++r) {
            ui.add_text(dl, {cx0 + pad_x, ly}, kInk, rows[r].key.data, nullptr);
            ui.add_text(dl, {cx0 + desc_rel_x, ly}, kInkMuted, rows[r].desc, nullptr);
            ly += row_h;
        }
    }
}

} // namespace qh_hud
