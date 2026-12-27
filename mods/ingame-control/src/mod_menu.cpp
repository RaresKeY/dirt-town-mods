// Optional in-game MODS menu using Dirt Town's existing ImGui frame and widgets.
// Freestanding Win64 DLL: zero DLL imports, dt_mod_init-only export, zero CRT.
#include "dt_mod_api.h"
#include "dt_paper_button.h"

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
}

namespace {

struct Point { float x, y; };

constexpr char kPluginId[] = "ingame-control";
constexpr char kBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";
constexpr char kDefaultStatus[] = "Changes take effect the next time you launch Dirt Town.";

struct MenuBuildTable {
    uint32_t stock_render;
    uint32_t stock_same_line;
    uint32_t title_site;
    uint32_t render_sites[4];
    uint32_t pause_end_card_site;
    uint32_t stock_end_card_body;
    uint32_t async_key_state;
    uint32_t cursor;
    uint32_t available;
    uint32_t set_cursor;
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
    uint32_t checkbox;
    uint32_t set_size_constraints;
    uint32_t get_io;
    uint32_t get_window_drawlist;
    uint32_t add_rect_filled;
    uint32_t add_rect;
    uint32_t add_text;
    uint32_t calc_text_size;
    uint32_t dummy;
};

constexpr MenuBuildTable kBuild27366926 = {
    0x1803730u, 0x17D0140u, 0x1295ED8u,
    {0x8F18DDu, 0x912CC6u, 0x9764A3u, 0x98D5B0u},
    0x1267264u, 0x13026A0u,
    0x21BC8F0u, 0x17D0210u, 0x17D0D70u, 0x17D0230u, 0x17CAE30u,
    0x12DE280u, 0x1303770u, 0x12D99C0u, 0x17F1B90u, 0x17FE4B0u, 0x13017C0u,
    0x1302680u, 0x12DE430u, 0x13041D0u, 0x18709A0u, 0x17CAC40u,
    0x17C7160u, 0x17CADD0u, 0x182A260u, 0x182A150u, 0x183FA80u, 0x17C7700u, 0x1860510u,
};

constexpr MenuBuildTable kBuild27700264 = {
    0x17515B0u, 0x171DFC0u, 0x11B1DE9u,
    {0x905A21u, 0x92560Au, 0x968265u, 0x984EC0u},
    0x1189A2Fu, 0x1244FE0u,
    0x2070930u, 0x171E090u, 0x171EBF0u, 0x171E0B0u, 0x1718CB0u,
    0x120DEA0u, 0x1246060u, 0x1208F00u, 0x173FA10u, 0x174C330u, 0x1244100u,
    0x1244FC0u, 0x120E050u, 0x1246BD0u, 0x17BE820u, 0x1718AC0u,
    0x1714FE0u, 0x1718C50u, 0x17780E0u, 0x1777FD0u, 0x178D900u, 0x1715580u, 0x17AE390u,
};

constexpr MenuBuildTable kBuild27634278 = {
    0x182BD70u, 0x17F8780u, 0x1286299u,
    {0x92A11Eu, 0x95BB86u, 0x9A760Eu, 0x9BFDC0u},
    0x1260199u, 0x131F220u,
    0x220F8F0u, 0x17F8850u, 0x17F93B0u, 0x17F8870u, 0x17F3470u,
    0x12E5540u, 0x13202F0u, 0x12E09C0u, 0x181A1D0u, 0x1826AF0u, 0x131E340u,
    0x131F200u, 0x12E56F0u, 0x1320D50u, 0x1898FE0u, 0x17F3280u,
    0x17EF7A0u, 0x17F3410u, 0x18528A0u, 0x1852790u, 0x18680C0u, 0x17EFD40u, 0x1888B50u,
};

constexpr MenuBuildTable kBuild27601761 = {
    0x1809D30u, 0x17D6740u, 0x12643D9u,
    {0x9222DEu, 0x954066u, 0x99FD6Eu, 0x9B8310u},
    0x123E491u, 0x12FD1E0u,
    0x21E78F0u, 0x17D6810u, 0x17D7370u, 0x17D6830u, 0x17D1430u,
    0x12C3500u, 0x12FE2B0u, 0x12BE980u, 0x17F8190u, 0x1804AB0u, 0x12FC300u,
    0x12FD1C0u, 0x12C36B0u, 0x12FED10u, 0x1876FA0u, 0x17D1240u,
    0x17CD760u, 0x17D13D0u, 0x1830860u, 0x1830750u, 0x1846080u, 0x17CDD00u, 0x1866B10u,
};

constexpr MenuBuildTable kBuild27535554 = {
    0x187C9B0u, 0x18493C0u, 0x12E78E6u,
    {0x945B9Eu, 0x9750D6u, 0x9DCDA1u, 0x9F4100u},
    0x12B5A91u, 0x1379A20u,
    0x22C58F0u, 0x1849490u, 0x1849FF0u, 0x18494B0u, 0x18440B0u,
    0x133C440u, 0x137AAF0u, 0x1337840u, 0x186AE10u, 0x1877730u, 0x1378B40u,
    0x1379A00u, 0x133C5F0u, 0x137B550u, 0x18E9C20u, 0x1843EC0u,
    0x18403E0u, 0x1844050u, 0x18A34E0u, 0x18A33D0u, 0x18B8D00u, 0x1840980u, 0x18D9790u,
};

constexpr MenuBuildTable kBuild27489676 = {
    0x18DC830u, 0x18A9240u, 0x1350320u,
    {0x959B7Du, 0x98F226u, 0x9F5463u, 0xA0C6C0u},
    0x131F564u, 0x13DA260u,
    0x22C18F0u, 0x18A9310u, 0x18A9E70u, 0x18A9330u, 0x18A3F30u,
    0x139AE40u, 0x13DB330u, 0x1396580u, 0x18CAC90u, 0x18D75B0u, 0x13D9380u,
    0x13DA240u, 0x139AFF0u, 0x13DBD90u, 0x1949AA0u, 0x18A3D40u,
    0x18A0260u, 0x18A3ED0u, 0x1903360u, 0x1903250u, 0x1918B80u, 0x18A0800u, 0x1939610u,
};

constexpr MenuBuildTable kBuild27427751 = {
    0x18C6470u, 0x1892E80u, 0x133A6E0u,
    {0x94ED7Du, 0x984AF6u, 0x9EABE3u, 0xA01E40u},
    0x1309964u, 0x13C4620u,
    0x22A98F0u, 0x1892F50u, 0x1893AB0u, 0x1892F70u, 0x188DB70u,
    0x1385200u, 0x13C56F0u, 0x1380940u, 0x18B48D0u, 0x18C11F0u, 0x13C3740u,
    0x13C4600u, 0x13853B0u, 0x13C6150u, 0x19336E0u, 0x188D980u,
    0x1889EA0u, 0x188DB10u, 0x18ECFA0u, 0x18ECE90u, 0x19027C0u, 0x188A440u, 0x1923250u,
};

constexpr MenuBuildTable kBuild27397682 = {
    0x18A4B70u, 0x1871580u, 0x1320E20u,
    {0x94119Du, 0x976686u, 0x9DC1A3u, 0x9F3400u},
    0x12F00A4u, 0x13A3020u,
    0x22828F0u, 0x1871650u, 0x18721B0u, 0x1871670u, 0x186C270u,
    0x136B780u, 0x13A40F0u, 0x1366EC0u, 0x1892FD0u, 0x189F8F0u, 0x13A2140u,
    0x13A3000u, 0x136B930u, 0x13A4B50u, 0x1911DE0u, 0x186C080u,
    0x18685A0u, 0x186C210u, 0x18CB6A0u, 0x18CB590u, 0x18E0EC0u, 0x1868B40u, 0x1901950u,
};

constexpr MenuBuildTable kBuild27314317 = {
    0x179C4F0u, 0x1768F00u, 0x1233F69u,
    {0x8A18E9u, 0x8BF416u, 0x9238A3u, 0x93A930u},
    0x1208EE4u, 0x129AF60u,
    0x21458A8u, 0x1768FD0u, 0x1769B30u, 0x1768FF0u, 0x1763BF0u,
    0x1276800u, 0x129C030u, 0x1271E90u, 0x178A950u, 0x1797270u, 0x129A080u,
    0x129AF40u, 0x12769B0u, 0x129CA90u, 0x1809760u, 0x1763A00u,
    0x175FF20u, 0x1763B90u, 0x17C3020u, 0x17C2F10u, 0x17D8840u, 0x17604C0u, 0x17F92D0u,
};

constexpr MenuBuildTable kBuild27290801 = {
    0x178DBF0u, 0x175A600u, 0x12257A9u,
    {0x889AE9u, 0x8A7616u, 0x90BA63u, 0x922AD0u},
    0x11FA724u, 0x128C660u,
    0x2134898u, 0x175A6D0u, 0x175B230u, 0x175A6F0u, 0x17552F0u,
    0x1267F00u, 0x128D730u, 0x1263590u, 0x177C050u, 0x1788970u, 0x128B780u,
    0x128C640u, 0x12680B0u, 0x128E190u, 0x17FAE60u, 0x1755100u,
    0x1751620u, 0x1755290u, 0x17B4720u, 0x17B4610u, 0x17C9F40u, 0x1751BC0u, 0x17EA9D0u,
};

constexpr MenuBuildTable kBuild27267753 = {
    0x174E670u, 0x171B080u, 0x11E564Eu,
    {0x8509A9u, 0x86B476u, 0x8D22E3u, 0x8E9420u},
    0x11BE564u, 0x124BE60u,
    0x20ED858u, 0x171B150u, 0x171BCB0u, 0x171B170u, 0x1715D70u,
    0x1225B40u, 0x124CF30u, 0x12211D0u, 0x173CAD0u, 0x17493F0u, 0x124AF80u,
    0x124BE40u, 0x1225CF0u, 0x124D990u, 0x17BB8E0u, 0x1715B80u,
    0x17120A0u, 0x1715D10u, 0x17751A0u, 0x1775090u, 0x178A9C0u, 0x1712640u, 0x17AB450u,
};

constexpr MenuBuildTable kBuild27184849 = {
    0x18152F0u, 0x17E1D00u, 0x128F9CBu,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u},
    0x125CAECu, 0x1307AE0u,
    0x27B86E8u, 0x17E1DD0u, 0x17E2930u, 0x17E1DF0u, 0x17DC9F0u,
    0x12DDBA0u, 0x1308B90u, 0x12D8120u, 0x1803750u, 0x1810070u, 0x1306BF0u,
    0x1307AC0u, 0x12DDD50u, 0x13095E0u, 0x1882560u, 0x17DC800u,
    0x17D8D20u, 0x17DC990u, 0x183BE20u, 0x183BD10u, 0x1851640u, 0x17D92C0u, 0x18720D0u,
};

