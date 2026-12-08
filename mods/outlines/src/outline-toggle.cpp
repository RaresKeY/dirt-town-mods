/* Dirt Town Outline Toggle — Standalone Runtime Plugin (outlines.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Adds a live Settings -> Graphics -> Outlines (On/Off) toggle persisted atomically
 * to settings.outlines.toml without ever modifying dirttown.exe on disk.
 */

#include "dt_mod_api.h"
#include "outline-toggle.h"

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

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);
__declspec(dllimport) uint32_t __stdcall GetEnvironmentVariableA(const char*, char*, uint32_t);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

namespace {

struct Point {
    float x, y;
};

struct StockPath {
    const char* data;
    size_t length;
};

#define WIN_ABI __attribute__((ms_abi))

using OutlinePassFn = void (WIN_ABI *)(void*, void*, void*, void*, const void*, uint32_t, void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using TranslateFn = const char* (WIN_ABI *)(const char*);
using UiCursorFn = Point (WIN_ABI *)();
using UiSetCursorFn = void (WIN_ABI *)(const Point&);
using UiAvailableFn = Point (WIN_ABI *)();
using UiDrawLabelFn = void (WIN_ABI *)(int, Point, const char*, float, int);
using UiSetItemWidthFn = void (WIN_ABI *)(float);
using UiBeginComboFn = bool (WIN_ABI *)(const char*, const char*, int);
using UiEndComboFn = void (WIN_ABI *)();
using UiSelectableFn = bool (WIN_ABI *)(const char*, bool, int, const Point&);
using UiDefaultFocusFn = void (WIN_ABI *)();

using SdlLoadFileFn = void* (WIN_ABI *)(const char*, size_t*);
using SdlSaveFileFn = bool (WIN_ABI *)(const char*, const void*, size_t);
using SdlRenamePathFn = bool (WIN_ABI *)(const char*, const char*);
using SdlFreeFn = void (WIN_ABI *)(void*);

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct OutlineBuildTable {
    uint32_t settings_dir;
    uint32_t translate;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_available;
    uint32_t ui_draw_label;
    uint32_t ui_set_item_width;
    uint32_t ui_begin_combo;
    uint32_t ui_end_combo;
    uint32_t ui_selectable;
    uint32_t ui_default_focus;
    uint32_t slot_sdl_load_file;
    uint32_t slot_sdl_save_file;
    uint32_t slot_sdl_rename_path;
    uint32_t slot_sdl_free;
    uint32_t outline_call_site;
    uint32_t outline_call_target;
};

constexpr OutlineBuildTable kBuild27184849 = {
    0x647610u, 0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    0x1B5E398u, 0x1B5F538u, 0x1B5E710u, 0x1B5F0A0u,
    0xC11602u, 0xC112A0u,
};

constexpr OutlineBuildTable kBuild27140130 = {
    0x617550u, 0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    0x1AE62B8u, 0x1AE7458u, 0x1AE6630u, 0x1AE6FC0u,
    0xBCBD16u, 0xBCB9C0u,
};
constexpr int kComboHeightRegular = 1 << 2;
constexpr int kSelectableDisabled = 1 << 3;
constexpr char kConfigFile[] = "/settings.outlines.toml";

dt_outline::OutlineState g_state{};

void* g_stock_outline = nullptr;
SettingsDirFn g_settings_dir = nullptr;
TranslateFn g_translate = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiAvailableFn g_ui_available = nullptr;
UiDrawLabelFn g_ui_draw_label = nullptr;
UiSetItemWidthFn g_ui_set_item_width = nullptr;
UiBeginComboFn g_ui_begin_combo = nullptr;
UiEndComboFn g_ui_end_combo = nullptr;
UiSelectableFn g_ui_selectable = nullptr;
UiDefaultFocusFn g_ui_default_focus = nullptr;

// Live pointers into dirttown.exe's SDL3 dynapi jump table (populated lazily by SDL).
void* const* g_slot_sdl_load_file = nullptr;
void* const* g_slot_sdl_save_file = nullptr;
void* const* g_slot_sdl_rename_path = nullptr;
void* const* g_slot_sdl_free = nullptr;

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

void* sdl_load_file(const char* path, size_t* bytes) {
    auto fn = g_slot_sdl_load_file ? reinterpret_cast<SdlLoadFileFn>(*g_slot_sdl_load_file) : nullptr;
    return fn ? fn(path, bytes) : nullptr;
}

bool sdl_save_file(const char* path, const void* data, size_t bytes) {
    auto fn = g_slot_sdl_save_file ? reinterpret_cast<SdlSaveFileFn>(*g_slot_sdl_save_file) : nullptr;
    return fn ? fn(path, data, bytes) : false;
}

bool sdl_rename_path(const char* old_path, const char* new_path) {
    auto fn = g_slot_sdl_rename_path ? reinterpret_cast<SdlRenamePathFn>(*g_slot_sdl_rename_path) : nullptr;
    return fn ? fn(old_path, new_path) : false;
}

void sdl_free(void* ptr) {
    auto fn = g_slot_sdl_free ? reinterpret_cast<SdlFreeFn>(*g_slot_sdl_free) : nullptr;
    if (fn && ptr)
        fn(ptr);
}

bool build_config_path(char (&path)[1024], bool temporary = false) {
    const StockPath* directory = g_settings_dir();
    constexpr char kTmp[] = ".tmp";
    if (!directory || !directory->data || !directory->length
        || directory->length > sizeof(path) - sizeof(kConfigFile) - sizeof(kTmp)) {
        return false;
    }
    char* end = path;
    for (size_t i = 0; i < directory->length; ++i)
        *end++ = directory->data[i];
    for (char ch : kConfigFile)
        *end++ = ch;
    if (temporary) {
        --end;
        for (char ch : kTmp)
            *end++ = ch;
    }
    return true;
}

void ensure_loaded() {
    auto& state = g_state;
    if (state.initialized)
        return;
    state.initialized = 1;
    state.disabled = 0;
    state.env_forced = 0;
    state.save_failed = 0;

    char path[1024];
    if (build_config_path(path)) {
        size_t bytes = 0;
        if (auto* raw = static_cast<char*>(sdl_load_file(path, &bytes))) {
            bool parsed_disabled = false;
            if (dt_outline::parse_outline_config(raw, bytes, parsed_disabled))
                state.disabled = parsed_disabled ? 1 : 0;
            sdl_free(raw);
        }
    }

    char env[24]{};
    const uint32_t len = GetEnvironmentVariableA("DT_OUTLINES", env, sizeof(env));
    if (len > 0 && len < sizeof(env)) {
        bool forced_disabled = false;
        if (dt_outline::parse_outline_env(env, len, forced_disabled)) {
            state.disabled = forced_disabled ? 1 : 0;
            state.env_forced = 1;
        }
    }
}

bool save_config(bool disabled) {
    char path[1024], tmp[1024], content[32];
    const size_t len = dt_outline::serialize_outline_config(disabled, content, sizeof(content));
    return len > 0 && build_config_path(path) && build_config_path(tmp, true)
        && sdl_save_file(tmp, content, len)
        && sdl_rename_path(tmp, path);
}

void WIN_ABI outline_pass_hook(void* renderer, void* cmd, void* target,
                               void* pipeline, const void* samplers,
                               uint32_t sampler_count, void* view) {
    ensure_loaded();
    auto& state = g_state;
    ++state.pass_calls;
    auto stock_fn = reinterpret_cast<OutlinePassFn>(g_stock_outline);
    auto* view_floats = static_cast<float*>(view);
    float saved_alpha = 0.0f;
    if (dt_outline::apply_outline_view_override(view_floats, state.disabled != 0, saved_alpha)) {
        ++state.muted_calls;
        stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
        dt_outline::restore_outline_view_override(view_floats, saved_alpha);
        return;
    }
    stock_fn(renderer, cmd, target, pipeline, samplers, sampler_count, view);
}

void on_graphics_row(void*, float row_height, void*) {
    ensure_loaded();
    auto& state = g_state;
    const Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_width = width * 0.47f;
    const char* on = g_translate("On");
    const char* off = g_translate("Off");
    const char* preview = state.env_forced
        ? g_translate(state.disabled ? "Off (launch override)" : "On (launch override)")
        : (state.disabled ? off : on);

    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, g_translate("Outlines"), 0, 0);
    g_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_width);
    if (g_ui_begin_combo("##DirtTownOutlines", preview, kComboHeightRegular)) {
        if (state.env_forced) {
            g_ui_selectable(preview, false, kSelectableDisabled, {});
        } else {
            const bool is_on = state.disabled == 0;
            if (g_ui_selectable(on, is_on, 0, {}) && !is_on) {
                state.disabled = 0;
                state.save_failed = save_config(false) ? 0 : 1;
            }
            if (is_on)
                g_ui_default_focus();
            if (g_ui_selectable(off, !is_on, 0, {}) && is_on) {
                state.disabled = 1;
                state.save_failed = save_config(true) ? 0 : 1;
            }
            if (!is_on)
                g_ui_default_focus();
            if (state.save_failed) {
                g_ui_selectable(g_translate("Could not save outline setting"), false, kSelectableDisabled, {});
            }
        }
        g_ui_end_combo();
    }
    g_ui_set_cursor({origin.x, origin.y + row_height});
}

