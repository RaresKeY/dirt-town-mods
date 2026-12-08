/* Dirt Town Quartz QH-400 Utility Helicopter — Standalone Runtime Plugin (qh400_heli.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590, Build 27140130 (stock dirttown.exe SHA-256 verified at load).
 */

#include "dt_mod_api.h"
#include "dt_vehicle_framework_api.h"
#include "qh400_audio.h"
#include "qh400_bindings.h"
#include "qh400_controls_ui.h"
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
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        __builtin_memcpy(&w, s + i, sizeof(w));
        __builtin_memcpy(d + i, &w, sizeof(w));
    }
    for (; i < n; ++i) d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t w = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __builtin_memcpy(d + i, &w, sizeof(w));
    }
    for (; i < n; ++i) d[i] = b;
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
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t menu_open_flag;
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t imgui_delta;
    uint32_t ui_draw_label;
    uint32_t ui_translate;
    uint32_t ui_paper_button;
    uint32_t ui_header;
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
    uint32_t controls_panel_site;
    uint32_t controls_panel_target;
    uint32_t controls_showing_begin_site;
    uint32_t controls_showing_end_site;
    uint32_t controls_before_filter_site;
    uint32_t controls_scroll_end_site;
    uint32_t controls_scroll_end_target;
    uint32_t controls_auto_showing_site;
    uint32_t controls_auto_showing_target;
    uint32_t controls_reset_confirm_site;
    uint32_t controls_reset_confirm_target;
    uint32_t off_world_physics;
    uint32_t off_world_walker_pool;
    uint32_t off_world_first_walker;
    uint32_t off_world_machines;
    uint32_t off_world_active_machine;
    uint32_t off_world_control_mode;
    uint32_t off_world_local_slot;
    uint32_t off_world_slot_table;
    uint32_t walker_stride;
    uint32_t off_avatar_jolt_body;
    uint32_t off_avatar_pos;
    uint32_t off_avatar_riding;
    uint32_t renderer_tail_delta;
    uint32_t off_world_chains;
    uint32_t chain_solver_entry_stride;
    uint32_t phys_add_body;
    uint32_t phys_destroy_body;
    uint32_t phys_set_body_xform;
    uint32_t phys_get_chain_solver;
    uint32_t phys_add_compound_child;
    uint32_t jph_shape_settings_create;
    uint32_t jph_shape_settings_sub_dtor;
    uint32_t jph_bcs_dtor;
    uint32_t jph_static_compound_vtable_ptr;
    uint32_t jph_compound_base_vtable_ptr;
    uint32_t jph_free_fn_ptr;
    uint32_t exe_aligned_alloc;
    uint32_t exe_aligned_free;
    uint32_t chain_gather_site;
    uint32_t chain_gather_target;
    uint32_t chain_endpoint_offset_target;
    uint32_t chain_endpoint_offset_count;
    uint32_t chain_endpoint_offset_sites[4];
    uint32_t chain_validate_target;
    uint32_t chain_validate_sites[10];
};

constexpr Qh400BuildTable kBuild27184849 = {
    0xC0B044u, 0xC966A0u, 0xC97550u, 0x2FFFA0u, 0x44CE70u, 0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200u, 0x780E0u, 0x73340u, 0x12DDBA0u, 0x134D3B0u, 0x1308B90u, 0x12DDD50u,
    0x7C9336u, 0x7A1160u, 0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u, 0x1152FF7u, 0xE06A80u, 0x1152343u, 0xCBE030u,
    0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
    0x1251010u, 0x1245410u, 0x12459ABu, 0x1245A40u, 0x1245E3Au,
    0x124C556u, 0x12DE6D0u, 0x1260416u, 0x131EEB0u,
    0x1251740u, 0x19550u,
    0x48C0u, 0x12010u, 0x14E10u, 0x14EE0u, 0x152ECu, 0x152F0u, 0x153B4u, 0x153B8u, 0x6F80u,
    0xDA0u, 0xE80u, 0xF40u, 0x48u,
    0x10E70u, 0xBE0u,
    0x2FAB00u, 0x2FC3C0u, 0x2FCF70u, 0x302580u, 0x308BC0u,
    0x1708560u, 0x195DC90u, 0x1933B90u,
    0x1D5DA60u, 0x1D5D990u, 0x1D5CF60u,
    0x1B43CD0u, 0x1B43BF0u,
    0xDC516Cu, 0xDB4C30u,
    0xD89E10u, 4u, {0xDA066Eu, 0xDA07EFu, 0xDA08DDu, 0xDA1A7Du},
    0xD987B0u, {0xD9942Cu, 0xD995D2u, 0xD995E9u, 0xD9C15Cu, 0xDB72A7u, 0xDB72BEu, 0xDB8B3Cu, 0xDBF5E3u, 0xDBF671u, 0xDC3968u},
};

