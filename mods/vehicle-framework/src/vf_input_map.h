#pragma once
/* Dirt Town Vehicle Framework — Generalized Vanilla-Dozer Input & Gamepad Solver (vf_input_map.h)
 *
 * Pure freestanding C++20 input mapping shared between plugin_main.cpp and host unit tests.
 * Reuses Dirt Town's exact vanilla Dozer control scheme for earthmoving vehicles while keeping
 * gamepad right-stick camera look active on ALL vehicles (unless LB/dual-stick explicitly holds it).
 */

#include "vf_camera.h"
#include "vf_math.h"
#include "vf_skidsteer_controls.h"
#include <stdint.h>

namespace dt_vf {

struct GamepadRawState {
    bool connected = false;
    float lx = 0.0f, ly = 0.0f;       // Left stick: +X right, +Y down
    float rx = 0.0f, ry = 0.0f;       // Right stick: +X right, +Y down
    float lt = 0.0f, rt = 0.0f;       // Triggers: [0..1]
    bool lb = false, rb = false;
    bool btn_a = false, btn_b = false, btn_x = false, btn_y = false;
    bool dpad_up = false, dpad_down = false, dpad_left = false, dpad_right = false;
    bool ls_click = false, rs_click = false;
    bool btn_back = false;            // Back / View button (SDL_GAMEPAD_BUTTON_BACK = 4)

    bool has_any_activity() const {
        if (!connected) return false;
        return absf(lx) > 0.22f || absf(ly) > 0.22f || absf(rx) > 0.22f || absf(ry) > 0.22f
            || lt > 0.15f || rt > 0.15f
            || lb || rb || btn_a || btn_b || btn_x || btn_y
            || dpad_up || dpad_down || dpad_left || dpad_right
            || ls_click || rs_click || btn_back;
    }
};

struct VehicleKbMouseRaw {
    bool w = false, s = false, a = false, d = false;
    bool up = false, down = false, left = false, right = false;
    bool kp8 = false, kp2 = false;
    bool r = false, e = false, t = false, g = false;
    bool z = false, x = false, u = false;
    bool comma = false, period = false;
    bool space = false;
    bool lmb = false, rmb = false;
    bool ui_wants_mouse = false;
    float mouse_dx = 0.0f, mouse_dy = 0.0f;
};

struct MappedVehicleInputs {
    float drive_cmd  = 0.0f;   // [-1..+1] +forward, -reverse/brake
    float steer_cmd  = 0.0f;   // [-1..+1] +left, -right (canonical +X left)
    float boom_cmd   = 0.0f;   // [-1..+1] +raise, -lower
    float bucket_cmd = 0.0f;   // [-1..+1] +dump, -curl
    float aux_cmd    = 0.0f;   // [-1..+1]
    float handbrake  = 0.0f;   // [0..1]
    float cam_stick_x = 0.0f;  // Shaped right-stick camera look X (+ right)
    float cam_stick_y = 0.0f;  // Shaped right-stick camera look Y (+ down)
    float winch_reel  = 0.0f;  // [-1..+1] -1 = reel in (LB+D-Up), +1 = pay out (LB+D-Down)
    float grade_nudge = 0.0f;  // [-1..+1] S70 bucket grade nudge (LB+D-Left/Right or ,/.)
};

/* Complete non-conflicting gamepad rising-edge & held chord outputs across all VF vehicles.
 * Plain (!LB) buttons and LB+chords are strictly disjoint so every KB+M feature has 1:1 pad parity:
 *   - All VF vehicles: Y (!LB) = enter_exit, Back (!LB) = toggle_hud, RS/LS Click (!LB) = cam/recenter,
 *                      LB+D-Left (TX240/generic) or LB+B / LB+Back (S70) = cycle_layout.
 *   - TX240: LB+D-Up = cab_lift, LB+D-Down = crumber_fold, LB+Y = safety_lock, LB+X = cab_door,
 *            LB+RB = wiper, LB+D-Right = horn, LB+D-Left = cycle_layout, Back = toggle_hud.
 *   - Baja:  LB+D-Up/Down = winch_reel (-1/+1), LB+RB = roof_lightbar, LB+A = tyre_pressure, D-Up (!LB) = low_range.
 *   - S70:   LB+X = cab_door, LB+Y = safety_lock, LB+RB = wiper, LB+LS Click = grade_follow,
 *            LB+D-Left/Right = grade_nudge (-1/+1), LB+A = tyre_pressure. */
struct VfPadActions {
    // Universal actions (all VF vehicles + on-foot boarding)
    bool enter_exit = false;        // Y tap (!LB)
    bool toggle_hud = false;        // Back / View tap (!LB)
    bool cycle_camera = false;      // RS Click (!LB)
    bool recenter_camera = false;   // LS Click (!LB)
    bool cycle_layout = false;      // LB + D-Left (TX240 / generic) or LB + B / LB + Back (S70)