void on_mod_settings_section(float row_height, void* user_data) {
    on_graphics_row(nullptr, row_height, user_data);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row))
        return DT_MOD_ERR_INVALID_ARG;
    const OutlineBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, "outlines", "Unsupported Dirt Town build (requires Steam build 27184849 or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(tbl->settings_dir));
    g_translate = reinterpret_cast<TranslateFn>(api->resolve_rva(tbl->translate));
    g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(tbl->ui_cursor));
    g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(tbl->ui_set_cursor));
    g_ui_available = reinterpret_cast<UiAvailableFn>(api->resolve_rva(tbl->ui_available));
    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(tbl->ui_draw_label));
    g_ui_set_item_width = reinterpret_cast<UiSetItemWidthFn>(api->resolve_rva(tbl->ui_set_item_width));
    g_ui_begin_combo = reinterpret_cast<UiBeginComboFn>(api->resolve_rva(tbl->ui_begin_combo));
    g_ui_end_combo = reinterpret_cast<UiEndComboFn>(api->resolve_rva(tbl->ui_end_combo));
    g_ui_selectable = reinterpret_cast<UiSelectableFn>(api->resolve_rva(tbl->ui_selectable));
    g_ui_default_focus = reinterpret_cast<UiDefaultFocusFn>(api->resolve_rva(tbl->ui_default_focus));

    g_slot_sdl_load_file = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_load_file));
    g_slot_sdl_save_file = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_save_file));
    g_slot_sdl_rename_path = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_rename_path));
    g_slot_sdl_free = static_cast<void* const*>(api->resolve_rva(tbl->slot_sdl_free));

    uint32_t rc = api->hook_call(
        tbl->outline_call_site,
        tbl->outline_call_target,
        reinterpret_cast<void*>(&outline_pass_hook),
        &g_stock_outline
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "outlines", "Failed to hook outline post-process pass");
        return rc;
    }

    rc = api->register_graphics_row(&on_graphics_row, nullptr);
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "outlines", "Failed to register Outlines row in Settings -> Graphics");
        return rc;
    }
    if (api->struct_size >= offsetof(DtHostApi, register_mod_settings_section) + sizeof(api->register_mod_settings_section)
        && api->register_mod_settings_section) {
        api->register_mod_settings_section("OUTLINES", &on_mod_settings_section, nullptr);
    }

    api->log(DT_LOG_INFO, "outlines", "Dirt Town Outline Toggle plugin initialized");
    return DT_MOD_OK;
}
