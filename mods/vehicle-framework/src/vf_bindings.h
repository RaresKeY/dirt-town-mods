#pragma once
/* Dirt Town Vehicle Framework — Freestanding Rebindable Controls & TOML Persistence (vf_bindings.h)
 *
 * Zero CRT / STL / heap usage; safe under -ffreestanding -fno-exceptions -fno-rtti
 * and -Wframe-larger-than=3584. Shared 1:1 between vehicle_framework.dll and host tests.
 *
 * Supports keyboard, mouse, gamepad buttons, sticks, triggers, and LB+Button gamepad chords
 * (`BindKind::PadChordBtn`) with automatic chord-conflict suppression and ghost-edge guards.
 */

#include <stddef.h>
#include <stdint.h>

#include "vf_input_map.h"
#include "vf_math.h"
#include "vf_skidsteer_controls.h"

namespace dt_vf {

inline constexpr uint8_t kVfLayoutCount = 5u;
inline constexpr uint16_t kSdlPadBtnLb = 9u;
inline constexpr uint16_t kSdlPadBtnCount = 15u;
inline constexpr uint16_t kSdlScancodeEsc = 41u;

inline const char* vf_layout_short_name(SkidControlLayout l) {
    switch (l) {
        case SkidControlLayout::ClassicKb:    return "DirtTown Dozer";
        case SkidControlLayout::FarmSimMouse: return "FarmSim Mouse";
        case SkidControlLayout::TrackLevers:  return "Track Levers";
        case SkidControlLayout::PadHoldLb:    return "Pad Hold LB";
        case SkidControlLayout::DualStickIso: return "Dual-Stick ISO";
        default:                              return "DirtTown Dozer";
    }
}

enum class BindKind : uint8_t {
    None        = 0,
    Key         = 1, // SDL scancode (0..511)
    MouseBtn    = 2, // SDL mouse button (1=LMB, 2=MMB, 3=RMB, 4=Mouse4, 5=Mouse5)
    PadBtn      = 3, // SDL gamepad button (0..14)
    PadAxisNeg  = 4, // SDL gamepad axis 0..3 (< -deadzone)
    PadAxisPos  = 5, // SDL gamepad axis 0..3 (> +deadzone)
    PadTrigger  = 6, // SDL gamepad trigger axis 4 (LT) or 5 (RT)
    PadChordBtn = 7, // LB (button 9) held + SDL gamepad button (0..14, excluding 9)
};

struct BindSlot {
    BindKind kind = BindKind::None;
    uint16_t code = 0u;

    constexpr bool is_empty() const { return kind == BindKind::None; }
    constexpr bool operator==(const BindSlot& o) const { return kind == o.kind && code == o.code; }
    constexpr bool operator!=(const BindSlot& o) const { return !(*this == o); }
};

inline constexpr BindSlot kNoBind{BindKind::None, 0u};
constexpr BindSlot key_bind(uint16_t sc)       { return (sc < 512u) ? BindSlot{BindKind::Key, sc} : kNoBind; }
constexpr BindSlot mouse_bind(uint16_t btn)    { return (btn >= 1u && btn <= 8u) ? BindSlot{BindKind::MouseBtn, btn} : kNoBind; }
constexpr BindSlot pad_btn(uint16_t btn)       { return (btn < kSdlPadBtnCount) ? BindSlot{BindKind::PadBtn, btn} : kNoBind; }
constexpr BindSlot pad_axis_neg(uint16_t ax)   { return (ax < 4u) ? BindSlot{BindKind::PadAxisNeg, ax} : kNoBind; }
constexpr BindSlot pad_axis_pos(uint16_t ax)   { return (ax < 4u) ? BindSlot{BindKind::PadAxisPos, ax} : kNoBind; }
constexpr BindSlot pad_trig(uint16_t ax)       { return (ax == 4u || ax == 5u) ? BindSlot{BindKind::PadTrigger, ax} : kNoBind; }
constexpr BindSlot pad_chord_btn(uint16_t btn) {
    return (btn < kSdlPadBtnCount && btn != kSdlPadBtnLb) ? BindSlot{BindKind::PadChordBtn, btn} : kNoBind;
}

enum VfSectionId : uint8_t {
    SecGeneral  = 0,
    SecLoader   = 1,
    SecOffroad  = 2,
    SecTrencher = 3,
    VfSectionCount = 4,
};

inline const char* vf_section_title(uint8_t sec) {
    switch (sec) {
        case SecGeneral:  return "MOD VEHICLES - GENERAL";
        case SecLoader:   return "SKID-STEER / LOADER (S70)";
        case SecOffroad:  return "OFF-ROAD / BUGGY (BAJA)";
        case SecTrencher: return "ROCK TRENCHER (TX240)";
        default:          return "MOD VEHICLES";
    }
}

enum VfActionId : uint8_t {
    // Section 0: MOD VEHICLES - GENERAL
    BoardExit = 0,
    CameraCycle,
    CameraRecenter,
    LightsBeacon,
    Horn,
    Handbrake,
    CabDoor,
    Wiper,
    TyrePressure,
    ControlsHud,
    CycleLayout,

    // Section 1: SKID-STEER / LOADER (S70)
    Range1,
    Range2,
    Range3,
    RangeCycle,
    BoomRaise,
    BoomLower,
    BucketDump,
    BucketCurl,
    BoomFloat,
    AutoLevel,
    GradeFollow,
    BicsLapBar,
    QuickAttach,
    GradeNudgeUp,
    GradeNudgeDown,

    // Section 2: OFF-ROAD / BUGGY (BAJA)
    LowRangeHold,
    RoofLightbar,
    WinchToggle,
    WinchReelIn,
    WinchReelOut,

    // Section 3: ROCK TRENCHER (TX240)
    ChainToggle,
    ConveyorDir,
    CabLift,
    CrumberFold,
    DepthHold,

