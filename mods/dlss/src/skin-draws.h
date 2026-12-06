#pragma once

#include "rigid-draws.h"

constexpr unsigned skin_palette_floats = 80 * 16;

bool on_rigid_render_thread();
void begin_skin_capture(const void* scene, void* command, void* renderer, uint64_t sequence);
void end_skin_capture();
void capture_skin_draw(void* pipeline, const BufferBinding& vertex, const BufferBinding& index,
                       uint32_t index_size, uint32_t count, uint32_t instances, uint32_t first,
                       int32_t base_vertex, uint32_t first_instance, bool indexed);
void finish_skin_frame(void* command, void* motion, void* depth, const float* previous_jitter);
void publish_skin_frame(uint64_t sequence);
void clear_skin_device(void* device);

struct SkinReplayConstants {
    float current_mvp[16], previous_mvp[16];
    float width, height, jitter_x, jitter_y;
};
static_assert(sizeof(SkinReplayConstants) == 144);

void* create_skin_pipeline(void* device);
