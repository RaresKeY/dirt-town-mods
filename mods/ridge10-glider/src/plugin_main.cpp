/* Dirt Town RIDGE 10 Hang Glider — Standalone Non-Vehicle Ability Plugin (ridge10_glider.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590, Builds 27267753, 27184849 & 27140130 (stock dirttown.exe SHA-256 verified at load).
 *
 * Non-vehicle design:
 *   - Reads Dirt Town's resolved native WalkerInput (player.jump, player.walk_fwd, player.walk_side,
 *     sprint) so Spacebar, Gamepad A, Dual-Stick, and custom key rebinds all work automatically.
 *   - Press Jump while airborne on foot to deploy RIDGE 10; steer and trim pitch with movement
 *     controls; press Jump again to stow, or flare onto terrain/water for a smooth landing.
 *   - Coexists cleanly with vehicle-framework, qh400-helicopter, dlss, fsr, materials, and heavy-shaders.
 */

#include "dt_mod_api.h"
#include "dt_temporal_mv_api.h"
#include "r10_audio.h"
#include "r10_camera.h"
#include "r10_flight.h"
#include "r10_hud.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include "r10_pose.h"
#include "r10_render.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0u;
    for (; i + 8u <= n; i += 8u) {
        uint64_t w;
        __builtin_memcpy_inline(&w, s + i, sizeof(w));
        __builtin_memcpy_inline(d + i, &w, sizeof(w));
    }
    for (; i < n; ++i) d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t w = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0u;
    for (; i + 8u <= n; i += 8u) __builtin_memcpy_inline(d + i, &w, sizeof(w));
    for (; i < n; ++i) d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d == s || n == 0u) return dst;
    if (d < s || d >= s + n) {
        size_t i = 0u;
        for (; i + 8u <= n; i += 8u) {
            uint64_t w;
            __builtin_memcpy_inline(&w, s + i, sizeof(w));
            __builtin_memcpy_inline(d + i, &w, sizeof(w));
        }
        for (; i < n; ++i) d[i] = s[i];
    } else {
        size_t i = n;
        while (i >= 8u) {
            i -= 8u;
            uint64_t w;
            __builtin_memcpy_inline(&w, s + i, sizeof(w));
            __builtin_memcpy_inline(d + i, &w, sizeof(w));
        }
        while (i > 0u) { --i; d[i] = s[i]; }
    }
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameA(void*, char*, uint32_t);
__declspec(dllimport) void* __stdcall CreateFileA(const char*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) uint32_t __stdcall GetFileSize(void*, uint32_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) void* __stdcall CreateThread(void*, size_t, uint32_t (__stdcall *)(void*), void*, uint32_t, uint32_t*);
__declspec(dllimport) uint32_t __stdcall WaitForSingleObject(void*, uint32_t);

} // extern "C"

namespace {

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kLogTag[] = "ridge10";
constexpr char kConfigFile[] = "/settings.ridge10_glider.toml";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kFileShareRead = 0x00000001u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;

struct GliderBuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    uint32_t jolt_set_active;
    uint32_t jolt_get_body_interface;
    uint32_t jolt_body_is_active;
    uint32_t avatar_seat_sync;
    uint32_t phys_raycast_world;
    uint32_t render_interp_alpha;
    uint32_t fixed_dt;
    uint32_t settings_dir;
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t menu_open_flag;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    int32_t imgui_delta;
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t update_camera_site;
    uint32_t update_camera_target;
    uint32_t scene_post_site;
    uint32_t scene_post_target;
    uint32_t imgui_render_sites[4];
    uint32_t imgui_render_target;
    uint32_t avatar_draw_prep_site;
    uint32_t avatar_draw_prep_target;
    uint32_t avatar_tool_draw_prep_site;
    uint32_t avatar_tool_draw_prep_target;
    uint32_t avatar_pose_prep_site;
    uint32_t avatar_pose_prep_target;
    uint32_t avatar_world_step_site;
    uint32_t avatar_world_step_target;
    uint32_t walker_step_site;
    uint32_t walker_local1_site;
    uint32_t walker_local2_site;
    uint32_t walker_step_target;
    uint32_t avatar_jolt_active_site;
    uint32_t off_world_physics;
    uint32_t off_world_walker_pool;
    uint32_t off_world_first_walker;
    uint32_t off_world_machines;
    uint32_t off_world_inputs;
    uint32_t off_world_active_machine;
    uint32_t off_world_control_mode;
    uint32_t off_world_fp_machine;
    uint32_t off_world_local_slot;
    uint32_t off_world_slot_table;
    uint32_t off_world_machine_active;
    uint32_t walker_stride;
    uint32_t off_avatar_ground_ptr;
    uint32_t off_avatar_jolt_body;
    uint32_t off_avatar_pos;
    uint32_t off_avatar_vel;
    uint32_t off_avatar_yaw;
    uint32_t off_avatar_riding;
    uint32_t off_avatar_anim_timer;
    uint32_t off_avatar_in_water;
    uint32_t off_avatar_climb_state;
    uint32_t off_avatar_ragdoll;
    uint32_t renderer_tail_delta;
};

constexpr GliderBuildTable kBuild27267753 = {
    0xB92204u, 0xC1A0E0u, 0xC1B030u, 0x3BD800u, 0x3BDE20u, 0x15CBEA0u, 0x4EB130u, 0x3C1930u,
    0x1B6D900u, 0x1B7F4B0u,
    0x6F6870u, 0xA7DF40u, 0x14u, 0x1B7F450u,
    -0x53AE0, 0x8AE20u, -0x53940, 0x1225B40u, 0x124CF30u,
    0x869676u, 0x8517E0u, 0xBB3EC4u, 0xB997B0u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0x10C2CBFu, 0xCCF100u, 0x10C2CC7u, 0xCD1500u,
    0x10C4140u, 0xD98070u, 0x10C2EA8u, 0xC438C0u,
    0xC43AD2u, 0x4F49A0u, 0x4F7B76u, 0x4F33F0u, 0xC43B1Cu,
    0x49E0u, 0x12630u, 0x15680u, 0x15750u, 0x15958u, 0x15B3Cu, 0x15B40u, 0x15B50u, 0x15BF4u, 0x15BF8u, 0x15D48u,
    0x71C0u, 0x418u, 0xFC0u, 0x10A0u, 0x10C0u, 0x10F0u, 0x1160u, 0x1738u, 0x1800u, 0x1820u, 0x6E8Du,
    0x60u,
};

constexpr GliderBuildTable kBuild27184849 = {
    0xC0B044u, 0xC966A0u, 0xC97550u, 0x2FFFA0u, 0x3005C0u, 0x1692B20u, 0x44CE70u, 0x3040D0u,
    0x1B596A0u, 0x1B6B050u,
    0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200, 0x780E0u, 0x73340, 0x12DDBA0u, 0x1308B90u,
    0x7C9336u, 0x7A1160u, 0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u,
    0x1152FF7u, 0xE06A80u, 0x1152343u, 0xCBE030u,
    0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
    0x48C0u, 0x12010u, 0x14E10u, 0x14EE0u, 0x15108u, 0x152ECu, 0x152F0u, 0x15300u, 0x153B4u, 0x153B8u, 0x15508u,
    0x6F80u, 0x418u, 0xDA0u, 0xE80u, 0xEA0u, 0xED0u, 0xF40u, 0x1518u, 0x15E0u, 0x1600u, 0x6C4Du,
    0x48u,
};

constexpr GliderBuildTable kBuild27140130 = {
    0xBC57C4u, 0xC4E680u, 0xC4F530u, 0x2E2A20u, 0x2E3040u, 0x161F7E0u, 0x42A9B0u, 0x2E6B50u,
    0x1AE1680u, 0x1AF2EF0u,
    0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0, 0x0u, 0, 0x126B6E0u, 0x1296150u,
    0x797EE4u, 0x7726A0u, 0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u,
    0x10F4C2Au, 0xDB3E00u, 0x10F3F60u, 0xC74C30u,
    0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
    0x4890u, 0x11DD0u, 0x14B90u, 0x14C60u, 0x14E88u, 0x1506Cu, 0x15070u, 0x15080u, 0x15134u, 0x15138u, 0x15288u,
    0x6F60u, 0x418u, 0xD80u, 0xE60u, 0xE80u, 0xEB0u, 0xF20u, 0x14F8u, 0x15C0u, 0x15E0u, 0x6C2Du,
    0x0u,
};

const GliderBuildTable* g_build = &kBuild27184849;

struct StockPath {
    const char* data;
    size_t length;
};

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

struct SdlAudioSpec {
    uint32_t format;
    int32_t channels;
    int32_t freq;
};

template <typename T>
struct DtRawVec {
    T* begin;
    T* end;
    T* cap;
};

using TerrainQueryFn     = float (WIN_ABI *)(const void* world, float x, float z, float hint_y);
using JoltSetActiveFn    = void (WIN_ABI *)(void* physics, uint32_t body_id, uint8_t active);
using JoltGetBiFn        = void* (WIN_ABI *)(void* physics);
using JoltBodyIsActiveFn = uint8_t (WIN_ABI *)(void* body_iface, const uint32_t* body_id);
using AvatarSeatSyncFn   = void (WIN_ABI *)(void* avatar, void* physics, float dt, const DtSeatXform* xf);
using PhysRaycastWorldFn = uint8_t (WIN_ABI *)(void* physics, const double origin[4], const float dir[4], float max_dist,
                                               const DtRawVec<uint32_t>* ignore_list, uint32_t ignore_body);
using SettingsDirFn      = const StockPath* (WIN_ABI *)();
using GetSettingsFn      = const void* (WIN_ABI *)();
using UpdateCameraFn     = void (WIN_ABI *)(void* world, void* input_state, r10::DtCamera* camera,
                                            void* cam_rig, float dt, void* override_machine, uint8_t paused);
