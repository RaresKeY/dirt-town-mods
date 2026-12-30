/* Dirt Town Native Mod Loader — Runtime Plugin Host (version.dll)
 *
 * Clean-room Win64 freestanding DLL (zero CRT dependencies, zero network imports):
 *   1. Transparently proxies all 17 Windows version.dll exports to System32\version.dll,
 *      and dynamically forwards third-party chainload exports (ModLoaderApi,
 *      ModLoaderNoticeBottom, ModLoaderVersion, ModLoaderMachineDisplay) to loaded
 *      [chainload] modules.
 *   2. Hooks dirttown.exe's PE AddressOfEntryPoint inside DllMain (loader-lock safe).
 *   3. Runs two-stage EntryPoint bootstrap on the main thread outside loader lock before
 *      main(): Phase 1 pre-chainloads configured/auto-discovered third-party sibling DLLs
 *      on pristine .text (bouncing cleanly through EP-hooking loaders); Phase 2 restores
 *      the original entry point, discovers dt_mods/<id>/ and mods/<id>/ native plugins,
 *      chains onto verified pre-existing external E8/E9 call detours, runs post_init
 *      callbacks, and transfers control to dirttown.exe.
 */

#include "../sdk/dt_mod_api.h"
#include "host_core.h"
#include "host_mods_menu.h"
#include "sha256.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {
int _fltused = 0;

using dt_u64_unaligned __attribute__((aligned(1), __may_alias__)) = uint64_t;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
    for (; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t word = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = word;
    for (; i < n; ++i)
        d[i] = b;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    if (d < s || d >= s + n) {
        size_t i = 0;
        for (; i + 8u <= n; i += 8u)
            *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
        for (; i < n; ++i)
            d[i] = s[i];
    } else if (d > s) {
        size_t i = n;
        while (i >= 8u) {
            i -= 8u;
            *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
        }
        while (i > 0u) {
            --i;
            d[i] = s[i];
        }
    }
    return dst;
}
}

namespace {

using namespace dt_host;

using HANDLE = void*;
using HMODULE = void*;
using BOOL = int32_t;
using DWORD = uint32_t;

struct MemoryBasicInfo {
    void* base_address;
    void* allocation_base;
    DWORD allocation_protect;
    uint16_t partition_id;
    uint16_t pad;
    size_t region_size;
    DWORD state;
    DWORD protect;
    DWORD type;
};
static_assert(sizeof(MemoryBasicInfo) == 48);

struct Win32FindDataW {
    DWORD attributes;
    DWORD creation_time[2];
    DWORD last_access_time[2];
    DWORD last_write_time[2];
    DWORD size_high;
    DWORD size_low;
    DWORD reserved0;
    DWORD reserved1;
    char16_t file_name[260];
    char16_t alternate_name[14];
};
static_assert(sizeof(Win32FindDataW) == 592);

struct ByHandleFileInfo {
    DWORD file_attributes;
    DWORD creation_time[2];
    DWORD last_access_time[2];
    DWORD last_write_time[2];
    DWORD volume_serial_number;
    DWORD file_size_high;
    DWORD file_size_low;
    DWORD number_of_links;
    DWORD file_index_high;
    DWORD file_index_low;
};
static_assert(sizeof(ByHandleFileInfo) == 52);

constexpr DWORD kPageReadWrite = 0x04u;
constexpr DWORD kPageExecuteRead = 0x20u;
constexpr DWORD kPageExecuteReadWrite = 0x40u;
constexpr DWORD kMemCommit = 0x1000u;
constexpr DWORD kMemReserve = 0x2000u;
constexpr DWORD kMemRelease = 0x8000u;
constexpr DWORD kMemFree = 0x10000u;
constexpr DWORD kGenericRead = 0x80000000u;
constexpr DWORD kGenericWrite = 0x40000000u;
constexpr DWORD kFileShareRead = 1u;
constexpr DWORD kCreateAlways = 2u;
constexpr DWORD kOpenExisting = 3u;
constexpr DWORD kFileAttrDir = 0x10u;
constexpr DWORD kFileAttrNormal = 0x80u;
constexpr DWORD kLoadWithAlteredSearchPath = 0x00000008u;
constexpr DWORD kErrorAlreadyExists = 183u;

inline HANDLE invalid_handle() {
    return reinterpret_cast<HANDLE>(~uintptr_t{0});
}

#define K32_IMPORT extern "C" __declspec(dllimport)
K32_IMPORT BOOL __stdcall DisableThreadLibraryCalls(HMODULE);
K32_IMPORT HMODULE __stdcall GetModuleHandleW(const char16_t*);
K32_IMPORT DWORD __stdcall GetModuleFileNameW(HMODULE, char16_t*, DWORD);
K32_IMPORT DWORD __stdcall GetSystemDirectoryW(char16_t*, DWORD);
K32_IMPORT HMODULE __stdcall LoadLibraryW(const char16_t*);
K32_IMPORT HMODULE __stdcall LoadLibraryExW(const char16_t*, HANDLE, DWORD);
K32_IMPORT void* __stdcall GetProcAddress(HMODULE, const char*);
K32_IMPORT BOOL __stdcall VirtualProtect(void*, size_t, DWORD, DWORD*);
K32_IMPORT void* __stdcall VirtualAlloc(void*, size_t, DWORD, DWORD);
K32_IMPORT BOOL __stdcall VirtualFree(void*, size_t, DWORD);
K32_IMPORT size_t __stdcall VirtualQuery(const void*, MemoryBasicInfo*, size_t);
K32_IMPORT HANDLE __stdcall GetCurrentProcess(void);
K32_IMPORT DWORD __stdcall GetCurrentProcessId(void);
K32_IMPORT DWORD __stdcall GetLastError(void);
K32_IMPORT HANDLE __stdcall CreateEventW(void*, BOOL, BOOL, const char16_t*);
K32_IMPORT BOOL __stdcall CreateDirectoryW(const char16_t*, void*);
K32_IMPORT BOOL __stdcall FlushInstructionCache(HANDLE, const void*, size_t);
K32_IMPORT HANDLE __stdcall CreateFileW(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
K32_IMPORT BOOL __stdcall ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall CloseHandle(HANDLE);
K32_IMPORT BOOL __stdcall MoveFileExW(const char16_t*, const char16_t*, DWORD);
K32_IMPORT BOOL __stdcall DeleteFileW(const char16_t*);
K32_IMPORT HANDLE __stdcall FindFirstFileExW(const char16_t*, DWORD, void*, DWORD, void*, DWORD);
K32_IMPORT BOOL __stdcall FindNextFileW(HANDLE, void*);
K32_IMPORT BOOL __stdcall FindClose(HANDLE);
K32_IMPORT DWORD __stdcall GetFileAttributesW(const char16_t*);
K32_IMPORT BOOL __stdcall GetFileInformationByHandle(HANDLE, ByHandleFileInfo*);
K32_IMPORT BOOL __stdcall SetFilePointerEx(HANDLE, int64_t, int64_t*, DWORD);

constexpr const char* kVersionNames[17] = {
    "GetFileVersionInfoA",
    "GetFileVersionInfoByHandle",
    "GetFileVersionInfoExA",
    "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA",
    "GetFileVersionInfoSizeExA",
    "GetFileVersionInfoSizeExW",
    "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW",
    "VerFindFileA",
    "VerFindFileW",
    "VerInstallFileA",
    "VerInstallFileW",
    "VerLanguageNameA",
    "VerLanguageNameW",
    "VerQueryValueA",
    "VerQueryValueW",
};

constexpr uint32_t kGraphicsTailCall27700264Rva = 0x120A8E4u;
constexpr uint32_t kGraphicsTailCall27634278Rva = 0x12E2287u;
constexpr uint32_t kGraphicsTailCall27601761Rva = 0x12C0247u;
constexpr uint32_t kGraphicsTailCall27535554Rva = 0x13391A7u;
constexpr uint32_t kGraphicsTailCall27489676Rva = 0x1398007u;
constexpr uint32_t kGraphicsTailTarget27700264Rva = 0x1247890u;
constexpr uint32_t kGraphicsTailTarget27634278Rva = 0x1321A10u;
constexpr uint32_t kGraphicsTailTarget27601761Rva = 0x12FF9D0u;
constexpr uint32_t kGraphicsTailTarget27535554Rva = 0x137C210u;
constexpr uint32_t kGraphicsTailTarget27489676Rva = 0x13DCA50u;
constexpr uint32_t kGraphicsRowHeightOff27700264 = 0x178u;
constexpr uint32_t kGraphicsRowHeightOff27634278 = 0x188u;
constexpr uint32_t kGraphicsRowHeightOff27601761 = 0x188u;
constexpr uint32_t kGraphicsRowHeightOff27535554 = 0x188u;
constexpr uint32_t kGraphicsRowHeightOff27489676 = 0xBCu;
constexpr uint32_t kGraphicsTailCall27427751Rva = 0x13823C7u;
constexpr uint32_t kGraphicsTailTarget27427751Rva = 0x13C6E10u;
constexpr uint32_t kGraphicsRowHeightOff27427751 = 0xBCu;
constexpr uint32_t kGraphicsTailCall27397682Rva = 0x1368947u;
constexpr uint32_t kGraphicsTailTarget27397682Rva = 0x13A5810u;
constexpr uint32_t kGraphicsRowHeightOff27397682 = 0xBCu;
constexpr uint32_t kGraphicsTailCall27366926Rva = 0x12DB447u;
constexpr uint32_t kGraphicsTailTarget27366926Rva = 0x1304E90u;
constexpr uint32_t kGraphicsRowHeightOff27366926 = 0xBCu;
constexpr uint32_t kGraphicsTailCall27314317Rva = 0x1273917u;
constexpr uint32_t kGraphicsTailTarget27314317Rva = 0x129D750u;
constexpr uint32_t kGraphicsRowHeightOff27314317 = 0xBCu;
constexpr uint32_t kGraphicsTailCall27290801Rva = 0x1265017u;
constexpr uint32_t kGraphicsTailTarget27290801Rva = 0x128EE50u;
constexpr uint32_t kGraphicsRowHeightOff27290801 = 0xBCu;

constexpr uint32_t kGraphicsTailCall27267753Rva = 0x1222C57u;
constexpr uint32_t kGraphicsTailTarget27267753Rva = 0x124E650u;
constexpr uint32_t kGraphicsRowHeightOff27267753 = 0xBCu;

constexpr uint32_t kGraphicsTailCall27184849Rva = 0x12D99E7u;
constexpr uint32_t kGraphicsTailTarget27184849Rva = 0x130A2A0u;
constexpr uint32_t kGraphicsRowHeightOff27184849 = 0xC4u;

constexpr uint32_t kGraphicsTailCall27140130Rva = 0x12675AEu;
constexpr uint32_t kGraphicsTailTarget27140130Rva = 0x1297860u;
constexpr uint32_t kGraphicsRowHeightOff27140130 = 0x50u;

struct GraphicsRowRecord {
    DtGraphicsRowFn fn;
    void* user_data;
};

using UiPoint = dt_host_ui::UiPoint;

struct ModSettingsSectionRecord {
    char title[64];
    DtModSettingsSectionFn fn;
    void* user_data;
};

struct ModSettingsBuildTable {
    uint32_t stock_render;
    uint32_t render_sites[4];
    uint32_t title_site;
    uint32_t stock_same_line;
    uint32_t pause_end_card_site;
    uint32_t stock_end_card_body;
    uint32_t async_key_state;
    uint32_t cursor;
    uint32_t set_cursor;
    uint32_t available;
    uint32_t font_size;
    uint32_t draw_label;
    uint32_t paper_button;
    uint32_t modal_setup;
    uint32_t begin_window;
    uint32_t end_window;
    uint32_t begin_card;
    uint32_t end_card;
    uint32_t header;
    uint32_t close_icon;
    uint32_t set_size_constraints;
    uint32_t checkbox;
    uint32_t get_io;
    uint32_t get_window_drawlist;
    uint32_t add_rect_filled;
    uint32_t add_rect;
    uint32_t add_text;
    uint32_t calc_text_size;
    uint32_t dummy;
};

constexpr ModSettingsBuildTable kModSettings27700264 = {
    0x17515B0u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u},
    0x11B1DE9u, 0x171DFC0u,
    0x1189A2Fu, 0x1244FE0u,
    0x2070930u,
    0x171E090u, 0x171E0B0u, 0x171EBF0u, 0x1718CB0u,
    0x120DEA0u, 0x1246060u,
    0x1208F00u, 0x173FA10u, 0x174C330u,
    0x1244100u, 0x1244FC0u, 0x120E050u, 0x1246BD0u,
    0x1718AC0u,
    0x17BE820u, 0x1714FE0u, 0x1718C50u, 0x17780E0u,
    0x1777FD0u, 0x178D900u, 0x1715580u, 0x17AE390u,
};

constexpr ModSettingsBuildTable kModSettings27634278 = {
    0x182BD70u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u},
    0x1286299u, 0x17F8780u,
    0x1260199u, 0x131F220u,
    0x220F8F0u,
    0x17F8850u, 0x17F8870u, 0x17F93B0u, 0x17F3470u,
    0x12E5540u, 0x13202F0u,
    0x12E09C0u, 0x181A1D0u, 0x1826AF0u,
    0x131E340u, 0x131F200u, 0x12E56F0u, 0x1320D50u,
    0x17F3280u,
    0x1898FE0u, 0x17EF7A0u, 0x17F3410u, 0x18528A0u,
    0x1852790u, 0x18680C0u, 0x17EFD40u, 0x1888B50u,
};

constexpr ModSettingsBuildTable kModSettings27601761 = {
    0x1809D30u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u},
    0x12643D9u, 0x17D6740u,
    0x123E491u, 0x12FD1E0u,
    0x21E78F0u,
    0x17D6810u, 0x17D6830u, 0x17D7370u, 0x17D1430u,
    0x12C3500u, 0x12FE2B0u,
    0x12BE980u, 0x17F8190u, 0x1804AB0u,
    0x12FC300u, 0x12FD1C0u, 0x12C36B0u, 0x12FED10u,
    0x17D1240u,
    0x1876FA0u, 0x17CD760u, 0x17D13D0u, 0x1830860u,
    0x1830750u, 0x1846080u, 0x17CDD00u, 0x1866B10u,
};

constexpr ModSettingsBuildTable kModSettings27535554 = {
    0x187C9B0u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u},
    0x12E78E6u, 0x18493C0u,
    0x12B5A91u, 0x1379A20u,
    0x22C58F0u,
    0x1849490u, 0x18494B0u, 0x1849FF0u, 0x18440B0u,
    0x133C440u, 0x137AAF0u,
    0x1337840u, 0x186AE10u, 0x1877730u,
    0x1378B40u, 0x1379A00u, 0x133C5F0u, 0x137B550u,
    0x1843EC0u,
    0x18E9C20u, 0x18403E0u, 0x1844050u, 0x18A34E0u,
    0x18A33D0u, 0x18B8D00u, 0x1840980u, 0x18D9790u,
};

constexpr ModSettingsBuildTable kModSettings27489676 = {
    0x18DC830u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u},
    0x1350320u, 0x18A9240u,
    0x131F564u, 0x13DA260u,
    0x22C18F0u,
    0x18A9310u, 0x18A9330u, 0x18A9E70u, 0x18A3F30u,
    0x139AE40u, 0x13DB330u,
    0x1396580u, 0x18CAC90u, 0x18D75B0u,
    0x13D9380u, 0x13DA240u, 0x139AFF0u, 0x13DBD90u,
    0x18A3D40u,
    0x1949AA0u, 0x18A0260u, 0x18A3ED0u, 0x1903360u,
    0x1903250u, 0x1918B80u, 0x18A0800u, 0x1939610u,
};

constexpr ModSettingsBuildTable kModSettings27427751 = {
    0x18C6470u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u},
    0x133A6E0u, 0x1892E80u,
    0x1309964u, 0x13C4620u,
    0x22A98F0u,
    0x1892F50u, 0x1892F70u, 0x1893AB0u, 0x188DB70u,
    0x1385200u, 0x13C56F0u,
    0x1380940u, 0x18B48D0u, 0x18C11F0u,
    0x13C3740u, 0x13C4600u, 0x13853B0u, 0x13C6150u,
    0x188D980u,
    0x19336E0u, 0x1889EA0u, 0x188DB10u, 0x18ECFA0u,
    0x18ECE90u, 0x19027C0u, 0x188A440u, 0x1923250u,
};

constexpr ModSettingsBuildTable kModSettings27397682 = {
    0x18A4B70u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u},
    0x1320E20u, 0x1871580u,
    0x12F00A4u, 0x13A3020u,
    0x22828F0u,
    0x1871650u, 0x1871670u, 0x18721B0u, 0x186C270u,
    0x136B780u, 0x13A40F0u,
    0x1366EC0u, 0x1892FD0u, 0x189F8F0u,
    0x13A2140u, 0x13A3000u, 0x136B930u, 0x13A4B50u,
    0x186C080u,
    0x1911DE0u, 0x18685A0u, 0x186C210u, 0x18CB6A0u,
    0x18CB590u, 0x18E0EC0u, 0x1868B40u, 0x1901950u,
};

constexpr ModSettingsBuildTable kModSettings27366926 = {
    0x1803730u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u},
    0x1295ED8u, 0x17D0140u,
    0x1267264u, 0x13026A0u,
    0x21BC8F0u,
    0x17D0210u, 0x17D0230u, 0x17D0D70u, 0x17CAE30u,
    0x12DE280u, 0x1303770u,
    0x12D99C0u, 0x17F1B90u, 0x17FE4B0u,
    0x13017C0u, 0x1302680u, 0x12DE430u, 0x13041D0u,
    0x17CAC40u,
    0x18709A0u, 0x17C7160u, 0x17CADD0u, 0x182A260u,
    0x182A150u, 0x183FA80u, 0x17C7700u, 0x1860510u,
};

constexpr ModSettingsBuildTable kModSettings27314317 = {
    0x179C4F0u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u},
    0x1233F69u, 0x1768F00u,
    0x1208EE4u, 0x129AF60u,
    0x21458A8u,
    0x1768FD0u, 0x1768FF0u, 0x1769B30u, 0x1763BF0u,
    0x1276800u, 0x129C030u,
    0x1271E90u, 0x178A950u, 0x1797270u,
    0x129A080u, 0x129AF40u, 0x12769B0u, 0x129CA90u,
    0x1763A00u,
    0x1809760u, 0x175FF20u, 0x1763B90u, 0x17C3020u,
    0x17C2F10u, 0x17D8840u, 0x17604C0u, 0x17F92D0u,
};

constexpr ModSettingsBuildTable kModSettings27290801 = {
    0x178DBF0u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u},
    0x12257A9u, 0x175A600u,
    0x11FA724u, 0x128C660u,
    0x2134898u,
    0x175A6D0u, 0x175A6F0u, 0x175B230u, 0x17552F0u,
    0x1267F00u, 0x128D730u,
    0x1263590u, 0x177C050u, 0x1788970u,
    0x128B780u, 0x128C640u, 0x12680B0u, 0x128E190u,
    0x1755100u,
    0x17FAE60u, 0x1751620u, 0x1755290u, 0x17B4720u,
    0x17B4610u, 0x17C9F40u, 0x1751BC0u, 0x17EA9D0u,
};

constexpr ModSettingsBuildTable kModSettings27267753 = {
    0x174E670u,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u},
    0x11E564Eu, 0x171B080u,
    0x11BE564u, 0x124BE60u,
    0x20ED858u,
    0x171B150u, 0x171B170u, 0x171BCB0u, 0x1715D70u,
    0x1225B40u, 0x124CF30u,
    0x12211D0u, 0x173CAD0u, 0x17493F0u,
    0x124AF80u, 0x124BE40u, 0x1225CF0u, 0x124D990u,
    0x1715B80u,
    0x17BB8E0u, 0x17120A0u, 0x1715D10u, 0x17751A0u,
    0x1775090u, 0x178A9C0u, 0x1712640u, 0x17AB450u,
};

constexpr ModSettingsBuildTable kModSettings27184849 = {
    0x18152F0u,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u},
    0x128F9CBu, 0x17E1D00u,
    0x125CAECu, 0x1307AE0u,
    0x27B86E8u,
    0x17E1DD0u, 0x17E1DF0u, 0x17E2930u, 0x17DC9F0u,
    0x12DDBA0u, 0x1308B90u,
    0x12D8120u, 0x1803750u, 0x1810070u,
    0x1306BF0u, 0x1307AC0u, 0x12DDD50u, 0x13095E0u,
    0x17DC800u,
    0x1882560u, 0x17D8D20u, 0x17DC990u, 0x183BE20u,
    0x183BD10u, 0x1851640u, 0x17D92C0u, 0x18720D0u,
};

constexpr ModSettingsBuildTable kModSettings27140130 = {
    0x17A1FB0u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u},
    0x121D922u, 0x176E9C0u,
    0x11F17FCu, 0x12950A0u,
    0x272D698u,
    0x176EA90u, 0x176EAB0u, 0x176F5F0u, 0x17696B0u,
    0x126B6E0u, 0x1296150u,
    0x1266500u, 0x1790410u, 0x179CD30u,
    0x12941B0u, 0x1295080u, 0x126B890u, 0x1296BA0u,
    0x17694C0u,
    0x180F220u, 0x17659E0u, 0x1769650u, 0x17C8AE0u,
    0x17C89D0u, 0x17DE300u, 0x1765F80u, 0x17FED90u,
};

HMODULE g_self_module = nullptr;
HMODULE g_real_version = nullptr;
HANDLE g_single_instance_event = nullptr;
uint8_t g_saved_ep[14]{};
bool g_ep_hooked = false;

uintptr_t g_exe_base = 0;
uint32_t g_exe_image_size = 0;
char g_exe_sha256[65]{};
char g_exe_commit_id[16]{};
char g_build_id[32]{};
char g_game_dir[kMaxPath]{};
char16_t g_game_dir_w[kMaxPath]{};
char16_t g_exe_path_w[kMaxPath]{};
bool g_phase1_ready = false;
bool g_ep_bounced = false;
uint32_t g_chainload_ok_count = 0u;
uint32_t g_native_load_tid = 0u;

HANDLE g_log_handle = nullptr;
constexpr size_t kBootstrapLogCap = 16384u;
size_t g_log_buf_used = 0u;
uint32_t g_bootstrap_tid = 0u;
uint8_t g_log_buffering = 0u;

inline uint32_t current_win64_tid() {
    uint32_t tid = 0u;
    __asm__ __volatile__("movl %%gs:0x48, %0" : "=r"(tid));
    return tid;
}

inline void* host_valloc(size_t bytes) {
    return VirtualAlloc(nullptr, bytes, kMemCommit | kMemReserve, kPageReadWrite);
}

