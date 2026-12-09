#pragma once

#include "renderer-state.h"

struct BufferBinding {
    void* buffer;
    uint32_t offset;
};
static_assert(sizeof(BufferBinding) == 16);

struct DepthTarget {
    void* texture;
    float clear;
    uint32_t load, store, stencil_load, stencil_store;
    uint8_t cycle, clear_stencil, mip, layer;
};
static_assert(sizeof(DepthTarget) == 32);

struct RigidTransform {
    float mvp[16];
    float model_basis[12];
    float bevel[4];
};
static_assert(sizeof(RigidTransform) == 128);

enum TowRole : uint8_t { no_tow, tow_link, tow_start_fitting, tow_end_fitting, tow_extra_eye };

struct RigidDrawKey {
    void* vertex_buffer;
    void* index_buffer;
    uint32_t vertex_offset, index_offset;
    uint32_t count, first;
    int32_t base_vertex;
    uint32_t index_size, mesh, part;
    uint32_t owner, segment, segment_count, source_type;
    TowRole tow;

    bool operator==(const RigidDrawKey&) const = default;
};

struct RigidDraw {
    RigidDrawKey key;
    RigidTransform transform;
    double anchor[3];
    bool duplicate;
};

struct RigidDrawStats {
    uint64_t sequence, views;
    uint32_t draws, duplicate_keys, historical, translated;
    uint32_t eligible_uniforms, depth_passes, draw_calls, mismatched_pipeline;
    uint32_t missing_bindings, full_table, replayed, pipeline_status;
};
static_assert(sizeof(RigidDrawStats) == 64);

void finish_rigid_frame(void* command, void* motion, void* depth, bool reset);
void discard_pending_custom_draws();
extern "C" const void* dt_temporal_mv_service_ptr();
#ifdef DT_REPLAY_RIGID
struct ReplayPassState {
    void* pass;
    void* pipeline;
    void* last_vb;
    uint32_t last_vb_offset;
    void* last_ib;
    uint32_t last_ib_offset;
    uint32_t last_index_size;
};
extern DT_HIDDEN ReplayPassState dt_replay_pass;

void clear_rigid_device(void* device);
void* create_rigid_pipeline(void* device);
void* create_rigid_pipeline_stride(void* device, uint32_t stride);
void* begin_rigid_replay(void* command, void* pipeline, void* motion, void* depth);
void switch_rigid_replay_pipeline(void* pass, void* pipeline);
void replay_rigid_draw(void* command, void* pass, const RigidDraw& current, const RigidDraw& previous,
                        uint32_t width, uint32_t height, const float* current_jitter, const float* previous_jitter);
void end_rigid_replay(void* pass);
#endif
#ifdef DT_REPLAY_SKIN
extern DT_HIDDEN bool dt_skin_pending;
#endif
#ifdef DT_VERIFY_RIGID
void clear_rigid_readback(void* device);
bool begin_rigid_readback(void* command, void* motion);
void end_rigid_readback(void* command, void* motion);
#endif

extern "C" {
GAME_ABI void* dt_stock_begin_render(void*, const void*, uint32_t, const DepthTarget*);
GAME_ABI void dt_stock_bind_graphics(void*, void*);
GAME_ABI void dt_stock_bind_vertex(void*, uint32_t, const BufferBinding*, uint32_t);
GAME_ABI void dt_stock_bind_index(void*, const BufferBinding*, uint32_t);
GAME_ABI void dt_stock_draw_indexed(void*, uint32_t, uint32_t, uint32_t, int32_t, uint32_t);
GAME_ABI void dt_stock_draw_primitives(void*, uint32_t, uint32_t, uint32_t, uint32_t);
GAME_ABI void dt_stock_vertex_uniform(void*, uint32_t, const void*, uint32_t);
}
