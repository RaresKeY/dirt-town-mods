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
constexpr size_t kMaxOverlayRoots = 64;
constexpr size_t kMaxFiles = 2048;
constexpr size_t kMaxPatches = 512;
constexpr size_t kMaxDirs = 512;
constexpr size_t kMaxDirChildren = 1024;
constexpr size_t kHashSlots = 4096;    // Power of 2 >= 2 * kMaxFiles
constexpr size_t kDirHashSlots = 1024; // Power of 2 >= 2 * kMaxDirs
constexpr size_t kEmptySlot = 0xFFFFFFFFu;
constexpr size_t kMaxTomlOps = 256;
constexpr size_t kMaxTomlAppends = 64;
constexpr size_t kMaxSiteEdits = 256;
constexpr size_t kMaxSiteEditFind = 512;
constexpr size_t kMaxSiteEditBody = 1536;
constexpr size_t kPatternNotFound = ~size_t{0};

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
    uint64_t read_hits;
    uint64_t read_misses;
    uint64_t toml_merges;
    uint64_t site_edits_applied;

    void reset() {
        file_count = 0;
        patch_count = 0;
        site_edit_count = 0;
        dir_count = 0;
        dir_child_count = 0;
        disk_root_count = 0;
        read_hits = 0;
        read_misses = 0;
        toml_merges = 0;
        site_edits_applied = 0;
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

    HashSlot* find_or_insert_path_slot(const char* norm_path, size_t len) {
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

    uint32_t get_or_create_dir(const char* norm_dir, size_t len) {
        if (len >= kMaxPackPath)
            return kEmptySlot;
        const uint64_t h = fnv1a_64(norm_dir, len);
        uint32_t idx = static_cast<uint32_t>(h & (kDirHashSlots - 1u));
        for (size_t probe = 0; probe < kDirHashSlots; ++probe) {
            DirHashSlot& s = dir_slots[idx];
            if (s.hash == 0) {
                if (dir_count >= kMaxDirs)
                    return kEmptySlot;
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
        return kEmptySlot;
    }

    void add_dir_child(uint32_t dir_idx, const char* child_name, size_t child_len) {
        if (dir_idx >= dir_count || child_len == 0 || child_len >= kMaxChildName)
            return;
        uint32_t cur = dirs[dir_idx].first_child;
        while (cur != kEmptySlot) {
            if (dir_children[cur].name_len == child_len
                && mem_eq(dir_children[cur].name, child_name, child_len))
                return;
            cur = dir_children[cur].next;
        }
        if (dir_child_count >= kMaxDirChildren)
            return;
        const uint32_t ni = dir_child_count++;
        str_copy_n(dir_children[ni].name, sizeof(dir_children[ni].name), child_name, child_len);
        dir_children[ni].name_len = static_cast<uint16_t>(child_len);
        dir_children[ni].next = dirs[dir_idx].first_child;
        dirs[dir_idx].first_child = ni;
    }

    void register_parent_dirs(const char* norm_path, size_t len) {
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

    bool register_disk_file(const char* raw_pack_path, const char* disk_path, int32_t priority) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (!disk_path || !disk_path[0] || str_len(disk_path) >= kMaxDiskPath)
            return false;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot)
            return false;
        if (slot->file_index != kEmptySlot) {
            FileOverrideEntry& cur = files[slot->file_index];
            if (priority < cur.priority)
                return true; // Existing higher-priority override wins.
            cur.kind = SourceKind::DiskFile;
            cur.priority = priority;
            str_copy(cur.disk_path, sizeof(cur.disk_path), disk_path);
            cur.mem_data = nullptr;
            cur.mem_size = 0;
            return true;
        }
        if (file_count >= kMaxFiles)
            return false;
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
        return true;
    }

    bool register_memory_file(const char* raw_pack_path, const uint8_t* mem_data, size_t mem_size, int32_t priority) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (!mem_data && mem_size > 0)
            return false;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot)
            return false;
        if (slot->file_index != kEmptySlot) {
            FileOverrideEntry& cur = files[slot->file_index];
            if (priority < cur.priority)
                return true;
            cur.kind = SourceKind::MemoryBuffer;
            cur.priority = priority;
            cur.disk_path[0] = '\0';
            cur.mem_data = mem_data;
            cur.mem_size = mem_size;
            return true;
        }
        if (file_count >= kMaxFiles)
            return false;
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
        return true;
    }

    bool register_disk_toml_patch(
        const char* raw_pack_path,
        const char* disk_path,
        int32_t priority,
        bool allow_as_base = false
    ) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (!disk_path || !disk_path[0] || str_len(disk_path) >= kMaxDiskPath || patch_count >= kMaxPatches)
            return false;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot)
            return false;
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

    bool register_memory_toml_patch(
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
        if (!mem_data || mem_size == 0 || patch_count >= kMaxPatches)
            return false;
        HashSlot* slot = find_or_insert_path_slot(norm, nlen);
        if (!slot)
            return false;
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

    bool register_site_edit(
        const char* raw_pack_path,
        const char* find_text, size_t find_len,
        const char* replace_text, size_t replace_len, bool has_replace,
        const char* append_text, size_t append_len
    ) {
        char norm[kMaxPackPath];
        size_t nlen = 0;
        if (!normalize_pack_path(raw_pack_path, str_len(raw_pack_path), norm, sizeof(norm), &nlen))
            return false;
        if (site_edit_count >= kMaxSiteEdits)
            return false;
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
        if (!slot)
            return false;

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
     * order so higher-priority patches overwrite lower-priority keys cleanly. */
    size_t collect_patches_ordered(const char* norm_path, size_t len, uint32_t* out_indices, size_t cap) const {
        size_t n = 0;
        for (uint32_t i = 0; i < patch_count && n < cap; ++i) {
            if (patches[i].pack_path_len == len && mem_eq(patches[i].pack_path, norm_path, len))
                out_indices[n++] = i;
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
    size_t collect_site_edits_ordered(const char* norm_path, size_t len, uint32_t* out_indices, size_t cap) const {
        size_t n = 0;
        for (uint32_t i = 0; i < site_edit_count && n < cap; ++i) {
            if (site_edits[i].pack_path_len == len && mem_eq(site_edits[i].pack_path, norm_path, len))
                out_indices[n++] = i;
        }
        return n;
    }
};

// ============================================================================
// Deterministic, Comment-Preserving Key-Level TOML Merger
// ============================================================================

struct TomlKeyOp {
    const char* section;
    size_t section_len;
    const char* key;
    size_t key_len;
    const char* line;
    size_t line_len;
    bool applied;
};

struct TomlAppendBlock {
    const char* data;
    size_t len;
};

inline bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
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

inline bool parse_toml_section_header(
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

inline bool parse_toml_key_lhs(const char* line, size_t len, const char*& out_key, size_t& out_len) {
    size_t s = 0;
    size_t e = strip_toml_comment(line, len);
    while (s < e && is_ws(line[s])) ++s;
    if (s >= e || line[s] == '[')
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
    return true;
}

inline bool buf_append(char* out, size_t cap, size_t& pos, const char* src, size_t len) {
    if (pos + len > cap)
        return false;
    for (size_t i = 0; i < len; ++i)
        out[pos + i] = src[i];
    pos += len;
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
};

/* Apply a key-level TOML patch onto `base` into `out[0..out_cap)`.
 *  - Replaces matching `[section]` + `key = ...` lines in place
 *  - Inserts new keys for existing `[section]` blocks right before the next header
 *  - Appends brand new `[section]` blocks and all `[[array_table]]` blocks cleanly at EOF.
 * Caller passes a `TomlMergeScratch` (heap/static) so Win64 freestanding stack frames stay << 4 KiB. */
inline bool merge_toml_text(
    const char* base, size_t base_len,
    const char* patch, size_t patch_len,
    char* out, size_t out_cap,
    size_t& out_len,
    TomlMergeScratch* scratch
) {
    out_len = 0;
    if (!out || out_cap == 0 || !scratch)
        return false;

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

    TomlKeyOp* ops = scratch->ops;
    size_t op_count = 0;
    TomlAppendBlock* appends = scratch->appends;
    size_t append_count = 0;

    // 1. Parse patch into key-override operations + [[array_table]] append blocks.
    const char* cur_sec = "";
    size_t cur_sec_len = 0;
    bool in_array_block = false;
    size_t array_block_start = 0;
    size_t ppos = 0;
    while (ppos < patch_len) {
        const size_t line_start = ppos;
        size_t eol = ppos;
        while (eol < patch_len && patch[eol] != '\n')
            ++eol;
        size_t raw_len = eol - line_start;
        if (raw_len > 0 && patch[line_start + raw_len - 1] == '\r')
            --raw_len;
        ppos = (eol < patch_len) ? (eol + 1) : eol;

        const char* sec_name = nullptr;
        size_t sec_len = 0;
        bool is_arr = false;
        if (parse_toml_section_header(patch + line_start, raw_len, sec_name, sec_len, is_arr)) {
            if (in_array_block && append_count < kMaxTomlAppends) {
                appends[append_count++] = {patch + array_block_start, line_start - array_block_start};
            }
            if (is_arr) {
                in_array_block = true;
                array_block_start = line_start;
            } else {
                in_array_block = false;
                cur_sec = sec_name;
                cur_sec_len = sec_len;
            }
            continue;
        }
        if (in_array_block)
            continue;

        const char* key_ptr = nullptr;
        size_t key_len = 0;
        if (parse_toml_key_lhs(patch + line_start, raw_len, key_ptr, key_len)) {
            // Trim leading/trailing spaces around patch assignment line.
            size_t ls = 0;
            size_t le = raw_len;
            while (ls < le && is_ws(patch[line_start + ls])) ++ls;
            while (le > ls && is_ws(patch[line_start + le - 1])) --le;
            // Deduplicate if same section+key appears twice in the same patch (last wins).
            bool replaced = false;
            for (size_t i = 0; i < op_count; ++i) {
                if (ops[i].section_len == cur_sec_len && ops[i].key_len == key_len
                    && mem_eq(ops[i].section, cur_sec, cur_sec_len)
                    && mem_eq(ops[i].key, key_ptr, key_len)) {
                    ops[i].line = patch + line_start + ls;
                    ops[i].line_len = le - ls;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                if (op_count >= kMaxTomlOps)
                    return false;
                ops[op_count++] = {cur_sec, cur_sec_len, key_ptr, key_len, patch + line_start + ls, le - ls, false};
            }
        }
    }
    if (in_array_block && append_count < kMaxTomlAppends) {
        appends[append_count++] = {patch + array_block_start, patch_len - array_block_start};
    }

    // 2. Stream base TOML line-by-line, replacing matching keys and inserting new keys at section end.
    auto flush_section_additions = [&](const char* sec, size_t slen, size_t& wpos) -> bool {
        for (size_t i = 0; i < op_count; ++i) {
            if (!ops[i].applied && ops[i].section_len == slen && mem_eq(ops[i].section, sec, slen)) {
                if (!buf_append(out, out_cap, wpos, ops[i].line, ops[i].line_len)
                    || !buf_append_char(out, out_cap, wpos, '\n'))
                    return false;
                ops[i].applied = true;
            }
        }
        return true;
    };

    size_t wpos = 0;
    const char* bsec = "";
    size_t bsec_len = 0;
    bool base_in_array = false;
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
        bpos = had_nl ? (eol + 1) : eol;

        const char* sec_name = nullptr;
        size_t sec_len = 0;
        bool is_arr = false;
        if (parse_toml_section_header(base + line_start, raw_len, sec_name, sec_len, is_arr)) {
            if (!base_in_array) {
                if (!flush_section_additions(bsec, bsec_len, wpos))
                    return false;
            }
            if (!buf_append(out, out_cap, wpos, base + line_start, raw_len)
                || !buf_append_char(out, out_cap, wpos, '\n'))
                return false;
            base_in_array = is_arr;
            if (!is_arr) {
                bsec = sec_name;
                bsec_len = sec_len;
            }
            continue;
        }

        if (!base_in_array) {
            const char* key_ptr = nullptr;
            size_t key_len = 0;
            if (parse_toml_key_lhs(base + line_start, raw_len, key_ptr, key_len)) {
                bool replaced = false;
                for (size_t i = 0; i < op_count; ++i) {
                    if (ops[i].section_len == bsec_len && ops[i].key_len == key_len
                        && mem_eq(ops[i].section, bsec, bsec_len)
                        && mem_eq(ops[i].key, key_ptr, key_len)) {
                        if (!buf_append(out, out_cap, wpos, ops[i].line, ops[i].line_len)
                            || !buf_append_char(out, out_cap, wpos, '\n'))
                            return false;
                        ops[i].applied = true;
                        replaced = true;
                        break;
                    }
                }
                if (replaced)
                    continue;
            }
        }

        if (!buf_append(out, out_cap, wpos, base + line_start, raw_len))
            return false;
        if (had_nl || bpos < base_len) {
            if (!buf_append_char(out, out_cap, wpos, '\n'))
                return false;
        }
    }

    if (wpos > 0 && out[wpos - 1] != '\n') {
        if (!buf_append_char(out, out_cap, wpos, '\n'))
            return false;
    }

    // Flush additions for the final base section.
    if (!base_in_array) {
        if (!flush_section_additions(bsec, bsec_len, wpos))
            return false;
    }

    // 3. Emit any brand-new [sections] that did not exist in `base`.
    for (size_t i = 0; i < op_count; ++i) {
        if (ops[i].applied)
            continue;
        const char* sec = ops[i].section;
        const size_t slen = ops[i].section_len;
        if (slen > 0) {
            if (wpos > 0 && out[wpos - 1] != '\n') {
                if (!buf_append_char(out, out_cap, wpos, '\n'))
                    return false;
            }
            if (!buf_append_char(out, out_cap, wpos, '\n')
                || !buf_append_char(out, out_cap, wpos, '[')
                || !buf_append(out, out_cap, wpos, sec, slen)
                || !buf_append(out, out_cap, wpos, "]\n", 2))
                return false;
        }
        if (!flush_section_additions(sec, slen, wpos))
            return false;
    }

    // 4. Emit appended [[array_table]] blocks verbatim.
    for (size_t i = 0; i < append_count; ++i) {
        if (wpos > 0 && out[wpos - 1] != '\n') {
            if (!buf_append_char(out, out_cap, wpos, '\n'))
                return false;
        }
        if (!buf_append_char(out, out_cap, wpos, '\n')
            || !buf_append(out, out_cap, wpos, appends[i].data, appends[i].len))
            return false;
        if (wpos > 0 && out[wpos - 1] != '\n') {
            if (!buf_append_char(out, out_cap, wpos, '\n'))
                return false;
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
inline size_t parse_order_toml(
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
inline size_t parse_site_edits_toml(const char* text, size_t len, OverlayIndex& index) {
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
inline bool apply_site_edit(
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

inline bool gcc_string_assign(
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
    GameOpDeleteFn op_delete
) {
    if (!vec || !name || !op_new || !op_delete)
        return false;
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

} // namespace dt_overlay