inline void host_vfree(void* ptr) {
    if (ptr)
        VirtualFree(ptr, 0u, kMemRelease);
}

template <typename T>
struct ScopedVAlloc {
    T* ptr = nullptr;
    explicit ScopedVAlloc(size_t count = 1u)
        : ptr(static_cast<T*>(host_valloc(count * sizeof(T)))) {}
    ~ScopedVAlloc() { host_vfree(ptr); }
    ScopedVAlloc(const ScopedVAlloc&) = delete;
    ScopedVAlloc& operator=(const ScopedVAlloc&) = delete;
    explicit operator bool() const { return ptr != nullptr; }
    T* get() const { return ptr; }
    T* operator->() const { return ptr; }
    T& operator[](size_t i) const { return ptr[i]; }
};

uint8_t* g_trampoline_slab = nullptr;
size_t g_trampoline_used = 0;

size_t g_call_hook_count = 0;
size_t g_sdl_hook_count = 0;
size_t g_jump_hook_count = 0;
size_t g_patch_count = 0;

size_t g_graphics_row_count = 0;
bool g_graphics_tail_hooked = false;
uint32_t g_graphics_row_height_off = kGraphicsRowHeightOff27184849;
bool g_graphics_row_height_indirect = false;

float g_mod_settings_section_heights[kMaxModSettingsSections]{};
size_t g_mod_settings_count = 0;
size_t g_mod_settings_page = 0;
bool g_mod_settings_hooked = false;
bool g_mod_settings_open = false;
bool g_mod_settings_esc_down = false;
bool g_mod_settings_unsupported_logged = false;

using HWND = void*;
using GetForegroundWindowFn = HWND (__stdcall *)();
using GetWindowThreadProcessIdFn = DWORD (__stdcall *)(HWND, DWORD*);
GetForegroundWindowFn g_user32_get_foreground_window = nullptr;
GetWindowThreadProcessIdFn g_user32_get_window_pid = nullptr;
bool g_user32_probed = false;

uint64_t g_service_init_context = 0u;
// Other threads read the immutable prefix while the init thread stages new entries.
size_t g_committed_service_count = 0u;
HMODULE g_chainload_handles[kMaxChainloads]{};
uint8_t g_chainload_states[kMaxChainloads]{};
size_t g_chainload_ready_count = 0;
size_t g_chainload_entry_count = 0;

struct VfsSlotState {
    bool active;
    char target_rel_a[kMaxIsolatedModsDir];
    char16_t target_rel_w[kMaxIsolatedModsDir];
    void* orig[kVfsApiCount];
    uint32_t patched_slots;
    uint32_t patched_modules;
};

// Persistent host tables allocated once via VirtualAlloc during Phase 1 bootstrap
// so version.dll keeps a minimal .data/.bss footprint on disk and in PE headers.
struct HostHeapState {
    char log_buf[kBootstrapLogCap];
    CallHookRecord call_hooks[kMaxHooks];
    SdlHookRecord sdl_hooks[kMaxHooks];
    JumpHookRecord jump_hooks[kMaxHooks];
    PatchRecord patches[kMaxHooks];
    GraphicsRowRecord graphics_rows[kMaxGraphicsRows];
    ModSettingsSectionRecord mod_settings_sections[kMaxModSettingsSections];
    ServiceRegistry services;
    PostInitRegistry post_init;
    ChainloadList chainloads;
    ChainloadEntry chainload_entries[kMaxChainloadInventory];
    VfsSlotState vfs_slots[kMaxChainloads];
    dt_host_ui::ModsMenuState mods_menu;
    HookTransaction tx;
    DiscoveredPlugin plugins[kMaxMods];
    DtHostApi plugin_apis[kMaxMods];
    char plugin_mod_dirs[kMaxMods][kMaxPath];
    char config_buffer[kConfigCapacity];
    char ingame_config_buffer[kConfigCapacity];
    char diag_buffer[kConfigCapacity];
};

HostHeapState* g_heap = nullptr;

inline bool ensure_host_heap() {
    if (__atomic_load_n(&g_heap, __ATOMIC_ACQUIRE) != nullptr)
        return true;
    auto* mem = static_cast<HostHeapState*>(host_valloc(sizeof(HostHeapState)));
    if (!mem)
        return false;
    __atomic_store_n(&g_heap, mem, __ATOMIC_RELEASE);
    return true;
}

inline HostHeapState* try_host_heap() {
    return __atomic_load_n(&g_heap, __ATOMIC_ACQUIRE);
}

inline HostHeapState& host_heap() {
    return *__atomic_load_n(&g_heap, __ATOMIC_ACQUIRE);
}

size_t patch_module_iat_for_vfs_slot(HMODULE mod, size_t slot);

template <size_t Slot>
struct VfsThunks {
    static inline VfsSlotState& slot_state() {
        return host_heap().vfs_slots[Slot];
    }

    static inline void* load_orig(VfsApiId id) {
        return __atomic_load_n(&slot_state().orig[static_cast<size_t>(id)], __ATOMIC_ACQUIRE);
    }

    static HANDLE __stdcall hk_CreateFileW(
        const char16_t* path, DWORD access, DWORD share, void* sa, DWORD disp, DWORD flags, HANDLE tmpl
    ) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE)>(
            load_orig(VfsApiId::CreateFileW)
        );
        if (!fn)
            return invalid_handle();
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, access, share, sa, disp, flags, tmpl);
    }

    static HANDLE __stdcall hk_CreateFileA(
        const char* path, DWORD access, DWORD share, void* sa, DWORD disp, DWORD flags, HANDLE tmpl
    ) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE)>(
            load_orig(VfsApiId::CreateFileA)
        );
        if (!fn)
            return invalid_handle();
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, access, share, sa, disp, flags, tmpl);
    }

    static HANDLE __stdcall hk_CreateFile2(
        const char16_t* path, DWORD access, DWORD share, DWORD disp, void* ext_params
    ) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char16_t*, DWORD, DWORD, DWORD, void*)>(
            load_orig(VfsApiId::CreateFile2)
        );
        if (!fn)
            return invalid_handle();
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, access, share, disp, ext_params);
    }

    static HANDLE __stdcall hk_FindFirstFileW(const char16_t* path, void* find_data) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char16_t*, void*)>(load_orig(VfsApiId::FindFirstFileW));
        if (!fn)
            return invalid_handle();
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, find_data);
    }

    static HANDLE __stdcall hk_FindFirstFileA(const char* path, void* find_data) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char*, void*)>(load_orig(VfsApiId::FindFirstFileA));
        if (!fn)
            return invalid_handle();
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, find_data);
    }

    static HANDLE __stdcall hk_FindFirstFileExW(
        const char16_t* path, DWORD info_lvl, void* find_data, DWORD search_op, void* filter, DWORD flags
    ) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char16_t*, DWORD, void*, DWORD, void*, DWORD)>(
            load_orig(VfsApiId::FindFirstFileExW)
        );
        if (!fn)
            return invalid_handle();
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, info_lvl, find_data, search_op, filter, flags);
    }

    static HANDLE __stdcall hk_FindFirstFileExA(
        const char* path, DWORD info_lvl, void* find_data, DWORD search_op, void* filter, DWORD flags
    ) {
        auto fn = reinterpret_cast<HANDLE(__stdcall*)(const char*, DWORD, void*, DWORD, void*, DWORD)>(
            load_orig(VfsApiId::FindFirstFileExA)
        );
        if (!fn)
            return invalid_handle();
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, info_lvl, find_data, search_op, filter, flags);
    }

    static DWORD __stdcall hk_GetFileAttributesW(const char16_t* path) {
        auto fn = reinterpret_cast<DWORD(__stdcall*)(const char16_t*)>(load_orig(VfsApiId::GetFileAttributesW));
        if (!fn)
            return 0xFFFFFFFFu;
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static DWORD __stdcall hk_GetFileAttributesA(const char* path) {
        auto fn = reinterpret_cast<DWORD(__stdcall*)(const char*)>(load_orig(VfsApiId::GetFileAttributesA));
        if (!fn)
            return 0xFFFFFFFFu;
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static BOOL __stdcall hk_GetFileAttributesExW(const char16_t* path, DWORD info_lvl, void* info) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*, DWORD, void*)>(
            load_orig(VfsApiId::GetFileAttributesExW)
        );
        if (!fn)
            return 0;
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, info_lvl, info);
    }

    static BOOL __stdcall hk_GetFileAttributesExA(const char* path, DWORD info_lvl, void* info) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*, DWORD, void*)>(
            load_orig(VfsApiId::GetFileAttributesExA)
        );
        if (!fn)
            return 0;
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, info_lvl, info);
    }

    static BOOL __stdcall hk_CreateDirectoryW(const char16_t* path, void* sa) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*, void*)>(load_orig(VfsApiId::CreateDirectoryW));
        if (!fn)
            return 0;
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, sa);
    }

    static BOOL __stdcall hk_CreateDirectoryA(const char* path, void* sa) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*, void*)>(load_orig(VfsApiId::CreateDirectoryA));
        if (!fn)
            return 0;
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff, sa);
    }

    static BOOL __stdcall hk_RemoveDirectoryW(const char16_t* path) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*)>(load_orig(VfsApiId::RemoveDirectoryW));
        if (!fn)
            return 0;
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static BOOL __stdcall hk_RemoveDirectoryA(const char* path) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*)>(load_orig(VfsApiId::RemoveDirectoryA));
        if (!fn)
            return 0;
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static BOOL __stdcall hk_DeleteFileW(const char16_t* path) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*)>(load_orig(VfsApiId::DeleteFileW));
        if (!fn)
            return 0;
        char16_t buf[kVfsMaxPath];
        const char16_t* eff = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static BOOL __stdcall hk_DeleteFileA(const char* path) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*)>(load_orig(VfsApiId::DeleteFileA));
        if (!fn)
            return 0;
        char buf[kVfsMaxPath];
        const char* eff = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath)
            ? buf : path;
        return fn(eff);
    }

    static BOOL __stdcall hk_MoveFileW(const char16_t* src, const char16_t* dst) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*, const char16_t*)>(load_orig(VfsApiId::MoveFileW));
        if (!fn)
            return 0;
        char16_t buf_a[kVfsMaxPath];
        char16_t buf_b[kVfsMaxPath];
        const char16_t* es = rewrite_isolated_mods_path_w(src, g_game_dir_w, slot_state().target_rel_w, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char16_t* ed = rewrite_isolated_mods_path_w(dst, g_game_dir_w, slot_state().target_rel_w, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed);
    }

    static BOOL __stdcall hk_MoveFileA(const char* src, const char* dst) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*, const char*)>(load_orig(VfsApiId::MoveFileA));
        if (!fn)
            return 0;
        char buf_a[kVfsMaxPath];
        char buf_b[kVfsMaxPath];
        const char* es = rewrite_isolated_mods_path_a(src, g_game_dir, slot_state().target_rel_a, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char* ed = rewrite_isolated_mods_path_a(dst, g_game_dir, slot_state().target_rel_a, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed);
    }

    static BOOL __stdcall hk_MoveFileExW(const char16_t* src, const char16_t* dst, DWORD flags) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*, const char16_t*, DWORD)>(
            load_orig(VfsApiId::MoveFileExW)
        );
        if (!fn)
            return 0;
        char16_t buf_a[kVfsMaxPath];
        char16_t buf_b[kVfsMaxPath];
        const char16_t* es = rewrite_isolated_mods_path_w(src, g_game_dir_w, slot_state().target_rel_w, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char16_t* ed = rewrite_isolated_mods_path_w(dst, g_game_dir_w, slot_state().target_rel_w, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed, flags);
    }

    static BOOL __stdcall hk_MoveFileExA(const char* src, const char* dst, DWORD flags) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*, const char*, DWORD)>(
            load_orig(VfsApiId::MoveFileExA)
        );
        if (!fn)
            return 0;
        char buf_a[kVfsMaxPath];
        char buf_b[kVfsMaxPath];
        const char* es = rewrite_isolated_mods_path_a(src, g_game_dir, slot_state().target_rel_a, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char* ed = rewrite_isolated_mods_path_a(dst, g_game_dir, slot_state().target_rel_a, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed, flags);
    }

    static BOOL __stdcall hk_CopyFileW(const char16_t* src, const char16_t* dst, BOOL fail_if_exists) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char16_t*, const char16_t*, BOOL)>(
            load_orig(VfsApiId::CopyFileW)
        );
        if (!fn)
            return 0;
        char16_t buf_a[kVfsMaxPath];
        char16_t buf_b[kVfsMaxPath];
        const char16_t* es = rewrite_isolated_mods_path_w(src, g_game_dir_w, slot_state().target_rel_w, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char16_t* ed = rewrite_isolated_mods_path_w(dst, g_game_dir_w, slot_state().target_rel_w, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed, fail_if_exists);
    }

    static BOOL __stdcall hk_CopyFileA(const char* src, const char* dst, BOOL fail_if_exists) {
        auto fn = reinterpret_cast<BOOL(__stdcall*)(const char*, const char*, BOOL)>(
            load_orig(VfsApiId::CopyFileA)
        );
        if (!fn)
            return 0;
        char buf_a[kVfsMaxPath];
        char buf_b[kVfsMaxPath];
        const char* es = rewrite_isolated_mods_path_a(src, g_game_dir, slot_state().target_rel_a, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char* ed = rewrite_isolated_mods_path_a(dst, g_game_dir, slot_state().target_rel_a, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed, fail_if_exists);
    }

    static int32_t __stdcall hk_CopyFile2(const char16_t* src, const char16_t* dst, void* ext_params) {
        auto fn = reinterpret_cast<int32_t(__stdcall*)(const char16_t*, const char16_t*, void*)>(
            load_orig(VfsApiId::CopyFile2)
        );
        if (!fn)
            return static_cast<int32_t>(0x80004005u);
        char16_t buf_a[kVfsMaxPath];
        char16_t buf_b[kVfsMaxPath];
        const char16_t* es = rewrite_isolated_mods_path_w(src, g_game_dir_w, slot_state().target_rel_w, buf_a, kVfsMaxPath)
            ? buf_a : src;
        const char16_t* ed = rewrite_isolated_mods_path_w(dst, g_game_dir_w, slot_state().target_rel_w, buf_b, kVfsMaxPath)
            ? buf_b : dst;
        return fn(es, ed, ext_params);
    }

    static HMODULE __stdcall hk_LoadLibraryW(const char16_t* path) {
        auto fn = reinterpret_cast<HMODULE(__stdcall*)(const char16_t*)>(load_orig(VfsApiId::LoadLibraryW));
        if (!fn)
            return nullptr;
        char16_t buf[kVfsMaxPath];
        const bool rw = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath);
        const char16_t* eff = rw ? buf : path;
        HMODULE child = fn(eff);
        if (child && (rw || is_path_under_isolated_dir_w(eff, g_game_dir_w, slot_state().target_rel_w)))
            patch_module_iat_for_vfs_slot(child, Slot);
        return child;
    }

    static HMODULE __stdcall hk_LoadLibraryA(const char* path) {
        auto fn = reinterpret_cast<HMODULE(__stdcall*)(const char*)>(load_orig(VfsApiId::LoadLibraryA));
        if (!fn)
            return nullptr;
        char buf[kVfsMaxPath];
        const bool rw = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath);
        const char* eff = rw ? buf : path;
        HMODULE child = fn(eff);
        if (child && (rw || is_path_under_isolated_dir_a(eff, g_game_dir, slot_state().target_rel_a)))
            patch_module_iat_for_vfs_slot(child, Slot);
        return child;
    }

    static HMODULE __stdcall hk_LoadLibraryExW(const char16_t* path, HANDLE file, DWORD flags) {
        auto fn = reinterpret_cast<HMODULE(__stdcall*)(const char16_t*, HANDLE, DWORD)>(
            load_orig(VfsApiId::LoadLibraryExW)
        );
        if (!fn)
            return nullptr;
        char16_t buf[kVfsMaxPath];
        const bool rw = rewrite_isolated_mods_path_w(path, g_game_dir_w, slot_state().target_rel_w, buf, kVfsMaxPath);
        const char16_t* eff = rw ? buf : path;
        HMODULE child = fn(eff, file, flags);
        if (child && (flags & 0x62u) == 0u
            && (rw || is_path_under_isolated_dir_w(eff, g_game_dir_w, slot_state().target_rel_w)))
            patch_module_iat_for_vfs_slot(child, Slot);
        return child;
    }

    static HMODULE __stdcall hk_LoadLibraryExA(const char* path, HANDLE file, DWORD flags) {
        auto fn = reinterpret_cast<HMODULE(__stdcall*)(const char*, HANDLE, DWORD)>(
            load_orig(VfsApiId::LoadLibraryExA)
        );
        if (!fn)
            return nullptr;
        char buf[kVfsMaxPath];
        const bool rw = rewrite_isolated_mods_path_a(path, g_game_dir, slot_state().target_rel_a, buf, kVfsMaxPath);
        const char* eff = rw ? buf : path;
        HMODULE child = fn(eff, file, flags);
        if (child && (flags & 0x62u) == 0u
            && (rw || is_path_under_isolated_dir_a(eff, g_game_dir, slot_state().target_rel_a)))
            patch_module_iat_for_vfs_slot(child, Slot);
        return child;
    }
};

#define DT_VFS_SLOT_ROW(S) { \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CreateFileW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CreateFileA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CreateFile2), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_FindFirstFileW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_FindFirstFileA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_FindFirstFileExW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_FindFirstFileExA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_GetFileAttributesW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_GetFileAttributesA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_GetFileAttributesExW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_GetFileAttributesExA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CreateDirectoryW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CreateDirectoryA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_RemoveDirectoryW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_RemoveDirectoryA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_DeleteFileW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_DeleteFileA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_MoveFileW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_MoveFileA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_MoveFileExW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_MoveFileExA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CopyFileW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CopyFileA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_CopyFile2), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_LoadLibraryW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_LoadLibraryA), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_LoadLibraryExW), \
    reinterpret_cast<void*>(&VfsThunks<S>::hk_LoadLibraryExA), \
}

void* const kVfsThunkTable[kMaxChainloads][kVfsApiCount] = {
    DT_VFS_SLOT_ROW(0),  DT_VFS_SLOT_ROW(1),  DT_VFS_SLOT_ROW(2),  DT_VFS_SLOT_ROW(3),
    DT_VFS_SLOT_ROW(4),  DT_VFS_SLOT_ROW(5),  DT_VFS_SLOT_ROW(6),  DT_VFS_SLOT_ROW(7),
    DT_VFS_SLOT_ROW(8),  DT_VFS_SLOT_ROW(9),  DT_VFS_SLOT_ROW(10), DT_VFS_SLOT_ROW(11),
    DT_VFS_SLOT_ROW(12), DT_VFS_SLOT_ROW(13), DT_VFS_SLOT_ROW(14), DT_VFS_SLOT_ROW(15),
};
#undef DT_VFS_SLOT_ROW

bool is_own_vfs_thunk(const void* fn) {
    if (!fn)
        return false;
    for (size_t s = 0u; s < kMaxChainloads; ++s) {
        for (size_t k = 0u; k < kVfsApiCount; ++k) {
            if (kVfsThunkTable[s][k] == fn)
                return true;
        }
    }
    return false;
}

void ensure_isolated_mods_dir_w(const char16_t* game_dir_w, const char16_t* target_rel_w) {
    if (!game_dir_w || !game_dir_w[0] || !target_rel_w || !target_rel_w[0])
        return;
    char16_t cur[kVfsMaxPath];
    size_t len = 0u;
    while (game_dir_w[len] && len + 2u < kVfsMaxPath) {
        cur[len] = game_dir_w[len];
        ++len;
    }
    if (len == 0u || len + 2u >= kVfsMaxPath)
        return;
    if (cur[len - 1u] != u'\\' && cur[len - 1u] != u'/')
        cur[len++] = u'\\';
    size_t i = 0u;
    while (target_rel_w[i] && len + 1u < kVfsMaxPath) {
        while (target_rel_w[i] && target_rel_w[i] != u'\\' && target_rel_w[i] != u'/' && len + 1u < kVfsMaxPath) {
            cur[len++] = target_rel_w[i++];
        }
        cur[len] = 0;
        CreateDirectoryW(cur, nullptr);
        if (target_rel_w[i] == u'\\' || target_rel_w[i] == u'/') {
            if (len + 1u < kVfsMaxPath)
                cur[len++] = u'\\';
            ++i;
        }
    }
}

size_t patch_module_iat_for_vfs_slot(HMODULE mod, size_t slot) {
    auto* heap = try_host_heap();
    if (!heap || slot >= kMaxChainloads || !heap->vfs_slots[slot].active)
        return 0u;
    if (!mod || mod == g_self_module || mod == reinterpret_cast<HMODULE>(g_exe_base))
        return 0u;
    const size_t patched = patch_pe64_iat_for_vfs(
        reinterpret_cast<uint8_t*>(mod),
        0u,
        [slot](VfsApiId id) -> void* {
            return kVfsThunkTable[slot][static_cast<size_t>(id)];
        },
        [](const void* p) -> bool {
            return is_own_vfs_thunk(p);
        },
        [heap, slot](VfsApiId id, void** iat_slot, void* cur, void* thunk) -> bool {
            const size_t idx = static_cast<size_t>(id);
            void* expected = nullptr;
            __atomic_compare_exchange_n(
                &heap->vfs_slots[slot].orig[idx], &expected, cur, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE
            );
            DWORD old_prot = 0u;
            if (!VirtualProtect(iat_slot, sizeof(void*), kPageReadWrite, &old_prot))
                return false;
            __atomic_store_n(iat_slot, thunk, __ATOMIC_RELEASE);
            DWORD tmp_prot = 0u;
            VirtualProtect(iat_slot, sizeof(void*), old_prot, &tmp_prot);
            return true;
        }
    );
    if (patched > 0u) {
        __atomic_add_fetch(&heap->vfs_slots[slot].patched_slots, static_cast<uint32_t>(patched), __ATOMIC_RELAXED);
        __atomic_add_fetch(&heap->vfs_slots[slot].patched_modules, 1u, __ATOMIC_RELAXED);
    }
    return patched;
}
HostUiConfig g_ui_config{};
dt_host_ui::PausePanelLifetime g_pause_panel{};
uint32_t g_unextracted_zip_count = 0u;

void (*g_ms_render_chain[4])() = {};
void (*g_ms_title_same_line_chain)(float, float) = nullptr;
void (*g_ms_pause_end_card_chain)(void*) = nullptr;
dt_host_ui::UiFuncs g_ui_funcs{};

size_t g_plugin_count = 0;

char g_base_config_hash[65]{};
bool g_base_config_valid = false;

