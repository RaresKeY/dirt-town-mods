#pragma once
/* Dirt Town Asset & TOML Overlay — Freestanding Core Logic (overlay_core.h)
 *
 * Pure, zero-CRT, Win32-independent logic shared between plugin_main.cpp (asset_overlay.dll)
 * and native ASan+UBSan unit tests + microbenchmarks (tests/test_asset_overlay.cpp):
 *   - Safe data.pack & game-dir relative path normalization (rejects traversal / absolute paths)
 *   - O(1) open-addressed FNV-1a file, TOML-patch, site-edit, and virtual-directory index
 *   - Deterministic, comment-preserving key-level TOML merger + [[array_table]] appender
 *   - Pure zero-CRT parsers for dt_overlays/order.toml and dt_overlays/site_edits.toml
 *   - Single-occurrence fail-closed in-memory [[site_edit]] applier
 *   - Fail-closed unique AOB pattern scanner & bounds-checked PE section locator
 *   - GCC/MinGW libstdc++ SSO std::string & std::vector<std::string> ABI helpers
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_overlay {

constexpr size_t kMaxPackPath = 192;
constexpr size_t kMaxDiskPath = 512;
constexpr size_t kMaxChildName = 96;
constexpr size_t kMaxOverlayId = 64;
constexpr size_t kMaxOverlayRoots = 256;
constexpr size_t kMaxFiles = 2048;
constexpr size_t kMaxPatches = 512;
constexpr size_t kMaxDirs = 1024;
constexpr size_t kMaxDirChildren = 4096;
constexpr size_t kHashSlots = 4096;    // Power of 2 >= 2 * kMaxFiles
constexpr size_t kDirHashSlots = 2048; // Power of 2 >= 2 * kMaxDirs
constexpr size_t kEmptySlot = 0xFFFFFFFFu;
constexpr size_t kMaxTomlOps = 512;
constexpr size_t kMaxTomlAppends = 128;
constexpr size_t kMaxNormKeyLen = 192;
constexpr size_t kTomlNormPoolCap = 65536;
constexpr size_t kMaxSiteEdits = 256;
constexpr size_t kMaxSiteEditFind = 512;
constexpr size_t kMaxSiteEditBody = 1536;
constexpr size_t kPatternNotFound = ~size_t{0};
constexpr char kTomlDeleteSentinel[] = "__DT_DELETE__";

#if defined(__clang__) || defined(__GNUC__)
#define DT_OVERLAY_NOINLINE __attribute__((noinline))
#else
#define DT_OVERLAY_NOINLINE
#endif

inline size_t str_len(const char* s) {
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

DT_OVERLAY_NOINLINE inline void str_copy(char* dst, size_t cap, const char* src) {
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

DT_OVERLAY_NOINLINE inline void str_copy_n(char* dst, size_t cap, const char* src, size_t n) {
    if (!cap)
        return;
    size_t limit = n < (cap - 1) ? n : (cap - 1);
    for (size_t i = 0; i < limit; ++i)
        dst[i] = src[i];
    dst[limit] = '\0';
}

inline bool mem_eq(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

inline bool str_eq(const char* a, const char* b) {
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

inline char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool str_eq_ci(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (ascii_lower(a[i]) != ascii_lower(b[i]))
            return false;
        ++i;
    }
    return a[i] == b[i];
}

inline int str_cmp_ci(const char* a, const char* b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    size_t i = 0;
    while (a[i] && b[i]) {
        const unsigned char ca = static_cast<unsigned char>(ascii_lower(a[i]));
        const unsigned char cb = static_cast<unsigned char>(ascii_lower(b[i]));
        if (ca != cb)
            return ca < cb ? -1 : 1;
        ++i;
    }
    if (a[i] == b[i]) return 0;
    return a[i] ? 1 : -1;
}

inline bool str_eq_ci_n(const char* a, size_t alen, const char* b) {
    const size_t blen = str_len(b);
    if (alen != blen)
        return false;
    for (size_t i = 0; i < alen; ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i]))
            return false;
    }
    return true;
}

/* Convert UTF-8 string to null-terminated UTF-16LE (char16_t), encoding 4-byte UTF-8
 * supplementary codepoints (U+10000..U+10FFFF) as proper UTF-16 surrogate pairs. */
DT_OVERLAY_NOINLINE inline void utf8_to_wide(const char* src, char16_t* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0;
    size_t i = 0;
    while (src && src[i] && pos + 1 < cap) {
        const uint8_t c0 = static_cast<uint8_t>(src[i]);
        if (c0 < 0x80u) {
            dst[pos++] = c0;
            ++i;
        } else if ((c0 & 0xE0u) == 0xC0u) {
            const uint8_t c1 = static_cast<uint8_t>(src[i + 1]);
            if ((c1 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((static_cast<uint32_t>(c0 & 0x1Fu)) << 6) | (c1 & 0x3Fu);
                if (cp >= 0x80u)
                    dst[pos++] = static_cast<char16_t>(cp);
                i += 2;
            } else {
                ++i;
            }
        } else if ((c0 & 0xF0u) == 0xE0u) {
            const uint8_t c1 = static_cast<uint8_t>(src[i + 1]);
            const uint8_t c2 = (c1 != 0u) ? static_cast<uint8_t>(src[i + 2]) : 0u;
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((static_cast<uint32_t>(c0 & 0x0Fu)) << 12)
                    | ((static_cast<uint32_t>(c1 & 0x3Fu)) << 6)
                    | (c2 & 0x3Fu);
                if (cp >= 0x800u && !(cp >= 0xD800u && cp <= 0xDFFFu))
                    dst[pos++] = static_cast<char16_t>(cp);
                i += 3;
            } else {
                ++i;
            }
        } else if ((c0 & 0xF8u) == 0xF0u) {
            const uint8_t c1 = static_cast<uint8_t>(src[i + 1]);
            const uint8_t c2 = (c1 != 0u) ? static_cast<uint8_t>(src[i + 2]) : 0u;
            const uint8_t c3 = (c2 != 0u) ? static_cast<uint8_t>(src[i + 3]) : 0u;
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u && (c3 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((static_cast<uint32_t>(c0 & 0x07u)) << 18)
                    | ((static_cast<uint32_t>(c1 & 0x3Fu)) << 12)
                    | ((static_cast<uint32_t>(c2 & 0x3Fu)) << 6)
                    | (c3 & 0x3Fu);
                if (cp >= 0x10000u && cp <= 0x10FFFFu) {
                    if (pos + 2 >= cap)
                        break; // Never emit a lone high surrogate at buffer boundary.
                    const uint32_t u = cp - 0x10000u;
                    dst[pos++] = static_cast<char16_t>(0xD800u + (u >> 10));
                    dst[pos++] = static_cast<char16_t>(0xDC00u + (u & 0x3FFu));
                }
                i += 4;
            } else {
                ++i;
            }
        } else {
            ++i;
        }
    }
    dst[pos] = 0;
}

/* Convert null-terminated UTF-16LE (char16_t) to UTF-8, decoding UTF-16 surrogate pairs
 * back into 4-byte UTF-8 sequences cleanly. */
