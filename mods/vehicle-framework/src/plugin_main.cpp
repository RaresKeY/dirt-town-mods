/* Dirt Town Vehicle Framework Mod — Standalone Native Runtime Plugin (vehicle_framework.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590 Builds 27184849 and 27140130.
 *
 * Zero non-chainable hook_jump sites — 100% composable with multiplayer-optimizations (16p),
 * qh400-helicopter, engine-sounds, core-optimizations, tow-optimization, dlss/fsr, and materials!
 */

#include "dt_engine_sounds_api.h"
#include "dt_mod_api.h"
#include "dt_vehicle_framework_api.h"
#include "vf_render.h"
#include "vf_sfx_bank.h"
#include "vf_sfx_mixer.h"
#include "vf_world.h"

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

} // extern "C"

namespace {

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kLogTag[] = "vehicle-framework";

struct VehicleFrameworkBuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    uint32_t settings_dir;
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t update_camera_site;
    uint32_t update_camera_target;
    uint32_t scene_post_site;
    uint32_t scene_post_target;
    uint32_t renderer_tail_delta;
    uint32_t imgui_render_sites[4];
    uint32_t imgui_render_target;
    uint32_t serialize_save_site;
    uint32_t serialize_save_target;
    uint32_t clear_hold_sites[4];
    uint32_t clear_hold_target;
    uint32_t forward_station_site;      /* ShopUI::draw call site, 0 if omitted on build */
    uint32_t forward_station_target;    /* ShopUI::draw(ui_res, world, shop_state, just_opened) */
    uint32_t shop_end_child_site;       /* ImGui::EndChild() closing "magnets" board inside ShopUI::draw */
    uint32_t net_recv_sites[3];         /* Optional: 0 if omitted on build */
    uint32_t net_recv_target;
    uint32_t chain_gather_site;
    uint32_t chain_gather_target;
    uint32_t chain_endpoint_offset_target;
    uint32_t chain_endpoint_offset_count;
    uint32_t chain_endpoint_offset_sites[4];
    uint32_t chain_validate_target;
    uint32_t chain_validate_sites[10];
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
    uint32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t ui_same_line;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_available;
    uint32_t ui_font_size;
    uint32_t ui_modal_setup;
    uint32_t ui_begin_window;
    uint32_t ui_end_window;
    uint32_t ui_end_child;
    uint32_t ui_dummy;
    uint32_t ui_begin_card;
    uint32_t ui_end_card;
    uint32_t ui_header;
    uint32_t ui_set_size_constraints;
    uint32_t ui_get_io;
    uint32_t ui_set_next_window_pos;
    uint32_t menu_open_flag;
    uint32_t world_compute_site_sig;    /* Optional: 0 if omitted on build */
    uint32_t off_world_site_dir;        /* Optional: 0 if omitted on build */
    uint32_t async_key_state_iat;
    uint32_t off_world_physics;
    uint32_t off_world_chains;
    uint32_t off_world_local_slot;
    uint32_t off_world_credits;
    uint32_t off_world_walker_pool;
    uint32_t off_world_first_walker;
    uint32_t off_world_machines;
    uint32_t off_world_active_machine;
    uint32_t off_world_control_mode;
    uint32_t off_world_slot_table;
    uint32_t walker_stride;
    uint32_t off_avatar_jolt_body;
    uint32_t off_avatar_pos;
    uint32_t off_avatar_riding;
    uint32_t off_net_peers_begin;
    uint32_t off_net_peers_end;
    uint32_t chain_solver_entry_stride;
    uint32_t jolt_set_active;
    uint32_t avatar_seat_sync;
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
};

constexpr VehicleFrameworkBuildTable kBuild27184849 = {
    0xC0B044u,
    0xC966A0u, 0xC97550u, 0x647610u, 0xA22CB0u, 0x14u,
    0x7C9336u, 0x7A1160u,
    0xC2B051u, 0xC11570u, 0x48u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x35A0DEu, 0x356CE0u,
    {0xB89C9Fu, 0xB8B314u, 0xB92070u, 0xB92A4Au}, 0x1219010u,
    0x7D2C71u, 0x12F1760u, 0x12F616Bu,
    {0xB9CF6Eu, 0xB9D523u, 0xB9D591u}, 0xB91780u,
    0xDC516Cu, 0xDB4C30u,
    0xD89E10u, 4u, {0xDA066Eu, 0xDA07EFu, 0xDA08DDu, 0xDA1A7Du},
    0xD987B0u, {0xD9942Cu, 0xD995D2u, 0xD995E9u, 0xD9C15Cu, 0xDB72A7u, 0xDB72BEu, 0xDB8B3Cu, 0xDBF5E3u, 0xDBF671u, 0xDC3968u},
    0x2FAB00u, 0x2FC3C0u, 0x2FCF70u, 0x302580u, 0x308BC0u,
    0x1708560u, 0x195DC90u, 0x1933B90u,
    0x1D5DA60u, 0x1D5D990u, 0x1D5CF60u,
    0x1B43CD0u, 0x1B43BF0u,
    0x73200u, 0x780E0u,
    0x12DDBA0u, 0x1308B90u, 0x17E1D00u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x17DC9F0u,
    0x12D8120u, 0x1803750u, 0x1810070u, 0x1810500u, 0x18720D0u, 0x1306BF0u, 0x1307AC0u, 0x12DDD50u, 0x17DC800u,
    0x17D8D20u, 0x17DC790u, 0x1B6AFF0u, 0x1063CC0u, 0x5B60u,
    0x27B86E8u,
    0x48C0u, 0x10E70u, 0x153B4u, 0x113A8u,
    0x12010u, 0x14E10u, 0x14EE0u, 0x152ECu, 0x152F0u, 0x153B8u, 0x6F80u, 0xDA0u, 0xE80u, 0xF40u,
    0x1440u, 0x1448u, 0xBE0u,
    0x2FFFA0u, 0x44CE70u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u, 0x1152FF7u, 0xE06A80u,
    0x1152343u, 0xCBE030u, 0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
};

constexpr VehicleFrameworkBuildTable kBuild27140130 = {
    0xBC57C4u,
    0xC4E680u, 0xC4F530u, 0x617550u, 0x9E6C90u, 0x0Cu,
    0x797EE4u, 0x7726A0u,
    0xBE46F7u, 0xBCBC90u, 0x0u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x33C75Eu, 0x339360u,
    {0xB4A604u, 0xB4AA4Au, 0xB515F0u, 0xB51FAAu}, 0x11B0010u,
    0x7A2220u, 0x127EB80u, 0x1284454u,
    {0x0u, 0x0u, 0x0u}, 0x0u,
    0xD7319Cu, 0xD727D0u,
    0xD3EE50u, 3u, {0xD578BFu, 0xD579ADu, 0xD5A01Du, 0u},
    0xD4E870u, {0xD4F48Cu, 0xD4F632u, 0xD4F649u, 0xD528CCu, 0xD584E8u, 0xD5C7A4u, 0xD5C7BBu, 0xD5E1F1u, 0xD61713u, 0xD617A1u},
    0x2DD580u, 0x2DEE40u, 0x2DF9F0u, 0x2E5000u, 0x2EB640u,
    0x1695220u, 0x18E9350u, 0x18BF250u,
    0x1CDC5C0u, 0x1CDC4F0u, 0x1CDBAC0u,
    0x1ACC650u, 0x1ACC570u,
    0x0u, 0x0u,
    0x126B6E0u, 0x1296150u, 0x176E9C0u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x17696B0u,
    0x1266500u, 0x1790410u, 0x179CD30u, 0x179D1C0u, 0x17FED90u, 0x12941B0u, 0x1295080u, 0x126B890u, 0x17694C0u,
    0x17659E0u, 0x1769450u, 0x1AF2E90u, 0x0u, 0x0u,
    0x272D698u,
    0x4890u, 0x10CD0u, 0x15134u, 0x11168u,
    0x11DD0u, 0x14B90u, 0x14C60u, 0x1506Cu, 0x15070u, 0x15138u, 0x6F60u, 0xD80u, 0xE60u, 0xF20u,
    0x1418u, 0x1420u, 0xBC0u,
    0x2E2A20u, 0x42A9B0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u, 0x0u, 0x0u,
    0x10F3F60u, 0xC74C30u, 0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
};

struct DtCamera {
    double pos_x, pos_y, pos_z, pad_18;
    float yaw, pitch, fov_y_deg, roll, near_plane, far_plane;
};

struct StockPath { const char* data; size_t length; };
struct StdVecU8 { const uint8_t* begin; const uint8_t* end; const uint8_t* cap; };
struct UiVec2 { float x; float y; };

template <typename T>
struct DtRawVec { T* begin; T* end; T* cap; };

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

struct alignas(16) DtSeatXform {
    float r0[4];
    float r1[4];
    float fwd[4];
    double pos[4];
};
static_assert(sizeof(DtSeatXform) == 0x50);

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

struct alignas(16) DtShapeResult {
    void* shape;
    uint8_t pad08[24];
    uint8_t state;
    uint8_t pad21[15];
};

struct SdlAudioSpec {
    uint32_t format;
    int32_t channels;
    int32_t freq;
};
static_assert(sizeof(SdlAudioSpec) == 12);

using UpdateCameraFn = void (WIN_ABI *)(void*, void*, DtCamera*, void*, float, void*, uint8_t);
using ScenePostFn = void (WIN_ABI *)(void*, void*, void*);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t, const SdlAudioSpec*, void*, void*);
using SdlPutAudioDataFn = bool (WIN_ABI *)(void*, const void*, int32_t);
using SdlResumeAudioFn = bool (WIN_ABI *)(void*);
using SdlGetAudioQueuedFn = int32_t (WIN_ABI *)(void*);
using SdlDestroyAudioFn = void (WIN_ABI *)(void*);
using ImGuiRenderFn = void (WIN_ABI *)();
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using SerializeSaveFn = void* (WIN_ABI *)(const uint8_t*, void*);
using ClearHoldFn = void (WIN_ABI *)(void*, int32_t);
using ForwardStationFn = int32_t (WIN_ABI *)(void*, void*, void*, uint8_t);
using NetRecvDispatchFn = void (WIN_ABI *)(uint8_t*, uint8_t*, uint8_t*, const StdVecU8*);
using ConnSendFn = void (WIN_ABI *)(void*, uint8_t, const uint8_t*, size_t);
using TerrainQueryFn = float (WIN_ABI *)(const void*, float, float, float);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using GetSettingsFn = const void* (WIN_ABI *)();
using SdlPollEventFn = bool (WIN_ABI *)(void*);
using ChainGatherFn = DtRawVec<DtPickCandidate>* (WIN_ABI *)(DtRawVec<DtPickCandidate>*, void*);
using ChainEndpointOffsetFn = uint8_t (WIN_ABI *)(void*, const DtPickCandidate*, uint32_t, double[4]);
using ChainValidateTargetFn = uint8_t (WIN_ABI *)(void*, const uint8_t*, DtPickCandidate*, float[4]);
using PhysAddBodyFn = uint32_t (WIN_ABI *)(void*, const void*, uint32_t);
using PhysDestroyBodyFn = void (WIN_ABI *)(void*, uint32_t);
using PhysSetBodyXformFn = void (WIN_ABI *)(void*, uint32_t, const double[4], const float[4]);
using PhysGetChainSolverFn = const void* (WIN_ABI *)(void*);
using PhysAddCompoundChildFn = void (WIN_ABI *)(void*, const dt_vf::DtJoltChildShapeDesc*);
using JphShapeCreateFn = void (WIN_ABI *)(DtShapeResult*, void*);
using JphSubDtorFn = void (WIN_ABI *)(void*);
using JphBcsDtorFn = void (WIN_ABI *)(void*);
using JphFreeFn = void (WIN_ABI *)(void*);
using ExeAlignedAllocFn = void* (WIN_ABI *)(size_t, size_t);
using ExeAlignedFreeFn = void (WIN_ABI *)(void*, size_t, size_t);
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
using UiModalSetupFn = uint32_t (WIN_ABI *)();
using UiBeginWindowFn = bool (WIN_ABI *)(const char*, bool*, uint32_t);
using UiEndWindowFn = void (WIN_ABI *)();
using UiEndChildFn = void (WIN_ABI *)();
using UiDummyFn = void (WIN_ABI *)(const UiVec2&);
using UiBeginCardFn = void (WIN_ABI *)(void*, uint32_t, float, uint8_t, uint8_t);
using UiEndCardFn = void (WIN_ABI *)(void*);
using UiHeaderFn = void (WIN_ABI *)(const char*, float, const char*, uint32_t, float, uint32_t);
using UiSetSizeConstraintsFn = void (WIN_ABI *)(const UiVec2&, const UiVec2&, void*, void*);
using UiGetIoFn = const uint8_t* (WIN_ABI *)();
using UiSetNextWindowPosFn = void (WIN_ABI *)(const UiVec2&, int32_t, const UiVec2&);
using WorldComputeSiteSigFn = uint64_t (WIN_ABI *)(void*);
using SdlGetKbdStateFn = const bool* (WIN_ABI *)(int*);
using JoltSetActiveFn = void (WIN_ABI *)(void*, uint32_t, uint8_t);
using AvatarSeatSyncFn = void (WIN_ABI *)(void*, void*, float, const DtSeatXform*);
using AvatarWorldFn = void (WIN_ABI *)(void*);
using WalkerStepFn = void (WIN_ABI *)(void*, uint64_t, uint64_t, uint64_t);

const DtHostApi* g_api = nullptr;
const VehicleFrameworkBuildTable* g_build = &kBuild27184849;

void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_imgui_render[4]{};
void* g_orig_destroy_gpu = nullptr;
void* g_orig_get_kbd_state = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_serialize_save = nullptr;
void* g_orig_clear_hold[4]{};
void* g_orig_forward_station = nullptr;
void* g_orig_shop_end_child = nullptr;
void* g_orig_net_recv[3]{};
void* g_orig_chain_gather = nullptr;
void* g_orig_chain_endpoint_offset[4]{};
void* g_orig_chain_validate[10]{};
void* g_orig_avatar_draw_prep = nullptr;
void* g_orig_avatar_tool_draw_prep = nullptr;
void* g_orig_avatar_pose_prep = nullptr;
void* g_orig_avatar_world_step = nullptr;
void* g_vf_pose_machine_override = nullptr;
MachineGetSeatPoseFn g_orig_machine_get_seat_pose = nullptr;
void** g_vf_orig_machine_vtable = nullptr;
void* g_vf_machine_vtable[64]{};
void* g_orig_walker_step = nullptr;
void* g_orig_walker_local1 = nullptr;
void* g_orig_walker_local2 = nullptr;
void* g_orig_avatar_jolt_active = nullptr;

TerrainQueryFn g_query_terrain = nullptr;
TerrainQueryFn g_query_water = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
WorldComputeSiteSigFn g_world_compute_site_sig = nullptr;
PhysAddBodyFn g_phys_add_body = nullptr;
PhysDestroyBodyFn g_phys_destroy_body = nullptr;
PhysSetBodyXformFn g_phys_set_body_xform = nullptr;
PhysGetChainSolverFn g_phys_get_chain_solver = nullptr;
PhysAddCompoundChildFn g_phys_add_compound_child = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
AvatarSeatSyncFn g_avatar_seat_sync = nullptr;
JphShapeCreateFn g_jph_shape_create = nullptr;
JphSubDtorFn g_jph_shape_sub_dtor = nullptr;
JphBcsDtorFn g_jph_bcs_dtor = nullptr;
uint64_t g_jph_static_compound_vtable = 0u;
uint64_t g_jph_compound_base_vtable = 0u;
JphFreeFn const* g_jph_free_slot = nullptr;
ExeAlignedAllocFn g_exe_aligned_alloc = nullptr;
ExeAlignedFreeFn g_exe_aligned_free = nullptr;
SdlLoadFileFn* g_sdl_load_file_slot = nullptr;
SdlSaveFileFn* g_sdl_save_file_slot = nullptr;
SdlRenamePathFn* g_sdl_rename_path_slot = nullptr;
SdlFreeFn* g_sdl_free_slot = nullptr;
UiDrawLabelFn g_ui_draw_label = nullptr;
UiPaperButtonFn g_ui_paper_button = nullptr;
UiSameLineFn g_ui_same_line = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiAvailableFn g_ui_available = nullptr;
UiFontSizeFn g_ui_font_size = nullptr;
UiBeginWindowFn g_ui_begin_window = nullptr;
UiEndWindowFn g_ui_end_window = nullptr;
UiDummyFn g_ui_dummy = nullptr;
UiBeginCardFn g_ui_begin_card = nullptr;
UiEndCardFn g_ui_end_card = nullptr;
UiHeaderFn g_ui_header = nullptr;
UiSetSizeConstraintsFn g_ui_set_size_constraints = nullptr;
UiGetIoFn g_ui_get_io = nullptr;
UiSetNextWindowPosFn g_ui_set_next_window_pos = nullptr;
const uint8_t* g_menu_open_flag = nullptr;
SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_audio_queued = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;

// Large runtime state kept in .bss (Win64 stack frames must stay < 4 KiB)
dt_vf::VehicleFrameworkWorld g_vf{};
dt_vf_gpu::VehicleFrameworkRenderer g_vf_renderer{};
dt_vf_audio::VehicleSfxMixer g_vf_sfx{};
int16_t g_sfx_mix_buf[1024]{};
void* g_sfx_audio_stream = nullptr;
bool g_sfx_audio_attempted = false;
bool g_sfx_cfg_loaded = false;
uint32_t g_sfx_volume_pct = 100u;
bool g_sfx_muted = false;
bool g_window_minimized = false;
char g_sfx_toml_tmp[256]{};
bool g_logged_first_vf_render = false;
dt_vf::VfSaveSnapshot g_save_snap{};
uint8_t g_save_io_buf[dt_vf::kVfSaveIoBufCap]{};
static_assert(sizeof(g_save_io_buf) >= dt_vf::kMaxVfSaveBytes, "g_save_io_buf must hold worst-case VFSV!");
dt_vf::DtJoltChildShapeDesc g_shape_scratch[dt_vf::kMaxCollidersPerVehicle]{};
bool g_masked_kbd[512]{};
char g_path_tmp0[512]{};
char g_path_tmp1[512]{};
char g_path_tmp2[512]{};
char g_asset_path_tmp[512]{};
char g_skidsteer_pack_dir[512]{};
char g_buggy_pack_dir[512]{};
bool g_skid_bank_registered = false;
char g_ui_tmp[256]{};
char g_ui_btn[96]{};