void wide_to_utf8(const char16_t* src, char* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0;
    for (size_t i = 0; src && src[i]; ++i) {
        const uint32_t cp = src[i];
        if (cp < 0x80u) {
            if (pos + 1 >= cap)
                break;
            dst[pos++] = static_cast<char>(cp);
        } else if (cp < 0x800u) {
            if (pos + 2 >= cap)
                break;
            dst[pos++] = static_cast<char>(0xC0u | (cp >> 6));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else {
            if (pos + 3 >= cap)
                break;
            dst[pos++] = static_cast<char>(0xE0u | (cp >> 12));
            dst[pos++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    dst[pos] = '\0';
}

void utf8_to_wide(const char* src, char16_t* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0;
    size_t i = 0;
    while (src && src[i] && pos + 1 < cap) {
        const uint8_t c = static_cast<uint8_t>(src[i]);
        if (c < 0x80u) {
            dst[pos++] = c;
            ++i;
        } else if ((c & 0xE0u) == 0xC0u && src[i + 1]) {
            dst[pos++] = static_cast<char16_t>(((c & 0x1Fu) << 6) | (static_cast<uint8_t>(src[i + 1]) & 0x3Fu));
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && src[i + 1] && src[i + 2]) {
            dst[pos++] = static_cast<char16_t>(
                ((c & 0x0Fu) << 12) | ((static_cast<uint8_t>(src[i + 1]) & 0x3Fu) << 6)
                | (static_cast<uint8_t>(src[i + 2]) & 0x3Fu)
            );
            i += 3;
        } else {
            ++i;
        }
    }
    dst[pos] = 0;
}

void flush_bootstrap_log() {
    auto* heap = try_host_heap();
    if (!heap || g_log_buf_used == 0u)
        return;
    heap->log_buf[g_log_buf_used] = '\0';
    if (g_log_handle && g_log_handle != invalid_handle()) {
        DWORD written = 0;
        WriteFile(g_log_handle, heap->log_buf, static_cast<DWORD>(g_log_buf_used), &written, nullptr);
    }
    g_log_buf_used = 0u;
}

void host_log(uint32_t level, const char* tag, const char* msg) {
    char line[768];
    line[0] = '\0';
    const char* lvl = (level == DT_LOG_ERROR) ? "[ERROR] " : (level == DT_LOG_WARN ? "[WARN]  " : "[INFO]  ");
    cstr_append(line, sizeof(line), lvl);
    cstr_append(line, sizeof(line), "[");
    cstr_append(line, sizeof(line), tag ? tag : "host");
    cstr_append(line, sizeof(line), "] ");
    cstr_append(line, sizeof(line), msg ? msg : "");
    cstr_append(line, sizeof(line), "\r\n");
    const size_t len = cstr_len(line);
    auto* heap = try_host_heap();
    if (heap && __atomic_load_n(&g_log_buffering, __ATOMIC_ACQUIRE) != 0u
        && current_win64_tid() == g_bootstrap_tid) {
        if (len + 1u < kBootstrapLogCap) {
            if (g_log_buf_used + len >= kBootstrapLogCap - 1u)
                flush_bootstrap_log();
            memcpy(heap->log_buf + g_log_buf_used, line, len);
            g_log_buf_used += len;
            // Flush immediately on warnings/errors so diagnostics are never lost on crash.
            if (level == DT_LOG_WARN || level == DT_LOG_ERROR)
                flush_bootstrap_log();
            return;
        }
        flush_bootstrap_log();
    }
    if (g_log_handle && g_log_handle != invalid_handle()) {
        DWORD written = 0;
        WriteFile(g_log_handle, line, static_cast<DWORD>(len), &written, nullptr);
    }
}

void* resolve_rva(uint32_t rva) {
    return reinterpret_cast<void*>(g_exe_base + rva);
}

bool write_protected(void* dst, const void* src, size_t len) {
    DWORD old_prot = 0;
    if (!VirtualProtect(dst, len, kPageExecuteReadWrite, &old_prot))
        return false;
    memcpy(dst, src, len);
    DWORD unused = 0;
    VirtualProtect(dst, len, old_prot, &unused);
    FlushInstructionCache(GetCurrentProcess(), dst, len);
    return true;
}

bool write_protected_tx(void* dst, const void* src, size_t len) {
    uint8_t orig[32];
    if (host_heap().tx.active) {
        if (host_heap().tx.write_count >= kMaxTxWrites || len > sizeof(orig)) {
            host_heap().tx.overflowed = true;
            return false;
        }
        memcpy(orig, dst, len);
    }
    if (!write_protected(dst, src, len))
        return false;
    if (host_heap().tx.active)
        host_heap().tx.record_write(dst, orig, len);
    return true;
}

bool allocate_trampoline_slab() {
    if (g_trampoline_slab)
        return true;
    const uintptr_t gran = 0x10000u;
    const uintptr_t max_dist = 0x70000000ull; // Safely inside +/- 2 GiB rel32 reach
    uintptr_t start = (g_exe_base + g_exe_image_size + gran - 1u) & ~(gran - 1u);
    for (uintptr_t addr = start; addr < g_exe_base + max_dist; addr += gran) {
        MemoryBasicInfo mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)))
            break;
        if (mbi.state == kMemFree && mbi.region_size >= kTrampolineCapacity) {
            void* mem = VirtualAlloc(reinterpret_cast<void*>(addr), kTrampolineCapacity,
                                     kMemCommit | kMemReserve, kPageExecuteReadWrite);
            if (mem) {
                g_trampoline_slab = static_cast<uint8_t*>(mem);
                g_trampoline_used = 0;
                return true;
            }
        }
        addr = reinterpret_cast<uintptr_t>(mbi.base_address) + mbi.region_size - gran;
    }
    // Fallback: search downward from exe_base.
    uintptr_t floor = g_exe_base > max_dist ? g_exe_base - max_dist : gran;
    for (uintptr_t addr = (g_exe_base & ~(gran - 1u)) - gran; addr >= floor; addr -= gran) {
        void* mem = VirtualAlloc(reinterpret_cast<void*>(addr), kTrampolineCapacity,
                                 kMemCommit | kMemReserve, kPageExecuteReadWrite);
        if (mem) {
            g_trampoline_slab = static_cast<uint8_t*>(mem);
            g_trampoline_used = 0;
            return true;
        }
        if (addr < gran)
            break;
    }
    return false;
}

void* emit_abs_jump(void* target) {
    if (!g_trampoline_slab || g_trampoline_used + 16 > kTrampolineCapacity)
        return nullptr;
    uint8_t* stub = g_trampoline_slab + g_trampoline_used;
    g_trampoline_used += 16;
    // FF 25 00 00 00 00 <u64 target> (14 bytes, 16-byte aligned)
    stub[0] = 0xFFu;
    stub[1] = 0x25u;
    stub[2] = 0x00u;
    stub[3] = 0x00u;
    stub[4] = 0x00u;
    stub[5] = 0x00u;
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(stub + 6, &t, 8);
    stub[14] = 0xCCu;
    stub[15] = 0xCCu;
    return stub;
}

void* emit_indirect_slot_jump(void* slot_addr) {
    if (!g_trampoline_slab || g_trampoline_used + 16 > kTrampolineCapacity)
        return nullptr;
    uint8_t* stub = g_trampoline_slab + g_trampoline_used;
    g_trampoline_used += 16;
    // 48 B8 <u64 slot_addr>  (mov rax, imm64)
    // FF 20                  (jmp qword ptr [rax])
    // Reads live SDL dynapi slot every time, remaining safe across SDL_InitDynamicAPI.
    stub[0] = 0x48u;
    stub[1] = 0xB8u;
    const uint64_t s = reinterpret_cast<uint64_t>(slot_addr);
    memcpy(stub + 2, &s, 8);
    stub[10] = 0xFFu;
    stub[11] = 0x20u;
    stub[12] = 0xCCu;
    stub[13] = 0xCCu;
    stub[14] = 0xCCu;
    stub[15] = 0xCCu;
    return stub;
}

bool compute_rel32(uintptr_t site_end, uintptr_t target, int32_t& out_rel) {
    const int64_t diff = static_cast<int64_t>(target) - static_cast<int64_t>(site_end);
    if (diff < INT32_MIN || diff > INT32_MAX)
        return false;
    out_rel = static_cast<int32_t>(diff);
    return true;
}

uint32_t api_patch_bytes(uint32_t rva, const uint8_t* expected, const uint8_t* replacement, size_t len) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!expected || !replacement || !rva_range_valid(rva, len, g_exe_image_size) || len > 32u)
        return DT_MOD_ERR_INVALID_ARG;
    if (has_hook_overlap(rva, static_cast<uint32_t>(len),
                         host_heap().call_hooks, g_call_hook_count,
                         host_heap().sdl_hooks, g_sdl_hook_count,
                         host_heap().jump_hooks, g_jump_hook_count,
                         0xFFFFFFFFu, 0xFFFFFFFFu,
                         host_heap().patches, g_patch_count,
                         true))
        return DT_MOD_ERR_CONFLICT;
    auto* site = static_cast<uint8_t*>(resolve_rva(rva));
    bool matches_expected = true;
    bool matches_replacement = true;
    for (size_t i = 0; i < len; ++i) {
        if (site[i] != expected[i])
            matches_expected = false;
        if (site[i] != replacement[i])
            matches_replacement = false;
    }
    if (matches_replacement)
        return DT_MOD_OK;
    for (size_t i = 0; i < g_patch_count; ++i) {
        if (host_heap().patches[i].rva == rva && host_heap().patches[i].length == static_cast<uint32_t>(len))
            return DT_MOD_ERR_CONFLICT;
    }
    if (!matches_expected)
        return DT_MOD_ERR_BYTES_MISMATCH;
    if (g_patch_count >= kMaxHooks)
        return DT_MOD_ERR_LIMIT_REACHED;
    if (!write_protected_tx(site, replacement, len))
        return DT_MOD_ERR_PROTECT_FAILED;
    host_heap().patches[g_patch_count++] = {rva, static_cast<uint32_t>(len)};
    return DT_MOD_OK;
}

bool verify_disk_call_target(uint32_t call_rva, uint8_t opcode, uint32_t expected_target_rva) {
    if (!g_exe_path_w[0] || !g_exe_base || g_exe_image_size < 0x200u)
        return false;
    uint32_t file_off = 0u;
    if (!rva_to_pe_file_offset(
            reinterpret_cast<const uint8_t*>(g_exe_base), g_exe_image_size, call_rva, file_off))
        return false;
    HANDLE h = CreateFileW(g_exe_path_w, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle())
        return false;
    uint8_t disk[5]{};
    DWORD got = 0u;
    int64_t new_pos = 0;
    const bool ok = SetFilePointerEx(h, static_cast<int64_t>(file_off), &new_pos, 0u)
        && ReadFile(h, disk, 5u, &got, nullptr)
        && got == 5u;
    CloseHandle(h);
    return ok && pe_disk_bytes_match_call_target(disk, call_rva, opcode, expected_target_rva);
}

bool is_committed_exec_address(uintptr_t addr) {
    if (!addr)
        return false;
    MemoryBasicInfo mbi{};
    if (VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) == 0)
        return false;
    return mbi.state == kMemCommit && is_exec_mem_protect(mbi.protect);
}

uint32_t api_hook_call(uint32_t call_rva, uint32_t expected_target_rva, void* replacement, void** out_orig) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!replacement || !rva_range_valid(call_rva, 5u, g_exe_image_size))
        return DT_MOD_ERR_INVALID_ARG;
    if (has_hook_overlap(call_rva, 5u,
                         host_heap().call_hooks, g_call_hook_count,
                         host_heap().sdl_hooks, g_sdl_hook_count,
                         host_heap().jump_hooks, g_jump_hook_count,
                         call_rva, 0xFFFFFFFFu,
                         host_heap().patches, g_patch_count))
        return DT_MOD_ERR_CONFLICT;
    auto* site = static_cast<uint8_t*>(resolve_rva(call_rva));
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);

    CallHookRecord* existing = nullptr;
    size_t existing_idx = 0;
    for (size_t i = 0; i < g_call_hook_count; ++i) {
        if (host_heap().call_hooks[i].site_rva == call_rva) {
            existing = &host_heap().call_hooks[i];
            existing_idx = i;
            break;
        }
    }

    void* prev_target = nullptr;
    uint8_t opcode = 0xE8u;
    if (existing) {
        if (existing->expected_target_rva != expected_target_rva)
            return DT_MOD_ERR_BYTES_MISMATCH;
        prev_target = existing->current_target;
        opcode = existing->opcode;
    } else {
        if (g_call_hook_count >= kMaxHooks)
            return DT_MOD_ERR_LIMIT_REACHED;
        if (site[0] != 0xE8u && site[0] != 0xE9u)
            return DT_MOD_ERR_BYTES_MISMATCH;
        opcode = site[0];
        int32_t cur_rel = 0;
        memcpy(&cur_rel, site + 1, 4);
        const uintptr_t cur_target = static_cast<uintptr_t>(static_cast<int64_t>(site_va + 5) + cur_rel);
        const uintptr_t exp_target = g_exe_base + expected_target_rva;
        const bool matches_stock = (cur_target == exp_target);
        if (matches_stock) {
            prev_target = reinterpret_cast<void*>(exp_target);
        } else {
            const bool known_build = is_known_build_id(g_build_id);
            const uintptr_t slab_lo = reinterpret_cast<uintptr_t>(g_trampoline_slab);
            const bool in_own_slab = g_trampoline_slab != nullptr
                && cur_target >= slab_lo && cur_target < slab_lo + kTrampolineCapacity;
            const bool disk_ok = (g_chainload_ok_count > 0u && known_build)
                ? verify_disk_call_target(call_rva, opcode, expected_target_rva)
                : false;
            const bool exec_ok = disk_ok ? is_committed_exec_address(cur_target) : false;
            const ExternalCallDecision dec = decide_external_call_hook(
                false, g_chainload_ok_count > 0u, known_build, disk_ok, exec_ok, in_own_slab
            );
            if (dec != ExternalCallDecision::HookChainExternal)
                return DT_MOD_ERR_BYTES_MISMATCH;
            prev_target = reinterpret_cast<void*>(cur_target);
            char cmsg[192];
            cstr_copy(cmsg, sizeof(cmsg), "Chaining hook_call at RVA 0x");
            // Hex-format call_rva inline without CRT.
            constexpr char kHex[] = "0123456789ABCDEF";
            char hexbuf[9];
            for (int b = 7; b >= 0; --b)
                hexbuf[7 - b] = kHex[(call_rva >> (b * 4)) & 0xFu];
            hexbuf[8] = '\0';
            cstr_append(cmsg, sizeof(cmsg), hexbuf);
            cstr_append(cmsg, sizeof(cmsg), " onto verified external chainload detour");
            host_log(DT_LOG_INFO, "host", cmsg);
        }
    }

    const size_t saved_tramp = g_trampoline_used;
    void* relay = emit_abs_jump(replacement);
    if (!relay)
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    }

    uint8_t patch[5];
    patch[0] = opcode;
    memcpy(patch + 1, &rel, 4);
    if (!write_protected_tx(site, patch, 5)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_PROTECT_FAILED;
    }

    if (out_orig)
        *out_orig = prev_target;
    if (existing) {
        host_heap().tx.record_chain(1u, existing_idx, existing->current_target);
        existing->current_target = replacement;
    } else {
        host_heap().call_hooks[g_call_hook_count++] = {call_rva, expected_target_rva, opcode, replacement};
    }
    return DT_MOD_OK;
}

uint32_t api_hook_sdl_thunk(uint32_t thunk_rva, uint32_t slot_rva, void* replacement, void** out_orig) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!replacement || !rva_range_valid(thunk_rva, 7u, g_exe_image_size)
        || !rva_range_valid(slot_rva, 8u, g_exe_image_size))
        return DT_MOD_ERR_INVALID_ARG;
    if (has_hook_overlap(thunk_rva, 7u,
                         host_heap().call_hooks, g_call_hook_count,
                         host_heap().sdl_hooks, g_sdl_hook_count,
                         host_heap().jump_hooks, g_jump_hook_count,
                         0xFFFFFFFFu, thunk_rva,
                         host_heap().patches, g_patch_count))
        return DT_MOD_ERR_CONFLICT;
    auto* site = static_cast<uint8_t*>(resolve_rva(thunk_rva));
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);
    void* slot_va = resolve_rva(slot_rva);

    SdlHookRecord* existing = nullptr;
    size_t existing_idx = 0;
    for (size_t i = 0; i < g_sdl_hook_count; ++i) {
        if (host_heap().sdl_hooks[i].thunk_rva == thunk_rva) {
            existing = &host_heap().sdl_hooks[i];
            existing_idx = i;
            break;
        }
    }

    const size_t saved_tramp = g_trampoline_used;
    void* prev_target = nullptr;
    if (existing) {
        if (existing->slot_rva != slot_rva)
            return DT_MOD_ERR_CONFLICT;
        prev_target = existing->current_target;
    } else {
        if (g_sdl_hook_count >= kMaxHooks)
            return DT_MOD_ERR_LIMIT_REACHED;
        int32_t exp_rel = 0;
        if (!compute_rel32(site_va + 7, reinterpret_cast<uintptr_t>(slot_va), exp_rel))
            return DT_MOD_ERR_INVALID_ARG;
        uint8_t expected[7] = {0x48u, 0xFFu, 0x25u, 0, 0, 0, 0};
        memcpy(expected + 3, &exp_rel, 4);
        for (int i = 0; i < 7; ++i) {
            if (site[i] != expected[i])
                return DT_MOD_ERR_BYTES_MISMATCH;
        }
        prev_target = emit_indirect_slot_jump(slot_va);
        if (!prev_target)
            return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    }

    void* relay = emit_abs_jump(replacement);
    if (!relay) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    }
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    }

    uint8_t patch[7] = {0xE9u, 0, 0, 0, 0, 0x90u, 0x90u};
    memcpy(patch + 1, &rel, 4);
    if (!write_protected_tx(site, patch, 7)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_PROTECT_FAILED;
    }

    if (out_orig)
        *out_orig = prev_target;
    if (existing) {
        host_heap().tx.record_chain(2u, existing_idx, existing->current_target);
        existing->current_target = replacement;
    } else {
        host_heap().sdl_hooks[g_sdl_hook_count++] = {thunk_rva, slot_rva, replacement};
    }
    return DT_MOD_OK;
}

uint32_t api_hook_jump(uint32_t site_rva, const uint8_t* expected, size_t len, void* replacement, void** out_continue) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!expected || !replacement || len < 5 || len > 32 || !rva_range_valid(site_rva, len, g_exe_image_size))
        return DT_MOD_ERR_INVALID_ARG;
    if (has_hook_overlap(site_rva, static_cast<uint32_t>(len),
                         host_heap().call_hooks, g_call_hook_count,
                         host_heap().sdl_hooks, g_sdl_hook_count,
                         host_heap().jump_hooks, g_jump_hook_count,
                         0xFFFFFFFFu, 0xFFFFFFFFu,
                         host_heap().patches, g_patch_count))
        return DT_MOD_ERR_CONFLICT;
    if (g_jump_hook_count >= kMaxHooks)
        return DT_MOD_ERR_LIMIT_REACHED;
    auto* site = static_cast<uint8_t*>(resolve_rva(site_rva));
    for (size_t i = 0; i < len; ++i) {
        if (site[i] != expected[i])
            return DT_MOD_ERR_BYTES_MISMATCH;
    }
    const size_t saved_tramp = g_trampoline_used;
    void* relay = emit_abs_jump(replacement);
    if (!relay)
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    }

    uint8_t patch[32];
    patch[0] = 0xE9u;
    memcpy(patch + 1, &rel, 4);
    for (size_t i = 5; i < len; ++i)
        patch[i] = 0x90u;
    if (!write_protected_tx(site, patch, len)) {
        g_trampoline_used = saved_tramp;
        return DT_MOD_ERR_PROTECT_FAILED;
    }

    if (out_continue)
        *out_continue = reinterpret_cast<void*>(site_va + len);
    host_heap().jump_hooks[g_jump_hook_count++] = {site_rva, static_cast<uint32_t>(len)};
    return DT_MOD_OK;
}

extern "C" void dt_host_graphics_row_trampoline();
extern "C" void dt_host_graphics_row_trampoline_rbx();
extern "C" void* dt_host_stock_graphics_tail = nullptr;

void rollback_plugin_transaction() {
    if (!host_heap().tx.active)
        return;
    if (host_heap().tx.overflowed)
        host_log(DT_LOG_WARN, "host", "Transaction write/chain buffer overflowed during rollback");
    // Restore bytes in reverse write order so stacked writes unwind cleanly.
    for (size_t i = host_heap().tx.write_count; i > 0; --i) {
        const auto& w = host_heap().tx.writes[i - 1];
        write_protected(w.dst, w.orig_bytes, w.len);
    }
    for (size_t i = host_heap().tx.chain_count; i > 0; --i) {
        const auto& c = host_heap().tx.chains[i - 1];
        if (c.kind == 1u && c.index < host_heap().tx.saved_call_count)
            host_heap().call_hooks[c.index].current_target = c.prev_target;
        else if (c.kind == 2u && c.index < host_heap().tx.saved_sdl_count)
            host_heap().sdl_hooks[c.index].current_target = c.prev_target;
    }
    g_call_hook_count = host_heap().tx.saved_call_count;
    g_sdl_hook_count = host_heap().tx.saved_sdl_count;
    g_jump_hook_count = host_heap().tx.saved_jump_count;
    g_patch_count = host_heap().tx.saved_patch_count;
    g_graphics_row_count = host_heap().tx.saved_graphics_row_count;
    g_mod_settings_count = host_heap().tx.saved_mod_settings_count;
    host_heap().services.rollback_to(host_heap().tx.saved_service_count);
    host_heap().post_init.rollback_to(host_heap().tx.saved_post_init_count);
    g_trampoline_used = host_heap().tx.saved_trampoline_used;
    g_graphics_tail_hooked = host_heap().tx.saved_graphics_tail_hooked;
    g_mod_settings_hooked = host_heap().tx.saved_mod_settings_hooked;
    dt_host_stock_graphics_tail = host_heap().tx.saved_stock_graphics_tail;
    host_heap().tx.commit();
}

bool find_pe_section(const char* sec_name, uint32_t& out_va, uint32_t& out_size) {
    return find_pe_section_in_image(
        reinterpret_cast<const uint8_t*>(g_exe_base), g_exe_image_size, sec_name, out_va, out_size
    );
}

