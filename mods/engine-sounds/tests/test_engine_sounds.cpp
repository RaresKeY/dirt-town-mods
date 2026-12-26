// Host-side C++20 ASan+UBSan unit & stress test suite for Dirt Town Engine Sounds Mod.

#include "../src/bank_worker.h"
#include "../src/engine_settings.h"
#include "../src/engine_voice_pool.h"
#include "../src/stock_fallback.h"
#include "../src/stock_diagnostics.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>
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

static void test_settings_keep_early_api_changes_and_retry_failed_replacement() {
    using namespace dt_eng_mod;
    const std::string saved = "master_gain_pct = 71\r\nstock_mode = 2\nmuted = 1\n"
                              "combustion_pct = 221\noverrun_pct = 55\nturbo_pct = 89\n"
                              "cvt_pct = 48\ngravel_pct = 94\ntrack_pct = 166\nshots_pct = 35\n";
    std::string disk = saved;
    SettingsFile file;
    EngineSoundSettings settings;
    int reads = 0;
    int writes = 0;
    bool readable = false;
    bool can_replace = false;
    auto read = [&](uint8_t early_changes) {
        ++reads;
        if (!readable) return false;
        read_settings_toml(settings, disk.data(), disk.size(), true, early_changes);
        return true;
    };
    auto write = [&] {
        ++writes;
        assert(file.ready());
        char text[kSettingsTomlCapacity];
        const size_t len = write_settings_toml(settings, text);
        if (!can_replace) return false;
        disk.assign(text, len);
        return true;
    };

    settings.master_gain = 1.27f;
    file.changed(SettingsField::MasterGain);
    file.service(0u, read, write);
    assert(!file.ready() && reads == 1 && writes == 0 && disk == saved);
    assert(settings.master_gain == 1.27f);

    settings.stock_mode = DT_ENG_STOCK_BLEND;
    file.changed(SettingsField::StockMode);
    settings.master_gain = 0.42f;
    file.changed(SettingsField::MasterGain);
    file.service(500u, read, write);
    assert(settings.stock_mode == DT_ENG_STOCK_BLEND && settings.master_gain == 0.42f);
    assert(!file.ready() && reads == 1 && writes == 0 && disk == saved);

    readable = true;
    file.service(1000u, read, write);
    assert(file.ready() && file.needs_service() && reads == 2 && writes == 1 && disk == saved);
    assert(settings.muted && settings.stock_mode == DT_ENG_STOCK_BLEND && settings.master_gain == 0.42f);
    assert(std::abs(settings.layer_mix.track_gain - 1.66f) < 1e-6f);
    assert(settings.layer_mix.combustion_gain == 2.0f);
    assert(std::abs(settings.layer_mix.overrun_gain - 0.55f) < 1e-6f);

    can_replace = true;
    file.service(1999u, read, write);
    assert(writes == 1 && disk == saved);
    file.service(2000u, read, write);
    assert(!file.needs_service() && reads == 2 && writes == 2);
    assert(disk.find("master_gain_pct = 42\nstock_mode = 1\nmuted = 1\n") != std::string::npos);
    assert(disk.find("combustion_pct = 200\noverrun_pct = 55\nturbo_pct = 89\n") != std::string::npos);
    assert(disk.find("cvt_pct = 48\ngravel_pct = 94\ntrack_pct = 166\nshots_pct = 35\n") != std::string::npos);
}

static void test_settings_track_and_layer_overrides_are_independent() {
    using namespace dt_eng_mod;
    constexpr char saved[] = "master_gain_pct = 50\nstock_mode = 2\nmuted = 1\n"
                             "combustion_pct = 50\noverrun_pct = 60\nturbo_pct = 70\n"
                             "cvt_pct = 80\ngravel_pct = 90\ntrack_pct = 160\nshots_pct = 40\n";
    const DtEngineLayerMix layer_mix{1.30f, 1.40f, 1.50f, 1.60f, 1.70f, 1.80f};

    for (const auto field : {SettingsField::TrackGain, SettingsField::LayerMix}) {
        SettingsFile file;
        EngineVoicePool pool;
        if (field == SettingsField::TrackGain) {
            pool.set_track_gain(0.25f);
            assert(pool.get_track_gain() == 0.25f);
        } else {
            pool.set_layer_mix(layer_mix);
            assert(pool.get_layer_mix().shots_gain == 1.80f);
        }
        file.changed(field);
        int writes = 0;
        file.service(0u, [&](uint8_t early_changes) {
            read_settings_toml(pool.settings, saved, sizeof(saved) - 1u, false, early_changes);
            return true;
        }, [&] {
            ++writes;
            return true;
        });
        assert(file.ready() && !file.needs_service() && writes == 1);
        assert(pool.settings.master_gain == 0.50f && pool.settings.muted);
        assert(pool.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY);
        const auto layers = pool.get_layer_mix();
        if (field == SettingsField::TrackGain) {
            assert(pool.get_track_gain() == 0.25f);
            assert(layers.combustion_gain == 0.50f && std::abs(layers.shots_gain - 0.40f) < 1e-6f);
        } else {
            assert(std::abs(pool.get_track_gain() - 1.60f) < 1e-6f);
            assert(layers.combustion_gain == 1.30f && layers.gravel_gain == 1.70f && layers.shots_gain == 1.80f);
        }
    }
}

static void test_settings_first_run_defers_write_until_absence_is_confirmed() {
    using namespace dt_eng_mod;
    SettingsFile file;
    EngineSoundSettings settings;
    bool confirmed_missing = false;
    int writes = 0;
    auto read = [&](uint8_t) { return confirmed_missing; };
    auto write = [&] {
        ++writes;
        assert(file.ready());
        assert(settings.master_gain == 1.25f && !settings.muted);
        return true;
    };

    settings.master_gain = 1.25f;
    file.changed(SettingsField::MasterGain);
    file.service(0u, read, write);
    assert(!file.ready() && writes == 0);

    confirmed_missing = true;
    file.service(1000u, read, write);
    assert(file.ready() && !file.needs_service() && writes == 1);
}

static void test_opt_in_health_diagnostics() {
    using namespace dt_eng_mod;
    EngineSoundSettings settings;
    bool diagnostics = false;
    constexpr char old_config[] = "stock_mode = 2\n";
    read_settings_toml(settings, old_config, sizeof(old_config) - 1u, true, 0u, &diagnostics);
    assert(!diagnostics); // Existing installs stay quiet by default.
    constexpr char enable[] = "diagnostics_logging = 1\n";
    read_settings_toml(settings, enable, sizeof(enable) - 1u, true, 0u, &diagnostics);
    assert(diagnostics && settings.stock_mode == DT_ENG_STOCK_REPLACE);
    char config[kSettingsTomlCapacity];
    const size_t len = write_settings_toml(settings, config, diagnostics);
    assert(std::strstr(config, "diagnostics_logging = 1\n"));
    diagnostics = false;
    read_settings_toml(settings, config, len, true, 0u, &diagnostics);
    assert(diagnostics);
    constexpr char disable[] = "diagnostics_logging = 0\n";
    read_settings_toml(settings, disable, sizeof(disable) - 1u, true, 0u, &diagnostics);
    assert(!diagnostics);
    constexpr char invalid[] = "diagnostics_logging = 2\n";
    read_settings_toml(settings, invalid, sizeof(invalid) - 1u, true, 0u, &diagnostics);
    assert(!diagnostics);

    dt_eng_diag::HealthLogGate gate;
    assert(!gate.allow(false, 0u) && gate.emitted == 0u);
    assert(gate.allow(true, 0u));
    for (uint64_t ms = 1u; ms < gate.kIntervalMs; ++ms) assert(!gate.allow(true, ms));
    for (uint32_t i = 1u; i < gate.kSessionLimit; ++i) {
        const uint64_t ms = i * gate.kIntervalMs;
        assert(!gate.allow(false, ms));
        assert(gate.allow(true, ms));
        assert(!gate.allow(true, ms));
        assert(!gate.allow(true, ms - 1u));
    }
    assert(!gate.allow(true, 1000000u) && gate.emitted == gate.kSessionLimit);

    dt_eng_diag::StockSnapshot stock;
    stock.observe(750.0f, 1.0f, true, true, true);
    stock.observe(600.0f, 0.0f, false, false, true);
    stock.observe(0.0f, 0.0f, false, false, false);
    stock.observe(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), false, false, false);
    assert(stock.matched == 4u && stock.eligible == 2u && stock.running == 1u);
    assert(stock.spinning == 2u && stock.in_cab == 1u && stock.invalid_signals == 1u);
    assert(stock.max_rpm == 750u && stock.max_starter_milli == 1000u);
    stock.observe(30000.0f, 100.0f, true, false, false);
    assert(stock.max_rpm == 20000u && stock.max_starter_milli == 2000u);
    std::printf("[PASS] Audio diagnostics opt-in, config round-trip, bounded rate and finite aggregate snapshots verified\n");
}

static void test_stock_starter_and_idle() {
    using dt_eng_fallback::stock_engine_active;
    assert(stock_engine_active(1.f, 250.f, 820.f)); // Cranking.
    assert(stock_engine_active(0.f, 732.f, 820.f)); // Starter released at idle.
    assert(stock_engine_active(0.f, 1500.f, 820.f));
    assert(!stock_engine_active(0.f, 480.f, 800.f)); // End of stock loop fade.
    assert(!stock_engine_active(0.f, 250.f, 820.f));
    assert(!stock_engine_active(0.f, 0.f, 820.f));
    assert(!stock_engine_active(0.f, 732.f, 0.f));
    assert(!stock_engine_active(0.f, std::numeric_limits<float>::infinity(), 820.f));
    assert(!stock_engine_active(0.f, 732.f, std::numeric_limits<float>::quiet_NaN()));
    assert(!stock_engine_active(std::numeric_limits<float>::quiet_NaN(), 732.f, 820.f));
}

