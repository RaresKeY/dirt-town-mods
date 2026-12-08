/* Dirt Town Engine Sounds Mod — Standalone Native Runtime Plugin (engine_sounds.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Supports Steam App 5275590 Builds 27184849 and 27140130.
 *
 * Capabilities:
 *   1. Loads 10 original clean-room 48 kHz mono PCM16 engine WAV banks (170 WAVs) from assets/audio/.
 *   2. Runs a 24-voice polyphonic engine synthesizer (CVT / PowershiftAuto / HydrostaticGovernor)
 *      pumped cleanly over an independent SDL3 AudioStream (zero CRT, zero audio-thread allocs).
 *   3. Publishes versioned C service "dt.engine_sounds" v1 via DtHostApi::register_service so
 *      vehicle-framework and custom vehicle mods (Buggy, Skidsteer, Helicopter) attach live engines.
 *   4. Optional stock vehicle audio integration (Custom Only / Blend / Replace Stock) controlled
 *      live inside the native MOD SETTINGS menu and persisted to settings.engine_sounds.toml.
 */

#include "dt_engine_sounds_api.h"
#include "dt_mod_api.h"
#include "engine_voice_pool.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    for (size_t i = 0; i < n; ++i) d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; --i) d[i - 1] = s[i - 1];
    }
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) void* __stdcall CreateFileW(const char16_t*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) uint32_t __stdcall GetFileSize(void*, uint32_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);

} // extern "C"

