/* Dirt Town Native Mod Loader — Runtime Plugin Host (version.dll)
 *
 * Clean-room Win64 freestanding DLL (zero CRT dependencies, zero network imports):
 *   1. Transparently proxies all 17 Windows version.dll exports to System32\version.dll.
 *   2. Hooks dirttown.exe's PE AddressOfEntryPoint inside DllMain (loader-lock safe).
 *   3. Runs dt_host_bootstrap() on the main thread outside loader lock before main(),
 *      restoring the entry point, verifying dirttown.exe's SHA-256, allocating a
 *      near-exe trampoline slab, and loading all enabled mods/<id>/ plugin DLLs.
 */

#include "../sdk/dt_mod_api.h"
#include "sha256.h"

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
}

namespace {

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

constexpr DWORD kPageExecuteRead = 0x20u;
constexpr DWORD kPageExecuteReadWrite = 0x40u;
constexpr DWORD kMemCommit = 0x1000u;
constexpr DWORD kMemReserve = 0x2000u;
constexpr DWORD kMemFree = 0x10000u;
constexpr DWORD kGenericRead = 0x80000000u;
constexpr DWORD kGenericWrite = 0x40000000u;
constexpr DWORD kFileShareRead = 1u;
constexpr DWORD kCreateAlways = 2u;
constexpr DWORD kOpenExisting = 3u;
constexpr DWORD kFileAttrDir = 0x10u;
constexpr DWORD kFileAttrNormal = 0x80u;
constexpr DWORD kLoadWithAlteredSearchPath = 0x00000008u;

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
K32_IMPORT size_t __stdcall VirtualQuery(const void*, MemoryBasicInfo*, size_t);
K32_IMPORT HANDLE __stdcall GetCurrentProcess(void);
K32_IMPORT BOOL __stdcall FlushInstructionCache(HANDLE, const void*, size_t);
K32_IMPORT void __stdcall OutputDebugStringA(const char*);
K32_IMPORT HANDLE __stdcall CreateFileW(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
K32_IMPORT BOOL __stdcall ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall CloseHandle(HANDLE);
K32_IMPORT BOOL __stdcall MoveFileExW(const char16_t*, const char16_t*, DWORD);
K32_IMPORT HANDLE __stdcall FindFirstFileExW(const char16_t*, DWORD, void*, DWORD, void*, DWORD);
K32_IMPORT BOOL __stdcall FindNextFileW(HANDLE, void*);
K32_IMPORT BOOL __stdcall FindClose(HANDLE);
K32_IMPORT DWORD __stdcall GetFileAttributesW(const char16_t*);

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

constexpr char kStockBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kStockBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

constexpr uint32_t kGraphicsTailCall27184849Rva = 0x12D99E7u;
constexpr uint32_t kGraphicsTailTarget27184849Rva = 0x130A2A0u;
constexpr uint32_t kGraphicsRowHeightOff27184849 = 0xC4u;

constexpr uint32_t kGraphicsTailCall27140130Rva = 0x12675AEu;
constexpr uint32_t kGraphicsTailTarget27140130Rva = 0x1297860u;
constexpr uint32_t kGraphicsRowHeightOff27140130 = 0x50u;

constexpr size_t kTrampolineCapacity = 64 * 1024;
constexpr size_t kMaxHooks = 128;
constexpr size_t kMaxGraphicsRows = 32;
constexpr size_t kMaxMods = 32;
constexpr size_t kMaxPath = 512;

struct CallHookRecord {
    uint32_t site_rva;
    uint8_t opcode;
    void* current_target;
};

struct SdlHookRecord {
    uint32_t thunk_rva;
    uint32_t slot_rva;
    void* current_target;
};

struct JumpHookRecord {
    uint32_t site_rva;
};

struct GraphicsRowRecord {
    DtGraphicsRowFn fn;
    void* user_data;
};

struct DiscoveredPlugin {
    char id[64];
    char name[96];
    char dll_rel[128];
    char req_build[32];
    char req_sha[65];
    char supported_shas[512];
    char conflicts[2304];
    char requires_list[1024];
    int32_t priority;
    bool enabled;
    bool allow_unknown_build;
};

HMODULE g_real_version = nullptr;
uint8_t g_saved_ep[14]{};
bool g_ep_hooked = false;

uintptr_t g_exe_base = 0;
uint32_t g_exe_image_size = 0;
char g_exe_sha256[65]{};
char g_build_id[32]{};
char g_game_dir[kMaxPath]{};
char g_current_mod_dir[kMaxPath]{};
char16_t g_game_dir_w[kMaxPath]{};

HANDLE g_log_handle = nullptr;

uint8_t* g_trampoline_slab = nullptr;
size_t g_trampoline_used = 0;

CallHookRecord g_call_hooks[kMaxHooks]{};
size_t g_call_hook_count = 0;
SdlHookRecord g_sdl_hooks[kMaxHooks]{};
size_t g_sdl_hook_count = 0;
JumpHookRecord g_jump_hooks[kMaxHooks]{};
size_t g_jump_hook_count = 0;

GraphicsRowRecord g_graphics_rows[kMaxGraphicsRows]{};
size_t g_graphics_row_count = 0;
bool g_graphics_tail_hooked = false;
uint32_t g_graphics_row_height_off = kGraphicsRowHeightOff27184849;
bool g_graphics_row_height_indirect = false;

DiscoveredPlugin g_plugins[kMaxMods]{};
size_t g_plugin_count = 0;
constexpr size_t kConfigCapacity = 8192;
constexpr char kChoiceHeader[] = "# Base SHA-256: ";
char g_base_config_hash[65]{};
char g_config_buffer[kConfigCapacity]{};

size_t cstr_len(const char* s) {
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

bool cstr_eq(const char* a, const char* b) {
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

bool bytes_equal(const char* left, const char* right, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (left[i] != right[i])
            return false;
    }
    return true;
}

int cstr_cmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[i]) ? -1 : 1;
        ++i;
    }
    return a[i] == b[i] ? 0 : (a[i] ? 1 : -1);
}