uint32_t api_find_pattern(
    const char* section_name,
    const uint8_t* bytes,
    const uint8_t* mask,
    size_t length,
    uint32_t* out_rva
) {
    if (!out_rva)
        return DT_MOD_ERR_INVALID_ARG;
    *out_rva = 0u;
    if (!section_name || !section_name[0] || cstr_len(section_name) > 8u || !bytes || length == 0u)
        return DT_MOD_ERR_INVALID_ARG;
    uint32_t sec_va = 0u, sec_sz = 0u;
    if (!find_pe_section(section_name, sec_va, sec_sz))
        return DT_MOD_ERR_BYTES_MISMATCH;
    const auto* base = reinterpret_cast<const uint8_t*>(g_exe_base);
    return find_unique_pattern_in_region(base + sec_va, sec_sz, sec_va, bytes, mask, length, out_rva);
}

uint32_t api_find_rdata_string_xref(
    const char* ascii_literal,
    uint32_t* out_ins_rva,
    uint32_t* out_str_rva
) {
    if (out_ins_rva)
        *out_ins_rva = 0u;
    if (out_str_rva)
        *out_str_rva = 0u;
    if (!ascii_literal || !ascii_literal[0] || (!out_ins_rva && !out_str_rva))
        return DT_MOD_ERR_INVALID_ARG;
    uint32_t text_va = 0u, text_sz = 0u, rdata_va = 0u, rdata_sz = 0u;
    if (!find_pe_section(".text", text_va, text_sz) || !find_pe_section(".rdata", rdata_va, rdata_sz))
        return DT_MOD_ERR_BYTES_MISMATCH;
    const auto* base = reinterpret_cast<const uint8_t*>(g_exe_base);
    return find_unique_rdata_string_xref(
        base + text_va, text_sz, text_va,
        base + rdata_va, rdata_sz, rdata_va,
        ascii_literal, out_ins_rva, out_str_rva
    );
}

/* Forwards-compatible fail-closed scanner for the Settings -> Graphics tail call on unknown builds.
 * Anchors on unique "\0Mirrors\0" in .rdata and unique "E8 rel32; 48 8D 0D disp32" referencing it,
 * and classifies the preceding `movl %eax, disp8(%rsi|%rbx)` instruction to select the safe trampoline. */
bool scan_graphics_tail_hook(uint32_t& out_call_rva, uint32_t& out_target_rva,
                             uint32_t& out_row_off, bool& out_indirect, bool& out_use_rbx) {
    out_use_rbx = false;
    uint32_t text_va = 0, text_sz = 0, rdata_va = 0, rdata_sz = 0;
    if (!find_pe_section(".text", text_va, text_sz) || !find_pe_section(".rdata", rdata_va, rdata_sz))
        return false;
    const auto* base = reinterpret_cast<const uint8_t*>(g_exe_base);

    static constexpr char kMirrorsPat[] = "\0Mirrors";
    uint32_t mirrors_rva = 0;
    uint32_t mirrors_hits = 0;
    for (uint32_t off = 0; off + 9u <= rdata_sz; ++off) {
        const uint8_t* p = base + rdata_va + off;
        if (p[0] == 0u && bytes_equal(reinterpret_cast<const char*>(p + 1), kMirrorsPat + 1, 7u) && p[8] == 0u) {
            mirrors_rva = rdata_va + off + 1u;
            ++mirrors_hits;
        }
    }
    if (mirrors_hits != 1u)
        return false;

    uint32_t call_rva = 0;
    uint32_t target_rva = 0;
    uint32_t call_hits = 0;
    for (uint32_t off = 5u; off + 7u <= text_sz; ++off) {
        const uint32_t lea_rva = text_va + off;
        const uint8_t* p = base + lea_rva;
        if (p[0] != 0x48u || p[1] != 0x8Du || p[2] != 0x0Du)
            continue;
        int32_t disp = 0;
        memcpy(&disp, p + 3, 4);
        const int64_t ref = static_cast<int64_t>(lea_rva + 7u) + disp;
        if (ref != static_cast<int64_t>(mirrors_rva))
            continue;
        if (base[lea_rva - 5u] != 0xE8u)
            continue;
        int32_t rel = 0;
        memcpy(&rel, base + lea_rva - 4u, 4);
        const int64_t tgt = static_cast<int64_t>(lea_rva) + rel;
        if (tgt < static_cast<int64_t>(text_va) || tgt >= static_cast<int64_t>(text_va + text_sz))
            continue;
        call_rva = lea_rva - 5u;
        target_rva = static_cast<uint32_t>(tgt);
        ++call_hits;
    }
    if (call_hits != 1u)
        return false;

    bool use_rbx = false;
    if (call_rva < text_va + 3u || !detect_graphics_settings_reg(base + call_rva - 3u, use_rbx))
        return false;

    // Look within 96 bytes after lea rcx, ["Mirrors"] for:
    //   48 8B 84 24 <u32 ptr_slot>  (mov rax, [rsp+ptr_slot])
    //   C4 E3 79 21 00 10           (vinsertps $0x10, (%rax), %xmm0, %xmm0)
    const uint32_t scan_start = call_rva + 12u;
    const uint32_t scan_end = (scan_start + 96u <= text_va + text_sz) ? (scan_start + 96u) : (text_va + text_sz);
    for (uint32_t r = scan_start; r + 14u <= scan_end; ++r) {
        const uint8_t* q = base + r;
        if (q[0] == 0x48u && q[1] == 0x8Bu && q[2] == 0x84u && q[3] == 0x24u
            && q[8] == 0xC4u && q[9] == 0xE3u && q[10] == 0x79u && q[11] == 0x21u
            && q[12] == 0x00u && q[13] == 0x10u) {
            uint32_t slot_off = 0;
            memcpy(&slot_off, q + 4, 4);
            if (slot_off < 0x1000u) {
                out_call_rva = call_rva;
                out_target_rva = target_rva;
                out_row_off = slot_off;
                out_indirect = true;
                out_use_rbx = use_rbx;
                return true;
            }
        }
    }
    return false;
}

uint32_t api_register_graphics_row(DtGraphicsRowFn cb, void* user_data) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!cb)
        return DT_MOD_ERR_INVALID_ARG;
    if (g_graphics_row_count >= kMaxGraphicsRows)
        return DT_MOD_ERR_LIMIT_REACHED;
    if (!g_graphics_tail_hooked) {
        uint32_t call_rva = 0;
        uint32_t target_rva = 0;
        uint32_t row_off = 0;
        bool indirect = false;
        bool use_rbx = false;
        if (cstr_eq(g_build_id, "27700264")) {
            call_rva = kGraphicsTailCall27700264Rva;
            target_rva = kGraphicsTailTarget27700264Rva;
            row_off = kGraphicsRowHeightOff27700264;
            indirect = true;
        } else if (cstr_eq(g_build_id, "27634278")) {
            call_rva = kGraphicsTailCall27634278Rva;
            target_rva = kGraphicsTailTarget27634278Rva;
            row_off = kGraphicsRowHeightOff27634278;
            indirect = true;
        } else if (cstr_eq(g_build_id, "27601761")) {
            call_rva = kGraphicsTailCall27601761Rva;
            target_rva = kGraphicsTailTarget27601761Rva;
            row_off = kGraphicsRowHeightOff27601761;
            indirect = true;
        } else if (cstr_eq(g_build_id, "27535554")) {
            call_rva = kGraphicsTailCall27535554Rva;
            target_rva = kGraphicsTailTarget27535554Rva;
            row_off = kGraphicsRowHeightOff27535554;
            indirect = true;
        } else if (cstr_eq(g_build_id, "27489676")) {
            call_rva = kGraphicsTailCall27489676Rva;
            target_rva = kGraphicsTailTarget27489676Rva;
            row_off = kGraphicsRowHeightOff27489676;
        } else if (cstr_eq(g_build_id, "27427751")) {
            call_rva = kGraphicsTailCall27427751Rva;
            target_rva = kGraphicsTailTarget27427751Rva;
            row_off = kGraphicsRowHeightOff27427751;
        } else if (cstr_eq(g_build_id, "27397682")) {
            call_rva = kGraphicsTailCall27397682Rva;
            target_rva = kGraphicsTailTarget27397682Rva;
            row_off = kGraphicsRowHeightOff27397682;
        } else if (cstr_eq(g_build_id, "27366926")) {
            call_rva = kGraphicsTailCall27366926Rva;
            target_rva = kGraphicsTailTarget27366926Rva;
            row_off = kGraphicsRowHeightOff27366926;
        } else if (cstr_eq(g_build_id, "27314317")) {
            call_rva = kGraphicsTailCall27314317Rva;
            target_rva = kGraphicsTailTarget27314317Rva;
            row_off = kGraphicsRowHeightOff27314317;
            use_rbx = true;
        } else if (cstr_eq(g_build_id, "27290801")) {
            call_rva = kGraphicsTailCall27290801Rva;
            target_rva = kGraphicsTailTarget27290801Rva;
            row_off = kGraphicsRowHeightOff27290801;
            use_rbx = true;
        } else if (cstr_eq(g_build_id, "27267753")) {
            call_rva = kGraphicsTailCall27267753Rva;
            target_rva = kGraphicsTailTarget27267753Rva;
            row_off = kGraphicsRowHeightOff27267753;
            indirect = false;
            use_rbx = true;
        } else if (cstr_eq(g_build_id, "27184849")) {
            call_rva = kGraphicsTailCall27184849Rva;
            target_rva = kGraphicsTailTarget27184849Rva;
            row_off = kGraphicsRowHeightOff27184849;
            indirect = false;
            use_rbx = false;
        } else if (cstr_eq(g_build_id, "27140130")) {
            call_rva = kGraphicsTailCall27140130Rva;
            target_rva = kGraphicsTailTarget27140130Rva;
            row_off = kGraphicsRowHeightOff27140130;
            indirect = false;
            use_rbx = false;
        } else if (scan_graphics_tail_hook(call_rva, target_rva, row_off, indirect, use_rbx)) {
            host_log(DT_LOG_INFO, "host",
                     use_rbx
                         ? "Resolved Settings -> Graphics tail hook via signature fallback on unknown build (RBX)"
                         : "Resolved Settings -> Graphics tail hook via signature fallback on unknown build (RSI)");
        } else {
            host_log(DT_LOG_WARN, "host", "Unsupported build for register_graphics_row (signature scan did not uniquely match)");
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
        }
        if (cstr_eq(g_build_id, "27700264") || cstr_eq(g_build_id, "27634278") || cstr_eq(g_build_id, "27601761") || cstr_eq(g_build_id, "27535554") || cstr_eq(g_build_id, "27489676") || cstr_eq(g_build_id, "27427751") || cstr_eq(g_build_id, "27397682") || cstr_eq(g_build_id, "27366926")) {
            const auto* base = reinterpret_cast<const uint8_t*>(g_exe_base);
            if (!detect_graphics_settings_reg(base + call_rva - 3u, use_rbx) || !use_rbx)
                return DT_MOD_ERR_BYTES_MISMATCH;
        }
        g_graphics_row_height_off = row_off;
        g_graphics_row_height_indirect = indirect;
        void* trampoline = use_rbx
            ? reinterpret_cast<void*>(&dt_host_graphics_row_trampoline_rbx)
            : reinterpret_cast<void*>(&dt_host_graphics_row_trampoline);
        const uint32_t rc = api_hook_call(
            call_rva,
            target_rva,
            trampoline,
            &dt_host_stock_graphics_tail
        );
        if (rc != DT_MOD_OK)
            return rc;
        g_graphics_tail_hooked = true;
    }
    host_heap().graphics_rows[g_graphics_row_count++] = {cb, user_data};
    return DT_MOD_OK;
}

uint32_t save_ingame_config(
    const uint8_t* mod_enabled,
    size_t mod_count,
    const uint8_t* chain_enabled,
    size_t chain_count,
    char* detail_out,
    size_t detail_cap
);
bool export_diagnostics_file(char* detail_out, size_t detail_cap);

void on_mods_open() {
    g_pause_panel.panel_opened();
    g_mod_settings_open = false;
    g_mod_settings_esc_down = false;
}

void set_mod_settings_open_state(bool open) {
    if (open) {
        if (host_heap().mods_menu.open) {
            dt_host_ui::close_mods_menu_discard(
                host_heap().mods_menu, host_heap().plugins, g_plugin_count,
                host_heap().chainload_entries, g_chainload_entry_count
            );
        }
        if (!g_mod_settings_open) {
            g_pause_panel.panel_opened();
            g_mod_settings_esc_down = true; // Require a fresh ESC press after opening.
        }
    }
    g_mod_settings_open = open;
    if (!open)
        g_mod_settings_esc_down = false;
}

bool api_is_mod_settings_open() {
    return g_mod_settings_open;
}

void api_set_mod_settings_open(uint8_t open) {
    if (!open || !g_mod_settings_hooked || g_mod_settings_count == 0) {
        set_mod_settings_open_state(false);
        return;
    }
    set_mod_settings_open_state(true);
}

bool is_game_foreground() {
    if (!g_user32_probed) {
        g_user32_probed = true;
        HMODULE u32 = GetModuleHandleW(u"user32.dll");
        if (u32) {
            g_user32_get_foreground_window = reinterpret_cast<GetForegroundWindowFn>(
                GetProcAddress(u32, "GetForegroundWindow")
            );
            g_user32_get_window_pid = reinterpret_cast<GetWindowThreadProcessIdFn>(
                GetProcAddress(u32, "GetWindowThreadProcessId")
            );
        }
    }
    if (!g_user32_get_foreground_window)
        return true;
    HWND fg = g_user32_get_foreground_window();
    if (!fg)
        return false;
    if (g_user32_get_window_pid) {
        DWORD pid = 0;
        g_user32_get_window_pid(fg, &pid);
        if (pid != 0 && pid != GetCurrentProcessId())
            return false;
    }
    return true;
}

void host_set_suppress_trust_warning(bool suppress) {
    g_ui_config.suppress_trust_warning = suppress;
    host_heap().mods_menu.suppress_trust_warning = suppress;
    uint8_t cur_mods[kMaxMods]{};
    for (size_t i = 0; i < g_plugin_count && i < kMaxMods; ++i)
        cur_mods[i] = host_heap().plugins[i].enabled ? 1u : 0u;
    uint8_t cur_chain[kMaxChainloadInventory]{};
    for (size_t i = 0; i < g_chainload_entry_count && i < kMaxChainloadInventory; ++i)
        cur_chain[i] = host_heap().chainload_entries[i].enabled ? 1u : 0u;
    save_ingame_config(cur_mods, g_plugin_count, cur_chain, g_chainload_entry_count, nullptr, 0u);
}

dt_host_ui::ModsMenuCallbacks host_mods_menu_callbacks() {
    return {
        is_game_foreground,
        on_mods_open,
        save_ingame_config,
        export_diagnostics_file,
        host_set_suppress_trust_warning,
    };
}

__attribute__((noinline))
void draw_mod_settings_menu() {
    const auto& ui = g_ui_funcs;
    if (!ui.modal_setup || !ui.begin_window || !ui.end_window
        || !ui.begin_card || !ui.end_card || !ui.header
        || !ui.cursor || !ui.set_cursor || !ui.available
        || !ui.font_size || !ui.draw_label || !ui.paper_button) {
        return;
    }

    const uint32_t flags = ui.modal_setup();
    const float unit = ui.font_size();
    const float safe_unit = (unit > 1.0f) ? unit : 16.0f;
    float max_width = safe_unit * 37.0f;
    float max_height = safe_unit * 46.0f;
    if (const auto* io = ui.get_io ? static_cast<const uint8_t*>(ui.get_io()) : nullptr) {
        const float viewport_width = *reinterpret_cast<const float*>(io + 0x08u);
        const float viewport_height = *reinterpret_cast<const float*>(io + 0x0Cu);
        if (viewport_width >= 320.0f && viewport_width - 2.0f * safe_unit < max_width)
            max_width = viewport_width - 2.0f * safe_unit;
        if (viewport_height >= 240.0f && viewport_height - 2.0f * safe_unit < max_height)
            max_height = viewport_height - 2.0f * safe_unit;
    }
    if (ui.set_size_constraints)
        ui.set_size_constraints({max_width, 0.0f}, {max_width, max_height}, nullptr, nullptr);
    if (!ui.begin_window("dt_mod_settings", nullptr, flags)) {
        ui.end_window();
        return;
    }

    alignas(16) unsigned char card[64]{};
    ui.begin_card(card, 0u, 0.6f, 1u, 0u);
    const float width = ui.available().x;
    const UiPoint top = ui.cursor();
    ui.header("MOD SETTINGS", width, "Live settings for installed mods. Changes save automatically.", 0u, safe_unit * 1.4f, 4u);
    const UiPoint first_row = ui.cursor();
    if (ui.close_icon) {
        ui.set_cursor({top.x + width - safe_unit * 1.4f, top.y});
        if (ui.close_icon("##close_mod_settings"))
            set_mod_settings_open_state(false);
    }
    ui.set_cursor(first_row);

    // Keep the paper-card padding and footer out of the section budget.
    const float header_units = (first_row.y > top.y) ? ((first_row.y - top.y) / safe_unit) : 5.0f;
    const float body_budget_units = max_height / safe_unit - header_units - 9.0f;
    void* dl = ui.get_window_drawlist ? ui.get_window_drawlist() : nullptr;

    const ModSettingsPagination layout = pack_mod_settings_pages(
        g_mod_settings_section_heights, g_mod_settings_count, body_budget_units
    );
    if (layout.page_count > 0) {
        if (g_mod_settings_page >= layout.page_count)
            g_mod_settings_page = layout.page_count - 1u;
        const ModSettingsPageRange range = layout.pages[g_mod_settings_page];
        const float row_height = safe_unit * 2.1f;

        for (size_t i = range.start; i < range.end; ++i) {
            UiPoint cur = ui.cursor();
            if (i > range.start) {
                // Guard first-frame overshoot if an earlier unmeasured section turned out taller than estimated.
                const float used_units = (cur.y - first_row.y) / safe_unit;
                if (used_units >= body_budget_units - 2.0f)
                    break;
                cur.y += safe_unit * kModSettingsSectionGapUnits;
                ui.set_cursor(cur);
            }
            const float sec_start_y = cur.y;
            const auto& sec = host_heap().mod_settings_sections[i];
            if (sec.title[0] != '\0') {
                using dt_host_ui::abgr;
                dt_host_ui::draw_tinted_banner(
                    ui, dl, width, safe_unit,
                    abgr(232, 224, 200, 155), abgr(132, 118, 96, 150), abgr(36, 30, 24, 255),
                    sec.title, 1u);
            }
            sec.fn(row_height, sec.user_data);

            const float sec_end_y = ui.cursor().y;
            if (sec_end_y > sec_start_y) {
                float measured = (sec_end_y - sec_start_y) / safe_unit;
                if (measured < 1.0f)
                    measured = 1.0f;
                else if (measured > 40.0f)
                    measured = 40.0f;
                const float prev = g_mod_settings_section_heights[i];
                const float delta = (measured > prev) ? (measured - prev) : (prev - measured);
                if (prev <= 0.0f || delta > 0.05f)
                    g_mod_settings_section_heights[i] = measured;
            }
        }
    }

    const UiPoint footer{first_row.x, ui.cursor().y + safe_unit * 0.45f};
    if (dl && ui.add_rect_filled) {
        ui.add_rect_filled(dl, footer, {footer.x + width, footer.y + 1.0f},
            dt_host_ui::abgr(132, 118, 96, 150), 0.0f, 0);
    }
    ui.set_cursor({footer.x, footer.y + safe_unit * 0.55f});
    if (layout.page_count > 1u) {
        const size_t visible_page = g_mod_settings_page;
        if (visible_page > 0u) {
            if (ui.paper_button("Prev###dt_ms_prev", 0u, 0u, 0.7f, nullptr))
                --g_mod_settings_page;
            if (ui.same_line)
                ui.same_line(0.0f, safe_unit * 0.35f);
        }
        char page_buf[32]{};
        cstr_copy(page_buf, sizeof(page_buf), "Page ");
        cstr_append_u32(page_buf, sizeof(page_buf), static_cast<uint32_t>(visible_page + 1u));
        // Unvisited plugin sections have no measured height yet.
        if (!layout.estimated) {
            cstr_append(page_buf, sizeof(page_buf), " / ");
            cstr_append_u32(page_buf, sizeof(page_buf), static_cast<uint32_t>(layout.page_count));
        }
        const UiPoint page_pos = ui.cursor();
        const UiPoint page_text{page_pos.x, page_pos.y + safe_unit * 0.25f};
        float page_lbl_w = dt_host_ui::measure_text(ui, page_buf, safe_unit).x;
        if (dl && ui.add_text) {
            ui.add_text(dl, page_text, dt_host_ui::abgr(74, 66, 54, 255), page_buf, nullptr);
        } else {
            ui.draw_label(0, page_text, page_buf, 0.0f, 0);
            page_lbl_w += safe_unit;
        }
        if (ui.dummy) {
            ui.dummy({page_lbl_w, safe_unit * 1.45f});
            if (ui.same_line)
                ui.same_line(0.0f, safe_unit * 0.50f);
        } else {
            ui.set_cursor({page_pos.x + page_lbl_w + safe_unit * 0.5f, page_pos.y});
        }
        if (visible_page + 1u < layout.page_count) {
            if (ui.paper_button("Next###dt_ms_next", 0u, 0u, 0.7f, nullptr))
                ++g_mod_settings_page;
            if (ui.same_line)
                ui.same_line(0.0f, safe_unit * 0.75f);
        }
    }
    const UiPoint close_pos = ui.cursor();
    const float right_close_x = footer.x + width - safe_unit * 5.0f;
    if (right_close_x > close_pos.x)
        ui.set_cursor({right_close_x, close_pos.y});
    if (ui.paper_button("Close", 0u, 1u, 0.9f, nullptr))
        set_mod_settings_open_state(false);

    ui.end_card(card);
    ui.end_window();
}

void mod_settings_title_hook(float offset, float spacing) {
    g_pause_panel.footer_seen = false;
    g_ms_title_same_line_chain(offset, spacing);
    const auto& ui = g_ui_funcs;
    if (!ui.paper_button || !ui.same_line)
        return;
    if (host_heap().mods_menu.ready) {
        if (ui.paper_button(title_mods_button_label(g_build_id), 0u, 0u, 1.1f, nullptr)) {
            if (host_heap().mods_menu.open) {
                dt_host_ui::close_mods_menu_discard(
                    host_heap().mods_menu, host_heap().plugins, g_plugin_count,
                    host_heap().chainload_entries, g_chainload_entry_count
                );
            } else {
                dt_host_ui::open_mods_menu(
                    host_heap().mods_menu, host_mods_menu_callbacks(),
                    host_heap().plugins, g_plugin_count,
                    host_heap().chainload_entries, g_chainload_entry_count
                );
            }
        }
        ui.same_line(offset, spacing);
    }
    if (g_mod_settings_count > 0) {
        if (ui.paper_button("MOD SETTINGS", 0u, 0u, 1.1f, nullptr))
            set_mod_settings_open_state(!g_mod_settings_open);
        ui.same_line(offset, spacing);
    }
}