namespace {

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kLogTag[] = "engine-sounds";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kFileShareRead = 0x00000001u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;

struct EngineSoundsBuildTable {
    uint32_t update_camera_site;
    uint32_t update_camera_target;
    uint32_t audio_set_cb_site;      /* Optional: 0 if not hooked on build */
    uint32_t audio_set_cb_target;
    uint32_t audio_mix_block_site;   /* Optional: inside audio_obj+0x1AB8 mutex */
    uint32_t audio_mix_block_target;
    uint32_t audio_mutex_lock;       /* Optional: 0 if unavailable */
    uint32_t audio_mutex_unlock;
    uint32_t settings_dir;
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t menu_open_flag;
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t ui_same_line;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_available;
    uint32_t ui_font_size;
    uint32_t off_audio_muted;
    uint32_t off_audio_mutex;
    uint32_t off_audio_voices;
    uint32_t voice_stride;
};

constexpr EngineSoundsBuildTable kBuild27184849 = {
    0x7C9336u, 0x7A1160u,
    0xA9E786u, 0x13D1FC0u,
    0xA5C083u, 0xA58ED0u,
    0x18D40C0u, 0x18D42F0u,
    0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200u, 0x780E0u,
    0x12DDBA0u, 0x1308B90u, 0x17E1D00u,
    0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x17DC9F0u,
    0x1A98u, 0x1AB8u, 0x1B40u, 0x1AE0u,
};

constexpr EngineSoundsBuildTable kBuild27140130 = {
    0x797EE4u, 0x7726A0u,
    0x0u, 0x0u,
    0x0u, 0x0u,
    0x0u, 0x0u,
    0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0x0u, 0x0u,
    0x126B6E0u, 0x1296150u, 0x176E9C0u,
    0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x17696B0u,
    0x1A98u, 0x1AB8u, 0x1B40u, 0x1AE0u,
};

struct DtCamera {
    double pos_x;
    double pos_y;
    double pos_z;
    double pad_18;
    float yaw;
    float pitch;
    float fov_y_deg;
    float roll;
    float near_plane;
    float far_plane;
};

struct StockPath {
    const char* data;
    size_t length;
};

struct SdlAudioSpec {
    uint32_t format;
    int32_t channels;
    int32_t freq;
};

struct UiVec2 {
    float x;
    float y;
};

using UpdateCameraFn = void (WIN_ABI *)(void*, void*, DtCamera*, void*, float, void*, uint8_t);
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using AudioSetGetCbFn = bool (WIN_ABI *)(void*, void*, void*);
using AudioMixBlockFn = float (WIN_ABI *)(void*, int);
using AudioMutexLockFn = int (WIN_ABI *)(void*);
using AudioMutexUnlockFn = void (WIN_ABI *)(void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using GetSettingsFn = const void* (WIN_ABI *)();
using SdlPollEventFn = bool (WIN_ABI *)(void*);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t, const SdlAudioSpec*, void*, void*);
using SdlPutAudioDataFn = bool (WIN_ABI *)(void*, const void*, int);
using SdlResumeAudioFn = bool (WIN_ABI *)(void*);
using SdlGetAudioQueuedFn = int (WIN_ABI *)(void*);
using SdlDestroyAudioFn = void (WIN_ABI *)(void*);
using SdlLoadFileFn = void* (WIN_ABI *)(const char*, size_t*);
using SdlSaveFileFn = bool (WIN_ABI *)(const char*, const void*, size_t);
using SdlRenamePathFn = bool (WIN_ABI *)(const char*, const char*);
using SdlFreeFn = void (WIN_ABI *)(void*);
using UiDrawLabelFn = void (WIN_ABI *)(int, UiVec2, const char*, float, int);
using UiPaperButtonFn = bool (WIN_ABI *)(const char*, uint32_t, uint8_t, float, const char*);
using UiSameLineFn = void (WIN_ABI *)(float, float);
using UiCursorFn = UiVec2 (WIN_ABI *)();
using UiSetCursorFn = void (WIN_ABI *)(const UiVec2&);
using UiAvailableFn = UiVec2 (WIN_ABI *)();
using UiFontSizeFn = float (WIN_ABI *)();

const DtHostApi* g_api = nullptr;
const EngineSoundsBuildTable* g_build = &kBuild27184849;

void* g_orig_update_camera = nullptr;
void* g_orig_destroy_gpu = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_audio_set_cb = nullptr;
void* g_orig_audio_mix_block = nullptr;

// Stock audio bridge state (shared across main + SDL audio threads via atomics & stock mutex +0x1AB8)
void* g_stock_audio_obj = nullptr;
uint32_t g_audio_shutting_down = 0u;
uint32_t g_stock_mode_atomic = DT_ENG_STOCK_CUSTOM_ONLY;
AudioMutexLockFn g_audio_mutex_lock = nullptr;
AudioMutexUnlockFn g_audio_mutex_unlock = nullptr;

// Resolved SDL3 & UI pointers
SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_queued = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;
SdlLoadFileFn* g_sdl_load_file_slot = nullptr;
SdlSaveFileFn* g_sdl_save_file_slot = nullptr;
SdlRenamePathFn* g_sdl_rename_path_slot = nullptr;
SdlFreeFn* g_sdl_free_slot = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
const uint8_t* g_menu_open_flag = nullptr;
bool g_window_minimized = false;
UiDrawLabelFn g_ui_draw_label = nullptr;
UiPaperButtonFn g_ui_paper_button = nullptr;
UiSameLineFn g_ui_same_line = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiFontSizeFn g_ui_font_size = nullptr;

void* g_audio_stream = nullptr;
bool g_audio_stream_tried = false;
bool g_banks_loaded = false;
bool g_config_loaded = false;
void* g_last_world = nullptr;

// Large state kept in .bss (Win64 stack frames must stay < 4 KiB)
dt_eng_mod::EngineVoicePool g_pool{};
int16_t g_pump_pcm[1024]{};
char g_path_tmp0[512]{};
char g_path_tmp1[512]{};
char16_t g_wpath_tmp[512]{};
char g_toml_tmp[2048]{};
char g_ui_label_buf[192]{};
dt_eng_mod::EngineWavBank g_custom_bank_scratch{};

constexpr uint32_t kMaxOwnedAllocs = 320u;
void* g_owned_allocs[kMaxOwnedAllocs]{};
uint32_t g_owned_alloc_count = 0u;

uintptr_t g_stock_mirror_keys[16]{};
const char* g_stock_mirror_prof[16]{};
uint32_t g_stock_mirror_handles[16]{};
uint32_t g_stock_mirror_seen_frame[16]{};
uint32_t g_frame_seq = 0u;

bool cstr_append(char* dst, size_t cap, const char* src) {
    size_t pos = 0;
    while (pos < cap && dst[pos]) ++pos;
    for (size_t i = 0; src && src[i]; ++i) {
        if (pos + 1 >= cap) {
            if (cap) dst[cap - 1] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    if (cap) dst[pos] = '\0';
    return true;
}

void append_u32(char* dst, size_t cap, uint32_t v) {
    char tmp[16];
    size_t n = 0;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0; i < n; ++i) rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    cstr_append(dst, cap, rev);
}

void release_owned_allocs() {
    for (uint32_t i = 0; i < g_owned_alloc_count; ++i) {
        if (g_owned_allocs[i]) {
            VirtualFree(g_owned_allocs[i], 0, kMemRelease);
            g_owned_allocs[i] = nullptr;
        }
    }
    g_owned_alloc_count = 0u;
}

void utf8_to_wide(const char* src, char16_t* dst, size_t cap) {
    if (!cap) return;
    size_t out = 0;
    const auto* p = reinterpret_cast<const uint8_t*>(src);
    while (p && *p && out + 1 < cap) {
        uint32_t cp = *p++;
        if (cp < 0x80u) {
            dst[out++] = static_cast<char16_t>(cp);
        } else if ((cp & 0xE0u) == 0xC0u && p[0]) {
            cp = ((cp & 0x1Fu) << 6) | (p[0] & 0x3Fu);
            ++p;
            dst[out++] = static_cast<char16_t>(cp);
        } else if ((cp & 0xF0u) == 0xE0u && p[0] && p[1]) {
            cp = ((cp & 0x0Fu) << 12) | ((p[0] & 0x3Fu) << 6) | (p[1] & 0x3Fu);
            p += 2;
            dst[out++] = static_cast<char16_t>(cp);
        } else if ((cp & 0xF8u) == 0xF0u && p[0] && p[1] && p[2] && out + 2 < cap) {
            cp = ((cp & 0x07u) << 18) | ((p[0] & 0x3Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
            p += 3;
            cp -= 0x10000u;
            dst[out++] = static_cast<char16_t>(0xD800u + (cp >> 10));
            dst[out++] = static_cast<char16_t>(0xDC00u + (cp & 0x3FFu));
        } else {
            dst[out++] = u'?';
        }
    }
    dst[out] = 0;
}

bool load_wav_file(const char* path, dt_audio::WavClip& out_clip) {
    out_clip = dt_audio::WavClip{};
    if (!path || !path[0] || g_owned_alloc_count >= kMaxOwnedAllocs) return false;
    utf8_to_wide(path, g_wpath_tmp, sizeof(g_wpath_tmp) / sizeof(g_wpath_tmp[0]));
    void* h = CreateFileW(g_wpath_tmp, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(~uintptr_t{0})) return false;
    uint32_t hi = 0u;
    const uint32_t sz = GetFileSize(h, &hi);
    if (hi != 0u || sz < 44u || sz > 4u * 1024u * 1024u) {
        CloseHandle(h);
        return false;
    }
    auto* mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, sz, kMemCommitReserve, kPageReadWrite));
    if (!mem) {
        CloseHandle(h);
        return false;
    }
    uint32_t got = 0u;
    const int32_t ok = ReadFile(h, mem, sz, &got, nullptr);
    CloseHandle(h);
    if (!ok || got != sz || !dt_audio::parse_pcm16_wav(mem, sz, out_clip)) {
        VirtualFree(mem, 0, kMemRelease);
        return false;
    }
    g_owned_allocs[g_owned_alloc_count++] = mem;
    return true;
}

bool load_bank_from_dir(const char* dir_path, dt_eng_mod::EngineWavBank& out_bank) {
    out_bank = dt_eng_mod::EngineWavBank{};
    if (!dir_path || !dir_path[0]) return false;

    struct SlotSpec {
        const char* rel;
        dt_audio::WavClip* dst;
    };
    SlotSpec specs[17] = {
        {"\\engine_idle_ext.wav", &out_bank.idle_ext},
        {"\\engine_idle_cab.wav", &out_bank.idle_cab},
        {"\\engine_mid_ext.wav", &out_bank.mid_ext},
        {"\\engine_mid_cab.wav", &out_bank.mid_cab},
        {"\\engine_high_ext.wav", &out_bank.high_ext},
        {"\\engine_high_cab.wav", &out_bank.high_cab},
        {"\\engine_overrun_ext.wav", &out_bank.overrun_ext},
        {"\\engine_overrun_cab.wav", &out_bank.overrun_cab},
        {"\\turbo_whine_ext.wav", &out_bank.turbo_ext},
        {"\\turbo_whine_cab.wav", &out_bank.turbo_cab},
        {"\\cvt_belt_ext.wav", &out_bank.cvt_ext},
        {"\\cvt_belt_cab.wav", &out_bank.cvt_cab},
        {"\\tire_gravel.wav", &out_bank.gravel},
        {"\\engine_start.wav", &out_bank.start_shot},
        {"\\engine_stop.wav", &out_bank.stop_shot},
        {"\\turbo_bov.wav", &out_bank.bov_shot},
        {"\\rev_limiter_pop.wav", &out_bank.limiter_shot},
    };

    uint32_t loaded_n = 0u;
    for (int i = 0; i < 17; ++i) {
        g_path_tmp0[0] = '\0';
        cstr_append(g_path_tmp0, sizeof(g_path_tmp0), dir_path);
        cstr_append(g_path_tmp0, sizeof(g_path_tmp0), specs[i].rel);
        if (load_wav_file(g_path_tmp0, *specs[i].dst)) {
            ++loaded_n;
        }
    }
    out_bank.loaded = (loaded_n >= 6u);
    return out_bank.loaded;
}

void ensure_builtin_banks_loaded() {
    if (g_banks_loaded || !g_api || !g_api->mod_dir) return;
    g_banks_loaded = true;
    uint32_t ok_banks = 0u;
    for (uint32_t i = 0; i < g_pool.profile_count; ++i) {
        auto& p = g_pool.profiles[i];
        if (!p.valid || p.bank.loaded) continue;
        g_path_tmp1[0] = '\0';
        if (p.is_custom && p.bank_dir[0]) {
            cstr_append(g_path_tmp1, sizeof(g_path_tmp1), p.bank_dir);
        } else {
            cstr_append(g_path_tmp1, sizeof(g_path_tmp1), g_api->mod_dir);
            cstr_append(g_path_tmp1, sizeof(g_path_tmp1), "\\assets\\audio\\");
            cstr_append(g_path_tmp1, sizeof(g_path_tmp1), p.id);
        }
        if (load_bank_from_dir(g_path_tmp1, p.bank)) {
            ++ok_banks;
        }
    }
    if (g_api && g_api->log) {
        g_toml_tmp[0] = '\0';
        cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "Loaded engine audio banks: ");
        append_u32(g_toml_tmp, sizeof(g_toml_tmp), ok_banks);
        cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "/");
        append_u32(g_toml_tmp, sizeof(g_toml_tmp), g_pool.profile_count);
        g_api->log(DT_LOG_INFO, kLogTag, g_toml_tmp);
    }
}

