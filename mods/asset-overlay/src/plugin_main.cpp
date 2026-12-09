/* Dirt Town Asset & TOML Overlay Plugin (asset_overlay.dll)
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 *
 * Clean-room freestanding Win64 C++20 DLL (kernel32.dll-only imports, dt_mod_init-only export):
 *   - Known builds (27184849 & 27140130): hooks Dirt Town's 6 central data.pack reader/query
 *     call sites (readEntry, findEntry x2, isDir x2, listDir) with full in-memory loose-file
 *     overrides, ordered overlay roots (dt_overlays/order.toml), full-.toml key-level merging,
 *     and single-occurrence [[site_edit]] text patching (dt_overlays/site_edits.toml).
 *   - Unknown future builds (allow_unknown_build = true): fail-closed AOB scanner locates the
 *     unique ReadPackOrFile prologue in .text and installs a 19-byte stolen-prologue trampoline
 *     redirecting matching data-relative reads to loose disk override files without touching
 *     stock data.pack or requiring build-specific allocator RVAs.
 *   - Publishes the backwards-compatible "dt.asset_overlay" v1 C service API.
 */

#include "dt_asset_overlay_api.h"
#include "dt_mod_api.h"
#include "overlay_core.h"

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

void* dt_overlay_aob_read_cont = nullptr;

// Stolen 19-byte position-independent prologue of ReadPackOrFile for unknown-build AOB survival mode.
// Lives in the DLL's RX .text section (W^X clean; zero RWX pages allocated).
__attribute__((naked)) uint64_t dt_overlay_read_pack_or_file_orig(
    const dt_overlay::GccString* /*path*/,
    void* /*out*/,
    uint64_t /*arg3*/,
    uint64_t /*arg4*/
) {
    __asm__ __volatile__(
        "pushq %%r15\n\t"
        "pushq %%r14\n\t"
        "pushq %%r13\n\t"
        "pushq %%r12\n\t"
        "pushq %%rbp\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rbx\n\t"
        "subq $0x428, %%rsp\n\t"
        "jmp *dt_overlay_aob_read_cont(%%rip)\n\t"
        ::: "memory"
    );
}
}

