// Host-side deterministic unit tests for QH-400 math, 6-DOF flight physics,
// multi-instance VF pool, remote MP proxies, co-pilot seats, obstacle/rotor strikes,
// fuel flameout & refueling, standalone persistence, temporal MV descriptors,
// all 3 Dirt Town control layouts, TOML key-order invariance, and 48 kHz stereo spatial audio.
#define QH400_NO_EMBEDDED_SHADERS
#include "dt_control_settings_file.h"
#include "../src/qh400_async_assets.h"
#include "../src/qh400_audio.h"
#include "../src/qh400_controls_ui.h"
#include "../src/qh400_math.h"
#include "../src/qh400_mesh_format.h"
#include "../src/qh400_pool.h"
#include "../src/qh400_pose.h"
#include "../src/qh400_render.h"
#include "../src/qh400_sim.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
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

static void test_summon_clearance() {
    qh_pool::HeliPool pool{};
    const qh::Vec3d player{0.0, 10.0, 0.0};
    qh::Vec3d pad{};
    auto clear = [](const qh::Vec3d&, const qh::Vec3&, float, void*) -> qh::ObstacleHit { return {}; };
    check(pool.find_summon_pad(player, 0, -1, flat_terrain, nullptr, clear, nullptr, pad),
          "Clear F7 pad found");
    check(std::fabs(pad.x + 1.6) < 0.001 && std::fabs(pad.z + 6.8) < 0.001 && std::fabs(pad.y - 10.02) < 1e-6,
          "Flat ground preserves the original F7 pose");
    const auto preferred = pad;
    const auto basis = qh::Mat3::rot_y(qh_pool::kSummonYawOffset);
    auto solid = [](const qh::Vec3d& start, const qh::Vec3& dir, float length, void* ctx) -> qh::ObstacleHit {
        const auto rel = *static_cast<const qh::Vec3d*>(ctx) - start;
        const qh::Vec3 to{float(rel.x), float(rel.y), float(rel.z)};
        const float along = qh::clampf(qh::dot(to, dir), 0.0f, length);
        return {qh::length(to - dir * along) < 0.25f, along / length, -dir};
    };
    for (const auto local : {qh::Vec3{3.5f, 3.44f, 0.0f}, qh::Vec3{0.26f, 2.86f, 5.42f},
                             qh::Vec3{0.0f, 1.25f, -1.5f}}) {
        const auto v = basis.mul(local);
        qh::Vec3d tree{preferred.x + v.x, preferred.y + v.y, preferred.z + v.z};
        check(pool.find_summon_pad(player, 0, -1, flat_terrain, nullptr, solid, &tree, pad)
              && pad.x != preferred.x, "Rotor, tail and nose obstacles force an alternate pad");
        qh::HeliState h{};
        h.place_on_pad(pad.x, pad.z, qh_pool::kSummonYawOffset, flat_terrain, nullptr);
        h.occupied = h.turbine_running = h.prev_turbine_running = true;
        h.turbine_n2 = h.rotor_nr = 1.0f;
        for (int i = 0; i < 60; ++i) {
            h.step(1.0f / 60.0f, {}, flat_terrain, nullptr, solid, &tree);
            check(h.rotor_strike_timer == 0.0f && !h.crashed, "Alternate pad clears both rotor probe phases");
        }
    }

    auto& slot = pool.slots[0];
    slot.active = true;
    slot.heli.place_on_pad(preferred.x, preferred.z, 0, flat_terrain, nullptr);
    pool.nearest_slot = 0;
    slot.seat_occupants[1] = 4;
    check(pool.find_local_summon_slot() == -1, "Never relocate another player's co-pilot seat");
    check(pool.find_summon_pad(player, 0, -1, flat_terrain, nullptr, clear, nullptr, pad)
          && std::hypot(pad.x - preferred.x, pad.z - preferred.z) >= 10, "Avoid occupied rotor discs");
    slot.seat_occupants[1] = -1;
    slot.remote_occupied = true;
    check(pool.find_local_summon_slot() == -1, "Honor remote occupancy before seat callbacks");
    slot.remote_occupied = false;
    check(pool.find_local_summon_slot() == 0, "Empty local helicopter remains reusable");
    auto steep = [](double x, double, float, void*) -> qh::GroundSample { return {10.0f + float(x) * 0.35f, -1e30f}; };
    auto wet = [](double, double, float, void*) -> qh::GroundSample { return {10.0f, 10.1f}; };
    auto invalid = [](double, double, float, void*) -> qh::GroundSample { return {NAN, -1e30f}; };
    for (qh::GroundQueryFn fn : {+steep, +wet, +invalid})
        check(!pool.find_summon_pad(player, 0, 0, fn, nullptr, clear, nullptr, pad), "Reject slopes, water and nonfinite ground");

    int attempts = 0;
    auto blocked = [](const qh::Vec3d&, const qh::Vec3&, float, void* ctx) -> qh::ObstacleHit {
        ++*static_cast<int*>(ctx);
        return {true, 0.5f, {}};
    };
    const auto before = pad;
    check(!pool.find_summon_pad(player, 0, 0, flat_terrain, nullptr, blocked, &attempts, pad) && attempts == 8,
          "F7 search is bounded and gives up on a fully obstructed site");
    check(pad.x == before.x && pad.z == before.z && slot.heli.pos.x == preferred.x && slot.heli.pos.z == preferred.z,
          "Failed search leaves the existing helicopter and output untouched");
}

static void test_cab_tow_preview() {
    qh_pose::HandCoilLoops loops{0x1000, 0x1090, 0x10C0};
    unsigned calls = 0;
    for (bool cab : {false, true, true, false, true, false}) {
        qh_pose::prepare_crew_pose(cab ? &loops : nullptr, [&] {
            ++calls;
            check(loops.end == (cab ? 0x1000u : 0x1090u), "only cab hides prepared chain loops");
            check(loops.begin == 0x1000 && loops.capacity == 0x10C0, "coil storage stays owned by game");
        });
        check(loops.end == 0x1090, "restore coil for next simulation tick or exit");
    }
    for (uintptr_t end : {0u, 0x1000u, 0x1001u, 0x10F0u}) {
        loops.end = end;
        qh_pose::prepare_crew_pose(&loops, [&] {
            ++calls;
            check(loops.end == end, "empty or invalid coil list untouched");
        });
    }
    qh_pose::HandCoilLoops size_loops{0x1000, 3u, 4u};
    for (bool cab : {false, true, true, false}) {
        qh_pose::prepare_crew_pose(cab ? &size_loops : nullptr, true, [&] {
            ++calls;
            check(size_loops.end == (cab ? 0u : 3u), "vec_size_abi cab clears coil count to 0");
            check(size_loops.begin == 0x1000 && size_loops.capacity == 4u, "vec_size_abi storage stays owned by game");
        });
        check(size_loops.end == 3u, "vec_size_abi restores coil count after pose");
    }
    for (uintptr_t sz : {0u, 5u}) {
        size_loops.end = sz;
        qh_pose::prepare_crew_pose(&size_loops, true, [&] {
            ++calls;
            check(size_loops.end == sz, "vec_size_abi invalid coil count untouched");
        });
    }
    check(calls == 16, "stock pose preparation runs once per frame");
}

