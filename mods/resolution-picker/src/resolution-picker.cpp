/* Dirt Town Resolution Picker — Standalone Runtime Plugin (resolution_picker.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Adds Settings -> Graphics & MOD SETTINGS -> DISPLAY controls for Resolution
 * (fullscreen modes + Refresh Rate selection + centered windowed presets)
 * without modifying dirttown.exe on disk.
 */

#include "dt_mod_api.h"
#include "resolution_logic.h"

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

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}

void dt_resolution_settings_hook();
} // extern "C"

namespace {

using namespace dt_res;

struct Window;
struct Settings;

struct Point {
    float x;
    float y;
};

struct DisplayBounds {
    int x;
    int y;
    Size size;
};

struct StockPath {
    const char* data;
    size_t length;
};

struct ResolutionState {
    Window* window;
    Size pending;
    uint32_t pending_refresh_mhz;
    Size fullscreen_size;
    uint32_t fullscreen_refresh_mhz;
    unsigned attempted_display;
    unsigned last_display;
    uint32_t ui_frame_tick;
    uint32_t last_ui_seen_tick;
    bool has_pending;
    bool resize_failed;
    bool save_failed;
    bool pending_fullscreen;
    bool last_fullscreen;
};

#define WIN_ABI __attribute__((ms_abi))

using StockSettingsFn = Settings* (WIN_ABI *)();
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

using SdlGetWindowSizeFn = bool (WIN_ABI *)(Window*, int*, int*);
using SdlGetWindowPosFn = bool (WIN_ABI *)(Window*, int*, int*);
using SdlGetPixelSizeFn = bool (WIN_ABI *)(Window*, int*, int*);
using SdlGetWindowFlagsFn = uint64_t (WIN_ABI *)(Window*);
using SdlDisplayForWindowFn = unsigned (WIN_ABI *)(Window*);
using SdlGetUsableBoundsFn = bool (WIN_ABI *)(unsigned, DisplayBounds*);
using SdlGetWindowBordersFn = bool (WIN_ABI *)(Window*, int*, int*, int*, int*);
using SdlSetWindowSizeFn = bool (WIN_ABI *)(Window*, int, int);
using SdlSetWindowPosFn = bool (WIN_ABI *)(Window*, int, int);
using SdlSyncWindowFn = bool (WIN_ABI *)(Window*);
using SdlGetDesktopModeFn = const DisplayMode* (WIN_ABI *)(unsigned);
using SdlGetFullscreenModesFn = DisplayMode** (WIN_ABI *)(unsigned, int*);
using SdlGetFullscreenModeFn = const DisplayMode* (WIN_ABI *)(Window*);
using SdlSetFullscreenModeFn = bool (WIN_ABI *)(Window*, const DisplayMode*);
using SdlFreeFn = void (WIN_ABI *)(void*);
using SdlLoadFileFn = void* (WIN_ABI *)(const char*, size_t*);
using SdlSaveFileFn = bool (WIN_ABI *)(const char*, const void*, size_t);
using SdlRenamePathFn = bool (WIN_ABI *)(const char*, const char*);

constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct ResolutionBuildTable {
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
    uint32_t sdl_slot_delta;
    uint32_t settings_call_site;
    uint32_t settings_call_target;
    uint32_t settings_fullscreen_offset;
};

constexpr ResolutionBuildTable kBuild27700264 = {
    0x7E56E0u, 0x12885E0u, 0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x120DEA0u,
    0x171E330u, 0x17AFC20u, 0x17B0280u, 0x17BF110u, 0x171F560u,
    0x665C0u, 0xAC12DEu, 0xABDBB0u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27634278 = {
    0x7E7BE0u, 0x1369100u, 0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x12E5540u,
    0x17F8AF0u, 0x188A3E0u, 0x188AA40u, 0x18998D0u, 0x17F9D20u,
    0x1D2B80u, 0xB3301Fu, 0xB2E100u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27601761 = {
    0x7E0120u, 0x13470C0u, 0x17D6810u, 0x17D6830u, 0x17D7370u, 0x12C3500u,
    0x17D6AB0u, 0x18683A0u, 0x1868A00u, 0x1877890u, 0x17D7CE0u,
    0x1ADB60u, 0xB2C59Fu, 0xB27680u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27535554 = {
    0x7FF580u, 0x13BE2D0u, 0x1849490u, 0x18494B0u, 0x1849FF0u, 0x133C440u,
    0x1849730u, 0x18DB020u, 0x18DB680u, 0x18EA510u, 0x184A960u,
    0x234FA0u, 0xB842C2u, 0xB83820u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27366926 = {
    0x794E30u, 0x13418B0u, 0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x12DE280u,
    0x17D04B0u, 0x1861DA0u, 0x1862400u, 0x1871290u, 0x17D16E0u,
    0x144E80u, 0xB2469Fu, 0xB23860u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27489676 = {
    0x7F6630u, 0x1419730u, 0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x139AE40u,
    0x18A95B0u, 0x193AEA0u, 0x193B500u, 0x194A390u, 0x18AA7E0u,
    0x233F80u, 0xBA42FFu, 0xBA34C0u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27427751 = {
    0x7EC4B0u, 0x1403AF0u, 0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x1385200u,
    0x18931F0u, 0x1924AE0u, 0x1925140u, 0x1933FD0u, 0x1894420u,
    0x21CF80u, 0xB999DFu, 0xB98BA0u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27397682 = {
    0x7DEC70u, 0x13E21F0u, 0x1871650u, 0x1871670u, 0x18721B0u, 0x136B780u,
    0x18718F0u, 0x19031E0u, 0x1903840u, 0x19126D0u, 0x1872B20u,
    0x1F9EC0u, 0xB8A29Fu, 0xB89460u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27314317 = {
    0x7468F0u, 0x12DA670u, 0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1276800u,
    0x1769270u, 0x17FAB60u, 0x17FB1C0u, 0x180A050u, 0x176A4A0u,
    0xDADE0u, 0xAD027Fu, 0xACF400u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27290801 = {
    0x72F7B0u, 0x12CBD70u, 0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x1267F00u,
    0x175A970u, 0x17EC260u, 0x17EC8C0u, 0x17FB750u, 0x175BBA0u,
    0xCAE20u, 0xAB843Fu, 0xAB75C0u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27267753 = {
    0x6F6870u, 0x128C830u, 0x171B150u, 0x171B170u, 0x171BCB0u, 0x1225B40u,
    0x171B3F0u, 0x17ACCE0u, 0x17AD340u, 0x17BC1D0u, 0x171C620u,
    0x8AE20u, 0xA7EDBFu, 0xA7DF40u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27184849 = {
    0x647610u, 0x134D3B0u, 0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x12DDBA0u,
    0x17E2070u, 0x1873960u, 0x1873FC0u, 0x1882E50u, 0x17E32A0u,
    0x780E0u, 0xA23B2Fu, 0xA22CB0u, 0x11u,
};

constexpr ResolutionBuildTable kBuild27140130 = {
    0x617550u, 0x12DA670u, 0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x126B6E0u,
    0x176ED30u, 0x1800620u, 0x1800C80u, 0x180FB10u, 0x176FF60u,
    0x0u, 0x9E7B0Fu, 0x9E6C90u, 0x08u,
};

uint32_t g_settings_fullscreen_offset = 0x11u;
constexpr uint64_t fullscreen_flag = 0x1;
constexpr uint64_t maximized_flag = 0x80;
constexpr int centered_display = 0x2fff0000;
constexpr int combo_height_regular = 1 << 2;
constexpr int selectable_disabled = 1 << 3;
constexpr char size_file[] = "/settings.fullscreen.dat";

ResolutionState g_state{};

void* g_stock_settings = nullptr;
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
void* const* g_slot_get_window_size = nullptr;
void* const* g_slot_get_window_pos = nullptr;
void* const* g_slot_get_pixel_size = nullptr;
void* const* g_slot_get_window_flags = nullptr;
void* const* g_slot_display_for_window = nullptr;
void* const* g_slot_get_usable_bounds = nullptr;
void* const* g_slot_get_window_borders = nullptr;
void* const* g_slot_set_window_size = nullptr;
void* const* g_slot_set_window_pos = nullptr;
void* const* g_slot_sync_window = nullptr;
void* const* g_slot_get_desktop_mode = nullptr;
void* const* g_slot_get_fullscreen_modes = nullptr;
void* const* g_slot_get_fullscreen_mode = nullptr;
void* const* g_slot_set_fullscreen_mode = nullptr;
void* const* g_slot_free = nullptr;
void* const* g_slot_load_file = nullptr;
void* const* g_slot_save_file = nullptr;
void* const* g_slot_rename_path = nullptr;

template <typename Fn>
inline Fn load_sdl(void* const* slot) {
    return slot ? reinterpret_cast<Fn>(*slot) : nullptr;
}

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

void copy_str(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0u)
        return;
    size_t i = 0u;
    if (src) {
        while (src[i] && i + 1u < cap) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

void append_str(char* dst, size_t cap, const char* src) {
    if (!dst || !src || cap == 0u)
        return;
    size_t n = 0u;
    while (n < cap && dst[n])
        ++n;
    for (size_t i = 0u; src[i] && n + 1u < cap; ++i)
        dst[n++] = src[i];
    if (n < cap)
        dst[n] = '\0';
}

Geometry window_geometry(Window* window) {
    Geometry geometry{};
    load_sdl<SdlGetWindowSizeFn>(g_slot_get_window_size)(window, &geometry.window.width, &geometry.window.height);
    load_sdl<SdlGetPixelSizeFn>(g_slot_get_pixel_size)(window, &geometry.pixels.width, &geometry.pixels.height);
    geometry.display = load_sdl<SdlDisplayForWindowFn>(g_slot_display_for_window)(window);

    int top = 0, left = 0, bottom = 0, right = 0;
    load_sdl<SdlGetWindowBordersFn>(g_slot_get_window_borders)(window, &top, &left, &bottom, &right);

    DisplayBounds bounds{};
    const bool has_usable = geometry.display
        && load_sdl<SdlGetUsableBoundsFn>(g_slot_get_usable_bounds)(geometry.display, &bounds);
    const DisplayMode* desktop = geometry.display
        ? load_sdl<SdlGetDesktopModeFn>(g_slot_get_desktop_mode)(geometry.display)
        : nullptr;
    geometry.available = resolve_available_size(
        has_usable, bounds.size, desktop, geometry.window, left, right, top, bottom);
    return geometry;
}

bool fullscreen_path(char (&path)[1024], bool temporary = false) {
    const StockPath* directory = g_settings_dir();
    constexpr char suffix[] = ".tmp";
    if (!directory || !directory->length || directory->length > sizeof(path) - sizeof(size_file) - sizeof(suffix))
        return false;
    char* end = path;
    for (size_t i = 0; i < directory->length; ++i)
        *end++ = directory->data[i];
    for (char byte : size_file)
        *end++ = byte;
    if (temporary) {
        --end;
        for (char byte : suffix)
            *end++ = byte;
    }
    return true;
}

FullscreenPref load_fullscreen_pref() {
    char path[1024];
    if (!fullscreen_path(path))
        return {};
    size_t bytes = 0;
    void* saved = load_sdl<SdlLoadFileFn>(g_slot_load_file)(path, &bytes);
    FullscreenPref pref{};
    if (saved) {
        parse_saved_fullscreen(saved, bytes, pref);
        load_sdl<SdlFreeFn>(g_slot_free)(saved);
    }
    return pref;
}

bool save_fullscreen_pref(Size size, uint32_t refresh_mhz) {
    char path[1024], temporary[1024];
    const SavedFullscreenV2 saved{kSizeFileVersionV2, size, refresh_mhz};
    return fullscreen_path(path) && fullscreen_path(temporary, true)
        && load_sdl<SdlSaveFileFn>(g_slot_save_file)(temporary, &saved, sizeof(saved))
        && load_sdl<SdlRenamePathFn>(g_slot_rename_path)(temporary, path);
}

Size window_units(Size target, const Geometry& geometry) {
    if (!geometry.window.valid() || !geometry.pixels.valid())
        return {};
    return {
        static_cast<int>((int64_t{target.width} * geometry.window.width + geometry.pixels.width / 2)
                         / geometry.pixels.width),
        static_cast<int>((int64_t{target.height} * geometry.window.height + geometry.pixels.height / 2)
                         / geometry.pixels.height),
    };
}

bool fits(Size size, const Geometry& geometry) {
    return size.valid() && size.width <= geometry.available.width && size.height <= geometry.available.height;
}

bool resize_window(Window* window, Size pixels) {
    if (load_sdl<SdlGetWindowFlagsFn>(g_slot_get_window_flags)(window) & (fullscreen_flag | maximized_flag))
        return false;
    const Geometry geometry = window_geometry(window);
    const Size size = window_units(pixels, geometry);
    if (!fits(size, geometry))
        return false;

    auto fn_get_pos = load_sdl<SdlGetWindowPosFn>(g_slot_get_window_pos);
    auto fn_set_size = load_sdl<SdlSetWindowSizeFn>(g_slot_set_window_size);
    auto fn_set_pos = load_sdl<SdlSetWindowPosFn>(g_slot_set_window_pos);
    auto fn_sync = load_sdl<SdlSyncWindowFn>(g_slot_sync_window);
    auto fn_pix = load_sdl<SdlGetPixelSizeFn>(g_slot_get_pixel_size);

    // Save prior logical size and position so fractional HiDPI (125%/150%) verification
    // failures revert cleanly instead of leaving the window resized or displaced.
    const Size prev_size = geometry.window;
    int prev_x = 0, prev_y = 0;
    const bool have_prev_pos = fn_get_pos && fn_get_pos(window, &prev_x, &prev_y);

    if (!fn_set_size(window, size.width, size.height))
        return false;
    const int center = centered_display | static_cast<int>(geometry.display);
    fn_set_pos(window, center, center);
    Size actual{};
    const bool ok = fn_sync(window)
        && fn_pix(window, &actual.width, &actual.height)
        && actual == pixels;
    if (!ok) {
        if (prev_size.valid())
            fn_set_size(window, prev_size.width, prev_size.height);
        if (have_prev_pos)
            fn_set_pos(window, prev_x, prev_y);
        fn_sync(window);
    }
    return ok;
}

bool resize_fullscreen(Window* window, unsigned display, Size size, uint32_t refresh_mhz) {
    if (!display)
        return false;
    auto fn_modes = load_sdl<SdlGetFullscreenModesFn>(g_slot_get_fullscreen_modes);
    auto fn_desktop = load_sdl<SdlGetDesktopModeFn>(g_slot_get_desktop_mode);
    auto fn_cur = load_sdl<SdlGetFullscreenModeFn>(g_slot_get_fullscreen_mode);
    auto fn_set = load_sdl<SdlSetFullscreenModeFn>(g_slot_set_fullscreen_mode);
    auto fn_sync = load_sdl<SdlSyncWindowFn>(g_slot_sync_window);
    auto fn_flags = load_sdl<SdlGetWindowFlagsFn>(g_slot_get_window_flags);
    auto fn_pix = load_sdl<SdlGetPixelSizeFn>(g_slot_get_pixel_size);
    auto fn_free = load_sdl<SdlFreeFn>(g_slot_free);

    DisplayMode** modes = size.valid() ? fn_modes(display, nullptr) : nullptr;
    const DisplayMode* desktop = fn_desktop(display);
    const DisplayMode* target = size.valid() ? matching_mode(modes, size, refresh_mhz, desktop) : nullptr;
    if (size.valid() && !target) {
        if (modes)
            fn_free(modes);
        return false;
    }
    const Size expected = target ? size : desktop ? desktop->pixels() : Size{};
    const DisplayMode* previous = fn_cur(window);
    DisplayMode previous_mode{};
    if (previous)
        previous_mode = *previous;
    Size actual{};
    const bool accepted = fn_set(window, target) && fn_sync(window)
        && (fn_flags(window) & fullscreen_flag)
        && fn_pix(window, &actual.width, &actual.height)
        && (!expected.valid() || actual == expected);
    if (!accepted) {
        fn_set(window, previous ? &previous_mode : nullptr);
        fn_sync(window);
    }
    if (modes)
        fn_free(modes);
    return accepted;
}

void select_mode(const char* label, bool current, Size size, uint32_t refresh_mhz, bool fullscreen) {
    if (g_ui_selectable(label, current, 0, {}) && !current) {
        g_state.pending = size;
        g_state.pending_refresh_mhz = refresh_mhz;
        g_state.pending_fullscreen = fullscreen;
        g_state.has_pending = true;
    }
    if (current)
        g_ui_default_focus();
}

void fullscreen_choices(unsigned display, const DisplayMode* current_mode) {
    const char* desktop = g_translate("Desktop (Fullscreen)");
    select_mode(desktop, !current_mode, {}, 0u, true);
    int count = 0;
    DisplayMode** modes = display ? load_sdl<SdlGetFullscreenModesFn>(g_slot_get_fullscreen_modes)(display, &count) : nullptr;
    const Size current = current_mode ? current_mode->pixels() : Size{};
    const uint32_t keep_hz = current_mode ? mode_refresh_mhz(current_mode) : g_state.fullscreen_refresh_mhz;
    bool has_modes = false;
    for (int index = 0; modes && index < count; ++index) {
        const Size size = modes[index]->pixels();
        bool offered = !meets_minimum_size(size);
        for (int prior = 0; prior < index && !offered; ++prior)
            offered = modes[prior]->pixels() == size;
        if (!offered) {
            char label[32];
            format_size(label, size);
            select_mode(label, size == current, size, keep_hz, true);
            has_modes = true;
        }
    }
    if (modes)
        load_sdl<SdlFreeFn>(g_slot_free)(modes);
    if (!has_modes)
        g_ui_selectable(g_translate("No fullscreen modes are available"), false, selectable_disabled, {});
}

void fullscreen_refresh_choices(unsigned display, Size active_size, const DisplayMode* current_mode,
                                const DisplayMode* desktop_mode) {
    const uint32_t current_mhz = current_mode ? mode_refresh_mhz(current_mode) : 0u;
    const uint32_t desktop_mhz = mode_refresh_mhz(desktop_mode);
    char auto_label[48]{};
    copy_str(auto_label, sizeof(auto_label), "Auto (Desktop");
    if (desktop_mhz > 0u) {
        char hz[32];
        format_refresh_rate(hz, desktop_mhz);
        append_str(auto_label, sizeof(auto_label), " - ");
        append_str(auto_label, sizeof(auto_label), hz);
    }
    append_str(auto_label, sizeof(auto_label), ")###dt_res_hz_auto");
    const bool is_auto = (!current_mode || g_state.fullscreen_refresh_mhz == 0u);
    select_mode(auto_label, is_auto, current_mode ? active_size : Size{}, 0u, true);

    int count = 0;
    DisplayMode** modes = (display && active_size.valid())
        ? load_sdl<SdlGetFullscreenModesFn>(g_slot_get_fullscreen_modes)(display, &count)
        : nullptr;
    uint32_t rates[32]{};
    uint32_t rate_count = 0u;
    for (int i = 0; modes && i < count && rate_count < 32u; ++i) {
        if (modes[i]->pixels() != active_size)
            continue;
        const uint32_t mhz = mode_refresh_mhz(modes[i]);
        if (mhz == 0u)
            continue;
        bool seen = false;
        for (uint32_t j = 0u; j < rate_count; ++j) {
            if (refresh_rates_equivalent(rates[j], mhz)) {
                seen = true;
                break;
            }
        }
        if (!seen)
            rates[rate_count++] = mhz;
    }
    if (modes)
        load_sdl<SdlFreeFn>(g_slot_free)(modes);

    // Sort descending (highest refresh rates first).
    for (uint32_t i = 0u; i < rate_count; ++i) {
        for (uint32_t j = i + 1u; j < rate_count; ++j) {
            if (rates[j] > rates[i]) {
                const uint32_t tmp = rates[i];
                rates[i] = rates[j];
                rates[j] = tmp;
            }
        }
    }

    for (uint32_t i = 0u; i < rate_count; ++i) {
        char label[32];
        format_refresh_rate(label, rates[i]);
        const bool selected = !is_auto && current_mhz > 0u && refresh_rates_equivalent(current_mhz, rates[i]);
        select_mode(label, selected, active_size, rates[i], true);
    }
    if (rate_count == 0u)
        g_ui_selectable(g_translate("No alternate refresh rates available"), false, selectable_disabled, {});
}

void windowed_choices(const Geometry& geometry, const char* preview) {
    bool current_offered = false;
    bool any_offered = false;
    for (const Size preset : kWindowedPresets) {
        const bool current = preset == geometry.pixels;
        if (!current && !fits(window_units(preset, geometry), geometry))
            continue;
        char label[32];
        format_size(label, preset);
        select_mode(label, current, preset, 0u, false);
        current_offered |= current;
        any_offered |= !current;
    }
    if (!current_offered)
        g_ui_selectable(preview, true, selectable_disabled, {});
    if (!any_offered)
        g_ui_selectable(g_translate("No other preset fits this display"), false, selectable_disabled, {});
}

void on_graphics_row(void* settings_ptr, float row_height, void*) {
    // Clear stale error hints whenever the Settings / MOD SETTINGS panel is reopened.
    if (g_state.ui_frame_tick - g_state.last_ui_seen_tick > 2u) {
        g_state.resize_failed = false;
        g_state.save_failed = false;
    }
    g_state.last_ui_seen_tick = g_state.ui_frame_tick;

    const auto* settings_bytes = static_cast<const uint8_t*>(settings_ptr);
    Window* const window = g_state.window;
    const auto flags = window ? load_sdl<SdlGetWindowFlagsFn>(g_slot_get_window_flags)(window) : 0;
    const bool settings_fs = settings_bytes && (settings_bytes[g_settings_fullscreen_offset] != 0);
    const bool fullscreen = settings_fs || (flags & fullscreen_flag);
    const bool maximized = (flags & maximized_flag) != 0;
    const Geometry geometry = window && (fullscreen || !maximized) ? window_geometry(window) : Geometry{};
    const DisplayMode* current_mode = fullscreen && window
        ? load_sdl<SdlGetFullscreenModeFn>(g_slot_get_fullscreen_mode)(window) : nullptr;
    const DisplayMode* desktop_mode = fullscreen && geometry.display
        ? load_sdl<SdlGetDesktopModeFn>(g_slot_get_desktop_mode)(geometry.display) : nullptr;
    char label[32];
    const char* preview;
    const char* hint = nullptr;
    if (fullscreen && !current_mode) {
        preview = g_translate("Desktop (Fullscreen)");
    } else if (maximized && !fullscreen) {
        preview = g_translate("Maximized");
        hint = g_translate("Restore the window to choose a size");
    } else if (!geometry.pixels.valid()) {
        preview = g_translate("Unavailable");
        hint = g_translate("Window size is unavailable");
    } else {
        format_size(label, geometry.pixels);
        preview = label;
    }

    Point origin = g_ui_cursor();
    const float width = g_ui_available().x;
    const float combo_width = width * 0.56f;
    g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, g_translate("Resolution"), 0, 0);
    g_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
    g_ui_set_item_width(combo_width);
    if (g_ui_begin_combo("##DirtTownResolution", preview, combo_height_regular)) {
        if (hint) {
            g_ui_selectable(hint, false, selectable_disabled, {});
        } else if (fullscreen) {
            fullscreen_choices(geometry.display, current_mode);
        } else {
            windowed_choices(geometry, preview);
        }
        if (g_state.resize_failed) {
            g_ui_selectable(g_translate("Could not apply that resolution"), false, selectable_disabled, {});
        } else if (fullscreen && g_state.save_failed) {
            g_ui_selectable(g_translate("Could not save the fullscreen resolution"), false, selectable_disabled, {});
        }
        g_ui_end_combo();
    }
    origin.y += row_height;
    g_ui_set_cursor(origin);

    // Row 2 (Fullscreen): Refresh Rate selector for the active fullscreen resolution.
    if (fullscreen && !hint && geometry.display) {
        const Size active_size = current_mode
            ? current_mode->pixels()
            : (desktop_mode ? desktop_mode->pixels() : geometry.pixels);
        char hz_preview[48]{};
        const uint32_t active_mhz = current_mode
            ? mode_refresh_mhz(current_mode)
            : mode_refresh_mhz(desktop_mode);
        if (!current_mode || g_state.fullscreen_refresh_mhz == 0u) {
            copy_str(hz_preview, sizeof(hz_preview), "Auto");
            if (active_mhz > 0u) {
                char hz[32];
                format_refresh_rate(hz, active_mhz);
                append_str(hz_preview, sizeof(hz_preview), " (");
                append_str(hz_preview, sizeof(hz_preview), hz);
                append_str(hz_preview, sizeof(hz_preview), ")");
            }
        } else {
            char hz[32];
            format_refresh_rate(hz, active_mhz);
            copy_str(hz_preview, sizeof(hz_preview), hz);
        }
        g_ui_draw_label(2, {origin.x, origin.y + row_height * 0.15f}, g_translate("Refresh Rate"), 0, 0);
        g_ui_set_cursor({origin.x + width - combo_width, origin.y + row_height * 0.09f});
        g_ui_set_item_width(combo_width);
        if (g_ui_begin_combo("##DirtTownRefreshRate", hz_preview, combo_height_regular)) {
            fullscreen_refresh_choices(geometry.display, active_size, current_mode, desktop_mode);
            g_ui_end_combo();
        }
        origin.y += row_height;
        g_ui_set_cursor(origin);
    }
}

void on_mod_settings_section(float row_height, void* user_data) {
    on_graphics_row(nullptr, row_height, user_data);
}

} // namespace

extern "C" Settings* WIN_ABI dt_resolution_settings(Window* window) {
    Settings* settings = reinterpret_cast<StockSettingsFn>(g_stock_settings)();
    auto& state = g_state;
    ++state.ui_frame_tick;
    if (state.window != window) {
        const uint32_t tick = state.ui_frame_tick;
        state = {};
        state.window = window;
        state.ui_frame_tick = tick;
        const FullscreenPref pref = load_fullscreen_pref();
        state.fullscreen_size = pref.size;
        state.fullscreen_refresh_mhz = pref.refresh_mhz;
    }
    if (!window)
        return settings;
    const bool fullscreen = (load_sdl<SdlGetWindowFlagsFn>(g_slot_get_window_flags)(window) & fullscreen_flag) != 0;
    const unsigned window_display = load_sdl<SdlDisplayForWindowFn>(g_slot_display_for_window)(window);
    const unsigned display = fullscreen ? window_display : 0u;

    // Clear stale error banners when switching Fullscreen <-> Windowed or moving monitors.
    if (fullscreen != state.last_fullscreen || window_display != state.last_display) {
        state.resize_failed = false;
        state.save_failed = false;
        state.last_fullscreen = fullscreen;
        state.last_display = window_display;
    }

    if (state.has_pending) {
        state.resize_failed = fullscreen != state.pending_fullscreen
            || !(fullscreen
                     ? resize_fullscreen(window, display, state.pending, state.pending_refresh_mhz)
                     : resize_window(window, state.pending));
        state.save_failed = false;
        if (fullscreen && !state.resize_failed) {
            state.fullscreen_size = state.pending;
            state.fullscreen_refresh_mhz = state.pending.valid() ? state.pending_refresh_mhz : 0u;
            state.save_failed = !save_fullscreen_pref(state.fullscreen_size, state.fullscreen_refresh_mhz);
        }
        state.has_pending = false;
    } else if (display && state.attempted_display != display && state.fullscreen_size.valid()) {
        const DisplayMode* current = load_sdl<SdlGetFullscreenModeFn>(g_slot_get_fullscreen_mode)(window);
        const bool hz_mismatch = state.fullscreen_refresh_mhz > 0u
            && (!current || !refresh_rates_equivalent(mode_refresh_mhz(current), state.fullscreen_refresh_mhz));
        state.resize_failed = (!current || current->pixels() != state.fullscreen_size || hz_mismatch)
            && !resize_fullscreen(window, display, state.fullscreen_size, state.fullscreen_refresh_mhz);
    }
    state.attempted_display = display;
    return settings;
}

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || api->struct_size < offsetof(DtHostApi, register_graphics_row) + sizeof(api->register_graphics_row))
        return DT_MOD_ERR_INVALID_ARG;
    const ResolutionBuildTable* tbl = nullptr;
    const bool has_sha = api->exe_sha256 && *api->exe_sha256;
    if (has_sha && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        tbl = &kBuild27700264;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        tbl = &kBuild27634278;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        tbl = &kBuild27601761;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        tbl = &kBuild27535554;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        tbl = &kBuild27489676;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        tbl = &kBuild27427751;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        tbl = &kBuild27397682;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        tbl = &kBuild27366926;
    } else if (has_sha && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        tbl = &kBuild27314317;
    } else if ((has_sha && str_eq(api->exe_sha256, kBuild27290801Sha))
        || (!has_sha && api->build_id && str_eq(api->build_id, "27290801"))) {
        tbl = &kBuild27290801;
    } else if ((has_sha && str_eq(api->exe_sha256, kBuild27267753Sha))
        || (!has_sha && api->build_id && str_eq(api->build_id, "27267753"))) {
        tbl = &kBuild27267753;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        api->log(DT_LOG_WARN, "resolution-picker", "Unsupported Dirt Town build (requires Steam build 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, or 27140130); skipping");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    g_settings_fullscreen_offset = tbl->settings_fullscreen_offset;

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

    const uint32_t sd = tbl->sdl_slot_delta;
    g_slot_get_window_pos = static_cast<void* const*>(api->resolve_rva(0x1AE60B0u + sd));
    g_slot_get_window_size = static_cast<void* const*>(api->resolve_rva(0x1AE60D0u + sd));
    g_slot_get_pixel_size = static_cast<void* const*>(api->resolve_rva(0x1AE60D8u + sd));
    g_slot_get_window_flags = static_cast<void* const*>(api->resolve_rva(0x1AE6038u + sd));
    g_slot_display_for_window = static_cast<void* const*>(api->resolve_rva(0x1AE5850u + sd));
    g_slot_get_usable_bounds = static_cast<void* const*>(api->resolve_rva(0x1AE5868u + sd));
    g_slot_get_window_borders = static_cast<void* const*>(api->resolve_rva(0x1AE6028u + sd));
    g_slot_set_window_size = static_cast<void* const*>(api->resolve_rva(0x1AE6B40u + sd));
    g_slot_set_window_pos = static_cast<void* const*>(api->resolve_rva(0x1AE6B20u + sd));
    g_slot_sync_window = static_cast<void* const*>(api->resolve_rva(0x1AE6C50u + sd));
    g_slot_get_desktop_mode = static_cast<void* const*>(api->resolve_rva(0x1AE5820u + sd));
    g_slot_get_fullscreen_modes = static_cast<void* const*>(api->resolve_rva(0x1AE58A8u + sd));
    g_slot_get_fullscreen_mode = static_cast<void* const*>(api->resolve_rva(0x1AE6050u + sd));
    g_slot_set_fullscreen_mode = static_cast<void* const*>(api->resolve_rva(0x1AE6AC8u + sd));
    g_slot_free = static_cast<void* const*>(api->resolve_rva(0x1AE6FC0u + sd));
    g_slot_load_file = static_cast<void* const*>(api->resolve_rva(0x1AE62B8u + sd));
    g_slot_save_file = static_cast<void* const*>(api->resolve_rva(0x1AE7458u + sd));
    g_slot_rename_path = static_cast<void* const*>(api->resolve_rva(0x1AE6630u + sd));

    uint32_t rc = api->hook_call(
        tbl->settings_call_site,
        tbl->settings_call_target,
        reinterpret_cast<void*>(&dt_resolution_settings_hook),
        &g_stock_settings
    );
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "resolution-picker", "Failed to hook settings window capture site");
        return rc;
    }

    rc = api->register_graphics_row(&on_graphics_row, nullptr);
    if (rc != DT_MOD_OK) {
        api->log(DT_LOG_ERROR, "resolution-picker", "Failed to register Resolution row in Settings -> Graphics");
        return rc;
    }
    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("DISPLAY", &on_mod_settings_section, nullptr);
    }

    api->log(DT_LOG_INFO, "resolution-picker", "Dirt Town Resolution Picker plugin initialized");
    return DT_MOD_OK;
}