namespace {

using namespace dt_overlay;

using HANDLE = void*;
using HMODULE = void*;
using BOOL = int32_t;
using DWORD = uint32_t;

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

struct alignas(8) Win32CriticalSection {
    uint8_t opaque[40];
};

constexpr DWORD kGenericRead = 0x80000000u;
constexpr DWORD kFileShareRead = 1u;
constexpr DWORD kOpenExisting = 3u;
constexpr DWORD kFileAttrDir = 0x10u;
constexpr DWORD kFileAttrNormal = 0x80u;
constexpr DWORD kInvalidFileAttr = 0xFFFFFFFFu;
constexpr DWORD kMemCommit = 0x1000u;
constexpr DWORD kMemReserve = 0x2000u;
constexpr DWORD kMemRelease = 0x8000u;
constexpr DWORD kPageReadWrite = 0x04u;
constexpr size_t kMaxAssetFileBytes = 64u * 1024u * 1024u;
constexpr size_t kMaxTomlMergeBytes = 4u * 1024u * 1024u;
constexpr size_t kMaxPatchesPerFile = 32u;
constexpr size_t kMaxSiteEditsPerFile = 32u;
constexpr size_t kWalkQueueCap = 128u;

inline HANDLE invalid_handle() {
    return reinterpret_cast<HANDLE>(~uintptr_t{0});
}

#define K32_IMPORT extern "C" __declspec(dllimport)
K32_IMPORT BOOL __stdcall DisableThreadLibraryCalls(HMODULE);
K32_IMPORT HANDLE __stdcall CreateFileW(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
K32_IMPORT BOOL __stdcall GetFileSizeEx(HANDLE, int64_t*);
K32_IMPORT BOOL __stdcall ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall CloseHandle(HANDLE);
K32_IMPORT HANDLE __stdcall FindFirstFileExW(const char16_t*, DWORD, void*, DWORD, void*, DWORD);
K32_IMPORT BOOL __stdcall FindNextFileW(HANDLE, void*);
K32_IMPORT BOOL __stdcall FindClose(HANDLE);
K32_IMPORT DWORD __stdcall GetFileAttributesW(const char16_t*);
K32_IMPORT void* __stdcall VirtualAlloc(void*, size_t, DWORD, DWORD);
K32_IMPORT BOOL __stdcall VirtualFree(void*, size_t, DWORD);
K32_IMPORT void __stdcall InitializeCriticalSection(Win32CriticalSection*);
K32_IMPORT void __stdcall EnterCriticalSection(Win32CriticalSection*);
K32_IMPORT void __stdcall LeaveCriticalSection(Win32CriticalSection*);

struct AssetOverlayProfile {
    uint32_t read_entry_call;
    uint32_t read_entry_target;
    uint32_t is_file_call;
    uint32_t exists_file_call;
    uint32_t find_entry_target;
    uint32_t is_dir_call;
    uint32_t exists_dir_call;
    uint32_t is_dir_target;
    uint32_t list_dir_call;
    uint32_t list_dir_target;
    uint32_t op_new;
    uint32_t op_delete;
};

constexpr AssetOverlayProfile kOverlay27184849 = {
    0x1343229u, 0x133EB70u,
    0x1340536u, 0x13406EEu, 0x133E690u,
    0x1340396u, 0x13407EBu, 0x133E7B0u,
    0x13422A1u, 0x1340870u,
    0x1B43C40u, 0x1B43BE0u,
};

constexpr AssetOverlayProfile kOverlay27140130 = {
    0x12D04E9u, 0x12CBE70u,
    0x12CD816u, 0x12CD9CEu, 0x12CB990u,
    0x12CD676u, 0x12CDACBu, 0x12CBAB0u,
    0x12CF561u, 0x12CDB50u,
    0x1ACC5C0u, 0x1ACC540u,
};

// Unique 30-byte ReadPackOrFile prologue signature for unknown-build fail-closed AOB survival mode:
//   push r15..rbx; sub rsp, 0x428; lea rdi, [rsp+0x80]; mov r12, rcx
// Bytes [0..19) are completely position-independent and stolen by dt_overlay_read_pack_or_file_orig.
constexpr uint8_t kReadPackOrFileSig[30] = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
    0x55u, 0x57u, 0x56u, 0x53u,
    0x48u, 0x81u, 0xECu, 0x28u, 0x04u, 0x00u, 0x00u,
    0x48u, 0x8Du, 0xBCu, 0x24u, 0x80u, 0x00u, 0x00u, 0x00u,
    0x49u, 0x89u, 0xCCu,
};
constexpr size_t kReadPackOrFilePrologueLen = 19u;

using PackReadEntryFn = uint8_t (*)(void* pack, const GccString* norm_key, GccString* out);
using PackFindEntryFn = const void* (*)(void* pack, const GccString* norm_key);
using PackIsDirFn = uint8_t (*)(void* pack, const GccString* norm_key);
using PackListDirFn = GccStringVec* (*)(GccStringVec* sret_out, void* pack, const GccString* norm_key);

const DtHostApi* g_api = nullptr;
const AssetOverlayProfile* g_profile = nullptr;
GameOpNewFn g_game_new = nullptr;
GameOpDeleteFn g_game_delete = nullptr;

PackReadEntryFn g_orig_read_entry = nullptr;
PackFindEntryFn g_orig_is_file_find = nullptr;
PackFindEntryFn g_orig_exists_find = nullptr;
PackIsDirFn g_orig_is_dir = nullptr;
PackIsDirFn g_orig_exists_dir = nullptr;
PackListDirFn g_orig_list_dir = nullptr;

bool g_aob_survival_mode = false;
uint32_t g_aob_read_rva = 0;

Win32CriticalSection g_lock{};
OverlayIndex g_index{};

// Non-null sentinel returned from hooked Pack::findEntry for virtual overlay files.
uint64_t g_virtual_entry_sentinel = 0x44544F564C415931ull;

__attribute__((noinline))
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

__attribute__((noinline))
void wide_to_utf8(const char16_t* src, char* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0;
    for (size_t i = 0; src && src[i]; ++i) {
        const uint32_t cp = src[i];
        if (cp < 0x80u) {
            if (pos + 1 >= cap) break;
            dst[pos++] = static_cast<char>(cp);
        } else if (cp < 0x800u) {
            if (pos + 2 >= cap) break;
            dst[pos++] = static_cast<char>(0xC0u | (cp >> 6));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else {
            if (pos + 3 >= cap) break;
            dst[pos++] = static_cast<char>(0xE0u | (cp >> 12));
            dst[pos++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    dst[pos] = '\0';
}

__attribute__((noinline))
void append_str(char* dst, size_t cap, const char* src) {
    size_t pos = str_len(dst);
    for (size_t i = 0; src && src[i] && pos + 1 < cap; ++i)
        dst[pos++] = src[i];
    if (cap)
        dst[pos] = '\0';
}

void append_rel_win_path(char* dst, size_t cap, const char* rel_slash_path) {
    size_t pos = str_len(dst);
    if (pos > 0 && dst[pos - 1] != '\\' && pos + 1 < cap)
        dst[pos++] = '\\';
    for (size_t i = 0; rel_slash_path && rel_slash_path[i] && pos + 1 < cap; ++i) {
        const char c = rel_slash_path[i];
        dst[pos++] = (c == '/') ? '\\' : c;
    }
    if (cap)
        dst[pos] = '\0';
}

void append_u32(char* dst, size_t cap, uint32_t v) {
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
    append_str(dst, cap, rev);
}

void append_hex32(char* dst, size_t cap, uint32_t v) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    char buf[11];
    buf[0] = '0';
    buf[1] = 'x';
    size_t pos = 2;
    bool started = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const uint32_t nib = (v >> shift) & 0xFu;
        if (nib != 0u || started || shift == 0) {
            buf[pos++] = kHex[nib];
            started = true;
        }
    }
    buf[pos] = '\0';
    append_str(dst, cap, buf);
}

__attribute__((noinline))
uint8_t* read_disk_file_alloc(const char* path_u8, size_t max_bytes, size_t& out_size) {
    out_size = 0;
    char16_t path_w[kMaxDiskPath];
    utf8_to_wide(path_u8, path_w, kMaxDiskPath);
    HANDLE h = CreateFileW(path_w, kGenericRead, kFileShareRead, nullptr, kOpenExisting, kFileAttrNormal, nullptr);
    if (!h || h == invalid_handle())
        return nullptr;
    int64_t fsz = 0;
    if (!GetFileSizeEx(h, &fsz) || fsz < 0 || static_cast<uint64_t>(fsz) > max_bytes) {
        CloseHandle(h);
        return nullptr;
    }
    const size_t total = static_cast<size_t>(fsz);
    auto* buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, total ? total : 1u, kMemCommit | kMemReserve, kPageReadWrite));
    if (!buf) {
        CloseHandle(h);
        return nullptr;
    }
    size_t done = 0;
    while (done < total) {
        DWORD got = 0;
        const size_t rem = total - done;
        const DWORD chunk = rem > (1u << 24) ? (1u << 24) : static_cast<DWORD>(rem);
        if (!ReadFile(h, buf + done, chunk, &got, nullptr) || got == 0) {
            CloseHandle(h);
            VirtualFree(buf, 0, kMemRelease);
            return nullptr;
        }
        done += got;
    }
    CloseHandle(h);
    out_size = total;
    return buf;
}

__attribute__((noinline))
bool dir_exists_u8(const char* path_u8) {
    char16_t path_w[kMaxDiskPath];
    utf8_to_wide(path_u8, path_w, kMaxDiskPath);
    const DWORD attrs = GetFileAttributesW(path_w);
    return attrs != kInvalidFileAttr && (attrs & kFileAttrDir) != 0;
}

__attribute__((noinline))
bool file_exists_u8(const char* path_u8) {
    char16_t path_w[kMaxDiskPath];
    utf8_to_wide(path_u8, path_w, kMaxDiskPath);
    const DWORD attrs = GetFileAttributesW(path_w);
    return attrs != kInvalidFileAttr && (attrs & kFileAttrDir) == 0;
}

/* Iterative directory walker (bounded depth <= 8, static queue in .bss to stay <3.5 KiB stack). */
struct WalkItem {
    char disk_dir[kMaxDiskPath];
    char pack_prefix[kMaxPackPath];
    uint8_t depth;
};

__attribute__((noinline))
void scan_disk_root_locked(const char* root_disk_u8, int32_t priority, bool merge_toml) {
    if (!dir_exists_u8(root_disk_u8))
        return;

    static WalkItem queue[kWalkQueueCap];
    static Win32FindDataW fd{};
    static char pat_u8[kMaxDiskPath];
    static char16_t pat_w[kMaxDiskPath];
    static char child_disk[kMaxDiskPath];
    static char child_pack[kMaxPackPath];
    static char target_toml[kMaxPackPath];
    static char entry_name[260];

    size_t q_head = 0;
    size_t q_tail = 0;
    str_copy(queue[0].disk_dir, sizeof(queue[0].disk_dir), root_disk_u8);
    queue[0].pack_prefix[0] = '\0';
    queue[0].depth = 0;
    q_tail = 1;

    while (q_head < q_tail) {
        const WalkItem& cur_ref = queue[q_head++];
        static char cur_disk[kMaxDiskPath];
        static char cur_prefix[kMaxPackPath];
        const uint8_t cur_depth = cur_ref.depth;
        str_copy(cur_disk, sizeof(cur_disk), cur_ref.disk_dir);
        str_copy(cur_prefix, sizeof(cur_prefix), cur_ref.pack_prefix);

        str_copy(pat_u8, sizeof(pat_u8), cur_disk);
        append_str(pat_u8, sizeof(pat_u8), "\\*");
        utf8_to_wide(pat_u8, pat_w, kMaxDiskPath);

        HANDLE h = FindFirstFileExW(pat_w, 1u, &fd, 0u, nullptr, 0u);
        if (!h || h == invalid_handle())
            continue;
        do {
            wide_to_utf8(fd.file_name, entry_name, sizeof(entry_name));
            if (str_eq(entry_name, ".") || str_eq(entry_name, ".."))
                continue;

            str_copy(child_disk, sizeof(child_disk), cur_disk);
            append_str(child_disk, sizeof(child_disk), "\\");
            append_str(child_disk, sizeof(child_disk), entry_name);

            if (cur_prefix[0]) {
                str_copy(child_pack, sizeof(child_pack), cur_prefix);
                append_str(child_pack, sizeof(child_pack), "/");
                append_str(child_pack, sizeof(child_pack), entry_name);
            } else {
                str_copy(child_pack, sizeof(child_pack), entry_name);
            }

            if ((fd.attributes & kFileAttrDir) != 0) {
                if (cur_depth < 8 && q_tail < kWalkQueueCap) {
                    str_copy(queue[q_tail].disk_dir, sizeof(queue[q_tail].disk_dir), child_disk);
                    str_copy(queue[q_tail].pack_prefix, sizeof(queue[q_tail].pack_prefix), child_pack);
                    queue[q_tail].depth = static_cast<uint8_t>(cur_depth + 1);
                    ++q_tail;
                }
            } else {
                const size_t plen = str_len(child_pack);
                if (str_ends_with_ci(child_pack, plen, ".toml.patch") && plen > 11u) {
                    // Strip trailing ".patch" so "shop.toml.patch" patches "shop.toml".
                    str_copy_n(target_toml, sizeof(target_toml), child_pack, plen - 6u);
                    g_index.register_disk_toml_patch(target_toml, child_disk, priority, false);
                } else if (merge_toml && str_ends_with_ci(child_pack, plen, ".toml") && plen > 5u) {
                    // Key-level TOML merge on top of stock data.pack; also serves as virtual base
                    // if stock data.pack does not contain this path.
                    g_index.register_disk_toml_patch(child_pack, child_disk, priority, true);
                } else {
                    g_index.register_disk_file(child_pack, child_disk, priority);
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    ++g_index.disk_root_count;
}

__attribute__((noinline))
void load_ordered_roots_locked() {
    static char order_path[kMaxDiskPath];
    static char root_dir[kMaxDiskPath];
    static OverlayRootSpec roots[kMaxOverlayRoots];

    str_copy(order_path, sizeof(order_path), g_api->game_dir);
    append_str(order_path, sizeof(order_path), "\\dt_overlays\\order.toml");
    size_t fsz = 0;
    uint8_t* raw = read_disk_file_alloc(order_path, kMaxTomlMergeBytes, fsz);
    if (!raw)
        return;

    const size_t n = parse_order_toml(reinterpret_cast<const char*>(raw), fsz, roots, kMaxOverlayRoots);
    VirtualFree(raw, 0, kMemRelease);

    for (size_t i = 0; i < n; ++i) {
        str_copy(root_dir, sizeof(root_dir), g_api->game_dir);
        append_rel_win_path(root_dir, sizeof(root_dir), roots[i].rel_path);
        if (dir_exists_u8(root_dir))
            scan_disk_root_locked(root_dir, roots[i].priority, roots[i].merge_toml);
    }
}

__attribute__((noinline))
void load_site_edits_locked() {
    static char edits_path[kMaxDiskPath];
    str_copy(edits_path, sizeof(edits_path), g_api->game_dir);
    append_str(edits_path, sizeof(edits_path), "\\dt_overlays\\site_edits.toml");
    size_t fsz = 0;
    uint8_t* raw = read_disk_file_alloc(edits_path, kMaxTomlMergeBytes, fsz);
    if (!raw)
        return;

    parse_site_edits_toml(reinterpret_cast<const char*>(raw), fsz, g_index);
    VirtualFree(raw, 0, kMemRelease);
}

__attribute__((noinline))
void scan_mod_subroot_overlays_locked(const char* subroot_name, bool skip_if_in_dt_mods) {
    static char pat_u8[kMaxDiskPath];
    static char16_t pat_w[kMaxDiskPath];
    static char mod_overlay_dir[kMaxDiskPath];
    static char dt_mods_check[kMaxDiskPath];
    static char entry_name[260];
    static Win32FindDataW fd{};

    str_copy(pat_u8, sizeof(pat_u8), g_api->game_dir);
    append_str(pat_u8, sizeof(pat_u8), "\\");
    append_str(pat_u8, sizeof(pat_u8), subroot_name);
    append_str(pat_u8, sizeof(pat_u8), "\\*");
    utf8_to_wide(pat_u8, pat_w, kMaxDiskPath);

    HANDLE h = FindFirstFileExW(pat_w, 1u, &fd, 0u, nullptr, 0u);
    if (!h || h == invalid_handle())
        return;
    do {
        if ((fd.attributes & kFileAttrDir) == 0)
            continue;
        wide_to_utf8(fd.file_name, entry_name, sizeof(entry_name));
        if (str_eq(entry_name, ".") || str_eq(entry_name, ".."))
            continue;

        if (skip_if_in_dt_mods) {
            str_copy(dt_mods_check, sizeof(dt_mods_check), g_api->game_dir);
            append_str(dt_mods_check, sizeof(dt_mods_check), "\\dt_mods\\");
            append_str(dt_mods_check, sizeof(dt_mods_check), entry_name);
            if (dir_exists_u8(dt_mods_check))
                continue;
        }

        str_copy(mod_overlay_dir, sizeof(mod_overlay_dir), g_api->game_dir);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\");
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), subroot_name);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\");
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), entry_name);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\overlay");
        if (dir_exists_u8(mod_overlay_dir))
            scan_disk_root_locked(mod_overlay_dir, 50, false);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

__attribute__((noinline))
void auto_discover_disk_overlays_locked() {
    if (!g_api || !g_api->game_dir)
        return;

    // 1. Ordered overlay roots from <game_dir>/dt_overlays/order.toml (with optional merge_toml=true).
    load_ordered_roots_locked();

    // 2. Discover <game_dir>/dt_mods/<id>/overlay/ folders (default priority 50).
    scan_mod_subroot_overlays_locked("dt_mods", false);

    // 3. Discover <game_dir>/mods/<id>/overlay/ folders (default priority 50), skipping any <id>
    //    that already exists under <game_dir>/dt_mods/<id>/.
    scan_mod_subroot_overlays_locked("mods", true);

    // 4. Discover user override folder <game_dir>/overlay/ (highest default priority 100).
    static char user_overlay_dir[kMaxDiskPath];
    str_copy(user_overlay_dir, sizeof(user_overlay_dir), g_api->game_dir);
    append_str(user_overlay_dir, sizeof(user_overlay_dir), "\\overlay");
    if (dir_exists_u8(user_overlay_dir))
        scan_disk_root_locked(user_overlay_dir, 100, false);

    // 5. Parse optional <game_dir>/dt_overlays/site_edits.toml in-memory text edits.
    load_site_edits_locked();
}

// ============================================================================
// Hooked Pack::readEntry / findEntry / isDir / listDir Call Sites (Known Builds)
// ============================================================================

struct ReadScratch {
    FileOverrideEntry file_copy;
    TomlPatchEntry patch_copies[kMaxPatchesPerFile];
    TomlMergeScratch merge_scratch;
};

uint8_t hook_pack_read_entry(void* pack, const GccString* norm_key, GccString* out) {
    if (!norm_key || !norm_key->ptr || !out)
        return g_orig_read_entry(pack, norm_key, out);

    EnterCriticalSection(&g_lock);
    const HashSlot* slot = g_index.find_path_slot(norm_key->ptr, norm_key->size);
    if (!slot) {
        ++g_index.read_misses;
        LeaveCriticalSection(&g_lock);
        return g_orig_read_entry(pack, norm_key, out);
    }

    auto* scratch = static_cast<ReadScratch*>(
        VirtualAlloc(nullptr, sizeof(ReadScratch), kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!scratch) {
        LeaveCriticalSection(&g_lock);
        return g_orig_read_entry(pack, norm_key, out);
    }

    const bool has_file = (slot->file_index != kEmptySlot);
    const bool has_patches = (slot->patch_count > 0);
    const bool has_site_edits = (slot->site_edit_count > 0);
    if (has_file)
        scratch->file_copy = g_index.files[slot->file_index];

    uint32_t patch_indices[kMaxPatchesPerFile]{};
    size_t p_count = 0;
    if (has_patches)
        p_count = g_index.collect_patches_ordered(norm_key->ptr, norm_key->size, patch_indices, kMaxPatchesPerFile);
    for (size_t i = 0; i < p_count; ++i)
        scratch->patch_copies[i] = g_index.patches[patch_indices[i]];

    SiteEditEntry* se_copies = nullptr;
    size_t se_count = 0;
    if (has_site_edits) {
        uint32_t se_indices[kMaxSiteEditsPerFile]{};
        se_count = g_index.collect_site_edits_ordered(norm_key->ptr, norm_key->size, se_indices, kMaxSiteEditsPerFile);
        if (se_count > 0) {
            se_copies = static_cast<SiteEditEntry*>(
                VirtualAlloc(nullptr, se_count * sizeof(SiteEditEntry), kMemCommit | kMemReserve, kPageReadWrite)
            );
            if (se_copies) {
                for (size_t i = 0; i < se_count; ++i)
                    se_copies[i] = g_index.site_edits[se_indices[i]];
            } else {
                se_count = 0;
            }
        }
    }

    ++g_index.read_hits;
    LeaveCriticalSection(&g_lock);

    // Step A: Populate base bytes from direct file override, stock data.pack, or (if absent
    // from stock data.pack) the lowest-priority merge_toml=true fallback .toml file.
    uint8_t ok = 0;
    size_t consumed_base_patch = kPatternNotFound;
    if (has_file) {
        if (scratch->file_copy.kind == SourceKind::MemoryBuffer) {
            ok = gcc_string_assign(out, scratch->file_copy.mem_data, scratch->file_copy.mem_size, g_game_new, g_game_delete) ? 1u : 0u;
        } else if (scratch->file_copy.kind == SourceKind::DiskFile) {
            size_t fsz = 0;
            uint8_t* bytes = read_disk_file_alloc(scratch->file_copy.disk_path, kMaxAssetFileBytes, fsz);
            if (bytes) {
                ok = gcc_string_assign(out, bytes, fsz, g_game_new, g_game_delete) ? 1u : 0u;
                VirtualFree(bytes, 0, kMemRelease);
            }
        }
        if (!ok)
            ok = g_orig_read_entry(pack, norm_key, out);
    } else {
        ok = g_orig_read_entry(pack, norm_key, out);
        if (!ok && p_count > 0) {
            for (size_t i = 0; i < p_count; ++i) {
                const auto& pe = scratch->patch_copies[i];
                if (!pe.allow_as_base)
                    continue;
                if (pe.kind == SourceKind::MemoryBuffer) {
                    if (gcc_string_assign(out, pe.mem_data, pe.mem_size, g_game_new, g_game_delete)) {
                        ok = 1u;
                        consumed_base_patch = i;
                        break;
                    }
                } else if (pe.kind == SourceKind::DiskFile) {
                    size_t fsz = 0;
                    uint8_t* bytes = read_disk_file_alloc(pe.disk_path, kMaxTomlMergeBytes, fsz);
                    if (bytes) {
                        if (gcc_string_assign(out, bytes, fsz, g_game_new, g_game_delete)) {
                            ok = 1u;
                            consumed_base_patch = i;
                        }
                        VirtualFree(bytes, 0, kMemRelease);
                        if (ok)
                            break;
                    }
                }
            }
        }
    }

    if (!ok) {
        if (se_copies)
            VirtualFree(se_copies, 0, kMemRelease);
        VirtualFree(scratch, 0, kMemRelease);
        return 0u;
    }

    // Step B: Apply composable key-level TOML patches in ascending (priority, sequence) order.
    for (size_t i = 0; i < p_count; ++i) {
        if (consumed_base_patch != kPatternNotFound && i <= consumed_base_patch)
            continue;
        const auto& pe = scratch->patch_copies[i];
        const char* patch_text = nullptr;
        size_t patch_len = 0;
        uint8_t* disk_patch_buf = nullptr;

        if (pe.kind == SourceKind::MemoryBuffer) {
            patch_text = pe.mem_data;
            patch_len = pe.mem_size;
        } else if (pe.kind == SourceKind::DiskFile) {
            disk_patch_buf = read_disk_file_alloc(pe.disk_path, kMaxTomlMergeBytes, patch_len);
            patch_text = reinterpret_cast<const char*>(disk_patch_buf);
        }
        if (!patch_text || patch_len == 0) {
            if (disk_patch_buf)
                VirtualFree(disk_patch_buf, 0, kMemRelease);
            continue;
        }

        const size_t merged_cap = out->size + patch_len + 4096u;
        if (merged_cap <= kMaxTomlMergeBytes) {
            auto* merged = static_cast<char*>(VirtualAlloc(nullptr, merged_cap, kMemCommit | kMemReserve, kPageReadWrite));
            if (merged) {
                size_t merged_len = 0;
                if (merge_toml_text(out->ptr, out->size, patch_text, patch_len,
                                    merged, merged_cap, merged_len, &scratch->merge_scratch)) {
                    gcc_string_assign(out, merged, merged_len, g_game_new, g_game_delete);
                    EnterCriticalSection(&g_lock);
                    ++g_index.toml_merges;
                    LeaveCriticalSection(&g_lock);
                }
                VirtualFree(merged, 0, kMemRelease);
            }
        }
        if (disk_patch_buf)
            VirtualFree(disk_patch_buf, 0, kMemRelease);
    }

    // Step C: Apply matching in-memory [[site_edit]] records in declared order.
    for (size_t i = 0; i < se_count; ++i) {
        const auto& edit = se_copies[i];
        const size_t edit_cap = out->size + edit.replace_len + edit.append_len + 64u;
        if (edit_cap <= kMaxTomlMergeBytes) {
            auto* edited = static_cast<char*>(VirtualAlloc(nullptr, edit_cap, kMemCommit | kMemReserve, kPageReadWrite));
            if (edited) {
                size_t edited_len = 0;
                if (apply_site_edit(out->ptr, out->size, edit, edited, edit_cap, edited_len)) {
                    gcc_string_assign(out, edited, edited_len, g_game_new, g_game_delete);
                    EnterCriticalSection(&g_lock);
                    ++g_index.site_edits_applied;
                    LeaveCriticalSection(&g_lock);
                }
                VirtualFree(edited, 0, kMemRelease);
            }
        }
    }

    if (se_copies)
        VirtualFree(se_copies, 0, kMemRelease);
    VirtualFree(scratch, 0, kMemRelease);
    return 1u;
}

const void* hook_is_file_find(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr) {
        EnterCriticalSection(&g_lock);
        const HashSlot* slot = g_index.find_path_slot(norm_key->ptr, norm_key->size);
        const bool is_virtual = (slot != nullptr && (slot->file_index != kEmptySlot || slot->has_fallback_file != 0u));
        LeaveCriticalSection(&g_lock);
        if (is_virtual)
            return &g_virtual_entry_sentinel;
    }
    return g_orig_is_file_find(pack, norm_key);
}

const void* hook_exists_find(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr) {
        EnterCriticalSection(&g_lock);
        const HashSlot* slot = g_index.find_path_slot(norm_key->ptr, norm_key->size);
        const bool is_virtual = (slot != nullptr && (slot->file_index != kEmptySlot || slot->has_fallback_file != 0u));
        LeaveCriticalSection(&g_lock);
        if (is_virtual)
            return &g_virtual_entry_sentinel;
    }
    return g_orig_exists_find(pack, norm_key);
}

uint8_t hook_is_dir(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr) {
        EnterCriticalSection(&g_lock);
        const bool has_dir = (g_index.find_dir(norm_key->ptr, norm_key->size) != nullptr);
        LeaveCriticalSection(&g_lock);
        if (has_dir)
            return 1u;
    }
    return g_orig_is_dir(pack, norm_key);
}

uint8_t hook_exists_dir(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr) {
        EnterCriticalSection(&g_lock);
        const bool has_dir = (g_index.find_dir(norm_key->ptr, norm_key->size) != nullptr);
        LeaveCriticalSection(&g_lock);
        if (has_dir)
            return 1u;
    }
    return g_orig_exists_dir(pack, norm_key);
}