void* g_active_world = nullptr;
uint8_t* g_active_net = nullptr;
bool g_forward_station_open_frame = false;
bool g_shop_injected_this_frame = false;
void* g_shop_state_ptr = nullptr;
bool g_fs_drawer_open = true;
bool g_mp_sync_requested = false;
bool g_local_driving_vf_builtin = false;
void* g_current_local_avatar = nullptr;
void* g_local_avatar_ptr = nullptr;
uint32_t g_local_avatar_jolt_id = 0xFFFFFFFFu;
bool g_in_local_vf_avatar_step = false;
bool g_key_e_was_down = false;
bool g_key_q_was_down = false;
bool g_key_c_was_down = false;
bool g_key_o_was_down = false;
bool g_key_p_was_down = false;
bool g_key_k_was_down = false;
bool g_key_n_was_down = false;
bool g_key_j_was_down = false;
bool g_key_i_was_down = false;
bool g_key_l_was_down = false;
bool g_key_m_was_down = false;
bool g_key_shift_was_down = false;
bool g_key_1_was_down = false;
bool g_key_2_was_down = false;
bool g_key_3_was_down = false;
bool g_key_spc_was_down = false;
bool g_cab_door_open_target = false;
uint32_t g_active_camera_idx = 0u;
uint32_t g_selected_bp_ui = 1u; // Default Skidsteer / Buggy
uint32_t g_selected_swatch_ui = 4u;
uint32_t g_selected_paint_area_ui = 0u;
dt_vf::Vec3d g_last_cam_pos{};
float g_last_cam_yaw = 0.0f;
uint32_t g_active_site_hash = 0u;
uint32_t g_pending_save_hash = 0u; // Published atomically by async SerializeSave thread, drained on main thread!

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
    if (v == 0u) tmp[n++] = '0';
    else while (v && n < sizeof(tmp)) { tmp[n++] = static_cast<char>('0' + (v % 10u)); v /= 10u; }
    char rev[16];
    for (size_t i = 0; i < n; ++i) rev[i] = tmp[n - 1u - i];
    rev[n] = '\0';
    cstr_append(dst, cap, rev);
}

void append_credits_u32(char* dst, size_t cap, uint32_t v) {
    cstr_append(dst, cap, "$");
    char raw[16];
    size_t n = 0;
    if (v == 0u) raw[n++] = '0';
    else while (v && n < sizeof(raw)) { raw[n++] = static_cast<char>('0' + (v % 10u)); v /= 10u; }
    char fmt[24];
    size_t out = 0;
    for (size_t i = 0; i < n && out + 1u < sizeof(fmt); ++i) {
        const size_t rem = n - i;
        if (i > 0u && (rem % 3u) == 0u && out + 1u < sizeof(fmt)) {
            fmt[out++] = ',';
        }
        fmt[out++] = raw[n - 1u - i];
    }
    fmt[out] = '\0';
    cstr_append(dst, cap, fmt);
}

void append_hex32(char* dst, size_t cap, uint32_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    char buf[9];
    for (int i = 7; i >= 0; --i) {
        buf[i] = kHex[v & 0xFu];
        v >>= 4;
    }
    buf[8] = '\0';
    cstr_append(dst, cap, buf);
}

float live_terrain_cb(double x, double z, float ref_y, void* ctx) {
    if (!ctx || !g_query_terrain) return 0.0f;
    return g_query_terrain(ctx, static_cast<float>(x), static_cast<float>(z), ref_y);
}

float live_water_cb(double x, double z, float ref_y, void* ctx) {
    if (!ctx || !g_query_water) return -1000.0f;
    return g_query_water(ctx, static_cast<float>(x), static_cast<float>(z), ref_y);
}

// Send out-of-band 0xF3..0xF7 packets directly over Peer::conn->vtable[0x10/8] (never BroadcastAll!)
// target_slot >= 0 => unicast to that peer; target_slot < 0 => broadcast to all peers != exclude_slot.
// reliable == true => lane 0 (reliable ordered); reliable == false => lane 1 (unreliable 30 Hz state sync).
void send_vf_net_packet(int32_t target_slot, int32_t exclude_slot, bool reliable,
                        const uint8_t* data, size_t len, void*) {
    if (!g_active_net || !data || len == 0u) return;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(g_active_net + g_build->off_net_peers_begin);
    auto* const* end = *reinterpret_cast<uint8_t* const* const*>(g_active_net + g_build->off_net_peers_end);
    if (!beg || end <= beg) return;
    const uint8_t lane = reliable ? 0u : 1u;
    for (auto* const* it = beg; it != end; ++it) {
        uint8_t* peer = *it;
        if (!peer) continue;
        const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (slot < 0) continue;
        if (target_slot >= 0) {
            if (slot != target_slot) continue;
        } else {
            if (slot == exclude_slot) continue;
        }
        void* conn = *reinterpret_cast<void**>(peer);
        if (!conn) continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!vtable) continue;
        auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
        if (send_fn) send_fn(conn, lane, data, len);
    }
}

// Unified FNV1a-32 site identity hash shared identically by World* load AND SerializeSave!
uint32_t hash_site_identity(const char* name_ptr, size_t name_len, uint64_t site_uid) {
    uint32_t h = 2166136261u;
    if (name_ptr && name_len > 0u && name_len < 256u) {
        for (size_t i = 0; i < name_len; ++i) {
            h ^= static_cast<uint8_t>(name_ptr[i]);
            h *= 16777619u;
        }
    }
    for (int b = 0; b < 8; ++b) {
        h ^= static_cast<uint8_t>((site_uid >> (b * 8)) & 0xFFu);
        h *= 16777619u;
    }
    return (h != 0u) ? h : 0x44545646u;
}

// Derive exact per-site hash directly from World* on world load (World+0x5B60 + World::computeSiteSignature).
uint32_t compute_world_site_hash(void* world) {
    if (!world) return 0u;
    if (g_build->off_world_site_dir == 0u) return 0x44545646u;
    const auto* w = static_cast<const uint8_t*>(world);
    const char* name_ptr = *reinterpret_cast<const char* const*>(w + g_build->off_world_site_dir);
    const size_t name_len = *reinterpret_cast<const size_t*>(w + g_build->off_world_site_dir + 8u);
    const uint64_t site_uid = g_world_compute_site_sig ? g_world_compute_site_sig(world) : 0ull;
    return hash_site_identity(name_ptr, name_len, site_uid);
}

// Derive per-site hash from Dirt Town's SaveData (+0x00 MinGW std::string site dir, +0x20 uint64 site signature)
uint32_t extract_save_site_hash(const uint8_t* save_data) {
    if (!save_data) return 0u;
    const char* name_ptr = *reinterpret_cast<const char* const*>(save_data + 0x00u);
    const size_t name_len = *reinterpret_cast<const size_t*>(save_data + 0x08u);
    const uint64_t site_uid = *reinterpret_cast<const uint64_t*>(save_data + 0x20u);
    return hash_site_identity(name_ptr, name_len, site_uid);
}

bool build_sidecar_paths(uint32_t site_hash, char* out_main, char* out_tmp, char* out_bak, size_t cap) {
    if (!g_settings_dir) return false;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0u) return false;
    size_t n = sp->length < (cap - 48u) ? sp->length : (cap - 48u);
    for (size_t i = 0; i < n; ++i) out_main[i] = sp->data[i];
    out_main[n] = '\0';
    cstr_append(out_main, cap, "/dt_vf_");
    append_hex32(out_main, cap, site_hash);
    out_tmp[0] = '\0';
    out_bak[0] = '\0';
    cstr_append(out_tmp, cap, out_main);
    cstr_append(out_bak, cap, out_main);
    cstr_append(out_main, cap, ".vfsave");
    cstr_append(out_tmp, cap, ".vfsave.tmp");
    cstr_append(out_bak, cap, ".vfsave.bak");
    return true;
}

bool save_sidecar_to_disk(uint32_t site_hash) {
    if (site_hash == 0u) return false;
    if (!g_sdl_save_file_slot || !*g_sdl_save_file_slot || !g_sdl_rename_path_slot || !*g_sdl_rename_path_slot)
        return false;
    if (!build_sidecar_paths(site_hash, g_path_tmp0, g_path_tmp1, g_path_tmp2, sizeof(g_path_tmp0)))
        return false;

    g_vf.export_save_snapshot(site_hash, g_save_snap);
    const size_t bytes = dt_vf::serialize_vf_save(g_save_snap, g_save_io_buf, sizeof(g_save_io_buf));
    if (bytes == 0u) return false;
    if (!(*g_sdl_save_file_slot)(g_path_tmp1, g_save_io_buf, bytes)) return false;
    // Rotate previous save to .bak before atomic rename over .vfsave
    (*g_sdl_rename_path_slot)(g_path_tmp0, g_path_tmp2);
    const bool ok = (*g_sdl_rename_path_slot)(g_path_tmp1, g_path_tmp0);
    if (ok && g_api && g_api->log) {
        g_api->log(DT_LOG_INFO, kLogTag, "Saved vanilla-isolated vehicle sidecar snapshot");
    }
    return ok;
}

bool load_sidecar_from_disk(uint32_t site_hash) {
    if (site_hash == 0u) return false;
    if (!g_sdl_load_file_slot || !*g_sdl_load_file_slot || !g_sdl_free_slot || !*g_sdl_free_slot)
        return false;
    if (!build_sidecar_paths(site_hash, g_path_tmp0, g_path_tmp1, g_path_tmp2, sizeof(g_path_tmp0)))
        return false;

    auto try_file = [&](const char* path) -> bool {
        size_t len = 0u;
        auto* raw = static_cast<uint8_t*>((*g_sdl_load_file_slot)(path, &len));
        if (!raw) return false;
        const bool ok = dt_vf::deserialize_vf_save(raw, len, site_hash, g_save_snap);
        (*g_sdl_free_slot)(raw);
        if (ok) {
            g_vf.import_save_snapshot(g_save_snap, live_terrain_cb, g_active_world);
        }
        return ok;
    };
    return try_file(g_path_tmp0) || try_file(g_path_tmp2);
}

// ============================================================================
// Jolt StaticCompoundShape Construction & Live Transform Sync (ObjectLayer 2 & 8)
// ============================================================================
void jph_release_shape(void* shape) {
    if (!shape) return;
    auto* rc = reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(shape) + 8);
    if (__atomic_sub_fetch(rc, 1, __ATOMIC_ACQ_REL) == 0) {
        auto** vtbl = *reinterpret_cast<void***>(shape);
        reinterpret_cast<void(WIN_ABI*)(void*)>(vtbl[1])(shape);
    }
}

inline void* world_physics(void* world) {
    return world ? (static_cast<uint8_t*>(world) + g_build->off_world_physics) : nullptr;
}

void destroy_jolt_bodies_cb(uint32_t solid_id, uint32_t walk_id, void* jolt_world_ptr, void*) {
    if (!jolt_world_ptr || jolt_world_ptr != g_active_world || !g_phys_destroy_body) return;
    void* physics = world_physics(jolt_world_ptr);
    if (!physics) return;
    if (solid_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, solid_id);
    if (walk_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, walk_id);
}

void* create_jolt_compound_shape(const dt_vf::DtJoltChildShapeDesc* descs, uint32_t count) {
    if (!descs || count == 0u || !g_phys_add_compound_child || !g_jph_shape_create || !g_jph_static_compound_vtable)
        return nullptr;

    struct alignas(16) CompoundBuf { uint8_t data[0x60]; } css{};
    *reinterpret_cast<uint64_t*>(css.data + 0x00) = g_jph_static_compound_vtable;
    for (uint32_t i = 0; i < count; ++i) {
        g_phys_add_compound_child(css.data, &descs[i]);
    }
    DtShapeResult res{};
    g_jph_shape_create(&res, css.data);
    void* out_shape = nullptr;
    if (res.state != 2u && res.shape) {
        out_shape = res.shape;
    } else if (res.state == 2u && g_jph_shape_sub_dtor) {
        // Release Jolt error string cleanly on failed shape creation
        g_jph_shape_sub_dtor(&res);
    }

    const uint64_t sub_cnt = *reinterpret_cast<const uint64_t*>(css.data + 0x40);
    auto* sub_arr = *reinterpret_cast<uint8_t* const*>(css.data + 0x50);
    if (sub_arr) {
        for (uint64_t i = 0; i < sub_cnt; ++i) {
            uint8_t* ss = sub_arr + i * 0x40u;
            void* s_settings = *reinterpret_cast<void**>(ss + 0x00);
            void* s_shape = *reinterpret_cast<void**>(ss + 0x08);
            if (s_shape) jph_release_shape(s_shape);
            if (s_settings) {
                auto* rc = reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(s_settings) + 8);
                if (__atomic_sub_fetch(rc, 1, __ATOMIC_ACQ_REL) == 0) {
                    auto** vtbl = *reinterpret_cast<void***>(s_settings);
                    reinterpret_cast<void(WIN_ABI*)(void*)>(vtbl[3])(s_settings);
                }
            }
        }
        if (g_jph_free_slot && *g_jph_free_slot) (*g_jph_free_slot)(sub_arr);
    }
    if (g_jph_compound_base_vtable && g_jph_shape_sub_dtor) {
        *reinterpret_cast<uint64_t*>(css.data + 0x00) = g_jph_compound_base_vtable;
        g_jph_shape_sub_dtor(css.data + 0x18);
    }
    return out_shape;
}

uint32_t spawn_jolt_kinematic_body(void* physics, void* shape, const dt_vf::Vec3d& pos,
                                   const dt_vf::Quat& rot, uint16_t object_layer, float mass_kg) {
    if (!physics || !shape || !g_phys_add_body) return 0xFFFFFFFFu;
    struct alignas(16) BcsBuf { uint8_t data[0x110]; } bcs{};
    reinterpret_cast<double*>(bcs.data + 0x00)[0] = pos.x;
    reinterpret_cast<double*>(bcs.data + 0x00)[1] = pos.y;
    reinterpret_cast<double*>(bcs.data + 0x00)[2] = pos.z;
    reinterpret_cast<float*>(bcs.data + 0x20)[0] = rot.x;
    reinterpret_cast<float*>(bcs.data + 0x20)[1] = rot.y;
    reinterpret_cast<float*>(bcs.data + 0x20)[2] = rot.z;
    reinterpret_cast<float*>(bcs.data + 0x20)[3] = rot.w;
    *reinterpret_cast<uint16_t*>(bcs.data + 0x58) = object_layer; // 2=Solid+ChainRaycast, 8=WalkableDeck
    *reinterpret_cast<uint32_t*>(bcs.data + 0x68) = 0xFFFFFFFFu;
    *reinterpret_cast<uint32_t*>(bcs.data + 0x6C) = 0xFFFFFFFFu;
    *reinterpret_cast<uint64_t*>(bcs.data + 0x70) = 0x0000010000003F01ull; // Kinematic
    reinterpret_cast<float*>(bcs.data + 0x7C)[0] = 0.65f;
    reinterpret_cast<float*>(bcs.data + 0x7C)[1] = 0.05f;
    reinterpret_cast<float*>(bcs.data + 0x7C)[2] = 0.05f;
    reinterpret_cast<float*>(bcs.data + 0x7C)[3] = 0.05f;
    reinterpret_cast<float*>(bcs.data + 0x8C)[0] = 500.0f;
    reinterpret_cast<float*>(bcs.data + 0x8C)[1] = 47.12389f;
    *reinterpret_cast<uint64_t*>(bcs.data + 0x98) = 0x0000000800000028ull;
    bcs.data[0xA0] = 1u;
    *reinterpret_cast<float*>(bcs.data + 0xB0) = mass_kg;
    *reinterpret_cast<void**>(bcs.data + 0x108) = shape;
    __atomic_add_fetch(reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(shape) + 8), 1, __ATOMIC_RELAXED);

    const uint32_t bid = g_phys_add_body(physics, bcs.data, 0u);
    if (g_jph_bcs_dtor) g_jph_bcs_dtor(bcs.data);
    return bid;
}

void sync_all_jolt_bodies(void* world) {
    void* physics = world_physics(world);
    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || !physics || v.blueprint_idx >= g_vf.blueprint_count) {
            if (physics && v.jolt_world_ptr == world && g_phys_destroy_body) {
                if (v.jolt_solid_body_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, v.jolt_solid_body_id);
                if (v.jolt_walk_body_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, v.jolt_walk_body_id);
            }
            v.jolt_solid_body_id = 0xFFFFFFFFu;
            v.jolt_walk_body_id = 0xFFFFFFFFu;
            v.jolt_world_ptr = nullptr;
            continue;
        }
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue; // External plugins like QH-400 manage their own Jolt bodies

        double pos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
        float quat_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};

        if (v.jolt_solid_body_id == 0xFFFFFFFFu || v.jolt_world_ptr != world || v.jolt_shapes_dirty != 0u) {
            // Destroy previous bodies in this world cleanly before rebuilding shapes (Quick-Attach swap / world switch)
            if (v.jolt_world_ptr == world && g_phys_destroy_body) {
                if (v.jolt_solid_body_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, v.jolt_solid_body_id);
                if (v.jolt_walk_body_id != 0xFFFFFFFFu) g_phys_destroy_body(physics, v.jolt_walk_body_id);
            }
            v.jolt_solid_body_id = 0xFFFFFFFFu;
            v.jolt_walk_body_id = 0xFFFFFFFFu;
            v.jolt_world_ptr = world;
            v.jolt_shapes_dirty = 0u;

            const uint32_t sn = bp.collision.export_jolt_solid_shapes(v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle);
            void* solid_shape = create_jolt_compound_shape(g_shape_scratch, sn);
            if (solid_shape) {
                v.jolt_solid_body_id = spawn_jolt_kinematic_body(physics, solid_shape, v.pos, v.rot, 2u, v.undercarriage.mass_kg);
                jph_release_shape(solid_shape); // Release creator ref so Jolt owns shape lifetime cleanly!
            }
            const uint32_t wn = bp.collision.export_jolt_walkable_shapes(v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle);
            if (wn > 0u) {
                void* walk_shape = create_jolt_compound_shape(g_shape_scratch, wn);
                if (walk_shape) {
                    v.jolt_walk_body_id = spawn_jolt_kinematic_body(physics, walk_shape, v.pos, v.rot, 8u, v.undercarriage.mass_kg);
                    jph_release_shape(walk_shape);
                }
            }
        } else if (g_phys_set_body_xform) {
            g_phys_set_body_xform(physics, v.jolt_solid_body_id, pos_d, quat_f);
            if (v.jolt_walk_body_id != 0xFFFFFFFFu) {
                g_phys_set_body_xform(physics, v.jolt_walk_body_id, pos_d, quat_f);
            }
        }
    }
}

// ============================================================================
// Chain Hooks Integration (chainable alongside stock & qh400-helicopter!)
// ============================================================================
void set_cand_sso_name(DtPickCandidate& c, const char* s) {
    size_t len = 0;
    while (s && s[len] && len < 15) { c.name_buf[len] = s[len]; ++len; }
    c.name_buf[len] = '\0';
    c.name_ptr = c.name_buf;
    c.name_len = len;
}

