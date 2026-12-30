/* Dirt Town RIDGE 10 Hang Glider — Standalone 16-Player Co-op Non-Vehicle Ability Plugin (ridge10_glider.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Targets Steam App 5275590, Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849 & 27140130 (stock dirttown.exe SHA-256 verified at load).
 *
 * Design:
 *   - Reads Dirt Town's resolved native WalkerInput (player.jump, player.walk_fwd, player.walk_side,
 *     sprint) so Spacebar, Gamepad A, Dual-Stick, and custom key rebinds all work automatically.
 *   - Full 16-player co-op synchronization (stock 8p + multiplayer-optimizations 16p) over stock-safe
 *     out-of-band opcodes 0xF9 (StateSync) and 0xFA (SyncRequest), with Host star-topology relay,
 *     late-join full snapshot sync, per-player prone harness IK posing, and 3D spatial remote audio.
 *   - Multi-LOD QH4M v4 mesh (44-byte vertices, 16-bit indices, true swinging PART_HARNESS split),
 *     single-pass batched 16-glider PBR rendering, frustum culling, 16p density-adaptive LOD +
 *     dt.vehicle_opt v2 integration, lazy async asset streaming, and per-slot dt.temporal_mv vectors.
 *   - Coexists cleanly with vehicle-framework, qh400-helicopter, multiplayer-optimizations, dlss,
 *     fsr, materials, and heavy-shaders.
 */

#include "dt_avatar_tools.h"
#include "dt_control_settings_file.h"
#include "dt_ground_query.h"
#include "dt_mod_api.h"
#include "dt_temporal_mv_api.h"
#include "dt_vehicle_opt_api.h"
#include "r10_audio.h"
#include "r10_camera.h"
#include "r10_flight.h"
#include "r10_hud.h"
#include "r10_math.h"
#include "r10_mesh_format.h"
#include "r10_multiplayer.h"
#include "r10_paint.h"
#include "r10_pose.h"
#include "r10_render.h"
#include "r10_settings.h"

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
constexpr char kLogTag[] = "ridge10";
constexpr char kConfigFile[] = "/settings.ridge10_glider.toml";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kFileShareRead = 0x00000001u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;

// Canonical Dirt Town mouse look scale (radians per pixel at Settings::mouse == 1.0)
constexpr float kLookRadPerPx = 0.002443461f;

struct GliderBuildTable {
    uint32_t depth_store_rva;
    uint32_t query_terrain;
    uint32_t query_water;
    bool terrain_writes_normal;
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
    uint32_t ui_slider_float;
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
    uint32_t net_recv_sites[3];
    uint32_t net_recv_target;
    uint32_t clear_hold_sites[4];
    uint32_t clear_hold_target;
    uint32_t off_net_peers_begin;
    uint32_t off_net_peers_end;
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
    uint32_t walker_input_stride;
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
    uint32_t off_vtable_get_seat_pose;
    uint32_t off_vtable_get_seat_count;
    bool vec_size_abi;
};

constexpr GliderBuildTable kBuild27700264 = {
    0xBEA9B4u, 0xC372D0u, 0xC39170u, true, 0x4E5100u, 0x4E6FB0u, 0x15CECE0u, 0x610540u, 0x4ECEB0u,
    0x1B4A7E0u, 0x1B5AD90u,
    0x7E56E0u, 0xABDBB0u, 0x14u, 0x1B5AD30u,
    -0x51440, 0x665C0u, -0x50A00, 0x120DEA0u, 0x1246060u, 0x12478B0u,
    0x922F74u, 0x907090u, 0xBFEAC1u, 0xBF69D0u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u}, 0x17515B0u,
    0x10A44ADu, 0xDAFA00u, 0x10A44B5u, 0xCB3010u,
    0x10A4DEAu, 0xD8BA40u, 0x10A4690u, 0xC5C290u,
    0xC5C413u, 0x61A15Du, 0x61B7E5u, 0x618AB0u, 0xC5C463u,
    {0xB739C8u, 0xB73A26u, 0u}, 0xB67640u,
    {0xB59CDCu, 0xB6101Au, 0xB67BDFu, 0xB6A302u}, 0x114E3C0u,
    0x1460u, 0x1468u,
    0x2C60u, 0xEF80u, 0x11750u, 0x11820u, 0x11A00u, 0x11A4Cu, 0x11A50u, 0x11A60u, 0x11B14u, 0x11B18u, 0x11C68u,
    0xE8u, 0x7260u, 0x448u, 0x1058u, 0x1140u, 0x1160u, 0x1190u, 0x1204u, 0x17D8u, 0x18A0u, 0x18C4u, 0x6F2Du,
    0x68u,
    0x160u, 0x188u,
    true,
};

constexpr GliderBuildTable kBuild27634278 = {
    0xC473F4u, 0xCA3830u, 0xCA56D0u, true, 0x4C08B0u, 0x4C0CD0u, 0x16A94A0u, 0x5EF060u, 0x4C47F0u,
    0x1CB68C0u, 0x1CC7390u,
    0x7E7BE0u, 0xB2E100u, 0x14u, 0x1CC7330u,
    0x893A0, 0x1D2B80u, 0x89DC0, 0x12E5540u, 0x13202F0u, 0x1321A30u,
    0x95AA07u, 0x92B620u, 0xC676B8u, 0xC4FCB0u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u}, 0x182BD70u,
    0x1167D75u, 0xE263D0u, 0x1167D7Du, 0xD1FA50u,
    0x11686EAu, 0xDFF050u, 0x1167F76u, 0xCC1E60u,
    0xCC1FDFu, 0x5F873Fu, 0x5FA076u, 0x5F7380u, 0xCC2033u,
    {0xBD6A27u, 0xBD6A91u, 0u}, 0xBCA8F0u,
    {0xBC336Bu, 0xBC4A64u, 0xBCAE0Fu, 0xBCCD9Bu}, 0x121AF30u,
    0x1460u, 0x1468u,
    0x2D10u, 0xEFD0u, 0x117A0u, 0x11870u, 0x11A38u, 0x11A84u, 0x11A88u, 0x11A98u, 0x11B34u, 0x11B38u, 0x11C88u,
    0xE8u, 0x7260u, 0x448u, 0x1060u, 0x1140u, 0x1160u, 0x1190u, 0x1200u, 0x17D8u, 0x18A0u, 0x18C4u, 0x6F2Du,
    0x68u,
    0x160u, 0x188u,
    true,
};

constexpr GliderBuildTable kBuild27601761 = {
    0xC417B4u, 0xCA8C20u, 0xCAA890u, true, 0x4BA3F0u, 0x4BA7C0u, 0x1687460u, 0x5E75F0u, 0x4BE2C0u,
    0x1C918C0u, 0x1CA2390u,
    0x7E0120u, 0xB27680u, 0x14u, 0x1CA2330u,
    0x67360, 0x1ADB60u, 0x67D80, 0x12C3500u, 0x12FE2B0u, 0x12FF9F0u,
    0x952F17u, 0x9237E0u, 0xC61948u, 0xC4A070u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u}, 0x1809D30u,
    0x11443F2u, 0xD5E860u, 0x11443FAu, 0xD60870u,
    0x1144D9Fu, 0xE37B30u, 0x11445F6u, 0xCD7820u,
    0xCD799Bu, 0x5F0CCFu, 0x5F2606u, 0x5EF910u, 0xCD79EDu,
    {0xBD02E7u, 0xBD0351u, 0u}, 0xBC42B0u,
    {0xBBCD20u, 0xBBE424u, 0xBC47CFu, 0xBC675Bu}, 0x11F8CF0u,
    0x1460u, 0x1468u,
    0x4260u, 0x10D10u, 0x134E0u, 0x135B0u, 0x137A8u, 0x139ACu, 0x139B0u, 0x139C0u, 0x13A74u, 0x13A78u, 0x13BC8u,
    0xE8u, 0x7260u, 0x448u, 0x1060u, 0x1140u, 0x1160u, 0x1190u, 0x1200u, 0x17D8u, 0x18A0u, 0x18C4u, 0x6F2Du,
    0x68u,
    0x160u, 0x188u,
    true,
};

constexpr GliderBuildTable kBuild27535554 = {
    0xC9D1F4u, 0xD17C40u, 0xD196A0u, true, 0x4B18E0u, 0x4B1CA0u, 0x16FA0E0u, 0x5F4760u, 0x4B5780u,
    0x1D179A0u, 0x1D29710u,
    0x7FF580u, 0xB83820u, 0x14u, 0x1D296B0u,
    0xD9FE0, 0x234FA0u, 0xDAA00, 0x133C440u, 0x137AAF0u, 0x137C230u,
    0x973FA7u, 0x946BB0u, 0xCBAA98u, 0xCA4230u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u}, 0x187C9B0u,
    0x11B9332u, 0xDCE070u, 0x11B933Au, 0xDD0080u,
    0x11B9CDFu, 0xEA53E0u, 0x11B9536u, 0xD43800u,
    0xD4397Bu, 0x5FDBF9u, 0x5FF86Cu, 0x5FC950u, 0xD439C6u,
    {0xC28E37u, 0xC28EA1u, 0u}, 0xC1CE20u,
    {0xC15960u, 0xC17084u, 0xC1D33Fu, 0xC1F2DBu}, 0x126F670u,
    0x1460u, 0x1468u,
    0x4A40u, 0x125B0u, 0x15690u, 0x15760u, 0x15958u, 0x15B5Cu, 0x15B60u, 0x15B70u, 0x15C14u, 0x15C18u, 0x15D68u,
    0xE4u, 0x7260u, 0x448u, 0x1048u, 0x1140u, 0x1160u, 0x1190u, 0x1200u, 0x17D8u, 0x18A0u, 0x18C4u, 0x6F2Du,
    0x68u,
    0x158u, 0x180u,
    true,
};

