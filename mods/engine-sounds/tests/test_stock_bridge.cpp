#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace dt_control_settings {
bool file_missing(const char*) { return false; }
uint64_t now_ms;
uint64_t clock_ms() { return now_ms; }
}

// Exercise the DLL callbacks with an in-memory stock audio manager and a draining SDL queue.
#define memcpy test_audio_memcpy
#define memset test_audio_memset
#define memmove test_audio_memmove
#define DT_ENGINE_SOUNDS_VERSION "test"
#include "../src/plugin_main.cpp"
#undef memmove
#undef memset
#undef memcpy

extern "C" {
void* CreateFileW(const char16_t* path, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*) {
    std::string name;
    for (; *path; ++path) name += *path == u'\\' ? '/' : static_cast<char>(*path);
    return std::fopen(name.c_str(), "rb");
}
uint32_t GetFileSize(void* file, uint32_t* hi) {
    auto* f = static_cast<FILE*>(file);
    *hi = 0;
    assert(std::fseek(f, 0, SEEK_END) == 0);
    const long size = std::ftell(f);
    std::rewind(f);
    return static_cast<uint32_t>(size);
}
int32_t ReadFile(void* f, void* dst, uint32_t n, uint32_t* got, void*) {
    *got = std::fread(dst, 1, n, static_cast<FILE*>(f));
    return *got == n;
}
int32_t CloseHandle(void* f) { return std::fclose(static_cast<FILE*>(f)) == 0; }
void* VirtualAlloc(void*, size_t size, uint32_t, uint32_t) { return std::malloc(size); }
int32_t VirtualFree(void* p, size_t, uint32_t) { std::free(p); return 1; }
void* CreateEventW(void*, int32_t, int32_t, const char16_t*) { return nullptr; }
void* CreateThread(void*, size_t, uint32_t(*)(void*), void*, uint32_t, uint32_t*) { std::abort(); }
int32_t SetEvent(void*) { std::abort(); }
uint32_t WaitForSingleObject(void*, uint32_t) { std::abort(); }
int32_t DisableThreadLibraryCalls(void*) { std::abort(); }
}