void mod_settings_pause_footer_hook(void* card) {
    g_pause_panel.footer_seen = true;
    const auto& ui = g_ui_funcs;
    if (ui.same_line && ui.paper_button && ui.font_size) {
        const float gap = ui.font_size() * 0.65f;
        if (host_heap().mods_menu.ready) {
            ui.same_line(0.0f, gap);
            if (ui.paper_button("MODS", 1u, 0u, 1.1f, nullptr)) {
                if (host_heap().mods_menu.open) {
                    dt_host_ui::close_mods_menu_discard(
                        host_heap().mods_menu, host_heap().plugins, g_plugin_count,
                        host_heap().chainload_entries, g_chainload_entry_count
                    );
                } else {
                    dt_host_ui::open_mods_menu(
                        host_heap().mods_menu, host_mods_menu_callbacks(),
                        host_heap().plugins, g_plugin_count,
                        host_heap().chainload_entries, g_chainload_entry_count
                    );
                }
            }
        }
        if (g_mod_settings_count > 0) {
            ui.same_line(0.0f, gap);
            if (ui.paper_button("MOD SETTINGS", 1u, 0u, 1.1f, nullptr))
                set_mod_settings_open_state(!g_mod_settings_open);
        }
    }
    g_ms_pause_end_card_chain(card);
}

template <size_t Site>
void mod_settings_render_hook() {
    // Stock can consume an entire ESC tap between two async key polls.
    if (g_pause_panel.begin_render(Site)) {
        set_mod_settings_open_state(false);
        if (host_heap().mods_menu.open) {
            dt_host_ui::close_mods_menu_discard(
                host_heap().mods_menu, host_heap().plugins, g_plugin_count,
                host_heap().chainload_entries, g_chainload_entry_count
            );
        }
    }
    if (host_heap().mods_menu.ready) {
        dt_host_ui::tick_and_draw_mods_menu(
            host_heap().mods_menu, g_ui_funcs, host_mods_menu_callbacks(),
            host_heap().plugins, g_plugin_count,
            host_heap().chainload_entries, g_chainload_entry_count,
            g_unextracted_zip_count
        );
    }
    if (!host_heap().mods_menu.open && g_mod_settings_count > 0 && g_mod_settings_open) {
        if (g_ui_funcs.async_key_state && *g_ui_funcs.async_key_state) {
            const bool fg = is_game_foreground();
            const bool esc_down = fg && (((*g_ui_funcs.async_key_state)(0x1B) & 0x8000) != 0); // VK_ESCAPE
            if (esc_down && !g_mod_settings_esc_down)
                set_mod_settings_open_state(false);
            else
                g_mod_settings_esc_down = esc_down;
        }
        if (g_mod_settings_open)
            draw_mod_settings_menu();
    }
    g_pause_panel.end_render();
    g_ms_render_chain[Site]();
}

const ModSettingsBuildTable* ui_profile(const char* id) {
    if (cstr_eq(id, "27700264")) return &kModSettings27700264;
    if (cstr_eq(id, "27634278")) return &kModSettings27634278;
    if (cstr_eq(id, "27601761")) return &kModSettings27601761;
    if (cstr_eq(id, "27535554")) return &kModSettings27535554;
    if (cstr_eq(id, "27489676")) return &kModSettings27489676;
    if (cstr_eq(id, "27427751")) return &kModSettings27427751;
    if (cstr_eq(id, "27397682")) return &kModSettings27397682;
    if (cstr_eq(id, "27366926")) return &kModSettings27366926;
    if (cstr_eq(id, "27314317")) return &kModSettings27314317;
    if (cstr_eq(id, "27290801")) return &kModSettings27290801;
    if (cstr_eq(id, "27267753")) return &kModSettings27267753;
    if (cstr_eq(id, "27184849")) return &kModSettings27184849;
    if (cstr_eq(id, "27140130")) return &kModSettings27140130;
    return nullptr;
}

uint32_t api_translate_ui_render_call(
    const char* source_sha, uint32_t site, uint32_t target, uint32_t* out_site, uint32_t* out_target
) {
    return translate_ui_render_call(ui_profile(resolve_known_build_id(source_sha)), ui_profile(g_build_id),
                                    site, target, out_site, out_target);
}

__attribute__((noinline))
uint32_t ensure_host_ui_hooks_installed() {
    if (g_mod_settings_hooked)
        return DT_MOD_OK;

    const auto* tbl = ui_profile(g_build_id);
    if (!tbl) {
        if (!g_mod_settings_unsupported_logged) {
            g_mod_settings_unsupported_logged = true;
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Skipping built-in MODS / MOD SETTINGS UI hooks on unknown build '");
            cstr_append(msg, sizeof(msg), g_build_id[0] ? g_build_id : "unknown");
            cstr_append(msg, sizeof(msg), "' (no verified UI RVAs; plugins and chainload remain active)");
            host_log(DT_LOG_WARN, "host", msg);
        }
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    auto& ui = g_ui_funcs;
    ui.async_key_state = reinterpret_cast<decltype(ui.async_key_state)>(resolve_rva(tbl->async_key_state));
    ui.same_line = reinterpret_cast<decltype(ui.same_line)>(resolve_rva(tbl->stock_same_line));
    ui.cursor = reinterpret_cast<decltype(ui.cursor)>(resolve_rva(tbl->cursor));
    ui.set_cursor = reinterpret_cast<decltype(ui.set_cursor)>(resolve_rva(tbl->set_cursor));
    ui.available = reinterpret_cast<decltype(ui.available)>(resolve_rva(tbl->available));
    ui.font_size = reinterpret_cast<decltype(ui.font_size)>(resolve_rva(tbl->font_size));
    ui.draw_label = reinterpret_cast<decltype(ui.draw_label)>(resolve_rva(tbl->draw_label));
    ui.paper_button = DtPaperButton::resolve(resolve_rva(tbl->paper_button),
        tbl == &kModSettings27700264 || tbl == &kModSettings27634278 || tbl == &kModSettings27601761 || tbl == &kModSettings27535554 || tbl == &kModSettings27489676 || tbl == &kModSettings27427751 || tbl == &kModSettings27397682 || tbl == &kModSettings27366926 || tbl == &kModSettings27314317 || tbl == &kModSettings27290801 || tbl == &kModSettings27267753);
    ui.modal_setup = reinterpret_cast<decltype(ui.modal_setup)>(resolve_rva(tbl->modal_setup));
    ui.begin_window = reinterpret_cast<decltype(ui.begin_window)>(resolve_rva(tbl->begin_window));
    ui.end_window = reinterpret_cast<decltype(ui.end_window)>(resolve_rva(tbl->end_window));
    ui.begin_card = reinterpret_cast<decltype(ui.begin_card)>(resolve_rva(tbl->begin_card));
    ui.end_card = reinterpret_cast<decltype(ui.end_card)>(resolve_rva(tbl->end_card));
    ui.header = reinterpret_cast<decltype(ui.header)>(resolve_rva(tbl->header));
    ui.close_icon = reinterpret_cast<decltype(ui.close_icon)>(resolve_rva(tbl->close_icon));
    ui.set_size_constraints = reinterpret_cast<decltype(ui.set_size_constraints)>(resolve_rva(tbl->set_size_constraints));
    ui.checkbox = reinterpret_cast<decltype(ui.checkbox)>(resolve_rva(tbl->checkbox));
    ui.get_io = reinterpret_cast<decltype(ui.get_io)>(resolve_rva(tbl->get_io));
    ui.get_window_drawlist = reinterpret_cast<decltype(ui.get_window_drawlist)>(resolve_rva(tbl->get_window_drawlist));
    ui.add_rect_filled = reinterpret_cast<decltype(ui.add_rect_filled)>(resolve_rva(tbl->add_rect_filled));
    ui.add_rect = reinterpret_cast<decltype(ui.add_rect)>(resolve_rva(tbl->add_rect));
    ui.add_text = reinterpret_cast<decltype(ui.add_text)>(resolve_rva(tbl->add_text));
    ui.calc_text_size = reinterpret_cast<decltype(ui.calc_text_size)>(resolve_rva(tbl->calc_text_size));
    ui.dummy = reinterpret_cast<decltype(ui.dummy)>(resolve_rva(tbl->dummy));

    const bool ecke101_vr_loaded = (GetModuleHandleW(u"dirttown-vr.dll") != nullptr);
    constexpr void (*kRenderHooks[4])() = {
        mod_settings_render_hook<0>, mod_settings_render_hook<1>,
        mod_settings_render_hook<2>, mod_settings_render_hook<3>,
    };
    for (size_t i = 0; i < 4; ++i) {
        if (!should_hook_mod_settings_render_site(ecke101_vr_loaded, i)) {
            host_log(
                DT_LOG_INFO,
                "host",
                "dirttown-vr.dll detected; skipping UI render site 1 to preserve VR UI caller check"
            );
            continue;
        }
        const uint32_t rc = api_hook_call(
            tbl->render_sites[i], tbl->stock_render,
            reinterpret_cast<void*>(kRenderHooks[i]),
            reinterpret_cast<void**>(&g_ms_render_chain[i])
        );
        if (rc != DT_MOD_OK)
            return rc;
    }
    uint32_t rc = api_hook_call(
        tbl->title_site, tbl->stock_same_line,
        reinterpret_cast<void*>(&mod_settings_title_hook),
        reinterpret_cast<void**>(&g_ms_title_same_line_chain)
    );
    if (rc != DT_MOD_OK)
        return rc;
    rc = api_hook_call(
        tbl->pause_end_card_site, tbl->stock_end_card_body,
        reinterpret_cast<void*>(&mod_settings_pause_footer_hook),
        reinterpret_cast<void**>(&g_ms_pause_end_card_chain)
    );
    if (rc != DT_MOD_OK)
        return rc;

    g_mod_settings_hooked = true;
    return DT_MOD_OK;
}

uint32_t api_register_mod_settings_section(const char* title, DtModSettingsSectionFn cb, void* user_data) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    if (!cb)
        return DT_MOD_ERR_INVALID_ARG;
    if (g_mod_settings_count >= kMaxModSettingsSections)
        return DT_MOD_ERR_LIMIT_REACHED;

    if (!g_mod_settings_hooked) {
        const uint32_t rc = ensure_host_ui_hooks_installed();
        if (rc != DT_MOD_OK)
            return rc;
        host_log(DT_LOG_INFO, "host", "MOD SETTINGS submenu active in Main Menu and ESC Pause Menu");
    }

    auto& rec = host_heap().mod_settings_sections[g_mod_settings_count++];
    cstr_copy(rec.title, sizeof(rec.title), title ? title : "");
    rec.fn = cb;
    rec.user_data = user_data;
    return DT_MOD_OK;
}

void draw_missing_provider_mod_settings_section(float row_height, void* user_data) {
    const auto* plugin = static_cast<const DiscoveredPlugin*>(user_data);
    const auto& ui = g_ui_funcs;
    if (!plugin || !ui.cursor || !ui.set_cursor || !ui.available || !ui.font_size || !ui.draw_label)
        return;
    const float safe_unit = (ui.font_size() > 1.0f) ? ui.font_size() : 16.0f;
    const float width = ui.available().x;
    void* dl = ui.get_window_drawlist ? ui.get_window_drawlist() : nullptr;
    char detail[256]{};
    format_missing_provider_mod_settings_notice(*plugin, detail, sizeof(detail));
    if (dl && ui.add_rect_filled && ui.add_rect && ui.add_text) {
        dt_host_ui::draw_tinted_banner(
            ui, dl, width, safe_unit,
            dt_host_ui::abgr(248, 232, 198, 220),
            dt_host_ui::abgr(182, 128, 42, 220),
            dt_host_ui::abgr(94, 58, 12, 255),
            detail, 3u
        );
    } else {
        const UiPoint origin = ui.cursor();
        ui.draw_label(0, {origin.x, origin.y + row_height * 0.15f}, detail, width, 0);
        ui.set_cursor({origin.x, origin.y + row_height});
    }
}

void draw_missing_provider_graphics_row(void*, float row_height, void* user_data) {
    const auto* plugin = static_cast<const DiscoveredPlugin*>(user_data);
    const auto& ui = g_ui_funcs;
    if (!plugin || !ui.cursor || !ui.set_cursor || !ui.available || !ui.draw_label)
        return;
    const UiPoint origin = ui.cursor();
    const float width = ui.available().x;
    const float right_width = width * 0.47f;
    const char* label = cstr_eq_ci(plugin->id, "dlss") ? "DLSS"
        : (cstr_eq_ci(plugin->id, "fsr") ? "FSR" : plugin->name);
    char hint[192]{};
    format_missing_provider_graphics_hint(*plugin, hint, sizeof(hint));
    ui.draw_label(2, {origin.x, origin.y + row_height * 0.15f}, label, 0.0f, 0);
    ui.draw_label(0, {origin.x + width - right_width, origin.y + row_height * 0.15f}, hint, right_width, 0);
    ui.set_cursor({origin.x, origin.y + row_height});
}

uint32_t api_register_service(const char* name, uint32_t version, const void* service_ptr) {
    const uint64_t context = __atomic_load_n(&g_service_init_context, __ATOMIC_ACQUIRE);
    const uint32_t owner = service_registration_owner(context, current_win64_tid());
    if (!owner || !host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    return host_heap().services.register_service(name, version, service_ptr, owner);
}

const void* api_query_service(const char* name, uint32_t min_version, uint32_t* out_version) {
    auto* heap = try_host_heap();
    if (!heap)
        return nullptr;
    const uint64_t context = __atomic_load_n(&g_service_init_context, __ATOMIC_ACQUIRE);
    const size_t visible = service_registration_owner(context, current_win64_tid())
        ? heap->services.count : __atomic_load_n(&g_committed_service_count, __ATOMIC_ACQUIRE);
    return heap->services.query_service(name, min_version, out_version, visible);
}

uint32_t api_register_post_init(DtPostInitFn callback, void* user_data) {
    if (!host_heap().tx.active)
        return DT_MOD_ERR_INVALID_ARG;
    return host_heap().post_init.register_callback(callback, user_data);
}

bool read_file_text_w(const char16_t* path, char* out, size_t cap, size_t& out_len) {
    out_len = 0;
    if (!cap)
        return false;
    out[0] = '\0';
    HANDLE h = CreateFileW(path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return false;
    DWORD total = 0;
    while (total + 1 < cap) {
        DWORD got = 0;
        const DWORD want = static_cast<DWORD>(cap - 1 - total);
        if (!ReadFile(h, out + total, want, &got, nullptr) || got == 0)
            break;
        total += got;
    }
    CloseHandle(h);
    out[total] = '\0';
    out_len = total;
    return true;
}

bool read_exact_bytes(HANDLE h, uint8_t* dst, size_t want) {
    size_t done = 0u;
    while (done < want) {
        DWORD got = 0u;
        const size_t rem = want - done;
        const DWORD chunk = rem > 0x100000u ? 0x100000u : static_cast<DWORD>(rem);
        if (!ReadFile(h, dst + done, chunk, &got, nullptr) || got == 0u)
            return false;
        done += got;
    }
    return true;
}

const char* plugin_hold_reason(const char16_t* path) {
    HANDLE h = CreateFileW(path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle()) return nullptr;
    ByHandleFileInfo info{};
    const uint32_t size = GetFileInformationByHandle(h, &info) && !info.file_size_high ? info.file_size_low : 0;
    const bool picker = size == kHeldPickerSize;
    const char* expected = picker ? kHeldPickerSha
        : (uses_expanded_avatar(g_exe_sha256) ? avatar_crash_digest(size) : nullptr);
    bool match = false;
    if (expected) {
        struct HoldBufScratch {
            uint8_t buf[65536];
        };
        ScopedVAlloc<HoldBufScratch> scratch;
        if (scratch) {
            dt_sha256::State hash;
            dt_sha256::init(hash);
            size_t remaining = info.file_size_low;
            while (remaining) {
                const size_t n = remaining < sizeof(scratch->buf) ? remaining : sizeof(scratch->buf);
                if (!read_exact_bytes(h, scratch->buf, n)) break;
                dt_sha256::update(hash, scratch->buf, n);
                remaining -= n;
            }
            char digest[65];
            dt_sha256::final_hex(hash, digest);
            match = !remaining && cstr_eq(digest, expected);
        }
    }
    CloseHandle(h);
    if (!match) return nullptr;
    return picker ? "Resolution Picker file under Nexus quarantine. Disable pending review."
                  : "Update this plugin to prevent an avatar crash on this build";
}

bool read_exe_hash_cache_file(const char16_t* cache_path, ExeHashCacheRecord& out) {
    HANDLE ch = CreateFileW(cache_path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (ch == invalid_handle() || !ch)
        return false;
    uint8_t raw[kExeHashCacheBytes + 1u]{};
    DWORD got = 0u;
    const BOOL ok = ReadFile(ch, raw, static_cast<DWORD>(sizeof(raw)), &got, nullptr);
    CloseHandle(ch);
    if (!ok || got != kExeHashCacheBytes)
        return false;
    return deserialize_exe_hash_cache(raw, got, out);
}

void write_exe_hash_cache_file(const char16_t* cache_path, const char16_t* tmp_path, const ExeHashCacheRecord& rec) {
    uint8_t raw[kExeHashCacheBytes]{};
    serialize_exe_hash_cache(rec, raw);
    HANDLE fh = CreateFileW(tmp_path, kGenericWrite, 0u, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    if (fh == invalid_handle() || !fh)
        return;
    DWORD written = 0u;
    const bool ok = WriteFile(fh, raw, static_cast<DWORD>(sizeof(raw)), &written, nullptr)
                 && written == sizeof(raw);
    CloseHandle(fh);
    if (!ok || !MoveFileExW(tmp_path, cache_path, 0x9u))
        DeleteFileW(tmp_path);
}

bool compute_exe_sha256_cached(const char16_t* exe_path, char out_hex[65], bool& out_cache_hit) {
    out_cache_hit = false;
    HANDLE h = CreateFileW(exe_path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return false;

    static constexpr size_t kReadChunkBytes = 1024u * 1024u; // 1 MiB bulk reads (16x fewer Wine syscalls)
    struct ExeHashScratch {
        uint8_t io_buf[kReadChunkBytes];
        uint8_t tail_buf[kExeHashSampleBytes];
        char cache_u8[kMaxPath];
        char16_t cache_w[kMaxPath];
        char tmp_u8[kMaxPath];
        char16_t tmp_w[kMaxPath];
    };
    ScopedVAlloc<ExeHashScratch> scratch;
    if (!scratch) {
        CloseHandle(h);
        return false;
    }

    ByHandleFileInfo fi{};
    const bool have_info = GetFileInformationByHandle(h, &fi) != 0;
    const uint64_t file_size = have_info
        ? ((static_cast<uint64_t>(fi.file_size_high) << 32) | static_cast<uint64_t>(fi.file_size_low))
        : 0ull;
    const uint64_t last_write_time = have_info
        ? ((static_cast<uint64_t>(fi.last_write_time[1]) << 32) | static_cast<uint64_t>(fi.last_write_time[0]))
        : 0ull;

    ExeHashCacheRecord probe{};
    for (size_t i = 0; i < 8u; ++i)
        probe.magic[i] = kExeHashCacheMagic[i];
    probe.file_size = file_size;
    probe.last_write_time = last_write_time;

    size_t head_len = 0u;
    bool can_cache = false;
    bool need_seek_back = false;

    if (have_info && file_size > 0ull) {
        head_len = (file_size < kExeHashSampleBytes) ? static_cast<size_t>(file_size) : kExeHashSampleBytes;
        if (read_exact_bytes(h, scratch->io_buf, head_len)) {
            if (extract_pe_timestamp_and_checksum(scratch->io_buf, head_len, probe.pe_timestamp, probe.pe_checksum)) {
                dt_sha256::hash_bytes(scratch->io_buf, head_len, probe.head64k_sha256);
                if (file_size <= kExeHashSampleBytes) {
                    memcpy(probe.tail64k_sha256, probe.head64k_sha256, 32u);
                    can_cache = true;
                } else {
                    const int64_t tail_off = static_cast<int64_t>(file_size - kExeHashSampleBytes);
                    if (SetFilePointerEx(h, tail_off, nullptr, 0u)
                        && read_exact_bytes(h, scratch->tail_buf, kExeHashSampleBytes)) {
                        dt_sha256::hash_bytes(scratch->tail_buf, kExeHashSampleBytes, probe.tail64k_sha256);
                        can_cache = true;
                        need_seek_back = true;
                    }
                }
            }
        } else {
            head_len = 0u;
        }
    }

    if (can_cache && g_game_dir[0]) {
        cstr_copy(scratch->cache_u8, sizeof(scratch->cache_u8), g_game_dir);
        if (cstr_append(scratch->cache_u8, sizeof(scratch->cache_u8), "\\.dt_exe_hash.cache")) {
            utf8_to_wide(scratch->cache_u8, scratch->cache_w, kMaxPath);
            ExeHashCacheRecord cached{};
            if (read_exe_hash_cache_file(scratch->cache_w, cached) && exe_hash_cache_matches(cached, probe)) {
                CloseHandle(h);
                dt_sha256::digest_to_hex(cached.full_exe_sha256, out_hex);
                out_cache_hit = true;
                return true;
            }
        }
    }

    // Cache miss or non-cacheable executable: stream full SHA-256 in 1 MiB chunks.
    dt_sha256::State st;
    dt_sha256::init(st);
    uint64_t total_hashed = 0ull;
    if (head_len > 0u) {
        dt_sha256::update(st, scratch->io_buf, head_len);
        total_hashed = head_len;
        if (need_seek_back) {
            if (!SetFilePointerEx(h, static_cast<int64_t>(head_len), nullptr, 0u)) {
                CloseHandle(h);
                return false;
            }
        }
    } else {
        SetFilePointerEx(h, 0, nullptr, 0u);
    }

    if (!have_info || total_hashed < file_size) {
        for (;;) {
            DWORD got = 0u;
            if (!ReadFile(h, scratch->io_buf, static_cast<DWORD>(sizeof(scratch->io_buf)), &got, nullptr) || got == 0u)
                break;
            dt_sha256::update(st, scratch->io_buf, got);
            total_hashed += got;
        }
    }
    CloseHandle(h);

    dt_sha256::final_bytes(st, probe.full_exe_sha256);
    dt_sha256::digest_to_hex(probe.full_exe_sha256, out_hex);

    if (can_cache && total_hashed == file_size && g_game_dir[0]) {
        cstr_copy(scratch->cache_u8, sizeof(scratch->cache_u8), g_game_dir);
        cstr_copy(scratch->tmp_u8, sizeof(scratch->tmp_u8), g_game_dir);
        if (cstr_append(scratch->cache_u8, sizeof(scratch->cache_u8), "\\.dt_exe_hash.cache")
            && cstr_append(scratch->tmp_u8, sizeof(scratch->tmp_u8), "\\.dt_exe_hash.cache.tmp")) {
            utf8_to_wide(scratch->cache_u8, scratch->cache_w, kMaxPath);
            utf8_to_wide(scratch->tmp_u8, scratch->tmp_w, kMaxPath);
            write_exe_hash_cache_file(scratch->cache_w, scratch->tmp_w, probe);
        }
    }
    return true;
}

void config_path(const char* filename, char16_t (&path)[kMaxPath]) {
    char full[kMaxPath];
    cstr_copy(full, sizeof(full), g_game_dir);
    cstr_append(full, sizeof(full), filename);
    utf8_to_wide(full, path, kMaxPath);
}

bool read_base_config(char (&digest)[65]) {
    digest[0] = '\0';
    char16_t path[kMaxPath];
    config_path("\\dt_mods.toml", path);
    size_t size = 0;
    if (!read_file_text_w(path, host_heap().config_buffer, sizeof(host_heap().config_buffer), size)) {
        if (GetFileAttributesW(path) != 0xffffffffu)
            return false;
        size = 0;
        host_heap().config_buffer[0] = '\0';
    }
    if (size == sizeof(host_heap().config_buffer) - 1)
        return false;
    dt_sha256::State hash;
    dt_sha256::init(hash);
    dt_sha256::update(hash, reinterpret_cast<const uint8_t*>(host_heap().config_buffer), size);
    dt_sha256::final_hex(hash, digest);
    return true;
}

bool read_mod_choice(size_t index, DtModChoice* choice) {
    if (index >= g_plugin_count || !choice)
        return false;
    const auto& plugin = host_heap().plugins[index];
    *choice = {plugin.id, plugin.name, static_cast<uint8_t>(plugin.enabled)};
    return true;
}

bool api_read_mod_status(size_t index, DtModStatus* out_status) {
    if (index >= g_plugin_count || !out_status)
        return false;
    populate_mod_status(host_heap().plugins[index], *out_status);
    return true;
}

__attribute__((noinline))
uint32_t save_ingame_config(
    const uint8_t* mod_enabled,
    size_t mod_count,
    const uint8_t* chain_enabled,
    size_t chain_count,
    char* detail_out,
    size_t detail_cap
) {
    if (detail_out && detail_cap)
        detail_out[0] = '\0';
    if ((mod_count > 0u && !mod_enabled) || mod_count != g_plugin_count
        || (chain_count > 0u && !chain_enabled) || chain_count != g_chainload_entry_count) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Invalid mod or chainload choice selection.");
        return DT_MOD_ERR_INVALID_ARG;
    }
    if (mod_count > 0u) {
        const uint32_t val_rc = validate_mod_choices_ex(host_heap().plugins, g_plugin_count, mod_enabled, detail_out, detail_cap);
        if (val_rc != DT_MOD_OK)
            return val_rc;
    }

    if (!g_base_config_valid || !g_base_config_hash[0]) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Base dt_mods.toml was unreadable at startup; restart after fixing it.");
        return DT_MOD_ERR_STALE_CONFIGURATION;
    }
    char current_hash[65];
    if (!read_base_config(current_hash) || !cstr_eq(current_hash, g_base_config_hash)) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Desktop dt_mods.toml changed on disk; restart Dirt Town.");
        return DT_MOD_ERR_STALE_CONFIGURATION;
    }

    // Keep desktop priorities and manual configuration intact. The hash binds
    // these choices to the desktop deployment from which the menu was opened.
    if (!serialize_ingame_toml(
            current_hash,
            host_heap().plugins, mod_count, mod_enabled,
            host_heap().chainload_entries, chain_count, chain_enabled,
            host_heap().ingame_config_buffer, sizeof(host_heap().ingame_config_buffer),
            g_ui_config.suppress_trust_warning)) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "In-game configuration exceeded 64 KiB buffer limit.");
        return DT_MOD_ERR_LIMIT_REACHED;
    }

    struct PathPairScratch {
        char16_t path[kMaxPath];
        char16_t temp[kMaxPath];
    };
    ScopedVAlloc<PathPairScratch> scratch;
    if (!scratch) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Out of memory saving dt_mods.ingame.toml.");
        return DT_MOD_ERR_PROTECT_FAILED;
    }
    config_path("\\dt_mods.ingame.toml", scratch->path);
    config_path("\\dt_mods.ingame.toml.tmp", scratch->temp);
    HANDLE file = CreateFileW(scratch->temp, kGenericWrite, 0, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    if (file == invalid_handle() || !file) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Could not open dt_mods.ingame.toml.tmp for writing.");
        return DT_MOD_ERR_PROTECT_FAILED;
    }
    const auto size = static_cast<DWORD>(cstr_len(host_heap().ingame_config_buffer));
    DWORD written = 0;
    const bool ok = WriteFile(file, host_heap().ingame_config_buffer, size, &written, nullptr) && written == size;
    CloseHandle(file);
    if (!ok || !MoveFileExW(scratch->temp, scratch->path, 0x9u)) { // Replace existing, write through.
        DeleteFileW(scratch->temp);
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Could not save dt_mods.ingame.toml atomically.");
        return DT_MOD_ERR_PROTECT_FAILED;
    }
    for (size_t i = 0; i < mod_count; ++i)
        host_heap().plugins[i].enabled = (mod_enabled[i] != 0u);
    for (size_t i = 0; i < chain_count; ++i)
        host_heap().chainload_entries[i].enabled = (chain_enabled[i] != 0u);
    return DT_MOD_OK;
}

