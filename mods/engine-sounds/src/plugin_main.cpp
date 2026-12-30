/* Dirt Town Engine Sounds Mod — Standalone Native Runtime Plugin (engine_sounds.dll)
 *
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 * Supports Steam App 5275590 Builds 27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849, and 27140130.
 *
 * Capabilities:
 *   1. Loads 12 original clean-room 48 kHz mono PCM16 engine WAV banks (204 WAVs + 5 shared
 *      wheeled/tracked undercarriage WAVs) from assets/audio/ backing 13 calibrated built-in
 *      profiles (including 4-speed wheeled tractor, 6-speed dirtbike, motocross 450 & V8 dozer).
 *   2. Runs a 40-voice polyphonic stereo 3D engine synthesizer (CVT / PowershiftAuto / HydrostaticGovernor)
 *      with equal-power panning, bounded Doppler (+/- 12%), and click-free mute over an independent
 *      stereo SDL3 AudioStream (zero CRT, zero audio-thread allocs).
 *   3. Publishes versioned C service "dt.engine_sounds" v1 via DtHostApi::register_service so
 *      vehicle-framework and custom vehicle mods (Buggy, Skidsteer, Helicopter) attach live engines.
 *   4. Optional stock vehicle audio integration (Custom Only / Blend / Replace Stock) on each supported
 *      build, controlled live in MOD SETTINGS and saved to settings.engine_sounds.toml.
 */

#include "bank_worker.h"
#include "dt_engine_sounds_api.h"
#include "dt_mod_api.h"
#include "dt_paper_button.h"
#include "engine_settings.h"
#include "engine_voice_pool.h"
#include "stock_fallback.h"
#include "stock_diagnostics.h"

#include <stddef.h>
#include <stdint.h>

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

} // extern "C"