constexpr Qh400BuildTable kBuild27140130 = {
    0xBC57C4u, 0xC4E680u, 0xC4F530u, 0x2E2A20u, 0x42A9B0u, 0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0x0u, 0x0u, 0x0u, 0x126B6E0u, 0x12DA670u, 0x1296150u, 0x126B890u,
    0x797EE4u, 0x7726A0u, 0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u, 0x0u, 0x0u, 0x10F3F60u, 0xC74C30u,
    0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
    0x11E68D0u, 0x11DAE20u, 0x11DB3BEu, 0x11DB458u, 0x11DB85Cu,
    0x11E1E7Au, 0x126C210u, 0x11F3C13u, 0x12AC810u,
    0x11E7028u, 0x19520u,
    0x4890u, 0x11DD0u, 0x14B90u, 0x14C60u, 0x1506Cu, 0x15070u, 0x15134u, 0x15138u, 0x6F60u,
    0xD80u, 0xE60u, 0xF20u, 0x0u,
    0x10CD0u, 0xBC0u,
    0x2DD580u, 0x2DEE40u, 0x2DF9F0u, 0x2E5000u, 0x2EB640u,
    0x1695220u, 0x18E9350u, 0x18BF250u,
    0x1CDC5C0u, 0x1CDC4F0u, 0x1CDBAC0u,
    0x1ACC650u, 0x1ACC570u,
    0xD7319Cu, 0xD727D0u,
    0xD3EE50u, 3u, {0xD578BFu, 0xD579ADu, 0xD5A01Du, 0u},
    0xD4E870u, {0xD4F48Cu, 0xD4F632u, 0xD4F649u, 0xD528CCu, 0xD584E8u, 0xD5C7A4u, 0xD5C7BBu, 0xD5E1F1u, 0xD61713u, 0xD617A1u},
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

struct alignas(16) DtIkTarget {
    double pos[4];       // +0x00: world target {x, y, z, 1.0}
    float dir[4];        // +0x20: pole/direction hint
    uint8_t valid;       // +0x30: 1 when active
    uint8_t pad_31[15];
    float extra_q[4];    // +0x40: {0, 0, 0, 1}
    uint8_t rest[0x90];  // +0x50..+0xDF
};
static_assert(sizeof(DtIkTarget) == 0xE0);

struct alignas(16) DtSeatPoseOut {
    float r0[4];            // +0x00: right axis
    float r1[4];            // +0x10: up axis
    float fwd[4];           // +0x20: forward axis
    float r3[4];            // +0x30: {0, 0, 0, 1}
    double seat_pos[4];     // +0x40: seat world pos
    DtIkTarget left_hand;   // +0x60..+0x13F
    DtIkTarget right_hand;  // +0x140..+0x21F
    DtIkTarget left_foot;   // +0x220..+0x2FF
    DtIkTarget right_foot;  // +0x300..+0x3DF
    float spring_off[4];    // +0x3E0..+0x3EF
    const char* seat_clip;  // +0x3F0..+0x3F7
};
static_assert(offsetof(DtSeatPoseOut, seat_pos) == 0x40);
static_assert(offsetof(DtSeatPoseOut, left_hand) == 0x60);
static_assert(offsetof(DtSeatPoseOut, right_hand) == 0x140);
static_assert(offsetof(DtSeatPoseOut, left_foot) == 0x220);
static_assert(offsetof(DtSeatPoseOut, right_foot) == 0x300);
static_assert(offsetof(DtSeatPoseOut, spring_off) == 0x3E0);
static_assert(offsetof(DtSeatPoseOut, seat_clip) == 0x3F0);

using MachineGetSeatPoseFn = uint8_t (WIN_ABI *)(void*, DtSeatPoseOut*);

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
using AvatarWorldFn = void (WIN_ABI *)(void*);
using WalkerStepFn = void (WIN_ABI *)(void*, uint64_t, uint64_t, uint64_t);
using ControlsPanelFn = uint64_t (WIN_ABI *)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using ControlsScrollEndFn = void (WIN_ABI *)(void*);
using ControlsAutoShowingFn = int32_t (WIN_ABI *)(void*);
using ControlsResetConfirmFn = void (WIN_ABI *)(void*);
using BeginComboFn = bool (WIN_ABI *)(const char*, const char*, int);
using EndComboFn = void (WIN_ABI *)();
using SetCursorFn = void (WIN_ABI *)(const qh_hud::Vec2&);
using TerrainQueryFn = float (WIN_ABI *)(const void*, float, float, float);
using JoltSetActiveFn = void (WIN_ABI *)(void*, uint32_t, uint8_t);
using AvatarSeatSyncFn = void (WIN_ABI *)(void*, void*, float, const void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using GetSettingsFn = const void* (WIN_ABI *)();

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

template <typename T>
struct DtRawVec {
    T* begin;
    T* end;
    T* cap;
};

struct alignas(32) DtPickCandidate {
    uint32_t jolt_body_id;
    uint32_t pad04[3];
    uint8_t pad10[16];
    double world_pos[4];
    int32_t obj_idx;
    uint8_t kind;
    uint8_t pad45[3];
    int32_t rec_or_prop_idx;
    uint32_t pad4c;
    char* name_ptr;
    size_t name_len;
    char name_buf[16];
    float extra;
    uint32_t pad74[3];
};
static_assert(sizeof(DtPickCandidate) == 0x80);
static_assert(offsetof(DtPickCandidate, world_pos) == 0x20);
static_assert(offsetof(DtPickCandidate, kind) == 0x44);
static_assert(offsetof(DtPickCandidate, name_ptr) == 0x50);
static_assert(offsetof(DtPickCandidate, name_buf) == 0x60);

struct alignas(16) DtChildShapeDesc {
    float pos[4];
    float quat[4];
    float extents[4];
    float convex_radius;
    uint8_t pad34;
    uint8_t is_capsule;
    uint8_t pad36[2];
    float hull_flag;
    uint32_t pad3c[0];
};
static_assert(sizeof(DtChildShapeDesc) == 0x40);
static_assert(offsetof(DtChildShapeDesc, is_capsule) == 0x35);

struct alignas(16) DtShapeResult {
    void* shape;
    uint8_t pad08[24];
    uint8_t state;
    uint8_t pad21[15];
};
static_assert(offsetof(DtShapeResult, state) == 0x20);

struct DtHeliAttachSpec {
    qh::Vec3 local_pos;
    qh::Vec3 local_nrm;
    const char* label;
};

constexpr int32_t kHeliObjMarker = 0x40514800;
constexpr DtHeliAttachSpec kHeliAttach[5] = {
    {{ 0.000f, 0.255f,  0.000f}, { 0.0f, -1.0f,  0.0f}, "QH-400 Belly"},
    {{ 0.000f, 0.450f, -1.035f}, { 0.0f,  0.0f, -1.0f}, "QH-400 Front"},
    {{ 0.000f, 0.450f,  0.855f}, { 0.0f,  0.0f,  1.0f}, "QH-400 Rear"},
    {{-1.195f, 0.092f, -0.090f}, {-1.0f,  0.0f,  0.0f}, "QH-400 Left"},
    {{ 1.195f, 0.092f, -0.090f}, { 1.0f,  0.0f,  0.0f}, "QH-400 Right"},
};

using PhysAddBodyFn = uint32_t (WIN_ABI *)(void*, const void*, uint8_t);
using PhysDestroyBodyFn = uint8_t (WIN_ABI *)(void*, uint32_t);
using PhysSetBodyXformFn = void (WIN_ABI *)(void*, uint32_t, const double[4], const float[4]);
using PhysGetChainSolverFn = void* (WIN_ABI *)(void*);
using PhysAddCompoundChildFn = void (WIN_ABI *)(void*, const DtChildShapeDesc*);
using JphShapeSettingsCreateFn = void (WIN_ABI *)(DtShapeResult*, const void*);
using JphSubDtorFn = void (WIN_ABI *)(void*);
using JphFreeFn = void (WIN_ABI *)(void*);
using ExeAlignedAllocFn = void* (WIN_ABI *)(size_t, size_t);
using ExeAlignedFreeFn = void (WIN_ABI *)(void*, size_t, size_t);
using ChainGatherFn = DtRawVec<DtPickCandidate>* (WIN_ABI *)(DtRawVec<DtPickCandidate>*, void*);
using ChainEndpointOffsetFn = uint8_t (WIN_ABI *)(void*, const DtPickCandidate*, uint32_t, double[4]);
using ChainValidateTargetFn = uint8_t (WIN_ABI *)(void*, const uint8_t*, DtPickCandidate*, float[4]);

void* g_hmodule = nullptr;
DtHostApi g_host_api{};   // Copied by value in dt_mod_init (host's DtHostApi lives on bootstrap stack!)
char g_mod_dir[512]{};
char g_path_tmp0[1024]{}; // .bss scratch buffers to keep every Win64 stack frame < 1 KB
char g_path_tmp1[1024]{};
char g_toml_buf[8192]{};
char g_audio_ui_label[96]{};
int16_t g_audio_mix_buf[1024]{};

void host_log(uint32_t lvl, const char* msg) {
    if (g_host_api.log) g_host_api.log(lvl, kLogTag, msg);
}

qh::HeliState g_heli{};
qh::HeliBindings g_bindings{};
qh_ui::ControlsUiContext g_ctrl_ui{};
qh_gpu::HeliRenderer g_renderer{};
qh_audio::HeliAudioMixer g_audio{};
qh_hud::ImGuiApi g_ui{};

void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_imgui_render[4]{};
void* g_orig_destroy_device = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_get_kbd_state = nullptr;
void* g_orig_avatar_draw_prep = nullptr;
void* g_orig_avatar_tool_draw_prep = nullptr;
void* g_orig_avatar_pose_prep = nullptr;
void* g_orig_avatar_world_step = nullptr;
void* g_heli_pose_machine_override = nullptr;
MachineGetSeatPoseFn g_orig_machine_get_seat_pose = nullptr;
void** g_heli_orig_machine_vtable = nullptr;
void* g_heli_machine_vtable[64]{};
void* g_orig_walker_step = nullptr;
void* g_orig_walker_local1 = nullptr;
void* g_orig_walker_local2 = nullptr;
void* g_orig_avatar_jolt_active = nullptr;
void* g_orig_controls_panel = nullptr;
void* g_orig_controls_showing_begin = nullptr;
void* g_orig_controls_showing_end = nullptr;
void* g_orig_controls_before_filter = nullptr;
void* g_orig_controls_scroll_end = nullptr;
void* g_orig_controls_auto_showing = nullptr;
void* g_orig_controls_reset_confirm = nullptr;
void* g_orig_chain_gather = nullptr;
void* g_orig_chain_endpoint_offset[4]{};
void* g_orig_chain_validate[10]{};

PhysAddBodyFn g_phys_add_body = nullptr;
PhysDestroyBodyFn g_phys_destroy_body = nullptr;
PhysSetBodyXformFn g_phys_set_body_xform = nullptr;
PhysGetChainSolverFn g_phys_get_chain_solver = nullptr;
PhysAddCompoundChildFn g_phys_add_compound_child = nullptr;
JphShapeSettingsCreateFn g_jph_shape_create = nullptr;
JphSubDtorFn g_jph_shape_sub_dtor = nullptr;
JphSubDtorFn g_jph_bcs_dtor = nullptr;
uint64_t g_jph_static_compound_vtable = 0u;
uint64_t g_jph_compound_base_vtable = 0u;
JphFreeFn const* g_jph_free_slot = nullptr;
ExeAlignedAllocFn g_exe_aligned_alloc = nullptr;
ExeAlignedFreeFn g_exe_aligned_free = nullptr;

void* g_heli_jolt_shape = nullptr;
uint32_t g_heli_jolt_body = 0xFFFFFFFFu;
void* g_heli_jolt_world = nullptr;

// Bidirectional Vehicle Framework v1.1 bridge state (zero impact when vehicle-framework is absent)
const DtVehicleFrameworkApi* g_vf_api = nullptr;
uint32_t g_heli_vf_uid = 0u;
bool g_heli_user_despawned = false;
bool g_in_vf_spawn_cb = false;
bool g_heli_is_remote_proxy = false;
qh::Vec3 g_vf_ext_force_pending{0.0f, 0.0f, 0.0f};
qh::Vec3 g_vf_ext_torque_pending{0.0f, 0.0f, 0.0f};
DtVfColorRgb g_vf_paint[5]{};
bool g_vf_paint_active[5]{};

void clear_vf_paint_overrides() {
    for (uint32_t i = 0; i < 5u; ++i) {
        g_vf_paint[i] = {};
        g_vf_paint_active[i] = false;
    }
}

bool g_in_local_heli_avatar_step = false;
void* g_local_avatar_ptr = nullptr;
void* g_current_local_avatar = nullptr;
uint32_t g_local_avatar_jolt_id = 0xFFFFFFFFu;
float g_live_pad_axes[6]{};
uint32_t g_live_pad_buttons = 0u;
uint32_t g_live_mouse_mask = 0u;

TerrainQueryFn g_query_terrain = nullptr;
TerrainQueryFn g_query_water = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
AvatarSeatSyncFn g_avatar_seat_sync = nullptr;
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
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;

void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_rename_path = nullptr;
void* const* g_slot_sdl_free = nullptr;

constexpr float kHeliBoardRadiusM = 4.2f;
constexpr float kDismountGraceSec = 0.40f;

bool g_in_gameplay = false;
bool g_last_paused = false;
bool g_window_minimized = false;
bool g_player_on_foot = false;
bool g_prev_player_on_foot = false;
float g_on_foot_cooldown = 0.0f;
float g_dist_to_player = 999.0f;
void* g_last_world = nullptr;
uint64_t g_ui_frame_seq = 0u;
uint64_t g_controls_panel_frame = 0u;
bool g_config_loaded = false;
bool g_assets_attempted = false;
bool g_audio_attempted = false;
void* g_audio_stream = nullptr;
void* g_gamepad = nullptr;
uint32_t g_gp_scan_counter = 0;
uint32_t g_prev_gp_buttons = 0;
bool g_logged_first_render = false;
void* g_owned_allocs[16]{};
size_t g_owned_alloc_count = 0u;

bool g_masked_kbd[512]{};
float g_acc_mouse_dx = 0.0f;
float g_acc_mouse_dy = 0.0f;
float g_acc_mouse_wheel = 0.0f;
bool g_mouse_lmb = false;
bool g_mouse_rmb = false;

struct EdgeLatches {
    bool act[qh::ActionCount]{};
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
    g_bindings.reset_all(qh::ControlLayout::DualHand);
    if (build_config_path(g_path_tmp0)) {
        size_t bytes = 0;
        if (auto* raw = static_cast<char*>(sdl_load_file(g_path_tmp0, &bytes))) {
            g_bindings.load_from_toml(raw, bytes);
            sdl_free(raw);
        }
    }
    g_heli.layout = g_bindings.layout;
}

void save_config() {
    if (!build_config_path(g_path_tmp0) || !build_config_path(g_path_tmp1, true)) return;
    size_t len = g_bindings.write_toml(g_toml_buf, sizeof(g_toml_buf));
    if (len > 0 && sdl_save_file(g_path_tmp1, g_toml_buf, len)) {
        sdl_rename_path(g_path_tmp1, g_path_tmp0);
    }
}

void track_owned_alloc(void* ptr) {
    if (ptr && g_owned_alloc_count < 16u) {
        g_owned_allocs[g_owned_alloc_count++] = ptr;
    }
}

void release_owned_allocs() {
    for (size_t i = 0; i < g_owned_alloc_count; ++i) {
        if (g_owned_allocs[i]) {
            VirtualFree(g_owned_allocs[i], 0, kMemRelease);
            g_owned_allocs[i] = nullptr;
        }
    }
    g_owned_alloc_count = 0u;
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
    track_owned_alloc(mem);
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
        track_owned_alloc(mesh_mem);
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

float read_game_master_volume() {
    if (!g_get_settings) return qh_audio::HeliAudioMixer::kDefaultMasterVolume;
    const auto* settings = static_cast<const uint8_t*>(g_get_settings());
    if (!settings) return qh_audio::HeliAudioMixer::kDefaultMasterVolume;
    const float vol = *reinterpret_cast<const float*>(settings + g_build->off_settings_volume);
    if (!(vol == vol)) return qh_audio::HeliAudioMixer::kDefaultMasterVolume;
    return qh::clampf(vol, 0.0f, 1.5f);
}

void pump_audio(float cam_dist, bool muted) {
    const float game_vol = read_game_master_volume();
    const uint32_t pct = (g_bindings.audio_volume_pct > 150u) ? 150u : g_bindings.audio_volume_pct;
    const float user_vol = static_cast<float>(pct) * 0.01f;
    const bool eff_muted = muted || g_bindings.audio_muted || g_window_minimized;
    g_audio.update_params(g_heli, cam_dist, eff_muted, game_vol * user_vol);
    if (!g_audio.has_active_output(g_heli)) return;
    // Lazy-open the 48 kHz SDL AudioStream only when helicopter audio actually starts.
    if (!g_audio_stream) ensure_audio_stream();
    if (!g_audio_stream || !g_sdl_get_audio_queued || !g_sdl_put_audio) return;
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

// Clear world-bound runtime state when returning to the main menu or switching worlds/saves.
void reset_world_session() {
    g_in_gameplay = false;
    g_last_paused = false;
    g_last_world = nullptr;
    g_heli_jolt_body = 0xFFFFFFFFu;
    g_heli_jolt_world = nullptr;
    g_heli_vf_uid = 0u;
    g_heli_user_despawned = false;
    g_heli_is_remote_proxy = false;
    g_vf_ext_force_pending = {0.0f, 0.0f, 0.0f};
    g_vf_ext_torque_pending = {0.0f, 0.0f, 0.0f};
    g_current_local_avatar = nullptr;
    g_local_avatar_ptr = nullptr;
    g_local_avatar_jolt_id = 0xFFFFFFFFu;
    g_in_local_heli_avatar_step = false;
    g_player_on_foot = false;
    g_prev_player_on_foot = false;
    g_on_foot_cooldown = 0.0f;
    g_dist_to_player = 999.0f;
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;
    g_mouse_lmb = false;
    g_mouse_rmb = false;
    g_live_mouse_mask = 0u;
    g_edges = {};
    const qh::ControlLayout saved_layout = g_bindings.layout;
    g_heli = qh::HeliState{};
    g_heli.layout = saved_layout;
    g_audio.stop_all();
}

// Verified ImGuiIO offsets across builds 27140130 & 27184849:
// +0xC8 = WantCaptureMouse, +0xCA = WantCaptureKeyboard.
bool io_want_capture_mouse() {
    if (!g_ui.get_io) return false;
    const auto* io = static_cast<const uint8_t*>(g_ui.get_io());
    return io && io[0xC8u] != 0u;
}

bool io_want_capture_keyboard() {
    if (!g_ui.get_io) return false;
    const auto* io = static_cast<const uint8_t*>(g_ui.get_io());
    return io && io[0xCAu] != 0u;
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
    const auto* dq = *reinterpret_cast<const uint8_t* const*>(w + g_build->off_world_walker_pool);
    const auto* slot_table = *reinterpret_cast<const int32_t* const*>(w + g_build->off_world_slot_table);
    const size_t first_walker = *reinterpret_cast<const size_t*>(w + g_build->off_world_first_walker);
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(w + g_build->off_world_local_slot);
    if (!dq || !slot_table || local_slot < 0) return nullptr;

    // Walkers live in libstdc++ std::deque<Walker> (sizeof(Walker) >= 512 => buf_size = 1 per node).
    const uintptr_t s_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x10u);
    const uintptr_t s_first = *reinterpret_cast<const uintptr_t*>(dq + 0x18u);
    const uintptr_t s_last  = *reinterpret_cast<const uintptr_t*>(dq + 0x20u);
    void* const* const s_node = *reinterpret_cast<void* const* const*>(dq + 0x28u);
    const uintptr_t f_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x30u);
    const uintptr_t f_first = *reinterpret_cast<const uintptr_t*>(dq + 0x38u);
    void* const* const f_node = *reinterpret_cast<void* const* const*>(dq + 0x48u);
    if (!s_node || !f_node || f_node < s_node) return nullptr;

    const size_t stride = g_build->walker_stride;
    const ptrdiff_t node_span = f_node - s_node;
    if (node_span == 0 && s_cur == f_cur) return nullptr;
    const size_t count = (node_span == 0)
        ? static_cast<size_t>((f_cur - s_cur) / stride)
        : (static_cast<size_t>(node_span - 1)
           + static_cast<size_t>((f_cur - f_first) / stride)
           + static_cast<size_t>((s_last - s_cur) / stride));
    if (count == 0u || count > 512u) return nullptr;

    const size_t start_off = static_cast<size_t>((s_cur - s_first) / stride);
    for (size_t i = 0; i < count; ++i) {
        if (slot_table[first_walker + i] == local_slot) {
            const size_t node_off = start_off + i;
            void* walker = (node_off == 0u) ? reinterpret_cast<void*>(s_cur) : s_node[node_off];
            g_current_local_avatar = walker;
            return walker;
        }
    }
    return nullptr;
}

// Mirrors Dirt Town's canonical on-foot check (World::is_local_player_on_foot):
// true only when control_mode == 2 and machines[active_machine] is the local walker.
// Prevents hijacking F while riding the dirtbike or any other stock vehicle near the heli.
bool is_world_player_on_foot(const void* world, const void* avatar) {
    if (!world || !avatar) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    const int32_t mode = *reinterpret_cast<const int32_t*>(w + g_build->off_world_control_mode);
    if (mode != 2) return false;
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + g_build->off_world_active_machine);
    if (active_idx < 0) return false;
    auto* const m_begin = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines);
    auto* const m_end = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines + 8u);
    if (!m_begin || !m_end || m_end <= m_begin) return false;
    const size_t count = static_cast<size_t>(m_end - m_begin);
    if (static_cast<size_t>(active_idx) >= count) return false;
    return m_begin[active_idx] == avatar;
}