DT_OVERLAY_NOINLINE inline void wide_to_utf8(const char16_t* src, char* dst, size_t cap) {
    if (!cap)
        return;
    size_t pos = 0;
    for (size_t i = 0; src && src[i]; ++i) {
        uint32_t cp = src[i];
        if (cp >= 0xD800u && cp <= 0xDBFFu && src[i + 1] >= 0xDC00u && src[i + 1] <= 0xDFFFu) {
            const uint32_t hi = cp - 0xD800u;
            const uint32_t lo = static_cast<uint32_t>(src[++i]) - 0xDC00u;
            cp = 0x10000u + ((hi << 10) | lo);
        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
            continue; // Skip unpaired surrogates safely.
        }
        if (cp < 0x80u) {
            if (pos + 1 >= cap) break;
            dst[pos++] = static_cast<char>(cp);
        } else if (cp < 0x800u) {
            if (pos + 2 >= cap) break;
            dst[pos++] = static_cast<char>(0xC0u | (cp >> 6));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            if (pos + 3 >= cap) break;
            dst[pos++] = static_cast<char>(0xE0u | (cp >> 12));
            dst[pos++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        } else {
            if (pos + 4 >= cap) break;
            dst[pos++] = static_cast<char>(0xF0u | (cp >> 18));
            dst[pos++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            dst[pos++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            dst[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    dst[pos] = '\0';
}

inline bool str_ends_with_ci(const char* s, size_t len, const char* suffix) {
    const size_t slen = str_len(suffix);
    if (len < slen)
        return false;
    for (size_t i = 0; i < slen; ++i) {
        if (ascii_lower(s[len - slen + i]) != ascii_lower(suffix[i]))
            return false;
    }
    return true;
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

inline uint64_t fnv1a_64(const char* data, size_t len) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint8_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h ? h : 1ull;
}

/* Normalize a data.pack relative key:
 *  - Converts '\' to '/'
 *  - Strips leading "./", "/", and "data/" prefix
 *  - Collapses repeated '/' and strips trailing '/'
 *  - Rejects empty paths, drive letters (':'), control chars, and ".." segments. */
DT_OVERLAY_NOINLINE inline bool normalize_pack_path(const char* src, size_t src_len, char* out, size_t cap, size_t* out_len = nullptr) {
    if (!src || !out || cap < 2)
        return false;
    size_t pos = 0;
    size_t i = 0;
    // Skip leading slashes/"./"
    while (i < src_len && (src[i] == '/' || src[i] == '\\'))
        ++i;
    while (i + 1 < src_len && src[i] == '.' && (src[i + 1] == '/' || src[i + 1] == '\\'))
        i += 2;
    // Strip optional "data/" prefix to match Pack normalized keys.
    if (i + 5 <= src_len
        && ascii_lower(src[i]) == 'd' && ascii_lower(src[i + 1]) == 'a'
        && ascii_lower(src[i + 2]) == 't' && ascii_lower(src[i + 3]) == 'a'
        && (src[i + 4] == '/' || src[i + 4] == '\\')) {
        i += 5;
        while (i < src_len && (src[i] == '/' || src[i] == '\\'))
            ++i;
    }

    size_t seg_start = 0;
    for (; i < src_len; ++i) {
        char c = src[i];
        if (c == '\0')
            break;
        if (static_cast<uint8_t>(c) < 0x20u || c == ':')
            return false;
        if (c == '\\')
            c = '/';
        if (c == '/') {
            if (pos == 0 || out[pos - 1] == '/')
                continue;
            const size_t seg_len = pos - seg_start;
            if ((seg_len == 1 && out[seg_start] == '.')
                || (seg_len == 2 && out[seg_start] == '.' && out[seg_start + 1] == '.'))
                return false;
            if (pos + 1 >= cap)
                return false;
            out[pos++] = '/';
            seg_start = pos;
            continue;
        }
        if (pos + 1 >= cap)
            return false;
        out[pos++] = c;
    }
    while (pos > 0 && out[pos - 1] == '/')
        --pos;
    if (pos == 0)
        return false;
    const size_t tail_len = pos - seg_start;
    if ((tail_len == 1 && out[seg_start] == '.')
        || (tail_len == 2 && out[seg_start] == '.' && out[seg_start + 1] == '.'))
        return false;
    out[pos] = '\0';
    if (out_len)
        *out_len = pos;
    return true;
}

/* Reject any normalized pack path under dt_overlays/.cache/ so survival-mode scratch
 * files can never recurse back into the overlay hook even for non-drive-qualified roots. */
inline bool contains_overlay_cache_segment(const char* norm, size_t len) {
    static constexpr char kSeg[] = "dt_overlays/.cache/";
    static constexpr size_t kSegLen = sizeof(kSeg) - 1u;
    if (!norm || len < kSegLen)
        return false;
    for (size_t i = 0; i + kSegLen <= len; ++i) {
        if (i > 0 && norm[i - 1] != '/')
            continue;
        bool match = true;
        for (size_t k = 0; k < kSegLen; ++k) {
            if (ascii_lower(norm[i + k]) != kSeg[k]) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

/* Extract and normalize a data.pack key from a ReadPackOrFile path argument in unknown-build
 * AOB survival mode:
 *  - Relative paths without ':' (and not UNC `\\...`) delegate to normalize_pack_path() while
 *    rejecting any `dt_overlays/.cache/` survival scratch path.
 *  - Absolute drive-qualified or UNC paths are accepted ONLY when they start with
 *    `<game_dir>/data/` or `<game_dir>\data\` (case-insensitive, '/' == '\', ignoring trailing
 *    slashes on `game_dir`), preventing accidental interception of `<game_dir>\overlay\...`,
 *    `<game_dir>\dt_overlays\.cache\...`, `<game_dir>\mods\...`, profile/save directories,
 *    or arbitrary drive/UNC paths. */
DT_OVERLAY_NOINLINE inline bool extract_aob_pack_path(
    const char* raw,
    size_t raw_len,
    const char* game_dir,
    char* out,
    size_t out_cap,
    size_t* out_len = nullptr
) {
    if (!raw || !out || raw_len == 0 || out_cap < 2)
        return false;

    size_t eff_len = 0;
    bool has_colon = false;
    while (eff_len < raw_len && raw[eff_len] != '\0') {
        if (raw[eff_len] == ':')
            has_colon = true;
        ++eff_len;
    }
    if (eff_len == 0)
        return false;

    const bool is_unc = (eff_len >= 2u && raw[0] == '\\' && raw[1] == '\\');
    if (!has_colon && !is_unc) {
        size_t nlen = 0;
        if (!normalize_pack_path(raw, eff_len, out, out_cap, &nlen))
            return false;
        if (contains_overlay_cache_segment(out, nlen)) {
            out[0] = '\0';
            if (out_len)
                *out_len = 0;
            return false;
        }
        if (out_len)
            *out_len = nlen;
        return true;
    }

    if (!game_dir || game_dir[0] == '\0')
        return false;

    auto is_sep = [](char c) -> bool { return c == '/' || c == '\\'; };

    size_t gdir_len = str_len(game_dir);
    while (gdir_len > 0 && is_sep(game_dir[gdir_len - 1]))
        --gdir_len;
    if (gdir_len == 0)
        return false;

    size_t gi = 0;
    size_t ri = 0;
    while (gi < gdir_len) {
        if (ri >= eff_len)
            return false;
        if (is_sep(game_dir[gi])) {
            if (!is_sep(raw[ri]))
                return false;
            while (gi < gdir_len && is_sep(game_dir[gi]))
                ++gi;
            while (ri < eff_len && is_sep(raw[ri]))
                ++ri;
        } else {
            if (ascii_lower(game_dir[gi]) != ascii_lower(raw[ri]))
                return false;
            ++gi;
            ++ri;
        }
    }

    if (ri >= eff_len || !is_sep(raw[ri]))
        return false;
    while (ri < eff_len && is_sep(raw[ri]))
        ++ri;

    const char* rem = raw + ri;
    const size_t rem_len = eff_len - ri;
    if (rem_len < 5u
        || ascii_lower(rem[0]) != 'd'
        || ascii_lower(rem[1]) != 'a'
        || ascii_lower(rem[2]) != 't'
        || ascii_lower(rem[3]) != 'a'
        || !is_sep(rem[4])) {
        return false;
    }

    size_t nlen = 0;
    if (!normalize_pack_path(rem, rem_len, out, out_cap, &nlen))
        return false;
    if (contains_overlay_cache_segment(out, nlen)) {
        out[0] = '\0';
        if (out_len)
            *out_len = 0;
        return false;
    }
    if (out_len)
        *out_len = nlen;
    return true;
}

/* Validate and trim a base `game_dir` path for survival-mode cache directory construction.
 * Rejects empty strings, control characters, and any `..` path segment. */
inline bool validate_and_trim_game_dir(const char* game_dir, size_t& out_trimmed_len) {
    out_trimmed_len = 0;
    if (!game_dir || game_dir[0] == '\0')
        return false;
    size_t len = str_len(game_dir);
    while (len > 0 && (game_dir[len - 1] == '/' || game_dir[len - 1] == '\\'))
        --len;
    if (len == 0)
        return false;
    size_t seg_start = 0;
    for (size_t i = 0; i <= len; ++i) {
        const char c = (i < len) ? game_dir[i] : '/';
        if (i < len && static_cast<uint8_t>(c) < 0x20u)
            return false;
        if (c == '/' || c == '\\') {
            const size_t seg_len = i - seg_start;
            if (seg_len == 2u && game_dir[seg_start] == '.' && game_dir[seg_start + 1] == '.')
                return false;
            seg_start = i + 1u;
        }
    }
    out_trimmed_len = len;
    return true;
}

/* Format `<game_dir>\dt_overlays` with strict bounds and path sanitization. */
DT_OVERLAY_NOINLINE inline bool format_survival_overlay_dir(
    const char* game_dir,
    char* out,
    size_t out_cap,
    size_t* out_len = nullptr
) {
    static constexpr char kSuffix[] = "\\dt_overlays";
    static constexpr size_t kSuffixLen = sizeof(kSuffix) - 1u;
    if (out_len)
        *out_len = 0;
    if (!out || out_cap == 0)
        return false;
    out[0] = '\0';
    size_t base_len = 0;
    if (!validate_and_trim_game_dir(game_dir, base_len))
        return false;
    const size_t total = base_len + kSuffixLen;
    if (total + 1u > out_cap)
        return false;
    for (size_t i = 0; i < base_len; ++i)
        out[i] = game_dir[i];
    for (size_t i = 0; i < kSuffixLen; ++i)
        out[base_len + i] = kSuffix[i];
    out[total] = '\0';
    if (out_len)
        *out_len = total;
    return true;
}

/* Format `<game_dir>\dt_overlays\.cache` with strict bounds and path sanitization. */
DT_OVERLAY_NOINLINE inline bool format_survival_cache_dir(
    const char* game_dir,
    char* out,
    size_t out_cap,
    size_t* out_len = nullptr
) {
    static constexpr char kSuffix[] = "\\dt_overlays\\.cache";
    static constexpr size_t kSuffixLen = sizeof(kSuffix) - 1u;
    if (out_len)
        *out_len = 0;
    if (!out || out_cap == 0)
        return false;
    out[0] = '\0';
    size_t base_len = 0;
    if (!validate_and_trim_game_dir(game_dir, base_len))
        return false;
    const size_t total = base_len + kSuffixLen;
    if (total + 1u > out_cap)
        return false;
    for (size_t i = 0; i < base_len; ++i)
        out[i] = game_dir[i];
    for (size_t i = 0; i < kSuffixLen; ++i)
        out[base_len + i] = kSuffix[i];
    out[total] = '\0';
    if (out_len)
        *out_len = total;
    return true;
}

inline void write_hex_lower(char* dst, uint64_t val, size_t digits) {
    static constexpr char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < digits; ++i) {
        const size_t shift = (digits - 1u - i) * 4u;
        dst[i] = kHex[(val >> shift) & 0xFu];
    }
}

/* Format a collision-free per-process, per-read survival scratch path outside `data/`:
 *   `<game_dir>\dt_overlays\.cache\<fnv64_hex16>_<pid_hex8>_<seq_hex8>.tmp`
 * Fails closed on invalid `game_dir`, empty `norm_pack_path`, or insufficient capacity. */
DT_OVERLAY_NOINLINE inline bool format_survival_scratch_path(
    const char* game_dir,
    const char* norm_pack_path,
    size_t norm_len,
    uint32_t pid,
    uint32_t seq,
    char* out,
    size_t out_cap,
    size_t* out_len = nullptr
) {
    if (out_len)
        *out_len = 0;
    if (!out || out_cap == 0 || !norm_pack_path || norm_len == 0)
        return false;
    size_t dir_len = 0;
    if (!format_survival_cache_dir(game_dir, out, out_cap, &dir_len))
        return false;
    // "\" + 16 + "_" + 8 + "_" + 8 + ".tmp" = 39 chars
    constexpr size_t kFileTailLen = 39u;
    if (dir_len + kFileTailLen + 1u > out_cap) {
        out[0] = '\0';
        return false;
    }
    const uint64_t hash = fnv1a_64(norm_pack_path, norm_len);
    char* p = out + dir_len;
    *p++ = '\\';
    write_hex_lower(p, hash, 16u);
    p += 16u;
    *p++ = '_';
    write_hex_lower(p, pid, 8u);
    p += 8u;
    *p++ = '_';
    write_hex_lower(p, seq, 8u);
    p += 8u;
    p[0] = '.';
    p[1] = 't';
    p[2] = 'm';
    p[3] = 'p';
    p[4] = '\0';
    if (out_len)
        *out_len = dir_len + kFileTailLen;
    return true;
}

inline bool parse_hex_nibble(char c, uint32_t& out_nib) {
    if (c >= '0' && c <= '9') {
        out_nib = static_cast<uint32_t>(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        out_nib = 10u + static_cast<uint32_t>(c - 'a');
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        out_nib = 10u + static_cast<uint32_t>(c - 'A');
        return true;
    }
    return false;
}

/* Validate a basename inside `<game_dir>\dt_overlays\.cache\` matches our exact
 * `<16-hex>_<8-hex>_<8-hex>.tmp` scratch naming scheme before deleting stale files. */
DT_OVERLAY_NOINLINE inline bool parse_survival_scratch_filename(
    const char* name,
    uint32_t* out_pid = nullptr
) {
    if (out_pid)
        *out_pid = 0;
    if (!name)
        return false;
    constexpr size_t kExpectedLen = 38u; // 16 + 1 + 8 + 1 + 8 + 4
    if (str_len(name) != kExpectedLen)
        return false;
    if (name[16] != '_' || name[25] != '_' || name[34] != '.')
        return false;
    if (ascii_lower(name[35]) != 't' || ascii_lower(name[36]) != 'm' || ascii_lower(name[37]) != 'p')
        return false;
    uint32_t nib = 0;
    for (size_t i = 0; i < 16u; ++i) {
        if (!parse_hex_nibble(name[i], nib))
            return false;
    }
    uint32_t pid = 0;
    for (size_t i = 17u; i < 25u; ++i) {
        if (!parse_hex_nibble(name[i], nib))
            return false;
        pid = (pid << 4) | nib;
    }
    for (size_t i = 26u; i < 34u; ++i) {
        if (!parse_hex_nibble(name[i], nib))
            return false;
    }
    if (out_pid)
        *out_pid = pid;
    return true;
}

/* Normalize a relative filesystem subpath under <game_dir> (e.g. from dt_overlays/order.toml):
 *  - Strictly rejects absolute paths (leading '/' or '\'), UNC paths, drive letters (':'),
 *    control chars, empty paths, and any "." or ".." traversal segment.
 *  - Allows a single non-escaping leading "./" prefix (e.g. "./dt_overlays/tweak").
 *  - Normalizes '\' to '/', collapses interior repeated '/', and strips trailing '/'. */
inline bool normalize_rel_subpath(const char* src, size_t src_len, char* out, size_t cap, size_t* out_len = nullptr) {
    if (!src || !out || src_len == 0 || cap < 2)
        return false;
    if (src[0] == '/' || src[0] == '\\')
        return false;

    size_t i = 0;
    if (src_len >= 2 && src[0] == '.' && (src[1] == '/' || src[1] == '\\')) {
        i = 2;
        if (i >= src_len || src[i] == '/' || src[i] == '\\')
            return false;
    }

    size_t pos = 0;
    size_t seg_start = 0;
    for (; i < src_len; ++i) {
        char c = src[i];
        if (c == '\0')
            break;
        if (static_cast<uint8_t>(c) < 0x20u || c == ':')
            return false;
        if (c == '\\')
            c = '/';
        if (c == '/') {
            if (pos == 0 || out[pos - 1] == '/')
                continue;
            const size_t seg_len = pos - seg_start;
            if ((seg_len == 1 && out[seg_start] == '.')
                || (seg_len == 2 && out[seg_start] == '.' && out[seg_start + 1] == '.'))
                return false;
            if (pos + 1 >= cap)
                return false;
            out[pos++] = '/';
            seg_start = pos;
            continue;
        }
        if (pos + 1 >= cap)
            return false;
        out[pos++] = c;
    }
    while (pos > 0 && out[pos - 1] == '/')
        --pos;
    if (pos == 0)
        return false;
    const size_t tail_len = pos - seg_start;
    if ((tail_len == 1 && out[seg_start] == '.')
        || (tail_len == 2 && out[seg_start] == '.' && out[seg_start + 1] == '.'))
        return false;
    out[pos] = '\0';
    if (out_len)
        *out_len = pos;
    return true;
}

/* Normalize a directory path (empty string represents pack root ""). */
inline bool normalize_pack_dir(const char* src, size_t src_len, char* out, size_t cap, size_t* out_len = nullptr) {
    if (!out || cap < 2)
        return false;
    if (!src || src_len == 0) {
        out[0] = '\0';
        if (out_len)
            *out_len = 0;
        return true;
    }
    // Check if the entire path is just "/", ".", "./", or "data" / "data/".
    size_t i = 0;
    while (i < src_len && (src[i] == '/' || src[i] == '\\'))
        ++i;
    while (i + 1 < src_len && src[i] == '.' && (src[i + 1] == '/' || src[i + 1] == '\\'))
        i += 2;
    size_t end = src_len;
    while (end > i && (src[end - 1] == '/' || src[end - 1] == '\\'))
        --end;
    const size_t rem = end - i;
    if (rem == 0
        || (rem == 1 && src[i] == '.')
        || (rem == 4 && ascii_lower(src[i]) == 'd' && ascii_lower(src[i + 1]) == 'a'
            && ascii_lower(src[i + 2]) == 't' && ascii_lower(src[i + 3]) == 'a')) {
        out[0] = '\0';
        if (out_len)
            *out_len = 0;
        return true;
    }
    return normalize_pack_path(src, src_len, out, cap, out_len);
}

// ============================================================================
// O(1) Open-Addressed File, Patch, Site-Edit, and Virtual Directory Index
// ============================================================================

enum class SourceKind : uint8_t {
    None = 0u,
    DiskFile = 1u,
    MemoryBuffer = 2u,
};

struct FileOverrideEntry {
    char pack_path[kMaxPackPath];
    uint16_t pack_path_len;
    SourceKind kind;
    int32_t priority;
    char disk_path[kMaxDiskPath]; // Used when kind == DiskFile
    const uint8_t* mem_data;      // Owned by host allocator when kind == MemoryBuffer
    size_t mem_size;
};

struct TomlPatchEntry {
    char pack_path[kMaxPackPath];
    uint16_t pack_path_len;
    SourceKind kind;
    bool allow_as_base;           // True for merge_toml=true *.toml files (serve as base if absent in data.pack)
    int32_t priority;
    uint32_t sequence;            // Stable tie-break for equal priorities
    char disk_path[kMaxDiskPath];
    const char* mem_data;
    size_t mem_size;
};

struct SiteEditEntry {
    char pack_path[kMaxPackPath];
    uint16_t pack_path_len;
    uint32_t sequence;
    char find[kMaxSiteEditFind];
    uint16_t find_len;
    char replace[kMaxSiteEditBody];
    uint16_t replace_len;
    char append[kMaxSiteEditBody];
    uint16_t append_len;
    uint8_t has_replace;
};

struct DirEntry {
    char dir_path[kMaxPackPath];
    uint16_t dir_path_len;
    uint32_t first_child;         // Head of singly linked child list (kEmptySlot = none)
};

struct DirChildNode {
    char name[kMaxChildName];
    uint16_t name_len;
    uint32_t next;
};

struct HashSlot {
    uint64_t hash;
    uint32_t file_index;          // kEmptySlot if only TOML patch / site_edit exists for this path
    uint32_t patch_count;         // Number of TomlPatchEntry records targeting this path
    uint32_t site_edit_count;     // Number of SiteEditEntry records targeting this path
    uint8_t has_fallback_file;    // 1 if a merge_toml=true *.toml patch can act as a virtual base file
};

struct DirHashSlot {
    uint64_t hash;
    uint32_t dir_index;
};

struct FileRegisterResult {
    bool ok;
    bool stored;            // True iff caller's entry/buffer is now stored in the index
    bool replaced_existing; // True iff an existing override for this path was replaced
    bool kept_existing;     // True iff an existing higher-priority override won
    int32_t prev_priority;
    SourceKind prev_kind;
    const uint8_t* evicted_mem_data; // Old MemoryBuffer ptr if overwritten, else nullptr
};

struct OverlayIndex {
    FileOverrideEntry files[kMaxFiles];
    uint32_t file_count;

    TomlPatchEntry patches[kMaxPatches];
    uint32_t patch_count;

    SiteEditEntry site_edits[kMaxSiteEdits];
    uint32_t site_edit_count;

    DirEntry dirs[kMaxDirs];
    uint32_t dir_count;

    DirChildNode dir_children[kMaxDirChildren];
    uint32_t dir_child_count;

    HashSlot file_slots[kHashSlots];
    DirHashSlot dir_slots[kDirHashSlots];

    uint32_t disk_root_count;
    uint32_t files_dropped;
    uint32_t patches_dropped;
    uint32_t dirs_dropped;
    uint32_t dir_children_dropped;
    uint32_t site_edits_dropped;
    uint32_t cap_warnings;
    uint64_t read_hits;
    uint64_t read_misses;
    uint64_t toml_merges;
    uint64_t site_edits_applied;

    void reset_index_keep_telemetry() {
        file_count = 0;
        patch_count = 0;
        site_edit_count = 0;
        dir_count = 0;
        dir_child_count = 0;
        disk_root_count = 0;
        files_dropped = 0;
        patches_dropped = 0;
        dirs_dropped = 0;
        dir_children_dropped = 0;
        site_edits_dropped = 0;
        for (size_t i = 0; i < kHashSlots; ++i) {
            file_slots[i].hash = 0;
            file_slots[i].file_index = kEmptySlot;
            file_slots[i].patch_count = 0;
            file_slots[i].site_edit_count = 0;
            file_slots[i].has_fallback_file = 0;
        }
        for (size_t i = 0; i < kDirHashSlots; ++i) {
            dir_slots[i].hash = 0;
            dir_slots[i].dir_index = kEmptySlot;
        }
    }

    void reset() {
        reset_index_keep_telemetry();
        cap_warnings = 0;
        read_hits = 0;
        read_misses = 0;
        toml_merges = 0;
        site_edits_applied = 0;
    }

    bool slot_matches_path(const HashSlot& s, const char* norm_path, size_t len) const {
        if (s.file_index != kEmptySlot) {
            const auto& f = files[s.file_index];
            return f.pack_path_len == len && mem_eq(f.pack_path, norm_path, len);
        }
        if (s.patch_count > 0) {
            for (uint32_t p = 0; p < patch_count; ++p) {
                if (patches[p].pack_path_len == len && mem_eq(patches[p].pack_path, norm_path, len))
                    return true;
            }
        }
        if (s.site_edit_count > 0) {
            for (uint32_t e = 0; e < site_edit_count; ++e) {
                if (site_edits[e].pack_path_len == len && mem_eq(site_edits[e].pack_path, norm_path, len))
                    return true;
            }
        }
        return false;
    }

    const HashSlot* find_path_slot(const char* norm_path, size_t len) const {
        if (file_count == 0 && patch_count == 0 && site_edit_count == 0)
            return nullptr;
        const uint64_t h = fnv1a_64(norm_path, len);
        uint32_t idx = static_cast<uint32_t>(h & (kHashSlots - 1u));
        for (size_t probe = 0; probe < kHashSlots; ++probe) {
            const HashSlot& s = file_slots[idx];
            if (s.hash == 0)
                return nullptr;
            if (s.hash == h && slot_matches_path(s, norm_path, len))
                return &s;
            idx = (idx + 1u) & static_cast<uint32_t>(kHashSlots - 1u);
        }
        return nullptr;
    }

    DT_OVERLAY_NOINLINE HashSlot* find_or_insert_path_slot(const char* norm_path, size_t len) {
        const uint64_t h = fnv1a_64(norm_path, len);
        uint32_t idx = static_cast<uint32_t>(h & (kHashSlots - 1u));
        for (size_t probe = 0; probe < kHashSlots; ++probe) {
            HashSlot& s = file_slots[idx];
            if (s.hash == 0) {
                s.hash = h;
                s.file_index = kEmptySlot;
                s.patch_count = 0;
                s.site_edit_count = 0;
                s.has_fallback_file = 0;
                return &s;
            }
            if (s.hash == h && slot_matches_path(s, norm_path, len))
                return &s;
            idx = (idx + 1u) & static_cast<uint32_t>(kHashSlots - 1u);
        }
        return nullptr;
    }

    const DirEntry* find_dir(const char* norm_dir, size_t len) const {
        if (dir_count == 0)
            return nullptr;
        const uint64_t h = fnv1a_64(norm_dir, len);
        uint32_t idx = static_cast<uint32_t>(h & (kDirHashSlots - 1u));
        for (size_t probe = 0; probe < kDirHashSlots; ++probe) {
            const DirHashSlot& s = dir_slots[idx];
            if (s.hash == 0)
                return nullptr;
            if (s.hash == h && s.dir_index < dir_count) {
                const DirEntry& d = dirs[s.dir_index];
                if (d.dir_path_len == len && mem_eq(d.dir_path, norm_dir, len))
                    return &d;
            }
            idx = (idx + 1u) & static_cast<uint32_t>(kDirHashSlots - 1u);
        }
        return nullptr;
    }

    DT_OVERLAY_NOINLINE uint32_t get_or_create_dir(const char* norm_dir, size_t len) {
        if (len >= kMaxPackPath)
            return kEmptySlot;
        const uint64_t h = fnv1a_64(norm_dir, len);
        uint32_t idx = static_cast<uint32_t>(h & (kDirHashSlots - 1u));
        for (size_t probe = 0; probe < kDirHashSlots; ++probe) {
            DirHashSlot& s = dir_slots[idx];
            if (s.hash == 0) {
                if (dir_count >= kMaxDirs) {
                    ++dirs_dropped;
                    ++cap_warnings;
                    return kEmptySlot;
                }
                const uint32_t di = dir_count++;
                DirEntry& d = dirs[di];
                str_copy_n(d.dir_path, sizeof(d.dir_path), norm_dir, len);
                d.dir_path_len = static_cast<uint16_t>(len);
                d.first_child = kEmptySlot;
                s.hash = h;
                s.dir_index = di;
                return di;
            }
            if (s.hash == h && s.dir_index < dir_count) {
                const DirEntry& d = dirs[s.dir_index];
                if (d.dir_path_len == len && mem_eq(d.dir_path, norm_dir, len))
                    return s.dir_index;
            }
            idx = (idx + 1u) & static_cast<uint32_t>(kDirHashSlots - 1u);
        }
        ++dirs_dropped;
        ++cap_warnings;
        return kEmptySlot;
    }

    DT_OVERLAY_NOINLINE void add_dir_child(uint32_t dir_idx, const char* child_name, size_t child_len) {
        if (dir_idx >= dir_count || child_len == 0 || child_len >= kMaxChildName)
            return;
        uint32_t cur = dirs[dir_idx].first_child;
        while (cur != kEmptySlot) {
            if (dir_children[cur].name_len == child_len
                && mem_eq(dir_children[cur].name, child_name, child_len))
                return;
            cur = dir_children[cur].next;
        }
        if (dir_child_count >= kMaxDirChildren) {
            ++dir_children_dropped;
            ++cap_warnings;
            return;
        }
        const uint32_t ni = dir_child_count++;
        str_copy_n(dir_children[ni].name, sizeof(dir_children[ni].name), child_name, child_len);
        dir_children[ni].name_len = static_cast<uint16_t>(child_len);
        dir_children[ni].next = dirs[dir_idx].first_child;
        dirs[dir_idx].first_child = ni;
    }

    DT_OVERLAY_NOINLINE void register_parent_dirs(const char* norm_path, size_t len) {
        // Walk every '/' split in norm_path (including root "" -> first segment).
        size_t seg_start = 0;
        for (size_t i = 0; i <= len; ++i) {
            if (i == len || norm_path[i] == '/') {
                const char* parent = (seg_start == 0) ? "" : norm_path;
                const size_t parent_len = (seg_start == 0) ? 0 : (seg_start - 1);
                const uint32_t di = get_or_create_dir(parent, parent_len);
                if (di != kEmptySlot)
                    add_dir_child(di, norm_path + seg_start, i - seg_start);
                seg_start = i + 1;
            }
        }
    }

    DT_OVERLAY_NOINLINE FileRegisterResult register_disk_file_ex(
        const char* raw_pack_path,
        const char* disk_path,
        int32_t priority,
        char* out_prev_disk = nullptr,
        size_t out_prev_disk_cap = 0
    ) {
        FileRegisterResult res{};
        if (out_prev_disk && out_prev_disk_cap > 0)
            out_prev_disk[0] = '\0';
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return res;
        if (!disk_path || !disk_path[0] || str_len(disk_path) >= kMaxDiskPath)
            return res;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot) {
            ++files_dropped;
            ++cap_warnings;
            return res;
        }
        if (slot->file_index != kEmptySlot) {
            FileOverrideEntry& cur = files[slot->file_index];
            res.prev_priority = cur.priority;
            res.prev_kind = cur.kind;
            if (out_prev_disk && out_prev_disk_cap > 0)
                str_copy(out_prev_disk, out_prev_disk_cap, cur.kind == SourceKind::DiskFile ? cur.disk_path : "[memory]");
            if (priority < cur.priority) {
                res.ok = true;
                res.stored = false;
                res.kept_existing = true;
                return res; // Existing higher-priority override wins.
            }
            if (cur.kind == SourceKind::MemoryBuffer)
                res.evicted_mem_data = cur.mem_data;
            cur.kind = SourceKind::DiskFile;
            cur.priority = priority;
            str_copy(cur.disk_path, sizeof(cur.disk_path), disk_path);
            cur.mem_data = nullptr;
            cur.mem_size = 0;
            res.ok = true;
            res.stored = true;
            res.replaced_existing = true;
            return res;
        }
        if (file_count >= kMaxFiles) {
            ++files_dropped;
            ++cap_warnings;
            return res;
        }
        const uint32_t fi = file_count++;
        FileOverrideEntry& f = files[fi];
        str_copy_n(f.pack_path, sizeof(f.pack_path), norm, nlen);
        f.pack_path_len = static_cast<uint16_t>(nlen);
        f.kind = SourceKind::DiskFile;
        f.priority = priority;
        str_copy(f.disk_path, sizeof(f.disk_path), disk_path);
        f.mem_data = nullptr;
        f.mem_size = 0;
        slot->file_index = fi;
        register_parent_dirs(norm, nlen);
        res.ok = true;
        res.stored = true;
        return res;
    }

    bool register_disk_file(const char* raw_pack_path, const char* disk_path, int32_t priority) {
        return register_disk_file_ex(raw_pack_path, disk_path, priority).ok;
    }

    DT_OVERLAY_NOINLINE FileRegisterResult register_memory_file_ex(
        const char* raw_pack_path,
        const uint8_t* mem_data,
        size_t mem_size,
        int32_t priority,
        char* out_prev_disk = nullptr,
        size_t out_prev_disk_cap = 0
    ) {
        FileRegisterResult res{};
        if (out_prev_disk && out_prev_disk_cap > 0)
            out_prev_disk[0] = '\0';
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return res;
        if (!mem_data && mem_size > 0)
            return res;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot) {
            ++files_dropped;
            ++cap_warnings;
            return res;
        }
        if (slot->file_index != kEmptySlot) {
            FileOverrideEntry& cur = files[slot->file_index];
            res.prev_priority = cur.priority;
            res.prev_kind = cur.kind;
            if (out_prev_disk && out_prev_disk_cap > 0)
                str_copy(out_prev_disk, out_prev_disk_cap, cur.kind == SourceKind::DiskFile ? cur.disk_path : "[memory]");
            if (priority < cur.priority) {
                res.ok = true;
                res.stored = false;
                res.kept_existing = true;
                return res;
            }
            if (cur.kind == SourceKind::MemoryBuffer)
                res.evicted_mem_data = cur.mem_data;
            cur.kind = SourceKind::MemoryBuffer;
            cur.priority = priority;
            cur.disk_path[0] = '\0';
            cur.mem_data = mem_data;
            cur.mem_size = mem_size;
            res.ok = true;
            res.stored = true;
            res.replaced_existing = true;
            return res;
        }
        if (file_count >= kMaxFiles) {
            ++files_dropped;
            ++cap_warnings;
            return res;
        }
        const uint32_t fi = file_count++;
        FileOverrideEntry& f = files[fi];
        str_copy_n(f.pack_path, sizeof(f.pack_path), norm, nlen);
        f.pack_path_len = static_cast<uint16_t>(nlen);
        f.kind = SourceKind::MemoryBuffer;
        f.priority = priority;
        f.disk_path[0] = '\0';
        f.mem_data = mem_data;
        f.mem_size = mem_size;
        slot->file_index = fi;
        register_parent_dirs(norm, nlen);
        res.ok = true;
        res.stored = true;
        return res;
    }

    bool register_memory_file(const char* raw_pack_path, const uint8_t* mem_data, size_t mem_size, int32_t priority) {
        return register_memory_file_ex(raw_pack_path, mem_data, mem_size, priority).ok;
    }

    DT_OVERLAY_NOINLINE bool register_disk_toml_patch(
        const char* raw_pack_path,
        const char* disk_path,
        int32_t priority,
        bool allow_as_base = false
    ) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (!disk_path || !disk_path[0] || str_len(disk_path) >= kMaxDiskPath)
            return false;
        if (patch_count >= kMaxPatches) {
            ++patches_dropped;
            ++cap_warnings;
            return false;
        }
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot) {
            ++patches_dropped;
            ++cap_warnings;
            return false;
        }
        TomlPatchEntry& p = patches[patch_count];
        str_copy_n(p.pack_path, sizeof(p.pack_path), norm, nlen);
        p.pack_path_len = static_cast<uint16_t>(nlen);
        p.kind = SourceKind::DiskFile;
        p.allow_as_base = allow_as_base;
        p.priority = priority;
        p.sequence = patch_count;
        str_copy(p.disk_path, sizeof(p.disk_path), disk_path);
        p.mem_data = nullptr;
        p.mem_size = 0;
        ++patch_count;
        ++slot->patch_count;
        if (allow_as_base) {
            slot->has_fallback_file = 1u;
            register_parent_dirs(norm, nlen);
        }
        return true;
    }

    DT_OVERLAY_NOINLINE bool register_memory_toml_patch(
        const char* raw_pack_path,
        const char* mem_data,
        size_t mem_size,
        int32_t priority,
        bool allow_as_base = false
    ) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (!mem_data || mem_size == 0)
            return false;
        if (patch_count >= kMaxPatches) {
            ++patches_dropped;
            ++cap_warnings;
            return false;
        }
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot) {
            ++patches_dropped;
            ++cap_warnings;
            return false;
        }
        TomlPatchEntry& p = patches[patch_count];
        str_copy_n(p.pack_path, sizeof(p.pack_path), norm, nlen);
        p.pack_path_len = static_cast<uint16_t>(nlen);
        p.kind = SourceKind::MemoryBuffer;
        p.allow_as_base = allow_as_base;
        p.priority = priority;
        p.sequence = patch_count;
        p.disk_path[0] = '\0';
        p.mem_data = mem_data;
        p.mem_size = mem_size;
        ++patch_count;
        ++slot->patch_count;
        if (allow_as_base) {
            slot->has_fallback_file = 1u;
            register_parent_dirs(norm, nlen);
        }
        return true;
    }

    DT_OVERLAY_NOINLINE bool register_site_edit(
        const char* raw_pack_path,
        const char* find_text, size_t find_len,
        const char* replace_text, size_t replace_len, bool has_replace,
        const char* append_text, size_t append_len
    ) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (site_edit_count >= kMaxSiteEdits) {
            ++site_edits_dropped;
            ++cap_warnings;
            return false;
        }
        if (find_len >= kMaxSiteEditFind || replace_len >= kMaxSiteEditBody || append_len >= kMaxSiteEditBody)
            return false;
        if ((!find_text && find_len > 0) || (!replace_text && replace_len > 0) || (!append_text && append_len > 0))
            return false;
        const bool valid_replace = (find_len > 0 && has_replace);
        const bool valid_append = (append_len > 0);
        if (!valid_replace && !valid_append)
            return false;
        if (find_len > 0 && !has_replace)
            return false;

        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot) {
            ++site_edits_dropped;
            ++cap_warnings;
            return false;
        }

        SiteEditEntry& e = site_edits[site_edit_count];
        str_copy_n(e.pack_path, sizeof(e.pack_path), norm, nlen);
        e.pack_path_len = static_cast<uint16_t>(nlen);
        e.sequence = site_edit_count;
        if (find_len > 0)
            str_copy_n(e.find, sizeof(e.find), find_text, find_len);
        else
            e.find[0] = '\0';
        e.find_len = static_cast<uint16_t>(find_len);
        if (replace_len > 0)
            str_copy_n(e.replace, sizeof(e.replace), replace_text, replace_len);
        else
            e.replace[0] = '\0';
        e.replace_len = static_cast<uint16_t>(replace_len);
        if (append_len > 0)
            str_copy_n(e.append, sizeof(e.append), append_text, append_len);
        else
            e.append[0] = '\0';
        e.append_len = static_cast<uint16_t>(append_len);
        e.has_replace = has_replace ? 1u : 0u;
        ++site_edit_count;
        ++slot->site_edit_count;
        return true;
    }

    /* Collect all TOML patches for `norm_path`, sorted in ascending (priority, sequence)
     * order so higher-priority patches overwrite lower-priority keys cleanly.
     * Sets `*out_truncated = true` if more patches match than fit in `cap`. */
    DT_OVERLAY_NOINLINE size_t collect_patches_ordered(
        const char* norm_path, size_t len, uint32_t* out_indices, size_t cap,
        bool* out_truncated = nullptr
    ) const {
        if (out_truncated)
            *out_truncated = false;
        size_t n = 0;
        for (uint32_t i = 0; i < patch_count; ++i) {
            if (patches[i].pack_path_len == len && mem_eq(patches[i].pack_path, norm_path, len)) {
                if (n < cap) {
                    out_indices[n++] = i;
                } else {
                    if (out_truncated)
                        *out_truncated = true;
                    break;
                }
            }
        }
        // Small insertion sort (typically 1..8 patches per file).
        for (size_t i = 1; i < n; ++i) {
            const uint32_t key = out_indices[i];
            size_t j = i;
            while (j > 0) {
                const auto& a = patches[out_indices[j - 1]];
                const auto& b = patches[key];
                const bool after = (a.priority > b.priority)
                    || (a.priority == b.priority && a.sequence > b.sequence);
                if (!after)
                    break;
                out_indices[j] = out_indices[j - 1];
                --j;
            }
            out_indices[j] = key;
        }
        return n;
    }

    /* Collect all SiteEditEntry records targeting `norm_path` in declared order. */
    size_t collect_site_edits_ordered(
        const char* norm_path, size_t len, uint32_t* out_indices, size_t cap,
        bool* out_truncated = nullptr
    ) const {
        if (out_truncated)
            *out_truncated = false;
        size_t n = 0;
        for (uint32_t i = 0; i < site_edit_count; ++i) {
            if (site_edits[i].pack_path_len == len && mem_eq(site_edits[i].pack_path, norm_path, len)) {
                if (n < cap) {
                    out_indices[n++] = i;
                } else {
                    if (out_truncated)
                        *out_truncated = true;
                    break;
                }
            }
        }
        return n;
    }
};

// ============================================================================
// Deterministic, Comment-Preserving Key-Level TOML Merger
// ============================================================================

using TomlWarnFn = void (*)(const char* msg, void* ctx);

struct TomlKeyOp {
    const char* raw_section;
    size_t raw_section_len;
    uint32_t norm_sec_off;
    uint16_t norm_sec_len;
    uint32_t norm_key_off;
    uint16_t norm_key_len;
    const char* stmt;
    size_t stmt_len;
    bool is_delete;
    bool applied;
};

struct TomlAppendBlock {
    const char* data;
    size_t len;
};

inline bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

inline bool is_toml_bare_key_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
        || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

inline size_t strip_toml_comment(const char* line, size_t len) {
    bool in_dq = false;
    bool in_sq = false;
    for (size_t i = 0; i < len; ++i) {
        const char c = line[i];
        if (c == '\\' && in_dq && i + 1 < len) {
            ++i;
            continue;
        }
        if (c == '"' && !in_sq)
            in_dq = !in_dq;
        else if (c == '\'' && !in_dq)
            in_sq = !in_sq;
        else if (c == '#' && !in_dq && !in_sq)
            return i;
    }
    return len;
}

DT_OVERLAY_NOINLINE inline bool parse_toml_section_header(
    const char* line, size_t len,
    const char*& out_name, size_t& out_len,
    bool& out_is_array
) {
    size_t s = 0;
    size_t e = strip_toml_comment(line, len);
    while (s < e && is_ws(line[s])) ++s;
    while (e > s && is_ws(line[e - 1])) --e;
    if (e - s >= 4 && line[s] == '[' && line[s + 1] == '[' && line[e - 1] == ']' && line[e - 2] == ']') {
        s += 2;
        e -= 2;
        while (s < e && is_ws(line[s])) ++s;
        while (e > s && is_ws(line[e - 1])) --e;
        if (s >= e) return false;
        out_name = line + s;
        out_len = e - s;
        out_is_array = true;
        return true;
    }
    if (e - s >= 2 && line[s] == '[' && line[e - 1] == ']') {
        ++s;
        --e;
        while (s < e && is_ws(line[s])) ++s;
        while (e > s && is_ws(line[e - 1])) --e;
        if (s >= e) return false;
        out_name = line + s;
        out_len = e - s;
        out_is_array = false;
        return true;
    }
    return false;
}

/* Normalize a dotted/spaced/quoted TOML section or key name into canonical '\x1F'-delimited
 * segment bytes so `[a . b]`, `[a.b]`, `["a"."b"]`, and `['a' . b]` compare equal while
 * `["a.b"]` (single literal segment with dot) remains distinct from `[a.b]`. */
DT_OVERLAY_NOINLINE inline bool normalize_toml_dotted_key(
    const char* raw, size_t raw_len,
    char* out, size_t cap, size_t& out_len
) {
    out_len = 0;
    if (!out || cap == 0)
        return false;
    if (!raw || raw_len == 0)
        return true;

    size_t i = 0;
    size_t w = 0;
    bool first_seg = true;
    while (i < raw_len) {
        while (i < raw_len && is_ws(raw[i])) ++i;
        if (i >= raw_len)
            return false; // Trailing dot with no segment.
        if (!first_seg) {
            if (w >= cap) return false;
            out[w++] = '\x1F';
        }
        first_seg = false;

        const size_t seg_start_w = w;
        if (raw[i] == '"') {
            ++i;
            bool closed = false;
            while (i < raw_len) {
                char c = raw[i++];
                if (c == '\\') {
                    if (i >= raw_len) return false;
                    const char esc = raw[i++];
                    if (esc == 'n') c = '\n';
                    else if (esc == 'r') c = '\r';
                    else if (esc == 't') c = '\t';
                    else if (esc == 'b') c = '\b';
                    else if (esc == 'f') c = '\f';
                    else c = esc;
                } else if (c == '"') {
                    closed = true;
                    break;
                }
                if (w >= cap) return false;
                out[w++] = c;
            }
            if (!closed) return false;
            if (w == seg_start_w) {
                // Distinguish quoted empty segment "" from root section (len 0).
                if (w >= cap) return false;
                out[w++] = '\x1E';
            }
        } else if (raw[i] == '\'') {
            ++i;
            bool closed = false;
            while (i < raw_len) {
                const char c = raw[i++];
                if (c == '\'') {
                    closed = true;
                    break;
                }
                if (w >= cap) return false;
                out[w++] = c;
            }
            if (!closed) return false;
            if (w == seg_start_w) {
                if (w >= cap) return false;
                out[w++] = '\x1E';
            }
        } else {
            size_t seg_chars = 0;
            while (i < raw_len && is_toml_bare_key_char(raw[i])) {
                if (w >= cap) return false;
                out[w++] = raw[i++];
                ++seg_chars;
            }
            if (seg_chars == 0) return false;
        }

        while (i < raw_len && is_ws(raw[i])) ++i;
        if (i < raw_len) {
            if (raw[i] != '.')
                return false;
            ++i;
            if (i >= raw_len)
                return false;
        }
    }
    out_len = w;
    return true;
}

DT_OVERLAY_NOINLINE inline void normalize_toml_key_fallback(
    const char* raw, size_t raw_len,
    char* out, size_t cap, size_t& out_len
) {
    if (normalize_toml_dotted_key(raw, raw_len, out, cap, out_len))
        return;
    size_t s = 0;
    size_t e = raw_len;
    while (s < e && is_ws(raw[s])) ++s;
    while (e > s && is_ws(raw[e - 1])) --e;
    const size_t n = (e - s) < cap ? (e - s) : cap;
    for (size_t i = 0; i < n; ++i)
        out[i] = raw[s + i];
    out_len = n;
}

inline bool is_toml_subtable(
    const char* sec_norm, size_t sec_len,
    const char* parent_norm, size_t parent_len
) {
    return parent_len > 0 && sec_len > parent_len
        && sec_norm[parent_len] == '\x1F'
        && mem_eq(sec_norm, parent_norm, parent_len);
}

DT_OVERLAY_NOINLINE inline bool parse_toml_key_lhs_eq(
    const char* line, size_t len,
    const char*& out_key, size_t& out_len,
    size_t& out_eq_off
) {
    size_t s = 0;
    size_t e = strip_toml_comment(line, len);
    while (s < e && is_ws(line[s])) ++s;
    if (s >= e)
        return false;
    // A TOML key must start with a bare-key char, '"', or '\'' (never '[', '{', ',', etc.).
    if (!is_toml_bare_key_char(line[s]) && line[s] != '"' && line[s] != '\'')
        return false;
    bool in_dq = false;
    bool in_sq = false;
    size_t eq = e;
    for (size_t i = s; i < e; ++i) {
        const char c = line[i];
        if (c == '\\' && in_dq && i + 1 < e) {
            ++i;
            continue;
        }
        if (c == '"' && !in_sq) in_dq = !in_dq;
        else if (c == '\'' && !in_dq) in_sq = !in_sq;
        else if (c == '=' && !in_dq && !in_sq) {
            eq = i;
            break;
        }
    }
    if (eq >= e)
        return false;
    size_t ke = eq;
    while (ke > s && is_ws(line[ke - 1])) --ke;
    if (ke <= s)
        return false;
    out_key = line + s;
    out_len = ke - s;
    out_eq_off = eq;
    return true;
}

inline bool parse_toml_key_lhs(const char* line, size_t len, const char*& out_key, size_t& out_len) {
    size_t eq_off = 0;
    return parse_toml_key_lhs_eq(line, len, out_key, out_len, eq_off);
}

/* Scan the RHS of a TOML key assignment starting at `text[val_start]` across continuation
 * lines while tracking '['/']', '{'/'}', basic/literal strings, multiline """ / ''' strings,
 * and '# comments'. Returns the end of the final line (excluding trailing '\r') in
 * `out_stmt_raw_end` and the start of the following line in `out_next_pos`. */
DT_OVERLAY_NOINLINE inline void scan_toml_value_end(
    const char* text, size_t len, size_t val_start,
    size_t& out_stmt_raw_end, size_t& out_next_pos,
    bool& out_multiline
) {
    enum class ValStrState : uint8_t { None = 0, Basic, Literal, MultiBasic, MultiLiteral };
    ValStrState sstate = ValStrState::None;
    int bracket_depth = 0;
    int brace_depth = 0;
    bool in_comment = false;
    size_t line_count = 1;
    size_t i = val_start;

    while (i < len) {
        const char c = text[i];
        if (c == '\n') {
            in_comment = false;
            if (sstate == ValStrState::Basic || sstate == ValStrState::Literal)
                sstate = ValStrState::None;
            if (sstate == ValStrState::None && bracket_depth == 0 && brace_depth == 0) {
                out_stmt_raw_end = (i > val_start && text[i - 1] == '\r') ? (i - 1) : i;
                out_next_pos = i + 1;
                out_multiline = (line_count > 1);
                return;
            }
            ++line_count;
            ++i;
            continue;
        }
        if (in_comment) {
            ++i;
            continue;
        }

        switch (sstate) {
        case ValStrState::None:
            if (c == '#') {
                in_comment = true;
                ++i;
            } else if (c == '"') {
                if (i + 2 < len && text[i + 1] == '"' && text[i + 2] == '"') {
                    sstate = ValStrState::MultiBasic;
                    i += 3;
                } else {
                    sstate = ValStrState::Basic;
                    ++i;
                }
            } else if (c == '\'') {
                if (i + 2 < len && text[i + 1] == '\'' && text[i + 2] == '\'') {
                    sstate = ValStrState::MultiLiteral;
                    i += 3;
                } else {
                    sstate = ValStrState::Literal;
                    ++i;
                }
            } else if (c == '[') {
                ++bracket_depth;
                ++i;
            } else if (c == ']') {
                if (bracket_depth > 0) --bracket_depth;
                ++i;
            } else if (c == '{') {
                ++brace_depth;
                ++i;
            } else if (c == '}') {
                if (brace_depth > 0) --brace_depth;
                ++i;
            } else {
                ++i;
            }
            break;

        case ValStrState::Basic:
            if (c == '\\') {
                if (i + 1 < len && text[i + 1] != '\n')
                    i += 2;
                else
                    ++i;
            } else if (c == '"') {
                sstate = ValStrState::None;
                ++i;
            } else {
                ++i;
            }
            break;

        case ValStrState::Literal:
            if (c == '\'')
                sstate = ValStrState::None;
            ++i;
            break;

        case ValStrState::MultiBasic:
            if (c == '\\') {
                if (i + 1 < len) {
                    if (text[i + 1] == '\n') {
                        ++line_count;
                        i += 2;
                    } else if (text[i + 1] == '\r' && i + 2 < len && text[i + 2] == '\n') {
                        ++line_count;
                        i += 3;
                    } else {
                        i += 2;
                    }
                } else {
                    ++i;
                }
            } else if (c == '"') {
                size_t q = 0;
                while (i + q < len && text[i + q] == '"')
                    ++q;
                if (q >= 3u) {
                    i += (q <= 5u) ? q : 3u;
                    sstate = ValStrState::None;
                } else {
                    i += q;
                }
            } else {
                ++i;
            }
            break;

        case ValStrState::MultiLiteral:
            if (c == '\'') {
                size_t q = 0;
                while (i + q < len && text[i + q] == '\'')
                    ++q;
                if (q >= 3u) {
                    i += (q <= 5u) ? q : 3u;
                    sstate = ValStrState::None;
                } else {
                    i += q;
                }
            } else {
                ++i;
            }
            break;
        }
    }

    out_stmt_raw_end = (len > val_start && text[len - 1] == '\r') ? (len - 1) : len;
    out_next_pos = len;
    out_multiline = (line_count > 1);
}

inline bool is_delete_sentinel_rhs(const char* rhs, size_t rhs_len) {
    size_t s = 0;
    size_t e = strip_toml_comment(rhs, rhs_len);
    while (s < e && is_ws(rhs[s])) ++s;
    while (e > s && is_ws(rhs[e - 1])) --e;
    const size_t slen = sizeof(kTomlDeleteSentinel) - 1u;
    return (e - s) == slen && mem_eq(rhs + s, kTomlDeleteSentinel, slen);
}

DT_OVERLAY_NOINLINE inline bool buf_append(char* out, size_t cap, size_t& pos, const char* src, size_t len) {
    if (pos + len > cap)
        return false;
    for (size_t i = 0; i < len; ++i)
        out[pos + i] = src[i];
    pos += len;
    return true;
}

DT_OVERLAY_NOINLINE inline bool buf_append_lf(char* out, size_t cap, size_t& pos, const char* src, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (src[i] == '\r' && i + 1 < len && src[i + 1] == '\n')
            continue;
        if (pos + 1 > cap)
            return false;
        out[pos++] = src[i];
    }
    return true;
}