__attribute__((noinline))
bool export_diagnostics_file(char* detail_out, size_t detail_cap) {
    if (detail_out && detail_cap)
        detail_out[0] = '\0';

    DiagnosticsSnapshot snap{};
    snap.host_version = kHostVersion;
    snap.build_id = g_build_id;
    snap.exe_sha256 = g_exe_sha256;
    snap.exe_commit_id = g_exe_commit_id;
    snap.active_hotkey_vk = host_heap().mods_menu.hotkey_vk;
    snap.builtin_mods_menu_enabled = g_ui_config.mods_menu;
    snap.ui_hooks_installed = g_mod_settings_hooked;
    snap.ep_bounced = g_ep_bounced;
    snap.unextracted_zip_count = g_unextracted_zip_count;
    snap.call_hook_count = g_call_hook_count;
    snap.jump_hook_count = g_jump_hook_count;
    snap.sdl_hook_count = g_sdl_hook_count;
    snap.patch_count = g_patch_count;
    snap.graphics_row_count = g_graphics_row_count;
    snap.mod_settings_count = g_mod_settings_count;
    snap.service_count = __atomic_load_n(&g_committed_service_count, __ATOMIC_ACQUIRE);
    snap.post_init_count = host_heap().post_init.count;
    snap.mods = host_heap().plugins;
    snap.mod_count = g_plugin_count;
    snap.chainloads = host_heap().chainload_entries;
    snap.chainload_count = g_chainload_entry_count;

    const size_t report_len = format_diagnostics_report(snap, host_heap().diag_buffer, sizeof(host_heap().diag_buffer));
    if (report_len == 0u) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Could not format diagnostics report.");
        return false;
    }

    struct DiagPathScratch {
        char16_t path[kMaxPath];
        char16_t temp[kMaxPath];
    };
    ScopedVAlloc<DiagPathScratch> scratch;
    if (!scratch) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Out of memory saving dt_diagnostics.txt.");
        return false;
    }
    config_path("\\dt_diagnostics.txt", scratch->path);
    config_path("\\dt_diagnostics.txt.tmp", scratch->temp);
    HANDLE file = CreateFileW(scratch->temp, kGenericWrite, 0, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    if (file == invalid_handle() || !file) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Could not open dt_diagnostics.txt.tmp for writing.");
        return false;
    }
    const auto size = static_cast<DWORD>(report_len);
    DWORD written = 0u;
    const bool ok = WriteFile(file, host_heap().diag_buffer, size, &written, nullptr) && written == size;
    CloseHandle(file);
    if (!ok || !MoveFileExW(scratch->temp, scratch->path, 0x9u)) {
        DeleteFileW(scratch->temp);
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Could not save dt_diagnostics.txt atomically.");
        return false;
    }
    host_log(DT_LOG_INFO, "host", "Exported privacy-scrubbed diagnostics report to dt_diagnostics.txt");
    if (detail_out && detail_cap)
        cstr_copy(detail_out, detail_cap, "Exported dt_diagnostics.txt beside dirttown.exe.");
    return true;
}

uint32_t save_mod_choices_ex(const uint8_t* enabled, size_t count, char* detail_out, size_t detail_cap) {
    if (!enabled || count != g_plugin_count) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Invalid mod choice selection.");
        return DT_MOD_ERR_INVALID_ARG;
    }
    uint8_t cur_chain[kMaxChainloadInventory];
    for (size_t i = 0; i < g_chainload_entry_count && i < kMaxChainloadInventory; ++i)
        cur_chain[i] = host_heap().chainload_entries[i].enabled ? 1u : 0u;
    return save_ingame_config(enabled, count, cur_chain, g_chainload_entry_count, detail_out, detail_cap);
}

uint32_t save_mod_choices(const uint8_t* enabled, size_t count) {
    return save_mod_choices_ex(enabled, count, nullptr, 0);
}

__attribute__((noinline))
void apply_ingame_choices() {
    if (!g_base_config_valid || !g_base_config_hash[0] || g_plugin_count == 0u)
        return;
    struct IngameChoicesScratch {
        DiscoveredPlugin choices[kMaxMods];
        char16_t path[kMaxPath];
        uint8_t enabled[kMaxMods];
    };
    ScopedVAlloc<IngameChoicesScratch> scratch;
    if (!scratch)
        return;
    config_path("\\dt_mods.ingame.toml", scratch->path);
    size_t size = 0;
    if (!read_file_text_w(scratch->path, host_heap().ingame_config_buffer, kConfigCapacity, size)
        || size == 0u || size >= kConfigCapacity - 1u)
        return;
    const char* body = match_ingame_toml_base_hash(host_heap().ingame_config_buffer, g_base_config_hash);
    if (!body)
        return;

    memcpy(scratch->choices, host_heap().plugins, g_plugin_count * sizeof(DiscoveredPlugin));
    parse_dt_mods_toml(body, scratch->choices, g_plugin_count, nullptr, nullptr);
    for (size_t i = 0; i < g_plugin_count; ++i)
        scratch->enabled[i] = scratch->choices[i].enabled ? 1u : 0u;
    const uint32_t vrc = validate_mod_choices(host_heap().plugins, g_plugin_count, scratch->enabled);
    if (vrc != DT_MOD_OK) {
        host_log(DT_LOG_WARN, "host",
                 vrc == DT_MOD_ERR_MISSING_REQUIREMENT
                     ? "Ignoring in-game mod choices with missing required dependency."
                     : "Ignoring conflicting in-game mod choices.");
        return;
    }
    for (size_t i = 0; i < g_plugin_count; ++i)
        host_heap().plugins[i].enabled = scratch->enabled[i] != 0;
}

__attribute__((noinline))
void load_ingame_chainload_overrides() {
    if (!g_base_config_valid || !g_base_config_hash[0])
        return;
    char16_t path[kMaxPath];
    config_path("\\dt_mods.ingame.toml", path);
    size_t size = 0u;
    if (!read_file_text_w(path, host_heap().ingame_config_buffer, kConfigCapacity, size)
        || size == 0u || size >= kConfigCapacity - 1u)
        return;
    if (parse_ingame_toml_chainload(host_heap().ingame_config_buffer, g_base_config_hash, host_heap().chainloads, &g_ui_config))
        host_log(DT_LOG_INFO, "host", "Applied [chainload]/[ui] overrides from dt_mods.ingame.toml");
}

void load_real_version_dll() {
    if (g_real_version)
        return;
    char16_t sysdir[kMaxPath];
    const DWORD len = GetSystemDirectoryW(sysdir, kMaxPath - 16);
    if (!len || len >= kMaxPath - 16)
        return;
    char16_t full[kMaxPath];
    for (DWORD i = 0; i < len; ++i)
        full[i] = sysdir[i];
    static constexpr char16_t suffix[] = u"\\version.dll";
    for (size_t i = 0; i < sizeof(suffix) / sizeof(char16_t); ++i)
        full[len + i] = suffix[i];
    g_real_version = LoadLibraryW(full);
}

bool ends_with_dirttown_exe(const char16_t* path) {
    char utf8[kMaxPath];
    wide_to_utf8(path, utf8, sizeof(utf8));
    const size_t n = cstr_len(utf8);
    const char* base = utf8;
    for (size_t i = 0; i < n; ++i) {
        if (utf8[i] == '\\' || utf8[i] == '/')
            base = utf8 + i + 1;
    }
    return cstr_eq_ci(base, "dirttown.exe");
}

void* find_chainload_proc(const char* symbol_name, const void* self_fn) {
    const size_t ready_count = __atomic_load_n(&g_chainload_ready_count, __ATOMIC_ACQUIRE);
    auto* heap = try_host_heap();
    if (ready_count == 0u || !heap)
        return nullptr;
    return resolve_chainload_symbol(
        heap->chainloads,
        ready_count,
        g_self_module,
        symbol_name,
        self_fn,
        [](size_t i) -> ChainloadState {
            return static_cast<ChainloadState>(__atomic_load_n(&g_chainload_states[i], __ATOMIC_ACQUIRE));
        },
        [](size_t i) -> void* {
            return __atomic_load_n(&g_chainload_handles[i], __ATOMIC_ACQUIRE);
        },
        [](const char* dll_name) -> void* {
            char16_t name_w[kMaxChainloadName];
            utf8_to_wide(dll_name, name_w, kMaxChainloadName);
            return GetModuleHandleW(name_w);
        },
        [](void* mod, const char* sym) -> void* {
            return GetProcAddress(static_cast<HMODULE>(mod), sym);
        }
    );
}

bool file_exists_non_dir_u8(const char* dir_u8, const char* filename_u8) {
    if (!dir_u8 || !dir_u8[0] || !filename_u8 || !filename_u8[0])
        return false;
    char full_u8[kMaxPath];
    char16_t full_w[kMaxPath];
    full_u8[0] = '\0';
    if (!cstr_append(full_u8, sizeof(full_u8), dir_u8)
        || !cstr_append(full_u8, sizeof(full_u8), "\\")
        || !cstr_append(full_u8, sizeof(full_u8), filename_u8)) {
        return false;
    }
    utf8_to_wide(full_u8, full_w, kMaxPath);
    const DWORD attrs = GetFileAttributesW(full_w);
    return attrs != 0xFFFFFFFFu && (attrs & kFileAttrDir) == 0u;
}

void discover_plugins_in_root(PluginRoot root) {
    struct DiscoverScratch {
        char pat_u8[kMaxPath];
        char16_t pat_w[kMaxPath];
        Win32FindDataW fd;
        char json_buf[kMaxJsonBytes];
        char mpath_u8[kMaxPath];
        char16_t mpath_w[kMaxPath];
        DiscoveredPlugin parsed;
    };
    ScopedVAlloc<DiscoverScratch> scratch;
    if (!scratch)
        return;
    const char* root_name = plugin_root_dirname(root);
    cstr_copy(scratch->pat_u8, sizeof(scratch->pat_u8), g_game_dir);
    cstr_append(scratch->pat_u8, sizeof(scratch->pat_u8), "\\");
    cstr_append(scratch->pat_u8, sizeof(scratch->pat_u8), root_name);
    cstr_append(scratch->pat_u8, sizeof(scratch->pat_u8), "\\*");
    utf8_to_wide(scratch->pat_u8, scratch->pat_w, kMaxPath);

    HANDLE find = FindFirstFileExW(scratch->pat_w, 1u, &scratch->fd, 0u, nullptr, 0u);
    if (find == invalid_handle() || !find)
        return;

    do {
        if ((scratch->fd.attributes & kFileAttrDir) == 0) {
            char fname[128];
            wide_to_utf8(scratch->fd.file_name, fname, sizeof(fname));
            if (is_zip_filename(fname))
                ++g_unextracted_zip_count;
            continue;
        }
        char dir_id[64];
        wide_to_utf8(scratch->fd.file_name, dir_id, sizeof(dir_id));
        if (!is_safe_segment(dir_id))
            continue;

        cstr_copy(scratch->mpath_u8, sizeof(scratch->mpath_u8), g_game_dir);
        cstr_append(scratch->mpath_u8, sizeof(scratch->mpath_u8), "\\");
        cstr_append(scratch->mpath_u8, sizeof(scratch->mpath_u8), root_name);
        cstr_append(scratch->mpath_u8, sizeof(scratch->mpath_u8), "\\");
        cstr_append(scratch->mpath_u8, sizeof(scratch->mpath_u8), dir_id);
        cstr_append(scratch->mpath_u8, sizeof(scratch->mpath_u8), "\\mod.json");
        utf8_to_wide(scratch->mpath_u8, scratch->mpath_w, kMaxPath);

        size_t jlen = 0;
        if (!read_file_text_w(scratch->mpath_w, scratch->json_buf, sizeof(scratch->json_buf), jlen) || jlen == 0)
            continue;
        if (jlen >= sizeof(scratch->json_buf) - 1) {
            char msg[200];
            cstr_copy(msg, sizeof(msg), "Skipping oversized mod.json (>64 KiB): ");
            cstr_append(msg, sizeof(msg), root_name);
            cstr_append(msg, sizeof(msg), "/");
            cstr_append(msg, sizeof(msg), dir_id);
            host_log(DT_LOG_WARN, "host", msg);
            continue;
        }

        if (cstr_len(scratch->json_buf) != jlen || !parse_plugin_manifest(scratch->json_buf, dir_id, scratch->parsed, root)) {
            if (find_json_member(scratch->json_buf, "plugin")) {
                char msg[240];
                cstr_copy(msg, sizeof(msg), "Invalid or oversized native manifest fields in mod.json for ");
                cstr_append(msg, sizeof(msg), dir_id);
                host_log(DT_LOG_WARN, "host", msg);
            }
            continue;
        }

        if (should_skip_superseded_plugin(scratch->parsed.id, g_ui_config.mods_menu)) {
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Skipping superseded legacy plugin '");
            cstr_append(msg, sizeof(msg), scratch->parsed.id);
            cstr_append(msg, sizeof(msg), "' in ");
            cstr_append(msg, sizeof(msg), root_name);
            cstr_append(msg, sizeof(msg), "/ (built-in MODS menu active; set [ui] mods_menu = false to use legacy plugin)");
            host_log(DT_LOG_INFO, "host", msg);
            continue;
        }

        const PluginAddResult add_res = add_discovered_plugin(host_heap().plugins, g_plugin_count, scratch->parsed, kMaxMods);
        if (add_res == PluginAddResult::SkippedDuplicate) {
            const char* winner_root = root_name;
            for (size_t k = 0; k < g_plugin_count; ++k) {
                if (cstr_eq_ci(host_heap().plugins[k].id, scratch->parsed.id)) {
                    winner_root = plugin_root_dirname(host_heap().plugins[k].root);
                    break;
                }
            }
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Skipping duplicate plugin '");
            cstr_append(msg, sizeof(msg), scratch->parsed.id);
            cstr_append(msg, sizeof(msg), "' in ");
            cstr_append(msg, sizeof(msg), root_name);
            cstr_append(msg, sizeof(msg), "/ (using ");
            cstr_append(msg, sizeof(msg), winner_root);
            cstr_append(msg, sizeof(msg), "/)");
            host_log(DT_LOG_INFO, "host", msg);
        } else if (add_res == PluginAddResult::CapacityReached) {
            char msg[200];
            cstr_copy(msg, sizeof(msg), "Plugin discovery capacity reached (256); skipping ");
            cstr_append(msg, sizeof(msg), root_name);
            cstr_append(msg, sizeof(msg), "/");
            cstr_append(msg, sizeof(msg), scratch->parsed.id);
            host_log(DT_LOG_WARN, "host", msg);
        }
    } while (FindNextFileW(find, &scratch->fd));
    FindClose(find);
}

bool file_has_own_host_signature_w(const char16_t* path_w) {
    if (!path_w || !path_w[0])
        return false;
    HANDLE h = CreateFileW(path_w, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle())
        return false;
    struct ScanSigScratch {
        uint8_t scan_buf[16384];
    };
    ScopedVAlloc<ScanSigScratch> scratch;
    if (!scratch) {
        CloseHandle(h);
        return false;
    }
    constexpr size_t kMaxScanBytes = 16u * 1024u * 1024u;
    size_t scanned = 0u;
    OwnHostSignatureMatcher matcher{};
    while (scanned < kMaxScanBytes && !matcher.matched) {
        DWORD got = 0u;
        if (!ReadFile(h, scratch->scan_buf, sizeof(scratch->scan_buf), &got, nullptr) || got == 0u)
            break;
        matcher.feed(scratch->scan_buf, got);
        scanned += got;
    }
    CloseHandle(h);
    return matcher.matched;
}

