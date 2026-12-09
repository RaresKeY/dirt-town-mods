// Host-side C++20 ASan+UBSan unit & stress test suite for Dirt Town Engine Sounds Mod.

#include "../src/engine_voice_pool.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

static std::vector<uint8_t> read_file_bytes(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    assert(f.is_open());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

static void load_real_bank(const std::string& dir, dt_eng_mod::EngineWavBank& bank,
                           std::vector<std::vector<uint8_t>>& storage) {
    struct Entry { const char* name; dt_audio::WavClip* dst; };
    Entry entries[17] = {
        {"/engine_idle_ext.wav", &bank.idle_ext},
        {"/engine_idle_cab.wav", &bank.idle_cab},
        {"/engine_mid_ext.wav", &bank.mid_ext},
        {"/engine_mid_cab.wav", &bank.mid_cab},
        {"/engine_high_ext.wav", &bank.high_ext},
        {"/engine_high_cab.wav", &bank.high_cab},
        {"/engine_overrun_ext.wav", &bank.overrun_ext},
        {"/engine_overrun_cab.wav", &bank.overrun_cab},
        {"/turbo_whine_ext.wav", &bank.turbo_ext},
        {"/turbo_whine_cab.wav", &bank.turbo_cab},
        {"/cvt_belt_ext.wav", &bank.cvt_ext},
        {"/cvt_belt_cab.wav", &bank.cvt_cab},
        {"/tire_gravel.wav", &bank.gravel},
        {"/engine_start.wav", &bank.start_shot},
        {"/engine_stop.wav", &bank.stop_shot},
        {"/turbo_bov.wav", &bank.bov_shot},
        {"/rev_limiter_pop.wav", &bank.limiter_shot},
    };
    for (const auto& e : entries) {
        storage.push_back(read_file_bytes(dir + e.name));
        const auto& buf = storage.back();
        bool ok = dt_audio::parse_pcm16_wav(buf.data(), static_cast<uint32_t>(buf.size()), *e.dst);
        assert(ok && e.dst->samples != nullptr && e.dst->count > 0u);
    }
    bank.loaded = true;
}

int main() {
    static dt_eng_mod::EngineVoicePool pool{};
    pool.init_builtin_profiles();
    assert(pool.profile_count == 12u);

    // 1) Verify all 12 built-in WAV banks parse cleanly from assets/audio/
    std::vector<std::vector<uint8_t>> wav_storage;
    for (uint32_t i = 0; i < pool.profile_count; ++i) {
        std::string dir = std::string("assets/audio/") + pool.profiles[i].id;
        load_real_bank(dir, pool.profiles[i].bank, wav_storage);
        assert(pool.profiles[i].bank.loaded);
    }
    std::printf("[PASS] All 12 built-in 48 kHz engine WAV banks (204 WAVs) parsed cleanly\n");

    // 2) Verify stock machine name resolution & stock gain policy
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hauler_01"), "hauler_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("Dozer_Track"), "dozer_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("excavator"), "excavator_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("medium_loader"), "medium_loader"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("truck"), "truck_v8"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("bandvagn"), "bandvagn_v6"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("dirtbike"), "dirtbike_2t"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("snowmobile"), "snowmobile_2t"));
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_CUSTOM_ONLY, true) == 1.0f);
    assert(std::fabs(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_BLEND, true) - 0.55f) < 1e-5f);
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_REPLACE, true) == 0.0f);
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_REPLACE, false) == 1.0f);

    // 3) Register custom third-party bank (e.g. custom Skidsteer diesel)
    DtEngineVoiceConfig custom_cfg{};
    custom_cfg.idle_rpm = 850.0f;
    custom_cfg.mid_anchor_rpm = 1550.0f;
    custom_cfg.high_anchor_rpm = 2300.0f;
    custom_cfg.redline_rpm = 2450.0f;
    custom_cfg.crank_rpm = 280.0f;
    custom_cfg.engage_rpm = 1650.0f;
    custom_cfg.shift_rpm = 2350.0f;
    custom_cfg.top_speed_mps = 4.2f;
    custom_cfg.max_boost_psi = 18.0f;
    custom_cfg.turbo_spool_rate = 5.0f;
    custom_cfg.spool_up_rate = 6.0f;
    custom_cfg.engine_brake_rate = 3.5f;
    custom_cfg.drivetrain_kind = DT_ENG_DT_HYDROSTATIC;
    custom_cfg.num_gears = 2u;
    custom_cfg.gear_ratios[0] = 2.0f;
    custom_cfg.gear_ratios[1] = 1.2f;
    custom_cfg.shift_up_frac = 0.92f;
    custom_cfg.shift_cut_s = 0.16f;
    custom_cfg.load_rpm_surge = 480.0f;
    custom_cfg.has_turbo = 1u;
    assert(pool.register_custom_profile("skidsteer_custom", "", custom_cfg, &pool.profiles[3].bank));
    assert(!pool.register_custom_profile("skidsteer_custom", "", custom_cfg, nullptr)); // Duplicate rejected
    assert(pool.profile_count == 13u);

    // 4) Polyphonic 24-voice stress + closest-12 distance priority culling (16p + 8 world vehicles)
    std::vector<uint32_t> handles;
    for (uint32_t i = 0; i < dt_eng_mod::kMaxEngineVoices; ++i) {
        const char* pid = pool.profiles[i % pool.profile_count].id;
        uint32_t h = pool.acquire_voice(pid);
        assert(h != 0u);
        handles.push_back(h);
    }
    assert(pool.acquire_voice("utv_turbo_i3") == 0u); // Pool full at 24 voices
    assert(pool.count_in_use_voices() == 24u);

    pool.listener_pos[0] = 0.0f; pool.listener_pos[1] = 0.0f; pool.listener_pos[2] = 0.0f;
    for (uint32_t i = 0; i < handles.size(); ++i) {
        DtEngineVoiceInput in{};
        in.dt = 1.0f / 60.0f;
        in.throttle = 0.75f;
        in.external_load = 0.40f;
        in.world_pos[0] = static_cast<float>(i) * 4.0f;
        in.override_speed_mps = -1.0f;
        in.gear_mode = 2u;
        in.cab_camera = (i == 20u) ? 1u : 0u; // Distant voice 20 is cab-occupied -> MUST win priority!
        in.running_hint = 1u;
        in.active = 1u;
        for (int step = 0; step < 30; ++step) {
            pool.update_voice(handles[i], in);
        }
    }

    int16_t pcm[1024]{};
    pool.mix_pcm16(pcm, 1024u);
    assert(pool.count_mixed_voices() == dt_eng_mod::kMaxMixedVoices);
    // Voice 20 (cab occupied) MUST be in the mixed top-12 despite world_pos.x = 80m!
    DtEngineVoiceTelemetry tel20{};
    assert(pool.get_voice_telemetry(handles[20], tel20));
    assert(tel20.active_in_mix == 1u);
    // Voice 23 (far exterior @ 92m) MUST be culled out of the top-12!
    DtEngineVoiceTelemetry tel23{};
    assert(pool.get_voice_telemetry(handles[23], tel23));
    assert(tel23.active_in_mix == 0u);

    int peak = 0;
    for (int16_t s : pcm) peak = std::max(peak, std::abs(static_cast<int>(s)));
    assert(peak > 1500 && peak <= 32767);

    // 5) Muted mode outputs exact zero PCM
    pool.settings.muted = true;
    pool.mix_pcm16(pcm, 1024u);
    int muted_peak = 0;
    for (int16_t s : pcm) muted_peak = std::max(muted_peak, std::abs(static_cast<int>(s)));
    assert(muted_peak == 0);
    pool.settings.muted = false;

    // 6) Release all handles and verify stale handle rejection
    const uint32_t stale = handles[0];
    for (uint32_t h : handles) pool.release_voice(h);
    assert(pool.count_in_use_voices() == 0u);
    assert(!pool.set_voice_profile(stale, "truck_v8"));

    // 7) Verify Hauler 4-speed powershift upshift & hill downshift through the pool API
    uint32_t h_hauler = pool.acquire_voice("hauler_diesel");
    assert(h_hauler != 0u);
    DtEngineVoiceInput hi{};
    hi.dt = 1.0f / 60.0f; hi.throttle = 1.0f; hi.external_load = 0.22f;
    hi.override_speed_mps = -1.0f; hi.gear_mode = 2u; hi.running_hint = 1u; hi.active = 1u;
    int32_t max_g = 1;
    for (int s = 0; s < 240; ++s) {
        pool.update_voice(h_hauler, hi);
        DtEngineVoiceTelemetry t{};
        pool.get_voice_telemetry(h_hauler, t);
        if (t.current_gear > max_g) max_g = t.current_gear;
    }
    assert(max_g >= 3);
    hi.external_load = 0.90f;
    int32_t min_g = max_g;
    for (int s = 0; s < 180; ++s) {
        pool.update_voice(h_hauler, hi);
        DtEngineVoiceTelemetry t{};
        pool.get_voice_telemetry(h_hauler, t);
        if (t.current_gear < min_g) min_g = t.current_gear;
    }
    assert(min_g < max_g);
    pool.release_voice(h_hauler);

    // 7b) Verify 450cc 4-stroke motocross single (dirtbike_450_4t) high-RPM 5-gear pull
    {
        uint32_t h_mx = pool.acquire_voice("dirtbike_450_4t");
        assert(h_mx != 0u);
        DtEngineVoiceInput mi{};
        mi.dt = 1.0f / 60.0f; mi.throttle = 1.0f; mi.external_load = 0.14f;
        mi.override_speed_mps = -1.0f; mi.gear_mode = 2u; mi.running_hint = 1u; mi.active = 1u;
        float peak_rpm = 0.0f;
        int32_t mx_max_g = 1;
        for (int s = 0; s < 240; ++s) {
            pool.update_voice(h_mx, mi);
            DtEngineVoiceTelemetry t{};
            pool.get_voice_telemetry(h_mx, t);
            if (t.rpm > peak_rpm) peak_rpm = t.rpm;
            if (t.current_gear > mx_max_g) mx_max_g = t.current_gear;
        }
        assert(peak_rpm > 9500.0f && mx_max_g >= 3);
        pool.release_voice(h_mx);
    }

    // 7c) Verify hydrostatic V8 turbo crawler dozer (dozer_liebherr_v8) steady governed RPM & turbo boost swell
    {
        uint32_t h_dz = pool.acquire_voice("dozer_liebherr_v8");
        assert(h_dz != 0u);
        DtEngineVoiceInput di{};
        di.dt = 1.0f / 60.0f; di.throttle = 0.94f; di.external_load = 0.90f;
        di.override_speed_mps = -1.0f; di.gear_mode = 2u; di.running_hint = 1u; di.active = 1u;
        float max_rpm = 0.0f, max_boost = 0.0f;
        for (int s = 0; s < 180; ++s) {
            pool.update_voice(h_dz, di);
            DtEngineVoiceTelemetry t{};
            pool.get_voice_telemetry(h_dz, t);
            if (t.rpm > max_rpm) max_rpm = t.rpm;
            if (t.boost_psi > max_boost) max_boost = t.boost_psi;
        }
        assert(max_rpm >= 1320.0f && max_rpm <= 1700.0f && max_boost >= 16.0f);
        pool.release_voice(h_dz);
    }

    // 8) Verify single-stage 1/d^2 distance attenuation (not 1/d^4!) & surface_gravel sensitivity
    uint32_t h_buggy = pool.acquire_voice("utv_turbo_i3");
    assert(h_buggy != 0u);
    DtEngineVoiceInput bi{};
    bi.dt = 1.0f / 60.0f; bi.throttle = 0.85f; bi.override_speed_mps = 14.0f;
    bi.gear_mode = 2u; bi.running_hint = 1u; bi.active = 1u;
    bi.surface_gravel = 0.0f; // Paved road -> gravel scrub gain MUST be zero!
    bi.world_pos[0] = 35.0f;  // 35m exterior -> single-stage 1/(1+32^2*0.0032) ~ 0.234 (audible!)
    for (int s = 0; s < 45; ++s) pool.update_voice(h_buggy, bi);
    uint32_t bslot = 0u, bgen = 0u;
    assert(dt_eng_mod::EngineVoicePool::decode_handle(h_buggy, bslot, bgen));
    assert(pool.voices[bslot].mixer.gravel_loop.gain < 1e-5f);
    int16_t dist_pcm[1024]{};
    pool.mix_pcm16(dist_pcm, 1024u);
    int dist_peak = 0;
    for (int16_t s : dist_pcm) dist_peak = std::max(dist_peak, std::abs(static_cast<int>(s)));
    // Single-stage 1/d^2 rolloff @35m with calibrated kEngineMixTrim + default 70% game volume
    // stays clearly audible (would have been crushed < 80 under double 1/d^4 attenuation).
    assert(dist_peak > 250 && dist_peak < 3500);

    // 8b) Verify live Dirt Town Settings::volume tracking, calibrated loudness bounds, & runtime mute
    {
        uint32_t h_cal = pool.acquire_voice("hauler_diesel");
        assert(h_cal != 0u);
        DtEngineVoiceInput ci{};
        ci.dt = 1.0f / 60.0f; ci.throttle = 0.85f; ci.external_load = 0.75f;
        ci.override_speed_mps = -1.0f; ci.gear_mode = 2u; ci.running_hint = 1u; ci.active = 1u;
        for (int s = 0; s < 60; ++s) pool.update_voice(h_cal, ci);

        auto measure_db = [&](float gvol, bool rmuted, double& out_rms_db, double& out_pk_db) {
            pool.game_master_volume = gvol;
            pool.runtime_muted = rmuted;
            int16_t tmp[1024]{};
            // Settle 3.5 ms gain ramp first
            pool.mix_pcm16(tmp, 1024u);
            double sq = 0.0, pk = 0.0;
            constexpr int kBlocks = 24; // ~0.5 s
            for (int b = 0; b < kBlocks; ++b) {
                pool.mix_pcm16(tmp, 1024u);
                for (int16_t s : tmp) {
                    const double v = static_cast<double>(s) / 32768.0;
                    sq += v * v;
                    pk = std::max(pk, std::fabs(v));
                }
            }
            const double rms = std::sqrt(sq / static_cast<double>(kBlocks * 1024));
            out_rms_db = (rms > 1e-9) ? 20.0 * std::log10(rms) : -180.0;
            out_pk_db  = (pk > 1e-9)  ? 20.0 * std::log10(pk)  : -180.0;
        };

        // 0% Dirt Town Volume or runtime mute (pause/minimize/AudioManager muted) -> exact zero silence
        pool.game_master_volume = 0.0f;
        pool.runtime_muted = false;
        assert(!pool.has_active_output());
        int16_t zbuf[1024]{};
        pool.mix_pcm16(zbuf, 1024u);
        for (int16_t s : zbuf) assert(s == 0);

        pool.game_master_volume = 0.70f;
        pool.runtime_muted = true;
        assert(!pool.has_active_output());
        pool.mix_pcm16(zbuf, 1024u);
        for (int16_t s : zbuf) assert(s == 0);
        assert(!pool.settings.muted); // runtime mute must not alter persisted user mute

        // Calibrated loudness at default 70% matches stock Dirt Town heavy equipment (-26..-34 dBFS)
        double rms_70 = 0.0, pk_70 = 0.0, rms_12 = 0.0, pk_12 = 0.0;
        measure_db(0.70f, false, rms_70, pk_70);
        measure_db(0.123f, false, rms_12, pk_12);
        std::printf("[PASS] Engine calibration @70%%: RMS=%.1f dBFS Peak=%.1f dBFS | @12.3%%: RMS=%.1f dBFS\n",
                    rms_70, pk_70, rms_12);
        assert(rms_70 <= -26.0 && rms_70 >= -35.0 && pk_70 <= -15.0);
        const double drop_db = rms_70 - rms_12;
        assert(drop_db > 13.5 && drop_db < 16.5);

        pool.game_master_volume = dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
        pool.runtime_muted = false;
        pool.release_voice(h_cal);
    }

    bi.surface_gravel = 1.0f; // Loose gravel -> gravel scrub gain MUST rise!
    for (int s = 0; s < 15; ++s) pool.update_voice(h_buggy, bi);
    assert(pool.voices[bslot].mixer.gravel_loop.gain > 0.15f);

    // 9) Flooded / shut-off (running_hint == 0) MUST stop engine cleanly & reject NaN world_pos
    bi.running_hint = 0u;
    bi.throttle = 0.0f;
    bi.override_rpm = 0.0f;
    bi.world_pos[0] = std::nanf("");
    for (int s = 0; s < 180; ++s) pool.update_voice(h_buggy, bi);
    DtEngineVoiceTelemetry stall_tel{};
    assert(pool.get_voice_telemetry(h_buggy, stall_tel));
    assert(stall_tel.running == 0u);
    assert(std::isfinite(stall_tel.rpm) && stall_tel.rpm < 150.0f);
    assert(dt_eng::clampf(std::nanf(""), 0.0f, 1.0f) == 0.0f);
    assert(dt_eng::wrap_pi(std::numeric_limits<float>::infinity()) == 0.0f);
    pool.release_voice(h_buggy);

    // 10) Malformed WAV rejection: csize = 0xFFFFFFF8 wrap-around AND stereo fmt rejection
    {
        uint8_t wrap_wav[64]{};
        std::memcpy(wrap_wav + 0, "RIFF", 4);
        std::memcpy(wrap_wav + 8, "WAVE", 4);
        std::memcpy(wrap_wav + 12, "JUNK", 4);
        uint32_t bad_csize = 0xFFFFFFF8u;
        std::memcpy(wrap_wav + 16, &bad_csize, 4);
        dt_audio::WavClip bad_clip{};
        assert(!dt_audio::parse_pcm16_wav(wrap_wav, sizeof(wrap_wav), bad_clip));

        // Stereo (channels = 2) WAV must be rejected cleanly
        auto stereo_wav = read_file_bytes("assets/audio/utv_turbo_i3/engine_idle_ext.wav");
        assert(stereo_wav.size() > 24u);
        stereo_wav[22] = 2u; // numChannels = 2
        assert(!dt_audio::parse_pcm16_wav(stereo_wav.data(), static_cast<uint32_t>(stereo_wav.size()), bad_clip));
    }

    std::printf("ALL ENGINE SOUNDS MOD UNIT & 24-VOICE STRESS TESTS PASSED! (mix_peak=%d dist35m_peak=%d)\n", peak, dist_peak);
    return 0;
}