constexpr MenuBuildTable kBuild27140130 = {
    0x17A1FB0u, 0x176E9C0u, 0x121D922u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u},
    0x11F17FCu, 0x12950A0u,
    0x272D698u, 0x176EA90u, 0x176F5F0u, 0x176EAB0u, 0x17696B0u,
    0x126B6E0u, 0x1296150u, 0x1266500u, 0x1790410u, 0x179CD30u, 0x12941B0u,
    0x1295080u, 0x126B890u, 0x1296BA0u, 0x180F220u, 0x17694C0u,
    0x17659E0u, 0x1769650u, 0x17C8AE0u, 0x17C89D0u, 0x17DE300u, 0x1765F80u, 0x17FED90u,
};

constexpr size_t kMaxChoices = 256;
constexpr size_t kRowsPerPage = 8;

constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return static_cast<uint32_t>(r)
        | (static_cast<uint32_t>(g) << 8)
        | (static_cast<uint32_t>(b) << 16)
        | (static_cast<uint32_t>(a) << 24);
}

char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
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

bool str_eq_ci(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (to_lower(a[i]) != to_lower(b[i]))
            return false;
        ++i;
    }
    return a[i] == b[i];
}

bool str_eq_ci_n(const char* a, size_t alen, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    for (; i < alen; ++i) {
        if (!b[i] || to_lower(a[i]) != to_lower(b[i]))
            return false;
    }
    return b[i] == '\0';
}

bool str_contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0])
        return false;
    for (size_t i = 0; haystack[i]; ++i) {
        size_t j = 0;
        while (needle[j] && haystack[i + j]
               && to_lower(haystack[i + j]) == to_lower(needle[j])) {
            ++j;
        }
        if (!needle[j])
            return true;
    }
    return false;
}

__attribute__((noinline))
void str_copy(char* dst, size_t cap, const char* src) {
    if (!cap)
        return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

__attribute__((noinline))
void str_append(char* dst, size_t cap, const char* src) {
    if (!cap)
        return;
    size_t pos = 0;
    while (pos < cap && dst[pos])
        ++pos;
    for (size_t i = 0; src && src[i] && pos + 1 < cap; ++i)
        dst[pos++] = src[i];
    if (pos < cap)
        dst[pos] = '\0';
    else
        dst[cap - 1] = '\0';
}

__attribute__((noinline))
void str_append_n(char* dst, size_t cap, const char* src, size_t n) {
    if (!cap || !src)
        return;
    size_t pos = 0;
    while (pos < cap && dst[pos])
        ++pos;
    for (size_t i = 0; i < n && src[i] && pos + 1 < cap; ++i)
        dst[pos++] = src[i];
    if (pos < cap)
        dst[pos] = '\0';
    else
        dst[cap - 1] = '\0';
}

__attribute__((noinline))
void str_append_u32(char* dst, size_t cap, uint32_t v) {
    char tmp[16];
    size_t n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
    }
    char rev[16];
    for (size_t i = 0; i < n; ++i)
        rev[i] = tmp[n - 1 - i];
    rev[n] = '\0';
    str_append(dst, cap, rev);
}

bool csv_contains_ci(const char* csv, const char* target_id) {
    if (!csv || !csv[0] || !target_id || !target_id[0])
        return false;
    size_t i = 0;
    while (csv[i]) {
        while (csv[i] == ' ' || csv[i] == '\t' || csv[i] == ',')
            ++i;
        const size_t start = i;
        while (csv[i] && csv[i] != ',')
            ++i;
        size_t end = i;
        while (end > start && (csv[end - 1] == ' ' || csv[end - 1] == '\t'))
            --end;
        if (end > start && str_eq_ci_n(csv + start, end - start, target_id))
            return true;
    }
    return false;
}

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_u64_le(const uint8_t* p) {
    return static_cast<uint64_t>(read_u32_le(p))
        | (static_cast<uint64_t>(read_u32_le(p + 4)) << 32);
}

bool str_eq_ci_bounded(const uint8_t* p, size_t max_len, const char* want) {
    size_t i = 0;
    while (i < max_len && p[i] != 0 && want[i] != '\0') {
        if (to_lower(static_cast<char>(p[i])) != to_lower(want[i]))
            return false;
        ++i;
    }
    return i < max_len && p[i] == 0 && want[i] == '\0';
}

bool str_eq_bounded(const uint8_t* p, size_t max_len, const char* want) {
    size_t i = 0;
    while (i < max_len && p[i] != 0 && want[i] != '\0') {
        if (static_cast<char>(p[i]) != want[i])
            return false;
        ++i;
    }
    return i < max_len && p[i] == 0 && want[i] == '\0';
}

/* Dynamically resolve an IAT function-pointer slot inside dirttown.exe's PE32+ Import Table
 * so ingame_control.dll retains zero DLL imports across all supported game builds. */