constexpr GliderBuildTable kBuild27489676 = {
    0xCC1FB4u, 0xD412E0u, 0xD42230u, true, 0x48A2A0u, 0x48A8C0u, 0x1759F60u, 0x5CAB60u, 0x48E410u,
    0x1D169A0u, 0x1D28710u,
    0x7F6630u, 0xBA34C0u, 0x14u, 0x1D286B0u,
    0x139E60, 0x233F80u, 0x13A880, 0x139AE40u, 0x13DB330u, 0x13DCA70u,
    0x98E077u, 0x95B020u, 0xCE3BC2u, 0xCC9530u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u}, 0x18DC830u,
    0x1222D5Fu, 0xDFBC40u, 0x1222D67u, 0xDFE1E0u,
    0x1224204u, 0xED55B0u, 0x1222F50u, 0xD68F20u,
    0xD690ADu, 0x5D44E0u, 0x5D7769u, 0x5D2E20u, 0xD690F7u,
    {0xC520B3u, 0xC52121u, 0u}, 0xC44D20u,
    {0xC3C390u, 0xC3DAA3u, 0xC45870u, 0xC46E21u}, 0x12D8E50u,
    0x1460u, 0x1468u,
    0x4AB0u, 0x122F0u, 0x153D0u, 0x154A0u, 0x15698u, 0x1589Cu, 0x158A0u, 0x158B0u, 0x15954u, 0x15958u, 0x15AA8u,
    0xE4u, 0x7240u, 0x448u, 0x1028u, 0x1120u, 0x1140u, 0x1170u, 0x11E0u, 0x17B8u, 0x1880u, 0x18A4u, 0x6F0Du,
    0x68u,
    0x158u, 0x180u,
    false,
};

constexpr GliderBuildTable kBuild27427751 = {
    0xCB78E4u, 0xD35660u, 0xD365B0u, true, 0x47FEE0u, 0x480500u, 0x1743BA0u, 0x5C08E0u, 0x484050u,
    0x1CFF9A0u, 0x1D116D0u,
    0x7EC4B0u, 0xB98BA0u, 0x14u, 0x1D11670u,
    0x124220, 0x21CF80u, 0x1244C0, 0x1385200u, 0x13C56F0u, 0x13C6E30u,
    0x983917u, 0x9501A0u, 0xCD949Cu, 0xCBEE70u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u}, 0x18C6470u,
    0x120D4BFu, 0xDF00C0u, 0x120D4C7u, 0xDF2660u,
    0x120E744u, 0xEC5AF0u, 0x120D6B0u, 0xD5E6A0u,
    0xD5E82Du, 0x5CA260u, 0x5CD4B9u, 0x5C8BA0u, 0xD5E877u,
    {0xC479F3u, 0xC47A61u, 0u}, 0xC3A660u,
    {0xC31CD0u, 0xC333E3u, 0xC3B1B0u, 0xC3C761u}, 0x12C35D0u,
    0x1460u, 0x1468u,
    0x4A90u, 0x12290u, 0x15320u, 0x153F0u, 0x155E8u, 0x157ECu, 0x157F0u, 0x15800u, 0x158B4u, 0x158B8u, 0x15A08u,
    0xE4u, 0x7200u, 0x418u, 0xFE8u, 0x10E0u, 0x1100u, 0x1130u, 0x11A0u, 0x1778u, 0x1840u, 0x1864u, 0x6ECDu,
    0x60u,
    0x158u, 0x180u,
    false,
};

constexpr GliderBuildTable kBuild27397682 = {
    0xCA7FA4u, 0xD25AA0u, 0xD269F0u, true, 0x474340u, 0x474960u, 0x17222A0u, 0x5B3820u, 0x478490u,
    0x1CDC900u, 0x1CEE610u,
    0x7DEC70u, 0xB89460u, 0x14u, 0x1CEE5B0u,
    0x102920, 0x1F9EC0u, 0x102BC0, 0x136B780u, 0x13A40F0u, 0x13A5830u,
    0x975497u, 0x9425C0u, 0xCC9B5Cu, 0xCAF530u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u}, 0x18A4B70u,
    0x11F319Fu, 0xDDF300u, 0x11F31A7u, 0xDE18A0u,
    0x11F43E0u, 0xEB4D30u, 0x11F3390u, 0xD4EAE0u,
    0xD4EC6Du, 0x5BD1A0u, 0x5C03F9u, 0x5BBAE0u, 0xD4ECB7u,
    {0xC380B3u, 0xC38121u, 0u}, 0xC2AEA0u,
    {0xC22510u, 0xC23C23u, 0xC2B9F0u, 0xC2CFA1u}, 0x12A8850u,
    0x1460u, 0x1468u,
    0x4A90u, 0x12120u, 0x15170u, 0x15240u, 0x15438u, 0x1563Cu, 0x15640u, 0x15650u, 0x156F4u, 0x156F8u, 0x15848u,
    0xE4u, 0x7200u, 0x418u, 0xFE8u, 0x10E0u, 0x1100u, 0x1130u, 0x11A0u, 0x1778u, 0x1840u, 0x1864u, 0x6ECDu,
    0x60u,
    0x158u, 0x180u,
    false,
};

constexpr GliderBuildTable kBuild27366926 = {
    0xC3FB24u, 0xCBC380u, 0xCBD2D0u, true, 0x43CDC0u, 0x43D3E0u, 0x1680F60u, 0x578A20u, 0x440EF0u,
    0x1C27900u, 0x1C39590u,
    0x794E30u, 0xB23860u, 0x14u, 0x1C39530u,
    0x615E0, 0x144E80u, 0x61780, 0x12DE280u, 0x1303770u, 0x1304EB0u,
    0x911B58u, 0x8F2980u, 0xC61804u, 0xC470B0u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u}, 0x1803730u,
    0x116913Fu, 0xD711C0u, 0x1169147u, 0xD73760u,
    0x116A2E0u, 0xE3BD30u, 0x1169328u, 0xCE5960u,
    0xCE5AEDu, 0x5823A0u, 0x5855F9u, 0x580CE0u, 0xCE5B37u,
    {0xBD08B3u, 0xBD0921u, 0u}, 0xBC42E0u,
    {0xBBBE5Fu, 0xBBD564u, 0xBC4E30u, 0xBC63A1u}, 0x121F050u,
    0x1460u, 0x1468u,
    0x4A20u, 0x11FF0u, 0x15040u, 0x15110u, 0x15308u, 0x154ECu, 0x154F0u, 0x15500u, 0x155B4u, 0x155B8u, 0x15708u,
    0xE4u, 0x71E0u, 0x418u, 0xFE0u, 0x10C0u, 0x10E0u, 0x1110u, 0x1180u, 0x1758u, 0x1820u, 0x1844u, 0x6EADu,
    0x60u,
    0x148u, 0x170u,
    false,
};

constexpr GliderBuildTable kBuild27314317 = {
    0xBE3FE4u, 0xC60440u, 0xC61390u, true, 0x403600u, 0x403C20u, 0x1619D20u, 0x53D970u, 0x407730u,
    0x1BBD900u, 0x1BCF490u,
    0x7468F0u, 0xACF400u, 0x14u, 0x1BCF430u,
    -0x5C60, 0xDADE0u, -0x5AC0, 0x1276800u, 0x129C030u, 0x129D770u,
    0x8BA428u, 0x8A2720u, 0xC05CC4u, 0xBEB570u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u}, 0x179C4F0u,
    0x110D13Fu, 0xD15080u, 0x110D147u, 0xD17620u,
    0x110E300u, 0xDDFA90u, 0x110D328u, 0xC897E0u,
    0xC8996Du, 0x5471E0u, 0x54A3F9u, 0x545C30u, 0xC899B7u,
    {0xB74F83u, 0xB74FF1u, 0u}, 0xB683E0u,
    {0xB5FF1Fu, 0xB61664u, 0xB699D0u, 0xB6A79Au}, 0x11C35D0u,
    0x1440u, 0x1448u,
    0x4A20u, 0x12670u, 0x156C0u, 0x15790u, 0x15998u, 0x15B7Cu, 0x15B80u, 0x15B90u, 0x15C34u, 0x15C38u, 0x15D88u,
    0xE4u, 0x71E0u, 0x418u, 0xFE0u, 0x10C0u, 0x10E0u, 0x1110u, 0x1180u, 0x1758u, 0x1820u, 0x1840u, 0x6EADu,
    0x60u,
    0x128u, 0x150u,
    false,
};

constexpr GliderBuildTable kBuild27290801 = {
    0xBCC184u, 0xC541A0u, 0xC550F0u, true, 0x3F4B00u, 0x3F5120u, 0x160B420u, 0x5236F0u, 0x3F8C30u,
    0x1BAD900u, 0x1BBF4D0u,
    0x72F7B0u, 0xAB75C0u, 0x14u, 0x1BBF470u,
    -0x14560, 0xCAE20u, -0x143C0, 0x1267F00u, 0x128D730u, 0x128EE70u,
    0x8A2628u, 0x88A920u, 0xBEDE84u, 0xBD3730u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u}, 0x178DBF0u,
    0x10FE4DDu, 0xD09780u, 0x10FE4E5u, 0xD0BD20u,
    0x10FF680u, 0xDD2AF0u, 0x10FE6C8u, 0xC7DA80u,
    0xC7DC92u, 0x52CF60u, 0x530179u, 0x52B9B0u, 0xC7DCDCu,
    {0xB5D143u, 0xB5D1B1u, 0u}, 0xB505A0u,
    {0xB480DFu, 0xB49824u, 0xB51B90u, 0xB5295Au}, 0x11B48D0u,
    0x1440u, 0x1448u,
    0x4A00u, 0x12650u, 0x156A0u, 0x15770u, 0x15978u, 0x15B5Cu, 0x15B60u, 0x15B70u, 0x15C14u, 0x15C18u, 0x15D68u,
    0xE4u, 0x71C0u, 0x418u, 0xFC0u, 0x10A0u, 0x10C0u, 0x10F0u, 0x1160u, 0x1738u, 0x1800u, 0x1820u, 0x6E8Du,
    0x60u,
    0x120u, 0x148u,
    false,
};

constexpr GliderBuildTable kBuild27267753 = {
    0xB92204u, 0xC1A0E0u, 0xC1B030u, true, 0x3BD800u, 0x3BDE20u, 0x15CBEA0u, 0x4EB130u, 0x3C1930u,
    0x1B6D900u, 0x1B7F4B0u,
    0x6F6870u, 0xA7DF40u, 0x14u, 0x1B7F450u,
    -0x53AE0, 0x8AE20u, -0x53940, 0x1225B40u, 0x124CF30u, 0x124E670u,
    0x869676u, 0x8517E0u, 0xBB3EC4u, 0xB997B0u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u}, 0x174E670u,
    0x10C2CBFu, 0xCCF100u, 0x10C2CC7u, 0xCD1500u,
    0x10C4140u, 0xD98070u, 0x10C2EA8u, 0xC438C0u,
    0xC43AD2u, 0x4F49A0u, 0x4F7B76u, 0x4F33F0u, 0xC43B1Cu,
    {0xB23183u, 0xB231F1u, 0u}, 0xB165E0u,
    {0xB0E11Fu, 0xB0F864u, 0xB17BD0u, 0xB1899Au}, 0x1178610u,
    0x1440u, 0x1448u,
    0x49E0u, 0x12630u, 0x15680u, 0x15750u, 0x15958u, 0x15B3Cu, 0x15B40u, 0x15B50u, 0x15BF4u, 0x15BF8u, 0x15D48u,
    0xE4u, 0x71C0u, 0x418u, 0xFC0u, 0x10A0u, 0x10C0u, 0x10F0u, 0x1160u, 0x1738u, 0x1800u, 0x1820u, 0x6E8Du,
    0x60u,
    0x118u, 0x140u,
    false,
};

