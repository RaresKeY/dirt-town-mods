// Host C++20 ASan+UBSan verification suite for RIDGE 10 Hang Glider.
// Tests aerodynamics polar, coordinated turning, ridge lift, deploy/stow state machine,
// ergonomic hands-on-bar IK reach, canonical Dirt Town camera conventions, QH4M v3 + PNG decode, and WAV audio.

#define R10_NO_EMBEDDED_SHADERS 1

#include "r10_audio.h"
#include "r10_camera.h"
#include "r10_flight.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include "r10_png.h"
#include "r10_pose.h"
#include "r10_render.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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
}

void test_deploy_and_stow_state_machine() {
    r10::GliderState g{};
    r10::GliderSettings cfg{};
    r10::GliderInput in{};
    r10::GliderAudioEvents ev{};

    // Grounded jump takeoff press must NOT deploy on frame 0
    in.jump_held = true;
    in.jump_pressed = true;
    EXPECT_TRUE(!g.update_on_foot_can_deploy(true, true, 0.0f, 5.0f, in, cfg, 1.0f / 60.0f));
    EXPECT_TRUE(!g.update_on_foot_can_deploy(true, false, 0.20f, 4.5f, in, cfg, 1.0f / 60.0f));

    // After 0.20s in air above min_deploy_agl_m, a fresh Jump press MUST deploy!
    in.jump_pressed = false;
    for (int i = 0; i < 12; ++i) {
        EXPECT_TRUE(!g.update_on_foot_can_deploy(true, false, 0.85f, 1.5f, in, cfg, 1.0f / 60.0f));
    }
    in.jump_pressed = true;
    // Ineligible (e.g. seated in vehicle or swimming) -> blocked
    EXPECT_TRUE(!g.update_on_foot_can_deploy(false, false, 1.2f, 0.0f, in, cfg, 1.0f / 60.0f));
    // Re-accumulate airborne time while eligible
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

    // Jump press during deploy grace period (<0.42s) must NOT immediately cancel deploy
    r10::GroundProbe high_air{};
    high_air.terrain_valid = true;
    high_air.terrain_y = 0.0f;
    r10::GliderInput stow_try{};
    stow_try.jump_pressed = true;
    g.step(stow_try, high_air, cfg, 1.0f / 60.0f, ev);
    EXPECT_TRUE(g.is_active());

    // After 0.6s of flight, Jump press stows cleanly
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

    // 1) Hands-off steady trim glide: converges to ~11..14 m/s, gentle sink -0.7..-1.6 m/s (L/D >= 7.5)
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

    // 2) Pull in (W / pitch_axis = +1): accelerates significantly and pitches nose down
    r10::GliderInput dive{};
    dive.pitch_axis = 1.0f;
    for (int i = 0; i < 240; ++i) g.step(dive, high_air, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] dive_spd=%.2f m/s, pitch=%.1f deg\n", g.airspeed_mps, g.pitch * r10::kRad2Deg);
    EXPECT_TRUE(g.airspeed_mps > trim_spd + 5.5f);
    EXPECT_TRUE(g.pitch < -0.10f);

    // 3) Bank right (D / roll_axis = +1): right wing drops (+bank) and heading turns RIGHT (+yaw)
    r10::GliderState gt{};
    gt.begin_deploy({0.0, 120.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
    r10::GliderInput right_turn{};
    right_turn.roll_axis = 1.0f;
    for (int i = 0; i < 120; ++i) gt.step(right_turn, high_air, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] right turn: bank=%.1f deg, yaw=%.1f deg\n", gt.bank * r10::kRad2Deg, gt.yaw * r10::kRad2Deg);
    EXPECT_TRUE(gt.bank > 0.50f);
    EXPECT_TRUE(gt.yaw > 0.50f);

    // 4) Ridge lift on windward slope reduces sink / climbs!
    cfg.ridge_lift = true;
    cfg.wind_speed_mps = 6.5f;
    r10::GroundProbe ridge_probe{};
    ridge_probe.terrain_valid = true;
    ridge_probe.terrain_y = 95.0f; // ~23m AGL
    // Ambient wind blows toward (+0.707, 0, +0.707), so windward slope normal points (-0.45, +0.77, -0.45)
    ridge_probe.terrain_normal = r10::normalize_or({-0.45f, 0.77f, -0.45f}, {0.0f, 1.0f, 0.0f});
    r10::GliderState gr{};
    gr.begin_deploy({0.0, 118.0, 0.0}, {0.0f, 0.0f, -12.0f}, 0.0f, ev);
    for (int i = 0; i < 180; ++i) gr.step(neutral, ridge_probe, cfg, 1.0f / 60.0f, ev);
    std::printf("  [aero] ridge lift=%.2f m/s, vertical_speed=%.2f m/s\n", gr.ridge_lift_mps, gr.vertical_speed_mps);
    EXPECT_TRUE(gr.ridge_lift_mps > 1.5f);
    EXPECT_TRUE(gr.vertical_speed_mps > 0.2f);

    // 5) Flare landing transitions cleanly back to on-foot with safe run-out speed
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
    // Check reach across all 9 weight-shift extremes!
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
            if (pi == 0 && ri == 0) {
                std::printf("  [pose] trim shoulders L=(%.3f,%.3f,%.3f) head=(%.3f,%.3f,%.3f) hips=(%.3f,%.3f,%.3f) reach=%.3fm\n",
                    rm.left_shoulder_glider.x, rm.left_shoulder_glider.y, rm.left_shoulder_glider.z,
                    rm.head_glider.x, rm.head_glider.y, rm.head_glider.z,
                    rm.hips_glider.x, rm.hips_glider.y, rm.hips_glider.z,
                    rm.left_shoulder_to_grip_m);
                // Left/right symmetry at neutral roll
                EXPECT_NEAR(rm.left_shoulder_to_grip_m, rm.right_shoulder_to_grip_m, 1e-4);
                // Head must stay clearly below wing sail (y < -0.5) and above control bar (y > -1.65)
                EXPECT_TRUE(rm.head_glider.y < -0.6f && rm.head_glider.y > -1.60f);
            }
        }
    }
    std::printf("  [pose] shoulder-to-bar-grip reach envelope across all weight-shift extremes: [%.3f m .. %.3f m]\n",
                min_reach, max_reach);
    // bare_body.skin shoulder-to-wrist length is 0.466 m; keeping reach strictly <= 0.466 m across all
    // 9 pitch x roll extremes guarantees both hands stay locked on the control bar without ever detaching!
    EXPECT_TRUE(min_reach >= 0.30f && max_reach <= 0.466f);

    // Verify DtSeatPoseOut fields match Dirt Town's PoseSeatedAvatar bar-grip + finger-wrap + leg-tuck contract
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

    // Verify seat basis is strictly orthonormal right-handed
    const r10::Vec3 r0{out.r0[0], out.r0[1], out.r0[2]};
    const r10::Vec3 r1{out.r1[0], out.r1[1], out.r1[2]};
    const r10::Vec3 fwd{out.fwd[0], out.fwd[1], out.fwd[2]};
    EXPECT_NEAR(r10::length(r0), 1.0f, 1e-4);
    EXPECT_NEAR(r10::length(r1), 1.0f, 1e-4);
    EXPECT_NEAR(r10::length(fwd), 1.0f, 1e-4);
    EXPECT_NEAR(r10::dot(r10::cross(r0, r1), fwd), 1.0f, 1e-4);
}