void copy_pick_cand(DtPickCandidate& dst, const DtPickCandidate& src) {
    dst.jolt_body_id = src.jolt_body_id;
    for (int i = 0; i < 4; ++i) dst.world_pos[i] = src.world_pos[i];
    dst.obj_idx = src.obj_idx;
    dst.kind = src.kind;
    dst.rec_or_prop_idx = src.rec_or_prop_idx;
    dst.extra = src.extra;
    dst.name_len = src.name_len;
    if (src.name_ptr == src.name_buf) {
        size_t n = src.name_len < 15 ? src.name_len + 1 : 16;
        for (size_t i = 0; i < n; ++i) dst.name_buf[i] = src.name_buf[i];
        dst.name_ptr = dst.name_buf;
    } else {
        dst.name_ptr = src.name_ptr;
        for (int i = 0; i < 16; ++i) dst.name_buf[i] = src.name_buf[i];
    }
}

bool vec_push_cand(DtRawVec<DtPickCandidate>* vec, const DtPickCandidate& cand) {
    if (!vec) return false;
    if (vec->end < vec->cap) {
        copy_pick_cand(*vec->end, cand);
        ++vec->end;
        return true;
    }
    if (!g_exe_aligned_alloc || !g_exe_aligned_free) return false;
    const size_t old_n = static_cast<size_t>(vec->end - vec->begin);
    const size_t old_cap = static_cast<size_t>(vec->cap - vec->begin);
    const size_t new_cap = old_n > 0 ? old_n * 2u : 8u;
    auto* nb = static_cast<DtPickCandidate*>(g_exe_aligned_alloc(new_cap * sizeof(DtPickCandidate), 32u));
    if (!nb) return false;
    for (size_t i = 0; i < old_n; ++i) copy_pick_cand(nb[i], vec->begin[i]);
    copy_pick_cand(nb[old_n], cand);
    if (vec->begin) g_exe_aligned_free(vec->begin, old_cap * sizeof(DtPickCandidate), 32u);
    vec->begin = nb;
    vec->end = nb + old_n + 1u;
    vec->cap = nb + new_cap;
    return true;
}

DtRawVec<DtPickCandidate>* WIN_ABI hook_chain_gather(DtRawVec<DtPickCandidate>* out_vec, void* world) {
    auto orig = reinterpret_cast<ChainGatherFn>(g_orig_chain_gather);
    DtRawVec<DtPickCandidate>* res = orig ? orig(out_vec, world) : out_vec;
    if (!res) return res;

    for (uint32_t s = 0; s < dt_vf::kMaxActiveVehicles; ++s) {
        const auto& v = g_vf.vehicles[s];
        if (!v.active || v.jolt_solid_body_id == 0xFFFFFFFFu || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
        for (uint32_t h = 0; h < bp.hooks.hook_count; ++h) {
            dt_vf::Vec3d wp{}; dt_vf::Vec3 wn{}, vl{};
            dt_vf::compute_hook_world_pose(bp.hooks.hooks[h], v.pose, v.pos, basis, wp, wn, vl);
            DtPickCandidate cand{};
            cand.jolt_body_id = v.jolt_solid_body_id;
            cand.world_pos[0] = wp.x; cand.world_pos[1] = wp.y; cand.world_pos[2] = wp.z;
            cand.obj_idx = dt_vf::encode_vf_hook_marker(s, h);
            cand.kind = 1u;
            cand.rec_or_prop_idx = static_cast<int32_t>(h);
            set_cand_sso_name(cand, bp.hooks.hooks[h].label);
            vec_push_cand(res, cand);
        }
    }
    return res;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_endpoint_offset(void* world, const DtPickCandidate* cand, uint32_t mode, double out_pos[4]) {
    uint32_t slot = 0u, hook_i = 0u;
    if (cand && out_pos && dt_vf::decode_vf_hook_marker(cand->obj_idx, slot, hook_i) && slot < dt_vf::kMaxActiveVehicles) {
        const auto& v = g_vf.vehicles[slot];
        if (v.active && v.blueprint_idx < g_vf.blueprint_count) {
            const auto& bp = g_vf.blueprints[v.blueprint_idx];
            if (hook_i < bp.hooks.hook_count) {
                static constexpr float kModeOff[4] = {0.045f, 0.075f, 0.110f, 0.150f};
                const float off = (mode >= 1u && mode <= 4u) ? kModeOff[mode - 1u] : 0.060f;
                dt_vf::Vec3d wp{}; dt_vf::Vec3 wn{}, vl{};
                dt_vf::compute_hook_world_pose(bp.hooks.hooks[hook_i], v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), wp, wn, vl);
                out_pos[0] = wp.x + wn.x * off;
                out_pos[1] = wp.y + wn.y * off;
                out_pos[2] = wp.z + wn.z * off;
                out_pos[3] = 0.0;
                return 1u;
            }
        }
    }
    auto orig = reinterpret_cast<ChainEndpointOffsetFn>(g_orig_chain_endpoint_offset[Site]);
    return orig ? orig(world, cand, mode, out_pos) : 0u;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_validate(void* world, const uint8_t* tgt, DtPickCandidate* out_cand, float out_local[4]) {
    if (tgt && tgt[0] == 1u) {
        const int32_t obj_idx = *reinterpret_cast<const int32_t*>(tgt + 0x04);
        uint32_t slot = 0u, hook_i = 0u;
        if (dt_vf::decode_vf_hook_marker(obj_idx, slot, hook_i) && slot < dt_vf::kMaxActiveVehicles) {
            const auto& v = g_vf.vehicles[slot];
            if (v.active && v.jolt_solid_body_id != 0xFFFFFFFFu && v.blueprint_idx < g_vf.blueprint_count) {
                const auto& bp = g_vf.blueprints[v.blueprint_idx];
                if (hook_i < bp.hooks.hook_count) {
                    dt_vf::Vec3d wp{}; dt_vf::Vec3 wn{}, vl{};
                    dt_vf::compute_hook_world_pose(bp.hooks.hooks[hook_i], v.pose, v.pos, dt_vf::quat_to_mat3(v.rot), wp, wn, vl);
                    if (out_cand) {
                        out_cand->jolt_body_id = v.jolt_solid_body_id;
                        out_cand->world_pos[0] = wp.x; out_cand->world_pos[1] = wp.y; out_cand->world_pos[2] = wp.z; out_cand->world_pos[3] = 0.0;
                        out_cand->obj_idx = obj_idx;
                        out_cand->kind = 3u; // RigidBody binding
                        out_cand->rec_or_prop_idx = static_cast<int32_t>(hook_i);
                        set_cand_sso_name(*out_cand, bp.hooks.hooks[hook_i].label);
                        out_cand->extra = 0.0f;
                    }
                    if (out_local) {
                        out_local[0] = vl.x; out_local[1] = vl.y; out_local[2] = vl.z; out_local[3] = 0.0f;
                    }
                    return 1u;
                }
            }
        }
    }
    auto orig = reinterpret_cast<ChainValidateTargetFn>(g_orig_chain_validate[Site]);
    return orig ? orig(world, tgt, out_cand, out_local) : 0u;
}

void apply_live_chain_solver_forces(void* world) {
    // Reset per-frame peak tension & ring pull direction before scanning live solver chains
    for (uint32_t vi = 0; vi < dt_vf::kMaxActiveVehicles; ++vi) {
        auto& v = g_vf.vehicles[vi];
        if (!v.active) continue;
        if (!v.chain.winch_attached) {
            v.chain.last_tension_n = 0.0f;
            v.chain.sling_pull_local = {0.0f, -1.0f, 0.0f};
        }
    }
    if (!world || !g_phys_get_chain_solver) return;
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

    for (const uint8_t* ln = chains->begin; ln + 0x3A0u <= chains->end; ln += 0x3A0u) {
        const int32_t solver_id = *reinterpret_cast<const int32_t*>(ln + 0xCC);
        if (solver_id < 0 || static_cast<size_t>(solver_id) >= num_entries) continue;
        const uint8_t* se = entries_begin + static_cast<size_t>(solver_id) * entry_stride;
        const float rest_len = *reinterpret_cast<const float*>(se + 0x04);
        const auto* seg_begin = *reinterpret_cast<const double* const*>(se + 0x178);
        const auto* seg_end = *reinterpret_cast<const double* const*>(se + 0x180);
        double cur_len = 0.0;
        if (seg_begin && seg_end > seg_begin) {
            for (const double* p = seg_begin; p < seg_end; ++p) cur_len += *p;
        }
        const float stretch = static_cast<float>(cur_len - static_cast<double>(rest_len));
        if (stretch <= 0.002f) continue;
        const auto* nodes = reinterpret_cast<const DtRawVec<const uint8_t>*>(se + 0x100);
        if (!nodes->begin || nodes->end <= nodes->begin + 0x40u) continue;
        const size_t node_count = static_cast<size_t>(nodes->end - nodes->begin) / 0x40u;
        if (node_count < 2u) continue;

        for (int e = 0; e < 2; ++e) {
            const uint8_t* end = ln + static_cast<size_t>(e) * 0x60u;
            if (end[0x00] != 2u || end[0x08] != 3u) continue;
            const uint32_t body_id = *reinterpret_cast<const uint32_t*>(end + 0x30);
            for (uint32_t vi = 0; vi < dt_vf::kMaxActiveVehicles; ++vi) {
                auto& v = g_vf.vehicles[vi];
                if (!v.active || v.jolt_solid_body_id != body_id || body_id == 0xFFFFFFFFu) continue;
                const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
                const float* lp = reinterpret_cast<const float*>(end + 0x20);
                const dt_vf::Vec3 r_w = basis.mul({lp[0], lp[1], lp[2]});
                const dt_vf::Vec3d anchor_w = v.pos + r_w;
                const size_t adj_idx = (e == 0) ? 1u : (node_count - 2u);
                const double* adj_p = reinterpret_cast<const double*>(nodes->begin + adj_idx * 0x40u);
                const dt_vf::Vec3 seg{
                    static_cast<float>(adj_p[0] - anchor_w.x),
                    static_cast<float>(adj_p[1] - anchor_w.y),
                    static_cast<float>(adj_p[2] - anchor_w.z),
                };
                const float seg_len = dt_vf::length(seg);
                if (seg_len < 1e-4f) continue;
                const dt_vf::Vec3 dir = seg * (1.0f / seg_len);
                const dt_vf::Vec3 pt_vel = v.vel + dt_vf::cross(v.ang_vel, r_w);
                const float rel_v = dt_vf::dot(pt_vel, dir);
                const float tension = dt_vf::clampf(stretch * 42000.0f - rel_v * 950.0f, 0.0f, 75000.0f);
                const dt_vf::Vec3 f = dir * tension;
                v.chain.ext_force_world += f;
                v.chain.ext_torque_world += dt_vf::cross(r_w, f);
                if (tension > v.chain.last_tension_n) {
                    v.chain.last_tension_n = tension;
                    v.chain.sling_pull_local = basis.mul_transpose(dir);
                }
            }
        }
    }
}

void* find_local_avatar(void* world) {
    if (!world || g_build->off_world_walker_pool == 0u) return nullptr;
    const auto* w = static_cast<const uint8_t*>(world);
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(w + g_build->off_world_local_slot);
    void* avatar = nullptr;
    if (local_slot >= 0 && local_slot < 16) {
        const auto* slot_tbl = reinterpret_cast<const int32_t*>(w + g_build->off_world_slot_table);
        const int32_t idx = slot_tbl[local_slot];
        if (idx >= 0) {
            const auto* pool_beg = *reinterpret_cast<const uint8_t* const*>(w + g_build->off_world_walker_pool);
            const auto* pool_end = *reinterpret_cast<const uint8_t* const*>(w + g_build->off_world_walker_pool + 8u);
            if (pool_beg && pool_end > pool_beg) {
                const size_t stride = g_build->walker_stride;
                const size_t cnt = static_cast<size_t>(pool_end - pool_beg) / stride;
                if (static_cast<size_t>(idx) < cnt) {
                    avatar = const_cast<uint8_t*>(pool_beg + static_cast<size_t>(idx) * stride);
                }
            }
        }
    }
    if (!avatar) {
        avatar = *reinterpret_cast<void* const*>(w + g_build->off_world_first_walker);
    }
    return avatar;
}

bool is_local_avatar_on_foot(void* world) {
    if (!world) return true;
    const auto* w = static_cast<const uint8_t*>(world);
    void* avatar = find_local_avatar(world);
    if (!avatar) return false;
    // Mirror qh400-helicopter's is_world_player_on_foot(): require control_mode == 2
    // and active machine == avatar in addition to avatar->riding < 0.
    const int32_t mode = *reinterpret_cast<const int32_t*>(w + g_build->off_world_control_mode);
    if (mode != 2) return false;
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + g_build->off_world_active_machine);
    if (active_idx < 0) return false;
    auto* const m_begin = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines);
    auto* const m_end = *reinterpret_cast<void* const* const*>(w + g_build->off_world_machines + 8u);
    if (!m_begin || !m_end || m_end <= m_begin) return false;
    const size_t m_count = static_cast<size_t>(m_end - m_begin);
    if (static_cast<size_t>(active_idx) >= m_count || m_begin[active_idx] != avatar) return false;
    const int32_t riding = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_riding);
    return riding < 0;
}

void sync_avatar_to_world_pos(void* avatar, void* physics, float dt, double wx, double wy, double wz, float yaw_rad) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    const float sy = dt_vf::sinf_fast(yaw_rad);
    const float cy = dt_vf::cosf_fast(yaw_rad);
    xf.r0[0] = cy;   xf.r0[2] = sy;
    xf.r1[1] = 1.0f;
    xf.fwd[0] = sy;  xf.fwd[2] = -cy;
    xf.pos[0] = wx;  xf.pos[1] = wy;  xf.pos[2] = wz;  xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, dt, &xf);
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
    void* av = (g_local_driving_vf_builtin && world) ? find_local_avatar(world) : nullptr;
    int32_t* riding_ptr = av ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    int32_t* mode_ptr = (g_local_driving_vf_builtin && world)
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
    void* av = (g_local_driving_vf_builtin && world) ? find_local_avatar(world) : nullptr;
    int32_t* riding_ptr = av ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    int32_t* mode_ptr = (g_local_driving_vf_builtin && world)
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
    if (g_local_driving_vf_builtin && av) {
        suppress_local_walker_vis(av);
    }
    if (mode_ptr) *mode_ptr = saved_mode;
    if (riding_ptr) *riding_ptr = saved_riding;
}

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, DtSeatPoseOut* out) {
    if (g_local_driving_vf_builtin && machine && machine == g_vf_pose_machine_override && out) {
        const int32_t pslot = g_vf.local_player_slot;
        for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
            const auto& v = g_vf.vehicles[i];
            if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
            const auto& bp = g_vf.blueprints[v.blueprint_idx];
            if (bp.is_external_plugin) continue;
            const int32_t seat_idx = v.auth.find_player_seat(pslot);
            if (seat_idx < 0) continue;

            auto* raw = reinterpret_cast<uint8_t*>(out);
            for (size_t k = 0u; k < 0x3F8u; ++k) raw[k] = 0u;

            const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
            const dt_vf::Vec3 vr = basis.right() * -1.0f; // Dirt Town right = -X in +X-left canonical frame
            const dt_vf::Vec3 vu = basis.up();
            const dt_vf::Vec3 vf = basis.forward();
            out->r0[0]  = vr.x; out->r0[1]  = vr.y; out->r0[2]  = vr.z; out->r0[3]  = 0.0f;
            out->r1[0]  = vu.x; out->r1[1]  = vu.y; out->r1[2]  = vu.z; out->r1[3]  = 0.0f;
            out->fwd[0] = vf.x; out->fwd[1] = vf.y; out->fwd[2] = vf.z; out->fwd[3] = 0.0f;
            out->r3[3] = 1.0f;

            dt_vf::Vec3 local_seat{0.0f, 0.7f, 0.0f};
            if (static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count) {
                const auto& sd = bp.arrangement.seats[seat_idx];
                local_seat = (sd.parent_part_idx >= 0)
                    ? v.pose.point_in_vehicle_space(static_cast<uint32_t>(sd.parent_part_idx), sd.local_pos)
                    : sd.local_pos;
            }
            const dt_vf::Vec3d seat_w = v.pos + basis.mul(local_seat);
            out->seat_pos[0] = seat_w.x;
            out->seat_pos[1] = seat_w.y;
            out->seat_pos[2] = seat_w.z;
            out->seat_pos[3] = 1.0;

            dt_vf::Vec3 lh{ 0.30f, local_seat.y + 0.35f, local_seat.z + 0.35f};
            dt_vf::Vec3 rh{-0.30f, local_seat.y + 0.35f, local_seat.z + 0.35f};
            dt_vf::Vec3 lf{ 0.16f, local_seat.y - 0.25f, local_seat.z + 0.45f};
            dt_vf::Vec3 rf{-0.16f, local_seat.y - 0.25f, local_seat.z + 0.45f};

            if (dt_vf::cstr_eq(bp.id, "dt_buggy_maverick") && bp.arrangement.part_count > 3u) {
                // Steering wheel (part 3) rotates dynamically with steer angle
                lh = v.pose.point_in_vehicle_space(3u, { 0.165f, 0.0f, 0.0f});
                rh = v.pose.point_in_vehicle_space(3u, {-0.165f, 0.0f, 0.0f});
                lf = { 0.16f, 0.34f, 0.68f - dt_vf::clampf(v.controls.brake, 0.0f, 1.0f) * 0.04f};
                rf = {-0.16f, 0.34f, 0.68f + dt_vf::clampf(v.controls.throttle, 0.0f, 1.0f) * 0.05f};
            } else if (dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact") && bp.arrangement.part_count > 20u) {
                // Left/right joysticks (parts 16, 17) & floor pedals (parts 19, 20)
                lh = v.pose.point_in_vehicle_space(16u, {0.0f, 0.22f, 0.0f});
                rh = v.pose.point_in_vehicle_space(17u, {0.0f, 0.22f, 0.0f});
                lf = v.pose.point_in_vehicle_space(19u, {0.0f, 0.04f, 0.06f});
                rf = v.pose.point_in_vehicle_space(20u, {0.0f, 0.04f, 0.06f});
            }

            auto fill_ik = [&](DtIkTarget& ik, const dt_vf::Vec3& local_pt) {
                const dt_vf::Vec3d wp = v.pos + basis.mul(local_pt);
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
    }
    return g_orig_machine_get_seat_pose ? g_orig_machine_get_seat_pose(machine, out) : 0u;
}

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    void* av = (g_local_driving_vf_builtin && world) ? find_local_avatar(world) : nullptr;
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
    if (orig_vt && orig_vt != g_vf_machine_vtable) {
        if (g_vf_orig_machine_vtable != orig_vt) {
            for (size_t i = 0u; i < 64u; ++i) g_vf_machine_vtable[i] = orig_vt[i];
            g_orig_machine_get_seat_pose = reinterpret_cast<MachineGetSeatPoseFn>(orig_vt[kGetSeatPoseSlot]);
            g_vf_machine_vtable[kGetSeatPoseSlot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
            g_vf_orig_machine_vtable = orig_vt;
        }
        *reinterpret_cast<void***>(m0) = g_vf_machine_vtable;
        g_vf_pose_machine_override = m0;
    }

    if (orig) orig(world);

    g_vf_pose_machine_override = nullptr;
    if (orig_vt) *reinterpret_cast<void***>(m0) = orig_vt;
    *mode_ptr = saved_mode;
    *riding_ptr = saved_riding;
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    void* av = (g_local_driving_vf_builtin && world) ? find_local_avatar(world) : nullptr;
    g_local_avatar_ptr = av;
    g_local_avatar_jolt_id = av
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    g_in_local_vf_avatar_step = (av != nullptr && g_local_driving_vf_builtin);
    if (orig) orig(world);
    g_in_local_vf_avatar_step = false;
    g_local_avatar_ptr = nullptr;
    g_local_avatar_jolt_id = 0xFFFFFFFFu;
}

void WIN_ABI hook_walker_step(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_local_driving_vf_builtin && avatar && (avatar == g_current_local_avatar || (g_in_local_vf_avatar_step && avatar == g_local_avatar_ptr))) {
        return;
    }
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_step);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_walker_local1(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_local_driving_vf_builtin && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local1);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_walker_local2(void* avatar, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (g_local_driving_vf_builtin && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local2);
    if (orig) orig(avatar, a2, a3, a4);
}

