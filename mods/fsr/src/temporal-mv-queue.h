#pragma once
/* Clean-room freestanding custom rigid motion-vector queue for "dt.temporal_mv" v1.
 *
 * Shared by dlss.dll / fsr.dll (rigid-draws.cpp) and host ASan+UBSan unit tests.
 * Zero CRT, zero Win32 headers, zero heap allocations.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_mv {

inline constexpr uint32_t kMaxCustomRigidDraws = 2048u;
inline constexpr uint32_t kCustomSlotCount = 4096u; // Power-of-two >= 2 * kMaxCustomRigidDraws
inline constexpr uint32_t kStrideStock28 = 28u;
inline constexpr uint32_t kStrideVertex32 = 32u;
inline constexpr double kMaxCustomJumpMetersSq = 64.0 * 64.0; // Reject >64m single-frame teleport smears

struct CustomRigidKey {
    void* vertex_buffer;
    void* index_buffer;
    uint32_t vertex_offset;
    uint32_t index_offset;
    uint32_t vertex_stride;
    uint32_t index_size;
    uint32_t index_count;
    uint32_t first_index;
    int32_t base_vertex;
    uint32_t owner_id;
    uint32_t part_id;

    bool operator==(const CustomRigidKey&) const = default;
};

struct CustomRigidRecord {
    CustomRigidKey key;
    float mvp[16];
    float model_basis[12];
    double anchor[3];
    uint8_t duplicate;
    uint8_t pad[7];
};

struct CustomRigidFrame {
    uint64_t sequence;
    void* renderer;
    void* depth;
    uint32_t width;
    uint32_t height;
    float jitter[2];
    float cam_origin[3];
    uint32_t count;
    uint16_t slots[kCustomSlotCount];
    CustomRigidRecord draws[kMaxCustomRigidDraws];
};

inline bool is_valid_custom_stride(uint32_t stride) {
    return stride == kStrideStock28 || stride == kStrideVertex32;
}

inline void normalize_custom_model_basis(float dst[12], const float src[12]) {
    bool all_zero = true;
    for (uint32_t i = 0u; i < 12u; ++i) {
        if (src[i] != 0.0f) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        for (uint32_t i = 0u; i < 12u; ++i)
            dst[i] = 0.0f;
        dst[0] = 1.0f;
        dst[5] = 1.0f;
        dst[10] = 1.0f;
        return;
    }
    for (uint32_t i = 0u; i < 12u; ++i)
        dst[i] = src[i];
}

inline uint32_t hash_custom_key(const CustomRigidKey& k) {
    uint64_t v = reinterpret_cast<uintptr_t>(k.vertex_buffer) >> 4;
    v = v * 37ull + (reinterpret_cast<uintptr_t>(k.index_buffer) >> 4);
    v = v * 37ull + k.vertex_offset;
    v = v * 37ull + k.index_offset;
    v = v * 37ull + k.vertex_stride;
    v = v * 37ull + k.index_size;
    v = v * 37ull + k.index_count;
    v = v * 37ull + k.first_index;
    v = v * 37ull + static_cast<uint32_t>(k.base_vertex);
    v = v * 37ull + k.owner_id;
    v = v * 37ull + k.part_id;
    return static_cast<uint32_t>(((v ^ (v >> 31)) * 0x9e3779b97f4a7c15ull) >> 32) & (kCustomSlotCount - 1u);
}

inline bool custom_floats_bit_equal(const float* a, const float* b, uint32_t count) {
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t ua = 0u, ub = 0u;
        __builtin_memcpy(&ua, &a[i], sizeof(ua));
        __builtin_memcpy(&ub, &b[i], sizeof(ub));
        if (ua != ub)
            return false;
    }
    return true;
}

inline bool custom_doubles_bit_equal(const double* a, const double* b, uint32_t count) {
    for (uint32_t i = 0u; i < count; ++i) {
        uint64_t ua = 0ull, ub = 0ull;
        __builtin_memcpy(&ua, &a[i], sizeof(ua));
        __builtin_memcpy(&ub, &b[i], sizeof(ub));
        if (ua != ub)
            return false;
    }
    return true;
}

// Computes squared anchor displacement compensated for camera-origin shift between frames:
//   - When callers pass anchor = camera world origin (used to build camera-relative MVP),
//     (curr_anchor - prev_anchor) - (curr_cam - prev_cam) cancels to ~0 across normal camera travel.
//   - When callers pass anchor = object world origin, the compensated delta equals object
//     displacement relative to the camera frame.
inline double anchor_camera_compensated_jump_sq(const double curr_anchor[3], const double prev_anchor[3],
                                                const float curr_cam[3], const float prev_cam[3]) {
    double dist_sq = 0.0;
    for (uint32_t i = 0u; i < 3u; ++i) {
        const double d_anchor = curr_anchor[i] - prev_anchor[i];
        const double d_cam = static_cast<double>(curr_cam[i]) - static_cast<double>(prev_cam[i]);
        const double rel = d_anchor - d_cam;
        dist_sq += rel * rel;
    }
    return dist_sq;
}

inline bool should_replay_custom_draw(const CustomRigidRecord& curr, const CustomRigidRecord& prev,
                                      const float curr_cam[3], const float prev_cam[3]) {
    if (curr.duplicate != 0u || prev.duplicate != 0u)
        return false;
    if (anchor_camera_compensated_jump_sq(curr.anchor, prev.anchor, curr_cam, prev_cam) > kMaxCustomJumpMetersSq)
        return false;
    // Skip only when both camera and object transforms/anchors are bit-identical (camera pass already wrote 0,0).
    if (custom_floats_bit_equal(curr.mvp, prev.mvp, 16u)
        && custom_floats_bit_equal(curr.model_basis, prev.model_basis, 12u)
        && custom_doubles_bit_equal(curr.anchor, prev.anchor, 3u)
        && custom_floats_bit_equal(curr_cam, prev_cam, 3u)) {
        return false;
    }
    return true;
}

struct CustomRigidQueue {
    uint32_t pending_count;
    uint32_t frame_index;
    uint32_t dropped_overflow;
    uint32_t pad;
    uint64_t submitted_total;
    uint64_t matched_total;
    uint64_t replayed_total;
    CustomRigidRecord pending[kMaxCustomRigidDraws];
    CustomRigidFrame frames[2];

    void reset() {
        pending_count = 0u;
        frame_index = 0u;
        frames[0].sequence = 0u;
        frames[0].count = 0u;
        frames[1].sequence = 0u;
        frames[1].count = 0u;
    }

    void discard_pending() {
        pending_count = 0u;
    }

    bool enqueue(void* vertex_buffer, void* index_buffer,
                 uint32_t vertex_offset, uint32_t index_offset,
                 uint32_t vertex_stride, uint32_t index_size,
                 uint32_t index_count, uint32_t first_index, int32_t base_vertex,
                 uint32_t owner_id, uint32_t part_id,
                 const float mvp[16], const float model_basis[12], const double anchor[3]) {
        if (!vertex_buffer || index_count == 0u || !is_valid_custom_stride(vertex_stride))
            return false;
        if (index_buffer != nullptr && index_size > 1u)
            return false;
        if (!mvp || !model_basis || !anchor)
            return false;
        if (pending_count >= kMaxCustomRigidDraws) {
            ++dropped_overflow;
            return false;
        }
        auto& dst = pending[pending_count++];
        dst.key = {
            vertex_buffer,
            index_buffer,
            vertex_offset,
            index_buffer ? index_offset : 0u,
            vertex_stride,
            index_buffer ? index_size : 0u,
            index_count,
            first_index,
            index_buffer ? base_vertex : 0,
            owner_id,
            part_id,
        };
        for (uint32_t i = 0u; i < 16u; ++i)
            dst.mvp[i] = mvp[i];
        normalize_custom_model_basis(dst.model_basis, model_basis);
        for (uint32_t i = 0u; i < 3u; ++i)
            dst.anchor[i] = anchor[i];
        dst.duplicate = 0u;
        ++submitted_total;
        return true;
    }

    static uint16_t* find_slot(CustomRigidFrame& frame, const CustomRigidKey& key) {
        uint32_t off = hash_custom_key(key);
        while (frame.slots[off] != 0u && !(frame.draws[frame.slots[off] - 1u].key == key))
            off = (off + 1u) & (kCustomSlotCount - 1u);
        return &frame.slots[off];
    }

    static const CustomRigidRecord* find_match(const CustomRigidFrame& prev, const CustomRigidKey& key,
                                               uint32_t hint_index) {
        if (hint_index < prev.count && prev.draws[hint_index].key == key)
            return &prev.draws[hint_index];
        uint32_t off = hash_custom_key(key);
        while (prev.slots[off] != 0u) {
            const auto& rec = prev.draws[prev.slots[off] - 1u];
            if (rec.key == key)
                return &rec;
            off = (off + 1u) & (kCustomSlotCount - 1u);
        }
        return nullptr;
    }

    void commit_pending(uint64_t sequence, void* renderer, void* depth,
                        uint32_t width, uint32_t height,
                        const float jitter[2], const float cam_origin[3]) {
        frame_index ^= 1u;
        auto& cur = frames[frame_index];
        cur.sequence = sequence;
        cur.renderer = renderer;
        cur.depth = depth;
        cur.width = width;
        cur.height = height;
        cur.jitter[0] = jitter ? jitter[0] : 0.0f;
        cur.jitter[1] = jitter ? jitter[1] : 0.0f;
        cur.cam_origin[0] = cam_origin ? cam_origin[0] : 0.0f;
        cur.cam_origin[1] = cam_origin ? cam_origin[1] : 0.0f;
        cur.cam_origin[2] = cam_origin ? cam_origin[2] : 0.0f;
        cur.count = 0u;
        for (uint32_t s = 0u; s < kCustomSlotCount; ++s)
            cur.slots[s] = 0u;

        for (uint32_t i = 0u; i < pending_count; ++i) {
            const auto& src = pending[i];
            uint16_t& slot = *find_slot(cur, src.key);
            if (slot != 0u) {
                cur.draws[slot - 1u].duplicate = 1u;
            } else if (cur.count < kMaxCustomRigidDraws) {
                cur.draws[cur.count++] = src;
                slot = static_cast<uint16_t>(cur.count);
            }
        }
        pending_count = 0u;
    }

    const CustomRigidFrame& current_frame() const { return frames[frame_index]; }
    const CustomRigidFrame& previous_frame() const { return frames[frame_index ^ 1u]; }
};

} // namespace dt_mv