char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool cstr_eq_ci(const char* a, const char* b) {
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

void cstr_copy(char* dst, size_t cap, const char* src) {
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

bool cstr_append(char* dst, size_t cap, const char* src) {
    size_t pos = cstr_len(dst);
    for (size_t i = 0; src && src[i]; ++i) {
        if (pos + 1 >= cap) {
            dst[pos] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
    return true;
}

void cstr_append_u32(char* dst, size_t cap, uint32_t v) {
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
    cstr_append(dst, cap, rev);
}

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

bool is_safe_segment(const char* s) {
    if (!s || !s[0])
        return false;
    bool prev_dot = false;
    for (size_t i = 0; s[i]; ++i) {
        const char c = s[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                     || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!ok)
            return false;
        if (c == '.' && prev_dot)
            return false;
        prev_dot = (c == '.');
    }
    return s[0] != '.';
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
    OutputDebugStringA(line);
    if (g_log_handle && g_log_handle != invalid_handle()) {
        DWORD written = 0;
        WriteFile(g_log_handle, line, static_cast<DWORD>(cstr_len(line)), &written, nullptr);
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
    if (!expected || !replacement || len == 0 || rva + len > g_exe_image_size)
        return DT_MOD_ERR_INVALID_ARG;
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
    if (!matches_expected)
        return DT_MOD_ERR_BYTES_MISMATCH;
    return write_protected(site, replacement, len) ? DT_MOD_OK : DT_MOD_ERR_PROTECT_FAILED;
}

uint32_t api_hook_call(uint32_t call_rva, uint32_t expected_target_rva, void* replacement, void** out_orig) {
    if (!replacement || call_rva + 5 > g_exe_image_size)
        return DT_MOD_ERR_INVALID_ARG;
    auto* site = static_cast<uint8_t*>(resolve_rva(call_rva));
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);

    CallHookRecord* existing = nullptr;
    for (size_t i = 0; i < g_call_hook_count; ++i) {
        if (g_call_hooks[i].site_rva == call_rva) {
            existing = &g_call_hooks[i];
            break;
        }
    }

    void* prev_target = nullptr;
    uint8_t opcode = 0xE8u;
    if (existing) {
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
        if (cur_target != exp_target)
            return DT_MOD_ERR_BYTES_MISMATCH;
        prev_target = reinterpret_cast<void*>(exp_target);
    }

    void* relay = emit_abs_jump(replacement);
    if (!relay)
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel))
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;

    uint8_t patch[5];
    patch[0] = opcode;
    memcpy(patch + 1, &rel, 4);
    if (!write_protected(site, patch, 5))
        return DT_MOD_ERR_PROTECT_FAILED;

    if (out_orig)
        *out_orig = prev_target;
    if (existing) {
        existing->current_target = replacement;
    } else {
        g_call_hooks[g_call_hook_count++] = {call_rva, opcode, replacement};
    }
    return DT_MOD_OK;
}

uint32_t api_hook_sdl_thunk(uint32_t thunk_rva, uint32_t slot_rva, void* replacement, void** out_orig) {
    if (!replacement || thunk_rva + 7 > g_exe_image_size || slot_rva + 8 > g_exe_image_size)
        return DT_MOD_ERR_INVALID_ARG;
    auto* site = static_cast<uint8_t*>(resolve_rva(thunk_rva));
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);
    void* slot_va = resolve_rva(slot_rva);

    SdlHookRecord* existing = nullptr;
    for (size_t i = 0; i < g_sdl_hook_count; ++i) {
        if (g_sdl_hooks[i].thunk_rva == thunk_rva) {
            existing = &g_sdl_hooks[i];
            break;
        }
    }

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
    if (!relay)
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel))
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;

    uint8_t patch[7] = {0xE9u, 0, 0, 0, 0, 0x90u, 0x90u};
    memcpy(patch + 1, &rel, 4);
    if (!write_protected(site, patch, 7))
        return DT_MOD_ERR_PROTECT_FAILED;

    if (out_orig)
        *out_orig = prev_target;
    if (existing) {
        existing->current_target = replacement;
    } else {
        g_sdl_hooks[g_sdl_hook_count++] = {thunk_rva, slot_rva, replacement};
    }
    return DT_MOD_OK;
}

