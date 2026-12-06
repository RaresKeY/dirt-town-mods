/* Dirt Town DLSS & DLAA — Standalone Runtime Plugin Entry Point (dlss.dll)
 *
 * Loaded dynamically by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Installs all DLSS/DLAA, motion-vector, jitter, swapchain, and Graphics UI hooks
 * in memory at startup using ASLR-safe RVAs (never modifies dirttown.exe on disk).
 */

#include "dt_mod_api.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i)
        d[i] = static_cast<uint8_t>(ch);
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s) {
        for (size_t i = 0; i < n; ++i)
            d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; --i)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

/* Direct Win32 kernel32.dll imports (no hardcoded game IAT offsets needed). */
__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) void* __stdcall LoadLibraryExW(const char16_t*, void*, uint32_t);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
__declspec(dllimport) int32_t __stdcall FreeLibrary(void*);
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameW(void*, char16_t*, uint32_t);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char*);
__declspec(dllimport) int32_t __stdcall QueryPerformanceCounter(int64_t*);
__declspec(dllimport) int32_t __stdcall QueryPerformanceFrequency(int64_t*);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);

void* dt_load_library(const char16_t* name, void* file, uint32_t flags) {
    return LoadLibraryExW(name, file, flags);
}
void* dt_get_proc(void* mod, const char* name) {
    return GetProcAddress(mod, name);
}
int32_t dt_free_library(void* mod) {
    return FreeLibrary(mod);
}
uint32_t dt_module_filename(void* mod, char16_t* buf, uint32_t cap) {
    return GetModuleFileNameW(mod, buf, cap);
}
void dt_debug_string(const char* text) {
    OutputDebugStringA(text);
}
int32_t dt_performance_counter(int64_t* out) {
    return QueryPerformanceCounter(out);
}
int32_t dt_performance_frequency(int64_t* out) {
    return QueryPerformanceFrequency(out);
}
uint32_t dt_get_env(const char* name, char* buf, uint32_t cap) {
    return GetEnvironmentVariableA(name, buf, cap);
}

/* Zero-initialized .bss state blocks owned directly by dlss.dll (zero disk footprint). */
alignas(64) uint8_t dt_view_history[384];
alignas(64) uint8_t dt_motion_state[96];
alignas(64) uint8_t dt_ngx_status[64];
alignas(64) uint8_t dt_temporal_present[256];
alignas(64) uint8_t dt_temporal_meta[64];
alignas(64) uint8_t dt_ngx_session[128];
alignas(64) uint8_t dt_temporal_runtime[32];
alignas(64) uint8_t dt_temporal_controls[32];
alignas(64) uint8_t dt_rigid_history[2 * 1024 * 1024];
alignas(64) uint8_t dt_tow_ranges[2048];
alignas(64) uint8_t dt_skin_history[704 * 1024];
alignas(64) uint8_t dt_skin_stats[256];

/* Indirect jump target pointers consumed by game_thunks.S and rigid-hooks.S. */
void* dt_ptr_dt_stock_post = nullptr;
void* dt_ptr_dt_jitter_continue = nullptr;
void* dt_ptr_dt_tow_begin_continue = nullptr;
void* dt_ptr_dt_tow_end_continue = nullptr;
void* dt_ptr_dt_temporal_graphics_continue = nullptr;
void* dt_ptr_dt_temporal_read_continue = nullptr;

void* dt_ptr_dt_stock_blit = nullptr;
void* dt_ptr_dt_stock_destroy_device = nullptr;
void* dt_ptr_dt_stock_swapchain_params = nullptr;
void* dt_ptr_dt_stock_submit = nullptr;
void* dt_ptr_dt_stock_wait_acquire = nullptr;
void* dt_ptr_dt_stock_wait_swapchain = nullptr;
void* dt_ptr_sdl_allowed_frames_slot = nullptr;

