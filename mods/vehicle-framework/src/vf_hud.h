#pragma once
/* Dirt Town Vehicle Framework — Vanilla Dozer-Style Operator HUD (vf_hud.h)
 *
 * Pure freestanding C++20 HUD layout model + ImGui foreground drawlist renderer matching
 * Dirt Town's vanilla machine HUD cards:
 *   - Bottom-Left:  Machine Status Card (dark charcoal header, warm paper body, live status
 *                   badges & keycap pills for Range, Float, Auto-Level, Lights, Brake, Load/Tool,
 *                   Tyres/Winch, plus safety warning banner when BICS lap bar is raised / flooded).
 *   - Bottom-Right: Controls Reference Card (anchored cleanly ABOVE vanilla's bottom-right
 *                   Balance chip, auto-switching between KB+M and Gamepad keycaps, toggleable [H]).
 *
 * Generalized across ALL vehicle-framework blueprints (S70 Skid-Steer, Baja Buggy, and third-party packs).
 */

#include "vf_math.h"
#include "vf_world.h"
#include <stdint.h>

namespace dt_vf {

enum class VfHudBadgeTone : uint8_t {
    Muted  = 0u, // Off / inactive subtle ink
    Normal = 1u, // Standard paper ink
    Active = 2u, // Terracotta-amber highlight (engaged / ON)
    Good   = 3u, // Industrial olive-green (auto-level / ready)
    Warn   = 4u, // Safety red (BICS locked / brake hold / flooded)
};

struct VfHudStatusRow {
    char label[16];
    char value[28];
    char keycap[14];
    VfHudBadgeTone tone;
};

struct VfHudControlRow {
    char action[22];
    char keycap[18];
};

struct VfHudViewModel {
    char title[36];
    char header_stat[32];      // e.g. "11 km/h · 1840 RPM"
    char alert_banner[64];     // Non-empty when BICS interlocked or engine flooded
    uint32_t status_count;
    VfHudStatusRow status[8];

    char controls_title[28];   // "CONTROLS · KB+M" or "CONTROLS · PAD"
    uint32_t control_count;
    VfHudControlRow controls[9];
};

inline void hud_append(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u) return;
    size_t n = 0u;
    while (n < cap && dst[n]) ++n;
    if (n >= cap) return;
    size_t i = 0u;
    while (src[i] && n + 1u < cap) dst[n++] = src[i++];
    dst[n] = '\0';
}

inline void hud_append_u32(char* dst, size_t cap, uint32_t v) {
    char tmp[16]{};
    uint32_t n = 0u;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u && n < 15u) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16]{};
    for (uint32_t i = 0u; i < n; ++i) rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    hud_append(dst, cap, rev);
}

inline void hud_append_f1(char* dst, size_t cap, float v) {
    if (!isfinite_f(v) || v < 0.0f) v = 0.0f;
    const uint32_t tenths = static_cast<uint32_t>(v * 10.0f + 0.5f);
    hud_append_u32(dst, cap, tenths / 10u);
    hud_append(dst, cap, ".");
    hud_append_u32(dst, cap, tenths % 10u);
}

inline void hud_append_f2(char* dst, size_t cap, float v) {
    if (!isfinite_f(v) || v < 0.0f) v = 0.0f;
    const uint32_t hundredths = static_cast<uint32_t>(v * 100.0f + 0.5f);
    hud_append_u32(dst, cap, hundredths / 100u);
    hud_append(dst, cap, ".");
    const uint32_t frac = hundredths % 100u;
    if (frac < 10u) hud_append(dst, cap, "0");
    hud_append_u32(dst, cap, frac);
}

