#include "rigid-draws.h"
#include "dt_temporal_mv_api.h"
#include "temporal-mv-queue.h"
#ifdef DT_REPLAY_SKIN
#include "skin-draws.h"
#endif
#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
#include "temporal-present.h"
#endif

namespace {

inline bool upscaler_disabled() {
#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
    return temporal_frame_disabled();
#else
    return false;
#endif
}

constexpr unsigned max_draws = 4096;
constexpr unsigned slot_count = 2 * max_draws;
constexpr uintptr_t record_bytes = 0x120;
constexpr unsigned opaque_mesh_pipelines[]{0xbd8, 0xd40, 0xd58, 0xd60};
constexpr unsigned mesh_pipeline_count = sizeof(opaque_mesh_pipelines) / sizeof(unsigned);

struct TowRange {
    uintptr_t begin, end;
    uint32_t line, source;
};
struct TowDrawRange {
    uintptr_t begin, links_begin, links_end, end;
    uint32_t line, source;
};
struct TowRanges {
    const void* scene;
    uintptr_t begin;
    uint32_t line, type, count, tick;
    TowRange ranges[64];
    uint64_t matched_frame;
    uint32_t draws, matches, replayed, tow_only;
    uintptr_t render_scene;
    uint32_t render_tick, active, uniforms, bent, rejected_draws, rejected_pipelines;
    uintptr_t consumed_scene, render_records, stock_begin, stock_end, stock_count;
    uint32_t consumed_count, consumed_tick;
    uint32_t fitting_matches, fitting_replays;
};
static_assert(sizeof(TowRange) == 24 && offsetof(TowRanges, ranges) == 32);
static_assert(offsetof(TowRanges, matched_frame) == 1568 && sizeof(TowRanges) <= 2048);
static_assert(offsetof(TowRanges, fitting_matches) == 1672 && sizeof(TowRanges) == 1680);

struct DrawFrame {
    uint64_t sequence;
    const void* scene;
    void* renderer;
    void* depth;
    uint32_t width, height;
    float jitter[2];
    uint32_t count;
    uint16_t slots[slot_count];
    RigidDraw draws[max_draws];
};

struct RenderPass {
    void* command;
    void* pass;
    void* depth;
    void* pipeline;
    BufferBinding vertex, index;
    uint32_t index_size;
};

struct Candidate {
    uint32_t mesh, part, owner, segment, segment_count, source_type;
    bool ready;
    TowRole tow;
    RigidTransform transform;
    double anchor[3];
};

struct DrawHistory {
    RigidDrawStats stats;
    RenderPass bound;
    uint64_t last_sequence;
    unsigned frame_index;
    void* mesh_pass;
    TowDrawRange tow_ranges[64];
    unsigned tow_count;
    void* mesh_pipelines[mesh_pipeline_count];
    uintptr_t first_record, end_record;
    uintptr_t group_begin, group_end;
    Candidate candidate;
    void* replay_device;
    void* replay_pipeline;
    void* replay_pipeline_32;
    DrawFrame frames[2];
};
static_assert(sizeof(DrawHistory) <= 2 * 1024 * 1024);

bool on_render_thread(uintptr_t expected) {
    uintptr_t current;
    asm("movq %%gs:0x48, %0" : "=r"(current));
    return current == expected;
}

unsigned hash(const RigidDrawKey& key) {
    uint64_t value = reinterpret_cast<uintptr_t>(key.vertex_buffer) >> 4;
    value = value * 37 + (reinterpret_cast<uintptr_t>(key.index_buffer) >> 4);
    value = value * 37 + key.vertex_offset;
    value = value * 37 + key.index_offset;
    value = value * 37 + key.count;
    value = value * 37 + key.first;
    value = value * 37 + static_cast<uint32_t>(key.base_vertex);
    value = value * 37 + key.mesh;
    value = value * 37 + key.part;
    value = value * 37 + key.owner;
    value = value * 37 + key.segment;
    value = value * 37 + key.segment_count;
    value = value * 37 + key.source_type;
    value = value * 37 + key.tow;
    return static_cast<unsigned>((value ^ (value >> 31)) * 0x9e3779b97f4a7c15ull >> 32) & (slot_count - 1);
}

uint16_t* find_slot(DrawFrame& frame, const RigidDrawKey& key) {
    unsigned offset = hash(key);
    while (frame.slots[offset] && !(frame.draws[frame.slots[offset] - 1].key == key))
        offset = (offset + 1) & (slot_count - 1);
    return &frame.slots[offset];
}

bool pose_bit_equal(const RigidDraw& a, const RigidDraw& b) {
    uint64_t aa[3], ba[3];
    __builtin_memcpy_inline(aa, a.anchor, sizeof(aa));
    __builtin_memcpy_inline(ba, b.anchor, sizeof(ba));
    if (((aa[0] ^ ba[0]) | (aa[1] ^ ba[1]) | (aa[2] ^ ba[2])) != 0)
        return false;
    uint64_t am[6], bm[6];
    __builtin_memcpy_inline(am, a.transform.model_basis, sizeof(am));
    __builtin_memcpy_inline(bm, b.transform.model_basis, sizeof(bm));
    uint64_t diff = 0;
    for (unsigned i = 0; i < 6; ++i)
        diff |= am[i] ^ bm[i];
    if (diff != 0)
        return false;
    return a.transform.bevel[0] == b.transform.bevel[0];
}

bool translated(const RigidDraw& current, const RigidDraw& previous) {
    double distance_squared = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const double change = current.anchor[axis] - previous.anchor[axis];
        distance_squared += change * change;
    }
    return distance_squared > 1e-10;
}

