#pragma once
/* Dirt Town Vehicle Framework — Hardened 8p/16p Avatar & Pointer Safety (vf_avatar_safety.h)
 *
 * Pure freestanding C++20 header shared between vehicle_framework.dll and host ASan+UBSan tests.
 * Validates EVERY pointer, vector range, and libstdc++ std::deque<Walker> node/map invariant
 * BEFORE dereferencing so neither 8-player stock nor 16-player multiplayer-optimizations
 * (nor partially-initialized/tearing-down World states) can ever fault or stack-overflow.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_vf {

inline bool is_canonical_user_ptr(uintptr_t p) {
    // Reject NULL, small integer indices (e.g. first_walker == 6), kernel/sign-extended pointers,
    // and sentinel values outside Win64 canonical user-mode virtual address space.
    return p >= 0x10000ull && p <= 0x00007FFFFFFFFFFFull;
}

inline bool is_aligned_user_ptr(uintptr_t p, uintptr_t align = 8u) {
    return is_canonical_user_ptr(p) && ((p & (align - 1u)) == 0u);
}

inline bool is_aligned_user_ptr(const void* p, uintptr_t align = 8u) {
    return is_aligned_user_ptr(reinterpret_cast<uintptr_t>(p), align);
}

struct AvatarLookupOffsets {
    uint32_t off_world_walker_pool;
    uint32_t off_world_slot_table;
    uint32_t off_world_first_walker;
    uint32_t off_world_local_slot;
    uint32_t walker_stride;
    bool vec_size_abi = false;
};

/* Hardened lookup of any player slot's Walker* (0..63) in World's libstdc++ std::deque<Walker>
 * + slot_table. Safe under both stock 8-player and multiplayer-optimizations 16-player tables.
 * Checks canonical user-space pointers BEFORE every dereference, bounds first_walker + i against
 * slot_table's vector range ({begin, end, cap} or {data, size, cap} when vec_size_abi is set),
 * and bounds deque node indexing against [_M_map, _M_map + _M_map_size). Optionally writes the
 * matching World::machines index (first_walker + i) to out_machine_idx (-1 on miss). */