/* Build the structured Bottom-Left + Bottom-Right HUD model for any active framework vehicle. */
inline void build_vehicle_hud_model(
    const VehicleInstance& v,
    const VehicleBlueprint& bp,
    bool use_gamepad_prompts,
    VfHudViewModel& out
) {
    __builtin_memset(&out, 0, sizeof(out));
    const bool is_skid  = cstr_eq(bp.id, "dt_skidsteer_compact");
    const bool is_buggy = cstr_eq(bp.id, "dt_buggy_maverick");

    auto add_status = [&](const char* lbl, const char* val, const char* key, VfHudBadgeTone tone) {
        if (out.status_count >= 8u) return;
        auto& r = out.status[out.status_count++];
        cstr_copy(r.label, sizeof(r.label), lbl);
        cstr_copy(r.value, sizeof(r.value), val);
        cstr_copy(r.keycap, sizeof(r.keycap), key);
        r.tone = tone;
    };
    auto add_ctrl = [&](const char* act, const char* key) {
        if (out.control_count >= 9u) return;
        auto& r = out.controls[out.control_count++];
        cstr_copy(r.action, sizeof(r.action), act);
        cstr_copy(r.keycap, sizeof(r.keycap), key);
    };

    if (is_skid) {
        cstr_copy(out.title, sizeof(out.title), "S70 SKID-STEER");
    } else if (is_buggy) {
        cstr_copy(out.title, sizeof(out.title), "BAJA BUGGY");
    } else {
        cstr_copy(out.title, sizeof(out.title), bp.display_name);
    }

    const uint32_t kmh = static_cast<uint32_t>(v.current_speed_mps * 3.6f + 0.5f);
    const uint32_t rpm = static_cast<uint32_t>(clampf(v.current_rpm, 0.0f, 15000.0f) + 0.5f);
    hud_append_u32(out.header_stat, sizeof(out.header_stat), kmh);
    hud_append(out.header_stat, sizeof(out.header_stat), " km/h  |  ");
    hud_append_u32(out.header_stat, sizeof(out.header_stat), rpm);
    hud_append(out.header_stat, sizeof(out.header_stat), " RPM");

    if (v.engine_flooded) {
        cstr_copy(out.alert_banner, sizeof(out.alert_banner), "ENGINE FLOODED - RECOVERY NEEDED");
    } else if (is_skid && v.op.hydraulics_interlocked != 0u) {
        cstr_copy(out.alert_banner, sizeof(out.alert_banner), "BICS LOCKED - PRESS [K] TO LOWER LAP BAR");
    }

    static constexpr const char* kLightLbl[3] = {"off", "WORK", "BEACON"};
    const uint8_t lmode = (v.op.light_mode < 3u) ? v.op.light_mode : 0u;
    const bool brake_set = (v.controls.handbrake > 0.5f);
    const uint32_t kpa = static_cast<uint32_t>(v.undercarriage.tyre_pressure_bar * 100.0f + 0.5f);

    if (is_skid) {
        // Exact vanilla Dozer-style Bottom-Left Machine Status Card
        char range_val[28]{};
        if (v.controls.reverse_gear != 0u) {
            cstr_copy(range_val, sizeof(range_val), "REV");
        } else {
            static constexpr const char* kRangeShort[3] = {"1  CREEP", "2  WORK", "3  TRAVEL"};
            cstr_copy(range_val, sizeof(range_val), kRangeShort[v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u]);
        }
        add_status("RANGE", range_val, use_gamepad_prompts ? "D-U/D" : "1 2 3",
                   v.controls.reverse_gear ? VfHudBadgeTone::Warn : VfHudBadgeTone::Normal);

        add_status("FLOAT", v.op.boom_float ? "ON" : "off",
                   use_gamepad_prompts ? "B" : "N",
                   v.op.boom_float ? VfHudBadgeTone::Active : VfHudBadgeTone::Muted);

        add_status("LEVEL", v.op.auto_level ? "AUTO" : "manual",
                   use_gamepad_prompts ? "A" : "J",
                   v.op.auto_level ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted);

        add_status("LIGHTS", kLightLbl[lmode],
                   use_gamepad_prompts ? "RB" : "L",
                   (lmode >= 2u) ? VfHudBadgeTone::Active : ((lmode == 1u) ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted));

        add_status("BRAKE", brake_set ? "HOLD" : "released",
                   use_gamepad_prompts ? "D-Left" : "Space",
                   brake_set ? VfHudBadgeTone::Warn : VfHudBadgeTone::Muted);

        char tool_val[28]{};
        const bool has_bucket = (v.pose.module_mask & 0x04u) != 0u;
        if (has_bucket) {
            if (v.bucket_load_m3 > 0.004f) {
                hud_append_f2(tool_val, sizeof(tool_val), v.bucket_load_m3);
                hud_append(tool_val, sizeof(tool_val), " m3 (");
                const uint32_t pct = static_cast<uint32_t>(clampf(v.bucket_load_m3 / 0.38f, 0.0f, 1.0f) * 100.0f + 0.5f);
                hud_append_u32(tool_val, sizeof(tool_val), pct);
                hud_append(tool_val, sizeof(tool_val), "%)");
            } else {
                cstr_copy(tool_val, sizeof(tool_val), "BUCKET empty");
            }
        } else {
            cstr_copy(tool_val, sizeof(tool_val), "PALLET FORKS");
        }
        add_status("TOOL", tool_val, use_gamepad_prompts ? "X" : "Q",
                   (has_bucket && v.bucket_load_m3 > 0.05f) ? VfHudBadgeTone::Active : VfHudBadgeTone::Normal);

        char tyre_val[28]{};
        if (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED) {
            cstr_copy(tyre_val, sizeof(tyre_val), "TRACKS");
        } else {
            hud_append_u32(tyre_val, sizeof(tyre_val), kpa);
            hud_append(tyre_val, sizeof(tyre_val), " kPa");
        }
        add_status("TYRES", tyre_val, use_gamepad_prompts ? "Y" : "P", VfHudBadgeTone::Normal);

        // Bottom-Right Vanilla Dozer Controls Card
        cstr_copy(out.controls_title, sizeof(out.controls_title),
                  use_gamepad_prompts ? "CONTROLS  [PAD]" : "CONTROLS  [KB+M]");
        if (use_gamepad_prompts) {
            if (v.op.layout == SkidControlLayout::DualStickIso) {
                add_ctrl("Drive / Steer",  "LS");
                add_ctrl("Boom / Bucket",  "RS");
                add_ctrl("Look Camera",    "LB + RS");
            } else if (v.op.layout == SkidControlLayout::TrackLevers) {
                add_ctrl("Left / R Track", "LS / RS");
                add_ctrl("Look Camera",    "LB + RS");
                add_ctrl("Boom / Bucket",  "Up Dn / L R");
            } else {
                add_ctrl("Drive / Steer",  "LS / RT LT");
                add_ctrl("Look Camera",    "RS");
                add_ctrl("Boom / Bucket",  "LB + RS");
            }
            add_ctrl("Float / Level",  "B  /  A");
            add_ctrl("Brake / Horn",   "D-L  /  D-R");
            add_ctrl("Speed Range",    "D-Up / D-Dn");
            add_ctrl("Cam / Recenter", "RS / LS Clk");
            add_ctrl("Lights / Tool",  "RB  /  X");
        } else {
            add_ctrl("Drive / Steer",  "W S  /  A D");
            add_ctrl("Boom Lift",      "Up Dn / R E");
            add_ctrl("Bucket Curl",    "L R / LMB RMB");
            add_ctrl("Range / Brake",  "1 2 3 / Space");
            add_ctrl("Float / Level",  "N  /  J");
            add_ctrl("Camera / Exit",  "C  /  F");
            add_ctrl("Door / BICS",    "O  /  K");
            add_ctrl("Tool / Wiper",   "Q  /  I");
        }
    } else {
        // Baja Buggy & generic framework vehicles
        const char* gear_val = v.controls.reverse_gear ? "REV" : (v.controls.low_range ? "LOW" : "DRIVE");
        add_status("GEAR", gear_val, use_gamepad_prompts ? "D-Up" : "Shift",
                   v.controls.reverse_gear ? VfHudBadgeTone::Warn : VfHudBadgeTone::Normal);

        add_status("LIGHTS", kLightLbl[lmode], use_gamepad_prompts ? "RB" : "L",
                   (lmode >= 2u) ? VfHudBadgeTone::Active : ((lmode == 1u) ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted));

        if (is_buggy) {
            add_status("LIGHTBAR", v.op.roof_lightbar_on ? "ON" : "off", "B",
                       v.op.roof_lightbar_on ? VfHudBadgeTone::Active : VfHudBadgeTone::Muted);
        }

        if (bp.hooks.find_winch_hook() >= 0) {
            char wval[28]{};
            if (v.chain.winch_attached != 0u) {
                hud_append_f1(wval, sizeof(wval), v.chain.winch_cable_len_m);
                hud_append(wval, sizeof(wval), "m ");
                hud_append_u32(wval, sizeof(wval), static_cast<uint32_t>(v.chain.last_tension_n * 0.001f + 0.5f));
                hud_append(wval, sizeof(wval), "kN");
            } else {
                cstr_copy(wval, sizeof(wval), "ready");
            }
            add_status("WINCH", wval, use_gamepad_prompts ? "X" : "V",
                       v.chain.winch_attached ? VfHudBadgeTone::Active : VfHudBadgeTone::Muted);
        }

        char tyre_val[28]{};
        hud_append_u32(tyre_val, sizeof(tyre_val), kpa);
        hud_append(tyre_val, sizeof(tyre_val), " kPa");
        add_status("TYRES", tyre_val, use_gamepad_prompts ? "Y" : "P", VfHudBadgeTone::Normal);

        add_status("BRAKE", brake_set ? "HOLD" : "released",
                   use_gamepad_prompts ? "B" : "Space",
                   brake_set ? VfHudBadgeTone::Warn : VfHudBadgeTone::Muted);

        cstr_copy(out.controls_title, sizeof(out.controls_title),
                  use_gamepad_prompts ? "CONTROLS  [PAD]" : "CONTROLS  [KB+M]");
        if (use_gamepad_prompts) {
            add_ctrl("Drive / Steer",  "RT LT / LS");
            add_ctrl("Look Camera",    "RS");
            add_ctrl("Handbrake",      "B  /  D-Left");
            add_ctrl("Winch / Horn",   "X  /  D-Right");
            add_ctrl("Cam / Recenter", "RS / LS Clk");
            add_ctrl("Lights / Tyre",  "RB  /  Y");
        } else {
            add_ctrl("Drive / Steer",  "W S  /  A D");
            add_ctrl("Handbrake",      "Space");
            add_ctrl("Winch / Reel",   "V  /  R T");
            add_ctrl("Camera / Exit",  "C  /  F");
            add_ctrl("Lights / Bar",   "L  /  B");
            add_ctrl("Tyre / Horn",    "P  /  M");
        }
    }
}