namespace {
alignas(16) uint8_t manager[0xF000]{};
alignas(16) uint8_t voices[44 * 0x1B60]{};
uint8_t* matched;
uint8_t* matched2;
float stock2;
struct StockLayout {
    size_t mute, lock, vector, stride, cab, left, right, rpm, target, load, starter, idle, resonance;
};
StockLayout layout;
int queued, nonzero;
float stock;
bool queue_error;
unsigned loss_count;
std::string last_loss;

void capture(uint32_t level, const char* tag, const char* message) {
    std::string line(message);
    assert(!line.starts_with("Audio health:"));
    if (!line.starts_with("Replace readiness lost:")) return;
    assert(level == DT_LOG_INFO && std::strcmp(tag, kLogTag) == 0);
    ++loss_count;
    last_loss = line;
    assert(line.find("0x") == std::string::npos);
    assert(line.find("hauler") == std::string::npos && line.find("dozer") == std::string::npos
           && line.find("truck") == std::string::npos && line.find("hooklift") == std::string::npos);
}

template<class T>
T& field(uint8_t* p, size_t offset) { return *reinterpret_cast<T*>(p + offset); }

int WIN_ABI checked_mutex(void* lock) {
    assert(lock == manager + layout.lock);
    return 0;
}
void WIN_ABI checked_unlock(void* lock) { checked_mutex(lock); }
int WIN_ABI queue_size(void*) { return queue_error ? -1 : queued; }
void* WIN_ABI reopen(uint32_t, const SdlAudioSpec*, void*, void*) {
    queued = 0;
    return &queued;
}
bool WIN_ABI resume(void*) { return true; }
bool WIN_ABI put(void*, const void* src, int bytes) {
    const auto* samples = static_cast<const int16_t*>(src);
    for (int i = 0; i < bytes / 2; ++i) nonzero += samples[i] != 0;
    queued += bytes;
    return true;
}
float WIN_ABI sample_engine(void*, void* raw) {
    auto* v = static_cast<uint8_t*>(raw);
    field<float>(v, layout.resonance) = field<float>(v, layout.resonance + 4) = 1.f;
    return 1.f;
}
float WIN_ABI mix_block(void* audio, int frames) {
    for (int i = 0; i < frames; ++i) {
        assert(hook_sample_engine(audio, voices) == 1.f);
        stock = hook_sample_engine(audio, matched);
        assert(field<float>(matched, layout.resonance) == stock && field<float>(matched, layout.resonance + 4) == stock);
        if (matched2) {
            stock2 = hook_sample_engine(audio, matched2);
            assert(field<float>(matched2, layout.resonance) == stock2 && field<float>(matched2, layout.resonance + 4) == stock2);
        }
    }
    return 0.75f;
}

void tick() {
    dt_control_settings::now_ms += 21;
    nonzero = 0;
    queued = queued >= 4096 ? queued - 4096 : 0;
    DtCamera camera{};
    hook_update_camera(manager, nullptr, &camera, nullptr, 1024.f / 48000.f, nullptr, 0);
    hook_scene_post(nullptr, nullptr, nullptr);
    for (int i = 0; i < 32; ++i) assert(hook_audio_mix_block(manager, 32) == 0.75f);
}

void exercise_stock_bridge(int build, const char* machine) {
    // Keep these fixture layouts independent of the DLL's build table.
    const bool size_abi = build >= 27601761;
    if (build >= 27601761)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B60, 0xEFCC, 0x6C, 0x78, 0x80, 0x84, 0x8C, 0xFC, 0x2B0, 0x1A7C};
    else if (build >= 27290801)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B20, 0xEFCC, 0x6C, 0x78, 0x80, 0x84, 0x8C, 0xFC, 0x2B0, 0x1A3C};
    else if (build == 27267753)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B00, 0xEFCC, 0x54, 0x60, 0x68, 0x6C, 0x74, 0xE4, 0x298, 0x1A1C};
    else
        layout = {0x1A98, 0x1AB8, 0x1B40, 0x1AE0, 0xEF0C, 0x40, 0x4C, 0x54, 0x58, 0x60, 0xD0, 0x270, 0x19FC};
    matched = voices + layout.stride;
    matched2 = nullptr;
    field<uint8_t*>(manager, layout.vector) = voices;
    if (size_abi) field<size_t>(manager, layout.vector + 8) = 2u;
    else field<uint8_t*>(manager, layout.vector + 8) = voices + 2 * layout.stride;
    field<int32_t>(manager, layout.cab + 4) = 1;
    field<void*>(matched, 0) = matched;
    field<void*>(matched, 0x30) = matched;
    field<const char*>(matched, 0x10) = machine;
    field<size_t>(matched, 0x18) = std::strlen(machine);
    field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.6f;
    const float idle = std::strcmp(machine, "dozer") == 0 ? 732.f
                     : std::strcmp(machine, "truck") == 0 ? 700.f
                     : std::strcmp(machine, "hooklift") == 0 ? 600.f : 680.f;
    field<float>(matched, layout.idle) = idle;
    field<float>(matched, layout.rpm) = field<float>(matched, layout.target) = 250.f;
    g_pool.settings.master_gain = 1.f;
    g_stock_audio_obj = manager;
    g_audio_mutex_lock = checked_mutex;
    g_audio_mutex_unlock = checked_unlock;
    g_orig_sample_engine = reinterpret_cast<void*>(&sample_engine);
    g_orig_audio_mix_block = reinterpret_cast<void*>(&mix_block);
    g_audio_stream = &queued;
    g_sdl_open_audio = reopen;
    g_sdl_resume_audio = resume;
    g_sdl_get_queued = queue_size;
    g_sdl_put_audio = put;
    g_output_health.on_stream_opened();
    assert(!g_diagnostics_logging);

    tick();
    assert(stock == 1.f && g_stock_snapshot.running == 0 && g_stock_snapshot.max_rpm == 250);
    const auto job = g_pool.pop_next_bank_request();
    const char* bank = dt_eng_mod::match_stock_machine_profile(machine);
    assert(bank != nullptr);
    assert(job == g_pool.find_profile_index(bank) && job >= 0);
    process_single_bank_request(job);
    assert(g_owned_alloc_count == 17 + 5);
    field<float>(matched, layout.starter) = 1.f;
    // Starter disengages on ignition. RPM takes several blocks to catch up with the target.
    for (int frame = 0; frame < 320; ++frame) {
        manager[layout.cab] = frame >= 160;
        if (frame == 15) {
            field<float>(matched, layout.starter) = 0.f;
            field<float>(matched, layout.target) = idle;
        }
        if (frame == 18) field<float>(matched, layout.rpm) = idle;
        tick();
        assert(!g_pool.voices[0].mixer.stop_shot.active);
        if (frame == 0) assert(g_pool.voices[0].mixer.start_shot.active);
        if (frame > 80) {
            const auto& mixer = g_pool.voices[0].mixer;
            assert(!mixer.start_shot.active);
            assert(mixer.idle_ext.cur_gain > 0.0005f || mixer.idle_cab.cur_gain > 0.0005f);
        }
        if (frame > 5) {
            assert(g_stock_snapshot.running == 1);
            if (frame >= 18) {
                assert(g_stock_snapshot.max_rpm == idle && g_stock_snapshot.max_starter_milli == 0);
                assert(g_stock_snapshot.max_rpm_target == idle && g_stock_snapshot.max_idle_rpm == idle);
            }
            assert(g_stock_snapshot.in_cab == manager[layout.cab]);
            assert(stock == 0.f && nonzero > 0);
        }
    }
    field<float>(matched, layout.load) = 0.8f;
    field<float>(matched, layout.rpm) = field<float>(matched, layout.target) = 1500.f;
    for (int i = 0; i < 61; ++i) tick();
    assert(g_stock_snapshot.max_rpm == 1500 && g_mirror_snaps[0].load == 0.8f);
    assert(stock == 0.f && nonzero > 0);
    assert(loss_count == 0);

    field<float>(matched, layout.load) = 0.f;
    field<float>(matched, layout.rpm) = field<float>(matched, layout.target) = idle;
    for (int i = 0; i < 192; ++i) {
        tick();
        assert(stock == 0.f && nonzero > 0 && loss_count == 0);
    }

    // True shutdown clears the RPM target while smoothed RPM is still high.
    field<float>(matched, layout.target) = 0.f;
    tick();
    assert(g_pool.voices[0].mixer.stop_shot.active);
    assert(stock == 0.f && nonzero > 0 && loss_count == 0);
    for (int i = 0; i < 120 && stock == 0.f; ++i) tick();
    assert(stock == 1.f && loss_count == 1);
    assert(last_loss.find("gate=mirror-inactive") != std::string::npos);
    assert(last_loss.find("stream_open=1 draining=1 pushed=1 last_fail_stage=0") != std::string::npos);
    assert(last_loss.find("prior_ready=1 ready=0 matched=1 eligible=1 running=0 spinning=1") != std::string::npos);
    assert(last_loss.find("lost_coasting=1") != std::string::npos);
    for (int i = 0; i < 300; ++i) tick();
    assert(stock == 1.f && !nonzero && loss_count == 1);
    field<float>(matched, layout.target) = idle;
    tick();
    assert(stock == 0.f && nonzero > 0);

    // Releasing an exterior voice at the gain threshold and bringing it back
    // must not blame SDL. Rapid gain changes share a single log budget.
    manager[layout.cab] = 0;
    for (int i = 0; i < 3; ++i) {
        field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.f;
        tick();
        assert(stock == 1.f && !nonzero && loss_count == 2);
        assert(last_loss.find("gate=low-gain") != std::string::npos);
        assert(last_loss.find("matched=1 eligible=0 running=1 spinning=1") != std::string::npos);
        field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.6f;
        tick();
        assert(stock == 0.f && nonzero > 0);
    }
    dt_control_settings::now_ms += dt_eng_diag::HealthLogGate::kIntervalMs;
    queue_error = true;
    tick();
    assert(stock == 1.f && !nonzero && loss_count == 3);
    assert(last_loss.find("gate=sdl-not-ready") != std::string::npos);
    assert(last_loss.find("last_fail_stage=4") != std::string::npos);
    queue_error = false;
    for (uint32_t i = 0; i < dt_eng_fallback::kAudioRetryCooldownFrames; ++i) {
        tick();
        assert(stock == 1.f && !nonzero);
    }
    tick();
    assert(stock == 1.f && nonzero > 0); // First push, no drain yet.
    tick();
    assert(stock == 0.f && nonzero > 0 && loss_count == 3);

    dt_control_settings::now_ms += dt_eng_diag::HealthLogGate::kIntervalMs;
    manager[layout.mute] = 1;
    tick();
    assert(stock == 1.f && nonzero == 0 && loss_count == 3);
    manager[layout.mute] = 0;
    tick();
    assert(stock == 0.f && nonzero > 0);
    g_pool.settings.stock_mode = DT_ENG_STOCK_BLEND;
    publish_stock_mode();
    tick();
    assert(stock == 0.55f && nonzero > 0);
    field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.f;
    tick();
    assert(stock == 1.f && !nonzero && loss_count == 3);
    field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.6f;
    g_pool.settings.stock_mode = DT_ENG_STOCK_REPLACE;
    publish_stock_mode();
    tick();
    assert(stock == 0.f && nonzero > 0);
    // Normal dismount at low RPM must restore stock quietly. A starter
    // that never reaches idle at the same RPM must still be diagnosable.
    field<float>(matched, layout.target) = 0.f;
    field<float>(matched, layout.rpm) = 92.f;
    for (int i = 0; i < 150; ++i) tick();
    assert(stock == 1.f && nonzero == 0 && loss_count == 3);
    field<float>(matched, layout.rpm) = 0.f;
    tick();
    assert(stock == 1.f && nonzero == 0 && loss_count == 3);
    field<float>(matched, layout.rpm) = 92.f;
    field<float>(matched, layout.starter) = 1.f;
    for (int i = 0; i < 30; ++i) tick();
    assert(stock == 0.f && nonzero > 0);
    field<float>(matched, layout.starter) = 0.f;
    for (int i = 0; i < 150; ++i) tick();
    assert(stock == 1.f && loss_count == 4);
    assert(last_loss.find("rpm_max=92") != std::string::npos);
    release_owned_allocs();
}