namespace {

using dt_eng_mod::append_u32;
using dt_eng_mod::cstr_append;
using dt_eng_mod::SettingsField;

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
constexpr char kLogTag[] = "engine-sounds";
constexpr char kConfigFile[] = "/settings.engine_sounds.toml";

constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kFileShareRead = 0x00000001u;
constexpr uint32_t kOpenExisting = 3u;
constexpr uint32_t kFileAttrNormal = 0x80u;
constexpr uint32_t kMemCommitReserve = 0x3000u;
constexpr uint32_t kPageReadWrite = 0x04u;
constexpr uint32_t kMemRelease = 0x8000u;

struct EngineSoundsBuildTable {
    uint32_t update_camera_site;
    uint32_t update_camera_target;
    uint32_t scene_post_site;
    uint32_t scene_post_target;
    uint32_t audio_set_cb_site;      /* Optional: 0 if not hooked on build */
    uint32_t audio_set_cb_target;
    uint32_t audio_mix_block_site;   /* Optional: inside audio_obj+off_audio_mutex */
    uint32_t audio_mix_block_target;
    uint32_t sample_engine_target;   /* Stock SampleEngine(AudioManager*, AudioVoice*) */
    uint32_t sample_engine_sites[3]; /* All 3 SampleEngine call sites inside MixBlock */
    uint32_t audio_mutex_lock;       /* Optional: 0 if unavailable */
    uint32_t audio_mutex_unlock;
    uint32_t settings_dir;
    uint32_t get_settings;
    uint32_t off_settings_volume;
    uint32_t menu_open_flag;
    int32_t sdl_thunk_delta;
    uint32_t sdl_slot_delta;
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t ui_same_line;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_font_size;
    uint32_t off_audio_muted;
    uint32_t off_audio_mutex;
    uint32_t off_audio_voices;
    uint32_t voice_stride;
    uint32_t off_audio_any_in_cab;
    uint32_t off_audio_cab_voice_idx;
    uint32_t off_voice_aim_l;
    uint32_t off_voice_aim_r;
    uint32_t off_voice_rpm;
    uint32_t off_voice_load;
    uint32_t off_voice_starter;
    uint32_t off_voice_rpm_target;
    uint32_t off_voice_idle_rpm;
    uint32_t off_voice_cab_res_a;
    uint32_t off_voice_cab_res_b;
    bool vec_size_abi;
};

constexpr EngineSoundsBuildTable kBuild27700264 = {
    0x922F74u, 0x907090u,
    0xBFEAC1u, 0xBF69D0u,
    0xB1767Eu, 0x130D980u,
    0xAFF813u, 0xAFB340u,
    0xAE8110u, {0xAFCAF8u, 0xAFCD85u, 0xAFD0EAu},
    0x18A6650u, 0x18A6880u,
    0x7E56E0u, 0xABDBB0u, 0x14u, 0x1B5AD30u,
    -0x51440, 0x665C0u,
    0x120DEA0u, 0x1246060u, 0x171DFC0u,
    0x171E090u, 0x171E0B0u, 0x1718CB0u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1BA0u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1ABCu, 0x1AC0u,
    true,
};

constexpr EngineSoundsBuildTable kBuild27634278 = {
    0x95AA07u, 0x92B620u,
    0xC676B8u, 0xC4FCB0u,
    0xB7FB17u, 0x13E8160u,
    0xB5FC93u, 0xB5B910u,
    0xB49B50u, {0xB5D080u, 0xB5D2F7u, 0xB5D692u},
    0x1980DF0u, 0x1981020u,
    0x7E7BE0u, 0xB2E100u, 0x14u, 0x1CC7330u,
    0x893A0, 0x1D2B80u,
    0x12E5540u, 0x13202F0u, 0x17F8780u,
    0x17F8850u, 0x17F8870u, 0x17F3470u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B60u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A7Cu, 0x1A80u,
    true,
};

constexpr EngineSoundsBuildTable kBuild27601761 = {
    0x952F17u, 0x9237E0u,
    0xC61948u, 0xC4A070u,
    0xB78E17u, 0x13C6120u,
    0xB59183u, 0xB54E00u,
    0xB43020u, {0xB56570u, 0xB567E7u, 0xB56B82u},
    0x195EDB0u, 0x195EFE0u,
    0x7E0120u, 0xB27680u, 0x14u, 0x1CA2330u,
    0x67360, 0x1ADB60u,
    0x12C3500u, 0x12FE2B0u, 0x17D6740u,
    0x17D6810u, 0x17D6830u, 0x17D1430u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B60u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A7Cu, 0x1A80u,
    true,
};

constexpr EngineSoundsBuildTable kBuild27535554 = {
    0x973FA7u, 0x946BB0u,
    0xCBAA98u, 0xCA4230u,
    0xBD2DDFu, 0x1438DA0u,
    0xBB1763u, 0xBAD3E0u,
    0xB99F30u, {0xBAEB50u, 0xBAEDC7u, 0xBAF162u},
    0x19D1A30u, 0x19D1C60u,
    0x7FF580u, 0xB83820u, 0x14u, 0x1D296B0u,
    0xD9FE0, 0x234FA0u,
    0x133C440u, 0x137AAF0u, 0x18493C0u,
    0x1849490u, 0x18494B0u, 0x18440B0u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B60u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A7Cu, 0x1A80u,
    true,
};

constexpr EngineSoundsBuildTable kBuild27489676 = {
    0x98E077u, 0x95B020u,
    0xCE3BC2u, 0xCC9530u,
    0xBF8064u, 0x1498C20u,
    0xBC1913u, 0xBBD290u,
    0xBBA9D0u, {0xBBEBE8u, 0xBBEE5Fu, 0xBBF1FAu},
    0x1A318B0u, 0x1A31AE0u,
    0x7F6630u, 0xBA34C0u, 0x14u, 0x1D286B0u,
    0x139E60, 0x233F80u,
    0x139AE40u, 0x13DB330u, 0x18A9240u,
    0x18A9310u, 0x18A9330u, 0x18A3F30u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27427751 = {
    0x983917u, 0x9501A0u,
    0xCD949Cu, 0xCBEE70u,
    0xBED9A4u, 0x1482FE0u,
    0xBB6F73u, 0xBB2900u,
    0xBB0050u, {0xBB4248u, 0xBB44BFu, 0xBB485Au},
    0x1A1B4F0u, 0x1A1B720u,
    0x7EC4B0u, 0xB98BA0u, 0x14u, 0x1D11670u,
    0x124220, 0x21CF80u,
    0x1385200u, 0x13C56F0u, 0x1892E80u,
    0x1892F50u, 0x1892F70u, 0x188DB70u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27397682 = {
    0x975497u, 0x9425C0u,
    0xCC9B5Cu, 0xCAF530u,
    0xBDDFE4u, 0x14616E0u,
    0xBA7893u, 0xBA3210u,
    0xBA0950u, {0xBA4B68u, 0xBA4DDFu, 0xBA517Au},
    0x19F9BF0u, 0x19F9E20u,
    0x7DEC70u, 0xB89460u, 0x14u, 0x1CEE5B0u,
    0x102920, 0x1F9EC0u,
    0x136B780u, 0x13A40F0u, 0x1871580u,
    0x1871650u, 0x1871670u, 0x186C270u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27366926 = {
    0x911B58u, 0x8F2980u,
    0xC61804u, 0xC470B0u,
    0xB77D24u, 0x13C03A0u,
    0xB41613u, 0xB3CF90u,
    0xB3A6D0u, {0xB3E8E8u, 0xB3EB5Fu, 0xB3EEFAu},
    0x19587B0u, 0x19589E0u,
    0x794E30u, 0xB23860u, 0x14u, 0x1C39530u,
    0x615E0, 0x144E80u,
    0x12DE280u, 0x1303770u, 0x17D0140u,
    0x17D0210u, 0x17D0230u, 0x17CAE30u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27314317 = {
    0x8BA428u, 0x8A2720u,
    0xC05CC4u, 0xBEB570u,
    0xB24324u, 0x1359160u,
    0xAED053u, 0xAE89D0u,
    0xAE6110u, {0xAEA328u, 0xAEA59Fu, 0xAEA93Au},
    0x18F14F0u, 0x18F1720u,
    0x7468F0u, 0xACF400u, 0x14u, 0x1BCF430u,
    -0x5C60, 0xDADE0u,
    0x1276800u, 0x129C030u, 0x1768F00u,
    0x1768FD0u, 0x1768FF0u, 0x1763BF0u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27290801 = {
    0x8A2628u, 0x88A920u,
    0xBEDE84u, 0xBD3730u,
    0xB0C4E4u, 0x134A860u,
    0xAD5213u, 0xAD0B90u,
    0xACE2D0u, {0xAD24E8u, 0xAD275Fu, 0xAD2AFAu},
    0x18E2BF0u, 0x18E2E20u,
    0x72F7B0u, 0xAB75C0u, 0x14u, 0x1BBF470u,
    -0x14560, 0xCAE20u,
    0x1267F00u, 0x128D730u, 0x175A600u,
    0x175A6D0u, 0x175A6F0u, 0x17552F0u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B20u,
    0xEFCCu, 0xEFD0u,
    0x6Cu, 0x78u, 0x80u, 0x8Cu, 0xFCu, 0x84u, 0x2B0u,
    0x1A3Cu, 0x1A40u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27267753 = {
    0x869676u, 0x8517E0u,
    0xBB3EC4u, 0xB997B0u,
    0xAD24A4u, 0x130B2E0u,
    0xA9BB63u, 0xA974E0u,
    0xA94C50u, {0xA98E38u, 0xA990AFu, 0xA9944Au},
    0x18A3670u, 0x18A38A0u,
    0x6F6870u, 0xA7DF40u, 0x14u, 0x1B7F450u,
    -0x53AE0, 0x8AE20u,
    0x1225B40u, 0x124CF30u, 0x171B080u,
    0x171B150u, 0x171B170u, 0x1715D70u,
    0x1AD0u, 0x1AF0u, 0x1B78u, 0x1B00u,
    0xEFCCu, 0xEFD0u,
    0x54u, 0x60u, 0x68u, 0x74u, 0xE4u, 0x6Cu, 0x298u,
    0x1A1Cu, 0x1A20u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27184849 = {
    0x7C9336u, 0x7A1160u,
    0xC2B051u, 0xC11570u,
    0xA9E786u, 0x13D1FC0u,
    0xA5C083u, 0xA58ED0u,
    0xA53A40u, {0xA5A358u, 0xA5A920u, 0xA5AABBu},
    0x18D40C0u, 0x18D42F0u,
    0x647610u, 0xA22CB0u, 0x14u, 0x1B6AFF0u,
    0x73200, 0x780E0u,
    0x12DDBA0u, 0x1308B90u, 0x17E1D00u,
    0x17E1DD0u, 0x17E1DF0u, 0x17DC9F0u,
    0x1A98u, 0x1AB8u, 0x1B40u, 0x1AE0u,
    0xEF0Cu, 0xEF10u,
    0x40u, 0x4Cu, 0x54u, 0x60u, 0xD0u, 0x58u, 0x270u,
    0x19FCu, 0x1A00u,
    false,
};

constexpr EngineSoundsBuildTable kBuild27140130 = {
    0x797EE4u, 0x7726A0u,
    0xBE46F7u, 0xBCBC90u,
    0xA61D06u, 0x135EDC0u,
    0xA1F6C3u, 0xA1C510u,
    0xA17080u, {0xA1D998u, 0xA1DF60u, 0xA1E0FBu},
    0x1860D40u, 0x1860F70u,
    0x617550u, 0x9E6C90u, 0x0Cu, 0x1AF2E90u,
    0, 0x0u,
    0x126B6E0u, 0x1296150u, 0x176E9C0u,
    0x176EA90u, 0x176EAB0u, 0x17696B0u,
    0x1A98u, 0x1AB8u, 0x1B40u, 0x1AE0u,
    0xEF0Cu, 0xEF10u,
    0x40u, 0x4Cu, 0x54u, 0x60u, 0xD0u, 0x58u, 0x270u,
    0x19FCu, 0x1A00u,
    false,
};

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

struct StockPath {
    const char* data;
    size_t length;
};

struct SdlAudioSpec {
    uint32_t format;
    int32_t channels;
    int32_t freq;
};

struct UiVec2 {
    float x;
    float y;
};

using UpdateCameraFn = void (WIN_ABI *)(void*, void*, DtCamera*, void*, float, void*, uint8_t);
using ScenePostFn = void (WIN_ABI *)(void*, void*, void*);
using DestroyGpuDevFn = void (WIN_ABI *)(void*);
using AudioSetGetCbFn = bool (WIN_ABI *)(void*, void*, void*);
using AudioMixBlockFn = float (WIN_ABI *)(void*, int);
using SampleEngineFn = float (WIN_ABI *)(void*, void*);
using AudioMutexLockFn = int (WIN_ABI *)(void*);
using AudioMutexUnlockFn = void (WIN_ABI *)(void*);
using SettingsDirFn = const StockPath* (WIN_ABI *)();
using GetSettingsFn = const void* (WIN_ABI *)();
using SdlPollEventFn = bool (WIN_ABI *)(void*);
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
using UiDrawLabelFn = void (WIN_ABI *)(int, UiVec2, const char*, float, int);
using UiSameLineFn = void (WIN_ABI *)(float, float);
using UiCursorFn = UiVec2 (WIN_ABI *)();
using UiSetCursorFn = void (WIN_ABI *)(const UiVec2&);
using UiFontSizeFn = float (WIN_ABI *)();

const DtHostApi* g_api = nullptr;
const EngineSoundsBuildTable* g_build = &kBuild27184849;

void* g_orig_update_camera = nullptr;
void* g_orig_scene_post = nullptr;
void* g_orig_destroy_gpu = nullptr;
void* g_orig_poll_event = nullptr;
void* g_orig_audio_set_cb = nullptr;
void* g_orig_audio_mix_block = nullptr;
void* g_orig_sample_engine = nullptr;

// Deferred post-camera audio pump state so listener_pos/yaw reflect the FINAL camera
// AFTER vehicle-framework (35), ridge10-glider (32), and qh400-helicopter (20) finish!
bool g_pending_audio_pump = false;
float g_pending_audio_dt = 1.0f / 60.0f;
bool g_has_fallback_cam = false;
float g_fallback_cam_pos[3] = {0.0f, 0.0f, 0.0f};
float g_fallback_cam_yaw = 0.0f;

// Stock audio bridge state (shared across main + SDL audio threads via atomics & the stock audio mutex)
void* g_stock_audio_obj = nullptr;
uint32_t g_audio_shutting_down = 0u;
uint32_t g_stock_mode_atomic = DT_ENG_STOCK_CUSTOM_ONLY;
AudioMutexLockFn g_audio_mutex_lock = nullptr;
AudioMutexUnlockFn g_audio_mutex_unlock = nullptr;

// Active MixBlock suppression state (only read/written while audio_obj+off_audio_mutex is held)
constexpr uint32_t kMaxScannedStockVoices = 256u;
uint8_t* g_mix_voices_base = nullptr;
size_t g_mix_voice_count = 0u;
uint8_t g_mix_voice_to_slot[kMaxScannedStockVoices]{};
dt_eng_fallback::StockReadinessTable g_stock_readiness{};
dt_eng_fallback::StockMixAttenuator g_mix_atten{};

// Resolved SDL3 & UI pointers
SdlOpenAudioStreamFn g_sdl_open_audio = nullptr;
SdlPutAudioDataFn g_sdl_put_audio = nullptr;
SdlResumeAudioFn g_sdl_resume_audio = nullptr;
SdlGetAudioQueuedFn g_sdl_get_queued = nullptr;
SdlClearAudioFn g_sdl_clear_audio = nullptr;
SdlDestroyAudioFn g_sdl_destroy_audio = nullptr;
SdlLoadFileFn* g_sdl_load_file_slot = nullptr;
SdlSaveFileFn* g_sdl_save_file_slot = nullptr;
SdlRenamePathFn* g_sdl_rename_path_slot = nullptr;
SdlFreeFn* g_sdl_free_slot = nullptr;
SettingsDirFn g_settings_dir = nullptr;
GetSettingsFn g_get_settings = nullptr;
const uint8_t* g_menu_open_flag = nullptr;
bool g_window_minimized = false;
UiDrawLabelFn g_ui_draw_label = nullptr;
DtPaperButton g_ui_paper_button;
UiSameLineFn g_ui_same_line = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiFontSizeFn g_ui_font_size = nullptr;

void* g_audio_stream = nullptr;
dt_eng_fallback::SdlOutputHealth g_output_health{};
dt_eng_fallback::BoundedLogGate g_output_log_gate{};
dt_eng_fallback::BoundedLogGate g_bank_log_gate{};
uint32_t g_worker_log_seq = 0u;
bool g_logged_loader_delay = false;
dt_eng_mod::SettingsFile g_config_file;
bool g_diagnostics_logging = false;
dt_eng_diag::HealthLogGate g_health_log_gate{};
dt_eng_diag::ReplaceLossLog g_replace_loss{};
dt_eng_diag::StockSnapshot g_stock_snapshot{};
char g_health_log[768]{};
void* g_last_world = nullptr;

// Persistent background WAV bank loader worker (spawned lazily on first bank demand; joined on DestroyGPUDevice)
dt_eng_mod::BankWorker g_bank_worker;

// Large state kept in .bss (Win64 stack frames must stay < 3584 B)
dt_eng_mod::EngineVoicePool g_pool{};
int16_t g_pump_pcm[2048]{}; // 1024 stereo frames (4096 bytes)
char g_path_tmp0[512]{};
char g_config_path[512]{};
char16_t g_wpath_tmp[512]{};
char g_toml_tmp[dt_eng_mod::kSettingsTomlCapacity]{};
char g_ui_label_buf[192]{};
char g_main_log[256]{};
// Worker-private path/log scratch buffers (never touched by main thread while worker is active)
char g_worker_dir[512]{};
char g_worker_path[512]{};
char16_t g_worker_wpath[512]{};
char g_worker_log[320]{};

constexpr uint32_t kMaxOwnedAllocs = 384u;
void* g_owned_allocs[kMaxOwnedAllocs]{};
uint32_t g_owned_alloc_count = 0u;

constexpr uint32_t kMaxStockMirrors = 32u;
struct StockMirrorSnap {
    uintptr_t key;
    const char* prof_id;
    float rpm;
    float load;
    float atten;
    float pan_sin;
    uint8_t in_cab;
    uint8_t running;
    bool starting;
    bool slow_stop;
};
StockMirrorSnap g_mirror_snaps[kMaxStockMirrors]{};
int32_t g_mirror_snap_slot[kMaxStockMirrors]{};
uintptr_t g_stock_mirror_keys[kMaxStockMirrors]{};
const char* g_stock_mirror_prof[kMaxStockMirrors]{};
uint32_t g_stock_mirror_handles[kMaxStockMirrors]{};
uint32_t g_stock_mirror_seen_frame[kMaxStockMirrors]{};
uint8_t g_stock_mirror_prev_running[kMaxStockMirrors]{};
uint32_t g_frame_seq = 0u;

void rollback_owned_allocs(uint32_t target_count) {
    if (target_count > g_owned_alloc_count) return;
    for (uint32_t i = target_count; i < g_owned_alloc_count; ++i) {
        if (g_owned_allocs[i]) {
            VirtualFree(g_owned_allocs[i], 0, kMemRelease);
            g_owned_allocs[i] = nullptr;
        }
    }
    g_owned_alloc_count = target_count;
}

void release_owned_allocs() {
    rollback_owned_allocs(0u);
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

enum WavLoadErr : uint32_t {
    kWavOk          = 0u,
    kWavBadPath     = 1u,
    kWavAllocCap    = 2u,
    kWavOpenFailed  = 3u,
    kWavBadSize     = 4u,
    kWavAllocFailed = 5u,
    kWavReadFailed  = 6u,
    kWavParseFailed = 7u,
};

struct BankLoadDiag {
    uint32_t loaded_n = 0u;
    uint32_t open_err = 0u;
    uint32_t size_err = 0u;
    uint32_t alloc_err = 0u;
    uint32_t read_err = 0u;
    uint32_t parse_err = 0u;
    uint32_t path_err = 0u;
    bool aborted_shutdown = false;
};

void record_wav_err(BankLoadDiag& diag, WavLoadErr err) {
    switch (err) {
    case kWavOk:          ++diag.loaded_n; break;
    case kWavBadPath:     ++diag.path_err; break;
    case kWavOpenFailed:  ++diag.open_err; break;
    case kWavBadSize:     ++diag.size_err; break;
    case kWavAllocCap:
    case kWavAllocFailed: ++diag.alloc_err; break;
    case kWavReadFailed:  ++diag.read_err; break;
    case kWavParseFailed: ++diag.parse_err; break;
    }
}

WavLoadErr load_wav_file_worker(const char* path, dt_audio::WavClip& out_clip) {
    out_clip = dt_audio::WavClip{};
    if (!path || !path[0]) return kWavBadPath;
    if (g_owned_alloc_count >= kMaxOwnedAllocs) return kWavAllocCap;
    utf8_to_wide(path, g_worker_wpath, sizeof(g_worker_wpath) / sizeof(g_worker_wpath[0]));
    void* h = CreateFileW(g_worker_wpath, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(~uintptr_t{0})) return kWavOpenFailed;
    uint32_t hi = 0u;
    const uint32_t sz = GetFileSize(h, &hi);
    if (hi != 0u || sz < 44u || sz > 4u * 1024u * 1024u) {
        CloseHandle(h);
        return kWavBadSize;
    }
    auto* mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, sz, kMemCommitReserve, kPageReadWrite));
    if (!mem) {
        CloseHandle(h);
        return kWavAllocFailed;
    }
    uint32_t got = 0u;
    const int32_t ok = ReadFile(h, mem, sz, &got, nullptr);
    CloseHandle(h);
    if (!ok || got != sz) {
        VirtualFree(mem, 0, kMemRelease);
        return kWavReadFailed;
    }
    if (!dt_audio::parse_pcm16_wav(mem, sz, out_clip)) {
        VirtualFree(mem, 0, kMemRelease);
        return kWavParseFailed;
    }
    g_owned_allocs[g_owned_alloc_count++] = mem;
    return kWavOk;
}

bool load_bank_from_dir_worker(const char* dir_path, dt_eng_mod::EngineWavBank& out_bank, BankLoadDiag& out_diag) {
    out_bank = dt_eng_mod::EngineWavBank{};
    out_diag = BankLoadDiag{};
    if (!dir_path || !dir_path[0]) {
        out_diag.path_err = 17u;
        return false;
    }

    struct SlotSpec {
        const char* rel;
        dt_audio::WavClip* dst;
    };
    SlotSpec specs[17] = {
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

    const uint32_t alloc_mark = g_owned_alloc_count;
    for (int i = 0; i < 17; ++i) {
        if (g_pool.is_loader_shutting_down()) {
            rollback_owned_allocs(alloc_mark);
            out_bank = dt_eng_mod::EngineWavBank{};
            out_diag.aborted_shutdown = true;
            return false;
        }
        g_worker_path[0] = '\0';
        if (!cstr_append(g_worker_path, sizeof(g_worker_path), dir_path)
            || !cstr_append(g_worker_path, sizeof(g_worker_path), specs[i].rel)) {
            ++out_diag.path_err;
            continue;
        }
        record_wav_err(out_diag, load_wav_file_worker(g_worker_path, *specs[i].dst));
    }
    if (out_diag.loaded_n < 6u) {
        rollback_owned_allocs(alloc_mark);
        out_bank = dt_eng_mod::EngineWavBank{};
        return false;
    }
    out_bank.loaded = true;
    return true;
}

bool quick_check_bank_dir_main(const char* dir_path) {
    if (!dir_path || !dir_path[0]) return false;
    g_path_tmp0[0] = '\0';
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), dir_path);
    cstr_append(g_path_tmp0, sizeof(g_path_tmp0), "\\engine_idle_ext.wav");
    utf8_to_wide(g_path_tmp0, g_wpath_tmp, sizeof(g_wpath_tmp) / sizeof(g_wpath_tmp[0]));
    void* h = CreateFileW(g_wpath_tmp, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == reinterpret_cast<void*>(~uintptr_t{0})) return false;
    CloseHandle(h);
    return true;
}

bool g_worker_undercarriage_attempted = false;

void load_undercarriage_library_worker() {
    if (g_worker_undercarriage_attempted || !g_api || !g_api->mod_dir) return;
    g_worker_undercarriage_attempted = true;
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
    BankLoadDiag udiag{};
    for (int i = 0; i < 5; ++i) {
        if (g_pool.is_loader_shutting_down()) return;
        g_worker_path[0] = '\0';
        if (!cstr_append(g_worker_path, sizeof(g_worker_path), g_api->mod_dir)
            || !cstr_append(g_worker_path, sizeof(g_worker_path), specs[i].rel)) {
            ++udiag.path_err;
            continue;
        }
        dt_audio::WavClip clip{};
        const WavLoadErr err = load_wav_file_worker(g_worker_path, clip);
        record_wav_err(udiag, err);
        if (err == kWavOk) {
            staged[static_cast<uint32_t>(specs[i].kind)] = clip;
        }
    }
    if (udiag.loaded_n > 0u) {
        g_pool.publish_undercarriage_clips_worker(staged);
    }
    if (g_api && g_api->log) {
        if (udiag.loaded_n == 0u) {
            if (g_bank_log_gate.allow_failure(0x100u, ++g_worker_log_seq)) {
                g_worker_log[0] = '\0';
                cstr_append(g_worker_log, sizeof(g_worker_log), "Failed to load shared undercarriage clips (0/5, open=");
                append_u32(g_worker_log, sizeof(g_worker_log), udiag.open_err);
                cstr_append(g_worker_log, sizeof(g_worker_log), " parse=");
                append_u32(g_worker_log, sizeof(g_worker_log), udiag.parse_err);
                cstr_append(g_worker_log, sizeof(g_worker_log), " read=");
                append_u32(g_worker_log, sizeof(g_worker_log), udiag.read_err);
                cstr_append(g_worker_log, sizeof(g_worker_log), " alloc=");
                append_u32(g_worker_log, sizeof(g_worker_log), udiag.alloc_err);
                cstr_append(g_worker_log, sizeof(g_worker_log), " path=");
                append_u32(g_worker_log, sizeof(g_worker_log), udiag.path_err);
                cstr_append(g_worker_log, sizeof(g_worker_log), ")");
                g_api->log(DT_LOG_WARN, kLogTag, g_worker_log);
            }
        } else {
            g_worker_log[0] = '\0';
            cstr_append(g_worker_log, sizeof(g_worker_log), "Loaded shared undercarriage clips on demand: ");
            append_u32(g_worker_log, sizeof(g_worker_log), udiag.loaded_n);
            cstr_append(g_worker_log, sizeof(g_worker_log), "/5");
            g_api->log(DT_LOG_INFO, kLogTag, g_worker_log);
        }
    }
}

void process_single_bank_request(uint32_t owner_idx) {
    if (owner_idx >= dt_eng_mod::kMaxEngineProfiles) return;
    load_undercarriage_library_worker();
    auto& p = g_pool.profiles[owner_idx];
    if (!p.valid) {
        g_pool.publish_bank_load_result(owner_idx, false);
        return;
    }
    g_worker_dir[0] = '\0';
    bool path_ok = false;
    if (p.is_custom && p.bank_dir[0]) {
        path_ok = cstr_append(g_worker_dir, sizeof(g_worker_dir), p.bank_dir);
    } else if (g_api && g_api->mod_dir && g_api->mod_dir[0]) {
        const char* subdir = p.bank_dir[0] ? p.bank_dir : p.id;
        path_ok = cstr_append(g_worker_dir, sizeof(g_worker_dir), g_api->mod_dir)
               && cstr_append(g_worker_dir, sizeof(g_worker_dir), "\\assets\\audio\\")
               && cstr_append(g_worker_dir, sizeof(g_worker_dir), subdir);
    }
    BankLoadDiag diag{};
    const bool ok = path_ok && load_bank_from_dir_worker(g_worker_dir, p.bank, diag);
    if (!path_ok) diag.path_err = 17u;
    g_pool.publish_bank_load_result(owner_idx, ok);
    if (g_api && g_api->log && !diag.aborted_shutdown) {
        if (ok) {
            g_worker_log[0] = '\0';
            cstr_append(g_worker_log, sizeof(g_worker_log), "Loaded engine bank on demand: ");
            cstr_append(g_worker_log, sizeof(g_worker_log), p.id);
            cstr_append(g_worker_log, sizeof(g_worker_log), " (");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.loaded_n);
            cstr_append(g_worker_log, sizeof(g_worker_log), "/17 WAVs)");
            g_api->log(DT_LOG_INFO, kLogTag, g_worker_log);
        } else if (g_bank_log_gate.allow_failure(owner_idx + 1u, ++g_worker_log_seq)) {
            g_worker_log[0] = '\0';
            cstr_append(g_worker_log, sizeof(g_worker_log), "Failed to load engine bank '");
            cstr_append(g_worker_log, sizeof(g_worker_log), p.id);
            cstr_append(g_worker_log, sizeof(g_worker_log), "' (");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.loaded_n);
            cstr_append(g_worker_log, sizeof(g_worker_log), "/17 ok, open=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.open_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), " parse=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.parse_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), " size=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.size_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), " read=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.read_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), " alloc=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.alloc_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), " path=");
            append_u32(g_worker_log, sizeof(g_worker_log), diag.path_err);
            cstr_append(g_worker_log, sizeof(g_worker_log), "); preserving stock engine audio");
            g_api->log(DT_LOG_WARN, kLogTag, g_worker_log);
        }
    }
}

uint32_t __stdcall bank_loader_worker_proc(void*) {
    for (;;) {
        if (g_pool.is_loader_shutting_down()) break;
        const int32_t next_idx = g_pool.pop_next_bank_request();
        if (next_idx >= 0) {
            process_single_bank_request(static_cast<uint32_t>(next_idx));
            continue;
        }
        if (g_pool.is_loader_shutting_down()) break;
        if (g_bank_worker.event) {
            WaitForSingleObject(g_bank_worker.event, 0xFFFFFFFFu);
        } else {
            break;
        }
    }
    return 0u;
}

void service_pending_bank_requests() {
    if (g_pool.is_loader_shutting_down() || !g_pool.has_pending_bank_requests()) return;
    const auto result = g_bank_worker.poll(
        dt_control_settings::clock_ms(), true,
        [] { return CreateEventW(nullptr, 0, 0, nullptr); },
        [] { return CreateThread(nullptr, 0, &bank_loader_worker_proc, nullptr, 0u, nullptr); },
        CloseHandle, SetEvent);
    if (result == dt_eng_mod::BankWorkerPoll::StartFailed && !g_logged_loader_delay && g_api && g_api->log) {
        g_logged_loader_delay = true;
        g_api->log(DT_LOG_WARN, kLogTag, "WAV loader worker unavailable; keeping bank requests queued for retry");
    }
}

void shutdown_bank_loader_thread() {
    g_pool.request_loader_shutdown();
    if (g_bank_worker.event) SetEvent(g_bank_worker.event);
    if (g_bank_worker.thread) {
        WaitForSingleObject(g_bank_worker.thread, 0xFFFFFFFFu);
        CloseHandle(g_bank_worker.thread);
        g_bank_worker.thread = nullptr;
    }
    if (g_bank_worker.event) {
        CloseHandle(g_bank_worker.event);
        g_bank_worker.event = nullptr;
    }
}

void request_bank_async_idx(uint32_t pidx) {
    if (g_pool.is_loader_shutting_down()) return;
    g_pool.request_profile_bank_load(pidx);
}

void request_bank_async_by_id(const char* profile_id) {
    const int32_t pidx = g_pool.find_profile_index(profile_id);
    if (pidx >= 0) request_bank_async_idx(static_cast<uint32_t>(pidx));
}

void publish_stock_mode() {
    const uint32_t mode = g_pool.settings.stock_mode;
    __atomic_store_n(&g_stock_mode_atomic, mode, __ATOMIC_RELEASE);
    if (mode == DT_ENG_STOCK_CUSTOM_ONLY) g_stock_readiness.clear_all();
    if (mode != DT_ENG_STOCK_REPLACE || g_pool.settings.muted) g_replace_loss.previous_mask = 0u;
}

void clear_audio_stream_buffer();

bool read_config(uint8_t early_changes) {
    if (!g_settings_dir || !g_sdl_load_file_slot || !*g_sdl_load_file_slot || !g_sdl_free_slot || !*g_sdl_free_slot)
        return false;
    const StockPath* dir = g_settings_dir();
    if (!dir || !dir->data || dir->length == 0u || dir->length > sizeof(g_config_path) - sizeof(kConfigFile))
        return false;

    for (size_t i = 0; i < dir->length; ++i) g_config_path[i] = dir->data[i];
    g_config_path[dir->length] = '\0';
    if (!cstr_append(g_config_path, sizeof(g_config_path), kConfigFile)) return false;

    size_t len = 0u;
    auto* raw = static_cast<char*>((*g_sdl_load_file_slot)(g_config_path, &len));
    if (!raw) return dt_control_settings::file_missing(g_config_path);

    dt_eng_mod::read_settings_toml(g_pool.settings, raw, len, g_build->audio_mix_block_site != 0u, early_changes, &g_diagnostics_logging);
    (*g_sdl_free_slot)(raw);
    for (auto& voice : g_pool.voices) {
        if (voice.in_use) g_pool.apply_layer_mix_to_voice(voice);
    }
    if (g_pool.settings.muted) {
        g_stock_readiness.clear_all();
        clear_audio_stream_buffer();
    }
    publish_stock_mode();
    return true;
}

bool write_config() {
    if (!g_sdl_save_file_slot || !*g_sdl_save_file_slot || !g_sdl_rename_path_slot || !*g_sdl_rename_path_slot)
        return false;
    char temp_path[sizeof(g_config_path) + 4u]{};
    if (!cstr_append(temp_path, sizeof(temp_path), g_config_path) ||
        !cstr_append(temp_path, sizeof(temp_path), ".tmp")) return false;

    const size_t len = dt_eng_mod::write_settings_toml(g_pool.settings, g_toml_tmp, g_diagnostics_logging);
    return (*g_sdl_save_file_slot)(temp_path, g_toml_tmp, len)
        && (*g_sdl_rename_path_slot)(temp_path, g_config_path);
}

void service_config() {
    if (g_config_file.needs_service()) {
        g_config_file.service(dt_control_settings::clock_ms(), read_config, write_config);
    }
}

void save_config(SettingsField field = SettingsField::None) {
    g_config_file.changed(field);
    service_config();
}

float read_game_master_volume() {
    if (!g_get_settings) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    const auto* settings = static_cast<const uint8_t*>(g_get_settings());
    if (!settings) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    const float vol = *reinterpret_cast<const float*>(settings + g_build->off_settings_volume);
    if (!dt_eng::isfinite_f(vol)) return dt_eng_mod::EngineVoicePool::kDefaultGameVolume;
    return dt_eng::clampf(vol, 0.0f, 1.5f);
}

bool is_stock_audio_muted() {
    if (__atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) != 0u) return true;
    const auto* audio_obj = static_cast<const uint8_t*>(__atomic_load_n(&g_stock_audio_obj, __ATOMIC_ACQUIRE));
    if (!audio_obj || g_build->off_audio_muted == 0u) return false;
    return audio_obj[g_build->off_audio_muted] != 0u;
}

bool WIN_ABI hook_sdl_poll_event(void* ev) {
    auto orig = reinterpret_cast<SdlPollEventFn>(g_orig_poll_event);
    if (!orig || !orig(ev)) return false;
    if (ev) {
        const uint32_t type = *reinterpret_cast<const uint32_t*>(ev);
        g_window_minimized = dt_eng_fallback::update_window_minimized_from_sdl_event(type, g_window_minimized);
        if (type == dt_eng_fallback::kSdlEventAudioDeviceAdded
            || type == dt_eng_fallback::kSdlEventAudioDeviceRemoved
            || type == dt_eng_fallback::kSdlEventAudioDeviceFormatChanged) {
            const bool is_recording = (static_cast<const uint8_t*>(ev)[0x14u] != 0u);
            const auto action = dt_eng_fallback::classify_sdl_audio_device_event(type, is_recording);
            if (action == dt_eng_fallback::AudioDeviceEventAction::PlaybackRemovedOrChanged) {
                g_stock_readiness.clear_all();
                g_output_health.on_device_changed();
            } else if (action == dt_eng_fallback::AudioDeviceEventAction::PlaybackAdded) {
                g_output_health.on_device_added();
            }
        }
    }
    return true;
}

void destroy_audio_stream() {
    if (g_audio_stream && g_sdl_destroy_audio) {
        g_sdl_destroy_audio(g_audio_stream);
    }
    g_audio_stream = nullptr;
}

void log_sdl_output_failure(dt_eng_fallback::OutputFailStage stage, int queued_bytes) {
    if (!g_api || !g_api->log) return;
    if (!g_output_log_gate.allow_failure(static_cast<uint32_t>(stage), g_frame_seq)) return;
    g_main_log[0] = '\0';
    cstr_append(g_main_log, sizeof(g_main_log), "Replacement audio unavailable (");
    cstr_append(g_main_log, sizeof(g_main_log), dt_eng_fallback::output_fail_stage_name(stage));
    if (stage == dt_eng_fallback::kOutStalled || stage == dt_eng_fallback::kOutPutFailed) {
        cstr_append(g_main_log, sizeof(g_main_log), ", queued=");
        append_u32(g_main_log, sizeof(g_main_log), (queued_bytes > 0) ? static_cast<uint32_t>(queued_bytes) : 0u);
        cstr_append(g_main_log, sizeof(g_main_log), "B");
    }
    cstr_append(g_main_log, sizeof(g_main_log), "); preserving stock engine audio");
    g_api->log(DT_LOG_WARN, kLogTag, g_main_log);
}

void handle_sdl_output_failure(dt_eng_fallback::OutputFailStage stage, int queued_bytes) {
    g_stock_readiness.clear_all();
    destroy_audio_stream();
    g_output_health.on_failure(stage);
    g_pool.smoothed_master_gain = 0.0f;
    g_pool.last_out_l = 0;
    g_pool.last_out_r = 0;
    log_sdl_output_failure(stage, queued_bytes);
}

void clear_audio_stream_buffer() {
    g_pool.smoothed_master_gain = 0.0f;
    if (g_audio_stream && g_sdl_clear_audio) {
        int queued = 1;
        if (g_sdl_get_queued) {
            queued = g_sdl_get_queued(g_audio_stream);
            if (queued < 0) {
                handle_sdl_output_failure(dt_eng_fallback::kOutGetQueuedFailed, queued);
                return;
            }
        }
        if (queued > 0) {
            if (!g_sdl_clear_audio(g_audio_stream)) {
                handle_sdl_output_failure(dt_eng_fallback::kOutClearFailed, queued);
                return;
            }
            // Push a 128-frame (2.7 ms) cosine ramp from the last output sample to zero so
            // pause/minimize/mute transitions never cause an abrupt speaker pop.
            if (g_sdl_put_audio && (g_pool.last_out_l != 0 || g_pool.last_out_r != 0)) {
                const float sl = static_cast<float>(g_pool.last_out_l);
                const float sr = static_cast<float>(g_pool.last_out_r);
                constexpr uint32_t kFadeFrames = 128u;
                for (uint32_t f = 0; f < kFadeFrames; ++f) {
                    const float t = static_cast<float>(f + 1u) * (1.0f / static_cast<float>(kFadeFrames));
                    const float w = 0.5f * (1.0f + dt_eng::cosf_fast(t * dt_eng::kPi));
                    g_pump_pcm[f * 2u] = static_cast<int16_t>(sl * w);
                    g_pump_pcm[f * 2u + 1u] = static_cast<int16_t>(sr * w);
                }
                if (!g_sdl_put_audio(g_audio_stream, g_pump_pcm, static_cast<int>(kFadeFrames * 4u))) {
                    handle_sdl_output_failure(dt_eng_fallback::kOutPutFailed, 0);
                    return;
                }
            }
        }
    }
    g_output_health.on_stream_cleared();
    g_pool.last_out_l = 0;
    g_pool.last_out_r = 0;
}

void ensure_audio_stream() {
    if (g_audio_stream) return;
    if (!g_sdl_open_audio || !g_sdl_resume_audio || !g_sdl_get_queued || !g_sdl_put_audio) {
        if (g_output_health.can_attempt_open()) {
            handle_sdl_output_failure(dt_eng_fallback::kOutApiMissing, 0);
        }
        return;
    }
    if (!g_output_health.can_attempt_open()) return;

    SdlAudioSpec spec{0x8010u /* SDL_AUDIO_S16 */, 2 /* stereo */, 48000};
    void* stream = g_sdl_open_audio(0xFFFFFFFFu /* DEFAULT_PLAYBACK */, &spec, nullptr, nullptr);
    if (!stream) {
        handle_sdl_output_failure(dt_eng_fallback::kOutOpenFailed, 0);
        return;
    }
    if (!g_sdl_resume_audio(stream)) {
        if (g_sdl_destroy_audio) g_sdl_destroy_audio(stream);
        handle_sdl_output_failure(dt_eng_fallback::kOutResumeFailed, 0);
        return;
    }
    g_audio_stream = stream;
    g_output_health.on_stream_opened();
}

void pump_audio_stream(float dt) {
    if (!g_pool.has_active_output()) {
        if (g_pool.settings.muted || g_pool.runtime_muted) {
            clear_audio_stream_buffer();
        } else {
            g_output_health.on_idle();
        }
        return;
    }
    if (!g_audio_stream) ensure_audio_stream();
    if (!g_audio_stream || !g_sdl_get_queued || !g_sdl_put_audio) return;

    int queued = g_sdl_get_queued(g_audio_stream);
    const auto health_stage = g_output_health.observe_queued_before_push(queued, dt);
    if (health_stage != dt_eng_fallback::kOutOk) {
        handle_sdl_output_failure(health_stage, queued);
        return;
    }

    int chunks = 0;
    int bytes_pushed = 0;
    uint16_t max_peak_pcm = 0u;
    // 1024 stereo frames = 4096 bytes (~21.3 ms); target < 24576 bytes (~128 ms cushion survives frame hitches).
    while (queued >= 0 && queued < 24576 && chunks < 5) {
        g_pool.mix_pcm16_stereo(g_pump_pcm, 1024u);
        const uint16_t pk = dt_eng_fallback::measure_pcm16_peak(g_pump_pcm, sizeof(g_pump_pcm) / sizeof(g_pump_pcm[0]));
        if (pk > max_peak_pcm) max_peak_pcm = pk;
        if (!g_sdl_put_audio(g_audio_stream, g_pump_pcm, static_cast<int>(sizeof(g_pump_pcm)))) {
            handle_sdl_output_failure(dt_eng_fallback::kOutPutFailed, queued);
            return;
        }
        queued += static_cast<int>(sizeof(g_pump_pcm));
        bytes_pushed += static_cast<int>(sizeof(g_pump_pcm));
        ++chunks;
    }
    g_output_health.record_after_push(queued, bytes_pushed, max_peak_pcm);
    if (g_output_health.is_producing_audio() && g_output_log_gate.notify_recovered(g_frame_seq)) {
        if (g_api && g_api->log) {
            g_api->log(DT_LOG_INFO, kLogTag, "SDL replacement audio stream recovered and draining; replacement active");
        }
    }
}

void publish_stock_readiness() {
    const bool shutting_down = __atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) != 0u;
    const auto ready = dt_eng_fallback::publish_stock_readiness(
        g_stock_readiness, g_pool, g_output_health,
        g_stock_mirror_handles, g_stock_mirror_keys, kMaxStockMirrors, shutting_down);
    if (shutting_down || g_pool.settings.stock_mode != DT_ENG_STOCK_REPLACE
        || g_pool.runtime_muted || g_pool.settings.muted) {
        g_replace_loss.previous_mask = 0u;
        return;
    }
    const bool sdl_failure = g_output_health.last_fail_stage != dt_eng_fallback::kOutOk;
    if (g_api && g_api->log && g_replace_loss.lost_readiness(g_stock_snapshot, ready, sdl_failure)
        && g_replace_loss.allow(dt_control_settings::clock_ms())) {
        g_replace_loss.format(g_health_log, g_stock_snapshot, ready, g_pool.has_active_output(), g_output_health);
        g_api->log(DT_LOG_INFO, kLogTag, g_health_log);
    }
    g_replace_loss.previous_mask = ready;
}

// Inspect a MinGW libstdc++ std::string at AudioVoice + 0x10 safely under audio mutex.
// Shared stock voice layout: +0x00 Machine*, +0x10 _M_p (char*), +0x18 _M_len (size_t), +0x30 source*.
const char* read_voice_profile_locked(const uint8_t* v) {
    if (*reinterpret_cast<void* const*>(v + 0x00u) == nullptr) return nullptr;
    if (*reinterpret_cast<void* const*>(v + 0x30u) == nullptr) return nullptr;
    const size_t slen = *reinterpret_cast<const size_t*>(v + 0x18u);
    if (slen == 0u || slen >= 128u) return nullptr;
    const char* name_ptr = *reinterpret_cast<const char* const*>(v + 0x10u);
    if (!name_ptr) return nullptr;
    return dt_eng_mod::match_stock_machine_profile(name_ptr);
}

// Hook at all 3 SampleEngine call sites inside AudioManager::MixBlock (under audio_obj + off_audio_mutex).
// Scales the synthesized stock engine sample AND cab sub-bass/hydraulic resonance (+off_voice_cab_res_a/b)
// BEFORE spatial reflections/reverb run so Replace Stock has zero reflection/reverb bleed, while
// preserving full stock audio whenever a voice's replacement mirror, WAV bank, or SDL stream is not ready.
float WIN_ABI hook_sample_engine(void* audio_obj, void* voice) {
    auto orig = reinterpret_cast<SampleEngineFn>(g_orig_sample_engine);
    float s = orig ? orig(audio_obj, voice) : 0.0f;
    if (voice && g_mix_voices_base && g_mix_atten.active_mask != 0u) {
        const auto vp = reinterpret_cast<uintptr_t>(voice);
        const auto bp = reinterpret_cast<uintptr_t>(g_mix_voices_base);
        if (vp >= bp) {
            constexpr size_t kStockVoiceStride2760 = 0x1B60u;
            constexpr size_t kStockVoiceStride2729 = 0x1B20u;
            constexpr size_t kStockVoiceStride2726 = 0x1B00u;
            constexpr size_t kStockVoiceStride2718 = 0x1AE0u;
            const size_t stride = g_build->voice_stride;
            const size_t diff = static_cast<size_t>(vp - bp);
            const size_t idx = (stride == kStockVoiceStride2760) ? (diff / kStockVoiceStride2760)
                             : (stride == kStockVoiceStride2729) ? (diff / kStockVoiceStride2729)
                             : (stride == kStockVoiceStride2726) ? (diff / kStockVoiceStride2726)
                             : (stride == kStockVoiceStride2718) ? (diff / kStockVoiceStride2718)
                             : (diff / stride);
            if (idx < g_mix_voice_count && idx * stride == diff) {
                const uint8_t slot = g_mix_voice_to_slot[idx];
                if (slot < kMaxStockMirrors) {
                    auto* vraw = static_cast<uint8_t*>(voice);
                    auto& cab_a = *reinterpret_cast<float*>(vraw + g_build->off_voice_cab_res_a);
                    auto& cab_b = *reinterpret_cast<float*>(vraw + g_build->off_voice_cab_res_b);
                    g_mix_atten.apply_to_voice_sample(static_cast<uint32_t>(slot), s, cab_a, cab_b);
                }
            }
        }
    }
    return s;
}

// Hook around AudioManager::MixBlock (runs WHILE audio_obj + off_audio_mutex is already held).
// Snapshots per-voice readiness wait-free from g_stock_readiness so stock audio is attenuated ONLY
// for matched voices backed by an active mirror, loaded WAV bank, and live draining SDL output.
float WIN_ABI hook_audio_mix_block(void* audio_obj, int frames) {
    auto orig = reinterpret_cast<AudioMixBlockFn>(g_orig_audio_mix_block);
    if (audio_obj
        && __atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) == 0u
        && __atomic_load_n(&g_stock_audio_obj, __ATOMIC_RELAXED) == nullptr) {
        __atomic_store_n(&g_stock_audio_obj, audio_obj, __ATOMIC_RELEASE);
    }