GccStringVec* hook_list_dir(GccStringVec* sret_out, void* pack, const GccString* norm_key) {
    GccStringVec* res = g_orig_list_dir(sret_out, pack, norm_key);
    if (!res || !norm_key || !norm_key->ptr)
        return res;

    char norm_dir[kMaxPackPath];
    size_t dlen = 0;
    if (!normalize_pack_dir(norm_key->ptr, norm_key->size, norm_dir, sizeof(norm_dir), &dlen))
        return res;

    EnterCriticalSection(&g_lock);
    const DirEntry* d = g_index.find_dir(norm_dir, dlen);
    if (d) {
        uint32_t cur = d->first_child;
        while (cur != kEmptySlot) {
            const auto& child = g_index.dir_children[cur];
            gcc_string_vec_append_unique(res, child.name, child.name_len, g_game_new, g_game_delete);
            cur = child.next;
        }
    }
    LeaveCriticalSection(&g_lock);
    return res;
}

// ============================================================================
// Unknown-Build AOB Survival Hook (ReadPackOrFile Loose-File Path Redirect)
// ============================================================================

uint64_t hook_aob_read_pack_or_file(
    const GccString* path,
    void* out,
    uint64_t arg3,
    uint64_t arg4
) {
    if (!path || !path->ptr || path->size == 0)
        return dt_overlay_read_pack_or_file_orig(path, out, arg3, arg4);

    char norm[kMaxPackPath];
    size_t nlen = 0;
    // Absolute paths (e.g. C:\...) contain ':' and are rejected cleanly, leaving profile/save reads untouched.
    if (!normalize_pack_path(path->ptr, path->size, norm, sizeof(norm), &nlen))
        return dt_overlay_read_pack_or_file_orig(path, out, arg3, arg4);

    char disk_override[kMaxDiskPath];
    bool use_override = false;
    EnterCriticalSection(&g_lock);
    const HashSlot* slot = g_index.find_path_slot(norm, nlen);
    if (slot && slot->file_index != kEmptySlot) {
        const auto& f = g_index.files[slot->file_index];
        if (f.kind == SourceKind::DiskFile && f.disk_path[0]) {
            str_copy(disk_override, sizeof(disk_override), f.disk_path);
            use_override = true;
            ++g_index.read_hits;
        }
    } else {
        ++g_index.read_misses;
    }
    LeaveCriticalSection(&g_lock);

    if (!use_override || !file_exists_u8(disk_override))
        return dt_overlay_read_pack_or_file_orig(path, out, arg3, arg4);

    // Construct a read-only local GccString view (const std::string& callee never frees it).
    GccString swapped{};
    const size_t dlen = str_len(disk_override);
    if (dlen <= 15u) {
        swapped.ptr = swapped.local_buf;
        for (size_t i = 0; i <= dlen; ++i)
            swapped.local_buf[i] = disk_override[i];
        swapped.size = dlen;
    } else {
        swapped.ptr = disk_override;
        swapped.size = dlen;
        swapped.capacity = dlen;
    }
    return dt_overlay_read_pack_or_file_orig(&swapped, out, arg3, arg4);
}