void load_config_once() {
    if (g_config_loaded) return;
    g_config_loaded = true;
    if (!g_settings_dir || !g_sdl_load_file_slot || !*g_sdl_load_file_slot || !g_sdl_free_slot || !*g_sdl_free_slot)
        return;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0) return;

    g_path_tmp0[0] = '\0';
    size_t n = sp->length < sizeof(g_path_tmp0) - 32 ? sp->length : sizeof(g_path_tmp0) - 32;
    for (size_t i = 0; i < n; ++i) g_path_tmp0[i] = sp->data[i];
    g_path_tmp0[n] = '\0';
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "/settings.engine_sounds.toml");

    size_t len = 0u;
    auto* raw = static_cast<char*>((*g_sdl_load_file_slot)(g_path_tmp0, &len));
    if (!raw) return;

    // Minimal line parser: master_gain_pct=<int>, stock_mode=<0..2>, muted=<0..1>
    size_t pos = 0u;
    while (pos < len) {
        size_t line_start = pos;
        while (pos < len && raw[pos] != '\n' && raw[pos] != '\r') ++pos;
        size_t line_len = pos - line_start;
        while (pos < len && (raw[pos] == '\n' || raw[pos] == '\r')) ++pos;
        if (line_len == 0u || raw[line_start] == '#') continue;

        auto parse_key_u32 = [&](const char* key, uint32_t& out_val) -> bool {
            size_t klen = 0u;
            while (key[klen]) ++klen;
            if (line_len <= klen + 1u) return false;
            for (size_t i = 0; i < klen; ++i) {
                if (raw[line_start + i] != key[i]) return false;
            }
            size_t p = line_start + klen;
            while (p < line_start + line_len && (raw[p] == ' ' || raw[p] == '=' || raw[p] == '\t')) ++p;
            uint32_t v = 0u;
            bool any = false;
            while (p < line_start + line_len && raw[p] >= '0' && raw[p] <= '9') {
                v = v * 10u + static_cast<uint32_t>(raw[p] - '0');
                any = true;
                ++p;
            }
            if (!any) return false;
            out_val = v;
            return true;
        };

        uint32_t val = 0u;
        if (parse_key_u32("master_gain_pct", val)) {
            if (val > 150u) val = 150u;
            g_pool.settings.master_gain = static_cast<float>(val) * 0.01f;
        } else if (parse_key_u32("stock_mode", val)) {
            if (val <= DT_ENG_STOCK_REPLACE) {
                g_pool.settings.stock_mode = val;
                __atomic_store_n(&g_stock_mode_atomic, val, __ATOMIC_RELEASE);
            }
        } else if (parse_key_u32("muted", val)) {
            g_pool.settings.muted = (val != 0u);
        }
    }
    (*g_sdl_free_slot)(raw);
}

