/* Dirt Town Quartz QH-400 Utility Helicopter — Standalone Runtime Plugin (qh400_heli.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590, Build 27140130 (stock dirttown.exe SHA-256 verified at load).
 */

#include "dt_mod_api.h"
#include "qh400_audio.h"
#include "qh400_hud.h"
#include "qh400_math.h"
#include "qh400_mesh_format.h"
#include "qh400_render.h"
#include "qh400_sim.h"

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
    for (size_t i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(ch);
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

// Direct Win32 kernel32 imports
__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameA(void*, char*, uint32_t);
__declspec(dllimport) void* __stdcall CreateFileA(const char*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) uint32_t __stdcall GetFileSize(void*, uint32_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);

} // extern "C"

namespace {

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct Qh400BuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    uint32_t jolt_set_active;
    uint32_t avatar_seat_sync;
    uint32_t settings_dir;
    uint32_t menu_open_flag;
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t imgui_delta;
    uint32_t ui_draw_label;
    uint32_t ui_translate;
    uint32_t update_camera_site;
    uint32_t update_camera_target;
    uint32_t scene_post_site;
    uint32_t scene_post_target;
    uint32_t imgui_render_site;
    uint32_t imgui_render_target;
    uint32_t off_world_physics;
    uint32_t off_world_first_walker;
    uint32_t off_world_machines;
    uint32_t off_world_local_slot;
    uint32_t off_avatar_jolt_body;
    uint32_t off_avatar_pos;
    uint32_t off_avatar_riding;
    uint32_t renderer_tail_delta;
};

constexpr Qh400BuildTable kBuild27184849 = {
    0xC0B044u, 0xC966A0u, 0xC97550u, 0x2FFFA0u, 0x44CE70u, 0x647610u, 0x1B6AFF0u,
    0x73200u, 0x780E0u, 0x73340u, 0x12DDBA0u, 0x134D3B0u,
    0x7C9336u, 0x7A1160u, 0xC2B051u, 0xC11570u, 0x7CB05Au, 0x18152F0u,
    0x48C0u, 0x14E10u, 0x14EE0u, 0x153B4u,
    0xDA0u, 0xE80u, 0xF40u, 0x48u,
};

constexpr Qh400BuildTable kBuild27140130 = {
    0xBC57C4u, 0xC4E680u, 0xC4F530u, 0x2E2A20u, 0x42A9B0u, 0x617550u, 0x1AF2E90u,
    0x0u, 0x0u, 0x0u, 0x126B6E0u, 0x12DA670u,
    0x797EE4u, 0x7726A0u, 0xBE46F7u, 0xBCBC90u, 0x798BDAu, 0x17A1FB0u,
    0x4890u, 0x14B90u, 0x14C60u, 0x15134u,
    0xD80u, 0xE60u, 0xF20u, 0x0u,
};

const Qh400BuildTable* g_build = &kBuild27184849;
constexpr char kLogTag[] = "qh400";
constexpr char kConfigFile[] = "/settings.qh400.toml";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kFileShareRead = 0x00000001u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;
constexpr int kComboHeightRegular = 1 << 2;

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
static_assert(offsetof(DtCamera, yaw) == 0x20);
static_assert(offsetof(DtCamera, far_plane) == 0x34);

struct alignas(16) DtSeatXform {
    float r0[4];
    float r1[4];
    float fwd[4];   // +0x20: forward vector
    float r3[4];
    double pos[4];  // +0x40: world position
};
static_assert(offsetof(DtSeatXform, fwd) == 0x20);
static_assert(offsetof(DtSeatXform, pos) == 0x40);
static_assert(sizeof(DtSeatXform) == 0x60);

struct StockPath {
    const char* data;
    size_t length;
};

struct SdlAudioSpec {
    uint32_t format;
    int32_t channels;
    int32_t freq;
};
static_assert(sizeof(SdlAudioSpec) == 12);

using UpdateCameraFn = void (WIN_ABI *)(void*, void*, DtCamera*, void*, float, void*, uint8_t);
using ScenePostFn = void (WIN_ABI *)(void*, void*, void*);
using ImGuiRenderFn = void (WIN_ABI *)();
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using TerrainQueryFn = float (WIN_ABI *)(const void*, float, float, float);
using JoltSetActiveFn = void (WIN_ABI *)(void*, uint32_t, uint8_t);
using AvatarSeatSyncFn = void (WIN_ABI *)(void*, void*, float, const void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();

using SdlPollEventFn = bool (WIN_ABI *)(void*);
using SdlGetKbdStateFn = const bool* (WIN_ABI *)(int*);
using SdlGetGamepadsFn = uint32_t* (WIN_ABI *)(int*);
using SdlOpenGamepadFn = void* (WIN_ABI *)(uint32_t);
using SdlGetGamepadAxisFn = int16_t (WIN_ABI *)(void*, int);
using SdlGetGamepadBtnFn = bool (WIN_ABI *)(void*, int);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t, const SdlAudioSpec*, void*, void*);
using SdlPutAudioDataFn = bool (WIN_ABI *)(void*, const void*, int);
using SdlResumeAudioFn = bool (WIN_ABI *)(void*);
using SdlGetAudioQueuedFn = int (WIN_ABI *)(void*);
using SdlDestroyAudioFn = void (WIN_ABI *)(void*);
using SdlLoadFileFn = void* (WIN_ABI *)(const char*, size_t*);
using SdlSaveFileFn = bool (WIN_ABI *)(const char*, const void*, size_t);
using SdlRenamePathFn = bool (WIN_ABI *)(const char*, const char*);
using SdlFreeFn = void (WIN_ABI *)(void*);