#ifdef DT_REPLAY_RIGID
bool changes_shape(const RigidDraw& current, const RigidDraw& previous) {
    for (unsigned i = 0; i < 12; ++i)
        if (__builtin_fabsf(current.transform.model_basis[i] - previous.transform.model_basis[i]) > 1e-6f)
            return true;
    return current.transform.bevel[0] != previous.transform.bevel[0];
}
#endif

extern "C" {
extern uint32_t dt_off_renderer_tail;
extern uint32_t dt_off_world_draws;
extern uint32_t dt_off_world_tow_straight;
extern uint32_t dt_off_world_tow_curved;
extern uint32_t dt_off_world_sim_tick;
extern uint32_t dt_world_vec_size_abi;
}

unsigned copy_tow_ranges(TowDrawRange* result, TowRanges& ranges, const void* scene, uintptr_t record_count) {
    ranges.consumed_scene = reinterpret_cast<uintptr_t>(ranges.scene);
    ranges.render_records = record_count;
    ranges.consumed_count = ranges.count;
    ranges.consumed_tick = ranges.tick;
    ranges.stock_begin = ranges.stock_end = ranges.stock_count = 0;
    if (ranges.scene != scene || ranges.count > 64)
        return 0;
    struct StockRange { uintptr_t begin, end; };
    const auto* state = static_cast<const unsigned char*>(scene);
    unsigned count = 0;
    for (unsigned i = 0; i < ranges.count; ++i) {
        const auto& range = ranges.ranges[i];
        const bool straight = range.source >> 31;
        const unsigned ordinal = (range.source & 0x7fffffff) >> 8;
        const auto* const* stock = reinterpret_cast<const StockRange* const*>(
            state + (straight ? dt_off_world_tow_straight : dt_off_world_tow_curved));
        const uintptr_t stock_count = dt_world_vec_size_abi
            ? reinterpret_cast<uintptr_t>(stock[1])
            : static_cast<uintptr_t>(stock[1] - stock[0]);
        if (!stock[0] || (!dt_world_vec_size_abi && stock[1] < stock[0]) || ordinal >= stock_count)
            continue;
        const auto& actual = stock[0][ordinal];
        if (i == 0) {
            ranges.stock_begin = actual.begin;
            ranges.stock_end = actual.end;
            ranges.stock_count = stock_count;
        }
        if (actual.begin > actual.end || actual.end > record_count)
            continue;
        const auto first = actual.begin * record_bytes;
        const auto last = actual.end * record_bytes;
        if (range.begin > first || first - range.begin > 2 * record_bytes
            || range.end < last || range.end - last > record_bytes
            || range.end / record_bytes > record_count
            || range.begin % record_bytes || range.end % record_bytes)
            continue;
        // The curved producer emits start then end fittings as a pair. The
        // straight producer can append one eye after the link picking bounds.
        const bool curved_fittings = !straight && first - range.begin == 2 * record_bytes && range.end == last;
        const bool straight_eye = straight && range.begin == first && range.end - last == record_bytes;
        const auto begin = curved_fittings ? range.begin : first;
        const auto end = straight_eye ? range.end : last;
        if (begin < end && (!count || result[count - 1].end <= begin))
            result[count++] = {begin, first, last, end, range.line, range.source};
    }
    return count;
}