void save_config() {
    if (!g_settings_dir || !g_sdl_save_file_slot || !*g_sdl_save_file_slot || !g_sdl_rename_path_slot || !*g_sdl_rename_path_slot)
        return;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0) return;

    g_path_tmp0[0] = '\0';
    size_t n = sp->length < sizeof(g_path_tmp0) - 40 ? sp->length : sizeof(g_path_tmp0) - 40;
    for (size_t i = 0; i < n; ++i) g_path_tmp0[i] = sp->data[i];
    g_path_tmp0[n] = '\0';
    g_path_tmp1[0] = '\0';
    cstr_append(g_path_tmp1, sizeof(g_path_tmp1), g_path_tmp0);
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "/settings.engine_sounds.toml");
    cstr_append(g_path_tmp1, sizeof(g_path_tmp1), "/settings.engine_sounds.toml.tmp");

    uint32_t pct = static_cast<uint32_t>(dt_eng::clampf(g_pool.settings.master_gain, 0.0f, 1.5f) * 100.0f + 0.5f);
    g_toml_tmp[0] = '\0';
    cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "# Dirt Town Engine Sounds Mod settings\nmaster_gain_pct = ");
    append_u32(g_toml_tmp, sizeof(g_toml_tmp), pct);
    cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "\nstock_mode = ");
    append_u32(g_toml_tmp, sizeof(g_toml_tmp), g_pool.settings.stock_mode);
    cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "\nmuted = ");
    append_u32(g_toml_tmp, sizeof(g_toml_tmp), g_pool.settings.muted ? 1u : 0u);
    cstr_append(g_toml_tmp, sizeof(g_toml_tmp), "\n");

    size_t len = 0u;
    while (g_toml_tmp[len]) ++len;
    if ((*g_sdl_save_file_slot)(g_path_tmp1, g_toml_tmp, len)) {
        (*g_sdl_rename_path_slot)(g_path_tmp1, g_path_tmp0);
    }
}

float read_game_master_volume() {
    if (!g_get_settings) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    const auto* settings = static_cast<const uint8_t*>(g_get_settings());
    if (!settings) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    const float vol = *reinterpret_cast<const float*>(settings + g_build->off_settings_volume);
    if (!dt_eng::isfinite_f(vol)) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    return dt_eng::clampf(vol, 0.0f, 1.5f);
}

bool is_stock_audio_muted() {
    if (__atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) != 0u) return true;
    const auto* audio_obj = static_cast<const uint8_t*>(__atomic_load_n(&g_stock_audio_obj, __ATOMIC_ACQUIRE));
    if (!audio_obj || g_build->off_audio_muted == 0u) return false;
    return audio_obj[g_build->off_audio_muted] != 0u;
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig || !orig(ev)) return false;
    if (ev) {
        const uint32_t type = *reinterpret_cast<const uint32_t*>(ev);
        if (type == 0x206u /* SDL_EVENT_WINDOW_MINIMIZED */) {
            g_window_minimized = true;
        } else if (type == 0x209u /* RESTORED */ || type == 0x208u /* MAXIMIZED */
                || type == 0x202u /* SHOWN */ || type == 0x20Eu /* FOCUS_GAINED */) {
            g_window_minimized = false;
        }
    }
    return true;
}

void ensure_audio_stream() {
    if (g_audio_stream || g_audio_stream_tried || !g_sdl_open_audio || !g_sdl_resume_audio) return;
    g_audio_stream_tried = true;
    SdlAudioSpec spec{0x8010u /* SDL_AUDIO_S16 */, 1, 48000};
    g_audio_stream = g_sdl_open_audio(0xFFFFFFFFu /* DEFAULT_PLAYBACK */, &spec, nullptr, nullptr);
    if (g_audio_stream) {
        g_sdl_resume_audio(g_audio_stream);
    }
}

void pump_audio_stream() {
    if (!g_pool.has_active_output()) return;
    if (!g_audio_stream) ensure_audio_stream();
    if (!g_audio_stream || !g_sdl_get_queued || !g_sdl_put_audio) return;
    int queued = g_sdl_get_queued(g_audio_stream);
    int chunks = 0;
    while (queued >= 0 && queued < 8192 && chunks < 3) {
        g_pool.mix_pcm16(g_pump_pcm, 1024u);
        g_sdl_put_audio(g_audio_stream, g_pump_pcm, static_cast<int>(sizeof(g_pump_pcm)));
        queued += static_cast<int>(sizeof(g_pump_pcm));
        ++chunks;
    }
}

// Inspect a MinGW libstdc++ std::string at AudioVoice + 0x10 safely under audio mutex.
// Layout verified in Build 27184849: +0x00 Machine*, +0x10 _M_p (char*), +0x18 _M_len (size_t), +0x30 source*.
const char* read_voice_profile_locked(const uint8_t* v) {
    if (*reinterpret_cast<void* const*>(v + 0x00u) == nullptr) return nullptr;
    if (*reinterpret_cast<void* const*>(v + 0x30u) == nullptr) return nullptr;
    const size_t slen = *reinterpret_cast<const size_t*>(v + 0x18u);
    if (slen == 0u || slen >= 128u) return nullptr;
    const char* name_ptr = *reinterpret_cast<const char* const*>(v + 0x10u);
    if (!name_ptr) return nullptr;
    return dt_eng_mod::match_stock_machine_profile(name_ptr);
}