    const uint32_t mode = __atomic_load_n(&g_stock_mode_atomic, __ATOMIC_ACQUIRE);
    if (!audio_obj || g_build->off_audio_voices == 0u
        || (mode == DT_ENG_STOCK_CUSTOM_ONLY && !g_mix_atten.has_any_attenuated())) {
        g_mix_atten.end_block();
        g_mix_voices_base = nullptr;
        g_mix_voice_count = 0u;
        return orig ? orig(audio_obj, frames) : 0.0f;
    }

    uintptr_t voice_keys[kMaxStockMirrors]{};
    uint32_t matched_mask = 0u;
    uint32_t slot_count = 0u;
    uint8_t* v_beg = nullptr;
    size_t scan_count = 0u;

    auto* base = static_cast<uint8_t*>(audio_obj);
    v_beg = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices);
    const uintptr_t v_second = *reinterpret_cast<const uintptr_t*>(base + g_build->off_audio_voices + 8u);
    if (v_beg) {
        if (g_build->vec_size_abi) {
            scan_count = static_cast<size_t>(v_second);
        } else if (v_second > reinterpret_cast<uintptr_t>(v_beg)) {
            scan_count = static_cast<size_t>(v_second - reinterpret_cast<uintptr_t>(v_beg)) / g_build->voice_stride;
        }
        if (scan_count > kMaxScannedStockVoices) scan_count = kMaxScannedStockVoices;
        for (size_t i = 0; i < scan_count; ++i) {
            g_mix_voice_to_slot[i] = 0xFFu;
        }
        // Always reserve slot 0 for the active cab vehicle so crowded worlds (>32 running machines)
        // never crowd out the player's own vehicle from attenuation tracking.
        const bool any_in_cab = (base[g_build->off_audio_any_in_cab] != 0u);
        const int32_t cab_voice_idx = *reinterpret_cast<const int32_t*>(base + g_build->off_audio_cab_voice_idx);
        if (any_in_cab && cab_voice_idx >= 0 && static_cast<size_t>(cab_voice_idx) < scan_count) {
            const size_t ci = static_cast<size_t>(cab_voice_idx);
            const uint8_t* cv = v_beg + ci * g_build->voice_stride;
            if (read_voice_profile_locked(cv) != nullptr) {
                g_mix_voice_to_slot[ci] = 0u;
                voice_keys[0] = *reinterpret_cast<const uintptr_t*>(cv + 0x00u);
                matched_mask |= 1u;
                slot_count = 1u;
            }
        }
        // Pack matched engines into the 32-slot attenuator so walkers, trailers, and
        // parked vehicles in AudioManager::voices never crowd out running machines past index 31.
        for (uint32_t pass = 0u; pass < 2u && slot_count < kMaxStockMirrors; ++pass) {
            for (size_t i = 0; i < scan_count && slot_count < kMaxStockMirrors; ++i) {
                if (g_mix_voice_to_slot[i] != 0xFFu) continue;
                const uint8_t* v = v_beg + i * g_build->voice_stride;
                if (read_voice_profile_locked(v) == nullptr) continue;
                const uintptr_t key = *reinterpret_cast<const uintptr_t*>(v + 0x00u);
                if (pass == 0u) {
                    const float rpm = *reinterpret_cast<const float*>(v + g_build->off_voice_rpm);
                    const float starter = *reinterpret_cast<const float*>(v + g_build->off_voice_starter);
                    const float rpm_target = *reinterpret_cast<const float*>(v + g_build->off_voice_rpm_target);
                    const bool active_or_ramping = (rpm >= 1.0f || starter > 0.0f || rpm_target > 1.0f)
                        || g_mix_atten.is_key_attenuated(key);
                    if (!active_or_ramping) continue;
                }
                g_mix_voice_to_slot[i] = static_cast<uint8_t>(slot_count);
                voice_keys[slot_count] = key;
                matched_mask |= (1u << slot_count);
                ++slot_count;
            }
        }
    }

    g_mix_voices_base = v_beg;
    g_mix_voice_count = scan_count;
    g_mix_atten.begin_block(mode, g_stock_readiness, voice_keys, slot_count, matched_mask, frames);

    const float peak = orig ? orig(audio_obj, frames) : 0.0f;

    g_mix_atten.end_block();
    g_mix_voices_base = nullptr;
    g_mix_voice_count = 0u;
    return peak;
}

