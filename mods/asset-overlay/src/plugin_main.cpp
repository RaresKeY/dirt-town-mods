/* Dirt Town Asset & TOML Overlay Plugin (asset_overlay.dll)
 * Loaded by Dirt Town Native Mod Loader (version.dll) via DtHostApi v1.
 *
 * Clean-room freestanding Win64 C++20 DLL (kernel32.dll-only imports, dt_mod_init-only export):
 *   - Known builds (27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27397682, 27366926, 27314317, 27290801, 27267753, 27184849 & 27140130): hooks Dirt Town's 6 central data.pack reader/query
 *     call sites (readEntry, findEntry x2, isDir x2, listDir) with full in-memory loose-file
 *     overrides, ordered overlay roots (dt_overlays/order.toml), full-.toml key-level merging
 *     (including multiline arrays/strings, subtables, and explicit deletions), in-memory
 *     [[site_edit]] patching (dt_overlays/site_edits.toml), hot-rescan support, and a compact
 *     MOD SETTINGS -> ASSET OVERLAY telemetry + rescan section.
 *   - Unknown future builds (allow_unknown_build = true): fail-closed AOB scanner locates the
 *     unique ReadPackOrFile prologue in .text and installs a 19-byte stolen-prologue trampoline
 *     (or chains through a pre-chainloaded loader's FF 25 / E9 detour) supporting fast loose
 *     disk file redirects plus full key-level TOML merges (.toml.patch & merge_toml=true),
 *     [[site_edit]] patching, and MemoryBuffer service overrides materialized via per-process
 *     scratch files outside data/ with zero build-specific allocator RVAs.
 *   - Publishes the backwards-compatible "dt.asset_overlay" v1 C service API (with additive
 *     struct_size-gated tail including rescan_overlays).
 */

#include "dt_asset_overlay_api.h"
#include "dt_mod_api.h"
#include "dt_paper_button.h"
#include "overlay_core.h"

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

struct UiVec2 {
    float x;
    float y;
};

constexpr DWORD kGenericRead = 0x80000000u;
constexpr DWORD kGenericWrite = 0x40000000u;
constexpr DWORD kFileShareRead = 1u;
constexpr DWORD kCreateAlways = 2u;
constexpr DWORD kOpenExisting = 3u;
constexpr DWORD kFileAttrDir = 0x10u;
constexpr DWORD kFileAttrNormal = 0x80u;
constexpr DWORD kFileAttrTemporary = 0x100u;
constexpr DWORD kInvalidFileAttr = 0xFFFFFFFFu;
constexpr DWORD kMemCommit = 0x1000u;
constexpr DWORD kMemReserve = 0x2000u;
constexpr DWORD kMemRelease = 0x8000u;
constexpr DWORD kPageReadWrite = 0x04u;
constexpr size_t kMaxAssetFileBytes = 64u * 1024u * 1024u;
constexpr size_t kMaxTomlMergeBytes = 4u * 1024u * 1024u;
constexpr size_t kMaxPatchesPerFile = 64u;
constexpr size_t kMaxSiteEditsPerFile = 64u;
constexpr size_t kWalkQueueCap = 256u;
constexpr size_t kMaxModCandidates = 256u;
constexpr size_t kMaxServiceMemFiles = 256u;
constexpr size_t kMaxServiceMemPatches = 128u;
constexpr size_t kMaxServiceDiskRoots = 32u;
constexpr size_t kMaxServiceSiteEdits = 64u;
constexpr uint32_t kMaxConflictLogsPerScan = 64u;

inline HANDLE invalid_handle() {
    return reinterpret_cast<HANDLE>(~uintptr_t{0});
}

#define K32_IMPORT extern "C" __declspec(dllimport)
K32_IMPORT BOOL __stdcall DisableThreadLibraryCalls(HMODULE);
K32_IMPORT BOOL __stdcall CreateDirectoryW(const char16_t*, void*);
K32_IMPORT HANDLE __stdcall CreateFileW(const char16_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
K32_IMPORT BOOL __stdcall GetFileSizeEx(HANDLE, int64_t*);
K32_IMPORT BOOL __stdcall ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
K32_IMPORT BOOL __stdcall DeleteFileW(const char16_t*);
K32_IMPORT BOOL __stdcall CloseHandle(HANDLE);
K32_IMPORT DWORD __stdcall GetCurrentProcessId(void);
K32_IMPORT HANDLE __stdcall FindFirstFileExW(const char16_t*, DWORD, void*, DWORD, void*, DWORD);
K32_IMPORT BOOL __stdcall FindNextFileW(HANDLE, void*);
K32_IMPORT BOOL __stdcall FindClose(HANDLE);
K32_IMPORT DWORD __stdcall GetFileAttributesW(const char16_t*);
K32_IMPORT void* __stdcall VirtualAlloc(void*, size_t, DWORD, DWORD);
K32_IMPORT BOOL __stdcall VirtualFree(void*, size_t, DWORD);
K32_IMPORT void __stdcall InitializeCriticalSection(Win32CriticalSection*);
K32_IMPORT void __stdcall EnterCriticalSection(Win32CriticalSection*);
K32_IMPORT void __stdcall LeaveCriticalSection(Win32CriticalSection*);
K32_IMPORT void __stdcall DeleteCriticalSection(Win32CriticalSection*);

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
    uint32_t ui_draw_label;
    uint32_t ui_paper_button;
    uint32_t ui_same_line;
    uint32_t ui_cursor;
    uint32_t ui_set_cursor;
    uint32_t ui_font_size;
    bool vec_size_abi;
};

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

constexpr AssetOverlayProfile kOverlay27700264 = {
    0x1276947u, 0x1273DF0u,
    0x1276D44u, 0x1276FFAu, 0x1273BD0u,
    0x1276EC8u, 0x1277109u, 0x1270330u,
    0x12771BCu, 0x1274440u,
    0x1B24CE0u, 0x1B24C80u,
    0x120DEA0u, 0x1246060u, 0x171DFC0u,
    0x171E090u, 0x171E0B0u, 0x1718CB0u,
    true,
};
constexpr uint32_t kReadEntryCall27700264CloneRva = 0x1276B47u;

constexpr AssetOverlayProfile kOverlay27634278 = {
    0x1358DF9u, 0x1354770u,
    0x1355F56u, 0x135610Eu, 0x1354290u,
    0x1355DB6u, 0x135620Bu, 0x13543B0u,
    0x1357BBAu, 0x1356290u,
    0x1C974D0u, 0x1C97470u,
    0x12E5540u, 0x13202F0u, 0x17F8780u,
    0x17F8850u, 0x17F8870u, 0x17F3470u,
    true,
};

constexpr AssetOverlayProfile kOverlay27601761 = {
    0x1336DB9u, 0x1332730u,
    0x1333F16u, 0x13340CEu, 0x1332250u,
    0x1333D76u, 0x13341CBu, 0x1332370u,
    0x1335B7Au, 0x1334250u,
    0x1C73E10u, 0x1C73DB0u,
    0x12C3500u, 0x12FE2B0u, 0x17D6740u,
    0x17D6810u, 0x17D6830u, 0x17D1430u,
    true,
};

constexpr AssetOverlayProfile kOverlay27535554 = {
    0x13B2DD9u, 0x13AE570u,
    0x13AFED6u, 0x13B008Eu, 0x13AE090u,
    0x13AFD36u, 0x13B018Bu, 0x13AE1B0u,
    0x13B1B3Au, 0x13B0210u,
    0x1CFA9F0u, 0x1CFA990u,
    0x133C440u, 0x137AAF0u, 0x18493C0u,
    0x1849490u, 0x18494B0u, 0x18440B0u,
    false,
};

constexpr AssetOverlayProfile kOverlay27489676 = {
    0x140EC69u, 0x140A5B0u,
    0x140BF76u, 0x140C12Eu, 0x140A0D0u,
    0x140BDD6u, 0x140C22Bu, 0x140A1F0u,
    0x140DCE1u, 0x140C2B0u,
    0x1CFCE40u, 0x1CFCDE0u,
    0x139AE40u, 0x13DB330u, 0x18A9240u,
    0x18A9310u, 0x18A9330u, 0x18A3F30u,
    false,
};

constexpr AssetOverlayProfile kOverlay27427751 = {
    0x13F9029u, 0x13F4970u,
    0x13F6336u, 0x13F64EEu, 0x13F4490u,
    0x13F6196u, 0x13F65EBu, 0x13F45B0u,
    0x13F80A1u, 0x13F6670u,
    0x1CE5A00u, 0x1CE59A0u,
    0x1385200u, 0x13C56F0u, 0x1892E80u,
    0x1892F50u, 0x1892F70u, 0x188DB70u,
    false,
};

constexpr AssetOverlayProfile kOverlay27397682 = {
    0x13D7729u, 0x13D3070u,
    0x13D4A36u, 0x13D4BEEu, 0x13D2B90u,
    0x13D4896u, 0x13D4CEBu, 0x13D2CB0u,
    0x13D67A1u, 0x13D4D70u,
    0x1CC2B00u, 0x1CC2AA0u,
    0x136B780u, 0x13A40F0u, 0x1871580u,
    0x1871650u, 0x1871670u, 0x186C270u,
    false,
};

constexpr AssetOverlayProfile kOverlay27366926 = {
    0x1336DE9u, 0x1332730u,
    0x13340F6u, 0x13342AEu, 0x1332250u,
    0x1333F56u, 0x13343ABu, 0x1332370u,
    0x1335E61u, 0x1334430u,
    0x1C0E800u, 0x1C0E7A0u,
    0x12DE280u, 0x1303770u, 0x17D0140u,
    0x17D0210u, 0x17D0230u, 0x17CAE30u,
    false,
};

constexpr AssetOverlayProfile kOverlay27314317 = {
    0x12CF629u, 0x12CAF70u,
    0x12CC936u, 0x12CCAEEu, 0x12CAA90u,
    0x12CC796u, 0x12CCBEBu, 0x12CABB0u,
    0x12CE6A1u, 0x12CCC70u,
    0x1BA5B40u, 0x1BA5AE0u,
    0x1276800u, 0x129C030u, 0x1768F00u,
    0x1768FD0u, 0x1768FF0u, 0x1763BF0u,
    false,
};

constexpr AssetOverlayProfile kOverlay27290801 = {
    0x12C0D29u, 0x12BC670u,
    0x12BE036u, 0x12BE1EEu, 0x12BC190u,
    0x12BDE96u, 0x12BE2EBu, 0x12BC2B0u,
    0x12BFDA1u, 0x12BE370u,
    0x1B95D40u, 0x1B95CE0u,
    0x1267F00u, 0x128D730u, 0x175A600u,
    0x175A6D0u, 0x175A6F0u, 0x17552F0u,
    false,
};

constexpr char kBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";

constexpr AssetOverlayProfile kOverlay27267753 = {
    0x1281869u, 0x127D1B0u,
    0x127EB76u, 0x127ED2Eu, 0x127CCD0u,
    0x127E9D6u, 0x127EE2Bu, 0x127CDF0u,
    0x12808E1u, 0x127EEB0u,
    0x1B55180u, 0x1B55120u,
    0x1225B40u, 0x124CF30u, 0x171B080u,
    0x171B150u, 0x171B170u, 0x1715D70u,
    false,
};

constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";

constexpr AssetOverlayProfile kOverlay27184849 = {
    0x1343229u, 0x133EB70u,
    0x1340536u, 0x13406EEu, 0x133E690u,
    0x1340396u, 0x13407EBu, 0x133E7B0u,
    0x13422A1u, 0x1340870u,
    0x1B43C40u, 0x1B43BE0u,
    0x12DDBA0u, 0x1308B90u, 0x17E1D00u,
    0x17E1DD0u, 0x17E1DF0u, 0x17DC9F0u,
    false,
};

constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

constexpr AssetOverlayProfile kOverlay27140130 = {
    0x12D04E9u, 0x12CBE70u,
    0x12CD816u, 0x12CD9CEu, 0x12CB990u,
    0x12CD676u, 0x12CDACBu, 0x12CBAB0u,
    0x12CF561u, 0x12CDB50u,
    0x1ACC5C0u, 0x1ACC540u,
    0x126B6E0u, 0x1296150u, 0x176E9C0u,
    0x176EA90u, 0x176EAB0u, 0x17696B0u,
    false,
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
// Untouched post-prologue tail [19..48) used when a pre-chainloaded loader already hooked [0..19).
constexpr uint8_t kReadPackOrFileTailSig[29] = {
    0x48u, 0x8Du, 0xBCu, 0x24u, 0x80u, 0x00u, 0x00u, 0x00u,
    0x49u, 0x89u, 0xCCu,
    0x48u, 0x8Du, 0x74u, 0x24u, 0x70u,
    0x48u, 0x89u, 0xD3u,
    0x48u, 0x89u, 0x7Cu, 0x24u, 0x70u,
    0xC6u, 0x84u, 0x24u, 0x80u, 0x00u,
};
constexpr size_t kReadPackOrFilePrologueLen = 19u;
using ReadPackOrFileFn = uint64_t (*)(const GccString*, void*, uint64_t, uint64_t);

using PackReadEntryFn = uint8_t (*)(void* pack, const GccString* norm_key, GccString* out);
using PackFindEntryFn = const void* (*)(void* pack, const GccString* norm_key);
using PackIsDirFn = uint8_t (*)(void* pack, const GccString* norm_key);
using PackListDirFn = GccStringVec* (*)(GccStringVec* sret_out, void* pack, const GccString* norm_key);

using UiDrawLabelFn = void (*)(int, UiVec2, const char*, float, int);
using UiSameLineFn = void (*)(float, float);
using UiCursorFn = UiVec2 (*)();
using UiSetCursorFn = void (*)(const UiVec2&);
using UiFontSizeFn = float (*)();

struct ServiceMemFile {
    char pack_path[kMaxPackPath];
    uint8_t* data;
    size_t size;
    int32_t priority;
};

struct ServiceMemPatch {
    char pack_path[kMaxPackPath];
    char* data;
    size_t size;
    int32_t priority;
};

struct ServiceDiskRoot {
    char dir_utf8[kMaxDiskPath];
    int32_t priority;
    uint8_t merge_toml;
};

struct ModOverlayCandidate {
    char id[kMaxOverlayId];
    char overlay_dir[kMaxDiskPath];
    uint32_t host_rank;
    bool has_host_rank;
};

const DtHostApi* g_api = nullptr;
const AssetOverlayProfile* g_profile = nullptr;
GameOpNewFn g_game_new = nullptr;
GameOpDeleteFn g_game_delete = nullptr;

UiDrawLabelFn g_ui_draw_label = nullptr;
DtPaperButton g_ui_paper_button;
UiSameLineFn g_ui_same_line = nullptr;
UiCursorFn g_ui_cursor = nullptr;
UiSetCursorFn g_ui_set_cursor = nullptr;
UiFontSizeFn g_ui_font_size = nullptr;

PackReadEntryFn g_orig_read_entry = nullptr;
PackFindEntryFn g_orig_is_file_find = nullptr;
PackFindEntryFn g_orig_exists_find = nullptr;
PackIsDirFn g_orig_is_dir = nullptr;
PackIsDirFn g_orig_exists_dir = nullptr;
PackListDirFn g_orig_list_dir = nullptr;

bool g_aob_survival_mode = false;
uint32_t g_aob_read_rva = 0;
AobReadSiteKind g_aob_site_kind = AobReadSiteKind::None;
ReadPackOrFileFn g_aob_chain_next = nullptr;
volatile uint32_t g_survival_scratch_seq = 0u;
volatile uint32_t g_survival_cache_used = 0u;
char g_survival_cache_dir[kMaxDiskPath]{};

Win32CriticalSection g_lock{};
bool g_lock_initialized = false;

// Heap-allocated persistent overlay tables (allocated once via VirtualAlloc in dt_mod_init)
// to avoid multi-MiB unbacked .bss in PE section headers.
struct OverlayHeapState {
    OverlayIndex index;
    ServiceMemFile svc_mem_files[kMaxServiceMemFiles];
    ServiceMemPatch svc_mem_patches[kMaxServiceMemPatches];
    ServiceDiskRoot svc_disk_roots[kMaxServiceDiskRoots];
    SiteEditEntry svc_site_edits[kMaxServiceSiteEdits];
};
OverlayHeapState* g_overlay_heap = nullptr;
#define g_index (g_overlay_heap->index)
#define g_svc_mem_files (g_overlay_heap->svc_mem_files)
#define g_svc_mem_patches (g_overlay_heap->svc_mem_patches)
#define g_svc_disk_roots (g_overlay_heap->svc_disk_roots)
#define g_svc_site_edits (g_overlay_heap->svc_site_edits)

// Lock-free atomic rule/dir counters enabling zero-lock early-out on hot Pack hooks
// whenever no active overrides/patches/site_edits are mounted.
volatile uint32_t g_active_rule_count = 0u;
volatile uint32_t g_active_dir_count = 0u;
volatile uint64_t g_fast_read_misses = 0ull;

inline void refresh_active_counts_locked() {
    const uint32_t rules = g_index.file_count + g_index.patch_count + g_index.site_edit_count;
    __atomic_store_n(&g_active_rule_count, rules, __ATOMIC_RELEASE);
    __atomic_store_n(&g_active_dir_count, g_index.dir_count, __ATOMIC_RELEASE);
}

// Single-owner service registration counts preserved across rescan_overlays() and freed on detach.
size_t g_svc_mem_file_count = 0;
size_t g_svc_mem_patch_count = 0;
size_t g_svc_disk_root_count = 0;
size_t g_svc_site_edit_count = 0;

// Mounted mod-subroot IDs tracked so post-init can unmount any mod whose dt_mod_init() failed.
char g_mounted_mod_ids[kMaxModCandidates][kMaxOverlayId]{};
size_t g_mounted_mod_count = 0;

uint32_t g_scan_conflict_logs = 0;
uint32_t g_scan_conflict_suppressed = 0;
uint32_t g_rescan_count = 0;

// Non-null sentinel returned from hooked Pack::findEntry for virtual overlay files.
uint64_t g_virtual_entry_sentinel = 0x44544F564C415931ull;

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

__attribute__((noinline))
void append_u64(char* dst, size_t cap, uint64_t v) {
    char tmp[24];
    size_t n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (v % 10ull));
            v /= 10ull;
        }
    }
    char rev[24];
    for (size_t i = 0; i < n; ++i)
        rev[i] = tmp[n - 1 - i];
    rev[n] = '\0';
    append_str(dst, cap, rev);
}

void append_u32(char* dst, size_t cap, uint32_t v) {
    append_u64(dst, cap, v);
}

__attribute__((noinline))
void append_i32(char* dst, size_t cap, int32_t v) {
    if (v < 0) {
        append_str(dst, cap, "-");
        const uint64_t mag = static_cast<uint64_t>(-(static_cast<int64_t>(v)));
        append_u64(dst, cap, mag);
    } else {
        append_u64(dst, cap, static_cast<uint64_t>(v));
    }
}

__attribute__((noinline))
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

void log_msg(uint32_t level, const char* msg) {
    if (g_api && g_api->log && msg)
        g_api->log(level, "asset-overlay", msg);
}