void* g_hmodule = nullptr;
DtHostApi g_host_api{};   // Copied by value in dt_mod_init (host's DtHostApi lives on bootstrap stack!)
char g_mod_dir[512]{};
char g_path_tmp0[1024]{}; // .bss scratch buffers to keep every Win64 stack frame < 1 KB
char g_path_tmp1[1024]{};
int16_t g_audio_mix_buf[1024]{};

void host_log(uint32_t lvl, const char* msg) {
    if (g_host_api.log) g_host_api.log(lvl, kLogTag, msg);
}

qh::HeliState g_heli{};
qh_gpu::HeliRenderer g_renderer{};
qh_audio::HeliAudioMixer g_audio{};
qh_hud::ImGuiApi g_ui{};

void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_imgui_render = nullptr;
void* g_orig_destroy_device = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_get_kbd_state = nullptr;

TerrainQueryFn g_query_terrain = nullptr;
TerrainQueryFn g_query_water = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
AvatarSeatSyncFn g_avatar_seat_sync = nullptr;
SettingsDirFn g_settings_dir = nullptr;
const uint8_t* g_menu_open_flag = nullptr;

SdlGetGamepadsFn g_sdl_get_gamepads = nullptr;
SdlOpenGamepadFn g_sdl_open_gamepad = nullptr;
SdlGetGamepadAxisFn g_sdl_get_gp_axis = nullptr;
SdlGetGamepadBtnFn g_sdl_get_gp_btn = nullptr;
SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_audio_queued = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;

void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_rename_path = nullptr;
void* const* g_slot_sdl_free = nullptr;

bool g_in_gameplay = false;
bool g_last_paused = false;
bool g_player_on_foot = true;
float g_dist_to_player = 999.0f;
bool g_config_loaded = false;
bool g_assets_attempted = false;
bool g_audio_attempted = false;
void* g_audio_stream = nullptr;
void* g_gamepad = nullptr;
uint32_t g_gp_scan_counter = 0;
uint32_t g_prev_gp_buttons = 0;
bool g_logged_first_render = false;

bool g_masked_kbd[512]{};
float g_acc_mouse_dx = 0.0f;
float g_acc_mouse_dy = 0.0f;
float g_acc_mouse_wheel = 0.0f;
bool g_mouse_lmb = false;
bool g_mouse_rmb = false;

struct EdgeLatches {
    bool f = false, f8 = false, i = false, c = false, v = false, j = false;
    bool n = false, l = false, o = false, p = false, b = false, h = false;
    bool tab = false, backspace = false;
};
EdgeLatches g_edges{};

bool str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return false;
        ++i;
    }
    return a[i] == b[i];
}

void join_path(char* dst, size_t cap, const char* dir, const char* rel) {
    size_t n = 0;
    while (dir[n] && n + 2 < cap) { dst[n] = dir[n]; ++n; }
    if (n > 0 && dst[n - 1] != '\\' && dst[n - 1] != '/' && n + 2 < cap) dst[n++] = '\\';
    size_t r = 0;
    while (rel[r] && n + 1 < cap) { dst[n++] = rel[r++]; }
    dst[n] = '\0';
}

void* read_entire_file(const char* path, size_t& out_size) {
    out_size = 0;
    void* h = CreateFileA(path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(static_cast<intptr_t>(-1))) return nullptr;
    uint32_t hi = 0;
    uint32_t lo = GetFileSize(h, &hi);
    if (lo == 0xFFFFFFFFu || lo == 0u || hi != 0u || lo > 64u * 1024u * 1024u) {
        CloseHandle(h);
        return nullptr;
    }
    void* mem = VirtualAlloc(nullptr, lo, kMemCommitReserve, kPageReadWrite);
    if (!mem) {
        CloseHandle(h);
        return nullptr;
    }
    uint32_t read_bytes = 0;
    bool ok = (ReadFile(h, mem, lo, &read_bytes, nullptr) != 0) && (read_bytes == lo);
    CloseHandle(h);
    if (!ok) {
        VirtualFree(mem, 0, kMemRelease);
        return nullptr;
    }
    out_size = lo;
    return mem;
}

void* sdl_load_file(const char* path, size_t* bytes) {
    auto fn = g_slot_sdl_load_file ? reinterpret_cast<SdlLoadFileFn>(*g_slot_sdl_load_file) : nullptr;
    return fn ? fn(path, bytes) : nullptr;
}
bool sdl_save_file(const char* path, const void* data, size_t bytes) {
    auto fn = g_slot_sdl_save_file ? reinterpret_cast<SdlSaveFileFn>(*g_slot_sdl_save_file) : nullptr;
    return fn ? fn(path, data, bytes) : false;
}
bool sdl_rename_path(const char* a, const char* b) {
    auto fn = g_slot_sdl_rename_path ? reinterpret_cast<SdlRenamePathFn>(*g_slot_sdl_rename_path) : nullptr;
    return fn ? fn(a, b) : false;
}
void sdl_free(void* ptr) {
    auto fn = g_slot_sdl_free ? reinterpret_cast<SdlFreeFn>(*g_slot_sdl_free) : nullptr;
    if (fn && ptr) fn(ptr);
}

bool build_config_path(char (&path)[1024], bool temporary = false) {
    if (!g_settings_dir) return false;
    const StockPath* dir = g_settings_dir();
    constexpr char kTmp[] = ".tmp";
    if (!dir || !dir->data || !dir->length || dir->length > sizeof(path) - sizeof(kConfigFile) - sizeof(kTmp)) {
        return false;
    }
    char* end = path;
    for (size_t i = 0; i < dir->length; ++i) *end++ = dir->data[i];
    for (char ch : kConfigFile) *end++ = ch;
    if (temporary) {
        --end;
        for (char ch : kTmp) *end++ = ch;
    }
    return true;
}

