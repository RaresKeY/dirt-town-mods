#pragma once
// Freestanding rebindable key/mouse/gamepad configuration and TOML persistence
// for the Dirt Town Quartz QH-400 Utility Helicopter. Zero CRT or heap usage.

#include <stddef.h>
#include <stdint.h>

#include "qh400_math.h"

namespace qh {

enum class ControlLayout : uint32_t {
    DualHand = 0,      // Dirt Town Excavator / Mode-2 dual-hand + LMB mouse-cyclic
    FarmSimMouse = 1,  // Dirt Town Farm-Sim direct mouse-cyclic + RMB orbit
    ClassicWasd = 2,   // Classic WASD cyclic + Shift/Ctrl collective + Q/E pedals
    Count = 3,
};

inline const char* layout_name(ControlLayout l) {
    switch (l) {
        case ControlLayout::DualHand: return "Dirt Town Dual-Hand";
        case ControlLayout::FarmSimMouse: return "Farm-Sim Mouse";
        case ControlLayout::ClassicWasd: return "Classic WASD";
        default: return "Dirt Town Dual-Hand";
    }
}

enum class MouseCyclicMode : uint8_t {
    Off = 0,
    HoldLmb = 1,
    Always = 2,
    Count = 3,
};

inline const char* mouse_cyclic_name(MouseCyclicMode m) {
    switch (m) {
        case MouseCyclicMode::Off: return "Off (Orbit Only)";
        case MouseCyclicMode::HoldLmb: return "Hold LMB + Mouse";
        case MouseCyclicMode::Always: return "Direct Mouse (RMB Orbit)";
        default: return "Hold LMB + Mouse";
    }
}

enum class BindKind : uint8_t {
    None = 0,
    Key = 1,        // SDL scancode (0..511)
    MouseBtn = 2,   // SDL mouse button (1=LMB, 2=MMB, 3=RMB, 4=X1, 5=X2)
    PadBtn = 3,     // SDL gamepad button (0..14)
    PadAxisNeg = 4, // SDL gamepad axis 0..3 (< -deadzone)
    PadAxisPos = 5, // SDL gamepad axis 0..3 (> +deadzone)
    PadTrigger = 6, // SDL gamepad trigger axis 4 (LT) or 5 (RT)
    PadChordLb = 7, // SDL gamepad LB (btn 9) + secondary button (0..14)
};

static constexpr uint16_t kPadLbButton = 9u;
static constexpr uint32_t kPadLbBit = 1u << kPadLbButton;

struct BindSlot {
    BindKind kind = BindKind::None;
    uint16_t code = 0;

    bool is_empty() const { return kind == BindKind::None; }
    bool operator==(const BindSlot& o) const { return kind == o.kind && code == o.code; }
    bool operator!=(const BindSlot& o) const { return !(*this == o); }
};

constexpr BindSlot kNoBind{BindKind::None, 0};
constexpr BindSlot key_bind(uint16_t sc) { return {BindKind::Key, sc}; }
constexpr BindSlot mouse_bind(uint16_t btn) { return {BindKind::MouseBtn, btn}; }
constexpr BindSlot pad_btn(uint16_t btn) { return {BindKind::PadBtn, btn}; }
constexpr BindSlot pad_axis_neg(uint16_t ax) { return {BindKind::PadAxisNeg, ax}; }
constexpr BindSlot pad_axis_pos(uint16_t ax) { return {BindKind::PadAxisPos, ax}; }
constexpr BindSlot pad_trig(uint16_t ax) { return {BindKind::PadTrigger, ax}; }
constexpr BindSlot pad_chord_lb(uint16_t btn) { return {BindKind::PadChordLb, btn}; }

enum ActionId : uint8_t {
    // Section 0: Flight controls
    ActCollectiveUp = 0,
    ActCollectiveDown,
    ActYawLeft,
    ActYawRight,
    ActPitchFwd,
    ActPitchBack,
    ActRollLeft,
    ActRollRight,
    // Section 1: Switches & systems
    ActBoardExit,
    ActIgnition,
    ActRotorBrake,
    ActHoverHold,
    ActHoverToggle,
    ActSasToggle,
    ActLights,
    ActDoors,
    ActWipers,
    ActRefuel,
    // Section 2: Camera & setup
    ActCamToggle,
    ActCamSnap,
    ActOrbitUp,
    ActOrbitDown,
    ActOrbitLeft,
    ActOrbitRight,
    ActLayoutCycle,
    ActHelpToggle,
    ActRecover,
    ActSummon,

