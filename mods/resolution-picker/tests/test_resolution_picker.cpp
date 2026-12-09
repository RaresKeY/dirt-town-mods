// Host ASan+UBSan deterministic unit tests for mods/resolution-picker/.
#include "resolution_logic.h"

#include <cassert>
#include <cstdio>
#include <cstring>

using namespace dt_res;

static void test_presets_and_minimum_size() {
    assert(meets_minimum_size({960, 540}));
    assert(meets_minimum_size({540, 960}));
    assert(meets_minimum_size({1080, 1920}));
    assert(!meets_minimum_size({640, 480}));
    assert(!meets_minimum_size({800, 600}));

    auto has_preset = [](Size want) {
        for (const Size s : kWindowedPresets) {
            if (s == want)
                return true;
        }
        return false;
    };
    assert(has_preset({1600, 1200}));
    assert(has_preset({1680, 1050}));
    assert(has_preset({3840, 1600}));
    assert(has_preset({5120, 1440}));
    assert(has_preset({5120, 2160}));
    assert(has_preset({5120, 2880}));
    assert(has_preset({1080, 1920}));
    assert(has_preset({1440, 2560}));
}

static void test_refresh_rate_matching_and_formatting() {
    DisplayMode m60{1, 0, {2560, 1440}, 1.0f, 60.0f, 60, 1, nullptr};
    DisplayMode m5994{1, 0, {2560, 1440}, 1.0f, 59.94f, 60000, 1001, nullptr};
    DisplayMode m144{1, 0, {2560, 1440}, 1.0f, 144.0f, 144, 1, nullptr};
    DisplayMode m240{1, 0, {2560, 1440}, 1.0f, 240.0f, 240, 1, nullptr};
    DisplayMode* modes[] = {&m60, &m5994, &m144, &m240, nullptr};

    assert(mode_refresh_mhz(&m60) == 60000u);
    assert(mode_refresh_mhz(&m5994) == 59940u);
    assert(mode_refresh_mhz(&m144) == 144000u);

    // Explicit refresh rate selection beats desktop Hz.
    assert(matching_mode(modes, {2560, 1440}, 144000u, &m60) == &m144);
    assert(matching_mode(modes, {2560, 1440}, 240000u, &m60) == &m240);
    assert(matching_mode(modes, {2560, 1440}, 59940u, &m60) == &m5994);
    // Auto (0 mHz) follows desktop Hz.
    assert(matching_mode(modes, {2560, 1440}, 0u, &m144) == &m144);
    // Auto without desktop falls back to highest Hz.
    assert(matching_mode(modes, {2560, 1440}, 0u, nullptr) == &m240);

    char buf[32]{};
    format_refresh_rate(buf, 60000u);
    assert(std::strcmp(buf, "60 Hz") == 0);
    format_refresh_rate(buf, 59940u);
    assert(std::strcmp(buf, "59.94 Hz") == 0);
    format_refresh_rate(buf, 144000u);
    assert(std::strcmp(buf, "144 Hz") == 0);
    format_refresh_rate(buf, 0u);
    assert(std::strcmp(buf, "Auto") == 0);
}

static void test_persistence_and_bounds_fallback() {
    // V1 backwards-compatibility (12 bytes -> refresh_mhz == 0).
    SavedFullscreenV1 v1{kSizeFileVersionV1, {3440, 1440}};
    FullscreenPref pref{};
    assert(parse_saved_fullscreen(&v1, sizeof(v1), pref));
    assert((pref.size == Size{3440, 1440} && pref.refresh_mhz == 0u));

    // V2 with explicit refresh rate.
    SavedFullscreenV2 v2{kSizeFileVersionV2, {2560, 1440}, 165000u};
    assert(parse_saved_fullscreen(&v2, sizeof(v2), pref));
    assert((pref.size == Size{2560, 1440} && pref.refresh_mhz == 165000u));

    // Reject corrupt version/size.
    SavedFullscreenV2 bad{99u, {2560, 1440}, 60000u};
    assert(!parse_saved_fullscreen(&bad, sizeof(bad), pref));

    // Available bounds fallback: usable -> desktop -> current window.
    DisplayMode desk{1, 0, {2560, 1440}, 1.0f, 144.0f, 144, 1, nullptr};
    assert((resolve_available_size(true, {2560, 1400}, &desk, {1280, 720}, 8, 8, 32, 8) == Size{2544, 1360}));
    assert((resolve_available_size(false, {}, &desk, {1280, 720}, 8, 8, 32, 8) == Size{2544, 1400}));
    assert((resolve_available_size(false, {}, nullptr, {1280, 720}, 8, 8, 32, 8) == Size{1280, 720}));
}

int main() {
    test_presets_and_minimum_size();
    test_refresh_rate_matching_and_formatting();
    test_persistence_and_bounds_fallback();
    std::printf("ALL RESOLUTION PICKER UNIT TESTS PASSED!\n");
    return 0;
}