using ScenePostFn        = void (WIN_ABI *)(void* renderer, void* cmd, void* view);
using ImGuiRenderFn      = void (WIN_ABI *)();
using AvatarWorldFn      = void (WIN_ABI *)(void* world);
using WalkerStepFn       = void (WIN_ABI *)(void* avatar, float dt, uint8_t flag);
using MachineGetSeatPoseFn = uint8_t (WIN_ABI *)(void* machine, r10::DtSeatPoseOut* out);
using DestroyDeviceFn    = void (WIN_ABI *)(void* dev);
using SdlPollEventFn     = bool (WIN_ABI *)(void* ev);
using SdlGetKbdStateFn   = const bool* (WIN_ABI *)(int* numkeys);
using SdlGetGamepadsFn   = uint32_t* (WIN_ABI *)(int* count);
using SdlOpenGamepadFn   = void* (WIN_ABI *)(uint32_t instance_id);
using SdlGetGamepadAxisFn= int16_t (WIN_ABI *)(void* gp, int axis);
using SdlGetGamepadBtnFn = bool (WIN_ABI *)(void* gp, int btn);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t dev_id, const SdlAudioSpec* spec, void* cb, void* userdata);
using SdlPutAudioDataFn  = bool (WIN_ABI *)(void* stream, const void* buf, int len);
using SdlResumeAudioFn   = bool (WIN_ABI *)(void* stream);
using SdlGetAudioQueuedFn= int (WIN_ABI *)(void* stream);
using SdlClearAudioFn    = bool (WIN_ABI *)(void* stream);
using SdlDestroyAudioFn  = void (WIN_ABI *)(void* stream);
using SdlSaveFileFn      = bool (WIN_ABI *)(const char* path, const void* data, size_t len);
using SdlLoadFileFn      = void* (WIN_ABI *)(const char* path, size_t* out_size);
using SdlFreeFn          = void (WIN_ABI *)(void* ptr);

// Host & game function pointers
DtHostApi g_host_api{};
void* g_hmodule = nullptr;

TerrainQueryFn g_query_terrain = nullptr;
TerrainQueryFn g_query_water = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
JoltGetBiFn g_jolt_get_bi = nullptr;
JoltBodyIsActiveFn g_jolt_body_is_active = nullptr;
AvatarSeatSyncFn g_avatar_seat_sync = nullptr;
PhysRaycastWorldFn g_phys_raycast_world = nullptr;
const float* g_render_interp_alpha = nullptr;
const float* g_fixed_dt = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
const uint8_t* g_menu_open_flag = nullptr;

SdlGetGamepadsFn g_sdl_get_gamepads = nullptr;
SdlOpenGamepadFn g_sdl_open_gamepad = nullptr;
SdlGetGamepadAxisFn g_sdl_get_gp_axis = nullptr;
SdlGetGamepadBtnFn g_sdl_get_gp_btn = nullptr;
SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_audio_queued = nullptr;
SdlClearAudioFn g_sdl_clear_audio = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;
void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_free = nullptr;

// Hook originals
void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_imgui_render[4]{};
void* g_orig_avatar_draw_prep = nullptr;
void* g_orig_avatar_tool_draw_prep = nullptr;
void* g_orig_avatar_pose_prep = nullptr;
void* g_orig_avatar_world_step = nullptr;
void* g_orig_walker_step = nullptr;
void* g_orig_walker_local1 = nullptr;
void* g_orig_walker_local2 = nullptr;
void* g_orig_avatar_jolt_active = nullptr;
void* g_orig_destroy_device = nullptr;
void* g_orig_poll_event = nullptr;

// Temporary vtable proxy for machine[0] during hook_avatar_pose_prep
void* g_glider_machine_vtable[64]{};
void** g_glider_orig_machine_vtable = nullptr;
MachineGetSeatPoseFn g_orig_machine_get_seat_pose = nullptr;
void* g_glider_pose_machine_override = nullptr;

// Core runtime state
r10::GliderSettings g_cfg{};
r10::GliderState g_glider{};
r10::GliderCameraState g_cam{};
r10_gpu::GliderRenderer g_renderer{};
r10_gpu::CpuMeshBundle g_cpu_mesh{};
r10_audio::GliderAudioMixer g_audio{};
r10_hud::ImGuiApi g_ui{};

void* g_audio_stream = nullptr;
void* g_gamepad = nullptr;
uint32_t g_gp_scan_counter = 0u;
bool g_prev_gp_rs_click = false;

void* g_last_world = nullptr;
void* g_current_local_avatar = nullptr;
void* g_step_local_avatar = nullptr;
uint32_t g_step_avatar_jolt_id = 0xFFFFFFFFu;
bool g_in_glider_avatar_step = false;
bool g_in_gameplay = false;
bool g_last_paused = false;
bool g_window_minimized = false;
bool g_config_loaded = false;

// Input & fixed-tick -> render-frame audio/shadow handoff
bool g_prev_native_jump = false;
float g_last_cam_yaw = 0.0f;
bool g_have_cam_yaw = false;
float g_acc_mouse_dx = 0.0f;
float g_acc_mouse_dy = 0.0f;
float g_acc_mouse_wheel = 0.0f;
bool g_edge_cam_toggle = false;

// Fixed-tick audio event accumulator (populated in World::step, consumed & pumped in update_camera)
r10::GliderAudioEvents g_step_audio_ev{};

// Previous & current fixed-tick terrain elevation under glider (interpolated at engine alpha for shadow)
float g_prev_ground_y = 0.0f;
float g_last_ground_y = 0.0f;
bool g_last_ground_valid = false;

// Async background asset loader state (zero hitch on startup or deploy)
enum AssetState : uint32_t { kAssetsIdle = 0u, kAssetsLoading = 1u, kAssetsReady = 2u, kAssetsFailed = 3u };
volatile uint32_t g_asset_state = kAssetsIdle;
void* g_asset_thread = nullptr;
char g_mod_dir_copy[512]{};

// Helpers
bool str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == '\0' && *b == '\0';
}

void cstr_copy(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0u) return;
    size_t i = 0u;
    if (src) {
        while (src[i] && i + 1u < cap) { dst[i] = src[i]; ++i; }
    }
    dst[i] = '\0';
}

void cstr_append(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u) return;
    size_t len = 0u;
    while (len + 1u < cap && dst[len]) ++len;
    size_t i = 0u;
    while (src[i] && len + 1u < cap) dst[len++] = src[i++];
    dst[len] = '\0';
}

void host_log(uint32_t level, const char* msg) {
    if (g_host_api.log && msg) g_host_api.log(level, kLogTag, msg);
}

void* vm_alloc(size_t bytes) {
    if (bytes == 0u) return nullptr;
    return VirtualAlloc(nullptr, bytes, kMemCommitReserve, kPageReadWrite);
}

void vm_free(void* ptr) {
    if (ptr) VirtualFree(ptr, 0u, kMemRelease);
}

void sdl_free(void* ptr) {
    if (!ptr || !g_slot_sdl_free || !*g_slot_sdl_free) return;
    reinterpret_cast<SdlFreeFn>(*g_slot_sdl_free)(ptr);
}

uint8_t* read_entire_file_vm(const char* path, size_t* out_size) {
    if (out_size) *out_size = 0u;
    if (!path || !path[0]) return nullptr;
    void* h = CreateFileA(path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(static_cast<intptr_t>(-1))) return nullptr;
    uint32_t hi = 0u;
    const uint32_t lo = GetFileSize(h, &hi);
    if (lo == 0xFFFFFFFFu || hi != 0u || lo == 0u || lo > 64u * 1024u * 1024u) {
        CloseHandle(h);
        return nullptr;
    }
    auto* buf = static_cast<uint8_t*>(vm_alloc(lo));
    if (!buf) { CloseHandle(h); return nullptr; }
    uint32_t total = 0u;
    while (total < lo) {
        uint32_t got = 0u;
        if (!ReadFile(h, buf + total, lo - total, &got, nullptr) || got == 0u) {
            CloseHandle(h);
            vm_free(buf);
            return nullptr;
        }
        total += got;
    }
    CloseHandle(h);
    if (out_size) *out_size = total;
    return buf;
}

uint32_t __stdcall asset_loader_thread(void*) {
    char path[640]{};
    cstr_copy(path, sizeof(path), g_mod_dir_copy);
    cstr_append(path, sizeof(path), "/assets/ridge10_glider.qh4m");

    size_t mesh_sz = 0u;
    uint8_t* mesh_raw = read_entire_file_vm(path, &mesh_sz);
    bool ok = false;
    if (mesh_raw && mesh_sz > 0u) {
        ok = g_cpu_mesh.parse_and_decode(mesh_raw, mesh_sz, &vm_alloc, &vm_free);
        if (!ok) vm_free(mesh_raw);
    }

    // Load 5 synthesized glider WAV clips (best-effort; glider still flies if audio files are missing)
    auto load_wav = [&](const char* rel, r10_audio::WavClip& clip) {
        char wp[640]{};
        cstr_copy(wp, sizeof(wp), g_mod_dir_copy);
        cstr_append(wp, sizeof(wp), rel);
        size_t sz = 0u;
        uint8_t* raw = read_entire_file_vm(wp, &sz);
        if (!raw) return;
        if (r10_audio::parse_pcm16_wav(raw, sz, clip)) {
            clip.raw_alloc = raw;
        } else {
            vm_free(raw);
        }
    };
    load_wav("/assets/audio/glider_wind_loop.wav", g_audio.wind.clip);
    load_wav("/assets/audio/glider_dive_whistle_loop.wav", g_audio.dive.clip);
    load_wav("/assets/audio/glider_stall_luff_loop.wav", g_audio.luff.clip);
    load_wav("/assets/audio/glider_deploy.wav", g_audio.deploy.clip);
    load_wav("/assets/audio/glider_touchdown.wav", g_audio.touchdown.clip);
    g_audio.clips_loaded = true;

    __atomic_store_n(&g_asset_state, ok ? kAssetsReady : kAssetsFailed, __ATOMIC_RELEASE);
    host_log(ok ? DT_LOG_INFO : DT_LOG_WARN,
             ok ? "Loaded assets/ridge10_glider.qh4m + PBR textures + 48kHz glider audio"
                : "Failed to load assets/ridge10_glider.qh4m");
    return 0u;
}