bool WIN_ABI hook_audio_set_get_callback(void* stream, void* callback, void* userdata) {
    // Capture/clear stock AudioManager pointer without replacing SDL's callback pointer.
    void* val = (callback && __atomic_load_n(&g_audio_shutting_down, __ATOMIC_ACQUIRE) == 0u) ? userdata : nullptr;
    __atomic_store_n(&g_stock_audio_obj, val, __ATOMIC_RELEASE);
    auto orig = reinterpret_cast<AudioSetGetCbFn>(g_orig_audio_set_cb);
    return orig ? orig(stream, callback, userdata) : false;
}

void clear_stock_mirror_slots() {
    g_stock_readiness.clear_all();
    for (uint32_t i = 0; i < kMaxStockMirrors; ++i) {
        if (g_stock_mirror_handles[i] != 0u) {
            g_pool.release_voice(g_stock_mirror_handles[i]);
            g_stock_mirror_handles[i] = 0u;
        }
        g_stock_mirror_keys[i] = 0u;
        g_stock_mirror_prof[i] = nullptr;
        g_stock_mirror_seen_frame[i] = 0u;
        g_stock_mirror_prev_running[i] = 0u;
    }
}

void sync_stock_mirror_voices(float dt) {
    void* audio_obj = __atomic_load_n(&g_stock_audio_obj, __ATOMIC_ACQUIRE);
    g_stock_snapshot = {};
    g_stock_snapshot.fresh = true;
    g_stock_snapshot.audio_present = (audio_obj != nullptr);
    if (g_pool.settings.stock_mode == DT_ENG_STOCK_CUSTOM_ONLY || !audio_obj
        || !g_audio_mutex_lock || !g_audio_mutex_unlock || g_build->off_audio_voices == 0u) {
        clear_stock_mirror_slots();
        return;
    }

    uint32_t snap_n = 0u;
    uintptr_t low_gain_keys[kMaxStockMirrors];
    uint32_t low_gain_count = 0u;
    float stock_dist_ref = 18.0f;
    float stock_pan_width = 0.8f;

    auto* base = static_cast<uint8_t*>(audio_obj);
    void* mutex_ptr = base + g_build->off_audio_mutex;
    if (g_audio_mutex_lock(mutex_ptr) == 0) {
        g_stock_snapshot.mutex_acquired = true;
        const float dr = *reinterpret_cast<const float*>(base + 0x24u);
        const float pw = *reinterpret_cast<const float*>(base + 0x2Cu);
        if (dt_eng::isfinite_f(dr) && dr > 0.5f && dr < 200.0f) stock_dist_ref = dr;
        if (dt_eng::isfinite_f(pw) && pw > 0.05f && pw <= 1.0f) stock_pan_width = pw;

        const bool any_in_cab = (base[g_build->off_audio_any_in_cab] != 0u);
        const int32_t cab_voice_idx = *reinterpret_cast<const int32_t*>(base + g_build->off_audio_cab_voice_idx);

        auto* v_beg = *reinterpret_cast<uint8_t**>(base + g_build->off_audio_voices);
        const uintptr_t v_second = *reinterpret_cast<const uintptr_t*>(base + g_build->off_audio_voices + 8u);
        size_t count = 0u;
        if (v_beg) {
            if (g_build->vec_size_abi) {
                count = static_cast<size_t>(v_second);
            } else if (v_second > reinterpret_cast<uintptr_t>(v_beg)) {
                count = static_cast<size_t>(v_second - reinterpret_cast<uintptr_t>(v_beg)) / g_build->voice_stride;
            }
        }
        if (count > 0u) {
            if (count > kMaxScannedStockVoices) count = kMaxScannedStockVoices;
            g_stock_snapshot.stock_voices = static_cast<uint32_t>(count);
            for (size_t i = 0; i < count; ++i) {
                const uint8_t* v = v_beg + i * g_build->voice_stride;
                const char* prof_id = read_voice_profile_locked(v);
                if (!prof_id) continue;
                const uintptr_t key = *reinterpret_cast<const uintptr_t*>(v + 0x00u);
                const float rpm = *reinterpret_cast<const float*>(v + g_build->off_voice_rpm);
                const float load = *reinterpret_cast<const float*>(v + g_build->off_voice_load);
                const float starter = *reinterpret_cast<const float*>(v + g_build->off_voice_starter);
                const float rpm_target = *reinterpret_cast<const float*>(v + g_build->off_voice_rpm_target);
                const float idle_rpm = *reinterpret_cast<const float*>(v + g_build->off_voice_idle_rpm);
                const float aim_l = *reinterpret_cast<const float*>(v + g_build->off_voice_aim_l);
                const float aim_r = *reinterpret_cast<const float*>(v + g_build->off_voice_aim_r);
                const bool in_cab = any_in_cab && (cab_voice_idx == static_cast<int32_t>(i));
                const bool running = dt_eng_fallback::stock_engine_active(starter, rpm_target, idle_rpm);
                const float atten_sq = aim_l * aim_l + aim_r * aim_r;
                const float atten = dt_eng::isfinite_f(atten_sq) ? dt_eng::sqrtf_fast(atten_sq) : 0.0f;
                // Keep mirror alive while audible & either running or spinning down so stop transitions fire cleanly.
                const bool keep = !((!running && !(rpm >= 50.0f)) || (!in_cab && !(atten > 0.001f)));
                if (g_diagnostics_logging || g_pool.settings.stock_mode == DT_ENG_STOCK_REPLACE)
                    g_stock_snapshot.observe(rpm, starter, running, in_cab, keep, rpm_target, idle_rpm);
                if (!keep) {
                    if (g_replace_loss.previous_mask && (running || rpm >= 50.0f) && low_gain_count < kMaxStockMirrors)
                        low_gain_keys[low_gain_count++] = key;
                    continue;
                }

                float pan_sin = 0.0f;
                if (!in_cab && atten_sq > 1e-6f) {
                    pan_sin = dt_eng::clampf(
                        (aim_r * aim_r - aim_l * aim_l) / (atten_sq * stock_pan_width),
                        -1.0f,
                        1.0f
                    );
                }
                const StockMirrorSnap snap_entry{
                    key, prof_id, rpm, load, atten, pan_sin,
                    static_cast<uint8_t>(in_cab ? 1u : 0u),
                    static_cast<uint8_t>(running ? 1u : 0u),
                    starter > 0.5f,
                    !running && starter == 0.f && dt_eng::isfinite_f(rpm_target) && rpm_target >= 0.f
                        && dt_eng::isfinite_f(idle_rpm) && idle_rpm > 1.f
                        && rpm <= idle_rpm * dt_eng_fallback::kStockLoopFadeFloor
                };
                if (snap_n < kMaxStockMirrors) {
                    g_mirror_snaps[snap_n++] = snap_entry;
                } else if (in_cab) {
                    // Never drop the player's cab vehicle in a crowded world with >32 active machines.
                    uint32_t victim = 0u;
                    float min_atten = 1e9f;
                    for (uint32_t j = 0u; j < kMaxStockMirrors; ++j) {
                        if (g_mirror_snaps[j].in_cab == 0u && g_mirror_snaps[j].atten < min_atten) {
                            min_atten = g_mirror_snaps[j].atten;
                            victim = j;
                        }
                    }
                    g_mirror_snaps[victim] = snap_entry;
                }
            }
        }
        g_audio_mutex_unlock(mutex_ptr);
    }

    // Match exterior gain dropouts outside the audio lock, before a released
    // slot can be reused by another machine. Only counts reach the log.
    for (uint32_t i = 0; i < low_gain_count; ++i) {
        for (uint32_t s = 0; s < kMaxStockMirrors; ++s) {
            if (g_stock_mirror_keys[s] == low_gain_keys[i]) {
                g_stock_snapshot.low_gain_mask |= 1u << s;
                break;
            }
        }
    }

    // Pass 1: Match existing mirror keys & mark active this frame.
    for (uint32_t i = 0; i < snap_n; ++i) {
        g_mirror_snap_slot[i] = -1;
        for (uint32_t s = 0; s < kMaxStockMirrors; ++s) {
            if (g_stock_mirror_handles[s] != 0u && g_stock_mirror_keys[s] == g_mirror_snaps[i].key) {
                g_mirror_snap_slot[i] = static_cast<int32_t>(s);
                g_stock_snapshot.continuing_mask |= 1u << s;
                const auto& snap = g_mirror_snaps[i];
                if (!snap.running && dt_eng::isfinite_f(snap.rpm) && snap.rpm >= 50.0f)
                    g_stock_snapshot.coasting_mask |= 1u << s;
                g_stock_mirror_seen_frame[s] = g_frame_seq;
                if (g_stock_mirror_prof[s] != g_mirror_snaps[i].prof_id) {
                    request_bank_async_by_id(g_mirror_snaps[i].prof_id);
                    g_pool.set_voice_profile(g_stock_mirror_handles[s], g_mirror_snaps[i].prof_id);
                    g_stock_mirror_prof[s] = g_mirror_snaps[i].prof_id;
                }
                break;
            }
        }
    }

    // Pass 2: Sweep disappeared/stale mirrors BEFORE acquiring new slots so reallocations/swaps never exhaust the 32-slot table.
    for (uint32_t s = 0; s < kMaxStockMirrors; ++s) {
        if (g_stock_mirror_handles[s] != 0u && g_stock_mirror_seen_frame[s] != g_frame_seq) {
            g_pool.release_voice(g_stock_mirror_handles[s]);
            g_stock_mirror_handles[s] = 0u;
            g_stock_mirror_keys[s] = 0u;
            g_stock_mirror_prof[s] = nullptr;
            g_stock_mirror_prev_running[s] = 0u;
        }
    }

    // Camera horizontal basis from listener_yaw (matches Dirt Town camera & engine_voice_pool stereo basis).
    const float rx = dt_eng::cosf_fast(g_pool.listener_yaw);
    const float rz = dt_eng::sinf_fast(g_pool.listener_yaw);
    const float fx = dt_eng::sinf_fast(g_pool.listener_yaw);
    const float fz = -dt_eng::cosf_fast(g_pool.listener_yaw);

    // Pass 3: Acquire slots for newly seen machines and update all active mirrors.
    for (uint32_t i = 0; i < snap_n; ++i) {
        const auto& sn = g_mirror_snaps[i];
        int32_t slot = g_mirror_snap_slot[i];
        bool newly_acquired = false;
        if (slot < 0) {
            for (uint32_t s = 0; s < kMaxStockMirrors; ++s) {
                if (g_stock_mirror_handles[s] == 0u) {
                    request_bank_async_by_id(sn.prof_id);
                    uint32_t h = g_pool.acquire_voice(sn.prof_id, true, sn.key);
                    if (h != 0u) {
                        g_stock_mirror_keys[s] = sn.key;
                        g_stock_mirror_prof[s] = sn.prof_id;
                        g_stock_mirror_handles[s] = h;
                        g_stock_mirror_seen_frame[s] = g_frame_seq;
                        g_stock_mirror_prev_running[s] = sn.running;
                        slot = static_cast<int32_t>(s);
                        newly_acquired = true;
                    }
                    break;
                }
            }
        }
        if (slot >= 0) {
            const uint32_t uslot = static_cast<uint32_t>(slot);
            const uint32_t h = g_stock_mirror_handles[uslot];
            const uint8_t prev_run = g_stock_mirror_prev_running[uslot];
            g_stock_mirror_prev_running[uslot] = sn.running;
            g_replace_loss.observe_mirror(uslot, newly_acquired, sn.starting, sn.running);
            if (sn.slow_stop) g_stock_snapshot.slow_stop_mask |= 1u << uslot;

            DtEngineVoiceInput in{};
            in.dt = dt;
            in.throttle = dt_eng::clampf(sn.load, 0.0f, 1.0f);
            in.external_load = dt_eng::clampf(sn.load * 0.8f, 0.0f, 1.0f);
            in.surface_gravel = 0.0f;
            if (sn.in_cab != 0u) {
                in.cab_camera = 1u;
                in.world_pos[0] = g_pool.listener_pos[0];
                in.world_pos[1] = g_pool.listener_pos[1];
                in.world_pos[2] = g_pool.listener_pos[2];
            } else {
                in.cab_camera = 0u;
                const float a_clamped = dt_eng::clampf(sn.atten, 0.02f, 1.0f);
                const float est_dist = dt_eng::clampf(stock_dist_ref * ((1.0f / a_clamped) - 1.0f), 0.0f, 130.0f);
                const float cos_fwd = dt_eng::sqrtf_fast(dt_eng::clampf(1.0f - sn.pan_sin * sn.pan_sin, 0.0f, 1.0f));
                in.world_pos[0] = g_pool.listener_pos[0] + rx * (est_dist * sn.pan_sin) + fx * (est_dist * cos_fwd);
                in.world_pos[1] = g_pool.listener_pos[1];
                in.world_pos[2] = g_pool.listener_pos[2] + rz * (est_dist * sn.pan_sin) + fz * (est_dist * cos_fwd);
            }
            in.override_rpm = sn.rpm;
            in.override_speed_mps = -1.0f;
            in.gear_mode = 2u;
            in.running_hint = sn.running;
            in.active = 1u;
            g_pool.update_voice(h, in);

            if (newly_acquired) {
                if (sn.starting) {
                    g_pool.trigger_oneshot(h, DT_ENG_SHOT_START, 0.85f);
                }
            } else if (prev_run == 0u && sn.running != 0u) {
                g_pool.trigger_oneshot(h, DT_ENG_SHOT_START, 0.85f);
            } else if (prev_run != 0u && sn.running == 0u) {
                g_pool.trigger_oneshot(h, DT_ENG_SHOT_STOP, 0.80f);
            }
        }
    }
}