const TowDrawRange* find_tow_range(const TowDrawRange* ranges, unsigned count, uintptr_t offset) {
    unsigned first = 0, last = count;
    while (first < last) {
        const unsigned middle = first + (last - first) / 2;
        const auto& range = ranges[middle];
        if (offset >= range.end)
            first = middle + 1;
        else if (offset < range.begin)
            last = middle;
        else
            return &range;
    }
    return nullptr;
}

TowRole tow_role(const TowDrawRange& tow, uintptr_t offset) {
    if (offset < tow.links_begin)
        return offset == tow.begin ? tow_start_fitting : tow_end_fitting;
    return offset < tow.links_end ? tow_link : tow_extra_eye;
}

uint16_t draw_group(uintptr_t record) {
    return *reinterpret_cast<const uint16_t*>(record + 0x98);
}

void assign_group_segment(DrawHistory& history, uintptr_t address, uint16_t group) {
    if (address < history.group_begin || address >= history.group_end) {
        uintptr_t begin = address;
        uintptr_t end = address + record_bytes;
        while (begin > history.first_record && draw_group(begin - record_bytes) == group)
            begin -= record_bytes;
        while (end < history.end_record && draw_group(end) == group)
            end += record_bytes;
        history.group_begin = begin;
        history.group_end = end;
    }
    history.candidate.segment = (address - history.group_begin) / record_bytes;
    history.candidate.segment_count = (history.group_end - history.group_begin) / record_bytes;
}

} // namespace