void request_assets_async() {
    uint32_t expected = kAssetsIdle;
    if (!__atomic_compare_exchange_n(&g_asset_state, &expected, kAssetsLoading, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    if (g_host_api.mod_dir && g_host_api.mod_dir[0]) {
        cstr_copy(g_mod_dir_copy, sizeof(g_mod_dir_copy), g_host_api.mod_dir);
    } else if (g_hmodule) {
        char mod_path[512]{};
        const uint32_t n = GetModuleFileNameA(g_hmodule, mod_path, sizeof(mod_path) - 1u);
        if (n > 0u) {
            mod_path[n] = '\0';
            int last_sep = -1;
            for (uint32_t i = 0u; i < n; ++i) {
                if (mod_path[i] == '\\' || mod_path[i] == '/') last_sep = static_cast<int>(i);
            }
            if (last_sep > 0) mod_path[last_sep] = '\0';
            cstr_copy(g_mod_dir_copy, sizeof(g_mod_dir_copy), mod_path);
        }
    }
    g_asset_thread = CreateThread(nullptr, 0u, &asset_loader_thread, nullptr, 0u, nullptr);
    if (!g_asset_thread) {
        asset_loader_thread(nullptr);
    }
}

// Dirt Town world/avatar helpers (bounds-checked libstdc++ std::deque<Walker> + slot_table)
void* world_physics(void* world) {
    if (!g_build || !r10::is_aligned_user_ptr(world)) return nullptr;
    uint8_t* physics = static_cast<uint8_t*>(world) + g_build->off_world_physics;
    const auto* phys_inner = *reinterpret_cast<const uint8_t* const*>(physics + 0x28u);
    if (!r10::is_aligned_user_ptr(phys_inner)) return nullptr;
    const auto* jph_sys = *reinterpret_cast<const uint8_t* const*>(phys_inner + 0x38u);
    if (!r10::is_aligned_user_ptr(jph_sys)) return nullptr;
    return physics;
}

void* find_local_avatar(void* world) {
    if (!r10::is_aligned_user_ptr(world) || g_build->off_world_walker_pool == 0u || g_build->walker_stride < 64u) {
        return nullptr;
    }
    const auto* w = static_cast<const uint8_t*>(world);
    const auto* dq = *reinterpret_cast<const uint8_t* const*>(w + g_build->off_world_walker_pool);
    const auto* slot_beg = *reinterpret_cast<const int32_t* const*>(w + g_build->off_world_slot_table);
    const auto* slot_end = *reinterpret_cast<const int32_t* const*>(w + g_build->off_world_slot_table + 8u);
    const size_t first_walker = *reinterpret_cast<const size_t*>(w + g_build->off_world_first_walker);
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(w + g_build->off_world_local_slot);

    if (!r10::is_aligned_user_ptr(dq, 8u) || !r10::is_aligned_user_ptr(slot_beg, 4u) || !r10::is_aligned_user_ptr(slot_end, 4u)) {
        return nullptr;
    }
    if (slot_end <= slot_beg || local_slot < 0 || local_slot >= 64) {
        return nullptr;
    }
    const size_t slot_count = static_cast<size_t>(slot_end - slot_beg);
    if (slot_count == 0u || slot_count > 4096u || first_walker >= slot_count) {
        return nullptr;
    }

    const auto* map_ptr = *reinterpret_cast<void* const* const*>(dq + 0x00u);
    const size_t map_size = *reinterpret_cast<const size_t*>(dq + 0x08u);
    const uintptr_t s_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x10u);
    const uintptr_t s_first = *reinterpret_cast<const uintptr_t*>(dq + 0x18u);
    const uintptr_t s_last  = *reinterpret_cast<const uintptr_t*>(dq + 0x20u);
    void* const* const s_node = *reinterpret_cast<void* const* const*>(dq + 0x28u);
    const uintptr_t f_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x30u);
    const uintptr_t f_first = *reinterpret_cast<const uintptr_t*>(dq + 0x38u);
    const uintptr_t f_last  = *reinterpret_cast<const uintptr_t*>(dq + 0x40u);
    void* const* const f_node = *reinterpret_cast<void* const* const*>(dq + 0x48u);

    if (!r10::is_aligned_user_ptr(map_ptr, 8u) || map_size == 0u || map_size > 65536u) return nullptr;
    if (!r10::is_aligned_user_ptr(s_node, 8u) || !r10::is_aligned_user_ptr(f_node, 8u)) return nullptr;
    if (s_node < map_ptr || f_node < s_node || f_node >= map_ptr + map_size) return nullptr;
    if (s_cur < s_first || s_last < s_cur || f_cur < f_first || f_last < f_cur) return nullptr;

    const size_t stride = g_build->walker_stride;
    const size_t buf_elems = (s_last > s_first) ? ((s_last - s_first) / stride) : 0u;
    if (buf_elems == 0u || buf_elems > 64u) return nullptr;

    const size_t node_span = static_cast<size_t>(f_node - s_node);
    if (node_span > 512u || (node_span == 0u && f_cur <= s_cur)) return nullptr;
    const size_t count = (node_span == 0u)
        ? static_cast<size_t>((f_cur - s_cur) / stride)
        : (static_cast<size_t>(node_span - 1u) * buf_elems
           + static_cast<size_t>((f_cur - f_first) / stride)
           + static_cast<size_t>((s_last - s_cur) / stride));
    if (count == 0u || count > 512u) return nullptr;

    const size_t max_scan = (first_walker + count <= slot_count) ? count : (slot_count - first_walker);
    const size_t start_off = static_cast<size_t>((s_cur - s_first) / stride);

    for (size_t i = 0u; i < max_scan; ++i) {
        if (slot_beg[first_walker + i] == local_slot) {
            const size_t elem_off = start_off + i;
            const size_t node_off = elem_off / buf_elems;
            const size_t in_node = elem_off % buf_elems;
            if (node_off > node_span) return nullptr;
            auto* base = static_cast<uint8_t*>(s_node[node_off]);
            if (!r10::is_aligned_user_ptr(base, 8u)) return nullptr;
            void* walker = base + in_node * stride;
            return r10::is_aligned_user_ptr(walker, 8u) ? walker : nullptr;
        }
    }
    return nullptr;
}

float query_terrain_cb(double x, double z, float hint_y, void* user) {
    if (!g_query_terrain || !user) return 0.0f;
    return g_query_terrain(user, static_cast<float>(x), static_cast<float>(z), hint_y);
}

void sync_avatar_to_world_pos(void* avatar, void* physics, float dt, double wx, double wy, double wz, float yaw_rad) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    const float sy = r10::sinf_fast(yaw_rad);
    const float cy = r10::cosf_fast(yaw_rad);
    // Right-handed homogeneous basis: r0 = up x fwd = (-cy, 0, -sy) so det([r0, r1, fwd]) == +1.
    xf.r0[0] = -cy;  xf.r0[2] = -sy;
    xf.r1[1] = 1.0f;
    xf.fwd[0] = sy;  xf.fwd[2] = -cy;
    xf.r3[3] = 1.0f;
    xf.pos[0] = wx;  xf.pos[1] = wy;  xf.pos[2] = wz;  xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, dt, &xf);
}

float read_engine_interp_alpha() {
    if (!g_render_interp_alpha) return 1.0f;
    const float a = *g_render_interp_alpha;
    return r10::isfinite_f(a) ? r10::clampf(a, 0.0f, 1.0f) : 1.0f;
}

float read_engine_fixed_dt() {
    if (!g_fixed_dt) return 1.0f / 60.0f;
    const float dt = *g_fixed_dt;
    return (r10::isfinite_f(dt) && dt > 0.001f && dt < 0.1f) ? dt : (1.0f / 60.0f);
}

// Live Jolt capsule active check (exact match to stock avatar_world_step):
// returns true ONLY when the player walker's Jolt body is active (on foot); returns false whenever
// seated in a stock vehicle, Vehicle Framework vehicle, QH-400 helicopter, or any custom rideable mod.
bool is_avatar_jolt_body_active(void* physics, const void* av) {
    if (!physics || !r10::is_aligned_user_ptr(av) || !g_jolt_get_bi || !g_jolt_body_is_active) return false;
    void* bi_owner = g_jolt_get_bi(physics);
    if (!r10::is_aligned_user_ptr(bi_owner)) return false;
    void* body_iface = static_cast<uint8_t*>(bi_owner) + 0xF8u;
    const auto* body_id = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_jolt_body);
    if (*body_id == 0xFFFFFFFFu) return false;
    return g_jolt_body_is_active(body_iface, body_id) != 0u;
}

bool io_want_capture_keyboard() {
    if (!g_ui.get_io) return false;
    const auto* io = static_cast<const uint8_t*>(g_ui.get_io());
    return io && io[0xCAu] != 0u;
}

bool io_want_capture_mouse() {
    if (!g_ui.get_io) return false;
    const auto* io = static_cast<const uint8_t*>(g_ui.get_io());
    return io && io[0xC8u] != 0u;
}

float read_game_master_volume() {
    if (!g_get_settings) return 1.0f;
    const auto* s = static_cast<const uint8_t*>(g_get_settings());
    if (!r10::is_aligned_user_ptr(s)) return 1.0f;
    const float v = *reinterpret_cast<const float*>(s + g_build->off_settings_volume);
    return r10::isfinite_f(v) ? r10::clampf(v, 0.0f, 1.0f) : 1.0f;
}

// Config persistence (settings.ridge10_glider.toml in Dirt Town's settings directory)
bool build_config_path(char* out, size_t cap) {
    if (!g_settings_dir || !out || cap < 32u) return false;
    const StockPath* dir = g_settings_dir();
    if (!dir || !r10::is_aligned_user_ptr(dir->data, 1u) || dir->length == 0u || dir->length + 40u >= cap) return false;
    for (size_t i = 0u; i < dir->length; ++i) out[i] = dir->data[i];
    out[dir->length] = '\0';
    cstr_append(out, cap, kConfigFile);
    return true;
}

bool parse_toml_bool(const char* text, const char* key, bool& out) {
    if (!text || !key) return false;
    size_t klen = 0u;
    while (key[klen]) ++klen;
    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        bool match = true;
        for (size_t i = 0u; i < klen; ++i) {
            if (p[i] != key[i]) { match = false; break; }
        }
        if (match) {
            const char* q = p + klen;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q == '=') {
                ++q;
                while (*q == ' ' || *q == '\t') ++q;
                if (q[0] == 't' && q[1] == 'r' && q[2] == 'u' && q[3] == 'e') { out = true; return true; }
                if (q[0] == 'f' && q[1] == 'a' && q[2] == 'l' && q[3] == 's' && q[4] == 'e') { out = false; return true; }
            }
        }
        while (*p && *p != '\n') ++p;
    }
    return false;
}

