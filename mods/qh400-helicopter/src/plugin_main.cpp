/* Dirt Town Quartz QH-400 Utility Helicopter — Standalone Runtime Plugin (qh400_heli.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590, Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849 & 27140130 (stock dirttown.exe SHA-256 verified at load).
 */

#include "dt_avatar_tools.h"
#include "dt_control_settings_file.h"
#include "dt_controls_ui_api.h"
#include "dt_ground_query.h"
#include "dt_heavy_shaders_api.h"
#include "dt_mod_api.h"
#include "dt_temporal_mv_api.h"
#include "dt_vehicle_framework_api.h"
#include "qh400_async_assets.h"
#include "qh400_audio.h"
#include "qh400_bindings.h"
#include "qh400_controls_ui.h"
#include "qh400_hud.h"
#include "qh400_math.h"
#include "qh400_mesh_format.h"
#include "qh400_pool.h"
#include "qh400_pose.h"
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
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __builtin_memcpy_inline(d + i, &w, sizeof(w));
    }
    for (; i < n; ++i) d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d == s || n == 0u) return dst;
    if (d < s || d >= s + n) {
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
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
        while (i > 0u) {
            --i;
            d[i] = s[i];
        }
    }
    return dst;
}

// Direct Win32 kernel32 imports
__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);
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

struct Qh400BuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    bool terrain_writes_normal;
    uint32_t jolt_set_active;
    uint32_t avatar_seat_sync;
    uint32_t settings_dir;
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t menu_open_flag;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    int32_t imgui_delta;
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
    uint32_t serialize_save_site;
    uint32_t serialize_save_target;
    uint32_t world_compute_site_sig;
    uint32_t off_world_site_dir;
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
    uint32_t off_world_fp_machine;
    uint32_t off_world_machine_active;
    uint32_t off_world_local_slot;
    uint32_t off_world_slot_table;
    uint32_t walker_stride;
    uint32_t off_avatar_jolt_body;
    uint32_t off_avatar_pos;
    uint32_t off_avatar_riding;
    uint32_t renderer_tail_delta;
    uint32_t off_world_hand_coil;
    uint32_t off_world_chains;
    uint32_t chain_solver_entry_stride;
    uint32_t off_chain_solver_entries;
    uint32_t off_chain_entry_seg_lens;
    uint32_t world_chain_stride;
    uint32_t phys_add_body;
    uint32_t phys_destroy_body;
    uint32_t phys_set_body_xform;
    uint32_t phys_get_chain_solver;
    uint32_t phys_add_compound_child;
    uint32_t phys_raycast_world;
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
    uint32_t chain_validate_sites[12];
    uint32_t render_interp_alpha;
    uint32_t fixed_dt;
    uint32_t off_avatar_anim_timer;
    uint32_t jolt_get_body_interface;
    uint32_t jolt_body_is_active;
    uint32_t mesh_draw_main_shadow_site;
    uint32_t mesh_draw_cab_shadow_site;
    uint32_t mesh_draw_target;
    uint32_t off_vtable_get_seat_pose;
    bool vec_size_abi;
    uint32_t off_world_chain_state;
};

constexpr Qh400BuildTable kBuild27700264 = {
    0xBEA9B4u, 0xC372D0u, 0xC39170u, true, 0x4E5100u, 0x610540u, 0x7E56E0u, 0xABDBB0u, 0x14u, 0x1B5AD30u,
    -0x51440, 0x665C0u, -0x50A00, 0x120DEA0u, 0x12885E0u, 0x1246060u, 0x120E050u,
    0x922F74u, 0x907090u, 0xBFEAC1u, 0xBF69D0u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u}, 0x17515B0u,
    0x545C58u, 0x542760u, 0xFA4360u, 0x3F90u,
    0x10A44ADu, 0xDAFA00u, 0x10A44B5u, 0xCB3010u, 0x10A4DEAu, 0xD8BA40u, 0x10A4690u, 0xC5C290u,
    0xC5C413u, 0x61A15Du, 0x61B7E5u, 0x618AB0u, 0xC5C463u,
    0x1183195u, 0x1174060u, 0x117459Du, 0x1176FD3u, 0x1174CB3u,
    0x1179738u, 0x120EB80u, 0x118D87Fu, 0x125A8D0u,
    0x1183870u, 0x1FE40u,
    0x2C60u, 0xEF80u, 0x11750u, 0x11820u, 0x11A4Cu, 0x11A50u, 0x11A60u, 0x11C68u, 0x11B14u, 0x11B18u, 0x7260u,
    0x1058u, 0x1140u, 0x1204u, 0x68u,
    0x120u, 0x0u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4DE800u, 0x4FB5D0u, 0x4E1080u, 0x4EB500u, 0x4EE9D0u, 0x4ECEB0u,
    0x1644720u, 0x1976850u, 0x194CA80u,
    0x1CFA250u, 0x1CFA180u, 0x1CF9830u,
    0x1B24D70u, 0x1B24C90u,
    0xD222E5u, 0xD0F5F0u,
    0xD09310u, 3u, {0xD0967Du, 0xD0976Du, 0xD34A14u, 0u},
    0xD13AD0u, {0xD145FEu, 0xD14616u, 0xD1545Cu, 0xD15909u, 0xD21C1Au, 0xD353C9u, 0xD353E0u, 0xD36BD3u, 0xD3F6E2u, 0xD3F7A2u, 0xD406C6u, 0xD40787u},
    0x1B4A7E0u, 0x1B5AD90u, 0x17D8u,
    0x4E6FB0u, 0x15CECE0u,
    0xC00BD7u, 0xC01248u, 0xBE26F0u,
    0x160u,
    true,
    0xDF60u,
};

constexpr Qh400BuildTable kBuild27634278 = {
    0xC473F4u, 0xCA3830u, 0xCA56D0u, true, 0x4C08B0u, 0x5EF060u, 0x7E7BE0u, 0xB2E100u, 0x14u, 0x1CC7330u,
    0x893A0, 0x1D2B80u, 0x89DC0, 0x12E5540u, 0x1369100u, 0x13202F0u, 0x12E56F0u,
    0x95AA07u, 0x92B620u, 0xC676B8u, 0xC4FCB0u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u}, 0x182BD70u,
    0x5247AEu, 0x5212C0u, 0x10660B0u, 0x3FF8u,
    0x1167D75u, 0xE263D0u, 0x1167D7Du, 0xD1FA50u, 0x11686EAu, 0xDFF050u, 0x1167F76u, 0xCC1E60u,
    0xCC1FDFu, 0x5F873Fu, 0x5FA076u, 0x5F7380u, 0xCC2033u,
    0x1259A7Eu, 0x1249DF0u, 0x124A336u, 0x124A412u, 0x124A7A9u,
    0x1250657u, 0x12E6260u, 0x1264DBFu, 0x132E390u,
    0x125A190u, 0x21FE0u,
    0x2D10u, 0xEFD0u, 0x117A0u, 0x11870u, 0x11A84u, 0x11A88u, 0x11A98u, 0x11C88u, 0x11B34u, 0x11B38u, 0x7260u,
    0x1060u, 0x1140u, 0x1200u, 0x68u,
    0x120u, 0x0u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4BA730u, 0x4D7240u, 0x4BD010u, 0x4C2D10u, 0x4C8290u, 0x4C47F0u,
    0x171EEE0u, 0x1A982D0u, 0x1A6E1D0u,
    0x1E6BDB0u, 0x1E6BCE0u, 0x1E6B210u,
    0x1C97560u, 0x1C97480u,
    0xD93674u, 0xD8CEB0u,
    0xD79A80u, 3u, {0xD79DEDu, 0xD79EDDu, 0xDA5A55u, 0u},
    0xD83AB0u, {0xD84670u, 0xD84688u, 0xD8551Cu, 0xD859CBu, 0xD92FEEu, 0xDA7468u, 0xDA747Fu, 0xDA8D13u, 0xDB11EBu, 0xDB1262u},
    0x1CB68C0u, 0x1CC7390u, 0x17D8u,
    0x4C0CD0u, 0x16A94A0u,
    0xC6959Cu, 0xC699D5u, 0xC40790u,
    0x160u,
    true,
    0xDFA0u,
};

constexpr Qh400BuildTable kBuild27601761 = {
    0xC417B4u, 0xCA8C20u, 0xCAA890u, true, 0x4BA3F0u, 0x5E75F0u, 0x7E0120u, 0xB27680u, 0x14u, 0x1CA2330u,
    0x67360, 0x1ADB60u, 0x67D80, 0x12C3500u, 0x13470C0u, 0x12FE2B0u, 0x12C36B0u,
    0x952F17u, 0x9237E0u, 0xC61948u, 0xC4A070u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u}, 0x1809D30u,
    0x51E2AEu, 0x51ADC0u, 0x1062440u, 0x5548u,
    0x11443F2u, 0xD5E860u, 0x11443FAu, 0xD60870u, 0x1144D9Fu, 0xE37B30u, 0x11445F6u, 0xCD7820u,
    0xCD799Bu, 0x5F0CCFu, 0x5F2606u, 0x5EF910u, 0xCD79EDu,
    0x12373BEu, 0x1227730u, 0x1227C76u, 0x1227D52u, 0x12280E9u,
    0x122DF97u, 0x12C4220u, 0x1242AAEu, 0x130C350u,
    0x1237AD0u, 0x21FE0u,
    0x4260u, 0x10D10u, 0x134E0u, 0x135B0u, 0x139ACu, 0x139B0u, 0x139C0u, 0x13BC8u, 0x13A74u, 0x13A78u, 0x7260u,
    0x1060u, 0x1140u, 0x1200u, 0x68u,
    0xF738u, 0xF6B0u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4B43B0u, 0x4D0D60u, 0x4B6080u, 0x4BC7F0u, 0x4C1D90u, 0x4BE2C0u,
    0x16FCEA0u, 0x1A74B90u, 0x1A4AA90u,
    0x1E448B0u, 0x1E447E0u, 0x1E43D10u,
    0x1C73EA0u, 0x1C73DC0u,
    0xDCB33Du, 0xDC5190u,
    0xDA9F20u, 4u, {0xDB9EDEu, 0xDBA05Fu, 0xDBA14Du, 0xDBB48Eu},
    0xDB64D0u, {0xDB701Cu, 0xDB74BCu, 0xDB76C9u, 0xDB76DFu, 0xDC9B76u, 0xDDC6C3u, 0xDDC6DAu, 0xDDDEF3u, 0xDE547Bu, 0xDE54F2u},
    0x1C918C0u, 0x1CA2390u, 0x17D8u,
    0x4BA7C0u, 0x1687460u,
    0xC6392Eu, 0xC63D5Bu, 0xC39810u,
    0x160u,
    true,
    0u,
};

constexpr Qh400BuildTable kBuild27535554 = {
    0xC9D1F4u, 0xD17C40u, 0xD196A0u, true, 0x4B18E0u, 0x5F4760u, 0x7FF580u, 0xB83820u, 0x14u, 0x1D296B0u,
    0xD9FE0, 0x234FA0u, 0xDAA00, 0x133C440u, 0x13BE2D0u, 0x137AAF0u, 0x133C5F0u,
    0x973FA7u, 0x946BB0u, 0xCBAA98u, 0xCA4230u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u}, 0x187C9B0u,
    0x50F76Eu, 0x50C280u, 0x10DA490u, 0x5D20u,
    0x11B9332u, 0xDCE070u, 0x11B933Au, 0xDD0080u, 0x11B9CDFu, 0xEA53E0u, 0x11B9536u, 0xD43800u,
    0xD4397Bu, 0x5FDBF9u, 0x5FF86Cu, 0x5FC950u, 0xD439C6u,
    0x12AEBCEu, 0x129EB10u, 0x129F0F6u, 0x129F1D2u, 0x129F569u,
    0x12A5589u, 0x133CF80u, 0x12BA0FEu, 0x1387960u,
    0x12AF2E0u, 0x25BC0u,
    0x4A40u, 0x125B0u, 0x15690u, 0x15760u, 0x15B5Cu, 0x15B60u, 0x15B70u, 0x15D68u, 0x15C14u, 0x15C18u, 0x7260u,
    0x1048u, 0x1140u, 0x1200u, 0x68u,
    0x10FF8u, 0x10F70u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4ABCA0u, 0x4C7400u, 0x4AE1A0u, 0x4B3C70u, 0x4B8D80u, 0x4B5780u,
    0x176FB20u, 0x1AF7190u, 0x1ACCF10u,
    0x1F1CF50u, 0x1F1CE80u, 0x1F1C3D0u,
    0x1CFAA80u, 0x1CFA9A0u,
    0xE50FDDu, 0xE3F210u,
    0xE17AE0u, 4u, {0xE2A57Eu, 0xE2A6FFu, 0xE2A7EDu, 0xE39DBEu},
    0xE24950u, {0xE253FCu, 0xE2589Cu, 0xE25AA9u, 0xE25ABFu, 0xE421C3u, 0xE421DAu, 0xE439F3u, 0xE47883u, 0xE478FAu, 0xE4F816u},
    0x1D179A0u, 0x1D29710u, 0x17D8u,
    0x4B1CA0u, 0x16FA0E0u,
    0xCBCC84u, 0xCBC98Fu, 0xC950B0u,
    0x158u,
    true,
    0u,
};