    ActionCount
};

enum SectionId : uint8_t {
    SecFlight = 0,
    SecSwitches = 1,
    SecCamera = 2,
    SecCount = 3,
};

struct ActionDef {
    ActionId id;
    SectionId section;
    const char* key_id;
    const char* label;
    bool analog;
    bool edge_action;
};

inline constexpr ActionDef kActionDefs[ActionCount] = {
    {ActCollectiveUp,   SecFlight,   "collective_up",   "Collective up (lift)",       true,  false},
    {ActCollectiveDown, SecFlight,   "collective_down", "Collective down",            true,  false},
    {ActYawLeft,        SecFlight,   "yaw_left",        "Yaw left (anti-torque)",     true,  false},
    {ActYawRight,       SecFlight,   "yaw_right",       "Yaw right (anti-torque)",    true,  false},
    {ActPitchFwd,       SecFlight,   "pitch_fwd",       "Cyclic forward (nose down)", true,  false},
    {ActPitchBack,      SecFlight,   "pitch_back",      "Cyclic back (nose up)",      true,  false},
    {ActRollLeft,       SecFlight,   "roll_left",       "Cyclic bank left",           true,  false},
    {ActRollRight,      SecFlight,   "roll_right",      "Cyclic bank right",          true,  false},

    {ActBoardExit,      SecSwitches, "board_exit",      "Enter / exit helicopter",    false, true},
    {ActIgnition,       SecSwitches, "ignition",        "Turbine ignition",           false, true},
    {ActRotorBrake,     SecSwitches, "rotor_brake",     "Rotor brake",                false, true},
    {ActHoverHold,      SecSwitches, "hover_hold",      "Hold grade hover (hold)",    false, false},
    {ActHoverToggle,    SecSwitches, "hover_toggle",    "Hover lock (toggle)",        false, true},
    {ActSasToggle,      SecSwitches, "sas_toggle",      "SAS stability / float",      false, true},
    {ActLights,         SecSwitches, "searchlights",    "Searchlights",               false, true},
    {ActDoors,          SecSwitches, "crew_doors",      "Crew doors",                 false, true},
    {ActWipers,         SecSwitches, "wipers",          "Wipers",                     false, true},
    {ActRefuel,         SecSwitches, "refuel",          "Refuel on pad (hold)",       false, false},

    {ActCamToggle,      SecCamera,   "cam_toggle",      "Camera (chase / pilot cab)", false, true},
    {ActCamSnap,        SecCamera,   "cam_snap",        "Reset camera behind",        false, true},
    {ActOrbitUp,        SecCamera,   "orbit_up",        "Camera look up",             true,  false},
    {ActOrbitDown,      SecCamera,   "orbit_down",      "Camera look down",           true,  false},
    {ActOrbitLeft,      SecCamera,   "orbit_left",      "Camera look left",           true,  false},
    {ActOrbitRight,     SecCamera,   "orbit_right",     "Camera look right",          true,  false},
    {ActLayoutCycle,    SecCamera,   "layout_cycle",    "Cycle flight preset",        false, true},
    {ActHelpToggle,     SecCamera,   "help_toggle",     "Controls help note",         false, true},
    {ActRecover,        SecCamera,   "recover",         "Recover / reset helicopter", false, true},
    {ActSummon,         SecCamera,   "summon",          "Summon parked helicopter",   false, true},
};

struct ActionBind {
    BindSlot kb[2]{};
    BindSlot pad[2]{};
};

namespace detail {

struct StrCursor {
    char* dst;
    int cap;
    int len = 0;