// Verify cold-start -> starter disengage -> idle in Replace mode for stock Pickup Truck ("truck" -> truck_v8)
// and Hooklift ("hooklift" -> hauler_diesel) placed past index 31 behind walkers/trailers/parked machines.
void exercise_stock_trucks_crowded_world(int build) {
    clear_stock_mirror_slots();
    g_pool.init_builtin_profiles();
    g_pool.settings.stock_mode = DT_ENG_STOCK_REPLACE;
    g_pool.settings.master_gain = 1.f;
    publish_stock_mode();
    g_stock_readiness.clear_all();
    g_mix_atten.reset();
    g_output_health.reset();
    g_output_health.on_stream_opened();
    g_replace_loss = {};
    g_stock_snapshot = {};
    loss_count = 0;
    last_loss.clear();
    queued = 0;
    queue_error = false;
    std::memset(manager, 0, sizeof(manager));
    std::memset(voices, 0, sizeof(voices));

    const bool size_abi = build >= 27601761;
    if (build >= 27601761)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B60, 0xEFCC, 0x6C, 0x78, 0x80, 0x84, 0x8C, 0xFC, 0x2B0, 0x1A7C};
    else if (build >= 27290801)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B20, 0xEFCC, 0x6C, 0x78, 0x80, 0x84, 0x8C, 0xFC, 0x2B0, 0x1A3C};
    else if (build == 27267753)
        layout = {0x1AD0, 0x1AF0, 0x1B78, 0x1B00, 0xEFCC, 0x54, 0x60, 0x68, 0x6C, 0x74, 0xE4, 0x298, 0x1A1C};
    else
        layout = {0x1A98, 0x1AB8, 0x1B40, 0x1AE0, 0xEF0C, 0x40, 0x4C, 0x54, 0x58, 0x60, 0xD0, 0x270, 0x19FC};

    constexpr size_t kTotal = 42u;
    constexpr size_t kTruckIdx = 40u;
    constexpr size_t kHookliftIdx = 41u;
    // Populate slots 0..35 with unmatched walkers/trailers and 36..39 with parked OFF dozers.
    for (size_t i = 0; i < 36u; ++i) {
        uint8_t* v = voices + i * layout.stride;
        field<void*>(v, 0) = v;
        field<void*>(v, 0x30) = (i < 16u) ? nullptr : v;
        const char* nm = (i < 16u) ? "walker" : "tipping_trailer";
        field<const char*>(v, 0x10) = nm;
        field<size_t>(v, 0x18) = std::strlen(nm);
    }
    for (size_t i = 36u; i < 40u; ++i) {
        uint8_t* v = voices + i * layout.stride;
        field<void*>(v, 0) = v;
        field<void*>(v, 0x30) = v;
        field<const char*>(v, 0x10) = "dozer";
        field<size_t>(v, 0x18) = 5u;
        field<float>(v, layout.idle) = 800.f;
    }

    matched = voices + kTruckIdx * layout.stride;
    matched2 = voices + kHookliftIdx * layout.stride;
    field<void*>(matched, 0) = matched;
    field<void*>(matched, 0x30) = matched;
    field<const char*>(matched, 0x10) = "truck";
    field<size_t>(matched, 0x18) = 5u;
    field<float>(matched, layout.idle) = 700.f;
    field<float>(matched, layout.left) = field<float>(matched, layout.right) = 0.65f;

    field<void*>(matched2, 0) = matched2;
    field<void*>(matched2, 0x30) = matched2;
    field<const char*>(matched2, 0x10) = "hooklift";
    field<size_t>(matched2, 0x18) = 8u;
    field<float>(matched2, layout.idle) = 600.f;
    field<float>(matched2, layout.left) = field<float>(matched2, layout.right) = 0.55f;

    field<uint8_t*>(manager, layout.vector) = voices;
    if (size_abi) field<size_t>(manager, layout.vector + 8) = kTotal;
    else field<uint8_t*>(manager, layout.vector + 8) = voices + kTotal * layout.stride;
    manager[layout.cab] = 1;
    field<int32_t>(manager, layout.cab + 4) = static_cast<int32_t>(kTruckIdx);

    // Preload truck_v8 and hauler_diesel banks to verify cold-start start_shot triggers cleanly.
    const int32_t truck_idx = g_pool.find_profile_index("truck_v8");
    const int32_t hauler_idx = g_pool.find_profile_index("hauler_diesel");
    assert(truck_idx >= 0 && hauler_idx >= 0);
    g_pool.request_profile_bank_load(static_cast<uint32_t>(truck_idx));
    g_pool.request_profile_bank_load(static_cast<uint32_t>(hauler_idx));
    while (true) {
        const int32_t job = g_pool.pop_next_bank_request();
        if (job < 0) break;
        process_single_bank_request(job);
    }
    assert(g_pool.profile_bank_is_ready(static_cast<uint32_t>(truck_idx)));
    assert(g_pool.profile_bank_is_ready(static_cast<uint32_t>(hauler_idx)));

    // Cold off tick: neither truck nor hooklift holds a mirror yet.
    tick();
    assert(stock == 1.f && stock2 == 1.f && g_stock_snapshot.running == 0);
    assert(g_pool.count_in_use_voices() == 0u);

    // Cold start from 0 RPM: starter engages -> start_shot MUST fire on newly acquired mirror!
    field<float>(matched, layout.starter) = 1.f;
    field<float>(matched2, layout.starter) = 1.f;
    for (int frame = 0; frame < 160; ++frame) {
        if (frame == 12) {
            field<float>(matched, layout.starter) = 0.f;
            field<float>(matched, layout.target) = 700.f;
            field<float>(matched2, layout.starter) = 0.f;
            field<float>(matched2, layout.target) = 600.f;
        }
        if (frame == 15) {
            field<float>(matched, layout.rpm) = 700.f;
            field<float>(matched2, layout.rpm) = 600.f;
        }
        tick();
        if (frame == 0) {
            assert(g_pool.count_in_use_voices() == 2u);
            assert(g_pool.voices[0].mixer.start_shot.active);
            assert(g_pool.voices[1].mixer.start_shot.active);
        }
        assert(!g_pool.voices[0].mixer.stop_shot.active);
        assert(!g_pool.voices[1].mixer.stop_shot.active);
        if (frame > 5) {
            assert(g_stock_snapshot.stock_voices == kTotal);
            assert(g_stock_snapshot.running == 2u);
            assert(g_stock_snapshot.in_cab == 1u);
            assert(stock == 0.f && stock2 == 0.f && nonzero > 0);
            assert(loss_count == 0u);
        }
    }

    // Rev truck under throttle then return to idle.
    field<float>(matched, layout.load) = 0.85f;
    field<float>(matched, layout.rpm) = field<float>(matched, layout.target) = 3200.f;
    for (int i = 0; i < 30; ++i) {
        tick();
        assert(stock == 0.f && stock2 == 0.f && nonzero > 0 && loss_count == 0u);
    }
    field<float>(matched, layout.load) = 0.f;
    field<float>(matched, layout.rpm) = field<float>(matched, layout.target) = 700.f;
    for (int i = 0; i < 30; ++i) {
        tick();
        assert(stock == 0.f && stock2 == 0.f && nonzero > 0 && loss_count == 0u);
    }

    matched2 = nullptr;
    clear_stock_mirror_slots();
    release_owned_allocs();
}
}

