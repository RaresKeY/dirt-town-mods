#pragma once
// Freestanding asynchronous asset staging, opt-in auto-spawn resolution, and
// 16-player canonical pointer / std::deque avatar lookup guards for Quartz QH-400.

#include <stddef.h>
#include <stdint.h>

#include "qh400_audio.h"
#include "qh400_render.h"

namespace qh_assets {

enum class AssetLoadState : uint32_t {
    Unloaded = 0u,
    Loading  = 1u,
    Staged   = 2u,
    Ready    = 3u,
    Failed   = 4u,
};

static constexpr uint32_t kWavAssetCount = 10u;
static constexpr size_t kMaxStagedAllocs = 16u;

static constexpr const char* kMeshRelPath = "assets\\qh400_mesh.qh4m";
static constexpr const char* kWavRelPaths[kWavAssetCount] = {
    "assets\\audio\\rotor_thump_ext.wav",
    "assets\\audio\\rotor_thump_cab.wav",
    "assets\\audio\\rotor_slap_ext.wav",
    "assets\\audio\\rotor_slap_cab.wav",
    "assets\\audio\\turbine_ext.wav",
    "assets\\audio\\turbine_cab.wav",
    "assets\\audio\\tail_rotor_ext.wav",
    "assets\\audio\\turbine_start.wav",
    "assets\\audio\\turbine_stop.wav",
    "assets\\audio\\skid_touchdown.wav",
};

using ReadFileFn = void* (*)(const char* path, size_t& out_size, void* ctx);
using FreeFileFn = void (*)(void* ptr, void* ctx);

inline void join_rel_path(char* dst, size_t cap, const char* dir, const char* rel) {
    if (!dst || cap == 0u) return;
    size_t n = 0u;
    if (dir) {
        while (dir[n] && n + 2u < cap) {
            dst[n] = dir[n];
            ++n;
        }
        if (n > 0u && dst[n - 1u] != '\\' && dst[n - 1u] != '/' && n + 2u < cap) {
            dst[n++] = '\\';
        }
    }
    if (rel) {
        size_t r = 0u;
        while (rel[r] && n + 1u < cap) {
            dst[n++] = rel[r++];
        }
    }
    dst[n] = '\0';
}

// Resolves opt-in standalone auto-spawn from TOML setting + optional DT_QH400_AUTO_SPAWN env override.
// Default is false (player spawns cleanly via Trailer DISPATCH, [F7] Summon, or save restore).
inline bool resolve_auto_spawn_flag(bool toml_auto_spawn, const char* env_value) {
    if (!env_value || env_value[0] == '\0') return toml_auto_spawn;
    const char* s = env_value;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '\0') return toml_auto_spawn;
    auto eq_ci = [](const char* a, const char* b) -> bool {
        size_t i = 0u;
        while (a[i] && b[i]) {
            char ca = a[i];
            char cb = b[i];
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
            if (ca != cb) return false;
            ++i;
        }
        while (a[i] == ' ' || a[i] == '\t') ++i;
        return a[i] == '\0' && b[i] == '\0';
    };
    if (eq_ci(s, "1") || eq_ci(s, "true") || eq_ci(s, "yes") || eq_ci(s, "on")) return true;
    if (eq_ci(s, "0") || eq_ci(s, "false") || eq_ci(s, "no") || eq_ci(s, "off")) return false;
    return toml_auto_spawn;
}

// Clear MeshCpuData in-place without constructing a ~3.4 KiB temporary on stack.
inline void clear_mesh_cpu_data(qh_gpu::MeshCpuData& m) {
    m.part_count = 0u;
    m.chunk_count = 0u;
    m.vertex_count = 0u;
    m.index_count = 0u;
    m.vertices = nullptr;
    m.indices = nullptr;
    m.raw_alloc = nullptr;
    m.raw_size = 0u;
    m.loaded = false;
}