constexpr Qh400BuildTable kBuild27489676 = {
    0xCC1FB4u, 0xD412E0u, 0xD42230u, true, 0x48A2A0u, 0x5CAB60u, 0x7F6630u, 0xBA34C0u, 0x14u, 0x1D286B0u,
    0x139E60, 0x233F80u, 0x13A880, 0x139AE40u, 0x1419730u, 0x13DB330u, 0x139AFF0u,
    0x98E077u, 0x95B020u, 0xCE3BC2u, 0xCC9530u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u}, 0x18DC830u,
    0x4E81DEu, 0x4E4DA0u, 0x11366A0u, 0x5D90u,
    0x1222D5Fu, 0xDFBC40u, 0x1222D67u, 0xDFE1E0u, 0x1224204u, 0xED55B0u, 0x1222F50u, 0xD68F20u,
    0xD690ADu, 0x5D44E0u, 0x5D7769u, 0x5D2E20u, 0xD690F7u,
    0x1316B4Eu, 0x1306B70u, 0x1307156u, 0x13072E7u, 0x1307689u,
    0x130D431u, 0x139B980u, 0x13220F6u, 0x13E7740u,
    0x1317260u, 0x1FB50u,
    0x4AB0u, 0x122F0u, 0x153D0u, 0x154A0u, 0x1589Cu, 0x158A0u, 0x158B0u, 0x15AA8u, 0x15954u, 0x15958u, 0x7240u,
    0x1028u, 0x1120u, 0x11E0u, 0x68u,
    0x10D38u, 0x10CB0u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x4846F0u, 0x49F760u, 0x487090u, 0x48C8A0u, 0x4926C0u, 0x48E410u,
    0x17CF9A0u, 0x1AC7050u, 0x1A9CDD0u,
    0x1F1CD30u, 0x1F1CC60u, 0x1F1C1B0u,
    0x1CFCED0u, 0x1CFCDF0u,
    0xE74B7Cu, 0xE741B0u,
    0xE48150u, 4u, {0xE5C14Eu, 0xE5C2CFu, 0xE5C3BDu, 0xE5D9F4u},
    0xE78000u, {0xE78AFCu, 0xE78F9Cu, 0xE7AC39u, 0xE7AC50u, 0xE7BCE7u, 0xE7BCFEu, 0xE813DAu, 0xE81D87u, 0xE85E70u, 0u},
    0x1D169A0u, 0x1D28710u, 0x17B8u,
    0x48A8C0u, 0x1759F60u,
    0xCE5D97u, 0xCE634Du, 0xCB9810u,
    0x158u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27427751 = {
    0xCB78E4u, 0xD35660u, 0xD365B0u, true, 0x47FEE0u, 0x5C08E0u, 0x7EC4B0u, 0xB98BA0u, 0x14u, 0x1D11670u,
    0x124220, 0x21CF80u, 0x1244C0, 0x1385200u, 0x1403AF0u, 0x13C56F0u, 0x13853B0u,
    0x983917u, 0x9501A0u, 0xCD949Cu, 0xCBEE70u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u}, 0x18C6470u,
    0x4DDDDEu, 0x4DA9A0u, 0x1124020u, 0x5D70u,
    0x120D4BFu, 0xDF00C0u, 0x120D4C7u, 0xDF2660u, 0x120E744u, 0xEC5AF0u, 0x120D6B0u, 0xD5E6A0u,
    0xD5E82Du, 0x5CA260u, 0x5CD4B9u, 0x5C8BA0u, 0xD5E877u,
    0x1300D7Eu, 0x12F0CF0u, 0x12F12D6u, 0x12F1467u, 0x12F184Eu,
    0x12F7722u, 0x1385D40u, 0x130C4F6u, 0x13D1B00u,
    0x1301490u, 0x1D880u,
    0x4A90u, 0x12290u, 0x15320u, 0x153F0u, 0x157ECu, 0x157F0u, 0x15800u, 0x15A08u, 0x158B4u, 0x158B8u, 0x7200u,
    0xFE8u, 0x10E0u, 0x11A0u, 0x60u,
    0x10CF8u, 0x10C70u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x47A330u, 0x47C1E0u, 0x47CCD0u, 0x4824E0u, 0x488300u, 0x484050u,
    0x17B95E0u, 0x1AB0790u, 0x1A86510u,
    0x1F04A70u, 0x1F049A0u, 0x1F03EF0u,
    0x1CE5A90u, 0x1CE59B0u,
    0xE6475Cu, 0xE63DF0u,
    0xE37ED0u, 4u, {0xE4BFCEu, 0xE4C14Fu, 0xE4C23Du, 0xE4D874u},
    0xE67BA0u, {0xE686FCu, 0xE68B9Cu, 0xE6A9A9u, 0xE6A9BFu, 0xE6BA07u, 0xE6BA1Eu, 0xE710DAu, 0xE71A87u, 0xE75B70u, 0u},
    0x1CFF9A0u, 0x1D116D0u, 0x1778u,
    0x480500u, 0x1743BA0u,
    0xCDBA23u, 0xCDBCD6u, 0xCAF150u,
    0x158u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27397682 = {
    0xCA7FA4u, 0xD25AA0u, 0xD269F0u, true, 0x474340u, 0x5B3820u, 0x7DEC70u, 0xB89460u, 0x14u, 0x1CEE5B0u,
    0x102920, 0x1F9EC0u, 0x102BC0, 0x136B780u, 0x13E21F0u, 0x13A40F0u, 0x136B930u,
    0x975497u, 0x9425C0u, 0xCC9B5Cu, 0xCAF530u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u}, 0x18A4B70u,
    0x4D145Eu, 0x4CE020u, 0x110F3E0u, 0x5D58u,
    0x11F319Fu, 0xDDF300u, 0x11F31A7u, 0xDE18A0u, 0x11F43E0u, 0xEB4D30u, 0x11F3390u, 0xD4EAE0u,
    0xD4EC6Du, 0x5BD1A0u, 0x5C03F9u, 0x5BBAE0u, 0xD4ECB7u,
    0x12E749Eu, 0x12D6B00u, 0x12D70E6u, 0x12D7277u, 0x12D765Eu,
    0x12DDEB3u, 0x136C2C0u, 0x12F2C36u, 0x13B01F0u,
    0x12E7BB0u, 0x1DB00u,
    0x4A90u, 0x12120u, 0x15170u, 0x15240u, 0x1563Cu, 0x15640u, 0x15650u, 0x15848u, 0x156F4u, 0x156F8u, 0x7200u,
    0xFE8u, 0x10E0u, 0x11A0u, 0x60u,
    0x10BD8u, 0x10B50u, 0x5E0u, 0xB8u, 0x1C0u, 0x420u,
    0x46ED60u, 0x470640u, 0x471130u, 0x476940u, 0x47C780u, 0x478490u,
    0x1797CE0u, 0x1A8E050u, 0x1A63DD0u,
    0x1EDFD30u, 0x1EDFC60u, 0x1EDF1B0u,
    0x1CC2B90u, 0x1CC2AB0u,
    0xE5393Cu, 0xE52F70u,
    0xE27110u, 4u, {0xE3B10Eu, 0xE3B28Fu, 0xE3B37Du, 0xE3C9B4u},
    0xE56DC0u, {0xE578BCu, 0xE57D5Cu, 0xE599F9u, 0xE59A10u, 0xE5AAA7u, 0xE5AABEu, 0xE605DAu, 0xE60F87u, 0xE65070u, 0u},
    0x1CDC900u, 0x1CEE610u, 0x1778u,
    0x474960u, 0x17222A0u,
    0xCCC0E3u, 0xCCC396u, 0xC9F810u,
    0x158u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27366926 = {
    0xC3FB24u, 0xCBC380u, 0xCBD2D0u, true, 0x43CDC0u, 0x578A20u, 0x794E30u, 0xB23860u, 0x14u, 0x1C39530u,
    0x615E0, 0x144E80u, 0x61780, 0x12DE280u, 0x13418B0u, 0x1303770u, 0x12DE430u,
    0x911B58u, 0x8F2980u, 0xC61804u, 0xC470B0u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u}, 0x1803730u,
    0x4997EEu, 0x4962C0u, 0x108A600u, 0x5CF0u,
    0x116913Fu, 0xD711C0u, 0x1169147u, 0xD73760u, 0x116A2E0u, 0xE3BD30u, 0x1169328u, 0xCE5960u,
    0xCE5AEDu, 0x5823A0u, 0x5855F9u, 0x580CE0u, 0xCE5B37u,
    0x125D4EEu, 0x124C4C0u, 0x124CAA6u, 0x124CC37u, 0x124D01Cu,
    0x12538FCu, 0x12DEDC0u, 0x1269E56u, 0x130F940u,
    0x125DC00u, 0x1D980u,
    0x4A20u, 0x11FF0u, 0x15040u, 0x15110u, 0x154ECu, 0x154F0u, 0x15500u, 0x15708u, 0x155B4u, 0x155B8u, 0x71E0u,
    0xFE0u, 0x10C0u, 0x1180u, 0x60u,
    0x10B18u, 0x10A90u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x437A20u, 0x439300u, 0x439DF0u, 0x43F3A0u, 0x445180u, 0x440EF0u,
    0x16F69A0u, 0x19E9C50u, 0x19BFB50u,
    0x1E20C10u, 0x1E20B40u, 0x1E20080u,
    0x1C0E890u, 0x1C0E7B0u,
    0xDE40FCu, 0xDE3730u,
    0xDB7B10u, 4u, {0xDCB8CEu, 0xDCBA4Fu, 0xDCBB3Du, 0xDCD174u},
    0xDE7580u, {0xDE807Cu, 0xDE851Cu, 0xDEA329u, 0xDEA33Fu, 0xDEB387u, 0xDEB39Eu, 0xDF0E5Au, 0xDF1807u, 0xDF58F0u, 0u},
    0x1C27900u, 0x1C39590u, 0x1758u,
    0x43D3E0u, 0x1680F60u,
    0xC638ACu, 0xC63F4Du, 0xC373A0u,
    0x148u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27314317 = {
    0xBE3FE4u, 0xC60440u, 0xC61390u, true, 0x403600u, 0x53D970u, 0x7468F0u, 0xACF400u, 0x14u, 0x1BCF430u,
    -0x5C60, 0xDADE0u, -0x5AC0, 0x1276800u, 0x12DA670u, 0x129C030u, 0x12769B0u,
    0x8BA428u, 0x8A2720u, 0xC05CC4u, 0xBEB570u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u}, 0x179C4F0u,
    0x460D7Eu, 0x45D890u, 0x102EF00u, 0x5CF0u,
    0x110D13Fu, 0xD15080u, 0x110D147u, 0xD17620u, 0x110E300u, 0xDDFA90u, 0x110D328u, 0xC897E0u,
    0xC8996Du, 0x5471E0u, 0x54A3F9u, 0x545C30u, 0xC899B7u,
    0x11FEF9Du, 0x11EEAC0u, 0x11EF072u, 0x11EF1FFu, 0x11EF5E4u,
    0x11F558Du, 0x1277340u, 0x120BAD6u, 0x12A8150u,
    0x11FF630u, 0x1EC80u,
    0x4A20u, 0x12670u, 0x156C0u, 0x15790u, 0x15B7Cu, 0x15B80u, 0x15B90u, 0x15D88u, 0x15C34u, 0x15C38u, 0x71E0u,
    0xFE0u, 0x10C0u, 0x1180u, 0x60u,
    0x11198u, 0x11110u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x3FE260u, 0x3FFB40u, 0x400630u, 0x405BE0u, 0x40B9C0u, 0x407730u,
    0x168F760u, 0x1981D10u, 0x1957C10u,
    0x1DB0370u, 0x1DB02A0u, 0x1DAF7E0u,
    0x1BA5BD0u, 0x1BA5AF0u,
    0xD87DDCu, 0xD87470u,
    0xD5B710u, 4u, {0xD6F60Eu, 0xD6F78Fu, 0xD6F87Du, 0xD70EB4u},
    0xD8B220u, {0xD8BD1Cu, 0xD8C1BCu, 0xD8DFE9u, 0xD8DFFFu, 0xD8F047u, 0xD8F05Eu, 0xD94B1Au, 0xD954C7u, 0xD995B0u, 0u},
    0x1BBD900u, 0x1BCF490u, 0x1758u,
    0x403C20u, 0x1619D20u,
    0xC07D6Cu, 0xC0840Du, 0xBDB860u,
    0x128u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27290801 = {
    0xBCC184u, 0xC541A0u, 0xC550F0u, true, 0x3F4B00u, 0x5236F0u, 0x72F7B0u, 0xAB75C0u, 0x14u, 0x1BBF470u,
    -0x14560, 0xCAE20u, -0x143C0, 0x1267F00u, 0x12CBD70u, 0x128D730u, 0x12680B0u,
    0x8A2628u, 0x88A920u, 0xBEDE84u, 0xBD3730u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u}, 0x178DBF0u,
    0x45227Eu, 0x44ED90u, 0x1020880u, 0x5CD0u,
    0x10FE4DDu, 0xD09780u, 0x10FE4E5u, 0xD0BD20u, 0x10FF680u, 0xDD2AF0u, 0x10FE6C8u, 0xC7DA80u,
    0xC7DC92u, 0x52CF60u, 0x530179u, 0x52B9B0u, 0xC7DCDCu,
    0x11F098Eu, 0x11E0520u, 0x11E0AD2u, 0x11E0C5Fu, 0x11E1044u,
    0x11E6FCDu, 0x1268A40u, 0x11FD316u, 0x1299850u,
    0x11F10A0u, 0x1EC40u,
    0x4A00u, 0x12650u, 0x156A0u, 0x15770u, 0x15B5Cu, 0x15B60u, 0x15B70u, 0x15D68u, 0x15C14u, 0x15C18u, 0x71C0u,
    0xFC0u, 0x10A0u, 0x1160u, 0x60u,
    0x11178u, 0x110F0u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x3EF760u, 0x409E00u, 0x3F1B30u, 0x3F70E0u, 0x3FCEC0u, 0x3F8C30u,
    0x1680E60u, 0x1971910u, 0x1947810u,
    0x1D9F110u, 0x1D9F040u, 0x1D9E580u,
    0x1B95DD0u, 0x1B95CF0u,
    0xD7AC3Cu, 0xD7A270u,
    0xD4E590u, 4u, {0xD6240Eu, 0xD6258Fu, 0xD6267Du, 0xD63CB4u},
    0xD7E0C0u, {0xD7EBBCu, 0xD7F05Cu, 0xD80E69u, 0xD80E7Fu, 0xD81EC7u, 0xD81EDEu, 0xD8799Au, 0xD88347u, 0xD8C010u, 0u},
    0x1BAD900u, 0x1BBF4D0u, 0x1738u,
    0x3F5120u, 0x160B420u,
    0xBEFF2Cu, 0xBF05CDu, 0xBC3A20u,
    0x120u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27267753 = {
    0xB92204u, 0xC1A0E0u, 0xC1B030u, true, 0x3BD800u, 0x4EB130u, 0x6F6870u, 0xA7DF40u, 0x14u, 0x1B7F450u,
    -0x53AE0, 0x8AE20u, -0x53940, 0x1225B40u, 0x128C830u, 0x124CF30u, 0x1225CF0u,
    0x869676u, 0x8517E0u, 0xBB3EC4u, 0xB997B0u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0x41AF7Eu, 0x417A90u, 0xFE5D40u, 0x5CB0u,
    0x10C2CBFu, 0xCCF100u, 0x10C2CC7u, 0xCD1500u, 0x10C4140u, 0xD98070u, 0x10C2EA8u, 0xC438C0u,
    0xC43AD2u, 0x4F49A0u, 0x4F7B76u, 0x4F33F0u, 0xC43B1Cu,
    0x11B463Du, 0x11A4260u, 0x11A4818u, 0x11A49A7u, 0x11A4E17u,
    0x11AAD0Du, 0x1226680u, 0x11C1156u, 0x125CD40u,
    0x11B4CD0u, 0x1EE80u,
    0x49E0u, 0x12630u, 0x15680u, 0x15750u, 0x15B3Cu, 0x15B40u, 0x15B50u, 0x15D48u, 0x15BF4u, 0x15BF8u, 0x71C0u,
    0xFC0u, 0x10A0u, 0x1160u, 0x60u,
    0x11158u, 0x110D0u, 0x5C0u, 0xB8u, 0x1C0u, 0x420u,
    0x3B8460u, 0x3B9D40u, 0x3BA830u, 0x3BFDE0u, 0x3C5BC0u, 0x3C1930u,
    0x16418E0u, 0x19325D0u, 0x19084D0u,
    0x1D5AB50u, 0x1D5AA80u, 0x1D59FC0u,
    0x1B55210u, 0x1B55130u,
    0xD402DCu, 0xD3F930u,
    0xD13DD0u, 4u, {0xD27C4Eu, 0xD27DCFu, 0xD27EBDu, 0xD2905Du},
    0xD43790u, {0xD4428Cu, 0xD4472Cu, 0xD463B9u, 0xD463CFu, 0xD47427u, 0xD4743Eu, 0xD4CF1Au, 0xD4D8C7u, 0xD51590u, 0u},
    0x1B6D900u, 0x1B7F4B0u, 0x1738u,
    0x3BDE20u, 0x15CBEA0u,
    0xBB5F6Cu, 0xBB660Du, 0xB89AA0u,
    0x118u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27184849 = {
    0xC0B044u, 0xC966A0u, 0xC97550u, false, 0x2FFFA0u, 0x44CE70u, 0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200, 0x780E0u, 0x73340, 0x12DDBA0u, 0x134D3B0u, 0x1308B90u, 0x12DDD50u,
    0x7C9336u, 0x7A1160u, 0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x35A0DEu, 0x356CE0u, 0x1063CC0u, 0x5B60u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u, 0x1152FF7u, 0xE06A80u, 0x1152343u, 0xCBE030u,
    0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
    0x1251010u, 0x1245410u, 0x12459ABu, 0x1245A40u, 0x1245E3Au,
    0x124C556u, 0x12DE6D0u, 0x1260416u, 0x131EEB0u,
    0x1251740u, 0x19550u,
    0x48C0u, 0x12010u, 0x14E10u, 0x14EE0u, 0x152ECu, 0x152F0u, 0x15300u, 0x15508u, 0x153B4u, 0x153B8u, 0x6F80u,
    0xDA0u, 0xE80u, 0xF40u, 0x48u,
    0x10EF8u, 0x10E70u, 0xBE0u, 0xA0u, 0x178u, 0x3A0u,
    0x2FAB00u, 0x2FC3C0u, 0x2FCF70u, 0x302580u, 0x308BC0u, 0x3040D0u,
    0x1708560u, 0x195DC90u, 0x1933B90u,
    0x1D5DA60u, 0x1D5D990u, 0x1D5CF60u,
    0x1B43CD0u, 0x1B43BF0u,
    0xDC516Cu, 0xDB4C30u,
    0xD89E10u, 4u, {0xDA066Eu, 0xDA07EFu, 0xDA08DDu, 0xDA1A7Du},
    0xD987B0u, {0xD9942Cu, 0xD995D2u, 0xD995E9u, 0xD9C15Cu, 0xDB72A7u, 0xDB72BEu, 0xDB8B3Cu, 0xDBF5E3u, 0xDBF671u, 0xDC3968u},
    0x1B596A0u, 0x1B6B050u, 0x1518u,
    0x3005C0u, 0x1692B20u,
    0xC2A0EBu, 0xC2F30Fu, 0xC02D70u,
    0x118u,
    false,
    0u,
};

constexpr Qh400BuildTable kBuild27140130 = {
    0xBC57C4u, 0xC4E680u, 0xC4F530u, false, 0x2E2A20u, 0x42A9B0u, 0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0, 0x0u, 0, 0x126B6E0u, 0x12DA670u, 0x1296150u, 0x126B890u,
    0x797EE4u, 0x7726A0u, 0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x33C75Eu, 0x339360u, 0x0u, 0x0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u, 0x10F4C2Au, 0xDB3E00u, 0x10F3F60u, 0xC74C30u,
    0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
    0x11E68D0u, 0x11DAE20u, 0x11DB3BEu, 0x11DB458u, 0x11DB85Cu,
    0x11E1E7Au, 0x126C210u, 0x11F3C13u, 0x12AC810u,
    0x11E7028u, 0x19520u,
    0x4890u, 0x11DD0u, 0x14B90u, 0x14C60u, 0x1506Cu, 0x15070u, 0x15080u, 0x15288u, 0x15134u, 0x15138u, 0x6F60u,
    0xD80u, 0xE60u, 0xF20u, 0x0u,
    0x10D58u, 0x10CD0u, 0xBC0u, 0xA0u, 0x178u, 0x3A0u,
    0x2DD580u, 0x2F89C0u, 0x2DF9F0u, 0x2E5000u, 0x2EB640u, 0x2E6B50u,
    0x1695220u, 0x18E9350u, 0x18BF250u,
    0x1CDC5C0u, 0x1CDC4F0u, 0x1CDBAC0u,
    0x1ACC650u, 0x1ACC570u,
    0xD7319Cu, 0xD727D0u,
    0xD3EE50u, 3u, {0xD578BFu, 0xD579ADu, 0xD5A01Du, 0u},
    0xD4E870u, {0xD4F48Cu, 0xD4F632u, 0xD4F649u, 0xD528CCu, 0xD584E8u, 0xD5C7A4u, 0xD5C7BBu, 0xD5E1F1u, 0xD61713u, 0xD617A1u},
    0x1AE1680u, 0x1AF2EF0u, 0x14F8u,
    0x2E3040u, 0x161F7E0u,
    0xBE376Au, 0xBE7819u, 0xBBD230u,
    0x118u,
    false,
    0u,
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

using MachineGetSeatPoseFn = uint8_t (WIN_ABI *)(void*, qh_pose::DtSeatPoseOut*);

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
using MeshDrawFn = void (WIN_ABI *)(void*, void*, void*, void*, const float*, const double*, uint64_t, float, void*, uint64_t);
using ImGuiRenderFn = void (WIN_ABI *)();
using SerializeSaveFn = void* (WIN_ABI *)(const uint8_t*, void*);
using WorldComputeSiteSigFn = uint64_t (WIN_ABI *)(void*);
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using AvatarWorldFn = void (WIN_ABI *)(void*);
using WalkerStepFn = void (WIN_ABI *)(void*, float, uint8_t);
using ControlsPanelFn = uint64_t (WIN_ABI *)(void*, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using ControlsScrollEndFn = void (WIN_ABI *)(void*);
using ControlsAutoShowingFn = int32_t (WIN_ABI *)(void*);
using ControlsResetConfirmFn = void (WIN_ABI *)(void*);
using BeginComboFn = bool (WIN_ABI *)(const char*, const char*, int);
using EndComboFn = void (WIN_ABI *)();
using SetCursorFn = void (WIN_ABI *)(const qh_hud::Vec2&);
using JoltSetActiveFn = void (WIN_ABI *)(void*, uint32_t, uint8_t);
using JoltGetBiFn = void* (WIN_ABI *)(void*);
using JoltBodyIsActiveFn = uint8_t (WIN_ABI *)(void*, const uint32_t*);
using AvatarSeatSyncFn = void (WIN_ABI *)(void*, void*, float, const void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using GetSettingsFn = const void* (WIN_ABI *)();

using SdlPollEventFn = bool (WIN_ABI *)(void*);
using SdlGetKbdStateFn = const bool* (WIN_ABI *)(int*);
using SdlGetGamepadsFn = uint32_t* (WIN_ABI *)(int*);
using SdlOpenGamepadFn = void* (WIN_ABI *)(uint32_t);
using SdlCloseGamepadFn = void (WIN_ABI *)(void*);
using SdlGetGamepadAxisFn = int16_t (WIN_ABI *)(void*, int);
using SdlGetGamepadBtnFn = bool (WIN_ABI *)(void*, int);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t, const SdlAudioSpec*, void*, void*);
using SdlPutAudioDataFn = bool (WIN_ABI *)(void*, const void*, int);
using SdlResumeAudioFn = bool (WIN_ABI *)(void*);
using SdlGetAudioQueuedFn = int (WIN_ABI *)(void*);
using SdlClearAudioFn = bool (WIN_ABI *)(void*);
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

// Base marker for up to kMaxHelis (16) simultaneous helicopters: 0x40514800..0x4051480F
constexpr int32_t kHeliObjMarker = 0x40514800;
constexpr DtHeliAttachSpec kHeliAttach[5] = {
    {{ 0.000f, 0.255f,  0.000f}, { 0.0f, -1.0f,  0.0f}, "QH-400 Belly"},
    {{ 0.000f, 0.450f, -1.035f}, { 0.0f,  0.0f, -1.0f}, "QH-400 Front"},
    {{ 0.000f, 0.450f,  0.855f}, { 0.0f,  0.0f,  1.0f}, "QH-400 Rear"},
    {{-1.195f, 0.092f, -0.090f}, {-1.0f,  0.0f,  0.0f}, "QH-400 Left"},
    {{ 1.195f, 0.092f, -0.090f}, { 1.0f,  0.0f,  0.0f}, "QH-400 Right"},
};

using PhysAddBodyFn = uint32_t (WIN_ABI *)(void*, const void*, uint8_t);
using PhysDestroyBodyFn = void (WIN_ABI *)(void*, uint32_t);
using PhysSetBodyXformFn = void (WIN_ABI *)(void*, uint32_t, const double[4], const float[4]);
using PhysGetChainSolverFn = void* (WIN_ABI *)(void*);
using PhysAddCompoundChildFn = void (WIN_ABI *)(void*, const DtChildShapeDesc*);
using PhysRaycastWorldFn = uint8_t (WIN_ABI *)(void*, const double[4], const float[4], float, const DtRawVec<uint32_t>*, uint32_t);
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
char g_path_tmp2[1024]{};
char g_worker_path[1024]{}; // Worker-private path scratch for async mesh + WAV loading
char g_env_auto_spawn[32]{};
char g_toml_buf[8192]{};
uint8_t g_save_io_buf[256]{};
char g_audio_ui_label[96]{};
char g_refuel_ui_label[64]{};
int16_t g_audio_mix_buf[2048]{}; // 1024 stereo frames * 2 channels (L/R interleaved)

void host_log(uint32_t lvl, const char* msg) {
    if (g_host_api.log) g_host_api.log(lvl, kLogTag, msg);
}

qh_pool::HeliPool g_pool{};
qh::HeliBindings g_bindings{};
qh_ui::ControlsUiContext g_ctrl_ui{};
qh_gpu::HeliRenderer g_renderer{};
qh_audio::HeliAudioMixer g_audio{};
qh_hud::ImGuiApi g_ui{};
qh_assets::AsyncAssetLoader g_async_assets{};

void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_mesh_draw_main_shadow = nullptr;
void* g_orig_mesh_draw_cab_shadow = nullptr;
void* g_orig_imgui_render[4]{};
void* g_orig_serialize_save = nullptr;
void* g_orig_destroy_device = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_get_kbd_state = nullptr;
void* g_orig_avatar_draw_prep = nullptr;
void* g_orig_avatar_tool_draw_prep = nullptr;
void* g_orig_avatar_pose_prep = nullptr;
void* g_orig_avatar_world_step = nullptr;
struct SeatedPoseBinding {
    void* walker = nullptr;
    uint32_t machine_idx = 0xFFFFFFFFu;
    uint32_t heli_slot = 0u;
    int32_t seat_idx = 0;
    int32_t player_slot = -1;
    void** orig_vtable = nullptr;
    int32_t saved_riding = -1;
    uint8_t saved_active = 0u;
    bool vtable_swapped = false;
};
constexpr uint32_t kMaxSeatedCrew = qh_pool::kMaxHelis * 2u;
SeatedPoseBinding g_active_pose_crew[kMaxSeatedCrew]{};
uint32_t g_active_pose_crew_count = 0u;
SeatedPoseBinding g_draw_prep_crew[kMaxSeatedCrew]{};
constexpr size_t kHeliShadowVtableSlots = 128u;
MachineGetSeatPoseFn g_orig_machine_get_seat_pose = nullptr;
void** g_heli_orig_machine_vtable = nullptr;
void* g_heli_machine_vtable[kHeliShadowVtableSlots + 1u]{}; /* [0] = RTTI (orig[-1]), [1..128] = vtable slots */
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
void* g_orig_chain_validate[12]{};

PhysAddBodyFn g_phys_add_body = nullptr;
PhysDestroyBodyFn g_phys_destroy_body = nullptr;
PhysSetBodyXformFn g_phys_set_body_xform = nullptr;
PhysGetChainSolverFn g_phys_get_chain_solver = nullptr;
PhysAddCompoundChildFn g_phys_add_compound_child = nullptr;
PhysRaycastWorldFn g_phys_raycast_world = nullptr;
WorldComputeSiteSigFn g_world_compute_site_sig = nullptr;
JphShapeSettingsCreateFn g_jph_shape_create = nullptr;
JphSubDtorFn g_jph_shape_sub_dtor = nullptr;
JphSubDtorFn g_jph_bcs_dtor = nullptr;
uint64_t g_jph_static_compound_vtable = 0u;
uint64_t g_jph_compound_base_vtable = 0u;
JphFreeFn const* g_jph_free_slot = nullptr;
ExeAlignedAllocFn g_exe_aligned_alloc = nullptr;
ExeAlignedFreeFn g_exe_aligned_free = nullptr;

// Shared permanent Jolt shapes (refcount = 1 for plugin lifetime)
void* g_heli_jolt_shape = nullptr; // Layer 2 solid compound (skids + belly + cabin + roof + tail boom + fin)
void* g_heli_walk_shape = nullptr; // Layer 8 walkable decks (skid_step_l + skid_step_r)

// Inter-mod service bindings (optional; zero impact when absent)
const DtVehicleFrameworkApi* g_vf_api = nullptr;
const DtTemporalMvApi* g_temporal_mv_api = nullptr;
const DtControlsUiApi* g_controls_ui_svc = nullptr;

// Standalone sidecar persistence state (used only when vehicle-framework is absent)
uint32_t g_active_site_hash = 0u;
volatile uint32_t g_pending_standalone_save_hash = 0u;
bool g_standalone_sidecar_loaded = false;

// Local avatar tracking: keep persistent cached Jolt body ID reliably outside hook_avatar_world_step!
bool g_in_local_heli_avatar_step = false;
void* g_local_avatar_ptr = nullptr;
void* g_current_local_avatar = nullptr;
uint32_t g_step_avatar_jolt_id = 0xFFFFFFFFu;
uint32_t g_cached_local_avatar_jolt_id = 0xFFFFFFFFu;
float g_live_pad_axes[6]{};
uint32_t g_live_pad_buttons = 0u;
uint32_t g_live_mouse_mask = 0u;

DtTerrainQuery g_query_terrain{};
DtSurfaceHeightFn g_query_water = nullptr;
JoltSetActiveFn g_jolt_set_active = nullptr;
JoltGetBiFn g_jolt_get_bi = nullptr;
JoltBodyIsActiveFn g_jolt_body_is_active = nullptr;
AvatarSeatSyncFn g_avatar_seat_sync = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
const uint8_t* g_menu_open_flag = nullptr;
const float* g_render_interp_alpha = nullptr;
const float* g_fixed_dt = nullptr;

float read_engine_interp_alpha() {
    if (!g_render_interp_alpha) return 1.0f;
    const float a = *g_render_interp_alpha;
    return qh_pool::is_finite_f(a) ? qh::clampf(a, 0.0f, 1.0f) : 1.0f;
}

float read_engine_fixed_dt() {
    if (!g_fixed_dt) return 1.0f / 60.0f;
    const float dt = *g_fixed_dt;
    return (qh_pool::is_finite_f(dt) && dt > 0.001f && dt < 0.1f) ? dt : (1.0f / 60.0f);
}

SdlGetGamepadsFn g_sdl_get_gamepads = nullptr;
SdlOpenGamepadFn g_sdl_open_gamepad = nullptr;
SdlCloseGamepadFn g_sdl_close_gamepad = nullptr;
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
float g_summon_notice_time = 0.0f;
const char* g_summon_notice = nullptr;
uint32_t g_on_foot_stable_ticks = 0u;
bool g_poses_updated_this_frame = false;
float g_last_pose_alpha = 1.0f;
float g_last_night_factor = 0.0f;
int32_t g_board_seat_hint = 0;
void* g_last_world = nullptr;
uint64_t g_ui_frame_seq = 0u;
uint64_t g_controls_panel_frame = 0u;
dt_control_settings::FileState g_config_file{};
bool g_env_auto_spawn_checked = false;
bool g_asset_load_logged = false;
void* g_asset_thread = nullptr;
bool g_audio_attempted = false;
void* g_audio_stream = nullptr;
void* g_gamepad = nullptr;
uint32_t g_gamepad_id = 0u;
uint32_t g_gp_scan_counter = 0;
uint32_t g_prev_gp_buttons = 0;
bool g_pad_lb_used_as_mod = false;
bool g_capture_lb_pending = false;
bool g_logged_first_render = false;
void* g_owned_allocs[16]{};
size_t g_owned_alloc_count = 0u;

qh::Vec3d g_prev_listener_pos{0.0, 0.0, 0.0};
bool g_have_prev_listener_pos = false;

bool g_masked_kbd[512]{};
float g_acc_mouse_dx = 0.0f;        // Consumed in World::step for mouse-cyclic stick
float g_acc_mouse_dy = 0.0f;
float g_acc_cam_mouse_dx = 0.0f;    // Consumed in hook_update_camera for full-FPS camera orbit
float g_acc_cam_mouse_dy = 0.0f;
float g_acc_mouse_wheel = 0.0f;
bool g_mouse_lmb = false;
bool g_mouse_rmb = false;
float g_last_cam_yaw = 0.0f;
qh::Vec3d g_last_cam_pos{0.0, 0.0, 0.0};

struct PendingAudioLatch {
    bool trig_start = false;
    bool trig_stop = false;
    bool trig_strike = false;
    bool trig_switch = false;
    bool trig_door = false;
    bool trig_wiper = false;
    float touchdown_speed = 0.0f;
    float strike_intensity = 0.0f;
};
PendingAudioLatch g_pending_audio[qh_pool::kMaxHelis]{};

struct EdgeLatches {
    bool act[qh::ActionCount]{};
};
EdgeLatches g_edges{};

bool local_in_heli() {
    return g_pool.occupied() != nullptr;
}

bool str_eq(const char* a, const char* b) {
    if (!a || !b) return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return false;
        ++i;
    }
    return a[i] == b[i];
}

void cstr_append(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u) return;
    size_t n = 0;
    while (n < cap && dst[n]) ++n;
    size_t r = 0;
    while (src[r] && n + 1u < cap) dst[n++] = src[r++];
    if (n < cap) dst[n] = '\0';
}

void append_hex32(char* dst, size_t cap, uint32_t val) {
    static constexpr char kHex[] = "0123456789abcdef";
    char tmp[9];
    for (int i = 0; i < 8; ++i) {
        tmp[i] = kHex[(val >> ((7 - i) * 4)) & 0xFu];
    }
    tmp[8] = '\0';
    cstr_append(dst, cap, tmp);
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

bool read_config() {
    if (!g_slot_sdl_load_file || !*g_slot_sdl_load_file || !g_slot_sdl_free || !*g_slot_sdl_free
        || !build_config_path(g_path_tmp0)) {
        return false;
    }
    size_t bytes = 0;
    auto* raw = static_cast<const char*>(sdl_load_file(g_path_tmp0, &bytes));
    if (!raw) return dt_control_settings::file_missing(g_path_tmp0);
    g_bindings.load_from_toml(raw, bytes);
    sdl_free(const_cast<char*>(raw));
    g_pool.set_all_layouts(g_bindings.layout);
    return true;
}

void reset_control_settings() {
    g_bindings.reset_all(qh::ControlLayout::DualHand);
    g_pool.set_all_layouts(g_bindings.layout);
}

bool write_config() {
    if (!g_slot_sdl_save_file || !*g_slot_sdl_save_file || !g_slot_sdl_rename_path || !*g_slot_sdl_rename_path
        || !build_config_path(g_path_tmp0) || !build_config_path(g_path_tmp1, true)) {
        return false;
    }
    const size_t len = g_bindings.write_toml(g_toml_buf, sizeof(g_toml_buf));
    return len > 0 && sdl_save_file(g_path_tmp1, g_toml_buf, len) && sdl_rename_path(g_path_tmp1, g_path_tmp0);
}

void service_config() {
    if (g_config_file.needs_service()) {
        g_config_file.service(dt_control_settings::clock_ms(), read_config, reset_control_settings, write_config);
    }
}

void save_config() {
    g_config_file.changed();
    service_config();
}

void draw_pending_config_status() {
    if (!g_ui.draw_label || !g_ui.cursor || !g_ui.font_size || !g_ui.dummy) return;
    const float unit = g_ui.font_size();
    const qh_hud::Vec2 pos = g_ui.cursor();
    g_ui.draw_label(0, {pos.x, pos.y + unit * 0.25f}, "QH-400 settings unavailable. Retrying...", 0.0f, 0);
    g_ui.dummy({0.0f, unit * 1.4f});
}

uint32_t compute_world_site_hash(void* world) {
    if (!world) return 0u;
    if (g_build->off_world_site_dir == 0u) return qh_pool::kDefaultSiteHash;
    const auto* w = static_cast<const uint8_t*>(world);
    const char* name_ptr = *reinterpret_cast<const char* const*>(w + g_build->off_world_site_dir);
    size_t name_len = 0u;
    // 27535554 uses counted vectors but keeps the site's stored string length.
    if (g_build == &kBuild27601761 || g_build == &kBuild27634278 || g_build == &kBuild27700264) {
        if (name_ptr) {
            while (name_len < 4096u && name_ptr[name_len] != '\0') ++name_len;
        }
    } else {
        name_len = *reinterpret_cast<const size_t*>(w + g_build->off_world_site_dir + 8u);
    }
    const uint64_t site_uid = g_world_compute_site_sig ? g_world_compute_site_sig(world) : 0ull;
    return qh_pool::hash_site_identity(name_ptr, name_len, site_uid);
}

uint32_t extract_save_site_hash(const uint8_t* save_data) {
    if (!save_data) return 0u;
    if (g_build->off_world_site_dir == 0u) return qh_pool::kDefaultSiteHash;
    const char* name_ptr = *reinterpret_cast<const char* const*>(save_data + 0x00u);
    const size_t name_len = *reinterpret_cast<const size_t*>(save_data + 0x08u);
    const uint64_t site_uid = *reinterpret_cast<const uint64_t*>(save_data + 0x20u);
    return qh_pool::hash_site_identity(name_ptr, name_len, site_uid);
}

bool build_standalone_sidecar_paths(uint32_t site_hash, char* out_main, char* out_tmp, char* out_bak, size_t cap) {
    if (!g_settings_dir || site_hash == 0u) return false;
    const StockPath* sp = g_settings_dir();
    if (!sp || !sp->data || sp->length == 0u) return false;
    size_t n = sp->length < (cap - 48u) ? sp->length : (cap - 48u);
    for (size_t i = 0; i < n; ++i) out_main[i] = sp->data[i];
    out_main[n] = '\0';
    cstr_append(out_main, cap, "/dt_qh400_");
    append_hex32(out_main, cap, site_hash);
    out_tmp[0] = '\0';
    out_bak[0] = '\0';
    cstr_append(out_tmp, cap, out_main);
    cstr_append(out_bak, cap, out_main);
    cstr_append(out_main, cap, ".qhsave");
    cstr_append(out_tmp, cap, ".qhsave.tmp");
    cstr_append(out_bak, cap, ".qhsave.bak");
    return true;
}

qh::GroundSample query_ground_cb(double x, double z, float ref_y, void* user);

bool save_standalone_sidecar_to_disk(uint32_t site_hash) {
    if (g_vf_api != nullptr || site_hash == 0u) return false;
    if (!g_pool.slots[0].active || !g_pool.slots[0].heli.spawned) return false;
    if (!build_standalone_sidecar_paths(site_hash, g_path_tmp0, g_path_tmp1, g_path_tmp2, sizeof(g_path_tmp0))) {
        return false;
    }
    const size_t bytes = qh_pool::serialize_standalone_save(site_hash, g_pool.slots[0], g_save_io_buf, sizeof(g_save_io_buf));
    if (bytes == 0u) return false;
    if (!sdl_save_file(g_path_tmp1, g_save_io_buf, bytes)) return false;
    sdl_rename_path(g_path_tmp0, g_path_tmp2);
    const bool ok = sdl_rename_path(g_path_tmp1, g_path_tmp0);
    if (ok) {
        host_log(DT_LOG_INFO, "Saved standalone QH-400 sidecar state");
    }
    return ok;
}

bool load_standalone_sidecar_from_disk(uint32_t site_hash, void* world) {
    if (g_vf_api != nullptr || site_hash == 0u) return false;
    if (!build_standalone_sidecar_paths(site_hash, g_path_tmp0, g_path_tmp1, g_path_tmp2, sizeof(g_path_tmp0))) {
        return false;
    }
    auto try_file = [&](const char* path) -> bool {
        size_t len = 0u;
        auto* raw = static_cast<uint8_t*>(sdl_load_file(path, &len));
        if (!raw) return false;
        const bool ok = qh_pool::deserialize_standalone_save(
            raw, len, site_hash, g_pool.slots[0], g_bindings.layout, &query_ground_cb, world);
        sdl_free(raw);
        return ok;
    };
    const bool loaded = try_file(g_path_tmp0) || try_file(g_path_tmp2);
    if (loaded) {
        host_log(DT_LOG_INFO, "Restored standalone QH-400 sidecar state");
    }
    return loaded;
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

void* worker_read_file_cb(const char* path, size_t& out_size, void*) {
    return read_entire_file(path, out_size);
}

void worker_free_file_cb(void* ptr, void*) {
    if (ptr) VirtualFree(ptr, 0, kMemRelease);
}

void resolve_mod_dir_once() {
    if (g_mod_dir[0] == '\0' && g_hmodule) {
        uint32_t n = GetModuleFileNameA(g_hmodule, g_mod_dir, sizeof(g_mod_dir) - 1);
        g_mod_dir[n] = '\0';
        int last_sep = -1;
        for (int i = 0; g_mod_dir[i]; ++i) {
            if (g_mod_dir[i] == '\\' || g_mod_dir[i] == '/') last_sep = i;
        }
        if (last_sep >= 0) g_mod_dir[last_sep] = '\0';
    }
}

bool is_auto_spawn_enabled() {
    if (!g_env_auto_spawn_checked) {
        g_env_auto_spawn_checked = true;
        g_env_auto_spawn[0] = '\0';
        const uint32_t n = GetEnvironmentVariableA(
            "DT_QH400_AUTO_SPAWN", g_env_auto_spawn, static_cast<uint32_t>(sizeof(g_env_auto_spawn)));
        if (n == 0u || n >= sizeof(g_env_auto_spawn)) {
            g_env_auto_spawn[0] = '\0';
        }
    }
    return qh_assets::resolve_auto_spawn_flag(g_bindings.auto_spawn, g_env_auto_spawn);
}

uint32_t __stdcall asset_loader_thread_proc(void*) {
    g_async_assets.worker_run(
        g_mod_dir, &worker_read_file_cb, &worker_free_file_cb, nullptr,
        g_worker_path, sizeof(g_worker_path));
    return 0u;
}

void reap_finished_asset_thread() {
    if (g_asset_thread && WaitForSingleObject(g_asset_thread, 0u) == 0u) {
        CloseHandle(g_asset_thread);
        g_asset_thread = nullptr;
    }
}

void request_assets_async() {
    if (g_async_assets.load_state() != qh_assets::AssetLoadState::Unloaded) return;
    resolve_mod_dir_once();
    if (!g_async_assets.begin_loading()) return;

    void* th = CreateThread(nullptr, 0u, &asset_loader_thread_proc, nullptr, 0u, nullptr);
    if (th) {
        g_asset_thread = th;
        host_log(DT_LOG_INFO, "Started background loading of QH-400 mesh and 10 spatial WAVs");
    } else {
        // Fallback if OS thread creation fails: run synchronously so spawned helicopter still loads.
        g_async_assets.worker_run(
            g_mod_dir, &worker_read_file_cb, &worker_free_file_cb, nullptr,
            g_worker_path, sizeof(g_worker_path));
    }
}

void adopt_staged_assets_if_ready() {
    reap_finished_asset_thread();
    const auto st = g_async_assets.load_state();
    if (st == qh_assets::AssetLoadState::Staged) {
        bool mesh_ok = false;
        uint32_t loaded_wavs = 0u;
        if (g_async_assets.adopt_on_main(
                g_renderer.mesh, g_audio, g_owned_allocs, g_owned_alloc_count, 16u, &mesh_ok, &loaded_wavs)) {
            g_asset_load_logged = true;
            if (mesh_ok) {
                host_log(DT_LOG_INFO, "Adopted async assets/qh400_mesh.qh4m cleanly");
            } else {
                host_log(DT_LOG_ERROR, "Failed to load assets/qh400_mesh.qh4m from mod directory");
            }
            if (loaded_wavs > 0u) {
                host_log(DT_LOG_INFO, "Adopted async QH-400 48kHz stereo spatial audio bank");
            }
            reap_finished_asset_thread();
        }
    } else if (st == qh_assets::AssetLoadState::Failed && !g_asset_load_logged) {
        g_asset_load_logged = true;
        host_log(DT_LOG_ERROR, "Background load of QH-400 mesh/audio assets failed");
    }
}

void shutdown_asset_loader() {
    g_async_assets.request_cancel();
    if (g_asset_thread) {
        WaitForSingleObject(g_asset_thread, 5000u);
        CloseHandle(g_asset_thread);
        g_asset_thread = nullptr;
    }
    g_async_assets.release_staged(&worker_free_file_cb, nullptr);
}

void ensure_audio_stream() {
    if (g_audio_attempted) return;
    g_audio_attempted = true;
    if (!g_sdl_open_audio || !g_sdl_resume_audio) return;
    SdlAudioSpec spec{0x8010u /*SDL_AUDIO_S16*/, 2 /*Stereo*/, 48000};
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

void pump_pool_audio(const qh_audio::Listener3D& listener, bool muted) {
    // Zero overhead when no helicopter is active (or while background WAV loading is still in progress).
    if (!g_async_assets.is_ready()) return;
    if (g_pool.active_count() == 0u && !g_audio.has_any_pool_output()) return;

    const float game_vol = read_game_master_volume();
    const uint32_t pct = (g_bindings.audio_volume_pct > 150u) ? 150u : g_bindings.audio_volume_pct;
    const float user_vol = static_cast<float>(pct) * 0.01f;
    const bool eff_muted = muted || g_bindings.audio_muted || g_window_minimized;

    qh_audio::PoolAudioSource sources[qh_pool::kMaxHelis]{};
    uint32_t src_n = 0u;
    for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
        const auto& s = g_pool.slots[i];
        if (s.active && s.heli.spawned) {
            sources[src_n++] = {&s.heli, s.temporal_owner_id(i)};
        }
    }

    g_audio.update_pool(sources, src_n, listener, eff_muted, game_vol * user_vol);
    if (eff_muted && g_audio_stream && g_sdl_clear_audio
        && (!g_sdl_get_audio_queued || g_sdl_get_audio_queued(g_audio_stream) > 0)) {
        g_sdl_clear_audio(g_audio_stream);
    }
    if (!g_audio.has_any_pool_output()) return;
    // Lazy-open the 48 kHz stereo SDL AudioStream only when helicopter audio actually starts.
    if (!g_audio_stream) ensure_audio_stream();
    if (!g_audio_stream || !g_sdl_get_audio_queued || !g_sdl_put_audio) return;
    int queued = g_sdl_get_audio_queued(g_audio_stream);
    if (queued < 0) return;
    int chunks = 0;
    while (queued < 16384 && chunks < 3) { // ~85 ms buffer (48kHz stereo PCM16 = 192KB/s)
        g_audio.render_pcm16_stereo(g_audio_mix_buf, 1024u);
        g_sdl_put_audio(g_audio_stream, g_audio_mix_buf, static_cast<int>(sizeof(g_audio_mix_buf)));
        queued += static_cast<int>(sizeof(g_audio_mix_buf));
        ++chunks;
    }
}

inline void* world_physics(void* world) {
    if (!g_build || !qh_assets::is_aligned_user_ptr(world, 8u)) return nullptr;
    uint8_t* physics = static_cast<uint8_t*>(world) + g_build->off_world_physics;
    // Verify Physics::impl (+0x28) and JPH::PhysicsSystem (+0x38) are still live before any Jolt call.
    const auto* phys_inner = *reinterpret_cast<const uint8_t* const*>(physics + 0x28u);
    if (!qh_assets::is_aligned_user_ptr(phys_inner, 8u)) return nullptr;
    const auto* jph_sys = *reinterpret_cast<const uint8_t* const*>(phys_inner + 0x38u);
    if (!qh_assets::is_aligned_user_ptr(jph_sys, 8u)) return nullptr;
    return physics;
}

void destroy_slot_jolt_bodies(qh_pool::HeliSlot& s, void* world_hint) {
    void* w = (s.jolt_world != nullptr) ? s.jolt_world : world_hint;
    if (w && w == g_last_world) {
        void* physics = world_physics(w);
        if (physics) {
            auto release_body = [&](uint32_t body_id) {
                if (body_id == 0xFFFFFFFFu) return;
                if (g_jolt_set_active) g_jolt_set_active(physics, body_id, 0u);
                if (g_phys_destroy_body) g_phys_destroy_body(physics, body_id);
            };
            release_body(s.jolt_solid_body);
            release_body(s.jolt_walk_body);
        }
    }
    s.jolt_solid_body = 0xFFFFFFFFu;
    s.jolt_walk_body = 0xFFFFFFFFu;
    s.jolt_world = nullptr;
}

void clear_qh400_dynamic_lights() {
    if (!g_vf_api || !DT_VF_HAS_FIELD(g_vf_api, submit_external_dynamic_lights)
        || !g_vf_api->submit_external_dynamic_lights) {
        return;
    }
    g_vf_api->submit_external_dynamic_lights("qh400_helicopter", nullptr, 0u);
}

// Submit active QH-400 searchlights, top beacon, and belly strobe into Dirt Town's clustered Forward+
// lighting pipeline via dt.vehicle_framework v1.4 (no-op when standalone or running against < v1.4).
__attribute__((noinline)) void submit_qh400_dynamic_lights() {
    if (!g_vf_api || !DT_VF_HAS_FIELD(g_vf_api, submit_external_dynamic_lights)
        || !g_vf_api->submit_external_dynamic_lights) {
        return;
    }
    if (!g_in_gameplay || g_pool.active_count() == 0u) {
        g_vf_api->submit_external_dynamic_lights("qh400_helicopter", nullptr, 0u);
        return;
    }

    constexpr uint32_t kMaxSubmittedLights = 16u;
    DtVfDynamicLight lights[kMaxSubmittedLights]{};
    uint32_t count = 0u;

    const float searchlight_int = qh::lerpf(2.8f, 6.2f, g_last_night_factor);
    const qh::Vec3 searchlight_aim_local = qh::normalize(qh::Vec3{0.0f, -0.38f, -1.0f});
    const int32_t occ_idx = (g_pool.occupied() != nullptr) ? g_pool.occupied_slot : -1;
    const int32_t near_idx = g_pool.nearest_slot;

    auto emit_slot = [&](uint32_t slot_idx) {
        if (count >= kMaxSubmittedLights || slot_idx >= qh_pool::kMaxHelis) return;
        const auto& s = g_pool.slots[slot_idx];
        if (!s.active || !s.heli.spawned) return;

        const auto& heli = s.heli;
        const bool is_hero = (static_cast<int32_t>(slot_idx) == occ_idx);
        const uint8_t hero_flag = is_hero ? static_cast<uint8_t>(DT_VF_DYN_LIGHT_HERO) : 0u;
        // Lock emitters to the interpolated render pose so world cones track the rendered fuselage 1:1.
        const qh::Vec3d draw_pos = heli.display_pos();
        const qh::Mat3 draw_basis = heli.display_basis();

        auto push_spot = [&](const qh::Vec3& local_pos, const qh::Vec3& world_dir,
                             float r, float g, float b, float range_m,
                             float cos_inner, float cos_outer, uint8_t priority) {
            if (count >= kMaxSubmittedLights) return;
            const qh::Vec3 off = draw_basis.mul(local_pos);
            DtVfDynamicLight& l = lights[count++];
            l.world_pos[0] = draw_pos.x + static_cast<double>(off.x);
            l.world_pos[1] = draw_pos.y + static_cast<double>(off.y);
            l.world_pos[2] = draw_pos.z + static_cast<double>(off.z);
            l.world_dir[0] = world_dir.x;
            l.world_dir[1] = world_dir.y;
            l.world_dir[2] = world_dir.z;
            l.color_rgb[0] = r;
            l.color_rgb[1] = g;
            l.color_rgb[2] = b;
            l.range_m = range_m;
            l.cos_inner = cos_inner;
            l.cos_outer = cos_outer;
            l.priority = priority;
            l.flags = hero_flag;
        };

        auto push_omni = [&](const qh::Vec3& local_pos, float r, float g, float b,
                             float range_m, uint8_t priority) {
            if (count >= kMaxSubmittedLights) return;
            const qh::Vec3 off = draw_basis.mul(local_pos);
            DtVfDynamicLight& l = lights[count++];
            l.world_pos[0] = draw_pos.x + static_cast<double>(off.x);
            l.world_pos[1] = draw_pos.y + static_cast<double>(off.y);
            l.world_pos[2] = draw_pos.z + static_cast<double>(off.z);
            l.world_dir[0] = 0.0f;
            l.world_dir[1] = -1.0f;
            l.world_dir[2] = 0.0f;
            l.color_rgb[0] = r;
            l.color_rgb[1] = g;
            l.color_rgb[2] = b;
            l.range_m = range_m;
            l.cos_inner = -1.0f;
            l.cos_outer = -1.1f;
            l.priority = priority;
            l.flags = static_cast<uint8_t>(hero_flag | DT_VF_DYN_LIGHT_OMNI);
        };

        // Twin chin searchlights (-Z nose forward, +X starboard, +Y up; matches PART_BEAM_CONE_L/R)
        if (heli.landing_lights) {
            const qh::Vec3 aim_world = qh::normalize(draw_basis.mul(searchlight_aim_local));
            const uint8_t prio = is_hero ? 220u : 140u;
            const float sr = 1.0f * searchlight_int;
            const float sg = 0.96f * searchlight_int;
            const float sb = 0.85f * searchlight_int;
            push_spot({-0.23f, 0.94f, -2.646f}, aim_world, sr, sg, sb, 75.0f, 0.970296f, 0.882948f, prio);
            push_spot({ 0.23f, 0.94f, -2.646f}, aim_world, sr, sg, sb, 75.0f, 0.970296f, 0.882948f, prio);
        }

        // Top red rotating beacon (matches PART_LAMP_TOP_BEACON / PART_HALO_TOP_BEACON)
        const float beacon = heli.beacon_pulse();
        if (beacon > 0.05f) {
            const float b_int = 3.2f * beacon;
            push_omni({0.0f, 3.62f, 5.44f}, 1.0f * b_int, 0.12f * b_int, 0.08f * b_int,
                      14.0f, is_hero ? 190u : 110u);
        }

        // Belly double-flash white strobe (matches PART_LAMP_BELLY_STROBE / PART_HALO_BELLY_STROBE)
        const float strobe = heli.strobe_flash();
        if (strobe > 0.05f) {
            const float s_int = 4.5f * strobe;
            push_omni({0.0f, 0.57f, 0.36f}, 0.95f * s_int, 0.98f * s_int, 1.0f * s_int,
                      24.0f, is_hero ? 180u : 100u);
        }
    };

    // Pack the local player's occupied hero helicopter and nearest helicopter first under the 16-light cap.
    if (occ_idx >= 0) emit_slot(static_cast<uint32_t>(occ_idx));
    if (near_idx >= 0 && near_idx != occ_idx) emit_slot(static_cast<uint32_t>(near_idx));
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis && count < kMaxSubmittedLights; ++i) {
        if (static_cast<int32_t>(i) == occ_idx || static_cast<int32_t>(i) == near_idx) continue;
        emit_slot(i);
    }

    g_vf_api->submit_external_dynamic_lights("qh400_helicopter", count ? lights : nullptr, count);
}

// Clear world-bound runtime state when returning to the main menu or switching worlds/saves.
void reset_world_session() {
    g_in_gameplay = false;
    g_last_paused = false;
    g_last_world = nullptr;
    g_active_site_hash = 0u;
    __atomic_store_n(&g_pending_standalone_save_hash, 0u, __ATOMIC_RELEASE);
    g_standalone_sidecar_loaded = false;
    g_current_local_avatar = nullptr;
    g_local_avatar_ptr = nullptr;
    g_step_avatar_jolt_id = 0xFFFFFFFFu;
    g_cached_local_avatar_jolt_id = 0xFFFFFFFFu;
    g_in_local_heli_avatar_step = false;
    g_player_on_foot = false;
    g_prev_player_on_foot = false;
    g_on_foot_cooldown = 0.0f;
    g_summon_notice_time = 0.0f;
    g_on_foot_stable_ticks = 0u;
    g_poses_updated_this_frame = false;
    g_last_night_factor = 0.0f;
    g_board_seat_hint = 0;
    g_have_prev_listener_pos = false;
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;
    g_acc_cam_mouse_dx = 0.0f;
    g_acc_cam_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;
    g_mouse_lmb = false;
    g_mouse_rmb = false;
    g_live_mouse_mask = 0u;
    g_edges = {};
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis; ++i) g_pending_audio[i] = {};
    g_pool.reset_all(g_bindings.layout);
    clear_qh400_dynamic_lights();
    g_audio.stop_all();
    if (g_audio_stream && g_sdl_clear_audio) {
        g_sdl_clear_audio(g_audio_stream);
    }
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
    if (!user || !g_query_terrain.address) return gs;
    gs.ground_y = dt_sample_terrain_height(g_query_terrain, user, static_cast<float>(x), static_cast<float>(z), ref_y);
    if (g_query_water) {
        gs.water_y = g_query_water(user, static_cast<float>(x), static_cast<float>(z), ref_y);
    }
    return gs;
}

struct ObstacleProbeCtx {
    void* physics;
    uint32_t self_slot;
    uint32_t self_jolt_body;
};

qh::ObstacleHit query_world_obstacle_cb(const qh::Vec3d& origin, const qh::Vec3& dir, float max_dist, void* user) {
    qh::ObstacleHit out{};
    if (!user || max_dist <= 0.01f) return out;
    const auto* ctx = static_cast<const ObstacleProbeCtx*>(user);
    const qh::Vec3 ndir = qh::normalize(dir);

    // 1) Jolt narrow-phase raycast against static buildings/trees/rocks/walls & stock vehicles (excludes terrain heightfield & self!)
    // Uses a fast 5-step binary search (~3.1% interval precision, max 6 probes on hit, 1 on clear-air miss).
    if (ctx->physics && g_phys_raycast_world) {
        static const DtRawVec<uint32_t> kEmptyBodies{nullptr, nullptr, nullptr};
        const double orig_d4[4] = {origin.x, origin.y, origin.z, 0.0};
        const float dir_f4[4] = {ndir.x, ndir.y, ndir.z, 0.0f};
        auto probe_hits = [&](float dist) -> bool {
            return g_phys_raycast_world(ctx->physics, orig_d4, dir_f4, dist, &kEmptyBodies, ctx->self_jolt_body) != 0u;
        };
        out = qh::refine_obstacle_ray_fraction(probe_hits, max_dist, ndir);
    }

    // 2) Airframe-to-airframe separation against other active helicopters in the 16-slot co-op pool
    constexpr float kOtherHeliRadius = 2.85f;
    for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
        if (i == ctx->self_slot) continue;
        const auto& other = g_pool.slots[i];
        if (!other.active || !other.heli.spawned) continue;
        const qh::Vec3 oc{
            static_cast<float>(origin.x - other.heli.pos.x),
            static_cast<float>(origin.y - (other.heli.pos.y + 1.55)),
            static_cast<float>(origin.z - other.heli.pos.z),
        };
        const float b = qh::dot(oc, ndir);
        const float c = qh::dot(oc, oc) - kOtherHeliRadius * kOtherHeliRadius;
        const float disc = b * b - c;
        if (disc < 0.0f) continue;
        const float t = -b - qh::sqrtf_fast(disc);
        if (t >= 0.0f && t <= max_dist) {
            const float frac = t / max_dist;
            if (!out.hit || frac < out.fraction) {
                const qh::Vec3 hit_rel = oc + ndir * t;
                out.hit = true;
                out.fraction = frac;
                out.normal = qh::normalize(hit_rel);
            }
        }
    }
    return out;
}