extern "C" {
extern DT_HIDDEN uintptr_t dt_rigid_render_thread;
extern DT_HIDDEN DrawHistory* dt_rigid_history_ptr;
extern DT_HIDDEN dt_mv::CustomRigidQueue* dt_custom_rigid_ptr;
extern DT_HIDDEN TowRanges dt_tow_ranges;
DT_HIDDEN size_t dt_rigid_history_bytes() { return sizeof(DrawHistory); }
DT_HIDDEN size_t dt_custom_rigid_bytes() { return sizeof(dt_mv::CustomRigidQueue); }
using StockMeshDrawFn = void (GAME_ABI *)(void*, void*, void*, const void*, uint64_t, uint64_t, uint64_t,
                                          uint64_t, uint64_t, uint64_t);
GAME_ABI void dt_stock_mesh_draw_site0(void*, void*, void*, const void*, uint64_t, uint64_t, uint64_t,
                                       uint64_t, uint64_t, uint64_t);
GAME_ABI void dt_stock_mesh_draw_site1(void*, void*, void*, const void*, uint64_t, uint64_t, uint64_t,
                                       uint64_t, uint64_t, uint64_t);

GAME_ABI void* dt_track_render(void* command, const void* target, uint32_t count, const DepthTarget* depth) {
    void* pass = dt_stock_begin_render(command, target, count, depth);
    if (dt_rigid_history_ptr && on_render_thread(dt_rigid_render_thread))
        dt_rigid_history_ptr->bound = {command, pass, depth ? depth->texture : nullptr, nullptr, {}, {}, 0};
    return pass;
}

GAME_ABI void dt_track_pipeline(void* pass, void* pipeline) {
    if (dt_rigid_history_ptr) {
        auto& bound = dt_rigid_history_ptr->bound;
        if (on_render_thread(dt_rigid_render_thread) && pass == bound.pass)
            bound.pipeline = pipeline;
    }
    dt_stock_bind_graphics(pass, pipeline);
}

GAME_ABI void dt_track_vertices(void* pass, uint32_t first, const BufferBinding* bindings, uint32_t count) {
    if (dt_rigid_history_ptr) {
        auto& bound = dt_rigid_history_ptr->bound;
        if (on_render_thread(dt_rigid_render_thread) && pass == bound.pass && first == 0 && count)
            bound.vertex = bindings[0];
    }
    dt_stock_bind_vertex(pass, first, bindings, count);
}

GAME_ABI void dt_track_indices(void* pass, const BufferBinding* binding, uint32_t size) {
    if (dt_rigid_history_ptr) {
        auto& bound = dt_rigid_history_ptr->bound;
        if (on_render_thread(dt_rigid_render_thread) && pass == bound.pass) {
            bound.index = *binding;
            bound.index_size = size;
        }
    }
    dt_stock_bind_index(pass, binding, size);
}

static void track_mesh_impl(void* renderer, void* command, void* pass, const void* scene,
                            uint64_t view, uint64_t origin, uint64_t draw_flags, uint64_t flags,
                            uint64_t statistics, uint64_t extra, StockMeshDrawFn next_mesh_draw) {
    if (!dt_rigid_history_ptr || upscaler_disabled() || !on_render_thread(dt_rigid_render_thread)) {
        next_mesh_draw(renderer, command, pass, scene, view, origin, draw_flags, flags, statistics, extra);
        return;
    }
    auto& history = *dt_rigid_history_ptr;
    const auto* render = static_cast<const unsigned char*>(renderer);
    const size_t rd = dt_off_renderer_tail;
    const bool main_depth = pass == history.bound.pass && command == history.bound.command
                            && history.bound.depth && history.bound.depth == *reinterpret_cast<void* const*>(render + 0xb30 + rd);
    if (main_depth) {
        const uint64_t sequence = dt_view_history.sequence + 2;
        if (sequence != history.last_sequence) {
            history.last_sequence = sequence;
            history.frame_index ^= 1;
            auto& current = history.frames[history.frame_index];
            current.sequence = sequence;
            current.scene = scene;
            current.renderer = renderer;
            current.depth = history.bound.depth;
            current.count = 0;
            for (auto& slot : current.slots)
                slot = 0;
            const uint64_t views = history.stats.views + 1;
            history.stats = {};
            history.stats.views = views;
            dt_tow_ranges.matched_frame = 0;
            dt_tow_ranges.draws = dt_tow_ranges.matches = dt_tow_ranges.replayed = 0;
            dt_tow_ranges.fitting_matches = dt_tow_ranges.fitting_replays = 0;
            dt_tow_ranges.uniforms = dt_tow_ranges.bent = 0;
            dt_tow_ranges.rejected_draws = dt_tow_ranges.rejected_pipelines = 0;
        }
        const auto* state = static_cast<const unsigned char*>(scene);
        history.mesh_pass = pass;
        for (unsigned i = 0; i < mesh_pipeline_count; ++i)
            history.mesh_pipelines[i] = *reinterpret_cast<void* const*>(render + opaque_mesh_pipelines[i] + rd);
        history.first_record = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_draws);
        const uintptr_t draws_second = *reinterpret_cast<const uintptr_t*>(state + dt_off_world_draws + 8u);
        history.end_record = dt_world_vec_size_abi
            ? (history.first_record + draws_second * record_bytes)
            : draws_second;
        history.group_begin = history.group_end = 0;
        const uint32_t tick = *reinterpret_cast<const uint32_t*>(state + dt_off_world_sim_tick);
        history.tow_count = history.end_record >= history.first_record
            ? copy_tow_ranges(history.tow_ranges, dt_tow_ranges, scene,
                              (history.end_record - history.first_record) / record_bytes)
            : 0;
        dt_tow_ranges.render_scene = reinterpret_cast<uintptr_t>(scene);
        dt_tow_ranges.render_tick = tick;
        dt_tow_ranges.active = history.tow_count;
#ifdef DT_REPLAY_SKIN
        begin_skin_capture(scene, command, renderer, sequence);
#endif
        ++history.stats.depth_passes;
    }
    history.candidate.ready = false;
    next_mesh_draw(renderer, command, pass, scene, view, origin, draw_flags, flags, statistics, extra);
#ifdef DT_REPLAY_SKIN
    if (main_depth)
        end_skin_capture();
#endif
    history.mesh_pass = nullptr;
    history.candidate.ready = false;
}

GAME_ABI void dt_track_mesh_site0(void* renderer, void* command, void* pass, const void* scene,
                                  uint64_t view, uint64_t origin, uint64_t draw_flags, uint64_t flags,
                                  uint64_t statistics, uint64_t extra) {
    track_mesh_impl(renderer, command, pass, scene, view, origin, draw_flags, flags, statistics, extra,
                    &dt_stock_mesh_draw_site0);
}

GAME_ABI void dt_track_mesh_site1(void* renderer, void* command, void* pass, const void* scene,
                                  uint64_t view, uint64_t origin, uint64_t draw_flags, uint64_t flags,
                                  uint64_t statistics, uint64_t extra) {
    track_mesh_impl(renderer, command, pass, scene, view, origin, draw_flags, flags, statistics, extra,
                    &dt_stock_mesh_draw_site1);
}