inline void copy_mesh_cpu_data(qh_gpu::MeshCpuData& dst, const qh_gpu::MeshCpuData& src) {
    dst.part_count = src.part_count;
    dst.chunk_count = src.chunk_count;
    dst.vertex_count = src.vertex_count;
    dst.index_count = src.index_count;
    const uint32_t pc = (src.part_count <= qh_mesh::kMaxParts) ? src.part_count : qh_mesh::kMaxParts;
    for (uint32_t i = 0u; i < pc; ++i) dst.parts[i] = src.parts[i];
    const uint32_t cc = (src.chunk_count <= qh_mesh::kMaxChunks) ? src.chunk_count : qh_mesh::kMaxChunks;
    for (uint32_t i = 0u; i < cc; ++i) dst.chunks[i] = src.chunks[i];
    dst.vertices = src.vertices;
    dst.indices = src.indices;
    dst.raw_alloc = src.raw_alloc;
    dst.raw_size = src.raw_size;
    dst.loaded = src.loaded;
}

struct StagedHeliAssets {
    qh_gpu::MeshCpuData mesh{};
    qh_audio::WavClip wavs[kWavAssetCount]{};
    void* allocs[kMaxStagedAllocs]{};
    size_t alloc_count = 0u;
    uint32_t loaded_wavs = 0u;
    bool mesh_ok = false;

    void reset_in_place() {
        clear_mesh_cpu_data(mesh);
        for (uint32_t i = 0u; i < kWavAssetCount; ++i) wavs[i] = {};
        for (size_t i = 0u; i < kMaxStagedAllocs; ++i) allocs[i] = nullptr;
        alloc_count = 0u;
        loaded_wavs = 0u;
        mesh_ok = false;
    }

    bool track_alloc(void* ptr) {
        if (!ptr || alloc_count >= kMaxStagedAllocs) return false;
        allocs[alloc_count++] = ptr;
        return true;
    }

    void free_all(FreeFileFn free_fn, void* ctx) {
        if (free_fn) {
            for (size_t i = 0u; i < alloc_count; ++i) {
                if (allocs[i]) {
                    free_fn(allocs[i], ctx);
                    allocs[i] = nullptr;
                }
            }
        }
        alloc_count = 0u;
        clear_mesh_cpu_data(mesh);
        for (uint32_t i = 0u; i < kWavAssetCount; ++i) wavs[i] = {};
        loaded_wavs = 0u;
        mesh_ok = false;
    }
};

struct AsyncAssetLoader {
    uint32_t state = static_cast<uint32_t>(AssetLoadState::Unloaded);
    uint32_t cancel_flag = 0u;
    StagedHeliAssets staged{};

    AssetLoadState load_state() const {
        return static_cast<AssetLoadState>(__atomic_load_n(&state, __ATOMIC_ACQUIRE));
    }

    bool is_ready() const {
        return load_state() == AssetLoadState::Ready;
    }

    bool is_cancelled() const {
        return __atomic_load_n(&cancel_flag, __ATOMIC_ACQUIRE) != 0u;
    }

    void request_cancel() {
        __atomic_store_n(&cancel_flag, 1u, __ATOMIC_RELEASE);
    }