void WIN_ABI hook_avatar_jolt_active(void* physics, uint32_t body_id, uint8_t active) {
    if (g_in_local_vf_avatar_step && body_id == g_local_avatar_jolt_id && body_id != 0xFFFFFFFFu) {
        active = 0u;
    }
    auto orig = reinterpret_cast<JoltSetActiveFn>(g_orig_avatar_jolt_active);
    if (orig) orig(physics, body_id, active);
}

// Mask driving keys from stock on-foot walker while seated in a built-in VF vehicle (chainable with qh400!).
const bool* WIN_ABI hook_sdl_get_kbd_state(int* numkeys) {
    auto orig = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int count = 0;
    const bool* raw = orig ? orig(&count) : nullptr;
    if (numkeys) *numkeys = count;
    if (!raw || !g_local_driving_vf_builtin || count <= 0) return raw;
    const int copy_n = (count > 512) ? 512 : count;
    for (int i = 0; i < copy_n; ++i) g_masked_kbd[i] = raw[i];
    static constexpr int kMaskedScancodes[] = {
        4 /*A*/, 6 /*C*/, 7 /*D*/, 9 /*F*/, 10 /*G*/, 12 /*I*/, 13 /*J*/, 14 /*K*/, 15 /*L*/, 16 /*M*/,
        17 /*N*/, 18 /*O*/, 19 /*P*/, 20 /*Q*/, 21 /*R*/, 22 /*S*/, 23 /*T*/, 25 /*V*/, 26 /*W*/,
        30 /*1*/, 31 /*2*/, 32 /*3*/, 44 /*Space*/, 54 /*Comma*/, 55 /*Period*/,
        79 /*Right*/, 80 /*Left*/, 81 /*Down*/, 82 /*Up*/, 225 /*LShift*/,
    };
    for (int sc : kMaskedScancodes) {
        if (sc < copy_n) g_masked_kbd[sc] = false;
    }
    return g_masked_kbd;
}

bool ui_or_menu_captures_keyboard() {
    if (g_menu_open_flag && *g_menu_open_flag != 0u) return true;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io && io[0xCAu] != 0u) return true; // ImGuiIO::WantCaptureKeyboard
    }
    return false;
}

void sync_seated_avatar_frame(void* world, float dt) {
    if (!world) {
        g_current_local_avatar = nullptr;
        return;
    }
    void* avatar = find_local_avatar(world);
    g_current_local_avatar = avatar;
    if (!avatar) return;
    const int32_t pslot = g_vf.local_player_slot;
    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const int32_t seat_idx = v.auth.find_player_seat(pslot);
        if (seat_idx < 0) continue;
        void* physics = world_physics(world);
        if (physics) {
            const uint32_t av_jolt = *reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(avatar) + g_build->off_avatar_jolt_body);
            if (av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, av_jolt, 0u);
            }
            dt_vf::Vec3 local_seat{0.0f, 0.7f, 0.0f};
            if (static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count) {
                const auto& sd = bp.arrangement.seats[seat_idx];
                local_seat = (sd.parent_part_idx >= 0)
                    ? v.pose.point_in_vehicle_space(static_cast<uint32_t>(sd.parent_part_idx), sd.local_pos)
                    : sd.local_pos;
            }
            const dt_vf::Vec3d seat_w = v.pos + dt_vf::quat_to_mat3(v.rot).mul(local_seat);
            sync_avatar_to_world_pos(avatar, physics, dt, seat_w.x, seat_w.y, seat_w.z, -v.yaw);
        }
        return;
    }
}

void poll_local_vehicle_controls(void* world, DtCamera* camera) {
    if (!world) {
        g_local_driving_vf_builtin = false;
        g_current_local_avatar = nullptr;
        return;
    }
    const int32_t pslot = g_vf.local_player_slot;
    void* avatar = find_local_avatar(world);
    g_current_local_avatar = avatar;
    void* physics = world_physics(world);
    const uint32_t av_jolt = avatar
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    dt_vf::Vec3d av_pos = g_last_cam_pos;
    bool has_av_pos = false;
    if (avatar) {
        const auto* p = reinterpret_cast<const double*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_pos);
        if (dt_vf::isfinite_d(p[0]) && dt_vf::isfinite_d(p[1]) && dt_vf::isfinite_d(p[2])) {
            av_pos = {p[0], p[1], p[2]};
            has_av_pos = true;
        }
    }

    // Locate any built-in framework vehicle currently occupied by local player
    int32_t driven_slot = -1;
    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (g_vf.blueprints[v.blueprint_idx].is_external_plugin) continue;
        if (v.auth.find_player_seat(pslot) >= 0) {
            driven_slot = static_cast<int32_t>(i);
            break;
        }
    }

    auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int kcount = 0;
    const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
    auto sc_down = [&](int sc) -> bool {
        return (kbd != nullptr && sc >= 0 && sc < kcount) ? kbd[sc] : false;
    };

    const bool suppressed = ui_or_menu_captures_keyboard() || (kbd == nullptr);
    if (suppressed) {
        g_key_e_was_down = false;
        g_key_q_was_down = false;
        g_key_c_was_down = false;
        g_key_o_was_down = false;
        g_key_p_was_down = false;
        g_key_k_was_down = false;
        g_key_n_was_down = false;
        g_key_j_was_down = false;
        g_key_i_was_down = false;
        g_key_l_was_down = false;
        g_key_m_was_down = false;
        g_key_shift_was_down = false;
        g_key_1_was_down = false;
        g_key_2_was_down = false;
        g_key_3_was_down = false;
        g_key_spc_was_down = false;
        if (driven_slot >= 0) {
            auto& v = g_vf.vehicles[driven_slot];
            if (v.auth.driver_slot == pslot) v.controls = dt_vf::DriveControls{};
        }
        const bool was_driving = g_local_driving_vf_builtin;
    g_local_driving_vf_builtin = (driven_slot >= 0);
    if (was_driving && !g_local_driving_vf_builtin && avatar && physics && av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
        g_jolt_set_active(physics, av_jolt, 1u);
    }
        return;
    }

    const bool e_down = sc_down(8 /* SDL_SCANCODE_E */);
    const bool e_pressed = e_down && !g_key_e_was_down;
    g_key_e_was_down = e_down;

    if (e_pressed) {
        if (driven_slot >= 0) {
            const auto& exiting_v = g_vf.vehicles[driven_slot];
            const auto& exiting_bp = g_vf.blueprints[exiting_v.blueprint_idx];
            const int32_t prev_seat = exiting_v.auth.find_player_seat(pslot);
            dt_vf::Vec3 local_exit{1.45f, 0.15f, 0.0f};
            if (prev_seat >= 0 && static_cast<uint32_t>(prev_seat) < exiting_bp.arrangement.seat_count) {
                local_exit = exiting_bp.arrangement.seats[prev_seat].exit_offset;
            }
            dt_vf::Vec3d exit_w = exiting_v.pos + dt_vf::quat_to_mat3(exiting_v.rot).mul(local_exit);
            const float gy = live_terrain_cb(exit_w.x, exit_w.z, static_cast<float>(exit_w.y) + 4.0f, world);
            if (dt_vf::isfinite_f(gy) && exit_w.y < static_cast<double>(gy) + 0.15) {
                exit_w.y = static_cast<double>(gy) + 0.15;
            }
            const float exit_yaw = exiting_v.yaw;
            g_vf.exit_seat(exiting_v.instance_uid, pslot, true);
            if (avatar && physics) {
                sync_avatar_to_world_pos(avatar, physics, 1.0f / 60.0f, exit_w.x, exit_w.y, exit_w.z, -exit_yaw);
                if (av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, av_jolt, 1u);
                }
            }
            driven_slot = -1;
            g_active_camera_idx = 0u;
        } else if (is_local_avatar_on_foot(world)) {
            // Board nearest built-in framework vehicle whose TriggerZone encloses avatar or camera position
            for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
                const auto& v = g_vf.vehicles[i];
                if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
                const auto& bp = g_vf.blueprints[v.blueprint_idx];
                if (bp.is_external_plugin) continue;
                const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
                const bool in_zone = (has_av_pos && dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, av_pos))
                    || dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, g_last_cam_pos);
                if (in_zone) {
                    const int32_t seat_idx = g_vf.enter_seat_ex(v.instance_uid, pslot, -1, true);
                    if (seat_idx >= 0) {
                        driven_slot = static_cast<int32_t>(i);
                        g_active_camera_idx = 0u;
                        g_cab_door_open_target = false;
                        if (avatar && physics) {
                            if (av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
                                g_jolt_set_active(physics, av_jolt, 0u);
                            }
                            dt_vf::Vec3 local_seat{0.0f, 0.7f, 0.0f};
                            if (static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count) {
                                const auto& sd = bp.arrangement.seats[seat_idx];
                                local_seat = (sd.parent_part_idx >= 0)
                                    ? v.pose.point_in_vehicle_space(static_cast<uint32_t>(sd.parent_part_idx), sd.local_pos)
                                    : sd.local_pos;
                            }
                            const dt_vf::Vec3d seat_w = v.pos + basis.mul(local_seat);
                            sync_avatar_to_world_pos(avatar, physics, 1.0f / 60.0f, seat_w.x, seat_w.y, seat_w.z, -v.yaw);
                        }
                        break;
                    }
                }
            }
        }
    }

    const bool q_down = sc_down(20 /* SDL_SCANCODE_Q */);
    const bool q_pressed = q_down && !g_key_q_was_down;
    g_key_q_was_down = q_down;

    const bool c_down = sc_down(6 /* SDL_SCANCODE_C */) || sc_down(25 /* SDL_SCANCODE_V */);
    const bool c_pressed = c_down && !g_key_c_was_down;
    g_key_c_was_down = c_down;

    const bool o_down = sc_down(18 /* SDL_SCANCODE_O */);
    const bool o_pressed = o_down && !g_key_o_was_down;
    g_key_o_was_down = o_down;

    const bool p_down = sc_down(19 /* SDL_SCANCODE_P */);
    const bool p_pressed = p_down && !g_key_p_was_down;
    g_key_p_was_down = p_down;

    const bool k_down = sc_down(14 /* SDL_SCANCODE_K */);
    const bool k_pressed = k_down && !g_key_k_was_down;
    g_key_k_was_down = k_down;

    const bool n_down = sc_down(17 /* SDL_SCANCODE_N */);
    const bool n_pressed = n_down && !g_key_n_was_down;
    g_key_n_was_down = n_down;

    const bool j_down = sc_down(13 /* SDL_SCANCODE_J */);
    const bool j_pressed = j_down && !g_key_j_was_down;
    g_key_j_was_down = j_down;

    const bool i_down = sc_down(12 /* SDL_SCANCODE_I */);
    const bool i_pressed = i_down && !g_key_i_was_down;
    g_key_i_was_down = i_down;

    const bool l_down = sc_down(15 /* SDL_SCANCODE_L */);
    const bool l_pressed = l_down && !g_key_l_was_down;
    g_key_l_was_down = l_down;

    const bool m_down = sc_down(16 /* SDL_SCANCODE_M */);
    const bool m_pressed = m_down && !g_key_m_was_down;
    g_key_m_was_down = m_down;

    const bool sh_down = sc_down(225 /* SDL_SCANCODE_LSHIFT */);
    const bool sh_pressed = sh_down && !g_key_shift_was_down;
    g_key_shift_was_down = sh_down;

    const bool k1_down = sc_down(30 /* 1 */);
    const bool k1_pressed = k1_down && !g_key_1_was_down;
    g_key_1_was_down = k1_down;

    const bool k2_down = sc_down(31 /* 2 */);
    const bool k2_pressed = k2_down && !g_key_2_was_down;
    g_key_2_was_down = k2_down;

    const bool k3_down = sc_down(32 /* 3 */);
    const bool k3_pressed = k3_down && !g_key_3_was_down;
    g_key_3_was_down = k3_down;

    const bool spc_down = sc_down(44 /* Space */);
    const bool spc_pressed = spc_down && !g_key_spc_was_down;
    g_key_spc_was_down = spc_down;

    const bool was_driving = g_local_driving_vf_builtin;
    g_local_driving_vf_builtin = (driven_slot >= 0);
    if (was_driving && !g_local_driving_vf_builtin && avatar && physics && av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
        g_jolt_set_active(physics, av_jolt, 1u);
    }
    if (driven_slot >= 0) {
        auto& v = g_vf.vehicles[driven_slot];
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        const bool is_skid = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
        if (c_pressed && bp.arrangement.camera_count > 1u) {
            g_active_camera_idx = (g_active_camera_idx + 1u) % bp.arrangement.camera_count;
        }
        if (o_pressed && bp.anim_rig.actuator_count > 2u) {
            g_cab_door_open_target = !g_cab_door_open_target;
            v.op.door_open_target = g_cab_door_open_target ? 1u : 0u;
            v.sfx_oneshot_mask |= g_cab_door_open_target ? dt_vf::kSfxEvtDoorOpen : dt_vf::kSfxEvtDoorClose;
        }
        if (v.auth.driver_slot == pslot) {
            if (p_pressed) g_vf.cycle_tyre_pressure(v.instance_uid);
            if (l_pressed) {
                v.op.light_mode = static_cast<uint8_t>((v.op.light_mode + 1u) % 3u);
                v.light_mode = v.op.light_mode;
            }
            if (m_pressed) v.sfx_oneshot_mask |= dt_vf::kSfxEvtHorn;
            v.op.horn_active = m_down ? 1u : 0u;
            if (spc_pressed) v.sfx_oneshot_mask |= dt_vf::kSfxEvtHandbrake;

            if (is_skid) {
                if (k1_pressed) g_vf.set_speed_range(v.instance_uid, 0u);
                if (k2_pressed) g_vf.set_speed_range(v.instance_uid, 1u);
                if (k3_pressed) g_vf.set_speed_range(v.instance_uid, 2u);
                if (sh_pressed) g_vf.set_speed_range(v.instance_uid, static_cast<uint8_t>((v.op.speed_range_idx + 1u) % 3u));
                if (k_pressed) {
                    v.op.lap_bar_up_target = v.op.lap_bar_up_target ? 0u : 1u;
                    v.sfx_oneshot_mask |= dt_vf::kSfxEvtLapBarLatch;
                }
                if (n_pressed) v.op.boom_float = v.op.boom_float ? 0u : 1u;
                if (j_pressed) v.op.auto_level = v.op.auto_level ? 0u : 1u;
                if (i_pressed) v.op.wiper_mode = static_cast<uint8_t>((v.op.wiper_mode + 1u) % 3u);
                g_cab_door_open_target = (v.op.door_open_target != 0u);
            }

            const bool w = sc_down(26 /* W */);
            const bool s = sc_down(22 /* S */);
            const bool a = sc_down(4 /* A */);
            const bool d = sc_down(7 /* D */);
            const bool boom_up   = sc_down(21 /* R */) || sc_down(81 /* Down */);
            const bool boom_down = sc_down(9  /* F */) || sc_down(82 /* Up */);
            const bool bkt_dump  = sc_down(23 /* T */) || sc_down(79 /* Right */);
            const bool bkt_curl  = sc_down(10 /* G */) || sc_down(80 /* Left */);
            const bool grade_dn  = sc_down(54 /* Comma */);
            const bool grade_up  = sc_down(55 /* Period */);

            v.controls.reverse_gear = (s && !w && v.current_speed_mps < 1.5f) ? 1u : 0u;
            v.controls.low_range = (is_skid && v.op.speed_range_idx == 0u) ? 1u : 0u;
            v.controls.throttle = w ? 1.0f : (v.controls.reverse_gear ? 0.85f : 0.0f);
            v.controls.brake = (s && !v.controls.reverse_gear) ? 1.0f : 0.0f;
            // Canonical right-handed frame (+X left, +Y up, +Z forward): A = +1 (left, +Y yaw), D = -1 (right, -Y yaw)
            v.controls.steer = (a ? 1.0f : 0.0f) - (d ? 1.0f : 0.0f);
            v.controls.handbrake = spc_down ? 1.0f : 0.0f;
            v.controls.actuator_cmd[0] = (boom_up ? 1.0f : 0.0f) - (boom_down ? 1.0f : 0.0f);
            float bkt_cmd = (bkt_dump ? 1.0f : 0.0f) - (bkt_curl ? 1.0f : 0.0f);
            if (grade_dn) bkt_cmd += 0.45f;
            if (grade_up) bkt_cmd -= 0.45f;
            v.controls.actuator_cmd[1] = dt_vf::clampf(bkt_cmd, -1.0f, 1.0f);
            if (bp.anim_rig.actuator_count > 2u) {
                const float goal = g_cab_door_open_target ? bp.anim_rig.actuators[2].max_val : bp.anim_rig.actuators[2].min_val;
                const float err = goal - v.anim.actuator_val[2];
                v.controls.actuator_cmd[2] = (dt_vf::absf(err) > 0.02f) ? (err > 0.0f ? 1.0f : -1.0f) : 0.0f;
            }

            if (q_pressed && bp.arrangement.exclusive_mask_count > 0u) {
                g_vf.cycle_owned_attachment(v.instance_uid, pslot, true);
            }
        }
        // Keep camera cleanly tracking built-in Skidsteer/Buggy (Chase / Cab / Cutting-Edge / Rear)
        if (camera && bp.arrangement.camera_count > 0u) {
            if (g_active_camera_idx >= bp.arrangement.camera_count) g_active_camera_idx = 0u;
            const auto& cam_def = bp.arrangement.cameras[g_active_camera_idx];
            v.cab_camera = (cam_def.is_cab != 0u);
            const dt_vf::Mat3 b = dt_vf::quat_to_mat3(v.rot);
            const bool is_chase = (!cam_def.is_cab && cam_def.chase_dist_m > 0.05f);
            const bool is_rear  = (!cam_def.is_cab && !is_chase);
            const dt_vf::Vec3 local_off = is_chase
                ? dt_vf::Vec3{0.0f, cam_def.chase_height_m, -cam_def.chase_dist_m}
                : v.pose.point_in_vehicle_space(static_cast<uint32_t>(cam_def.parent_part_idx), cam_def.local_pos);
            const dt_vf::Vec3 world_off = b.mul(local_off);
            camera->pos_x = v.pos.x + world_off.x;
            camera->pos_y = v.pos.y + world_off.y;
            camera->pos_z = v.pos.z + world_off.z;
            const dt_vf::Vec3 look_dir = is_rear ? (b.forward() * -1.0f) : b.forward();
            camera->yaw = dt_vf::atan2f_fast(look_dir.x, -look_dir.z);
            if (cam_def.fov_deg >= 45.0f && cam_def.fov_deg <= 110.0f) {
                camera->fov_y_deg = cam_def.fov_deg;
            }
        }
    }
}