void* find_local_avatar(void* world) {
    if (!g_build || !qh_assets::is_aligned_user_ptr(world, 8u)) return nullptr;
    const qh_assets::AvatarLookupOffsets off{
        g_build->off_world_walker_pool,
        g_build->off_world_slot_table,
        g_build->off_world_first_walker,
        g_build->off_world_local_slot,
        g_build->walker_stride,
        g_build->vec_size_abi,
    };
    void* walker = qh_assets::safe_find_local_avatar(world, off);
    if (walker) {
        g_current_local_avatar = walker;
        const uint32_t jid = *reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(walker) + g_build->off_avatar_jolt_body);
        if (jid != 0xFFFFFFFFu) g_cached_local_avatar_jolt_id = jid;
    }
    return walker;
}

uint32_t resolve_local_avatar_jolt_id(void* world) {
    if (g_cached_local_avatar_jolt_id != 0xFFFFFFFFu) return g_cached_local_avatar_jolt_id;
    if (world) {
        find_local_avatar(world);
    }
    return g_cached_local_avatar_jolt_id;
}

int32_t read_local_player_slot(void* world) {
    if (!g_build || !qh_assets::is_aligned_user_ptr(world, 8u)) return 0;
    int32_t lslot = *reinterpret_cast<const int32_t*>(
        static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
    return (lslot >= 0 && lslot < 16) ? lslot : 0;
}

// Mirrors Dirt Town's canonical on-foot check (World::is_local_player_on_foot):
// true only when control_mode == 2 and machines[active_machine] is the local walker.
// Prevents hijacking F while riding the dirtbike or any other stock vehicle near the heli.
bool is_world_player_on_foot(const void* world, const void* avatar) {
    if (!g_build) return false;
    return qh_assets::is_world_player_on_foot_layout(
        world,
        avatar,
        g_build->off_world_control_mode,
        g_build->off_world_active_machine,
        g_build->off_world_machines,
        g_build->vec_size_abi);
}

bool is_avatar_jolt_body_active(void* physics, const void* avatar) {
    if (!g_build || !physics || !qh_assets::is_aligned_user_ptr(avatar, 8u)
        || !g_jolt_get_bi || !g_jolt_body_is_active) {
        return false;
    }
    void* bi_owner = g_jolt_get_bi(physics);
    if (!qh_assets::is_aligned_user_ptr(bi_owner, 8u)) return false;
    void* body_iface = static_cast<uint8_t*>(bi_owner) + 0xF8u;
    const auto* body_id = reinterpret_cast<const uint32_t*>(
        static_cast<const uint8_t*>(avatar) + g_build->off_avatar_jolt_body);
    if (*body_id == 0xFFFFFFFFu) return false;
    return g_jolt_body_is_active(body_iface, body_id) != 0u;
}

bool can_board_heli_now() {
    if (local_in_heli() || !g_player_on_foot || g_on_foot_cooldown > 0.0f || g_on_foot_stable_ticks < 3u) return false;
    if (g_pool.nearest_slot < 0 || g_pool.nearest_dist >= kHeliBoardRadiusM) return false;
    const auto& s = g_pool.slots[g_pool.nearest_slot];
    if (!s.active || !s.heli.spawned) return false;
    return (s.seat_occupants[0] < 0) || (s.seat_occupants[1] < 0);
}

void sync_avatar_to_world_pos(void* avatar, void* physics, float dt, double wx, double wy, double wz, float yaw_rad) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    DtSeatXform xf{};
    float sy = qh::sinf_fast(yaw_rad);
    float cy = qh::cosf_fast(yaw_rad);
    // Right-handed homogeneous basis: r0 = up x fwd = (-cy, 0, -sy) so det([r0, r1, fwd]) == +1.
    xf.r0[0] = -cy;  xf.r0[2] = -sy;
    xf.r1[1] = 1.0f;
    xf.fwd[0] = sy;  xf.fwd[2] = -cy;
    xf.r3[3] = 1.0f;
    xf.pos[0] = wx;  xf.pos[1] = wy;  xf.pos[2] = wz;  xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, dt, &xf);
}