bool can_board_heli_now() {
    return g_heli.spawned && !g_heli.occupied && g_player_on_foot
        && g_on_foot_cooldown <= 0.0f && g_dist_to_player < kHeliBoardRadiusM;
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
    return g_bindings.masks_scancode(sc);
}

void sample_gamepad_state() {
    g_live_pad_buttons = 0u;
    for (int i = 0; i < 6; ++i) g_live_pad_axes[i] = 0.0f;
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
    g_live_pad_axes[0] = axis_norm(0);
    g_live_pad_axes[1] = axis_norm(1);
    g_live_pad_axes[2] = axis_norm(2);
    g_live_pad_axes[3] = axis_norm(3);
    g_live_pad_axes[4] = qh::clampf(static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 4)) / 32767.0f, 0.0f, 1.0f);
    g_live_pad_axes[5] = qh::clampf(static_cast<float>(g_sdl_get_gp_axis(g_gamepad, 5)) / 32767.0f, 0.0f, 1.0f);

    uint32_t cur = 0;
    for (int b = 0; b < 15; ++b) {
        if (g_sdl_get_gp_btn(g_gamepad, b)) cur |= (1u << b);
    }
    g_live_pad_buttons = cur;
}

void process_gamepad_capture() {
    if (!g_ctrl_ui.capture.active) return;
    if (g_ctrl_ui.capture.debounce_frames > 0) {
        --g_ctrl_ui.capture.debounce_frames;
        for (int i = 0; i < 6; ++i) g_ctrl_ui.capture.prev_pad_axes[i] = g_live_pad_axes[i];
        g_prev_gp_buttons = g_live_pad_buttons;
        return;
    }
    if (g_ctrl_ui.capture.column != 1) return;

    uint32_t pressed = g_live_pad_buttons & ~g_prev_gp_buttons;
    g_prev_gp_buttons = g_live_pad_buttons;

    qh::BindSlot captured = qh::kNoBind;
    for (int b = 0; b < 15; ++b) {
        if ((pressed & (1u << b)) != 0u) {
            captured = qh::pad_btn(static_cast<uint16_t>(b));
            break;
        }
    }
    if (captured.is_empty()) {
        for (int ax = 4; ax <= 5; ++ax) {
            if (g_live_pad_axes[ax] > 0.55f && g_ctrl_ui.capture.prev_pad_axes[ax] <= 0.35f) {
                captured = qh::pad_trig(static_cast<uint16_t>(ax));
                break;
            }
        }
    }
    if (captured.is_empty()) {
        for (int ax = 0; ax < 4; ++ax) {
            if (g_live_pad_axes[ax] < -0.62f && g_ctrl_ui.capture.prev_pad_axes[ax] >= -0.35f) {
                captured = qh::pad_axis_neg(static_cast<uint16_t>(ax));
                break;
            }
            if (g_live_pad_axes[ax] > 0.62f && g_ctrl_ui.capture.prev_pad_axes[ax] <= 0.35f) {
                captured = qh::pad_axis_pos(static_cast<uint16_t>(ax));
                break;
            }
        }
    }
    for (int i = 0; i < 6; ++i) g_ctrl_ui.capture.prev_pad_axes[i] = g_live_pad_axes[i];

    if (!captured.is_empty() && g_ctrl_ui.capture.action < qh::ActionCount && g_ctrl_ui.capture.slot < 2) {
        g_bindings.set_pad_bind(g_ctrl_ui.capture.action, g_ctrl_ui.capture.slot, captured);
        g_ctrl_ui.capture.active = false;
        save_config();
    }
}

void poll_gamepad_triggers() {
    sample_gamepad_state();
    uint32_t pressed = g_live_pad_buttons & ~g_prev_gp_buttons;
    g_prev_gp_buttons = g_live_pad_buttons;

    if (pressed == 0u) return;
    if (g_bindings.action_matches_pad_btn(qh::ActBoardExit, pressed)
        && (g_heli.occupied || can_board_heli_now())) {
        g_edges.act[qh::ActBoardExit] = true;
    }
    if (g_bindings.action_matches_pad_btn(qh::ActDoors, pressed)
        && (g_heli.occupied || can_board_heli_now())) {
        g_edges.act[qh::ActDoors] = true;
    }
    if (g_bindings.action_matches_pad_btn(qh::ActSummon, pressed)) {
        g_edges.act[qh::ActSummon] = true;
    }
    if (!g_heli.occupied) return;
    for (int a = 0; a < qh::ActionCount; ++a) {
        if (!qh::kActionDefs[a].edge_action) continue;
        if (a == qh::ActBoardExit || a == qh::ActDoors || a == qh::ActSummon) continue;
        if (g_bindings.action_matches_pad_btn(static_cast<qh::ActionId>(a), pressed)) {
            g_edges.act[a] = true;
        }
    }
}

void suppress_local_walker_vis(void* av) {
    if (!av) return;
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

void WIN_ABI hook_avatar_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_draw_prep);
    void* av = (g_heli.occupied && world) ? find_local_avatar(world) : nullptr;
    int32_t* riding_ptr = av ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    int32_t* mode_ptr = (g_heli.occupied && world)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode)
        : nullptr;
    int32_t saved_riding = -1;
    int32_t saved_mode = 2;
    if (riding_ptr) {
        saved_riding = *riding_ptr;
        if (saved_riding < 0) *riding_ptr = 0;
    }
    if (mode_ptr) {
        saved_mode = *mode_ptr;
        if (saved_mode == 2) *mode_ptr = 1;
    }
    if (orig) orig(world);
    if (mode_ptr) *mode_ptr = saved_mode;
    if (riding_ptr) *riding_ptr = saved_riding;
}

void WIN_ABI hook_avatar_tool_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_tool_draw_prep);
    void* av = (g_heli.occupied && world) ? find_local_avatar(world) : nullptr;
    int32_t* riding_ptr = av ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    int32_t* mode_ptr = (g_heli.occupied && world)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode)
        : nullptr;
    int32_t saved_riding = -1;
    int32_t saved_mode = 2;
    if (riding_ptr) {
        saved_riding = *riding_ptr;
        if (saved_riding < 0) *riding_ptr = 0;
    }
    if (mode_ptr) {
        saved_mode = *mode_ptr;
        if (saved_mode == 2) *mode_ptr = 1;
    }
    if (orig) orig(world);
    if (g_heli.occupied && av) {
        suppress_local_walker_vis(av);
    }
    if (mode_ptr) *mode_ptr = saved_mode;
    if (riding_ptr) *riding_ptr = saved_riding;
}

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, DtSeatPoseOut* out) {
    if (g_heli.occupied && machine && machine == g_heli_pose_machine_override && out) {
        auto* raw = reinterpret_cast<uint8_t*>(out);
        for (size_t i = 0; i < 0x3F8u; ++i) raw[i] = 0u;

        out->r0[0] = g_heli.basis.c0.x; out->r0[1] = g_heli.basis.c0.y; out->r0[2] = g_heli.basis.c0.z; out->r0[3] = 0.0f;
        out->r1[0] = g_heli.basis.c1.x; out->r1[1] = g_heli.basis.c1.y; out->r1[2] = g_heli.basis.c1.z; out->r1[3] = 0.0f;
        out->fwd[0] = -g_heli.basis.c2.x; out->fwd[1] = -g_heli.basis.c2.y; out->fwd[2] = -g_heli.basis.c2.z; out->fwd[3] = 0.0f;
        out->r3[3] = 1.0f;

        const qh::Vec3d seat_p = g_heli.local_to_world({-0.44f, 1.04f, -0.52f});
        out->seat_pos[0] = seat_p.x;
        out->seat_pos[1] = seat_p.y;
        out->seat_pos[2] = seat_p.z;
        out->seat_pos[3] = 1.0;

        qh::Vec3 lh{}, rh{}, lf{}, rf{};
        g_heli.compute_control_grips(lh, rh, lf, rf);

        auto fill_ik = [&](DtIkTarget& ik, const qh::Vec3& local_pt) {
            const qh::Vec3d wp = g_heli.local_to_world(local_pt);
            ik.pos[0] = wp.x;
            ik.pos[1] = wp.y;
            ik.pos[2] = wp.z;
            ik.pos[3] = 1.0;
            ik.valid = 1u;
            ik.extra_q[3] = 1.0f;
        };
        fill_ik(out->left_hand, lh);
        fill_ik(out->right_hand, rh);
        fill_ik(out->left_foot, lf);
        fill_ik(out->right_foot, rf);
        out->seat_clip = "seat_loader";
        return 1u;
    }
    return g_orig_machine_get_seat_pose ? g_orig_machine_get_seat_pose(machine, out) : 0u;
}

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    void* av = (g_heli.occupied && world) ? find_local_avatar(world) : nullptr;
    void* m0 = nullptr;
    if (av) {
        const auto* wbytes = static_cast<const uint8_t*>(world);
        const uintptr_t mbeg = *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machines);
        const uintptr_t mend = *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machines + 8u);
        if (mbeg != 0u && mend > mbeg) {
            m0 = *reinterpret_cast<void* const*>(mbeg);
        }
    }
    if (!av || !m0) {
        if (orig) orig(world);
        return;
    }

    int32_t* riding_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding);
    int32_t* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t saved_riding = *riding_ptr;
    const int32_t saved_mode = *mode_ptr;
    if (saved_riding < 0) *riding_ptr = 0;
    if (saved_mode == 2) *mode_ptr = 1;

    void** orig_vt = *reinterpret_cast<void***>(m0);
    constexpr size_t kGetSeatPoseSlot = 0x118u / sizeof(void*);
    if (orig_vt && orig_vt != g_heli_machine_vtable) {
        if (g_heli_orig_machine_vtable != orig_vt) {
            for (size_t i = 0; i < 64u; ++i) g_heli_machine_vtable[i] = orig_vt[i];
            g_orig_machine_get_seat_pose = reinterpret_cast<MachineGetSeatPoseFn>(orig_vt[kGetSeatPoseSlot]);
            g_heli_machine_vtable[kGetSeatPoseSlot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
            g_heli_orig_machine_vtable = orig_vt;
        }
        *reinterpret_cast<void***>(m0) = g_heli_machine_vtable;
        g_heli_pose_machine_override = m0;
    }

    if (orig) orig(world);

    g_heli_pose_machine_override = nullptr;
    if (orig_vt) *reinterpret_cast<void***>(m0) = orig_vt;
    *mode_ptr = saved_mode;
    *riding_ptr = saved_riding;
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    void* av = (g_heli.occupied && world) ? find_local_avatar(world) : nullptr;
    g_local_avatar_ptr = av;
    g_local_avatar_jolt_id = av
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    g_in_local_heli_avatar_step = (av != nullptr && g_heli.occupied);
    if (orig) orig(world);
    g_in_local_heli_avatar_step = false;
    g_local_avatar_ptr = nullptr;
    g_local_avatar_jolt_id = 0xFFFFFFFFu;
}

void WIN_ABI hook_walker_step(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_heli.occupied && avatar && (avatar == g_current_local_avatar || (g_in_local_heli_avatar_step && avatar == g_local_avatar_ptr))) {
        return;
    }
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_step);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_walker_local1(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_heli.occupied && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local1);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_walker_local2(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_heli.occupied && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local2);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_avatar_jolt_active(void* physics, uint32_t body_id, uint8_t active) {
    if (g_in_local_heli_avatar_step && body_id == g_local_avatar_jolt_id && body_id != 0xFFFFFFFFu) {
        active = 0u;
    }
    auto orig = reinterpret_cast<JoltSetActiveFn>(g_orig_avatar_jolt_active);
    if (orig) orig(physics, body_id, active);
}

void set_cand_sso_name(DtPickCandidate& c, const char* s) {
    size_t len = 0;
    while (s[len] && len < 15) {
        c.name_buf[len] = s[len];
        ++len;
    }
    c.name_buf[len] = '\0';
    c.name_ptr = c.name_buf;
    c.name_len = len;
}

void copy_pick_candidate(DtPickCandidate& dst, const DtPickCandidate& src) {
    dst.jolt_body_id = src.jolt_body_id;
    for (int i = 0; i < 4; ++i) dst.world_pos[i] = src.world_pos[i];
    dst.obj_idx = src.obj_idx;
    dst.kind = src.kind;
    dst.rec_or_prop_idx = src.rec_or_prop_idx;
    dst.extra = src.extra;
    dst.name_len = src.name_len;
    if (src.name_ptr == src.name_buf) {
        size_t copy_n = src.name_len < 15 ? src.name_len + 1 : 16;
        for (size_t i = 0; i < copy_n; ++i) dst.name_buf[i] = src.name_buf[i];
        dst.name_ptr = dst.name_buf;
    } else {
        dst.name_ptr = src.name_ptr;
        for (int i = 0; i < 16; ++i) dst.name_buf[i] = src.name_buf[i];
    }
}