inline bool buf_append_char(char* out, size_t cap, size_t& pos, char c) {
    if (pos + 1 > cap)
        return false;
    out[pos++] = c;
    return true;
}

struct TomlMergeScratch {
    TomlKeyOp ops[kMaxTomlOps];
    TomlAppendBlock appends[kMaxTomlAppends];
    char norm_pool[kTomlNormPoolCap];
    size_t norm_pool_used;

    // Working normalization buffers kept in scratch so merge_toml_text stack stays << 1 KiB.
    char cur_norm_sec[kMaxNormKeyLen];
    char arr_norm_sec[kMaxNormKeyLen];
    char tmp_norm_sec[kMaxNormKeyLen];
    char tmp_norm_key[kMaxNormKeyLen];

    // Diagnostic counters reset on every merge_toml_text() invocation.
    uint32_t ops_truncated;
    uint32_t appends_truncated;
    uint32_t norm_pool_overflow;
    uint32_t buffer_overflow;
};

/* Apply a key-level TOML patch onto `base` into `out[0..out_cap)`.
 *  - Tracks nested '['/']', '{'/'}', and multiline """ / ''' strings in both base and patch
 *  - Replaces single-line and multiline key values cleanly without leaving orphaned lines
 *  - Supports explicit key deletion via `key = __DT_DELETE__`
 *  - Normalizes dotted/spaced/quoted sections & keys (`[a . b]` == `[a.b]`, `["a"]` == `[a]`)
 *  - Preserves `[array_table.subtable]` nesting inside `[[array_table]]` append blocks
 *  - Reports cap overflows via scratch counters + optional `warn_cb` instead of silent truncation.
 * Caller passes a `TomlMergeScratch` (heap/static) so Win64 freestanding stack frames stay << 4 KiB. */