// Hook inside AudioManager::MixBlock (0xA5C083 -> 0xA58ED0), which runs WHILE audio_obj + 0x1AB8
// mutex is already held by the caller and returns the block peak float in %xmm0.
// Temporarily scales BOTH stereo channels (+0x3C/+0x40 Left, +0x48/+0x4C Right) for matched stock
// engine voices, then preserves true linear smoothing progression across every 32-sample chunk:
//   - Blend (mul > 0): unscale post-orig cur_l/cur_r by 1/mul and restore aim_l/aim_r
//   - Replace (mul == 0): advance saved cur_l/cur_r by `frames` steps with alpha_l/alpha_r (+0x44/+0x50)
float WIN_ABI hook_audio_mix_block(void* audio_obj, int frames) {
    auto orig = reinterpret_cast<AudioMixBlockFn>(g_orig_audio_mix_block);
    if (audio_obj
        && __atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) == 0u
        && __atomic_load_n(&g_stock_audio_obj, __ATOMIC_RELAXED) == nullptr) {
        __atomic_store_n(&g_stock_audio_obj, audio_obj, __ATOMIC_RELEASE);
    }

    const uint32_t mode = __atomic_load_n(&g_stock_mode_atomic, __ATOMIC_ACQUIRE);
    if (!audio_obj || mode == DT_ENG_STOCK_CUSTOM_ONLY || g_build->off_audio_voices == 0u) {
        return orig ? orig(audio_obj, frames) : 0.0f;
    }

    struct SavedStereoGain {
        uint8_t* voice;
        float cur_l;
        float aim_l;
        float alpha_l;
        float cur_r;
        float aim_r;
        float alpha_r;
    };
    SavedStereoGain saved[32];
    uint32_t saved_n = 0u;
    const float mul = dt_eng_mod::stock_voice_gain_multiplier(mode, true);

    auto* base = static_cast<uint8_t*>(audio_obj);
    auto* v_beg = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices);
    auto* v_end = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices + 8u);
    if (v_beg && v_end > v_beg) {
        size_t count = static_cast<size_t>(v_end - v_beg) / g_build->voice_stride;
        if (count > 32u) count = 32u;
        for (size_t i = 0; i < count; ++i) {
            uint8_t* v = v_beg + i * g_build->voice_stride;
            if (!read_voice_profile_locked(v)) continue;
            auto* cur_l = reinterpret_cast<float*>(v + 0x3Cu);
            auto* aim_l = reinterpret_cast<float*>(v + 0x40u);
            auto* alp_l = reinterpret_cast<const float*>(v + 0x44u);
            auto* cur_r = reinterpret_cast<float*>(v + 0x48u);
            auto* aim_r = reinterpret_cast<float*>(v + 0x4Cu);
            auto* alp_r = reinterpret_cast<const float*>(v + 0x50u);
            saved[saved_n++] = {v, *cur_l, *aim_l, *alp_l, *cur_r, *aim_r, *alp_r};
            *cur_l *= mul;
            *aim_l *= mul;
            *cur_r *= mul;
            *aim_r *= mul;
        }
    }

    const float peak = orig ? orig(audio_obj, frames) : 0.0f;

    // Restore unscaled gains while advancing cur_l/cur_r identically to stock per-sample smoothing
    // so Blend never freezes fades/zippers and Replace stays click-free if toggled back to Blend.
    const int n_steps = (frames > 0 && frames <= 512) ? frames : 32;
    for (uint32_t i = 0; i < saved_n; ++i) {
        uint8_t* v = saved[i].voice;
        auto* cur_l = reinterpret_cast<float*>(v + 0x3Cu);
        auto* aim_l = reinterpret_cast<float*>(v + 0x40u);
        auto* cur_r = reinterpret_cast<float*>(v + 0x48u);
        auto* aim_r = reinterpret_cast<float*>(v + 0x4Cu);
        if (mul > 1e-4f) {
            const float inv_mul = 1.0f / mul;
            const float ul = (*cur_l) * inv_mul;
            const float ur = (*cur_r) * inv_mul;
            *cur_l = dt_eng::isfinite_f(ul) ? ul : saved[i].cur_l;
            *cur_r = dt_eng::isfinite_f(ur) ? ur : saved[i].cur_r;
        } else {
            const float al = dt_eng::clampf(saved[i].alpha_l, 0.0f, 1.0f);
            const float ar = dt_eng::clampf(saved[i].alpha_r, 0.0f, 1.0f);
            float cl = saved[i].cur_l;
            float cr = saved[i].cur_r;
            for (int f = 0; f < n_steps; ++f) {
                cl += (saved[i].aim_l - cl) * al;
                cr += (saved[i].aim_r - cr) * ar;
            }
            *cur_l = cl;
            *cur_r = cr;
        }
        *aim_l = saved[i].aim_l;
        *aim_r = saved[i].aim_r;
    }
    return peak;
}

bool WIN_ABI hook_audio_set_get_callback(void* stream, void* callback, void* userdata) {
    // Capture/clear stock AudioManager pointer without replacing SDL's callback pointer.
    void* val = (callback && __atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) == 0u) ? userdata : nullptr;
    __atomic_store_n(&g_stock_audio_obj, val, __ATOMIC_RELEASE);
    auto orig = reinterpret_cast<AudioSetGetCbFn>(g_orig_audio_set_cb);
    return orig ? orig(stream, callback, userdata) : false;
}