// Separate helper taking `host` so static offset verifiers auditing fixed known-build RVAs
// do not treat the runtime-scanned unknown-build RVA as a pinned build table entry.
uint32_t install_aob_read_hook(const DtHostApi* host, uint32_t fn_rva) {
    if (!host || !host->hook_jump)
        return DT_MOD_ERR_INVALID_ARG;
    return host->hook_jump(
        fn_rva,
        kReadPackOrFileSig,
        kReadPackOrFilePrologueLen,
        reinterpret_cast<void*>(&hook_aob_read_pack_or_file),
        &dt_overlay_aob_read_cont
    );
}

// ============================================================================
// Public "dt.asset_overlay" v1 Inter-Mod Service Implementation
// ============================================================================

uint8_t svc_register_file_override(const char* pack_path, const uint8_t* data, size_t size, int32_t priority) {
    if (!pack_path || (!data && size > 0) || size > kMaxAssetFileBytes)
        return 0u;
    uint8_t* copy = nullptr;
    if (size > 0) {
        copy = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, kMemCommit | kMemReserve, kPageReadWrite));
        if (!copy)
            return 0u;
        memcpy(copy, data, size);
    }
    EnterCriticalSection(&g_lock);
    const bool ok = g_index.register_memory_file(pack_path, copy, size, priority);
    LeaveCriticalSection(&g_lock);
    if (!ok && copy)
        VirtualFree(copy, 0, kMemRelease);
    return ok ? 1u : 0u;
}

