/* Dirt Town DLSS & DLAA — Standalone Runtime Plugin Entry Point (dlss.dll)
 *
 * Loaded dynamically by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Installs all DLSS/DLAA, motion-vector, jitter, swapchain, and Graphics UI hooks
 * in memory at startup using ASLR-safe RVAs (never modifies dirttown.exe on disk).
 */

#include "dt_mod_api.h"
#include "dt_temporal_mv_api.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {

int _fltused = 0;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    while (i + 8 <= n) {
        uint64_t v;
        __builtin_memcpy_inline(&v, s + i, 8);
        __builtin_memcpy_inline(d + i, &v, 8);
        i += 8;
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
    while (i + 8 <= n) {
        __builtin_memcpy_inline(d + i, &w, 8);
        i += 8;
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
        for (size_t i = 0; i < n; ++i)
            d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; --i)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

/* Direct Win32 kernel32.dll imports (no hardcoded game IAT offsets needed). */
__declspec(dllimport) int32_t __stdcall CloseHandle(void*);
__declspec(dllimport) int32_t __stdcall CreateDirectoryW(const char16_t*, void*);
__declspec(dllimport) void* __stdcall CreateEventW(void*, int32_t, int32_t, const char16_t*);
__declspec(dllimport) void* __stdcall CreateFileW(const char16_t*, uint32_t, uint32_t, void*, uint32_t, uint32_t, void*);
__declspec(dllimport) void* __stdcall CreateThread(void*, size_t, uint32_t(__stdcall*)(void*), void*, uint32_t, uint32_t*);
__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall ExpandEnvironmentStringsW(const char16_t*, char16_t*, uint32_t);
__declspec(dllimport) void* __stdcall LoadLibraryExW(const char16_t*, void*, uint32_t);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
__declspec(dllimport) int32_t __stdcall FreeLibrary(void*);
__declspec(dllimport) int32_t __stdcall GetFileSizeEx(void*, int64_t*);
__declspec(dllimport) uint32_t __stdcall GetModuleFileNameW(void*, char16_t*, uint32_t);
__declspec(dllimport) int32_t __stdcall QueryPerformanceCounter(int64_t*);
__declspec(dllimport) int32_t __stdcall QueryPerformanceFrequency(int64_t*);
__declspec(dllimport) int32_t __stdcall ReadFile(void*, void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int32_t __stdcall SetEvent(void*);
__declspec(dllimport) uint32_t __stdcall WaitForSingleObject(void*, uint32_t);
__declspec(dllimport) void* __stdcall VirtualAlloc(void*, size_t, uint32_t, uint32_t);
__declspec(dllimport) int32_t __stdcall VirtualFree(void*, size_t, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableW(const char16_t*, char16_t*, uint32_t);

static void (*g_host_log)(uint32_t, const char*, const char*) = nullptr;
static char16_t g_dlss_mod_dir_w[1024]{};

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
    char env[8]{};
    if (g_host_log && text && GetEnvironmentVariableA("DT_DLSS_LOG", env, sizeof(env)) == 1u && env[0] == '1')
        g_host_log(DT_LOG_INFO, "dlss", text);
}
void dt_dlss_log(uint32_t level, const char* text) {
    if (g_host_log && text)
        g_host_log(level, "dlss", text);
}
const char16_t* dt_dlss_mod_dir_w() {
    return g_dlss_mod_dir_w;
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
uint32_t dt_get_env_w(const char16_t* name, char16_t* buf, uint32_t cap) {
    return GetEnvironmentVariableW(name, buf, cap);
}
uint32_t dt_expand_env_w(const char16_t* src, char16_t* dst, uint32_t cap) {
    return ExpandEnvironmentStringsW(src, dst, cap);
}
int32_t dt_create_dir_w(const char16_t* path) {
    return CreateDirectoryW(path, nullptr);
}
void* dt_create_file_read_w(const char16_t* path) {
    constexpr uint32_t kGenericRead = 0x80000000u;
    constexpr uint32_t kFileShareRead = 0x00000001u | 0x00000002u;
    constexpr uint32_t kOpenExisting = 3u;
    constexpr uint32_t kAttrNormal = 0x80u;
    return CreateFileW(path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kAttrNormal, nullptr);
}
int32_t dt_file_size(void* handle, int64_t* out_bytes) {
    return GetFileSizeEx(handle, out_bytes);
}
int32_t dt_read_file(void* handle, void* dst, uint32_t bytes, uint32_t* read_out) {
    return ReadFile(handle, dst, bytes, read_out, nullptr);
}
int32_t dt_close_handle(void* handle) {
    return CloseHandle(handle);
}
void* dt_create_event(int32_t manual_reset, int32_t initial_state) {
    return CreateEventW(nullptr, manual_reset, initial_state, nullptr);
}
int32_t dt_set_event(void* handle) {
    return SetEvent(handle);
}
void* dt_create_thread(uint32_t(__stdcall* entry)(void*), void* param) {
    return CreateThread(nullptr, 0, entry, param, 0u, nullptr);
}
uint32_t dt_wait_object(void* handle, uint32_t timeout_ms) {
    return WaitForSingleObject(handle, timeout_ms);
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
alignas(64) uint8_t dt_tow_ranges[2048];
alignas(64) uint8_t dt_skin_stats[256];

/* Large temporal motion-vector history blocks live on VirtualAlloc (zero PE .bss expansion). */
uintptr_t dt_rigid_render_thread = 0;
void* dt_rigid_history_ptr = nullptr;
void* dt_skin_history_ptr = nullptr;
void* dt_custom_rigid_ptr = nullptr;
extern size_t dt_rigid_history_bytes();
extern size_t dt_skin_history_bytes();
extern size_t dt_custom_rigid_bytes();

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
void* dt_ptr_dt_stock_create_sampler = nullptr;
void* dt_ptr_dt_stock_release_sampler = nullptr;
void* dt_ptr_dt_stock_bind_fragment_samplers = nullptr;
void* dt_ptr_dt_stock_fxaa_pass = nullptr;
void* dt_ptr_dt_stock_screenshot = nullptr;

void* dt_ptr_stock_begin_render = nullptr;
void* dt_ptr_stock_bind_graphics = nullptr;
void* dt_ptr_stock_bind_vertex = nullptr;
void* dt_ptr_stock_bind_index = nullptr;
void* dt_ptr_stock_draw_indexed = nullptr;
void* dt_ptr_stock_draw_primitives = nullptr;

void* dt_ptr_dt_create_compute_pipeline = nullptr;
void* dt_ptr_dt_release_compute_pipeline = nullptr;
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
void* dt_ptr_dt_release_graphics_pipeline = nullptr;
void* dt_ptr_dt_release_gpu_shader = nullptr;
void* dt_ptr_dt_end_render = nullptr;
void* dt_ptr_dt_acquire_cmdbuf = nullptr;
void* dt_ptr_dt_push_fragment_uniform = nullptr;
void* dt_ptr_dt_begin_copy_pass = nullptr;
void* dt_ptr_dt_copy_texture_to_texture = nullptr;
void* dt_ptr_dt_end_copy_pass = nullptr;
void* dt_ptr_dt_get_window_flags = nullptr;

void* dt_ptr_dt_stock_mesh_draw_site0 = nullptr;
void* dt_ptr_dt_stock_mesh_draw_site1 = nullptr;
void* dt_ptr_dt_stock_vertex_uniform = nullptr;
void* dt_ptr_dt_stock_toml_find = nullptr;
void* dt_ptr_dt_stock_toml_bool = nullptr;
void* dt_ptr_dt_stock_toml_integer = nullptr;
void* dt_ptr_dt_stock_settings_equal = nullptr;
void* dt_ptr_dt_stock_get_settings = nullptr;
void* dt_ptr_dt_stock_save_machine_settings = nullptr;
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

/* Build-selected Renderer/World offsets consumed by motion-pass/rigid-draws/skin-draws/temporal-present. */
uint32_t dt_off_renderer_tail = 0x48u;
uint32_t dt_off_world_draws = 0x16380u;
uint32_t dt_off_world_tow_straight = 0x166D8u;
uint32_t dt_off_world_tow_curved = 0x166F0u;
uint32_t dt_off_world_skin_draws = 0x16760u;
uint32_t dt_off_world_sim_tick = 0x16A58u;
uint32_t dt_off_settings_render_scale = 0x2Cu;
uint32_t dt_world_vec_size_abi = 0u;

/* Hook entry points implemented in our other translation units (.S / .cpp). */
void dt_capture_view();
void dt_capture_view_27184849();
void dt_capture_view_27267753();
void dt_capture_view_27601761();
void dt_jitter_view();
void dt_jitter_view_27184849();
void dt_jitter_view_27397682();
void dt_jitter_view_27535554();
void dt_jitter_view_27267753();
void dt_jitter_view_27601761();
void dt_jitter_view_27634278();
void dt_jitter_view_27700264();
void dt_present_blit();
void dt_present_destroy_device();
void dt_present_swapchain_params();
void dt_present_submit();
void dt_present_wait_acquire();
void dt_present_wait_swapchain();
void dt_temporal_graphics_hook();
void dt_temporal_graphics_hook_27184849();
void dt_temporal_graphics_hook_27267753();
void dt_temporal_graphics_hook_27601761();
void dt_temporal_graphics_hook_27700264();
void dt_temporal_read_settings_hook();
void dt_temporal_read_settings_hook_27184849();
void dt_temporal_read_settings_hook_27601761();
void dt_temporal_settings_equal();
void dt_temporal_write_settings_hook();
void dt_temporal_write_settings_hook_27184849();
void dt_temporal_write_settings_hook_27601761();
void dt_temporal_write_settings_hook_27700264();
void dt_temporal_render_size();
void dt_temporal_mod_settings_section(float row_height, void* user_data);
void dt_track_mesh_site0();
void dt_track_mesh_site1();
void dt_track_render();
void dt_track_pipeline();
void dt_track_indices();
void dt_track_vertices();
void dt_track_indexed();
void dt_track_primitives();
void dt_upload_rigid();
void dt_upload_rigid_27184849();
void dt_upload_rigid_27267753();
void dt_upload_rigid_27601761();
void dt_upload_rigid_27535554();
void dt_upload_skin();
void dt_upload_skin_27184849();
void dt_upload_skin_27267753();
void dt_upload_skin_27601761();
void dt_upload_skin_27535554();
void dt_begin_tow_range();
void dt_begin_tow_range_27184849();
void dt_begin_tow_range_27267753();
void dt_begin_tow_range_27601761();
void dt_begin_tow_range_27535554();
void dt_begin_tow_range_27634278();
void dt_begin_tow_range_27700264();
void dt_begin_tow_range_27489676();
void dt_begin_tow_range_27427751();
void dt_begin_tow_range_27397682();
void dt_begin_tow_range_27366926();
void dt_begin_tow_range_27314317();
void dt_begin_tow_range_27290801();
void dt_end_tow_range();
void dt_end_tow_range_27184849();
void dt_end_tow_range_27267753();
void dt_end_tow_range_27601761();
void dt_end_tow_range_27535554();
void dt_end_tow_range_27634278();
void dt_end_tow_range_27700264();
void dt_end_tow_range_27489676();
void dt_end_tow_range_27427751();
void dt_end_tow_range_27397682();
void dt_end_tow_range_27366926();
void dt_end_tow_range_27314317();
void dt_end_tow_range_27290801();
void dt_create_sampler_hook();
void dt_release_sampler_hook();
void dt_bind_fragment_samplers_hook();
void dt_fxaa_pass_hook();
void dt_screenshot_hook();
const void* dt_temporal_mv_service_ptr();
void dt_dlss_on_post_init(void* user_data);

static void free_temporal_history_buffers() {
    constexpr uint32_t kMemRelease = 0x8000u;
    if (dt_custom_rigid_ptr) {
        VirtualFree(dt_custom_rigid_ptr, 0, kMemRelease);
        dt_custom_rigid_ptr = nullptr;
    }
    if (dt_skin_history_ptr) {
        VirtualFree(dt_skin_history_ptr, 0, kMemRelease);
        dt_skin_history_ptr = nullptr;
    }
    if (dt_rigid_history_ptr) {
        VirtualFree(dt_rigid_history_ptr, 0, kMemRelease);
        dt_rigid_history_ptr = nullptr;
    }
}

static bool alloc_temporal_history_buffers() {
    constexpr uint32_t kMemCommitReserve = 0x3000u;
    constexpr uint32_t kPageReadWrite = 0x04u;
    if (!dt_rigid_history_ptr)
        dt_rigid_history_ptr = VirtualAlloc(nullptr, dt_rigid_history_bytes(), kMemCommitReserve, kPageReadWrite);
    if (!dt_skin_history_ptr)
        dt_skin_history_ptr = VirtualAlloc(nullptr, dt_skin_history_bytes(), kMemCommitReserve, kPageReadWrite);
    if (!dt_custom_rigid_ptr)
        dt_custom_rigid_ptr = VirtualAlloc(nullptr, dt_custom_rigid_bytes(), kMemCommitReserve, kPageReadWrite);
    if (!dt_rigid_history_ptr || !dt_skin_history_ptr || !dt_custom_rigid_ptr) {
        free_temporal_history_buffers();
        return false;
    }
    return true;
}

int32_t __stdcall DllMain(void* mod, uint32_t reason, void* reserved) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    else if (reason == 0u && !reserved)
        free_temporal_history_buffers();
    return 1;
}

} // extern "C"

namespace {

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

struct TemporalBuildTable {
    uint32_t build_id;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    int32_t imgui_delta;
    uint32_t mesh_draw;
    uint32_t toml_find;
    uint32_t toml_bool;
    uint32_t toml_integer;
    uint32_t settings_equal;
    uint32_t get_settings;
    uint32_t save_machine_settings;
    uint32_t off_settings_render_scale;
    uint32_t stream_init;
    uint32_t fprintf_fn;
    uint32_t render_size;
    uint32_t translate;
    uint32_t ui_draw_label;
    uint32_t graphics_continue;
    uint32_t read_continue;
    uint32_t depth_usage_rva;
    uint32_t depth_store_rva;
    uint32_t rigid_jitter_rva;
    uint8_t rigid_jitter_exp[8];
    uint8_t rigid_jitter_new[8];
    uint32_t scene_post_site;
    uint32_t scene_post_target;
    uint32_t jitter_site;
    uint8_t jitter_exp[7];
    uint32_t wait_swapchain_0;
    uint32_t wait_swapchain_1;
    uint32_t wait_swapchain_target;
    uint32_t graphics_ui_site;
    uint8_t graphics_ui_exp[6];
    uint32_t read_settings_site;
    uint8_t read_settings_exp[5];
    uint32_t settings_equal_site;
    uint32_t write_settings_site;
    // Include every settings-driven render path. Fixed-size previews keep the stock scale.
    uint32_t render_size_sites[6];
    uint32_t draw_site_0;
    uint32_t draw_site_1;
    uint32_t rigid_u_sites[3];
    uint32_t skin_u_sites[2];
    uint32_t tow_begin_site;
    uint32_t tow_begin_len;
    uint8_t tow_begin_exp[15];
    uint32_t tow_end_site;
    uint32_t tow_end_len;
    uint8_t tow_end_exp[10];
    uint32_t off_renderer_tail;
    uint32_t off_world_draws;
    uint32_t off_world_tow_straight;
    uint32_t off_world_tow_curved;
    uint32_t off_world_skin_draws;
    uint32_t off_world_sim_tick;
    uint32_t fxaa_pass_site;
    uint32_t fxaa_pass_target;
    uint32_t screenshot_target;
    // Staging 3 includes a tail call. The host preserves the original branch opcode.
    uint32_t screenshot_sites[6];
};

constexpr TemporalBuildTable kBuild27700264 = {
    27700264u, -0x51440, 0x665C0u, -0x50A00,
    0xBE26F0u, 0x127A3A0u, 0x127B2E0u, 0x127B0C0u,
    0xAB9CE0u, 0xABDBB0u, 0u, 0x2Cu, 0x12947B0u, 0x1896060u, 0xBC9310u,
    0x12885E0u, 0x120DEA0u, 0x120A8E4u, 0xABC1BBu,
    0xBC92A1u, 0xBEA9B4u, 0xBFFF98u,
    {0x48, 0x8d, 0x84, 0x24, 0x80, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xBFEAC1u, 0xBF69D0u,
    0xBFAE77u, {0x48, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0x984A10u, 0x922DB7u, 0x129ED50u,
    0x120A654u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xABC1B6u, {0xe8, 0xe5, 0xe1, 0x7b, 0x00},
    0xAC2A21u, 0xAC1D56u,
    {0x8F6706u, 0x8F7BC6u, 0x8F7C96u, 0x8F7D66u, 0x8F7E36u, 0x94BFB3u},
    0xC00BD7u, 0xBFFFCAu,
    {0xBE426Eu, 0u, 0u},
    {0xBE4F8Cu, 0xBE4FA7u},
    0xD18A08u, 7u, {0x49, 0x69, 0xd5, 0x20, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    0xD190D9u, 7u, {0x49, 0x83, 0xc5, 0x01, 0x49, 0x39, 0xc5, 0x00, 0x00, 0x00},
    0x68u, 0x124A0u, 0x125F0u, 0x12608u, 0x12678u, 0x129E4u,
    0xBF6BEAu, 0xBF66A0u,
    0xC04F70u, {0x90289Cu, 0x94BD17u, 0x94BE96u, 0x968388u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27634278 = {
    27634278u, 0x893A0, 0x1D2B80u, 0x89DC0,
    0xC40790u, 0x135A6E0u, 0x135B620u, 0x135B400u,
    0xB2A0E0u, 0xB2E100u, 0xB2FD90u, 0x2Cu, 0x1C72C40u, 0x1970820u, 0xC24590u,
    0x1369100u, 0x12E5540u, 0x12E2287u, 0xB2D599u,
    0xC24521u, 0xC473F4u, 0xC6916Du,
    {0x48, 0x8d, 0x84, 0x24, 0x60, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x70, 0x00, 0x00, 0x00},
    0xC676B8u, 0xC4FCB0u,
    0xC639D5u, {0x48, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0x9BF914u, 0x95A455u, 0x1376130u,
    0x12E1FEEu, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB2D594u, {0xe8, 0x47, 0xd1, 0x82, 0x00},
    0xB33771u, 0xB3021Eu,
    {0x91B50Du, 0x91E6BDu, 0x91E7ADu, 0x91E89Du, 0x91E98Du, 0x98A165u},
    0xC6959Cu, 0xC6919Fu,
    {0xC4256Eu, 0u, 0u},
    {0xC43EC7u, 0xC43EE2u},
    0xD86BE8u, 12u, {0x48, 0x69, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00, 0x20, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00},
    0xD87297u, 9u, {0x48, 0x83, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00, 0x01, 0x00},
    0x68u, 0x124D8u, 0x12750u, 0x12768u, 0x127D8u, 0x12C04u,
    0xC4FECAu, 0xC4F9E0u,
    0xC51D50u, {0x94865Eu, 0x989F11u, 0x98A07Du, 0x9A775Au, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27601761 = {
    27601761u, 0x67360, 0x1ADB60u, 0x67D80,
    0xC39810u, 0x13386A0u, 0x13395E0u, 0x13393C0u,
    0xB23660u, 0xB27680u, 0xB29310u, 0x2Cu, 0x1C4F2C0u, 0x194E7E0u, 0xC1D5D0u,
    0x13470C0u, 0x12C3500u, 0x12C0247u, 0xB26B19u,
    0xC1D561u, 0xC417B4u, 0xC63569u,
    {0x48, 0x8d, 0x84, 0x24, 0xb0, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xC61948u, 0xC4A070u,
    0xC5DD87u, {0x48, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0x9B7E64u, 0x952955u, 0x13540F0u,
    0x12BFFAEu, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB26B14u, {0xe8, 0x87, 0x1b, 0x81, 0x00},
    0xB2CCF1u, 0xB2979Eu,
    {0x9136CDu, 0x91687Du, 0x91696Du, 0x916A5Du, 0x916B4Du, 0x9828A5u},
    0xC6392Eu, 0xC6359Bu,
    {0xC3B69Bu, 0u, 0u},
    {0xC3DFCFu, 0xC3DFEFu},
    0xDBEAE4u, 12u, {0x48, 0x69, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, 0x20, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00},
    0xDBEACDu, 9u, {0x48, 0x83, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, 0x01, 0x00},
    0x68u, 0x14600u, 0x14948u, 0x14960u, 0x149D0u, 0x14E44u,
    0xC4A28Au, 0xC49DA0u,
    0xC4C110u, {0x94085Eu, 0x982651u, 0x9827BDu, 0x99FEBAu, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27535554 = {
    27535554u, 0xD9FE0, 0x234FA0u, 0xDAA00,
    0xC950B0u, 0x1C343F0u, 0x1BDD960u, 0x1BDD5B0u,
    0xB7AA20u, 0xB83820u, 0xB7BBE0u, 0x2Cu, 0x1CD7B80u, 0x19C1460u, 0xC7B910u,
    0x13BE2D0u, 0x133C440u, 0x13391A7u, 0xB8207Fu,
    0xC7B8A1u, 0xC9D1F4u, 0xCBC5ADu,
    {0x48, 0x8d, 0x84, 0x24, 0xa0, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x70, 0x00, 0x00, 0x00},
    0xCBAA98u, 0xCA4230u,
    0xCB6F05u, {0x48, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0x9F3C2Au, 0x9739E9u, 0x13C72B0u,
    0x1338F0Eu, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB82028u, {0xe8, 0xc3, 0x23, 0x0b, 0x01},
    0xB84609u, 0xB7C03Du,
    {0x93794Du, 0x93A4DDu, 0x93A5CDu, 0x93A6BDu, 0x93A7ADu, 0x9A4215u},
    0xCBCC84u, 0xCBC5DFu,
    {0xC96CF5u, 0xC986B2u, 0xC98936u},
    {0xC99B07u, 0xC99B22u},
    0xE3AA6Eu, 12u, {0x48, 0x69, 0x84, 0x24, 0xb8, 0x00, 0x00, 0x00, 0x20, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00},
    0xE3AA57u, 9u, {0x48, 0x83, 0x84, 0x24, 0xb8, 0x00, 0x00, 0x00, 0x01, 0x00},
    0x68u, 0x16CB0u, 0x17008u, 0x17020u, 0x17090u, 0x174BCu,
    0xCA444Au, 0xCA3F60u,
    0xCA62D0u, {0x96248Eu, 0x9A3FC1u, 0x9A4129u, 0x9DCEF9u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27489676 = {
    27489676u, 0x139E60, 0x233F80u, 0x13A880,
    0xCB9810u, 0x1C034F0u, 0x1BAE260u, 0x1BADCA0u,
    0xB9A910u, 0xBA34C0u, 0xB9C090u, 0x2Cu, 0x1CD8B40u, 0x1A212E0u, 0xCA1090u,
    0x1419730u, 0x139AE40u, 0x1398007u, 0xBA1CE2u,
    0xCA1021u, 0xCC1FB4u, 0xCE5186u,
    {0x48, 0x8d, 0x84, 0x24, 0x70, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xCE3BC2u, 0xCC9530u,
    0xCE135Du, {0x4c, 0x8b, 0xa3, 0x50, 0x90, 0x00, 0x00},
    0xA0C20Fu, 0x98D959u, 0x14224D0u,
    0x1397D74u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xBA1C8Bu, {0xe8, 0x60, 0x18, 0x06, 0x01},
    0xBA4639u, 0xB9C4EDu,
    {0x94BFDDu, 0x94EA3Du, 0x94EB2Du, 0x94EC1Du, 0x94ED0Du, 0x9B9145u},
    0xCE5D97u, 0xCE51B8u,
    {0xCBB549u, 0xCBD0A8u, 0xCBD336u},
    {0xCBE54Fu, 0xCBE56Fu},
    0xE60C30u, 12u, {0x48, 0x69, 0x44, 0x24, 0x68, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xE618BDu, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x68u, 0x169F0u, 0x16D48u, 0x16D60u, 0x16DD0u, 0x171E4u,
    0xCC974Au, 0xCC9260u,
    0xCCB660u, {0x97CFEDu, 0x9B8EF1u, 0x9B9059u, 0x9F55BFu, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27427751 = {
    27427751u, 0x124220, 0x21CF80u, 0x1244C0,
    0xCAF150u, 0x1BEC8B0u, 0x1B97620u, 0x1B97060u,
    0xB90090u, 0xB98BA0u, 0xB91810u, 0x2Cu, 0x1CC1A40u, 0x1A0AF20u, 0xC969D0u,
    0x1403AF0u, 0x1385200u, 0x13823C7u, 0xB973F2u,
    0xC96961u, 0xCB78E4u, 0xCDAA85u,
    {0x48, 0x8d, 0x84, 0x24, 0x90, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xCD949Cu, 0xCBEE70u,
    0xCD6C9Eu, {0x4c, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0xA0198Fu, 0x9831F9u, 0x140C890u,
    0x1382134u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB9739Bu, {0xe8, 0x10, 0x55, 0x05, 0x01},
    0xB99D19u, 0xB91C6Du,
    {0x941DEDu, 0x94487Du, 0x94496Du, 0x944A5Du, 0x944B4Du, 0x9AE8E5u},
    0xCDBA23u, 0xCDAAB7u,
    {0xCB0E79u, 0xCB29D8u, 0xCB2C76u},
    {0xCB3E8Fu, 0xCB3EAFu},
    0xE50AB0u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xE51769u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x16950u, 0x16CA8u, 0x16CC0u, 0x16D30u, 0x17144u,
    0xCBF08Au, 0xCBEBA0u,
    0xCC0FA0u, {0x9725E6u, 0x9AE691u, 0x9AE7F9u, 0x9EAD3Fu, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27397682 = {
    27397682u, 0x102920, 0x1F9EC0u, 0x102BC0,
    0xC9F810u, 0x1BC97B0u, 0x1B745E0u, 0x1B74020u,
    0xB80AD0u, 0xB89460u, 0xB82200u, 0x2Cu, 0x1C9EB80u, 0x19E9620u, 0xC87090u,
    0x13E21F0u, 0x136B780u, 0x1368947u, 0xB87D82u,
    0xC87021u, 0xCA7FA4u, 0xCCB145u,
    {0x48, 0x8d, 0x84, 0x24, 0x90, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xCC9B5Cu, 0xCAF530u,
    0xCC735Eu, {0x4c, 0x8b, 0x83, 0x50, 0x90, 0x00, 0x00},
    0x9F2F4Fu, 0x974D59u, 0x13EAF90u,
    0x13686B4u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB87D2Bu, {0xe8, 0x80, 0x1a, 0x04, 0x01},
    0xB8A5D9u, 0xB82633u,
    {0x9345ADu, 0x93703Du, 0x93712Du, 0x93721Du, 0x93730Du, 0x9A02E5u},
    0xCCC0E3u, 0xCCB177u,
    {0xCA1539u, 0xCA3098u, 0xCA3336u},
    {0xCA454Fu, 0xCA456Fu},
    0xE3FBF0u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xE408A9u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x16790u, 0x16AE8u, 0x16B00u, 0x16B70u, 0x16F84u,
    0xCAF74Au, 0xCAF260u,
    0xCB1660u, {0x96454Du, 0x9A0091u, 0x9A01F9u, 0x9DC2FFu, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27366926 = {
    27366926u, 0x615E0, 0x144E80u, 0x61780,
    0xC373A0u, 0x1B1B2B0u, 0x1AC5AA0u, 0x1AC54E0u,
    0xB1AED0u, 0xB23860u, 0xB1C600u, 0x2Cu, 0x1BEBC80u, 0x19481E0u, 0xC1EDD0u,
    0x13418B0u, 0x12DE280u, 0x12DB447u, 0xB22182u,
    0xC1ED61u, 0xC3FB24u, 0xC62D86u,
    {0x48, 0x8d, 0x84, 0x24, 0x80, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xC61804u, 0xC470B0u,
    0xC5EFADu, {0x4c, 0x8b, 0xa3, 0x50, 0x90, 0x00, 0x00},
    0x98D0EFu, 0x91135Cu, 0x134A650u,
    0x12DB1B4u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xB2212Bu, {0xe8, 0x80, 0x91, 0xff, 0x00},
    0xB249D9u, 0xB1CA33u,
    {0x8E51EDu, 0x8E7C0Du, 0x8E7CFDu, 0x8E7DEDu, 0x8E7EDDu, 0x93A885u},
    0xC638ACu, 0xC62DB8u,
    {0xC390C9u, 0xC3AC28u, 0xC3AEB6u},
    {0xC3C0CFu, 0xC3C0EFu},
    0xDD03F0u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xDD10A9u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x165A0u, 0x168E0u, 0x168F8u, 0x16968u, 0x16D44u,
    0xC472CAu, 0xC46DE0u,
    0xC491E0u, {0x93A799u, 0x9765FFu, 0x98FB33u, 0u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27314317 = {
    27314317u, -0x5C60, 0xDADE0u, -0x5AC0,
    0xBDB860u, 0x1AB29F0u, 0x1A5C8E0u, 0x1A5C320u,
    0xAC8110u, 0xACF400u, 0xAC93A0u, 0x2Cu, 0x1B82340u, 0x18E0F20u, 0xBC3290u,
    0x12DA670u, 0x1276800u, 0x1273917u, 0xACD99Fu,
    0xBC3221u, 0xBE3FE4u, 0xC07246u,
    {0x48, 0x8d, 0x84, 0x24, 0x80, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xC05CC4u, 0xBEB570u,
    0xC0346Du, {0x4c, 0x8b, 0xa3, 0x50, 0x90, 0x00, 0x00},
    0x93A46Fu, 0x8B9D6Cu, 0x12E3410u,
    0x1273684u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xACD948u, {0xe8, 0xa3, 0x50, 0xfe, 0x00},
    0xAD07F1u, 0xAC97D3u,
    {0x89562Du, 0x897A2Du, 0x897B1Du, 0x8E6E05u},
    0xC07D6Cu, 0xC07278u,
    {0xBDD589u, 0xBDF0E8u, 0xBDF376u},
    {0xBE058Fu, 0xBE05AFu},
    0xD74130u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xD74DE9u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x16C20u, 0x16F60u, 0x16F78u, 0x16FE8u, 0x173C4u,
    0xBEB78Au, 0xBEB2A0u,
    0xBED6A0u, {0x8E6D19u, 0x9239FFu, 0x93CE93u, 0u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27290801 = {
    27290801u, -0x14560, 0xCAE20u, -0x143C0,
    0xBC3A20u, 0x1AA1E30u, 0x1A4BDA0u, 0x1A4B7E0u,
    0xAB02D0u, 0xAB75C0u, 0xAB1560u, 0x2Cu, 0x1B70980u, 0x18D2620u, 0xBAB450u,
    0x12CBD70u, 0x1267F00u, 0x1265017u, 0xAB5B5Fu,
    0xBAB3E1u, 0xBCC184u, 0xBEF406u,
    {0x48, 0x8d, 0x84, 0x24, 0x80, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xBEDE84u, 0xBD3730u,
    0xBEB62Du, {0x4c, 0x8b, 0xa3, 0x50, 0x90, 0x00, 0x00},
    0x92260Fu, 0x8A1F6Cu, 0x12D4B10u,
    0x1264D84u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xAB5B08u, {0xe8, 0x23, 0xc3, 0xfe, 0x00},
    0xAB89B1u, 0xAB1993u,
    {0x87D82Du, 0x87FC2Du, 0x87FD1Du, 0x8CEFC5u},
    0xBEFF2Cu, 0xBEF438u,
    {0xBC5749u, 0xBC72A8u, 0xBC7536u},
    {0xBC874Fu, 0xBC876Fu},
    0xD66F30u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xD67BE9u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x16C00u, 0x16F40u, 0x16F58u, 0x16FC8u, 0x173A4u,
    0xBD394Au, 0xBD3460u,
    0xBD5860u, {0x8CEED9u, 0x90BBBFu, 0x925033u, 0u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27267753 = {
    27267753u, -0x53AE0, 0x8AE20u, -0x53940,
    0xB89AA0u, 0x1A625F0u, 0x1A0C760u, 0x1A0C1A0u,
    0xA76C50u, 0xA7DF40u, 0xA77EE0u, 0x2Cu, 0x1B30B80u, 0x18930A0u, 0xB714D0u,
    0x128C830u, 0x1225B40u, 0x1222C57u, 0xA7C4DFu,
    0xB71461u, 0xB92204u, 0xBB5446u,
    {0x48, 0x8d, 0x84, 0x24, 0x80, 0x03, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x50, 0x00, 0x00, 0x00},
    0xBB3EC4u, 0xB997B0u,
    0xBB166Du, {0x4c, 0x8b, 0xa3, 0x50, 0x90, 0x00, 0x00},
    0x8E8F5Fu, 0x868FA8u, 0x1295590u,
    0x12229C4u, {0x8b, 0x43, 0x2c, 0x83, 0xf8, 0x4b},
    0xA7C488u, {0xe8, 0x63, 0x61, 0xfe, 0x00},
    0xA7F331u, 0xA78313u,
    {0x84472Du, 0x846C4Du, 0x846D3Du, 0x896F55u},
    0xBB5F6Cu, 0xBB5478u,
    {0xB8B7C9u, 0xB8D328u, 0xB8D5B6u},
    {0xB8E7CFu, 0xB8E7EFu},
    0xD2C230u, 12u, {0x48, 0x69, 0x44, 0x24, 0x48, 0x20, 0x04, 0x00, 0x00, 0x48, 0x01, 0xd0, 0x00, 0x00, 0x00},
    0xD2CEE9u, 10u, {0x49, 0xb8, 0xe1, 0x83, 0x0f, 0x3e, 0xf8, 0xe0, 0x83, 0x0f},
    0x60u, 0x16BE0u, 0x16F20u, 0x16F38u, 0x16FA8u, 0x17384u,
    0xB999CAu, 0xB994E0u,
    0xB9B8E0u, {0x896E69u, 0x8D243Fu, 0x8EB9A3u, 0u, 0u, 0u},
};

constexpr TemporalBuildTable kBuild27184849 = {
    27184849u, 0x73200, 0x780E0u, 0x73340,
    0xC02D70u, 0x1A52DF0u, 0x19FC560u, 0x19FBF50u,
    0xA1BDF0u, 0xA22CB0u, 0xA1D030u, 0x2Cu, 0x1B1E400u, 0x18C3C20u, 0xBEB370u,
    0x134D3B0u, 0x12DDBA0u, 0x12D99E7u, 0xA21597u,
    0xBEB301u, 0xC0B044u, 0xC2A7C4u,
    {0x48, 0x8d, 0x84, 0x24, 0x20, 0x04, 0x00, 0x00},
    {0x48, 0x8b, 0x84, 0x24, 0x90, 0x00, 0x00, 0x00},
    0xC2B051u, 0xC11570u,
    0xC283ECu, {0x4c, 0x8b, 0x83, 0x80, 0x8f, 0x00, 0x00},
    0x84186Du, 0x7C8D41u, 0x1356050u,
    0x12D975Au, {0x8b, 0x46, 0x2c, 0x83, 0xf8, 0x4b},
    0xA21540u, {0xe8, 0xab, 0x18, 0x03, 0x01},
    0xA24081u, 0xA1D3F6u,
    {0x7941EDu, 0x796DADu, 0x796E9Du, 0x7ED6C5u},
    0xC2A0EBu, 0xC2A7F5u,
    {0xC05088u, 0xC06A58u, 0xC06CA6u},
    {0xC03B87u, 0xC03BA2u},
    0xDA4D20u, 15u, {0x48, 0x69, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, 0xa0, 0x03, 0x00, 0x00, 0x48, 0x01, 0xd0},
    0xDA5522u, 10u, {0x49, 0xb8, 0x35, 0xc2, 0x72, 0x4f, 0x23, 0x2c, 0xf7, 0x34},
    0x48u, 0x16380u, 0x166D8u, 0x166F0u, 0x16760u, 0x16A58u,
    0xC1178Au, 0xC112A0u,
    0xC13CB0u, {0x7ED5D9u, 0x830095u, 0x844B61u, 0xA33C71u, 0xA36A6Fu, 0xB4C152u},
};

constexpr TemporalBuildTable kBuild27140130 = {
    27140130u, 0, 0x0u, 0,
    0xBBD230u, 0x19DD8B0u, 0x1986FC0u, 0x1986A50u,
    0x9E0290u, 0x9E6C90u, 0x9E1530u, 0x24u, 0x1AA6E00u, 0x18508A0u, 0xBA57E0u,
    0x12DA670u, 0x126B6E0u, 0x12675AEu, 0x9E5929u,
    0xBA5771u, 0xBC57C4u, 0xBE3EA4u,
    {0x48, 0x8d, 0x84, 0x24, 0x00, 0x04, 0x00, 0x00},
    {0x4c, 0x89, 0xf8, 0x0f, 0x1f, 0x44, 0x00, 0x00},
    0xBE46F7u, 0xBCBC90u,
    0xBE1B6Eu, {0x4c, 0x8b, 0xa3, 0x20, 0x8f, 0x00, 0x00},
    0x8079B1u, 0x797BF2u, 0x12E3490u,
    0x12673B0u, {0x8b, 0x46, 0x24, 0x83, 0xf8, 0x4b},
    0x9E58D2u, {0xe8, 0xd9, 0x7f, 0xff, 0x00},
    0x9E8045u, 0x9E17F3u,
    {0x7630CDu, 0x76599Du, 0x765A8Du, 0x7B9CEDu},
    0xBE376Au, 0xBE3ED5u,
    {0xBBEB97u, 0xBBFDD0u, 0xBBFFC3u},
    {0xBC208Cu, 0xBC20A9u},
    0xD66F80u, 15u, {0x48, 0x69, 0x84, 0x24, 0x88, 0x00, 0x00, 0x00, 0xa0, 0x03, 0x00, 0x00, 0x48, 0x01, 0xd0},
    0xD6775Eu, 10u, {0x49, 0xb8, 0x35, 0xc2, 0x72, 0x4f, 0x23, 0x2c, 0xf7, 0x34},
    0x0u, 0x15DF8u, 0x16158u, 0x16170u, 0x161E0u, 0x164D8u,
    0xBCBE6Eu, 0xBCB9C0u,
    0xBCDEC0u, {0x7B9C02u, 0x7F762Fu, 0x9F73C7u, 0x9FA0C8u, 0xB0CEE9u, 0u},
};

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

void utf8_to_utf16(const char* src, char16_t* dst, size_t dst_cap) {
    if (!dst || dst_cap == 0u)
        return;
    size_t out = 0u;
    const auto* p = reinterpret_cast<const uint8_t*>(src ? src : "");
    while (*p && out + 1u < dst_cap) {
        uint32_t cp = 0u;
        const uint8_t b0 = *p;
        if (b0 < 0x80u) {
            cp = b0;
            ++p;
        } else if ((b0 & 0xE0u) == 0xC0u && (p[1] & 0xC0u) == 0x80u) {
            cp = ((b0 & 0x1Fu) << 6u) | (p[1] & 0x3Fu);
            if (cp < 0x80u) { dst[0] = 0; return; }
            p += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
            cp = ((b0 & 0x0Fu) << 12u) | ((p[1] & 0x3Fu) << 6u) | (p[2] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) { dst[0] = 0; return; }
            p += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
            cp = ((b0 & 0x07u) << 18u) | ((p[1] & 0x3Fu) << 12u) | ((p[2] & 0x3Fu) << 6u) | (p[3] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) { dst[0] = 0; return; }
            p += 4;
        } else {
            dst[0] = 0;
            return;
        }
        if (cp <= 0xFFFFu) {
            dst[out++] = static_cast<char16_t>(cp);
        } else {
            if (out + 2u >= dst_cap) { dst[0] = 0; return; }
            const uint32_t v = cp - 0x10000u;
            dst[out++] = static_cast<char16_t>(0xD800u + (v >> 10u));
            dst[out++] = static_cast<char16_t>(0xDC00u + (v & 0x3FFu));
        }
    }
    dst[out] = 0;
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, hook_jump)) {
        if (api && DT_HOST_HAS_FIELD(api, log) && api->log)
            api->log(DT_LOG_ERROR, "dlss", "Incompatible runtime host (update version.dll from Dirt Town Universal Mod Loader)");
        return DT_MOD_ERR_INVALID_ARG;
    }
    g_host_log = api->log;
    if (api->mod_dir && api->mod_dir[0] != '\0')
        utf8_to_utf16(api->mod_dir, g_dlss_mod_dir_w, sizeof(g_dlss_mod_dir_w) / sizeof(g_dlss_mod_dir_w[0]));

    const TemporalBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        tbl = &kBuild27700264;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        tbl = &kBuild27634278;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        tbl = &kBuild27601761;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        tbl = &kBuild27535554;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        tbl = &kBuild27489676;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        tbl = &kBuild27427751;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        tbl = &kBuild27397682;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        tbl = &kBuild27366926;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        tbl = &kBuild27314317;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27290801Sha)) {
        tbl = &kBuild27290801;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        tbl = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, "dlss", "Unsupported Dirt Town build (requires Steam build 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping DLSS");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    const bool is_27700264 = tbl->build_id == 27700264u;
    const bool is_27634278 = tbl->build_id == 27634278u;
    const bool is_27601761 = tbl->build_id == 27601761u;
    const bool is_27535554 = tbl->build_id == 27535554u;
    const bool is_27489676 = tbl->build_id == 27489676u;
    const bool is_27427751 = tbl->build_id == 27427751u;
    const bool is_27397682 = tbl->build_id == 27397682u;
    const bool is_27366926 = tbl->build_id == 27366926u;
    const bool is_27314317 = tbl->build_id == 27314317u;
    const bool is_27290801 = tbl->build_id == 27290801u;
    const bool uses_staging_layout = tbl->build_id == 27267753u || is_27290801 || is_27314317
        || is_27366926 || is_27397682 || is_27427751 || is_27489676
        || is_27535554 || is_27601761 || is_27634278 || is_27700264;
    // Public 27535554 has counted World vectors but still uses the iterator-based TOML reader.
    const bool uses_toml_v2 = is_27601761 || is_27634278 || is_27700264;
    const bool uses_vec_size_abi = is_27535554 || is_27601761 || is_27634278 || is_27700264;
    const bool is_27184849 = tbl->build_id == 27184849u;

    dt_off_renderer_tail = tbl->off_renderer_tail;
    dt_off_world_draws = tbl->off_world_draws;
    dt_off_world_tow_straight = tbl->off_world_tow_straight;
    dt_off_world_tow_curved = tbl->off_world_tow_curved;
    dt_off_world_skin_draws = tbl->off_world_skin_draws;
    dt_off_world_sim_tick = tbl->off_world_sim_tick;
    dt_off_settings_render_scale = tbl->off_settings_render_scale;
    dt_world_vec_size_abi = uses_vec_size_abi ? 1u : 0u;

    const uint32_t td = tbl->sdl_thunk_delta;
    const uint32_t sd = tbl->sdl_slot_delta;
    const uint32_t id = tbl->imgui_delta;

    // 1. Resolve all read-only game/SDL/UI RVAs relative to live ASLR exe_base.
    dt_ptr_sdl_allowed_frames_slot = api->resolve_rva(0x1AE74E8u + sd);
    dt_ptr_dt_create_compute_pipeline = api->resolve_rva(0x135C180u + td);
    dt_ptr_dt_release_compute_pipeline = api->resolve_rva(0x135E8F0u + td);
    dt_ptr_dt_create_texture = api->resolve_rva(0x135C1E0u + td);
    dt_ptr_dt_release_texture = api->resolve_rva(0x135E940u + td);
    dt_ptr_dt_begin_compute = api->resolve_rva(0x135BD60u + td);
    dt_ptr_dt_bind_compute = api->resolve_rva(0x135BDB0u + td);
    dt_ptr_dt_bind_compute_samplers = api->resolve_rva(0x135BDC0u + td);
    dt_ptr_dt_push_compute_constants = api->resolve_rva(0x135E6F0u + td);
    dt_ptr_dt_dispatch_compute = api->resolve_rva(0x135C510u + td);
    dt_ptr_dt_end_compute = api->resolve_rva(0x135C600u + td);
    dt_ptr_dt_wait_gpu = api->resolve_rva(0x135F9A0u + td);
    dt_ptr_dt_create_gpu_shader = api->resolve_rva(0x135C1D0u + td);
    dt_ptr_dt_create_graphics_pipeline = api->resolve_rva(0x135C1B0u + td);
    dt_ptr_dt_release_graphics_pipeline = api->resolve_rva(0x135E910u + td);
    dt_ptr_dt_release_gpu_shader = api->resolve_rva(0x135E930u + td);
    dt_ptr_dt_end_render = api->resolve_rva(0x135C620u + td);
    dt_ptr_dt_acquire_cmdbuf = api->resolve_rva(0x135BC80u + td);
    dt_ptr_dt_push_fragment_uniform = api->resolve_rva(0x135E710u + td);
    dt_ptr_dt_begin_copy_pass = api->resolve_rva(0x135BD70u + td);
    dt_ptr_dt_copy_texture_to_texture = api->resolve_rva(0x135C0E0u + td);
    dt_ptr_dt_end_copy_pass = api->resolve_rva(0x135C610u + td);
    dt_ptr_dt_get_window_flags = api->resolve_rva(0x135DDA0u + td);

    dt_ptr_dt_stock_mesh_draw_site0 = api->resolve_rva(tbl->mesh_draw);
    dt_ptr_dt_stock_mesh_draw_site1 = api->resolve_rva(tbl->mesh_draw);
    dt_ptr_dt_stock_vertex_uniform = api->resolve_rva(0x135E720u + td);
    dt_ptr_dt_stock_toml_find = api->resolve_rva(tbl->toml_find);
    dt_ptr_dt_stock_toml_bool = api->resolve_rva(tbl->toml_bool);
    dt_ptr_dt_stock_toml_integer = api->resolve_rva(tbl->toml_integer);
    dt_ptr_dt_stock_settings_equal = api->resolve_rva(tbl->settings_equal);
    dt_ptr_dt_stock_get_settings = api->resolve_rva(tbl->get_settings);
    dt_ptr_dt_stock_save_machine_settings = tbl->save_machine_settings
        ? api->resolve_rva(tbl->save_machine_settings)
        : nullptr;
    dt_ptr_dt_stock_stream_init = api->resolve_rva(tbl->stream_init);
    dt_ptr_dt_stock_fprintf = api->resolve_rva(tbl->fprintf_fn);
    dt_ptr_dt_stock_render_size = api->resolve_rva(tbl->render_size);
    dt_ptr_dt_translate = api->resolve_rva(tbl->translate);
    dt_ptr_dt_ui_cursor = api->resolve_rva(0x176EA90u + id);
    dt_ptr_dt_ui_set_cursor = api->resolve_rva(0x176EAB0u + id);
    dt_ptr_dt_ui_available = api->resolve_rva(0x176F5F0u + id);
    dt_ptr_dt_ui_draw_label = api->resolve_rva(tbl->ui_draw_label);
    dt_ptr_dt_ui_set_item_width = api->resolve_rva(0x176ED30u + id);
    dt_ptr_dt_ui_begin_combo = api->resolve_rva(0x1800620u + id);
    dt_ptr_dt_ui_end_combo = api->resolve_rva(0x1800C80u + id);
    dt_ptr_dt_ui_selectable = api->resolve_rva(0x180FB10u + id);
    dt_ptr_dt_ui_default_focus = api->resolve_rva(0x176FF60u + id);

    dt_ptr_dt_temporal_graphics_continue = api->resolve_rva(tbl->graphics_continue);
    dt_ptr_dt_temporal_read_continue = api->resolve_rva(tbl->read_continue);

    if (!alloc_temporal_history_buffers()) {
        api->log(DT_LOG_ERROR, "dlss", "Failed to allocate temporal motion-vector history buffers");
        return DT_MOD_ERR_LIMIT_REACHED;
    }

#define CHECK_OK(expr, label) do { \
    const uint32_t _rc = (expr); \
    if (_rc != DT_MOD_OK) { \
        api->log(DT_LOG_ERROR, "dlss", "Hook failed: " label); \
        free_temporal_history_buffers(); \
        return _rc; \
    } \
} while (0)

    // 2. Depth attachment preservation & rigid-mesh Halton jitter view fix.
    {
        const uint8_t d0_exp = 4u, d0_new = 5u;
        const uint8_t d1_exp = 1u, d1_new = 0u;
        CHECK_OK(api->patch_bytes(tbl->depth_usage_rva, &d0_exp, &d0_new, 1), "depth usage");
        CHECK_OK(api->patch_bytes(tbl->depth_store_rva, &d1_exp, &d1_new, 1), "depth store");
        CHECK_OK(api->patch_bytes(tbl->rigid_jitter_rva, tbl->rigid_jitter_exp, tbl->rigid_jitter_new, 8), "rigid jitter view");
    }

    // 3. Camera capture + Halton jitter entry.
    void* fn_capture = uses_vec_size_abi
        ? reinterpret_cast<void*>(&dt_capture_view_27601761)
        : (uses_staging_layout
            ? reinterpret_cast<void*>(&dt_capture_view_27267753)
            : (is_27184849 ? reinterpret_cast<void*>(&dt_capture_view_27184849) : reinterpret_cast<void*>(&dt_capture_view)));
    void* fn_jitter = is_27700264
        ? reinterpret_cast<void*>(&dt_jitter_view_27700264)
        : (is_27634278
            ? reinterpret_cast<void*>(&dt_jitter_view_27634278)
            : (is_27601761
                ? reinterpret_cast<void*>(&dt_jitter_view_27601761)
                : (uses_staging_layout
                    ? reinterpret_cast<void*>(&dt_jitter_view_27267753)
                    : (is_27184849 ? reinterpret_cast<void*>(&dt_jitter_view_27184849) : reinterpret_cast<void*>(&dt_jitter_view)))));
    if (is_27427751 || is_27397682)
        fn_jitter = reinterpret_cast<void*>(&dt_jitter_view_27397682);
    if (is_27535554)
        fn_jitter = reinterpret_cast<void*>(&dt_jitter_view_27535554);
    CHECK_OK(api->hook_call(tbl->scene_post_site, tbl->scene_post_target, fn_capture, &dt_ptr_dt_stock_post), "capture_view");
    CHECK_OK(api->hook_jump(tbl->jitter_site, tbl->jitter_exp, 7, fn_jitter, &dt_ptr_dt_jitter_continue), "jitter_view");

    // 4. Chainable SDL present / swapchain hooks.
    CHECK_OK(api->hook_sdl_thunk(0x135BE80u + td, 0x1AE50E0u + sd, reinterpret_cast<void*>(&dt_present_blit), &dt_ptr_dt_stock_blit), "present_blit");
    CHECK_OK(api->hook_sdl_thunk(0x135C410u + td, 0x1AE53A8u + sd, reinterpret_cast<void*>(&dt_present_destroy_device), &dt_ptr_dt_stock_destroy_device), "present_destroy");
    CHECK_OK(api->hook_sdl_thunk(0x135EEE0u + td, 0x1AE68A8u + sd, reinterpret_cast<void*>(&dt_present_swapchain_params), &dt_ptr_dt_stock_swapchain_params), "swapchain_params");
    CHECK_OK(api->hook_sdl_thunk(0x135F640u + td, 0x1AE6C28u + sd, reinterpret_cast<void*>(&dt_present_submit), &dt_ptr_dt_stock_submit), "present_submit");
    CHECK_OK(api->hook_sdl_thunk(0x1360810u + td, 0x1AE7500u + sd, reinterpret_cast<void*>(&dt_present_wait_acquire), &dt_ptr_dt_stock_wait_acquire), "wait_acquire");
    CHECK_OK(api->hook_call(tbl->wait_swapchain_0, tbl->wait_swapchain_target, reinterpret_cast<void*>(&dt_present_wait_swapchain), &dt_ptr_dt_stock_wait_swapchain), "wait_swapchain_0");
    CHECK_OK(api->hook_call(tbl->wait_swapchain_1, tbl->wait_swapchain_target, reinterpret_cast<void*>(&dt_present_wait_swapchain), nullptr), "wait_swapchain_1");

    // 5. Settings -> Graphics Upscaler/Preset UI & TOML persistence hooks.
    void* fn_gfx = is_27700264
        ? reinterpret_cast<void*>(&dt_temporal_graphics_hook_27700264)
        : (uses_vec_size_abi
            ? reinterpret_cast<void*>(&dt_temporal_graphics_hook_27601761)
            : (uses_staging_layout
                ? reinterpret_cast<void*>(&dt_temporal_graphics_hook_27267753)
                : (is_27184849 ? reinterpret_cast<void*>(&dt_temporal_graphics_hook_27184849) : reinterpret_cast<void*>(&dt_temporal_graphics_hook))));
    void* fn_read = uses_toml_v2
        ? reinterpret_cast<void*>(&dt_temporal_read_settings_hook_27601761)
        : ((uses_staging_layout || is_27184849)
            ? reinterpret_cast<void*>(&dt_temporal_read_settings_hook_27184849)
            : reinterpret_cast<void*>(&dt_temporal_read_settings_hook));
    void* fn_write = is_27700264
        ? reinterpret_cast<void*>(&dt_temporal_write_settings_hook_27700264)
        : (uses_toml_v2
            ? reinterpret_cast<void*>(&dt_temporal_write_settings_hook_27601761)
            : ((uses_staging_layout || is_27184849)
                ? reinterpret_cast<void*>(&dt_temporal_write_settings_hook_27184849)
                : reinterpret_cast<void*>(&dt_temporal_write_settings_hook)));
    CHECK_OK(api->hook_jump(tbl->graphics_ui_site, tbl->graphics_ui_exp, 6, fn_gfx, nullptr), "graphics_ui");
    CHECK_OK(api->hook_jump(tbl->read_settings_site, tbl->read_settings_exp, 5, fn_read, nullptr), "read_settings");
    CHECK_OK(api->hook_call(tbl->settings_equal_site, tbl->settings_equal, reinterpret_cast<void*>(&dt_temporal_settings_equal), &dt_ptr_dt_stock_settings_equal), "settings_equal");
    CHECK_OK(api->hook_call(tbl->write_settings_site, tbl->stream_init, fn_write, &dt_ptr_dt_stock_stream_init), "write_settings");
    bool chained_render_size = false;
    for (uint32_t site : tbl->render_size_sites) {
        if (site != 0u) {
            CHECK_OK(api->hook_call(site, tbl->render_size,
                                    reinterpret_cast<void*>(&dt_temporal_render_size),
                                    chained_render_size ? nullptr : &dt_ptr_dt_stock_render_size),
                     "render_size");
            chained_render_size = true;
        }
    }

    // 6. Rigid & skinned mesh draw capture for motion replay (distinct site0/site1 chains!).
    CHECK_OK(api->hook_call(tbl->draw_site_0, tbl->mesh_draw, reinterpret_cast<void*>(&dt_track_mesh_site0), &dt_ptr_dt_stock_mesh_draw_site0), "draw_site_0");
    CHECK_OK(api->hook_call(tbl->draw_site_1, tbl->mesh_draw, reinterpret_cast<void*>(&dt_track_mesh_site1), &dt_ptr_dt_stock_mesh_draw_site1), "draw_site_1");
    CHECK_OK(api->hook_sdl_thunk(0x135BD80u + td, 0x1AE5060u + sd, reinterpret_cast<void*>(&dt_track_render), &dt_ptr_stock_begin_render), "track_render");
    CHECK_OK(api->hook_sdl_thunk(0x135BE20u + td, 0x1AE50B0u + sd, reinterpret_cast<void*>(&dt_track_pipeline), &dt_ptr_stock_bind_graphics), "track_pipeline");
    CHECK_OK(api->hook_sdl_thunk(0x135BE30u + td, 0x1AE50B8u + sd, reinterpret_cast<void*>(&dt_track_indices), &dt_ptr_stock_bind_index), "track_indices");
    CHECK_OK(api->hook_sdl_thunk(0x135BE40u + td, 0x1AE50C0u + sd, reinterpret_cast<void*>(&dt_track_vertices), &dt_ptr_stock_bind_vertex), "track_vertices");
    CHECK_OK(api->hook_sdl_thunk(0x135C550u + td, 0x1AE5448u + sd, reinterpret_cast<void*>(&dt_track_indexed), &dt_ptr_stock_draw_indexed), "track_indexed");
    CHECK_OK(api->hook_sdl_thunk(0x135C570u + td, 0x1AE5458u + sd, reinterpret_cast<void*>(&dt_track_primitives), &dt_ptr_stock_draw_primitives), "track_primitives");

    void* fn_rigid = is_27700264
        ? reinterpret_cast<void*>(&dt_upload_rigid)
        : (uses_vec_size_abi
            ? reinterpret_cast<void*>(&dt_upload_rigid_27601761)
            : (uses_staging_layout
                ? reinterpret_cast<void*>(&dt_upload_rigid_27267753)
                : (is_27184849 ? reinterpret_cast<void*>(&dt_upload_rigid_27184849) : reinterpret_cast<void*>(&dt_upload_rigid))));
    void* fn_skin = is_27700264
        ? reinterpret_cast<void*>(&dt_upload_skin)
        : (uses_vec_size_abi
            ? reinterpret_cast<void*>(&dt_upload_skin_27601761)
            : (uses_staging_layout
                ? reinterpret_cast<void*>(&dt_upload_skin_27267753)
                : (is_27184849 ? reinterpret_cast<void*>(&dt_upload_skin_27184849) : reinterpret_cast<void*>(&dt_upload_skin))));
    if (is_27535554) {
        fn_rigid = reinterpret_cast<void*>(&dt_upload_rigid_27535554);
        fn_skin = reinterpret_cast<void*>(&dt_upload_skin_27535554);
    }
    const uint32_t vuni = 0x135E720u + td;
    bool chained_rigid_u = false;
    for (uint32_t site : tbl->rigid_u_sites) {
        if (site != 0u) {
            CHECK_OK(api->hook_call(site, vuni, fn_rigid,
                                    chained_rigid_u ? nullptr : &dt_ptr_dt_stock_vertex_uniform),
                     "rigid_u");
            chained_rigid_u = true;
        }
    }
    CHECK_OK(api->hook_call(tbl->skin_u_sites[0], vuni, fn_skin, nullptr), "skin_u_0");
    CHECK_OK(api->hook_call(tbl->skin_u_sites[1], vuni, fn_skin, nullptr), "skin_u_1");

    {
        void* fn_tb = uses_staging_layout
            ? reinterpret_cast<void*>(&dt_begin_tow_range_27267753)
            : (is_27184849 ? reinterpret_cast<void*>(&dt_begin_tow_range_27184849) : reinterpret_cast<void*>(&dt_begin_tow_range));
        void* fn_te = uses_staging_layout
            ? reinterpret_cast<void*>(&dt_end_tow_range_27267753)
            : (is_27184849 ? reinterpret_cast<void*>(&dt_end_tow_range_27184849) : reinterpret_cast<void*>(&dt_end_tow_range));
        // The tow hooks read the World draw range and simulation tick at build-specific offsets.
        if (is_27700264) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27700264);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27700264);
        } else if (is_27634278) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27634278);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27634278);
        } else if (is_27601761) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27601761);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27601761);
        } else if (is_27535554) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27535554);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27535554);
        } else if (is_27489676) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27489676);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27489676);
        } else if (is_27427751) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27427751);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27427751);
        } else if (is_27397682) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27397682);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27397682);
        } else if (is_27366926) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27366926);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27366926);
        } else if (is_27314317) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27314317);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27314317);
        } else if (is_27290801) {
            fn_tb = reinterpret_cast<void*>(&dt_begin_tow_range_27290801);
            fn_te = reinterpret_cast<void*>(&dt_end_tow_range_27290801);
        }
        CHECK_OK(api->hook_jump(tbl->tow_begin_site, tbl->tow_begin_exp, tbl->tow_begin_len, fn_tb, &dt_ptr_dt_tow_begin_continue), "tow_begin");
        CHECK_OK(api->hook_jump(tbl->tow_end_site, tbl->tow_end_exp, tbl->tow_end_len, fn_te, &dt_ptr_dt_tow_end_continue), "tow_end");
    }

    // 7. DLSS negative mip LOD bias (world samplers) & unused fxaa_fs skip under steady-state DLSS.
    CHECK_OK(api->hook_sdl_thunk(0x135C1C0u + td, 0x1AE5280u + sd, reinterpret_cast<void*>(&dt_create_sampler_hook), &dt_ptr_dt_stock_create_sampler), "create_sampler");
    CHECK_OK(api->hook_sdl_thunk(0x135E920u + td, 0x1AE65D0u + sd, reinterpret_cast<void*>(&dt_release_sampler_hook), &dt_ptr_dt_stock_release_sampler), "release_sampler");
    CHECK_OK(api->hook_sdl_thunk(0x135BDF0u + td, 0x1AE5098u + sd, reinterpret_cast<void*>(&dt_bind_fragment_samplers_hook), &dt_ptr_dt_stock_bind_fragment_samplers), "bind_fragment_samplers");
    CHECK_OK(api->hook_call(tbl->fxaa_pass_site, tbl->fxaa_pass_target, reinterpret_cast<void*>(&dt_fxaa_pass_hook), &dt_ptr_dt_stock_fxaa_pass), "fxaa_pass");
    for (uint32_t site : tbl->screenshot_sites) {
        if (site != 0u) {
            CHECK_OK(api->hook_call(site, tbl->screenshot_target,
                                    reinterpret_cast<void*>(&dt_screenshot_hook),
                                    dt_ptr_dt_stock_screenshot ? nullptr : &dt_ptr_dt_stock_screenshot),
                     "screenshot");
        }
    }

#undef CHECK_OK

    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        const uint32_t rc = api->register_service(DT_TEMPORAL_MV_SERVICE_NAME,
                                                  DT_TEMPORAL_MV_API_VERSION,
                                                  dt_temporal_mv_service_ptr());
        if (rc != DT_MOD_OK)
            api->log(DT_LOG_WARN, "dlss", "Could not register dt.temporal_mv service");
    }

    if (api->struct_size >= offsetof(DtHostApi, register_mod_settings_section) + sizeof(api->register_mod_settings_section)
        && api->register_mod_settings_section) {
        api->register_mod_settings_section("DLSS & DLAA", &dt_temporal_mod_settings_section, nullptr);
    }

    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(&dt_dlss_on_post_init, nullptr);
    }

    api->log(DT_LOG_INFO, "dlss", "Dirt Town DLSS & DLAA plugin initialized (all runtime hooks active)");
    return DT_MOD_OK;
}