constexpr GliderBuildTable kBuild27184849 = {
    0xC0B044u, 0xC966A0u, 0xC97550u, false, 0x2FFFA0u, 0x3005C0u, 0x1692B20u, 0x44CE70u, 0x3040D0u,
    0x1B596A0u, 0x1B6B050u,
    0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200, 0x780E0u, 0x73340, 0x12DDBA0u, 0x1308B90u, 0x130A2C0u,
    0x7C9336u, 0x7A1160u, 0xC2B051u, 0xC11570u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u}, 0x18152F0u,
    0x1151FBEu, 0xD47B80u, 0x1151FC6u, 0xD49F80u,
    0x1152FF7u, 0xE06A80u, 0x1152343u, 0xCBE030u,
    0xCBE242u, 0x456370u, 0x459596u, 0x454E00u, 0xCBE28Cu,
    {0xB9CF6Eu, 0xB9D523u, 0xB9D591u}, 0xB91780u,
    {0xB89C9Fu, 0xB8B314u, 0xB92070u, 0xB92A4Au}, 0x1219010u,
    0x1440u, 0x1448u,
    0x48C0u, 0x12010u, 0x14E10u, 0x14EE0u, 0x15108u, 0x152ECu, 0x152F0u, 0x15300u, 0x153B4u, 0x153B8u, 0x15508u,
    0x68u, 0x6F80u, 0x418u, 0xDA0u, 0xE80u, 0xEA0u, 0xED0u, 0xF40u, 0x1518u, 0x15E0u, 0x1600u, 0x6C4Du,
    0x48u,
    0x118u, 0x140u,
    false,
};

constexpr GliderBuildTable kBuild27140130 = {
    0xBC57C4u, 0xC4E680u, 0xC4F530u, false, 0x2E2A20u, 0x2E3040u, 0x161F7E0u, 0x42A9B0u, 0x2E6B50u,
    0x1AE1680u, 0x1AF2EF0u,
    0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0, 0x0u, 0, 0x126B6E0u, 0x1296150u, 0x1297880u,
    0x797EE4u, 0x7726A0u, 0xBE46F7u, 0xBCBC90u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u}, 0x17A1FB0u,
    0x10F39A2u, 0xCFA6C0u, 0x10F39AAu, 0xCFCAC0u,
    0x10F4C2Au, 0xDB3E00u, 0x10F3F60u, 0xC74C30u,
    0xC74E32u, 0x433EB0u, 0x4370D6u, 0x432940u, 0xC74E7Cu,
    {0xB5BF8Eu, 0xB5C543u, 0xB5C5B1u}, 0xB50DB0u,
    {0xB4A604u, 0xB4AA4Au, 0xB515F0u, 0xB51FAAu}, 0x11B0010u,
    0x1418u, 0x1420u,
    0x4890u, 0x11DD0u, 0x14B90u, 0x14C60u, 0x14E88u, 0x1506Cu, 0x15070u, 0x15080u, 0x15134u, 0x15138u, 0x15288u,
    0x68u, 0x6F60u, 0x418u, 0xD80u, 0xE60u, 0xE80u, 0xEB0u, 0xF20u, 0x14F8u, 0x15C0u, 0x15E0u, 0x6C2Du,
    0x0u,
    0x118u, 0x140u,
    false,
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

struct LookSettings {
    float mouse_sensitivity = 1.0f;
    bool invert_mouse_y = false;
    bool invert_stick_y = false;
};

struct GliderPoseSlotEntry {
    void* avatar = nullptr;
    void* machine = nullptr;
    void** orig_vt = nullptr;
    int32_t* riding_ptr = nullptr;
    uint8_t* machine_active_ptr = nullptr;
    const r10::GliderState* glider = nullptr;
    size_t machine_idx = 0u;
    int32_t saved_riding = -1;
    uint8_t saved_machine_active = 0u;
    bool is_local = false;
};

using JoltSetActiveFn      = void (WIN_ABI *)(void* physics, uint32_t body_id, uint8_t active);
using JoltGetBiFn          = void* (WIN_ABI *)(void* physics);
using JoltBodyIsActiveFn   = uint8_t (WIN_ABI *)(void* body_iface, const uint32_t* body_id);
using AvatarSeatSyncFn     = void (WIN_ABI *)(void* avatar, void* physics, float dt, const DtSeatXform* xf);
using PhysRaycastWorldFn   = uint8_t (WIN_ABI *)(void* physics, const double origin[4], const float dir[4], float max_dist,
                                                 const DtRawVec<uint32_t>* ignore_list, uint32_t ignore_body);
using SettingsDirFn        = const StockPath* (WIN_ABI *)();
using GetSettingsFn        = const void* (WIN_ABI *)();
using UpdateCameraFn       = void (WIN_ABI *)(void* world, void* input_state, r10::DtCamera* camera,
                                              void* cam_rig, float dt, void* override_machine, uint8_t paused);
using ScenePostFn          = void (WIN_ABI *)(void* renderer, void* cmd, void* view);
using ImGuiRenderFn        = void (WIN_ABI *)();
using AvatarWorldFn        = void (WIN_ABI *)(void* world);
using WalkerStepFn         = void (WIN_ABI *)(void* avatar, float dt, uint8_t flag);
using MachineGetSeatPoseFn = uint8_t (WIN_ABI *)(void* machine, r10::DtSeatPoseOut* out);
using NetRecvDispatchFn    = void (WIN_ABI *)(uint8_t* net, uint8_t* world, uint8_t* peer, const DtRawVec<uint8_t>* pkt);
using ClearHoldFn          = void (WIN_ABI *)(void* world, int32_t slot);
using ConnSendFn           = void (WIN_ABI *)(void* conn, uint8_t lane, const uint8_t* data, size_t len);
using DestroyDeviceFn      = void (WIN_ABI *)(void* dev);
using SdlPollEventFn       = bool (WIN_ABI *)(void* ev);
using SdlGetGamepadsFn     = uint32_t* (WIN_ABI *)(int* count);
using SdlOpenGamepadFn     = void* (WIN_ABI *)(uint32_t instance_id);
using SdlGetGamepadAxisFn  = int16_t (WIN_ABI *)(void* gp, int axis);
using SdlGetGamepadBtnFn   = bool (WIN_ABI *)(void* gp, int btn);
using SdlOpenAudioStreamFn = void* (WIN_ABI *)(uint32_t dev_id, const SdlAudioSpec* spec, void* cb, void* userdata);
using SdlPutAudioDataFn    = bool (WIN_ABI *)(void* stream, const void* buf, int len);
using SdlResumeAudioFn     = bool (WIN_ABI *)(void* stream);
using SdlGetAudioQueuedFn  = int (WIN_ABI *)(void* stream);
using SdlClearAudioFn      = bool (WIN_ABI *)(void* stream);
using SdlDestroyAudioFn    = void (WIN_ABI *)(void* stream);
using SdlSaveFileFn        = bool (WIN_ABI *)(const char* path, const void* data, size_t len);
using SdlRenamePathFn      = bool (WIN_ABI *)(const char* old_path, const char* new_path);
using SdlLoadFileFn        = void* (WIN_ABI *)(const char* path, size_t* out_size);
using SdlFreeFn            = void (WIN_ABI *)(void* ptr);

// Host & game function pointers
DtHostApi g_host_api{};
void* g_hmodule = nullptr;

DtTerrainQuery g_query_terrain{};
DtSurfaceHeightFn g_query_water = nullptr;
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
void* const* g_slot_sdl_rename_path = nullptr;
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
void* g_orig_net_recv[3]{};
void* g_orig_clear_hold[4]{};
void* g_orig_destroy_device = nullptr;
void* g_orig_poll_event = nullptr;

// Temporary per-player Walker machine vtable proxy during hook_avatar_pose_prep
// (Never touches World::machines[0], so zero conflict with vehicle-framework / qh400!)
constexpr size_t kWalkerVtableSlots = 128u;
void* g_glider_walker_vtable[kWalkerVtableSlots + 1u]{}; // [0] = RTTI (orig[-1]), [1..128] = vtable slots
void** g_glider_orig_walker_vtable = nullptr;
MachineGetSeatPoseFn g_orig_walker_get_seat_pose = nullptr;
GliderPoseSlotEntry g_pose_entries[r10_mp::kMaxPlayers16]{};
uint32_t g_pose_entry_count = 0u;
GliderPoseSlotEntry g_draw_entries[r10_mp::kMaxPlayers16]{};

// Core runtime state
r10::GliderSettings g_cfg{};
r10::GliderPaintState g_paint{};
r10::GliderState g_glider{};
r10::GliderCameraState g_cam{};
r10_mp::GliderMpSession g_mp{};
r10_gpu::GliderRenderer g_renderer{};
r10_gpu::CpuMeshBundle g_cpu_mesh{};
r10_audio::GliderAudioMixer g_audio{};
r10_hud::ImGuiApi g_ui{};

// MOD SETTINGS Paint UI selection state
uint32_t g_paint_zone_ui = 0u;
uint32_t g_paint_swatch_ui = 0u;
float g_paint_custom_rgb[3] = {0.90f, 0.42f, 0.08f};
char g_paint_ui_tmp[128]{};

// Scratch arrays kept in .bss so render/audio/step stack frames remain well under 3.5 KB
r10_gpu::GliderDrawItem g_draw_items[r10_gpu::kMaxDrawGliders]{};
r10_audio::RemoteAudioSource g_remote_audio_src[r10_mp::kMaxPlayers16]{};

uint8_t* g_active_net = nullptr;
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
dt_control_settings::FileState g_config_file;

// Input & fixed-tick -> render-frame audio/shadow handoff
bool g_prev_native_jump = false;
r10::DeployTrace g_deploy_trace{};
float g_last_cam_yaw = 0.0f;
bool g_have_cam_yaw = false;
r10::Vec3d g_last_cam_pos{0.0, 0.0, 0.0};
bool g_have_cam_pos = false;
float g_acc_mouse_dx = 0.0f;
float g_acc_mouse_dy = 0.0f;
float g_acc_mouse_wheel = 0.0f;
bool g_edge_cam_toggle = false;