uint8_t svc_register_toml_patch(const char* pack_path, const char* patch_toml, size_t length, int32_t priority) {
    if (!pack_path || !patch_toml || length == 0 || length > kMaxTomlMergeBytes)
        return 0u;
    auto* copy = static_cast<char*>(VirtualAlloc(nullptr, length, kMemCommit | kMemReserve, kPageReadWrite));
    if (!copy)
        return 0u;
    memcpy(copy, patch_toml, length);
    EnterCriticalSection(&g_lock);
    const bool ok = g_index.register_memory_toml_patch(pack_path, copy, length, priority, false);
    LeaveCriticalSection(&g_lock);
    if (!ok)
        VirtualFree(copy, 0, kMemRelease);
    return ok ? 1u : 0u;
}

uint8_t svc_register_disk_root_ex(const char* dir_utf8, int32_t priority, uint8_t merge_toml) {
    if (!dir_utf8 || !dir_utf8[0] || !dir_exists_u8(dir_utf8))
        return 0u;
    EnterCriticalSection(&g_lock);
    scan_disk_root_locked(dir_utf8, priority, merge_toml != 0u);
    LeaveCriticalSection(&g_lock);
    return 1u;
}

uint8_t svc_register_disk_root(const char* dir_utf8, int32_t priority) {
    return svc_register_disk_root_ex(dir_utf8, priority, 0u);
}