// Called only at the regular 240-byte rigid uniform uploads. The leaf
// stubs put the owning draw record in the fifth Windows x64 argument.
GAME_ABI void dt_track_mesh_uniform(void* command, uint32_t slot, const float* values, uint32_t size,
                                    const unsigned char* record) {
    if (!dt_rigid_history_ptr || upscaler_disabled() || !on_render_thread(dt_rigid_render_thread)) {
        dt_stock_vertex_uniform(command, slot, values, size);
        return;
    }
    auto& history = *dt_rigid_history_ptr;
    auto& candidate = history.candidate;
    candidate.ready = false;
    const auto address = reinterpret_cast<uintptr_t>(record);
    if (history.mesh_pass && history.bound.command == command && slot == 0 && size == 240
        && address >= history.first_record && address < history.end_record
        && (address - history.first_record) % record_bytes == 0) {
        ++history.stats.eligible_uniforms;
        const uint16_t group = draw_group(address);
        const auto offset = address - history.first_record;
        const auto* tow = find_tow_range(history.tow_ranges, history.tow_count, offset);
        // The bending branch in mesh_vs uses an extra per-draw heightfield.
        const bool bends = values[59] > 0 && (values[48] != 0 || values[49] != 0 || values[50] != 0);
        dt_tow_ranges.uniforms += tow != nullptr;
        dt_tow_ranges.bent += tow && bends;
        if ((group || tow) && !bends) {
            candidate.tow = tow ? tow_role(*tow, offset) : no_tow;
            candidate.owner = tow ? tow->line : group;
            if (candidate.tow == tow_link) {
                candidate.segment = (offset - tow->links_begin) / record_bytes;
                candidate.segment_count = (tow->links_end - tow->links_begin) / record_bytes;
            } else if (tow) {
                // Fixed roles retain their identity when the line length changes.
                candidate.segment = candidate.segment_count = 0;
            } else {
                // Parts that reuse one submesh still have an authored order in the
                // scene's group. Ignore the old frame when the group's size changes.
                assign_group_segment(history, address, group);
            }
            candidate.source_type = tow ? (tow->source & 0x800000ff) : 0;
            candidate.mesh = *reinterpret_cast<const uint32_t*>(record + 0x78);
            candidate.part = *reinterpret_cast<const uint32_t*>(record + 0x7c);
            __builtin_memcpy_inline(candidate.transform.mvp, values, sizeof(candidate.transform.mvp));
            __builtin_memcpy_inline(candidate.transform.model_basis, values + 16, sizeof(candidate.transform.model_basis));
            candidate.transform.bevel[0] = values[36];
            __builtin_memcpy_inline(candidate.anchor, record + 0x40, sizeof(candidate.anchor));
            candidate.ready = true;
        }
    }
    dt_stock_vertex_uniform(command, slot, values, size);
}

static void track_draw(void* pass, uint32_t count, uint32_t instances, uint32_t first,
                        int32_t base_vertex, uint32_t first_instance, bool indexed) {
    if (!dt_rigid_history_ptr)
        return;
    auto& history = *dt_rigid_history_ptr;
    auto& candidate = history.candidate;
    if (on_render_thread(dt_rigid_render_thread) && history.mesh_pass && pass == history.mesh_pass) {
        ++history.stats.draw_calls;
#ifdef DT_REPLAY_SKIN
        if (dt_skin_pending) {
            const auto& bindings = history.bound;
            capture_skin_draw(bindings.pipeline, bindings.vertex, bindings.index, bindings.index_size,
                              count, instances, first, base_vertex, first_instance, indexed);
        }
#endif
        if (candidate.ready && count && instances == 1 && first_instance == 0) {
            const auto& bound = history.bound;
            bool matches_layout = false;
            for (auto* pipeline : history.mesh_pipelines)
                matches_layout |= pipeline && pipeline == bound.pipeline;
            if (!matches_layout) {
                ++history.stats.mismatched_pipeline;
                dt_tow_ranges.rejected_pipelines += candidate.tow != no_tow;
            } else if (!bound.vertex.buffer || (indexed && !bound.index.buffer)) {
                ++history.stats.missing_bindings;
            } else {
                auto& frame = history.frames[history.frame_index];
                const BufferBinding index = indexed ? bound.index : BufferBinding{};
                const RigidDrawKey key{bound.vertex.buffer, index.buffer, bound.vertex.offset, index.offset,
                    count, first, base_vertex, indexed ? bound.index_size : 0,
                    candidate.mesh, candidate.part, candidate.owner, candidate.segment, candidate.segment_count, candidate.source_type,
                    candidate.tow};
                uint16_t& slot = *find_slot(frame, key);
                if (slot) {
                    frame.draws[slot - 1].duplicate = true;
                    ++history.stats.duplicate_keys;
                } else if (frame.count < max_draws) {
                    auto& draw = frame.draws[frame.count++];
                    slot = static_cast<uint16_t>(frame.count);
                    draw.key = key;
                    __builtin_memcpy_inline(&draw.transform, &candidate.transform, sizeof(draw.transform));
                    __builtin_memcpy_inline(draw.anchor, candidate.anchor, sizeof(draw.anchor));
                    draw.duplicate = false;
                    dt_tow_ranges.draws += key.tow != no_tow;
                } else {
                    ++history.stats.full_table;
                }
            }
        } else if (candidate.ready && candidate.tow) {
            ++dt_tow_ranges.rejected_draws;
        }
        candidate.ready = false;
    }
}

