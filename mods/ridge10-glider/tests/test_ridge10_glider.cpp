// Host C++20 ASan+UBSan verification suite for RIDGE 10 Hang Glider.
// Tests aerodynamics polar, coordinated turning, ridge lift, deploy/stow state machine,
// ergonomic hands-on-bar IK reach & boot-in-pod containment, canonical Dirt Town camera conventions,
// QH4M v4 multi-LOD + fast Huffman PNG decode, 16-player MP sync/relay/anti-spoofing/late-join,
// hardened 16p avatar deque lookup, frustum culling, adaptive LOD, and 3D spatial remote audio.

#define R10_NO_EMBEDDED_SHADERS 1

#include "dt_control_settings_file.h"
#include "r10_audio.h"
#include "r10_camera.h"
#include "r10_flight.h"
#include "r10_hud.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include "r10_multiplayer.h"
#include "r10_paint.h"
#include "r10_png.h"
#include "r10_pose.h"
#include "r10_render.h"
#include "r10_settings.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

#define EXPECT_NEAR(a, b, tol) do { \
    const double _a = static_cast<double>(a); \
    const double _b = static_cast<double>(b); \
    if (std::fabs(_a - _b) > (tol)) { \
        std::fprintf(stderr, "FAIL [%s:%d]: %s (%.6f) != %s (%.6f) tol=%.6f\n", __FILE__, __LINE__, #a, _a, #b, _b, (double)(tol)); \
        ++g_failures; \
    } \
} while (0)

void* host_alloc(size_t n) { return std::malloc(n); }
void  host_free(void* p) { std::free(p); }

float g_mock_hud_io[4] = {0.0f, 0.0f, 1280.0f, 720.0f};

void* R10_HUD_ABI mock_hud_io() { return g_mock_hud_io; }
void* R10_HUD_ABI mock_hud_viewport() { return g_mock_hud_io; }
void* R10_HUD_ABI mock_hud_drawlist(void*) {
    static std::vector<std::string> text;
    return &text;
}
void R10_HUD_ABI mock_hud_rect(void*, const r10_hud::Vec2&, const r10_hud::Vec2&, uint32_t, float, float, int) {}
void R10_HUD_ABI mock_hud_filled(void*, const r10_hud::Vec2&, const r10_hud::Vec2&, uint32_t, float, int) {}
void R10_HUD_ABI mock_hud_text(void* drawlist, const r10_hud::Vec2&, uint32_t, const char* start, const char*) {
    static_cast<std::vector<std::string>*>(drawlist)->emplace_back(start);
}

void test_native_walker_input_layouts() {
    const struct {
        uint32_t stride;
        uint32_t move_x;
        uint32_t move_z;
        uint32_t speed;
        uint32_t jump;
        bool vec_size_abi;
    } layouts[] = {
        {0x68u, 0x5cu, 0x60u, 0x65u, 0x66u, false},
        {0xe4u, 0xd8u, 0xdcu, 0xe0u, 0xe2u, false},
        {0xe8u, 0xdcu, 0xe0u, 0xe5u, 0xe6u, true},
    };
    for (const auto& layout : layouts) {
        alignas(8) uint8_t records[2u * 0xe8u]{};
        records[layout.jump] = 1u;
        auto* local = records + layout.stride;
        const float x = 0.4f, z = -0.75f;
        std::memcpy(local + layout.move_x, &x, sizeof(x));
        std::memcpy(local + layout.move_z, &z, sizeof(z));
        local[layout.speed] = 1u;
        const auto begin = reinterpret_cast<uintptr_t>(records);
        const auto end_or_count = layout.vec_size_abi ? 2u : (begin + 2u * layout.stride);
        bool previous = false;

        const auto neutral = r10::read_walker_input(begin, end_or_count, 1, layout.stride, 0.0f, previous, layout.vec_size_abi);
        EXPECT_NEAR(neutral.pitch_axis, 0.75f, 1e-4f);
        EXPECT_NEAR(neutral.roll_axis, 0.4f, 1e-4f);
        EXPECT_TRUE(neutral.valid_record && neutral.speed_tuck && !neutral.jump_held && !neutral.jump_pressed);

        local[layout.jump] = 1u;
        if (!layout.vec_size_abi) {
            EXPECT_TRUE(!r10::read_walker_input(begin, end_or_count - 4u, 1, layout.stride, 0.0f, previous, false).valid_record);
        } else {
            EXPECT_TRUE(!r10::read_walker_input(begin, 1u, 1, layout.stride, 0.0f, previous, true).valid_record);
        }
        EXPECT_TRUE(!r10::read_walker_input(begin, end_or_count, 2, layout.stride, 0.0f, previous, layout.vec_size_abi).valid_record);
        EXPECT_TRUE(r10::read_walker_input(begin, end_or_count, 1, layout.stride, 0.0f, previous, layout.vec_size_abi).jump_pressed);
        const auto held = r10::read_walker_input(begin, end_or_count, 1, layout.stride, 0.0f, previous, layout.vec_size_abi);
        EXPECT_TRUE(held.jump_held && !held.jump_pressed);
        local[layout.jump] = 0u;
        EXPECT_TRUE(!r10::read_walker_input(begin, end_or_count, 1, layout.stride, 0.0f, previous, layout.vec_size_abi).jump_held);
        local[layout.jump] = 1u;
        EXPECT_TRUE(r10::read_walker_input(begin, end_or_count, 1, layout.stride, 0.0f, previous, layout.vec_size_abi).jump_pressed);
    }
}

void test_early_second_jump() {
    for (const unsigned stride : {0x68u, 0xe4u}) {
        alignas(8) uint8_t records[2 * 0xe4u]{};
        const auto begin = reinterpret_cast<uintptr_t>(records);
        r10::GliderState state{};
        bool held = false;
        auto tick = [&](bool jump, float clearance, bool grounded = false, bool eligible = true) {
            records[2 * stride - 2] = jump;
            auto input = r10::read_walker_input(begin, begin + 2 * stride, 1, stride, 0, held);
            return state.update_on_foot_can_deploy(eligible, grounded, clearance, 1, input, {}, 1.0f / 60.0f);
        };
        auto quick_taps = [&] {
            EXPECT_TRUE(!tick(true, 0.1f));
            EXPECT_TRUE(!tick(false, 0.2f));
            EXPECT_TRUE(!tick(true, 0.3f));
        };
        quick_taps();
        for (int i = 0; i < 3; ++i) EXPECT_TRUE(!tick(false, 0.5f));
        EXPECT_TRUE(tick(false, 0.5f));
        EXPECT_TRUE(!tick(false, 0.5f));

        for (int cancel = 0; cancel < 4; ++cancel) {
            state.reset_stowed();
            quick_taps();
            if (cancel == 0) EXPECT_TRUE(!tick(false, 0, true));
            if (cancel == 1) EXPECT_TRUE(!tick(false, 1, false, false));
            if (cancel == 2) for (int i = 0; i < 10; ++i) EXPECT_TRUE(!tick(false, 0.1f));
            if (cancel == 3) state.stow_cooldown = .06f;
            for (int i = 0; i < 12; ++i) EXPECT_TRUE(!tick(false, 1));
        }
    }
}

void test_deploy_gate_diagnostics() {
    using r10::DeployGate;
    r10::GliderSettings cfg{};
    EXPECT_TRUE(!cfg.deploy_diagnostics);
    alignas(8) uint8_t records[2u * 0xe4u]{};
    const auto begin = reinterpret_cast<uintptr_t>(records);
    const auto end = begin + sizeof(records);
    auto& jump = records[0xe4u + 0xe2u];
    bool previous = false;
    r10::GliderState glider{};
    r10::GliderState baseline{};
    constexpr float tick = 1.0f / 60.0f;
    auto step = [&](bool grounded, float clearance, float vertical,
                    DeployGate expected_gate, bool expected_deploy) {
        const auto input = r10::read_walker_input(begin, end, 1, 0xe4u, 0.0f, previous);
        DeployGate gate{};
        const bool deploy = glider.update_on_foot_can_deploy(true, grounded, clearance, vertical, input, cfg, tick, &gate);
        const bool baseline_deploy = baseline.update_on_foot_can_deploy(true, grounded, clearance, vertical, input, cfg, tick);
        EXPECT_TRUE(gate == expected_gate && deploy == expected_deploy && deploy == baseline_deploy);
        EXPECT_TRUE(glider.on_foot_deploy_ready == baseline.on_foot_deploy_ready);
    };

    step(true, 0.0f, 0.0f, DeployGate::Ineligible, false);
    jump = 1u;
    step(false, 0.5f, 2.0f, DeployGate::TakeoffGrace, false);
    for (int i = 0; i < 5; ++i) step(false, 0.5f, 1.0f, DeployGate::TakeoffGrace, false);
    step(false, 0.3f, 0.0f, DeployGate::Clearance, false);
    step(false, 0.5f, 0.0f, DeployGate::Ready, false);
    jump = 0u;
    glider.stow_cooldown = baseline.stow_cooldown = 2.0f * tick;
    step(false, 0.5f, 0.0f, DeployGate::Cooldown, false);
    jump = 1u;
    step(false, 0.3f, -2.0f, DeployGate::Ready, true);

    r10::DeployTrace trace{};
    using Event = r10::DeployDiagnostic;
    uint32_t emitted = 0;
    auto record = [&](Event event) {
        EXPECT_TRUE(static_cast<uint32_t>(event) == emitted);
        ++emitted;
    };
    for (int frame = 0; frame < 400; ++frame) {
        trace.record(Event::WorldTick);
        trace.record(Event::NotControllingWalker);
        trace.render(false, record);
    }
    EXPECT_TRUE(emitted == 0u);
    for (int tick = 0; tick < 3; ++tick) {
        for (uint8_t i = 0; i <= static_cast<uint8_t>(Event::JumpAccepted); ++i) {
            trace.record(static_cast<Event>(i));
            trace.record(static_cast<Event>(i));
        }
        trace.render(true, record);
    }
    EXPECT_TRUE(emitted == static_cast<uint32_t>(Event::JumpAccepted) + 1u);
    trace.render(false, record);
    emitted = 0;
    trace.record(Event::WorldTick);
    trace.render(true, record);
    EXPECT_TRUE(emitted == 1u);
}

void test_on_foot_deploy_prompt_follows_gate() {
    r10_hud::ImGuiApi ui{};
    ui.get_io = &mock_hud_io;
    ui.get_main_viewport = &mock_hud_viewport;
    ui.get_fg_drawlist = &mock_hud_drawlist;
    ui.add_rect = &mock_hud_rect;
    ui.add_rect_filled = &mock_hud_filled;
    ui.add_text = &mock_hud_text;
    auto& text = *static_cast<std::vector<std::string>*>(mock_hud_drawlist(nullptr));
    r10::GliderState glider{};
    r10::GliderSettings cfg{};
    r10::GliderInput input{};
    constexpr float tick = 1.0f / 60.0f;

    input.jump_pressed = true;
    EXPECT_TRUE(!glider.update_on_foot_can_deploy(true, false, 1.0f, 2.0f, input, cfg, tick));
    r10_hud::draw_glider_overlay(ui, glider, false);
    EXPECT_TRUE(text.empty());

    input.jump_pressed = false;
    for (int frame = 0; frame < 6; ++frame) {
        EXPECT_TRUE(!glider.update_on_foot_can_deploy(true, false, 1.0f, 0.0f, input, cfg, tick));
    }
    r10_hud::draw_glider_overlay(ui, glider, false);
    EXPECT_TRUE((text == std::vector<std::string>{"Jump", "Deploy Glider"}));

    text.clear();
    input.jump_pressed = true;
    EXPECT_TRUE(!glider.update_on_foot_can_deploy(true, false, 0.27f, 0.0f, input, cfg, tick));
    r10_hud::draw_glider_overlay(ui, glider, false);
    EXPECT_TRUE(text.empty());
    EXPECT_TRUE(glider.update_on_foot_can_deploy(true, false, 0.27f, -2.0f, input, cfg, tick));
    EXPECT_TRUE(glider.on_foot_deploy_ready);

    EXPECT_TRUE(!glider.update_on_foot_can_deploy(true, true, 0.0f, 0.0f, input, cfg, tick));
    r10_hud::draw_glider_overlay(ui, glider, false);
    EXPECT_TRUE(text.empty());
}

