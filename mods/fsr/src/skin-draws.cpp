#include "skin-draws.h"

namespace {

constexpr unsigned max_skin_draws = 160;
constexpr unsigned skin_hash_slots = 512;
constexpr unsigned skin_hash_mask = skin_hash_slots - 1;
constexpr unsigned draw_record_bytes = 0x120;
constexpr unsigned skin_pipeline_offsets[]{0xcb8, 0xd50, 0xce0, 0xce8};

struct AvatarDraw {
    uint64_t actor, record, palette;
    const void* rig;
};
static_assert(sizeof(AvatarDraw) == 32);

struct SkinKey {
    void* vertex;
    void* index;
    const void* rig;
    uint64_t actor;
    uint32_t mesh, vertex_offset, index_offset, index_size;
    uint32_t count, first;
    int32_t base_vertex;

    bool operator==(const SkinKey&) const = default;
};
struct SkinDraw {
    SkinKey key;
    float mvp[16], model_basis[12], bones[skin_palette_floats];
    double anchor[3];
    bool duplicate;
};
struct SkinFrame {
    uint64_t sequence;
    uint32_t count;
    uint16_t slots[skin_hash_slots]; // 1-based draw index, 0 = empty
    SkinDraw draws[max_skin_draws];
};
struct SkinHistory {
    SkinFrame frames[2];
    const void* scene;
    void* command;
    void* pipelines[sizeof(skin_pipeline_offsets) / sizeof(unsigned)];
    const unsigned char* record;
    const float* transform;
    const float* palette;
    void* pipeline_device;
    void* replay_pipeline;
    unsigned current;
};
static_assert(sizeof(SkinHistory) <= 1792 * 1024);

struct SkinStats {
    uint64_t sequence;
    uint32_t draws, matches, replayed, ambiguous, overflow, skin_only;
};
static_assert(sizeof(SkinStats) == 32);

extern "C" {
extern uint32_t dt_off_renderer_tail;
extern uint32_t dt_off_world_draws;
extern uint32_t dt_off_world_skin_draws;
}

const AvatarDraw* avatar_for_record(const void* scene, const unsigned char* draw) {
    const auto* state = static_cast<const unsigned char*>(scene);
    const auto record = reinterpret_cast<uintptr_t>(draw);
    const auto base = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_draws);
    const auto end = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_draws + 8u);
    if (!base || record < base || record >= end || (record - base) % draw_record_bytes)
        return nullptr;
    const auto index = (record - base) / draw_record_bytes;
    const auto palette = *reinterpret_cast<const uint32_t*>(draw + 0x74);
    const auto begin = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_skin_draws);
    const auto finish = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_skin_draws + 8u);
    if (!begin || finish < begin || (finish - begin) % sizeof(AvatarDraw)
        || finish - begin > 256 * sizeof(AvatarDraw))
        return nullptr;
    const AvatarDraw* match = nullptr;
    for (auto* actor = reinterpret_cast<const AvatarDraw*>(begin);
         actor != reinterpret_cast<const AvatarDraw*>(finish); ++actor) {
        if (actor->record == index && actor->palette == palette && actor->rig) {
            if (match)
                return nullptr;
            match = actor;
        }
    }
    return match;
}

inline unsigned hash_skin_key(const SkinKey& key) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(reinterpret_cast<uintptr_t>(key.vertex));
    mix(reinterpret_cast<uintptr_t>(key.index));
    mix(reinterpret_cast<uintptr_t>(key.rig));
    mix(key.actor);
    mix((static_cast<uint64_t>(key.mesh) << 32) | key.vertex_offset);
    mix((static_cast<uint64_t>(key.index_offset) << 32) | key.count);
    mix((static_cast<uint64_t>(key.first) << 32) | static_cast<uint32_t>(key.base_vertex));
    return static_cast<unsigned>((h ^ (h >> 32)) & skin_hash_mask);
}

SkinDraw* find_skin_draw(SkinFrame& frame, const SkinKey& key) {
    if (frame.count == 0)
        return nullptr;
    unsigned slot = hash_skin_key(key);
    for (unsigned probe = 0; probe < skin_hash_slots; ++probe) {
        const uint16_t entry = frame.slots[slot];
        if (entry == 0)
            return nullptr;
        auto& candidate = frame.draws[entry - 1];
        if (candidate.key == key)
            return &candidate;
        slot = (slot + 1) & skin_hash_mask;
    }
    return nullptr;
}

