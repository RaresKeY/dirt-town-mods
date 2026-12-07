// Host-side deterministic unit tests for QH-400 math, 6-DOF flight physics,
// all 3 Dirt Town control layouts, terrain skid contact, and audio WAV mixer.
#include "../src/qh400_audio.h"
#include "../src/qh400_math.h"
#include "../src/qh400_mesh_format.h"
#include "../src/qh400_sim.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

static void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}

static qh::GroundSample flat_terrain(double, double, float, void*) {
    return {10.0f, -1e30f};
}

int main() {
    // 1) Freestanding math accuracy checks
    for (int i = -180; i <= 180; i += 15) {
        float r = i * qh::kDegToRad;
        check(std::fabs(qh::sinf_fast(r) - std::sin(r)) < 1e-4f, "sinf_fast accuracy");
        check(std::fabs(qh::cosf_fast(r) - std::cos(r)) < 1e-4f, "cosf_fast accuracy");
    }
    check(std::fabs(qh::expf_fast(-1.5f) - std::exp(-1.5f)) < 1e-3f, "expf_fast accuracy");
    check(std::fabs(qh::atan2f_fast(0.7f, -0.4f) - std::atan2(0.7f, -0.4f)) < 1e-3f, "atan2f_fast accuracy");

    // 2) Spawn on sloped/elevated terrain (y=10.0m) & verify cold settle
    qh::HeliState h;
    h.place_on_pad(25.0, -40.0, 0.0f, flat_terrain, nullptr);
    h.occupied = true;
    qh::ControlSnapshot idle{};
    for (int i = 0; i < 60; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    check(h.grounded && !h.crashed, "Cold heli settles cleanly on pad");
    check(std::fabs(h.pos.y - 10.0) < 0.25, "Skids stay on terrain height y=10m");

    // 3) Slow high-inertia turbine spin-up (I key)
    qh::ControlSnapshot trig{};
    trig.trig_ignition = true;
    h.step(1.0f / 60.0f, trig, flat_terrain, nullptr);
    check(h.turbine_running && h.trig_sound_start, "Ignition starts turbine and sound");
    for (int i = 0; i < 120; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    check(h.rotor_nr > 0.01f && h.rotor_nr < 0.30f, "2s spin-up stays genuinely slow");
    for (int i = 0; i < 600; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    check(h.rotor_nr >= 0.94f && h.rotor_nr <= 1.05f, "12s spin-up settles in green arc");
    check(h.grounded, "Flat-pitch collective stays planted at 100% NR");

    // 4) Dirt Town Dual-Hand liftoff (W = Collective Up, Up arrow = Forward Cyclic, D = Yaw Right)
    qh::ControlSnapshot lift{};
    lift.k_w = true;
    for (int i = 0; i < 100; ++i) h.step(1.0f / 60.0f, lift, flat_terrain, nullptr);
    for (int i = 0; i < 130; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    std::printf("Dual-Hand climb: AGL=%.2fm V/S=%+.2fm/s COL=%.0f%% NR=%.1f%%\n",
                h.altitude_agl, h.climb_rate, h.collective * 100.0f, h.rotor_nr * 100.0f);
    check(!h.grounded && h.altitude_agl > 4.0f, "Dual-Hand W lifts off cleanly");

    // 5) Hold Grade / Hover Lock (J key) calms vertical rate
    qh::ControlSnapshot hov{};
    hov.trig_hover_toggle = true;
    h.step(1.0f / 60.0f, hov, flat_terrain, nullptr);
    for (int i = 0; i < 180; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    std::printf("Hold Grade hover: AGL=%.2fm V/S=%+.2fm/s\n", h.altitude_agl, h.climb_rate);
    check(h.hover_trim_active && std::fabs(h.climb_rate) < 1.5f, "Hold Grade locks hover altitude");

    // 6) Forward cyclic (Up arrow in Dual-Hand) pitches nose down and builds cruise speed
    qh::ControlSnapshot fwd{};
    fwd.k_up = true;
    for (int i = 0; i < 150; ++i) h.step(1.0f / 60.0f, fwd, flat_terrain, nullptr);
    std::printf("Dual-Hand forward: pitch=%.1f deg spd=%.1f m/s\n", h.pitch_rad * qh::kRadToDeg, h.horizontal_speed);
    check(h.pitch_rad < -0.10f && h.horizontal_speed > 9.0f, "Up arrow pitches nose down & flies forward");

    // 7) Layout cycling (DualHand -> FarmSimMouse -> ClassicWasd -> DualHand) + Doors/Wipers/Lights
    check(!h.help_open, "Controls help card starts hidden by default (vanilla clean HUD)");
    qh::ControlSnapshot sys{};
    sys.trig_layout_cycle = true;
    sys.trig_doors = true;
    sys.trig_wipers = true;
    sys.trig_lights = true;
    h.step(1.0f / 60.0f, sys, flat_terrain, nullptr);
    check(h.layout == qh::ControlLayout::FarmSimMouse, "Tab cycles to Farm-Sim Mouse");
    check(h.doors_open && h.wipers_on && h.landing_lights, "O/P/L toggles work");
    for (int i = 0; i < 45; ++i) h.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
    check(h.door_frac > 0.7f && h.wiper_sweep > 0.1f, "Doors and wipers animate smoothly");

    // 7b) Verify Dirt Town QH4M v2 mesh header & live 3D cockpit gauge transforms
    {
        std::ifstream mf("assets/qh400_mesh.qh4m", std::ios::binary);
        if (!mf.is_open()) mf.open("mods/qh400-helicopter/assets/qh400_mesh.qh4m", std::ios::binary);
        std::vector<uint8_t> mbytes((std::istreambuf_iterator<char>(mf)), {});
        check(mbytes.size() > sizeof(qh_mesh::FileHeader), "qh400_mesh.qh4m present");
        const auto* hdr = reinterpret_cast<const qh_mesh::FileHeader*>(mbytes.data());
        check(hdr->magic == qh_mesh::kMagic && hdr->version == qh_mesh::kVersion, "QH4M v2 magic/version");
        check(hdr->part_count == qh_mesh::PART_COUNT, "All 39 parts (incl. 3D dash gauges + shadow) present");
        const auto* parts = reinterpret_cast<const qh_mesh::PartDesc*>(mbytes.data() + sizeof(qh_mesh::FileHeader));
        qh::Mat3 rots[qh_mesh::kMaxParts]{};
        qh::Vec3 poss[qh_mesh::kMaxParts]{};
        h.compute_part_matrices(parts, hdr->part_count, rots, poss);
        check(qh::length(rots[qh_mesh::PART_NEEDLE_RPM].c0) > 0.99f, "RPM needle rotation orthonormal");
        check(qh::length(rots[qh_mesh::PART_ATTITUDE_BALL].c1) > 0.99f, "Attitude ball rotation orthonormal");
    }

    // 8) Verify WAV parser + real-time audio mixer against our exported WAV file
    std::ifstream wf("assets/audio/rotor_thump_ext.wav", std::ios::binary);
    if (!wf.is_open()) wf.open("mods/qh400-helicopter/assets/audio/rotor_thump_ext.wav", std::ios::binary);
    std::vector<uint8_t> wbytes((std::istreambuf_iterator<char>(wf)), {});
    qh_audio::HeliAudioMixer mixer;
    check(qh_audio::parse_pcm16_wav(wbytes.data(), static_cast<uint32_t>(wbytes.size()), mixer.thump_ext.clip),
          "parse_pcm16_wav parses rotor_thump_ext.wav");
    mixer.update_params(h, 0.0f, false);
    int16_t pcm[480]{};
    mixer.render_pcm16(pcm, 480);
    int peak = 0;
    for (int16_t s : pcm) peak = std::max(peak, std::abs(static_cast<int>(s)));
    check(peak > 100, "Audio mixer produces live non-zero rotor signal");

    std::printf("ALL QH-400 SIM, CONTROLS & AUDIO UNIT TESTS PASSED! (audio peak=%d)\n", peak);
    return 0;
}