void log_audio_health() {
    if (!g_api || !g_api->log || !g_diagnostics_logging) return;
    if (!g_health_log_gate.allow(true, dt_control_settings::clock_ms())) return;
    uint32_t mirrors = 0u;
    for (uint32_t s = 0u; s < kMaxStockMirrors; ++s) {
        if (g_stock_mirror_handles[s] != 0u) ++mirrors;
    }
    dt_eng_diag::format_health(g_health_log, g_stock_snapshot, g_pool,
                              g_output_health, g_stock_readiness, mirrors, g_window_minimized);
    g_api->log(DT_LOG_INFO, kLogTag, g_health_log);
}

void flush_pending_audio_with_pose(float x, float y, float z, float yaw, float dt, bool have_pose) {
    if (have_pose) {
        g_pool.set_listener_pose(x, y, z, yaw, dt);
    }
    sync_stock_mirror_voices(dt);
    pump_audio_stream(dt);
    publish_stock_readiness();
    log_audio_health();
}

void WIN_ABI hook_update_camera(void* world, void* input_state, DtCamera* camera,
                                void* cam_rig, float dt, void* override_machine, uint8_t paused) {
    // If scene_post did not run on the previous unmuted frame, flush audio using the fallback camera pose
    // only when still on the same world and still unmuted/unminimized.
    if (g_pending_audio_pump) {
        g_pending_audio_pump = false;
        const bool pre_muted = (world != g_last_world) || (paused != 0u)
            || (g_menu_open_flag && *g_menu_open_flag != 0u)
            || g_window_minimized || is_stock_audio_muted();
        if (!pre_muted && !g_pool.runtime_muted && !g_pool.settings.muted) {
            flush_pending_audio_with_pose(
                g_fallback_cam_pos[0], g_fallback_cam_pos[1], g_fallback_cam_pos[2],
                g_fallback_cam_yaw, g_pending_audio_dt, g_has_fallback_cam
            );
            service_pending_bank_requests();
        }
    }

    auto orig = reinterpret_cast<UpdateCameraFn>(g_orig_update_camera);
    if (orig) orig(world, input_state, camera, cam_rig, dt, override_machine, paused);

    service_config();

    if (world != g_last_world) {
        g_last_world = world;
        g_replace_loss.previous_mask = 0u;
        g_pool.reset_stock_mirrors();
        g_pool.reset_listener_velocity();
        clear_stock_mirror_slots();
    }

    ++g_frame_seq;
    if (camera) {
        g_fallback_cam_pos[0] = static_cast<float>(camera->pos_x);
        g_fallback_cam_pos[1] = static_cast<float>(camera->pos_y);
        g_fallback_cam_pos[2] = static_cast<float>(camera->pos_z);
        g_fallback_cam_yaw = camera->yaw;
        g_has_fallback_cam = true;
    } else {
        g_has_fallback_cam = false;
    }

    g_pool.game_master_volume = read_game_master_volume();
    const bool menu_open = (g_menu_open_flag && *g_menu_open_flag != 0u) || (paused != 0u);
    const bool muted_now = menu_open || g_window_minimized || is_stock_audio_muted();
    g_pool.runtime_muted = muted_now;

    if (!muted_now && !g_pool.settings.muted) {
        // Defer listener update & audio mix to hook_scene_post so we read the final overridden
        // View_0 camera after vehicle-framework, ridge10-glider, and qh400-helicopter finish!
        g_pending_audio_pump = true;
        g_pending_audio_dt = dt;
    } else {
        g_pending_audio_pump = false;
        g_stock_readiness.clear_all();
        clear_audio_stream_buffer();
        g_replace_loss.previous_mask = 0u;
        g_stock_snapshot = {}; // No voice snapshot was read while the game is muted.
        log_audio_health();
    }
}