void insert_skin_slot(SkinFrame& frame, const SkinKey& key, uint16_t one_based_index) {
    unsigned slot = hash_skin_key(key);
    for (unsigned probe = 0; probe < skin_hash_slots; ++probe) {
        if (frame.slots[slot] == 0) {
            frame.slots[slot] = one_based_index;
            return;
        }
        slot = (slot + 1) & skin_hash_mask;
    }
}

bool changes_pose(const SkinDraw& current, const SkinDraw& previous) {
    double distance_squared = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const double delta = current.anchor[i] - previous.anchor[i];
        distance_squared += delta * delta;
    }
    // The stock actor slot can be reused. Drop discontinuous motion at that slot.
    if (!(distance_squared <= 64.0))
        return false;
    if (distance_squared > 1e-10)
        return true;
    for (unsigned i = 0; i < 12; ++i)
        if (__builtin_fabsf(current.model_basis[i] - previous.model_basis[i]) > 1e-6f)
            return true;
    static_assert((skin_palette_floats * sizeof(float)) % sizeof(uint64_t) == 0);
    const auto* a64 = reinterpret_cast<const uint64_t*>(current.bones);
    const auto* b64 = reinterpret_cast<const uint64_t*>(previous.bones);
    constexpr unsigned words = (skin_palette_floats * sizeof(float)) / sizeof(uint64_t);
    unsigned diff_word = words;
    for (unsigned w = 0; w < words; ++w) {
        if (a64[w] != b64[w]) {
            diff_word = w;
            break;
        }
    }
    if (diff_word == words)
        return false;
    for (unsigned i = diff_word * 2; i < skin_palette_floats; ++i)
        if (__builtin_fabsf(current.bones[i] - previous.bones[i]) > 1e-6f)
            return true;
    return false;
}

} // namespace

extern "C" {
extern DT_HIDDEN SkinHistory dt_skin_history;
extern DT_HIDDEN SkinStats dt_skin_stats;
}

void begin_skin_capture(const void* scene, void* command, void* renderer, uint64_t sequence) {
    auto& skin = dt_skin_history;
    if (skin.frames[skin.current].sequence != sequence) {
        skin.current ^= 1;
        skin.frames[skin.current].sequence = sequence;
        skin.frames[skin.current].count = 0;
        __builtin_memset_inline(skin.frames[skin.current].slots, 0, sizeof(skin.frames[skin.current].slots));
        dt_skin_stats = {};
#ifdef DT_VERIFY_SKIN
        dt_skin_stats.skin_only = 1;
#endif
    }
    skin.scene = scene;
    skin.command = command;
    skin.record = nullptr;
    const auto* render = static_cast<const unsigned char*>(renderer);
    const size_t rd = dt_off_renderer_tail;
    for (unsigned i = 0; i < sizeof(skin_pipeline_offsets) / sizeof(unsigned); ++i)
        skin.pipelines[i] = *reinterpret_cast<void* const*>(render + skin_pipeline_offsets[i] + rd);
}

void end_skin_capture() {
    dt_skin_history.command = nullptr;
    dt_skin_history.record = nullptr;
}

extern "C" GAME_ABI void dt_track_skin_uniform(void* command, uint32_t slot, const float* values,
                                                uint32_t size, const unsigned char* record) {
    if (on_rigid_render_thread()) {
        auto& skin = dt_skin_history;
        if (skin.command == command) {
            if (slot == 0 && size == 240) {
                skin.record = record;
                skin.transform = values;
                skin.palette = nullptr;
            } else if (slot == 1 && size == skin_palette_floats * sizeof(float) && skin.record == record) {
                skin.palette = values;
            }
        }
    }
    dt_stock_vertex_uniform(command, slot, values, size);
}