void sync_stock_mirror_voices(float dt) {
    void* audio_obj = __atomic_load_n(&g_stock_audio_obj, __ATOMIC_ACQUIRE);
    if (g_pool.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY || !audio_obj
        || !g_audio_mutex_lock || !g_audio_mutex_unlock || g_build->off_audio_voices == 0u) {
        for (uint32_t i = 0; i < 16u; ++i) {
            if (g_stock_mirror_handles[i] != 0u) {
                g_pool.release_voice(g_stock_mirror_handles[i]);
                g_stock_mirror_handles[i] = 0u;
                g_stock_mirror_keys[i] = 0u;
                g_stock_mirror_prof[i] = nullptr;
            }
        }
        return;
    }

    struct StockMirrorSnap {
        uintptr_t key;
        const char* prof_id;
        float rpm;
        float load;
        float gain;
    };
    StockMirrorSnap snaps[16];
    uint32_t snap_n = 0u;

    auto* base = static_cast<uint8_t*>(audio_obj);
    void* mutex_ptr = base + g_build->off_audio_mutex;
    if (g_audio_mutex_lock(mutex_ptr) == 0) {
        auto* v_beg = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices);
        auto* v_end = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices + 8u);
        if (v_beg && v_end > v_beg) {
            size_t count = static_cast<size_t>(v_end - v_beg) / g_build->voice_stride;
            if (count > 32u) count = 32u;
            for (size_t i = 0; i < count && snap_n < 16u; ++i) {
                const uint8_t* v = v_beg + i * g_build->voice_stride;
                const char* prof_id = read_voice_profile_locked(v);
                if (!prof_id) continue;
                const float rpm = *reinterpret_cast<const float*>(v + 0x54u);
                const float load = *reinterpret_cast<const float*>(v + 0x60u);
                const float aim_l = *reinterpret_cast<const float*>(v + 0x40u);
                const float aim_r = *reinterpret_cast<const float*>(v + 0x4Cu);
                const float gain = (aim_l > aim_r) ? aim_l : aim_r;
                if (!(rpm >= 50.0f) || !(gain > 0.001f)) continue;
                // Key by stable owning Machine* (+0x00) instead of reallocating std::vector element pointer.
                uintptr_t key = *reinterpret_cast<const uintptr_t*>(v + 0x00u);
                if (key == 0u) {
                    key = static_cast<uintptr_t>(*reinterpret_cast<const uint32_t*>(v + 0x1A20u)) | 1u;
                }
                snaps[snap_n++] = {key, prof_id, rpm, load, gain};
            }
        }
        g_audio_mutex_unlock(mutex_ptr);
    }

    // Pass 1: Match existing mirror keys & mark active this frame.
    int32_t snap_slot[16];
    for (uint32_t i = 0; i < snap_n; ++i) {
        snap_slot[i] = -1;
        for (int s = 0; s < 16; ++s) {
            if (g_stock_mirror_handles[s] != 0u && g_stock_mirror_keys[s] == snaps[i].key) {
                snap_slot[i] = s;
                g_stock_mirror_seen_frame[s] = g_frame_seq;
                if (g_stock_mirror_prof[s] != snaps[i].prof_id) {
                    g_pool.set_voice_profile(g_stock_mirror_handles[s], snaps[i].prof_id);
                    g_stock_mirror_prof[s] = snaps[i].prof_id;
                }
                break;
            }
        }
    }

    // Pass 2: Sweep disappeared/stale mirrors BEFORE acquiring new slots so reallocations/swaps never exhaust the 16-slot table.
    for (int s = 0; s < 16; ++s) {
        if (g_stock_mirror_handles[s] != 0u && g_stock_mirror_seen_frame[s] != g_frame_seq) {
            g_pool.release_voice(g_stock_mirror_handles[s]);
            g_stock_mirror_handles[s] = 0u;
            g_stock_mirror_keys[s] = 0u;
            g_stock_mirror_prof[s] = nullptr;
        }
    }

    // Pass 3: Acquire slots for newly seen machines and update all active mirrors.
    for (uint32_t i = 0; i < snap_n; ++i) {
        const auto& sn = snaps[i];
        int32_t slot = snap_slot[i];
        if (slot < 0) {
            for (int s = 0; s < 16; ++s) {
                if (g_stock_mirror_handles[s] == 0u) {
                    uint32_t h = g_pool.acquire_voice(sn.prof_id, true, sn.key);
                    if (h != 0u) {
                        g_stock_mirror_keys[s] = sn.key;
                        g_stock_mirror_prof[s] = sn.prof_id;
                        g_stock_mirror_handles[s] = h;
                        g_stock_mirror_seen_frame[s] = g_frame_seq;
                        slot = s;
                    }
                    break;
                }
            }
        }
        if (slot >= 0) {
            float est_dist = 0.0f;
            if (sn.gain < 0.90f) {
                const float g_clamped = dt_eng::clampf(sn.gain, 0.015f, 0.90f);
                const float inv_minus_one = (1.0f / g_clamped) - 1.0f;
                est_dist = dt_eng::clampf(3.0f + dt_eng::sqrtf_fast(inv_minus_one / 0.0032f), 0.0f, 120.0f);
            }
            DtEngineVoiceInput in{};
            in.dt = dt;
            in.throttle = dt_eng::clampf(sn.load, 0.0f, 1.0f);
            in.external_load = dt_eng::clampf(sn.load * 0.8f, 0.0f, 1.0f);
            in.surface_gravel = 0.0f;
            in.world_pos[0] = g_pool.listener_pos[0] + est_dist;
            in.world_pos[1] = g_pool.listener_pos[1];
            in.world_pos[2] = g_pool.listener_pos[2];
            in.override_rpm = sn.rpm;
            in.override_speed_mps = -1.0f;
            in.gear_mode = 2u;
            in.running_hint = 1u;
            in.active = 1u;
            g_pool.update_voice(g_stock_mirror_handles[slot], in);
        }
    }
}