    // Lighting, cab, safety & utility
    bool lights = false;            // RB (!LB) on S70/Baja; X (!LB) on TX240
    bool roof_lightbar = false;     // LB + RB on Baja / non-excavation lightbar vehicles
    bool wiper = false;             // LB + RB on S70 / TX240
    bool cab_door = false;          // LB + X on S70 / TX240
    bool safety_lock = false;       // LB + Y on S70 / TX240
    bool tyre_pressure = false;     // LB + A on S70 / Baja (keeps Y conflict-free for enter_exit!)
    bool horn_pressed = false;      // D-Right (!LB) on S70/Baja; LB + D-Right on TX240
    bool horn_held = false;         // Continuous horn hold matching horn_pressed chord

    // Speed range / drivetrain / brake
    bool range_up = false;          // D-Up (!LB) on S70 / TX240
    bool range_down = false;        // D-Down (!LB) on S70 / TX240
    bool low_range_held = false;    // D-Up (!LB) hold on Baja / non-range vehicles
    bool handbrake_pressed = false; // D-Left (!LB) on S70; A (!LB) on TX240; B or D-Left (!LB) on Baja

    // S70 Skid-Steer specific
    bool boom_float = false;        // B (!LB) on S70
    bool auto_level = false;        // A (!LB) on S70
    bool grade_follow = false;      // LB + LS Click on S70
    bool quick_attach = false;      // X (!LB) on S70
    float grade_nudge = 0.0f;       // [-1..+1] LB + D-Right (+1) / LB + D-Left (-1) on S70

    // TX240 Trencher specific
    bool chain_clutch = false;      // RB (!LB) on TX240
    bool depth_hold = false;        // B (!LB) on TX240
    bool conveyor_left = false;     // D-Left (!LB) on TX240
    bool conveyor_right = false;    // D-Right (!LB) on TX240
    bool cab_lift = false;          // LB + D-Up on TX240
    bool crumber_fold = false;      // LB + D-Down on TX240