GAME_ABI void dt_track_indexed(void* pass, uint32_t count, uint32_t instances, uint32_t first,
                               int32_t base_vertex, uint32_t first_instance) {
    if (dt_rigid_history_ptr && dt_rigid_history_ptr->mesh_pass && pass == dt_rigid_history_ptr->mesh_pass && !upscaler_disabled())
        track_draw(pass, count, instances, first, base_vertex, first_instance, true);
    dt_stock_draw_indexed(pass, count, instances, first, base_vertex, first_instance);
}

GAME_ABI void dt_track_primitives(void* pass, uint32_t count, uint32_t instances,
                                  uint32_t first, uint32_t first_instance) {
    if (dt_rigid_history_ptr && dt_rigid_history_ptr->mesh_pass && pass == dt_rigid_history_ptr->mesh_pass && !upscaler_disabled())
        track_draw(pass, count, instances, first, 0, first_instance, false);
    dt_stock_draw_primitives(pass, count, instances, first, first_instance);
}
}

namespace {

uint8_t temporal_mv_is_active() {
    if (upscaler_disabled())
        return 0u;
#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
    const uint32_t w = dt_view_history.width ? dt_view_history.width : dt_temporal_present.render_width;
    const uint32_t h = dt_view_history.height ? dt_view_history.height : dt_temporal_present.render_height;
    return needs_temporal_motion(w, h) ? 1u : 0u;
#else
    return 1u;
#endif
}

uint8_t temporal_mv_submit_rigid_draw(const DtTemporalRigidDraw* draw) {
    if (!draw || !dt_custom_rigid_ptr || !temporal_mv_is_active())
        return 0u;
    if (dt_rigid_render_thread != 0u && !on_render_thread(dt_rigid_render_thread))
        return 0u;
    return dt_custom_rigid_ptr->enqueue(
        draw->vertex_buffer, draw->index_buffer,
        draw->vertex_offset, draw->index_offset,
        draw->vertex_stride, draw->index_size,
        draw->index_count, draw->first_index, draw->base_vertex,
        draw->owner_id, draw->part_id,
        draw->mvp, draw->model_basis, draw->anchor) ? 1u : 0u;
}

const DtTemporalMvApi g_temporal_mv_service = {
    DT_TEMPORAL_MV_API_VERSION,
    sizeof(DtTemporalMvApi),
    &temporal_mv_is_active,
    &temporal_mv_submit_rigid_draw,
};

#ifdef DT_REPLAY_RIGID
void make_rigid_draw_from_custom(const dt_mv::CustomRigidRecord& rec, RigidDraw& out) {
    out = {};
    out.key.vertex_buffer = rec.key.vertex_buffer;
    out.key.index_buffer = rec.key.index_buffer;
    out.key.vertex_offset = rec.key.vertex_offset;
    out.key.index_offset = rec.key.index_offset;
    out.key.count = rec.key.index_count;
    out.key.first = rec.key.first_index;
    out.key.base_vertex = rec.key.base_vertex;
    out.key.index_size = rec.key.index_size;
    __builtin_memcpy_inline(out.transform.mvp, rec.mvp, sizeof(out.transform.mvp));
    __builtin_memcpy_inline(out.transform.model_basis, rec.model_basis, sizeof(out.transform.model_basis));
    // bevel remains {0, 0, 0, 0} for all custom draws.
    __builtin_memcpy_inline(out.anchor, rec.anchor, sizeof(out.anchor));
}

void replay_custom_rigid_draws(DrawHistory& history, void* command, void* motion, void* depth, bool reset) {
    if (!dt_custom_rigid_ptr)
        return;
    auto& custom = *dt_custom_rigid_ptr;
    const auto& cur = custom.current_frame();
    const auto& prev = custom.previous_frame();
    if (reset || cur.count == 0u || prev.sequence + 2u != cur.sequence
        || cur.renderer != prev.renderer || cur.width != prev.width || cur.height != prev.height) {
        return;
    }
    for (uint32_t i = 0u; i < cur.count; ++i) {
        const auto& rec = cur.draws[i];
        const auto* prior = dt_mv::CustomRigidQueue::find_match(prev, rec.key, i);
        if (!prior)
            continue;
        ++custom.matched_total;
        if (!dt_mv::should_replay_custom_draw(rec, *prior, cur.cam_origin, prev.cam_origin))
            continue;
        void* target_pipe = nullptr;
        if (rec.key.vertex_stride == dt_mv::kStrideVertex32) {
            if (!history.replay_pipeline_32 && history.replay_device)
                history.replay_pipeline_32 = create_rigid_pipeline_stride(history.replay_device, dt_mv::kStrideVertex32);
            target_pipe = history.replay_pipeline_32;
        } else {
            target_pipe = history.replay_pipeline;
        }
        if (!target_pipe)
            continue;
        if (!dt_replay_pass.pass) {
            begin_rigid_replay(command, target_pipe, motion, depth);
        } else if (dt_replay_pass.pipeline != target_pipe) {
            switch_rigid_replay_pipeline(dt_replay_pass.pass, target_pipe);
        }
        if (dt_replay_pass.pass && dt_replay_pass.pipeline == target_pipe) {
            RigidDraw cur_rd{};
            RigidDraw prev_rd{};
            make_rigid_draw_from_custom(rec, cur_rd);
            make_rigid_draw_from_custom(*prior, prev_rd);
            replay_rigid_draw(command, dt_replay_pass.pass, cur_rd, prev_rd,
                              cur.width, cur.height, cur.jitter, prev.jitter);
            ++custom.replayed_total;
            ++history.stats.replayed;
        }
    }
}
#endif

} // namespace

