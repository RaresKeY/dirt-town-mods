#pragma once
/* Dirt Town Native Mod Loader — Freestanding Core Logic (host_core.h)
 *
 * Pure, zero-CRT, Win32-independent logic shared between host/host.cpp (version.dll)
 * and native ASan+UBSan unit tests (host/tests/test_host_core.cpp):
 *   - Depth- and string-aware JSON manifest parsing (including nested plugin.priority)
 *   - Overflow-safe dt_mods.toml parsing
 *   - Symmetric conflict resolution, transitive requires closure, cycle detection,
 *     and priority-guided topological load ordering
 *   - Distinct DT_MOD_ERR_CONFLICT vs DT_MOD_ERR_MISSING_REQUIREMENT validation
 *   - Byte-range non-overlap verification and transactional hook/patch rollback
 */

#include "../sdk/dt_mod_api.h"

#include <stddef.h>
#include <stdint.h>

namespace dt_host {

constexpr size_t kTrampolineCapacity = 256 * 1024;
constexpr size_t kMaxHooks = 1024;
constexpr size_t kMaxGraphicsRows = 128;
constexpr size_t kMaxModSettingsSections = 64;
constexpr size_t kMaxServices = 64;
constexpr size_t kMaxPostInit = 256;
constexpr size_t kMaxChainloads = 16;
constexpr size_t kMaxChainloadInventory = 32;
constexpr size_t kMaxChainloadName = 128;
constexpr size_t kMaxIsolatedModsDir = 128;
constexpr size_t kVfsMaxPath = 520;
constexpr size_t kMaxMods = 256;
constexpr size_t kMaxPath = 512;
constexpr size_t kMaxJsonBytes = 65536;
constexpr size_t kConfigCapacity = 65536;
constexpr size_t kMaxTxWrites = 256;
constexpr size_t kMaxTxChainUpdates = 128;

#define DT_HOST_VERSION "0.7.6"
constexpr char kHostVersion[] = DT_HOST_VERSION;
constexpr char kIngameChoiceHeader[] = "# Base SHA-256: ";
constexpr int32_t kVkF6 = 0x75;
constexpr int32_t kVkF7 = 0x76;
constexpr int32_t kVkF8 = 0x77;

constexpr char kStockBuild27700264Sha[] = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc";
constexpr char kStockBuild27634278Sha[] = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876";
constexpr char kStockBuild27601761Sha[] = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6";
constexpr char kStockBuild27535554Sha[] = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c";
constexpr char kStockBuild27489676Sha[] = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970";
constexpr char kStockBuild27427751Sha[] = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24";
constexpr char kStockBuild27397682Sha[] = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef";
constexpr char kStockBuild27366926Sha[] = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35";
constexpr char kStockBuild27314317Sha[] = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd";
constexpr char kStockBuild27290801Sha[] = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1";
constexpr char kStockBuild27267753Sha[] = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f";
constexpr char kStockBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kStockBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

enum class PluginRoot : uint8_t {
    Mods = 0u,    // <game_dir>/mods/<id>
    DtMods = 1u,  // <game_dir>/dt_mods/<id>
};

inline const char* plugin_root_dirname(PluginRoot root) {
    return root == PluginRoot::DtMods ? "dt_mods" : "mods";
}

enum class PluginAddResult : uint8_t {
    Added = 0u,
    ReplacedByHigherPrecedence = 1u,
    SkippedDuplicate = 2u,
    CapacityReached = 3u,
};

enum class ChainloadState : uint8_t {
    Pending = 0u,
    Loaded = 1u,
    Failed = 2u,
};

enum class ChainloadEntryStatus : uint8_t {
    Disabled = 0u,
    Pending = 1u,
    Loaded = 2u,
    Failed = 3u,
};

enum class MultiplayerScope : uint8_t {
    Unknown = 0u,
    ClientOnly = 1u,
    AllPlayers = 2u,
    SoloOnly = 3u,
};

enum class UiHotkeyMode : uint8_t {
    Auto = 0u,
    F6 = 1u,
    F7 = 2u,
    F8 = 3u,
    None = 4u,
};

/* Win32 filesystem / DLL-loading APIs intercepted via opt-in per-DLL IAT patching
 * when a chainloaded loader is assigned an isolated relative mods directory. */
enum class VfsApiId : uint8_t {
    CreateFileW = 0u,
    CreateFileA = 1u,
    CreateFile2 = 2u,
    FindFirstFileW = 3u,
    FindFirstFileA = 4u,
    FindFirstFileExW = 5u,
    FindFirstFileExA = 6u,
    GetFileAttributesW = 7u,
    GetFileAttributesA = 8u,
    GetFileAttributesExW = 9u,
    GetFileAttributesExA = 10u,
    CreateDirectoryW = 11u,
    CreateDirectoryA = 12u,
    RemoveDirectoryW = 13u,
    RemoveDirectoryA = 14u,
    DeleteFileW = 15u,
    DeleteFileA = 16u,
    MoveFileW = 17u,
    MoveFileA = 18u,
    MoveFileExW = 19u,
    MoveFileExA = 20u,
    CopyFileW = 21u,
    CopyFileA = 22u,
    CopyFile2 = 23u,
    LoadLibraryW = 24u,
    LoadLibraryA = 25u,
    LoadLibraryExW = 26u,
    LoadLibraryExA = 27u,
};

constexpr size_t kVfsApiCount = 28u;

struct HostUiConfig {
    bool mods_menu = true;
    UiHotkeyMode hotkey = UiHotkeyMode::Auto;
    bool suppress_trust_warning = false;

    void reset() {
        mods_menu = true;
        hotkey = UiHotkeyMode::Auto;
        suppress_trust_warning = false;
    }
};

enum class ModListFilter : uint8_t {
    All = 0u,
    ClientOnly = 1u,
    AllPlayers = 2u,
    SoloOnly = 3u,
    Issues = 4u,
};

enum class SkipReason : uint8_t {
    None = 0u,
    Disabled = 1u,
    UnsupportedBuild = 2u,
    Conflict = 3u,
    MissingRequirement = 4u,
    Cycle = 5u,
    InitFailed = 6u,
    MissingProvider = 7u,
};

static_assert(static_cast<uint32_t>(SkipReason::None) == DT_MOD_SKIP_NONE);
static_assert(static_cast<uint32_t>(SkipReason::Disabled) == DT_MOD_SKIP_DISABLED);
static_assert(static_cast<uint32_t>(SkipReason::UnsupportedBuild) == DT_MOD_SKIP_UNSUPPORTED_BUILD);
static_assert(static_cast<uint32_t>(SkipReason::Conflict) == DT_MOD_SKIP_CONFLICT);
static_assert(static_cast<uint32_t>(SkipReason::MissingRequirement) == DT_MOD_SKIP_MISSING_REQUIREMENT);
static_assert(static_cast<uint32_t>(SkipReason::Cycle) == DT_MOD_SKIP_CYCLE);
static_assert(static_cast<uint32_t>(SkipReason::InitFailed) == DT_MOD_SKIP_INIT_FAILED);
static_assert(static_cast<uint32_t>(SkipReason::MissingProvider) == DT_MOD_SKIP_MISSING_PROVIDER);

constexpr size_t kMaxVersionedRequires = 16;
constexpr size_t kMaxDeclaredServices = 16;
constexpr size_t kVersionedModIdCapacity = 49;
constexpr size_t kServiceNameCapacity = 64;

struct RequiredModVersion {
    char id[kVersionedModIdCapacity];
    uint64_t minimum;
};

struct ProvidedService {
    char name[kServiceNameCapacity];
    uint32_t version;
};

struct RequiredService {
    char provider[kVersionedModIdCapacity];
    char name[kServiceNameCapacity];
    uint32_t minimum;
};

struct DiscoveredPlugin {
    char id[64];
    char name[96];
    char dll_rel[128];
    char req_build[32];
    char req_sha[65];
    char supported_shas[1024];
    char conflicts[2304];
    char requires_list[1024];
    char recommended_list[512];
    char required_providers_csv[256];
    char requires_csv[256];
    char conflicts_csv[256];
    int32_t priority;
    PluginRoot root;          // Discovery root (dt_mods/ takes precedence over mods/)
    bool enabled;             // Configured choice (preserved for in-game MODS UI)
    bool allow_unknown_build;
    bool runtime_active;      // True only after dt_mod_init returns DT_MOD_OK
    SkipReason skip_reason;
    char skip_detail[256];    // Conflicting/missing mod id, missing provider, or init error detail
    MultiplayerScope mp_scope;
    char mp_note[128];
    uint64_t package_version;
    size_t requires_version_count;
    RequiredModVersion requires_versions[kMaxVersionedRequires];
    size_t provided_service_count;
    ProvidedService provided_services[kMaxDeclaredServices];
    size_t required_service_count;
    RequiredService required_services[kMaxDeclaredServices];
};

inline size_t cstr_len(const char* s) {
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

inline bool cstr_eq(const char* a, const char* b) {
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

inline bool bytes_equal(const char* left, const char* right, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (left[i] != right[i])
            return false;
    }
    return true;
}

inline int cstr_cmp(const char* a, const char* b) {
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[i]) ? -1 : 1;
        ++i;
    }
    return a[i] == b[i] ? 0 : (a[i] ? 1 : -1);
}

inline char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool cstr_eq_ci(const char* a, const char* b) {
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

inline bool cstr_contains_ci(const char* haystack, const char* needle) {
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

#if defined(__GNUC__) || defined(__clang__)
#define DT_HOST_NOINLINE __attribute__((noinline))
#else
#define DT_HOST_NOINLINE
#endif

DT_HOST_NOINLINE
inline void cstr_copy(char* dst, size_t cap, const char* src) {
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

DT_HOST_NOINLINE
inline bool cstr_append(char* dst, size_t cap, const char* src) {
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

DT_HOST_NOINLINE
inline bool cstr_append_n(char* dst, size_t cap, const char* src, size_t n) {
    if (!cap)
        return false;
    size_t pos = cstr_len(dst);
    for (size_t i = 0; src && i < n && src[i]; ++i) {
        if (pos + 1 >= cap) {
            dst[pos] = '\0';
            return false;
        }
        dst[pos++] = src[i];
    }
    dst[pos] = '\0';
    return true;
}

DT_HOST_NOINLINE
inline void cstr_append_u32(char* dst, size_t cap, uint32_t v) {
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

inline bool is_safe_segment(const char* s) {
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

inline bool is_json_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool is_json_delim(char c) {
    return c == '\0' || is_json_ws(c) || c == ',' || c == '}' || c == ']';
}

inline bool read_json_ascii_string(const char*& cursor, char* out, size_t capacity) {
    if (*cursor != '"' || capacity == 0)
        return false;
    ++cursor;
    size_t length = 0;
    while (*cursor && *cursor != '"') {
        unsigned value = static_cast<unsigned char>(*cursor++);
        if (value == '\\') {
            const char escape = *cursor;
            if (!escape)
                return false;
            ++cursor;
            if (escape == 'u') {
                value = 0;
                for (size_t digit = 0; digit < 4; ++digit) {
                    const char hex = to_lower(*cursor);
                    if (hex >= '0' && hex <= '9')
                        value = value * 16u + static_cast<unsigned>(hex - '0');
                    else if (hex >= 'a' && hex <= 'f')
                        value = value * 16u + static_cast<unsigned>(hex - 'a' + 10);
                    else
                        return false;
                    ++cursor;
                }
            } else if (escape == '"' || escape == '\\' || escape == '/') {
                value = static_cast<unsigned char>(escape);
            } else {
                return false;
            }
        }
        if (value < 32u || value > 126u || length + 1u >= capacity)
            return false;
        out[length++] = static_cast<char>(value);
    }
    if (*cursor != '"')
        return false;
    ++cursor;
    out[length] = '\0';
    return true;
}

/* Depth- and string-aware JSON object member lookup.
 * Searches ONLY direct keys of the JSON object beginning at `obj_start` (which may have
 * leading whitespace before '{'). In unique mode, also recognizes decoded ASCII keys. */
inline const char* find_json_member(const char* obj_start, const char* key, bool* unique = nullptr) {
    if (unique)
        *unique = true;
    const auto invalid = [&]() -> const char* {
        if (unique)
            *unique = false;
        return nullptr;
    };
    if (!obj_start || !key || !key[0])
        return invalid();
    const size_t klen = cstr_len(key);
    const char* p = obj_start;
    while (is_json_ws(*p))
        ++p;
    if (*p != '{')
        return invalid();
    ++p;

    auto skip_ws = [&]() {
        while (is_json_ws(*p))
            ++p;
    };
    auto skip_string = [&]() -> bool {
        if (*p != '"')
            return false;
        ++p;
        while (*p) {
            if (*p == '\\') {
                ++p;
                if (!*p)
                    return false;
                ++p;
                continue;
            }
            if (*p == '"') {
                ++p;
                return true;
            }
            ++p;
        }
        return false;
    };
    auto skip_value = [&]() -> bool {
        skip_ws();
        if (*p == '"')
            return skip_string();
        if (*p == '{' || *p == '[') {
            int depth = 0;
            while (*p) {
                if (*p == '"') {
                    if (!skip_string())
                        return false;
                    continue;
                }
                if (*p == '{' || *p == '[')
                    ++depth;
                else if (*p == '}' || *p == ']') {
                    --depth;
                    if (depth == 0) {
                        ++p;
                        return true;
                    }
                }
                ++p;
            }
            return false;
        }
        const char* start = p;
        while (*p && !is_json_delim(*p))
            ++p;
        return !unique || p != start;
    };

    const char* found = nullptr;
    for (;;) {
        skip_ws();
        if (*p == '}')
            return found;
        if (*p == '\0')
            return invalid();
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p != '"')
            return invalid();
        const char* kstart = p + 1;
        if (!skip_string())
            return invalid();
        const size_t actual_klen = static_cast<size_t>((p - 1) - kstart);
        skip_ws();
        if (*p != ':')
            return invalid();
        ++p;
        skip_ws();
        bool matches = actual_klen == klen && bytes_equal(kstart, key, klen);
        if (unique && !matches) {
            char decoded[32];
            const char* start = kstart - 1;
            matches = read_json_ascii_string(start, decoded, sizeof(decoded)) && cstr_eq(decoded, key);
        }
        if (matches) {
            if (!unique)
                return p;
            if (found)
                return invalid();
            found = p;
        }
        if (!skip_value())
            return invalid();
        if (unique) {
            skip_ws();
            if (*p == '}')
                return found;
            if (*p++ != ',')
                return invalid();
            skip_ws();
            if (*p != '"')
                return invalid();
        }
    }
}

inline bool extract_json_string_in(const char* obj_start, const char* key, char* out, size_t cap) {
    if (!cap)
        return false;
    out[0] = '\0';
    const char* value = find_json_member(obj_start, key);
    if (!value || *value != '"')
        return false;
    ++value;
    size_t length = 0;
    while (*value && *value != '"') {
        char ch = *value++;
        if (ch == '\\') {
            if (!*value) {
                out[0] = '\0';
                return false;
            }
            const char esc = *value++;
            if (esc == 'n') ch = '\n';
            else if (esc == 'r') ch = '\r';
            else if (esc == 't') ch = '\t';
            else ch = esc;
        }
        if (length + 1 >= cap) {
            out[0] = '\0';
            return false;
        }
        out[length++] = ch;
    }
    if (*value != '"') {
        out[0] = '\0';
        return false;
    }
    out[length] = '\0';
    return true;
}

/* Extract a JSON string member, truncating cleanly on a valid UTF-8 codepoint boundary
 * with "..." when the note exceeds `cap - 1` bytes (used for advisory display notes). */
inline bool extract_json_string_trunc_in(const char* obj_start, const char* key, char* out, size_t cap) {
    if (!cap)
        return false;
    out[0] = '\0';
    const char* value = find_json_member(obj_start, key);
    if (!value || *value != '"')
        return false;
    ++value;
    size_t length = 0u;
    bool truncated = false;
    while (*value && *value != '"') {
        char ch = *value++;
        if (ch == '\\') {
            if (!*value) {
                out[0] = '\0';
                return false;
            }
            const char esc = *value++;
            if (esc == 'n' || esc == 't') ch = ' ';
            else if (esc == 'r') continue;
            else ch = esc;
        }
        if (length + 1u < cap)
            out[length++] = ch;
        else
            truncated = true;
    }
    if (*value != '"') {
        out[0] = '\0';
        return false;
    }
    if (truncated && cap >= 4u) {
        size_t cut = cap - 4u;
        while (cut > 0u && (static_cast<uint8_t>(out[cut]) & 0xC0u) == 0x80u)
            --cut;
        out[cut] = '.';
        out[cut + 1u] = '.';
        out[cut + 2u] = '.';
        out[cut + 3u] = '\0';
    } else {
        out[length] = '\0';
    }
    return true;
}

inline const char* multiplayer_scope_label(MultiplayerScope scope) {
    switch (scope) {
    case MultiplayerScope::ClientOnly: return "Client";
    case MultiplayerScope::AllPlayers: return "All Players";
    case MultiplayerScope::SoloOnly:   return "Solo";
    case MultiplayerScope::Unknown:
    default:                           return "Unknown";
    }
}

inline const char* multiplayer_scope_token(MultiplayerScope scope) {
    switch (scope) {
    case MultiplayerScope::ClientOnly: return "client_only";
    case MultiplayerScope::AllPlayers: return "all_players";
    case MultiplayerScope::SoloOnly:   return "solo_only";
    case MultiplayerScope::Unknown:
    default:                           return "unknown";
    }
}

inline MultiplayerScope parse_multiplayer_scope(const char* raw) {
    if (!raw || !raw[0])
        return MultiplayerScope::Unknown;
    while (*raw == ' ' || *raw == '\t' || *raw == '\r' || *raw == '\n')
        ++raw;
    size_t len = cstr_len(raw);
    while (len > 0u && (raw[len - 1u] == ' ' || raw[len - 1u] == '\t'
                        || raw[len - 1u] == '\r' || raw[len - 1u] == '\n'))
        --len;
    if (len == 0u || len >= 32u)
        return MultiplayerScope::Unknown;
    char norm[32]{};
    for (size_t i = 0; i < len; ++i)
        norm[i] = to_lower(raw[i]);
    norm[len] = '\0';

    if (cstr_eq(norm, "client_only") || cstr_eq(norm, "client-only") || cstr_eq(norm, "client"))
        return MultiplayerScope::ClientOnly;
    if (cstr_eq(norm, "all_players") || cstr_eq(norm, "all-players") || cstr_eq(norm, "all")
        || cstr_eq(norm, "host_only") || cstr_eq(norm, "host-only")
        || cstr_eq(norm, "host_or_all") || cstr_eq(norm, "host-or-all")
        || cstr_eq(norm, "may_desync") || cstr_eq(norm, "may-desync"))
        return MultiplayerScope::AllPlayers;
    if (cstr_eq(norm, "solo_only") || cstr_eq(norm, "solo-only") || cstr_eq(norm, "solo")
        || cstr_eq(norm, "unsynced"))
        return MultiplayerScope::SoloOnly;
    return MultiplayerScope::Unknown;
}

inline bool extract_json_bool_in(const char* obj_start, const char* key, bool& out_val) {
    const char* value = find_json_member(obj_start, key);
    if (!value)
        return false;
    if (bytes_equal(value, "true", 4u) && is_json_delim(value[4])) {
        out_val = true;
        return true;
    }
    if (bytes_equal(value, "false", 5u) && is_json_delim(value[5])) {
        out_val = false;
        return true;
    }
    return false;
}

inline bool parse_i32_checked(const char* s, size_t len, int32_t& out_val) {
    if (!s || len == 0)
        return false;
    bool neg = false;
    size_t p = 0;
    if (s[0] == '-') {
        neg = true;
        p = 1;
    } else if (s[0] == '+') {
        p = 1;
    }
    if (p >= len)
        return false;
    uint64_t acc = 0;
    const uint64_t limit = neg ? 2147483648ull : 2147483647ull;
    for (; p < len; ++p) {
        if (s[p] < '0' || s[p] > '9')
            return false;
        acc = acc * 10ull + static_cast<uint64_t>(s[p] - '0');
        if (acc > limit)
            return false;
    }
    if (neg) {
        out_val = (acc == 2147483648ull) ? (-2147483647 - 1) : -static_cast<int32_t>(acc);
    } else {
        out_val = static_cast<int32_t>(acc);
    }
    return true;
}

inline bool extract_json_int32_in(const char* obj_start, const char* key, int32_t& out_val) {
    const char* value = find_json_member(obj_start, key);
    if (!value)
        return false;
    size_t n = 0;
    while (value[n] && !is_json_delim(value[n]))
        ++n;
    return parse_i32_checked(value, n, out_val);
}

inline bool extract_json_array_raw_in(const char* obj_start, const char* key, char* out, size_t cap) {
    if (!cap)
        return false;
    out[0] = '\0';
    const char* value = find_json_member(obj_start, key);
    if (!value || *value != '[')
        return false;
    ++value;
    size_t length = 0;
    bool in_str = false;
    int depth = 1;
    while (value[length]) {
        const char c = value[length];
        if (in_str) {
            if (c == '\\' && value[length + 1]) {
                length += 2;
                continue;
            }
            if (c == '"')
                in_str = false;
        } else {
            if (c == '"')
                in_str = true;
            else if (c == '[')
                ++depth;
            else if (c == ']') {
                --depth;
                if (depth == 0)
                    break;
            }
        }
        ++length;
    }
    if (depth != 0 || length + 1 >= cap) {
        out[0] = '\0';
        return false;
    }
    for (size_t i = 0; i < length; ++i)
        out[i] = value[i];
    out[length] = '\0';
    return true;
}

inline bool json_array_contains_string(const char* raw_array, const char* needle) {
    const size_t nlen = cstr_len(needle);
    if (!nlen || !raw_array)
        return false;
    const char* cursor = raw_array;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"') {
            if (*cursor == '\\' && cursor[1])
                cursor += 2;
            else
                ++cursor;
        }
        if (*cursor != '"')
            return false;
        if (static_cast<size_t>(cursor - start) == nlen && bytes_equal(start, needle, nlen))
            return true;
        ++cursor;
    }
    return false;
}

inline void json_string_array_to_csv(const char* raw_array, char* out_csv, size_t cap) {
    if (!cap)
        return;
    out_csv[0] = '\0';
    if (!raw_array)
        return;
    const char* cursor = raw_array;
    bool first = true;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        char item[96];
        size_t len = 0;
        while (*cursor && *cursor != '"') {
            char ch = *cursor++;
            if (ch == '\\') {
                if (!*cursor)
                    return;
                ch = *cursor++;
            }
            if (len + 1 < sizeof(item))
                item[len++] = ch;
        }
        if (*cursor != '"')
            return;
        ++cursor;
        item[len] = '\0';
        if (!len)
            continue;
        if (!first && !cstr_append(out_csv, cap, ","))
            return;
        if (!cstr_append(out_csv, cap, item))
            return;
        first = false;
    }
}

/* Extract required provider DLL filenames from top-level `"providers": [ { ... }, ... ]`.
 * Matches loader/core.py semantics: `"required"` defaults to true when omitted. */
inline void extract_required_providers_csv(const char* json_text, char* out_csv, size_t cap) {
    if (!cap)
        return;
    out_csv[0] = '\0';
    if (!json_text)
        return;
    const char* arr = find_json_member(json_text, "providers");
    if (!arr || *arr != '[')
        return;
    const char* p = arr + 1;
    bool first = true;
    auto skip_ws = [&]() {
        while (is_json_ws(*p))
            ++p;
    };
    auto skip_string = [&]() -> bool {
        if (*p != '"')
            return false;
        ++p;
        while (*p) {
            if (*p == '\\') {
                ++p;
                if (!*p)
                    return false;
                ++p;
                continue;
            }
            if (*p == '"') {
                ++p;
                return true;
            }
            ++p;
        }
        return false;
    };
    auto skip_compound = [&]() -> bool {
        if (*p != '{' && *p != '[')
            return false;
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                if (!skip_string())
                    return false;
                continue;
            }
            if (*p == '{' || *p == '[')
                ++depth;
            else if (*p == '}' || *p == ']') {
                --depth;
                if (depth == 0) {
                    ++p;
                    return true;
                }
            }
            ++p;
        }
        return false;
    };

    for (;;) {
        skip_ws();
        if (*p == ']' || *p == '\0')
            return;
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p == '{') {
            const char* obj_start = p;
            if (!skip_compound())
                return;
            bool req = true;
            extract_json_bool_in(obj_start, "required", req);
            if (!req)
                continue;
            char fname[128];
            if (!extract_json_string_in(obj_start, "filename", fname, sizeof(fname)))
                continue;
            if (!is_safe_segment(fname))
                continue;
            if (!first && !cstr_append(out_csv, cap, ","))
                return;
            if (!cstr_append(out_csv, cap, fname))
                return;
            first = false;
        } else if (*p == '"') {
            if (!skip_string())
                return;
        } else if (*p == '[') {
            if (!skip_compound())
                return;
        } else {
            while (*p && !is_json_delim(*p))
                ++p;
        }
    }
}