void WIN_ABI hook_scene_post(void* renderer, void* cmd, void* view) {
    if (g_pending_audio_pump) {
        g_pending_audio_pump = false;
        if (!g_pool.runtime_muted && !g_pool.settings.muted && !g_window_minimized && !is_stock_audio_muted()) {
            float lx = g_fallback_cam_pos[0];
            float ly = g_fallback_cam_pos[1];
            float lz = g_fallback_cam_pos[2];
            float lyaw = g_fallback_cam_yaw;
            bool have_pose = g_has_fallback_cam;
            if (view) {
                const auto* vp = static_cast<const uint8_t*>(view);
                const float* cam_world = reinterpret_cast<const float*>(vp + 0x100u);
                const float* view_mat = reinterpret_cast<const float*>(vp + 0x0C0u);
                if (dt_eng::isfinite_f(cam_world[0]) && dt_eng::isfinite_f(cam_world[1]) && dt_eng::isfinite_f(cam_world[2])) {
                    lx = cam_world[0];
                    ly = cam_world[1];
                    lz = cam_world[2];
                    have_pose = true;
                }
                // Column-major view matrix row 0 = world camera Right; horizontal XZ = (cos(yaw), sin(yaw))
                const float rx = view_mat[0];
                const float rz = view_mat[8];
                if (dt_eng::isfinite_f(rx) && dt_eng::isfinite_f(rz) && (rx * rx + rz * rz) > 1e-4f) {
                    lyaw = dt_eng::atan2f_fast(rz, rx);
                }
            }
            flush_pending_audio_with_pose(lx, ly, lz, lyaw, g_pending_audio_dt, have_pose);
        }
    }
    service_pending_bank_requests();
    auto orig = reinterpret_cast<ScenePostFn>(g_orig_scene_post);
    if (orig) orig(renderer, cmd, view);
}