    VfActionCount
};

static_assert(VfActionCount <= 64, "VfActionId bitmask must fit in uint64_t");

struct VfActionDef {
    VfActionId id;
    VfSectionId section;
    const char* key_id;
    const char* label;
    bool analog;
    bool edge_action;
};

inline constexpr VfActionDef kVfActionDefs[VfActionCount] = {
    // SecGeneral
    {BoardExit,      SecGeneral,  "board_exit",       "Enter / exit vehicle",   false, true},
    {CameraCycle,    SecGeneral,  "camera_cycle",     "Camera (chase / cab)",   false, true},
    {CameraRecenter, SecGeneral,  "camera_recenter",  "Recenter camera",        false, true},
    {LightsBeacon,   SecGeneral,  "lights_beacon",    "Work lights & beacon",   false, true},
    {Horn,           SecGeneral,  "horn",             "Horn",                   false, false},
    {Handbrake,      SecGeneral,  "handbrake",        "Handbrake / park",       false, false},
    {CabDoor,        SecGeneral,  "cab_door",         "Cab door open / close",  false, true},
    {Wiper,          SecGeneral,  "wiper",            "Windshield wiper",       false, true},
    {TyrePressure,   SecGeneral,  "tyre_pressure",    "Cycle tyre pressure",    false, true},
    {ControlsHud,    SecGeneral,  "controls_hud",     "Toggle controls HUD",    false, true},
    {CycleLayout,    SecGeneral,  "cycle_layout",     "Cycle control preset",   false, true},

    // SecLoader
    {Range1,         SecLoader,   "range_1",          "Speed range 1 (Creep)",  false, true},
    {Range2,         SecLoader,   "range_2",          "Speed range 2 (Work)",   false, true},
    {Range3,         SecLoader,   "range_3",          "Speed range 3 (Travel)", false, true},
    {RangeCycle,     SecLoader,   "range_cycle",      "Cycle speed range",      false, true},
    {BoomRaise,      SecLoader,   "boom_raise",       "Boom raise",             true,  false},
    {BoomLower,      SecLoader,   "boom_lower",       "Boom lower",             true,  false},
    {BucketDump,     SecLoader,   "bucket_dump",      "Bucket dump",            true,  false},
    {BucketCurl,     SecLoader,   "bucket_curl",      "Bucket curl",            true,  false},
    {BoomFloat,      SecLoader,   "boom_float",       "Boom float (toggle)",    false, true},
    {AutoLevel,      SecLoader,   "auto_level",       "Auto-level bucket",      false, true},
    {GradeFollow,    SecLoader,   "grade_follow",     "Grade follow (toggle)",  false, true},
    {BicsLapBar,     SecLoader,   "bics_lap_bar",     "BICS lap bar lock",      false, true},
    {QuickAttach,    SecLoader,   "quick_attach",     "Quick-attach swap",      false, true},
    {GradeNudgeUp,   SecLoader,   "grade_nudge_up",   "Grade nudge up",         false, false},
    {GradeNudgeDown, SecLoader,   "grade_nudge_down", "Grade nudge down",       false, false},

    // SecOffroad
    {LowRangeHold,   SecOffroad,  "low_range_hold",   "Low range (hold)",       false, false},
    {RoofLightbar,   SecOffroad,  "roof_lightbar",    "Roof LED lightbar",      false, true},
    {WinchToggle,    SecOffroad,  "winch_toggle",     "Winch attach / release", false, true},
    {WinchReelIn,    SecOffroad,  "winch_reel_in",    "Winch reel in",          false, false},
    {WinchReelOut,   SecOffroad,  "winch_reel_out",   "Winch reel out",         false, false},

    // SecTrencher
    {ChainToggle,    SecTrencher, "chain_toggle",     "Rock chain clutch",      false, true},
    {ConveyorDir,    SecTrencher, "conveyor_dir",     "Conveyor direction",     false, true},
    {CabLift,        SecTrencher, "cab_lift",         "Elevating cab lift",     false, true},
    {CrumberFold,    SecTrencher, "crumber_fold",     "Crumber shoe fold",      false, true},
    {DepthHold,      SecTrencher, "depth_hold",       "Boom depth hold",        false, true},
};

struct VfActionBind {
    BindSlot kb[2]{};
    BindSlot pad[2]{};
};

namespace bind_detail {

struct StrCursor {
    char* dst = nullptr;
    size_t cap = 0u;
    size_t len = 0u;

    void put(char c) {
        if (dst && len + 1u < cap) {
            dst[len++] = c;
            dst[len] = '\0';
        }
    }
    void puts(const char* s) {
        if (!dst || !s || cap == 0u) return;
        while (*s && len + 1u < cap) dst[len++] = *s++;
        dst[len] = '\0';
    }
    void put_u32(uint32_t v) {
        char tmp[12];
        int n = 0;
        if (v == 0u) tmp[n++] = '0';
        while (v > 0u && n < 11) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
        while (n > 0) put(tmp[--n]);
    }
};

struct NamedScancode {
    uint16_t sc;
    const char* disp;
    const char* tok;
};

inline constexpr NamedScancode kNamedKeys[] = {
    {4, "A", "A"}, {5, "B", "B"}, {6, "C", "C"}, {7, "D", "D"}, {8, "E", "E"},
    {9, "F", "F"}, {10, "G", "G"}, {11, "H", "H"}, {12, "I", "I"}, {13, "J", "J"},
    {14, "K", "K"}, {15, "L", "L"}, {16, "M", "M"}, {17, "N", "N"}, {18, "O", "O"},
    {19, "P", "P"}, {20, "Q", "Q"}, {21, "R", "R"}, {22, "S", "S"}, {23, "T", "T"},
    {24, "U", "U"}, {25, "V", "V"}, {26, "W", "W"}, {27, "X", "X"}, {28, "Y", "Y"},
    {29, "Z", "Z"},
    {30, "1", "1"}, {31, "2", "2"}, {32, "3", "3"}, {33, "4", "4"}, {34, "5", "5"},
    {35, "6", "6"}, {36, "7", "7"}, {37, "8", "8"}, {38, "9", "9"}, {39, "0", "0"},
    {40, "Enter", "Enter"}, {42, "Backspace", "Backspace"}, {43, "Tab", "Tab"}, {44, "Space", "Space"},
    {45, "-", "Minus"}, {46, "=", "Equals"}, {47, "[", "LBracket"}, {48, "]", "RBracket"},
    {51, ";", "Semicolon"}, {52, "'", "Apostrophe"}, {53, "`", "Grave"},
    {54, ",", "Comma"}, {55, ".", "Period"}, {56, "/", "Slash"}, {57, "CapsLock", "CapsLock"},
    {58, "F1", "F1"}, {59, "F2", "F2"}, {60, "F3", "F3"}, {61, "F4", "F4"},
    {62, "F5", "F5"}, {63, "F6", "F6"}, {64, "F7", "F7"}, {65, "F8", "F8"},
    {66, "F9", "F9"}, {67, "F10", "F10"}, {68, "F11", "F11"}, {69, "F12", "F12"},
    {73, "Insert", "Insert"}, {74, "Home", "Home"}, {75, "PgUp", "PgUp"},
    {76, "Delete", "Delete"}, {77, "End", "End"}, {78, "PgDn", "PgDn"},
    {79, "Right", "Right"}, {80, "Left", "Left"}, {81, "Down", "Down"}, {82, "Up", "Up"},
    {84, "Num/", "KpDiv"}, {85, "Num*", "KpMul"}, {86, "Num-", "KpMinus"}, {87, "Num+", "KpPlus"},
    {88, "NumEnter", "KpEnter"},
    {89, "Num1", "Kp1"}, {90, "Num2", "Kp2"}, {91, "Num3", "Kp3"}, {92, "Num4", "Kp4"},
    {93, "Num5", "Kp5"}, {94, "Num6", "Kp6"}, {95, "Num7", "Kp7"}, {96, "Num8", "Kp8"},
    {97, "Num9", "Kp9"}, {98, "Num0", "Kp0"}, {99, "Num.", "KpDot"},
    {224, "LCtrl", "LCtrl"}, {225, "LShift", "LShift"}, {226, "LAlt", "LAlt"},
    {228, "RCtrl", "RCtrl"}, {229, "RShift", "RShift"}, {230, "RAlt", "RAlt"},
};

inline constexpr const char* kPadBtnDisp[kSdlPadBtnCount] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "LS Click", "RS Click", "LB", "RB",
    "D-Up", "D-Down", "D-Left", "D-Right"
};

inline constexpr const char* kPadBtnTok[kSdlPadBtnCount] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "LS", "RS", "LB", "RB",
    "DUp", "DDown", "DLeft", "DRight"
};

inline bool ieq_range(const char* a, size_t n, const char* b) {
    if (!a || !b) return false;
    size_t i = 0u;
    while (i < n && b[i]) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
        ++i;
    }
    return i == n && b[i] == '\0';
}