void auto_discover_chainload_dlls() {
    constexpr size_t kMaxAutoCandidates = kMaxChainloadInventory;
    struct AutoDiscoverScratch {
        char pat_u8[kMaxPath];
        char16_t pat_w[kMaxPath];
        Win32FindDataW fd;
        char candidates[kMaxAutoCandidates][kMaxChainloadName];
    };
    ScopedVAlloc<AutoDiscoverScratch> scratch;
    if (!scratch)
        return;
    cstr_copy(scratch->pat_u8, sizeof(scratch->pat_u8), g_game_dir);
    cstr_append(scratch->pat_u8, sizeof(scratch->pat_u8), "\\dt_chainload_*.dll");
    utf8_to_wide(scratch->pat_u8, scratch->pat_w, kMaxPath);

    HANDLE find = FindFirstFileExW(scratch->pat_w, 1u, &scratch->fd, 0u, nullptr, 0u);
    if (!find || find == invalid_handle())
        return;

    size_t cand_count = 0u;
    do {
        if (scratch->fd.attributes & kFileAttrDir)
            continue;
        char name_u8[kMaxChainloadName];
        wide_to_utf8(scratch->fd.file_name, name_u8, sizeof(name_u8));
        if (!is_auto_chainload_filename(name_u8))
            continue;
        if (cand_count < kMaxAutoCandidates) {
            cstr_copy(scratch->candidates[cand_count], sizeof(scratch->candidates[cand_count]), name_u8);
            ++cand_count;
        }
    } while (FindNextFileW(find, &scratch->fd));
    FindClose(find);

    // Insertion-sort candidates case-insensitively for deterministic load order across filesystems.
    for (size_t i = 1u; i < cand_count; ++i) {
        char key[kMaxChainloadName];
        cstr_copy(key, sizeof(key), scratch->candidates[i]);
        size_t j = i;
        while (j > 0u && cstr_cmp_ci(key, scratch->candidates[j - 1u]) < 0) {
            cstr_copy(scratch->candidates[j], sizeof(scratch->candidates[j]), scratch->candidates[j - 1u]);
            --j;
        }
        cstr_copy(scratch->candidates[j], sizeof(scratch->candidates[j]), key);
    }

    for (size_t i = 0u; i < cand_count; ++i) {
        bool already_enabled = false;
        for (size_t k = 0; k < host_heap().chainloads.count; ++k) {
            if (cstr_eq_ci(host_heap().chainloads.names[k], scratch->candidates[i])) {
                already_enabled = true;
                break;
            }
        }
        if (already_enabled) {
            upsert_chainload_entry(
                host_heap().chainload_entries, g_chainload_entry_count,
                scratch->candidates[i], true, true, ChainloadEntryStatus::Pending
            );
            continue;
        }
        if (!host_heap().chainloads.auto_discover) {
            upsert_chainload_entry(
                host_heap().chainload_entries, g_chainload_entry_count,
                scratch->candidates[i], false, true, ChainloadEntryStatus::Disabled, "auto_discover = false"
            );
            continue;
        }
        if (host_heap().chainloads.is_disabled(scratch->candidates[i])) {
            upsert_chainload_entry(
                host_heap().chainload_entries, g_chainload_entry_count,
                scratch->candidates[i], false, true, ChainloadEntryStatus::Disabled, "Disabled for this launch"
            );
            continue;
        }
        const size_t prev_count = host_heap().chainloads.count;
        if (host_heap().chainloads.add_auto_discovered(scratch->candidates[i]) && host_heap().chainloads.count > prev_count) {
            upsert_chainload_entry(
                host_heap().chainload_entries, g_chainload_entry_count,
                scratch->candidates[i], true, true, ChainloadEntryStatus::Pending
            );
            char msg[200];
            cstr_copy(msg, sizeof(msg), "Auto-discovered chainload DLL: ");
            cstr_append(msg, sizeof(msg), scratch->candidates[i]);
            host_log(DT_LOG_INFO, "host", msg);
        } else {
            upsert_chainload_entry(
                host_heap().chainload_entries, g_chainload_entry_count,
                scratch->candidates[i], false, true, ChainloadEntryStatus::Disabled, "Chainload slot capacity reached"
            );
        }
    }
}

void set_chainload_inventory_status(const char* name, ChainloadEntryStatus status, const char* detail) {
    for (size_t i = 0; i < g_chainload_entry_count; ++i) {
        if (cstr_eq_ci(host_heap().chainload_entries[i].name, name)) {
            host_heap().chainload_entries[i].status = status;
            if (detail)
                cstr_copy(host_heap().chainload_entries[i].detail, sizeof(host_heap().chainload_entries[i].detail), detail);
            return;
        }
    }
}

} // namespace