bool parse_toml_int(const char* text, const char* key, int32_t& out) {
    if (!text || !key) return false;
    size_t klen = 0u;
    while (key[klen]) ++klen;
    const char* p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        bool match = true;
        for (size_t i = 0u; i < klen; ++i) {
            if (p[i] != key[i]) { match = false; break; }
        }
        if (match) {
            const char* q = p + klen;
            while (*q == ' ' || *q == '\t') ++q;
            if (*q == '=') {
                ++q;
                while (*q == ' ' || *q == '\t') ++q;
                int32_t sign = 1;
                if (*q == '-') { sign = -1; ++q; }
                if (*q >= '0' && *q <= '9') {
                    int32_t val = 0;
                    while (*q >= '0' && *q <= '9') { val = val * 10 + (*q - '0'); ++q; }
                    out = val * sign;
                    return true;
                }
            }
        }
        while (*p && *p != '\n') ++p;
    }
    return false;
}

void load_config_once() {
    if (g_config_loaded) return;
    g_config_loaded = true;
    char path[512]{};
    if (!build_config_path(path, sizeof(path))) return;
    if (!g_slot_sdl_load_file || !*g_slot_sdl_load_file) return;
    size_t sz = 0u;
    auto* data = static_cast<char*>(reinterpret_cast<SdlLoadFileFn>(*g_slot_sdl_load_file)(path, &sz));
    if (!data) return;
    parse_toml_bool(data, "enabled", g_cfg.enabled);
    parse_toml_bool(data, "ridge_lift", g_cfg.ridge_lift);
    parse_toml_bool(data, "thermals", g_cfg.thermals);
    parse_toml_bool(data, "show_hud", g_cfg.show_hud);
    parse_toml_bool(data, "invert_pitch", g_cfg.invert_pitch);
    parse_toml_bool(data, "default_first_person", g_cfg.default_first_person);
    int32_t vol_pct = 85;
    if (parse_toml_int(data, "audio_volume_pct", vol_pct)) {
        g_cfg.audio_volume = r10::clampf(static_cast<float>(vol_pct) / 100.0f, 0.0f, 1.5f);
    }
    int32_t min_cm = 45;
    if (parse_toml_int(data, "min_deploy_cm", min_cm)) {
        g_cfg.min_deploy_agl_m = r10::clampf(static_cast<float>(min_cm) / 100.0f, 0.25f, 2.50f);
    }
    sdl_free(data);
}

void save_config() {
    char path[512]{};
    if (!build_config_path(path, sizeof(path))) return;
    if (!g_slot_sdl_save_file || !*g_slot_sdl_save_file) return;

    char buf[512]{};
    auto append_kv_b = [&](const char* k, bool v) {
        cstr_append(buf, sizeof(buf), k);
        cstr_append(buf, sizeof(buf), v ? " = true\n" : " = false\n");
    };
    auto append_kv_i = [&](const char* k, int32_t v) {
        cstr_append(buf, sizeof(buf), k);
        cstr_append(buf, sizeof(buf), " = ");
        r10_hud::StrBuf num;
        num.put_int(v);
        cstr_append(buf, sizeof(buf), num.data);
        cstr_append(buf, sizeof(buf), "\n");
    };
    cstr_append(buf, sizeof(buf), "# RIDGE 10 Hang Glider settings\n");
    append_kv_b("enabled", g_cfg.enabled);
    append_kv_b("ridge_lift", g_cfg.ridge_lift);
    append_kv_b("thermals", g_cfg.thermals);
    append_kv_b("show_hud", g_cfg.show_hud);
    append_kv_b("invert_pitch", g_cfg.invert_pitch);
    append_kv_b("default_first_person", g_cfg.default_first_person);
    append_kv_i("audio_volume_pct", static_cast<int32_t>(g_cfg.audio_volume * 100.0f + 0.5f));
    append_kv_i("min_deploy_cm", static_cast<int32_t>(g_cfg.min_deploy_agl_m * 100.0f + 0.5f));

    size_t len = 0u;
    while (buf[len]) ++len;
    reinterpret_cast<SdlSaveFileFn>(*g_slot_sdl_save_file)(path, buf, len);
}

// Read Dirt Town's resolved control-scheme-independent WalkerInput for the local player!
// Dirt Town indexes world->inputs[] by active_machine (= first_walker + local_walker_idx when on foot).
r10::GliderInput read_native_walker_input(void* world, float ref_cam_yaw) {
    r10::GliderInput out{};
    if (!r10::is_aligned_user_ptr(world)) return out;
    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t beg = *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_inputs);
    const uintptr_t end = *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_inputs + 8u);
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + g_build->off_world_active_machine);
    if (!r10::is_aligned_user_ptr(beg) || end <= beg) return out;
    const size_t count = (end - beg) / 0x68u;
    if (active_idx < 0 || static_cast<size_t>(active_idx) >= count) return out;

    const auto* inp = reinterpret_cast<const uint8_t*>(beg + static_cast<size_t>(active_idx) * 0x68u);
    const float move_wx = *reinterpret_cast<const float*>(inp + 0x5Cu);
    const float move_wz = *reinterpret_cast<const float*>(inp + 0x60u);
    const uint8_t sprint = inp[0x64u];
    const uint8_t dev_run = inp[0x65u];
    const uint8_t jump_now = inp[0x66u];

    // Dirt Town projects player.walk_fwd / player.walk_side into world XZ using camera->yaw.
    // Projecting back onto (cam_fwd, cam_right) recovers clean pitch/roll across ALL control schemes!
    if (r10::isfinite_f(move_wx) && r10::isfinite_f(move_wz)) {
        const float sy = r10::sinf_fast(ref_cam_yaw);
        const float cy = r10::cosf_fast(ref_cam_yaw);
        // cam_fwd = (+sy, -cy), cam_right = (+cy, +sy)
        out.pitch_axis = r10::clampf(move_wx * sy - move_wz * cy, -1.0f, 1.0f);
        out.roll_axis  = r10::clampf(move_wx * cy + move_wz * sy, -1.0f, 1.0f);
    }
    out.speed_tuck = (sprint != 0u) || (dev_run != 0u);
    out.jump_held = (jump_now != 0u);
    out.jump_pressed = out.jump_held && !g_prev_native_jump;
    g_prev_native_jump = out.jump_held;
    return out;
}

// Poll gamepad right-stick look & RS-click camera toggle while flying (left stick & jump come natively from WalkerInput!)
void poll_gamepad_camera(float dt, float& out_dx_rad, float& out_dy_rad) {
    out_dx_rad = 0.0f;
    out_dy_rad = 0.0f;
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
    const float rx = static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 2 /*RIGHTX*/)) / 32767.0f;
    const float ry = static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 3 /*RIGHTY*/)) / 32767.0f;
    if (r10::absf(rx) > 0.14f) out_dx_rad = rx * 2.2f * dt;
    if (r10::absf(ry) > 0.14f) out_dy_rad = ry * 1.6f * dt;
    const bool rs_click = g_sdl_get_gp_btn(g_gamepad, 8 /*RIGHT_STICK*/);
    if (rs_click && !g_prev_gp_rs_click && g_glider.is_active()) {
        g_edge_cam_toggle = true;
    }
    g_prev_gp_rs_click = rs_click;
}

void pump_glider_audio(const r10::GliderAudioEvents& ev, bool paused) {
    const bool eff_muted = paused || g_window_minimized;
    const float vol = g_window_minimized ? 0.0f : (read_game_master_volume() * g_cfg.audio_volume);
    g_audio.set_targets(ev, vol, eff_muted);
    if (eff_muted && g_audio_stream && g_sdl_clear_audio
        && (!g_sdl_get_audio_queued || g_sdl_get_audio_queued(g_audio_stream) > 0)) {
        g_sdl_clear_audio(g_audio_stream);
    }
    if (!g_audio.clips_loaded || !g_sdl_open_audio || !g_sdl_put_audio || !g_sdl_get_audio_queued) return;

    if (!g_audio.any_audible()) return;
    if (!g_audio_stream) {
        const SdlAudioSpec spec = {0x8120u /*SDL_AUDIO_F32LE*/, 2, static_cast<int32_t>(r10_audio::GliderAudioMixer::kSampleRate)};
        g_audio_stream = g_sdl_open_audio(0xFFFFFFFFu /*DEFAULT_PLAYBACK*/, &spec, nullptr, nullptr);
        if (g_audio_stream && g_sdl_resume_audio) g_sdl_resume_audio(g_audio_stream);
    }
    if (!g_audio_stream) return;

    constexpr int kTargetQueuedBytes = static_cast<int>(r10_audio::GliderAudioMixer::kSampleRate * 2u * sizeof(float) / 15u);
    int safety = 0;
    while (g_sdl_get_audio_queued(g_audio_stream) < kTargetQueuedBytes && safety < 4) {
        g_audio.render_stereo_chunk(r10_audio::GliderAudioMixer::kMixChunkFrames, g_glider.bank);
        g_sdl_put_audio(g_audio_stream, g_audio.mix_buf, static_cast<int>(sizeof(g_audio.mix_buf)));
        ++safety;
    }
}

void suppress_held_tool_vis(void* av) {
    if (!r10::is_aligned_user_ptr(av)) return;
    auto* p = static_cast<uint8_t*>(av);
    *reinterpret_cast<float*>(p + 0x1198u) = 0.0f;
    p[0x119Cu] = 0u;
    *reinterpret_cast<float*>(p + 0x11A0u) = 0.0f;
    *reinterpret_cast<float*>(p + 0x11A4u) = 0.0f;
    *reinterpret_cast<float*>(p + 0x11A8u) = 0.0f;
    *reinterpret_cast<float*>(p + 0x11E0u) = 0.0f;
    p[0x11E4u] = 0u;
    *reinterpret_cast<uint16_t*>(p + 0x12FCu) = 0u;
    *reinterpret_cast<int32_t*>(p + 0x14ECu) = 0;
}

