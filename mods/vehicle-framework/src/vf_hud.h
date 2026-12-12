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

#include "vf_grade_grid.h"
#include "vf_math.h"
#include "vf_world.h"
#include <stdint.h>

namespace dt_vf {

constexpr bool show_vehicle_hud(bool paused, bool menu_open, bool station_open) {
    return !paused && !menu_open && !station_open;
}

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
    char action[24];
    char keycap[28];
};

struct VfHudViewModel {
    char title[36];
    char header_stat[32];      // e.g. "11 km/h · 1840 RPM"
    char alert_banner[64];     // Non-empty when BICS interlocked or engine flooded
    uint32_t status_count;
    VfHudStatusRow status[8];

    char controls_title[28];   // "CONTROLS · KB+M" or "CONTROLS · PAD"
    uint32_t control_count;
    VfHudControlRow controls[10];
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

namespace detail_hud {

template <typename BpT>
inline const char* blueprint_short_title(const BpT& bp) {
    if constexpr (requires(const BpT& b) { b.meta.short_title; }) {
        if (bp.meta.short_title[0] != '\0') return bp.meta.short_title;
    } else {
        (void)bp;
    }
    return nullptr;
}

template <typename BpT>
inline uint32_t blueprint_cap_flags(const BpT& bp) {
    if constexpr (requires(const BpT& b) { b.meta.cap_flags; }) {
        return bp.meta.cap_flags;
    } else {
        (void)bp;
        return 0u;
    }
}

} // namespace detail_hud

inline VfHudBadgeTone vf_hud_lights_tone(uint8_t light_mode) {
    return (light_mode >= 2u) ? VfHudBadgeTone::Active
         : ((light_mode == 1u) ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted);
}

inline const char* vf_hud_lights_label(uint8_t light_mode, bool has_beacon = true) {
    if (!has_beacon) return (light_mode >= 1u) ? "ON" : "OFF";
    if (light_mode == 0u) return "off";
    if (light_mode == 1u) return "WORK";
    return "BEACON";
}

inline bool vf_hud_add_status(VfHudViewModel& out, const char* lbl, const char* val,
                              const char* key, VfHudBadgeTone tone) {
    if (out.status_count >= 8u) return false;
    auto& r = out.status[out.status_count++];
    cstr_copy(r.label, sizeof(r.label), lbl);
    cstr_copy(r.value, sizeof(r.value), val);
    cstr_copy(r.keycap, sizeof(r.keycap), key);
    r.tone = tone;
    return true;
}

/* Capability-aware Lights/Beacon status row (supports OFF / WORK / BEACON across all vehicles). */
inline bool vf_hud_add_lights_badge(VfHudViewModel& out, const VehicleInstance& v,
                                    uint32_t cap_flags, const char* keycap) {
    const uint8_t lmode = (v.op.light_mode < 3u) ? v.op.light_mode : 0u;
    const bool has_beacon = (cap_flags == 0u) || ((cap_flags & kCapBeacon) != 0u);
    const uint8_t eff_mode = (!has_beacon && lmode >= 2u) ? 1u : lmode;
    return vf_hud_add_status(out, "LIGHTS", vf_hud_lights_label(eff_mode, has_beacon),
                             keycap, vf_hud_lights_tone(eff_mode));
}

/* Capability-aware Hydraulic/BICS safety-interlock status row. */
inline bool vf_hud_add_lock_badge(VfHudViewModel& out, const VehicleInstance& v,
                                  uint32_t cap_flags, const char* keycap) {
    if ((cap_flags & kCapBicsInterlock) == 0u) return false;
    const bool locked = (v.op.hydraulics_interlocked != 0u);
    return vf_hud_add_status(out, "LOCK", locked ? "LOCKED" : "ready", keycap,
                             locked ? VfHudBadgeTone::Warn : VfHudBadgeTone::Muted);
}

/* Capability-aware elevating-cab status row (UP / DOWN). */
inline bool vf_hud_add_cab_lift_badge(VfHudViewModel& out, const VehicleInstance& v,
                                      uint32_t cap_flags, const char* keycap) {
    if ((cap_flags & kCapCabLift) == 0u) return false;
    const bool cab_up = (v.trencher.cab_elev_target != 0u) || (v.trencher.cab_elev_m > 0.10f);
    return vf_hud_add_status(out, "CAB", cab_up ? "CAB UP" : "lowered", keycap,
                             cab_up ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted);
}

/* Emit capability-driven lights/lightbar/cab-lift/interlock badges for generic/third-party vehicle mods. */
inline void vf_hud_add_cap_badges(VfHudViewModel& out, const VehicleInstance& v,
                                  uint32_t cap_flags, bool use_gamepad_prompts,
                                  bool include_lightbar = false) {
    vf_hud_add_lights_badge(out, v, cap_flags, use_gamepad_prompts ? "RB" : "L");
    if (include_lightbar || (cap_flags & kCapRoofLightbar) != 0u) {
        vf_hud_add_status(out, "LIGHTBAR", v.op.roof_lightbar_on ? "ON" : "off",
                          use_gamepad_prompts ? "LB+RB" : "B",
                          v.op.roof_lightbar_on ? VfHudBadgeTone::Active : VfHudBadgeTone::Muted);
    }
    vf_hud_add_cab_lift_badge(out, v, cap_flags, use_gamepad_prompts ? "LB+D-Up" : "T");
    vf_hud_add_lock_badge(out, v, cap_flags, use_gamepad_prompts ? "LB+Y" : "K");
}

/* Build the structured Bottom-Left + Bottom-Right HUD model for any active framework vehicle. */
inline void build_vehicle_hud_model(
    const VehicleInstance& v,
    const VehicleBlueprint& bp,
    bool use_gamepad_prompts,
    VfHudViewModel& out,
    const GradeSampleResult* grade = nullptr
) {
    __builtin_memset(&out, 0, sizeof(out));
    const bool is_skid     = cstr_eq(bp.id, "dt_skidsteer_compact");
    const bool is_buggy    = cstr_eq(bp.id, "dt_buggy_maverick");
    const bool is_trencher = cstr_eq(bp.id, "dt_trencher_tx240");
    const uint32_t cap_flags = detail_hud::blueprint_cap_flags(bp);

    auto add_status = [&](const char* lbl, const char* val, const char* key, VfHudBadgeTone tone) {
        vf_hud_add_status(out, lbl, val, key, tone);
    };
    auto add_ctrl = [&](const char* act, const char* key) {
        if (out.control_count >= 10u) return;
        auto& r = out.controls[out.control_count++];
        cstr_copy(r.action, sizeof(r.action), act);
        cstr_copy(r.keycap, sizeof(r.keycap), key);
    };

    const char* meta_title = detail_hud::blueprint_short_title(bp);
    if (meta_title) {
        cstr_copy(out.title, sizeof(out.title), meta_title);
    } else if (is_skid) {
        cstr_copy(out.title, sizeof(out.title), "S70 SKID-STEER");
    } else if (is_buggy) {
        cstr_copy(out.title, sizeof(out.title), "BAJA BUGGY");
    } else if (is_trencher) {
        cstr_copy(out.title, sizeof(out.title), "STRATA TX240");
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
        cstr_copy(out.alert_banner, sizeof(out.alert_banner),
                  use_gamepad_prompts
                      ? "BICS LOCKED - PRESS [LB+Y] TO LOWER LAP BAR"
                      : "BICS LOCKED - PRESS [K] TO LOWER LAP BAR");
    } else if ((is_trencher || (cap_flags & kCapBicsInterlock) != 0u) && v.op.hydraulics_interlocked != 0u) {
        cstr_copy(out.alert_banner, sizeof(out.alert_banner),
                  use_gamepad_prompts
                      ? "HYD LOCKED - PRESS [LB+Y] TO LOWER LOCK BAR"
                      : "HYD LOCKED - PRESS [K] TO LOWER LOCK BAR");
    }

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

        vf_hud_add_lights_badge(out, v, cap_flags, use_gamepad_prompts ? "RB" : "L");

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
        add_status("TYRES", tyre_val, use_gamepad_prompts ? "LB+A" : "P", VfHudBadgeTone::Normal);

        if (grade && grade->valid) {
            char grade_val[28]{};
            format_grade_cut_fill_text(*grade, grade_val, sizeof(grade_val));
            const VfHudBadgeTone gtone = (grade->status == 0)
                ? VfHudBadgeTone::Good
                : ((grade->status > 0) ? VfHudBadgeTone::Active : VfHudBadgeTone::Warn);
            add_status(v.op.grade_follow ? "GRADE HOLD" : "GRADE",
                       grade_val,
                       use_gamepad_prompts ? "LB+LS" : "Y / ,.",
                       gtone);
        } else if (v.op.grade_follow != 0u) {
            add_status("GRADE HOLD", "ARMED",
                       use_gamepad_prompts ? "LB+LS" : "Y",
                       VfHudBadgeTone::Active);
        }

        // Bottom-Right Vanilla Dozer Controls Card
        cstr_copy(out.controls_title, sizeof(out.controls_title),
                  use_gamepad_prompts ? "CONTROLS  [PAD]" : "CONTROLS  [KB+M]");
        if (use_gamepad_prompts) {
            if (v.op.layout == SkidControlLayout::DualStickIso) {
                add_ctrl("Drive / Steer",  "LS");
                add_ctrl("Boom / Bucket",  "RS");
                add_ctrl("Look / Aux",     "LB+RS / RT LT");
            } else if (v.op.layout == SkidControlLayout::TrackLevers) {
                add_ctrl("Left / R Track", "LS / RS");
                add_ctrl("Boom / Bucket",  "LB + RS");
                add_ctrl("Aux / Grade",    "LB+D-U/D / D-L/R");
            } else {
                add_ctrl("Drive / Steer",  "LS / RT LT");
                add_ctrl("Look Camera",    "RS");
                add_ctrl("Boom / Bucket",  "LB + RS");
            }
            add_ctrl("Float / Level",     "B  /  A");
            add_ctrl("Grade Hold / Nudge","LB+LS / LB+D-L/R");
            add_ctrl("Brake / Horn",      "D-L  /  D-R");
            add_ctrl("Range / Recenter",  "D-U/D / LS Clk");
            add_ctrl("Door / BICS / Wpr", "LB+X / Y / RB");
            add_ctrl("Cam / Tool / Exit", "RS / X / Y");
        } else {
            if (v.op.layout == SkidControlLayout::TrackLevers) {
                add_ctrl("Left / R Track", "W S / E D");
                add_ctrl("Boom Lift",      "R / U");
                add_ctrl("Bucket Tilt",    "T G / Left/Right");
            } else if (v.op.layout == SkidControlLayout::FarmSimMouse) {
                add_ctrl("Drive / Steer",  "W S / A D");
                add_ctrl("Boom / Bucket",  "LMB Drag / R E");
                add_ctrl("Bucket Keys",    "T G / Left/Right");
            } else {
                add_ctrl("Drive / Steer",  "W S / A D");
                add_ctrl("Boom Lift",      "Up Dn / R E");
                add_ctrl("Bucket Tilt",    "T G / Left/Right / LMB RMB");
            }
            add_ctrl("Grade Hold / Nudge","Y / , .");
            add_ctrl("Range / Brake",     "1 2 3 / Space");
            add_ctrl("Float / Level",     "N / J");
            add_ctrl("Door / BICS / Wpr", "O / K / I");
            add_ctrl("Tool / Cam / Exit", "Q / C / F");
        }
    } else if (is_trencher) {
        // STRATA TX240 Streamlined Vanilla-Style 6-Row Status Card (RANGE, DEPTH, CHAIN, CONV, LOAD, LIGHTS)
        char range_val[28]{};
        if (v.controls.reverse_gear != 0u) {
            cstr_copy(range_val, sizeof(range_val), "REV");
        } else {
            static constexpr const char* kTxRange[3] = {"1  CREEP", "2  WORK", "3  TRAVEL"};
            cstr_copy(range_val, sizeof(range_val), kTxRange[v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u]);
        }
        add_status("RANGE", range_val, use_gamepad_prompts ? "D-U/D" : "1 2 3",
                   v.controls.reverse_gear ? VfHudBadgeTone::Warn : VfHudBadgeTone::Normal);

        char depth_val[28]{};
        if (v.trencher.live_trench_depth_m > 0.02f) {
            hud_append_f2(depth_val, sizeof(depth_val), v.trencher.live_trench_depth_m);
            hud_append(depth_val, sizeof(depth_val), " m");
        } else {
            cstr_copy(depth_val, sizeof(depth_val), "CLEAR");
        }
        if (v.trencher.depth_hold_enabled != 0u) hud_append(depth_val, sizeof(depth_val), " HOLD");
        add_status("DEPTH", depth_val, use_gamepad_prompts ? "B" : "N",
                   v.trencher.depth_hold_enabled ? VfHudBadgeTone::Good
                   : (v.trencher.live_trench_depth_m > 0.05f ? VfHudBadgeTone::Active : VfHudBadgeTone::Muted));

        const char* chn_val = "OFF";
        VfHudBadgeTone chn_tone = VfHudBadgeTone::Muted;
        if (v.op.hydraulics_interlocked != 0u) {
            chn_val = "LOCKED";
            chn_tone = VfHudBadgeTone::Warn;
        } else if (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut)) {
            chn_val = v.trencher.sawing_rock ? "ROCK SAW" : "CUT 100%";
            chn_tone = v.trencher.sawing_rock ? VfHudBadgeTone::Warn : VfHudBadgeTone::Active;
        } else if (v.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Reverse)) {
            chn_val = "REV UNCLOG";
            chn_tone = VfHudBadgeTone::Warn;
        }
        add_status("CHAIN", chn_val, use_gamepad_prompts ? "RB" : "Q", chn_tone);

        const char* conv_val = (v.trencher.conveyor_dir > 0) ? "LEFT (+X)"
                             : ((v.trencher.conveyor_dir < 0) ? "RIGHT (-X)" : "PAUSED");
        add_status("CONV", conv_val, use_gamepad_prompts ? "D-L/R" : "G",
                   (v.trencher.conveyor_dir != 0 && absf(v.trencher.conveyor_speed_mps) > 0.15f)
                       ? VfHudBadgeTone::Good : VfHudBadgeTone::Muted);

        char load_val[28]{};
        const uint32_t load_pct = static_cast<uint32_t>(clampf(v.trencher.cut_load_norm, 0.0f, 1.0f) * 100.0f + 0.5f);
        const bool cab_up = (v.trencher.cab_elev_target != 0u) || (v.trencher.cab_elev_m > 0.10f);
        VfHudBadgeTone load_tone = (load_pct >= 80u) ? VfHudBadgeTone::Warn
                                 : ((load_pct >= 25u) ? VfHudBadgeTone::Active : VfHudBadgeTone::Normal);
        const char* load_key = use_gamepad_prompts ? "LB+D-Up" : "T";
        if (v.op.hydraulics_interlocked != 0u) {
            cstr_copy(load_val, sizeof(load_val), "LOCKED");
            load_tone = VfHudBadgeTone::Warn;
            load_key = use_gamepad_prompts ? "LB+Y" : "K";
        } else {
            hud_append_u32(load_val, sizeof(load_val), load_pct);
            hud_append(load_val, sizeof(load_val), "%");
            if (cab_up) {
                hud_append(load_val, sizeof(load_val), "  CAB UP");
                if (load_tone == VfHudBadgeTone::Normal) load_tone = VfHudBadgeTone::Good;
            } else if (v.trencher.spoil_transit_m3 > 0.005f) {
                hud_append(load_val, sizeof(load_val), "  SPOIL");
            }
        }
        add_status("LOAD", load_val, load_key, load_tone);

        vf_hud_add_lights_badge(out, v, cap_flags, use_gamepad_prompts ? "X" : "L");

        if (grade && grade->valid) {
            char grade_val[28]{};
            format_grade_cut_fill_text(*grade, grade_val, sizeof(grade_val));
            const VfHudBadgeTone gtone = (grade->status == 0)
                ? VfHudBadgeTone::Good
                : ((grade->status > 0) ? VfHudBadgeTone::Active : VfHudBadgeTone::Warn);
            add_status(v.trencher.depth_hold_enabled ? "GRADE HOLD" : "GRADE",
                       grade_val, ", / .", gtone);
        }

        cstr_copy(out.controls_title, sizeof(out.controls_title),
                  use_gamepad_prompts ? "CONTROLS  [PAD]" : "CONTROLS  [KB+M]");
        if (use_gamepad_prompts) {
            if (v.op.layout == SkidControlLayout::DualStickIso) {
                add_ctrl("Drive / Steer",     "LS");
                add_ctrl("Boom / Shift",      "RS");
                add_ctrl("Look / Recenter",   "LB+RS / LS Clk");
            } else if (v.op.layout == SkidControlLayout::TrackLevers) {
                add_ctrl("Left / R Track",    "LS / RS");
                add_ctrl("Boom / Shift",      "LB + RS");
                add_ctrl("Cam / Recenter",    "RS / LS Clk");
            } else {
                add_ctrl("Drive / Steer",     "LS / RT LT");
                add_ctrl("Look / Recenter",   "RS / LS Clk");
                add_ctrl("Boom / Shift",      "LB + RS");
            }
            add_ctrl("Chain / Lights",        "RB  /  X");
            add_ctrl("Depth / Brake",         "B  /  A");
            add_ctrl("Conv / Range",          "D-L/R  /  D-U/D");
            add_ctrl("Cab / Crumber",         "LB+D-Up / D-Dn");
            add_ctrl("Layout / Horn",         "LB+D-L / D-R");
            add_ctrl("Door / Lock / Wpr",     "LB+X / Y / RB");
            add_ctrl("Cam / Exit / HUD",      "RS Clk / Y / Back");
        } else {
            if (v.op.layout == SkidControlLayout::TrackLevers) {
                add_ctrl("Left / R Track",    "W S / E D");
                add_ctrl("Boom Depth",        "R U / KP8 KP2");
                add_ctrl("Conv Shift / Dir",  "Left/Right / G");
            } else if (v.op.layout == SkidControlLayout::FarmSimMouse) {
                add_ctrl("Drive / Steer",     "W S / A D");
                add_ctrl("Boom / Shift",      "LMB Drag / R E");
                add_ctrl("Conv Shift / Dir",  "Left/Right / G");
            } else {
                add_ctrl("Drive / Steer",     "W S / A D");
                add_ctrl("Boom Depth",        "R E / Up Dn / KP8 2");
                add_ctrl("Conv Shift / Dir",  "Left/Right / G");
            }
            add_ctrl("Chain / Rev Unclog",    "Q / Shift+Q");
            add_ctrl("Cab / Crumber",         "T  /  B");
            add_ctrl("Range / Depth Hold",    "1 2 3  /  N");
            add_ctrl("Brake / Hyd Lock",      "Space  /  K");
            add_ctrl("Lights / Wpr / Horn",   "L  /  I  /  M");
            add_ctrl("Door / Layout / HUD",   "O  /  V  /  H");
            add_ctrl("Camera / Exit",         "C  /  F");
        }
    } else {
        // Baja Buggy & generic framework vehicles (capability-aware badges for third-party mods)
        if ((cap_flags & kCapSpeedRanges) != 0u) {
            char range_val[28]{};
            if (v.controls.reverse_gear != 0u) {
                cstr_copy(range_val, sizeof(range_val), "REV");
            } else {
                static constexpr const char* kGenRange[3] = {"1  CREEP", "2  WORK", "3  TRAVEL"};
                cstr_copy(range_val, sizeof(range_val), kGenRange[v.op.speed_range_idx < 3u ? v.op.speed_range_idx : 1u]);
            }
            add_status("RANGE", range_val, use_gamepad_prompts ? "D-U/D" : "1 2 3",
                       v.controls.reverse_gear ? VfHudBadgeTone::Warn : VfHudBadgeTone::Normal);
        } else {
            const char* gear_val = v.controls.reverse_gear ? "REV" : (v.controls.low_range ? "LOW" : "DRIVE");
            add_status("GEAR", gear_val, use_gamepad_prompts ? "D-Up" : "LShift",
                       v.controls.reverse_gear ? VfHudBadgeTone::Warn : VfHudBadgeTone::Normal);
        }

        vf_hud_add_cap_badges(out, v, cap_flags, use_gamepad_prompts, is_buggy);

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

        if (v.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED) {
            add_status("TRACKS", "ENGAGED", "", VfHudBadgeTone::Normal);
        } else if (cap_flags == 0u || (cap_flags & kCapTyrePressure) != 0u || kpa > 0u) {
            char tyre_val[28]{};
            hud_append_u32(tyre_val, sizeof(tyre_val), kpa);
            hud_append(tyre_val, sizeof(tyre_val), " kPa");
            add_status("TYRES", tyre_val, use_gamepad_prompts ? "LB+A" : "P", VfHudBadgeTone::Normal);
        }

        add_status("BRAKE", brake_set ? "HOLD" : "released",
                   use_gamepad_prompts ? "B" : "Space",
                   brake_set ? VfHudBadgeTone::Warn : VfHudBadgeTone::Muted);

        cstr_copy(out.controls_title, sizeof(out.controls_title),
                  use_gamepad_prompts ? "CONTROLS  [PAD]" : "CONTROLS  [KB+M]");
        if (use_gamepad_prompts) {
            add_ctrl("Drive / Steer",     "RT LT / LS");
            add_ctrl("Look / Recenter",   "RS / LS Clk");
            add_ctrl("Low Range / Brake", "D-Up / B, D-L");
            add_ctrl("Winch / Reel",      "X / LB+D-U/D");
            add_ctrl("Lights / Lightbar", "RB / LB+RB");
            add_ctrl("Tyre / Horn",       "LB+A / D-Right");
            add_ctrl("Camera / Exit",     "RS Clk / Y");
            add_ctrl("Toggle HUD",        "Back");
        } else {
            add_ctrl("Drive / Steer",     "W S / A D");
            add_ctrl("Low Range / Brake", "LShift / Space");
            add_ctrl("Winch / Reel",      "V / R T");
            add_ctrl("Lights / Lightbar", "L / B");
            add_ctrl("Tyre / Horn",       "P / M");
            add_ctrl("Camera / Exit",     "C / F");
            add_ctrl("Toggle HUD",        "H");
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

    const float res_cap = clampf(sh / 720.0f, 0.85f, 2.50f) * 1.35f;
    const float ui_s = clampf(fs / 18.0f, 0.70f, minf(2.50f, res_cap));
    const float pad = 12.0f * ui_s;
    const float row_h = fs + 7.5f * ui_s;
    const float hdr_h = fs + 12.0f * ui_s;
    const float margin = 20.0f * ui_s;
    const float shadow_off = 3.0f * ui_s;
    const float card_rnd = 5.0f * ui_s;
    const float hdr_notch = 4.0f * ui_s;
    const float border_t = maxf(1.0f, 1.5f * ui_s);
    const float div_t = maxf(1.0f, 1.0f * ui_s);
    const float key_pad_x = 6.0f * ui_s;
    const float key_h = fs + 3.0f * ui_s;
    const float key_rnd = 3.0f * ui_s;
    const float key_border_t = maxf(1.0f, 1.15f * ui_s);
    const float pill_pad_x = 6.0f * ui_s;
    const float pill_h = fs + 3.0f * ui_s;
    const float pill_rnd = 3.0f * ui_s;
    const float pill_inset = 2.0f * ui_s;
    const float body_pad_y = 6.0f * ui_s;

    // Strictly respect Dirt Town's bottom-center hotbar exclusion rect on both sides!
    const float hotbar_w = minf(sw * 0.46f, 520.0f * ui_s);
    const float hotbar_x0 = (sw - hotbar_w) * 0.5f;
    const float max_card_w = maxf(120.0f, hotbar_x0 - margin - 12.0f * ui_s);

    char fit_buf[64]{};
    auto fit_text = [&](const char* src, float max_w) -> const char* {
        if (!src || !src[0]) {
            fit_buf[0] = '\0';
            return fit_buf;
        }
        cstr_copy(fit_buf, sizeof(fit_buf), src);
        if (max_w <= 0.0f || text_w(fit_buf) <= max_w) return fit_buf;
        size_t len = 0u;
        while (fit_buf[len]) ++len;
        while (len > 1u) {
            --len;
            if (len >= 2u) {
                fit_buf[len - 1u] = '.';
                fit_buf[len] = '.';
                fit_buf[len + 1u] = '\0';
            } else {
                fit_buf[len] = '\0';
            }
            if (text_w(fit_buf) <= max_w) break;
        }
        return fit_buf;
    };

    auto draw_keycap = [&](float rx_right, float row_y, float cur_row_h, const char* key, float max_kw) -> float {
        if (!key || !key[0]) return 0.0f;
        const char* fitted = (max_kw > key_pad_x * 2.0f) ? fit_text(key, max_kw - key_pad_x * 2.0f) : key;
        const float kw = text_w(fitted) + key_pad_x * 2.0f;
        const float kh = minf(key_h, maxf(fs + 1.0f * ui_s, cur_row_h - 2.0f * ui_s));
        const float kx0 = rx_right - kw;
        const float ky0 = row_y + (cur_row_h - kh) * 0.5f;
        ops.rect_filled(ops.dl, kx0, ky0, rx_right, ky0 + kh, kKeyBg, key_rnd);
        ops.rect(ops.dl, kx0, ky0, rx_right, ky0 + kh, kKeyBorder, key_rnd, key_border_t);
        ops.text(ops.dl, kx0 + key_pad_x, ky0 + (kh - fs) * 0.5f, kKeyText, fitted);
        return kw;
    };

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
            max_val_w = maxf(max_val_w, text_w(vm.status[i].value) + (pill_pad_x * 2.0f + 2.0f * ui_s));
            if (vm.status[i].keycap[0]) {
                max_key_w = maxf(max_key_w, text_w(vm.status[i].keycap) + (key_pad_x * 2.0f + 2.0f * ui_s));
            }
        }
        const float hdr_need = text_w(vm.title) + 22.0f * ui_s + text_w(vm.header_stat);
        const float body_need = max_lbl_w + 16.0f * ui_s + max_val_w + 14.0f * ui_s + max_key_w;
        const float alert_need = has_alert ? (text_w(vm.alert_banner) + 12.0f * ui_s) : 0.0f;
        const float raw_cw = maxf(296.0f * ui_s, maxf(hdr_need, maxf(body_need, alert_need)) + pad * 2.0f);
        const float cw = minf(max_card_w, raw_cw);

        const float avail_h = maxf(hdr_h + alert_h + 24.0f * ui_s, sh - 2.0f * margin);
        float bl_row_h = row_h;
        if (vm.status_count > 0u) {
            const float need_h = hdr_h + alert_h + static_cast<float>(vm.status_count) * bl_row_h + body_pad_y * 2.0f;
            if (need_h > avail_h) {
                bl_row_h = maxf(fs + 2.0f * ui_s,
                    (avail_h - hdr_h - alert_h - body_pad_y * 2.0f) / static_cast<float>(vm.status_count));
            }
        }
        const float ch = hdr_h + alert_h + static_cast<float>(vm.status_count) * bl_row_h + body_pad_y * 2.0f;
        const float x0 = margin;
        const float y0 = maxf(margin, sh - ch - margin);
        const float x1 = x0 + cw;
        const float y1 = y0 + ch;

        // Drop shadow + paper body + charcoal header
        ops.rect_filled(ops.dl, x0 + shadow_off, y0 + shadow_off, x1 + shadow_off, y1 + shadow_off, kShadowCol, card_rnd);
        ops.rect_filled(ops.dl, x0, y0, x1, y1, kPaperBg, card_rnd);
        ops.rect_filled(ops.dl, x0, y0, x1, y0 + hdr_h, kHeaderBg, card_rnd);
        ops.rect_filled(ops.dl, x0, y0 + hdr_h - hdr_notch, x1, y0 + hdr_h, kHeaderBg, 0.0f);
        ops.rect(ops.dl, x0, y0, x1, y1, kInkBorder, card_rnd, border_t);

        // Header text: machine title on left, live speed/RPM on right (collision-guarded when tight)
        const float hdr_ty = y0 + (hdr_h - fs) * 0.5f;
        const float hdr_inner_w = maxf(24.0f * ui_s, cw - pad * 2.0f);
        const float hdr_gap = 10.0f * ui_s;
        const char* stat_str = fit_text(vm.header_stat, hdr_inner_w * 0.58f);
        const float stat_w = text_w(stat_str);
        const float stat_x = maxf(x0 + pad, x1 - pad - stat_w);
        ops.text(ops.dl, stat_x, hdr_ty, kHeaderSub, stat_str);
        const float title_max_w = stat_x - (x0 + pad) - hdr_gap;
        if (title_max_w > fs * 1.5f) {
            const char* title_str = fit_text(vm.title, title_max_w);
            ops.text(ops.dl, x0 + pad, hdr_ty, kHeaderText, title_str);
        }

        float cy = y0 + hdr_h;
        if (has_alert) {
            const float alert_inset = maxf(1.0f, 1.0f * ui_s);
            ops.rect_filled(ops.dl, x0 + alert_inset, cy, x1 - alert_inset, cy + alert_h, kWarnBg, 0.0f);
            const char* alert_str = fit_text(vm.alert_banner, hdr_inner_w);
            ops.text(ops.dl, x0 + pad, cy + (alert_h - fs) * 0.5f, kPillText, alert_str);
            cy += alert_h;
        }
        cy += body_pad_y;

        const float lbl_gap = 14.0f * ui_s;
        const float val_gap = 8.0f * ui_s;
        const float max_val_x = maxf(x0 + pad + 44.0f * ui_s, x1 - pad - max_key_w - 64.0f * ui_s);
        const float val_x = minf(x0 + pad + max_lbl_w + lbl_gap, max_val_x);
        const float lbl_max_w = maxf(24.0f * ui_s, val_x - (x0 + pad) - 6.0f * ui_s);
        for (uint32_t i = 0u; i < vm.status_count; ++i) {
            const auto& r = vm.status[i];
            if (i > 0u && ops.line) {
                ops.line(ops.dl, x0 + pad, cy, x1 - pad, cy, kDivider, div_t);
            }
            const float ty = cy + (bl_row_h - fs) * 0.5f;
            const float kw = draw_keycap(x1 - pad, cy, bl_row_h, r.keycap, maxf(48.0f * ui_s, hdr_inner_w * 0.34f));
            const float val_right_lim = x1 - pad - (kw > 0.0f ? (kw + val_gap) : 0.0f);

            const char* lbl_str = fit_text(r.label, lbl_max_w);
            ops.text(ops.dl, x0 + pad, ty, kInkLabel, lbl_str);

            if (r.tone == VfHudBadgeTone::Active || r.tone == VfHudBadgeTone::Good || r.tone == VfHudBadgeTone::Warn) {
                const uint32_t pbg = (r.tone == VfHudBadgeTone::Active) ? kActiveBg
                                   : ((r.tone == VfHudBadgeTone::Good) ? kGoodBg : kWarnBg);
                const float max_pill_txt_w = maxf(16.0f * ui_s, (val_right_lim - (val_x - pill_inset)) - pill_pad_x * 2.0f);
                const char* val_str = fit_text(r.value, max_pill_txt_w);
                const float pw = text_w(val_str) + pill_pad_x * 2.0f;
                const float ph = minf(pill_h, maxf(fs + 1.0f * ui_s, bl_row_h - 2.0f * ui_s));
                const float py = cy + (bl_row_h - ph) * 0.5f;
                const float px0 = val_x - pill_inset;
                const float px1 = minf(val_right_lim, px0 + pw);
                if (px1 > px0 + 4.0f * ui_s) {
                    ops.rect_filled(ops.dl, px0, py, px1, py + ph, pbg, pill_rnd);
                    ops.text(ops.dl, px0 + pill_pad_x, py + (ph - fs) * 0.5f, kPillText, val_str);
                }
            } else {
                const uint32_t vcol = (r.tone == VfHudBadgeTone::Muted) ? kInkMuted : kInkValue;
                const float max_val_txt_w = maxf(16.0f * ui_s, val_right_lim - val_x);
                const char* val_str = fit_text(r.value, max_val_txt_w);
                ops.text(ops.dl, val_x, ty, vcol, val_str);
            }
            cy += bl_row_h;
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
            max_key_w = maxf(max_key_w, text_w(vm.controls[i].keycap) + (key_pad_x * 2.0f + 2.0f * ui_s));
        }
        const char* hide_hint = cstr_contains_ci(vm.controls_title, "PAD") ? "[Back]" : "[H]";
        const float hdr_need = text_w(vm.controls_title) + 16.0f * ui_s + text_w(hide_hint);
        const float body_need = max_act_w + 18.0f * ui_s + max_key_w;
        const float raw_cw = maxf(268.0f * ui_s, maxf(hdr_need, body_need) + pad * 2.0f);
        const float cw = minf(max_card_w, raw_cw);

        // Leave clear vertical clearance above vanilla bottom-right Balance chip (~76-92 px scaled)
        const float bottom_clearance = maxf(84.0f * ui_s, fs * 4.6f);
        const float avail_h = maxf(hdr_h + 24.0f * ui_s, (sh - bottom_clearance) - margin);
        float br_row_h = row_h;
        const float need_h = hdr_h + static_cast<float>(vm.control_count) * br_row_h + body_pad_y * 2.0f;
        if (need_h > avail_h) {
            br_row_h = maxf(fs + 2.0f * ui_s,
                (avail_h - hdr_h - body_pad_y * 2.0f) / static_cast<float>(vm.control_count));
        }
        const float ch = hdr_h + static_cast<float>(vm.control_count) * br_row_h + body_pad_y * 2.0f;
        const float x1 = sw - margin;
        const float x0 = x1 - cw;
        const float y1_target = sh - bottom_clearance;
        const float y0 = maxf(margin, y1_target - ch);
        const float y1 = y0 + ch;

        ops.rect_filled(ops.dl, x0 + shadow_off, y0 + shadow_off, x1 + shadow_off, y1 + shadow_off, kShadowCol, card_rnd);
        ops.rect_filled(ops.dl, x0, y0, x1, y1, kPaperBg, card_rnd);
        ops.rect_filled(ops.dl, x0, y0, x1, y0 + hdr_h, kHeaderBg, card_rnd);
        ops.rect_filled(ops.dl, x0, y0 + hdr_h - hdr_notch, x1, y0 + hdr_h, kHeaderBg, 0.0f);
        ops.rect(ops.dl, x0, y0, x1, y1, kInkBorder, card_rnd, border_t);

        const float hdr_ty = y0 + (hdr_h - fs) * 0.5f;
        const float hdr_inner_w = maxf(24.0f * ui_s, cw - pad * 2.0f);
        const float hint_w = text_w(hide_hint);
        const float hint_x = maxf(x0 + pad, x1 - pad - hint_w);
        ops.text(ops.dl, hint_x, hdr_ty, kHeaderSub, hide_hint);
        const float ctitle_max_w = hint_x - (x0 + pad) - 10.0f * ui_s;
        if (ctitle_max_w > fs * 1.5f) {
            const char* ctitle_str = fit_text(vm.controls_title, ctitle_max_w);
            ops.text(ops.dl, x0 + pad, hdr_ty, kHeaderText, ctitle_str);
        }

        float cy = y0 + hdr_h + body_pad_y;
        const float key_max_w = maxf(64.0f * ui_s, hdr_inner_w * 0.56f);
        for (uint32_t i = 0u; i < vm.control_count; ++i) {
            const auto& c = vm.controls[i];
            if (i > 0u && ops.line) {
                ops.line(ops.dl, x0 + pad, cy, x1 - pad, cy, kDivider, div_t);
            }
            const float ty = cy + (br_row_h - fs) * 0.5f;
            const float kw = draw_keycap(x1 - pad, cy, br_row_h, c.keycap, key_max_w);
            const float act_max_w = maxf(24.0f * ui_s, (x1 - pad - kw - 10.0f * ui_s) - (x0 + pad));
            const char* act_str = fit_text(c.action, act_max_w);
            ops.text(ops.dl, x0 + pad, ty, kInkValue, act_str);
            cy += br_row_h;
        }
    }
}

} // namespace dt_vf