// Fixed-tick audio event accumulator (populated in World::step, consumed & pumped in update_camera)
r10::GliderAudioEvents g_step_audio_ev{};

// Previous & current fixed-tick terrain elevation under local glider (interpolated at engine alpha for shadow)
float g_prev_ground_y = 0.0f;
float g_last_ground_y = 0.0f;
bool g_last_ground_valid = false;

// Lazy async background asset loader state (zero hitch on startup or unused worlds)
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

void trace_deploy(r10::DeployDiagnostic event) {
    if (g_cfg.deploy_diagnostics) g_deploy_trace.record(event);
}

void log_deploy(r10::DeployDiagnostic event) {
    using enum r10::DeployDiagnostic;
    const char* message = nullptr;
    switch (event) {
        case WorldTick: message = "Deploy check: world tick"; break;
        case WalkerMissing: message = "Deploy check: local Walker unavailable"; break;
        case Paused: message = "Deploy check: gameplay paused or menu open"; break;
        case InputMissing: message = "Deploy check: active input record unavailable"; break;
        case JumpEdge: message = "Deploy check: resolved Jump edge"; break;
        case Disabled: message = "Deploy check: glider disabled in settings"; break;
        case NotControllingWalker: message = "Deploy check: Walker control inactive"; break;
        case Riding: message = "Deploy check: Walker riding a vehicle"; break;
        case AvatarState: message = "Deploy check: Walker in water, climbing, or ragdolled"; break;
        case JoltInactive: message = "Deploy check: Walker physics body inactive or unavailable"; break;
        case JumpGrounded: message = "Deploy check: Jump while grounded"; break;
        case JumpTakeoffGrace: message = "Deploy check: Jump during takeoff grace"; break;
        case JumpCooldown: message = "Deploy check: Jump during stow cooldown"; break;
        case JumpTerrainMissing: message = "Deploy check: Jump with unavailable terrain height"; break;
        case JumpClearance: message = "Deploy check: Jump below required terrain clearance"; break;
        case Ready: message = "Deploy check: airborne and ready for Jump"; break;
        case JumpAccepted: message = "Deploy check: Jump accepted"; break;
    }
    host_log(DT_LOG_INFO, message);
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
             ok ? "Loaded multi-LOD QH4M v4 assets/ridge10_glider.qh4m + PBR textures + 48kHz glider audio"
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

// Send out-of-band 0xF9/0xFA packets directly over Peer::conn->vtable[0x10/8] (never BroadcastAll!)
void send_r10_net_packet(int32_t target_slot, int32_t exclude_slot, bool reliable,
                         const uint8_t* data, size_t len, void*) {
    if (!r10::is_aligned_user_ptr(g_active_net) || !data || len == 0u) return;
    auto* const* beg = *reinterpret_cast<uint8_t* const* const*>(g_active_net + g_build->off_net_peers_begin);
    const uintptr_t second = *reinterpret_cast<const uintptr_t*>(g_active_net + g_build->off_net_peers_end);
    if (!r10::is_aligned_user_ptr(beg)) return;
    size_t n_peers = 0u;
    if (g_build->vec_size_abi) {
        n_peers = static_cast<size_t>(second);
    } else {
        auto* const* end = reinterpret_cast<uint8_t* const*>(second);
        if (!r10::is_aligned_user_ptr(end) || end <= beg) return;
        n_peers = static_cast<size_t>(end - beg);
    }
    if (n_peers == 0u || n_peers > 64u) return;

    const uint8_t lane = reliable ? 0u : 1u;
    for (size_t i = 0u; i < n_peers; ++i) {
        uint8_t* peer = beg[i];
        if (!r10::is_aligned_user_ptr(peer)) continue;
        const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);
        if (!r10_mp::is_valid_slot(slot)) continue;
        if (target_slot >= 0) {
            if (slot != target_slot) continue;
        } else {
            if (slot == exclude_slot) continue;
        }
        void* conn = *reinterpret_cast<void**>(peer);
        if (!r10::is_aligned_user_ptr(conn)) continue;
        auto* const* vtable = *reinterpret_cast<void* const* const*>(conn);
        if (!r10::is_aligned_user_ptr(vtable)) continue;
        auto send_fn = reinterpret_cast<ConnSendFn>(vtable[0x10u / 8u]);
        if (send_fn) send_fn(conn, lane, data, len);
    }
}

// Dirt Town world/avatar helpers (hardened 8p/16p std::deque<Walker> + slot_table)
r10_mp::AvatarLookupOffsets make_avatar_offsets() {
    return {
        g_build->off_world_walker_pool,
        g_build->off_world_slot_table,
        g_build->off_world_first_walker,
        g_build->off_world_machines,
        g_build->walker_stride,
        g_build->vec_size_abi,
    };
}

int32_t read_world_local_slot(const void* world) {
    if (!r10::is_aligned_user_ptr(world)) return 0;
    const int32_t s = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
    return r10_mp::is_valid_slot(s) ? s : 0;
}

void* world_physics(void* world) {
    if (!g_build || !r10::is_aligned_user_ptr(world)) return nullptr;
    uint8_t* physics = static_cast<uint8_t*>(world) + g_build->off_world_physics;
    const auto* phys_inner = *reinterpret_cast<const uint8_t* const*>(physics + 0x28u);
    if (!r10::is_aligned_user_ptr(phys_inner)) return nullptr;
    const auto* jph_sys = *reinterpret_cast<const uint8_t* const*>(phys_inner + 0x38u);
    if (!r10::is_aligned_user_ptr(jph_sys)) return nullptr;
    return physics;
}

bool find_local_avatar_resolved(const void* world, r10_mp::ResolvedAvatar& out) {
    if (!r10::is_aligned_user_ptr(world)) { out = {}; return false; }
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(world) + g_build->off_world_local_slot);
    return r10_mp::safe_find_avatar_for_slot(world, make_avatar_offsets(), local_slot, out);
}


float query_terrain_cb(double x, double z, float hint_y, void* user) {
    return dt_sample_terrain_height(g_query_terrain, user, static_cast<float>(x), static_cast<float>(z), hint_y);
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

// Live Jolt capsule active check (exact match to stock avatar_world_step)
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

LookSettings read_game_look_settings() {
    LookSettings cfg{};
    if (!g_get_settings || !g_build) return cfg;
    const auto* s = static_cast<const uint8_t*>(g_get_settings());
    if (!r10::is_aligned_user_ptr(s)) return cfg;
    const float sens = *reinterpret_cast<const float*>(s + g_build->off_settings_volume + 0x0Cu);
    const uint8_t inv_m = s[g_build->off_settings_volume + 0x10u];
    const uint8_t inv_s = s[g_build->off_settings_volume + 0x11u];
    if (r10::isfinite_f(sens) && sens >= 0.05f && sens <= 10.0f) cfg.mouse_sensitivity = sens;
    if (inv_m <= 1u) cfg.invert_mouse_y = (inv_m != 0u);
    if (inv_s <= 1u) cfg.invert_stick_y = (inv_s != 0u);
    return cfg;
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

char g_cfg_path[512]{};
char g_cfg_buf[r10::kSettingsTomlCapacity]{};

bool read_config() {
    if (!g_slot_sdl_load_file || !*g_slot_sdl_load_file || !g_slot_sdl_free || !*g_slot_sdl_free) return false;
    if (!build_config_path(g_cfg_path, sizeof(g_cfg_path))) return false;
    if (!r10::read_settings_file(g_cfg_path, g_cfg, g_paint, reinterpret_cast<SdlLoadFileFn>(*g_slot_sdl_load_file),
                                 sdl_free, dt_control_settings::file_missing)) return false;
    const auto& tint = g_paint.slots[g_paint_zone_ui];
    if (tint.is_active()) {
        g_paint_custom_rgb[0] = tint.r;
        g_paint_custom_rgb[1] = tint.g;
        g_paint_custom_rgb[2] = tint.b;
    }
    return true;
}

bool write_config() {
    if (!g_slot_sdl_save_file || !*g_slot_sdl_save_file || !g_slot_sdl_rename_path || !*g_slot_sdl_rename_path)
        return false;
    char temp_path[sizeof(g_cfg_path) + 4u]{};
    cstr_append(temp_path, sizeof(temp_path), g_cfg_path);
    cstr_append(temp_path, sizeof(temp_path), ".tmp");

    const size_t len = r10::write_settings_toml(g_cfg, g_paint, g_cfg_buf);
    return reinterpret_cast<SdlSaveFileFn>(*g_slot_sdl_save_file)(temp_path, g_cfg_buf, len)
        && reinterpret_cast<SdlRenamePathFn>(*g_slot_sdl_rename_path)(temp_path, g_cfg_path);
}

void service_config() {
    if (g_config_file.needs_service()) {
        g_config_file.service(dt_control_settings::clock_ms(), read_config, [] {}, write_config);
    }
}

// Read Dirt Town's resolved control-scheme-independent WalkerInput for the local player!
r10::GliderInput read_native_walker_input(void* world, float ref_cam_yaw) {
    if (!r10::is_aligned_user_ptr(world)) return {};
    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t beg = *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_inputs);
    const uintptr_t end = *reinterpret_cast<const uintptr_t*>(w + g_build->off_world_inputs + 8u);
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + g_build->off_world_active_machine);
    return r10::read_walker_input(beg, end, active_idx, g_build->walker_input_stride, ref_cam_yaw, g_prev_native_jump, g_build->vec_size_abi);
}

void poll_gamepad_camera(float dt, bool invert_stick_y, float& out_dx_rad, float& out_dy_rad) {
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
    if (r10::absf(ry) > 0.14f) out_dy_rad = ry * 1.6f * dt * (invert_stick_y ? -1.0f : 1.0f);
    const bool rs_click = g_sdl_get_gp_btn(g_gamepad, 8 /*RIGHT_STICK*/);
    if (rs_click && !g_prev_gp_rs_click && g_glider.is_active()) {
        g_edge_cam_toggle = true;
    }
    g_prev_gp_rs_click = rs_click;
}

