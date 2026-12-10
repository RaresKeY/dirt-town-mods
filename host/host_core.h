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

constexpr size_t kTrampolineCapacity = 128 * 1024;
constexpr size_t kMaxHooks = 512;
constexpr size_t kMaxGraphicsRows = 64;
constexpr size_t kMaxModSettingsSections = 32;
constexpr size_t kMaxServices = 32;
constexpr size_t kMaxPostInit = 32;
constexpr size_t kMaxChainloads = 8;
constexpr size_t kMaxChainloadName = 128;
constexpr size_t kMaxMods = 64;
constexpr size_t kMaxPath = 512;
constexpr size_t kMaxJsonBytes = 65536;
constexpr size_t kConfigCapacity = 16384;
constexpr size_t kMaxTxWrites = 256;
constexpr size_t kMaxTxChainUpdates = 128;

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
    bool enabled;             // Configured choice (preserved for F6 UI)
    bool allow_unknown_build;
    bool runtime_active;      // True only after dt_mod_init returns DT_MOD_OK
    SkipReason skip_reason;
    char skip_detail[96];     // Conflicting/missing mod id, missing provider DLL, or init error detail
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

/* Depth- and string-aware JSON object member lookup.
 * Searches ONLY direct keys of the JSON object beginning at `obj_start` (which may have
 * leading whitespace before '{'). Skips nested objects, arrays, and string values cleanly. */
inline const char* find_json_member(const char* obj_start, const char* key) {
    if (!obj_start || !key || !key[0])
        return nullptr;
    const size_t klen = cstr_len(key);
    const char* p = obj_start;
    while (is_json_ws(*p))
        ++p;
    if (*p != '{')
        return nullptr;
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
        while (*p && !is_json_delim(*p))
            ++p;
        return true;
    };

    for (;;) {
        skip_ws();
        if (*p == '}' || *p == '\0')
            return nullptr;
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p != '"')
            return nullptr;
        const char* kstart = p + 1;
        if (!skip_string())
            return nullptr;
        const size_t actual_klen = static_cast<size_t>((p - 1) - kstart);
        skip_ws();
        if (*p != ':')
            return nullptr;
        ++p;
        skip_ws();
        if (actual_klen == klen && bytes_equal(kstart, key, klen))
            return p;
        if (!skip_value())
            return nullptr;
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
    if (cstr_eq(exe_sha256, kStockBuild27184849Sha))
        return "27184849";
    if (cstr_eq(exe_sha256, kStockBuild27140130Sha))
        return "27140130";
    return "unknown";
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

/* Check whether all IDs in `plugin.requires_list` are present in `flags[k] != 0`.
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
            if (is_on && cstr_eq(mods[k].id, dep)) {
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
                bool named = false;
                for (size_t k = 0; k < count; ++k) {
                    if (cstr_eq(mods[k].id, missing)) {
                        append_plugin_label(detail_out, detail_cap, mods[k]);
                        named = true;
                        break;
                    }
                }
                if (!named)
                    cstr_append(detail_out, detail_cap, missing[0] ? missing : "<unknown>");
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

struct ChainloadList {
    char names[kMaxChainloads][kMaxChainloadName];
    size_t count;
    char disabled_names[kMaxChainloads][kMaxChainloadName];
    size_t disabled_count;
    bool auto_discover;

    void reset() {
        count = 0u;
        disabled_count = 0u;
        auto_discover = true;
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
        if (disabled_count >= kMaxChainloads)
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
    ChainloadList* chainloads = nullptr
) {
    enum Sec { sec_none, sec_enabled, sec_priority, sec_chainload };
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
    char name[64];
    uint32_t version;
    const void* ptr;
};

struct ServiceRegistry {
    ServiceRecord records[kMaxServices];
    size_t count;

    uint32_t register_service(const char* name, uint32_t version, const void* ptr) {
        if (!name || !name[0] || !ptr || version == 0u)
            return DT_MOD_ERR_INVALID_ARG;
        if (cstr_len(name) >= sizeof(records[0].name))
            return DT_MOD_ERR_INVALID_ARG;
        for (size_t i = 0; i < count; ++i) {
            if (cstr_eq(records[i].name, name))
                return DT_MOD_ERR_CONFLICT;
        }
        if (count >= kMaxServices)
            return DT_MOD_ERR_LIMIT_REACHED;
        auto& rec = records[count++];
        cstr_copy(rec.name, sizeof(rec.name), name);
        rec.version = version;
        rec.ptr = ptr;
        return DT_MOD_OK;
    }

    const void* query_service(const char* name, uint32_t min_version, uint32_t* out_version) const {
        if (out_version)
            *out_version = 0u;
        if (!name || !name[0])
            return nullptr;
        for (size_t i = 0; i < count; ++i) {
            if (cstr_eq(records[i].name, name)) {
                if (records[i].version < min_version)
                    return nullptr;
                if (out_version)
                    *out_version = records[i].version;
                return records[i].ptr;
            }
        }
        return nullptr;
    }

    void rollback_to(size_t saved_count) {
        if (saved_count < count) {
            for (size_t i = saved_count; i < count; ++i) {
                records[i].name[0] = '\0';
                records[i].version = 0u;
                records[i].ptr = nullptr;
            }
            count = saved_count;
        }
    }
};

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
        const float h = (measured_units && measured_units[i] > 0.1f) ? measured_units[i] : default_units;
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

} // namespace dt_host