    // Main-thread transition Unloaded -> Loading before launching worker thread.
    bool begin_loading() {
        uint32_t expected = static_cast<uint32_t>(AssetLoadState::Unloaded);
        if (!__atomic_compare_exchange_n(
                &state, &expected, static_cast<uint32_t>(AssetLoadState::Loading),
                false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return false;
        }
        __atomic_store_n(&cancel_flag, 0u, __ATOMIC_RELEASE);
        staged.reset_in_place();
        return true;
    }

    // Worker-thread entry: reads & parses qh400_mesh.qh4m + 10 WAVs off disk into staged buffers.
    void worker_run(const char* mod_dir, ReadFileFn read_fn, FreeFileFn free_fn, void* io_ctx,
                    char* scratch_path, size_t scratch_cap) {
        if (!read_fn || !free_fn || !scratch_path || scratch_cap < 32u || is_cancelled()) {
            staged.free_all(free_fn, io_ctx);
            __atomic_store_n(&state, static_cast<uint32_t>(AssetLoadState::Failed), __ATOMIC_RELEASE);
            return;
        }

        // 1) Load & parse qh400_mesh.qh4m
        join_rel_path(scratch_path, scratch_cap, mod_dir, kMeshRelPath);
        size_t mesh_bytes = 0u;
        void* mesh_mem = read_fn(scratch_path, mesh_bytes, io_ctx);
        if (mesh_mem) {
            if (!is_cancelled() && staged.mesh.parse_buffer(mesh_mem, mesh_bytes) && staged.track_alloc(mesh_mem)) {
                staged.mesh_ok = true;
            } else {
                clear_mesh_cpu_data(staged.mesh);
                free_fn(mesh_mem, io_ctx);
            }
        }

        // 2) Load & parse the 10 stereo 48 kHz WAVs (checking cancellation between files)
        for (uint32_t i = 0u; i < kWavAssetCount; ++i) {
            if (is_cancelled()) break;
            join_rel_path(scratch_path, scratch_cap, mod_dir, kWavRelPaths[i]);
            size_t sz = 0u;
            void* mem = read_fn(scratch_path, sz, io_ctx);
            if (!mem) continue;
            if (!is_cancelled()
                && qh_audio::parse_pcm16_wav(static_cast<const uint8_t*>(mem), static_cast<uint32_t>(sz), staged.wavs[i])
                && staged.track_alloc(mem)) {
                ++staged.loaded_wavs;
            } else {
                staged.wavs[i] = {};
                free_fn(mem, io_ctx);
            }
        }

        if (is_cancelled() || (!staged.mesh_ok && staged.loaded_wavs == 0u)) {
            staged.free_all(free_fn, io_ctx);
            __atomic_store_n(&state, static_cast<uint32_t>(AssetLoadState::Failed), __ATOMIC_RELEASE);
            return;
        }

        __atomic_store_n(&state, static_cast<uint32_t>(AssetLoadState::Staged), __ATOMIC_RELEASE);
    }

    // Main-thread adoption: publishes staged mesh + WAVs into live renderer & mixer in O(1).
    bool adopt_on_main(qh_gpu::MeshCpuData& dst_mesh, qh_audio::HeliAudioMixer& dst_audio,
                       void** owned_allocs, size_t& owned_count, size_t owned_cap,
                       bool* out_mesh_ok = nullptr, uint32_t* out_wavs = nullptr) {
        if (load_state() != AssetLoadState::Staged) return false;

        if (staged.mesh_ok) {
            copy_mesh_cpu_data(dst_mesh, staged.mesh);
        }
        dst_audio.thump_ext.clip  = staged.wavs[0];
        dst_audio.thump_cab.clip  = staged.wavs[1];
        dst_audio.slap_ext.clip   = staged.wavs[2];
        dst_audio.slap_cab.clip   = staged.wavs[3];
        dst_audio.turb_ext.clip   = staged.wavs[4];
        dst_audio.turb_cab.clip   = staged.wavs[5];
        dst_audio.tail_ext.clip   = staged.wavs[6];
        dst_audio.start_shot.clip = staged.wavs[7];
        dst_audio.stop_shot.clip  = staged.wavs[8];
        dst_audio.touch_shot.clip = staged.wavs[9];
        dst_audio.sync_aux_clips();

        for (size_t i = 0u; i < staged.alloc_count; ++i) {
            if (staged.allocs[i] && owned_allocs && owned_count < owned_cap) {
                owned_allocs[owned_count++] = staged.allocs[i];
            }
            staged.allocs[i] = nullptr;
        }
        staged.alloc_count = 0u;

        if (out_mesh_ok) *out_mesh_ok = staged.mesh_ok;
        if (out_wavs) *out_wavs = staged.loaded_wavs;
        __atomic_store_n(&state, static_cast<uint32_t>(AssetLoadState::Ready), __ATOMIC_RELEASE);
        return true;
    }

    void release_staged(FreeFileFn free_fn, void* io_ctx) {
        staged.free_all(free_fn, io_ctx);
    }
};

// Canonical x86-64 user-mode pointer guards (blocks small garbage ints like 0x6 during 16p/world transitions).
inline bool is_canonical_user_ptr(const void* p) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= 0x10000ull && addr <= 0x00007FFFFFFFFFFFull;
}