DT_OVERLAY_NOINLINE inline bool merge_toml_text(
    const char* base, size_t base_len,
    const char* patch, size_t patch_len,
    char* out, size_t out_cap,
    size_t& out_len,
    TomlMergeScratch* scratch,
    TomlWarnFn warn_cb = nullptr,
    void* warn_ctx = nullptr
) {
    out_len = 0;
    if (!out || out_cap == 0 || !scratch)
        return false;

    scratch->norm_pool_used = 0;
    scratch->ops_truncated = 0;
    scratch->appends_truncated = 0;
    scratch->norm_pool_overflow = 0;
    scratch->buffer_overflow = 0;

    auto emit_warn = [&](const char* msg) {
        if (warn_cb)
            warn_cb(msg, warn_ctx);
    };

    // Strip optional UTF-8 BOM from base and patch inputs.
    if (base && base_len >= 3u
        && static_cast<uint8_t>(base[0]) == 0xEFu
        && static_cast<uint8_t>(base[1]) == 0xBBu
        && static_cast<uint8_t>(base[2]) == 0xBFu) {
        base += 3;
        base_len -= 3;
    }
    if (patch && patch_len >= 3u
        && static_cast<uint8_t>(patch[0]) == 0xEFu
        && static_cast<uint8_t>(patch[1]) == 0xBBu
        && static_cast<uint8_t>(patch[2]) == 0xBFu) {
        patch += 3;
        patch_len -= 3;
    }

    auto alloc_norm = [&](const char* src, size_t len, uint32_t& out_off) -> bool {
        if (scratch->norm_pool_used + len > kTomlNormPoolCap) {
            ++scratch->norm_pool_overflow;
            emit_warn("TOML merge normalized key pool exhausted; skipping patch safely");
            return false;
        }
        out_off = static_cast<uint32_t>(scratch->norm_pool_used);
        for (size_t i = 0; i < len; ++i)
            scratch->norm_pool[scratch->norm_pool_used++] = src[i];
        return true;
    };

    TomlKeyOp* ops = scratch->ops;
    size_t op_count = 0;
    TomlAppendBlock* appends = scratch->appends;
    size_t append_count = 0;

    // 1. Parse patch into key-override/delete operations + [[array_table]] append blocks
    //    (preserving nested [array_table.subtable] headers inside their parent array block).
    const char* cur_raw_sec = "";
    size_t cur_raw_sec_len = 0;
    size_t cur_norm_sec_len = 0;
    bool in_array_block = false;
    size_t array_block_start = 0;
    size_t arr_norm_sec_len = 0;

    size_t ppos = 0;
    while (ppos < patch_len) {
        const size_t line_start = ppos;
        size_t eol = ppos;
        while (eol < patch_len && patch[eol] != '\n')
            ++eol;
        size_t raw_len = eol - line_start;
        if (raw_len > 0 && patch[line_start + raw_len - 1] == '\r')
            --raw_len;
        const size_t next_line = (eol < patch_len) ? (eol + 1) : eol;

        const char* sec_name = nullptr;
        size_t sec_len = 0;
        bool is_arr = false;
        if (parse_toml_section_header(patch + line_start, raw_len, sec_name, sec_len, is_arr)) {
            size_t sn_len = 0;
            normalize_toml_key_fallback(sec_name, sec_len, scratch->tmp_norm_sec, kMaxNormKeyLen, sn_len);

            if (in_array_block) {
                if (is_toml_subtable(scratch->tmp_norm_sec, sn_len, scratch->arr_norm_sec, arr_norm_sec_len)) {
                    // Keep [array.subtable] / [[array.subtable]] nested inside its [[array]] block!
                    ppos = next_line;
                    continue;
                }
                if (append_count < kMaxTomlAppends) {
                    appends[append_count++] = {patch + array_block_start, line_start - array_block_start};
                } else {
                    ++scratch->appends_truncated;
                    emit_warn("TOML merge exceeded kMaxTomlAppends cap; skipping patch safely");
                    return false;
                }
                in_array_block = false;
            }

            if (is_arr) {
                in_array_block = true;
                array_block_start = line_start;
                for (size_t k = 0; k < sn_len; ++k)
                    scratch->arr_norm_sec[k] = scratch->tmp_norm_sec[k];
                arr_norm_sec_len = sn_len;
            } else {
                cur_raw_sec = sec_name;
                cur_raw_sec_len = sec_len;
                for (size_t k = 0; k < sn_len; ++k)
                    scratch->cur_norm_sec[k] = scratch->tmp_norm_sec[k];
                cur_norm_sec_len = sn_len;
            }
            ppos = next_line;
            continue;
        }

        const char* key_ptr = nullptr;
        size_t key_len = 0;
        size_t eq_off = 0;
        if (parse_toml_key_lhs_eq(patch + line_start, raw_len, key_ptr, key_len, eq_off)) {
            size_t stmt_raw_end = 0;
            size_t next_pos = next_line;
            bool is_multi = false;
            scan_toml_value_end(patch, patch_len, line_start + eq_off + 1, stmt_raw_end, next_pos, is_multi);
            ppos = next_pos;

            if (in_array_block)
                continue;

            size_t ls = 0;
            while (line_start + ls < stmt_raw_end && is_ws(patch[line_start + ls]))
                ++ls;
            size_t stmt_start = line_start + ls;
            size_t stmt_end = stmt_raw_end;
            while (stmt_end > stmt_start && is_ws(patch[stmt_end - 1]))
                --stmt_end;

            size_t kn_len = 0;
            normalize_toml_key_fallback(key_ptr, key_len, scratch->tmp_norm_key, kMaxNormKeyLen, kn_len);
            const bool is_del = !is_multi
                && is_delete_sentinel_rhs(patch + line_start + eq_off + 1, stmt_raw_end - (line_start + eq_off + 1));

            // Deduplicate if same normalized section+key appears twice in the same patch (last wins).
            bool replaced = false;
            for (size_t i = 0; i < op_count; ++i) {
                if (ops[i].norm_sec_len == cur_norm_sec_len && ops[i].norm_key_len == kn_len
                    && mem_eq(scratch->norm_pool + ops[i].norm_sec_off, scratch->cur_norm_sec, cur_norm_sec_len)
                    && mem_eq(scratch->norm_pool + ops[i].norm_key_off, scratch->tmp_norm_key, kn_len)) {
                    ops[i].stmt = patch + stmt_start;
                    ops[i].stmt_len = stmt_end - stmt_start;
                    ops[i].is_delete = is_del;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                if (op_count >= kMaxTomlOps) {
                    ++scratch->ops_truncated;
                    emit_warn("TOML merge exceeded kMaxTomlOps cap; skipping patch safely");
                    return false;
                }
                uint32_t sec_off = 0;
                uint32_t key_off = 0;
                if (!alloc_norm(scratch->cur_norm_sec, cur_norm_sec_len, sec_off)
                    || !alloc_norm(scratch->tmp_norm_key, kn_len, key_off))
                    return false;
                ops[op_count++] = {
                    cur_raw_sec, cur_raw_sec_len,
                    sec_off, static_cast<uint16_t>(cur_norm_sec_len),
                    key_off, static_cast<uint16_t>(kn_len),
                    patch + stmt_start, stmt_end - stmt_start,
                    is_del, false
                };
            }
            continue;
        }

        ppos = next_line;
    }

    if (in_array_block) {
        if (append_count < kMaxTomlAppends) {
            appends[append_count++] = {patch + array_block_start, patch_len - array_block_start};
        } else {
            ++scratch->appends_truncated;
            emit_warn("TOML merge exceeded kMaxTomlAppends cap; skipping patch safely");
            return false;
        }
    }

    // 2. Stream base TOML statement-by-statement, replacing or deleting single-line & multiline
    //    keys cleanly and inserting new keys before the next section header.
    auto flush_section_additions = [&](const char* sec_norm, size_t slen, size_t& wpos) -> bool {
        for (size_t i = 0; i < op_count; ++i) {
            if (!ops[i].applied && ops[i].norm_sec_len == slen
                && mem_eq(scratch->norm_pool + ops[i].norm_sec_off, sec_norm, slen)) {
                ops[i].applied = true;
                if (ops[i].is_delete)
                    continue;
                if (!buf_append_lf(out, out_cap, wpos, ops[i].stmt, ops[i].stmt_len)
                    || !buf_append_char(out, out_cap, wpos, '\n')) {
                    ++scratch->buffer_overflow;
                    emit_warn("TOML merge output buffer overflow");
                    return false;
                }
            }
        }
        return true;
    };

    size_t wpos = 0;
    size_t bsec_norm_len = 0;
    bool base_in_array = false;
    size_t barr_norm_len = 0;
    size_t bpos = 0;
    while (bpos < base_len) {
        const size_t line_start = bpos;
        size_t eol = bpos;
        while (eol < base_len && base[eol] != '\n')
            ++eol;
        const bool had_nl = (eol < base_len);
        size_t raw_len = eol - line_start;
        if (raw_len > 0 && base[line_start + raw_len - 1] == '\r')
            --raw_len;
        const size_t next_line = had_nl ? (eol + 1) : eol;

        const char* sec_name = nullptr;
        size_t sec_len = 0;
        bool is_arr = false;
        if (parse_toml_section_header(base + line_start, raw_len, sec_name, sec_len, is_arr)) {
            size_t sn_len = 0;
            normalize_toml_key_fallback(sec_name, sec_len, scratch->tmp_norm_sec, kMaxNormKeyLen, sn_len);

            if (base_in_array && is_toml_subtable(scratch->tmp_norm_sec, sn_len, scratch->arr_norm_sec, barr_norm_len)) {
                if (!buf_append(out, out_cap, wpos, base + line_start, raw_len)
                    || !buf_append_char(out, out_cap, wpos, '\n')) {
                    ++scratch->buffer_overflow;
                    emit_warn("TOML merge output buffer overflow");
                    return false;
                }
                bpos = next_line;
                continue;
            }

            if (!base_in_array) {
                if (!flush_section_additions(scratch->cur_norm_sec, bsec_norm_len, wpos))
                    return false;
            }
            if (!buf_append(out, out_cap, wpos, base + line_start, raw_len)
                || !buf_append_char(out, out_cap, wpos, '\n')) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
            base_in_array = is_arr;
            if (is_arr) {
                for (size_t k = 0; k < sn_len; ++k)
                    scratch->arr_norm_sec[k] = scratch->tmp_norm_sec[k];
                barr_norm_len = sn_len;
            } else {
                for (size_t k = 0; k < sn_len; ++k)
                    scratch->cur_norm_sec[k] = scratch->tmp_norm_sec[k];
                bsec_norm_len = sn_len;
            }
            bpos = next_line;
            continue;
        }

        const char* key_ptr = nullptr;
        size_t key_len = 0;
        size_t eq_off = 0;
        if (parse_toml_key_lhs_eq(base + line_start, raw_len, key_ptr, key_len, eq_off)) {
            size_t stmt_raw_end = 0;
            size_t next_pos = next_line;
            bool is_multi = false;
            scan_toml_value_end(base, base_len, line_start + eq_off + 1, stmt_raw_end, next_pos, is_multi);
            const bool stmt_had_nl = (next_pos > stmt_raw_end && base[next_pos - 1] == '\n');
            bpos = next_pos;

            if (!base_in_array) {
                size_t kn_len = 0;
                normalize_toml_key_fallback(key_ptr, key_len, scratch->tmp_norm_key, kMaxNormKeyLen, kn_len);
                bool matched = false;
                for (size_t i = 0; i < op_count; ++i) {
                    if (ops[i].norm_sec_len == bsec_norm_len && ops[i].norm_key_len == kn_len
                        && mem_eq(scratch->norm_pool + ops[i].norm_sec_off, scratch->cur_norm_sec, bsec_norm_len)
                        && mem_eq(scratch->norm_pool + ops[i].norm_key_off, scratch->tmp_norm_key, kn_len)) {
                        ops[i].applied = true;
                        matched = true;
                        if (!ops[i].is_delete) {
                            if (!buf_append_lf(out, out_cap, wpos, ops[i].stmt, ops[i].stmt_len)
                                || !buf_append_char(out, out_cap, wpos, '\n')) {
                                ++scratch->buffer_overflow;
                                emit_warn("TOML merge output buffer overflow");
                                return false;
                            }
                        }
                        break;
                    }
                }
                if (matched)
                    continue;
            }

            if (!buf_append_lf(out, out_cap, wpos, base + line_start, stmt_raw_end - line_start)) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
            if (stmt_had_nl || bpos < base_len) {
                if (!buf_append_char(out, out_cap, wpos, '\n')) {
                    ++scratch->buffer_overflow;
                    emit_warn("TOML merge output buffer overflow");
                    return false;
                }
            }
            continue;
        }

        bpos = next_line;
        if (!buf_append(out, out_cap, wpos, base + line_start, raw_len)) {
            ++scratch->buffer_overflow;
            emit_warn("TOML merge output buffer overflow");
            return false;
        }
        if (had_nl || bpos < base_len) {
            if (!buf_append_char(out, out_cap, wpos, '\n')) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
        }
    }

    if (wpos > 0 && out[wpos - 1] != '\n') {
        if (!buf_append_char(out, out_cap, wpos, '\n')) {
            ++scratch->buffer_overflow;
            emit_warn("TOML merge output buffer overflow");
            return false;
        }
    }

    // Flush additions for the final base section.
    if (!base_in_array) {
        if (!flush_section_additions(scratch->cur_norm_sec, bsec_norm_len, wpos))
            return false;
    }

    // 3. Emit any brand-new [sections] that did not exist in `base` (skipping delete-only ops).
    for (size_t i = 0; i < op_count; ++i) {
        if (ops[i].applied)
            continue;
        if (ops[i].is_delete) {
            ops[i].applied = true;
            continue;
        }
        const char* raw_sec = ops[i].raw_section;
        const size_t raw_slen = ops[i].raw_section_len;
        const char* norm_sec = scratch->norm_pool + ops[i].norm_sec_off;
        const size_t norm_slen = ops[i].norm_sec_len;
        if (raw_slen > 0) {
            if (wpos > 0 && out[wpos - 1] != '\n') {
                if (!buf_append_char(out, out_cap, wpos, '\n')) {
                    ++scratch->buffer_overflow;
                    emit_warn("TOML merge output buffer overflow");
                    return false;
                }
            }
            if (!buf_append_char(out, out_cap, wpos, '\n')
                || !buf_append_char(out, out_cap, wpos, '[')
                || !buf_append(out, out_cap, wpos, raw_sec, raw_slen)
                || !buf_append(out, out_cap, wpos, "]\n", 2)) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
        }
        if (!flush_section_additions(norm_sec, norm_slen, wpos))
            return false;
    }

    // 4. Emit appended [[array_table]] blocks verbatim (including nested [array_table.subtable] blocks).
    for (size_t i = 0; i < append_count; ++i) {
        if (wpos > 0 && out[wpos - 1] != '\n') {
            if (!buf_append_char(out, out_cap, wpos, '\n')) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
        }
        if (!buf_append_char(out, out_cap, wpos, '\n')
            || !buf_append_lf(out, out_cap, wpos, appends[i].data, appends[i].len)) {
            ++scratch->buffer_overflow;
            emit_warn("TOML merge output buffer overflow");
            return false;
        }
        if (wpos > 0 && out[wpos - 1] != '\n') {
            if (!buf_append_char(out, out_cap, wpos, '\n')) {
                ++scratch->buffer_overflow;
                emit_warn("TOML merge output buffer overflow");
                return false;
            }
        }
    }

    out_len = wpos;
    return true;
}

// ============================================================================
// Pure Zero-CRT TOML Value Scanner for order.toml & site_edits.toml
// ============================================================================

inline void skip_to_eol(const char* text, size_t len, size_t& pos) {
    while (pos < len && text[pos] != '\n')
        ++pos;
    if (pos < len && text[pos] == '\n')
        ++pos;
}

/* Parse a TOML value starting at `text[pos]` (after '=' and horizontal whitespace).
 * Supports basic strings ("..."), literal strings ('...'), multi-line basic strings
 * ("""..."""), multi-line literal strings ('''...'''), and bare scalar tokens (bool/int).
 * Advances `pos` past the end of the line containing the closing token.
 * When `discard == true`, consumes the value syntactically without storing bytes.
 * Sets `out_is_string` when the value was quoted. Returns false on syntax error or overflow. */
DT_OVERLAY_NOINLINE inline bool parse_toml_value_at(
    const char* text, size_t len, size_t& pos,
    char* out, size_t cap, size_t& out_len,
    bool& out_is_string,
    bool discard = false
) {
    out_len = 0;
    out_is_string = false;
    if (!discard && out && cap > 0)
        out[0] = '\0';
    if (!text || pos >= len)
        return false;

    auto emit = [&](char ch, bool& overflow) {
        if (discard)
            return;
        if (out && out_len + 1 < cap)
            out[out_len++] = ch;
        else
            overflow = true;
    };

    const char lead = text[pos];
    if (lead == '"' || lead == '\'') {
        out_is_string = true;
        const bool is_basic = (lead == '"');
        const bool is_multi = (pos + 2 < len && text[pos + 1] == lead && text[pos + 2] == lead);
        pos += is_multi ? 3u : 1u;
        if (is_multi) {
            // Per TOML 1.0, trim one immediate newline following opening """ or '''.
            if (pos < len && text[pos] == '\r' && pos + 1 < len && text[pos + 1] == '\n')
                pos += 2;
            else if (pos < len && text[pos] == '\n')
                ++pos;
        }

        bool overflow = false;
        bool closed = false;
        bool bad_escape = false;

        while (pos < len) {
            const char c = text[pos];
            if (!is_multi && (c == '\n' || c == '\r'))
                break;

            if (is_basic && c == '\\') {
                ++pos;
                if (pos >= len) {
                    bad_escape = true;
                    break;
                }
                if (is_multi) {
                    // Line-ending backslash trims trailing whitespace and newlines.
                    size_t probe = pos;
                    while (probe < len && (text[probe] == ' ' || text[probe] == '\t' || text[probe] == '\r'))
                        ++probe;
                    if (probe < len && text[probe] == '\n') {
                        pos = probe + 1;
                        while (pos < len && (text[pos] == ' ' || text[pos] == '\t'
                                             || text[pos] == '\r' || text[pos] == '\n'))
                            ++pos;
                        continue;
                    }
                }
                const char esc = text[pos++];
                if (esc == 'n') emit('\n', overflow);
                else if (esc == 'r') emit('\r', overflow);
                else if (esc == 't') emit('\t', overflow);
                else if (esc == '"') emit('"', overflow);
                else if (esc == '\\') emit('\\', overflow);
                else if (esc == 'b') emit('\b', overflow);
                else if (esc == 'f') emit('\f', overflow);
                else {
                    bad_escape = true;
                }
                continue;
            }

            if (c == lead) {
                if (!is_multi) {
                    ++pos;
                    closed = true;
                    break;
                }
                size_t q = 0;
                while (pos + q < len && text[pos + q] == lead)
                    ++q;
                if (q >= 3u) {
                    if (q > 5u) {
                        pos += q;
                        bad_escape = true;
                        closed = true;
                        break;
                    }
                    for (size_t k = 0; k < q - 3u; ++k)
                        emit(lead, overflow);
                    pos += q;
                    closed = true;
                    break;
                }
                for (size_t k = 0; k < q; ++k)
                    emit(lead, overflow);
                pos += q;
                continue;
            }

            // Normalize CRLF inside multi-line basic strings to LF so Windows-saved edits match pack LF.
            if (is_multi && is_basic && c == '\r' && pos + 1 < len && text[pos + 1] == '\n') {
                ++pos;
                continue;
            }
            emit(c, overflow);
            ++pos;
        }

        // Verify only whitespace or #comment remains on the closing line.
        bool trailing_garbage = false;
        while (pos < len && text[pos] != '\n') {
            if (text[pos] == '#') {
                while (pos < len && text[pos] != '\n')
                    ++pos;
                break;
            }
            if (!is_ws(text[pos]))
                trailing_garbage = true;
            ++pos;
        }
        if (pos < len && text[pos] == '\n')
            ++pos;

        if (!discard && out && cap > 0)
            out[out_len] = '\0';
        if (!closed || bad_escape || trailing_garbage || (!discard && overflow)) {
            if (!discard && out && cap > 0)
                out[0] = '\0';
            out_len = 0;
            return false;
        }
        return true;
    }

    // Bare scalar value (integer, boolean, etc.): read until # or newline.
    const size_t vs = pos;
    size_t ve = pos;
    while (ve < len && text[ve] != '\n' && text[ve] != '#')
        ++ve;
    size_t trim_end = ve;
    while (trim_end > vs && is_ws(text[trim_end - 1]))
        --trim_end;
    skip_to_eol(text, len, pos);

    const size_t vlen = trim_end - vs;
    if (vlen == 0)
        return false;
    if (discard)
        return true;
    if (!out || vlen + 1 > cap) {
        if (out && cap > 0)
            out[0] = '\0';
        out_len = 0;
        return false;
    }
    for (size_t i = 0; i < vlen; ++i)
        out[i] = text[vs + i];
    out[vlen] = '\0';
    out_len = vlen;
    return true;
}

/* Parse a single `key = ` prefix at `text[pos]`. Advances `pos` to the start of the value
 * (right after '=' and horizontal whitespace). Returns false and skips the line if malformed. */
inline bool parse_toml_key_prefix(
    const char* text, size_t len, size_t& pos,
    const char*& out_key, size_t& out_key_len
) {
    const size_t line_start = pos;
    size_t eq = pos;
    bool in_dq = false;
    bool in_sq = false;
    while (eq < len && text[eq] != '\n') {
        const char c = text[eq];
        if (c == '\\' && in_dq && eq + 1 < len) {
            eq += 2;
            continue;
        }
        if (c == '"' && !in_sq) in_dq = !in_dq;
        else if (c == '\'' && !in_dq) in_sq = !in_sq;
        else if (c == '#' && !in_dq && !in_sq) {
            skip_to_eol(text, len, pos);
            return false;
        } else if (c == '=' && !in_dq && !in_sq) {
            break;
        }
        ++eq;
    }
    if (eq >= len || text[eq] != '=') {
        skip_to_eol(text, len, pos);
        return false;
    }
    size_t ks = line_start;
    size_t ke = eq;
    while (ks < ke && is_ws(text[ks])) ++ks;
    while (ke > ks && is_ws(text[ke - 1])) --ke;
    if (ke >= ks + 2 && ((text[ks] == '"' && text[ke - 1] == '"')
                         || (text[ks] == '\'' && text[ke - 1] == '\''))) {
        ++ks;
        --ke;
    }
    if (ke <= ks) {
        skip_to_eol(text, len, pos);
        return false;
    }
    out_key = text + ks;
    out_key_len = ke - ks;
    pos = eq + 1;
    while (pos < len && (text[pos] == ' ' || text[pos] == '\t'))
        ++pos;
    return true;
}

// ============================================================================
// Ordered Overlay Roots Parser (<game_dir>/dt_overlays/order.toml)
// ============================================================================

struct OverlayRootSpec {
    char id[kMaxOverlayId];
    char rel_path[kMaxDiskPath]; // Normalized relative path under game_dir ('/'-separated)
    int32_t priority;
    uint32_t sequence;
    bool merge_toml;
    bool enabled;
};

/* Parse <game_dir>/dt_overlays/order.toml into `out_roots[0..cap)`.
 * Safely normalizes each [[overlay]] relative path under game_dir, rejecting `..`
 * traversal, drive letters, UNC/absolute escapes, and malformed/truncated entries.
 * Returns accepted enabled entries sorted in ascending (priority, sequence) order. */
DT_OVERLAY_NOINLINE inline size_t parse_order_toml(
    const char* text,
    size_t len,
    OverlayRootSpec* out_roots,
    size_t cap
) {
    if (!text || len == 0 || !out_roots || cap == 0)
        return 0;

    size_t pos = 0;
    if (len >= 3u
        && static_cast<uint8_t>(text[0]) == 0xEFu
        && static_cast<uint8_t>(text[1]) == 0xBBu
        && static_cast<uint8_t>(text[2]) == 0xBFu) {
        pos = 3u;
    }

    size_t count = 0;
    bool in_overlay = false;
    bool entry_invalid = false;
    bool has_path = false;
    OverlayRootSpec cur{};

    auto begin_entry = [&]() {
        in_overlay = true;
        entry_invalid = false;
        has_path = false;
        cur.id[0] = '\0';
        cur.rel_path[0] = '\0';
        cur.priority = 0;
        cur.sequence = static_cast<uint32_t>(count);
        cur.merge_toml = false;
        cur.enabled = true;
    };

    auto commit_entry = [&]() {
        if (!in_overlay)
            return;
        in_overlay = false;
        if (entry_invalid || !has_path || !cur.enabled || count >= cap)
            return;
        if (!cur.id[0])
            str_copy(cur.id, sizeof(cur.id), cur.rel_path);
        cur.sequence = static_cast<uint32_t>(count);
        out_roots[count++] = cur;
    };

    char val_buf[kMaxDiskPath];
    while (pos < len) {
        while (pos < len && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n'))
            ++pos;
        if (pos >= len)
            break;
        if (text[pos] == '#') {
            skip_to_eol(text, len, pos);
            continue;
        }
        if (text[pos] == '[') {
            const size_t line_start = pos;
            size_t eol = pos;
            while (eol < len && text[eol] != '\n')
                ++eol;
            size_t raw_len = eol - line_start;
            if (raw_len > 0 && text[line_start + raw_len - 1] == '\r')
                --raw_len;
            pos = (eol < len) ? (eol + 1) : eol;

            const char* sec_name = nullptr;
            size_t sec_len = 0;
            bool is_arr = false;
            if (parse_toml_section_header(text + line_start, raw_len, sec_name, sec_len, is_arr)) {
                commit_entry();
                if (is_arr && sec_len == 7u && mem_eq(sec_name, "overlay", 7u))
                    begin_entry();
            }
            continue;
        }

        const char* key_ptr = nullptr;
        size_t key_len = 0;
        if (!parse_toml_key_prefix(text, len, pos, key_ptr, key_len))
            continue;

        size_t vlen = 0;
        bool is_str = false;
        if (!in_overlay) {
            parse_toml_value_at(text, len, pos, nullptr, 0, vlen, is_str, true);
            continue;
        }

        if (key_len == 2u && mem_eq(key_ptr, "id", 2u)) {
            if (!parse_toml_value_at(text, len, pos, cur.id, sizeof(cur.id), vlen, is_str) || !is_str)
                entry_invalid = true;
        } else if (key_len == 4u && mem_eq(key_ptr, "path", 4u)) {
            if (!parse_toml_value_at(text, len, pos, val_buf, sizeof(val_buf), vlen, is_str) || !is_str) {
                entry_invalid = true;
            } else if (!normalize_rel_subpath(val_buf, vlen, cur.rel_path, sizeof(cur.rel_path))) {
                entry_invalid = true;
            } else {
                has_path = true;
            }
        } else if (key_len == 8u && mem_eq(key_ptr, "priority", 8u)) {
            int32_t prio = 0;
            if (!parse_toml_value_at(text, len, pos, val_buf, sizeof(val_buf), vlen, is_str)
                || is_str || !parse_i32_checked(val_buf, vlen, prio))
                entry_invalid = true;
            else
                cur.priority = prio;
        } else if (key_len == 10u && mem_eq(key_ptr, "merge_toml", 10u)) {
            if (!parse_toml_value_at(text, len, pos, val_buf, sizeof(val_buf), vlen, is_str) || is_str) {
                entry_invalid = true;
            } else if (str_eq_ci_n(val_buf, vlen, "true")) {
                cur.merge_toml = true;
            } else if (str_eq_ci_n(val_buf, vlen, "false")) {
                cur.merge_toml = false;
            } else {
                entry_invalid = true;
            }
        } else if (key_len == 7u && mem_eq(key_ptr, "enabled", 7u)) {
            if (!parse_toml_value_at(text, len, pos, val_buf, sizeof(val_buf), vlen, is_str) || is_str) {
                entry_invalid = true;
            } else if (str_eq_ci_n(val_buf, vlen, "true")) {
                cur.enabled = true;
            } else if (str_eq_ci_n(val_buf, vlen, "false")) {
                cur.enabled = false;
            } else {
                entry_invalid = true;
            }
        } else {
            parse_toml_value_at(text, len, pos, nullptr, 0, vlen, is_str, true);
        }
    }
    commit_entry();

    // Stable ascending (priority, sequence) insertion sort.
    for (size_t i = 1; i < count; ++i) {
        const OverlayRootSpec key = out_roots[i];
        size_t j = i;
        while (j > 0) {
            const OverlayRootSpec& prev = out_roots[j - 1];
            const bool after = (prev.priority > key.priority)
                || (prev.priority == key.priority && prev.sequence > key.sequence);
            if (!after)
                break;
            out_roots[j] = out_roots[j - 1];
            --j;
        }
        out_roots[j] = key;
    }
    return count;
}

// ============================================================================
// In-Memory [[site_edit]] Parser & Single-Occurrence Safe Applier
// ============================================================================

/* Parse <game_dir>/dt_overlays/site_edits.toml directly into `index.site_edits[]`.
 * Uses `index.site_edits[index.site_edit_count]` as staging storage so the stack frame
 * stays tiny (<< 1 KiB). Returns the number of valid [[site_edit]] entries added. */
DT_OVERLAY_NOINLINE inline size_t parse_site_edits_toml(const char* text, size_t len, OverlayIndex& index) {
    if (!text || len == 0)
        return 0;

    size_t pos = 0;
    if (len >= 3u
        && static_cast<uint8_t>(text[0]) == 0xEFu
        && static_cast<uint8_t>(text[1]) == 0xBBu
        && static_cast<uint8_t>(text[2]) == 0xBFu) {
        pos = 3u;
    }

    size_t added = 0;
    bool in_edit = false;
    bool edit_invalid = false;
    bool has_file = false;
    bool has_find = false;

    auto reset_staging = [&]() {
        if (index.site_edit_count >= kMaxSiteEdits)
            return;
        SiteEditEntry& cur = index.site_edits[index.site_edit_count];
        cur.pack_path[0] = '\0';
        cur.pack_path_len = 0;
        cur.sequence = 0;
        cur.find[0] = '\0';
        cur.find_len = 0;
        cur.replace[0] = '\0';
        cur.replace_len = 0;
        cur.append[0] = '\0';
        cur.append_len = 0;
        cur.has_replace = 0;
    };

    auto begin_edit = [&]() {
        in_edit = true;
        edit_invalid = (index.site_edit_count >= kMaxSiteEdits);
        has_file = false;
        has_find = false;
        reset_staging();
    };

    auto commit_edit = [&]() {
        if (!in_edit)
            return;
        in_edit = false;
        if (edit_invalid || !has_file || index.site_edit_count >= kMaxSiteEdits) {
            reset_staging();
            return;
        }
        SiteEditEntry& cur = index.site_edits[index.site_edit_count];
        const bool valid_replace = (cur.find_len > 0 && cur.has_replace != 0u);
        const bool valid_append = (cur.append_len > 0);
        if ((has_find && (!valid_replace)) || (!valid_replace && !valid_append)) {
            reset_staging();
            return;
        }
        HashSlot* slot = index.find_or_insert_path_slot(cur.pack_path, cur.pack_path_len);
        if (!slot) {
            reset_staging();
            return;
        }
        cur.sequence = index.site_edit_count;
        ++index.site_edit_count;
        ++slot->site_edit_count;
        ++added;
    };

    char raw_file[kMaxPackPath];
    while (pos < len) {
        while (pos < len && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n'))
            ++pos;
        if (pos >= len)
            break;
        if (text[pos] == '#') {
            skip_to_eol(text, len, pos);
            continue;
        }
        if (text[pos] == '[') {
            const size_t line_start = pos;
            size_t eol = pos;
            while (eol < len && text[eol] != '\n')
                ++eol;
            size_t raw_len = eol - line_start;
            if (raw_len > 0 && text[line_start + raw_len - 1] == '\r')
                --raw_len;
            pos = (eol < len) ? (eol + 1) : eol;

            const char* sec_name = nullptr;
            size_t sec_len = 0;
            bool is_arr = false;
            if (parse_toml_section_header(text + line_start, raw_len, sec_name, sec_len, is_arr)) {
                commit_edit();
                if (is_arr && sec_len == 9u && mem_eq(sec_name, "site_edit", 9u))
                    begin_edit();
            }
            continue;
        }

        const char* key_ptr = nullptr;
        size_t key_len = 0;
        if (!parse_toml_key_prefix(text, len, pos, key_ptr, key_len))
            continue;

        size_t vlen = 0;
        bool is_str = false;
        if (!in_edit || edit_invalid || index.site_edit_count >= kMaxSiteEdits) {
            parse_toml_value_at(text, len, pos, nullptr, 0, vlen, is_str, true);
            continue;
        }

        SiteEditEntry& cur = index.site_edits[index.site_edit_count];
        if (key_len == 4u && mem_eq(key_ptr, "file", 4u)) {
            size_t nlen = 0;
            if (!parse_toml_value_at(text, len, pos, raw_file, sizeof(raw_file), vlen, is_str) || !is_str) {
                edit_invalid = true;
            } else if (!normalize_pack_path(raw_file, vlen, cur.pack_path, sizeof(cur.pack_path), &nlen)) {
                edit_invalid = true;
            } else {
                cur.pack_path_len = static_cast<uint16_t>(nlen);
                has_file = true;
            }
        } else if (key_len == 4u && mem_eq(key_ptr, "find", 4u)) {
            if (!parse_toml_value_at(text, len, pos, cur.find, sizeof(cur.find), vlen, is_str) || !is_str) {
                edit_invalid = true;
            } else {
                cur.find_len = static_cast<uint16_t>(vlen);
                has_find = true;
            }
        } else if (key_len == 7u && mem_eq(key_ptr, "replace", 7u)) {
            if (!parse_toml_value_at(text, len, pos, cur.replace, sizeof(cur.replace), vlen, is_str) || !is_str) {
                edit_invalid = true;
            } else {
                cur.replace_len = static_cast<uint16_t>(vlen);
                cur.has_replace = 1u;
            }
        } else if (key_len == 6u && mem_eq(key_ptr, "append", 6u)) {
            if (!parse_toml_value_at(text, len, pos, cur.append, sizeof(cur.append), vlen, is_str) || !is_str) {
                edit_invalid = true;
            } else {
                cur.append_len = static_cast<uint16_t>(vlen);
            }
        } else {
            parse_toml_value_at(text, len, pos, nullptr, 0, vlen, is_str, true);
        }
    }
    commit_edit();
    return added;
}

/* Apply a single SiteEditEntry onto `src[0..src_len)` into `out[0..out_cap)`.
 *  - If `edit.find_len > 0`: requires an EXACT single occurrence in `src`. If 0 or >= 2
 *    occurrences are found, fails closed (returns false, leaving caller's buffer untouched).
 *  - If `edit.append_len > 0`: appends cleanly, adding a leading '\n' if the buffer is
 *    non-empty and does not already end with '\n'.
 * Returns true when an edit was produced (with `out_len` set), false if skipped or out of space. */
DT_OVERLAY_NOINLINE inline bool apply_site_edit(
    const char* src, size_t src_len,
    const SiteEditEntry& edit,
    char* out, size_t out_cap,
    size_t& out_len
) {
    out_len = 0;
    if (!out || out_cap == 0 || (!src && src_len > 0))
        return false;
    if (edit.find_len == 0 && edit.append_len == 0)
        return false;
    if (edit.find_len > 0 && edit.has_replace == 0u)
        return false;

    size_t wpos = 0;
    if (edit.find_len > 0) {
        if (edit.find_len > src_len)
            return false;
        size_t match_pos = kPatternNotFound;
        const size_t last = src_len - edit.find_len;
        const char first = edit.find[0];
        for (size_t i = 0; i <= last; ++i) {
            if (src[i] == first && mem_eq(src + i, edit.find, edit.find_len)) {
                if (match_pos != kPatternNotFound)
                    return false; // Ambiguous (>1 occurrences): fail closed without mutating.
                match_pos = i;
            }
        }
        if (match_pos == kPatternNotFound)
            return false; // Missing target (0 occurrences): fail closed without mutating.
        if (match_pos > 0 && !buf_append(out, out_cap, wpos, src, match_pos))
            return false;
        if (edit.replace_len > 0 && !buf_append(out, out_cap, wpos, edit.replace, edit.replace_len))
            return false;
        const size_t tail = match_pos + edit.find_len;
        if (tail < src_len && !buf_append(out, out_cap, wpos, src + tail, src_len - tail))
            return false;
    } else {
        if (src_len > 0 && !buf_append(out, out_cap, wpos, src, src_len))
            return false;
    }

    if (edit.append_len > 0) {
        if (wpos > 0 && out[wpos - 1] != '\n') {
            if (!buf_append_char(out, out_cap, wpos, '\n'))
                return false;
        }
        if (!buf_append(out, out_cap, wpos, edit.append, edit.append_len))
            return false;
    }

    out_len = wpos;
    return true;
}

// ============================================================================
// Shared Overlay Merge & Site-Edit Pipeline (Known-Build & AOB Survival Mode)
// ============================================================================

using OverlayAllocFn = void* (*)(size_t bytes, void* ctx);
using OverlayFreeFn = void (*)(void* ptr, void* ctx);
using OverlayReadDiskFn = uint8_t* (*)(const char* disk_path, size_t max_bytes, size_t& out_size, void* ctx);

struct OverlayPipelineOps {
    OverlayAllocFn alloc_fn = nullptr;
    OverlayFreeFn free_fn = nullptr;
    OverlayReadDiskFn read_disk_fn = nullptr; // Required when any patch has SourceKind::DiskFile
    TomlWarnFn warn_fn = nullptr;             // Optional TOML cap-warning callback
    void* alloc_ctx = nullptr;
    void* warn_ctx = nullptr;
    size_t max_merge_bytes = 4u * 1024u * 1024u;
};

struct OverlayPipelineResult {
    char* owned_buf = nullptr; // Non-null iff modified; caller releases via ops.free_fn
    size_t len = 0;
    uint32_t toml_merges_applied = 0;
    uint32_t site_edits_applied = 0;
    uint32_t cap_warnings = 0;
    bool modified = false;
};

/* Run Steps B (ascending key-level TOML merges) and C (declared-order [[site_edit]] records)
 * on `base_data[0..base_len)` purely in allocator-owned scratch buffers.
 * Never mutates `base_data`; when `out_res.modified == true`, `out_res.owned_buf[0..out_res.len)`
 * holds the final bytes (caller frees via `ops.free_fn`). Shared verbatim by both known-build
 * `hook_pack_read_entry()` and unknown-build survival `hook_aob_read_pack_or_file()`. */
DT_OVERLAY_NOINLINE inline void apply_overlay_merge_and_edits(
    const char* base_data,
    size_t base_len,
    const TomlPatchEntry* patches,
    const uint8_t* const* mem_patch_copies,
    size_t patch_count,
    size_t skip_up_to_patch,
    const SiteEditEntry* site_edits,
    size_t site_edit_count,
    TomlMergeScratch* merge_scratch,
    const OverlayPipelineOps& ops,
    OverlayPipelineResult& out_res
) {
    out_res = {};
    if (!ops.alloc_fn || !ops.free_fn || (!base_data && base_len > 0))
        return;

    const char* cur_ptr = base_data;
    size_t cur_len = base_len;
    char* cur_owned = nullptr;

    // Step B: Apply composable key-level TOML patches in ascending (priority, sequence) order.
    if (patches && patch_count > 0 && merge_scratch) {
        for (size_t i = 0; i < patch_count; ++i) {
            if (skip_up_to_patch != kPatternNotFound && i <= skip_up_to_patch)
                continue;
            const auto& pe = patches[i];
            const char* patch_text = nullptr;
            size_t patch_len = 0;
            uint8_t* disk_patch_buf = nullptr;

            if (pe.kind == SourceKind::MemoryBuffer) {
                patch_text = mem_patch_copies
                    ? reinterpret_cast<const char*>(mem_patch_copies[i])
                    : pe.mem_data;
                patch_len = pe.mem_size;
            } else if (pe.kind == SourceKind::DiskFile && ops.read_disk_fn) {
                disk_patch_buf = ops.read_disk_fn(pe.disk_path, ops.max_merge_bytes, patch_len, ops.alloc_ctx);
                patch_text = reinterpret_cast<const char*>(disk_patch_buf);
            }

            if (!patch_text || patch_len == 0) {
                if (disk_patch_buf)
                    ops.free_fn(disk_patch_buf, ops.alloc_ctx);
                continue;
            }

            if (cur_len <= ops.max_merge_bytes && patch_len <= ops.max_merge_bytes) {
                const size_t merged_cap = cur_len + patch_len + 4096u;
                if (merged_cap <= ops.max_merge_bytes) {
                    auto* merged = static_cast<char*>(ops.alloc_fn(merged_cap, ops.alloc_ctx));
                    if (merged) {
                        size_t merged_len = 0;
                        if (merge_toml_text(cur_ptr, cur_len, patch_text, patch_len,
                                            merged, merged_cap, merged_len, merge_scratch,
                                            ops.warn_fn, ops.warn_ctx)) {
                            if (cur_owned)
                                ops.free_fn(cur_owned, ops.alloc_ctx);
                            cur_owned = merged;
                            cur_ptr = merged;
                            cur_len = merged_len;
                            ++out_res.toml_merges_applied;
                            out_res.modified = true;
                        } else {
                            if (merge_scratch->ops_truncated
                                || merge_scratch->appends_truncated
                                || merge_scratch->norm_pool_overflow
                                || merge_scratch->buffer_overflow) {
                                ++out_res.cap_warnings;
                            }
                            ops.free_fn(merged, ops.alloc_ctx);
                        }
                    }
                }
            }

            if (disk_patch_buf)
                ops.free_fn(disk_patch_buf, ops.alloc_ctx);
        }
    }

    // Step C: Apply matching in-memory [[site_edit]] records in declared order.
    if (site_edits && site_edit_count > 0) {
        for (size_t i = 0; i < site_edit_count; ++i) {
            const auto& edit = site_edits[i];
            if (cur_len <= ops.max_merge_bytes) {
                const size_t edit_cap = cur_len + edit.replace_len + edit.append_len + 64u;
                if (edit_cap <= ops.max_merge_bytes) {
                    auto* edited = static_cast<char*>(ops.alloc_fn(edit_cap, ops.alloc_ctx));
                    if (edited) {
                        size_t edited_len = 0;
                        if (apply_site_edit(cur_ptr, cur_len, edit, edited, edit_cap, edited_len)) {
                            if (cur_owned)
                                ops.free_fn(cur_owned, ops.alloc_ctx);
                            cur_owned = edited;
                            cur_ptr = edited;
                            cur_len = edited_len;
                            ++out_res.site_edits_applied;
                            out_res.modified = true;
                        } else {
                            ops.free_fn(edited, ops.alloc_ctx);
                        }
                    }
                }
            }
        }
    }

    out_res.owned_buf = cur_owned;
    out_res.len = cur_len;
}

// ============================================================================
// Fail-Closed Unique AOB Pattern Scanner & PE Section Locator
// ============================================================================

/* Scan `buf[0..len)` for exact byte pattern `pat[0..pat_len)`.
 * Returns the exact byte offset iff there is EXACTLY ONE match in `buf`.
 * Returns `kPatternNotFound` on invalid arguments, 0 matches, or >= 2 matches (fail-closed). */
inline size_t find_unique_pattern(
    const uint8_t* buf,
    size_t len,
    const uint8_t* pat,
    size_t pat_len
) {
    if (!buf || !pat || pat_len == 0 || pat_len > len)
        return kPatternNotFound;
    size_t found = kPatternNotFound;
    const size_t last = len - pat_len;
    const uint8_t first = pat[0];
    for (size_t i = 0; i <= last; ++i) {
        if (buf[i] != first)
            continue;
        bool ok = true;
        for (size_t j = 1; j < pat_len; ++j) {
            if (buf[i + j] != pat[j]) {
                ok = false;
                break;
            }
        }
        if (ok) {
            if (found != kPatternNotFound)
                return kPatternNotFound; // Ambiguous (>=2 matches): fail closed.
            found = i;
        }
    }
    return found;
}

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

/* Locate a named section (e.g. ".text") inside an in-memory PE image with strict bounds checks. */
inline bool find_pe_section(
    const uint8_t* image_base,
    uint32_t image_size,
    const char* sec_name,
    uint32_t& out_va,
    uint32_t& out_size
) {
    out_va = 0;
    out_size = 0;
    if (!image_base || !sec_name || image_size < 0x200u)
        return false;
    if (image_base[0] != 'M' || image_base[1] != 'Z')
        return false;
    const uint32_t pe_off = read_u32_le(image_base + 0x3Cu);
    if (pe_off > image_size || image_size - pe_off < 24u)
        return false;
    if (image_base[pe_off] != 'P' || image_base[pe_off + 1] != 'E'
        || image_base[pe_off + 2] != 0u || image_base[pe_off + 3] != 0u)
        return false;

    const uint16_t num_sections = read_u16_le(image_base + pe_off + 6u);
    const uint16_t opt_size = read_u16_le(image_base + pe_off + 20u);
    const size_t sec_table = static_cast<size_t>(pe_off) + 24u + opt_size;
    if (sec_table > image_size || static_cast<size_t>(num_sections) * 40u > image_size - sec_table)
        return false;

    const size_t want_len = str_len(sec_name);
    if (want_len == 0 || want_len > 8u)
        return false;
    for (uint16_t i = 0; i < num_sections; ++i) {
        const uint8_t* sh = image_base + sec_table + static_cast<size_t>(i) * 40u;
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
        uint32_t vsize = read_u32_le(sh + 8u);
        const uint32_t vaddr = read_u32_le(sh + 12u);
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

// ============================================================================
// GCC/MinGW libstdc++ SSO std::string & std::vector<std::string> ABI Helpers
// ============================================================================

struct GccString {
    char* ptr;
    size_t size;
    union {
        char local_buf[16];
        size_t capacity;
    };
};
static_assert(sizeof(GccString) == 32);

struct GccStringVec {
    GccString* begin;
    GccString* end;
    GccString* cap_end;
};
static_assert(sizeof(GccStringVec) == 24);

struct GccStringVecSize {
    GccString* data;
    size_t size;
    size_t cap;
};
static_assert(sizeof(GccStringVecSize) == 24);

using GameOpNewFn = void* (*)(size_t);
using GameOpDeleteFn = void (*)(void*, size_t);

inline bool gcc_string_is_sso(const GccString* s) {
    return s->ptr == s->local_buf;
}

inline void gcc_string_init_empty(GccString* s) {
    s->ptr = s->local_buf;
    s->size = 0;
    s->local_buf[0] = '\0';
}

DT_OVERLAY_NOINLINE inline bool gcc_string_assign(
    GccString* s,
    const void* data,
    size_t len,
    GameOpNewFn op_new,
    GameOpDeleteFn op_delete
) {
    if (!s || !op_new || !op_delete)
        return false;
    const auto* src = static_cast<const char*>(data);
    if (len <= 15u) {
        if (!gcc_string_is_sso(s) && s->ptr) {
            op_delete(s->ptr, s->capacity + 1u);
            s->ptr = s->local_buf;
        }
        for (size_t i = 0; i < len; ++i)
            s->local_buf[i] = src[i];
        s->local_buf[len] = '\0';
        s->size = len;
        return true;
    }

    const size_t cur_cap = gcc_string_is_sso(s) ? 15u : s->capacity;
    if (len > cur_cap) {
        char* fresh = static_cast<char*>(op_new(len + 1u));
        if (!fresh)
            return false;
        for (size_t i = 0; i < len; ++i)
            fresh[i] = src[i];
        fresh[len] = '\0';
        if (!gcc_string_is_sso(s) && s->ptr)
            op_delete(s->ptr, s->capacity + 1u);
        s->ptr = fresh;
        s->capacity = len;
        s->size = len;
        return true;
    }

    for (size_t i = 0; i < len; ++i)
        s->ptr[i] = src[i];
    s->ptr[len] = '\0';
    s->size = len;
    return true;
}

/* Move one libstdc++ SSO std::string into a freshly allocated slot (fixing internal SSO ptr). */
inline void gcc_string_move_construct(GccString* dst, GccString* src) {
    dst->size = src->size;
    if (gcc_string_is_sso(src)) {
        dst->ptr = dst->local_buf;
        for (size_t i = 0; i <= src->size && i < 16u; ++i)
            dst->local_buf[i] = src->local_buf[i];
    } else {
        dst->ptr = src->ptr;
        dst->capacity = src->capacity;
    }
    gcc_string_init_empty(src);
}

inline bool gcc_string_vec_append_unique(
    GccStringVec* vec,
    const char* name,
    size_t len,
    GameOpNewFn op_new,
    GameOpDeleteFn op_delete,
    bool vec_size_abi = false
) {
    if (!vec || !name || !op_new || !op_delete)
        return false;
    if (vec_size_abi) {
        auto* svec = reinterpret_cast<GccStringVecSize*>(vec);
        for (size_t i = 0; i < svec->size; ++i) {
            if (svec->data[i].size == len && mem_eq(svec->data[i].ptr, name, len))
                return true;
        }
        const size_t count = svec->size;
        const size_t cap = svec->cap;
        if (count >= cap) {
            const size_t new_cap = cap ? (cap * 2u) : 8u;
            auto* fresh = static_cast<GccString*>(op_new(new_cap * sizeof(GccString)));
            if (!fresh)
                return false;
            for (size_t i = 0; i < count; ++i)
                gcc_string_move_construct(&fresh[i], &svec->data[i]);
            if (svec->data)
                op_delete(svec->data, cap * sizeof(GccString));
            svec->data = fresh;
            svec->cap = new_cap;
        }
        GccString* slot = svec->data + count;
        gcc_string_init_empty(slot);
        if (!gcc_string_assign(slot, name, len, op_new, op_delete))
            return false;
        svec->size = count + 1u;
        return true;
    }
    for (GccString* it = vec->begin; it < vec->end; ++it) {
        if (it->size == len && mem_eq(it->ptr, name, len))
            return true;
    }
    const size_t count = static_cast<size_t>(vec->end - vec->begin);
    const size_t cap = static_cast<size_t>(vec->cap_end - vec->begin);
    if (count >= cap) {
        const size_t new_cap = cap ? (cap * 2u) : 8u;
        auto* fresh = static_cast<GccString*>(op_new(new_cap * sizeof(GccString)));
        if (!fresh)
            return false;
        for (size_t i = 0; i < count; ++i)
            gcc_string_move_construct(&fresh[i], &vec->begin[i]);
        if (vec->begin)
            op_delete(vec->begin, cap * sizeof(GccString));
        vec->begin = fresh;
        vec->end = fresh + count;
        vec->cap_end = fresh + new_cap;
    }
    GccString* slot = vec->end;
    gcc_string_init_empty(slot);
    if (!gcc_string_assign(slot, name, len, op_new, op_delete))
        return false;
    vec->end = slot + 1;
    return true;
}

enum class AobReadSiteKind : uint8_t {
    None = 0,
    Pristine = 1,       // Bytes [0..19) match stock prologue -> hook_jump
    ChainedFf25 = 2,    // Bytes [0..14) are FF 25 00 00 00 00 <abs64> + (90*5 or pristine[14..19)) -> atomic ptr swap at +6
    ChainedE9 = 3,      // Byte 0 is E9 <rel32> -> hook_jump(5) chaining through E9 target
};

struct AobReadSiteMatch {
    AobReadSiteKind kind = AobReadSiteKind::None;
    size_t offset = kPatternNotFound;
    uint64_t existing_target = 0; // Absolute pointer for ChainedFf25; signed rel32 cast to u64 for ChainedE9
};

/* Locate ReadPackOrFile uniquely in `.text`, tolerating a pre-chainloaded loader's
 * FF 25 00 00 00 00 <abs64> (19B NOP-padded or 14B unpadded with intact pristine[14..19))
 * or E9 <rel32> detour when the post-prologue tail [19..19+tail_len) matches uniquely
 * (exactly 1 match; fails closed on 0 or >1). */
inline AobReadSiteMatch find_unique_aob_read_site(
    const uint8_t* text,
    size_t text_size,
    const uint8_t* pristine_sig,
    size_t pristine_len,
    const uint8_t* tail_sig,
    size_t tail_len,
    size_t prologue_len = 19u
) {
    AobReadSiteMatch res{};
    if (!text || text_size == 0u)
        return res;
    if (pristine_sig && pristine_len > 0u) {
        const size_t off = find_unique_pattern(text, text_size, pristine_sig, pristine_len);
        if (off != kPatternNotFound) {
            res.kind = AobReadSiteKind::Pristine;
            res.offset = off;
            return res;
        }
    }
    if (!tail_sig || tail_len == 0u || text_size < prologue_len + tail_len)
        return res;
    const size_t tail_off = find_unique_pattern(text, text_size, tail_sig, tail_len);
    if (tail_off == kPatternNotFound || tail_off < prologue_len)
        return res;
    const size_t fn_off = tail_off - prologue_len;
    const uint8_t* p = text + fn_off;
    // 14-byte indirect absolute jump (FF 25 00 00 00 00 <abs64>), either NOP-padded to 19B
    // or unpadded 14B leaving pristine_sig[14..19) intact (e.g. far retour::RawDetour).
    if (prologue_len >= 19u
        && p[0] == 0xFFu && p[1] == 0x25u
        && p[2] == 0x00u && p[3] == 0x00u && p[4] == 0x00u && p[5] == 0x00u) {
        const bool trailing_nops =
            p[14] == 0x90u && p[15] == 0x90u && p[16] == 0x90u && p[17] == 0x90u && p[18] == 0x90u;
        const bool trailing_pristine =
            pristine_sig && pristine_len >= 19u
            && p[14] == pristine_sig[14] && p[15] == pristine_sig[15]
            && p[16] == pristine_sig[16] && p[17] == pristine_sig[17]
            && p[18] == pristine_sig[18];
        if (trailing_nops || trailing_pristine) {
            uint64_t ptr = 0u;
            for (int i = 0; i < 8; ++i)
                ptr |= static_cast<uint64_t>(p[6 + i]) << (i * 8);
            if (ptr != 0u) {
                res.kind = AobReadSiteKind::ChainedFf25;
                res.offset = fn_off;
                res.existing_target = ptr;
                return res;
            }
        }
    }
    // 5-byte relative jump (e.g. retour::RawDetour / MinHook).
    if (p[0] == 0xE9u) {
        uint32_t rel_u = 0u;
        for (int i = 0; i < 4; ++i)
            rel_u |= static_cast<uint32_t>(p[1 + i]) << (i * 8);
        res.kind = AobReadSiteKind::ChainedE9;
        res.offset = fn_off;
        res.existing_target = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(rel_u)));
        return res;
    }
    return res;
}

} // namespace dt_overlay