extern "C" {

void* dt_version_procs[17]{};
void* dt_ep_address = nullptr;
extern void dt_host_ep_phase2_trampoline();

const void* ModLoaderApi(int version) {
    const uint32_t native_tid = __atomic_load_n(&g_native_load_tid, __ATOMIC_ACQUIRE);
    if (!should_forward_mod_loader_api(native_tid, current_win64_tid()))
        return nullptr;
    const auto fn = reinterpret_cast<const void* (*)(int)>(
        find_chainload_proc("ModLoaderApi", reinterpret_cast<const void*>(&ModLoaderApi))
    );
    return fn ? fn(version) : nullptr;
}

float ModLoaderNoticeBottom(void) {
    const auto fn = reinterpret_cast<float (*)(void)>(
        find_chainload_proc("ModLoaderNoticeBottom", reinterpret_cast<const void*>(&ModLoaderNoticeBottom))
    );
    return fn ? fn() : 0.0f;
}

const char* ModLoaderVersion(void) {
    const auto fn = reinterpret_cast<const char* (*)(void)>(
        find_chainload_proc("ModLoaderVersion", reinterpret_cast<const void*>(&ModLoaderVersion))
    );
    return fn ? fn() : nullptr;
}

int ModLoaderMachineDisplay(const char* record, char* out, uint32_t n) {
    const auto fn = reinterpret_cast<int (*)(const char*, char*, uint32_t)>(
        find_chainload_proc("ModLoaderMachineDisplay", reinterpret_cast<const void*>(&ModLoaderMachineDisplay))
    );
    return fn ? fn(record, out, n) : 0;
}

void* dt_resolve_version_export(uint32_t idx) {
    if (idx >= 17u)
        return nullptr;
    if (!g_real_version)
        load_real_version_dll();
    if (!g_real_version)
        return nullptr;
    void* fn = GetProcAddress(g_real_version, kVersionNames[idx]);
    dt_version_procs[idx] = fn;
    return fn;
}

void dt_host_dispatch_graphics_rows(void* settings_ptr, const uint8_t* caller_rsp) {
    auto* heap = try_host_heap();
    if (!heap)
        return;
    float row_height = 0.0f;
    if (caller_rsp) {
        if (g_graphics_row_height_indirect) {
            const float* ptr = nullptr;
            memcpy(&ptr, caller_rsp + g_graphics_row_height_off, sizeof(ptr));
            if (ptr)
                row_height = *ptr;
        } else {
            memcpy(&row_height, caller_rsp + g_graphics_row_height_off, sizeof(float));
        }
    }
    for (size_t i = 0; i < g_graphics_row_count; ++i)
        heap->graphics_rows[i].fn(settings_ptr, row_height, heap->graphics_rows[i].user_data);
}

uint32_t dt_host_bootstrap_phase1() {
    g_phase1_ready = false;
    g_ep_bounced = false;
    g_chainload_ok_count = 0u;

    // 1. Pre-warm real System32\version.dll exports cleanly outside DllMain loader lock.
    load_real_version_dll();
    for (uint32_t i = 0; i < 17u; ++i)
        dt_resolve_version_export(i);

    struct Phase1Scratch {
        char16_t primary_path_w[kMaxPath];
        char log_path_u8[kMaxPath];
        char16_t log_path_w[kMaxPath];
        char chain_u8[kMaxPath];
        char16_t chain_w[kMaxPath];
    };
    ScopedVAlloc<Phase1Scratch> scratch;
    if (!scratch) {
        if (g_ep_hooked && dt_ep_address) {
            write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
            g_ep_hooked = false;
        }
        return 0u;
    }

    // 2. Guard against an older runtime host copy chainloading this DLL: if another
    //    version.dll module is already loaded in this process and carries our host
    //    signature, restore EP and exit before opening dt_mod_loader.log.
    HMODULE primary_ver = GetModuleHandleW(u"version.dll");
    if (primary_ver && primary_ver != g_self_module) {
        const DWORD plen = GetModuleFileNameW(primary_ver, scratch->primary_path_w, kMaxPath - 1);
        if (plen > 0u && plen < kMaxPath - 1) {
            scratch->primary_path_w[plen] = 0;
            if (file_has_own_host_signature_w(scratch->primary_path_w)) {
                if (g_ep_hooked && dt_ep_address) {
                    write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
                    g_ep_hooked = false;
                }
                return 0u;
            }
        }
    }

    if (!ensure_host_heap()) {
        if (g_ep_hooked && dt_ep_address) {
            write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
            g_ep_hooked = false;
        }
        return 0u;
    }

    // 3. Resolve executable path, game directory, and open dt_mod_loader.log.
    const DWORD exe_len = GetModuleFileNameW(nullptr, g_exe_path_w, kMaxPath - 1);
    if (!exe_len || exe_len >= kMaxPath - 1) {
        if (g_ep_hooked && dt_ep_address) {
            write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
            g_ep_hooked = false;
        }
        return 0u;
    }
    g_exe_path_w[exe_len] = 0;
    DWORD sep = 0;
    for (DWORD i = 0; i < exe_len; ++i) {
        if (g_exe_path_w[i] == u'\\' || g_exe_path_w[i] == u'/')
            sep = i;
    }
    for (DWORD i = 0; i < sep; ++i)
        g_game_dir_w[i] = g_exe_path_w[i];
    g_game_dir_w[sep] = 0;
    wide_to_utf8(g_game_dir_w, g_game_dir, sizeof(g_game_dir));

    cstr_copy(scratch->log_path_u8, sizeof(scratch->log_path_u8), g_game_dir);
    cstr_append(scratch->log_path_u8, sizeof(scratch->log_path_u8), "\\dt_mod_loader.log");
    utf8_to_wide(scratch->log_path_u8, scratch->log_path_w, kMaxPath);
    g_log_handle = CreateFileW(scratch->log_path_w, kGenericWrite, kFileShareRead, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    g_log_buf_used = 0u;
    g_bootstrap_tid = current_win64_tid();
    __atomic_store_n(&g_log_buffering, 1u, __ATOMIC_RELEASE);

    host_log(DT_LOG_INFO, "host", "Dirt Town Native Mod Loader runtime host v" DT_HOST_VERSION " (ABI v1) starting");

    // 4. Verify running dirttown.exe hash so mismatched Steam updates safely skip pinned plugins
    //    while allowing allow_unknown_build plugins, post_init callbacks, and [chainload] DLLs.
    g_exe_commit_id[0] = '\0';
    {
        uint32_t rdata_va = 0u, rdata_sz = 0u;
        if (find_pe_section(".rdata", rdata_va, rdata_sz)) {
            char commit_buf[13]{};
            if (extract_embedded_commit_id(
                    reinterpret_cast<const uint8_t*>(g_exe_base) + rdata_va, rdata_sz, commit_buf)) {
                cstr_copy(g_exe_commit_id, sizeof(g_exe_commit_id), commit_buf);
            }
        }
    }

    bool exe_hash_cached = false;
    if (compute_exe_sha256_cached(g_exe_path_w, g_exe_sha256, exe_hash_cached)) {
        cstr_copy(g_build_id, sizeof(g_build_id), resolve_known_build_id(g_exe_sha256));
        char msg[208];
        cstr_copy(msg, sizeof(msg), "dirttown.exe SHA-256=");
        cstr_append(msg, sizeof(msg), g_exe_sha256);
        cstr_append(msg, sizeof(msg), " build=");
        cstr_append(msg, sizeof(msg), g_build_id);
        cstr_append(msg, sizeof(msg), " commit=");
        cstr_append(msg, sizeof(msg), g_exe_commit_id[0] ? g_exe_commit_id : "unavailable");
        if (exe_hash_cached)
            cstr_append(msg, sizeof(msg), " (cached)");
        host_log(DT_LOG_INFO, "host", msg);
        if (cstr_eq(g_build_id, "unknown")) {
            host_log(
                DT_LOG_WARN,
                "host",
                "Unknown dirttown.exe build detected; skipping pinned plugins while keeping allow_unknown_build plugins and [chainload] DLLs active"
            );
        }
    } else {
        cstr_copy(g_exe_sha256, sizeof(g_exe_sha256), "");
        cstr_copy(g_build_id, sizeof(g_build_id), "unknown");
        host_log(
            DT_LOG_WARN,
            "host",
            "Could not hash dirttown.exe on disk; skipping pinned plugins while keeping allow_unknown_build plugins and [chainload] DLLs active"
        );
    }

    // 5. Read dt_mods.toml [chainload]/[ui] directives, apply base-hash-matched
    //    dt_mods.ingame.toml [chainload] overrides, and auto-discover dt_chainload_*.dll.
    host_heap().chainloads.reset();
    g_ui_config.reset();
    g_chainload_entry_count = 0u;
    for (size_t i = 0; i < kMaxChainloads; ++i) {
        __atomic_store_n(&g_chainload_handles[i], nullptr, __ATOMIC_RELAXED);
        __atomic_store_n(&g_chainload_states[i], static_cast<uint8_t>(ChainloadState::Pending), __ATOMIC_RELAXED);
        host_heap().vfs_slots[i].active = false;
        host_heap().vfs_slots[i].target_rel_a[0] = '\0';
        host_heap().vfs_slots[i].target_rel_w[0] = 0;
        host_heap().vfs_slots[i].patched_slots = 0u;
        host_heap().vfs_slots[i].patched_modules = 0u;
        for (size_t k = 0; k < kVfsApiCount; ++k)
            __atomic_store_n(&host_heap().vfs_slots[i].orig[k], nullptr, __ATOMIC_RELAXED);
    }
    g_base_config_hash[0] = '\0';
    g_base_config_valid = read_base_config(g_base_config_hash);
    if (g_base_config_valid) {
        parse_dt_mods_toml(host_heap().config_buffer, nullptr, 0u, &host_heap().chainloads, &g_ui_config);
        load_ingame_chainload_overrides();
    } else {
        host_log(DT_LOG_WARN, "host", "Could not read dt_mods.toml (oversized or locked); using manifest defaults and disabling in-game choice saving");
    }
    for (size_t i = 0; i < host_heap().chainloads.count; ++i) {
        upsert_chainload_entry(
            host_heap().chainload_entries, g_chainload_entry_count,
            host_heap().chainloads.names[i], true, false, ChainloadEntryStatus::Pending
        );
    }
    for (size_t i = 0; i < host_heap().chainloads.disabled_count; ++i) {
        upsert_chainload_entry(
            host_heap().chainload_entries, g_chainload_entry_count,
            host_heap().chainloads.disabled_names[i], false, false, ChainloadEntryStatus::Disabled, "Disabled in config"
        );
    }
    auto_discover_chainload_dlls();
    __atomic_store_n(&g_chainload_ready_count, host_heap().chainloads.count, __ATOMIC_RELEASE);
    g_phase1_ready = true;

    // 6. Fast path when no third-party DLLs are chainloaded: restore EP immediately and fall into Phase 2.
    if (host_heap().chainloads.count == 0u) {
        if (g_ep_hooked && dt_ep_address) {
            write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
            g_ep_hooked = false;
        }
        return 0u;
    }

    // 7. Pre-chainload third-party sibling DLLs on 100% pristine dirttown.exe .text before any
    //    native plugins install hooks. Install a Phase-2 bounce trampoline at dt_ep_address first
    //    so any EP-hooking loader (e.g. Componentopierce/UGN) stacks cleanly on top and returns
    //    control directly into dt_host_ep_phase2_trampoline after its own EP bootstrap completes.
    uint8_t phase2_jump[14]{};
    bool phase2_base_armed = false;
    if (g_ep_hooked && dt_ep_address) {
        phase2_jump[0] = 0xFFu;
        phase2_jump[1] = 0x25u;
        const uint64_t p2_target = reinterpret_cast<uint64_t>(&dt_host_ep_phase2_trampoline);
        memcpy(phase2_jump + 6, &p2_target, 8);
        phase2_base_armed = write_protected(dt_ep_address, phase2_jump, sizeof(phase2_jump));
    }

    flush_bootstrap_log();
    for (size_t i = 0; i < host_heap().chainloads.count; ++i) {
        cstr_copy(scratch->chain_u8, sizeof(scratch->chain_u8), g_game_dir);
        cstr_append(scratch->chain_u8, sizeof(scratch->chain_u8), "\\");
        cstr_append(scratch->chain_u8, sizeof(scratch->chain_u8), host_heap().chainloads.names[i]);
        utf8_to_wide(scratch->chain_u8, scratch->chain_w, kMaxPath);
        if (file_has_own_host_signature_w(scratch->chain_w)) {
            __atomic_store_n(&g_chainload_states[i], static_cast<uint8_t>(ChainloadState::Failed), __ATOMIC_RELEASE);
            set_chainload_inventory_status(host_heap().chainloads.names[i], ChainloadEntryStatus::Failed, "Skipped: duplicate runtime host");
            char smsg[256];
            cstr_copy(smsg, sizeof(smsg), "Skipping self-host chainload DLL (another copy of Dirt Town Native Mod Loader runtime host): ");
            cstr_append(smsg, sizeof(smsg), host_heap().chainloads.names[i]);
            host_log(DT_LOG_WARN, "host", smsg);
            continue;
        }
        const char* iso_mods_dir = host_heap().chainloads.find_isolated_mods_dir(host_heap().chainloads.names[i]);
        if (iso_mods_dir) {
            size_t k = 0u;
            while (iso_mods_dir[k] && k + 1u < kMaxIsolatedModsDir) {
                const char c = (iso_mods_dir[k] == '/') ? '\\' : iso_mods_dir[k];
                host_heap().vfs_slots[i].target_rel_a[k] = c;
                host_heap().vfs_slots[i].target_rel_w[k] = static_cast<char16_t>(static_cast<uint8_t>(c));
                ++k;
            }
            host_heap().vfs_slots[i].target_rel_a[k] = '\0';
            host_heap().vfs_slots[i].target_rel_w[k] = 0;
            host_heap().vfs_slots[i].active = (k > 0u);
            if (host_heap().vfs_slots[i].active) {
                ensure_isolated_mods_dir_w(g_game_dir_w, host_heap().vfs_slots[i].target_rel_w);
                set_chainload_entry_isolation(
                    host_heap().chainload_entries, g_chainload_entry_count, host_heap().chainloads.names[i], iso_mods_dir, 0u
                );
            }
        }
        HMODULE ch = LoadLibraryExW(scratch->chain_w, nullptr, kLoadWithAlteredSearchPath);
        char cmsg[240];
        if (ch) {
            if (ch != g_self_module) {
                ++g_chainload_ok_count;
                __atomic_store_n(&g_chainload_handles[i], ch, __ATOMIC_RELEASE);
                __atomic_store_n(&g_chainload_states[i], static_cast<uint8_t>(ChainloadState::Loaded), __ATOMIC_RELEASE);
                set_chainload_inventory_status(host_heap().chainloads.names[i], ChainloadEntryStatus::Loaded, "Loaded");
            } else {
                __atomic_store_n(&g_chainload_states[i], static_cast<uint8_t>(ChainloadState::Failed), __ATOMIC_RELEASE);
                set_chainload_inventory_status(host_heap().chainloads.names[i], ChainloadEntryStatus::Failed, "Skipped: self module");
            }
            cstr_copy(cmsg, sizeof(cmsg), "Pre-chainloaded sibling DLL: ");
            cstr_append(cmsg, sizeof(cmsg), host_heap().chainloads.names[i]);
            host_log(DT_LOG_INFO, "host", cmsg);
            if (ch != g_self_module) {
                const bool has_api = GetProcAddress(ch, "ModLoaderApi") != nullptr;
                const bool has_notice = GetProcAddress(ch, "ModLoaderNoticeBottom") != nullptr;
                const bool has_ver = GetProcAddress(ch, "ModLoaderVersion") != nullptr;
                const bool has_disp = GetProcAddress(ch, "ModLoaderMachineDisplay") != nullptr;
                if (has_api || has_notice || has_ver || has_disp) {
                    char syms[96]{};
                    bool need_comma = false;
                    auto append_sym = [&](const char* sym) {
                        if (need_comma)
                            cstr_append(syms, sizeof(syms), ", ");
                        cstr_append(syms, sizeof(syms), sym);
                        need_comma = true;
                    };
                    if (has_api) append_sym("ModLoaderApi");
                    if (has_notice) append_sym("ModLoaderNoticeBottom");
                    if (has_ver) append_sym("ModLoaderVersion");
                    if (has_disp) append_sym("ModLoaderMachineDisplay");
                    set_chainload_inventory_status(host_heap().chainloads.names[i], ChainloadEntryStatus::Loaded, syms);
                    char fmsg[256];
                    cstr_copy(fmsg, sizeof(fmsg), "Forwarding third-party chainload exports via ");
                    cstr_append(fmsg, sizeof(fmsg), host_heap().chainloads.names[i]);
                    cstr_append(fmsg, sizeof(fmsg), " (");
                    cstr_append(fmsg, sizeof(fmsg), syms);
                    cstr_append(fmsg, sizeof(fmsg), ")");
                    host_log(DT_LOG_INFO, "host", fmsg);
                }
                if (iso_mods_dir && host_heap().vfs_slots[i].active) {
                    const size_t patched_iat = patch_module_iat_for_vfs_slot(ch, i);
                    set_chainload_entry_isolation(
                        host_heap().chainload_entries,
                        g_chainload_entry_count,
                        host_heap().chainloads.names[i],
                        iso_mods_dir,
                        static_cast<uint32_t>(patched_iat)
                    );
                    if (!has_api && !has_notice && !has_ver && !has_disp) {
                        set_chainload_inventory_status(
                            host_heap().chainloads.names[i],
                            ChainloadEntryStatus::Loaded,
                            patched_iat > 0u ? "Loaded (IAT isolated)" : "Loaded (no IAT file imports)"
                        );
                    }
                    char imsg[256];
                    cstr_copy(imsg, sizeof(imsg), "Opt-in IAT mods/ virtualization for ");
                    cstr_append(imsg, sizeof(imsg), host_heap().chainloads.names[i]);
                    cstr_append(imsg, sizeof(imsg), " -> ");
                    cstr_append(imsg, sizeof(imsg), iso_mods_dir);
                    cstr_append(imsg, sizeof(imsg), " (");
                    cstr_append_u32(imsg, sizeof(imsg), static_cast<uint32_t>(patched_iat));
                    cstr_append(imsg, sizeof(imsg), " IAT slots patched)");
                    host_log(DT_LOG_INFO, "host", imsg);
                    if (has_api) {
                        char wmsg[256];
                        cstr_copy(wmsg, sizeof(wmsg), "Note: ");
                        cstr_append(wmsg, sizeof(wmsg), host_heap().chainloads.names[i]);
                        cstr_append(
                            wmsg,
                            sizeof(wmsg),
                            " exports ModLoaderApi; DllMain-sync loaders scan mods/ before post-load IAT patching "
                            "(prefer keeping DllMain-sync loaders on default mods/ and isolating EP-hooking loaders)"
                        );
                        host_log(DT_LOG_WARN, "host", wmsg);
                    }
                }
            }
        } else {
            __atomic_store_n(&g_chainload_states[i], static_cast<uint8_t>(ChainloadState::Failed), __ATOMIC_RELEASE);
            set_chainload_inventory_status(host_heap().chainloads.names[i], ChainloadEntryStatus::Failed, "LoadLibraryExW failed");
            cstr_copy(cmsg, sizeof(cmsg), "Failed to chainload sibling DLL: ");
            cstr_append(cmsg, sizeof(cmsg), host_heap().chainloads.names[i]);
            host_log(DT_LOG_WARN, "host", cmsg);
        }
    }

    // If any pre-chainloaded DLL overwrote dt_ep_address, bounce through dt_ep_address first
    // so its EP bootstrap runs on pristine .text before re-entering dt_host_ep_phase2_trampoline.
    if (phase2_base_armed && dt_ep_address && !bytes_equal(reinterpret_cast<const char*>(dt_ep_address),
                                                           reinterpret_cast<const char*>(phase2_jump),
                                                           sizeof(phase2_jump))) {
        g_ep_bounced = true;
        host_log(
            DT_LOG_INFO,
            "host",
            "Chainloaded DLL hooked PE EntryPoint; bouncing through third-party EP before Phase 2 native plugin init"
        );
        __atomic_store_n(&g_log_buffering, 0u, __ATOMIC_RELEASE);
        flush_bootstrap_log();
        return 1u;
    }

    return 0u;
}

void dt_host_bootstrap_phase2() {
    if (!g_phase1_ready || !try_host_heap())
        return;

    // 1. Always restore original dirttown.exe entry point bytes before initializing native plugins.
    if (g_ep_hooked && dt_ep_address) {
        write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
        g_ep_hooked = false;
    }

    struct Phase2Scratch {
        size_t load_order[kMaxMods];
        uint8_t runtime_active_flags[kMaxMods];
        char dll_u8[kMaxPath];
        char16_t dll_w[kMaxPath];
    };
    ScopedVAlloc<Phase2Scratch> scratch;
    if (!scratch)
        return;

    g_bootstrap_tid = current_win64_tid();
    __atomic_store_n(&g_log_buffering, 1u, __ATOMIC_RELEASE);
    if (g_ep_bounced) {
        host_log(DT_LOG_INFO, "host", "Returned from third-party PE EntryPoint hook; starting Phase 2 native plugin init");
    }

    const bool slab_ok = allocate_trampoline_slab();
    if (!slab_ok) {
        host_log(DT_LOG_ERROR, "host", "Failed to allocate near-exe trampoline slab; skipping native plugins");
    }

    // 2. Discover native plugins in dual roots: dt_mods/<id>/mod.json first, then mods/<id>/mod.json.
    //    Deduplicates by id with dt_mods/ taking precedence while preserving legacy mods/ manual installs.
    g_plugin_count = 0;
    g_unextracted_zip_count = 0u;
    discover_plugins_in_root(PluginRoot::DtMods);
    discover_plugins_in_root(PluginRoot::Mods);
    if (g_unextracted_zip_count > 0u) {
        char zmsg[200];
        cstr_copy(zmsg, sizeof(zmsg), "Found ");
        cstr_append_u32(zmsg, sizeof(zmsg), g_unextracted_zip_count);
        cstr_append(zmsg, sizeof(zmsg), " unextracted .zip file(s) directly inside dt_mods/ or mods/. Extract ZIPs so each mod folder contains mod.json.");
        host_log(DT_LOG_WARN, "host", zmsg);
    }

    // 2b. Install shared UI hooks cleanly on known builds when the built-in MODS menu is enabled,
    //     even if 0 plugins or 0 MOD SETTINGS sections are installed.
    if (slab_ok && g_ui_config.mods_menu && !g_mod_settings_hooked) {
        host_heap().tx.begin(g_call_hook_count, g_sdl_hook_count, g_jump_hook_count, g_patch_count,
                   g_graphics_row_count, g_trampoline_used, g_graphics_tail_hooked,
                   dt_host_stock_graphics_tail, g_mod_settings_count, g_mod_settings_hooked,
                   host_heap().services.count, host_heap().post_init.count);
        const uint32_t ui_rc = ensure_host_ui_hooks_installed();
        if (ui_rc == DT_MOD_OK) {
            host_heap().tx.commit();
        } else {
            rollback_plugin_transaction();
            if (ui_rc != DT_MOD_ERR_UNSUPPORTED_BUILD) {
                char umsg[180];
                cstr_copy(umsg, sizeof(umsg), "Built-in MODS UI hook installation failed (rc=");
                cstr_append_u32(umsg, sizeof(umsg), ui_rc);
                cstr_append(umsg, sizeof(umsg), "); plugins remain active without built-in MODS menu");
                host_log(DT_LOG_WARN, "host", umsg);
            }
        }
    }

    // 3. Apply dt_mods.toml [enabled]/[priority] overrides + in-game overlay choices if present.
    if (g_base_config_valid) {
        parse_dt_mods_toml(host_heap().config_buffer, host_heap().plugins, g_plugin_count, nullptr, nullptr);
        apply_ingame_choices();
    }

    // 4. Resolve conflicts, transitive requires, cycles, and topological load order.
    const size_t planned_count = slab_ok
        ? plan_plugin_load_order(host_heap().plugins, g_plugin_count, g_exe_sha256, scratch->load_order, kMaxMods)
        : 0u;

    // Log skipped plugins cleanly without mutating their configured `enabled` bit (preserved for F6 UI).
    for (size_t i = 0; i < g_plugin_count; ++i) {
        const auto& p = host_heap().plugins[i];
        char msg[256];
        switch (p.skip_reason) {
        case SkipReason::None:
            break;
        case SkipReason::Disabled:
            cstr_copy(msg, sizeof(msg), "Skipping disabled plugin: ");
            cstr_append(msg, sizeof(msg), p.id);
            host_log(DT_LOG_INFO, "host", msg);
            break;
        case SkipReason::UnsupportedBuild:
            cstr_copy(msg, sizeof(msg), "Skipping pinned plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': no native profile for running build ");
            cstr_append(msg, sizeof(msg), g_build_id[0] ? g_build_id : "unknown");
            cstr_append(msg, sizeof(msg), ". Update the plugin or select a supported Steam branch.");
            host_log(DT_LOG_WARN, "host", msg);
            break;
        case SkipReason::Conflict:
            cstr_copy(msg, sizeof(msg), "Skipping conflicting plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': conflicts with higher-priority '");
            cstr_append(msg, sizeof(msg), p.skip_detail);
            cstr_append(msg, sizeof(msg), "'");
            host_log(DT_LOG_ERROR, "host", msg);
            break;
        case SkipReason::MissingRequirement:
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': unmet requirement ");
            cstr_append(msg, sizeof(msg), p.skip_detail);
            host_log(DT_LOG_ERROR, "host", msg);
            break;
        case SkipReason::Cycle:
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': cyclic requires dependency");
            host_log(DT_LOG_ERROR, "host", msg);
            break;
        case SkipReason::InitFailed:
        case SkipReason::MissingProvider:
            break;
        }
    }

    // 5. Load each planned plugin DLL in topological order with transactional hook rollback,
    //    persistent per-plugin DtHostApi / mod_dir storage, and dual-ABI ModLoaderApi isolation.
    uint32_t loaded_ok = 0;
    for (size_t step = 0; step < planned_count; ++step) {
        const size_t idx = scratch->load_order[step];
        auto& p = host_heap().plugins[idx];

        // Cascade-skip if any dependency failed LoadLibraryExW or dt_mod_init().
        char failed_dep[64];
        if (!requires_satisfied_against(p, host_heap().plugins, g_plugin_count, scratch->runtime_active_flags,
                                        failed_dep, sizeof(failed_dep))) {
            p.skip_reason = SkipReason::MissingRequirement;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), failed_dep);
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': required dependency '");
            cstr_append(msg, sizeof(msg), failed_dep);
            cstr_append(msg, sizeof(msg), "' failed to initialize");
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }
        if (!runtime_services_satisfied(
                p, host_heap().plugins, g_plugin_count, scratch->runtime_active_flags, host_heap().services,
                __atomic_load_n(&g_committed_service_count, __ATOMIC_ACQUIRE),
                p.skip_detail, sizeof(p.skip_detail))) {
            p.skip_reason = SkipReason::MissingRequirement;
            char msg[352];
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': unmet registered service ");
            cstr_append(msg, sizeof(msg), p.skip_detail);
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }

        char* mod_dir = host_heap().plugin_mod_dirs[idx];
        if (!format_plugin_mod_dir(g_game_dir, p, mod_dir, kMaxPath)) {
            p.skip_reason = SkipReason::InitFailed;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), "mod_dir path too long");
            host_log(DT_LOG_ERROR, "host", "Plugin mod_dir path exceeded buffer limit");
            continue;
        }

        // Verify required third-party provider DLLs exist beside dirttown.exe or in mod_dir.
        char missing_prov[96]{};
        if (find_missing_provider(
                p,
                [&](const char* fname) -> bool {
                    return file_exists_non_dir_u8(g_game_dir, fname)
                        || file_exists_non_dir_u8(mod_dir, fname);
                },
                missing_prov, sizeof(missing_prov))) {
            p.skip_reason = SkipReason::MissingProvider;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), missing_prov);
            char msg[256];
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': required provider DLL '");
            cstr_append(msg, sizeof(msg), missing_prov);
            cstr_append(msg, sizeof(msg), "' not found beside dirttown.exe or in mod folder");
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }

        auto& api = host_heap().plugin_apis[idx];
        memset(&api, 0, sizeof(api));
        api.api_version = DT_HOST_API_VERSION;
        api.struct_size = sizeof(DtHostApi);
        api.exe_base = g_exe_base;
        api.exe_image_size = g_exe_image_size;
        api.exe_sha256 = g_exe_sha256;
        api.build_id = g_build_id;
        api.game_dir = g_game_dir;
        api.mod_dir = mod_dir;
        api.log = host_log;
        api.resolve_rva = resolve_rva;
        api.patch_bytes = api_patch_bytes;
        api.hook_call = api_hook_call;
        api.hook_sdl_thunk = api_hook_sdl_thunk;
        api.hook_jump = api_hook_jump;
        api.register_graphics_row = api_register_graphics_row;
        api.read_mod_choice = read_mod_choice;
        api.save_mod_choices = save_mod_choices;
        api.register_mod_settings_section = api_register_mod_settings_section;
        api.register_service = api_register_service;
        api.query_service = api_query_service;
        api.register_post_init = api_register_post_init;
        api.read_mod_status = api_read_mod_status;
        api.save_mod_choices_ex = save_mod_choices_ex;
        api.is_mod_settings_open = api_is_mod_settings_open;
        api.set_mod_settings_open = api_set_mod_settings_open;
        api.exe_commit_id = g_exe_commit_id;
        api.find_pattern = api_find_pattern;
        api.find_rdata_string_xref = api_find_rdata_string_xref;
        api.translate_ui_render_call = api_translate_ui_render_call;

        if (!format_plugin_dll_path(mod_dir, p, scratch->dll_u8, sizeof(scratch->dll_u8))) {
            p.skip_reason = SkipReason::InitFailed;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), "dll path too long");
            host_log(DT_LOG_ERROR, "host", "Plugin DLL path exceeded buffer limit");
            continue;
        }
        utf8_to_wide(scratch->dll_u8, scratch->dll_w, kMaxPath);

        if (const char* reason = plugin_hold_reason(scratch->dll_w)) {
            p.skip_reason = SkipReason::UnsupportedBuild;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), reason);
            host_log(DT_LOG_ERROR, p.id, p.skip_detail);
            continue;
        }

        // Suppress forwarded ModLoaderApi on this thread only during LoadLibraryExW so dual-ABI
        // native mod.json plugins (supporting both dt_mod_init and MLBind) initialize cleanly via
        // dt_mod_init and participate in DtHostApi chaining/rollback.
        __atomic_store_n(&g_native_load_tid, current_win64_tid(), __ATOMIC_RELEASE);
        HMODULE mod = LoadLibraryExW(scratch->dll_w, nullptr, kLoadWithAlteredSearchPath);
        __atomic_store_n(&g_native_load_tid, 0u, __ATOMIC_RELEASE);
        if (!mod) {
            p.skip_reason = SkipReason::InitFailed;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), "LoadLibraryExW failed");
            char msg[256];
            cstr_copy(msg, sizeof(msg), "LoadLibraryExW failed for ");
            cstr_append(msg, sizeof(msg), scratch->dll_u8);
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }
        const auto init_fn = reinterpret_cast<DtModInitFn>(GetProcAddress(mod, "dt_mod_init"));
        if (!init_fn) {
            p.skip_reason = SkipReason::InitFailed;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), "missing dt_mod_init");
            char msg[200];
            cstr_copy(msg, sizeof(msg), "Plugin missing dt_mod_init export: ");
            cstr_append(msg, sizeof(msg), p.id);
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }

        host_heap().tx.begin(g_call_hook_count, g_sdl_hook_count, g_jump_hook_count, g_patch_count,
                   g_graphics_row_count, g_trampoline_used, g_graphics_tail_hooked,
                   dt_host_stock_graphics_tail, g_mod_settings_count, g_mod_settings_hooked,
                   host_heap().services.count, host_heap().post_init.count);
        __atomic_store_n(&g_service_init_context, service_registration_context(current_win64_tid(), idx),
                         __ATOMIC_RELEASE);
        const uint32_t rc = init_fn(&api);
        __atomic_store_n(&g_service_init_context, 0u, __ATOMIC_RELEASE);
        if (rc == DT_MOD_OK) {
            host_heap().tx.commit();
            __atomic_store_n(&g_committed_service_count, host_heap().services.count, __ATOMIC_RELEASE);
            p.runtime_active = true;
            scratch->runtime_active_flags[idx] = 1u;
            ++loaded_ok;
        } else {
            rollback_plugin_transaction();
            p.skip_reason = SkipReason::InitFailed;
            cstr_copy(p.skip_detail, sizeof(p.skip_detail), "init returned ");
            cstr_append_u32(p.skip_detail, sizeof(p.skip_detail), rc);
        }

        char msg[240];
        cstr_copy(msg, sizeof(msg), "Plugin '");
        cstr_append(msg, sizeof(msg), p.name);
        cstr_append(msg, sizeof(msg), "' (");
        cstr_append(msg, sizeof(msg), plugin_root_dirname(p.root));
        cstr_append(msg, sizeof(msg), "/");
        cstr_append(msg, sizeof(msg), p.id);
        cstr_append(msg, sizeof(msg), ") init returned ");
        cstr_append_u32(msg, sizeof(msg), rc);
        if (rc != DT_MOD_OK)
            cstr_append(msg, sizeof(msg), " (rolled back partial hooks)");
        host_log(rc == DT_MOD_OK ? DT_LOG_INFO : DT_LOG_ERROR, "host", msg);
    }

    // Surface read-only setup notices in MOD SETTINGS (and Settings -> Graphics for upscaler
    // plugins such as DLSS/FSR) whenever an enabled plugin was skipped due to a missing provider DLL.
    if (slab_ok) {
        for (size_t i = 0; i < g_plugin_count; ++i) {
            auto& p = host_heap().plugins[i];
            if (p.skip_reason != SkipReason::MissingProvider)
                continue;
            const char* section_title = p.name[0] ? p.name : p.id;
            host_heap().tx.begin(g_call_hook_count, g_sdl_hook_count, g_jump_hook_count, g_patch_count,
                       g_graphics_row_count, g_trampoline_used, g_graphics_tail_hooked,
                       dt_host_stock_graphics_tail, g_mod_settings_count, g_mod_settings_hooked,
                       host_heap().services.count, host_heap().post_init.count);
            if (api_register_mod_settings_section(section_title, &draw_missing_provider_mod_settings_section, &p) == DT_MOD_OK)
                host_heap().tx.commit();
            else
                rollback_plugin_transaction();

            if (g_mod_settings_hooked && should_show_missing_provider_graphics_row(p.id)) {
                host_heap().tx.begin(g_call_hook_count, g_sdl_hook_count, g_jump_hook_count, g_patch_count,
                           g_graphics_row_count, g_trampoline_used, g_graphics_tail_hooked,
                           dt_host_stock_graphics_tail, g_mod_settings_count, g_mod_settings_hooked,
                           host_heap().services.count, host_heap().post_init.count);
                if (api_register_graphics_row(&draw_missing_provider_graphics_row, &p) == DT_MOD_OK)
                    host_heap().tx.commit();
                else
                    rollback_plugin_transaction();
            }
        }
    }

    // Enforce W^X on trampoline slab once all startup hooks are installed.
    if (g_trampoline_slab) {
        DWORD old_prot = 0;
        VirtualProtect(g_trampoline_slab, kTrampolineCapacity, kPageExecuteRead, &old_prot);
        if (g_trampoline_used > 0)
            FlushInstructionCache(GetCurrentProcess(), g_trampoline_slab, g_trampoline_used);
    }

    // Initialize built-in MODS menu state with finalized plugin/chainload status and conflict-free hotkey.
    const int32_t active_hotkey_vk = resolve_mods_menu_hotkey_vk(g_ui_config.hotkey, g_chainload_ok_count > 0u);
    if (g_ui_config.mods_menu && g_mod_settings_hooked) {
        dt_host_ui::init_mods_menu(
            host_heap().mods_menu, active_hotkey_vk,
            host_heap().plugins, g_plugin_count,
            host_heap().chainload_entries, g_chainload_entry_count,
            g_ui_config.suppress_trust_warning
        );
        char mmsg[224];
        cstr_copy(mmsg, sizeof(mmsg), "Built-in MODS menu active (Main Menu MODS, ESC Pause Menu MODS, hotkey=");
        cstr_append(mmsg, sizeof(mmsg), hotkey_vk_label(active_hotkey_vk));
        if (g_ui_config.hotkey == UiHotkeyMode::Auto && g_chainload_ok_count > 0u)
            cstr_append(mmsg, sizeof(mmsg), " [auto-shifted from F6 for chainload]");
        cstr_append(mmsg, sizeof(mmsg), ")");
        host_log(DT_LOG_INFO, "host", mmsg);
    }

    // Fire post-init callbacks after all active plugins have registered services
    // and trampoline memory is locked RX. Flush startup logs first so plugin
    // diagnostics are durable before post_init runs.
    flush_bootstrap_log();
    for (size_t i = 0; i < host_heap().post_init.count; ++i) {
        if (host_heap().post_init.records[i].fn)
            host_heap().post_init.records[i].fn(host_heap().post_init.records[i].user_data);
    }

    char done_msg[256];
    cstr_copy(done_msg, sizeof(done_msg), "Host bootstrap complete (build=");
    cstr_append(done_msg, sizeof(done_msg), g_build_id[0] ? g_build_id : "unknown");
    cstr_append(done_msg, sizeof(done_msg), "): ");
    cstr_append_u32(done_msg, sizeof(done_msg), loaded_ok);
    cstr_append(done_msg, sizeof(done_msg), " plugin(s) active (call=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(g_call_hook_count));
    cstr_append(done_msg, sizeof(done_msg), " jump=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(g_jump_hook_count));
    cstr_append(done_msg, sizeof(done_msg), " sdl=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(g_sdl_hook_count));
    cstr_append(done_msg, sizeof(done_msg), " gfx_rows=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(g_graphics_row_count));
    cstr_append(done_msg, sizeof(done_msg), " mod_settings=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(g_mod_settings_count));
    if (host_heap().mods_menu.ready) {
        cstr_append(done_msg, sizeof(done_msg), " mods_ui=");
        cstr_append(done_msg, sizeof(done_msg), hotkey_vk_label(active_hotkey_vk));
    }
    cstr_append(done_msg, sizeof(done_msg), " svc=");
    cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(host_heap().services.count));
    if (host_heap().post_init.count > 0) {
        cstr_append(done_msg, sizeof(done_msg), " post_init=");
        cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(host_heap().post_init.count));
    }
    if (host_heap().chainloads.count > 0) {
        cstr_append(done_msg, sizeof(done_msg), " chain=");
        cstr_append_u32(done_msg, sizeof(done_msg), g_chainload_ok_count);
        cstr_append(done_msg, sizeof(done_msg), "/");
        cstr_append_u32(done_msg, sizeof(done_msg), static_cast<uint32_t>(host_heap().chainloads.count));
        if (g_ep_bounced)
            cstr_append(done_msg, sizeof(done_msg), " ep_bounce=1");
    }
    cstr_append(done_msg, sizeof(done_msg), ").");
    host_log(DT_LOG_INFO, "host", done_msg);
    __atomic_store_n(&g_log_buffering, 0u, __ATOMIC_RELEASE);
    flush_bootstrap_log();
}

extern void dt_host_ep_trampoline();

BOOL __stdcall DllMain(HMODULE self, DWORD reason, void* reserved) {
    if (reason == 0u) { // DLL_PROCESS_DETACH
        if (!reserved && g_single_instance_event) {
            CloseHandle(g_single_instance_event);
            g_single_instance_event = nullptr;
        }
        return 1;
    }
    if (reason != 1u) // DLL_PROCESS_ATTACH
        return 1;
    DisableThreadLibraryCalls(self);
    g_self_module = self;

    char16_t exe_path[kMaxPath];
    const DWORD len = GetModuleFileNameW(nullptr, exe_path, kMaxPath - 1);
    if (!len || len >= kMaxPath - 1)
        return 1;
    exe_path[len] = 0;
    if (!ends_with_dirttown_exe(exe_path))
        return 1;

    // Process-wide single-instance guard: if another copy of this runtime host is already
    // active in dirttown.exe (e.g. via misconfigured [chainload]), do not hook EP again.
    char16_t ev_name[64];
    if (format_host_instance_event_name(GetCurrentProcessId(), ev_name, 64u)) {
        HANDLE ev = CreateEventW(nullptr, 1, 0, ev_name);
        if (ev) {
            if (GetLastError() == kErrorAlreadyExists) {
                CloseHandle(ev);
                return 1;
            }
            g_single_instance_event = ev;
        }
    }

    auto* base = static_cast<uint8_t*>(GetModuleHandleW(nullptr));
    if (!base || base[0] != 'M' || base[1] != 'Z')
        return 1;
    uint32_t pe_off = 0;
    memcpy(&pe_off, base + 0x3C, 4);
    if (base[pe_off] != 'P' || base[pe_off + 1] != 'E')
        return 1;
    uint32_t ep_rva = 0;
    uint32_t img_size = 0;
    memcpy(&ep_rva, base + pe_off + 24 + 16, 4);
    memcpy(&img_size, base + pe_off + 24 + 56, 4);
    if (!ep_rva || ep_rva + 14 > img_size)
        return 1;

    g_exe_base = reinterpret_cast<uintptr_t>(base);
    g_exe_image_size = img_size;
    dt_ep_address = base + ep_rva;
    memcpy(g_saved_ep, dt_ep_address, sizeof(g_saved_ep));

    uint8_t jump[14];
    jump[0] = 0xFFu;
    jump[1] = 0x25u;
    jump[2] = 0x00u;
    jump[3] = 0x00u;
    jump[4] = 0x00u;
    jump[5] = 0x00u;
    const uint64_t target = reinterpret_cast<uint64_t>(&dt_host_ep_trampoline);
    memcpy(jump + 6, &target, 8);
    if (write_protected(dt_ep_address, jump, sizeof(jump)))
        g_ep_hooked = true;
    return 1;
}

} // extern "C"