inline bool is_aligned_user_ptr(const void* p, size_t align) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return is_canonical_user_ptr(p) && (align == 0u || (addr & (align - 1u)) == 0u);
}

struct AvatarLookupOffsets {
    uint32_t off_world_walker_pool;
    uint32_t off_world_slot_table;
    uint32_t off_world_first_walker;
    uint32_t off_world_local_slot;
    uint32_t walker_stride;
    bool vec_size_abi = false;
};

struct WalkerSlotMatch {
    void* walker = nullptr;
    uint32_t machine_idx = 0xFFFFFFFFu;
};

// Bounds-checked libstdc++ std::deque<Walker> + slot_table lookup for any player slot (8p and 16p).
inline WalkerSlotMatch safe_find_avatar_for_slot(const void* world, const AvatarLookupOffsets& off, int32_t target_slot) {
    WalkerSlotMatch none{};
    if (!is_aligned_user_ptr(world, 8u) || off.off_world_walker_pool == 0u || off.walker_stride < 64u) {
        return none;
    }
    if (target_slot < 0 || target_slot >= 64) {
        return none;
    }
    const auto* w = static_cast<const uint8_t*>(world);
    const auto* dq = *reinterpret_cast<const uint8_t* const*>(w + off.off_world_walker_pool);
    const auto* slot_beg = *reinterpret_cast<const int32_t* const*>(w + off.off_world_slot_table);
    const uintptr_t slot_second = *reinterpret_cast<const uintptr_t*>(w + off.off_world_slot_table + 8u);
    const size_t first_walker = *reinterpret_cast<const size_t*>(w + off.off_world_first_walker);

    if (!is_aligned_user_ptr(dq, 8u) || !is_aligned_user_ptr(slot_beg, 4u)) {
        return none;
    }
    size_t slot_count = 0u;
    if (off.vec_size_abi) {
        slot_count = static_cast<size_t>(slot_second);
    } else {
        const auto* slot_end = reinterpret_cast<const int32_t*>(slot_second);
        if (!is_aligned_user_ptr(slot_end, 4u) || slot_end <= slot_beg) {
            return none;
        }
        slot_count = static_cast<size_t>(slot_end - slot_beg);
    }
    if (slot_count == 0u || slot_count > 4096u || first_walker >= slot_count) {
        return none;
    }

    const auto* map_ptr = *reinterpret_cast<void* const* const*>(dq + 0x00u);
    const size_t map_size = *reinterpret_cast<const size_t*>(dq + 0x08u);
    const uintptr_t s_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x10u);
    const uintptr_t s_first = *reinterpret_cast<const uintptr_t*>(dq + 0x18u);
    const uintptr_t s_last  = *reinterpret_cast<const uintptr_t*>(dq + 0x20u);
    void* const* const s_node = *reinterpret_cast<void* const* const*>(dq + 0x28u);
    const uintptr_t f_cur   = *reinterpret_cast<const uintptr_t*>(dq + 0x30u);
    const uintptr_t f_first = *reinterpret_cast<const uintptr_t*>(dq + 0x38u);
    const uintptr_t f_last  = *reinterpret_cast<const uintptr_t*>(dq + 0x40u);
    void* const* const f_node = *reinterpret_cast<void* const* const*>(dq + 0x48u);

    if (!is_aligned_user_ptr(map_ptr, 8u) || map_size == 0u || map_size > 65536u) {
        return none;
    }
    if (!is_aligned_user_ptr(s_node, 8u) || !is_aligned_user_ptr(f_node, 8u)) {
        return none;
    }
    if (s_node < map_ptr || f_node < s_node || f_node >= map_ptr + map_size) {
        return none;
    }
    if (!is_canonical_user_ptr(reinterpret_cast<const void*>(s_first))
        || !is_canonical_user_ptr(reinterpret_cast<const void*>(s_cur))
        || !is_canonical_user_ptr(reinterpret_cast<const void*>(f_first))
        || !is_canonical_user_ptr(reinterpret_cast<const void*>(f_cur))) {
        return none;
    }
    if (s_cur < s_first || s_last < s_cur || f_cur < f_first || f_last < f_cur) {
        return none;
    }

    const size_t stride = off.walker_stride;
    const size_t buf_elems = (s_last > s_first) ? ((s_last - s_first) / stride) : 0u;
    if (buf_elems == 0u || buf_elems > 64u) {
        return none;
    }

    const size_t node_span = static_cast<size_t>(f_node - s_node);
    if (node_span > 512u) {
        return none;
    }
    if (node_span == 0u && f_cur <= s_cur) {
        return none;
    }
    const size_t count = (node_span == 0u)
        ? static_cast<size_t>((f_cur - s_cur) / stride)
        : (static_cast<size_t>(node_span - 1u) * buf_elems
           + static_cast<size_t>((f_cur - f_first) / stride)
           + static_cast<size_t>((s_last - s_cur) / stride));
    if (count == 0u || count > 512u) {
        return none;
    }

    const size_t max_scan = (first_walker + count <= slot_count) ? count : (slot_count - first_walker);
    const size_t start_off = static_cast<size_t>((s_cur - s_first) / stride);

    for (size_t i = 0u; i < max_scan; ++i) {
        if (slot_beg[first_walker + i] == target_slot) {
            const size_t elem_off = start_off + i;
            const size_t node_off = elem_off / buf_elems;
            const size_t in_node = elem_off % buf_elems;
            if (node_off > node_span) return none;
            uint8_t* base = static_cast<uint8_t*>(s_node[node_off]);
            if (!is_aligned_user_ptr(base, 8u)) return none;
            void* walker = base + in_node * stride;
            if (!is_aligned_user_ptr(walker, 8u)) return none;
            return {walker, static_cast<uint32_t>(first_walker + i)};
        }
    }
    return none;
}