bool cstr_contains(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) return false;
    for (size_t i = 0; haystack[i]; ++i) {
        size_t j = 0;
        while (needle[j] && haystack[i + j] == needle[j]) ++j;
        if (!needle[j]) return true;
    }
    return false;
}

void* load_file_from_dir(const char* base_dir, const char* rel_path, size_t* out_size) {
    if (!base_dir || !base_dir[0] || !rel_path || !rel_path[0]) return nullptr;
    if (!g_sdl_load_file_slot || !*g_sdl_load_file_slot) return nullptr;
    g_asset_path_tmp[0] = '\0';
    if (!cstr_append(g_asset_path_tmp, sizeof(g_asset_path_tmp), base_dir)) return nullptr;
    if (!cstr_append(g_asset_path_tmp, sizeof(g_asset_path_tmp), "\\")) return nullptr;
    for (size_t i = 0; rel_path[i]; ++i) {
        char ch[2] = {(rel_path[i] == '/') ? '\\' : rel_path[i], '\0'};
        if (!cstr_append(g_asset_path_tmp, sizeof(g_asset_path_tmp), ch)) return nullptr;
    }
    return (*g_sdl_load_file_slot)(g_asset_path_tmp, out_size);
}

void* load_mod_asset_file(const char* rel_path, size_t* out_size, void*) {
    if (!rel_path || !rel_path[0]) return nullptr;
    // Resolve standalone vehicle pack assets from their owning vehicle mod directory first!
    if (cstr_contains(rel_path, "skidsteer") && g_skidsteer_pack_dir[0] != '\0') {
        if (void* p = load_file_from_dir(g_skidsteer_pack_dir, rel_path, out_size)) return p;
    }
    if (cstr_contains(rel_path, "buggy") && g_buggy_pack_dir[0] != '\0') {
        if (void* p = load_file_from_dir(g_buggy_pack_dir, rel_path, out_size)) return p;
    }
    if (!g_api || !g_api->mod_dir || !g_api->mod_dir[0]) return nullptr;
    return load_file_from_dir(g_api->mod_dir, rel_path, out_size);
}

void free_mod_asset_file(void* ptr, void*) {
    if (ptr && g_sdl_free_slot && *g_sdl_free_slot) {
        (*g_sdl_free_slot)(ptr);
    }
}

float read_game_master_volume() {
    if (!g_get_settings) return dt_vf_audio::VehicleSfxMixer::kDefaultMasterVolume;
    const auto* settings = static_cast<const uint8_t*>(g_get_settings());
    if (!settings) return dt_vf_audio::VehicleSfxMixer::kDefaultMasterVolume;
    const float vol = *reinterpret_cast<const float*>(settings + g_build->off_settings_volume);
    if (!dt_vf::isfinite_f(vol)) return dt_vf_audio::VehicleSfxMixer::kDefaultMasterVolume;
    return dt_vf::clampf(vol, 0.0f, 1.5f);
}

void load_sfx_config_once() {
    if (g_sfx_cfg_loaded) return;
    g_sfx_cfg_loaded = true;
    if (!g_settings_dir || !g_sdl_load_file_slot || !*g_sdl_load_file_slot || !g_sdl_free_slot || !*g_sdl_free_slot) return;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0u || sp->length + 40u >= sizeof(g_path_tmp0)) return;
    for (size_t i = 0; i < sp->length; ++i) g_path_tmp0[i] = sp->data[i];
    g_path_tmp0[sp->length] = '\0';
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "/settings.vehicle_framework.toml");
    size_t sz = 0u;
    auto* raw = static_cast<const char*>((*g_sdl_load_file_slot)(g_path_tmp0, &sz));
    if (!raw || sz == 0u) {
        if (raw) (*g_sdl_free_slot)(const_cast<char*>(raw));
        return;
    }
    size_t pos = 0u;
    while (pos < sz) {
        size_t s = pos;
        while (pos < sz && raw[pos] != '\n' && raw[pos] != '\r') ++pos;
        size_t e = pos;
        while (pos < sz && (raw[pos] == '\n' || raw[pos] == '\r')) ++pos;
        while (s < e && (raw[s] == ' ' || raw[s] == '\t')) ++s;
        if (s >= e || raw[s] == '#') continue;
        auto parse_u32_key = [&](const char* key, uint32_t& out_v) -> bool {
            size_t k = 0u;
            while (key[k] && s + k < e && raw[s + k] == key[k]) ++k;
            if (key[k] != '\0') return false;
            size_t p = s + k;
            while (p < e && (raw[p] == ' ' || raw[p] == '\t')) ++p;
            if (p >= e || raw[p] != '=') return false;
            ++p;
            while (p < e && (raw[p] == ' ' || raw[p] == '\t')) ++p;
            if (p >= e || raw[p] < '0' || raw[p] > '9') return false;
            uint32_t v = 0u;
            while (p < e && raw[p] >= '0' && raw[p] <= '9') {
                v = v * 10u + static_cast<uint32_t>(raw[p] - '0');
                if (v > 1000u) v = 1000u;
                ++p;
            }
            out_v = v;
            return true;
        };
        uint32_t val = 0u;
        if (parse_u32_key("sfx_volume_pct", val)) {
            g_sfx_volume_pct = (val > 150u) ? 150u : val;
        } else if (parse_u32_key("sfx_muted", val)) {
            g_sfx_muted = (val != 0u);
        }
    }
    (*g_sdl_free_slot)(const_cast<char*>(raw));
}

void save_sfx_config() {
    if (!g_settings_dir || !g_sdl_save_file_slot || !*g_sdl_save_file_slot || !g_sdl_rename_path_slot || !*g_sdl_rename_path_slot) return;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0u || sp->length + 48u >= sizeof(g_path_tmp0)) return;
    for (size_t i = 0; i < sp->length; ++i) {
        g_path_tmp0[i] = sp->data[i];
        g_path_tmp1[i] = sp->data[i];
    }
    g_path_tmp0[sp->length] = '\0';
    g_path_tmp1[sp->length] = '\0';
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "/settings.vehicle_framework.toml");
    cstr_append(g_path_tmp1, sizeof(g_path_tmp1), "/settings.vehicle_framework.toml.tmp");
    g_sfx_toml_tmp[0] = '\0';
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "# Dirt Town Vehicle Framework SFX settings\nsfx_volume_pct = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_sfx_volume_pct > 150u ? 150u : g_sfx_volume_pct);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\nsfx_muted = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_sfx_muted ? 1u : 0u);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\n");
    size_t len = 0u;
    while (g_sfx_toml_tmp[len]) ++len;
    if ((*g_sdl_save_file_slot)(g_path_tmp1, g_sfx_toml_tmp, len)) {
        (*g_sdl_rename_path_slot)(g_path_tmp1, g_path_tmp0);
    }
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

void ensure_vf_sfx_stream() {
    if (g_sfx_audio_stream || g_sfx_audio_attempted || !g_sdl_open_audio || !g_sdl_resume_audio) return;
    g_sfx_audio_attempted = true;
    const SdlAudioSpec spec{0x8010u /* SDL_AUDIO_S16 */, 1, 48000};
    g_sfx_audio_stream = g_sdl_open_audio(0xFFFFFFFFu /* DEFAULT_PLAYBACK */, &spec, nullptr, nullptr);
    if (g_sfx_audio_stream) g_sdl_resume_audio(g_sfx_audio_stream);
}

void pump_vf_sfx(bool muted) {
    load_sfx_config_once();
    const float game_vol = read_game_master_volume();
    const uint32_t pct = (g_sfx_volume_pct > 150u) ? 150u : g_sfx_volume_pct;
    const float user_vol = static_cast<float>(pct) * 0.01f;
    g_vf_sfx.set_master_volume(game_vol * user_vol, muted || g_sfx_muted || g_window_minimized);
    if (g_vf_sfx.output_muted) {
        g_vf_sfx.stop_all();
        return;
    }

    g_vf_sfx.begin_frame_targets();
    bool any_non_ext = false;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;

        const bool is_skid  = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
        const bool is_buggy = dt_vf::cstr_eq(bp.id, "dt_buggy_maverick");
        if (!is_skid && !is_buggy) continue;
        any_non_ext = true;

        const dt_vf::Vec3 dv = v.pos - g_last_cam_pos;
        const float dist = dt_vf::length(dv);
        const bool in_cab = (v.auth.find_player_seat(g_vf.local_player_slot) >= 0) && v.cab_camera;
        const uint32_t ev = v.sfx_oneshot_mask;
        v.sfx_oneshot_mask = 0u;

        if (is_skid) {
            g_vf_sfx.ensure_skid_loaded();
            auto acc_skid = [&](dt_vf_audio::LoopChannel ch, dt_vf_audio::SkidSfxId id, float lvl, float pitch) {
                if (lvl <= 0.01f) return;
                const auto& desc = dt_vf::kSkidSteerSfxCues[id];
                const float att = dt_vf_audio::sfx_distance_atten(dist, desc.min_dist_m, desc.max_dist_m, in_cab);
                g_vf_sfx.accumulate_loop(ch, desc.gain * att * lvl, pitch);
            };
            const float boom_c = v.op.hydraulics_interlocked ? 0.0f : v.controls.actuator_cmd[0];
            const float tilt_c = v.op.hydraulics_interlocked ? 0.0f : v.controls.actuator_cmd[1];
            if (boom_c > 0.08f && !v.hyd_relief_active)  acc_skid(dt_vf_audio::LOOP_SKID_BOOM_UP, dt_vf_audio::SKID_HYD_BOOM_RAISE, dt_vf::absf(boom_c), 0.94f + 0.14f * v.anim.hydraulic_load_out);
            if (boom_c < -0.08f && !v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_BOOM_DN, dt_vf_audio::SKID_HYD_BOOM_LOWER, dt_vf::absf(boom_c), 0.96f);
            if (dt_vf::absf(tilt_c) > 0.08f && !v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_TILT, dt_vf_audio::SKID_HYD_BUCKET_TILT, dt_vf::absf(tilt_c), 0.95f + 0.12f * dt_vf::absf(tilt_c));
            if (v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_RELIEF, dt_vf_audio::SKID_HYD_RELIEF_STALL, 1.0f, 1.0f);
            if (v.last_tool_dig_load > 0.05f && v.current_speed_mps > 0.2f) {
                acc_skid(dt_vf_audio::LOOP_SKID_SCRAPE, dt_vf_audio::SKID_BUCKET_SCRAPE_DIRT,
                         dt_vf::clampf(v.last_tool_dig_load * dt_vf::clampf(v.current_speed_mps / 2.2f, 0.2f, 1.0f), 0.0f, 1.0f), 1.0f);
            }
            if (v.controls.reverse_gear && v.controls.throttle > 0.08f && !v.op.hydraulics_interlocked) {
                acc_skid(dt_vf_audio::LOOP_SKID_BACKUP, dt_vf_audio::SKID_BACKUP_ALARM, 1.0f, 1.0f);
            }
            if (ev & dt_vf::kSfxEvtBucketSlam)  g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_BUCKET_SLAM_GROUND, dist, in_cab);
            if (ev & dt_vf::kSfxEvtBucketClonk) g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_BUCKET_CLONK_STOP, dist, in_cab);
            if (ev & dt_vf::kSfxEvtQaLock)      g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_QA_LOCK, dist, in_cab);
            if (ev & dt_vf::kSfxEvtDoorOpen)    g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_DOOR_OPEN, dist, in_cab);
            if (ev & dt_vf::kSfxEvtDoorClose)   g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_DOOR_CLOSE, dist, in_cab);
            if (ev & dt_vf::kSfxEvtLapBarLatch) g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_LAP_BAR_LATCH, dist, in_cab);
            if (ev & dt_vf::kSfxEvtWiperSweep)  g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_WIPER_SWEEP, dist, in_cab);
            if (ev & dt_vf::kSfxEvtHorn)        g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_HORN, dist, in_cab);
            if (ev & dt_vf::kSfxEvtTyreDeflate) g_vf_sfx.trigger_skid_oneshot(dt_vf_audio::SKID_TYRE_DEFLATE, dist, in_cab);
        } else if (is_buggy) {
            g_vf_sfx.ensure_buggy_loaded();
            auto acc_buggy = [&](dt_vf_audio::LoopChannel ch, dt_vf_audio::BuggySfxId id, float lvl, float pitch) {
                if (lvl <= 0.01f) return;
                const auto& desc = dt_vf::kBuggySfxCues[id];
                const float att = dt_vf_audio::sfx_distance_atten(dist, desc.min_dist_m, desc.max_dist_m, in_cab);
                g_vf_sfx.accumulate_loop(ch, desc.gain * att * lvl, pitch);
            };
            const float slip = dt_vf::clampf(v.last_gravel_scrub * (0.4f + 0.6f * dt_vf::absf(v.controls.steer)), 0.0f, 1.0f);
            if (v.was_grounded && slip > 0.14f) {
                acc_buggy(dt_vf_audio::LOOP_BUGGY_GRAVEL, dt_vf_audio::BUGGY_SKID_GRAVEL, slip, 0.90f + 0.25f * slip);
                acc_buggy(dt_vf_audio::LOOP_BUGGY_DIRT, dt_vf_audio::BUGGY_SKID_DIRT, slip * 0.75f, 0.95f);
            }
            const float rpm_norm = dt_vf::clampf((v.current_rpm - bp.idle_rpm) / dt_vf::maxf(bp.redline_rpm - bp.idle_rpm, 500.0f), 0.0f, 1.0f);
            if (!v.engine_flooded && rpm_norm > 0.10f) {
                acc_buggy(dt_vf_audio::LOOP_BUGGY_FAN, dt_vf_audio::BUGGY_RADIATOR_FAN, 0.35f + 0.65f * rpm_norm, 0.85f + 0.40f * rpm_norm);
            }
            if (ev & dt_vf::kSfxEvtSuspCompress)  g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_SUSP_COMPRESS, dist, in_cab);
            if (ev & dt_vf::kSfxEvtSuspBottomOut) g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_SUSP_BOTTOM_OUT, dist, in_cab);
            if (ev & dt_vf::kSfxEvtSuspRebound)   g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_SUSP_REBOUND, dist, in_cab);
            if (ev & dt_vf::kSfxEvtTurboBov)      g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_TURBO_BOV, dist, in_cab);
            if (ev & dt_vf::kSfxEvtHandbrake)     g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_HANDBRAKE_CLICK, dist, in_cab);
            if (ev & dt_vf::kSfxEvtGearShift)     g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_GEAR_SHIFT, dist, in_cab);
            if (ev & dt_vf::kSfxEvtChassisImpact) g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_CHASSIS_IMPACT, dist, in_cab);
            if (ev & dt_vf::kSfxEvtHorn)          g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_HORN, dist, in_cab);
            if (ev & dt_vf::kSfxEvtTyreDeflate)   g_vf_sfx.trigger_buggy_oneshot(dt_vf_audio::BUGGY_TYRE_DEFLATE, dist, in_cab);
        }
    }

    if (!any_non_ext || !g_vf_sfx.has_active_output()) return;
    if (!g_sfx_audio_stream) ensure_vf_sfx_stream();
    if (!g_sfx_audio_stream || !g_sdl_get_audio_queued || !g_sdl_put_audio) return;
    int32_t queued = g_sdl_get_audio_queued(g_sfx_audio_stream);
    constexpr int32_t kTargetBytes = 4096 * 2; // ~85 ms buffer at 48 kHz mono S16
    for (int iter = 0; iter < 4 && queued < kTargetBytes; ++iter) {
        g_vf_sfx.render_pcm16(g_sfx_mix_buf, 1024u);
        g_sdl_put_audio(g_sfx_audio_stream, g_sfx_mix_buf, static_cast<int32_t>(sizeof(g_sfx_mix_buf)));
        queued += static_cast<int32_t>(sizeof(g_sfx_mix_buf));
    }
}

int32_t find_hoverable_builtin_vehicle() {
    if (!g_active_world || g_local_driving_vf_builtin || !is_local_avatar_on_foot(g_active_world)) return -1;
    void* avatar = find_local_avatar(g_active_world);
    dt_vf::Vec3d av_pos = g_last_cam_pos;
    bool has_av_pos = false;
    if (avatar) {
        const auto* p = reinterpret_cast<const double*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_pos);
        if (dt_vf::isfinite_d(p[0]) && dt_vf::isfinite_d(p[1]) && dt_vf::isfinite_d(p[2])) {
            av_pos = {p[0], p[1], p[2]};
            has_av_pos = true;
        }
    }
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
        if ((has_av_pos && dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, av_pos))
            || dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, g_last_cam_pos)) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void draw_forward_station_window();
void draw_trailer_vehicles_section(float width, float unit);
void draw_trailer_owned_attachments_section(float width, float unit);
void draw_trailer_shop_attachments_section(float width, float unit);
void draw_trailer_shop_machines_section(float width, float unit);
void on_mod_settings_ui(float row_height, void*);