void test_math_and_basis() {
    // At yaw=0, pitch=0, bank=0: +X right = (1,0,0), +Y up = (0,1,0), -Z forward = (0,0,-1)
    const r10::Mat3 m0 = r10::basis_from_ypb(0.0f, 0.0f, 0.0f);
    EXPECT_NEAR(m0.right().x, 1.0f, 1e-4);
    EXPECT_NEAR(m0.up().y, 1.0f, 1e-4);
    EXPECT_NEAR(m0.forward().z, -1.0f, 1e-4);

    // +yaw = +pi/2 turns RIGHT (East = +X)
    const r10::Mat3 me = r10::basis_from_ypb(r10::kHalfPi, 0.0f, 0.0f);
    EXPECT_NEAR(me.forward().x, 1.0f, 1e-3);
    EXPECT_NEAR(me.forward().z, 0.0f, 1e-3);
    EXPECT_NEAR(me.right().z, 1.0f, 1e-3);

    // +pitch tilts nose UP (+Y)
    const r10::Mat3 mp = r10::basis_from_ypb(0.0f, 0.3f, 0.0f);
    EXPECT_TRUE(mp.forward().y > 0.25f);

    // +bank drops right wing (-Y) and tilts lift (+Y) toward RIGHT (+X)
    const r10::Mat3 mb = r10::basis_from_ypb(0.0f, 0.0f, 0.5f);
    EXPECT_TRUE(mb.right().y < -0.4f);
    EXPECT_TRUE(mb.up().x > 0.4f);

    // Right-handed determinant == +1
    const float det = r10::dot(r10::cross(mb.c0, mb.c1), mb.c2);
    EXPECT_NEAR(det, 1.0f, 1e-4);

    // O(1) wrap_pi handles large angles and NaN/Inf safely
    EXPECT_NEAR(r10::wrap_pi(1000.0f * r10::kTwoPi + 0.42f), 0.42f, 1e-2);
    EXPECT_NEAR(r10::wrap_pi(-1000.0f * r10::kTwoPi - 0.42f), -0.42f, 1e-2);
    EXPECT_NEAR(r10::wrap_pi(std::numeric_limits<float>::quiet_NaN()), 0.0f, 1e-6);
    EXPECT_NEAR(r10::wrap_pi(std::numeric_limits<float>::infinity()), 0.0f, 1e-6);
}

void test_deploy_and_stow_state_machine() {
    r10::GliderState g{};
    r10::GliderSettings cfg{};
    r10::GliderInput in{};
    r10::GliderAudioEvents ev{};

    in.jump_held = true;
    in.jump_pressed = true;
    EXPECT_TRUE(!g.update_on_foot_can_deploy(true, true, 0.0f, 5.0f, in, cfg, 1.0f / 60.0f));
    EXPECT_TRUE(!g.update_on_foot_can_deploy(true, false, 0.20f, 4.5f, in, cfg, 1.0f / 60.0f));

    in.jump_pressed = false;
    for (int i = 0; i < 12; ++i) {
        EXPECT_TRUE(!g.update_on_foot_can_deploy(true, false, 0.85f, 1.5f, in, cfg, 1.0f / 60.0f));
    }
    in.jump_pressed = true;
    EXPECT_TRUE(!g.update_on_foot_can_deploy(false, false, 1.2f, 0.0f, in, cfg, 1.0f / 60.0f));
    in.jump_pressed = false;
    for (int i = 0; i < 12; ++i) {
        g.update_on_foot_can_deploy(true, false, 1.0f, 0.0f, in, cfg, 1.0f / 60.0f);
    }
    in.jump_pressed = true;
    EXPECT_TRUE(g.update_on_foot_can_deploy(true, false, 1.0f, 0.0f, in, cfg, 1.0f / 60.0f));

    g.begin_deploy({0.0, 50.0, 0.0}, {0.0f, -1.0f, -4.0f}, 0.0f, ev);
    EXPECT_TRUE(g.is_active());
    EXPECT_TRUE(ev.trigger_deploy);
    EXPECT_TRUE(g.airspeed_mps >= 9.5f);

    r10::GroundProbe high_air{};
    high_air.terrain_valid = true;
    high_air.terrain_y = 0.0f;
    r10::GliderInput stow_try{};
    stow_try.jump_pressed = true;
    g.step(stow_try, high_air, cfg, 1.0f / 60.0f, ev);
    EXPECT_TRUE(g.is_active());

    r10::GliderInput neutral{};
    for (int i = 0; i < 36; ++i) g.step(neutral, high_air, cfg, 1.0f / 60.0f, ev);
    EXPECT_TRUE(g.phase == r10::GliderPhase::Flying);
    g.step(stow_try, high_air, cfg, 1.0f / 60.0f, ev);
    EXPECT_TRUE(!g.is_active());
    EXPECT_TRUE(g.just_stowed);
    EXPECT_TRUE(ev.trigger_touchdown);
}