uint32_t api_hook_jump(uint32_t site_rva, const uint8_t* expected, size_t len, void* replacement, void** out_continue) {
    if (!expected || !replacement || len < 5 || len > 32 || site_rva + len > g_exe_image_size)
        return DT_MOD_ERR_INVALID_ARG;
    for (size_t i = 0; i < g_jump_hook_count; ++i) {
        if (g_jump_hooks[i].site_rva == site_rva)
            return DT_MOD_ERR_CONFLICT;
    }
    if (g_jump_hook_count >= kMaxHooks)
        return DT_MOD_ERR_LIMIT_REACHED;
    auto* site = static_cast<uint8_t*>(resolve_rva(site_rva));
    for (size_t i = 0; i < len; ++i) {
        if (site[i] != expected[i])
            return DT_MOD_ERR_BYTES_MISMATCH;
    }
    void* relay = emit_abs_jump(replacement);
    if (!relay)
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;
    const uintptr_t site_va = reinterpret_cast<uintptr_t>(site);
    int32_t rel = 0;
    if (!compute_rel32(site_va + 5, reinterpret_cast<uintptr_t>(relay), rel))
        return DT_MOD_ERR_NO_TRAMPOLINE_SPACE;

    uint8_t patch[32];
    patch[0] = 0xE9u;
    memcpy(patch + 1, &rel, 4);
    for (size_t i = 5; i < len; ++i)
        patch[i] = 0x90u;
    if (!write_protected(site, patch, len))
        return DT_MOD_ERR_PROTECT_FAILED;

    if (out_continue)
        *out_continue = reinterpret_cast<void*>(site_va + len);
    g_jump_hooks[g_jump_hook_count++] = {site_rva};
    return DT_MOD_OK;
}

extern "C" void dt_host_graphics_row_trampoline();
extern "C" void* dt_host_stock_graphics_tail = nullptr;

bool find_pe_section(const char* sec_name, uint32_t& out_va, uint32_t& out_size) {
    out_va = 0;
    out_size = 0;
    const auto* base = reinterpret_cast<const uint8_t*>(g_exe_base);
    if (!base || g_exe_image_size < 0x200u)
        return false;
    uint32_t pe_off = 0;
    memcpy(&pe_off, base + 0x3C, 4);
    if (pe_off + 24u > g_exe_image_size)
        return false;
    uint16_t num_sections = 0;
    uint16_t opt_size = 0;
    memcpy(&num_sections, base + pe_off + 6u, 2);
    memcpy(&opt_size, base + pe_off + 20u, 2);
    const size_t sec_table = static_cast<size_t>(pe_off) + 24u + opt_size;
    if (sec_table + static_cast<size_t>(num_sections) * 40u > g_exe_image_size)
        return false;
    const size_t want_len = cstr_len(sec_name);
    for (uint16_t i = 0; i < num_sections; ++i) {
        const uint8_t* sh = base + sec_table + static_cast<size_t>(i) * 40u;
        bool match = true;
        for (size_t k = 0; k < 8u; ++k) {
            const char c = (k < want_len) ? sec_name[k] : '\0';
            if (static_cast<char>(sh[k]) != c) {
                match = false;
                break;
            }
        }
        if (!match)
            continue;
        uint32_t vsize = 0, vaddr = 0;
        memcpy(&vsize, sh + 8u, 4);
        memcpy(&vaddr, sh + 12u, 4);
        if (vaddr >= g_exe_image_size)
            return false;
        if (vsize > g_exe_image_size - vaddr)
            vsize = g_exe_image_size - vaddr;
        out_va = vaddr;
        out_size = vsize;
        return true;
    }
    return false;
}

/* Forwards-compatible fail-closed scanner for the Settings -> Graphics tail call on unknown builds.
 * Anchors on unique "\0Mirrors\0" in .rdata and unique "E8 rel32; 48 8D 0D disp32" referencing it. */
bool scan_graphics_tail_hook(uint32_t& out_call_rva, uint32_t& out_target_rva,
                             uint32_t& out_row_off, bool& out_indirect) {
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
                return true;
            }
        }
    }
    return false;
}

uint32_t api_register_graphics_row(DtGraphicsRowFn cb, void* user_data) {
    if (!cb)
        return DT_MOD_ERR_INVALID_ARG;
    if (g_graphics_row_count >= kMaxGraphicsRows)
        return DT_MOD_ERR_LIMIT_REACHED;
    if (!g_graphics_tail_hooked) {
        uint32_t call_rva = 0;
        uint32_t target_rva = 0;
        uint32_t row_off = 0;
        bool indirect = false;
        if (cstr_eq(g_build_id, "27184849")) {
            call_rva = kGraphicsTailCall27184849Rva;
            target_rva = kGraphicsTailTarget27184849Rva;
            row_off = kGraphicsRowHeightOff27184849;
            indirect = false;
        } else if (cstr_eq(g_build_id, "27140130")) {
            call_rva = kGraphicsTailCall27140130Rva;
            target_rva = kGraphicsTailTarget27140130Rva;
            row_off = kGraphicsRowHeightOff27140130;
            indirect = false;
        } else if (scan_graphics_tail_hook(call_rva, target_rva, row_off, indirect)) {
            host_log(DT_LOG_INFO, "host", "Resolved Settings -> Graphics tail hook via signature fallback on unknown build");
        } else {
            host_log(DT_LOG_WARN, "host", "Unsupported build for register_graphics_row (signature scan did not uniquely match)");
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
        }
        g_graphics_row_height_off = row_off;
        g_graphics_row_height_indirect = indirect;
        const uint32_t rc = api_hook_call(
            call_rva,
            target_rva,
            reinterpret_cast<void*>(&dt_host_graphics_row_trampoline),
            &dt_host_stock_graphics_tail
        );
        if (rc != DT_MOD_OK)
            return rc;
        g_graphics_tail_hooked = true;
    }
    g_graphics_rows[g_graphics_row_count++] = {cb, user_data};
    return DT_MOD_OK;
}