// ============================================================================
// Core Game Hooks (All Chainable!)
// ============================================================================
void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    if (world != g_active_world) {
        g_active_net = nullptr;
        g_mp_sync_requested = false;
        g_local_driving_vf_builtin = false;
        __atomic_store_n(&g_pending_save_hash, 0u, __ATOMIC_RELEASE);
        g_vf_sfx.stop_all();
        g_vf.on_player_disconnected_or_reset(-1);
        g_active_world = world;
        g_active_site_hash = world ? compute_world_site_hash(world) : 0u;
        if (world) {
            g_vf.local_player_slot = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
            if (!dt_vf::is_valid_player_slot(g_vf.local_player_slot)) g_vf.local_player_slot = 0;
            // Only Host / Single-Player loads local sidecar; MP clients request snapshot from Host via 0xF7!
            if (g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
                load_sidecar_from_disk(g_active_site_hash);
            }
        }
    }

    // Drain any async SerializeSave notification strictly on the main thread (eliminates save-worker data race!).
    const uint32_t pending_save = __atomic_exchange_n(&g_pending_save_hash, 0u, __ATOMIC_ACQ_REL);
    if (pending_save != 0u && world != nullptr && g_vf.local_player_slot == 0) {
        g_active_site_hash = pending_save;
        save_sidecar_to_disk(g_active_site_hash);
    }

    if (world) {
        g_vf.local_player_slot = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
        if (!dt_vf::is_valid_player_slot(g_vf.local_player_slot)) g_vf.local_player_slot = 0;
        if (g_vf.local_player_slot != 0 && g_active_net != nullptr && !g_mp_sync_requested) {
            g_mp_sync_requested = true;
            g_vf.request_full_sync_from_host();
        }
    }
    if (camera) {
        g_last_cam_pos = {camera->pos_x, camera->pos_y, camera->pos_z};
        g_last_cam_yaw = camera->yaw;
    }
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    if (!paused && world) {
        poll_local_vehicle_controls(world, camera);
        apply_live_chain_solver_forces(world);
        g_vf.step_all(dt, live_terrain_cb, live_water_cb, world);
        if (g_local_driving_vf_builtin) {
            sync_seated_avatar_frame(world, dt);
        }
        sync_all_jolt_bodies(world);
        pump_vf_sfx(menu_open);
    } else {
        pump_vf_sfx(true);
    }
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (g_active_world) {
        const int32_t hover_slot = find_hoverable_builtin_vehicle();
        g_vf_renderer.draw_world_vehicles(renderer, cmd, view, g_vf, hover_slot);
        if (!g_logged_first_vf_render && g_vf_renderer.vehicles_drawn > 0u) {
            g_logged_first_vf_render = true;
            if (g_api && g_api->log) {
                g_api->log(DT_LOG_INFO, kLogTag,
                           "First live Vehicle Framework QH4M D3D12 frame rendered (HDR scene + normal_depth + TyreU)");
            }
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

template <size_t Site>
void WIN_ABI hook_imgui_render() {
    if (Site != 1u && g_active_world != nullptr) {
        // Sites 0/2/3 run on Title/Main Menu -> clean session reset (Host/SP saves only!)
        if (g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
            save_sidecar_to_disk(g_active_site_hash);
        }
        g_vf_sfx.stop_all();
        g_vf.on_player_disconnected_or_reset(-1);
        g_active_world = nullptr;
        g_active_net = nullptr;
        g_active_site_hash = 0u;
        g_mp_sync_requested = false;
        g_local_driving_vf_builtin = false;
        __atomic_store_n(&g_pending_save_hash, 0u, __ATOMIC_RELEASE);
    }
    if (Site == 1u && g_forward_station_open_frame && g_active_world != nullptr
        && !g_shop_injected_this_frame && g_build->shop_end_child_site == 0u) {
        draw_forward_station_window();
    }
    g_forward_station_open_frame = false;
    g_shop_injected_this_frame = false;
    g_shop_state_ptr = nullptr;
    auto orig = reinterpret_cast<ImGuiRenderFn>(g_orig_imgui_render[Site]);
    if (orig) orig();
}

void* WIN_ABI hook_serialize_save(const uint8_t* save_data, void* out_vec) {
    // Runs on Dirt Town's async std::thread save worker: ONLY publish the derived site hash atomically;
    // main thread drains & writes the isolated sidecar in hook_update_camera (zero data race, zero DIGSAVEG touch!).
    const uint32_t h = extract_save_site_hash(save_data);
    if (h != 0u) {
        __atomic_store_n(&g_pending_save_hash, h, __ATOMIC_RELEASE);
    }
    auto orig = reinterpret_cast<SerializeSaveFn>(g_orig_serialize_save);
    return orig ? orig(save_data, out_vec) : nullptr;
}

template <size_t Site>
void WIN_ABI hook_clear_hold_pairs(void* world, int32_t slot) {
    if (slot < 0) {
        g_active_net = nullptr;
        g_mp_sync_requested = false;
    }
    g_vf.on_player_disconnected_or_reset(slot);
    auto orig = reinterpret_cast<ClearHoldFn>(g_orig_clear_hold[Site]);
    if (orig) orig(world, slot);
}

int32_t WIN_ABI hook_forward_station_ui(void* ui_res, void* world, void* shop_state, uint8_t just_opened) {
    // Verified on Builds 27184849 (0x12F1760) & 27140130 (0x127EB80):
    //   arg 1 (rcx) = ui_resources, arg 2 (rdx) = World*, arg 3 (r8) = ShopUiState*, arg 4 (r9b) = just_opened.
    g_shop_state_ptr = shop_state;
    g_forward_station_open_frame = true;
    auto orig = reinterpret_cast<ForwardStationFn>(g_orig_forward_station);
    return orig ? orig(ui_res, world, shop_state, just_opened) : 0;
}

void WIN_ABI hook_shop_end_child() {
    // Runs right after stock ImGui::Dummy inside the scrollable "magnets" child window of ShopUI::draw.
    // Verified ShopUiState offsets (identical on Builds 27184849 & 27140130):
    //   +0x04 = board_tab (0=VEHICLES, 1=ATTACHMENTS, 2=TRAILERS)
    //   +0x80 = in_shop   (0=DISPATCH BOARD, 1=SHOP)
    //   +0x81 = shop_tab  (0=ATTACHMENTS, 1=MACHINES, 2=MATERIALS)
    //   +0xD0 = in_paint  (0=normal, 1=PAINT mode)
    if (g_forward_station_open_frame && g_shop_state_ptr && g_active_world != nullptr
        && g_ui_header && g_ui_available && g_ui_font_size
        && g_ui_draw_label && g_ui_paper_button && g_ui_same_line && g_ui_cursor && g_ui_set_cursor) {
        const auto* st = static_cast<const uint8_t*>(g_shop_state_ptr);
        const uint8_t board_tab = st[0x04u];
        const uint8_t in_shop = st[0x80u];
        const uint8_t shop_tab = st[0x81u];
        const uint8_t in_paint = st[0xD0u];
        g_shop_injected_this_frame = true;

        if (in_paint == 0u) {
            const float unit = g_ui_font_size();
            const float width = g_ui_available().x;
            if (in_shop == 0u) {
                if (board_tab == 0u) {
                    draw_trailer_vehicles_section(width, unit);
                } else if (board_tab == 1u) {
                    draw_trailer_owned_attachments_section(width, unit);
                }
            } else {
                if (shop_tab == 0u) {
                    draw_trailer_shop_attachments_section(width, unit);
                } else if (shop_tab == 1u) {
                    draw_trailer_shop_machines_section(width, unit);
                }
            }
        }
    }
    auto orig = reinterpret_cast<UiEndChildFn>(g_orig_shop_end_child);
    if (orig) orig();
}

template <size_t Site>
void WIN_ABI hook_net_recv_dispatch_call(uint8_t* net, uint8_t* world, uint8_t* peer, const StdVecU8* pkt) {
    g_active_net = net;
    if (peer && pkt && pkt->begin && pkt->end > pkt->begin) {
        const size_t len = static_cast<size_t>(pkt->end - pkt->begin);
        const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (g_vf.handle_net_packet(slot, pkt->begin, len)) {
            return; // Consumed 0xF3..0xF7 cleanly; never touches stock or 16p mod!
        }
    }
    auto orig = reinterpret_cast<NetRecvDispatchFn>(g_orig_net_recv[Site]);
    if (orig) orig(net, world, peer, pkt);
}

void WIN_ABI hook_destroy_gpu_device(void* dev) {
    if (g_active_world && g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
        save_sidecar_to_disk(g_active_site_hash);
    }
    g_vf_renderer.release_gpu_resources(dev);
    if (g_sfx_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_sfx_audio_stream);
        g_sfx_audio_stream = nullptr;
    }
    g_sfx_audio_attempted = false;
    g_vf_sfx.stop_all();
    g_vf.on_player_disconnected_or_reset(-1);
    g_active_world = nullptr;
    g_active_net = nullptr;
    g_active_site_hash = 0u;
    g_mp_sync_requested = false;
    g_local_driving_vf_builtin = false;
    __atomic_store_n(&g_pending_save_hash, 0u, __ATOMIC_RELEASE);
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_gpu);
    if (orig) orig(dev);
}

// ============================================================================
// Native Forward Station Trailer Board & Shop Sections (Inside "magnets" Child)
// ============================================================================
void draw_trailer_vehicles_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t shown = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (g_vf.blueprint_shows_in_trailer_vehicles(pslot, i)) ++shown;
    }
    if (shown == 0u) return;

    const float row_h = unit * 2.05f;
    g_ui_header("CUSTOM VEHICLES", width, "Spawn or recall custom vehicles at the forward station.", 0u, unit * 0.9f, 4u);

    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (!g_vf.blueprint_shows_in_trailer_vehicles(pslot, i)) continue;
        const auto& bp = g_vf.blueprints[i];
        const int32_t active_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, i);
        const UiVec2 row_origin = g_ui_cursor();

        if (active_slot < 0) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Spawn###vf_tv_sp_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), i);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.88f, nullptr)) {
                const uint32_t uid = g_vf.spawn_vehicle_at_safe_pad(
                    pslot, bp.id, g_last_cam_pos, g_last_cam_yaw,
                    live_terrain_cb, live_water_cb, g_active_world, true);
                if (uid != 0u && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            const uint32_t uid = g_vf.vehicles[active_slot].instance_uid;
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Respawn###vf_tv_rsp_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), i);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)) {
                if (g_vf.respawn_vehicle_at_safe_pad(
                        uid, pslot, g_last_cam_pos, g_last_cam_yaw,
                        live_terrain_cb, live_water_cb, g_active_world, true)
                    && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
            g_ui_same_line(0.0f, unit * 0.35f);
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Despawn###vf_tv_dsp_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), i);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)) {
                if (g_vf.despawn_vehicle(uid, pslot, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        }

        g_ui_same_line(0.0f, unit * 0.55f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.display_name);
        if (active_slot >= 0) {
            bool in_use = false;
            for (uint32_t s = 0u; s < dt_vf::kMaxSeatsPerVehicle; ++s) {
                if (g_vf.vehicles[active_slot].auth.seat_occupants[s] >= 0) { in_use = true; break; }
            }
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), in_use ? "  (in use)" : "  (on the site)");
        } else {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  (at the depot)");
        }
        const UiVec2 lbl = g_ui_cursor();
        g_ui_draw_label(0, {lbl.x, lbl.y + unit * 0.22f}, g_ui_tmp, 0.0f, 0);
        g_ui_set_cursor({row_origin.x, row_origin.y + row_h});
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.6f});
}

void draw_trailer_owned_attachments_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t shown = 0u;
    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (g_vf.attachment_shows_in_trailer_board(pslot, a)) ++shown;
    }
    if (shown == 0u) return;

    const float row_h = unit * 2.05f;
    g_ui_header("CUSTOM ATTACHMENTS", width, "Fit owned buckets, forks, and tools onto your custom vehicles.", 0u, unit * 0.9f, 4u);

    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (!g_vf.attachment_shows_in_trailer_board(pslot, a)) continue;
        const auto& att = g_vf.attachments[a];
        const int32_t carrier_bp = g_vf.find_blueprint_by_hash(att.carrier_blueprint_hash);
        if (carrier_bp < 0) continue;
        const int32_t carrier_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, static_cast<uint32_t>(carrier_bp));
        const bool fitted = (carrier_slot >= 0 && att.modular_group >= 1u && att.modular_group <= 7u
            && (g_vf.vehicles[carrier_slot].pose.module_mask & static_cast<uint8_t>(1u << att.modular_group)) != 0u);
        const UiVec2 row_origin = g_ui_cursor();

        if (fitted) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Fitted###vf_ta_fit_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 1u, 0.85f, nullptr);
        } else if (carrier_slot >= 0) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Equip###vf_ta_eq_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, att.tagline[0] ? att.tagline : nullptr)) {
                const uint32_t uid = g_vf.vehicles[carrier_slot].instance_uid;
                if (g_vf.equip_attachment(pslot, uid, att.id, true, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "At Depot###vf_ta_dep_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, "Spawn the carrier vehicle under VEHICLES first.");
        }

        g_ui_same_line(0.0f, unit * 0.55f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), att.display_name);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  -  Fits: ");
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), g_vf.blueprints[carrier_bp].display_name);
        if (carrier_slot < 0) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  (spawn vehicle first)");
        } else if (fitted) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  (fitted)");
        }
        const UiVec2 lbl = g_ui_cursor();
        g_ui_draw_label(0, {lbl.x, lbl.y + unit * 0.22f}, g_ui_tmp, 0.0f, 0);
        g_ui_set_cursor({row_origin.x, row_origin.y + row_h});
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.6f});
}

void draw_trailer_shop_attachments_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t shown = 0u;
    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (g_vf.attachment_shows_in_shop_attachments(a)) ++shown;
    }
    if (shown == 0u) return;

    const float row_h = unit * 2.05f;
    g_ui_header("CUSTOM ATTACHMENTS", width, "Buy custom buckets, forks, and tools once; equip them from Attachments.", 0u, unit * 0.9f, 4u);

    auto* credits_ptr = reinterpret_cast<double*>(static_cast<uint8_t*>(g_active_world) + g_build->off_world_credits);
    const double cur_credits = dt_vf::isfinite_d(*credits_ptr) ? *credits_ptr : 0.0;

    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (!g_vf.attachment_shows_in_shop_attachments(a)) continue;
        const auto& att = g_vf.attachments[a];
        const int32_t carrier_bp = g_vf.find_blueprint_by_hash(att.carrier_blueprint_hash);
        if (carrier_bp < 0) continue;
        const bool owned = g_vf.player_owns_attachment(pslot, a);
        const int32_t carrier_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, static_cast<uint32_t>(carrier_bp));
        const bool fitted = (carrier_slot >= 0 && att.modular_group >= 1u && att.modular_group <= 7u
            && (g_vf.vehicles[carrier_slot].pose.module_mask & static_cast<uint8_t>(1u << att.modular_group)) != 0u);
        const UiVec2 row_origin = g_ui_cursor();

        if (!owned) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Buy (");
            append_credits_u32(g_ui_btn, sizeof(g_ui_btn), att.price_credits);
            cstr_append(g_ui_btn, sizeof(g_ui_btn), ")###vf_sa_buy_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, att.tagline[0] ? att.tagline : nullptr)
                && dt_vf::isfinite_d(*credits_ptr)) {
                const auto res = g_vf.buy_attachment(pslot, att.id, *credits_ptr);
                if (res.status == dt_vf::PurchaseStatus::Ok && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else if (carrier_slot >= 0 && !fitted) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Equip###vf_sa_eq_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, att.tagline[0] ? att.tagline : nullptr)) {
                const uint32_t uid = g_vf.vehicles[carrier_slot].instance_uid;
                if (g_vf.equip_attachment(pslot, uid, att.id, true, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), fitted ? "Fitted###vf_sa_fit_" : "Yours###vf_sa_own_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 1u, 0.85f, att.tagline[0] ? att.tagline : nullptr);
        }

        g_ui_same_line(0.0f, unit * 0.55f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), att.display_name);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  -  Fits: ");
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), g_vf.blueprints[carrier_bp].display_name);
        if (owned) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  [YOURS]");
        } else if (cur_credits < static_cast<double>(att.price_credits)) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  (not enough money)");
        }
        const UiVec2 lbl = g_ui_cursor();
        g_ui_draw_label(0, {lbl.x, lbl.y + unit * 0.22f}, g_ui_tmp, 0.0f, 0);
        g_ui_set_cursor({row_origin.x, row_origin.y + row_h});
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.6f});
}

void draw_trailer_shop_machines_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t shown = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (g_vf.blueprint_shows_in_shop_machines(i)) ++shown;
    }
    if (shown == 0u) return;

    const float row_h = unit * 2.05f;
    g_ui_header("CUSTOM MACHINES", width, "Buy shop-locked custom vehicles once; spawn them from Vehicles.", 0u, unit * 0.9f, 4u);

    auto* credits_ptr = reinterpret_cast<double*>(static_cast<uint8_t*>(g_active_world) + g_build->off_world_credits);
    const double cur_credits = dt_vf::isfinite_d(*credits_ptr) ? *credits_ptr : 0.0;

    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (!g_vf.blueprint_shows_in_shop_machines(i)) continue;
        const auto& bp = g_vf.blueprints[i];
        const bool owned = g_vf.player_owns_blueprint(pslot, i);
        const UiVec2 row_origin = g_ui_cursor();

        if (!owned) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Buy (");
            append_credits_u32(g_ui_btn, sizeof(g_ui_btn), bp.price_credits);
            cstr_append(g_ui_btn, sizeof(g_ui_btn), ")###vf_sm_buy_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), i);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr) && dt_vf::isfinite_d(*credits_ptr)) {
                const auto res = g_vf.buy_blueprint(pslot, bp.id, *credits_ptr);
                if (res.status == dt_vf::PurchaseStatus::Ok && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Yours###vf_sm_own_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), i);
            g_ui_paper_button(g_ui_btn, 0u, 1u, 0.85f, nullptr);
        }

        g_ui_same_line(0.0f, unit * 0.55f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.display_name);
        if (owned) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  [YOURS]");
        } else if (cur_credits < static_cast<double>(bp.price_credits)) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "  (not enough money)");
        }
        const UiVec2 lbl = g_ui_cursor();
        g_ui_draw_label(0, {lbl.x, lbl.y + unit * 0.22f}, g_ui_tmp, 0.0f, 0);
        g_ui_set_cursor({row_origin.x, row_origin.y + row_h});
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.6f});
}