__attribute__((noinline))
void log_file_override_conflict(
    const char* pack_path,
    const char* new_source,
    int32_t new_prio,
    const char* prev_source,
    int32_t prev_prio,
    bool replaced
) {
    if (!g_api || !g_api->log)
        return;
    if (g_scan_conflict_logs >= kMaxConflictLogsPerScan) {
        ++g_scan_conflict_suppressed;
        return;
    }
    ++g_scan_conflict_logs;
    static char msg[512];
    if (replaced) {
        str_copy(msg, sizeof(msg), "Overlay override: '");
        append_str(msg, sizeof(msg), pack_path);
        append_str(msg, sizeof(msg), "' -> ");
        append_str(msg, sizeof(msg), new_source);
        append_str(msg, sizeof(msg), " (prio ");
        append_i32(msg, sizeof(msg), new_prio);
        append_str(msg, sizeof(msg), ") replaces ");
        append_str(msg, sizeof(msg), prev_source);
        append_str(msg, sizeof(msg), " (prio ");
        append_i32(msg, sizeof(msg), prev_prio);
        append_str(msg, sizeof(msg), ")");
        log_msg(new_prio == prev_prio ? DT_LOG_WARN : DT_LOG_INFO, msg);
    } else {
        str_copy(msg, sizeof(msg), "Overlay override kept: '");
        append_str(msg, sizeof(msg), pack_path);
        append_str(msg, sizeof(msg), "' keeps ");
        append_str(msg, sizeof(msg), prev_source);
        append_str(msg, sizeof(msg), " (prio ");
        append_i32(msg, sizeof(msg), prev_prio);
        append_str(msg, sizeof(msg), ") over ");
        append_str(msg, sizeof(msg), new_source);
        append_str(msg, sizeof(msg), " (prio ");
        append_i32(msg, sizeof(msg), new_prio);
        append_str(msg, sizeof(msg), ")");
        log_msg(DT_LOG_INFO, msg);
    }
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

__attribute__((noinline))
bool write_disk_file_u8(const char* path_u8, const void* data, size_t size) {
    if (!path_u8 || !path_u8[0] || (!data && size > 0))
        return false;
    char16_t path_w[kMaxDiskPath];
    utf8_to_wide(path_u8, path_w, kMaxDiskPath);
    HANDLE h = CreateFileW(
        path_w,
        kGenericWrite,
        0u,
        nullptr,
        kCreateAlways,
        kFileAttrNormal | kFileAttrTemporary,
        nullptr
    );
    if (!h || h == invalid_handle())
        return false;
    const auto* bytes = static_cast<const uint8_t*>(data);
    size_t done = 0;
    while (done < size) {
        DWORD wrote = 0;
        const size_t rem = size - done;
        const DWORD chunk = rem > (1u << 24) ? (1u << 24) : static_cast<DWORD>(rem);
        if (!WriteFile(h, bytes + done, chunk, &wrote, nullptr) || wrote == 0) {
            CloseHandle(h);
            DeleteFileW(path_w);
            return false;
        }
        done += wrote;
    }
    CloseHandle(h);
    return true;
}

__attribute__((noinline))
void delete_disk_file_u8(const char* path_u8) {
    if (!path_u8 || !path_u8[0])
        return;
    char16_t path_w[kMaxDiskPath];
    utf8_to_wide(path_u8, path_w, kMaxDiskPath);
    DeleteFileW(path_w);
}

__attribute__((noinline))
bool ensure_survival_cache_dir(const char* game_dir, const char* cache_dir_u8) {
    if (!game_dir || !cache_dir_u8 || !cache_dir_u8[0])
        return false;
    if (dir_exists_u8(cache_dir_u8))
        return true;
    char parent_u8[kMaxDiskPath];
    if (!format_survival_overlay_dir(game_dir, parent_u8, sizeof(parent_u8)))
        return false;
    char16_t dir_w[kMaxDiskPath];
    utf8_to_wide(parent_u8, dir_w, kMaxDiskPath);
    CreateDirectoryW(dir_w, nullptr);
    utf8_to_wide(cache_dir_u8, dir_w, kMaxDiskPath);
    CreateDirectoryW(dir_w, nullptr);
    return dir_exists_u8(cache_dir_u8);
}

struct SweepCacheScratch {
    Win32FindDataW fd;
    char path_u8[kMaxDiskPath];
    char16_t path_w[kMaxDiskPath];
    char entry_name[260];
};

/* Sweep leftover `<16-hex>_<8-hex>_<8-hex>.tmp` scratch files in `<game_dir>\dt_overlays\.cache`.
 * When `pid_filter != 0`, deletes only files belonging to that PID (used on DLL_PROCESS_DETACH). */
__attribute__((noinline))
void sweep_survival_cache_dir(const char* cache_dir_u8, uint32_t pid_filter) {
    if (!cache_dir_u8 || !cache_dir_u8[0] || !dir_exists_u8(cache_dir_u8))
        return;
    auto* sc = static_cast<SweepCacheScratch*>(
        VirtualAlloc(nullptr, sizeof(SweepCacheScratch), kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!sc)
        return;

    str_copy(sc->path_u8, sizeof(sc->path_u8), cache_dir_u8);
    append_str(sc->path_u8, sizeof(sc->path_u8), "\\*.tmp");
    utf8_to_wide(sc->path_u8, sc->path_w, kMaxDiskPath);

    HANDLE h = FindFirstFileExW(sc->path_w, 1u, &sc->fd, 0u, nullptr, 0u);
    if (h && h != invalid_handle()) {
        do {
            if ((sc->fd.attributes & kFileAttrDir) != 0)
                continue;
            wide_to_utf8(sc->fd.file_name, sc->entry_name, sizeof(sc->entry_name));
            uint32_t file_pid = 0;
            if (!parse_survival_scratch_filename(sc->entry_name, &file_pid))
                continue;
            if (pid_filter != 0u && file_pid != pid_filter)
                continue;
            str_copy(sc->path_u8, sizeof(sc->path_u8), cache_dir_u8);
            append_str(sc->path_u8, sizeof(sc->path_u8), "\\");
            append_str(sc->path_u8, sizeof(sc->path_u8), sc->entry_name);
            utf8_to_wide(sc->path_u8, sc->path_w, kMaxDiskPath);
            DeleteFileW(sc->path_w);
        } while (FindNextFileW(h, &sc->fd));
        FindClose(h);
    }
    VirtualFree(sc, 0, kMemRelease);
}

inline void init_readonly_gcc_string(GccString& dst, char* buf, size_t len) {
    if (len <= 15u) {
        dst.ptr = dst.local_buf;
        for (size_t i = 0; i <= len; ++i)
            dst.local_buf[i] = buf[i];
        dst.size = len;
    } else {
        dst.ptr = buf;
        dst.size = len;
        dst.capacity = len;
    }
}

const char* skip_reason_label(uint8_t reason) {
    switch (reason) {
    case DT_MOD_SKIP_DISABLED: return "disabled";
    case DT_MOD_SKIP_UNSUPPORTED_BUILD: return "unsupported build";
    case DT_MOD_SKIP_CONFLICT: return "conflict";
    case DT_MOD_SKIP_MISSING_REQUIREMENT: return "missing requirement";
    case DT_MOD_SKIP_CYCLE: return "dependency cycle";
    case DT_MOD_SKIP_INIT_FAILED: return "init failed";
    case DT_MOD_SKIP_MISSING_PROVIDER: return "missing provider";
    default: return "skipped";
    }
}

/* Check host mod status / enabled choice for `<id>`.
 * Returns false if the mod is disabled, conflicted, unsupported, missing deps, or failed.
 * Outputs its canonical host index in `out_host_rank` (0 = highest host priority). */
bool check_mod_overlay_allowed(
    const char* mod_id,
    bool& out_has_rank,
    uint32_t& out_host_rank,
    const char*& out_skip_reason
) {
    out_has_rank = false;
    out_host_rank = 0;
    out_skip_reason = nullptr;
    if (!g_api || !mod_id || !mod_id[0])
        return true;

    if (DT_HOST_HAS_FIELD(g_api, read_mod_status) && g_api->read_mod_status) {
        DtModStatus st{};
        for (size_t i = 0; g_api->read_mod_status(i, &st); ++i) {
            if (st.id && str_eq_ci(st.id, mod_id)) {
                if (st.enabled == 0u) {
                    out_skip_reason = "disabled";
                    return false;
                }
                if (st.skip_reason != DT_MOD_SKIP_NONE) {
                    out_skip_reason = skip_reason_label(st.skip_reason);
                    return false;
                }
                out_has_rank = true;
                out_host_rank = static_cast<uint32_t>(i);
                return true;
            }
        }
        return true; // Pure overlay folder without a native plugin manifest.
    }

    if (DT_HOST_HAS_FIELD(g_api, read_mod_choice) && g_api->read_mod_choice) {
        DtModChoice ch{};
        for (size_t i = 0; g_api->read_mod_choice(i, &ch); ++i) {
            if (ch.id && str_eq_ci(ch.id, mod_id)) {
                if (ch.enabled == 0u) {
                    out_skip_reason = "disabled";
                    return false;
                }
                out_has_rank = true;
                out_host_rank = static_cast<uint32_t>(i);
                return true;
            }
        }
    }
    return true;
}

/* Iterative directory walker with true circular BFS queue (capacity 256 active subdirs,
 * max depth 8; static .bss buffers keep Win64 stack frames well below 3584 bytes). */
struct WalkItem {
    char disk_dir[kMaxDiskPath];
    char pack_prefix[kMaxPackPath];
    uint8_t depth;
};

__attribute__((noinline))
void scan_disk_root_locked(const char* root_disk_u8, int32_t priority, bool merge_toml) {
    if (!dir_exists_u8(root_disk_u8))
        return;

    auto* queue = static_cast<WalkItem*>(
        VirtualAlloc(nullptr, sizeof(WalkItem) * kWalkQueueCap, kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!queue)
        return;
    static Win32FindDataW fd{};
    static char cur_disk[kMaxDiskPath];
    static char cur_prefix[kMaxPackPath];
    static char pat_u8[kMaxDiskPath];
    static char16_t pat_w[kMaxDiskPath];
    static char child_disk[kMaxDiskPath];
    static char child_pack[kMaxPackPath];
    static char target_toml[kMaxPackPath];
    static char prev_disk[kMaxDiskPath];
    static char entry_name[260];

    size_t q_head = 0;
    size_t q_tail = 0;
    size_t q_count = 0;
    bool queue_warned = false;
    bool depth_warned = false;

    str_copy(queue[0].disk_dir, sizeof(queue[0].disk_dir), root_disk_u8);
    queue[0].pack_prefix[0] = '\0';
    queue[0].depth = 0;
    q_tail = 1;
    q_count = 1;

    while (q_count > 0) {
        const WalkItem& cur_ref = queue[q_head];
        const uint8_t cur_depth = cur_ref.depth;
        str_copy(cur_disk, sizeof(cur_disk), cur_ref.disk_dir);
        str_copy(cur_prefix, sizeof(cur_prefix), cur_ref.pack_prefix);
        q_head = (q_head + 1u) % kWalkQueueCap;
        --q_count;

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
                if (cur_depth >= 8u) {
                    if (!depth_warned) {
                        depth_warned = true;
                        ++g_index.cap_warnings;
                        log_msg(DT_LOG_WARN, "Overlay directory walk reached max depth (8); deeper subdirectories skipped");
                    }
                } else if (q_count >= kWalkQueueCap) {
                    if (!queue_warned) {
                        queue_warned = true;
                        ++g_index.cap_warnings;
                        log_msg(DT_LOG_WARN, "Overlay directory walk BFS queue full (256); some subdirectories skipped");
                    }
                } else {
                    str_copy(queue[q_tail].disk_dir, sizeof(queue[q_tail].disk_dir), child_disk);
                    str_copy(queue[q_tail].pack_prefix, sizeof(queue[q_tail].pack_prefix), child_pack);
                    queue[q_tail].depth = static_cast<uint8_t>(cur_depth + 1u);
                    q_tail = (q_tail + 1u) % kWalkQueueCap;
                    ++q_count;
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
                    const FileRegisterResult res = g_index.register_disk_file_ex(
                        child_pack, child_disk, priority, prev_disk, sizeof(prev_disk)
                    );
                    if (res.replaced_existing || res.kept_existing) {
                        log_file_override_conflict(
                            child_pack, child_disk, priority,
                            prev_disk, res.prev_priority, res.replaced_existing
                        );
                    }
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    VirtualFree(queue, 0, kMemRelease);
    ++g_index.disk_root_count;
}

__attribute__((noinline))
void load_ordered_roots_locked() {
    static char order_path[kMaxDiskPath];
    static char root_dir[kMaxDiskPath];

    str_copy(order_path, sizeof(order_path), g_api->game_dir);
    append_str(order_path, sizeof(order_path), "\\dt_overlays\\order.toml");
    size_t fsz = 0;
    uint8_t* raw = read_disk_file_alloc(order_path, kMaxTomlMergeBytes, fsz);
    if (!raw)
        return;

    auto* roots = static_cast<OverlayRootSpec*>(
        VirtualAlloc(nullptr, sizeof(OverlayRootSpec) * kMaxOverlayRoots, kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!roots) {
        VirtualFree(raw, 0, kMemRelease);
        return;
    }

    const size_t n = parse_order_toml(reinterpret_cast<const char*>(raw), fsz, roots, kMaxOverlayRoots);
    VirtualFree(raw, 0, kMemRelease);

    for (size_t i = 0; i < n; ++i) {
        str_copy(root_dir, sizeof(root_dir), g_api->game_dir);
        append_rel_win_path(root_dir, sizeof(root_dir), roots[i].rel_path);
        if (dir_exists_u8(root_dir))
            scan_disk_root_locked(root_dir, roots[i].priority, roots[i].merge_toml);
    }
    VirtualFree(roots, 0, kMemRelease);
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
void collect_mod_subroot_candidates_locked(
    const char* subroot_name,
    bool skip_if_duplicate,
    ModOverlayCandidate* out_list,
    size_t& io_count
) {
    static char pat_u8[kMaxDiskPath];
    static char16_t pat_w[kMaxDiskPath];
    static char mod_overlay_dir[kMaxDiskPath];
    static char dt_mods_check[kMaxDiskPath];
    static char entry_name[260];
    static char skip_msg[256];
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

        if (skip_if_duplicate) {
            // Skip any <id> already present under dt_mods/<id>/ (even if dt_mods/<id>/ has no overlay/).
            str_copy(dt_mods_check, sizeof(dt_mods_check), g_api->game_dir);
            append_str(dt_mods_check, sizeof(dt_mods_check), "\\dt_mods\\");
            append_str(dt_mods_check, sizeof(dt_mods_check), entry_name);
            if (dir_exists_u8(dt_mods_check))
                continue;
            bool dup = false;
            for (size_t k = 0; k < io_count; ++k) {
                if (str_eq_ci(out_list[k].id, entry_name)) {
                    dup = true;
                    break;
                }
            }
            if (dup)
                continue;
        }

        str_copy(mod_overlay_dir, sizeof(mod_overlay_dir), g_api->game_dir);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\");
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), subroot_name);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\");
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), entry_name);
        append_str(mod_overlay_dir, sizeof(mod_overlay_dir), "\\overlay");
        if (!dir_exists_u8(mod_overlay_dir))
            continue;

        bool has_rank = false;
        uint32_t host_rank = 0;
        const char* skip_reason = nullptr;
        if (!check_mod_overlay_allowed(entry_name, has_rank, host_rank, skip_reason)) {
            str_copy(skip_msg, sizeof(skip_msg), "Skipping mod overlay '");
            append_str(skip_msg, sizeof(skip_msg), entry_name);
            append_str(skip_msg, sizeof(skip_msg), "' (");
            append_str(skip_msg, sizeof(skip_msg), skip_reason ? skip_reason : "inactive");
            append_str(skip_msg, sizeof(skip_msg), ")");
            log_msg(DT_LOG_INFO, skip_msg);
            continue;
        }

        if (io_count >= kMaxModCandidates) {
            ++g_index.cap_warnings;
            log_msg(DT_LOG_WARN, "Mod overlay discovery reached candidate cap (64); skipping extra mod overlays");
            continue;
        }
        ModOverlayCandidate& cand = out_list[io_count++];
        str_copy(cand.id, sizeof(cand.id), entry_name);
        str_copy(cand.overlay_dir, sizeof(cand.overlay_dir), mod_overlay_dir);
        cand.host_rank = host_rank;
        cand.has_host_rank = has_rank;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

bool candidate_mounts_before(const ModOverlayCandidate& a, const ModOverlayCandidate& b) {
    // Mount lower-precedence overlays first so higher-precedence overlays mount later and win:
    //   1. Unranked pure-overlay folders first (sorted ascending by lowercase id)
    //   2. Ranked host mods next, sorted by DESCENDING host_rank (host index 0 is highest priority
    //      in host_core's (-priority, id) canonical list, so index 0 mounts LAST and wins!)
    if (a.has_host_rank != b.has_host_rank)
        return !a.has_host_rank;
    if (a.has_host_rank && a.host_rank != b.host_rank)
        return a.host_rank > b.host_rank;
    return str_cmp_ci(a.id, b.id) < 0;
}

__attribute__((noinline))
void scan_mod_subroot_overlays_locked() {
    auto* candidates = static_cast<ModOverlayCandidate*>(
        VirtualAlloc(nullptr, sizeof(ModOverlayCandidate) * kMaxModCandidates, kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!candidates)
        return;
    static ModOverlayCandidate tmp_cand;
    size_t count = 0;

    collect_mod_subroot_candidates_locked("dt_mods", false, candidates, count);
    collect_mod_subroot_candidates_locked("mods", true, candidates, count);

    // Deterministic insertion sort by ascending mount precedence (independent of FS order).
    for (size_t i = 1; i < count; ++i) {
        tmp_cand = candidates[i];
        size_t j = i;
        while (j > 0 && candidate_mounts_before(tmp_cand, candidates[j - 1])) {
            candidates[j] = candidates[j - 1];
            --j;
        }
        candidates[j] = tmp_cand;
    }

    g_mounted_mod_count = 0;
    for (size_t i = 0; i < count; ++i) {
        scan_disk_root_locked(candidates[i].overlay_dir, 50, false);
        if (g_mounted_mod_count < kMaxModCandidates)
            str_copy(g_mounted_mod_ids[g_mounted_mod_count++], kMaxOverlayId, candidates[i].id);
    }
    VirtualFree(candidates, 0, kMemRelease);
}

__attribute__((noinline))
void log_scan_cap_warnings_locked() {
    static char msg[256];
    if (g_scan_conflict_suppressed > 0) {
        str_copy(msg, sizeof(msg), "Suppressed ");
        append_u32(msg, sizeof(msg), g_scan_conflict_suppressed);
        append_str(msg, sizeof(msg), " additional overlay override conflict log lines");
        log_msg(DT_LOG_INFO, msg);
    }
    if (g_index.files_dropped > 0 || g_index.patches_dropped > 0
        || g_index.dirs_dropped > 0 || g_index.dir_children_dropped > 0
        || g_index.site_edits_dropped > 0) {
        str_copy(msg, sizeof(msg), "Overlay index capacity reached (dropped files=");
        append_u32(msg, sizeof(msg), g_index.files_dropped);
        append_str(msg, sizeof(msg), " patches=");
        append_u32(msg, sizeof(msg), g_index.patches_dropped);
        append_str(msg, sizeof(msg), " dirs=");
        append_u32(msg, sizeof(msg), g_index.dirs_dropped);
        append_str(msg, sizeof(msg), " dir_children=");
        append_u32(msg, sizeof(msg), g_index.dir_children_dropped);
        append_str(msg, sizeof(msg), " site_edits=");
        append_u32(msg, sizeof(msg), g_index.site_edits_dropped);
        append_str(msg, sizeof(msg), ")");
        log_msg(DT_LOG_WARN, msg);
    }
}

__attribute__((noinline))
void auto_discover_disk_overlays_locked() {
    if (!g_api || !g_api->game_dir)
        return;

    g_scan_conflict_logs = 0;
    g_scan_conflict_suppressed = 0;

    // 1. Ordered overlay roots from <game_dir>/dt_overlays/order.toml (with optional merge_toml=true).
    load_ordered_roots_locked();

    // 2. Discover enabled, active <game_dir>/{dt_mods,mods}/<id>/overlay/ folders in deterministic
    //    host-priority order (dt_mods/ wins on duplicate <id>, disabled/conflicted/skipped mods excluded).
    scan_mod_subroot_overlays_locked();

    // 3. Discover user override folder <game_dir>/overlay/ (highest default priority 100).
    static char user_overlay_dir[kMaxDiskPath];
    str_copy(user_overlay_dir, sizeof(user_overlay_dir), g_api->game_dir);
    append_str(user_overlay_dir, sizeof(user_overlay_dir), "\\overlay");
    if (dir_exists_u8(user_overlay_dir))
        scan_disk_root_locked(user_overlay_dir, 100, false);

    // 4. Parse optional <game_dir>/dt_overlays/site_edits.toml in-memory text edits.
    load_site_edits_locked();

    log_scan_cap_warnings_locked();
}

__attribute__((noinline))
void replay_service_registrations_locked() {
    static char prev_disk[kMaxDiskPath];
    for (size_t i = 0; i < g_svc_disk_root_count; ++i) {
        const auto& r = g_svc_disk_roots[i];
        if (dir_exists_u8(r.dir_utf8))
            scan_disk_root_locked(r.dir_utf8, r.priority, r.merge_toml != 0u);
    }
    for (size_t i = 0; i < g_svc_mem_file_count; ++i) {
        const auto& mf = g_svc_mem_files[i];
        const FileRegisterResult res = g_index.register_memory_file_ex(
            mf.pack_path, mf.data, mf.size, mf.priority, prev_disk, sizeof(prev_disk)
        );
        if (res.replaced_existing || res.kept_existing) {
            log_file_override_conflict(
                mf.pack_path, "[memory]", mf.priority,
                prev_disk, res.prev_priority, res.replaced_existing
            );
        }
    }
    for (size_t i = 0; i < g_svc_mem_patch_count; ++i) {
        const auto& mp = g_svc_mem_patches[i];
        g_index.register_memory_toml_patch(mp.pack_path, mp.data, mp.size, mp.priority, false);
    }
    for (size_t i = 0; i < g_svc_site_edit_count; ++i) {
        const auto& se = g_svc_site_edits[i];
        g_index.register_site_edit(
            se.pack_path,
            se.find, se.find_len,
            se.replace, se.replace_len, se.has_replace != 0u,
            se.append, se.append_len
        );
    }
}

__attribute__((noinline))
void rescan_overlays_locked() {
    g_index.reset_index_keep_telemetry();
    auto_discover_disk_overlays_locked();
    replay_service_registrations_locked();
    refresh_active_counts_locked();
    ++g_rescan_count;
}

void on_post_init(void*) {
    if (!g_api || !DT_HOST_HAS_FIELD(g_api, read_mod_status) || !g_api->read_mod_status)
        return;

    // If any mod whose overlay/ folder was mounted during dt_mod_init() later failed init
    // (e.g. DT_MOD_SKIP_INIT_FAILED or cascade-skipped), rescan cleanly to unmount it.
    bool need_rescan = false;
    EnterCriticalSection(&g_lock);
    for (size_t i = 0; i < g_mounted_mod_count; ++i) {
        bool has_rank = false;
        uint32_t rank = 0;
        const char* skip_reason = nullptr;
        if (!check_mod_overlay_allowed(g_mounted_mod_ids[i], has_rank, rank, skip_reason)) {
            need_rescan = true;
            break;
        }
    }
    if (need_rescan) {
        log_msg(DT_LOG_INFO, "Post-init detected inactive/failed mod overlay; rescanning overlays");
        rescan_overlays_locked();
    }
    LeaveCriticalSection(&g_lock);
}

// ============================================================================
// Shared Snapshot & Pipeline Helpers (Known-Build & AOB Survival Mode)
// ============================================================================

struct ReadScratch {
    FileOverrideEntry file_copy;
    TomlPatchEntry patch_copies[kMaxPatchesPerFile];
    uint8_t* mem_patch_copies[kMaxPatchesPerFile];
    uint32_t patch_indices[kMaxPatchesPerFile];
    uint32_t se_indices[kMaxSiteEditsPerFile];
    TomlMergeScratch merge_scratch;
    char key_copy[kMaxPackPath];
    uint8_t* mem_file_copy;
    size_t mem_file_size;
    SiteEditEntry* se_copies;
    size_t p_count;
    size_t se_count;
    bool has_file;
    bool patches_truncated;
    bool site_edits_truncated;
};

struct TomlWarnCtx {
    const char* pack_path;
};

void toml_merge_warn_cb(const char* detail, void* ctx_ptr) {
    const auto* ctx = static_cast<const TomlWarnCtx*>(ctx_ptr);
    char msg[320];
    str_copy(msg, sizeof(msg), detail ? detail : "TOML merge warning");
    if (ctx && ctx->pack_path && ctx->pack_path[0]) {
        append_str(msg, sizeof(msg), " (file=");
        append_str(msg, sizeof(msg), ctx->pack_path);
        append_str(msg, sizeof(msg), ")");
    }
    log_msg(DT_LOG_WARN, msg);
}

void* plugin_valloc_cb(size_t bytes, void*) {
    return VirtualAlloc(nullptr, bytes ? bytes : 1u, kMemCommit | kMemReserve, kPageReadWrite);
}

void plugin_vfree_cb(void* ptr, void*) {
    if (ptr)
        VirtualFree(ptr, 0, kMemRelease);
}

uint8_t* plugin_read_disk_cb(const char* disk_path, size_t max_bytes, size_t& out_size, void*) {
    return read_disk_file_alloc(disk_path, max_bytes, out_size);
}

__attribute__((noinline))
ReadScratch* capture_slot_snapshot_locked(const HashSlot* slot, const char* norm_path, size_t norm_len) {
    auto* scratch = static_cast<ReadScratch*>(
        VirtualAlloc(nullptr, sizeof(ReadScratch), kMemCommit | kMemReserve, kPageReadWrite)
    );
    if (!scratch)
        return nullptr;

    str_copy_n(scratch->key_copy, sizeof(scratch->key_copy), norm_path, norm_len);
    scratch->has_file = (slot->file_index != kEmptySlot);
    const bool has_patches = (slot->patch_count > 0);
    const bool has_site_edits = (slot->site_edit_count > 0);
    scratch->mem_file_copy = nullptr;
    scratch->mem_file_size = 0;

    if (scratch->has_file) {
        scratch->file_copy = g_index.files[slot->file_index];
        // Snapshot MemoryBuffer bytes while holding g_lock so concurrent rescan/eviction is 100% safe.
        if (scratch->file_copy.kind == SourceKind::MemoryBuffer) {
            scratch->mem_file_size = scratch->file_copy.mem_size;
            if (scratch->mem_file_size > 0 && scratch->file_copy.mem_data) {
                scratch->mem_file_copy = static_cast<uint8_t*>(
                    VirtualAlloc(nullptr, scratch->mem_file_size, kMemCommit | kMemReserve, kPageReadWrite)
                );
                if (scratch->mem_file_copy)
                    memcpy(scratch->mem_file_copy, scratch->file_copy.mem_data, scratch->mem_file_size);
            }
        }
    }

    scratch->p_count = 0;
    scratch->patches_truncated = false;
    if (has_patches) {
        scratch->p_count = g_index.collect_patches_ordered(
            norm_path, norm_len, scratch->patch_indices, kMaxPatchesPerFile, &scratch->patches_truncated
        );
    }
    for (size_t i = 0; i < scratch->p_count; ++i) {
        scratch->patch_copies[i] = g_index.patches[scratch->patch_indices[i]];
        scratch->mem_patch_copies[i] = nullptr;
        const auto& pe = scratch->patch_copies[i];
        if (pe.kind == SourceKind::MemoryBuffer && pe.mem_data && pe.mem_size > 0) {
            auto* copy = static_cast<uint8_t*>(
                VirtualAlloc(nullptr, pe.mem_size, kMemCommit | kMemReserve, kPageReadWrite)
            );
            if (copy) {
                memcpy(copy, pe.mem_data, pe.mem_size);
                scratch->mem_patch_copies[i] = copy;
            }
        }
    }

    scratch->se_copies = nullptr;
    scratch->se_count = 0;
    scratch->site_edits_truncated = false;
    if (has_site_edits) {
        scratch->se_count = g_index.collect_site_edits_ordered(
            norm_path, norm_len, scratch->se_indices, kMaxSiteEditsPerFile, &scratch->site_edits_truncated
        );
        if (scratch->se_count > 0) {
            scratch->se_copies = static_cast<SiteEditEntry*>(
                VirtualAlloc(nullptr, scratch->se_count * sizeof(SiteEditEntry), kMemCommit | kMemReserve, kPageReadWrite)
            );
            if (scratch->se_copies) {
                for (size_t i = 0; i < scratch->se_count; ++i)
                    scratch->se_copies[i] = g_index.site_edits[scratch->se_indices[i]];
            } else {
                scratch->se_count = 0;
            }
        }
    }

    if (scratch->patches_truncated || scratch->site_edits_truncated)
        ++g_index.cap_warnings;
    ++g_index.read_hits;
    return scratch;
}

__attribute__((noinline))
void log_snapshot_truncations(const ReadScratch* scratch) {
    if (!scratch)
        return;
    if (scratch->patches_truncated) {
        char wmsg[256];
        str_copy(wmsg, sizeof(wmsg), "TOML patch list truncated at 64 patches for '");
        append_str(wmsg, sizeof(wmsg), scratch->key_copy);
        append_str(wmsg, sizeof(wmsg), "'");
        log_msg(DT_LOG_WARN, wmsg);
    }
    if (scratch->site_edits_truncated) {
        char wmsg[256];
        str_copy(wmsg, sizeof(wmsg), "Site edit list truncated at 64 edits for '");
        append_str(wmsg, sizeof(wmsg), scratch->key_copy);
        append_str(wmsg, sizeof(wmsg), "'");
        log_msg(DT_LOG_WARN, wmsg);
    }
}

__attribute__((noinline))
void release_read_snapshot(ReadScratch* scratch) {
    if (!scratch)
        return;
    if (scratch->mem_file_copy)
        VirtualFree(scratch->mem_file_copy, 0, kMemRelease);
    for (size_t i = 0; i < scratch->p_count; ++i) {
        if (scratch->mem_patch_copies[i])
            VirtualFree(scratch->mem_patch_copies[i], 0, kMemRelease);
    }
    if (scratch->se_copies)
        VirtualFree(scratch->se_copies, 0, kMemRelease);
    VirtualFree(scratch, 0, kMemRelease);
}

void commit_pipeline_telemetry(const OverlayPipelineResult& res) {
    if (res.toml_merges_applied == 0 && res.site_edits_applied == 0 && res.cap_warnings == 0)
        return;
    EnterCriticalSection(&g_lock);
    g_index.toml_merges += res.toml_merges_applied;
    g_index.site_edits_applied += res.site_edits_applied;
    g_index.cap_warnings += res.cap_warnings;
    LeaveCriticalSection(&g_lock);
}

/* Resolve lowest-priority `allow_as_base` fallback `.toml` patch bytes into a read-only view
 * (setting `out_owned` if loaded from disk and `out_disk_path` when backed by a disk file). */
bool load_fallback_base_patch(
    const ReadScratch* scratch,
    const char*& out_ptr,
    size_t& out_len,
    uint8_t*& out_owned,
    size_t& out_consumed_idx,
    const char*& out_disk_path
) {
    out_ptr = nullptr;
    out_len = 0;
    out_owned = nullptr;
    out_consumed_idx = kPatternNotFound;
    out_disk_path = nullptr;
    for (size_t i = 0; i < scratch->p_count; ++i) {
        const auto& pe = scratch->patch_copies[i];
        if (!pe.allow_as_base)
            continue;
        if (pe.kind == SourceKind::MemoryBuffer) {
            if (scratch->mem_patch_copies[i]) {
                out_ptr = reinterpret_cast<const char*>(scratch->mem_patch_copies[i]);
                out_len = pe.mem_size;
                out_consumed_idx = i;
                return true;
            }
        } else if (pe.kind == SourceKind::DiskFile) {
            size_t fsz = 0;
            uint8_t* bytes = read_disk_file_alloc(pe.disk_path, kMaxTomlMergeBytes, fsz);
            if (bytes) {
                out_ptr = reinterpret_cast<const char*>(bytes);
                out_len = fsz;
                out_owned = bytes;
                out_consumed_idx = i;
                out_disk_path = pe.disk_path;
                return true;
            }
        }
    }
    return false;
}

// ============================================================================
// Hooked Pack::readEntry / findEntry / isDir / listDir Call Sites (Known Builds)
// ============================================================================

uint8_t hook_pack_read_entry(void* pack, const GccString* norm_key, GccString* out) {
    if (!norm_key || !norm_key->ptr || !out)
        return g_orig_read_entry(pack, norm_key, out);
    if (__atomic_load_n(&g_active_rule_count, __ATOMIC_ACQUIRE) == 0u) {
        __atomic_add_fetch(&g_fast_read_misses, 1ull, __ATOMIC_RELAXED);
        return g_orig_read_entry(pack, norm_key, out);
    }

    EnterCriticalSection(&g_lock);
    const HashSlot* slot = g_index.find_path_slot(norm_key->ptr, norm_key->size);
    if (!slot) {
        ++g_index.read_misses;
        LeaveCriticalSection(&g_lock);
        return g_orig_read_entry(pack, norm_key, out);
    }
    ReadScratch* scratch = capture_slot_snapshot_locked(slot, norm_key->ptr, norm_key->size);
    LeaveCriticalSection(&g_lock);
    if (!scratch)
        return g_orig_read_entry(pack, norm_key, out);

    log_snapshot_truncations(scratch);

    // Step A: Obtain base bytes from direct file override, stock data.pack, or (if absent
    // from stock data.pack) the lowest-priority merge_toml=true fallback .toml file.
    const char* base_ptr = nullptr;
    size_t base_len = 0;
    uint8_t* base_owned = nullptr;
    bool have_base = false;
    bool out_already_populated = false;
    size_t consumed_base_patch = kPatternNotFound;
    const char* unused_disk_path = nullptr;

    if (scratch->has_file) {
        if (scratch->file_copy.kind == SourceKind::MemoryBuffer) {
            if (scratch->mem_file_size == 0 || scratch->mem_file_copy != nullptr) {
                base_ptr = reinterpret_cast<const char*>(scratch->mem_file_copy);
                base_len = scratch->mem_file_size;
                have_base = true;
            }
        } else if (scratch->file_copy.kind == SourceKind::DiskFile) {
            size_t fsz = 0;
            base_owned = read_disk_file_alloc(scratch->file_copy.disk_path, kMaxAssetFileBytes, fsz);
            if (base_owned) {
                base_ptr = reinterpret_cast<const char*>(base_owned);
                base_len = fsz;
                have_base = true;
            }
        }
        if (!have_base && g_orig_read_entry(pack, norm_key, out)) {
            base_ptr = out->ptr;
            base_len = out->size;
            out_already_populated = true;
            have_base = true;
        }
    } else {
        if (g_orig_read_entry(pack, norm_key, out)) {
            base_ptr = out->ptr;
            base_len = out->size;
            out_already_populated = true;
            have_base = true;
        } else if (scratch->p_count > 0) {
            have_base = load_fallback_base_patch(
                scratch, base_ptr, base_len, base_owned, consumed_base_patch, unused_disk_path
            );
        }
    }

    if (!have_base) {
        if (base_owned)
            VirtualFree(base_owned, 0, kMemRelease);
        release_read_snapshot(scratch);
        return 0u;
    }

    // Steps B & C: Run shared key-level TOML merge & [[site_edit]] pipeline.
    OverlayPipelineResult pipe_res{};
    if (scratch->p_count > 0 || scratch->se_count > 0) {
        TomlWarnCtx warn_ctx{scratch->key_copy};
        OverlayPipelineOps pipe_ops{};
        pipe_ops.alloc_fn = &plugin_valloc_cb;
        pipe_ops.free_fn = &plugin_vfree_cb;
        pipe_ops.read_disk_fn = &plugin_read_disk_cb;
        pipe_ops.warn_fn = &toml_merge_warn_cb;
        pipe_ops.warn_ctx = &warn_ctx;
        pipe_ops.max_merge_bytes = kMaxTomlMergeBytes;

        apply_overlay_merge_and_edits(
            base_ptr, base_len,
            scratch->patch_copies, scratch->mem_patch_copies, scratch->p_count, consumed_base_patch,
            scratch->se_copies, scratch->se_count,
            &scratch->merge_scratch, pipe_ops, pipe_res
        );
        commit_pipeline_telemetry(pipe_res);
    }

    uint8_t ok = 0;
    if (pipe_res.modified) {
        ok = gcc_string_assign(out, pipe_res.owned_buf, pipe_res.len, g_game_new, g_game_delete) ? 1u : 0u;
    } else if (out_already_populated) {
        ok = 1u;
    } else {
        ok = gcc_string_assign(out, base_ptr, base_len, g_game_new, g_game_delete) ? 1u : 0u;
    }

    if (pipe_res.owned_buf)
        VirtualFree(pipe_res.owned_buf, 0, kMemRelease);
    if (base_owned)
        VirtualFree(base_owned, 0, kMemRelease);
    release_read_snapshot(scratch);
    return ok;
}

const void* hook_is_file_find(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr && __atomic_load_n(&g_active_rule_count, __ATOMIC_ACQUIRE) != 0u) {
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
    if (norm_key && norm_key->ptr && __atomic_load_n(&g_active_rule_count, __ATOMIC_ACQUIRE) != 0u) {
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
    if (norm_key && norm_key->ptr && __atomic_load_n(&g_active_dir_count, __ATOMIC_ACQUIRE) != 0u) {
        EnterCriticalSection(&g_lock);
        const bool has_dir = (g_index.find_dir(norm_key->ptr, norm_key->size) != nullptr);
        LeaveCriticalSection(&g_lock);
        if (has_dir)
            return 1u;
    }
    return g_orig_is_dir(pack, norm_key);
}

uint8_t hook_exists_dir(void* pack, const GccString* norm_key) {
    if (norm_key && norm_key->ptr && __atomic_load_n(&g_active_dir_count, __ATOMIC_ACQUIRE) != 0u) {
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
    if (!res || !norm_key || !norm_key->ptr
        || __atomic_load_n(&g_active_dir_count, __ATOMIC_ACQUIRE) == 0u)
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
            gcc_string_vec_append_unique(res, child.name, child.name_len, g_game_new, g_game_delete,
                g_profile && g_profile->vec_size_abi);
            cur = child.next;
        }
    }
    LeaveCriticalSection(&g_lock);
    return res;
}

// ============================================================================
// Unknown-Build AOB Survival Hook (Disk Redirect + Full TOML Merge / Site Edits / MemoryBuffer)
// ============================================================================

inline uint64_t call_aob_read_orig(
    const GccString* path,
    void* out,
    uint64_t arg3,
    uint64_t arg4
) {
    if (g_aob_chain_next)
        return g_aob_chain_next(path, out, arg3, arg4);
    return dt_overlay_read_pack_or_file_orig(path, out, arg3, arg4);
}

/* Materialize transformed/in-memory bytes into a per-process, per-read scratch file outside
 * `data/` (`<game_dir>\dt_overlays\.cache\<fnv64>_<pid>_<seq>.tmp`), let the game's own
 * ReadPackOrFile disk path allocate & populate `out`, then delete the scratch file immediately. */
__attribute__((noinline))
bool materialize_and_read_survival_scratch(
    const char* norm_key,
    const void* data,
    size_t size,
    void* out,
    uint64_t arg3,
    uint64_t arg4,
    uint64_t& out_rc
) {
    out_rc = 0;
    const char* game_dir = g_api ? g_api->game_dir : nullptr;
    if (!game_dir || !game_dir[0] || !norm_key || !norm_key[0])
        return false;

    char cache_dir[kMaxDiskPath];
    if (!format_survival_cache_dir(game_dir, cache_dir, sizeof(cache_dir)))
        return false;
    if (!ensure_survival_cache_dir(game_dir, cache_dir))
        return false;

    const uint32_t pid = GetCurrentProcessId();
    const uint32_t seq = __atomic_add_fetch(&g_survival_scratch_seq, 1u, __ATOMIC_RELAXED);
    char scratch_path[kMaxDiskPath];
    size_t scratch_len = 0;
    if (!format_survival_scratch_path(
            game_dir, norm_key, str_len(norm_key), pid, seq,
            scratch_path, sizeof(scratch_path), &scratch_len)) {
        return false;
    }

    __atomic_store_n(&g_survival_cache_used, 1u, __ATOMIC_RELEASE);
    if (!write_disk_file_u8(scratch_path, data, size))
        return false;

    GccString temp_gcc_str{};
    init_readonly_gcc_string(temp_gcc_str, scratch_path, scratch_len);
    out_rc = call_aob_read_orig(&temp_gcc_str, out, arg3, arg4);
    delete_disk_file_u8(scratch_path);
    return true;
}

uint64_t hook_aob_read_pack_or_file(
    const GccString* path,
    void* out,
    uint64_t arg3,
    uint64_t arg4
) {
    if (!path || !path->ptr || path->size == 0)
        return call_aob_read_orig(path, out, arg3, arg4);
    if (__atomic_load_n(&g_active_rule_count, __ATOMIC_ACQUIRE) == 0u) {
        __atomic_add_fetch(&g_fast_read_misses, 1ull, __ATOMIC_RELAXED);
        return call_aob_read_orig(path, out, arg3, arg4);
    }

    char norm[kMaxPackPath];
    size_t nlen = 0;
    // Accept relative pack paths and absolute <game_dir>\data\... paths; reject overlay/mods/cache/profile paths cleanly.
    if (!extract_aob_pack_path(path->ptr, path->size, g_api ? g_api->game_dir : nullptr, norm, sizeof(norm), &nlen))
        return call_aob_read_orig(path, out, arg3, arg4);

    char disk_override[kMaxDiskPath];
    bool use_fast_disk_swap = false;
    ReadScratch* scratch = nullptr;

    EnterCriticalSection(&g_lock);
    const HashSlot* slot = g_index.find_path_slot(norm, nlen);
    if (!slot) {
        ++g_index.read_misses;
        LeaveCriticalSection(&g_lock);
        return call_aob_read_orig(path, out, arg3, arg4);
    }

    const bool has_file = (slot->file_index != kEmptySlot);
    const bool needs_pipeline = (slot->patch_count > 0 || slot->site_edit_count > 0)
        || (has_file && g_index.files[slot->file_index].kind == SourceKind::MemoryBuffer);

    if (!needs_pipeline) {
        if (has_file) {
            const auto& f = g_index.files[slot->file_index];
            if (f.kind == SourceKind::DiskFile && f.disk_path[0]) {
                str_copy(disk_override, sizeof(disk_override), f.disk_path);
                use_fast_disk_swap = true;
                ++g_index.read_hits;
            }
        }
        LeaveCriticalSection(&g_lock);
        if (!use_fast_disk_swap || !file_exists_u8(disk_override))
            return call_aob_read_orig(path, out, arg3, arg4);
        GccString swapped{};
        init_readonly_gcc_string(swapped, disk_override, str_len(disk_override));
        return call_aob_read_orig(&swapped, out, arg3, arg4);
    }

    if (!out) {
        LeaveCriticalSection(&g_lock);
        return call_aob_read_orig(path, out, arg3, arg4);
    }

    scratch = capture_slot_snapshot_locked(slot, norm, nlen);
    LeaveCriticalSection(&g_lock);
    if (!scratch)
        return call_aob_read_orig(path, out, arg3, arg4);

    log_snapshot_truncations(scratch);

    // Step A: Obtain base bytes from DiskFile / MemoryBuffer override, stock ReadPackOrFile,
    // or (when absent from stock data.pack) the lowest-priority allow_as_base .toml patch.
    auto* out_str = static_cast<GccString*>(out);
    const char* base_ptr = nullptr;
    size_t base_len = 0;
    uint8_t* base_owned = nullptr;
    bool have_base = false;
    bool out_already_populated = false;
    uint64_t orig_rc = 0;
    size_t consumed_base_patch = kPatternNotFound;
    const char* unmodified_disk_path = nullptr;

    if (scratch->has_file) {
        if (scratch->file_copy.kind == SourceKind::MemoryBuffer) {
            if (scratch->mem_file_size == 0 || scratch->mem_file_copy != nullptr) {
                base_ptr = reinterpret_cast<const char*>(scratch->mem_file_copy);
                base_len = scratch->mem_file_size;
                have_base = true;
            }
        } else if (scratch->file_copy.kind == SourceKind::DiskFile) {
            size_t fsz = 0;
            base_owned = read_disk_file_alloc(scratch->file_copy.disk_path, kMaxAssetFileBytes, fsz);
            if (base_owned) {
                base_ptr = reinterpret_cast<const char*>(base_owned);
                base_len = fsz;
                unmodified_disk_path = scratch->file_copy.disk_path;
                have_base = true;
            }
        }
        if (!have_base) {
            orig_rc = call_aob_read_orig(path, out, arg3, arg4);
            if ((orig_rc & 0xFFu) != 0u && out_str->ptr && out_str->size <= kMaxAssetFileBytes) {
                base_ptr = out_str->ptr;
                base_len = out_str->size;
                out_already_populated = true;
                have_base = true;
            }
        }
    } else {
        orig_rc = call_aob_read_orig(path, out, arg3, arg4);
        if ((orig_rc & 0xFFu) != 0u && out_str->ptr && out_str->size <= kMaxAssetFileBytes) {
            base_ptr = out_str->ptr;
            base_len = out_str->size;
            out_already_populated = true;
            have_base = true;
        } else if (scratch->p_count > 0) {
            have_base = load_fallback_base_patch(
                scratch, base_ptr, base_len, base_owned, consumed_base_patch, unmodified_disk_path
            );
        }
    }

    if (!have_base) {
        if (base_owned)
            VirtualFree(base_owned, 0, kMemRelease);
        release_read_snapshot(scratch);
        return orig_rc;
    }

    // Steps B & C: Run shared key-level TOML merge & [[site_edit]] pipeline in VirtualAlloc buffers.
    OverlayPipelineResult pipe_res{};
    if (scratch->p_count > 0 || scratch->se_count > 0) {
        TomlWarnCtx warn_ctx{scratch->key_copy};
        OverlayPipelineOps pipe_ops{};
        pipe_ops.alloc_fn = &plugin_valloc_cb;
        pipe_ops.free_fn = &plugin_vfree_cb;
        pipe_ops.read_disk_fn = &plugin_read_disk_cb;
        pipe_ops.warn_fn = &toml_merge_warn_cb;
        pipe_ops.warn_ctx = &warn_ctx;
        pipe_ops.max_merge_bytes = kMaxTomlMergeBytes;

        apply_overlay_merge_and_edits(
            base_ptr, base_len,
            scratch->patch_copies, scratch->mem_patch_copies, scratch->p_count, consumed_base_patch,
            scratch->se_copies, scratch->se_count,
            &scratch->merge_scratch, pipe_ops, pipe_res
        );
        commit_pipeline_telemetry(pipe_res);
    }

    // Step D: Deliver final bytes into `out` via the game's own ReadPackOrFile disk path.
    uint64_t final_rc = orig_rc;
    if (!pipe_res.modified && out_already_populated) {
        final_rc = orig_rc;
    } else if (!pipe_res.modified && unmodified_disk_path && unmodified_disk_path[0]) {
        str_copy(disk_override, sizeof(disk_override), unmodified_disk_path);
        GccString swapped{};
        init_readonly_gcc_string(swapped, disk_override, str_len(disk_override));
        final_rc = call_aob_read_orig(&swapped, out, arg3, arg4);
    } else {
        const void* final_data = pipe_res.modified ? static_cast<const void*>(pipe_res.owned_buf) : static_cast<const void*>(base_ptr);
        const size_t final_len = pipe_res.modified ? pipe_res.len : base_len;
        if (!materialize_and_read_survival_scratch(scratch->key_copy, final_data, final_len, out, arg3, arg4, final_rc)) {
            char wmsg[256];
            str_copy(wmsg, sizeof(wmsg), "AOB survival mode: failed to materialize scratch file for '");
            append_str(wmsg, sizeof(wmsg), scratch->key_copy);
            append_str(wmsg, sizeof(wmsg), "'; falling back to unpatched read");
            log_msg(DT_LOG_WARN, wmsg);
            if (out_already_populated) {
                final_rc = orig_rc;
            } else if (unmodified_disk_path && unmodified_disk_path[0]) {
                str_copy(disk_override, sizeof(disk_override), unmodified_disk_path);
                GccString swapped{};
                init_readonly_gcc_string(swapped, disk_override, str_len(disk_override));
                final_rc = call_aob_read_orig(&swapped, out, arg3, arg4);
            } else {
                final_rc = call_aob_read_orig(path, out, arg3, arg4);
            }
        }
    }

    if (pipe_res.owned_buf)
        VirtualFree(pipe_res.owned_buf, 0, kMemRelease);
    if (base_owned)
        VirtualFree(base_owned, 0, kMemRelease);
    release_read_snapshot(scratch);
    return final_rc;
}

// Separate helper taking `host` so static offset verifiers auditing fixed known-build RVAs
// do not treat the runtime-scanned unknown-build RVA as a pinned build table entry.
uint32_t install_aob_read_hook(const DtHostApi* host, uint32_t fn_rva, const AobReadSiteMatch& match) {
    if (!host)
        return DT_MOD_ERR_INVALID_ARG;
    g_aob_chain_next = nullptr;
    if (match.kind == AobReadSiteKind::Pristine) {
        if (!host->hook_jump)
            return DT_MOD_ERR_INVALID_ARG;
        return host->hook_jump(
            fn_rva,
            kReadPackOrFileSig,
            kReadPackOrFilePrologueLen,
            reinterpret_cast<void*>(&hook_aob_read_pack_or_file),
            &dt_overlay_aob_read_cont
        );
    }
    if (match.kind == AobReadSiteKind::ChainedFf25) {
        if (!host->patch_bytes)
            return DT_MOD_ERR_INVALID_ARG;
        uint8_t exp_ptr[8]{};
        uint8_t new_ptr[8]{};
        const uint64_t prev_val = match.existing_target;
        const uint64_t next_val = reinterpret_cast<uint64_t>(&hook_aob_read_pack_or_file);
        memcpy(exp_ptr, &prev_val, 8u);
        memcpy(new_ptr, &next_val, 8u);
        g_aob_chain_next = reinterpret_cast<ReadPackOrFileFn>(static_cast<uintptr_t>(prev_val));
        const uint32_t rc = host->patch_bytes(fn_rva + 6u, exp_ptr, new_ptr, 8u);
        if (rc != DT_MOD_OK)
            g_aob_chain_next = nullptr;
        return rc;
    }
    if (match.kind == AobReadSiteKind::ChainedE9) {
        if (!host->hook_jump)
            return DT_MOD_ERR_INVALID_ARG;
        const auto* site = reinterpret_cast<const uint8_t*>(host->exe_base + fn_rva);
        const int64_t rel = static_cast<int64_t>(match.existing_target);
        const uintptr_t prev_va = static_cast<uintptr_t>(static_cast<int64_t>(host->exe_base + fn_rva + 5u) + rel);
        g_aob_chain_next = reinterpret_cast<ReadPackOrFileFn>(prev_va);
        const uint32_t rc = host->hook_jump(
            fn_rva,
            site,
            5u,
            reinterpret_cast<void*>(&hook_aob_read_pack_or_file),
            nullptr
        );
        if (rc != DT_MOD_OK)
            g_aob_chain_next = nullptr;
        return rc;
    }
    return DT_MOD_ERR_UNSUPPORTED_BUILD;
}

// ============================================================================
// Public "dt.asset_overlay" v1 Inter-Mod Service Implementation
// ============================================================================

uint8_t svc_register_file_override(const char* pack_path, const uint8_t* data, size_t size, int32_t priority) {
    if (!pack_path || (!data && size > 0) || size > kMaxAssetFileBytes)
        return 0u;
    char norm[kMaxPackPath];
    size_t nlen = 0;
    if (!normalize_pack_path(pack_path, str_len(pack_path), norm, sizeof(norm), &nlen))
        return 0u;

    uint8_t* copy = nullptr;
    if (size > 0) {
        copy = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, kMemCommit | kMemReserve, kPageReadWrite));
        if (!copy)
            return 0u;
        memcpy(copy, data, size);
    }

    uint8_t* old_to_free = nullptr;
    bool ok = false;
    static char prev_disk[kMaxDiskPath];

    EnterCriticalSection(&g_lock);
    // Check if service table already tracks this normalized path or has room for a new entry.
    size_t svc_slot = kMaxServiceMemFiles;
    for (size_t i = 0; i < g_svc_mem_file_count; ++i) {
        if (str_eq(g_svc_mem_files[i].pack_path, norm)) {
            svc_slot = i;
            break;
        }
    }
    const bool have_svc_room = (svc_slot < kMaxServiceMemFiles) || (g_svc_mem_file_count < kMaxServiceMemFiles);
    if (have_svc_room) {
        const FileRegisterResult res = g_index.register_memory_file_ex(
            norm, copy, size, priority, prev_disk, sizeof(prev_disk)
        );
        ok = res.ok;
        if (res.replaced_existing || res.kept_existing) {
            log_file_override_conflict(
                norm, "[memory]", priority,
                prev_disk, res.prev_priority, res.replaced_existing
            );
        }
        if (res.stored) {
            if (svc_slot < kMaxServiceMemFiles) {
                old_to_free = g_svc_mem_files[svc_slot].data;
                g_svc_mem_files[svc_slot].data = copy;
                g_svc_mem_files[svc_slot].size = size;
                g_svc_mem_files[svc_slot].priority = priority;
            } else {
                auto& mf = g_svc_mem_files[g_svc_mem_file_count++];
                str_copy(mf.pack_path, sizeof(mf.pack_path), norm);
                mf.data = copy;
                mf.size = size;
                mf.priority = priority;
            }
            copy = nullptr; // Ownership transferred to g_svc_mem_files.
        }
        refresh_active_counts_locked();
    } else {
        ++g_index.cap_warnings;
        log_msg(DT_LOG_WARN, "Service memory file override cap (256) reached");
    }
    LeaveCriticalSection(&g_lock);

    if (copy)
        VirtualFree(copy, 0, kMemRelease);
    if (old_to_free)
        VirtualFree(old_to_free, 0, kMemRelease);
    return ok ? 1u : 0u;
}

uint8_t svc_register_toml_patch(const char* pack_path, const char* patch_toml, size_t length, int32_t priority) {
    if (!pack_path || !patch_toml || length == 0 || length > kMaxTomlMergeBytes)
        return 0u;
    char norm[kMaxPackPath];
    size_t nlen = 0;
    if (!normalize_pack_path(pack_path, str_len(pack_path), norm, sizeof(norm), &nlen))
        return 0u;

    auto* copy = static_cast<char*>(VirtualAlloc(nullptr, length, kMemCommit | kMemReserve, kPageReadWrite));
    if (!copy)
        return 0u;
    memcpy(copy, patch_toml, length);

    bool ok = false;
    EnterCriticalSection(&g_lock);
    if (g_svc_mem_patch_count < kMaxServiceMemPatches) {
        ok = g_index.register_memory_toml_patch(norm, copy, length, priority, false);
        if (ok) {
            auto& mp = g_svc_mem_patches[g_svc_mem_patch_count++];
            str_copy(mp.pack_path, sizeof(mp.pack_path), norm);
            mp.data = copy;
            mp.size = length;
            mp.priority = priority;
            copy = nullptr; // Ownership transferred to g_svc_mem_patches.
            refresh_active_counts_locked();
        }
    } else {
        ++g_index.cap_warnings;
        log_msg(DT_LOG_WARN, "Service memory TOML patch cap (128) reached");
    }
    LeaveCriticalSection(&g_lock);

    if (copy)
        VirtualFree(copy, 0, kMemRelease);
    return ok ? 1u : 0u;
}

uint8_t svc_register_disk_root_ex(const char* dir_utf8, int32_t priority, uint8_t merge_toml) {
    if (!dir_utf8 || !dir_utf8[0] || str_len(dir_utf8) >= kMaxDiskPath || !dir_exists_u8(dir_utf8))
        return 0u;
    EnterCriticalSection(&g_lock);
    bool exists = false;
    for (size_t i = 0; i < g_svc_disk_root_count; ++i) {
        if (str_eq_ci(g_svc_disk_roots[i].dir_utf8, dir_utf8)) {
            g_svc_disk_roots[i].priority = priority;
            g_svc_disk_roots[i].merge_toml = merge_toml ? 1u : 0u;
            exists = true;
            break;
        }
    }
    if (!exists && g_svc_disk_root_count < kMaxServiceDiskRoots) {
        auto& r = g_svc_disk_roots[g_svc_disk_root_count++];
        str_copy(r.dir_utf8, sizeof(r.dir_utf8), dir_utf8);
        r.priority = priority;
        r.merge_toml = merge_toml ? 1u : 0u;
    }
    scan_disk_root_locked(dir_utf8, priority, merge_toml != 0u);
    refresh_active_counts_locked();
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
    if (ok && g_svc_site_edit_count < kMaxServiceSiteEdits && g_index.site_edit_count > 0) {
        g_svc_site_edits[g_svc_site_edit_count++] = g_index.site_edits[g_index.site_edit_count - 1u];
    }
    if (ok)
        refresh_active_counts_locked();
    LeaveCriticalSection(&g_lock);
    return ok ? 1u : 0u;
}

uint8_t svc_has_override(const char* pack_path) {
    if (!pack_path || __atomic_load_n(&g_active_rule_count, __ATOMIC_ACQUIRE) == 0u)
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
    out_stats->read_misses = g_index.read_misses + __atomic_load_n(&g_fast_read_misses, __ATOMIC_RELAXED);
    out_stats->toml_merges = g_index.toml_merges;
    LeaveCriticalSection(&g_lock);
}

uint8_t svc_rescan_overlays(void) {
    if (!g_api || !g_lock_initialized)
        return 0u;
    uint32_t files = 0, patches = 0, site_edits = 0, dirs = 0, roots = 0;
    EnterCriticalSection(&g_lock);
    rescan_overlays_locked();
    files = g_index.file_count;
    patches = g_index.patch_count;
    site_edits = g_index.site_edit_count;
    dirs = g_index.dir_count;
    roots = g_index.disk_root_count;
    LeaveCriticalSection(&g_lock);

    char msg[256];
    str_copy(msg, sizeof(msg), "Rescanned overlays (files=");
    append_u32(msg, sizeof(msg), files);
    append_str(msg, sizeof(msg), " patches=");
    append_u32(msg, sizeof(msg), patches);
    append_str(msg, sizeof(msg), " site_edits=");
    append_u32(msg, sizeof(msg), site_edits);
    append_str(msg, sizeof(msg), " dirs=");
    append_u32(msg, sizeof(msg), dirs);
    append_str(msg, sizeof(msg), " roots=");
    append_u32(msg, sizeof(msg), roots);
    append_str(msg, sizeof(msg), ")");
    log_msg(DT_LOG_INFO, msg);
    return 1u;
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
    svc_rescan_overlays,
};

// ============================================================================
// Native MOD SETTINGS Section ("ASSET OVERLAY")
// ============================================================================

void on_mod_settings_ui(float row_height, void*) {
    if (!g_ui_draw_label || !g_ui_paper_button || !g_ui_same_line || !g_ui_cursor || !g_ui_set_cursor || !g_ui_font_size)
        return;

    uint32_t files = 0, patches = 0, site_edits = 0, roots = 0, warns = 0, rescans = 0;
    uint64_t hits = 0, misses = 0, merges = 0;
    EnterCriticalSection(&g_lock);
    files = g_index.file_count;
    patches = g_index.patch_count;
    site_edits = g_index.site_edit_count;
    roots = g_index.disk_root_count;
    warns = g_index.cap_warnings;
    hits = g_index.read_hits;
    misses = g_index.read_misses + __atomic_load_n(&g_fast_read_misses, __ATOMIC_RELAXED);
    merges = g_index.toml_merges;
    rescans = g_rescan_count;
    LeaveCriticalSection(&g_lock);

    static char line1[192];
    static char line2[192];
    static char rescan_lbl[64];

    str_copy(line1, sizeof(line1), "Files: ");
    append_u32(line1, sizeof(line1), files);
    append_str(line1, sizeof(line1), "  |  Patches: ");
    append_u32(line1, sizeof(line1), patches);
    append_str(line1, sizeof(line1), "  |  Site Edits: ");
    append_u32(line1, sizeof(line1), site_edits);
    append_str(line1, sizeof(line1), "  |  Roots: ");
    append_u32(line1, sizeof(line1), roots);

    str_copy(line2, sizeof(line2), "Hits / Misses: ");
    append_u64(line2, sizeof(line2), hits);
    append_str(line2, sizeof(line2), " / ");
    append_u64(line2, sizeof(line2), misses);
    append_str(line2, sizeof(line2), "  |  TOML Merges: ");
    append_u64(line2, sizeof(line2), merges);
    if (warns > 0) {
        append_str(line2, sizeof(line2), "  |  Warnings: ");
        append_u32(line2, sizeof(line2), warns);
    }

    const float unit = g_ui_font_size();
    const float line_h = (row_height > unit * 1.4f) ? row_height : unit * 1.8f;
    const UiVec2 origin = g_ui_cursor();

    g_ui_draw_label(0, {origin.x, origin.y + unit * 0.12f}, line1, 0.0f, 0);
    g_ui_draw_label(0, {origin.x, origin.y + unit * 1.32f}, line2, 0.0f, 0);

    const UiVec2 btn_pos = {origin.x, origin.y + unit * 2.60f};
    g_ui_set_cursor(btn_pos);
    if (g_ui_paper_button("Rescan Overlays###ao_rescan", 0u, 0u, 0.85f, nullptr)) {
        svc_rescan_overlays();
        EnterCriticalSection(&g_lock);
        rescans = g_rescan_count;
        LeaveCriticalSection(&g_lock);
    }
    if (rescans > 0) {
        g_ui_same_line(0.0f, unit * 0.65f);
        str_copy(rescan_lbl, sizeof(rescan_lbl), "Rescanned (#");
        append_u32(rescan_lbl, sizeof(rescan_lbl), rescans);
        append_str(rescan_lbl, sizeof(rescan_lbl), ")");
        const UiVec2 lp = g_ui_cursor();
        g_ui_draw_label(0, {lp.x, lp.y + unit * 0.25f}, rescan_lbl, 0.0f, 0);
    }

    g_ui_set_cursor({origin.x, btn_pos.y + line_h});
}

void cleanup_on_detach() {
    if (g_aob_survival_mode
        && __atomic_load_n(&g_survival_cache_used, __ATOMIC_ACQUIRE) != 0u
        && g_survival_cache_dir[0] != '\0') {
        sweep_survival_cache_dir(g_survival_cache_dir, GetCurrentProcessId());
    }
    __atomic_store_n(&g_survival_cache_used, 0u, __ATOMIC_RELEASE);
    g_survival_cache_dir[0] = '\0';

    if (g_overlay_heap) {
        for (size_t i = 0; i < g_svc_mem_file_count; ++i) {
            if (g_svc_mem_files[i].data) {
                VirtualFree(g_svc_mem_files[i].data, 0, kMemRelease);
                g_svc_mem_files[i].data = nullptr;
            }
        }
        for (size_t i = 0; i < g_svc_mem_patch_count; ++i) {
            if (g_svc_mem_patches[i].data) {
                VirtualFree(g_svc_mem_patches[i].data, 0, kMemRelease);
                g_svc_mem_patches[i].data = nullptr;
            }
        }
        VirtualFree(g_overlay_heap, 0, kMemRelease);
        g_overlay_heap = nullptr;
    }
    g_svc_mem_file_count = 0;
    g_svc_mem_patch_count = 0;
    g_svc_disk_root_count = 0;
    g_svc_site_edit_count = 0;
    __atomic_store_n(&g_active_rule_count, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_active_dir_count, 0u, __ATOMIC_RELEASE);

    if (g_lock_initialized) {
        DeleteCriticalSection(&g_lock);
        g_lock_initialized = false;
    }
}

} // namespace

extern "C" {

BOOL __stdcall DllMain(HMODULE self, DWORD reason, void*) {
    if (reason == 1u) {
        DisableThreadLibraryCalls(self);
    } else if (reason == 0u) {
        cleanup_on_detach();
    }
    return 1;
}

__declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION)
        return DT_MOD_ERR_INVALID_ARG;
    g_api = api;

    const bool has_sha = api->exe_sha256 && *api->exe_sha256;
    if (has_sha && str_eq(api->exe_sha256, kBuild27700264Sha))
        g_profile = &kOverlay27700264;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27634278Sha))
        g_profile = &kOverlay27634278;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27601761Sha))
        g_profile = &kOverlay27601761;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27535554Sha))
        g_profile = &kOverlay27535554;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27489676Sha))
        g_profile = &kOverlay27489676;
    else if (str_eq(api->build_id, "27700264") || str_eq(api->build_id, "27634278") || str_eq(api->build_id, "27601761") || str_eq(api->build_id, "27535554") || str_eq(api->build_id, "27489676"))
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27427751Sha))
        g_profile = &kOverlay27427751;
    else if (str_eq(api->build_id, "27427751"))
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27397682Sha))
        g_profile = &kOverlay27397682;
    else if (str_eq(api->build_id, "27397682"))
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27366926Sha))
        g_profile = &kOverlay27366926;
    else if (str_eq(api->build_id, "27366926"))
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    else if (has_sha && str_eq(api->exe_sha256, kBuild27314317Sha))
        g_profile = &kOverlay27314317;
    else if (str_eq(api->build_id, "27314317"))
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    else if (has_sha ? str_eq(api->exe_sha256, kBuild27290801Sha) : str_eq(api->build_id, "27290801"))
        g_profile = &kOverlay27290801;
    else if (has_sha ? str_eq(api->exe_sha256, kBuild27267753Sha) : str_eq(api->build_id, "27267753"))
        g_profile = &kOverlay27267753;
    else if (has_sha ? str_eq(api->exe_sha256, kBuild27184849Sha) : str_eq(api->build_id, "27184849"))
        g_profile = &kOverlay27184849;
    else if (has_sha ? str_eq(api->exe_sha256, kBuild27140130Sha) : str_eq(api->build_id, "27140130"))
        g_profile = &kOverlay27140130;
    else
        g_profile = nullptr;

    if (!g_lock_initialized) {
        InitializeCriticalSection(&g_lock);
        g_lock_initialized = true;
    }
    if (!g_overlay_heap) {
        g_overlay_heap = static_cast<OverlayHeapState*>(
            VirtualAlloc(nullptr, sizeof(OverlayHeapState), kMemCommit | kMemReserve, kPageReadWrite)
        );
        if (!g_overlay_heap)
            return DT_MOD_ERR_LIMIT_REACHED;
    }
    g_index.reset();
    __atomic_store_n(&g_active_rule_count, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_active_dir_count, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_fast_read_misses, 0ull, __ATOMIC_RELAXED);
    g_svc_mem_file_count = 0;
    g_svc_mem_patch_count = 0;
    g_svc_disk_root_count = 0;
    g_svc_site_edit_count = 0;
    g_mounted_mod_count = 0;
    g_rescan_count = 0;
    g_aob_survival_mode = false;
    g_aob_read_rva = 0;
    g_aob_site_kind = AobReadSiteKind::None;
    g_aob_chain_next = nullptr;
    __atomic_store_n(&g_survival_scratch_seq, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_survival_cache_used, 0u, __ATOMIC_RELEASE);
    g_survival_cache_dir[0] = '\0';

    if (g_profile != nullptr) {
        const auto& p = *g_profile;
        g_game_new = reinterpret_cast<GameOpNewFn>(api->resolve_rva(p.op_new));
        g_game_delete = reinterpret_cast<GameOpDeleteFn>(api->resolve_rva(p.op_delete));
        g_ui_draw_label = reinterpret_cast<UiDrawLabelFn>(api->resolve_rva(p.ui_draw_label));
        g_ui_paper_button = DtPaperButton::resolve(api->resolve_rva(p.ui_paper_button),
            g_profile == &kOverlay27700264 || g_profile == &kOverlay27634278 || g_profile == &kOverlay27601761 || g_profile == &kOverlay27535554 || g_profile == &kOverlay27489676 || g_profile == &kOverlay27427751 || g_profile == &kOverlay27397682 || g_profile == &kOverlay27366926 || g_profile == &kOverlay27314317 || g_profile == &kOverlay27290801 || g_profile == &kOverlay27267753);
        g_ui_same_line = reinterpret_cast<UiSameLineFn>(api->resolve_rva(p.ui_same_line));
        g_ui_cursor = reinterpret_cast<UiCursorFn>(api->resolve_rva(p.ui_cursor));
        g_ui_set_cursor = reinterpret_cast<UiSetCursorFn>(api->resolve_rva(p.ui_set_cursor));
        g_ui_font_size = reinterpret_cast<UiFontSizeFn>(api->resolve_rva(p.ui_font_size));

        uint32_t rc = api->hook_call(
            p.read_entry_call, p.read_entry_target,
            reinterpret_cast<void*>(&hook_pack_read_entry),
            reinterpret_cast<void**>(&g_orig_read_entry)
        );
        if (rc != DT_MOD_OK) return rc;
        if (g_profile == &kOverlay27700264) {
            void* orig_clone = nullptr;
            rc = api->hook_call(
                kReadEntryCall27700264CloneRva, p.read_entry_target,
                reinterpret_cast<void*>(&hook_pack_read_entry),
                &orig_clone
            );
            if (rc != DT_MOD_OK) return rc;
        }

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
        const AobReadSiteMatch aob_match = find_unique_aob_read_site(
            exe_bytes + text_va,
            text_sz,
            kReadPackOrFileSig,
            sizeof(kReadPackOrFileSig),
            kReadPackOrFileTailSig,
            sizeof(kReadPackOrFileTailSig),
            kReadPackOrFilePrologueLen
        );
        if (aob_match.kind == AobReadSiteKind::None || aob_match.offset == kPatternNotFound) {
            api->log(DT_LOG_WARN, "asset-overlay",
                     "Unknown build: ReadPackOrFile AOB signature had 0 or >1 matches in .text; failing closed.");
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
        }
        const uint32_t fn_rva = text_va + static_cast<uint32_t>(aob_match.offset);
        const uint32_t rc = install_aob_read_hook(api, fn_rva, aob_match);
        if (rc != DT_MOD_OK) {
            api->log(DT_LOG_WARN, "asset-overlay",
                     "Unknown build: failed to install ReadPackOrFile survival hook; failing closed.");
            return rc;
        }
        g_aob_survival_mode = true;
        g_aob_read_rva = fn_rva;
        g_aob_site_kind = aob_match.kind;
        if (api->game_dir && format_survival_cache_dir(api->game_dir, g_survival_cache_dir, sizeof(g_survival_cache_dir))) {
            sweep_survival_cache_dir(g_survival_cache_dir, 0u);
        }
    }

    EnterCriticalSection(&g_lock);
    auto_discover_disk_overlays_locked();
    refresh_active_counts_locked();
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

    if (g_profile != nullptr
        && DT_HOST_HAS_FIELD(api, register_mod_settings_section)
        && api->register_mod_settings_section) {
        api->register_mod_settings_section("ASSET OVERLAY", &on_mod_settings_ui, nullptr);
    }

    if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        api->register_post_init(&on_post_init, nullptr);
    }

    char msg[320];
    if (g_aob_survival_mode) {
        str_copy(msg, sizeof(msg), "Asset Overlay active via AOB survival mode (ReadPackOrFile=");
        append_hex32(msg, sizeof(msg), g_aob_read_rva);
        if (g_aob_site_kind == AobReadSiteKind::ChainedFf25)
            append_str(msg, sizeof(msg), " [chained-ff25]");
        else if (g_aob_site_kind == AobReadSiteKind::ChainedE9)
            append_str(msg, sizeof(msg), " [chained-e9]");
        append_str(msg, sizeof(msg), ", files=");
        append_u32(msg, sizeof(msg), g_index.file_count);
        append_str(msg, sizeof(msg), " patches=");
        append_u32(msg, sizeof(msg), g_index.patch_count);
        append_str(msg, sizeof(msg), " site_edits=");
        append_u32(msg, sizeof(msg), g_index.site_edit_count);
        append_str(msg, sizeof(msg), " roots=");
        append_u32(msg, sizeof(msg), g_index.disk_root_count);
        append_str(msg, sizeof(msg), "; overrides/TOML merges/site_edits active, virtual dir discovery requires known build)");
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