bool read_file_text_w(const char16_t* path, char* out, size_t cap, size_t& out_len) {
    out_len = 0;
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

bool compute_exe_sha256(const char16_t* exe_path, char out_hex[65]) {
    HANDLE h = CreateFileW(exe_path, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (h == invalid_handle() || !h)
        return false;
    dt_sha256::State st;
    dt_sha256::init(st);
    static uint8_t buf[65536];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf, sizeof(buf), &got, nullptr) || got == 0)
            break;
        dt_sha256::update(st, buf, got);
    }
    CloseHandle(h);
    dt_sha256::final_hex(st, out_hex);
    return true;
}

/* Minimal field lookup for flat/one-level mod.json manifests. */
const char* find_json_value(const char* text, const char* key) {
    const size_t klen = cstr_len(key);
    for (size_t i = 0; text[i]; ++i) {
        if (text[i] != '"')
            continue;
        size_t j = 0;
        while (j < klen && text[i + 1 + j] == key[j])
            ++j;
        if (j != klen || text[i + 1 + j] != '"')
            continue;
        size_t p = i + 2 + klen;
        while (text[p] == ' ' || text[p] == '\t' || text[p] == '\r' || text[p] == '\n')
            ++p;
        if (text[p] != ':')
            continue;
        ++p;
        while (text[p] == ' ' || text[p] == '\t' || text[p] == '\r' || text[p] == '\n')
            ++p;
        return text + p;
    }
    return nullptr;
}

bool extract_json_string(const char* text, const char* key, char* out, size_t cap) {
    out[0] = '\0';
    const char* value = find_json_value(text, key);
    if (!value || *value++ != '"')
        return false;
    size_t length = 0;
    while (*value && *value != '"') {
        if (*value == '\\' && value[1])
            ++value;
        if (length + 1 < cap)
            out[length++] = *value;
        ++value;
    }
    out[length] = '\0';
    return *value == '"';
}

void extract_json_array_raw(const char* text, const char* key, char* out, size_t cap) {
    out[0] = '\0';
    const char* value = find_json_value(text, key);
    if (!value || *value++ != '[')
        return;
    size_t length = 0;
    while (value[length] && value[length] != ']' && length + 1 < cap)
        ++length;
    memcpy(out, value, length);
    out[length] = '\0';
}

void extract_conflicts(const char* text, DiscoveredPlugin& plugin) {
    extract_json_array_raw(text, "conflicts", plugin.conflicts, sizeof(plugin.conflicts));
}

void extract_requires(const char* text, DiscoveredPlugin& plugin) {
    extract_json_array_raw(text, "requires", plugin.requires_list, sizeof(plugin.requires_list));
}

void extract_supported_shas(const char* text, DiscoveredPlugin& plugin) {
    extract_json_array_raw(text, "supported_exe_sha256", plugin.supported_shas, sizeof(plugin.supported_shas));
}

bool extract_json_bool(const char* text, const char* key) {
    const char* value = find_json_value(text, key);
    if (!value)
        return false;
    return bytes_equal(value, "true", 4u);
}

bool json_array_contains_string(const char* raw_array, const char* needle) {
    const size_t nlen = cstr_len(needle);
    if (!nlen || !raw_array)
        return false;
    const char* cursor = raw_array;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (static_cast<size_t>(cursor - start) == nlen && bytes_equal(start, needle, nlen))
            return true;
        if (*cursor)
            ++cursor;
    }
    return false;
}

bool plugin_supports_running_exe(const DiscoveredPlugin& p) {
    if (!g_exe_sha256[0])
        return p.allow_unknown_build;
    if (!p.req_sha[0] && !p.supported_shas[0])
        return true;
    if (p.req_sha[0] && cstr_eq(p.req_sha, g_exe_sha256))
        return true;
    if (p.supported_shas[0] && json_array_contains_string(p.supported_shas, g_exe_sha256))
        return true;
    return p.allow_unknown_build;
}

bool requires_satisfied(const DiscoveredPlugin& plugin, const uint8_t* enabled, char* missing_out, size_t missing_cap) {
    if (missing_out && missing_cap)
        missing_out[0] = '\0';
    const char* cursor = plugin.requires_list;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        const size_t len = static_cast<size_t>(cursor - start);
        if (len > 0 && len < 64) {
            char dep[64];
            memcpy(dep, start, len);
            dep[len] = '\0';
            bool found = false;
            for (size_t k = 0; k < g_plugin_count; ++k) {
                const bool is_en = enabled ? (enabled[k] != 0) : g_plugins[k].enabled;
                if (is_en && cstr_eq(g_plugins[k].id, dep)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                if (missing_out && missing_cap)
                    cstr_copy(missing_out, missing_cap, dep);
                return false;
            }
        }
        if (*cursor)
            ++cursor;
    }
    return true;
}