void discard_pending_custom_draws() {
    if (dt_custom_rigid_ptr)
        dt_custom_rigid_ptr->discard_pending();
}

extern "C" const void* dt_temporal_mv_service_ptr() {
    return &g_temporal_mv_service;
}

void finish_rigid_frame([[maybe_unused]] void* command, [[maybe_unused]] void* motion, void* depth, bool reset) {
    if (!dt_rigid_history_ptr)
        return;
    auto& history = *dt_rigid_history_ptr;
    auto& current = history.frames[history.frame_index];
    auto& previous = history.frames[history.frame_index ^ 1];
    const auto& camera = dt_view_history;
    const bool stock_ready = (current.sequence == camera.sequence && current.renderer == camera.renderer
                              && current.depth == depth);
    const bool has_custom = (dt_custom_rigid_ptr && dt_custom_rigid_ptr->pending_count > 0u);
    if (!stock_ready && !has_custom)
        return;

    if (dt_custom_rigid_ptr) {
        if (camera.width > 0u && camera.height > 0u) {
            dt_custom_rigid_ptr->commit_pending(camera.sequence, camera.renderer, depth,
                                                camera.width, camera.height, camera.jitter, camera.current_origin);
        } else {
            dt_custom_rigid_ptr->discard_pending();
        }
    }

#ifdef DT_REPLAY_RIGID
    dt_replay_pass = {};
    if (history.replay_device != dt_motion_state.device) {
        history.replay_device = dt_motion_state.device;
        history.replay_pipeline = create_rigid_pipeline(history.replay_device);
        history.replay_pipeline_32 = nullptr;
    }
#endif

    if (stock_ready) {
#if defined(DT_VERIFY_TOW_FITTINGS)
        dt_tow_ranges.tow_only = 2;
#elif defined(DT_VERIFY_TOW)
        dt_tow_ranges.tow_only = 1;
#endif
        current.width = camera.width;
        current.height = camera.height;
        current.jitter[0] = camera.jitter[0];
        current.jitter[1] = camera.jitter[1];
        history.stats.draws = current.count;
        if (!reset && current.scene == previous.scene && previous.sequence + 2 == current.sequence
            && current.width == previous.width && current.height == previous.height) {
#ifdef DT_REPLAY_RIGID
            history.stats.pipeline_status = history.replay_pipeline ? 2 : 1;
#endif
#ifdef DT_VERIFY_RIGID
            const bool compare = begin_rigid_readback(command, motion);
#endif
            for (unsigned i = 0; i < current.count; ++i) {
                const auto& draw = current.draws[i];
                const unsigned last = (i < previous.count && previous.draws[i].key == draw.key)
                                    ? (i + 1)
                                    : *find_slot(previous, draw.key);
                if (last && !draw.duplicate && !previous.draws[last - 1].duplicate) {
                    const auto& prior = previous.draws[last - 1];
                    const bool identical = pose_bit_equal(draw, prior);
                    const bool moved = !identical && translated(draw, prior);
                    ++history.stats.historical;
                    history.stats.translated += moved;
                    const bool is_tow = draw.key.tow != no_tow;
                    const bool is_fitting = is_tow && draw.key.tow != tow_link;
                    dt_tow_ranges.matches += is_tow;
                    dt_tow_ranges.fitting_matches += is_fitting;
#ifdef DT_REPLAY_RIGID
#if defined(DT_VERIFY_SKIN)
                    continue;
#elif defined(DT_VERIFY_TOW_FITTINGS)
                    if (!is_fitting)
                        continue;
#elif defined(DT_VERIFY_TOW)
                    if (!is_tow)
                        continue;
#endif
                    // Camera reprojection already covers objects whose own pose did not change.
                    if (identical || (!moved && !changes_shape(draw, prior)))
                        continue;
                    if (!dt_replay_pass.pass && history.stats.pipeline_status == 2) {
                        void* pass = begin_rigid_replay(command, history.replay_pipeline, motion, depth);
                        history.stats.pipeline_status = pass ? 4 : 3;
                    }
                    if (dt_replay_pass.pass) {
                        replay_rigid_draw(command, dt_replay_pass.pass, draw, prior, current.width, current.height,
                                          current.jitter, previous.jitter);
                        ++history.stats.replayed;
                        dt_tow_ranges.replayed += is_tow;
                        dt_tow_ranges.fitting_replays += is_fitting;
                    }
#endif
                }
            }
#ifdef DT_REPLAY_RIGID
            replay_custom_rigid_draws(history, command, motion, depth, reset);
#endif
#ifdef DT_REPLAY_SKIN
#if !defined(DT_VERIFY_TOW) && !defined(DT_VERIFY_TOW_FITTINGS)
            finish_skin_frame(command, motion, depth, previous.jitter);
#endif
#endif
#ifdef DT_REPLAY_RIGID
            if (dt_replay_pass.pass)
                end_rigid_replay(dt_replay_pass.pass);
#endif
#ifdef DT_VERIFY_RIGID
            if (compare)
                end_rigid_readback(command, motion);
#endif
        }
        history.stats.sequence = current.sequence;
        dt_tow_ranges.matched_frame = current.sequence;
#ifdef DT_REPLAY_SKIN
        publish_skin_frame(current.sequence);
#endif
    } else {
#ifdef DT_REPLAY_RIGID
        replay_custom_rigid_draws(history, command, motion, depth, reset);
        if (dt_replay_pass.pass)
            end_rigid_replay(dt_replay_pass.pass);
#endif
    }
}