void load_config_once() {
    if (g_config_loaded) return;
    g_config_loaded = true;
    if (build_config_path(g_path_tmp0)) {
        size_t bytes = 0;
        if (auto* raw = static_cast<char*>(sdl_load_file(g_path_tmp0, &bytes))) {
            for (size_t i = 0; i + 1 < bytes; ++i) {
                if (raw[i] == '=' && i + 1 < bytes) {
                    size_t j = i + 1;
                    while (j < bytes && (raw[j] == ' ' || raw[j] == '"' || raw[j] == '\'')) ++j;
                    if (j < bytes) {
                        if (raw[j] == '0' || raw[j] == 'd' || raw[j] == 'D') g_heli.layout = qh::ControlLayout::DualHand;
                        else if (raw[j] == '1' || raw[j] == 'f' || raw[j] == 'F') g_heli.layout = qh::ControlLayout::FarmSimMouse;
                        else if (raw[j] == '2' || raw[j] == 'c' || raw[j] == 'C') g_heli.layout = qh::ControlLayout::ClassicWasd;
                    }
                    break;
                }
            }
            sdl_free(raw);
        }
    }
}

void save_config(qh::ControlLayout lay) {
    if (!build_config_path(g_path_tmp0) || !build_config_path(g_path_tmp1, true)) return;
    const char* content = "layout = \"dual_hand\"\n";
    size_t len = 21;
    if (lay == qh::ControlLayout::FarmSimMouse) { content = "layout = \"farm_mouse\"\n"; len = 22; }
    else if (lay == qh::ControlLayout::ClassicWasd) { content = "layout = \"classic_wasd\"\n"; len = 24; }
    if (sdl_save_file(g_path_tmp1, content, len)) {
        sdl_rename_path(g_path_tmp1, g_path_tmp0);
    }
}

bool load_wav_into(const char* rel_path, qh_audio::WavClip& dst) {
    join_path(g_path_tmp0, sizeof(g_path_tmp0), g_mod_dir, rel_path);
    size_t sz = 0;
    void* mem = read_entire_file(g_path_tmp0, sz);
    if (!mem) return false;
    if (!qh_audio::parse_pcm16_wav(static_cast<const uint8_t*>(mem), static_cast<uint32_t>(sz), dst)) {
        VirtualFree(mem, 0, kMemRelease);
        return false;
    }
    return true;
}

void load_assets_once() {
    if (g_assets_attempted) return;
    g_assets_attempted = true;

    if (g_mod_dir[0] == '\0' && g_hmodule) {
        uint32_t n = GetModuleFileNameA(g_hmodule, g_mod_dir, sizeof(g_mod_dir) - 1);
        g_mod_dir[n] = '\0';
        int last_sep = -1;
        for (int i = 0; g_mod_dir[i]; ++i) {
            if (g_mod_dir[i] == '\\' || g_mod_dir[i] == '/') last_sep = i;
        }
        if (last_sep >= 0) g_mod_dir[last_sep] = '\0';
    }

    join_path(g_path_tmp0, sizeof(g_path_tmp0), g_mod_dir, "assets\\qh400_mesh.qh4m");
    size_t mesh_bytes = 0;
    void* mesh_mem = read_entire_file(g_path_tmp0, mesh_bytes);
    if (mesh_mem && g_renderer.mesh.parse_buffer(mesh_mem, mesh_bytes)) {
        host_log(DT_LOG_INFO, "Loaded assets/qh400_mesh.qh4m cleanly");
    } else {
        host_log(DT_LOG_ERROR, "Failed to load assets/qh400_mesh.qh4m from mod directory");
        if (mesh_mem) VirtualFree(mesh_mem, 0, kMemRelease);
    }

    int loaded_wavs = 0;
    loaded_wavs += load_wav_into("assets\\audio\\rotor_thump_ext.wav", g_audio.thump_ext.clip) ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\rotor_thump_cab.wav", g_audio.thump_cab.clip) ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\rotor_slap_ext.wav",  g_audio.slap_ext.clip)  ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\rotor_slap_cab.wav",  g_audio.slap_cab.clip)  ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\turbine_ext.wav",     g_audio.turb_ext.clip)  ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\turbine_cab.wav",     g_audio.turb_cab.clip)  ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\tail_rotor_ext.wav",  g_audio.tail_ext.clip)  ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\turbine_start.wav",   g_audio.start_shot.clip)? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\turbine_stop.wav",    g_audio.stop_shot.clip) ? 1 : 0;
    loaded_wavs += load_wav_into("assets\\audio\\skid_touchdown.wav",  g_audio.touch_shot.clip)? 1 : 0;
    if (loaded_wavs > 0) {
        host_log(DT_LOG_INFO, "Loaded QH-400 48kHz audio bank");
    }
}

void ensure_audio_stream() {
    if (g_audio_attempted) return;
    g_audio_attempted = true;
    if (!g_sdl_open_audio || !g_sdl_resume_audio) return;
    SdlAudioSpec spec{0x8010u /*SDL_AUDIO_S16*/, 1, 48000};
    g_audio_stream = g_sdl_open_audio(0xFFFFFFFFu, &spec, nullptr, nullptr);
    if (g_audio_stream) {
        g_sdl_resume_audio(g_audio_stream);
    }
}

void pump_audio(float cam_dist, bool muted) {
    g_audio.update_params(g_heli, cam_dist, muted);
    if (!g_audio_stream || !g_sdl_get_audio_queued || !g_sdl_put_audio) return;
    bool active = g_heli.turbine_running || g_heli.rotor_nr > 0.005f || g_heli.turbine_n2 > 0.005f
                  || g_audio.start_shot.active || g_audio.stop_shot.active || g_audio.touch_shot.active;
    if (!active) return;
    int queued = g_sdl_get_audio_queued(g_audio_stream);
    if (queued < 0) return;
    int chunks = 0;
    while (queued < 8192 && chunks < 3) { // ~85 ms buffer (48kHz mono PCM16 = 96KB/s)
        g_audio.render_pcm16(g_audio_mix_buf, 1024u);
        g_sdl_put_audio(g_audio_stream, g_audio_mix_buf, static_cast<int>(sizeof(g_audio_mix_buf)));
        queued += static_cast<int>(sizeof(g_audio_mix_buf));
        ++chunks;
    }
}