void test_aerodynamics_polar_turn_and_soaring() {
    r10::GliderSettings cfg{};
    cfg.ridge_lift = false;
    cfg.thermals = false;
    r10::GroundProbe high_air{};
    high_air.terrain_valid = true;
    high_air.terrain_y = 0.0f;
    r10::GliderAudioEvents ev{};

    r10::GliderState g{};
    g.begin_deploy({0.0, 120.0, 0.0}, {0.0f, 0.0f, -10.0f}, 0.0f, ev);
    r10::GliderInput neutral{};
    for (int i = 0; i < 300; ++i) g.step(neutral, high_air, cfg, 1.0f / 60.0f, ev);
    const float trim_spd = g.airspeed_mps;
    const float trim_sink = -g.vertical_speed_mps;
    const float ld = trim_spd / r10::maxf(trim_sink, 0.01f);
    std::printf("  [aero] trim_spd=%.2f m/s, sink=%.2f m/s, L/D=%.2f\n", trim_spd, trim_sink, ld);
    EXPECT_TRUE(trim_spd > 10.5f && trim_spd < 14.5f);
    EXPECT_TRUE(trim_sink > 0.55f && trim_sink < 1.85f);
    EXPECT_TRUE(ld > 7.5f && ld < 18.0f);

    r10::GliderInput dive{};
    dive.pitch_axis = 1.0f;
    for (int i = 0; i < 240; ++i) g.step(dive, high_air, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] dive_spd=%.2f m/s, pitch=%.1f deg\n", g.airspeed_mps, g.pitch * r10::kRad2Deg);
    EXPECT_TRUE(g.airspeed_mps > trim_spd + 5.5f);
    EXPECT_TRUE(g.pitch < -0.10f);

    r10::GliderState gt{};
    gt.begin_deploy({0.0, 120.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
    r10::GliderInput right_turn{};
    right_turn.roll_axis = 1.0f;
    for (int i = 0; i < 120; ++i) gt.step(right_turn, high_air, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] right turn: bank=%.1f deg, yaw=%.1f deg\n", gt.bank * r10::kRad2Deg, gt.yaw * r10::kRad2Deg);
    EXPECT_TRUE(gt.bank > 0.50f);
    EXPECT_TRUE(gt.yaw > 0.50f);

    cfg.ridge_lift = true;
    cfg.wind_speed_mps = 6.5f;
    r10::GroundProbe ridge_probe{};
    ridge_probe.terrain_valid = true;
    ridge_probe.terrain_y = 95.0f;
    ridge_probe.terrain_normal = r10::normalize_or({-0.45f, 0.77f, -0.45f}, {0.0f, 1.0f, 0.0f});
    r10::GliderState gr{};
    gr.begin_deploy({0.0, 118.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
    for (int i = 0; i < 180; ++i) gr.step(neutral, ridge_probe, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] ridge lift=%.2f m/s, vertical_speed=%.2f m/s\n", gr.ridge_lift_mps, gr.vertical_speed_mps);
    EXPECT_TRUE(gr.ridge_lift_mps > 1.5f);
    EXPECT_TRUE(gr.vertical_speed_mps > 0.2f);

    r10::GliderState gl{};
    gl.begin_deploy({0.0, 4.0, 0.0}, {0.0f, -1.0f, -11.0f}, 0.0f, ev);
    r10::GroundProbe flat_ground{};
    flat_ground.terrain_valid = true;
    flat_ground.terrain_y = 0.0f;
    r10::GliderInput flare{};
    flare.pitch_axis = -1.0f;
    bool landed = false;
    for (int i = 0; i < 360; ++i) {
        gl.step(flare, flat_ground, cfg, 1.0f / 60.0f, ev);
        if (gl.just_stowed) { landed = true; break; }
    }
    EXPECT_TRUE(landed);
    EXPECT_TRUE(gl.landed_soft);
    EXPECT_TRUE(r10::length(gl.stow_exit_vel) <= 8.5f);
}

void test_pose_and_ergonomic_hand_reach() {
    float min_reach = 99.0f;
    float max_reach = 0.0f;
    for (int pi = -1; pi <= 1; ++pi) {
        for (int ri = -1; ri <= 1; ++ri) {
            const float wp = static_cast<float>(pi);
            const float wr = static_cast<float>(ri);
            const r10::HarnessPose hp = r10::compute_harness_pose(wp, wr, 1.0f);
            const r10::PilotReachMetrics rm = r10::compute_pilot_reach_metrics(hp);
            min_reach = r10::minf(min_reach, r10::minf(rm.left_shoulder_to_grip_m, rm.right_shoulder_to_grip_m));
            max_reach = r10::maxf(max_reach, r10::maxf(rm.left_shoulder_to_grip_m, rm.right_shoulder_to_grip_m));

            // Verify both boots stay strictly inside the swinging harness pod across all 9 extremes!
            r10::GliderState gs{};
            gs.phase = r10::GliderPhase::Flying;
            gs.deploy_t = 1.0f;
            gs.weight_pitch = wp;
            gs.weight_roll = wr;
            r10::DtSeatPoseOut sp{};
            r10::build_glider_seat_pose(gs, sp);
            const r10::Vec3 lf_s{sp.left_foot.target_pos[0], sp.left_foot.target_pos[1], sp.left_foot.target_pos[2]};
            const r10::Vec3 lf_g = hp.seat_origin_glider + hp.seat_in_glider.mul(lf_s);
            const r10::Vec3 lf_unswung = hp.hang_pivot_glider + hp.harness_in_glider.mul_transpose(lf_g - hp.hang_pivot_glider);
            EXPECT_TRUE(lf_unswung.y >= -1.60f && lf_unswung.y <= -1.24f);
            EXPECT_TRUE(lf_unswung.z >= 0.05f && lf_unswung.z <= 1.25f);

            if (pi == 0 && ri == 0) {
                std::printf("  [pose] trim shoulders L=(%.3f,%.3f,%.3f) head=(%.3f,%.3f,%.3f) hips=(%.3f,%.3f,%.3f) reach=%.3fm\n",
                    rm.left_shoulder_glider.x, rm.left_shoulder_glider.y, rm.left_shoulder_glider.z,
                    rm.head_glider.x, rm.head_glider.y, rm.head_glider.z,
                    rm.hips_glider.x, rm.hips_glider.y, rm.hips_glider.z,
                    rm.left_shoulder_to_grip_m);
                EXPECT_NEAR(rm.left_shoulder_to_grip_m, rm.right_shoulder_to_grip_m, 1e-4);
                EXPECT_TRUE(rm.head_glider.y < -0.6f && rm.head_glider.y > -1.60f);
            }
        }
    }
    std::printf("  [pose] shoulder-to-bar-grip reach envelope across all weight-shift extremes: [%.3f m .. %.3f m]\n",
                min_reach, max_reach);
    EXPECT_TRUE(min_reach >= 0.30f && max_reach <= 0.466f);

    r10::GliderState g{};
    r10::GliderAudioEvents ev{};
    g.begin_deploy({10.0, 50.0, -20.0}, {0.0f, 0.0f, -12.0f}, 0.25f, ev);
    g.deploy_t = 1.0f;
    r10::DtSeatPoseOut out{};
    r10::build_glider_seat_pose(g, out);
    EXPECT_TRUE(std::strcmp(out.seat_clip, "Ride_Stand") == 0);
    EXPECT_TRUE(out.left_hand.bar_grip_direct_mode == 1u);
    EXPECT_TRUE(out.right_hand.bar_grip_direct_mode == 1u);
    EXPECT_TRUE(out.left_hand.enable_bar_wrap == 1u);
    EXPECT_TRUE(out.right_hand.enable_bar_wrap == 1u);
    EXPECT_TRUE(out.left_foot.grip_style_flag == 1u);
    EXPECT_TRUE(out.right_foot.grip_style_flag == 1u);
    EXPECT_NEAR(out.left_hand.bar_radius_a, r10_mesh::kControlBarRadiusM, 1e-5);
    EXPECT_NEAR(out.left_hand.ik_weight, 1.0f, 1e-4);
    EXPECT_NEAR(out.right_hand.ik_weight, 1.0f, 1e-4);
    EXPECT_NEAR(out.left_foot.ik_weight, 1.0f, 1e-4);
    EXPECT_NEAR(out.right_foot.ik_weight, 1.0f, 1e-4);

    const r10::Vec3 r0{out.r0[0], out.r0[1], out.r0[2]};
    const r10::Vec3 r1{out.r1[0], out.r1[1], out.r1[2]};
    const r10::Vec3 fwd{out.fwd[0], out.fwd[1], out.fwd[2]};
    EXPECT_NEAR(r10::length(r0), 1.0f, 1e-4);
    EXPECT_NEAR(r10::length(r1), 1.0f, 1e-4);
    EXPECT_NEAR(r10::length(fwd), 1.0f, 1e-4);
    EXPECT_NEAR(r10::dot(r10::cross(r0, r1), fwd), 1.0f, 1e-4);
}

void test_canonical_camera_conventions() {
    const r10::Vec3 fn = r10::GliderCameraState::camera_forward(0.0f, 0.0f);
    EXPECT_NEAR(fn.x, 0.0f, 1e-4);
    EXPECT_NEAR(fn.y, 0.0f, 1e-4);
    EXPECT_NEAR(fn.z, -1.0f, 1e-4);

    const r10::Vec3 fe = r10::GliderCameraState::camera_forward(r10::kHalfPi, 0.0f);
    EXPECT_NEAR(fe.x, 1.0f, 1e-3);
    EXPECT_NEAR(fe.z, 0.0f, 1e-3);

    const r10::Vec3 fu = r10::GliderCameraState::camera_forward(0.0f, 0.5f);
    EXPECT_TRUE(fu.y > 0.45f);

    r10::GliderState g{};
    r10::GliderAudioEvents ev{};
    g.begin_deploy({0.0, 50.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
    g.deploy_t = 1.0f;
    g.agl_m = 45.0f;

    // Verify high-altitude camera terrain query fast path (skips terrain_fn when agl > 16 m)
    int terrain_calls = 0;
    auto count_terrain = +[](double, double, float, void* user) -> float {
        ++(*static_cast<int*>(user));
        return 0.0f;
    };

    r10::GliderCameraState cam_st{};
    r10::DtCamera cam{};
    cam_st.reset(false, 0.0f);
    cam_st.update(g, cam, 0.0f, count_terrain, &terrain_calls);
    EXPECT_TRUE(terrain_calls == 0);

    const float yaw0 = cam.yaw;
    const float pitch0 = cam.pitch;
    cam_st.apply_look(+0.20f, -0.15f, 0.0f, false);
    cam_st.initialized = false;
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    EXPECT_TRUE(cam.yaw > yaw0 + 0.15f);
    EXPECT_TRUE(cam.pitch > pitch0 + 0.10f);

    cam_st.reset(true, 0.0f);
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    const float fp_yaw0 = cam.yaw;
    const float fp_pitch0 = cam.pitch;
    cam_st.apply_look(+0.20f, -0.15f, 0.0f, false);
    cam_st.initialized = false;
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    EXPECT_TRUE(cam.yaw > fp_yaw0 + 0.15f);
    EXPECT_TRUE(cam.pitch > fp_pitch0 + 0.10f);
}

void test_real_assets_qh4m_v4_png_and_wav() {
    std::ifstream mf("assets/ridge10_glider.qh4m", std::ios::binary | std::ios::ate);
    EXPECT_TRUE(mf.is_open());
    if (mf.is_open()) {
        const size_t sz = static_cast<size_t>(mf.tellg());
        mf.seekg(0);
        auto* buf = static_cast<uint8_t*>(host_alloc(sz));
        mf.read(reinterpret_cast<char*>(buf), static_cast<std::streamsize>(sz));

        const auto t0 = std::chrono::steady_clock::now();
        r10_gpu::CpuMeshBundle bundle{};
        EXPECT_TRUE(bundle.parse_and_decode(buf, sz, &host_alloc, &host_free));
        const auto t1 = std::chrono::steady_clock::now();
        const double decode_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        EXPECT_TRUE(bundle.part_count == r10_mesh::PART_COUNT);
        EXPECT_TRUE(bundle.lod_count == 3u);
        EXPECT_TRUE(bundle.indices_16bit);
        EXPECT_TRUE(bundle.vertex_count > 15000u && bundle.vertex_count < 25000u);
        EXPECT_TRUE(bundle.index_count > 60000u && bundle.index_count < 90000u);
        EXPECT_TRUE(bundle.texture_count == r10_mesh::TEX_COUNT);

        // Verify all 3 LODs have BOTH PART_WING_FRAME and true swinging PART_HARNESS chunks, decreasing tris
        uint32_t wing_tris[3]{}, harness_tris[3]{};
        uint32_t shadow_tris = 0u;
        for (uint32_t ci = 0u; ci < bundle.chunk_count; ++ci) {
            const auto& ch = bundle.chunks[ci];
            if (ch.bucket == r10_mesh::BUCKET_SHADOW) {
                shadow_tris += ch.index_count / 3u;
                EXPECT_TRUE(ch.lod_level == r10_mesh::kLodAll);
            } else if (ch.lod_level < 3u) {
                if (ch.part_id == r10_mesh::PART_WING_FRAME) wing_tris[ch.lod_level] += ch.index_count / 3u;
                if (ch.part_id == r10_mesh::PART_HARNESS)    harness_tris[ch.lod_level] += ch.index_count / 3u;
            }
        }
        for (uint32_t l = 0u; l < 3u; ++l) {
            EXPECT_TRUE(wing_tris[l] > 500u);
            EXPECT_TRUE(harness_tris[l] > 100u);
        }
        EXPECT_TRUE(wing_tris[0] + harness_tris[0] > wing_tris[1] + harness_tris[1]);
        EXPECT_TRUE(wing_tris[1] + harness_tris[1] > wing_tris[2] + harness_tris[2]);
        EXPECT_TRUE(shadow_tris == 2u);

        // Verify all 7 embedded PNG PBR textures decoded cleanly via fast 9-bit Huffman table
        for (uint32_t i = 0u; i < r10_mesh::TEX_COUNT; ++i) {
            EXPECT_TRUE(bundle.decoded_tex[i].rgba != nullptr);
            EXPECT_TRUE(bundle.decoded_tex[i].width >= 256u);
            EXPECT_TRUE(bundle.decoded_tex[i].height >= 256u);
        }
        std::printf("  [asset] QH4M v4 (%zu B, 16-bit IB, 44B verts): %u verts | LOD0=%u(w=%u,h=%u) LOD1=%u LOD2=%u tris | 7 PNGs decoded in %.2f ms\n",
                    sz, bundle.vertex_count,
                    wing_tris[0] + harness_tris[0], wing_tris[0], harness_tris[0],
                    wing_tris[1] + harness_tris[1],
                    wing_tris[2] + harness_tris[2],
                    decode_ms);

        // Verify post-upload CPU buffer release frees raw_file + decoded textures while keeping chunk metadata
        bundle.release_cpu_buffers(&host_free);
        EXPECT_TRUE(bundle.raw_file == nullptr);
        EXPECT_TRUE(bundle.vertices == nullptr);
        EXPECT_TRUE(bundle.indices_u16 == nullptr);
        EXPECT_TRUE(bundle.parsed && bundle.chunk_count > 0u);
    }

    const char* wavs[5] = {
        "assets/audio/glider_wind_loop.wav",
        "assets/audio/glider_dive_whistle_loop.wav",
        "assets/audio/glider_stall_luff_loop.wav",
        "assets/audio/glider_deploy.wav",
        "assets/audio/glider_touchdown.wav",
    };
    r10_audio::GliderAudioMixer mix{};
    std::vector<std::vector<uint8_t>> storage(5);
    r10_audio::WavClip* targets[5] = {
        &mix.wind.clip, &mix.dive.clip, &mix.luff.clip, &mix.deploy.clip, &mix.touchdown.clip
    };
    for (int i = 0; i < 5; ++i) {
        std::ifstream wf(wavs[i], std::ios::binary | std::ios::ate);
        EXPECT_TRUE(wf.is_open());
        if (wf.is_open()) {
            const size_t wsz = static_cast<size_t>(wf.tellg());
            wf.seekg(0);
            storage[i].resize(wsz);
            wf.read(reinterpret_cast<char*>(storage[i].data()), static_cast<std::streamsize>(wsz));
            EXPECT_TRUE(r10_audio::parse_pcm16_wav(storage[i].data(), wsz, *targets[i]));
        }
    }
    mix.clips_loaded = true;
    r10::GliderAudioEvents ev{};
    ev.active = true;
    ev.trigger_deploy = true;
    ev.airspeed_mps = 16.0f;
    ev.dive_factor = 0.4f;
    ev.stall_factor = 0.2f;
    mix.set_targets(ev, 0.9f, false);
    mix.render_stereo_chunk(r10_audio::GliderAudioMixer::kMixChunkFrames, 0.35f);
    float peak = 0.0f;
    for (uint32_t i = 0u; i < r10_audio::GliderAudioMixer::kMixChunkFrames * 2u; ++i) {
        EXPECT_TRUE(std::isfinite(mix.mix_buf[i]));
        peak = r10::maxf(peak, r10::absf(mix.mix_buf[i]));
    }
    EXPECT_TRUE(peak > 0.02f && peak <= 1.0f);
    std::printf("  [audio] 5 WAVs verified, stereo mix peak=%.3f\n", peak);
}

void test_fixed_tick_engine_alpha_lockstep_and_zero_chase_shudder() {
    r10::GliderState g{};
    r10::GliderSettings cfg{};
    cfg.ridge_lift = false;
    cfg.thermals = false;
    r10::GroundProbe air{};
    air.terrain_valid = true;
    air.terrain_y = 0.0f;
    r10::GliderAudioEvents ev{};
    g.begin_deploy({0.0, 120.0, 0.0}, {0.0f, 0.0f, -14.0f}, 0.0f, ev);

    r10::GliderInput bank_dive{};
    bank_dive.pitch_axis = 0.65f;
    bank_dive.roll_axis = 0.75f;

    for (int i = 0; i < 60; ++i) {
        g.snapshot_prev();
        g.step(bank_dive, air, cfg, 1.0f / 60.0f, ev);
    }

    r10::DtSeatPoseOut prev_avatar_pose{};
    r10::DtSeatPoseOut curr_avatar_pose{};
    r10::build_glider_seat_pose(g, prev_avatar_pose);
    g.snapshot_prev();
    g.step(bank_dive, air, cfg, 1.0f / 60.0f, ev);
    r10::build_glider_seat_pose(g, curr_avatar_pose);

    double accum = 0.0;
    constexpr double kFixedDt = 1.0 / 60.0;
    float max_pilot_harness_drift_m = 0.0f;

    r10::GliderCameraState chase_cam{};
    r10::DtCamera cam{};
    chase_cam.reset(false, g.yaw);

    for (int frame = 0; frame < 300; ++frame) {
        const double frame_dt = (frame % 3 == 0) ? 0.0062 : ((frame % 3 == 1) ? 0.0114 : 0.0078);
        accum += frame_dt;
        while (accum >= kFixedDt) {
            accum -= kFixedDt;
            prev_avatar_pose = curr_avatar_pose;
            g.snapshot_prev();
            g.step(bank_dive, air, cfg, static_cast<float>(kFixedDt), ev);
            r10::build_glider_seat_pose(g, curr_avatar_pose);
        }
        const float alpha = r10::clampf(static_cast<float>(accum / kFixedDt), 0.0f, 1.0f);
        const r10::GliderRenderPose rp = g.eval_render_pose(alpha);
        EXPECT_TRUE(rp.active);
        EXPECT_NEAR(r10::length(rp.basis.c0), 1.0f, 1e-4);
        EXPECT_NEAR(r10::length(rp.basis.c1), 1.0f, 1e-4);
        EXPECT_NEAR(r10::length(rp.basis.c2), 1.0f, 1e-4);
        EXPECT_NEAR(r10::dot(r10::cross(rp.basis.c0, rp.basis.c1), rp.basis.c2), 1.0f, 1e-4);

        const r10::Vec3d av_prev_pos{prev_avatar_pose.seat_pos[0], prev_avatar_pose.seat_pos[1], prev_avatar_pose.seat_pos[2]};
        const r10::Vec3d av_curr_pos{curr_avatar_pose.seat_pos[0], curr_avatar_pose.seat_pos[1], curr_avatar_pose.seat_pos[2]};
        const r10::Vec3d av_interp_pos = r10::lerp_vec3d(av_prev_pos, av_curr_pos, alpha);
        const r10::Mat3 av_prev_rot{
            {prev_avatar_pose.r0[0], prev_avatar_pose.r0[1], prev_avatar_pose.r0[2]},
            {prev_avatar_pose.r1[0], prev_avatar_pose.r1[1], prev_avatar_pose.r1[2]},
            {prev_avatar_pose.fwd[0], prev_avatar_pose.fwd[1], prev_avatar_pose.fwd[2]},
        };
        const r10::Mat3 av_curr_rot{
            {curr_avatar_pose.r0[0], curr_avatar_pose.r0[1], curr_avatar_pose.r0[2]},
            {curr_avatar_pose.r1[0], curr_avatar_pose.r1[1], curr_avatar_pose.r1[2]},
            {curr_avatar_pose.fwd[0], curr_avatar_pose.fwd[1], curr_avatar_pose.fwd[2]},
        };
        const r10::Mat3 av_interp_rot = r10::mat3_slerp(av_prev_rot, av_curr_rot, alpha);
        const r10::Vec3d pilot_hips_w = av_interp_pos + av_interp_rot.mul(r10::ride_stand_bones::kHips);

        r10::Vec3d h_pos{};
        r10::Mat3 h_rot{};
        r10::eval_interpolated_harness_world(g, alpha, h_pos, h_rot);
        const r10::Vec3 hips_in_harness = h_rot.mul_transpose(pilot_hips_w - h_pos);
        const r10::Vec3 expected_hips_local{
            r10_mesh::kHarnessPelvisLocal[0] - r10_mesh::kHangPointLocal[0],
            r10_mesh::kHarnessPelvisLocal[1] - r10_mesh::kHangPointLocal[1],
            r10_mesh::kHarnessPelvisLocal[2] - r10_mesh::kHangPointLocal[2],
        };
        const float drift = r10::length(hips_in_harness - expected_hips_local);
        if (drift > max_pilot_harness_drift_m) max_pilot_harness_drift_m = drift;

        chase_cam.update(rp, cam, static_cast<float>(frame_dt), nullptr, nullptr);
    }
    std::printf("  [sync] max pilot-to-harness drift across 300 jittered frames = %.4f mm\n", max_pilot_harness_drift_m * 1000.0f);
    EXPECT_TRUE(max_pilot_harness_drift_m < 0.002f);

    r10::GliderState gd{};
    gd.begin_deploy({0.0, 400.0, 0.0}, {0.0f, -2.0f, -22.0f}, 0.0f, ev);
    r10::GliderInput fast_straight{};
    fast_straight.pitch_axis = 1.0f;
    for (int i = 0; i < 120; ++i) {
        gd.snapshot_prev();
        gd.step(fast_straight, air, cfg, 1.0f / 60.0f, ev);
    }
    r10::GliderCameraState sc{};
    sc.reset(false, gd.yaw);
    sc.update(gd.eval_render_pose(1.0f), cam, 0.0f, nullptr, nullptr);
    float min_dist = 999.0f, max_dist = 0.0f;
    double acc2 = 0.0;
    for (int frame = 0; frame < 180; ++frame) {
        const double fdt = (frame % 2 == 0) ? 0.0045 : 0.0185;
        acc2 += fdt;
        while (acc2 >= kFixedDt) {
            acc2 -= kFixedDt;
            gd.snapshot_prev();
            gd.step(fast_straight, air, cfg, static_cast<float>(kFixedDt), ev);
        }
        const float a = r10::clampf(static_cast<float>(acc2 / kFixedDt), 0.0f, 1.0f);
        const r10::GliderRenderPose rp = gd.eval_render_pose(a);
        sc.update(rp, cam, static_cast<float>(fdt), nullptr, nullptr);
        const r10::Vec3d cam_p{cam.pos_x, cam.pos_y, cam.pos_z};
        const r10::Vec3d piv{rp.pos.x, rp.pos.y, rp.pos.z};
        const float d = r10::length(cam_p - piv);
        if (frame > 30) {
            min_dist = r10::minf(min_dist, d);
            max_dist = r10::maxf(max_dist, d);
        }
    }
    const float shudder_mm = (max_dist - min_dist) * 1000.0f;
    std::printf("  [sync] high-speed (%.1f m/s) chase camera distance spread under 54..222 Hz jitter = %.3f mm\n",
                gd.airspeed_mps, shudder_mm);
    EXPECT_TRUE(shudder_mm < 5.0f);
}

struct RecordedSend {
    int32_t target_slot;
    int32_t exclude_slot;
    bool reliable;
    std::vector<uint8_t> bytes;
};

void record_send_cb(int32_t target, int32_t excl, bool rel, const uint8_t* data, size_t len, void* user) {
    auto* vec = static_cast<std::vector<RecordedSend>*>(user);
    vec->push_back({target, excl, rel, std::vector<uint8_t>(data, data + len)});
}

void test_16p_multiplayer_protocol_and_relay() {
    // 1) All 16 players (Host=0 + peers 1..15, covering multiplayer-optimizations slots 8..15!)
    r10_mp::GliderMpSession host{};
    std::vector<RecordedSend> host_tx;
    host.reset_session();
    host.set_local_slot(0);
    host.send_fn = &record_send_cb;
    host.send_user = &host_tx;

    r10::GliderState host_glider{};
    r10::GliderAudioEvents ev{};
    host_glider.begin_deploy({100.0, 200.0, -300.0}, {3.0f, -1.0f, -13.0f}, 0.45f, ev);
    host_glider.deploy_t = 1.0f;
    host_glider.phase = r10::GliderPhase::Flying;
    host.notify_local_deploy(host_glider);
    EXPECT_TRUE(host_tx.size() == 1u);
    EXPECT_TRUE(host_tx[0].reliable && host_tx[0].target_slot == -1 && host_tx[0].exclude_slot == 0);
    EXPECT_TRUE(host_tx[0].bytes.size() == sizeof(r10_mp::R10StatePacket));
    host_tx.clear();

    // Peers 1..14 deploy and send 0xF9 to Host; Host relays each to all OTHER peers with kFlagHostRelayed
    for (int32_t s = 1; s <= 14; ++s) {
        r10::GliderState pg{};
        pg.begin_deploy({s * 15.0, 120.0 + s, -s * 10.0}, {2.0f, -0.8f, -11.5f}, 0.1f * s, ev);
        pg.deploy_t = 0.85f;
        pg.pitch = -0.15f;
        pg.bank = 0.35f;
        pg.weight_pitch = 0.4f;
        pg.weight_roll = -0.5f;
        const auto pkt = r10_mp::encode_state_packet(s, pg, 1u, 1u, r10_mp::kFlagTriggerDeploy);
        EXPECT_TRUE(host.handle_net_packet(s, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), host_glider));
        EXPECT_TRUE(host.remotes[s].glider.is_active());
        EXPECT_TRUE(host.remotes[s].pending_deploy_sfx);
        EXPECT_NEAR(host.remotes[s].glider.pos.x, pg.pos.x, 1e-6);
        EXPECT_NEAR(host.remotes[s].glider.vel.x, pg.vel.x, 0.01);
        EXPECT_NEAR(host.remotes[s].glider.vel.z, pg.vel.z, 0.01);
        EXPECT_NEAR(host.remotes[s].glider.bank, 0.35f, 0.002);
    }
    EXPECT_TRUE(host.active_remote_count == 14u);
    EXPECT_TRUE(host.total_active_gliders(host_glider) == 15u);
    // Host must have relayed all 14 deploys with exclude_slot == sender and kFlagHostRelayed set!
    EXPECT_TRUE(host_tx.size() == 14u);
    for (size_t i = 0u; i < 14u; ++i) {
        EXPECT_TRUE(host_tx[i].reliable);
        EXPECT_TRUE(host_tx[i].target_slot == -1);
        EXPECT_TRUE(host_tx[i].exclude_slot == static_cast<int32_t>(i + 1));
        r10_mp::R10StatePacket rp{};
        std::memcpy(&rp, host_tx[i].bytes.data(), sizeof(rp));
        EXPECT_TRUE((rp.flags & r10_mp::kFlagHostRelayed) != 0u);
    }

    // 2) Late-joiner joins at slot 15 (16th player!), sends 0xFA to Host -> receives all 15 snapshots!
    r10_mp::GliderMpSession late_peer{};
    std::vector<RecordedSend> late_tx;
    late_peer.reset_session();
    late_peer.set_local_slot(15);
    late_peer.send_fn = &record_send_cb;
    late_peer.send_user = &late_tx;
    late_peer.maybe_request_late_join_sync();
    EXPECT_TRUE(late_tx.size() == 1u);
    EXPECT_TRUE(late_tx[0].target_slot == 0 && late_tx[0].reliable);
    EXPECT_TRUE(late_tx[0].bytes.size() == sizeof(r10_mp::R10SyncRequestPacket));

    host_tx.clear();
    EXPECT_TRUE(host.handle_net_packet(15, late_tx[0].bytes.data(), late_tx[0].bytes.size(), host_glider));
    // Host replies with 15 unicast reliable snapshots (Host slot 0 + remotes 1..14)!
    EXPECT_TRUE(host_tx.size() == 15u);
    r10::GliderState late_glider{};
    for (const auto& msg : host_tx) {
        EXPECT_TRUE(msg.target_slot == 15 && msg.reliable);
        EXPECT_TRUE(late_peer.handle_net_packet(0, msg.bytes.data(), msg.bytes.size(), late_glider));
    }
    EXPECT_TRUE(late_peer.active_remote_count == 15u);
    // Late-join snapshots must NOT spam deploy SFX!
    for (int32_t s = 0; s <= 14; ++s) {
        EXPECT_TRUE(late_peer.remotes[s].glider.is_active());
        EXPECT_TRUE(!late_peer.remotes[s].pending_deploy_sfx);
    }

    // 3) P2P + Host-relay duplicate suppression & stale out-of-order flight rejection!
    r10::GliderState p14{};
    p14.begin_deploy({220.0, 140.0, -150.0}, {1.0f, -0.5f, -12.0f}, 0.8f, ev);
    p14.phase = r10::GliderPhase::Flying;
    const auto p14_seq5 = r10_mp::encode_state_packet(14, p14, 1u, 5u, 0u);
    auto p14_seq5_relay = p14_seq5;
    p14_seq5_relay.flags |= r10_mp::kFlagHostRelayed;
    EXPECT_TRUE(late_peer.handle_net_packet(14, reinterpret_cast<const uint8_t*>(&p14_seq5), sizeof(p14_seq5), late_glider));
    EXPECT_TRUE(late_peer.remotes[14].last_seq == 5u);
    // Duplicate Host-relayed copy at same (epoch=1, seq=5) must be silently ignored
    late_peer.remotes[14].time_since_rx = 0.25f;
    EXPECT_TRUE(late_peer.handle_net_packet(0, reinterpret_cast<const uint8_t*>(&p14_seq5_relay), sizeof(p14_seq5_relay), late_glider));
    EXPECT_NEAR(late_peer.remotes[14].time_since_rx, 0.25f, 1e-5); // Unchanged -> dropped!

    // Peer 14 stows (epoch=2, seq=1) -> late UDP packet from old flight (epoch=1, seq=99) NEVER resurrects!
    r10::GliderState p14_stowed{};
    p14_stowed.reset_stowed();
    const auto p14_stow_pkt = r10_mp::encode_state_packet(14, p14_stowed, 2u, 1u, r10_mp::kFlagTriggerTouchdown | r10_mp::kFlagLandedSoft);
    EXPECT_TRUE(late_peer.handle_net_packet(14, reinterpret_cast<const uint8_t*>(&p14_stow_pkt), sizeof(p14_stow_pkt), late_glider));
    EXPECT_TRUE(!late_peer.remotes[14].glider.is_active());
    EXPECT_TRUE(late_peer.remotes[14].pending_touchdown_sfx);

    const auto p14_stale_old_epoch = r10_mp::encode_state_packet(14, p14, 1u, 99u, 0u);
    EXPECT_TRUE(late_peer.handle_net_packet(14, reinterpret_cast<const uint8_t*>(&p14_stale_old_epoch), sizeof(p14_stale_old_epoch), late_glider));
    EXPECT_TRUE(!late_peer.remotes[14].glider.is_active());

    // 4) Strict anti-spoofing + malformed/NaN/non-R10 rejection
    auto spoof_peer = r10_mp::encode_state_packet(7, p14, 5u, 1u, 0u);
    // Sender 3 claiming to be slot 7 -> dropped!
    late_peer.remotes[7].time_since_rx = 0.5f;
    EXPECT_TRUE(late_peer.handle_net_packet(3, reinterpret_cast<const uint8_t*>(&spoof_peer), sizeof(spoof_peer), late_glider));
    EXPECT_NEAR(late_peer.remotes[7].time_since_rx, 0.5f, 1e-5);
    // Host (0) sending slot 7 WITHOUT relay/snapshot flag -> dropped!
    EXPECT_TRUE(late_peer.handle_net_packet(0, reinterpret_cast<const uint8_t*>(&spoof_peer), sizeof(spoof_peer), late_glider));
    EXPECT_NEAR(late_peer.remotes[7].time_since_rx, 0.5f, 1e-5);
    // NaN world position -> dropped!
    auto nan_pkt = r10_mp::encode_state_packet(14, p14, 3u, 1u, 0u);
    nan_pkt.pos[1] = std::numeric_limits<double>::quiet_NaN();
    EXPECT_TRUE(late_peer.handle_net_packet(14, reinterpret_cast<const uint8_t*>(&nan_pkt), sizeof(nan_pkt), late_glider));
    EXPECT_TRUE(!late_peer.remotes[14].glider.is_active());
    // Stock opcode 0x10 or VF opcode 0xF4 -> returns false so stock / VF handles it!
    const uint8_t stock_pkt[8] = {0x10u, 1, 2, 3, 4, 5, 6, 7};
    const uint8_t vf_pkt[8] = {0xF4u, 1, 2, 3, 4, 5, 6, 7};
    EXPECT_TRUE(!late_peer.handle_net_packet(0, stock_pkt, sizeof(stock_pkt), late_glider));
    EXPECT_TRUE(!late_peer.handle_net_packet(0, vf_pkt, sizeof(vf_pkt), late_glider));

    // 5) Disconnect cleanup + 3.5 s stale-peer timeout + staggered terrain probe
    late_peer.on_player_disconnected_or_reset(13);
    EXPECT_TRUE(!late_peer.remotes[13].glider.is_active());
    EXPECT_TRUE(late_peer.active_remote_count == 13u);

    int terrain_probes = 0;
    auto probe_cb = +[](double, double, float, void* user) -> float {
        ++(*static_cast<int*>(user));
        return 10.0f;
    };
    // Step 10 ticks near slot 0 -> remote slot 0 moves smoothly & gets probed
    const double x0_before = late_peer.remotes[0].glider.pos.x;
    for (int t = 0; t < 10; ++t) {
        late_peer.step_remotes_fixed_tick(1.0f / 60.0f, {100.0, 200.0, -300.0}, true, probe_cb, &terrain_probes);
    }
    EXPECT_TRUE(late_peer.remotes[0].glider.pos.x > x0_before + 0.1);
    EXPECT_TRUE(terrain_probes > 0 && terrain_probes < 10); // Staggered 15 Hz, only nearby gliders!

    // Advance 4.0 seconds with no packets -> all remaining remotes cleanly auto-stow!
    for (int t = 0; t < 240; ++t) {
        late_peer.step_remotes_fixed_tick(1.0f / 60.0f, {100.0, 200.0, -300.0}, true, nullptr, nullptr);
    }
    EXPECT_TRUE(late_peer.active_remote_count == 0u);
    EXPECT_TRUE(!late_peer.any_remote_active);
    std::printf("  [mp16] 16-player sync, Host star relay, 0xFA late-join, anti-spoof, dedup, disconnect & timeout verified\n");
}

void test_hardened_16p_avatar_lookup() {
    // Realistic libstdc++ std::deque<Walker> with 16 walkers (1 element per chunk since stride > 512)
    constexpr size_t kStride = 128u;
    constexpr size_t kFirstWalker = 4u;
    constexpr size_t kNumWalkers = 16u;

    alignas(16) uint8_t walker_chunks[kNumWalkers][kStride]{};
    void* map_nodes[kNumWalkers + 2u]{};
    for (size_t i = 0u; i < kNumWalkers; ++i) {
        map_nodes[i] = walker_chunks[i];
    }
    map_nodes[kNumWalkers] = walker_chunks[0]; // Dummy finish chunk pointer (f_cur == f_first)

    // Fake libstdc++ std::deque header (0x50 bytes)
    alignas(16) uint8_t fake_dq[0x50]{};
    *reinterpret_cast<void***>(fake_dq + 0x00u) = map_nodes;
    *reinterpret_cast<size_t*>(fake_dq + 0x08u) = kNumWalkers + 2u;
    *reinterpret_cast<uint8_t**>(fake_dq + 0x10u) = walker_chunks[0];
    *reinterpret_cast<uint8_t**>(fake_dq + 0x18u) = walker_chunks[0];
    *reinterpret_cast<uint8_t**>(fake_dq + 0x20u) = walker_chunks[0] + kStride;
    *reinterpret_cast<void***>(fake_dq + 0x28u) = &map_nodes[0];
    *reinterpret_cast<uint8_t**>(fake_dq + 0x30u) = walker_chunks[0];
    *reinterpret_cast<uint8_t**>(fake_dq + 0x38u) = walker_chunks[0];
    *reinterpret_cast<uint8_t**>(fake_dq + 0x40u) = walker_chunks[0] + kStride;
    *reinterpret_cast<void***>(fake_dq + 0x48u) = &map_nodes[kNumWalkers];

    int32_t slot_table[kFirstWalker + kNumWalkers]{};
    void* machines[kFirstWalker + kNumWalkers]{};
    alignas(16) uint8_t fake_machines[kFirstWalker + kNumWalkers][16]{};
    for (size_t i = 0u; i < kFirstWalker; ++i) {
        slot_table[i] = -1;
        machines[i] = fake_machines[i];
    }
    for (size_t i = 0u; i < kNumWalkers; ++i) {
        slot_table[kFirstWalker + i] = static_cast<int32_t>(i);
        machines[kFirstWalker + i] = fake_machines[kFirstWalker + i];
    }

    alignas(16) uint8_t fake_world[0x100]{};
    *reinterpret_cast<void**>(fake_world + 0x10u) = fake_dq;
    *reinterpret_cast<int32_t**>(fake_world + 0x20u) = slot_table;
    *reinterpret_cast<int32_t**>(fake_world + 0x28u) = slot_table + kFirstWalker + kNumWalkers;
    *reinterpret_cast<size_t*>(fake_world + 0x30u) = kFirstWalker;
    *reinterpret_cast<void***>(fake_world + 0x40u) = machines;
    *reinterpret_cast<void***>(fake_world + 0x48u) = machines + kFirstWalker + kNumWalkers;

    const r10_mp::AvatarLookupOffsets off = {0x10u, 0x20u, 0x30u, 0x40u, static_cast<uint32_t>(kStride)};
    for (int32_t s = 0; s < 16; ++s) {
        r10_mp::ResolvedAvatar res{};
        EXPECT_TRUE(r10_mp::safe_find_avatar_for_slot(fake_world, off, s, res));
        EXPECT_TRUE(res.walker == walker_chunks[s]);
        EXPECT_TRUE(res.machine == fake_machines[kFirstWalker + s]);
        EXPECT_TRUE(res.walker_idx == static_cast<size_t>(s));
        EXPECT_TRUE(res.machine_idx == kFirstWalker + static_cast<size_t>(s));
    }

    // Out-of-bounds / corrupt / null fuzz checks must fail cleanly without crashing
    r10_mp::ResolvedAvatar bad{};
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(nullptr, off, 0, bad));
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off, -1, bad));
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off, 16, bad));
    // Corrupt map_size = 999999 -> rejected
    *reinterpret_cast<size_t*>(fake_dq + 0x08u) = 999999u;
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off, 0, bad));

    // Also verify vec_size_abi {data, size, cap} layout (build 27601761+)
    *reinterpret_cast<size_t*>(fake_dq + 0x08u) = kNumWalkers + 2u;
    *reinterpret_cast<size_t*>(fake_world + 0x28u) = kFirstWalker + kNumWalkers;
    *reinterpret_cast<size_t*>(fake_world + 0x48u) = kFirstWalker + kNumWalkers;
    r10_mp::AvatarLookupOffsets off_sz = off;
    off_sz.vec_size_abi = true;
    for (int32_t s = 0; s < 16; ++s) {
        r10_mp::ResolvedAvatar res{};
        EXPECT_TRUE(r10_mp::safe_find_avatar_for_slot(fake_world, off_sz, s, res));
        EXPECT_TRUE(res.walker == walker_chunks[s]);
        EXPECT_TRUE(res.machine == fake_machines[kFirstWalker + s]);
        EXPECT_TRUE(res.walker_idx == static_cast<size_t>(s));
        EXPECT_TRUE(res.machine_idx == kFirstWalker + static_cast<size_t>(s));
    }
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off_sz, -1, bad));
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off_sz, 16, bad));
    *reinterpret_cast<size_t*>(fake_world + 0x28u) = 0u;
    EXPECT_TRUE(!r10_mp::safe_find_avatar_for_slot(fake_world, off_sz, 0, bad));
    std::printf("  [avatar16] hardened 16-player deque + slot_table + machines lookup & fuzz safety verified\n");
}