void* dt_ptr_stock_begin_render = nullptr;
void* dt_ptr_stock_bind_graphics = nullptr;
void* dt_ptr_stock_bind_vertex = nullptr;
void* dt_ptr_stock_bind_index = nullptr;
void* dt_ptr_stock_draw_indexed = nullptr;
void* dt_ptr_stock_draw_primitives = nullptr;

void* dt_ptr_dt_create_compute_pipeline = nullptr;
void* dt_ptr_dt_create_texture = nullptr;
void* dt_ptr_dt_release_texture = nullptr;
void* dt_ptr_dt_begin_compute = nullptr;
void* dt_ptr_dt_bind_compute = nullptr;
void* dt_ptr_dt_bind_compute_samplers = nullptr;
void* dt_ptr_dt_push_compute_constants = nullptr;
void* dt_ptr_dt_dispatch_compute = nullptr;
void* dt_ptr_dt_end_compute = nullptr;
void* dt_ptr_dt_wait_gpu = nullptr;
void* dt_ptr_dt_create_gpu_shader = nullptr;
void* dt_ptr_dt_create_graphics_pipeline = nullptr;
void* dt_ptr_dt_release_gpu_shader = nullptr;
void* dt_ptr_dt_end_render = nullptr;

void* dt_ptr_dt_stock_mesh_draw = nullptr;
void* dt_ptr_dt_stock_vertex_uniform = nullptr;
void* dt_ptr_dt_stock_toml_find = nullptr;
void* dt_ptr_dt_stock_toml_bool = nullptr;
void* dt_ptr_dt_stock_toml_integer = nullptr;
void* dt_ptr_dt_stock_settings_equal = nullptr;
void* dt_ptr_dt_stock_stream_init = nullptr;
void* dt_ptr_dt_stock_fprintf = nullptr;
void* dt_ptr_dt_stock_render_size = nullptr;
void* dt_ptr_dt_translate = nullptr;
void* dt_ptr_dt_ui_cursor = nullptr;
void* dt_ptr_dt_ui_set_cursor = nullptr;
void* dt_ptr_dt_ui_available = nullptr;
void* dt_ptr_dt_ui_draw_label = nullptr;
void* dt_ptr_dt_ui_set_item_width = nullptr;
void* dt_ptr_dt_ui_begin_combo = nullptr;
void* dt_ptr_dt_ui_end_combo = nullptr;
void* dt_ptr_dt_ui_selectable = nullptr;
void* dt_ptr_dt_ui_default_focus = nullptr;

/* Hook entry points implemented in our other translation units (.S / .cpp). */
void dt_capture_view();
void dt_jitter_view();
void dt_present_blit();
void dt_present_destroy_device();
void dt_present_swapchain_params();
void dt_present_submit();
void dt_present_wait_acquire();
void dt_present_wait_swapchain();
void dt_temporal_graphics_hook();
void dt_temporal_read_settings_hook();
void dt_temporal_settings_equal();
void dt_temporal_write_settings_hook();
void dt_temporal_render_size();
void dt_track_mesh();
void dt_track_render();
void dt_track_pipeline();
void dt_track_indices();
void dt_track_vertices();
void dt_track_indexed();
void dt_track_primitives();
void dt_upload_rigid();
void dt_upload_skin();
void dt_begin_tow_range();
void dt_end_tow_range();

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

} // extern "C"