qh::GroundSample query_ground_cb(double x, double z, float ref_y, void* user) {
    qh::GroundSample gs{0.0f, -1e30f};
    if (!user || !g_query_terrain) return gs;
    gs.ground_y = g_query_terrain(user, static_cast<float>(x), static_cast<float>(z), ref_y);
    if (g_query_water) {
        gs.water_y = g_query_water(user, static_cast<float>(x), static_cast<float>(z), ref_y);
    }
    return gs;
}

void* find_local_avatar(void* world) {
    if (!world) return nullptr;
    const auto* w = static_cast<const uint8_t*>(world);
    size_t first_walker = *reinterpret_cast<const size_t*>(w + g_build->off_world_first_walker);
    auto* m_begin = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines);
    auto* m_end = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines + 8u);
    int32_t slot = *reinterpret_cast<const int32_t*>(w + g_build->off_world_local_slot);
    if (!m_begin || !m_end || m_end <= m_begin || slot < 0) return nullptr;
    size_t count = static_cast<size_t>(m_end - m_begin);
    size_t idx = first_walker + static_cast<size_t>(slot);
    if (idx >= count) return nullptr;
    return m_begin[idx];
}

void sync_avatar_to_world_pos(void* avatar, void* physics, float dt, double wx, double wy, double wz, float yaw_rad) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    float sy = qh::sinf_fast(yaw_rad);
    float cy = qh::cosf_fast(yaw_rad);
    xf.r0[0] = cy;   xf.r0[2] = sy;
    xf.r1[1] = 1.0f;
    xf.fwd[0] = sy;  xf.fwd[2] = -cy;
    xf.pos[0] = wx;  xf.pos[1] = wy;  xf.pos[2] = wz;  xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, dt, &xf);
}

bool is_flight_scancode(uint32_t sc) {
    switch (sc) {
        case 26: case 22: case 4: case 7:      // W S A D
        case 20: case 8:                       // Q E
        case 9: case 12: case 6: case 25:      // F I C V
        case 13: case 17: case 15: case 18:    // J N L O
        case 19: case 5: case 11: case 43:     // P B H Tab
        case 44: case 42: case 64:             // Space Backspace F7
        case 225: case 224:                    // LShift LCtrl
        case 82: case 81: case 80: case 79:    // Up Down Left Right
            return true;
        default:
            return false;
    }
}

void poll_gamepad(qh::ControlSnapshot& in) {
    if (!g_sdl_get_gamepads || !g_sdl_open_gamepad || !g_sdl_get_gp_axis || !g_sdl_get_gp_btn) return;
    if (!g_gamepad && (++g_gp_scan_counter % 90u == 1u)) {
        int count = 0;
        uint32_t* ids = g_sdl_get_gamepads(&count);
        if (ids) {
            if (count > 0) g_gamepad = g_sdl_open_gamepad(ids[0]);
            sdl_free(ids);
        }
    }
    if (!g_gamepad) return;

    auto axis_norm = [&](int ax) -> float {
        float v = static_cast<float>(g_sdl_get_gp_axis(g_gamepad, ax)) / 32767.0f;
        return (qh::absf(v) < 0.11f) ? 0.0f : qh::clampf(v, -1.0f, 1.0f);
    };
    in.pad_ls_x = axis_norm(0);
    in.pad_ls_y = axis_norm(1);
    in.pad_rs_x = axis_norm(2);
    in.pad_rs_y = axis_norm(3);
    in.pad_lt = qh::clampf(static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 4)) / 32767.0f, 0.0f, 1.0f);
    in.pad_rt = qh::clampf(static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 5)) / 32767.0f, 0.0f, 1.0f);
    in.pad_dpad_x = (g_sdl_get_gp_btn(g_gamepad, 14) ? 1.0f : 0.0f) - (g_sdl_get_gp_btn(g_gamepad, 13) ? 1.0f : 0.0f);
    in.pad_dpad_y = (g_sdl_get_gp_btn(g_gamepad, 12) ? 1.0f : 0.0f) - (g_sdl_get_gp_btn(g_gamepad, 11) ? 1.0f : 0.0f);
    in.pad_lb = g_sdl_get_gp_btn(g_gamepad, 9);
    in.pad_rb = g_sdl_get_gp_btn(g_gamepad, 10);

    uint32_t cur = 0;
    for (int b = 0; b < 15; ++b) {
        if (g_sdl_get_gp_btn(g_gamepad, b)) cur |= (1u << b);
    }
    uint32_t pressed = cur & ~g_prev_gp_buttons;
    g_prev_gp_buttons = cur;

    if (pressed & (1u << 3)) g_edges.f = true;             // Y / North: Board / Exit
    if (g_heli.occupied) {
        if (cur & (1u << 0)) in.k_space = true;            // A / South: Hold Grade Hover
        if (pressed & (1u << 1)) in.trig_sas_toggle = true;// B / East: SAS / Float
        if (pressed & (1u << 2)) in.trig_lights = true;    // X / West: Searchlights
        if (pressed & (1u << 10)) in.trig_camera = true;   // RB: Chase / Cab Camera
        if (pressed & (1u << 9)) in.trig_ignition = true;  // LB: Turbine Ignition
    }
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig) return false;

    for (int guard = 0; guard < 64; ++guard) {
        if (!orig(ev)) return false;
        if (!ev || !g_in_gameplay) return true;

        bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
        if (menu_open) return true;

        const auto* bytes = static_cast<const uint8_t*>(ev);
        const uint32_t type = *reinterpret_cast<const uint32_t*>(bytes);

        if (type == 768u /*KEY_DOWN*/ || type == 769u /*KEY_UP*/) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(bytes + 24);
            const bool repeat = bytes[37] != 0;
            const bool down = (type == 768u);

            if (down && !repeat) {
                if (sc == 9u /*F*/ && (g_heli.occupied || (g_heli.spawned && g_player_on_foot && g_dist_to_player < 7.5f))) {
                    g_edges.f = true;
                    continue;
                }
                if (sc == 64u /*F7*/) {
                    g_edges.f8 = true;
                    continue;
                }
                if (sc == 18u /*O*/ && (g_heli.occupied || (g_heli.spawned && g_dist_to_player < 7.5f))) {
                    g_edges.o = true;
                    continue;
                }
                if (g_heli.occupied) {
                    if (sc == 12u) g_edges.i = true;
                    else if (sc == 6u) g_edges.c = true;
                    else if (sc == 25u) g_edges.v = true;
                    else if (sc == 13u) g_edges.j = true;
                    else if (sc == 17u) g_edges.n = true;
                    else if (sc == 15u) g_edges.l = true;
                    else if (sc == 19u) g_edges.p = true;
                    else if (sc == 5u) g_edges.b = true;
                    else if (sc == 11u) g_edges.h = true;
                    else if (sc == 43u) g_edges.tab = true;
                    else if (sc == 42u) g_edges.backspace = true;
                }
            }
            if (g_heli.occupied && sc != 41u /*ESCAPE*/ && is_flight_scancode(sc)) {
                continue;
            }
            return true;
        }

        if (g_heli.occupied) {
            if (type == 1024u /*MOUSE_MOTION*/) {
                uint32_t st = *reinterpret_cast<const uint32_t*>(bytes + 24);
                g_mouse_lmb = (st & 1u) != 0u;
                g_mouse_rmb = (st & 4u) != 0u;
                g_acc_mouse_dx += *reinterpret_cast<const float*>(bytes + 36);
                g_acc_mouse_dy += *reinterpret_cast<const float*>(bytes + 40);
                continue;
            }
            if (type == 1025u /*MOUSE_DOWN*/ || type == 1026u /*MOUSE_UP*/) {
                uint8_t btn = bytes[24];
                bool dn = (type == 1025u);
                if (btn == 1u) g_mouse_lmb = dn;
                if (btn == 3u) g_mouse_rmb = dn;
                continue;
            }
            if (type == 1027u /*MOUSE_WHEEL*/) {
                g_acc_mouse_wheel += *reinterpret_cast<const float*>(bytes + 28);
                continue;
            }
        }
        return true;
    }
    return false;
}