#ifdef DT_REPLAY_SKIN
bool on_rigid_render_thread() {
    return on_render_thread(dt_rigid_render_thread);
}
#endif

#ifdef DT_REPLAY_RIGID
void clear_rigid_device(void* device) {
    if (dt_rigid_history_ptr) {
        auto& history = *dt_rigid_history_ptr;
        if (history.replay_device == device) {
            if (history.replay_pipeline)
                dt_release_graphics_pipeline(device, history.replay_pipeline);
            if (history.replay_pipeline_32)
                dt_release_graphics_pipeline(device, history.replay_pipeline_32);
            history.replay_device = nullptr;
            history.replay_pipeline = nullptr;
            history.replay_pipeline_32 = nullptr;
        }
    }
    if (dt_custom_rigid_ptr)
        dt_custom_rigid_ptr->reset();
#ifdef DT_REPLAY_SKIN
    clear_skin_device(device);
#endif
#ifdef DT_VERIFY_RIGID
    clear_rigid_readback(device);
#endif
}

#ifndef DT_PRESENT_TEMPORAL
extern "C" GAME_ABI void dt_stock_destroy_device(void*);

extern "C" GAME_ABI void dt_replay_destroy_device(void* device) {
    clear_rigid_device(device);
    if (dt_motion_state.device == device)
        dt_motion_state = {};
    dt_stock_destroy_device(device);
}
#endif
#endif