uint8_t svc_register_site_edit(
    const char* pack_path,
    const char* find_text,
    const char* replace_text,
    const char* append_text
) {
    if (!pack_path)
        return 0u;
    const size_t flen = find_text ? str_len(find_text) : 0u;
    const size_t rlen = replace_text ? str_len(replace_text) : 0u;
    const size_t alen = append_text ? str_len(append_text) : 0u;
    const bool has_replace = (replace_text != nullptr);
    EnterCriticalSection(&g_lock);
    const bool ok = g_index.register_site_edit(
        pack_path, find_text, flen, replace_text, rlen, has_replace, append_text, alen
    );
    LeaveCriticalSection(&g_lock);
    return ok ? 1u : 0u;
}

uint8_t svc_has_override(const char* pack_path) {
    if (!pack_path)
        return 0u;
    char norm[kMaxPackPath];
    size_t nlen = 0;
    if (!normalize_pack_path(pack_path, str_len(pack_path), norm, sizeof(norm), &nlen))
        return 0u;
    EnterCriticalSection(&g_lock);
    const bool found = (g_index.find_path_slot(norm, nlen) != nullptr);
    LeaveCriticalSection(&g_lock);
    return found ? 1u : 0u;
}

void svc_get_stats(DtAssetOverlayStats* out_stats) {
    if (!out_stats)
        return;
    EnterCriticalSection(&g_lock);
    out_stats->file_overrides = g_index.file_count;
    out_stats->toml_patches = g_index.patch_count;
    out_stats->virtual_dirs = g_index.dir_count;
    out_stats->disk_roots = g_index.disk_root_count;
    out_stats->read_hits = g_index.read_hits;
    out_stats->read_misses = g_index.read_misses;
    out_stats->toml_merges = g_index.toml_merges;
    LeaveCriticalSection(&g_lock);
}