uint8_t mock_get_lod_distances(DtVehicleOptLodDistances* out) {
    if (!out) return 0u;
    out->coarse_m = 40.0f;
    out->coarse_far_m = 100.0f;
    out->coarse_shadow = 1;
    out->tier = 2u;
    return 1u;
}

void test_frustum_culling_adaptive_lod_and_3d_spatial_audio() {
    // 1) D3D12 reversed-Z infinite-far perspective matrix (camera at origin looking down -Z, 90 deg vFOV, 16:9)
    // x_clip = (1/aspect)*x, y_clip = y, z_clip = n, w_clip = -z
    const float aspect = 16.0f / 9.0f;
    const float near_p = 0.1f;
    const float vp[16] = {
        1.0f / aspect, 0.0f, 0.0f,   0.0f,
        0.0f,          1.0f, 0.0f,   0.0f,
        0.0f,          0.0f, 0.0f,  -1.0f,
        0.0f,          0.0f, near_p, 0.0f,
    };
    EXPECT_TRUE(r10_gpu::frustum_sphere_visible(vp, {0.0f, 0.0f, -30.0f}, 6.2f));   // Directly ahead
    EXPECT_TRUE(!r10_gpu::frustum_sphere_visible(vp, {0.0f, 0.0f, +25.0f}, 6.2f));  // Behind camera
    EXPECT_TRUE(!r10_gpu::frustum_sphere_visible(vp, {+80.0f, 0.0f, -20.0f}, 6.2f));// Far right
    EXPECT_TRUE(!r10_gpu::frustum_sphere_visible(vp, {0.0f, +60.0f, -20.0f}, 6.2f));// Far above
    // Grazing right frustum plane at z=-20 (frustum half-width = 20 * 16/9 = 35.55 m): center at +39 m with 6.2 m radius is visible!
    EXPECT_TRUE(r10_gpu::frustum_sphere_visible(vp, {+39.0f, 0.0f, -20.0f}, 6.2f));

    // 2) 16-player density-adaptive LOD + dt.vehicle_opt v2 integration
    EXPECT_TRUE(r10_gpu::select_glider_lod(10.0f, 1u, 3u, nullptr) == 0u);
    EXPECT_TRUE(r10_gpu::select_glider_lod(35.0f, 1u, 3u, nullptr) == 1u);
    EXPECT_TRUE(r10_gpu::select_glider_lod(80.0f, 1u, 3u, nullptr) == 2u);
    // Under 16-player density (count=16), thresholds tighten cleanly (0.55x): 15 m -> LOD1, 45 m -> LOD2!
    EXPECT_TRUE(r10_gpu::select_glider_lod(15.0f, 16u, 3u, nullptr) == 1u);
    EXPECT_TRUE(r10_gpu::select_glider_lod(45.0f, 16u, 3u, nullptr) == 2u);

    DtVehicleOptService mock_vopt{};
    mock_vopt.abi_version = DT_VEHICLE_OPT_ABI_VERSION;
    mock_vopt.struct_size = sizeof(DtVehicleOptService);
    mock_vopt.get_lod_distances = &mock_get_lod_distances;
    EXPECT_TRUE(r10_gpu::select_glider_lod(12.0f, 1u, 3u, &mock_vopt) == 0u);
    EXPECT_TRUE(r10_gpu::select_glider_lod(25.0f, 1u, 3u, &mock_vopt) == 1u);
    EXPECT_TRUE(r10_gpu::select_glider_lod(70.0f, 1u, 3u, &mock_vopt) == 2u);

    // 3) 3D spatialized remote stereo audio (equal-power pan, distance rolloff, Doppler)
    std::vector<int16_t> sine_pcm(4800);
    for (size_t i = 0; i < sine_pcm.size(); ++i) {
        sine_pcm[i] = static_cast<int16_t>(std::sin(static_cast<double>(i) * 0.12) * 18000.0);
    }
    r10_audio::GliderAudioMixer mix{};
    mix.wind.clip = {sine_pcm.data(), static_cast<uint32_t>(sine_pcm.size()), nullptr};
    mix.deploy.clip = mix.wind.clip;
    mix.touchdown.clip = mix.wind.clip;
    mix.clips_loaded = true;

    const r10::GliderAudioEvents local_off{};
    mix.set_targets(local_off, 1.0f, false);

    // Source 20 m to the RIGHT (+X) with camera facing North (yaw = 0) -> right channel >> left channel!
    r10_audio::RemoteAudioSource src_right{};
    src_right.player_slot = 5;
    src_right.pos = {20.0, 0.0, 0.0};
    src_right.vel = {-14.0f, 0.0f, 0.0f}; // Approaching camera!
    src_right.airspeed_mps = 14.0f;
    src_right.active = true;
    mix.set_remote_targets(&src_right, 1u, {0.0, 0.0, 0.0}, 0.0f, 1.0f, false);
    const float approaching_pitch = mix.remotes[0].target_pitch;
    // Render a few chunks so smoothed gains converge
    for (int c = 0; c < 4; ++c) mix.render_stereo_chunk(r10_audio::GliderAudioMixer::kMixChunkFrames, 0.0f);
    double energy_l = 0.0, energy_r = 0.0;
    for (uint32_t i = 0u; i < r10_audio::GliderAudioMixer::kMixChunkFrames; ++i) {
        energy_l += mix.mix_buf[i * 2u + 0u] * mix.mix_buf[i * 2u + 0u];
        energy_r += mix.mix_buf[i * 2u + 1u] * mix.mix_buf[i * 2u + 1u];
    }
    EXPECT_TRUE(energy_r > energy_l * 10.0 && energy_r > 0.05);

    // Same source receding (+14 m/s away along +X) -> Doppler pitch strictly lower than approaching!
    src_right.vel = {+14.0f, 0.0f, 0.0f};
    mix.set_remote_targets(&src_right, 1u, {0.0, 0.0, 0.0}, 0.0f, 1.0f, false);
    EXPECT_TRUE(approaching_pitch > mix.remotes[0].target_pitch + 0.05f);

    // Source 120 m away (> 90 m range) -> silent!
    mix.silence_remotes();
    src_right.pos = {120.0, 0.0, 0.0};
    mix.set_remote_targets(&src_right, 1u, {0.0, 0.0, 0.0}, 0.0f, 1.0f, false);
    EXPECT_TRUE(!mix.any_audible());

    std::printf("  [opt] frustum culling, 16p adaptive LOD + dt.vehicle_opt v2, and 3D spatial Doppler audio verified\n");
}