bool conflicts_with(const DiscoveredPlugin& plugin, const char* id) {
    const size_t id_len = cstr_len(id);
    const char* cursor = plugin.conflicts;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (static_cast<size_t>(cursor - start) == id_len && bytes_equal(start, id, id_len))
            return true;
        if (*cursor)
            ++cursor;
    }
    return false;
}

void parse_dt_mods_toml(const char* text, DiscoveredPlugin* mods, size_t count) {
    enum Sec { sec_none, sec_enabled, sec_priority };
    Sec sec = sec_none;
    size_t pos = 0;
    while (text[pos]) {
        size_t eol = pos;
        while (text[eol] && text[eol] != '\n')
            ++eol;
        size_t s = pos;
        while (s < eol && (text[s] == ' ' || text[s] == '\t' || text[s] == '\r'))
            ++s;
        size_t e = eol;
        for (size_t k = s; k < eol; ++k) {
            if (text[k] == '#') {
                e = k;
                break;
            }
        }
        while (e > s && (text[e - 1] == ' ' || text[e - 1] == '\t' || text[e - 1] == '\r'))
            --e;
        pos = text[eol] ? eol + 1 : eol;
        if (s >= e)
            continue;
        if (text[s] == '[' && text[e - 1] == ']') {
            char header[32];
            size_t hl = (e - 1) - (s + 1);
            if (hl >= sizeof(header))
                hl = sizeof(header) - 1;
            memcpy(header, text + s + 1, hl);
            header[hl] = '\0';
            if (cstr_eq(header, "enabled"))
                sec = sec_enabled;
            else if (cstr_eq(header, "priority"))
                sec = sec_priority;
            else
                sec = sec_none;
            continue;
        }
        if (sec == sec_none)
            continue;
        size_t eq = s;
        while (eq < e && text[eq] != '=')
            ++eq;
        if (eq >= e)
            continue;
        size_t ks = s, ke = eq;
        while (ke > ks && (text[ke - 1] == ' ' || text[ke - 1] == '\t'))
            --ke;
        if (ke >= ks + 2 && text[ks] == '"' && text[ke - 1] == '"') {
            ++ks;
            --ke;
        }
        size_t vs = eq + 1, ve = e;
        while (vs < ve && (text[vs] == ' ' || text[vs] == '\t'))
            ++vs;
        char id[64];
        size_t il = ke - ks;
        if (il == 0 || il >= sizeof(id))
            continue;
        memcpy(id, text + ks, il);
        id[il] = '\0';
        char val[32];
        size_t vl = ve - vs;
        if (vl == 0 || vl >= sizeof(val))
            continue;
        memcpy(val, text + vs, vl);
        val[vl] = '\0';

        for (size_t i = 0; i < count; ++i) {
            if (!cstr_eq(mods[i].id, id))
                continue;
            if (sec == sec_enabled) {
                if (cstr_eq_ci(val, "true"))
                    mods[i].enabled = true;
                else if (cstr_eq_ci(val, "false"))
                    mods[i].enabled = false;
            } else if (sec == sec_priority) {
                int32_t sign = 1, acc = 0;
                size_t p = 0;
                if (val[0] == '-') { sign = -1; p = 1; }
                bool ok = val[p] != '\0';
                for (; val[p]; ++p) {
                    if (val[p] < '0' || val[p] > '9') { ok = false; break; }
                    acc = acc * 10 + (val[p] - '0');
                }
                if (ok)
                    mods[i].priority = sign * acc;
            }
        }
    }
}

void config_path(const char* filename, char16_t (&path)[kMaxPath]) {
    char full[kMaxPath];
    cstr_copy(full, sizeof(full), g_game_dir);
    cstr_append(full, sizeof(full), filename);
    utf8_to_wide(full, path, kMaxPath);
}

bool read_base_config(char (&digest)[65]) {
    char16_t path[kMaxPath];
    config_path("\\dt_mods.toml", path);
    size_t size = 0;
    if (!read_file_text_w(path, g_config_buffer, sizeof(g_config_buffer), size)
        && GetFileAttributesW(path) != 0xffffffffu)
        return false;
    if (size == sizeof(g_config_buffer) - 1)
        return false;
    dt_sha256::State hash;
    dt_sha256::init(hash);
    dt_sha256::update(hash, reinterpret_cast<const uint8_t*>(g_config_buffer), size);
    dt_sha256::final_hex(hash, digest);
    return true;
}

bool valid_choices(const uint8_t* enabled) {
    for (size_t i = 0; i < g_plugin_count; ++i) {
        if (!enabled[i])
            continue;
        for (size_t j = 0; j < i; ++j) {
            if (enabled[j] && (conflicts_with(g_plugins[i], g_plugins[j].id)
                            || conflicts_with(g_plugins[j], g_plugins[i].id)))
                return false;
        }
        if (!requires_satisfied(g_plugins[i], enabled, nullptr, 0))
            return false;
    }
    return true;
}

bool read_mod_choice(size_t index, DtModChoice* choice) {
    if (index >= g_plugin_count || !choice)
        return false;
    const auto& plugin = g_plugins[index];
    *choice = {plugin.id, plugin.name, static_cast<uint8_t>(plugin.enabled)};
    return true;
}