static void test_replace_loss_diagnostics() {
    dt_eng_diag::ReplaceLossLog log{};
    dt_eng_diag::StockSnapshot stock{};
    stock.audio_present = stock.mutex_acquired = true;
    stock.observe(750.0f, 1.0f, true, true, true);
    stock.observe(750.0f, 0.0f, false, false, true);
    stock.continuing_mask = 3u;
    stock.coasting_mask = 2u;
    assert(!log.lost_readiness(stock, 0u)); // No startup warning.
    log.previous_mask = 3u;
    assert(!log.lost_readiness(stock, 3u));
    assert(log.lost_readiness(stock, 1u));
    dt_eng_fallback::SdlOutputHealth output{};
    output.stream_open = output.stream_draining = output.pushed_any = output.audible_pcm = true;
    char line[768];
    log.format(line, stock, 1u, true, output);
    assert(std::strstr(line, "gate=mirror-inactive prior_ready=2 ready=1"));
    assert(std::strstr(line, "lost_coasting=1 lost_low_gain=0"));
    stock.slow_stop_mask = 2u;
    log.observe_mirror(1u, true, false, true);
    assert(!log.lost_readiness(stock, 1u)); // Expected spin-down.
    assert(log.lost_readiness(stock, 1u, true)); // SDL failure during spin-down.
    assert(log.lost_readiness(stock, 0u)); // Other voice also dropped.
    log.observe_mirror(1u, false, true, true);
    assert(log.lost_readiness(stock, 1u)); // No confirmed ignition after another crank.
    log.observe_mirror(1u, false, false, true);
    log.observe_mirror(1u, true, false, false);
    assert(log.lost_readiness(stock, 1u)); // New machine has no inherited history.
    stock.slow_stop_mask = 0u;
    stock.continuing_mask = 1u;
    assert(!log.lost_readiness(stock, 1u)); // A different voice reused slot 1.
    stock.low_gain_mask = 2u;
    assert(log.lost_readiness(stock, 3u));
    log.format(line, stock, 3u, true, output);
    assert(std::strstr(line, "gate=low-gain") && std::strstr(line, "lost_low_gain=1"));
    stock.low_gain_mask = 0u;
    stock.mutex_acquired = false;
    assert(log.lost_readiness(stock, 0u));
    log.format(line, stock, 0u, false, output);
    assert(std::strstr(line, "gate=no-lock"));
    stock.audio_present = false;
    log.format(line, stock, 0u, false, output);
    assert(std::strstr(line, "gate=no-manager"));
    for (uint32_t i = 0; i < log.kSessionLimit; ++i) {
        const auto now = i * dt_eng_diag::HealthLogGate::kIntervalMs;
        assert(log.allow(now));
        assert(!log.allow(now + 1u));
    }
    assert(!log.allow(1000000u));
}

static void test_bank_worker_retries_without_consuming_queued_banks() {
    using namespace dt_eng_mod;
    static EngineVoicePool pool{};
    pool.init_builtin_profiles();
    BankWorker worker;
    int event_token = 0;
    int thread_token = 0;
    unsigned events = 0;
    unsigned threads = 0;
    unsigned closes = 0;
    unsigned signals = 0;

    auto create_event = [&]() -> void* {
        return ++events == 1u ? nullptr : &event_token;
    };
    auto create_thread = [&]() -> void* {
        assert(worker.event == &event_token);
        return ++threads == 1u ? nullptr : &thread_token;
    };
    auto close_handle = [&](void* handle) {
        assert(handle == &event_token);
        ++closes;
    };
    auto signal_event = [&](void* handle) {
        assert(handle == &event_token);
        ++signals;
    };
    auto poll = [&](uint64_t now_ms) {
        return worker.poll(now_ms, pool.has_pending_bank_requests(), create_event, create_thread, close_handle, signal_event);
    };

    assert(poll(0u) == BankWorkerPoll::Idle && events == 0u);
    const int32_t truck = pool.find_profile_index("truck_v8");
    const int32_t dozer = pool.find_profile_index("dozer_diesel");
    assert(truck >= 0 && dozer >= 0 && truck != dozer);
    const auto truck_idx = static_cast<uint32_t>(truck);
    const auto dozer_idx = static_cast<uint32_t>(dozer);
    assert(pool.request_profile_bank_load(truck_idx));

    assert(poll(100u) == BankWorkerPoll::StartFailed);
    assert(events == 1u && threads == 0u && closes == 0u && !worker.event && !worker.thread);
    assert(pool.profile_bank_state(truck_idx) == kBankLoading);
    assert(!pool.profile_bank_is_ready(truck_idx));
    assert(!pool.request_profile_bank_load(truck_idx));
    assert(pool.request_profile_bank_load(dozer_idx));

    assert(poll(599u) == BankWorkerPoll::Idle && events == 1u);
    assert(poll(600u) == BankWorkerPoll::StartFailed);
    assert(events == 2u && threads == 1u && closes == 1u && !worker.event && !worker.thread);
    assert(pool.profile_bank_state(truck_idx) == kBankLoading);
    assert(pool.profile_bank_state(dozer_idx) == kBankLoading);
    assert(poll(1099u) == BankWorkerPoll::Idle && events == 2u);
    assert(poll(1100u) == BankWorkerPoll::Started && events == 3u && threads == 2u);
    assert(worker.thread == &thread_token && pool.has_pending_bank_requests());
    assert(poll(1101u) == BankWorkerPoll::Signaled && signals == 1u);

    const int32_t first = pool.pop_next_bank_request();
    const int32_t second = pool.pop_next_bank_request();
    assert(first == std::min(truck, dozer) && second == std::max(truck, dozer));
    pool.publish_bank_load_result(truck_idx, true);
    pool.publish_bank_load_result(dozer_idx, true);
    assert(pool.profile_bank_is_ready(truck_idx) && pool.profile_bank_is_ready(dozer_idx));
    assert(pool.pop_next_bank_request() == -1);
    assert(poll(1102u) == BankWorkerPoll::Idle && signals == 1u);
    std::printf("[PASS] Bank worker event/thread failures retain queued demand and retry after 500 ms\n");
}