struct MockGpuPaintRecorder {
    std::vector<r10_gpu::LightPS> ps_pushes;
    uint32_t sampler_binds = 0u;
    uint32_t draw_calls = 0u;
};

static MockGpuPaintRecorder* g_mock_gpu_rec = nullptr;

static void* R10_WIN_ABI mock_begin_render(void*, const r10_gpu::ColorTarget*, uint32_t, const r10_gpu::DepthTarget*) {
    static int dummy_pass = 1;
    return &dummy_pass;
}
static void R10_WIN_ABI mock_end_render(void*) {}
static void R10_WIN_ABI mock_bind_pipeline(void*, void*) {}
static void R10_WIN_ABI mock_set_viewport(void*, const r10_gpu::Viewport*) {}
static void R10_WIN_ABI mock_set_scissor(void*, const r10_gpu::Rect*) {}
static void R10_WIN_ABI mock_bind_vertex(void*, uint32_t, const r10_gpu::BufferBinding*, uint32_t) {}
static void R10_WIN_ABI mock_bind_index(void*, const r10_gpu::BufferBinding*, uint32_t) {}
static void R10_WIN_ABI mock_push_vs(void*, uint32_t, const void*, uint32_t) {}
static void R10_WIN_ABI mock_push_ps(void*, uint32_t, const void* data, uint32_t len) {
    if (g_mock_gpu_rec && data && len == sizeof(r10_gpu::LightPS)) {
        r10_gpu::LightPS lp{};
        std::memcpy(&lp, data, sizeof(lp));
        g_mock_gpu_rec->ps_pushes.push_back(lp);
    }
}
static void R10_WIN_ABI mock_bind_samplers(void*, uint32_t, const r10_gpu::TextureSamplerBinding*, uint32_t) {
    if (g_mock_gpu_rec) ++g_mock_gpu_rec->sampler_binds;
}
static void R10_WIN_ABI mock_draw_indexed(void*, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) {
    if (g_mock_gpu_rec) ++g_mock_gpu_rec->draw_calls;
}