// ============================================================================
// Native MOD SETTINGS -> VEHICLE FRAMEWORK Utility, Tuning, Paint & SFX Panel
// ============================================================================
void on_mod_settings_ui(float row_height, void*) {
    if (!g_ui_draw_label || !g_ui_paper_button || !g_ui_same_line || !g_ui_cursor || !g_ui_font_size) return;
    if (g_vf.blueprint_count == 0u) return;
    if (g_selected_bp_ui >= g_vf.blueprint_count) g_selected_bp_ui = 0u;

    const float unit = g_ui_font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.85f;
    const auto& bp = g_vf.blueprints[g_selected_bp_ui];
    const int32_t pslot = g_vf.local_player_slot;
    const bool owned = g_vf.player_owns_blueprint(pslot, g_selected_bp_ui);
    const bool spawnable = g_vf.blueprint_is_spawnable(g_selected_bp_ui);

    // Row 1: Blueprint selector + status label
    const UiVec2 row1_origin = g_ui_cursor();
    if (g_ui_paper_button("< Prev###vf_prev", 0u, 0u, 0.85f, nullptr)) {
        g_selected_bp_ui = (g_selected_bp_ui + g_vf.blueprint_count - 1u) % g_vf.blueprint_count;
        g_selected_paint_area_ui = 0u;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Next >###vf_next", 0u, 0u, 0.85f, nullptr)) {
        g_selected_bp_ui = (g_selected_bp_ui + 1u) % g_vf.blueprint_count;
        g_selected_paint_area_ui = 0u;
    }
    g_ui_same_line(0.0f, unit * 0.55f);
    g_ui_tmp[0] = '\0';
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.display_name);
    if (!spawnable) {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [MOD NOT LOADED]");
    } else if (owned) {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [READY]");
    } else {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [");
        append_credits_u32(g_ui_tmp, sizeof(g_ui_tmp), bp.price_credits);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "]");
    }
    const UiVec2 row1_lbl = g_ui_cursor();
    g_ui_draw_label(0, {row1_lbl.x, row1_lbl.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
    if (g_ui_set_cursor) g_ui_set_cursor({row1_origin.x, row1_origin.y + line_h});

    // Find the player's currently spawned vehicle matching the selected blueprint (if any)
    const int32_t target_veh_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, g_selected_bp_ui);

    // Row 2: Buy / Spawn + Undercarriage toggle + Quick-Attach swap + Tyre Pressure
    const UiVec2 row2_origin = g_ui_cursor();
    if (!owned) {
        if (g_ui_paper_button("Buy Vehicle###vf_buy", 0u, 0u, 0.90f, nullptr) && g_active_world && spawnable) {
            auto* credits_ptr = reinterpret_cast<double*>(static_cast<uint8_t*>(g_active_world) + g_build->off_world_credits);
            if (dt_vf::isfinite_d(*credits_ptr)) {
                const auto res = g_vf.buy_blueprint(pslot, bp.id, *credits_ptr);
                if (res.status == dt_vf::PurchaseStatus::Ok && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        }
    } else if (target_veh_slot < 0) {
        if (g_ui_paper_button("Spawn Near Pad###vf_spawn", 0u, 0u, 0.90f, nullptr) && g_active_world && spawnable) {
            const uint32_t uid = g_vf.spawn_vehicle_at_safe_pad(
                pslot, bp.id, g_last_cam_pos, g_last_cam_yaw,
                live_terrain_cb, live_water_cb, g_active_world, true);
            if (uid != 0u && pslot == 0) {
                save_sidecar_to_disk(g_active_site_hash);
            }
        }
    } else {
        const uint32_t uid = g_vf.vehicles[target_veh_slot].instance_uid;
        if (g_ui_paper_button("Respawn###vf_respawn", 0u, 0u, 0.85f, nullptr) && g_active_world) {
            if (g_vf.respawn_vehicle_at_safe_pad(
                    uid, pslot, g_last_cam_pos, g_last_cam_yaw,
                    live_terrain_cb, live_water_cb, g_active_world, true)
                && pslot == 0) {
                save_sidecar_to_disk(g_active_site_hash);
            }
        }
        g_ui_same_line(0.0f, unit * 0.35f);
        if (g_ui_paper_button("Despawn###vf_despawn", 0u, 0u, 0.85f, nullptr) && g_active_world) {
            if (g_vf.despawn_vehicle(uid, pslot, true) && pslot == 0) {
                save_sidecar_to_disk(g_active_site_hash);
            }
        }
    }
    if (target_veh_slot >= 0 && !bp.is_external_plugin) {
        auto& tv = g_vf.vehicles[target_veh_slot];
        g_ui_same_line(0.0f, unit * 0.35f);
        const char* uc_lbl = (tv.undercarriage.source == DT_VF_UNDER_STOCK_REUSE)
            ? "Gear: Stock###vf_uc" : "Gear: Custom###vf_uc";
        if (g_ui_paper_button(uc_lbl, 0u, 0u, 0.85f, nullptr)) {
            const uint32_t next_src = (tv.undercarriage.source == DT_VF_UNDER_STOCK_REUSE)
                ? DT_VF_UNDER_CUSTOM_MESH : DT_VF_UNDER_STOCK_REUSE;
            g_vf.set_undercarriage_mode(tv.instance_uid, next_src, nullptr, pslot, true);
            if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
        }
        if (bp.arrangement.exclusive_mask_count > 0u) {
            g_ui_same_line(0.0f, unit * 0.35f);
            if (g_ui_paper_button("Swap Tool###vf_tool", 0u, 0u, 0.85f, "Cycles owned attachments bought in Trailer -> SHOP -> ATTACHMENTS.")) {
                if (g_vf.cycle_owned_attachment(tv.instance_uid, pslot, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        }
        g_ui_same_line(0.0f, unit * 0.35f);
        const bool is_skid_ui = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
        const uint8_t tp_idx = tv.op.tyre_pressure_idx < 3u ? tv.op.tyre_pressure_idx : 0u;
        const char* tp_lbl = is_skid_ui ? dt_vf::kSkidSteerTyrePresets[tp_idx].label : dt_vf::kBuggyTyrePresets[tp_idx].label;
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Tyre: ");
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), tp_lbl);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "###vf_tyre");
        if (g_ui_paper_button(g_ui_tmp, 0u, 0u, 0.85f, nullptr)) {
            g_vf.cycle_tyre_pressure(tv.instance_uid);
        }
    }
    if (g_ui_set_cursor) g_ui_set_cursor({row2_origin.x, row2_origin.y + line_h});

    // Row 3: Paint Zone Picker + Paid Paint ($300) + Save Sidecar
    const UiVec2 row3_origin = g_ui_cursor();
    const uint32_t area_cnt = (bp.paint.area_count > 0u) ? bp.paint.area_count : 1u;
    if (g_selected_paint_area_ui >= area_cnt) g_selected_paint_area_ui = 0u;
    if (g_ui_paper_button("Zone >###vf_zone", 0u, 0u, 0.80f, nullptr)) {
        g_selected_paint_area_ui = (g_selected_paint_area_ui + 1u) % area_cnt;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Paint ($300)###vf_paint", 0u, 0u, 0.85f, nullptr) && g_active_world && target_veh_slot >= 0) {
        g_selected_swatch_ui = (g_selected_swatch_ui + 1u) % dt_vf::kStockSwatchCount;
        auto* credits_ptr = reinterpret_cast<double*>(static_cast<uint8_t*>(g_active_world) + g_build->off_world_credits);
        if (dt_vf::isfinite_d(*credits_ptr)) {
            const uint32_t uid = g_vf.vehicles[target_veh_slot].instance_uid;
            if (g_vf.purchase_vehicle_paint(uid, g_selected_paint_area_ui,
                                            dt_vf::kStockSwatches[g_selected_swatch_ui].rgb,
                                            false, pslot, *credits_ptr, true) && pslot == 0) {
                save_sidecar_to_disk(g_active_site_hash);
            }
        }
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Save Sidecar###vf_save", 0u, 0u, 0.85f, nullptr)
        && g_active_world != nullptr && g_active_site_hash != 0u && pslot == 0) {
        save_sidecar_to_disk(g_active_site_hash);
    }
    g_ui_same_line(0.0f, unit * 0.50f);
    g_ui_tmp[0] = '\0';
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Zone: ");
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.paint.areas[g_selected_paint_area_ui].name);
    const UiVec2 row3_lbl = g_ui_cursor();
    g_ui_draw_label(0, {row3_lbl.x, row3_lbl.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
    if (g_ui_set_cursor) g_ui_set_cursor({row3_origin.x, row3_origin.y + line_h});

    // Row 4: Spatial SFX Volume trim & Mute (synced live to Dirt Town's Settings -> Sound -> Volume)
    const UiVec2 row4_origin = g_ui_cursor();
    load_sfx_config_once();
    bool sfx_dirty = false;
    if (g_ui_paper_button("SFX -10%###vf_svdn", 0u, 0u, 0.80f, nullptr)) {
        g_sfx_volume_pct = (g_sfx_volume_pct > 10u) ? (g_sfx_volume_pct - 10u) : 0u;
        sfx_dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("SFX +10%###vf_svup", 0u, 0u, 0.80f, nullptr)) {
        g_sfx_volume_pct = (g_sfx_volume_pct + 10u <= 150u) ? (g_sfx_volume_pct + 10u) : 150u;
        sfx_dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    const char* sfx_mute_lbl = g_sfx_muted ? "SFX: MUTED###vf_smute" : "SFX: ACTIVE###vf_smute";
    if (g_ui_paper_button(sfx_mute_lbl, 0u, g_sfx_muted ? 1u : 0u, 0.80f, nullptr)) {
        g_sfx_muted = !g_sfx_muted;
        sfx_dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.50f);
    g_ui_tmp[0] = '\0';
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "SFX ");
    append_u32(g_ui_tmp, sizeof(g_ui_tmp), g_sfx_volume_pct > 150u ? 150u : g_sfx_volume_pct);
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "% (x Game ");
    append_u32(g_ui_tmp, sizeof(g_ui_tmp), static_cast<uint32_t>(read_game_master_volume() * 100.0f + 0.5f));
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "%)");
    const UiVec2 row4_lbl = g_ui_cursor();
    g_ui_draw_label(0, {row4_lbl.x, row4_lbl.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
    if (g_ui_set_cursor) g_ui_set_cursor({row4_origin.x, row4_origin.y + line_h});
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.25f});
    if (sfx_dirty) save_sfx_config();
}

void draw_forward_station_window() {
    if (!g_ui_begin_window || !g_ui_end_window
        || !g_ui_begin_card || !g_ui_end_card || !g_ui_header || !g_ui_available || !g_ui_font_size) {
        return;
    }
    const float unit = g_ui_font_size();
    float sw = 1920.0f;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io) {
            const float dx = *reinterpret_cast<const float*>(io + 0x08u);
            if (dx >= 640.0f && dx <= 16384.0f) sw = dx;
        }
    }
    // Dock cleanly on the right margin (ImGuiCond_FirstUseEver = 4) and allow dragging so we NEVER cover stock Forward Station!
    if (g_ui_set_next_window_pos) {
        const UiVec2 dock_pos{sw - 24.0f, 72.0f};
        const UiVec2 pivot{1.0f, 0.0f};
        g_ui_set_next_window_pos(dock_pos, 4 /* ImGuiCond_FirstUseEver */, pivot);
    }
    constexpr uint32_t kDrawerFlags = 0x42u; // ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize (movable!)
    if (!g_fs_drawer_open) {
        if (g_ui_begin_window("Custom Vehicles##vf_fs_pill", nullptr, kDrawerFlags)) {
            if (g_ui_paper_button("Show Custom Vehicles###vf_fs_open", 0u, 0u, 0.90f, nullptr)) {
                g_fs_drawer_open = true;
            }
        }
        g_ui_end_window();
        return;
    }
    if (g_ui_set_size_constraints) {
        const float w = unit * 34.0f;
        g_ui_set_size_constraints({w, 0.0f}, {w, unit * 24.0f}, nullptr, nullptr);
    }
    if (!g_ui_begin_window("Custom Vehicles##dt_vf_forward_station", nullptr, kDrawerFlags)) {
        g_ui_end_window();
        return;
    }
    alignas(16) unsigned char card[64]{};
    g_ui_begin_card(card, 0u, 0.6f, 1u, 0u);
    const float width = g_ui_available().x;
    g_ui_header("CUSTOM VEHICLES", width, "Buy, spawn, equip tools, and paint mod vehicles (16p & vanilla-safe).", 0u, unit * 1.1f, 4u);
    on_mod_settings_ui(unit * 2.0f, nullptr);
    if (g_ui_paper_button("Hide Panel###vf_fs_hide", 0u, 0u, 0.80f, nullptr)) {
        g_fs_drawer_open = false;
    }
    g_ui_end_card(card);
    g_ui_end_window();
}

// ============================================================================
// Public Service VTable ("dt.vehicle_framework" v1 + v1.1 extensions)
// ============================================================================
uint8_t svc_register_external(const DtVfExternalRegistration* reg) {
    return (reg && g_vf.register_external(*reg)) ? 1u : 0u;
}
uint32_t svc_get_blueprint_count() { return g_vf.blueprint_count; }
const char* svc_get_blueprint_id(uint32_t idx) {
    return (idx < g_vf.blueprint_count && g_vf.blueprints[idx].valid) ? g_vf.blueprints[idx].id : nullptr;
}
uint32_t svc_get_active_count() { return g_vf.count_active_vehicles(); }
uint8_t svc_get_vehicle_summary(uint32_t idx, DtVfVehicleSummary* out) {
    if (!out) return 0u;
    uint32_t seen = 0u;
    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (seen++ == idx) {
            out->instance_id = v.instance_uid;
            dt_vf::cstr_copy(out->blueprint_id, sizeof(out->blueprint_id), g_vf.blueprints[v.blueprint_idx].id);
            out->owner_slot = v.auth.owner_slot;
            out->driver_slot = v.auth.driver_slot;
            out->pos[0] = v.pos.x; out->pos[1] = v.pos.y; out->pos[2] = v.pos.z;
            out->yaw = v.yaw;
            out->rpm = v.current_rpm;
            out->speed_mps = v.current_speed_mps;
            out->active = 1u;
            out->uses_stock_undercarriage = (v.undercarriage.source == DT_VF_UNDER_STOCK_REUSE) ? 1u : 0u;
            return 1u;
        }
    }
    return 0u;
}
uint8_t svc_buy_vehicle(int32_t pslot, const char* bp_id, double* io_credits) {
    if (!io_credits) return 0u;
    return g_vf.buy_blueprint(pslot, bp_id, *io_credits).status == dt_vf::PurchaseStatus::Ok ? 1u : 0u;
}
uint32_t svc_spawn_vehicle(int32_t owner_slot, const char* bp_id, const double pos[3], float yaw) {
    dt_vf::Vec3d p = pos ? dt_vf::Vec3d{pos[0], pos[1], pos[2]} : g_last_cam_pos;
    return g_vf.spawn_vehicle(owner_slot, bp_id, p, yaw, false, true, 0u);
}
uint8_t svc_despawn_vehicle(uint32_t uid, int32_t req_slot) {
    return g_vf.despawn_vehicle(uid, req_slot, true) ? 1u : 0u;
}
uint8_t svc_set_paint(uint32_t uid, uint32_t area, DtVfColorRgb rgb, int32_t req_slot) {
    return g_vf.set_vehicle_paint(uid, area, rgb, req_slot, true) ? 1u : 0u;
}
uint8_t svc_save_sidecar(const char* site_key) {
    const uint32_t h = (site_key && site_key[0]) ? dt_vf::fnv1a_str(site_key) : g_active_site_hash;
    return save_sidecar_to_disk(h) ? 1u : 0u;
}
uint8_t svc_load_sidecar(const char* site_key) {
    const uint32_t h = (site_key && site_key[0]) ? dt_vf::fnv1a_str(site_key) : g_active_site_hash;
    return load_sidecar_from_disk(h) ? 1u : 0u;
}
uint8_t svc_swap_attachment(uint32_t uid, uint8_t group_id, int32_t req_slot) {
    return g_vf.swap_attachment(uid, group_id, req_slot, true) ? 1u : 0u;
}
uint8_t svc_purchase_paint(uint32_t uid, uint32_t area, DtVfColorRgb rgb, uint8_t is_custom, int32_t req_slot, double* io_credits) {
    if (!io_credits) return 0u;
    return g_vf.purchase_vehicle_paint(uid, area, rgb, is_custom != 0u, req_slot, *io_credits, true) ? 1u : 0u;
}
int32_t svc_enter_seat(uint32_t uid, int32_t pslot, int32_t preferred_seat) {
    return g_vf.enter_seat_ex(uid, pslot, preferred_seat, true);
}
uint8_t svc_exit_seat(uint32_t uid, int32_t pslot) {
    return g_vf.exit_seat(uid, pslot, true) ? 1u : 0u;
}
void svc_request_mp_sync() {
    g_vf.request_full_sync_from_host();
}

void try_register_skidsteer_engine_bank() {
    if (g_skid_bank_registered || !g_vf.audio.svc || !g_vf.audio.svc->register_custom_bank) return;
    const char* base_dir = (g_skidsteer_pack_dir[0] != '\0')
        ? g_skidsteer_pack_dir
        : ((g_api && g_api->mod_dir && g_api->mod_dir[0] != '\0') ? g_api->mod_dir : nullptr);
    if (!base_dir) return;
    static char s_skid_bank_dir[512];
    dt_vf::cstr_copy(s_skid_bank_dir, sizeof(s_skid_bank_dir), base_dir);
    if (!cstr_append(s_skid_bank_dir, sizeof(s_skid_bank_dir), "\\assets\\audio\\banks\\skidsteer_diesel_i4")) return;
    if (g_vf.audio.svc->register_custom_bank("skidsteer_diesel_i4", s_skid_bank_dir, &dt_vf::kSkidSteerDieselI4Config)) {
        g_skid_bank_registered = true;
        for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
            if (dt_vf::cstr_eq(g_vf.blueprints[i].id, "dt_skidsteer_compact")) {
                dt_vf::cstr_copy(g_vf.blueprints[i].engine_profile_id,
                                 sizeof(g_vf.blueprints[i].engine_profile_id),
                                 "skidsteer_diesel_i4");
                break;
            }
        }
        if (g_api && g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Registered custom S70 engine bank 'skidsteer_diesel_i4'");
    }
}

uint8_t svc_register_vehicle_pack(const char* blueprint_id, const char* pack_mod_dir_utf8) {
    if (!blueprint_id || !blueprint_id[0] || !pack_mod_dir_utf8 || !pack_mod_dir_utf8[0]) return 0u;
    bool matched = false;
    if (dt_vf::cstr_eq(blueprint_id, "dt_skidsteer_compact")) {
        dt_vf::cstr_copy(g_skidsteer_pack_dir, sizeof(g_skidsteer_pack_dir), pack_mod_dir_utf8);
        matched = true;
    } else if (dt_vf::cstr_eq(blueprint_id, "dt_buggy_maverick")) {
        dt_vf::cstr_copy(g_buggy_pack_dir, sizeof(g_buggy_pack_dir), pack_mod_dir_utf8);
        matched = true;
    }
    if (!matched) return 0u;
    g_vf.activate_vehicle_pack(blueprint_id);
    if (dt_vf::cstr_eq(blueprint_id, "dt_skidsteer_compact")) {
        try_register_skidsteer_engine_bank();
    }
    if (g_api && g_api->log) {
        g_api->log(DT_LOG_INFO, kLogTag,
                   dt_vf::cstr_eq(blueprint_id, "dt_skidsteer_compact")
                       ? "Registered standalone vehicle pack: s70-skidsteer (dt_skidsteer_compact)"
                       : "Registered standalone vehicle pack: baja-buggy (dt_buggy_maverick)");
    }
    return 1u;
}