    // Baja Buggy / winch vehicles specific
    bool winch_toggle = false;      // X (!LB) on Baja / non-skidsteer/non-trencher
    float winch_reel = 0.0f;        // [-1..+1] LB + D-Up (-1 reel in) / LB + D-Down (+1 pay out)
};

inline VfPadActions map_gamepad_actions(
    const GamepadRawState& pad,
    const GamepadRawState& prev,
    bool is_skidsteer,
    bool is_trencher = false
) {
    VfPadActions a{};
    if (!pad.connected) return a;

    const bool lb        = pad.lb;
    const bool a_edge    = pad.btn_a      && !prev.btn_a;
    const bool b_edge    = pad.btn_b      && !prev.btn_b;
    const bool x_edge    = pad.btn_x      && !prev.btn_x;
    const bool y_edge    = pad.btn_y      && !prev.btn_y;
    const bool rb_edge   = pad.rb         && !prev.rb;
    const bool ls_edge   = pad.ls_click   && !prev.ls_click;
    const bool rs_edge   = pad.rs_click   && !prev.rs_click;
    const bool back_edge = pad.btn_back   && !prev.btn_back;
    const bool du_edge   = pad.dpad_up    && !prev.dpad_up;
    const bool dd_edge   = pad.dpad_down  && !prev.dpad_down;
    const bool dl_edge   = pad.dpad_left  && !prev.dpad_left;
    const bool dr_edge   = pad.dpad_right && !prev.dpad_right;

    // Universal actions
    a.enter_exit      = !lb && y_edge;
    a.toggle_hud      = !lb && back_edge;
    a.cycle_camera    = !lb && rs_edge;
    a.recenter_camera = !lb && ls_edge;

    if (is_skidsteer) {
        a.lights            = !lb && rb_edge;
        a.wiper             =  lb && rb_edge;
        a.cab_door          =  lb && x_edge;
        a.safety_lock       =  lb && y_edge;
        a.tyre_pressure     =  lb && a_edge;
        a.cycle_layout      = (lb && b_edge) || (lb && back_edge);
        a.horn_pressed      = !lb && dr_edge;
        a.horn_held         = !lb && pad.dpad_right;
        a.range_up          = !lb && du_edge;
        a.range_down        = !lb && dd_edge;
        a.handbrake_pressed = !lb && dl_edge;
        a.boom_float        = !lb && b_edge;
        a.auto_level        = !lb && a_edge;
        a.grade_follow      =  lb && ls_edge;
        a.quick_attach      = !lb && x_edge;
        if (lb) {
            a.grade_nudge = (pad.dpad_right ? 1.0f : 0.0f) - (pad.dpad_left ? 1.0f : 0.0f);
        }
    } else if (is_trencher) {
        a.lights            = !lb && x_edge;
        a.wiper             =  lb && rb_edge;
        a.cab_door          =  lb && x_edge;
        a.safety_lock       =  lb && y_edge;
        a.cycle_layout      = (lb && dl_edge) || (lb && back_edge);
        a.horn_pressed      =  lb && dr_edge;
        a.horn_held         =  lb && pad.dpad_right;
        a.range_up          = !lb && du_edge;
        a.range_down        = !lb && dd_edge;
        a.handbrake_pressed = !lb && a_edge;
        a.chain_clutch      = !lb && rb_edge;
        a.depth_hold        = !lb && b_edge;
        a.conveyor_left     = !lb && dl_edge;
        a.conveyor_right    = !lb && dr_edge;
        a.cab_lift          =  lb && du_edge;
        a.crumber_fold      =  lb && dd_edge;
    } else {
        // Baja Buggy & generic wheeled/utility vehicles
        a.lights            = !lb && rb_edge;
        a.roof_lightbar     =  lb && rb_edge;
        a.tyre_pressure     =  lb && a_edge;
        a.cycle_layout      = (lb && dl_edge) || (lb && back_edge);
        a.horn_pressed      = !lb && dr_edge;
        a.horn_held         = !lb && pad.dpad_right;
        a.low_range_held    = !lb && pad.dpad_up;
        a.handbrake_pressed = b_edge || (!lb && dl_edge);
        a.winch_toggle      = !lb && x_edge;
        if (lb) {
            a.winch_reel = (pad.dpad_down ? 1.0f : 0.0f) - (pad.dpad_up ? 1.0f : 0.0f);
        }
    }
    return a;
}

/* Apply radial deadzone to a 2D gamepad stick for crisp vehicle/hydraulic axes. */
inline void shape_control_stick(float raw_x, float raw_y, float& out_x, float& out_y, float deadzone = 0.16f) {
    const float r = sqrtf_fast(raw_x * raw_x + raw_y * raw_y);
    if (r <= deadzone || !isfinite_f(r)) {
        out_x = 0.0f;
        out_y = 0.0f;
        return;
    }
    const float mag = clampf((r - deadzone) / maxf(1.0f - deadzone, 0.05f), 0.0f, 1.0f);
    const float inv = 1.0f / r;
    out_x = raw_x * inv * mag;
    out_y = raw_y * inv * mag;
}

/* Solve unified KB+M + Gamepad inputs matching Dirt Town's vanilla Dozer scheme:
 *   - KB+M: W/S Drive, A/D Steer, Up/Down (Up=Raise, Down=Lower) + R/E Boom,
 *           Right/Left + LMB/RMB (LMB=Curl, RMB=Dump) + T/G Bucket, Space Brake.
 *   - Gamepad (Default Vanilla Dozer / Hold LB):
 *           LS (or RT/LT) Drive/Steer, RS = Camera Look (always active when LB not held!),
 *           LB + RS = Boom (-RS y = Raise) & Bucket (+RS x = Dump), D-Pad Left = Brake.
 *   - Alternate opt-in layouts (FarmSimMouse, TrackLevers, DualStickIso) remain fully supported. */
inline MappedVehicleInputs map_vehicle_controls(
    bool is_skidsteer,
    SkidControlLayout layout,
    const VehicleKbMouseRaw& kb,
    const GamepadRawState& pad,
    bool is_trencher = false
) {
    MappedVehicleInputs out{};
    float drive_cmd = (kb.w ? 1.0f : 0.0f) - (kb.s ? 1.0f : 0.0f);
    float steer_cmd = (kb.a ? 1.0f : 0.0f) - (kb.d ? 1.0f : 0.0f);
    float boom_cmd  = 0.0f;
    float bkt_cmd   = 0.0f;
    float aux_cmd   = (kb.z ? 1.0f : 0.0f) - ((kb.x || kb.u) ? 1.0f : 0.0f);

    float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
    if (pad.connected) {
        shape_control_stick(pad.lx, pad.ly, lx, ly, 0.16f);
        shape_control_stick(pad.rx, pad.ry, rx, ry, 0.16f);
    }

    bool rs_controls_camera = pad.connected;

    if (is_skidsteer) {
        // Vanilla Dozer KB+M bindings:
        //   Boom Lift:   Up / R = Raise (+1), Down / E = Lower (-1)
        //   Bucket Curl: Right / T / RMB = Dump (+1), Left / G / LMB = Curl (-1)
        const bool mouse_curl_ok = !kb.ui_wants_mouse && (layout != SkidControlLayout::FarmSimMouse);
        const float kb_boom = ((kb.up || kb.r) ? 1.0f : 0.0f) - ((kb.down || kb.e) ? 1.0f : 0.0f);
        const float kb_bkt  = ((kb.right || kb.t || (mouse_curl_ok && kb.rmb)) ? 1.0f : 0.0f)
                            - ((kb.left  || kb.g || (mouse_curl_ok && kb.lmb)) ? 1.0f : 0.0f);
        boom_cmd = kb_boom;
        bkt_cmd  = kb_bkt;

        switch (layout) {
        case SkidControlLayout::ClassicKb:
        case SkidControlLayout::PadHoldLb:
            if (pad.connected) {
                // Exact Vanilla Dozer "hold LB" gamepad scheme:
                //   LS drives/steers (plus RT-LT trigger throttle fallback so both styles feel effortless!)
                //   RS moves camera freely when LB is NOT held; LB + RS operates Boom & Bucket!
                const float trig_drive = pad.rt - pad.lt;
                const float stick_drive = -ly;
                const float pad_drive = (absf(stick_drive) >= absf(trig_drive)) ? stick_drive : trig_drive;
                drive_cmd = clampf(drive_cmd + pad_drive, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f); // -RS y (up) = Raise boom
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);  // +RS x (right) = Dump, -RS x (left) = Curl
                    if (pad.dpad_up) aux_cmd = 1.0f;
                    else if (pad.dpad_down) aux_cmd = -1.0f;
                }
            }
            break;

        case SkidControlLayout::FarmSimMouse:
            if (kb.lmb && !kb.ui_wants_mouse) {
                boom_cmd = clampf(boom_cmd - kb.mouse_dy * 0.045f, -1.0f, 1.0f);
                bkt_cmd  = clampf(bkt_cmd  + kb.mouse_dx * 0.045f, -1.0f, 1.0f);
            }
            if (pad.connected) {
                const float trig_drive = pad.rt - pad.lt;
                const float pad_drive = (absf(-ly) >= absf(trig_drive)) ? -ly : trig_drive;
                drive_cmd = clampf(drive_cmd + pad_drive, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                    if (pad.dpad_up) aux_cmd = 1.0f;
                    else if (pad.dpad_down) aux_cmd = -1.0f;
                }
            }
            break;

        case SkidControlLayout::TrackLevers: {
            // Independent Left Track (W/S or LS) & Right Track (Up/Down or E/D or RS).
            // On gamepad, hold LB + RS to operate Boom (-RS y) & Bucket (+RS x) cleanly (matching PadHoldLb).
            const float left_t  = (kb.w ? 1.0f : 0.0f) - (kb.s ? 1.0f : 0.0f);
            const float right_t = ((kb.e || kb.up) ? 1.0f : 0.0f) - ((kb.d || kb.down) ? 1.0f : 0.0f);
            drive_cmd = clampf((left_t + right_t) * 0.5f, -1.0f, 1.0f);
            steer_cmd = clampf((right_t - left_t) * 0.75f, -1.0f, 1.0f);
            boom_cmd  = (kb.r ? 1.0f : 0.0f) - (kb.u ? 1.0f : 0.0f);
            bkt_cmd   = ((kb.t || kb.right) ? 1.0f : 0.0f) - ((kb.g || kb.left) ? 1.0f : 0.0f);
            if (pad.connected) {
                rs_controls_camera = false;
                if (pad.lb) {
                    // Hold LB + RS operates Boom (-RS y = Raise) & Bucket (+RS x = Dump); LS creeps smoothly.
                    drive_cmd = clampf(drive_cmd - ly, -1.0f, 1.0f);
                    steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                    if (pad.dpad_up) aux_cmd = 1.0f;
                    else if (pad.dpad_down) aux_cmd = -1.0f;
                } else {
                    const float pl = -ly;
                    const float pr = -ry;
                    drive_cmd = clampf(drive_cmd + (pl + pr) * 0.5f, -1.0f, 1.0f);
                    steer_cmd = clampf(steer_cmd + (pr - pl) * 0.75f, -1.0f, 1.0f);
                }
            }
            break;
        }

        case SkidControlLayout::DualStickIso:
            if (pad.connected) {
                drive_cmd = clampf(drive_cmd - ly, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    // Hold LB in DualStickIso switches RS to camera look and D-Pad Up/Down to aux hydraulics.
                    rs_controls_camera = true;
                    if (pad.dpad_up) aux_cmd = 1.0f;
                    else if (pad.dpad_down) aux_cmd = -1.0f;
                } else {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                }
                // Analog triggers RT / LT drive bi-directional aux flow (keeps RB strictly for lights!)
                aux_cmd = clampf(aux_cmd + (pad.rt - pad.lt), -1.0f, 1.0f);
            }
            break;
        }