// ---------- Hooks ----------

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, r10::DtSeatPoseOut* out) {
    if (g_glider.is_active() && machine && machine == g_glider_pose_machine_override && out) {
        r10::build_glider_seat_pose(g_glider, *out);
        return 1u;
    }
    return g_orig_machine_get_seat_pose ? g_orig_machine_get_seat_pose(machine, out) : 0u;
}

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    if (!g_glider.is_active() || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    void* av = find_local_avatar(world);
    void* m0 = nullptr;
    uint8_t* m0_active_ptr = nullptr;
    if (r10::is_aligned_user_ptr(av)) {
        const auto* wb = static_cast<const uint8_t*>(world);
        const uintptr_t mbeg = *reinterpret_cast<const uintptr_t*>(wb + g_build->off_world_machines);
        const uintptr_t mend = *reinterpret_cast<const uintptr_t*>(wb + g_build->off_world_machines + 8u);
        if (r10::is_aligned_user_ptr(mbeg) && mend > mbeg) {
            void* cand = *reinterpret_cast<void* const*>(mbeg);
            if (r10::is_aligned_user_ptr(cand)) m0 = cand;
        }
        const uintptr_t act_arr = *reinterpret_cast<const uintptr_t*>(wb + g_build->off_world_machine_active);
        if (r10::is_aligned_user_ptr(act_arr)) {
            m0_active_ptr = reinterpret_cast<uint8_t*>(act_arr);
        }
    }
    if (!av || !m0) {
        if (orig) orig(world);
        return;
    }

    auto* riding_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding);
    auto* mode_ptr   = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    auto* fp_ptr     = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_fp_machine);
    const int32_t saved_riding = *riding_ptr;
    const int32_t saved_mode = *mode_ptr;
    const int32_t saved_fp = *fp_ptr;
    const uint8_t saved_m0_act = m0_active_ptr ? *m0_active_ptr : 1u;

    if (saved_riding < 0) *riding_ptr = 0;
    if (saved_mode == 2) *mode_ptr = 1;
    // Set fp_machine to 1 in 1st-person glider view so Dirt Town hides the pilot's head cleanly while keeping arms/hands visible!
    *fp_ptr = g_cam.first_person ? 1 : 0;
    if (m0_active_ptr) *m0_active_ptr = 1u;

    void** orig_vt = *reinterpret_cast<void***>(m0);
    constexpr size_t kGetSeatPoseSlot = 0x118u / sizeof(void*);
    if (r10::is_aligned_user_ptr(orig_vt) && orig_vt != g_glider_machine_vtable) {
        if (g_glider_orig_machine_vtable != orig_vt) {
            for (size_t i = 0u; i < 64u; ++i) g_glider_machine_vtable[i] = orig_vt[i];
            g_orig_machine_get_seat_pose = reinterpret_cast<MachineGetSeatPoseFn>(orig_vt[kGetSeatPoseSlot]);
            g_glider_machine_vtable[kGetSeatPoseSlot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
            g_glider_orig_machine_vtable = orig_vt;
        }
        *reinterpret_cast<void***>(m0) = g_glider_machine_vtable;
        g_glider_pose_machine_override = m0;
    }

    if (orig) orig(world);

    g_glider_pose_machine_override = nullptr;
    if (orig_vt) *reinterpret_cast<void***>(m0) = orig_vt;
    if (m0_active_ptr) *m0_active_ptr = saved_m0_act;
    *fp_ptr = saved_fp;
    *mode_ptr = saved_mode;
    *riding_ptr = saved_riding;
}

void WIN_ABI hook_avatar_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_draw_prep);
    if (!g_glider.is_active() || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    void* av = find_local_avatar(world);
    auto* riding_ptr = r10::is_aligned_user_ptr(av)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    auto* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t saved_riding = riding_ptr ? *riding_ptr : -1;
    const int32_t saved_mode = *mode_ptr;
    if (riding_ptr && saved_riding < 0) *riding_ptr = 0;
    if (saved_mode == 2) *mode_ptr = 1;
    if (orig) orig(world);
    *mode_ptr = saved_mode;
    if (riding_ptr) *riding_ptr = saved_riding;
}

void WIN_ABI hook_avatar_tool_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_tool_draw_prep);
    if (!g_glider.is_active() || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    void* av = find_local_avatar(world);
    auto* riding_ptr = r10::is_aligned_user_ptr(av)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    auto* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t saved_riding = riding_ptr ? *riding_ptr : -1;
    const int32_t saved_mode = *mode_ptr;
    if (riding_ptr && saved_riding < 0) *riding_ptr = 0;
    if (saved_mode == 2) *mode_ptr = 1;
    if (orig) orig(world);
    suppress_held_tool_vis(av);
    *mode_ptr = saved_mode;
    if (riding_ptr) *riding_ptr = saved_riding;
}