/* Check whether any required provider filename in `plugin.required_providers_csv` is absent.
 * Returns true and copies the first missing filename into `missing_out` if missing. */
template <typename FileExistsFn>
inline bool find_missing_provider(
    const DiscoveredPlugin& plugin,
    FileExistsFn&& exists_fn,
    char* missing_out = nullptr,
    size_t missing_cap = 0
) {
    if (missing_out && missing_cap)
        missing_out[0] = '\0';
    const char* p = plugin.required_providers_csv;
    while (p && *p) {
        const char* start = p;
        while (*p && *p != ',')
            ++p;
        const size_t len = static_cast<size_t>(p - start);
        if (*p == ',')
            ++p;
        if (len == 0 || len >= 128)
            continue;
        char fname[128];
        for (size_t i = 0; i < len; ++i)
            fname[i] = start[i];
        fname[len] = '\0';
        if (!exists_fn(fname)) {
            if (missing_out && missing_cap)
                cstr_copy(missing_out, missing_cap, fname);
            return true;
        }
    }
    return false;
}

inline void populate_mod_status(const DiscoveredPlugin& plugin, DtModStatus& out) {
    out.id = plugin.id;
    out.name = plugin.name;
    out.enabled = plugin.enabled ? 1u : 0u;
    out.loaded = plugin.runtime_active ? 1u : 0u;
    out.skip_reason = static_cast<uint8_t>(plugin.skip_reason);
    out.reserved0 = 0u;
    out.detail = plugin.skip_detail;
    out.requires_csv = plugin.requires_csv;
    out.conflicts_csv = plugin.conflicts_csv;
}

// Encode three 16-bit numeric components in order. Zero is reserved for unknown.
inline uint64_t parse_mod_package_version(const char* value) {
    uint64_t packed = 0;
    for (unsigned component = 0; component < 3; ++component) {
        if (*value < '0' || *value > '9' || (*value == '0' && value[1] >= '0' && value[1] <= '9'))
            return 0;
        uint32_t number = 0;
        do {
            number = number * 10u + static_cast<uint32_t>(*value++ - '0');
            if (number > 65535u)
                return 0;
        } while (*value >= '0' && *value <= '9');
        packed = (packed << 16u) | number;
        if (component == 2)
            return *value == '\0' ? packed + 1u : 0u;
        if (*value++ != '.')
            return 0;
    }
    return 0;
}