void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    load_config_once();
    ensure_builtin_banks_loaded();

    if (world != g_last_world) {
        g_last_world = world;
        g_pool.reset_stock_mirrors();
        for (int s = 0; s < 16; ++s) {
            g_stock_mirror_keys[s] = 0u;
            g_stock_mirror_prof[s] = nullptr;
            g_stock_mirror_handles[s] = 0u;
        }
    }

    ++g_frame_seq;
    if (camera) {
        g_pool.listener_pos[0] = static_cast<float>(camera->pos_x);
        g_pool.listener_pos[1] = static_cast<float>(camera->pos_y);
        g_pool.listener_pos[2] = static_cast<float>(camera->pos_z);
    }

    g_pool.game_master_volume = read_game_master_volume();
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    const bool muted_now = menu_open || g_window_minimized || is_stock_audio_muted();
    g_pool.runtime_muted = muted_now;

    if (!muted_now) {
        sync_stock_mirror_voices(dt);
        pump_audio_stream();
    } else {
        g_pool.smoothed_master_gain = 0.0f;
    }
}

void WIN_ABI hook_destroy_gpu_device(void* dev) {
    __atomic_store_n(&g_audio_shutting_down, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_stock_audio_obj, nullptr, __ATOMIC_RELEASE);
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
        g_audio_stream = nullptr;
    }
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_gpu);
    if (orig) orig(dev);
}

// ============================================================================
// Native MOD SETTINGS Panel ("ENGINE SOUNDS")
// ============================================================================
void on_mod_settings_ui(float row_height, void*) {
    load_config_once();
    if (!g_ui_draw_label || !g_ui_paper_button || !g_ui_same_line || !g_ui_cursor || !g_ui_font_size)
        return;

    const float unit = g_ui_font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    bool dirty = false;

    if (g_build->audio_mix_block_site == 0u) {
        g_pool.settings.stock_mode = DT_ENG_STOCK_CUSTOM_ONLY;
        __atomic_store_n(&g_stock_mode_atomic, DT_ENG_STOCK_CUSTOM_ONLY, __ATOMIC_RELEASE);
        g_ui_paper_button("Stock Mode: Custom Only (27140130)###eng_mode", 0u, 0u, 0.85f, nullptr);
    } else {
        const char* mode_txt = (g_pool.settings.stock_mode == DT_ENG_STOCK_REPLACE)
            ? "Stock Mode: Replace###eng_mode"
            : (g_pool.settings.stock_mode == DT_ENG_STOCK_BLEND ? "Stock Mode: Blend###eng_mode" : "Stock Mode: Custom Only###eng_mode");
        if (g_ui_paper_button(mode_txt, 0u, 0u, 0.85f, nullptr)) {
            g_pool.settings.stock_mode = (g_pool.settings.stock_mode + 1u) % 3u;
            __atomic_store_n(&g_stock_mode_atomic, g_pool.settings.stock_mode, __ATOMIC_RELEASE);
            dirty = true;
        }
    }
    g_ui_same_line(0.0f, unit * 0.45f);
    const char* mute_txt = g_pool.settings.muted ? "Audio: MUTED###eng_mute" : "Audio: ACTIVE###eng_mute";
    if (g_ui_paper_button(mute_txt, 0u, g_pool.settings.muted ? 1u : 0u, 0.85f, nullptr)) {
        g_pool.settings.muted = !g_pool.settings.muted;
        dirty = true;
    }

    if (g_ui_paper_button("Vol -10%###eng_vdown", 0u, 0u, 0.85f, nullptr)) {
        g_pool.settings.master_gain = dt_eng::clampf(g_pool.settings.master_gain - 0.10f, 0.0f, 1.5f);
        dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Vol +10%###eng_vup", 0u, 0u, 0.85f, nullptr)) {
        g_pool.settings.master_gain = dt_eng::clampf(g_pool.settings.master_gain + 0.10f, 0.0f, 1.5f);
        dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.65f);
    g_ui_label_buf[0] = '\0';
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "Gain ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), static_cast<uint32_t>(g_pool.settings.master_gain * 100.0f + 0.5f));
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "% (x Game ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), static_cast<uint32_t>(read_game_master_volume() * 100.0f + 0.5f));
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "%) | Voices ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), g_pool.count_mixed_voices());
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "/");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), g_pool.count_in_use_voices());
    const UiVec2 lbl_pos = g_ui_cursor();
    g_ui_draw_label(0, {lbl_pos.x, lbl_pos.y + unit * 0.25f}, g_ui_label_buf, 0.0f, 0);
    if (g_ui_set_cursor) {
        g_ui_set_cursor({lbl_pos.x, lbl_pos.y + line_h});
    }

    if (dirty) save_config();
}