void WIN_ABI hook_destroy_gpu_device(void* dev) {
    __atomic_store_n(&g_audio_shutting_down, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_stock_audio_obj, nullptr, __ATOMIC_RELEASE);
    g_stock_readiness.clear_all();
    shutdown_bank_loader_thread();
    destroy_audio_stream();
    g_output_health.reset();
    auto orig = reinterpret_cast<DestroyGpuDevFn>(g_orig_destroy_gpu);
    if (orig) orig(dev);
}

// ============================================================================
// Native MOD SETTINGS Panel ("ENGINE SOUNDS")
// ============================================================================
void on_mod_settings_ui(float row_height, void*) {
    service_config();
    if (!g_ui_draw_label || !g_ui_paper_button || !g_ui_same_line || !g_ui_cursor || !g_ui_font_size)
        return;

    const float unit = g_ui_font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    if (!g_config_file.ready()) {
        const UiVec2 pos = g_ui_cursor();
        g_ui_draw_label(0, {pos.x, pos.y + unit * 0.25f}, "Engine Sounds settings unavailable. Retrying...", 0.0f, 0);
        if (g_ui_set_cursor) g_ui_set_cursor({pos.x, pos.y + line_h});
        return;
    }
    bool dirty = false;

    if (g_build->audio_mix_block_site == 0u) {
        g_pool.settings.stock_mode = DT_ENG_STOCK_CUSTOM_ONLY;
        __atomic_store_n(&g_stock_mode_atomic, DT_ENG_STOCK_CUSTOM_ONLY, __ATOMIC_RELEASE);
        g_ui_paper_button("Stock Mode: Custom Only (27140130)###eng_mode", 0u, 0u, 0.85f, nullptr);
    } else {
        const char* mode_txt = (g_pool.settings.stock_mode == DT_ENG_STOCK_REPLACE)
            ? "Stock Mode: Replace###eng_mode"
            : (g_pool.settings.stock_mode == DT_ENG_STOCK_BLEND ? "Stock Mode: Blend###eng_mode" : "Stock Mode: Off (API Only)###eng_mode");
        if (g_ui_paper_button(mode_txt, 0u, 0u, 0.85f, nullptr)) {
            g_pool.settings.stock_mode = (g_pool.settings.stock_mode + 1u) % 3u;
            publish_stock_mode();
            dirty = true;
        }
    }
    g_ui_same_line(0.0f, unit * 0.45f);
    const char* mute_txt = g_pool.settings.muted ? "Audio: MUTED###eng_mute" : "Audio: ACTIVE###eng_mute";
    if (g_ui_paper_button(mute_txt, 0u, g_pool.settings.muted ? 1u : 0u, 0.85f, nullptr)) {
        g_pool.settings.muted = !g_pool.settings.muted;
        dirty = true;
    }

    const UiVec2 volume_start = g_ui_cursor();
    if (g_ui_paper_button("Vol -10%###eng_vdown", 0u, 0u, 0.85f, nullptr)) {
        g_pool.settings.master_gain = dt_eng::clampf(g_pool.settings.master_gain - 0.10f, 0.0f, 1.5f);
        dirty = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    const UiVec2 volume_up = g_ui_cursor();
    if (g_ui_paper_button("Vol +10%###eng_vup", 0u, 0u, 0.85f, nullptr)) {
        g_pool.settings.master_gain = dt_eng::clampf(g_pool.settings.master_gain + 0.10f, 0.0f, 1.5f);
        dirty = true;
    }
    g_ui_label_buf[0] = '\0';
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "Gain ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), static_cast<uint32_t>(g_pool.settings.master_gain * 100.0f + 0.5f));
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "% (x Game ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), static_cast<uint32_t>(read_game_master_volume() * 100.0f + 0.5f));
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "%) | Voices ");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), g_pool.count_mixed_voices());
    cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "/");
    append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), g_pool.count_in_use_voices());
    // The volume buttons have equal widths. Draw beside them without putting
    // the next button back on this line in the stock layout.
    const float label_x = volume_up.x + (volume_up.x - volume_start.x) + unit * 0.30f;
    g_ui_draw_label(0, {label_x, volume_up.y + unit * 0.25f}, g_ui_label_buf, 0.0f, 0);

    // Compact LayerMixControls trims (cycle 100% -> 130% -> 60% -> 0% -> 100%)
    auto cycle_trim = [](float v) -> float {
        if (v < 0.30f) return 1.00f;
        if (v < 0.80f) return 0.00f;
        if (v < 1.15f) return 1.30f;
        return 0.60f;
    };
    auto make_trim_btn = [&](const char* prefix, float val, const char* id_tag) {
        g_ui_label_buf[0] = '\0';
        cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), prefix);
        append_u32(g_ui_label_buf, sizeof(g_ui_label_buf), static_cast<uint32_t>(dt_eng::clampf(val, 0.0f, 2.0f) * 100.0f + 0.5f));
        cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), "%###");
        cstr_append(g_ui_label_buf, sizeof(g_ui_label_buf), id_tag);
        return g_ui_paper_button(g_ui_label_buf, 0u, 0u, 0.85f, nullptr);
    };

    DtEngineLayerMix lm = g_pool.get_layer_mix();
    float trk_g = g_pool.get_track_gain();
    bool lm_changed = false;
    bool trk_changed = false;
    if (make_trim_btn("Eng ", lm.combustion_gain, "eng_lm_comb")) {
        lm.combustion_gain = cycle_trim(lm.combustion_gain);
        lm_changed = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (make_trim_btn("Trb ", lm.turbo_gain, "eng_lm_trb")) {
        lm.turbo_gain = cycle_trim(lm.turbo_gain);
        lm_changed = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (make_trim_btn("Cvt ", lm.cvt_gain, "eng_lm_cvt")) {
        lm.cvt_gain = cycle_trim(lm.cvt_gain);
        lm_changed = true;
    }
    if (make_trim_btn("Whl ", lm.gravel_gain, "eng_lm_whl")) {
        lm.gravel_gain = cycle_trim(lm.gravel_gain);
        lm_changed = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (make_trim_btn("Trk ", trk_g, "eng_lm_trk")) {
        trk_g = cycle_trim(trk_g);
        trk_changed = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (make_trim_btn("Sht ", lm.shots_gain, "eng_lm_sht")) {
        lm.shots_gain = cycle_trim(lm.shots_gain);
        lm_changed = true;
    }
    g_ui_same_line(0.0f, unit * 0.35f);
    if (g_ui_paper_button("Reset Mix###eng_lm_rst", 0u, 0u, 0.85f, nullptr)) {
        lm = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        trk_g = 1.0f;
        lm_changed = true;
        trk_changed = true;
    }
    if (lm_changed) {
        g_pool.set_layer_mix(lm);
        dirty = true;
    }
    if (trk_changed) {
        g_pool.set_track_gain(trk_g);
        dirty = true;
    }

    if (dirty) {
        if (g_pool.settings.muted) {
            g_stock_readiness.clear_all();
            clear_audio_stream_buffer();
        }
        save_config();
    }
}

// ============================================================================
// Public Service VTable ("dt.engine_sounds" v1)
// ============================================================================
uint32_t svc_acquire_voice(const char* profile_id) {
    request_bank_async_by_id(profile_id);
    return g_pool.acquire_voice(profile_id, false, 0u);
}
void svc_release_voice(uint32_t handle) { g_pool.release_voice(handle); }
uint8_t svc_set_voice_profile(uint32_t handle, const char* profile_id) {
    request_bank_async_by_id(profile_id);
    return g_pool.set_voice_profile(handle, profile_id) ? 1u : 0u;
}
uint8_t svc_register_custom_bank(const char* profile_id, const char* bank_dir_utf8, const DtEngineVoiceConfig* cfg) {
    if (!profile_id || !profile_id[0] || !cfg) return 0u;
    const int32_t existing = g_pool.find_profile_index(profile_id);
    const bool has_dir = (bank_dir_utf8 != nullptr && bank_dir_utf8[0] != '\0');
    if (existing >= 0) {
        const auto st = g_pool.profile_bank_state(static_cast<uint32_t>(existing));
        if (st != dt_eng_mod::kBankUnloaded || !has_dir || g_pool.profiles[existing].bank_dir[0] != '\0')
            return 0u;
    } else if (g_pool.profile_count >= dt_eng_mod::kMaxEngineProfiles) {
        return 0u;
    }

    // Metadata-only fast check: verify bank directory contains engine_idle_ext.wav without decoding 17 WAVs.
    // Actual PCM decode happens asynchronously on first voice demand (zero startup/spawn hitch).
    if (has_dir && !quick_check_bank_dir_main(bank_dir_utf8)) {
        return 0u;
    }
    if (!g_pool.register_custom_profile(profile_id, bank_dir_utf8, *cfg, nullptr)) {
        return 0u;
    }
    const int32_t pidx = g_pool.find_profile_index(profile_id);
    if (pidx >= 0 && has_dir) {
        // If any voice is already waiting on this upgraded profile, start background load immediately.
        for (uint32_t i = 0; i < dt_eng_mod::kMaxEngineVoices; ++i) {
            if (g_pool.voices[i].in_use && g_pool.voices[i].profile_index == static_cast<uint32_t>(pidx)) {
                request_bank_async_idx(static_cast<uint32_t>(pidx));
                break;
            }
        }
    }
    return 1u;
}
void svc_update_voice(uint32_t handle, const DtEngineVoiceInput* input) {
    if (input) g_pool.update_voice(handle, *input);
}
void svc_trigger_oneshot(uint32_t handle, uint32_t shot_kind, float strength) {
    g_pool.trigger_oneshot(handle, shot_kind, strength);
}
uint8_t svc_get_voice_telemetry(uint32_t handle, DtEngineVoiceTelemetry* out_tel) {
    if (!out_tel) return 0u;
    return g_pool.get_voice_telemetry(handle, *out_tel) ? 1u : 0u;
}
uint32_t svc_get_profile_count() { return g_pool.profile_count; }
const char* svc_get_profile_id(uint32_t index) {
    return (index < g_pool.profile_count && g_pool.profiles[index].valid) ? g_pool.profiles[index].id : nullptr;
}
void svc_set_master_gain(float gain) {
    g_pool.settings.master_gain = dt_eng::clampf(gain, 0.0f, 1.5f);
    if (g_pool.settings.master_gain <= 0.0001f) {
        g_stock_readiness.clear_all();
    }
    save_config(SettingsField::MasterGain);
}
float svc_get_master_gain() { return g_pool.settings.master_gain; }
void svc_set_stock_mode(uint32_t mode) {
    if (mode > DT_ENG_STOCK_REPLACE) return;
    const uint32_t eff = (g_build->audio_mix_block_site == 0u) ? DT_ENG_STOCK_CUSTOM_ONLY : mode;
    g_pool.settings.stock_mode = eff;
    publish_stock_mode();
    save_config(SettingsField::StockMode);
}
uint32_t svc_get_stock_mode() { return g_pool.settings.stock_mode; }
uint32_t svc_get_active_voice_count() { return g_pool.count_in_use_voices(); }
void svc_set_layer_mix(const DtEngineLayerMix* mix) {
    if (!mix) return;
    g_pool.set_layer_mix(*mix);
    save_config(SettingsField::LayerMix);
}
void svc_get_layer_mix(DtEngineLayerMix* out_mix) {
    if (!out_mix) return;
    *out_mix = g_pool.get_layer_mix();
}
void svc_set_track_gain(float gain) {
    g_pool.set_track_gain(gain);
    save_config(SettingsField::TrackGain);
}
float svc_get_track_gain() {
    return g_pool.get_track_gain();
}

const DtEngineSoundsApi g_service_vtable = {
    DT_ENGINE_SOUNDS_API_VERSION,
    sizeof(DtEngineSoundsApi),
    svc_acquire_voice,
    svc_release_voice,
    svc_set_voice_profile,
    svc_register_custom_bank,
    svc_update_voice,
    svc_trigger_oneshot,
    svc_get_voice_telemetry,
    svc_get_profile_count,
    svc_get_profile_id,
    svc_set_master_gain,
    svc_get_master_gain,
    svc_set_stock_mode,
    svc_get_stock_mode,
    svc_get_active_voice_count,
    svc_set_layer_mix,
    svc_get_layer_mix,
    svc_set_track_gain,
    svc_get_track_gain,
};

} // namespace

extern "C" {

int32_t __stdcall DllMain(void* self, uint32_t reason, void*) {
    if (reason == 1u) {
        DisableThreadLibraryCalls(self);
    } else if (reason == 0u) {
        g_pool.stop_all_voices();
        // Never wait on worker threads inside DllMain loader lock; free WAV buffers only if worker already joined.
        if (!g_bank_worker.thread) {
            release_owned_allocs();
        }
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION) return DT_MOD_ERR_INVALID_ARG;
    g_api = api;

    if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27700264Sha)) {
        g_build = &kBuild27700264;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27634278Sha)) {
        g_build = &kBuild27634278;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27601761Sha)) {
        g_build = &kBuild27601761;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27535554Sha)) {
        g_build = &kBuild27535554;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27489676Sha)) {
        g_build = &kBuild27489676;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27427751Sha)) {
        g_build = &kBuild27427751;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27397682Sha)) {
        g_build = &kBuild27397682;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27366926Sha)) {
        g_build = &kBuild27366926;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27314317Sha)) {
        g_build = &kBuild27314317;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27290801Sha)) {
        g_build = &kBuild27290801;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27267753Sha)) {
        g_build = &kBuild27267753;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27184849Sha)) {
        g_build = &kBuild27184849;
    } else if (api->exe_sha256 && dt_eng_mod::str_eq(api->exe_sha256, kBuild27140130Sha)) {
        g_build = &kBuild27140130;
    } else {
        if (api->log) api->log(DT_LOG_WARN, kLogTag, "Unsupported dirttown.exe build; skipping engine-sounds");
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    g_pool.init_builtin_profiles();
    g_stock_readiness.clear_all();
    g_mix_atten.reset();
    g_output_health.reset();
    g_output_log_gate.reset(1800u, 8u);
    g_bank_log_gate.reset(1800u, 24u);
    g_health_log_gate = {};
    g_replace_loss = {};
    g_stock_snapshot = {};
    g_diagnostics_logging = false;
    // Custom vehicle packs run engine synthesis natively inside vehicle-framework; enabling
    // standalone engine-sounds defaults to Replace Stock on supported builds (overridable via
    // settings.engine_sounds.toml and MOD SETTINGS, still with 0 eager startup disk I/O).
    if (g_build->audio_mix_block_site != 0u) {
        g_pool.settings.stock_mode = DT_ENG_STOCK_REPLACE;
        __atomic_store_n(&g_stock_mode_atomic, DT_ENG_STOCK_REPLACE, __ATOMIC_RELEASE);
    }

    const uint32_t td = g_build->sdl_thunk_delta;
    const uint32_t sd = g_build->sdl_slot_delta;

    g_sdl_open_audio = reinterpret_cast<SdlOpenAudioStreamFn>(api->resolve_rva(0x135E550u + td));
    g_sdl_put_audio = reinterpret_cast<SdlPutAudioDataFn>(api->resolve_rva(0x135E730u + td));
    g_sdl_resume_audio = reinterpret_cast<SdlResumeAudioFn>(api->resolve_rva(0x135EBE0u + td));
    g_sdl_get_queued = reinterpret_cast<SdlGetAudioQueuedFn>(api->resolve_rva(0x135CB00u + td));
    g_sdl_clear_audio = reinterpret_cast<SdlClearAudioFn>(api->resolve_rva(0x135BF40u + td));
    g_sdl_destroy_audio = reinterpret_cast<SdlDestroyAudioFn>(api->resolve_rva(0x135C3D0u + td));

    g_sdl_load_file_slot = reinterpret_cast<SdlLoadFileFn*>(api->resolve_rva(0x1AE62B8u + sd));
    g_sdl_save_file_slot = reinterpret_cast<SdlSaveFileFn*>(api->resolve_rva(0x1AE7458u + sd));
    g_sdl_rename_path_slot = reinterpret_cast<SdlRenamePathFn*>(api->resolve_rva(0x1AE6630u + sd));
    g_sdl_free_slot = reinterpret_cast<SdlFreeFn*>(api->resolve_rva(0x1AE6FC0u + sd));
    g_settings_dir = reinterpret_cast<SettingsDirFn>(api->resolve_rva(g_build->settings_dir));
    g_get_settings = reinterpret_cast<GetSettingsFn>(api->resolve_rva(g_build->get_settings));
    g_menu_open_flag = static_cast<const uint8_t*>(api->resolve_rva(g_build->menu_open_flag));

    g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(g_build->ui_draw_label));
    g_ui_paper_button = DtPaperButton::resolve(api->resolve_rva(g_build->ui_paper_button),
        g_build != &kBuild27140130 && g_build != &kBuild27184849);
    g_ui_same_line = reinterpret_cast<UiSameLineFn>(api->resolve_rva(g_build->ui_same_line));
    g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(g_build->ui_cursor));
    g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(g_build->ui_set_cursor));
    g_ui_font_size = reinterpret_cast<UiFontSizeFn>(api->resolve_rva(g_build->ui_font_size));
    if (g_build->audio_mutex_lock != 0u && g_build->audio_mutex_unlock != 0u) {
        g_audio_mutex_lock = reinterpret_cast<AudioMutexLockFn>(api->resolve_rva(g_build->audio_mutex_lock));
        g_audio_mutex_unlock = reinterpret_cast<AudioMutexUnlockFn>(api->resolve_rva(g_build->audio_mutex_unlock));
    }

    uint32_t rc = api->hook_call(
        g_build->update_camera_site, g_build->update_camera_target,
        reinterpret_cast<void*>(&hook_update_camera), &g_orig_update_camera
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_call(
        g_build->scene_post_site, g_build->scene_post_target,
        reinterpret_cast<void*>(&hook_scene_post), &g_orig_scene_post
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        0x135C410u + td, 0x1AE53A8u + sd,
        reinterpret_cast<void*>(&hook_destroy_gpu_device), &g_orig_destroy_gpu
    );
    if (rc != DT_MOD_OK) return rc;

    rc = api->hook_sdl_thunk(
        0x135E690u + td, 0x1AE6488u + sd,
        reinterpret_cast<void*>(&hook_sdl_poll_event), &g_orig_poll_event
    );
    if (rc != DT_MOD_OK) return rc;

    if (g_build->audio_set_cb_site != 0u) {
        rc = api->hook_call(
            g_build->audio_set_cb_site, g_build->audio_set_cb_target,
            reinterpret_cast<void*>(&hook_audio_set_get_callback), &g_orig_audio_set_cb
        );
        if (rc != DT_MOD_OK) return rc;
    }
    if (g_build->audio_mix_block_site != 0u) {
        rc = api->hook_call(
            g_build->audio_mix_block_site, g_build->audio_mix_block_target,
            reinterpret_cast<void*>(&hook_audio_mix_block), &g_orig_audio_mix_block
        );
        if (rc != DT_MOD_OK) return rc;
    }
    if (g_build->sample_engine_target != 0u) {
        rc = api->hook_call(
            g_build->sample_engine_sites[0], g_build->sample_engine_target,
            reinterpret_cast<void*>(&hook_sample_engine), &g_orig_sample_engine
        );
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(
            g_build->sample_engine_sites[1], g_build->sample_engine_target,
            reinterpret_cast<void*>(&hook_sample_engine), nullptr
        );
        if (rc != DT_MOD_OK) return rc;
        rc = api->hook_call(
            g_build->sample_engine_sites[2], g_build->sample_engine_target,
            reinterpret_cast<void*>(&hook_sample_engine), nullptr
        );
        if (rc != DT_MOD_OK) return rc;
    }

    if (DT_HOST_HAS_FIELD(api, register_mod_settings_section) && api->register_mod_settings_section) {
        api->register_mod_settings_section("ENGINE SOUNDS", &on_mod_settings_ui, nullptr);
    }

    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        rc = api->register_service(DT_ENGINE_SOUNDS_SERVICE_NAME, DT_ENGINE_SOUNDS_API_VERSION, &g_service_vtable);
        if (rc != DT_MOD_OK) return rc;
    }

    if (api->log) {
        api->log(DT_LOG_INFO, kLogTag, "Dirt Town Engine Sounds Mod v" DT_ENGINE_SOUNDS_VERSION " initialized (13 profiles / 12 banks, 40 stereo 3D voices, Replace Stock default, dt.engine_sounds v1)");
    }
    return DT_MOD_OK;
}

} // extern "C"