uint32_t save_mod_choices(const uint8_t* enabled, size_t count) {
    if (!enabled || count != g_plugin_count)
        return DT_MOD_ERR_INVALID_ARG;
    if (!valid_choices(enabled))
        return DT_MOD_ERR_CONFLICT;

    char current_hash[65];
    if (!read_base_config(current_hash) || !cstr_eq(current_hash, g_base_config_hash))
        return DT_MOD_ERR_STALE_CONFIGURATION;

    // Keep desktop priorities and manual configuration intact. The hash binds
    // these choices to the desktop deployment from which the menu was opened.
    cstr_copy(g_config_buffer, sizeof(g_config_buffer), kChoiceHeader);
    cstr_append(g_config_buffer, sizeof(g_config_buffer), current_hash);
    cstr_append(g_config_buffer, sizeof(g_config_buffer), "\n[enabled]\n");
    for (size_t i = 0; i < count; ++i) {
        cstr_append(g_config_buffer, sizeof(g_config_buffer), "\"");
        cstr_append(g_config_buffer, sizeof(g_config_buffer), g_plugins[i].id);
        cstr_append(g_config_buffer, sizeof(g_config_buffer), enabled[i] ? "\" = true\n" : "\" = false\n");
    }

    char16_t path[kMaxPath], temp[kMaxPath];
    config_path("\\dt_mods.ingame.toml", path);
    config_path("\\dt_mods.ingame.toml.tmp", temp);
    HANDLE file = CreateFileW(temp, kGenericWrite, 0, nullptr, kCreateAlways, kFileAttrNormal, nullptr);
    if (file == invalid_handle() || !file)
        return DT_MOD_ERR_PROTECT_FAILED;
    const auto size = static_cast<DWORD>(cstr_len(g_config_buffer));
    DWORD written = 0;
    const bool ok = WriteFile(file, g_config_buffer, size, &written, nullptr) && written == size;
    CloseHandle(file);
    if (!ok || !MoveFileExW(temp, path, 0x9u)) // Replace existing, write through.
        return DT_MOD_ERR_PROTECT_FAILED;
    return DT_MOD_OK;
}

void apply_ingame_choices() {
    static DiscoveredPlugin choices[kMaxMods];
    char16_t path[kMaxPath];
    config_path("\\dt_mods.ingame.toml", path);
    size_t size = 0;
    if (!read_file_text_w(path, g_config_buffer, sizeof(g_config_buffer), size)
        || size <= sizeof(kChoiceHeader) + 64 || size == sizeof(g_config_buffer) - 1)
        return;
    char header[sizeof(kChoiceHeader) + 65];
    cstr_copy(header, sizeof(header), kChoiceHeader);
    cstr_append(header, sizeof(header), g_base_config_hash);
    const size_t header_len = cstr_len(header);
    if (!bytes_equal(g_config_buffer, header, header_len) || g_config_buffer[header_len] != '\n')
        return;

    memcpy(choices, g_plugins, g_plugin_count * sizeof(DiscoveredPlugin));
    parse_dt_mods_toml(g_config_buffer + header_len + 1, choices, g_plugin_count);
    uint8_t enabled[kMaxMods];
    for (size_t i = 0; i < g_plugin_count; ++i)
        enabled[i] = choices[i].enabled;
    if (!valid_choices(enabled)) {
        host_log(DT_LOG_WARN, "host", "Ignoring conflicting in-game mod choices.");
        return;
    }
    for (size_t i = 0; i < g_plugin_count; ++i)
        g_plugins[i].enabled = enabled[i];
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

} // namespace

extern "C" {

void* dt_version_procs[17]{};
void* dt_ep_address = nullptr;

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
        g_graphics_rows[i].fn(settings_ptr, row_height, g_graphics_rows[i].user_data);
}