void pump_glider_audio(const r10::GliderAudioEvents& ev, const r10::Vec3d& cam_pos, float cam_yaw, bool paused) {
    const bool eff_muted = paused || g_window_minimized;
    const float vol = g_window_minimized ? 0.0f : (read_game_master_volume() * g_cfg.audio_volume);
    g_audio.set_targets(ev, vol, eff_muted);

    // Gather up to 15 remote glider 3D spatial audio sources (wind flyby + deploy/touchdown one-shots)
    uint32_t rcount = 0u;
    for (uint32_t s = 0u; s < r10_mp::kMaxPlayers16; ++s) {
        if (static_cast<int32_t>(s) == g_mp.local_slot) continue;
        auto& r = g_mp.remotes[s];
        const bool active = r.glider.is_active();
        const bool dep = r.pending_deploy_sfx;
        const bool td = r.pending_touchdown_sfx;
        r.pending_deploy_sfx = false;
        r.pending_touchdown_sfx = false;
        if (!active && !dep && !td) continue;
        auto& dst = g_remote_audio_src[rcount++];
        dst.player_slot = static_cast<int32_t>(s);
        dst.pos = active ? r.glider.pos : r.net_pos;
        dst.vel = r.glider.vel;
        dst.airspeed_mps = r.glider.airspeed_mps;
        dst.trigger_deploy = dep;
        dst.trigger_touchdown = td;
        dst.active = active;
    }
    g_audio.set_remote_targets(g_remote_audio_src, rcount, cam_pos, cam_yaw, vol, eff_muted);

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
        g_audio.render_stereo_chunk(r10_audio::GliderAudioMixer::kMixChunkFrames, g_glider.is_active() ? g_glider.bank : 0.0f);
        g_sdl_put_audio(g_audio_stream, g_audio.mix_buf, static_cast<int>(sizeof(g_audio.mix_buf)));
        ++safety;
    }
}

// Gather all active gliding players (local + up to 15 remote peers) into out_entries.
uint32_t gather_active_gliding_avatars(
    void* world,
    GliderPoseSlotEntry* out_entries,
    uint32_t max_entries,
    size_t& out_local_m_idx,
    bool& out_local_gliding) {
    out_local_m_idx = 0u;
    out_local_gliding = false;
    if ((!g_glider.is_active() && !g_mp.any_remote_active) || !r10::is_aligned_user_ptr(world) || max_entries == 0u) {
        return 0u;
    }

    const auto* wb = static_cast<const uint8_t*>(world);
    const int32_t local_slot = read_world_local_slot(world);
    const r10_mp::AvatarLookupOffsets off = make_avatar_offsets();

    const uintptr_t act_beg = *reinterpret_cast<const uintptr_t*>(wb + g_build->off_world_machine_active);
    const uintptr_t act_second = *reinterpret_cast<const uintptr_t*>(wb + g_build->off_world_machine_active + 8u);
    size_t act_count = 0u;
    if (r10::is_aligned_user_ptr(act_beg, 1u)) {
        if (g_build->vec_size_abi) {
            act_count = static_cast<size_t>(act_second);
            if (act_count > 4096u) act_count = 0u;
        } else if (r10::is_aligned_user_ptr(act_second, 1u) && act_second > act_beg) {
            act_count = static_cast<size_t>(act_second - act_beg);
        }
    }

    uint32_t n = 0u;
    auto try_add = [&](int32_t slot, const r10::GliderState* gs, bool is_local) {
        if (n >= max_entries || !gs || !gs->is_active()) return;
        r10_mp::ResolvedAvatar res{};
        if (!r10_mp::safe_find_avatar_for_slot(world, off, slot, res) || !res.walker) return;
        auto* avb = static_cast<uint8_t*>(res.walker);
        auto* riding_ptr = reinterpret_cast<int32_t*>(avb + g_build->off_avatar_riding);
        if (!is_local) {
            const uint8_t ragdoll = avb[g_build->off_avatar_ragdoll];
            if (*riding_ptr >= 0 || ragdoll != 0u) return;
        }
        auto& e = out_entries[n++];
        e = {};
        e.avatar = res.walker;
        e.machine = res.machine;
        e.riding_ptr = riding_ptr;
        e.machine_active_ptr = (res.machine_idx < act_count) ? reinterpret_cast<uint8_t*>(act_beg + res.machine_idx) : nullptr;
        e.glider = gs;
        e.machine_idx = res.machine_idx;
        e.is_local = is_local;
        if (is_local) {
            out_local_m_idx = res.machine_idx;
            out_local_gliding = true;
        }
    };

    if (g_glider.is_active()) {
        try_add(local_slot, &g_glider, true);
    }
    if (g_mp.any_remote_active) {
        for (uint32_t s = 0u; s < r10_mp::kMaxPlayers16; ++s) {
            if (static_cast<int32_t>(s) == local_slot) continue;
            if (g_mp.remotes[s].glider.is_active()) {
                try_add(static_cast<int32_t>(s), &g_mp.remotes[s].glider, false);
            }
        }
    }
    return n;
}

// ---------- Hooks ----------

uint32_t WIN_ABI hook_walker_seat_count(void*) {
    return 0u;
}

uint8_t WIN_ABI hook_machine_get_seat_pose(void* machine, r10::DtSeatPoseOut* out) {
    if (machine && out) {
        for (uint32_t i = 0u; i < g_pose_entry_count; ++i) {
            if (g_pose_entries[i].machine == machine && g_pose_entries[i].glider) {
                r10::build_glider_seat_pose(*g_pose_entries[i].glider, *out);
                return 1u;
            }
        }
    }
    return g_orig_walker_get_seat_pose ? g_orig_walker_get_seat_pose(machine, out) : 0u;
}

void WIN_ABI hook_avatar_pose_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_pose_prep);
    if ((!g_glider.is_active() && !g_mp.any_remote_active) || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }

    size_t local_m_idx = 0u;
    bool local_gliding = false;
    const uint32_t count = gather_active_gliding_avatars(
        world, g_pose_entries, r10_mp::kMaxPlayers16, local_m_idx, local_gliding);
    if (count == 0u) {
        if (orig) orig(world);
        return;
    }

    auto* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    auto* fp_ptr   = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_fp_machine);
    const int32_t saved_mode = *mode_ptr;
    const int32_t saved_fp = *fp_ptr;

    if (local_gliding) {
        if (saved_mode == 2) *mode_ptr = 1;
        // Hide ONLY the local pilot's head in 1st-person while keeping all remote pilots' heads visible!
        *fp_ptr = g_cam.first_person ? static_cast<int32_t>(local_m_idx + 1u) : 0;
    }

    const size_t get_seat_pose_slot  = static_cast<size_t>(g_build->off_vtable_get_seat_pose) / sizeof(void*);
    const size_t get_seat_count_slot = static_cast<size_t>(g_build->off_vtable_get_seat_count) / sizeof(void*);
    const bool valid_vtable_slots = (g_build->off_vtable_get_seat_pose != 0u)
        && (g_build->off_vtable_get_seat_count != 0u)
        && ((g_build->off_vtable_get_seat_pose % sizeof(void*)) == 0u)
        && ((g_build->off_vtable_get_seat_count % sizeof(void*)) == 0u)
        && (get_seat_pose_slot < kWalkerVtableSlots)
        && (get_seat_count_slot < kWalkerVtableSlots);
    void** const glider_shadow_vt = &g_glider_walker_vtable[1];

    g_pose_entry_count = count;
    for (uint32_t i = 0u; i < count; ++i) {
        auto& e = g_pose_entries[i];
        e.saved_riding = *e.riding_ptr;
        if (e.saved_riding < 0) *e.riding_ptr = static_cast<int32_t>(e.machine_idx);
        if (e.machine_active_ptr) {
            e.saved_machine_active = *e.machine_active_ptr;
            *e.machine_active_ptr = 1u;
        }
        if (valid_vtable_slots && r10::is_aligned_user_ptr(e.machine)) {
            void** orig_vt = *reinterpret_cast<void***>(e.machine);
            if (r10::is_aligned_user_ptr(orig_vt) && orig_vt != glider_shadow_vt) {
                if (g_glider_orig_walker_vtable == nullptr) {
                    g_glider_walker_vtable[0] = orig_vt[-1];
                    for (size_t k = 0u; k < kWalkerVtableSlots; ++k) g_glider_walker_vtable[1u + k] = orig_vt[k];
                    g_orig_walker_get_seat_pose = reinterpret_cast<MachineGetSeatPoseFn>(orig_vt[get_seat_pose_slot]);
                    g_glider_walker_vtable[1u + get_seat_pose_slot] = reinterpret_cast<void*>(&hook_machine_get_seat_pose);
                    g_glider_walker_vtable[1u + get_seat_count_slot] = reinterpret_cast<void*>(&hook_walker_seat_count);
                    g_glider_orig_walker_vtable = orig_vt;
                }
                if (orig_vt == g_glider_orig_walker_vtable) {
                    e.orig_vt = orig_vt;
                    *reinterpret_cast<void***>(e.machine) = glider_shadow_vt;
                }
            }
        }
    }

    if (orig) orig(world);

    for (uint32_t idx = count; idx > 0u; --idx) {
        auto& e = g_pose_entries[idx - 1u];
        if (e.machine && e.orig_vt) *reinterpret_cast<void***>(e.machine) = e.orig_vt;
        if (e.machine_active_ptr) *e.machine_active_ptr = e.saved_machine_active;
        *e.riding_ptr = e.saved_riding;
    }
    g_pose_entry_count = 0u;
    if (local_gliding) {
        *fp_ptr = saved_fp;
        *mode_ptr = saved_mode;
    }
}

void WIN_ABI hook_avatar_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_draw_prep);
    if ((!g_glider.is_active() && !g_mp.any_remote_active) || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    size_t local_m_idx = 0u;
    bool local_gliding = false;
    const uint32_t count = gather_active_gliding_avatars(
        world, g_draw_entries, r10_mp::kMaxPlayers16, local_m_idx, local_gliding);
    if (count == 0u) {
        if (orig) orig(world);
        return;
    }
    auto* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t saved_mode = *mode_ptr;
    for (uint32_t i = 0u; i < count; ++i) {
        g_draw_entries[i].saved_riding = *g_draw_entries[i].riding_ptr;
        if (g_draw_entries[i].saved_riding < 0) {
            *g_draw_entries[i].riding_ptr = static_cast<int32_t>(g_draw_entries[i].machine_idx);
        }
    }
    if (local_gliding && saved_mode == 2) *mode_ptr = 1;
    if (orig) orig(world);
    if (local_gliding) *mode_ptr = saved_mode;
    for (uint32_t i = count; i > 0u; --i) {
        *g_draw_entries[i - 1u].riding_ptr = g_draw_entries[i - 1u].saved_riding;
    }
}