// ============================================================================
// Public Service VTable ("dt.engine_sounds" v1)
// ============================================================================
uint32_t svc_acquire_voice(const char* profile_id) {
    ensure_builtin_banks_loaded();
    return g_pool.acquire_voice(profile_id, false, 0u);
}
void svc_release_voice(uint32_t handle) { g_pool.release_voice(handle); }
uint8_t svc_set_voice_profile(uint32_t handle, const char* profile_id) {
    ensure_builtin_banks_loaded();
    return g_pool.set_voice_profile(handle, profile_id) ? 1u : 0u;
}
uint8_t svc_register_custom_bank(const char* profile_id, const char* bank_dir_utf8, const DtEngineVoiceConfig* cfg) {
    if (!profile_id || !profile_id[0] || !cfg) return 0u;
    if (g_pool.profile_count >= dt_eng_mod::kMaxEngineProfiles || g_pool.find_profile_index(profile_id) >= 0) {
        return 0u;
    }
    const dt_eng_mod::EngineWavBank* ptr = nullptr;
    if (bank_dir_utf8 && bank_dir_utf8[0] && load_bank_from_dir(bank_dir_utf8, g_custom_bank_scratch)) {
        ptr = &g_custom_bank_scratch;
    }
    return g_pool.register_custom_profile(profile_id, bank_dir_utf8, *cfg, ptr) ? 1u : 0u;
}
void svc_update_voice(uint32_t handle, const DtEngineVoiceInput* input) {
    if (input) g_pool.update_voice(handle, *input);
}
void svc_trigger_oneshot(uint32_t handle, uint32_t shot_kind, float strength) {
    g_pool.trigger_oneshot(handle, shot_kind, strength);
}
uint8_t svc_get_voice_telemetry(uint32_t handle, DtEngineVoiceTelemetry* out_tel) {
    if (!out_tel) return 0u;
    return g_pool.get_voice_telemetry(handle, *out_tel) ? 1u : 0u;
}
uint32_t svc_get_profile_count() { return g_pool.profile_count; }
const char* svc_get_profile_id(uint32_t index) {
    return (index < g_pool.profile_count && g_pool.profiles[index].valid) ? g_pool.profiles[index].id : nullptr;
}
void svc_set_master_gain(float gain) { g_pool.settings.master_gain = dt_eng::clampf(gain, 0.0f, 1.5f); }
float svc_get_master_gain() { return g_pool.settings.master_gain; }
void svc_set_stock_mode(uint32_t mode) {
    if (mode <= DT_ENG_STOCK_REPLACE) {
        g_pool.settings.stock_mode = mode;
        __atomic_store_n(&g_stock_mode_atomic, mode, __ATOMIC_RELEASE);
    }
}
uint32_t svc_get_stock_mode() { return g_pool.settings.stock_mode; }
uint32_t svc_get_active_voice_count() { return g_pool.count_in_use_voices(); }

const DtEngineSoundsApi g_service_vtable = {
    DT_ENGINE_SOUNDS_API_VERSION,
    sizeof(DtEngineSoundsApi),
    svc_acquire_voice,
    svc_release_voice,
    svc_set_voice_profile,
    svc_register_custom_bank,
    svc_update_voice,
    svc_trigger_oneshot,
    svc_get_voice_telemetry,
    svc_get_profile_count,
    svc_get_profile_id,
    svc_set_master_gain,
    svc_get_master_gain,
    svc_set_stock_mode,
    svc_get_stock_mode,
    svc_get_active_voice_count,
};

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) {
        DisableThreadLibraryCalls(self);
    } else if (reason == 0u) {
        g_pool.stop_all_voices();
        release_owned_allocs();
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    g_api = api;

    if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        if (api->log) api->log(DT_LOG_WARN, kLogTag, "Unsupported dirttown.exe build; skipping engine-sounds");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_pool.init_builtin_profiles();

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;

    g_sdl_open_audio = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_destroy_audio = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));

    g_sdl_load_file_slot = reinterpret_cast<SdlLoadFileFn*>(api->resolve_rva(0x1AE62B8u + sd));
    g_sdl_save_file_slot = reinterpret_cast<SdlSaveFileFn*>(api->resolve_rva(0x1AE7458u + sd));
    g_sdl_rename_path_slot = reinterpret_cast<SdlRenamePathFn*>(api->resolve_rva(0x1AE6630u + sd));
    g_sdl_free_slot = reinterpret_cast<SdlFreeFn*>(api->resolve_rva(0x1AE6FC0u + sd));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_get_settings = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(g_build->ui_draw_label));
    g_ui_paper_button = reinterpret_cast<UiPaperButtonFn>(api->resolve_rva(g_build->ui_paper_button));
    g_ui_same_line = reinterpret_cast<UiSameLineFn>(api->resolve_rva(g_build->ui_same_line));
    g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(g_build->ui_cursor));
    g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(g_build->ui_set_cursor));
    g_ui_font_size = reinterpret_cast<UiFontSizeFn>(api->resolve_rva(g_build->ui_font_size));
    if (g_build->audio_mutex_lock != 0u && g_build->audio_mutex_unlock != 0u) {
        g_audio_mutex_lock = reinterpret_cast<AudioMutexLockFn>(api->resolve_rva(g_build->audio_mutex_lock));
        g_audio_mutex_unlock = reinterpret_cast<AudioMutexUnlockFn>(api->resolve_rva(g_build->audio_mutex_unlock));
    }

    uint32_t rc = api->hook_call(
        g_build->update_camera_site, g_build->update_camera_target,
        reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        0x135C410u + td, 0x1AE53A8u + sd,
        reinterpret_cast<void*>(&hook_destroy_gpu_device), &g_orig_destroy_gpu
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        0x135E690u + td, 0x1AE6488u + sd,
        reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event
    );
    if (rc != DT_MOD_OK) return rc;

    if (g_build->audio_set_cb_site != 0u) {
        rc = api->hook_call(
            g_build->audio_set_cb_site, g_build->audio_set_cb_target,
            reinterpret_cast<void*>(&hook_audio_set_get_callback), &g_orig_audio_set_cb
        );
        if (rc != DT_MOD_OK) return rc;
    }
    if (g_build->audio_mix_block_site != 0u) {
        rc = api->hook_call(
            g_build->audio_mix_block_site, g_build->audio_mix_block_target,
            reinterpret_cast<void*>(&hook_audio_mix_block), &g_orig_audio_mix_block
        );
        if (rc != DT_MOD_OK) return rc;
    }

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("ENGINE SOUNDS", &on_mod_settings_ui, nullptr);
    }

    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        rc = api->register_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &g_service_vtable);
        if (rc != DT_MOD_OK) return rc;
    }

    if (api->log) {
        api->log(DT_LOG_INFO, kLogTag, "Dirt Town Engine Sounds Mod v0.1.0 initialized (10 profiles, 24 voices, dt.engine_sounds v1)");
    }
    return DT_MOD_OK;
}

} // extern "C"