__attribute__((noinline))
const void* resolve_exe_iat_slot(
    uintptr_t exe_base,
    uint32_t image_size,
    const char* dll_name,
    const char* fn_name
) {
    if (!exe_base || image_size < 0x200u || !dll_name || !fn_name)
        return nullptr;
    const auto* base = reinterpret_cast<const uint8_t*>(exe_base);
    if (base[0] != 'M' || base[1] != 'Z')
        return nullptr;
    const uint32_t pe_off = read_u32_le(base + 0x3Cu);
    if (pe_off > image_size || image_size - pe_off < 0xA0u)
        return nullptr;
    if (base[pe_off] != 'P' || base[pe_off + 1] != 'E' || base[pe_off + 2] != 0 || base[pe_off + 3] != 0)
        return nullptr;
    if (read_u16_le(base + pe_off + 24u) != 0x20Bu) // PE32+
        return nullptr;

    const uint32_t imp_rva = read_u32_le(base + pe_off + 24u + 120u);
    if (imp_rva == 0u || imp_rva >= image_size)
        return nullptr;

    for (uint32_t desc_rva = imp_rva; desc_rva + 20u <= image_size; desc_rva += 20u) {
        const uint32_t oft = read_u32_le(base + desc_rva + 0u);
        const uint32_t name_rva = read_u32_le(base + desc_rva + 12u);
        const uint32_t ft = read_u32_le(base + desc_rva + 16u);
        if (name_rva == 0u && ft == 0u)
            break;
        if (name_rva >= image_size || ft >= image_size)
            continue;
        if (!str_eq_ci_bounded(base + name_rva, image_size - name_rva, dll_name))
            continue;

        const uint32_t tbl_rva = (oft != 0u && oft < image_size) ? oft : ft;
        for (uint32_t idx = 0; idx < 4096u; ++idx) {
            const uint32_t off = idx * 8u;
            if (tbl_rva + off + 8u > image_size || ft + off + 8u > image_size)
                break;
            const uint64_t thunk = read_u64_le(base + tbl_rva + off);
            if (thunk == 0ull)
                break;
            if ((thunk & (1ull << 63)) != 0ull)
                continue; // Ordinal import
            const uint32_t hn_rva = static_cast<uint32_t>(thunk);
            if (hn_rva + 2u >= image_size)
                continue;
            if (str_eq_bounded(base + hn_rva + 2u, image_size - (hn_rva + 2u), fn_name))
                return base + ft + off;
        }
    }
    return nullptr;
}

struct ModRow {
    const char* id;
    const char* name;
    const char* detail;
    const char* requires_csv;
    const char* conflicts_csv;
    uint8_t enabled;
    uint8_t loaded;
    uint8_t skip_reason;
    bool has_status;
};

struct BadgeStyle {
    const char* text;
    uint32_t bg;
    uint32_t border;
    uint32_t fg;
};

enum class StatusKind : uint8_t {
    Normal = 0u,
    Success = 1u,
    Warn = 2u,
    Error = 3u,
};

// Host API callbacks (required + optional ABI v1 tail).
bool (*read_choice)(size_t, DtModChoice*) = nullptr;
uint32_t (*save_choices)(const uint8_t*, size_t) = nullptr;
bool (*read_status)(size_t, DtModStatus*) = nullptr;
uint32_t (*save_choices_ex)(const uint8_t*, size_t, char*, size_t) = nullptr;
bool (*is_ms_open)(void) = nullptr;
void (*set_ms_open)(uint8_t) = nullptr;

// Game IAT slots & UI function pointers.
int16_t (* const* async_key_state)(int32_t) = nullptr;
void* (__stdcall * const* get_foreground_window_slot)(void) = nullptr;
uint32_t (__stdcall * const* get_window_thread_pid_slot)(void*, uint32_t*) = nullptr;
uint32_t (__stdcall * const* get_current_pid_slot)(void) = nullptr;

void (*render_chain[4])() = {};
void (*same_line_chain)(float, float) = nullptr;
void (*pause_end_card_chain)(void*) = nullptr;
void (*same_line)(float, float) = nullptr;
Point (*cursor)() = nullptr;
Point (*available)() = nullptr;
void (*set_cursor)(const Point&) = nullptr;
float (*font_size)() = nullptr;
void (*draw_label)(int, Point, const char*, float, int) = nullptr;
DtPaperButton paper_button;
uint32_t (*modal_setup)() = nullptr;
bool (*begin_window)(const char*, bool*, uint32_t) = nullptr;
void (*end_window)() = nullptr;
void (*begin_card)(void*, uint32_t, float, uint8_t, uint8_t) = nullptr;
void (*end_card)(void*) = nullptr;
void (*header)(const char*, float, const char*, uint32_t, float, uint32_t) = nullptr;
bool (*close_icon)(const char*) = nullptr;
bool (*checkbox)(const char*, bool*) = nullptr;
void (*set_size_constraints)(const Point&, const Point&, void*, void*) = nullptr;
void* (*get_io)() = nullptr;
void* (*get_window_drawlist)() = nullptr;
void (*add_rect_filled)(void*, const Point&, const Point&, uint32_t, float, int) = nullptr;
void (*add_rect)(void*, const Point&, const Point&, uint32_t, float, float, int) = nullptr;
void (*add_text)(void*, const Point&, uint32_t, const char*, const char*) = nullptr;
Point (*calc_text_size)(const char*, const char*, bool, float) = nullptr;
void (*dummy)(const Point&) = nullptr;

bool open = false;
bool ready = false;
const char* g_title_mods_label = "MODS";
bool prev_focused = false;
bool key_f6_down = false;
bool key_esc_down = false;
bool key_up_down = false;
bool key_down_down = false;
bool key_left_down = false;
bool key_right_down = false;
bool key_space_down = false;
bool key_enter_down = false;

size_t page = 0;
size_t selected_idx = 0;
size_t count = 0;
ModRow rows[kMaxChoices]{};
uint8_t draft[kMaxChoices]{};

char status_buf[384]{};
StatusKind status_kind = StatusKind::Normal;
char g_label_buf[256]{};
char g_row_issue_buf[256]{};
char g_detail_line1[256]{};
char g_detail_line2[384]{};
char g_detail_line3[384]{};
char g_page_buf[48]{};
char g_apply_detail_buf[320]{};
bool g_any_widget_activated = false;

template<typename T>
T resolve(const DtHostApi* api, uint32_t rva) {
    return reinterpret_cast<T>(api->resolve_rva(rva));
}

bool is_game_foreground() {
    if (!get_foreground_window_slot || !get_window_thread_pid_slot || !get_current_pid_slot)
        return true;
    auto fg_fn = *get_foreground_window_slot;
    auto wtpid_fn = *get_window_thread_pid_slot;
    auto cpid_fn = *get_current_pid_slot;
    if (!fg_fn || !wtpid_fn || !cpid_fn)
        return true;
    void* fg = fg_fn();
    if (!fg)
        return false;
    uint32_t fg_pid = 0;
    wtpid_fn(fg, &fg_pid);
    return fg_pid == cpid_fn();
}

bool has_unsaved_changes() {
    for (size_t i = 0; i < count; ++i) {
        if (draft[i] != rows[i].enabled)
            return true;
    }
    return false;
}