int main() {
    test_opt_in_health_diagnostics();
    test_stock_starter_and_idle();
    test_replace_loss_diagnostics();
    test_bank_worker_retries_without_consuming_queued_banks();
    test_settings_keep_early_api_changes_and_retry_failed_replacement();
    test_settings_track_and_layer_overrides_are_independent();
    test_settings_first_run_defers_write_until_absence_is_confirmed();

    static dt_eng_mod::EngineVoicePool pool{};
    pool.init_builtin_profiles();
    assert(pool.profile_count == 13u);

    // 1) Verify all 12 built-in WAV banks (204 WAVs) parse cleanly & bind all 13 built-in profiles
    std::vector<std::vector<uint8_t>> wav_storage;
    for (uint32_t i = 0; i < pool.profile_count; ++i) {
        if (pool.profiles[i].bank_dir[0] != '\0') {
            const int32_t donor = pool.find_profile_index(pool.profiles[i].bank_dir);
            assert(donor >= 0 && pool.profiles[donor].bank.loaded);
            pool.profiles[i].bank = pool.profiles[donor].bank;
        } else {
            std::string dir = std::string("assets/audio/") + pool.profiles[i].id;
            load_real_bank(dir, pool.profiles[i].bank, wav_storage);
        }
        assert(pool.profiles[i].bank.loaded);
    }
    std::printf("[PASS] All 12 built-in 48 kHz engine WAV banks (204 WAVs) bound across 13 profiles\n");

    // 1b) Load all 5 shared undercarriage ground-contact WAVs (Moto/Offroad/Heavy Tires + Rubber/Steel Tracks)
    {
        struct UnderEntry { const char* path; dt_eng::ContactKind kind; };
        const UnderEntry uentries[5] = {
            {"assets/audio/undercarriage/moto_tires.wav", dt_eng::ContactKind::MotoTires},
            {"assets/audio/undercarriage/offroad_tires.wav", dt_eng::ContactKind::OffroadTires},
            {"assets/audio/undercarriage/heavy_tires.wav", dt_eng::ContactKind::HeavyTires},
            {"assets/audio/undercarriage/rubber_tracks.wav", dt_eng::ContactKind::RubberTracks},
            {"assets/audio/undercarriage/steel_tracks.wav", dt_eng::ContactKind::SteelTracks},
        };
        for (const auto& ue : uentries) {
            wav_storage.push_back(read_file_bytes(ue.path));
            const auto& buf = wav_storage.back();
            dt_audio::WavClip clip{};
            bool ok = dt_audio::parse_pcm16_wav(buf.data(), static_cast<uint32_t>(buf.size()), clip);
            assert(ok && clip.samples != nullptr && clip.count > 0u);
            pool.set_undercarriage_clip(ue.kind, clip);
        }
        assert(pool.undercarriage_loaded);
        std::printf("[PASS] All 5 shared undercarriage WAVs loaded into EngineVoicePool\n");
    }

    // 2) Verify stock machine name resolution, updated vehicle configs, & stock gain policy
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hauler_01"), "hauler_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hooklift"), "hauler_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("Dozer_Track"), "dozer_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("feeder"), "dozer_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("excavator"), "excavator_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("wheeled_crusher"), "excavator_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("screener"), "excavator_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("medium_loader"), "medium_loader"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("large_loader"), "medium_loader"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("compactor"), "medium_loader"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("tractor"), "tractor_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("tractor_terror"), "tractor_diesel"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("truck"), "truck_v8"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("bandvagn"), "bandvagn_v6"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("dirtbike"), "dirtbike_2t"));
    assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("snowmobile"), "snowmobile_2t"));
    // Verify dirtbike_2t has 6 gears matching dirtbike.toml and tractor_diesel has 4-speed PowershiftAuto (800-2300 RPM)
    {
        const int32_t db_idx = pool.find_profile_index("dirtbike_2t");
        assert(db_idx >= 0 && pool.profiles[db_idx].cfg.num_gears == 6);
        assert(pool.profiles[db_idx].cfg.drivetrain == dt_eng::DrivetrainMode::PowershiftAuto);
        const int32_t tr_idx = pool.find_profile_index("tractor_diesel");
        assert(tr_idx >= 0 && pool.profiles[tr_idx].cfg.num_gears == 4);
        assert(pool.profiles[tr_idx].cfg.drivetrain == dt_eng::DrivetrainMode::PowershiftAuto);
        assert(pool.profiles[tr_idx].cfg.idle_rpm == 800.0f && pool.profiles[tr_idx].cfg.redline_rpm == 2300.0f);
    }
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_CUSTOM_ONLY, true) == 1.0f);
    assert(std::fabs(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_BLEND, true) - 0.55f) < 1e-5f);
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_REPLACE, true) == 0.0f);
    assert(dt_eng_mod::stock_voice_gain_multiplier(DT_ENG_STOCK_REPLACE, false) == 1.0f);

    // 3) Register custom third-party bank & verify unloaded-profile upgrade + duplicate rejection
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
    // Register placeholder unloaded profile, acquire a voice, then upgrade cleanly with a loaded bank!
    assert(pool.register_custom_profile("skidsteer_custom", "", custom_cfg, nullptr));
    assert(pool.profile_count == 14u);
    uint32_t h_upgrade = pool.acquire_voice("skidsteer_custom");
    assert(h_upgrade != 0u);
    uint32_t uslot = 0u, ugen = 0u;
    assert(dt_eng_mod::EngineVoicePool::decode_handle(h_upgrade, uslot, ugen));
    assert(pool.voices[uslot].mixer.idle_ext.clip.samples == nullptr);
    // Upgrade existing unloaded profile -> succeeds and rebinds active voice immediately!
    assert(pool.register_custom_profile("skidsteer_custom", "upgraded_dir", custom_cfg, &pool.profiles[3].bank));
    assert(pool.profile_count == 14u);
    assert(pool.voices[uslot].mixer.idle_ext.clip.samples != nullptr);
    // Once loaded, duplicate registrations MUST be rejected!
    assert(!pool.register_custom_profile("skidsteer_custom", "dup_dir", custom_cfg, &pool.profiles[3].bank));
    assert(!pool.register_custom_profile("skidsteer_custom", "", custom_cfg, nullptr));
    pool.release_voice(h_upgrade);

    // 4) Polyphonic 40-voice stress (32 stock mirrors + 8 custom) + closest-12 distance priority culling
    std::vector<uint32_t> handles;
    for (uint32_t i = 0; i < dt_eng_mod::kMaxEngineVoices; ++i) {
        const char* pid = pool.profiles[i % pool.profile_count].id;
        uint32_t h = pool.acquire_voice(pid, i < 32u, static_cast<uintptr_t>(0x1000u + i * 0x10u));
        assert(h != 0u);
        handles.push_back(h);
    }
    assert(pool.acquire_voice("utv_turbo_i3") == 0u); // Pool full at 40 voices
    assert(pool.count_in_use_voices() == dt_eng_mod::kMaxEngineVoices);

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

    // 11) Stereo 3D equal-power spatialization (Left / Right / Yaw rotation / Cab centered)
    {
        pool.reset_listener_velocity();
        pool.set_listener_pose(0.0f, 0.0f, 0.0f, 0.0f, 1.0f / 60.0f);
        uint32_t h_st = pool.acquire_voice("truck_v8");
        assert(h_st != 0u);
        DtEngineVoiceInput si{};
        si.dt = 1.0f / 60.0f; si.throttle = 0.7f; si.gear_mode = 2u; si.running_hint = 1u; si.active = 1u;
        si.override_speed_mps = -1.0f;

        auto measure_lr = [&](float vx, float vz, float yaw, uint8_t cab, double& out_l, double& out_r) {
            pool.set_listener_pose(0.0f, 0.0f, 0.0f, yaw, 1.0f / 60.0f);
            si.world_pos[0] = vx; si.world_pos[1] = 0.0f; si.world_pos[2] = vz;
            si.cab_camera = cab;
            for (int k = 0; k < 20; ++k) pool.update_voice(h_st, si);
            int16_t spcm[2048]{};
            pool.mix_pcm16_stereo(spcm, 1024u); // settle master gain
            double sl = 0.0, sr = 0.0;
            for (int b = 0; b < 8; ++b) {
                pool.mix_pcm16_stereo(spcm, 1024u);
                for (uint32_t f = 0; f < 1024u; ++f) {
                    const double l = static_cast<double>(spcm[f * 2u]);
                    const double r = static_cast<double>(spcm[f * 2u + 1u]);
                    sl += l * l;
                    sr += r * r;
                }
            }
            out_l = std::sqrt(sl / (8.0 * 1024.0));
            out_r = std::sqrt(sr / (8.0 * 1024.0));
        };

        double rms_l = 0.0, rms_r = 0.0;
        // Voice at +X (camera right when yaw=0): R must strongly exceed L (~3x linear ratio)
        measure_lr(12.0f, 0.0f, 0.0f, 0u, rms_l, rms_r);
        assert(rms_r > rms_l * 2.2 && rms_l > 50.0);
        // Voice at -X (camera left when yaw=0): L must strongly exceed R
        measure_lr(-12.0f, 0.0f, 0.0f, 0u, rms_l, rms_r);
        assert(rms_l > rms_r * 2.2 && rms_r > 50.0);
        // Rotate camera 180 deg (yaw = pi): +X is now on the LEFT -> L > R!
        measure_lr(12.0f, 0.0f, dt_eng::kPi, 0u, rms_l, rms_r);
        assert(rms_l > rms_r * 2.2);
        // Cab camera MUST stay centered (equal L & R regardless of world_pos offset!)
        measure_lr(12.0f, 0.0f, 0.0f, 1u, rms_l, rms_r);
        assert(rms_l > 200.0 && std::fabs(rms_l - rms_r) < 1.0);
        pool.release_voice(h_st);
        std::printf("[PASS] Stereo 3D equal-power panning & cab centering verified\n");
    }

    // 12) Bounded smooth Doppler shift (+/- 12% clamp, zero discontinuity on spawn/teleport)
    {
        pool.reset_listener_velocity();
        pool.set_listener_pose(0.0f, 0.0f, 0.0f, 0.0f, 1.0f / 60.0f);
        uint32_t h_dop = pool.acquire_voice("hauler_diesel");
        assert(h_dop != 0u);
        uint32_t dslot = 0u, dgen = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_dop, dslot, dgen));

        DtEngineVoiceInput di{};
        di.dt = 1.0f / 60.0f; di.throttle = 0.6f; di.gear_mode = 2u; di.running_hint = 1u; di.active = 1u;
        di.override_speed_mps = -1.0f;
        // First frame spawn at x = 80m: Doppler MUST be exactly 1.0 (no spawn spike!)
        di.world_pos[0] = 80.0f;
        pool.update_voice(h_dop, di);
        assert(std::fabs(pool.voices[dslot].doppler_ratio - 1.0f) < 1e-4f);

        // Approach rapidly at 30 m/s toward origin -> pitch rises (> 1.05, <= 1.12)
        for (int k = 1; k <= 45; ++k) {
            di.world_pos[0] = 80.0f - static_cast<float>(k) * (30.0f / 60.0f);
            pool.update_voice(h_dop, di);
        }
        const float dop_approach = pool.voices[dslot].doppler_ratio;
        assert(dop_approach > 1.05f && dop_approach <= dt_eng_mod::kDopplerMaxRatio + 1e-5f);

        // Teleport 100m in 1 frame -> velocity resets cleanly (no wild +/-12% teleport spike!)
        di.world_pos[0] = 160.0f;
        pool.update_voice(h_dop, di);
        assert(std::fabs(pool.voices[dslot].doppler_ratio - 1.0f) < 0.01f);

        // Extreme receding speed (200 m/s, step = 3.33m < 25m teleport threshold) -> clamped to >= 0.88!
        for (int k = 1; k <= 60; ++k) {
            di.world_pos[0] = 20.0f + static_cast<float>(k) * (200.0f / 60.0f);
            pool.update_voice(h_dop, di);
        }
        const float dop_recede = pool.voices[dslot].doppler_ratio;
        assert(dop_recede < 0.92f && dop_recede >= dt_eng_mod::kDopplerMinRatio - 1e-5f);

        // Cab camera forces Doppler = 1.0
        di.cab_camera = 1u;
        pool.update_voice(h_dop, di);
        assert(std::fabs(pool.voices[dslot].doppler_ratio - 1.0f) < 1e-4f);
        pool.release_voice(h_dop);
        std::printf("[PASS] Bounded Doppler verified (approach=%.3f, recede=%.3f)\n", dop_approach, dop_recede);
    }

    // 13) Stationary HydrostaticGovernor pump whine pitch responds to hydraulic load at 0 m/s
    {
        uint32_t h_ex = pool.acquire_voice("excavator_diesel");
        assert(h_ex != 0u);
        uint32_t eslot = 0u, egen = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_ex, eslot, egen));

        DtEngineVoiceInput ei{};
        ei.dt = 1.0f / 60.0f; ei.gear_mode = 2u; ei.running_hint = 1u; ei.active = 1u;
        ei.override_speed_mps = 0.0f; // Stationary!
        ei.throttle = 0.0f; ei.external_load = 0.0f;
        for (int k = 0; k < 60; ++k) pool.update_voice(h_ex, ei);
        const float pitch_idle = pool.voices[eslot].mixer.cvt_ext.pitch;

        ei.throttle = 0.85f; ei.external_load = 0.95f;
        for (int k = 0; k < 90; ++k) pool.update_voice(h_ex, ei);
        const float pitch_loaded = pool.voices[eslot].mixer.cvt_ext.pitch;
        assert(pitch_loaded > pitch_idle + 0.35f); // Clearly rises above 0.55f floor when digging stationary!
        pool.release_voice(h_ex);
        std::printf("[PASS] Stationary HydrostaticGovernor pump whine pitch: idle=%.2f -> loaded=%.2f\n",
                    pitch_idle, pitch_loaded);
    }

    // 14) LayerMixControls + trigger_oneshot shots_gain & cab attenuation
    {
        uint32_t h_sh = pool.acquire_voice("utv_turbo_i3");
        assert(h_sh != 0u);
        uint32_t sslot = 0u, sgen = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_sh, sslot, sgen));

        // Zero shots_gain suppresses trigger_oneshot completely
        DtEngineLayerMix lm = pool.get_layer_mix();
        lm.shots_gain = 0.0f;
        pool.set_layer_mix(lm);
        pool.trigger_oneshot(h_sh, DT_ENG_SHOT_BOV, 1.0f);
        assert(!pool.voices[sslot].mixer.bov_shot.active);

        // Exterior vs Cab one-shot attenuation at shots_gain = 1.0
        lm.shots_gain = 1.0f;
        pool.set_layer_mix(lm);
        DtEngineVoiceInput shi{};
        shi.dt = 1.0f / 60.0f; shi.throttle = 0.2f; shi.gear_mode = 2u; shi.running_hint = 1u; shi.active = 1u;
        shi.override_speed_mps = -1.0f; shi.cab_camera = 0u;
        for (int k = 0; k < 20; ++k) pool.update_voice(h_sh, shi);
        pool.trigger_oneshot(h_sh, DT_ENG_SHOT_START, 1.0f);
        const float ext_gain = pool.voices[sslot].mixer.start_shot.gain;

        shi.cab_camera = 1u;
        for (int k = 0; k < 20; ++k) pool.update_voice(h_sh, shi);
        pool.trigger_oneshot(h_sh, DT_ENG_SHOT_START, 1.0f);
        const float cab_gain = pool.voices[sslot].mixer.start_shot.gain;
        assert(ext_gain > 0.80f && cab_gain < ext_gain * 0.85f && cab_gain > ext_gain * 0.70f);
        pool.release_voice(h_sh);
        std::printf("[PASS] LayerMixControls & trigger_oneshot cab attenuation verified (ext=%.3f, cab=%.3f)\n",
                    ext_gain, cab_gain);
    }

    // 15) True on-demand async per-bank loading, Custom Only zero-bank startup, alias sharing & thread safety
    {
        static dt_eng_mod::EngineVoicePool lazy{};
        lazy.init_builtin_profiles();
        assert(lazy.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY);
        assert(lazy.count_loaded_banks() == 0u);
        assert(__atomic_load_n(&lazy.bank_request_mask, __ATOMIC_ACQUIRE) == 0u);

        // Acquire utv_turbo_i3 before bank is loaded -> queues ONLY utv_turbo_i3, outputs exact silence while Loading!
        const int32_t utv_idx = lazy.find_profile_index("utv_turbo_i3");
        assert(utv_idx == 0);
        uint32_t owner_out = 99u;
        assert(lazy.request_profile_bank_load(static_cast<uint32_t>(utv_idx), &owner_out));
        assert(owner_out == static_cast<uint32_t>(utv_idx));
        assert(!lazy.request_profile_bank_load(static_cast<uint32_t>(utv_idx))); // Duplicate request coalesced!
        assert(lazy.profile_bank_state(static_cast<uint32_t>(utv_idx)) == dt_eng_mod::kBankLoading);

        uint32_t h_utv = lazy.acquire_voice("utv_turbo_i3");
        assert(h_utv != 0u);
        DtEngineVoiceInput in{};
        in.dt = 1.0f / 60.0f; in.throttle = 0.65f; in.gear_mode = 2u; in.running_hint = 1u; in.active = 1u;
        in.override_speed_mps = -1.0f;
        lazy.update_voice(h_utv, in);
        int16_t spcm[2048]{};
        lazy.mix_pcm16_stereo(spcm, 1024u);
        for (int16_t s : spcm) assert(s == 0); // Clean silence while Loading!

        // Request alias tractor_diesel -> resolves to dozer_diesel owner (zero duplicate bank load!)
        const int32_t tr_idx = lazy.find_profile_index("tractor_diesel");
        const int32_t dz_idx = lazy.find_profile_index("dozer_diesel");
        assert(tr_idx >= 0 && dz_idx >= 0);
        assert(lazy.resolve_bank_owner_index(static_cast<uint32_t>(tr_idx)) == dz_idx);
        assert(lazy.request_profile_bank_load(static_cast<uint32_t>(tr_idx), &owner_out));
        assert(owner_out == static_cast<uint32_t>(dz_idx));
        assert(!lazy.request_profile_bank_load(static_cast<uint32_t>(dz_idx))); // Already queued via alias!

        // Register lazy custom bank metadata (zero WAVs read until requested!)
        assert(lazy.register_custom_profile("lazy_custom_diesel", "assets/audio/dozer_diesel", custom_cfg, nullptr));
        const int32_t lc_idx = lazy.find_profile_index("lazy_custom_diesel");
        assert(lc_idx >= 0 && lazy.profile_bank_state(static_cast<uint32_t>(lc_idx)) == dt_eng_mod::kBankUnloaded);
        assert(lazy.request_profile_bank_load(static_cast<uint32_t>(lc_idx), &owner_out));
        assert(owner_out == static_cast<uint32_t>(lc_idx));

        // Real background worker thread drains queued banks with release/acquire synchronization!
        std::vector<std::vector<uint8_t>> async_storage;
        std::atomic<uint32_t> banks_processed{0u};
        std::thread worker([&]() {
            while (!lazy.is_loader_shutting_down()) {
                const int32_t req = lazy.pop_next_bank_request();
                if (req >= 0) {
                    const uint32_t uidx = static_cast<uint32_t>(req);
                    const auto& p = lazy.profiles[uidx];
                    std::string dir = p.is_custom ? std::string(p.bank_dir)
                                                  : (std::string("assets/audio/") + (p.bank_dir[0] ? p.bank_dir : p.id));
                    load_real_bank(dir, lazy.profiles[uidx].bank, async_storage);
                    lazy.publish_bank_load_result(uidx, true);
                    banks_processed.fetch_add(1u, std::memory_order_acq_rel);
                } else {
                    std::this_thread::yield();
                }
            }
        });

        while (banks_processed.load(std::memory_order_acquire) < 3u) {
            lazy.update_voice(h_utv, in);
            std::this_thread::yield();
        }
        lazy.request_loader_shutdown();
        worker.join();

        // Only requested banks (utv_turbo_i3, dozer_diesel + its alias tractor_diesel, lazy_custom_diesel) loaded!
        assert(lazy.profile_bank_is_ready(static_cast<uint32_t>(utv_idx)));
        assert(lazy.profile_bank_is_ready(static_cast<uint32_t>(dz_idx)));
        assert(lazy.profile_bank_is_ready(static_cast<uint32_t>(tr_idx)));
        assert(lazy.profile_bank_is_ready(static_cast<uint32_t>(lc_idx)));
        // Unrequested banks (e.g. hauler_diesel, truck_v8, snowmobile_2t) MUST remain Unloaded!
        assert(lazy.profile_bank_state(static_cast<uint32_t>(lazy.find_profile_index("hauler_diesel"))) == dt_eng_mod::kBankUnloaded);
        assert(lazy.profile_bank_state(static_cast<uint32_t>(lazy.find_profile_index("truck_v8"))) == dt_eng_mod::kBankUnloaded);
        assert(lazy.count_loaded_banks() == 4u); // utv + dozer + tractor(alias) + lazy_custom

        // Update voice after async load -> clips bind & audio fades in cleanly (non-zero PCM)!
        for (int k = 0; k < 20; ++k) lazy.update_voice(h_utv, in);
        lazy.mix_pcm16_stereo(spcm, 1024u);
        int async_peak = 0;
        for (int16_t s : spcm) async_peak = std::max(async_peak, std::abs(static_cast<int>(s)));
        assert(async_peak > 400);

        // Failed bank publication stays Failed and rejects re-request
        const int32_t truck_idx = lazy.find_profile_index("truck_v8");
        assert(lazy.request_profile_bank_load(static_cast<uint32_t>(truck_idx)));
        assert(lazy.pop_next_bank_request() == truck_idx);
        lazy.publish_bank_load_result(static_cast<uint32_t>(truck_idx), false);
        assert(lazy.profile_bank_state(static_cast<uint32_t>(truck_idx)) == dt_eng_mod::kBankFailed);
        assert(!lazy.request_profile_bank_load(static_cast<uint32_t>(truck_idx)));
        lazy.release_voice(h_utv);
        std::printf("[PASS] On-demand async per-bank loading, Custom Only 0-bank startup, alias sharing & thread safety (peak=%d)\n", async_peak);
    }

    // 16) Shared undercarriage ContactKind routing, live wheels <-> tracks swap, & independent track_gain trim
    {
        // Baja Buggy (utv_turbo_i3) defaults to OffroadTires (wheels active, track strictly 0)
        uint32_t h_uv = pool.acquire_voice("utv_turbo_i3");
        assert(h_uv != 0u);
        uint32_t us = 0u, ug = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_uv, us, ug));
        DtEngineVoiceInput ui{};
        ui.dt = 1.0f / 60.0f; ui.throttle = 0.6f; ui.surface_gravel = 1.0f;
        ui.override_speed_mps = 12.0f; ui.gear_mode = 2u; ui.running_hint = 1u; ui.active = 1u;
        for (int k = 0; k < 20; ++k) pool.update_voice(h_uv, ui);
        assert(pool.voices[us].sim.active_contact == dt_eng::ContactKind::OffroadTires);
        assert(pool.voices[us].mixer.gravel_loop.clip.samples == pool.undercarriage_clips[2].samples);
        assert(pool.voices[us].mixer.gravel_loop.gain > 0.05f);
        assert(pool.voices[us].mixer.track_loop.gain == 0.0f);

        // Live per-frame contact_kind override switches cleanly to SteelTracks -> RubberTracks -> None
        ui.contact_kind = DT_ENG_CONTACT_STEEL_TRACKS;
        ui.override_speed_mps = 2.0f; // Slow crawler speed!
        for (int k = 0; k < 10; ++k) pool.update_voice(h_uv, ui);
        assert(pool.voices[us].sim.active_contact == dt_eng::ContactKind::SteelTracks);
        assert(pool.voices[us].mixer.track_loop.clip.samples == pool.undercarriage_clips[5].samples);
        assert(pool.voices[us].mixer.track_loop.gain > 0.15f);
        assert(pool.voices[us].mixer.gravel_loop.gain == 0.0f);

        // Independent track_gain trim mutes tracks without muting wheels
        pool.set_track_gain(0.0f);
        pool.update_voice(h_uv, ui);
        assert(pool.voices[us].mixer.track_loop.gain == 0.0f);
        ui.contact_kind = DT_ENG_CONTACT_MOTO_TIRES;
        ui.override_speed_mps = 14.0f;
        pool.update_voice(h_uv, ui);
        assert(pool.voices[us].mixer.gravel_loop.clip.samples == pool.undercarriage_clips[1].samples);
        assert(pool.voices[us].mixer.gravel_loop.gain > 0.04f);
        pool.set_track_gain(1.0f);

        // ContactKind::None silences rolling contact even with surface_gravel = 1.0
        ui.contact_kind = DT_ENG_CONTACT_NONE;
        pool.update_voice(h_uv, ui);
        assert(pool.voices[us].mixer.gravel_loop.gain == 0.0f && pool.voices[us].mixer.track_loop.gain == 0.0f);
        pool.release_voice(h_uv);

        // Built-in Dozer defaults to SteelTracks at slow crawler speed (2.0 m/s), Bandvagn to RubberTracks
        uint32_t h_dz = pool.acquire_voice("dozer_diesel");
        uint32_t dzs = 0u, dzg = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_dz, dzs, dzg));
        DtEngineVoiceInput dzi{};
        dzi.dt = 1.0f / 60.0f; dzi.throttle = 0.7f; dzi.surface_gravel = 1.0f;
        dzi.override_speed_mps = 2.0f; dzi.gear_mode = 1u; dzi.running_hint = 1u; dzi.active = 1u;
        for (int k = 0; k < 15; ++k) pool.update_voice(h_dz, dzi);
        assert(pool.voices[dzs].sim.active_contact == dt_eng::ContactKind::SteelTracks);
        assert(pool.voices[dzs].mixer.track_loop.gain > 0.15f && pool.voices[dzs].mixer.gravel_loop.gain == 0.0f);
        pool.release_voice(h_dz);

        uint32_t h_bv = pool.acquire_voice("bandvagn_v6");
        uint32_t bvs = 0u, bvg = 0u;
        assert(dt_eng_mod::EngineVoicePool::decode_handle(h_bv, bvs, bvg));
        dzi.override_speed_mps = 8.0f;
        for (int k = 0; k < 15; ++k) pool.update_voice(h_bv, dzi);
        assert(pool.voices[bvs].sim.active_contact == dt_eng::ContactKind::RubberTracks);
        assert(pool.voices[bvs].mixer.track_loop.clip.samples == pool.undercarriage_clips[4].samples);
        assert(pool.voices[bvs].mixer.track_loop.gain > 0.10f && pool.voices[bvs].mixer.gravel_loop.gain == 0.0f);
        pool.release_voice(h_bv);
        std::printf("[PASS] Shared undercarriage ContactKind routing & live wheels <-> tracks swap verified\n");
    }

    // 17) Click-free DSP: rapid 3D panning, voice deactivation fade-out, ContactKind swaps & overlapping retriggers
    {
        auto count_blk_clicks = [](const std::vector<int16_t>& mono, int blk) -> int {
            int clicks = 0;
            const int n = static_cast<int>(mono.size());
            for (int b = blk; b < n - 2; b += blk) {
                double loc = 0.0;
                for (int k = b - 16; k < b - 2; ++k) {
                    loc += std::fabs((static_cast<double>(mono[k + 1]) - 2.0 * mono[k] + mono[k - 1]) / 32768.0);
                }
                const double edge = std::max(
                    std::fabs((static_cast<double>(mono[b]) - 2.0 * mono[b - 1] + mono[b - 2]) / 32768.0),
                    std::fabs((static_cast<double>(mono[b + 1]) - 2.0 * mono[b] + mono[b - 1]) / 32768.0));
                if (edge > 0.025 && edge > (loc / 14.0 + 1e-5) * 8.0) ++clicks;
            }
            return clicks;
        };

        pool.reset_listener_velocity();
        pool.set_listener_pose(0.0f, 0.0f, 0.0f, 0.0f, 1.0f / 60.0f);
        uint32_t h_cl = pool.acquire_voice("utv_turbo_i3");
        assert(h_cl != 0u);
        DtEngineVoiceInput ci{};
        ci.dt = 1024.0f / 48000.0f;
        ci.throttle = 0.80f;
        ci.surface_gravel = 1.0f;
        ci.override_speed_mps = 14.0f;
        ci.gear_mode = 2u;
        ci.running_hint = 1u;
        ci.active = 1u;
        ci.world_pos[0] = 6.0f;
        for (int k = 0; k < 20; ++k) pool.update_voice(h_cl, ci);

        std::vector<int16_t> lch, rch;
        int16_t spcm[2048]{};
        for (int b = 0; b < 80; ++b) {
            // Sweep camera yaw rapidly + toggle contact kind + retrigger limiter + deactivate/reactivate voice
            const float yaw = static_cast<float>(b) * 0.45f;
            pool.set_listener_pose(0.0f, 0.0f, 0.0f, yaw, 1024.0f / 48000.0f);
            ci.contact_kind = (b < 25) ? DT_ENG_CONTACT_OFFROAD_TIRES
                            : (b < 50) ? DT_ENG_CONTACT_STEEL_TRACKS
                                       : DT_ENG_CONTACT_MOTO_TIRES;
            ci.active = (b >= 55 && b < 68) ? 0u : 1u;
            pool.update_voice(h_cl, ci);
            if (b == 14 || b == 16 || b == 18) pool.trigger_oneshot(h_cl, DT_ENG_SHOT_LIMITER, 1.0f);
            pool.mix_pcm16_stereo(spcm, 1024u);
            for (uint32_t f = 0; f < 1024u; ++f) {
                lch.push_back(spcm[f * 2u]);
                rch.push_back(spcm[f * 2u + 1u]);
            }
        }
        assert(count_blk_clicks(lch, 1024) == 0);
        assert(count_blk_clicks(rch, 1024) == 0);
        pool.release_voice(h_cl);
        std::printf("[PASS] Click-free rapid 3D panning, voice fade-out, ContactKind swap & limiter retriggers verified\n");
    }

    // 17) Verify init_custom_only_pool() & mix_float_stereo() parity for embedded Vehicle Framework mixing
    {
        static dt_eng_mod::EngineVoicePool cust{};
        cust.init_custom_only_pool();
        assert(cust.profile_count == 0u);
        assert(cust.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY);
        assert(cust.register_custom_profile("cust_v8", "dir", custom_cfg, &pool.profiles[6].bank));
        assert(cust.profile_count == 1u);
        uint32_t hc = cust.acquire_voice("cust_v8");
        assert(hc != 0u);
        DtEngineVoiceInput ci{};
        ci.dt = 1.0f / 60.0f; ci.throttle = 0.70f; ci.gear_mode = 2u; ci.running_hint = 1u; ci.active = 1u;
        ci.override_speed_mps = -1.0f; ci.world_pos[0] = 4.0f;
        for (int k = 0; k < 25; ++k) cust.update_voice(hc, ci);
        float fl[1024]{}, fr[1024]{};
        assert(cust.mix_float_stereo(fl, fr, 1024u));
        float fpk = 0.0f;
        for (uint32_t f = 0u; f < 1024u; ++f) {
            assert(std::isfinite(fl[f]) && std::isfinite(fr[f]));
            fpk = std::max(fpk, std::max(std::fabs(fl[f]), std::fabs(fr[f])));
        }
        assert(fpk > 0.005f && fpk < 2.0f);
        cust.runtime_muted = true;
        assert(!cust.mix_float_stereo(fl, fr, 1024u));
        for (uint32_t f = 0u; f < 1024u; ++f) assert(fl[f] == 0.0f && fr[f] == 0.0f);
        cust.release_voice(hc);
        std::printf("[PASS] Custom-only pool & mix_float_stereo verified (peak=%.4f)\n", fpk);
    }

    // 18) Replace Stock readiness gating, stock fallback, live drop-out/recovery, mode switches,
    //     bounded-rate logging, SDL3 window events & concurrent lock-free safety
    {
        // 18a) SDL3 window event classification: RESIZED (0x206) must NEVER trigger minimize mute!
        {
            bool min = false;
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowShown, min);
            assert(!min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowFocusGained, min);
            assert(!min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowResized, min);
            assert(!min); // Regression check: 0x206 is RESIZED, NOT MINIMIZED!
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMinimized, min);
            assert(min);  // 0x209 is true SDL_EVENT_WINDOW_MINIMIZED
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(0x208u /* METAL_VIEW_RESIZED */, min);
            assert(min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowRestored, min);
            assert(!min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMinimized, min);
            assert(min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMaximized, min);
            assert(!min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMinimized, min);
            assert(min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowFocusGained, min);
            assert(!min);
            // Resize, pixel-size change, fullscreen toggle, display change, focus loss, and occlusion
            // must NEVER latch minimize mute.
            for (uint32_t ev : {
                dt_eng_fallback::kSdlEventWindowResized,
                dt_eng_fallback::kSdlEventWindowPixelSizeChanged,
                dt_eng_fallback::kSdlEventWindowMoved,
                dt_eng_fallback::kSdlEventWindowExposed,
                dt_eng_fallback::kSdlEventWindowFocusLost,
                dt_eng_fallback::kSdlEventWindowDisplayChanged,
                dt_eng_fallback::kSdlEventWindowOccluded,
                dt_eng_fallback::kSdlEventWindowHidden,
                dt_eng_fallback::kSdlEventWindowEnterFullscreen,
                dt_eng_fallback::kSdlEventWindowLeaveFullscreen,
            }) {
                min = dt_eng_fallback::update_window_minimized_from_sdl_event(ev, min);
                assert(!min);
            }
            // Entering or leaving fullscreen directly from a minimized state clears minimize mute.
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMinimized, min);
            assert(min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowEnterFullscreen, min);
            assert(!min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowMinimized, min);
            assert(min);
            min = dt_eng_fallback::update_window_minimized_from_sdl_event(dt_eng_fallback::kSdlEventWindowLeaveFullscreen, min);
            assert(!min);

            // Audio device event classification: playback disconnect/format change triggers fallback;
            // playback add wakes retry cooldown; recording/mic device events are ignored.
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventAudioDeviceRemoved, false)
                   == dt_eng_fallback::AudioDeviceEventAction::PlaybackRemovedOrChanged);
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventAudioDeviceFormatChanged, false)
                   == dt_eng_fallback::AudioDeviceEventAction::PlaybackRemovedOrChanged);
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventAudioDeviceAdded, false)
                   == dt_eng_fallback::AudioDeviceEventAction::PlaybackAdded);
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventAudioDeviceRemoved, true)
                   == dt_eng_fallback::AudioDeviceEventAction::None);
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventAudioDeviceAdded, true)
                   == dt_eng_fallback::AudioDeviceEventAction::None);
            assert(dt_eng_fallback::classify_sdl_audio_device_event(dt_eng_fallback::kSdlEventWindowResized, false)
                   == dt_eng_fallback::AudioDeviceEventAction::None);
            std::printf("[PASS] SDL3 window/fullscreen/audio-device event classification verified\n");
        }

        // 18b) Bounded-rate failure & recovery log gate (no spam on repeated failures)
        {
            dt_eng_fallback::BoundedLogGate gate{};
            gate.reset(1800u, 5u);
            assert(gate.allow_failure(dt_eng_fallback::kOutOpenFailed, 10u));
            for (uint32_t t = 11u; t < 1809u; ++t) {
                assert(!gate.allow_failure(dt_eng_fallback::kOutOpenFailed, t));
            }
            // Different stage transitions immediately
            assert(gate.allow_failure(dt_eng_fallback::kOutResumeFailed, 100u));
            // Same stage suppressed until cooldown
            assert(!gate.allow_failure(dt_eng_fallback::kOutResumeFailed, 500u));
            // Cooldown elapsed -> allowed once
            assert(gate.allow_failure(dt_eng_fallback::kOutResumeFailed, 1900u));
            // Recovery emits once then suppresses repeat recovery notifications
            assert(gate.notify_recovered(1950u));
            assert(!gate.notify_recovered(1951u));
            // New failure after recovery logs immediately (emit #5 = session cap)
            assert(gate.allow_failure(dt_eng_fallback::kOutStalled, 2000u));
            // Session cap reached -> further failures & recoveries suppressed
            assert(!gate.allow_failure(dt_eng_fallback::kOutPutFailed, 5000u));
            assert(!gate.notify_recovered(6000u));
            assert(gate.total_emitted == 5u);
            std::printf("[PASS] Bounded-rate failure & recovery logging guard verified\n");
        }

        // 18c) Per-voice readiness gating across Loading, Failed, Missing mirror, Culled mirror,
        //      SDL stream failures/stalls, full readiness, live drop-out/recovery & mode switches
        {
            static dt_eng_mod::EngineVoicePool fb_pool{};
            fb_pool.init_builtin_profiles();
            fb_pool.settings.stock_mode = DT_ENG_STOCK_REPLACE;

            dt_eng_fallback::StockReadinessTable readiness{};
            dt_eng_fallback::StockMixAttenuator atten{};
            dt_eng_fallback::SdlOutputHealth health{};
            readiness.clear_all();
            atten.reset();
            health.reset();

            const uintptr_t kKeyHauler = 0x100100u;
            const uintptr_t kKeyDozer  = 0x100200u;
            const uintptr_t kKeyTruck  = 0x100300u;

            const auto run_mix_blocks = [&](uint32_t mode, const uintptr_t* keys, uint32_t count,
                                            uint32_t matched_mask, int blocks,
                                            float* out_sample_scales, float* out_cab_scales) {
                for (int b = 0; b < blocks; ++b) {
                    atten.begin_block(mode, readiness, keys, count, matched_mask, 32);
                    for (int s = 0; s < 32; ++s) {
                        for (uint32_t i = 0u; i < count; ++i) {
                            float smp = 1.0f, cab_a = 1.0f, cab_b = 1.0f;
                            atten.apply_to_voice_sample(i, smp, cab_a, cab_b);
                            assert(std::fabs(smp - cab_a) < 1e-6f && std::fabs(smp - cab_b) < 1e-6f);
                            if (b == blocks - 1 && s == 31) {
                                out_sample_scales[i] = smp;
                                out_cab_scales[i] = cab_a;
                            }
                        }
                    }
                    atten.end_block();
                }
            };

            const auto publish_from_mirrors = [&](const uint32_t handles[3], const uintptr_t keys[3], uint32_t n) {
                dt_eng_fallback::publish_stock_readiness(readiness, fb_pool, health, handles, keys, n);
            };

            DtEngineVoiceInput vi{};
            vi.dt = 1.0f / 60.0f;
            vi.throttle = 0.55f;
            vi.external_load = 0.35f;
            vi.override_speed_mps = -1.0f;
            vi.gear_mode = 2u;
            vi.running_hint = 1u;
            vi.active = 1u;
            vi.cab_camera = 1u;

            const int32_t hauler_idx = fb_pool.find_profile_index("hauler_diesel");
            const int32_t dozer_idx  = fb_pool.find_profile_index("dozer_diesel");
            assert(hauler_idx >= 0 && dozer_idx >= 0);

            // Queue hauler bank (Loading) and acquire mirror voice for hauler; dozer has Failed bank; truck has NO mirror!
            assert(fb_pool.request_profile_bank_load(static_cast<uint32_t>(hauler_idx)));
            assert(fb_pool.profile_bank_state(static_cast<uint32_t>(hauler_idx)) == dt_eng_mod::kBankLoading);
            assert(fb_pool.request_profile_bank_load(static_cast<uint32_t>(dozer_idx)));
            assert(fb_pool.pop_next_bank_request() == hauler_idx);
            assert(fb_pool.pop_next_bank_request() == dozer_idx);
            fb_pool.publish_bank_load_result(static_cast<uint32_t>(dozer_idx), false);
            assert(fb_pool.profile_bank_state(static_cast<uint32_t>(dozer_idx)) == dt_eng_mod::kBankFailed);

            const uint32_t h_hauler = fb_pool.acquire_voice("hauler_diesel", true, kKeyHauler);
            const uint32_t h_dozer  = fb_pool.acquire_voice("dozer_diesel", true, kKeyDozer);
            assert(h_hauler != 0u && h_dozer != 0u);
            const uint32_t mirror_handles[3] = {h_hauler, h_dozer, 0u}; // truck mirror intentionally missing!
            const uintptr_t stock_keys[3]    = {kKeyHauler, kKeyDozer, kKeyTruck};

            for (int k = 0; k < 10; ++k) {
                fb_pool.update_voice(h_hauler, vi);
                fb_pool.update_voice(h_dozer, vi);
            }
            int16_t spcm[2048]{};
            fb_pool.mix_pcm16_stereo(spcm, 1024u);

            // Case 1: Bank still Loading / Failed / Missing mirror -> Replace Stock MUST preserve stock (1.0)!
            health.on_stream_opened();
            assert(health.observe_queued_before_push(0, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(20480, 20480);
            assert(!health.is_producing_audio()); // Drain not observed yet!
            assert(health.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(24576, 8192);
            assert(health.is_producing_audio());

            assert(!dt_eng_fallback::is_mirror_voice_playable(fb_pool, h_hauler, kKeyHauler)); // Loading!
            assert(!dt_eng_fallback::is_mirror_voice_playable(fb_pool, h_dozer, kKeyDozer));   // Failed!
            assert(!dt_eng_fallback::is_mirror_voice_playable(fb_pool, 0u, kKeyTruck));        // Missing mirror!

            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            float ssc[3]{}, csc[3]{};
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && csc[0] == 1.0f); // Hauler bank Loading -> preserved
            assert(ssc[1] == 1.0f && csc[1] == 1.0f); // Dozer bank Failed -> preserved
            assert(ssc[2] == 1.0f && csc[2] == 1.0f); // Truck mirror missing -> preserved

            // Case 2: Hauler bank finishes loading, BUT SDL stream fails to open / resume -> STILL preserves stock!
            fb_pool.profiles[hauler_idx].bank = pool.profiles[hauler_idx].bank;
            fb_pool.publish_bank_load_result(static_cast<uint32_t>(hauler_idx), true);
            for (int k = 0; k < 10; ++k) fb_pool.update_voice(h_hauler, vi);
            fb_pool.mix_pcm16_stereo(spcm, 1024u);
            int rep_peak = 0;
            for (int16_t s : spcm) rep_peak = std::max(rep_peak, std::abs(static_cast<int>(s)));
            assert(rep_peak > 300); // Replacement audio is actually generated!
            assert(dt_eng_fallback::is_mirror_voice_playable(fb_pool, h_hauler, kKeyHauler));

            // Simulate SDL open failure -> output not producing -> stock preserved!
            health.on_failure(dt_eng_fallback::kOutOpenFailed);
            assert(!health.is_producing_audio());
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);

            // Simulate SDL resume failure -> stock preserved!
            health.on_failure(dt_eng_fallback::kOutResumeFailed);
            assert(!health.is_producing_audio());
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);

            // Simulate SDL open+resume ok, pushed frame 1, NOT yet draining -> STILL preserves stock!
            health.on_stream_opened();
            assert(health.observe_queued_before_push(0, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(20480, 20480);
            assert(!health.is_producing_audio());
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);

            // Case 3: SDL drains -> Hauler is fully ready (0.0f), while Dozer (Failed bank) & Truck (missing mirror) stay 1.0f!
            assert(health.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(24576, 8192);
            assert(health.is_producing_audio());
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            // Smooth ramp: after 1 block (32 samples) hauler is mid-ramp (no abrupt 1.0 -> 0.0 click!)
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 1, ssc, csc);
            assert(ssc[0] < 0.95f && ssc[0] > 0.70f);
            assert(ssc[1] == 1.0f && ssc[2] == 1.0f);
            // After 10 blocks (320 samples > 288 ramp) hauler reaches exact 0.0f (zero stock & cab bleed)!
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 10, ssc, csc);
            assert(ssc[0] == 0.0f && csc[0] == 0.0f);
            assert(ssc[1] == 1.0f && csc[1] == 1.0f);
            assert(ssc[2] == 1.0f && csc[2] == 1.0f);

            // The opt-in log reads the same readiness table and bank/mixer state
            // used above. It includes numeric evidence without exposing the keys.
            {
                dt_eng_diag::StockSnapshot stock;
                stock.fresh = stock.audio_present = stock.mutex_acquired = true;
                stock.stock_voices = 3u;
                stock.observe(800.0f, 0.0f, true, true, true, 810.0f, 820.0f);
                stock.observe(700.0f, 1.0f, true, false, true, 250.0f, 680.0f);
                char line[768];
                dt_eng_diag::format_health(line, stock, fb_pool, health, readiness, 2u);
                assert(std::strstr(line, "mode=2 user_muted=0 runtime_muted=0"));
                assert(std::strstr(line, "snapshot=1 audio=1 lock=1 stock=3 matched=2 eligible=2 running=2"));
                assert(std::strstr(line, "rpm_max=800 starter_max_milli=1000 rpm_target_max=810 idle_max=820"));
                assert(std::strstr(line, "mirrors=2 mixed=1 ready=1 banks_ready=1 banks_loading=0 banks_failed=1"));
                assert(std::strstr(line, "active_output=1 stream_open=1 draining=1 pushed=1 queued=24576 last_fail_stage=0 audible=1 peak_pcm=1 win_min=0"));
                assert(!std::strstr(line, "100100") && !std::strstr(line, "hauler"));
                char short_line[8];
                dt_eng_diag::format_health(short_line, stock, fb_pool, health, readiness, 2u);
                assert(short_line[7] == '\0');

                dt_eng_fallback::publish_stock_readiness(readiness, fb_pool, health, mirror_handles, stock_keys, 3u, true);
                run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
                assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);
                dt_eng_diag::format_health(line, stock, fb_pool, health, readiness, 2u);
                assert(std::strstr(line, " ready=0 "));
                publish_from_mirrors(mirror_handles, stock_keys, 3u);
                run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
                assert(ssc[0] == 0.0f);
            }

            // An explicitly muted or zero-gain replacement must not silence stock.
            const float saved_master_gain = fb_pool.settings.master_gain;
            for (uint32_t muted_case = 0u; muted_case < 2u; ++muted_case) {
                fb_pool.settings.muted = (muted_case == 0u);
                fb_pool.settings.master_gain = (muted_case == 1u) ? 0.0f : saved_master_gain;
                publish_from_mirrors(mirror_handles, stock_keys, 3u);
                run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
                assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);
            }
            fb_pool.settings.muted = false;
            fb_pool.settings.master_gain = saved_master_gain;
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f);

            // Case 4: Live mode switches Replace (0.0) -> Blend (0.55 ready / 1.0 unready) -> Off (1.0) -> Replace (0.0)
            fb_pool.settings.stock_mode = DT_ENG_STOCK_BLEND;
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_BLEND, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(std::fabs(ssc[0] - 0.55f) < 1e-5f && std::fabs(csc[0] - 0.55f) < 1e-5f);
            assert(ssc[1] == 1.0f && ssc[2] == 1.0f); // Unready voices preserve 100% stock in Blend too!

            fb_pool.settings.stock_mode = DT_ENG_STOCK_CUSTOM_ONLY;
            readiness.clear_all();
            run_mix_blocks(DT_ENG_STOCK_CUSTOM_ONLY, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);
            assert(!atten.has_any_attenuated());

            fb_pool.settings.stock_mode = DT_ENG_STOCK_REPLACE;
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f && ssc[1] == 1.0f && ssc[2] == 1.0f);

            // Case 5: AudioVoice vector reorder preserves cur_scale by Machine* key; new vehicle starts at 1.0f!
            const uintptr_t shifted_keys[3] = {kKeyDozer, kKeyHauler, 0x999900u};
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, shifted_keys, 3u, 0x7u, 1, ssc, csc);
            assert(ssc[0] == 1.0f); // Dozer moved to slot 0: stays 1.0f (did NOT inherit old slot 0's 0.0f!)
            assert(ssc[1] == 0.0f); // Hauler moved to slot 1: stays 0.0f seamlessly (no stock blip!)
            assert(ssc[2] == 1.0f); // Brand-new unready machine in slot 2: starts at 1.0f!

            // Restore original ordering for drop-out tests
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 1, ssc, csc);
            assert(ssc[0] == 0.0f);

            // Case 6: Live drop-out mid-play (SDL push error, get_queued < 0, muted) -> restores stock cleanly, then recovers!
            assert(health.observe_queued_before_push(-1, 1.0f / 60.0f) == dt_eng_fallback::kOutGetQueuedFailed);
            health.on_failure(dt_eng_fallback::kOutPutFailed);
            readiness.clear_all();
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && csc[0] == 1.0f);

            // Stream recovers: opens, resumes, pushes, drains -> Replace re-engages!
            health.on_stream_opened();
            assert(health.observe_queued_before_push(0, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(20480, 20480);
            assert(health.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(24576, 8192);
            assert(health.is_producing_audio());
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f && csc[0] == 0.0f);

            // Runtime or user mute clears readiness so stock audio is never suppressed while muted
            fb_pool.runtime_muted = true;
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && csc[0] == 1.0f);
            fb_pool.runtime_muted = false;
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f && csc[0] == 0.0f);

            // Culled mirror voice (beyond closest-12 mix budget) is NOT marked playable -> stock preserved!
            {
                std::vector<uint32_t> crowd;
                for (uint32_t c = 0u; c < dt_eng_mod::kMaxMixedVoices; ++c) {
                    uint32_t hc = fb_pool.acquire_voice("hauler_diesel", true, static_cast<uintptr_t>(0x200000u + c * 0x10u));
                    assert(hc != 0u);
                    crowd.push_back(hc);
                    DtEngineVoiceInput ci = vi;
                    ci.cab_camera = 0u;
                    ci.world_pos[0] = 2.0f + static_cast<float>(c);
                    for (int k = 0; k < 5; ++k) fb_pool.update_voice(hc, ci);
                }
                const uintptr_t kKeyFar = 0x20FF00u;
                uint32_t h_far = fb_pool.acquire_voice("hauler_diesel", true, kKeyFar);
                assert(h_far != 0u);
                DtEngineVoiceInput fi = vi;
                fi.cab_camera = 0u;
                fi.world_pos[0] = 95.0f; // Further than all 12 closer voices -> culled from top-12 mix!
                for (int k = 0; k < 5; ++k) fb_pool.update_voice(h_far, fi);
                fb_pool.mix_pcm16_stereo(spcm, 1024u);
                assert(!dt_eng_fallback::is_mirror_voice_playable(fb_pool, h_far, kKeyFar));
                fb_pool.release_voice(h_far);
                for (uint32_t hc : crowd) fb_pool.release_voice(hc);
                // Re-mix original hauler back into active_in_mix
                fb_pool.update_voice(h_hauler, vi);
                fb_pool.mix_pcm16_stereo(spcm, 1024u);
                assert(dt_eng_fallback::is_mirror_voice_playable(fb_pool, h_hauler, kKeyHauler));
            }

            // Case 7: Silent SDL stall mid-play (queued stuck at 24576 for >= 0.50s) -> detected & stock restored!
            dt_eng_fallback::OutputFailStage st_rc = dt_eng_fallback::kOutOk;
            for (int f = 0; f < 35; ++f) {
                st_rc = health.observe_queued_before_push(24576, 1.0f / 60.0f);
                if (st_rc != dt_eng_fallback::kOutOk) break;
                health.record_after_push(24576, 0);
            }
            assert(st_rc == dt_eng_fallback::kOutStalled);
            health.on_failure(st_rc);
            readiness.clear_all();
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 1.0f && csc[0] == 1.0f);

            // Case 8: Audio-thread stale-pump watchdog (main thread stops publishing for > 500 ms -> auto-restores stock!)
            health.on_stream_opened();
            assert(health.observe_queued_before_push(0, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(20480, 20480);
            assert(health.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
            health.record_after_push(24576, 8192);
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f);
            // Advance 800 blocks * 32 frames = 25600 frames (> 24000 watchdog) with ZERO publish() calls!
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 800, ssc, csc);
            assert(ssc[0] == 1.0f && csc[0] == 1.0f);
            // Fresh main-thread publish immediately re-engages Replace Stock!
            publish_from_mirrors(mirror_handles, stock_keys, 3u);
            run_mix_blocks(DT_ENG_STOCK_REPLACE, stock_keys, 3u, 0x7u, 12, ssc, csc);
            assert(ssc[0] == 0.0f && csc[0] == 0.0f);

            // Successive ready frames can contain completely different machines.
            {
                dt_eng_fallback::StockReadinessTable table{};
                std::atomic<bool> start{false}, finished{false};
                std::thread reader([&]() {
                    uintptr_t keys[32]{};
                    uint32_t count{}, seq{};
                    start.store(true, std::memory_order_release);
                    do {
                        if (!table.snapshot_ready_keys(keys, count, seq)) continue;
                        assert(count == 32);
                        for (uint32_t j = 1; j < count; ++j) assert(keys[j] == keys[0] + j);
                    } while (!finished.load(std::memory_order_acquire));
                });
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                for (uintptr_t frame = 1; frame <= 30000; ++frame) {
                    uintptr_t keys[32]{};
                    for (uint32_t j = 0; j < 32; ++j) keys[j] = frame * 32 + j;
                    table.publish(true, keys, 0xffffffffu);
                }
                finished.store(true, std::memory_order_release);
                reader.join();
                uintptr_t keys[32]{};
                uint32_t count{}, seq{};
                assert(table.snapshot_ready_keys(keys, count, seq));
                assert(count == 32 && keys[31] == 30000 * 32 + 31);
                table.clear_all();
                assert(!table.snapshot_ready_keys(keys, count, seq) && count == 0);
            }

            // Case 9: Concurrent main-thread writer & audio-thread reader stress test (ASan+UBSan race check)
            {
                std::atomic<bool> stop_reader{false};
                std::thread audio_reader([&]() {
                    dt_eng_fallback::StockMixAttenuator local_atten{};
                    local_atten.reset();
                    while (!stop_reader.load(std::memory_order_acquire)) {
                        local_atten.begin_block(DT_ENG_STOCK_REPLACE, readiness, stock_keys, 3u, 0x7u, 32);
                        for (int s = 0; s < 32; ++s) {
                            float smp = 0.5f, ca = 0.25f, cb = -0.25f;
                            local_atten.apply_to_voice_sample(0u, smp, ca, cb);
                            assert(std::isfinite(smp) && smp >= 0.0f && smp <= 0.5f + 1e-6f);
                        }
                        local_atten.end_block();
                    }
                });
                for (int iter = 0; iter < 2000; ++iter) {
                    if ((iter & 1) == 0) {
                        publish_from_mirrors(mirror_handles, stock_keys, 3u);
                    } else {
                        readiness.clear_all();
                    }
                }
                stop_reader.store(true, std::memory_order_release);
                audio_reader.join();
            }

            fb_pool.release_voice(h_hauler);
            fb_pool.release_voice(h_dozer);

            // Case 10: Stock-truck profile dispatch & startup -> idle -> shutdown state transitions
            assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("truck"), "truck_v8"));
            assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("truck_2"), "truck_v8"));
            assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hooklift"), "hauler_diesel"));
            assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hooklift_2"), "hauler_diesel"));
            assert(dt_eng_mod::str_eq(dt_eng_mod::match_stock_machine_profile("hauler"), "hauler_diesel"));
            assert(dt_eng_mod::match_stock_machine_profile("walker") == nullptr);
            assert(dt_eng_mod::match_stock_machine_profile("tipping_trailer") == nullptr);
            assert(dt_eng_mod::match_stock_machine_profile("forward_station") == nullptr);
            // Stock Pickup Truck (700 RPM idle) & Hooklift (600 RPM idle) crank -> idle -> shutdown
            assert(dt_eng_fallback::stock_engine_active(1.0f, 0.0f, 700.0f));
            assert(dt_eng_fallback::stock_engine_active(0.0f, 700.0f, 700.0f));
            assert(!dt_eng_fallback::stock_engine_active(0.0f, 0.0f, 700.0f));
            assert(dt_eng_fallback::stock_engine_active(1.0f, 0.0f, 600.0f));
            assert(dt_eng_fallback::stock_engine_active(0.0f, 600.0f, 600.0f));
            assert(!dt_eng_fallback::stock_engine_active(0.0f, 350.0f, 600.0f));
            // StockMixAttenuator::is_key_attenuated tracks attenuated keys until ramp returns to 1.0
            {
                dt_eng_fallback::StockMixAttenuator att{};
                att.reset();
                dt_eng_fallback::StockReadinessTable rt{};
                uintptr_t ks[32]{};
                ks[0] = 0x9001u;
                rt.publish(true, ks, 1u);
                att.begin_block(DT_ENG_STOCK_REPLACE, rt, ks, 1u, 1u, 32);
                float smp = 1.0f, ca = 1.0f, cb = 1.0f;
                for (int i = 0; i < 32; ++i) att.apply_to_voice_sample(0u, smp, ca, cb);
                assert(att.is_key_attenuated(0x9001u));
                assert(!att.is_key_attenuated(0x9002u));
                rt.clear_all();
                for (int b = 0; b < 12; ++b) {
                    att.begin_block(DT_ENG_STOCK_REPLACE, rt, ks, 1u, 1u, 32);
                    for (int i = 0; i < 32; ++i) att.apply_to_voice_sample(0u, smp, ca, cb);
                }
                assert(!att.is_key_attenuated(0x9001u));
            }
            // Case 11: Nonzero audible PCM gating, silent-PCM fallback, device disconnect/add & clear failure
            {
                // measure_pcm16_peak must handle nullptr, zeros, negative values, and INT16_MIN without UB.
                assert(dt_eng_fallback::measure_pcm16_peak(nullptr, 8u) == 0u);
                const int16_t zeros[4] = {0, 0, 0, 0};
                assert(dt_eng_fallback::measure_pcm16_peak(zeros, 4u) == 0u);
                const int16_t extreme[4] = {0, -1234, 500, std::numeric_limits<int16_t>::min()};
                assert(dt_eng_fallback::measure_pcm16_peak(extreme, 4u) == 32768u);

                dt_eng_fallback::SdlOutputHealth sh{};
                sh.on_stream_opened();
                assert(sh.observe_queued_before_push(0, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
                // Pushing all-zero PCM on a fresh stream MUST NOT mark output as producing audio even after drain!
                sh.record_after_push(20480, 20480, 0u);
                assert(sh.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
                sh.record_after_push(20480, 4096, 0u);
                assert(sh.stream_open && sh.stream_draining && sh.pushed_any && !sh.audible_pcm);
                assert(!sh.is_producing_audio());

                // ReplaceLossLog must distinguish silent-pcm from sdl-not-ready!
                dt_eng_diag::ReplaceLossLog rlog{};
                rlog.previous_mask = 1u;
                dt_eng_diag::StockSnapshot snap{};
                snap.audio_present = snap.mutex_acquired = true;
                snap.continuing_mask = 1u;
                char dline[768];
                rlog.format(dline, snap, 0u, true, sh);
                assert(std::strstr(dline, "gate=silent-pcm") != nullptr);
                assert(std::strstr(dline, "audible=0 peak_pcm=0") != nullptr);

                // Nonzero PCM immediately enables is_producing_audio()!
                assert(sh.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
                sh.record_after_push(20480, 4096, 2400u);
                assert(sh.is_producing_audio() && sh.last_peak_pcm == 2400u);

                // Sustained all-zero PCM (>= 150 ms = ~8 chunks of 4096 B) revokes audible_pcm!
                for (int c = 0; c < 8; ++c) {
                    assert(sh.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
                    sh.record_after_push(20480, 4096, 0u);
                }
                assert(!sh.audible_pcm && !sh.is_producing_audio());

                // Restore audible PCM, then simulate playback device disconnect -> immediate 0-ms drain revoke!
                sh.record_after_push(20480, 4096, 1800u);
                assert(sh.is_producing_audio());
                sh.on_device_changed();
                assert(sh.stream_open && !sh.stream_draining && !sh.is_producing_audio());
                // If migrated/healthy stream drains next frame, it recovers immediately!
                assert(sh.observe_queued_before_push(16384, 1.0f / 60.0f) == dt_eng_fallback::kOutOk);
                sh.record_after_push(20480, 4096, 1800u);
                assert(sh.is_producing_audio());

                // Clear-stream failure sets kOutClearFailed and retry cooldown; playback device add clears cooldown!
                sh.on_failure(dt_eng_fallback::kOutClearFailed);
                assert(!sh.is_producing_audio() && sh.last_fail_stage == dt_eng_fallback::kOutClearFailed);
                assert(std::strstr(dt_eng_fallback::output_fail_stage_name(dt_eng_fallback::kOutClearFailed), "ClearAudioStream") != nullptr);
                assert(sh.retry_cooldown_frames == dt_eng_fallback::kAudioRetryCooldownFrames);
                sh.on_device_added();
                assert(sh.retry_cooldown_frames == 0u && sh.can_attempt_open());
            }
            std::printf("[PASS] Replace Stock per-voice & SDL output readiness gating, fallback, recovery & lock-free stress verified\n");
        }
    }

    std::printf("ALL ENGINE SOUNDS MOD UNIT & 40-VOICE STEREO STRESS TESTS PASSED! (mix_peak=%d dist35m_peak=%d)\n", peak, dist_peak);
    return 0;
}