bool vec_push_back_cand(DtRawVec<DtPickCandidate>* vec, const DtPickCandidate& cand) {
    if (!vec) return false;
    if (vec->end < vec->cap) {
        copy_pick_candidate(*vec->end, cand);
        ++vec->end;
        return true;
    }
    if (!g_exe_aligned_alloc || !g_exe_aligned_free) return false;
    size_t old_count = static_cast<size_t>(vec->end - vec->begin);
    size_t old_cap = static_cast<size_t>(vec->cap - vec->begin);
    size_t new_cap = old_count > 0 ? old_count * 2u : 8u;
    auto* new_buf = static_cast<DtPickCandidate*>(g_exe_aligned_alloc(new_cap * sizeof(DtPickCandidate), 32u));
    if (!new_buf) return false;
    for (size_t i = 0; i < old_count; ++i) {
        copy_pick_candidate(new_buf[i], vec->begin[i]);
    }
    copy_pick_candidate(new_buf[old_count], cand);
    if (vec->begin) {
        g_exe_aligned_free(vec->begin, old_cap * sizeof(DtPickCandidate), 32u);
    }
    vec->begin = new_buf;
    vec->end = new_buf + old_count + 1u;
    vec->cap = new_buf + new_cap;
    return true;
}

void* ensure_heli_jolt_shape() {
    if (g_heli_jolt_shape) return g_heli_jolt_shape;
    if (!g_phys_add_compound_child || !g_jph_shape_create || !g_jph_static_compound_vtable) return nullptr;

    struct alignas(16) CompoundSettingsBuf {
        uint8_t data[0x60];
    } css{};
    *reinterpret_cast<uint64_t*>(css.data + 0x00) = g_jph_static_compound_vtable;

    constexpr float kSqHalf = 0.70710678f;
    DtChildShapeDesc parts[6]{};
    // 0: Left skid tube along Z (capsule input is X-axis; rot_y(90 deg) -> Z-axis)
    parts[0].pos[0] = -1.120f; parts[0].pos[1] = 0.064f; parts[0].pos[2] = -0.050f;
    parts[0].quat[1] = kSqHalf; parts[0].quat[3] = kSqHalf;
    parts[0].extents[0] = 1.480f; parts[0].extents[1] = 0.048f; parts[0].is_capsule = 1u;
    // 1: Right skid tube along Z
    parts[1].pos[0] =  1.120f; parts[1].pos[1] = 0.064f; parts[1].pos[2] = -0.050f;
    parts[1].quat[1] = kSqHalf; parts[1].quat[3] = kSqHalf;
    parts[1].extents[0] = 1.480f; parts[1].extents[1] = 0.048f; parts[1].is_capsule = 1u;
    // 2: Front cross-tube along X
    parts[2].pos[0] = 0.0f; parts[2].pos[1] = 0.490f; parts[2].pos[2] = -0.960f;
    parts[2].quat[3] = 1.0f;
    parts[2].extents[0] = 0.880f; parts[2].extents[1] = 0.042f; parts[2].is_capsule = 1u;
    // 3: Rear cross-tube along X
    parts[3].pos[0] = 0.0f; parts[3].pos[1] = 0.490f; parts[3].pos[2] = 0.780f;
    parts[3].quat[3] = 1.0f;
    parts[3].extents[0] = 0.880f; parts[3].extents[1] = 0.042f; parts[3].is_capsule = 1u;
    // 4: Belly cargo hook mount block aligned under CG
    parts[4].pos[0] = 0.0f; parts[4].pos[1] = 0.340f; parts[4].pos[2] = 0.000f;
    parts[4].quat[3] = 1.0f;
    parts[4].extents[0] = 0.100f; parts[4].extents[1] = 0.080f; parts[4].extents[2] = 0.100f;
    // 5: Lower fuselage cabin hull box
    parts[5].pos[0] = 0.0f; parts[5].pos[1] = 1.150f; parts[5].pos[2] = -0.100f;
    parts[5].quat[3] = 1.0f;
    parts[5].extents[0] = 0.740f; parts[5].extents[1] = 0.560f; parts[5].extents[2] = 1.500f;

    for (const auto& d : parts) {
        g_phys_add_compound_child(css.data, &d);
    }

    DtShapeResult res{};
    g_jph_shape_create(&res, css.data);
    if (res.state != 2u && res.shape) {
        g_heli_jolt_shape = res.shape; // Keep permanent refcount = 1 for plugin lifetime
    }

    // Release SubShapeSettings temporary Shape/ShapeSettings refs & free mSubShapes
    const uint64_t sub_cnt = *reinterpret_cast<const uint64_t*>(css.data + 0x40);
    auto* sub_arr = *reinterpret_cast<uint8_t* const*>(css.data + 0x50);
    if (sub_arr) {
        for (uint64_t i = 0; i < sub_cnt; ++i) {
            uint8_t* ss = sub_arr + i * 0x40u;
            void* s_settings = *reinterpret_cast<void**>(ss + 0x00);
            void* s_shape = *reinterpret_cast<void**>(ss + 0x08);
            if (s_shape) {
                auto* rc = reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(s_shape) + 8);
                if (__atomic_sub_fetch(rc, 1, __ATOMIC_ACQ_REL) == 0) {
                    auto** vtbl = *reinterpret_cast<void***>(s_shape);
                    reinterpret_cast<void(WIN_ABI*)(void*)>(vtbl[1])(s_shape);
                }
            }
            if (s_settings) {
                auto* rc = reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(s_settings) + 8);
                if (__atomic_sub_fetch(rc, 1, __ATOMIC_ACQ_REL) == 0) {
                    auto** vtbl = *reinterpret_cast<void***>(s_settings);
                    reinterpret_cast<void(WIN_ABI*)(void*)>(vtbl[3])(s_settings);
                }
            }
        }
        if (g_jph_free_slot && *g_jph_free_slot) {
            (*g_jph_free_slot)(sub_arr);
        }
    }
    if (g_jph_compound_base_vtable && g_jph_shape_sub_dtor) {
        *reinterpret_cast<uint64_t*>(css.data + 0x00) = g_jph_compound_base_vtable;
        g_jph_shape_sub_dtor(css.data + 0x18);
    }
    return g_heli_jolt_shape;
}

inline void* world_physics(void* world) {
    return world ? (static_cast<uint8_t*>(world) + g_build->off_world_physics) : nullptr;
}

void sync_heli_jolt_body(void* world) {
    void* physics = world_physics(world);
    if (!physics || !g_heli.spawned) {
        if (physics && g_heli_jolt_body != 0xFFFFFFFFu && g_heli_jolt_world == world && g_phys_destroy_body) {
            g_phys_destroy_body(physics, g_heli_jolt_body);
        }
        g_heli_jolt_body = 0xFFFFFFFFu;
        g_heli_jolt_world = nullptr;
        return;
    }

    double pos_d[4] = {g_heli.pos.x, g_heli.pos.y, g_heli.pos.z, 0.0};
    float quat_f[4]{};
    qh::mat3_to_quat(g_heli.basis, quat_f);

    if (g_heli_jolt_body == 0xFFFFFFFFu || g_heli_jolt_world != world) {
        g_heli_jolt_body = 0xFFFFFFFFu;
        g_heli_jolt_world = nullptr;
        void* shape = ensure_heli_jolt_shape();
        if (!shape || !g_phys_add_body) return;

        struct alignas(16) BcsBuf {
            uint8_t data[0x110];
        } bcs{};
        for (int i = 0; i < 4; ++i) {
            reinterpret_cast<double*>(bcs.data + 0x00)[i] = pos_d[i];
            reinterpret_cast<float*>(bcs.data + 0x20)[i] = quat_f[i];
        }
        *reinterpret_cast<uint16_t*>(bcs.data + 0x58) = 2u; // ObjectLayer 2 (collidable & chain-raycastable)
        *reinterpret_cast<uint32_t*>(bcs.data + 0x68) = 0xFFFFFFFFu;
        *reinterpret_cast<uint32_t*>(bcs.data + 0x6C) = 0xFFFFFFFFu;
        *reinterpret_cast<uint64_t*>(bcs.data + 0x70) = 0x0000010000003F01ull; // mMotionType = 1 (Kinematic)
        reinterpret_cast<float*>(bcs.data + 0x7C)[0] = 0.6f;
        reinterpret_cast<float*>(bcs.data + 0x7C)[1] = 0.05f;
        reinterpret_cast<float*>(bcs.data + 0x7C)[2] = 0.05f;
        reinterpret_cast<float*>(bcs.data + 0x7C)[3] = 0.05f;
        reinterpret_cast<float*>(bcs.data + 0x8C)[0] = 500.0f;
        reinterpret_cast<float*>(bcs.data + 0x8C)[1] = 47.12389f;
        *reinterpret_cast<float*>(bcs.data + 0x94) = 0.0f;
        *reinterpret_cast<uint64_t*>(bcs.data + 0x98) = 0x0000000800000028ull;
        bcs.data[0xA0] = 1u;
        *reinterpret_cast<float*>(bcs.data + 0xA4) = 0.0f;
        *reinterpret_cast<float*>(bcs.data + 0xB0) = 1350.0f;
        *reinterpret_cast<void**>(bcs.data + 0x108) = shape;
        __atomic_add_fetch(reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(shape) + 8), 1, __ATOMIC_RELAXED);

        g_heli_jolt_body = g_phys_add_body(physics, bcs.data, 0u /* Activate */);
        g_heli_jolt_world = (g_heli_jolt_body != 0xFFFFFFFFu) ? world : nullptr;
        if (g_jph_bcs_dtor) g_jph_bcs_dtor(bcs.data);
    } else if (g_phys_set_body_xform) {
        g_phys_set_body_xform(physics, g_heli_jolt_body, pos_d, quat_f);
    }
}

void apply_sling_load_physics(void* world, float /*dt*/) {
    g_heli.ext_force = g_vf_ext_force_pending;
    g_heli.ext_torque_world = g_vf_ext_torque_pending;
    g_vf_ext_force_pending = {0.0f, 0.0f, 0.0f};
    g_vf_ext_torque_pending = {0.0f, 0.0f, 0.0f};
    g_heli.sling_pull_local = {0.0f, 0.0f, 0.0f};
    g_heli.sling_tension_n = 0.0f;
    if (!world || !g_heli.spawned || g_heli_jolt_body == 0xFFFFFFFFu || !g_phys_get_chain_solver) return;

    void* physics = world_physics(world);
    if (!physics) return;
    const auto* solver = static_cast<const uint8_t*>(g_phys_get_chain_solver(physics));
    if (!solver) return;

    const auto* chains = reinterpret_cast<const DtRawVec<const uint8_t>*>(
        static_cast<const uint8_t*>(world) + g_build->off_world_chains);
    if (!chains->begin || chains->end <= chains->begin) return;

    const uint8_t* entries_begin = *reinterpret_cast<const uint8_t* const*>(solver + 0xA0);
    const uint8_t* entries_end = *reinterpret_cast<const uint8_t* const*>(solver + 0xA8);
    if (!entries_begin || entries_end <= entries_begin) return;

    const size_t entry_stride = g_build->chain_solver_entry_stride;
    const size_t num_entries = static_cast<size_t>(entries_end - entries_begin) / entry_stride;
    const qh::Vec3 cg_world = g_heli.basis.mul(qh::Vec3{0.0f, 1.45f, 0.0f});

    for (const uint8_t* ln = chains->begin; ln + 0x3A0u <= chains->end; ln += 0x3A0u) {
        int32_t solver_id = *reinterpret_cast<const int32_t*>(ln + 0xCC);
        if (solver_id < 0 || static_cast<size_t>(solver_id) >= num_entries) continue;

        const uint8_t* se = entries_begin + static_cast<size_t>(solver_id) * entry_stride;
        float rest_len = *reinterpret_cast<const float*>(se + 0x04);
        const auto* seg_begin = *reinterpret_cast<const double* const*>(se + 0x178);
        const auto* seg_end = *reinterpret_cast<const double* const*>(se + 0x180);
        double cur_len = 0.0;
        if (seg_begin && seg_end > seg_begin) {
            for (const double* p = seg_begin; p < seg_end; ++p) cur_len += *p;
        }
        float stretch = static_cast<float>(cur_len - static_cast<double>(rest_len));
        if (stretch <= 0.002f) continue;

        const auto* nodes = reinterpret_cast<const DtRawVec<const uint8_t>*>(se + 0x100);
        if (!nodes->begin || nodes->end <= nodes->begin + 0x40u) continue;
        size_t node_count = static_cast<size_t>(nodes->end - nodes->begin) / 0x40u;
        if (node_count < 2u) continue;

        for (int e = 0; e < 2; ++e) {
            const uint8_t* end = ln + static_cast<size_t>(e) * 0x60u;
            if (end[0x00] != 2u || end[0x08] != 3u) continue;
            if (*reinterpret_cast<const uint32_t*>(end + 0x30) != g_heli_jolt_body) continue;

            const float* lp_f = reinterpret_cast<const float*>(end + 0x20);
            qh::Vec3 local_pt{lp_f[0], lp_f[1], lp_f[2]};
            qh::Vec3 r_world = g_heli.basis.mul(local_pt);
            qh::Vec3d anchor_w{g_heli.pos.x + r_world.x, g_heli.pos.y + r_world.y, g_heli.pos.z + r_world.z};

            size_t adj_idx = (e == 0) ? 1u : (node_count - 2u);
            const double* adj_p = reinterpret_cast<const double*>(nodes->begin + adj_idx * 0x40u);
            qh::Vec3 seg{
                static_cast<float>(adj_p[0] - anchor_w.x),
                static_cast<float>(adj_p[1] - anchor_w.y),
                static_cast<float>(adj_p[2] - anchor_w.z),
            };
            float seg_len = qh::length(seg);
            if (seg_len < 1e-4f) continue;
            qh::Vec3 dir = seg * (1.0f / seg_len);

            qh::Vec3 pt_vel = g_heli.vel + qh::cross(g_heli.ang_vel, r_world);
            float rel_speed = qh::dot(pt_vel, dir);
            float tension = qh::clampf(stretch * 36000.0f - rel_speed * 850.0f, 0.0f, 18500.0f);
            qh::Vec3 f = dir * tension;
            g_heli.ext_force += f;
            g_heli.ext_torque_world += qh::cross(r_world - cg_world, f);

            if (qh::absf(local_pt.x) < 0.25f && qh::absf(local_pt.z) < 0.25f && tension > g_heli.sling_tension_n) {
                g_heli.sling_tension_n = tension;
                g_heli.sling_pull_local = g_heli.basis.mul_transpose(dir);
            }
        }
    }
}