inline bool valid_versioned_mod_id(const char* id) {
    if (!id[0] || id[0] == '-' || id[0] == '_')
        return false;
    for (size_t n = 0; id[n]; ++n) {
        const char c = id[n];
        if (n + 1 >= kVersionedModIdCapacity
                || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return false;
    }
    return true;
}

inline void skip_json_space(const char*& value) {
    while (is_json_ws(*value))
        ++value;
}

inline bool normalize_versioned_requires(const char* requires_value, DiscoveredPlugin& out) {
    if (!requires_value || *requires_value != '[')
        return false;
    ++requires_value;
    out.requires_list[0] = '\0';
    skip_json_space(requires_value);
    if (*requires_value == ']')
        return true;
    do {
        skip_json_space(requires_value);
        char id[kVersionedModIdCapacity];
        if (!read_json_ascii_string(requires_value, id, sizeof(id)) || !valid_versioned_mod_id(id))
            return false;
        if (!cstr_eq(id, out.id) && !json_array_contains_string(out.requires_list, id)) {
            if ((out.requires_list[0] && !cstr_append(out.requires_list, sizeof(out.requires_list), ","))
                    || !cstr_append(out.requires_list, sizeof(out.requires_list), "\"")
                    || !cstr_append(out.requires_list, sizeof(out.requires_list), id)
                    || !cstr_append(out.requires_list, sizeof(out.requires_list), "\""))
                return false;
        }
        skip_json_space(requires_value);
        if (*requires_value == ']')
            return true;
    } while (*requires_value++ == ',');
    return false;
}

inline bool parse_package_version_floors(const char* floors, DiscoveredPlugin& out) {
    if (!floors)
        return true;
    if (*floors++ != '{')
        return false;
    skip_json_space(floors);
    if (*floors == '}')
        return true;
    do {
        if (out.requires_version_count == kMaxVersionedRequires)
            return false;
        skip_json_space(floors);
        auto& requirement = out.requires_versions[out.requires_version_count];
        if (!read_json_ascii_string(floors, requirement.id, sizeof(requirement.id))
                || !valid_versioned_mod_id(requirement.id)
                || !json_array_contains_string(out.requires_list, requirement.id))
            return false;
        for (size_t i = 0; i < out.requires_version_count; ++i) {
            if (cstr_eq(out.requires_versions[i].id, requirement.id))
                return false;
        }
        skip_json_space(floors);
        if (*floors++ != ':')
            return false;
        skip_json_space(floors);
        char text[18];
        if (!read_json_ascii_string(floors, text, sizeof(text)))
            return false;
        requirement.minimum = parse_mod_package_version(text);
        if (!requirement.minimum)
            return false;
        ++out.requires_version_count;
        skip_json_space(floors);
        if (*floors == '}')
            return true;
    } while (*floors++ == ',');
    return false;
}

inline bool valid_declared_service_name(const char* name) {
    if (*name < 'a' || *name > 'z')
        return false;
    for (++name; *name; ++name) {
        const char c = *name;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
            return false;
    }
    return true;
}

inline bool read_service_version(const char*& cursor, uint32_t& version) {
    if (*cursor < '1' || *cursor > '9')
        return false;
    uint64_t parsed = 0;
    do {
        parsed = parsed * 10u + static_cast<uint32_t>(*cursor++ - '0');
        if (parsed > UINT32_MAX)
            return false;
    } while (*cursor >= '0' && *cursor <= '9');
    version = static_cast<uint32_t>(parsed);
    return true;
}

template <typename Accept>
inline bool read_declared_service_map(const char*& cursor, bool allow_empty, Accept accept) {
    if (*cursor++ != '{')
        return false;
    skip_json_space(cursor);
    if (*cursor == '}') {
        ++cursor;
        return allow_empty;
    }
    do {
        skip_json_space(cursor);
        char name[kServiceNameCapacity];
        if (!read_json_ascii_string(cursor, name, sizeof(name)) || !valid_declared_service_name(name))
            return false;
        skip_json_space(cursor);
        if (*cursor++ != ':')
            return false;
        skip_json_space(cursor);
        uint32_t version = 0;
        if (!read_service_version(cursor, version) || !accept(name, version))
            return false;
        skip_json_space(cursor);
        if (*cursor == '}') {
            ++cursor;
            return true;
        }
    } while (*cursor++ == ',');
    return false;
}

inline bool parse_provided_services(const char* provided, DiscoveredPlugin& out) {
    return !provided || read_declared_service_map(provided, true, [&](const char* name, uint32_t version) {
        if (out.provided_service_count == kMaxDeclaredServices)
            return false;
        for (size_t i = 0; i < out.provided_service_count; ++i) {
            if (cstr_eq(out.provided_services[i].name, name))
                return false;
        }
        auto& service = out.provided_services[out.provided_service_count++];
        cstr_copy(service.name, sizeof(service.name), name);
        service.version = version;
        return true;
    });
}

inline bool parse_required_services(const char* required, DiscoveredPlugin& out) {
    if (!required)
        return true;
    if (*required++ != '{')
        return false;
    skip_json_space(required);
    if (*required == '}')
        return true;
    do {
        skip_json_space(required);
        char provider[kVersionedModIdCapacity];
        if (!read_json_ascii_string(required, provider, sizeof(provider)) || !valid_versioned_mod_id(provider)
                || !json_array_contains_string(out.requires_list, provider))
            return false;
        for (size_t i = 0; i < out.required_service_count; ++i) {
            if (cstr_eq(out.required_services[i].provider, provider))
                return false;
        }
        skip_json_space(required);
        if (*required++ != ':')
            return false;
        skip_json_space(required);
        if (!read_declared_service_map(required, false, [&](const char* name, uint32_t minimum) {
            if (out.required_service_count == kMaxDeclaredServices)
                return false;
            for (size_t i = 0; i < out.required_service_count; ++i) {
                if (cstr_eq(out.required_services[i].name, name))
                    return false;
            }
            auto& service = out.required_services[out.required_service_count++];
            cstr_copy(service.provider, sizeof(service.provider), provider);
            cstr_copy(service.name, sizeof(service.name), name);
            service.minimum = minimum;
            return true;
        }))
            return false;
        skip_json_space(required);
        if (*required == '}')
            return true;
    } while (*required++ == ',');
    return false;
}

inline bool parse_package_requirements(const char* json_text, DiscoveredPlugin& out) {
    bool unique = true;
    const char* version = find_json_member(json_text, "version", &unique);
    if (!unique)
        return false;
    char text[18];
    if (version && read_json_ascii_string(version, text, sizeof(text)))
        out.package_version = parse_mod_package_version(text);

    const char* floors = find_json_member(json_text, "requires_versions", &unique);
    if (!unique)
        return false;
    const char* provided = find_json_member(json_text, "provides_services", &unique);
    if (!unique)
        return false;
    const char* required = find_json_member(json_text, "requires_services", &unique);
    if (!unique)
        return false;
    if (!floors && !provided && !required)
        return true;
    const char* schema = find_json_member(json_text, "schema", &unique);
    if (!unique || !schema || schema[0] != '2' || !is_json_delim(schema[1]))
        return false;
    const char* requires_value = find_json_member(json_text, "requires", &unique);
    if (!unique || (requires_value && !normalize_versioned_requires(requires_value, out)))
        return false;
    return parse_package_version_floors(floors, out)
        && parse_provided_services(provided, out)
        && parse_required_services(required, out);
}

/* Parse a discovered plugin's mod.json into `out`. Returns false if not a native plugin
 * (e.g. shader pack with no plugin.dll) or if manifest fields are invalid/truncated. */
inline bool parse_plugin_manifest(
    const char* json_text,
    const char* dir_id,
    DiscoveredPlugin& out,
    PluginRoot root = PluginRoot::Mods
) {
    if (!json_text || !dir_id || !is_safe_segment(dir_id))
        return false;
    const char* plugin_obj = find_json_member(json_text, "plugin");
    if (!plugin_obj || *plugin_obj != '{')
        return false;
    char dll_rel[128];
    if (!extract_json_string_in(plugin_obj, "dll", dll_rel, sizeof(dll_rel)) || !is_safe_segment(dll_rel))
        return false;

    for (size_t i = 0; i < sizeof(out); ++i)
        reinterpret_cast<uint8_t*>(&out)[i] = 0u;

    cstr_copy(out.id, sizeof(out.id), dir_id);
    if (!extract_json_string_in(json_text, "name", out.name, sizeof(out.name)) || !out.name[0])
        cstr_copy(out.name, sizeof(out.name), dir_id);
    cstr_copy(out.dll_rel, sizeof(out.dll_rel), dll_rel);
    extract_json_string_in(json_text, "steam_build_id", out.req_build, sizeof(out.req_build));
    extract_json_string_in(json_text, "stock_exe_sha256", out.req_sha, sizeof(out.req_sha));
    extract_json_array_raw_in(json_text, "supported_exe_sha256", out.supported_shas, sizeof(out.supported_shas));
    bool allow_unk = false;
    if (extract_json_bool_in(json_text, "allow_unknown_build", allow_unk))
        out.allow_unknown_build = allow_unk;
    extract_json_array_raw_in(json_text, "conflicts", out.conflicts, sizeof(out.conflicts));
    extract_json_array_raw_in(json_text, "requires", out.requires_list, sizeof(out.requires_list));
    if (!parse_package_requirements(json_text, out))
        return false;
    extract_json_array_raw_in(json_text, "recommended", out.recommended_list, sizeof(out.recommended_list));
    char after_list[256]{};
    if (extract_json_array_raw_in(json_text, "after", after_list, sizeof(after_list)) && after_list[0]) {
        if (out.recommended_list[0])
            cstr_append(out.recommended_list, sizeof(out.recommended_list), ",");
        cstr_append(out.recommended_list, sizeof(out.recommended_list), after_list);
    }
    json_string_array_to_csv(out.requires_list, out.requires_csv, sizeof(out.requires_csv));
    json_string_array_to_csv(out.conflicts, out.conflicts_csv, sizeof(out.conflicts_csv));
    extract_required_providers_csv(json_text, out.required_providers_csv, sizeof(out.required_providers_csv));

    out.mp_scope = MultiplayerScope::Unknown;
    out.mp_note[0] = '\0';
    const char* mp_val = find_json_member(json_text, "multiplayer");
    if (mp_val) {
        char scope_buf[32]{};
        if (*mp_val == '"') {
            if (extract_json_string_in(json_text, "multiplayer", scope_buf, sizeof(scope_buf)))
                out.mp_scope = parse_multiplayer_scope(scope_buf);
        } else if (*mp_val == '{') {
            if (extract_json_string_in(mp_val, "scope", scope_buf, sizeof(scope_buf)))
                out.mp_scope = parse_multiplayer_scope(scope_buf);
            extract_json_string_trunc_in(mp_val, "note", out.mp_note, sizeof(out.mp_note));
        }
    }

    int32_t prio = 50;
    if (!extract_json_int32_in(plugin_obj, "priority", prio))
        prio = 50;
    out.priority = prio;
    out.root = root;
    out.enabled = true;
    out.runtime_active = false;
    out.skip_reason = SkipReason::None;
    return true;
}

/* Add a discovered plugin to `mods[0..count-1]`, deduplicating by id (case-insensitively).
 * Entries from PluginRoot::DtMods always win over PluginRoot::Mods regardless of scan order. */
inline PluginAddResult add_discovered_plugin(
    DiscoveredPlugin* mods,
    size_t& count,
    const DiscoveredPlugin& candidate,
    size_t capacity = kMaxMods
) {
    if (!mods || !candidate.id[0])
        return PluginAddResult::SkippedDuplicate;
    for (size_t i = 0; i < count; ++i) {
        if (cstr_eq_ci(mods[i].id, candidate.id)) {
            if (candidate.root == PluginRoot::DtMods && mods[i].root != PluginRoot::DtMods) {
                mods[i] = candidate;
                return PluginAddResult::ReplacedByHigherPrecedence;
            }
            return PluginAddResult::SkippedDuplicate;
        }
    }
    if (count >= capacity)
        return PluginAddResult::CapacityReached;
    mods[count++] = candidate;
    return PluginAddResult::Added;
}

inline bool format_plugin_mod_dir(
    const char* game_dir,
    const DiscoveredPlugin& plugin,
    char* out,
    size_t cap
) {
    if (!game_dir || !out || !cap || !is_safe_segment(plugin.id))
        return false;
    out[0] = '\0';
    return cstr_append(out, cap, game_dir)
        && cstr_append(out, cap, "\\")
        && cstr_append(out, cap, plugin_root_dirname(plugin.root))
        && cstr_append(out, cap, "\\")
        && cstr_append(out, cap, plugin.id);
}

inline bool format_plugin_dll_path(
    const char* mod_dir,
    const DiscoveredPlugin& plugin,
    char* out,
    size_t cap
) {
    if (!mod_dir || !mod_dir[0] || !out || !cap || !is_safe_segment(plugin.dll_rel))
        return false;
    out[0] = '\0';
    return cstr_append(out, cap, mod_dir)
        && cstr_append(out, cap, "\\")
        && cstr_append(out, cap, plugin.dll_rel);
}

inline const char* resolve_known_build_id(const char* exe_sha256) {
    if (!exe_sha256 || !exe_sha256[0])
        return "unknown";
    if (cstr_eq(exe_sha256, kStockBuild27700264Sha))
        return "27700264";
    if (cstr_eq(exe_sha256, kStockBuild27634278Sha))
        return "27634278";
    if (cstr_eq(exe_sha256, kStockBuild27601761Sha))
        return "27601761";
    if (cstr_eq(exe_sha256, kStockBuild27535554Sha))
        return "27535554";
    if (cstr_eq(exe_sha256, kStockBuild27489676Sha))
        return "27489676";
    if (cstr_eq(exe_sha256, kStockBuild27427751Sha))
        return "27427751";
    if (cstr_eq(exe_sha256, kStockBuild27397682Sha))
        return "27397682";
    if (cstr_eq(exe_sha256, kStockBuild27366926Sha))
        return "27366926";
    if (cstr_eq(exe_sha256, kStockBuild27314317Sha))
        return "27314317";
    if (cstr_eq(exe_sha256, kStockBuild27290801Sha))
        return "27290801";
    if (cstr_eq(exe_sha256, kStockBuild27267753Sha))
        return "27267753";
    if (cstr_eq(exe_sha256, kStockBuild27184849Sha))
        return "27184849";
    if (cstr_eq(exe_sha256, kStockBuild27140130Sha))
        return "27140130";
    return "unknown";
}

template <typename Table>
inline uint32_t translate_ui_render_call(
    const Table* source, const Table* current, uint32_t site, uint32_t target,
    uint32_t* out_site, uint32_t* out_target
) {
    if (out_site) *out_site = 0;
    if (out_target) *out_target = 0;
    if (!out_site || !out_target || out_site == out_target || !site || !target)
        return DT_MOD_ERR_INVALID_ARG;
    if (!source || !current || !current->stock_render)
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    if (source->stock_render != target) return DT_MOD_ERR_BYTES_MISMATCH;

    // Render sites are indexed by screen in every verified UI profile.
    size_t role = 4;
    for (size_t i = 0; i < 4; ++i) {
        if (source->render_sites[i] != site) continue;
        if (role != 4) return DT_MOD_ERR_CONFLICT;
        role = i;
    }
    if (role == 4 || !current->render_sites[role]) return DT_MOD_ERR_BYTES_MISMATCH;
    for (size_t i = 0; i < 4; ++i)
        if (i != role && current->render_sites[i] == current->render_sites[role])
            return DT_MOD_ERR_CONFLICT;
    *out_site = current->render_sites[role];
    *out_target = current->stock_render;
    return DT_MOD_OK;
}

inline bool is_known_build_id(const char* build_id) {
    return build_id != nullptr
        && (cstr_eq(build_id, "27700264") || cstr_eq(build_id, "27634278") || cstr_eq(build_id, "27601761") || cstr_eq(build_id, "27535554") || cstr_eq(build_id, "27489676") || cstr_eq(build_id, "27427751") || cstr_eq(build_id, "27397682") || cstr_eq(build_id, "27366926") || cstr_eq(build_id, "27314317") || cstr_eq(build_id, "27290801")
            || cstr_eq(build_id, "27267753")
            || cstr_eq(build_id, "27184849")
            || cstr_eq(build_id, "27140130"));
}

/* The newer title screen also has a stock Mods button for official packages. */
inline const char* title_mods_button_label(const char* build_id) {
    return (build_id && (cstr_eq(build_id, "27700264") || cstr_eq(build_id, "27634278") || cstr_eq(build_id, "27601761") || cstr_eq(build_id, "27535554") || cstr_eq(build_id, "27489676") || cstr_eq(build_id, "27427751") || cstr_eq(build_id, "27397682") || cstr_eq(build_id, "27366926") || cstr_eq(build_id, "27314317") || cstr_eq(build_id, "27290801") || cstr_eq(build_id, "27267753")))
        ? "UNIVERSAL MODS" : "MODS";
}

/* Classify the 3-byte instruction immediately preceding the Settings -> Graphics tail call
 * (`movl %eax, disp8(%rsi)` = `89 46 ??` vs `movl %eax, disp8(%rbx)` = `89 43 ??`).
 * Fails closed on any other register allocation so unknown future builds never pass a bogus settings_ptr. */
inline bool detect_graphics_settings_reg(const uint8_t prev3[3], bool& out_use_rbx) {
    out_use_rbx = false;
    if (!prev3 || prev3[0] != 0x89u)
        return false;
    if (prev3[1] == 0x46u) {
        out_use_rbx = false;
        return true;
    }
    if (prev3[1] == 0x43u) {
        out_use_rbx = true;
        return true;
    }
    return false;
}

// Match released DLL bytes, since package versions can be reused across builds.
struct AvatarCrashDll {
    uint32_t size;
    const char* sha256;
};

constexpr uint32_t kHeldPickerSize = 23552u;
constexpr char kHeldPickerSha[] = "128e5c0169e4b060379019e261c6a6d71fcde27eb198793d0422e4011c4aab06";

constexpr AvatarCrashDll kAvatarCrashDlls[] = {
    {193024u, "688c468b77ece96456433a44855b62feda194f1ef841e44f23464c12ed6cc1e3"},
    {193536u, "be322ae8b4e32b85fc98554d36e0db92c202d2f42bc7f9e442fd2c2b743f0561"},
    {367616u, "cd0d5832a2babace5d34cdde4f7975cefad6f037b599be389d5c829249204579"},
    {368128u, "73382757ab00c9ab08ad8f260302fa7b3f118e1a3251138ebcc85d285eba6ebe"},
    {369152u, "9941276e87f0c37c714e5eb136e2a694a2771614cacc76e8bfb3b86610941360"},
    {915968u, "cd78d252b53a0135e551549e36708f42bf67d08cadec806bdd8687ddac7656f0"},
    {916992u, "14366a6d97633a100969c22a64e32f99543fb939184ec3b237222747aa46e48a"},
    {934912u, "eb1012580ff2d3dfe549138b79345b858236ca8ebfaf88115b2773f9d2b3f783"},
    {967680u, "7ea69ca235ed854b64ff1358b3bfbb7a2804ddecbaff75ee1f2efccb4e3bd830"},
};

inline bool uses_expanded_avatar(const char* exe_sha) {
    return exe_sha && (cstr_eq(exe_sha, kStockBuild27700264Sha) || cstr_eq(exe_sha, kStockBuild27634278Sha) || cstr_eq(exe_sha, kStockBuild27601761Sha) || cstr_eq(exe_sha, kStockBuild27535554Sha) || cstr_eq(exe_sha, kStockBuild27489676Sha) || cstr_eq(exe_sha, kStockBuild27427751Sha) || cstr_eq(exe_sha, kStockBuild27397682Sha) || cstr_eq(exe_sha, kStockBuild27366926Sha) || cstr_eq(exe_sha, kStockBuild27314317Sha) || cstr_eq(exe_sha, kStockBuild27290801Sha) || cstr_eq(exe_sha, kStockBuild27267753Sha));
}

inline const char* avatar_crash_digest(uint32_t size) {
    for (const auto& entry : kAvatarCrashDlls) {
        if (entry.size == size) return entry.sha256;
    }
    return nullptr;
}

inline bool plugin_supports_exe(const DiscoveredPlugin& p, const char* exe_sha256) {
    if (!exe_sha256 || !exe_sha256[0])
        return p.allow_unknown_build;
    if (!p.req_sha[0] && !p.supported_shas[0])
        return true;
    if (p.req_sha[0] && cstr_eq(p.req_sha, exe_sha256))
        return true;
    if (p.supported_shas[0] && json_array_contains_string(p.supported_shas, exe_sha256))
        return true;
    return p.allow_unknown_build;
}

inline bool conflicts_with(const DiscoveredPlugin& plugin, const char* id) {
    return json_array_contains_string(plugin.conflicts, id);
}

inline bool plugins_conflict(const DiscoveredPlugin& a, const DiscoveredPlugin& b) {
    return conflicts_with(a, b.id) || conflicts_with(b, a.id);
}

inline uint64_t required_package_version(const DiscoveredPlugin& plugin, const char* id) {
    for (size_t i = 0; i < plugin.requires_version_count; ++i) {
        if (cstr_eq(plugin.requires_versions[i].id, id))
            return plugin.requires_versions[i].minimum;
    }
    return 0;
}

inline uint32_t provided_service_version(const DiscoveredPlugin* provider, const char* name) {
    if (provider) {
        for (size_t i = 0; i < provider->provided_service_count; ++i) {
            if (cstr_eq(provider->provided_services[i].name, name))
                return provider->provided_services[i].version;
        }
    }
    return 0;
}

inline const RequiredService* missing_service_declaration(
    const DiscoveredPlugin& plugin, const char* id, const DiscoveredPlugin* provider
) {
    for (size_t i = 0; i < plugin.required_service_count; ++i) {
        const auto& service = plugin.required_services[i];
        if (cstr_eq(service.provider, id) && provided_service_version(provider, service.name) < service.minimum)
            return &service;
    }
    return nullptr;
}

inline bool meets_static_dependency(const DiscoveredPlugin& plugin, const DiscoveredPlugin& provider) {
    return provider.package_version >= required_package_version(plugin, provider.id)
        && !missing_service_declaration(plugin, provider.id, &provider);
}

inline void append_package_version(char* out, size_t cap, uint64_t version) {
    if (!version) {
        cstr_append(out, cap, "unknown version");
        return;
    }
    --version;
    cstr_append_u32(out, cap, static_cast<uint32_t>(version >> 32u));
    cstr_append(out, cap, ".");
    cstr_append_u32(out, cap, static_cast<uint32_t>((version >> 16u) & 0xffffu));
    cstr_append(out, cap, ".");
    cstr_append_u32(out, cap, static_cast<uint32_t>(version & 0xffffu));
}

inline void append_requirement_version(
    char* out, size_t cap, const DiscoveredPlugin& plugin, const char* id, const DiscoveredPlugin* provider
) {
    const uint64_t minimum = required_package_version(plugin, id);
    if (!cap || !minimum)
        return;
    cstr_append(out, cap, " >= ");
    append_package_version(out, cap, minimum);
    if (provider && provider->package_version < minimum) {
        cstr_append(out, cap, " (installed: ");
        append_package_version(out, cap, provider->package_version);
        cstr_append(out, cap, ")");
    }
}

inline void append_requirement_constraints(
    char* out, size_t cap, const DiscoveredPlugin& plugin, const char* id, const DiscoveredPlugin* provider
) {
    append_requirement_version(out, cap, plugin, id, provider);
    const RequiredService* service = missing_service_declaration(plugin, id, provider);
    if (!cap || !service)
        return;
    cstr_append(out, cap, " service ");
    cstr_append(out, cap, service->name);
    cstr_append(out, cap, " >= ");
    cstr_append_u32(out, cap, service->minimum);
    if (provider) {
        const uint32_t advertised = provided_service_version(provider, service->name);
        if (advertised) {
            cstr_append(out, cap, " (advertised: ");
            cstr_append_u32(out, cap, advertised);
            cstr_append(out, cap, ")");
        } else {
            cstr_append(out, cap, " (not advertised)");
        }
    }
}

/* Require enabled providers for all hard dependencies, including declared version and service floors.
 * Rejects malformed or oversized (>63 byte) dependency tokens fail-closed. */
inline bool requires_satisfied_against(
    const DiscoveredPlugin& plugin,
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* flags,
    char* missing_out,
    size_t missing_cap
) {
    if (missing_out && missing_cap)
        missing_out[0] = '\0';
    const char* cursor = plugin.requires_list;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (*cursor != '"')
            return false;
        const size_t len = static_cast<size_t>(cursor - start);
        ++cursor;
        if (len == 0 || len >= 64) {
            if (missing_out && missing_cap)
                cstr_copy(missing_out, missing_cap, "<invalid>");
            return false;
        }
        char dep[64];
        for (size_t b = 0; b < len; ++b)
            dep[b] = start[b];
        dep[len] = '\0';
        bool found = false;
        for (size_t k = 0; k < count; ++k) {
            const bool is_on = flags ? (flags[k] != 0) : mods[k].enabled;
            if (is_on && cstr_eq(mods[k].id, dep) && meets_static_dependency(plugin, mods[k])) {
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
    return true;
}

inline void append_plugin_label(char* dst, size_t cap, const DiscoveredPlugin& mod) {
    if (mod.name[0] && !cstr_eq(mod.name, mod.id)) {
        cstr_append(dst, cap, mod.name);
        cstr_append(dst, cap, " (");
        cstr_append(dst, cap, mod.id);
        cstr_append(dst, cap, ")");
    } else {
        cstr_append(dst, cap, mod.id);
    }
}

/* Extended choice validation that formats a player-readable named conflict/requirement message
 * into `detail_out` (for DtHostApi::save_mod_choices_ex). */
inline uint32_t validate_mod_choices_ex(
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* enabled,
    char* detail_out = nullptr,
    size_t detail_cap = 0
) {
    if (detail_out && detail_cap)
        detail_out[0] = '\0';
    for (size_t i = 0; i < count; ++i) {
        if (!enabled[i])
            continue;
        for (size_t j = 0; j < i; ++j) {
            if (enabled[j] && plugins_conflict(mods[i], mods[j])) {
                if (detail_out && detail_cap) {
                    append_plugin_label(detail_out, detail_cap, mods[i]);
                    cstr_append(detail_out, detail_cap, " conflicts with ");
                    append_plugin_label(detail_out, detail_cap, mods[j]);
                    cstr_append(detail_out, detail_cap, ".");
                }
                return DT_MOD_ERR_CONFLICT;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (!enabled[i])
            continue;
        char missing[64]{};
        if (!requires_satisfied_against(mods[i], mods, count, enabled, missing, sizeof(missing))) {
            if (detail_out && detail_cap) {
                append_plugin_label(detail_out, detail_cap, mods[i]);
                cstr_append(detail_out, detail_cap, " requires ");
                const DiscoveredPlugin* installed = nullptr;
                for (size_t k = 0; k < count; ++k) {
                    if (cstr_eq(mods[k].id, missing)) {
                        append_plugin_label(detail_out, detail_cap, mods[k]);
                        installed = &mods[k];
                        break;
                    }
                }
                if (!installed)
                    cstr_append(detail_out, detail_cap, missing[0] ? missing : "<unknown>");
                append_requirement_constraints(detail_out, detail_cap, mods[i], missing, installed);
                cstr_append(detail_out, detail_cap, ".");
            }
            return DT_MOD_ERR_MISSING_REQUIREMENT;
        }
    }
    return DT_MOD_OK;
}

/* Validate a checkbox selection array (`enabled[0..count-1]`).
 * Returns DT_MOD_OK, DT_MOD_ERR_CONFLICT, or DT_MOD_ERR_MISSING_REQUIREMENT. */
inline uint32_t validate_mod_choices(
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* enabled,
    char* detail_out = nullptr,
    size_t detail_cap = 0
) {
    if (detail_out && detail_cap)
        detail_out[0] = '\0';
    for (size_t i = 0; i < count; ++i) {
        if (!enabled[i])
            continue;
        for (size_t j = 0; j < i; ++j) {
            if (enabled[j] && plugins_conflict(mods[i], mods[j])) {
                if (detail_out && detail_cap)
                    cstr_copy(detail_out, detail_cap, mods[j].id);
                return DT_MOD_ERR_CONFLICT;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (!enabled[i])
            continue;
        if (!requires_satisfied_against(mods[i], mods, count, enabled, detail_out, detail_cap))
            return DT_MOD_ERR_MISSING_REQUIREMENT;
    }
    return DT_MOD_OK;
}

inline bool is_safe_chainload_dll(const char* s) {
    if (!is_safe_segment(s))
        return false;
    const size_t n = cstr_len(s);
    if (n < 5u || n >= kMaxChainloadName)
        return false;
    if (!cstr_eq_ci(s + (n - 4u), ".dll"))
        return false;
    // Refuse self-chainloading version.dll to prevent infinite recursion.
    if (cstr_eq_ci(s, "version.dll"))
        return false;
    return true;
}

inline char chainload_ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

/* Standalone Runtime-Only drop-in naming convention: `dt_chainload_<stem>.dll`
 * (requires a non-empty stem after `dt_chainload_` and strict segment safety). */
inline bool is_auto_chainload_filename(const char* s) {
    if (!is_safe_chainload_dll(s))
        return false;
    constexpr char kPrefix[] = "dt_chainload_";
    constexpr size_t kPrefixLen = sizeof(kPrefix) - 1u;
    const size_t n = cstr_len(s);
    if (n <= kPrefixLen + 4u)
        return false;
    for (size_t i = 0; i < kPrefixLen; ++i) {
        if (chainload_ascii_lower(s[i]) != kPrefix[i])
            return false;
    }
    return true;
}

inline int cstr_cmp_ci(const char* a, const char* b) {
    if (!a)
        a = "";
    if (!b)
        b = "";
    while (*a && *b) {
        const unsigned char ca = static_cast<unsigned char>(chainload_ascii_lower(*a));
        const unsigned char cb = static_cast<unsigned char>(chainload_ascii_lower(*b));
        if (ca != cb)
            return static_cast<int>(ca) - static_cast<int>(cb);
        ++a;
        ++b;
    }
    return static_cast<int>(static_cast<unsigned char>(chainload_ascii_lower(*a)))
        - static_cast<int>(static_cast<unsigned char>(chainload_ascii_lower(*b)));
}

constexpr char kOwnHostSignature[] = "Dirt Town Native Mod Loader runtime host";
constexpr size_t kOwnHostSignatureLen = sizeof(kOwnHostSignature) - 1u;

constexpr bool own_host_signature_first_byte_unique() {
    for (size_t i = 1u; i < kOwnHostSignatureLen; ++i) {
        if (kOwnHostSignature[i] == kOwnHostSignature[0])
            return false;
    }
    return kOwnHostSignatureLen > 0u;
}
static_assert(own_host_signature_first_byte_unique(), "OwnHostSignatureMatcher requires unique leading byte");

/* O(N), O(1)-state streaming matcher for Dirt Town Native Mod Loader's own runtime host binary.
 * Used across chunked ReadFile buffers so a duplicate/older copy of version.dll can never be
 * chainloaded or bootstrapped twice in the same process. */
struct OwnHostSignatureMatcher {
    size_t progress = 0u;
    bool matched = false;

    void feed(const uint8_t* data, size_t len) {
        if (matched || !data || len == 0u)
            return;
        for (size_t i = 0u; i < len; ++i) {
            const uint8_t b = data[i];
            if (b == static_cast<uint8_t>(kOwnHostSignature[progress])) {
                ++progress;
                if (progress == kOwnHostSignatureLen) {
                    matched = true;
                    return;
                }
            } else {
                progress = (b == static_cast<uint8_t>(kOwnHostSignature[0])) ? 1u : 0u;
            }
        }
    }
};

inline bool format_host_instance_event_name(uint32_t pid, char16_t* out, size_t cap) {
    constexpr char kPrefix[] = "Local\\DirtTownNativeModLoaderHost_";
    constexpr size_t kPrefixLen = sizeof(kPrefix) - 1u;
    constexpr char kHex[] = "0123456789abcdef";
    if (!out || cap < kPrefixLen + 8u + 1u) {
        if (out && cap > 0u)
            out[0] = 0;
        return false;
    }
    for (size_t i = 0u; i < kPrefixLen; ++i)
        out[i] = static_cast<char16_t>(static_cast<uint8_t>(kPrefix[i]));
    for (size_t i = 0u; i < 8u; ++i) {
        const uint32_t nib = (pid >> ((7u - i) * 4u)) & 0xFu;
        out[kPrefixLen + i] = static_cast<char16_t>(static_cast<uint8_t>(kHex[nib]));
    }
    out[kPrefixLen + 8u] = 0;
    return true;
}

/* Validate and normalize a safe relative subdirectory under <game_dir> for opt-in
 * per-DLL IAT `mods/` virtualization (e.g. "dt_loader_mods/componentopierce").
 * Rejects empty/oversized strings, drive letters, leading/trailing slashes, `.` / `..`,
 * >4 segments, reserved Windows device names, 15+ digit IDs, and reserved roots
 * (`mods`, `dt_mods`, `dt_overlays`). Outputs POSIX `/`-separated relative path. */
inline bool is_windows_reserved_stem_ci(const char* seg, size_t len) {
    if (!seg || len == 0u)
        return true;
    size_t stem = len;
    for (size_t i = 0u; i < len; ++i) {
        if (seg[i] == '.') {
            stem = i;
            break;
        }
    }
    if (stem == 0u)
        return true;
    char low[8]{};
    if (stem >= sizeof(low))
        return false;
    for (size_t i = 0u; i < stem; ++i)
        low[i] = chainload_ascii_lower(seg[i]);
    low[stem] = '\0';
    if (cstr_eq(low, "con") || cstr_eq(low, "prn") || cstr_eq(low, "aux") || cstr_eq(low, "nul"))
        return true;
    if (stem == 4u && (low[3] >= '1' && low[3] <= '9')) {
        if ((low[0] == 'c' && low[1] == 'o' && low[2] == 'm')
            || (low[0] == 'l' && low[1] == 'p' && low[2] == 't'))
            return true;
    }
    return false;
}

inline bool normalize_isolated_mods_dir(const char* raw, char* out, size_t out_cap) {
    if (!raw || !raw[0] || !out || out_cap < 2u)
        return false;
    out[0] = '\0';
    size_t out_len = 0u;
    size_t seg_count = 0u;
    size_t digits_run = 0u;
    size_t i = 0u;
    char first_seg[32]{};
    size_t first_seg_len = 0u;

    while (raw[i]) {
        if (raw[i] == '/' || raw[i] == '\\')
            return false; // Reject leading or consecutive slashes.
        const size_t seg_start = i;
        while (raw[i] && raw[i] != '/' && raw[i] != '\\') {
            const char c = raw[i];
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
            if (!ok)
                return false;
            if (c >= '0' && c <= '9') {
                ++digits_run;
                if (digits_run >= 15u)
                    return false;
            } else {
                digits_run = 0u;
            }
            ++i;
        }
        const size_t seg_len = i - seg_start;
        if (seg_len == 0u || seg_len > 63u)
            return false;
        if (raw[seg_start] == '.' || raw[seg_start + seg_len - 1u] == '.')
            return false;
        if (is_windows_reserved_stem_ci(raw + seg_start, seg_len))
            return false;
        ++seg_count;
        if (seg_count > 4u)
            return false;
        if (seg_count == 1u) {
            if (seg_len < sizeof(first_seg)) {
                for (size_t k = 0u; k < seg_len; ++k)
                    first_seg[k] = chainload_ascii_lower(raw[seg_start + k]);
                first_seg[seg_len] = '\0';
                first_seg_len = seg_len;
            }
        }
        const size_t need = (seg_count > 1u ? 1u : 0u) + seg_len;
        if (out_len + need >= out_cap || out_len + need >= kMaxIsolatedModsDir)
            return false;
        if (seg_count > 1u)
            out[out_len++] = '/';
        for (size_t k = 0u; k < seg_len; ++k)
            out[out_len++] = raw[seg_start + k];
        if (raw[i] == '/' || raw[i] == '\\') {
            ++i;
            if (!raw[i])
                return false; // Reject trailing slash.
        }
    }
    if (seg_count == 0u)
        return false;
    out[out_len] = '\0';
    // Never redirect into `mods` (would recurse/no-op) or loader-reserved roots.
    if (first_seg_len > 0u
        && (cstr_eq(first_seg, "mods") || cstr_eq(first_seg, "dt_mods") || cstr_eq(first_seg, "dt_overlays"))) {
        out[0] = '\0';
        return false;
    }
    return true;
}

inline bool is_safe_isolated_mods_dir(const char* raw) {
    char tmp[kMaxIsolatedModsDir]{};
    return normalize_isolated_mods_dir(raw, tmp, sizeof(tmp));
}

struct ChainloadList {
    char names[kMaxChainloads][kMaxChainloadName];
    size_t count;
    char disabled_names[kMaxChainloadInventory][kMaxChainloadName];
    size_t disabled_count;
    char isolated_dlls[kMaxChainloads][kMaxChainloadName];
    char isolated_dirs[kMaxChainloads][kMaxIsolatedModsDir];
    size_t isolated_count;
    bool auto_discover;

    void reset() {
        count = 0u;
        disabled_count = 0u;
        isolated_count = 0u;
        auto_discover = true;
    }

    bool set_isolated_mods_dir(const char* dll_name, const char* rel_dir) {
        if (!is_safe_chainload_dll(dll_name))
            return false;
        char norm[kMaxIsolatedModsDir]{};
        if (!normalize_isolated_mods_dir(rel_dir, norm, sizeof(norm)))
            return false;
        for (size_t i = 0u; i < isolated_count; ++i) {
            if (cstr_eq_ci(isolated_dlls[i], dll_name)) {
                cstr_copy(isolated_dirs[i], sizeof(isolated_dirs[i]), norm);
                return true;
            }
        }
        if (isolated_count >= kMaxChainloads)
            return false;
        cstr_copy(isolated_dlls[isolated_count], sizeof(isolated_dlls[isolated_count]), dll_name);
        cstr_copy(isolated_dirs[isolated_count], sizeof(isolated_dirs[isolated_count]), norm);
        ++isolated_count;
        return true;
    }

    const char* find_isolated_mods_dir(const char* dll_name) const {
        if (!dll_name || !dll_name[0])
            return nullptr;
        for (size_t i = 0u; i < isolated_count; ++i) {
            if (cstr_eq_ci(isolated_dlls[i], dll_name))
                return isolated_dirs[i];
        }
        return nullptr;
    }

    bool is_disabled(const char* name) const {
        if (!name || !name[0])
            return false;
        for (size_t i = 0; i < disabled_count; ++i) {
            if (cstr_eq_ci(disabled_names[i], name))
                return true;
        }
        return false;
    }

    bool add(const char* name) {
        if (!is_safe_chainload_dll(name))
            return false;
        // Clear any prior explicit disable for this filename.
        for (size_t i = 0; i < disabled_count; ++i) {
            if (cstr_eq_ci(disabled_names[i], name)) {
                for (size_t j = i + 1; j < disabled_count; ++j)
                    cstr_copy(disabled_names[j - 1], sizeof(disabled_names[j - 1]), disabled_names[j]);
                --disabled_count;
                disabled_names[disabled_count][0] = '\0';
                break;
            }
        }
        for (size_t i = 0; i < count; ++i) {
            if (cstr_eq_ci(names[i], name))
                return true;
        }
        if (count >= kMaxChainloads)
            return false;
        cstr_copy(names[count], sizeof(names[count]), name);
        ++count;
        return true;
    }

    void remove(const char* name) {
        if (!name || !name[0])
            return;
        for (size_t i = 0; i < count; ++i) {
            if (cstr_eq_ci(names[i], name)) {
                for (size_t j = i + 1; j < count; ++j)
                    cstr_copy(names[j - 1], sizeof(names[j - 1]), names[j]);
                --count;
                names[count][0] = '\0';
                return;
            }
        }
    }

    bool add_disabled(const char* name) {
        remove(name);
        if (!is_safe_chainload_dll(name))
            return false;
        if (is_disabled(name))
            return true;
        if (disabled_count >= kMaxChainloadInventory)
            return false;
        cstr_copy(disabled_names[disabled_count], sizeof(disabled_names[disabled_count]), name);
        ++disabled_count;
        return true;
    }

    bool add_auto_discovered(const char* name) {
        if (!auto_discover || !is_auto_chainload_filename(name) || is_disabled(name))
            return false;
        return add(name);
    }
};

/* Suppress forwarded ModLoaderApi ONLY on the bootstrap thread while LoadLibraryExW
 * loads a native mod.json plugin, so dual-ABI plugins bind via dt_mod_init while
 * third-party loader worker threads still receive the real forwarded ModLoaderApi. */
inline bool should_forward_mod_loader_api(uint32_t native_load_tid, uint32_t caller_tid) {
    return native_load_tid == 0u || native_load_tid != caller_tid;
}

/* Committed executable page check (rejects PAGE_GUARD / non-exec pages). */
inline bool is_exec_mem_protect(uint32_t protect) {
    if (protect & 0x100u) // PAGE_GUARD
        return false;
    const uint32_t base = protect & 0xFFu;
    return base == 0x10u || base == 0x20u || base == 0x40u || base == 0x80u;
}

/* Map an in-image RVA to its on-disk PE file offset using the mapped PE section headers. */
inline bool rva_to_pe_file_offset(const uint8_t* pe_image, size_t image_size, uint32_t rva, uint32_t& out_file_off) {
    out_file_off = 0u;
    if (!pe_image || image_size < 0x200u || rva >= image_size)
        return false;
    if (pe_image[0] != 'M' || pe_image[1] != 'Z')
        return false;
    uint32_t pe_off = 0u;
    for (int i = 0; i < 4; ++i)
        pe_off |= static_cast<uint32_t>(pe_image[0x3C + i]) << (i * 8);
    if (pe_off + 24u > image_size || pe_image[pe_off] != 'P' || pe_image[pe_off + 1] != 'E')
        return false;
    const uint16_t num_sections = static_cast<uint16_t>(
        static_cast<uint16_t>(pe_image[pe_off + 6u])
        | (static_cast<uint16_t>(pe_image[pe_off + 7u]) << 8)
    );
    const uint16_t opt_size = static_cast<uint16_t>(
        static_cast<uint16_t>(pe_image[pe_off + 20u])
        | (static_cast<uint16_t>(pe_image[pe_off + 21u]) << 8)
    );
    const size_t sec_table = static_cast<size_t>(pe_off) + 24u + opt_size;
    if (sec_table + static_cast<size_t>(num_sections) * 40u > image_size)
        return false;
    for (uint16_t i = 0; i < num_sections; ++i) {
        const uint8_t* sh = pe_image + sec_table + static_cast<size_t>(i) * 40u;
        uint32_t vsize = 0u, vaddr = 0u, raw_size = 0u, raw_ptr = 0u;
        for (int b = 0; b < 4; ++b) {
            vsize |= static_cast<uint32_t>(sh[8 + b]) << (b * 8);
            vaddr |= static_cast<uint32_t>(sh[12 + b]) << (b * 8);
            raw_size |= static_cast<uint32_t>(sh[16 + b]) << (b * 8);
            raw_ptr |= static_cast<uint32_t>(sh[20 + b]) << (b * 8);
        }
        const uint32_t span = (vsize < raw_size) ? vsize : raw_size;
        if (rva >= vaddr && rva - vaddr < span) {
            out_file_off = raw_ptr + (rva - vaddr);
            return true;
        }
    }
    return false;
}

/* Verify that 5 bytes read from the verified stock PE on disk are `opcode rel32` targeting expected_target_rva. */
inline bool pe_disk_bytes_match_call_target(
    const uint8_t disk_bytes[5],
    uint32_t call_rva,
    uint8_t expected_opcode,
    uint32_t expected_target_rva
) {
    if (!disk_bytes || (expected_opcode != 0xE8u && expected_opcode != 0xE9u))
        return false;
    if (disk_bytes[0] != expected_opcode)
        return false;
    uint32_t rel_u = 0u;
    for (int i = 0; i < 4; ++i)
        rel_u |= static_cast<uint32_t>(disk_bytes[1 + i]) << (i * 8);
    const int32_t rel = static_cast<int32_t>(rel_u);
    const int64_t target = static_cast<int64_t>(call_rva) + 5 + static_cast<int64_t>(rel);
    return target == static_cast<int64_t>(expected_target_rva);
}

enum class ExternalCallDecision : uint8_t {
    HookStock = 0,
    HookChainExternal = 1,
    Reject = 2,
};

inline ExternalCallDecision decide_external_call_hook(
    bool matches_stock_live,
    bool pre_chainload_loaded,
    bool known_build,
    bool disk_target_matches,
    bool live_target_exec,
    bool in_own_slab
) {
    if (matches_stock_live)
        return ExternalCallDecision::HookStock;
    if (pre_chainload_loaded && known_build && disk_target_matches && live_target_exec && !in_own_slab)
        return ExternalCallDecision::HookChainExternal;
    return ExternalCallDecision::Reject;
}

/* Preserve ecke101 dirttown-vr.dll finalizeUi caller-address verification (0x7CB05A == site 1). */
inline bool should_hook_mod_settings_render_site(bool ecke101_vr_loaded, size_t site_index) {
    return !(ecke101_vr_loaded && site_index == 1u);
}

/* Pure chainload symbol lookup shared by version.dll dynamic forwarders and native unit tests.
 * Uses stored handles when available and falls back to `fallback_get_module` only while an
 * entry is still Pending (e.g. worker threads querying during LoadLibraryExW), rejecting
 * `self_module` and `self_fn` to eliminate any possibility of self-recursion. */
template <typename LoadStateFn, typename LoadHandleFn, typename FallbackModuleFn, typename GetProcFn>
inline void* resolve_chainload_symbol(
    const ChainloadList& list,
    size_t ready_count,
    const void* self_module,
    const char* symbol_name,
    const void* self_fn,
    LoadStateFn&& load_state,
    LoadHandleFn&& load_handle,
    FallbackModuleFn&& fallback_get_module,
    GetProcFn&& get_proc
) {
    if (!symbol_name || !symbol_name[0])
        return nullptr;
    const size_t limit = (ready_count < kMaxChainloads) ? ready_count : kMaxChainloads;
    for (size_t i = 0; i < limit; ++i) {
        const ChainloadState state = load_state(i);
        if (state == ChainloadState::Failed)
            continue;
        void* mod = load_handle(i);
        if (!mod && state == ChainloadState::Pending)
            mod = fallback_get_module(list.names[i]);
        if (!mod || mod == self_module)
            continue;
        void* proc = get_proc(mod, symbol_name);
        if (proc && proc != self_fn)
            return proc;
    }
    return nullptr;
}

inline void parse_dt_mods_toml(
    const char* text,
    DiscoveredPlugin* mods,
    size_t count,
    ChainloadList* chainloads = nullptr,
    HostUiConfig* ui_config = nullptr
) {
    enum Sec { sec_none, sec_enabled, sec_priority, sec_chainload, sec_chainload_mods_dir, sec_ui };
    Sec sec = sec_none;
    size_t pos = 0;
    while (text && text[pos]) {
        size_t eol = pos;
        while (text[eol] && text[eol] != '\n')
            ++eol;
        size_t s = pos;
        while (s < eol && (text[s] == ' ' || text[s] == '\t' || text[s] == '\r'))
            ++s;
        size_t e = eol;
        bool in_quote = false;
        for (size_t k = s; k < eol; ++k) {
            if (text[k] == '"') {
                in_quote = !in_quote;
            } else if (text[k] == '#' && !in_quote) {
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
            for (size_t k = 0; k < hl; ++k)
                header[k] = text[s + 1 + k];
            header[hl] = '\0';
            if (cstr_eq(header, "enabled"))
                sec = sec_enabled;
            else if (cstr_eq(header, "priority"))
                sec = sec_priority;
            else if (cstr_eq(header, "chainload"))
                sec = sec_chainload;
            else if (cstr_eq(header, "chainload_mods_dir"))
                sec = sec_chainload_mods_dir;
            else if (cstr_eq(header, "ui"))
                sec = sec_ui;
            else
                sec = sec_none;
            continue;
        }
        if (sec == sec_none)
            continue;
        size_t eq = s;
        in_quote = false;
        while (eq < e) {
            if (text[eq] == '"')
                in_quote = !in_quote;
            else if (text[eq] == '=' && !in_quote)
                break;
            ++eq;
        }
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
        char id[kMaxChainloadName];
        const size_t il = ke - ks;
        if (il == 0 || il >= sizeof(id))
            continue;
        for (size_t k = 0; k < il; ++k)
            id[k] = text[ks + k];
        id[il] = '\0';

        if (sec == sec_chainload_mods_dir) {
            if (chainloads) {
                size_t mvs = vs, mve = ve;
                if (mve >= mvs + 2u
                    && ((text[mvs] == '"' && text[mve - 1u] == '"')
                        || (text[mvs] == '\'' && text[mve - 1u] == '\''))) {
                    ++mvs;
                    --mve;
                }
                char mval[kMaxIsolatedModsDir]{};
                const size_t mvl = mve - mvs;
                if (mvl > 0u && mvl < sizeof(mval)) {
                    for (size_t k = 0u; k < mvl; ++k)
                        mval[k] = text[mvs + k];
                    mval[mvl] = '\0';
                    chainloads->set_isolated_mods_dir(id, mval);
                }
            }
            continue;
        }

        if (sec == sec_ui) {
            if (ui_config) {
                size_t uvs = vs, uve = ve;
                if (uve >= uvs + 2u
                    && ((text[uvs] == '"' && text[uve - 1u] == '"')
                        || (text[uvs] == '\'' && text[uve - 1u] == '\''))) {
                    ++uvs;
                    --uve;
                }
                char uval[32]{};
                const size_t uvl = uve - uvs;
                if (uvl > 0u && uvl < sizeof(uval)) {
                    for (size_t k = 0; k < uvl; ++k)
                        uval[k] = text[uvs + k];
                    uval[uvl] = '\0';
                    if (cstr_eq_ci(id, "mods_menu")) {
                        if (cstr_eq_ci(uval, "true"))
                            ui_config->mods_menu = true;
                        else if (cstr_eq_ci(uval, "false"))
                            ui_config->mods_menu = false;
                    } else if (cstr_eq_ci(id, "hotkey")) {
                        if (cstr_eq_ci(uval, "auto"))
                            ui_config->hotkey = UiHotkeyMode::Auto;
                        else if (cstr_eq_ci(uval, "f6"))
                            ui_config->hotkey = UiHotkeyMode::F6;
                        else if (cstr_eq_ci(uval, "f7"))
                            ui_config->hotkey = UiHotkeyMode::F7;
                        else if (cstr_eq_ci(uval, "f8"))
                            ui_config->hotkey = UiHotkeyMode::F8;
                        else if (cstr_eq_ci(uval, "none") || cstr_eq_ci(uval, "off")
                                 || cstr_eq_ci(uval, "disabled"))
                            ui_config->hotkey = UiHotkeyMode::None;
                    } else if (cstr_eq_ci(id, "suppress_trust_warning")) {
                        if (cstr_eq_ci(uval, "true"))
                            ui_config->suppress_trust_warning = true;
                        else if (cstr_eq_ci(uval, "false"))
                            ui_config->suppress_trust_warning = false;
                    }
                }
            }
            continue;
        }

        char val[32];
        const size_t vl = ve - vs;
        if (vl == 0 || vl >= sizeof(val))
            continue;
        for (size_t k = 0; k < vl; ++k)
            val[k] = text[vs + k];
        val[vl] = '\0';

        if (sec == sec_chainload) {
            if (chainloads) {
                if (cstr_eq_ci(id, "auto_discover")) {
                    if (cstr_eq_ci(val, "true"))
                        chainloads->auto_discover = true;
                    else if (cstr_eq_ci(val, "false"))
                        chainloads->auto_discover = false;
                } else if (cstr_eq_ci(val, "true")) {
                    chainloads->add(id);
                } else if (cstr_eq_ci(val, "false")) {
                    chainloads->add_disabled(id);
                }
            }
            continue;
        }
        if (il >= 64u)
            continue;

        for (size_t i = 0; i < count; ++i) {
            if (!cstr_eq(mods[i].id, id))
                continue;
            if (sec == sec_enabled) {
                if (cstr_eq_ci(val, "true"))
                    mods[i].enabled = true;
                else if (cstr_eq_ci(val, "false"))
                    mods[i].enabled = false;
            } else if (sec == sec_priority) {
                int32_t parsed = 0;
                if (parse_i32_checked(val, vl, parsed))
                    mods[i].priority = parsed;
            }
        }
    }
}

inline bool plugin_ranks_before(const DiscoveredPlugin& a, const DiscoveredPlugin& b) {
    if (a.priority != b.priority)
        return a.priority > b.priority;
    return cstr_cmp(a.id, b.id) < 0;
}

/* Check whether all eligible IDs in `plugin.recommended_list` have already been placed.
 * Soft-ordering helper: missing or ineligible recommended mods are ignored cleanly. */
inline bool recommended_placed_against(
    const DiscoveredPlugin& plugin,
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* eligible,
    const uint8_t* placed
) {
    const char* cursor = plugin.recommended_list;
    while (*cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (*cursor != '"')
            break;
        const size_t len = static_cast<size_t>(cursor - start);
        ++cursor;
        if (len == 0 || len >= 64)
            continue;
        char dep[64];
        for (size_t b = 0; b < len; ++b)
            dep[b] = start[b];
        dep[len] = '\0';
        if (cstr_eq(dep, plugin.id))
            continue;
        for (size_t k = 0; k < count; ++k) {
            if (eligible[k] && cstr_eq(mods[k].id, dep) && !placed[k])
                return false;
        }
    }
    return true;
}

inline void swap_plugins_small_stack(DiscoveredPlugin& a, DiscoveredPlugin& b) {
    auto* pa = reinterpret_cast<uint8_t*>(&a);
    auto* pb = reinterpret_cast<uint8_t*>(&b);
    uint8_t chunk[64];
    size_t off = 0;
    while (off < sizeof(DiscoveredPlugin)) {
        size_t n = sizeof(DiscoveredPlugin) - off;
        if (n > sizeof(chunk))
            n = sizeof(chunk);
        for (size_t k = 0; k < n; ++k) {
            chunk[k] = pa[off + k];
            pa[off + k] = pb[off + k];
            pb[off + k] = chunk[k];
        }
        off += n;
    }
}

inline void sort_plugins_by_priority(DiscoveredPlugin* mods, size_t count) {
    // Adjacent-swap insertion sort keeps Win64 stack frame << 4 KiB (no DiscoveredPlugin temporary).
    for (size_t i = 1; i < count; ++i) {
        size_t j = i;
        while (j > 0 && plugin_ranks_before(mods[j], mods[j - 1])) {
            swap_plugins_small_stack(mods[j], mods[j - 1]);
            --j;
        }
    }
}

/* Plan deterministic startup load order across all discovered plugins:
 *  1. Sort canonical list by (-priority, id) (preserved as stable UI enumeration order).
 *  2. Filter disabled and build-incompatible plugins.
 *  3. Enforce symmetric conflicts (higher-priority / lexicographically earlier plugin wins).
 *  4. Fixed-point transitive requires closure (prunes dependents of skipped/missing mods).
 *  5. Priority-guided Kahn topological sort so every dependency initializes strictly before
 *     its dependents; any remaining cycle members are marked SkipReason::Cycle and excluded.
 * Writes indices into `mods[]` into `out_order[0..out_count-1]` and returns `out_count`. */
inline size_t plan_plugin_load_order(
    DiscoveredPlugin* mods,
    size_t count,
    const char* exe_sha256,
    size_t* out_order,
    size_t out_cap
) {
    if (count > kMaxMods)
        count = kMaxMods;
    sort_plugins_by_priority(mods, count);

    uint8_t eligible[kMaxMods]{};
    for (size_t i = 0; i < count && i < kMaxMods; ++i) {
        mods[i].runtime_active = false;
        mods[i].skip_reason = SkipReason::None;
        mods[i].skip_detail[0] = '\0';
        if (!mods[i].enabled) {
            mods[i].skip_reason = SkipReason::Disabled;
            continue;
        }
        if (!plugin_supports_exe(mods[i], exe_sha256)) {
            mods[i].skip_reason = SkipReason::UnsupportedBuild;
            cstr_copy(mods[i].skip_detail, sizeof(mods[i].skip_detail),
                      mods[i].req_build[0] ? mods[i].req_build : "other");
            continue;
        }
        eligible[i] = 1u;
    }

    // Symmetric conflict elimination: since `mods` is sorted by (-priority, id),
    // the earlier eligible plugin wins deterministically.
    for (size_t i = 0; i < count && i < kMaxMods; ++i) {
        if (!eligible[i])
            continue;
        for (size_t j = 0; j < i; ++j) {
            if (eligible[j] && plugins_conflict(mods[i], mods[j])) {
                eligible[i] = 0u;
                mods[i].skip_reason = SkipReason::Conflict;
                cstr_copy(mods[i].skip_detail, sizeof(mods[i].skip_detail), mods[j].id);
                break;
            }
        }
    }

    // Fixed-point transitive requires pruning.
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < count && i < kMaxMods; ++i) {
            if (!eligible[i])
                continue;
            char missing[64];
            if (!requires_satisfied_against(mods[i], mods, count, eligible, missing, sizeof(missing))) {
                eligible[i] = 0u;
                mods[i].skip_reason = SkipReason::MissingRequirement;
                cstr_copy(mods[i].skip_detail, sizeof(mods[i].skip_detail), missing);
                const DiscoveredPlugin* installed = nullptr;
                for (size_t k = 0; k < count; ++k) {
                    if (cstr_eq(mods[k].id, missing)) {
                        installed = &mods[k];
                        break;
                    }
                }
                append_requirement_constraints(
                    mods[i].skip_detail, sizeof(mods[i].skip_detail), mods[i], missing, installed
                );
                changed = true;
            }
        }
    }

    // Prune hard-requires cycles BEFORE soft-recommended ordering so soft edges
    // pointing into an unplaceable cycle never demote acyclic higher-priority mods.
    uint8_t hard_acyclic[kMaxMods]{};
    bool prog = true;
    while (prog) {
        prog = false;
        for (size_t i = 0; i < count; ++i) {
            if (!eligible[i] || hard_acyclic[i])
                continue;
            if (requires_satisfied_against(mods[i], mods, count, hard_acyclic, nullptr, 0)) {
                hard_acyclic[i] = 1u;
                prog = true;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (eligible[i] && !hard_acyclic[i]) {
            eligible[i] = 0u;
            mods[i].skip_reason = SkipReason::Cycle;
            cstr_copy(mods[i].skip_detail, sizeof(mods[i].skip_detail), mods[i].id);
        }
    }

    // Priority-guided topological ordering: repeatedly pick the lowest-index
    // (= highest priority, then id) eligible plugin whose hard requires AND eligible
    // soft recommended/after providers are placed; if a soft cycle prevents progress,
    // fall back to hard requires only so soft edges never deadlock startup.
    uint8_t placed[kMaxMods]{};
    size_t out_n = 0;
    for (;;) {
        size_t pick = kMaxMods;
        size_t hard_only_fallback = kMaxMods;
        for (size_t i = 0; i < count; ++i) {
            if (!eligible[i] || placed[i])
                continue;
            if (requires_satisfied_against(mods[i], mods, count, placed, nullptr, 0)) {
                if (hard_only_fallback == kMaxMods)
                    hard_only_fallback = i;
                if (recommended_placed_against(mods[i], mods, count, eligible, placed)) {
                    pick = i;
                    break;
                }
            }
        }
        if (pick == kMaxMods)
            pick = hard_only_fallback;
        if (pick == kMaxMods)
            break;
        placed[pick] = 1u;
        if (out_order && out_n < out_cap)
            out_order[out_n++] = pick;
    }

    // Defensive check in case any remaining eligible plugin was not placed.
    for (size_t i = 0; i < count; ++i) {
        if (eligible[i] && !placed[i]) {
            mods[i].skip_reason = SkipReason::Cycle;
            cstr_copy(mods[i].skip_detail, sizeof(mods[i].skip_detail), mods[i].id);
        }
    }
    return out_n;
}

// ============================================================================
// Hook Table Range / Overlap / Chaining / Transactional Rollback Core
// ============================================================================

struct CallHookRecord {
    uint32_t site_rva;
    uint32_t expected_target_rva;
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
    uint32_t length;
};

struct PatchRecord {
    uint32_t rva;
    uint32_t length;
};

inline bool rva_range_valid(uint32_t rva, size_t len, uint32_t image_size) {
    if (len == 0 || len > image_size)
        return false;
    return rva <= image_size - static_cast<uint32_t>(len);
}

inline bool ranges_overlap(uint32_t a_start, uint32_t a_len, uint32_t b_start, uint32_t b_len) {
    const uint64_t a_end = static_cast<uint64_t>(a_start) + a_len;
    const uint64_t b_end = static_cast<uint64_t>(b_start) + b_len;
    return static_cast<uint64_t>(a_start) < b_end && static_cast<uint64_t>(b_start) < a_end;
}

struct TxByteWrite {
    void* dst;
    size_t len;
    uint8_t orig_bytes[32];
};

struct TxChainUpdate {
    uint8_t kind; // 1 = call_hook, 2 = sdl_hook
    size_t index;
    void* prev_target;
};

struct ServiceRecord {
    char name[kServiceNameCapacity];
    uint32_t version;
    const void* ptr;
    uint32_t owner_slot;
};

// Zero means no active provider. The low word is the one-based planner slot.
inline uint64_t service_registration_context(uint32_t thread_id, size_t plugin_index) {
    if (!thread_id || plugin_index >= kMaxMods)
        return 0;
    return (static_cast<uint64_t>(thread_id) << 32u) | (plugin_index + 1u);
}

inline uint32_t service_registration_owner(uint64_t context, uint32_t thread_id) {
    return thread_id && static_cast<uint32_t>(context >> 32u) == thread_id
        ? static_cast<uint32_t>(context) : 0u;
}

struct ServiceRegistry {
    ServiceRecord records[kMaxServices];
    size_t count;

    const ServiceRecord* find_service(const char* name, size_t visible_count) const {
        if (!name || !name[0] || visible_count > kMaxServices)
            return nullptr;
        for (size_t i = 0; i < visible_count; ++i) {
            if (cstr_eq(records[i].name, name))
                return &records[i];
        }
        return nullptr;
    }

    uint32_t register_service(const char* name, uint32_t version, const void* ptr, uint32_t owner_slot = 0u) {
        if (!name || !name[0] || !ptr || version == 0u)
            return DT_MOD_ERR_INVALID_ARG;
        if (cstr_len(name) >= sizeof(records[0].name))
            return DT_MOD_ERR_INVALID_ARG;
        if (find_service(name, count))
            return DT_MOD_ERR_CONFLICT;
        if (count >= kMaxServices)
            return DT_MOD_ERR_LIMIT_REACHED;
        auto& rec = records[count];
        cstr_copy(rec.name, sizeof(rec.name), name);
        rec.version = version;
        rec.ptr = ptr;
        rec.owner_slot = owner_slot;
        ++count;
        return DT_MOD_OK;
    }

    const void* query_service(
        const char* name, uint32_t min_version, uint32_t* out_version, size_t visible_count
    ) const {
        if (out_version)
            *out_version = 0u;
        const ServiceRecord* service = find_service(name, visible_count);
        if (!service || service->version < min_version)
            return nullptr;
        if (out_version)
            *out_version = service->version;
        return service->ptr;
    }

    const void* query_service(const char* name, uint32_t min_version, uint32_t* out_version) const {
        return query_service(name, min_version, out_version, count);
    }

    void rollback_to(size_t saved_count) {
        if (saved_count < count) {
            for (size_t i = saved_count; i < count; ++i) {
                records[i].name[0] = '\0';
                records[i].version = 0u;
                records[i].ptr = nullptr;
                records[i].owner_slot = 0u;
            }
            count = saved_count;
        }
    }
};

inline bool runtime_services_satisfied(
    const DiscoveredPlugin& plugin, const DiscoveredPlugin* mods, size_t count, const uint8_t* initialized,
    const ServiceRegistry& registry, size_t committed_count, char* detail, size_t capacity
) {
    if (detail && capacity)
        detail[0] = '\0';
    for (size_t i = 0; i < plugin.required_service_count; ++i) {
        const auto& requirement = plugin.required_services[i];
        uint32_t active_provider_slot = 0;
        for (size_t index = 0; index < count; ++index) {
            if (initialized[index] && cstr_eq(mods[index].id, requirement.provider)) {
                active_provider_slot = static_cast<uint32_t>(index + 1u);
                break;
            }
        }
        const ServiceRecord* actual = registry.find_service(requirement.name, committed_count);
        if (active_provider_slot && actual && actual->owner_slot == active_provider_slot
                && actual->version >= requirement.minimum)
            continue;
        if (detail && capacity) {
            cstr_copy(detail, capacity, requirement.provider);
            cstr_append(detail, capacity, " service ");
            cstr_append(detail, capacity, requirement.name);
            cstr_append(detail, capacity, " >= ");
            cstr_append_u32(detail, capacity, requirement.minimum);
            if (actual) {
                cstr_append(detail, capacity, " (registered: ");
                cstr_append_u32(detail, capacity, actual->version);
                cstr_append(detail, capacity, " by ");
                cstr_append(detail, capacity, actual->owner_slot && actual->owner_slot <= count
                            ? mods[actual->owner_slot - 1u].id : "unknown owner");
                cstr_append(detail, capacity, ")");
            } else {
                cstr_append(detail, capacity, " (not registered)");
            }
            if (!active_provider_slot)
                cstr_append(detail, capacity, ". Provider failed to initialize");
        }
        return false;
    }
    return true;
}

struct PostInitRecord {
    DtPostInitFn fn;
    void* user_data;
};

struct PostInitRegistry {
    PostInitRecord records[kMaxPostInit];
    size_t count;

    uint32_t register_callback(DtPostInitFn fn, void* user_data) {
        if (!fn)
            return DT_MOD_ERR_INVALID_ARG;
        if (count >= kMaxPostInit)
            return DT_MOD_ERR_LIMIT_REACHED;
        records[count++] = {fn, user_data};
        return DT_MOD_OK;
    }

    void rollback_to(size_t saved_count) {
        if (saved_count < count) {
            for (size_t i = saved_count; i < count; ++i) {
                records[i].fn = nullptr;
                records[i].user_data = nullptr;
            }
            count = saved_count;
        }
    }
};

struct HookTransaction {
    bool active;
    bool overflowed;
    size_t saved_call_count;
    size_t saved_sdl_count;
    size_t saved_jump_count;
    size_t saved_patch_count;
    size_t saved_graphics_row_count;
    size_t saved_mod_settings_count;
    size_t saved_service_count;
    size_t saved_post_init_count;
    size_t saved_trampoline_used;
    bool saved_graphics_tail_hooked;
    bool saved_mod_settings_hooked;
    void* saved_stock_graphics_tail;
    size_t write_count;
    TxByteWrite writes[kMaxTxWrites];
    size_t chain_count;
    TxChainUpdate chains[kMaxTxChainUpdates];

    void begin(size_t call_n, size_t sdl_n, size_t jump_n, size_t patch_n,
               size_t gfx_n, size_t tramp_used, bool gfx_hooked, void* gfx_tail,
               size_t mod_settings_n = 0, bool mod_settings_hooked = false,
               size_t service_n = 0, size_t post_init_n = 0) {
        active = true;
        overflowed = false;
        saved_call_count = call_n;
        saved_sdl_count = sdl_n;
        saved_jump_count = jump_n;
        saved_patch_count = patch_n;
        saved_graphics_row_count = gfx_n;
        saved_mod_settings_count = mod_settings_n;
        saved_service_count = service_n;
        saved_post_init_count = post_init_n;
        saved_trampoline_used = tramp_used;
        saved_graphics_tail_hooked = gfx_hooked;
        saved_mod_settings_hooked = mod_settings_hooked;
        saved_stock_graphics_tail = gfx_tail;
        write_count = 0;
        chain_count = 0;
    }

    void record_write(void* dst, const uint8_t* orig, size_t len) {
        if (!active)
            return;
        if (write_count >= kMaxTxWrites || len > 32) {
            overflowed = true;
            return;
        }
        auto& w = writes[write_count++];
        w.dst = dst;
        w.len = len;
        for (size_t i = 0; i < len; ++i)
            w.orig_bytes[i] = orig[i];
    }

    void record_chain(uint8_t kind, size_t index, void* prev_target) {
        if (!active)
            return;
        if (chain_count >= kMaxTxChainUpdates) {
            overflowed = true;
            return;
        }
        chains[chain_count++] = {kind, index, prev_target};
    }

    void commit() {
        active = false;
        overflowed = false;
        write_count = 0;
        chain_count = 0;
    }
};

/* Cross-table overlap detector: returns true if [rva, rva + len) overlaps any existing hook
 * or byte patch (excluding exact-match chainable site if `allow_call_rva` / `allow_sdl_rva` is set,
 * or exact-match `(rva, len)` byte patch when `allow_exact_patch` is true for idempotent patch_bytes). */
inline bool has_hook_overlap(
    uint32_t rva,
    uint32_t len,
    const CallHookRecord* calls, size_t call_n,
    const SdlHookRecord* sdls, size_t sdl_n,
    const JumpHookRecord* jumps, size_t jump_n,
    uint32_t allow_call_rva = 0xFFFFFFFFu,
    uint32_t allow_sdl_rva = 0xFFFFFFFFu,
    const PatchRecord* patches = nullptr,
    size_t patch_n = 0,
    bool allow_exact_patch = false
) {
    for (size_t i = 0; i < jump_n; ++i) {
        if (ranges_overlap(rva, len, jumps[i].site_rva, jumps[i].length))
            return true;
    }
    for (size_t i = 0; i < call_n; ++i) {
        if (calls[i].site_rva == allow_call_rva && len == 5u)
            continue;
        if (ranges_overlap(rva, len, calls[i].site_rva, 5u))
            return true;
    }
    for (size_t i = 0; i < sdl_n; ++i) {
        if (sdls[i].thunk_rva == allow_sdl_rva && len == 7u)
            continue;
        if (ranges_overlap(rva, len, sdls[i].thunk_rva, 7u))
            return true;
    }
    for (size_t i = 0; i < patch_n; ++i) {
        if (allow_exact_patch && patches[i].rva == rva && patches[i].length == len)
            continue;
        if (ranges_overlap(rva, len, patches[i].rva, patches[i].length))
            return true;
    }
    return false;
}

// ============================================================================
// MOD SETTINGS Deterministic Section Pagination Core
// ============================================================================

constexpr float kModSettingsDefaultSectionUnits = 6.5f;
constexpr float kModSettingsSectionGapUnits = 0.45f;

struct ModSettingsPageRange {
    size_t start;
    size_t end;
};

struct ModSettingsPagination {
    ModSettingsPageRange pages[kMaxModSettingsSections];
    size_t page_count;
    bool estimated;
};

/* Pack registered MOD SETTINGS sections `[0..count)` across deterministic pages whose body height
 * stays within `budget_units` (font-height units). Always places at least one section per page so
 * an oversized section still renders cleanly without starving subsequent pages or clipping footer UI. */
inline ModSettingsPagination pack_mod_settings_pages(
    const float* measured_units,
    size_t count,
    float budget_units,
    float default_units = kModSettingsDefaultSectionUnits,
    float gap_units = kModSettingsSectionGapUnits
) {
    ModSettingsPagination out{};
    if (count == 0)
        return out;
    if (count > kMaxModSettingsSections)
        count = kMaxModSettingsSections;
    if (budget_units < 1.0f)
        budget_units = 1.0f;
    if (default_units < 0.5f)
        default_units = 0.5f;

    size_t page_start = 0;
    float used = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        const bool measured = measured_units && measured_units[i] > 0.1f;
        out.estimated |= !measured;
        const float h = measured ? measured_units[i] : default_units;
        if (i == page_start) {
            used = h;
            continue;
        }
        if (used + gap_units + h <= budget_units) {
            used += gap_units + h;
        } else {
            out.pages[out.page_count++] = {page_start, i};
            page_start = i;
            used = h;
        }
    }
    out.pages[out.page_count++] = {page_start, count};
    return out;
}

// ============================================================================
// Verified dirttown.exe SHA-256 On-Disk Cache Core (.dt_exe_hash.cache)
// ============================================================================

constexpr char kExeHashCacheMagic[8] = {'D', 'T', 'H', 'C', '0', '0', '0', '1'};
constexpr size_t kExeHashCacheBytes = 128u;
constexpr size_t kExeHashSampleBytes = 65536u;

struct ExeHashCacheRecord {
    char magic[8];
    uint64_t file_size;
    uint64_t last_write_time;
    uint32_t pe_timestamp;
    uint32_t pe_checksum;
    uint8_t head64k_sha256[32];
    uint8_t tail64k_sha256[32];
    uint8_t full_exe_sha256[32];
};
static_assert(sizeof(ExeHashCacheRecord) == kExeHashCacheBytes);

inline uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t read_le64(const uint8_t* p) {
    return static_cast<uint64_t>(read_le32(p))
         | (static_cast<uint64_t>(read_le32(p + 4)) << 32);
}

inline void write_le32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void write_le64(uint8_t* p, uint64_t v) {
    write_le32(p, static_cast<uint32_t>(v & 0xFFFFFFFFull));
    write_le32(p + 4, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFull));
}

/* Extract COFF TimeDateStamp and PE OptionalHeader CheckSum from the head bytes of an executable.
 * Returns false if the buffer is too short or does not contain a valid PE32/PE32+ header. */
inline bool extract_pe_timestamp_and_checksum(
    const uint8_t* head,
    size_t head_len,
    uint32_t& out_timestamp,
    uint32_t& out_checksum
) {
    out_timestamp = 0u;
    out_checksum = 0u;
    if (!head || head_len < 0x40u)
        return false;
    if (head[0] != 'M' || head[1] != 'Z')
        return false;
    const uint32_t pe_off = read_le32(head + 0x3Cu);
    if (pe_off > head_len || head_len - pe_off < 24u + 68u)
        return false;
    if (head[pe_off + 0] != 'P' || head[pe_off + 1] != 'E'
        || head[pe_off + 2] != 0u || head[pe_off + 3] != 0u)
        return false;
    const uint16_t opt_size = read_le16(head + pe_off + 20u);
    if (opt_size < 68u || head_len - pe_off < 24u + static_cast<size_t>(opt_size))
        return false;
    const uint16_t opt_magic = read_le16(head + pe_off + 24u);
    if (opt_magic != 0x10Bu && opt_magic != 0x20Bu)
        return false;
    out_timestamp = read_le32(head + pe_off + 8u);
    out_checksum = read_le32(head + pe_off + 24u + 64u);
    return true;
}

inline void serialize_exe_hash_cache(const ExeHashCacheRecord& rec, uint8_t out[kExeHashCacheBytes]) {
    for (size_t i = 0; i < 8u; ++i)
        out[i] = static_cast<uint8_t>(kExeHashCacheMagic[i]);
    write_le64(out + 8u, rec.file_size);
    write_le64(out + 16u, rec.last_write_time);
    write_le32(out + 24u, rec.pe_timestamp);
    write_le32(out + 28u, rec.pe_checksum);
    for (size_t i = 0; i < 32u; ++i)
        out[32u + i] = rec.head64k_sha256[i];
    for (size_t i = 0; i < 32u; ++i)
        out[64u + i] = rec.tail64k_sha256[i];
    for (size_t i = 0; i < 32u; ++i)
        out[96u + i] = rec.full_exe_sha256[i];
}

inline bool deserialize_exe_hash_cache(const uint8_t* raw, size_t raw_len, ExeHashCacheRecord& out) {
    if (!raw || raw_len != kExeHashCacheBytes)
        return false;
    for (size_t i = 0; i < 8u; ++i) {
        if (static_cast<char>(raw[i]) != kExeHashCacheMagic[i])
            return false;
        out.magic[i] = kExeHashCacheMagic[i];
    }
    out.file_size = read_le64(raw + 8u);
    out.last_write_time = read_le64(raw + 16u);
    out.pe_timestamp = read_le32(raw + 24u);
    out.pe_checksum = read_le32(raw + 28u);
    for (size_t i = 0; i < 32u; ++i)
        out.head64k_sha256[i] = raw[32u + i];
    for (size_t i = 0; i < 32u; ++i)
        out.tail64k_sha256[i] = raw[64u + i];
    for (size_t i = 0; i < 32u; ++i)
        out.full_exe_sha256[i] = raw[96u + i];
    return out.file_size > 0u;
}

inline bool exe_hash_cache_matches(const ExeHashCacheRecord& cached, const ExeHashCacheRecord& probe) {
    if (probe.file_size == 0u)
        return false;
    for (size_t i = 0; i < 8u; ++i) {
        if (cached.magic[i] != kExeHashCacheMagic[i])
            return false;
    }
    if (cached.file_size != probe.file_size
        || cached.last_write_time != probe.last_write_time
        || cached.pe_timestamp != probe.pe_timestamp
        || cached.pe_checksum != probe.pe_checksum)
        return false;
    for (size_t i = 0; i < 32u; ++i) {
        if (cached.head64k_sha256[i] != probe.head64k_sha256[i])
            return false;
        if (cached.tail64k_sha256[i] != probe.tail64k_sha256[i])
            return false;
    }
    return true;
}

// ============================================================================
// Built-in MODS Menu Core: Supersession, Hotkeys, Co-op Summary, Fix Deps,
// Chainload Inventory, dt_mods.ingame.toml Round-Trip, & Privacy-Safe Diag
// ============================================================================

/* Skip legacy `ingame-control` plugin discovery/loading whenever the built-in
 * MODS menu is active so players never get duplicate MODS buttons or a self-disable trap. */
inline bool should_skip_superseded_plugin(const char* id, bool builtin_mods_menu_enabled) {
    return builtin_mods_menu_enabled && id && cstr_eq_ci(id, "ingame-control");
}

/* Resolve active virtual-key toggle hotkey for the built-in MODS panel.
 * In Auto mode, shifts from F6 to F8 whenever a third-party chainload DLL loaded
 * successfully so community loaders using F6/F7/F5/F10/Insert do not collide. */
inline int32_t resolve_mods_menu_hotkey_vk(UiHotkeyMode mode, bool has_third_party_chainload) {
    switch (mode) {
    case UiHotkeyMode::Auto: return has_third_party_chainload ? kVkF8 : kVkF6;
    case UiHotkeyMode::F6:   return kVkF6;
    case UiHotkeyMode::F7:   return kVkF7;
    case UiHotkeyMode::F8:   return kVkF8;
    case UiHotkeyMode::None:
    default:                 return 0;
    }
}

inline const char* hotkey_vk_label(int32_t vk) {
    switch (vk) {
    case kVkF6: return "F6";
    case kVkF7: return "F7";
    case kVkF8: return "F8";
    default:    return "None";
    }
}

struct CoopLoadoutSummary {
    size_t total_enabled;
    size_t client_only;
    size_t all_players;
    size_t solo_only;
    size_t unknown;
    MultiplayerScope worst_scope;
};

/* Summarize checked/enabled mods' multiplayer compatibility.
 * Worst-scope precedence: AllPlayers > SoloOnly > ClientOnly > Unknown. */
inline CoopLoadoutSummary summarize_coop_loadout(
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* enabled = nullptr
) {
    CoopLoadoutSummary out{};
    out.worst_scope = MultiplayerScope::Unknown;
    if (!mods || count == 0u)
        return out;
    for (size_t i = 0; i < count; ++i) {
        const bool is_on = enabled ? (enabled[i] != 0u) : mods[i].enabled;
        if (!is_on)
            continue;
        ++out.total_enabled;
        switch (mods[i].mp_scope) {
        case MultiplayerScope::ClientOnly: ++out.client_only; break;
        case MultiplayerScope::AllPlayers: ++out.all_players; break;
        case MultiplayerScope::SoloOnly:   ++out.solo_only;   break;
        case MultiplayerScope::Unknown:
        default:                           ++out.unknown;     break;
        }
    }
    if (out.all_players > 0u)
        out.worst_scope = MultiplayerScope::AllPlayers;
    else if (out.solo_only > 0u)
        out.worst_scope = MultiplayerScope::SoloOnly;
    else if (out.client_only > 0u)
        out.worst_scope = MultiplayerScope::ClientOnly;
    else
        out.worst_scope = MultiplayerScope::Unknown;
    return out;
}

inline void format_coop_loadout_summary(const CoopLoadoutSummary& s, char* out, size_t cap) {
    if (!out || !cap)
        return;
    out[0] = '\0';
    if (s.total_enabled == 0u) {
        cstr_copy(out, cap, "Co-op Loadout: Vanilla (0 mods checked)");
        return;
    }
    switch (s.worst_scope) {
    case MultiplayerScope::AllPlayers:
        cstr_copy(out, cap, "Co-op Loadout: All Players must match (");
        break;
    case MultiplayerScope::SoloOnly:
        cstr_copy(out, cap, "Co-op Loadout: Solo-only active (");
        break;
    case MultiplayerScope::ClientOnly:
        cstr_copy(out, cap, "Co-op Loadout: Client-safe (");
        break;
    case MultiplayerScope::Unknown:
    default:
        cstr_copy(out, cap, "Co-op Loadout: Unverified (");
        break;
    }
    bool need_comma = false;
    auto add_part = [&](size_t n, const char* label) {
        if (n == 0u)
            return;
        if (need_comma)
            cstr_append(out, cap, ", ");
        cstr_append_u32(out, cap, static_cast<uint32_t>(n));
        cstr_append(out, cap, " ");
        cstr_append(out, cap, label);
        need_comma = true;
    };
    add_part(s.all_players, "all-players");
    add_part(s.solo_only, "solo");
    add_part(s.client_only, "client");
    add_part(s.unknown, "unknown");
    cstr_append(out, cap, ")");
}

inline ModListFilter next_mod_list_filter(ModListFilter f) {
    switch (f) {
    case ModListFilter::All:        return ModListFilter::ClientOnly;
    case ModListFilter::ClientOnly: return ModListFilter::AllPlayers;
    case ModListFilter::AllPlayers: return ModListFilter::SoloOnly;
    case ModListFilter::SoloOnly:   return ModListFilter::Issues;
    case ModListFilter::Issues:
    default:                        return ModListFilter::All;
    }
}

inline const char* mod_list_filter_label(ModListFilter f) {
    switch (f) {
    case ModListFilter::All:        return "All";
    case ModListFilter::ClientOnly: return "Client";
    case ModListFilter::AllPlayers: return "All Players";
    case ModListFilter::SoloOnly:   return "Solo";
    case ModListFilter::Issues:     return "Issues";
    default:                        return "All";
    }
}

inline bool mod_has_runtime_issue(const DiscoveredPlugin& p) {
    return p.skip_reason == SkipReason::Conflict
        || p.skip_reason == SkipReason::MissingRequirement
        || p.skip_reason == SkipReason::MissingProvider
        || p.skip_reason == SkipReason::UnsupportedBuild
        || p.skip_reason == SkipReason::Cycle
        || p.skip_reason == SkipReason::InitFailed;
}

inline bool mod_matches_filter(const DiscoveredPlugin& p, ModListFilter f, bool has_draft_issue) {
    switch (f) {
    case ModListFilter::All:        return true;
    case ModListFilter::ClientOnly: return p.mp_scope == MultiplayerScope::ClientOnly;
    case ModListFilter::AllPlayers: return p.mp_scope == MultiplayerScope::AllPlayers;
    case ModListFilter::SoloOnly:   return p.mp_scope == MultiplayerScope::SoloOnly;
    case ModListFilter::Issues:     return has_draft_issue || mod_has_runtime_issue(p);
    default:                        return true;
    }
}

/* Analyze draft conflicts or missing required dependencies for `mods[idx]`.
 * Returns 2 on hard conflict/missing requirement (with human-readable text in `out`), 0 if clean. */
inline uint8_t analyze_mod_draft_issue(
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* draft,
    size_t idx,
    char* out = nullptr,
    size_t out_cap = 0
) {
    if (out && out_cap)
        out[0] = '\0';
    if (!mods || !draft || idx >= count || draft[idx] == 0u)
        return 0u;

    bool has_conflict = false;
    for (size_t j = 0; j < count; ++j) {
        if (j != idx && draft[j] != 0u && plugins_conflict(mods[idx], mods[j])) {
            if (!has_conflict) {
                if (out && out_cap)
                    cstr_copy(out, out_cap, "Conflicts with: ");
                has_conflict = true;
            } else if (out && out_cap) {
                cstr_append(out, out_cap, ", ");
            }
            if (out && out_cap)
                cstr_append(out, out_cap, mods[j].id);
        }
    }
    if (has_conflict)
        return 2u;

    const char* cursor = mods[idx].requires_list;
    bool has_missing = false;
    while (cursor && *cursor) {
        if (*cursor++ != '"')
            continue;
        const char* start = cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (*cursor != '"')
            break;
        const size_t len = static_cast<size_t>(cursor - start);
        ++cursor;
        if (len == 0u || len >= 64u)
            continue;
        char dep[64];
        for (size_t b = 0; b < len; ++b)
            dep[b] = start[b];
        dep[len] = '\0';
        const DiscoveredPlugin* installed = nullptr;
        bool satisfied = false;
        for (size_t k = 0; k < count; ++k) {
            if (cstr_eq(mods[k].id, dep)) {
                installed = &mods[k];
                satisfied = draft[k] != 0u && meets_static_dependency(mods[idx], mods[k]);
                break;
            }
        }
        if (!installed || !satisfied) {
            if (!has_missing) {
                if (out && out_cap)
                    cstr_copy(out, out_cap, "Requires: ");
                has_missing = true;
            } else if (out && out_cap) {
                cstr_append(out, out_cap, ", ");
            }
            if (out && out_cap) {
                cstr_append(out, out_cap, dep);
                append_requirement_constraints(out, out_cap, mods[idx], dep, installed);
                if (!installed)
                    cstr_append(out, out_cap, " (not installed)");
            }
        }
    }
    return has_missing ? 2u : 0u;
}

inline bool has_missing_installed_dependency(
    const DiscoveredPlugin* mods,
    size_t count,
    const uint8_t* draft
) {
    if (!mods || !draft)
        return false;
    for (size_t i = 0; i < count; ++i) {
        if (!draft[i])
            continue;
        const char* cursor = mods[i].requires_list;
        while (cursor && *cursor) {
            if (*cursor++ != '"')
                continue;
            const char* start = cursor;
            while (*cursor && *cursor != '"')
                ++cursor;
            if (*cursor != '"')
                break;
            const size_t len = static_cast<size_t>(cursor - start);
            ++cursor;
            if (len == 0u || len >= 64u)
                continue;
            char dep[64];
            for (size_t b = 0; b < len; ++b)
                dep[b] = start[b];
            dep[len] = '\0';
            for (size_t k = 0; k < count; ++k) {
                if (cstr_eq(mods[k].id, dep) && !draft[k] && meets_static_dependency(mods[i], mods[k]))
                    return true;
            }
        }
    }
    return false;
}

enum class FixDepsStatus : uint8_t {
    NoOp = 0u,
    Resolved = 1u,
    MissingUninstalled = 2u,
    Conflict = 3u,
    InvalidArg = 4u,
};

struct FixDepsResult {
    FixDepsStatus status;
    size_t added_count;
};

/* Atomically compute the transitive `requires` closure for checked mods in `draft[]`.
 * Works on a temporary copy and refuses to mutate `draft[]` if any required mod is
 * uninstalled or if the resulting selection has any symmetric conflict. */
inline FixDepsResult resolve_missing_dependencies(
    const DiscoveredPlugin* mods,
    size_t count,
    uint8_t* draft,
    char* detail_out = nullptr,
    size_t detail_cap = 0
) {
    if (detail_out && detail_cap)
        detail_out[0] = '\0';
    if (!draft || (count > 0u && !mods) || count > kMaxMods) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "Invalid dependency resolution request.");
        return {FixDepsStatus::InvalidArg, 0u};
    }

    uint8_t work[kMaxMods]{};
    for (size_t i = 0; i < count; ++i)
        work[i] = draft[i] ? 1u : 0u;

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < count; ++i) {
            if (!work[i])
                continue;
            const char* cursor = mods[i].requires_list;
            while (cursor && *cursor) {
                if (*cursor++ != '"')
                    continue;
                const char* start = cursor;
                while (*cursor && *cursor != '"')
                    ++cursor;
                if (*cursor != '"') {
                    if (detail_out && detail_cap) {
                        cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
                        append_plugin_label(detail_out, detail_cap, mods[i]);
                        cstr_append(detail_out, detail_cap, " has malformed requires metadata.");
                    }
                    return {FixDepsStatus::MissingUninstalled, 0u};
                }
                const size_t len = static_cast<size_t>(cursor - start);
                ++cursor;
                if (len == 0u || len >= 64u) {
                    if (detail_out && detail_cap) {
                        cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
                        append_plugin_label(detail_out, detail_cap, mods[i]);
                        cstr_append(detail_out, detail_cap, " has invalid dependency ID.");
                    }
                    return {FixDepsStatus::MissingUninstalled, 0u};
                }
                char dep[64];
                for (size_t b = 0; b < len; ++b)
                    dep[b] = start[b];
                dep[len] = '\0';
                size_t found_idx = count;
                for (size_t k = 0; k < count; ++k) {
                    if (cstr_eq(mods[k].id, dep)) {
                        found_idx = k;
                        break;
                    }
                }
                if (found_idx >= count) {
                    if (detail_out && detail_cap) {
                        cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
                        append_plugin_label(detail_out, detail_cap, mods[i]);
                        cstr_append(detail_out, detail_cap, " requires '");
                        cstr_append(detail_out, detail_cap, dep);
                        cstr_append(detail_out, detail_cap, "'");
                        append_requirement_constraints(detail_out, detail_cap, mods[i], dep, nullptr);
                        cstr_append(detail_out, detail_cap, " (not installed).");
                    }
                    return {FixDepsStatus::MissingUninstalled, 0u};
                }
                if (!meets_static_dependency(mods[i], mods[found_idx])) {
                    if (detail_out && detail_cap) {
                        cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
                        append_plugin_label(detail_out, detail_cap, mods[i]);
                        cstr_append(detail_out, detail_cap, " requires ");
                        append_plugin_label(detail_out, detail_cap, mods[found_idx]);
                        append_requirement_constraints(detail_out, detail_cap, mods[i], dep, &mods[found_idx]);
                        cstr_append(detail_out, detail_cap, ".");
                    }
                    return {FixDepsStatus::MissingUninstalled, 0u};
                }
                if (!work[found_idx]) {
                    work[found_idx] = 1u;
                    changed = true;
                }
            }
        }
    }

    // Verify zero symmetric conflicts on the full candidate closure before mutating `draft[]`.
    char conflict_msg[224]{};
    const uint32_t vrc = validate_mod_choices_ex(mods, count, work, conflict_msg, sizeof(conflict_msg));
    if (vrc == DT_MOD_ERR_CONFLICT) {
        if (detail_out && detail_cap) {
            cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
            cstr_append(detail_out, detail_cap, conflict_msg);
        }
        return {FixDepsStatus::Conflict, 0u};
    }
    if (vrc != DT_MOD_OK) {
        if (detail_out && detail_cap) {
            cstr_copy(detail_out, detail_cap, "Cannot auto-fix: ");
            cstr_append(detail_out, detail_cap, conflict_msg[0] ? conflict_msg : "unresolved requirement.");
        }
        return {FixDepsStatus::MissingUninstalled, 0u};
    }

    size_t added = 0u;
    for (size_t i = 0; i < count; ++i) {
        if (work[i] && !draft[i])
            ++added;
    }
    if (added == 0u) {
        if (detail_out && detail_cap)
            cstr_copy(detail_out, detail_cap, "All required dependencies are already enabled.");
        return {FixDepsStatus::NoOp, 0u};
    }

    if (detail_out && detail_cap) {
        cstr_copy(detail_out, detail_cap, "Enabled ");
        cstr_append_u32(detail_out, detail_cap, static_cast<uint32_t>(added));
        cstr_append(detail_out, detail_cap, added == 1u ? " required dependency: " : " required dependencies: ");
        bool first = true;
        for (size_t i = 0; i < count; ++i) {
            if (work[i] && !draft[i]) {
                if (!first)
                    cstr_append(detail_out, detail_cap, ", ");
                cstr_append(detail_out, detail_cap, mods[i].id);
                first = false;
            }
        }
        cstr_append(detail_out, detail_cap, ". Click Apply to save.");
    }
    for (size_t i = 0; i < count; ++i)
        draft[i] = work[i];
    return {FixDepsStatus::Resolved, added};
}

struct ChainloadEntry {
    char name[kMaxChainloadName];
    bool enabled;
    bool auto_discovered;
    ChainloadEntryStatus status;
    char detail[96];
    char isolated_mods_dir[kMaxIsolatedModsDir];
    uint32_t iat_hooks_patched;
};

inline const char* chainload_entry_status_label(ChainloadEntryStatus st) {
    switch (st) {
    case ChainloadEntryStatus::Loaded:   return "Loaded";
    case ChainloadEntryStatus::Failed:   return "Failed";
    case ChainloadEntryStatus::Pending:  return "Pending";
    case ChainloadEntryStatus::Disabled:
    default:                             return "Disabled";
    }
}

/* Insert or update a chainload inventory entry (deduplicated case-insensitively by DLL name).
 * Returns index in `entries[0..count-1]`, or `capacity` if invalid or full. */
inline size_t upsert_chainload_entry(
    ChainloadEntry* entries,
    size_t& count,
    const char* name,
    bool enabled,
    bool auto_discovered,
    ChainloadEntryStatus status,
    const char* detail = nullptr,
    size_t capacity = kMaxChainloadInventory
) {
    if (!entries || !is_safe_chainload_dll(name))
        return capacity;
    for (size_t i = 0; i < count; ++i) {
        if (cstr_eq_ci(entries[i].name, name)) {
            entries[i].enabled = enabled;
            if (auto_discovered)
                entries[i].auto_discovered = true;
            entries[i].status = status;
            if (detail && detail[0])
                cstr_copy(entries[i].detail, sizeof(entries[i].detail), detail);
            return i;
        }
    }
    if (count >= capacity)
        return capacity;
    ChainloadEntry& e = entries[count];
    cstr_copy(e.name, sizeof(e.name), name);
    e.enabled = enabled;
    e.auto_discovered = auto_discovered;
    e.status = status;
    cstr_copy(e.detail, sizeof(e.detail), detail ? detail : "");
    e.isolated_mods_dir[0] = '\0';
    e.iat_hooks_patched = 0u;
    return count++;
}

inline void set_chainload_entry_isolation(
    ChainloadEntry* entries,
    size_t count,
    const char* name,
    const char* isolated_mods_dir,
    uint32_t iat_hooks_patched
) {
    if (!entries || !name || !name[0])
        return;
    for (size_t i = 0u; i < count; ++i) {
        if (cstr_eq_ci(entries[i].name, name)) {
            if (isolated_mods_dir && is_safe_isolated_mods_dir(isolated_mods_dir))
                cstr_copy(entries[i].isolated_mods_dir, sizeof(entries[i].isolated_mods_dir), isolated_mods_dir);
            else
                entries[i].isolated_mods_dir[0] = '\0';
            entries[i].iat_hooks_patched = iat_hooks_patched;
            return;
        }
    }
}

/* Verify `# Base SHA-256: <64-hex>\n` header on dt_mods.ingame.toml and return pointer
 * to the TOML body, or nullptr if missing, malformed, or stale against `expected_base_hash`. */
inline const char* match_ingame_toml_base_hash(const char* ingame_text, const char* expected_base_hash) {
    if (!ingame_text || !expected_base_hash || cstr_len(expected_base_hash) != 64u)
        return nullptr;
    constexpr size_t kPrefixLen = sizeof(kIngameChoiceHeader) - 1u;
    for (size_t i = 0; i < kPrefixLen; ++i) {
        if (ingame_text[i] != kIngameChoiceHeader[i])
            return nullptr;
    }
    for (size_t i = 0; i < 64u; ++i) {
        if (ingame_text[kPrefixLen + i] != expected_base_hash[i])
            return nullptr;
    }
    const char* after = ingame_text + kPrefixLen + 64u;
    if (*after == '\r')
        ++after;
    if (*after != '\n')
        return nullptr;
    return after + 1u;
}

/* Parse `[chainload]` (and optional `[ui]`) overrides from a base-hash-verified `dt_mods.ingame.toml` buffer.
 * Returns true if the base hash matched and overrides were applied; false if stale/invalid. */
inline bool parse_ingame_toml_chainload(
    const char* ingame_text,
    const char* expected_base_hash,
    ChainloadList& chainloads,
    HostUiConfig* ui_config = nullptr
) {
    const char* body = match_ingame_toml_base_hash(ingame_text, expected_base_hash);
    if (!body)
        return false;
    parse_dt_mods_toml(body, nullptr, 0u, &chainloads, ui_config);
    return true;
}

/* Serialize base-hash-bound `dt_mods.ingame.toml` containing `[enabled]` mod choices,
 * optional `[chainload]` overrides, and optional `[ui]` preferences without modifying
 * desktop-owned `dt_mods.toml`. */
inline bool serialize_ingame_toml(
    const char* base_hash,
    const DiscoveredPlugin* mods,
    size_t mod_count,
    const uint8_t* mod_enabled,
    const ChainloadEntry* chainloads,
    size_t chainload_count,
    const uint8_t* chainload_enabled,
    char* out,
    size_t out_cap,
    bool suppress_trust_warning = false
) {
    if (!base_hash || cstr_len(base_hash) != 64u || !out || !out_cap)
        return false;
    if (mod_count > 0u && (!mods || !mod_enabled))
        return false;
    if (chainload_count > 0u && (!chainloads || !chainload_enabled))
        return false;
    out[0] = '\0';
    bool fit = cstr_append(out, out_cap, kIngameChoiceHeader)
            && cstr_append(out, out_cap, base_hash)
            && cstr_append(out, out_cap, "\n[enabled]\n");
    for (size_t i = 0; i < mod_count && fit; ++i) {
        fit = cstr_append(out, out_cap, "\"")
           && cstr_append(out, out_cap, mods[i].id)
           && cstr_append(out, out_cap, mod_enabled[i] ? "\" = true\n" : "\" = false\n");
    }
    if (chainload_count > 0u && fit) {
        fit = cstr_append(out, out_cap, "\n[chainload]\n");
        for (size_t i = 0; i < chainload_count && fit; ++i) {
            if (!is_safe_chainload_dll(chainloads[i].name))
                continue;
            fit = cstr_append(out, out_cap, "\"")
               && cstr_append(out, out_cap, chainloads[i].name)
               && cstr_append(out, out_cap, chainload_enabled[i] ? "\" = true\n" : "\" = false\n");
        }
    }
    if (suppress_trust_warning && fit) {
        fit = cstr_append(out, out_cap, "\n[ui]\nsuppress_trust_warning = true\n");
    }
    if (!fit)
        out[0] = '\0';
    return fit;
}

inline bool is_zip_filename(const char* name) {
    if (!name || !name[0])
        return false;
    const size_t n = cstr_len(name);
    if (n < 5u)
        return false;
    return cstr_eq_ci(name + (n - 4u), ".zip");
}

inline const char* skip_reason_token(SkipReason r) {
    switch (r) {
    case SkipReason::None:               return "none";
    case SkipReason::Disabled:           return "disabled";
    case SkipReason::UnsupportedBuild:   return "unsupported_build";
    case SkipReason::Conflict:           return "conflict";
    case SkipReason::MissingRequirement: return "missing_requirement";
    case SkipReason::Cycle:              return "cycle";
    case SkipReason::InitFailed:         return "init_failed";
    case SkipReason::MissingProvider:    return "missing_provider";
    default:                             return "unknown";
    }
}

inline bool is_hex_sha256(const char* s) {
    if (!s)
        return false;
    for (size_t i = 0; i < 64u; ++i) {
        const char c = s[i];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex)
            return false;
    }
    return s[64u] == '\0';
}

inline bool is_hex_commit_id(const char* s) {
    if (!s)
        return false;
    for (size_t i = 0; i < 12u; ++i) {
        const char c = s[i];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex)
            return false;
    }
    return s[12u] == '\0';
}