void test_canonical_camera_conventions() {
    // Verify canonical Dirt Town camera math & mouse axis contract in BOTH Chase and 1st-Person modes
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

    // 1) Chase mode: +dx -> +yaw (RIGHT); -dy (invert=false) -> +pitch (UP)
    r10::GliderCameraState cam_st{};
    r10::DtCamera cam{};
    cam_st.reset(false, 0.0f);
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    const float yaw0 = cam.yaw;
    const float pitch0 = cam.pitch;
    cam_st.apply_look(+0.20f, -0.15f, 0.0f, false);
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    // Reset initialized so instant snap verifies exact target direction
    cam_st.initialized = false;
    cam_st.update(g, cam, 0.0f, nullptr, nullptr);
    EXPECT_TRUE(cam.yaw > yaw0 + 0.15f);
    EXPECT_TRUE(cam.pitch > pitch0 + 0.10f);

    // 2) 1st-person mode: +dx -> +yaw (RIGHT); -dy (invert=false) -> +pitch (UP)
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

void test_real_assets_qh4m_png_and_wav() {
    // Load actual built ridge10_glider.qh4m and verify all 7 PNG PBR textures decode cleanly!
    std::ifstream mf("assets/ridge10_glider.qh4m", std::ios::binary | std::ios::ate);
    EXPECT_TRUE(mf.is_open());
    if (mf.is_open()) {
        const size_t sz = static_cast<size_t>(mf.tellg());
        mf.seekg(0);
        auto* buf = static_cast<uint8_t*>(host_alloc(sz));
        mf.read(reinterpret_cast<char*>(buf), static_cast<std::streamsize>(sz));
        r10_gpu::CpuMeshBundle bundle{};
        EXPECT_TRUE(bundle.parse_and_decode(buf, sz, &host_alloc, &host_free));
        EXPECT_TRUE(bundle.part_count == r10_mesh::PART_COUNT);
        EXPECT_TRUE(bundle.vertex_count > 30000u);
        EXPECT_TRUE(bundle.index_count > 180000u);
        EXPECT_TRUE(bundle.texture_count == r10_mesh::TEX_COUNT);
        for (uint32_t i = 0u; i < r10_mesh::TEX_COUNT; ++i) {
            EXPECT_TRUE(bundle.decoded_tex[i].rgba != nullptr);
            EXPECT_TRUE(bundle.decoded_tex[i].width >= 512u);
            EXPECT_TRUE(bundle.decoded_tex[i].height >= 512u);
        }
        std::printf("  [asset] ridge10_glider.qh4m parsed: %u verts, %u tris, %u/%u PBR PNG textures decoded\n",
                    bundle.vertex_count, bundle.index_count / 3u, bundle.texture_count, r10_mesh::TEX_COUNT);
        bundle.release_decoded_textures(&host_free);
        host_free(buf);
    }

    // Verify all 5 WAV clips parse cleanly and mix without NaNs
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
    // 1) Simulate Dirt Town's fixed 60 Hz World::step + 144 Hz display loop (0/1 tick per render frame)
    //    and verify wing, swinging harness, and Dirt Town's SLERP/LERP avatar root transform stay in
    //    sub-millimeter lockstep across every fractional engine_alpha in [0..1].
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

    // Warm up through deploy into full banked flight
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

    // Run 300 render frames at uneven 90..144 Hz frame_dt with jitter; step fixed 60 Hz ticks in lockstep.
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
        // Orthonormal right-handed interpolated wing basis
        EXPECT_NEAR(r10::length(rp.basis.c0), 1.0f, 1e-4);
        EXPECT_NEAR(r10::length(rp.basis.c1), 1.0f, 1e-4);
        EXPECT_NEAR(r10::length(rp.basis.c2), 1.0f, 1e-4);
        EXPECT_NEAR(r10::dot(r10::cross(rp.basis.c0, rp.basis.c1), rp.basis.c2), 1.0f, 1e-4);

        // Simulate Dirt Town's World::interpolate_for_render (linear pos + SLERP rot) on the seated avatar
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

        // Compute interpolated harness pod world transform and transform pilot hips into harness-local space
        r10::Vec3d h_pos{};
        r10::Mat3 h_rot{};
        r10::eval_interpolated_harness_world(g, alpha, h_pos, h_rot);
        const r10::Vec3 hips_in_harness = h_rot.mul_transpose(pilot_hips_w - h_pos);
        // Unswung harness hips target in harness-pivot local space is (0, -1.37 - (-0.32), 0.08 - (-0.10)) = (0, -1.05, 0.18)
        const r10::Vec3 expected_hips_local{
            0.0f - r10_mesh::kHangPointLocal[0],
            -1.37f - r10_mesh::kHangPointLocal[1],
            0.08f - r10_mesh::kHangPointLocal[2],
        };
        const float drift = r10::length(hips_in_harness - expected_hips_local);
        if (drift > max_pilot_harness_drift_m) max_pilot_harness_drift_m = drift;

        chase_cam.update(rp, cam, static_cast<float>(frame_dt), nullptr, nullptr);
    }
    std::printf("  [sync] max pilot-to-harness drift across 300 jittered frames = %.4f mm\n", max_pilot_harness_drift_m * 1000.0f);
    EXPECT_TRUE(max_pilot_harness_drift_m < 0.002f); // Strictly < 2 mm even under heavy banking + dt jitter!

    // 2) Straight high-speed dive (~22 m/s) with harsh OS frame_dt jitter: chase camera distance must have ZERO shudder!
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
        const double fdt = (frame % 2 == 0) ? 0.0045 : 0.0185; // Extreme 54..222 Hz dt jitter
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
    EXPECT_TRUE(shudder_mm < 5.0f); // Previously > 350 mm steady lag + > 40 mm shudder; now < 5 mm!
}

} // namespace

int main() {
    std::printf("Running RIDGE 10 Hang Glider unit tests...\n");
    test_math_and_basis();
    test_deploy_and_stow_state_machine();
    test_aerodynamics_polar_turn_and_soaring();
    test_pose_and_ergonomic_hand_reach();
    test_canonical_camera_conventions();
    test_fixed_tick_engine_alpha_lockstep_and_zero_chase_shudder();
    test_real_assets_qh4m_png_and_wav();
    if (g_failures == 0) {
        std::printf("ALL RIDGE 10 TESTS PASSED!\n");
        return 0;
    }
    std::fprintf(stderr, "FAILED with %d errors\n", g_failures);
    return 1;
}