int main(int argc, char** argv) {
    assert(argc == 4);
    static int calls, thunks;
    DtHostApi api{};
    api.api_version = DT_HOST_API_VERSION;
    api.struct_size = sizeof(api);
    api.mod_dir = ".";
    api.log = capture;
    api.build_id = argv[1];
    api.exe_sha256 = "unrecognized";
    api.resolve_rva = [](uint32_t) -> void* { return nullptr; };
    api.hook_call = [](uint32_t, uint32_t, void*, void**) -> uint32_t { ++calls; return DT_MOD_OK; };
    api.hook_sdl_thunk = [](uint32_t, uint32_t, void*, void**) -> uint32_t { ++thunks; return DT_MOD_OK; };
    assert(dt_mod_init(&api) == DT_MOD_ERR_UNSUPPORTED_BUILD && !calls && !thunks);
    api.exe_sha256 = argv[2];
    assert(dt_mod_init(&api) == DT_MOD_OK && calls == 7 && thunks == 2);
    assert(g_pool.settings.stock_mode == DT_ENG_STOCK_REPLACE);
    const auto build = std::atoi(argv[1]);
    if (build == 27601761) assert(g_build == &kBuild27601761);
    if (build == 27489676) assert(g_build == &kBuild27489676);
    if (build == 27427751) assert(g_build == &kBuild27427751);
    if (build == 27397682) assert(g_build == &kBuild27397682);
    if (build == 27366926) assert(g_build == &kBuild27366926);
    if (build == 27314317) assert(g_build == &kBuild27314317);
    if (build == 27290801) assert(g_build == &kBuild27290801);
    if (build == 27267753) assert(g_build == &kBuild27267753);
    if (build == 27184849) assert(g_build == &kBuild27184849);
    if (build == 27140130) assert(g_build == &kBuild27140130);
    exercise_stock_bridge(build, argv[3]);
    if (std::strcmp(argv[3], "hauler") == 0) {
        exercise_stock_trucks_crowded_world(build);
    }
}