void test_settings_read_and_write_retry_preserve_existing_preferences() {
    constexpr char original[] = "enabled = false\nridge_lift = false\nthermals = false\n"
                                "show_hud = false\ninvert_pitch = true\ndefault_first_person = true\n"
                                "deploy_diagnostics = true\n"
                                "audio_volume_pct = 63\nmin_deploy_cm = 91\n"
                                "paint_sail_rgb = \"10,20,30\"\npaint_harness_rgb = \"40,50,60\"\n";
    std::string disk = original;
    dt_control_settings::FileState file;
    r10::GliderSettings settings;
    r10::GliderPaintState paint;
    bool readable = false;
    bool replace_available = false;
    int loads = 0;
    int releases = 0;
    int writes = 0;
    auto load = [&](const char*, size_t* size) -> void* {
        ++loads;
        if (!readable) return nullptr;
        *size = disk.size();
        return disk.data();
    };
    auto release = [&](void*) { ++releases; };
    auto read = [&] {
        return r10::read_settings_file("settings.ridge10_glider.toml", settings, paint,
                                       load, release, [](const char*) { return false; });
    };
    auto write = [&] {
        ++writes;
        char serialized[r10::kSettingsTomlCapacity];
        const size_t length = r10::write_settings_toml(settings, paint, serialized);
        if (!replace_available) return false;
        disk.assign(serialized, length);
        return true;
    };
    auto service = [&](uint64_t now) { file.service(now, read, [] {}, write); };

    service(0u);
    file.changed();
    service(999u);
    EXPECT_TRUE(loads == 1 && releases == 0 && writes == 0);
    EXPECT_TRUE(!file.ready() && disk == original);

    readable = true;
    service(1000u);
    EXPECT_TRUE(file.ready() && loads == 2 && releases == 1 && writes == 0);
    EXPECT_TRUE(!settings.enabled && !settings.ridge_lift && !settings.thermals && !settings.show_hud);
    EXPECT_TRUE(settings.invert_pitch && settings.default_first_person && settings.deploy_diagnostics);
    EXPECT_NEAR(settings.audio_volume, 0.63f, 1e-6f);
    EXPECT_NEAR(settings.min_deploy_agl_m, 0.91f, 1e-6f);
    EXPECT_TRUE(paint.slots[r10::PAINT_ZONE_WING_SAIL].is_active());
    EXPECT_TRUE(paint.slots[r10::PAINT_ZONE_HARNESS_POD].is_active());

    settings.audio_volume = 0.73f;
    file.changed();
    service(1001u);
    EXPECT_TRUE(writes == 1 && file.needs_service() && disk == original);

    replace_available = true;
    service(2000u);
    EXPECT_TRUE(writes == 1 && disk == original);
    service(2001u);
    EXPECT_TRUE(writes == 2 && loads == 2 && !file.needs_service());
    EXPECT_TRUE(disk.find("audio_volume_pct = 73\n") != std::string::npos);
    EXPECT_TRUE(disk.find("min_deploy_cm = 91\n") != std::string::npos);
    EXPECT_TRUE(disk.find("enabled = false\n") != std::string::npos);
    EXPECT_TRUE(disk.find("deploy_diagnostics = true\n") != std::string::npos);
    EXPECT_TRUE(disk.find("invert_pitch = true\n") != std::string::npos);
    EXPECT_TRUE(disk.find("paint_sail_rgb = \"10,20,30\"\n") != std::string::npos);
    EXPECT_TRUE(disk.find("paint_harness_rgb = \"40,50,60\"\n") != std::string::npos);
}

