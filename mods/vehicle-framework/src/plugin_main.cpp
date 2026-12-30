/* Dirt Town Vehicle Framework Mod — Standalone Native Runtime Plugin (vehicle_framework.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590 Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, and 27140130.
 *
 * Zero non-chainable hook_jump sites — 100% composable with multiplayer-optimizations (16p),
 * qh400-helicopter, engine-sounds, core-optimizations, tow-optimization, dlss/fsr, and materials!
 */

#ifndef DT_VEHICLE_FRAMEWORK_VERSION
#define DT_VEHICLE_FRAMEWORK_VERSION "development"
#endif

#include "dt_avatar_tools.h"
#include "dt_control_settings_file.h"
#include "dt_controls_ui_api.h"
#include "dt_engine_sounds_api.h"
#include "dt_ground_query.h"
#include "dt_heavy_shaders_api.h"
#include "dt_mod_api.h"
#include "dt_paper_button.h"
#include "dt_temporal_mv_api.h"
#include "dt_vehicle_framework_api.h"
#include "dt_vehicle_opt_api.h"
#include "engine_voice_pool.h"
#include "vf_avatar_safety.h"
#include "vf_bindings.h"
#include "vf_camera.h"
#include "vf_controls_ui.h"
#include "vf_grade_grid.h"
#include "vf_hud.h"
#include "vf_input_map.h"
#include "vf_lights.h"
#include "vf_png.h"
#include "vf_render.h"
#include "vf_seat_pose.h"
#include "vf_sfx_bank.h"
#include "vf_sfx_mixer.h"
#include "vf_terrain_materials.h"
#include "vf_trees.h"
#include "vf_world.h"

#include <stddef.h>
#include <stdint.h>

struct DtVfMemoryRegion {
    uintptr_t base, allocation_base;
    uint32_t allocation_protect, partition_and_padding;
    size_t region_size;
    uint32_t state, protect, type, padding;
};
static_assert(sizeof(DtVfMemoryRegion) == 48u);

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    while (i + 8u <= n) {
        uint64_t v;
        __builtin_memcpy_inline(&v, s + i, 8);
        __builtin_memcpy_inline(d + i, &v, 8);
        i += 8u;
    }
    while (i < n) {
        d[i] = s[i];
        ++i;
    }
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t w = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    while (i + 8u <= n) {
        __builtin_memcpy_inline(d + i, &w, 8);
        i += 8u;
    }
    while (i < n) {
        d[i] = b;
        ++i;
    }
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
__declspec(dllimport) void* __stdcall CreateEventW(void*, int32_t, int32_t, const char16_t*);
__declspec(dllimport) void* __stdcall CreateFileW(const char16_t*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) void* __stdcall CreateThread(void*, size_t, uint32_t(__stdcall*)(void*), void*, uint32_t, uint32_t*);
__declspec(dllimport) uint32_t __stdcall GetFileSize(void*, uint32_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall SetEvent(void*);
__declspec(dllimport) uint32_t __stdcall WaitForSingleObject(void*, uint32_t);
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) size_t __stdcall VirtualQuery(const void*, DtVfMemoryRegion*, size_t);
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);

} // extern "C"

struct VfPlaceTag {};
inline void* operator new(size_t, VfPlaceTag, void* p) noexcept { return p; }
inline void operator delete(void*, VfPlaceTag, void*) noexcept {}

namespace {

template <typename T>
struct BssStorage {
    alignas(T) uint8_t bytes[sizeof(T)];
    T& get() { return *reinterpret_cast<T*>(bytes); }
    __attribute__((noinline)) void construct() { ::new (VfPlaceTag{}, bytes) T(); }
};

#ifdef _WIN32
#define WIN_ABI
#else
#define WIN_ABI __attribute__((ms_abi))
#endif

constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kLogTag[] = "vehicle-framework";

struct VehicleFrameworkBuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    bool terrain_writes_normal;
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
    uint32_t chain_validate_sites[12];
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
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t ui_same_line;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_available;
    uint32_t ui_font_size;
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
    uint32_t off_chain_solver_entries;
    uint32_t off_chain_entry_seg_lens;
    uint32_t world_chain_stride;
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
    int32_t imgui_delta;
    uint32_t ui_slider_float;
    uint32_t phys_npq_cast_ray;
    uint32_t phys_raycast;
    uint32_t off_world_ground;
    uint32_t off_world_terrain_lock;
    uint32_t off_world_chunk_meta;
    uint32_t chunk_meta_stride;
    uint32_t off_chunk_protected;
    uint32_t ground_read_cell;
    uint32_t ground_write_cell;
    uint32_t world_on_ground_modified;
    uint32_t ground_cell_set_compact;
    uint32_t world_deposit_circle;
    uint32_t render_interp_alpha;
    uint32_t fixed_dt;
    uint32_t off_avatar_anim_timer;
    uint32_t grain_set_tools_site;
    uint32_t grain_set_tools_target;
    uint32_t grain_spawn_dedup;
    uint32_t grain_spawn_raw;
    uint32_t off_world_grains;
    uint32_t off_world_tool_forces;
    uint32_t off_world_tool_owners;
    uint32_t off_world_fp_machine;
    uint32_t jolt_get_body_interface;
    uint32_t jolt_body_is_active;
    /* Vehicle Framework 2.0: Jolt Dynamic BodyInterface & OffsetCenterOfMassShapeSettings */
    uint32_t jph_bi_activate;
    uint32_t jph_bi_set_shape;
    uint32_t jph_bi_get_position;
    uint32_t jph_bi_get_rotation;
    uint32_t jph_bi_set_lin_ang_vel;
    uint32_t jph_bi_get_lin_ang_vel;
    uint32_t jph_bi_add_impulse_pt;
    uint32_t jph_bi_add_ang_impulse;
    uint32_t jph_offset_com_create;
    /* Unified clustered Forward+ dynamic world lights (Lights_0) */
    uint32_t build_light_clusters_site;
    uint32_t build_light_clusters_target;
    uint32_t off_cluster_lamps;
    uint32_t off_lights0_cbuf;
    /* Generalized tree felling & felled-log bucking */
    uint32_t off_world_trees;
    uint32_t off_world_species;
    uint32_t wake_tree_on_roots;
    uint32_t cut_tree_roots_through;
    uint32_t split_buck_log;
    uint32_t remove_whole_log;
    /* 16-player remote seated avatar posing */
    uint32_t off_world_machine_active;
    /* Native Settings -> Controls -> EDIT (shared "dt.controls_ui" v1 coexistence) */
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
    /* Wave 4 Blueprint / Laser Grade-Grid Follow */
    uint32_t world_sample_grade_area;
    uint32_t off_world_grade_areas;
    uint32_t off_world_grade_surfaces;
    uint32_t off_world_grade_revision;
    uint32_t off_world_grade_cfg;
    uint32_t off_world_on_grade_tol;
    /* Wave 4 3-Cascade CSM Shadow Casting */
    uint32_t shadow_mesh_draw_target;
    uint32_t main_shadow_draw_site;
    uint32_t cab_shadow_draw_site;
    /* Seated Walker/Machine virtual method slot offsets */
    uint32_t off_vtable_get_seat_pose;
    uint32_t off_world_material_rows;
    uint32_t off_ground_width;
    uint32_t off_shop_mode;
    uint32_t off_shop_on_site;
    bool vec_size_abi;                     /* {data, size, cap} vectors */
    bool site_dir_c_string;                /* Public 27535554 still carries a separate directory length. */
    uint32_t tool_owner_stride;            /* sizeof(ToolOwner): 0x18 legacy, 0x1C on 27601761 */
    uint32_t material_row_stride;          /* sizeof(TerrainMaterialRow): 0x170 legacy, 0x178 on 27601761 */
    uint32_t material_row_cut_offset;      /* TerrainMaterialRow cut_pa: 0xDC legacy, 0xE0 on 27601761 */
    uint32_t tree_stride;
    uint32_t tree_off_root_pos;
    uint32_t tree_off_standing;
    uint32_t tree_off_is_log;
    uint32_t tree_off_log_t0;
    uint32_t tree_off_log_t1;
    uint32_t tree_off_crush;
    uint32_t tree_off_torn;
    uint32_t tree_off_awake;
    uint32_t tree_off_pushed;
    uint32_t tree_off_owner;
    uint32_t tree_off_body_id;
    /* Optional heap-pointer indirections for World sub-structs moved out-of-line on 27634278+. */
    uint32_t off_world_grade_ptr;          /* World+ptr -> grade_areas/surfaces/revision/cfg block */
    uint32_t off_world_chains_ptr;         /* World+ptr -> chains vector header */
    uint32_t off_world_credits_ptr;        /* World+ptr -> economy block (+0x70 flag ? +0xA8 : +0x68) */
    uint32_t off_world_tool_owners_ptr;    /* World+ptr -> scratch/tool_owners block (27700264+) */
};

constexpr VehicleFrameworkBuildTable kBuild27700264 = {
    0xBEA9B4u,
    0xC372D0u, 0xC39170u, true, 0x7E56E0u, 0xABDBB0u, 0x14u,
    0x922F74u, 0x907090u,
    0xBFEAC1u, 0xBF69D0u, 0x68u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u}, 0x17515B0u,
    0x545C58u, 0x542760u,
    {0xB59CDCu, 0xB6101Au, 0xB67BDFu, 0xB6A302u}, 0x114E3C0u,
    0x92E4D4u, 0x1240A80u, 0x123AE53u,
    {0xB739C8u, 0xB73A26u, 0u}, 0xB67640u,
    0xD222E5u, 0xD0F5F0u,
    0xD09310u, 3u, {0xD0967Du, 0xD0976Du, 0xD34A14u, 0u},
    0xD13AD0u, {0xD145FEu, 0xD14616u, 0xD1545Cu, 0xD15909u, 0xD21C1Au, 0xD353C9u, 0xD353E0u, 0xD36BD3u, 0xD3F6E2u, 0xD3F7A2u, 0xD406C6u, 0xD40787u},
    0x4DE800u, 0x4FB5D0u, 0x4E1080u, 0x4EB500u, 0x4EE9D0u,
    0x1644720u, 0x1976850u, 0x194CA80u,
    0x1CFA250u, 0x1CFA180u, 0x1CF9830u,
    0x1B24D70u, 0x1B24C90u,
    -0x51440, 0x665C0u,
    0x120DEA0u, 0x1246060u, 0x171DFC0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x1718CB0u,
    0x173FA10u, 0x174C330u, 0x174C7C0u, 0x17AE390u, 0x1244100u, 0x1246040u, 0x120E050u, 0x1718AC0u,
    0x1714FE0u, 0x1718A50u, 0x1B5AD30u, 0xFA4360u, 0x3F90u,
    0x2C60u, 0x0u, 0x11B14u, 0x68u,
    0xEF80u, 0x11750u, 0x11820u, 0x11A4Cu, 0x11A50u, 0x11B18u, 0x7260u, 0x1058u, 0x1140u, 0x1204u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4E5100u, 0x610540u,
    0x10A44ADu, 0xDAFA00u, 0x10A44B5u, 0xCB3010u, 0x10A4DEAu, 0xD8BA40u,
    0x10A4690u, 0xC5C290u, 0xC5C413u, 0x61A15Du, 0x61B7E5u, 0x618AB0u, 0xC5C463u,
    -0x50A00, 0x12478B0u, 0x15E85B0u, 0x4EC4A0u,
    0x1BB8u, 0x121C2u, 0x12288u, 0x48u, 0x30u,
    0x8B6410u, 0x8B6C00u, 0x113CE50u, 0x1982840u, 0xC9DE90u,
    0x1B4A7E0u, 0x1B5AD90u, 0x17D8u,
    0x10A7141u, 0x12AC060u, 0x12A6E90u, 0x12A67F0u, 0x2D08u, 0x123C8u, 0x4E8u, 0x11A60u,
    0x4E6FB0u, 0x15CECE0u,
    0x15CF320u, 0x15D0920u, 0x15D2A90u, 0x15D34D0u,
    0x15D3FA0u, 0x15D4360u, 0x15D7070u, 0x15D75C0u, 0x1628C10u,
    0xBFC77Fu, 0xBE7AE0u, 0x9068u, 0x90D0u,
    0xDA38u, 0xD8F8u, 0x1103D90u, 0x1104960u, 0x110F510u, 0x110E930u,
    0x11C68u,
    0x1183195u, 0x1174060u, 0x117459Du, 0x1176FD3u, 0x1174CB3u,
    0x1179738u, 0x120EB80u, 0x118D87Fu, 0x125A8D0u, 0x1183870u, 0x1FE40u,
    0xC48A90u, 0x008u, 0x100u, 0x400u, 0x42Cu, 0xE33Cu,
    0xBE26F0u, 0xC00BD7u, 0xC01248u,
    0x160u, 0x13E8u, 0x9Cu, 0x88u, 0x290u,
    true, true, 0x1Cu, 0x178u, 0xE0u,
    0x300u, 0xE0u, 0x100u, 0x101u, 0x104u, 0x108u, 0x110u, 0x114u, 0x164u, 0x165u, 0x168u, 0x2E4u,
    0x910u, 0xDF60u, 0xE018u, 0x14A38u,
};

constexpr VehicleFrameworkBuildTable kBuild27634278 = {
    0xC473F4u,
    0xCA3830u, 0xCA56D0u, true, 0x7E7BE0u, 0xB2E100u, 0x14u,
    0x95AA07u, 0x92B620u,
    0xC676B8u, 0xC4FCB0u, 0x68u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u}, 0x182BD70u,
    0x5247AEu, 0x5212C0u,
    {0xBC336Bu, 0xBC4A64u, 0xBCAE0Fu, 0xBCCD9Bu}, 0x121AF30u,
    0x964C7Fu, 0x131ABE0u, 0x13134DDu,
    {0xBD6A27u, 0xBD6A91u, 0u}, 0xBCA8F0u,
    0xD93674u, 0xD8CEB0u,
    0xD79A80u, 3u, {0xD79DEDu, 0xD79EDDu, 0xDA5A55u, 0u},
    0xD83AB0u, {0xD84670u, 0xD84688u, 0xD8551Cu, 0xD859CBu, 0xD92FEEu, 0xDA7468u, 0xDA747Fu, 0xDA8D13u, 0xDB11EBu, 0xDB1262u},
    0x4BA730u, 0x4D7240u, 0x4BD010u, 0x4C2D10u, 0x4C8290u,
    0x171EEE0u, 0x1A982D0u, 0x1A6E1D0u,
    0x1E6BDB0u, 0x1E6BCE0u, 0x1E6B210u,
    0x1C97560u, 0x1C97480u,
    0x893A0, 0x1D2B80u,
    0x12E5540u, 0x13202F0u, 0x17F8780u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x17F3470u,
    0x181A1D0u, 0x1826AF0u, 0x1826F80u, 0x1888B50u, 0x131E340u, 0x131F200u, 0x12E56F0u, 0x17F3280u,
    0x17EF7A0u, 0x17F3210u, 0x1CC7330u, 0x10660B0u, 0x3FF8u,
    0x2D10u, 0x0u, 0x11B34u, 0x68u,
    0xEFD0u, 0x117A0u, 0x11870u, 0x11A84u, 0x11A88u, 0x11B38u, 0x7260u, 0x1060u, 0x1140u, 0x1200u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4C08B0u, 0x5EF060u,
    0x1167D75u, 0xE263D0u, 0x1167D7Du, 0xD1FA50u, 0x11686EAu, 0xDFF050u,
    0x1167F76u, 0xCC1E60u, 0xCC1FDFu, 0x5F873Fu, 0x5FA076u, 0x5F7380u, 0xCC2033u,
    0x89DC0, 0x1321A30u, 0x16C2D70u, 0x4C3D80u,
    0x1C48u, 0x121E2u, 0x122C0u, 0x48u, 0x30u,
    0x8DD630u, 0x8F7CA0u, 0x1210D10u, 0x1AA51A0u, 0xCF6C10u,
    0x1CB68C0u, 0x1CC7390u, 0x17D8u,
    0x116DC36u, 0x1383900u, 0x137E680u, 0x137DFE0u, 0x2DB8u, 0x12400u, 0x15C60u, 0x11A98u,
    0x4C0CD0u, 0x16A94A0u,
    0x16A9AE0u, 0x16AB0E0u, 0x16AD250u, 0x16ADC90u,
    0x16AE760u, 0x16AEB20u, 0x16B1830u, 0x16B1D80u, 0x17033D0u,
    0xC6531Au, 0xC444F0u, 0x9068u, 0x90D0u,
    0xDA70u, 0xD930u, 0x11E5480u, 0x11E6080u, 0x11D9D20u, 0x11D9990u,
    0x11C88u,
    0x1259A7Eu, 0x1249DF0u, 0x124A336u, 0x124A412u, 0x124A7A9u,
    0x1250657u, 0x12E6260u, 0x1264DBFu, 0x132E390u, 0x125A190u, 0x21FE0u,
    0xCB37B0u, 0x008u, 0x100u, 0x400u, 0x42Cu, 0xE37Cu,
    0xC40790u, 0xC6959Cu, 0xC699D5u,
    0x160u, 0x1488u, 0x9Cu, 0x88u, 0x290u,
    true, true, 0x1Cu, 0x178u, 0xE0u,
    0x300u, 0xE0u, 0x100u, 0x101u, 0x104u, 0x108u, 0x110u, 0x114u, 0x164u, 0x165u, 0x168u, 0x2E4u,
    0x950u, 0xDFA0u, 0xE058u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27601761 = {
    0xC417B4u,
    0xCA8C20u, 0xCAA890u, true, 0x7E0120u, 0xB27680u, 0x14u,
    0x952F17u, 0x9237E0u,
    0xC61948u, 0xC4A070u, 0x68u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u}, 0x1809D30u,
    0x51E2AEu, 0x51ADC0u,
    {0xBBCD20u, 0xBBE424u, 0xBC47CFu, 0xBC675Bu}, 0x11F8CF0u,
    0x95D259u, 0x12F8BA0u, 0x12F145Du,
    {0xBD02E7u, 0xBD0351u, 0u}, 0xBC42B0u,
    0xDCB33Du, 0xDC5190u,
    0xDA9F20u, 4u, {0xDB9EDEu, 0xDBA05Fu, 0xDBA14Du, 0xDBB48Eu},
    0xDB64D0u, {0xDB701Cu, 0xDB74BCu, 0xDB76C9u, 0xDB76DFu, 0xDC9B76u, 0xDDC6C3u, 0xDDC6DAu, 0xDDDEF3u, 0xDE547Bu, 0xDE54F2u},
    0x4B43B0u, 0x4D0D60u, 0x4B6080u, 0x4BC7F0u, 0x4C1D90u,
    0x16FCEA0u, 0x1A74B90u, 0x1A4AA90u,
    0x1E448B0u, 0x1E447E0u, 0x1E43D10u,
    0x1C73EA0u, 0x1C73DC0u,
    0x67360, 0x1ADB60u,
    0x12C3500u, 0x12FE2B0u, 0x17D6740u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x17D1430u,
    0x17F8190u, 0x1804AB0u, 0x1804F40u, 0x1866B10u, 0x12FC300u, 0x12FD1C0u, 0x12C36B0u, 0x17D1240u,
    0x17CD760u, 0x17D11D0u, 0x1CA2330u, 0x1062440u, 0x5548u,
    0x4260u, 0xF6B0u, 0x13A74u, 0xFC10u,
    0x10D10u, 0x134E0u, 0x135B0u, 0x139ACu, 0x139B0u, 0x13A78u, 0x7260u, 0x1060u, 0x1140u, 0x1200u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4BA3F0u, 0x5E75F0u,
    0x11443F2u, 0xD5E860u, 0x11443FAu, 0xD60870u, 0x1144D9Fu, 0xE37B30u,
    0x11445F6u, 0xCD7820u, 0xCD799Bu, 0x5F0CCFu, 0x5F2606u, 0x5EF910u, 0xCD79EDu,
    0x67D80, 0x12FF9F0u, 0x16A0D30u, 0x4BD850u,
    0x3198u, 0x14172u, 0x14250u, 0x48u, 0x30u,
    0x8D5B70u, 0x8F01E0u, 0x11E3CB0u, 0x1A81A80u, 0xD24940u,
    0x1C918C0u, 0x1CA2390u, 0x17D8u,
    0x114A2F3u, 0x13618C0u, 0x135C640u, 0x135BFA0u, 0x4308u, 0x14500u, 0x241C0u, 0x139C0u,
    0x4BA7C0u, 0x1687460u,
    0x1687AA0u, 0x16890A0u, 0x168B210u, 0x168BC50u,
    0x168C720u, 0x168CAE0u, 0x168F7F0u, 0x168FD40u, 0x16E1390u,
    0xC5F602u, 0xC3E8A0u, 0x9068u, 0x90D0u,
    0xF0A0u, 0xEF68u, 0x11B6360u, 0x11B6C80u, 0x11ACC60u, 0x11AC8E0u,
    0x13BC8u,
    0x12373BEu, 0x1227730u, 0x1227C76u, 0x1227D52u, 0x12280E9u,
    0x122DF97u, 0x12C4220u, 0x1242AAEu, 0x130C350u, 0x1237AD0u, 0x21FE0u,
    0xCBDE20u, 0xF08u, 0x1008u, 0x1308u, 0x1334u, 0x100B4u,
    0xC39810u, 0xC6392Eu, 0xC63D5Bu,
    0x160u, 0x29D8u, 0x9Cu, 0x88u, 0x290u,
    true, true, 0x1Cu, 0x178u, 0xE0u,
    0x300u, 0xE0u, 0x100u, 0x101u, 0x104u, 0x108u, 0x110u, 0x114u, 0x164u, 0x165u, 0x168u, 0x2E4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27535554 = {
    0xC9D1F4u,
    0xD17C40u, 0xD196A0u, true, 0x7FF580u, 0xB83820u, 0x14u,
    0x973FA7u, 0x946BB0u,
    0xCBAA98u, 0xCA4230u, 0x68u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u}, 0x187C9B0u,
    0x50F76Eu, 0x50C280u,
    {0xC15960u, 0xC17084u, 0xC1D33Fu, 0xC1F2DBu}, 0x126F670u,
    0x97DF84u, 0x13753F0u, 0x1371751u,
    {0xC28E37u, 0xC28EA1u, 0u}, 0xC1CE20u,
    0xE50FDDu, 0xE3F210u,
    0xE17AE0u, 4u, {0xE2A57Eu, 0xE2A6FFu, 0xE2A7EDu, 0xE39DBEu},
    0xE24950u, {0xE253FCu, 0xE2589Cu, 0xE25AA9u, 0xE25ABFu, 0xE421C3u, 0xE421DAu, 0xE439F3u, 0xE47883u, 0xE478FAu, 0xE4F816u},
    0x4ABCA0u, 0x4C7400u, 0x4AE1A0u, 0x4B3C70u, 0x4B8D80u,
    0x176FB20u, 0x1AF7190u, 0x1ACCF10u,
    0x1F1CF50u, 0x1F1CE80u, 0x1F1C3D0u,
    0x1CFAA80u, 0x1CFA9A0u,
    0xD9FE0u, 0x234FA0u,
    0x133C440u, 0x137AAF0u, 0x18493C0u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x18440B0u,
    0x186AE10u, 0x1877730u, 0x1877BC0u, 0x18D9790u, 0x1378B40u, 0x1379A00u, 0x133C5F0u, 0x1843EC0u,
    0x18403E0u, 0x1843E50u, 0x1D296B0u, 0x10DA490u, 0x5D20u,
    0x4A40u, 0x10F70u, 0x15C14u, 0x114D0u,
    0x125B0u, 0x15690u, 0x15760u, 0x15B5Cu, 0x15B60u, 0x15C18u, 0x7260u, 0x1048u, 0x1140u, 0x1200u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4B18E0u, 0x5F4760u,
    0x11B9332u, 0xDCE070u, 0x11B933Au, 0xDD0080u, 0x11B9CDFu, 0xEA53E0u,
    0x11B9536u, 0xD43800u, 0xD4397Bu, 0x5FDBF9u, 0x5FF86Cu, 0x5FC950u, 0xD439C6u,
    0xDAA00u, 0x137C230u, 0x17139B0u, 0x4B4D00u,
    0x3978u, 0x163BAu, 0x16498u, 0x48u, 0x30u,
    0x8F9FB0u, 0x914620u, 0x125A4B0u, 0x1B06810u, 0xD8BAB0u,
    0x1D179A0u, 0x1D29710u, 0x17D8u,
    0x11BF27Eu, 0x13D4800u, 0x13CF580u, 0x13CEEE0u, 0x4AC8u, 0x16748u, 0x268B0u, 0x15B70u,
    0x4B1CA0u, 0x16FA0E0u,
    0x16FA720u, 0x16FBD20u, 0x16FDE90u, 0x16FE8D0u,
    0x16FF3A0u, 0x16FF760u, 0x1702470u, 0x17029C0u, 0x1754010u,
    0xCB873Au, 0xC9A310u, 0x9068u, 0x90D0u,
    0x10960u, 0x10828u, 0x122B120u, 0x122BA40u, 0x12206C0u, 0x12202D0u,
    0x15D68u,
    0x12AEBCEu, 0x129EB10u, 0x129F0F6u, 0x129F1D2u, 0x129F569u,
    0x12A5589u, 0x133CF80u, 0x12BA0FEu, 0x1387960u, 0x12AF2E0u, 0x25BC0u,
    0xD2B4C0u, 0x1650u, 0x1750u, 0x1A50u, 0x1A7Cu, 0x11934u,
    0xC950B0u, 0xCBCC84u, 0xCBC98Fu,
    0x158u, 0x31B8u, 0x9Cu, 0x88u, 0x290u,
    true, false, 0x18u, 0x178u, 0xE0u,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27489676 = {
    0xCC1FB4u,
    0xD412E0u, 0xD42230u, true, 0x7F6630u, 0xBA34C0u, 0x14u,
    0x98E077u, 0x95B020u,
    0xCE3BC2u, 0xCC9530u, 0x68u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u}, 0x18DC830u,
    0x4E81DEu, 0x4E4DA0u,
    {0xC3C390u, 0xC3DAA3u, 0xC45870u, 0xC46E21u}, 0x12D8E50u,
    0x998C92u, 0x13D5C20u, 0x13D1661u,
    {0xC520B3u, 0xC52121u, 0u}, 0xC44D20u,
    0xE74B7Cu, 0xE741B0u,
    0xE48150u, 4u, {0xE5C14Eu, 0xE5C2CFu, 0xE5C3BDu, 0xE5D9F4u},
    0xE78000u, {0xE78AFCu, 0xE78F9Cu, 0xE7AC39u, 0xE7AC50u, 0xE7BCE7u, 0xE7BCFEu, 0xE813DAu, 0xE81D87u, 0xE85E70u, 0u},
    0x4846F0u, 0x49F760u, 0x487090u, 0x48C8A0u, 0x4926C0u,
    0x17CF9A0u, 0x1AC7050u, 0x1A9CDD0u,
    0x1F1CD30u, 0x1F1CC60u, 0x1F1C1B0u,
    0x1CFCED0u, 0x1CFCDF0u,
    0x139E60, 0x233F80u,
    0x139AE40u, 0x13DB330u, 0x18A9240u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x18A3F30u,
    0x18CAC90u, 0x18D75B0u, 0x18D7A40u, 0x1939610u, 0x13D9380u, 0x13DA240u, 0x139AFF0u, 0x18A3D40u,
    0x18A0260u, 0x18A3CD0u, 0x1D286B0u, 0x11366A0u, 0x5D90u,
    0x4AB0u, 0x10CB0u, 0x15954u, 0x11210u,
    0x122F0u, 0x153D0u, 0x154A0u, 0x1589Cu, 0x158A0u, 0x15958u, 0x7240u, 0x1028u, 0x1120u, 0x11E0u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x48A2A0u, 0x5CAB60u,
    0x1222D5Fu, 0xDFBC40u, 0x1222D67u, 0xDFE1E0u, 0x1224204u, 0xED55B0u,
    0x1222F50u, 0xD68F20u, 0xD690ADu, 0x5D44E0u, 0x5D7769u, 0x5D2E20u, 0xD690F7u,
    0x13A880, 0x13DCA70u, 0x1773830u, 0x48D990u,
    0x39F0u, 0x160FAu, 0x161D8u, 0x48u, 0x30u,
    0x9045B0u, 0x91DFF0u, 0x12C10B0u, 0x1AD6FE0u, 0xDB6000u,
    0x1D169A0u, 0x1D28710u, 0x17B8u,
    0x12269D2u, 0x1430B20u, 0x142A960u, 0x142A100u, 0x4B38u, 0x16488u, 0x26280u, 0x158B0u,
    0x48A8C0u, 0x1759F60u,
    0x175A5A0u, 0x175BBA0u, 0x175DD10u, 0x175E750u,
    0x175F220u, 0x175F5E0u, 0x17622F0u, 0x1762840u, 0x17B3E90u,
    0xCE1628u, 0xCBEE50u, 0x9068u, 0x90D0u,
    0x106A0u, 0x10568u, 0x1295C60u, 0x1296980u, 0x128A160u, 0x1289480u,
    0x15AA8u,
    0x1316B4Eu, 0x1306B70u, 0x1307156u, 0x13072E7u, 0x1307689u,
    0x130D431u, 0x139B980u, 0x13220F6u, 0x13E7740u, 0x1317260u, 0x1FB50u,
    0xD54C80u, 0x1650u, 0x1750u, 0x1A50u, 0x1A7Cu, 0x11674u,
    0xCB9810u, 0xCE5D97u, 0xCE634Du,
    0x158u, 0x3238u, 0x9Cu, 0x88u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27427751 = {
    0xCB78E4u,
    0xD35660u, 0xD365B0u, true, 0x7EC4B0u, 0xB98BA0u, 0x14u,
    0x983917u, 0x9501A0u,
    0xCD949Cu, 0xCBEE70u, 0x60u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u}, 0x18C6470u,
    0x4DDDDEu, 0x4DA9A0u,
    {0xC31CD0u, 0xC333E3u, 0xC3B1B0u, 0xC3C761u}, 0x12C35D0u,
    0x98E4DAu, 0x13BFFE0u, 0x13BBA21u,
    {0xC479F3u, 0xC47A61u, 0u}, 0xC3A660u,
    0xE6475Cu, 0xE63DF0u,
    0xE37ED0u, 4u, {0xE4BFCEu, 0xE4C14Fu, 0xE4C23Du, 0xE4D874u},
    0xE67BA0u, {0xE686FCu, 0xE68B9Cu, 0xE6A9A9u, 0xE6A9BFu, 0xE6BA07u, 0xE6BA1Eu, 0xE710DAu, 0xE71A87u, 0xE75B70u, 0u},
    0x47A330u, 0x47C1E0u, 0x47CCD0u, 0x4824E0u, 0x488300u,
    0x17B95E0u, 0x1AB0790u, 0x1A86510u,
    0x1F04A70u, 0x1F049A0u, 0x1F03EF0u,
    0x1CE5A90u, 0x1CE59B0u,
    0x124220, 0x21CF80u,
    0x1385200u, 0x13C56F0u, 0x1892E80u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x188DB70u,
    0x18B48D0u, 0x18C11F0u, 0x18C1680u, 0x1923250u, 0x13C3740u, 0x13C4600u, 0x13853B0u, 0x188D980u,
    0x1889EA0u, 0x188D910u, 0x1D11670u, 0x1124020u, 0x5D70u,
    0x4A90u, 0x10C70u, 0x158B4u, 0x111D0u,
    0x12290u, 0x15320u, 0x153F0u, 0x157ECu, 0x157F0u, 0x158B8u, 0x7200u, 0xFE8u, 0x10E0u, 0x11A0u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x47FEE0u, 0x5C08E0u,
    0x120D4BFu, 0xDF00C0u, 0x120D4C7u, 0xDF2660u, 0x120E744u, 0xEC5AF0u,
    0x120D6B0u, 0xD5E6A0u, 0xD5E82Du, 0x5CA260u, 0x5CD4B9u, 0x5C8BA0u, 0xD5E877u,
    0x1244C0, 0x13C6E30u, 0x175D470u, 0x4835D0u,
    0x39D0u, 0x1605Au, 0x16138u, 0x48u, 0x30u,
    0x8FA430u, 0x913E70u, 0x12AB830u, 0x1AC0500u, 0xDAA490u,
    0x1CFF9A0u, 0x1D116D0u, 0x1778u,
    0x12110A5u, 0x141AEE0u, 0x1414D20u, 0x14144C0u, 0x4B18u, 0x163E8u, 0x261C0u, 0x15800u,
    0x480500u, 0x1743BA0u,
    0x17441E0u, 0x17457E0u, 0x1747950u, 0x1748390u,
    0x1748E60u, 0x1749220u, 0x174BF30u, 0x174C480u, 0x179DAD0u,
    0xCD6F37u, 0xCB4790u, 0x9068u, 0x90D0u,
    0x10660u, 0x10528u, 0x12803E0u, 0x1281100u, 0x12748E0u, 0x1273C00u,
    0x15A08u,
    0x1300D7Eu, 0x12F0CF0u, 0x12F12D6u, 0x12F1467u, 0x12F184Eu,
    0x12F7722u, 0x1385D40u, 0x130C4F6u, 0x13D1B00u, 0x1301490u, 0x1D880u,
    0xD48EC0u, 0x1630u, 0x1730u, 0x1A30u, 0x1A5Cu, 0x11634u,
    0xCAF150u, 0xCDBA23u, 0xCDBCD6u,
    0x158u, 0x3218u, 0x9Cu, 0x88u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27397682 = {
    0xCA7FA4u,
    0xD25AA0u, 0xD269F0u, true, 0x7DEC70u, 0xB89460u, 0x14u,
    0x975497u, 0x9425C0u,
    0xCC9B5Cu, 0xCAF530u, 0x60u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u}, 0x18A4B70u,
    0x4D145Eu, 0x4CE020u,
    {0xC22510u, 0xC23C23u, 0xC2B9F0u, 0xC2CFA1u}, 0x12A8850u,
    0x9800D6u, 0x139EA00u, 0x139A098u,
    {0xC380B3u, 0xC38121u, 0u}, 0xC2AEA0u,
    0xE5393Cu, 0xE52F70u,
    0xE27110u, 4u, {0xE3B10Eu, 0xE3B28Fu, 0xE3B37Du, 0xE3C9B4u},
    0xE56DC0u, {0xE578BCu, 0xE57D5Cu, 0xE599F9u, 0xE59A10u, 0xE5AAA7u, 0xE5AABEu, 0xE605DAu, 0xE60F87u, 0xE65070u, 0u},
    0x46ED60u, 0x470640u, 0x471130u, 0x476940u, 0x47C780u,
    0x1797CE0u, 0x1A8E050u, 0x1A63DD0u,
    0x1EDFD30u, 0x1EDFC60u, 0x1EDF1B0u,
    0x1CC2B90u, 0x1CC2AB0u,
    0x102920, 0x1F9EC0u,
    0x136B780u, 0x13A40F0u, 0x1871580u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x186C270u,
    0x1892FD0u, 0x189F8F0u, 0x189FD80u, 0x1901950u, 0x13A2140u, 0x13A3000u, 0x136B930u, 0x186C080u,
    0x18685A0u, 0x186C010u, 0x1CEE5B0u, 0x110F3E0u, 0x5D58u,
    0x4A90u, 0x10B50u, 0x156F4u, 0x110B0u,
    0x12120u, 0x15170u, 0x15240u, 0x1563Cu, 0x15640u, 0x156F8u, 0x7200u, 0xFE8u, 0x10E0u, 0x11A0u,
    0x1460u, 0x1468u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x474340u, 0x5B3820u,
    0x11F319Fu, 0xDDF300u, 0x11F31A7u, 0xDE18A0u, 0x11F43E0u, 0xEB4D30u,
    0x11F3390u, 0xD4EAE0u, 0xD4EC6Du, 0x5BD1A0u, 0x5C03F9u, 0x5BBAE0u, 0xD4ECB7u,
    0x102BC0, 0x13A5830u, 0x173BB70u, 0x477A10u,
    0x39D0u, 0x15E9Au, 0x15F78u, 0x48u, 0x30u,
    0x8ECBF0u, 0x906630u, 0x1290AB0u, 0x1A9DCB0u, 0xD9ACC0u,
    0x1CDC900u, 0x1CEE610u, 0x1778u,
    0x11F6B08u, 0x13F95E0u, 0x13F3420u, 0x13F2BC0u, 0x4B00u, 0x16228u, 0x25D80u, 0x15650u,
    0x474960u, 0x17222A0u,
    0x17228E0u, 0x1723EE0u, 0x1726050u, 0x1726A90u,
    0x1727560u, 0x1727920u, 0x172A630u, 0x172AB80u, 0x177C1D0u,
    0xCC75F7u, 0xCA4E50u, 0x9068u, 0x90D0u,
    0x10540u, 0x10408u, 0x1265660u, 0x1266380u, 0x1259B60u, 0x1258E80u,
    0x15848u,
    0x12E749Eu, 0x12D6B00u, 0x12D70E6u, 0x12D7277u, 0x12D765Eu,
    0x12DDEB3u, 0x136C2C0u, 0x12F2C36u, 0x13B01F0u, 0x12E7BB0u, 0x1DB00u,
    0xD39300u, 0x1630u, 0x1730u, 0x1A30u, 0x1A5Cu, 0x114CCu,
    0xC9F810u, 0xCCC0E3u, 0xCCC396u,
    0x158u, 0x3218u, 0x9Cu, 0x88u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27366926 = {
    0xC3FB24u,
    0xCBC380u, 0xCBD2D0u, true, 0x794E30u, 0xB23860u, 0x14u,
    0x911B58u, 0x8F2980u,
    0xC61804u, 0xC470B0u, 0x60u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u}, 0x1803730u,
    0x4997EEu, 0x4962C0u,
    {0xBBBE5Fu, 0xBBD564u, 0xBC4E30u, 0xBC63A1u}, 0x121F050u,
    0x91C1C5u, 0x12F2980u, 0x12F5E37u,
    {0xBD08B3u, 0xBD0921u, 0u}, 0xBC42E0u,
    0xDE40FCu, 0xDE3730u,
    0xDB7B10u, 4u, {0xDCB8CEu, 0xDCBA4Fu, 0xDCBB3Du, 0xDCD174u},
    0xDE7580u, {0xDE807Cu, 0xDE851Cu, 0xDEA329u, 0xDEA33Fu, 0xDEB387u, 0xDEB39Eu, 0xDF0E5Au, 0xDF1807u, 0xDF58F0u, 0u},
    0x437A20u, 0x439300u, 0x439DF0u, 0x43F3A0u, 0x445180u,
    0x16F69A0u, 0x19E9C50u, 0x19BFB50u,
    0x1E20C10u, 0x1E20B40u, 0x1E20080u,
    0x1C0E890u, 0x1C0E7B0u,
    0x615E0, 0x144E80u,
    0x12DE280u, 0x1303770u, 0x17D0140u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x17CAE30u,
    0x17F1B90u, 0x17FE4B0u, 0x17FE940u, 0x1860510u, 0x13017C0u, 0x1302680u, 0x12DE430u, 0x17CAC40u,
    0x17C7160u, 0x17CABD0u, 0x1C39530u, 0x108A600u, 0x5CF0u,
    0x4A20u, 0x10A90u, 0x155B4u, 0x10FE8u,
    0x11FF0u, 0x15040u, 0x15110u, 0x154ECu, 0x154F0u, 0x155B8u, 0x71E0u, 0xFE0u, 0x10C0u, 0x1180u,
    0x1460u, 0x1468u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x43CDC0u, 0x578A20u,
    0x116913Fu, 0xD711C0u, 0x1169147u, 0xD73760u, 0x116A2E0u, 0xE3BD30u,
    0x1169328u, 0xCE5960u, 0xCE5AEDu, 0x5823A0u, 0x5855F9u, 0x580CE0u, 0xCE5B37u,
    0x61780, 0x1304EB0u, 0x169A830u, 0x440470u,
    0x3990u, 0x15CAAu, 0x15D88u, 0x48u, 0x30u,
    0x89F8B0u, 0x8B6970u, 0x12072B0u, 0x19F9180u, 0xD1DEB0u,
    0x1C27900u, 0x1C39590u, 0x1758u,
    0x116C5C9u, 0x1358CA0u, 0x1352AE0u, 0x1352280u, 0x4A90u, 0x16038u, 0x25AA8u, 0x15500u,
    0x43D3E0u, 0x1680F60u,
    0x16815A0u, 0x1682BA0u, 0x1684D10u, 0x1685750u,
    0x1686220u, 0x16865E0u, 0x16892F0u, 0x1689840u, 0x16DAE90u,
    0xC5F26Du, 0xC3C9D0u, 0x9068u, 0x90D0u,
    0x10488u, 0x10350u, 0x11DBFE0u, 0x11DCD00u, 0x11D0900u, 0x11CFC20u,
    0x15708u,
    0x125D4EEu, 0x124C4C0u, 0x124CAA6u, 0x124CC37u, 0x124D01Cu,
    0x12538FCu, 0x12DEDC0u, 0x1269E56u, 0x130F940u, 0x125DC00u, 0x1D980u,
    0xCD0910u, 0x1610u, 0x1710u, 0x1A10u, 0x1A3Cu, 0x11394u,
    0xC373A0u, 0xC638ACu, 0xC63F4Du,
    0x148u, 0x31D8u, 0xB4u, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27314317 = {
    0xBE3FE4u,
    0xC60440u, 0xC61390u, true, 0x7468F0u, 0xACF400u, 0x14u,
    0x8BA428u, 0x8A2720u,
    0xC05CC4u, 0xBEB570u, 0x60u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u}, 0x179C4F0u,
    0x460D7Eu, 0x45D890u,
    {0xB5FF1Fu, 0xB61664u, 0xB699D0u, 0xB6A79Au}, 0x11C35D0u,
    0x8C50ADu, 0x128AF00u, 0x128F120u,
    {0xB74F83u, 0xB74FF1u, 0u}, 0xB683E0u,
    0xD87DDCu, 0xD87470u,
    0xD5B710u, 4u, {0xD6F60Eu, 0xD6F78Fu, 0xD6F87Du, 0xD70EB4u},
    0xD8B220u, {0xD8BD1Cu, 0xD8C1BCu, 0xD8DFE9u, 0xD8DFFFu, 0xD8F047u, 0xD8F05Eu, 0xD94B1Au, 0xD954C7u, 0xD995B0u, 0u},
    0x3FE260u, 0x3FFB40u, 0x400630u, 0x405BE0u, 0x40B9C0u,
    0x168F760u, 0x1981D10u, 0x1957C10u,
    0x1DB0370u, 0x1DB02A0u, 0x1DAF7E0u,
    0x1BA5BD0u, 0x1BA5AF0u,
    -0x5C60, 0xDADE0u,
    0x1276800u, 0x129C030u, 0x1768F00u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1763BF0u,
    0x178A950u, 0x1797270u, 0x1797700u, 0x17F92D0u, 0x129A080u, 0x129AF40u, 0x12769B0u, 0x1763A00u,
    0x175FF20u, 0x1763990u, 0x1BCF430u, 0x102EF00u, 0x5CF0u,
    0x4A20u, 0x11110u, 0x15C34u, 0x11668u,
    0x12670u, 0x156C0u, 0x15790u, 0x15B7Cu, 0x15B80u, 0x15C38u, 0x71E0u, 0xFE0u, 0x10C0u, 0x1180u,
    0x1440u, 0x1448u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x403600u, 0x53D970u,
    0x110D13Fu, 0xD15080u, 0x110D147u, 0xD17620u, 0x110E300u, 0xDDFA90u,
    0x110D328u, 0xC897E0u, 0xC8996Du, 0x5471E0u, 0x54A3F9u, 0x545C30u, 0xC899B7u,
    -0x5AC0, 0x129D770u, 0x16335F0u, 0x406CB0u,
    0x3990u, 0x1632Au, 0x16408u, 0x48u, 0x30u,
    0x84FCF0u, 0x866DB0u, 0x11AB830u, 0x1991190u, 0xCC2230u,
    0x1BBD900u, 0x1BCF490u, 0x1758u,
    0x1110587u, 0x12F1A60u, 0x12EB8A0u, 0x12EB040u, 0x4A90u, 0x166B8u, 0x267A8u, 0x15B90u,
    0x403C20u, 0x1619D20u,
    0x161A360u, 0x161B960u, 0x161DAD0u, 0x161E510u,
    0x161EFE0u, 0x161F3A0u, 0x16220B0u, 0x1622600u, 0x1673C50u,
    0xC0372Du, 0xBE0E90u, 0x9068u, 0x90D0u,
    0x10B08u, 0x109D0u, 0x1180560u, 0x1181280u, 0x1174E80u, 0x11741A0u,
    0x15D88u,
    0x11FEF9Du, 0x11EEAC0u, 0x11EF072u, 0x11EF1FFu, 0x11EF5E4u,
    0x11F558Du, 0x1277340u, 0x120BAD6u, 0x12A8150u, 0x11FF630u, 0x1EC80u,
    0xC749D0u, 0x1610u, 0x1710u, 0x1A10u, 0x1A3Cu, 0x11A14u,
    0xBDB860u, 0xC07D6Cu, 0xC0840Du,
    0x128u, 0x31D8u, 0xB4u, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27290801 = {
    0xBCC184u,
    0xC541A0u, 0xC550F0u, true, 0x72F7B0u, 0xAB75C0u, 0x14u,
    0x8A2628u, 0x88A920u,
    0xBEDE84u, 0xBD3730u, 0x60u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u}, 0x178DBF0u,
    0x45227Eu, 0x44ED90u,
    {0xB480DFu, 0xB49824u, 0xB51B90u, 0xB5295Au}, 0x11B48D0u,
    0x8AD2ADu, 0x127C600u, 0x1280820u,
    {0xB5D143u, 0xB5D1B1u, 0u}, 0xB505A0u,
    0xD7AC3Cu, 0xD7A270u,
    0xD4E590u, 4u, {0xD6240Eu, 0xD6258Fu, 0xD6267Du, 0xD63CB4u},
    0xD7E0C0u, {0xD7EBBCu, 0xD7F05Cu, 0xD80E69u, 0xD80E7Fu, 0xD81EC7u, 0xD81EDEu, 0xD8799Au, 0xD88347u, 0xD8C010u, 0u},
    0x3EF760u, 0x409E00u, 0x3F1B30u, 0x3F70E0u, 0x3FCEC0u,
    0x1680E60u, 0x1971910u, 0x1947810u,
    0x1D9F110u, 0x1D9F040u, 0x1D9E580u,
    0x1B95DD0u, 0x1B95CF0u,
    -0x14560, 0xCAE20u,
    0x1267F00u, 0x128D730u, 0x175A600u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x17552F0u,
    0x177C050u, 0x1788970u, 0x1788E00u, 0x17EA9D0u, 0x128B780u, 0x128C640u, 0x12680B0u, 0x1755100u,
    0x1751620u, 0x1755090u, 0x1BBF470u, 0x1020880u, 0x5CD0u,
    0x4A00u, 0x110F0u, 0x15C14u, 0x11648u,
    0x12650u, 0x156A0u, 0x15770u, 0x15B5Cu, 0x15B60u, 0x15C18u, 0x71C0u, 0xFC0u, 0x10A0u, 0x1160u,
    0x1440u, 0x1448u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x3F4B00u, 0x5236F0u,
    0x10FE4DDu, 0xD09780u, 0x10FE4E5u, 0xD0BD20u, 0x10FF680u, 0xDD2AF0u,
    0x10FE6C8u, 0xC7DA80u, 0xC7DC92u, 0x52CF60u, 0x530179u, 0x52B9B0u, 0xC7DCDCu,
    -0x143C0, 0x128EE70u, 0x1624CF0u, 0x3F81B0u,
    0x3990u, 0x1630Au, 0x163E8u, 0x48u, 0x30u,
    0x838BB0u, 0x84FC30u, 0x119CB30u, 0x1980A90u, 0xCB6930u,
    0x1BAD900u, 0x1BBF4D0u, 0x1738u,
    0x1101C02u, 0x12E3160u, 0x12DCFA0u, 0x12DC740u, 0x4A70u, 0x16698u, 0x26788u, 0x15B70u,
    0x3F5120u, 0x160B420u,
    0x160BA60u, 0x160D060u, 0x160F1D0u, 0x160FC10u,
    0x16106E0u, 0x1610AA0u, 0x16137B0u, 0x1613D00u, 0x1665350u,
    0xBEB8EDu, 0xBC9050u, 0x9068u, 0x90D0u,
    0x10AE8u, 0x109B0u, 0x1171860u, 0x1172580u, 0x1166180u, 0x11654A0u,
    0x15D68u,
    0x11F098Eu, 0x11E0520u, 0x11E0AD2u, 0x11E0C5Fu, 0x11E1044u,
    0x11E6FCDu, 0x1268A40u, 0x11FD316u, 0x1299850u, 0x11F10A0u, 0x1EC40u,
    0xC68790u, 0x1610u, 0x1710u, 0x1A10u, 0x1A3Cu, 0x119F4u,
    0xBC3A20u, 0xBEFF2Cu, 0xBF05CDu,
    0x120u, 0x31D8u, 0x9Cu, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27267753 = {
    0xB92204u,
    0xC1A0E0u, 0xC1B030u, true, 0x6F6870u, 0xA7DF40u, 0x14u,
    0x869676u, 0x8517E0u,
    0xBB3EC4u, 0xB997B0u, 0x60u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0x41AF7Eu, 0x417A90u,
    {0xB0E11Fu, 0xB0F864u, 0xB17BD0u, 0xB1899Au}, 0x1178610u,
    0x872619u, 0x123A240u, 0x123E427u,
    {0xB23183u, 0xB231F1u, 0u}, 0xB165E0u,
    0xD402DCu, 0xD3F930u,
    0xD13DD0u, 4u, {0xD27C4Eu, 0xD27DCFu, 0xD27EBDu, 0xD2905Du},
    0xD43790u, {0xD4428Cu, 0xD4472Cu, 0xD463B9u, 0xD463CFu, 0xD47427u, 0xD4743Eu, 0xD4CF1Au, 0xD4D8C7u, 0xD51590u, 0u},
    0x3B8460u, 0x3B9D40u, 0x3BA830u, 0x3BFDE0u, 0x3C5BC0u,
    0x16418E0u, 0x19325D0u, 0x19084D0u,
    0x1D5AB50u, 0x1D5AA80u, 0x1D59FC0u,
    0x1B55210u, 0x1B55130u,
    -0x53AE0, 0x8AE20u,
    0x1225B40u, 0x124CF30u, 0x171B080u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1715D70u,
    0x173CAD0u, 0x17493F0u, 0x1749880u, 0x17AB450u, 0x124AF80u, 0x124BE40u, 0x1225CF0u, 0x1715B80u,
    0x17120A0u, 0x1715B10u, 0x1B7F450u, 0xFE5D40u, 0x5CB0u,
    0x49E0u, 0x110D0u, 0x15BF4u, 0x11628u,
    0x12630u, 0x15680u, 0x15750u, 0x15B3Cu, 0x15B40u, 0x15BF8u, 0x71C0u, 0xFC0u, 0x10A0u, 0x1160u,
    0x1440u, 0x1448u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x3BD800u, 0x4EB130u,
    0x10C2CBFu, 0xCCF100u, 0x10C2CC7u, 0xCD1500u, 0x10C4140u, 0xD98070u,
    0x10C2EA8u, 0xC438C0u, 0xC43AD2u, 0x4F49A0u, 0x4F7B76u, 0x4F33F0u, 0xC43B1Cu,
    -0x53940, 0x124E670u, 0x15E5770u, 0x3C0EB0u,
    0x3970u, 0x162EAu, 0x163C8u, 0x48u, 0x30u,
    0x7FFAB0u, 0x816B30u, 0x1160870u, 0x1941DF0u, 0xC7C1F0u,
    0x1B6D900u, 0x1B7F4B0u, 0x1738u,
    0x10C63A9u, 0x12A3BE0u, 0x129DA20u, 0x129D1C0u, 0x4A50u, 0x16678u, 0x26768u, 0x15B50u,
    0x3BDE20u, 0x15CBEA0u,
    0x15CC4E0u, 0x15CDAE0u, 0x15CFC50u, 0x15D0690u,
    0x15D1160u, 0x15D1520u, 0x15D4230u, 0x15D4780u, 0x1625DD0u,
    0xBB192Du, 0xB8F0D0u, 0x9068u, 0x90D0u,
    0x10AC8u, 0x10990u, 0x1135660u, 0x1136380u, 0x1129F80u, 0x11292A0u,
    0x15D48u,
    0x11B463Du, 0x11A4260u, 0x11A4818u, 0x11A49A7u, 0x11A4E17u,
    0x11AAD0Du, 0x1226680u, 0x11C1156u, 0x125CD40u, 0x11B4CD0u, 0x1EE80u,
    0xC2E650u, 0x1610u, 0x1710u, 0x1A10u, 0x1A3Cu, 0x119D4u,
    0xB89AA0u, 0xBB5F6Cu, 0xBB660Du,
    0x118u, 0x31B8u, 0x9Cu, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27184849 = {
    0xC0B044u,
    0xC966A0u, 0xC97550u, false, 0x647610u, 0xA22CB0u, 0x14u,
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
    0x73200, 0x780E0u,
    0x12DDBA0u, 0x1308B90u, 0x17E1D00u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x17DC9F0u,
    0x1803750u, 0x1810070u, 0x1810500u, 0x18720D0u, 0x1306BF0u, 0x1307AC0u, 0x12DDD50u, 0x17DC800u,
    0x17D8D20u, 0x17DC790u, 0x1B6AFF0u, 0x1063CC0u, 0x5B60u,
    0x48C0u, 0x10E70u, 0x153B4u, 0x113A8u,
    0x12010u, 0x14E10u, 0x14EE0u, 0x152ECu, 0x152F0u, 0x153B8u, 0x6F80u, 0xDA0u, 0xE80u, 0xF40u,
    0x1440u, 0x1448u, 0xBE0u, 0xA0u, 0x178u, 0x3A0u,
    0x2FFFA0u, 0x44CE70u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u, 0x1152FF7u, 0xE06A80u,
    0x1152343u, 0xCBE030u, 0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
    0x73340, 0x130A2C0u, 0x16AC3F0u, 0x303650u,
    0x3850u, 0x15A8Au, 0x15B68u, 0x40u, 0x2Cu,
    0x750230u, 0x766470u, 0x1201370u, 0x19663A0u, 0xCE66F0u,
    0x1B596A0u, 0x1B6B050u, 0x1518u,
    0x115561Fu, 0x13622A0u, 0x135BC20u, 0x135B3C0u, 0x4930u, 0x15E18u, 0x25748u, 0x15300u,
    0x3005C0u, 0x1692B20u,
    0x1693160u, 0x1694760u, 0x16968D0u, 0x1697310u,
    0x1697DE0u, 0x16981A0u, 0x169AEB0u, 0x169B400u, 0x16ECA50u,
    0xC286CDu, 0xC07F20u, 0x8F98u, 0x9000u,
    0x10860u, 0x10728u, 0x11CD120u, 0x11CDBC0u, 0x11BFA20u, 0x11BED40u,
    0x15508u,
    0x1251010u, 0x1245410u, 0x12459ABu, 0x1245A40u, 0x1245E3Au,
    0x124C556u, 0x12DE6D0u, 0x1260416u, 0x131EEB0u, 0x1251740u, 0x19550u,
    0xCAABD0u, 0x1640u, 0x1740u, 0x1980u, 0x19ACu, 0x11750u,
    0xC02D70u, 0xC2A0EBu, 0xC2F30Fu,
    0x118u, 0x3090u, 0x9Cu, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

constexpr VehicleFrameworkBuildTable kBuild27140130 = {
    0xBC57C4u,
    0xC4E680u, 0xC4F530u, false, 0x617550u, 0x9E6C90u, 0x0Cu,
    0x797EE4u, 0x7726A0u,
    0xBE46F7u, 0xBCBC90u, 0x0u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x33C75Eu, 0x339360u,
    {0xB4A604u, 0xB4AA4Au, 0xB515F0u, 0xB51FAAu}, 0x11B0010u,
    0x7A2220u, 0x127EB80u, 0x1284454u,
    {0xB5BF8Eu, 0xB5C543u, 0xB5C5B1u}, 0xB50DB0u,
    0xD7319Cu, 0xD727D0u,
    0xD3EE50u, 3u, {0xD578BFu, 0xD579ADu, 0xD5A01Du, 0u},
    0xD4E870u, {0xD4F48Cu, 0xD4F632u, 0xD4F649u, 0xD528CCu, 0xD584E8u, 0xD5C7A4u, 0xD5C7BBu, 0xD5E1F1u, 0xD61713u, 0xD617A1u},
    0x2DD580u, 0x2F89C0u, 0x2DF9F0u, 0x2E5000u, 0x2EB640u,
    0x1695220u, 0x18E9350u, 0x18BF250u,
    0x1CDC5C0u, 0x1CDC4F0u, 0x1CDBAC0u,
    0x1ACC650u, 0x1ACC570u,
    0, 0x0u,
    0x126B6E0u, 0x1296150u, 0x176E9C0u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x17696B0u,
    0x1790410u, 0x179CD30u, 0x179D1C0u, 0x17FED90u, 0x12941B0u, 0x1295080u, 0x126B890u, 0x17694C0u,
    0x17659E0u, 0x1769450u, 0x1AF2E90u, 0x0u, 0x0u,
    0x4890u, 0x10CD0u, 0x15134u, 0x11168u,
    0x11DD0u, 0x14B90u, 0x14C60u, 0x1506Cu, 0x15070u, 0x15138u, 0x6F60u, 0xD80u, 0xE60u, 0xF20u,
    0x1418u, 0x1420u, 0xBC0u, 0xA0u, 0x178u, 0x3A0u,
    0x2E2A20u, 0x42A9B0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u, 0x10F4C2Au, 0xDB3E00u,
    0x10F3F60u, 0xC74C30u, 0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
    0, 0x1297880u, 0x16390B0u, 0x2E60D0u,
    0x3830u, 0x157EAu, 0x158C8u, 0x40u, 0x2Cu,
    0x71F470u, 0x7355B0u, 0x119FE30u, 0x18F1960u, 0xC9AA30u,
    0x1AE1680u, 0x1AF2EF0u, 0x14F8u,
    0x10F6F38u, 0x12EF260u, 0x12E8BE0u, 0x12E8380u, 0x4900u, 0x15A78u, 0x250C8u, 0x15080u,
    0x2E3040u, 0x161F7E0u,
    0x161FE20u, 0x1621420u, 0x1623590u, 0x1623FD0u,
    0x1624AA0u, 0x1624E60u, 0x1627B70u, 0x16280C0u, 0x1679710u,
    0xBE1E4Fu, 0xBC2680u, 0x8F30u, 0x8F90u,
    0x106C0u, 0x10588u, 0x116DEC0u, 0x116E960u, 0x1160AC0u, 0x115FE40u,
    0x15288u,
    0x11E68D0u, 0x11DAE20u, 0x11DB3BEu, 0x11DB458u, 0x11DB85Cu,
    0x11E1E7Au, 0x126C210u, 0x11F3C13u, 0x12AC810u, 0x11E7028u, 0x19520u,
    0xC62430u, 0x1640u, 0x1740u, 0x1980u, 0x19ACu, 0x11574u,
    0xBBD230u, 0xBE376Au, 0xBE7819u,
    0x118u, 0x3090u, 0x9Cu, 0x80u, 0u,
    false, false, 0x18u, 0x170u, 0xDCu,
    0x2E0u, 0xC0u, 0xE0u, 0xE1u, 0xE4u, 0xE8u, 0xF0u, 0xF4u, 0x144u, 0x145u, 0x148u, 0x2C4u,
    0u, 0u, 0u, 0u,
};

const VehicleFrameworkBuildTable* select_vehicle_build(const char* exe_sha256) {
    if (!exe_sha256) return nullptr;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27700264Sha)) return &kBuild27700264;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27634278Sha)) return &kBuild27634278;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27601761Sha)) return &kBuild27601761;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27535554Sha)) return &kBuild27535554;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27489676Sha)) return &kBuild27489676;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27427751Sha)) return &kBuild27427751;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27397682Sha)) return &kBuild27397682;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27366926Sha)) return &kBuild27366926;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27314317Sha)) return &kBuild27314317;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27290801Sha)) return &kBuild27290801;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27267753Sha)) return &kBuild27267753;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27184849Sha)) return &kBuild27184849;
    if (dt_vf::cstr_eq(exe_sha256, kBuild27140130Sha)) return &kBuild27140130;
    return nullptr;
}

constexpr bool terrain_chunk_protected(const VehicleFrameworkBuildTable& build, const uint8_t* metadata,
                                       uint32_t columns, uint32_t cx, uint32_t cz) {
    const size_t index = static_cast<size_t>(cz >> 5u) * columns + (cx >> 5u);
    return metadata[index * build.chunk_meta_stride + build.off_chunk_protected] != 0u;
}

// Straddle a chunk boundary on the second row. The two layouts must give opposite answers.
static_assert([] {
    uint8_t metadata[4 * 0x48u]{};
    metadata[2 * 0x48u + 0x30u] = 1u;
    metadata[3 * 0x40u + 0x2Cu] = 1u;
    const auto check = [&](const VehicleFrameworkBuildTable& build, bool left_protected) {
        return terrain_chunk_protected(build, metadata, 2u, 31u, 32u) == left_protected
            && terrain_chunk_protected(build, metadata, 2u, 32u, 32u) != left_protected;
    };
    return check(kBuild27700264, true) && check(kBuild27634278, true) && check(kBuild27601761, true)
        && check(kBuild27535554, true) && check(kBuild27489676, true) && check(kBuild27427751, true) && check(kBuild27397682, true) && check(kBuild27366926, true)
        && check(kBuild27314317, true) && check(kBuild27290801, true) && check(kBuild27267753, true)
        && check(kBuild27184849, false) && check(kBuild27140130, false);
}());

struct DtCamera {
    double pos_x, pos_y, pos_z, pad_18;
    float yaw, pitch, fov_y_deg, roll, near_plane, far_plane;
};

struct StockPath { const char* data; size_t length; };
struct StdVecU8 { const uint8_t* begin; const uint8_t* end; const uint8_t* cap; };
using UiVec2 = dt_vf::VfUiVec2;

template <typename T>
struct DtRawVec { T* begin; T* end; T* cap; };

inline bool resolve_raw_vec_bytes(uintptr_t data, uintptr_t second, size_t elem_stride,
                                  size_t max_elems, bool vec_size_abi,
                                  const uint8_t*& out_data, size_t& out_count) {
    out_data = nullptr;
    out_count = 0u;
    if (elem_stride == 0u) return false;
    if (data == 0u && second == 0u) return true;
    if (!dt_vf::is_canonical_user_ptr(data)) return false;
    size_t count = 0u;
    if (vec_size_abi) {
        if (second > max_elems) return false;
        count = static_cast<size_t>(second);
    } else {
        if (!dt_vf::is_canonical_user_ptr(second) || second < data) return false;
        const size_t bytes = static_cast<size_t>(second - data);
        if ((bytes % elem_stride) != 0u) return false;
        count = bytes / elem_stride;
        if (count > max_elems) return false;
    }
    out_data = reinterpret_cast<const uint8_t*>(data);
    out_count = count;
    return true;
}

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

/* Matches Dirt Town Avatar::seat_sync (r0..r3 4x4 basis + double pos[4] at +0x40, sizeof == 0x60). */
struct alignas(16) DtSeatXform {
    float r0[4];
    float r1[4];
    float fwd[4];
    float r3[4];
    double pos[4];
};
static_assert(offsetof(DtSeatXform, pos) == 0x40);
static_assert(sizeof(DtSeatXform) == 0x60);

struct alignas(32) JphRRayCast {
    double origin[4];
    float dir[4];
};
static_assert(sizeof(JphRRayCast) == 0x40);

struct JphRayCastResult {
    uint32_t body_id;
    float fraction;
    uint32_t subshape_id;
};
static_assert(sizeof(JphRayCastResult) == 12);

struct GroundCell {
    float base_height;
    uint32_t pad04;
    uint16_t pad08;
    uint16_t compact_q16;
    uint32_t flags;
    float layer_h[4];
};
static_assert(sizeof(GroundCell) == 32);

using MachineGetSeatPoseFn = uint8_t (WIN_ABI *)(void*, dt_vf::DtSeatPoseOut*);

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
using SdlClearAudioFn = bool (WIN_ABI *)(void*);
using SdlDestroyAudioFn = void (WIN_ABI *)(void*);
using ImGuiRenderFn = void (WIN_ABI *)();
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using SerializeSaveFn = void* (WIN_ABI *)(const uint8_t*, void*);
using ClearHoldFn = void (WIN_ABI *)(void*, int32_t);
using ForwardStationFn = int32_t (WIN_ABI *)(void*, void*, void*, uint8_t);
using NetRecvDispatchFn = void (WIN_ABI *)(uint8_t*, uint8_t*, uint8_t*, const StdVecU8*);
using ConnSendFn = void (WIN_ABI *)(void*, uint8_t, const uint8_t*, size_t);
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
using UiSameLineFn = void (WIN_ABI *)(float, float);
using UiCursorFn = UiVec2 (WIN_ABI *)();
using UiSetCursorFn = void (WIN_ABI *)(const UiVec2&);
using UiAvailableFn = UiVec2 (WIN_ABI *)();
using UiFontSizeFn = float (WIN_ABI *)();
using UiSliderFloatFn = bool (WIN_ABI *)(const char*, float*, float, float, float);
using UiGetMainViewportFn = void* (WIN_ABI *)();
using UiGetFgDrawListFn = void* (WIN_ABI *)(void*);
using UiGetWindowDrawListFn = void* (WIN_ABI *)();
struct UiTextureRef {
    void* tex_data;
    void* tex_id;
};
static_assert(sizeof(UiTextureRef) == 16);

using UiAddRectFilledFn = void (WIN_ABI *)(void*, const UiVec2&, const UiVec2&, uint32_t, float, int);
using UiAddRectFn = void (WIN_ABI *)(void*, const UiVec2&, const UiVec2&, uint32_t, float, float, int);
using UiAddLineFn = void (WIN_ABI *)(void*, const UiVec2&, const UiVec2&, uint32_t, float);
using UiAddImageRoundedFn = void (WIN_ABI *)(void*, const UiTextureRef*, const UiVec2&, const UiVec2&,
                                             const UiVec2&, const UiVec2&, uint32_t, float, int);
using UiAddTextFn = void (WIN_ABI *)(void*, const UiVec2&, uint32_t, const char*, const char*);
using UiCalcTextSizeFn = UiVec2 (WIN_ABI *)(const char*, const char*, bool, float);
using UiDummyFn = void (WIN_ABI *)(const UiVec2&);
using UiInvisibleButtonFn = bool (WIN_ABI *)(const char*, const UiVec2&, int);
using UiIsItemHoveredFn = bool (WIN_ABI *)(int);
using SdlGetGamepadsFn = uint32_t* (WIN_ABI *)(int*);
using SdlOpenGamepadFn = void* (WIN_ABI *)(uint32_t);
using SdlCloseGamepadFn = void (WIN_ABI *)(void*);
using SdlGetGamepadAxisFn = int16_t (WIN_ABI *)(void*, int);
using SdlGetGamepadButtonFn = bool (WIN_ABI *)(void*, int);
using ControlsPanelFn = uint64_t (WIN_ABI *)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using ControlsScrollEndFn = void (WIN_ABI *)(void*);
using ControlsAutoShowingFn = int32_t (WIN_ABI *)(void*);
using ControlsResetConfirmFn = void (WIN_ABI *)(void*);
using UiBeginComboFn = bool (WIN_ABI *)(const char*, const char*, int);
using UiEndComboFn = void (WIN_ABI *)();
using UiSelectableFn = bool (WIN_ABI *)(const char*, bool, int, const UiVec2&);
using UiPushIdFn = void (WIN_ABI *)(const char*);
using UiPopIdFn = void (WIN_ABI *)();
using MeshDrawFn = void (WIN_ABI *)(void* renderer, void* cmd, void* pass, void* world,
                                    const float* light_vp, const double* cam_pos,
                                    uint64_t is_shadow, float max_dist, void* stats, uint64_t allow_coarse);
using PhysNpqCastRayFn = bool (WIN_ABI *)(void*, const JphRRayCast*, JphRayCastResult*, const void*, const void*, const void*);
using PhysRaycastFn = bool (WIN_ABI *)(void*, const double[4], const float[4], float, double[4], float[4]);
using GroundReadCellFn = const GroundCell* (WIN_ABI *)(void*, uint32_t);
using GroundWriteCellFn = void (WIN_ABI *)(void*, uint32_t, const GroundCell*);
using WorldOnGroundModifiedFn = void (WIN_ABI *)(void*, uint32_t);
using GroundCellSetCompactFn = void (WIN_ABI *)(GroundCell*, float);
using WorldDepositCircleFn = void (WIN_ABI *)(void*, float, float, float, uint32_t, float);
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
using JoltGetBiFn = void* (WIN_ABI *)(void*);
using JoltBodyIsActiveFn = uint8_t (WIN_ABI *)(void*, const uint32_t*);
using JphBiActivateFn = void (WIN_ABI *)(void*, const uint32_t*);
using JphBiSetShapeFn = void (WIN_ABI *)(void*, const uint32_t*, const void*, uint8_t, uint32_t);
using JphBiGetRVec3Fn = double* (WIN_ABI *)(double[4], void*, const uint32_t*);
using JphBiGetQuatFn = float* (WIN_ABI *)(float[4], void*, const uint32_t*);
using JphBiSetLinAngVelFn = void (WIN_ABI *)(void*, const uint32_t*, const float[4], const float[4]);
using JphBiGetLinAngVelFn = void (WIN_ABI *)(void*, const uint32_t*, float[4], float[4]);
using JphBiAddImpulseFn = void (WIN_ABI *)(void*, const uint32_t*, const float[4]);
using JphBiAddImpulsePtFn = void (WIN_ABI *)(void*, const uint32_t*, const float[4], const double[4]);
using JphShapeGetComFn = float* (WIN_ABI *)(float[4], const void*);
using JphOffsetComCreateFn = void* (WIN_ABI *)(DtShapeResult*, const void*);
using AvatarSeatSyncFn = void (WIN_ABI *)(void*, void*, float, const DtSeatXform*);
using AvatarWorldFn = void (WIN_ABI *)(void*);
using WalkerStepFn = void (WIN_ABI *)(void*, float, uint8_t);
using GrainSetToolsFn = void (WIN_ABI *)(void*, DtRawVec<dt_vf::DtGrainTool>*, DtRawVec<uint8_t>*);
using GrainSpawnDedupFn = uint8_t (WIN_ABI *)(void*, const float[3], const float[3], uint32_t);
using GrainSpawnRawFn = uint8_t (WIN_ABI *)(void*, const float[3], const float[3], uint32_t);
using BuildLightClustersFn = void (WIN_ABI *)(void*, const float*, const float*);
using WakeTreeOnRootsFn = void (WIN_ABI *)(void*, uint32_t, uint8_t);
using CutTreeRootsThroughFn = void (WIN_ABI *)(void*, uint32_t);
using SplitBuckLogFn = void (WIN_ABI *)(void*, uint32_t, float, float);
using RemoveWholeLogFn = void (WIN_ABI *)(void*, uint32_t);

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
void* g_orig_chain_validate[12]{};
void* g_orig_avatar_draw_prep = nullptr;
void* g_orig_avatar_tool_draw_prep = nullptr;
void* g_orig_avatar_pose_prep = nullptr;
void* g_orig_avatar_world_step = nullptr;
constexpr uint32_t kMaxSeatedVfCrew = dt_vf::kMaxActiveVehicles * dt_vf::kMaxSeatsPerVehicle;
struct VfSeatedCrewEntry {
    void* walker;
    uint32_t veh_slot;
    int32_t seat_idx;
    int32_t player_slot;
    uint32_t machine_idx;
    bool is_local;
    int32_t saved_riding;
    uint8_t saved_active;
    bool active_patched;
    void** orig_vtable;
    bool vt_patched;
};
VfSeatedCrewEntry g_active_pose_crew[kMaxSeatedVfCrew]{};
uint32_t g_active_pose_crew_count = 0u;
VfSeatedCrewEntry g_draw_prep_crew[kMaxSeatedVfCrew]{};
constexpr size_t kShadowVtableSlots = 128u;
void** g_vf_pose_orig_vtable[2]{};
MachineGetSeatPoseFn g_orig_machine_get_seat_pose_slot[2]{};
void* g_vf_pose_shadow_vtable[2][kShadowVtableSlots + 1u]{}; /* [0] = RTTI (orig[-1]), [1..128] = vtable slots */
using WalkerVtableStepFn = void(WIN_ABI*)(void* self, void* physics, float dt, const void* input);
void* g_vf_walker_vtable_buf[kShadowVtableSlots + 1u]{}; /* [0] = RTTI (orig[-1]), [1..128] = vtable slots */
void** g_vf_orig_walker_vtable = nullptr;
void* g_vf_walker_vtable_avatar = nullptr;
WalkerVtableStepFn g_orig_walker_vtable_step = nullptr;
void* g_orig_walker_step = nullptr;
void* g_orig_walker_local1 = nullptr;
void* g_orig_walker_local2 = nullptr;
void* g_orig_avatar_jolt_active = nullptr;
void* g_orig_grain_set_tools = nullptr;
void* g_orig_build_light_clusters = nullptr;
void* g_orig_main_shadow_draw = nullptr;
void* g_orig_cab_shadow_draw = nullptr;
void* g_orig_controls_panel = nullptr;
void* g_orig_controls_showing_begin = nullptr;
void* g_orig_controls_showing_end = nullptr;
void* g_orig_controls_before_filter = nullptr;
void* g_orig_controls_scroll_end = nullptr;
void* g_orig_controls_auto_showing = nullptr;
void* g_orig_controls_reset_confirm = nullptr;
dt_vf::GradeSampleAreaFn g_world_sample_grade_area = nullptr;
float g_vf_grade_offset_m = 0.0f;
dt_vf::GradeSampleResult g_last_grade_sample{};
GrainSpawnDedupFn g_grain_spawn_dedup = nullptr;
GrainSpawnRawFn g_grain_spawn_raw = nullptr;
WakeTreeOnRootsFn g_wake_tree_on_roots = nullptr;
CutTreeRootsThroughFn g_cut_tree_roots_through = nullptr;
SplitBuckLogFn g_split_buck_log = nullptr;
RemoveWholeLogFn g_remove_whole_log = nullptr;
dt_vf::DtGrainTool g_grain_tools_scratch[dt_vf::kMaxGrainTools]{};
uint8_t g_grain_flags_scratch[dt_vf::kMaxGrainTools]{};
dt_vf::DtClusterLamp g_merged_cluster_lamps[dt_vf::kDtMaxClusterLamps]{};
BssStorage<dt_vf::DynamicLightCollector> g_light_collector_store{};
#define g_light_collector (g_light_collector_store.get())
dt_vf::ExternalLightBank g_ext_light_bank{};
uint32_t g_light_frame_stamp = 0u;
float g_last_night_factor = 0.0f;

DtTerrainQuery g_query_terrain{};
DtSurfaceHeightFn g_query_water = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
WorldComputeSiteSigFn g_world_compute_site_sig = nullptr;
PhysAddBodyFn g_phys_add_body = nullptr;
PhysDestroyBodyFn g_phys_destroy_body = nullptr;
PhysSetBodyXformFn g_phys_set_body_xform = nullptr;
PhysGetChainSolverFn g_phys_get_chain_solver = nullptr;
PhysAddCompoundChildFn g_phys_add_compound_child = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
JoltGetBiFn g_jolt_get_bi = nullptr;
JoltBodyIsActiveFn g_jolt_body_is_active = nullptr;
JphBiActivateFn g_jph_bi_activate = nullptr;
JphBiSetShapeFn g_jph_bi_set_shape = nullptr;
JphBiGetRVec3Fn g_jph_bi_get_position = nullptr;
JphBiGetQuatFn g_jph_bi_get_rotation = nullptr;
JphBiSetLinAngVelFn g_jph_bi_set_lin_ang_vel = nullptr;
JphBiGetLinAngVelFn g_jph_bi_get_lin_ang_vel = nullptr;
JphBiAddImpulsePtFn g_jph_bi_add_impulse_pt = nullptr;
JphBiAddImpulseFn g_jph_bi_add_ang_impulse = nullptr;
JphOffsetComCreateFn g_jph_offset_com_create = nullptr;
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
DtPaperButton g_ui_paper_button;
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
UiSliderFloatFn g_ui_slider_float = nullptr;
UiGetMainViewportFn g_ui_get_main_viewport = nullptr;
UiGetFgDrawListFn g_ui_get_fg_drawlist = nullptr;
UiGetWindowDrawListFn g_ui_get_win_drawlist = nullptr;
UiAddRectFilledFn g_ui_add_rect_filled = nullptr;
UiAddRectFn g_ui_add_rect = nullptr;
UiAddLineFn g_ui_add_line = nullptr;
UiAddImageRoundedFn g_ui_add_image_rounded = nullptr;
UiAddTextFn g_ui_add_text = nullptr;
UiCalcTextSizeFn g_ui_calc_text_size = nullptr;
UiInvisibleButtonFn g_ui_invisible_button = nullptr;
UiIsItemHoveredFn g_ui_is_item_hovered = nullptr;
UiSelectableFn g_ui_selectable = nullptr;
UiPushIdFn g_ui_push_id = nullptr;
UiPopIdFn g_ui_pop_id = nullptr;
void* g_ui_gpu_device = nullptr;

// Shared "dt.controls_ui" v1 coordinator + VF Controls UI & rebindable action state (strictly .bss / minimal)
dt_vf::VfControlsUiCoordinator g_vf_controls_coord{};
const DtControlsUiApi* g_controls_ui_svc = nullptr;
dt_vf::VfBindings g_vf_bindings{};
dt_vf::VfBindings g_vf_default_bindings{};
BssStorage<dt_vf::VfControlsUiContext> g_vf_ctrl_ui_store{};
#define g_vf_ctrl_ui (g_vf_ctrl_ui_store.get())
dt_vf::VfControlsImGuiApi g_vf_ctrl_imgui{};
uint64_t g_ui_frame_seq = 0u;
uint64_t g_controls_panel_frame = 0u;
uint64_t g_latched_action_mask = 0ull;
dt_vf::BoardingKeys g_board_keys{};
bool g_prev_kbd_state[512]{};
uint32_t g_live_mouse_mask = 0u;
uint32_t g_prev_mouse_mask = 0u;

struct UiCardTexSlot {
    void* tex = nullptr;
    void* dev = nullptr;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t bp_hash = 0u;
    bool attempted = false;
};
UiCardTexSlot g_card_tex[dt_vf::kMaxBlueprints]{};
dt_vf::PngDecoderScratch g_png_scratch{};
char g_card_path_tmp[512]{};
char16_t g_card_wpath_tmp[512]{};
char g_card_dir_tmp[512]{};
char g_card_title_tmp[96]{};
char g_card_id_tmp[48]{};
const uint8_t* g_menu_open_flag = nullptr;
const float* g_render_interp_alpha = nullptr;
const float* g_fixed_dt = nullptr;
bool g_last_paused = false;
bool g_last_menu_open = false;
uint32_t g_on_foot_stable_ticks = 0u;
bool g_poses_updated_this_frame = false;
float g_last_pose_alpha = 1.0f;
bool g_pending_vf_sfx_pump = false;
float g_pending_vf_audio_dt = 1.0f / 60.0f;
int32_t g_frame_hover_slot = -1;
bool g_frame_hover_valid = false;
int16_t g_skid_cue_part_idx[15]{};
int16_t g_buggy_cue_part_idx[12]{};
int16_t g_tx240_cue_part_idx[14]{};
bool g_skid_cue_parts_cached = false;
bool g_buggy_cue_parts_cached = false;
bool g_tx240_cue_parts_cached = false;
uint32_t g_skid_cue_cached_gen = 0xFFFFFFFFu;
uint32_t g_buggy_cue_cached_gen = 0xFFFFFFFFu;
uint32_t g_tx240_cue_cached_gen = 0xFFFFFFFFu;

float read_engine_interp_alpha() {
    if (!g_render_interp_alpha) return 1.0f;
    const float a = *g_render_interp_alpha;
    return dt_vf::isfinite_f(a) ? dt_vf::clampf(a, 0.0f, 1.0f) : 1.0f;
}

float read_engine_fixed_dt() {
    if (!g_fixed_dt) return 1.0f / 60.0f;
    const float dt = *g_fixed_dt;
    return (dt_vf::isfinite_f(dt) && dt > 0.001f && dt < 0.1f) ? dt : (1.0f / 60.0f);
}

SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_audio_queued = nullptr;
SdlClearAudioFn g_sdl_clear_audio = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;
SdlGetGamepadsFn g_sdl_get_gamepads = nullptr;
SdlOpenGamepadFn g_sdl_open_gamepad = nullptr;
SdlCloseGamepadFn g_sdl_close_gamepad = nullptr;
SdlGetGamepadAxisFn g_sdl_get_gamepad_axis = nullptr;
SdlGetGamepadButtonFn g_sdl_get_gamepad_button = nullptr;
void* g_sdl_gamepad = nullptr;
uint32_t g_gamepad_scan_ticks = 0u;

void close_sdl_gamepad() {
    if (g_sdl_gamepad) {
        if (g_sdl_close_gamepad) g_sdl_close_gamepad(g_sdl_gamepad);
        g_sdl_gamepad = nullptr;
    }
}
PhysNpqCastRayFn g_phys_npq_cast_ray = nullptr;
PhysRaycastFn g_phys_raycast = nullptr;
GroundReadCellFn g_ground_read_cell = nullptr;
GroundWriteCellFn g_ground_write_cell = nullptr;
WorldOnGroundModifiedFn g_world_on_ground_modified = nullptr;
GroundCellSetCompactFn g_ground_cell_set_compact = nullptr;
WorldDepositCircleFn g_world_deposit_circle = nullptr;

// Large runtime state kept in .bss (Win64 stack frames must stay < 4 KiB; non-zero default
// structs use BssStorage + placement-new in dt_mod_init so they occupy 0 bytes in .data on disk)
dt_vf::VehicleFrameworkWorld g_vf{};
dt_vf_gpu::VehicleFrameworkRenderer g_vf_renderer{};
BssStorage<dt_vf_audio::VehicleSfxMixer> g_vf_sfx_store{};
BssStorage<dt_eng_mod::EngineVoicePool> g_vf_engine_pool_store{};
bool g_bss_objects_constructed = false;
#define g_vf_sfx (g_vf_sfx_store.get())
#define g_vf_engine_pool (g_vf_engine_pool_store.get())
float g_audio_mix_l[1024]{};
float g_audio_mix_r[1024]{};
int16_t g_sfx_mix_buf[2048]{}; // 1024 stereo frames (2048 int16 samples @ 48 kHz)
int16_t g_audio_last_l = 0;
int16_t g_audio_last_r = 0;
void* g_sfx_audio_stream = nullptr;
uint32_t g_audio_open_retry_cd = 0u;
dt_control_settings::FileState g_sfx_config{};
uint32_t g_sfx_volume_pct = 100u;
bool g_sfx_muted = false;
uint32_t g_eng_volume_pct = 90u;
bool g_eng_muted = false;
uint8_t g_skid_layout_pref = 0u; // Persisted SkidControlLayout (0..4)
bool g_window_minimized = false;
char g_sfx_toml_tmp[16384]{};
bool g_logged_first_vf_render = false;
dt_vf::VfSaveSnapshot g_save_snap{};
uint8_t g_save_io_buf[dt_vf::kVfSaveIoBufCap]{};
static_assert(sizeof(g_save_io_buf) >= dt_vf::kMaxVfSaveBytes, "g_save_io_buf must hold worst-case VFSV!");
dt_vf::DtJoltChildShapeDesc g_shape_scratch[dt_vf::kMaxCollidersPerVehicle]{};
dt_vf::VfPackAudioConfig g_pack_audio_scratch{};
struct VfBlueprintEngineBankInfo {
    char profile_id[40];
    char bank_rel_dir[128];
    DtEngineVoiceConfig cfg;
    bool has_bank_dir;
    bool registered;
};
VfBlueprintEngineBankInfo g_bp_engine_banks[dt_vf::kMaxBlueprints]{};

constexpr uint32_t kMaxEngOwnedAllocs = 384u; // Up to 20 banks * 17 WAVs + 5 shared undercarriage WAVs
void* g_eng_owned_allocs[kMaxEngOwnedAllocs]{};
uint32_t g_eng_owned_alloc_count = 0u;
bool g_eng_undercarriage_attempted = false;
char g_eng_worker_dir[512]{};
char g_eng_worker_log[256]{};
char16_t g_main_wpath_tmp[512]{};

bool g_masked_kbd[512]{};
char g_path_tmp0[512]{};
char g_path_tmp1[512]{};
char g_path_tmp2[512]{};
char g_asset_path_tmp[512]{};
uint32_t g_preloaded_bp_mask = 0u;

// Persistent background Win32 worker for non-blocking .qh4m mesh, engine WAV bank & spatial SFX CPU loading
void* g_asset_worker_thread = nullptr;
void* g_asset_worker_event = nullptr;
uint32_t g_asset_worker_stop = 0u;
uint32_t g_sfx_worker_req_mask = 0u; // bit 0 = S70 (15), bit 1 = Buggy (12), bit 2 = TX240 (14)
char g_worker_pack_dirs[dt_vf::kMaxBlueprints][260]{};
uint32_t g_worker_pack_count = 0u;
char g_worker_mod_dir[260]{};
char g_worker_path_tmp[512]{};
char16_t g_worker_wpath_tmp[512]{};

void preload_blueprint_assets_idx(uint32_t bp_idx);
void preload_blueprint_assets_by_id(const char* bp_id);
void preload_active_vehicles_assets();
void try_register_blueprint_engine_bank(uint32_t bp_idx);
void request_vf_engine_bank_async_by_id(const char* profile_id);
void shutdown_vf_asset_worker();
void free_vf_eng_owned_allocs();
char g_ui_tmp[256]{};
char g_ui_btn[96]{};
char g_hud_line0[160]{};
dt_vf::VfHudViewModel g_hud_vm{};
dt_vf::GamepadRawState g_pad_prev{};
bool g_hud_show_controls = true;
bool g_last_input_was_gamepad = false;
char g_toast_msg[128]{};
float g_toast_timer_s = 0.0f;

void* g_active_world = nullptr;
uint8_t* g_active_net = nullptr;
bool g_forward_station_open_frame = false;
bool g_shop_injected_this_frame = false;
void* g_shop_state_ptr = nullptr;
bool g_fs_drawer_manual = false; // Only pops floating drawer when explicitly toggled or ShopUI hook unavailable
bool g_mp_sync_requested = false;
bool g_local_driving_vf_builtin = false;
void* g_current_local_avatar = nullptr;
void* g_local_avatar_ptr = nullptr;
uint32_t g_local_avatar_jolt_id = 0xFFFFFFFFu;
bool g_in_local_vf_avatar_step = false;
float g_dismount_cooldown_s = 0.0f;
uint32_t g_selected_paint_veh_slot = 0u;
// Mouse orbit / cab free-look / FarmSimMouse state (canonical Dirt Town convention via vf_camera.h)
float g_mouse_dx_accum = 0.0f;
float g_mouse_dy_accum = 0.0f;
float g_mouse_wheel_accum = 0.0f;
float g_farm_mouse_dx_accum = 0.0f;
float g_farm_mouse_dy_accum = 0.0f;
float g_pad_look_x = 0.0f;
float g_pad_look_y = 0.0f;
bool g_mouse_lmb_down = false;
bool g_mouse_rmb_down = false;
dt_vf::VehicleCameraRigState g_cam_rig{};
uint32_t g_active_camera_idx = 0u;
uint32_t g_selected_bp_ui = 1u;
uint32_t g_selected_inst_ordinal = 0u; // Selects 1st vs 2nd spawned instance of blueprint!
uint32_t g_selected_swatch_ui = 4u;
uint32_t g_selected_paint_area_ui = 0u;
float g_custom_paint_rgb[3] = {0.85f, 0.35f, 0.12f};
dt_vf::Vec3d g_last_cam_pos{};
float g_last_cam_yaw = 0.0f;
uint32_t g_active_site_hash = 0u;
uint32_t g_pending_save_hash = 0u; // Published atomically by async SerializeSave thread, drained on main thread!

void set_toast(const char* msg, float dur_s = 3.5f) {
    if (!msg) return;
    dt_vf::cstr_copy(g_toast_msg, sizeof(g_toast_msg), msg);
    g_toast_timer_s = dur_s;
}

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
    return dt_sample_terrain_height(g_query_terrain, ctx, static_cast<float>(x), static_cast<float>(z), ref_y);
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
    const uintptr_t peers_ptr = *reinterpret_cast<const uintptr_t*>(g_active_net + g_build->off_net_peers_begin);
    const uintptr_t peers_second = *reinterpret_cast<const uintptr_t*>(g_active_net + g_build->off_net_peers_end);
    const uint8_t* peers_raw = nullptr;
    size_t peer_count = 0u;
    if (!resolve_raw_vec_bytes(peers_ptr, peers_second, sizeof(void*), 4096u, g_build->vec_size_abi,
                               peers_raw, peer_count) || !peers_raw || peer_count == 0u) {
        return;
    }
    auto* const* beg = reinterpret_cast<uint8_t* const*>(peers_raw);
    const uint8_t lane = reliable ? 0u : 1u;
    for (size_t i = 0u; i < peer_count; ++i) {
        uint8_t* peer = beg[i];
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
    return dt_vf::hash_site_identity(name_ptr, name_len, site_uid);
}

// The site directory moves between builds. Load and save must hash the same directory and signature.
uint32_t compute_world_site_hash(void* world) {
    if (!world) return 0u;
    if (g_build->off_world_site_dir == 0u) return 0x44545646u;
    const uint64_t site_uid = g_world_compute_site_sig ? g_world_compute_site_sig(world) : 0ull;
    return dt_vf::compute_world_site_hash_layout(
        world, g_build->off_world_site_dir, g_build->site_dir_c_string, site_uid);
}

// Derive per-site hash from Dirt Town's SaveData (+0x00 MinGW std::string site dir, +0x20 uint64 site signature).
uint32_t extract_save_site_hash(const uint8_t* save_data) {
    if (!save_data) return 0u;
    if (g_build->off_world_site_dir == 0u) return 0x44545646u;
    const char* name_ptr = *reinterpret_cast<const char* const*>(save_data + 0x00u);
    const size_t name_len = *reinterpret_cast<const size_t*>(save_data + 0x08u);
    const uint64_t site_uid = g_world_compute_site_sig
        ? *reinterpret_cast<const uint64_t*>(save_data + 0x20u)
        : 0ull;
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
            // Trigger deferred S70 engine bank registration + background .qh4m/SFX preload for every
            // vehicle referenced in this sidecar BEFORE import_save_snapshot() spawns them!
            for (uint32_t vi = 0u; vi < g_save_snap.vehicle_count && vi < dt_vf::kMaxActiveVehicles; ++vi) {
                const int32_t bpi = g_vf.find_blueprint_by_hash(g_save_snap.vehicles[vi].blueprint_hash);
                if (bpi >= 0) preload_blueprint_assets_idx(static_cast<uint32_t>(bpi));
            }
            g_vf.import_save_snapshot(g_save_snap, live_terrain_cb, g_active_world);
            preload_active_vehicles_assets();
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
    if (!g_build || !dt_vf::is_aligned_user_ptr(world)) return nullptr;
    uint8_t* physics = static_cast<uint8_t*>(world) + g_build->off_world_physics;
    // Verify Physics::impl (+0x28) and JPH::PhysicsSystem (+0x38) are still live before any Jolt call
    // (leaving a site tears down PhysicsImpl before returning to the Main Menu).
    const auto* phys_inner = *reinterpret_cast<const uint8_t* const*>(physics + 0x28u);
    if (!dt_vf::is_aligned_user_ptr(phys_inner)) return nullptr;
    const auto* jph_sys = *reinterpret_cast<const uint8_t* const*>(phys_inner + 0x38u);
    if (!dt_vf::is_aligned_user_ptr(jph_sys)) return nullptr;
    return physics;
}

inline void* physics_body_interface(void* physics) {
    if (!physics || !g_jolt_get_bi) return nullptr;
    void* bi_owner = g_jolt_get_bi(physics);
    if (!dt_vf::is_aligned_user_ptr(bi_owner)) return nullptr;
    return static_cast<uint8_t*>(bi_owner) + 0xF8u;
}

// ============================================================================
// Binary-Verified Jolt NarrowPhaseQuery::CastRay Obstacle & Surface Probes
// ============================================================================
struct VfBpLayerFilter {
    void* const* vtbl;
    static void WIN_ABI dtor(void*) {}
    static bool WIN_ABI should_collide(const void*, uint8_t) { return true; }
};
void* const kVfBpLayerFilterVtbl[3] = {
    reinterpret_cast<void*>(&VfBpLayerFilter::dtor),
    reinterpret_cast<void*>(&VfBpLayerFilter::dtor),
    reinterpret_cast<void*>(&VfBpLayerFilter::should_collide),
};

struct VfObjLayerFilter {
    void* const* vtbl;
    static void WIN_ABI dtor(void*) {}
    // Collide with static buildings, trees, rocks, props & dynamic machines (layers 0..7); skip WalkableDeck(8) & triggers.
    static bool WIN_ABI should_collide(const void*, uint16_t layer) { return layer <= 7u; }
};
void* const kVfObjLayerFilterVtbl[3] = {
    reinterpret_cast<void*>(&VfObjLayerFilter::dtor),
    reinterpret_cast<void*>(&VfObjLayerFilter::dtor),
    reinterpret_cast<void*>(&VfObjLayerFilter::should_collide),
};

struct VfWheelObjLayerFilter {
    void* const* vtbl;
    static void WIN_ABI dtor(void*) {}
    // Wheel/track suspension raycast filter: hit Static(0), Moving(1), Kinematic(2), Prop(3), Terrain(6), Road/Rock(7).
    // Skip Avatar(4), Sensor(5), and WalkableDeck(8).
    static bool WIN_ABI should_collide(const void*, uint16_t layer) {
        return (layer <= 3u) || (layer == 6u) || (layer == 7u);
    }
};
void* const kVfWheelObjLayerFilterVtbl[3] = {
    reinterpret_cast<void*>(&VfWheelObjLayerFilter::dtor),
    reinterpret_cast<void*>(&VfWheelObjLayerFilter::dtor),
    reinterpret_cast<void*>(&VfWheelObjLayerFilter::should_collide),
};

struct VfIgnoreBodiesFilter {
    void* const* vtbl;
    uint32_t ignore_a;
    uint32_t ignore_b;
    static void WIN_ABI dtor(void*) {}
    static bool WIN_ABI should_collide_id(const void* self, const uint32_t* body_id) {
        if (!self || !body_id) return true;
        const auto* f = static_cast<const VfIgnoreBodiesFilter*>(self);
        const uint32_t id = *body_id;
        return (id != f->ignore_a && id != f->ignore_b);
    }
    static bool WIN_ABI should_collide_locked(const void* self, const void* body) {
        if (!self || !body) return true;
        const auto* f = static_cast<const VfIgnoreBodiesFilter*>(self);
        const uint32_t id = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(body) + 0x80u);
        return (id != f->ignore_a && id != f->ignore_b);
    }
};
void* const kVfIgnoreBodiesFilterVtbl[4] = {
    reinterpret_cast<void*>(&VfIgnoreBodiesFilter::dtor),
    reinterpret_cast<void*>(&VfIgnoreBodiesFilter::dtor),
    reinterpret_cast<void*>(&VfIgnoreBodiesFilter::should_collide_id),
    reinterpret_cast<void*>(&VfIgnoreBodiesFilter::should_collide_locked),
};

bool live_obstacle_probe_cb(const dt_vf::Vec3d& origin, const dt_vf::Vec3& dir, float max_dist,
                            uint32_t ignore_body_a, uint32_t ignore_body_b,
                            dt_vf::WorldObstacleHit& out_hit, void*) {
    out_hit = dt_vf::WorldObstacleHit{};
    if (!g_active_world || !g_phys_npq_cast_ray || max_dist <= 0.05f) return false;
    void* physics = world_physics(g_active_world);
    if (!physics) return false;
    auto* phys_inner = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(physics) + 0x28u);
    if (!phys_inner) return false;
    auto* jph_sys = *reinterpret_cast<uint8_t* const*>(phys_inner + 0x38u);
    if (!jph_sys) return false;
    void* npq = jph_sys + 0x120u;

    JphRRayCast ray{};
    ray.origin[0] = origin.x; ray.origin[1] = origin.y; ray.origin[2] = origin.z; ray.origin[3] = 0.0;
    ray.dir[0] = dir.x * max_dist; ray.dir[1] = dir.y * max_dist; ray.dir[2] = dir.z * max_dist; ray.dir[3] = 0.0f;

    JphRayCastResult res{0xFFFFFFFFu, 1.0000001f, 0xFFFFFFFFu};
    VfBpLayerFilter bp_f{kVfBpLayerFilterVtbl};
    VfObjLayerFilter obj_f{kVfObjLayerFilterVtbl};
    VfIgnoreBodiesFilter body_f{kVfIgnoreBodiesFilterVtbl, ignore_body_a, ignore_body_b};
    if (!g_phys_npq_cast_ray(npq, &ray, &res, &bp_f, &obj_f, &body_f)) return false;
    if (res.body_id == 0xFFFFFFFFu || res.fraction <= 0.0f || res.fraction > 1.0f) return false;

    const float hit_d = res.fraction * max_dist;
    const double hx = origin.x + static_cast<double>(dir.x * hit_d);
    const double hy = origin.y + static_cast<double>(dir.y * hit_d);
    const double hz = origin.z + static_cast<double>(dir.z * hit_d);

    // Filter out natural terrain heightfield slopes, dug dirt berms, and curbs (handled by wheel probes & cutting edge!)
    const float gy = live_terrain_cb(hx, hz, static_cast<float>(hy) + 0.5f, g_active_world);
    if (dt_vf::isfinite_f(gy) && static_cast<float>(hy) <= gy + 0.55f) return false;
    const float gy_back = live_terrain_cb(
        hx - static_cast<double>(dir.x * 0.35f),
        hz - static_cast<double>(dir.z * 0.35f),
        static_cast<float>(hy) + 0.5f, g_active_world);
    if (dt_vf::isfinite_f(gy_back) && static_cast<float>(hy) <= gy_back + 0.45f) return false;

    dt_vf::Vec3 surf_nrm = dir * -1.0f;
    // Query Physics::raycast starting strictly OUTSIDE our vehicle's own Jolt compound (just ahead of the
    // external hit point) so unfiltered Physics::raycast never self-hits rops_cage/tub_body, preserving
    // accurate surface normals and driveable ramp/slope rejection (n_unit.y > 0.55f)!
    if (g_phys_raycast && hit_d > 0.04f) {
        const float pullback = dt_vf::minf(0.06f, hit_d * 0.45f);
        alignas(32) double r_org[4] = {
            hx - static_cast<double>(dir.x * pullback),
            hy - static_cast<double>(dir.y * pullback),
            hz - static_cast<double>(dir.z * pullback),
            0.0,
        };
        alignas(16) float r_dir[4] = {dir.x, dir.y, dir.z, 0.0f};
        alignas(32) double p_hit[4]{};
        alignas(16) float p_nrm[4]{};
        if (g_phys_raycast(physics, r_org, r_dir, pullback + 0.18f, p_hit, p_nrm)) {
            const dt_vf::Vec3 rn{p_nrm[0], p_nrm[1], p_nrm[2]};
            if (dt_vf::isfinite_f(rn.x) && dt_vf::isfinite_f(rn.y) && dt_vf::isfinite_f(rn.z)
                && dt_vf::length_sq(rn) > 0.25f) {
                const float pd = dt_vf::length({
                    static_cast<float>(p_hit[0] - hx),
                    static_cast<float>(p_hit[1] - hy),
                    static_cast<float>(p_hit[2] - hz),
                });
                if (pd < 0.28f) {
                    const dt_vf::Vec3 n_unit = dt_vf::normalize_or(rn, surf_nrm);
                    // Reject driveable slopes / terrain faces / ramps (tilt shallower than ~56 deg)
                    if (n_unit.y > 0.55f) return false;
                    surf_nrm = n_unit;
                }
            }
        }
    }

    out_hit.hit = true;
    out_hit.dist_m = hit_d;
    out_hit.hit_pos = {static_cast<float>(hx), static_cast<float>(hy), static_cast<float>(hz)};
    out_hit.hit_normal = surf_nrm;
    return true;
}

/* Full-world Jolt suspension surface raycast for Vehicle Framework 2.0 wheels & tracks.
 * Hits terrain heightfield, concrete pads, bridges, ramps, flatbed trailers, boulders, and other vehicles
 * while cleanly ignoring the vehicle's own solid/walk bodies, avatars, sensors, and walkable decks. */
bool live_surface_probe_cb(const dt_vf::Vec3d& origin, const dt_vf::Vec3& dir, float max_dist,
                           uint32_t ignore_body_a, uint32_t ignore_body_b,
                           dt_vf::SurfaceContactHit& out_hit, void*) {
    out_hit = dt_vf::SurfaceContactHit{};
    if (!g_active_world || !g_phys_npq_cast_ray || max_dist <= 0.02f) return false;
    void* physics = world_physics(g_active_world);
    if (!physics) return false;
    auto* phys_inner = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(physics) + 0x28u);
    if (!phys_inner) return false;
    auto* jph_sys = *reinterpret_cast<uint8_t* const*>(phys_inner + 0x38u);
    if (!jph_sys) return false;
    void* npq = jph_sys + 0x120u;

    JphRRayCast ray{};
    ray.origin[0] = origin.x; ray.origin[1] = origin.y; ray.origin[2] = origin.z; ray.origin[3] = 0.0;
    ray.dir[0] = dir.x * max_dist; ray.dir[1] = dir.y * max_dist; ray.dir[2] = dir.z * max_dist; ray.dir[3] = 0.0f;

    JphRayCastResult res{0xFFFFFFFFu, 1.0000001f, 0xFFFFFFFFu};
    VfBpLayerFilter bp_f{kVfBpLayerFilterVtbl};
    VfWheelObjLayerFilter obj_f{kVfWheelObjLayerFilterVtbl};
    VfIgnoreBodiesFilter body_f{kVfIgnoreBodiesFilterVtbl, ignore_body_a, ignore_body_b};
    if (!g_phys_npq_cast_ray(npq, &ray, &res, &bp_f, &obj_f, &body_f)) return false;
    if (res.body_id == 0xFFFFFFFFu || res.fraction <= 0.0f || res.fraction > 1.0f) return false;

    const float hit_d = res.fraction * max_dist;
    const double hx = origin.x + static_cast<double>(dir.x * hit_d);
    const double hy = origin.y + static_cast<double>(dir.y * hit_d);
    const double hz = origin.z + static_cast<double>(dir.z * hit_d);

    dt_vf::Vec3 surf_nrm{0.0f, 1.0f, 0.0f};
    if (hit_d > 0.02f) {
        // Recover surface normal via two tiny orthogonal tangent-offset NPQ rays using the SAME
        // VfIgnoreBodiesFilter(ignore_body_a, ignore_body_b) so the vehicle's own chassis/body can never
        // pollute the contact normal on steep grades, bridges, concrete pads, or flatbed ramps!
        const dt_vf::Vec3 ray_dir = dt_vf::normalize_or(dir, {0.0f, -1.0f, 0.0f});
        const dt_vf::Vec3 ref_ax = (dt_vf::absf(ray_dir.x) < 0.85f)
            ? dt_vf::Vec3{1.0f, 0.0f, 0.0f} : dt_vf::Vec3{0.0f, 0.0f, 1.0f};
        const dt_vf::Vec3 t1 = dt_vf::normalize_or(dt_vf::cross(ray_dir, ref_ax), {1.0f, 0.0f, 0.0f});
        const dt_vf::Vec3 t2 = dt_vf::normalize_or(dt_vf::cross(ray_dir, t1), {0.0f, 0.0f, 1.0f});

        auto probe_offset = [&](const dt_vf::Vec3& off, dt_vf::Vec3& out_rel) -> bool {
            JphRRayCast sray{};
            sray.origin[0] = origin.x + static_cast<double>(off.x);
            sray.origin[1] = origin.y + static_cast<double>(off.y);
            sray.origin[2] = origin.z + static_cast<double>(off.z);
            sray.origin[3] = 0.0;
            sray.dir[0] = dir.x * max_dist;
            sray.dir[1] = dir.y * max_dist;
            sray.dir[2] = dir.z * max_dist;
            sray.dir[3] = 0.0f;
            JphRayCastResult sres{0xFFFFFFFFu, 1.0000001f, 0xFFFFFFFFu};
            if (!g_phys_npq_cast_ray(npq, &sray, &sres, &bp_f, &obj_f, &body_f)) return false;
            if (sres.body_id == 0xFFFFFFFFu || sres.fraction <= 0.0f || sres.fraction > 1.0f) return false;
            const float sd = sres.fraction * max_dist;
            const float dd = sd - hit_d;
            if (!dt_vf::isfinite_f(dd) || dt_vf::absf(dd) > 0.35f) return false;
            out_rel = {off.x + dir.x * dd, off.y + dir.y * dd, off.z + dir.z * dd};
            return true;
        };

        constexpr float kOffM = 0.08f;
        dt_vf::Vec3 e1{}, e2{};
        bool ok1 = probe_offset(t1 * kOffM, e1);
        if (!ok1 && probe_offset(t1 * -kOffM, e1)) {
            e1 = e1 * -1.0f;
            ok1 = true;
        }
        bool ok2 = probe_offset(t2 * kOffM, e2);
        if (!ok2 && probe_offset(t2 * -kOffM, e2)) {
            e2 = e2 * -1.0f;
            ok2 = true;
        }
        if (ok1 && ok2) {
            dt_vf::Vec3 rn = dt_vf::cross(e1, e2);
            if (dt_vf::isfinite_f(rn.x) && dt_vf::isfinite_f(rn.y) && dt_vf::isfinite_f(rn.z)
                && dt_vf::length_sq(rn) > 1e-8f) {
                if (dt_vf::dot(rn, dir) > 0.0f) rn = rn * -1.0f;
                surf_nrm = dt_vf::normalize_or(rn, {0.0f, 1.0f, 0.0f});
            }
        }
    }

    out_hit.hit = true;
    out_hit.dist_m = hit_d;
    out_hit.hit_pos = {static_cast<float>(hx), static_cast<float>(hy), static_cast<float>(hz)};
    out_hit.hit_normal = surf_nrm;
    out_hit.hit_body_id = res.body_id;
    return true;
}

void live_jolt_add_impulse_at_point(uint32_t body_id, const dt_vf::Vec3& imp, const dt_vf::Vec3d& pt, void*) {
    if (body_id == 0xFFFFFFFFu || !g_active_world || !g_jph_bi_add_impulse_pt) return;
    void* physics = world_physics(g_active_world);
    void* bi = physics_body_interface(physics);
    if (!bi) return;
    alignas(16) float imp_f[4] = {imp.x, imp.y, imp.z, 0.0f};
    alignas(32) double pt_d[4] = {pt.x, pt.y, pt.z, 0.0};
    g_jph_bi_add_impulse_pt(bi, &body_id, imp_f, pt_d);
}

void live_jolt_add_angular_impulse(uint32_t body_id, const dt_vf::Vec3& ang_imp, void*) {
    if (body_id == 0xFFFFFFFFu || !g_active_world || !g_jph_bi_add_ang_impulse) return;
    void* physics = world_physics(g_active_world);
    void* bi = physics_body_interface(physics);
    if (!bi) return;
    alignas(16) float imp_f[4] = {ang_imp.x, ang_imp.y, ang_imp.z, 0.0f};
    g_jph_bi_add_ang_impulse(bi, &body_id, imp_f);
}

bool terrain_memory_readable(uintptr_t address, size_t size) {
    if (!dt_vf::is_aligned_user_ptr(address, 1u) || size > UINTPTR_MAX - address) return false;
    const uintptr_t end = address + size;
    while (address < end) {
        DtVfMemoryRegion region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region))
            || region.state != 0x1000u || !(region.protect & 0xEEu) || (region.protect & 0x100u)
            || region.base > address || region.region_size > UINTPTR_MAX - region.base)
            return false;
        const uintptr_t region_end = region.base + region.region_size;
        if (region_end <= address) return false;
        address = region_end;
    }
    return true;
}

struct LiveTerrainCutScope {
    void* world;
    void* grain_system;
    void* previous_edit;
    void* previous_query;
    dt_vf::TerrainMaterialCutTable cuts{};
    uint32_t material_limit = 0u;
    bool material_rows_read = false;

    explicit LiveTerrainCutScope(void* live_world)
        : world(live_world),
          grain_system(live_world && g_build->off_world_grains
              ? static_cast<uint8_t*>(live_world) + g_build->off_world_grains : nullptr),
          previous_edit(g_vf.terrain_edit_ctx), previous_query(g_vf.terrain_mat_query_ctx) {
        g_vf.terrain_edit_ctx = this;
        g_vf.terrain_mat_query_ctx = this;
    }
    ~LiveTerrainCutScope() {
        g_vf.terrain_edit_ctx = previous_edit;
        g_vf.terrain_mat_query_ctx = previous_query;
    }

    uint32_t material_count_limit() {
        if (world != g_active_world) return dt_vf::kStockTerrainMaterialCount;
        if (material_limit == 0u) {
            material_limit = dt_vf::active_grain_material_limit(g_api, g_build == &kBuild27290801, grain_system);
        }
        return material_limit;
    }

    const dt_vf::TerrainMaterialCutTable& materials() {
        if (!material_rows_read) {
            material_rows_read = true;
            const uintptr_t field = reinterpret_cast<uintptr_t>(world) + g_build->off_world_material_rows;
            uintptr_t rows[3]{};
            if (terrain_memory_readable(field, sizeof(rows))) {
                memcpy(rows, reinterpret_cast<const void*>(field), sizeof(rows));
                cuts = dt_vf::read_terrain_material_cuts(
                    rows, &terrain_memory_readable, material_count_limit(),
                    g_build->vec_size_abi, g_build->material_row_stride, g_build->material_row_cut_offset);
            }
        }
        return cuts;
    }
};

struct LiveTerrainGrid {
    uint8_t* ground;
    uint32_t width, height;
    float cell_size;
    int32_t origin_x, origin_z;

    uint32_t surface_material(double x, double z) const {
        const double cx = static_cast<float>(x) / cell_size - static_cast<double>(origin_x);
        const double cz = static_cast<float>(z) / cell_size - static_cast<double>(origin_z);
        if (!(cx >= 0.0 && cx < width && cz >= 0.0 && cz < height)) return dt_vf::kGroundMaterialSlots;
        const GroundCell* cell = g_ground_read_cell(ground, static_cast<uint32_t>(cz) * width
                                                          + static_cast<uint32_t>(cx));
        if (!cell) return dt_vf::kGroundMaterialSlots;
        for (int layer = 3; layer >= 0; --layer) {
            if (cell->layer_h[layer] > 0.0f) {
                return (cell->flags >> (static_cast<uint32_t>(layer) * 8u)) & 0x1Fu;
            }
        }
        return dt_vf::kGroundMaterialSlots;
    }
};

LiveTerrainGrid live_cut_grid(const LiveTerrainCutScope* scope) {
    if (!scope || !scope->world || scope->world != g_active_world || !g_ground_read_cell) return {};
    auto* world = static_cast<uint8_t*>(scope->world);
    if (world[g_build->off_world_terrain_lock] != 0u) return {};
    auto* ground = world + g_build->off_world_ground;
    // The grid descriptor moved inside Ground. Cell callbacks still take the object base.
    const auto* grid = ground + g_build->off_ground_width;
    const uint32_t gw = *reinterpret_cast<const uint32_t*>(grid);
    const uint32_t gh = *reinterpret_cast<const uint32_t*>(grid + 0x4u);
    const float cell_sz = *reinterpret_cast<const float*>(grid + 0x10u);
    if (!gw || !gh || gw > INT32_MAX || gh > INT32_MAX || gh > UINT32_MAX / gw
        || !(cell_sz >= 0.05f && cell_sz <= 8.0f)) return {};
    const int32_t org_x = *reinterpret_cast<const int32_t*>(grid + 0x20u);
    const int32_t org_z = *reinterpret_cast<const int32_t*>(grid + 0x24u);
    return {ground, gw, gh, cell_sz, org_x, org_z};
}

float live_cut_terrain(double x, double z, float target_y, float radius_m,
                       uint32_t* out_mat_id, void* context, float refusal_pa) {
    auto* scope = static_cast<LiveTerrainCutScope*>(context);
    const auto grid = live_cut_grid(scope);
    const auto& [ground, gw, gh, cell_sz, org_x, org_z] = grid;
    if (!ground || !g_ground_write_cell || !g_world_on_ground_modified || !dt_vf::isfinite_f(target_y))
        return 0.0f;
    const uint32_t material = grid.surface_material(x, z);
    if (scope->materials().pressure(material) >= refusal_pa) return 0.0f;

    const auto* world = static_cast<const uint8_t*>(scope->world);
    const auto* chunk_meta = *reinterpret_cast<const uint8_t* const*>(world + g_build->off_world_chunk_meta);
    const uint32_t chunk_cols = *reinterpret_cast<const uint32_t*>(ground + g_build->off_ground_width + 8u);
    if (!chunk_meta || !chunk_cols) return 0.0f;

    const float fx = static_cast<float>(x);
    const float fz = static_cast<float>(z);
    const float rad = dt_vf::clampf(radius_m, 0.16f, 1.40f);
    const float rad_sq = rad * rad;
    const auto bounds = [&](float pos, int32_t origin, uint32_t size, double delta) {
        const double cell = (static_cast<double>(pos) + delta) / cell_sz - origin;
        return static_cast<uint32_t>(cell <= 0.0 ? 0.0 : (cell >= size ? size - 1u : cell));
    };
    const uint32_t x0 = bounds(fx, org_x, gw, -rad);
    const uint32_t x1 = bounds(fx, org_x, gw, rad);
    const uint32_t z0 = bounds(fz, org_z, gh, -rad);
    const uint32_t z1 = bounds(fz, org_z, gh, rad);

    float carved_vol = 0.0f;
    const float cell_area = cell_sz * cell_sz;
    const float max_cut = dt_vf::clampf(g_vf.active_dig_max_cut_m, 0.005f, 0.080f);
    for (uint32_t cz = z0; cz <= z1; ++cz) {
        for (uint32_t cx = x0; cx <= x1; ++cx) {
            const float wx = static_cast<float>((static_cast<double>(cx) + org_x + 0.5) * cell_sz);
            const float wz = static_cast<float>((static_cast<double>(cz) + org_z + 0.5) * cell_sz);
            const float d2 = (wx - fx) * (wx - fx) + (wz - fz) * (wz - fz);
            if (d2 > rad_sq) continue;
            const uint32_t cell_idx = cz * gw + cx;
            if (terrain_chunk_protected(*g_build, chunk_meta, chunk_cols, cx, cz)) continue;

            const GroundCell* src = g_ground_read_cell(ground, cell_idx);
            if (!src) continue;
            GroundCell cell = *src;
            const float layers_sum = cell.layer_h[0] + cell.layer_h[1] + cell.layer_h[2] + cell.layer_h[3];
            if (!dt_vf::isfinite_f(layers_sum) || layers_sum <= 0.005f || !dt_vf::isfinite_f(cell.base_height)) continue;
            const float surf_y = cell.base_height + layers_sum;
            // Smooth flat-bottomed falloff across each cutting-edge sample (vanilla-style clean trench!)
            const float r_norm = d2 / rad_sq;
            const float falloff = 1.0f - r_norm * r_norm * 0.55f;
            const float cut_want = dt_vf::minf((surf_y - target_y) * falloff, max_cut);
            if (cut_want <= 0.002f) continue;

            const float removed = dt_vf::cut_matching_terrain_layers(
                cell.layer_h, cell.flags, material, dt_vf::minf(cut_want, layers_sum - 0.002f));
            if (removed <= 0.0f) continue;
            cell.flags &= 0xFFFFFF1Fu;
            if (g_ground_cell_set_compact) {
                const float new_sum = cell.layer_h[0] + cell.layer_h[1] + cell.layer_h[2] + cell.layer_h[3];
                g_ground_cell_set_compact(&cell, new_sum);
            }
            g_ground_write_cell(ground, cell_idx, &cell);
            g_world_on_ground_modified(scope->world, cell_idx);
            carved_vol += removed * cell_area;
        }
    }
    if (carved_vol > 0.0f && out_mat_id) *out_mat_id = material;
    return carved_vol;
}

float live_terrain_dig_cb(double x, double z, float target_y, float radius_m, uint32_t* material, void* ctx) {
    return live_cut_terrain(x, z, target_y, radius_m, material, ctx, dt_vf::kMaxDiggableSoilCutPa);
}

float live_terrain_trench_cb(double x, double z, float target_y, float radius_m, uint32_t* material, void* ctx) {
    return live_cut_terrain(x, z, target_y, radius_m, material, ctx, dt_vf::kProtectedTerrainCutPa);
}

void live_terrain_deposit_cb(double x, double z, float radius_m, uint32_t mat_id, float volume_m3, void* ctx) {
    auto* scope = static_cast<LiveTerrainCutScope*>(ctx);
    if (!scope || !scope->world || scope->world != g_active_world || !g_world_deposit_circle || volume_m3 <= 1e-4f
        || mat_id >= scope->materials().count) return;
    // Minimum 0.62 m radius (~19 cells on 0.25 m grid) prevents unnatural single-cell heightfield cones.
    g_world_deposit_circle(scope->world, static_cast<float>(x), static_cast<float>(z),
                           dt_vf::clampf(radius_m, 0.62f, 1.40f), mat_id, dt_vf::clampf(volume_m3, 0.001f, 0.16f));
}

inline double* world_credits_ptr(void* world) {
    if (!world || !g_build) return nullptr;
    auto* w = static_cast<uint8_t*>(world);
    if (g_build->off_world_credits_ptr != 0u) {
        auto* econ = *reinterpret_cast<uint8_t**>(w + g_build->off_world_credits_ptr);
        if (!dt_vf::is_canonical_user_ptr(reinterpret_cast<uintptr_t>(econ))) return nullptr;
        const bool alt = (econ[0x70u] != 0u);
        return reinterpret_cast<double*>(econ + (alt ? 0xA8u : 0x68u));
    }
    return reinterpret_cast<double*>(w + g_build->off_world_credits);
}

inline const uint8_t* world_chains_vec_ptr(const uint8_t* wbytes) {
    if (!wbytes || !g_build) return nullptr;
    if (g_build->off_world_chains_ptr != 0u) {
        const auto* blk = *reinterpret_cast<const uint8_t* const*>(wbytes + g_build->off_world_chains_ptr);
        if (!dt_vf::is_canonical_user_ptr(reinterpret_cast<uintptr_t>(blk))) return nullptr;
        return blk + g_build->off_world_chains;
    }
    return wbytes + g_build->off_world_chains;
}

bool live_host_economy_charge_cb(int32_t /*player_slot*/, double cost_credits, void*) {
    if (!g_active_world || !dt_vf::isfinite_d(cost_credits) || cost_credits < 0.0) return false;
    double* credits_ptr = world_credits_ptr(g_active_world);
    if (!credits_ptr || !dt_vf::isfinite_d(*credits_ptr) || *credits_ptr + 1e-6 < cost_credits) return false;
    *credits_ptr -= cost_credits;
    return true;
}

inline void destroy_live_jolt_body(void* physics, uint32_t body_id) {
    if (!physics || body_id == 0xFFFFFFFFu) return;
    // Remove from the Jolt broadphase on every build before Physics::destroyBody frees tracking
    // entries so stowed or rebuilt vehicles never leave ghost colliders behind.
    if (g_jolt_set_active) g_jolt_set_active(physics, body_id, 0u);
    if (g_phys_destroy_body) g_phys_destroy_body(physics, body_id);
}

void destroy_jolt_bodies_cb(uint32_t solid_id, uint32_t walk_id, void* jolt_world_ptr, void*) {
    if (!jolt_world_ptr || jolt_world_ptr != g_active_world) return;
    void* physics = world_physics(jolt_world_ptr);
    if (!physics) return;
    destroy_live_jolt_body(physics, solid_id);
    destroy_live_jolt_body(physics, walk_id);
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

void* wrap_shape_with_com_offset(void* inner_shape, const dt_vf::Vec3& desired_com_local) {
    if (!inner_shape) return nullptr;
    if (!g_jph_offset_com_create) return inner_shape;

    // Query inner compound shape's automatic CoM via JPH::Shape::GetCenterOfMass (vtbl[3], Win64 sret in rcx)
    alignas(16) float inner_com[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    auto** vtbl = *reinterpret_cast<void***>(inner_shape);
    if (vtbl && vtbl[3]) {
        auto get_com = reinterpret_cast<JphShapeGetComFn>(vtbl[3]);
        get_com(inner_com, inner_shape);
    }

    const float dx = dt_vf::isfinite_f(inner_com[0]) ? (desired_com_local.x - inner_com[0]) : desired_com_local.x;
    const float dy = dt_vf::isfinite_f(inner_com[1]) ? (desired_com_local.y - inner_com[1]) : desired_com_local.y;
    const float dz = dt_vf::isfinite_f(inner_com[2]) ? (desired_com_local.z - inner_com[2]) : desired_com_local.z;

    struct alignas(16) OcomSettingsBuf { uint8_t data[0x60]; } ocom{};
    *reinterpret_cast<void**>(ocom.data + 0x48u) = inner_shape;
    auto* off_f = reinterpret_cast<float*>(ocom.data + 0x50u);
    off_f[0] = dx;
    off_f[1] = dy;
    off_f[2] = dz;
    off_f[3] = 0.0f;

    DtShapeResult res{};
    g_jph_offset_com_create(&res, ocom.data);

    // OffsetCenterOfMassShapeSettings::Create caches a RefConst<Shape> inside ocom.data+0x18 (state==1).
    // Release that cached ref cleanly before ocom leaves scope so returned shape has exact refcount == 1!
    if (ocom.data[0x38u] == 1u) {
        void* cached = *reinterpret_cast<void**>(ocom.data + 0x18u);
        if (cached) jph_release_shape(cached);
    } else if (ocom.data[0x38u] == 2u && g_jph_shape_sub_dtor) {
        g_jph_shape_sub_dtor(ocom.data + 0x18u);
    }

    if (res.state == 1u && res.shape) {
        // DecoratedShape::DecoratedShape incremented inner_shape's refcount; release our creator ref.
        jph_release_shape(inner_shape);
        return res.shape;
    }
    if (res.state == 2u && g_jph_shape_sub_dtor) {
        g_jph_shape_sub_dtor(&res);
    }
    return inner_shape;
}

uint32_t spawn_jolt_dynamic_body(void* physics, void* shape, const dt_vf::Vec3d& pos,
                                 const dt_vf::Quat& rot, const dt_vf::Vec3& vel,
                                 const dt_vf::Vec3& ang_vel, float mass_kg,
                                 const dt_vf::Vec3& inertia_radius_m) {
    if (!physics || !shape || !g_phys_add_body) return 0xFFFFFFFFu;
    const float m = dt_vf::maxf(250.0f, mass_kg);
    const float rx = (inertia_radius_m.x > 0.1f) ? inertia_radius_m.x : 1.18f;
    const float ry = (inertia_radius_m.y > 0.1f) ? inertia_radius_m.y : 1.18f;
    const float rz = (inertia_radius_m.z > 0.1f) ? inertia_radius_m.z : 1.00f;

    struct alignas(16) BcsBuf { uint8_t data[0x110]; } bcs{};
    reinterpret_cast<double*>(bcs.data + 0x00)[0] = pos.x;
    reinterpret_cast<double*>(bcs.data + 0x00)[1] = pos.y;
    reinterpret_cast<double*>(bcs.data + 0x00)[2] = pos.z;
    reinterpret_cast<float*>(bcs.data + 0x20)[0] = rot.x;
    reinterpret_cast<float*>(bcs.data + 0x20)[1] = rot.y;
    reinterpret_cast<float*>(bcs.data + 0x20)[2] = rot.z;
    reinterpret_cast<float*>(bcs.data + 0x20)[3] = rot.w;
    reinterpret_cast<float*>(bcs.data + 0x30)[0] = vel.x;
    reinterpret_cast<float*>(bcs.data + 0x30)[1] = vel.y;
    reinterpret_cast<float*>(bcs.data + 0x30)[2] = vel.z;
    reinterpret_cast<float*>(bcs.data + 0x40)[0] = ang_vel.x;
    reinterpret_cast<float*>(bcs.data + 0x40)[1] = ang_vel.y;
    reinterpret_cast<float*>(bcs.data + 0x40)[2] = ang_vel.z;
    *reinterpret_cast<uint16_t*>(bcs.data + 0x58) = 1u; // ObjectLayer 1 = MOVING (collides with terrain/rocks/vehicles; ignores WalkableDeck 8)
    *reinterpret_cast<uint32_t*>(bcs.data + 0x68) = 0xFFFFFFFFu;
    *reinterpret_cast<uint32_t*>(bcs.data + 0x6C) = 0xFFFFFFFFu;
    *reinterpret_cast<uint64_t*>(bcs.data + 0x70) = 0x0000010000003F02ull; // Dynamic(2), AllowedDOFs(0x3F), UseManifoldReduction(1)
    bcs.data[0x78] = 1u;                                       // mEnhancedInternalEdgeRemoval (smooth heightfield/mesh seams)
    // Byte +0x79 (mAllowSleeping) kept 0 so suspension & slope-hold impulses stay continuously responsive
    reinterpret_cast<float*>(bcs.data + 0x7C)[0] = 0.14f;      // mFriction (glides cleanly over rut bellies while walls/rocks collide normally)
    reinterpret_cast<float*>(bcs.data + 0x80)[0] = 0.0f;       // mRestitution
    reinterpret_cast<float*>(bcs.data + 0x84)[0] = 0.05f;      // mLinearDamping
    reinterpret_cast<float*>(bcs.data + 0x88)[0] = 0.25f;      // mAngularDamping
    reinterpret_cast<float*>(bcs.data + 0x8C)[0] = 500.0f;     // mMaxLinearVelocity
    reinterpret_cast<float*>(bcs.data + 0x90)[0] = 47.12389f;  // mMaxAngularVelocity
    reinterpret_cast<float*>(bcs.data + 0x94)[0] = 1.0f;       // mGravityFactor (true Jolt gravity!)
    bcs.data[0xA0] = 2u;                                       // EOverrideMassProperties::MassAndInertiaProvided
    reinterpret_cast<float*>(bcs.data + 0xA4)[0] = 1.0f;       // mInertiaMultiplier
    reinterpret_cast<float*>(bcs.data + 0xB0)[0] = m;          // mMassPropertiesOverride.mMass
    auto* inertia = reinterpret_cast<float*>(bcs.data + 0xC0); // Mat44 diagonal inertia tensor
    inertia[0]  = dt_vf::maxf(100.0f, m * rx * rx);
    inertia[5]  = dt_vf::maxf(100.0f, m * ry * ry);
    inertia[10] = dt_vf::maxf(100.0f, m * rz * rz);
    inertia[15] = 1.0f;
    *reinterpret_cast<void**>(bcs.data + 0x108) = shape;
    __atomic_add_fetch(reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(shape) + 8), 1, __ATOMIC_RELAXED);

    const uint32_t bid = g_phys_add_body(physics, bcs.data, 0u /* EActivation::Activate */);
    if (g_jph_bcs_dtor) g_jph_bcs_dtor(bcs.data);
    return bid;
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

bool read_jolt_dynamic_body_state(void* bi, uint32_t body_id, dt_vf::Vec3d& out_pos, dt_vf::Quat& out_rot,
                                  dt_vf::Vec3& out_vel, dt_vf::Vec3& out_ang_vel) {
    if (!bi || body_id == 0xFFFFFFFFu || !g_jph_bi_get_position || !g_jph_bi_get_rotation || !g_jph_bi_get_lin_ang_vel) {
        return false;
    }
    alignas(32) double pos_d[4]{};
    alignas(16) float rot_f[4]{};
    alignas(16) float vel_f[4]{};
    alignas(16) float ang_f[4]{};
    g_jph_bi_get_position(pos_d, bi, &body_id);
    g_jph_bi_get_rotation(rot_f, bi, &body_id);
    g_jph_bi_get_lin_ang_vel(bi, &body_id, vel_f, ang_f);
    if (!dt_vf::isfinite_d(pos_d[0]) || !dt_vf::isfinite_d(pos_d[1]) || !dt_vf::isfinite_d(pos_d[2])
        || !dt_vf::isfinite_f(rot_f[0]) || !dt_vf::isfinite_f(rot_f[1])
        || !dt_vf::isfinite_f(rot_f[2]) || !dt_vf::isfinite_f(rot_f[3])) {
        return false;
    }
    out_pos = {pos_d[0], pos_d[1], pos_d[2]};
    out_rot = dt_vf::quat_normalize({rot_f[0], rot_f[1], rot_f[2], rot_f[3]});
    out_vel = {
        dt_vf::isfinite_f(vel_f[0]) ? vel_f[0] : 0.0f,
        dt_vf::isfinite_f(vel_f[1]) ? vel_f[1] : 0.0f,
        dt_vf::isfinite_f(vel_f[2]) ? vel_f[2] : 0.0f,
    };
    out_ang_vel = {
        dt_vf::isfinite_f(ang_f[0]) ? ang_f[0] : 0.0f,
        dt_vf::isfinite_f(ang_f[1]) ? ang_f[1] : 0.0f,
        dt_vf::isfinite_f(ang_f[2]) ? ang_f[2] : 0.0f,
    };
    return true;
}

bool jolt_dynamic_api_ready() {
    return g_jolt_get_bi != nullptr
        && g_jph_bi_get_position != nullptr
        && g_jph_bi_get_rotation != nullptr
        && g_jph_bi_get_lin_ang_vel != nullptr
        && g_jph_bi_add_impulse_pt != nullptr
        && g_jph_bi_add_ang_impulse != nullptr
        && g_jph_offset_com_create != nullptr;
}

/* Post-Jolt readback & body-lifecycle phase (runs at top of hook_avatar_world_step IMMEDIATELY AFTER
 * Dirt Town's Jolt Physics::step at the start of World::step, and BEFORE step_fixed_tick applies
 * impulses for the NEXT tick's Physics::step!):
 *  - Ensures local-authority ground vehicles own a Dynamic Layer 1 Jolt rigid body with OffsetCenterOfMassShape
 *  - Applies explicit respawn/load teleports cleanly
 *  - Snapshots [T-1] render pose and reads TRUE post-Jolt [T] (pos, rot, vel, ang_vel) where gravity
 *    and rigid contacts have already resolved, syncing walkable decks and air-ride seat acceleration 1:1. */
void prepare_jolt_bodies_pre_step(void* world, float fixed_dt) {
    void* physics = world_physics(world);
    void* bi = physics_body_interface(physics);
    const bool dyn_ready = jolt_dynamic_api_ready() && (bi != nullptr);

    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || !physics || v.blueprint_idx >= g_vf.blueprint_count) {
            if (physics && v.jolt_world_ptr == world) {
                destroy_live_jolt_body(physics, v.jolt_solid_body_id);
                destroy_live_jolt_body(physics, v.jolt_walk_body_id);
            }
            v.jolt_solid_body_id = 0xFFFFFFFFu;
            v.jolt_walk_body_id = 0xFFFFFFFFu;
            v.jolt_world_ptr = nullptr;
            v.has_jolt_sync_pose = 0u;
            v.jolt_dynamic_active = 0u;
            v.jolt_teleport_dirty = 0u;
            continue;
        }
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;

        const bool is_local_auth = (v.auth.active_controller() == g_vf.local_player_slot);
        const bool want_dynamic = is_local_auth && dyn_ready;
        const uint8_t want_dyn_u8 = want_dynamic ? 1u : 0u;

        if (v.jolt_solid_body_id == 0xFFFFFFFFu || v.jolt_world_ptr != world
            || v.jolt_dynamic_active != want_dyn_u8) {
            if (v.jolt_world_ptr == world) {
                destroy_live_jolt_body(physics, v.jolt_solid_body_id);
                destroy_live_jolt_body(physics, v.jolt_walk_body_id);
            }
            v.jolt_solid_body_id = 0xFFFFFFFFu;
            v.jolt_walk_body_id = 0xFFFFFFFFu;
            v.jolt_world_ptr = world;
            v.jolt_shapes_dirty = 0u;
            v.jolt_teleport_dirty = 0u;
            v.has_jolt_sync_pose = 0u;
            v.jolt_dynamic_active = 0u;
            v.jolt_com_local = v.undercarriage.com_local;

            const uint32_t sn = bp.collision.export_jolt_solid_shapes(
                v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle,
                want_dynamic, want_dynamic && (v.jolt_boom_cutting_mode != 0u));
            void* raw_shape = create_jolt_compound_shape(g_shape_scratch, sn);
            if (raw_shape) {
                if (want_dynamic) {
                    void* wrapped = wrap_shape_with_com_offset(raw_shape, v.jolt_com_local);
                    v.jolt_solid_body_id = spawn_jolt_dynamic_body(
                        physics, wrapped, v.pos, v.rot, v.vel, v.ang_vel,
                        v.undercarriage.mass_kg, v.undercarriage.inertia_radius_m);
                    jph_release_shape(wrapped);
                    if (v.jolt_solid_body_id != 0xFFFFFFFFu) {
                        v.jolt_dynamic_active = 1u;
                    }
                } else {
                    v.jolt_solid_body_id = spawn_jolt_kinematic_body(
                        physics, raw_shape, v.pos, v.rot, 2u, v.undercarriage.mass_kg);
                    jph_release_shape(raw_shape);
                }
            }
            const uint32_t wn = bp.collision.export_jolt_walkable_shapes(v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle);
            if (wn > 0u) {
                void* walk_shape = create_jolt_compound_shape(g_shape_scratch, wn);
                if (walk_shape) {
                    v.jolt_walk_body_id = spawn_jolt_kinematic_body(physics, walk_shape, v.pos, v.rot, 8u, v.undercarriage.mass_kg);
                    jph_release_shape(walk_shape);
                }
            }
            v.snap_render_pose();
            v.last_jolt_sync_pos = v.pos;
            v.last_jolt_sync_rot = v.rot;
            v.has_jolt_sync_pose = 1u;
            v.jolt_pre_vel_y = v.vel.y;
        } else if (v.jolt_dynamic_active != 0u) {
            if (v.jolt_teleport_dirty != 0u) {
                alignas(32) double pos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
                alignas(16) float quat_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};
                alignas(16) float zero_f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if (g_phys_set_body_xform) {
                    g_phys_set_body_xform(physics, v.jolt_solid_body_id, pos_d, quat_f);
                    if (v.jolt_walk_body_id != 0xFFFFFFFFu) {
                        g_phys_set_body_xform(physics, v.jolt_walk_body_id, pos_d, quat_f);
                    }
                }
                if (g_jph_bi_set_lin_ang_vel) {
                    g_jph_bi_set_lin_ang_vel(bi, &v.jolt_solid_body_id, zero_f, zero_f);
                }
                if (g_jph_bi_activate) {
                    g_jph_bi_activate(bi, &v.jolt_solid_body_id);
                }
                v.jolt_teleport_dirty = 0u;
                v.snap_render_pose();
                v.last_jolt_sync_pos = v.pos;
                v.last_jolt_sync_rot = v.rot;
                v.jolt_pre_vel_y = 0.0f;
            } else {
                // Capture tick [T-1] render pose right before applying Jolt's post-Physics::step [T] state!
                if (!v.has_render_pose) v.snap_render_pose();
                v.prev_pos = v.pos;
                v.prev_rot = v.rot;
                v.prev_seat_heave_m = v.op.seat_heave_m;

                dt_vf::Vec3d jpos{};
                dt_vf::Quat jrot{};
                dt_vf::Vec3 jvel{}, jang{};
                if (read_jolt_dynamic_body_state(bi, v.jolt_solid_body_id, jpos, jrot, jvel, jang)) {
                    const dt_vf::DynamicBodySafetyResult sres = g_vf.apply_jolt_dynamic_post_step(
                        i, jpos, jrot, jvel, jang, fixed_dt, live_terrain_cb, world);
                    if (sres.pos_rescued && g_phys_set_body_xform) {
                        alignas(32) double rpos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
                        alignas(16) float rrot_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};
                        g_phys_set_body_xform(physics, v.jolt_solid_body_id, rpos_d, rrot_f);
                    }
                    if ((sres.vel_clamped || sres.ang_vel_clamped) && g_jph_bi_set_lin_ang_vel) {
                        alignas(16) float rvel_f[4] = {v.vel.x, v.vel.y, v.vel.z, 0.0f};
                        alignas(16) float rang_f[4] = {v.ang_vel.x, v.ang_vel.y, v.ang_vel.z, 0.0f};
                        g_jph_bi_set_lin_ang_vel(bi, &v.jolt_solid_body_id, rvel_f, rang_f);
                    }
                    if (v.jolt_walk_body_id != 0xFFFFFFFFu && g_phys_set_body_xform) {
                        alignas(32) double pos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
                        alignas(16) float quat_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};
                        g_phys_set_body_xform(physics, v.jolt_walk_body_id, pos_d, quat_f);
                    }
                    v.last_jolt_sync_pos = v.pos;
                    v.last_jolt_sync_rot = v.rot;
                    v.has_jolt_sync_pose = 1u;
                }
            }
        }
    }
}

/* Pre-Jolt shape update & kinematic sync (runs immediately AFTER step_fixed_tick, BEFORE Jolt Physics::step):
 *  - Dynamic bodies: swaps compound shape IN PLACE via BodyInterface::SetShape (zero body destroy/recreate,
 *    preserving tow-chains, velocity, and exact CoM!) whenever articulated arms/buckets/attachments change.
 *  - Kinematic remote MP proxies: syncs Layer 2 & Layer 8 body transforms. */
void finish_jolt_bodies_pre_step(void* world) {
    void* physics = world_physics(world);
    if (!physics) return;
    void* bi = physics_body_interface(physics);

    for (uint32_t i = 0; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count || v.jolt_world_ptr != world) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin || v.jolt_solid_body_id == 0xFFFFFFFFu) continue;

        if (v.jolt_dynamic_active != 0u) {
            if (v.jolt_shapes_dirty != 0u && bi && g_jph_bi_set_shape) {
                const uint32_t sn = bp.collision.export_jolt_solid_shapes(
                    v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle,
                    true, v.jolt_boom_cutting_mode != 0u);
                void* raw_shape = create_jolt_compound_shape(g_shape_scratch, sn);
                if (raw_shape) {
                    void* wrapped = wrap_shape_with_com_offset(raw_shape, v.jolt_com_local);
                    g_jph_bi_set_shape(bi, &v.jolt_solid_body_id, wrapped, 0u /* update_mass=false */, 0u /* Activate */);
                    jph_release_shape(wrapped);
                }
                v.jolt_shapes_dirty = 0u;
            }
            if (v.jolt_teleport_dirty != 0u) {
                alignas(32) double pos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
                alignas(16) float quat_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};
                alignas(16) float zero_f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if (g_phys_set_body_xform) {
                    g_phys_set_body_xform(physics, v.jolt_solid_body_id, pos_d, quat_f);
                    if (v.jolt_walk_body_id != 0xFFFFFFFFu) {
                        g_phys_set_body_xform(physics, v.jolt_walk_body_id, pos_d, quat_f);
                    }
                }
                if (bi && g_jph_bi_set_lin_ang_vel) {
                    g_jph_bi_set_lin_ang_vel(bi, &v.jolt_solid_body_id, zero_f, zero_f);
                }
                v.jolt_teleport_dirty = 0u;
                v.snap_render_pose();
            }
        } else {
            // Kinematic body (remote MP proxy or fallback)
            if (v.jolt_shapes_dirty != 0u && bi && g_jph_bi_set_shape) {
                const uint32_t sn = bp.collision.export_jolt_solid_shapes(v.pose, g_shape_scratch, dt_vf::kMaxCollidersPerVehicle);
                void* solid_shape = create_jolt_compound_shape(g_shape_scratch, sn);
                if (solid_shape) {
                    g_jph_bi_set_shape(bi, &v.jolt_solid_body_id, solid_shape, 0u, 1u);
                    jph_release_shape(solid_shape);
                }
                v.jolt_shapes_dirty = 0u;
            }
            if (g_phys_set_body_xform) {
                bool pose_changed = (v.has_jolt_sync_pose == 0u);
                if (!pose_changed) {
                    const double dx = v.pos.x - v.last_jolt_sync_pos.x;
                    const double dy = v.pos.y - v.last_jolt_sync_pos.y;
                    const double dz = v.pos.z - v.last_jolt_sync_pos.z;
                    const float qdot = v.rot.x * v.last_jolt_sync_rot.x + v.rot.y * v.last_jolt_sync_rot.y
                                     + v.rot.z * v.last_jolt_sync_rot.z + v.rot.w * v.last_jolt_sync_rot.w;
                    pose_changed = ((dx * dx + dy * dy + dz * dz) > 1e-10) || (dt_vf::absf(qdot) < 0.9999998f);
                }
                if (pose_changed) {
                    alignas(32) double pos_d[4] = {v.pos.x, v.pos.y, v.pos.z, 0.0};
                    alignas(16) float quat_f[4] = {v.rot.x, v.rot.y, v.rot.z, v.rot.w};
                    g_phys_set_body_xform(physics, v.jolt_solid_body_id, pos_d, quat_f);
                    if (v.jolt_walk_body_id != 0xFFFFFFFFu) {
                        g_phys_set_body_xform(physics, v.jolt_walk_body_id, pos_d, quat_f);
                    }
                    v.last_jolt_sync_pos = v.pos;
                    v.last_jolt_sync_rot = v.rot;
                    v.has_jolt_sync_pose = 1u;
                }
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
    if (g_build && g_build->vec_size_abi) {
        const size_t old_n = reinterpret_cast<uintptr_t>(vec->end);
        const size_t old_cap = reinterpret_cast<uintptr_t>(vec->cap);
        if (vec->begin && old_n < old_cap) {
            copy_pick_cand(vec->begin[old_n], cand);
            vec->end = reinterpret_cast<DtPickCandidate*>(old_n + 1u);
            return true;
        }
        if (!g_exe_aligned_alloc || !g_exe_aligned_free) return false;
        const size_t new_cap = old_n > 0 ? old_n * 2u : 8u;
        auto* nb = static_cast<DtPickCandidate*>(g_exe_aligned_alloc(new_cap * sizeof(DtPickCandidate), 32u));
        if (!nb) return false;
        for (size_t i = 0; i < old_n; ++i) copy_pick_cand(nb[i], vec->begin[i]);
        copy_pick_cand(nb[old_n], cand);
        if (vec->begin) g_exe_aligned_free(vec->begin, old_cap * sizeof(DtPickCandidate), 32u);
        vec->begin = nb;
        vec->end = reinterpret_cast<DtPickCandidate*>(old_n + 1u);
        vec->cap = reinterpret_cast<DtPickCandidate*>(new_cap);
        return true;
    }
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
    bool any_active = false;
    for (uint32_t vi = 0; vi < dt_vf::kMaxActiveVehicles; ++vi) {
        auto& v = g_vf.vehicles[vi];
        if (!v.active) continue;
        any_active = true;
        if (!v.chain.winch_attached) {
            v.chain.last_tension_n = 0.0f;
            v.chain.sling_pull_local = {0.0f, -1.0f, 0.0f};
        }
    }
    if (!any_active || !world || !g_phys_get_chain_solver) return;
    void* physics = world_physics(world);
    if (!physics) return;
    const auto* solver = static_cast<const uint8_t*>(g_phys_get_chain_solver(physics));
    if (!solver) return;
    const bool size_abi = g_build->vec_size_abi;
    const size_t chain_stride = g_build->world_chain_stride;
    const auto* wbytes = static_cast<const uint8_t*>(world);
    const uint8_t* chains_hdr = world_chains_vec_ptr(wbytes);
    if (!chains_hdr) return;
    const uint8_t* chains_data = nullptr;
    size_t num_chains = 0u;
    if (!resolve_raw_vec_bytes(
            *reinterpret_cast<const uintptr_t*>(chains_hdr),
            *reinterpret_cast<const uintptr_t*>(chains_hdr + 8u),
            chain_stride, 4096u, size_abi, chains_data, num_chains)
        || !chains_data || num_chains == 0u) {
        return;
    }
    const size_t entry_stride = g_build->chain_solver_entry_stride;
    const uint8_t* entries_begin = nullptr;
    size_t num_entries = 0u;
    if (!resolve_raw_vec_bytes(
            *reinterpret_cast<const uintptr_t*>(solver + g_build->off_chain_solver_entries),
            *reinterpret_cast<const uintptr_t*>(solver + g_build->off_chain_solver_entries + 8u),
            entry_stride, 4096u, size_abi, entries_begin, num_entries)
        || !entries_begin || num_entries == 0u) {
        return;
    }

    for (size_t ci = 0u; ci < num_chains; ++ci) {
        const uint8_t* ln = chains_data + ci * chain_stride;
        const int32_t solver_id = *reinterpret_cast<const int32_t*>(ln + 0xCC);
        if (solver_id < 0 || static_cast<size_t>(solver_id) >= num_entries) continue;
        const uint8_t* se = entries_begin + static_cast<size_t>(solver_id) * entry_stride;
        const float rest_len = *reinterpret_cast<const float*>(se + 0x04);
        const uint8_t* seg_data = nullptr;
        size_t seg_count = 0u;
        double cur_len = 0.0;
        if (resolve_raw_vec_bytes(
                *reinterpret_cast<const uintptr_t*>(se + g_build->off_chain_entry_seg_lens),
                *reinterpret_cast<const uintptr_t*>(se + g_build->off_chain_entry_seg_lens + 8u),
                sizeof(double), 4096u, size_abi, seg_data, seg_count)
            && seg_data && seg_count > 0u) {
            const auto* seg_begin = reinterpret_cast<const double*>(seg_data);
            for (size_t si = 0u; si < seg_count; ++si) cur_len += seg_begin[si];
        }
        const float stretch = static_cast<float>(cur_len - static_cast<double>(rest_len));
        if (stretch <= 0.002f) continue;
        const uint8_t* nodes_begin = nullptr;
        size_t node_count = 0u;
        if (!resolve_raw_vec_bytes(
                *reinterpret_cast<const uintptr_t*>(se + 0x100),
                *reinterpret_cast<const uintptr_t*>(se + 0x108),
                0x40u, 4096u, size_abi, nodes_begin, node_count)
            || !nodes_begin || node_count < 2u) {
            continue;
        }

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
                const double* adj_p = reinterpret_cast<const double*>(nodes_begin + adj_idx * 0x40u);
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
                // Dynamic Layer 1 Jolt bodies already receive native two-way ChainSolver momentum inside Jolt;
                // only stage manual external force for kinematic bodies while always updating visual/HUD telemetry!
                if (v.jolt_dynamic_active == 0u) {
                    v.chain.ext_force_world += f;
                    v.chain.ext_torque_world += dt_vf::cross(r_w, f);
                }
                if (tension > v.chain.last_tension_n) {
                    v.chain.last_tension_n = tension;
                    if (v.blueprint_idx < g_vf.blueprint_count) {
                        const auto& bp = g_vf.blueprints[v.blueprint_idx];
                        if (dt_vf::local_anchor_matches_sling_ring(bp.hooks, bp.arrangement, v.pose, {lp[0], lp[1], lp[2]})) {
                            v.chain.sling_pull_local = basis.mul_transpose(dir);
                        }
                    }
                }
            }
        }
    }
}

// Hardened Dirt Town std::deque<Walker>* + slot_table[first_walker + i] lookup.
// Validates canonical user-space pointers & vector/deque bounds BEFORE every dereference so both
// stock 8-player and 16-player multiplayer-optimizations tables are 100% crash-proof.
void* find_local_avatar(void* world) {
    if (!world || g_build->off_world_walker_pool == 0u) return nullptr;
    const dt_vf::AvatarLookupOffsets off{
        g_build->off_world_walker_pool,
        g_build->off_world_slot_table,
        g_build->off_world_first_walker,
        g_build->off_world_local_slot,
        g_build->walker_stride,
        g_build->vec_size_abi,
    };
    void* walker = dt_vf::safe_find_local_avatar(world, off);
    if (walker) g_current_local_avatar = walker;
    return walker;
}

bool is_avatar_jolt_body_active(void* physics, const void* avatar) {
    if (!physics || !dt_vf::is_aligned_user_ptr(avatar)
        || !g_jolt_get_bi || !g_jolt_body_is_active) {
        return false;
    }
    void* bi_owner = g_jolt_get_bi(physics);
    if (!dt_vf::is_aligned_user_ptr(bi_owner)) return false;
    void* body_iface = static_cast<uint8_t*>(bi_owner) + 0xF8u;
    const auto* body_id = reinterpret_cast<const uint32_t*>(
        static_cast<const uint8_t*>(avatar) + g_build->off_avatar_jolt_body);
    if (*body_id == 0xFFFFFFFFu) return false;
    return g_jolt_body_is_active(body_iface, body_id) != 0u;
}

bool is_local_avatar_on_foot(void* world) {
    if (!dt_vf::is_aligned_user_ptr(world)) return false;
    const auto* w = static_cast<const uint8_t*>(world);
    void* avatar = find_local_avatar(world);
    if (!dt_vf::is_aligned_user_ptr(avatar)) return false;
    // Mirror qh400-helicopter & ridge10-glider: require control_mode == 2,
    // active machine == avatar, riding < 0, AND live Jolt walker body active
    // so driving QH-400 or gliding RIDGE 10 is strictly mutually exclusive with VF!
    const int32_t mode = *reinterpret_cast<const int32_t*>(w + g_build->off_world_control_mode);
    if (mode != 2) return false;
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + g_build->off_world_active_machine);
    if (active_idx < 0) return false;
    const uint8_t* m_raw = nullptr;
    size_t m_count = 0u;
    if (!resolve_raw_vec_bytes(
            *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_machines),
            *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_machines + 8u),
            sizeof(void*), 4096u, g_build->vec_size_abi, m_raw, m_count)
        || !m_raw || m_count == 0u || static_cast<size_t>(active_idx) >= m_count) {
        return false;
    }
    auto* const m_begin = reinterpret_cast<void* const*>(m_raw);
    if (m_begin[active_idx] != avatar) return false;
    const int32_t riding = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_riding);
    if (riding >= 0) return false;
    void* physics = world_physics(world);
    return is_avatar_jolt_body_active(physics, avatar);
}

void sync_avatar_to_world_pos(void* avatar, void* physics, float dt, double wx, double wy, double wz, float yaw_rad) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    const float sy = dt_vf::sinf_fast(yaw_rad);
    const float cy = dt_vf::cosf_fast(yaw_rad);
    // Right-handed homogeneous basis: r0 = up x fwd = (-cy, 0, -sy) so det([r0, r1, fwd]) == +1.
    xf.r0[0] = -cy;  xf.r0[2] = -sy;
    xf.r1[1] = 1.0f;
    xf.fwd[0] = sy;  xf.fwd[2] = -cy;
    xf.r3[3] = 1.0f;
    xf.pos[0] = wx;  xf.pos[1] = wy;  xf.pos[2] = wz;  xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, dt, &xf);
}

/* Full 3D right-handed DtSeatXform sync (matches stock avatar_world_step -> avatar_seat_sync). */
void sync_avatar_to_seat_basis(void* avatar, void* physics, float fixed_dt,
                               const dt_vf::Mat3& basis, const dt_vf::Vec3d& seat_w) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    const dt_vf::Vec3 vl = basis.right();
    const dt_vf::Vec3 vu = basis.up();
    const dt_vf::Vec3 vf = basis.forward();
    xf.r0[0]  = vl.x; xf.r0[1]  = vl.y; xf.r0[2]  = vl.z;
    xf.r1[0]  = vu.x; xf.r1[1]  = vu.y; xf.r1[2]  = vu.z;
    xf.fwd[0] = vf.x; xf.fwd[1] = vf.y; xf.fwd[2] = vf.z;
    xf.r3[3]  = 1.0f;
    xf.pos[0] = seat_w.x; xf.pos[1] = seat_w.y; xf.pos[2] = seat_w.z; xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, fixed_dt, &xf);
}

bool should_hide_head_only_in_cab() {
    if (!g_local_driving_vf_builtin || g_build->avatar_pose_prep_site == 0u) return false;
    const int32_t pslot = g_vf.local_player_slot;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const int32_t seat_idx = v.auth.find_player_seat(pslot);
        if (seat_idx < 0) continue;
        if (static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count) {
            const auto& sd = bp.arrangement.seats[seat_idx];
            return v.cab_camera && (sd.hide_head_only_in_cab != 0u);
        }
        return false;
    }
    return false;
}

bool should_hide_local_avatar_in_seat() {
    if (!g_local_driving_vf_builtin) return false;
    const int32_t pslot = g_vf.local_player_slot;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const int32_t seat_idx = v.auth.find_player_seat(pslot);
        if (seat_idx < 0) continue;
        bool hide_in_cab = true;
        bool head_only = false;
        if (static_cast<uint32_t>(seat_idx) < bp.arrangement.seat_count) {
            hide_in_cab = (bp.arrangement.seats[seat_idx].hide_avatar_in_cab != 0u);
            head_only   = (bp.arrangement.seats[seat_idx].hide_head_only_in_cab != 0u);
        }
        // When seat uses head-only hide (e.g. TX240 1st-person cab) and pose_prep hook is active,
        // keep body/arms/hands visible on moving joysticks while hook_avatar_pose_prep hides only the head!
        if (head_only && g_build->avatar_pose_prep_site != 0u) return false;
        return (v.cab_camera && hide_in_cab) || (g_build->avatar_pose_prep_site == 0u);
    }
    return false;
}

void WIN_ABI hook_avatar_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_draw_prep);
    const bool hide_av = should_hide_local_avatar_in_seat();
    const bool valid_world = dt_vf::is_aligned_user_ptr(world);
    void* av = (g_local_driving_vf_builtin && valid_world) ? find_local_avatar(world) : nullptr;
    int32_t* riding_ptr = (dt_vf::is_aligned_user_ptr(av) && hide_av)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(av) + g_build->off_avatar_riding) : nullptr;
    int32_t* mode_ptr = (g_local_driving_vf_builtin && hide_av && valid_world)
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

uint32_t collect_seated_vf_crew(void* world, VfSeatedCrewEntry* out_list, uint32_t max_count, int32_t* out_local_idx) {
    if (out_local_idx) *out_local_idx = -1;
    if (!out_list || max_count == 0u || !dt_vf::is_aligned_user_ptr(world) || g_build->off_world_walker_pool == 0u) {
        return 0u;
    }
    const auto* wbytes = static_cast<const uint8_t*>(world);
    const uint8_t* m_raw = nullptr;
    size_t m_count = 0u;
    if (!resolve_raw_vec_bytes(
            *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machines),
            *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machines + 8u),
            sizeof(void*), 4096u, g_build->vec_size_abi, m_raw, m_count)
        || !m_raw || m_count == 0u) {
        return 0u;
    }
    auto* const m_begin = reinterpret_cast<void* const*>(m_raw);

    const dt_vf::AvatarLookupOffsets off{
        g_build->off_world_walker_pool,
        g_build->off_world_slot_table,
        g_build->off_world_first_walker,
        g_build->off_world_local_slot,
        g_build->walker_stride,
        g_build->vec_size_abi,
    };
    const int32_t local_slot = g_vf.local_player_slot;
    uint32_t count = 0u;
    for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles && count < max_count; ++vi) {
        const auto& v = g_vf.vehicles[vi];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        const uint32_t seat_lim = (bp.arrangement.seat_count > 0u && bp.arrangement.seat_count <= dt_vf::kMaxSeatsPerVehicle)
            ? bp.arrangement.seat_count : dt_vf::kMaxSeatsPerVehicle;
        for (uint32_t si = 0u; si < seat_lim && count < max_count; ++si) {
            const int32_t pslot = v.auth.seat_occupants[si];
            if (!dt_vf::is_valid_player_slot(pslot)) continue;
            int32_t m_idx = -1;
            void* walker = dt_vf::safe_find_avatar_for_slot(world, off, pslot, &m_idx);
            if (!dt_vf::is_aligned_user_ptr(walker) || m_idx < 0 || static_cast<size_t>(m_idx) >= m_count) continue;
            if (m_begin[m_idx] != walker) continue;
            bool dup = false;
            for (uint32_t k = 0u; k < count; ++k) {
                if (out_list[k].walker == walker) { dup = true; break; }
            }
            if (dup) continue;
            auto& e = out_list[count];
            e = VfSeatedCrewEntry{};
            e.walker = walker;
            e.veh_slot = vi;
            e.seat_idx = static_cast<int32_t>(si);
            e.player_slot = pslot;
            e.machine_idx = static_cast<uint32_t>(m_idx);
            e.is_local = (pslot == local_slot);
            if (e.is_local && out_local_idx) *out_local_idx = static_cast<int32_t>(count);
            ++count;
        }
    }
    return count;
}

void WIN_ABI hook_avatar_tool_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_tool_draw_prep);
    const bool hide_av = should_hide_local_avatar_in_seat();
    const bool valid_world = dt_vf::is_aligned_user_ptr(world);
    int32_t local_idx = -1;
    const uint32_t cnt = valid_world ? collect_seated_vf_crew(world, g_draw_prep_crew, kMaxSeatedVfCrew, &local_idx) : 0u;
    if (cnt == 0u) {
        if (orig) orig(world);
        return;
    }
    for (uint32_t i = 0u; i < cnt; ++i) {
        auto& e = g_draw_prep_crew[i];
        auto* rptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding);
        e.saved_riding = *rptr;
        if (e.saved_riding < 0) *rptr = static_cast<int32_t>(e.machine_idx);
    }
    int32_t* mode_ptr = (local_idx >= 0 && valid_world)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode)
        : nullptr;
    int32_t saved_mode = 2;
    if (mode_ptr) {
        saved_mode = *mode_ptr;
        if (saved_mode == 2) *mode_ptr = 1;
    }
    if (orig) orig(world);
    if (hide_av && local_idx >= 0) {
        dt_hide_avatar_tools(g_draw_prep_crew[local_idx].walker, g_build->off_avatar_riding);
    }
    if (mode_ptr) *mode_ptr = saved_mode;
    for (uint32_t i = cnt; i > 0u; --i) {
        const auto& e = g_draw_prep_crew[i - 1u];
        *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding) = e.saved_riding;
    }
}

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, dt_vf::DtSeatPoseOut* out) {
    if (machine && out) {
        for (uint32_t i = 0u; i < g_active_pose_crew_count && i < kMaxSeatedVfCrew; ++i) {
            const auto& e = g_active_pose_crew[i];
            if (e.walker == machine && e.veh_slot < dt_vf::kMaxActiveVehicles) {
                const auto& v = g_vf.vehicles[e.veh_slot];
                if (v.active && v.blueprint_idx < g_vf.blueprint_count) {
                    dt_vf::build_vehicle_seat_pose(v, g_vf.blueprints[v.blueprint_idx], e.seat_idx, *out);
                    return 1u;
                }
            }
        }
        void** cur_vt = *reinterpret_cast<void***>(machine);
        for (int s = 0; s < 2; ++s) {
            if (cur_vt == &g_vf_pose_shadow_vtable[s][1] && g_orig_machine_get_seat_pose_slot[s]) {
                return g_orig_machine_get_seat_pose_slot[s](machine, out);
            }
        }
    }
    return g_orig_machine_get_seat_pose_slot[0] ? g_orig_machine_get_seat_pose_slot[0](machine, out) : 0u;
}

void poll_local_vehicle_controls(void* world, float dt);
void sync_seated_avatar_frame(void* world, float dt);
void mark_sfx_config_changed();

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    if (!dt_vf::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    int32_t local_idx = -1;
    const uint32_t cnt = collect_seated_vf_crew(world, g_active_pose_crew, kMaxSeatedVfCrew, &local_idx);
    if (cnt == 0u) {
        if (orig) orig(world);
        return;
    }

    auto* wbytes = static_cast<uint8_t*>(world);
    uint8_t* active_beg = nullptr;
    size_t active_cnt = 0u;
    if (g_build->off_world_machine_active != 0u) {
        const uint8_t* a_raw = nullptr;
        size_t a_count = 0u;
        if (resolve_raw_vec_bytes(
                *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machine_active),
                *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machine_active + 8u),
                sizeof(uint8_t), 4096u, g_build->vec_size_abi, a_raw, a_count)
            && a_raw && a_count > 0u) {
            active_beg = const_cast<uint8_t*>(a_raw);
            active_cnt = a_count;
        }
    }

    // Proxy each seated crew member's own Walker* (NEVER touching machines[0]!) so up to 16
    // local + remote VF drivers & passengers pose concurrently with their live vehicle controls.
    const size_t get_seat_pose_slot = static_cast<size_t>(g_build->off_vtable_get_seat_pose) / sizeof(void*);
    const bool valid_pose_slot = (g_build->off_vtable_get_seat_pose != 0u)
        && ((g_build->off_vtable_get_seat_pose % sizeof(void*)) == 0u)
        && (get_seat_pose_slot < kShadowVtableSlots);
    for (uint32_t i = 0u; i < cnt; ++i) {
        auto& e = g_active_pose_crew[i];
        auto* rptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding);
        e.saved_riding = *rptr;
        if (e.saved_riding < 0) *rptr = static_cast<int32_t>(e.machine_idx);
        if (active_beg && e.machine_idx < active_cnt) {
            e.saved_active = active_beg[e.machine_idx];
            active_beg[e.machine_idx] = 1u;
            e.active_patched = true;
        }
        void** orig_vt = *reinterpret_cast<void***>(e.walker);
        if (valid_pose_slot
            && dt_vf::is_aligned_user_ptr(orig_vt)
            && orig_vt != &g_vf_pose_shadow_vtable[0][1]
            && orig_vt != &g_vf_pose_shadow_vtable[1][1]) {
            int slot = -1;
            for (int s = 0; s < 2; ++s) {
                if (g_vf_pose_orig_vtable[s] == orig_vt) { slot = s; break; }
            }
            if (slot < 0) {
                for (int s = 0; s < 2; ++s) {
                    if (g_vf_pose_orig_vtable[s] == nullptr) { slot = s; break; }
                }
                if (slot < 0) slot = 0;
                g_vf_pose_shadow_vtable[slot][0] = orig_vt[-1];
                for (size_t k = 0u; k < kShadowVtableSlots; ++k) g_vf_pose_shadow_vtable[slot][1u + k] = orig_vt[k];
                g_orig_machine_get_seat_pose_slot[slot] = reinterpret_cast<MachineGetSeatPoseFn>(orig_vt[get_seat_pose_slot]);
                g_vf_pose_shadow_vtable[slot][1u + get_seat_pose_slot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
                g_vf_pose_orig_vtable[slot] = orig_vt;
            }
            e.orig_vtable = orig_vt;
            *reinterpret_cast<void***>(e.walker) = &g_vf_pose_shadow_vtable[slot][1];
            e.vt_patched = true;
        }
    }

    int32_t* mode_ptr = (local_idx >= 0)
        ? reinterpret_cast<int32_t*>(wbytes + g_build->off_world_control_mode) : nullptr;
    int32_t* fp_ptr = (local_idx >= 0 && g_build->off_world_fp_machine != 0u)
        ? reinterpret_cast<int32_t*>(wbytes + g_build->off_world_fp_machine) : nullptr;
    const int32_t saved_mode = mode_ptr ? *mode_ptr : 2;
    const int32_t saved_fp = fp_ptr ? *fp_ptr : 0;
    if (mode_ptr && saved_mode == 2) *mode_ptr = 1;
    // Local player ONLY hides head in 1st-person cab; remote players remain full-body!
    if (fp_ptr) {
        const auto& le = g_active_pose_crew[local_idx];
        *fp_ptr = should_hide_head_only_in_cab() ? static_cast<int32_t>(le.machine_idx + 1u) : 0;
    }

    g_active_pose_crew_count = cnt;
    if (orig) orig(world);
    g_active_pose_crew_count = 0u;

    if (fp_ptr) *fp_ptr = saved_fp;
    if (mode_ptr) *mode_ptr = saved_mode;
    for (uint32_t i = cnt; i > 0u; --i) {
        const auto& e = g_active_pose_crew[i - 1u];
        if (e.vt_patched && e.orig_vtable) {
            *reinterpret_cast<void***>(e.walker) = e.orig_vtable;
        }
        if (e.active_patched && active_beg && e.machine_idx < active_cnt) {
            active_beg[e.machine_idx] = e.saved_active;
        }
        *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding) = e.saved_riding;
    }
}

bool live_terrain_mat_query_cb(double x, double z, uint32_t* out_mat_id, float* out_cut_pa, void* ctx) {
    auto* scope = static_cast<LiveTerrainCutScope*>(ctx);
    const auto grid = live_cut_grid(scope);
    if (!grid.ground) return false;
    const uint32_t material = grid.surface_material(x, z);
    if (material >= dt_vf::kGroundMaterialSlots) return false;
    if (out_mat_id) *out_mat_id = material;
    if (out_cut_pa) *out_cut_pa = scope->materials().pressure(material);
    return true;
}

bool live_grain_spawn_cb(void* ctx, const float pos[3], const float vel[3], uint32_t mat_id) {
    auto* scope = static_cast<LiveTerrainCutScope*>(ctx);
    if (!scope || scope->world != g_active_world || !scope->grain_system
        || mat_id >= scope->materials().count)
        return false;
    void* const gs = scope->grain_system;
    if (g_grain_spawn_dedup) {
        if (g_grain_spawn_dedup(gs, pos, vel, mat_id) != 0u) return true;
        // On tight dedup spacing inside a filling bucket, stack cleanly upward by 1..2 grain diameters (0.105 m)
        float stacked[3] = {pos[0], pos[1], pos[2]};
        for (int lift = 1; lift <= 2; ++lift) {
            stacked[1] = pos[1] + static_cast<float>(lift) * 0.105f;
            if (g_grain_spawn_dedup(gs, stacked, vel, mat_id) != 0u) return true;
        }
        return false;
    }
    return g_grain_spawn_raw ? (g_grain_spawn_raw(gs, pos, vel, mat_id) != 0u) : false;
}

void WIN_ABI hook_grain_set_tools(void* gs, DtRawVec<dt_vf::DtGrainTool>* tools_vec, DtRawVec<uint8_t>* flags_vec) {
    auto orig = reinterpret_cast<GrainSetToolsFn>(g_orig_grain_set_tools);
    if (!orig) return;
    void* const world = g_active_world;
    if (!dt_vf::is_aligned_user_ptr(gs) || !tools_vec || !flags_vec
        || !dt_vf::is_aligned_user_ptr(world) || !g_build || !g_build->off_world_grains || g_last_paused
        || reinterpret_cast<uintptr_t>(gs) != reinterpret_cast<uintptr_t>(world) + g_build->off_world_grains) {
        orig(gs, tools_vec, flags_vec);
        return;
    }

    // Check whether any non-external VF vehicle is active before touching the stock vectors
    bool any_vf_ground = false;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (!g_vf.blueprints[v.blueprint_idx].is_external_plugin) {
            any_vf_ground = true;
            break;
        }
    }
    if (!any_vf_ground) {
        g_vf.grain_system_live = true;
        orig(gs, tools_vec, flags_vec);
        return;
    }

    const bool size_abi = g_build->vec_size_abi;

    // 1. Read previous tick's GPU grain reaction forces from World::tool_forces_out
    if (g_build->off_world_tool_forces != 0u) {
        const auto* f_base = static_cast<const uint8_t*>(world) + g_build->off_world_tool_forces;
        const uint8_t* f_raw = nullptr;
        size_t fcount = 0u;
        if (resolve_raw_vec_bytes(
                *reinterpret_cast<const uintptr_t*>(f_base),
                *reinterpret_cast<const uintptr_t*>(f_base + 8u),
                sizeof(dt_vf::DtGrainToolForce), dt_vf::kMaxGrainTools, size_abi, f_raw, fcount)
            && f_raw) {
            g_vf.consume_all_grain_forces(
                reinterpret_cast<const dt_vf::DtGrainToolForce*>(f_raw),
                static_cast<uint32_t>(fcount), read_engine_fixed_dt());
        }
    }

    // 2. Run 7-point soil cutting & real 3D physical grain spawning into the hollow bucket cavity
    if (g_grain_spawn_dedup) {
        LiveTerrainCutScope cuts{world};
        g_vf.step_all_soil_cutting_grains(live_terrain_cb, world, live_grain_spawn_cb, &cuts);
    }

    // 3. Reserve tail slots inside Dirt Town's hard 1024-tool GPU buffer for active VF vehicles.
    // Dense maps (e.g. Flower Hill) fill >= 1024 stock tools with static tail props/boulders after dynamic machines;
    // reserving `vf_need` tail slots (capped at 256) and trimming World::tool_owners to match guarantees:
    //   - All stock machines (earliest indices) keep 1:1 tool_owners force alignment
    //   - Every VF bucket shell, wheel cylinder & body is simulated by the GPU grain solver
    //   - World::harvestGrains never applies VF bucket grain forces to any stock body
    const uint32_t vf_need_raw = g_vf.count_all_grain_tools();
    const uint32_t vf_reserve = (vf_need_raw < 256u) ? vf_need_raw : 256u;
    const uint32_t max_stock = (vf_reserve < dt_vf::kMaxGrainTools) ? (dt_vf::kMaxGrainTools - vf_reserve) : 0u;

    uint32_t stock_n = 0u;
    const uint8_t* t_raw = nullptr;
    size_t raw_n = 0u;
    if (resolve_raw_vec_bytes(
            reinterpret_cast<uintptr_t>(tools_vec->begin),
            reinterpret_cast<uintptr_t>(tools_vec->end),
            sizeof(dt_vf::DtGrainTool), 65536u, size_abi, t_raw, raw_n)
        && t_raw && raw_n > 0u) {
        stock_n = (raw_n < max_stock) ? static_cast<uint32_t>(raw_n) : max_stock;
        if (stock_n > 0u) {
            memcpy(g_grain_tools_scratch, t_raw, static_cast<size_t>(stock_n) * sizeof(dt_vf::DtGrainTool));
        }
        if (raw_n > max_stock && g_build->off_world_tool_owners != 0u) {
            auto* o_parent = static_cast<uint8_t*>(world);
            if (g_build->off_world_tool_owners_ptr != 0u) {
                o_parent = *reinterpret_cast<uint8_t* const*>(o_parent + g_build->off_world_tool_owners_ptr);
            }
            if (o_parent) {
                auto* o_base = o_parent + g_build->off_world_tool_owners;
                const uint32_t o_stride = g_build->tool_owner_stride ? g_build->tool_owner_stride : 0x18u;
                const uint8_t* o_raw = nullptr;
                size_t own_n = 0u;
                if (resolve_raw_vec_bytes(
                        *reinterpret_cast<const uintptr_t*>(o_base),
                        *reinterpret_cast<const uintptr_t*>(o_base + 8u),
                        o_stride, 65536u, size_abi, o_raw, own_n)
                    && o_raw && own_n > max_stock) {
                    const uintptr_t new_second = size_abi
                        ? static_cast<uintptr_t>(max_stock)
                        : (reinterpret_cast<uintptr_t>(o_raw) + static_cast<size_t>(max_stock) * o_stride);
                    *reinterpret_cast<uintptr_t*>(o_base + 8u) = new_second;
                }
            }
        }
    }
    uint32_t stock_fn = 0u;
    const uint8_t* fl_raw = nullptr;
    size_t raw_fn = 0u;
    if (resolve_raw_vec_bytes(
            reinterpret_cast<uintptr_t>(flags_vec->begin),
            reinterpret_cast<uintptr_t>(flags_vec->end),
            sizeof(uint8_t), 65536u, size_abi, fl_raw, raw_fn)
        && fl_raw && raw_fn > 0u) {
        stock_fn = (raw_fn < stock_n) ? static_cast<uint32_t>(raw_fn) : stock_n;
        if (stock_fn > 0u) memcpy(g_grain_flags_scratch, fl_raw, stock_fn);
    }
    for (uint32_t k = stock_fn; k < stock_n; ++k) g_grain_flags_scratch[k] = 0u;

    const uint32_t total_n = g_vf.emit_all_grain_tools(
        g_grain_tools_scratch, g_grain_flags_scratch, stock_n, dt_vf::kMaxGrainTools);

    DtRawVec<dt_vf::DtGrainTool> combined_tools{
        g_grain_tools_scratch,
        size_abi ? reinterpret_cast<dt_vf::DtGrainTool*>(static_cast<uintptr_t>(total_n))
                 : (g_grain_tools_scratch + total_n),
        size_abi ? reinterpret_cast<dt_vf::DtGrainTool*>(static_cast<uintptr_t>(dt_vf::kMaxGrainTools))
                 : (g_grain_tools_scratch + dt_vf::kMaxGrainTools)
    };
    DtRawVec<uint8_t> combined_flags{
        g_grain_flags_scratch,
        size_abi ? reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(total_n))
                 : (g_grain_flags_scratch + total_n),
        size_abi ? reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(dt_vf::kMaxGrainTools))
                 : (g_grain_flags_scratch + dt_vf::kMaxGrainTools)
    };
    orig(gs, &combined_tools, &combined_flags);
}

struct LiveTreeHostCtx {
    void* world = nullptr;
    void* bi = nullptr;
    dt_vf::DtTreeMemoryLayout layout{};
    int32_t root_owner_slot = -1;
};

bool live_tree_body_pose_cb(void* user, uint32_t jolt_body_id, dt_vf::Vec3d* out_pos, dt_vf::Quat* out_rot) {
    const auto* ctx = static_cast<const LiveTreeHostCtx*>(user);
    if (!ctx || !ctx->bi || jolt_body_id == dt_vf::kInvalidTreeBodyId
        || !g_jph_bi_get_position || !g_jph_bi_get_rotation) {
        return false;
    }
    alignas(32) double pos_d[4]{};
    alignas(16) float rot_f[4]{};
    g_jph_bi_get_position(pos_d, ctx->bi, &jolt_body_id);
    g_jph_bi_get_rotation(rot_f, ctx->bi, &jolt_body_id);
    if (!dt_vf::isfinite_d(pos_d[0]) || !dt_vf::isfinite_d(pos_d[1]) || !dt_vf::isfinite_d(pos_d[2])
        || !dt_vf::isfinite_f(rot_f[0]) || !dt_vf::isfinite_f(rot_f[1])
        || !dt_vf::isfinite_f(rot_f[2]) || !dt_vf::isfinite_f(rot_f[3])) {
        return false;
    }
    if (out_pos) *out_pos = {pos_d[0], pos_d[1], pos_d[2]};
    if (out_rot) *out_rot = dt_vf::quat_normalize({rot_f[0], rot_f[1], rot_f[2], rot_f[3]});
    return true;
}

__attribute__((noinline))
void step_live_vehicle_tree_interactions(void* world, float fixed_dt) {
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        v.tree_contact_load = 0.0f;
        v.tree_drag_force_n = 0.0f;
        v.tree_drag_lever_world = {};
        v.has_tree_drag_lever = 0u;
        v.tree_sawing_active = 0u;
        v.tree_touching_chassis = 0u;
    }
    if (!dt_vf::is_aligned_user_ptr(world) || !g_build
        || g_build->off_world_trees == 0u || g_build->off_world_species == 0u) {
        return;
    }

    LiveTreeHostCtx ctx{};
    ctx.world = world;
    ctx.bi = physics_body_interface(world_physics(world));
    ctx.layout.off_world_trees = g_build->off_world_trees;
    ctx.layout.off_world_species = g_build->off_world_species;
    ctx.layout.off_world_mp_is_client = g_build->off_world_terrain_lock;
    ctx.layout.off_world_terrain_lock = g_build->off_world_terrain_lock;
    ctx.layout.vec_size_abi = g_build->vec_size_abi;
    ctx.layout.tree_stride = g_build->tree_stride;
    ctx.layout.off_root_world_pos = g_build->tree_off_root_pos;
    ctx.layout.off_standing = g_build->tree_off_standing;
    ctx.layout.off_is_log = g_build->tree_off_is_log;
    ctx.layout.off_log_t0 = g_build->tree_off_log_t0;
    ctx.layout.off_log_t1 = g_build->tree_off_log_t1;
    ctx.layout.off_crush_progress = g_build->tree_off_crush;
    ctx.layout.off_torn = g_build->tree_off_torn;
    ctx.layout.off_awake_on_roots = g_build->tree_off_awake;
    ctx.layout.off_local_pushed = g_build->tree_off_pushed;
    ctx.layout.off_root_owner_slot = g_build->tree_off_owner;
    ctx.layout.off_jolt_body_id = g_build->tree_off_body_id;

    bool mp_is_client = true;
    bool terrain_locked = true;
    if (!dt_vf::read_live_world_tree_flags(world, ctx.layout, mp_is_client, terrain_locked)) return;
    if (mp_is_client) return;
    if (dt_vf::get_live_tree_count(world, ctx.layout) == 0u) return;

    dt_vf::TreeHostCallbacks cb{};
    cb.user = &ctx;
    cb.get_tree_count = +[](void* u) -> uint32_t {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        return dt_vf::get_live_tree_count(c->world, c->layout);
    };
    cb.read_tree = +[](void* u, uint32_t tree_idx, dt_vf::TreeSnapshot* out) -> bool {
        auto* c = static_cast<LiveTreeHostCtx*>(u);
        return dt_vf::read_live_tree_snapshot(c->world, c->layout, tree_idx, out, &live_tree_body_pose_cb, c);
    };
    cb.wake_tree_on_roots = +[](void* u, uint32_t tree_idx, bool with_root_constraint) -> bool {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (!g_wake_tree_on_roots) return false;
        g_wake_tree_on_roots(c->world, tree_idx, with_root_constraint ? 1u : 0u);
        dt_vf::mark_live_tree_local_pushed(c->world, c->layout, tree_idx, c->root_owner_slot);
        return true;
    };
    cb.cut_tree_roots_through = +[](void* u, uint32_t tree_idx) -> bool {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (!g_cut_tree_roots_through) return false;
        g_cut_tree_roots_through(c->world, tree_idx);
        return true;
    };
    cb.set_tree_torn = +[](void* u, uint32_t tree_idx, float torn) {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        dt_vf::write_live_tree_torn(c->world, c->layout, tree_idx, torn);
    };
    cb.set_tree_crush = +[](void* u, uint32_t tree_idx, float crush) {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        dt_vf::write_live_tree_crush(c->world, c->layout, tree_idx, crush);
    };
    cb.activate_body = +[](void* u, uint32_t jolt_body_id) {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (c->bi && g_jph_bi_activate && jolt_body_id != dt_vf::kInvalidTreeBodyId) {
            g_jph_bi_activate(c->bi, &jolt_body_id);
        }
    };
    cb.apply_impulse_at_point = +[](void* u, uint32_t jolt_body_id, const dt_vf::Vec3& imp, const dt_vf::Vec3& wpt) {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (c->bi && g_jph_bi_add_impulse_pt && jolt_body_id != dt_vf::kInvalidTreeBodyId) {
            alignas(16) float imp_f[4] = {imp.x, imp.y, imp.z, 0.0f};
            alignas(32) double pt_d[4] = {static_cast<double>(wpt.x), static_cast<double>(wpt.y), static_cast<double>(wpt.z), 0.0};
            g_jph_bi_add_impulse_pt(c->bi, &jolt_body_id, imp_f, pt_d);
        }
    };
    cb.split_buck_log = +[](void* u, uint32_t tree_idx, float cut_lo, float cut_hi) -> bool {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (!g_split_buck_log) return false;
        g_split_buck_log(c->world, tree_idx, cut_lo, cut_hi);
        return true;
    };
    cb.remove_whole_log = +[](void* u, uint32_t tree_idx) -> bool {
        const auto* c = static_cast<const LiveTreeHostCtx*>(u);
        if (!g_remove_whole_log) return false;
        g_remove_whole_log(c->world, tree_idx);
        return true;
    };

    const int32_t local_slot = g_vf.local_player_slot;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;
        if (!bp.tree_interaction.can_push_trees && !bp.tree_interaction.cutter.enabled) continue;
        if (v.auth.active_controller() != local_slot) continue;

        const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
        const dt_vf::Aabb aabb = dt_vf::compute_vehicle_world_aabb(bp.collision, v.pose, v.pos, basis);
        dt_vf::TreeInteractionInput in{};
        in.spec = bp.tree_interaction;
        in.veh_pos = v.pos;
        in.veh_vel = v.vel;
        in.veh_fwd = basis.forward();
        in.veh_mass_kg = v.undercarriage.mass_kg + v.bucket_load_m3 * 1650.0f;
        in.throttle_mag = dt_vf::maxf(dt_vf::absf(v.controls.throttle), dt_vf::absf(v.controls.steer) * 0.5f);
        in.veh_aabb_min = aabb.min_pt;
        in.veh_aabb_max = aabb.max_pt;
        in.mp_is_client = mp_is_client;
        in.terrain_locked = terrain_locked;
        in.dt = fixed_dt;
        if (bp.tree_interaction.cutter.enabled) {
            dt_vf::Vec3d t0{}, t1{};
            if (dt_vf::compute_tool_cutter_world_segment(bp.tree_interaction.cutter, v.pose, v.pos, basis, t0, t1)) {
                in.tool_start_world = t0;
                in.tool_end_world = t1;
                const bool is_tr = dt_vf::cstr_eq(bp.id, "dt_trencher_tx240");
                in.tool_active = is_tr
                    ? (v.op.hydraulics_interlocked == 0u
                       && v.trencher.chain_mode == static_cast<uint8_t>(dt_vf::TrencherChainMode::Cut)
                       && v.trencher.chain_speed_mps > 0.15f)
                    : (v.op.hydraulics_interlocked == 0u);
            }
        }

        ctx.root_owner_slot = v.auth.active_controller();
        dt_vf::TreeInteractionResult tres{};
        dt_vf::step_vehicle_tree_interaction(in, cb, tres);
        v.tree_contact_load = tres.active_load;
        v.tree_drag_force_n = tres.drag_force_n;
        v.tree_drag_lever_world = tres.drag_lever_world;
        v.has_tree_drag_lever = (tres.drag_force_n > 1.0f) ? 1u : 0u;
        v.tree_sawing_active = tres.sawing_tree_tool ? 1u : 0u;
        v.tree_touching_chassis = tres.touching_tree_chassis ? 1u : 0u;
    }
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    if (!dt_vf::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }

    // Run all Vehicle Framework fixed-timestep simulation, post-Jolt readback, boarding/exiting,
    // tree interactions, Jolt dynamic impulses, and in-place shape updates inside Dirt Town's World::step!
    // Dirt Town executes Jolt Physics::step at the start of World::step (BEFORE avatar_world_step),
    // so prepare_jolt_bodies_pre_step reads the TRUE post-Jolt [T] state (gravity + contacts resolved),
    // step_live_vehicle_tree_interactions updates tree push/saw drag & load for the SAME tick,
    // step_fixed_tick applies impulses for tick [T+1], and sync_seated_avatar_frame aligns the operator 1:1.
    if (!g_last_paused && world == g_active_world) {
        const float fixed_dt = read_engine_fixed_dt();
        prepare_jolt_bodies_pre_step(world, fixed_dt);
        poll_local_vehicle_controls(world, fixed_dt);
        apply_live_chain_solver_forces(world);
        step_live_vehicle_tree_interactions(world, fixed_dt);
        {
            LiveTerrainCutScope cuts{world};
            g_vf.step_fixed_tick(fixed_dt, live_terrain_cb, live_water_cb, world);
        }
        finish_jolt_bodies_pre_step(world);
        if (g_local_driving_vf_builtin) {
            sync_seated_avatar_frame(world, fixed_dt);
        }
    }

    void* av = g_local_driving_vf_builtin ? find_local_avatar(world) : nullptr;
    if (!dt_vf::is_aligned_user_ptr(av)) av = nullptr;
    g_local_avatar_ptr = av;
    g_local_avatar_jolt_id = (av && g_build->off_avatar_jolt_body != 0u)
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    g_in_local_vf_avatar_step = (av != nullptr && g_local_driving_vf_builtin);
    if (orig) orig(world);
    g_in_local_vf_avatar_step = false;
    g_local_avatar_ptr = nullptr;
    g_local_avatar_jolt_id = 0xFFFFFFFFu;
}

void WIN_ABI hook_walker_step(void* avatar, float dt, uint8_t flag) {
    if (g_local_driving_vf_builtin && avatar && (avatar == g_current_local_avatar || (g_in_local_vf_avatar_step && avatar == g_local_avatar_ptr))) {
        return;
    }
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_step);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local1(void* avatar, float dt, uint8_t flag) {
    if (g_local_driving_vf_builtin && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local1);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local2(void* avatar, float dt, uint8_t flag) {
    if (g_local_driving_vf_builtin && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local2);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_avatar_jolt_active(void* physics, uint32_t body_id, uint8_t active) {
    if (g_in_local_vf_avatar_step && body_id == g_local_avatar_jolt_id && body_id != 0xFFFFFFFFu) {
        active = 0u;
    }
    auto orig = reinterpret_cast<JoltSetActiveFn>(g_orig_avatar_jolt_active);
    if (orig) orig(physics, body_id, active);
}

constexpr bool is_vf_masked_scancode(uint32_t sc) {
    switch (sc) {
        case 4u: case 5u: case 6u: case 7u: case 8u: case 9u: case 10u: case 11u:
        case 12u: case 13u: case 14u: case 15u: case 16u: case 17u: case 18u: case 19u:
        case 20u: case 21u: case 22u: case 23u: case 24u: case 25u: case 26u: case 27u: case 29u:
        case 30u: case 31u: case 32u: case 33u: case 34u: case 35u: case 36u: case 37u: // 1..8 (ranges + on-foot hotbar)
        case 44u: case 47u: case 48u: case 54u: case 55u:
        case 79u: case 80u: case 81u: case 82u: case 90u: case 96u: case 225u:
            return true;
        default:
            return false;
    }
}

bool ui_or_menu_captures_keyboard() {
    if (g_menu_open_flag && *g_menu_open_flag != 0u) return true;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io && io[0xCAu] != 0u) return true; // ImGuiIO::WantCaptureKeyboard
    }
    return false;
}

bool ui_or_menu_captures_mouse() {
    if (g_menu_open_flag && *g_menu_open_flag != 0u) return true;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io && io[0xC8u] != 0u) return true; // ImGuiIO::WantCaptureMouse
    }
    return false;
}

// VF reads the original snapshot directly in its fixed step.
const bool* WIN_ABI hook_sdl_get_kbd_state(int* numkeys) {
    auto orig = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int count = 0;
    const bool* raw = orig ? orig(&count) : nullptr;
    if (numkeys) *numkeys = count;
    if (!raw || count <= 0 || count > 512 || g_last_paused || g_vf_ctrl_ui.capture.active ||
        ui_or_menu_captures_keyboard()) return raw;
    if (!g_local_driving_vf_builtin && !g_board_keys.prompt_visible &&
        !g_board_keys.held[0] && !g_board_keys.held[1]) return raw;
    for (int i = 0; i < count; ++i) {
        const uint32_t sc = static_cast<uint32_t>(i);
        const bool masked = g_local_driving_vf_builtin
            ? sc != 41u && (is_vf_masked_scancode(sc) || g_vf_bindings.masks_scancode(sc))
            : g_board_keys.owns(g_vf_bindings, sc, false);
        g_masked_kbd[i] = masked ? false : raw[i];
    }
    return g_masked_kbd;
}

void WIN_ABI hook_walker_vtable_step(void* self, void* physics, float dt, const void* input) {
    if (!g_orig_walker_vtable_step) return;
    if (g_local_driving_vf_builtin && self && self == g_vf_walker_vtable_avatar
        && g_build && g_build->off_avatar_riding != 0u) {
        // Trigger Dirt Town's own seated early-out inside Walker::step so on-foot capsule physics,
        // gravity, and BodyInterface::AddImpulse never shove our Dynamic vehicle downward while seated!
        auto* riding_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(self) + g_build->off_avatar_riding);
        const int32_t saved_riding = *riding_ptr;
        if (saved_riding < 0) *riding_ptr = 0;
        g_orig_walker_vtable_step(self, physics, dt, input);
        *riding_ptr = saved_riding;
        return;
    }
    g_orig_walker_vtable_step(self, physics, dt, input);
}

void install_seated_walker_step_guard(void* avatar) {
    if (!dt_vf::is_aligned_user_ptr(avatar)) return;
    void** shadow = &g_vf_walker_vtable_buf[1];
    if (g_vf_walker_vtable_avatar == avatar && *reinterpret_cast<void***>(avatar) == shadow) return;
    void** orig_vt = *reinterpret_cast<void***>(avatar);
    if (!dt_vf::is_aligned_user_ptr(orig_vt) || orig_vt == shadow) return;
    // Preserve RTTI header at orig_vt[-1] and copy all Walker virtual slots (95+ on build 27290801).
    g_vf_walker_vtable_buf[0] = orig_vt[-1];
    for (size_t i = 0u; i < kShadowVtableSlots; ++i) g_vf_walker_vtable_buf[1u + i] = orig_vt[i];
    g_vf_orig_walker_vtable = orig_vt;
    g_orig_walker_vtable_step = reinterpret_cast<WalkerVtableStepFn>(orig_vt[3u]);
    g_vf_walker_vtable_buf[1u + 3u] = reinterpret_cast<void*>(&hook_walker_vtable_step);
    *reinterpret_cast<void***>(avatar) = shadow;
    g_vf_walker_vtable_avatar = avatar;
}

void remove_seated_walker_step_guard(void* avatar) {
    if (dt_vf::is_aligned_user_ptr(avatar) && avatar == g_vf_walker_vtable_avatar && g_vf_orig_walker_vtable) {
        if (*reinterpret_cast<void***>(avatar) == &g_vf_walker_vtable_buf[1]) {
            *reinterpret_cast<void***>(avatar) = g_vf_orig_walker_vtable;
        }
    }
    g_vf_walker_vtable_avatar = nullptr;
}

void sync_seated_avatar_frame(void* world, float fixed_dt) {
    if (!dt_vf::is_aligned_user_ptr(world)) {
        g_current_local_avatar = nullptr;
        return;
    }
    void* avatar = find_local_avatar(world);
    if (!dt_vf::is_aligned_user_ptr(avatar)) avatar = nullptr;
    g_current_local_avatar = avatar;
    if (!avatar) return;
    install_seated_walker_step_guard(avatar);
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
            // Use exact tick-T vehicle pose (v.pos, v.rot) inside World::step — matches stock avatar_world_step!
            const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
            const dt_vf::Vec3d seat_w = v.pos + basis.mul(local_seat);
            sync_avatar_to_seat_basis(avatar, physics, fixed_dt, basis, seat_w);
            if (g_build->off_avatar_anim_timer != 0u) {
                *reinterpret_cast<float*>(static_cast<uint8_t*>(avatar) + g_build->off_avatar_anim_timer) += fixed_dt;
            }
        }
        return;
    }
}

dt_vf::GamepadRawState poll_sdl_gamepad() {
    dt_vf::GamepadRawState st{};
    if (!g_sdl_get_gamepad_axis || !g_sdl_get_gamepad_button) return st;
    if (!g_sdl_gamepad && g_sdl_get_gamepads && g_sdl_open_gamepad && (++g_gamepad_scan_ticks % 90u) == 1u) {
        int n = 0;
        uint32_t* ids = g_sdl_get_gamepads(&n);
        if (ids && n > 0) {
            g_sdl_gamepad = g_sdl_open_gamepad(ids[0]);
        }
        if (ids && g_sdl_free_slot && *g_sdl_free_slot) (*g_sdl_free_slot)(ids);
    }
    if (!g_sdl_gamepad) return st;
    auto axis_raw = [&](int ax) -> float {
        return dt_vf::clampf(static_cast<float>(g_sdl_get_gamepad_axis(g_sdl_gamepad, ax)) / 32767.0f, -1.0f, 1.0f);
    };
    st.connected  = true;
    st.lx         = axis_raw(0 /* LEFTX */);
    st.ly         = axis_raw(1 /* LEFTY */);
    st.rx         = axis_raw(2 /* RIGHTX */);
    st.ry         = axis_raw(3 /* RIGHTY */);
    st.lt         = dt_vf::clampf(axis_raw(4 /* LEFT_TRIGGER */), 0.0f, 1.0f);
    st.rt         = dt_vf::clampf(axis_raw(5 /* RIGHT_TRIGGER */), 0.0f, 1.0f);
    st.btn_a      = g_sdl_get_gamepad_button(g_sdl_gamepad, 0  /* SOUTH */);
    st.btn_b      = g_sdl_get_gamepad_button(g_sdl_gamepad, 1  /* EAST */);
    st.btn_x      = g_sdl_get_gamepad_button(g_sdl_gamepad, 2  /* WEST */);
    st.btn_y      = g_sdl_get_gamepad_button(g_sdl_gamepad, 3  /* NORTH */);
    st.btn_back   = g_sdl_get_gamepad_button(g_sdl_gamepad, 4  /* BACK / VIEW */);
    st.ls_click   = g_sdl_get_gamepad_button(g_sdl_gamepad, 7  /* LEFT_STICK */);
    st.rs_click   = g_sdl_get_gamepad_button(g_sdl_gamepad, 8  /* RIGHT_STICK */);
    st.lb         = g_sdl_get_gamepad_button(g_sdl_gamepad, 9  /* LEFT_SHOULDER */);
    st.rb         = g_sdl_get_gamepad_button(g_sdl_gamepad, 10 /* RIGHT_SHOULDER */);
    st.dpad_up    = g_sdl_get_gamepad_button(g_sdl_gamepad, 11 /* DPAD_UP */);
    st.dpad_down  = g_sdl_get_gamepad_button(g_sdl_gamepad, 12 /* DPAD_DOWN */);
    st.dpad_left  = g_sdl_get_gamepad_button(g_sdl_gamepad, 13 /* DPAD_LEFT */);
    st.dpad_right = g_sdl_get_gamepad_button(g_sdl_gamepad, 14 /* DPAD_RIGHT */);
    return st;
}

bool toggle_vehicle_winch(dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp, void* world) {
    const int32_t hidx = bp.hooks.find_winch_hook();
    if (hidx < 0) return false;
    if (v.chain.winch_attached != 0u) {
        v.chain.detach_winch();
        set_toast("Winch detached");
        return true;
    }
    const auto& hdef = bp.hooks.hooks[hidx];
    const float max_len = dt_vf::maxf(4.0f, hdef.winch_max_len_m);
    const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
    const dt_vf::Vec3d fair_w = bp.hooks.hook_world_pos(static_cast<uint32_t>(hidx), v.pose, v.pos, basis);
    const dt_vf::Vec3 nose_dir = dt_vf::normalize_or(basis.forward(), {0.0f, 0.0f, 1.0f});

    // 1) Raycast forward along vehicle nose to anchor on a tree, rock, building, or stock vehicle!
    dt_vf::Vec3d anchor_w{};
    float attach_dist = 0.0f;
    bool found = false;
    dt_vf::WorldObstacleHit ohit{};
    if (live_obstacle_probe_cb(fair_w + dt_vf::Vec3{0.0f, 0.25f, 0.0f}, nose_dir, max_len,
                               v.jolt_solid_body_id, v.jolt_walk_body_id, ohit, nullptr)
        && ohit.hit && ohit.dist_m >= 1.5f) {
        anchor_w = {ohit.hit_pos.x, ohit.hit_pos.y, ohit.hit_pos.z};
        attach_dist = ohit.dist_m;
        found = true;
    }
    // 2) Else anchor to nearest other active VF vehicle within winch reach
    if (!found) {
        float best_d = max_len;
        for (uint32_t oi = 0u; oi < dt_vf::kMaxActiveVehicles; ++oi) {
            const auto& ov = g_vf.vehicles[oi];
            if (!ov.active || ov.instance_uid == v.instance_uid) continue;
            const dt_vf::Vec3d target_p{ov.pos.x, ov.pos.y + 0.65, ov.pos.z};
            const float d = dt_vf::length(target_p - fair_w);
            if (d >= 1.5f && d < best_d) {
                best_d = d;
                anchor_w = target_p;
                attach_dist = d;
                found = true;
            }
        }
    }
    // 3) Fallback: ground-anchor stake ahead on terrain (12 m or max_len * 0.65)
    if (!found) {
        const float stake_d = dt_vf::minf(12.0f, max_len * 0.65f);
        const double ax = fair_w.x + static_cast<double>(nose_dir.x * stake_d);
        const double az = fair_w.z + static_cast<double>(nose_dir.z * stake_d);
        const float gy = live_terrain_cb(ax, az, static_cast<float>(fair_w.y) + 4.0f, world);
        const double ay = dt_vf::isfinite_f(gy) ? static_cast<double>(gy) + 0.25 : fair_w.y;
        anchor_w = {ax, ay, az};
        attach_dist = dt_vf::length(anchor_w - fair_w);
        found = (attach_dist >= 1.0f && attach_dist <= max_len);
    }
    if (found && v.chain.attach_winch(bp.hooks, static_cast<uint32_t>(hidx), v.pose, v.pos, basis, anchor_w, &bp.arrangement)) {
        v.sfx_oneshot_mask |= dt_vf::kSfxEvtQaLock;
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Winch attached (");
        append_u32(g_ui_tmp, sizeof(g_ui_tmp), static_cast<uint32_t>(attach_dist + 0.5f));
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "m) - [ / ] reel");
        set_toast(g_ui_tmp);
        return true;
    }
    set_toast("No winch anchor in range");
    return false;
}

bool vf_pad_is_custom(dt_vf::VfActionId id) {
    if (id >= dt_vf::VfActionCount) return false;
    const auto& cur = g_vf_bindings.actions[id].pad;
    const auto& def = g_vf_default_bindings.actions[id].pad;
    return !(cur[0] == def[0] && cur[1] == def[1]);
}

bool vf_kb_is_custom_for_layout(dt_vf::VfActionId id, dt_vf::SkidControlLayout lay) {
    if (id >= dt_vf::VfActionCount) return false;
    dt_vf::BindSlot def0 = g_vf_default_bindings.actions[id].kb[0];
    dt_vf::BindSlot def1 = g_vf_default_bindings.actions[id].kb[1];
    if (lay == dt_vf::SkidControlLayout::TrackLevers) {
        if (id == dt_vf::BoomRaise) { def0 = dt_vf::key_bind(21); def1 = dt_vf::kNoBind; }
        else if (id == dt_vf::BoomLower) { def0 = dt_vf::key_bind(24); def1 = dt_vf::kNoBind; }
    }
    const auto& cur = g_vf_bindings.actions[id].kb;
    return !(cur[0] == def0 && cur[1] == def1);
}

float vf_eval_pad_custom_analog(dt_vf::VfActionId id, const float axes[6], uint32_t pad_mask) {
    if (id >= dt_vf::VfActionCount) return 0.0f;
    const auto& ab = g_vf_bindings.actions[id];
    float best = 0.0f;
    for (int s = 0; s < 2; ++s) {
        const auto sl = ab.pad[s];
        float v = 0.0f;
        switch (sl.kind) {
            case dt_vf::BindKind::None:
                break;
            case dt_vf::BindKind::PadBtn:
            case dt_vf::BindKind::PadChordBtn:
                if (g_vf_bindings.eval_slot_down(sl, nullptr, 0, 0u, axes, pad_mask)) v = 1.0f;
                break;
            case dt_vf::BindKind::PadAxisNeg:
                if (sl.code < 4u && axes[sl.code] < -0.10f) v = dt_vf::clampf(-axes[sl.code], 0.0f, 1.0f);
                break;
            case dt_vf::BindKind::PadAxisPos:
                if (sl.code < 4u && axes[sl.code] > 0.10f) v = dt_vf::clampf(axes[sl.code], 0.0f, 1.0f);
                break;
            case dt_vf::BindKind::PadTrigger:
                if ((sl.code == 4u || sl.code == 5u) && axes[sl.code] > 0.05f) {
                    v = dt_vf::clampf(axes[sl.code], 0.0f, 1.0f);
                }
                break;
            default:
                break;
        }
        if (v > best) best = v;
    }
    return best;
}

bool vf_eval_kb_down(dt_vf::VfActionId id, const bool* kbd, int kcount, uint32_t mouse_mask) {
    if (id >= dt_vf::VfActionCount) return false;
    const auto& ab = g_vf_bindings.actions[id];
    for (int s = 0; s < 2; ++s) {
        if (g_vf_bindings.eval_slot_down(ab.kb[s], kbd, kcount, mouse_mask, nullptr, 0u)) return true;
    }
    return false;
}

bool vf_eval_kb_pressed(dt_vf::VfActionId id, const bool* kbd, int kcount,
                        uint32_t mouse_mask, uint32_t prev_mouse_mask, uint64_t latched_mask) {
    if (id >= dt_vf::VfActionCount) return false;
    if ((latched_mask & (1ull << static_cast<uint8_t>(id))) != 0ull) return true;
    const auto& ab = g_vf_bindings.actions[id];
    for (int s = 0; s < 2; ++s) {
        if (g_vf_bindings.eval_slot_pressed(ab.kb[s], kbd, g_prev_kbd_state, kcount,
                                            mouse_mask, prev_mouse_mask, nullptr, nullptr, 0u, 0u)) {
            return true;
        }
    }
    return false;
}

bool vf_eval_pad_custom_down(dt_vf::VfActionId id, const float axes[6], uint32_t pad_mask) {
    const auto& ab = g_vf_bindings.actions[id];
    for (int s = 0; s < 2; ++s) {
        if (g_vf_bindings.eval_slot_down(ab.pad[s], nullptr, 0, 0u, axes, pad_mask)) return true;
    }
    return false;
}

bool vf_eval_pad_custom_pressed(dt_vf::VfActionId id, const float axes[6], const float prev_axes[6],
                                uint32_t pad_mask, uint32_t prev_pad_mask) {
    const auto& ab = g_vf_bindings.actions[id];
    for (int s = 0; s < 2; ++s) {
        if (g_vf_bindings.eval_slot_pressed(ab.pad[s], nullptr, nullptr, 0, 0u, 0u,
                                            axes, prev_axes, pad_mask, prev_pad_mask)) {
            return true;
        }
    }
    return false;
}

dt_vf::GradeLookupOffsets make_grade_lookup_offsets() {
    dt_vf::GradeLookupOffsets off{};
    if (!g_build) return off;
    off.off_world_grade_areas    = g_build->off_world_grade_areas;
    off.off_world_grade_surfaces = g_build->off_world_grade_surfaces;
    off.off_world_grade_revision = g_build->off_world_grade_revision;
    off.off_world_grade_cfg      = g_build->off_world_grade_cfg;
    off.off_world_on_grade_tol   = g_build->off_world_on_grade_tol;
    off.vec_size_abi             = g_build->vec_size_abi;
    off.off_world_grade_ptr      = g_build->off_world_grade_ptr;
    return off;
}

__attribute__((noinline))
void update_vehicle_grade_grid_follow(void* world, dt_vf::VehicleInstance& v, const dt_vf::VehicleBlueprint& bp,
                                      bool is_skid, bool is_trencher, float manual_boom_cmd) {
    g_last_grade_sample = dt_vf::GradeSampleResult{};
    v.controls.grade_follow_boom_cmd = 0.0f;
    if ((!is_skid && !is_trencher) || !g_world_sample_grade_area || !dt_vf::is_aligned_user_ptr(world)) return;

    const dt_vf::GradeLookupOffsets goff = make_grade_lookup_offsets();
    const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);

    if (is_skid && bp.collision.cutting_edge.enabled && bp.collision.cutting_edge.parent_part_idx >= 0) {
        const auto& ce = bp.collision.cutting_edge;
        const bool tool_mounted = (ce.required_module_bit == 0u)
            || ((v.pose.module_mask & ce.required_module_bit) != 0u);
        if (!tool_mounted) return;
        const dt_vf::Vec3 lip_veh = v.pose.point_in_vehicle_space(
            static_cast<uint32_t>(ce.parent_part_idx), ce.lip_center_local);
        const dt_vf::Vec3d lip_w = v.pos + basis.mul(lip_veh);
        g_last_grade_sample = dt_vf::query_world_grade_surface(
            world, goff, g_world_sample_grade_area,
            static_cast<float>(lip_w.x), static_cast<float>(lip_w.z),
            static_cast<float>(lip_w.y), g_vf_grade_offset_m);
        if (v.op.grade_follow != 0u && v.op.hydraulics_interlocked == 0u
            && g_last_grade_sample.valid && bp.anim_rig.actuator_count > 0u) {
            const auto& a0 = bp.anim_rig.actuators[0];
            const float grade_boom = dt_vf::compute_s70_grade_follow_boom_cmd(
                g_last_grade_sample, v.anim.actuator_val[0], a0.min_val, a0.max_val, manual_boom_cmd);
            if (dt_vf::absf(grade_boom) > 1e-4f) {
                v.controls.grade_follow_boom_cmd = grade_boom;
            }
        }
    } else if (is_trencher && dt_vf::tx240_cfg::kPartBoomAssembly < bp.arrangement.part_count) {
        const dt_vf::Vec3 tip_boom = dt_vf::tx240_cfg::kBoomTipIdlerLocal
            + dt_vf::Vec3{0.0f, -dt_vf::tx240_cfg::kChainPitchRadius, 0.0f};
        const dt_vf::Vec3 tip_veh = v.pose.point_in_vehicle_space(dt_vf::tx240_cfg::kPartBoomAssembly, tip_boom);
        const dt_vf::Vec3d tip_w = v.pos + basis.mul(tip_veh);
        g_last_grade_sample = dt_vf::query_world_grade_surface(
            world, goff, g_world_sample_grade_area,
            static_cast<float>(tip_w.x), static_cast<float>(tip_w.z),
            static_cast<float>(tip_w.y), g_vf_grade_offset_m);
        if (v.trencher.depth_hold_enabled != 0u && g_last_grade_sample.valid) {
            const float gy = live_terrain_cb(tip_w.x, tip_w.z, static_cast<float>(tip_w.y) + 2.5f, world);
            if (dt_vf::isfinite_f(gy)) {
                v.trencher.depth_hold_target_m = dt_vf::compute_tx240_grade_follow_target_depth(
                    g_last_grade_sample, gy);
            }
        }
    }
}

void format_grade_offset_toast(float off_m, char* out, size_t cap) {
    out[0] = '\0';
    cstr_append(out, cap, "Grade Offset: ");
    if (off_m >= 0.005f) cstr_append(out, cap, "+");
    else if (off_m <= -0.005f) cstr_append(out, cap, "-");
    const uint32_t cm = static_cast<uint32_t>(dt_vf::absf(off_m) * 100.0f + 0.5f);
    append_u32(out, cap, cm / 100u);
    cstr_append(out, cap, ".");
    const uint32_t frac = cm % 100u;
    if (frac < 10u) cstr_append(out, cap, "0");
    append_u32(out, cap, frac);
    cstr_append(out, cap, "m");
}

void poll_local_vehicle_controls(void* world, float dt) {
    if (g_dismount_cooldown_s > 0.0f) g_dismount_cooldown_s = dt_vf::maxf(0.0f, g_dismount_cooldown_s - dt);
    if (g_toast_timer_s > 0.0f) g_toast_timer_s = dt_vf::maxf(0.0f, g_toast_timer_s - dt);
    if (!dt_vf::is_aligned_user_ptr(world)) {
        g_local_driving_vf_builtin = false;
        g_current_local_avatar = nullptr;
        g_last_grade_sample = dt_vf::GradeSampleResult{};
        return;
    }
    const int32_t pslot = g_vf.local_player_slot;
    void* avatar = find_local_avatar(world);
    if (!dt_vf::is_aligned_user_ptr(avatar)) avatar = nullptr;
    g_current_local_avatar = avatar;
    void* physics = world_physics(world);
    const uint32_t av_jolt = (avatar && g_build->off_avatar_jolt_body != 0u)
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(avatar) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    dt_vf::Vec3d av_pos = g_last_cam_pos;
    bool has_av_pos = false;
    if (avatar && g_build->off_avatar_pos != 0u) {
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

    // Track continuous on-foot stability (with live Jolt capsule active) to guarantee strict mutual
    // exclusion and zero same-tick re-boarding when exiting QH-400 or RIDGE 10 next to a VF vehicle!
    const bool on_foot_now = (driven_slot < 0) && is_local_avatar_on_foot(world);
    if (on_foot_now) {
        if (g_on_foot_stable_ticks < 100u) ++g_on_foot_stable_ticks;
    } else {
        g_on_foot_stable_ticks = 0u;
    }

    auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int kcount = 0;
    const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
    auto sc_down = [&](int sc) -> bool {
        return (kbd != nullptr && sc >= 0 && sc < kcount) ? kbd[sc] : false;
    };

    const bool suppressed = ui_or_menu_captures_keyboard() || g_vf_ctrl_ui.capture.active || (kbd == nullptr);
    const uint64_t latched = g_latched_action_mask;
    g_latched_action_mask = 0ull;
    const uint32_t cur_mouse = g_live_mouse_mask;
    const uint32_t prev_mouse = g_prev_mouse_mask;
    g_prev_mouse_mask = cur_mouse;
    if (suppressed) {
        for (int i = 0; i < 512; ++i) g_prev_kbd_state[i] = false;
        g_pad_prev = dt_vf::GamepadRawState{};
        g_mouse_dx_accum = 0.0f;
        g_mouse_dy_accum = 0.0f;
        g_mouse_wheel_accum = 0.0f;
        g_farm_mouse_dx_accum = 0.0f;
        g_farm_mouse_dy_accum = 0.0f;
        g_pad_look_x = 0.0f;
        g_pad_look_y = 0.0f;
        if (driven_slot >= 0) {
            auto& v = g_vf.vehicles[driven_slot];
            if (v.auth.driver_slot == pslot) v.controls = dt_vf::DriveControls{};
        }
        const bool was_driving = g_local_driving_vf_builtin;
        g_local_driving_vf_builtin = (driven_slot >= 0);
        if (was_driving && !g_local_driving_vf_builtin) {
            remove_seated_walker_step_guard(avatar);
            if (avatar && physics && av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, av_jolt, 1u);
            }
        }
        return;
    }

    const dt_vf::GamepadRawState pad = poll_sdl_gamepad();
    const dt_vf::GamepadRawState prev_pad = g_pad_prev;
    g_pad_prev = pad;

    float pad_axes[6]{};
    float prev_pad_axes[6]{};
    dt_vf::pad_raw_to_axes(pad, pad_axes);
    dt_vf::pad_raw_to_axes(prev_pad, prev_pad_axes);
    const uint32_t pad_btn_mask = dt_vf::pad_raw_to_btn_mask(pad);
    const uint32_t prev_pad_btn_mask = dt_vf::pad_raw_to_btn_mask(prev_pad);

    auto act_down = [&](dt_vf::VfActionId id, bool default_pad_down) -> bool {
        if (vf_eval_kb_down(id, kbd, kcount, cur_mouse)) return true;
        return vf_pad_is_custom(id)
            ? vf_eval_pad_custom_down(id, pad_axes, pad_btn_mask)
            : default_pad_down;
    };
    auto act_pressed = [&](dt_vf::VfActionId id, bool default_pad_edge) -> bool {
        if (vf_eval_kb_pressed(id, kbd, kcount, cur_mouse, prev_mouse, latched)) return true;
        return vf_pad_is_custom(id)
            ? vf_eval_pad_custom_pressed(id, pad_axes, prev_pad_axes, pad_btn_mask, prev_pad_btn_mask)
            : default_pad_edge;
    };
    auto save_prev_kbd = [&]() {
        const int copy_n = (kcount > 512) ? 512 : kcount;
        for (int i = 0; i < copy_n; ++i) g_prev_kbd_state[i] = kbd[i];
    };

    // Universal Boarding / Exit: VfBindings BoardExit (default F) OR Gamepad Y (!LB)
    const bool pad_enter_exit = pad.connected && !pad.lb && pad.btn_y && !prev_pad.btn_y;
    const bool board_exit_pressed = act_pressed(dt_vf::BoardExit, pad_enter_exit);

    if (board_exit_pressed && g_dismount_cooldown_s <= 0.0f) {
        if (driven_slot >= 0) {
            const auto& exiting_v = g_vf.vehicles[driven_slot];
            const auto& exiting_bp = g_vf.blueprints[exiting_v.blueprint_idx];
            const int32_t prev_seat = exiting_v.auth.find_player_seat(pslot);
            dt_vf::Vec3 local_exit{1.45f, 0.15f, 0.0f};
            if (prev_seat >= 0 && static_cast<uint32_t>(prev_seat) < exiting_bp.arrangement.seat_count) {
                local_exit = exiting_bp.arrangement.seats[prev_seat].exit_offset;
            }
            const dt_vf::Vec3d exit_w = dt_vf::compute_safe_dismount_position(
                exiting_bp.collision, exiting_v.pose, exiting_v.pos, exiting_v.rot,
                local_exit, live_terrain_cb, world);
            const dt_vf::Vec3 exit_vel = dt_vf::compute_safe_dismount_velocity(exiting_v.vel);
            const float exit_yaw = exiting_v.yaw;
            g_vf.exit_seat(exiting_v.instance_uid, pslot, true);
            remove_seated_walker_step_guard(avatar);
            if (avatar && physics) {
                // Calling avatar_seat_sync twice ensures prev_pos == new_pos on the second call so Dirt Town's
                // seated sync writes zero finite-difference velocity into Walker::vel (+0xEA0) instead of
                // (exit_w - seat_pos) / (1/60) (~180 m/s on elevated cabs).
                sync_avatar_to_world_pos(avatar, physics, 1.0f / 60.0f, exit_w.x, exit_w.y, exit_w.z, -exit_yaw);
                sync_avatar_to_world_pos(avatar, physics, 1.0f / 60.0f, exit_w.x, exit_w.y, exit_w.z, -exit_yaw);
                if (av_jolt != 0xFFFFFFFFu) {
                    // Teleport Walker Jolt body directly to exit_w and zero/clamp its linear & angular velocity
                    // before reactivating so MoveKinematic never leaves residual launch velocity on the capsule.
                    const dt_vf::Quat exit_q = dt_vf::quat_from_axis_angle({0.0f, 1.0f, 0.0f}, exit_yaw);
                    alignas(32) double exit_pos_d[4] = {exit_w.x, exit_w.y, exit_w.z, 0.0};
                    alignas(16) float exit_quat_f[4] = {exit_q.x, exit_q.y, exit_q.z, exit_q.w};
                    alignas(16) float exit_lin_f[4] = {exit_vel.x, exit_vel.y, exit_vel.z, 0.0f};
                    alignas(16) float zero_ang_f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    if (g_phys_set_body_xform) {
                        g_phys_set_body_xform(physics, av_jolt, exit_pos_d, exit_quat_f);
                    }
                    void* bi = physics_body_interface(physics);
                    if (bi && g_jph_bi_set_lin_ang_vel) {
                        g_jph_bi_set_lin_ang_vel(bi, &av_jolt, exit_lin_f, zero_ang_f);
                    }
                    if (g_jolt_set_active) {
                        g_jolt_set_active(physics, av_jolt, 1u);
                    }
                }
            }
            driven_slot = -1;
            g_active_camera_idx = 0u;
            g_cam_rig.reset_for_boarding();
            g_vf_grade_offset_m = 0.0f;
            g_last_grade_sample = dt_vf::GradeSampleResult{};
            g_dismount_cooldown_s = 0.35f;
        } else if (on_foot_now && g_on_foot_stable_ticks >= 3u) {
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
                        g_cam_rig.reset_for_boarding();
                        g_vf_grade_offset_m = 0.0f;
                        g_last_grade_sample = dt_vf::GradeSampleResult{};
                        g_vf.vehicles[i].op.layout = static_cast<dt_vf::SkidControlLayout>(g_skid_layout_pref < 5u ? g_skid_layout_pref : 0u);
                        g_dismount_cooldown_s = 0.35f;
                        if (avatar && physics) {
                            install_seated_walker_step_guard(avatar);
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
                            sync_avatar_to_seat_basis(avatar, physics, dt, basis, seat_w);
                        }
                        break;
                    }
                }
            }
        }
    }

    const bool was_driving = g_local_driving_vf_builtin;
    g_local_driving_vf_builtin = (driven_slot >= 0);
    if (was_driving && !g_local_driving_vf_builtin) {
        remove_seated_walker_step_guard(avatar);
        if (avatar && physics && av_jolt != 0xFFFFFFFFu && g_jolt_set_active) {
            g_jolt_set_active(physics, av_jolt, 1u);
        }
    }
    if (driven_slot < 0) {
        // Allow on-foot operator to open/close S70 & TX240 cab door when standing in boarding trigger zone!
        const bool pad_door_on_foot = pad.connected && pad.lb && pad.btn_x && !prev_pad.btn_x;
        if (act_pressed(dt_vf::CabDoor, pad_door_on_foot) && on_foot_now && g_on_foot_stable_ticks >= 3u) {
            for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
                auto& v = g_vf.vehicles[i];
                if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
                const auto& bp = g_vf.blueprints[v.blueprint_idx];
                if (bp.is_external_plugin || !bp.meta.has_cap(dt_vf::kCapCabDoor) || bp.anim_rig.actuator_count <= 2u) continue;
                const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
                const bool in_zone = (has_av_pos && dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, av_pos))
                    || dt_vf::point_in_trigger_zone(bp.collision, v.pose, v.pos, basis, g_last_cam_pos);
                if (in_zone) {
                    v.op.door_open_target = v.op.door_open_target ? 0u : 1u;
                    v.sfx_oneshot_mask |= v.op.door_open_target ? dt_vf::kSfxEvtDoorOpen : dt_vf::kSfxEvtDoorClose;
                    break;
                }
            }
        }
        g_last_grade_sample = dt_vf::GradeSampleResult{};
        save_prev_kbd();
        return;
    }

    auto& v = g_vf.vehicles[driven_slot];
    const auto& bp = g_vf.blueprints[v.blueprint_idx];
    const bool is_skid = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
    const bool is_trencher = dt_vf::cstr_eq(bp.id, "dt_trencher_tx240");
    const dt_vf::VfPadActions pad_act = dt_vf::map_gamepad_actions(pad, prev_pad, is_skid, is_trencher);

    if (act_pressed(dt_vf::ControlsHud, pad_act.toggle_hud)) {
        g_hud_show_controls = !g_hud_show_controls;
    }
    if (act_pressed(dt_vf::CameraCycle, pad_act.cycle_camera) && bp.arrangement.camera_count > 1u) {
        g_active_camera_idx = (g_active_camera_idx + 1u) % bp.arrangement.camera_count;
        g_cam_rig.reset_cab_look();
    }
    if (act_pressed(dt_vf::CameraRecenter, pad_act.recenter_camera)) {
        g_cam_rig.snap_chase_behind();
        g_cam_rig.reset_cab_look();
    }
    if (act_pressed(dt_vf::CabDoor, pad_act.cab_door) && bp.meta.has_cap(dt_vf::kCapCabDoor) && bp.anim_rig.actuator_count > 2u) {
        v.op.door_open_target = v.op.door_open_target ? 0u : 1u;
        v.sfx_oneshot_mask |= v.op.door_open_target ? dt_vf::kSfxEvtDoorOpen : dt_vf::kSfxEvtDoorClose;
    }
    if (v.auth.driver_slot != pslot) {
        save_prev_kbd();
        return;
    }

    // Baja LB+D-Left winch reset when winch is attached (otherwise falls through to cycle_layout on excavation rigs)
    const bool pad_dl_edge = pad.connected && pad.dpad_left && !prev_pad.dpad_left;
    if (!is_skid && !is_trencher && v.chain.winch_attached != 0u && pad.connected && pad.lb && pad_dl_edge) {
        v.chain.detach_winch();
        set_toast("Winch detached");
    }

    if (act_pressed(dt_vf::TyrePressure, pad_act.tyre_pressure) && bp.meta.has_cap(dt_vf::kCapTyrePressure)
        && v.undercarriage.locomotion_kind != DT_VF_LOCO_TRACKED) {
        g_vf.cycle_tyre_pressure(v.instance_uid);
    }
    if (act_pressed(dt_vf::LightsBeacon, pad_act.lights)) {
        const uint32_t modes = bp.meta.has_cap(dt_vf::kCapBeacon) ? 3u : 2u;
        v.op.light_mode = static_cast<uint8_t>((v.op.light_mode + 1u) % modes);
        v.light_mode = v.op.light_mode;
    }
    if (act_pressed(dt_vf::RoofLightbar, pad_act.roof_lightbar) && bp.meta.has_cap(dt_vf::kCapRoofLightbar)) {
        g_vf.toggle_roof_lightbar(v.instance_uid, pslot, true);
        set_toast(v.op.roof_lightbar_on ? "Roof LED lightbar: ON" : "Roof LED lightbar: OFF");
    }
    if (act_pressed(dt_vf::WinchToggle, pad_act.winch_toggle) && bp.hooks.find_winch_hook() >= 0) {
        toggle_vehicle_winch(v, bp, world);
    }
    if (act_pressed(dt_vf::Horn, pad_act.horn_pressed)) v.sfx_oneshot_mask |= dt_vf::kSfxEvtHorn;
    v.op.horn_active = act_down(dt_vf::Horn, pad_act.horn_held) ? 1u : 0u;
    if (act_pressed(dt_vf::Handbrake, pad_act.handbrake_pressed)) {
        v.sfx_oneshot_mask |= dt_vf::kSfxEvtHandbrake;
    }

    if (bp.meta.has_cap(dt_vf::kCapExcavation)) {
        v.op.layout = static_cast<dt_vf::SkidControlLayout>(g_skid_layout_pref < 5u ? g_skid_layout_pref : 0u);
        const bool kb_cycle_layout = (is_trencher || bp.hooks.find_winch_hook() < 0)
            && vf_eval_kb_pressed(dt_vf::CycleLayout, kbd, kcount, cur_mouse, prev_mouse, latched);
        const bool pad_cycle_layout = vf_pad_is_custom(dt_vf::CycleLayout)
            ? vf_eval_pad_custom_pressed(dt_vf::CycleLayout, pad_axes, prev_pad_axes, pad_btn_mask, prev_pad_btn_mask)
            : pad_act.cycle_layout;
        if (g_sfx_config.ready() && (kb_cycle_layout || pad_cycle_layout)) {
            g_skid_layout_pref = static_cast<uint8_t>((g_skid_layout_pref + 1u) % 5u);
            v.op.layout = static_cast<dt_vf::SkidControlLayout>(g_skid_layout_pref);
            g_vf_bindings.apply_layout_preset(v.op.layout);
            mark_sfx_config_changed();
            set_toast(dt_vf::skid_layout_name(v.op.layout));
        }
    }
    if (bp.meta.has_cap(dt_vf::kCapSpeedRanges) && bp.speed_ranges.count > 0u) {
        const uint8_t r_cnt = (bp.speed_ranges.count <= 3u) ? bp.speed_ranges.count : 3u;
        if (vf_eval_kb_pressed(dt_vf::Range1, kbd, kcount, cur_mouse, prev_mouse, latched) && r_cnt >= 1u) {
            g_vf.set_speed_range(v.instance_uid, 0u);
        }
        if (vf_eval_kb_pressed(dt_vf::Range2, kbd, kcount, cur_mouse, prev_mouse, latched) && r_cnt >= 2u) {
            g_vf.set_speed_range(v.instance_uid, 1u);
        }
        if (vf_eval_kb_pressed(dt_vf::Range3, kbd, kcount, cur_mouse, prev_mouse, latched) && r_cnt >= 3u) {
            g_vf.set_speed_range(v.instance_uid, 2u);
        }
        if (!is_trencher && vf_eval_kb_pressed(dt_vf::RangeCycle, kbd, kcount, cur_mouse, prev_mouse, latched)) {
            g_vf.set_speed_range(v.instance_uid, static_cast<uint8_t>((v.op.speed_range_idx + 1u) % r_cnt));
        }
        if (pad_act.range_up && (v.op.speed_range_idx + 1u) < r_cnt) {
            g_vf.set_speed_range(v.instance_uid, static_cast<uint8_t>(v.op.speed_range_idx + 1u));
        }
        if (pad_act.range_down && v.op.speed_range_idx > 0u) {
            g_vf.set_speed_range(v.instance_uid, static_cast<uint8_t>(v.op.speed_range_idx - 1u));
        }
    }
    if (bp.meta.has_cap(dt_vf::kCapBicsInterlock) && act_pressed(dt_vf::BicsLapBar, pad_act.safety_lock)) {
        v.op.lap_bar_up_target = v.op.lap_bar_up_target ? 0u : 1u;
        v.sfx_oneshot_mask |= dt_vf::kSfxEvtLapBarLatch;
    }
    if (bp.meta.has_cap(dt_vf::kCapWiper) && act_pressed(dt_vf::Wiper, pad_act.wiper)) {
        v.op.wiper_mode = static_cast<uint8_t>((v.op.wiper_mode + 1u) % 3u);
    }
    if (bp.meta.has_cap(dt_vf::kCapBoomFloat) && !bp.meta.has_cap(dt_vf::kCapDepthHold)
        && act_pressed(dt_vf::BoomFloat, pad_act.boom_float)) {
        v.op.boom_float = v.op.boom_float ? 0u : 1u;
        if (v.op.boom_float != 0u) {
            v.op.grade_follow = 0u;
            v.controls.grade_follow_boom_cmd = 0.0f;
        }
        set_toast(v.op.boom_float ? "Boom Float: ON" : "Boom Float: OFF");
    }
    if (bp.meta.has_cap(dt_vf::kCapAutoLevel) && !is_trencher
        && act_pressed(dt_vf::AutoLevel, pad_act.auto_level)) {
        v.op.auto_level = v.op.auto_level ? 0u : 1u;
    }
    if (bp.meta.has_cap(dt_vf::kCapAutoLevel) && !is_trencher
        && act_pressed(dt_vf::GradeFollow, is_skid && pad_act.grade_follow)) {
        v.op.grade_follow = v.op.grade_follow ? 0u : 1u;
        if (v.op.grade_follow != 0u) {
            v.op.boom_float = 0u;
            set_toast(g_last_grade_sample.valid ? "Grade Follow: ON" : "Grade Follow: ARMED (no grade)");
        } else {
            v.controls.grade_follow_boom_cmd = 0.0f;
            set_toast("Grade Follow: OFF");
        }
    }
    if (bp.meta.has_cap(dt_vf::kCapCabLift) && bp.cab_lift.enabled
        && act_pressed(dt_vf::CabLift, pad_act.cab_lift)) {
        v.trencher.cab_elev_target = v.trencher.cab_elev_target ? 0u : 1u;
        set_toast(v.trencher.cab_elev_target ? "Cab Lift: ELEVATED (+0.72 m)" : "Cab Lift: LOWERED");
    }
    if (bp.meta.has_cap(dt_vf::kCapDepthHold) && act_pressed(dt_vf::DepthHold, pad_act.depth_hold)) {
        v.trencher.depth_hold_enabled = v.trencher.depth_hold_enabled ? 0u : 1u;
        if (v.trencher.depth_hold_enabled != 0u) {
            v.trencher.depth_hold_target_m = (v.trencher.live_trench_depth_m > 0.12f)
                ? dt_vf::clampf(v.trencher.live_trench_depth_m, 0.25f, 2.05f)
                : 0.85f;
            set_toast("Boom Depth Hold: ON");
        } else {
            set_toast("Boom Depth Hold: OFF");
        }
    }
    // Blueprint / Laser Grade-Grid elevation offset nudge (, / . or S70 LB+D-Left/Right)
    if (is_skid || is_trencher) {
        const bool g_up = act_pressed(dt_vf::GradeNudgeUp, pad_act.grade_nudge_up);
        const bool g_dn = act_pressed(dt_vf::GradeNudgeDown, pad_act.grade_nudge_down);
        if (g_up != g_dn) {
            const float step_m = dt_vf::safe_read_grade_step_m(world, make_grade_lookup_offsets());
            g_vf_grade_offset_m = dt_vf::nudge_grade_offset_m(g_vf_grade_offset_m, g_up ? +1 : -1, step_m);
            format_grade_offset_toast(g_vf_grade_offset_m, g_ui_tmp, sizeof(g_ui_tmp));
            set_toast(g_ui_tmp, 2.2f);
        }
    }
    if (is_trencher) {
        const bool shift_held = sc_down(225 /* LShift */);
        if (act_pressed(dt_vf::ChainToggle, pad_act.chain_clutch)) {
            v.trencher.cycle_chain_mode(shift_held);
            v.sfx_oneshot_mask |= dt_vf::kSfxEvtChainClutch;
            const char* cm = (v.trencher.chain_mode == static_cast<uint8_t>(dt_vf::TrencherChainMode::Cut))
                ? "Rock Chain: CUT 100%"
                : ((v.trencher.chain_mode == static_cast<uint8_t>(dt_vf::TrencherChainMode::Reverse))
                    ? "Rock Chain: REVERSE UNCLOG" : "Rock Chain: OFF");
            set_toast(cm);
        }
        if (vf_eval_kb_pressed(dt_vf::ConveyorDir, kbd, kcount, cur_mouse, prev_mouse, latched)
            || (vf_pad_is_custom(dt_vf::ConveyorDir)
                && vf_eval_pad_custom_pressed(dt_vf::ConveyorDir, pad_axes, prev_pad_axes, pad_btn_mask, prev_pad_btn_mask))) {
            v.trencher.cycle_conveyor_dir();
            set_toast(v.trencher.conveyor_dir > 0 ? "Spoil Conveyor: LEFT (+X)"
                    : (v.trencher.conveyor_dir < 0 ? "Spoil Conveyor: RIGHT (-X)" : "Spoil Conveyor: PAUSED"));
        }
        if (!vf_pad_is_custom(dt_vf::ConveyorDir) && pad_act.conveyor_left) {
            v.trencher.conveyor_dir = (v.trencher.conveyor_dir > 0) ? 0 : 1;
            set_toast(v.trencher.conveyor_dir > 0 ? "Spoil Conveyor: LEFT (+X)" : "Spoil Conveyor: PAUSED");
        }
        if (!vf_pad_is_custom(dt_vf::ConveyorDir) && pad_act.conveyor_right) {
            v.trencher.conveyor_dir = (v.trencher.conveyor_dir < 0) ? 0 : -1;
            set_toast(v.trencher.conveyor_dir < 0 ? "Spoil Conveyor: RIGHT (-X)" : "Spoil Conveyor: PAUSED");
        }
        if (act_pressed(dt_vf::CrumberFold, pad_act.crumber_fold)) {
            v.trencher.crumber_stowed = v.trencher.crumber_stowed ? 0u : 1u;
            set_toast(v.trencher.crumber_stowed ? "Crumber Shoe: FOLDED UP" : "Crumber Shoe: AUTO-DEPLOY");
        }
    }

    const bool ui_wants_mouse = (g_menu_open_flag && *g_menu_open_flag != 0u)
        || (g_ui_get_io && g_ui_get_io() && g_ui_get_io()[0xC8u] != 0u);

    dt_vf::VehicleKbMouseRaw kb{};
    kb.w = sc_down(26 /* W */);
    kb.s = sc_down(22 /* S */);
    kb.a = sc_down(4  /* A */);
    kb.d = sc_down(7  /* D */);
    kb.up = sc_down(82 /* Up */);
    kb.down = sc_down(81 /* Down */);
    kb.left = sc_down(80 /* Left */);
    kb.right = sc_down(79 /* Right */);
    kb.kp8 = sc_down(96 /* Numpad 8 */);
    kb.kp2 = sc_down(90 /* Numpad 2 */);
    kb.r = sc_down(21 /* R */);
    kb.e = sc_down(8  /* E */);
    kb.t = sc_down(23 /* T */);
    kb.g = sc_down(10 /* G */);
    kb.z = sc_down(29 /* Z */);
    kb.x = sc_down(27 /* X */);
    kb.u = sc_down(24 /* U */);
    kb.space = vf_eval_kb_down(dt_vf::Handbrake, kbd, kcount, cur_mouse);
    kb.lmb = g_mouse_lmb_down;
    kb.rmb = g_mouse_rmb_down;
    kb.ui_wants_mouse = ui_wants_mouse;
    kb.mouse_dx = g_farm_mouse_dx_accum;
    kb.mouse_dy = g_farm_mouse_dy_accum;
    g_farm_mouse_dx_accum = 0.0f;
    g_farm_mouse_dy_accum = 0.0f;

    const bool boom_raise_custom_kb = vf_kb_is_custom_for_layout(dt_vf::BoomRaise, v.op.layout);
    const bool boom_lower_custom_kb = vf_kb_is_custom_for_layout(dt_vf::BoomLower, v.op.layout);
    const bool bkt_dump_custom_kb   = !is_trencher && vf_kb_is_custom_for_layout(dt_vf::BucketDump, v.op.layout);
    const bool bkt_curl_custom_kb   = !is_trencher && vf_kb_is_custom_for_layout(dt_vf::BucketCurl, v.op.layout);

    const bool any_kb_input = kb.w || kb.s || kb.a || kb.d || kb.up || kb.down || kb.left || kb.right
        || kb.r || kb.e || kb.t || kb.g || kb.space || (latched != 0ull)
        || (boom_raise_custom_kb && vf_eval_kb_down(dt_vf::BoomRaise, kbd, kcount, cur_mouse))
        || (boom_lower_custom_kb && vf_eval_kb_down(dt_vf::BoomLower, kbd, kcount, cur_mouse))
        || (bkt_dump_custom_kb && vf_eval_kb_down(dt_vf::BucketDump, kbd, kcount, cur_mouse))
        || (bkt_curl_custom_kb && vf_eval_kb_down(dt_vf::BucketCurl, kbd, kcount, cur_mouse))
        || (dt_vf::absf(kb.mouse_dx) + dt_vf::absf(kb.mouse_dy) > 3.0f);
    if (pad.has_any_activity()) {
        g_last_input_was_gamepad = true;
    } else if (any_kb_input) {
        g_last_input_was_gamepad = false;
    }

    // When a player rebinds or clears Boom/Bucket KB slots, suppress only the overridden hardcoded
    // layout defaults so unbound/rebound keys never leak phantom downward boom commands.
    if (is_skid || is_trencher) {
        const bool is_track_levers = (v.op.layout == dt_vf::SkidControlLayout::TrackLevers);
        if (boom_raise_custom_kb) {
            kb.r = false;
            if (!is_track_levers) kb.up = false;
            if (is_trencher) kb.kp8 = false;
        }
        if (boom_lower_custom_kb) {
            if (is_track_levers) {
                kb.u = false;
            } else {
                kb.down = false;
                kb.e = false;
            }
            if (is_trencher) kb.kp2 = false;
        }
    }
    if (is_skid) {
        if (bkt_dump_custom_kb) { kb.right = false; kb.t = false; }
        if (bkt_curl_custom_kb) { kb.left = false; kb.g = false; }
    }

    const dt_vf::MappedVehicleInputs mapped = dt_vf::map_vehicle_controls(is_skid, v.op.layout, kb, pad, is_trencher);
    g_pad_look_x = mapped.cam_stick_x;
    g_pad_look_y = mapped.cam_stick_y;

    // Powered winch reel in/out: VfBindings WinchReelIn/Out (default [ / ] + R/T on non-excavation) + Gamepad LB+D-Up/Down
    const bool winch_kb_in = bp.meta.has_cap(dt_vf::kCapExcavation)
        ? sc_down(47 /* [ */)
        : vf_eval_kb_down(dt_vf::WinchReelIn, kbd, kcount, cur_mouse);
    const bool winch_kb_out = bp.meta.has_cap(dt_vf::kCapExcavation)
        ? sc_down(48 /* ] */)
        : vf_eval_kb_down(dt_vf::WinchReelOut, kbd, kcount, cur_mouse);
    const float winch_kb_cmd = (winch_kb_out ? 1.0f : 0.0f) - (winch_kb_in ? 1.0f : 0.0f);
    const float winch_pad_cmd = (vf_pad_is_custom(dt_vf::WinchReelIn) || vf_pad_is_custom(dt_vf::WinchReelOut))
        ? ((vf_eval_pad_custom_down(dt_vf::WinchReelOut, pad_axes, pad_btn_mask) ? 1.0f : 0.0f)
           - (vf_eval_pad_custom_down(dt_vf::WinchReelIn, pad_axes, pad_btn_mask) ? 1.0f : 0.0f))
        : mapped.winch_reel;
    v.controls.winch_reel = dt_vf::clampf(winch_kb_cmd + winch_pad_cmd, -1.0f, 1.0f);

    const dt_vf::Vec3 fwd_w = dt_vf::quat_to_mat3(v.rot).forward();
    const float signed_fwd_mps = dt_vf::dot(v.vel, fwd_w);
    // Signed forward-speed reverse gate with hysteresis: never oscillates while reversing at any speed!
    const bool want_rev = (mapped.drive_cmd < -0.08f)
        && (signed_fwd_mps < 0.60f || (v.controls.reverse_gear != 0u && signed_fwd_mps < 1.25f));
    v.controls.reverse_gear = want_rev ? 1u : 0u;
    // Vehicles with explicit SpeedRangeConfig use speed_range_idx directly; do NOT double-scale via low_range!
    v.controls.low_range = (!bp.meta.has_cap(dt_vf::kCapSpeedRanges)
                            && act_down(dt_vf::LowRangeHold, pad_act.low_range_held)) ? 1u : 0u;
    v.controls.throttle = (mapped.drive_cmd > 0.05f) ? mapped.drive_cmd : (want_rev ? dt_vf::absf(mapped.drive_cmd) : 0.0f);
    v.controls.brake = (mapped.drive_cmd < -0.05f && !want_rev) ? dt_vf::absf(mapped.drive_cmd) : 0.0f;
    v.controls.steer = mapped.steer_cmd;
    v.controls.handbrake = (mapped.handbrake > 0.05f || act_down(dt_vf::Handbrake, false)) ? 1.0f : 0.0f;

    // Combine layout preset + custom KB/Mouse/Gamepad rebinds cleanly without leaking unbound defaults
    float eff_boom_cmd = mapped.boom_cmd;
    if (boom_raise_custom_kb || boom_lower_custom_kb) {
        const float custom_boom_kb = (boom_raise_custom_kb && vf_eval_kb_down(dt_vf::BoomRaise, kbd, kcount, cur_mouse) ? 1.0f : 0.0f)
            - (boom_lower_custom_kb && vf_eval_kb_down(dt_vf::BoomLower, kbd, kcount, cur_mouse) ? 1.0f : 0.0f);
        eff_boom_cmd = dt_vf::clampf(eff_boom_cmd + custom_boom_kb, -1.0f, 1.0f);
    }
    if (vf_pad_is_custom(dt_vf::BoomRaise) || vf_pad_is_custom(dt_vf::BoomLower)) {
        const float custom_boom_pad = (vf_pad_is_custom(dt_vf::BoomRaise) ? vf_eval_pad_custom_analog(dt_vf::BoomRaise, pad_axes, pad_btn_mask) : 0.0f)
            - (vf_pad_is_custom(dt_vf::BoomLower) ? vf_eval_pad_custom_analog(dt_vf::BoomLower, pad_axes, pad_btn_mask) : 0.0f);
        if (dt_vf::absf(custom_boom_pad) > 0.01f) {
            eff_boom_cmd = dt_vf::clampf(eff_boom_cmd + custom_boom_pad, -1.0f, 1.0f);
        }
    }
    float eff_bucket_cmd = mapped.bucket_cmd;
    if (!is_trencher) {
        if (bkt_dump_custom_kb || bkt_curl_custom_kb) {
            const float custom_bkt_kb = (bkt_dump_custom_kb && vf_eval_kb_down(dt_vf::BucketDump, kbd, kcount, cur_mouse) ? 1.0f : 0.0f)
                - (bkt_curl_custom_kb && vf_eval_kb_down(dt_vf::BucketCurl, kbd, kcount, cur_mouse) ? 1.0f : 0.0f);
            eff_bucket_cmd = dt_vf::clampf(eff_bucket_cmd + custom_bkt_kb, -1.0f, 1.0f);
        }
        if (vf_pad_is_custom(dt_vf::BucketDump) || vf_pad_is_custom(dt_vf::BucketCurl)) {
            const float custom_bkt_pad = (vf_pad_is_custom(dt_vf::BucketDump) ? vf_eval_pad_custom_analog(dt_vf::BucketDump, pad_axes, pad_btn_mask) : 0.0f)
                - (vf_pad_is_custom(dt_vf::BucketCurl) ? vf_eval_pad_custom_analog(dt_vf::BucketCurl, pad_axes, pad_btn_mask) : 0.0f);
            if (dt_vf::absf(custom_bkt_pad) > 0.01f) {
                eff_bucket_cmd = dt_vf::clampf(eff_bucket_cmd + custom_bkt_pad, -1.0f, 1.0f);
            }
        }
    }
    v.controls.actuator_cmd[0] = eff_boom_cmd;
    v.controls.actuator_cmd[1] = is_trencher ? 0.0f : eff_bucket_cmd;
    if (bp.anim_rig.actuator_count > 2u) {
        const float goal = (v.op.door_open_target != 0u) ? bp.anim_rig.actuators[2].max_val : bp.anim_rig.actuators[2].min_val;
        const float err = goal - v.anim.actuator_val[2];
        v.controls.actuator_cmd[2] = (dt_vf::absf(err) > 0.02f) ? (err > 0.0f ? 1.0f : -1.0f) : 0.0f;
    }
    if (bp.anim_rig.actuator_count > 3u) {
        v.controls.actuator_cmd[3] = is_trencher ? 0.0f : mapped.aux_cmd;
    }
    if (is_trencher && bp.anim_rig.actuator_count > 4u) {
        // Left arrow (-1) shifts conveyor carriage +X (Left); Right arrow (+1) shifts -X (Right)
        v.controls.actuator_cmd[4] = -mapped.bucket_cmd;
    }

    // Wave 4 Blueprint / Laser Grade-Grid Follow (S70 auto-grade boom assist + TX240 depth-hold grade target)
    update_vehicle_grade_grid_follow(world, v, bp, is_skid, is_trencher, eff_boom_cmd);

    if (act_pressed(dt_vf::QuickAttach, is_skid && pad_act.quick_attach) && bp.arrangement.exclusive_mask_count > 0u) {
        if (g_vf.cycle_owned_attachment(v.instance_uid, pslot, true)) {
            const char* equipped_name = ((v.pose.module_mask & 0x04u) != 0u) ? "Digging Bucket" : "Pallet Forks";
            for (uint32_t ai = 0u; ai < g_vf.attachment_count; ++ai) {
                const auto& att = g_vf.attachments[ai];
                if (!att.valid || !dt_vf::cstr_eq(att.carrier_blueprint_id, bp.id)) continue;
                if (att.modular_group < 32u && (v.pose.module_mask & (1u << att.modular_group)) != 0u && att.display_name[0]) {
                    equipped_name = att.display_name;
                    break;
                }
            }
            char msg[96]{};
            const char* pfx = "Equipped: ";
            size_t k = 0u;
            while (pfx[k] && k + 1u < sizeof(msg)) { msg[k] = pfx[k]; ++k; }
            for (size_t j = 0u; equipped_name[j] && k + 1u < sizeof(msg); ++j) msg[k++] = equipped_name[j];
            msg[k] = '\0';
            set_toast(msg);
        } else {
            set_toast("Buy attachments in Trailer -> SHOP -> ATTACHMENTS");
        }
    }
    save_prev_kbd();
}

dt_vf::CameraLookSettings read_game_look_settings() {
    dt_vf::CameraLookSettings cfg{};
    if (!g_get_settings || !g_build) return cfg;
    const auto* settings = static_cast<const uint8_t*>(g_get_settings());
    if (!settings) return cfg;
    // The three look settings keep their spacing relative to volume across the supported builds.
    const float sens = *reinterpret_cast<const float*>(settings + g_build->off_settings_volume + 0x0Cu);
    const uint8_t inv_m = settings[g_build->off_settings_volume + 0x10u];
    const uint8_t inv_s = settings[g_build->off_settings_volume + 0x11u];
    if (dt_vf::isfinite_f(sens) && sens >= 0.05f && sens <= 10.0f) {
        cfg.mouse_sensitivity = sens;
    }
    if (inv_m <= 1u) cfg.invert_mouse_y = (inv_m != 0u);
    if (inv_s <= 1u) cfg.invert_stick_y = (inv_s != 0u);
    return cfg;
}

/* Update camera AFTER g_vf.step_all() for zero 1-frame lag + canonical Dirt Town Chase / Cab / Rear look! */
void update_local_vehicle_camera(DtCamera* camera, float dt) {
    const float dx = g_mouse_dx_accum;
    const float dy = g_mouse_dy_accum;
    const float wheel = g_mouse_wheel_accum;
    const float stick_x = g_pad_look_x;
    const float stick_y = g_pad_look_y;
    g_mouse_dx_accum = 0.0f;
    g_mouse_dy_accum = 0.0f;
    g_mouse_wheel_accum = 0.0f;
    g_pad_look_x = 0.0f;
    g_pad_look_y = 0.0f;

    if (!camera || !g_local_driving_vf_builtin) return;
    const int32_t pslot = g_vf.local_player_slot;
    int32_t driven_slot = -1;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (g_vf.blueprints[v.blueprint_idx].is_external_plugin) continue;
        if (v.auth.find_player_seat(pslot) >= 0) { driven_slot = static_cast<int32_t>(i); break; }
    }
    if (driven_slot < 0) return;

    auto& v = g_vf.vehicles[driven_slot];
    const auto& bp = g_vf.blueprints[v.blueprint_idx];
    if (bp.arrangement.camera_count == 0u) return;
    if (g_active_camera_idx >= bp.arrangement.camera_count) g_active_camera_idx = 0u;

    const auto& cam_def = bp.arrangement.cameras[g_active_camera_idx];
    v.cab_camera = (cam_def.is_cab != 0u);
    const dt_vf::Vec3d vpos = v.display_pos();
    const dt_vf::Mat3 b = dt_vf::quat_to_mat3(v.display_rot());
    const bool is_chase = (!cam_def.is_cab && cam_def.chase_dist_m > 0.05f);
    const bool is_rear  = (!cam_def.is_cab && !is_chase && cam_def.is_rear_cam);
    const bool is_work_cam = (!cam_def.is_cab && !is_chase && dt_vf::absf(cam_def.work_yaw_offset_rad) > 1e-4f);
    const bool ui_wants_mouse = (g_menu_open_flag && *g_menu_open_flag != 0u)
        || (g_ui_get_io && g_ui_get_io() && g_ui_get_io()[0xC8u] != 0u);
    const bool farm_mouse_tool = bp.meta.has_cap(dt_vf::kCapExcavation)
        && (v.op.layout == dt_vf::SkidControlLayout::FarmSimMouse) && g_mouse_lmb_down;

    float dyaw_rad = 0.0f, dpitch_rad = 0.0f;
    if (dt > 0.0f && !ui_wants_mouse && !farm_mouse_tool) {
        const dt_vf::CameraLookSettings look_cfg = read_game_look_settings();
        dt_vf::compute_look_deltas(dx, dy, stick_x, stick_y, dt, look_cfg, dyaw_rad, dpitch_rad);
    }
    const bool look_active = (dt_vf::absf(dx) > 0.01f || dt_vf::absf(dy) > 0.01f
        || dt_vf::absf(stick_x) > 0.01f || dt_vf::absf(stick_y) > 0.01f);

    // Pass velocity feed-forward to chase camera so high-speed driving has zero drag lag / dt shudder!
    dt_vf::CameraPoseOut pose{};
    if (is_chase) {
        if (dt > 0.0f && !ui_wants_mouse && !farm_mouse_tool) {
            // Vanilla Dirt Town parity: chase orbit holds chosen angle indefinitely while stopped
            // or driving (RMB is Bucket Dump on S70; never auto-recenter unless explicitly requested).
            dt_vf::step_chase_orbit_input(g_cam_rig, dyaw_rad, dpitch_rad, wheel,
                                          v.current_speed_mps, false, dt, look_active, false);
        }
        // First pass without ground clamp (on a scratch copy) to query terrain directly beneath camera position
        const float aim_h = dt_vf::clampf(cam_def.chase_height_m * 0.68f, 0.85f, 2.80f);
        dt_vf::VehicleCameraRigState probe_rig = g_cam_rig;
        const dt_vf::CameraPoseOut raw_pose = dt_vf::solve_chase_camera_pose_smooth(
            vpos, b, cam_def.chase_dist_m, aim_h, cam_def.fov_deg, probe_rig, dt, 0.0f, false, v.vel);
        const float cam_gy = live_terrain_cb(raw_pose.pos_x, raw_pose.pos_z,
                                             static_cast<float>(raw_pose.pos_y) + 2.0f, g_active_world);
        pose = dt_vf::solve_chase_camera_pose_smooth(
            vpos, b, cam_def.chase_dist_m, aim_h, cam_def.fov_deg, g_cam_rig, dt,
            cam_gy, dt_vf::isfinite_f(cam_gy), v.vel);
    } else {
        if (dt > 0.0f && (cam_def.is_cab || is_work_cam) && !ui_wants_mouse && !farm_mouse_tool) {
            const float max_yaw = (cam_def.max_look_yaw_rad > 0.1f) ? cam_def.max_look_yaw_rad : dt_vf::kCabMaxYawRad;
            dt_vf::step_cab_look_input(g_cam_rig, dyaw_rad, dpitch_rad, max_yaw);
        }
        const dt_vf::Vec3 local_off = v.pose.point_in_vehicle_space(
            static_cast<uint32_t>(cam_def.parent_part_idx), cam_def.local_pos);
        const float seat_heave = (cam_def.apply_seat_heave && bp.meta.has_cap(dt_vf::kCapAirRideSeat))
            ? (v.display_seat_heave_m() * 0.75f) : 0.0f;
        const float default_pitch = bp.camera_default_pitch(g_active_camera_idx, dt_vf::kAutoMountedPitch);
        const float base_yaw_off = cam_def.work_yaw_offset_rad;
        pose = dt_vf::solve_mounted_camera_pose(
            vpos, b, local_off, cam_def.is_cab != 0u, is_rear, cam_def.fov_deg,
            g_cam_rig, seat_heave, dt, default_pitch, base_yaw_off, is_work_cam);
    }

    camera->pos_x = pose.pos_x;
    camera->pos_y = pose.pos_y;
    camera->pos_z = pose.pos_z;
    camera->yaw   = pose.yaw;
    camera->pitch = pose.pitch;
    camera->roll  = pose.roll;
    if (pose.fov_deg >= 45.0f && pose.fov_deg <= 110.0f) {
        camera->fov_y_deg = pose.fov_deg;
    }
    g_last_cam_pos = {camera->pos_x, camera->pos_y, camera->pos_z};
    g_last_cam_yaw = camera->yaw;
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

void* win32_read_file_from_dir(const char* base_dir, const char* rel_path, size_t* out_size,
                               char* path_buf, size_t path_cap, char16_t* wpath_buf, size_t wpath_cap) {
    if (out_size) *out_size = 0u;
    if (!base_dir || !base_dir[0] || !rel_path || !rel_path[0]) return nullptr;
    path_buf[0] = '\0';
    if (!cstr_append(path_buf, path_cap, base_dir)) return nullptr;
    if (!cstr_append(path_buf, path_cap, "\\")) return nullptr;
    for (size_t i = 0; rel_path[i]; ++i) {
        char ch[2] = {(rel_path[i] == '/') ? '\\' : rel_path[i], '\0'};
        if (!cstr_append(path_buf, path_cap, ch)) return nullptr;
    }
    utf8_to_wide(path_buf, wpath_buf, wpath_cap);
    constexpr uint32_t kGenericRead = 0x80000000u;
    constexpr uint32_t kFileShareRead = 0x00000001u;
    constexpr uint32_t kOpenExisting = 3u;
    constexpr uint32_t kFileAttrNormal = 0x80u;
    constexpr uint32_t kMemCommitReserve = 0x3000u;
    constexpr uint32_t kPageReadWrite = 0x04u;
    constexpr uint32_t kMemRelease = 0x8000u;

    void* h = CreateFileW(wpath_buf, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(~uintptr_t{0})) return nullptr;
    uint32_t hi = 0u;
    const uint32_t sz = GetFileSize(h, &hi);
    if (hi != 0u || sz == 0u || sz > 64u * 1024u * 1024u) {
        CloseHandle(h);
        return nullptr;
    }
    void* mem = VirtualAlloc(nullptr, sz, kMemCommitReserve, kPageReadWrite);
    if (!mem) {
        CloseHandle(h);
        return nullptr;
    }
    uint32_t got = 0u;
    const int32_t ok = ReadFile(h, mem, sz, &got, nullptr);
    CloseHandle(h);
    if (!ok || got != sz) {
        VirtualFree(mem, 0, kMemRelease);
        return nullptr;
    }
    if (out_size) *out_size = sz;
    return mem;
}

void win32_free_asset_file(void* ptr, void*) {
    if (ptr) VirtualFree(ptr, 0, 0x8000u /* MEM_RELEASE */);
}

void snapshot_worker_pack_dirs() {
    const uint32_t n = (g_vf.blueprint_count < dt_vf::kMaxBlueprints) ? g_vf.blueprint_count : dt_vf::kMaxBlueprints;
    for (uint32_t i = 0u; i < n; ++i) {
        const char* d = g_vf.get_blueprint_pack_dir(i);
        dt_vf::cstr_copy(g_worker_pack_dirs[i], sizeof(g_worker_pack_dirs[i]), d ? d : "");
    }
    __atomic_store_n(&g_worker_pack_count, n, __ATOMIC_RELEASE);
    if (g_api && g_api->mod_dir && g_worker_mod_dir[0] == '\0') {
        dt_vf::cstr_copy(g_worker_mod_dir, sizeof(g_worker_mod_dir), g_api->mod_dir);
    }
}

void* worker_load_pack_asset_file(const char* pack_dir, const char* rel_path, size_t* out_size) {
    if (!rel_path || !rel_path[0]) return nullptr;
    if (pack_dir && pack_dir[0] != '\0') {
        if (void* p = win32_read_file_from_dir(pack_dir, rel_path, out_size,
                                               g_worker_path_tmp, sizeof(g_worker_path_tmp),
                                               g_worker_wpath_tmp, sizeof(g_worker_wpath_tmp) / sizeof(g_worker_wpath_tmp[0]))) {
            return p;
        }
    }
    const uint32_t n = __atomic_load_n(&g_worker_pack_count, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0u; i < n && i < dt_vf::kMaxBlueprints; ++i) {
        const char* pdir = g_worker_pack_dirs[i];
        if (pdir[0] != '\0' && (!pack_dir || !dt_vf::cstr_eq(pdir, pack_dir))) {
            if (void* p = win32_read_file_from_dir(pdir, rel_path, out_size,
                                                   g_worker_path_tmp, sizeof(g_worker_path_tmp),
                                                   g_worker_wpath_tmp, sizeof(g_worker_wpath_tmp) / sizeof(g_worker_wpath_tmp[0]))) {
                return p;
            }
        }
    }
    if (g_worker_mod_dir[0] != '\0') {
        return win32_read_file_from_dir(g_worker_mod_dir, rel_path, out_size,
                                        g_worker_path_tmp, sizeof(g_worker_path_tmp),
                                        g_worker_wpath_tmp, sizeof(g_worker_wpath_tmp) / sizeof(g_worker_wpath_tmp[0]));
    }
    return nullptr;
}

void* worker_load_sfx_cb(const char* rel_path, size_t* out_size, void*) {
    if (__atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) return nullptr;
    return worker_load_pack_asset_file(nullptr, rel_path, out_size);
}

void rollback_eng_owned_allocs(uint32_t mark) {
    while (g_eng_owned_alloc_count > mark) {
        --g_eng_owned_alloc_count;
        if (g_eng_owned_allocs[g_eng_owned_alloc_count]) {
            VirtualFree(g_eng_owned_allocs[g_eng_owned_alloc_count], 0, 0x8000u /* MEM_RELEASE */);
            g_eng_owned_allocs[g_eng_owned_alloc_count] = nullptr;
        }
    }
}

void free_vf_eng_owned_allocs() {
    g_vf_engine_pool.stop_all_voices();
    for (uint32_t i = 0u; i < dt_eng_mod::kMaxEngineVoices; ++i) {
        g_vf_engine_pool.voices[i].mixer.clear_clip_references();
    }
    rollback_eng_owned_allocs(0u);
    g_eng_undercarriage_attempted = false;
    g_vf_engine_pool.init_custom_only_pool();
}

bool load_eng_wav_file_worker(const char* path, dt_audio::WavClip& out_clip) {
    out_clip = dt_audio::WavClip{};
    if (!path || !path[0] || g_eng_owned_alloc_count >= kMaxEngOwnedAllocs) return false;
    utf8_to_wide(path, g_worker_wpath_tmp, sizeof(g_worker_wpath_tmp) / sizeof(g_worker_wpath_tmp[0]));
    constexpr uint32_t kGenericRead = 0x80000000u;
    constexpr uint32_t kFileShareRead = 0x00000001u;
    constexpr uint32_t kOpenExisting = 3u;
    constexpr uint32_t kFileAttrNormal = 0x80u;
    constexpr uint32_t kMemCommitReserve = 0x3000u;
    constexpr uint32_t kPageReadWrite = 0x04u;
    constexpr uint32_t kMemRelease = 0x8000u;

    void* h = CreateFileW(g_worker_wpath_tmp, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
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
    g_eng_owned_allocs[g_eng_owned_alloc_count++] = mem;
    return true;
}

bool load_eng_bank_from_dir_worker(const char* dir_path, dt_eng_mod::EngineWavBank& out_bank) {
    out_bank = dt_eng_mod::EngineWavBank{};
    if (!dir_path || !dir_path[0]) return false;

    struct SlotSpec {
        const char* rel;
        dt_audio::WavClip* dst;
    };
    const SlotSpec specs[17] = {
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

    const uint32_t alloc_mark = g_eng_owned_alloc_count;
    uint32_t loaded_n = 0u;
    for (int i = 0; i < 17; ++i) {
        if (g_vf_engine_pool.is_loader_shutting_down()
            || __atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) {
            rollback_eng_owned_allocs(alloc_mark);
            out_bank = dt_eng_mod::EngineWavBank{};
            return false;
        }
        g_worker_path_tmp[0] = '\0';
        cstr_append(g_worker_path_tmp, sizeof(g_worker_path_tmp), dir_path);
        cstr_append(g_worker_path_tmp, sizeof(g_worker_path_tmp), specs[i].rel);
        if (load_eng_wav_file_worker(g_worker_path_tmp, *specs[i].dst)) {
            ++loaded_n;
        }
    }
    if (loaded_n < 6u) {
        rollback_eng_owned_allocs(alloc_mark);
        out_bank = dt_eng_mod::EngineWavBank{};
        return false;
    }
    out_bank.loaded = true;
    return true;
}

void load_vf_undercarriage_worker() {
    if (g_eng_undercarriage_attempted || g_worker_mod_dir[0] == '\0') return;
    g_eng_undercarriage_attempted = true;
    struct UnderSpec {
        const char* rel;
        dt_eng::ContactKind kind;
    };
    const UnderSpec specs[5] = {
        {"\\assets\\audio\\undercarriage\\moto_tires.wav", dt_eng::ContactKind::MotoTires},
        {"\\assets\\audio\\undercarriage\\offroad_tires.wav", dt_eng::ContactKind::OffroadTires},
        {"\\assets\\audio\\undercarriage\\heavy_tires.wav", dt_eng::ContactKind::HeavyTires},
        {"\\assets\\audio\\undercarriage\\rubber_tracks.wav", dt_eng::ContactKind::RubberTracks},
        {"\\assets\\audio\\undercarriage\\steel_tracks.wav", dt_eng::ContactKind::SteelTracks},
    };
    dt_audio::WavClip staged[dt_audio::EngineAudioMixer::kUndercarriageSlots]{};
    uint32_t loaded_u = 0u;
    for (int i = 0; i < 5; ++i) {
        if (g_vf_engine_pool.is_loader_shutting_down()
            || __atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) return;
        g_worker_path_tmp[0] = '\0';
        cstr_append(g_worker_path_tmp, sizeof(g_worker_path_tmp), g_worker_mod_dir);
        cstr_append(g_worker_path_tmp, sizeof(g_worker_path_tmp), specs[i].rel);
        dt_audio::WavClip clip{};
        if (load_eng_wav_file_worker(g_worker_path_tmp, clip)) {
            staged[static_cast<uint32_t>(specs[i].kind)] = clip;
            ++loaded_u;
        }
    }
    if (loaded_u > 0u) {
        g_vf_engine_pool.publish_undercarriage_clips_worker(staged);
    }
    if (g_api && g_api->log) {
        g_eng_worker_log[0] = '\0';
        cstr_append(g_eng_worker_log, sizeof(g_eng_worker_log), "Loaded VF shared undercarriage clips on demand: ");
        append_u32(g_eng_worker_log, sizeof(g_eng_worker_log), loaded_u);
        cstr_append(g_eng_worker_log, sizeof(g_eng_worker_log), "/5");
        g_api->log(DT_LOG_INFO, kLogTag, g_eng_worker_log);
    }
}

void process_single_vf_engine_bank_request(uint32_t owner_idx) {
    if (owner_idx >= dt_eng_mod::kMaxEngineProfiles) return;
    load_vf_undercarriage_worker();
    auto& p = g_vf_engine_pool.profiles[owner_idx];
    if (!p.valid || !p.bank_dir[0]) {
        g_vf_engine_pool.publish_bank_load_result(owner_idx, false);
        return;
    }
    g_eng_worker_dir[0] = '\0';
    cstr_append(g_eng_worker_dir, sizeof(g_eng_worker_dir), p.bank_dir);
    const bool ok = load_eng_bank_from_dir_worker(g_eng_worker_dir, p.bank);
    g_vf_engine_pool.publish_bank_load_result(owner_idx, ok);
    if (g_api && g_api->log) {
        g_eng_worker_log[0] = '\0';
        cstr_append(g_eng_worker_log, sizeof(g_eng_worker_log),
                    ok ? "Loaded embedded VF engine bank on demand: " : "Failed to load embedded VF engine bank: ");
        cstr_append(g_eng_worker_log, sizeof(g_eng_worker_log), p.id);
        g_api->log(ok ? DT_LOG_INFO : DT_LOG_WARN, kLogTag, g_eng_worker_log);
    }
}

bool quick_check_vf_bank_dir_main(const char* dir_path) {
    if (!dir_path || !dir_path[0]) return false;
    g_path_tmp0[0] = '\0';
    if (!cstr_append(g_path_tmp0, sizeof(g_path_tmp0), dir_path)) return false;
    if (!cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "\\engine_idle_ext.wav")) return false;
    utf8_to_wide(g_path_tmp0, g_main_wpath_tmp, sizeof(g_main_wpath_tmp) / sizeof(g_main_wpath_tmp[0]));
    void* h = CreateFileW(g_main_wpath_tmp, 0x80000000u, 0x00000001u, nullptr, 3u, 0x80u, nullptr);
    if (!h || h == reinterpret_cast<void*>(~uintptr_t{0})) return false;
    CloseHandle(h);
    return true;
}

void drain_one_vf_asset_job() {
    // Prioritize .qh4m mesh jobs first so spawned vehicles appear immediately, then engine banks, then spatial SFX WAVs.
    const int32_t midx = g_vf_renderer.pop_next_mesh_request();
    if (midx >= 0 && static_cast<uint32_t>(midx) < dt_vf_gpu::VehicleFrameworkRenderer::kMaxCachedMeshes) {
        const auto& slot = g_vf_renderer.meshes[midx];
        size_t sz = 0u;
        void* raw = worker_load_pack_asset_file(slot.req_pack_dir, slot.req_rel_path, &sz);
        g_vf_renderer.worker_complete_mesh(static_cast<uint32_t>(midx), raw, sz);
        return;
    }
    const int32_t eidx = g_vf_engine_pool.pop_next_bank_request();
    if (eidx >= 0 && static_cast<uint32_t>(eidx) < dt_eng_mod::kMaxEngineProfiles) {
        process_single_vf_engine_bank_request(static_cast<uint32_t>(eidx));
        return;
    }
    uint32_t smask = __atomic_load_n(&g_sfx_worker_req_mask, __ATOMIC_ACQUIRE);
    if (smask & 1u) {
        if ((__atomic_fetch_and(&g_sfx_worker_req_mask, ~1u, __ATOMIC_ACQ_REL) & 1u) != 0u) {
            g_vf_sfx.worker_load_sfx_bank(true, &worker_load_sfx_cb, nullptr);
            return;
        }
    }
    if (smask & 2u) {
        if ((__atomic_fetch_and(&g_sfx_worker_req_mask, ~2u, __ATOMIC_ACQ_REL) & 2u) != 0u) {
            g_vf_sfx.worker_load_sfx_bank(false, &worker_load_sfx_cb, nullptr);
            return;
        }
    }
    if (smask & 4u) {
        if ((__atomic_fetch_and(&g_sfx_worker_req_mask, ~4u, __ATOMIC_ACQ_REL) & 4u) != 0u) {
            g_vf_sfx.worker_load_tx240_sfx_bank(&worker_load_sfx_cb, nullptr);
            return;
        }
    }
}

uint32_t __stdcall vf_asset_worker_proc(void*) {
    for (;;) {
        if (__atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) break;
        const bool has_mesh = __atomic_load_n(&g_vf_renderer.mesh_request_mask, __ATOMIC_ACQUIRE) != 0u;
        const bool has_eng  = __atomic_load_n(&g_vf_engine_pool.bank_request_mask, __ATOMIC_ACQUIRE) != 0u;
        const bool has_sfx  = __atomic_load_n(&g_sfx_worker_req_mask, __ATOMIC_ACQUIRE) != 0u;
        if (has_mesh || has_eng || has_sfx) {
            drain_one_vf_asset_job();
            continue;
        }
        if (__atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) break;
        if (g_asset_worker_event) {
            WaitForSingleObject(g_asset_worker_event, 0xFFFFFFFFu);
        } else {
            break;
        }
    }
    return 0u;
}

bool ensure_vf_asset_worker() {
    if (__atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) return false;
    snapshot_worker_pack_dirs();
    if (g_asset_worker_thread) return true;
    if (!g_asset_worker_event) {
        g_asset_worker_event = CreateEventW(nullptr, 0, 0, nullptr);
        if (!g_asset_worker_event) return false;
    }
    g_asset_worker_thread = CreateThread(nullptr, 0, &vf_asset_worker_proc, nullptr, 0u, nullptr);
    if (!g_asset_worker_thread) {
        CloseHandle(g_asset_worker_event);
        g_asset_worker_event = nullptr;
        return false;
    }
    return true;
}

void wake_vf_asset_worker() {
    if (ensure_vf_asset_worker()) {
        SetEvent(g_asset_worker_event);
    } else {
        // Fallback if thread creation fails: drain synchronously.
        while (__atomic_load_n(&g_vf_renderer.mesh_request_mask, __ATOMIC_ACQUIRE) != 0u
               || __atomic_load_n(&g_vf_engine_pool.bank_request_mask, __ATOMIC_ACQUIRE) != 0u
               || __atomic_load_n(&g_sfx_worker_req_mask, __ATOMIC_ACQUIRE) != 0u) {
            drain_one_vf_asset_job();
        }
    }
}

void request_vf_engine_bank_async_idx(uint32_t pidx) {
    if (g_vf_engine_pool.is_loader_shutting_down()
        || __atomic_load_n(&g_asset_worker_stop, __ATOMIC_ACQUIRE) != 0u) return;
    uint32_t owner_idx = 0u;
    if (!g_vf_engine_pool.request_profile_bank_load(pidx, &owner_idx)) return;
    wake_vf_asset_worker();
}

void request_vf_engine_bank_async_by_id(const char* profile_id) {
    const int32_t pidx = g_vf_engine_pool.find_profile_index(profile_id);
    if (pidx >= 0) request_vf_engine_bank_async_idx(static_cast<uint32_t>(pidx));
}

void on_vf_mesh_queued_cb(void*) { wake_vf_asset_worker(); }

void on_vf_sfx_queued_cb(bool is_skid, void*) {
    __atomic_fetch_or(&g_sfx_worker_req_mask, is_skid ? 1u : 2u, __ATOMIC_RELEASE);
    wake_vf_asset_worker();
}

void on_vf_tx240_sfx_queued_cb(void*) {
    __atomic_fetch_or(&g_sfx_worker_req_mask, 4u, __ATOMIC_RELEASE);
    wake_vf_asset_worker();
}

void shutdown_vf_asset_worker() {
    g_vf_engine_pool.request_loader_shutdown();
    __atomic_store_n(&g_asset_worker_stop, 1u, __ATOMIC_RELEASE);
    if (g_asset_worker_event) SetEvent(g_asset_worker_event);
    if (g_asset_worker_thread) {
        WaitForSingleObject(g_asset_worker_thread, 0xFFFFFFFFu);
        CloseHandle(g_asset_worker_thread);
        g_asset_worker_thread = nullptr;
    }
    if (g_asset_worker_event) {
        CloseHandle(g_asset_worker_event);
        g_asset_worker_event = nullptr;
    }
}

void preload_blueprint_assets_idx(uint32_t bp_idx) {
    if (bp_idx >= g_vf.blueprint_count || !g_vf.blueprints[bp_idx].valid) return;
    const auto& bp = g_vf.blueprints[bp_idx];
    // Deferred out of post_init: register pack-owned engine bank metadata only on first vehicle demand!
    if (!bp.is_external_plugin) {
        try_register_blueprint_engine_bank(bp_idx);
    }
    if (dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact")) {
        g_vf_sfx.request_sfx_async(true);
    } else if (dt_vf::cstr_eq(bp.id, "dt_buggy_maverick")) {
        g_vf_sfx.request_sfx_async(false);
    } else if (dt_vf::cstr_eq(bp.id, "dt_trencher_tx240")) {
        g_vf_sfx.request_tx240_sfx_async();
    }
    if (!bp.is_external_plugin && bp.arrangement.mesh_asset.format == dt_vf::MeshPackFormat::Qh4mV2
        && bp.arrangement.mesh_asset.asset_path[0] != '\0') {
        g_vf_renderer.request_mesh_async(g_vf.get_blueprint_pack_dir(bp_idx), bp.arrangement.mesh_asset.asset_path);
    }
    if (bp_idx < 32u) g_preloaded_bp_mask |= (1u << bp_idx);
}

void preload_blueprint_assets_by_id(const char* bp_id) {
    const int32_t idx = g_vf.find_blueprint_index(bp_id);
    if (idx >= 0) preload_blueprint_assets_idx(static_cast<uint32_t>(idx));
}

void preload_active_vehicles_assets() {
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (v.blueprint_idx >= 32u || (g_preloaded_bp_mask & (1u << v.blueprint_idx)) == 0u) {
            preload_blueprint_assets_idx(v.blueprint_idx);
        }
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

bool build_sfx_config_path(char* path, size_t capacity) {
    constexpr char kFilename[] = "\\settings.vehicle_framework.toml";
    if (!g_settings_dir || capacity < sizeof(kFilename)) return false;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0u || sp->length > capacity - sizeof(kFilename)) return false;
    for (size_t i = 0; i < sp->length; ++i) {
        if (sp->data[i] == '\0') return false;
        path[i] = sp->data[i];
    }
    path[sp->length] = '\0';
    return cstr_append(path, capacity, kFilename);
}

bool read_sfx_config() {
    if (!g_sdl_load_file_slot || !*g_sdl_load_file_slot || !g_sdl_free_slot || !*g_sdl_free_slot) return false;
    char path[512];
    if (!build_sfx_config_path(path, sizeof(path))) return false;
    size_t sz = 0u;
    auto* raw = static_cast<const char*>((*g_sdl_load_file_slot)(path, &sz));
    if (!raw) return dt_control_settings::file_missing(path);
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
        } else if (parse_u32_key("engine_volume_pct", val)) {
            g_eng_volume_pct = (val > 150u) ? 150u : val;
        } else if (parse_u32_key("engine_muted", val)) {
            g_eng_muted = (val != 0u);
        }
    }
    dt_vf::parse_bindings_toml(g_vf_bindings, raw, sz);
    g_skid_layout_pref = static_cast<uint8_t>(g_vf_bindings.layout);
    (*g_sdl_free_slot)(const_cast<char*>(raw));
    return true;
}

bool write_sfx_config() {
    if (!g_sdl_save_file_slot || !*g_sdl_save_file_slot || !g_sdl_rename_path_slot || !*g_sdl_rename_path_slot) return false;
    char path[512];
    char temp_path[sizeof(path) + 4u]{};
    if (!build_sfx_config_path(path, sizeof(path))
        || !cstr_append(temp_path, sizeof(temp_path), path)
        || !cstr_append(temp_path, sizeof(temp_path), ".tmp")) return false;
    g_vf_bindings.layout = static_cast<dt_vf::SkidControlLayout>(g_skid_layout_pref < 5u ? g_skid_layout_pref : 0u);
    g_sfx_toml_tmp[0] = '\0';
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "# Dirt Town Vehicle Framework audio & control settings\nsfx_volume_pct = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_sfx_volume_pct > 150u ? 150u : g_sfx_volume_pct);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\nsfx_muted = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_sfx_muted ? 1u : 0u);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\nengine_volume_pct = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_eng_volume_pct > 150u ? 150u : g_eng_volume_pct);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\nengine_muted = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_eng_muted ? 1u : 0u);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\nskid_control_layout = ");
    append_u32(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), g_skid_layout_pref < 5u ? g_skid_layout_pref : 0u);
    cstr_append(g_sfx_toml_tmp, sizeof(g_sfx_toml_tmp), "\n");
    size_t hdr_len = 0u;
    while (g_sfx_toml_tmp[hdr_len]) ++hdr_len;
    const size_t bind_len = (hdr_len + 1u < sizeof(g_sfx_toml_tmp))
        ? dt_vf::serialize_bindings_toml(g_vf_bindings, g_sfx_toml_tmp + hdr_len,
                                         sizeof(g_sfx_toml_tmp) - hdr_len, /*include_layout_line=*/false)
        : 0u;
    const size_t len = hdr_len + bind_len;
    return (*g_sdl_save_file_slot)(temp_path, g_sfx_toml_tmp, len)
        && (*g_sdl_rename_path_slot)(temp_path, path);
}

void reset_sfx_control_bindings() {
    g_vf_bindings.reset_all(dt_vf::SkidControlLayout::ClassicKb);
    g_skid_layout_pref = 0u;
}

void service_sfx_config() {
    if (g_sfx_config.needs_service()) {
        g_sfx_config.service(dt_control_settings::clock_ms(), read_sfx_config,
                             reset_sfx_control_bindings, write_sfx_config);
    }
}

void mark_sfx_config_changed() {
    g_sfx_config.changed();
    service_sfx_config();
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig) return false;
    while (orig(ev)) {
        if (!ev) return true;
        const auto* raw = static_cast<const uint8_t*>(ev);
        const uint32_t type = *reinterpret_cast<const uint32_t*>(raw);
        switch (type) {
        case 0x20Fu: // SDL_EVENT_WINDOW_FOCUS_LOST
            g_board_keys = {};
            g_latched_action_mask = 0u;
            return true;
        case 0x209u: // SDL_EVENT_WINDOW_MINIMIZED
            g_window_minimized = true;
            return true;
        case 0x20Au: // SDL_EVENT_WINDOW_MAXIMIZED
        case 0x20Bu: // SDL_EVENT_WINDOW_RESTORED
        case 0x202u: // SDL_EVENT_WINDOW_SHOWN
        case 0x20Eu: // SDL_EVENT_WINDOW_FOCUS_GAINED
            g_window_minimized = false;
            return true;
        default:
            break;
        }
        // Handle gamepad hotplug/disconnect cleanly without leaking the SDL_Gamepad handle.
        if (type == 1620u /* SDL_EVENT_GAMEPAD_REMOVED */) {
            close_sdl_gamepad();
            g_pad_prev = dt_vf::GamepadRawState{};
            return true;
        }
        if (type == 1619u /* SDL_EVENT_GAMEPAD_ADDED */) {
            g_gamepad_scan_ticks = 0u;
            return true;
        }
        // Track live mouse buttons 1..8 regardless of driving state (supports rebound mouse actions).
        if (type == 0x401u || type == 0x402u) {
            const uint8_t btn = raw[0x18u];
            const bool down = (type == 0x401u);
            if (btn >= 1u && btn <= 8u) {
                const uint32_t bit = 1u << (btn - 1u);
                if (down) g_live_mouse_mask |= bit;
                else g_live_mouse_mask &= ~bit;
            }
            if (btn == 1u) g_mouse_lmb_down = down;
            else if (btn == 3u) g_mouse_rmb_down = down;
        }
        // Live KB / Mouse rebind capture inside native Settings -> Controls -> EDIT
        if (g_sfx_config.ready() && g_vf_ctrl_ui.capture.active) {
            if (type == 0x300u /* SDL_EVENT_KEY_DOWN */) {
                const uint32_t sc = *reinterpret_cast<const uint32_t*>(raw + 0x18u);
                const auto cres = dt_vf::vf_process_key_capture(g_vf_ctrl_ui, g_vf_bindings, sc, raw[0x25u] != 0u);
                if (cres == dt_vf::VfCaptureResult::Bound) mark_sfx_config_changed();
                continue;
            }
            if (type == 0x401u /* SDL_EVENT_MOUSE_BUTTON_DOWN */) {
                const uint8_t btn = raw[0x18u];
                const auto cres = dt_vf::vf_process_mouse_capture(g_vf_ctrl_ui, g_vf_bindings, btn);
                if (cres == dt_vf::VfCaptureResult::Bound) {
                    mark_sfx_config_changed();
                    continue;
                }
            }
        }
        if (type == 0x301u /* SDL_EVENT_KEY_UP */) {
            g_board_keys.release(*reinterpret_cast<const uint32_t*>(raw + 0x18u));
        }
        if (type == 0x300u /* SDL_EVENT_KEY_DOWN */ && !g_last_paused && !ui_or_menu_captures_keyboard()) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(raw + 0x18u);
            if (raw[0x25u] == 0u) {
                const uint64_t m = g_vf_bindings.match_key_action_mask(sc);
                if (g_local_driving_vf_builtin) {
                    g_latched_action_mask |= m;
                } else if (g_on_foot_stable_ticks >= 3u) {
                    constexpr uint64_t kOnFootMask = (1ull << dt_vf::BoardExit) | (1ull << dt_vf::CabDoor);
                    g_latched_action_mask |= (m & kOnFootMask);
                }
            }
            if (g_board_keys.press(g_vf_bindings, sc, g_local_driving_vf_builtin)) continue;
        }
        if (type == 0x401u /* SDL_EVENT_MOUSE_BUTTON_DOWN */ && !ui_or_menu_captures_mouse()) {
            const uint8_t btn = raw[0x18u];
            if (btn >= 2u && btn <= 8u) {
                const uint64_t m = g_vf_bindings.match_mouse_action_mask(btn);
                if (g_local_driving_vf_builtin) {
                    g_latched_action_mask |= m;
                } else if (g_on_foot_stable_ticks >= 3u) {
                    constexpr uint64_t kOnFootMask = (1ull << dt_vf::BoardExit) | (1ull << dt_vf::CabDoor);
                    g_latched_action_mask |= (m & kOnFootMask);
                }
            }
        }
        if (!g_local_driving_vf_builtin) return true;

        // SDL3 event layouts (verified against SDL3 3.4.16):
        //   SDL_KeyboardEvent    (0x300/0x301): +0x18 uint32 scancode
        //   SDL_MouseMotionEvent (0x400):       +0x24 float xrel, +0x28 float yrel
        //   SDL_MouseButtonEvent (0x401/0x402): +0x18 uint8 button (1=LMB, 3=RMB)
        //   SDL_MouseWheelEvent  (0x403):       +0x1C float y
        if (type == 0x300u /* SDL_EVENT_KEY_DOWN */) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(raw + 0x18u);
            // Swallow driving & bound KEY_DOWN events while seated (never swallow KEY_UP or Escape!)
            if (sc != 41u /*Escape*/ && !ui_or_menu_captures_keyboard()
                && (is_vf_masked_scancode(sc) || g_vf_bindings.masks_scancode(sc))) {
                continue;
            }
            return true;
        }
        if (type == 0x400u) {
            if (!g_last_paused && !ui_or_menu_captures_mouse()) {
                const float xrel = *reinterpret_cast<const float*>(raw + 0x24u);
                const float yrel = *reinterpret_cast<const float*>(raw + 0x28u);
                if (dt_vf::isfinite_f(xrel) && dt_vf::absf(xrel) < 500.0f) {
                    g_mouse_dx_accum += xrel;
                    g_farm_mouse_dx_accum += xrel;
                }
                if (dt_vf::isfinite_f(yrel) && dt_vf::absf(yrel) < 500.0f) {
                    g_mouse_dy_accum += yrel;
                    g_farm_mouse_dy_accum += yrel;
                }
            }
            return true;
        }
        if (type == 0x401u || type == 0x402u) {
            const uint8_t btn = raw[0x18u];
            const bool down = (type == 0x401u);
            // Swallow LMB/RMB button-down while driving (never swallow button-up or UI clicks!)
            if (down && (btn == 1u || btn == 3u) && !ui_or_menu_captures_mouse()) {
                continue;
            }
            return true;
        }
        if (type == 0x403u) {
            const float wy = *reinterpret_cast<const float*>(raw + 0x1Cu);
            if (dt_vf::isfinite_f(wy) && dt_vf::absf(wy) < 50.0f) g_mouse_wheel_accum += wy;
            if (!ui_or_menu_captures_mouse()) {
                continue;
            }
            return true;
        }
        return true;
    }
    return false;
}

void ensure_vf_sfx_stream() {
    if (g_sfx_audio_stream || !g_sdl_open_audio || !g_sdl_resume_audio) return;
    if (g_audio_open_retry_cd > 0u) {
        --g_audio_open_retry_cd;
        return;
    }
    // Single unified stereo (2-channel) 48 kHz S16 stream for BOTH embedded engine synthesis AND spatial SFX!
    const SdlAudioSpec spec{0x8010u /* SDL_AUDIO_S16 */, 2, 48000};
    g_sfx_audio_stream = g_sdl_open_audio(0xFFFFFFFFu /* DEFAULT_PLAYBACK */, &spec, nullptr, nullptr);
    if (g_sfx_audio_stream) {
        g_sdl_resume_audio(g_sfx_audio_stream);
    } else {
        g_audio_open_retry_cd = 120u; // Retry cleanly after ~2s if audio device was momentarily unavailable
    }
}

/* Evaluate real world-space 3D emitter position using runtime cue emitter overrides + cached part_idx! */
dt_vf::Vec3d compute_cue_world_pos_cached(const dt_vf::VehicleInstance& v, const dt_vf_audio::RuntimeSfxCue& cue,
                                          int16_t cached_pidx, const dt_vf::Mat3& basis) {
    dt_vf::Vec3 local_pt{cue.emitter_offset_m[0], cue.emitter_offset_m[1], cue.emitter_offset_m[2]};
    if (cached_pidx >= 0) {
        local_pt = v.pose.point_in_vehicle_space(static_cast<uint32_t>(cached_pidx), local_pt);
    }
    return v.pos + basis.mul(local_pt);
}

void pump_vf_sfx(bool muted) {
    service_sfx_config();
    const bool hard_muted = muted || g_window_minimized;
    const float game_vol = read_game_master_volume();
    const uint32_t sfx_pct = (g_sfx_volume_pct > 150u) ? 150u : g_sfx_volume_pct;
    const uint32_t eng_pct = (g_eng_volume_pct > 150u) ? 150u : g_eng_volume_pct;
    const float sfx_user_vol = static_cast<float>(sfx_pct) * 0.01f;
    const float eng_user_vol = static_cast<float>(eng_pct) * 0.01f;

    g_vf_sfx.set_master_volume(game_vol * sfx_user_vol, hard_muted || g_sfx_muted);
    g_vf_engine_pool.game_master_volume = game_vol;
    g_vf_engine_pool.settings.master_gain = eng_user_vol;
    g_vf_engine_pool.settings.muted = g_eng_muted;
    g_vf_engine_pool.runtime_muted = hard_muted;

    if (hard_muted || (g_sfx_muted && g_eng_muted) || game_vol <= 0.0001f) {
        if (g_sfx_audio_stream && g_sdl_clear_audio &&
            (!g_sdl_get_audio_queued || g_sdl_get_audio_queued(g_sfx_audio_stream) > 0)) {
            g_sdl_clear_audio(g_sfx_audio_stream);
            if (g_sdl_put_audio && (g_audio_last_l != 0 || g_audio_last_r != 0)) {
                const float sl = static_cast<float>(g_audio_last_l);
                const float sr = static_cast<float>(g_audio_last_r);
                constexpr uint32_t kFadeFrames = 128u;
                for (uint32_t f = 0u; f < kFadeFrames; ++f) {
                    const float t = static_cast<float>(f + 1u) * (1.0f / static_cast<float>(kFadeFrames));
                    const float w = 0.5f * (1.0f + dt_vf::cosf_fast(t * dt_vf::kPi));
                    g_sfx_mix_buf[f * 2u + 0u] = static_cast<int16_t>(sl * w);
                    g_sfx_mix_buf[f * 2u + 1u] = static_cast<int16_t>(sr * w);
                }
                g_sdl_put_audio(g_sfx_audio_stream, g_sfx_mix_buf, static_cast<int32_t>(kFadeFrames * 4u));
            }
        }
        g_vf_sfx.stop_all();
        g_vf_engine_pool.stop_all_voices();
        g_audio_last_l = 0;
        g_audio_last_r = 0;
        return;
    }

    g_vf_engine_pool.set_listener_pose(
        static_cast<float>(g_last_cam_pos.x),
        static_cast<float>(g_last_cam_pos.y),
        static_cast<float>(g_last_cam_pos.z),
        g_last_cam_yaw,
        g_pending_vf_audio_dt
    );

    bool listener_in_any_cab = false;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (g_vf.blueprints[v.blueprint_idx].is_external_plugin) continue;
        if (v.auth.find_player_seat(g_vf.local_player_slot) >= 0 && v.cab_camera) {
            listener_in_any_cab = true;
            break;
        }
    }
    g_vf_sfx.begin_frame_targets(listener_in_any_cab);
    bool any_non_ext = false;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin) continue;

        const bool is_skid  = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
        const bool is_buggy = dt_vf::cstr_eq(bp.id, "dt_buggy_maverick");
        const bool is_tx240 = dt_vf::cstr_eq(bp.id, "dt_trencher_tx240");
        if (!is_skid && !is_buggy && !is_tx240) continue;
        any_non_ext = true;

        const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.rot);
        const bool local_auth = (v.auth.active_controller() == g_vf.local_player_slot);
        const bool in_cab = (v.auth.find_player_seat(g_vf.local_player_slot) >= 0) && v.cab_camera;
        const uint32_t ev = v.sfx_oneshot_mask;
        v.sfx_oneshot_mask = 0u;

        if (is_skid) {
            g_vf_sfx.ensure_skid_loaded();
            if (!g_skid_cue_parts_cached || g_skid_cue_cached_gen != g_vf_sfx.skid_cue_gen) {
                for (uint32_t c = 0u; c < dt_vf::kSkidSteerSfxCount; ++c) {
                    const auto& rcue = g_vf_sfx.skid_cue(c);
                    g_skid_cue_part_idx[c] = (rcue.emitter_part[0] != '\0')
                        ? static_cast<int16_t>(bp.arrangement.find_part(rcue.emitter_part)) : -1;
                }
                g_skid_cue_parts_cached = true;
                g_skid_cue_cached_gen = g_vf_sfx.skid_cue_gen;
            }
            auto cue_spatial = [&](dt_vf_audio::SkidSfxId id, float& out_dist, float& out_pan) {
                const auto& rcue = g_vf_sfx.skid_cue(static_cast<uint32_t>(id));
                const dt_vf::Vec3d ew = compute_cue_world_pos_cached(v, rcue, g_skid_cue_part_idx[id], basis);
                out_dist = dt_vf::length(ew - g_last_cam_pos);
                out_pan = dt_vf_audio::sfx_stereo_pan(ew, g_last_cam_pos, g_last_cam_yaw, in_cab);
            };
            auto acc_skid = [&](dt_vf_audio::LoopChannel ch, dt_vf_audio::SkidSfxId id, float lvl, float pitch) {
                if (lvl <= 0.01f) return;
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                const float att = dt_vf_audio::sfx_distance_atten(d, g_vf_sfx.skid_min_d_ovr[id], g_vf_sfx.skid_max_d_ovr[id], in_cab);
                g_vf_sfx.accumulate_loop_for_vehicle(v.instance_uid, d, ch, g_vf_sfx.skid_gain_ovr[id] * att * lvl, pitch, pan, false);
            };
            auto trig_skid = [&](dt_vf_audio::SkidSfxId id, float intensity = 1.0f, float pitch = 1.0f) {
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                g_vf_sfx.trigger_skid_oneshot(id, d, in_cab, intensity, pitch, pan);
            };

            // Drive hydraulics + reverse alarm for BOTH local AND remote MP S70s (including Auto-Level & Boom Float!)
            const float boom_c = local_auth
                ? (v.op.hydraulics_interlocked ? 0.0f : v.last_eff_actuator_cmd[0])
                : dt_vf::clampf(v.remote_hyd_rate[0] * 2.2f, -1.0f, 1.0f);
            const float tilt_c = local_auth
                ? (v.op.hydraulics_interlocked ? 0.0f : v.last_eff_actuator_cmd[1])
                : dt_vf::clampf(v.remote_hyd_rate[1] * 1.1f, -1.0f, 1.0f);
            const bool rev_beeping = local_auth
                ? (v.controls.reverse_gear && v.controls.throttle > 0.08f && !v.op.hydraulics_interlocked)
                : (v.net_gear == 3u && v.current_speed_mps > 0.15f);

            if (boom_c > 0.08f && !v.hyd_relief_active)  acc_skid(dt_vf_audio::LOOP_SKID_BOOM_UP, dt_vf_audio::SKID_HYD_BOOM_RAISE, dt_vf::absf(boom_c), 0.94f + 0.14f * v.anim.hydraulic_load_out);
            if (boom_c < -0.08f && !v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_BOOM_DN, dt_vf_audio::SKID_HYD_BOOM_LOWER, dt_vf::absf(boom_c), 0.96f);
            if (dt_vf::absf(tilt_c) > 0.08f && !v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_TILT, dt_vf_audio::SKID_HYD_BUCKET_TILT, dt_vf::absf(tilt_c), 0.95f + 0.12f * dt_vf::absf(tilt_c));
            if (v.hyd_relief_active) acc_skid(dt_vf_audio::LOOP_SKID_RELIEF, dt_vf_audio::SKID_HYD_RELIEF_STALL, 1.0f, 1.0f);
            if (v.last_tool_dig_load > 0.05f && v.current_speed_mps > 0.2f) {
                acc_skid(dt_vf_audio::LOOP_SKID_SCRAPE, dt_vf_audio::SKID_BUCKET_SCRAPE_DIRT,
                         dt_vf::clampf(v.last_tool_dig_load * dt_vf::clampf(v.current_speed_mps / 2.2f, 0.2f, 1.0f), 0.0f, 1.0f), 1.0f);
            }
            if (rev_beeping) {
                acc_skid(dt_vf_audio::LOOP_SKID_BACKUP, dt_vf_audio::SKID_BACKUP_ALARM, 1.0f, 1.0f);
            }
            if (ev & dt_vf::kSfxEvtBucketSlam)  trig_skid(dt_vf_audio::SKID_BUCKET_SLAM_GROUND);
            if (ev & dt_vf::kSfxEvtBucketClonk) trig_skid(dt_vf_audio::SKID_BUCKET_CLONK_STOP);
            if (ev & dt_vf::kSfxEvtQaLock)      trig_skid(dt_vf_audio::SKID_QA_LOCK);
            if (ev & dt_vf::kSfxEvtGearShift)   trig_skid(dt_vf_audio::SKID_QA_LOCK, 0.55f, 1.25f);
            if (ev & dt_vf::kSfxEvtChassisImpact) trig_skid(dt_vf_audio::SKID_BUCKET_SLAM_GROUND, 0.80f, 0.85f);
            if (ev & dt_vf::kSfxEvtDoorOpen)    trig_skid(dt_vf_audio::SKID_DOOR_OPEN);
            if (ev & dt_vf::kSfxEvtDoorClose)   trig_skid(dt_vf_audio::SKID_DOOR_CLOSE);
            if (ev & dt_vf::kSfxEvtLapBarLatch) trig_skid(dt_vf_audio::SKID_LAP_BAR_LATCH);
            if (ev & dt_vf::kSfxEvtWiperSweep)  trig_skid(dt_vf_audio::SKID_WIPER_SWEEP);
            if (ev & dt_vf::kSfxEvtHorn)        trig_skid(dt_vf_audio::SKID_HORN);
            if (ev & dt_vf::kSfxEvtTyreDeflate) trig_skid(dt_vf_audio::SKID_TYRE_DEFLATE);
        } else if (is_buggy) {
            g_vf_sfx.ensure_buggy_loaded();
            if (!g_buggy_cue_parts_cached || g_buggy_cue_cached_gen != g_vf_sfx.buggy_cue_gen) {
                for (uint32_t c = 0u; c < dt_vf::kBuggySfxCount; ++c) {
                    const auto& rcue = g_vf_sfx.buggy_cue(c);
                    g_buggy_cue_part_idx[c] = (rcue.emitter_part[0] != '\0')
                        ? static_cast<int16_t>(bp.arrangement.find_part(rcue.emitter_part)) : -1;
                }
                g_buggy_cue_parts_cached = true;
                g_buggy_cue_cached_gen = g_vf_sfx.buggy_cue_gen;
            }
            auto cue_spatial = [&](dt_vf_audio::BuggySfxId id, float& out_dist, float& out_pan) {
                const auto& rcue = g_vf_sfx.buggy_cue(static_cast<uint32_t>(id));
                const dt_vf::Vec3d ew = compute_cue_world_pos_cached(v, rcue, g_buggy_cue_part_idx[id], basis);
                out_dist = dt_vf::length(ew - g_last_cam_pos);
                out_pan = dt_vf_audio::sfx_stereo_pan(ew, g_last_cam_pos, g_last_cam_yaw, in_cab);
            };
            auto acc_buggy = [&](dt_vf_audio::LoopChannel ch, dt_vf_audio::BuggySfxId id, float lvl, float pitch) {
                if (lvl <= 0.01f) return;
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                const float att = dt_vf_audio::sfx_distance_atten(d, g_vf_sfx.buggy_min_d_ovr[id], g_vf_sfx.buggy_max_d_ovr[id], in_cab);
                g_vf_sfx.accumulate_loop_for_vehicle(v.instance_uid, d, ch, g_vf_sfx.buggy_gain_ovr[id] * att * lvl, pitch, pan, false);
            };
            auto trig_buggy = [&](dt_vf_audio::BuggySfxId id, float intensity = 1.0f, float pitch = 1.0f) {
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                g_vf_sfx.trigger_buggy_oneshot(id, d, in_cab, intensity, pitch, pan);
            };
            // Drive Baja gravel/dirt skid loops strictly from lateral drift & hard-brake slip (straight-line rolling comes from engine-sounds OffroadTires).
            const float slip = dt_vf::clampf(v.last_lateral_skid, 0.0f, 1.0f);
            if (v.was_grounded && slip > 0.14f) {
                acc_buggy(dt_vf_audio::LOOP_BUGGY_GRAVEL, dt_vf_audio::BUGGY_SKID_GRAVEL, slip, 0.90f + 0.25f * slip);
                acc_buggy(dt_vf_audio::LOOP_BUGGY_DIRT, dt_vf_audio::BUGGY_SKID_DIRT, slip * 0.75f, 0.95f);
            }
            const float rpm_norm = dt_vf::clampf((v.current_rpm - bp.idle_rpm) / dt_vf::maxf(bp.redline_rpm - bp.idle_rpm, 500.0f), 0.0f, 1.0f);
            if (!v.engine_flooded && rpm_norm > 0.10f) {
                acc_buggy(dt_vf_audio::LOOP_BUGGY_FAN, dt_vf_audio::BUGGY_RADIATOR_FAN, 0.35f + 0.65f * rpm_norm, 0.85f + 0.40f * rpm_norm);
            }
            if (ev & dt_vf::kSfxEvtSuspCompress)  trig_buggy(dt_vf_audio::BUGGY_SUSP_COMPRESS);
            if (ev & dt_vf::kSfxEvtSuspBottomOut) trig_buggy(dt_vf_audio::BUGGY_SUSP_BOTTOM_OUT);
            if (ev & dt_vf::kSfxEvtSuspRebound)   trig_buggy(dt_vf_audio::BUGGY_SUSP_REBOUND);
            if (ev & dt_vf::kSfxEvtTurboBov)      trig_buggy(dt_vf_audio::BUGGY_TURBO_BOV);
            if (ev & dt_vf::kSfxEvtHandbrake)     trig_buggy(dt_vf_audio::BUGGY_HANDBRAKE_CLICK);
            if (ev & dt_vf::kSfxEvtGearShift)     trig_buggy(dt_vf_audio::BUGGY_GEAR_SHIFT);
            if (ev & dt_vf::kSfxEvtQaLock)        trig_buggy(dt_vf_audio::BUGGY_HANDBRAKE_CLICK, 0.9f, 0.9f);
            if (ev & dt_vf::kSfxEvtChassisImpact) trig_buggy(dt_vf_audio::BUGGY_CHASSIS_IMPACT);
            if (ev & dt_vf::kSfxEvtHorn)          trig_buggy(dt_vf_audio::BUGGY_HORN);
            if (ev & dt_vf::kSfxEvtTyreDeflate)   trig_buggy(dt_vf_audio::BUGGY_TYRE_DEFLATE);
        } else if (is_tx240) {
            g_vf_sfx.ensure_tx240_loaded();
            if (!g_tx240_cue_parts_cached || g_tx240_cue_cached_gen != g_vf_sfx.tx240_cue_gen) {
                for (uint32_t c = 0u; c < dt_vf::kTx240SfxCount; ++c) {
                    const auto& rcue = g_vf_sfx.tx240_cue(c);
                    g_tx240_cue_part_idx[c] = (rcue.emitter_part[0] != '\0')
                        ? static_cast<int16_t>(bp.arrangement.find_part(rcue.emitter_part)) : -1;
                }
                g_tx240_cue_parts_cached = true;
                g_tx240_cue_cached_gen = g_vf_sfx.tx240_cue_gen;
            }
            auto cue_spatial = [&](dt_vf_audio::Tx240SfxId id, float& out_dist, float& out_pan) {
                const auto& rcue = g_vf_sfx.tx240_cue(static_cast<uint32_t>(id));
                const dt_vf::Vec3d ew = compute_cue_world_pos_cached(v, rcue, g_tx240_cue_part_idx[id], basis);
                out_dist = dt_vf::length(ew - g_last_cam_pos);
                out_pan = dt_vf_audio::sfx_stereo_pan(ew, g_last_cam_pos, g_last_cam_yaw, in_cab);
            };
            auto acc_tx = [&](dt_vf_audio::LoopChannel ch, dt_vf_audio::Tx240SfxId id, float lvl, float pitch) {
                if (lvl <= 0.01f) return;
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                const float att = dt_vf_audio::sfx_distance_atten(d, g_vf_sfx.tx240_min_d_ovr[id], g_vf_sfx.tx240_max_d_ovr[id], in_cab);
                g_vf_sfx.accumulate_loop_for_vehicle(v.instance_uid, d, ch, g_vf_sfx.tx240_gain_ovr[id] * att * lvl, pitch, pan, false);
            };
            auto trig_tx = [&](dt_vf_audio::Tx240SfxId id, float intensity = 1.0f, float pitch = 1.0f) {
                float d = 0.0f, pan = 0.0f;
                cue_spatial(id, d, pan);
                g_vf_sfx.trigger_tx240_oneshot(id, d, in_cab, intensity, pitch, pan);
            };

            const float chain_norm = dt_vf::clampf(dt_vf::absf(v.trencher.chain_speed_mps) / dt_vf::tx240_cfg::kChainCutSpeedMps, 0.0f, 1.0f);
            const float dig_norm   = dt_vf::clampf(v.trencher.cut_load_norm, 0.0f, 1.0f);
            if (chain_norm > 0.08f) {
                acc_tx(dt_vf_audio::LOOP_TX240_CHAIN_IDLE, dt_vf_audio::TX240_CHAIN_SPIN_IDLE,
                       chain_norm * (1.0f - v.trencher.sfx_env_chain_dig * 0.40f), 0.84f + 0.24f * chain_norm);
            }
            if (v.trencher.sfx_env_chain_dig > 0.01f) {
                const float dig_pitch = v.trencher.sawing_rock ? (1.08f + 0.14f * dig_norm) : (0.92f + 0.16f * dig_norm);
                acc_tx(dt_vf_audio::LOOP_TX240_CHAIN_DIG, dt_vf_audio::TX240_CHAIN_DIG_EARTH,
                       v.trencher.sfx_env_chain_dig, dig_pitch);
            }
            const float conv_norm = dt_vf::clampf(dt_vf::absf(v.trencher.conveyor_speed_mps) / dt_vf::tx240_cfg::kConveyorSpeedMps, 0.0f, 1.0f);
            if (v.trencher.sfx_env_conveyor > 0.01f) {
                acc_tx(dt_vf_audio::LOOP_TX240_CONVEYOR, dt_vf_audio::TX240_CONVEYOR_BELT,
                       v.trencher.sfx_env_conveyor, 0.92f + 0.14f * conv_norm);
            }
            if (v.trencher.sfx_env_hyd_up > 0.01f && !v.hyd_relief_active) {
                acc_tx(dt_vf_audio::LOOP_TX240_BOOM_UP, dt_vf_audio::TX240_HYD_BOOM_RAISE,
                       v.trencher.sfx_env_hyd_up, 0.94f + 0.14f * v.anim.hydraulic_load_out);
            }
            if (v.trencher.sfx_env_hyd_dn > 0.01f && !v.hyd_relief_active) {
                acc_tx(dt_vf_audio::LOOP_TX240_BOOM_DN, dt_vf_audio::TX240_HYD_BOOM_LOWER,
                       v.trencher.sfx_env_hyd_dn, 0.96f);
            }
            if (v.hyd_relief_active) acc_tx(dt_vf_audio::LOOP_TX240_RELIEF, dt_vf_audio::TX240_HYD_RELIEF_STALL, 1.0f, 1.0f);

            const bool rev_beeping = local_auth
                ? (v.controls.reverse_gear && v.controls.throttle > 0.08f && !v.op.hydraulics_interlocked)
                : (v.net_gear == 3u && v.current_speed_mps > 0.12f);
            if (rev_beeping) {
                acc_tx(dt_vf_audio::LOOP_TX240_BACKUP, dt_vf_audio::TX240_BACKUP_ALARM, 1.0f, 1.0f);
            }
            if (ev & dt_vf::kSfxEvtChainClutch)    trig_tx(dt_vf_audio::TX240_CHAIN_CLUTCH_ENGAGE);
            if (ev & dt_vf::kSfxEvtBoomGroundThud) trig_tx(dt_vf_audio::TX240_BOOM_GROUND_THUD);
            if (ev & dt_vf::kSfxEvtChassisImpact)  trig_tx(dt_vf_audio::TX240_BOOM_GROUND_THUD, 0.85f, 0.88f);
            if (ev & dt_vf::kSfxEvtDoorOpen)       trig_tx(dt_vf_audio::TX240_DOOR_OPEN);
            if (ev & dt_vf::kSfxEvtDoorClose)      trig_tx(dt_vf_audio::TX240_DOOR_CLOSE);
            if (ev & dt_vf::kSfxEvtLapBarLatch)    trig_tx(dt_vf_audio::TX240_SAFETY_LOCK_LATCH);
            if (ev & dt_vf::kSfxEvtGearShift)      trig_tx(dt_vf_audio::TX240_SAFETY_LOCK_LATCH, 0.65f, 1.20f);
            if (ev & dt_vf::kSfxEvtWiperSweep)     trig_tx(dt_vf_audio::TX240_WIPER_SWEEP);
            if (ev & dt_vf::kSfxEvtHorn)           trig_tx(dt_vf_audio::TX240_HORN);
        }
    }

    const bool eng_active = g_vf_engine_pool.has_active_output();
    const bool sfx_active = any_non_ext && g_vf_sfx.has_active_output();
    if (!eng_active && !sfx_active) return;
    if (!g_sfx_audio_stream) ensure_vf_sfx_stream();
    if (!g_sfx_audio_stream || !g_sdl_get_audio_queued || !g_sdl_put_audio) return;
    int32_t queued = g_sdl_get_audio_queued(g_sfx_audio_stream);
    constexpr int32_t kTargetBytes = 4096 * 6; // ~128 ms cushion at 48 kHz stereo S16 (survives frame hitches)
    for (int iter = 0; iter < 5 && queued < kTargetBytes; ++iter) {
        constexpr uint32_t kFrames = 1024u;
        if (eng_active) {
            g_vf_engine_pool.mix_float_stereo(g_audio_mix_l, g_audio_mix_r, kFrames);
        } else {
            for (uint32_t f = 0u; f < kFrames; ++f) {
                g_audio_mix_l[f] = 0.0f;
                g_audio_mix_r[f] = 0.0f;
            }
        }
        if (sfx_active) {
            g_vf_sfx.add_float_stereo(g_audio_mix_l, g_audio_mix_r, kFrames);
        }
        for (uint32_t f = 0u; f < kFrames; ++f) {
            float xl = g_audio_mix_l[f];
            float xr = g_audio_mix_r[f];
            xl = xl / (1.0f + dt_vf::absf(xl) * 0.35f);
            xr = xr / (1.0f + dt_vf::absf(xr) * 0.35f);
            g_sfx_mix_buf[f * 2u + 0u] = static_cast<int16_t>(dt_vf::clampf(xl, -0.98f, 0.98f) * 32767.0f);
            g_sfx_mix_buf[f * 2u + 1u] = static_cast<int16_t>(dt_vf::clampf(xr, -0.98f, 0.98f) * 32767.0f);
        }
        g_audio_last_l = g_sfx_mix_buf[(kFrames - 1u) * 2u + 0u];
        g_audio_last_r = g_sfx_mix_buf[(kFrames - 1u) * 2u + 1u];
        g_sdl_put_audio(g_sfx_audio_stream, g_sfx_mix_buf, static_cast<int32_t>(sizeof(g_sfx_mix_buf)));
        queued += static_cast<int32_t>(sizeof(g_sfx_mix_buf));
    }
}

int32_t find_hoverable_builtin_vehicle() {
    if (!dt_vf::is_aligned_user_ptr(g_active_world) || g_local_driving_vf_builtin
        || g_on_foot_stable_ticks < 3u || !is_local_avatar_on_foot(g_active_world)) {
        return -1;
    }
    void* avatar = find_local_avatar(g_active_world);
    dt_vf::Vec3d av_pos = g_last_cam_pos;
    bool has_av_pos = false;
    if (dt_vf::is_aligned_user_ptr(avatar) && g_build->off_avatar_pos != 0u) {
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
void draw_trailer_paint_section(float width, float unit);
void on_mod_settings_ui(float row_height, void*);

inline constexpr uint32_t ui_abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (static_cast<uint32_t>(a) << 24u) | (static_cast<uint32_t>(b) << 16u)
         | (static_cast<uint32_t>(g) << 8u)  |  static_cast<uint32_t>(r);
}

/* On-screen Dirt Town paper-card [F] Enter prompt, compact operator HUD, and status toast. */
void draw_vf_hud() {
    g_board_keys.prompt_visible = false;
    if (!g_active_world || !g_ui_get_main_viewport || !g_ui_get_fg_drawlist
        || !g_ui_add_rect_filled || !g_ui_add_rect || !g_ui_add_text) return;
    if (!dt_vf::show_vehicle_hud(g_last_paused, ui_or_menu_captures_keyboard(), g_forward_station_open_frame)) {
        g_frame_hover_valid = false;
        return;
    }
    void* vp = g_ui_get_main_viewport();
    void* dl = vp ? g_ui_get_fg_drawlist(vp) : nullptr;
    if (!dl) return;

    float sw = 1920.0f, sh = 1080.0f;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io) {
            const float dx = *reinterpret_cast<const float*>(io + 0x08u);
            const float dy = *reinterpret_cast<const float*>(io + 0x0Cu);
            if (dx >= 640.0f && dx <= 16384.0f) sw = dx;
            if (dy >= 480.0f && dy <= 16384.0f) sh = dy;
        }
    }
    const float fs = g_ui_font_size ? dt_vf::clampf(g_ui_font_size(), 12.0f, 36.0f) : 18.0f;
    constexpr uint32_t kPaperBg = ui_abgr(244, 238, 224, 232);
    constexpr uint32_t kInkBorder = ui_abgr(52, 46, 38, 225);
    constexpr uint32_t kInkText = ui_abgr(34, 30, 26, 255);

    auto measure_w = [&](const char* txt) -> float {
        if (!txt || !txt[0]) return 0.0f;
        if (g_ui_calc_text_size) {
            const UiVec2 s = g_ui_calc_text_size(txt, nullptr, true, -1.0f);
            if (s.x > 1.0f) return s.x;
        }
        size_t n = 0u;
        while (txt[n]) ++n;
        return static_cast<float>(n) * fs * 0.56f;
    };

    // 1. Timed error/status toast at top-center
    if (g_toast_timer_s > 0.0f && g_toast_msg[0] != '\0') {
        const float tw = measure_w(g_toast_msg);
        const float px = (sw - (tw + 28.0f)) * 0.5f;
        const float py = 24.0f;
        g_ui_add_rect_filled(dl, {px, py}, {px + tw + 28.0f, py + fs + 16.0f}, kPaperBg, 4.0f, 0);
        g_ui_add_rect(dl, {px, py}, {px + tw + 28.0f, py + fs + 16.0f}, kInkBorder, 4.0f, 1.5f, 0);
        g_ui_add_text(dl, {px + 14.0f, py + 8.0f}, kInkText, g_toast_msg, nullptr);
    }

    // 2. On-foot [F] Enter <Vehicle> prompt when inside a vehicle's boarding trigger zone
    if (!g_local_driving_vf_builtin) {
        const int32_t hov = g_frame_hover_valid ? g_frame_hover_slot : find_hoverable_builtin_vehicle();
        g_frame_hover_valid = false;
        if (hov >= 0 && hov < static_cast<int32_t>(dt_vf::kMaxActiveVehicles)) {
            const auto& v = g_vf.vehicles[hov];
            if (v.active && v.blueprint_idx < g_vf.blueprint_count) {
                g_hud_line0[0] = '\0';
                char bind[48]{};
                if (g_last_input_was_gamepad) g_vf_bindings.format_primary_pad(dt_vf::BoardExit, bind, sizeof(bind));
                else g_vf_bindings.format_primary_kb(dt_vf::BoardExit, bind, sizeof(bind));
                cstr_append(g_hud_line0, sizeof(g_hud_line0), "[");
                cstr_append(g_hud_line0, sizeof(g_hud_line0), bind);
                cstr_append(g_hud_line0, sizeof(g_hud_line0), "] Enter ");
                cstr_append(g_hud_line0, sizeof(g_hud_line0), g_vf.blueprints[v.blueprint_idx].display_name);
                const float tw = measure_w(g_hud_line0);
                const float pw = tw + 30.0f;
                const float ph = fs + 18.0f;
                const float px = (sw - pw) * 0.5f;
                const float py = sh - ph - 52.0f;
                g_ui_add_rect_filled(dl, {px, py}, {px + pw, py + ph}, kPaperBg, 5.0f, 0);
                g_ui_add_rect(dl, {px, py}, {px + pw, py + ph}, kInkBorder, 5.0f, 1.8f, 0);
                g_ui_add_text(dl, {px + 15.0f, py + 9.0f}, kInkText, g_hud_line0, nullptr);
                g_board_keys.prompt_visible = true;
            }
        }
        return;
    }

    // 3. Vanilla Dozer-style Bottom-Left Machine Status Card + Bottom-Right Controls Reference Card
    const int32_t pslot = g_vf.local_player_slot;
    int32_t dslot = -1;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (g_vf.blueprints[v.blueprint_idx].is_external_plugin) continue;
        if (v.auth.find_player_seat(pslot) >= 0) { dslot = static_cast<int32_t>(i); break; }
    }
    if (dslot < 0) return;

    const auto& v = g_vf.vehicles[dslot];
    const auto& bp = g_vf.blueprints[v.blueprint_idx];
    dt_vf::build_vehicle_hud_model(v, bp, g_last_input_was_gamepad, g_hud_vm, &g_last_grade_sample);

    struct HudMeasureCtx { float fs; };
    HudMeasureCtx mctx{fs};
    dt_vf::VfHudDrawOps hops{};
    hops.dl = dl;
    hops.rect_filled = +[](void* d, float x0, float y0, float x1, float y1, uint32_t col, float rnd) {
        g_ui_add_rect_filled(d, {x0, y0}, {x1, y1}, col, rnd, 0);
    };
    hops.rect = +[](void* d, float x0, float y0, float x1, float y1, uint32_t col, float rnd, float thick) {
        g_ui_add_rect(d, {x0, y0}, {x1, y1}, col, rnd, thick, 0);
    };
    hops.line = g_ui_add_line
        ? +[](void* d, float x0, float y0, float x1, float y1, uint32_t col, float thick) {
              g_ui_add_line(d, {x0, y0}, {x1, y1}, col, thick);
          }
        : nullptr;
    hops.text = +[](void* d, float x, float y, uint32_t col, const char* s) {
        g_ui_add_text(d, {x, y}, col, s, nullptr);
    };
    hops.measure_w = +[](const char* s, void* ctx) -> float {
        if (!s || !s[0]) return 0.0f;
        if (g_ui_calc_text_size) {
            const UiVec2 sz = g_ui_calc_text_size(s, nullptr, true, -1.0f);
            if (sz.x > 1.0f) return sz.x;
        }
        size_t n = 0u;
        while (s[n]) ++n;
        return static_cast<float>(n) * static_cast<const HudMeasureCtx*>(ctx)->fs * 0.56f;
    };
    hops.measure_ctx = &mctx;
    dt_vf::draw_dozer_style_hud(hops, g_hud_vm, sw, sh, fs, g_hud_show_controls);
}

// Clear all world-bound session state after the prior World has already been torn down
// (returning to Main Menu, switching worlds, or GPU device teardown). Nulls g_active_world BEFORE
// resetting vehicles and passes destroy_live_jolt=false so dead Jolt Physics pointers are never touched.
void reset_world_session_dead() {
    g_active_world = nullptr;
    g_active_net = nullptr;
    g_active_site_hash = 0u;
    g_mp_sync_requested = false;
    g_local_driving_vf_builtin = false;
    g_current_local_avatar = nullptr;
    g_vf_walker_vtable_avatar = nullptr;
    g_vf_orig_walker_vtable = nullptr;
    g_orig_walker_vtable_step = nullptr;
    g_local_avatar_ptr = nullptr;
    g_local_avatar_jolt_id = 0xFFFFFFFFu;
    g_in_local_vf_avatar_step = false;
    g_dismount_cooldown_s = 0.0f;
    g_last_paused = false;
    g_last_menu_open = false;
    g_board_keys = {};
    g_latched_action_mask = 0ull;
    for (int i = 0; i < 512; ++i) g_prev_kbd_state[i] = false;
    g_active_pose_crew_count = 0u;
    g_vf_pose_orig_vtable[0] = nullptr;
    g_vf_pose_orig_vtable[1] = nullptr;
    g_orig_machine_get_seat_pose_slot[0] = nullptr;
    g_orig_machine_get_seat_pose_slot[1] = nullptr;
    g_vf_grade_offset_m = 0.0f;
    g_last_grade_sample = dt_vf::GradeSampleResult{};
    g_vf_ctrl_ui.capture.cancel();
    g_on_foot_stable_ticks = 0u;
    g_poses_updated_this_frame = false;
    g_pending_vf_sfx_pump = false;
    g_frame_hover_slot = -1;
    g_frame_hover_valid = false;
    g_forward_station_open_frame = false;
    g_shop_injected_this_frame = false;
    g_shop_state_ptr = nullptr;
    g_last_night_factor = 0.0f;
    g_ext_light_bank.clear();
    __atomic_store_n(&g_pending_save_hash, 0u, __ATOMIC_RELEASE);
    if (g_sfx_audio_stream && g_sdl_clear_audio) {
        g_sdl_clear_audio(g_sfx_audio_stream);
    }
    g_vf_sfx.stop_all();
    g_vf_engine_pool.stop_all_voices();
    g_vf_engine_pool.reset_listener_velocity();
    g_audio_last_l = 0;
    g_audio_last_r = 0;
    g_vf.on_player_disconnected_or_reset(-1, /*destroy_live_jolt=*/false);
}

// ============================================================================
// Core Game Hooks (All Chainable!)
// ============================================================================
void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    // If scene_post did not run on the prior unmuted frame, flush VF spatial SFX with fallback camera pose.
    if (g_pending_vf_sfx_pump) {
        g_pending_vf_sfx_pump = false;
        pump_vf_sfx(g_last_menu_open);
    }
    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    if (world != g_active_world) {
        reset_world_session_dead();
        g_active_world = world;
        g_active_site_hash = world ? compute_world_site_hash(world) : 0u;
        if (dt_vf::is_aligned_user_ptr(world)) {
            g_vf.local_player_slot = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
            if (!dt_vf::is_valid_player_slot(g_vf.local_player_slot)) g_vf.local_player_slot = 0;
            // Only Host / Single-Player loads local sidecar; MP clients request snapshot from Host via 0xF7!
            if (g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
                load_sidecar_from_disk(g_active_site_hash);
            }
        }
    }

    // Drain any async SerializeSave or Host MP economy mutation strictly on main thread!
    const uint32_t pending_save = __atomic_exchange_n(&g_pending_save_hash, 0u, __ATOMIC_ACQ_REL);
    if (pending_save != 0u && dt_vf::is_aligned_user_ptr(world) && g_vf.local_player_slot == 0) {
        g_active_site_hash = pending_save;
        g_vf.economy_dirty_for_save = false;
        save_sidecar_to_disk(g_active_site_hash);
    } else if (g_vf.economy_dirty_for_save && dt_vf::is_aligned_user_ptr(world) && g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
        g_vf.economy_dirty_for_save = false;
        save_sidecar_to_disk(g_active_site_hash);
    }

    if (dt_vf::is_aligned_user_ptr(world)) {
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
    preload_active_vehicles_assets();
    g_last_paused = (paused != 0u);
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    g_last_menu_open = menu_open;
    const float render_dt = (dt > 0.0f && dt < 0.1f) ? dt : (1.0f / 60.0f);
    const float engine_alpha = read_engine_interp_alpha();
    // Render-frame hook ONLY: evaluate smooth render poses at Dirt Town's live engine render_interp_alpha,
    // track full-refresh-rate camera orbit, and defer unmuted spatial SFX to hook_scene_post so listener
    // reflects the final camera AFTER ridge10-glider & qh400-helicopter finish overriding *camera!
    // All physics stepping, Jolt syncing, and seated avatar movement run at fixed_dt inside hook_avatar_world_step!
    if (!paused && dt_vf::is_aligned_user_ptr(world)) {
        g_vf.update_render_poses(engine_alpha, render_dt);
        g_poses_updated_this_frame = true;
        g_last_pose_alpha = engine_alpha;
        if (g_local_driving_vf_builtin) {
            if (!menu_open) {
                // Poll gamepad right-stick at full display FPS so controller look stays 144/240 Hz smooth
                const dt_vf::GamepadRawState rpad = poll_sdl_gamepad();
                if (rpad.connected) {
                    const int32_t pslot = g_vf.local_player_slot;
                    for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
                        const auto& vv = g_vf.vehicles[vi];
                        if (!vv.active || vv.blueprint_idx >= g_vf.blueprint_count) continue;
                        if (g_vf.blueprints[vv.blueprint_idx].is_external_plugin) continue;
                        if (vv.auth.find_player_seat(pslot) >= 0) {
                            const bool is_skid = dt_vf::cstr_eq(g_vf.blueprints[vv.blueprint_idx].id, "dt_skidsteer_compact");
                            const bool is_tr   = dt_vf::cstr_eq(g_vf.blueprints[vv.blueprint_idx].id, "dt_trencher_tx240");
                            const auto rm = dt_vf::map_vehicle_controls(is_skid, vv.op.layout, dt_vf::VehicleKbMouseRaw{}, rpad, is_tr);
                            g_pad_look_x = rm.cam_stick_x;
                            g_pad_look_y = rm.cam_stick_y;
                            break;
                        }
                    }
                }
            }
            update_local_vehicle_camera(camera, render_dt);
        }
        if (menu_open) {
            g_pending_vf_sfx_pump = false;
            pump_vf_sfx(true);
        } else {
            g_pending_vf_sfx_pump = true;
            g_pending_vf_audio_dt = render_dt;
        }
    } else {
        // Drain mouse/wheel accumulators while paused and hold frozen vehicle camera pose (zero unpause whip/snap!)
        g_mouse_dx_accum = 0.0f;
        g_mouse_dy_accum = 0.0f;
        g_mouse_wheel_accum = 0.0f;
        g_farm_mouse_dx_accum = 0.0f;
        g_farm_mouse_dy_accum = 0.0f;
        if (dt_vf::is_aligned_user_ptr(world)) {
            g_vf.update_render_poses(engine_alpha, 0.0f);
            g_poses_updated_this_frame = true;
            g_last_pose_alpha = engine_alpha;
            if (g_local_driving_vf_builtin) {
                update_local_vehicle_camera(camera, 0.0f);
            }
        }
        g_pending_vf_sfx_pump = false;
        pump_vf_sfx(true);
    }
}

__attribute__((noinline))
void WIN_ABI hook_build_light_clusters(void* renderer, const float* arg2, const float* arg3) {
    auto orig = reinterpret_cast<BuildLightClustersFn>(g_orig_build_light_clusters);
    if (!orig) return;

    ++g_light_frame_stamp;
    if (!dt_vf::is_aligned_user_ptr(renderer) || !g_active_world || !g_build
        || g_build->off_cluster_lamps == 0u || g_build->off_lights0_cbuf == 0u) {
        orig(renderer, arg2, arg3);
        return;
    }

    auto* r_bytes = static_cast<uint8_t*>(renderer);
    auto* lamps_vec = reinterpret_cast<DtRawVec<dt_vf::DtClusterLamp>*>(r_bytes + g_build->off_cluster_lamps);
    auto* lights0 = reinterpret_cast<dt_vf::DtLights0Cbuf*>(r_bytes + g_build->off_lights0_cbuf);
    dt_vf::DtClusterLamp* orig_begin = lamps_vec->begin;
    dt_vf::DtClusterLamp* orig_end = lamps_vec->end;
    const bool size_abi = g_build->vec_size_abi;

    uint32_t stock_n = 0u;
    const uint8_t* lamps_raw = nullptr;
    size_t raw_cnt = 0u;
    const bool vec_ok = resolve_raw_vec_bytes(
        reinterpret_cast<uintptr_t>(orig_begin),
        reinterpret_cast<uintptr_t>(orig_end),
        sizeof(dt_vf::DtClusterLamp), 65536u, size_abi, lamps_raw, raw_cnt);
    if (!vec_ok) {
        orig(renderer, arg2, arg3);
        return;
    }
    stock_n = (raw_cnt < dt_vf::kDtMaxClusterLamps)
        ? static_cast<uint32_t>(raw_cnt)
        : dt_vf::kDtMaxClusterLamps;
    if (stock_n > 0u && lamps_raw) {
        memcpy(g_merged_cluster_lamps, lamps_raw, static_cast<size_t>(stock_n) * sizeof(dt_vf::DtClusterLamp));
    }

    g_light_collector.begin_frame(g_last_cam_pos);
    const int32_t pslot = g_vf.local_player_slot;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) continue;
        const auto& bp = g_vf.blueprints[v.blueprint_idx];
        if (bp.is_external_plugin || !bp.lights.has_world_lights()) continue;
        const bool occ_local = (v.auth.find_player_seat(pslot) >= 0);
        const dt_vf::VfLightEvalInput eval_in = dt_vf_gpu::build_vehicle_light_eval_input(
            v, bp, occ_local, g_last_night_factor);
        const dt_vf::Vec3d draw_pos = v.display_pos();
        const dt_vf::Mat3 basis = dt_vf::quat_to_mat3(v.display_rot());
        g_light_collector.add_vehicle_lights(bp.lights, v.pose, draw_pos, basis, eval_in, 100u, occ_local);
    }
    g_light_collector.add_external_bank(g_ext_light_bank, g_light_frame_stamp);

    const uint32_t total_n = g_light_collector.merge_into_lights0(lights0, g_merged_cluster_lamps, stock_n);
    if (total_n > stock_n) {
        lamps_vec->begin = g_merged_cluster_lamps;
        lamps_vec->end = size_abi
            ? reinterpret_cast<dt_vf::DtClusterLamp*>(static_cast<uintptr_t>(total_n))
            : (g_merged_cluster_lamps + total_n);
        orig(renderer, arg2, arg3);
        lamps_vec->begin = orig_begin;
        lamps_vec->end = orig_end;
    } else {
        orig(renderer, arg2, arg3);
    }
}

__attribute__((noinline))
void handle_shadow_mesh_draw(void* renderer, void* cmd, void* pass,
                             const float* light_vp, const double* cam_pos, uint64_t is_shadow) {
    if ((is_shadow & 0xFFu) != 1u || !g_active_world || g_last_paused
        || !pass || !light_vp || !cam_pos || !dt_vf::is_aligned_user_ptr(renderer) || !g_build) {
        return;
    }
    const float engine_alpha = read_engine_interp_alpha();
    if (!g_poses_updated_this_frame || dt_vf::absf(engine_alpha - g_last_pose_alpha) > 1e-6f) {
        g_vf.update_render_poses(engine_alpha, 0.0f);
        g_poses_updated_this_frame = true;
        g_last_pose_alpha = engine_alpha;
    }
    const auto* r = static_cast<const uint8_t*>(renderer);
    const size_t rd = g_build->renderer_tail_delta;
    const auto* owner = *reinterpret_cast<const uint8_t* const*>(r + 0xB28u + rd);
    if (!dt_vf::is_aligned_user_ptr(owner)) return;
    void* dev = *reinterpret_cast<void* const*>(owner + 0x00u);
    if (!dt_vf::is_aligned_user_ptr(dev)) return;
    const uint32_t shadow_depth_fmt = *reinterpret_cast<const uint32_t*>(r + 0xBB4u + rd);
    g_vf_renderer.draw_world_vehicles_shadow_pass(dev, cmd, pass, shadow_depth_fmt, light_vp, cam_pos, g_vf);
}

void WIN_ABI hook_main_shadow_draw(void* renderer, void* cmd, void* pass, void* world,
                                   const float* light_vp, const double* cam_pos,
                                   uint64_t is_shadow, float max_dist, void* stats, uint64_t allow_coarse) {
    auto orig = reinterpret_cast<MeshDrawFn>(g_orig_main_shadow_draw);
    if (orig) orig(renderer, cmd, pass, world, light_vp, cam_pos, is_shadow, max_dist, stats, allow_coarse);
    handle_shadow_mesh_draw(renderer, cmd, pass, light_vp, cam_pos, is_shadow);
}

void WIN_ABI hook_cab_shadow_draw(void* renderer, void* cmd, void* pass, void* world,
                                  const float* light_vp, const double* cam_pos,
                                  uint64_t is_shadow, float max_dist, void* stats, uint64_t allow_coarse) {
    auto orig = reinterpret_cast<MeshDrawFn>(g_orig_cab_shadow_draw);
    if (orig) orig(renderer, cmd, pass, world, light_vp, cam_pos, is_shadow, max_dist, stats, allow_coarse);
    handle_shadow_mesh_draw(renderer, cmd, pass, light_vp, cam_pos, is_shadow);
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (view) {
        const auto* vp = static_cast<const uint8_t*>(view);
        const float* cam_world = reinterpret_cast<const float*>(vp + 0x100u);
        const float* view_mat = reinterpret_cast<const float*>(vp + 0x0C0u);
        if (dt_vf::isfinite_f(cam_world[0]) && dt_vf::isfinite_f(cam_world[1]) && dt_vf::isfinite_f(cam_world[2])) {
            g_last_cam_pos = {static_cast<double>(cam_world[0]), static_cast<double>(cam_world[1]), static_cast<double>(cam_world[2])};
        }
        const float rx = view_mat[0];
        const float rz = view_mat[8];
        if (dt_vf::isfinite_f(rx) && dt_vf::isfinite_f(rz) && (rx * rx + rz * rz) > 1e-4f) {
            g_last_cam_yaw = dt_vf::atan2f_fast(rz, rx);
        }
        const float nf = *reinterpret_cast<const float*>(vp + 0x52Cu);
        if (dt_vf::isfinite_f(nf)) {
            g_last_night_factor = dt_vf::clampf(nf, 0.0f, 1.0f);
        }
    }
    if (g_pending_vf_sfx_pump) {
        g_pending_vf_sfx_pump = false;
        pump_vf_sfx(g_last_menu_open);
    }
    if (g_active_world) {
        const float engine_alpha = read_engine_interp_alpha();
        const bool need_pose = !g_poses_updated_this_frame || (dt_vf::absf(engine_alpha - g_last_pose_alpha) > 1e-6f);
        g_poses_updated_this_frame = false;
        if (need_pose) {
            g_vf.update_render_poses(engine_alpha, 0.0f);
        }
        const int32_t hover_slot = find_hoverable_builtin_vehicle();
        g_frame_hover_slot = hover_slot;
        g_frame_hover_valid = true;
        const dt_vf::DtLights0Cbuf* lights0_cbuf = (dt_vf::is_aligned_user_ptr(renderer) && g_build && g_build->off_lights0_cbuf != 0u)
            ? reinterpret_cast<const dt_vf::DtLights0Cbuf*>(static_cast<const uint8_t*>(renderer) + g_build->off_lights0_cbuf)
            : nullptr;
        void* shadow_tex = nullptr;
        void* shadow_sampler = nullptr;
        if (dt_vf::is_aligned_user_ptr(renderer) && g_build) {
            const auto* rbytes = static_cast<const uint8_t*>(renderer);
            const size_t rd = g_build->renderer_tail_delta;
            void* st = *reinterpret_cast<void* const*>(rbytes + 0xB78u + rd);
            void* ss = *reinterpret_cast<void* const*>(rbytes + 0xB88u + rd);
            if (dt_vf::is_aligned_user_ptr(st) && dt_vf::is_aligned_user_ptr(ss)) {
                shadow_tex = st;
                shadow_sampler = ss;
            }
        }
        g_vf_renderer.draw_world_vehicles(renderer, cmd, view, g_vf, hover_slot, lights0_cbuf, shadow_tex, shadow_sampler);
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

// ============================================================================
// Native Settings -> Controls -> EDIT Hooks (Shared "dt.controls_ui" v1)
// ============================================================================
void ctrl_svc_set_active_filter(const char* filter_id) { g_vf_controls_coord.set_active_filter(filter_id); }
const char* ctrl_svc_get_active_filter() { return g_vf_controls_coord.get_active_filter(); }
uint8_t ctrl_svc_is_filter_active(const char* filter_id) { return g_vf_controls_coord.is_filter_active(filter_id); }
void ctrl_svc_clear_if_vanilla_changed(int32_t showing_val) { g_vf_controls_coord.clear_if_vanilla_changed(showing_val); }

const DtControlsUiApi g_vf_controls_ui_vtable = {
    DT_CONTROLS_UI_API_VERSION,
    sizeof(DtControlsUiApi),
    ctrl_svc_set_active_filter,
    ctrl_svc_get_active_filter,
    ctrl_svc_is_filter_active,
    ctrl_svc_clear_if_vanilla_changed,
};

uint64_t WIN_ABI hook_controls_panel(void* state, uint64_t a2, uint64_t a3, uint64_t a4,
                                     uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9) {
    service_sfx_config();
    g_controls_panel_frame = g_ui_frame_seq;
    g_vf_ctrl_ui.on_panel_begin(state, g_controls_ui_svc);
    auto orig = reinterpret_cast<ControlsPanelFn>(g_orig_controls_panel);
    const uint64_t ret = orig ? orig(state, a2, a3, a4, a5, a6, a7, a8, a9) : 0ull;
    g_vf_ctrl_ui.on_panel_end(state);
    return ret;
}

bool WIN_ABI hook_controls_showing_begin(const char* label, const char* preview, int flags) {
    auto orig = reinterpret_cast<UiBeginComboFn>(g_orig_controls_showing_begin);
    if (!orig) return false;
    if (label && dt_vf::cstr_eq(label, "##view")) {
        preview = g_vf_ctrl_ui.on_showing_combo_begin(preview, g_controls_ui_svc);
        const bool open = orig(label, preview, flags);
        if (open) g_vf_ctrl_ui.on_showing_combo_opened(g_controls_ui_svc);
        return open;
    }
    return orig(label, preview, flags);
}

void WIN_ABI hook_controls_showing_end() {
    g_vf_ctrl_ui.on_showing_combo_end(g_vf_ctrl_imgui, g_controls_ui_svc);
    auto orig = reinterpret_cast<UiEndComboFn>(g_orig_controls_showing_end);
    if (orig) orig();
}

void WIN_ABI hook_controls_before_filter(const UiVec2& pos) {
    auto orig = reinterpret_cast<UiSetCursorFn>(g_orig_controls_before_filter);
    if (orig) orig(pos);
    g_vf_ctrl_ui.on_before_filter(g_controls_ui_svc);
}

void WIN_ABI hook_controls_scroll_end(void* text_str) {
    if (g_vf_ctrl_ui.on_scroll_end_should_draw(g_controls_ui_svc)) {
        if (dt_vf::draw_vf_controls_sections(
                g_vf_ctrl_imgui, g_vf_ctrl_ui, g_vf_bindings, g_sfx_config.ready(), g_controls_ui_svc)) {
            g_skid_layout_pref = static_cast<uint8_t>(g_vf_bindings.layout);
            for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
                auto& vv = g_vf.vehicles[i];
                if (vv.active && vv.blueprint_idx < g_vf.blueprint_count
                    && g_vf.blueprints[vv.blueprint_idx].meta.has_cap(dt_vf::kCapExcavation)) {
                    vv.op.layout = g_vf_bindings.layout;
                }
            }
            mark_sfx_config_changed();
        }
    }
    auto orig = reinterpret_cast<ControlsScrollEndFn>(g_orig_controls_scroll_end);
    if (orig) orig(text_str);
}

int32_t WIN_ABI hook_controls_auto_showing(void* world) {
    auto orig = reinterpret_cast<ControlsAutoShowingFn>(g_orig_controls_auto_showing);
    const int32_t stock_ret = orig ? orig(world) : DT_CONTROLS_UI_SHOWING_EVERYTHING;
    return g_vf_ctrl_ui.on_auto_showing(g_local_driving_vf_builtin, stock_ret, g_controls_ui_svc);
}

void WIN_ABI hook_controls_reset_confirm(void* bindings_mgr) {
    auto orig = reinterpret_cast<ControlsResetConfirmFn>(g_orig_controls_reset_confirm);
    if (orig) orig(bindings_mgr);
    g_vf_ctrl_ui.capture.cancel();
    g_sfx_config.request_reset();
    service_sfx_config();
}

template <size_t Site>
void WIN_ABI hook_imgui_render() {
    ++g_ui_frame_seq;
    service_sfx_config();
    if (g_vf_ctrl_ui.capture.active) {
        if (!g_sfx_config.ready() || g_ui_frame_seq > g_controls_panel_frame + 2u) {
            g_vf_ctrl_ui.capture.cancel();
        } else {
            const dt_vf::GamepadRawState cpad = poll_sdl_gamepad();
            if (dt_vf::vf_process_gamepad_capture(g_vf_ctrl_ui, g_vf_bindings, cpad) == dt_vf::VfCaptureResult::Bound) {
                mark_sfx_config_changed();
            }
        }
    }
    if (Site != 1u && g_active_world != nullptr) {
        // Sites 0/2/3 run on Title/Main Menu -> clean session reset (Host/SP saves only!)
        // The gameplay World and its Jolt PhysicsSystem are already destroyed here.
        if (g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
            save_sidecar_to_disk(g_active_site_hash);
        }
        reset_world_session_dead();
    }
    if (Site == 1u && g_active_world != nullptr) {
        draw_vf_hud();
        // Only open floating fallback drawer when ShopUI hook is unavailable or user explicitly toggled it.
        const bool shop_hook_absent = (g_build->shop_end_child_site == 0u);
        if (g_forward_station_open_frame && !g_shop_injected_this_frame && (shop_hook_absent || g_fs_drawer_manual)) {
            draw_forward_station_window();
        }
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
        // Persist active Host/SP vehicles before session shutdown clears them, and clear
        // g_active_site_hash so the subsequent Main Menu render does not overwrite the sidecar empty.
        if (g_active_world != nullptr && g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
            save_sidecar_to_disk(g_active_site_hash);
            g_active_site_hash = 0u;
        }
        if (g_local_driving_vf_builtin) {
            remove_seated_walker_step_guard(g_current_local_avatar);
            if (world && world == g_active_world && g_jolt_set_active && g_local_avatar_jolt_id != 0xFFFFFFFFu) {
                void* physics = world_physics(world);
                if (physics) g_jolt_set_active(physics, g_local_avatar_jolt_id, 1u);
            }
            g_local_driving_vf_builtin = false;
            g_in_local_vf_avatar_step = false;
        }
        g_active_net = nullptr;
        g_mp_sync_requested = false;
    }
    const bool live_world = (world != nullptr && world == g_active_world);
    g_vf.on_player_disconnected_or_reset(slot, live_world);
    auto orig = reinterpret_cast<ClearHoldFn>(g_orig_clear_hold[Site]);
    if (orig) orig(world, slot);
}

int32_t WIN_ABI hook_forward_station_ui(void* ui_res, void* world, void* shop_state, uint8_t just_opened) {
    // The Staging 3 wrapper forwards all four arguments to ShopUI::draw.
    if (ui_res) {
        void* dev = *reinterpret_cast<void* const*>(ui_res);
        if (dev) g_ui_gpu_device = dev;
    }
    g_shop_state_ptr = shop_state;
    g_forward_station_open_frame = true;
    auto orig = reinterpret_cast<ForwardStationFn>(g_orig_forward_station);
    return orig ? orig(ui_res, world, shop_state, just_opened) : 0;
}

enum class StationSection { None, Vehicles, OwnedAttachments, ShopAttachments, Machines, Paint };

StationSection station_section(const VehicleFrameworkBuildTable& build, const uint8_t* state) {
    // Staging 3 moves the shop and paint flags together, but leaves the dispatch tab at +4.
    // Public 27535554 and later expose the ON SITE tab independently of the dispatch tab.
    const auto* mode = state + build.off_shop_mode;
    if (mode[0x50u]) return StationSection::Paint;
    if (!mode[0]) {
        if (build.off_shop_on_site != 0u && state[build.off_shop_on_site] != 0u) {
            return StationSection::None;
        }
        if (state[4] == 0u) return StationSection::Vehicles;
        if (state[4] == 1u) return StationSection::OwnedAttachments;
    } else {
        if (mode[1] == 0u) return StationSection::ShopAttachments;
        if (mode[1] == 1u) return StationSection::Machines;
    }
    return StationSection::None;
}

void WIN_ABI hook_shop_end_child() {
    if (g_forward_station_open_frame && g_shop_state_ptr && g_active_world != nullptr
        && g_ui_header && g_ui_available && g_ui_font_size
        && g_ui_draw_label && g_ui_paper_button && g_ui_same_line && g_ui_cursor && g_ui_set_cursor) {
        g_shop_injected_this_frame = true;
        const float unit = g_ui_font_size();
        const float width = g_ui_available().x;
        switch (station_section(*g_build, static_cast<const uint8_t*>(g_shop_state_ptr))) {
            case StationSection::Vehicles: draw_trailer_vehicles_section(width, unit); break;
            case StationSection::OwnedAttachments: draw_trailer_owned_attachments_section(width, unit); break;
            case StationSection::ShopAttachments: draw_trailer_shop_attachments_section(width, unit); break;
            case StationSection::Machines: draw_trailer_shop_machines_section(width, unit); break;
            case StationSection::Paint: draw_trailer_paint_section(width, unit); break;
            case StationSection::None: break;
        }
    }
    auto orig = reinterpret_cast<UiEndChildFn>(g_orig_shop_end_child);
    if (orig) orig();
}

template <size_t Site>
void WIN_ABI hook_net_recv_dispatch_call(uint8_t* net, uint8_t* world, uint8_t* peer, const StdVecU8* pkt) {
    g_active_net = net;
    if (peer && pkt) {
        const uint8_t* pkt_raw = nullptr;
        size_t len = 0u;
        if (resolve_raw_vec_bytes(
                reinterpret_cast<uintptr_t>(pkt->begin),
                reinterpret_cast<uintptr_t>(pkt->end),
                1u, 1024u * 1024u, g_build->vec_size_abi, pkt_raw, len)
            && pkt_raw && len > 0u) {
            const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);
            if (g_vf.handle_net_packet(slot, pkt_raw, len)) {
                preload_active_vehicles_assets();
                return; // Consumed 0xF3..0xF7 cleanly; never touches stock or 16p mod!
            }
        }
    }
    auto orig = reinterpret_cast<NetRecvDispatchFn>(g_orig_net_recv[Site]);
    if (orig) orig(net, world, peer, pkt);
}

void release_ui_card_textures(void* dev) {
    for (uint32_t i = 0u; i < dt_vf::kMaxBlueprints; ++i) {
        if (g_card_tex[i].tex && g_vf_renderer.gpu.release_texture) {
            void* owner_dev = g_card_tex[i].dev ? g_card_tex[i].dev : dev;
            if (owner_dev && (!dev || owner_dev == dev)) {
                g_vf_renderer.gpu.release_texture(owner_dev, g_card_tex[i].tex);
            }
        }
        g_card_tex[i] = UiCardTexSlot{};
    }
    if (!dev || g_ui_gpu_device == dev) g_ui_gpu_device = nullptr;
}

void WIN_ABI hook_destroy_gpu_device(void* dev) {
    if (g_active_world && g_vf.local_player_slot == 0 && g_active_site_hash != 0u) {
        save_sidecar_to_disk(g_active_site_hash);
    }
    g_vf_engine_pool.stop_all_voices();
    shutdown_vf_asset_worker();
    free_vf_eng_owned_allocs();
    release_ui_card_textures(dev);
    g_vf_renderer.release_gpu_resources(dev);
    if (g_sfx_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_sfx_audio_stream);
        g_sfx_audio_stream = nullptr;
    }
    close_sdl_gamepad();
    g_audio_open_retry_cd = 0u;
    g_audio_last_l = 0;
    g_audio_last_r = 0;
    reset_world_session_dead();
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_gpu);
    if (orig) orig(dev);
}

uint32_t count_valid_blueprints() {
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (g_vf.blueprints[i].valid) ++n;
    }
    return n;
}

bool ensure_valid_selected_bp() {
    if (g_selected_bp_ui < g_vf.blueprint_count && g_vf.blueprints[g_selected_bp_ui].valid) return true;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (g_vf.blueprints[i].valid) {
            g_selected_bp_ui = i;
            g_selected_paint_area_ui = 0u;
            g_selected_inst_ordinal = 0u;
            return true;
        }
    }
    return false;
}

void step_valid_selected_bp(int delta) {
    if (g_vf.blueprint_count == 0u) return;
    for (uint32_t step = 0u; step < g_vf.blueprint_count; ++step) {
        g_selected_bp_ui = (g_selected_bp_ui + g_vf.blueprint_count + static_cast<uint32_t>(delta > 0 ? 1 : -1)) % g_vf.blueprint_count;
        if (g_vf.blueprints[g_selected_bp_ui].valid) {
            g_selected_paint_area_ui = 0u;
            g_selected_inst_ordinal = 0u;
            return;
        }
    }
}

void draw_inline_color_swatch(float r, float g, float b, float box_sz) {
    if (!g_ui_cursor) return;
    const UiVec2 p = g_ui_cursor();
    if (g_ui_get_win_drawlist && g_ui_add_rect_filled && g_ui_add_rect) {
        void* dl = g_ui_get_win_drawlist();
        if (dl) {
            const uint8_t r8 = dt_vf::float_to_u8_color(r);
            const uint8_t g8 = dt_vf::float_to_u8_color(g);
            const uint8_t b8 = dt_vf::float_to_u8_color(b);
            g_ui_add_rect_filled(dl, {p.x, p.y + 2.0f}, {p.x + box_sz, p.y + 2.0f + box_sz}, ui_abgr(r8, g8, b8, 255u), 3.0f, 0);
            g_ui_add_rect(dl, {p.x, p.y + 2.0f}, {p.x + box_sz, p.y + 2.0f + box_sz}, ui_abgr(36, 32, 28, 240u), 3.0f, 1.2f, 0);
        }
    }
    if (g_ui_dummy) g_ui_dummy({box_sz + 4.0f, box_sz + 4.0f});
}

// ============================================================================
// Native Forward Station Trailer Board & Shop Sections (Inside "magnets" Child)
// ============================================================================

void build_sibling_mod_dir(const char* sibling_slug, char* out, size_t cap) {
    out[0] = '\0';
    if (!g_api || !g_api->mod_dir || !g_api->mod_dir[0] || !sibling_slug || !sibling_slug[0]) return;
    dt_vf::cstr_copy(out, cap, g_api->mod_dir);
    size_t len = 0u;
    while (out[len]) ++len;
    while (len > 0u && (out[len - 1u] == '\\' || out[len - 1u] == '/')) --len;
    out[len] = '\0';
    size_t sep = len;
    while (sep > 0u && out[sep - 1u] != '\\' && out[sep - 1u] != '/') --sep;
    if (sep == 0u) { out[0] = '\0'; return; }
    out[sep] = '\0';
    cstr_append(out, cap, sibling_slug);
}

const UiCardTexSlot* get_or_load_card_texture(uint32_t bp_idx) {
    if (bp_idx >= g_vf.blueprint_count || bp_idx >= dt_vf::kMaxBlueprints) return nullptr;
    void* dev = g_ui_gpu_device ? g_ui_gpu_device : g_vf_renderer.device;
    if (!dev) return nullptr;

    const auto& bp = g_vf.blueprints[bp_idx];
    auto& slot = g_card_tex[bp_idx];
    if (slot.tex && slot.dev == dev && slot.bp_hash == bp.id_hash) return &slot;
    if (slot.dev && slot.dev != dev) {
        if (slot.tex && g_vf_renderer.gpu.release_texture) g_vf_renderer.gpu.release_texture(slot.dev, slot.tex);
        slot = UiCardTexSlot{};
    }
    if (slot.attempted && slot.bp_hash == bp.id_hash) return nullptr;

    slot.bp_hash = bp.id_hash;
    slot.attempted = true;

    size_t png_sz = 0u;
    void* png_buf = nullptr;
    constexpr size_t kWCap = sizeof(g_card_wpath_tmp) / sizeof(g_card_wpath_tmp[0]);

    // 1. Primary: registered vehicle pack directory (<pack_dir>\media\card.png)
    const char* pack_dir = g_vf.get_blueprint_pack_dir(bp_idx);
    if (pack_dir && pack_dir[0] != '\0') {
        png_buf = win32_read_file_from_dir(pack_dir, "media/card.png", &png_sz,
                                           g_card_path_tmp, sizeof(g_card_path_tmp),
                                           g_card_wpath_tmp, kWCap);
    }
    // 2. Fallback: sibling mod folder driven by bp.meta.pack_slug (e.g., qh400-helicopter / s70-skidsteer)
    if (!png_buf && bp.meta.pack_slug[0] != '\0') {
        build_sibling_mod_dir(bp.meta.pack_slug, g_card_dir_tmp, sizeof(g_card_dir_tmp));
        if (g_card_dir_tmp[0] != '\0') {
            png_buf = win32_read_file_from_dir(g_card_dir_tmp, "media/card.png", &png_sz,
                                               g_card_path_tmp, sizeof(g_card_path_tmp),
                                               g_card_wpath_tmp, kWCap);
        }
    }
    if (!png_buf || png_sz == 0u) return nullptr;

    dt_vf::PngImageInfo info{};
    void* tex = nullptr;
    if (dt_vf::parse_png_header(static_cast<const uint8_t*>(png_buf), png_sz, info)) {
        const size_t need = dt_vf::png_decode_required_bytes(info);
        void* rgba_mem = VirtualAlloc(nullptr, need, 0x3000u, 0x04u);
        if (rgba_mem) {
            if (dt_vf::decode_png_rgba8(static_cast<const uint8_t*>(png_buf), png_sz,
                                        static_cast<uint8_t*>(rgba_mem), need,
                                        g_png_scratch, info)) {
                tex = g_vf_renderer.upload_rgba8_ui_texture(dev, static_cast<const uint8_t*>(rgba_mem),
                                                            info.width, info.height);
            }
            VirtualFree(rgba_mem, 0, 0x8000u);
        }
    }
    win32_free_asset_file(png_buf, nullptr);

    if (tex) {
        slot.tex = tex;
        slot.dev = dev;
        slot.width = info.width;
        slot.height = info.height;
        return &slot;
    }
    return nullptr;
}

void fit_card_title_text(const char* src, float max_w, char* out, size_t cap) {
    dt_vf::cstr_copy(out, cap, src ? src : "");
    if (!g_ui_calc_text_size || max_w <= 20.0f) return;
    if (g_ui_calc_text_size(out, nullptr, true, -1.0f).x <= max_w) return;
    size_t len = 0u;
    while (out[len]) ++len;
    while (len > 4u) {
        --len;
        out[len] = '\0';
        if (len + 3u < cap) {
            out[len] = '.'; out[len + 1u] = '.'; out[len + 2u] = '.'; out[len + 3u] = '\0';
            if (g_ui_calc_text_size(out, nullptr, true, -1.0f).x <= max_w) return;
            out[len] = '\0';
        }
    }
}

const char* short_card_title(const dt_vf::VehicleBlueprint& bp) {
    if (bp.meta.short_title[0] != '\0') return bp.meta.short_title;
    return bp.display_name[0] ? bp.display_name : bp.id;
}

struct VehicleCardAction {
    bool card_clicked = false;
    bool recall_clicked = false;
};

/* Render one Dirt Town vanilla-matched visual vehicle card (isometric sandy-pad image + footer checkbox/title). */
VehicleCardAction draw_vanilla_style_vehicle_card(
    void* dl, uint32_t bp_idx, const char* title,
    float x0, float y0, float card_w, float img_h, float foot_h, float unit,
    bool checked, bool show_recall_pill, const char* price_badge) {
    VehicleCardAction act{};
    const float card_h = img_h + foot_h;
    const float x1 = x0 + card_w;
    const float y1 = y0 + card_h;
    const float rounding = dt_vf::clampf(unit * 0.35f, 4.0f, 9.0f);

    // Non-overlapping ImGui hitboxes: when show_recall_pill is true, split top-right Recall pill cleanly from main card!
    const float pill_pad = dt_vf::clampf(unit * 0.24f, 4.0f, 8.0f);
    const float pill_w = dt_vf::clampf(unit * 3.65f, 52.0f, card_w * 0.36f);
    const float pill_h = dt_vf::clampf(unit * 1.05f, 18.0f, img_h * 0.32f);
    const float pill_x0 = x1 - pill_w - pill_pad;
    const float pill_y0 = y0 + pill_pad;
    const float pill_x1 = x1 - pill_pad;
    const float pill_y1 = pill_y0 + pill_h;

    bool card_hov = false;
    bool recall_hov = false;
    if (g_ui_invisible_button && g_ui_is_item_hovered) {
        if (show_recall_pill) {
            // Top-left strip left of Recall pill
            g_ui_set_cursor({x0, y0});
            g_card_id_tmp[0] = '\0';
            cstr_append(g_card_id_tmp, sizeof(g_card_id_tmp), "##vf_c_a_");
            append_u32(g_card_id_tmp, sizeof(g_card_id_tmp), bp_idx);
            if (g_ui_invisible_button(g_card_id_tmp, {dt_vf::maxf(8.0f, pill_x0 - x0), pill_y1 - y0}, 0)) act.card_clicked = true;
            if (g_ui_is_item_hovered(0)) card_hov = true;

            // Top-right Recall pill
            g_ui_set_cursor({pill_x0, pill_y0});
            g_card_id_tmp[0] = '\0';
            cstr_append(g_card_id_tmp, sizeof(g_card_id_tmp), "##vf_c_r_");
            append_u32(g_card_id_tmp, sizeof(g_card_id_tmp), bp_idx);
            if (g_ui_invisible_button(g_card_id_tmp, {pill_w, pill_h}, 0)) act.recall_clicked = true;
            if (g_ui_is_item_hovered(0)) recall_hov = true;

            // Main body below Recall pill (image + footer)
            g_ui_set_cursor({x0, pill_y1});
            g_card_id_tmp[0] = '\0';
            cstr_append(g_card_id_tmp, sizeof(g_card_id_tmp), "##vf_c_b_");
            append_u32(g_card_id_tmp, sizeof(g_card_id_tmp), bp_idx);
            if (g_ui_invisible_button(g_card_id_tmp, {card_w, dt_vf::maxf(8.0f, y1 - pill_y1)}, 0)) act.card_clicked = true;
            if (g_ui_is_item_hovered(0)) card_hov = true;
        } else {
            g_ui_set_cursor({x0, y0});
            g_card_id_tmp[0] = '\0';
            cstr_append(g_card_id_tmp, sizeof(g_card_id_tmp), "##vf_c_");
            append_u32(g_card_id_tmp, sizeof(g_card_id_tmp), bp_idx);
            if (g_ui_invisible_button(g_card_id_tmp, {card_w, card_h}, 0)) act.card_clicked = true;
            if (g_ui_is_item_hovered(0)) card_hov = true;
        }
    }

    if (!dl || !g_ui_add_rect_filled || !g_ui_add_rect || !g_ui_add_text) return act;

    // 1. Soft drop shadow + crisp white card body (exact Dirt Town Forward Station colors)
    g_ui_add_rect_filled(dl, {x0, y0 + 2.5f}, {x1, y1 + 3.0f}, 0x2D000000u, rounding, 0);
    g_ui_add_rect_filled(dl, {x0, y0}, {x1, y1}, 0xFFFFFFFFu, rounding, 0);

    // 2. Top isometric sandy-pad preview image (rounded top corners = ImDrawFlags_RoundCornersTop 0x30)
    const UiCardTexSlot* ctex = get_or_load_card_texture(bp_idx);
    if (ctex && ctex->tex && ctex->width > 0u && ctex->height > 0u && g_ui_add_image_rounded) {
        const float img_aspect = static_cast<float>(ctex->width) / static_cast<float>(ctex->height);
        const float box_aspect = card_w / dt_vf::maxf(img_h, 1.0f);
        UiVec2 uv0{0.0f, 0.0f}, uv1{1.0f, 1.0f};
        if (img_aspect > box_aspect) {
            const float keep = box_aspect / img_aspect;
            uv0.x = (1.0f - keep) * 0.5f;
            uv1.x = 1.0f - uv0.x;
        } else {
            const float keep = img_aspect / box_aspect;
            uv0.y = (1.0f - keep) * 0.5f;
            uv1.y = 1.0f - uv0.y;
        }
        const UiTextureRef ref{nullptr, ctex->tex};
        g_ui_add_image_rounded(dl, &ref, {x0, y0}, {x1, y0 + img_h}, uv0, uv1, 0xFFFFFFFFu, rounding, 0x30);
    } else {
        // Sandy fallback tile (#D6CBA0) if pack has no media/card.png yet
        g_ui_add_rect_filled(dl, {x0, y0}, {x1, y0 + img_h}, ui_abgr(214, 203, 160, 255), rounding, 0x30);
    }

    // 3. Subtle terracotta hover highlight across footer/card (exact vanilla 0x1E1E64E8!)
    if (card_hov) {
        g_ui_add_rect_filled(dl, {x0, y0 + img_h}, {x1, y1}, 0x1E1E64E8u, rounding, 0xC0 /* RoundCornersBottom */);
        g_ui_add_rect(dl, {x0, y0}, {x1, y1}, 0x881E64E8u, rounding, 1.5f, 0);
    }

    // 4. Optional top-right Recall pill (on spawned cards) or Price badge (on shop cards)
    if (show_recall_pill) {
        const uint32_t pill_bg = recall_hov ? ui_abgr(214, 86, 26, 240) : ui_abgr(244, 238, 224, 226);
        const uint32_t pill_bd = recall_hov ? ui_abgr(120, 38, 12, 255) : ui_abgr(52, 46, 38, 210);
        const uint32_t pill_tx = recall_hov ? ui_abgr(255, 252, 246, 255) : ui_abgr(34, 30, 26, 255);
        g_ui_add_rect_filled(dl, {pill_x0, pill_y0}, {pill_x1, pill_y1}, pill_bg, 3.0f, 0);
        g_ui_add_rect(dl, {pill_x0, pill_y0}, {pill_x1, pill_y1}, pill_bd, 3.0f, 1.2f, 0);
        const UiVec2 rsz = g_ui_calc_text_size ? g_ui_calc_text_size("RECALL", nullptr, true, -1.0f) : UiVec2{46.0f, unit};
        g_ui_add_text(dl, {pill_x0 + (pill_w - rsz.x) * 0.5f, pill_y0 + (pill_h - rsz.y) * 0.5f}, pill_tx, "RECALL", nullptr);
    } else if (price_badge && price_badge[0] != '\0') {
        const UiVec2 bsz = g_ui_calc_text_size ? g_ui_calc_text_size(price_badge, nullptr, true, -1.0f) : UiVec2{54.0f, unit};
        const float bw = bsz.x + unit * 0.7f;
        const float bh = bsz.y + unit * 0.35f;
        const float bx0 = x1 - bw - pill_pad;
        const float by0 = y0 + pill_pad;
        g_ui_add_rect_filled(dl, {bx0, by0}, {bx0 + bw, by0 + bh}, ui_abgr(244, 238, 224, 235), 3.0f, 0);
        g_ui_add_rect(dl, {bx0, by0}, {bx0 + bw, by0 + bh}, ui_abgr(52, 46, 38, 220), 3.0f, 1.2f, 0);
        g_ui_add_text(dl, {bx0 + (bw - bsz.x) * 0.5f, by0 + (bh - bsz.y) * 0.5f}, ui_abgr(34, 30, 26, 255), price_badge, nullptr);
    }

    // 5. Vanilla footer bar: square checkbox + bold rust-red checkmark (0xFF124AB8) + dark vehicle name
    const float pad_x = dt_vf::clampf(unit * 0.48f, 7.0f, 14.0f);
    const float cb = dt_vf::clampf(unit * 0.72f, 11.0f, 18.0f);
    const float cb_x = x0 + pad_x;
    const float cb_y = y0 + img_h + (foot_h - cb) * 0.5f;
    g_ui_add_rect(dl, {cb_x, cb_y}, {cb_x + cb, cb_y + cb}, ui_abgr(44, 38, 34, 240), 1.0f, 1.8f, 0);
    if (checked && g_ui_add_line) {
        constexpr uint32_t kVanillaCheckCol = 0xFF124AB8u; // Exact vanilla rust-red checkmark
        const float lw = dt_vf::clampf(unit * 0.14f, 2.1f, 3.2f);
        g_ui_add_line(dl, {cb_x + cb * 0.16f, cb_y + cb * 0.50f},
                          {cb_x + cb * 0.44f, cb_y + cb * 0.84f}, kVanillaCheckCol, lw);
        g_ui_add_line(dl, {cb_x + cb * 0.41f, cb_y + cb * 0.84f},
                          {cb_x + cb * 1.18f, cb_y - cb * 0.18f}, kVanillaCheckCol, lw);
    }

    const float tx = cb_x + cb + pad_x * 0.78f;
    const float avail_tw = dt_vf::maxf(24.0f, (x1 - pad_x * 0.65f) - tx);
    fit_card_title_text(title, avail_tw, g_card_title_tmp, sizeof(g_card_title_tmp));
    const float ty = y0 + img_h + (foot_h - unit) * 0.5f;
    g_ui_add_text(dl, {tx, ty}, ui_abgr(34, 30, 26, 255), g_card_title_tmp, nullptr);

    return act;
}

/* Return local avatar world position as spawn/recall origin (falling back to camera pos)
 * so find_safe_spawn_pad's clearance ring keeps freshly spawned dynamic vehicles safely clear of the player! */
dt_vf::Vec3d local_spawn_pad_origin() {
    if (g_active_world && g_build && g_build->off_avatar_pos != 0u) {
        void* av = find_local_avatar(g_active_world);
        if (dt_vf::is_aligned_user_ptr(av)) {
            const auto* p = reinterpret_cast<const double*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_pos);
            if (dt_vf::isfinite_d(p[0]) && dt_vf::isfinite_d(p[1]) && dt_vf::isfinite_d(p[2])) {
                return {p[0], p[1], p[2]};
            }
        }
    }
    return g_last_cam_pos;
}

void draw_trailer_vehicles_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t shown = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (g_vf.blueprint_shows_in_trailer_vehicles(pslot, i)) ++shown;
    }
    if (shown == 0u) return;

    g_ui_header("CUSTOM VEHICLES", width, "Click a vehicle card to deploy or stow it; click RECALL on active vehicles to summon them nearby.", 0u, unit * 0.85f, 4u);

    // Fallback to paper rows only if ImDrawList/InvisibleButton pointers are unavailable
    void* dl = g_ui_get_win_drawlist ? g_ui_get_win_drawlist() : nullptr;
    if (!dl || !g_ui_add_rect_filled || !g_ui_add_rect || !g_ui_add_text || !g_ui_invisible_button || !g_ui_is_item_hovered) {
        const float row_h = unit * 2.05f;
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
                    preload_blueprint_assets_idx(i);
                    const uint32_t uid = g_vf.spawn_vehicle_at_safe_pad(
                        pslot, bp.id, local_spawn_pad_origin(), g_last_cam_yaw,
                        live_terrain_cb, live_water_cb, g_active_world, true);
                    if (uid != 0u && pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                }
            } else {
                const uint32_t uid = g_vf.vehicles[active_slot].instance_uid;
                g_ui_btn[0] = '\0';
                cstr_append(g_ui_btn, sizeof(g_ui_btn), "Despawn###vf_tv_dsp_");
                append_u32(g_ui_btn, sizeof(g_ui_btn), i);
                if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)) {
                    if (g_vf.stow_vehicle(uid, pslot)) {
                        if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                    } else {
                        set_toast("Clear all seats before stowing the vehicle");
                    }
                }
            }
            g_ui_set_cursor({row_origin.x, row_origin.y + row_h});
        }
        return;
    }

    // Exact 4-column vanilla Dirt Town card grid matching Forward Station VEHICLES layout (2.4:1 image + 32px footer)
    const uint32_t cols = (width >= unit * 24.0f) ? 4u : 2u;
    const float gap_x = dt_vf::clampf(unit * 0.72f, 10.0f, 22.0f);
    const float gap_y = dt_vf::clampf(unit * 0.76f, 10.0f, 24.0f);
    const float card_w = (width - gap_x * static_cast<float>(cols - 1u)) / static_cast<float>(cols);
    const float img_h = card_w * 0.415f;
    const float foot_h = dt_vf::clampf(unit * 1.78f, 28.0f, 44.0f);
    const float card_h = img_h + foot_h;

    const UiVec2 grid_origin = g_ui_cursor();
    uint32_t card_ord = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (!g_vf.blueprint_shows_in_trailer_vehicles(pslot, i)) continue;
        const auto& bp = g_vf.blueprints[i];
        const int32_t active_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, i);
        const uint32_t col = card_ord % cols;
        const uint32_t row = card_ord / cols;
        const float cx = grid_origin.x + static_cast<float>(col) * (card_w + gap_x);
        const float cy = grid_origin.y + static_cast<float>(row) * (card_h + gap_y);

        const auto act = draw_vanilla_style_vehicle_card(
            dl, i, short_card_title(bp), cx, cy, card_w, img_h, foot_h, unit,
            active_slot >= 0, active_slot >= 0, nullptr);

        if (act.recall_clicked && active_slot >= 0) {
            const uint32_t uid = g_vf.vehicles[active_slot].instance_uid;
            if (g_vf.respawn_vehicle_at_safe_pad(
                    uid, pslot, local_spawn_pad_origin(), g_last_cam_yaw,
                    live_terrain_cb, live_water_cb, g_active_world, true)) {
                if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                set_toast("Recalled custom vehicle to site pad");
            } else {
                set_toast("Cannot recall (exit vehicle or clear pad)");
            }
        } else if (act.card_clicked) {
            if (active_slot < 0) {
                if (g_vf.count_player_vehicles(pslot) >= dt_vf::kMaxVehiclesPerPlayer) {
                    set_toast("Vehicle quota reached (2/2) - Stow one first");
                } else {
                    preload_blueprint_assets_idx(i);
                    const uint32_t uid = g_vf.spawn_vehicle_at_safe_pad(
                        pslot, bp.id, local_spawn_pad_origin(), g_last_cam_yaw,
                        live_terrain_cb, live_water_cb, g_active_world, true);
                    if (uid != 0u) {
                        if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                    } else {
                        set_toast("No clear flat/dry spawn pad nearby");
                    }
                }
            } else {
                const uint32_t uid = g_vf.vehicles[active_slot].instance_uid;
                if (g_vf.stow_vehicle(uid, pslot)) {
                    if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                } else {
                    set_toast("Clear all seats before stowing the vehicle");
                }
            }
        }
        ++card_ord;
    }

    const uint32_t rows = (card_ord + cols - 1u) / cols;
    g_ui_set_cursor({grid_origin.x, grid_origin.y + static_cast<float>(rows) * (card_h + gap_y)});
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.4f});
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

    const UiVec2 list_origin = g_ui_cursor();
    float row_y = list_origin.y;
    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (!g_vf.attachment_shows_in_trailer_board(pslot, a)) continue;
        const auto& att = g_vf.attachments[a];
        const int32_t carrier_bp = g_vf.find_blueprint_by_hash(att.carrier_blueprint_hash);
        if (carrier_bp < 0) continue;
        const int32_t carrier_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, static_cast<uint32_t>(carrier_bp));
        const bool fitted = (carrier_slot >= 0 && att.modular_group >= 1u && att.modular_group <= 7u
            && (g_vf.vehicles[carrier_slot].pose.module_mask & static_cast<uint8_t>(1u << att.modular_group)) != 0u);
        g_ui_set_cursor({list_origin.x, row_y});

        if (fitted) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Fitted###vf_ta_fit_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 1u, 0.85f, nullptr);
        } else if (carrier_slot >= 0) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Equip###vf_ta_eq_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)) {
                const uint32_t uid = g_vf.vehicles[carrier_slot].instance_uid;
                if (g_vf.equip_attachment(pslot, uid, att.id, true, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "At Depot###vf_ta_dep_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr);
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
        const float lx = dt_vf::maxf(lbl.x, list_origin.x + unit * 6.5f);
        fit_card_title_text(g_ui_tmp, dt_vf::maxf(120.0f, (list_origin.x + width) - lx - 6.0f),
                            g_card_title_tmp, sizeof(g_card_title_tmp));
        g_ui_draw_label(2, {lx, row_y + unit * 0.28f}, g_card_title_tmp, 0.0f, 0);
        row_y += row_h;
        g_ui_set_cursor({list_origin.x, row_y});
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

    double* credits_ptr = world_credits_ptr(g_active_world);
    const double cur_credits = (credits_ptr && dt_vf::isfinite_d(*credits_ptr)) ? *credits_ptr : 0.0;

    const UiVec2 list_origin = g_ui_cursor();
    float row_y = list_origin.y;
    for (uint32_t a = 0u; a < g_vf.attachment_count; ++a) {
        if (!g_vf.attachment_shows_in_shop_attachments(a)) continue;
        const auto& att = g_vf.attachments[a];
        const int32_t carrier_bp = g_vf.find_blueprint_by_hash(att.carrier_blueprint_hash);
        if (carrier_bp < 0) continue;
        const bool owned = g_vf.player_owns_attachment(pslot, a);
        const int32_t carrier_slot = g_vf.find_player_active_vehicle_for_blueprint(pslot, static_cast<uint32_t>(carrier_bp));
        const bool fitted = (carrier_slot >= 0 && att.modular_group >= 1u && att.modular_group <= 7u
            && (g_vf.vehicles[carrier_slot].pose.module_mask & static_cast<uint8_t>(1u << att.modular_group)) != 0u);
        g_ui_set_cursor({list_origin.x, row_y});

        if (!owned) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Buy (");
            append_credits_u32(g_ui_btn, sizeof(g_ui_btn), att.price_credits);
            cstr_append(g_ui_btn, sizeof(g_ui_btn), ")###vf_sa_buy_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)
                && dt_vf::isfinite_d(*credits_ptr)) {
                double local_cr = *credits_ptr;
                bool sent_host = false;
                const auto res = g_vf.request_buy_attachment(pslot, att.id, local_cr, &sent_host);
                if (sent_host) {
                    set_toast("Requested purchase from host...");
                } else if (res.status == dt_vf::PurchaseStatus::Ok) {
                    *credits_ptr = local_cr;
                    if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                    set_toast("Custom attachment purchased!");
                } else if (res.status == dt_vf::PurchaseStatus::InsufficientCredits) {
                    set_toast("Not enough money");
                }
            }
        } else if (carrier_slot >= 0 && !fitted) {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "Equip###vf_sa_eq_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            if (g_ui_paper_button(g_ui_btn, 0u, 0u, 0.85f, nullptr)) {
                const uint32_t uid = g_vf.vehicles[carrier_slot].instance_uid;
                if (g_vf.equip_attachment(pslot, uid, att.id, true, true) && pslot == 0) {
                    save_sidecar_to_disk(g_active_site_hash);
                }
            }
        } else {
            g_ui_btn[0] = '\0';
            cstr_append(g_ui_btn, sizeof(g_ui_btn), fitted ? "Fitted###vf_sa_fit_" : "Yours###vf_sa_own_");
            append_u32(g_ui_btn, sizeof(g_ui_btn), a);
            g_ui_paper_button(g_ui_btn, 0u, 1u, 0.85f, nullptr);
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
        const float lx = dt_vf::maxf(lbl.x, list_origin.x + unit * 6.5f);
        fit_card_title_text(g_ui_tmp, dt_vf::maxf(120.0f, (list_origin.x + width) - lx - 6.0f),
                            g_card_title_tmp, sizeof(g_card_title_tmp));
        g_ui_draw_label(2, {lx, row_y + unit * 0.28f}, g_card_title_tmp, 0.0f, 0);
        row_y += row_h;
        g_ui_set_cursor({list_origin.x, row_y});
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

    g_ui_header("CUSTOM MACHINES", width, "Buy shop-locked custom vehicles once; deploy them from Vehicles.", 0u, unit * 0.85f, 4u);

    double* credits_ptr = world_credits_ptr(g_active_world);
    void* dl = g_ui_get_win_drawlist ? g_ui_get_win_drawlist() : nullptr;
    if (!dl || !g_ui_add_rect_filled || !g_ui_add_rect || !g_ui_add_text || !g_ui_invisible_button || !g_ui_is_item_hovered) {
        return;
    }

    const uint32_t cols = (width >= unit * 24.0f) ? 4u : 2u;
    const float gap_x = dt_vf::clampf(unit * 0.72f, 10.0f, 22.0f);
    const float gap_y = dt_vf::clampf(unit * 0.76f, 10.0f, 24.0f);
    const float card_w = (width - gap_x * static_cast<float>(cols - 1u)) / static_cast<float>(cols);
    const float img_h = card_w * 0.415f;
    const float foot_h = dt_vf::clampf(unit * 1.78f, 28.0f, 44.0f);
    const float card_h = img_h + foot_h;

    const UiVec2 grid_origin = g_ui_cursor();
    uint32_t card_ord = 0u;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (!g_vf.blueprint_shows_in_shop_machines(i)) continue;
        const auto& bp = g_vf.blueprints[i];
        const bool owned = g_vf.player_owns_blueprint(pslot, i);
        const uint32_t col = card_ord % cols;
        const uint32_t row = card_ord / cols;
        const float cx = grid_origin.x + static_cast<float>(col) * (card_w + gap_x);
        const float cy = grid_origin.y + static_cast<float>(row) * (card_h + gap_y);

        g_ui_btn[0] = '\0';
        if (owned) {
            cstr_append(g_ui_btn, sizeof(g_ui_btn), "OWNED");
        } else {
            append_credits_u32(g_ui_btn, sizeof(g_ui_btn), bp.price_credits);
        }
        const auto act = draw_vanilla_style_vehicle_card(
            dl, i, short_card_title(bp), cx, cy, card_w, img_h, foot_h, unit,
            owned, false, g_ui_btn);

        if (act.card_clicked && !owned && credits_ptr && dt_vf::isfinite_d(*credits_ptr)) {
            double local_cr = *credits_ptr;
            bool sent_host = false;
            const auto res = g_vf.request_buy_blueprint(pslot, bp.id, local_cr, &sent_host);
            if (sent_host) {
                set_toast("Requested purchase from host...");
            } else if (res.status == dt_vf::PurchaseStatus::Ok) {
                *credits_ptr = local_cr;
                if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                set_toast("Custom vehicle purchased!");
            } else if (res.status == dt_vf::PurchaseStatus::InsufficientCredits) {
                set_toast("Not enough money");
            }
        }
        ++card_ord;
    }

    const uint32_t rows = (card_ord + cols - 1u) / cols;
    g_ui_set_cursor({grid_origin.x, grid_origin.y + static_cast<float>(rows) * (card_h + gap_y)});
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.4f});
}

void try_buy_vehicle_paint(uint32_t uid, uint32_t area, DtVfColorRgb rgb, bool is_custom) {
    if (!g_active_world) return;
    const int32_t pslot = g_vf.local_player_slot;
    double* credits_ptr = world_credits_ptr(g_active_world);
    if (!credits_ptr) return;
    double cr = dt_vf::isfinite_d(*credits_ptr) ? *credits_ptr : 0.0;
    bool sent_host = false;
    if (g_vf.request_buy_paint(uid, area, rgb, is_custom, pslot, cr, &sent_host)) {
        if (sent_host) {
            set_toast("Requested paint from host...");
        } else {
            *credits_ptr = cr;
            if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
            set_toast(is_custom ? "Applied custom RGB paint!" : "Painted zone!");
        }
    } else {
        const int32_t vslot = g_vf.find_vehicle_slot_by_uid(uid);
        if (vslot < 0 || area >= g_vf.vehicles[vslot].paint.area_count) {
            set_toast("Select an available paint zone");
        } else if (pslot != 0 && pslot != g_vf.vehicles[vslot].auth.owner_slot) {
            set_toast("Only the owner or host can paint this vehicle");
        } else if (pslot != 0 && !g_vf.net_send_fn) {
            set_toast("Host connection unavailable");
        } else if (pslot != 0 || g_vf.vehicles[vslot].paint.quote_paint_cost(area, rgb, is_custom) == 0u) {
            set_toast("Zone is already that color");
        } else {
            set_toast(is_custom ? "Insufficient credits ($200 required)" : "Insufficient credits ($300 required)");
        }
    }
}

void try_reset_vehicle_paint(uint32_t uid, uint32_t area) {
    if (!g_active_world) return;
    const int32_t vslot = g_vf.find_vehicle_slot_by_uid(uid);
    if (vslot < 0) return;
    const auto& v = g_vf.vehicles[vslot];
    if (!v.active || v.blueprint_idx >= g_vf.blueprint_count) return;
    const auto& bp = g_vf.blueprints[v.blueprint_idx];
    if (area >= bp.paint.area_count) return;
    const int32_t pslot = g_vf.local_player_slot;
    if (g_vf.set_vehicle_paint(uid, area, bp.paint.areas[area].default_rgb, pslot, true)) {
        if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
        set_toast("Restored stock zone paint!");
    }
}

__attribute__((noinline))
void draw_trailer_paint_section(float width, float unit) {
    const int32_t pslot = g_vf.local_player_slot;
    uint32_t owned_slots[dt_vf::kMaxActiveVehicles]{};
    uint32_t owned_cnt = 0u;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (!v.active || v.auth.owner_slot != pslot || v.blueprint_idx >= g_vf.blueprint_count) continue;
        if (g_vf.blueprints[v.blueprint_idx].paint.area_count == 0u) continue;
        owned_slots[owned_cnt++] = i;
    }
    if (owned_cnt == 0u) return;

    g_ui_header("CUSTOM VEHICLE PAINT", width, "Select a deployed custom vehicle, zone, and color swatch.", 0u, unit * 0.85f, 4u);
    if (g_selected_paint_veh_slot >= owned_cnt) g_selected_paint_veh_slot = 0u;
    const auto& tv = g_vf.vehicles[owned_slots[g_selected_paint_veh_slot]];
    const auto& bp = g_vf.blueprints[tv.blueprint_idx];
    const uint32_t area_cnt = (bp.paint.area_count > 0u) ? bp.paint.area_count : 1u;
    if (g_selected_paint_area_ui >= area_cnt) g_selected_paint_area_ui = 0u;
    if (g_selected_swatch_ui >= dt_vf::kStockSwatchCount) g_selected_swatch_ui = 0u;

    const float line_h = unit * 1.95f;
    const UiVec2 r0 = g_ui_cursor();
    if (owned_cnt > 1u) {
        if (g_ui_paper_button("< Veh###vf_pt_vp", 0u, 0u, 0.82f, nullptr)) {
            g_selected_paint_veh_slot = (g_selected_paint_veh_slot + owned_cnt - 1u) % owned_cnt;
            g_selected_paint_area_ui = 0u;
        }
        g_ui_same_line(0.0f, unit * 0.25f);
        if (g_ui_paper_button("Veh >###vf_pt_vn", 0u, 0u, 0.82f, nullptr)) {
            g_selected_paint_veh_slot = (g_selected_paint_veh_slot + 1u) % owned_cnt;
            g_selected_paint_area_ui = 0u;
        }
        g_ui_same_line(0.0f, unit * 0.40f);
    }
    if (g_ui_paper_button("Zone >###vf_pt_zn", 0u, 0u, 0.82f, nullptr)) {
        g_selected_paint_area_ui = (g_selected_paint_area_ui + 1u) % area_cnt;
    }
    g_ui_same_line(0.0f, unit * 0.45f);
    g_ui_tmp[0] = '\0';
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.display_name);
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " - ");
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.paint.areas[g_selected_paint_area_ui].name);
    const UiVec2 l0 = g_ui_cursor();
    g_ui_draw_label(2, {l0.x, l0.y + unit * 0.24f}, g_ui_tmp, 0.0f, 0);
    g_ui_set_cursor({r0.x, r0.y + line_h});

    const UiVec2 r1 = g_ui_cursor();
    if (g_ui_paper_button("< Swatch###vf_pt_sp", 0u, 0u, 0.80f, nullptr)) {
        g_selected_swatch_ui = (g_selected_swatch_ui + dt_vf::kStockSwatchCount - 1u) % dt_vf::kStockSwatchCount;
    }
    g_ui_same_line(0.0f, unit * 0.25f);
    if (g_ui_paper_button("Swatch >###vf_pt_sn", 0u, 0u, 0.80f, nullptr)) {
        g_selected_swatch_ui = (g_selected_swatch_ui + 1u) % dt_vf::kStockSwatchCount;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    const auto& sw = dt_vf::kStockSwatches[g_selected_swatch_ui];
    draw_inline_color_swatch(sw.rgb.r, sw.rgb.g, sw.rgb.b, unit * 1.15f);
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Paint ($300)###vf_pt_go", 0u, 0u, 0.84f, nullptr)) {
        try_buy_vehicle_paint(tv.instance_uid, g_selected_paint_area_ui, sw.rgb, false);
    }
    g_ui_same_line(0.0f, unit * 0.45f);
    const UiVec2 l1 = g_ui_cursor();
    g_ui_draw_label(2, {l1.x, l1.y + unit * 0.24f}, sw.name, 0.0f, 0);
    g_ui_set_cursor({r1.x, r1.y + line_h});

    if (g_ui_slider_float) {
        g_ui_slider_float("R###vf_pt_r", &g_custom_paint_rgb[0], 0.0f, 1.0f, 0.0f);
        g_ui_slider_float("G###vf_pt_g", &g_custom_paint_rgb[1], 0.0f, 1.0f, 0.0f);
        g_ui_slider_float("B###vf_pt_b", &g_custom_paint_rgb[2], 0.0f, 1.0f, 0.0f);
    }
    draw_inline_color_swatch(g_custom_paint_rgb[0], g_custom_paint_rgb[1], g_custom_paint_rgb[2], unit * 1.15f);
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Custom RGB ($200)###vf_pt_rgb", 0u, 0u, 0.84f, nullptr)) {
        const DtVfColorRgb custom_rgb{g_custom_paint_rgb[0], g_custom_paint_rgb[1], g_custom_paint_rgb[2]};
        try_buy_vehicle_paint(tv.instance_uid, g_selected_paint_area_ui, custom_rgb, true);
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Reset Stock###vf_pt_rst", 0u, 0u, 0.82f, nullptr)) {
        try_reset_vehicle_paint(tv.instance_uid, g_selected_paint_area_ui);
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.55f});
}

// ============================================================================
// Native MOD SETTINGS -> VEHICLE FRAMEWORK Utility, Tuning, Paint & SFX Panel
// ============================================================================
void on_mod_settings_ui(float row_height, void*) {
    if (!g_ui_draw_label || !g_ui_paper_button || !g_ui_same_line || !g_ui_cursor || !g_ui_font_size) return;
    if (!ensure_valid_selected_bp()) {
        const UiVec2 p = g_ui_cursor();
        g_ui_draw_label(0, {p.x, p.y + 4.0f}, "No vehicle packs loaded (install s70-skidsteer / baja-buggy / qh400-helicopter).", 0.0f, 0);
        if (g_ui_set_cursor) g_ui_set_cursor({p.x, p.y + g_ui_font_size() * 1.9f});
        return;
    }

    const float unit = g_ui_font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.85f;
    const auto& bp = g_vf.blueprints[g_selected_bp_ui];
    const int32_t pslot = g_vf.local_player_slot;
    const bool owned = g_vf.player_owns_blueprint(pslot, g_selected_bp_ui);
    const bool spawnable = g_vf.blueprint_is_spawnable(g_selected_bp_ui);
    const bool is_skid_ui = dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact");
    const bool has_tyre_ui = bp.meta.has_cap(dt_vf::kCapTyrePressure);
    const bool has_lbar_ui = bp.meta.has_cap(dt_vf::kCapRoofLightbar);

    // Row 1: Blueprint selector (only loaded valid blueprints!) + status label
    const UiVec2 row1_origin = g_ui_cursor();
    if (count_valid_blueprints() > 1u) {
        if (g_ui_paper_button("< Prev###vf_prev", 0u, 0u, 0.85f, nullptr)) step_valid_selected_bp(-1);
        g_ui_same_line(0.0f, unit * 0.35f);
        if (g_ui_paper_button("Next >###vf_next", 0u, 0u, 0.85f, nullptr)) step_valid_selected_bp(+1);
        g_ui_same_line(0.0f, unit * 0.55f);
    }
    g_ui_tmp[0] = '\0';
    cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.display_name);
    if (!spawnable) {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [PLUGIN MISSING]");
    } else if (owned) {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [READY]");
    } else {
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " [");
        append_credits_u32(g_ui_tmp, sizeof(g_ui_tmp), bp.price_credits);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "]");
    }
    const UiVec2 row1_lbl = g_ui_cursor();
    g_ui_draw_label(0, {row1_lbl.x, row1_lbl.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
    if (g_ui_dummy) g_ui_dummy({0.0f, 0.0f}); // Clear pending SameLine state before moving to Row 2!
    if (g_ui_set_cursor) g_ui_set_cursor({row1_origin.x, row1_origin.y + line_h});

    // Collect ALL player-owned active instances matching this blueprint so 2nd spawned instance is editable!
    int32_t matching_slots[dt_vf::kMaxVehiclesPerPlayer + 2u]{};
    uint32_t matching_cnt = 0u;
    for (uint32_t i = 0u; i < dt_vf::kMaxActiveVehicles; ++i) {
        const auto& v = g_vf.vehicles[i];
        if (v.active && v.auth.owner_slot == pslot && v.blueprint_idx == g_selected_bp_ui) {
            if (matching_cnt < (dt_vf::kMaxVehiclesPerPlayer + 2u)) {
                matching_slots[matching_cnt++] = static_cast<int32_t>(i);
            }
        }
    }
    if (matching_cnt == 0u) g_selected_inst_ordinal = 0u;
    else if (g_selected_inst_ordinal >= matching_cnt) g_selected_inst_ordinal = matching_cnt - 1u;
    const int32_t target_veh_slot = (matching_cnt > 0u) ? matching_slots[g_selected_inst_ordinal] : -1;

    // Row 2: Buy / Spawn + Respawn + Instance Switcher + Despawn + Undercarriage + Quick-Attach + Tyre / Winch / Lightbar
    const UiVec2 row2_origin = g_ui_cursor();
    if (!owned) {
        if (g_ui_paper_button("Buy Vehicle###vf_buy", 0u, 0u, 0.90f, nullptr) && g_active_world) {
            if (!spawnable) {
                set_toast("Vehicle plugin not loaded!");
            } else {
                double* credits_ptr = world_credits_ptr(g_active_world);
                if (!credits_ptr) {
                    set_toast("Credits unavailable");
                } else {
                    double local_cr = dt_vf::isfinite_d(*credits_ptr) ? *credits_ptr : 0.0;
                    bool sent_host = false;
                    const auto res = g_vf.request_buy_blueprint(pslot, bp.id, local_cr, &sent_host);
                    if (sent_host) {
                        set_toast("Purchase request sent to Host...");
                    } else if (res.status == dt_vf::PurchaseStatus::Ok) {
                        *credits_ptr = local_cr;
                        if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                        set_toast("Vehicle blueprint purchased!");
                    } else if (res.status == dt_vf::PurchaseStatus::InsufficientCredits) {
                        set_toast("Insufficient credits!");
                    } else {
                        set_toast("Purchase failed");
                    }
                }
            }
        }
    } else if (target_veh_slot < 0) {
        if (g_ui_paper_button("Spawn Near Pad###vf_spawn", 0u, 0u, 0.90f, nullptr) && g_active_world) {
            if (!spawnable) {
                set_toast("Vehicle plugin not loaded!");
            } else if (g_vf.count_player_vehicles(pslot) >= dt_vf::kMaxVehiclesPerPlayer) {
                set_toast("Vehicle quota reached (2/2) - Despawn one first");
            } else {
                preload_blueprint_assets_by_id(bp.id);
                const uint32_t uid = g_vf.spawn_vehicle_at_safe_pad(
                    pslot, bp.id, local_spawn_pad_origin(), g_last_cam_yaw,
                    live_terrain_cb, live_water_cb, g_active_world, true);
                if (uid != 0u) {
                    if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                    set_toast("Spawned vehicle near pad!");
                } else {
                    set_toast("No clear flat/dry spawn pad nearby");
                }
            }
        }
    } else {
        const uint32_t uid = g_vf.vehicles[target_veh_slot].instance_uid;
        if (g_ui_paper_button("Respawn###vf_respawn", 0u, 0u, 0.85f, nullptr) && g_active_world) {
            if (g_vf.respawn_vehicle_at_safe_pad(
                    uid, pslot, local_spawn_pad_origin(), g_last_cam_yaw,
                    live_terrain_cb, live_water_cb, g_active_world, true)) {
                if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                set_toast("Respawned vehicle near pad!");
            } else {
                set_toast("Cannot respawn (exit vehicle or clear pad)");
            }
        }
        g_ui_same_line(0.0f, unit * 0.35f);
        if (g_ui_paper_button("Despawn###vf_despawn", 0u, 0u, 0.85f, nullptr) && g_active_world) {
            if (g_vf.stow_vehicle(uid, pslot)) {
                if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                set_toast("Vehicle despawned");
            } else {
                set_toast("Clear all seats before stowing the vehicle");
            }
        }
    }
    if (matching_cnt > 1u) {
        g_ui_same_line(0.0f, unit * 0.35f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Inst ");
        append_u32(g_ui_tmp, sizeof(g_ui_tmp), g_selected_inst_ordinal + 1u);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "/");
        append_u32(g_ui_tmp, sizeof(g_ui_tmp), matching_cnt);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " >###vf_inst");
        if (g_ui_paper_button(g_ui_tmp, 0u, 0u, 0.80f, nullptr)) {
            g_selected_inst_ordinal = (g_selected_inst_ordinal + 1u) % matching_cnt;
        }
    }
    float equipment_y = row2_origin.y + line_h;
    unsigned equipment_count = 0u;
    auto next_equipment_button = [&]() {
        if (equipment_count++ % 3u == 0u) {
            if (g_ui_set_cursor) g_ui_set_cursor({row2_origin.x, equipment_y});
            equipment_y += line_h;
        } else {
            g_ui_same_line(0.0f, unit * 0.35f);
        }
    };
    if (target_veh_slot >= 0) {
        auto& tv = g_vf.vehicles[target_veh_slot];
        if (tv.active && !bp.is_external_plugin) {
            if (has_tyre_ui) {
                next_equipment_button();
                const char* uc_lbl = (tv.undercarriage.source == DT_VF_UNDER_STOCK_REUSE)
                    ? "Gear: Stock###vf_uc" : "Gear: Custom###vf_uc";
                if (g_ui_paper_button(uc_lbl, 0u, 0u, 0.85f, nullptr)) {
                    const uint32_t next_src = (tv.undercarriage.source == DT_VF_UNDER_STOCK_REUSE)
                        ? DT_VF_UNDER_CUSTOM_MESH : DT_VF_UNDER_STOCK_REUSE;
                    g_vf.set_undercarriage_mode(tv.instance_uid, next_src, nullptr, pslot, true);
                    if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                }
            }
            if (bp.meta.has_cap(dt_vf::kCapQuickAttach) || bp.arrangement.exclusive_mask_count > 0u) {
                next_equipment_button();
                const char* tool_lbl = ((tv.pose.module_mask & 0x04u) != 0u)
                    ? "Tool: Bucket###vf_tool" : "Tool: Forks###vf_tool";
                if (g_ui_paper_button(tool_lbl, 0u, 0u, 0.85f, nullptr)) {
                    if (g_vf.cycle_owned_attachment(tv.instance_uid, pslot, true)) {
                        if (pslot == 0) save_sidecar_to_disk(g_active_site_hash);
                        set_toast(((tv.pose.module_mask & 0x04u) != 0u) ? "Equipped: Digging Bucket" : "Equipped: Pallet Forks");
                    } else {
                        set_toast("Buy attachments in Trailer -> SHOP -> ATTACHMENTS");
                    }
                }
            }
            if (has_tyre_ui && tv.undercarriage.locomotion_kind != DT_VF_LOCO_TRACKED) {
                next_equipment_button();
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
            if (has_lbar_ui) {
                next_equipment_button();
                const char* bar_lbl = tv.op.roof_lightbar_on ? "Lightbar: ON###vf_lbar" : "Lightbar: OFF###vf_lbar";
                if (g_ui_paper_button(bar_lbl, 0u, 0u, 0.82f, nullptr)) {
                    g_vf.toggle_roof_lightbar(tv.instance_uid, pslot, true);
                }
            }
            if (bp.hooks.find_winch_hook() >= 0 && g_active_world) {
                next_equipment_button();
                const char* w_lbl = tv.chain.winch_attached ? "Detach Winch###vf_winch" : "Attach Winch###vf_winch";
                if (g_ui_paper_button(w_lbl, 0u, 0u, 0.82f, nullptr)) {
                    toggle_vehicle_winch(tv, bp, g_active_world);
                }
            }
        }
    }
    if (g_ui_set_cursor) g_ui_set_cursor({row2_origin.x, equipment_y});

    // Row 3 & Row 3b: Paint Zone Picker + Swatch Selector + Custom RGB + Reset Stock (all vehicles incl. QH-400)
    if (bp.paint.area_count > 0u) {
        const UiVec2 row3_origin = g_ui_cursor();
        const uint32_t area_cnt = bp.paint.area_count;
        if (g_selected_paint_area_ui >= area_cnt) g_selected_paint_area_ui = 0u;
        if (g_selected_swatch_ui >= dt_vf::kStockSwatchCount) g_selected_swatch_ui = 0u;
        if (g_ui_paper_button("Zone >###vf_zone", 0u, 0u, 0.80f, nullptr)) {
            g_selected_paint_area_ui = (g_selected_paint_area_ui + 1u) % area_cnt;
        }
        g_ui_same_line(0.0f, unit * 0.30f);
        if (g_ui_paper_button("< Swatch###vf_swp", 0u, 0u, 0.78f, nullptr)) {
            g_selected_swatch_ui = (g_selected_swatch_ui + dt_vf::kStockSwatchCount - 1u) % dt_vf::kStockSwatchCount;
        }
        g_ui_same_line(0.0f, unit * 0.25f);
        if (g_ui_paper_button("Swatch >###vf_swn", 0u, 0u, 0.78f, nullptr)) {
            g_selected_swatch_ui = (g_selected_swatch_ui + 1u) % dt_vf::kStockSwatchCount;
        }
        g_ui_same_line(0.0f, unit * 0.35f);
        const auto& cur_sw = dt_vf::kStockSwatches[g_selected_swatch_ui];
        draw_inline_color_swatch(cur_sw.rgb.r, cur_sw.rgb.g, cur_sw.rgb.b, unit * 1.15f);
        g_ui_same_line(0.0f, unit * 0.35f);
        if (g_ui_paper_button("Paint ($300)###vf_paint", 0u, 0u, 0.84f, nullptr) && g_active_world) {
            if (target_veh_slot < 0 || !g_vf.vehicles[target_veh_slot].active) {
                set_toast("Spawn vehicle first to paint it");
            } else {
                try_buy_vehicle_paint(g_vf.vehicles[target_veh_slot].instance_uid, g_selected_paint_area_ui, cur_sw.rgb, false);
            }
        }
        g_ui_same_line(0.0f, unit * 0.45f);
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), bp.paint.areas[g_selected_paint_area_ui].name);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " : ");
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), cur_sw.name);
        const UiVec2 row3_lbl = g_ui_cursor();
        g_ui_draw_label(0, {row3_lbl.x, row3_lbl.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
        if (g_ui_dummy) g_ui_dummy({0.0f, 0.0f});
        if (g_ui_set_cursor) g_ui_set_cursor({row3_origin.x, row3_origin.y + line_h});

        // Row 3b: Custom RGB Sliders + Live Preview + Paid Custom Paint ($200) + Reset Stock
        if (g_ui_slider_float) {
            g_ui_slider_float("R###vf_cr", &g_custom_paint_rgb[0], 0.0f, 1.0f, 0.0f);
            g_ui_slider_float("G###vf_cg", &g_custom_paint_rgb[1], 0.0f, 1.0f, 0.0f);
            g_ui_slider_float("B###vf_cb", &g_custom_paint_rgb[2], 0.0f, 1.0f, 0.0f);
        }
        draw_inline_color_swatch(g_custom_paint_rgb[0], g_custom_paint_rgb[1], g_custom_paint_rgb[2], unit * 1.15f);
        g_ui_same_line(0.0f, unit * 0.35f);
        if (g_ui_paper_button("Custom RGB ($200)###vf_cpaint", 0u, 0u, 0.84f, nullptr) && g_active_world) {
            if (target_veh_slot < 0 || !g_vf.vehicles[target_veh_slot].active) {
                set_toast("Spawn vehicle first to paint it");
            } else {
                const DtVfColorRgb custom_rgb{g_custom_paint_rgb[0], g_custom_paint_rgb[1], g_custom_paint_rgb[2]};
                try_buy_vehicle_paint(g_vf.vehicles[target_veh_slot].instance_uid, g_selected_paint_area_ui, custom_rgb, true);
            }
        }
        g_ui_same_line(0.0f, unit * 0.30f);
        if (g_ui_paper_button("Reset Stock###vf_prst", 0u, 0u, 0.82f, nullptr) && g_active_world) {
            if (target_veh_slot < 0 || !g_vf.vehicles[target_veh_slot].active) {
                set_toast("Spawn vehicle first to paint it");
            } else {
                try_reset_vehicle_paint(g_vf.vehicles[target_veh_slot].instance_uid, g_selected_paint_area_ui);
            }
        }
        g_ui_same_line(0.0f, unit * 0.30f);
        if (g_ui_paper_button("Save Sidecar###vf_save", 0u, 0u, 0.82f, nullptr)
            && g_active_world != nullptr && g_active_site_hash != 0u && pslot == 0) {
            if (save_sidecar_to_disk(g_active_site_hash)) set_toast("Saved vehicle sidecar");
        }
    } else if (g_ui_paper_button("Save Sidecar###vf_save", 0u, 0u, 0.82f, nullptr)
               && g_active_world != nullptr && g_active_site_hash != 0u && pslot == 0) {
        if (save_sidecar_to_disk(g_active_site_hash)) set_toast("Saved vehicle sidecar");
    }

    service_sfx_config();
    const bool settings_ready = g_sfx_config.ready();
    if (!settings_ready) {
        const UiVec2 origin = g_ui_cursor();
        g_ui_draw_label(0, {origin.x, origin.y + unit * 0.25f}, "Waiting for Vehicle Framework settings", 0.0f, 0);
        if (g_ui_set_cursor) g_ui_set_cursor({origin.x, origin.y + line_h});
        else if (g_ui_dummy) g_ui_dummy({1.0f, line_h});
    }
    bool cfg_dirty = false;
    static constexpr const char* kLayoutLabels[5] = {
        "Layout: DirtTown Dozer###vf_lay",
        "Layout: FarmSim Mouse###vf_lay",
        "Layout: Track Levers###vf_lay",
        "Layout: Pad Hold LB###vf_lay",
        "Layout: Dual-Stick ISO###vf_lay",
    };
    if (settings_ready && g_ui_paper_button(
            kLayoutLabels[g_skid_layout_pref < 5u ? g_skid_layout_pref : 0u], 0u, 0u, 0.82f, nullptr)) {
        g_skid_layout_pref = static_cast<uint8_t>((g_skid_layout_pref + 1u) % 5u);
        g_vf_bindings.apply_layout_preset(static_cast<dt_vf::SkidControlLayout>(g_skid_layout_pref));
        cfg_dirty = true;
    }

    const auto volume_row = [&](const char* name, const char* down, const char* up,
                                const char* mute, const char* unmute,
                                uint32_t& volume, bool& muted, bool engine) {
        const UiVec2 origin = g_ui_cursor();
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), name);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " ");
        append_u32(g_ui_tmp, sizeof(g_ui_tmp), volume);
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "%");
        if (muted) cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " (muted)");
        if (engine) {
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " / ");
            append_u32(g_ui_tmp, sizeof(g_ui_tmp), g_vf_engine_pool.count_in_use_voices());
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), " voices");
        }
        g_ui_draw_label(0, {origin.x, origin.y + unit * 0.25f}, g_ui_tmp, 0.0f, 0);
        if (g_ui_dummy) {
            g_ui_dummy({unit * 17.0f, unit * 1.40f});
            g_ui_same_line(0.0f, unit * 0.35f);
        } else if (g_ui_set_cursor) {
            g_ui_set_cursor({origin.x + unit * 17.0f, origin.y});
        }
        if (g_ui_paper_button(down, 0u, 0u, 0.80f, nullptr)) {
            volume = (volume > 10u) ? (volume - 10u) : 0u;
            cfg_dirty = true;
        }
        g_ui_same_line(0.0f, unit * 0.30f);
        if (g_ui_paper_button(up, 0u, 0u, 0.80f, nullptr)) {
            volume = (volume + 10u <= 150u) ? (volume + 10u) : 150u;
            cfg_dirty = true;
        }
        g_ui_same_line(0.0f, unit * 0.30f);
        if (g_ui_paper_button(muted ? unmute : mute, 0u, muted ? 1u : 0u, 0.80f, nullptr)) {
            muted = !muted;
            cfg_dirty = true;
        }
        if (g_ui_set_cursor) g_ui_set_cursor({origin.x, origin.y + line_h});
    };
    if (settings_ready) {
        volume_row("SFX", "-10%###vf_svdn", "+10%###vf_svup", "Mute###vf_smute", "Unmute###vf_smute",
            g_sfx_volume_pct, g_sfx_muted, false);
        volume_row("Engine", "-10%###vf_evdn", "+10%###vf_evup", "Mute###vf_emute", "Unmute###vf_emute",
            g_eng_volume_pct, g_eng_muted, true);
    }

    if (g_toast_timer_s > 0.0f && g_toast_msg[0] != '\0') {
        const UiVec2 origin = g_ui_cursor();
        g_ui_draw_label(0, {origin.x, origin.y + unit * 0.25f}, g_toast_msg, 0.0f, 0);
        if (g_ui_set_cursor) g_ui_set_cursor({origin.x, origin.y + line_h});
    }
    if (g_ui_dummy) g_ui_dummy({1.0f, unit * 0.25f});
    if (cfg_dirty) mark_sfx_config_changed();
}

void draw_forward_station_window() {
    if (!g_ui_begin_window || !g_ui_end_window
        || !g_ui_begin_card || !g_ui_end_card || !g_ui_header || !g_ui_available || !g_ui_font_size) {
        return;
    }
    const float unit = g_ui_font_size();
    const float ui_s = dt_vf::clampf(unit / 18.0f, 0.70f, 2.50f);
    float sw = 1920.0f;
    if (g_ui_get_io) {
        const uint8_t* io = g_ui_get_io();
        if (io) {
            const float dx = *reinterpret_cast<const float*>(io + 0x08u);
            if (dx >= 640.0f && dx <= 16384.0f) sw = dx;
        }
    }
    if (g_ui_set_next_window_pos) {
        const UiVec2 dock_pos{sw - 24.0f * ui_s, 72.0f * ui_s};
        const UiVec2 pivot{1.0f, 0.0f};
        g_ui_set_next_window_pos(dock_pos, 4 /* ImGuiCond_FirstUseEver */, pivot);
    }
    constexpr uint32_t kDrawerFlags = 0x42u;
    if (g_ui_set_size_constraints) {
        const float max_card_w = dt_vf::maxf(260.0f * ui_s, sw - 48.0f * ui_s);
        const float w = dt_vf::minf(unit * 34.0f, max_card_w);
        g_ui_set_size_constraints({w, 0.0f}, {w, unit * 28.0f}, nullptr, nullptr);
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
    if (g_ui_paper_button("Close Panel###vf_fs_hide", 0u, 0u, 0.80f, nullptr)) {
        g_fs_drawer_manual = false;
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
    preload_blueprint_assets_by_id(bp_id);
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

// ============================================================================
// Embedded Vehicle Engine Audio Service ("dt.engine_sounds" v1 compatible)
// ============================================================================
uint32_t vf_eng_acquire_voice(const char* profile_id) {
    request_vf_engine_bank_async_by_id(profile_id);
    return g_vf_engine_pool.acquire_voice(profile_id, false, 0u);
}

void vf_eng_release_voice(uint32_t handle) {
    g_vf_engine_pool.release_voice(handle);
}

uint8_t vf_eng_set_voice_profile(uint32_t handle, const char* profile_id) {
    request_vf_engine_bank_async_by_id(profile_id);
    return g_vf_engine_pool.set_voice_profile(handle, profile_id) ? 1u : 0u;
}

uint8_t vf_eng_register_custom_bank(const char* profile_id, const char* bank_dir_utf8, const DtEngineVoiceConfig* cfg) {
    if (!profile_id || !profile_id[0] || !bank_dir_utf8 || !bank_dir_utf8[0] || !cfg) return 0u;
    if (!quick_check_vf_bank_dir_main(bank_dir_utf8)) return 0u;
    return g_vf_engine_pool.register_custom_profile(profile_id, bank_dir_utf8, *cfg, nullptr) ? 1u : 0u;
}

void vf_eng_update_voice(uint32_t handle, const DtEngineVoiceInput* input) {
    if (!input) return;
    g_vf_engine_pool.update_voice(handle, *input);
}

void vf_eng_trigger_oneshot(uint32_t handle, uint32_t shot_kind, float strength) {
    g_vf_engine_pool.trigger_oneshot(handle, shot_kind, strength);
}

uint8_t vf_eng_get_voice_telemetry(uint32_t handle, DtEngineVoiceTelemetry* out_tel) {
    if (!out_tel) return 0u;
    return g_vf_engine_pool.get_voice_telemetry(handle, *out_tel) ? 1u : 0u;
}

uint32_t vf_eng_get_profile_count() { return g_vf_engine_pool.profile_count; }

const char* vf_eng_get_profile_id(uint32_t index) {
    return (index < g_vf_engine_pool.profile_count) ? g_vf_engine_pool.profiles[index].id : nullptr;
}

void vf_eng_set_master_gain(float gain) {
    const float clamped = dt_eng::clampf(gain, 0.0f, 1.5f);
    g_vf_engine_pool.settings.master_gain = clamped;
    g_eng_volume_pct = static_cast<uint32_t>(clamped * 100.0f + 0.5f);
}

float vf_eng_get_master_gain() { return g_vf_engine_pool.settings.master_gain; }

void vf_eng_set_stock_mode(uint32_t) {}

uint32_t vf_eng_get_stock_mode() { return DT_ENG_STOCK_CUSTOM_ONLY; }

uint32_t vf_eng_get_active_voice_count() { return g_vf_engine_pool.count_in_use_voices(); }

void vf_eng_set_layer_mix(const DtEngineLayerMix* mix) {
    if (mix) g_vf_engine_pool.set_layer_mix(*mix);
}

void vf_eng_get_layer_mix(DtEngineLayerMix* out_mix) {
    if (out_mix) *out_mix = g_vf_engine_pool.get_layer_mix();
}

void vf_eng_set_track_gain(float gain) { g_vf_engine_pool.set_track_gain(gain); }

float vf_eng_get_track_gain() { return g_vf_engine_pool.get_track_gain(); }

const DtEngineSoundsApi g_vf_engine_svc_vtable = {
    DT_ENGINE_SOUNDS_API_VERSION,
    sizeof(DtEngineSoundsApi),
    vf_eng_acquire_voice,
    vf_eng_release_voice,
    vf_eng_set_voice_profile,
    vf_eng_register_custom_bank,
    vf_eng_update_voice,
    vf_eng_trigger_oneshot,
    vf_eng_get_voice_telemetry,
    vf_eng_get_profile_count,
    vf_eng_get_profile_id,
    vf_eng_set_master_gain,
    vf_eng_get_master_gain,
    vf_eng_set_stock_mode,
    vf_eng_get_stock_mode,
    vf_eng_get_active_voice_count,
    vf_eng_set_layer_mix,
    vf_eng_get_layer_mix,
    vf_eng_set_track_gain,
    vf_eng_get_track_gain,
};

void init_default_bp_engine_banks() {
    for (uint32_t i = 0u; i < dt_vf::kMaxBlueprints; ++i) {
        g_bp_engine_banks[i] = VfBlueprintEngineBankInfo{};
    }
    for (uint32_t i = 0u; i < g_vf.blueprint_count && i < dt_vf::kMaxBlueprints; ++i) {
        const auto& bp = g_vf.blueprints[i];
        auto& info = g_bp_engine_banks[i];
        dt_vf::cstr_copy(info.profile_id, sizeof(info.profile_id), bp.engine_profile_id);
        if (dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact")) {
            dt_vf::cstr_copy(info.profile_id, sizeof(info.profile_id), "skidsteer_diesel_i4");
            dt_vf::cstr_copy(info.bank_rel_dir, sizeof(info.bank_rel_dir), "assets/audio/banks/skidsteer_diesel_i4");
            info.cfg = dt_vf::kSkidSteerDieselI4Config;
            info.has_bank_dir = true;
        } else if (dt_vf::cstr_eq(bp.id, "dt_buggy_maverick")) {
            dt_vf::cstr_copy(info.profile_id, sizeof(info.profile_id), "utv_turbo_i3");
            dt_vf::cstr_copy(info.bank_rel_dir, sizeof(info.bank_rel_dir), "assets/audio/banks/utv_turbo_i3");
            info.cfg = dt_vf::kBajaUtvTurboI3Config;
            info.has_bank_dir = true;
        } else if (dt_vf::cstr_eq(bp.id, "dt_trencher_tx240")) {
            dt_vf::cstr_copy(info.profile_id, sizeof(info.profile_id), "tx240_diesel_i6");
            dt_vf::cstr_copy(info.bank_rel_dir, sizeof(info.bank_rel_dir), "assets/audio/banks/tx240_diesel_i6");
            info.cfg = dt_vf::kTx240DieselI6Config;
            info.has_bank_dir = true;
        }
    }
}

// Load and apply pack's runtime audio TOML overrides driven by bp.meta.audio_toml_rel (engine bank + per-SFX cues).
void load_pack_audio_toml(uint32_t bp_idx, const char* pack_dir) {
    if (bp_idx >= g_vf.blueprint_count || bp_idx >= dt_vf::kMaxBlueprints || !pack_dir || !pack_dir[0]) return;
    const auto& bp = g_vf.blueprints[bp_idx];
    const char* rel_toml = (bp.meta.audio_toml_rel[0] != '\0')
        ? bp.meta.audio_toml_rel
        : "assets/audio/vehicle_audio.toml";
    // Read with Win32 I/O because svc_register_vehicle_pack runs during plugin bootstrap
    // before dirttown.exe initializes SDL3 dynapi/CRT.
    size_t sz = 0u;
    void* raw = win32_read_file_from_dir(pack_dir, rel_toml, &sz,
                                         g_asset_path_tmp, sizeof(g_asset_path_tmp),
                                         g_main_wpath_tmp, sizeof(g_main_wpath_tmp) / sizeof(g_main_wpath_tmp[0]));
    if (!raw || sz == 0u) {
        if (raw) win32_free_asset_file(raw, nullptr);
        return;
    }
    const bool ok = dt_vf::parse_pack_audio_toml(static_cast<const char*>(raw), sz, g_pack_audio_scratch);
    win32_free_asset_file(raw, nullptr);
    if (!ok) return;

    auto& bank_info = g_bp_engine_banks[bp_idx];
    if (g_pack_audio_scratch.engine_profile_id[0] != '\0') {
        dt_vf::cstr_copy(g_vf.blueprints[bp_idx].engine_profile_id,
                         sizeof(g_vf.blueprints[bp_idx].engine_profile_id),
                         g_pack_audio_scratch.engine_profile_id);
        dt_vf::cstr_copy(bank_info.profile_id, sizeof(bank_info.profile_id), g_pack_audio_scratch.engine_profile_id);
    }
    if (g_pack_audio_scratch.engine_bank_dir[0] != '\0') {
        dt_vf::cstr_copy(bank_info.bank_rel_dir, sizeof(bank_info.bank_rel_dir), g_pack_audio_scratch.engine_bank_dir);
        bank_info.has_bank_dir = true;
    }
    if (g_pack_audio_scratch.has_engine_cfg != 0u) {
        bank_info.cfg = g_pack_audio_scratch.engine_cfg;
    }
    if (g_pack_audio_scratch.contact_kind != DT_ENG_CONTACT_AUTO) {
        g_vf.blueprints[bp_idx].default_contact_kind = g_pack_audio_scratch.contact_kind;
    }
    if (dt_vf::cstr_eq(bp.id, "dt_skidsteer_compact")) {
        g_vf_sfx.apply_toml_config(true, g_pack_audio_scratch);
    } else if (dt_vf::cstr_eq(bp.id, "dt_buggy_maverick")) {
        g_vf_sfx.apply_toml_config(false, g_pack_audio_scratch);
    } else if (dt_vf::cstr_eq(bp.id, "dt_trencher_tx240")) {
        g_vf_sfx.apply_tx240_toml_config(g_pack_audio_scratch);
    }
}

void try_register_blueprint_engine_bank(uint32_t bp_idx) {
    if (bp_idx >= g_vf.blueprint_count || bp_idx >= dt_vf::kMaxBlueprints) return;
    auto& info = g_bp_engine_banks[bp_idx];
    if (info.registered || !info.has_bank_dir || info.profile_id[0] == '\0' || info.bank_rel_dir[0] == '\0') return;
    const char* pack_dir = g_vf.get_blueprint_pack_dir(bp_idx);
    if (!pack_dir || pack_dir[0] == '\0') return; // Wait until pack registers its own directory!

    static char s_bp_bank_dir[512];
    dt_vf::cstr_copy(s_bp_bank_dir, sizeof(s_bp_bank_dir), pack_dir);
    if (!cstr_append(s_bp_bank_dir, sizeof(s_bp_bank_dir), "\\")) return;
    for (size_t i = 0u; info.bank_rel_dir[i]; ++i) {
        char ch[2] = {(info.bank_rel_dir[i] == '/') ? '\\' : info.bank_rel_dir[i], '\0'};
        if (!cstr_append(s_bp_bank_dir, sizeof(s_bp_bank_dir), ch)) return;
    }

    if (vf_eng_register_custom_bank(info.profile_id, s_bp_bank_dir, &info.cfg) != 0u) {
        info.registered = true;
        dt_vf::cstr_copy(g_vf.blueprints[bp_idx].engine_profile_id,
                         sizeof(g_vf.blueprints[bp_idx].engine_profile_id),
                         info.profile_id);
        request_vf_engine_bank_async_by_id(info.profile_id);
        // Acquire or rebind embedded voice for any already-spawned vehicle of this blueprint (sidecar or MP remote spawn),
        // migrating away from any temporary external fallback handle so all pack vehicles mix on VF's single stream.
        for (uint32_t vi = 0u; vi < dt_vf::kMaxActiveVehicles; ++vi) {
            auto& v = g_vf.vehicles[vi];
            if (!v.active || v.blueprint_idx != bp_idx) continue;
            if (v.audio_voice_handle == 0u || dt_vf::VehicleAudioBridge::is_external_handle(v.audio_voice_handle)) {
                if (v.audio_voice_handle != 0u) g_vf.audio.release(v.audio_voice_handle);
                v.audio_voice_handle = g_vf.audio.acquire(info.profile_id);
            } else {
                vf_eng_set_voice_profile(v.audio_voice_handle, info.profile_id);
            }
        }
        if (g_api && g_api->log) {
            g_ui_tmp[0] = '\0';
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Registered embedded VF engine bank: ");
            cstr_append(g_ui_tmp, sizeof(g_ui_tmp), info.profile_id);
            g_api->log(DT_LOG_INFO, kLogTag, g_ui_tmp);
        }
    }
}

/* Generic vehicle pack registration: maps ANY registered blueprint_id -> pack_mod_dir_utf8 (zero hardcoded names!). */
uint8_t svc_register_vehicle_pack(const char* blueprint_id, const char* pack_mod_dir_utf8) {
    if (!blueprint_id || !blueprint_id[0] || !pack_mod_dir_utf8 || !pack_mod_dir_utf8[0]) return 0u;
    int32_t matched_idx = -1;
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (dt_vf::cstr_eq(g_vf.blueprints[i].id, blueprint_id)) {
            matched_idx = static_cast<int32_t>(i);
            break;
        }
    }
    if (matched_idx < 0) return 0u;

    const uint32_t idx = static_cast<uint32_t>(matched_idx);
    g_vf.set_blueprint_pack_dir(idx, pack_mod_dir_utf8);
    g_vf.activate_vehicle_pack(blueprint_id);
    load_pack_audio_toml(idx, pack_mod_dir_utf8);
    if (g_api && g_api->log) {
        g_ui_tmp[0] = '\0';
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), "Registered standalone vehicle pack: ");
        cstr_append(g_ui_tmp, sizeof(g_ui_tmp), blueprint_id);
        g_api->log(DT_LOG_INFO, kLogTag, g_ui_tmp);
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
uint32_t svc_submit_external_dynamic_lights(const char* source_id, const DtVfDynamicLight* lights, uint32_t count) {
    return g_ext_light_bank.submit(source_id, lights, count, g_light_frame_stamp);
}

void on_post_init_bind_services(void*) {
    if (!g_api || !DT_HOST_HAS_FIELD(g_api, query_service) || !g_api->query_service) return;
    if (g_vf.audio.svc == nullptr) {
        uint32_t ver = 0u;
        const auto* eng_svc = static_cast<const DtEngineSoundsApi*>(
            g_api->query_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &ver));
        if (eng_svc && eng_svc != &g_vf_engine_svc_vtable) {
            g_vf.audio.attach_service(eng_svc);
            if (g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Post-init bound optional external dt.engine_sounds v1 stock-bank fallback");
        }
    }
    if (g_vf_renderer.temporal_mv_svc == nullptr) {
        uint32_t ver = 0u;
        const auto* mv_svc = static_cast<const DtTemporalMvApi*>(
            g_api->query_service(DT_TEMPORAL_MV_SERVICE_NAME, DT_TEMPORAL_MV_API_VERSION, &ver));
        if (mv_svc && mv_svc->api_version >= DT_TEMPORAL_MV_API_VERSION) {
            g_vf_renderer.temporal_mv_svc = mv_svc;
            if (g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Post-init bound dt.temporal_mv v1 service");
        }
    }
    if (g_vf_renderer.vehicle_opt_svc == nullptr) {
        uint32_t ver = 0u;
        const auto* vopt_svc = static_cast<const DtVehicleOptService*>(
            g_api->query_service(DT_VEHICLE_OPT_SERVICE_NAME, DT_VEHICLE_OPT_ABI_VERSION, &ver));
        if (vopt_svc && vopt_svc->abi_version >= DT_VEHICLE_OPT_ABI_VERSION) {
            g_vf_renderer.vehicle_opt_svc = vopt_svc;
            if (g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Post-init bound dt.vehicle_opt v2 service");
        }
    }
    if (g_vf_renderer.heavy_shaders_svc == nullptr) {
        uint32_t ver = 0u;
        const auto* hs_svc = static_cast<const DtHeavyShadersService*>(
            g_api->query_service(DT_HEAVY_SHADERS_SERVICE_NAME, DT_HEAVY_SHADERS_ABI_VERSION, &ver));
        if (hs_svc && hs_svc->abi_version >= DT_HEAVY_SHADERS_ABI_VERSION) {
            g_vf_renderer.heavy_shaders_svc = hs_svc;
            if (g_api->log) g_api->log(DT_LOG_INFO, kLogTag, "Post-init bound dt.heavy_shaders v1 service");
        }
    }
    {
        uint32_t ver = 0u;
        const auto* ctrl_svc = static_cast<const DtControlsUiApi*>(
            g_api->query_service(DT_CONTROLS_UI_SERVICE_NAME, DT_CONTROLS_UI_API_VERSION, &ver));
        if (ctrl_svc && ctrl_svc->api_version >= DT_CONTROLS_UI_API_VERSION) {
            g_controls_ui_svc = ctrl_svc;
        }
    }
    // Detect active visual material/shader mods so custom vehicles seamlessly match both vanilla & modded stock machines
    if (g_vf_renderer.heavy_shaders_svc != nullptr
        || GetModuleHandleA("heavy_shaders.dll") != nullptr
        || GetModuleHandleA("visual_overhaul.dll") != nullptr) {
        g_vf_renderer.mod_visual_boost = 0.92f;
    } else if (GetModuleHandleA("materials.dll") != nullptr) {
        g_vf_renderer.mod_visual_boost = 0.72f;
    } else {
        g_vf_renderer.mod_visual_boost = 0.0f;
    }
    // Note: S70 skidsteer_diesel_i4 WAV bank registration is deferred until an S70 is actually
    // spawned or restored from a sidecar save (0 ms startup / post_init overhead).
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
    svc_submit_external_dynamic_lights,
};

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) {
        DisableThreadLibraryCalls(self);
    } else if (reason == 0u) {
        // Never wait on worker threads inside DllMain loader lock; free buffers only if worker already joined.
        if (!g_asset_worker_thread) {
            g_vf_renderer.release_cpu_meshes();
            if (g_bss_objects_constructed) g_vf_sfx.release_clips();
            free_vf_eng_owned_allocs();
        }
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    const auto* build = select_vehicle_build(api->exe_sha256);
    if (!build) {
        if (api->log) api->log(DT_LOG_WARN, kLogTag, "Unsupported dirttown.exe build; skipping vehicle-framework");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_api = api;
    g_build = build;

    if (!g_bss_objects_constructed) {
        g_vf_sfx_store.construct();
        g_vf_engine_pool_store.construct();
        g_light_collector_store.construct();
        g_vf_ctrl_ui_store.construct();
        g_bss_objects_constructed = true;
    }
    g_vf.init_defaults();
    g_vf_bindings.apply_defaults(dt_vf::SkidControlLayout::ClassicKb);
    g_vf_default_bindings.apply_defaults(dt_vf::SkidControlLayout::ClassicKb);
    g_vf_engine_pool.init_custom_only_pool();
    g_vf.audio.attach_local_service(&g_vf_engine_svc_vtable);
    init_default_bp_engine_banks();
    // Gate built-in non-external vehicle pack blueprints on their standalone vehicle pack mod
    // calling register_vehicle_pack() (driven declaratively by bp.meta.pack_slug).
    for (uint32_t i = 0u; i < g_vf.blueprint_count; ++i) {
        if (!g_vf.blueprints[i].is_external_plugin && g_vf.blueprints[i].meta.pack_slug[0] != '\0') {
            g_vf.blueprints[i].valid = 0u;
        }
    }
    g_vf.net_send_fn = &send_vf_net_packet;
    g_vf.net_send_ctx = nullptr;
    g_vf.jolt_destroy_fn = &destroy_jolt_bodies_cb;
    g_vf.jolt_destroy_ctx = nullptr;
    g_vf.obstacle_probe_fn = &live_obstacle_probe_cb;
    g_vf.obstacle_probe_ctx = nullptr;
    g_vf.surface_probe_fn = &live_surface_probe_cb;
    g_vf.surface_probe_ctx = nullptr;
    g_vf.jolt_impulse_sink.add_impulse_at_point = &live_jolt_add_impulse_at_point;
    g_vf.jolt_impulse_sink.add_angular_impulse = &live_jolt_add_angular_impulse;
    g_vf.jolt_impulse_sink.ctx = nullptr;
    g_vf.terrain_dig_fn = &live_terrain_dig_cb;
    g_vf.terrain_trench_dig_fn = &live_terrain_trench_cb;
    g_vf.terrain_deposit_fn = &live_terrain_deposit_cb;
    g_vf.terrain_edit_ctx = nullptr;
    g_vf.terrain_mat_query_fn = &live_terrain_mat_query_cb;
    g_vf.terrain_mat_query_ctx = nullptr;
    g_vf.host_economy_fn = &live_host_economy_charge_cb;
    g_vf.host_economy_ctx = nullptr;
    g_vf_renderer.renderer_tail_delta = g_build->renderer_tail_delta;
    g_vf_renderer.load_file_fn = nullptr;
    g_vf_renderer.free_file_fn = &win32_free_asset_file;
    g_vf_renderer.file_ctx = nullptr;
    g_vf_renderer.async_mesh_loading = true;
    g_vf_renderer.on_mesh_queued_fn = &on_vf_mesh_queued_cb;
    g_vf_renderer.on_mesh_queued_ctx = nullptr;
    g_vf_sfx.load_fn = nullptr;
    g_vf_sfx.free_fn = &win32_free_asset_file;
    g_vf_sfx.file_ctx = nullptr;
    g_vf_sfx.async_sfx_loading = true;
    g_vf_sfx.on_sfx_queued_fn = &on_vf_sfx_queued_cb;
    g_vf_sfx.on_sfx_queued_ctx = nullptr;
    g_vf_sfx.on_tx240_sfx_queued_fn = &on_vf_tx240_sfx_queued_cb;
    g_vf_sfx.on_tx240_sfx_queued_ctx = nullptr;

    // Preserve scene depth buffer (STORE=0) even when neither dlss.dll nor qh400_heli.dll is loaded.
    {
        auto* depth_store_byte = static_cast<const uint8_t*>(api->resolve_rva(g_build->depth_store_rva));
        if (depth_store_byte && *depth_store_byte == 1u) {
            const uint8_t exp = 1u, rep = 0u;
            api->patch_bytes(g_build->depth_store_rva, &exp, &rep, 1);
        }
    }

    // Bind optional inter-mod services ("dt.engine_sounds", "dt.temporal_mv", "dt.vehicle_opt") now AND in post-init
    on_post_init_bind_services(nullptr);
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(&on_post_init_bind_services, nullptr);
    }

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;
    const uint32_t id = g_build->imgui_delta;

    g_query_terrain = {api->resolve_rva(g_build->query_terrain), g_build->terrain_writes_normal};
    g_query_water = reinterpret_cast<DtSurfaceHeightFn>(api->resolve_rva(g_build->query_water));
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
    g_jolt_get_bi = reinterpret_cast<JoltGetBiFn>(api->resolve_rva(g_build->jolt_get_body_interface));
    g_jolt_body_is_active = reinterpret_cast<JoltBodyIsActiveFn>(api->resolve_rva(g_build->jolt_body_is_active));
    g_jph_bi_activate = g_build->jph_bi_activate
        ? reinterpret_cast<JphBiActivateFn>(api->resolve_rva(g_build->jph_bi_activate)) : nullptr;
    g_jph_bi_set_shape = g_build->jph_bi_set_shape
        ? reinterpret_cast<JphBiSetShapeFn>(api->resolve_rva(g_build->jph_bi_set_shape)) : nullptr;
    g_jph_bi_get_position = g_build->jph_bi_get_position
        ? reinterpret_cast<JphBiGetRVec3Fn>(api->resolve_rva(g_build->jph_bi_get_position)) : nullptr;
    g_jph_bi_get_rotation = g_build->jph_bi_get_rotation
        ? reinterpret_cast<JphBiGetQuatFn>(api->resolve_rva(g_build->jph_bi_get_rotation)) : nullptr;
    g_jph_bi_set_lin_ang_vel = g_build->jph_bi_set_lin_ang_vel
        ? reinterpret_cast<JphBiSetLinAngVelFn>(api->resolve_rva(g_build->jph_bi_set_lin_ang_vel)) : nullptr;
    g_jph_bi_get_lin_ang_vel = g_build->jph_bi_get_lin_ang_vel
        ? reinterpret_cast<JphBiGetLinAngVelFn>(api->resolve_rva(g_build->jph_bi_get_lin_ang_vel)) : nullptr;
    g_jph_bi_add_impulse_pt = g_build->jph_bi_add_impulse_pt
        ? reinterpret_cast<JphBiAddImpulsePtFn>(api->resolve_rva(g_build->jph_bi_add_impulse_pt)) : nullptr;
    g_jph_bi_add_ang_impulse = g_build->jph_bi_add_ang_impulse
        ? reinterpret_cast<JphBiAddImpulseFn>(api->resolve_rva(g_build->jph_bi_add_ang_impulse)) : nullptr;
    g_jph_offset_com_create = g_build->jph_offset_com_create
        ? reinterpret_cast<JphOffsetComCreateFn>(api->resolve_rva(g_build->jph_offset_com_create)) : nullptr;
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
    gpu.bind_fragment_samplers = reinterpret_cast<decltype(gpu.bind_fragment_samplers)>(api->resolve_rva(0x135BDF0u + td));
    gpu.set_viewport     = reinterpret_cast<decltype(gpu.set_viewport)>(api->resolve_rva(0x135EF00u + td));
    gpu.set_scissor      = reinterpret_cast<decltype(gpu.set_scissor)>(api->resolve_rva(0x135EEC0u + td));
    gpu.push_vs_uniform  = reinterpret_cast<decltype(gpu.push_vs_uniform)>(api->resolve_rva(0x135E720u + td));
    gpu.push_ps_uniform  = reinterpret_cast<decltype(gpu.push_ps_uniform)>(api->resolve_rva(0x135E710u + td));
    gpu.draw_indexed     = reinterpret_cast<decltype(gpu.draw_indexed)>(api->resolve_rva(0x135C550u + td));
    gpu.create_texture    = reinterpret_cast<decltype(gpu.create_texture)>(api->resolve_rva(0x135C1E0u + td));
    gpu.release_texture   = reinterpret_cast<decltype(gpu.release_texture)>(api->resolve_rva(0x135E940u + td));
    gpu.acquire_cmd       = reinterpret_cast<decltype(gpu.acquire_cmd)>(api->resolve_rva(0x135BC80u + td));
    gpu.upload_to_texture = reinterpret_cast<decltype(gpu.upload_to_texture)>(api->resolve_rva(0x135F8D0u + td));
    gpu.generate_mipmaps  = reinterpret_cast<decltype(gpu.generate_mipmaps)>(api->resolve_rva(0x135C910u + td));
    gpu.submit_and_fence  = reinterpret_cast<decltype(gpu.submit_and_fence)>(api->resolve_rva(0x135F650u + td));
    gpu.wait_fences       = reinterpret_cast<decltype(gpu.wait_fences)>(api->resolve_rva(0x135F990u + td));
    gpu.release_fence     = reinterpret_cast<decltype(gpu.release_fence)>(api->resolve_rva(0x135E900u + td));

    g_sdl_open_audio       = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio        = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio     = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_audio_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_clear_audio      = reinterpret_cast<SdlClearAudioFn>(api->resolve_rva(0x135BF40u + td));
    g_sdl_destroy_audio    = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));
    g_sdl_get_gamepads     = reinterpret_cast<SdlGetGamepadsFn>(api->resolve_rva(0x135D180u + td));
    g_sdl_open_gamepad     = reinterpret_cast<SdlOpenGamepadFn>(api->resolve_rva(0x135E580u + td));
    g_sdl_close_gamepad    = reinterpret_cast<SdlCloseGamepadFn>(api->resolve_rva(0x135BFC0u + td));
    g_sdl_get_gamepad_axis = reinterpret_cast<SdlGetGamepadAxisFn>(api->resolve_rva(0x135CEB0u + td));
    g_sdl_get_gamepad_button = reinterpret_cast<SdlGetGamepadButtonFn>(api->resolve_rva(0x135CEE0u + td));
    g_world_sample_grade_area = g_build->world_sample_grade_area
        ? reinterpret_cast<dt_vf::GradeSampleAreaFn>(api->resolve_rva(g_build->world_sample_grade_area)) : nullptr;

    g_phys_npq_cast_ray = g_build->phys_npq_cast_ray
        ? reinterpret_cast<PhysNpqCastRayFn>(api->resolve_rva(g_build->phys_npq_cast_ray)) : nullptr;
    g_phys_raycast = g_build->phys_raycast
        ? reinterpret_cast<PhysRaycastFn>(api->resolve_rva(g_build->phys_raycast)) : nullptr;
    g_ground_read_cell = g_build->ground_read_cell
        ? reinterpret_cast<GroundReadCellFn>(api->resolve_rva(g_build->ground_read_cell)) : nullptr;
    g_ground_write_cell = g_build->ground_write_cell
        ? reinterpret_cast<GroundWriteCellFn>(api->resolve_rva(g_build->ground_write_cell)) : nullptr;
    g_world_on_ground_modified = g_build->world_on_ground_modified
        ? reinterpret_cast<WorldOnGroundModifiedFn>(api->resolve_rva(g_build->world_on_ground_modified)) : nullptr;
    g_ground_cell_set_compact = g_build->ground_cell_set_compact
        ? reinterpret_cast<GroundCellSetCompactFn>(api->resolve_rva(g_build->ground_cell_set_compact)) : nullptr;
    g_world_deposit_circle = g_build->world_deposit_circle
        ? reinterpret_cast<WorldDepositCircleFn>(api->resolve_rva(g_build->world_deposit_circle)) : nullptr;
    g_grain_spawn_dedup = g_build->grain_spawn_dedup
        ? reinterpret_cast<GrainSpawnDedupFn>(api->resolve_rva(g_build->grain_spawn_dedup)) : nullptr;
    g_grain_spawn_raw = g_build->grain_spawn_raw
        ? reinterpret_cast<GrainSpawnRawFn>(api->resolve_rva(g_build->grain_spawn_raw)) : nullptr;
    g_wake_tree_on_roots = g_build->wake_tree_on_roots
        ? reinterpret_cast<WakeTreeOnRootsFn>(api->resolve_rva(g_build->wake_tree_on_roots)) : nullptr;
    g_cut_tree_roots_through = g_build->cut_tree_roots_through
        ? reinterpret_cast<CutTreeRootsThroughFn>(api->resolve_rva(g_build->cut_tree_roots_through)) : nullptr;
    g_split_buck_log = g_build->split_buck_log
        ? reinterpret_cast<SplitBuckLogFn>(api->resolve_rva(g_build->split_buck_log)) : nullptr;
    g_remove_whole_log = g_build->remove_whole_log
        ? reinterpret_cast<RemoveWholeLogFn>(api->resolve_rva(g_build->remove_whole_log)) : nullptr;

    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(g_build->ui_draw_label));
    g_ui_paper_button = DtPaperButton::resolve(api->resolve_rva(g_build->ui_paper_button),
        g_build == &kBuild27700264 || g_build == &kBuild27634278 || g_build == &kBuild27601761 ||
        g_build == &kBuild27535554 || g_build == &kBuild27489676 || g_build == &kBuild27427751 ||
        g_build == &kBuild27397682 || g_build == &kBuild27366926 || g_build == &kBuild27314317 ||
        g_build == &kBuild27290801 || g_build == &kBuild27267753);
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
    g_ui_slider_float = g_build->ui_slider_float
        ? reinterpret_cast<UiSliderFloatFn>(api->resolve_rva(g_build->ui_slider_float)) : nullptr;
    g_ui_get_main_viewport = reinterpret_cast<UiGetMainViewportFn>(api->resolve_rva(0x1775BD0u + id));
    g_ui_get_fg_drawlist   = reinterpret_cast<UiGetFgDrawListFn>(api->resolve_rva(0x1765C20u + id));
    g_ui_get_win_drawlist  = reinterpret_cast<UiGetWindowDrawListFn>(api->resolve_rva(0x1769650u + id));
    g_ui_add_rect_filled   = reinterpret_cast<UiAddRectFilledFn>(api->resolve_rva(0x17C8AE0u + id));
    g_ui_add_rect          = reinterpret_cast<UiAddRectFn>(api->resolve_rva(0x17C89D0u + id));
    g_ui_add_line          = reinterpret_cast<UiAddLineFn>(api->resolve_rva(0x17C88D0u + id));
    g_ui_add_image_rounded = reinterpret_cast<UiAddImageRoundedFn>(api->resolve_rva(0x17CAAB0u + id));
    g_ui_add_text          = reinterpret_cast<UiAddTextFn>(api->resolve_rva(0x17DE300u + id));
    g_ui_calc_text_size    = reinterpret_cast<UiCalcTextSizeFn>(api->resolve_rva(0x1765F80u + id));
    g_ui_dummy             = reinterpret_cast<UiDummyFn>(api->resolve_rva(0x17FED90u + id));
    g_ui_invisible_button  = reinterpret_cast<UiInvisibleButtonFn>(api->resolve_rva(0x17FB700u + id));
    g_ui_is_item_hovered   = reinterpret_cast<UiIsItemHoveredFn>(api->resolve_rva(0x1799020u + id));
    g_ui_selectable        = reinterpret_cast<UiSelectableFn>(api->resolve_rva(0x180FB10u + id));
    g_ui_push_id           = reinterpret_cast<UiPushIdFn>(api->resolve_rva(0x178A7F0u + id));
    g_ui_pop_id            = reinterpret_cast<UiPopIdFn>(api->resolve_rva(0x1799CB0u + id));
    g_vf_ctrl_imgui.get_window_drawlist = g_ui_get_win_drawlist;
    g_vf_ctrl_imgui.add_line            = g_ui_add_line;
    g_vf_ctrl_imgui.add_rect            = g_ui_add_rect;
    g_vf_ctrl_imgui.add_rect_filled     = g_ui_add_rect_filled;
    g_vf_ctrl_imgui.cursor              = g_ui_cursor;
    g_vf_ctrl_imgui.set_cursor          = g_ui_set_cursor;
    g_vf_ctrl_imgui.available           = g_ui_available;
    g_vf_ctrl_imgui.draw_label          = g_ui_draw_label;
    g_vf_ctrl_imgui.font_size           = g_ui_font_size;
    g_vf_ctrl_imgui.push_id             = g_ui_push_id;
    g_vf_ctrl_imgui.pop_id              = g_ui_pop_id;
    g_vf_ctrl_imgui.dummy               = g_ui_dummy;
    g_vf_ctrl_imgui.paper_button        = g_ui_paper_button;
    g_vf_ctrl_imgui.selectable          = g_ui_selectable;
    g_vf_ctrl_imgui.calc_text_size      = g_ui_calc_text_size;
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));
    g_render_interp_alpha = static_cast<const float*>(api->resolve_rva(g_build->render_interp_alpha));
    g_fixed_dt = static_cast<const float*>(api->resolve_rva(g_build->fixed_dt));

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

    void* val_hooks[12] = {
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
        reinterpret_cast<void*>(&hook_chain_validate<10>),
        reinterpret_cast<void*>(&hook_chain_validate<11>),
    };
    for (size_t i = 0; i < 12u; ++i) {
        if (g_build->chain_validate_sites[i] != 0u) {
            rc = api->hook_call(g_build->chain_validate_sites[i], g_build->chain_validate_target,
                                val_hooks[i], &g_orig_chain_validate[i]);
            if (rc != DT_MOD_OK) return rc;
        }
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

    if (g_build->grain_set_tools_site != 0u && g_build->grain_set_tools_target != 0u) {
        rc = api->hook_call(g_build->grain_set_tools_site, g_build->grain_set_tools_target,
                            reinterpret_cast<void*>(&hook_grain_set_tools), &g_orig_grain_set_tools);
        if (rc != DT_MOD_OK) return rc;
    }

    if (g_build->build_light_clusters_site != 0u && g_build->build_light_clusters_target != 0u) {
        rc = api->hook_call(g_build->build_light_clusters_site, g_build->build_light_clusters_target,
                            reinterpret_cast<void*>(&hook_build_light_clusters), &g_orig_build_light_clusters);
        if (rc != DT_MOD_OK) return rc;
    }

    if (g_build->main_shadow_draw_site != 0u && g_build->shadow_mesh_draw_target != 0u) {
        rc = api->hook_call(g_build->main_shadow_draw_site, g_build->shadow_mesh_draw_target,
                            reinterpret_cast<void*>(&hook_main_shadow_draw), &g_orig_main_shadow_draw);
        if (rc != DT_MOD_OK) return rc;
    }
    if (g_build->cab_shadow_draw_site != 0u && g_build->shadow_mesh_draw_target != 0u) {
        rc = api->hook_call(g_build->cab_shadow_draw_site, g_build->shadow_mesh_draw_target,
                            reinterpret_cast<void*>(&hook_cab_shadow_draw), &g_orig_cab_shadow_draw);
        if (rc != DT_MOD_OK) return rc;
    }

    if (g_build->controls_panel_site != 0u && g_build->controls_panel_target != 0u) {
        rc = api->hook_call(g_build->controls_panel_site, g_build->controls_panel_target,
                            reinterpret_cast<void*>(&hook_controls_panel), &g_orig_controls_panel);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_showing_begin_site, 0x1800620u + id,
                            reinterpret_cast<void*>(&hook_controls_showing_begin), &g_orig_controls_showing_begin);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_showing_end_site, 0x1800C80u + id,
                            reinterpret_cast<void*>(&hook_controls_showing_end), &g_orig_controls_showing_end);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_before_filter_site, 0x176EAB0u + id,
                            reinterpret_cast<void*>(&hook_controls_before_filter), &g_orig_controls_before_filter);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_scroll_end_site, g_build->controls_scroll_end_target,
                            reinterpret_cast<void*>(&hook_controls_scroll_end), &g_orig_controls_scroll_end);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_auto_showing_site, g_build->controls_auto_showing_target,
                            reinterpret_cast<void*>(&hook_controls_auto_showing), &g_orig_controls_auto_showing);
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(g_build->controls_reset_confirm_site, g_build->controls_reset_confirm_target,
                            reinterpret_cast<void*>(&hook_controls_reset_confirm), &g_orig_controls_reset_confirm);
        if (rc != DT_MOD_OK) return rc;
    }

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("VEHICLE FRAMEWORK", &on_mod_settings_ui, nullptr);
    }
    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        rc = api->register_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &g_vf_service_vtable);
        if (rc != DT_MOD_OK) return rc;
        // Register or bind shared "dt.controls_ui" v1 coordinator for N-mod coexistence in Controls -> EDIT.
        {
            uint32_t existing_ver = 0u;
            const auto* existing_ctrl = (DT_HOST_HAS_FIELD(api, query_service) && api->query_service)
                ? static_cast<const DtControlsUiApi*>(
                    api->query_service(DT_CONTROLS_UI_SERVICE_NAME, DT_CONTROLS_UI_API_VERSION, &existing_ver))
                : nullptr;
            if (existing_ctrl && existing_ctrl->api_version >= DT_CONTROLS_UI_API_VERSION) {
                g_controls_ui_svc = existing_ctrl;
            } else {
                (void)api->register_service(DT_CONTROLS_UI_SERVICE_NAME, DT_CONTROLS_UI_API_VERSION, &g_vf_controls_ui_vtable);
                g_controls_ui_svc = &g_vf_controls_ui_vtable;
            }
        }
        // If standalone engine-sounds (priority 45) is not loaded, publish VF's embedded engine synth
        // under "dt.engine_sounds" v1 so third-party vehicle/audio plugins can register custom banks too.
        if (g_vf.audio.svc == nullptr) {
            uint32_t existing_ver = 0u;
            const void* existing_eng = (DT_HOST_HAS_FIELD(api, query_service) && api->query_service)
                ? api->query_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &existing_ver)
                : nullptr;
            if (!existing_eng) {
                (void)api->register_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &g_vf_engine_svc_vtable);
            }
        }
    }

    if (api->log) {
        api->log(DT_LOG_INFO, kLogTag,
                 "Dirt Town Vehicle Framework v" DT_VEHICLE_FRAMEWORK_VERSION " initialized (Jolt Dynamic Chassis, Embedded 48 kHz Engine+SFX Mixer, Multi-Roller Tracks, 16p MP)");
    }
    return DT_MOD_OK;
}

} // extern "C"