        float grade_nudge = (kb.comma ? 1.0f : 0.0f) - (kb.period ? 1.0f : 0.0f);
        if (pad.connected && pad.lb) {
            grade_nudge += (pad.dpad_right ? 1.0f : 0.0f) - (pad.dpad_left ? 1.0f : 0.0f);
        }
        grade_nudge = clampf(grade_nudge, -1.0f, 1.0f);
        bkt_cmd += grade_nudge * 0.45f;
        out.grade_nudge = grade_nudge;

        // Vanilla Dozer brake: Space on KB, D-Pad Left (!LB) on Gamepad (B toggles Boom Float; LB+D-Left nudges grade!)
        out.handbrake = (kb.space || (pad.connected && !pad.lb && pad.dpad_left)) ? 1.0f : 0.0f;
    } else if (is_trencher) {
        // STRATA TX240 Tracked Rock Trencher controls (v2 one-handed KB+M + Gamepad):
        //   W/S Drive, A/D Differential Steer, R/E or Up/Down or Numpad 8/2 Boom Pitch,
        //   Left/Right Conveyor Lateral Shift (G = conveyor discharge dir, T = +0.72 m cab lift, B = crumber fold),
        //   Space / Gamepad A = Brake, RS = Camera Orbit, LB + RS = Boom & Conveyor Shift.
        const float kb_boom  = ((kb.up || kb.kp8 || kb.r) ? 1.0f : 0.0f)
                             - ((kb.down || kb.kp2 || kb.e) ? 1.0f : 0.0f);
        const float kb_shift = (kb.right ? 1.0f : 0.0f) - (kb.left ? 1.0f : 0.0f);
        boom_cmd = kb_boom;
        bkt_cmd  = kb_shift;

        switch (layout) {
        case SkidControlLayout::ClassicKb:
        case SkidControlLayout::PadHoldLb:
            if (pad.connected) {
                const float trig_drive = pad.rt - pad.lt;
                const float stick_drive = -ly;
                const float pad_drive = (absf(stick_drive) >= absf(trig_drive)) ? stick_drive : trig_drive;
                drive_cmd = clampf(drive_cmd + pad_drive, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                }
            }
            break;

        case SkidControlLayout::FarmSimMouse:
            if (kb.lmb && !kb.ui_wants_mouse) {
                boom_cmd = clampf(boom_cmd - kb.mouse_dy * 0.045f, -1.0f, 1.0f);
                bkt_cmd  = clampf(bkt_cmd  + kb.mouse_dx * 0.045f, -1.0f, 1.0f);
            }
            if (pad.connected) {
                const float trig_drive = pad.rt - pad.lt;
                const float pad_drive = (absf(-ly) >= absf(trig_drive)) ? -ly : trig_drive;
                drive_cmd = clampf(drive_cmd + pad_drive, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                }
            }
            break;

        case SkidControlLayout::TrackLevers: {
            const float left_t  = (kb.w ? 1.0f : 0.0f) - (kb.s ? 1.0f : 0.0f);
            const float right_t = ((kb.e || kb.up) ? 1.0f : 0.0f) - ((kb.d || kb.down) ? 1.0f : 0.0f);
            drive_cmd = clampf((left_t + right_t) * 0.5f, -1.0f, 1.0f);
            steer_cmd = clampf((right_t - left_t) * 0.75f, -1.0f, 1.0f);
            boom_cmd  = ((kb.r || kb.kp8) ? 1.0f : 0.0f) - ((kb.u || kb.kp2) ? 1.0f : 0.0f);
            bkt_cmd   = (kb.right ? 1.0f : 0.0f) - (kb.left ? 1.0f : 0.0f);
            if (pad.connected) {
                rs_controls_camera = false;
                if (pad.lb) {
                    drive_cmd = clampf(drive_cmd - ly, -1.0f, 1.0f);
                    steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                } else {
                    const float pl = -ly;
                    const float pr = -ry;
                    drive_cmd = clampf(drive_cmd + (pl + pr) * 0.5f, -1.0f, 1.0f);
                    steer_cmd = clampf(steer_cmd + (pr - pl) * 0.75f, -1.0f, 1.0f);
                }
            }
            break;
        }

        case SkidControlLayout::DualStickIso:
            if (pad.connected) {
                drive_cmd = clampf(drive_cmd - ly, -1.0f, 1.0f);
                steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
                if (pad.lb) {
                    rs_controls_camera = true;
                } else {
                    rs_controls_camera = false;
                    boom_cmd = clampf(boom_cmd - ry, -1.0f, 1.0f);
                    bkt_cmd  = clampf(bkt_cmd + rx, -1.0f, 1.0f);
                }
            }
            break;
        }

        // Keep D-Pad Left/Right free for Conveyor Discharge L/R on TX240 gamepad!
        out.handbrake = (kb.space || (pad.connected && pad.btn_a)) ? 1.0f : 0.0f;
    } else {
        // Non-skidsteer vehicles (Baja Buggy, trucks, utility vehicles): RT/LT or LS drives, LS steers, RS always moves camera!
        if (pad.connected) {
            const float trig_drive = pad.rt - pad.lt;
            const float pad_drive = (absf(trig_drive) >= 0.05f) ? trig_drive : (-ly * 0.85f);
            drive_cmd = clampf(drive_cmd + pad_drive, -1.0f, 1.0f);
            steer_cmd = clampf(steer_cmd - lx, -1.0f, 1.0f);
            if (pad.lb) {
                // LB + D-Up reels winch IN (-1), LB + D-Down pays winch OUT (+1)
                out.winch_reel = (pad.dpad_down ? 1.0f : 0.0f) - (pad.dpad_up ? 1.0f : 0.0f);
            }
        }
        out.handbrake = (kb.space || (pad.connected && (pad.btn_b || (!pad.lb && pad.dpad_left)))) ? 1.0f : 0.0f;
    }

    if (rs_controls_camera && pad.connected) {
        // Shape right-stick look with exact Dirt Town controls.toml [pad] deadzone (0.25) & curve (1.5)
        shape_gamepad_look_stick(pad.rx, pad.ry, out.cam_stick_x, out.cam_stick_y, 0.25f);
    }

    out.drive_cmd  = clampf(drive_cmd, -1.0f, 1.0f);
    out.steer_cmd  = clampf(steer_cmd, -1.0f, 1.0f);
    out.boom_cmd   = clampf(boom_cmd, -1.0f, 1.0f);
    out.bucket_cmd = clampf(bkt_cmd, -1.0f, 1.0f);
    out.aux_cmd    = clampf(aux_cmd, -1.0f, 1.0f);
    return out;
}

} // namespace dt_vf