uint8_t svc_register_attachment(const DtVfAttachmentRegistration* reg) {
    return (reg && g_vf.register_attachment(*reg)) ? 1u : 0u;
}
uint32_t svc_get_attachment_count() { return g_vf.attachment_count; }
uint8_t svc_get_attachment_summary(uint32_t idx, int32_t player_slot, DtVfAttachmentSummary* out) {
    if (!out || idx >= g_vf.attachment_count || !g_vf.attachments[idx].valid) return 0u;
    const auto& att = g_vf.attachments[idx];
    dt_vf::cstr_copy(out->attachment_id, sizeof(out->attachment_id), att.id);
    dt_vf::cstr_copy(out->display_name, sizeof(out->display_name), att.display_name);
    dt_vf::cstr_copy(out->carrier_blueprint_id, sizeof(out->carrier_blueprint_id), att.carrier_blueprint_id);
    out->kind = att.kind;
    out->price_credits = att.price_credits;
    out->modular_group = att.modular_group;
    out->starts_unlocked = att.starts_unlocked;
    const int32_t slot = dt_vf::is_valid_player_slot(player_slot) ? player_slot : g_vf.local_player_slot;
    out->owned_by_player = g_vf.player_owns_attachment(slot, idx) ? 1u : 0u;
    out->carrier_spawnable = g_vf.attachment_carrier_is_spawnable(idx) ? 1u : 0u;
    return 1u;
}
uint8_t svc_buy_attachment(int32_t pslot, const char* att_id, double* io_credits) {
    if (!io_credits) return 0u;
    return g_vf.buy_attachment(pslot, att_id, *io_credits).status == dt_vf::PurchaseStatus::Ok ? 1u : 0u;
}
uint8_t svc_equip_attachment(int32_t pslot, uint32_t veh_uid, const char* att_id) {
    return g_vf.equip_attachment(pslot, veh_uid, att_id, true, true) ? 1u : 0u;
}

void on_post_init_bind_audio(void*) {
    if (!g_api) return;
    if (g_vf.audio.svc == nullptr && DT_HOST_HAS_FIELD(g_api, query_service) && g_api->query_service) {
        uint32_t ver = 0u;
        const auto* eng_svc = static_cast<const DtEngineSoundsApi*>(
            g_api->query_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &ver));
        if (eng_svc) {
            g_vf.audio.attach_service(eng_svc);
            if (g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Post-init bound dt.engine_sounds v1 service");
        }
    }
    try_register_skidsteer_engine_bank();
}

const DtVehicleFrameworkApi g_vf_service_vtable = {
    DT_VEHICLE_FRAMEWORK_API_VERSION,
    sizeof(DtVehicleFrameworkApi),
    svc_register_external,
    svc_get_blueprint_count,
    svc_get_blueprint_id,
    svc_get_active_count,
    svc_get_vehicle_summary,
    svc_buy_vehicle,
    svc_spawn_vehicle,
    svc_despawn_vehicle,
    svc_set_paint,
    svc_save_sidecar,
    svc_load_sidecar,
    svc_swap_attachment,
    svc_purchase_paint,
    svc_enter_seat,
    svc_exit_seat,
    svc_request_mp_sync,
    svc_register_vehicle_pack,
    svc_register_attachment,
    svc_get_attachment_count,
    svc_get_attachment_summary,
    svc_buy_attachment,
    svc_equip_attachment,
};

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) {
        DisableThreadLibraryCalls(self);
    } else if (reason == 0u) {
        g_vf_renderer.release_cpu_meshes();
        g_vf_sfx.release_clips();
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    g_api = api;

    if (api->exe_sha256 && dt_vf::cstr_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && dt_vf::cstr_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        if (api->log) api->log(DT_LOG_WARN, kLogTag, "Unsupported dirttown.exe build; skipping vehicle-framework");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_vf.init_defaults();
    // Gate built-in S70 & Baja Buggy blueprints on their standalone vehicle pack mods
    // (mods/s70-skidsteer and mods/baja-buggy) calling register_vehicle_pack().
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (dt_vf::cstr_eq(g_vf.blueprints[i].id, "dt_skidsteer_compact")
            || dt_vf::cstr_eq(g_vf.blueprints[i].id, "dt_buggy_maverick")) {
            g_vf.blueprints[i].valid = 0u;
        }
    }
    g_vf.net_send_fn = &send_vf_net_packet;
    g_vf.net_send_ctx = nullptr;
    g_vf.jolt_destroy_fn = &destroy_jolt_bodies_cb;
    g_vf.jolt_destroy_ctx = nullptr;
    g_vf_renderer.renderer_tail_delta = g_build->renderer_tail_delta;
    g_vf_renderer.load_file_fn = &load_mod_asset_file;
    g_vf_renderer.free_file_fn = &free_mod_asset_file;
    g_vf_renderer.file_ctx = nullptr;
    g_vf_sfx.load_fn = &load_mod_asset_file;
    g_vf_sfx.free_fn = &free_mod_asset_file;
    g_vf_sfx.file_ctx = nullptr;

    // Preserve scene depth buffer (STORE=0) even when neither dlss.dll nor qh400_heli.dll is loaded.
    {
        auto* depth_store_byte = static_cast<const uint8_t*>(api->resolve_rva(g_build->depth_store_rva));
        if (depth_store_byte && *depth_store_byte == 1u) {
            const uint8_t exp = 1u, rep = 0u;
            api->patch_bytes(g_build->depth_store_rva, &exp, &rep, 1);
        }
    }

    // Bind optional Engine Sounds Mod service ("dt.engine_sounds" v1) now AND in post-init
    on_post_init_bind_audio(nullptr);
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(&on_post_init_bind_audio, nullptr);
    }

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;

    g_query_terrain = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_terrain));
    g_query_water = reinterpret_cast<TerrainQueryFn>(api->resolve_rva(g_build->query_water));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_get_settings = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_world_compute_site_sig = g_build->world_compute_site_sig
        ? reinterpret_cast<WorldComputeSiteSigFn>(api->resolve_rva(g_build->world_compute_site_sig))
        : nullptr;
    g_phys_add_body = reinterpret_cast<PhysAddBodyFn>(api->resolve_rva(g_build->phys_add_body));
    g_phys_destroy_body = reinterpret_cast<PhysDestroyBodyFn>(api->resolve_rva(g_build->phys_destroy_body));
    g_phys_set_body_xform = reinterpret_cast<PhysSetBodyXformFn>(api->resolve_rva(g_build->phys_set_body_xform));
    g_phys_get_chain_solver = reinterpret_cast<PhysGetChainSolverFn>(api->resolve_rva(g_build->phys_get_chain_solver));
    g_phys_add_compound_child = reinterpret_cast<PhysAddCompoundChildFn>(api->resolve_rva(g_build->phys_add_compound_child));
    g_jolt_set_active = reinterpret_cast<JoltSetActiveFn>(api->resolve_rva(g_build->jolt_set_active));
    g_avatar_seat_sync = reinterpret_cast<AvatarSeatSyncFn>(api->resolve_rva(g_build->avatar_seat_sync));
    g_jph_shape_create = reinterpret_cast<JphShapeCreateFn>(api->resolve_rva(g_build->jph_shape_settings_create));
    g_jph_shape_sub_dtor = reinterpret_cast<JphSubDtorFn>(api->resolve_rva(g_build->jph_shape_settings_sub_dtor));
    g_jph_bcs_dtor = reinterpret_cast<JphBcsDtorFn>(api->resolve_rva(g_build->jph_bcs_dtor));
    // Verified .refptr indirections on Build 27184849 & 27140130:
    //   - vtable .refptr points to Itanium vtable header; virtual slot 0 begins at *ptr + 0x10.
    //   - JPH::Free .refptr points to .bss &JPH::Free function-pointer slot (double dereference!).
    {
        auto* scv = static_cast<const uint64_t*>(api->resolve_rva(g_build->jph_static_compound_vtable_ptr));
        auto* cbv = static_cast<const uint64_t*>(api->resolve_rva(g_build->jph_compound_base_vtable_ptr));
        g_jph_static_compound_vtable = scv ? (*scv + 0x10u) : 0u;
        g_jph_compound_base_vtable   = cbv ? (*cbv + 0x10u) : 0u;
        auto* const* free_ref = static_cast<JphFreeFn const* const*>(api->resolve_rva(g_build->jph_free_fn_ptr));
        g_jph_free_slot = free_ref ? *free_ref : nullptr;
    }
    g_exe_aligned_alloc = reinterpret_cast<ExeAlignedAllocFn>(api->resolve_rva(g_build->exe_aligned_alloc));
    g_exe_aligned_free = reinterpret_cast<ExeAlignedFreeFn>(api->resolve_rva(g_build->exe_aligned_free));

    g_sdl_load_file_slot = reinterpret_cast<SdlLoadFileFn*>(api->resolve_rva(0x1AE62B8u + sd));
    g_sdl_save_file_slot = reinterpret_cast<SdlSaveFileFn*>(api->resolve_rva(0x1AE7458u + sd));
    g_sdl_rename_path_slot = reinterpret_cast<SdlRenamePathFn*>(api->resolve_rva(0x1AE6630u + sd));
    g_sdl_free_slot = reinterpret_cast<SdlFreeFn*>(api->resolve_rva(0x1AE6FC0u + sd));

    // Resolve SDL3 GPU & AudioStream thunks (identical verified RVAs to qh400-helicopter)
    auto& gpu = g_vf_renderer.gpu;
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

    g_sdl_open_audio       = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio        = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio     = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_audio_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_destroy_audio    = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));

    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(g_build->ui_draw_label));
    g_ui_paper_button = reinterpret_cast<UiPaperButtonFn>(api->resolve_rva(g_build->ui_paper_button));
    g_ui_same_line = reinterpret_cast<UiSameLineFn>(api->resolve_rva(g_build->ui_same_line));
    g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(g_build->ui_cursor));
    g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(g_build->ui_set_cursor));
    g_ui_available = reinterpret_cast<UiAvailableFn>(api->resolve_rva(g_build->ui_available));
    g_ui_font_size = reinterpret_cast<UiFontSizeFn>(api->resolve_rva(g_build->ui_font_size));
    g_ui_begin_window = reinterpret_cast<UiBeginWindowFn>(api->resolve_rva(g_build->ui_begin_window));
    g_ui_end_window = reinterpret_cast<UiEndWindowFn>(api->resolve_rva(g_build->ui_end_window));
    g_ui_dummy = reinterpret_cast<UiDummyFn>(api->resolve_rva(g_build->ui_dummy));
    g_ui_begin_card = reinterpret_cast<UiBeginCardFn>(api->resolve_rva(g_build->ui_begin_card));
    g_ui_end_card = reinterpret_cast<UiEndCardFn>(api->resolve_rva(g_build->ui_end_card));
    g_ui_header = reinterpret_cast<UiHeaderFn>(api->resolve_rva(g_build->ui_header));
    g_ui_set_size_constraints = reinterpret_cast<UiSetSizeConstraintsFn>(api->resolve_rva(g_build->ui_set_size_constraints));
    g_ui_get_io = reinterpret_cast<UiGetIoFn>(api->resolve_rva(g_build->ui_get_io));
    g_ui_set_next_window_pos = reinterpret_cast<UiSetNextWindowPosFn>(api->resolve_rva(g_build->ui_set_next_window_pos));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    uint32_t rc = api->hook_call(g_build->update_camera_site, g_build->update_camera_target,
                                 reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->scene_post_site, g_build->scene_post_target,
                        reinterpret_cast<void*>(&hook_scene_post), &g_orig_scene_post);
    if (rc != DT_MOD_OK) return rc;

    void* imgui_hooks[4] = {
        reinterpret_cast<void*>(&hook_imgui_render<0>),
        reinterpret_cast<void*>(&hook_imgui_render<1>),
        reinterpret_cast<void*>(&hook_imgui_render<2>),
        reinterpret_cast<void*>(&hook_imgui_render<3>),
    };
    for (size_t i = 0; i < 4u; ++i) {
        rc = api->hook_call(g_build->imgui_render_sites[i], g_build->imgui_render_target,
                            imgui_hooks[i], &g_orig_imgui_render[i]);
        if (rc != DT_MOD_OK) return rc;
    }

    rc = api->hook_call(g_build->serialize_save_site, g_build->serialize_save_target,
                        reinterpret_cast<void*>(&hook_serialize_save), &g_orig_serialize_save);
    if (rc != DT_MOD_OK) return rc;

    void* clear_hooks[4] = {
        reinterpret_cast<void*>(&hook_clear_hold_pairs<0>),
        reinterpret_cast<void*>(&hook_clear_hold_pairs<1>),
        reinterpret_cast<void*>(&hook_clear_hold_pairs<2>),
        reinterpret_cast<void*>(&hook_clear_hold_pairs<3>),
    };
    for (size_t i = 0; i < 4u; ++i) {
        rc = api->hook_call(g_build->clear_hold_sites[i], g_build->clear_hold_target,
                            clear_hooks[i], &g_orig_clear_hold[i]);
        if (rc != DT_MOD_OK) return rc;
    }

    if (g_build->forward_station_site != 0u) {
        rc = api->hook_call(g_build->forward_station_site, g_build->forward_station_target,
                            reinterpret_cast<void*>(&hook_forward_station_ui), &g_orig_forward_station);
        if (rc != DT_MOD_OK) return rc;
    }
    if (g_build->shop_end_child_site != 0u) {
        rc = api->hook_call(g_build->shop_end_child_site, g_build->ui_end_child,
                            reinterpret_cast<void*>(&hook_shop_end_child), &g_orig_shop_end_child);
        if (rc != DT_MOD_OK) return rc;
    }

    void* net_hooks[3] = {
        reinterpret_cast<void*>(&hook_net_recv_dispatch_call<0>),
        reinterpret_cast<void*>(&hook_net_recv_dispatch_call<1>),
        reinterpret_cast<void*>(&hook_net_recv_dispatch_call<2>),
    };
    for (size_t i = 0; i < 3u; ++i) {
        if (g_build->net_recv_sites[i] != 0u) {
            rc = api->hook_call(g_build->net_recv_sites[i], g_build->net_recv_target,
                                net_hooks[i], &g_orig_net_recv[i]);
            if (rc != DT_MOD_OK) return rc;
        }
    }

    rc = api->hook_call(g_build->chain_gather_site, g_build->chain_gather_target,
                        reinterpret_cast<void*>(&hook_chain_gather), &g_orig_chain_gather);
    if (rc != DT_MOD_OK) return rc;

    void* ep_hooks[4] = {
        reinterpret_cast<void*>(&hook_chain_endpoint_offset<0>),
        reinterpret_cast<void*>(&hook_chain_endpoint_offset<1>),
        reinterpret_cast<void*>(&hook_chain_endpoint_offset<2>),
        reinterpret_cast<void*>(&hook_chain_endpoint_offset<3>),
    };
    for (uint32_t i = 0; i < g_build->chain_endpoint_offset_count && i < 4u; ++i) {
        rc = api->hook_call(g_build->chain_endpoint_offset_sites[i], g_build->chain_endpoint_offset_target,
                            ep_hooks[i], &g_orig_chain_endpoint_offset[i]);
        if (rc != DT_MOD_OK) return rc;
    }

    void* val_hooks[10] = {
        reinterpret_cast<void*>(&hook_chain_validate<0>),
        reinterpret_cast<void*>(&hook_chain_validate<1>),
        reinterpret_cast<void*>(&hook_chain_validate<2>),
        reinterpret_cast<void*>(&hook_chain_validate<3>),
        reinterpret_cast<void*>(&hook_chain_validate<4>),
        reinterpret_cast<void*>(&hook_chain_validate<5>),
        reinterpret_cast<void*>(&hook_chain_validate<6>),
        reinterpret_cast<void*>(&hook_chain_validate<7>),
        reinterpret_cast<void*>(&hook_chain_validate<8>),
        reinterpret_cast<void*>(&hook_chain_validate<9>),
    };
    for (size_t i = 0; i < 10u; ++i) {
        rc = api->hook_call(g_build->chain_validate_sites[i], g_build->chain_validate_target,
                            val_hooks[i], &g_orig_chain_validate[i]);
        if (rc != DT_MOD_OK) return rc;
    }

    rc = api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd,
                             reinterpret_cast<void*>(&hook_destroy_gpu_device), &g_orig_destroy_gpu);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(0x135D500u + td, 0x1AE5BE8u + sd,
                             reinterpret_cast<void*>(&hook_sdl_get_kbd_state), &g_orig_get_kbd_state);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(0x135E690u + td, 0x1AE6488u + sd,
                             reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->avatar_draw_prep_site, g_build->avatar_draw_prep_target,
                        reinterpret_cast<void*>(&hook_avatar_draw_prep), &g_orig_avatar_draw_prep);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->avatar_tool_draw_prep_site, g_build->avatar_tool_draw_prep_target,
                        reinterpret_cast<void*>(&hook_avatar_tool_draw_prep), &g_orig_avatar_tool_draw_prep);
    if (rc != DT_MOD_OK) return rc;

    if (g_build->avatar_pose_prep_site != 0u && g_build->avatar_pose_prep_target != 0u) {
        rc = api->hook_call(g_build->avatar_pose_prep_site, g_build->avatar_pose_prep_target,
                            reinterpret_cast<void*>(&hook_avatar_pose_prep), &g_orig_avatar_pose_prep);
        if (rc != DT_MOD_OK) return rc;
    }

    rc = api->hook_call(g_build->avatar_world_step_site, g_build->avatar_world_step_target,
                        reinterpret_cast<void*>(&hook_avatar_world_step), &g_orig_avatar_world_step);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->walker_step_site, g_build->walker_step_target,
                        reinterpret_cast<void*>(&hook_walker_step), &g_orig_walker_step);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->walker_local1_site, g_build->walker_step_target,
                        reinterpret_cast<void*>(&hook_walker_local1), &g_orig_walker_local1);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->walker_local2_site, g_build->walker_step_target,
                        reinterpret_cast<void*>(&hook_walker_local2), &g_orig_walker_local2);
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(g_build->avatar_jolt_active_site, g_build->jolt_set_active,
                        reinterpret_cast<void*>(&hook_avatar_jolt_active), &g_orig_avatar_jolt_active);
    if (rc != DT_MOD_OK) return rc;

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("VEHICLE FRAMEWORK", &on_mod_settings_ui, nullptr);
    }
    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        rc = api->register_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &g_vf_service_vtable);
        if (rc != DT_MOD_OK) return rc;
    }

    if (api->log) {
        api->log(DT_LOG_INFO, kLogTag,
                 "Dirt Town Vehicle Framework v0.1.0 initialized (QH-400 + Skidsteer + Buggy, 16p MP, Vanilla-safe sidecar)");
    }
    return DT_MOD_OK;
}

} // extern "C"