const bool* WIN_ABI hook_sdl_get_kbd_state(int* numkeys) {
    auto orig = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    if (!orig) return nullptr;
    int count = 0;
    const bool* raw = orig(&count);
    if (numkeys) *numkeys = count;
    bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
    if (!raw || !g_heli.occupied || !g_in_gameplay || menu_open) return raw;

    int copy_n = (count > 512) ? 512 : count;
    for (int i = 0; i < copy_n; ++i) {
        g_masked_kbd[i] = is_flight_scancode(static_cast<uint32_t>(i)) ? false : raw[i];
    }
    return g_masked_kbd;
}

void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    g_in_gameplay = true;
    g_last_paused = (paused != 0);
    load_config_once();
    load_assets_once();
    ensure_audio_stream();

    if (!world || !camera) return;

    void* avatar = find_local_avatar(world);
    void* physics = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(world) + g_build->off_world_physics);

    double player_x = camera->pos_x;
    double player_y = camera->pos_y;
    double player_z = camera->pos_z;
    uint32_t jolt_body_id = 0xFFFFFFFFu;
    g_player_on_foot = true;

    if (avatar) {
        const auto* av = static_cast<const uint8_t*>(avatar);
        jolt_body_id = *reinterpret_cast<const uint32_t*>(av + g_build->off_avatar_jolt_body);
        const auto* av_pos = reinterpret_cast<const double*>(av + g_build->off_avatar_pos);
        int32_t riding = *reinterpret_cast<const int32_t*>(av + g_build->off_avatar_riding);
        g_player_on_foot = (riding < 0);
        if (av_pos[0] == av_pos[0] && av_pos[1] == av_pos[1]) {
            player_x = av_pos[0];
            player_y = av_pos[1];
            player_z = av_pos[2];
        }
    }

    // Auto-spawn parked Quartz QH-400 cleanly in front-right of player on first live frame!
    if (!g_heli.spawned) {
        float sy = qh::sinf_fast(camera->yaw);
        float cy = qh::cosf_fast(camera->yaw);
        double sx = player_x + static_cast<double>(sy * 9.5f + cy * 2.0f);
        double sz = player_z + static_cast<double>(-cy * 9.5f + sy * 2.0f);
        g_heli.place_on_pad(sx, sz, -camera->yaw + 1.10f, &query_ground_cb, world);
        host_log(DT_LOG_INFO, "Spawned Quartz QH-400 Utility Helicopter in live world");
    }

    {
        double dx = player_x - g_heli.pos.x;
        double dy = player_y - g_heli.pos.y;
        double dz = player_z - g_heli.pos.z;
        g_dist_to_player = qh::sqrtf_fast(static_cast<float>(dx * dx + dy * dy + dz * dz));
    }

    bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || (paused != 0);
    if (menu_open) {
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_edges = {};
        if (g_heli.occupied) {
            double cpos[3]{};
            g_heli.compute_camera(0.0f, &query_ground_cb, world, cpos, camera->yaw, camera->pitch, camera->roll, camera->fov_y_deg);
            camera->pos_x = cpos[0]; camera->pos_y = cpos[1]; camera->pos_z = cpos[2];
        }
        pump_audio(g_dist_to_player, true);
        return;
    }

    qh::ControlSnapshot in{};
    auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int kcount = 0;
    const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
    auto key_held = [&](int sc) -> bool { return kbd && sc < kcount && kbd[sc]; };

    if (g_heli.occupied) {
        in.k_w = key_held(26); in.k_s = key_held(22); in.k_a = key_held(4); in.k_d = key_held(7);
        in.k_q = key_held(20); in.k_e = key_held(8);
        in.k_up = key_held(82); in.k_down = key_held(81); in.k_left = key_held(80); in.k_right = key_held(79);
        in.k_shift = key_held(225); in.k_ctrl = key_held(224); in.k_space = key_held(44);
        in.mouse_dx = g_acc_mouse_dx;
        in.mouse_dy = g_acc_mouse_dy;
        in.mouse_wheel = g_acc_mouse_wheel;
        in.mouse_lmb = g_mouse_lmb;
        in.mouse_rmb = g_mouse_rmb;
    }
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;

    poll_gamepad(in);

    bool do_board_exit = g_edges.f;
    bool do_summon = g_edges.f8;
    in.trig_ignition = in.trig_ignition || g_edges.i;
    in.trig_camera = in.trig_camera || g_edges.c;
    in.trig_snap_behind = g_edges.v;
    in.trig_hover_toggle = g_edges.j;
    in.trig_sas_toggle = in.trig_sas_toggle || g_edges.n;
    in.trig_lights = in.trig_lights || g_edges.l;
    in.trig_doors = g_edges.o;
    in.trig_wipers = g_edges.p;
    in.trig_rotor_brake = g_edges.b;
    in.trig_help = g_edges.h;
    in.trig_layout_cycle = g_edges.tab;
    in.trig_recover = g_edges.backspace;
    g_edges = {};

    // Allow opening/closing crew doors even while standing right next to the helicopter on foot!
    if (!g_heli.occupied && in.trig_doors) {
        g_heli.doors_open = !g_heli.doors_open;
        g_heli.door_handle_frac = 1.0f;
        in.trig_doors = false;
    }

    // Summon [F7]: park cleanly 6.8m ahead & slightly left (clear of nearby vehicles, instant [F] board!)
    if (do_summon && !g_heli.occupied) {
        float sy = qh::sinf_fast(camera->yaw);
        float cy = qh::cosf_fast(camera->yaw);
        double sx = player_x + static_cast<double>(sy * 6.8f - cy * 1.6f);
        double sz = player_z + static_cast<double>(-cy * 6.8f - sy * 1.6f);
        g_heli.place_on_pad(sx, sz, -camera->yaw + 1.15f, &query_ground_cb, world);
    }

    // Board / Exit [F]
    if (do_board_exit) {
        if (!g_heli.occupied) {
            if (g_player_on_foot && g_dist_to_player < 7.5f) {
                g_heli.occupied = true;
                g_heli.doors_open = false;
                g_heli.door_handle_frac = 1.0f;
                g_heli.cam_initialized = false;
                g_heli.chase_yaw_offset = 0.0f;
                if (physics && jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, jolt_body_id, 0u);
                }
            }
        } else {
            g_heli.occupied = false;
            g_heli.doors_open = true;
            g_heli.door_handle_frac = 1.0f;
            g_heli.hover_lock_toggle = false;
            qh::Vec3d exit_p = g_heli.local_to_world({-2.7f, 0.2f, -0.45f});
            qh::GroundSample gs = query_ground_cb(exit_p.x, exit_p.z, static_cast<float>(exit_p.y) + 8.0f, world);
            if (exit_p.y < static_cast<double>(gs.ground_y) + 0.15) {
                exit_p.y = static_cast<double>(gs.ground_y) + 0.15;
            }
            if (avatar && physics) {
                sync_avatar_to_world_pos(avatar, physics, dt, exit_p.x, exit_p.y, exit_p.z, -g_heli.heading_rad);
                if (jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, jolt_body_id, 1u);
                }
            }
        }
    }

    qh::ControlLayout prev_lay = g_heli.layout;
    g_heli.step(dt, in, &query_ground_cb, world);
    if (g_heli.layout != prev_lay) {
        save_config(g_heli.layout);
    }

    if (g_heli.occupied) {
        if (avatar && physics) {
            qh::Vec3d seat_p = g_heli.local_to_world({-0.44f, 1.04f, -0.52f});
            sync_avatar_to_world_pos(avatar, physics, dt, seat_p.x, seat_p.y, seat_p.z, -g_heli.heading_rad);
        }
        double cpos[3]{};
        g_heli.compute_camera(dt, &query_ground_cb, world, cpos, camera->yaw, camera->pitch, camera->roll, camera->fov_y_deg);
        camera->pos_x = cpos[0];
        camera->pos_y = cpos[1];
        camera->pos_z = cpos[2];
    }

    double cdx = camera->pos_x - g_heli.pos.x;
    double cdy = camera->pos_y - g_heli.pos.y;
    double cdz = camera->pos_z - g_heli.pos.z;
    float cam_dist = qh::sqrtf_fast(static_cast<float>(cdx * cdx + cdy * cdy + cdz * cdz));
    pump_audio(cam_dist, false);
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (g_in_gameplay && g_heli.spawned) {
        bool hover_outline = (!g_heli.occupied && g_player_on_foot && g_dist_to_player < 7.5f);
        g_renderer.draw_frame(renderer, cmd, view, g_heli, hover_outline);
        if (!g_logged_first_render && g_renderer.frames_drawn > 0) {
            g_logged_first_render = true;
            host_log(DT_LOG_INFO, "First live QH-400 D3D12 frame rendered into HDR scene + normal_depth + depth");
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

void WIN_ABI hook_imgui_render() {
    bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
    if (g_in_gameplay && !menu_open && g_heli.spawned) {
        qh_hud::draw_hud(g_ui, g_heli, g_dist_to_player);
    }
    auto orig = reinterpret_cast<ImGuiRenderFn>(g_orig_imgui_render);
    if (orig) orig();
}

void WIN_ABI hook_destroy_device(void* dev) {
    g_renderer.release_gpu_resources(dev);
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
        g_audio_stream = nullptr;
    }
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_device);
    if (orig) orig(dev);
}