void WIN_ABI hook_avatar_tool_draw_prep(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_tool_draw_prep);
    if ((!g_glider.is_active() && !g_mp.any_remote_active) || !r10::is_aligned_user_ptr(world)) {
        if (orig) orig(world);
        return;
    }
    size_t local_m_idx = 0u;
    bool local_gliding = false;
    const uint32_t count = gather_active_gliding_avatars(
        world, g_draw_entries, r10_mp::kMaxPlayers16, local_m_idx, local_gliding);
    if (count == 0u) {
        if (orig) orig(world);
        return;
    }
    auto* mode_ptr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(world) + g_build->off_world_control_mode);
    const int32_t saved_mode = *mode_ptr;
    for (uint32_t i = 0u; i < count; ++i) {
        g_draw_entries[i].saved_riding = *g_draw_entries[i].riding_ptr;
        if (g_draw_entries[i].saved_riding < 0) {
            *g_draw_entries[i].riding_ptr = static_cast<int32_t>(g_draw_entries[i].machine_idx);
        }
    }
    if (local_gliding && saved_mode == 2) *mode_ptr = 1;
    if (orig) orig(world);
    for (uint32_t i = 0u; i < count; ++i) {
        void* avatar = g_draw_entries[i].avatar;
        if (r10::is_aligned_user_ptr(avatar)) dt_hide_avatar_tools(avatar, g_build->off_avatar_riding);
    }
    if (local_gliding) *mode_ptr = saved_mode;
    for (uint32_t i = count; i > 0u; --i) {
        *g_draw_entries[i - 1u].riding_ptr = g_draw_entries[i - 1u].saved_riding;
    }
}

template <size_t Site>
void WIN_ABI hook_net_recv_dispatch_call(uint8_t* net, uint8_t* world, uint8_t* peer, const DtRawVec<uint8_t>* pkt) {
    g_active_net = net;
    if (r10::is_aligned_user_ptr(world)) {
        g_mp.set_local_slot(read_world_local_slot(world));
    }
    if (r10::is_aligned_user_ptr(peer) && pkt) {
        const uint8_t* pkt_data = nullptr;
        size_t len = 0u;
        if (r10_mp::resolve_net_packet_bytes(
                pkt->begin, pkt->end, g_build->vec_size_abi, 1024u * 1024u, pkt_data, len)) {
            const int32_t slot = *reinterpret_cast<const int32_t*>(peer + 0x08u);
            if (g_mp.handle_net_packet(slot, pkt_data, len, g_glider)) {
                if (g_mp.any_remote_active) request_assets_async();
                return; // Consumed 0xF9 / 0xFA cleanly; never touches stock or other mods!
            }
        }
    }
    auto orig = reinterpret_cast<NetRecvDispatchFn>(g_orig_net_recv[Site]);
    if (orig) orig(net, world, peer, pkt);
}

template <size_t Site>
void WIN_ABI hook_clear_hold_pairs(void* world, int32_t slot) {
    if (slot < 0) {
        g_active_net = nullptr;
    }
    g_mp.on_player_disconnected_or_reset(slot);
    auto orig = reinterpret_cast<ClearHoldFn>(g_orig_clear_hold[Site]);
    if (orig) orig(world, slot);
}

void reset_glider_for_world(void* world) {
    g_glider.reset_stowed();
    g_mp.reset_session();
    g_audio.silence_remotes();
    g_cam.initialized = false;
    g_renderer.reset_motion_history();
    g_last_world = world;
    g_prev_native_jump = false;
    g_deploy_trace = {};
    g_have_cam_yaw = false;
    g_have_cam_pos = false;
    g_step_audio_ev = {};
    g_prev_ground_y = 0.0f;
    g_last_ground_y = 0.0f;
    g_last_ground_valid = false;
}

void step_remote_gliders_in_world(void* world, float fixed_dt, const r10::Vec3d& ref_pos, bool have_ref) {
    if (!g_mp.any_remote_active) return;
    g_mp.step_remotes_fixed_tick(fixed_dt, ref_pos, have_ref, &query_terrain_cb, world);

    // Safety reconciliation: if a remote player entered a stock vehicle or ragdolled before a stow packet arrived, stow cleanly
    const r10_mp::AvatarLookupOffsets off = make_avatar_offsets();
    bool cleared = false;
    for (uint32_t s = 0u; s < r10_mp::kMaxPlayers16; ++s) {
        if (static_cast<int32_t>(s) == g_mp.local_slot || !g_mp.remotes[s].glider.is_active()) continue;
        r10_mp::ResolvedAvatar res{};
        if (r10_mp::safe_find_avatar_for_slot(world, off, static_cast<int32_t>(s), res) && res.walker) {
            const auto* avb = static_cast<const uint8_t*>(res.walker);
            const int32_t riding = *reinterpret_cast<const int32_t*>(avb + g_build->off_avatar_riding);
            const uint8_t ragdoll = avb[g_build->off_avatar_ragdoll];
            if (riding >= 0 || ragdoll != 0u) {
                g_mp.remotes[s].stow_keep_epoch();
                cleared = true;
            }
        }
    }
    if (cleared) g_mp.recount_active_remotes();
}