// Full 3D right-handed DtSeatXform sync matching stock avatar_world_step & qh400_pose.h!
void sync_avatar_to_heli_seat(void* avatar, void* physics, float fixed_dt, const qh::HeliState& heli, int32_t seat) {
    if (!avatar || !physics || !g_avatar_seat_sync) return;
    const qh::Vec3d seat_p = heli.local_to_world(qh::HeliState::seat_local_pos(seat));
    DtSeatXform xf{};
    // QH-400 frame (+X right, +Y up, -Z fwd) -> avatar seat frame (+X left, +Y up, +Z fwd)
    xf.r0[0]  = -heli.basis.c0.x; xf.r0[1]  = -heli.basis.c0.y; xf.r0[2]  = -heli.basis.c0.z;
    xf.r1[0]  =  heli.basis.c1.x; xf.r1[1]  =  heli.basis.c1.y; xf.r1[2]  =  heli.basis.c1.z;
    xf.fwd[0] = -heli.basis.c2.x; xf.fwd[1] = -heli.basis.c2.y; xf.fwd[2] = -heli.basis.c2.z;
    xf.r3[3]  = 1.0f;
    xf.pos[0] = seat_p.x; xf.pos[1] = seat_p.y; xf.pos[2] = seat_p.z; xf.pos[3] = 1.0;
    g_avatar_seat_sync(avatar, physics, fixed_dt, &xf);
    if (g_build && g_build->off_avatar_anim_timer != 0u) {
        *reinterpret_cast<float*>(static_cast<uint8_t*>(avatar) + g_build->off_avatar_anim_timer) += fixed_dt;
    }
}

void read_game_look_settings(float& out_sens, bool& out_invert_y) {
    out_sens = 1.0f;
    out_invert_y = false;
    if (g_get_settings && g_build) {
        const auto* st = static_cast<const uint8_t*>(g_get_settings());
        if (st) {
            const float s = *reinterpret_cast<const float*>(st + g_build->off_settings_volume + 0x0Cu);
            const uint8_t inv = st[g_build->off_settings_volume + 0x10u];
            if (qh_pool::is_finite_f(s) && s >= 0.05f && s <= 10.0f) out_sens = s;
            if (inv <= 1u) out_invert_y = (inv != 0u);
        }
    }
}

bool is_flight_scancode(uint32_t sc) {
    return g_bindings.masks_scancode(sc);
}

void close_active_gamepad() {
    if (g_gamepad && g_sdl_close_gamepad) {
        g_sdl_close_gamepad(g_gamepad);
    }
    g_gamepad = nullptr;
    g_gamepad_id = 0u;
    g_prev_gp_buttons = 0u;
    g_live_pad_buttons = 0u;
    g_pad_lb_used_as_mod = false;
    g_capture_lb_pending = false;
}

void sample_gamepad_state() {
    g_live_pad_buttons = 0u;
    for (int i = 0; i < 6; ++i) g_live_pad_axes[i] = 0.0f;
    if (!g_sdl_get_gamepads || !g_sdl_open_gamepad || !g_sdl_get_gp_axis || !g_sdl_get_gp_btn) return;
    if (!g_gamepad && (++g_gp_scan_counter % 90u == 1u)) {
        int count = 0;
        uint32_t* ids = g_sdl_get_gamepads(&count);
        if (ids) {
            if (count > 0) {
                g_gamepad = g_sdl_open_gamepad(ids[0]);
                g_gamepad_id = g_gamepad ? ids[0] : 0u;
            }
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
    if (!g_ctrl_ui.capture.active) {
        g_capture_lb_pending = false;
        return;
    }
    if (g_ctrl_ui.capture.debounce_frames > 0) {
        --g_ctrl_ui.capture.debounce_frames;
        for (int i = 0; i < 6; ++i) g_ctrl_ui.capture.prev_pad_axes[i] = g_live_pad_axes[i];
        g_prev_gp_buttons = g_live_pad_buttons;
        g_capture_lb_pending = false;
        return;
    }
    if (g_ctrl_ui.capture.column != 1) return;

    const uint32_t pressed = g_live_pad_buttons & ~g_prev_gp_buttons;
    const uint32_t released = g_prev_gp_buttons & ~g_live_pad_buttons;
    const bool lb_held = (g_live_pad_buttons & qh::kPadLbBit) != 0u;
    g_prev_gp_buttons = g_live_pad_buttons;

    qh::BindSlot captured = qh::kNoBind;
    if ((pressed & qh::kPadLbBit) != 0u) {
        g_capture_lb_pending = true;
    }
    for (int b = 0; b < 15; ++b) {
        if (b == static_cast<int>(qh::kPadLbButton)) continue;
        if ((pressed & (1u << b)) != 0u) {
            captured = lb_held ? qh::pad_chord_lb(static_cast<uint16_t>(b))
                               : qh::pad_btn(static_cast<uint16_t>(b));
            g_capture_lb_pending = false;
            break;
        }
    }
    if (captured.is_empty() && g_capture_lb_pending && (released & qh::kPadLbBit) != 0u) {
        captured = qh::pad_btn(qh::kPadLbButton);
        g_capture_lb_pending = false;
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
        g_capture_lb_pending = false;
        save_config();
    }
}

void poll_gamepad_triggers() {
    sample_gamepad_state();
    const uint32_t pressed = g_live_pad_buttons & ~g_prev_gp_buttons;
    const uint32_t released = g_prev_gp_buttons & ~g_live_pad_buttons;
    g_prev_gp_buttons = g_live_pad_buttons;

    if ((pressed & qh::kPadLbBit) != 0u) {
        g_pad_lb_used_as_mod = false;
    }
    if ((g_live_pad_buttons & qh::kPadLbBit) != 0u) {
        const bool rs_moved = (qh::absf(g_live_pad_axes[2]) > 0.14f || qh::absf(g_live_pad_axes[3]) > 0.14f);
        const bool any_other_btn = (g_live_pad_buttons & ~qh::kPadLbBit) != 0u;
        if (rs_moved || any_other_btn) {
            g_pad_lb_used_as_mod = true;
        }
    }
    const uint32_t lb_tap = ((released & qh::kPadLbBit) != 0u && !g_pad_lb_used_as_mod) ? qh::kPadLbBit : 0u;
    if ((released & qh::kPadLbBit) != 0u) {
        g_pad_lb_used_as_mod = false;
    }

    if (pressed == 0u && lb_tap == 0u) return;
    const bool in_heli = local_in_heli();
    if (g_bindings.action_matches_pad_btn(qh::ActBoardExit, pressed, g_live_pad_buttons, lb_tap)
        && (in_heli || can_board_heli_now())) {
        g_edges.act[qh::ActBoardExit] = true;
    }
    if (g_bindings.action_matches_pad_btn(qh::ActDoors, pressed, g_live_pad_buttons, lb_tap)
        && (in_heli || can_board_heli_now())) {
        g_edges.act[qh::ActDoors] = true;
    }
    if (g_bindings.action_matches_pad_btn(qh::ActSummon, pressed, g_live_pad_buttons, lb_tap)) {
        g_edges.act[qh::ActSummon] = true;
    }
    if (!in_heli) return;
    for (int a = 0; a < qh::ActionCount; ++a) {
        if (!qh::kActionDefs[a].edge_action) continue;
        if (a == qh::ActBoardExit || a == qh::ActDoors || a == qh::ActSummon) continue;
        if (g_bindings.action_matches_pad_btn(static_cast<qh::ActionId>(a), pressed, g_live_pad_buttons, lb_tap)) {
            g_edges.act[a] = true;
        }
    }
}

// Collect all seated QH-400 crew members (local + remote MP pilots & co-pilots across all 16 pool slots).
// Resolves each player's own Walker* and its machine_idx in world->machines[] via hardened 16p deque lookup.
uint32_t collect_seated_pose_crew(void* world, SeatedPoseBinding* out_list, uint32_t max_count, int32_t& out_local_idx) {
    out_local_idx = -1;
    if (!world || !out_list || max_count == 0u || !g_build) return 0u;

    const auto* wbytes = static_cast<const uint8_t*>(world);
    auto* const m_begin = *reinterpret_cast<void* const* const*>(wbytes + g_build->off_world_machines);
    const uintptr_t m_second = *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machines + 8u);
    if (!qh_assets::is_aligned_user_ptr(m_begin, 8u)) {
        return 0u;
    }
    size_t machine_count = 0u;
    if (g_build->vec_size_abi) {
        machine_count = static_cast<size_t>(m_second);
    } else {
        auto* const m_end = reinterpret_cast<void* const*>(m_second);
        if (!qh_assets::is_aligned_user_ptr(m_end, 8u) || m_end <= m_begin) return 0u;
        machine_count = static_cast<size_t>(m_end - m_begin);
    }
    if (machine_count == 0u || machine_count > 4096u) return 0u;

    const int32_t local_slot = read_local_player_slot(world);
    const qh_assets::AvatarLookupOffsets off{
        g_build->off_world_walker_pool,
        g_build->off_world_slot_table,
        g_build->off_world_first_walker,
        g_build->off_world_local_slot,
        g_build->walker_stride,
        g_build->vec_size_abi,
    };

    uint32_t count = 0u;
    for (uint32_t si = 0u; si < qh_pool::kMaxHelis && count < max_count; ++si) {
        const auto& s = g_pool.slots[si];
        if (!s.active || !s.heli.spawned) continue;
        for (int32_t seat = 0; seat < 2 && count < max_count; ++seat) {
            int32_t pslot = s.seat_occupants[seat];
            if (pslot < 0 && s.heli.occupied && s.heli.local_seat == seat
                && static_cast<int32_t>(si) == g_pool.occupied_slot) {
                pslot = local_slot;
            }
            if (pslot < 0) continue;

            const qh_assets::WalkerSlotMatch match = qh_assets::safe_find_avatar_for_slot(world, off, pslot);
            if (!match.walker || match.machine_idx >= machine_count) continue;
            if (m_begin[match.machine_idx] != match.walker) continue;

            bool duplicate = false;
            for (uint32_t k = 0u; k < count; ++k) {
                if (out_list[k].walker == match.walker) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) continue;

            void** vt = *reinterpret_cast<void***>(match.walker);
            if (!qh_assets::is_aligned_user_ptr(vt, 8u)) continue;

            auto& b = out_list[count];
            b = {};
            b.walker = match.walker;
            b.machine_idx = match.machine_idx;
            b.heli_slot = si;
            b.seat_idx = seat;
            b.player_slot = pslot;
            b.orig_vtable = vt;
            if (pslot == local_slot) {
                out_local_idx = static_cast<int32_t>(count);
            }
            ++count;
        }
    }
    return count;
}

void WIN_ABI hook_avatar_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_draw_prep);
    int32_t local_idx = -1;
    const uint32_t crew_n = world ? collect_seated_pose_crew(world, g_draw_prep_crew, kMaxSeatedCrew, local_idx) : 0u;
    int32_t* mode_ptr = (local_idx >= 0 && world)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode)
        : nullptr;
    int32_t saved_mode = 2;
    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto* riding_ptr = reinterpret_cast<int32_t*>(
            static_cast<uint8_t*>(g_draw_prep_crew[i].walker) + g_build->off_avatar_riding);
        g_draw_prep_crew[i].saved_riding = *riding_ptr;
        if (g_draw_prep_crew[i].saved_riding < 0) {
            *riding_ptr = static_cast<int32_t>(g_draw_prep_crew[i].machine_idx);
        }
    }
    if (mode_ptr) {
        saved_mode = *mode_ptr;
        if (saved_mode == 2) *mode_ptr = 1;
    }
    if (orig) orig(world);
    if (mode_ptr) *mode_ptr = saved_mode;
    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto* riding_ptr = reinterpret_cast<int32_t*>(
            static_cast<uint8_t*>(g_draw_prep_crew[i].walker) + g_build->off_avatar_riding);
        *riding_ptr = g_draw_prep_crew[i].saved_riding;
    }
}