void reset_glider_for_world(void* world) {
    g_glider.reset_stowed();
    g_cam.initialized = false;
    g_renderer.reset_motion_history();
    g_last_world = world;
    g_prev_native_jump = false;
    g_have_cam_yaw = false;
    g_step_audio_ev = {};
    g_prev_ground_y = 0.0f;
    g_last_ground_y = 0.0f;
    g_last_ground_valid = false;
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    if (!r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    if (world != g_last_world) {
        reset_glider_for_world(world);
    }

    g_in_gameplay = true;
    const float fixed_dt = read_engine_fixed_dt();
    void* av = find_local_avatar(world);
    g_current_local_avatar = av;
    void* physics = world_physics(world);
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || g_last_paused;

    if (!r10::is_aligned_user_ptr(av)) {
        if (g_glider.is_active()) {
            g_glider.reset_stowed();
            g_step_audio_ev.active = false;
        }
        if (orig) orig(world);
        return;
    }

    auto* avb = static_cast<uint8_t*>(av);
    const int32_t ctrl_mode = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t riding    = *reinterpret_cast<const int32_t*>(avb + g_build->off_avatar_riding);
    const uint8_t in_water  = avb[g_build->off_avatar_in_water];
    const int32_t climb     = *reinterpret_cast<const int32_t*>(avb + g_build->off_avatar_climb_state);
    const uint8_t ragdoll   = avb[g_build->off_avatar_ragdoll];
    const uint32_t jolt_id  = *reinterpret_cast<const uint32_t*>(avb + g_build->off_avatar_jolt_body);
    auto* av_pos = reinterpret_cast<double*>(avb + g_build->off_avatar_pos);
    auto* av_vel = reinterpret_cast<float*>(avb + g_build->off_avatar_vel);
    const float av_yaw_now = *reinterpret_cast<const float*>(avb + g_build->off_avatar_yaw);
    const float ref_yaw = g_have_cam_yaw ? g_last_cam_yaw : av_yaw_now;

    // 1) If already gliding at tick start: step fixed-timestep physics and move avatar via stock
    //    avatar_seat_sync inside World::step (exact 1:1 tick lockstep with stock avatar_pose_prep!).
    if (g_glider.is_active()) {
        if (ctrl_mode != 2 || riding >= 0 || ragdoll != 0u || climb != 0) {
            g_glider.reset_stowed();
            g_step_audio_ev.active = false;
            if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, jolt_id, 1u);
            }
            if (orig) orig(world);
            return;
        }

        if (!menu_open) {
            const r10::GliderInput g_in = read_native_walker_input(world, ref_yaw);

            // Snapshot tick-(T-1) pose before advancing to tick-T so engine render_interp_alpha
            // interpolates wing, harness, and seated avatar across the exact same (T-1 -> T) interval.
            g_glider.snapshot_prev();
            g_prev_ground_y = g_last_ground_y;

            r10::GroundProbe probe{};
            if (g_query_terrain) {
                const float gx = static_cast<float>(g_glider.pos.x);
                const float gz = static_cast<float>(g_glider.pos.z);
                const float hint = static_cast<float>(g_glider.pos.y) + 8.0f;
                const float h0 = g_query_terrain(world, gx, gz, hint);
                if (r10::isfinite_f(h0)) {
                    probe.terrain_y = h0;
                    probe.terrain_valid = true;
                    if (!g_last_ground_valid) g_prev_ground_y = h0;
                    g_last_ground_y = h0;
                    g_last_ground_valid = true;
                    constexpr float kSpanSample = 4.5f;
                    const float hx = g_query_terrain(world, gx + kSpanSample, gz, h0 + 8.0f);
                    const float hz = g_query_terrain(world, gx, gz + kSpanSample, h0 + 8.0f);
                    if (r10::isfinite_f(hx) && r10::isfinite_f(hz)) {
                        const float dhdx = (hx - h0) / kSpanSample;
                        const float dhdz = (hz - h0) / kSpanSample;
                        probe.terrain_normal = r10::normalize_or({-dhdx, 1.0f, -dhdz}, {0.0f, 1.0f, 0.0f});
                    }
                }
            }
            if (g_query_water) {
                const float wy = g_query_water(world, static_cast<float>(g_glider.pos.x), static_cast<float>(g_glider.pos.z), static_cast<float>(g_glider.pos.y));
                if (r10::isfinite_f(wy) && wy > -500.0f) {
                    probe.water_y = wy;
                    probe.water_valid = true;
                }
            }
            if (g_phys_raycast_world && physics) {
                static const DtRawVec<uint32_t> kEmptyBodies{nullptr, nullptr, nullptr};
                const r10::Vec3 vdir = r10::normalize_or(g_glider.vel, {r10::sinf_fast(g_glider.yaw), 0.0f, -r10::cosf_fast(g_glider.yaw)});
                alignas(16) const double ray_orig[4] = {g_glider.pos.x, g_glider.pos.y - 0.65, g_glider.pos.z, 0.0};
                alignas(16) const float ray_dir[4] = {vdir.x, vdir.y, vdir.z, 0.0f};
                if (g_phys_raycast_world(physics, ray_orig, ray_dir, 4.5f, &kEmptyBodies, jolt_id) != 0u) {
                    const bool inner = g_phys_raycast_world(physics, ray_orig, ray_dir, 2.2f, &kEmptyBodies, jolt_id) != 0u;
                    probe.forward_blocked = true;
                    probe.forward_hit_dist_m = inner ? 1.5f : 3.5f;
                    probe.forward_hit_normal = -vdir;
                }
            }

            r10::GliderAudioEvents step_ev{};
            g_glider.step(g_in, probe, g_cfg, fixed_dt, step_ev);
            if (step_ev.trigger_deploy) g_step_audio_ev.trigger_deploy = true;
            if (step_ev.trigger_touchdown) g_step_audio_ev.trigger_touchdown = true;
            g_step_audio_ev.airspeed_mps = step_ev.airspeed_mps;
            g_step_audio_ev.dive_factor = step_ev.dive_factor;
            g_step_audio_ev.stall_factor = step_ev.stall_factor;
            g_step_audio_ev.active = step_ev.active;

            if (g_glider.is_active()) {
                // Move seated character WITH glider at fixed_dt inside World::step (matches stock avatar_world_step)
                if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, jolt_id, 0u);
                }
                const r10::Mat3 basis = g_glider.world_basis();
                const r10::HarnessPose hp = r10::compute_harness_pose(g_glider.weight_pitch, g_glider.weight_roll, g_glider.deploy_t);
                const r10::Vec3d hips_w = g_glider.pos + basis.mul(hp.pilot_hips_glider);
                sync_avatar_to_world_pos(av, physics, fixed_dt, hips_w.x, hips_w.y, hips_w.z, g_glider.yaw);
                *reinterpret_cast<float*>(avb + g_build->off_avatar_anim_timer) += fixed_dt;
            } else if (g_glider.just_stowed) {
                const double exit_y = probe.terrain_valid && g_glider.landed_soft
                    ? static_cast<double>(probe.terrain_y + 0.08f)
                    : (g_glider.pos.y - static_cast<double>(r10::GliderState::kPilotFootDropM));
                sync_avatar_to_world_pos(av, physics, fixed_dt, g_glider.pos.x, exit_y, g_glider.pos.z, g_glider.yaw);
                av_vel[0] = g_glider.stow_exit_vel.x;
                av_vel[1] = g_glider.stow_exit_vel.y;
                av_vel[2] = g_glider.stow_exit_vel.z;
                *reinterpret_cast<float*>(avb + g_build->off_avatar_yaw) = g_glider.yaw;
                if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, jolt_id, 1u);
                }
                g_renderer.reset_motion_history();
                host_log(DT_LOG_INFO, g_glider.landed_soft ? "RIDGE 10 Hang Glider landed" : "RIDGE 10 Hang Glider stowed");
            }
        }

        const bool still_gliding = g_glider.is_active();
        g_step_local_avatar = still_gliding ? av : nullptr;
        g_step_avatar_jolt_id = still_gliding ? jolt_id : 0xFFFFFFFFu;
        g_in_glider_avatar_step = still_gliding;
        if (orig) orig(world);
        g_in_glider_avatar_step = false;
        g_step_local_avatar = nullptr;
        g_step_avatar_jolt_id = 0xFFFFFFFFu;
        return;
    }

    // 2) Stowed at tick start: run stock on-foot avatar_world_step first, then check mid-air Jump deploy!
    g_in_glider_avatar_step = false;
    g_step_local_avatar = nullptr;
    g_step_avatar_jolt_id = 0xFFFFFFFFu;
    if (orig) orig(world);

    if (menu_open) return;

    const r10::GliderInput g_in = read_native_walker_input(world, ref_yaw);
    const uint8_t* gptr = *reinterpret_cast<const uint8_t* const*>(avb + g_build->off_avatar_ground_ptr);
    const bool on_ground = r10::is_aligned_user_ptr(gptr, 1u) && (gptr[0] != 0u);
    // Fast-path: when grounded or glider disabled, skip Jolt body-interface lookup and terrain query completely.
    if (on_ground || !g_cfg.enabled) {
        g_glider.update_on_foot_can_deploy(false, true, 0.0f, av_vel[1], g_in, g_cfg, fixed_dt);
        return;
    }

    const auto* wb = static_cast<const uint8_t*>(world);
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(wb + g_build->off_world_active_machine);
    const size_t first_walker = *reinterpret_cast<const size_t*>(wb + g_build->off_world_first_walker);
    const bool is_walker_active_machine = (active_idx >= 0) && (static_cast<size_t>(active_idx) >= first_walker);
    // Live Jolt capsule active check guarantees clean coexistence with Vehicle Framework, QH-400, and stock vehicles
    // even though custom vehicles now move the seated avatar with real vehicle velocity via avatar_seat_sync!
    const bool stock_eligible = (ctrl_mode == 2) && is_walker_active_machine && (riding < 0)
        && (in_water == 0u) && (climb == 0) && (ragdoll == 0u);
    const bool eligible = stock_eligible && is_avatar_jolt_body_active(physics, av);
    if (!eligible) {
        g_glider.update_on_foot_can_deploy(false, false, 0.0f, av_vel[1], g_in, g_cfg, fixed_dt);
        return;
    }
    const float ty = g_query_terrain
        ? g_query_terrain(world, static_cast<float>(av_pos[0]), static_cast<float>(av_pos[2]), static_cast<float>(av_pos[1]) + 2.0f)
        : 0.0f;
    const float feet_agl = r10::isfinite_f(ty) ? r10::maxf(0.0f, static_cast<float>(av_pos[1]) - ty) : 0.0f;

    if (g_glider.update_on_foot_can_deploy(eligible, on_ground, feet_agl, av_vel[1], g_in, g_cfg, fixed_dt)) {
        const r10::Vec3d feet{av_pos[0], av_pos[1], av_pos[2]};
        const r10::Vec3 v{av_vel[0], av_vel[1], av_vel[2]};
        r10::GliderAudioEvents deploy_ev{};
        g_glider.begin_deploy(feet, v, ref_yaw, deploy_ev);
        if (deploy_ev.trigger_deploy) g_step_audio_ev.trigger_deploy = true;
        g_step_audio_ev.active = true;
        g_step_audio_ev.airspeed_mps = g_glider.airspeed_mps;
        if (r10::isfinite_f(ty)) {
            g_prev_ground_y = ty;
            g_last_ground_y = ty;
            g_last_ground_valid = true;
        }
        g_cam.reset(g_cfg.default_first_person, g_glider.yaw);
        g_renderer.reset_motion_history();
        g_edge_cam_toggle = false;
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
            g_jolt_set_active(physics, jolt_id, 0u);
        }
        const r10::Mat3 basis = g_glider.world_basis();
        const r10::HarnessPose hp = r10::compute_harness_pose(g_glider.weight_pitch, g_glider.weight_roll, g_glider.deploy_t);
        const r10::Vec3d hips_w = g_glider.pos + basis.mul(hp.pilot_hips_glider);
        sync_avatar_to_world_pos(av, physics, fixed_dt, hips_w.x, hips_w.y, hips_w.z, g_glider.yaw);
        host_log(DT_LOG_INFO, "RIDGE 10 Hang Glider deployed");
    }
}