BadgeStyle badge_for_row(const ModRow& r) {
    if (!r.has_status) {
        if (r.enabled)
            return {"Active", abgr(212, 236, 210, 235), abgr(88, 152, 92, 220), abgr(26, 94, 34, 255)};
        return {"Off", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
    }
    if (r.loaded != 0u)
        return {"Active", abgr(212, 236, 210, 235), abgr(88, 152, 92, 220), abgr(26, 94, 34, 255)};

    switch (r.skip_reason) {
    case DT_MOD_SKIP_DISABLED:
        return {"Off", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
    case DT_MOD_SKIP_CONFLICT:
        return {"Conflict", abgr(248, 212, 206, 235), abgr(196, 64, 48, 225), abgr(168, 32, 20, 255)};
    case DT_MOD_SKIP_MISSING_REQUIREMENT:
    case DT_MOD_SKIP_MISSING_PROVIDER:
        return {"Missing Req", abgr(250, 232, 192, 235), abgr(196, 132, 34, 225), abgr(142, 80, 10, 255)};
    case DT_MOD_SKIP_UNSUPPORTED_BUILD:
        return {"Unsupported", abgr(234, 220, 236, 235), abgr(142, 94, 154, 220), abgr(102, 48, 114, 255)};
    case DT_MOD_SKIP_CYCLE:
    case DT_MOD_SKIP_INIT_FAILED:
        if (r.detail && (str_contains_ci(r.detail, "no dll")
                         || (str_contains_ci(r.detail, "dll")
                             && (str_contains_ci(r.detail, "missing") || str_contains_ci(r.detail, "not found"))))) {
            return {"No DLL", abgr(216, 224, 234, 235), abgr(102, 124, 152, 220), abgr(54, 74, 102, 255)};
        }
        return {"Failed", abgr(244, 204, 204, 235), abgr(184, 48, 48, 225), abgr(148, 24, 24, 255)};
    case DT_MOD_SKIP_NONE:
    default:
        if (r.enabled == 0u)
            return {"Off", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
        return {"No DLL", abgr(216, 224, 234, 235), abgr(102, 124, 152, 220), abgr(54, 74, 102, 255)};
    }
}

bool mods_conflict_symmetric(size_t a, size_t b) {
    if (a == b || a >= count || b >= count)
        return false;
    return csv_contains_ci(rows[a].conflicts_csv, rows[b].id)
        || csv_contains_ci(rows[b].conflicts_csv, rows[a].id);
}

/* Analyze draft conflicts/missing requirements/self-disable warning for row `idx`.
 * Returns 2 for hard conflict/missing-req, 1 for advisory warning, 0 if clean. */
__attribute__((noinline))
uint8_t analyze_row_draft_issue(size_t idx, char* out, size_t out_cap) {
    if (out_cap)
        out[0] = '\0';
    if (idx >= count)
        return 0u;

    const auto& r = rows[idx];
    if (draft[idx] == 0u) {
        if (r.id && str_eq_ci(r.id, kPluginId)) {
            str_copy(out, out_cap, "Warning: Unchecking In-game Mod Control disables this menu after restart.");
            return 1u;
        }
        return 0u;
    }

    // 1. Check symmetric conflicts against all other checked mods.
    bool has_conflict = false;
    for (size_t j = 0; j < count; ++j) {
        if (j != idx && draft[j] != 0u && mods_conflict_symmetric(idx, j)) {
            if (!has_conflict) {
                str_copy(out, out_cap, "Conflicts with: ");
                has_conflict = true;
            } else {
                str_append(out, out_cap, ", ");
            }
            str_append(out, out_cap, rows[j].id);
        }
    }
    if (has_conflict)
        return 2u;

    // 2. Check missing requirements from requires_csv.
    if (r.requires_csv && r.requires_csv[0]) {
        bool has_missing = false;
        size_t p = 0;
        while (r.requires_csv[p]) {
            while (r.requires_csv[p] == ' ' || r.requires_csv[p] == '\t' || r.requires_csv[p] == ',')
                ++p;
            const size_t s = p;
            while (r.requires_csv[p] && r.requires_csv[p] != ',')
                ++p;
            size_t e = p;
            while (e > s && (r.requires_csv[e - 1] == ' ' || r.requires_csv[e - 1] == '\t'))
                --e;
            if (e <= s)
                continue;

            bool found_installed = false;
            bool satisfied = false;
            for (size_t j = 0; j < count; ++j) {
                if (rows[j].id && str_eq_ci_n(r.requires_csv + s, e - s, rows[j].id)) {
                    found_installed = true;
                    satisfied = (draft[j] != 0u);
                    break;
                }
            }
            // If token isn't a direct mod ID (e.g. a virtual capability provider like "material-runtime"),
            // only flag it when host already reported missing requirement/provider for this mod.
            const bool missing_virtual = !found_installed
                && (r.skip_reason == DT_MOD_SKIP_MISSING_REQUIREMENT
                    || r.skip_reason == DT_MOD_SKIP_MISSING_PROVIDER);
            if ((found_installed && !satisfied) || missing_virtual) {
                if (!has_missing) {
                    str_copy(out, out_cap, "Requires: ");
                    has_missing = true;
                } else {
                    str_append(out, out_cap, ", ");
                }
                str_append_n(out, out_cap, r.requires_csv + s, e - s);
            }
        }
        if (has_missing)
            return 2u;
    }

    return 0u;
}

__attribute__((noinline))
void refresh_draft_status(size_t focus_idx) {
    // 1. Prioritize any immediate conflict/requirement issue on the just-toggled row.
    if (focus_idx < count) {
        const uint8_t sev = analyze_row_draft_issue(focus_idx, g_row_issue_buf, sizeof(g_row_issue_buf));
        if (sev == 2u) {
            str_copy(status_buf, sizeof(status_buf), rows[focus_idx].name ? rows[focus_idx].name : rows[focus_idx].id);
            str_append(status_buf, sizeof(status_buf), " - ");
            str_append(status_buf, sizeof(status_buf), g_row_issue_buf);
            status_kind = StatusKind::Error;
            return;
        }
        if (sev == 1u) {
            str_copy(status_buf, sizeof(status_buf), g_row_issue_buf);
            status_kind = StatusKind::Warn;
            return;
        }
    }

    // 2. Scan all rows for any remaining conflict/missing requirement (e.g. unchecking a dependency!).
    for (size_t i = 0; i < count; ++i) {
        const uint8_t sev = analyze_row_draft_issue(i, g_row_issue_buf, sizeof(g_row_issue_buf));
        if (sev == 2u) {
            str_copy(status_buf, sizeof(status_buf), rows[i].name ? rows[i].name : rows[i].id);
            str_append(status_buf, sizeof(status_buf), " - ");
            str_append(status_buf, sizeof(status_buf), g_row_issue_buf);
            status_kind = StatusKind::Error;
            return;
        }
    }

    // 3. Warn if ingame-control itself is unchecked in draft.
    for (size_t i = 0; i < count; ++i) {
        if (rows[i].id && str_eq_ci(rows[i].id, kPluginId) && draft[i] == 0u) {
            str_copy(status_buf, sizeof(status_buf),
                     "Warning: Unchecking In-game Mod Control disables this menu after restart (re-enable in desktop loader).");
            status_kind = StatusKind::Warn;
            return;
        }
    }

    str_copy(status_buf, sizeof(status_buf), kDefaultStatus);
    status_kind = StatusKind::Normal;
}

__attribute__((noinline))
void load_rows_from_host() {
    count = 0;
    if (read_status) {
        DtModStatus st{};
        while (count < kMaxChoices && read_status(count, &st)) {
            ModRow& r = rows[count];
            r.id = st.id ? st.id : "";
            r.name = (st.name && st.name[0]) ? st.name : r.id;
            r.detail = st.detail ? st.detail : "";
            r.requires_csv = st.requires_csv ? st.requires_csv : "";
            r.conflicts_csv = st.conflicts_csv ? st.conflicts_csv : "";
            r.enabled = st.enabled ? 1u : 0u;
            r.loaded = st.loaded ? 1u : 0u;
            r.skip_reason = st.skip_reason;
            r.has_status = true;
            draft[count] = r.enabled;
            ++count;
        }
    } else if (read_choice) {
        DtModChoice ch{};
        while (count < kMaxChoices && read_choice(count, &ch)) {
            ModRow& r = rows[count];
            r.id = ch.id ? ch.id : "";
            r.name = (ch.name && ch.name[0]) ? ch.name : r.id;
            r.detail = "";
            r.requires_csv = "";
            r.conflicts_csv = "";
            r.enabled = ch.enabled ? 1u : 0u;
            r.loaded = r.enabled;
            r.skip_reason = r.enabled ? DT_MOD_SKIP_NONE : DT_MOD_SKIP_DISABLED;
            r.has_status = false;
            draft[count] = r.enabled;
            ++count;
        }
    }
    if (count == 0) {
        page = 0;
        selected_idx = 0;
    } else {
        if (selected_idx >= count)
            selected_idx = 0;
        const size_t total_pages = (count + kRowsPerPage - 1u) / kRowsPerPage;
        if (page >= total_pages)
            page = 0;
    }
}

void open_menu() {
    if (set_ms_open)
        set_ms_open(0u);
    load_rows_from_host();
    str_copy(status_buf, sizeof(status_buf), kDefaultStatus);
    status_kind = StatusKind::Normal;
    open = true;
}

void close_menu_discard() {
    open = false;
    for (size_t i = 0; i < count; ++i)
        draft[i] = rows[i].enabled;
    str_copy(status_buf, sizeof(status_buf), kDefaultStatus);
    status_kind = StatusKind::Normal;
}

void reset_draft_in_place() {
    for (size_t i = 0; i < count; ++i)
        draft[i] = rows[i].enabled;
    str_copy(status_buf, sizeof(status_buf), "Unsaved changes reset.");
    status_kind = StatusKind::Normal;
}

Point measure_text(const char* txt, float unit) {
    if (!txt || !txt[0])
        return {0.0f, unit};
    if (calc_text_size)
        return calc_text_size(txt, nullptr, true, -1.0f);
    size_t len = 0;
    while (txt[len])
        ++len;
    return {static_cast<float>(len) * unit * 0.52f, unit};
}

Point measure_text_n(const char* txt, size_t len, float unit) {
    if (!txt || len == 0)
        return {0.0f, unit};
    if (calc_text_size)
        return calc_text_size(txt, txt + len, true, -1.0f);
    return {static_cast<float>(len) * unit * 0.52f, unit};
}

/* Word-wrap `txt` cleanly inside `max_w` pixels across up to `max_lines` lines.
 * When `dl != nullptr`, draws each line; always returns line count (1..max_lines). */
__attribute__((noinline))
size_t layout_wrapped_text(
    void* dl, float x, float y, float max_w, float line_step,
    uint32_t col, const char* txt, float unit, size_t max_lines
) {
    if (!txt || !txt[0] || max_lines == 0)
        return 0;
    size_t lines = 0;
    size_t pos = 0;
    while (txt[pos] && lines < max_lines) {
        while (txt[pos] == ' ')
            ++pos;
        if (!txt[pos])
            break;
        size_t end = pos;
        size_t last_break = pos;
        while (txt[end] && txt[end] != '\n') {
            const size_t next = end + 1u;
            const float w = measure_text_n(txt + pos, next - pos, unit).x;
            if (w > max_w && end > pos)
                break;
            if (txt[end] == ' ' || txt[end] == ',' || txt[end] == '|')
                last_break = next;
            end = next;
        }
        size_t line_end = end;
        if (txt[end] && txt[end] != '\n' && last_break > pos && lines + 1u < max_lines)
            line_end = last_break;
        size_t trim_end = line_end;
        while (trim_end > pos && txt[trim_end - 1u] == ' ')
            --trim_end;
        if (dl && add_text && trim_end > pos)
            add_text(dl, {x, y + static_cast<float>(lines) * line_step}, col, txt + pos, txt + trim_end);
        ++lines;
        pos = line_end;
        if (txt[pos] == '\n')
            ++pos;
    }
    return lines ? lines : 1u;
}

void draw_pill(void* dl, float right_x, float center_y, float unit, const BadgeStyle& b, float& out_left_x) {
    const Point sz = measure_text(b.text, unit);
    const float pad_x = unit * 0.42f;
    const float pill_h = unit * 1.15f;
    const float pill_w = sz.x + pad_x * 2.0f;
    const float x0 = right_x - pill_w;
    const float y0 = center_y - pill_h * 0.5f;
    out_left_x = x0;
    if (!dl || !add_rect_filled || !add_rect || !add_text)
        return;
    add_rect_filled(dl, {x0, y0}, {x0 + pill_w, y0 + pill_h}, b.bg, 3.0f, 0);
    add_rect(dl, {x0, y0}, {x0 + pill_w, y0 + pill_h}, b.border, 3.0f, 1.0f, 0);
    add_text(dl, {x0 + pad_x, y0 + (pill_h - sz.y) * 0.5f}, b.fg, b.text, nullptr);
}

__attribute__((noinline))
void apply_draft_choices() {
    g_apply_detail_buf[0] = '\0';
    uint32_t rc = DT_MOD_ERR_INVALID_ARG;
    if (save_choices_ex)
        rc = save_choices_ex(draft, count, g_apply_detail_buf, sizeof(g_apply_detail_buf));
    else if (save_choices)
        rc = save_choices(draft, count);

    if (rc == DT_MOD_OK) {
        bool self_off = false;
        for (size_t i = 0; i < count; ++i) {
            rows[i].enabled = draft[i];
            if (rows[i].id && str_eq_ci(rows[i].id, kPluginId) && draft[i] == 0u)
                self_off = true;
        }
        if (self_off) {
            str_copy(status_buf, sizeof(status_buf),
                     "Saved. Note: In-game Mod Control is unchecked for next launch (re-enable in desktop loader).");
            status_kind = StatusKind::Warn;
        } else {
            str_copy(status_buf, sizeof(status_buf), "Saved. Restart Dirt Town to apply.");
            status_kind = StatusKind::Success;
        }
        return;
    }

    status_kind = StatusKind::Error;
    if (g_apply_detail_buf[0] != '\0') {
        str_copy(status_buf, sizeof(status_buf), g_apply_detail_buf);
        return;
    }

    // Fallback when running against an older host without save_mod_choices_ex:
    // try local named conflict/requires explanation first, then generic message.
    if (rc == DT_MOD_ERR_CONFLICT || rc == DT_MOD_ERR_MISSING_REQUIREMENT) {
        for (size_t i = 0; i < count; ++i) {
            if (analyze_row_draft_issue(i, g_row_issue_buf, sizeof(g_row_issue_buf)) == 2u) {
                str_copy(status_buf, sizeof(status_buf), rows[i].name ? rows[i].name : rows[i].id);
                str_append(status_buf, sizeof(status_buf), " - ");
                str_append(status_buf, sizeof(status_buf), g_row_issue_buf);
                return;
            }
        }
    }

    switch (rc) {
    case DT_MOD_ERR_CONFLICT:
        str_copy(status_buf, sizeof(status_buf), "Two checked mods conflict. Uncheck one and try again.");
        break;
    case DT_MOD_ERR_MISSING_REQUIREMENT:
        str_copy(status_buf, sizeof(status_buf), "A checked mod requires another mod. Enable its dependency and try again.");
        break;
    case DT_MOD_ERR_STALE_CONFIGURATION:
        str_copy(status_buf, sizeof(status_buf), "The desktop selection changed. Restart Dirt Town.");
        break;
    default:
        str_copy(status_buf, sizeof(status_buf), "Could not save mod choices. Try again.");
        break;
    }
}

__attribute__((noinline))
void draw_menu() {
    g_any_widget_activated = false;
    const uint32_t flags = modal_setup();
    const float unit = font_size ? font_size() : 18.0f;
    if (set_size_constraints) {
        const float w = unit * 42.0f;
        set_size_constraints({w, 0.0f}, {w, unit * 48.0f}, nullptr, nullptr);
    }
    if (!begin_window("dt_ingame_mods", nullptr, flags)) {
        end_window();
        return;
    }

    alignas(16) unsigned char card[64]{};
    begin_card(card, 0, 0.6f, 1, 0);
    const float width = available().x;
    const Point top = cursor();
    const char* header_sub = (status_kind == StatusKind::Normal) ? status_buf : kDefaultStatus;
    header("MODS", width, header_sub, 0, unit * 1.4f, 4);
    const Point first_row = cursor();
    set_cursor({top.x + width - unit * 1.4f, top.y});
    if (close_icon("##close_mods")) {
        g_any_widget_activated = true;
        close_menu_discard();
    }
    set_cursor(first_row);

    void* dl = get_window_drawlist ? get_window_drawlist() : nullptr;

    // Read screen-space mouse position from ImGuiIO (+0xF8) for row hover tooltips.
    float mx = -1e9f;
    float my = -1e9f;
    if (get_io) {
        const auto* io = static_cast<const uint8_t*>(get_io());
        if (io) {
            mx = *reinterpret_cast<const float*>(io + 0xF8u);
            my = *reinterpret_cast<const float*>(io + 0xFCu);
        }
    }

    // Status / Error / Warning banner directly under header when non-default.
    if (status_kind != StatusKind::Normal && status_buf[0] != '\0') {
        const Point bp = cursor();
        const float bpad = unit * 0.45f;
        const float line_step = unit * 1.22f;
        const float inner_w = width - bpad * 2.0f;
        const size_t nlines = layout_wrapped_text(nullptr, 0.0f, 0.0f, inner_w, line_step, 0, status_buf, unit, 3u);
        const float bh = static_cast<float>(nlines) * line_step + unit * 0.55f;
        uint32_t bg = abgr(214, 236, 212, 220);
        uint32_t border = abgr(72, 146, 78, 225);
        uint32_t fg = abgr(24, 92, 32, 255);
        if (status_kind == StatusKind::Error) {
            bg = abgr(248, 214, 208, 230);
            border = abgr(192, 56, 40, 235);
            fg = abgr(156, 28, 18, 255);
        } else if (status_kind == StatusKind::Warn) {
            bg = abgr(250, 234, 198, 230);
            border = abgr(194, 128, 28, 235);
            fg = abgr(132, 74, 8, 255);
        }
        if (dl && add_rect_filled && add_rect && add_text) {
            add_rect_filled(dl, bp, {bp.x + width, bp.y + bh}, bg, 3.0f, 0);
            add_rect(dl, bp, {bp.x + width, bp.y + bh}, border, 3.0f, 1.2f, 0);
            layout_wrapped_text(dl, bp.x + bpad, bp.y + unit * 0.30f, inner_w, line_step, fg, status_buf, unit, 3u);
        } else if (draw_label) {
            draw_label(0, {bp.x, bp.y + unit * 0.2f}, status_buf, width, 0);
        }
        set_cursor({bp.x, bp.y + bh + unit * 0.35f});
        if (dummy)
            dummy({width, 1.0f});
    }

    const size_t total_pages = (count == 0) ? 1u : ((count + kRowsPerPage - 1u) / kRowsPerPage);
    if (page >= total_pages)
        page = total_pages - 1u;
    const size_t row_start = page * kRowsPerPage;
    const size_t row_end = (row_start + kRowsPerPage < count) ? (row_start + kRowsPerPage) : count;

    int32_t hovered_idx = -1;
    const float row_h = unit * 1.65f;

    if (count == 0) {
        const Point ep = cursor();
        if (draw_label)
            draw_label(0, {ep.x, ep.y + unit * 0.2f}, "No plugins discovered in dt_mods/ or mods/.", 0.0f, 0);
        set_cursor({ep.x, ep.y + row_h});
        if (dummy)
            dummy({width, 1.0f});
    }

    for (size_t i = row_start; i < row_end; ++i) {
        const Point rp = cursor();
        const bool is_sel = (i == selected_idx);
        const bool is_hov = (mx >= rp.x && mx <= rp.x + width && my >= rp.y && my <= rp.y + row_h);
        if (is_hov)
            hovered_idx = static_cast<int32_t>(i);

        const uint8_t issue_sev = analyze_row_draft_issue(i, g_row_issue_buf, sizeof(g_row_issue_buf));
        const bool dirty_row = (draft[i] != rows[i].enabled);

        if (dl && add_rect_filled) {
            if (issue_sev == 2u) {
                add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(248, 220, 214, 150), 2.0f, 0);
                add_rect_filled(dl, rp, {rp.x + 3.0f, rp.y + row_h}, abgr(194, 52, 36, 235), 1.0f, 0);
            } else if (is_sel) {
                add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(232, 220, 188, 175), 2.0f, 0);
                add_rect_filled(dl, rp, {rp.x + 3.0f, rp.y + row_h}, abgr(176, 98, 28, 235), 1.0f, 0);
            } else if (is_hov) {
                add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(236, 226, 200, 115), 2.0f, 0);
            }
        }

        // Keep different mods with the same display name independently clickable.
        str_copy(g_label_buf, sizeof(g_label_buf), rows[i].name);
        if (dirty_row)
            str_append(g_label_buf, sizeof(g_label_buf), " *");
        str_append(g_label_buf, sizeof(g_label_buf), "###");
        str_append(g_label_buf, sizeof(g_label_buf), rows[i].id);

        set_cursor({rp.x + unit * 0.35f, rp.y + unit * 0.10f});
        bool enabled = (draft[i] != 0u);
        if (checkbox(g_label_buf, &enabled)) {
            g_any_widget_activated = true;
            draft[i] = enabled ? 1u : 0u;
            selected_idx = i;
            refresh_draft_status(i);
        }

        // Right-aligned live runtime status badge + optional inline draft conflict/req warning pill.
        float pill_right = rp.x + width - unit * 0.25f;
        const float row_mid_y = rp.y + row_h * 0.5f;
        const BadgeStyle badge = badge_for_row(rows[i]);
        draw_pill(dl, pill_right, row_mid_y, unit, badge, pill_right);

        if (issue_sev == 2u) {
            const bool is_conf = str_contains_ci(g_row_issue_buf, "Conflicts");
            const BadgeStyle warn_pill = is_conf
                ? BadgeStyle{"! Conflict", abgr(248, 206, 198, 240), abgr(194, 48, 34, 235), abgr(156, 24, 16, 255)}
                : BadgeStyle{"! Req", abgr(252, 232, 188, 240), abgr(194, 126, 24, 235), abgr(138, 76, 8, 255)};
            draw_pill(dl, pill_right - unit * 0.30f, row_mid_y, unit, warn_pill, pill_right);
        } else if (issue_sev == 1u) {
            const BadgeStyle self_pill = {"! Self Off", abgr(252, 232, 188, 240), abgr(194, 126, 24, 235), abgr(138, 76, 8, 255)};
            draw_pill(dl, pill_right - unit * 0.30f, row_mid_y, unit, self_pill, pill_right);
        }

        set_cursor({rp.x, rp.y + row_h + unit * 0.14f});
        if (dummy)
            dummy({width, 1.0f});
    }

    // Hover / Selection Detail Box showing id, requires, conflicts, runtime detail, and live draft warnings.
    if (count > 0) {
        const size_t detail_idx = (hovered_idx >= 0 && static_cast<size_t>(hovered_idx) < count)
            ? static_cast<size_t>(hovered_idx)
            : (selected_idx < count ? selected_idx : 0u);
        const ModRow& dr = rows[detail_idx];
        const BadgeStyle db = badge_for_row(dr);
        const uint8_t dsev = analyze_row_draft_issue(detail_idx, g_detail_line3, sizeof(g_detail_line3));

        str_copy(g_detail_line1, sizeof(g_detail_line1), dr.name);
        str_append(g_detail_line1, sizeof(g_detail_line1), " [");
        str_append(g_detail_line1, sizeof(g_detail_line1), dr.id);
        str_append(g_detail_line1, sizeof(g_detail_line1), "]  -  ");
        str_append(g_detail_line1, sizeof(g_detail_line1), db.text);
        if (draft[detail_idx] != dr.enabled)
            str_append(g_detail_line1, sizeof(g_detail_line1), draft[detail_idx] ? " (will enable)" : " (will disable)");

        g_detail_line2[0] = '\0';
        if (dr.requires_csv && dr.requires_csv[0]) {
            str_append(g_detail_line2, sizeof(g_detail_line2), "Requires: ");
            str_append(g_detail_line2, sizeof(g_detail_line2), dr.requires_csv);
        }
        if (dr.conflicts_csv && dr.conflicts_csv[0]) {
            if (g_detail_line2[0])
                str_append(g_detail_line2, sizeof(g_detail_line2), "  |  ");
            str_append(g_detail_line2, sizeof(g_detail_line2), "Conflicts: ");
            str_append(g_detail_line2, sizeof(g_detail_line2), dr.conflicts_csv);
        }
        if (dr.detail && dr.detail[0]) {
            if (g_detail_line2[0])
                str_append(g_detail_line2, sizeof(g_detail_line2), "  |  ");
            str_append(g_detail_line2, sizeof(g_detail_line2), dr.detail);
        }
        if (!g_detail_line2[0])
            str_copy(g_detail_line2, sizeof(g_detail_line2), "No dependencies or conflicts declared.");

        const Point dp = cursor();
        const float pad = unit * 0.42f;
        const float inner_w = width - pad * 2.0f;
        const float step = unit * 1.20f;
        const size_t l1 = layout_wrapped_text(nullptr, 0.0f, 0.0f, inner_w, step, 0, g_detail_line1, unit, 2u);
        const size_t l2 = layout_wrapped_text(nullptr, 0.0f, 0.0f, inner_w, step, 0, g_detail_line2, unit, 2u);
        const size_t l3 = (dsev > 0u && g_detail_line3[0])
            ? layout_wrapped_text(nullptr, 0.0f, 0.0f, inner_w, step, 0, g_detail_line3, unit, 2u)
            : 0u;
        const float box_h = static_cast<float>(l1 + l2 + l3) * step + unit * 0.62f;
        if (dl && add_rect_filled && add_rect && add_text) {
            add_rect_filled(dl, dp, {dp.x + width, dp.y + box_h}, abgr(232, 224, 200, 155), 3.0f, 0);
            add_rect(dl, dp, {dp.x + width, dp.y + box_h}, abgr(132, 118, 96, 150), 3.0f, 1.0f, 0);
            float ty = dp.y + unit * 0.30f;
            layout_wrapped_text(dl, dp.x + pad, ty, inner_w, step, abgr(36, 30, 24, 255), g_detail_line1, unit, 2u);
            ty += static_cast<float>(l1) * step;
            layout_wrapped_text(dl, dp.x + pad, ty, inner_w, step, abgr(92, 82, 68, 255), g_detail_line2, unit, 2u);
            if (l3 > 0u) {
                ty += static_cast<float>(l2) * step;
                const uint32_t col = (dsev == 2u) ? abgr(168, 30, 20, 255) : abgr(142, 80, 10, 255);
                layout_wrapped_text(dl, dp.x + pad, ty, inner_w, step, col, g_detail_line3, unit, 2u);
            }
        } else if (draw_label) {
            draw_label(0, {dp.x, dp.y + unit * 0.2f}, g_detail_line1, width, 0);
            draw_label(0, {dp.x, dp.y + unit * 1.45f}, g_detail_line2, width, 0);
        }
        set_cursor({dp.x, dp.y + box_h + unit * 0.42f});
        if (dummy)
            dummy({width, 1.0f});
    }

    // Pagination row: Previous | Page X / Y | Next
    if (count > 0) {
        const Point pp = cursor();
        if (page > 0) {
            if (paper_button("Previous###mods_prev", 0, 0, 0.85f, nullptr)) {
                g_any_widget_activated = true;
                --page;
                selected_idx = page * kRowsPerPage;
            }
            same_line(0.0f, unit * 0.45f);
        }
        str_copy(g_page_buf, sizeof(g_page_buf), "Page ");
        str_append_u32(g_page_buf, sizeof(g_page_buf), static_cast<uint32_t>(page + 1u));
        str_append(g_page_buf, sizeof(g_page_buf), " / ");
        str_append_u32(g_page_buf, sizeof(g_page_buf), static_cast<uint32_t>(total_pages));
        const Point lp = cursor();
        const float pg_w = measure_text(g_page_buf, unit).x;
        if (dl && add_text)
            add_text(dl, {lp.x, lp.y + unit * 0.28f}, abgr(74, 66, 54, 255), g_page_buf, nullptr);
        else if (draw_label)
            draw_label(0, {lp.x, lp.y + unit * 0.25f}, g_page_buf, 0.0f, 0);
        if (dummy)
            dummy({pg_w + unit * 0.25f, unit * 1.55f});

        if (row_end < count) {
            same_line(0.0f, unit * 0.45f);
            if (paper_button("Next###mods_next", 0, 0, 0.85f, nullptr)) {
                g_any_widget_activated = true;
                ++page;
                selected_idx = page * kRowsPerPage;
            }
        }
        set_cursor({pp.x, pp.y + unit * 2.05f});
    }

    // Action row: Apply | Reset | Cancel (+ keyboard hint)
    if (paper_button("Apply###mods_apply", 0, 1, 0.9f, nullptr)) {
        g_any_widget_activated = true;
        apply_draft_choices();
    }
    same_line(0.0f, unit * 0.45f);
    if (paper_button("Reset###mods_reset", 0, 0, 0.85f, nullptr)) {
        g_any_widget_activated = true;
        reset_draft_in_place();
    }
    same_line(0.0f, unit * 0.45f);
    if (paper_button("Cancel###mods_cancel", 0, 0, 0.85f, nullptr)) {
        g_any_widget_activated = true;
        close_menu_discard();
    }

    if (dl && add_text) {
        const Point hp = cursor();
        const char* hint = has_unsaved_changes()
            ? "Unsaved changes (*)  |  Up/Down: Select  Space/Enter: Toggle  Esc/F6: Close"
            : "Up/Down: Select  Space/Enter: Toggle  Esc/F6: Close";
        add_text(dl, {hp.x, hp.y + unit * 0.25f}, abgr(104, 94, 78, 255), hint, nullptr);
        if (dummy)
            dummy({width, unit * 1.35f});
    }

    end_card(card);
    end_window();
}