void WIN_ABI hook_avatar_world_step(void* world) {
    auto orig = reinterpret_cast<AvatarWorldFn>(g_orig_avatar_world_step);
    if (!r10::is_aligned_user_ptr(world)) {
        g_glider.clear_on_foot_deploy();
        if (orig) orig(world);
        return;
    }
    if (world != g_last_world) {
        reset_glider_for_world(world);
    }
    trace_deploy(r10::DeployDiagnostic::WorldTick);

    g_in_gameplay = true;
    const float fixed_dt = read_engine_fixed_dt();
    g_mp.set_local_slot(read_world_local_slot(world));
    if (g_active_net) {
        g_mp.maybe_request_late_join_sync();
    }

    r10_mp::ResolvedAvatar local{};
    void* av = find_local_avatar_resolved(world, local) ? local.walker : nullptr;
    g_current_local_avatar = av;
    void* physics = world_physics(world);
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || g_last_paused;

    if (!r10::is_aligned_user_ptr(av)) {
        trace_deploy(r10::DeployDiagnostic::WalkerMissing);
        g_glider.clear_on_foot_deploy();
        if (g_glider.is_active()) {
            g_glider.reset_stowed();
            g_mp.notify_local_stow(g_glider, false);
            g_step_audio_ev.active = false;
        }
        if (orig) orig(world);
        step_remote_gliders_in_world(world, fixed_dt, g_last_cam_pos, g_have_cam_pos);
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
    const r10::Vec3d ref_pos = g_have_cam_pos ? g_last_cam_pos : r10::Vec3d{av_pos[0], av_pos[1], av_pos[2]};

    // 1) If already gliding at tick start: step fixed-timestep physics and move avatar via stock avatar_seat_sync
    if (g_glider.is_active()) {
        if (ctrl_mode != 2 || riding >= 0 || ragdoll != 0u || climb != 0) {
            g_glider.reset_stowed();
            g_mp.notify_local_stow(g_glider, false);
            g_step_audio_ev.active = false;
            if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                g_jolt_set_active(physics, jolt_id, 1u);
            }
            if (orig) orig(world);
            step_remote_gliders_in_world(world, fixed_dt, ref_pos, true);
            return;
        }

        if (!menu_open) {
            const r10::GliderInput g_in = read_native_walker_input(world, ref_yaw);

            g_glider.snapshot_prev();
            g_prev_ground_y = g_last_ground_y;

            r10::GroundProbe probe{};
            if (g_query_terrain.address) {
                const float gx = static_cast<float>(g_glider.pos.x);
                const float gz = static_cast<float>(g_glider.pos.z);
                const float hint = static_cast<float>(g_glider.pos.y) + 8.0f;
                const float h0 = dt_sample_terrain_height(g_query_terrain, world, gx, gz, hint);
                if (r10::isfinite_f(h0)) {
                    probe.terrain_y = h0;
                    probe.terrain_valid = true;
                    if (!g_last_ground_valid) g_prev_ground_y = h0;
                    g_last_ground_y = h0;
                    g_last_ground_valid = true;
                    // Skip the 2 slope queries when ridge lift is disabled (cuts terrain queries by 66%)
                    if (g_cfg.ridge_lift) {
                        constexpr float kSpanSample = 4.5f;
                        const float hx = dt_sample_terrain_height(g_query_terrain, world, gx + kSpanSample, gz, h0 + 8.0f);
                        const float hz = dt_sample_terrain_height(g_query_terrain, world, gx, gz + kSpanSample, h0 + 8.0f);
                        if (r10::isfinite_f(hx) && r10::isfinite_f(hz)) {
                            const float dhdx = (hx - h0) / kSpanSample;
                            const float dhdz = (hz - h0) / kSpanSample;
                            probe.terrain_normal = r10::normalize_or({-dhdx, 1.0f, -dhdz}, {0.0f, 1.0f, 0.0f});
                        }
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
                if (physics && jolt_id != 0xFFFFFFFFu && g_jolt_set_active) {
                    g_jolt_set_active(physics, jolt_id, 0u);
                }
                const r10::Mat3 basis = g_glider.world_basis();
                const r10::HarnessPose hp = r10::compute_harness_pose(g_glider.weight_pitch, g_glider.weight_roll, g_glider.deploy_t);
                const r10::Vec3d hips_w = g_glider.pos + basis.mul(hp.pilot_hips_glider);
                sync_avatar_to_world_pos(av, physics, fixed_dt, hips_w.x, hips_w.y, hips_w.z, g_glider.yaw);
                *reinterpret_cast<float*>(avb + g_build->off_avatar_anim_timer) += fixed_dt;
                g_mp.maybe_send_local_tick(g_glider);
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
                g_mp.notify_local_stow(g_glider, g_glider.landed_soft);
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
        step_remote_gliders_in_world(world, fixed_dt, ref_pos, true);
        return;
    }

    // 2) Stowed at tick start: run stock on-foot avatar_world_step first, then check mid-air Jump deploy!
    g_in_glider_avatar_step = false;
    g_step_local_avatar = nullptr;
    g_step_avatar_jolt_id = 0xFFFFFFFFu;
    if (orig) orig(world);
    step_remote_gliders_in_world(world, fixed_dt, ref_pos, true);

    if (menu_open) {
        g_glider.clear_on_foot_deploy();
        g_prev_native_jump = true;
        trace_deploy(r10::DeployDiagnostic::Paused);
        return;
    }

    using enum r10::DeployDiagnostic;
    const r10::GliderInput g_in = read_native_walker_input(world, ref_yaw);
    if (!g_in.valid_record) {
        trace_deploy(InputMissing);
        g_glider.clear_on_foot_deploy();
        g_prev_native_jump = true;
        return;
    }
    if (g_in.jump_pressed) trace_deploy(JumpEdge);
    const uint8_t* gptr = *reinterpret_cast<const uint8_t* const*>(avb + g_build->off_avatar_ground_ptr);
    const bool on_ground = r10::is_aligned_user_ptr(gptr, 1u) && (gptr[0] != 0u);
    if (on_ground || !g_cfg.enabled) {
        if (!g_cfg.enabled) trace_deploy(Disabled);
        else if (g_in.jump_pressed) trace_deploy(JumpGrounded);
        g_glider.update_on_foot_can_deploy(false, true, 0.0f, av_vel[1], g_in, g_cfg, fixed_dt);
        return;
    }

    const auto* wb = static_cast<const uint8_t*>(world);
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(wb + g_build->off_world_active_machine);
    const bool is_walker_active_machine = active_idx >= 0 && static_cast<size_t>(active_idx) == local.machine_idx;
    const bool stock_eligible = (ctrl_mode == 2) && is_walker_active_machine && (riding < 0)
        && (in_water == 0u) && (climb == 0) && (ragdoll == 0u);
    const bool eligible = stock_eligible && is_avatar_jolt_body_active(physics, av);
    if (!eligible) {
        if (g_cfg.deploy_diagnostics) {
            if (ctrl_mode != 2 || !is_walker_active_machine) trace_deploy(NotControllingWalker);
            else if (riding >= 0) trace_deploy(Riding);
            else if (!stock_eligible) trace_deploy(AvatarState);
            else trace_deploy(JoltInactive);
        }
        g_glider.update_on_foot_can_deploy(false, false, 0.0f, av_vel[1], g_in, g_cfg, fixed_dt);
        return;
    }

    // Lazy async asset pre-warm on first airborne eligible frame (0 ms startup cost when never used!)
    request_assets_async();

    const float ty = dt_sample_terrain_height(g_query_terrain, world, static_cast<float>(av_pos[0]),
                                              static_cast<float>(av_pos[2]), static_cast<float>(av_pos[1]) + 2.0f);
    const bool terrain_valid = r10::isfinite_f(ty);
    const float feet_agl = terrain_valid ? r10::maxf(0.0f, static_cast<float>(av_pos[1]) - ty) : 0.0f;

    r10::DeployGate gate{};
    const bool deploy = g_glider.update_on_foot_can_deploy(eligible, on_ground, feet_agl, av_vel[1], g_in, g_cfg,
                                                           fixed_dt, g_cfg.deploy_diagnostics ? &gate : nullptr);
    if (gate == r10::DeployGate::Ready) trace_deploy(Ready);
    if (g_in.jump_pressed) {
        switch (gate) {
            case r10::DeployGate::Ineligible: break;
            case r10::DeployGate::TakeoffGrace: trace_deploy(JumpTakeoffGrace); break;
            case r10::DeployGate::Cooldown: trace_deploy(JumpCooldown); break;
            case r10::DeployGate::Clearance: trace_deploy(terrain_valid ? JumpClearance : JumpTerrainMissing); break;
            case r10::DeployGate::Ready: break;
        }
    }
    if (deploy) {
        trace_deploy(JumpAccepted);
        const r10::Vec3d feet{av_pos[0], av_pos[1], av_pos[2]};
        const r10::Vec3 v{av_vel[0], av_vel[1], av_vel[2]};
        r10::GliderAudioEvents deploy_ev{};
        g_glider.begin_deploy(feet, v, ref_yaw, deploy_ev);
        if (deploy_ev.trigger_deploy) g_step_audio_ev.trigger_deploy = true;
        g_step_audio_ev.active = true;
        g_step_audio_ev.airspeed_mps = g_glider.airspeed_mps;
        if (terrain_valid) {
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
        g_mp.notify_local_deploy(g_glider);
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
    service_config();

    if (!r10::is_aligned_user_ptr(world) || !camera) return;

    const float render_dt = (dt > 0.0f && dt < 0.1f) ? dt : (1.0f / 60.0f);
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    const float engine_alpha = read_engine_interp_alpha();

    if (menu_open) {
        g_glider.clear_on_foot_deploy();
        g_prev_native_jump = true;
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_edge_cam_toggle = false;
        if (g_glider.is_active()) {
            g_glider.update_render_pose(engine_alpha);
            g_cam.update(g_glider.render_pose, *camera, 0.0f, &query_terrain_cb, world);
        }
        const r10::Vec3d cam_p{camera->pos_x, camera->pos_y, camera->pos_z};
        r10::GliderAudioEvents silent{};
        pump_glider_audio(silent, cam_p, camera->yaw, true);
        g_last_cam_yaw = camera->yaw;
        g_have_cam_yaw = true;
        g_last_cam_pos = cam_p;
        g_have_cam_pos = true;
        return;
    }

    if (g_glider.is_active()) {
        g_glider.update_render_pose(engine_alpha);

        const LookSettings look = read_game_look_settings();
        float gp_dx = 0.0f, gp_dy = 0.0f;
        poll_gamepad_camera(render_dt, look.invert_stick_y, gp_dx, gp_dy);
        if (g_edge_cam_toggle) {
            g_cam.toggle_view();
            g_edge_cam_toggle = false;
        }
        const float sens = kLookRadPerPx * look.mouse_sensitivity;
        const float m_dy = g_acc_mouse_dy * sens * (look.invert_mouse_y ? -1.0f : 1.0f);
        g_cam.apply_look(g_acc_mouse_dx * sens + gp_dx, m_dy + gp_dy, g_acc_mouse_wheel, false);
        g_acc_mouse_dx = 0.0f;
        g_acc_mouse_dy = 0.0f;
        g_acc_mouse_wheel = 0.0f;
        g_cam.update(g_glider.render_pose, *camera, render_dt, &query_terrain_cb, world);
    }

    const r10::Vec3d cam_p{camera->pos_x, camera->pos_y, camera->pos_z};
    r10::GliderAudioEvents audio_ev = g_step_audio_ev;
    g_step_audio_ev.trigger_deploy = false;
    g_step_audio_ev.trigger_touchdown = false;
    if (!g_glider.is_active()) {
        audio_ev.active = false;
    }
    pump_glider_audio(audio_ev, cam_p, camera->yaw, false);
    g_last_cam_yaw = camera->yaw;
    g_have_cam_yaw = true;
    g_last_cam_pos = cam_p;
    g_have_cam_pos = true;
}

void reset_world_session() {
    g_in_gameplay = false;
    g_last_paused = false;
    g_active_net = nullptr;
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
    if (g_in_gameplay && (g_glider.is_active() || g_mp.any_remote_active)
        && __atomic_load_n(&g_asset_state, __ATOMIC_ACQUIRE) == kAssetsReady) {
        const float engine_alpha = read_engine_interp_alpha();
        uint32_t n_items = 0u;
        if (g_glider.is_active()) {
            const float interp_ground_y = r10::lerpf(g_prev_ground_y, g_last_ground_y, engine_alpha);
            g_draw_items[n_items++] = {
                &g_glider,
                static_cast<uint32_t>(g_mp.local_slot),
                interp_ground_y,
                g_last_ground_valid,
                true,
                g_paint.slots,
            };
        }
        if (g_mp.any_remote_active) {
            for (uint32_t s = 0u; s < r10_mp::kMaxPlayers16 && n_items < r10_gpu::kMaxDrawGliders; ++s) {
                if (static_cast<int32_t>(s) == g_mp.local_slot) continue;
                const auto& r = g_mp.remotes[s];
                if (!r.glider.is_active()) continue;
                const float r_gy = r10::lerpf(r.prev_ground_y, r.last_ground_y, engine_alpha);
                g_draw_items[n_items++] = {&r.glider, s, r_gy, r.ground_valid, false, nullptr};
            }
        }
        if (n_items > 0u) {
            g_renderer.draw_gliders_batched(renderer, cmd, view, g_draw_items, n_items, engine_alpha, g_cpu_mesh, &vm_free);
            static bool s_logged_first_draw = false;
            if (!s_logged_first_draw && g_renderer.gpu_uploaded && g_renderer.pipe_opaque) {
                s_logged_first_draw = true;
                host_log(DT_LOG_INFO, "First live RIDGE 10 multi-LOD D3D12 PBR frame rendered (batched 16p ready)");
            }
        }
    }
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

template <int SiteIdx>
void WIN_ABI hook_imgui_render_site() {
    if (g_cfg.deploy_diagnostics) g_deploy_trace.render(SiteIdx == 1, log_deploy);
    if constexpr (SiteIdx != 1) {
        if (g_in_gameplay || g_last_world != nullptr) {
            reset_world_session();
        }
    } else if (g_in_gameplay && !g_last_paused && g_cfg.enabled && g_cfg.show_hud) {
        if (!g_menu_open_flag || *g_menu_open_flag == 0u) {
            r10_hud::draw_glider_overlay(g_ui, g_glider, g_cam.first_person);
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

void draw_paint_swatch_box(float r, float g, float b, float box_sz) {
    if (!g_ui.cursor) return;
    const r10_hud::Vec2 p = g_ui.cursor();
    if (g_ui.get_win_drawlist && g_ui.add_rect_filled && g_ui.add_rect) {
        void* dl = g_ui.get_win_drawlist();
        if (dl) {
            const uint8_t r8 = r10::color_float_to_u8(r);
            const uint8_t g8 = r10::color_float_to_u8(g);
            const uint8_t b8 = r10::color_float_to_u8(b);
            g_ui.add_rect_filled(dl, {p.x, p.y + 2.0f}, {p.x + box_sz, p.y + 2.0f + box_sz}, r10_hud::abgr(r8, g8, b8, 255u), 3.0f, 0);
            g_ui.add_rect(dl, {p.x, p.y + 2.0f}, {p.x + box_sz, p.y + 2.0f + box_sz}, r10_hud::abgr(36, 32, 28, 240u), 3.0f, 1.2f, 0);
        }
    }
    if (g_ui.dummy) g_ui.dummy({box_sz + 4.0f, box_sz + 4.0f});
}

// Native MOD SETTINGS -> RIDGE 10 GLIDER section
void on_mod_settings_ui(float row_height, void*) {
    service_config();
    if (!g_ui.draw_label || !g_ui.paper_button || !g_ui.same_line || !g_ui.cursor || !g_ui.font_size) return;

    const float unit = g_ui.font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    const r10_hud::Vec2 origin = g_ui.cursor();
    if (!g_config_file.ready()) {
        g_ui.draw_label(0, {origin.x, origin.y + unit * 0.25f}, "Ridge 10 settings unavailable. Retrying...", 0.0f, 0);
        if (g_ui.dummy) g_ui.dummy({0.0f, line_h});
        return;
    }
    bool dirty = false;

    if (g_ui.paper_button(g_cfg.enabled ? "Glider: ON###r10_en" : "Glider: OFF###r10_en", 0u, g_cfg.enabled ? 0u : 1u, 0.85f, nullptr)) {
        g_cfg.enabled = !g_cfg.enabled;
        if (!g_cfg.enabled && g_glider.is_active()) {
            g_glider.reset_stowed();
            g_mp.notify_local_stow(g_glider, false);
        }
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

        // Row 3: Multi-zone Glider Paint — Zone selector + Swatch picker + Apply Swatch
        if (g_paint_zone_ui >= r10::kPaintZoneCount) g_paint_zone_ui = 0u;
        if (g_paint_swatch_ui >= r10::kStockSwatchCount) g_paint_swatch_ui = 0u;

        g_ui.set_cursor({origin.x, origin.y + line_h * 2.0f});
        if (g_ui.paper_button("Paint Zone >###r10_pzn", 0u, 0u, 0.82f, nullptr)) {
            g_paint_zone_ui = (g_paint_zone_ui + 1u) % r10::kPaintZoneCount;
            if (g_paint.slots[g_paint_zone_ui].is_active()) {
                g_paint_custom_rgb[0] = g_paint.slots[g_paint_zone_ui].r;
                g_paint_custom_rgb[1] = g_paint.slots[g_paint_zone_ui].g;
                g_paint_custom_rgb[2] = g_paint.slots[g_paint_zone_ui].b;
            }
        }
        g_ui.same_line(0.0f, unit * 0.30f);
        if (g_ui.paper_button("< Swatch###r10_psp", 0u, 0u, 0.80f, nullptr)) {
            g_paint_swatch_ui = (g_paint_swatch_ui + r10::kStockSwatchCount - 1u) % r10::kStockSwatchCount;
        }
        g_ui.same_line(0.0f, unit * 0.25f);
        if (g_ui.paper_button("Swatch >###r10_psn", 0u, 0u, 0.80f, nullptr)) {
            g_paint_swatch_ui = (g_paint_swatch_ui + 1u) % r10::kStockSwatchCount;
        }
        g_ui.same_line(0.0f, unit * 0.30f);
        const auto& sw = r10::kStockSwatches[g_paint_swatch_ui];
        draw_paint_swatch_box(sw.r, sw.g, sw.b, unit * 1.10f);
        g_ui.same_line(0.0f, unit * 0.30f);
        if (g_ui.paper_button("Apply Swatch###r10_pap", 0u, 0u, 0.82f, nullptr)) {
            if (g_paint.apply_swatch(g_paint_zone_ui, g_paint_swatch_ui)) {
                g_paint_custom_rgb[0] = sw.r;
                g_paint_custom_rgb[1] = sw.g;
                g_paint_custom_rgb[2] = sw.b;
                dirty = true;
            }
        }
        char slot_val[24]{};
        r10::format_paint_slot_value(g_paint.slots[g_paint_zone_ui], slot_val, sizeof(slot_val));
        g_paint_ui_tmp[0] = '\0';
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), r10::kPaintZones[g_paint_zone_ui].label);
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), ": ");
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), sw.name);
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), " [");
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), slot_val);
        cstr_append(g_paint_ui_tmp, sizeof(g_paint_ui_tmp), "]");
        const float paint_label_y = origin.y + line_h * 3.0f;
        g_ui.draw_label(0, {origin.x, paint_label_y}, g_paint_ui_tmp, 0.0f, 0);

        // Row 4: Optional Custom RGB sliders + Apply RGB + Reset Zone / Reset All to Stock
        g_ui.set_cursor({origin.x, paint_label_y + unit * 1.3f});
        if (g_ui.slider_float) {
            g_ui.slider_float("R###r10_pr", &g_paint_custom_rgb[0], 0.0f, 1.0f, 0.0f);
            g_ui.slider_float("G###r10_pg", &g_paint_custom_rgb[1], 0.0f, 1.0f, 0.0f);
            g_ui.slider_float("B###r10_pb", &g_paint_custom_rgb[2], 0.0f, 1.0f, 0.0f);
            draw_paint_swatch_box(g_paint_custom_rgb[0], g_paint_custom_rgb[1], g_paint_custom_rgb[2], unit * 1.10f);
            g_ui.same_line(0.0f, unit * 0.30f);
            if (g_ui.paper_button("Apply RGB###r10_prgb", 0u, 0u, 0.82f, nullptr)) {
                if (g_paint.set_zone_rgb(g_paint_zone_ui, g_paint_custom_rgb[0], g_paint_custom_rgb[1], g_paint_custom_rgb[2])) {
                    dirty = true;
                }
            }
            g_ui.same_line(0.0f, unit * 0.35f);
        }
        if (g_ui.paper_button("Reset Zone###r10_prst", 0u, 0u, 0.82f, nullptr)) {
            if (g_paint.reset_zone(g_paint_zone_ui)) {
                dirty = true;
            }
        }
        g_ui.same_line(0.0f, unit * 0.30f);
        if (g_ui.paper_button("Reset All Stock###r10_prsa", 0u, 0u, 0.82f, nullptr)) {
            g_paint.reset_all();
            dirty = true;
        }
        if (g_ui.dummy) g_ui.dummy({1.0f, unit * 0.25f});
    }

    if (dirty) {
        g_config_file.changed();
        service_config();
    }
}

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u) {
        g_hmodule = mod;
        DisableThreadLibraryCalls(mod);
    } else if (reason == 0u) {
        if (!g_asset_thread) {
            g_cpu_mesh.release_cpu_buffers(&vm_free);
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
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, find_rdata_string_xref)) {
        return DT_MOD_ERR_INVALID_ARG;
    }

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
        api->log(DT_LOG_WARN, kLogTag, "Unsupported Dirt Town build (requires Steam build 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping RIDGE 10");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_host_api = *api;
    g_glider.reset_stowed();
    g_mp.reset_session();
    g_mp.send_fn = &send_r10_net_packet;
    g_mp.send_user = nullptr;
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

    g_query_terrain       = {api->resolve_rva(g_build->query_terrain), g_build->terrain_writes_normal};
    g_query_water         = reinterpret_cast<DtSurfaceHeightFn>(api->resolve_rva(g_build->query_water));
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
    g_ui.same_line         = reinterpret_cast<decltype(g_ui.same_line)>(api->resolve_rva(0x176E9C0u + id));
    g_ui.font_size         = reinterpret_cast<decltype(g_ui.font_size)>(api->resolve_rva(0x17696B0u + id));
    g_ui.paper_button = DtPaperButton::resolve(api->resolve_rva(g_build->ui_paper_button),
        g_build == &kBuild27700264 || g_build == &kBuild27634278 || g_build == &kBuild27601761 || g_build == &kBuild27535554 || g_build == &kBuild27489676 || g_build == &kBuild27427751 || g_build == &kBuild27397682 || g_build == &kBuild27366926 ||
        g_build == &kBuild27314317 || g_build == &kBuild27290801 || g_build == &kBuild27267753);
    g_ui.calc_text_size    = reinterpret_cast<decltype(g_ui.calc_text_size)>(api->resolve_rva(0x1765F80u + id));
    g_ui.get_win_drawlist  = reinterpret_cast<decltype(g_ui.get_win_drawlist)>(api->resolve_rva(0x1769650u + id));
    g_ui.dummy             = reinterpret_cast<decltype(g_ui.dummy)>(api->resolve_rva(0x17FED90u + id));
    g_ui.slider_float      = g_build->ui_slider_float
        ? reinterpret_cast<decltype(g_ui.slider_float)>(api->resolve_rva(g_build->ui_slider_float)) : nullptr;

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, kLogTag, "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    // Before installing anything, cross-check the host's render roles against this build's table.
    if (DT_HOST_HAS_FIELD(api, translate_ui_render_call) && api->translate_ui_render_call) {
        for (size_t i = 0; i < 4; ++i) {
            uint32_t site = 0, target = 0;
            CHECK_OK(api->translate_ui_render_call(kBuild27184849Sha, kBuild27184849.imgui_render_sites[i],
                                                  kBuild27184849.imgui_render_target, &site, &target), "render role");
            if (site != g_build->imgui_render_sites[i] || target != g_build->imgui_render_target) {
                api->log(DT_LOG_ERROR, kLogTag, "Host and glider disagree on the UI render site");
                return DT_MOD_ERR_BYTES_MISMATCH;
            }
        }
    }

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

    constexpr NetRecvDispatchFn kNetRecvHooks[3] = {
        &hook_net_recv_dispatch_call<0>,
        &hook_net_recv_dispatch_call<1>,
        &hook_net_recv_dispatch_call<2>,
    };
    for (size_t i = 0u; i < 3u; ++i) {
        if (g_build->net_recv_sites[i] != 0u) {
            CHECK_OK(api->hook_call(g_build->net_recv_sites[i], g_build->net_recv_target,
                                    reinterpret_cast<void*>(kNetRecvHooks[i]), &g_orig_net_recv[i]), "net_recv");
        }
    }
    constexpr ClearHoldFn kClearHoldHooks[4] = {
        &hook_clear_hold_pairs<0>,
        &hook_clear_hold_pairs<1>,
        &hook_clear_hold_pairs<2>,
        &hook_clear_hold_pairs<3>,
    };
    for (size_t i = 0u; i < 4u; ++i) {
        if (g_build->clear_hold_sites[i] != 0u) {
            CHECK_OK(api->hook_call(g_build->clear_hold_sites[i], g_build->clear_hold_target,
                                    reinterpret_cast<void*>(kClearHoldHooks[i]), &g_orig_clear_hold[i]), "clear_hold");
        }
    }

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
                host->log(DT_LOG_INFO, kLogTag, "Bound dt.temporal_mv v1 for per-slot RIDGE 10 rigid motion vectors");
            }
        }
        if (!g_renderer.vehicle_opt_svc) {
            uint32_t ver = 0u;
            const auto* vopt = static_cast<const DtVehicleOptService*>(
                host->query_service(DT_VEHICLE_OPT_SERVICE_NAME, DT_VEHICLE_OPT_ABI_VERSION, &ver));
            if (vopt && DT_VOPT_SVC_HAS_FIELD(vopt, get_lod_distances) && vopt->get_lod_distances) {
                g_renderer.vehicle_opt_svc = vopt;
                host->log(DT_LOG_INFO, kLogTag, "Bound dt.vehicle_opt v2 for 16-player adaptive RIDGE 10 LOD distances");
            }
        }
    };
    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(bind_services, &g_host_api);
    } else {
        bind_services(&g_host_api);
    }

    api->log(DT_LOG_INFO, kLogTag, "RIDGE 10 Hang Glider initialized (16-player co-op synced, multi-LOD, press Jump mid-air)");
    return DT_MOD_OK;
}

} // extern "C"