DtRawVec<DtPickCandidate>* WIN_ABI hook_chain_gather_candidates(DtRawVec<DtPickCandidate>* out_vec, void* world) {
    auto orig = reinterpret_cast<ChainGatherFn>(g_orig_chain_gather);
    DtRawVec<DtPickCandidate>* res = orig ? orig(out_vec, world) : out_vec;
    if (!res || !g_heli.spawned || g_heli_jolt_body == 0xFFFFFFFFu) return res;

    for (int i = 0; i < 5; ++i) {
        qh::Vec3d wp = g_heli.local_to_world(kHeliAttach[i].local_pos);
        DtPickCandidate cand{};
        cand.jolt_body_id = g_heli_jolt_body;
        cand.world_pos[0] = wp.x;
        cand.world_pos[1] = wp.y;
        cand.world_pos[2] = wp.z;
        cand.obj_idx = kHeliObjMarker;
        cand.kind = 1u; // Kept as 1 until ActionTarget -> ValidateTarget elevates to RigidBody (kind 3)
        cand.rec_or_prop_idx = i;
        set_cand_sso_name(cand, kHeliAttach[i].label);
        vec_push_back_cand(res, cand);
    }
    return res;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_endpoint_offset(void* world, const DtPickCandidate* cand, uint32_t mode, double out_pos[4]) {
    if (g_heli.spawned && cand && cand->obj_idx == kHeliObjMarker && out_pos) {
        int idx = cand->rec_or_prop_idx;
        if (idx < 0 || idx > 4) idx = 0;
        static constexpr float kModeOffsets[4] = {0.045f, 0.075f, 0.110f, 0.150f};
        float off = (mode >= 1u && mode <= 4u) ? kModeOffsets[mode - 1u] : 0.060f;
        qh::Vec3d wp = g_heli.local_to_world(kHeliAttach[idx].local_pos + kHeliAttach[idx].local_nrm * off);
        out_pos[0] = wp.x;
        out_pos[1] = wp.y;
        out_pos[2] = wp.z;
        out_pos[3] = 0.0;
        return 1u;
    }
    auto orig = reinterpret_cast<ChainEndpointOffsetFn>(g_orig_chain_endpoint_offset[Site]);
    return orig ? orig(world, cand, mode, out_pos) : 0u;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_validate_target(void* world, const uint8_t* tgt, DtPickCandidate* out_cand, float out_local[4]) {
    if (g_heli.spawned && g_heli_jolt_body != 0xFFFFFFFFu && tgt && tgt[0] == 1u) {
        int32_t obj_idx = *reinterpret_cast<const int32_t*>(tgt + 0x04);
        if (obj_idx == kHeliObjMarker) {
            int32_t sub_idx = *reinterpret_cast<const int32_t*>(tgt + 0x08);
            if (sub_idx < 0 || sub_idx > 4) sub_idx = 0;
            qh::Vec3d wp = g_heli.local_to_world(kHeliAttach[sub_idx].local_pos);
            if (out_cand) {
                out_cand->jolt_body_id = g_heli_jolt_body;
                out_cand->world_pos[0] = wp.x;
                out_cand->world_pos[1] = wp.y;
                out_cand->world_pos[2] = wp.z;
                out_cand->world_pos[3] = 0.0;
                out_cand->obj_idx = kHeliObjMarker;
                out_cand->kind = 3u; // RigidBody so ChainLine & ChainSolver bind straight to g_heli_jolt_body
                out_cand->rec_or_prop_idx = sub_idx;
                set_cand_sso_name(*out_cand, kHeliAttach[sub_idx].label);
                out_cand->extra = 0.0f;
            }
            if (out_local) {
                out_local[0] = kHeliAttach[sub_idx].local_pos.x;
                out_local[1] = kHeliAttach[sub_idx].local_pos.y;
                out_local[2] = kHeliAttach[sub_idx].local_pos.z;
                out_local[3] = 0.0f;
            }
            return 1u;
        }
    }
    auto orig = reinterpret_cast<ChainValidateTargetFn>(g_orig_chain_validate[Site]);
    return orig ? orig(world, tgt, out_cand, out_local) : 0u;
}

uint64_t WIN_ABI hook_controls_panel(void* state, uint64_t a2, uint64_t a3, uint64_t a4,
                                     uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9) {
    load_config_once();
    g_controls_panel_frame = g_ui_frame_seq;
    g_ctrl_ui.active_state = state;
    g_ctrl_ui.in_showing_combo = false;
    g_ctrl_ui.state_masked_14 = false;

    auto* showing_ptr = state ? static_cast<int32_t*>(state) : nullptr;
    if (showing_ptr && g_ctrl_ui.heli_filter_only && *showing_ptr != -1) {
        g_ctrl_ui.heli_filter_only = false;
    }

    auto orig = reinterpret_cast<ControlsPanelFn>(g_orig_controls_panel);
    uint64_t rc = orig ? orig(state, a2, a3, a4, a5, a6, a7, a8, a9) : 0ull;

    if (showing_ptr && g_ctrl_ui.state_masked_14) {
        *showing_ptr = -1;
        g_ctrl_ui.state_masked_14 = false;
    }
    g_ctrl_ui.active_state = nullptr;
    return rc;
}

bool WIN_ABI hook_controls_showing_begin(const char* label, const char* preview, int flags) {
    auto orig = reinterpret_cast<BeginComboFn>(g_orig_controls_showing_begin);
    if (!orig) return false;

    if (label && str_eq(label, "##view")) {
        auto* showing_ptr = g_ctrl_ui.active_state ? static_cast<int32_t*>(g_ctrl_ui.active_state) : nullptr;
        if (g_ctrl_ui.heli_filter_only) preview = "helicopter";
        bool open = orig(label, preview, flags);
        if (open) {
            g_ctrl_ui.in_showing_combo = true;
            if (showing_ptr && g_ctrl_ui.heli_filter_only && *showing_ptr == -1) {
                *showing_ptr = -2;
            }
        }
        return open;
    }
    return orig(label, preview, flags);
}

void WIN_ABI hook_controls_showing_end() {
    auto orig = reinterpret_cast<EndComboFn>(g_orig_controls_showing_end);
    if (g_ctrl_ui.in_showing_combo && g_ui.selectable) {
        auto* showing_ptr = g_ctrl_ui.active_state ? static_cast<int32_t*>(g_ctrl_ui.active_state) : nullptr;
        bool picked_heli = g_ui.selectable("helicopter", g_ctrl_ui.heli_filter_only, 0, {});
        if (picked_heli) {
            g_ctrl_ui.heli_filter_only = true;
            if (showing_ptr) *showing_ptr = -1;
            for (int s = 0; s < qh::SecCount; ++s) g_ctrl_ui.sec_open[s] = true;
        } else if (showing_ptr) {
            if (*showing_ptr >= -1) {
                g_ctrl_ui.heli_filter_only = false;
            } else if (*showing_ptr == -2) {
                *showing_ptr = -1;
            }
        }
        g_ctrl_ui.in_showing_combo = false;
    }
    if (orig) orig();
}

void WIN_ABI hook_controls_before_filter(const qh_hud::Vec2& pos) {
    auto orig = reinterpret_cast<SetCursorFn>(g_orig_controls_before_filter);
    if (orig) orig(pos);

    if (g_ctrl_ui.active_state) {
        auto* showing_ptr = static_cast<int32_t*>(g_ctrl_ui.active_state);
        if (g_ctrl_ui.heli_filter_only && *showing_ptr == -1) {
            *showing_ptr = 14;
            g_ctrl_ui.state_masked_14 = true;
        }
    }
}

// Runs only when the user actually confirms "Reset all controls" (never while the modal is open or on Cancel).
void WIN_ABI hook_controls_reset_confirm(void* bindings_mgr) {
    auto orig = reinterpret_cast<ControlsResetConfirmFn>(g_orig_controls_reset_confirm);
    if (orig) orig(bindings_mgr);
    g_bindings.reset_all(qh::ControlLayout::DualHand);
    g_heli.layout = g_bindings.layout;
    g_ctrl_ui.capture.active = false;
    save_config();
}

void WIN_ABI hook_controls_scroll_end(void* text_str) {
    auto* showing_ptr = g_ctrl_ui.active_state ? static_cast<int32_t*>(g_ctrl_ui.active_state) : nullptr;
    if (showing_ptr && g_ctrl_ui.state_masked_14) {
        *showing_ptr = -1;
        g_ctrl_ui.state_masked_14 = false;
    }
    int32_t showing = showing_ptr ? *showing_ptr : -1;
    if (g_ctrl_ui.heli_filter_only || showing == -1) {
        if (qh_ui::draw_helicopter_controls_sections(g_ui, g_ctrl_ui, g_bindings, g_heli.layout)) {
            save_config();
        }
    }
    auto orig = reinterpret_cast<ControlsScrollEndFn>(g_orig_controls_scroll_end);
    if (orig) orig(text_str);
}

int32_t WIN_ABI hook_controls_auto_showing(void* world) {
    auto orig = reinterpret_cast<ControlsAutoShowingFn>(g_orig_controls_auto_showing);
    int32_t res = orig ? orig(world) : 0;
    if (g_heli.occupied) {
        g_ctrl_ui.heli_filter_only = true;
        for (int s = 0; s < qh::SecCount; ++s) g_ctrl_ui.sec_open[s] = true;
        return -1;
    }
    g_ctrl_ui.heli_filter_only = false;
    return res;
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig) return false;

    for (int guard = 0; guard < 1024; ++guard) {
        if (!orig(ev)) return false;
        if (!ev) return true;

        const auto* bytes = static_cast<const uint8_t*>(ev);
        const uint32_t type = *reinterpret_cast<const uint32_t*>(bytes);

        // Track window minimize/restore so minimizing on Windows silences background rotor audio.
        if (type == 0x206u /*SDL_EVENT_WINDOW_MINIMIZED*/) {
            g_window_minimized = true;
            return true;
        }
        if (type == 0x209u /*SDL_EVENT_WINDOW_RESTORED*/ ||
            type == 0x208u /*SDL_EVENT_WINDOW_MAXIMIZED*/ ||
            type == 0x202u /*SDL_EVENT_WINDOW_SHOWN*/ ||
            type == 0x20Eu /*SDL_EVENT_WINDOW_FOCUS_GAINED*/) {
            g_window_minimized = false;
            return true;
        }

        // Handle gamepad hotplug/disconnect cleanly so g_gamepad never becomes a stale handle.
        if (type == 1620u /*SDL_EVENT_GAMEPAD_REMOVED*/) {
            g_gamepad = nullptr;
            g_prev_gp_buttons = 0u;
            g_live_pad_buttons = 0u;
            return true;
        }
        if (type == 1619u /*SDL_EVENT_GAMEPAD_ADDED*/) {
            g_gp_scan_counter = 0u;
            return true;
        }

        if (g_ctrl_ui.capture.active) {
            if (type == 768u /*KEY_DOWN*/ && bytes[37] == 0) {
                const uint32_t sc = *reinterpret_cast<const uint32_t*>(bytes + 24);
                if (sc == 41u /*Escape*/) {
                    g_ctrl_ui.capture.active = false;
                    continue;
                }
                if (g_ctrl_ui.capture.column == 0 && sc < 512u && g_ctrl_ui.capture.action < qh::ActionCount && g_ctrl_ui.capture.slot < 2) {
                    g_bindings.set_kb_bind(g_ctrl_ui.capture.action, g_ctrl_ui.capture.slot, qh::key_bind(static_cast<uint16_t>(sc)));
                    g_ctrl_ui.capture.active = false;
                    save_config();
                    continue;
                }
            } else if (type == 1025u /*MOUSE_DOWN*/ && g_ctrl_ui.capture.column == 0 && g_ctrl_ui.capture.debounce_frames == 0) {
                uint8_t btn = bytes[24];
                // Keep LMB reserved for clicking UI controls/clear/cancel; capture MMB, RMB, Mouse4, Mouse5.
                if (btn >= 2u && btn <= 5u && g_ctrl_ui.capture.action < qh::ActionCount && g_ctrl_ui.capture.slot < 2) {
                    g_bindings.set_kb_bind(g_ctrl_ui.capture.action, g_ctrl_ui.capture.slot, qh::mouse_bind(btn));
                    g_ctrl_ui.capture.active = false;
                    save_config();
                    continue;
                }
            }
        }

        if (!g_in_gameplay) return true;

        bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
        if (menu_open) return true;

        if (type == 768u /*KEY_DOWN*/ || type == 769u /*KEY_UP*/) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(bytes + 24);
            const bool repeat = bytes[37] != 0;
            const bool down = (type == 768u);

            // Never swallow KEY_UP (prevents stuck keys in Dirt Town / ImGui) and yield when ImGui wants keyboard.
            if (!down) return true;
            if (io_want_capture_keyboard()) return true;

            if (!repeat) {
                if (g_bindings.action_matches_key(qh::ActBoardExit, sc)
                    && (g_heli.occupied || can_board_heli_now())) {
                    g_edges.act[qh::ActBoardExit] = true;
                    continue;
                }
                if (g_bindings.action_matches_key(qh::ActSummon, sc)) {
                    g_edges.act[qh::ActSummon] = true;
                    continue;
                }
                if (g_bindings.action_matches_key(qh::ActDoors, sc)
                    && (g_heli.occupied || can_board_heli_now())) {
                    g_edges.act[qh::ActDoors] = true;
                    continue;
                }
                if (g_heli.occupied) {
                    for (int a = 0; a < qh::ActionCount; ++a) {
                        if (!qh::kActionDefs[a].edge_action) continue;
                        if (a == qh::ActBoardExit || a == qh::ActDoors || a == qh::ActSummon) continue;
                        if (g_bindings.action_matches_key(static_cast<qh::ActionId>(a), sc)) {
                            g_edges.act[a] = true;
                        }
                    }
                }
            }
            if (g_heli.occupied && sc != 41u /*ESCAPE*/ && is_flight_scancode(sc)) {
                continue;
            }
            return true;
        }

        if (type == 1025u /*MOUSE_DOWN*/ || type == 1026u /*MOUSE_UP*/) {
            uint8_t btn = bytes[24];
            bool dn = (type == 1025u);
            if (btn >= 1u && btn <= 8u) {
                if (dn) g_live_mouse_mask |= (1u << (btn - 1u));
                else    g_live_mouse_mask &= ~(1u << (btn - 1u));
            }
            if (btn == 1u) g_mouse_lmb = dn;
            if (btn == 3u) g_mouse_rmb = dn;

            // Never swallow MOUSE_UP, and yield mouse clicks whenever ImGui (e.g. F6 Mod Control) wants mouse.
            if (!dn || io_want_capture_mouse()) return true;

            if (g_bindings.action_matches_mouse(qh::ActBoardExit, btn)
                && (g_heli.occupied || can_board_heli_now())) {
                g_edges.act[qh::ActBoardExit] = true;
                continue;
            }
            if (g_bindings.action_matches_mouse(qh::ActSummon, btn)) {
                g_edges.act[qh::ActSummon] = true;
                continue;
            }
            if (g_bindings.action_matches_mouse(qh::ActDoors, btn)
                && (g_heli.occupied || can_board_heli_now())) {
                g_edges.act[qh::ActDoors] = true;
                continue;
            }
            if (g_heli.occupied) {
                for (int a = 0; a < qh::ActionCount; ++a) {
                    if (!qh::kActionDefs[a].edge_action) continue;
                    if (a == qh::ActBoardExit || a == qh::ActDoors || a == qh::ActSummon) continue;
                    if (g_bindings.action_matches_mouse(static_cast<qh::ActionId>(a), btn)) {
                        g_edges.act[a] = true;
                    }
                }
                continue;
            }
            return true;
        }

        if (g_heli.occupied) {
            if (type == 1024u /*MOUSE_MOTION*/) {
                // Always let MOUSE_MOTION reach ImGui so overlays like F6 Mod Control receive cursor tracking;
                // only accumulate flight/orbit delta when ImGui is not capturing mouse.
                if (!io_want_capture_mouse()) {
                    uint32_t st = *reinterpret_cast<const uint32_t*>(bytes + 24);
                    g_live_mouse_mask = st & 0xFFu;
                    g_mouse_lmb = (st & 1u) != 0u;
                    g_mouse_rmb = (st & 4u) != 0u;
                    g_acc_mouse_dx += *reinterpret_cast<const float*>(bytes + 36);
                    g_acc_mouse_dy += *reinterpret_cast<const float*>(bytes + 40);
                }
                return true;
            }
            if (type == 1027u /*MOUSE_WHEEL*/) {
                if (io_want_capture_mouse()) return true;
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
    bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused || io_want_capture_keyboard();
    if (!raw || !g_heli.occupied || !g_in_gameplay || menu_open) return raw;

    int copy_n = (count > 512) ? 512 : count;
    g_bindings.apply_kbd_mask(raw, g_masked_kbd, copy_n);
    return g_masked_kbd;
}

void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    if (world && world != g_last_world) {
        reset_world_session();
        g_last_world = world;
    }

    g_in_gameplay = true;
    g_last_paused = (paused != 0);
    load_config_once();
    load_assets_once();

    if (!world || !camera) return;

    void* avatar = find_local_avatar(world);
    void* physics = world_physics(world);

    double player_x = camera->pos_x;
    double player_y = camera->pos_y;
    double player_z = camera->pos_z;
    uint32_t jolt_body_id = 0xFFFFFFFFu;
    bool now_on_foot = false;

    if (avatar) {
        const auto* av = static_cast<const uint8_t*>(avatar);
        jolt_body_id = *reinterpret_cast<const uint32_t*>(av + g_build->off_avatar_jolt_body);
        const auto* av_pos = reinterpret_cast<const double*>(av + g_build->off_avatar_pos);
        const int32_t riding = *reinterpret_cast<const int32_t*>(av + g_build->off_avatar_riding);
        const bool world_on_foot = is_world_player_on_foot(world, avatar);
        now_on_foot = world_on_foot && (riding < 0);
        // Never remain simultaneously seated in a stock machine/bike and the QH-400.
        if (!now_on_foot && g_heli.occupied) {
            g_heli.occupied = false;
            g_heli.hover_lock_toggle = false;
            g_heli.cam_initialized = false;
            if (g_vf_api && g_heli_vf_uid != 0u && DT_VF_HAS_FIELD(g_vf_api, exit_seat) && g_vf_api->exit_seat) {
                int32_t lslot = *reinterpret_cast<const int32_t*>(
                    static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
                if (lslot < 0 || lslot >= 16) lslot = 0;
                g_vf_api->exit_seat(g_heli_vf_uid, lslot);
            }
            if (physics && jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, jolt_body_id, 1u);
            }
        }
        if (av_pos[0] == av_pos[0] && av_pos[1] == av_pos[1]) {
            player_x = av_pos[0];
            player_y = av_pos[1];
            player_z = av_pos[2];
        }
    }
    if (!g_prev_player_on_foot && now_on_foot) {
        // Short grace window after dismounting a bike/vehicle so F doesn't immediately yank into the heli.
        g_on_foot_cooldown = kDismountGraceSec;
    } else if (g_on_foot_cooldown > 0.0f) {
        const float step_dt = (dt > 0.0f && dt < 0.25f) ? dt : (1.0f / 60.0f);
        g_on_foot_cooldown = qh::maxf(0.0f, g_on_foot_cooldown - step_dt);
    }
    g_prev_player_on_foot = now_on_foot;
    g_player_on_foot = now_on_foot;

    // Auto-spawn parked Quartz QH-400 cleanly in front-right of player on first live frame!
    if (!g_heli.spawned && !g_heli_user_despawned) {
        float sy = qh::sinf_fast(camera->yaw);
        float cy = qh::cosf_fast(camera->yaw);
        double sx = player_x + static_cast<double>(sy * 9.5f + cy * 2.0f);
        double sz = player_z + static_cast<double>(-cy * 9.5f + sy * 2.0f);
        g_heli.place_on_pad(sx, sz, -camera->yaw + 1.10f, &query_ground_cb, world);
        if (g_vf_api && g_vf_api->spawn_vehicle && g_heli_vf_uid == 0u && !g_in_vf_spawn_cb) {
            const int32_t lslot = *reinterpret_cast<const int32_t*>(
                static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
            if (lslot == 0) {
                const double sp[3] = {g_heli.pos.x, g_heli.pos.y, g_heli.pos.z};
                g_in_vf_spawn_cb = true;
                g_heli_vf_uid = g_vf_api->spawn_vehicle(0, "qh400_helicopter", sp, g_heli.heading_rad);
                g_in_vf_spawn_cb = false;
            }
        }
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
    in.use_logical_axes = true;
    in.mouse_cyclic = g_bindings.mouse_cyclic;
    in.invert_mouse_y = g_bindings.invert_mouse_y;

    auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int kcount = 0;
    const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
    poll_gamepad_triggers();

    if (g_heli.occupied) {
        auto axis_pair = [&](qh::ActionId pos, qh::ActionId neg) -> float {
            float vp = g_bindings.eval_action_analog(pos, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
            float vn = g_bindings.eval_action_analog(neg, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
            return qh::clampf(vp - vn, -1.0f, 1.0f);
        };
        in.act_collective = axis_pair(qh::ActCollectiveUp, qh::ActCollectiveDown);
        in.act_yaw        = axis_pair(qh::ActYawRight, qh::ActYawLeft);
        in.act_pitch      = axis_pair(qh::ActPitchBack, qh::ActPitchFwd);
        in.act_roll       = axis_pair(qh::ActRollRight, qh::ActRollLeft);
        in.pad_orbit_x    = axis_pair(qh::ActOrbitRight, qh::ActOrbitLeft);
        in.pad_orbit_y    = axis_pair(qh::ActOrbitUp, qh::ActOrbitDown);
        in.act_hover_hold = g_bindings.eval_action_held(qh::ActHoverHold, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
        in.mouse_dx = g_acc_mouse_dx;
        in.mouse_dy = g_acc_mouse_dy;
        in.mouse_wheel = g_acc_mouse_wheel;
        in.mouse_lmb = g_mouse_lmb;
        in.mouse_rmb = g_mouse_rmb;
    }
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;

    bool do_board_exit = g_edges.act[qh::ActBoardExit];
    bool do_summon     = g_edges.act[qh::ActSummon];
    in.trig_ignition     = g_edges.act[qh::ActIgnition];
    in.trig_camera       = g_edges.act[qh::ActCamToggle];
    in.trig_snap_behind  = g_edges.act[qh::ActCamSnap];
    in.trig_hover_toggle = g_edges.act[qh::ActHoverToggle];
    in.trig_sas_toggle   = g_edges.act[qh::ActSasToggle];
    in.trig_lights       = g_edges.act[qh::ActLights];
    in.trig_doors        = g_edges.act[qh::ActDoors];
    in.trig_wipers       = g_edges.act[qh::ActWipers];
    in.trig_rotor_brake  = g_edges.act[qh::ActRotorBrake];
    in.trig_help         = g_edges.act[qh::ActHelpToggle];
    in.trig_layout_cycle = g_edges.act[qh::ActLayoutCycle];
    in.trig_recover      = g_edges.act[qh::ActRecover];
    g_edges = {};

    // Allow opening/closing crew doors even while standing right next to the helicopter on foot!
    if (!g_heli.occupied && in.trig_doors) {
        g_heli.doors_open = !g_heli.doors_open;
        g_heli.door_handle_frac = 1.0f;
        in.trig_doors = false;
    }

    // Summon [F7]: park cleanly 6.8m ahead & slightly left (clear of nearby vehicles, instant board!)
    if (do_summon && !g_heli.occupied) {
        g_heli_user_despawned = false;
        g_heli_is_remote_proxy = false;
        float sy = qh::sinf_fast(camera->yaw);
        float cy = qh::cosf_fast(camera->yaw);
        double sx = player_x + static_cast<double>(sy * 6.8f - cy * 1.6f);
        double sz = player_z + static_cast<double>(-cy * 6.8f - sy * 1.6f);
        g_heli.place_on_pad(sx, sz, -camera->yaw + 1.15f, &query_ground_cb, world);
        if (g_vf_api && g_vf_api->spawn_vehicle && g_heli_vf_uid == 0u && !g_in_vf_spawn_cb) {
            int32_t lslot = *reinterpret_cast<const int32_t*>(
                static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
            if (lslot < 0 || lslot >= 16) lslot = 0;
            const double sp[3] = {g_heli.pos.x, g_heli.pos.y, g_heli.pos.z};
            g_in_vf_spawn_cb = true;
            g_heli_vf_uid = g_vf_api->spawn_vehicle(lslot, "qh400_helicopter", sp, g_heli.heading_rad);
            g_in_vf_spawn_cb = false;
        }
    }

    // Board / Exit
    if (do_board_exit) {
        int32_t lslot = *reinterpret_cast<const int32_t*>(
            static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
        if (lslot < 0 || lslot >= 16) lslot = 0;
        if (!g_heli.occupied) {
            if (can_board_heli_now()) {
                g_heli.occupied = true;
                g_heli_is_remote_proxy = false;
                g_heli.doors_open = false;
                g_heli.door_handle_frac = 1.0f;
                g_heli.cam_initialized = false;
                g_heli.chase_yaw_offset = 0.0f;
                if (g_vf_api && g_heli_vf_uid != 0u && DT_VF_HAS_FIELD(g_vf_api, enter_seat) && g_vf_api->enter_seat) {
                    g_vf_api->enter_seat(g_heli_vf_uid, lslot, 0);
                }
                if (avatar && physics) {
                    if (jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                        g_jolt_set_active(physics, jolt_body_id, 0u);
                    }
                    qh::Vec3d seat_p = g_heli.local_to_world({-0.44f, 1.04f, -0.52f});
                    sync_avatar_to_world_pos(avatar, physics, dt, seat_p.x, seat_p.y, seat_p.z, -g_heli.heading_rad);
                }
            }
        } else {
            g_heli.occupied = false;
            g_heli.doors_open = true;
            g_heli.door_handle_frac = 1.0f;
            g_heli.hover_lock_toggle = false;
            if (g_vf_api && g_heli_vf_uid != 0u && DT_VF_HAS_FIELD(g_vf_api, exit_seat) && g_vf_api->exit_seat) {
                g_vf_api->exit_seat(g_heli_vf_uid, lslot);
            }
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
    apply_sling_load_physics(world, dt);
    if (!g_heli_is_remote_proxy) {
        g_heli.step(dt, in, &query_ground_cb, world);
    }
    sync_heli_jolt_body(world);
    if (g_heli.layout != prev_lay) {
        g_bindings.apply_flight_preset(g_heli.layout);
        save_config();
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
        bool hover_outline = can_board_heli_now();
        qh_gpu::PaintSlot paint_slots[5]{};
        for (uint32_t i = 0; i < 5u; ++i) {
            if (g_vf_paint_active[i]) {
                paint_slots[i] = {g_vf_paint[i].r, g_vf_paint[i].g, g_vf_paint[i].b, 1.0f};
            }
        }
        g_renderer.draw_frame(renderer, cmd, view, g_heli, hover_outline, paint_slots);
        if (!g_logged_first_render && g_renderer.frames_drawn > 0) {
            g_logged_first_render = true;
            host_log(DT_LOG_INFO, "First live QH-400 D3D12 frame rendered into HDR scene + normal_depth + depth");
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

template<size_t Site>
void WIN_ABI hook_imgui_render_site() {
    ++g_ui_frame_seq;
    // Cancel active keybind capture automatically if the Controls panel is no longer drawn.
    if (g_ctrl_ui.capture.active && (g_ui_frame_seq > g_controls_panel_frame + 1u)) {
        g_ctrl_ui.capture.active = false;
    }
    if (g_ctrl_ui.capture.active) {
        sample_gamepad_state();
        process_gamepad_capture();
    }
    // Non-gameplay render sites (Main Menu = Site 3, loading/transitions = Sites 0/2):
    // clean up gameplay session state so the helicopter never lingers on the Main Menu backdrop.
    if constexpr (Site != 1u) {
        if (g_in_gameplay) {
            reset_world_session();
            clear_vf_paint_overrides();
        }
    } else {
        bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
        if (g_in_gameplay && !menu_open && g_heli.spawned) {
            const float hud_dist = (g_heli.occupied || can_board_heli_now()) ? g_dist_to_player : 999.0f;
            qh_hud::draw_hud(g_ui, g_heli, g_bindings, hud_dist);
        }
    }
    auto orig = reinterpret_cast<ImGuiRenderFn>(g_orig_imgui_render[Site]);
    if (orig) orig();
}

void WIN_ABI hook_destroy_device(void* dev) {
    g_renderer.release_gpu_resources(dev);
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
        g_audio_stream = nullptr;
    }
    g_audio_attempted = false;
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_device);
    if (orig) orig(dev);
}

void on_mod_settings_ui(float row_height, void*) {
    load_config_once();
    if (!g_ui.draw_label || !g_ui.paper_button || !g_ui.same_line || !g_ui.cursor || !g_ui.font_size) {
        return;
    }

    const float unit = g_ui.font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    const qh_hud::Vec2 origin = g_ui.cursor();
    bool dirty = false;

    if (g_ui.paper_button("Vol -10%###qh_vdown", 0u, 0u, 0.85f, nullptr)) {
        g_bindings.audio_volume_pct = (g_bindings.audio_volume_pct > 10u) ? (g_bindings.audio_volume_pct - 10u) : 0u;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.35f);
    if (g_ui.paper_button("Vol +10%###qh_vup", 0u, 0u, 0.85f, nullptr)) {
        g_bindings.audio_volume_pct = (g_bindings.audio_volume_pct + 10u <= 150u) ? (g_bindings.audio_volume_pct + 10u) : 150u;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.45f);
    const char* mute_txt = g_bindings.audio_muted ? "Audio: MUTED###qh_mute" : "Audio: ACTIVE###qh_mute";
    if (g_ui.paper_button(mute_txt, 0u, g_bindings.audio_muted ? 1u : 0u, 0.85f, nullptr)) {
        g_bindings.audio_muted = !g_bindings.audio_muted;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.65f);

    const uint32_t game_pct = static_cast<uint32_t>(read_game_master_volume() * 100.0f + 0.5f);
    qh::detail::StrCursor sc{g_audio_ui_label, static_cast<int>(sizeof(g_audio_ui_label))};
    sc.puts("Heli ");
    sc.put_u32(g_bindings.audio_volume_pct > 150u ? 150u : g_bindings.audio_volume_pct);
    sc.puts("% (x Game ");
    sc.put_u32(game_pct);
    sc.puts("%)");

    const qh_hud::Vec2 lbl_pos = g_ui.cursor();
    g_ui.draw_label(0, {lbl_pos.x, lbl_pos.y + unit * 0.25f}, g_audio_ui_label, 0.0f, 0);

    float next_y = origin.y + line_h;
    if (g_ui.set_cursor && g_ui.available && g_ui.set_item_width && g_ui.begin_combo && g_ui.end_combo && g_ui.selectable) {
        g_ui.set_cursor({origin.x, next_y});
        const float width = g_ui.available().x;
        const float combo_width = width * 0.56f;
        const char* preview = qh::layout_name(g_heli.layout);
        g_ui.draw_label(2, {origin.x, next_y + line_h * 0.15f}, "QH-400 Controls", 0.0f, 0);
        g_ui.set_cursor({origin.x + width - combo_width, next_y + line_h * 0.09f});
        g_ui.set_item_width(combo_width);
        if (g_ui.begin_combo("##QH400Controls", preview, kComboHeightRegular)) {
            for (int i = 0; i < 3; ++i) {
                auto lay = static_cast<qh::ControlLayout>(i);
                bool selected = (g_heli.layout == lay);
                if (g_ui.selectable(qh::layout_name(lay), selected, 0, {}) && !selected) {
                    g_heli.layout = lay;
                    g_bindings.apply_flight_preset(lay);
                    dirty = true;
                }
                if (selected && g_ui.default_focus) g_ui.default_focus();
            }
            g_ui.end_combo();
        }
        next_y += line_h;
    }

    if (g_ui.set_cursor) {
        g_ui.set_cursor({origin.x, next_y});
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
        release_owned_allocs();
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
    g_get_settings = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    g_phys_add_body           = reinterpret_cast<PhysAddBodyFn>(api->resolve_rva(g_build->phys_add_body));
    g_phys_destroy_body       = reinterpret_cast<PhysDestroyBodyFn>(api->resolve_rva(g_build->phys_destroy_body));
    g_phys_set_body_xform     = reinterpret_cast<PhysSetBodyXformFn>(api->resolve_rva(g_build->phys_set_body_xform));
    g_phys_get_chain_solver   = reinterpret_cast<PhysGetChainSolverFn>(api->resolve_rva(g_build->phys_get_chain_solver));
    g_phys_add_compound_child = reinterpret_cast<PhysAddCompoundChildFn>(api->resolve_rva(g_build->phys_add_compound_child));
    g_jph_shape_create        = reinterpret_cast<JphShapeSettingsCreateFn>(api->resolve_rva(g_build->jph_shape_settings_create));
    g_jph_shape_sub_dtor      = reinterpret_cast<JphSubDtorFn>(api->resolve_rva(g_build->jph_shape_settings_sub_dtor));
    g_jph_bcs_dtor            = reinterpret_cast<JphSubDtorFn>(api->resolve_rva(g_build->jph_bcs_dtor));
    {
        auto* scv = static_cast<const uint64_t*>(api->resolve_rva(g_build->jph_static_compound_vtable_ptr));
        auto* cbv = static_cast<const uint64_t*>(api->resolve_rva(g_build->jph_compound_base_vtable_ptr));
        g_jph_static_compound_vtable = scv ? (*scv + 0x10u) : 0u;
        g_jph_compound_base_vtable = cbv ? (*cbv + 0x10u) : 0u;
        // .refptr at jph_free_fn_ptr holds pointer to .bss &JPH::Free slot (double dereference!).
        auto* const* free_ref = static_cast<JphFreeFn const* const*>(api->resolve_rva(g_build->jph_free_fn_ptr));
        g_jph_free_slot = free_ref ? *free_ref : nullptr;
    }
    g_exe_aligned_alloc = reinterpret_cast<ExeAlignedAllocFn>(api->resolve_rva(g_build->exe_aligned_alloc));
    g_exe_aligned_free  = reinterpret_cast<ExeAlignedFreeFn>(api->resolve_rva(g_build->exe_aligned_free));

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
    g_ui.default_focus       = reinterpret_cast<decltype(g_ui.default_focus)>(api->resolve_rva(0x176FF60u + id));
    g_ui.translate           = reinterpret_cast<decltype(g_ui.translate)>(api->resolve_rva(g_build->ui_translate));
    g_ui.get_window_drawlist = reinterpret_cast<decltype(g_ui.get_window_drawlist)>(api->resolve_rva(0x1769650u + id));
    g_ui.same_line           = reinterpret_cast<decltype(g_ui.same_line)>(api->resolve_rva(0x176E9C0u + id));
    g_ui.font_size           = reinterpret_cast<decltype(g_ui.font_size)>(api->resolve_rva(0x17696B0u + id));
    g_ui.push_id             = reinterpret_cast<decltype(g_ui.push_id)>(api->resolve_rva(0x178A7F0u + id));
    g_ui.pop_id              = reinterpret_cast<decltype(g_ui.pop_id)>(api->resolve_rva(0x1799CB0u + id));
    g_ui.dummy               = reinterpret_cast<decltype(g_ui.dummy)>(api->resolve_rva(0x17FED90u + id));
    g_ui.paper_button        = reinterpret_cast<decltype(g_ui.paper_button)>(api->resolve_rva(g_build->ui_paper_button));
    g_ui.header              = reinterpret_cast<decltype(g_ui.header)>(api->resolve_rva(g_build->ui_header));
    g_ui.checkbox            = reinterpret_cast<decltype(g_ui.checkbox)>(api->resolve_rva(0x180F220u + id));
    g_ui.calc_text_size      = reinterpret_cast<decltype(g_ui.calc_text_size)>(api->resolve_rva(0x1765F80u + id));

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kLogTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    CHECK_OK(api->hook_call(g_build->update_camera_site, g_build->update_camera_target, reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera), "update_camera");
    CHECK_OK(api->hook_call(g_build->scene_post_site, g_build->scene_post_target, reinterpret_cast<void*>(&hook_scene_post), &g_orig_scene_post), "scene_post");
    constexpr ImGuiRenderFn kImGuiRenderHooks[4] = {
        &hook_imgui_render_site<0>,
        &hook_imgui_render_site<1>,
        &hook_imgui_render_site<2>,
        &hook_imgui_render_site<3>,
    };
    for (size_t i = 0; i < 4; ++i) {
        CHECK_OK(api->hook_call(g_build->imgui_render_sites[i], g_build->imgui_render_target,
                                reinterpret_cast<void*>(kImGuiRenderHooks[i]), &g_orig_imgui_render[i]),
                 "imgui_render");
    }
    CHECK_OK(api->hook_call(g_build->avatar_draw_prep_site, g_build->avatar_draw_prep_target, reinterpret_cast<void*>(&hook_avatar_draw_prep), &g_orig_avatar_draw_prep), "avatar_draw_prep");
    CHECK_OK(api->hook_call(g_build->avatar_tool_draw_prep_site, g_build->avatar_tool_draw_prep_target, reinterpret_cast<void*>(&hook_avatar_tool_draw_prep), &g_orig_avatar_tool_draw_prep), "avatar_tool_draw_prep");
    if (g_build->avatar_pose_prep_site != 0u && g_build->avatar_pose_prep_target != 0u) {
        CHECK_OK(api->hook_call(g_build->avatar_pose_prep_site, g_build->avatar_pose_prep_target, reinterpret_cast<void*>(&hook_avatar_pose_prep), &g_orig_avatar_pose_prep), "avatar_pose_prep");
    }
    CHECK_OK(api->hook_call(g_build->avatar_world_step_site, g_build->avatar_world_step_target, reinterpret_cast<void*>(&hook_avatar_world_step), &g_orig_avatar_world_step), "avatar_world_step");
    CHECK_OK(api->hook_call(g_build->walker_step_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_step), &g_orig_walker_step), "walker_step");
    CHECK_OK(api->hook_call(g_build->walker_local1_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_local1), &g_orig_walker_local1), "walker_local1");
    CHECK_OK(api->hook_call(g_build->walker_local2_site, g_build->walker_step_target, reinterpret_cast<void*>(&hook_walker_local2), &g_orig_walker_local2), "walker_local2");
    CHECK_OK(api->hook_call(g_build->avatar_jolt_active_site, g_build->jolt_set_active, reinterpret_cast<void*>(&hook_avatar_jolt_active), &g_orig_avatar_jolt_active), "avatar_jolt_active");
    CHECK_OK(api->hook_call(g_build->controls_panel_site, g_build->controls_panel_target, reinterpret_cast<void*>(&hook_controls_panel), &g_orig_controls_panel), "controls_panel");
    CHECK_OK(api->hook_call(g_build->controls_showing_begin_site, 0x1800620u + id, reinterpret_cast<void*>(&hook_controls_showing_begin), &g_orig_controls_showing_begin), "controls_showing_begin");
    CHECK_OK(api->hook_call(g_build->controls_showing_end_site, 0x1800C80u + id, reinterpret_cast<void*>(&hook_controls_showing_end), &g_orig_controls_showing_end), "controls_showing_end");
    CHECK_OK(api->hook_call(g_build->controls_before_filter_site, 0x176EAB0u + id, reinterpret_cast<void*>(&hook_controls_before_filter), &g_orig_controls_before_filter), "controls_before_filter");
    CHECK_OK(api->hook_call(g_build->controls_scroll_end_site, g_build->controls_scroll_end_target, reinterpret_cast<void*>(&hook_controls_scroll_end), &g_orig_controls_scroll_end), "controls_scroll_end");
    CHECK_OK(api->hook_call(g_build->controls_auto_showing_site, g_build->controls_auto_showing_target, reinterpret_cast<void*>(&hook_controls_auto_showing), &g_orig_controls_auto_showing), "controls_auto_showing");
    CHECK_OK(api->hook_call(g_build->controls_reset_confirm_site, g_build->controls_reset_confirm_target, reinterpret_cast<void*>(&hook_controls_reset_confirm), &g_orig_controls_reset_confirm), "controls_reset_confirm");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd, reinterpret_cast<void*>(&hook_destroy_device), &g_orig_destroy_device), "destroy_device");
    CHECK_OK(api->hook_sdl_thunk(0x135E690u + td, 0x1AE6488u + sd, reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event), "poll_event");
    CHECK_OK(api->hook_sdl_thunk(0x135D500u + td, 0x1AE5BE8u + sd, reinterpret_cast<void*>(&hook_sdl_get_kbd_state), &g_orig_get_kbd_state), "get_kbd_state");

    CHECK_OK(api->hook_call(g_build->chain_gather_site, g_build->chain_gather_target, reinterpret_cast<void*>(&hook_chain_gather_candidates), &g_orig_chain_gather), "chain_gather");
    constexpr ChainEndpointOffsetFn kEndpointOffsetHooks[4] = {
        &hook_chain_endpoint_offset<0>,
        &hook_chain_endpoint_offset<1>,
        &hook_chain_endpoint_offset<2>,
        &hook_chain_endpoint_offset<3>,
    };
    for (uint32_t i = 0; i < g_build->chain_endpoint_offset_count && i < 4u; ++i) {
        CHECK_OK(api->hook_call(g_build->chain_endpoint_offset_sites[i], g_build->chain_endpoint_offset_target,
                                reinterpret_cast<void*>(kEndpointOffsetHooks[i]), &g_orig_chain_endpoint_offset[i]),
                 "chain_endpoint_offset");
    }
    constexpr ChainValidateTargetFn kValidateTargetHooks[10] = {
        &hook_chain_validate_target<0>,
        &hook_chain_validate_target<1>,
        &hook_chain_validate_target<2>,
        &hook_chain_validate_target<3>,
        &hook_chain_validate_target<4>,
        &hook_chain_validate_target<5>,
        &hook_chain_validate_target<6>,
        &hook_chain_validate_target<7>,
        &hook_chain_validate_target<8>,
        &hook_chain_validate_target<9>,
    };
    for (size_t i = 0; i < 10u; ++i) {
        CHECK_OK(api->hook_call(g_build->chain_validate_sites[i], g_build->chain_validate_target,
                                reinterpret_cast<void*>(kValidateTargetHooks[i]), &g_orig_chain_validate[i]),
                 "chain_validate");
    }

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("QH-400 HELICOPTER", &on_mod_settings_ui, nullptr);
    }

    // Optional Vehicle Framework v1.1 bidirectional integration: registers QH-400 with
    // dt.vehicle_framework when active, while staying 100% functional standalone when absent.
    auto bind_vf_adapter = +[](void* user) {
        static bool s_vf_registered = false;
        if (s_vf_registered) return;
        const auto* host = static_cast<const DtHostApi*>(user);
        if (!host || !DT_HOST_HAS_FIELD(host, query_service) || !host->query_service) return;
        uint32_t vf_ver = 0u;
        const auto* vf = static_cast<const DtVehicleFrameworkApi*>(
            host->query_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &vf_ver));
        if (!vf || !vf->register_external_vehicle) return;

        auto on_vf_sync = +[](uint32_t uid, DtVfExternalSimState* io_state, void*) {
            if (!io_state) return;
            if (g_heli_vf_uid == 0u) g_heli_vf_uid = uid;
            if (uid != g_heli_vf_uid) return;
            if (io_state->is_remote_proxy != 0u) {
                // Remote MP peer owns physics: mirror synced pose for local Jolt + rendering!
                g_heli_is_remote_proxy = true;
                g_heli.spawned = true;
                g_heli.pos = {io_state->pos[0], io_state->pos[1], io_state->pos[2]};
                g_heli.basis.c0 = {io_state->basis[0], io_state->basis[3], io_state->basis[6]};
                g_heli.basis.c1 = {io_state->basis[1], io_state->basis[4], io_state->basis[7]};
                g_heli.basis.c2 = {io_state->basis[2], io_state->basis[5], io_state->basis[8]};
                g_heli.vel = {io_state->vel[0], io_state->vel[1], io_state->vel[2]};
                g_heli.rotor_rpm = io_state->rpm;
                return;
            }
            g_heli_is_remote_proxy = false;
            // Stage VF chain/winch forces so apply_sling_load_physics() adds them AFTER zeroing!
            g_vf_ext_force_pending.x += io_state->ext_force_in[0];
            g_vf_ext_force_pending.y += io_state->ext_force_in[1];
            g_vf_ext_force_pending.z += io_state->ext_force_in[2];
            g_vf_ext_torque_pending.x += io_state->ext_torque_in[0];
            g_vf_ext_torque_pending.y += io_state->ext_torque_in[1];
            g_vf_ext_torque_pending.z += io_state->ext_torque_in[2];

            io_state->pos[0] = g_heli.pos.x;
            io_state->pos[1] = g_heli.pos.y;
            io_state->pos[2] = g_heli.pos.z;
            io_state->basis[0] = g_heli.basis.c0.x; io_state->basis[1] = g_heli.basis.c1.x; io_state->basis[2] = g_heli.basis.c2.x;
            io_state->basis[3] = g_heli.basis.c0.y; io_state->basis[4] = g_heli.basis.c1.y; io_state->basis[5] = g_heli.basis.c2.y;
            io_state->basis[6] = g_heli.basis.c0.z; io_state->basis[7] = g_heli.basis.c1.z; io_state->basis[8] = g_heli.basis.c2.z;
            io_state->vel[0] = g_heli.vel.x;
            io_state->vel[1] = g_heli.vel.y;
            io_state->vel[2] = g_heli.vel.z;
            io_state->ang_vel[0] = g_heli.ang_vel.x;
            io_state->ang_vel[1] = g_heli.ang_vel.y;
            io_state->ang_vel[2] = g_heli.ang_vel.z;
            io_state->rpm = g_heli.rotor_rpm;
            io_state->throttle = g_heli.collective;
            io_state->occupied = g_heli.occupied ? 1u : 0u;
            io_state->spawned = g_heli.spawned ? 1u : 0u;
            io_state->cab_camera = g_heli.cab_camera ? 1u : 0u;
        };
        auto on_vf_paint = +[](uint32_t uid, uint32_t area_idx, DtVfColorRgb color, void*) {
            if (uid != 0u && g_heli_vf_uid != 0u && uid != g_heli_vf_uid) return;
            if (area_idx < 5u) {
                g_vf_paint[area_idx] = color;
                g_vf_paint_active[area_idx] = !qh_gpu::is_stock_default_paint(area_idx, color.r, color.g, color.b);
            }
        };
        auto on_vf_spawn = +[](uint32_t uid, const double pos[3], float yaw, void*) -> uint8_t {
            if (!pos) return 0u;
            g_heli_vf_uid = uid;
            g_heli_user_despawned = false;
            if (!g_in_vf_spawn_cb) {
                g_heli.place_on_pad(pos[0], pos[2], yaw, &query_ground_cb, g_last_world);
                if (!g_last_world) g_heli.pos = {pos[0], pos[1], pos[2]};
            }
            return 1u;
        };
        auto on_vf_despawn = +[](uint32_t uid, void*) {
            if (uid != 0u && g_heli_vf_uid != 0u && uid != g_heli_vf_uid) return;
            g_heli_vf_uid = 0u;
            g_heli_user_despawned = true;
            g_heli_is_remote_proxy = false;
            g_heli.occupied = false;
            g_heli.spawned = false;
            clear_vf_paint_overrides();
        };
        auto on_vf_seat = +[](uint32_t uid, uint32_t seat_idx, int32_t player_slot, void*) {
            if (seat_idx != 0u) return;
            if (uid != 0u && g_heli_vf_uid != 0u && uid != g_heli_vf_uid) return;
            int32_t local_slot = 0;
            if (g_last_world) {
                local_slot = *reinterpret_cast<const int32_t*>(
                    static_cast<const uint8_t*>(g_last_world) + g_build->off_world_local_slot);
                if (local_slot < 0 || local_slot >= 16) local_slot = 0;
            }
            // Only toggle local pilot camera when local player boards/exits (never hijack on remote MP pilot!).
            if (player_slot == local_slot) {
                g_heli.occupied = true;
                g_heli_is_remote_proxy = false;
                if (g_last_world && g_local_avatar_jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    void* phys = world_physics(g_last_world);
                    if (phys) g_jolt_set_active(phys, g_local_avatar_jolt_id, 0u);
                }
            } else if (g_heli.occupied) {
                g_heli.occupied = false;
                if (g_last_world && g_local_avatar_jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    void* phys = world_physics(g_last_world);
                    if (phys) g_jolt_set_active(phys, g_local_avatar_jolt_id, 1u);
                }
            }
        };

        DtVfExternalRegistration reg{};
        reg.struct_size = sizeof(DtVfExternalRegistration);
        reg.blueprint_id = "qh400_helicopter";
        reg.display_name = "Quartz QH-400 Utility Helicopter";
        reg.engine_profile_id = "";
        reg.category = DT_VF_CAT_AVIATION;
        reg.price_credits = 85000u;
        reg.starts_unlocked = 1u;
        reg.seat_count = 2u;
        reg.paint_area_count = 5u;
        reg.hook_count = 5u;
        reg.on_sync = on_vf_sync;
        reg.on_paint = on_vf_paint;
        reg.user_data = nullptr;
        reg.on_spawn = on_vf_spawn;
        reg.on_despawn = on_vf_despawn;
        reg.on_seat_change = on_vf_seat;
        if (vf->register_external_vehicle(&reg)) {
            g_vf_api = vf;
            s_vf_registered = true;
            host->log(DT_LOG_INFO, kLogTag, "Registered bidirectional Quartz QH-400 adapter with dt.vehicle_framework v1.1");
        }
    };
    bind_vf_adapter(const_cast<DtHostApi*>(api));
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(bind_vf_adapter, const_cast<DtHostApi*>(api));
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, kLogTag, "Quartz QH-400 Utility Helicopter plugin initialized (v0.2.1)");
    return DT_MOD_OK;
}

} // extern "C"