void dt_host_bootstrap() {
    // 1. Immediately restore original dirttown.exe entry point bytes before doing anything else.
    if (g_ep_hooked && dt_ep_address) {
        write_protected(dt_ep_address, g_saved_ep, sizeof(g_saved_ep));
        g_ep_hooked = false;
    }

    // 2. Pre-warm real System32\version.dll exports cleanly outside DllMain loader lock.
    load_real_version_dll();
    for (uint32_t i = 0; i < 17u; ++i)
        dt_resolve_version_export(i);

    // 3. Resolve game directory and open dt_mod_loader.log.
    char16_t exe_path_w[kMaxPath];
    const DWORD exe_len = GetModuleFileNameW(nullptr, exe_path_w, kMaxPath - 1);
    if (!exe_len || exe_len >= kMaxPath - 1)
        return;
    exe_path_w[exe_len] = 0;
    DWORD sep = 0;
    for (DWORD i = 0; i < exe_len; ++i) {
        if (exe_path_w[i] == u'\\' || exe_path_w[i] == u'/')
            sep = i;
    }
    for (DWORD i = 0; i < sep; ++i)
        g_game_dir_w[i] = exe_path_w[i];
    g_game_dir_w[sep] = 0;
    wide_to_utf8(g_game_dir_w, g_game_dir, sizeof(g_game_dir));

    char log_path_u8[kMaxPath];
    cstr_copy(log_path_u8, sizeof(log_path_u8), g_game_dir);
    cstr_append(log_path_u8, sizeof(log_path_u8), "\\dt_mod_loader.log");
    char16_t log_path_w[kMaxPath];
    utf8_to_wide(log_path_u8, log_path_w, kMaxPath);
    g_log_handle = CreateFileW(log_path_w, kGenericWrite, kFileShareRead, nullptr, kCreateAlways, kFileAttrNormal, nullptr);

    host_log(DT_LOG_INFO, "host", "Dirt Town Native Mod Loader runtime host v0.4.0 (ABI v1) starting");

    // 4. Verify running dirttown.exe hash so mismatched Steam updates safely skip plugins.
    if (compute_exe_sha256(exe_path_w, g_exe_sha256)) {
        if (cstr_eq(g_exe_sha256, kStockBuild27184849Sha))
            cstr_copy(g_build_id, sizeof(g_build_id), "27184849");
        else if (cstr_eq(g_exe_sha256, kStockBuild27140130Sha))
            cstr_copy(g_build_id, sizeof(g_build_id), "27140130");
        else
            cstr_copy(g_build_id, sizeof(g_build_id), "unknown");
        char msg[160];
        cstr_copy(msg, sizeof(msg), "dirttown.exe SHA-256=");
        cstr_append(msg, sizeof(msg), g_exe_sha256);
        cstr_append(msg, sizeof(msg), " build=");
        cstr_append(msg, sizeof(msg), g_build_id);
        host_log(DT_LOG_INFO, "host", msg);
    } else {
        cstr_copy(g_exe_sha256, sizeof(g_exe_sha256), "");
        cstr_copy(g_build_id, sizeof(g_build_id), "unknown");
        host_log(DT_LOG_WARN, "host", "Could not hash dirttown.exe on disk");
    }

    if (!allocate_trampoline_slab()) {
        host_log(DT_LOG_ERROR, "host", "Failed to allocate near-exe trampoline slab; skipping all plugins");
        return;
    }

    // 5. Discover mods/<id>/mod.json packages.
    char pat_u8[kMaxPath];
    cstr_copy(pat_u8, sizeof(pat_u8), g_game_dir);
    cstr_append(pat_u8, sizeof(pat_u8), "\\mods\\*");
    char16_t pat_w[kMaxPath];
    utf8_to_wide(pat_u8, pat_w, kMaxPath);

    Win32FindDataW fd{};
    HANDLE find = FindFirstFileExW(pat_w, 1u, &fd, 0u, nullptr, 0u);
    if (find != invalid_handle() && find) {
        static char json_buf[8192];
        do {
            if ((fd.attributes & kFileAttrDir) == 0 || g_plugin_count >= kMaxMods)
                continue;
            char dir_id[64];
            wide_to_utf8(fd.file_name, dir_id, sizeof(dir_id));
            if (!is_safe_segment(dir_id))
                continue;

            char mpath_u8[kMaxPath];
            cstr_copy(mpath_u8, sizeof(mpath_u8), g_game_dir);
            cstr_append(mpath_u8, sizeof(mpath_u8), "\\mods\\");
            cstr_append(mpath_u8, sizeof(mpath_u8), dir_id);
            cstr_append(mpath_u8, sizeof(mpath_u8), "\\mod.json");
            char16_t mpath_w[kMaxPath];
            utf8_to_wide(mpath_u8, mpath_w, kMaxPath);

            size_t jlen = 0;
            if (!read_file_text_w(mpath_w, json_buf, sizeof(json_buf), jlen) || jlen == 0)
                continue;

            char dll_rel[128];
            if (!extract_json_string(json_buf, "dll", dll_rel, sizeof(dll_rel)) || !is_safe_segment(dll_rel))
                continue;

            auto& p = g_plugins[g_plugin_count++];
            memset(&p, 0, sizeof(p));
            cstr_copy(p.id, sizeof(p.id), dir_id);
            if (!extract_json_string(json_buf, "name", p.name, sizeof(p.name)) || !p.name[0])
                cstr_copy(p.name, sizeof(p.name), dir_id);
            cstr_copy(p.dll_rel, sizeof(p.dll_rel), dll_rel);
            extract_json_string(json_buf, "steam_build_id", p.req_build, sizeof(p.req_build));
            extract_json_string(json_buf, "stock_exe_sha256", p.req_sha, sizeof(p.req_sha));
            extract_supported_shas(json_buf, p);
            p.allow_unknown_build = extract_json_bool(json_buf, "allow_unknown_build");
            extract_conflicts(json_buf, p);
            extract_requires(json_buf, p);
            p.priority = 50;
            p.enabled = true;
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }

    // 6. Apply dt_mods.toml enabled/priority overrides if present.
    if (read_base_config(g_base_config_hash)) {
        parse_dt_mods_toml(g_config_buffer, g_plugins, g_plugin_count);
        apply_ingame_choices();
    }

    // Insertion sort by descending priority, then lexicographical id.
    for (size_t i = 1; i < g_plugin_count; ++i) {
        DiscoveredPlugin key = g_plugins[i];
        size_t j = i;
        while (j > 0 && (g_plugins[j - 1].priority < key.priority
                         || (g_plugins[j - 1].priority == key.priority && cstr_cmp(g_plugins[j - 1].id, key.id) > 0))) {
            g_plugins[j] = g_plugins[j - 1];
            --j;
        }
        g_plugins[j] = key;
    }

    // 7. Load each enabled plugin DLL and call dt_mod_init(&api).
    DtHostApi api{};
    api.api_version = DT_HOST_API_VERSION;
    api.struct_size = sizeof(DtHostApi);
    api.exe_base = g_exe_base;
    api.exe_image_size = g_exe_image_size;
    api.exe_sha256 = g_exe_sha256;
    api.build_id = g_build_id;
    api.game_dir = g_game_dir;
    api.mod_dir = g_current_mod_dir;
    api.log = host_log;
    api.resolve_rva = resolve_rva;
    api.patch_bytes = api_patch_bytes;
    api.hook_call = api_hook_call;
    api.hook_sdl_thunk = api_hook_sdl_thunk;
    api.hook_jump = api_hook_jump;
    api.register_graphics_row = api_register_graphics_row;
    api.read_mod_choice = read_mod_choice;
    api.save_mod_choices = save_mod_choices;

    uint32_t loaded_ok = 0;
    for (size_t i = 0; i < g_plugin_count; ++i) {
        auto& p = g_plugins[i];
        if (!p.enabled) {
            char msg[160];
            cstr_copy(msg, sizeof(msg), "Skipping disabled plugin: ");
            cstr_append(msg, sizeof(msg), p.id);
            host_log(DT_LOG_INFO, "host", msg);
            continue;
        }
        if (!plugin_supports_running_exe(p)) {
            char msg[220];
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': targets build ");
            cstr_append(msg, sizeof(msg), p.req_build[0] ? p.req_build : "other");
            cstr_append(msg, sizeof(msg), " (running game hash differs)");
            host_log(DT_LOG_WARN, "host", msg);
            p.enabled = false;
            continue;
        }

        char missing_dep[64];
        if (!requires_satisfied(p, nullptr, missing_dep, sizeof(missing_dep))) {
            char msg[240];
            cstr_copy(msg, sizeof(msg), "Skipping plugin '");
            cstr_append(msg, sizeof(msg), p.id);
            cstr_append(msg, sizeof(msg), "': required mod '");
            cstr_append(msg, sizeof(msg), missing_dep);
            cstr_append(msg, sizeof(msg), "' is not enabled");
            host_log(DT_LOG_ERROR, "host", msg);
            p.enabled = false;
            continue;
        }

        cstr_copy(g_current_mod_dir, sizeof(g_current_mod_dir), g_game_dir);
        cstr_append(g_current_mod_dir, sizeof(g_current_mod_dir), "\\mods\\");
        cstr_append(g_current_mod_dir, sizeof(g_current_mod_dir), p.id);

        char dll_u8[kMaxPath];
        cstr_copy(dll_u8, sizeof(dll_u8), g_current_mod_dir);
        cstr_append(dll_u8, sizeof(dll_u8), "\\");
        cstr_append(dll_u8, sizeof(dll_u8), p.dll_rel);
        char16_t dll_w[kMaxPath];
        utf8_to_wide(dll_u8, dll_w, kMaxPath);

        HMODULE mod = LoadLibraryExW(dll_w, nullptr, kLoadWithAlteredSearchPath);
        if (!mod) {
            char msg[256];
            cstr_copy(msg, sizeof(msg), "LoadLibraryExW failed for ");
            cstr_append(msg, sizeof(msg), dll_u8);
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }
        const auto init_fn = reinterpret_cast<DtModInitFn>(GetProcAddress(mod, "dt_mod_init"));
        if (!init_fn) {
            char msg[200];
            cstr_copy(msg, sizeof(msg), "Plugin missing dt_mod_init export: ");
            cstr_append(msg, sizeof(msg), p.id);
            host_log(DT_LOG_ERROR, "host", msg);
            continue;
        }
        const uint32_t rc = init_fn(&api);
        char msg[200];
        cstr_copy(msg, sizeof(msg), "Plugin '");
        cstr_append(msg, sizeof(msg), p.name);
        cstr_append(msg, sizeof(msg), "' (");
        cstr_append(msg, sizeof(msg), p.id);
        cstr_append(msg, sizeof(msg), ") init returned ");
        cstr_append_u32(msg, sizeof(msg), rc);
        host_log(rc == DT_MOD_OK ? DT_LOG_INFO : DT_LOG_ERROR, "host", msg);
        if (rc == DT_MOD_OK)
            ++loaded_ok;
    }

    // Enforce W^X on trampoline slab once all startup hooks are installed.
    DWORD old_prot = 0;
    VirtualProtect(g_trampoline_slab, kTrampolineCapacity, kPageExecuteRead, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), g_trampoline_slab, g_trampoline_used);

    char done_msg[128];
    cstr_copy(done_msg, sizeof(done_msg), "Host bootstrap complete: ");
    cstr_append_u32(done_msg, sizeof(done_msg), loaded_ok);
    cstr_append(done_msg, sizeof(done_msg), " plugin(s) active.");
    host_log(DT_LOG_INFO, "host", done_msg);
}

extern void dt_host_ep_trampoline();

BOOL __stdcall DllMain(HMODULE self, DWORD reason, void*) {
    if (reason != 1u) // DLL_PROCESS_ATTACH
        return 1;
    DisableThreadLibraryCalls(self);

    char16_t exe_path[kMaxPath];
    const DWORD len = GetModuleFileNameW(nullptr, exe_path, kMaxPath - 1);
    if (!len || len >= kMaxPath - 1)
        return 1;
    exe_path[len] = 0;
    if (!ends_with_dirttown_exe(exe_path))
        return 1;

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