void WIN_ABI hook_avatar_tool_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_tool_draw_prep);
    int32_t local_idx = -1;
    const uint32_t crew_n = world ? collect_seated_pose_crew(world, g_draw_prep_crew, kMaxSeatedCrew, local_idx) : 0u;
    int32_t* mode_ptr = (local_idx >= 0 && world)
        ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode)
        : nullptr;
    int32_t saved_mode = 2;
    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto* riding_ptr = reinterpret_cast<int32_t*>(
            static_cast<uint8_t*>(g_draw_prep_crew[i].walker) + g_build->off_avatar_riding);
        g_draw_prep_crew[i].saved_riding = *riding_ptr;
        if (g_draw_prep_crew[i].saved_riding < 0) {
            *riding_ptr = static_cast<int32_t>(g_draw_prep_crew[i].machine_idx);
        }
    }
    if (mode_ptr) {
        saved_mode = *mode_ptr;
        if (saved_mode == 2) *mode_ptr = 1;
    }
    if (orig) orig(world);
    // Clear only held hand-tool visibility (never hides seated pilot body/arms in 1st-person cab view).
    for (uint32_t i = 0u; i < crew_n; ++i) {
        dt_hide_avatar_tools(g_draw_prep_crew[i].walker, g_build->off_avatar_riding);
    }
    if (mode_ptr) *mode_ptr = saved_mode;
    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto* riding_ptr = reinterpret_cast<int32_t*>(
            static_cast<uint8_t*>(g_draw_prep_crew[i].walker) + g_build->off_avatar_riding);
        *riding_ptr = g_draw_prep_crew[i].saved_riding;
    }
}

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, qh_pose::DtSeatPoseOut* out) {
    if (machine && out) {
        for (uint32_t i = 0u; i < g_active_pose_crew_count; ++i) {
            const auto& e = g_active_pose_crew[i];
            if (e.walker == machine && e.heli_slot < qh_pool::kMaxHelis) {
                const auto& s = g_pool.slots[e.heli_slot];
                if (s.active && s.heli.spawned) {
                    qh_pose::build_heli_seat_pose(s.heli, e.seat_idx, *out);
                    return 1u;
                }
            }
        }
    }
    return g_orig_machine_get_seat_pose ? g_orig_machine_get_seat_pose(machine, out) : 0u;
}

bool g_trace_cab = false;

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    if (!world || !g_build) {
        if (orig) orig(world);
        return;
    }

    int32_t local_idx = -1;
    const uint32_t crew_n = collect_seated_pose_crew(world, g_active_pose_crew, kMaxSeatedCrew, local_idx);
    const auto* occupied = world == g_last_world ? g_pool.occupied() : nullptr;
    auto* wbytes = static_cast<uint8_t*>(world);
    uint8_t* chain_base = wbytes;
    if (g_build->off_world_chain_state != 0u) {
        auto* cs = *reinterpret_cast<uint8_t* const*>(wbytes + g_build->off_world_chain_state);
        chain_base = qh_assets::is_aligned_user_ptr(cs, 8u) ? cs : nullptr;
    }
    auto* cab_loops = occupied && occupied->heli.cab_camera && chain_base
        ? reinterpret_cast<qh_pose::HandCoilLoops*>(chain_base + g_build->off_world_hand_coil) : nullptr;
    auto prepare = [&] {
        if (g_trace_cab) {
            static int previous = -1;
            const int state = !cab_loops ? 0 : cab_loops->drawable(g_build->vec_size_abi) ? 2 : 1;
            if (state != previous) {
                previous = state;
                host_log(DT_LOG_INFO, state == 2 ? "Cab pose: local hand coil hidden" :
                         state == 1 ? "Cab pose: no local hand coil" : "Pose outside local cab");
            }
        }
        if (orig) qh_pose::prepare_crew_pose(cab_loops, g_build->vec_size_abi, [&] { orig(world); });
    };
    if (crew_n == 0u) {
        prepare();
        return;
    }

    auto* active_beg = *reinterpret_cast<uint8_t**>(wbytes + g_build->off_world_machine_active);
    const uintptr_t active_second = *reinterpret_cast<const uintptr_t*>(wbytes + g_build->off_world_machine_active + 8u);
    size_t active_cnt = 0u;
    if (qh_assets::is_canonical_user_ptr(active_beg)) {
        if (g_build->vec_size_abi) {
            active_cnt = static_cast<size_t>(active_second);
            if (active_cnt > 4096u) active_cnt = 0u;
        } else {
            auto* active_end = reinterpret_cast<uint8_t*>(active_second);
            if (qh_assets::is_canonical_user_ptr(active_end) && active_end > active_beg) {
                active_cnt = static_cast<size_t>(active_end - active_beg);
            }
        }
    }

    int32_t* mode_ptr = reinterpret_cast<int32_t*>(wbytes + g_build->off_world_control_mode);
    int32_t* fp_ptr = reinterpret_cast<int32_t*>(wbytes + g_build->off_world_fp_machine);
    const int32_t saved_mode = *mode_ptr;
    const int32_t saved_fp = *fp_ptr;

    if (local_idx >= 0) {
        const auto& le = g_active_pose_crew[local_idx];
        const bool local_cab_camera = (le.heli_slot < qh_pool::kMaxHelis)
            && g_pool.slots[le.heli_slot].heli.cab_camera;
        if (saved_mode == 2) *mode_ptr = 1;
        // Native head-only 1st-person hide: hides ONLY the local pilot/co-pilot head in cab view
        // while keeping hands/arms on cyclic & collective visible and keeping all remote crew heads visible!
        *fp_ptr = local_cab_camera ? static_cast<int32_t>(le.machine_idx + 1u) : 0;
    }

    const size_t get_seat_pose_slot = static_cast<size_t>(g_build->off_vtable_get_seat_pose) / sizeof(void*);
    const bool valid_pose_slot = (g_build->off_vtable_get_seat_pose != 0u)
        && ((g_build->off_vtable_get_seat_pose % sizeof(void*)) == 0u)
        && (get_seat_pose_slot < kHeliShadowVtableSlots);
    void** const heli_shadow_vt = &g_heli_machine_vtable[1];
    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto& e = g_active_pose_crew[i];
        auto* riding_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding);
        e.saved_riding = *riding_ptr;
        if (e.saved_riding < 0) {
            *riding_ptr = static_cast<int32_t>(e.machine_idx);
        }
        if (e.machine_idx < active_cnt) {
            e.saved_active = active_beg[e.machine_idx];
            active_beg[e.machine_idx] = 1u;
        }
        if (valid_pose_slot && e.orig_vtable && e.orig_vtable != heli_shadow_vt) {
            if (g_heli_orig_machine_vtable == nullptr) {
                g_heli_machine_vtable[0] = e.orig_vtable[-1];
                for (size_t s = 0u; s < kHeliShadowVtableSlots; ++s) g_heli_machine_vtable[1u + s] = e.orig_vtable[s];
                g_orig_machine_get_seat_pose = reinterpret_cast<MachineGetSeatPoseFn>(e.orig_vtable[get_seat_pose_slot]);
                g_heli_machine_vtable[1u + get_seat_pose_slot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
                g_heli_orig_machine_vtable = e.orig_vtable;
            }
            if (e.orig_vtable == g_heli_orig_machine_vtable) {
                *reinterpret_cast<void***>(e.walker) = heli_shadow_vt;
                e.vtable_swapped = true;
            }
        }
    }

    g_active_pose_crew_count = crew_n;
    prepare();
    g_active_pose_crew_count = 0u;

    for (uint32_t i = 0u; i < crew_n; ++i) {
        auto& e = g_active_pose_crew[i];
        if (e.vtable_swapped && e.orig_vtable) {
            *reinterpret_cast<void***>(e.walker) = e.orig_vtable;
        }
        if (e.machine_idx < active_cnt) {
            active_beg[e.machine_idx] = e.saved_active;
        }
        auto* riding_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(e.walker) + g_build->off_avatar_riding);
        *riding_ptr = e.saved_riding;
    }
    if (local_idx >= 0) {
        *fp_ptr = saved_fp;
        *mode_ptr = saved_mode;
    }
}

void sync_all_jolt_bodies(void* world);
void apply_sling_load_physics_all(void* world, float dt);

void step_qh400_world_fixed_tick(void* world, float fixed_dt) {
    if (!world || world != g_last_world) return;
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
    if (menu_open) {
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_edges = {};
        return;
    }

    void* avatar = find_local_avatar(world);
    void* physics = world_physics(world);
    const int32_t lslot = read_local_player_slot(world);
    double player_x = g_last_cam_pos.x;
    double player_y = g_last_cam_pos.y;
    double player_z = g_last_cam_pos.z;
    uint32_t jolt_body_id = resolve_local_avatar_jolt_id(world);
    bool now_on_foot = false;

    if (avatar) {
        const auto* av = static_cast<const uint8_t*>(avatar);
        jolt_body_id = *reinterpret_cast<const uint32_t*>(av + g_build->off_avatar_jolt_body);
        if (jolt_body_id != 0xFFFFFFFFu) g_cached_local_avatar_jolt_id = jolt_body_id;
        const auto* av_pos = reinterpret_cast<const double*>(av + g_build->off_avatar_pos);
        const int32_t riding = *reinterpret_cast<const int32_t*>(av + g_build->off_avatar_riding);
        const bool world_on_foot = is_world_player_on_foot(world, avatar);
        const bool stock_on_foot = world_on_foot && (riding < 0);
        // Never remain simultaneously seated in a stock machine/bike and a QH-400.
        qh_pool::HeliSlot* occ = g_pool.occupied();
        if (!stock_on_foot && occ) {
            const uint32_t uid = occ->vf_uid;
            occ->heli.occupied = false;
            occ->heli.controls_locked_passenger = false;
            occ->heli.hover_lock_toggle = false;
            occ->heli.cam_initialized = false;
            if (occ->heli.local_seat >= 0 && occ->heli.local_seat < 2) {
                if (occ->seat_occupants[occ->heli.local_seat] == lslot) {
                    occ->seat_occupants[occ->heli.local_seat] = -1;
                }
            }
            g_pool.occupied_slot = -1;
            if (g_vf_api && uid != 0u && DT_VF_HAS_FIELD(g_vf_api, exit_seat) && g_vf_api->exit_seat) {
                g_vf_api->exit_seat(uid, lslot);
            }
            if (physics && jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, jolt_body_id, 1u);
            }
            occ = nullptr;
        }
        // Require live Jolt walker capsule active so driving Vehicle Framework or gliding RIDGE 10
        // is strictly mutually exclusive with QH-400 boarding, door toggles, and F7 summon!
        const bool jolt_active = (occ == nullptr) && is_avatar_jolt_body_active(physics, avatar);
        now_on_foot = stock_on_foot && jolt_active;
        if (av_pos[0] == av_pos[0] && av_pos[1] == av_pos[1]) {
            player_x = av_pos[0];
            player_y = av_pos[1];
            player_z = av_pos[2];
        }
    }
    if (!g_prev_player_on_foot && now_on_foot) {
        g_on_foot_cooldown = kDismountGraceSec;
    } else if (g_on_foot_cooldown > 0.0f) {
        g_on_foot_cooldown = qh::maxf(0.0f, g_on_foot_cooldown - fixed_dt);
    }
    if (now_on_foot) {
        if (g_on_foot_stable_ticks < 100u) ++g_on_foot_stable_ticks;
    } else {
        g_on_foot_stable_ticks = 0u;
    }
    g_prev_player_on_foot = now_on_foot;
    g_player_on_foot = now_on_foot;

    g_pool.update_nearest(player_x, player_y, player_z);
    if (g_pool.nearest_slot >= 0) {
        const auto& ns = g_pool.slots[g_pool.nearest_slot];
        const bool pilot_taken = (ns.seat_occupants[0] >= 0 && ns.seat_occupants[0] != lslot);
        g_board_seat_hint = ns.heli.pick_board_seat({player_x, player_y, player_z}, pilot_taken);
    } else {
        g_board_seat_hint = 0;
    }

    qh::ControlSnapshot in{};
    in.use_logical_axes = true;
    in.mouse_cyclic = g_bindings.mouse_cyclic;
    float game_mouse_sens = 1.0f;
    bool game_invert_look = false;
    read_game_look_settings(game_mouse_sens, game_invert_look);
    in.invert_mouse_y = (g_bindings.invert_mouse_y != game_invert_look);

    auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
    int kcount = 0;
    const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
    poll_gamepad_triggers();

    const bool refuel_held = g_bindings.eval_action_held(
        qh::ActRefuel, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
    if (refuel_held && (g_live_pad_buttons & qh::kPadLbBit) != 0u) {
        g_pad_lb_used_as_mod = true;
    }

    if (local_in_heli()) {
        // When LB camera/chord modifier is held, suppress right-stick cyclic so LB+RS orbits smoothly.
        float flight_pad_axes[6]{};
        for (int i = 0; i < 6; ++i) flight_pad_axes[i] = g_live_pad_axes[i];
        if ((g_live_pad_buttons & qh::kPadLbBit) != 0u) {
            flight_pad_axes[2] = 0.0f;
            flight_pad_axes[3] = 0.0f;
        }
        auto axis_pair = [&](qh::ActionId pos, qh::ActionId neg) -> float {
            float vp = g_bindings.eval_action_analog(pos, kbd, kcount, g_live_mouse_mask, flight_pad_axes, g_live_pad_buttons);
            float vn = g_bindings.eval_action_analog(neg, kbd, kcount, g_live_mouse_mask, flight_pad_axes, g_live_pad_buttons);
            return qh::clampf(vp - vn, -1.0f, 1.0f);
        };
        in.act_collective = axis_pair(qh::ActCollectiveUp, qh::ActCollectiveDown);
        in.act_yaw        = axis_pair(qh::ActYawRight, qh::ActYawLeft);
        in.act_pitch      = axis_pair(qh::ActPitchBack, qh::ActPitchFwd);
        in.act_roll       = axis_pair(qh::ActRollRight, qh::ActRollLeft);
        in.act_hover_hold = g_bindings.eval_action_held(qh::ActHoverHold, kbd, kcount, g_live_mouse_mask, flight_pad_axes, g_live_pad_buttons);
        in.act_refuel     = refuel_held;
        in.mouse_lmb = g_mouse_lmb;
        in.mouse_rmb = g_mouse_rmb;
        // Pass mouse deltas to step() ONLY when virtual mouse-cyclic stick is active; camera orbit
        // runs smoothly at full display refresh rate inside hook_update_camera!
        const bool mouse_cyclic_on = (in.mouse_cyclic == qh::MouseCyclicMode::HoldLmb && g_mouse_lmb)
            || (in.mouse_cyclic == qh::MouseCyclicMode::Always && !g_mouse_rmb);
        if (mouse_cyclic_on) {
            in.mouse_dx = g_acc_mouse_dx * game_mouse_sens;
            in.mouse_dy = g_acc_mouse_dy * game_mouse_sens;
        }
    }
    g_acc_mouse_dx = 0.0f;
    g_acc_mouse_dy = 0.0f;

    bool do_board_exit   = g_edges.act[qh::ActBoardExit];
    bool do_summon       = g_edges.act[qh::ActSummon];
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

    // Allow opening/closing crew doors while standing next to the nearest helicopter on foot
    if (!local_in_heli() && g_player_on_foot && g_on_foot_stable_ticks >= 3u
        && in.trig_doors && g_pool.nearest_slot >= 0 && g_pool.nearest_dist < kHeliBoardRadiusM) {
        auto& ns = g_pool.slots[g_pool.nearest_slot];
        ns.heli.doors_open = !ns.heli.doors_open;
        ns.heli.door_handle_frac = 1.0f;
        g_pending_audio[g_pool.nearest_slot].trig_door = true;
        in.trig_doors = false;
    }

    if (g_summon_notice_time > 0.0f) g_summon_notice_time -= fixed_dt;
    if (do_summon && !local_in_heli() && g_player_on_foot && g_on_foot_stable_ticks >= 3u) {
        const int32_t existing = g_pool.find_local_summon_slot();
        ObstacleProbeCtx probe{physics, static_cast<uint32_t>(existing),
                               existing >= 0 ? g_pool.slots[existing].jolt_solid_body : 0xFFFFFFFFu};
        qh::Vec3d pad{};
        const float yaw = -g_last_cam_yaw + qh_pool::kSummonYawOffset;
        const bool clear = physics && g_phys_raycast_world && g_query_terrain.address && g_query_water
            && g_pool.find_summon_pad({player_x, player_y, player_z}, g_last_cam_yaw, existing,
                                      &query_ground_cb, world, &query_world_obstacle_cb, &probe, pad);
        bool placed = false;
        if (clear && existing >= 0) {
            auto& s = g_pool.slots[existing];
            s.awaiting_first_vf_sync = false;
            s.heli.place_on_pad(pad.x, pad.z, yaw, &query_ground_cb, world);
            placed = true;
        } else if (clear && g_vf_api && g_vf_api->spawn_vehicle) {
            const double sp[3] = {pad.x, pad.y, pad.z};
            placed = g_vf_api->spawn_vehicle(lslot, "qh400_helicopter", sp, yaw) != 0u;
        } else if (clear && !g_vf_api && !g_pool.slots[0].active) {
            auto& s = g_pool.slots[0];
            s.reset(g_bindings.layout);
            s.active = true;
            s.heli.place_on_pad(pad.x, pad.z, yaw, &query_ground_cb, world);
            placed = true;
        }
        if (placed) {
            g_summon_notice_time = 0.0f;
            g_pool.standalone_user_despawned = false;
            g_pool.update_nearest(player_x, player_y, player_z);
            request_assets_async();
        } else {
            g_summon_notice = clear ? "QH-400 unavailable" : "QH-400 needs clear, level, dry ground";
            g_summon_notice_time = 3.5f;
        }
    }

    // Board / Exit (supports both Pilot seat 0 and Co-Pilot seat 1!)
    if (do_board_exit) {
        qh_pool::HeliSlot* occ = g_pool.occupied();
        if (!occ) {
            if (can_board_heli_now()) {
                const int32_t idx = g_pool.nearest_slot;
                auto& s = g_pool.slots[idx];
                const bool pilot_taken = (s.seat_occupants[0] >= 0 && s.seat_occupants[0] != lslot);
                const int32_t pref_seat = s.heli.pick_board_seat({player_x, player_y, player_z}, pilot_taken);
                int32_t assigned = -1;

                if (g_vf_api && s.vf_uid != 0u && DT_VF_HAS_FIELD(g_vf_api, enter_seat) && g_vf_api->enter_seat) {
                    assigned = g_vf_api->enter_seat(s.vf_uid, lslot, pref_seat);
                } else {
                    if (s.seat_occupants[pref_seat] < 0) assigned = pref_seat;
                    else if (s.seat_occupants[0] < 0) assigned = 0;
                    else if (s.seat_occupants[1] < 0) assigned = 1;
                    if (assigned >= 0) {
                        s.seat_occupants[assigned] = lslot;
                        g_pool.occupied_slot = idx;
                        s.heli.occupied = true;
                        s.heli.local_seat = assigned;
                        s.heli.controls_locked_passenger = (assigned == 1 && s.seat_occupants[0] >= 0 && s.seat_occupants[0] != lslot);
                        if (assigned == 0) s.is_remote_proxy = false;
                    }
                }

                if (assigned >= 0) {
                    s.heli.occupied = true;
                    s.heli.local_seat = assigned;
                    g_pool.occupied_slot = idx;
                    s.heli.doors_open = false;
                    s.heli.door_handle_frac = 1.0f;
                    g_pending_audio[idx].trig_door = true;
                    s.heli.cam_initialized = false;
                    s.heli.chase_yaw_offset = 0.0f;
                    if (avatar && physics) {
                        if (jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                            g_jolt_set_active(physics, jolt_body_id, 0u);
                        }
                        sync_avatar_to_heli_seat(avatar, physics, fixed_dt, s.heli, assigned);
                    }
                }
            }
        } else {
            const int32_t prev_seat = occ->heli.local_seat;
            const uint32_t uid = occ->vf_uid;
            qh::Vec3d exit_p = occ->heli.local_to_world(qh::HeliState::exit_local_pos(prev_seat));
            const float exit_yaw = -occ->heli.heading_rad;

            occ->heli.occupied = false;
            occ->heli.controls_locked_passenger = false;
            occ->heli.doors_open = true;
            occ->heli.door_handle_frac = 1.0f;
            if (g_pool.occupied_slot >= 0 && static_cast<uint32_t>(g_pool.occupied_slot) < qh_pool::kMaxHelis) {
                g_pending_audio[g_pool.occupied_slot].trig_door = true;
            }
            occ->heli.hover_lock_toggle = false;
            if (prev_seat >= 0 && prev_seat < 2 && occ->seat_occupants[prev_seat] == lslot) {
                occ->seat_occupants[prev_seat] = -1;
            }
            g_pool.occupied_slot = -1;

            if (g_vf_api && uid != 0u && DT_VF_HAS_FIELD(g_vf_api, exit_seat) && g_vf_api->exit_seat) {
                g_vf_api->exit_seat(uid, lslot);
            }

            qh::GroundSample gs = query_ground_cb(exit_p.x, exit_p.z, static_cast<float>(exit_p.y) + 8.0f, world);
            if (exit_p.y < static_cast<double>(gs.ground_y) + 0.15) {
                exit_p.y = static_cast<double>(gs.ground_y) + 0.15;
            }
            if (avatar && physics) {
                qh::dismount_crew(exit_p, exit_yaw, jolt_body_id,
                    [&](uint32_t id, const double* p, const float* q) {
                        if (g_phys_set_body_xform) g_phys_set_body_xform(physics, id, p, q);
                    },
                    [&](const qh::Vec3d& p, float yaw) {
                        sync_avatar_to_world_pos(avatar, physics, fixed_dt, p.x, p.y, p.z, yaw);
                    },
                    [&](uint32_t id) {
                        if (g_jolt_set_active) g_jolt_set_active(physics, id, 1u);
                    });
            }
        }
    }

    // Apply live tow/sling forces across all active helicopters and step each slot at exact fixed_dt!
    if (g_pool.active_count() == 0u) {
        sync_all_jolt_bodies(world);
        return;
    }
    apply_sling_load_physics_all(world, fixed_dt);

    const qh::ControlLayout prev_lay = g_bindings.layout;
    qh::ControlLayout new_lay = prev_lay;

    for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        if (!s.active || !s.heli.spawned) continue;

        // Snapshot tick-(T-1) pose ONCE per World::step tick so live render_interp_alpha matches stock avatar 1:1!
        s.heli.snapshot_prev();

        if (s.is_remote_proxy) {
            if (s.heli.occupied && static_cast<int32_t>(i) == g_pool.occupied_slot) {
                if (in.trig_help) s.heli.help_open = !s.heli.help_open;
                if (in.trig_camera) {
                    s.heli.cab_camera = !s.heli.cab_camera;
                    s.heli.cab_look_yaw = 0.0f;
                    s.heli.cab_look_pitch = -0.10f;
                }
                if (in.trig_snap_behind) {
                    s.heli.chase_yaw_offset = 0.0f;
                    s.heli.chase_pitch_rad = 0.28f;
                    s.heli.cab_look_yaw = 0.0f;
                    s.heli.cab_look_pitch = -0.10f;
                }
            }
            s.heli.step_remote_proxy(fixed_dt, s.remote_occupied, &query_ground_cb, world);
        } else {
            ObstacleProbeCtx probe_ctx{physics, i, s.jolt_solid_body};
            if (s.heli.occupied && static_cast<int32_t>(i) == g_pool.occupied_slot) {
                s.heli.step(fixed_dt, in, &query_ground_cb, world, &query_world_obstacle_cb, &probe_ctx);
                if (s.heli.layout != prev_lay) new_lay = s.heli.layout;
            } else {
                qh::ControlSnapshot idle_in{};
                if (!local_in_heli() && refuel_held && g_player_on_foot
                    && static_cast<int32_t>(i) == g_pool.nearest_slot && g_pool.nearest_dist < kHeliBoardRadiusM) {
                    idle_in.act_refuel = true;
                }
                s.heli.step(fixed_dt, idle_in, &query_ground_cb, world, &query_world_obstacle_cb, &probe_ctx);
            }
        }

        // Accumulate one-shot SFX events across multi-tick frames so 0/2-tick frames never drop or double-fire audio
        auto& pa = g_pending_audio[i];
        if (s.heli.trig_sound_start) pa.trig_start = true;
        if (s.heli.trig_sound_stop) pa.trig_stop = true;
        if (s.heli.trig_sound_strike) {
            pa.trig_strike = true;
            if (s.heli.last_strike_intensity > pa.strike_intensity) pa.strike_intensity = s.heli.last_strike_intensity;
        }
        if (s.heli.trig_sound_switch) pa.trig_switch = true;
        if (s.heli.trig_sound_door) pa.trig_door = true;
        if (s.heli.trig_sound_wiper) pa.trig_wiper = true;
        if (s.heli.last_touchdown_speed > pa.touchdown_speed) pa.touchdown_speed = s.heli.last_touchdown_speed;
        s.heli.trig_sound_start = false;
        s.heli.trig_sound_stop = false;
        s.heli.trig_sound_strike = false;
        s.heli.trig_sound_switch = false;
        s.heli.trig_sound_door = false;
        s.heli.trig_sound_wiper = false;
        s.heli.last_touchdown_speed = 0.0f;
        s.heli.last_strike_intensity = 0.0f;
    }

    sync_all_jolt_bodies(world);

    if (new_lay != prev_lay) {
        g_bindings.apply_flight_preset(new_lay);
        g_pool.set_all_layouts(new_lay);
        save_config();
    }

    if (auto* occ = g_pool.occupied()) {
        if (avatar && physics) {
            if (jolt_body_id != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, jolt_body_id, 0u);
            }
            sync_avatar_to_heli_seat(avatar, physics, fixed_dt, occ->heli, occ->heli.local_seat);
        }
    }
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    if (world) {
        step_qh400_world_fixed_tick(world, read_engine_fixed_dt());
    }
    const bool in_heli = local_in_heli();
    void* av = (in_heli && world) ? find_local_avatar(world) : nullptr;
    g_local_avatar_ptr = av;
    g_step_avatar_jolt_id = av
        ? *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(av) + g_build->off_avatar_jolt_body)
        : 0xFFFFFFFFu;
    if (g_step_avatar_jolt_id != 0xFFFFFFFFu) {
        g_cached_local_avatar_jolt_id = g_step_avatar_jolt_id;
    }
    g_in_local_heli_avatar_step = (av != nullptr && in_heli);
    if (orig) orig(world);
    g_in_local_heli_avatar_step = false;
    g_local_avatar_ptr = nullptr;
    g_step_avatar_jolt_id = 0xFFFFFFFFu;
}