    void put(char c) {
        if (len + 1 < cap) {
            dst[len++] = c;
            dst[len] = '\0';
        }
    }
    void puts(const char* s) {
        if (!s) return;
        while (*s && len + 1 < cap) dst[len++] = *s++;
        if (cap > 0) dst[len] = '\0';
    }
    void put_u32(uint32_t v) {
        char tmp[12];
        int n = 0;
        if (v == 0) tmp[n++] = '0';
        while (v > 0 && n < 11) {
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

inline constexpr const char* kPadBtnDisp[15] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "LS", "RS", "LB", "RB",
    "D-Up", "D-Down", "D-Left", "D-Right"
};
inline constexpr const char* kPadBtnTok[15] = {
    "A", "B", "X", "Y", "Back", "Guide", "Start", "LS", "RS", "LB", "RB",
    "DUp", "DDown", "DLeft", "DRight"
};

inline bool ieq_range(const char* a, size_t n, const char* b) {
    size_t i = 0;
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
    plen = 0;
    while (prefix[plen]) ++plen;
    if (n < plen) return false;
    return ieq_range(a, plen, prefix);
}

inline bool parse_u16(const char* s, size_t n, uint16_t& out) {
    if (n == 0) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10u + static_cast<uint32_t>(s[i] - '0');
        if (v > 65535u) return false;
    }
    out = static_cast<uint16_t>(v);
    return true;
}

} // namespace detail

inline void format_bind(BindSlot b, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    detail::StrCursor sc{out, cap};
    switch (b.kind) {
        case BindKind::None:
            sc.puts("---");
            return;
        case BindKind::Key:
            for (const auto& k : detail::kNamedKeys) {
                if (k.sc == b.code) {
                    sc.puts(k.disp);
                    return;
                }
            }
            sc.puts("Key #");
            sc.put_u32(b.code);
            return;
        case BindKind::MouseBtn:
            if (b.code == 1) sc.puts("LMB");
            else if (b.code == 2) sc.puts("MMB");
            else if (b.code == 3) sc.puts("RMB");
            else if (b.code == 4) sc.puts("Mouse4");
            else if (b.code == 5) sc.puts("Mouse5");
            else { sc.puts("Mouse"); sc.put_u32(b.code); }
            return;
        case BindKind::PadBtn:
            if (b.code < 15) sc.puts(detail::kPadBtnDisp[b.code]);
            else { sc.puts("Pad"); sc.put_u32(b.code); }
            return;
        case BindKind::PadAxisNeg:
            if (b.code == 0) sc.puts("LS Left");
            else if (b.code == 1) sc.puts("LS Up");
            else if (b.code == 2) sc.puts("RS Left");
            else if (b.code == 3) sc.puts("RS Up");
            else { sc.puts("Axis-"); sc.put_u32(b.code); }
            return;
        case BindKind::PadAxisPos:
            if (b.code == 0) sc.puts("LS Right");
            else if (b.code == 1) sc.puts("LS Down");
            else if (b.code == 2) sc.puts("RS Right");
            else if (b.code == 3) sc.puts("RS Down");
            else { sc.puts("Axis+"); sc.put_u32(b.code); }
            return;
        case BindKind::PadTrigger:
            if (b.code == 4) sc.puts("LT");
            else if (b.code == 5) sc.puts("RT");
            else { sc.puts("Trig"); sc.put_u32(b.code); }
            return;
        case BindKind::PadChordLb:
            sc.puts("LB + ");
            if (b.code < 15) sc.puts(detail::kPadBtnDisp[b.code]);
            else { sc.puts("Pad"); sc.put_u32(b.code); }
            return;
    }
}

inline void encode_bind(BindSlot b, char* out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    detail::StrCursor sc{out, cap};
    switch (b.kind) {
        case BindKind::None:
            sc.puts("none");
            return;
        case BindKind::Key:
            sc.puts("key:");
            for (const auto& k : detail::kNamedKeys) {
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
            if (b.code == 1) sc.puts("LMB");
            else if (b.code == 2) sc.puts("MMB");
            else if (b.code == 3) sc.puts("RMB");
            else if (b.code == 4) sc.puts("M4");
            else if (b.code == 5) sc.puts("M5");
            else sc.put_u32(b.code);
            return;
        case BindKind::PadBtn:
            sc.puts("pad:");
            if (b.code < 15) sc.puts(detail::kPadBtnTok[b.code]);
            else sc.put_u32(b.code);
            return;
        case BindKind::PadAxisNeg:
            if (b.code == 0) sc.puts("axis:LSX-");
            else if (b.code == 1) sc.puts("axis:LSY-");
            else if (b.code == 2) sc.puts("axis:RSX-");
            else if (b.code == 3) sc.puts("axis:RSY-");
            else { sc.puts("axis:A"); sc.put_u32(b.code); sc.put('-'); }
            return;
        case BindKind::PadAxisPos:
            if (b.code == 0) sc.puts("axis:LSX+");
            else if (b.code == 1) sc.puts("axis:LSY+");
            else if (b.code == 2) sc.puts("axis:RSX+");
            else if (b.code == 3) sc.puts("axis:RSY+");
            else { sc.puts("axis:A"); sc.put_u32(b.code); sc.put('+'); }
            return;
        case BindKind::PadTrigger:
            if (b.code == 4) sc.puts("trig:LT");
            else if (b.code == 5) sc.puts("trig:RT");
            else { sc.puts("trig:"); sc.put_u32(b.code); }
            return;
        case BindKind::PadChordLb:
            sc.puts("pad:LB+");
            if (b.code < 15) sc.puts(detail::kPadBtnTok[b.code]);
            else sc.put_u32(b.code);
            return;
    }
}

inline BindSlot decode_bind(const char* s, size_t n) {
    if (!s || n == 0 || detail::ieq_range(s, n, "none") || detail::ieq_range(s, n, "")) {
        return kNoBind;
    }
    size_t plen = 0;
    if (detail::starts_with_range(s, n, "key:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        for (const auto& k : detail::kNamedKeys) {
            if (detail::ieq_range(sub, sn, k.tok)) return key_bind(k.sc);
        }
        size_t sc_p = 0;
        if (detail::starts_with_range(sub, sn, "sc", sc_p)) {
            uint16_t code = 0;
            if (detail::parse_u16(sub + sc_p, sn - sc_p, code) && code < 512u) return key_bind(code);
        }
        uint16_t raw = 0;
        if (detail::parse_u16(sub, sn, raw) && raw < 512u) return key_bind(raw);
        return kNoBind;
    }
    if (detail::starts_with_range(s, n, "mouse:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (detail::ieq_range(sub, sn, "LMB")) return mouse_bind(1);
        if (detail::ieq_range(sub, sn, "MMB")) return mouse_bind(2);
        if (detail::ieq_range(sub, sn, "RMB")) return mouse_bind(3);
        if (detail::ieq_range(sub, sn, "M4") || detail::ieq_range(sub, sn, "Mouse4")) return mouse_bind(4);
        if (detail::ieq_range(sub, sn, "M5") || detail::ieq_range(sub, sn, "Mouse5")) return mouse_bind(5);
        uint16_t btn = 0;
        if (detail::parse_u16(sub, sn, btn) && btn >= 1 && btn <= 8) return mouse_bind(btn);
        return kNoBind;
    }
    if (detail::starts_with_range(s, n, "pad:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        size_t lb_p = 0;
        if (detail::starts_with_range(sub, sn, "LB+", lb_p)) {
            const char* csub = sub + lb_p;
            size_t csn = sn - lb_p;
            for (uint16_t i = 0; i < 15; ++i) {
                if (detail::ieq_range(csub, csn, detail::kPadBtnTok[i])) return pad_chord_lb(i);
            }
            uint16_t cidx = 0;
            if (detail::parse_u16(csub, csn, cidx) && cidx < 16) return pad_chord_lb(cidx);
            return kNoBind;
        }
        for (uint16_t i = 0; i < 15; ++i) {
            if (detail::ieq_range(sub, sn, detail::kPadBtnTok[i])) return pad_btn(i);
        }
        uint16_t idx = 0;
        if (detail::parse_u16(sub, sn, idx) && idx < 16) return pad_btn(idx);
        return kNoBind;
    }
    if (detail::starts_with_range(s, n, "axis:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (detail::ieq_range(sub, sn, "LSX-")) return pad_axis_neg(0);
        if (detail::ieq_range(sub, sn, "LSX+")) return pad_axis_pos(0);
        if (detail::ieq_range(sub, sn, "LSY-")) return pad_axis_neg(1);
        if (detail::ieq_range(sub, sn, "LSY+")) return pad_axis_pos(1);
        if (detail::ieq_range(sub, sn, "RSX-")) return pad_axis_neg(2);
        if (detail::ieq_range(sub, sn, "RSX+")) return pad_axis_pos(2);
        if (detail::ieq_range(sub, sn, "RSY-")) return pad_axis_neg(3);
        if (detail::ieq_range(sub, sn, "RSY+")) return pad_axis_pos(3);
        return kNoBind;
    }
    if (detail::starts_with_range(s, n, "trig:", plen)) {
        const char* sub = s + plen;
        size_t sn = n - plen;
        if (detail::ieq_range(sub, sn, "LT")) return pad_trig(4);
        if (detail::ieq_range(sub, sn, "RT")) return pad_trig(5);
        uint16_t ax = 0;
        if (detail::parse_u16(sub, sn, ax)) return pad_trig(ax);
        return kNoBind;
    }
    return kNoBind;
}

struct HeliBindings {
    ControlLayout layout = ControlLayout::DualHand;
    MouseCyclicMode mouse_cyclic = MouseCyclicMode::HoldLmb;
    bool invert_mouse_y = false;
    uint32_t audio_volume_pct = 100u; // 0..150% user trim multiplied by Dirt Town's Settings::volume
    bool audio_muted = false;
    bool auto_spawn = false; // Opt-in standalone world-load spawn (default false: use Trailer Dispatch / [F7] / save)
    ActionBind actions[ActionCount]{};
    // Cached O(1) scancode mask (index 0..511, Escape=41 always 0) + generation counter.
    alignas(8) uint8_t kbd_mask[512]{};
    uint32_t generation = 0u;

    void rebuild_scancode_mask() {
        auto* words = reinterpret_cast<uint64_t*>(kbd_mask);
        for (int i = 0; i < 64; ++i) words[i] = 0ull;
        for (int a = 0; a < ActionCount; ++a) {
            for (int s = 0; s < 2; ++s) {
                if (actions[a].kb[s].kind == BindKind::Key) {
                    const uint16_t code = actions[a].kb[s].code;
                    if (code < 512u && code != 41u /*Escape*/) {
                        kbd_mask[code] = 1u;
                    }
                }
            }
        }
        ++generation;
    }

    void set_kb_bind(uint8_t action, uint8_t slot, BindSlot bind) {
        if (action >= ActionCount || slot >= 2u) return;
        actions[action].kb[slot] = bind;
        rebuild_scancode_mask();
    }

    void clear_kb_binds(uint8_t action) {
        if (action >= ActionCount) return;
        actions[action].kb[0] = kNoBind;
        actions[action].kb[1] = kNoBind;
        rebuild_scancode_mask();
    }

    void set_pad_bind(uint8_t action, uint8_t slot, BindSlot bind) {
        if (action >= ActionCount || slot >= 2u) return;
        actions[action].pad[slot] = bind;
        ++generation;
    }

    void clear_pad_binds(uint8_t action) {
        if (action >= ActionCount) return;
        actions[action].pad[0] = kNoBind;
        actions[action].pad[1] = kNoBind;
        ++generation;
    }

    void reset_all(ControlLayout lay = ControlLayout::DualHand) {
        for (int i = 0; i < ActionCount; ++i) {
            actions[i] = ActionBind{};
        }
        // Switches & Systems defaults
        actions[ActBoardExit].kb[0]   = key_bind(9);     // F
        actions[ActBoardExit].pad[0]  = pad_btn(3);      // Y
        actions[ActIgnition].kb[0]    = key_bind(12);    // I
        actions[ActIgnition].pad[0]   = pad_btn(9);      // LB (clean tap)
        actions[ActRotorBrake].kb[0]  = key_bind(5);     // B
        actions[ActRotorBrake].pad[0] = pad_chord_lb(1); // LB + B
        actions[ActHoverHold].kb[0]   = key_bind(44);    // Space
        actions[ActHoverHold].pad[0]  = pad_btn(0);      // A
        actions[ActHoverToggle].kb[0] = key_bind(13);    // J
        actions[ActHoverToggle].pad[0]= pad_btn(7);      // LS click
        actions[ActSasToggle].kb[0]   = key_bind(17);    // N
        actions[ActSasToggle].pad[0]  = pad_btn(1);      // B
        actions[ActLights].kb[0]      = key_bind(15);    // L
        actions[ActLights].pad[0]     = pad_btn(2);      // X
        actions[ActDoors].kb[0]       = key_bind(18);    // O
        actions[ActDoors].pad[0]      = pad_chord_lb(3); // LB + Y
        actions[ActWipers].kb[0]      = key_bind(19);    // P
        actions[ActWipers].pad[0]     = pad_chord_lb(2); // LB + X
        actions[ActRefuel].kb[0]      = key_bind(21);    // R
        actions[ActRefuel].pad[0]     = pad_chord_lb(0); // LB + A

        // Camera & Setup defaults
        actions[ActCamToggle].kb[0]   = key_bind(6);     // C
        actions[ActCamToggle].pad[0]  = pad_btn(10);     // RB
        actions[ActCamSnap].kb[0]     = key_bind(25);    // V
        actions[ActCamSnap].pad[0]    = pad_btn(8);      // RS click
        actions[ActOrbitUp].pad[0]    = pad_btn(11);     // D-Up
        actions[ActOrbitDown].pad[0]  = pad_btn(12);     // D-Down
        actions[ActOrbitLeft].pad[0]  = pad_btn(13);     // D-Left
        actions[ActOrbitRight].pad[0] = pad_btn(14);     // D-Right
        actions[ActLayoutCycle].kb[0] = key_bind(43);   // Tab
        actions[ActHelpToggle].kb[0]  = key_bind(11);   // H
        actions[ActRecover].kb[0]     = key_bind(42);   // Backspace
        actions[ActSummon].kb[0]      = key_bind(64);   // F7

        invert_mouse_y = false;
        apply_flight_preset(lay);
    }

    // Updates flight axes + mouse_cyclic preset while keeping custom systems/camera binds intact!
    void apply_flight_preset(ControlLayout lay) {
        layout = lay;
        if (lay == ControlLayout::ClassicWasd) {
            mouse_cyclic = MouseCyclicMode::Off;
            actions[ActCollectiveUp].kb[0]   = key_bind(225); // LShift
            actions[ActCollectiveUp].kb[1]   = key_bind(82);  // Up
            actions[ActCollectiveDown].kb[0] = key_bind(224); // LCtrl
            actions[ActCollectiveDown].kb[1] = key_bind(81);  // Down
            actions[ActYawLeft].kb[0]        = key_bind(20);  // Q
            actions[ActYawLeft].kb[1]        = kNoBind;
            actions[ActYawRight].kb[0]       = key_bind(8);   // E
            actions[ActYawRight].kb[1]       = kNoBind;
            actions[ActPitchFwd].kb[0]       = key_bind(26);  // W
            actions[ActPitchFwd].kb[1]       = kNoBind;
            actions[ActPitchBack].kb[0]      = key_bind(22);  // S
            actions[ActPitchBack].kb[1]      = kNoBind;
            actions[ActRollLeft].kb[0]       = key_bind(4);   // A
            actions[ActRollLeft].kb[1]       = kNoBind;
            actions[ActRollRight].kb[0]      = key_bind(7);   // D
            actions[ActRollRight].kb[1]      = kNoBind;
        } else {
            mouse_cyclic = (lay == ControlLayout::FarmSimMouse)
                               ? MouseCyclicMode::Always
                               : MouseCyclicMode::HoldLmb;
            actions[ActCollectiveUp].kb[0]   = key_bind(26);  // W
            actions[ActCollectiveUp].kb[1]   = key_bind(225); // LShift
            actions[ActCollectiveDown].kb[0] = key_bind(22);  // S
            actions[ActCollectiveDown].kb[1] = key_bind(224); // LCtrl
            actions[ActYawLeft].kb[0]        = key_bind(4);   // A
            actions[ActYawLeft].kb[1]        = kNoBind;
            actions[ActYawRight].kb[0]       = key_bind(7);   // D
            actions[ActYawRight].kb[1]       = kNoBind;
            actions[ActPitchFwd].kb[0]       = key_bind(82);  // Up
            actions[ActPitchFwd].kb[1]       = kNoBind;
            actions[ActPitchBack].kb[0]      = key_bind(81);  // Down
            actions[ActPitchBack].kb[1]      = kNoBind;
            actions[ActRollLeft].kb[0]       = key_bind(80);  // Left
            actions[ActRollLeft].kb[1]       = kNoBind;
            actions[ActRollRight].kb[0]      = key_bind(79);  // Right
            actions[ActRollRight].kb[1]      = kNoBind;
        }

        // Default Mode-2 gamepad axes across flight presets
        actions[ActCollectiveUp].pad[0]   = pad_axis_neg(1); // LS Up
        actions[ActCollectiveUp].pad[1]   = pad_trig(5);     // RT
        actions[ActCollectiveDown].pad[0] = pad_axis_pos(1); // LS Down
        actions[ActCollectiveDown].pad[1] = pad_trig(4);     // LT
        actions[ActYawLeft].pad[0]        = pad_axis_neg(0); // LS Left
        actions[ActYawLeft].pad[1]        = kNoBind;
        actions[ActYawRight].pad[0]       = pad_axis_pos(0); // LS Right
        actions[ActYawRight].pad[1]       = kNoBind;
        actions[ActPitchFwd].pad[0]       = pad_axis_neg(3); // RS Up
        actions[ActPitchFwd].pad[1]       = kNoBind;
        actions[ActPitchBack].pad[0]      = pad_axis_pos(3); // RS Down
        actions[ActPitchBack].pad[1]      = kNoBind;
        actions[ActRollLeft].pad[0]       = pad_axis_neg(2); // RS Left
        actions[ActRollLeft].pad[1]       = kNoBind;
        actions[ActRollRight].pad[0]      = pad_axis_pos(2); // RS Right
        actions[ActRollRight].pad[1]      = kNoBind;
        rebuild_scancode_mask();
    }

    bool masks_scancode(uint32_t sc) const {
        return sc < 512u && kbd_mask[sc] != 0u;
    }

    // O(n/8) branchless keyboard masking using cached scancode mask (replaces 27,648-iter scan).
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

    bool action_matches_key(ActionId id, uint32_t sc) const {
        const auto& b = actions[id];
        return (b.kb[0].kind == BindKind::Key && b.kb[0].code == sc) ||
               (b.kb[1].kind == BindKind::Key && b.kb[1].code == sc);
    }

    bool action_matches_mouse(ActionId id, uint8_t btn) const {
        const auto& b = actions[id];
        return (b.kb[0].kind == BindKind::MouseBtn && b.kb[0].code == btn) ||
               (b.kb[1].kind == BindKind::MouseBtn && b.kb[1].code == btn);
    }

    bool has_any_lb_chord() const {
        for (int a = 0; a < ActionCount; ++a) {
            for (int s = 0; s < 2; ++s) {
                if (actions[a].pad[s].kind == BindKind::PadChordLb) return true;
            }
        }
        return false;
    }

    bool action_matches_pad_btn(ActionId id, uint32_t pressed_mask,
                                uint32_t held_mask = 0u, uint32_t lb_tap_mask = 0u) const {
        const auto& b = actions[id];
        const bool lb_held = (held_mask & kPadLbBit) != 0u;
        for (int s = 0; s < 2; ++s) {
            const BindSlot sl = b.pad[s];
            if (sl.kind == BindKind::PadChordLb && sl.code < 32u) {
                if (lb_held && (pressed_mask & (1u << sl.code)) != 0u) return true;
            } else if (sl.kind == BindKind::PadBtn && sl.code < 32u) {
                if (sl.code == kPadLbButton) {
                    // When caller tracks LB hold/tap (held_mask or lb_tap_mask supplied), defer plain LB
                    // until clean release so LB+button chords and LB+RS camera orbit never misfire ignition.
                    if (lb_held) continue;
                    const uint32_t src = (lb_tap_mask != 0u) ? lb_tap_mask : pressed_mask;
                    if ((src & kPadLbBit) != 0u) return true;
                } else {
                    if (lb_held) continue;
                    if ((pressed_mask & (1u << sl.code)) != 0u) return true;
                }
            }
        }
        return false;
    }

    bool eval_slot_held(BindSlot sl, const bool* kbd, int kcount, uint32_t mouse_mask,
                        const float axes[6], uint32_t pad_btn_mask) const {
        const bool lb_held = (pad_btn_mask & kPadLbBit) != 0u;
        switch (sl.kind) {
            case BindKind::Key:
                return kbd && sl.code < static_cast<uint32_t>(kcount) && kbd[sl.code];
            case BindKind::MouseBtn:
                return sl.code >= 1 && sl.code <= 8 && (mouse_mask & (1u << (sl.code - 1u))) != 0u;
            case BindKind::PadBtn:
                if (lb_held && sl.code != kPadLbButton) return false;
                return sl.code < 32 && (pad_btn_mask & (1u << sl.code)) != 0u;
            case BindKind::PadChordLb:
                return lb_held && sl.code < 32 && sl.code != kPadLbButton && (pad_btn_mask & (1u << sl.code)) != 0u;
            case BindKind::PadAxisNeg:
                return axes && sl.code < 4 && axes[sl.code] < -0.5f;
            case BindKind::PadAxisPos:
                return axes && sl.code < 4 && axes[sl.code] > 0.5f;
            case BindKind::PadTrigger:
                return axes && (sl.code == 4 || sl.code == 5) && axes[sl.code] > 0.5f;
            default:
                return false;
        }
    }

    float eval_action_analog(ActionId id, const bool* kbd, int kcount, uint32_t mouse_mask,
                             const float axes[6], uint32_t pad_btn_mask) const {
        float best = 0.0f;
        const auto& ab = actions[id];
        const bool lb_held = (pad_btn_mask & kPadLbBit) != 0u;
        for (int pass = 0; pass < 4; ++pass) {
            BindSlot sl = (pass < 2) ? ab.kb[pass] : ab.pad[pass - 2];
            float v = 0.0f;
            switch (sl.kind) {
                case BindKind::Key:
                    if (kbd && sl.code < static_cast<uint32_t>(kcount) && kbd[sl.code]) v = 1.0f;
                    break;
                case BindKind::MouseBtn:
                    if (sl.code >= 1 && sl.code <= 8 && (mouse_mask & (1u << (sl.code - 1u))) != 0u) v = 1.0f;
                    break;
                case BindKind::PadBtn:
                    if ((!lb_held || sl.code == kPadLbButton) && sl.code < 32 && (pad_btn_mask & (1u << sl.code)) != 0u) v = 1.0f;
                    break;
                case BindKind::PadChordLb:
                    if (lb_held && sl.code < 32 && sl.code != kPadLbButton && (pad_btn_mask & (1u << sl.code)) != 0u) v = 1.0f;
                    break;
                case BindKind::PadAxisNeg:
                    if (axes && sl.code < 4 && axes[sl.code] < -0.10f) v = clampf(-axes[sl.code], 0.0f, 1.0f);
                    break;
                case BindKind::PadAxisPos:
                    if (axes && sl.code < 4 && axes[sl.code] > 0.10f) v = clampf(axes[sl.code], 0.0f, 1.0f);
                    break;
                case BindKind::PadTrigger:
                    if (axes && (sl.code == 4 || sl.code == 5) && axes[sl.code] > 0.05f) v = clampf(axes[sl.code], 0.0f, 1.0f);
                    break;
                default:
                    break;
            }
            if (v > best) best = v;
        }
        return best;
    }

    bool eval_action_held(ActionId id, const bool* kbd, int kcount, uint32_t mouse_mask,
                          const float axes[6], uint32_t pad_btn_mask) const {
        const auto& ab = actions[id];
        for (int s = 0; s < 2; ++s) {
            if (eval_slot_held(ab.kb[s], kbd, kcount, mouse_mask, axes, pad_btn_mask)) return true;
            if (eval_slot_held(ab.pad[s], kbd, kcount, mouse_mask, axes, pad_btn_mask)) return true;
        }
        return false;
    }

    void format_primary_kb(ActionId id, char* out, int cap) const {
        if (!actions[id].kb[0].is_empty()) {
            format_bind(actions[id].kb[0], out, cap);
        } else if (!actions[id].kb[1].is_empty()) {
            format_bind(actions[id].kb[1], out, cap);
        } else {
            format_bind(kNoBind, out, cap);
        }
    }

    size_t write_toml(char* out, size_t cap) const {
        if (!out || cap == 0) return 0;
        detail::StrCursor sc{out, static_cast<int>(cap)};
        sc.puts("# Quartz QH-400 Utility Helicopter controls & setup\n");
        sc.puts("layout = \"");
        if (layout == ControlLayout::FarmSimMouse) sc.puts("farm_mouse");
        else if (layout == ControlLayout::ClassicWasd) sc.puts("classic_wasd");
        else sc.puts("dual_hand");
        sc.puts("\"\n");

        sc.puts("mouse_cyclic = \"");
        if (mouse_cyclic == MouseCyclicMode::Off) sc.puts("off");
        else if (mouse_cyclic == MouseCyclicMode::Always) sc.puts("always");
        else sc.puts("hold_lmb");
        sc.puts("\"\n");

        sc.puts("invert_mouse_y = ");
        sc.puts(invert_mouse_y ? "true\n" : "false\n");

        sc.puts("audio_volume_pct = ");
        sc.put_u32(audio_volume_pct > 150u ? 150u : audio_volume_pct);
        sc.puts("\n");

        sc.puts("audio_muted = ");
        sc.puts(audio_muted ? "true\n" : "false\n");

        sc.puts("auto_spawn = ");
        sc.puts(auto_spawn ? "true\n\n" : "false\n\n");

        char tok[32];
        for (int i = 0; i < ActionCount; ++i) {
            sc.puts("[bindings.");
            sc.puts(kActionDefs[i].key_id);
            sc.puts("]\n");

            sc.puts("kb = [\"");
            encode_bind(actions[i].kb[0], tok, sizeof(tok));
            sc.puts(tok);
            sc.puts("\", \"");
            encode_bind(actions[i].kb[1], tok, sizeof(tok));
            sc.puts(tok);
            sc.puts("\"]\n");

            sc.puts("pad = [\"");
            encode_bind(actions[i].pad[0], tok, sizeof(tok));
            sc.puts(tok);
            sc.puts("\", \"");
            encode_bind(actions[i].pad[1], tok, sizeof(tok));
            sc.puts(tok);
            sc.puts("\"]\n");
        }
        return static_cast<size_t>(sc.len);
    }

    void load_from_toml(const char* buf, size_t len) {
        ControlLayout start_layout = ControlLayout::DualHand;
        if (buf && len > 0) {
            // Pass 1: locate base `layout = ...` first so preset initialization never wipes
            // overrides regardless of key order in hand-edited TOML files.
            size_t pos = 0;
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
                while (line_end > line_start && (buf[line_end - 1] == ' ' || buf[line_end - 1] == '\t')) --line_end;
                if (line_start >= line_end) continue;

                const char* line = buf + line_start;
                size_t ln = line_end - line_start;
                if (line[0] == '[') continue;

                size_t eq = 0;
                while (eq < ln && line[eq] != '=') ++eq;
                if (eq >= ln) continue;
                size_t k_end = eq;
                while (k_end > 0 && (line[k_end - 1] == ' ' || line[k_end - 1] == '\t')) --k_end;
                size_t v_beg = eq + 1;
                while (v_beg < ln && (line[v_beg] == ' ' || line[v_beg] == '\t')) ++v_beg;
                if (k_end == 0 || v_beg >= ln) continue;

                if (detail::ieq_range(line, k_end, "layout")) {
                    const char* v = line + v_beg;
                    size_t vn = ln - v_beg;
                    if (vn >= 2 && (v[0] == '"' || v[0] == '\'')) { ++v; vn -= 2; }
                    if (detail::ieq_range(v, vn, "farm_mouse") || detail::ieq_range(v, vn, "1")) {
                        start_layout = ControlLayout::FarmSimMouse;
                    } else if (detail::ieq_range(v, vn, "classic_wasd") || detail::ieq_range(v, vn, "2")) {
                        start_layout = ControlLayout::ClassicWasd;
                    } else {
                        start_layout = ControlLayout::DualHand;
                    }
                }
            }
        }

        reset_all(start_layout);
        audio_volume_pct = 100u;
        audio_muted = false;
        auto_spawn = false;
        if (!buf || len == 0) return;

        // Pass 2: apply all global options and [bindings.*] overrides on top of the resolved base preset.
        int cur_act = -1;
        size_t pos = 0;
        while (pos < len) {
            size_t line_start = pos;
            while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
            size_t line_end = pos;
            while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) ++pos;

            // Strip comments and trim outer whitespace
            size_t hash = line_start;
            bool in_q = false;
            while (hash < line_end) {
                if (buf[hash] == '"') in_q = !in_q;
                else if (buf[hash] == '#' && !in_q) break;
                ++hash;
            }
            line_end = hash;
            while (line_start < line_end && (buf[line_start] == ' ' || buf[line_start] == '\t')) ++line_start;
            while (line_end > line_start && (buf[line_end - 1] == ' ' || buf[line_end - 1] == '\t')) --line_end;
            if (line_start >= line_end) continue;

            const char* line = buf + line_start;
            size_t ln = line_end - line_start;

            // Section header [bindings.<id>]
            if (line[0] == '[' && line[ln - 1] == ']') {
                cur_act = -1;
                size_t plen = 0;
                if (detail::starts_with_range(line + 1, ln - 2, "bindings.", plen)) {
                    const char* id_str = line + 1 + plen;
                    size_t id_n = (ln - 2) - plen;
                    for (int a = 0; a < ActionCount; ++a) {
                        if (detail::ieq_range(id_str, id_n, kActionDefs[a].key_id)) {
                            cur_act = a;
                            break;
                        }
                    }
                }
                continue;
            }

            // Key = Value
            size_t eq = 0;
            while (eq < ln && line[eq] != '=') ++eq;
            if (eq >= ln) continue;

            size_t k_end = eq;
            while (k_end > 0 && (line[k_end - 1] == ' ' || line[k_end - 1] == '\t')) --k_end;
            size_t v_beg = eq + 1;
            while (v_beg < ln && (line[v_beg] == ' ' || line[v_beg] == '\t')) ++v_beg;
            if (k_end == 0 || v_beg >= ln) continue;

            const char* k = line;
            const char* v = line + v_beg;
            size_t vn = ln - v_beg;

            if (detail::ieq_range(k, k_end, "layout")) {
                continue; // Already applied in Pass 1
            } else if (detail::ieq_range(k, k_end, "mouse_cyclic")) {
                if (vn >= 2 && (v[0] == '"' || v[0] == '\'')) { ++v; vn -= 2; }
                if (detail::ieq_range(v, vn, "off")) mouse_cyclic = MouseCyclicMode::Off;
                else if (detail::ieq_range(v, vn, "always")) mouse_cyclic = MouseCyclicMode::Always;
                else mouse_cyclic = MouseCyclicMode::HoldLmb;
            } else if (detail::ieq_range(k, k_end, "invert_mouse_y")) {
                invert_mouse_y = detail::ieq_range(v, vn, "true") || detail::ieq_range(v, vn, "1");
            } else if (detail::ieq_range(k, k_end, "audio_volume_pct")) {
                uint16_t parsed_pct = 100u;
                if (detail::parse_u16(v, vn, parsed_pct)) {
                    audio_volume_pct = (parsed_pct > 150u) ? 150u : static_cast<uint32_t>(parsed_pct);
                }
            } else if (detail::ieq_range(k, k_end, "audio_muted")) {
                audio_muted = detail::ieq_range(v, vn, "true") || detail::ieq_range(v, vn, "1");
            } else if (detail::ieq_range(k, k_end, "auto_spawn")) {
                auto_spawn = detail::ieq_range(v, vn, "true") || detail::ieq_range(v, vn, "1");
            } else if (cur_act >= 0) {
                bool is_kb = detail::ieq_range(k, k_end, "kb");
                bool is_pad = detail::ieq_range(k, k_end, "pad");
                if ((is_kb || is_pad) && vn >= 2 && v[0] == '[') {
                    BindSlot parsed[2]{kNoBind, kNoBind};
                    int slot_idx = 0;
                    size_t p = 1;
                    while (p < vn && slot_idx < 2) {
                        while (p < vn && (v[p] == ' ' || v[p] == '\t' || v[p] == ',')) ++p;
                        if (p >= vn || v[p] == ']') break;
                        if (v[p] == '"' || v[p] == '\'') {
                            char q = v[p++];
                            size_t tb = p;
                            while (p < vn && v[p] != q) ++p;
                            parsed[slot_idx++] = decode_bind(v + tb, p - tb);
                            if (p < vn) ++p;
                        } else {
                            size_t tb = p;
                            while (p < vn && v[p] != ',' && v[p] != ']') ++p;
                            parsed[slot_idx++] = decode_bind(v + tb, p - tb);
                        }
                    }
                    if (is_kb) {
                        actions[cur_act].kb[0] = parsed[0];
                        actions[cur_act].kb[1] = parsed[1];
                    } else {
                        actions[cur_act].pad[0] = parsed[0];
                        actions[cur_act].pad[1] = parsed[1];
                    }
                }
            }
        }
        rebuild_scancode_mask();
    }
};

} // namespace qh