inline void* safe_find_local_avatar(const void* world, const AvatarLookupOffsets& off) {
    if (!is_aligned_user_ptr(world, 8u)) return nullptr;
    const auto* w = static_cast<const uint8_t*>(world);
    const int32_t local_slot = *reinterpret_cast<const int32_t*>(w + off.off_world_local_slot);
    return safe_find_avatar_for_slot(world, off, local_slot).walker;
}

// Mirrors Dirt Town's canonical on-foot check (World::is_local_player_on_foot):
// true only when control_mode == 2 and machines[active_machine] is the local walker.
// Handles both legacy {begin, end, cap} and 27601761+ {data, size, cap} machine vectors.
inline bool is_world_player_on_foot_layout(
    const void* world,
    const void* avatar,
    uint32_t off_control_mode,
    uint32_t off_active_machine,
    uint32_t off_machines,
    bool vec_size_abi) {
    if (!is_aligned_user_ptr(world, 8u) || !is_aligned_user_ptr(avatar, 8u)) {
        return false;
    }
    const auto* w = static_cast<const uint8_t*>(world);
    const int32_t mode = *reinterpret_cast<const int32_t*>(w + off_control_mode);
    if (mode != 2) return false;
    const int32_t active_idx = *reinterpret_cast<const int32_t*>(w + off_active_machine);
    if (active_idx < 0 || active_idx >= 4096) return false;
    auto* const m_begin = *reinterpret_cast<void* const* const*>(w + off_machines);
    const uintptr_t m_second = *reinterpret_cast<const uintptr_t*>(w + off_machines + 8u);
    if (!is_aligned_user_ptr(m_begin, 8u)) {
        return false;
    }
    size_t count = 0u;
    if (vec_size_abi) {
        count = static_cast<size_t>(m_second);
    } else {
        auto* const m_end = reinterpret_cast<void* const*>(m_second);
        if (!is_aligned_user_ptr(m_end, 8u) || m_end <= m_begin) return false;
        count = static_cast<size_t>(m_end - m_begin);
    }
    if (count > 4096u || static_cast<size_t>(active_idx) >= count) return false;
    return m_begin[active_idx] == avatar;
}

} // namespace qh_assets