inline void* safe_find_avatar_for_slot(const void* world, const AvatarLookupOffsets& off,
                                       int32_t target_slot, int32_t* out_machine_idx = nullptr) {
    if (out_machine_idx) *out_machine_idx = -1;
    if (!is_aligned_user_ptr(world) || off.off_world_walker_pool == 0u
        || off.off_world_slot_table == 0u || off.walker_stride == 0u) {
        return nullptr;
    }
    if (target_slot < 0 || target_slot >= 64) {
        return nullptr;
    }

    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t dq_addr = *reinterpret_cast<const uintptr_t*>(w + off.off_world_walker_pool);
    const uintptr_t slot_beg = *reinterpret_cast<const uintptr_t*>(w + off.off_world_slot_table);
    const uintptr_t slot_second = *reinterpret_cast<const uintptr_t*>(w + off.off_world_slot_table + 8u);
    const size_t first_walker = *reinterpret_cast<const size_t*>(w + off.off_world_first_walker);

    // Validate all root pointers & indices BEFORE dereferencing dq or slot_table.
    if (!is_aligned_user_ptr(dq_addr) || !is_aligned_user_ptr(slot_beg, 4u)) {
        return nullptr;
    }
    size_t slot_count = 0u;
    if (off.vec_size_abi) {
        if (slot_second == 0u || slot_second > 4096u) {
            return nullptr;
        }
        slot_count = static_cast<size_t>(slot_second);
    } else {
        if (!is_aligned_user_ptr(slot_second, 4u) || slot_second <= slot_beg) {
            return nullptr;
        }
        const size_t slot_bytes = static_cast<size_t>(slot_second - slot_beg);
        slot_count = slot_bytes / sizeof(int32_t);
    }
    if (slot_count == 0u || slot_count > 4096u || first_walker >= slot_count) {
        return nullptr;
    }

    // Read libstdc++ std::deque<Walker> header:
    //   +0x00 _M_map (T**), +0x08 _M_map_size (size_t),
    //   +0x10 _M_start.{_M_cur, _M_first, _M_last, _M_node},
    //   +0x30 _M_finish.{_M_cur, _M_first, _M_last, _M_node}.
    const auto* dq = reinterpret_cast<const uint8_t*>(dq_addr);
    const uintptr_t map_addr = *reinterpret_cast<const uintptr_t*>(dq + 0x00u);
    const size_t map_size    = *reinterpret_cast<const size_t*>(dq + 0x08u);
    const uintptr_t s_cur    = *reinterpret_cast<const uintptr_t*>(dq + 0x10u);
    const uintptr_t s_first  = *reinterpret_cast<const uintptr_t*>(dq + 0x18u);
    const uintptr_t s_last   = *reinterpret_cast<const uintptr_t*>(dq + 0x20u);
    const uintptr_t s_node_a = *reinterpret_cast<const uintptr_t*>(dq + 0x28u);
    const uintptr_t f_cur    = *reinterpret_cast<const uintptr_t*>(dq + 0x30u);
    const uintptr_t f_first  = *reinterpret_cast<const uintptr_t*>(dq + 0x38u);
    const uintptr_t f_node_a = *reinterpret_cast<const uintptr_t*>(dq + 0x48u);

    if (!is_aligned_user_ptr(map_addr) || map_size == 0u || map_size > 4096u) {
        return nullptr;
    }
    if (!is_aligned_user_ptr(s_node_a) || !is_aligned_user_ptr(f_node_a) || f_node_a < s_node_a) {
        return nullptr;
    }
    const uintptr_t map_end_a = map_addr + map_size * sizeof(void*);
    if (map_end_a < map_addr || s_node_a < map_addr || f_node_a >= map_end_a) {
        return nullptr;
    }
    if (!is_canonical_user_ptr(s_cur) || !is_canonical_user_ptr(s_first) || !is_canonical_user_ptr(s_last)
        || s_cur < s_first || s_last < s_cur) {
        return nullptr;
    }
    if (!is_canonical_user_ptr(f_cur) || !is_canonical_user_ptr(f_first) || f_cur < f_first) {
        return nullptr;
    }

    const size_t stride = off.walker_stride;
    const size_t buf_elems = (s_last > s_first) ? static_cast<size_t>((s_last - s_first) / stride) : 0u;
    if (buf_elems == 0u || buf_elems > 512u) {
        return nullptr;
    }
    const size_t node_span = static_cast<size_t>((f_node_a - s_node_a) / sizeof(void*));
    if (node_span > 512u) {
        return nullptr;
    }

    size_t count = 0u;
    if (node_span == 0u) {
        if (f_cur <= s_cur) return nullptr;
        count = static_cast<size_t>((f_cur - s_cur) / stride);
    } else {
        const size_t head_elems = static_cast<size_t>((s_last - s_cur) / stride);
        const size_t tail_elems = static_cast<size_t>((f_cur - f_first) / stride);
        count = (node_span - 1u) * buf_elems + head_elems + tail_elems;
    }
    if (count == 0u || count > 512u) {
        return nullptr;
    }

    const size_t slot_avail = slot_count - first_walker;
    const size_t check_count = (count < slot_avail) ? count : slot_avail;
    const size_t start_elem = static_cast<size_t>((s_cur - s_first) / stride);
    const auto* slot_table = reinterpret_cast<const int32_t*>(slot_beg);
    auto* const* s_node = reinterpret_cast<void* const*>(s_node_a);

    for (size_t i = 0u; i < check_count; ++i) {
        if (slot_table[first_walker + i] == target_slot) {
            const size_t total_off = start_elem + i;
            const size_t node_off = total_off / buf_elems;
            const size_t elem_off = total_off % buf_elems;
            if (node_off > node_span) return nullptr;
            if (s_node_a + node_off * sizeof(void*) >= map_end_a) return nullptr;
            const uintptr_t node_buf = (node_off == 0u)
                ? s_first
                : reinterpret_cast<uintptr_t>(s_node[node_off]);
            if (!is_canonical_user_ptr(node_buf)) return nullptr;
            const uintptr_t walker_addr = node_buf + elem_off * stride;
            if (!is_canonical_user_ptr(walker_addr)) return nullptr;
            if (out_machine_idx) *out_machine_idx = static_cast<int32_t>(first_walker + i);
            return reinterpret_cast<void*>(walker_addr);
        }
    }
    return nullptr;
}

/* Hardened lookup of local player's Walker* (implemented via safe_find_avatar_for_slot). */
inline void* safe_find_local_avatar(const void* world, const AvatarLookupOffsets& off) {
    if (!is_aligned_user_ptr(world) || off.off_world_walker_pool == 0u
        || off.off_world_slot_table == 0u || off.walker_stride == 0u) {
        return nullptr;
    }
    const auto* w = static_cast<const uint8_t*>(world);
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(w + off.off_world_local_slot);
    return safe_find_avatar_for_slot(world, off, local_slot, nullptr);
}

} // namespace dt_vf