void WIN_ABI hook_walker_step(void* avatar, float dt, uint8_t flag) {
    if (local_in_heli() && avatar && (avatar == g_current_local_avatar || (g_in_local_heli_avatar_step && avatar == g_local_avatar_ptr))) {
        return;
    }
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_step);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local1(void* avatar, float dt, uint8_t flag) {
    if (local_in_heli() && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local1);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_walker_local2(void* avatar, float dt, uint8_t flag) {
    if (local_in_heli() && avatar && avatar == g_current_local_avatar) return;
    auto orig = reinterpret_cast<WalkerStepFn>(g_orig_walker_local2);
    if (orig) orig(avatar, dt, flag);
}

void WIN_ABI hook_avatar_jolt_active(void* physics, uint32_t body_id, uint8_t active) {
    if (g_in_local_heli_avatar_step && body_id == g_step_avatar_jolt_id && body_id != 0xFFFFFFFFu) {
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
    if (g_build && g_build->vec_size_abi) {
        size_t old_count = reinterpret_cast<uintptr_t>(vec->end);
        size_t old_cap = reinterpret_cast<uintptr_t>(vec->cap);
        if (old_count < old_cap && vec->begin) {
            copy_pick_candidate(vec->begin[old_count], cand);
            vec->end = reinterpret_cast<DtPickCandidate*>(old_count + 1u);
            return true;
        }
        if (!g_exe_aligned_alloc || !g_exe_aligned_free) return false;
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
        vec->end = reinterpret_cast<DtPickCandidate*>(old_count + 1u);
        vec->cap = reinterpret_cast<DtPickCandidate*>(new_cap);
        return true;
    }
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

void* build_jolt_static_compound(const DtChildShapeDesc* parts, uint32_t part_count) {
    if (!parts || part_count == 0u || !g_phys_add_compound_child || !g_jph_shape_create || !g_jph_static_compound_vtable) {
        return nullptr;
    }
    struct alignas(16) CompoundSettingsBuf {
        uint8_t data[0x60];
    } css{};
    *reinterpret_cast<uint64_t*>(css.data + 0x00) = g_jph_static_compound_vtable;

    for (uint32_t i = 0; i < part_count; ++i) {
        g_phys_add_compound_child(css.data, &parts[i]);
    }

    DtShapeResult res{};
    g_jph_shape_create(&res, css.data);
    void* out_shape = nullptr;
    if (res.state != 2u && res.shape) {
        out_shape = res.shape; // Keep permanent refcount = 1 for plugin lifetime
    } else if (res.state == 2u && g_jph_shape_sub_dtor) {
        g_jph_shape_sub_dtor(&res);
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
    return out_shape;
}

void* ensure_heli_jolt_shape() {
    if (g_heli_jolt_shape) return g_heli_jolt_shape;
    constexpr float kSqHalf = 0.70710678f;
    DtChildShapeDesc parts[9]{};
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
    // 6: Upper cabin roof & turbine cowling box (measured against qh400_mesh.qh4m PART_BODY)
    parts[6].pos[0] = 0.0f; parts[6].pos[1] = 2.150f; parts[6].pos[2] = 0.150f;
    parts[6].quat[3] = 1.0f;
    parts[6].extents[0] = 0.660f; parts[6].extents[1] = 0.480f; parts[6].extents[2] = 1.200f;
    // 7: Tail boom hull box (Z = 1.70..5.20 m)
    parts[7].pos[0] = 0.0f; parts[7].pos[1] = 1.820f; parts[7].pos[2] = 3.450f;
    parts[7].quat[3] = 1.0f;
    parts[7].extents[0] = 0.220f; parts[7].extents[1] = 0.220f; parts[7].extents[2] = 1.750f;
    // 8: Vertical tail fin box (Z = 4.80..5.68 m, Y = 1.54..3.50 m)
    parts[8].pos[0] = 0.020f; parts[8].pos[1] = 2.520f; parts[8].pos[2] = 5.240f;
    parts[8].quat[3] = 1.0f;
    parts[8].extents[0] = 0.110f; parts[8].extents[1] = 0.980f; parts[8].extents[2] = 0.440f;

    g_heli_jolt_shape = build_jolt_static_compound(parts, 9u);
    return g_heli_jolt_shape;
}

// Walkable skid_step_l and skid_step_r deck collision boxes (ObjectLayer 8).
void* ensure_heli_walk_shape() {
    if (g_heli_walk_shape) return g_heli_walk_shape;
    DtChildShapeDesc decks[2]{};
    // 0: Left skid step (skid_step_l)
    decks[0].pos[0] = -1.120f; decks[0].pos[1] = 0.100f; decks[0].pos[2] = -0.100f;
    decks[0].quat[3] = 1.0f;
    decks[0].extents[0] = 0.140f; decks[0].extents[1] = 0.040f; decks[0].extents[2] = 1.300f;
    decks[0].is_capsule = 0u;
    // 1: Right skid step (skid_step_r)
    decks[1].pos[0] =  1.120f; decks[1].pos[1] = 0.100f; decks[1].pos[2] = -0.100f;
    decks[1].quat[3] = 1.0f;
    decks[1].extents[0] = 0.140f; decks[1].extents[1] = 0.040f; decks[1].extents[2] = 1.300f;
    decks[1].is_capsule = 0u;
    g_heli_walk_shape = build_jolt_static_compound(decks, 2u);
    return g_heli_walk_shape;
}

uint32_t spawn_kinematic_jolt_body(void* physics, void* shape, const double pos_d[4], const float quat_f[4], uint16_t object_layer) {
    if (!physics || !shape || !g_phys_add_body) return 0xFFFFFFFFu;
    struct alignas(16) BcsBuf {
        uint8_t data[0x110];
    } bcs{};
    for (int i = 0; i < 4; ++i) {
        reinterpret_cast<double*>(bcs.data + 0x00)[i] = pos_d[i];
        reinterpret_cast<float*>(bcs.data + 0x20)[i] = quat_f[i];
    }
    *reinterpret_cast<uint16_t*>(bcs.data + 0x58) = object_layer; // 2=Solid+ChainRaycast, 8=WalkableDeck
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

    const uint32_t bid = g_phys_add_body(physics, bcs.data, 0u /* Activate */);
    if (g_jph_bcs_dtor) g_jph_bcs_dtor(bcs.data);
    return bid;
}

void sync_slot_jolt_bodies(void* world, qh_pool::HeliSlot& s) {
    void* physics = world_physics(world);
    if (!physics || !s.active || !s.heli.spawned) {
        destroy_slot_jolt_bodies(s, world);
        return;
    }

    double pos_d[4] = {s.heli.pos.x, s.heli.pos.y, s.heli.pos.z, 0.0};
    float quat_f[4]{};
    qh::mat3_to_quat(s.heli.basis, quat_f);

    if (s.jolt_world != world || s.jolt_solid_body == 0xFFFFFFFFu) {
        destroy_slot_jolt_bodies(s, world);
        void* solid_shape = ensure_heli_jolt_shape();
        if (solid_shape) {
            s.jolt_solid_body = spawn_kinematic_jolt_body(physics, solid_shape, pos_d, quat_f, 2u);
        }
        void* walk_shape = ensure_heli_walk_shape();
        if (walk_shape) {
            s.jolt_walk_body = spawn_kinematic_jolt_body(physics, walk_shape, pos_d, quat_f, 8u);
        }
        s.jolt_world = (s.jolt_solid_body != 0xFFFFFFFFu || s.jolt_walk_body != 0xFFFFFFFFu) ? world : nullptr;
    } else if (g_phys_set_body_xform) {
        if (s.jolt_solid_body != 0xFFFFFFFFu) {
            g_phys_set_body_xform(physics, s.jolt_solid_body, pos_d, quat_f);
        }
        if (s.jolt_walk_body != 0xFFFFFFFFu) {
            g_phys_set_body_xform(physics, s.jolt_walk_body, pos_d, quat_f);
        }
    }
}

void sync_all_jolt_bodies(void* world) {
    for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
        sync_slot_jolt_bodies(world, g_pool.slots[i]);
    }
}

void apply_sling_load_physics_all(void* world, float /*dt*/) {
    // Seed each active slot with staged VF forces and reset sling telemetry
    bool any_jolt = false;
    for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        s.heli.ext_force = s.vf_ext_force_pending;
        s.heli.ext_torque_world = s.vf_ext_torque_pending;
        s.vf_ext_force_pending = {0.0f, 0.0f, 0.0f};
        s.vf_ext_torque_pending = {0.0f, 0.0f, 0.0f};
        s.heli.sling_pull_local = {0.0f, 0.0f, 0.0f};
        s.heli.sling_tension_n = 0.0f;
        if (s.active && s.heli.spawned && s.jolt_solid_body != 0xFFFFFFFFu) any_jolt = true;
    }
    if (!world || !any_jolt || !g_phys_get_chain_solver) return;

    void* physics = world_physics(world);
    if (!physics) return;
    const auto* solver = static_cast<const uint8_t*>(g_phys_get_chain_solver(physics));
    if (!solver) return;

    const bool size_abi = g_build->vec_size_abi;
    const auto* wbytes = static_cast<const uint8_t*>(world);
    const uint8_t* chain_base = wbytes;
    if (g_build->off_world_chain_state != 0u) {
        chain_base = *reinterpret_cast<const uint8_t* const*>(wbytes + g_build->off_world_chain_state);
        if (!qh_assets::is_aligned_user_ptr(chain_base, 8u)) return;
    }
    const auto* chains = reinterpret_cast<const DtRawVec<const uint8_t>*>(
        chain_base + g_build->off_world_chains);
    const size_t chain_stride = g_build->world_chain_stride;
    const size_t chain_count = (!chains->begin) ? 0u
        : size_abi ? reinterpret_cast<uintptr_t>(chains->end)
        : (chains->end > chains->begin ? static_cast<size_t>(chains->end - chains->begin) / chain_stride : 0u);
    if (chain_count == 0u) return;

    const uint8_t* entries_begin = *reinterpret_cast<const uint8_t* const*>(solver + g_build->off_chain_solver_entries);
    const uintptr_t entries_second = *reinterpret_cast<const uintptr_t*>(solver + g_build->off_chain_solver_entries + 8u);
    const size_t entry_stride = g_build->chain_solver_entry_stride;
    const size_t num_entries = (!entries_begin) ? 0u
        : size_abi ? static_cast<size_t>(entries_second)
        : (entries_second > reinterpret_cast<uintptr_t>(entries_begin)
            ? static_cast<size_t>(entries_second - reinterpret_cast<uintptr_t>(entries_begin)) / entry_stride : 0u);
    if (num_entries == 0u) return;

    for (size_t ci = 0u; ci < chain_count; ++ci) {
        const uint8_t* ln = chains->begin + ci * chain_stride;
        int32_t solver_id = *reinterpret_cast<const int32_t*>(ln + 0xCC);
        if (solver_id < 0 || static_cast<size_t>(solver_id) >= num_entries) continue;

        const uint8_t* se = entries_begin + static_cast<size_t>(solver_id) * entry_stride;
        float rest_len = *reinterpret_cast<const float*>(se + 0x04);
        const auto* seg_begin = *reinterpret_cast<const double* const*>(se + g_build->off_chain_entry_seg_lens);
        const uintptr_t seg_second = *reinterpret_cast<const uintptr_t*>(se + g_build->off_chain_entry_seg_lens + 8u);
        const size_t seg_count = (!seg_begin) ? 0u
            : size_abi ? static_cast<size_t>(seg_second)
            : (seg_second > reinterpret_cast<uintptr_t>(seg_begin)
                ? static_cast<size_t>(seg_second - reinterpret_cast<uintptr_t>(seg_begin)) / sizeof(double) : 0u);
        double cur_len = 0.0;
        for (size_t si = 0u; si < seg_count; ++si) cur_len += seg_begin[si];
        float stretch = static_cast<float>(cur_len - static_cast<double>(rest_len));
        if (stretch <= 0.002f) continue;

        const auto* nodes = reinterpret_cast<const DtRawVec<const uint8_t>*>(se + 0x100);
        const size_t node_count = (!nodes->begin) ? 0u
            : size_abi ? reinterpret_cast<uintptr_t>(nodes->end)
            : (nodes->end > nodes->begin ? static_cast<size_t>(nodes->end - nodes->begin) / 0x40u : 0u);
        if (node_count < 2u) continue;

        for (int e = 0; e < 2; ++e) {
            const uint8_t* end = ln + static_cast<size_t>(e) * 0x60u;
            if (end[0x00] != 2u || end[0x08] != 3u) continue;
            const uint32_t body_id = *reinterpret_cast<const uint32_t*>(end + 0x30);
            if (body_id == 0xFFFFFFFFu) continue;

            for (uint32_t si = 0; si < qh_pool::kMaxHelis; ++si) {
                auto& s = g_pool.slots[si];
                if (!s.active || !s.heli.spawned || s.jolt_solid_body != body_id) continue;
                auto& h = s.heli;
                const qh::Vec3 cg_world = h.basis.mul(qh::Vec3{0.0f, 1.45f, 0.0f});
                const float* lp_f = reinterpret_cast<const float*>(end + 0x20);
                qh::Vec3 local_pt{lp_f[0], lp_f[1], lp_f[2]};
                qh::Vec3 r_world = h.basis.mul(local_pt);
                qh::Vec3d anchor_w{h.pos.x + r_world.x, h.pos.y + r_world.y, h.pos.z + r_world.z};

                size_t adj_idx = (e == 0) ? 1u : (node_count - 2u);
                const double* adj_p = reinterpret_cast<const double*>(nodes->begin + adj_idx * 0x40u);
                qh::Vec3 seg{
                    static_cast<float>(adj_p[0] - anchor_w.x),
                    static_cast<float>(adj_p[1] - anchor_w.y),
                    static_cast<float>(adj_p[2] - anchor_w.z),
                };
                float seg_len = qh::length(seg);
                if (seg_len < 1e-4f) break;
                qh::Vec3 dir = seg * (1.0f / seg_len);

                qh::Vec3 pt_vel = h.vel + qh::cross(h.ang_vel, r_world);
                float rel_speed = qh::dot(pt_vel, dir);
                float tension = qh::clampf(stretch * 36000.0f - rel_speed * 850.0f, 0.0f, 18500.0f);
                qh::Vec3 f = dir * tension;
                h.ext_force += f;
                h.ext_torque_world += qh::cross(r_world - cg_world, f);

                if (qh::absf(local_pt.x) < 0.25f && qh::absf(local_pt.z) < 0.25f && tension > h.sling_tension_n) {
                    h.sling_tension_n = tension;
                    h.sling_pull_local = h.basis.mul_transpose(dir);
                }
                break;
            }
        }
    }
}

DtRawVec<DtPickCandidate>* WIN_ABI hook_chain_gather_candidates(DtRawVec<DtPickCandidate>* out_vec, void* world) {
    auto orig = reinterpret_cast<ChainGatherFn>(g_orig_chain_gather);
    DtRawVec<DtPickCandidate>* res = orig ? orig(out_vec, world) : out_vec;
    if (!res) return res;

    for (uint32_t si = 0; si < qh_pool::kMaxHelis; ++si) {
        const auto& s = g_pool.slots[si];
        if (!s.active || !s.heli.spawned || s.jolt_solid_body == 0xFFFFFFFFu) continue;
        for (int i = 0; i < 5; ++i) {
            qh::Vec3d wp = s.heli.local_to_world(kHeliAttach[i].local_pos);
            DtPickCandidate cand{};
            cand.jolt_body_id = s.jolt_solid_body;
            cand.world_pos[0] = wp.x;
            cand.world_pos[1] = wp.y;
            cand.world_pos[2] = wp.z;
            cand.obj_idx = kHeliObjMarker + static_cast<int32_t>(si);
            cand.kind = 1u; // Elevated to RigidBody (kind 3) by ValidateTarget
            cand.rec_or_prop_idx = i;
            set_cand_sso_name(cand, kHeliAttach[i].label);
            vec_push_back_cand(res, cand);
        }
    }
    return res;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_endpoint_offset(void* world, const DtPickCandidate* cand, uint32_t mode, double out_pos[4]) {
    if (cand && out_pos && cand->obj_idx >= kHeliObjMarker
        && cand->obj_idx < kHeliObjMarker + static_cast<int32_t>(qh_pool::kMaxHelis)) {
        const uint32_t si = static_cast<uint32_t>(cand->obj_idx - kHeliObjMarker);
        const auto& s = g_pool.slots[si];
        if (s.active && s.heli.spawned) {
            int idx = cand->rec_or_prop_idx;
            if (idx < 0 || idx > 4) idx = 0;
            static constexpr float kModeOffsets[4] = {0.045f, 0.075f, 0.110f, 0.150f};
            float off = (mode >= 1u && mode <= 4u) ? kModeOffsets[mode - 1u] : 0.060f;
            qh::Vec3d wp = s.heli.local_to_world(kHeliAttach[idx].local_pos + kHeliAttach[idx].local_nrm * off);
            out_pos[0] = wp.x;
            out_pos[1] = wp.y;
            out_pos[2] = wp.z;
            out_pos[3] = 0.0;
            return 1u;
        }
    }
    auto orig = reinterpret_cast<ChainEndpointOffsetFn>(g_orig_chain_endpoint_offset[Site]);
    return orig ? orig(world, cand, mode, out_pos) : 0u;
}

template <size_t Site>
uint8_t WIN_ABI hook_chain_validate_target(void* world, const uint8_t* tgt, DtPickCandidate* out_cand, float out_local[4]) {
    if (tgt && tgt[0] == 1u) {
        int32_t obj_idx = *reinterpret_cast<const int32_t*>(tgt + 0x04);
        if (obj_idx >= kHeliObjMarker && obj_idx < kHeliObjMarker + static_cast<int32_t>(qh_pool::kMaxHelis)) {
            const uint32_t si = static_cast<uint32_t>(obj_idx - kHeliObjMarker);
            const auto& s = g_pool.slots[si];
            if (s.active && s.heli.spawned && s.jolt_solid_body != 0xFFFFFFFFu) {
                int32_t sub_idx = *reinterpret_cast<const int32_t*>(tgt + 0x08);
                if (sub_idx < 0 || sub_idx > 4) sub_idx = 0;
                qh::Vec3d wp = s.heli.local_to_world(kHeliAttach[sub_idx].local_pos);
                if (out_cand) {
                    out_cand->jolt_body_id = s.jolt_solid_body;
                    out_cand->world_pos[0] = wp.x;
                    out_cand->world_pos[1] = wp.y;
                    out_cand->world_pos[2] = wp.z;
                    out_cand->world_pos[3] = 0.0;
                    out_cand->obj_idx = obj_idx;
                    out_cand->kind = 3u; // RigidBody so ChainLine & ChainSolver bind straight to slot.jolt_solid_body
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
    }
    auto orig = reinterpret_cast<ChainValidateTargetFn>(g_orig_chain_validate[Site]);
    return orig ? orig(world, tgt, out_cand, out_local) : 0u;
}

uint64_t WIN_ABI hook_controls_panel(void* state, uint64_t a2, uint64_t a3, uint64_t a4,
                                     uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8, uint64_t a9) {
    service_config();
    g_controls_panel_frame = g_ui_frame_seq;
    g_ctrl_ui.on_panel_begin(state, g_controls_ui_svc);

    auto orig = reinterpret_cast<ControlsPanelFn>(g_orig_controls_panel);
    uint64_t rc = orig ? orig(state, a2, a3, a4, a5, a6, a7, a8, a9) : 0ull;

    g_ctrl_ui.on_panel_end(state);
    return rc;
}

bool WIN_ABI hook_controls_showing_begin(const char* label, const char* preview, int flags) {
    auto orig = reinterpret_cast<BeginComboFn>(g_orig_controls_showing_begin);
    if (!orig) return false;

    if (label && str_eq(label, "##view")) {
        preview = g_ctrl_ui.on_showing_begin_preview(preview, g_controls_ui_svc);
        bool open = orig(label, preview, flags);
        if (open) {
            g_ctrl_ui.on_showing_combo_opened(g_controls_ui_svc);
        }
        return open;
    }
    return orig(label, preview, flags);
}

void WIN_ABI hook_controls_showing_end() {
    auto orig = reinterpret_cast<EndComboFn>(g_orig_controls_showing_end);
    if (g_ctrl_ui.in_showing_combo && g_ui.selectable) {
        const bool is_mine = g_ctrl_ui.is_mine(g_controls_ui_svc);
        const bool picked_heli = g_ui.selectable(qh_ui::ControlsUiContext::kFilterLabel, is_mine, 0, {});
        g_ctrl_ui.on_showing_end_result(picked_heli, g_controls_ui_svc);
    }
    if (orig) orig();
}

void WIN_ABI hook_controls_before_filter(const qh_hud::Vec2& pos) {
    auto orig = reinterpret_cast<SetCursorFn>(g_orig_controls_before_filter);
    if (orig) orig(pos);

    g_ctrl_ui.on_before_filter(g_controls_ui_svc);
}

// Runs only when the user actually confirms "Reset all controls" (never while the modal is open or on Cancel).
void WIN_ABI hook_controls_reset_confirm(void* bindings_mgr) {
    auto orig = reinterpret_cast<ControlsResetConfirmFn>(g_orig_controls_reset_confirm);
    if (orig) orig(bindings_mgr);
    g_ctrl_ui.capture.active = false;
    g_capture_lb_pending = false;
    g_config_file.request_reset();
    service_config();
    // Apply defaults in memory while the saved reset waits for a verified read.
    if (!g_config_file.ready()) reset_control_settings();
}

void WIN_ABI hook_controls_scroll_end(void* text_str) {
    if (g_ctrl_ui.on_scroll_end_should_draw(g_controls_ui_svc)) {
        if (g_config_file.ready()) {
            qh::ControlLayout cur_lay = g_bindings.layout;
            if (qh_ui::draw_helicopter_controls_sections(g_ui, g_ctrl_ui, g_bindings, cur_lay, g_controls_ui_svc)) {
                g_pool.set_all_layouts(g_bindings.layout);
                save_config();
            }
        } else {
            draw_pending_config_status();
        }
    }
    auto orig = reinterpret_cast<ControlsScrollEndFn>(g_orig_controls_scroll_end);
    if (orig) orig(text_str);
}

int32_t WIN_ABI hook_controls_auto_showing(void* world) {
    auto orig = reinterpret_cast<ControlsAutoShowingFn>(g_orig_controls_auto_showing);
    int32_t res = orig ? orig(world) : 0;
    return g_ctrl_ui.on_auto_showing(local_in_heli(), res, g_controls_ui_svc);
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig) return false;

    for (int guard = 0; guard < 1024; ++guard) {
        if (!orig(ev)) return false;
        if (!ev) return true;

        const auto* bytes = static_cast<const uint8_t*>(ev);
        const uint32_t type = *reinterpret_cast<const uint32_t*>(bytes);

        switch (type) {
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
        if (type == 1620u /*SDL_EVENT_GAMEPAD_REMOVED*/) {
            const uint32_t which = *reinterpret_cast<const uint32_t*>(bytes + 16);
            if (g_gamepad && (g_gamepad_id == 0u || which == 0u || which == g_gamepad_id)) {
                close_active_gamepad();
            }
            return true;
        }
        if (type == 1619u /*SDL_EVENT_GAMEPAD_ADDED*/) {
            g_gp_scan_counter = 0u;
            return true;
        }

        if (g_config_file.ready() && g_ctrl_ui.capture.active) {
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

        const bool in_heli = local_in_heli();

        if (type == 768u /*KEY_DOWN*/ || type == 769u /*KEY_UP*/) {
            const uint32_t sc = *reinterpret_cast<const uint32_t*>(bytes + 24);
            const bool repeat = bytes[37] != 0;
            const bool down = (type == 768u);

            // Never swallow KEY_UP (prevents stuck keys in Dirt Town / ImGui) and yield when ImGui wants keyboard.
            if (!down) return true;
            if (io_want_capture_keyboard()) return true;

            if (!repeat) {
                if (g_bindings.action_matches_key(qh::ActBoardExit, sc)
                    && (in_heli || can_board_heli_now())) {
                    g_edges.act[qh::ActBoardExit] = true;
                    continue;
                }
                if (g_bindings.action_matches_key(qh::ActSummon, sc)
                    && !in_heli && g_player_on_foot && g_on_foot_stable_ticks >= 3u) {
                    g_edges.act[qh::ActSummon] = true;
                    continue;
                }
                if (g_bindings.action_matches_key(qh::ActDoors, sc)
                    && (in_heli || can_board_heli_now())) {
                    g_edges.act[qh::ActDoors] = true;
                    continue;
                }
                if (in_heli) {
                    for (int a = 0; a < qh::ActionCount; ++a) {
                        if (!qh::kActionDefs[a].edge_action) continue;
                        if (a == qh::ActBoardExit || a == qh::ActDoors || a == qh::ActSummon) continue;
                        if (g_bindings.action_matches_key(static_cast<qh::ActionId>(a), sc)) {
                            g_edges.act[a] = true;
                        }
                    }
                }
            }
            if (in_heli && sc != 41u /*ESCAPE*/ && is_flight_scancode(sc)) {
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

            // Never swallow MOUSE_UP, and yield mouse clicks whenever ImGui wants mouse.
            if (!dn || io_want_capture_mouse()) return true;

            if (g_bindings.action_matches_mouse(qh::ActBoardExit, btn)
                && (in_heli || can_board_heli_now())) {
                g_edges.act[qh::ActBoardExit] = true;
                continue;
            }
            if (g_bindings.action_matches_mouse(qh::ActSummon, btn)
                && !in_heli && g_player_on_foot && g_on_foot_stable_ticks >= 3u) {
                g_edges.act[qh::ActSummon] = true;
                continue;
            }
            if (g_bindings.action_matches_mouse(qh::ActDoors, btn)
                && (in_heli || can_board_heli_now())) {
                g_edges.act[qh::ActDoors] = true;
                continue;
            }
            if (in_heli) {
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

        if (in_heli) {
            if (type == 1024u /*MOUSE_MOTION*/) {
                if (!io_want_capture_mouse()) {
                    uint32_t st = *reinterpret_cast<const uint32_t*>(bytes + 24);
                    g_live_mouse_mask = st & 0xFFu;
                    g_mouse_lmb = (st & 1u) != 0u;
                    g_mouse_rmb = (st & 4u) != 0u;
                    const float mdx = *reinterpret_cast<const float*>(bytes + 36);
                    const float mdy = *reinterpret_cast<const float*>(bytes + 40);
                    g_acc_mouse_dx += mdx;
                    g_acc_mouse_dy += mdy;
                    g_acc_cam_mouse_dx += mdx;
                    g_acc_cam_mouse_dy += mdy;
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
    if (!raw || !local_in_heli() || !g_in_gameplay || menu_open) return raw;

    int copy_n = (count > 512) ? 512 : count;
    g_bindings.apply_kbd_mask(raw, g_masked_kbd, copy_n);
    return g_masked_kbd;
}

void* WIN_ABI hook_serialize_save(const uint8_t* save_data, void* out_vec) {
    // Runs on Dirt Town's async std::thread save worker: ONLY publish the derived site hash atomically;
    // main thread drains & writes the isolated standalone sidecar in hook_update_camera.
    if (!g_vf_api) {
        const uint32_t h = extract_save_site_hash(save_data);
        if (h != 0u) {
            __atomic_store_n(&g_pending_standalone_save_hash, h, __ATOMIC_RELEASE);
        }
    }
    auto orig = reinterpret_cast<SerializeSaveFn>(g_orig_serialize_save);
    return orig ? orig(save_data, out_vec) : nullptr;
}

void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    // CRITICAL ORDERING: detect world change and reset session BEFORE calling g_orig_update_camera(),
    // which may invoke vehicle-framework's sidecar reload -> on_vf_spawn / on_vf_paint!
    if (world && world != g_last_world) {
        if (g_last_world && !g_vf_api && g_active_site_hash != 0u) {
            save_standalone_sidecar_to_disk(g_active_site_hash);
        }
        reset_world_session();
        g_last_world = world;
        g_active_site_hash = compute_world_site_hash(world);
        g_standalone_sidecar_loaded = false;
    }

    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    g_in_gameplay = true;
    g_last_paused = (paused != 0);
    service_config();

    if (!world || !camera) return;

    // Drain any async SerializeSave notification strictly on the main thread (standalone mode only)
    const uint32_t pending_save = __atomic_exchange_n(&g_pending_standalone_save_hash, 0u, __ATOMIC_ACQ_REL);
    if (pending_save != 0u && !g_vf_api && read_local_player_slot(world) == 0) {
        g_active_site_hash = pending_save;
        save_standalone_sidecar_to_disk(g_active_site_hash);
    }

    // Standalone sidecar reload once per world when vehicle-framework is absent
    if (!g_vf_api && !g_standalone_sidecar_loaded) {
        g_standalone_sidecar_loaded = true;
        if (g_active_site_hash != 0u && read_local_player_slot(world) == 0) {
            load_standalone_sidecar_from_disk(g_active_site_hash, world);
        }
    }

    void* avatar = find_local_avatar(world);
    const int32_t lslot = read_local_player_slot(world);

    double player_x = camera->pos_x;
    double player_y = camera->pos_y;
    double player_z = camera->pos_z;
    g_last_cam_pos = {camera->pos_x, camera->pos_y, camera->pos_z};
    g_last_cam_yaw = camera->yaw;

    if (avatar) {
        const auto* av = static_cast<const uint8_t*>(avatar);
        const uint32_t jolt_body_id = *reinterpret_cast<const uint32_t*>(av + g_build->off_avatar_jolt_body);
        if (jolt_body_id != 0xFFFFFFFFu) g_cached_local_avatar_jolt_id = jolt_body_id;
        const auto* av_pos = reinterpret_cast<const double*>(av + g_build->off_avatar_pos);
        if (av_pos[0] == av_pos[0] && av_pos[1] == av_pos[1]) {
            player_x = av_pos[0];
            player_y = av_pos[1];
            player_z = av_pos[2];
        }
    }

    // Opt-in standalone auto-spawn (default OFF: vehicle-framework owns Trailer Dispatch/save,
    // and standalone players use [F7] Summon, sidecar restore, or auto_spawn = true / DT_QH400_AUTO_SPAWN=1).
    if (g_pool.should_auto_spawn_standalone(g_vf_api != nullptr, is_auto_spawn_enabled())) {
        float sy = qh::sinf_fast(camera->yaw);
        float cy = qh::cosf_fast(camera->yaw);
        double sx = player_x + static_cast<double>(sy * 9.5f + cy * 2.0f);
        double sz = player_z + static_cast<double>(-cy * 9.5f + sy * 2.0f);
        auto& s0 = g_pool.slots[0];
        s0.reset(g_bindings.layout);
        s0.active = true;
        s0.heli.place_on_pad(sx, sz, -camera->yaw + 1.10f, &query_ground_cb, world);
        host_log(DT_LOG_INFO, "Spawned standalone Quartz QH-400 Utility Helicopter in live world");
    }

    // Lazy async asset loading: zero disk I/O or GPU pipeline work until a QH-400 is actually active!
    if (g_pool.active_count() > 0u) {
        request_assets_async();
    }
    adopt_staged_assets_if_ready();

    g_pool.update_nearest(player_x, player_y, player_z);
    if (g_pool.nearest_slot >= 0) {
        const auto& ns = g_pool.slots[g_pool.nearest_slot];
        const bool pilot_taken = (ns.seat_occupants[0] >= 0 && ns.seat_occupants[0] != lslot);
        g_board_seat_hint = ns.heli.pick_board_seat({player_x, player_y, player_z}, pilot_taken);
    } else {
        g_board_seat_hint = 0;
    }

    // Render-frame hook ONLY: evaluate smooth render poses at Dirt Town's live engine render_interp_alpha,
    // update full-refresh-rate camera look & compute_camera, and pump spatial audio.
    // All 6-DOF physics, summon/board/exit, Jolt syncing, and seated avatar movement run in hook_avatar_world_step!
    const float render_dt = (dt > 0.001f && dt < 0.25f) ? dt : (1.0f / 60.0f);
    const float engine_alpha = read_engine_interp_alpha();
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        if (s.active && s.heli.spawned) {
            s.heli.update_render_pose(engine_alpha);
        }
    }
    g_poses_updated_this_frame = true;
    g_last_pose_alpha = engine_alpha;
    // Submit before the pause/photo-mode early return so lights stay active while paused.
    submit_qh400_dynamic_lights();

    auto make_listener = [&](float step_dt) -> qh_audio::Listener3D {
        qh_audio::Listener3D lst{};
        lst.pos = {camera->pos_x, camera->pos_y, camera->pos_z};
        lst.cam_yaw = camera->yaw;
        qh_pool::HeliSlot* occ = g_pool.occupied();
        if (occ) {
            lst.vel = occ->heli.vel;
        } else if (g_have_prev_listener_pos && step_dt > 0.001f) {
            const float inv_dt = 1.0f / step_dt;
            lst.vel = {
                qh::clampf(static_cast<float>(lst.pos.x - g_prev_listener_pos.x) * inv_dt, -80.0f, 80.0f),
                qh::clampf(static_cast<float>(lst.pos.y - g_prev_listener_pos.y) * inv_dt, -80.0f, 80.0f),
                qh::clampf(static_cast<float>(lst.pos.z - g_prev_listener_pos.z) * inv_dt, -80.0f, 80.0f),
            };
        }
        g_prev_listener_pos = lst.pos;
        g_have_prev_listener_pos = true;
        return lst;
    };

    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || (paused != 0);
    if (menu_open) {
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_cam_mouse_dx = 0.0f;
        g_acc_cam_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_edges = {};
        if (auto* occ = g_pool.occupied()) {
            double cpos[3]{};
            occ->heli.compute_camera(0.0f, &query_ground_cb, world, cpos, camera->yaw, camera->pitch, camera->roll, camera->fov_y_deg);
            camera->pos_x = cpos[0]; camera->pos_y = cpos[1]; camera->pos_z = cpos[2];
        }
        pump_pool_audio(make_listener(0.0f), true);
        return;
    }

    if (auto* occ = g_pool.occupied()) {
        float game_mouse_sens = 1.0f;
        bool game_invert_look = false;
        read_game_look_settings(game_mouse_sens, game_invert_look);
        const bool eff_invert_y = (g_bindings.invert_mouse_y != game_invert_look);
        const bool mouse_cyclic_active = !occ->is_remote_proxy && !occ->heli.controls_locked_passenger
            && ((g_bindings.mouse_cyclic == qh::MouseCyclicMode::HoldLmb && g_mouse_lmb)
                || (g_bindings.mouse_cyclic == qh::MouseCyclicMode::Always && !g_mouse_rmb));

        float orbit_x = 0.0f, orbit_y = 0.0f;
        auto orig_kbd = reinterpret_cast<SdlGetKbdStateFn>(g_orig_get_kbd_state);
        int kcount = 0;
        const bool* kbd = orig_kbd ? orig_kbd(&kcount) : nullptr;
        sample_gamepad_state();
        auto axis_pair = [&](qh::ActionId pos, qh::ActionId neg) -> float {
            float vp = g_bindings.eval_action_analog(pos, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
            float vn = g_bindings.eval_action_analog(neg, kbd, kcount, g_live_mouse_mask, g_live_pad_axes, g_live_pad_buttons);
            return qh::clampf(vp - vn, -1.0f, 1.0f);
        };
        orbit_x = axis_pair(qh::ActOrbitRight, qh::ActOrbitLeft);
        orbit_y = axis_pair(qh::ActOrbitUp, qh::ActOrbitDown);
        float pad_zoom = 0.0f;
        if ((g_live_pad_buttons & qh::kPadLbBit) != 0u) {
            // LB + RS: smooth analog chase/cab camera orbit (+X right, -Y up matching Dirt Town camera conventions)
            const float rs_x = g_live_pad_axes[2];
            const float rs_y = eff_invert_y ? g_live_pad_axes[3] : -g_live_pad_axes[3];
            if (qh::absf(rs_x) > 0.11f || qh::absf(rs_y) > 0.11f) {
                orbit_x = qh::clampf(orbit_x + rs_x, -1.0f, 1.0f);
                orbit_y = qh::clampf(orbit_y + rs_y, -1.0f, 1.0f);
                g_pad_lb_used_as_mod = true;
            }
            // LB + D-Up / D-Down: smooth gamepad chase camera zoom in/out
            const bool dup = (g_live_pad_buttons & (1u << 11u)) != 0u;
            const bool ddn = (g_live_pad_buttons & (1u << 12u)) != 0u;
            if (dup != ddn) {
                pad_zoom = dup ? 1.0f : -1.0f;
                g_pad_lb_used_as_mod = true;
            }
        }

        occ->heli.apply_render_camera_look(
            g_acc_cam_mouse_dx * game_mouse_sens,
            g_acc_cam_mouse_dy * game_mouse_sens,
            g_acc_mouse_wheel,
            orbit_x, orbit_y,
            !mouse_cyclic_active, eff_invert_y, render_dt, pad_zoom);

        double cpos[3]{};
        occ->heli.compute_camera(render_dt, &query_ground_cb, world, cpos, camera->yaw, camera->pitch, camera->roll, camera->fov_y_deg);
        camera->pos_x = cpos[0];
        camera->pos_y = cpos[1];
        camera->pos_z = cpos[2];
        g_last_cam_pos = {camera->pos_x, camera->pos_y, camera->pos_z};
        g_last_cam_yaw = camera->yaw;
    }
    g_acc_cam_mouse_dx = 0.0f;
    g_acc_cam_mouse_dy = 0.0f;
    g_acc_mouse_wheel = 0.0f;

    // Transfer latched fixed-tick one-shot SFX events to HeliState for this render frame, pump audio, then clear
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        auto& pa = g_pending_audio[i];
        if (s.active && s.heli.spawned) {
            s.heli.trig_sound_start = pa.trig_start;
            s.heli.trig_sound_stop = pa.trig_stop;
            s.heli.trig_sound_strike = pa.trig_strike;
            s.heli.trig_sound_switch = pa.trig_switch;
            s.heli.trig_sound_door = pa.trig_door;
            s.heli.trig_sound_wiper = pa.trig_wiper;
            s.heli.last_touchdown_speed = pa.touchdown_speed;
            s.heli.last_strike_intensity = pa.strike_intensity;
        }
        pa = {};
    }
    pump_pool_audio(make_listener(render_dt), false);
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        s.heli.trig_sound_start = false;
        s.heli.trig_sound_stop = false;
        s.heli.trig_sound_strike = false;
        s.heli.trig_sound_switch = false;
        s.heli.trig_sound_door = false;
        s.heli.trig_sound_wiper = false;
        s.heli.last_touchdown_speed = 0.0f;
        s.heli.last_strike_intensity = 0.0f;
    }
}

void draw_active_helicopters_shadow_pass(void* renderer, void* cmd, void* pass,
                                         const float* light_vp, const double* cam_pos) {
    if (!g_in_gameplay || g_pool.active_count() == 0u) return;
    if (!g_renderer.mesh.loaded || !g_renderer.buffers_uploaded) return;
    const float engine_alpha = read_engine_interp_alpha();
    const bool need_pose = !g_poses_updated_this_frame || (qh::absf(engine_alpha - g_last_pose_alpha) > 1e-6f);
    for (uint32_t i = 0u; i < qh_pool::kMaxHelis; ++i) {
        auto& s = g_pool.slots[i];
        if (!s.active || !s.heli.spawned) continue;
        if (need_pose) s.heli.update_render_pose(engine_alpha);
        g_renderer.draw_helicopter_shadow_pass(renderer, cmd, pass, light_vp, cam_pos, s.heli);
    }
}

void WIN_ABI hook_mesh_draw_main_shadow(void* renderer, void* cmd, void* pass, void* world,
                                        const float* light_vp, const double* cam_pos,
                                        uint64_t is_shadow, float max_dist, void* stats, uint64_t allow_coarse) {
    auto orig = reinterpret_cast<MeshDrawFn>(g_orig_mesh_draw_main_shadow);
    if (orig) orig(renderer, cmd, pass, world, light_vp, cam_pos, is_shadow, max_dist, stats, allow_coarse);
    if ((is_shadow & 0xFFu) == 1u && pass && light_vp && cam_pos) {
        draw_active_helicopters_shadow_pass(renderer, cmd, pass, light_vp, cam_pos);
    }
}

void WIN_ABI hook_mesh_draw_cab_shadow(void* renderer, void* cmd, void* pass, void* world,
                                       const float* light_vp, const double* cam_pos,
                                       uint64_t is_shadow, float max_dist, void* stats, uint64_t allow_coarse) {
    auto orig = reinterpret_cast<MeshDrawFn>(g_orig_mesh_draw_cab_shadow);
    if (orig) orig(renderer, cmd, pass, world, light_vp, cam_pos, is_shadow, max_dist, stats, allow_coarse);
    if ((is_shadow & 0xFFu) == 1u && pass && light_vp && cam_pos) {
        draw_active_helicopters_shadow_pass(renderer, cmd, pass, light_vp, cam_pos);
    }
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (g_in_gameplay && qh_assets::is_aligned_user_ptr(view, 8u)) {
        const float night = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(view) + 0x52Cu);
        if (qh_pool::is_finite_f(night)) {
            g_last_night_factor = qh::clampf(night, 0.0f, 1.0f);
        }
    }
    // Skip asset adoption and GPU pipeline compilation completely when no QH-400 is active!
    if (g_in_gameplay && g_pool.active_count() > 0u) {
        adopt_staged_assets_if_ready();
        if (g_renderer.mesh.loaded) {
            const float engine_alpha = read_engine_interp_alpha();
            const bool need_pose = !g_poses_updated_this_frame || (qh::absf(engine_alpha - g_last_pose_alpha) > 1e-6f);
            g_poses_updated_this_frame = false;
            const bool boardable = can_board_heli_now();
            for (uint32_t i = 0; i < qh_pool::kMaxHelis; ++i) {
                auto& s = g_pool.slots[i];
                if (!s.active || !s.heli.spawned) continue;
                if (need_pose) s.heli.update_render_pose(engine_alpha);
                const bool hover_outline = boardable && (static_cast<int32_t>(i) == g_pool.nearest_slot);
                qh_gpu::PaintSlot paint_slots[5]{};
                s.fill_render_paint(paint_slots);
                g_renderer.draw_frame(
                    renderer, cmd, view, s.heli, hover_outline, paint_slots,
                    g_temporal_mv_api, s.temporal_owner_id(i));
            }
            if (!g_logged_first_render && g_renderer.frames_drawn > 0) {
                g_logged_first_render = true;
                host_log(DT_LOG_INFO, "First live QH-400 D3D12 frame rendered into HDR scene + normal_depth + depth");
            }
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

template<size_t Site>
void WIN_ABI hook_imgui_render_site() {
    ++g_ui_frame_seq;
    service_config();
    // Cancel active keybind capture automatically if the Controls panel is no longer drawn.
    if (g_ctrl_ui.capture.active && (g_ui_frame_seq > g_controls_panel_frame + 1u)) {
        g_ctrl_ui.capture.active = false;
    }
    if (g_config_file.ready() && g_ctrl_ui.capture.active) {
        sample_gamepad_state();
        process_gamepad_capture();
    }
    // Non-gameplay render sites (Main Menu = Site 3, loading/transitions = Sites 0/2):
    // persist standalone sidecar and clean up gameplay session state so no helicopter lingers on Main Menu.
    if constexpr (Site != 1u) {
        if (g_in_gameplay) {
            if (!g_vf_api && g_active_site_hash != 0u) {
                save_standalone_sidecar_to_disk(g_active_site_hash);
            }
            reset_world_session();
        }
    } else {
        bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0) || g_last_paused;
        if (g_in_gameplay && !menu_open) {
            if (const auto* occ = g_pool.occupied()) {
                qh_hud::draw_hud(g_ui, &occ->heli, g_bindings, 0.0f, occ->heli.local_seat);
            } else if (g_player_on_foot && g_summon_notice_time > 0.0f) {
                qh_hud::draw_hud(g_ui, nullptr, g_bindings, 0.0f, 0, g_summon_notice);
            } else if (g_pool.nearest_slot >= 0 && can_board_heli_now()) {
                const auto& ns = g_pool.slots[g_pool.nearest_slot];
                qh_hud::draw_hud(g_ui, &ns.heli, g_bindings, g_pool.nearest_dist, g_board_seat_hint);
            }
        }
    }
    auto orig = reinterpret_cast<ImGuiRenderFn>(g_orig_imgui_render[Site]);
    if (orig) orig();
}

void WIN_ABI hook_destroy_device(void* dev) {
    if (g_in_gameplay && !g_vf_api && g_active_site_hash != 0u) {
        save_standalone_sidecar_to_disk(g_active_site_hash);
    }
    // Clear g_last_world and pool state BEFORE chaining to inner hooks (e.g. vehicle-framework),
    // which may invoke on_vf_despawn during shutdown after the World/PhysicsSystem is already gone.
    reset_world_session();
    shutdown_asset_loader();
    g_renderer.release_gpu_resources(dev);
    close_active_gamepad();
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
        g_audio_stream = nullptr;
    }
    g_audio_attempted = false;
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_device);
    if (orig) orig(dev);
}

void on_mod_settings_ui(float row_height, void*) {
    service_config();
    if (!g_config_file.ready()) {
        draw_pending_config_status();
        return;
    }
    if (!g_ui.draw_label || !g_ui.paper_button || !g_ui.same_line || !g_ui.cursor || !g_ui.font_size) {
        return;
    }

    const float unit = g_ui.font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    const qh_hud::Vec2 origin = g_ui.cursor();
    bool dirty = false;

    const uint32_t game_pct = static_cast<uint32_t>(read_game_master_volume() * 100.0f + 0.5f);
    qh::detail::StrCursor sc{g_audio_ui_label, static_cast<int>(sizeof(g_audio_ui_label))};
    sc.puts("Audio ");
    sc.put_u32(g_bindings.audio_volume_pct);
    sc.puts("% (game ");
    sc.put_u32(game_pct);
    sc.puts("%)");
    if (g_bindings.audio_muted) sc.puts(" / muted");
    g_ui.draw_label(0, {origin.x, origin.y + unit * 0.25f}, g_audio_ui_label, 0.0f, 0);
    if (g_ui.dummy) {
        g_ui.dummy({unit * 17.0f, unit * 1.40f});
        g_ui.same_line(0.0f, unit * 0.35f);
    } else if (g_ui.set_cursor) {
        g_ui.set_cursor({origin.x + unit * 17.0f, origin.y});
    }
    if (g_ui.paper_button("-10%###qh_vdown", 0u, 0u, 0.85f, nullptr)) {
        g_bindings.audio_volume_pct = (g_bindings.audio_volume_pct > 10u) ? (g_bindings.audio_volume_pct - 10u) : 0u;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.35f);
    if (g_ui.paper_button("+10%###qh_vup", 0u, 0u, 0.85f, nullptr)) {
        g_bindings.audio_volume_pct = (g_bindings.audio_volume_pct + 10u <= 150u) ? (g_bindings.audio_volume_pct + 10u) : 150u;
        dirty = true;
    }
    g_ui.same_line(0.0f, unit * 0.45f);
    const char* mute_txt = g_bindings.audio_muted ? "Unmute###qh_mute" : "Mute###qh_mute";
    if (g_ui.paper_button(mute_txt, 0u, g_bindings.audio_muted ? 1u : 0u, 0.85f, nullptr)) {
        g_bindings.audio_muted = !g_bindings.audio_muted;
        dirty = true;
    }

    float next_y = origin.y + line_h;
    if (g_ui.set_cursor && g_ui.available && g_ui.set_item_width && g_ui.begin_combo && g_ui.end_combo && g_ui.selectable) {
        g_ui.set_cursor({origin.x, next_y});
        const float width = g_ui.available().x;
        const float combo_width = width * 0.56f;
        const char* preview = qh::layout_name(g_bindings.layout);
        g_ui.draw_label(2, {origin.x, next_y + line_h * 0.15f}, "QH-400 Controls", 0.0f, 0);
        g_ui.set_cursor({origin.x + width - combo_width, next_y + line_h * 0.09f});
        g_ui.set_item_width(combo_width);
        if (g_ui.begin_combo("##QH400Controls", preview, kComboHeightRegular)) {
            for (int i = 0; i < 3; ++i) {
                auto lay = static_cast<qh::ControlLayout>(i);
                bool selected = (g_bindings.layout == lay);
                if (g_ui.selectable(qh::layout_name(lay), selected, 0, {}) && !selected) {
                    g_bindings.apply_flight_preset(lay);
                    g_pool.set_all_layouts(lay);
                    dirty = true;
                }
                if (selected && g_ui.default_focus) g_ui.default_focus();
            }
            g_ui.end_combo();
        }
        next_y += line_h;
    }

    // Opt-in standalone Auto-Spawn toggle (persisted to settings.qh400.toml)
    if (g_ui.set_cursor) {
        g_ui.set_cursor({origin.x, next_y});
        const bool eff_auto = is_auto_spawn_enabled();
        const char* auto_txt = g_bindings.auto_spawn ? "Auto-Spawn: ON###qh_autospawn" : "Auto-Spawn: OFF###qh_autospawn";
        if (g_ui.paper_button(auto_txt, 0u, g_bindings.auto_spawn ? 1u : 0u, 0.85f, nullptr)) {
            g_bindings.auto_spawn = !g_bindings.auto_spawn;
            dirty = true;
        }
        const char* auto_hint = g_vf_api
            ? "Standalone only. Use Trailer Dispatch or F7."
            : (eff_auto ? "Parks the QH-400 when a site loads." : "Loads on F7 or when restoring a save.");
        const float hint_y = next_y + line_h;
        g_ui.draw_label(0, {origin.x, hint_y}, auto_hint, 0.0f, 0);
        next_y = hint_y + unit * 1.30f;
    }

    // Live Ground Refuel button for the active/nearest QH-400
    qh_pool::HeliSlot* target_slot = g_pool.occupied();
    if (!target_slot && g_pool.nearest_slot >= 0 && g_pool.slots[g_pool.nearest_slot].active) {
        target_slot = &g_pool.slots[g_pool.nearest_slot];
    }
    if (g_in_gameplay && target_slot && target_slot->heli.spawned && g_ui.set_cursor) {
        g_ui.set_cursor({origin.x, next_y});
        const uint32_t fpct = static_cast<uint32_t>(qh::clampf(target_slot->heli.fuel_pct, 0.0f, 100.0f) + 0.5f);
        qh::detail::StrCursor rsc{g_refuel_ui_label, static_cast<int>(sizeof(g_refuel_ui_label))};
        rsc.puts("Refuel QH-400 (");
        rsc.put_u32(fpct);
        rsc.puts("%)###qh_refuel");
        const bool can_ref = target_slot->heli.can_refuel_now();
        if (g_ui.paper_button(g_refuel_ui_label, 0u, can_ref ? 1u : 0u, 0.85f, nullptr)) {
            if (can_ref) {
                target_slot->heli.fuel_pct = 100.0f;
                target_slot->heli.fuel_exhausted = false;
                target_slot->heli.refuel_latch = false;
                target_slot->heli.refueling = false;
            }
        }
        g_ui.same_line(0.0f, unit * 0.55f);
        const qh_hud::Vec2 rpos = g_ui.cursor();
        const char* hint = can_ref ? "Ready on ground (idle/off)" : (fpct >= 100u ? "Tank full" : "Land & cut turbine to refuel");
        g_ui.draw_label(0, {rpos.x, rpos.y + unit * 0.25f}, hint, 0.0f, 0);
        if (g_ui.dummy) g_ui.dummy({0.0f, 0.0f});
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
        // Never wait on worker threads under DllMain loader lock (joined in hook_destroy_device).
        if (!g_asset_thread) {
            g_async_assets.release_staged(&worker_free_file_cb, nullptr);
            release_owned_allocs();
        }
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, find_rdata_string_xref))
        return DT_MOD_ERR_INVALID_ARG;

    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        g_build = &kBuild27700264;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        g_build = &kBuild27634278;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        g_build = &kBuild27601761;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        g_build = &kBuild27535554;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        g_build = &kBuild27489676;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        g_build = &kBuild27427751;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        g_build = &kBuild27397682;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        g_build = &kBuild27366926;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        g_build = &kBuild27314317;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27290801Sha)) {
        g_build = &kBuild27290801;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        g_build = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, kLogTag, "Unsupported Dirt Town build (requires Steam build 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping QH-400");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_api = *api;
    char trace[2]{};
    g_trace_cab = GetEnvironmentVariableA("DT_QH400_CAB_TRACE", trace, sizeof(trace)) == 1 && trace[0] == '1';
    g_bindings.reset_all(qh::ControlLayout::DualHand);
    g_pool.reset_all(g_bindings.layout);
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

    g_query_terrain = {api->resolve_rva(g_build->query_terrain), g_build->terrain_writes_normal};
    g_query_water = reinterpret_cast<DtSurfaceHeightFn>(api->resolve_rva(g_build->query_water));
    g_jolt_set_active = reinterpret_cast<JoltSetActiveFn>(api->resolve_rva(g_build->jolt_set_active));
    g_jolt_get_bi = reinterpret_cast<JoltGetBiFn>(api->resolve_rva(g_build->jolt_get_body_interface));
    g_jolt_body_is_active = reinterpret_cast<JoltBodyIsActiveFn>(api->resolve_rva(g_build->jolt_body_is_active));
    g_avatar_seat_sync = reinterpret_cast<AvatarSeatSyncFn>(api->resolve_rva(g_build->avatar_seat_sync));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_get_settings = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));
    g_render_interp_alpha = static_cast<const float*>(api->resolve_rva(g_build->render_interp_alpha));
    g_fixed_dt = static_cast<const float*>(api->resolve_rva(g_build->fixed_dt));
    g_world_compute_site_sig = (g_build->world_compute_site_sig != 0u)
        ? reinterpret_cast<WorldComputeSiteSigFn>(api->resolve_rva(g_build->world_compute_site_sig))
        : nullptr;

    g_phys_add_body           = reinterpret_cast<PhysAddBodyFn>(api->resolve_rva(g_build->phys_add_body));
    g_phys_destroy_body       = reinterpret_cast<PhysDestroyBodyFn>(api->resolve_rva(g_build->phys_destroy_body));
    g_phys_set_body_xform     = reinterpret_cast<PhysSetBodyXformFn>(api->resolve_rva(g_build->phys_set_body_xform));
    g_phys_get_chain_solver   = reinterpret_cast<PhysGetChainSolverFn>(api->resolve_rva(g_build->phys_get_chain_solver));
    g_phys_add_compound_child = reinterpret_cast<PhysAddCompoundChildFn>(api->resolve_rva(g_build->phys_add_compound_child));
    g_phys_raycast_world      = (g_build->phys_raycast_world != 0u)
        ? reinterpret_cast<PhysRaycastWorldFn>(api->resolve_rva(g_build->phys_raycast_world))
        : nullptr;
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
    gpu.push_vs_uniform        = reinterpret_cast<decltype(gpu.push_vs_uniform)>(api->resolve_rva(0x135E720u + td));
    gpu.push_ps_uniform        = reinterpret_cast<decltype(gpu.push_ps_uniform)>(api->resolve_rva(0x135E710u + td));
    gpu.bind_fragment_samplers = reinterpret_cast<decltype(gpu.bind_fragment_samplers)>(api->resolve_rva(0x135BDF0u + td));
    gpu.draw_indexed           = reinterpret_cast<decltype(gpu.draw_indexed)>(api->resolve_rva(0x135C550u + td));

    g_sdl_get_gamepads     = reinterpret_cast<SdlGetGamepadsFn>(api->resolve_rva(0x135D180u + td));
    g_sdl_open_gamepad     = reinterpret_cast<SdlOpenGamepadFn>(api->resolve_rva(0x135E580u + td));
    g_sdl_close_gamepad    = reinterpret_cast<SdlCloseGamepadFn>(api->resolve_rva(0x135BFC0u + td));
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
    g_ui.paper_button = DtPaperButton::resolve(api->resolve_rva(g_build->ui_paper_button),
        g_build == &kBuild27700264 || g_build == &kBuild27634278 || g_build == &kBuild27601761 || g_build == &kBuild27535554 || g_build == &kBuild27489676 || g_build == &kBuild27427751 || g_build == &kBuild27397682 || g_build == &kBuild27366926 ||
        g_build == &kBuild27314317 || g_build == &kBuild27290801 || g_build == &kBuild27267753);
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
    CHECK_OK(api->hook_call(g_build->mesh_draw_main_shadow_site, g_build->mesh_draw_target, reinterpret_cast<void*>(&hook_mesh_draw_main_shadow), &g_orig_mesh_draw_main_shadow), "mesh_draw_main_shadow");
    CHECK_OK(api->hook_call(g_build->mesh_draw_cab_shadow_site, g_build->mesh_draw_target, reinterpret_cast<void*>(&hook_mesh_draw_cab_shadow), &g_orig_mesh_draw_cab_shadow), "mesh_draw_cab_shadow");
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
    CHECK_OK(api->hook_call(g_build->serialize_save_site, g_build->serialize_save_target, reinterpret_cast<void*>(&hook_serialize_save), &g_orig_serialize_save), "serialize_save");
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
    constexpr ChainValidateTargetFn kValidateTargetHooks[12] = {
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
        &hook_chain_validate_target<10>,
        &hook_chain_validate_target<11>,
    };
    for (size_t i = 0; i < 12u; ++i) {
        if (g_build->chain_validate_sites[i] != 0u) {
            CHECK_OK(api->hook_call(g_build->chain_validate_sites[i], g_build->chain_validate_target,
                                    reinterpret_cast<void*>(kValidateTargetHooks[i]), &g_orig_chain_validate[i]),
                     "chain_validate");
        }
    }

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("QH-400 HELICOPTER", &on_mod_settings_ui, nullptr);
    }

    // Bind optional inter-mod services ("dt.vehicle_framework" v1.1 and "dt.temporal_mv" v1)
    // using g_host_api (persists past dt_mod_init!) so load order never matters.
    auto bind_services = +[](void* user) {
        const auto* host = static_cast<const DtHostApi*>(user);
        if (!host || !DT_HOST_HAS_FIELD(host, query_service) || !host->query_service) return;

        // 1) Temporal motion vector replay service (dlss.dll / fsr.dll)
        if (!g_temporal_mv_api) {
            uint32_t mv_ver = 0u;
            const auto* mv = static_cast<const DtTemporalMvApi*>(
                host->query_service(DT_TEMPORAL_MV_SERVICE_NAME, DT_TEMPORAL_MV_API_VERSION, &mv_ver));
            if (mv && DT_TEMPORAL_MV_HAS_FIELD(mv, submit_rigid_draw) && mv->is_active && mv->submit_rigid_draw) {
                g_temporal_mv_api = mv;
                host->log(DT_LOG_INFO, kLogTag, "Bound dt.temporal_mv v1 for per-pixel rigid motion vector replay");
            }
        }

        // 1a) Shared Controls UI coordinator ("dt.controls_ui" v1)
        if (!g_controls_ui_svc) {
            uint32_t cui_ver = 0u;
            const auto* cui = static_cast<const DtControlsUiApi*>(
                host->query_service(DT_CONTROLS_UI_SERVICE_NAME, DT_CONTROLS_UI_API_VERSION, &cui_ver));
            if (qh_ui::ControlsUiContext::has_valid_coord(cui)) {
                g_controls_ui_svc = cui;
                host->log(DT_LOG_INFO, kLogTag, "Bound dt.controls_ui v1 coordinator for multi-mod CONTROLS coexistence");
            }
        }

        // 1b) Visual-mod PBR calibration (heavy_shaders / visual_overhaul / materials)
        {
            uint32_t hs_ver = 0u;
            const auto* hs_svc = static_cast<const DtHeavyShadersService*>(
                host->query_service(DT_HEAVY_SHADERS_SERVICE_NAME, DT_HEAVY_SHADERS_ABI_VERSION, &hs_ver));
            if (hs_svc && hs_svc->struct_size >= sizeof(DtHeavyShadersService)) {
                g_renderer.heavy_shaders_svc = hs_svc;
            }
            const bool has_heavy = (g_renderer.heavy_shaders_svc != nullptr)
                || (GetModuleHandleA("heavy_shaders.dll") != nullptr)
                || (GetModuleHandleA("visual_overhaul.dll") != nullptr);
            const bool has_materials = (GetModuleHandleA("materials.dll") != nullptr);
            const float boost = has_heavy ? 0.92f : (has_materials ? 0.72f : 0.0f);
            if (boost > g_renderer.mod_visual_boost) {
                g_renderer.mod_visual_boost = boost;
                host->log(DT_LOG_INFO, kLogTag,
                          has_heavy ? "Visual mod detected (heavy_shaders/visual_overhaul): enabled Cook-Torrance PBR + clearcoat"
                                    : "Visual mod detected (materials): enabled calibrated PBR micro-detail");
            }
        }

        // 2) Bidirectional Vehicle Framework v1.1 external vehicle registration
        static bool s_vf_registered = false;
        if (s_vf_registered) return;
        uint32_t vf_ver = 0u;
        const auto* vf = static_cast<const DtVehicleFrameworkApi*>(
            host->query_service(DT_VEHICLE_FRAMEWORK_SERVICE_NAME, DT_VEHICLE_FRAMEWORK_API_VERSION, &vf_ver));
        if (!vf || !vf->register_external_vehicle) return;

        auto on_vf_sync = +[](uint32_t uid, DtVfExternalSimState* io_state, void*) {
            g_pool.on_vf_sync(uid, io_state, g_bindings.layout);
            if (g_pool.active_count() > 0u) request_assets_async();
        };
        auto on_vf_paint = +[](uint32_t uid, uint32_t area_idx, DtVfColorRgb color, void*) {
            g_pool.on_vf_paint(uid, area_idx, color);
        };
        auto on_vf_spawn = +[](uint32_t uid, const double pos[3], float yaw, void*) -> uint8_t {
            const uint8_t ok = g_pool.on_vf_spawn(
                uid, pos, yaw, g_bindings.layout, g_last_world ? &query_ground_cb : nullptr, g_last_world);
            if (ok != 0u) request_assets_async();
            return ok;
        };
        auto on_vf_despawn = +[](uint32_t uid, void*) {
            g_pool.on_vf_despawn(uid, g_bindings.layout, &destroy_slot_jolt_bodies, g_last_world);
            if (g_in_gameplay && g_pool.active_count() == 0u) clear_qh400_dynamic_lights();
        };
        auto on_vf_seat = +[](uint32_t uid, uint32_t seat_idx, int32_t player_slot, void*) {
            const int32_t local_slot = read_local_player_slot(g_last_world);
            int8_t jolt_toggle = 0;
            g_pool.on_vf_seat(uid, seat_idx, player_slot, local_slot, jolt_toggle);
            if (jolt_toggle != 0 && g_last_world && g_jolt_set_active) {
                const uint32_t jid = resolve_local_avatar_jolt_id(g_last_world);
                void* phys = world_physics(g_last_world);
                if (phys && jid != 0xFFFFFFFFu) {
                    g_jolt_set_active(phys, jid, (jolt_toggle > 0) ? 1u : 0u);
                }
            }
        };

        DtVfExternalRegistration reg{};
        reg.struct_size = sizeof(DtVfExternalRegistration);
        reg.blueprint_id = "qh400_helicopter";
        reg.display_name = "Quartz QH-400 Utility Helicopter";
        reg.engine_profile_id = "";
        reg.category = DT_VF_CAT_AVIATION;
        reg.price_credits = 0u;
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
            if (DT_VF_HAS_FIELD(vf, submit_external_dynamic_lights) && vf->submit_external_dynamic_lights) {
                host->log(DT_LOG_INFO, kLogTag, "Registered multi-instance Quartz QH-400 adapter with dt.vehicle_framework v1.4 (dynamic lights)");
            } else {
                host->log(DT_LOG_INFO, kLogTag, "Registered multi-instance Quartz QH-400 adapter with dt.vehicle_framework v1.1");
            }
        }
    };
    bind_services(&g_host_api);
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(bind_services, &g_host_api);
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, kLogTag, "Quartz QH-400 Utility Helicopter plugin initialized");
    return DT_MOD_OK;
}

} // extern "C"