/* ImGui foreground drawlist callback table for freestanding HUD rendering. */
struct VfHudDrawOps {
    void* dl = nullptr;
    void (*rect_filled)(void* dl, float x0, float y0, float x1, float y1, uint32_t col, float rnd) = nullptr;
    void (*rect)(void* dl, float x0, float y0, float x1, float y1, uint32_t col, float rnd, float thick) = nullptr;
    void (*line)(void* dl, float x0, float y0, float x1, float y1, uint32_t col, float thick) = nullptr;
    void (*text)(void* dl, float x, float y, uint32_t col, const char* s) = nullptr;
    float (*measure_w)(const char* s, void* ctx) = nullptr;
    void* measure_ctx = nullptr;
};

inline constexpr uint32_t vf_hud_abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (static_cast<uint32_t>(a) << 24u) | (static_cast<uint32_t>(b) << 16u)
         | (static_cast<uint32_t>(g) << 8u)  |  static_cast<uint32_t>(r);
}

/* Render Vanilla Dozer-style Bottom-Left Status Card + Bottom-Right Controls Card (above Balance chip). */
inline void draw_dozer_style_hud(
    const VfHudDrawOps& ops,
    const VfHudViewModel& vm,
    float sw, float sh, float fs,
    bool show_controls_card
) {
    if (!ops.dl || !ops.rect_filled || !ops.rect || !ops.text) return;

    constexpr uint32_t kShadowCol   = vf_hud_abgr(18, 15, 12, 76);
    constexpr uint32_t kHeaderBg    = vf_hud_abgr(40, 37, 33, 242);
    constexpr uint32_t kHeaderText  = vf_hud_abgr(244, 239, 228, 255);
    constexpr uint32_t kHeaderSub   = vf_hud_abgr(214, 198, 168, 235);
    constexpr uint32_t kPaperBg     = vf_hud_abgr(239, 233, 219, 238);
    constexpr uint32_t kInkBorder   = vf_hud_abgr(53, 47, 39, 230);
    constexpr uint32_t kDivider     = vf_hud_abgr(198, 189, 172, 185);
    constexpr uint32_t kInkLabel    = vf_hud_abgr(98, 90, 78, 255);
    constexpr uint32_t kInkValue    = vf_hud_abgr(34, 30, 26, 255);
    constexpr uint32_t kInkMuted    = vf_hud_abgr(132, 124, 112, 235);
    constexpr uint32_t kKeyBg       = vf_hud_abgr(250, 246, 236, 255);
    constexpr uint32_t kKeyBorder   = vf_hud_abgr(84, 76, 66, 220);
    constexpr uint32_t kKeyText     = vf_hud_abgr(44, 38, 32, 255);
    constexpr uint32_t kActiveBg    = vf_hud_abgr(204, 92, 42, 244);
    constexpr uint32_t kGoodBg      = vf_hud_abgr(62, 124, 72, 242);
    constexpr uint32_t kWarnBg      = vf_hud_abgr(184, 52, 32, 248);
    constexpr uint32_t kPillText    = vf_hud_abgr(250, 247, 240, 255);

    auto text_w = [&](const char* s) -> float {
        if (!s || !s[0]) return 0.0f;
        if (ops.measure_w) return ops.measure_w(s, ops.measure_ctx);
        size_t n = 0u;
        while (s[n]) ++n;
        return static_cast<float>(n) * fs * 0.56f;
    };

    auto draw_keycap = [&](float rx_right, float row_y, float row_h, const char* key) {
        if (!key || !key[0]) return;
        const float kw = text_w(key) + 12.0f;
        const float kh = fs + 3.0f;
        const float kx0 = rx_right - kw;
        const float ky0 = row_y + (row_h - kh) * 0.5f;
        ops.rect_filled(ops.dl, kx0, ky0, rx_right, ky0 + kh, kKeyBg, 3.0f);
        ops.rect(ops.dl, kx0, ky0, rx_right, ky0 + kh, kKeyBorder, 3.0f, 1.15f);
        ops.text(ops.dl, kx0 + 6.0f, ky0 + 1.5f, kKeyText, key);
    };

    const float res_cap = clampf(sh / 720.0f, 0.85f, 2.50f) * 1.35f;
    const float ui_s = clampf(fs / 18.0f, 0.70f, minf(2.50f, res_cap));
    const float pad = 12.0f * ui_s;
    const float row_h = fs + 7.5f * ui_s;
    const float hdr_h = fs + 12.0f * ui_s;
    const float margin = 20.0f * ui_s;
    const float hotbar_w = minf(sw * 0.46f, 520.0f * ui_s);
    const float max_card_w = maxf(240.0f * ui_s, (sw - hotbar_w) * 0.5f - margin - 12.0f * ui_s);

    // ------------------------------------------------------------------------
    // 1. BOTTOM-LEFT MACHINE STATUS CARD (Vanilla Dozer Layout)
    // ------------------------------------------------------------------------
    {
        const bool has_alert = (vm.alert_banner[0] != '\0');
        const float alert_h = has_alert ? (fs + 10.0f * ui_s) : 0.0f;
        float max_lbl_w = 0.0f;
        float max_val_w = 0.0f;
        float max_key_w = 0.0f;
        for (uint32_t i = 0u; i < vm.status_count; ++i) {
            max_lbl_w = maxf(max_lbl_w, text_w(vm.status[i].label));
            max_val_w = maxf(max_val_w, text_w(vm.status[i].value) + 14.0f * ui_s);
            if (vm.status[i].keycap[0]) max_key_w = maxf(max_key_w, text_w(vm.status[i].keycap) + 14.0f * ui_s);
        }
        const float hdr_need = text_w(vm.title) + 22.0f * ui_s + text_w(vm.header_stat);
        const float body_need = max_lbl_w + 16.0f * ui_s + max_val_w + 14.0f * ui_s + max_key_w;
        const float alert_need = has_alert ? (text_w(vm.alert_banner) + 12.0f * ui_s) : 0.0f;
        const float raw_cw = maxf(296.0f * ui_s, maxf(hdr_need, maxf(body_need, alert_need)) + pad * 2.0f);
        const float cw = minf(max_card_w, raw_cw);
        const float ch = hdr_h + alert_h + static_cast<float>(vm.status_count) * row_h + 12.0f * ui_s;
        const float x0 = margin;
        const float y0 = sh - ch - margin;
        const float x1 = x0 + cw;
        const float y1 = y0 + ch;

        // Drop shadow + paper body + charcoal header
        ops.rect_filled(ops.dl, x0 + 3.0f, y0 + 3.0f, x1 + 3.0f, y1 + 3.0f, kShadowCol, 5.0f);
        ops.rect_filled(ops.dl, x0, y0, x1, y1, kPaperBg, 5.0f);
        ops.rect_filled(ops.dl, x0, y0, x1, y0 + hdr_h, kHeaderBg, 5.0f);
        ops.rect_filled(ops.dl, x0, y0 + hdr_h - 4.0f, x1, y0 + hdr_h, kHeaderBg, 0.0f);
        ops.rect(ops.dl, x0, y0, x1, y1, kInkBorder, 5.0f, 1.5f);

        // Header text: machine title on left, live speed/RPM on right
        ops.text(ops.dl, x0 + pad, y0 + 6.0f, kHeaderText, vm.title);
        const float stat_w = text_w(vm.header_stat);
        ops.text(ops.dl, x1 - pad - stat_w, y0 + 6.0f, kHeaderSub, vm.header_stat);

        float cy = y0 + hdr_h;
        if (has_alert) {
            ops.rect_filled(ops.dl, x0 + 1.0f, cy, x1 - 1.0f, cy + alert_h, kWarnBg, 0.0f);
            ops.text(ops.dl, x0 + pad, cy + 5.0f, kPillText, vm.alert_banner);
            cy += alert_h;
        }
        cy += 6.0f;

        const float val_x = x0 + pad + max_lbl_w + 16.0f;
        for (uint32_t i = 0u; i < vm.status_count; ++i) {
            const auto& r = vm.status[i];
            if (i > 0u && ops.line) {
                ops.line(ops.dl, x0 + pad, cy, x1 - pad, cy, kDivider, 1.0f);
            }
            const float ty = cy + (row_h - fs) * 0.5f;
            ops.text(ops.dl, x0 + pad, ty, kInkLabel, r.label);

            if (r.tone == VfHudBadgeTone::Active || r.tone == VfHudBadgeTone::Good || r.tone == VfHudBadgeTone::Warn) {
                const uint32_t pbg = (r.tone == VfHudBadgeTone::Active) ? kActiveBg
                                   : ((r.tone == VfHudBadgeTone::Good) ? kGoodBg : kWarnBg);
                const float pw = text_w(r.value) + 12.0f;
                const float ph = fs + 3.0f;
                const float py = cy + (row_h - ph) * 0.5f;
                ops.rect_filled(ops.dl, val_x - 2.0f, py, val_x - 2.0f + pw, py + ph, pbg, 3.0f);
                ops.text(ops.dl, val_x + 4.0f, py + 1.5f, kPillText, r.value);
            } else {
                const uint32_t vcol = (r.tone == VfHudBadgeTone::Muted) ? kInkMuted : kInkValue;
                ops.text(ops.dl, val_x, ty, vcol, r.value);
            }
            draw_keycap(x1 - pad, cy, row_h, r.keycap);
            cy += row_h;
        }
    }

    // ------------------------------------------------------------------------
    // 2. BOTTOM-RIGHT CONTROLS CARD (Anchored cleanly ABOVE Dirt Town's Balance chip!)
    // ------------------------------------------------------------------------
    if (show_controls_card && vm.control_count > 0u) {
        float max_act_w = 0.0f;
        float max_key_w = 0.0f;
        for (uint32_t i = 0u; i < vm.control_count; ++i) {
            max_act_w = maxf(max_act_w, text_w(vm.controls[i].action));
            max_key_w = maxf(max_key_w, text_w(vm.controls[i].keycap) + 14.0f);
        }
        const char* hide_hint = "[H]";
        const float hdr_need = text_w(vm.controls_title) + 16.0f + text_w(hide_hint);
        const float body_need = max_act_w + 18.0f + max_key_w;
        const float cw = maxf(268.0f, maxf(hdr_need, body_need) + pad * 2.0f);
        const float ch = hdr_h + static_cast<float>(vm.control_count) * row_h + 12.0f;
        // Leave clear vertical clearance above vanilla bottom-right Balance chip (~76-92 px)
        const float bottom_clearance = maxf(84.0f, fs * 4.6f);
        const float x1 = sw - margin;
        const float x0 = x1 - cw;
        const float y1 = sh - bottom_clearance;
        const float y0 = y1 - ch;

        ops.rect_filled(ops.dl, x0 + 3.0f, y0 + 3.0f, x1 + 3.0f, y1 + 3.0f, kShadowCol, 5.0f);
        ops.rect_filled(ops.dl, x0, y0, x1, y1, kPaperBg, 5.0f);
        ops.rect_filled(ops.dl, x0, y0, x1, y0 + hdr_h, kHeaderBg, 5.0f);
        ops.rect_filled(ops.dl, x0, y0 + hdr_h - 4.0f, x1, y0 + hdr_h, kHeaderBg, 0.0f);
        ops.rect(ops.dl, x0, y0, x1, y1, kInkBorder, 5.0f, 1.5f);

        ops.text(ops.dl, x0 + pad, y0 + 6.0f, kHeaderText, vm.controls_title);
        ops.text(ops.dl, x1 - pad - text_w(hide_hint), y0 + 6.0f, kHeaderSub, hide_hint);

        float cy = y0 + hdr_h + 6.0f;
        for (uint32_t i = 0u; i < vm.control_count; ++i) {
            const auto& c = vm.controls[i];
            if (i > 0u && ops.line) {
                ops.line(ops.dl, x0 + pad, cy, x1 - pad, cy, kDivider, 1.0f);
            }
            const float ty = cy + (row_h - fs) * 0.5f;
            ops.text(ops.dl, x0 + pad, ty, kInkValue, c.action);
            draw_keycap(x1 - pad, cy, row_h, c.keycap);
            cy += row_h;
        }
    }
}

} // namespace dt_vf
