#pragma once
/* Dirt Town Asset & TOML Overlay — Freestanding Core Logic (overlay_core.h)
 *
 * Pure, zero-CRT, Win32-independent logic shared between plugin_main.cpp (asset_overlay.dll)
 * and native ASan+UBSan unit tests + microbenchmarks (tests/test_asset_overlay.cpp):
 *   - Safe data.pack relative path normalization (rejects traversal / absolute paths)
 *   - O(1) open-addressed FNV-1a file, TOML-patch, and virtual-directory index
 *   - Deterministic, comment-preserving key-level TOML merger + [[array_table]] appender
 *   - GCC/MinGW libstdc++ SSO std::string & std::vector<std::string> ABI helpers
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_overlay {

constexpr size_t kMaxPackPath = 192;
constexpr size_t kMaxDiskPath = 512;
constexpr size_t kMaxChildName = 96;
constexpr size_t kMaxFiles = 1024;
constexpr size_t kMaxPatches = 256;
constexpr size_t kMaxDirs = 256;
constexpr size_t kMaxDirChildren = 512;
constexpr size_t kHashSlots = 2048; // Power of 2 >= 2 * kMaxFiles
constexpr size_t kDirHashSlots = 512;
constexpr size_t kEmptySlot = 0xFFFFFFFFu;
constexpr size_t kMaxTomlOps = 128;

inline size_t str_len(const char* s) {
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

inline void str_copy(char* dst, size_t cap, const char* src) {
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

inline void str_copy_n(char* dst, size_t cap, const char* src, size_t n) {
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
inline bool normalize_pack_path(const char* src, size_t src_len, char* out, size_t cap, size_t* out_len = nullptr) {
    if (!src || !out || cap < 2)
        return false;
    size_t pos = 0;
    size_t i = 0;
    // Skip leading whitespace/slashes/"./"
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
// O(1) Open-Addressed File, Patch, and Virtual Directory Index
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
    int32_t priority;
    uint32_t sequence;            // Stable tie-break for equal priorities
    char disk_path[kMaxDiskPath];
    const char* mem_data;
    size_t mem_size;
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
    uint32_t file_index;          // kEmptySlot if only TOML patch exists for this path
    uint32_t patch_count;         // Number of TomlPatchEntry records targeting this path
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

    void reset() {
        file_count = 0;
        patch_count = 0;
        dir_count = 0;
        dir_child_count = 0;
        disk_root_count = 0;
        read_hits = 0;
        read_misses = 0;
        toml_merges = 0;
        for (size_t i = 0; i < kHashSlots; ++i) {
            file_slots[i].hash = 0;
            file_slots[i].file_index = kEmptySlot;
            file_slots[i].patch_count = 0;
        }
        for (size_t i = 0; i < kDirHashSlots; ++i) {
            dir_slots[i].hash = 0;
            dir_slots[i].dir_index = kEmptySlot;
        }
    }

    const HashSlot* find_path_slot(const char* norm_path, size_t len) const {
        if (file_count == 0 && patch_count == 0)
            return nullptr;
        const uint64_t h = fnv1a_64(norm_path, len);
        uint32_t idx = static_cast<uint32_t>(h & (kHashSlots - 1u));
        for (size_t probe = 0; probe < kHashSlots; ++probe) {
            const HashSlot& s = file_slots[idx];
            if (s.hash == 0)
                return nullptr;
            if (s.hash == h) {
                if (s.file_index != kEmptySlot) {
                    const auto& f = files[s.file_index];
                    if (f.pack_path_len == len && mem_eq(f.pack_path, norm_path, len))
                        return &s;
                } else {
                    // Patch-only slot: confirm via patch table
                    for (uint32_t p = 0; p < patch_count; ++p) {
                        if (patches[p].pack_path_len == len && mem_eq(patches[p].pack_path, norm_path, len))
                            return &s;
                    }
                }
            }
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
                return &s;
            }
            if (s.hash == h) {
                if (s.file_index != kEmptySlot) {
                    const auto& f = files[s.file_index];
                    if (f.pack_path_len == len && mem_eq(f.pack_path, norm_path, len))
                        return &s;
                } else {
                    for (uint32_t p = 0; p < patch_count; ++p) {
                        if (patches[p].pack_path_len == len && mem_eq(patches[p].pack_path, norm_path, len))
                            return &s;
                    }
                }
            }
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

    bool register_disk_toml_patch(const char* raw_pack_path, const char* disk_path, int32_t priority) {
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
        p.priority = priority;
        p.sequence = patch_count;
        str_copy(p.disk_path, sizeof(p.disk_path), disk_path);
        p.mem_data = nullptr;
        p.mem_size = 0;
        ++patch_count;
        ++slot->patch_count;
        return true;
    }

    bool register_memory_toml_patch(const char* raw_pack_path, const char* mem_data, size_t mem_size, int32_t priority) {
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
        p.priority = priority;
        p.sequence = patch_count;
        p.disk_path[0] = '\0';
        p.mem_data = mem_data;
        p.mem_size = mem_size;
        ++patch_count;
        ++slot->patch_count;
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
    TomlAppendBlock appends[32];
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
            if (in_array_block && append_count < 32) {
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
    if (in_array_block && append_count < 32) {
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
