// Host-side deterministic unit tests for QH-400 math, 6-DOF flight physics,
// all 3 Dirt Town control layouts, terrain skid contact, and audio WAV mixer.
#include "../src/qh400_audio.h"
#include "../src/qh400_controls_ui.h"
#include "../src/qh400_math.h"
#include "../src/qh400_mesh_format.h"
#define QH400_NO_EMBEDDED_SHADERS
#include "../src/qh400_render.h"
#include "../src/qh400_sim.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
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

    std::printf("ALL QH-400 BINDINGS TESTS PASSED!\n");
    std::printf("ALL QH-400 SIM, CONTROLS & AUDIO UNIT TESTS PASSED! (audio peak=%d)\n", peak);
    return 0;
}