inline bool starts_with_range(const char* a, size_t n, const char* prefix, size_t& plen) {
    plen = 0u;
    if (!a || !prefix) return false;
    while (prefix[plen]) ++plen;
    if (n < plen) return false;
    return ieq_range(a, plen, prefix);
}

inline bool parse_u16(const char* s, size_t n, uint16_t& out) {
    if (!s || n == 0u) return false;
    uint32_t v = 0u;
    for (size_t i = 0u; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10u + static_cast<uint32_t>(s[i] - '0');
        if (v > 65535u) return false;
    }
    out = static_cast<uint16_t>(v);
    return true;
}

inline void trim_range(const char*& s, size_t& n) {
    while (n > 0u && (s[0] == ' ' || s[0] == '\t')) { ++s; --n; }
    while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t')) { --n; }
}

inline bool decode_pad_btn_token(const char* sub, size_t sn, uint16_t& out_btn) {
    for (uint16_t i = 0u; i < kSdlPadBtnCount; ++i) {
        if (ieq_range(sub, sn, kPadBtnTok[i]) || ieq_range(sub, sn, kPadBtnDisp[i])) {
            out_btn = i;
            return true;
        }
    }
    if (ieq_range(sub, sn, "LSClick")) { out_btn = 7u; return true; }
    if (ieq_range(sub, sn, "RSClick")) { out_btn = 8u; return true; }
    uint16_t idx = 0u;
    if (parse_u16(sub, sn, idx) && idx < kSdlPadBtnCount) {
        out_btn = idx;
        return true;
    }
    return false;
}

inline bool parse_layout_value(const char* v, size_t vn, SkidControlLayout& out_layout) {
    trim_range(v, vn);
    if (vn >= 2u && ((v[0] == '"' && v[vn - 1u] == '"') || (v[0] == '\'' && v[vn - 1u] == '\''))) {
        ++v;
        vn -= 2u;
    }
    uint16_t num = 0u;
    if (parse_u16(v, vn, num)) {
        if (num < kVfLayoutCount) {
            out_layout = static_cast<SkidControlLayout>(num);
            return true;
        }
        return false;
    }
    if (ieq_range(v, vn, "classic_kb") || ieq_range(v, vn, "dozer")) {
        out_layout = SkidControlLayout::ClassicKb;
        return true;
    }
    if (ieq_range(v, vn, "farm_sim_mouse") || ieq_range(v, vn, "farm_mouse")) {
        out_layout = SkidControlLayout::FarmSimMouse;
        return true;
    }
    if (ieq_range(v, vn, "track_levers")) {
        out_layout = SkidControlLayout::TrackLevers;
        return true;
    }
    if (ieq_range(v, vn, "pad_hold_lb")) {
        out_layout = SkidControlLayout::PadHoldLb;
        return true;
    }
    if (ieq_range(v, vn, "dual_stick_iso")) {
        out_layout = SkidControlLayout::DualStickIso;
        return true;
    }
    return false;
}

} // namespace bind_detail

/* Convert GamepadRawState (+ optional extra SDL button bitmask for Back=4/Guide=5/Start=6)
 * into a 15-bit SDL gamepad button mask. Returns 0 when disconnected. */
inline uint32_t pad_raw_to_btn_mask(const GamepadRawState& pad, uint32_t extra_btn_mask = 0u) {
    if (!pad.connected) return 0u;
    uint32_t m = extra_btn_mask & 0x7FFFu;
    if (pad.btn_a)      m |= (1u << 0u);
    if (pad.btn_b)      m |= (1u << 1u);
    if (pad.btn_x)      m |= (1u << 2u);
    if (pad.btn_y)      m |= (1u << 3u);
    if (pad.ls_click)   m |= (1u << 7u);
    if (pad.rs_click)   m |= (1u << 8u);
    if (pad.lb)         m |= (1u << 9u);
    if (pad.rb)         m |= (1u << 10u);
    if (pad.dpad_up)    m |= (1u << 11u);
    if (pad.dpad_down)  m |= (1u << 12u);
    if (pad.dpad_left)  m |= (1u << 13u);
    if (pad.dpad_right) m |= (1u << 14u);
    return m;
}

inline void pad_raw_to_axes(const GamepadRawState& pad, float out_axes[6]) {
    if (!out_axes) return;
    if (!pad.connected) {
        for (int i = 0; i < 6; ++i) out_axes[i] = 0.0f;
        return;
    }
    out_axes[0] = pad.lx;
    out_axes[1] = pad.ly;
    out_axes[2] = pad.rx;
    out_axes[3] = pad.ry;
    out_axes[4] = pad.lt;
    out_axes[5] = pad.rt;
}

inline void format_bind(BindSlot b, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    bind_detail::StrCursor sc{out, static_cast<size_t>(cap), 0u};
    switch (b.kind) {
        case BindKind::None:
            sc.puts("---");
            return;
        case BindKind::Key:
            for (const auto& k : bind_detail::kNamedKeys) {
                if (k.sc == b.code) {
                    sc.puts(k.disp);
                    return;
                }
            }
            sc.puts("Key #");
            sc.put_u32(b.code);
            return;
        case BindKind::MouseBtn:
            if (b.code == 1u) sc.puts("LMB");
            else if (b.code == 2u) sc.puts("MMB");
            else if (b.code == 3u) sc.puts("RMB");
            else if (b.code == 4u) sc.puts("Mouse4");
            else if (b.code == 5u) sc.puts("Mouse5");
            else { sc.puts("Mouse"); sc.put_u32(b.code); }
            return;
        case BindKind::PadBtn:
            if (b.code < kSdlPadBtnCount) sc.puts(bind_detail::kPadBtnDisp[b.code]);
            else { sc.puts("Pad"); sc.put_u32(b.code); }
            return;
        case BindKind::PadAxisNeg:
            if (b.code == 0u) sc.puts("LS Left");
            else if (b.code == 1u) sc.puts("LS Up");
            else if (b.code == 2u) sc.puts("RS Left");
            else if (b.code == 3u) sc.puts("RS Up");
            else { sc.puts("Axis-"); sc.put_u32(b.code); }
            return;
        case BindKind::PadAxisPos:
            if (b.code == 0u) sc.puts("LS Right");
            else if (b.code == 1u) sc.puts("LS Down");
            else if (b.code == 2u) sc.puts("RS Right");
            else if (b.code == 3u) sc.puts("RS Down");
            else { sc.puts("Axis+"); sc.put_u32(b.code); }
            return;
        case BindKind::PadTrigger:
            if (b.code == 4u) sc.puts("LT");
            else if (b.code == 5u) sc.puts("RT");
            else { sc.puts("Trig"); sc.put_u32(b.code); }
            return;
        case BindKind::PadChordBtn:
            sc.puts("LB+");
            if (b.code < kSdlPadBtnCount && b.code != kSdlPadBtnLb) {
                sc.puts(bind_detail::kPadBtnDisp[b.code]);
            } else {
                sc.puts("Pad");
                sc.put_u32(b.code);
            }
            return;
    }
}

