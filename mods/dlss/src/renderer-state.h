#pragma once

#include <stddef.h>
#include <stdint.h>

#define GAME_ABI __attribute__((ms_abi, visibility("hidden")))

struct CameraHistory {
    uint64_t sequence;
    void* renderer;
    uint32_t width, height;
    uint64_t valid;
    void* scene;
    void* normal_depth;
    void* output;
    float jitter[2];
    float current_vp[16];
    float inverse_raster_vp[16];
    float previous_vp[16];
    float current_origin[4];
    float previous_origin[4];
};
static_assert(sizeof(CameraHistory) == 288);

struct MotionState {
    void* device;
    void* pipeline;
    void* surface;
    uint32_t width, height;
    uint64_t submissions, resets, allocations;
    uint64_t last_sequence;
    void* last_command;
    void* last_renderer;
    uint32_t stage;
    uint32_t reset;
};
static_assert(offsetof(MotionState, last_command) == 64 && sizeof(MotionState) == 88);

struct TextureInfo {
    uint32_t type, format, usage, width, height, layers, levels, samples, properties;
};
static_assert(sizeof(TextureInfo) == 36);

extern "C" {
extern __attribute__((visibility("hidden"))) CameraHistory dt_view_history;
extern __attribute__((visibility("hidden"))) MotionState dt_motion_state;
GAME_ABI void* dt_create_texture(void*, const TextureInfo*);
GAME_ABI void dt_release_texture(void*, void*);
GAME_ABI bool dt_wait_gpu(void*);
}