void WIN_ABI hook_walker_step(void* avatar, float dt, uint8_t flag) {
    if (g_glider.is_active() && avatar && (avatar == g_current_local_avatar || (g_in_glider_avatar_step && avatar == g_step_local_avatar))) {
        return;
    }
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_step);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local1(void* avatar, float dt, uint8_t flag) {
    if (g_glider.is_active() && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local1);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local2(void* avatar, float dt, uint8_t flag) {
    if (g_glider.is_active() && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local2);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_avatar_jolt_active(void* physics, uint32_t body_id, uint8_t active) {
    if (g_in_glider_avatar_step && body_id == g_step_avatar_jolt_id && body_id != 0xFFFFFFFFu) {
        active = 0u;
    }
    auto orig = reinterpret_cast<JoltSetActiveFn>(g_orig_avatar_jolt_active);
    if (orig) orig(physics, body_id, active);
}

void WIN_ABI hook_update_camera(void* world, void* input_state, r10::DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    if (world && world != g_last_world) {
        reset_glider_for_world(world);
    }

    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    g_in_gameplay = true;
    g_last_paused = (paused != 0u);
    load_config_once();
    request_assets_async();

    if (!r10::is_aligned_user_ptr(world) || !camera) return;

    // Render-frame hook ONLY: evaluate smooth glider pose at Dirt Town's live engine render_interp_alpha,
    // apply full-refresh-rate mouse/gamepad camera look, and pump spatial audio.
    // All physics stepping and avatar_seat_sync run at fixed_dt inside hook_avatar_world_step (World::step).
    const float render_dt = (dt > 0.0f && dt < 0.1f) ? dt : (1.0f / 60.0f);
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    const float engine_alpha = read_engine_interp_alpha();

    if (menu_open) {
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_edge_cam_toggle = false;
        if (g_glider.is_active()) {
            g_glider.update_render_pose(engine_alpha);
            g_cam.update(g_glider.render_pose, *camera, 0.0f, &query_terrain_cb, world);
        }
        r10::GliderAudioEvents silent{};
        pump_glider_audio(silent, true);
        g_last_cam_yaw = camera->yaw;
        g_have_cam_yaw = true;
        return;
    }

    if (g_glider.is_active()) {
        g_glider.update_render_pose(engine_alpha);

        // Camera controls at full monitor refresh rate (mouse + gamepad right-stick + [C]/RS view toggle)
        float gp_dx = 0.0f, gp_dy = 0.0f;
        poll_gamepad_camera(render_dt, gp_dx, gp_dy);
        if (g_edge_cam_toggle) {
            g_cam.toggle_view();
            g_edge_cam_toggle = false;
        }
        constexpr float kMouseSens = 0.0026f;
        g_cam.apply_look(g_acc_mouse_dx * kMouseSens + gp_dx, g_acc_mouse_dy * kMouseSens + gp_dy, g_acc_mouse_wheel, false);
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_cam.update(g_glider.render_pose, *camera, render_dt, &query_terrain_cb, world);
    }

    r10::GliderAudioEvents audio_ev = g_step_audio_ev;
    g_step_audio_ev.trigger_deploy = false;
    g_step_audio_ev.trigger_touchdown = false;
    if (!g_glider.is_active()) {
        audio_ev.active = false;
    }
    pump_glider_audio(audio_ev, false);
    g_last_cam_yaw = camera->yaw;
    g_have_cam_yaw = true;
}

void reset_world_session() {
    g_in_gameplay = false;
    g_last_paused = false;
    g_current_local_avatar = nullptr;
    g_step_local_avatar = nullptr;
    g_step_avatar_jolt_id = 0xFFFFFFFFu;
    g_in_glider_avatar_step = false;
    reset_glider_for_world(nullptr);
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;
    g_edge_cam_toggle = false;
    if (g_audio_stream && g_sdl_clear_audio) {
        g_sdl_clear_audio(g_audio_stream);
    }
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (g_in_gameplay && g_glider.is_active() && __atomic_load_n(&g_asset_state, __ATOMIC_ACQUIRE) == kAssetsReady) {
        const float engine_alpha = read_engine_interp_alpha();
        const float interp_ground_y = r10::lerpf(g_prev_ground_y, g_last_ground_y, engine_alpha);
        g_renderer.draw_glider(renderer, cmd, view, g_glider, engine_alpha, interp_ground_y, g_last_ground_valid, g_cpu_mesh, &vm_free);
        static bool s_logged_first_draw = false;
        if (!s_logged_first_draw && g_renderer.gpu_uploaded && g_renderer.pipe_opaque) {
            s_logged_first_draw = true;
            host_log(DT_LOG_INFO, "First live RIDGE 10 D3D12 PBR frame rendered into HDR scene + normal_depth + depth");
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

template <int SiteIdx>
void WIN_ABI hook_imgui_render_site() {
    if constexpr (SiteIdx != 1) {
        if (g_in_gameplay || g_last_world != nullptr) {
            reset_world_session();
        }
    } else if (g_in_gameplay && !g_last_paused && g_cfg.show_hud && g_glider.is_active()) {
        if (!g_menu_open_flag || *g_menu_open_flag == 0u) {
            r10_hud::draw_glider_hud(g_ui, g_glider, g_cam.first_person);
        }
    }
    auto orig = reinterpret_cast<ImGuiRenderFn>(g_orig_imgui_render[SiteIdx]);
    if (orig) orig();
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig) return false;
    for (int guard = 0; guard < 512; ++guard) {
        if (!orig(ev)) return false;
        if (!ev) return true;
        const auto* bytes = static_cast<const uint8_t*>(ev);
        const uint32_t type = *reinterpret_cast<const uint32_t*>(bytes);

        if (type == 0x206u /*WINDOW_MINIMIZED*/) { g_window_minimized = true; return true; }
        if (type == 0x209u || type == 0x208u || type == 0x202u || type == 0x20Eu) { g_window_minimized = false; return true; }
        if (type == 1620u /*GAMEPAD_REMOVED*/) { g_gamepad = nullptr; g_prev_gp_rs_click = false; return true; }
        if (type == 1619u /*GAMEPAD_ADDED*/) { g_gp_scan_counter = 0u; return true; }

        if (!g_in_gameplay || !g_glider.is_active()) return true;
        const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || g_last_paused;
        if (menu_open) return true;

        // Camera view toggle [C] (scancode 6) while gliding
        if (type == 768u /*KEY_DOWN*/ && bytes[37] == 0u && !io_want_capture_keyboard()) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(bytes + 24u);
            if (sc == 6u /*C*/) {
                g_edge_cam_toggle = true;
                continue;
            }
        }
        // Accumulate mouse look & chase zoom while gliding
        if (type == 1024u /*MOUSE_MOTION*/ && !io_want_capture_mouse()) {
            g_acc_mouse_dx += *reinterpret_cast<const float*>(bytes + 36u);
            g_acc_mouse_dy += *reinterpret_cast<const float*>(bytes + 40u);
            return true;
        }
        if (type == 1027u /*MOUSE_WHEEL*/ && !io_want_capture_mouse()) {
            g_acc_mouse_wheel += *reinterpret_cast<const float*>(bytes + 28u);
            continue;
        }
        return true;
    }
    return false;
}

void WIN_ABI hook_destroy_device(void* dev) {
    reset_world_session();
    if (g_asset_thread) {
        WaitForSingleObject(g_asset_thread, 5000u);
        CloseHandle(g_asset_thread);
        g_asset_thread = nullptr;
    }
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
        g_audio_stream = nullptr;
    }
    g_renderer.release_gpu();
    auto orig = reinterpret_cast<DestroyDeviceFn>(g_orig_destroy_device);
    if (orig) orig(dev);
}

// Native MOD SETTINGS -> RIDGE 10 GLIDER section
void on_mod_settings_ui(float row_height, void*) {
    load_config_once();
    if (!g_ui.draw_label || !g_ui.paper_button || !g_ui.same_line || !g_ui.cursor || !g_ui.font_size) return;

    const float unit = g_ui.font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    const r10_hud::Vec2 origin = g_ui.cursor();
    bool dirty = false;

    if (g_ui.paper_button(g_cfg.enabled ? "Glider: ON###r10_en" : "Glider: OFF###r10_en", 0u, g_cfg.enabled ? 0u : 1u, 0.85f, nullptr)) {
        g_cfg.enabled = !g_cfg.enabled;
        if (!g_cfg.enabled && g_glider.is_active()) g_glider.reset_stowed();
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.4f);
    if (g_ui.paper_button(g_cfg.ridge_lift ? "Ridge Lift: ON###r10_rl" : "Ridge Lift: OFF###r10_rl", 0u, g_cfg.ridge_lift ? 0u : 1u, 0.85f, nullptr)) {
        g_cfg.ridge_lift = !g_cfg.ridge_lift;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.4f);
    if (g_ui.paper_button(g_cfg.thermals ? "Thermals: ON###r10_th" : "Thermals: OFF###r10_th", 0u, g_cfg.thermals ? 0u : 1u, 0.85f, nullptr)) {
        g_cfg.thermals = !g_cfg.thermals;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.4f);
    if (g_ui.paper_button(g_cfg.show_hud ? "HUD: ON###r10_hud" : "HUD: OFF###r10_hud", 0u, g_cfg.show_hud ? 0u : 1u, 0.85f, nullptr)) {
        g_cfg.show_hud = !g_cfg.show_hud;
        dirty = true;
    }

    if (g_ui.set_cursor) {
        g_ui.set_cursor({origin.x, origin.y + line_h});
        if (g_ui.paper_button(g_cfg.invert_pitch ? "Pitch: INVERTED###r10_inv" : "Pitch: WEIGHT-SHIFT###r10_inv", 0u, 0u, 0.85f, nullptr)) {
            g_cfg.invert_pitch = !g_cfg.invert_pitch;
            dirty = true;
        }
        g_ui.same_line(0.0f, unit * 0.4f);
        if (g_ui.paper_button(g_cfg.default_first_person ? "Cam: 1ST PERSON###r10_cam" : "Cam: CHASE###r10_cam", 0u, 0u, 0.85f, nullptr)) {
            g_cfg.default_first_person = !g_cfg.default_first_person;
            dirty = true;
        }
        g_ui.same_line(0.0f, unit * 0.4f);
        if (g_ui.paper_button("Vol -10%###r10_vdn", 0u, 0u, 0.85f, nullptr)) {
            g_cfg.audio_volume = r10::maxf(0.0f, g_cfg.audio_volume - 0.10f);
            dirty = true;
        }
        g_ui.same_line(0.0f, unit * 0.3f);
        if (g_ui.paper_button("Vol +10%###r10_vup", 0u, 0u, 0.85f, nullptr)) {
            g_cfg.audio_volume = r10::minf(1.50f, g_cfg.audio_volume + 0.10f);
            dirty = true;
        }
    }

    if (dirty) save_config();
}

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u) {
        g_hmodule = mod;
        DisableThreadLibraryCalls(mod);
    } else if (reason == 0u) {
        if (!g_asset_thread) {
            g_cpu_mesh.release_decoded_textures(&vm_free);
            if (g_cpu_mesh.raw_file) { vm_free(g_cpu_mesh.raw_file); g_cpu_mesh.raw_file = nullptr; }
            if (g_audio.wind.clip.raw_alloc) vm_free(g_audio.wind.clip.raw_alloc);
            if (g_audio.dive.clip.raw_alloc) vm_free(g_audio.dive.clip.raw_alloc);
            if (g_audio.luff.clip.raw_alloc) vm_free(g_audio.luff.clip.raw_alloc);
            if (g_audio.deploy.clip.raw_alloc) vm_free(g_audio.deploy.clip.raw_alloc);
            if (g_audio.touchdown.clip.raw_alloc) vm_free(g_audio.touchdown.clip.raw_alloc);
        }
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        g_build = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kLogTag, "Unsupported Dirt Town build (requires Steam build 27267753, 27184849, or 27140130); skipping RIDGE 10");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_api = *api;
    g_glider.reset_stowed();
    g_renderer.renderer_tail_delta = g_build->renderer_tail_delta;

    // Preserve scene depth buffer (STORE=0) even when dlss.dll / qh400 is not installed
    {
        const auto* depth_store_byte = static_cast<const uint8_t*>(api->resolve_rva(g_build->depth_store_rva));
        if (depth_store_byte && *depth_store_byte == 1u) {
            const uint8_t exp = 1u, rep = 0u;
            api->patch_bytes(g_build->depth_store_rva, &exp, &rep, 1u);
        }
    }

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;
    const uint32_t id = g_build->imgui_delta;

    g_query_terrain       = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_terrain));
    g_query_water         = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_water));
    g_jolt_set_active     = reinterpret_cast<JoltSetActiveFn>(api->resolve_rva(g_build->jolt_set_active));
    g_jolt_get_bi         = reinterpret_cast<JoltGetBiFn>(api->resolve_rva(g_build->jolt_get_body_interface));
    g_jolt_body_is_active = reinterpret_cast<JoltBodyIsActiveFn>(api->resolve_rva(g_build->jolt_body_is_active));
    g_avatar_seat_sync    = reinterpret_cast<AvatarSeatSyncFn>(api->resolve_rva(g_build->avatar_seat_sync));
    g_phys_raycast_world  = reinterpret_cast<PhysRaycastWorldFn>(api->resolve_rva(g_build->phys_raycast_world));
    g_render_interp_alpha = static_cast<const float*>(api->resolve_rva(g_build->render_interp_alpha));
    g_fixed_dt            = static_cast<const float*>(api->resolve_rva(g_build->fixed_dt));
    g_settings_dir        = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_get_settings        = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_menu_open_flag      = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    auto& gpu = g_renderer.gpu;
    gpu.create_buffer      = reinterpret_cast<decltype(gpu.create_buffer)>(api->resolve_rva(0x135C170u + td));
    gpu.release_buffer     = reinterpret_cast<decltype(gpu.release_buffer)>(api->resolve_rva(0x135E8E0u + td));
    gpu.create_xfer        = reinterpret_cast<decltype(gpu.create_xfer)>(api->resolve_rva(0x135C1F0u + td));
    gpu.release_xfer       = reinterpret_cast<decltype(gpu.release_xfer)>(api->resolve_rva(0x135E950u + td));
    gpu.map_xfer           = reinterpret_cast<decltype(gpu.map_xfer)>(api->resolve_rva(0x135E3B0u + td));
    gpu.unmap_xfer         = reinterpret_cast<decltype(gpu.unmap_xfer)>(api->resolve_rva(0x135F800u + td));
    gpu.begin_copy         = reinterpret_cast<decltype(gpu.begin_copy)>(api->resolve_rva(0x135BD70u + td));
    gpu.upload_buf         = reinterpret_cast<decltype(gpu.upload_buf)>(api->resolve_rva(0x135F8C0u + td));
    gpu.end_copy           = reinterpret_cast<decltype(gpu.end_copy)>(api->resolve_rva(0x135C610u + td));
    gpu.create_shader      = reinterpret_cast<decltype(gpu.create_shader)>(api->resolve_rva(0x135C1D0u + td));
    gpu.release_shader     = reinterpret_cast<decltype(gpu.release_shader)>(api->resolve_rva(0x135E930u + td));
    gpu.create_pipeline    = reinterpret_cast<decltype(gpu.create_pipeline)>(api->resolve_rva(0x135C1B0u + td));
    gpu.release_pipeline   = reinterpret_cast<decltype(gpu.release_pipeline)>(api->resolve_rva(0x135E910u + td));
    gpu.begin_render       = reinterpret_cast<decltype(gpu.begin_render)>(api->resolve_rva(0x135BD80u + td));
    gpu.end_render         = reinterpret_cast<decltype(gpu.end_render)>(api->resolve_rva(0x135C620u + td));
    gpu.bind_pipeline      = reinterpret_cast<decltype(gpu.bind_pipeline)>(api->resolve_rva(0x135BE20u + td));
    gpu.bind_vertex        = reinterpret_cast<decltype(gpu.bind_vertex)>(api->resolve_rva(0x135BE40u + td));
    gpu.bind_index         = reinterpret_cast<decltype(gpu.bind_index)>(api->resolve_rva(0x135BE30u + td));
    gpu.set_viewport       = reinterpret_cast<decltype(gpu.set_viewport)>(api->resolve_rva(0x135EF00u + td));
    gpu.set_scissor        = reinterpret_cast<decltype(gpu.set_scissor)>(api->resolve_rva(0x135EEC0u + td));
    gpu.push_vs_uniform    = reinterpret_cast<decltype(gpu.push_vs_uniform)>(api->resolve_rva(0x135E720u + td));
    gpu.push_ps_uniform    = reinterpret_cast<decltype(gpu.push_ps_uniform)>(api->resolve_rva(0x135E710u + td));
    gpu.draw_indexed       = reinterpret_cast<decltype(gpu.draw_indexed)>(api->resolve_rva(0x135C550u + td));
    gpu.create_texture     = reinterpret_cast<decltype(gpu.create_texture)>(api->resolve_rva(0x135C1E0u + td));
    gpu.release_texture    = reinterpret_cast<decltype(gpu.release_texture)>(api->resolve_rva(0x135E940u + td));
    gpu.create_sampler     = reinterpret_cast<decltype(gpu.create_sampler)>(api->resolve_rva(0x135C1C0u + td));
    gpu.release_sampler    = reinterpret_cast<decltype(gpu.release_sampler)>(api->resolve_rva(0x135E920u + td));
    gpu.bind_frag_samplers = reinterpret_cast<decltype(gpu.bind_frag_samplers)>(api->resolve_rva(0x135BDF0u + td));
    gpu.upload_to_texture  = reinterpret_cast<decltype(gpu.upload_to_texture)>(api->resolve_rva(0x135F8D0u + td));
    gpu.generate_mipmaps   = reinterpret_cast<decltype(gpu.generate_mipmaps)>(api->resolve_rva(0x135C910u + td));

    g_sdl_get_gamepads     = reinterpret_cast<SdlGetGamepadsFn>(api->resolve_rva(0x135D180u + td));
    g_sdl_open_gamepad     = reinterpret_cast<SdlOpenGamepadFn>(api->resolve_rva(0x135E580u + td));
    g_sdl_get_gp_axis      = reinterpret_cast<SdlGetGamepadAxisFn>(api->resolve_rva(0x135CEB0u + td));
    g_sdl_get_gp_btn       = reinterpret_cast<SdlGetGamepadBtnFn>(api->resolve_rva(0x135CEE0u + td));
    g_sdl_open_audio       = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio        = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio     = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_audio_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_clear_audio      = reinterpret_cast<SdlClearAudioFn>(api->resolve_rva(0x135BF40u + td));
    g_sdl_destroy_audio    = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));

    g_slot_sdl_load_file   = static_cast<void* const*>(api->resolve_rva(0x1AE62B8u + sd));
    g_slot_sdl_save_file   = static_cast<void* const*>(api->resolve_rva(0x1AE7458u + sd));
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
    g_ui.same_line         = reinterpret_cast<decltype(g_ui.same_line)>(api->resolve_rva(0x176E9C0u + id));
    g_ui.font_size         = reinterpret_cast<decltype(g_ui.font_size)>(api->resolve_rva(0x17696B0u + id));
    g_ui.paper_button      = reinterpret_cast<decltype(g_ui.paper_button)>(api->resolve_rva(g_build->ui_paper_button));
    g_ui.calc_text_size    = reinterpret_cast<decltype(g_ui.calc_text_size)>(api->resolve_rva(0x1765F80u + id));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kLogTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    CHECK_OK(api->hook_call(g_build->update_camera_site, g_build->update_camera_target, reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera), "update_camera");
    CHECK_OK(api->hook_call(g_build->scene_post_site, g_build->scene_post_target, reinterpret_cast<void*>(&hook_scene_post), &g_orig_scene_post), "scene_post");
    constexpr ImGuiRenderFn kImGuiHooks[4] = {
        &hook_imgui_render_site<0>,
        &hook_imgui_render_site<1>,
        &hook_imgui_render_site<2>,
        &hook_imgui_render_site<3>,
    };
    for (size_t i = 0u; i < 4u; ++i) {
        CHECK_OK(api->hook_call(g_build->imgui_render_sites[i], g_build->imgui_render_target,
                                reinterpret_cast<void*>(kImGuiHooks[i]), &g_orig_imgui_render[i]), "imgui_render");
    }
    CHECK_OK(api->hook_call(g_build->avatar_draw_prep_site, g_build->avatar_draw_prep_target, reinterpret_cast<void*>(&hook_avatar_draw_prep), &g_orig_avatar_draw_prep), "avatar_draw_prep");
    CHECK_OK(api->hook_call(g_build->avatar_tool_draw_prep_site, g_build->avatar_tool_draw_prep_target, reinterpret_cast<void*>(&hook_avatar_tool_draw_prep), &g_orig_avatar_tool_draw_prep), "avatar_tool_draw_prep");
    CHECK_OK(api->hook_call(g_build->avatar_pose_prep_site, g_build->avatar_pose_prep_target, reinterpret_cast<void*>(&hook_avatar_pose_prep), &g_orig_avatar_pose_prep), "avatar_pose_prep");
    CHECK_OK(api->hook_call(g_build->avatar_world_step_site, g_build->avatar_world_step_target, reinterpret_cast<void*>(&hook_avatar_world_step), &g_orig_avatar_world_step), "avatar_world_step");
    CHECK_OK(api->hook_call(g_build->walker_step_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_step), &g_orig_walker_step), "walker_step");
    CHECK_OK(api->hook_call(g_build->walker_local1_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_local1), &g_orig_walker_local1), "walker_local1");
    CHECK_OK(api->hook_call(g_build->walker_local2_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_local2), &g_orig_walker_local2), "walker_local2");
    CHECK_OK(api->hook_call(g_build->avatar_jolt_active_site, g_build->jolt_set_active, reinterpret_cast<void*>(&hook_avatar_jolt_active), &g_orig_avatar_jolt_active), "avatar_jolt_active");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd, reinterpret_cast<void*>(&hook_destroy_device), &g_orig_destroy_device), "destroy_device");
    CHECK_OK(api->hook_sdl_thunk(0x135E690u + td, 0x1AE6488u + sd, reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event), "poll_event");

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("RIDGE 10 GLIDER", &on_mod_settings_ui, nullptr);
    }

    auto bind_services = +[](void* user) {
        const auto* host = static_cast<const DtHostApi*>(user);
        if (!host || !DT_HOST_HAS_FIELD(host, query_service) || !host->query_service) return;
        if (!g_renderer.temporal_mv_svc) {
            uint32_t ver = 0u;
            const auto* mv = static_cast<const DtTemporalMvApi*>(
                host->query_service(DT_TEMPORAL_MV_SERVICE_NAME, DT_TEMPORAL_MV_API_VERSION, &ver));
            if (mv && DT_TEMPORAL_MV_HAS_FIELD(mv, submit_rigid_draw) && mv->is_active && mv->submit_rigid_draw) {
                g_renderer.temporal_mv_svc = mv;
                host->log(DT_LOG_INFO, kLogTag, "Bound dt.temporal_mv v1 for RIDGE 10 rigid motion vectors");
            }
        }
    };
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(bind_services, &g_host_api);
    } else {
        bind_services(&g_host_api);
    }

    api->log(DT_LOG_INFO, kLogTag, "RIDGE 10 Hang Glider initialized (press Jump mid-air on any control scheme)");
    return DT_MOD_OK;
}

} // extern "C"