inline void encode_bind(BindSlot b, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    bind_detail::StrCursor sc{out, static_cast<size_t>(cap), 0u};
    switch (b.kind) {
        case BindKind::None:
            sc.puts("none");
            return;
        case BindKind::Key:
            sc.puts("key:");
            for (const auto& k : bind_detail::kNamedKeys) {
                if (k.sc == b.code) {
                    sc.puts(k.tok);
                    return;
                }
            }
            sc.puts("sc");
            sc.put_u32(b.code);
            return;
        case BindKind::MouseBtn:
            sc.puts("mouse:");
            if (b.code == 1u) sc.puts("LMB");
            else if (b.code == 2u) sc.puts("MMB");
            else if (b.code == 3u) sc.puts("RMB");
            else if (b.code == 4u) sc.puts("M4");
            else if (b.code == 5u) sc.puts("M5");
            else sc.put_u32(b.code);
            return;
        case BindKind::PadBtn:
            sc.puts("pad:");
            if (b.code < kSdlPadBtnCount) sc.puts(bind_detail::kPadBtnTok[b.code]);
            else sc.put_u32(b.code);
            return;
        case BindKind::PadAxisNeg:
            if (b.code == 0u) sc.puts("axis:LSX-");
            else if (b.code == 1u) sc.puts("axis:LSY-");
            else if (b.code == 2u) sc.puts("axis:RSX-");
            else if (b.code == 3u) sc.puts("axis:RSY-");
            else { sc.puts("axis:A"); sc.put_u32(b.code); sc.put('-'); }
            return;
        case BindKind::PadAxisPos:
            if (b.code == 0u) sc.puts("axis:LSX+");
            else if (b.code == 1u) sc.puts("axis:LSY+");
            else if (b.code == 2u) sc.puts("axis:RSX+");
            else if (b.code == 3u) sc.puts("axis:RSY+");
            else { sc.puts("axis:A"); sc.put_u32(b.code); sc.put('+'); }
            return;
        case BindKind::PadTrigger:
            if (b.code == 4u) sc.puts("trig:LT");
            else if (b.code == 5u) sc.puts("trig:RT");
            else { sc.puts("trig:"); sc.put_u32(b.code); }
            return;
        case BindKind::PadChordBtn:
            if (b.code < kSdlPadBtnCount && b.code != kSdlPadBtnLb) {
                sc.puts("chord:LB+");
                sc.puts(bind_detail::kPadBtnTok[b.code]);
            } else {
                sc.puts("none");
            }
            return;
    }
}