void title_hook(float offset, float spacing) {
    same_line_chain(offset, spacing);
    if (!ready)
        return;
    if (paper_button(g_title_mods_label, 0, 0, 1.1f, nullptr)) {
        if (open)
            close_menu_discard();
        else
            open_menu();
    }
    same_line(offset, spacing);
}

void pause_footer_hook(void* card) {
    if (ready && same_line && paper_button && font_size) {
        same_line(0.0f, font_size() * 0.65f);
        if (paper_button("MODS", 1u, 0u, 1.1f, nullptr)) {
            if (open)
                close_menu_discard();
            else
                open_menu();
        }
    }
    pause_end_card_chain(card);
}

bool poll_key_edge(int32_t vk, bool focused, bool& latch) {
    const bool down = focused && (((*async_key_state)(vk) & 0x8000) != 0);
    const bool triggered = prev_focused && focused && down && !latch;
    latch = down;
    return triggered;
}

template<size_t Site>
void render_hook() {
    if (ready) {
        // De-conflict with host's native MOD SETTINGS modal if it opens while MODS is visible.
        if (open && is_ms_open && is_ms_open())
            close_menu_discard();

        const bool focused = is_game_foreground();

        if (poll_key_edge(0x75, focused, key_f6_down)) { // VK_F6
            if (open)
                close_menu_discard();
            else
                open_menu();
        }

        bool toggle_kbd_edge = false;
        if (open) {
            if (poll_key_edge(0x1B, focused, key_esc_down)) { // VK_ESCAPE
                close_menu_discard();
            } else if (count > 0) {
                const size_t total_pages = (count + kRowsPerPage - 1u) / kRowsPerPage;
                if (poll_key_edge(0x26, focused, key_up_down)) { // VK_UP
                    selected_idx = (selected_idx == 0u) ? (count - 1u) : (selected_idx - 1u);
                    page = selected_idx / kRowsPerPage;
                }
                if (poll_key_edge(0x28, focused, key_down_down)) { // VK_DOWN
                    selected_idx = (selected_idx + 1u >= count) ? 0u : (selected_idx + 1u);
                    page = selected_idx / kRowsPerPage;
                }
                if (poll_key_edge(0x25, focused, key_left_down) && total_pages > 1u && page > 0u) { // VK_LEFT
                    --page;
                    selected_idx = page * kRowsPerPage;
                }
                if (poll_key_edge(0x27, focused, key_right_down) && total_pages > 1u && page + 1u < total_pages) { // VK_RIGHT
                    ++page;
                    selected_idx = page * kRowsPerPage;
                }
                const bool space_edge = poll_key_edge(0x20, focused, key_space_down); // VK_SPACE
                const bool enter_edge = poll_key_edge(0x0D, focused, key_enter_down); // VK_RETURN
                toggle_kbd_edge = (space_edge || enter_edge);
            }
        } else {
            key_esc_down = focused && (((*async_key_state)(0x1B) & 0x8000) != 0);
            key_up_down = false;
            key_down_down = false;
            key_left_down = false;
            key_right_down = false;
            key_space_down = false;
            key_enter_down = false;
        }

        prev_focused = focused;

        if (open) {
            draw_menu();
            // Apply Space/Enter keyboard toggle only if an ImGui widget didn't already consume it this frame.
            if (open && toggle_kbd_edge && !g_any_widget_activated && selected_idx < count) {
                draft[selected_idx] = draft[selected_idx] ? 0u : 1u;
                refresh_draft_status(selected_idx);
            }
        }
    }
    render_chain[Site]();
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION
        || !DT_HOST_HAS_FIELD(api, save_mod_choices)
        || !api->read_mod_choice || !api->save_mod_choices)
        return DT_MOD_ERR_INVALID_ARG;

    const MenuBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27700264Sha)) {
        tbl = &kBuild27700264;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27634278Sha)) {
        tbl = &kBuild27634278;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27601761Sha)) {
        tbl = &kBuild27601761;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27535554Sha)) {
        tbl = &kBuild27535554;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27489676Sha)) {
        tbl = &kBuild27489676;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27427751Sha)) {
        tbl = &kBuild27427751;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27397682Sha)) {
        tbl = &kBuild27397682;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27366926Sha)) {
        tbl = &kBuild27366926;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27314317Sha)) {
        tbl = &kBuild27314317;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27290801Sha)) {
        tbl = &kBuild27290801;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27267753Sha)) {
        tbl = &kBuild27267753;
        g_title_mods_label = "NATIVE MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
        g_title_mods_label = "MODS";
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
        g_title_mods_label = "MODS";
    } else {
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }

    read_choice = api->read_mod_choice;
    save_choices = api->save_mod_choices;
    read_status = (DT_HOST_HAS_FIELD(api, read_mod_status) && api->read_mod_status)
        ? api->read_mod_status : nullptr;
    save_choices_ex = (DT_HOST_HAS_FIELD(api, save_mod_choices_ex) && api->save_mod_choices_ex)
        ? api->save_mod_choices_ex : nullptr;
    is_ms_open = (DT_HOST_HAS_FIELD(api, is_mod_settings_open) && api->is_mod_settings_open)
        ? api->is_mod_settings_open : nullptr;
    set_ms_open = (DT_HOST_HAS_FIELD(api, set_mod_settings_open) && api->set_mod_settings_open)
        ? api->set_mod_settings_open : nullptr;

    async_key_state = resolve<decltype(async_key_state)>(api, tbl->async_key_state);
    get_foreground_window_slot = reinterpret_cast<decltype(get_foreground_window_slot)>(
        resolve_exe_iat_slot(api->exe_base, api->exe_image_size, "user32.dll", "GetForegroundWindow")
    );
    get_window_thread_pid_slot = reinterpret_cast<decltype(get_window_thread_pid_slot)>(
        resolve_exe_iat_slot(api->exe_base, api->exe_image_size, "user32.dll", "GetWindowThreadProcessId")
    );
    get_current_pid_slot = reinterpret_cast<decltype(get_current_pid_slot)>(
        resolve_exe_iat_slot(api->exe_base, api->exe_image_size, "kernel32.dll", "GetCurrentProcessId")
    );

    same_line = resolve<decltype(same_line)>(api, tbl->stock_same_line);
    cursor = resolve<decltype(cursor)>(api, tbl->cursor);
    available = resolve<decltype(available)>(api, tbl->available);
    set_cursor = resolve<decltype(set_cursor)>(api, tbl->set_cursor);
    font_size = resolve<decltype(font_size)>(api, tbl->font_size);
    draw_label = resolve<decltype(draw_label)>(api, tbl->draw_label);
    paper_button = DtPaperButton::resolve(api->resolve_rva(tbl->paper_button),
        tbl == &kBuild27700264 || tbl == &kBuild27634278 || tbl == &kBuild27601761 || tbl == &kBuild27535554 || tbl == &kBuild27489676 || tbl == &kBuild27427751 || tbl == &kBuild27397682 || tbl == &kBuild27366926 ||
        tbl == &kBuild27314317 || tbl == &kBuild27290801 || tbl == &kBuild27267753);
    modal_setup = resolve<decltype(modal_setup)>(api, tbl->modal_setup);
    begin_window = resolve<decltype(begin_window)>(api, tbl->begin_window);
    end_window = resolve<decltype(end_window)>(api, tbl->end_window);
    begin_card = resolve<decltype(begin_card)>(api, tbl->begin_card);
    end_card = resolve<decltype(end_card)>(api, tbl->end_card);
    header = resolve<decltype(header)>(api, tbl->header);
    close_icon = resolve<decltype(close_icon)>(api, tbl->close_icon);
    checkbox = resolve<decltype(checkbox)>(api, tbl->checkbox);
    set_size_constraints = resolve<decltype(set_size_constraints)>(api, tbl->set_size_constraints);
    get_io = resolve<decltype(get_io)>(api, tbl->get_io);
    get_window_drawlist = resolve<decltype(get_window_drawlist)>(api, tbl->get_window_drawlist);
    add_rect_filled = resolve<decltype(add_rect_filled)>(api, tbl->add_rect_filled);
    add_rect = resolve<decltype(add_rect)>(api, tbl->add_rect);
    add_text = resolve<decltype(add_text)>(api, tbl->add_text);
    calc_text_size = resolve<decltype(calc_text_size)>(api, tbl->calc_text_size);
    dummy = resolve<decltype(dummy)>(api, tbl->dummy);

    constexpr void (*hooks[])() = {render_hook<0>, render_hook<1>, render_hook<2>, render_hook<3>};
    for (size_t i = 0; i < 4; ++i) {
        const uint32_t result = api->hook_call(tbl->render_sites[i], tbl->stock_render,
            reinterpret_cast<void*>(hooks[i]), reinterpret_cast<void**>(&render_chain[i]));
        if (result != DT_MOD_OK)
            return result;
    }
    uint32_t result = api->hook_call(tbl->title_site, tbl->stock_same_line,
        reinterpret_cast<void*>(title_hook), reinterpret_cast<void**>(&same_line_chain));
    if (result != DT_MOD_OK)
        return result;

    result = api->hook_call(tbl->pause_end_card_site, tbl->stock_end_card_body,
        reinterpret_cast<void*>(pause_footer_hook), reinterpret_cast<void**>(&pause_end_card_chain));
    if (result != DT_MOD_OK)
        return result;

    str_copy(status_buf, sizeof(status_buf), kDefaultStatus);
    status_kind = StatusKind::Normal;
    ready = true;
    if (api->log)
        api->log(DT_LOG_INFO, kPluginId, "Mod checkboxes available from Main Menu MODS, ESC Pause Menu MODS, or F6.");
    return DT_MOD_OK;
}

extern "C" int DllMain(void*, uint32_t, void*) { return 1; }