void capture_skin_draw(void* pipeline, const BufferBinding& vertex, const BufferBinding& index,
                       uint32_t index_size, uint32_t count, uint32_t instances, uint32_t first,
                       int32_t base_vertex, uint32_t first_instance, bool indexed) {
    auto& skin = dt_skin_history;
    const auto* record = skin.record;
    skin.record = nullptr;
    if (!record || !skin.palette || !indexed || !count || instances != 1 || first_instance
        || !vertex.buffer || !index.buffer || !pipeline)
        return;
    bool compatible = false;
    for (auto* candidate : skin.pipelines)
        compatible |= pipeline == candidate;
    if (!compatible)
        return;
    const auto* avatar = avatar_for_record(skin.scene, record);
    if (!avatar)
        return;
    auto& frame = skin.frames[skin.current];
    const auto mesh = *reinterpret_cast<const uint16_t*>(record + 0x78);
    const SkinKey key{vertex.buffer, index.buffer, avatar->rig, avatar->actor, mesh, vertex.offset,
                      index.offset, index_size, count, first, base_vertex};
    if (auto* duplicate = find_skin_draw(frame, key)) {
        duplicate->duplicate = true;
        ++dt_skin_stats.ambiguous;
        return;
    }
    if (frame.count == max_skin_draws) {
        ++dt_skin_stats.overflow;
        return;
    }
    const uint16_t slot_id = static_cast<uint16_t>(frame.count + 1);
    auto& draw = frame.draws[frame.count++];
    draw.key = key;
    draw.duplicate = false;
    insert_skin_slot(frame, key, slot_id);
    __builtin_memcpy_inline(draw.mvp, skin.transform, sizeof(draw.mvp));
    __builtin_memcpy_inline(draw.model_basis, skin.transform + 16, sizeof(draw.model_basis));
    __builtin_memcpy_inline(draw.bones, skin.palette, sizeof(draw.bones));
    __builtin_memcpy_inline(draw.anchor, record + 0x40, sizeof(draw.anchor));
    ++dt_skin_stats.draws;
}

void finish_skin_frame(void* command, void* motion, void* depth, const float* previous_jitter) {
    auto& skin = dt_skin_history;
    const auto& current = skin.frames[skin.current];
    auto& previous = skin.frames[skin.current ^ 1];
    const auto& camera = dt_view_history;
    if (current.sequence != camera.sequence || previous.sequence + 2 != current.sequence)
        return;
    void* pass = nullptr;
    bool tried = false;
    for (unsigned i = 0; i < current.count; ++i) {
        const auto& draw = current.draws[i];
        const auto* prior = find_skin_draw(previous, draw.key);
        if (!prior || draw.duplicate || prior->duplicate)
            continue;
        ++dt_skin_stats.matches;
        if (!changes_pose(draw, *prior))
            continue;
        if (!tried) {
            tried = true;
            if (skin.pipeline_device != dt_motion_state.device) {
                skin.pipeline_device = dt_motion_state.device;
                skin.replay_pipeline = create_skin_pipeline(skin.pipeline_device);
            }
            if (skin.replay_pipeline)
                pass = begin_rigid_replay(command, skin.replay_pipeline, motion, depth);
        }
        if (!pass)
            continue;
        SkinReplayConstants constants;
        __builtin_memcpy_inline(constants.current_mvp, draw.mvp, sizeof(draw.mvp));
        __builtin_memcpy_inline(constants.previous_mvp, prior->mvp, sizeof(prior->mvp));
        constants.width = camera.width;
        constants.height = camera.height;
        constants.jitter_x = camera.jitter[0] - previous_jitter[0];
        constants.jitter_y = camera.jitter[1] - previous_jitter[1];
        const auto& key = draw.key;
        const BufferBinding vertex{key.vertex, key.vertex_offset}, index{key.index, key.index_offset};
        dt_stock_bind_vertex(pass, 0, &vertex, 1);
        dt_stock_bind_index(pass, &index, key.index_size);
        dt_stock_vertex_uniform(command, 0, &constants, sizeof(constants));
        dt_stock_vertex_uniform(command, 1, draw.bones, sizeof(draw.bones));
        dt_stock_vertex_uniform(command, 2, prior->bones, sizeof(prior->bones));
        dt_stock_draw_indexed(pass, key.count, 1, key.first, key.base_vertex, 0);
        ++dt_skin_stats.replayed;
    }
    if (pass)
        end_rigid_replay(pass);
}

void publish_skin_frame(uint64_t sequence) {
    dt_skin_stats.sequence = sequence;
}

void clear_skin_device(void* device) {
    auto& skin = dt_skin_history;
    if (skin.pipeline_device == device) {
        if (skin.replay_pipeline)
            dt_release_graphics_pipeline(device, skin.replay_pipeline);
        skin.pipeline_device = nullptr;
        skin.replay_pipeline = nullptr;
    }
}
