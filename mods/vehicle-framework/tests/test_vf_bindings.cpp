// Host C++20 ASan+UBSan Unit Tests for Dirt Town Vehicle Framework Rebindable Controls,
// Native Paper-UI Layout, LB+Button Chord Capture, and Shared "dt.controls_ui" v1 Coordinator.

#include "dt_controls_ui_api.h"
#include "vf_bindings.h"
#include "vf_controls_ui.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_checks_passed = 0;
int g_checks_failed = 0;

void check(bool cond, const char* msg, int line) {
    if (cond) {
        ++g_checks_passed;
    } else {
        ++g_checks_failed;
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, msg);
    }
}

#define CHECK(cond, msg) check((cond), (msg), __LINE__)

// ----------------------------------------------------------------------------
// 1. All 36 Defaults, Section Counts, Key IDs, Conflict Checks, and Masks
// ----------------------------------------------------------------------------
void test_defaults_and_masks() {
    dt_vf::VfBindings b{};
    b.apply_defaults();

    CHECK(b.layout == dt_vf::SkidControlLayout::ClassicKb, "Default layout is ClassicKb");

    int sec_counts[dt_vf::VfSectionCount]{};
    for (int i = 0; i < dt_vf::VfActionCount; ++i) {
        const auto& def = dt_vf::kVfActionDefs[i];
        CHECK(def.id == static_cast<dt_vf::VfActionId>(i), "ActionDef index matches VfActionId");
        CHECK(def.section < dt_vf::VfSectionCount, "ActionDef section in range");
        CHECK(def.key_id != nullptr && def.key_id[0] != '\0', "ActionDef key_id non-empty");
        CHECK(def.label != nullptr && def.label[0] != '\0', "ActionDef label non-empty");
        ++sec_counts[def.section];
        for (int j = i + 1; j < dt_vf::VfActionCount; ++j) {
            CHECK(!dt_vf::cstr_eq(def.key_id, dt_vf::kVfActionDefs[j].key_id), "ActionDef key_id is unique");
        }
    }
    CHECK(sec_counts[dt_vf::SecGeneral]  == 11, "SecGeneral has 11 actions");
    CHECK(sec_counts[dt_vf::SecLoader]   == 15, "SecLoader has 15 actions");
    CHECK(sec_counts[dt_vf::SecOffroad]  == 5,  "SecOffroad has 5 actions");
    CHECK(sec_counts[dt_vf::SecTrencher] == 5,  "SecTrencher has 5 actions");
    CHECK(dt_vf::VfActionCount == 36, "Total VfActionCount == 36");

    // Verify section titles
    CHECK(std::strcmp(dt_vf::vf_section_title(dt_vf::SecGeneral),  "MOD VEHICLES - GENERAL") == 0, "SecGeneral title");
    CHECK(std::strcmp(dt_vf::vf_section_title(dt_vf::SecLoader),   "SKID-STEER / LOADER (S70)") == 0, "SecLoader title");
    CHECK(std::strcmp(dt_vf::vf_section_title(dt_vf::SecOffroad),  "OFF-ROAD / BUGGY (BAJA)") == 0, "SecOffroad title");
    CHECK(std::strcmp(dt_vf::vf_section_title(dt_vf::SecTrencher), "ROCK TRENCHER (TX240)") == 0, "SecTrencher title");

    // Verify every single SecGeneral default
    CHECK(b.actions[dt_vf::BoardExit].kb[0]       == dt_vf::key_bind(9),         "BoardExit KB = F");
    CHECK(b.actions[dt_vf::BoardExit].pad[0]      == dt_vf::pad_btn(3),          "BoardExit Pad = Y");
    CHECK(b.actions[dt_vf::CameraCycle].kb[0]     == dt_vf::key_bind(6),         "CameraCycle KB = C");
    CHECK(b.actions[dt_vf::CameraCycle].pad[0]    == dt_vf::pad_btn(8),          "CameraCycle Pad = RS Click");
    CHECK(b.actions[dt_vf::CameraRecenter].kb[0]  == dt_vf::key_bind(43),        "CameraRecenter KB = Tab");
    CHECK(b.actions[dt_vf::CameraRecenter].pad[0] == dt_vf::pad_btn(7),          "CameraRecenter Pad = LS Click");
    CHECK(b.actions[dt_vf::LightsBeacon].kb[0]    == dt_vf::key_bind(15),        "LightsBeacon KB = L");
    CHECK(b.actions[dt_vf::LightsBeacon].pad[0]   == dt_vf::pad_btn(10),         "LightsBeacon Pad = RB");
    CHECK(b.actions[dt_vf::Horn].kb[0]            == dt_vf::key_bind(16),        "Horn KB = M");
    CHECK(b.actions[dt_vf::Horn].pad[0]           == dt_vf::pad_btn(14),         "Horn Pad = D-Right");
    CHECK(b.actions[dt_vf::Handbrake].kb[0]       == dt_vf::key_bind(44),        "Handbrake KB = Space");
    CHECK(b.actions[dt_vf::Handbrake].pad[0]      == dt_vf::pad_btn(1),          "Handbrake Pad = B");
    CHECK(b.actions[dt_vf::CabDoor].kb[0]         == dt_vf::key_bind(18),        "CabDoor KB = O");
    CHECK(b.actions[dt_vf::CabDoor].pad[0]        == dt_vf::pad_chord_btn(2),    "CabDoor Pad = LB+X");
    CHECK(b.actions[dt_vf::Wiper].kb[0]           == dt_vf::key_bind(12),        "Wiper KB = I");
    CHECK(b.actions[dt_vf::Wiper].pad[0]          == dt_vf::pad_chord_btn(10),   "Wiper Pad = LB+RB");
    CHECK(b.actions[dt_vf::TyrePressure].kb[0]    == dt_vf::key_bind(19),        "TyrePressure KB = P");
    CHECK(b.actions[dt_vf::TyrePressure].pad[0]   == dt_vf::pad_btn(3),          "TyrePressure Pad = Y");
    CHECK(b.actions[dt_vf::ControlsHud].kb[0]     == dt_vf::key_bind(11),        "ControlsHud KB = H");
    CHECK(b.actions[dt_vf::ControlsHud].pad[0]    == dt_vf::pad_btn(4),          "ControlsHud Pad = Back");
    CHECK(b.actions[dt_vf::CycleLayout].kb[0]     == dt_vf::key_bind(25),        "CycleLayout KB = V");
    CHECK(b.actions[dt_vf::CycleLayout].pad[0]    == dt_vf::pad_chord_btn(13),   "CycleLayout Pad = LB+D-Left");

    // Verify every single SecLoader default
    CHECK(b.actions[dt_vf::Range1].kb[0]          == dt_vf::key_bind(30),        "Range1 KB = 1");
    CHECK(b.actions[dt_vf::Range2].kb[0]          == dt_vf::key_bind(31),        "Range2 KB = 2");
    CHECK(b.actions[dt_vf::Range3].kb[0]          == dt_vf::key_bind(32),        "Range3 KB = 3");
    CHECK(b.actions[dt_vf::RangeCycle].kb[0]      == dt_vf::key_bind(225),       "RangeCycle KB = LShift");
    CHECK(b.actions[dt_vf::RangeCycle].pad[0]     == dt_vf::pad_btn(11),         "RangeCycle Pad = D-Up");
    CHECK(b.actions[dt_vf::BoomRaise].kb[0]       == dt_vf::key_bind(82),        "BoomRaise KB[0] = Up");
    CHECK(b.actions[dt_vf::BoomRaise].kb[1]       == dt_vf::key_bind(21),        "BoomRaise KB[1] = R");
    CHECK(b.actions[dt_vf::BoomLower].kb[0]       == dt_vf::key_bind(81),        "BoomLower KB[0] = Down");
    CHECK(b.actions[dt_vf::BoomLower].kb[1]       == dt_vf::key_bind(8),         "BoomLower KB[1] = E");
    CHECK(b.actions[dt_vf::BucketDump].kb[0]      == dt_vf::key_bind(79),        "BucketDump KB[0] = Right");
    CHECK(b.actions[dt_vf::BucketDump].kb[1]      == dt_vf::key_bind(23),        "BucketDump KB[1] = T");
    CHECK(b.actions[dt_vf::BucketCurl].kb[0]      == dt_vf::key_bind(80),        "BucketCurl KB[0] = Left");
    CHECK(b.actions[dt_vf::BucketCurl].kb[1]      == dt_vf::key_bind(10),        "BucketCurl KB[1] = G");
    CHECK(b.actions[dt_vf::BoomFloat].kb[0]       == dt_vf::key_bind(17),        "BoomFloat KB = N");
    CHECK(b.actions[dt_vf::BoomFloat].pad[0]      == dt_vf::pad_btn(1),          "BoomFloat Pad = B");
    CHECK(b.actions[dt_vf::AutoLevel].kb[0]       == dt_vf::key_bind(13),        "AutoLevel KB = J");
    CHECK(b.actions[dt_vf::AutoLevel].pad[0]      == dt_vf::pad_btn(0),          "AutoLevel Pad = A");
    CHECK(b.actions[dt_vf::GradeFollow].kb[0]     == dt_vf::key_bind(28),        "GradeFollow KB = Y");
    CHECK(b.actions[dt_vf::GradeFollow].pad[0]    == dt_vf::pad_chord_btn(7),    "GradeFollow Pad = LB+LS Click");
    CHECK(b.actions[dt_vf::BicsLapBar].kb[0]      == dt_vf::key_bind(14),        "BicsLapBar KB = K");
    CHECK(b.actions[dt_vf::BicsLapBar].pad[0]     == dt_vf::pad_chord_btn(3),    "BicsLapBar Pad = LB+Y");
    CHECK(b.actions[dt_vf::QuickAttach].kb[0]     == dt_vf::key_bind(20),        "QuickAttach KB = Q");
    CHECK(b.actions[dt_vf::QuickAttach].pad[0]    == dt_vf::pad_btn(2),          "QuickAttach Pad = X");
    CHECK(b.actions[dt_vf::GradeNudgeUp].kb[0]    == dt_vf::key_bind(55),        "GradeNudgeUp KB = .");
    CHECK(b.actions[dt_vf::GradeNudgeUp].pad[0]   == dt_vf::pad_chord_btn(14),   "GradeNudgeUp Pad = LB+D-Right");
    CHECK(b.actions[dt_vf::GradeNudgeDown].kb[0]  == dt_vf::key_bind(54),        "GradeNudgeDown KB = ,");
    CHECK(b.actions[dt_vf::GradeNudgeDown].pad[0] == dt_vf::pad_chord_btn(13),   "GradeNudgeDown Pad = LB+D-Left");

    // Verify every single SecOffroad default
    CHECK(b.actions[dt_vf::LowRangeHold].kb[0]    == dt_vf::key_bind(225),       "LowRangeHold KB = LShift");
    CHECK(b.actions[dt_vf::LowRangeHold].pad[0]   == dt_vf::pad_btn(11),         "LowRangeHold Pad = D-Up");
    CHECK(b.actions[dt_vf::RoofLightbar].kb[0]    == dt_vf::key_bind(5),         "RoofLightbar KB = B");
    CHECK(b.actions[dt_vf::RoofLightbar].pad[0]   == dt_vf::pad_chord_btn(10),   "RoofLightbar Pad = LB+RB");
    CHECK(b.actions[dt_vf::WinchToggle].kb[0]     == dt_vf::key_bind(25),        "WinchToggle KB = V");
    CHECK(b.actions[dt_vf::WinchToggle].pad[0]    == dt_vf::pad_btn(2),          "WinchToggle Pad = X");
    CHECK(b.actions[dt_vf::WinchReelIn].kb[0]     == dt_vf::key_bind(47),        "WinchReelIn KB[0] = [");
    CHECK(b.actions[dt_vf::WinchReelIn].kb[1]     == dt_vf::key_bind(21),        "WinchReelIn KB[1] = R");
    CHECK(b.actions[dt_vf::WinchReelIn].pad[0]    == dt_vf::pad_chord_btn(11),   "WinchReelIn Pad = LB+D-Up");
    CHECK(b.actions[dt_vf::WinchReelOut].kb[0]    == dt_vf::key_bind(48),        "WinchReelOut KB[0] = ]");
    CHECK(b.actions[dt_vf::WinchReelOut].kb[1]    == dt_vf::key_bind(23),        "WinchReelOut KB[1] = T");
    CHECK(b.actions[dt_vf::WinchReelOut].pad[0]   == dt_vf::pad_chord_btn(12),   "WinchReelOut Pad = LB+D-Down");

    // Verify every single SecTrencher default
    CHECK(b.actions[dt_vf::ChainToggle].kb[0]     == dt_vf::key_bind(20),        "ChainToggle KB = Q");
    CHECK(b.actions[dt_vf::ChainToggle].pad[0]    == dt_vf::pad_btn(10),         "ChainToggle Pad = RB");
    CHECK(b.actions[dt_vf::ConveyorDir].kb[0]     == dt_vf::key_bind(10),        "ConveyorDir KB = G");
    CHECK(b.actions[dt_vf::ConveyorDir].pad[0]    == dt_vf::pad_btn(13),         "ConveyorDir Pad = D-Left");
    CHECK(b.actions[dt_vf::CabLift].kb[0]         == dt_vf::key_bind(23),        "CabLift KB = T");
    CHECK(b.actions[dt_vf::CabLift].pad[0]        == dt_vf::pad_chord_btn(11),   "CabLift Pad = LB+D-Up");
    CHECK(b.actions[dt_vf::CrumberFold].kb[0]     == dt_vf::key_bind(5),         "CrumberFold KB = B");
    CHECK(b.actions[dt_vf::CrumberFold].pad[0]    == dt_vf::pad_chord_btn(12),   "CrumberFold Pad = LB+D-Down");
    CHECK(b.actions[dt_vf::DepthHold].kb[0]       == dt_vf::key_bind(17),        "DepthHold KB = N");
    CHECK(b.actions[dt_vf::DepthHold].pad[0]      == dt_vf::pad_btn(1),          "DepthHold Pad = B");

    // Masks & guards
    CHECK(b.masks_scancode(9), "kbd_mask includes F");
    CHECK(!b.masks_scancode(41), "kbd_mask never masks Escape");
    b.set_kb_bind(dt_vf::Horn, 0, dt_vf::key_bind(41));
    CHECK(b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(16), "set_kb_bind refuses Escape");
    CHECK(dt_vf::pad_chord_btn(9).is_empty(), "pad_chord_btn(LB) rejected as kNoBind");
    CHECK(dt_vf::pad_chord_btn(15).is_empty(), "pad_chord_btn(15) rejected as kNoBind");

    // Verify GradeFollow defaults (Y / LB+LS Click) have zero conflict with any other action!
    for (int i = 0; i < dt_vf::VfActionCount; ++i) {
        if (i == dt_vf::GradeFollow) continue;
        CHECK(b.actions[i].kb[0] != dt_vf::key_bind(28) && b.actions[i].kb[1] != dt_vf::key_bind(28),
              "No other action uses Y (scancode 28)");
        CHECK(b.actions[i].pad[0] != dt_vf::pad_chord_btn(7) && b.actions[i].pad[1] != dt_vf::pad_chord_btn(7),
              "No other action uses LB+LS Click chord");
    }

    // Chord conflict mask contains X(2), Y(3), LS(7), RB(10), DUp(11), DDown(12), DLeft(13), DRight(14)
    const uint32_t expected_chords = (1u << 2) | (1u << 3) | (1u << 7) | (1u << 10)
                                   | (1u << 11) | (1u << 12) | (1u << 13) | (1u << 14);
    CHECK(b.pad_chord_mask == expected_chords, "pad_chord_mask matches default LB chords exactly");
}