int main() {
    test_cab_tow_preview();
    test_summon_clearance();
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

    for (int seat : {0, 1}) {
        for (uint32_t body : {17u, 0xFFFFFFFFu}) {
            qh::Vec3d walker = h.local_to_world(qh::HeliState::seat_local_pos(seat));
            qh::Vec3d capsule = walker;
            const auto door = h.local_to_world(qh::HeliState::exit_local_pos(seat));
            unsigned syncs = 0u, wakes = 0u;
            double speed = -1.0;
            qh::dismount_crew(door, 0.7f, body,
                [&](uint32_t id, const double* pos, const float* rot) {
                    check(id == 17u && syncs == 0u, "Only position a valid body before sync");
                    check(std::fabs(rot[1] + std::sin(0.35f)) < 1e-4f, "Walker orientation");
                    capsule = {pos[0], pos[1], pos[2]};
                },
                [&](const qh::Vec3d& p, float yaw) {
                    check(yaw == 0.7f && p.x == door.x && p.y == door.y && p.z == door.z, "Match the selected door");
                    if (body == 17u) {
                        check(capsule.x == p.x && capsule.y == p.y && capsule.z == p.z, "No kinematic launch");
                    }
                    speed = (std::abs(p.x - walker.x) + std::abs(p.y - walker.y) + std::abs(p.z - walker.z)) * 60.0;
                    if (!syncs++) check(speed > 60.0, "Exercise large seat-to-door delta");
                    walker = p;
                },
                [&](uint32_t id) {
                    check(id == 17u && syncs == 2u && speed == 0.0, "Only wake a stationary Walker");
                    ++wakes;
                });
            check(speed == 0.0 && wakes == (body == 17u ? 1u : 0u), "Crew exit without launch");
        }
    }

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
        check(hdr->part_count == qh_mesh::PART_COUNT && hdr->part_count == 48u,
              "All 48 parts (incl. co-pilot controls, 3D dash gauges + shadow) present");
        check(hdr->index_count / 3u == 61544u, "Exact 61,544 triangle count matches qh400_mesh.qh4m");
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

    // 9) Verify HeliBindings presets, custom rebinds, formatting, TOML roundtrip & logical flight axes
    {
        qh::HeliBindings b;
        b.reset_all(qh::ControlLayout::DualHand);
        char lbl[32]{};
        qh::format_bind(b.actions[qh::ActCollectiveUp].kb[0], lbl, sizeof(lbl));
        check(std::string(lbl) == "W", "Dual-Hand collective up formats as W");
        check(b.actions[qh::ActBoardExit].kb[0] == qh::key_bind(9), "Default board/exit is F");
        check(b.actions[qh::ActCollectiveUp].pad[0] == qh::pad_axis_neg(1), "Default pad collective up is LS Up");

        // Customize a key and a gamepad binding via mutators, serialize to TOML, reload into fresh struct
        const uint32_t gen_before = b.generation;
        b.set_kb_bind(qh::ActCollectiveUp, 0, qh::key_bind(21)); // R
        b.set_kb_bind(qh::ActLights, 1, qh::mouse_bind(4));      // Mouse4
        b.set_pad_bind(qh::ActHoverHold, 0, qh::pad_btn(10));    // RB
        check(b.generation > gen_before, "Binding mutators bump generation");
        b.invert_mouse_y = true;
        b.audio_volume_pct = 60u;
        b.audio_muted = true;
        char toml_buf[4096]{};
        size_t toml_len = b.write_toml(toml_buf, sizeof(toml_buf));
        check(toml_len > 100 && toml_len < sizeof(toml_buf), "TOML export non-empty and fits buffer");

        qh::HeliBindings loaded;
        loaded.load_from_toml(toml_buf, toml_len);
        check(loaded.layout == qh::ControlLayout::DualHand, "Reloaded layout matches DualHand");
        check(loaded.invert_mouse_y, "Reloaded invert_mouse_y preserved");
        check(loaded.audio_volume_pct == 60u && loaded.audio_muted, "Reloaded audio_volume_pct and audio_muted preserved");
        // Resetting control bindings must not wipe saved audio volume/mute preferences
        loaded.reset_all(qh::ControlLayout::DualHand);
        check(loaded.audio_volume_pct == 60u && loaded.audio_muted, "reset_all preserves audio preferences");
        loaded.load_from_toml(toml_buf, toml_len);
        {
            qh::HeliBindings saved = b;
            saved.auto_spawn = true;
            char original[4096]{};
            const size_t original_len = saved.write_toml(original, sizeof(original));
            qh::HeliBindings current{};
            current.reset_all(qh::ControlLayout::DualHand);
            dt_control_settings::FileState file;
            bool read_ready = false;
            bool write_ready = false;
            unsigned writes = 0;
            const auto read = [&] {
                if (!read_ready) return false;
                current.load_from_toml(original, original_len);
                return true;
            };
            const auto reset = [&] { current.reset_all(qh::ControlLayout::DualHand); };
            const auto write = [&] {
                ++writes;
                char output[4096]{};
                const size_t output_len = current.write_toml(output, sizeof(output));
                qh::HeliBindings disk{};
                disk.load_from_toml(output, output_len);
                check(disk.actions[qh::ActCollectiveUp].kb[0] == qh::key_bind(26) && !disk.invert_mouse_y,
                      "Deferred QH-400 reset saves default controls");
                check(disk.audio_volume_pct == 60u && disk.audio_muted && disk.auto_spawn,
                      "Deferred QH-400 reset saves unrelated preferences from the original file");
                return write_ready;
            };
            file.request_reset();
            file.service(0u, read, reset, write);
            check(!file.ready() && writes == 0u, "Unavailable QH-400 settings cannot be overwritten by reset");
            read_ready = true;
            file.service(2000u, read, reset, write);
            check(file.ready() && file.needs_service() && writes == 1u, "Failed QH-400 reset write stays pending");
            write_ready = true;
            file.service(4000u, read, reset, write);
            check(!file.needs_service() && writes == 2u, "QH-400 reset retries its write until it succeeds");
        }
        // Out-of-range audio_volume_pct clamps to 150%
        {
            qh::HeliBindings clamped;
            const char* hi_toml = "audio_volume_pct = 999\nlayout = \"dual_hand\"\n";
            clamped.load_from_toml(hi_toml, std::strlen(hi_toml));
            check(clamped.audio_volume_pct == 150u && !clamped.audio_muted,
                  "audio_volume_pct clamps to 150% and survives layout key");
        }
        check(loaded.actions[qh::ActCollectiveUp].kb[0] == qh::key_bind(21), "Reloaded custom R collective bind");
        check(loaded.actions[qh::ActLights].kb[1] == qh::mouse_bind(4), "Reloaded Mouse4 searchlight bind");
        check(loaded.actions[qh::ActHoverHold].pad[0] == qh::pad_btn(10), "Reloaded RB hover pad bind");
        check(loaded.masks_scancode(21), "Custom scancode 21 dynamically masked during flight");
        check(!loaded.masks_scancode(41), "Escape key never masked");

        // Verify O(1) cached scancode mask & apply_kbd_mask parity across all 512 scancodes
        bool raw_kbd[512]{};
        bool masked_kbd[512]{};
        for (int sc = 0; sc < 512; ++sc) raw_kbd[sc] = ((sc % 3) != 0);
        loaded.apply_kbd_mask(raw_kbd, masked_kbd, 512);
        for (int sc = 0; sc < 512; ++sc) {
            bool ref_masked = false;
            if (sc != 41) {
                for (int a = 0; a < qh::ActionCount; ++a) {
                    for (int s = 0; s < 2; ++s) {
                        if (loaded.actions[a].kb[s].kind == qh::BindKind::Key && loaded.actions[a].kb[s].code == sc) {
                            ref_masked = true;
                        }
                    }
                }
            }
            check(loaded.masks_scancode(static_cast<uint32_t>(sc)) == ref_masked, "O(1) kbd_mask exact parity");
            check(masked_kbd[sc] == (ref_masked ? false : raw_kbd[sc]), "apply_kbd_mask exact parity");
        }

        // Backward compatibility with legacy v0.2 TOML containing only layout
        qh::HeliBindings legacy;
        const char* old_toml = "layout = \"classic_wasd\"\n";
        legacy.load_from_toml(old_toml, std::strlen(old_toml));
        check(legacy.layout == qh::ControlLayout::ClassicWasd, "Legacy TOML switches to ClassicWasd preset");
        check(legacy.actions[qh::ActYawLeft].kb[0] == qh::key_bind(20), "ClassicWasd preset sets Q yaw left");
        check(legacy.audio_volume_pct == 100u && !legacy.audio_muted, "Legacy TOML defaults audio to 100% unmuted");

        // Logical flight axes step simulation cleanly
        qh::HeliState hl;
        hl.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        hl.occupied = true;
        hl.turbine_running = true;
        hl.turbine_n2 = 1.0f;
        hl.rotor_nr = 1.0f;
        bool fake_kbd[512]{};
        fake_kbd[21] = true; // Rebound R key -> collective up
        qh::ControlSnapshot lin{};
        lin.use_logical_axes = true;
        lin.act_collective = loaded.eval_action_analog(qh::ActCollectiveUp, fake_kbd, 512, 0, nullptr, 0);
        check(lin.act_collective > 0.9f, "Rebound R key evaluates collective analog 1.0");
        for (int i = 0; i < 180; ++i) hl.step(1.0f / 60.0f, lin, flat_terrain, nullptr);
        check(!hl.grounded && hl.altitude_agl > 2.0f, "Logical axes climb lifts helicopter cleanly");

        // 10) Verify ActRecover recovers both crashed/tipped AND upright/wedged helicopters while occupied
        hl.crashed = true;
        hl.basis = qh::Mat3::rot_z(2.4f); // rolled over
        qh::ControlSnapshot rec{};
        rec.trig_recover = true;
        hl.step(1.0f / 60.0f, rec, flat_terrain, nullptr);
        check(!hl.crashed && hl.occupied && hl.grounded && hl.basis.c1.y > 0.98f,
              "ActRecover restores crashed/inverted helicopter upright on pad");

        hl.crashed = false;
        hl.pos.y = 14.0;
        hl.vel = {3.0f, -1.0f, 2.0f};
        hl.basis = qh::Mat3::rot_z(0.25f); // mildly tilted (< 49.5 deg), not crashed
        hl.turbine_running = true;
        hl.step(1.0f / 60.0f, rec, flat_terrain, nullptr);
        check(!hl.crashed && hl.occupied && hl.grounded && !hl.turbine_running && hl.basis.c1.y > 0.99f,
              "ActRecover resets upright/mildly-tilted helicopter onto pad when occupied");

        // 11) Verify parked/cold idle early-out drastically cuts terrain queries and wakes on excavation
        struct CountingGround {
            int queries = 0;
            float y = 10.0f;
        } cg;
        auto count_ground = [](double, double, float, void* u) -> qh::GroundSample {
            auto* c = static_cast<CountingGround*>(u);
            ++c->queries;
            return {c->y, -1e30f};
        };
        qh::HeliState parked;
        parked.place_on_pad(0.0, 0.0, 0.0f, count_ground, &cg);
        parked.occupied = false;
        cg.queries = 0;
        for (int i = 0; i < 160; ++i) parked.step(1.0f / 60.0f, idle, count_ground, &cg);
        check(cg.queries <= 15, "Parked cold idle early-out skips redundant per-frame terrain queries");
        cg.y = 7.0f; // Excavate 3m under parked helicopter
        for (int i = 0; i < 20; ++i) parked.step(1.0f / 60.0f, idle, count_ground, &cg);
        check(parked.pos.y < 9.9, "Parked helicopter wakes immediately when terrain is excavated underneath");

        // 12) Verify muted audio mixer suppresses active one-shots completely
        mixer.start_shot.clip = mixer.thump_ext.clip;
        mixer.start_shot.trigger(0.8f);
        mixer.update_params(h, 0.0f, true);
        int16_t muted_pcm[128]{};
        mixer.render_pcm16(muted_pcm, 128);
        int muted_peak = 0;
        for (int16_t s : muted_pcm) muted_peak = std::max(muted_peak, std::abs(static_cast<int>(s)));
        check(muted_peak == 0, "Muted audio mixer outputs exact silence even with active one-shot");

        // 12b) Verify master volume scaling, calibrated loudness bounds, cab insulation, and distance rolloff
        {
            auto load_clip = [](const char* rel, std::vector<uint8_t>& storage, qh_audio::WavClip& clip) {
                std::ifstream f(rel, std::ios::binary);
                if (!f.is_open()) f.open(std::string("mods/qh400-helicopter/") + rel, std::ios::binary);
                storage.assign((std::istreambuf_iterator<char>(f)), {});
                check(qh_audio::parse_pcm16_wav(storage.data(), static_cast<uint32_t>(storage.size()), clip), rel);
            };
            std::vector<uint8_t> b_te, b_tc, b_se, b_sc, b_ue, b_uc, b_tl, b_st;
            qh_audio::HeliAudioMixer cal;
            load_clip("assets/audio/rotor_thump_ext.wav", b_te, cal.thump_ext.clip);
            load_clip("assets/audio/rotor_thump_cab.wav", b_tc, cal.thump_cab.clip);
            load_clip("assets/audio/rotor_slap_ext.wav",  b_se, cal.slap_ext.clip);
            load_clip("assets/audio/rotor_slap_cab.wav",  b_sc, cal.slap_cab.clip);
            load_clip("assets/audio/turbine_ext.wav",     b_ue, cal.turb_ext.clip);
            load_clip("assets/audio/turbine_cab.wav",     b_uc, cal.turb_cab.clip);
            load_clip("assets/audio/tail_rotor_ext.wav",  b_tl, cal.tail_ext.clip);
            load_clip("assets/audio/turbine_start.wav",   b_st, cal.start_shot.clip);

            auto measure_rms_peak = [&](const qh::HeliState& st, float dist, float mvol, double& out_rms_db, double& out_pk_db) {
                cal.update_params(st, dist, false, mvol);
                std::vector<int16_t> buf(48000);
                // Settle gain ramp first (~40 ms), then measure 1 second of steady mix
                cal.render_pcm16(buf.data(), 2048u);
                cal.render_pcm16(buf.data(), static_cast<uint32_t>(buf.size()));
                double sq = 0.0;
                double pk = 0.0;
                for (int16_t s : buf) {
                    const double v = static_cast<double>(s) / 32768.0;
                    sq += v * v;
                    pk = std::max(pk, std::fabs(v));
                }
                const double rms = std::sqrt(sq / static_cast<double>(buf.size()));
                out_rms_db = (rms > 1e-9) ? (20.0 * std::log10(rms)) : -180.0;
                out_pk_db  = (pk > 1e-9)  ? (20.0 * std::log10(pk))  : -180.0;
            };

            qh::HeliState hover_h;
            hover_h.spawned = true;
            hover_h.occupied = true;
            hover_h.cab_camera = false;
            hover_h.turbine_running = true;
            hover_h.turbine_n2 = 1.0f;
            hover_h.rotor_nr = 1.0f;
            hover_h.collective = 0.7f;
            hover_h.blade_slap = 0.5f;
            hover_h.torque_pct = 75.0f;
            hover_h.pedal_cmd = 0.3f;
            hover_h.door_frac = 0.0f;

            // Game Volume = 0% must produce exact silence and report inactive output
            cal.update_params(hover_h, 13.0f, false, 0.0f);
            check(!cal.has_active_output(hover_h), "Zero game volume suppresses active audio output");
            int16_t zbuf[128]{};
            cal.render_pcm16(zbuf, 128u);
            int zpk = 0;
            for (int16_t s : zbuf) zpk = std::max(zpk, std::abs(static_cast<int>(s)));
            check(zpk == 0, "Zero game volume outputs exact silence");

            // Calibrated loudness at Dirt Town default Volume = 70% matches stock heavy equipment (-29..-33 dBFS)
            double rms_70 = 0.0, pk_70 = 0.0;
            measure_rms_peak(hover_h, 13.0f, 0.70f, rms_70, pk_70);
            std::printf("QH-400 calibrated hover EXT @70%%: RMS=%.1f dBFS Peak=%.1f dBFS\n", rms_70, pk_70);
            check(rms_70 <= -29.0 && rms_70 >= -36.0 && pk_70 <= -17.0,
                  "Hover EXT loudness at 70% volume matches Dirt Town vehicle mix");

            // Low game volume (12.3%) tracks Dirt Town Settings::volume proportionally (~-15 dB below 70%)
            double rms_12 = 0.0, pk_12 = 0.0;
            measure_rms_peak(hover_h, 13.0f, 0.123f, rms_12, pk_12);
            const double drop_db = rms_70 - rms_12;
            check(drop_db > 13.5 && drop_db < 16.5, "Low Settings::volume scales QH-400 output proportionally");

            // Max maneuver stays bounded without blasting or harsh clipping
            qh::HeliState max_h = hover_h;
            max_h.collective = 1.0f;
            max_h.blade_slap = 1.0f;
            max_h.torque_pct = 100.0f;
            max_h.pedal_cmd = 1.0f;
            double rms_max = 0.0, pk_max = 0.0;
            measure_rms_peak(max_h, 13.0f, 0.70f, rms_max, pk_max);
            check(rms_max <= -27.0 && pk_max <= -15.0, "Max maneuver EXT stays within Dirt Town mix ceiling");

            // Enclosed cab is quieter than chase exterior, and opening crew doors increases cab presence
            qh::HeliState cab_h = hover_h;
            cab_h.cab_camera = true;
            cab_h.door_frac = 0.0f;
            double rms_cab_closed = 0.0, pk_cab_closed = 0.0;
            measure_rms_peak(cab_h, 0.0f, 0.70f, rms_cab_closed, pk_cab_closed);
            cab_h.door_frac = 1.0f;
            double rms_cab_open = 0.0, pk_cab_open = 0.0;
            measure_rms_peak(cab_h, 0.0f, 0.70f, rms_cab_open, pk_cab_open);
            check(rms_cab_closed < rms_70 - 2.0, "Closed cockpit is quieter than chase exterior");
            check(rms_cab_open > rms_cab_closed + 1.5, "Opening crew doors increases cockpit rotor presence");

            // On-foot distance attenuation rolls off cleanly between 5m and 25m
            qh::HeliState ext_h = hover_h;
            ext_h.occupied = false;
            double rms_5m = 0.0, pk_5m = 0.0, rms_25m = 0.0, pk_25m = 0.0;
            measure_rms_peak(ext_h, 5.0f, 0.70f, rms_5m, pk_5m);
            measure_rms_peak(ext_h, 25.0f, 0.70f, rms_25m, pk_25m);
            check(rms_5m - rms_25m > 8.0, "On-foot rotor loudness rolls off cleanly with distance");

            // One-shot start audio also obeys distance and master volume
            qh::HeliState shot_h{};
            shot_h.spawned = true;
            shot_h.occupied = false;
            shot_h.trig_sound_start = true;
            double rms_s5 = 0.0, pk_s5 = 0.0, rms_s30 = 0.0, pk_s30 = 0.0;
            measure_rms_peak(shot_h, 5.0f, 0.70f, rms_s5, pk_s5);
            cal.start_shot.active = false;
            measure_rms_peak(shot_h, 30.0f, 0.70f, rms_s30, pk_s30);
            check(rms_s5 > -45.0 && rms_s5 - rms_s30 > 10.0, "Turbine start one-shot attenuates with distance");
        }

        // 13) Verify paper_button_em_pad converts target pixel widths to bounded em-padding (never raw pixels)
        qh_hud::ImGuiApi fake_ui{};
        const float em_hdr = qh_ui::paper_button_em_pad(fake_ui, "-  HELICOPTER - FLIGHT###qh_sec_0", 720.0f, 18.0f);
        const float em_clr = qh_ui::paper_button_em_pad(fake_ui, "x###qckb_0", 24.0f, 18.0f);
        check(em_hdr >= 0.35f && em_hdr <= 40.0f, "Section header em-padding bounded (not 720 em)");
        check(em_clr >= 0.35f && em_clr <= 2.0f, "Clear button em-padding bounded");
    }

    // 14) Verify 360-degree airframe-locked cockpit camera tracks barrel rolls 1:1 (no horizon lock)
    {
        qh::HeliState roll_h;
        roll_h.place_on_pad(0.0, 20.0, 0.0f, flat_terrain, nullptr);
        roll_h.occupied = true;
        roll_h.cab_camera = true;
        roll_h.cab_look_yaw = 0.0f;
        roll_h.cab_look_pitch = 0.0f;
        const float angles[] = {0.0f, 55.0f, 90.0f, 135.0f, 180.0f, -120.0f, -90.0f, -45.0f};
        for (float deg : angles) {
            roll_h.basis = qh::Mat3::rot_z(deg * qh::kDegToRad);
            double cpos[3]{};
            float cyaw = 0.0f, cpitch = 0.0f, croll = 0.0f, cfov = 0.0f;
            roll_h.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, cyaw, cpitch, croll, cfov);
            // Reconstruct DtCamera cam_right = right0 * cos(roll) + up0 * sin(roll) and compare to airframe right (basis.c0)
            qh::Vec3 right0{qh::cosf_fast(cyaw), 0.0f, qh::sinf_fast(cyaw)};
            qh::Vec3 fwd{qh::sinf_fast(cyaw) * qh::cosf_fast(cpitch),
                         qh::sinf_fast(cpitch),
                         -qh::cosf_fast(cyaw) * qh::cosf_fast(cpitch)};
            qh::Vec3 up0 = qh::normalize(qh::cross(right0, fwd));
            qh::Vec3 cam_right = right0 * qh::cosf_fast(croll) + up0 * qh::sinf_fast(croll);
            check(std::fabs(cam_right.x - roll_h.basis.c0.x) < 2e-3f &&
                  std::fabs(cam_right.y - roll_h.basis.c0.y) < 2e-3f &&
                  std::fabs(cam_right.z - roll_h.basis.c0.z) < 2e-3f,
                  "Cockpit camera right locks 1:1 to rolled airframe across 360 deg");
        }
        // Chase camera stays horizon-stabilized even while airframe banks 65 deg
        roll_h.cab_camera = false;
        roll_h.basis = qh::Mat3::rot_z(65.0f * qh::kDegToRad);
        double cpos[3]{};
        float cyaw = 0.0f, cpitch = 0.0f, croll = 1.0f, cfov = 0.0f;
        roll_h.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, cyaw, cpitch, croll, cfov);
        check(std::fabs(croll) < 1e-5f, "Chase camera stays horizon-stabilized (roll=0)");
    }

    // 14b) Verify horizontal camera look/orbit (mouse & gamepad) turns right on +dx and left on -dx in both cab & chase
    {
        for (bool is_cab : {true, false}) {
            qh::HeliState ch;
            ch.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
            ch.occupied = true;
            ch.cab_camera = is_cab;
            double cpos[3]{};
            float yaw0 = 0.0f, yaw_r = 0.0f, yaw_l = 0.0f, cp = 0.0f, cr = 0.0f, cf = 0.0f;
            ch.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, yaw0, cp, cr, cf);

            qh::ControlSnapshot in_r{};
            in_r.mouse_dx = 120.0f; // move mouse right
            ch.step(1.0f / 60.0f, in_r, flat_terrain, nullptr);
            ch.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, yaw_r, cp, cr, cf);
            check(yaw_r > yaw0 + 0.05f, "Moving mouse right turns camera right (+yaw)");

            qh::ControlSnapshot in_l{};
            in_l.mouse_dx = -240.0f; // move mouse left past center
            ch.step(1.0f / 60.0f, in_l, flat_terrain, nullptr);
            for (int f = 0; f < 30; ++f) {
                ch.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, yaw_l, cp, cr, cf);
            }
            check(yaw_l < yaw0 - 0.05f, "Moving mouse left turns camera left (-yaw)");
        }
    }

    // 14c) Verify pilot hand/foot grip IK targets track collective, cyclic, and pedals
    {
        qh::HeliState gh;
        gh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        qh::Vec3 lh0{}, rh0{}, lf0{}, rf0{};
        gh.compute_control_grips(lh0, rh0, lf0, rf0);

        gh.collective = 1.0f;
        gh.cyclic_pitch = 1.0f;
        gh.cyclic_roll = 1.0f;
        gh.pedal_cmd = 1.0f;
        qh::Vec3 lh1{}, rh1{}, lf1{}, rf1{};
        gh.compute_control_grips(lh1, rh1, lf1, rf1);
        check(lh1.y > lh0.y + 0.10f, "Collective up raises left-hand grip target");
        check(rh1.x > rh0.x + 0.08f && rh1.z > rh0.z + 0.08f, "Cyclic back-right moves right-hand grip target back-right");
        check(lf1.z > lf0.z + 0.03f && rf1.z < rf0.z - 0.03f, "Right pedal shifts left/right foot targets oppositely");
    }

    // 15) Verify QH-400 live g_vf_paint[5] -> LightPS cbuffer layout, default no-op, and 5-zone routing
    {
        static_assert(sizeof(qh_gpu::LightPS) == 256u, "LightPS must stay 256-byte aligned");
        static_assert(offsetof(qh_gpu::LightPS, paint_primary) == 192u, "paint_primary 16-byte aligned");

        // Exact stock defaults (and uint8-quantized VFSV round-trip) must stay untouched (active = 0)
        for (uint32_t a = 0; a < 5u; ++a) {
            const float r = qh_gpu::kStockPaintDefaults[a][0];
            const float g = qh_gpu::kStockPaintDefaults[a][1];
            const float b = qh_gpu::kStockPaintDefaults[a][2];
            check(qh_gpu::is_stock_default_paint(a, r, g, b), "Exact stock default recognized");
            const float qr = static_cast<float>(static_cast<int>(r * 255.0f + 0.5f)) / 255.0f;
            const float qg = static_cast<float>(static_cast<int>(g * 255.0f + 0.5f)) / 255.0f;
            const float qb = static_cast<float>(static_cast<int>(b * 255.0f + 0.5f)) / 255.0f;
            check(qh_gpu::is_stock_default_paint(a, qr, qg, qb), "u8-quantized stock default recognized");
        }
        // Any real repainted swatch (including Blue, Black, White, Yellow, Red) must activate override
        check(!qh_gpu::is_stock_default_paint(0u, 0.15f, 0.40f, 0.78f), "Blue fuselage activates paint");
        check(!qh_gpu::is_stock_default_paint(1u, 0.10f, 0.11f, 0.12f), "Black accent activates paint");
        check(!qh_gpu::is_stock_default_paint(2u, 0.92f, 0.92f, 0.90f), "White skids/mast activates paint");
        check(!qh_gpu::is_stock_default_paint(3u, 0.18f, 0.56f, 0.24f), "Green rotor tips activates paint");
        check(!qh_gpu::is_stock_default_paint(4u, 0.78f, 0.14f, 0.12f), "Red cargo hook activates paint");

        // Untouched slots produce zero active weight across all parts (preserving exact stock visuals)
        qh_gpu::PaintSlot untouched[5]{};
        qh_gpu::LightPS lp{};
        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_BODY, qh_mesh::BUCKET_OPAQUE, untouched);
        check(lp.paint_primary[3] == 0.0f && lp.paint_accent[3] == 0.0f && lp.paint_detail[3] == 0.0f,
              "Untouched paint keeps all LightPS active weights zero");

        // Repainted slots route cleanly to body, doors, main/tail rotors, swept blur discs, hook & skid eyes
        qh_gpu::PaintSlot custom[5]{
            {0.15f, 0.40f, 0.78f, 1.0f}, // 0: fuselage (Blue)
            {0.92f, 0.92f, 0.90f, 1.0f}, // 1: accent_stripe (White)
            {0.10f, 0.11f, 0.12f, 1.0f}, // 2: skids_mast (Black)
            {0.92f, 0.76f, 0.12f, 1.0f}, // 3: rotor_tips (Yellow)
            {0.78f, 0.14f, 0.12f, 1.0f}, // 4: cargo_hook (Red)
        };
        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_BODY, qh_mesh::BUCKET_OPAQUE, custom);
        check(lp.paint_mode[0] == 0.0f && lp.paint_primary[3] == 1.0f && std::fabs(lp.paint_primary[2] - 0.78f) < 1e-5f,
              "Body receives area 0 fuselage primary");
        check(lp.paint_accent[3] == 1.0f && std::fabs(lp.paint_accent[0] - 0.92f) < 1e-5f,
              "Body receives area 1 accent_stripe");
        check(lp.paint_detail[3] == 1.0f && std::fabs(lp.paint_detail[0] - 0.10f) < 1e-5f,
              "Body receives area 2 skids_mast detail");

        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_MAIN_ROTOR, qh_mesh::BUCKET_OPAQUE, custom);
        check(lp.paint_mode[0] == 2.0f && std::fabs(lp.paint_primary[2] - 0.78f) < 1e-5f &&
              std::fabs(lp.paint_accent[0] - 0.92f) < 1e-5f,
              "Main rotor maps fuselage hub cap + area 3 rotor_tips");

        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_SWEPT_MAIN_DISC, qh_mesh::BUCKET_ROTOR_BLUR, custom);
        check(lp.paint_mode[0] == 3.0f && lp.paint_primary[3] == 1.0f && std::fabs(lp.paint_primary[1] - 0.76f) < 1e-5f,
              "Swept main rotor blur disc inherits area 3 rotor_tips");

        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_BELLY_HOOK, qh_mesh::BUCKET_OPAQUE, custom);
        check(lp.paint_mode[0] == 4.0f && lp.paint_primary[3] == 1.0f && std::fabs(lp.paint_primary[0] - 0.78f) < 1e-5f,
              "Belly hook receives area 4 cargo_hook");

        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_SKID_EYES, qh_mesh::BUCKET_OPAQUE, custom);
        check(lp.paint_mode[0] == 4.0f && lp.paint_primary[3] == 1.0f && std::fabs(lp.paint_primary[0] - 0.10f) < 1e-5f,
              "Skid eyes receive area 2 skids_mast");

        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_NEEDLE_RPM, qh_mesh::BUCKET_OPAQUE, custom);
        check(lp.paint_primary[3] == 0.0f && lp.paint_accent[3] == 0.0f && lp.paint_detail[3] == 0.0f,
              "Cockpit gauges/needles are never tinted by airframe paint");
    }

    // 16) TOML key-order invariance: overrides placed BEFORE layout=... must survive!
    {
        const char* reordered_toml =
            "mouse_cyclic = \"always\"\n"
            "invert_mouse_y = true\n"
            "audio_volume_pct = 75\n"
            "audio_muted = true\n"
            "[bindings.searchlights]\n"
            "kb = [\"key:25\", \"mouse:4\"]\n"
            "[bindings.refuel]\n"
            "kb = [\"key:23\", \"\"]\n"
            "[bindings.hover_hold]\n"
            "pad = [\"pad:RB\", \"\"]\n"
            "layout = \"classic_wasd\"\n";
        qh::HeliBindings b;
        b.load_from_toml(reordered_toml, std::strlen(reordered_toml));
        check(b.layout == qh::ControlLayout::ClassicWasd, "Two-pass TOML adopts trailing layout preset");
        check(b.actions[qh::ActYawLeft].kb[0] == qh::key_bind(20), "ClassicWasd base yaw left (Q) applied");
        check(b.mouse_cyclic == qh::MouseCyclicMode::Always && b.invert_mouse_y,
              "Leading mouse_cyclic & invert_mouse_y survive trailing layout");
        check(b.audio_volume_pct == 75u && b.audio_muted, "Leading audio settings survive trailing layout");
        check(b.actions[qh::ActLights].kb[0] == qh::key_bind(25) && b.actions[qh::ActLights].kb[1] == qh::mouse_bind(4),
              "Leading [bindings.lights] override survives trailing layout");
        check(b.actions[qh::ActRefuel].kb[0] == qh::key_bind(23), "Leading [bindings.refuel] override survives trailing layout");
        check(b.actions[qh::ActHoverHold].pad[0] == qh::pad_btn(10), "Leading [bindings.hover_hold] pad override survives trailing layout");

        // Verify default ActRefuel = R (scancode 21) round-trips cleanly
        qh::HeliBindings def;
        def.reset_all(qh::ControlLayout::DualHand);
        check(def.actions[qh::ActRefuel].kb[0] == qh::key_bind(21), "Default ActRefuel bind is R (scancode 21)");
        char buf[4096]{};
        size_t len = def.write_toml(buf, sizeof(buf));
        qh::HeliBindings rt;
        rt.load_from_toml(buf, len);
        check(rt.actions[qh::ActRefuel].kb[0] == qh::key_bind(21), "ActRefuel round-trips through TOML");
    }

    // 17) Save-reload non-wipe ordering, elevated altitude & 3D attitude preservation, and opt-in standalone auto-spawn
    {
        qh_pool::HeliPool pool;
        pool.reset_all(qh::ControlLayout::DualHand);
        // Default auto_spawn is OFF (both VF and standalone) for 0ms world-load overhead!
        check(!pool.should_auto_spawn_standalone(true), "VF active suppresses frame-1 standalone auto-spawn");
        check(!pool.should_auto_spawn_standalone(true, true), "VF active suppresses auto-spawn even when opted in");
        check(!pool.should_auto_spawn_standalone(false), "Standalone mode defaults auto_spawn=false (lazy opt-in)");
        check(pool.should_auto_spawn_standalone(false, true), "Standalone mode permits frame-1 auto-spawn when opted in");

        // Simulate world reload: reset_all runs BEFORE VF sidecar reload -> on_vf_spawn -> on_vf_paint -> first on_vf_sync
        pool.reset_all(qh::ControlLayout::DualHand);
        const uint32_t saved_uid = (0u << 24) | 42u;
        const double elevated_pos[3] = {120.0, 85.0, -64.0};
        check(pool.on_vf_spawn(saved_uid, elevated_pos, 0.75f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "VF save-restore spawns elevated helicopter");
        check(pool.active_count() == 1u, "Exactly 1 restored helicopter (zero duplicate)");
        int32_t sidx = pool.find_by_uid(saved_uid);
        check(sidx >= 0, "Restored helicopter lookup by vf_uid succeeds");
        check(std::fabs(pool.slots[sidx].heli.pos.y - 85.0) < 0.05 && !pool.slots[sidx].heli.grounded,
              "on_vf_spawn preserves elevated save altitude instead of snapping to terrain");

        // Paint restored helicopter before first sync
        pool.on_vf_paint(saved_uid, 0u, {0.15f, 0.40f, 0.78f});
        check(pool.slots[sidx].vf_paint_active[0], "Restored paint preserved after VF spawn");

        // First VF sync carries saved non-level 3D pitch/roll attitude
        qh::Mat3 saved_tilt = qh::Mat3::rot_y(0.75f).mul(qh::Mat3::rot_x(-0.26f)).mul(qh::Mat3::rot_z(0.32f));
        DtVfExternalSimState st{};
        st.pos[0] = elevated_pos[0]; st.pos[1] = elevated_pos[1]; st.pos[2] = elevated_pos[2];
        qh_pool::basis_to_vf_row_major(saved_tilt, st.basis);
        st.spawned = 1u;
        st.is_remote_proxy = 0u;
        pool.on_vf_sync(saved_uid, &st, qh::ControlLayout::DualHand);
        check(std::fabs(pool.slots[sidx].heli.basis.c1.x - saved_tilt.c1.x) < 1e-3f &&
              std::fabs(pool.slots[sidx].heli.basis.c1.z - saved_tilt.c1.z) < 1e-3f,
              "First on_vf_sync adopts saved non-level pitch/roll basis");

        // Fresh ground-level spawn snaps cleanly to flat terrain y=10m
        const uint32_t pad_uid = (0u << 24) | 99u;
        const double pad_pos[3] = {10.0, 10.05, 10.0};
        check(pool.on_vf_spawn(pad_uid, pad_pos, 0.0f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "Fresh pad spawn succeeds");
        int32_t pidx = pool.find_by_uid(pad_uid);
        check(pidx >= 0 && pool.slots[pidx].heli.grounded && std::fabs(pool.slots[pidx].heli.pos.y - 10.0) < 0.25,
              "Ground-level VF spawn snaps cleanly to terrain");
    }

    // 18) Multi-instance pool (kMaxHelis = 16): simultaneous spawn, isolated paint, despawn & slot reuse
    {
        qh_pool::HeliPool pool;
        pool.reset_all(qh::ControlLayout::DualHand);
        for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
            const uint32_t uid = (i << 24) | (i + 1u);
            const double pos[3] = {static_cast<double>(i) * 20.0, 10.02, 0.0};
            check(pool.on_vf_spawn(uid, pos, 0.1f * static_cast<float>(i), qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
                  "Spawn helicopter into 16-slot co-op pool");
        }
        check(pool.active_count() == qh_pool::kMaxHelis, "All 16 helicopters active simultaneously");
        const double extra_pos[3] = {500.0, 10.02, 0.0};
        check(pool.on_vf_spawn(0x0F0000FFu, extra_pos, 0.0f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 0u,
              "17th spawn rejected cleanly when pool full");

        // Paint only slot 3 blue; verify slot 0 and slot 7 stay untouched
        const uint32_t uid3 = (3u << 24) | 4u;
        const uint32_t uid7 = (7u << 24) | 8u;
        pool.on_vf_paint(uid3, 0u, {0.12f, 0.38f, 0.84f});
        check(pool.slots[pool.find_by_uid(uid3)].vf_paint_active[0], "Slot 3 paint active");
        check(!pool.slots[pool.find_by_uid((0u << 24) | 1u)].vf_paint_active[0], "Slot 0 paint isolated");
        check(!pool.slots[pool.find_by_uid(uid7)].vf_paint_active[0], "Slot 7 paint isolated");

        // Nearest lookup selects closest heli
        int32_t near_idx = pool.update_nearest(141.0, 10.0, 1.0); // nearest to i=7 (x=140)
        check(near_idx == pool.find_by_uid(uid7), "update_nearest selects closest helicopter in pool");

        // Despawn uid3 and verify slot reuse
        pool.on_vf_despawn(uid3, qh::ControlLayout::DualHand);
        check(pool.active_count() == qh_pool::kMaxHelis - 1u && pool.find_by_uid(uid3) < 0,
              "on_vf_despawn frees only targeted vf_uid");
        check(pool.on_vf_spawn(0x0A000077u, extra_pos, 0.0f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "Freed pool slot reused cleanly");
        check(pool.active_count() == qh_pool::kMaxHelis, "Pool back to 16 active after slot reuse");
    }

    // 19) Remote MP proxy helicopter: spinning rotors, blur disc telemetry, flags, shadow AGL & live audio!
    {
        qh_pool::HeliPool pool;
        pool.reset_all(qh::ControlLayout::DualHand);
        const uint32_t ruid = (2u << 24) | 11u;
        const double rpos[3] = {35.0, 26.0, -15.0};
        check(pool.on_vf_spawn(ruid, rpos, 0.4f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "Spawn remote proxy helicopter");

        DtVfExternalSimState rst{};
        rst.pos[0] = 35.0; rst.pos[1] = 26.0; rst.pos[2] = -15.0;
        qh::Mat3 tilt = qh::Mat3::rot_y(0.4f).mul(qh::Mat3::rot_x(-0.18f));
        qh_pool::basis_to_vf_row_major(tilt, rst.basis);
        rst.vel[0] = 0.0f; rst.vel[1] = 1.5f; rst.vel[2] = -18.0f;
        rst.rpm = 390.0f;
        rst.throttle = 0.68f;
        rst.external_load = 2.0f + 7.0f; // doors=1 | lights=2 | wipers=4
        rst.occupied = 1u;
        rst.spawned = 1u;
        rst.is_remote_proxy = 1u;
        pool.on_vf_sync(ruid, &rst, qh::ControlLayout::DualHand);

        auto& rs = pool.slots[pool.find_by_uid(ruid)];
        check(rs.is_remote_proxy && rs.remote_occupied, "Slot flagged as occupied remote proxy");
        const float phase0 = rs.heli.main_rotor_phase;
        const float tail0 = rs.heli.tail_rotor_phase;
        for (int f = 0; f < 30; ++f) {
            rs.heli.step_remote_proxy(1.0f / 60.0f, rs.remote_occupied, flat_terrain, nullptr);
        }
        check(rs.heli.main_rotor_phase != phase0 && rs.heli.tail_rotor_phase != tail0,
              "Remote proxy advances main & tail rotor phases continuously");
        check(rs.heli.rotor_nr > 0.95f && rs.heli.turbine_n2 > 0.90f && rs.heli.blade_slap > 0.1f,
              "Remote proxy updates rotor_nr, turbine_n2, and blade_slap");
        check(rs.heli.door_frac > 0.4f && rs.heli.landing_lights && rs.heli.wipers_on && rs.heli.wiper_sweep > 0.05f,
              "Remote proxy animates synced doors, lights, and wipers");
        check(std::fabs(rs.heli.altitude_agl - 16.0f) < 0.5f && !rs.heli.grounded,
              "Remote proxy updates altitude_agl for scaled contact shadow");
        check(rs.heli.pitch_rad < -0.10f, "Remote proxy extract_angles populates pitch/roll");

        // Verify remote proxy produces live non-zero spatial audio!
        qh_audio::HeliAudioMixer rmix;
        rmix.thump_ext.clip = mixer.thump_ext.clip;
        rmix.sync_aux_clips();
        qh_audio::PoolAudioSource rsrc[1] = {{&rs.heli, rs.temporal_owner_id(0u)}};
        qh_audio::Listener3D lst{{25.0, 26.0, -15.0}, {0.0f, 0.0f, 0.0f}, 0.0f};
        rmix.update_pool(rsrc, 1u, lst, false, 0.70f);
        check(rmix.has_any_pool_output(), "Remote proxy triggers active spatial audio output");
        int16_t spcm[960]{}; // 480 stereo frames
        rmix.render_pcm16_stereo(spcm, 480u);
        int rpk = 0;
        for (int16_t v : spcm) rpk = std::max(rpk, std::abs(static_cast<int>(v)));
        check(rpk > 80, "Remote proxy renders live non-zero stereo rotor audio");
    }

    // 20) Co-pilot seat (seat_idx == 1), seat selection, IK grips, passenger lock, and on_vf_seat Jolt toggle
    {
        qh_pool::HeliPool pool;
        pool.reset_all(qh::ControlLayout::DualHand);
        const uint32_t uid = 0x00000055u;
        const double p[3] = {0.0, 10.0, 0.0};
        pool.on_vf_spawn(uid, p, 0.0f, qh::ControlLayout::DualHand, flat_terrain, nullptr);
        auto& s = pool.slots[pool.find_by_uid(uid)];

        // Seat picker respects door side and pilot occupancy
        check(s.heli.pick_board_seat({-2.0, 10.0, -0.5}, false) == 0, "Approaching left door picks Pilot seat 0");
        check(s.heli.pick_board_seat({ 2.0, 10.0, -0.5}, false) == 1, "Approaching right door picks Co-Pilot seat 1");
        check(s.heli.pick_board_seat({-2.0, 10.0, -0.5}, true)  == 1, "Occupied pilot seat forces Co-Pilot seat 1");

        // Remote player (slot 2) boards Pilot seat 0 -> local (slot 0) Jolt toggle untouched (0)
        int8_t jtog = 99;
        pool.on_vf_seat(uid, 0u, 2, 0, jtog);
        check(jtog == 0 && !s.heli.occupied && s.seat_occupants[0] == 2, "Remote pilot boarding does not toggle local Jolt");

        // Local player (slot 0) boards Co-Pilot seat 1 -> Jolt disabled (-1), passenger flight lock active
        pool.on_vf_seat(uid, 1u, 0, 0, jtog);
        check(jtog == -1 && s.heli.occupied && s.heli.local_seat == 1 && s.heli.controls_locked_passenger,
              "Local co-pilot entry disables Jolt (-1) and locks controls while pilot is present");

        // Co-pilot cab camera eye is on starboard side (+0.44m) vs pilot (-0.44m)
        const qh::Vec3 eye_p = qh::HeliState::cab_eye_local_pos(0);
        const qh::Vec3 eye_c = qh::HeliState::cab_eye_local_pos(1);
        check(eye_p.x < -0.3f && eye_c.x > 0.3f, "Pilot (-X) and Co-Pilot (+X) cab eye positions mirrored cleanly");

        // Co-pilot IK grips target co-pilot cyclic (+0.44m) & co-pilot pedals (+X)
        qh::Vec3 lh{}, rh{}, lf{}, rf{};
        s.heli.compute_control_grips(lh, rh, lf, rf, 1);
        check(rh.x > 0.35f && lf.x > 0.20f && rf.x > 0.45f,
              "Co-pilot IK grips bind to PART_COPILOT_CYCLIC and PART_COPEDAL_LEFT/RIGHT");

        // Remote pilot exits seat 0 -> local co-pilot regains dual flight controls automatically!
        pool.on_vf_seat(uid, 0u, -1, 0, jtog);
        check(jtog == 0 && s.heli.occupied && !s.heli.controls_locked_passenger,
              "Pilot exit unlocks dual flight controls for seated co-pilot");

        // Local co-pilot exits seat 1 -> Jolt re-enabled (+1)
        pool.on_vf_seat(uid, 1u, -1, 0, jtog);
        check(jtog == +1 && !s.heli.occupied && pool.occupied_slot < 0,
              "Local co-pilot exit re-enables avatar Jolt (+1)");
    }

    // 21) Fuel exhaustion (0%) -> turbine flameout autorotation -> ground refueling & re-ignition
    {
        qh::HeliState fh;
        fh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        fh.occupied = true;
        fh.turbine_running = true;
        fh.prev_turbine_running = true;
        fh.turbine_n2 = 1.0f;
        fh.rotor_nr = 1.0f;
        fh.pos.y = 45.0; // Airborne at 35m AGL
        fh.grounded = false;
        fh.was_grounded = false;
        fh.collective = 0.65f;
        fh.fuel_pct = 0.008f; // ~0.7 seconds of fuel remaining

        bool saw_stop = false;
        int stop_triggers = 0;
        for (int i = 0; i < 120; ++i) {
            fh.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
            if (fh.trig_sound_stop) { saw_stop = true; ++stop_triggers; }
        }
        check(fh.fuel_pct == 0.0f && fh.fuel_exhausted && !fh.turbine_running,
              "Fuel drains to exact 0.0% and triggers turbine flameout");
        check(saw_stop && stop_triggers == 1, "Flameout fires trig_sound_stop exactly once");

        // Trying to ignite with 0% fuel must stay blocked
        qh::ControlSnapshot ign{};
        ign.trig_ignition = true;
        fh.step(1.0f / 60.0f, ign, flat_terrain, nullptr);
        check(!fh.turbine_running, "Ignition blocked while fuel_pct == 0%");

        // Cannot refuel mid-air
        qh::ControlSnapshot refuel_in{};
        refuel_in.act_refuel = true;
        fh.step(1.0f / 60.0f, refuel_in, flat_terrain, nullptr);
        check(!fh.refueling && fh.fuel_pct == 0.0f, "Mid-air refueling rejected");

        // Landed autorotation -> settle on ground -> hold ActRefuel -> fills tank and allows re-ignition
        fh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        fh.occupied = true;
        fh.fuel_pct = 0.0f;
        fh.fuel_exhausted = true;
        fh.turbine_running = false;
        fh.turbine_n2 = 0.0f;
        fh.rotor_nr = 0.0f;
        for (int i = 0; i < 120; ++i) fh.step(1.0f / 60.0f, refuel_in, flat_terrain, nullptr);
        check(fh.refueling && fh.fuel_pct > 30.0f && !fh.fuel_exhausted,
              "Grounded ActRefuel refills tank smoothly and clears fuel_exhausted");
        fh.step(1.0f / 60.0f, ign, flat_terrain, nullptr);
        check(fh.turbine_running, "Turbine re-ignites cleanly after refueling");
    }

    // 22) World obstacle & rotor-strike collision feedback (terrain cliff + Jolt obstacle raycast -> bounce, NR droop, autorotation)
    {
        qh::HeliState sh;
        sh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        sh.occupied = true;
        sh.turbine_running = true;
        sh.prev_turbine_running = true;
        sh.turbine_n2 = 1.0f;
        sh.rotor_nr = 1.0f;
        sh.pos.y = 22.0;
        sh.grounded = false;
        sh.was_grounded = false;
        sh.vel = {0.0f, 0.0f, -12.0f}; // Flying forward toward a solid wall at z = -3.0

        auto wall_obstacle = [](const qh::Vec3d& origin, const qh::Vec3& dir, float max_dist, void*) -> qh::ObstacleHit {
            // Vertical wall plane at z = -3.0 with normal (0, 0, +1)
            if (dir.z < -0.05f && origin.z > -3.0) {
                const float t = static_cast<float>((-3.0 - origin.z) / static_cast<double>(dir.z));
                if (t >= 0.0f && t <= max_dist) {
                    return {true, t / max_dist, {0.0f, 0.0f, 1.0f}};
                }
            }
            return {};
        };

        bool saw_strike_sound = false;
        const float nr_before = sh.rotor_nr;
        for (int i = 0; i < 8; ++i) {
            sh.step(1.0f / 60.0f, idle, flat_terrain, nullptr, wall_obstacle, nullptr);
            if (sh.trig_sound_strike) saw_strike_sound = true;
        }
        check(saw_strike_sound && sh.rotor_strike_timer > 0.0f,
              "Rotor/obstacle strike triggers audio & HUD warning");
        check(sh.rotor_nr < nr_before - 0.08f, "Rotor strike induces transient NR droop");
        check(sh.vel.z > -10.0f, "Obstacle strike deflects velocity away from solid wall");

        // Severe repeated inner-disc strike forces turbine cutoff into emergency autorotation
        for (int i = 0; i < 60 && sh.turbine_running; ++i) {
            sh.pos.z = -1.2; // Deep inside wall clearance
            sh.vel.z = -14.0f;
            sh.step(1.0f / 60.0f, idle, flat_terrain, nullptr, wall_obstacle, nullptr);
        }
        check(!sh.turbine_running && sh.rotor_damage >= 0.5f,
              "Severe rotor strike cuts turbine into emergency autorotation");
    }

    // 23) Stereo 3D equal-power panning (left/right/cab centered), bounded Doppler & multi-heli pool prioritization
    {
        qh_audio::HeliAudioMixer smix;
        smix.thump_ext.clip = mixer.thump_ext.clip;
        smix.thump_cab.clip = mixer.thump_ext.clip;
        smix.sync_aux_clips();

        qh::HeliState ah;
        ah.spawned = true;
        ah.occupied = false;
        ah.cab_camera = false;
        ah.turbine_running = true;
        ah.turbine_n2 = 1.0f;
        ah.rotor_nr = 1.0f;
        ah.collective = 0.65f;
        ah.torque_pct = 70.0f;

        auto measure_lr = [&](const qh::HeliState& st, const qh_audio::Listener3D& lst, double& rms_l, double& rms_r) {
            qh_audio::PoolAudioSource src[1] = {{&st, 100u}};
            smix.update_pool(src, 1u, lst, false, 0.70f);
            std::vector<int16_t> buf(4800 * 2);
            smix.render_pcm16_stereo(buf.data(), 1024u); // settle ramps
            smix.render_pcm16_stereo(buf.data(), 4800u);
            double sl = 0.0, sr = 0.0;
            for (size_t i = 0; i < 4800u; ++i) {
                double vl = static_cast<double>(buf[i * 2u]) / 32768.0;
                double vr = static_cast<double>(buf[i * 2u + 1u]) / 32768.0;
                sl += vl * vl;
                sr += vr * vr;
            }
            rms_l = std::sqrt(sl / 4800.0);
            rms_r = std::sqrt(sr / 4800.0);
        };

        // Listener facing -Z (cam_yaw = 0): right is +X, left is -X
        qh_audio::Listener3D lst_origin{{0.0, 10.0, 0.0}, {0.0f, 0.0f, 0.0f}, 0.0f};
        ah.pos = {15.0, 10.0, 0.0}; // Directly to listener's RIGHT
        double rl = 0.0, rr = 0.0;
        measure_lr(ah, lst_origin, rl, rr);
        check(rr > rl * 1.6 && rr > 1e-4, "Helicopter on right pans strongly to right stereo channel");

        ah.pos = {-15.0, 10.0, 0.0}; // Directly to listener's LEFT
        measure_lr(ah, lst_origin, rl, rr);
        check(rl > rr * 1.6 && rl > 1e-4, "Helicopter on left pans strongly to left stereo channel");

        // 1st-person cab audio stays centered in both ears
        qh::HeliState cab_st = ah;
        cab_st.occupied = true;
        cab_st.cab_camera = true;
        measure_lr(cab_st, lst_origin, rl, rr);
        check(std::fabs(rl - rr) <= 0.05 * std::max(rl, rr) && rl > 1e-4,
              "1st-person cab audio stays centered in stereo");

        // Doppler: approaching > 1.0, receding < 1.0, strictly bounded within [0.86, 1.16]
        qh::HeliState fast_h = ah;
        fast_h.pos = {0.0, 10.0, -40.0};
        fast_h.vel = {0.0f, 0.0f, 30.0f}; // Approaching origin at 30 m/s
        auto sp_app = qh_audio::compute_spatial_params(fast_h, lst_origin);
        fast_h.vel = {0.0f, 0.0f, -30.0f}; // Receding at 30 m/s
        auto sp_rec = qh_audio::compute_spatial_params(fast_h, lst_origin);
        fast_h.vel = {0.0f, 0.0f, 250.0f}; // Extreme speed clamp test
        auto sp_hi = qh_audio::compute_spatial_params(fast_h, lst_origin);
        fast_h.vel = {0.0f, 0.0f, -250.0f};
        auto sp_lo = qh_audio::compute_spatial_params(fast_h, lst_origin);
        check(sp_app.doppler > 1.04f && sp_rec.doppler < 0.96f,
              "Doppler shifts pitch up on approach and down on recede");
        check(sp_hi.doppler <= 1.1601f && sp_lo.doppler >= 0.8599f,
              "Doppler stays safely bounded within [0.86, 1.16]");

        // Multi-heli pool mixes up to kMaxSources (4) prioritized by nearest distance
        qh::HeliState fleet[6]{};
        qh_audio::PoolAudioSource fleet_src[6]{};
        const double dists[6] = {90.0, 12.0, 160.0, 8.0, 22.0, 18.0};
        for (int i = 0; i < 6; ++i) {
            fleet[i] = ah;
            fleet[i].pos = {dists[i], 10.0, 0.0};
            fleet_src[i] = {&fleet[i], static_cast<uint32_t>(10 + i)};
        }
        smix.update_pool(fleet_src, 6u, lst_origin, false, 0.70f);
        uint32_t live_voices = smix.primary_active ? 1u : 0u;
        for (uint32_t ai = 0; ai < qh_audio::HeliAudioMixer::kMaxSources - 1u; ++ai) {
            if (smix.aux[ai].active) ++live_voices;
        }
        check(live_voices == qh_audio::HeliAudioMixer::kMaxSources,
              "Pool mixer caps simultaneous voices at kMaxSources=4");
        // Closest 4 are indices 3 (8m), 1 (12m), 5 (18m), 4 (22m) -> primary voice must be index 3 (source_id 13)
        check(smix.primary_source_id == 13u, "Pool mixer assigns primary rich voice to closest helicopter");
    }

    // 24) Standalone sidecar persistence round-trip (pos, 3D attitude, fuel, doors/lights/wipers, paint + tamper rejection)
    {
        qh_pool::HeliSlot src{};
        src.reset(qh::ControlLayout::DualHand);
        src.active = true;
        src.heli.restore_pose(
            {412.5, 62.25, -188.75},
            qh::Mat3::rot_y(1.1f).mul(qh::Mat3::rot_x(-0.22f)).mul(qh::Mat3::rot_z(0.18f)),
            flat_terrain, nullptr);
        src.heli.fuel_pct = 43.5f;
        src.heli.doors_open = true;
        src.heli.landing_lights = true;
        src.heli.wipers_on = true;
        src.vf_paint[0] = {0.15f, 0.45f, 0.85f};
        src.vf_paint_active[0] = true;
        src.vf_paint[3] = {0.92f, 0.80f, 0.10f};
        src.vf_paint_active[3] = true;

        uint8_t blob[128]{};
        const uint32_t site_hash = 0xCAFEBABEu;
        const size_t nbytes = qh_pool::serialize_standalone_save(site_hash, src, blob, sizeof(blob));
        check(nbytes == sizeof(qh_pool::StandaloneSaveRecord), "Standalone save emits exact record size");

        qh_pool::HeliSlot dst{};
        dst.reset(qh::ControlLayout::DualHand);
        check(qh_pool::deserialize_standalone_save(blob, nbytes, site_hash, dst, qh::ControlLayout::DualHand, flat_terrain, nullptr),
              "Standalone sidecar loads cleanly with matching site hash");
        check(dst.active && dst.heli.spawned, "Restored standalone slot active & spawned");
        check(std::fabs(dst.heli.pos.x - 412.5) < 1e-4 &&
              std::fabs(dst.heli.pos.y - 62.25) < 1e-4 &&
              std::fabs(dst.heli.pos.z - (-188.75)) < 1e-4,
              "Restored standalone position exact (incl. elevated altitude)");
        check(std::fabs(dst.heli.basis.c1.x - src.heli.basis.c1.x) < 1e-3f &&
              std::fabs(dst.heli.basis.c1.z - src.heli.basis.c1.z) < 1e-3f,
              "Restored standalone 3D attitude preserved");
        check(std::fabs(dst.heli.fuel_pct - 43.5f) < 1e-3f, "Restored standalone fuel_pct preserved");
        check(dst.heli.doors_open && dst.heli.landing_lights && dst.heli.wipers_on,
              "Restored standalone doors, lights & wipers preserved");
        check(dst.vf_paint_active[0] && dst.vf_paint_active[3] && !dst.vf_paint_active[1],
              "Restored standalone paint mask preserved");

        // Wrong site_hash or corrupted byte must reject cleanly
        qh_pool::HeliSlot bad{};
        check(!qh_pool::deserialize_standalone_save(blob, nbytes, 0xDEADBEEFu, bad, qh::ControlLayout::DualHand, flat_terrain, nullptr),
              "Mismatched site_hash rejected");
        blob[nbytes - 1u] ^= 0xFFu;
        check(!qh_pool::deserialize_standalone_save(blob, nbytes, site_hash, bad, qh::ControlLayout::DualHand, flat_terrain, nullptr),
              "Corrupted checksum rejected");
    }

    // 25) dt.temporal_mv v1 draw submission descriptor builder verification
    {
        qh_mesh::ChunkDesc ch{};
        ch.part_id = qh_mesh::PART_MAIN_ROTOR;
        ch.bucket = qh_mesh::BUCKET_OPAQUE;
        ch.first_index = 1200u;
        ch.index_count = 3600u;
        qh_gpu::PartVS vs{};
        vs.mvp[0] = 1.5f; vs.mvp[15] = 1.0f;
        vs.model[0] = 1.0f; vs.model[5] = 1.0f; vs.model[10] = 1.0f;
        const double anchor[3] = {100.0, 25.0, -40.0};
        void* fake_vb = reinterpret_cast<void*>(0x1000);
        void* fake_ib = reinterpret_cast<void*>(0x2000);
        DtTemporalRigidDraw td = qh_gpu::HeliRenderer::build_temporal_rigid_draw(
            fake_vb, fake_ib, ch, 7u, 0x51480003u, vs, anchor);
        check(td.vertex_buffer == fake_vb && td.index_buffer == fake_ib, "Temporal MV buffers match");
        check(td.vertex_stride == 32u && td.index_size == 1u, "Temporal MV uses 32B vertex stride & 32-bit indices");
        check(td.index_count == 3600u && td.first_index == 1200u && td.owner_id == 0x51480003u,
              "Temporal MV chunk range & stable owner_id match");
        check(td.part_id == ((static_cast<uint32_t>(qh_mesh::PART_MAIN_ROTOR) << 8) | 7u),
              "Temporal MV part_id uniquely encodes part + chunk");
        check(std::fabs(td.mvp[0] - 1.5f) < 1e-6f && std::fabs(td.anchor[1] - 25.0) < 1e-6,
              "Temporal MV copies camera-relative MVP and double world anchor");
    }

    // 26) Opt-in auto_spawn TOML/env resolution, async asset worker staging/adoption/cancel & 16p avatar safety
    {
        // A) Default auto_spawn == false, TOML round-trip & DT_QH400_AUTO_SPAWN override
        qh::HeliBindings b{};
        b.reset_all(qh::ControlLayout::DualHand);
        check(!b.auto_spawn, "auto_spawn defaults to false");
        b.auto_spawn = true;
        char tbuf[4096]{};
        const size_t tlen = b.write_toml(tbuf, sizeof(tbuf));
        qh::HeliBindings rt{};
        rt.load_from_toml(tbuf, tlen);
        check(rt.auto_spawn, "auto_spawn = true round-trips cleanly through settings.qh400.toml");
        check(qh_assets::resolve_auto_spawn_flag(false, nullptr) == false, "env unset preserves false");
        check(qh_assets::resolve_auto_spawn_flag(true, "") == true, "env empty preserves true");
        check(qh_assets::resolve_auto_spawn_flag(false, "1") == true, "DT_QH400_AUTO_SPAWN=1 overrides false");
        check(qh_assets::resolve_auto_spawn_flag(false, "true") == true, "DT_QH400_AUTO_SPAWN=true overrides false");
        check(qh_assets::resolve_auto_spawn_flag(true, "0") == false, "DT_QH400_AUTO_SPAWN=0 overrides true");
        check(qh_assets::resolve_auto_spawn_flag(true, "off") == false, "DT_QH400_AUTO_SPAWN=off overrides true");

        // B) Multithreaded async loader staging + main-thread adoption + leak-free ownership transfer
        struct FakeIoCtx {
            std::atomic<int> allocs{0};
            std::atomic<int> frees{0};
            bool fail_all = false;
        } io_ctx{};

        auto fake_read = +[](const char* path, size_t& out_size, void* ctx_ptr) -> void* {
            auto* ctx = static_cast<FakeIoCtx*>(ctx_ptr);
            out_size = 0u;
            if (ctx->fail_all || !path) return nullptr;
            if (std::strstr(path, ".qh4m") != nullptr) {
                const size_t total = sizeof(qh_mesh::FileHeader)
                    + sizeof(qh_mesh::PartDesc)
                    + sizeof(qh_mesh::ChunkDesc)
                    + 3u * sizeof(qh_mesh::Vertex32)
                    + 3u * sizeof(uint32_t);
                auto* buf = static_cast<uint8_t*>(std::calloc(1u, total));
                auto* hdr = reinterpret_cast<qh_mesh::FileHeader*>(buf);
                hdr->magic = qh_mesh::kMagic;
                hdr->version = qh_mesh::kVersion;
                hdr->part_count = 1u;
                hdr->chunk_count = 1u;
                hdr->vertex_count = 3u;
                hdr->index_count = 3u;
                auto* part = reinterpret_cast<qh_mesh::PartDesc*>(buf + sizeof(qh_mesh::FileHeader));
                part->parent_id = -1;
                auto* ch = reinterpret_cast<qh_mesh::ChunkDesc*>(part + 1);
                ch->part_id = 0u;
                ch->bucket = qh_mesh::BUCKET_OPAQUE;
                ch->first_index = 0u;
                ch->index_count = 3u;
                auto* idx = reinterpret_cast<uint32_t*>(
                    buf + sizeof(qh_mesh::FileHeader) + sizeof(qh_mesh::PartDesc)
                    + sizeof(qh_mesh::ChunkDesc) + 3u * sizeof(qh_mesh::Vertex32));
                idx[0] = 0u; idx[1] = 1u; idx[2] = 2u;
                out_size = total;
                ctx->allocs.fetch_add(1, std::memory_order_acq_rel);
                return buf;
            }
            if (std::strstr(path, ".wav") != nullptr) {
                // Minimal valid 48 kHz mono PCM16 WAV (8 samples = 16 PCM bytes)
                const uint32_t data_bytes = 16u;
                const size_t total = 44u + data_bytes;
                auto* buf = static_cast<uint8_t*>(std::calloc(1u, total));
                std::memcpy(buf + 0, "RIFF", 4);
                uint32_t riff_sz = static_cast<uint32_t>(total - 8u);
                std::memcpy(buf + 4, &riff_sz, 4);
                std::memcpy(buf + 8, "WAVEfmt ", 8);
                uint32_t fmt_sz = 16u; uint16_t fmt = 1u, chs = 1u, align = 2u, bits = 16u;
                uint32_t sr = 48000u, br = 48000u * 2u;
                std::memcpy(buf + 16, &fmt_sz, 4);
                std::memcpy(buf + 20, &fmt, 2);
                std::memcpy(buf + 22, &chs, 2);
                std::memcpy(buf + 24, &sr, 4);
                std::memcpy(buf + 28, &br, 4);
                std::memcpy(buf + 32, &align, 2);
                std::memcpy(buf + 34, &bits, 2);
                std::memcpy(buf + 36, "data", 4);
                std::memcpy(buf + 40, &data_bytes, 4);
                out_size = total;
                ctx->allocs.fetch_add(1, std::memory_order_acq_rel);
                return buf;
            }
            return nullptr;
        };
        auto fake_free = +[](void* ptr, void* ctx_ptr) {
            if (!ptr) return;
            std::free(ptr);
            static_cast<FakeIoCtx*>(ctx_ptr)->frees.fetch_add(1, std::memory_order_acq_rel);
        };

        static qh_assets::AsyncAssetLoader loader{};
        static char scratch[512]{};
        static qh_gpu::MeshCpuData dst_mesh{};
        static qh_audio::HeliAudioMixer dst_audio{};
        loader = qh_assets::AsyncAssetLoader{};
        qh_assets::clear_mesh_cpu_data(dst_mesh);
        dst_audio = qh_audio::HeliAudioMixer{};

        check(loader.load_state() == qh_assets::AssetLoadState::Unloaded, "Async loader starts Unloaded");
        check(loader.begin_loading(), "First begin_loading transitions Unloaded -> Loading");
        check(!loader.begin_loading(), "Duplicate begin_loading rejected");
        check(loader.load_state() == qh_assets::AssetLoadState::Loading, "Async loader in Loading state");

        std::thread worker([&]() {
            loader.worker_run("C:\\mods\\qh400", fake_read, fake_free, &io_ctx, scratch, sizeof(scratch));
        });
        worker.join();
        check(loader.load_state() == qh_assets::AssetLoadState::Staged, "Worker finishes in Staged state");

        void* owned[16]{};
        size_t owned_n = 0u;
        bool mesh_ok = false;
        uint32_t wav_n = 0u;
        check(loader.adopt_on_main(dst_mesh, dst_audio, owned, owned_n, 16u, &mesh_ok, &wav_n),
              "Main thread adopts staged QH-400 mesh + 10 WAVs cleanly");
        check(loader.is_ready() && mesh_ok && dst_mesh.loaded && wav_n == 10u && owned_n == 11u,
              "Adopted mesh & all 10 WAV allocations transferred to main thread");
        check(dst_audio.thump_ext.clip.count == 8u && dst_audio.touch_shot.clip.count == 8u,
              "Adopted mono WAV clip sample counts intact");
        for (size_t i = 0u; i < owned_n; ++i) fake_free(owned[i], &io_ctx);
        check(io_ctx.allocs.load() == io_ctx.frees.load(), "Zero memory leaks after async adopt & free");

        // C) Cancellation path frees everything cleanly and transitions to Failed
        loader = qh_assets::AsyncAssetLoader{};
        check(loader.begin_loading(), "Cancel test begin_loading");
        loader.request_cancel();
        loader.worker_run("C:\\mods\\qh400", fake_read, fake_free, &io_ctx, scratch, sizeof(scratch));
        check(loader.load_state() == qh_assets::AssetLoadState::Failed, "Cancelled load transitions to Failed");
        check(io_ctx.allocs.load() == io_ctx.frees.load(), "Zero memory leaks on cancelled async load");

        // D) 16-player canonical pointer / std::deque avatar safety hardening
        constexpr uint32_t kStride = 0x6F80u;
        struct FakeDeque {
            void** map;
            size_t map_size;
            uintptr_t s_cur, s_first, s_last;
            void** s_node;
            uintptr_t f_cur, f_first, f_last;
            void** f_node;
        };
        struct FakeWorld {
            uint64_t pad0;
            FakeDeque* walker_pool;
            int32_t* slot_beg;
            int32_t* slot_end;
            size_t first_walker;
            int32_t local_slot;
        };
        const qh_assets::AvatarLookupOffsets off{
            static_cast<uint32_t>(offsetof(FakeWorld, walker_pool)),
            static_cast<uint32_t>(offsetof(FakeWorld, slot_beg)),
            static_cast<uint32_t>(offsetof(FakeWorld, first_walker)),
            static_cast<uint32_t>(offsetof(FakeWorld, local_slot)),
            kStride,
        };
        std::vector<std::vector<uint8_t>> nodes(17u, std::vector<uint8_t>(kStride, 0u));
        std::vector<void*> map(20u, nullptr);
        for (size_t i = 0u; i < 17u; ++i) map[1u + i] = nodes[i].data();
        FakeDeque dq{
            map.data(), map.size(),
            reinterpret_cast<uintptr_t>(nodes[0].data()), reinterpret_cast<uintptr_t>(nodes[0].data()),
            reinterpret_cast<uintptr_t>(nodes[0].data()) + kStride, &map[1],
            reinterpret_cast<uintptr_t>(nodes[16].data()), reinterpret_cast<uintptr_t>(nodes[16].data()),
            reinterpret_cast<uintptr_t>(nodes[16].data()) + kStride, &map[1 + 16],
        };
        std::vector<int32_t> slot_tbl(22u, -1);
        for (int32_t p = 0; p < 16; ++p) slot_tbl[6u + static_cast<size_t>(p)] = p;
        FakeWorld fw{0u, &dq, slot_tbl.data(), slot_tbl.data() + slot_tbl.size(), 6u, 15};
        check(qh_assets::safe_find_local_avatar(&fw, off) == nodes[15].data(), "16p slot 15 avatar lookup succeeds");
        FakeWorld bad = fw;
        bad.walker_pool = reinterpret_cast<FakeDeque*>(static_cast<uintptr_t>(0x6u));
        check(qh_assets::safe_find_local_avatar(&bad, off) == nullptr, "Corrupt 0x6 walker_pool rejected cleanly");
        bad = fw;
        bad.first_walker = 22u;
        check(qh_assets::safe_find_local_avatar(&bad, off) == nullptr, "Out-of-bounds first_walker rejected cleanly");
    }

    // 25) Verified PoseSeatedAvatar DtSeatPoseOut (0x3F8) + seat-local float DtIkTarget (0xE0) ABI & 81-point reach
    {
        auto det3 = [](const float r0[4], const float r1[4], const float f[4]) -> float {
            return r0[0] * (r1[1] * f[2] - r1[2] * f[1])
                 - r0[1] * (r1[0] * f[2] - r1[2] * f[0])
                 + r0[2] * (r1[0] * f[1] - r1[1] * f[0]);
        };
        auto dist3 = [](const float a[4], const qh::Vec3& b) -> float {
            const float dx = a[0] - b.x, dy = a[1] - b.y, dz = a[2] - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        };
        qh::HeliState ph{};
        ph.place_on_pad(100.0, -50.0, 0.7f, flat_terrain, nullptr);
        for (int32_t seat = 0; seat <= 1; ++seat) {
            for (float cp : {-1.0f, 0.0f, 1.0f}) {
                for (float cr : {-1.0f, 0.0f, 1.0f}) {
                    for (float col : {0.0f, 0.5f, 1.0f}) {
                        for (float ped : {-1.0f, 0.0f, 1.0f}) {
                            ph.cyclic_pitch = cp;
                            ph.cyclic_roll = cr;
                            ph.collective = col;
                            ph.pedal_cmd = ped;
                            qh_pose::DtSeatPoseOut out{};
                            qh_pose::build_heli_seat_pose(ph, seat, out);
                            check(std::fabs(det3(out.r0, out.r1, out.fwd) - 1.0f) < 1e-4f, "QH-400 seat basis det == +1");
                            check(std::strcmp(out.seat_clip, "Drive_Truck") == 0, "QH-400 uses valid Drive_Truck clip");
                            check(std::fabs(out.seat_pelvis_offset[1] - qh_pose::drive_truck_bones::kHips.y) < 1e-4f, "QH-400 sets seat_pelvis_offset");
                            check(out.left_hand.bar_grip_direct_mode == 1u && out.right_hand.bar_grip_direct_mode == 1u, "QH-400 enables bar grip mode");
                            check(out.left_foot.target_pos[0] > out.right_foot.target_pos[0], "QH-400 feet do not cross in +X left seat frame");
                            check(dist3(out.left_hand.target_pos, qh_pose::drive_truck_bones::kLeftShoulder) < 0.46f, "QH-400 collective within left arm base reach");
                            check(dist3(out.right_hand.target_pos, qh_pose::drive_truck_bones::kRightShoulder) < 0.545f, "QH-400 cyclic within right arm extended reach");
                        }
                    }
                }
            }
        }
    }

    // 26) Stock fixed-tick World::step + engine render_interp_alpha lockstep & zero high-speed chase camera shudder
    {
        qh::HeliState lh{};
        lh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        lh.occupied = true;
        lh.turbine_running = true;
        lh.turbine_n2 = 1.0f;
        lh.rotor_nr = 1.0f;
        lh.collective = 0.68f;
        lh.pos.y = 80.0;
        lh.grounded = false;
        lh.was_grounded = false;

        qh::ControlSnapshot cruise_in{};
        cruise_in.k_up = true;    // Pitch nose forward to build fast forward airspeed
        cruise_in.k_right = true; // Bank right into coordinated turn

        constexpr double kFixedDt = 1.0 / 60.0;
        for (int t = 0; t < 180; ++t) {
            lh.snapshot_prev();
            lh.step(static_cast<float>(kFixedDt), cruise_in, flat_terrain, nullptr);
        }
        check(lh.horizontal_speed > 10.0f, "QH-400 reaches brisk cruise speed for lockstep test");

        qh_pose::DtSeatPoseOut prev_av{}, curr_av{};
        qh_pose::build_heli_seat_pose(lh, 0, prev_av);
        lh.snapshot_prev();
        lh.step(static_cast<float>(kFixedDt), cruise_in, flat_terrain, nullptr);
        qh_pose::build_heli_seat_pose(lh, 0, curr_av);

        double accum = 0.0;
        float max_pilot_drift_m = 0.0f;
        for (int frame = 0; frame < 240; ++frame) {
            const double fdt = (frame % 3 == 0) ? 0.0055 : ((frame % 3 == 1) ? 0.0145 : 0.0082);
            accum += fdt;
            while (accum >= kFixedDt) {
                accum -= kFixedDt;
                prev_av = curr_av;
                lh.snapshot_prev();
                lh.step(static_cast<float>(kFixedDt), cruise_in, flat_terrain, nullptr);
                qh_pose::build_heli_seat_pose(lh, 0, curr_av);
            }
            const float alpha = qh::clampf(static_cast<float>(accum / kFixedDt), 0.0f, 1.0f);
            lh.update_render_pose(alpha);

            // Simulate Dirt Town's World::interpolate_for_render (linear pos + SLERP rot) on seated pilot
            const qh::Vec3d av_p0{prev_av.seat_pos[0], prev_av.seat_pos[1], prev_av.seat_pos[2]};
            const qh::Vec3d av_p1{curr_av.seat_pos[0], curr_av.seat_pos[1], curr_av.seat_pos[2]};
            const qh::Vec3d av_pi = qh::lerp_vec3d(av_p0, av_p1, alpha);
            const qh::Mat3 m0{
                {prev_av.r0[0], prev_av.r0[1], prev_av.r0[2]},
                {prev_av.r1[0], prev_av.r1[1], prev_av.r1[2]},
                {prev_av.fwd[0], prev_av.fwd[1], prev_av.fwd[2]},
            };
            const qh::Mat3 m1{
                {curr_av.r0[0], curr_av.r0[1], curr_av.r0[2]},
                {curr_av.r1[0], curr_av.r1[1], curr_av.r1[2]},
                {curr_av.fwd[0], curr_av.fwd[1], curr_av.fwd[2]},
            };
            const qh::Mat3 av_ri = qh::mat3_slerp(m0, m1, alpha);
            const qh::Vec3 hips_off = av_ri.mul(qh_pose::drive_truck_bones::kHips);
            const qh::Vec3d pilot_hips_w{av_pi.x + hips_off.x, av_pi.y + hips_off.y, av_pi.z + hips_off.z};

            const qh::Vec3d seat_w = lh.display_local_to_world(qh::HeliState::seat_local_pos(0));
            const qh::Vec3 diff{
                static_cast<float>(pilot_hips_w.x - seat_w.x),
                static_cast<float>(pilot_hips_w.y - seat_w.y),
                static_cast<float>(pilot_hips_w.z - seat_w.z),
            };
            const float drift = qh::length(diff);
            if (drift > max_pilot_drift_m) max_pilot_drift_m = drift;
        }
        check(max_pilot_drift_m < 0.002f, "QH-400 fixed-tick + engine alpha keeps pilot within <2mm across jittered FPS");

        // High-speed straight cruise chase camera velocity feed-forward: zero steady-state lag/shudder
        qh::HeliState ch{};
        ch.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        ch.occupied = true;
        ch.pos = {0.0, 120.0, 0.0};
        ch.vel = {0.0f, 0.0f, -35.0f};
        ch.horizontal_speed = 35.0f;
        ch.snap_render_pose();
        double cpos[3]{};
        float cy = 0.0f, cp = 0.0f, cr = 0.0f, cf = 0.0f;
        ch.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, cpos, cy, cp, cr, cf);
        float min_d = 999.0f, max_d = 0.0f;
        for (int f = 0; f < 160; ++f) {
            const float fdt = (f % 2 == 0) ? 0.0045f : 0.0185f;
            ch.pos.z += static_cast<double>(ch.vel.z * fdt);
            ch.snap_render_pose();
            ch.compute_camera(fdt, flat_terrain, nullptr, cpos, cy, cp, cr, cf);
            const qh::Vec3d aim = ch.display_local_to_world({0.0f, 1.85f, 0.25f});
            const qh::Vec3 dv{
                static_cast<float>(cpos[0] - aim.x),
                static_cast<float>(cpos[1] - aim.y),
                static_cast<float>(cpos[2] - aim.z),
            };
            const float d = qh::length(dv);
            if (f > 20) {
                min_d = qh::minf(min_d, d);
                max_d = qh::maxf(max_d, d);
            }
        }
        check((max_d - min_d) < 0.005f, "QH-400 velocity-compensated chase camera has <5mm spread at 35 m/s under dt jitter");
        std::printf("  [sync] QH-400 pilot-to-seat drift=%.4f mm, 35 m/s chase spread=%.4f mm\n",
                    max_pilot_drift_m * 1000.0f, (max_d - min_d) * 1000.0f);
    }

    // 27) Interpolated 9-needle cockpit gauges, Turn Coord yaw/slip, night avionics gating & dash lamps
    {
        std::ifstream mf("assets/qh400_mesh.qh4m", std::ios::binary);
        if (!mf.is_open()) mf.open("mods/qh400-helicopter/assets/qh400_mesh.qh4m", std::ios::binary);
        std::vector<uint8_t> mbytes((std::istreambuf_iterator<char>(mf)), {});
        const auto* hdr = reinterpret_cast<const qh_mesh::FileHeader*>(mbytes.data());
        const auto* parts = reinterpret_cast<const qh_mesh::PartDesc*>(mbytes.data() + sizeof(qh_mesh::FileHeader));

        qh::HeliState gh{};
        gh.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        gh.pos.y = 20.0;
        gh.heading_rad = 0.0f;
        gh.airspeed = 10.0f;
        gh.climb_rate = -4.0f;
        gh.rotor_nr = 0.40f;
        gh.torque_pct = 20.0f;
        gh.fuel_pct = 30.0f;
        gh.itt_c = 320.0f;
        gh.ang_vel = {0.0f, 0.0f, 0.0f};
        gh.vel = {0.0f, 0.0f, 0.0f};
        gh.snapshot_prev();

        // Advance all 9 needle channels + yaw rate + lateral slip for tick T
        gh.pos.y = 21.5; // within <3m snap threshold
        gh.heading_rad = 0.35f;
        gh.airspeed = 45.0f;
        gh.climb_rate = 6.0f;
        gh.rotor_nr = 0.98f;
        gh.torque_pct = 88.0f;
        gh.fuel_pct = 80.0f;
        gh.itt_c = 710.0f;
        gh.ang_vel = {0.0f, -0.80f, 0.0f}; // Right yaw turn
        gh.vel = {3.6f, 0.0f, -15.0f};     // Right lateral sideslip

        qh::Mat3 r0[qh_mesh::kMaxParts]{}, rhalf[qh_mesh::kMaxParts]{}, r1[qh_mesh::kMaxParts]{};
        qh::Vec3 ptmp[qh_mesh::kMaxParts]{};
        gh.update_render_pose(0.0f);
        gh.compute_part_matrices(parts, hdr->part_count, r0, ptmp);
        gh.update_render_pose(0.5f);
        gh.compute_part_matrices(parts, hdr->part_count, rhalf, ptmp);
        const float mid_yaw_rate = gh.display_yaw_rate();
        const float mid_lat_slip = gh.display_lateral_slip();
        gh.update_render_pose(1.0f);
        gh.compute_part_matrices(parts, hdr->part_count, r1, ptmp);

        const uint32_t needles[9] = {
            qh_mesh::PART_NEEDLE_RPM, qh_mesh::PART_NEEDLE_SPEED, qh_mesh::PART_NEEDLE_ALT,
            qh_mesh::PART_NEEDLE_ALT100, qh_mesh::PART_NEEDLE_HDG, qh_mesh::PART_NEEDLE_VSI,
            qh_mesh::PART_NEEDLE_TRQ, qh_mesh::PART_NEEDLE_FUEL, qh_mesh::PART_NEEDLE_ITT,
        };
        auto rot_diff = [](const qh::Mat3& a, const qh::Mat3& b) -> float {
            return qh::length(a.c0 - b.c0) + qh::length(a.c1 - b.c1);
        };
        for (uint32_t nid : needles) {
            const float d01 = rot_diff(r0[nid], r1[nid]);
            const float d0m = rot_diff(r0[nid], rhalf[nid]);
            const float dm1 = rot_diff(rhalf[nid], r1[nid]);
            check(d01 > 0.005f && d0m > 0.001f && dm1 > 0.001f && d0m < d01 && dm1 < d01,
                  "All 9 cockpit 3D needles render-interpolate smoothly between T-1 and T");
        }
        check(std::fabs(mid_yaw_rate - (-0.40f)) < 0.02f && std::fabs(mid_lat_slip - 1.8f) < 0.05f,
              "Turn Coordinator yaw rate & lateral slip render-interpolate smoothly");

        // Turn Coordinator: banked with zero yaw rate & zero lateral slip -> centered airplane & slip ball
        qh::HeliState tc{};
        tc.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        tc.basis = qh::Mat3::rot_z(-0.45f);
        tc.extract_angles();
        tc.ang_vel = {0.0f, 0.0f, 0.0f};
        tc.vel = {0.0f, 0.0f, 0.0f};
        tc.pedal_cmd = 1.0f; // Must NOT synthetically move slip ball when lateral sideslip is zero!
        float tilt = 99.0f, slip = 99.0f;
        qh_gpu::compute_turn_coord_params(tc, tilt, slip);
        check(std::fabs(tilt) < 1e-4f && std::fabs(slip) < 1e-4f,
              "Turn Coordinator uses actual yaw rate & lateral slip (not bank_rad or synthetic pedal_cmd)");

        tc.basis = qh::Mat3::identity();
        tc.ang_vel = {0.0f, -0.70f, 0.0f}; // Right turn
        tc.vel = {3.0f, 0.0f, -12.0f};     // +3 m/s starboard slip
        qh_gpu::compute_turn_coord_params(tc, tilt, slip);
        check(tilt > 0.30f && slip > 0.45f && slip < 0.55f,
              "Turn Coordinator tilts right on right yaw rate and deflects slip ball with local_v.x");

        // Night avionics power gating & dash annunciators
        qh::HeliState cold{};
        cold.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        cold.occupied = true;
        cold.doors_open = false;
        for (int i = 0; i < 60; ++i) cold.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
        check(qh_gpu::compute_avionics_power(cold) < 0.01f && cold.dome_level < 0.01f,
              "Cold & dark helicopter has zero avionics power and dark closed-door cockpit");
        check(qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_ENG, cold) == 0.0f &&
              qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_WARN, cold) == 0.0f &&
              qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_HOVER, cold) == 0.0f &&
              qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_LIGHTS, cold) == 0.0f,
              "Cold & dark cockpit keeps all 4 dash annunciator lamps off");

        // Rotor brake lights HOVER/BRAKE amber lamp even while turbine is off
        cold.rotor_brake = true;
        check(qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_HOVER, cold) > 0.50f,
              "Rotor brake drives PART_DASH_LAMP_HOVER annunciator");
        cold.rotor_brake = false;

        // Powering avionics ramps smoothly and differentiates SAS vs Float vs Searchlights on PART_DASH_LAMP_LIGHTS
        cold.turbine_running = true;
        for (int i = 0; i < 30; ++i) cold.step(1.0f / 60.0f, idle, flat_terrain, nullptr);
        check(qh_gpu::compute_avionics_power(cold) > 0.95f, "Powered turbine ramps avionics power to 1.0");
        cold.landing_lights = false;
        cold.sas_enabled = true;
        const float sas_lamp = qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_LIGHTS, cold);
        cold.sas_enabled = false;
        cold.sim_clock = qh::kHalfPi / 5.0f; // peak of Float pulse
        const float float_lamp = qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_LIGHTS, cold);
        cold.landing_lights = true;
        const float lgt_lamp = qh_gpu::compute_lamp_emissive_scale(qh_mesh::PART_DASH_LAMP_LIGHTS, cold);
        check(sas_lamp > 0.45f && sas_lamp < 0.60f && float_lamp > sas_lamp + 0.25f && lgt_lamp > float_lamp + 0.25f,
              "PART_DASH_LAMP_LIGHTS distinguishes SAS, Float, and Searchlights");

        // LightPS packing preserves paint_mode[1] (modVisualBoost) and paint_mode[2] (avionicsPower)
        qh_gpu::LightPS lp{};
        lp.paint_mode[1] = 0.92f;
        lp.paint_mode[2] = 0.65f;
        qh_gpu::PaintSlot ps[5]{};
        ps[0] = {0.15f, 0.40f, 0.78f, 1.0f};
        qh_gpu::apply_paint_to_light_ps(lp, qh_mesh::PART_BODY, qh_mesh::BUCKET_OPAQUE, ps);
        check(std::fabs(lp.paint_mode[1] - 0.92f) < 1e-5f && std::fabs(lp.paint_mode[2] - 0.65f) < 1e-5f,
              "apply_paint_to_light_ps preserves modVisualBoost and avionicsPower in 256-byte LightPS");
    }

    // 28) Co-pilot toggle gating, static console left-hand grip, camera pitch signs & pad zoom
    {
        qh::HeliState cp{};
        cp.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        cp.occupied = true;
        cp.local_seat = 1;
        cp.controls_locked_passenger = true;

        qh::ControlSnapshot tog{};
        tog.trig_lights = true;
        tog.trig_doors = true;
        tog.trig_wipers = true;
        tog.trig_camera = true;
        tog.trig_help = true;
        cp.step(1.0f / 60.0f, tog, flat_terrain, nullptr);
        check(!cp.landing_lights && !cp.doors_open && !cp.wipers_on,
              "Co-pilot passenger cannot locally toggle lights, doors, or wipers out of sync");
        check(cp.cab_camera && cp.help_open,
              "Co-pilot passenger retains local camera and help toggles");

        // Unlocking co-pilot restores pilot system toggles and emits switch/door/wiper SFX triggers
        cp.controls_locked_passenger = false;
        cp.step(1.0f / 60.0f, tog, flat_terrain, nullptr);
        check(cp.landing_lights && cp.doors_open && cp.wipers_on &&
              cp.trig_sound_switch && cp.trig_sound_door && cp.trig_sound_wiper,
              "Active pilot toggles lights/doors/wipers and emits tactile cockpit audio triggers");

        // Co-pilot left-hand anchor is static (invariant to collective) and comfortably clear of center console
        qh::Vec3 lh0{}, rh0{}, lf0{}, rf0{}, lh1{}, rh1{}, lf1{}, rf1{};
        cp.collective = 0.0f;
        cp.compute_control_grips(lh0, rh0, lf0, rf0, 1);
        qh_pose::DtSeatPoseOut p0{}, p1{};
        qh_pose::build_heli_seat_pose(cp, 1, p0);
        cp.collective = 1.0f;
        cp.compute_control_grips(lh1, rh1, lf1, rf1, 1);
        qh_pose::build_heli_seat_pose(cp, 1, p1);
        check(qh::length(lh1 - lh0) < 1e-5f, "Co-pilot left hand is statically anchored (does not wave with collective)");
        check(std::fabs(p0.left_hand.bar_axis[1] - p1.left_hand.bar_axis[1]) < 1e-5f && p0.left_hand.finger_curl_weight < 0.75f,
              "Co-pilot left-hand pose axis stays static with relaxed console grip");

        // Canonical Dirt Town camera pitch sign: -mouse_dy (invert=false) & orbit_y>0 look UP in BOTH cab & chase!
        for (bool is_cab : {false, true}) {
            auto make_air_cam = [&]() {
                qh::HeliState cam{};
                cam.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
                cam.pos.y = 60.0; // Clear of ground floor clamp
                cam.grounded = false;
                cam.was_grounded = false;
                cam.occupied = true;
                cam.cab_camera = is_cab;
                cam.chase_pitch_rad = 0.45f;
                cam.cab_look_pitch = 0.0f;
                cam.snap_render_pose();
                return cam;
            };
            double ppos[3]{};
            float yaw0 = 0.0f, pitch0 = 0.0f, roll0 = 0.0f, fov0 = 0.0f;

            // 1) step() pilot orbit_y > 0 (Up)
            {
                qh::HeliState cam = make_air_cam();
                cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw0, pitch0, roll0, fov0);
                qh::ControlSnapshot orb_up{};
                orb_up.use_logical_axes = true;
                orb_up.pad_orbit_y = 1.0f;
                for (int f = 0; f < 10; ++f) cam.step(1.0f / 60.0f, orb_up, flat_terrain, nullptr);
                float yaw1 = 0.0f, pitch1 = 0.0f, roll1 = 0.0f, fov1 = 0.0f;
                for (int f = 0; f < 25; ++f) cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw1, pitch1, roll1, fov1);
                check(pitch1 > pitch0 + 0.04f, "step() orbit_y > 0 tilts camera UP in both cab and chase");
            }

            // 2) Passenger step() orbit_y > 0 (Up)
            {
                qh::HeliState cam = make_air_cam();
                cam.controls_locked_passenger = true;
                cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw0, pitch0, roll0, fov0);
                qh::ControlSnapshot orb_up{};
                orb_up.use_logical_axes = true;
                orb_up.pad_orbit_y = 1.0f;
                for (int f = 0; f < 10; ++f) cam.step(1.0f / 60.0f, orb_up, flat_terrain, nullptr);
                float yaw1 = 0.0f, pitch1 = 0.0f, roll1 = 0.0f, fov1 = 0.0f;
                for (int f = 0; f < 25; ++f) cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw1, pitch1, roll1, fov1);
                check(pitch1 > pitch0 + 0.04f, "Passenger step() orbit_y > 0 also tilts camera UP");
            }

            // 3) apply_render_camera_look() mouse up (-dy, invert=false) tilts UP & mouse down (+dy) tilts DOWN
            {
                qh::HeliState cam = make_air_cam();
                cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw0, pitch0, roll0, fov0);
                cam.apply_render_camera_look(0.0f, -90.0f, 0.0f, 0.0f, 0.0f, true, false, 1.0f / 60.0f);
                float yaw1 = 0.0f, p_up = 0.0f, roll1 = 0.0f, fov1 = 0.0f;
                for (int f = 0; f < 25; ++f) cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw1, p_up, roll1, fov1);
                check(p_up > pitch0 + 0.04f, "Mouse up (-dy) tilts camera UP in both cab and chase");
                cam.apply_render_camera_look(0.0f, +180.0f, 0.0f, 0.0f, 0.0f, true, false, 1.0f / 60.0f);
                float p_dn = 0.0f;
                for (int f = 0; f < 25; ++f) cam.compute_camera(1.0f / 60.0f, flat_terrain, nullptr, ppos, yaw1, p_dn, roll1, fov1);
                check(p_dn < pitch0 - 0.04f, "Mouse down (+dy) tilts camera DOWN in both cab and chase");
            }
        }
        // Gamepad chase zoom (LB + D-Up/Down)
        qh::HeliState zc{};
        zc.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        zc.occupied = true;
        zc.cab_camera = false;
        const float d0 = zc.chase_distance;
        zc.apply_render_camera_look(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, false, 0.05f, 1.0f);
        check(zc.chase_distance < d0 - 0.5f, "Gamepad positive zoom pulls chase camera closer");
        zc.apply_render_camera_look(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, false, 0.05f, -1.0f);
        zc.apply_render_camera_look(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, false, 0.05f, -1.0f);
        check(zc.chase_distance > d0 + 0.3f, "Gamepad negative zoom pushes chase camera farther");
    }

    // 29) Multi-slot 16p avatar lookup, new gamepad defaults/LB chords & 5-step binary-search obstacle raycast
    {
        // A) Multi-slot 16p safe_find_avatar_for_slot (returns exact walker + machine_idx for all 16 players)
        constexpr uint32_t kStride = 0x6F80u;
        struct FakeDeque {
            void** map;
            size_t map_size;
            uintptr_t s_cur, s_first, s_last;
            void** s_node;
            uintptr_t f_cur, f_first, f_last;
            void** f_node;
        };
        struct FakeWorld {
            uint64_t pad0;
            FakeDeque* walker_pool;
            int32_t* slot_beg;
            int32_t* slot_end;
            size_t first_walker;
            int32_t local_slot;
        };
        const qh_assets::AvatarLookupOffsets off{
            static_cast<uint32_t>(offsetof(FakeWorld, walker_pool)),
            static_cast<uint32_t>(offsetof(FakeWorld, slot_beg)),
            static_cast<uint32_t>(offsetof(FakeWorld, first_walker)),
            static_cast<uint32_t>(offsetof(FakeWorld, local_slot)),
            kStride,
        };
        std::vector<std::vector<uint8_t>> nodes(17u, std::vector<uint8_t>(kStride, 0u));
        std::vector<void*> map(20u, nullptr);
        for (size_t i = 0u; i < 17u; ++i) map[1u + i] = nodes[i].data();
        FakeDeque dq{
            map.data(), map.size(),
            reinterpret_cast<uintptr_t>(nodes[0].data()), reinterpret_cast<uintptr_t>(nodes[0].data()),
            reinterpret_cast<uintptr_t>(nodes[0].data()) + kStride, &map[1],
            reinterpret_cast<uintptr_t>(nodes[16].data()), reinterpret_cast<uintptr_t>(nodes[16].data()),
            reinterpret_cast<uintptr_t>(nodes[16].data()) + kStride, &map[1 + 16],
        };
        std::vector<int32_t> slot_tbl(24u, -1);
        for (int32_t p = 0; p < 16; ++p) slot_tbl[6u + static_cast<size_t>(p)] = p;
        FakeWorld fw{0u, &dq, slot_tbl.data(), slot_tbl.data() + slot_tbl.size(), 6u, 0};
        for (int32_t p : {0, 4, 11, 15}) {
            const auto m = qh_assets::safe_find_avatar_for_slot(&fw, off, p);
            check(m.walker == nodes[static_cast<size_t>(p)].data() && m.machine_idx == static_cast<uint32_t>(6 + p),
                  "Multi-slot 16p lookup returns exact remote/local Walker* and machine_idx");
        }
        check(qh_assets::safe_find_avatar_for_slot(&fw, off, -1).walker == nullptr &&
              qh_assets::safe_find_avatar_for_slot(&fw, off, 30).walker == nullptr,
              "Invalid player slots rejected cleanly");

        // A2) vec_size_abi {data, size, cap} slot table lookup (build 27601761+)
        qh_assets::AvatarLookupOffsets off_sz = off;
        off_sz.vec_size_abi = true;
        FakeWorld fw_sz = fw;
        fw_sz.slot_end = reinterpret_cast<int32_t*>(slot_tbl.size());
        for (int32_t p : {0, 4, 11, 15}) {
            const auto m = qh_assets::safe_find_avatar_for_slot(&fw_sz, off_sz, p);
            check(m.walker == nodes[static_cast<size_t>(p)].data() && m.machine_idx == static_cast<uint32_t>(6 + p),
                  "vec_size_abi 16p lookup returns exact remote/local Walker* and machine_idx");
        }
        check(qh_assets::safe_find_avatar_for_slot(&fw_sz, off_sz, -1).walker == nullptr &&
              qh_assets::safe_find_avatar_for_slot(&fw_sz, off_sz, 30).walker == nullptr,
              "vec_size_abi invalid player slots rejected cleanly");
        fw_sz.slot_end = reinterpret_cast<int32_t*>(0u);
        check(qh_assets::safe_find_avatar_for_slot(&fw_sz, off_sz, 0).walker == nullptr,
              "vec_size_abi empty slot_table rejected cleanly");

        // B) New default gamepad bindings, LB+ chords & TOML round-trip
        qh::HeliBindings gb{};
        gb.reset_all(qh::ControlLayout::DualHand);
        check(gb.actions[qh::ActCamSnap].pad[0] == qh::pad_btn(8), "ActCamSnap defaults to RS click");
        check(gb.actions[qh::ActHoverToggle].pad[0] == qh::pad_btn(7), "ActHoverToggle defaults to LS click");
        check(gb.actions[qh::ActDoors].pad[0] == qh::pad_chord_lb(3), "ActDoors defaults to LB + Y");
        check(gb.actions[qh::ActWipers].pad[0] == qh::pad_chord_lb(2), "ActWipers defaults to LB + X");
        check(gb.actions[qh::ActRotorBrake].pad[0] == qh::pad_chord_lb(1), "ActRotorBrake defaults to LB + B");
        check(gb.actions[qh::ActRefuel].pad[0] == qh::pad_chord_lb(0), "ActRefuel defaults to LB + A");

        char disp[32]{};
        qh::format_bind(gb.actions[qh::ActWipers].pad[0], disp, sizeof(disp));
        check(std::string(disp) == "LB + X", "LB chord formats cleanly for Controls UI");
        char tbuf[4096]{};
        const size_t tlen = gb.write_toml(tbuf, sizeof(tbuf));
        qh::HeliBindings rt{};
        rt.load_from_toml(tbuf, tlen);
        check(rt.actions[qh::ActDoors].pad[0] == qh::pad_chord_lb(3) &&
              rt.actions[qh::ActWipers].pad[0] == qh::pad_chord_lb(2) &&
              rt.actions[qh::ActRotorBrake].pad[0] == qh::pad_chord_lb(1) &&
              rt.actions[qh::ActRefuel].pad[0] == qh::pad_chord_lb(0) &&
              rt.actions[qh::ActCamSnap].pad[0] == qh::pad_btn(8) &&
              rt.actions[qh::ActHoverToggle].pad[0] == qh::pad_btn(7),
              "All new gamepad defaults & LB chords round-trip through settings.qh400.toml");

        // LB chord exclusivity: LB + X fires Wipers, NOT Lights or Ignition; clean LB tap fires Ignition
        const uint32_t kBtnX = 1u << 2u;
        const uint32_t kBtnA = 1u << 0u;
        const uint32_t held_lb_x = qh::kPadLbBit | kBtnX;
        check(gb.action_matches_pad_btn(qh::ActWipers, kBtnX, held_lb_x, 0u), "LB + X triggers ActWipers");
        check(!gb.action_matches_pad_btn(qh::ActLights, kBtnX, held_lb_x, 0u), "LB + X suppresses plain X Lights");
        check(!gb.action_matches_pad_btn(qh::ActIgnition, qh::kPadLbBit, qh::kPadLbBit, 0u),
              "Holding LB defers ActIgnition until clean tap release");
        check(gb.action_matches_pad_btn(qh::ActIgnition, 0u, 0u, qh::kPadLbBit),
              "Clean LB tap release fires ActIgnition");
        const float zaxes[6]{};
        check(gb.eval_action_held(qh::ActRefuel, nullptr, 0, 0u, zaxes, qh::kPadLbBit | kBtnA) &&
              !gb.eval_action_held(qh::ActHoverHold, nullptr, 0, 0u, zaxes, qh::kPadLbBit | kBtnA),
              "Holding LB + A triggers ActRefuel while suppressing plain A HoverHold");

        // C) 5-step binary search obstacle ray refiner (~3.1% interval width, <= 6 probes on hit, 1 on miss)
        int probes = 0;
        const auto miss = qh::refine_obstacle_ray_fraction(
            [&](float) { ++probes; return false; }, 4.65f, {0.0f, 0.0f, -1.0f});
        check(!miss.hit && probes == 1, "Clear-air obstacle ray exits in 1 probe");

        for (float true_frac : {0.13f, 0.47f, 0.89f}) {
            probes = 0;
            const auto hit = qh::refine_obstacle_ray_fraction(
                [&](float d) { ++probes; return d >= 4.65f * true_frac; }, 4.65f, {0.0f, 0.0f, -1.0f});
            check(hit.hit && probes == 6 && std::fabs(hit.fraction - true_frac) <= 0.02f,
                  "5-step binary search refines obstacle hit distance within ~2% in 6 probes");
        }
    }

    // 30) Procedural cockpit warning horn, metallic rotor-strike crunch & tactile switch/door/wiper clicks
    {
        // Zero WAV clips loaded: all procedural cues must still synthesize cleanly and obey mute!
        qh_audio::HeliAudioMixer pmix{};
        qh::HeliState ph{};
        ph.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        ph.occupied = true;
        ph.cab_camera = true;
        ph.grounded = false;
        ph.pos.y = 40.0;
        ph.turbine_running = true;
        ph.rotor_nr = 0.72f; // Low airborne RPM -> triggers warning horn!

        pmix.update_params(ph, 0.0f, false, 0.70f);
        check(pmix.has_active_output(ph) && pmix.low_rpm_horn.is_audible(),
              "Airborne low-RPM activates procedural cockpit warning horn");
        std::vector<int16_t> hbuf(2400 * 2);
        pmix.render_pcm16_stereo(hbuf.data(), 2400u);
        int horn_cab_pk = 0;
        for (int16_t s : hbuf) horn_cab_pk = std::max(horn_cab_pk, std::abs(static_cast<int>(s)));
        check(horn_cab_pk > 120, "Procedural low-RPM horn generates audible cab warning waveform");

        // Chase camera softens warning horn vs cab
        ph.cab_camera = false;
        pmix.update_params(ph, 12.0f, false, 0.70f);
        pmix.render_pcm16_stereo(hbuf.data(), 2400u); // settle
        pmix.render_pcm16_stereo(hbuf.data(), 2400u);
        int horn_chase_pk = 0;
        for (int16_t s : hbuf) horn_chase_pk = std::max(horn_chase_pk, std::abs(static_cast<int>(s)));
        check(horn_chase_pk > 30 && horn_chase_pk < horn_cab_pk,
              "Procedural low-RPM horn is louder in cab than chase view");

        // Muting silences procedural horn to exact 0
        pmix.update_params(ph, 0.0f, true, 0.70f);
        pmix.render_pcm16_stereo(hbuf.data(), 512u);
        int muted_pk = 0;
        for (size_t i = 0; i < 512u * 2u; ++i) muted_pk = std::max(muted_pk, std::abs(static_cast<int>(hbuf[i])));
        check(muted_pk == 0, "Muted mixer silences procedural warning horn to exact zero");

        // Procedural metallic rotor-strike crunch & tactile cockpit switch/door/wiper clicks
        qh::HeliState cue_h{};
        cue_h.place_on_pad(0.0, 0.0, 0.0f, flat_terrain, nullptr);
        cue_h.occupied = true;
        cue_h.cab_camera = true;
        cue_h.trig_sound_strike = true;
        cue_h.last_strike_intensity = 0.85f;
        pmix.update_params(cue_h, 0.0f, false, 0.70f);
        check(pmix.strike_crunch.is_playing(), "Rotor strike triggers procedural metallic crunch voice");
        pmix.render_pcm16_stereo(hbuf.data(), 1024u);
        int crunch_pk = 0;
        for (size_t i = 0; i < 1024u * 2u; ++i) crunch_pk = std::max(crunch_pk, std::abs(static_cast<int>(hbuf[i])));
        check(crunch_pk > 100, "Procedural rotor-strike crunch produces metallic impact transient");

        pmix.stop_all();
        cue_h.trig_sound_strike = false;
        cue_h.trig_sound_switch = true;
        cue_h.trig_sound_door = true;
        pmix.update_params(cue_h, 0.0f, false, 0.70f);
        check(pmix.cockpit_click.is_playing(), "Switch/door triggers activate procedural cockpit click synthesizer");
        pmix.render_pcm16_stereo(hbuf.data(), 1024u);
        int click_pk = 0;
        for (size_t i = 0; i < 1024u * 2u; ++i) click_pk = std::max(click_pk, std::abs(static_cast<int>(hbuf[i])));
        check(click_pk > 40, "Procedural cockpit switch/door latch clicks render audible transients");
    }

    // 29) Batch 2: CSM ShadowPS View_0 offset parsing & shadow-caster pass verification
    {
        static_assert(sizeof(qh_gpu::ShadowPS) == 256, "ShadowPS cbuffer must be 256 bytes");
        alignas(16) uint8_t view_buf[2128]{};
        auto put_f = [&](size_t off, float val) {
            std::memcpy(view_buf + off, &val, sizeof(float));
        };
        for (int i = 0; i < 16; ++i) {
            put_f(0x080u + i * 4u, 1.0f + 0.1f * i);
            put_f(0x5F0u + i * 4u, 2.0f + 0.1f * i);
            put_f(0x650u + i * 4u, 3.0f + 0.1f * i);
        }
        put_f(0x11Cu, 1.0f / 2048.0f); // shadow_texel_step
        put_f(0x12Cu, 0.82f);          // light_0.w = shadow strength
        put_f(0x180u, 0.0007f);        // shadow_0.x = main const bias
        put_f(0x184u, 0.0019f);        // shadow_0.y = main slope bias
        put_f(0x630u, 0.40f);          // cabShadow_0.x = main_u_scale
        put_f(0x634u, 1.0f);           // cabShadow_0.y = cab_enabled
        put_f(0x638u, 0.0003f);        // cabShadow_0.z = cab_const_bias
        put_f(0x63Cu, 0.0009f);        // cabShadow_0.w = cab_slope_bias
        put_f(0x640u, 0.50f);          // cabShadowB_0.x = cab_z_center
        put_f(0x644u, 0.48f);          // cabShadowB_0.y = cab_z_half_range
        put_f(0x648u, 0.0004f);        // cabShadowB_0.z = cab_main_extra_bias
        put_f(0x690u, 1.0f);           // farShadow_0.x = far_enabled
        put_f(0x694u, 0.0012f);        // farShadow_0.y = far_const_bias
        put_f(0x698u, 0.0028f);        // farShadow_0.z = far_slope_bias
        put_f(0x69Cu, 0.20f);          // farShadow_0.w = far_u_scale

        qh_gpu::ShadowPS sps{};
        check(qh_gpu::extract_shadow_ps_from_view(view_buf, sps), "extract_shadow_ps_from_view parses valid View_0");
        check(std::fabs(sps.light_view_proj[15] - 2.5f) < 1e-5f, "lightViewProj_0 +0x080 parsed");
        check(std::fabs(sps.cab_light_view_proj[15] - 3.5f) < 1e-5f, "cabLightViewProj_0 +0x5F0 parsed");
        check(std::fabs(sps.far_light_view_proj[15] - 4.5f) < 1e-5f, "farLightViewProj_0 +0x650 parsed");
        check(std::fabs(sps.shadow_params[0] - 0.0007f) < 1e-6f && std::fabs(sps.shadow_params[1] - 0.0019f) < 1e-6f,
              "shadow_0 +0x180 biases parsed");
        check(std::fabs(sps.shadow_params[2] - (1.0f / 2048.0f)) < 1e-7f, "shadow_texel_step +0x11C parsed");
        check(std::fabs(sps.shadow_params[3] - 0.82f) < 1e-5f, "light_0.w +0x12C shadow strength parsed");
        check(std::fabs(sps.cab_shadow[0] - 0.40f) < 1e-5f && std::fabs(sps.cab_shadow[1] - 1.0f) < 1e-5f
              && std::fabs(sps.cab_shadow[2] - 0.0003f) < 1e-6f && std::fabs(sps.cab_shadow[3] - 0.0009f) < 1e-6f,
              "cabShadow_0 +0x630 parsed");
        check(std::fabs(sps.cab_shadow_b[0] - 0.50f) < 1e-5f && std::fabs(sps.cab_shadow_b[1] - 0.48f) < 1e-5f
              && std::fabs(sps.cab_shadow_b[2] - 0.0004f) < 1e-6f,
              "cabShadowB_0 +0x640 parsed");
        check(std::fabs(sps.far_shadow[0] - 1.0f) < 1e-5f && std::fabs(sps.far_shadow[1] - 0.0012f) < 1e-6f
              && std::fabs(sps.far_shadow[2] - 0.0028f) < 1e-6f && std::fabs(sps.far_shadow[3] - 0.20f) < 1e-5f,
              "farShadow_0 +0x690 parsed");

        // NaN matrix element must fail cleanly and leave shadow strength zeroed
        put_f(0x080u, std::nanf(""));
        check(!qh_gpu::extract_shadow_ps_from_view(view_buf, sps) && sps.shadow_params[3] == 0.0f,
              "extract_shadow_ps_from_view rejects NaN lightViewProj cleanly");
        check(!qh_gpu::extract_shadow_ps_from_view(nullptr, sps), "extract_shadow_ps_from_view rejects null view");

        // Verify draw_helicopter_shadow_pass binds pipe_shadow, skips transparent/ground-shadow chunks,
        // preserves viewport/scissor, and computes camera-relative light_vp * model.
        struct MockShadowRecorder {
            void* bound_pipe = nullptr;
            uint32_t draw_calls = 0u;
            uint32_t vp_calls = 0u;
            uint32_t sc_calls = 0u;
            std::vector<uint32_t> first_indices;
            qh_gpu::PartVS last_vs{};
        };
        static MockShadowRecorder s_sh_rec{};
        s_sh_rec = {};

        qh_gpu::HeliRenderer hr{};
        hr.renderer_tail_delta = 0x48u;
        hr.gpu.bind_pipeline = +[](void*, void* pipe) QH_WIN_ABI { s_sh_rec.bound_pipe = pipe; };
        hr.gpu.bind_vertex = +[](void*, uint32_t, const qh_gpu::BufferBinding*, uint32_t) QH_WIN_ABI {};
        hr.gpu.bind_index = +[](void*, const qh_gpu::BufferBinding*, uint32_t) QH_WIN_ABI {};
        hr.gpu.set_viewport = +[](void*, const qh_gpu::Viewport*) QH_WIN_ABI { ++s_sh_rec.vp_calls; };
        hr.gpu.set_scissor = +[](void*, const qh_gpu::Rect*) QH_WIN_ABI { ++s_sh_rec.sc_calls; };
        hr.gpu.push_vs_uniform = +[](void*, uint32_t slot, const void* data, uint32_t len) QH_WIN_ABI {
            if (slot == 0u && len == sizeof(qh_gpu::PartVS)) {
                std::memcpy(&s_sh_rec.last_vs, data, sizeof(qh_gpu::PartVS));
            }
        };
        hr.gpu.draw_indexed = +[](void*, uint32_t, uint32_t, uint32_t first_idx, int32_t, uint32_t) QH_WIN_ABI {
            ++s_sh_rec.draw_calls;
            s_sh_rec.first_indices.push_back(first_idx);
        };

        int dummy_dev = 1, dummy_vb = 2, dummy_ib = 3, dummy_pipe = 4, dummy_cmd = 5, dummy_pass = 6;
        alignas(16) uint8_t mock_owner[0x40]{};
        void* dev_ptr = &dummy_dev;
        std::memcpy(mock_owner + 0x00u, &dev_ptr, sizeof(void*));
        alignas(16) uint8_t mock_renderer[0xC40]{};
        void* owner_ptr = mock_owner;
        std::memcpy(mock_renderer + 0xB28u + 0x48u, &owner_ptr, sizeof(void*));
        uint32_t sh_fmt = qh_gpu::kTexD32F;
        std::memcpy(mock_renderer + 0xBB4u + 0x48u, &sh_fmt, sizeof(uint32_t));

        hr.device = &dummy_dev;
        hr.shadow_depth_format = qh_gpu::kTexD32F;
        hr.vb = &dummy_vb;
        hr.ib = &dummy_ib;
        hr.pipe_shadow = &dummy_pipe;
        hr.buffers_uploaded = true;
        hr.mesh.loaded = true;
        hr.mesh.part_count = qh_mesh::PART_GROUND_SHADOW + 1u;
        for (uint32_t p = 0u; p < hr.mesh.part_count; ++p) {
            hr.mesh.parts[p].parent_id = -1;
        }
        hr.mesh.chunk_count = 6u;
        hr.mesh.chunks[0] = {qh_mesh::PART_BODY, qh_mesh::BUCKET_OPAQUE, 100u, 36u};
        hr.mesh.chunks[1] = {qh_mesh::PART_LAMP_TOP_BEACON, qh_mesh::BUCKET_LAMP, 200u, 12u};
        hr.mesh.chunks[2] = {qh_mesh::PART_BODY, qh_mesh::BUCKET_GLASS, 300u, 18u};
        hr.mesh.chunks[3] = {qh_mesh::PART_SWEPT_MAIN_DISC, qh_mesh::BUCKET_ROTOR_BLUR, 400u, 24u};
        hr.mesh.chunks[4] = {qh_mesh::PART_GROUND_SHADOW, qh_mesh::BUCKET_SHADOW, 500u, 6u};
        hr.mesh.chunks[5] = {qh_mesh::PART_GROUND_SHADOW, qh_mesh::BUCKET_OPAQUE, 600u, 6u}; // Explicitly excluded part_id!

        qh::HeliState sh_heli{};
        sh_heli.place_on_pad(110.0, 205.0, 0.0f, flat_terrain, nullptr);
        sh_heli.update_render_pose(1.0f);
        const double cam_d[3] = {100.0, 5.0, 200.0};
        const float id_vp[16] = {
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            0, 0, 0, 1,
        };
        hr.draw_helicopter_shadow_pass(mock_renderer, &dummy_cmd, &dummy_pass, id_vp, cam_d, sh_heli);
        check(s_sh_rec.bound_pipe == &dummy_pipe, "Shadow pass binds pipe_shadow");
        check(s_sh_rec.vp_calls == 0u && s_sh_rec.sc_calls == 0u, "Shadow pass preserves Dirt Town shadow viewport & scissor");
        check(s_sh_rec.draw_calls == 2u && s_sh_rec.first_indices.size() == 2u
              && s_sh_rec.first_indices[0] == 100u && s_sh_rec.first_indices[1] == 200u,
              "Shadow pass draws ONLY opaque + lamp chunks and skips glass/blur/ground-shadow");
        check(std::fabs(s_sh_rec.last_vs.mvp[12] - 10.0f) < 0.05f && std::fabs(s_sh_rec.last_vs.mvp[14] - 5.0f) < 0.05f,
              "Shadow pass computes double-precision camera-relative MVP");
    }

    // 30) Batch 2: Extended QH-400 <-> VF auxiliary flag sync (doors, lights, wipers, crashed)
    {
        qh_pool::HeliPool auth_pool{};
        qh_pool::HeliPool remote_pool{};
        auth_pool.reset_all(qh::ControlLayout::DualHand);
        remote_pool.reset_all(qh::ControlLayout::DualHand);

        const uint32_t uid = 0x10000007u;
        const double spawn_p[3] = {40.0, 10.0, -25.0};
        check(auth_pool.on_vf_spawn(uid, spawn_p, 0.5f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "Authoritative helicopter spawned for flag sync test");
        const int32_t aidx = auth_pool.find_by_uid(uid);
        check(aidx >= 0, "Authoritative slot found");

        // Test first-sync VFSV v3 restore unpacking of auxiliary flags (doors=1 | wipers=4 | crashed=8 = 13)
        DtVfExternalSimState restore_st{};
        restore_st.pos[0] = spawn_p[0]; restore_st.pos[1] = spawn_p[1]; restore_st.pos[2] = spawn_p[2];
        qh_pool::basis_to_vf_row_major(qh::Mat3::rot_y(0.5f), restore_st.basis);
        restore_st.external_load = 2.0f + 13.0f;
        restore_st.spawned = 1u;
        restore_st.is_remote_proxy = 0u;
        auth_pool.on_vf_sync(uid, &restore_st, qh::ControlLayout::DualHand);
        auto& ah = auth_pool.slots[aidx].heli;
        check(ah.doors_open && !ah.landing_lights && ah.wipers_on && ah.crashed,
              "First authoritative on_vf_sync unpacks restored VFSV v3 flags including crashed");
        check(std::fabs(restore_st.external_load - 15.0f) < 1e-4f,
              "Authoritative on_vf_sync re-encodes 2.0 + 13.0 = 15.0 into external_load");

        // Exhaustively round-trip all 16 combinations of (doors_open | landing_lights | wipers_on | crashed)
        for (uint32_t mask = 0u; mask < 16u; ++mask) {
            ah.doors_open = (mask & 1u) != 0u;
            ah.landing_lights = (mask & 2u) != 0u;
            ah.wipers_on = (mask & 4u) != 0u;
            ah.crashed = (mask & 8u) != 0u;

            DtVfExternalSimState wire{};
            wire.spawned = 1u;
            wire.is_remote_proxy = 0u;
            auth_pool.on_vf_sync(uid, &wire, qh::ControlLayout::DualHand);
            check(std::fabs(wire.external_load - (2.0f + static_cast<float>(mask))) < 1e-4f,
                  "Local authoritative on_vf_sync encodes exact 4-bit auxiliary flag mask into external_load");

            // Deliver wire payload to remote proxy pool
            wire.is_remote_proxy = 1u;
            remote_pool.on_vf_sync(uid, &wire, qh::ControlLayout::DualHand);
            const int32_t ridx = remote_pool.find_by_uid(uid);
            check(ridx >= 0, "Remote proxy slot allocated");
            const auto& rh = remote_pool.slots[ridx].heli;
            check(rh.doors_open == ah.doors_open && rh.landing_lights == ah.landing_lights
                  && rh.wipers_on == ah.wipers_on && rh.crashed == ah.crashed,
                  "Remote proxy on_vf_sync unpacks all 4 auxiliary flags including crashed identically");
        }
    }

    // 31) Batch 2: Shared "dt.controls_ui" v1 multi-mod coexistence & standalone fallback
    {
        static std::string s_coord_active{};
        s_coord_active.clear();
        const DtControlsUiApi coord_vtable{
            DT_CONTROLS_UI_API_VERSION,
            sizeof(DtControlsUiApi),
            +[](const char* fid) { s_coord_active = (fid && fid[0]) ? fid : ""; },
            +[]() -> const char* { return s_coord_active.empty() ? nullptr : s_coord_active.c_str(); },
            +[](const char* fid) -> uint8_t {
                return (fid && fid[0] && s_coord_active == fid) ? 1u : 0u;
            },
            +[](int32_t showing_val) {
                if (showing_val >= 0 && showing_val != DT_CONTROLS_UI_SHOWING_MOD_MASK) {
                    s_coord_active.clear();
                }
            },
        };
        const DtControlsUiApi* svc = &coord_vtable;
        check(qh_ui::ControlsUiContext::has_valid_coord(svc), "Valid dt.controls_ui v1 coordinator recognized");

        qh_ui::ControlsUiContext qh_ctx{};
        int32_t showing = DT_CONTROLS_UI_SHOWING_EVERYTHING; // -1

        // A) Sibling mod ("vehicle_framework") is active -> QH-400 must not clobber or draw
        svc->set_active_filter("vehicle_framework");
        qh_ctx.on_panel_begin(&showing, svc);
        check(std::string(qh_ctx.on_showing_begin_preview("mod vehicles", svc)) == "mod vehicles",
              "QH-400 leaves sibling preview untouched when vehicle_framework is active");
        qh_ctx.on_showing_combo_opened(svc);
        check(showing == DT_CONTROLS_UI_SHOWING_COMBO_GUARD, "Opening combo with any mod filter sets -2 guard");
        // User does not pick helicopter while combo stays at -2 (sibling selected or closed without vanilla click)
        qh_ctx.on_showing_end_result(false, svc);
        check(svc->is_filter_active("vehicle_framework") == 1u,
              "QH-400 showing_end never clobbers sibling's -2 selection");
        qh_ctx.on_before_filter(svc);
        check(showing == DT_CONTROLS_UI_SHOWING_MOD_MASK, "before_filter masks -2 -> 14 when any mod filter active");
        check(!qh_ctx.on_scroll_end_should_draw(svc),
              "scroll_end hides QH-400 sections while vehicle_framework filter is active");
        check(showing == DT_CONTROLS_UI_SHOWING_EVERYTHING, "scroll_end restores 14 -> -1");
        qh_ctx.on_panel_end(&showing);
        check(showing == DT_CONTROLS_UI_SHOWING_EVERYTHING, "panel_end preserves -1");

        // B) auto_showing when NOT in heli must NOT clear sibling's "vehicle_framework" filter!
        check(qh_ctx.on_auto_showing(false, 2, svc) == 2 && svc->is_filter_active("vehicle_framework") == 1u,
              "auto_showing(false) preserves sibling vehicle_framework filter");

        // C) User picks "helicopter" in combo -> switches cleanly from VF to QH-400
        qh_ctx.on_panel_begin(&showing, svc);
        qh_ctx.on_showing_combo_opened(svc);
        qh_ctx.on_showing_end_result(true, svc);
        check(svc->is_filter_active("qh400_helicopter") == 1u && showing == DT_CONTROLS_UI_SHOWING_COMBO_GUARD,
              "Clicking helicopter selects qh400_helicopter and sets -2 guard");
        check(std::string(qh_ctx.on_showing_begin_preview("everything", svc)) == "helicopter",
              "Preview becomes 'helicopter' when qh400_helicopter is active");
        for (int s = 0; s < qh::SecCount; ++s) check(qh_ctx.sec_open[s], "Picking helicopter opens all sections");
        qh_ctx.on_before_filter(svc);
        check(showing == DT_CONTROLS_UI_SHOWING_MOD_MASK, "before_filter masks -2 -> 14 for qh400_helicopter");
        check(qh_ctx.on_scroll_end_should_draw(svc) && showing == DT_CONTROLS_UI_SHOWING_EVERYTHING,
              "scroll_end restores -1 and draws QH-400 sections when qh400_helicopter is active");
        qh_ctx.on_panel_end(&showing);

        // D) Vanilla category switch (e.g. showing = 3) clears mod filter via clear_if_vanilla_changed
        showing = 3;
        qh_ctx.on_panel_begin(&showing, svc);
        check(svc->get_active_filter() == nullptr, "Vanilla category change clears active mod filter");
        check(!qh_ctx.on_scroll_end_should_draw(svc), "QH-400 stays hidden on vanilla category 3");
        qh_ctx.on_panel_end(&showing);

        // E) Vanilla Everything (-1) draws QH-400 sections when no mod filter is active
        showing = DT_CONTROLS_UI_SHOWING_EVERYTHING;
        qh_ctx.on_panel_begin(&showing, svc);
        check(qh_ctx.on_scroll_end_should_draw(svc), "Everything (-1) draws QH-400 sections when no mod filter active");
        qh_ctx.on_panel_end(&showing);

        // F) auto_showing(true) selects qh400_helicopter and auto_showing(false) clears ONLY ours
        check(qh_ctx.on_auto_showing(true, 0, svc) == DT_CONTROLS_UI_SHOWING_EVERYTHING
              && svc->is_filter_active("qh400_helicopter") == 1u,
              "auto_showing(true) selects qh400_helicopter");
        check(qh_ctx.on_auto_showing(false, 4, svc) == 4 && svc->get_active_filter() == nullptr,
              "auto_showing(false) clears qh400_helicopter when ours was active");

        // G) Seamless fallback when dt.controls_ui service is absent (svc == nullptr)
        qh_ui::ControlsUiContext fb{};
        showing = DT_CONTROLS_UI_SHOWING_EVERYTHING;
        fb.on_panel_begin(&showing, nullptr);
        fb.on_showing_combo_opened(nullptr);
        fb.on_showing_end_result(true, nullptr);
        check(fb.heli_filter_only && showing == DT_CONTROLS_UI_SHOWING_COMBO_GUARD,
              "Fallback mode selects heli_filter_only and sets -2");
        fb.on_before_filter(nullptr);
        check(showing == DT_CONTROLS_UI_SHOWING_MOD_MASK, "Fallback mode masks 14");
        check(fb.on_scroll_end_should_draw(nullptr) && showing == DT_CONTROLS_UI_SHOWING_EVERYTHING,
              "Fallback mode restores -1 and draws QH-400");
        fb.on_panel_end(&showing);
        showing = 2;
        fb.on_panel_begin(&showing, nullptr);
        check(!fb.heli_filter_only && !fb.on_scroll_end_should_draw(nullptr),
              "Fallback mode clears heli_filter_only on vanilla category change");
    }

    // H) 27601761 vec_size_abi & legacy is_world_player_on_foot_layout check
    {
        alignas(8) uint8_t world[0x100]{};
        alignas(8) uint8_t walker[0x10]{};
        alignas(8) uint8_t other[0x10]{};
        void* machines[2] = {other, walker};
        constexpr uint32_t kOffMode = 0x10u;
        constexpr uint32_t kOffActive = 0x14u;
        constexpr uint32_t kOffMachines = 0x20u;
        auto wr_i32 = [&](uint32_t off, int32_t v) { std::memcpy(world + off, &v, sizeof(v)); };
        auto wr_u64 = [&](uint32_t off, uintptr_t v) { std::memcpy(world + off, &v, sizeof(v)); };

        // 27601761 {data, size, cap}
        wr_i32(kOffMode, 2);
        wr_i32(kOffActive, 1);
        wr_u64(kOffMachines, reinterpret_cast<uintptr_t>(machines));
        wr_u64(kOffMachines + 8u, 2u);
        check(qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, true),
              "27601761 vec_size_abi on-foot check returns true when active machine is walker");
        check(!qh_assets::is_world_player_on_foot_layout(world, other, kOffMode, kOffActive, kOffMachines, true),
              "27601761 vec_size_abi on-foot check returns false when active machine differs");
        wr_i32(kOffActive, 2);
        check(!qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, true),
              "27601761 vec_size_abi on-foot check rejects out-of-range active_idx");
        wr_i32(kOffActive, 1);
        wr_u64(kOffMachines + 8u, 4097u);
        check(!qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, true),
              "27601761 vec_size_abi on-foot check rejects count > 4096");
        wr_u64(kOffMachines + 8u, 2u);
        wr_i32(kOffMode, 1);
        check(!qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, true),
              "27601761 vec_size_abi on-foot check rejects non-foot control mode");

        // Legacy {begin, end, cap}
        wr_i32(kOffMode, 2);
        wr_u64(kOffMachines + 8u, reinterpret_cast<uintptr_t>(machines + 2));
        check(qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, false),
              "Legacy pointer-end ABI on-foot check returns true when active machine is walker");
        check(!qh_assets::is_world_player_on_foot_layout(world, walker, kOffMode, kOffActive, kOffMachines, true),
              "Legacy pointer-end ABI does not pass vec_size_abi bounds check");
    }

    // I) 27601761 vec_size_abi safe_find_local_avatar lookup (prevents broken F-boarding on 27601761)
    {
        constexpr size_t kStride = 0x100u;
        alignas(16) uint8_t world[0x120]{};
        alignas(16) uint8_t dq[0x50]{};
        alignas(16) uint8_t walker_chunk[4 * kStride]{};
        void* map_nodes[1] = {walker_chunk};
        int32_t slots[4] = {-1, -1, 0, 1};

        auto wr_u64 = [](uint8_t* base, uint32_t off, uintptr_t v) { std::memcpy(base + off, &v, sizeof(v)); };
        auto wr_i32 = [](uint8_t* base, uint32_t off, int32_t v) { std::memcpy(base + off, &v, sizeof(v)); };
        // Populate libstdc++ std::deque<Walker> (2 elements in 1 chunk)
        wr_u64(dq, 0x00u, reinterpret_cast<uintptr_t>(map_nodes));
        wr_u64(dq, 0x08u, 1u);
        wr_u64(dq, 0x10u, reinterpret_cast<uintptr_t>(walker_chunk));
        wr_u64(dq, 0x18u, reinterpret_cast<uintptr_t>(walker_chunk));
        wr_u64(dq, 0x20u, reinterpret_cast<uintptr_t>(walker_chunk + 4 * kStride));
        wr_u64(dq, 0x28u, reinterpret_cast<uintptr_t>(map_nodes));
        wr_u64(dq, 0x30u, reinterpret_cast<uintptr_t>(walker_chunk + 2 * kStride));
        wr_u64(dq, 0x38u, reinterpret_cast<uintptr_t>(walker_chunk));
        wr_u64(dq, 0x40u, reinterpret_cast<uintptr_t>(walker_chunk + 4 * kStride));
        wr_u64(dq, 0x48u, reinterpret_cast<uintptr_t>(map_nodes));

        // Wire World with 27601761 {data, size, cap} slot_table
        constexpr uint32_t kOffPool = 0x10u, kOffSlots = 0x20u, kOffFirst = 0x38u, kOffLocal = 0x40u;
        wr_u64(world, kOffPool, reinterpret_cast<uintptr_t>(dq));
        wr_u64(world, kOffSlots, reinterpret_cast<uintptr_t>(slots));
        wr_u64(world, kOffSlots + 8u, 4u); // size == 4 (NOT end pointer!)
        wr_u64(world, kOffFirst, 2u);
        wr_i32(world, kOffLocal, 0);

        const qh_assets::AvatarLookupOffsets off_v2{kOffPool, kOffSlots, kOffFirst, kOffLocal, kStride, true};
        const qh_assets::AvatarLookupOffsets off_legacy{kOffPool, kOffSlots, kOffFirst, kOffLocal, kStride, false};
        check(qh_assets::safe_find_local_avatar(world, off_v2) == walker_chunk,
              "27601761 vec_size_abi safe_find_local_avatar resolves local slot 0 walker");
        check(qh_assets::safe_find_local_avatar(world, off_legacy) == nullptr,
              "Omitting vec_size_abi fails lookup on 27601761 {data, size, cap} slot_table");

        wr_i32(world, kOffLocal, 1);
        check(qh_assets::safe_find_local_avatar(world, off_v2) == walker_chunk + kStride,
              "27601761 vec_size_abi safe_find_local_avatar resolves co-op slot 1 walker");
    }

    // J) QH-400 VF sidecar restore adopts saved flags & snaps render pose on first local_auth sync
    {
        qh_pool::HeliPool pool{};
        pool.reset_all(qh::ControlLayout::DualHand);
        const double sp[3] = {4.0, 10.0, -8.0};
        check(pool.on_vf_spawn(0x1001u, sp, 0.25f, qh::ControlLayout::DualHand, flat_terrain, nullptr) == 1u,
              "QH-400 pool spawns via VF sidecar restore");
        DtVfExternalSimState st{};
        st.pos[0] = 4.0; st.pos[1] = 24.0; st.pos[2] = -8.0;
        const qh::Mat3 b = qh::Mat3::rot_y(0.25f);
        qh_pool::basis_to_vf_row_major(b, st.basis);
        st.external_load = 2.0f + 7.0f; // doors_open | landing_lights | wipers_on
        st.spawned = 1u;
        st.is_remote_proxy = 0u;
        pool.on_vf_sync(0x1001u, &st, qh::ControlLayout::DualHand);
        const auto& h = pool.slots[0].heli;
        check(h.doors_open && h.door_frac > 0.99f && h.landing_lights && h.wipers_on && !h.crashed,
              "QH-400 restores doors/lights/wipers on first local_auth VF sync");
        check(std::fabs(h.pos.y - 24.0) < 1e-4 && std::fabs(h.prev_pos.y - 24.0) < 1e-4,
              "QH-400 adopts elevated height and snaps prev_pos on first VF restore sync");
    }

    std::printf("ALL QH-400 BINDINGS TESTS PASSED!\n");
    std::printf("ALL QH-400 SIM, CONTROLS & AUDIO UNIT TESTS PASSED! (audio peak=%d)\n", peak);
    return 0;
}