// ============================================================================
// PE Section Lookup, Unique-Match AOB Scanner, .rdata String-Xref & Commit ID
// ============================================================================

inline bool find_pe_section_in_image(
    const uint8_t* base,
    uint32_t image_size,
    const char* sec_name,
    uint32_t& out_va,
    uint32_t& out_size
) {
    out_va = 0u;
    out_size = 0u;
    if (!base || image_size < 0x200u || !sec_name || !sec_name[0])
        return false;
    const size_t want_len = cstr_len(sec_name);
    if (want_len > 8u)
        return false;
    if (base[0] != 'M' || base[1] != 'Z')
        return false;
    const uint32_t pe_off = read_le32(base + 0x3Cu);
    if (pe_off > image_size || image_size - pe_off < 24u)
        return false;
    if (base[pe_off] != 'P' || base[pe_off + 1] != 'E' || base[pe_off + 2] != 0u || base[pe_off + 3] != 0u)
        return false;
    const uint16_t num_sections = read_le16(base + pe_off + 6u);
    const uint16_t opt_size = read_le16(base + pe_off + 20u);
    const size_t sec_table = static_cast<size_t>(pe_off) + 24u + static_cast<size_t>(opt_size);
    if (sec_table > image_size || (image_size - sec_table) / 40u < static_cast<size_t>(num_sections))
        return false;
    for (uint16_t i = 0u; i < num_sections; ++i) {
        const uint8_t* sh = base + sec_table + static_cast<size_t>(i) * 40u;
        bool match = true;
        for (size_t k = 0u; k < 8u; ++k) {
            const char c = (k < want_len) ? sec_name[k] : '\0';
            if (static_cast<char>(sh[k]) != c) {
                match = false;
                break;
            }
        }
        if (!match)
            continue;
        uint32_t vsize = read_le32(sh + 8u);
        const uint32_t vaddr = read_le32(sh + 12u);
        if (vaddr >= image_size)
            return false;
        if (vsize > image_size - vaddr)
            vsize = image_size - vaddr;
        out_va = vaddr;
        out_size = vsize;
        return true;
    }
    return false;
}