// ----------------------------------------------------------------------------
// 2. PadChordBtn Evaluation & Edge Detection (No False Triggers / No Ghost Releases)
// ----------------------------------------------------------------------------
void test_chord_eval_and_edges() {
    dt_vf::VfBindings b{};
    b.apply_defaults();

    bool kbd[512]{};
    bool prev_kbd[512]{};
    dt_vf::GamepadRawState pad{};
    dt_vf::GamepadRawState prev_pad{};

    // Disconnected pad must NEVER trigger even if button flags are set
    pad.connected = false;
    pad.lb = true;
    pad.btn_x = true;
    CHECK(!b.is_down(dt_vf::CabDoor, kbd, 512, 0u, pad), "Disconnected pad ignores LB+X");
    CHECK(!b.is_down(dt_vf::ControlsHud, kbd, 512, 0u, pad, (1u << 4u)), "Disconnected pad ignores extra Back bit");

    // Connected pad: bare X (LB NOT held) -> QuickAttach TRUE, CabDoor (LB+X) FALSE!
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.btn_x = true;
    CHECK(!b.is_down(dt_vf::CabDoor, kbd, 512, 0u, pad), "Bare X must NOT trigger LB+X CabDoor");
    CHECK(b.is_down(dt_vf::QuickAttach, kbd, 512, 0u, pad), "Bare X triggers QuickAttach");
    CHECK(!b.was_pressed(dt_vf::CabDoor, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Bare X edge must NOT trigger LB+X CabDoor");
    CHECK(b.was_pressed(dt_vf::QuickAttach, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Bare X rising edge triggers QuickAttach");

    // Connected pad: LB alone -> neither CabDoor nor QuickAttach
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.lb = true;
    CHECK(!b.is_down(dt_vf::CabDoor, kbd, 512, 0u, pad), "LB alone does not trigger LB+X");
    CHECK(!b.is_down(dt_vf::QuickAttach, kbd, 512, 0u, pad), "LB alone does not trigger X");

    // Connected pad: LB held on prev frame, then X pressed on cur frame -> CabDoor TRUE, QuickAttach FALSE!
    prev_pad = pad; // {connected=true, lb=true}
    pad.btn_x = true;
    CHECK(b.is_down(dt_vf::CabDoor, kbd, 512, 0u, pad), "LB+X held triggers CabDoor");
    CHECK(!b.is_down(dt_vf::QuickAttach, kbd, 512, 0u, pad), "LB+X suppresses bare X QuickAttach");
    CHECK(b.was_pressed(dt_vf::CabDoor, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "LB held -> X rising triggers CabDoor edge");
    CHECK(!b.was_pressed(dt_vf::QuickAttach, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "LB+X edge does NOT trigger QuickAttach");

    // Held on next frame -> was_pressed FALSE, is_down TRUE
    prev_pad = pad;
    CHECK(b.is_down(dt_vf::CabDoor, kbd, 512, 0u, pad), "Sustained LB+X stays down");
    CHECK(!b.was_pressed(dt_vf::CabDoor, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Sustained LB+X does not re-fire edge");

    // User releases LB slightly before releasing X -> must NOT ghost-trigger bare X!
    pad.lb = false; // prev={lb=1,x=1} -> cur={lb=0,x=1}
    CHECK(!b.was_pressed(dt_vf::CabDoor, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Releasing LB does not fire CabDoor");
    CHECK(!b.was_pressed(dt_vf::QuickAttach, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Releasing LB while X still held must NOT ghost-fire QuickAttach");

    // User holds bare X first, then presses LB -> chord must NOT accidentally misfire
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    prev_pad.btn_x = true;
    pad = prev_pad;
    pad.lb = true;
    CHECK(!b.was_pressed(dt_vf::CabDoor, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Pressing LB while X was already held does not misfire LB+X edge");

    // Simultaneous LB+Y on same frame -> BicsLapBar TRUE, BoardExit FALSE (no accidental eject!)
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    pad = prev_pad;
    pad.lb = true;
    pad.btn_y = true;
    CHECK(b.is_down(dt_vf::BicsLapBar, kbd, 512, 0u, pad), "LB+Y activates BicsLapBar");
    CHECK(!b.is_down(dt_vf::BoardExit, kbd, 512, 0u, pad), "LB+Y suppresses bare Y BoardExit");
    CHECK(b.was_pressed(dt_vf::BicsLapBar, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Simultaneous LB+Y fires BicsLapBar edge");
    CHECK(!b.was_pressed(dt_vf::BoardExit, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Simultaneous LB+Y does not fire BoardExit edge");

    // GradeFollow (LB+LS Click) vs CameraRecenter (bare LS Click): strictly disjoint & ghost-edge guarded!
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    pad = prev_pad;
    pad.ls_click = true;
    CHECK(b.was_pressed(dt_vf::CameraRecenter, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Bare LS Click fires CameraRecenter");
    CHECK(!b.was_pressed(dt_vf::GradeFollow, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Bare LS Click does NOT fire GradeFollow");

    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    prev_pad.lb = true;
    pad = prev_pad;
    pad.ls_click = true;
    CHECK(b.was_pressed(dt_vf::GradeFollow, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "LB+LS Click fires GradeFollow");
    CHECK(!b.was_pressed(dt_vf::CameraRecenter, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "LB+LS Click suppresses bare CameraRecenter");
    // Releasing LB before releasing LS Click must not ghost-trigger CameraRecenter
    prev_pad = pad;
    pad.lb = false;
    CHECK(!b.was_pressed(dt_vf::CameraRecenter, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Releasing LB while LS Click still held does NOT ghost-trigger CameraRecenter");
    // Holding LS Click first then pressing LB must not misfire GradeFollow
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    prev_pad.ls_click = true;
    pad = prev_pad;
    pad.lb = true;
    CHECK(!b.was_pressed(dt_vf::GradeFollow, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Holding LS Click then pressing LB does NOT misfire GradeFollow");

    // Non-chorded button A (AutoLevel) still works while holding LB!
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    prev_pad.lb = true;
    pad = prev_pad;
    pad.btn_a = true;
    CHECK(b.is_down(dt_vf::AutoLevel, kbd, 512, 0u, pad), "Non-chorded A works while holding LB");
    CHECK(b.was_pressed(dt_vf::AutoLevel, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad),
          "Non-chorded A edge works while holding LB");

    // Extra button mask supports Back (btn 4) for ControlsHud
    prev_pad = dt_vf::GamepadRawState{};
    prev_pad.connected = true;
    pad = prev_pad;
    CHECK(b.is_down(dt_vf::ControlsHud, kbd, 512, 0u, pad, (1u << 4u)), "Back bit triggers ControlsHud");
    CHECK(b.was_pressed(dt_vf::ControlsHud, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad, (1u << 4u), 0u),
          "Back rising edge triggers ControlsHud");
    CHECK(!b.was_pressed(dt_vf::ControlsHud, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad, (1u << 4u), (1u << 4u)),
          "Back held does not re-trigger ControlsHud");

    // Keyboard, Mouse, Analog axes & triggers, and latched key mask
    b.set_kb_bind(dt_vf::Horn, 1, dt_vf::mouse_bind(4));
    b.set_pad_bind(dt_vf::BoomRaise, 0, dt_vf::pad_axis_neg(3)); // RS Up
    b.set_pad_bind(dt_vf::BoomLower, 0, dt_vf::pad_trig(5));     // RT

    kbd[16] = true; // M
    CHECK(b.is_down(dt_vf::Horn, kbd, 512, 0u, pad), "Horn KB key M down");
    CHECK(b.was_pressed(dt_vf::Horn, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad), "Horn KB rising edge");
    prev_kbd[16] = true;
    CHECK(!b.was_pressed(dt_vf::Horn, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad), "Horn KB held no edge");
    kbd[16] = false;
    prev_kbd[16] = false;

    const uint32_t m4_mask = (1u << 3u);
    CHECK(b.is_down(dt_vf::Horn, kbd, 512, m4_mask, pad), "Horn Mouse4 down");
    CHECK(b.was_pressed(dt_vf::Horn, kbd, prev_kbd, 512, m4_mask, 0u, pad, prev_pad), "Horn Mouse4 rising edge");
    CHECK(!b.was_pressed(dt_vf::Horn, kbd, prev_kbd, 512, m4_mask, m4_mask, pad, prev_pad), "Horn Mouse4 held no edge");

    const uint64_t latched = b.match_key_action_mask(9u); // F
    CHECK((latched & (1ull << dt_vf::BoardExit)) != 0ull, "match_key_action_mask matches BoardExit");
    CHECK(b.was_pressed(dt_vf::BoardExit, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad, 0u, 0u, latched),
          "Latched key mask delivers 0-tick press");

    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.ry = -0.80f;
    pad.rt = 0.72f;
    CHECK(b.is_down(dt_vf::BoomRaise, kbd, 512, 0u, pad), "PadAxisNeg RS Up down");
    CHECK(std::fabs(b.eval_analog(dt_vf::BoomRaise, kbd, 512, 0u, pad) - 0.80f) < 1e-4f, "PadAxisNeg analog value");
    CHECK(b.is_down(dt_vf::BoomLower, kbd, 512, 0u, pad), "PadTrigger RT down");
    CHECK(std::fabs(b.eval_analog(dt_vf::BoomLower, kbd, 512, 0u, pad) - 0.72f) < 1e-4f, "PadTrigger analog value");
    CHECK(b.was_pressed(dt_vf::BoomLower, kbd, prev_kbd, 512, 0u, 0u, pad, prev_pad), "PadTrigger rising edge");
}

// ----------------------------------------------------------------------------
// 3. Formatting Tests (KB, Mouse, Pad, Chords, Axes, Triggers, Truncation Safety)
// ----------------------------------------------------------------------------
void test_formatting() {
    auto fmt = [](dt_vf::BindSlot sl) -> std::string {
        char buf[32]{};
        dt_vf::format_bind(sl, buf, static_cast<int>(sizeof(buf)));
        return std::string(buf);
    };

    CHECK(fmt(dt_vf::kNoBind) == "---", "Format None");
    CHECK(fmt(dt_vf::key_bind(9)) == "F", "Format F");
    CHECK(fmt(dt_vf::key_bind(44)) == "Space", "Format Space");
    CHECK(fmt(dt_vf::key_bind(43)) == "Tab", "Format Tab");
    CHECK(fmt(dt_vf::key_bind(225)) == "LShift", "Format LShift");
    CHECK(fmt(dt_vf::key_bind(47)) == "[", "Format [");
    CHECK(fmt(dt_vf::key_bind(48)) == "]", "Format ]");
    CHECK(fmt(dt_vf::key_bind(54)) == ",", "Format ,");
    CHECK(fmt(dt_vf::key_bind(55)) == ".", "Format .");
    CHECK(fmt(dt_vf::key_bind(300)) == "Key #300", "Format unknown scancode fallback");
    CHECK(fmt(dt_vf::mouse_bind(1)) == "LMB", "Format LMB");
    CHECK(fmt(dt_vf::mouse_bind(2)) == "MMB", "Format MMB");
    CHECK(fmt(dt_vf::mouse_bind(3)) == "RMB", "Format RMB");
    CHECK(fmt(dt_vf::mouse_bind(4)) == "Mouse4", "Format Mouse4");
    CHECK(fmt(dt_vf::mouse_bind(5)) == "Mouse5", "Format Mouse5");
    CHECK(fmt(dt_vf::pad_btn(3)) == "Y", "Format Y");
    CHECK(fmt(dt_vf::pad_btn(4)) == "Back", "Format Back");
    CHECK(fmt(dt_vf::pad_btn(7)) == "LS Click", "Format LS Click");
    CHECK(fmt(dt_vf::pad_btn(8)) == "RS Click", "Format RS Click");
    CHECK(fmt(dt_vf::pad_btn(10)) == "RB", "Format RB");
    CHECK(fmt(dt_vf::pad_btn(14)) == "D-Right", "Format D-Right");
    CHECK(fmt(dt_vf::pad_chord_btn(2)) == "LB+X", "Format LB+X");
    CHECK(fmt(dt_vf::pad_chord_btn(3)) == "LB+Y", "Format LB+Y");
    CHECK(fmt(dt_vf::pad_chord_btn(10)) == "LB+RB", "Format LB+RB");
    CHECK(fmt(dt_vf::pad_chord_btn(11)) == "LB+D-Up", "Format LB+D-Up");
    CHECK(fmt(dt_vf::pad_chord_btn(12)) == "LB+D-Down", "Format LB+D-Down");
    CHECK(fmt(dt_vf::pad_chord_btn(13)) == "LB+D-Left", "Format LB+D-Left");
    CHECK(fmt(dt_vf::pad_chord_btn(14)) == "LB+D-Right", "Format LB+D-Right");
    CHECK(fmt(dt_vf::pad_axis_neg(1)) == "LS Up", "Format LS Up");
    CHECK(fmt(dt_vf::pad_axis_pos(2)) == "RS Right", "Format RS Right");
    CHECK(fmt(dt_vf::pad_trig(4)) == "LT", "Format LT");
    CHECK(fmt(dt_vf::pad_trig(5)) == "RT", "Format RT");

    // Tiny buffer safety
    char tiny[4]{'Z', 'Z', 'Z', 'Z'};
    dt_vf::format_bind(dt_vf::pad_chord_btn(14), tiny, 4);
    CHECK(tiny[3] == '\0' && std::strcmp(tiny, "LB+") == 0, "Tiny buffer safely truncates & NUL-terminates");
    char one[1]{'X'};
    dt_vf::format_bind(dt_vf::key_bind(44), one, 1);
    CHECK(one[0] == '\0', "1-byte buffer writes NUL only");
    dt_vf::format_bind(dt_vf::key_bind(44), one, 0); // Must not crash or write
}

// ----------------------------------------------------------------------------
// 4. TOML Serialize -> Parse Lossless Roundtrip & Embedded Settings Coexistence
// ----------------------------------------------------------------------------
void test_toml_roundtrip() {
    dt_vf::VfBindings orig{};
    orig.apply_defaults(dt_vf::SkidControlLayout::DualStickIso);

    // Mutate actions across every BindKind
    orig.set_kb_bind(dt_vf::BoardExit, 1, dt_vf::mouse_bind(4));
    orig.set_kb_bind(dt_vf::Horn, 0, dt_vf::key_bind(300)); // sc300 fallback
    orig.set_kb_bind(dt_vf::Horn, 1, dt_vf::mouse_bind(3)); // RMB
    orig.clear_kb_binds(dt_vf::Range3);
    orig.set_pad_bind(dt_vf::BoomRaise, 0, dt_vf::pad_axis_neg(3));
    orig.set_pad_bind(dt_vf::BoomLower, 0, dt_vf::pad_axis_pos(3));
    orig.set_pad_bind(dt_vf::BucketDump, 0, dt_vf::pad_trig(5));
    orig.set_pad_bind(dt_vf::BucketCurl, 0, dt_vf::pad_trig(4));
    orig.set_pad_bind(dt_vf::CabDoor, 1, dt_vf::pad_chord_btn(0)); // LB+A
    orig.set_kb_bind(dt_vf::GradeFollow, 1, dt_vf::key_bind(74)); // Home alt
    orig.set_pad_bind(dt_vf::GradeFollow, 1, dt_vf::pad_chord_btn(8)); // LB+RS Click alt
    orig.set_pad_bind(dt_vf::ControlsHud, 0, dt_vf::pad_btn(6));   // Start
    orig.clear_pad_binds(dt_vf::DepthHold);

    char toml_buf[8192]{};
    const size_t n = dt_vf::serialize_bindings_toml(orig, toml_buf, sizeof(toml_buf), true);
    CHECK(n > 1000u && n < sizeof(toml_buf) - 1u, "Serialized TOML fits cleanly in 8 KB buffer");
    CHECK(toml_buf[n] == '\0', "Serialized TOML is NUL-terminated");

    // Embed inside a realistic settings.vehicle_framework.toml alongside audio keys
    std::string full_file =
        "# Dirt Town Vehicle Framework audio & control settings\n"
        "sfx_volume_pct = 85\n"
        "sfx_muted = 0\n"
        "engine_volume_pct = 110\n"
        "engine_muted = 0\n";
    full_file.append(toml_buf, n);

    dt_vf::VfBindings loaded{};
    dt_vf::parse_bindings_toml(loaded, full_file.data(), full_file.size());

    CHECK(loaded.layout == orig.layout, "Roundtrip preserves layout (DualStickIso)");
    CHECK(loaded.pad_chord_mask == orig.pad_chord_mask, "Roundtrip preserves pad_chord_mask");
    for (int i = 0; i < 512; ++i) {
        if (loaded.kbd_mask[i] != orig.kbd_mask[i]) {
            CHECK(false, "Roundtrip kbd_mask mismatch");
            break;
        }
    }
    for (int a = 0; a < dt_vf::VfActionCount; ++a) {
        CHECK(loaded.actions[a].kb[0] == orig.actions[a].kb[0], "Roundtrip kb[0] exact match");
        CHECK(loaded.actions[a].kb[1] == orig.actions[a].kb[1], "Roundtrip kb[1] exact match");
        CHECK(loaded.actions[a].pad[0] == orig.actions[a].pad[0], "Roundtrip pad[0] exact match");
        CHECK(loaded.actions[a].pad[1] == orig.actions[a].pad[1], "Roundtrip pad[1] exact match");
    }

    // Leading [bindings.*] override BEFORE trailing layout key must survive!
    const char* reordered =
        "[bindings.boom_raise]\n"
        "kb = [\"key:PgUp\", \"none\"]\n"
        "pad = [\"chord:LB+RB\", \"none\"]\n"
        "[bindings.horn]\n"
        "kb = [\"mouse:M5\", \"none\"]\n"
        "skid_control_layout = 2\n";
    dt_vf::VfBindings ord{};
    dt_vf::parse_bindings_toml(ord, reordered, std::strlen(reordered));
    CHECK(ord.layout == dt_vf::SkidControlLayout::TrackLevers, "Pass 1 picks up trailing layout = 2");
    CHECK(ord.actions[dt_vf::BoomRaise].kb[0] == dt_vf::key_bind(75), "Leading boom_raise override survives trailing layout");
    CHECK(ord.actions[dt_vf::BoomRaise].pad[0] == dt_vf::pad_chord_btn(10), "Leading pad chord override survives");
    CHECK(ord.actions[dt_vf::BoomLower].kb[0] == dt_vf::key_bind(24), "Untouched boom_lower gets TrackLevers default U");
    CHECK(ord.actions[dt_vf::Horn].kb[0] == dt_vf::mouse_bind(5), "Leading horn mouse override survives");

    // Truncation safety for tiny output buffers
    char small_buf[32]{};
    const size_t sn = dt_vf::serialize_bindings_toml(orig, small_buf, sizeof(small_buf), true);
    CHECK(sn == sizeof(small_buf) - 1u && small_buf[sizeof(small_buf) - 1u] == '\0',
          "Small serialize buffer truncates safely with NUL terminator");
    CHECK(dt_vf::serialize_bindings_toml(orig, nullptr, 0u, true) == 0u, "Zero-cap serialize returns 0 safely");
}

// ----------------------------------------------------------------------------
// 5. Malformed TOML Resilience & Reset All / Preset Switching
// ----------------------------------------------------------------------------
void test_malformed_toml_and_reset() {
    const char* garbage =
        "\r\n"
        "# Comment line with = [brackets] and \"quotes\"\r\n"
        "skid_control_layout = 99999\r\n"
        "not_a_key_value_line\r\n"
        "=== broken ===\r\n"
        "[bindings.does_not_exist]\r\n"
        "kb = [\"key:A\", \"key:B\"]\r\n"
        "[bindings.board_exit]\r\n"
        "kb = [\"key:sc41\", \"key:sc9999\"] # Escape & OOB rejected\r\n"
        "pad = [\"chord:LB+LB\", \"chord:LB+99\"] # invalid chords rejected\r\n"
        "[bindings.horn]\r\n"
        "kb = [\"key:Z\" # unterminated array & quote\r\n"
        "pad = []\r\n"
        "[bindings.cab_door]\r\n"
        "kb = [\"mouse:999999999999\", \"key:G\", \"extra_ignored\"]\r\n"
        "pad = [\"trig:99\", \"axis:BAD\"]\r\n"
        "[unclosed_section\r\n"
        "kb = [\"key:A\"]\r\n";

    dt_vf::VfBindings b{};
    dt_vf::parse_bindings_toml(b, garbage, std::strlen(garbage));

    CHECK(b.layout == dt_vf::SkidControlLayout::ClassicKb, "Out-of-range layout falls back to ClassicKb");
    CHECK(b.actions[dt_vf::BoardExit].kb[0].is_empty(), "Escape sc41 decodes safely to kNoBind");
    CHECK(b.actions[dt_vf::BoardExit].kb[1].is_empty(), "OOB sc9999 decodes safely to kNoBind");
    CHECK(b.actions[dt_vf::BoardExit].pad[0].is_empty(), "chord:LB+LB rejected safely");
    CHECK(b.actions[dt_vf::BoardExit].pad[1].is_empty(), "chord:LB+99 rejected safely");
    CHECK(b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(29), "Partial 1-element array parses Z safely");
    CHECK(b.actions[dt_vf::Horn].kb[1].is_empty(), "Missing 2nd array element defaults to kNoBind");
    CHECK(b.actions[dt_vf::Horn].pad[0].is_empty() && b.actions[dt_vf::Horn].pad[1].is_empty(), "Empty array clears pad");
    CHECK(b.actions[dt_vf::CabDoor].kb[0].is_empty(), "Overflowing mouse button rejected");
    CHECK(b.actions[dt_vf::CabDoor].kb[1] == dt_vf::key_bind(10), "Valid 2nd slot still parsed after bad 1st slot");
    CHECK(b.actions[dt_vf::CabDoor].pad[0].is_empty() && b.actions[dt_vf::CabDoor].pad[1].is_empty(), "Bad trig/axis safe");
    CHECK(!b.masks_scancode(41), "Escape never enters kbd_mask even on malformed TOML");
    // Untouched action kept its default
    CHECK(b.actions[dt_vf::Wiper].kb[0] == dt_vf::key_bind(12), "Untouched action keeps default I");

    // NULL / empty buffer loads clean defaults
    dt_vf::VfBindings empty_loaded{};
    dt_vf::parse_bindings_toml(empty_loaded, nullptr, 0u);
    CHECK(empty_loaded.actions[dt_vf::BoardExit].kb[0] == dt_vf::key_bind(9), "NULL TOML yields clean defaults");

    // Preset switching preserves custom non-hydraulic bindings, Reset All resets everything
    b.apply_defaults();
    b.set_kb_bind(dt_vf::Horn, 0, dt_vf::key_bind(29)); // Z
    b.apply_layout_preset(dt_vf::SkidControlLayout::TrackLevers);
    CHECK(b.layout == dt_vf::SkidControlLayout::TrackLevers, "Layout switched to TrackLevers");
    CHECK(b.actions[dt_vf::BoomRaise].kb[0] == dt_vf::key_bind(21), "TrackLevers BoomRaise = R");
    CHECK(b.actions[dt_vf::BoomLower].kb[0] == dt_vf::key_bind(24), "TrackLevers BoomLower = U");
    CHECK(b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(29), "Layout preset keeps custom Horn bind");

    b.reset_all();
    CHECK(b.layout == dt_vf::SkidControlLayout::ClassicKb, "Reset All restores ClassicKb");
    CHECK(b.actions[dt_vf::BoomRaise].kb[0] == dt_vf::key_bind(82), "Reset All restores BoomRaise = Up");
    CHECK(b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(16), "Reset All restores Horn = M");
}

// ----------------------------------------------------------------------------
// 6. DtControlsUiApi Shared Multi-Mod Coordinator & Panel Lifecycle
// ----------------------------------------------------------------------------
dt_vf::VfControlsUiCoordinator g_test_coord{};

void coord_set(const char* id)            { g_test_coord.set_active_filter(id); }
const char* coord_get(void)               { return g_test_coord.get_active_filter(); }
uint8_t coord_is(const char* id)          { return g_test_coord.is_filter_active(id); }
void coord_clear_vanilla(int32_t showing) { g_test_coord.clear_if_vanilla_changed(showing); }

const DtControlsUiApi g_test_coord_api{
    DT_CONTROLS_UI_API_VERSION,
    sizeof(DtControlsUiApi),
    coord_set,
    coord_get,
    coord_is,
    coord_clear_vanilla,
};

// Mock ImGui backend for testing both combo selection and Paper-UI rendering/overlap!
struct MockUiState {
    float font_sz = 18.0f;
    float avail_w = 880.0f;
    dt_vf::VfUiVec2 cur{0.0f, 0.0f};
    std::string click_selectable;
    std::string click_button_substr;
    bool saw_capture_strip = false;
    bool saw_settings_pending = false;
    int push_depth = 0;

    struct BtnRect {
        float x0, y0, x1, y1;
        std::string label;
    };
    std::vector<BtnRect> buttons;
};

MockUiState* g_mock_ui = nullptr;

void* VF_CTRL_UI_ABI mock_win_dl() { return reinterpret_cast<void*>(0x1000); }
void  VF_CTRL_UI_ABI mock_add_line(void*, const dt_vf::VfUiVec2&, const dt_vf::VfUiVec2&, uint32_t, float) {}
void  VF_CTRL_UI_ABI mock_add_rect(void*, const dt_vf::VfUiVec2&, const dt_vf::VfUiVec2&, uint32_t, float, float, int) {}
void  VF_CTRL_UI_ABI mock_add_rect_filled(void*, const dt_vf::VfUiVec2&, const dt_vf::VfUiVec2&, uint32_t, float, int) {}
dt_vf::VfUiVec2 VF_CTRL_UI_ABI mock_cursor() { return g_mock_ui->cur; }
void  VF_CTRL_UI_ABI mock_set_cursor(const dt_vf::VfUiVec2& p) { g_mock_ui->cur = p; }
dt_vf::VfUiVec2 VF_CTRL_UI_ABI mock_available() { return {g_mock_ui->avail_w, 600.0f}; }
void  VF_CTRL_UI_ABI mock_draw_label(int, dt_vf::VfUiVec2, const char* txt, float, int) {
    if (txt && (std::strstr(txt, "Listening (") || std::strstr(txt, "Holding LB +"))) {
        g_mock_ui->saw_capture_strip = true;
    }
    if (txt && std::strcmp(txt, "Waiting for Vehicle Framework settings") == 0) {
        g_mock_ui->saw_settings_pending = true;
    }
}
float VF_CTRL_UI_ABI mock_font_size() { return g_mock_ui->font_sz; }
void  VF_CTRL_UI_ABI mock_push_id(const char*) { ++g_mock_ui->push_depth; }
void  VF_CTRL_UI_ABI mock_pop_id() { --g_mock_ui->push_depth; }
void  VF_CTRL_UI_ABI mock_dummy(const dt_vf::VfUiVec2& sz) { g_mock_ui->cur.y += sz.y; }
dt_vf::VfUiVec2 VF_CTRL_UI_ABI mock_calc_text(const char* s, const char*, bool, float) {
    int n = 0;
    while (s && s[n]) {
        if (s[n] == '#' && s[n + 1] == '#') break;
        ++n;
    }
    return {static_cast<float>(n) * g_mock_ui->font_sz * 0.56f, g_mock_ui->font_sz};
}
bool  VF_CTRL_UI_ABI mock_paper_button(const char* lbl, uint32_t, uint8_t, float em_pad, const char*) {
    const dt_vf::VfUiVec2 tsz = mock_calc_text(lbl, nullptr, true, -1.0f);
    const float w = tsz.x + em_pad * g_mock_ui->font_sz;
    const float h = g_mock_ui->font_sz * 1.4f;
    g_mock_ui->buttons.push_back({g_mock_ui->cur.x, g_mock_ui->cur.y, g_mock_ui->cur.x + w, g_mock_ui->cur.y + h,
                                  lbl ? std::string(lbl) : std::string()});
    return !g_mock_ui->click_button_substr.empty() && lbl
        && std::strstr(lbl, g_mock_ui->click_button_substr.c_str()) != nullptr;
}
bool  VF_CTRL_UI_ABI mock_selectable(const char* lbl, bool, int, const dt_vf::VfUiVec2&) {
    return !g_mock_ui->click_selectable.empty() && lbl && g_mock_ui->click_selectable == lbl;
}

dt_vf::VfControlsImGuiApi make_mock_ui_api() {
    dt_vf::VfControlsImGuiApi api{};
    api.get_window_drawlist = mock_win_dl;
    api.add_line = mock_add_line;
    api.add_rect = mock_add_rect;
    api.add_rect_filled = mock_add_rect_filled;
    api.cursor = mock_cursor;
    api.set_cursor = mock_set_cursor;
    api.available = mock_available;
    api.draw_label = mock_draw_label;
    api.font_size = mock_font_size;
    api.push_id = mock_push_id;
    api.pop_id = mock_pop_id;
    api.dummy = mock_dummy;
    api.paper_button = mock_paper_button;
    api.selectable = mock_selectable;
    api.calc_text_size = mock_calc_text;
    return api;
}

void test_controls_ui_coordinator_and_multi_mod() {
    g_test_coord = dt_vf::VfControlsUiCoordinator{};
    const DtControlsUiApi* coord = &g_test_coord_api;

    CHECK(coord->api_version == 1u, "DtControlsUiApi version == 1");
    CHECK(DT_CONTROLS_UI_HAS_FIELD(coord, clear_if_vanilla_changed), "DT_CONTROLS_UI_HAS_FIELD works");
    CHECK(coord->get_active_filter() == nullptr, "Initial active filter is NULL");
    CHECK(coord->is_filter_active("vehicle_framework") == 0u, "VF filter initially inactive");

    // Direct filter switching across 3 mods
    coord->set_active_filter("vehicle_framework");
    CHECK(coord->is_filter_active("vehicle_framework") == 1u, "VF filter active");
    CHECK(coord->is_filter_active("qh400_helicopter") == 0u, "QH400 filter inactive while VF active");

    coord->set_active_filter("qh400_helicopter");
    CHECK(coord->is_filter_active("qh400_helicopter") == 1u, "QH400 filter active");
    CHECK(coord->is_filter_active("vehicle_framework") == 0u, "VF filter deactivated cleanly");

    coord->set_active_filter("ridge10_glider");
    CHECK(std::strcmp(coord->get_active_filter(), "ridge10_glider") == 0, "RIDGE10 filter active");

    // clear_if_vanilla_changed guards
    coord->clear_if_vanilla_changed(DT_CONTROLS_UI_SHOWING_EVERYTHING); // -1
    CHECK(coord->is_filter_active("ridge10_glider") == 1u, "showing=-1 preserves active mod filter");
    coord->clear_if_vanilla_changed(DT_CONTROLS_UI_SHOWING_COMBO_GUARD); // -2
    CHECK(coord->is_filter_active("ridge10_glider") == 1u, "showing=-2 preserves active mod filter");
    coord->clear_if_vanilla_changed(DT_CONTROLS_UI_SHOWING_MOD_MASK); // 14
    CHECK(coord->is_filter_active("ridge10_glider") == 1u, "showing=14 sentinel preserves active mod filter");
    coord->clear_if_vanilla_changed(0); // vanilla category 0
    CHECK(coord->get_active_filter() == nullptr, "showing=0 clears active mod filter");

    coord->set_active_filter("vehicle_framework");
    coord->clear_if_vanilla_changed(5); // vanilla category 5
    CHECK(coord->get_active_filter() == nullptr, "showing=5 clears active mod filter");

    coord->set_active_filter("vehicle_framework");
    coord->set_active_filter("");
    CHECK(coord->get_active_filter() == nullptr, "Empty string clears active filter");

    // Simulate 3 concurrent mods chained inside Dirt Town's Controls Panel!
    dt_vf::VfControlsUiContext mod_vf{};
    mod_vf.filter_id = "vehicle_framework";
    mod_vf.filter_label = "mod vehicles";

    dt_vf::VfControlsUiContext mod_qh{};
    mod_qh.filter_id = "qh400_helicopter";
    mod_qh.filter_label = "helicopter";

    dt_vf::VfControlsUiContext mod_r10{};
    mod_r10.filter_id = "ridge10_glider";
    mod_r10.filter_label = "hang glider";

    struct FakePanelState {
        int32_t showing = -1;
        uint32_t pad = 0u;
        uint32_t fold_mask = 0u;
    } state{};

    MockUiState mock{};
    g_mock_ui = &mock;
    const auto ui_api = make_mock_ui_api();

    auto run_panel_frame = [&](bool open_combo, int32_t vanilla_pick, const char* mod_pick,
                               bool& vf_drew, bool& qh_drew, bool& r10_drew, int32_t& showing_during_vanilla) {
        mock.click_selectable = mod_pick ? std::string(mod_pick) : std::string();

        // Entry (outer -> inner)
        mod_vf.on_panel_begin(&state, coord);
        mod_qh.on_panel_begin(&state, coord);
        mod_r10.on_panel_begin(&state, coord);

        // Combo begin
        const char* preview = "everything";
        preview = mod_vf.on_showing_combo_begin(preview, coord);
        preview = mod_qh.on_showing_combo_begin(preview, coord);
        preview = mod_r10.on_showing_combo_begin(preview, coord);
        (void)preview;

        if (open_combo) {
            mod_vf.on_showing_combo_opened(coord);
            mod_qh.on_showing_combo_opened(coord);
            mod_r10.on_showing_combo_opened(coord);
            // Vanilla combo items run
            if (vanilla_pick >= -1) {
                state.showing = vanilla_pick;
            }
            // Mod selectables run (chained before EndCombo)
            mod_vf.on_showing_combo_end(ui_api, coord);
            mod_qh.on_showing_combo_end(ui_api, coord);
            mod_r10.on_showing_combo_end(ui_api, coord);
        }

        // Before vanilla category loop
        mod_vf.on_before_filter(coord);
        mod_qh.on_before_filter(coord);
        mod_r10.on_before_filter(coord);
        showing_during_vanilla = state.showing;

        // Scroll end (each mod checks whether to render)
        vf_drew  = mod_vf.on_scroll_end_should_draw(coord);
        qh_drew  = mod_qh.on_scroll_end_should_draw(coord);
        r10_drew = mod_r10.on_scroll_end_should_draw(coord);

        // Exit
        mod_r10.on_panel_end(&state);
        mod_qh.on_panel_end(&state);
        mod_vf.on_panel_end(&state);
    };

    bool vf_d = false, qh_d = false, r10_d = false;
    int32_t van_show = 0;

    // Frame 1: Vanilla Everything (-1) -> all 3 mods draw, vanilla draws Everything (-1)
    state.showing = -1;
    run_panel_frame(false, -99, nullptr, vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == -1 && vf_d && qh_d && r10_d, "Everything view draws vanilla + all 3 mods");

    // Frame 2: User picks "mod vehicles" -> vanilla masked to 14, ONLY VF draws, state restored to -1!
    run_panel_frame(true, -99, "mod vehicles", vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == 14, "Selecting VF masks vanilla loop with showing=14");
    CHECK(vf_d && !qh_d && !r10_d, "Only VF draws when VF filter selected");
    CHECK(state.showing == -1, "Panel epilogue restores showing to -1");

    // Frame 3: User switches from "mod vehicles" to "helicopter" -> ONLY QH400 draws!
    run_panel_frame(true, -99, "helicopter", vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == 14, "Switching to QH400 keeps vanilla masked to 14");
    CHECK(!vf_d && qh_d && !r10_d, "Only QH400 draws after switching filter");
    CHECK(coord->is_filter_active("qh400_helicopter") == 1u, "Coordinator active filter is QH400");

    // Frame 4: User switches from "helicopter" to "hang glider" -> ONLY RIDGE10 draws!
    run_panel_frame(true, -99, "hang glider", vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == 14 && !vf_d && !qh_d && r10_d, "Only RIDGE10 draws after switching to hang glider");

    // Frame 5: User opens combo and picks vanilla "everything" (-1) -> all 3 mods + vanilla draw!
    run_panel_frame(true, -1, nullptr, vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == -1 && vf_d && qh_d && r10_d, "Picking vanilla Everything restores all sections");
    CHECK(coord->get_active_filter() == nullptr, "Coordinator cleared back to NULL");

    // Frame 6: User picks vanilla Dozer (5) -> NO mod draws, vanilla sees 5!
    run_panel_frame(true, 5, nullptr, vf_d, qh_d, r10_d, van_show);
    CHECK(van_show == 5 && !vf_d && !qh_d && !r10_d, "Vanilla Dozer category hides all mod sections");
    CHECK(state.showing == 5, "Vanilla category showing=5 stays intact");

    // Auto-showing non-clobbering: player sits in QH-400 -> VF must NOT clear QH-400's auto-showing!
    int32_t auto_res = 2;
    auto_res = mod_qh.on_auto_showing(true, auto_res, coord);
    CHECK(auto_res == -1 && coord->is_filter_active("qh400_helicopter") == 1u, "QH400 auto-showing selects helicopter");
    auto_res = mod_vf.on_auto_showing(false, auto_res, coord);
    CHECK(coord->is_filter_active("qh400_helicopter") == 1u, "VF auto-showing does NOT clobber QH400 filter");

    // Player sits in VF vehicle -> VF auto-showing selects mod vehicles and opens all 4 sections
    mod_vf.sec_open[2] = false;
    mod_vf.sec_open[3] = false;
    auto_res = mod_vf.on_auto_showing(true, 3, coord);
    CHECK(auto_res == -1 && coord->is_filter_active("vehicle_framework") == 1u, "VF auto-showing selects VF");
    CHECK(mod_vf.sec_open[0] && mod_vf.sec_open[1] && mod_vf.sec_open[2] && mod_vf.sec_open[3],
          "VF auto-showing opens all 4 sections");
}

// ----------------------------------------------------------------------------
// 7. Paper-UI Scaling (100% & 200%), Non-Overlapping Columns, Fold Sync & Capture
// ----------------------------------------------------------------------------
void test_paper_ui_and_capture() {
    dt_vf::VfBindings b{};
    b.apply_defaults();
    dt_vf::VfControlsUiContext ctx{};
    ctx.open_all_sections();

    struct FakePanelState {
        int32_t showing = -1;
        uint32_t pad = 0u;
        uint32_t fold_mask = 1u;
    } state{};
    ctx.active_state = &state;

    MockUiState mock{};
    g_mock_ui = &mock;
    const auto ui_api = make_mock_ui_api();

    // Verify non-overlapping button rects at BOTH 100% (fs=18) and 200% (fs=36) scales!
    for (float fs : {18.0f, 36.0f}) {
        mock.font_sz = fs;
        mock.avail_w = 880.0f;
        mock.cur = {0.0f, 0.0f};
        mock.buttons.clear();
        mock.click_button_substr.clear();
        mock.push_depth = 0;

        const bool changed = dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api);
        CHECK(!changed, "Idle draw returns changed == false");
        CHECK(mock.push_depth == 0, "push_id / pop_id balanced");
        CHECK(mock.buttons.size() > 100u, "Rendered preset buttons + section headers + 36*6 bind/clear cells");

        // Every pair of buttons on the same horizontal row must be strictly non-overlapping!
        bool any_overlap = false;
        for (size_t i = 0; i < mock.buttons.size(); ++i) {
            for (size_t j = i + 1; j < mock.buttons.size(); ++j) {
                const auto& a = mock.buttons[i];
                const auto& c = mock.buttons[j];
                if (std::fabs(a.y0 - c.y0) < 2.0f) {
                    if (a.x0 < c.x1 - 0.5f && c.x0 < a.x1 - 0.5f) {
                        std::fprintf(stderr, "OVERLAP (fs=%.0f): '%s' [%.1f..%.1f] vs '%s' [%.1f..%.1f]\n",
                                     fs, a.label.c_str(), a.x0, a.x1, c.label.c_str(), c.x0, c.x1);
                        any_overlap = true;
                    }
                }
            }
        }
        CHECK(!any_overlap, "Zero horizontal button overlap at 100% and 200% UI scale");
    }

    // Open All / Fold All sync via state + 0x08
    state.fold_mask = 0u;
    mock.cur = {0.0f, 0.0f};
    dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api);
    CHECK(!ctx.sec_open[0] && !ctx.sec_open[1] && !ctx.sec_open[2] && !ctx.sec_open[3],
          "fold_mask -> 0 folds all 4 sections");

    state.fold_mask = 1u;
    mock.cur = {0.0f, 0.0f};
    dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api);
    CHECK(ctx.sec_open[0] && ctx.sec_open[1] && ctx.sec_open[2] && ctx.sec_open[3],
          "fold_mask -> 1 opens all 4 sections");

    b.set_kb_bind(dt_vf::Horn, 0u, dt_vf::key_bind(29));
    mock.buttons.clear();
    mock.click_button_substr = "vf_pre_rst";
    mock.cur = {0.0f, 0.0f};
    CHECK(!dt_vf::draw_vf_controls_sections(ui_api, ctx, b, false, &g_test_coord_api),
          "Pending settings prevent the controls panel from changing bindings");
    CHECK(mock.saw_settings_pending && mock.buttons.empty(), "Pending settings show a status without edit buttons");
    CHECK(b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(29), "Pending settings preserve a custom binding");
    mock.click_button_substr = "vkb_4_0_0";
    dt_vf::draw_vf_controls_sections(ui_api, ctx, b, false, &g_test_coord_api);
    CHECK(!ctx.capture.active, "Pending settings prevent keyboard capture from starting");

    // Click preset button ("Track Levers") & then "Reset All"
    mock.click_button_substr = "vf_pre_track";
    mock.cur = {0.0f, 0.0f};
    CHECK(dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api), "Clicking Track Levers returns changed");
    CHECK(b.layout == dt_vf::SkidControlLayout::TrackLevers, "Clicking Track Levers switches layout");

    mock.click_button_substr = "vf_pre_rst";
    mock.cur = {0.0f, 0.0f};
    CHECK(dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api), "Clicking Reset All returns changed");
    CHECK(b.layout == dt_vf::SkidControlLayout::ClassicKb, "Clicking Reset All restores ClassicKb");

    // Capture strip & KB/Mouse/Gamepad (including LB+Button chord!) capture state machine
    mock.click_button_substr = "vkb_4_0_0"; // Horn KB slot 0
    mock.cur = {0.0f, 0.0f};
    dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api);
    CHECK(ctx.capture.active && ctx.capture.action == dt_vf::Horn && ctx.capture.column == 0u && ctx.capture.slot == 0u,
          "Clicking KB bind cell starts capture");

    mock.click_button_substr.clear();
    mock.saw_capture_strip = false;
    mock.cur = {0.0f, 0.0f};
    dt_vf::draw_vf_controls_sections(ui_api, ctx, b, true, &g_test_coord_api);
    CHECK(mock.saw_capture_strip, "Active capture renders prompt strip");

    // Escape cancels capture without modifying binding
    CHECK(dt_vf::vf_process_key_capture(ctx, b, 41u, false) == dt_vf::VfCaptureResult::Cancelled,
          "Escape cancels key capture");
    CHECK(!ctx.capture.active && b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(16),
          "Escape leaves binding unchanged");

    // Key capture binds new key
    ctx.capture.begin(dt_vf::Horn, 0u, 0u);
    CHECK(dt_vf::vf_process_key_capture(ctx, b, 29u /* Z */, false) == dt_vf::VfCaptureResult::Bound,
          "Key capture binds Z");
    CHECK(!ctx.capture.active && b.actions[dt_vf::Horn].kb[0] == dt_vf::key_bind(29), "Horn bound to Z");

    // Mouse capture ignores LMB(1) and binds Mouse4(4) after debounce clears
    ctx.capture.begin(dt_vf::Horn, 0u, 1u);
    ctx.capture.debounce_frames = 0u;
    CHECK(dt_vf::vf_process_mouse_capture(ctx, b, 1u) == dt_vf::VfCaptureResult::None, "LMB ignored by mouse capture");
    CHECK(dt_vf::vf_process_mouse_capture(ctx, b, 4u) == dt_vf::VfCaptureResult::Bound, "Mouse4 bound by capture");
    CHECK(b.actions[dt_vf::Horn].kb[1] == dt_vf::mouse_bind(4), "Horn alt bound to Mouse4");

    // Gamepad LB+Button chord capture: debounce -> hold LB -> tap Y => PadChordBtn(3) ("LB+Y")!
    ctx.capture.begin(dt_vf::CabDoor, 1u, 0u);
    dt_vf::GamepadRawState pad{};
    pad.connected = true;
    // Drain 2 debounce frames
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::None, "Debounce frame 1");
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::None, "Debounce frame 2");
    // Press LB -> arms chord mode, does NOT prematurely finish!
    pad.lb = true;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::None, "Pressing LB arms chord");
    CHECK(ctx.capture.active && ctx.capture.lb_chord_armed, "lb_chord_armed is true while holding LB");
    // Press Y while holding LB -> binds LB+Y!
    pad.btn_y = true;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::Bound, "LB+Y captured");
    CHECK(!ctx.capture.active && b.actions[dt_vf::CabDoor].pad[0] == dt_vf::pad_chord_btn(3),
          "CabDoor pad[0] bound to PadChordBtn(Y)");

    // Gamepad bare LB tap: press LB -> release LB alone => PadBtn(9) ("LB")!
    ctx.capture.begin(dt_vf::Wiper, 1u, 1u);
    ctx.capture.debounce_frames = 0u;
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    ctx.capture.prev_pad_buttons = 0u;
    pad.lb = true;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::None, "LB down arms");
    pad.lb = false;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::Bound, "LB release binds bare LB");
    CHECK(b.actions[dt_vf::Wiper].pad[1] == dt_vf::pad_btn(9), "Wiper pad[1] bound to bare LB");

    // Gamepad bare button (X), trigger (RT), and stick axis (RS Up) capture
    ctx.capture.begin(dt_vf::Horn, 1u, 0u);
    ctx.capture.debounce_frames = 0u;
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.btn_x = true;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::Bound, "Bare X captured");
    CHECK(b.actions[dt_vf::Horn].pad[0] == dt_vf::pad_btn(2), "Horn pad[0] bound to X");

    ctx.capture.begin(dt_vf::BoomRaise, 1u, 0u);
    ctx.capture.debounce_frames = 0u;
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.rt = 0.80f;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::Bound, "RT captured");
    CHECK(b.actions[dt_vf::BoomRaise].pad[0] == dt_vf::pad_trig(5), "BoomRaise pad[0] bound to RT");

    ctx.capture.begin(dt_vf::BoomLower, 1u, 0u);
    ctx.capture.debounce_frames = 0u;
    pad = dt_vf::GamepadRawState{};
    pad.connected = true;
    pad.ry = -0.85f;
    CHECK(dt_vf::vf_process_gamepad_capture(ctx, b, pad) == dt_vf::VfCaptureResult::Bound, "RS Up captured");
    CHECK(b.actions[dt_vf::BoomLower].pad[0] == dt_vf::pad_axis_neg(3), "BoomLower pad[0] bound to RS Up");
}

} // namespace

int main() {
    test_defaults_and_masks();
    test_chord_eval_and_edges();
    test_formatting();
    test_toml_roundtrip();
    test_malformed_toml_and_reset();
    test_controls_ui_coordinator_and_multi_mod();
    test_paper_ui_and_capture();

    std::printf("test_vf_bindings: %d passed, %d failed\n", g_checks_passed, g_checks_failed);
    return (g_checks_failed == 0) ? 0 : 1;
}