namespace {

constexpr char kTargetExeSha256[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;

    if (!api->exe_sha256 || !str_eq(api->exe_sha256, kTargetExeSha256)) {
        api->log(DT_LOG_WARN, "dlss", "Unsupported Dirt Town build (requires Steam build 27140130); skipping DLSS");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    // 1. Resolve all read-only game/SDL/UI RVAs relative to live ASLR exe_base.
    dt_ptr_sdl_allowed_frames_slot = api->resolve_rva(0x1AE74E8u);
    dt_ptr_dt_create_compute_pipeline = api->resolve_rva(0x135C180u);
    dt_ptr_dt_create_texture = api->resolve_rva(0x135C1E0u);
    dt_ptr_dt_release_texture = api->resolve_rva(0x135E940u);
    dt_ptr_dt_begin_compute = api->resolve_rva(0x135BD60u);
    dt_ptr_dt_bind_compute = api->resolve_rva(0x135BDB0u);
    dt_ptr_dt_bind_compute_samplers = api->resolve_rva(0x135BDC0u);
    dt_ptr_dt_push_compute_constants = api->resolve_rva(0x135E6F0u);
    dt_ptr_dt_dispatch_compute = api->resolve_rva(0x135C510u);
    dt_ptr_dt_end_compute = api->resolve_rva(0x135C600u);
    dt_ptr_dt_wait_gpu = api->resolve_rva(0x135F9A0u);
    dt_ptr_dt_create_gpu_shader = api->resolve_rva(0x135C1D0u);
    dt_ptr_dt_create_graphics_pipeline = api->resolve_rva(0x135C1B0u);
    dt_ptr_dt_release_gpu_shader = api->resolve_rva(0x135E930u);
    dt_ptr_dt_end_render = api->resolve_rva(0x135C620u);

    dt_ptr_dt_stock_mesh_draw = api->resolve_rva(0xBBD230u);
    dt_ptr_dt_stock_vertex_uniform = api->resolve_rva(0x135E720u);
    dt_ptr_dt_stock_toml_find = api->resolve_rva(0x19DD8B0u);
    dt_ptr_dt_stock_toml_bool = api->resolve_rva(0x1986FC0u);
    dt_ptr_dt_stock_toml_integer = api->resolve_rva(0x1986A50u);
    dt_ptr_dt_stock_settings_equal = api->resolve_rva(0x9E0290u);
    dt_ptr_dt_stock_stream_init = api->resolve_rva(0x1AA6E00u);
    dt_ptr_dt_stock_fprintf = api->resolve_rva(0x18508A0u);
    dt_ptr_dt_stock_render_size = api->resolve_rva(0xBA57E0u);
    dt_ptr_dt_translate = api->resolve_rva(0x12DA670u);
    dt_ptr_dt_ui_cursor = api->resolve_rva(0x176EA90u);
    dt_ptr_dt_ui_set_cursor = api->resolve_rva(0x176EAB0u);
    dt_ptr_dt_ui_available = api->resolve_rva(0x176F5F0u);
    dt_ptr_dt_ui_draw_label = api->resolve_rva(0x126B6E0u);
    dt_ptr_dt_ui_set_item_width = api->resolve_rva(0x176ED30u);
    dt_ptr_dt_ui_begin_combo = api->resolve_rva(0x1800620u);
    dt_ptr_dt_ui_end_combo = api->resolve_rva(0x1800C80u);
    dt_ptr_dt_ui_selectable = api->resolve_rva(0x180FB10u);
    dt_ptr_dt_ui_default_focus = api->resolve_rva(0x176FF60u);

    dt_ptr_dt_temporal_graphics_continue = api->resolve_rva(0x12675AEu);
    dt_ptr_dt_temporal_read_continue = api->resolve_rva(0x9E5929u);

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, "dlss", "Hook failed: " label); \
        return _rc; \
    } \
} while (0)

    // 2. Depth attachment preservation & rigid-mesh Halton jitter view fix.
    {
        const uint8_t d0_exp = 4u, d0_new = 5u;
        const uint8_t d1_exp = 1u, d1_new = 0u;
        const uint8_t rv_exp[8] = {0x48, 0x8d, 0x84, 0x24, 0x00, 0x04, 0x00, 0x00};
        const uint8_t rv_new[8] = {0x4c, 0x89, 0xf8, 0x0f, 0x1f, 0x44, 0x00, 0x00};
        CHECK_OK(api->patch_bytes(0xBA5771u, &d0_exp, &d0_new, 1), "depth usage");
        CHECK_OK(api->patch_bytes(0xBC57C4u, &d1_exp, &d1_new, 1), "depth store");
        CHECK_OK(api->patch_bytes(0xBE3EA4u, rv_exp, rv_new, 8), "rigid jitter view");
    }

    // 3. Camera capture + Halton jitter entry.
    CHECK_OK(api->hook_call(0xBE46F7u, 0xBCBC90u, reinterpret_cast<void*>(&dt_capture_view), &dt_ptr_dt_stock_post), "capture_view");
    {
        const uint8_t jit_exp[7] = {0x4c, 0x8b, 0xa3, 0x20, 0x8f, 0x00, 0x00};
        CHECK_OK(api->hook_jump(0xBE1B6Eu, jit_exp, 7, reinterpret_cast<void*>(&dt_jitter_view), &dt_ptr_dt_jitter_continue), "jitter_view");
    }

    // 4. Chainable SDL present / swapchain hooks.
    CHECK_OK(api->hook_sdl_thunk(0x135BE80u, 0x1AE50E0u, reinterpret_cast<void*>(&dt_present_blit), &dt_ptr_dt_stock_blit), "present_blit");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u, 0x1AE53A8u, reinterpret_cast<void*>(&dt_present_destroy_device), &dt_ptr_dt_stock_destroy_device), "present_destroy");
    CHECK_OK(api->hook_sdl_thunk(0x135EEE0u, 0x1AE68A8u, reinterpret_cast<void*>(&dt_present_swapchain_params), &dt_ptr_dt_stock_swapchain_params), "swapchain_params");
    CHECK_OK(api->hook_sdl_thunk(0x135F640u, 0x1AE6C28u, reinterpret_cast<void*>(&dt_present_submit), &dt_ptr_dt_stock_submit), "present_submit");
    CHECK_OK(api->hook_sdl_thunk(0x1360810u, 0x1AE7500u, reinterpret_cast<void*>(&dt_present_wait_acquire), &dt_ptr_dt_stock_wait_acquire), "wait_acquire");
    CHECK_OK(api->hook_call(0x8079B1u, 0x12E3490u, reinterpret_cast<void*>(&dt_present_wait_swapchain), &dt_ptr_dt_stock_wait_swapchain), "wait_swapchain_0");
    CHECK_OK(api->hook_call(0x797BF2u, 0x12E3490u, reinterpret_cast<void*>(&dt_present_wait_swapchain), nullptr), "wait_swapchain_1");

    // 5. Settings -> Graphics Upscaler/Preset UI & TOML persistence hooks.
    {
        const uint8_t gfx_exp[6] = {0x8b, 0x46, 0x24, 0x83, 0xf8, 0x4b};
        const uint8_t rd_exp[5] = {0xe8, 0xd9, 0x7f, 0xff, 0x00};
        CHECK_OK(api->hook_jump(0x12673B0u, gfx_exp, 6, reinterpret_cast<void*>(&dt_temporal_graphics_hook), nullptr), "graphics_ui");
        CHECK_OK(api->hook_jump(0x9E58D2u, rd_exp, 5, reinterpret_cast<void*>(&dt_temporal_read_settings_hook), nullptr), "read_settings");
    }
    CHECK_OK(api->hook_call(0x9E8045u, 0x9E0290u, reinterpret_cast<void*>(&dt_temporal_settings_equal), &dt_ptr_dt_stock_settings_equal), "settings_equal");
    CHECK_OK(api->hook_call(0x9E17F3u, 0x1AA6E00u, reinterpret_cast<void*>(&dt_temporal_write_settings_hook), &dt_ptr_dt_stock_stream_init), "write_settings");
    CHECK_OK(api->hook_call(0x7630CDu, 0xBA57E0u, reinterpret_cast<void*>(&dt_temporal_render_size), &dt_ptr_dt_stock_render_size), "render_size_0");
    CHECK_OK(api->hook_call(0x76599Du, 0xBA57E0u, reinterpret_cast<void*>(&dt_temporal_render_size), nullptr), "render_size_1");
    CHECK_OK(api->hook_call(0x765A8Du, 0xBA57E0u, reinterpret_cast<void*>(&dt_temporal_render_size), nullptr), "render_size_2");
    CHECK_OK(api->hook_call(0x7B9CEDu, 0xBA57E0u, reinterpret_cast<void*>(&dt_temporal_render_size), nullptr), "render_size_3");

    // 6. Rigid & skinned mesh draw capture for motion replay.
    CHECK_OK(api->hook_call(0xBE376Au, 0xBBD230u, reinterpret_cast<void*>(&dt_track_mesh), &dt_ptr_dt_stock_mesh_draw), "draw_site_0");
    CHECK_OK(api->hook_call(0xBE3ED5u, 0xBBD230u, reinterpret_cast<void*>(&dt_track_mesh), nullptr), "draw_site_1");
    CHECK_OK(api->hook_sdl_thunk(0x135BD80u, 0x1AE5060u, reinterpret_cast<void*>(&dt_track_render), &dt_ptr_stock_begin_render), "track_render");
    CHECK_OK(api->hook_sdl_thunk(0x135BE20u, 0x1AE50B0u, reinterpret_cast<void*>(&dt_track_pipeline), &dt_ptr_stock_bind_graphics), "track_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135BE30u, 0x1AE50B8u, reinterpret_cast<void*>(&dt_track_indices), &dt_ptr_stock_bind_index), "track_indices");
    CHECK_OK(api->hook_sdl_thunk(0x135BE40u, 0x1AE50C0u, reinterpret_cast<void*>(&dt_track_vertices), &dt_ptr_stock_bind_vertex), "track_vertices");
    CHECK_OK(api->hook_sdl_thunk(0x135C550u, 0x1AE5448u, reinterpret_cast<void*>(&dt_track_indexed), &dt_ptr_stock_draw_indexed), "track_indexed");
    CHECK_OK(api->hook_sdl_thunk(0x135C570u, 0x1AE5458u, reinterpret_cast<void*>(&dt_track_primitives), &dt_ptr_stock_draw_primitives), "track_primitives");

    CHECK_OK(api->hook_call(0xBBEB97u, 0x135E720u, reinterpret_cast<void*>(&dt_upload_rigid), &dt_ptr_dt_stock_vertex_uniform), "rigid_u_0");
    CHECK_OK(api->hook_call(0xBBFDD0u, 0x135E720u, reinterpret_cast<void*>(&dt_upload_rigid), nullptr), "rigid_u_1");
    CHECK_OK(api->hook_call(0xBBFFC3u, 0x135E720u, reinterpret_cast<void*>(&dt_upload_rigid), nullptr), "rigid_u_2");
    CHECK_OK(api->hook_call(0xBC208Cu, 0x135E720u, reinterpret_cast<void*>(&dt_upload_skin), nullptr), "skin_u_0");
    CHECK_OK(api->hook_call(0xBC20A9u, 0x135E720u, reinterpret_cast<void*>(&dt_upload_skin), nullptr), "skin_u_1");

    {
        const uint8_t tb_exp[15] = {0x48, 0x69, 0x84, 0x24, 0x88, 0x00, 0x00, 0x00, 0xa0, 0x03, 0x00, 0x00, 0x48, 0x01, 0xd0};
        const uint8_t te_exp[10] = {0x49, 0xb8, 0x35, 0xc2, 0x72, 0x4f, 0x23, 0x2c, 0xf7, 0x34};
        CHECK_OK(api->hook_jump(0xD66F80u, tb_exp, 15, reinterpret_cast<void*>(&dt_begin_tow_range), &dt_ptr_dt_tow_begin_continue), "tow_begin");
        CHECK_OK(api->hook_jump(0xD6775Eu, te_exp, 10, reinterpret_cast<void*>(&dt_end_tow_range), &dt_ptr_dt_tow_end_continue), "tow_end");
    }

#undef CHECK_OK

    api->log(DT_LOG_INFO, "dlss", "Dirt Town DLSS & DLAA plugin initialized (all runtime hooks active)");
    return DT_MOD_OK;
}