inline BindSlot decode_bind(const char* s, size_t n) {
    if (!s) return kNoBind;
    bind_detail::trim_range(s, n);
    if (n == 0u || bind_detail::ieq_range(s, n, "none")) return kNoBind;

    size_t plen = 0u;
    if (bind_detail::starts_with_range(s, n, "key:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        for (const auto& k : bind_detail::kNamedKeys) {
            if (bind_detail::ieq_range(sub, sn, k.tok)) return key_bind(k.sc);
        }
        size_t sc_p = 0u;
        if (bind_detail::starts_with_range(sub, sn, "sc", sc_p)) {
            uint16_t code = 0u;
            if (bind_detail::parse_u16(sub + sc_p, sn - sc_p, code) && code < 512u && code != kSdlScancodeEsc) {
                return key_bind(code);
            }
            return kNoBind;
        }
        uint16_t raw = 0u;
        if (bind_detail::parse_u16(sub, sn, raw) && raw < 512u && raw != kSdlScancodeEsc) {
            return key_bind(raw);
        }
        return kNoBind;
    }
    if (bind_detail::starts_with_range(s, n, "mouse:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (bind_detail::ieq_range(sub, sn, "LMB")) return mouse_bind(1u);
        if (bind_detail::ieq_range(sub, sn, "MMB")) return mouse_bind(2u);
        if (bind_detail::ieq_range(sub, sn, "RMB")) return mouse_bind(3u);
        if (bind_detail::ieq_range(sub, sn, "M4") || bind_detail::ieq_range(sub, sn, "Mouse4")) return mouse_bind(4u);
        if (bind_detail::ieq_range(sub, sn, "M5") || bind_detail::ieq_range(sub, sn, "Mouse5")) return mouse_bind(5u);
        uint16_t btn = 0u;
        if (bind_detail::parse_u16(sub, sn, btn) && btn >= 1u && btn <= 8u) return mouse_bind(btn);
        return kNoBind;
    }
    if (bind_detail::starts_with_range(s, n, "chord:LB+", plen)
        || bind_detail::starts_with_range(s, n, "pad:LB+", plen)
        || bind_detail::starts_with_range(s, n, "LB+", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        uint16_t btn = 0u;
        if (bind_detail::decode_pad_btn_token(sub, sn, btn) && btn != kSdlPadBtnLb) {
            return pad_chord_btn(btn);
        }
        return kNoBind;
    }
    if (bind_detail::starts_with_range(s, n, "pad:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        uint16_t btn = 0u;
        if (bind_detail::decode_pad_btn_token(sub, sn, btn)) return pad_btn(btn);
        return kNoBind;
    }
    if (bind_detail::starts_with_range(s, n, "axis:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (bind_detail::ieq_range(sub, sn, "LSX-")) return pad_axis_neg(0u);
        if (bind_detail::ieq_range(sub, sn, "LSX+")) return pad_axis_pos(0u);
        if (bind_detail::ieq_range(sub, sn, "LSY-")) return pad_axis_neg(1u);
        if (bind_detail::ieq_range(sub, sn, "LSY+")) return pad_axis_pos(1u);
        if (bind_detail::ieq_range(sub, sn, "RSX-")) return pad_axis_neg(2u);
        if (bind_detail::ieq_range(sub, sn, "RSX+")) return pad_axis_pos(2u);
        if (bind_detail::ieq_range(sub, sn, "RSY-")) return pad_axis_neg(3u);
        if (bind_detail::ieq_range(sub, sn, "RSY+")) return pad_axis_pos(3u);
        return kNoBind;
    }
    if (bind_detail::starts_with_range(s, n, "trig:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (bind_detail::ieq_range(sub, sn, "LT")) return pad_trig(4u);
        if (bind_detail::ieq_range(sub, sn, "RT")) return pad_trig(5u);
        uint16_t ax = 0u;
        if (bind_detail::parse_u16(sub, sn, ax) && (ax == 4u || ax == 5u)) return pad_trig(ax);
        return kNoBind;
    }
    return kNoBind;
}

struct VfBindings {
    SkidControlLayout layout = SkidControlLayout::ClassicKb;
    VfActionBind actions[VfActionCount]{};
    // Cached O(1) scancode mask (0..511, Escape=41 always 0), active LB-chord button mask, and generation.
    alignas(8) uint8_t kbd_mask[512]{};
    uint32_t pad_chord_mask = 0u;
    uint32_t generation = 0u;

    void rebuild_masks() {
        auto* words = reinterpret_cast<uint64_t*>(kbd_mask);
        for (int i = 0; i < 64; ++i) words[i] = 0ull;
        uint32_t chord_bits = 0u;
        for (int a = 0; a < VfActionCount; ++a) {
            for (int s = 0; s < 2; ++s) {
                if (actions[a].kb[s].kind == BindKind::Key) {
                    const uint16_t code = actions[a].kb[s].code;
                    if (code < 512u && code != kSdlScancodeEsc) {
                        kbd_mask[code] = 1u;
                    }
                }
                if (actions[a].pad[s].kind == BindKind::PadChordBtn) {
                    const uint16_t code = actions[a].pad[s].code;
                    if (code < kSdlPadBtnCount && code != kSdlPadBtnLb) {
                        chord_bits |= (1u << code);
                    }
                }
            }
        }
        pad_chord_mask = chord_bits;
        ++generation;
    }

    void set_kb_bind(uint8_t action, uint8_t slot, BindSlot bind) {
        if (action >= VfActionCount || slot >= 2u) return;
        if (bind.kind == BindKind::Key && bind.code == kSdlScancodeEsc) return;
        actions[action].kb[slot] = bind;
        rebuild_masks();
    }

    void clear_kb_binds(uint8_t action) {
        if (action >= VfActionCount) return;
        actions[action].kb[0] = kNoBind;
        actions[action].kb[1] = kNoBind;
        rebuild_masks();
    }

    void set_pad_bind(uint8_t action, uint8_t slot, BindSlot bind) {
        if (action >= VfActionCount || slot >= 2u) return;
        if (bind.kind == BindKind::PadChordBtn && (bind.code == kSdlPadBtnLb || bind.code >= kSdlPadBtnCount)) {
            bind = kNoBind;
        }
        actions[action].pad[slot] = bind;
        rebuild_masks();
    }

    void clear_pad_binds(uint8_t action) {
        if (action >= VfActionCount) return;
        actions[action].pad[0] = kNoBind;
        actions[action].pad[1] = kNoBind;
        rebuild_masks();
    }

    /* Update active control layout preset and boom/bucket KB preset keys while preserving custom binds. */
    void apply_layout_preset(SkidControlLayout lay) {
        const uint8_t raw = static_cast<uint8_t>(lay);
        layout = (raw < kVfLayoutCount) ? lay : SkidControlLayout::ClassicKb;
        if (layout == SkidControlLayout::TrackLevers) {
            actions[BoomRaise].kb[0]  = key_bind(21); // R
            actions[BoomRaise].kb[1]  = kNoBind;
            actions[BoomLower].kb[0]  = key_bind(24); // U
            actions[BoomLower].kb[1]  = kNoBind;
            actions[BucketDump].kb[0] = key_bind(79); // Right
            actions[BucketDump].kb[1] = key_bind(23); // T
            actions[BucketCurl].kb[0] = key_bind(80); // Left
            actions[BucketCurl].kb[1] = key_bind(10); // G
        } else {
            actions[BoomRaise].kb[0]  = key_bind(82); // Up
            actions[BoomRaise].kb[1]  = key_bind(21); // R
            actions[BoomLower].kb[0]  = key_bind(81); // Down
            actions[BoomLower].kb[1]  = key_bind(8);  // E
            actions[BucketDump].kb[0] = key_bind(79); // Right
            actions[BucketDump].kb[1] = key_bind(23); // T
            actions[BucketCurl].kb[0] = key_bind(80); // Left
            actions[BucketCurl].kb[1] = key_bind(10); // G
        }
        rebuild_masks();
    }

    void apply_defaults(SkidControlLayout lay = SkidControlLayout::ClassicKb) {
        for (int i = 0; i < VfActionCount; ++i) {
            actions[i] = VfActionBind{};
        }

        // Section 0: MOD VEHICLES - GENERAL
        actions[BoardExit].kb[0]       = key_bind(9);        // F
        actions[BoardExit].pad[0]      = pad_btn(3);         // Y
        actions[CameraCycle].kb[0]     = key_bind(6);        // C
        actions[CameraCycle].pad[0]    = pad_btn(8);         // RS Click
        actions[CameraRecenter].kb[0]  = key_bind(43);       // Tab
        actions[CameraRecenter].pad[0] = pad_btn(7);         // LS Click
        actions[LightsBeacon].kb[0]    = key_bind(15);       // L
        actions[LightsBeacon].pad[0]   = pad_btn(10);        // RB
        actions[Horn].kb[0]            = key_bind(16);       // M
        actions[Horn].pad[0]           = pad_btn(14);        // D-Right
        actions[Handbrake].kb[0]       = key_bind(44);       // Space
        actions[Handbrake].pad[0]      = pad_btn(1);         // B
        actions[CabDoor].kb[0]         = key_bind(18);       // O
        actions[CabDoor].pad[0]        = pad_chord_btn(2);   // LB+X
        actions[Wiper].kb[0]           = key_bind(12);       // I
        actions[Wiper].pad[0]          = pad_chord_btn(10);  // LB+RB
        actions[TyrePressure].kb[0]    = key_bind(19);       // P
        actions[TyrePressure].pad[0]   = pad_btn(3);         // Y
        actions[ControlsHud].kb[0]     = key_bind(11);       // H
        actions[ControlsHud].pad[0]    = pad_btn(4);         // Back
        actions[CycleLayout].kb[0]     = key_bind(25);       // V
        actions[CycleLayout].pad[0]    = pad_chord_btn(13);  // LB+D-Left

        // Section 1: SKID-STEER / LOADER (S70)
        actions[Range1].kb[0]          = key_bind(30);       // 1
        actions[Range2].kb[0]          = key_bind(31);       // 2
        actions[Range3].kb[0]          = key_bind(32);       // 3
        actions[RangeCycle].kb[0]      = key_bind(225);      // LShift
        actions[RangeCycle].pad[0]     = pad_btn(11);        // D-Up
        actions[BoomFloat].kb[0]       = key_bind(17);       // N
        actions[BoomFloat].pad[0]      = pad_btn(1);         // B
        actions[AutoLevel].kb[0]       = key_bind(13);       // J
        actions[AutoLevel].pad[0]      = pad_btn(0);         // A
        actions[GradeFollow].kb[0]     = key_bind(28);       // Y
        actions[GradeFollow].pad[0]    = pad_chord_btn(7);   // LB+LS Click
        actions[BicsLapBar].kb[0]      = key_bind(14);       // K
        actions[BicsLapBar].pad[0]     = pad_chord_btn(3);   // LB+Y
        actions[QuickAttach].kb[0]     = key_bind(20);       // Q
        actions[QuickAttach].pad[0]    = pad_btn(2);         // X
        actions[GradeNudgeUp].kb[0]    = key_bind(55);       // .
        actions[GradeNudgeUp].pad[0]   = pad_chord_btn(14);  // LB+D-Right
        actions[GradeNudgeDown].kb[0]  = key_bind(54);       // ,
        actions[GradeNudgeDown].pad[0] = pad_chord_btn(13);  // LB+D-Left

        // Section 2: OFF-ROAD / BUGGY (BAJA)
        actions[LowRangeHold].kb[0]    = key_bind(225);      // LShift
        actions[LowRangeHold].pad[0]   = pad_btn(11);        // D-Up
        actions[RoofLightbar].kb[0]    = key_bind(5);        // B
        actions[RoofLightbar].pad[0]   = pad_chord_btn(10);  // LB+RB
        actions[WinchToggle].kb[0]     = key_bind(25);       // V
        actions[WinchToggle].pad[0]    = pad_btn(2);         // X
        actions[WinchReelIn].kb[0]     = key_bind(47);       // [
        actions[WinchReelIn].kb[1]     = key_bind(21);       // R
        actions[WinchReelIn].pad[0]    = pad_chord_btn(11);  // LB+D-Up
        actions[WinchReelOut].kb[0]    = key_bind(48);       // ]
        actions[WinchReelOut].kb[1]    = key_bind(23);       // T
        actions[WinchReelOut].pad[0]   = pad_chord_btn(12);  // LB+D-Down

        // Section 3: ROCK TRENCHER (TX240)
        actions[ChainToggle].kb[0]     = key_bind(20);       // Q
        actions[ChainToggle].pad[0]    = pad_btn(10);        // RB
        actions[ConveyorDir].kb[0]     = key_bind(10);       // G
        actions[ConveyorDir].pad[0]    = pad_btn(13);        // D-Left
        actions[CabLift].kb[0]         = key_bind(23);       // T
        actions[CabLift].pad[0]        = pad_chord_btn(11);  // LB+D-Up
        actions[CrumberFold].kb[0]     = key_bind(5);        // B
        actions[CrumberFold].pad[0]    = pad_chord_btn(12);  // LB+D-Down
        actions[DepthHold].kb[0]       = key_bind(17);       // N
        actions[DepthHold].pad[0]      = pad_btn(1);         // B

        apply_layout_preset(lay);
    }

    void reset_all(SkidControlLayout lay = SkidControlLayout::ClassicKb) {
        apply_defaults(lay);
    }

    bool masks_scancode(uint32_t sc) const {
        return sc < 512u && kbd_mask[sc] != 0u;
    }

    void apply_kbd_mask(const bool* raw, bool* out, int count) const {
        if (!raw || !out || count <= 0) return;
        const int n = (count > 512) ? 512 : count;
        int i = 0;
        for (; i + 8 <= n; i += 8) {
            uint64_t r = 0ull;
            uint64_t m = 0ull;
            for (int b = 0; b < 8; ++b) {
                r |= static_cast<uint64_t>(raw[i + b] ? 1u : 0u) << (b * 8);
                m |= static_cast<uint64_t>(kbd_mask[i + b]) << (b * 8);
            }
            const uint64_t res = r & ~m;
            for (int b = 0; b < 8; ++b) {
                out[i + b] = ((res >> (b * 8)) & 1ull) != 0ull;
            }
        }
        for (; i < n; ++i) {
            out[i] = kbd_mask[i] ? false : raw[i];
        }
    }

    bool action_matches_key(VfActionId id, uint32_t sc) const {
        if (id >= VfActionCount) return false;
        const auto& b = actions[id];
        return (b.kb[0].kind == BindKind::Key && b.kb[0].code == sc)
            || (b.kb[1].kind == BindKind::Key && b.kb[1].code == sc);
    }

    bool action_matches_mouse(VfActionId id, uint8_t btn) const {
        if (id >= VfActionCount) return false;
        const auto& b = actions[id];
        return (b.kb[0].kind == BindKind::MouseBtn && b.kb[0].code == btn)
            || (b.kb[1].kind == BindKind::MouseBtn && b.kb[1].code == btn);
    }

    /* Returns bitmask of all VfActionId entries whose KB slots match scancode `sc` (for 0-tick edge latching). */
    uint64_t match_key_action_mask(uint32_t sc) const {
        if (sc >= 512u || sc == kSdlScancodeEsc) return 0ull;
        uint64_t mask = 0ull;
        for (int a = 0; a < VfActionCount; ++a) {
            if (action_matches_key(static_cast<VfActionId>(a), sc)) {
                mask |= (1ull << static_cast<uint8_t>(a));
            }
        }
        return mask;
    }

    uint64_t match_mouse_action_mask(uint8_t btn) const {
        if (btn < 1u || btn > 8u) return 0ull;
        uint64_t mask = 0ull;
        for (int a = 0; a < VfActionCount; ++a) {
            if (action_matches_mouse(static_cast<VfActionId>(a), btn)) {
                mask |= (1ull << static_cast<uint8_t>(a));
            }
        }
        return mask;
    }

    bool eval_slot_down(BindSlot sl, const bool* kbd, int kcount, uint32_t mouse_mask,
                        const float axes[6], uint32_t pad_btn_mask) const {
        switch (sl.kind) {
            case BindKind::None:
                return false;
            case BindKind::Key:
                return kbd && kcount > 0 && sl.code < static_cast<uint32_t>(kcount) && kbd[sl.code];
            case BindKind::MouseBtn:
                return sl.code >= 1u && sl.code <= 8u && (mouse_mask & (1u << (sl.code - 1u))) != 0u;
            case BindKind::PadBtn: {
                if (sl.code >= kSdlPadBtnCount) return false;
                if ((pad_btn_mask & (1u << sl.code)) == 0u) return false;
                // Suppress bare button while LB is held if any action binds LB+<this button>.
                const bool lb_down = (pad_btn_mask & (1u << kSdlPadBtnLb)) != 0u;
                if (lb_down && sl.code != kSdlPadBtnLb && (pad_chord_mask & (1u << sl.code)) != 0u) {
                    return false;
                }
                return true;
            }
            case BindKind::PadChordBtn: {
                if (sl.code >= kSdlPadBtnCount || sl.code == kSdlPadBtnLb) return false;
                const bool lb_down = (pad_btn_mask & (1u << kSdlPadBtnLb)) != 0u;
                const bool btn_down = (pad_btn_mask & (1u << sl.code)) != 0u;
                return lb_down && btn_down;
            }
            case BindKind::PadAxisNeg:
                return axes && sl.code < 4u && axes[sl.code] < -0.50f;
            case BindKind::PadAxisPos:
                return axes && sl.code < 4u && axes[sl.code] > 0.50f;
            case BindKind::PadTrigger:
                return axes && (sl.code == 4u || sl.code == 5u) && axes[sl.code] > 0.50f;
        }
        return false;
    }

    bool eval_slot_pressed(BindSlot sl, const bool* kbd, const bool* prev_kbd, int kcount,
                           uint32_t mouse_mask, uint32_t prev_mouse_mask,
                           const float axes[6], const float prev_axes[6],
                           uint32_t pad_btn_mask, uint32_t prev_pad_btn_mask) const {
        switch (sl.kind) {
            case BindKind::None:
                return false;
            case BindKind::Key: {
                if (!kbd || kcount <= 0 || sl.code >= static_cast<uint32_t>(kcount)) return false;
                const bool cur = kbd[sl.code];
                const bool prev = prev_kbd && prev_kbd[sl.code];
                return cur && !prev;
            }
            case BindKind::MouseBtn: {
                if (sl.code < 1u || sl.code > 8u) return false;
                const uint32_t bit = 1u << (sl.code - 1u);
                return ((mouse_mask & bit) != 0u) && ((prev_mouse_mask & bit) == 0u);
            }
            case BindKind::PadBtn: {
                if (sl.code >= kSdlPadBtnCount) return false;
                const uint32_t bit = 1u << sl.code;
                const bool cur_btn = (pad_btn_mask & bit) != 0u;
                const bool prev_btn = (prev_pad_btn_mask & bit) != 0u;
                if (!cur_btn || prev_btn) return false;
                const bool cur_lb = (pad_btn_mask & (1u << kSdlPadBtnLb)) != 0u;
                if (cur_lb && sl.code != kSdlPadBtnLb && (pad_chord_mask & bit) != 0u) {
                    return false;
                }
                return true;
            }
            case BindKind::PadChordBtn: {
                if (sl.code >= kSdlPadBtnCount || sl.code == kSdlPadBtnLb) return false;
                const uint32_t bit = 1u << sl.code;
                const bool cur_lb = (pad_btn_mask & (1u << kSdlPadBtnLb)) != 0u;
                const bool cur_btn = (pad_btn_mask & bit) != 0u;
                const bool prev_btn = (prev_pad_btn_mask & bit) != 0u;
                // Require secondary button rising edge while LB is held (prevents chord misfire when
                // holding a bare button first and then pressing LB for hydraulics).
                return cur_lb && cur_btn && !prev_btn;
            }
            case BindKind::PadAxisNeg: {
                if (!axes || sl.code >= 4u) return false;
                const bool cur = axes[sl.code] < -0.50f;
                const bool prev = prev_axes && prev_axes[sl.code] < -0.50f;
                return cur && !prev;
            }
            case BindKind::PadAxisPos: {
                if (!axes || sl.code >= 4u) return false;
                const bool cur = axes[sl.code] > 0.50f;
                const bool prev = prev_axes && prev_axes[sl.code] > 0.50f;
                return cur && !prev;
            }
            case BindKind::PadTrigger: {
                if (!axes || (sl.code != 4u && sl.code != 5u)) return false;
                const bool cur = axes[sl.code] > 0.50f;
                const bool prev = prev_axes && prev_axes[sl.code] > 0.50f;
                return cur && !prev;
            }
        }
        return false;
    }

    bool is_down(VfActionId id, const bool* kbd, int kcount, uint32_t mouse_mask,
                 const GamepadRawState& pad, uint32_t extra_pad_btn_mask = 0u) const {
        if (id >= VfActionCount) return false;
        float axes[6]{};
        pad_raw_to_axes(pad, axes);
        const uint32_t pad_mask = pad_raw_to_btn_mask(pad, extra_pad_btn_mask);
        const auto& ab = actions[id];
        for (int s = 0; s < 2; ++s) {
            if (eval_slot_down(ab.kb[s], kbd, kcount, mouse_mask, axes, pad_mask)) return true;
            if (eval_slot_down(ab.pad[s], kbd, kcount, mouse_mask, axes, pad_mask)) return true;
        }
        return false;
    }

    bool was_pressed(VfActionId id, const bool* kbd, const bool* prev_kbd, int kcount,
                     uint32_t mouse_mask, uint32_t prev_mouse_mask,
                     const GamepadRawState& pad, const GamepadRawState& prev_pad,
                     uint32_t extra_pad_btn_mask = 0u, uint32_t prev_extra_pad_btn_mask = 0u,
                     uint64_t latched_action_mask = 0ull) const {
        if (id >= VfActionCount) return false;
        if ((latched_action_mask & (1ull << static_cast<uint8_t>(id))) != 0ull) return true;
        float axes[6]{};
        float prev_axes[6]{};
        pad_raw_to_axes(pad, axes);
        pad_raw_to_axes(prev_pad, prev_axes);
        const uint32_t pad_mask = pad_raw_to_btn_mask(pad, extra_pad_btn_mask);
        const uint32_t prev_pad_mask = pad_raw_to_btn_mask(prev_pad, prev_extra_pad_btn_mask);
        const auto& ab = actions[id];
        for (int s = 0; s < 2; ++s) {
            if (eval_slot_pressed(ab.kb[s], kbd, prev_kbd, kcount, mouse_mask, prev_mouse_mask,
                                  axes, prev_axes, pad_mask, prev_pad_mask)) {
                return true;
            }
            if (eval_slot_pressed(ab.pad[s], kbd, prev_kbd, kcount, mouse_mask, prev_mouse_mask,
                                  axes, prev_axes, pad_mask, prev_pad_mask)) {
                return true;
            }
        }
        return false;
    }

    float eval_analog(VfActionId id, const bool* kbd, int kcount, uint32_t mouse_mask,
                      const GamepadRawState& pad, uint32_t extra_pad_btn_mask = 0u) const {
        if (id >= VfActionCount) return 0.0f;
        float axes[6]{};
        pad_raw_to_axes(pad, axes);
        const uint32_t pad_mask = pad_raw_to_btn_mask(pad, extra_pad_btn_mask);
        const auto& ab = actions[id];
        float best = 0.0f;
        for (int pass = 0; pass < 4; ++pass) {
            const BindSlot sl = (pass < 2) ? ab.kb[pass] : ab.pad[pass - 2];
            float v = 0.0f;
            switch (sl.kind) {
                case BindKind::None:
                    break;
                case BindKind::Key:
                case BindKind::MouseBtn:
                case BindKind::PadBtn:
                case BindKind::PadChordBtn:
                    if (eval_slot_down(sl, kbd, kcount, mouse_mask, axes, pad_mask)) v = 1.0f;
                    break;
                case BindKind::PadAxisNeg:
                    if (sl.code < 4u && axes[sl.code] < -0.10f) v = clampf(-axes[sl.code], 0.0f, 1.0f);
                    break;
                case BindKind::PadAxisPos:
                    if (sl.code < 4u && axes[sl.code] > 0.10f) v = clampf(axes[sl.code], 0.0f, 1.0f);
                    break;
                case BindKind::PadTrigger:
                    if ((sl.code == 4u || sl.code == 5u) && axes[sl.code] > 0.05f) {
                        v = clampf(axes[sl.code], 0.0f, 1.0f);
                    }
                    break;
            }
            if (v > best) best = v;
        }
        return best;
    }

    void format_primary_kb(VfActionId id, char* out, int cap) const {
        if (id >= VfActionCount) {
            format_bind(kNoBind, out, cap);
            return;
        }
        if (!actions[id].kb[0].is_empty()) format_bind(actions[id].kb[0], out, cap);
        else if (!actions[id].kb[1].is_empty()) format_bind(actions[id].kb[1], out, cap);
        else format_bind(kNoBind, out, cap);
    }

    void format_primary_pad(VfActionId id, char* out, int cap) const {
        if (id >= VfActionCount) {
            format_bind(kNoBind, out, cap);
            return;
        }
        if (!actions[id].pad[0].is_empty()) format_bind(actions[id].pad[0], out, cap);
        else if (!actions[id].pad[1].is_empty()) format_bind(actions[id].pad[1], out, cap);
        else format_bind(kNoBind, out, cap);
    }
};

// A nearby stock machine can see both SDL key events and the keyboard snapshot.
// Keep the same key private through the transition back to the on-foot walker.
struct BoardingKeys {
    bool prompt_visible = false;
    uint32_t held[2]{};

    bool owns(const VfBindings& bindings, uint32_t sc, bool seated) const {
        if (!sc || sc >= 512u || sc == kSdlScancodeEsc) return false;
        return held[0] == sc || held[1] == sc ||
               ((seated || prompt_visible) && bindings.action_matches_key(BoardExit, sc));
    }

    bool press(const VfBindings& bindings, uint32_t sc, bool seated) {
        if (!owns(bindings, sc, seated)) return false;
        if (held[0] != sc && held[1] != sc) held[held[0] ? 1u : 0u] = sc;
        return true;
    }

    void release(uint32_t sc) {
        for (auto& key : held) if (key == sc) key = 0u;
    }
};

/* Freestanding TOML serializer for Vehicle Framework bindings.
 * Designed to embed cleanly inside `settings.vehicle_framework.toml`.
 * Returns bytes written (excluding NUL); always NUL-terminates when cap > 0. */
inline size_t serialize_bindings_toml(
    const VfBindings& bindings,
    char* out,
    size_t cap,
    bool include_layout_line = true
) {
    if (!out || cap == 0u) return 0u;
    out[0] = '\0';
    bind_detail::StrCursor sc{out, cap, 0u};

    if (include_layout_line) {
        const uint32_t lay_u32 = (static_cast<uint8_t>(bindings.layout) < kVfLayoutCount)
            ? static_cast<uint32_t>(bindings.layout)
            : 0u;
        sc.puts("skid_control_layout = ");
        sc.put_u32(lay_u32);
        sc.puts("\n");
    }

    char tok[32]{};
    for (int i = 0; i < VfActionCount; ++i) {
        sc.puts("\n[bindings.");
        sc.puts(kVfActionDefs[i].key_id);
        sc.puts("]\nkb = [\"");
        encode_bind(bindings.actions[i].kb[0], tok, static_cast<int>(sizeof(tok)));
        sc.puts(tok);
        sc.puts("\", \"");
        encode_bind(bindings.actions[i].kb[1], tok, static_cast<int>(sizeof(tok)));
        sc.puts(tok);
        sc.puts("\"]\npad = [\"");
        encode_bind(bindings.actions[i].pad[0], tok, static_cast<int>(sizeof(tok)));
        sc.puts(tok);
        sc.puts("\", \"");
        encode_bind(bindings.actions[i].pad[1], tok, static_cast<int>(sizeof(tok)));
        sc.puts(tok);
        sc.puts("\"]\n");
    }
    return sc.len;
}

/* Freestanding two-pass TOML parser for Vehicle Framework bindings.
 * Safely coexists with unrelated keys in `settings.vehicle_framework.toml` (e.g. audio sliders).
 * Pass 1 resolves `skid_control_layout` / `layout` before resetting defaults so leading
 * `[bindings.*]` overrides survive regardless of key ordering in hand-edited TOML files. */
inline void parse_bindings_toml(VfBindings& bindings, const char* buf, size_t len) {
    SkidControlLayout start_layout = SkidControlLayout::ClassicKb;
    if (buf && len > 0u) {
        size_t pos = 0u;
        while (pos < len) {
            size_t line_start = pos;
            while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
            size_t line_end = pos;
            while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) ++pos;

            size_t hash = line_start;
            bool in_q = false;
            while (hash < line_end) {
                if (buf[hash] == '"') in_q = !in_q;
                else if (buf[hash] == '#' && !in_q) break;
                ++hash;
            }
            line_end = hash;
            while (line_start < line_end && (buf[line_start] == ' ' || buf[line_start] == '\t')) ++line_start;
            while (line_end > line_start && (buf[line_end - 1u] == ' ' || buf[line_end - 1u] == '\t')) --line_end;
            if (line_start >= line_end) continue;

            const char* line = buf + line_start;
            const size_t ln = line_end - line_start;
            if (line[0] == '[') continue;

            size_t eq = 0u;
            while (eq < ln && line[eq] != '=') ++eq;
            if (eq >= ln) continue;
            size_t k_end = eq;
            while (k_end > 0u && (line[k_end - 1u] == ' ' || line[k_end - 1u] == '\t')) --k_end;
            size_t v_beg = eq + 1u;
            while (v_beg < ln && (line[v_beg] == ' ' || line[v_beg] == '\t')) ++v_beg;
            if (k_end == 0u || v_beg >= ln) continue;

            if (bind_detail::ieq_range(line, k_end, "skid_control_layout")
                || bind_detail::ieq_range(line, k_end, "layout")) {
                SkidControlLayout parsed_lay = start_layout;
                if (bind_detail::parse_layout_value(line + v_beg, ln - v_beg, parsed_lay)) {
                    start_layout = parsed_lay;
                }
            }
        }
    }

    bindings.apply_defaults(start_layout);
    if (!buf || len == 0u) return;

    int cur_act = -1;
    size_t pos = 0u;
    while (pos < len) {
        size_t line_start = pos;
        while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
        size_t line_end = pos;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) ++pos;

        size_t hash = line_start;
        bool in_q = false;
        while (hash < line_end) {
            if (buf[hash] == '"') in_q = !in_q;
            else if (buf[hash] == '#' && !in_q) break;
            ++hash;
        }
        line_end = hash;
        while (line_start < line_end && (buf[line_start] == ' ' || buf[line_start] == '\t')) ++line_start;
        while (line_end > line_start && (buf[line_end - 1u] == ' ' || buf[line_end - 1u] == '\t')) --line_end;
        if (line_start >= line_end) continue;

        const char* line = buf + line_start;
        const size_t ln = line_end - line_start;

        if (line[0] == '[') {
            cur_act = -1;
            if (ln >= 2u && line[ln - 1u] == ']') {
                size_t plen = 0u;
                if (bind_detail::starts_with_range(line + 1u, ln - 2u, "bindings.", plen)) {
                    const char* id_str = line + 1u + plen;
                    const size_t id_n = (ln - 2u) - plen;
                    for (int a = 0; a < VfActionCount; ++a) {
                        if (bind_detail::ieq_range(id_str, id_n, kVfActionDefs[a].key_id)) {
                            cur_act = a;
                            break;
                        }
                    }
                }
            }
            continue;
        }

        if (cur_act < 0) continue;

        size_t eq = 0u;
        while (eq < ln && line[eq] != '=') ++eq;
        if (eq >= ln) continue;

        size_t k_end = eq;
        while (k_end > 0u && (line[k_end - 1u] == ' ' || line[k_end - 1u] == '\t')) --k_end;
        size_t v_beg = eq + 1u;
        while (v_beg < ln && (line[v_beg] == ' ' || line[v_beg] == '\t')) ++v_beg;
        if (k_end == 0u || v_beg >= ln) continue;

        const char* k = line;
        const char* v = line + v_beg;
        const size_t vn = ln - v_beg;
        const bool is_kb = bind_detail::ieq_range(k, k_end, "kb");
        const bool is_pad = bind_detail::ieq_range(k, k_end, "pad");
        if ((!is_kb && !is_pad) || vn < 2u || v[0] != '[') continue;

        BindSlot parsed[2]{kNoBind, kNoBind};
        int slot_idx = 0;
        size_t p = 1u;
        while (p < vn && slot_idx < 2) {
            while (p < vn && (v[p] == ' ' || v[p] == '\t' || v[p] == ',')) ++p;
            if (p >= vn || v[p] == ']') break;
            if (v[p] == '"' || v[p] == '\'') {
                const char q = v[p++];
                const size_t tb = p;
                while (p < vn && v[p] != q) ++p;
                parsed[slot_idx++] = decode_bind(v + tb, p - tb);
                if (p < vn) ++p;
            } else {
                const size_t tb = p;
                while (p < vn && v[p] != ',' && v[p] != ']') ++p;
                parsed[slot_idx++] = decode_bind(v + tb, p - tb);
            }
        }
        if (is_kb) {
            bindings.actions[cur_act].kb[0] = parsed[0];
            bindings.actions[cur_act].kb[1] = parsed[1];
        } else {
            bindings.actions[cur_act].pad[0] = parsed[0];
            bindings.actions[cur_act].pad[1] = parsed[1];
        }
    }
    bindings.rebuild_masks();
}

} // namespace dt_vf