/* Fail-closed unique-match AOB scanner within a contiguous PE section buffer.
 * `mask == nullptr` requires exact match on every byte; otherwise `mask[i] == 0` is a wildcard.
 * Returns DT_MOD_OK iff exactly 1 match exists, DT_MOD_ERR_BYTES_MISMATCH on 0, DT_MOD_ERR_CONFLICT on >=2. */
inline uint32_t find_unique_pattern_in_region(
    const uint8_t* region,
    size_t region_size,
    uint32_t region_va,
    const uint8_t* bytes,
    const uint8_t* mask,
    size_t length,
    uint32_t* out_rva
) {
    if (!out_rva)
        return DT_MOD_ERR_INVALID_ARG;
    *out_rva = 0u;
    if (!region || !bytes || length == 0u)
        return DT_MOD_ERR_INVALID_ARG;

    size_t first_lit = length;
    if (!mask) {
        first_lit = 0u;
    } else {
        for (size_t i = 0u; i < length; ++i) {
            if (mask[i] != 0u) {
                first_lit = i;
                break;
            }
        }
    }
    if (first_lit >= length)
        return DT_MOD_ERR_INVALID_ARG;
    if (length > region_size)
        return DT_MOD_ERR_BYTES_MISMATCH;

    const uint8_t anchor = bytes[first_lit];
    const size_t last_off = region_size - length;
    uint32_t hits = 0u;
    uint32_t match_rva = 0u;
    for (size_t off = 0u; off <= last_off; ++off) {
        if (region[off + first_lit] != anchor)
            continue;
        bool ok = true;
        if (!mask) {
            for (size_t i = 0u; i < length; ++i) {
                if (region[off + i] != bytes[i]) {
                    ok = false;
                    break;
                }
            }
        } else {
            for (size_t i = 0u; i < length; ++i) {
                if (mask[i] != 0u && region[off + i] != bytes[i]) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok) {
            ++hits;
            if (hits > 1u)
                return DT_MOD_ERR_CONFLICT;
            match_rva = region_va + static_cast<uint32_t>(off);
        }
    }
    if (hits == 0u)
        return DT_MOD_ERR_BYTES_MISMATCH;
    *out_rva = match_rva;
    return DT_MOD_OK;
}

/* Fail-closed unique-match .rdata NUL-terminated string + .text RIP-relative LEA xref resolver.
 * Matches 7-byte x86-64 RIP-relative LEA instructions (`48 8D ?? disp32` or `4C 8D ?? disp32`
 * with ModRM mod=00, rm=101). Returns DT_MOD_OK iff both string and xref match uniquely. */
inline uint32_t find_unique_rdata_string_xref(
    const uint8_t* text,
    size_t text_size,
    uint32_t text_va,
    const uint8_t* rdata,
    size_t rdata_size,
    uint32_t rdata_va,
    const char* ascii_literal,
    uint32_t* out_ins_rva,
    uint32_t* out_str_rva
) {
    if (out_ins_rva)
        *out_ins_rva = 0u;
    if (out_str_rva)
        *out_str_rva = 0u;
    if (!text || !rdata || !ascii_literal || !ascii_literal[0] || (!out_ins_rva && !out_str_rva))
        return DT_MOD_ERR_INVALID_ARG;

    const size_t lit_len = cstr_len(ascii_literal);
    if (lit_len + 1u > rdata_size)
        return DT_MOD_ERR_BYTES_MISMATCH;

    uint32_t str_hits = 0u;
    uint32_t str_rva = 0u;
    const size_t last_str_off = rdata_size - (lit_len + 1u);
    for (size_t off = 0u; off <= last_str_off; ++off) {
        if (off > 0u && rdata[off - 1u] != 0u)
            continue;
        if (rdata[off + lit_len] != 0u)
            continue;
        if (!bytes_equal(reinterpret_cast<const char*>(rdata + off), ascii_literal, lit_len))
            continue;
        ++str_hits;
        if (str_hits > 1u)
            return DT_MOD_ERR_CONFLICT;
        str_rva = rdata_va + static_cast<uint32_t>(off);
    }
    if (str_hits == 0u)
        return DT_MOD_ERR_BYTES_MISMATCH;
    if (text_size < 7u)
        return DT_MOD_ERR_BYTES_MISMATCH;

    uint32_t xref_hits = 0u;
    uint32_t ins_rva = 0u;
    const size_t last_text_off = text_size - 7u;
    for (size_t off = 0u; off <= last_text_off; ++off) {
        const uint8_t rex = text[off];
        if ((rex != 0x48u && rex != 0x4Cu) || text[off + 1u] != 0x8Du || (text[off + 2u] & 0xC7u) != 0x05u)
            continue;
        const int32_t disp = static_cast<int32_t>(read_le32(text + off + 3u));
        const int64_t cur_rva = static_cast<int64_t>(text_va) + static_cast<int64_t>(off);
        const int64_t target = cur_rva + 7 + static_cast<int64_t>(disp);
        if (target != static_cast<int64_t>(str_rva))
            continue;
        ++xref_hits;
        if (xref_hits > 1u)
            return DT_MOD_ERR_CONFLICT;
        ins_rva = static_cast<uint32_t>(cur_rva);
    }
    if (xref_hits == 0u)
        return DT_MOD_ERR_BYTES_MISMATCH;

    if (out_ins_rva)
        *out_ins_rva = ins_rva;
    if (out_str_rva)
        *out_str_rva = str_rva;
    return DT_MOD_OK;
}

inline bool is_lower_hex_byte(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

inline bool is_12_lower_hex_nul(const uint8_t* p, size_t avail) {
    if (!p || avail < 13u || p[12] != 0u)
        return false;
    for (size_t i = 0u; i < 12u; ++i) {
        if (!is_lower_hex_byte(p[i]))
            return false;
    }
    return true;
}

/* Extract the read-only 12-hex embedded build commit ID from dirttown.exe `.rdata`
 * (e.g. `48a77946f76f` on staging 27267753, `9b728dc85f75` on 27184849).
 * Anchors on `\0--version\0<12-hex>\0` first, with `\0 (\0<12-hex>\0)\0` fallback.
 * Fails closed (`out_commit[0] = '\0'`, returns false) if absent or ambiguous. */
inline bool extract_embedded_commit_id(const uint8_t* rdata, size_t rdata_size, char out_commit[13]) {
    if (!out_commit)
        return false;
    out_commit[0] = '\0';
    if (!rdata || rdata_size < 16u)
        return false;

    auto scan_anchor = [&](const char* prefix, size_t prefix_len, const char* suffix, size_t suffix_len) -> bool {
        const size_t total = prefix_len + 13u + suffix_len;
        if (rdata_size < total)
            return false;
        bool found = false;
        char candidate[13]{};
        const size_t last = rdata_size - total;
        for (size_t off = 0u; off <= last; ++off) {
            if (off > 0u && rdata[off - 1u] != 0u)
                continue;
            if (!bytes_equal(reinterpret_cast<const char*>(rdata + off), prefix, prefix_len))
                continue;
            const uint8_t* hex_ptr = rdata + off + prefix_len;
            if (!is_12_lower_hex_nul(hex_ptr, rdata_size - (off + prefix_len)))
                continue;
            if (suffix_len > 0u
                && !bytes_equal(reinterpret_cast<const char*>(hex_ptr + 13u), suffix, suffix_len))
                continue;
            if (!found) {
                for (size_t k = 0u; k < 12u; ++k)
                    candidate[k] = static_cast<char>(hex_ptr[k]);
                candidate[12] = '\0';
                found = true;
            } else if (!bytes_equal(candidate, reinterpret_cast<const char*>(hex_ptr), 12u)) {
                return false;
            }
        }
        if (!found)
            return false;
        cstr_copy(out_commit, 13u, candidate);
        return true;
    };

    constexpr char kVerAnchor[] = "--version\0";
    if (scan_anchor(kVerAnchor, sizeof(kVerAnchor) - 1u, "", 0u))
        return true;

    constexpr char kParenPrefix[] = " (\0";
    constexpr char kParenSuffix[] = ")\0";
    if (scan_anchor(kParenPrefix, sizeof(kParenPrefix) - 1u, kParenSuffix, sizeof(kParenSuffix) - 1u))
        return true;

    return false;
}

/* Reject filesystem paths, drive prefixes, and 15+ digit numeric account IDs (e.g. Steam64) from diagnostics output. */
inline bool is_privacy_safe_token(const char* s) {
    if (!s || !s[0])
        return false;
    size_t digits_run = 0u;
    for (size_t i = 0; s[i]; ++i) {
        const char c = s[i];
        if (c == '\\' || c == '/' || c == ':' || c == '\r' || c == '\n')
            return false;
        if (c >= '0' && c <= '9') {
            ++digits_run;
            if (digits_run >= 15u)
                return false;
        } else {
            digits_run = 0u;
        }
    }
    return true;
}

struct DiagnosticsSnapshot {
    const char* host_version;
    const char* build_id;
    const char* exe_sha256;
    const char* exe_commit_id;
    int32_t active_hotkey_vk;
    bool builtin_mods_menu_enabled;
    bool ui_hooks_installed;
    bool ep_bounced;
    uint32_t unextracted_zip_count;
    size_t call_hook_count;
    size_t jump_hook_count;
    size_t sdl_hook_count;
    size_t patch_count;
    size_t graphics_row_count;
    size_t mod_settings_count;
    size_t service_count;
    size_t post_init_count;
    const DiscoveredPlugin* mods;
    size_t mod_count;
    const ChainloadEntry* chainloads;
    size_t chainload_count;
};

/* Format a bounded, privacy-scrubbed `dt_diagnostics.txt` report.
 * Never emits full filesystem paths, drive letters, usernames, or Steam account IDs. */
inline size_t format_diagnostics_report(
    const DiagnosticsSnapshot& snap,
    char* out,
    size_t out_cap
) {
    if (!out || !out_cap)
        return 0u;
    out[0] = '\0';

    auto put = [&](const char* s) { cstr_append(out, out_cap, s); };
    auto put_u32 = [&](uint32_t v) { cstr_append_u32(out, out_cap, v); };

    put("Dirt Town Native Mod Loader Diagnostics Report\n");
    put("==============================================\n");
    put("host_version: ");
    put((snap.host_version && is_privacy_safe_token(snap.host_version)) ? snap.host_version : kHostVersion);
    put("\nbuild_id: ");
    put((snap.build_id && is_privacy_safe_token(snap.build_id)) ? snap.build_id : "unknown");
    put("\nexe_sha256: ");
    put(is_hex_sha256(snap.exe_sha256) ? snap.exe_sha256 : "unavailable");
    put("\nexe_commit_id: ");
    put(is_hex_commit_id(snap.exe_commit_id) ? snap.exe_commit_id : "unavailable");
    put("\nmods_menu_enabled: ");
    put(snap.builtin_mods_menu_enabled ? "true" : "false");
    put("\nui_hooks_installed: ");
    put(snap.ui_hooks_installed ? "true" : "false");
    put("\nactive_hotkey: ");
    put(hotkey_vk_label(snap.active_hotkey_vk));
    put("\nep_bounced: ");
    put(snap.ep_bounced ? "true" : "false");
    put("\nunextracted_zips_in_mod_roots: ");
    put_u32(snap.unextracted_zip_count);
    put("\nhooks: call=");
    put_u32(static_cast<uint32_t>(snap.call_hook_count));
    put(" jump=");
    put_u32(static_cast<uint32_t>(snap.jump_hook_count));
    put(" sdl=");
    put_u32(static_cast<uint32_t>(snap.sdl_hook_count));
    put(" patch=");
    put_u32(static_cast<uint32_t>(snap.patch_count));
    put(" gfx_rows=");
    put_u32(static_cast<uint32_t>(snap.graphics_row_count));
    put(" mod_settings=");
    put_u32(static_cast<uint32_t>(snap.mod_settings_count));
    put(" services=");
    put_u32(static_cast<uint32_t>(snap.service_count));
    put(" post_init=");
    put_u32(static_cast<uint32_t>(snap.post_init_count));

    const CoopLoadoutSummary coop = summarize_coop_loadout(snap.mods, snap.mod_count, nullptr);
    put("\ncoop_loadout: worst=");
    put(multiplayer_scope_token(coop.worst_scope));
    put(" enabled=");
    put_u32(static_cast<uint32_t>(coop.total_enabled));
    put(" client=");
    put_u32(static_cast<uint32_t>(coop.client_only));
    put(" all_players=");
    put_u32(static_cast<uint32_t>(coop.all_players));
    put(" solo=");
    put_u32(static_cast<uint32_t>(coop.solo_only));
    put(" unknown=");
    put_u32(static_cast<uint32_t>(coop.unknown));

    put("\n\n[chainload] (");
    put_u32(static_cast<uint32_t>(snap.chainload_count));
    put(")\n");
    if (snap.chainload_count == 0u || !snap.chainloads) {
        put("  (none)\n");
    } else {
        for (size_t i = 0; i < snap.chainload_count; ++i) {
            const ChainloadEntry& c = snap.chainloads[i];
            if (!is_safe_chainload_dll(c.name))
                continue;
            put("  - ");
            put(c.name);
            put(" | source=");
            put(c.auto_discovered ? "auto" : "config");
            put(" | enabled=");
            put(c.enabled ? "true" : "false");
            put(" | state=");
            put(chainload_entry_status_label(c.status));
            if (c.detail[0] && is_privacy_safe_token(c.detail)) {
                put(" | detail=");
                put(c.detail);
            }
            if (c.isolated_mods_dir[0] && is_safe_isolated_mods_dir(c.isolated_mods_dir)) {
                put(" | iat_mods_dir=");
                put(c.isolated_mods_dir);
                put(" | iat_slots=");
                put_u32(c.iat_hooks_patched);
            }
            put("\n");
        }
    }

    put("\n[plugins] (");
    put_u32(static_cast<uint32_t>(snap.mod_count));
    put(")\n");
    if (snap.mod_count == 0u || !snap.mods) {
        put("  (none)\n");
    } else {
        for (size_t i = 0; i < snap.mod_count; ++i) {
            const DiscoveredPlugin& p = snap.mods[i];
            if (!is_safe_segment(p.id))
                continue;
            put("  - ");
            put(p.id);
            put(" | root=");
            put(plugin_root_dirname(p.root));
            put(" | mp=");
            put(multiplayer_scope_token(p.mp_scope));
            put(" | enabled=");
            put(p.enabled ? "true" : "false");
            put(" | loaded=");
            put(p.runtime_active ? "true" : "false");
            put(" | skip=");
            put(skip_reason_token(p.skip_reason));
            if (p.requires_csv[0] && is_privacy_safe_token(p.requires_csv)) {
                put(" | requires=");
                put(p.requires_csv);
            }
            if (p.conflicts_csv[0] && is_privacy_safe_token(p.conflicts_csv)) {
                put(" | conflicts=");
                put(p.conflicts_csv);
            }
            if (p.skip_reason == SkipReason::MissingProvider && is_safe_segment(p.skip_detail)) {
                put(" | missing_provider=");
                put(p.skip_detail);
            } else if (p.skip_detail[0] && is_privacy_safe_token(p.skip_detail)) {
                put(" | detail=");
                put(p.skip_detail);
            }
            put("\n");
        }
    }
    return cstr_len(out);
}

/* ============================================================================
 * Opt-in Per-DLL IAT `mods/` Virtualization (Path Rewriting & PE32+ IAT Patch)
 * ============================================================================ */

template <typename CharT>
inline bool vfs_is_slash(CharT c) {
    return c == static_cast<CharT>('\\') || c == static_cast<CharT>('/');
}

template <typename CharT>
inline CharT vfs_ascii_lower(CharT c) {
    if (c >= static_cast<CharT>('A') && c <= static_cast<CharT>('Z'))
        return static_cast<CharT>(c - static_cast<CharT>('A') + static_cast<CharT>('a'));
    return c;
}

template <typename CharT>
inline bool vfs_char_eq_path(CharT a, CharT b) {
    if (vfs_is_slash(a) && vfs_is_slash(b))
        return true;
    return vfs_ascii_lower(a) == vfs_ascii_lower(b);
}

template <typename CharT>
inline size_t vfs_len(const CharT* s) {
    size_t n = 0u;
    if (!s)
        return 0u;
    while (s[n] != static_cast<CharT>(0))
        ++n;
    return n;
}

template <typename CharT>
inline bool vfs_match_lit_ci(const CharT* s, const char* lit, size_t& out_next) {
    size_t i = 0u;
    while (lit[i]) {
        if (s[i] == static_cast<CharT>(0) || !vfs_char_eq_path(s[i], static_cast<CharT>(static_cast<uint8_t>(lit[i]))))
            return false;
        ++i;
    }
    out_next = i;
    return true;
}

/* Match `prefix` against `input[pos..]` treating `/` and `\` identically and collapsing
 * consecutive slashes. Returns true iff `prefix` matches up to a clean boundary. */
template <typename CharT>
inline bool vfs_match_path_prefix(const CharT* input, size_t start, const CharT* prefix, size_t prefix_start, size_t& out_after) {
    size_t p = prefix_start;
    size_t i = start;
    // Strip trailing slashes from prefix logically.
    size_t p_end = vfs_len(prefix);
    while (p_end > p && vfs_is_slash(prefix[p_end - 1u]))
        --p_end;
    if (p >= p_end)
        return false;
    while (p < p_end) {
        if (vfs_is_slash(prefix[p])) {
            while (p < p_end && vfs_is_slash(prefix[p]))
                ++p;
            if (input[i] == static_cast<CharT>(0) || !vfs_is_slash(input[i]))
                return false;
            while (input[i] != static_cast<CharT>(0) && vfs_is_slash(input[i]))
                ++i;
            continue;
        }
        if (input[i] == static_cast<CharT>(0) || !vfs_char_eq_path(input[i], prefix[p]))
            return false;
        ++i;
        ++p;
    }
    if (input[i] != static_cast<CharT>(0) && !vfs_is_slash(input[i]))
        return false;
    out_after = i;
    return true;
}

/* Rewrite `<game_dir>\mods[\...]`, `\\?\<game_dir>\mods[\...]`, `\\?\UNC\...\mods[\...]`,
 * or relative `[.\]*mods[\...]` to point at `<target_rel>` (with `\` separators).
 * Leaves unrelated paths (`mods_backup`, `modsettings.toml`, other directories) untouched. */
template <typename CharT>
inline bool rewrite_isolated_mods_path_t(
    const CharT* input,
    const CharT* game_dir,
    const CharT* target_rel,
    CharT* out,
    size_t out_cap
) {
    if (!input || !input[0] || !game_dir || !game_dir[0] || !target_rel || !target_rel[0] || !out || out_cap < 2u)
        return false;
    out[0] = static_cast<CharT>(0);

    size_t mods_pos = 0u;
    bool has_abs_prefix = false;
    size_t abs_prefix_len = 0u; // Exact prefix length in `input` before `mods` (including separator).

    // 1. Check `\\?\UNC\...` (only when game_dir is a UNC path `\\server\share...`).
    size_t unc_len = 0u;
    size_t ext_len = 0u;
    if (vfs_is_slash(game_dir[0]) && vfs_is_slash(game_dir[1]) && !vfs_is_slash(game_dir[2])
        && vfs_match_lit_ci(input, "\\\\?\\UNC\\", unc_len)) {
        size_t after_gd = 0u;
        if (vfs_match_path_prefix(input, unc_len, game_dir, 2u, after_gd) && vfs_is_slash(input[after_gd])) {
            size_t scan = after_gd;
            while (vfs_is_slash(input[scan]))
                ++scan;
            has_abs_prefix = true;
            abs_prefix_len = scan;
            mods_pos = scan;
        } else {
            return false;
        }
    } else if (vfs_match_lit_ci(input, "\\\\?\\", ext_len)) {
        size_t after_gd = 0u;
        if (vfs_match_path_prefix(input, ext_len, game_dir, 0u, after_gd) && vfs_is_slash(input[after_gd])) {
            size_t scan = after_gd;
            while (vfs_is_slash(input[scan]))
                ++scan;
            has_abs_prefix = true;
            abs_prefix_len = scan;
            mods_pos = scan;
        } else {
            return false;
        }
    } else {
        size_t after_gd = 0u;
        if (vfs_match_path_prefix(input, 0u, game_dir, 0u, after_gd) && vfs_is_slash(input[after_gd])) {
            size_t scan = after_gd;
            while (vfs_is_slash(input[scan]))
                ++scan;
            has_abs_prefix = true;
            abs_prefix_len = scan;
            mods_pos = scan;
        } else {
            // Check relative `[.\]*mods([\/...]|$)`. Reject rooted or drive-qualified paths.
            if (vfs_is_slash(input[0]))
                return false;
            if (input[1] == static_cast<CharT>(':'))
                return false;
            size_t scan = 0u;
            while (input[scan] == static_cast<CharT>('.') && vfs_is_slash(input[scan + 1u])) {
                scan += 2u;
                while (vfs_is_slash(input[scan]))
                    ++scan;
            }
            mods_pos = scan;
        }
    }

    // Verify exact segment `mods` followed strictly by NUL or slash.
    size_t mods_len = 0u;
    if (!vfs_match_lit_ci(input + mods_pos, "mods", mods_len))
        return false;
    const size_t suffix_pos = mods_pos + mods_len;
    if (input[suffix_pos] != static_cast<CharT>(0) && !vfs_is_slash(input[suffix_pos]))
        return false;

    const size_t target_len = vfs_len(target_rel);
    const size_t suffix_len = vfs_len(input + suffix_pos);
    const size_t prefix_copy = has_abs_prefix ? abs_prefix_len : 0u;
    if (prefix_copy + target_len + suffix_len >= out_cap)
        return false;

    size_t w = 0u;
    for (size_t k = 0u; k < prefix_copy; ++k)
        out[w++] = input[k];
    for (size_t k = 0u; k < target_len; ++k) {
        const CharT tc = target_rel[k];
        out[w++] = (tc == static_cast<CharT>('/')) ? static_cast<CharT>('\\') : tc;
    }
    for (size_t k = 0u; k < suffix_len; ++k)
        out[w++] = input[suffix_pos + k];
    out[w] = static_cast<CharT>(0);
    return true;
}

inline bool rewrite_isolated_mods_path_w(
    const char16_t* input,
    const char16_t* game_dir,
    const char16_t* target_rel,
    char16_t* out,
    size_t out_cap
) {
    return rewrite_isolated_mods_path_t<char16_t>(input, game_dir, target_rel, out, out_cap);
}

inline bool rewrite_isolated_mods_path_a(
    const char* input,
    const char* game_dir,
    const char* target_rel,
    char* out,
    size_t out_cap
) {
    return rewrite_isolated_mods_path_t<char>(input, game_dir, target_rel, out, out_cap);
}

/* Return true iff `input` points inside `<game_dir>\<target_rel>` (or relative `<target_rel>`),
 * used by LoadLibrary* IAT thunks to propagate isolation to child DLLs from that folder. */
template <typename CharT>
inline bool is_path_under_isolated_dir_t(
    const CharT* input,
    const CharT* game_dir,
    const CharT* target_rel
) {
    if (!input || !input[0] || !game_dir || !game_dir[0] || !target_rel || !target_rel[0])
        return false;
    size_t rel_pos = 0u;
    size_t unc_len = 0u;
    size_t ext_len = 0u;
    if (vfs_is_slash(game_dir[0]) && vfs_is_slash(game_dir[1]) && !vfs_is_slash(game_dir[2])
        && vfs_match_lit_ci(input, "\\\\?\\UNC\\", unc_len)) {
        size_t after_gd = 0u;
        if (!vfs_match_path_prefix(input, unc_len, game_dir, 2u, after_gd) || !vfs_is_slash(input[after_gd]))
            return false;
        rel_pos = after_gd;
        while (vfs_is_slash(input[rel_pos]))
            ++rel_pos;
    } else if (vfs_match_lit_ci(input, "\\\\?\\", ext_len)) {
        size_t after_gd = 0u;
        if (!vfs_match_path_prefix(input, ext_len, game_dir, 0u, after_gd) || !vfs_is_slash(input[after_gd]))
            return false;
        rel_pos = after_gd;
        while (vfs_is_slash(input[rel_pos]))
            ++rel_pos;
    } else {
        size_t after_gd = 0u;
        if (vfs_match_path_prefix(input, 0u, game_dir, 0u, after_gd) && vfs_is_slash(input[after_gd])) {
            rel_pos = after_gd;
            while (vfs_is_slash(input[rel_pos]))
                ++rel_pos;
        } else {
            if (vfs_is_slash(input[0]) || input[1] == static_cast<CharT>(':'))
                return false;
            size_t scan = 0u;
            while (input[scan] == static_cast<CharT>('.') && vfs_is_slash(input[scan + 1u])) {
                scan += 2u;
                while (vfs_is_slash(input[scan]))
                    ++scan;
            }
            rel_pos = scan;
        }
    }
    size_t after_target = 0u;
    return vfs_match_path_prefix(input, rel_pos, target_rel, 0u, after_target);
}

inline bool is_path_under_isolated_dir_w(const char16_t* input, const char16_t* game_dir, const char16_t* target_rel) {
    return is_path_under_isolated_dir_t<char16_t>(input, game_dir, target_rel);
}

inline bool is_path_under_isolated_dir_a(const char* input, const char* game_dir, const char* target_rel) {
    return is_path_under_isolated_dir_t<char>(input, game_dir, target_rel);
}

inline bool cstr_starts_with_ci(const char* s, const char* prefix) {
    if (!s || !prefix)
        return false;
    for (size_t i = 0u; prefix[i]; ++i) {
        if (!s[i] || chainload_ascii_lower(s[i]) != chainload_ascii_lower(prefix[i]))
            return false;
    }
    return true;
}

inline bool is_vfs_target_import_dll(const char* dll_name) {
    if (!dll_name || !dll_name[0])
        return false;
    return cstr_eq_ci(dll_name, "kernel32.dll")
        || cstr_eq_ci(dll_name, "kernelbase.dll")
        || cstr_starts_with_ci(dll_name, "api-ms-win-core-file-")
        || cstr_starts_with_ci(dll_name, "api-ms-win-core-libraryloader-");
}

inline bool match_vfs_api_name(const char* fn_name, VfsApiId& out_id) {
    if (!fn_name || !fn_name[0])
        return false;
    struct Entry { const char* name; VfsApiId id; };
    static constexpr Entry kTable[kVfsApiCount] = {
        { "CreateFileW",          VfsApiId::CreateFileW },
        { "CreateFileA",          VfsApiId::CreateFileA },
        { "CreateFile2",          VfsApiId::CreateFile2 },
        { "FindFirstFileW",       VfsApiId::FindFirstFileW },
        { "FindFirstFileA",       VfsApiId::FindFirstFileA },
        { "FindFirstFileExW",     VfsApiId::FindFirstFileExW },
        { "FindFirstFileExA",     VfsApiId::FindFirstFileExA },
        { "GetFileAttributesW",   VfsApiId::GetFileAttributesW },
        { "GetFileAttributesA",   VfsApiId::GetFileAttributesA },
        { "GetFileAttributesExW", VfsApiId::GetFileAttributesExW },
        { "GetFileAttributesExA", VfsApiId::GetFileAttributesExA },
        { "CreateDirectoryW",     VfsApiId::CreateDirectoryW },
        { "CreateDirectoryA",     VfsApiId::CreateDirectoryA },
        { "RemoveDirectoryW",     VfsApiId::RemoveDirectoryW },
        { "RemoveDirectoryA",     VfsApiId::RemoveDirectoryA },
        { "DeleteFileW",          VfsApiId::DeleteFileW },
        { "DeleteFileA",          VfsApiId::DeleteFileA },
        { "MoveFileW",            VfsApiId::MoveFileW },
        { "MoveFileA",            VfsApiId::MoveFileA },
        { "MoveFileExW",          VfsApiId::MoveFileExW },
        { "MoveFileExA",          VfsApiId::MoveFileExA },
        { "CopyFileW",            VfsApiId::CopyFileW },
        { "CopyFileA",            VfsApiId::CopyFileA },
        { "CopyFile2",            VfsApiId::CopyFile2 },
        { "LoadLibraryW",         VfsApiId::LoadLibraryW },
        { "LoadLibraryA",         VfsApiId::LoadLibraryA },
        { "LoadLibraryExW",       VfsApiId::LoadLibraryExW },
        { "LoadLibraryExA",       VfsApiId::LoadLibraryExA },
    };
    for (size_t i = 0u; i < kVfsApiCount; ++i) {
        if (cstr_eq(fn_name, kTable[i].name)) {
            out_id = kTable[i].id;
            return true;
        }
    }
    return false;
}

inline bool read_bounded_pe_cstr(
    const uint8_t* image_base,
    size_t image_size,
    uint64_t rva,
    char* out,
    size_t out_cap
) {
    if (!image_base || !out || out_cap < 2u || rva >= image_size)
        return false;
    size_t n = 0u;
    while (n + 1u < out_cap && rva + n < image_size) {
        const uint8_t ch = image_base[rva + n];
        if (ch == 0u) {
            out[n] = '\0';
            return n > 0u;
        }
        out[n++] = static_cast<char>(ch);
    }
    out[0] = '\0';
    return false;
}

/* Bounds-checked PE32+ Import Address Table (IAT) patcher for opt-in per-DLL `mods/`
 * virtualization. Walks only `kernel32.dll` / `kernelbase.dll` / `api-ms-win-core-file-*` /
 * `api-ms-win-core-libraryloader-*` descriptors, skips ordinal and already-hooked slots,
 * and invokes `write_slot(VfsApiId, void** iat_slot, void* orig_ptr, void* thunk_ptr)`. */
template <typename ResolveThunkFn, typename IsOwnThunkFn, typename WriteSlotFn>
inline size_t patch_pe64_iat_for_vfs(
    uint8_t* image_base,
    size_t image_size_hint,
    ResolveThunkFn&& resolve_thunk,
    IsOwnThunkFn&& is_own_thunk,
    WriteSlotFn&& write_slot
) {
    if (!image_base)
        return 0u;
    if (image_size_hint != 0u && image_size_hint < 0x100u)
        return 0u;
    if (image_base[0] != 'M' || image_base[1] != 'Z')
        return 0u;
    const uint32_t pe_off = read_le32(image_base + 0x3Cu);
    if (pe_off < 0x40u || pe_off > 0x100000u)
        return 0u;
    const size_t min_pe_end = static_cast<size_t>(pe_off) + 24u + 128u;
    if (image_size_hint != 0u && min_pe_end > image_size_hint)
        return 0u;
    if (image_base[pe_off] != 'P' || image_base[pe_off + 1u] != 'E'
        || image_base[pe_off + 2u] != 0u || image_base[pe_off + 3u] != 0u)
        return 0u;
    const uint16_t machine = read_le16(image_base + pe_off + 4u);
    if (machine != 0x8664u)
        return 0u;
    const uint8_t* opt = image_base + pe_off + 24u;
    const uint16_t magic = read_le16(opt);
    if (magic != 0x020Bu) // PE32+
        return 0u;
    const uint32_t size_of_image = read_le32(opt + 56u);
    if (size_of_image < min_pe_end)
        return 0u;
    const size_t img_size = (image_size_hint != 0u && image_size_hint < size_of_image)
        ? image_size_hint
        : static_cast<size_t>(size_of_image);
    const uint32_t num_dirs = read_le32(opt + 108u);
    if (num_dirs <= 1u)
        return 0u;
    const uint32_t imp_rva = read_le32(opt + 112u + 8u);
    const uint32_t imp_size = read_le32(opt + 112u + 12u);
    if (imp_rva == 0u || imp_size < 20u || static_cast<uint64_t>(imp_rva) + 20u > img_size)
        return 0u;

    size_t patched = 0u;
    constexpr size_t kMaxDescriptors = 256u;
    constexpr size_t kMaxThunksPerDll = 4096u;

    for (size_t d = 0u; d < kMaxDescriptors; ++d) {
        const uint64_t desc_off = static_cast<uint64_t>(imp_rva) + d * 20u;
        if (desc_off + 20u > img_size)
            break;
        const uint8_t* desc = image_base + desc_off;
        const uint32_t orig_first_thunk = read_le32(desc + 0u);
        const uint32_t name_rva = read_le32(desc + 12u);
        const uint32_t first_thunk = read_le32(desc + 16u);
        if (orig_first_thunk == 0u && name_rva == 0u && first_thunk == 0u)
            break;
        if (orig_first_thunk == 0u || name_rva == 0u || first_thunk == 0u)
            continue;

        char dll_name[64]{};
        if (!read_bounded_pe_cstr(image_base, img_size, name_rva, dll_name, sizeof(dll_name)))
            continue;
        if (!is_vfs_target_import_dll(dll_name))
            continue;

        for (size_t k = 0u; k < kMaxThunksPerDll; ++k) {
            const uint64_t ilt_off = static_cast<uint64_t>(orig_first_thunk) + k * 8u;
            const uint64_t iat_off = static_cast<uint64_t>(first_thunk) + k * 8u;
            if (ilt_off + 8u > img_size || iat_off + 8u > img_size)
                break;
            const uint64_t ilt_val = read_le64(image_base + ilt_off);
            if (ilt_val == 0u)
                break;
            if ((ilt_val & (1ULL << 63)) != 0u)
                continue; // Ordinal import; skip cleanly.

            char fn_name[64]{};
            if (!read_bounded_pe_cstr(image_base, img_size, ilt_val + 2u, fn_name, sizeof(fn_name)))
                continue;
            VfsApiId api_id{};
            if (!match_vfs_api_name(fn_name, api_id))
                continue;

            auto* iat_slot = reinterpret_cast<void**>(image_base + iat_off);
            void* cur = *iat_slot;
            void* thunk = resolve_thunk(api_id);
            if (!cur || !thunk || cur == thunk || is_own_thunk(cur))
                continue;
            if (write_slot(api_id, iat_slot, cur, thunk))
                ++patched;
        }
    }
    return patched;
}

inline bool should_show_missing_provider_graphics_row(const char* plugin_id) {
    return plugin_id && (cstr_eq_ci(plugin_id, "dlss") || cstr_eq_ci(plugin_id, "fsr"));
}

inline void format_missing_provider_mod_settings_notice(const DiscoveredPlugin& p, char* out, size_t cap) {
    if (!out || !cap)
        return;
    out[0] = '\0';
    const char* prov = p.skip_detail[0] ? p.skip_detail : "required DLL";
    cstr_copy(out, cap, "Missing ");
    cstr_append(out, cap, prov);
    cstr_append(out, cap, " - place beside dirttown.exe or in ");
    cstr_append(out, cap, plugin_root_dirname(p.root));
    cstr_append(out, cap, "/");
    cstr_append(out, cap, p.id[0] ? p.id : "mod");
    cstr_append(out, cap, "/ and restart.");
}

inline void format_missing_provider_graphics_hint(const DiscoveredPlugin& p, char* out, size_t cap) {
    if (!out || !cap)
        return;
    out[0] = '\0';
    const char* prov = p.skip_detail[0] ? p.skip_detail : "provider DLL";
    cstr_copy(out, cap, "Missing ");
    cstr_append(out, cap, prov);
    cstr_append(out, cap, " (place beside dirttown.exe or in mod folder)");
}

} // namespace dt_host