void test_settings_confirmed_missing_file_allows_defaults_without_writing() {
    dt_control_settings::FileState file;
    r10::GliderSettings settings;
    r10::GliderPaintState paint;
    bool confirmed_missing = false;
    int writes = 0;
    auto read = [&] {
        return r10::read_settings_file("settings.ridge10_glider.toml", settings, paint,
                                       [](const char*, size_t*) -> void* { return nullptr; },
                                       [](void*) { EXPECT_TRUE(false); },
                                       [&](const char*) { return confirmed_missing; });
    };
    auto write = [&] { ++writes; return true; };
    file.service(0u, read, [] {}, write);
    EXPECT_TRUE(!file.ready());

    confirmed_missing = true;
    file.service(1000u, read, [] {}, write);
    EXPECT_TRUE(file.ready() && !file.needs_service() && writes == 0);
    EXPECT_TRUE(settings.enabled && !paint.any_active());
}

void test_multizone_paint_toml_and_lightps_routing() {
    static_assert(sizeof(r10_gpu::LightPS) == 176);

    // 1) Exact 4-zone chunk mapping & unpainted hardware/shadow exclusion
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_WING_FRAME, r10_mesh::MAT_WING_SAIL) == r10::PAINT_ZONE_WING_SAIL);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_WING_FRAME, r10_mesh::MAT_NYLON) == r10::PAINT_ZONE_WING_TRIM);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_WING_FRAME, r10_mesh::MAT_ALUMINUM) == r10::PAINT_ZONE_FRAME_TUBES);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_HARNESS, r10_mesh::MAT_NYLON) == r10::PAINT_ZONE_HARNESS_POD);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_WING_FRAME, r10_mesh::MAT_CONST_PBR) == r10::kPaintZoneNone);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_HARNESS, r10_mesh::MAT_CONST_PBR) == r10::kPaintZoneNone);
    EXPECT_TRUE(r10::paint_zone_for_chunk(r10_mesh::PART_GROUND_SHADOW, r10_mesh::MAT_SHADOW) == r10::kPaintZoneNone);
    EXPECT_TRUE(r10::paint_zone_for_chunk(99u, r10_mesh::MAT_NYLON) == r10::kPaintZoneNone);

    // 2) Zero-op stock defaults, swatch apply/reset, and NaN/OOB guards
    r10::GliderPaintState ps{};
    EXPECT_TRUE(!ps.any_active());
    for (uint32_t z = 0u; z < r10::kPaintZoneCount; ++z) {
        EXPECT_TRUE(!ps.slots[z].is_active());
        EXPECT_NEAR(ps.slots[z].active, 0.0f, 1e-6);
    }

    r10_gpu::LightPS lp{};
    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_WING_FRAME, r10_mesh::MAT_WING_SAIL, nullptr) == r10::kPaintZoneNone);
    EXPECT_NEAR(lp.paint_tint[3], 0.0f, 1e-6);
    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_WING_FRAME, r10_mesh::MAT_WING_SAIL, ps.slots) == r10::kPaintZoneNone);
    EXPECT_NEAR(lp.paint_tint[3], 0.0f, 1e-6);

    // Apply distinct colors to all 4 zones (including separate wing_trim & harness_pod both on MAT_NYLON!)
    EXPECT_TRUE(ps.apply_swatch(r10::PAINT_ZONE_WING_SAIL, 6u));    // Blue
    EXPECT_TRUE(ps.apply_swatch(r10::PAINT_ZONE_WING_TRIM, 2u));    // Red
    EXPECT_TRUE(ps.apply_swatch(r10::PAINT_ZONE_FRAME_TUBES, 1u));  // Black
    EXPECT_TRUE(ps.apply_swatch(r10::PAINT_ZONE_HARNESS_POD, 5u));  // Green
    EXPECT_TRUE(ps.any_active());

    // Bounds & NaN/Inf rejections leave existing state completely intact
    EXPECT_TRUE(!ps.apply_swatch(r10::kPaintZoneCount, 0u));
    EXPECT_TRUE(!ps.apply_swatch(0u, r10::kStockSwatchCount));
    EXPECT_TRUE(!ps.set_zone_rgb(0u, std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.5f));
    EXPECT_TRUE(!ps.set_zone_rgb(0u, 0.5f, std::numeric_limits<float>::infinity(), 0.5f));
    EXPECT_TRUE(!ps.reset_zone(r10::kPaintZoneCount));
    EXPECT_NEAR(ps.slots[r10::PAINT_ZONE_WING_SAIL].b, r10::kStockSwatches[6].b, 1e-5);

    // Distinct LightPS routing for PART_WING_FRAME+MAT_NYLON vs PART_HARNESS+MAT_NYLON
    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_WING_FRAME, r10_mesh::MAT_NYLON, ps.slots) == r10::PAINT_ZONE_WING_TRIM);
    EXPECT_NEAR(lp.paint_tint[0], r10::kStockSwatches[2].r, 1e-5);
    EXPECT_NEAR(lp.paint_tint[1], r10::kStockSwatches[2].g, 1e-5);
    EXPECT_NEAR(lp.paint_tint[2], r10::kStockSwatches[2].b, 1e-5);
    EXPECT_NEAR(lp.paint_tint[3], 1.0f, 1e-5);

    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_HARNESS, r10_mesh::MAT_NYLON, ps.slots) == r10::PAINT_ZONE_HARNESS_POD);
    EXPECT_NEAR(lp.paint_tint[0], r10::kStockSwatches[5].r, 1e-5);
    EXPECT_NEAR(lp.paint_tint[1], r10::kStockSwatches[5].g, 1e-5);
    EXPECT_NEAR(lp.paint_tint[2], r10::kStockSwatches[5].b, 1e-5);
    EXPECT_NEAR(lp.paint_tint[3], 1.0f, 1e-5);

    // MAT_CONST_PBR stays strictly zero-op even when all 4 zones are painted
    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_WING_FRAME, r10_mesh::MAT_CONST_PBR, ps.slots) == r10::kPaintZoneNone);
    EXPECT_NEAR(lp.paint_tint[3], 0.0f, 1e-6);
    EXPECT_TRUE(r10_gpu::apply_paint_to_light_ps(lp, r10_mesh::PART_HARNESS, r10_mesh::MAT_CONST_PBR, ps.slots) == r10::kPaintZoneNone);
    EXPECT_NEAR(lp.paint_tint[3], 0.0f, 1e-6);

    // 3) TOML serialization & parsing round-trip (stock + custom RGB + malformed rejection)
    EXPECT_TRUE(ps.reset_zone(r10::PAINT_ZONE_FRAME_TUBES));
    EXPECT_TRUE(!ps.slots[r10::PAINT_ZONE_FRAME_TUBES].is_active());
    EXPECT_TRUE(ps.set_zone_u8(r10::PAINT_ZONE_WING_SAIL, 255u, 128u, 0u));

    char toml_buf[512]{};
    r10::append_paint_toml_lines(ps, toml_buf, sizeof(toml_buf));
    EXPECT_TRUE(std::strstr(toml_buf, "paint_sail_rgb = \"255,128,0\"\n") != nullptr);
    EXPECT_TRUE(std::strstr(toml_buf, "paint_frame_rgb = \"stock\"\n") != nullptr);
    EXPECT_TRUE(std::strstr(toml_buf, "paint_trim_rgb = \"") != nullptr);
    EXPECT_TRUE(std::strstr(toml_buf, "paint_harness_rgb = \"") != nullptr);

    r10::GliderPaintState loaded{};
    EXPECT_TRUE(r10::parse_paint_toml(toml_buf, loaded) == 4u);
    EXPECT_TRUE(loaded.slots[r10::PAINT_ZONE_WING_SAIL].is_active());
    EXPECT_TRUE(r10::color_float_to_u8(loaded.slots[r10::PAINT_ZONE_WING_SAIL].r) == 255u);
    EXPECT_TRUE(r10::color_float_to_u8(loaded.slots[r10::PAINT_ZONE_WING_SAIL].g) == 128u);
    EXPECT_TRUE(r10::color_float_to_u8(loaded.slots[r10::PAINT_ZONE_WING_SAIL].b) == 0u);
    EXPECT_TRUE(!loaded.slots[r10::PAINT_ZONE_FRAME_TUBES].is_active());
    EXPECT_NEAR(loaded.slots[r10::PAINT_ZONE_WING_TRIM].r, ps.slots[r10::PAINT_ZONE_WING_TRIM].r, 1.0f / 254.0f);
    EXPECT_NEAR(loaded.slots[r10::PAINT_ZONE_HARNESS_POD].g, ps.slots[r10::PAINT_ZONE_HARNESS_POD].g, 1.0f / 254.0f);

    // Malformed / out-of-range TOML entries must fail cleanly without corrupting prior state
    const char* bad_toml =
        "# comment line\n"
        "paint_sail_rgb = \"300,0,0\"\n"
        "paint_trim_rgb = \"-1,10,20\"\n"
        "paint_frame_rgb = \"12,34\"\n"
        "paint_harness_rgb = \"12,34,56,78\"\n";
    EXPECT_TRUE(r10::parse_paint_toml(bad_toml, loaded) == 0u);
    EXPECT_TRUE(r10::color_float_to_u8(loaded.slots[r10::PAINT_ZONE_WING_SAIL].r) == 255u);
    EXPECT_TRUE(!loaded.slots[r10::PAINT_ZONE_FRAME_TUBES].is_active());

    r10::PaintSlot tmp{};
    EXPECT_TRUE(!r10::parse_paint_slot_value("", tmp));
    EXPECT_TRUE(!r10::parse_paint_slot_value("\"256,0,0\"", tmp));
    EXPECT_TRUE(!r10::parse_paint_slot_value("\"0,0,0abc\"", tmp));
    EXPECT_TRUE(!r10::parse_paint_slot_value("\"stock2\"", tmp));
    EXPECT_TRUE(!r10::parse_paint_slot_value("\"999999,0,0\"", tmp));
    EXPECT_TRUE(r10::parse_paint_slot_value("\"STOCK\" # trailing comment", tmp));
    EXPECT_TRUE(!tmp.is_active());
    EXPECT_TRUE(r10::parse_paint_slot_value(" 10, 20, 30 # unquoted with spaces", tmp));
    EXPECT_TRUE(tmp.is_active() && r10::color_float_to_u8(tmp.r) == 10u
                && r10::color_float_to_u8(tmp.g) == 20u && r10::color_float_to_u8(tmp.b) == 30u);

    // 4) End-to-end draw_gliders_batched LightPS push verification when PART_WING_FRAME & PART_HARNESS share MAT_NYLON
    {
        r10_gpu::CpuMeshBundle mesh{};
        mesh.parsed = true;
        mesh.part_count = r10_mesh::PART_COUNT;
        mesh.lod_count = 1u;
        mesh.indices_16bit = true;
        mesh.chunk_count = 3u;
        // Deliberately place PART_WING_FRAME MAT_NYLON directly adjacent to PART_HARNESS MAT_NYLON!
        mesh.chunks[0] = {r10_mesh::PART_WING_FRAME, r10_mesh::BUCKET_OPAQUE, 0u, 3u, r10_mesh::MAT_NYLON, 0u};
        mesh.chunks[1] = {r10_mesh::PART_HARNESS,    r10_mesh::BUCKET_OPAQUE, 3u, 3u, r10_mesh::MAT_NYLON, 0u};
        mesh.chunks[2] = {r10_mesh::PART_HARNESS,    r10_mesh::BUCKET_OPAQUE, 6u, 3u, r10_mesh::MAT_CONST_PBR, 0u};

        static r10_gpu::GliderRenderer r{};
        r = {};
        r.gpu.begin_render = &mock_begin_render;
        r.gpu.end_render = &mock_end_render;
        r.gpu.bind_pipeline = &mock_bind_pipeline;
        r.gpu.set_viewport = &mock_set_viewport;
        r.gpu.set_scissor = &mock_set_scissor;
        r.gpu.bind_vertex = &mock_bind_vertex;
        r.gpu.bind_index = &mock_bind_index;
        r.gpu.push_vs_uniform = &mock_push_vs;
        r.gpu.push_ps_uniform = &mock_push_ps;
        r.gpu.bind_frag_samplers = &mock_bind_samplers;
        r.gpu.draw_indexed = &mock_draw_indexed;

        int dummy_dev = 1, dummy_cmd = 2, dummy_pipe = 3, dummy_buf = 4, dummy_tex = 5, dummy_smp = 6;
        r.device = &dummy_dev;
        r.depth_format = r10_gpu::kTexD32F;
        r.pipe_opaque = &dummy_pipe;
        r.pipe_shadow = &dummy_pipe;
        r.vb = &dummy_buf;
        r.ib = &dummy_buf;
        r.sampler_repeat = &dummy_smp;
        r.fallback_white_tex = &dummy_tex;
        r.gpu_uploaded = true;

        alignas(16) uint8_t fake_owner[0x40]{};
        *reinterpret_cast<void**>(fake_owner + 0x00u) = &dummy_dev;
        *reinterpret_cast<uint32_t*>(fake_owner + 0x30u) = r10_gpu::kFormatDxil;

        alignas(16) uint8_t fake_renderer[0xC00]{};
        *reinterpret_cast<uint32_t*>(fake_renderer + 0x140u) = 1920u;
        *reinterpret_cast<uint32_t*>(fake_renderer + 0x144u) = 1080u;
        *reinterpret_cast<void**>(fake_renderer + 0xB28u) = fake_owner;
        *reinterpret_cast<void**>(fake_renderer + 0xB30u) = &dummy_tex;
        *reinterpret_cast<void**>(fake_renderer + 0xB38u) = &dummy_tex;
        *reinterpret_cast<void**>(fake_renderer + 0xB40u) = &dummy_tex;
        *reinterpret_cast<uint32_t*>(fake_renderer + 0xBB0u) = r10_gpu::kTexD32F;

        alignas(16) uint8_t fake_view[0x600]{};
        // Identity view_proj + view_mat so frustum test passes
        float* vp = reinterpret_cast<float*>(fake_view + 0x000u);
        float* vm = reinterpret_cast<float*>(fake_view + 0x0C0u);
        vp[0] = vp[5] = vp[10] = vp[15] = 1.0f;
        vm[0] = vm[5] = vm[10] = vm[15] = 1.0f;

        r10::GliderState g0{}, g1{};
        r10::GliderAudioEvents ev{};
        g0.begin_deploy({0.0, 20.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
        g0.deploy_t = 1.0f;
        g1.begin_deploy({0.0, 20.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
        g1.deploy_t = 1.0f;

        // Glider 0: painted wing_trim (Red) + harness_pod (Green); Glider 1: stock (nullptr)
        const r10_gpu::GliderDrawItem items[2] = {
            {&g0, 0u, 0.0f, false, true, ps.slots},
            {&g1, 1u, 0.0f, false, true, nullptr},
        };

        MockGpuPaintRecorder rec{};
        g_mock_gpu_rec = &rec;
        r.draw_gliders_batched(fake_renderer, &dummy_cmd, fake_view, items, 2u, 1.0f, mesh, nullptr);
        g_mock_gpu_rec = nullptr;

        EXPECT_TRUE(rec.draw_calls == 6u);
        // Glider 0: chunk0 (MAT_NYLON, zone1 Red) + chunk1 (MAT_NYLON, zone3 Green -> repushed!) + chunk2 (MAT_CONST_PBR, unpainted)
        // Glider 1: chunk0 (MAT_NYLON, stock w=0 -> repushed!) + chunk1 (MAT_NYLON, stock w=0 -> reused!) + chunk2 (MAT_CONST_PBR, w=0 -> mat changed)
        EXPECT_TRUE(rec.ps_pushes.size() == 5u);
        EXPECT_TRUE(rec.sampler_binds == 4u); // MAT_NYLON once for g0's 2 chunks, MAT_CONST_PBR, MAT_NYLON once for g1's 2 chunks, MAT_CONST_PBR
        if (rec.ps_pushes.size() == 5u) {
            // Push 0: Glider 0 Wing Trim (Red)
            EXPECT_NEAR(rec.ps_pushes[0].paint_tint[0], r10::kStockSwatches[2].r, 1e-5);
            EXPECT_NEAR(rec.ps_pushes[0].paint_tint[3], 1.0f, 1e-5);
            // Push 1: Glider 0 Harness Pod (Green) on SAME MAT_NYLON!
            EXPECT_NEAR(rec.ps_pushes[1].paint_tint[1], r10::kStockSwatches[5].g, 1e-5);
            EXPECT_NEAR(rec.ps_pushes[1].paint_tint[3], 1.0f, 1e-5);
            // Push 2: Glider 0 MAT_CONST_PBR (unpainted)
            EXPECT_NEAR(rec.ps_pushes[2].paint_tint[3], 0.0f, 1e-6);
            // Push 3: Glider 1 MAT_NYLON (stock livery, active=0)
            EXPECT_NEAR(rec.ps_pushes[3].paint_tint[3], 0.0f, 1e-6);
            // Push 4: Glider 1 MAT_CONST_PBR (stock livery, active=0)
            EXPECT_NEAR(rec.ps_pushes[4].paint_tint[3], 0.0f, 1e-6);
        }
    }

    ps.reset_all();
    EXPECT_TRUE(!ps.any_active());
    std::printf("  [paint] 4-zone mapping, 9 swatches, TOML round-trip/fuzz, and batched LightPS routing verified\n");
}

void test_net_packet_vec_size_abi() {
    uint8_t pkt[4] = {0xF9u, 0x01u, 0x02u, 0x03u};
    const uint8_t* out_data = nullptr;
    size_t out_len = 0u;

    // 27601761+ {data, size, cap}: size (4) is numerically smaller than heap pointer `pkt`.
    EXPECT_TRUE(r10_mp::resolve_net_packet_bytes(
        pkt, reinterpret_cast<const void*>(static_cast<uintptr_t>(sizeof(pkt))),
        true, 1024u * 1024u, out_data, out_len));
    EXPECT_TRUE(out_data == pkt && out_len == sizeof(pkt));

    // Zero, null begin, and oversized (> 1 MiB) must be rejected cleanly.
    EXPECT_TRUE(!r10_mp::resolve_net_packet_bytes(
        pkt, reinterpret_cast<const void*>(static_cast<uintptr_t>(0u)),
        true, 1024u * 1024u, out_data, out_len));
    EXPECT_TRUE(!r10_mp::resolve_net_packet_bytes(
        nullptr, reinterpret_cast<const void*>(static_cast<uintptr_t>(sizeof(pkt))),
        true, 1024u * 1024u, out_data, out_len));
    EXPECT_TRUE(!r10_mp::resolve_net_packet_bytes(
        pkt, reinterpret_cast<const void*>(static_cast<uintptr_t>(1024u * 1024u + 1u)),
        true, 1024u * 1024u, out_data, out_len));

    // Legacy {begin, end, cap} ABI continues to subtract pointers.
    EXPECT_TRUE(r10_mp::resolve_net_packet_bytes(
        pkt, pkt + sizeof(pkt), false, 1024u * 1024u, out_data, out_len));
    EXPECT_TRUE(out_data == pkt && out_len == sizeof(pkt));
    EXPECT_TRUE(!r10_mp::resolve_net_packet_bytes(
        pkt, pkt, false, 1024u * 1024u, out_data, out_len));
    std::printf("  [net] vec_size_abi and legacy packet length decoding verified\n");
}

} // namespace

int main() {
    std::printf("Running RIDGE 10 Hang Glider unit tests...\n");
    test_math_and_basis();
    test_deploy_and_stow_state_machine();
    test_native_walker_input_layouts();
    test_early_second_jump();
    test_deploy_gate_diagnostics();
    test_on_foot_deploy_prompt_follows_gate();
    test_aerodynamics_polar_turn_and_soaring();
    test_pose_and_ergonomic_hand_reach();
    test_canonical_camera_conventions();
    test_fixed_tick_engine_alpha_lockstep_and_zero_chase_shudder();
    test_real_assets_qh4m_v4_png_and_wav();
    test_16p_multiplayer_protocol_and_relay();
    test_hardened_16p_avatar_lookup();
    test_frustum_culling_adaptive_lod_and_3d_spatial_audio();
    test_settings_read_and_write_retry_preserve_existing_preferences();
    test_settings_confirmed_missing_file_allows_defaults_without_writing();
    test_multizone_paint_toml_and_lightps_routing();
    test_net_packet_vec_size_abi();
    if (g_failures == 0) {
        std::printf("ALL RIDGE 10 TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "FAILED with %d errors\n", g_failures);
    return 1;
}