void on_graphics_row(void*, float row_height, void*) {
    load_config_once();
    if (!g_ui.cursor || !g_ui.set_cursor || !g_ui.available || !g_ui.draw_label
        || !g_ui.set_item_width || !g_ui.begin_combo || !g_ui.end_combo || !g_ui.selectable) {
        return;
    }
    const qh_hud::Vec2 origin = g_ui.cursor();
    const float width = g_ui.available().x;
    const float combo_width = width * 0.47f;

    const char* label = "QH-400 Controls";
    const char* preview = qh::layout_name(g_heli.layout);

    g_ui.draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0.0f, 0);
    g_ui.set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    g_ui.set_item_width(combo_width);
    if (g_ui.begin_combo("##QH400Controls", preview, kComboHeightRegular)) {
        for (int i = 0; i < 3; ++i) {
            auto lay = static_cast<qh::ControlLayout>(i);
            bool selected = (g_heli.layout == lay);
            if (g_ui.selectable(qh::layout_name(lay), selected, 0, {}) && !selected) {
                g_heli.layout = lay;
                save_config(lay);
            }
            if (selected && g_ui.default_focus) g_ui.default_focus();
        }
        g_ui.end_combo();
    }
    g_ui.set_cursor({origin.x, origin.y + row_height});
}

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u) {
        g_hmodule = mod;
        DisableThreadLibraryCalls(mod);
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;

    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kLogTag, "Unsupported Dirt Town build (requires Steam build 27184849 or 27140130); skipping QH-400");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_api = *api;
    g_renderer.renderer_tail_delta = g_build->renderer_tail_delta;

    // Preserve scene depth buffer (STORE=0) even when dlss.dll is not installed.
    {
        auto* depth_store_byte = static_cast<const uint8_t*>(api->resolve_rva(g_build->depth_store_rva));
        if (depth_store_byte && *depth_store_byte == 1u) {
            const uint8_t exp = 1u, rep = 0u;
            api->patch_bytes(g_build->depth_store_rva, &exp, &rep, 1);
        }
    }

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;
    const uint32_t id = g_build->imgui_delta;

    g_query_terrain = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_terrain));
    g_query_water = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_water));
    g_jolt_set_active = reinterpret_cast<JoltSetActiveFn>(api->resolve_rva(g_build->jolt_set_active));
    g_avatar_seat_sync = reinterpret_cast<AvatarSeatSyncFn>(api->resolve_rva(g_build->avatar_seat_sync));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    auto& gpu = g_renderer.gpu;
    gpu.create_buffer    = reinterpret_cast<decltype(gpu.create_buffer)>(api->resolve_rva(0x135C170u + td));
    gpu.release_buffer   = reinterpret_cast<decltype(gpu.release_buffer)>(api->resolve_rva(0x135E8E0u + td));
    gpu.create_xfer      = reinterpret_cast<decltype(gpu.create_xfer)>(api->resolve_rva(0x135C1F0u + td));
    gpu.release_xfer     = reinterpret_cast<decltype(gpu.release_xfer)>(api->resolve_rva(0x135E950u + td));
    gpu.map_xfer         = reinterpret_cast<decltype(gpu.map_xfer)>(api->resolve_rva(0x135E3B0u + td));
    gpu.unmap_xfer       = reinterpret_cast<decltype(gpu.unmap_xfer)>(api->resolve_rva(0x135F800u + td));
    gpu.begin_copy       = reinterpret_cast<decltype(gpu.begin_copy)>(api->resolve_rva(0x135BD70u + td));
    gpu.upload_buf       = reinterpret_cast<decltype(gpu.upload_buf)>(api->resolve_rva(0x135F8C0u + td));
    gpu.end_copy         = reinterpret_cast<decltype(gpu.end_copy)>(api->resolve_rva(0x135C610u + td));
    gpu.create_shader    = reinterpret_cast<decltype(gpu.create_shader)>(api->resolve_rva(0x135C1D0u + td));
    gpu.release_shader   = reinterpret_cast<decltype(gpu.release_shader)>(api->resolve_rva(0x135E930u + td));
    gpu.create_pipeline  = reinterpret_cast<decltype(gpu.create_pipeline)>(api->resolve_rva(0x135C1B0u + td));
    gpu.release_pipeline = reinterpret_cast<decltype(gpu.release_pipeline)>(api->resolve_rva(0x135E910u + td));
    gpu.begin_render     = reinterpret_cast<decltype(gpu.begin_render)>(api->resolve_rva(0x135BD80u + td));
    gpu.end_render       = reinterpret_cast<decltype(gpu.end_render)>(api->resolve_rva(0x135C620u + td));
    gpu.bind_pipeline    = reinterpret_cast<decltype(gpu.bind_pipeline)>(api->resolve_rva(0x135BE20u + td));
    gpu.bind_vertex      = reinterpret_cast<decltype(gpu.bind_vertex)>(api->resolve_rva(0x135BE40u + td));
    gpu.bind_index       = reinterpret_cast<decltype(gpu.bind_index)>(api->resolve_rva(0x135BE30u + td));
    gpu.set_viewport     = reinterpret_cast<decltype(gpu.set_viewport)>(api->resolve_rva(0x135EF00u + td));
    gpu.set_scissor      = reinterpret_cast<decltype(gpu.set_scissor)>(api->resolve_rva(0x135EEC0u + td));
    gpu.push_vs_uniform  = reinterpret_cast<decltype(gpu.push_vs_uniform)>(api->resolve_rva(0x135E720u + td));
    gpu.push_ps_uniform  = reinterpret_cast<decltype(gpu.push_ps_uniform)>(api->resolve_rva(0x135E710u + td));
    gpu.draw_indexed     = reinterpret_cast<decltype(gpu.draw_indexed)>(api->resolve_rva(0x135C550u + td));

    g_sdl_get_gamepads     = reinterpret_cast<SdlGetGamepadsFn>(api->resolve_rva(0x135D180u + td));
    g_sdl_open_gamepad     = reinterpret_cast<SdlOpenGamepadFn>(api->resolve_rva(0x135E580u + td));
    g_sdl_get_gp_axis      = reinterpret_cast<SdlGetGamepadAxisFn>(api->resolve_rva(0x135CEB0u + td));
    g_sdl_get_gp_btn       = reinterpret_cast<SdlGetGamepadBtnFn>(api->resolve_rva(0x135CEE0u + td));
    g_sdl_open_audio       = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio        = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio     = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_audio_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_destroy_audio    = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));

    g_slot_sdl_load_file   = static_cast<void* const*>(api->resolve_rva(0x1AE62B8u + sd));
    g_slot_sdl_save_file   = static_cast<void* const*>(api->resolve_rva(0x1AE7458u + sd));
    g_slot_sdl_rename_path = static_cast<void* const*>(api->resolve_rva(0x1AE6630u + sd));
    g_slot_sdl_free        = static_cast<void* const*>(api->resolve_rva(0x1AE6FC0u + sd));

    g_ui.get_io            = reinterpret_cast<decltype(g_ui.get_io)>(api->resolve_rva(0x17659E0u + id));
    g_ui.get_main_viewport = reinterpret_cast<decltype(g_ui.get_main_viewport)>(api->resolve_rva(0x1775BD0u + id));
    g_ui.get_fg_drawlist   = reinterpret_cast<decltype(g_ui.get_fg_drawlist)>(api->resolve_rva(0x1765C20u + id));
    g_ui.add_line          = reinterpret_cast<decltype(g_ui.add_line)>(api->resolve_rva(0x17C88D0u + id));
    g_ui.add_rect          = reinterpret_cast<decltype(g_ui.add_rect)>(api->resolve_rva(0x17C89D0u + id));
    g_ui.add_rect_filled   = reinterpret_cast<decltype(g_ui.add_rect_filled)>(api->resolve_rva(0x17C8AE0u + id));
    g_ui.add_text          = reinterpret_cast<decltype(g_ui.add_text)>(api->resolve_rva(0x17DE300u + id));
    g_ui.cursor            = reinterpret_cast<decltype(g_ui.cursor)>(api->resolve_rva(0x176EA90u + id));
    g_ui.set_cursor        = reinterpret_cast<decltype(g_ui.set_cursor)>(api->resolve_rva(0x176EAB0u + id));
    g_ui.available         = reinterpret_cast<decltype(g_ui.available)>(api->resolve_rva(0x176F5F0u + id));
    g_ui.draw_label        = reinterpret_cast<decltype(g_ui.draw_label)>(api->resolve_rva(g_build->ui_draw_label));
    g_ui.set_item_width    = reinterpret_cast<decltype(g_ui.set_item_width)>(api->resolve_rva(0x176ED30u + id));
    g_ui.begin_combo       = reinterpret_cast<decltype(g_ui.begin_combo)>(api->resolve_rva(0x1800620u + id));
    g_ui.end_combo         = reinterpret_cast<decltype(g_ui.end_combo)>(api->resolve_rva(0x1800C80u + id));
    g_ui.selectable        = reinterpret_cast<decltype(g_ui.selectable)>(api->resolve_rva(0x180FB10u + id));
    g_ui.default_focus     = reinterpret_cast<decltype(g_ui.default_focus)>(api->resolve_rva(0x176FF60u + id));
    g_ui.translate         = reinterpret_cast<decltype(g_ui.translate)>(api->resolve_rva(g_build->ui_translate));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kLogTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    CHECK_OK(api->hook_call(g_build->update_camera_site, g_build->update_camera_target, reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera), "update_camera");
    CHECK_OK(api->hook_call(g_build->scene_post_site, g_build->scene_post_target, reinterpret_cast<void*>(&hook_scene_post), &g_orig_scene_post), "scene_post");
    CHECK_OK(api->hook_call(g_build->imgui_render_site, g_build->imgui_render_target, reinterpret_cast<void*>(&hook_imgui_render), &g_orig_imgui_render), "imgui_render");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd, reinterpret_cast<void*>(&hook_destroy_device), &g_orig_destroy_device), "destroy_device");
    CHECK_OK(api->hook_sdl_thunk(0x135E690u + td, 0x1AE6488u + sd, reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event), "poll_event");
    CHECK_OK(api->hook_sdl_thunk(0x135D500u + td, 0x1AE5BE8u + sd, reinterpret_cast<void*>(&hook_sdl_get_kbd_state), &g_orig_get_kbd_state), "get_kbd_state");

    api->register_graphics_row(&on_graphics_row, nullptr);

#undef CHECK_OK

    api->log(DT_LOG_INFO, kLogTag, "Quartz QH-400 Utility Helicopter plugin initialized (v0.2.0)");
    return DT_MOD_OK;
}

} // extern "C"