const DtAssetOverlayApi g_overlay_service = {
    DT_ASSET_OVERLAY_API_VERSION,
    static_cast<uint32_t>(sizeof(DtAssetOverlayApi)),
    svc_register_file_override,
    svc_register_toml_patch,
    svc_register_disk_root,
    svc_has_override,
    svc_get_stats,
    svc_register_disk_root_ex,
    svc_register_site_edit,
};

} // namespace

extern "C" {

BOOL __stdcall DllMain(HMODULE self, DWORD reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(self);
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION)
        return DT_MOD_ERR_INVALID_ARG;
    g_api = api;

    if (str_eq(api->build_id, "27184849"))
        g_profile = &kOverlay27184849;
    else if (str_eq(api->build_id, "27140130"))
        g_profile = &kOverlay27140130;
    else
        g_profile = nullptr;

    InitializeCriticalSection(&g_lock);
    g_index.reset();
    g_aob_survival_mode = false;
    g_aob_read_rva = 0;

    if (g_profile != nullptr) {
        const auto& p = *g_profile;
        g_game_new = reinterpret_cast<GameOpNewFn>(api->resolve_rva(p.op_new));
        g_game_delete = reinterpret_cast<GameOpDeleteFn>(api->resolve_rva(p.op_delete));

        uint32_t rc = api->hook_call(
            p.read_entry_call, p.read_entry_target,
            reinterpret_cast<void*>(&hook_pack_read_entry),
            reinterpret_cast<void**>(&g_orig_read_entry)
        );
        if (rc != DT_MOD_OK) return rc;

        rc = api->hook_call(
            p.is_file_call, p.find_entry_target,
            reinterpret_cast<void*>(&hook_is_file_find),
            reinterpret_cast<void**>(&g_orig_is_file_find)
        );
        if (rc != DT_MOD_OK) return rc;

        rc = api->hook_call(
            p.exists_file_call, p.find_entry_target,
            reinterpret_cast<void*>(&hook_exists_find),
            reinterpret_cast<void**>(&g_orig_exists_find)
        );
        if (rc != DT_MOD_OK) return rc;

        rc = api->hook_call(
            p.is_dir_call, p.is_dir_target,
            reinterpret_cast<void*>(&hook_is_dir),
            reinterpret_cast<void**>(&g_orig_is_dir)
        );
        if (rc != DT_MOD_OK) return rc;

        rc = api->hook_call(
            p.exists_dir_call, p.is_dir_target,
            reinterpret_cast<void*>(&hook_exists_dir),
            reinterpret_cast<void**>(&g_orig_exists_dir)
        );
        if (rc != DT_MOD_OK) return rc;

        rc = api->hook_call(
            p.list_dir_call, p.list_dir_target,
            reinterpret_cast<void*>(&hook_list_dir),
            reinterpret_cast<void**>(&g_orig_list_dir)
        );
        if (rc != DT_MOD_OK) return rc;
    } else {
        // Unknown build: fail-closed AOB scan for the unique ReadPackOrFile prologue in .text.
        uint32_t text_va = 0;
        uint32_t text_sz = 0;
        const auto* exe_bytes = reinterpret_cast<const uint8_t*>(api->exe_base);
        if (!find_pe_section(exe_bytes, api->exe_image_size, ".text", text_va, text_sz)) {
            api->log(DT_LOG_WARN, "asset-overlay",
                     "Unknown build: failed to locate PE .text section; skipping overlay safely.");
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
        }
        const size_t match_off = find_unique_pattern(
            exe_bytes + text_va,
            text_sz,
            kReadPackOrFileSig,
            sizeof(kReadPackOrFileSig)
        );
        if (match_off == kPatternNotFound) {
            api->log(DT_LOG_WARN, "asset-overlay",
                     "Unknown build: ReadPackOrFile AOB signature had 0 or >1 matches in .text; failing closed.");
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
        }
        const uint32_t fn_rva = text_va + static_cast<uint32_t>(match_off);
        const uint32_t rc = install_aob_read_hook(api, fn_rva);
        if (rc != DT_MOD_OK) {
            api->log(DT_LOG_WARN, "asset-overlay",
                     "Unknown build: failed to install ReadPackOrFile stolen-prologue trampoline; failing closed.");
            return rc;
        }
        g_aob_survival_mode = true;
        g_aob_read_rva = fn_rva;
    }

    EnterCriticalSection(&g_lock);
    auto_discover_disk_overlays_locked();
    LeaveCriticalSection(&g_lock);

    if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
        const uint32_t rc = api->register_service(
            DT_ASSET_OVERLAY_SERVICE_NAME,
            DT_ASSET_OVERLAY_API_VERSION,
            &g_overlay_service
        );
        if (rc != DT_MOD_OK)
            return rc;
    }

    char msg[256];
    if (g_aob_survival_mode) {
        str_copy(msg, sizeof(msg), "Asset Overlay active via AOB survival mode (ReadPackOrFile=");
        append_hex32(msg, sizeof(msg), g_aob_read_rva);
        append_str(msg, sizeof(msg), ", loose_files=");
        append_u32(msg, sizeof(msg), g_index.file_count);
        append_str(msg, sizeof(msg), " roots=");
        append_u32(msg, sizeof(msg), g_index.disk_root_count);
        append_str(msg, sizeof(msg), "; loose disk overrides active, TOML merges/site_edits require known build)");
    } else {
        str_copy(msg, sizeof(msg), "Asset & TOML Overlay active (files=");
        append_u32(msg, sizeof(msg), g_index.file_count);
        append_str(msg, sizeof(msg), " patches=");
        append_u32(msg, sizeof(msg), g_index.patch_count);
        append_str(msg, sizeof(msg), " site_edits=");
        append_u32(msg, sizeof(msg), g_index.site_edit_count);
        append_str(msg, sizeof(msg), " dirs=");
        append_u32(msg, sizeof(msg), g_index.dir_count);
        append_str(msg, sizeof(msg), " roots=");
        append_u32(msg, sizeof(msg), g_index.disk_root_count);
        append_str(msg, sizeof(msg), ", service=dt.asset_overlay v1)");
    }
    api->log(DT_LOG_INFO, "asset-overlay", msg);
    return DT_MOD_OK;
}

} // extern "C"
